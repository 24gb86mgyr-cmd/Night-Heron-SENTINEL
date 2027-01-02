# R09 WP-01 — Command parity, configuration decoupling, WEXP restoration

Branch `r09/wp01-gh-cp`, base `main` at `702fb5df947620c4b8f1eb133fbf46c3d28eb6fb` (CENTINEL `v8.0.1-nexus-ble-candidate`).
Status: source candidate. Built for ESP32-C5 with arduino-cli / ESP32 core 4.0.0. Not flashed, not run on hardware.

## Sources and limits of the legacy record

- Production: `firmware/CentinelV8/` (Arduino sketch, ESP32 core 4.0.0, `PartitionScheme=huge_app,CDCOnBoot=cdc`).
- Legacy: `24gb86mgyr-cmd/BitPirateC5WirelessExpander`. **The exact v6.5/v6.7 C5 sketch is not in that repository** (`docs/BUILD.md`: "the exact source package is not yet committed"; `experimental/v69/README.md` says the same). The legacy command set below is reconstructed from its README command table, `docs/VALIDATION.md` acceptance list, `docs/COMPATIBILITY.md`, `docs/PROTOCOL.md`, and the Cardputer allowlist `Night-Heron/firmware/R03.0/src/C5Frame.h` `allowedC5()`. The Night-Heron ESP-IDF `firmware/c5` "wexp" profile (`main/nh_dispatch.c`) is a later reimplementation and was used as a secondary reference.
- Consequence: legacy response *text* for scans, DNS, lookup and selftest cannot be compared byte for byte. Framing and command names are matched; payload formats are documented here as the R09 format.

## Transport (both)

TCP port 2323. Request `@C5 <id> <command>\n`, reply `@C5 BEGIN <id>` … `@C5 END <id>`. Legacy ids are 8 hex characters; CentinelV8 accepts 1–32 `[A-Za-z0-9_-]`, a superset. Line limit 127 characters (`nh::LINE_CAP`). CentinelV8 also accepts unframed lines on USB and on a kept-open TCP session; a framed request closes the TCP session after its END.

Differences that affect WEXP clients:
- v8.0.1 matched commands case-sensitively (uppercase only). Legacy accepted `version` and `VERSION`. R09 canonicalizes case and whitespace, preserving argument case.
- v8.0.1 accepted TCP only from `NH_NEXUS_IP` and optional `NH_PHOSPHOR_IP`. Unchanged in spirit; see access policy.
- Legacy C5 source is unpublished, so legacy session behaviour (one-shot close vs. banner) is taken from `docs/PROTOCOL.md`.

## 01.1 Command parity matrix

Transport for all rows: framed TCP/2323 and USB serial unless noted. "Auth" describes R09 TCP behaviour: *approved* = peer on the NEXUS/ADV/P4 allowlist; *token* = additionally `AUTH <token>` when a token is configured. USB is treated as physically authorized.

| Command | Legacy WEXP | CentinelV8 v8.0.1 | R09 WP-01 | Radio deps | Auth | Tests | Disposition |
|---|---|---|---|---|---|---|---|
| `PING` | yes, `PONG FROM ESP32-C5` | yes, same text | same | none | approved | dispatch host test, fixture `ping.fixture` | keep |
| `VERSION` | yes, case-insensitive | yes, uppercase only | case-insensitive | none | approved | host test | keep |
| `INFO` | yes | yes | same | Wi-Fi assoc | approved | build | keep |
| `STATUS` | yes | yes | same, TCP line shows listener state | Wi-Fi | approved | build | keep |
| `SYSTEM` | not documented | yes | same | none | approved | build | keep |
| `UPTIME` | Cardputer allowlist | yes | same | none | approved | build | keep |
| `MEMORY` | Cardputer allowlist | yes | same | none | approved | build | keep |
| `NETINFO` | Cardputer allowlist | yes | same | Wi-Fi | approved | build | keep |
| `CHANNEL` | Cardputer allowlist | yes | same | Wi-Fi | approved | build | keep |
| `CAPS` | Cardputer allowlist | yes, static | same plus listener/auth lines and registered CAPS providers | none | approved | host test (providers) | keep, extend |
| `TIME` | Cardputer allowlist | yes | same | NTP | approved | build | keep |
| `BRIDGE STATUS` | validation list | yes | adds rejected-peer and auth-failure counters | none | approved | build | keep |
| `COMMANDS` | yes (v6.7) | printed the HELP list | lists registered commands from the registry | none | approved | host test | port (done) |
| `LS`, `LS -L/-A/-V` | yes (v6.7, S3 list flags) | no (`ERR UNKNOWN`) | inventory; `-L`/`-A` verbose with module and flags | none | approved | build | port (done) |
| `WIFI HELP` | yes (v6.7) | no | lists Wi-Fi diagnostics | none | approved | build | port (done) |
| `WIFI SCAN24`, `WIFI SCAN 24` | yes | no (`SCAN=NOT_IMPLEMENTED`) | async scan, 2.4 GHz rows, cached 15 s, capped rows | Wi-Fi scan | approved | build; classifier host test | port (done) |
| `WIFI SCAN5`, `WIFI SCAN 5` | yes | no | async scan, 5 GHz rows, cached, capped | Wi-Fi scan (5 GHz) | approved | build | port (done) |
| `WIFI SCAN CACHE [24\|5]` | no | no | new: cached results only, no radio use | none | approved | host test (matching) | new |
| `DNS <host>`, `WIFI DNS <host>` | yes | no | async lwIP resolve, 4 s deadline | Wi-Fi + DNS | approved | hostname validation host test | port (done) |
| `WIFI INFO` | validation list | no | alias of `NETINFO` | Wi-Fi | approved | build | port (done) |
| `WIFI CHANNEL` | validation list | no | alias of `CHANNEL` | Wi-Fi | approved | build | port (done) |
| `LOOKUP IP <a.b.c.d>` | validation list | no | local classification only | none | approved | host test | port (done) |
| `LOOKUP MAC <mac>` | validation list | no | local classification only | none | approved | host test | port (done) |
| `SELFTEST` | yes, "15/15" | no | internal checks, reports `SELFTEST n/m`; check set differs from legacy 15 | none | approved | build | port (adapted) |
| `4CAST <ZIP>` | yes (weather) | no | not restored: external HTTP fetch, legacy source unavailable | internet | — | — | defer |
| `ZB STATUS`, `ZB SCAN` | Cardputer allowlist, v6.9 experimental | no | not in this WP (Zigbee worker) | 802.15.4 | — | — | defer |
| `HELP`, `HELP ALL`, `MENU`, `DICT` | local S3 help | yes | `HELP <cmd>` shows usage | none | approved | build | keep |
| `BLE STATUS` | — | yes | same | BLE | approved | build | keep |
| `NEXUS STATUS` | — | yes | same | UDP | approved | build | keep |
| `CONFIG STATUS` | — | no | new: per-domain config state, never secrets | none | approved | build | new |
| `WIFI STATUS` | — | no | new: scan/DNS job and radio owner | none | approved | build | new |
| `BASELINE STATUS`, `ENOW STATUS`, `TARGET SHOW` | — | explicit not-implemented | unchanged | — | approved | build | keep |
| `EXIT`, `QUIT` | S3 local | yes | same | none | approved | host test | keep |
| TCP/HTTP diagnostics (`WIFI TCP …`, `HTTP GET …`) | COMPATIBILITY.md mentions, syntax not published | no | not restored: outbound connections to arbitrary hosts | Wi-Fi | — | — | defer |
| Wi-Fi connect/disconnect/AP/repeater on C5 | explicitly not exposed by legacy bridge lock | no | not added | — | — | — | drop |

## 01.2 Configuration decoupling

`src/ConfigManager.h` splits configuration into `WifiConfig`, `TcpAuthConfig`, `NexusConfig`, `BleConfig`, `RadioConfig`, each validated independently. In v8.0.1 one `configured` flag required Wi-Fi credentials **and** a valid NEXUS IP **and** key before Wi-Fi started (`CentinelV8.ino` setup). Now Wi-Fi starts from Wi-Fi credentials alone; NEXUS telemetry runs only when its own config is valid.

Access policy (fail closed):
- `NH_TCP_ENABLE` defaults to 0: no listener.
- Peers must be `NH_NEXUS_IP`, `NH_ADV_IP` (defaults to legacy `NH_PHOSPHOR_IP`) or `NH_P4_IP`. Others are dropped before the banner. No approved address means no listener.
- Authentication: with `NH_TCP_AUTH_TOKEN` (16–64 printable ASCII) the first line must be `AUTH <token>` (constant-time compare, 3 attempts). Without a token the listener starts only if `NH_TCP_WEXP_COMPAT=1`, which admits approved legacy WEXP clients that cannot send AUTH. Mutating commands (`CMD_MUTATING`) are refused over TCP unless the session passed token AUTH.
- Existing deployments that rebuild must set `NH_TCP_ENABLE 1` and either a token or `NH_TCP_WEXP_COMPAT 1`; otherwise TCP/2323 stays off. This is an intentional behaviour change.

## 01.3 / R09.2 bounded, non-blocking WEXP

Scans call `WiFi.scanNetworks(true, true)` and are polled in `loop()`; DNS uses lwIP `dns_gethostbyname` with a callback. Deadlines: scan 12 s, DNS 4 s. Output is buffered and capped (`RadioConfig::outputCap`, 8192 bytes) with a `[TRUNCATED]` marker. At most 32 rows per band are kept. Results are cached per band for 15 s; `WIFI SCAN CACHE` never touches the radio. `RadioManager` allows one radio job at a time and releases stale ownership by deadline. While a TCP peer is owed an async result the 5 s idle timeout is suspended; the 30 s session cap remains.

## 01.4 Modular dispatcher

- `src/CommandRegistry.h`: `CommandRegistry`, `Dispatcher`, `Reply`/`BufferReply`, CAPS providers.
- `src/Commands.h`: built-in modules (core, wexp, nexus, ble, bridge, config).
- `CentinelV8.ino`: transport glue only; the old `dispatch()` if/else chain is removed. USB and TCP both call the same `execute()` → `Dispatcher::run()`.

### Registration API for other work packages (WP-08 MERCURY etc.)

Define this function once in any file compiled into the sketch:

```cpp
namespace nh {
void registerExternalCommands(CommandRegistry& reg) {
  reg.add({"MSG CAPS", "mercury", nullptr, cmdMsgCaps, CMD_NONE, 0, 0});
  reg.add({"MSG SEND", "mercury", "MSG SEND <text>", cmdMsgSend, CMD_MUTATING, 1, 8});
  reg.addCapsProvider("MERCURY", mercuryCapState);   // CapState (*)()
}
}
```

- `bool CommandRegistry::add(const CommandSpec&)`; `CommandSpec{name, module, usage, handler, flags, minArgs, maxArgs}`.
- `name` is canonical UPPERCASE; matching is case-insensitive and the longest registered name wins (`MSG SEND` beats `MSG`).
- `flags`: `CMD_MUTATING` (TCP requires token AUTH), `CMD_USB_ONLY`, `CMD_ASYNC` (informational), `CMD_HIDDEN`.
- Handler `void (*)(CmdContext&)`; `ctx.args` is the original-case argument text, `ctx.out` is a `Reply`.
- Input lines are limited to `nh::LINE_CAP` = 127 characters.
- Called once from `setup()` before `seal()`. The default is a weak no-op. `add()` returns false on duplicates, invalid names, a full table (72) or after sealing.
- CAPS providers: `bool addCapsProvider(const char* name, CapState (*fn)())`; states `AVAILABLE`, `UNCONFIGURED`, `UNREACHABLE`, `AUTH_REQUIRED`, `NOT_IMPLEMENTED`. Providers must not block. Up to 16.

## Recovery

No OTA, safe-mode or factory-reset path exists in CentinelV8 v8.0.1; recovery remains the documented full-flash USB backup/restore (`docs/OPERATOR.md`, `docs/V8-NEXUS.md`). Nothing here changes partitions or adds erase paths. USB serial command access is unchanged and does not depend on the TCP listener, so a disabled listener cannot lock out local diagnostics.
