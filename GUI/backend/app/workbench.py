"""Confirmed axis operations and host-timestamped test capture for v0.5.6."""

import asyncio
import csv
import io
import json
import math
import threading
import time
import uuid
import zipfile
from datetime import datetime, timezone

from . import device_manager as devices

AXIS = "axis0."
STATE = AXIS + "current_state"
ARMED = AXIS + "motor.is_armed"
POS = AXIS + "encoder.pos_estimate"
VEL = AXIS + "encoder.vel_estimate"
READY = AXIS + "encoder.is_ready"
CALIBRATED = AXIS + "motor.is_calibrated"
MODE = AXIS + "controller.config.control_mode"
INPUT_MODE = AXIS + "controller.config.input_mode"
INPUT_POS = AXIS + "controller.input_pos"
INPUT_VEL = AXIS + "controller.input_vel"
INPUT_TORQUE = AXIS + "controller.input_torque"
CURRENT_LIMIT = AXIS + "motor.config.current_lim"
VEL_LIMIT = AXIS + "controller.config.vel_limit"
TRAJ = tuple(AXIS + "trap_traj.config." + k for k in ("vel_limit", "accel_limit", "decel_limit"))
ERRORS = ("error", AXIS + "error", AXIS + "motor.error", AXIS + "encoder.error", AXIS + "controller.error")
WATCH = (AXIS + "config.watchdog_timeout", AXIS + "config.enable_watchdog")
CONFIG = (
    MODE, INPUT_MODE, VEL_LIMIT, CURRENT_LIMIT, *TRAJ,
    *(AXIS + "controller.config." + k for k in ("pos_gain", "vel_gain", "vel_integrator_gain", "vel_limit_tolerance",
                                               "enable_vel_limit", "enable_overspeed_error", "circular_setpoints")),
    *(AXIS + "motor.config." + k for k in ("current_control_bandwidth", "requested_current_range", "torque_constant",
                                         "phase_resistance", "phase_inductance", "pole_pairs")),
    *(AXIS + "encoder.config." + k for k in ("bandwidth", "cpr", "use_index")),
    "config.dc_bus_undervoltage_trip_level", "config.dc_bus_overvoltage_trip_level",
)
SIGNALS = {
    "state": STATE, "armed": ARMED, "pos": POS, "vel": VEL,
    "pos_setpoint": AXIS + "controller.pos_setpoint",
    "vel_setpoint": AXIS + "controller.vel_setpoint",
    "iq": AXIS + "motor.current_control.Iq_measured",
    "iq_setpoint": AXIS + "motor.current_control.Iq_setpoint",
    "shadow_count": AXIS + "encoder.shadow_count",
    "trajectory_done": AXIS + "controller.trajectory_done",
    "vbus": "vbus_voltage", "fet": AXIS + "motor.fet_thermistor.temperature",
    "device_error": ERRORS[0], "axis_error": ERRORS[1], "motor_error": ERRORS[2],
    "encoder_error": ERRORS[3], "controller_error": ERRORS[4],
}
ERROR_COLUMNS = tuple(SIGNALS)[-5:]
SAMPLE_PERIOD = 0.004  # Requested host interval, actual rate computed from timestamps.
MAX_GAP = 0.025
IDLE = 1
CLOSED_LOOP = 8

_runs = {}
_config_changes = {}
_pending_saves = {}
_fault_records = {}


def _runtime(odrv, coroutine):
    future = asyncio.run_coroutine_threadsafe(
        asyncio.wait_for(coroutine, 0.35), odrv._loop
    )
    try:
        return future.result(timeout=0.6)
    except TimeoutError:
        future.cancel()
        raise


def read(odrv, paths):
    paths = list(paths)
    if not paths:
        return {}
    if "_dev" in vars(odrv):
        return dict(zip(paths, _runtime(odrv, odrv._dev.read_multiple(paths))))
    return {path: devices.get_attr_value(odrv, path) for path in paths}


def poll_values(odrv, paths):
    if "_dev" not in vars(odrv):
        return devices.batch_read(odrv, paths)
    available = [path for path in paths if path in odrv._dev.properties]
    return {**{path: {"error": "属性不可用"} for path in paths if path not in odrv._dev.properties},
            **{path: clean(value) for path, value in read(odrv, available).items()}}


def write(odrv, path, value):
    if "_dev" in vars(odrv):
        _runtime(odrv, odrv._dev.write(path, value))
    else:
        devices.set_attr_value(odrv, path, value)


def call(odrv, path, *args):
    if "_dev" in vars(odrv):
        return _runtime(odrv, odrv._dev.call_function(path, *args))
    return devices.invoke(odrv, path, args)


def number(value):
    if isinstance(value, bool) or not isinstance(value, (int, float)) or not math.isfinite(value):
        raise ValueError("需要有限数值")
    return value


def same(a, b):
    if type(a) is bool or type(b) is bool:
        return a is b
    if isinstance(a, (float, int)) and isinstance(b, (float, int)):
        return math.isclose(a, b, rel_tol=2e-6, abs_tol=1e-9)
    if isinstance(a, float) and math.isinf(a):
        return str(a) == b
    return a == b


def snapshot(odrv):
    paths = (STATE, ARMED, POS, READY, CALIBRATED, "vbus_voltage", "fw_version_minor",
             AXIS + "config.enable_sensorless_mode", AXIS + "config.enable_step_dir", *CONFIG, *ERRORS)
    state = read(odrv, paths)
    if state["fw_version_minor"] != 5:
        raise ValueError("该操作需要 ODrive 0.5.x 工作台接口")
    return state


def idle(odrv, both=False):
    paths = [STATE, ARMED]
    if both:
        paths.extend(("axis1.current_state", "axis1.motor.is_armed"))
    state = list(read(odrv, paths).values())
    if state != ([IDLE, False] * (2 if both else 1)):
        raise ValueError("请先停止，并确认轴已空闲且断使能")


def require_motion(state, mode=None):
    if any(state[p] != 0 for p in ERRORS):
        raise ValueError("设备有锁存故障，请先检查并清除错误")
    if not state[READY] or not state[CALIBRATED]:
        raise ValueError("请先确认电机校准值有效且编码器偏置就绪")
    for key in (AXIS + "motor.config.phase_resistance", AXIS + "motor.config.phase_inductance"):
        if number(state[key]) <= 0:
            raise ValueError("电机校准读数无效")
    require_power(state)
    active_mode = state[MODE]
    if active_mode not in (1, 2, 3) or (mode is not None and mode != active_mode):
        raise ValueError("设备控制模式与所选模式不一致，请回到空闲后应用")
    if state[INPUT_MODE] != (5 if active_mode == 3 else 1):
        raise ValueError("位置模式须使用梯形轨迹，速度和转矩模式须使用直通输入")
    if not all(state[AXIS + "controller.config." + k] for k in ("enable_vel_limit", "enable_overspeed_error")):
        raise ValueError("请启用速度限制和超速保护")
    if any(state[p] for p in (AXIS + "config.enable_sensorless_mode", AXIS + "config.enable_step_dir",
                              AXIS + "controller.config.circular_setpoints")):
        raise ValueError("工作台需要编码器闭环、线性位置和独立目标输入")
    if number(state[CURRENT_LIMIT]) <= 0 or number(state[VEL_LIMIT]) <= 0:
        raise ValueError("当前电流或速度限制无效")
    if number(state[AXIS + "controller.config.vel_limit_tolerance"]) < 1:
        raise ValueError("超速保护倍率无效")
    if active_mode == 3 and (not 0 < number(state[TRAJ[0]]) <= state[VEL_LIMIT]
                             or not all(number(state[p]) > 0 for p in TRAJ[1:])):
        raise ValueError("请检查轨迹限速及加减速")


def require_power(state):
    minimum = number(state["config.dc_bus_undervoltage_trip_level"])
    maximum = number(state["config.dc_bus_overvoltage_trip_level"])
    if maximum > 18 or not minimum < number(state["vbus_voltage"]) < min(maximum, 16.8):
        raise ValueError("请检查 X2212 的母线电压及过压、欠压阈值")


def neutral(odrv, pos):
    inputs = {INPUT_POS: number(pos), INPUT_VEL: 0, INPUT_TORQUE: 0}
    for path, value in inputs.items():
        write(odrv, path, value)
    actual = read(odrv, inputs)
    if any(not same(actual[path], value) for path, value in inputs.items()):
        raise ValueError("位置、速度或转矩的初始输入未确认")


def wait_axis(odrv, target, armed, armed_path=ARMED):
    errors = ERRORS if target != IDLE else ()
    deadline = time.monotonic() + 0.85
    while time.monotonic() < deadline:
        values = read(odrv, (STATE, armed_path, *errors))
        if any(values[p] for p in errors):
            raise ValueError("请求被保护拒绝，请检查故障码")
        if values[STATE] == target and values[armed_path] == armed:
            return
        time.sleep(0.015)
    raise TimeoutError("设备未确认目标轴状态")


def arm(odrv, state, mode=None):
    require_motion(state, mode)
    if state[STATE] != IDLE or state[ARMED]:
        raise ValueError("只允许从空闲进入闭环")
    neutral(odrv, state[POS])
    try:
        write(odrv, AXIS + "requested_state", CLOSED_LOOP)
        wait_axis(odrv, CLOSED_LOOP, True)
    except Exception:
        try:
            write(odrv, AXIS + "requested_state", IDLE)
            wait_axis(odrv, IDLE, False)
        except Exception as stop_error:
            raise ValueError(f"使能与停止均未确认，请检查台架：{stop_error}") from stop_error
        raise


def target(odrv, args):
    state = snapshot(odrv)
    mode = args["mode"]
    require_motion(state, mode)
    if (state[STATE], state[ARMED]) != (CLOSED_LOOP, True):
        raise ValueError("请先使能并等待板卡确认闭环")
    value = number(args["value"])
    if mode == 3:
        pos = number(state[POS])
        if args.get("relative"):
            value += pos
        elif abs(pos - number(args["origin"])) > 0.005:
            raise ValueError("当前位置与预览已偏离，请重新确认位移")
        if abs(value - pos) > 1.0:
            raise ValueError("单次位置指令限 1 圈")
        path = INPUT_POS
    elif mode == 2:
        if abs(value) > 0.8 * state[VEL_LIMIT]:
            raise ValueError("速度目标超过当前上限的 80%")
        path = INPUT_VEL
    else:
        if abs(value) > state[CURRENT_LIMIT] * number(state[AXIS + "motor.config.torque_constant"]):
            raise ValueError("转矩目标超过相电流限制对应的估算值")
        path = INPUT_TORQUE
    write(odrv, path, value)
    actual = read(odrv, (path,))[path]
    if not same(actual, value):
        raise ValueError("目标写入后的读数与请求不一致")
    return actual


def active(serial):
    run = _runs.get(serial)
    return bool(run and not run.finished)


def write_batch(odrv, serial, writes):
    """Apply configuration only while idle, recording changes for Flash review."""
    if active(serial):
        raise ValueError("测试、采集或停止进行中")
    config_paths = [item["path"] for item in writes if ".config." in f".{item.get('path', '')}."]
    managed = devices.get_attr_value(odrv, "fw_version_minor") == 5
    if config_paths and managed:
        idle(odrv, both=True)
    if managed and any(item.get("path") in (MODE, INPUT_MODE) for item in writes):
        neutral(odrv, read(odrv, (POS,))[POS])
    changes = _config_changes.setdefault(serial, {})
    results = []
    for item in writes:
        path, value = item.get("path"), item.get("value")
        try:
            if not path:
                raise ValueError("缺少参数路径")
            if managed and path.endswith((".requested_state", ".input_pos", ".input_vel", ".input_torque")):
                raise ValueError("请用工作台的使能、停止、校准或目标命令")
            if managed and path in ("axis1.controller.config.control_mode", "axis1.controller.config.input_mode"):
                raise ValueError("工作台仅操作轴 0")
            if path in config_paths and path not in changes:
                changes[path] = devices.get_attr_value(odrv, path)
            devices.set_attr_value(odrv, path, value)
            actual = devices.get_attr_value(odrv, path)
            if not same(actual, value) and not same(value, actual):
                raise ValueError(f"写入后读数为 {actual}")
            results.append({"path": path, "status": "ok", "value": actual})
        except Exception as exc:
            results.append({"path": path, "status": "error", "error": str(exc)})
            break
    return results


def stop(odrv, serial):
    run = _runs.get(serial) if active(serial) else None
    if run:
        if run.kind == "test":
            run.cancel.set()
        run.event("停止输出已请求")
    armed_path = AXIS + "is_armed" if read(odrv, ("fw_version_minor",))["fw_version_minor"] == 6 else ARMED
    write(odrv, AXIS + "requested_state", IDLE)
    wait_axis(odrv, IDLE, False, armed_path)
    if run:
        run.event("已确认停止输出")
    return {"state": IDLE, "armed": False}


def flash_preview(odrv, serial):
    idle(odrv, both=True)
    changes = _config_changes.get(serial, {})
    values = read(odrv, changes)
    return [{"path": path, "before": before, "after": clean(values[path])}
            for path, before in changes.items() if not same(before, values[path])]


def clean(value):
    if isinstance(value, float) and not math.isfinite(value):
        return None if math.isnan(value) else ("Infinity" if value > 0 else "-Infinity")
    return value


def save(odrv, serial, expected):
    current = flash_preview(odrv, serial)
    if not current or current != expected:
        raise ValueError("没有待保存的改动，或参数已变化，请重新预览")
    uptime = read(odrv, ("system_stats.uptime",))["system_stats.uptime"] / 1000
    if uptime < 0.75:
        raise ValueError("设备刚启动，请等待片刻后保存")
    _pending_saves[serial] = (time.monotonic(), uptime, current)
    try:
        if call(odrv, "save_configuration") is False:
            raise ValueError("固件拒绝保存，检查两轴是否已断使能")
    except Exception as exc:
        if not devices.is_transport_error(exc):
            _pending_saves.pop(serial, None)
            raise
        # v0.5.6 resets before the command response can be returned.
        return {"status": "disconnected"}
    return {"status": "received"}


def verify_saved(odrv, serial, diff):
    pending = _pending_saves.get(serial)
    if pending is None or diff != pending[2]:
        raise ValueError("找不到对应的保存请求，请重新预览")
    sent_at, previous_uptime, _ = pending
    values = read(odrv, ("system_stats.uptime", *(item["path"] for item in diff)))
    elapsed = time.monotonic() - sent_at
    new_uptime = number(values["system_stats.uptime"]) / 1000
    if new_uptime > min(elapsed + 0.25, elapsed + previous_uptime - 0.5):
        raise ValueError("未确认设备重启，保存结果未验证")
    mismatches = [item["path"] for item in diff if not same(clean(values[item["path"]]), item["after"])]
    if mismatches:
        raise ValueError("重启后读回不一致：" + ", ".join(mismatches))
    changes = _config_changes.get(serial, {})
    for item in diff:
        changes.pop(item["path"], None)
    _pending_saves.pop(serial, None)
    return {"verified": len(diff)}


def test_parameters(state):
    require_motion(state, 3)
    if state[STATE] != IDLE or state[ARMED]:
        raise ValueError("往返测试需要从空闲开始")
    if not 9 < state["vbus_voltage"] < 15 or state["config.dc_bus_overvoltage_trip_level"] > 15:
        raise ValueError("空载测试需要 12 V 台架与 15 V 过压保护")
    if (state[CURRENT_LIMIT] > 1.000002 or not 0 < number(state[TRAJ[0]]) <= 0.200001
            or not all(0 < number(state[p]) <= 0.400001 for p in TRAJ[1:])):
        raise ValueError("空载测试要求运行限流 ≤ 1 A、轨迹限速 ≤ 0.2 圈/秒、加减速 ≤ 0.4 圈/秒²")
    return {path: clean(state[path]) for path in CONFIG}


class Capture:
    def __init__(self, serial, owner, kind, state, duration=None):
        self.id = uuid.uuid4().hex
        self.serial = serial
        self.owner = owner
        self.kind = kind
        self.duration = duration
        self.config = {path: clean(state[path]) for path in CONFIG}
        self.origin = number(state[POS])
        self.started_at = datetime.now(timezone.utc).isoformat()
        self.clock_start = time.monotonic()
        self.rows = []
        self.events = []
        self.holds = []
        self.cancel = threading.Event()
        self.finished = False
        self.status = "running"
        self.phase = "准备"
        self.reason = ""
        self.metrics = None
        self.stop_confirmed = None

    def event(self, label):
        self.events.append({"t": round(time.monotonic() - self.clock_start, 6), "label": label})

    def take(self, odrv, phase):
        before = time.monotonic()
        values = read(odrv, SIGNALS.values())
        stamp = (before + time.monotonic()) * 0.5 - self.clock_start
        row = {key: clean(values[path]) for key, path in SIGNALS.items()}
        row.update(t=round(stamp, 6), phase=phase)
        self.rows.append(row)
        if any(row[k] and (len(self.rows) == 1 or not self.rows[-2][k]) for k in ERROR_COLUMNS):
            self.event("保护触发")
        return row

    def status_frame(self):
        return {"id": self.id, "kind": self.kind, "status": self.status,
                "phase": self.phase, "reason": self.reason, "samples": len(self.rows),
                "elapsed": self.rows[-1]["t"] if self.rows else 0,
                "metrics": self.metrics}

    def detail(self, window=None):
        end = self.rows[-1]["t"] if self.rows else 0
        if window == "latest":
            window = (max(0, end - 2), end)
        elif isinstance(window, int) and 0 <= window < len(self.holds):
            hold = self.holds[window]
            window = (hold["start"], hold["end"], hold["direction"])
        rows = self.rows if not isinstance(window, tuple) else [
            row for row in self.rows if window[0] <= row["t"] <= window[1]
            and (len(window) == 2 or row["phase"] == window[2])
        ]
        interval = max(1, math.ceil(len(rows) / 1000))
        preview = rows[::interval]
        if rows and preview[-1] is not rows[-1]:
            preview.append(rows[-1])
        return {**self.status_frame(), "preview": preview, "events": self.events,
                "config": self.config, "origin": self.origin, "preview_stride": interval}

    def summary(self):
        rows = self.rows
        times = [row["t"] for row in rows]
        span = times[-1] - times[0] if len(times) > 1 else 0
        gaps = [b - a for a, b in zip(times, times[1:])]
        def peak_to_peak(data):
            return max(data) - min(data) if data else None
        def numeric(key):
            return [row[key] for row in rows if isinstance(row[key], (float, int))]
        tracking = [row for row in rows if row["phase"] in ("outbound", "hold_out", "return", "hold_return")]
        errors = {}
        for row in rows:
            for key in ERROR_COLUMNS:
                errors[key] = errors.get(key, 0) | int(row[key] or 0)
        return {
            "rate_hz": round(len(gaps) / span, 1) if span else 0,
            "max_gap_ms": round(1000 * max(gaps), 2) if gaps else None,
            "gap_count": sum(gap > MAX_GAP for gap in gaps),
            "iq_peak": max((abs(row["iq"]) for row in rows
                            if row["armed"] and row["iq"] is not None), default=None),
            "fet_max": max(numeric("fet"), default=None),
            "position_pp": peak_to_peak([r["pos_setpoint"] - r["pos"] for r in tracking
                                         if r["pos_setpoint"] is not None and r["pos"] is not None]),
            "holds": self.holds,
            "errors": errors,
            "stop_confirmed": self.stop_confirmed,
        }

    def archive(self):
        data = io.BytesIO()
        with zipfile.ZipFile(data, "w", compression=zipfile.ZIP_DEFLATED) as bundle:
            csv_text = io.StringIO()
            writer = csv.DictWriter(csv_text, fieldnames=("t", "phase", *SIGNALS))
            writer.writeheader()
            writer.writerows(self.rows)
            bundle.writestr("telemetry.csv", csv_text.getvalue())
            bundle.writestr("run.json", json.dumps({
                **self.status_frame(), "serial": self.serial, "axis": 0, "origin": self.origin,
                "started_at_utc": self.started_at, "events": self.events, "config": self.config,
                "timebase": "host monotonic timestamp, midpoint of USB request",
            }, ensure_ascii=False, indent=2))
        return data.getvalue()


class Cancelled(Exception):
    pass


def run_capture(odrv, run, lock):
    owns_axis = False
    watchdog = None
    desired = "completed"
    started = time.monotonic()
    try:
        if run.kind == "test":
            with lock:
                if run.cancel.is_set():
                    raise Cancelled()
                state = snapshot(odrv)
                test_parameters(state)
                run.origin = number(state[POS])
                run.config = {path: clean(state[path]) for path in CONFIG}
                watchdog = read(odrv, WATCH)
                owns_axis = True
                write(odrv, WATCH[0], 0.5)
                call(odrv, AXIS + "watchdog_feed")
                write(odrv, WATCH[1], True)
                arm(odrv, state, 3)
                run.event("闭环已确认")
                run.take(odrv, "armed")
                write(odrv, INPUT_POS, run.origin + 0.1)
                run.event("正向 +0.1 圈")
            phase = "outbound"
        else:
            phase = "recording"
            run.event("开始独立采集")
        command_time = time.monotonic()
        next_feed = command_time
        next_sample = command_time
        overspeed = (run.config[VEL_LIMIT] * run.config[AXIS + "controller.config.vel_limit_tolerance"]
                     if owns_axis else None)
        hold_start = 0.0
        hold_values = []
        while not run.cancel.is_set():
            tick = time.monotonic()
            if tick - started >= (25 if owns_axis else run.duration):
                if owns_axis:
                    raise TimeoutError("往返测试超时")
                break
            with lock:
                if run.cancel.is_set():
                    raise Cancelled()
                row = run.take(odrv, phase)
                if owns_axis:
                    if any(row[key] for key in ERROR_COLUMNS):
                        raise ValueError("设备保护触发，已保留故障前后的数据")
                    if row["state"] != CLOSED_LOOP or not row["armed"]:
                        raise ValueError("轴退出闭环")
                    if (not 9 < number(row["vbus"]) < 15 or number(row["fet"]) >= 50
                            or abs(number(row["pos"]) - run.origin) > 0.16
                            or abs(number(row["vel"])) > overspeed or abs(number(row["iq"])) > 1.5):
                        raise ValueError("运行读数越出空载测试范围")
                    if tick >= next_feed:
                        call(odrv, AXIS + "watchdog_feed")
                        next_feed = tick + 0.09
                    if phase in ("outbound", "return") and tick - command_time >= 0.12 and row["trajectory_done"]:
                        phase = "hold_out" if phase == "outbound" else "hold_return"
                        hold_start, hold_values = tick, []
                        run.event("开始保持 2 秒")
                    elif phase in ("hold_out", "hold_return"):
                        hold_values.append(number(row["iq"]))
                        if tick - hold_start >= 2:
                            run.holds.append({"direction": phase, "samples": len(hold_values),
                                              "iq_pp": max(hold_values) - min(hold_values),
                                              "start": hold_start - run.clock_start, "end": row["t"]})
                            if phase == "hold_return":
                                break
                            phase = "return"
                            write(odrv, INPUT_POS, run.origin)
                            command_time = time.monotonic()
                            run.event("返回起点")
            run.phase = {"outbound": "正向移动", "hold_out": "保持目标", "return": "返回起点",
                         "hold_return": "保持起点", "recording": "独立采集"}[phase]
            next_sample += SAMPLE_PERIOD
            now = time.monotonic()
            if next_sample < now:
                next_sample += math.ceil((now - next_sample) / SAMPLE_PERIOD) * SAMPLE_PERIOD
            run.cancel.wait(max(0, next_sample - now))
        if run.cancel.is_set():
            raise Cancelled()
    except Cancelled:
        desired, run.reason = "cancelled", "已请求取消"
        run.event("取消请求")
    except Exception as exc:
        desired, run.reason = "failed", str(exc)
        run.event("测试或采集异常")
    finally:
        if owns_axis:
            try:
                with lock:
                    write(odrv, AXIS + "requested_state", IDLE)
                    wait_axis(odrv, IDLE, False)
                    run.stop_confirmed = True
                    run.event("已确认停止输出")
                    write(odrv, WATCH[1], False)
                    write(odrv, WATCH[0], watchdog[WATCH[0]])
                    if watchdog[WATCH[1]]:
                        call(odrv, AXIS + "watchdog_feed")
                        write(odrv, WATCH[1], True)
                    run.take(odrv, "stopped")
            except Exception as exc:
                desired = "failed"
                run.reason = "；".join(filter(None, (run.reason, f"停止或恢复设置未确认：{exc}")))
                run.event("停止或看门狗设置未确认")
        run.metrics = run.summary()
        run.status, run.phase = desired, ""
        run.finished = True


def get_run(serial, run_id=None):
    run = _runs.get(serial)
    if not run or (run_id and run.id != run_id):
        raise ValueError("找不到该测试或采集记录")
    return run


def release(serial, owner):
    run = _runs.get(serial)
    if run and run.owner is owner and not run.finished:
        run.cancel.set()


def operation(odrv, serial, owner, args):
    kind = args.get("operation")
    lock = devices.io_lock(serial)
    if kind == "run_status":
        run = _runs.get(serial)
        return run.status_frame() if run else None
    if kind == "run_detail":
        run = get_run(serial, args.get("run_id"))
        return run.detail(args.get("window"))
    if kind == "run_cancel":
        get_run(serial, args.get("run_id")).cancel.set()
        return
    if kind == "fault_record":
        return _fault_records.get(serial)
    if kind == "stop":
        run = _runs.get(serial)
        if run and not run.finished and run.kind == "test":
            run.cancel.set()
        with lock:
            return stop(odrv, serial)
    with lock:
        run = _runs.get(serial)
        recording = run and not run.finished and run.kind == "record"
        if active(serial) and not (recording and kind in ("arm", "target")):
            raise ValueError("请先结束本次测试或采集")
        if kind == "arm":
            arm(odrv, snapshot(odrv), args.get("mode"))
            if recording:
                run.event("闭环已确认")
            return {"state": CLOSED_LOOP, "armed": True}
        if kind == "target":
            value = target(odrv, args)
            if recording:
                run.event("目标已读回")
            return value
        if kind == "clear":
            idle(odrv)
            paths = (*ERRORS, STATE, MODE, INPUT_MODE, POS, VEL, "vbus_voltage",
                     INPUT_POS, INPUT_VEL, INPUT_TORQUE, CURRENT_LIMIT, VEL_LIMIT, SIGNALS["iq_setpoint"])
            record = {"time": datetime.now(timezone.utc).isoformat(),
                      "before": {p: clean(v) for p, v in read(odrv, paths).items()}, "cleared": False}
            _fault_records[serial] = record
            try:
                call(odrv, "clear_errors")
                record["after"] = read(odrv, ERRORS)
                record["cleared"] = not any(record["after"].values())
            except Exception as exc:
                record["error"] = str(exc)
            return record
        if kind == "calibrate":
            idle(odrv, both=True)
            state = snapshot(odrv)
            require_power(state)
            if any(state[p] for p in ERRORS):
                raise ValueError("请先处理锁存故障")
            mode = args.get("state")
            if mode not in (4, 7):
                raise ValueError("未知校准步骤")
            if mode == 7 and not state[CALIBRATED]:
                raise ValueError("请先确认电机校准参数有效")
            neutral(odrv, state[POS])
            try:
                write(odrv, AXIS + "requested_state", mode)
                wait_axis(odrv, mode, True)
            except Exception:
                stop(odrv, serial)
                raise
            return {"state": mode}
        if kind == "flash_preview":
            return flash_preview(odrv, serial)
        if kind == "flash_save":
            return save(odrv, serial, args.get("expected"))
        if kind == "flash_verify":
            return verify_saved(odrv, serial, args["expected"])
        if kind in ("test_preview", "test", "record"):
            state = snapshot(odrv)
            if kind != "record":
                config = test_parameters(state)
                if kind == "test_preview":
                    return {"config": config, "origin": state[POS]}
                if args.get("expected") != config or abs(number(args.get("origin")) - number(state[POS])) > 0.005:
                    raise ValueError("轴位置或测试参数已变化，请重新预览")
            duration = None
            if kind == "record":
                duration = number(args.get("duration"))
                if not 1 <= duration <= 305:
                    raise ValueError("独立采集时长须为 1–305 秒")
            run = Capture(serial, owner, kind, state, duration)
            _runs[serial] = run
            threading.Thread(target=run_capture, args=(odrv, run, lock), daemon=True).start()
            return run.status_frame()
    raise ValueError("未知工作台操作")


def manual_command(odrv, serial, path, args):
    if active(serial):
        raise ValueError("请先结束本次测试或采集")
    if devices.get_attr_value(odrv, "fw_version_minor") == 5:
        if path == "save_configuration":
            raise ValueError("请在参数配置页预览并保存")
        if path in ("clear_errors", "axis0.clear_errors"):
            raise ValueError("请在总览清除错误并保留现场")
        if path.endswith((".move_incremental", ".watchdog_feed")):
            raise ValueError("请用工作台的目标或测试命令")
    return devices.invoke(odrv, path, args)
