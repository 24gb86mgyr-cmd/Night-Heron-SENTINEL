# NH-NEXUS protocol contract v1.0

Status: proposed implementation baseline. Authority: HERON.
Client: ARGUS / WEXP-32. Server: JANUS / NEXUS.

This document records the contract as received. It does not change
`firmware/CentinelV8` or `nexus/receiver.py`. Those still speak signed
NH8T telemetry. NEXUS only reads that database, read-only, when a path
is configured.

## Gap

The received contract ends at `Backend deadline:`. No number was
published. The daemon refuses to start while `backend_deadline_s` is
null. It does not invent one.

A second gap: encrypted authorized links versus "no credentials".
v1 uses BlueZ `encrypt-write` / `encrypt-read`. That is link-layer
encryption after a bond. There is no passkey agent, no PIN in the
protocol, and no Just Works fallback in this process. One-time bonding
is an operator action, not a normal-operation prompt. Application
`UNAUTHORIZED` is what the framer returns if a write is delivered on a
link the server has not accepted.

## GATT

| Item | Value |
|---|---|
| Advertised name | `NH-NEXUS` |
| Service | `6f1c5a10-45c7-4e84-93d0-ca4d2afac601` |
| RX, write with response | `6f1c5a10-45c7-4e84-93d0-ca4d2afac602` |
| TX, indicate | `6f1c5a10-45c7-4e84-93d0-ca4d2afac603` |
| Discovery | Service UUID. Not name or MAC alone. |

WEXP does not need an IP address for this transport.

## Frames

Request, newline terminated, maximum 128 bytes:

`NH1 <8 uppercase hex> <OPERATION>\n`

Response, header maximum 64 bytes, payload maximum 1024 bytes:

`NH1 <id> <OK|ERR> <length>\n<json object>`

`length` is the exact UTF-8 payload size. Transfers are reassembled in
20-byte chunks regardless of MTU. One outstanding transaction. A second
complete request before the response has been fully indicated is `BUSY`.

Operations: `PING`, `STATUS`, `NEXUS_STATUS`, `C5_STATUS`.

`C5_STATUS` success shape is `online`, `fw`, `profile`. NH8T has no
firmware or profile field, so those are `null`. `online` is true only
when the newest row is within the configured deadline. A missing
database is `BACKEND_UNAVAILABLE`, not a fabricated device.

Error codes: `BAD_FRAME`, `UNSUPPORTED_OP`, `UNAUTHORIZED`, `BUSY`,
`BACKEND_UNAVAILABLE`, `TIMEOUT`, `INTERNAL_ERROR`.

No shell, no credentials, no executable payload.

## What is not claimed

BlueZ registration, Orange Pi advertisement, bonding, and WEXP
discovery have not been executed here. `python3 -m unittest tests/test_nh1.py`
covers the framer and the read-only database mapping only.
