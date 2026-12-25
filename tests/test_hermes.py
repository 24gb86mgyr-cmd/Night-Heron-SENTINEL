import json
import os
import pathlib
import sys
import tempfile
import unittest
from unittest import mock

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1]))
import hermes


class HermesTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.path = os.path.join(self.tmp.name, "mail.sqlite")
        self.box = hermes.Mailbox(self.path)
        self.message = {"id": "a" * 32, "sender": "ARGUS", "recipient": "ATHENA",
                        "kind": "message", "reply_to": None, "text": "Hello ATHENA"}

    def tearDown(self):
        self.box.db.close()
        self.tmp.cleanup()

    def comment(self, message=None, login="argus"):
        return {"id": 123, "user": {"login": login},
                "body": hermes.MARKER + json.dumps(message or self.message)}

    def test_persistence_dedup_response_and_ack(self):
        self.assertTrue(hermes.ingest_comment(self.box, self.comment(), "argus", "basileus"))
        self.box.db.close()
        self.box = hermes.Mailbox(self.path)
        self.assertFalse(hermes.ingest_comment(self.box, self.comment(), "argus", "basileus"))
        mid = self.box.respond(lambda text: "Hello " + text)
        self.assertEqual(self.box.outbox()[0]["reply_to"], self.message["id"])
        self.assertIsNone(self.box.respond(lambda text: self.fail("loop")))
        ack = {"id": "b" * 32, "sender": "BASILEUS", "recipient": "ATHENA",
               "kind": "ack", "reply_to": mid, "text": "Acknowledged"}
        self.assertFalse(hermes.ingest_comment(self.box, self.comment(ack, "basileus"), "argus", "basileus"))
        with self.box.db:
            self.box.db.execute("UPDATE messages SET posted=1 WHERE id=?", (mid,))
        self.assertTrue(hermes.ingest_comment(self.box, self.comment(ack, "basileus"), "argus", "basileus"))
        self.assertFalse(hermes.ingest_comment(self.box, self.comment(ack, "basileus"), "argus", "basileus"))
        self.assertIsNone(self.box.pending())

    def test_spoofing_and_unknown_ack_rejected(self):
        self.assertFalse(hermes.ingest_comment(self.box, self.comment(login="attacker"), "argus", "basileus"))
        ack = {"id": "c" * 32, "sender": "BASILEUS", "recipient": "ATHENA",
               "kind": "ack", "reply_to": "d" * 32, "text": "ack"}
        self.assertFalse(hermes.ingest_comment(self.box, self.comment(ack, "basileus"), "argus", "basileus"))
        self.assertFalse(hermes.ingest_comment(self.box, self.comment(ack, "attacker"), "argus", "basileus"))
        self.assertIsNone(self.box.pending())

    def test_stop_and_rate_limit(self):
        hermes.ingest_comment(self.box, self.comment(), "argus", "basileus")
        self.box.stop(True)
        with self.assertRaisesRegex(ValueError, "stopped"):
            self.box.respond(lambda text: self.fail("called"))
        self.box.stop(False)
        with self.assertRaisesRegex(ValueError, "invalid"):
            self.box.respond(lambda text: "")
        with self.assertRaisesRegex(ValueError, "rate limit"):
            self.box.respond(lambda text: "response")

    def test_import_only_explicit_verified_issue_comment(self):
        comment = {"issue_url": hermes.API + "/repos/24gb86mgyr-cmd/Night-Heron-SENTINEL/issues/6",
                   "user": {"login": "argus"}, "body": "Real ARGUS message"}
        with mock.patch.object(hermes, "request", return_value=comment):
            first = hermes.import_comment(self.box, 42, "argus")
            self.assertEqual(first, hermes.import_comment(self.box, 42, "argus"))
        self.assertEqual(self.box.pending(), (first, "Real ARGUS message"))
        comment["issue_url"] += "0"
        with mock.patch.object(hermes, "request", return_value=comment):
            with self.assertRaises(ValueError):
                hermes.import_comment(self.box, 42, "argus")

    def test_ollama_is_loopback_and_does_not_receive_token(self):
        with mock.patch.object(hermes, "request", return_value={"response": "ok"}) as request:
            with mock.patch.dict(os.environ, {"HERMES_GITHUB_TOKEN": "distinctive-test-token"}):
                self.assertEqual(hermes.ollama("qwen3:8b", "hi"), "ok")
        args, kwargs = request.call_args
        self.assertEqual(args[0], "http://127.0.0.1:11434/api/generate")
        self.assertNotIn("distinctive-test-token", json.dumps(args))
        self.assertNotIn("token", kwargs)

    def test_publish_reconciles_before_retry(self):
        hermes.ingest_comment(self.box, self.comment(), "argus", "basileus")
        self.box.respond(lambda text: "reply")
        message = self.box.outbox()[0]
        existing = {"user": {"login": "athena"},
                    "body": hermes.MARKER + json.dumps(message, sort_keys=True)}
        with mock.patch.dict(os.environ, {"HERMES_GITHUB_TOKEN": "token"}):
            with mock.patch.object(hermes, "request", side_effect=[{"login": "athena"}, [existing]]) as req:
                hermes.publish(self.box, "athena")
        self.assertEqual(req.call_count, 2)
        self.assertEqual(self.box.outbox(), [])

    def test_posting_identity_must_match(self):
        with mock.patch.dict(os.environ, {"HERMES_GITHUB_TOKEN": "token"}):
            with mock.patch.object(hermes, "request", return_value={"login": "other"}):
                with self.assertRaisesRegex(ValueError, "credential"):
                    hermes.publish(self.box, "athena")

    def test_poll_rate_and_separate_accounts(self):
        with self.assertRaisesRegex(ValueError, "distinct"):
            hermes.poll(self.box, "same", "SAME", 1)
        with mock.patch.object(hermes, "request", return_value=[]):
            hermes.poll(self.box, "argus", "basileus", 1)
            with self.assertRaisesRegex(ValueError, "rate"):
                hermes.poll(self.box, "argus", "basileus", 1)


if __name__ == "__main__":
    unittest.main()
