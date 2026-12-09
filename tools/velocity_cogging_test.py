"""Compare USB torque feedforward at ±1 turn/s on the X2212 bench.

Run as a module from the repository root with the installed ODrive SDK.
Each run learns the phase again and leaves the controller in IDLE.
"""

import argparse
import csv
import json
import math
import signal
import tempfile
import time
from collections import deque
from pathlib import Path

import numpy as np
import odrive

from GUI.backend.app import workbench as w

REQUEST = w.AXIS + "requested_state"
FEED = w.AXIS + "watchdog_feed"
ENCODER = w.AXIS + "encoder.config."
CONTROLLER = w.AXIS + "controller."
TORQUE_CONSTANT = w.AXIS + "motor.config.torque_constant"
ENCODER_BANDWIDTH = ENCODER + "bandwidth"
INTEGRATOR_GAIN = CONTROLLER + "config.vel_integrator_gain"
LEARNING_INTEGRATOR_GAIN = 0.001
SAVED_INTEGRATOR_GAIN = 0.0025
CPR = 16384
RAMP = 1.4
HOLD_START = 0.35 + RAMP
HOLD_END = HOLD_START + 6.4
ORDERS = (14, 28)
PHASE = (np.arange(144) + 0.5) / 144
RESTORE = (w.MODE, w.INPUT_MODE, ENCODER_BANDWIDTH, INTEGRATOR_GAIN, *w.WATCH)
OBSERVE = {
    "state": w.STATE, "armed": w.ARMED, "position": w.POS, "velocity": w.VEL,
    "count": w.SIGNALS["shadow_count"], "iq": w.SIGNALS["iq"],
    "iq_setpoint": w.SIGNALS["iq_setpoint"], "fet": w.SIGNALS["fet"],
    "vbus": "vbus_voltage", "ibus": "ibus", "brake_armed": "brake_resistor_armed",
    "brake_saturated": "brake_resistor_saturated", **{p: p for p in w.ERRORS},
}


def stop(drive):
    w.write(drive, REQUEST, w.IDLE)
    w.wait_axis(drive, w.IDLE, False)
    w.neutral(drive, w.read(drive, (w.POS,))[w.POS])
    w.write(drive, w.WATCH[1], False)


def measure(drive, file, direction, correction=None):
    w.idle(drive, both=True)
    state = w.snapshot(drive)
    rows = []
    history = deque()
    try:
        w.write(drive, w.WATCH[0], 0.55)
        w.call(drive, FEED)
        w.write(drive, w.WATCH[1], True)
        w.arm(drive, state, 2)
        start = next_sample = last_target_time = time.monotonic()
        feed_at = start
        target = last_torque = 0.0
        stalled_since = None
        while (now := time.monotonic()) - start < HOLD_END + 1.6:
            elapsed = now - start
            speed_target = direction * max(0.0, min(1.0, (elapsed - 0.35) / RAMP, HOLD_END + 1 - elapsed))
            if speed_target != target and (now - last_target_time >= 0.045 or abs(speed_target) in (0, 1)):
                w.write(drive, w.INPUT_VEL, speed_target)
                target, last_target_time = speed_target, now
            if now >= feed_at:
                w.call(drive, FEED)
                feed_at = now + 0.085
            before = time.monotonic()
            values = w.read(drive, OBSERVE.values())
            t = (before + time.monotonic()) / 2 - start
            row = {"t": t, "target": target, "feedforward_nm": last_torque,
                   **{key: values[path] for key, path in OBSERVE.items()}}
            rows.append(row)
            history.append((t, row["count"]))
            while len(history) > 1 and history[1][0] <= t - 0.05:
                history.popleft()
            t0, count0 = history[0]
            average_speed = (row["count"] - count0) / ((t - t0) * CPR) if t - t0 >= 0.05 else 0.0
            if (any(row[p] for p in w.ERRORS) or row["state"] != w.CLOSED_LOOP or not row["armed"]
                or any(not math.isfinite(row[p]) for p in ("position", "velocity", "iq", "ibus", "vbus", "fet"))
                or abs(row["position"] - state[w.POS]) > 9.25 or abs(row["velocity"]) > 2.2
                or abs(average_speed) > 1.55 or abs(row["iq"]) > 1.35 or row["fet"] >= 48
                or not 10.5 < row["vbus"] < 13.5 or row["ibus"] < -0.45
                or not row["brake_armed"] or row["brake_saturated"]):
                raise RuntimeError(f"{file.stem}: guard triggered at {row}")
            if abs(target) >= 0.55 and abs(row["iq_setpoint"]) > 0.50 and t - t0 >= 0.05 and abs(row["count"] - count0) < 3:
                stalled_since = t if stalled_since is None else stalled_since
                if t - stalled_since >= 0.45:
                    raise RuntimeError(f"{file.stem}: no encoder movement under torque")
            else:
                stalled_since = None
            if correction is not None:
                gap = t - rows[-2]["t"] if len(rows) > 1 else 0.004
                fade = max(0.0, min(1.0, (t - HOLD_START) / 0.30, (HOLD_END - t) / 0.30))
                torque = correction(row["count"], average_speed) * fade if gap <= 0.025 else 0.0
                step = 0.46 * min(0.014, max(0.004, gap))
                torque = last_torque + max(-step, min(step, torque - last_torque))
                if torque != last_torque:
                    w.write(drive, w.INPUT_TORQUE, torque)
                    last_torque = torque
            next_sample = max(next_sample + 0.004, time.monotonic())
            time.sleep(max(0, next_sample - time.monotonic()))
    finally:
        try:
            stop(drive)
        finally:
            if rows:
                with file.open("w", newline="") as handle:
                    writer = csv.DictWriter(handle, fieldnames=rows[0])
                    writer.writeheader()
                    writer.writerows(rows)
    return rows


def analyze(rows, direction):
    t, count, iq = (np.array([row[p] for row in rows]) for p in ("t", "count", "iq_setpoint"))
    speed = direction * (np.interp(t + 0.025, t, count) - np.interp(t - 0.025, t, count)) / (0.05 * CPR)
    inside = (t > HOLD_START + 1.15) & (t < HOLD_END - 0.1)
    speed = speed[inside]
    if not 0.60 < np.median(speed) < 1.35:
        raise RuntimeError("The shaft did not track 1 turn/s")
    turns, keep = np.unique(np.maximum.accumulate(direction * count[inside] / CPR), return_index=True)
    cycles = np.arange(math.ceil(turns[0]), math.floor(turns[-1]))
    phases = np.sort((direction * PHASE) % 1)
    current = np.interp(cycles[:, None] + phases, turns, iq[inside][keep])[:, ::direction]
    return current, {
        "speed_min": float(min(speed)), "speed_max": float(max(speed)),
        "speed_rmse": float(np.sqrt(np.mean((speed - 1) ** 2))),
        "cycles": len(cycles), "iq_peak": max(abs(row["iq"]) for row in rows),
        "vbus_min": min(row["vbus"] for row in rows), "vbus_max": max(row["vbus"] for row in rows),
    }


def learn(currents, torque_constant, motor_direction):
    if min(map(len, currents)) < 3:
        raise RuntimeError("Need at least three full turns in each direction")
    coefficients = []
    for order in ORDERS:
        basis = np.exp(-2j * np.pi * order * PHASE)
        forward, reverse = (2 * np.mean(current * basis, axis=1) for current in currents)
        for component in (forward, reverse):
            center = np.mean(component)
            if abs(center) < 0.02 or max(abs(component - center)) >= abs(center) * 0.55:
                raise RuntimeError(f"Order {order} did not repeat across turns")
        mean = np.mean(forward + reverse) / 2
        coefficients.append((order, complex(mean)))

    def correction(count, velocity):
        turn = (count / CPR + velocity * 0.003) % 1
        iq = sum((c * complex(math.cos(math.tau * n * turn), math.sin(math.tau * n * turn))).real
                 for n, c in coefficients)
        return torque_constant * max(-0.20, min(0.20, motor_direction * 0.68 * iq))

    return coefficients, correction


def run(drive, serial, directory):
    w.idle(drive, both=True)
    state = w.snapshot(drive)
    w.require_motion(state)
    paths = ("serial_number", "hw_version_major", "hw_version_minor", "hw_version_variant",
             "fw_version_major", "fw_version_minor", "fw_version_revision")
    if list(w.read(drive, paths).values()) != [serial, 3, 6, 56, 0, 5, 6]:
        raise ValueError("This procedure is for the MKS 3.6-56 V bench on firmware 0.5.6")
    expected = {w.CURRENT_LIMIT: 1.0, w.VEL_LIMIT: 2.0, ENCODER + "cpr": CPR, ENCODER + "use_index": False,
                ENCODER_BANDWIDTH: 1300.0, CONTROLLER + "config.vel_gain": 0.0035,
                w.AXIS + "motor.config.pole_pairs": 7}
    if (any(not w.same(state[p], value) for p, value in expected.items())
        or not any(w.same(state[INTEGRATOR_GAIN], value)
                   for value in (LEARNING_INTEGRATOR_GAIN, SAVED_INTEGRATOR_GAIN))):
        raise ValueError("Load the confirmed X2212 bench configuration before starting")
    status = ("brake_resistor_armed", CONTROLLER + "anticogging_valid", CONTROLLER + "config.anticogging.calib_anticogging")
    if list(w.read(drive, status).values()) != [True, False, False]:
        raise ValueError("The test requires the brake and a controller without a native compensation map")
    original = w.read(drive, RESTORE)
    encoder_keys = tuple(ENCODER + k for k in ("phase_offset", "phase_offset_float", "direction"))
    encoder = w.read(drive, encoder_keys)
    motor_direction = encoder[ENCODER + "direction"]
    if original[w.WATCH[1]] or motor_direction not in (-1, 1):
        raise ValueError("Check the encoder calibration and that no other session owns the axis")
    test_gains = {ENCODER_BANDWIDTH: 450.0, INTEGRATOR_GAIN: 0.004}
    report = {"serial": f"{serial:012X}", "encoder": encoder, "test_gains": test_gains, "runs": {}}
    currents = []
    correction = None
    try:
        w.neutral(drive, state[w.POS])
        w.write(drive, w.MODE, 2)
        w.write(drive, w.INPUT_MODE, 1)
        w.write(drive, INTEGRATOR_GAIN, LEARNING_INTEGRATOR_GAIN)
        if not w.same(w.read(drive, (INTEGRATOR_GAIN,))[INTEGRATOR_GAIN], LEARNING_INTEGRATOR_GAIN):
            raise RuntimeError("Learning gain could not be confirmed")
        for phase in ("learn", "off_before", "on", "off_after"):
            for direction, tag in ((1, "forward"), (-1, "reverse")):
                name = f"{phase}_{tag}"
                if w.read(drive, encoder_keys) != encoder:
                    raise RuntimeError("The encoder reference changed during the comparison")
                print(f"Testing {name} at {direction:+d} turn/s", flush=True)
                samples = measure(drive, directory / f"{name}.csv", direction, correction if phase == "on" else None)
                current, metrics = analyze(samples, direction)
                report["runs"][name] = metrics
                print(json.dumps(metrics), flush=True)
                if phase == "learn":
                    currents.append(current)
                time.sleep(0.35)
            if phase == "learn":
                model, correction = learn(currents, state[TORQUE_CONSTANT], motor_direction)
                report["coefficients_iq_a"] = [[n, c.real, c.imag] for n, c in model]
                w.idle(drive, both=True)
                for path, value in test_gains.items():
                    w.write(drive, path, value)
                if any(not w.same(value, test_gains[path]) for path, value in w.read(drive, test_gains).items()):
                    raise RuntimeError("Test gains could not be confirmed")
    finally:
        try:
            stop(drive)
            for path, value in original.items():
                w.write(drive, path, value)
            w.idle(drive, both=True)
            if any(not w.same(value, original[path]) for path, value in w.read(drive, RESTORE).items()):
                raise RuntimeError("Settings could not be restored")
            report["readback"] = w.read(drive, (*RESTORE, w.STATE, w.ARMED, "axis1.current_state",
                                                "axis1.motor.is_armed", w.READY, w.CURRENT_LIMIT, "vbus_voltage", *w.ERRORS))
        finally:
            (directory / "summary.json").write_text(json.dumps(report, indent=2) + "\n")


def interrupt(_signal, _frame):
    raise KeyboardInterrupt


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--serial", required=True, help="Hex serial number of the X2212 bench controller")
    args = parser.parse_args()
    serial = int(args.serial, 16)
    drive = odrive.find_any(f"{serial:012X}", timeout=5)
    directory = Path(tempfile.mkdtemp(prefix="odrive-velocity-cogging-"))
    print(f"Measurements: {directory}", flush=True)
    run(drive, serial, directory)


if __name__ == "__main__":
    signal.signal(signal.SIGTERM, interrupt)
    main()
