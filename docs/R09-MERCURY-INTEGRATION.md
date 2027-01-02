# R09 MERCURY integration (WP-08 C5 service adapter)

Branch `r09/wp08-mercury`, rebased onto `origin/r09/wp01-gh-cp`. Draft only: merge and flash remain on HOLD.

## Ownership

- The canonical BASN/MERCURY store, the relay and the only SQS consumer belong to the NEXUS team. Checkpoint `6f2c539` is the MERCURY-EXCHANGE `main` commit ("Record Gemini's assisted mailbox post and keep R04 qualification pending"); it is not a Night-Heron-SENTINEL commit. The SENTINEL branch `janus/mercury-sqs-bridge` records that firmware must not depend on MERCURY queue consumption.
- This adapter is an outbound client of a NEXUS MERCURY gateway. It never consumes SQS, never writes BASN, and keeps no persistent store. The reference ledger under `tools/mercury/` is an in-memory validation reference only.

## Files

| Path | Role |
| --- | --- |
| `firmware/CentinelV8/src/MercuryProtocol.h` | MERCURY/1 envelope codec, NHM/1 structured framing, strict UTF-8, bounded JSON reader, error codes |
| `firmware/CentinelV8/src/MercuryClient.h` | Non-blocking client: 2 outstanding, 8 pending outbound, timeouts, retries with stable nonce, truthful gateway state |
| `firmware/CentinelV8/src/MercuryCommands.h` | MSG CAPS/STATUS/INBOX/OUTBOX/READ/SEND/ACK, auth gating, registration into WP-01 CommandRegistry |
| `firmware/CentinelV8/src/MercuryConfig.h` | MERCURY gateway config section (defaults disabled, no credentials) |
| `firmware/CentinelV8/src/MercuryModule.cpp` | Strong `registerExternalCommands()` hook (WP-01) |
| `firmware/CentinelV8/src/MeshDiagnostics.h` | MESH RNS CAPS/STATUS/ANNOUNCES/PATHS/INTERFACES, read-only |
| `firmware/CentinelV8/src/BleRecovery.h` | BLE init recovery policy, self-contained; BleHealth.h is not modified on this branch |
| `tests/ble_recovery.cpp` | Self-contained BLE recovery host tests |
| `firmware/CentinelV8/src/ServiceCaps.h` | CAPS providers MERCURY, NH_MESH, BLE_RECOVERY |
| `tests/mercury.cpp`, `tests/r09_services.cpp` | Host tests with synthetic gateway / mesh / BLE fixtures |
| `tools/mercury/r091_mercury_ledger.py`, `tools/mercury/test_r091_mercury_ledger.py` | Python reference validation contract and tests |

## Envelope and structured path

Mailbox envelope, unchanged from MERCURY-EXCHANGE:

```text
MERCURY/1 {"from":"ARGUS","to":"JANUS","text":"Radio check","nonce":"8f93942e-8448-4924-bf3a-9657449a808a"}
```

The 127-character command line is unchanged. Bodies travel on the structured path:

```text
@NHM1 <id> <len>
<len bytes JSON>

```

`len` is 1..1024 UTF-8 bytes. Overlong declarations, length mismatch and invalid UTF-8 are rejected. Message text is limited to 1024 UTF-8 bytes (the mailbox allows 3000) and follows the relay rule: no control characters.

`MSG SEND <to>` on an authenticated path arms a body wait (15 s). The next `@NHM1` frame on that path carries `{"op":"SEND","to":...,"text":...}`. A structured frame may also carry any other op directly.

## Gateway API assumption

MERCURY-EXCHANGE defines the envelope but no C5 gateway API. Assumed contract, to be confirmed by NEXUS:

- C5 opens an outbound connection to `NH_MERCURY_HOST:NH_MERCURY_PORT` (no listener on the C5).
- Request payload: `{"v":1,"op":"CAPS|STATUS|INBOX|OUTBOX|READ|SEND|ACK", ...}`. SEND carries `"envelope":"MERCURY/1 {...}"`.
- The gateway authenticates the device by `NH_MERCURY_TOKEN` and derives the sender from that credential, not from the `from` field.
- Reply payload is JSON, at most 1024 bytes.
- Retries of a SEND keep the original nonce so the gateway/BASN can dedupe.

No real gateway transport is linked in this build (`NullTransport`). A configured gateway therefore reports `NOT_IMPLEMENTED`, never `AVAILABLE`.

## Mapping to the NEXUS store

| C5 | Gateway / NEXUS |
| --- | --- |
| MSG SEND queues envelope with nonce | Gateway posts/forwards; BASN records archival order separately from the nonce |
| Retry keeps nonce | NEXUS dedup: same nonce + same content = duplicate; same nonce + different content = conflict |
| MSG INBOX / READ | Gateway serves NEXUS-mediated inbox; C5 never reads SQS |
| MSG ACK | Gateway records acknowledgement; a receipt is not execution authority |
| Received text | Displayed only; never executed as a command |

## Commands and auth

Read-only: `MSG CAPS`, `MSG STATUS`, `MSG INBOX`, `MSG OUTBOX`, `MSG READ <nonce>`.
Mutating: `MSG SEND <to>`, `MSG ACK <nonce>`. Registered with `CMD_MUTATING`, so the WP-01 dispatcher answers `ERR AUTH REQUIRED` on an unauthenticated TCP session. Handlers repeat the check, and structured-path SEND/ACK apply the same rule.

## CAPS

`MSG CAPS` and the unified `CAPS` provider `MERCURY` report:

- `UNCONFIGURED`: disabled or host/port/agent missing
- `AUTH_REQUIRED`: token missing/invalid, or gateway rejected credentials
- `NOT_IMPLEMENTED`: configured but no gateway transport in this build
- `UNREACHABLE`: transport present but no fresh successful exchange
- `AVAILABLE`: only after a successful gateway exchange within 60 s

## Configuration

`NH_MERCURY_ENABLE` (0), `NH_MERCURY_HOST`, `NH_MERCURY_PORT`, `NH_MERCURY_AGENT`, `NH_MERCURY_TOKEN`, `NH_MERCURY_TIMEOUT_MS`. Set them in `LocalConfig.h` only. The token is never printed.

## Known gaps

- The structured-path byte reader is not yet wired into the USB/TCP input loops in `CentinelV8.ino` (WP-01 owns that file). `MercuryService::structured()` is implemented and host-tested; wiring needs a small hook in the line reader.
- Async results are printed by `MercuryService::poll()`, which the loop must call; that call is not yet added to the sketch.

## R09.4 note

BleHealth.h and the CI workflow are unchanged from WP-01. BLE recovery is delivered as `BleRecovery.h` plus `tests/ble_recovery.cpp` for RC-CORE to integrate. The driver must not call `BLE.begin()` again once the stack is active.
