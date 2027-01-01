import json
import tempfile
import unittest

from mercury.bridge import (LocalMercury, MemoryQueue, Rejected, Store, Transient, Uncertain,
                            check_queue, deliver, envelope, pump, settle)
from mercury.__main__ import main


def message(**extra):
    base = {"v": 1, "id": "a" * 32, "sender": "JANUS", "recipient": "ATHENA",
            "kind": "message", "reply_to": None, "text": "status"}
    base.update(extra)
    return base


class Port:
    def __init__(self, results):
        self.results = list(results)
        self.sent = []

    def send(self, message):
        self.sent.append(message["id"])
        result = self.results.pop(0)
        if isinstance(result, Exception):
            raise result
        return result


class BridgeTest(unittest.TestCase):
    def store(self):
        return Store(tempfile.mkstemp(suffix=".sqlite")[1])

    def test_duplicate_does_not_redeliver(self):
        store, port = self.store(), Port(["a" * 32, "a" * 32])
        self.assertEqual(deliver(store, port, message()), "acked")
        self.assertEqual(deliver(store, port, message()), "duplicate")
        self.assertEqual(port.sent, ["a" * 32])

    def test_retry_then_one_ack(self):
        store = self.store()
        port = Port([Transient("down"), Transient("down"), "b" * 32])
        self.assertEqual(deliver(store, port, message(id="b" * 32), attempts=3), "acked")
        self.assertEqual(len(port.sent), 3)

    def test_exhausted_retry_is_not_an_ack(self):
        store = self.store()
        port = Port([Transient("down")] * 3)
        self.assertEqual(deliver(store, port, message(), attempts=3), "failed")
        self.assertFalse(settle("failed"))
        self.assertEqual(deliver(store, Port(["a" * 32]), message()), "acked")

    def test_uncertain_is_not_retried_or_deleted(self):
        store = self.store()
        port = Port([Uncertain("cut")])
        item = {"body": json.dumps(message()), "receipt": "r1"}
        queue = MemoryQueue([item])
        self.assertEqual(pump(queue, store, port), "uncertain")
        self.assertEqual(queue.deleted, [])
        again = MemoryQueue([item])
        self.assertEqual(pump(again, store, Port(["a" * 32])), "uncertain")
        self.assertEqual(again.deleted, [])

    def test_success_deletes_once(self):
        queue = MemoryQueue([{"body": json.dumps(message()), "receipt": "r1"}])
        self.assertEqual(pump(queue, self.store(), Port(["a" * 32])), "acked")
        self.assertEqual(queue.deleted, ["r1"])

    def test_bad_envelope_is_not_delivered_or_deleted(self):
        queue = MemoryQueue([{"body": "{}", "receipt": "r"}])
        port = Port([])
        self.assertEqual(pump(queue, self.store(), port), "rejected")
        self.assertEqual(port.sent, [])
        self.assertEqual(queue.deleted, [])

    def test_ack_requires_target_and_queue_is_pinned(self):
        with self.assertRaises(Rejected):
            envelope(json.dumps(message(kind="ack", reply_to=None)))
        with self.assertRaises(Rejected):
            check_queue(QUEUE_WRONG)
        check_queue("https://sqs.us-east-1.amazonaws.com/729088686709/Mercury")

    def test_tcp_helper_stays_on_loopback(self):
        with self.assertRaises(Rejected):
            LocalMercury(host="10.0.0.67")
        seen = {}

        def opener(address, timeout):
            seen["address"] = address
            raise OSError("stop")

        with self.assertRaises(Transient):
            LocalMercury(opener=opener).send(message())
        self.assertEqual(seen["address"], ("127.0.0.1", 8765))

    def test_cli_refuses_without_the_unverified_flag(self):
        self.assertEqual(main(["--once"]), 2)
        self.assertEqual(main(["--once", "--accept-unverified-frame"]), 3)
        self.assertEqual(main(["--once", "--queue-url", "https://sqs.us-east-1.amazonaws.com/1/Other",
                               "--accept-unverified-frame"]), 2)


QUEUE_WRONG = "https://sqs.us-east-1.amazonaws.com/1/Other"


if __name__ == "__main__":
    unittest.main()
