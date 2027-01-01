"""SQS to localhost MERCURY bridge.

The live MERCURY framing on NEXUS was not in this repository and was not
reachable from the agent session. Delivery stays behind Port. The line codec
is unverified and will not run unless the operator passes an explicit flag.
This module never creates queues, never changes queue policy, and never
accepts credentials as arguments.
"""
import json
import socket
import sqlite3

QUEUE_URL = "https://sqs.us-east-1.amazonaws.com/729088686709/Mercury"
AGENTS = {"ARGUS", "ATHENA", "BASILEUS", "GH-CP", "HERON", "JANUS", "PALMYRA"}
KINDS = {"message", "ack"}
MAX_TEXT = 4000


class Transient(Exception):
    pass


class Uncertain(Exception):
    pass


class Rejected(Exception):
    pass


def check_queue(url):
    if url != QUEUE_URL:
        raise Rejected("unexpected queue")
    return url


def envelope(raw):
    if not isinstance(raw, str) or len(raw) > 8192:
        raise Rejected("envelope size")
    try:
        message = json.loads(raw)
    except json.JSONDecodeError as error:
        raise Rejected("envelope json") from error
    if not isinstance(message, dict):
        raise Rejected("envelope type")
    identity = message.get("id")
    sender = message.get("sender")
    recipient = message.get("recipient")
    kind = message.get("kind")
    text = message.get("text")
    reply = message.get("reply_to")
    if message.get("v") != 1 or not isinstance(identity, str) or len(identity) != 32:
        raise Rejected("id")
    if any(c not in "0123456789abcdef" for c in identity):
        raise Rejected("id")
    if sender not in AGENTS or recipient not in AGENTS or sender == recipient:
        raise Rejected("route")
    if kind not in KINDS or not isinstance(text, str) or not text.strip() or len(text) > MAX_TEXT:
        raise Rejected("body")
    if kind == "ack":
        if not isinstance(reply, str) or len(reply) != 32:
            raise Rejected("ack")
    elif reply is not None:
        raise Rejected("reply")
    return {"v": 1, "id": identity, "sender": sender, "recipient": recipient,
            "kind": kind, "reply_to": reply, "text": text}


class Store:
    def __init__(self, path):
        self.db = sqlite3.connect(path)
        self.db.execute("CREATE TABLE IF NOT EXISTS seen (id TEXT PRIMARY KEY, state TEXT NOT NULL)")
        self.db.commit()

    def claim(self, identity):
        with self.db:
            row = self.db.execute("SELECT state FROM seen WHERE id=?", (identity,)).fetchone()
            if row is None:
                self.db.execute("INSERT INTO seen VALUES (?, 'inflight')", (identity,))
                return "claimed"
            state = row[0]
            if state == "failed":
                self.db.execute("UPDATE seen SET state='inflight' WHERE id=?", (identity,))
                return "claimed"
            if state == "acked":
                return "duplicate"
            if state == "uncertain":
                return "uncertain"
            return "in-flight"

    def mark(self, identity, state):
        with self.db:
            self.db.execute("UPDATE seen SET state=? WHERE id=?", (state, identity))


class LocalMercury:
    """One JSON line to 127.0.0.1 only. Not a claim that NEXUS speaks this codec."""

    def __init__(self, host="127.0.0.1", port=8765, timeout=2, opener=None):
        if host not in ("127.0.0.1", "::1"):
            raise Rejected("remote mercury refused")
        self.host = host
        self.port = port
        self.timeout = timeout
        self.opener = opener or socket.create_connection

    def send(self, message):
        try:
            conn = self.opener((self.host, self.port), self.timeout)
        except OSError as error:
            raise Transient("mercury unreachable") from error
        try:
            payload = (json.dumps(message, separators=(",", ":")) + "\n").encode()
            conn.sendall(payload)
            received = b""
            while b"\n" not in received:
                chunk = conn.recv(256)
                if not chunk or len(received) > 512:
                    raise Uncertain("mercury ack missing")
                received += chunk
            line = received.split(b"\n", 1)[0]
            if line != b"ACK " + message["id"].encode():
                raise Uncertain("mercury ack mismatch")
            return message["id"]
        except Uncertain:
            raise
        except OSError as error:
            raise Uncertain("mercury interrupted") from error
        finally:
            conn.close()


def deliver(store, port, message, attempts=3):
    identity = message["id"]
    claimed = store.claim(identity)
    if claimed != "claimed":
        return claimed
    for _ in range(attempts):
        try:
            acked = port.send(message)
        except Uncertain:
            store.mark(identity, "uncertain")
            return "uncertain"
        except Rejected:
            store.mark(identity, "failed")
            return "failed"
        except Transient:
            continue
        if acked != identity:
            store.mark(identity, "uncertain")
            return "uncertain"
        store.mark(identity, "acked")
        return "acked"
    store.mark(identity, "failed")
    return "failed"


def settle(status):
    """SQS delete is the ack. Never delete a message that may not have landed."""
    return status in ("acked", "duplicate")


class MemoryQueue:
    def __init__(self, items):
        self.items = list(items)
        self.deleted = []

    def receive(self):
        if not self.items:
            return None
        return self.items.pop(0)

    def delete(self, receipt):
        self.deleted.append(receipt)


def pump(queue, store, port, attempts=3):
    item = queue.receive()
    if item is None:
        return "idle"
    try:
        message = envelope(item["body"])
    except Rejected:
        return "rejected"
    status = deliver(store, port, message, attempts)
    if settle(status):
        queue.delete(item["receipt"])
    return status
