"""NH-NEXUS protocol v1 reference framer.

WEXP-32 is the BLE central. NEXUS is the peripheral. This module does not
open a radio, a socket, or a shell. Callers supply authorization and backend
results. Unknown values stay null; this module never invents them.
"""
from __future__ import annotations

import json
from typing import Callable, Optional

MAGIC = b"NH1"
SERVICE_UUID = "6f1c5a10-45c7-4e84-93d0-ca4d2afac601"
RX_UUID = "6f1c5a10-45c7-4e84-93d0-ca4d2afac602"
TX_UUID = "6f1c5a10-45c7-4e84-93d0-ca4d2afac603"
ADVERTISED_NAME = "NH-NEXUS"
CHUNK = 20
MAX_REQUEST = 128
MAX_HEADER = 64
MAX_PAYLOAD = 1024
OPS = ("PING", "STATUS", "NEXUS_STATUS", "C5_STATUS")
ERRORS = (
    "BAD_FRAME",
    "UNSUPPORTED_OP",
    "UNAUTHORIZED",
    "BUSY",
    "BACKEND_UNAVAILABLE",
    "TIMEOUT",
    "INTERNAL_ERROR",
)
_HEX = set(b"0123456789ABCDEF")
_OP = set(b"ABCDEFGHIJKLMNOPQRSTUVWXYZ_0123456789")


class FrameError(Exception):
    pass


def build_request(transaction_id: str, operation: str) -> bytes:
    if len(transaction_id) != 8 or any(c not in "0123456789ABCDEF" for c in transaction_id):
        raise FrameError("transaction id")
    if operation not in OPS:
        raise FrameError("operation")
    frame = f"NH1 {transaction_id} {operation}\n".encode("ascii")
    if len(frame) > MAX_REQUEST:
        raise FrameError("request length")
    return frame


def _json_object(payload: dict) -> bytes:
    raw = json.dumps(payload, separators=(",", ":"), ensure_ascii=False).encode("utf-8")
    if not raw.startswith(b"{") or len(raw) > MAX_PAYLOAD:
        raise FrameError("payload")
    json.loads(raw)
    return raw


def build_response(transaction_id: str, result: str, payload: dict) -> bytes:
    if result not in ("OK", "ERR"):
        raise FrameError("result")
    if len(transaction_id) != 8 or any(c not in "0123456789ABCDEF" for c in transaction_id):
        raise FrameError("transaction id")
    raw = _json_object(payload)
    header = f"NH1 {transaction_id} {result} {len(raw)}\n".encode("ascii")
    if len(header) > MAX_HEADER:
        raise FrameError("header")
    return header + raw


def error_response(transaction_id: str, code: str) -> bytes:
    if code not in ERRORS:
        code = "INTERNAL_ERROR"
    if len(transaction_id) != 8 or any(c not in "0123456789ABCDEF" for c in transaction_id):
        transaction_id = "00000000"
    return build_response(transaction_id, "ERR", {"code": code})


def parse_request(frame: bytes) -> tuple[str, str]:
    if not frame.endswith(b"\n") or len(frame) > MAX_REQUEST or len(frame) < 2:
        raise FrameError("request")
    body = frame[:-1]
    if any(b < 32 or b > 126 for b in body):
        raise FrameError("charset")
    parts = body.split(b" ")
    if len(parts) != 3 or parts[0] != MAGIC:
        raise FrameError("shape")
    tx, op = parts[1], parts[2]
    if len(tx) != 8 or any(c not in _HEX for c in tx):
        raise FrameError("transaction id")
    if not op or any(c not in _OP for c in op):
        raise FrameError("operation")
    return tx.decode("ascii"), op.decode("ascii")


def chunks(frame: bytes, size: int = CHUNK) -> list[bytes]:
    if size != CHUNK:
        raise FrameError("chunk")
    return [frame[i:i + CHUNK] for i in range(0, len(frame), CHUNK)] or [b""]


class ResponseAssembler:
    """Reassemble indicate chunks. A chunk is not a message."""

    def __init__(self) -> None:
        self._buf = bytearray()
        self._need: Optional[int] = None
        self._tx = ""
        self._result = ""

    def feed(self, chunk: bytes) -> Optional[tuple[str, str, dict]]:
        if len(chunk) > CHUNK:
            raise FrameError("chunk")
        self._buf.extend(chunk)
        if self._need is None:
            nl = self._buf.find(b"\n")
            if nl < 0:
                if len(self._buf) > MAX_HEADER:
                    self._buf.clear()
                    raise FrameError("header")
                return None
            header = bytes(self._buf[:nl])
            if len(header) + 1 > MAX_HEADER:
                self._buf.clear()
                raise FrameError("header")
            parts = header.split(b" ")
            if len(parts) != 4 or parts[0] != MAGIC or parts[2] not in (b"OK", b"ERR"):
                self._buf.clear()
                raise FrameError("header")
            tx, result, length = parts[1], parts[2], parts[3]
            if len(tx) != 8 or any(c not in _HEX for c in tx) or not length.isdigit():
                self._buf.clear()
                raise FrameError("header")
            need = int(length)
            if need > MAX_PAYLOAD:
                self._buf.clear()
                raise FrameError("payload")
            self._tx = tx.decode("ascii")
            self._result = result.decode("ascii")
            self._need = need
            del self._buf[:nl + 1]
        if self._need is None or len(self._buf) < self._need:
            return None
        raw = bytes(self._buf[:self._need])
        del self._buf[:self._need]
        self._need = None
        try:
            payload = json.loads(raw.decode("utf-8"))
        except (UnicodeError, json.JSONDecodeError) as exc:
            raise FrameError("json") from exc
        if not isinstance(payload, dict):
            raise FrameError("json")
        return self._tx, self._result, payload


Handler = Callable[[str], tuple[str, dict]]


def _txid_hint(frame: bytes) -> str:
    try:
        parts = frame[:-1].split(b" ")
        if len(parts) >= 2 and len(parts[1]) == 8 and all(c in _HEX for c in parts[1]):
            return parts[1].decode("ascii")
    except Exception:
        return "00000000"
    return "00000000"


class Link:
    """One BLE connection. One outstanding transaction."""

    def __init__(self, handler: Handler, authorized: bool) -> None:
        self._handler = handler
        self.authorized = authorized
        self._rx = bytearray()
        self._tx = bytearray()

    @property
    def busy(self) -> bool:
        return bool(self._tx)

    def write(self, chunk: bytes) -> None:
        if len(chunk) > CHUNK:
            self._tx.extend(error_response("00000000", "BAD_FRAME"))
            return
        self._rx.extend(chunk)
        if len(self._rx) > MAX_REQUEST:
            self._rx.clear()
            self._tx.extend(error_response("00000000", "BAD_FRAME"))
            return
        self._sweep()

    def pull(self) -> Optional[bytes]:
        if not self._tx:
            return None
        out = bytes(self._tx[:CHUNK])
        del self._tx[:CHUNK]
        if not self._tx:
            self._sweep()
        return out

    def _sweep(self) -> None:
        while True:
            nl = self._rx.find(b"\n")
            if nl < 0:
                return
            frame = bytes(self._rx[:nl + 1])
            del self._rx[:nl + 1]
            if self._tx:
                self._tx.extend(self._busy(frame))
                continue
            self._tx.extend(self._dispatch(frame))
            continue

    def _busy(self, frame: bytes) -> bytes:
        tx = "00000000"
        try:
            parsed, _op = parse_request(frame)
            tx = parsed
        except FrameError:
            tx = _txid_hint(frame)
        return error_response(tx, "BUSY")

    def _dispatch(self, frame: bytes) -> bytes:
        try:
            tx, op = parse_request(frame)
        except FrameError:
            tx = "00000000"
            try:
                parts = frame[:-1].split(b" ")
                if len(parts) >= 2 and len(parts[1]) == 8 and all(c in _HEX for c in parts[1]):
                    tx = parts[1].decode("ascii")
            except Exception:
                tx = "00000000"
            return error_response(tx, "BAD_FRAME")
        if not self.authorized:
            return error_response(tx, "UNAUTHORIZED")
        if op not in OPS:
            return error_response(tx, "UNSUPPORTED_OP")
        try:
            result, payload = self._handler(op)
        except TimeoutError:
            return error_response(tx, "TIMEOUT")
        except Exception:
            return error_response(tx, "INTERNAL_ERROR")
        if result not in ("OK", "ERR") or not isinstance(payload, dict):
            return error_response(tx, "INTERNAL_ERROR")
        if result == "ERR":
            code = payload.get("code")
            if code not in ERRORS or list(payload) != ["code"]:
                return error_response(tx, "INTERNAL_ERROR")
        try:
            return build_response(tx, result, payload)
        except FrameError:
            return error_response(tx, "INTERNAL_ERROR")
