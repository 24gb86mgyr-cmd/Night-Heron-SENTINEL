# SENTINEL | ESP32-C5 engineering record

**Baseline:** v7.1.1-ble-health-core4-candidate  
**Status date:** 2026-12-11  
**Release state:** Flashed; framed TCP and physical BLE reception/refresh validated; simultaneous operation qualification pending.

SENTINEL is Night Heron's independently powered embedded communications and telemetry node. It is built on the ESP32-C5 Wireless Expander (WEXP) lineage and provides direct IP-based diagnostics to the Cardputer EDGE and the host-side FABRIC service. The v7.1.1 candidate adds an experimental, non-connectable BLE health advertisement intended to provide a second observation path when IP connectivity is unavailable.

This repository is an engineering record, not a claim that all described functionality is deployed. It intentionally excludes firmware containing local credentials, raw device identifiers, network addresses, and unrelated legacy radio utilities.

## Architecture

```mermaid
flowchart TD
    E[EDGE: Cardputer / ESP32-S3] -->|Framed TCP| S[SENTINEL: ESP32-C5]
    F[FABRIC: Mac host] -->|Framed PING / TCP 2323| S
    F -->|MQTT QoS 1| L[Operations Lab]
    S -->|BLE health advertisement: RF validated| B[Mac / CoreBluetooth receiver]
    S -.->|TCP probes| O[OBSERVER R01: host candidate]
    B -.-> O
    O -.-> D[SQLite / local dashboard: candidate]
    F -.->|Planned migration| N[NEXUS: Orange Pi Linux]
    S -.->|Planned native MQTT/TLS| N
    N -.-> C[CHRONICLE: persistent history]
```

The current firmware preserves the interactive menu and request-correlated TCP framing. EDGE and FABRIC are independent clients, not prerequisites for SENTINEL's boot. Native C5 MQTT is not enabled in the current baseline. NEXUS remains planned. OBSERVER R01 is a separate host-side candidate for concurrent TCP and BLE observation, SQLite history and an HTTP dashboard; physical deployment is unconfirmed. Dedicated CHRONICLE infrastructure remains planned.

## Hardware and toolchain

| Component | Evidence / configuration |
|---|---|
| Chip | ESP32-C5 revision 1.0, reported by esptool |
| CPU | Single main core plus low-power core; 240 MHz reported |
| Radio | Dual-band Wi-Fi 6, BLE 5 and IEEE 802.15.4 silicon capabilities |
| USB | Native USB-Serial/JTAG |
| Toolchain | Arduino-ESP32 4.0.0, esptool 5.3.1 |
| BLE backend | NimBLE enabled in the installed C5 SDK for both inspected QSPI variants |
| External RAM | No allocator-visible PSRAM reported in four BLE observations; exact capacity and physical configuration unverified |
| Application partition | 3,145,728 bytes |
| Application usage | 1,822,291 bytes (57.93%); 1,323,437 bytes remaining |
| Compiler RAM accounting | 129,148 / 327,680 bytes (39.41%); 198,532 bytes remaining before runtime allocations |

Static memory accounting does not establish runtime heap, fragmentation or PSRAM availability. Silicon radio support does not prove that every radio mode has been enabled or tested.

## Development history

| Lineage | Disposition |
|---|---|
| WEXP v6 bridge stable | Historical source; not the deployed firmware |
| SENTINEL v7.0 | Prior working recovery baseline |
| v7.1 BLE HEALTH | Original 3.3.7-specific compatibility guard rejected the installed Core 4 environment |
| v7.1.1 CORE4 | Successfully compiled and flashed using Arduino-ESP32 4.0.0 |
| R03.4 SERVICE | Separate host-side reliability specification; implementation pending |

The Core 4 migration uses the redesigned BLE singleton and advertising handle, `BLEAdvType::NonConnectable`, millisecond advertising intervals, the new raw advertisement builder and `BTStatus` operation results. Host-side mock tests cover application logic but do not establish real NimBLE behavior.

The subsequent attempt to build the separate v6 sketch encountered a const-pointer mismatch in `HTTPClient::collectHeaders`, followed by a duplicate-definition linker conflict involving a legacy raw-frame validation override. The v6 build did not reach upload. A subsequent VERSION transaction independently confirmed that the deployed device remained on v7.1.1. Do not use linker overrides or bypass native frame validation to reconcile the older branch.

## Verified deployment and protocol

The successful flash log reports verified data hashes for the bootloader (0x2000), partition table (0x8000), boot application selector (0xe000) and application (0x10000). The application binary written was 1,822,400 bytes, including binary overhead. A reset was initiated; subsequent framed responses confirm runtime execution.

The direct TCP service on port 2323 was verified using the following transactions (replace the placeholder with the authorized lab device address):

```sh
printf '@C5 a1b2c3d4 VERSION\n' | nc -w 10 <DEVICE_IP> 2323
printf '@C5 a1b2c3d5 PING\n' | nc -w 10 <DEVICE_IP> 2323
```

Observed response frames, with the preceding interactive banner omitted:

```text
@C5 BEGIN a1b2c3d4
ESP32-C5 BRIDGE VERSION: v7.1.1-ble-health-core4-candidate
@C5 END a1b2c3d4

@C5 BEGIN a1b2c3d5
PONG FROM ESP32-C5
@C5 END a1b2c3d5
```

The response identifiers matched the requests. PING and VERSION are verified; the full command catalog and Cardputer WEXP integration have not been requalified on this candidate.

## Preliminary performance evidence

A sequential Python harness used one TCP connection per framed PING, a nominal five-second sampling interval, a two-second connect timeout, a three-second overall transaction deadline and a bounded response size. The first 38 of 120 planned samples were supplied:

| Metric | Observed result |
|---|---|
| Successful framed PONG responses | 38 / 38 |
| Reported timeouts or incomplete frames | 0 |
| TCP establishment range | 6.62–104.94 ms |
| Complete transaction range | 76.18–241.36 ms |
| Separate ICMP check | 4 / 4 responses, zero loss; 80.659 ms average |
| Separate TCP port check | Open |

This is a partial run, not a completed endurance test. The intermittent historical session stall was not reproduced in the supplied sample; it has not been demonstrated resolved. The regular latency variation is a hypothesis-generating observation, not proof of power-save or radio scheduling effects. First-byte timing can include the interactive banner. BLE advertising activity was not independently confirmed during these samples.

## BLE HEALTH experiment

The candidate is intended to broadcast an eight-byte little-endian health record in legacy service data under UUID `5c4e2101-7ac0-4b9a-8a13-d652731c9001`. The payload comprises a schema byte, flags byte, 16-bit sequence number and 32-bit uptime. The nominal sampling interval is 30 seconds, and advertising interval is 1–1.2 seconds. The payload excludes Wi-Fi credentials and network identifiers. It is public and unauthenticated, not proof of device identity or authorization.

The experiment reserves the BLE stack for advertising. It uses memory protection and radio coordination logic; exact hardware timings and runtime behavior are unverified. BLE initialization occurs in the service loop, so startup latency and subsequent radio operation require measurement. Physical BLE reception and advancing sequence have been demonstrated. Startup latency, operation without Wi-Fi, sustained-session deferral and simultaneous TCP/BLE qualification remain open.

### Physical BLE evidence (2026-12-11)

The Mac received four matching eight-byte service-data records using Bleak 3.1.0 and CoreBluetooth during a 120-second scan.

| Local receipt | RSSI (dBm) | Schema | Flags | Sequence | Uptime (s) | Raw payload |
|---|---:|---:|---:|---:|---:|---|
| 13:34:52 | -29 | 1 | 0x05 | 5 | 125 | `010505007d000000` |
| 13:35:38 | -35 | 1 | 0x05 | 6 | 155 | `010506009b000000` |
| 13:35:52 | -34 | 1 | 0x05 | 7 | 185 | `01050700b9000000` |
| 13:36:23 | -35 | 1 | 0x05 | 8 | 215 | `01050800d7000000` |

Consecutive sequence values and exact 30-second uptime increments establish autonomous refresh in this observed window. Host reception intervals differ from device sampling intervals. Mean RSSI was -33.25 dBm; range and packet delivery rate are not established. Per the reported flag mapping, 0x05 indicates Wi-Fi connected, no allocator-visible PSRAM and internal free heap below 64 KiB. Exact memory values, physical PSRAM presence and configuration remain unverified. Native MQTT was disabled in the preceding baseline; no active MQTT connection is established by these records.

The supplied source review identifies a session-active interlock deferring BLE initialization and refresh, with BLE tick preceding TCP service. Sustained sessions may therefore defer fresh payloads. Initialization can still overlap an incoming connection before acceptance. Separate boot, sustained-session and simultaneous-load tests are needed.

### Host observer candidate

OBSERVER R01.0 was prepared separately to combine randomized framed PING probes, BLE callbacks, SQLite persistence and a loopback dashboard. Its earlier reported 10/10 host-test result is not independent hardware qualification. Deployment and simultaneous physical operation remain unconfirmed. The next engineering gate is concurrent observation, runtime memory measurement and sustained-session characterization.

## Acceptance register

- [x] Core 4 compilation and application partition fit
- [x] Physical flash and hash verification
- [x] Runtime firmware identity
- [x] Wi-Fi reachability and TCP listener
- [x] Complete matching PING and VERSION frames
- [x] First 38 supplied repeated PING transactions
- [x] BLE service-data reception from an independent receiver
- [x] Payload sequence progression across sampling intervals
- [ ] Internal free/minimum heap, largest free block, usable PSRAM
- [ ] Simultaneous BLE reception and TCP performance measurement
- [ ] Comparable BLE-disabled baseline and randomized polling endurance
- [ ] BLE reception during Wi-Fi loss and TCP recovery after reconnect
- [ ] Full Cardputer compatibility regression and release qualification

## Roadmap

1. **v7.1.1 BLE HEALTH qualification:** physical advertisements and refresh verified; measure runtime memory and qualify coexistence; preserve the known-good recovery sketch.
2. **Session reliability:** reproduce and classify historical stalls with phase-aware, bounded PING probes and correlated device logs. Do not claim resolution from a partial successful run.
3. **R03.4 SERVICE:** dedicated host sampling worker, deterministic observation IDs, separation of sample and publication identity, 30-second cadence, 75-second freshness, read-only HTTP health, conservative subprocess ownership and orderly shutdown. No embedded firmware changes required by this host release.
4. **BLE SERVICE:** authenticated, read-only GATT diagnostics and explicitly enrolled sensor integration after advertising qualification.
5. **CHRONOS:** characterize runtime PSRAM and implement bounded volatile telemetry history; do not treat external RAM as persistent storage.
6. **Native FABRIC:** authenticated MQTT/TLS, bounded outbox, reconnect/backoff and independent diagnostics. Confirm memory and radio budgets physically.
7. **NEXUS:** Linux-hosted supervised services, restricted network exposure, durable CHRONICLE storage, and eventually multi-node federation and analytical workloads.

## Provenance and recovery

- [Night-Heron](https://github.com/24gb86mgyr-cmd/Night-Heron): parent project and host infrastructure.
- [BitPirateC5WirelessExpander](https://github.com/24gb86mgyr-cmd/BitPirateC5WirelessExpander): historical WEXP protocol reference. Repository contents do not determine installed firmware identity.
- [Espressif C5 BLE programming guide](https://docs.espressif.com/projects/esp-idf/en/stable/esp32c5/api-guides/ble/index.html).
- [Arduino-ESP32 4.0.0 BLE source](https://github.com/espressif/arduino-esp32/tree/4.0.0/libraries/BLE/src).

Local recovery sketches: `~/Downloads/ESP32C5_Sentinel/ESP32C5_Sentinel.ino` (v7.0) and `~/Downloads/ESP32C5_BleHealth_Core4/ESP32C5_BleHealth_Core4.ino` (v7.1.1). Verify the running version before reflashing; a compile failure alone does not change the installed firmware. Preserve private `SentinelLocal.h` outside source control. Rotate any credentials previously exposed in legacy source.

Evidence basis: user-supplied compile/upload and Terminal logs dated 2026-12-11, prior candidate design and host test reports. No new physical tests were executed when writing this document. This is a documentation-only baseline, not a firmware release.
