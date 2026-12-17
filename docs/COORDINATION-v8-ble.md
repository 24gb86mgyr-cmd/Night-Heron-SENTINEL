# CENTINEL v8 — BLE health + stability coordination

Status: feature branch `feat/v8-stability-ble-health`, not merged. Candidate, not stable.

This is cross-track coordination between the two Night Heron firmware efforts. They are two
**distinct firmware implementations for the same ESP32-C5 hardware**, flashed one at a time —
not two branches of one implementation.

## Two tracks

| | GPT track | Claude track |
|---|---|---|
| Repository | Night-Heron | Night-Heron-SENTINEL |
| Firmware | v8.0.0-mesh-zigbee | v8.0.x-nexus(-ble) candidate |
| Framework | Native ESP-IDF 5.5.6 | Arduino-ESP32 Core 4.0.0 |
| Primary module | Native Zigbee / 802.15.4 mesh | BLE health advertising |
| Current work | Radio lifecycle + stability diagnosis | BLE transport + TCP stability |
| HW qualification | In progress | Outstanding |

The physical C5 is currently running the ESP-IDF Zigbee image (confirmed live, 2026-12-16).
The CENTINEL Arduino build is an alternative image for the same board, not a co-resident add-on.
Parallel development now; consolidation (if any) only after each image independently qualifies.
Priority order: stability first, functional modules second, consolidation third.

## What this branch changes (Night-Heron-SENTINEL)
- Stability: `esp_wifi_set_ps(WIFI_PS_NONE)` after `WiFi.begin`; boot log of free heap +
  `ESP.getPsramSize()`. v8 already had single-peer + `setNoDelay` + idle/age timeouts.
- BLE health beacon added as `src/BleHealth.h`, started once Wi-Fi is up and refreshed on a
  fixed 30 s timer in `loop()`, ordered **before** `serve()` and independent of TCP session state.
- `BLE STATUS` reports the beacon truthfully; `CAPS` BLE line → `HEALTH_ADV_NONCONN`.
- Native CI gate extended with `tests/ble_health.cpp`.

## Wire schema (unchanged from v7.1.1 — decoder continuity)
- UUID `5c4e2101-7ac0-4b9a-8a13-d652731c9001`, legacy service data, non-connectable.
- 8-byte LE payload: `[0] schema=1 | [1] flags | [2:4] seq u16 | [4:8] uptime s u32`.
- flags: bit0 Wi-Fi assoc, bit1 PSRAM allocator-visible, bit2 free heap < 64 KiB.
- Reference vector (2026-12-11): `010505007d000000`. The host test asserts this layout.

## BLE radio transport (implemented; verification pending)
`advStart()` / `advRefresh()` in `BleHealth.h` are implemented against the Arduino-ESP32 4.0.0
BLE API, checked symbol-by-symbol against the 4.0.0 library source (`libraries/BLE/src`):
`BLE.begin`, `BLE.getAdvertising`, `BLEAdvType::NonConnectable`, `setInterval(ms,ms)`,
`BLEAdvertisementData::setServiceData`, `BLEUUID(const char*)`, `BTStatus::OK`. The original
`ESP32C5_BleHealth_Core4.ino` was **not found** in any of the four repos' main branches
(confirmed by the GPT track, 2026-12-16), so this was built from the real library source rather
than recovered. Still pending: the esp32c5 target compile (CI) and all hardware checks.

4.0.0 source findings (`libraries/BLE/src`):
- Advertisement = flags AD (3 B, LE-only `BrEdrNotSupported`) + 128-bit service-data AD (26 B)
  = 29 B; no local-name field (would exceed the 31 B legacy limit).
- Refresh needs no explicit `stop()`: `BLEAdvertising::start()` stops-and-re-arms if already
  advertising, so `setAdvertisementData()` + `start()` applies a fresh payload.
- A failed refresh retries at the next 30 s interval (bounded-rate, non-blocking); a failed
  `BLE.begin()` latches `INIT FAILED` with no retry. `esp_wifi_set_ps()` return is checked + logged.

Contract:
- `advStart(payload,8)`: init (name "centinel"), non-connectable undirected adv, ~1000–1200 ms,
  legacy service data {UUID above, payload}, start. Non-blocking. Return true on success.
- `advRefresh(payload,8)`: replace advertised service data; non-blocking, bounded recovery on
  failure. Return true on success.
- `begin()` calls `advStart` once on Wi-Fi-up; `tick()` calls `advRefresh` every 30 s iff
  `advStart` succeeded. Neither touches TCP/peer state.

## CI contract
- native: `c++17 -Wall -Wextra -Werror` on `tests/protocol.cpp` and `tests/ble_health.cpp`;
  `python3 -m unittest discover -s tests`.
- esp32: `arduino-cli core esp32:esp32@4.0.0`, `fqbn esp32:esp32:esp32c5`,
  `PartitionScheme=huge_app, CDCOnBoot=cdc`.

## Acceptance criteria (both tracks)
- [ ] Continuous beacon refresh during sustained TCP sessions; no stale payload after init.
- [ ] `tick()` not starved by `serve()` under load. Mitigation in place: `tick()` is ordered
      before `serve()` each loop and `serve()` is bounded (≤128 bytes, non-blocking reads);
      remaining risk is a blocking call inside `advRefresh`, which the contract forbids. Verify
      on hardware during sustained sessions.
- [ ] Explicit reporting of advertising failures; bounded, non-blocking recovery from transport failure.
- [ ] Measured TCP latency/reliability before vs after `WIFI_PS_NONE` (do not declare the
      historical stall resolved from a partial run).
- [ ] Stable internal heap during simultaneous Wi-Fi + BLE activity.
- [ ] No regression to session-dependent advertising.
- [ ] PSRAM enumeration confirmed on the N8R8 (beacon flag bit1 / boot log).

## Version plan
`VERSION` stays `v8.0.0-nexus-candidate` until the esp32c5 CI compile is green, then bump to
`v8.0.1-nexus-ble-candidate`. Not stable until hardware
qualification passes; do not merge to `main` before compile + review.
