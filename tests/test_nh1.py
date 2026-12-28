import json
import os
import sqlite3
import sys
import tempfile
import time
import unittest

sys.path.insert(0, os.path.abspath(os.path.join(os.path.dirname(__file__), "..")))

from nh_nexus.daemon import load_config, self_test
from nh_nexus.gateway import Gateway
from nh_nexus.protocol import (
    CHUNK,
    Link,
    ResponseAssembler,
    build_request,
    build_response,
    chunks,
    error_response,
    parse_request,
)
from nh_nexus.sentinel_status import c5_status


def collect(link):
    asm = ResponseAssembler()
    out = []
    idle = 0
    while idle < 2:
        part = link.pull()
        got = asm.feed(b"" if part is None else part)
        if got:
            out.append(got)
            idle = 0
            continue
        if part is None:
            idle += 1
        else:
            idle = 0
    return out


class ProtocolTests(unittest.TestCase):
    def test_digit_operation_roundtrip_and_allowlist(self):
        calls = []

        def handler(op):
            calls.append(op)
            return "OK", {"online": True}

        frame = build_request("ABCDEF05", "C5_STATUS")
        self.assertEqual(parse_request(frame), ("ABCDEF05", "C5_STATUS"))
        self.assertGreater(len(frame), CHUNK)
        for allowed, raw, expected in [
            (True, frame, ("OK", {"online": True})),
            (False, frame, ("ERR", {"code": "UNAUTHORIZED"})),
            (True, b"NH1 ABCDEF05 C6_STATUS\n", ("ERR", {"code": "UNSUPPORTED_OP"})),
        ]:
            link = Link(handler, allowed)
            for piece in chunks(raw):
                link.write(piece)
            self.assertEqual(collect(link), [("ABCDEF05", *expected)])
        self.assertEqual(calls, ["C5_STATUS"])

    def test_ping_shape_and_fragmentation(self):
        frame = build_request("00000001", "PING")
        self.assertEqual(frame, b"NH1 00000001 PING\n")
        self.assertLessEqual(len(frame), 128)
        gw = Gateway(5, None, time.monotonic())
        gw.advertising = True
        link = Link(gw.handle, True)
        pieces = chunks(frame)
        self.assertTrue(all(len(p) <= CHUNK for p in pieces))
        for piece in pieces:
            link.write(piece)
        got = collect(link)
        self.assertEqual(got, [("00000001", "OK", {"pong": True})])
        raw = build_response("00000001", "OK", {"pong": True})
        self.assertIn(b"\n{\"pong\":true}", raw)
        self.assertEqual(raw.split(b"\n", 1)[1], b"{\"pong\":true}")
        self.assertEqual(len(b"{\"pong\":true}"), 13)

    def test_long_request_crosses_twenty_byte_boundary(self):
        frame = build_request("ABCDEF01", "NEXUS_STATUS")
        self.assertGreater(len(frame), 20)
        gw = Gateway(5, None, time.monotonic())
        gw.advertising = True
        link = Link(gw.handle, True)
        for piece in chunks(frame):
            link.write(piece)
        tx, result, payload = collect(link)[0]
        self.assertEqual((tx, result), ("ABCDEF01", "OK"))
        self.assertEqual(set(payload), {"online", "uptime_s"})
        self.assertIs(payload["online"], True)
        self.assertIsInstance(payload["uptime_s"], int)

    def test_second_transaction_is_busy(self):
        gw = Gateway(5, None, time.monotonic())
        link = Link(gw.handle, True)
        blob = build_request("00000001", "PING") + build_request("00000002", "STATUS")
        for piece in chunks(blob):
            link.write(piece)
        got = collect(link)
        self.assertEqual(got[0][0:2], ("00000001", "OK"))
        self.assertEqual(got[1][0:2], ("00000002", "ERR"))
        self.assertEqual(got[1][2], {"code": "BUSY"})

    def test_rejects_shell_and_lowercase(self):
        link = Link(lambda op: ("OK", {"pong": True}), True)
        for piece in chunks(b"NH1 0000000A PING;ID\n"):
            link.write(piece)
        self.assertEqual(collect(link)[0][2]["code"], "BAD_FRAME")
        for piece in chunks(b"NH1 0000000B ping\n"):
            link.write(piece)
        self.assertEqual(collect(link)[0][2]["code"], "BAD_FRAME")

    def test_unauthorized_and_unknown_op(self):
        link = Link(lambda op: (_ for _ in ()).throw(AssertionError("backend called")), False)
        for piece in chunks(build_request("00000003", "PING")):
            link.write(piece)
        self.assertEqual(collect(link)[0][2], {"code": "UNAUTHORIZED"})
        link.authorized = True
        for piece in chunks(b"NH1 00000004 NOT_AN_OP\n"):
            link.write(piece)
        self.assertEqual(collect(link)[0][2], {"code": "UNSUPPORTED_OP"})

    def test_timeout_example_is_18_bytes(self):
        raw = error_response("00000001", "TIMEOUT")
        header, payload = raw.split(b"\n", 1)
        self.assertEqual(payload, b"{\"code\":\"TIMEOUT\"}")
        self.assertEqual(len(payload), 18)
        self.assertTrue(header.endswith(b" 18"))

    def test_response_reassembly_does_not_treat_chunk_as_message(self):
        raw = build_response("00000001", "OK", {"v": 1, "service": "NH-NEXUS", "ready": True})
        self.assertGreater(len(raw), 20)
        asm = ResponseAssembler()
        got = None
        for piece in chunks(raw):
            got = asm.feed(piece) or got
        self.assertEqual(got[2]["service"], "NH-NEXUS")
        self.assertIs(got[2]["ready"], True)

    def test_oversize_write_rejected(self):
        link = Link(lambda op: ("OK", {"pong": True}), True)
        link.write(b"X" * 21)
        self.assertEqual(collect(link)[0][2]["code"], "BAD_FRAME")

    def test_parse_exact(self):
        self.assertEqual(parse_request(b"NH1 00000001 PING\n"), ("00000001", "PING"))


class SentinelTests(unittest.TestCase):
    def test_missing_backend_is_not_fabricated(self):
        result, payload = c5_status(None, time.time(), 5)
        self.assertEqual((result, payload), ("ERR", {"code": "BACKEND_UNAVAILABLE"}))

    def test_reads_existing_row_without_inventing_firmware(self):
        now = time.time()
        with tempfile.TemporaryDirectory() as tmp:
            db = os.path.join(tmp, "telemetry.db")
            with sqlite3.connect(db) as con:
                con.execute(
                    "CREATE TABLE telemetry (boot TEXT, seq INTEGER, received REAL, sample TEXT, PRIMARY KEY(boot,seq))"
                )
                sample = {"received_at": now, "uptime_s": 120, "node": "CENTINEL"}
                con.execute(
                    "INSERT INTO telemetry VALUES (?,?,?,?)",
                    ("ab" * 16, 1, now, json.dumps(sample)),
                )
            result, payload = c5_status(db, now, 30)
        self.assertEqual(result, "OK")
        self.assertEqual(payload, {"online": True, "fw": None, "profile": None})

    def test_stale_row_is_offline(self):
        now = time.time()
        with tempfile.TemporaryDirectory() as tmp:
            db = os.path.join(tmp, "telemetry.db")
            with sqlite3.connect(db) as con:
                con.execute(
                    "CREATE TABLE telemetry (boot TEXT, seq INTEGER, received REAL, sample TEXT, PRIMARY KEY(boot,seq))"
                )
                sample = {"received_at": now - 100}
                con.execute("INSERT INTO telemetry VALUES (?,?,?,?)", ("cd" * 16, 1, now - 100, json.dumps(sample)))
            result, payload = c5_status(db, now, 5)
        self.assertEqual(payload["online"], False)
        self.assertIsNone(payload["fw"])
        self.assertEqual(result, "OK")

    def test_daemon_refuses_unset_deadline(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp, "gateway.json")
            with open(path, "w", encoding="utf-8") as handle:
                json.dump({"backend_deadline_s": None, "sentinel_db": None}, handle)
            with self.assertRaises(ValueError):
                load_config(path)
        self.assertEqual(self_test(), 0)


if __name__ == "__main__":
    unittest.main()
