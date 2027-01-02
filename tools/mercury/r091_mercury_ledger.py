#!/usr/bin/env python3
"""R09.1 MERCURY reference ledger and validation contract (host reference).

This is a reference implementation of the validation rules shared by the C5
MERCURY adapter (firmware/CentinelV8/src/MercuryProtocol.h, MercuryClient.h)
and the MERCURY-EXCHANGE relay. It is NOT a store: the canonical BASN/MERCURY
store and the only SQS consumer belong to the NEXUS team. This module keeps a
bounded in-memory table only, performs no I/O, opens no sockets and holds no
credentials.

Contract (see docs/R09-MERCURY-INTEGRATION.md):
  * Envelope: one line  MERCURY/1 {"from","to","text","nonce"}
  * Labels: from in {BRODERICK, ARGUS, JANUS, GH-CP, GEMINI}; to those or ALL
  * nonce: canonical lowercase UUID
  * text: valid UTF-8, 1..1024 UTF-8 bytes on the C5 path (mailbox allows
    3000), no C0/C1 controls, no U+2028/U+2029, not blank
  * Dedup: same nonce + same content -> DUPLICATE; same nonce + different
    content -> CONFLICT (rejected, original kept)
  * Bounds: at most 8 pending outbound; overflow -> QUEUE_FULL
  * Auth gating: SEND/ACK are mutating and need an authenticated path
"""
import json
import re
import uuid
from collections import OrderedDict

MAGIC = "MERCURY/1 "
LABELS = ("BRODERICK", "ARGUS", "JANUS", "GH-CP", "GEMINI")
TEXT_MAX = 1024
PENDING_MAX = 8
OUTSTANDING_MAX = 2
LEDGER_CAP = 64
MUTATING = ("SEND", "ACK")
UUID_RE = re.compile(r"^[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}$")


class MercuryInvalid(ValueError):
    def __init__(self, code):
        super().__init__(code)
        self.code = code


def _utf8_len(text):
    try:
        return len(text.encode("utf-8"))
    except UnicodeEncodeError as exc:  # lone surrogates are not UTF-8
        raise MercuryInvalid("BAD_UTF8") from exc


def validate_text(text):
    if not isinstance(text, str):
        raise MercuryInvalid("BAD_FIELD")
    n = _utf8_len(text)
    if n > TEXT_MAX:
        raise MercuryInvalid("TOO_LARGE")
    if not text.strip(" "):
        raise MercuryInvalid("BAD_FIELD")
    for ch in text:
        o = ord(ch)
        if o < 0x20 or o == 0x7F or 0x80 <= o <= 0x9F or o in (0x2028, 0x2029):
            raise MercuryInvalid("BAD_FIELD")
    return n


def validate_envelope(env):
    if not isinstance(env, dict) or set(env) != {"from", "to", "text", "nonce"}:
        raise MercuryInvalid("BAD_FIELD")
    if not all(isinstance(v, str) for v in env.values()):
        raise MercuryInvalid("BAD_FIELD")
    if env["from"] not in LABELS or env["to"] not in LABELS + ("ALL",):
        raise MercuryInvalid("BAD_FIELD")
    if not UUID_RE.match(env["nonce"]):
        raise MercuryInvalid("BAD_FIELD")
    try:
        if str(uuid.UUID(env["nonce"])) != env["nonce"]:
            raise MercuryInvalid("BAD_FIELD")
    except ValueError as exc:
        raise MercuryInvalid("BAD_FIELD") from exc
    validate_text(env["text"])
    return env


def decode_line(line):
    if isinstance(line, bytes):
        if len(line) > len(MAGIC) + 6 * TEXT_MAX + 256:
            raise MercuryInvalid("TOO_LARGE")
        try:
            line = line.decode("utf-8")
        except UnicodeDecodeError as exc:
            raise MercuryInvalid("BAD_UTF8") from exc
    if not isinstance(line, str) or not line.startswith(MAGIC):
        raise MercuryInvalid("BAD_FRAME")
    try:
        env = json.loads(line[len(MAGIC):])
    except (ValueError, RecursionError) as exc:
        raise MercuryInvalid("BAD_JSON") from exc
    return validate_envelope(env)


def encode_line(env):
    validate_envelope(env)
    ordered = {k: env[k] for k in ("from", "to", "text", "nonce")}
    return MAGIC + json.dumps(ordered, separators=(",", ":"), ensure_ascii=False)


def authorize(op, path, authenticated):
    """SEND/ACK only on USB or an authenticated TCP session."""
    if op.upper() in MUTATING and not (path == "usb" or authenticated):
        return "AUTH_REQUIRED"
    return "OK"


class ReferenceLedger:
    """Bounded in-memory dedup table. Not the canonical store."""

    def __init__(self, cap=LEDGER_CAP):
        self.cap = cap
        self.rows = OrderedDict()
        self.pending = []

    def accept(self, env):
        validate_envelope(env)
        key = env["nonce"]
        content = (env["from"], env["to"], env["text"])
        if key in self.rows:
            return "DUPLICATE" if self.rows[key] == content else "CONFLICT"
        if len(self.rows) >= self.cap:
            self.rows.popitem(last=False)
        self.rows[key] = content
        return "NEW"

    def queue_outbound(self, env):
        validate_envelope(env)
        if len(self.pending) >= PENDING_MAX:
            return "QUEUE_FULL"
        self.pending.append(env["nonce"])
        return "QUEUED"
