"""Play a finite test tone or a short host-scheduled sequence over Fibre."""

import argparse
from enum import IntEnum
import time


class Status(IntEnum):
    COMPLETED = 6
    STOPPED = 7
    FAULT = 8


IDLE = 1
IQ_CURRENT = 1
ODE_TO_JOY = (
    ("E2", 1), ("E2", 1), ("F2", 1), ("G2", 1),
    ("G2", 1), ("F2", 1), ("E2", 1), ("D2", 1),
    ("C2", 1), ("C2", 1), ("D2", 1), ("E2", 1),
    ("E2", 1.5), ("D2", 0.5), ("D2", 2),
)
NOTE_HZ = {"C2": 65.406, "D2": 73.416, "E2": 82.407, "F2": 87.307, "G2": 97.999}
MELODY_PRESETS = {
    "sequence": (1, 0.050),
    "bright": (4, 0.020),
    "treble": (8, 0.020),
    "treble-up": (8 * 2 ** (4 / 12), 0.020),
    "treble-octave": (16 * 2 ** (4 / 12), 0.010),
}


def play_note(axis, frequency, amplitude, duration, *, q_axis=False):
    audio = axis.motor_audio
    if axis.current_state != IDLE or axis.motor.is_armed:
        raise RuntimeError("Axis must be idle and disarmed")
    max_hz = audio.maximum_iq_frequency if q_axis else audio.maximum_frequency
    if not 20.0 <= frequency <= max_hz:
        raise ValueError(f"{frequency:g} Hz exceeds the current frequency range")
    axis.controller.input_pos = axis.encoder.pos_estimate
    axis.controller.input_vel = 0.0
    axis.controller.input_torque = 0.0
    watchdog_enabled = axis.config.enable_watchdog
    if watchdog_enabled:
        axis.watchdog_feed()
    accepted = (audio.start_injection(IQ_CURRENT, frequency, amplitude, duration) if q_axis
                else audio.start(frequency, amplitude, duration))
    if not accepted:
        raise RuntimeError(f"start rejected: request_error={int(audio.request_error)}")

    try:
        deadline = time.monotonic() + duration + 2.0
        while time.monotonic() < deadline:
            status = int(audio.status)
            if axis.current_state == IDLE and status in (Status.COMPLETED, Status.STOPPED, Status.FAULT):
                if status != Status.COMPLETED:
                    raise RuntimeError(
                        f"Playback stopped: status={status}, reason={int(audio.stop_reason)}, "
                        f"audio_error={int(audio.error)}, axis_error=0x{int(axis.error):x}, "
                        f"motor_error=0x{int(axis.motor.error):x}, encoder_error=0x{int(axis.encoder.error):x}"
                    )
                print(
                    f"{frequency:g} Hz: {audio.elapsed_time:.3f} s, "
                    f"max audio update {audio.max_update_ticks} timer ticks; PWM disarmed"
                )
                return
            if watchdog_enabled:
                axis.watchdog_feed()
            time.sleep(0.015)
        raise TimeoutError("No terminal audio state before timeout")
    finally:
        if int(audio.status) not in (Status.COMPLETED, Status.STOPPED, Status.FAULT):
            audio.stop()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--serial-number", required=True)
    parser.add_argument("--confirm-bench", action="store_true",
                        help="Confirm the fixed, unloaded motor and low-current bench are ready")
    parser.add_argument("demo", choices=("single", "loud", *MELODY_PRESETS))
    args = parser.parse_args()
    if not args.confirm_bench:
        parser.error("Remove propellers and other loads, fix the motor, confirm low-current limits, then pass --confirm-bench")

    import odrive

    device = odrive.find_any(serial_number=args.serial_number, timeout=8)
    axis = device.axis0
    if args.demo == "single":
        play_note(axis, 80.0, 0.05, 0.20)
        return
    if args.demo == "loud":
        play_note(axis, 1760.0, 0.020, 0.22, q_axis=True)
        return

    # The host supplies the next note only after the preceding session disarms.
    # The firmware generates every sample within a note.
    q_axis = args.demo != "sequence"
    pitch, peak = MELODY_PRESETS[args.demo]
    beat_seconds = 0.36 if q_axis else 0.32
    max_hz = axis.motor_audio.maximum_iq_frequency if q_axis else axis.motor_audio.maximum_frequency
    highest_note = pitch * max(NOTE_HZ.values())
    if highest_note > max_hz:
        raise ValueError(f"The melody requires {highest_note:.1f} Hz, but this axis allows {max_hz:.1f} Hz")
    start_count = axis.encoder.shadow_count
    for note, beats in ODE_TO_JOY:
        # Keep the mechanical rest between notes and account for the 100 ms
        # static qualification before each one.
        play_note(axis, pitch * NOTE_HZ[note], peak, max(0.05, beat_seconds * beats - 0.10), q_axis=q_axis)
        if abs(axis.encoder.shadow_count - start_count) > axis.encoder.config.cpr // 200:
            raise RuntimeError("Encoder position drifted during the sequence")


if __name__ == "__main__":
    main()
