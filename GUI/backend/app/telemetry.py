import json
import time
from typing import List, Dict, Any

from .device_manager import (
    attach_or_get,
    forget,
    is_transport_error,
    get_attr_value,
    io_lock,
)
from . import lifecycle, workbench


def telemetry_session(ws, serial: str):
    """
    Per-connection loop carrying both the telemetry stream and request/response
    operations, so a single WebSocket replaces the old REST read/write/command
    calls and never contends with the stream on the USB device.

    Client -> server:
      {"action": "subscribe", "paths": [...], "interval_ms": 100}
      {"action": "update",   "paths": [...]}
      {"action": "interval", "interval_ms": 200}
      {"action": "ping"}
      {"action": "read",    "id": <n>, "paths": [...]}
      {"action": "write",   "id": <n>, "writes": [{path, value}]}
      {"action": "command", "id": <n>, "path": "...", "args": [...]}
    Server -> client:
      {"timestamp": <ms>, "data": { path: value | {error}, ... }}   (stream)
      {"id": <n>, "ok": true, "result": ...} | {"id": <n>, "ok": false, "error": ...}
    """
    paths: List[str] = []
    interval_ms = 200
    odrv = attach_or_get(serial)
    lock = io_lock(serial)

    owner = object()
    next_sample = time.monotonic()
    try:
        while ws.connected:
            lifecycle.note_telemetry_activity()
            timeout = min(0.25, max(0, next_sample - time.monotonic())) if paths else 0.25
            msg_raw = ws.receive(timeout=timeout)
            if msg_raw:
                try:
                    msg = json.loads(msg_raw)
                except (TypeError, ValueError):
                    ws.send(json.dumps({"error": "invalid_json"}))
                    continue
                action = msg.get("action")
                if action in ("subscribe", "update"):
                    new_paths = msg.get("paths") or []
                    if not isinstance(new_paths, list):
                        ws.send(json.dumps({"error": "paths_must_be_list"}))
                        continue
                    paths = list(dict.fromkeys(path for path in new_paths if isinstance(path, str)))
                    interval = msg.get("interval_ms")
                    if isinstance(interval, int) and 10 <= interval <= 2000:
                        interval_ms = interval
                    ws.send(json.dumps({"ack": action, "count": len(paths), "interval_ms": interval_ms}))
                elif action == "ping":
                    ws.send(json.dumps({"ack": "pong"}))
                elif action in ("read", "write", "command", "workbench"):
                    ws.send(json.dumps(_handle_request(odrv, serial, owner, lock, msg)))
            if paths and time.monotonic() >= next_sample:
                with lock:
                    try:
                        data = workbench.poll_values(odrv, paths)
                    except Exception as exc:
                        if is_transport_error(exc):
                            forget(serial, odrv)
                        raise
                ws.send(json.dumps({"timestamp": int(time.time() * 1000), "data": data}))
                next_sample = time.monotonic() + interval_ms / 1000.0
    finally:
        workbench.release(serial, owner)


def _handle_request(odrv, serial, owner, lock, msg: Dict[str, Any]) -> Dict[str, Any]:
    """Run a read/write/command request under the device lock and return a
    response frame keyed by the client-supplied id."""
    rid = msg.get("id")
    action = msg.get("action")
    try:
        if action == "workbench":
            result = workbench.operation(odrv, serial, owner, msg)
            if msg.get("operation") == "flash_save":
                forget(serial, odrv)
            return {"id": rid, "ok": True, "result": result}
        with lock:
            if action == "read":
                out: Dict[str, Any] = {}
                for p in (msg.get("paths") or []):
                    try:
                        out[p] = get_attr_value(odrv, p)
                    except Exception as e:
                        out[p] = {"error": str(e)}
                return {"id": rid, "ok": True, "result": out}
            if action == "write":
                results = workbench.write_batch(odrv, serial, msg.get("writes") or [])
                return {"id": rid, "ok": True, "result": results}
            path = msg.get("path")
            if not path:
                return {"id": rid, "ok": False, "error": "path required"}
            result = workbench.manual_command(odrv, serial, path, msg.get("args") or [])
            return {"id": rid, "ok": True, "result": result}
    except Exception as e:
        return {"id": rid, "ok": False, "error": str(e)}
