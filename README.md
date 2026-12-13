<div align="center">

<img src="assets/sentinel-hero.svg" alt="Night Heron SENTINEL: independent TCP and BLE observation" width="100%">

# SENTINEL

**Independent communications. Independent observation.**

ESP32-C5 · CORE 4 · v7.1.1 BLE HEALTH · ENGINEERING CANDIDATE

[Mission control](#mission-control) · [Architecture](#system-architecture) · [Evidence](#qualification-evidence) · [Operator guide](docs/OPERATOR.md) · [Roadmap](#next-engineering-gates)

</div>

> Preserve the control plane. Observe before intervening. Qualify before claiming.
>
> Recorded baseline: December 11, 2026. Private engineering record, not a firmware release or live status feed.

## Mission control

| 01 / OPERATE | 02 / INVESTIGATE | 03 / DEVELOP |
| :--- | :--- | :--- |
| [Operator guide](docs/OPERATOR.md) | [Full engineering record](docs/ENGINEERING-RECORD.md) | [Parent Night Heron](https://github.com/24gb86mgyr-cmd/Night-Heron) |
| [Interactive console](docs/sentinel-console.html) | [BLE evidence](docs/ENGINEERING-RECORD.md#ble-health-experiment) | [WEXP lineage](https://github.com/24gb86mgyr-cmd/BitPirateC5WirelessExpander) |
| [Recovery](docs/OPERATOR.md#recovery-and-updates) | [Acceptance register](docs/ENGINEERING-RECORD.md#acceptance-register) | [Full roadmap](docs/ENGINEERING-RECORD.md#roadmap) |

Download the console HTML using GitHub's download control and open it locally in your browser. It includes an interactive BLE payload decoder, recorded evidence and a manual qualification checklist. It does not connect to hardware or upload firmware. GitHub's file preview shows source.

## System architecture

<img src="assets/sentinel-architecture.svg" alt="TCP and BLE observation routes, with planned and candidate nodes distinguished" width="100%">

SENTINEL is the independently powered ESP32-C5 communications node. The deployed v7.1.1 candidate preserves request-correlated TCP framing and adds non-connectable BLE health advertisements. EDGE and FABRIC are separate clients, not boot dependencies.

| Subsystem | Role | Recorded maturity |
| :--- | :--- | :--- |
| SENTINEL / C5 | Framed TCP and BLE health | Separately observed |
| EDGE / Cardputer | Portable control terminal | Candidate regression pending |
| FABRIC / Mac | Host probes and MQTT publication | Host architecture; no native C5 MQTT |
| OBSERVER R01 | TCP/BLE collection, SQLite, loopback dashboard | Host candidate; physical deployment unconfirmed |
| NEXUS / Orange Pi | Supervised Linux services | Planned |
| CHRONICLE | Durable history | Planned |

## Qualification evidence

<img src="assets/sentinel-evidence.svg" alt="38 of 38 supplied PINGs, four BLE records, static memory usage and pending concurrent qualification" width="100%">

| Measurement | Recorded result |
| :--- | :--- |
| Runtime identity | v7.1.1-ble-health-core4-candidate |
| Toolchain | Arduino-ESP32 4.0.0 / esptool 5.3.1 |
| Framed PING | 38/38 supplied samples; 120 originally planned |
| Complete transaction | 76.18–241.36 ms |
| BLE physical receipt | Four records, sequence 5–8, uptime 125–215 s |
| Application partition | 1,822,291 / 3,145,728 bytes (57.93%) |
| Compiler RAM | 129,148 / 327,680 bytes (39.41%) |

**TCP and BLE were not qualified simultaneously.** The partial TCP run is not endurance qualification; static RAM accounting does not establish runtime heap or PSRAM. Historical session stalls remain an open investigation.

### BLE health record / schema 1

| Byte offset | Width | Field |
| --- | --- | --- |
| 0 | 1 | Schema |
| 1 | 1 | Flags |
| 2 | 2 | Sequence, little-endian |
| 4 | 4 | Uptime seconds, little-endian |

Recorded example: **010505007d000000** → schema 1, flags 0x05, sequence 5, uptime 125 seconds. The payload is public and unauthenticated, not proof of identity or authorization. The [console](docs/sentinel-console.html) decodes samples locally.

## Operator workflow

1. Verify running VERSION and complete correlated PING frames using the [operator guide](docs/OPERATOR.md).
2. Preserve the working local recovery sketch and private configuration.
3. Capture independent TCP and BLE measurements simultaneously for coexistence qualification.
4. Record actual memory measurements and sanitized evidence.

[USB recovery utility](https://espressif.github.io/esptool-js/) · [WEXP firmware maintenance reference](https://github.com/24gb86mgyr-cmd/BitPirateC5WirelessExpander/blob/main/docs/FIRMWARE-UPDATE.md)

No verified project binary or OTA receiver is provided here. The external USB flasher is not wireless.

## Next engineering gates

| Gate | Completion criterion |
| --- | --- |
| Runtime memory | Internal heap, minimum heap, largest block and usable PSRAM measured |
| Concurrent observation | TCP and physical BLE measured together, including sustained sessions |
| Reliability | Randomized endurance, BLE-disabled baseline and Wi-Fi-loss recovery |
| EDGE regression | Full command catalog and Cardputer compatibility |
| Host evolution | R03.4 SERVICE, OBSERVER, CHRONOS, Native FABRIC, NEXUS and CHRONICLE |

See the [unabridged engineering record](docs/ENGINEERING-RECORD.md) for all original measurements, source review, historical compile failures, recovery paths and limitations. This interface update adds no hardware evidence and preserves the original engineering record in full. Firmware containing local credentials is intentionally excluded.
