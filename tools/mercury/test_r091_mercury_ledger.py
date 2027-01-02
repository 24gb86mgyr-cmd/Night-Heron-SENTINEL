#!/usr/bin/env python3
"""Tests for the R09.1 MERCURY reference ledger / validation contract."""
import os
import sys
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import r091_mercury_ledger as m  # noqa: E402

N1 = "8f93942e-8448-4924-bf3a-9657449a808a"
N2 = "0b6f3a52-6d0e-4c1a-9f55-2d3e4f5a6b7c"


def env(text="Radio check", nonce=N1, frm="ARGUS", to="JANUS"):
    return {"from": frm, "to": to, "text": text, "nonce": nonce}


class EnvelopeTests(unittest.TestCase):
    def test_round_trip_matches_exchange_example(self):
        line = 'MERCURY/1 {"from":"ARGUS","to":"JANUS","text":"Radio check","nonce":"%s"}' % N1
        self.assertEqual(m.encode_line(env()), line)
        self.assertEqual(m.decode_line(line), env())

    def test_utf8_round_trip(self):
        e = env(text="caf\u00e9 \u2192 ok")
        self.assertEqual(m.decode_line(m.encode_line(e).encode("utf-8")), e)

    def test_bad_magic_json_labels_nonce(self):
        for line, code in [
            ("HERMES/1 {}", "BAD_FRAME"),
            ("MERCURY/1 {bad", "BAD_JSON"),
            (m.MAGIC + '{"from":"MALLORY","to":"JANUS","text":"x","nonce":"%s"}' % N1, "BAD_FIELD"),
            (m.MAGIC + '{"from":"ARGUS","to":"JANUS","text":"x","nonce":"nope"}', "BAD_FIELD"),
            (m.MAGIC + '{"from":"ARGUS","to":"JANUS","text":"x","nonce":"%s","k":1}' % N1, "BAD_FIELD"),
        ]:
            with self.assertRaises(m.MercuryInvalid) as c:
                m.decode_line(line)
            self.assertEqual(c.exception.code, code)

    def test_length_boundary(self):
        self.assertEqual(m.validate_text("a" * 1024), 1024)
        self.assertEqual(m.validate_text("\u00e9" * 512), 1024)
        for t in ("a" * 1025, "\u00e9" * 512 + "a"):
            with self.assertRaises(m.MercuryInvalid) as c:
                m.validate_text(t)
            self.assertEqual(c.exception.code, "TOO_LARGE")

    def test_invalid_utf8_and_controls(self):
        with self.assertRaises(m.MercuryInvalid) as c:
            m.decode_line(b"MERCURY/1 \xff")
        self.assertEqual(c.exception.code, "BAD_UTF8")
        with self.assertRaises(m.MercuryInvalid) as c:
            m.validate_text("\ud800")
        self.assertEqual(c.exception.code, "BAD_UTF8")
        for t in ("a\nb", "a\x85b", "a\u2028b", "   ", ""):
            with self.assertRaises(m.MercuryInvalid):
                m.validate_text(t)


class LedgerTests(unittest.TestCase):
    def test_nonce_dedup_and_conflict(self):
        led = m.ReferenceLedger()
        self.assertEqual(led.accept(env()), "NEW")
        self.assertEqual(led.accept(env()), "DUPLICATE")
        self.assertEqual(led.accept(env(text="changed")), "CONFLICT")
        self.assertEqual(led.rows[N1][2], "Radio check")
        self.assertEqual(led.accept(env(nonce=N2)), "NEW")

    def test_ledger_bounded(self):
        led = m.ReferenceLedger(cap=4)
        for i in range(10):
            led.accept(env(nonce="%08x-0000-4000-8000-000000000000" % i))
        self.assertEqual(len(led.rows), 4)

    def test_pending_bound(self):
        led = m.ReferenceLedger()
        for i in range(8):
            self.assertEqual(led.queue_outbound(env(nonce="%08x-0000-4000-8000-000000000000" % i)), "QUEUED")
        self.assertEqual(led.queue_outbound(env()), "QUEUE_FULL")
        self.assertEqual(len(led.pending), 8)
        self.assertEqual(m.OUTSTANDING_MAX, 2)


class AuthTests(unittest.TestCase):
    def test_mutating_requires_authenticated_path(self):
        for op in ("SEND", "ACK", "send"):
            self.assertEqual(m.authorize(op, "tcp", False), "AUTH_REQUIRED")
            self.assertEqual(m.authorize(op, "tcp", True), "OK")
            self.assertEqual(m.authorize(op, "usb", False), "OK")
        for op in ("CAPS", "STATUS", "INBOX", "OUTBOX", "READ"):
            self.assertEqual(m.authorize(op, "tcp", False), "OK")


if __name__ == "__main__":
    unittest.main(verbosity=2)
