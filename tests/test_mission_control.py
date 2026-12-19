"""Offline qualification for Mission Control; no network or hardware."""
import importlib.util
import json
import tempfile
import unittest
from datetime import datetime, timedelta, timezone
from pathlib import Path

spec = importlib.util.spec_from_file_location(
    "mission_control", Path(__file__).resolve().parents[1] / "tools/mission_control.py")
mc = importlib.util.module_from_spec(spec)
spec.loader.exec_module(mc)

class SnapshotTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.path = Path(self.tmp.name) / "status.json"

    def sample(self, age=5, radio_age=5, **extra):
        now = datetime.now(timezone.utc)
        data = dict(state="ONLINE", checked=(now-timedelta(seconds=age)).isoformat(),
                    probes=6, passed=6, rtt_ms=97.3,
                    radio_checked=(now-timedelta(seconds=radio_age)).isoformat(),
                    radio=dict(rssi_dbm=-52, channel=44, band="5 GHz",
                               nexus_reported="NOT_REPORTED"), history=[])
        data.update(extra)
        self.path.write_text(json.dumps(data))
        return mc.snapshot(self.path)

    def test_fresh(self):
        d = self.sample()
        self.assertTrue(d["fresh"])
        self.assertTrue(d["radio_fresh"])
        self.assertEqual(d["passed"], 6)

    def test_stale(self):
        self.assertFalse(self.sample(age=120)["fresh"])

    def test_future(self):
        self.assertFalse(self.sample(age=-120)["fresh"])

    def test_independent_radio(self):
        d = self.sample(radio_age=120)
        self.assertTrue(d["fresh"])
        self.assertFalse(d["radio_fresh"])

    def test_missing_radio(self):
        self.assertFalse(self.sample(radio_checked=None, radio=None)["radio_fresh"])

    def test_projection_and_bound(self):
        d = self.sample(secret="excluded", radio={"password":"excluded"},
                        history=[{"at":str(i),"ms":i,"secret":"excluded"} for i in range(150)])
        self.assertNotIn("secret", d)
        self.assertNotIn("password", d["radio"])
        self.assertEqual(len(d["history"]), 120)
        self.assertEqual(d["history"][0]["ms"], 30)
        self.assertNotIn("secret", d["history"][0])

    def test_missing_file(self):
        with self.assertRaises(FileNotFoundError):
            mc.snapshot(self.path)

    def test_malformed(self):
        self.path.write_text("{")
        with self.assertRaises(ValueError):
            mc.snapshot(self.path)

    def test_oversize(self):
        self.path.write_bytes(b" " * (mc.MAX_BYTES + 1))
        with self.assertRaises(ValueError):
            mc.snapshot(self.path)

    def test_missing_timestamp(self):
        self.path.write_text("{}")
        with self.assertRaises(KeyError):
            mc.snapshot(self.path)

if __name__ == "__main__":
    unittest.main()
