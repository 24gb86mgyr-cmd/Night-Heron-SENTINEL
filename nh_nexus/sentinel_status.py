"""Read-only view of SENTINEL's existing telemetry database.

Does not open UDP, does not load the HMAC key, and does not write.
NH8T rows have no firmware or profile field. Those stay null.
"""
from __future__ import annotations

import json
import os
import sqlite3
import time
from typing import Optional, Union

Status = tuple[str, dict]


def c5_status(db_path: Optional[str], now: float, deadline_s: float) -> Status:
    if not isinstance(deadline_s, (int, float)) or isinstance(deadline_s, bool) or deadline_s <= 0:
        return "ERR", {"code": "INTERNAL_ERROR"}
    if not db_path:
        return "ERR", {"code": "BACKEND_UNAVAILABLE"}
    started = time.monotonic()
    uri = "file:" + os.path.abspath(db_path) + "?mode=ro"
    try:
        con = sqlite3.connect(uri, uri=True, timeout=min(float(deadline_s), 1.0))
    except sqlite3.Error:
        return "ERR", {"code": "BACKEND_UNAVAILABLE"}
    try:
        try:
            row = con.execute(
                "SELECT sample FROM telemetry ORDER BY received DESC LIMIT 1"
            ).fetchone()
        except sqlite3.Error:
            return "ERR", {"code": "BACKEND_UNAVAILABLE"}
    finally:
        con.close()
    if time.monotonic() - started > deadline_s:
        return "ERR", {"code": "TIMEOUT"}
    if row is None:
        return "OK", {"online": None, "fw": None, "profile": None}
    try:
        sample = json.loads(row[0])
    except (TypeError, json.JSONDecodeError):
        return "ERR", {"code": "BACKEND_UNAVAILABLE"}
    if not isinstance(sample, dict):
        return "ERR", {"code": "BACKEND_UNAVAILABLE"}
    received = sample.get("received_at")
    if not isinstance(received, (int, float)) or isinstance(received, bool):
        online: Union[bool, None] = None
    else:
        age = now - float(received)
        online = bool(0 <= age <= deadline_s)
    return "OK", {"online": online, "fw": None, "profile": None}
