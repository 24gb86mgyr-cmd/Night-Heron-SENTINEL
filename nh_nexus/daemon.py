"""NH-NEXUS process. Refuses to start until HERON sets backend_deadline_s."""
from __future__ import annotations

import json
import sys
import time
from typing import Optional

from nh_nexus.gateway import Gateway
from nh_nexus.protocol import Link, build_request, chunks
from nh_nexus.protocol import ResponseAssembler


def load_config(path: str) -> tuple[float, Optional[str]]:
    with open(path, "r", encoding="utf-8") as handle:
        cfg = json.load(handle)
    if not isinstance(cfg, dict):
        raise ValueError("config must be an object")
    deadline = cfg.get("backend_deadline_s")
    if not isinstance(deadline, (int, float)) or isinstance(deadline, bool) or deadline <= 0:
        raise ValueError(
            "backend_deadline_s is unset. The v1 contract text ended at "
            "'Backend deadline:' and this process will not invent the value."
        )
    db = cfg.get("sentinel_db")
    if db is not None and not isinstance(db, str):
        raise ValueError("sentinel_db")
    if cfg.get("advertised_name") not in (None, "NH-NEXUS"):
        raise ValueError("advertised name is fixed")
    return float(deadline), db


def self_test() -> int:
    gw = Gateway(1.0, None, time.monotonic())
    gw.advertising = True
    link = Link(gw.handle, authorized=True)
    for piece in chunks(build_request("00000001", "PING")):
        link.write(piece)
    asm = ResponseAssembler()
    got = None
    while got is None:
        part = link.pull()
        if part is None:
            return 1
        got = asm.feed(part)
    tx, result, payload = got
    if (tx, result, payload) != ("00000001", "OK", {"pong": True}):
        return 1
    return 0


def main(argv: list[str]) -> int:
    if "--self-test" in argv:
        return self_test()
    path = "/etc/nh-nexus/gateway.json"
    if len(argv) == 2:
        path = argv[1]
    elif len(argv) > 2:
        print("usage: nh-nexusd [/etc/nh-nexus/gateway.json]", file=sys.stderr)
        return 2
    try:
        deadline, db = load_config(path)
    except (OSError, ValueError, json.JSONDecodeError) as exc:
        print(str(exc), file=sys.stderr)
        return 2
    gateway = Gateway(deadline, db, time.monotonic())
    link = Link(gateway.handle, authorized=False)

    def on_ready() -> None:
        gateway.advertising = True

    def on_lost(reason: str) -> None:
        gateway.advertising = False
        print("nexus radio stopped: " + reason, file=sys.stderr)
        raise SystemExit(1)

    from nh_nexus.bluez_gatt import probe, serve
    missing = probe()
    if missing:
        print(missing, file=sys.stderr)
        return 78
    serve(link, on_ready, on_lost)
    return 1


if __name__ == "__main__":
    raise SystemExit(main(sys.argv[1:]))
