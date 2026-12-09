import csv
import io
import json
import time
import unittest
import zipfile
from unittest.mock import patch
from uuid import uuid4

from app import workbench as bench
from app.app import create_app
from app.mock_odrive import MockODrive


class WorkbenchTest(unittest.TestCase):
    def setUp(self):
        self.device = MockODrive()
        self.serial = uuid4().hex
        self.owner = object()

    def operate(self, operation, **kwargs):
        return bench.operation(self.device, self.serial, self.owner, {"operation": operation, **kwargs})

    def test_fault_blocks_arm_and_snapshot_survives_failed_clear(self):
        self.device.axis0.controller.error = 1
        with self.assertRaisesRegex(ValueError, "锁存故障"):
            self.operate("arm", mode=3)
        with patch.object(bench, "call", side_effect=ConnectionError("USB disconnected")):
            incident = self.operate("clear")
        self.assertFalse(incident["cleared"])
        self.assertEqual(incident["before"]["axis0.controller.error"], 1)
        self.assertEqual(self.operate("fault_record"), incident)
        self.assertTrue(self.operate("clear")["cleared"])

    def test_arm_neutralizes_and_targets_are_bounded(self):
        self.device.axis0.controller.input_pos = 9
        self.device.axis0.controller.input_vel = 3
        self.device.axis0.controller.input_torque = 1
        self.assertEqual(self.operate("arm", mode=3), {"state": 8, "armed": True})
        inputs = bench.read(self.device, (bench.INPUT_POS, bench.INPUT_VEL, bench.INPUT_TORQUE))
        self.assertEqual(list(inputs.values()), [0, 0, 0])
        with self.assertRaisesRegex(ValueError, "预览"):
            self.operate("target", mode=3, value=0.1, origin=-0.1)
        with self.assertRaisesRegex(ValueError, "1 圈"):
            self.operate("target", mode=3, value=1.01, relative=True)
        self.assertAlmostEqual(self.operate("target", mode=3, value=0.1, relative=True), 0.1)
        self.assertEqual(self.operate("stop"), {"state": 1, "armed": False})

    def test_flash_requires_the_preview_and_a_reboot(self):
        self.device._store["__boot"] -= 5
        bench.write_batch(self.device, self.serial, [{"path": bench.TRAJ[1], "value": 0.2}])
        diff = self.operate("flash_preview")
        self.assertEqual(diff, [{"path": bench.TRAJ[1], "before": 0.1, "after": 0.2}])
        with self.assertRaisesRegex(ValueError, "重新预览"):
            self.operate("flash_save", expected=[])
        with patch.object(bench, "call", return_value=True):
            self.operate("flash_save", expected=diff)
        with self.assertRaisesRegex(ValueError, "未确认设备重启"):
            self.operate("flash_verify", expected=diff)
        self.operate("flash_save", expected=diff)
        self.assertEqual(self.operate("flash_verify", expected=diff), {"verified": 1})
        self.assertFalse(self.device.axis0.encoder.is_ready)
        self.assertEqual(self.operate("flash_preview"), [])

    def test_capture_archive_contains_holds_and_raw_samples(self):
        for path in bench.TRAJ[1:]:
            bench.write(self.device, path, 0.4)
        preview = self.operate("test_preview")
        status = self.operate("test", expected=preview["config"], origin=preview["origin"])
        run = bench.get_run(self.serial, status["id"])
        self.addCleanup(run.cancel.set)
        deadline = time.monotonic() + 12
        while not run.finished and time.monotonic() < deadline:
            time.sleep(0.04)
        self.assertEqual(run.status, "completed", run.reason)
        self.assertTrue(run.metrics["stop_confirmed"])
        self.assertEqual(len(run.metrics["holds"]), 2)
        self.assertTrue(all(hold["end"] - hold["start"] >= 2 for hold in run.metrics["holds"]))
        self.assertLess(run.metrics["position_pp"], 0.01)
        self.assertEqual(run.metrics["errors"], dict.fromkeys(bench.ERROR_COLUMNS, 0))
        self.assertFalse(self.device.axis0.config.enable_watchdog)
        detail = self.operate("run_detail", run_id=run.id, window=0)
        self.assertGreater(len(detail["preview"]), 20)
        self.assertTrue(all(row["phase"] == "hold_out" for row in detail["preview"]))
        response = create_app().test_client().get(f"/api/devices/{self.serial}/runs/{run.id}/archive")
        self.assertEqual(response.status_code, 200)
        with zipfile.ZipFile(io.BytesIO(response.data)) as bundle:
            metadata = json.loads(bundle.read("run.json"))
            rows = list(csv.DictReader(io.StringIO(bundle.read("telemetry.csv").decode())))
        self.assertEqual(metadata["config"], preview["config"])
        self.assertEqual(len(rows), metadata["samples"])
        self.assertIn("iq_setpoint", rows[0])
        self.assertEqual(rows[-1]["phase"], "stopped")

    def test_disconnect_cancels_record_without_arming(self):
        status = self.operate("record", duration=10)
        run = bench.get_run(self.serial, status["id"])
        self.addCleanup(run.cancel.set)
        bench.release(self.serial, self.owner)
        deadline = time.monotonic() + 1
        while not run.finished and time.monotonic() < deadline:
            time.sleep(0.01)
        self.assertEqual(run.status, "cancelled")
        self.assertEqual(self.device.axis0.current_state, 1)
        self.assertFalse(self.device.axis0.motor.is_armed)


if __name__ == "__main__":
    unittest.main()
