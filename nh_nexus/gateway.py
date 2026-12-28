"""Operation handlers. No shell, no credentials, no extra operations."""
from __future__ import annotations

import time
from typing import Optional

from nh_nexus.protocol import OPS
from nh_nexus.sentinel_status import c5_status


class Gateway:
    def __init__(self, deadline_s: float, db_path: Optional[str], started: float) -> None:
        if not isinstance(deadline_s, (int, float)) or isinstance(deadline_s, bool) or deadline_s <= 0:
            raise ValueError("backend_deadline_s is required and was not in the published contract")
        self.deadline_s = float(deadline_s)
        self.db_path = db_path
        self.started = started
        self.advertising = False

    def handle(self, operation: str) -> tuple[str, dict]:
        if operation not in OPS:
            return "ERR", {"code": "UNSUPPORTED_OP"}
        if operation == "PING":
            return "OK", {"pong": True}
        if operation == "STATUS":
            return "OK", {"v": 1, "service": "NH-NEXUS", "ready": self.advertising}
        if operation == "NEXUS_STATUS":
            uptime = int(time.monotonic() - self.started)
            if uptime < 0:
                uptime = 0
            return "OK", {"online": True, "uptime_s": uptime}
        return c5_status(self.db_path, time.time(), self.deadline_s)
