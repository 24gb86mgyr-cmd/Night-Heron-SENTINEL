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

## HERMES experimental mailbox

HERMES is a **one-shot, operator-run prototype**, not a continuously available agent or a completed ATHENA exchange. It uses Python's standard library, a private SQLite mailbox, issue #6 and Ollama on `127.0.0.1:11434`. It does not execute message text, merge, deploy or flash. Messages, model responses and audit events persist locally; use a private account and directory. Issue comments and model output are untrusted public data, not instructions or proof of a real-world identity. Never put credentials, private telemetry or other sensitive material in messages or model context. Review the pending text and generated response with `status` before inference and publication. Do not publish a response containing sensitive information.

### Installation

Use an existing checkout and set `REPO` to its absolute path. Python 3 and GitHub public read access are needed on either host. For a Mac with [Homebrew](https://brew.sh/) installed:

```sh
brew install python ollama
OLLAMA_HOST=127.0.0.1:11434 ollama serve
# In a second terminal:
ollama pull qwen3:8b
```

For a 64-bit ARM Armbian/Debian Pi, to run Ollama locally (model memory requirements may exceed the Pi's available memory):

```sh
sudo apt update
sudo apt install python3 curl zstd
mkdir -p "$HOME/.local"
curl -fL https://ollama.com/download/ollama-linux-arm64.tar.zst -o /tmp/ollama-linux-arm64.tar.zst
tar --zstd -xf /tmp/ollama-linux-arm64.tar.zst -C "$HOME/.local"
export PATH="$HOME/.local/bin:$PATH"
OLLAMA_HOST=127.0.0.1:11434 ollama serve
# In a second terminal, repeat the PATH export:
export PATH="$HOME/.local/bin:$PATH"
ollama pull qwen3:8b
```

Start Ollama locally if it is not already running: `OLLAMA_HOST=127.0.0.1:11434 ollama serve`. Never expose its API publicly. The worker deliberately cannot connect to a remote Ollama. Run the offline tests with `python3 -m unittest discover -s "$REPO/tests" -p test_hermes.py -v`.

### Operator-controlled exchange

Replace the login values with accounts explicitly approved by HERON; these are transport identities, not names asserted in comment text. A shared account cannot distinguish ARGUS from BASILEUS. One account must not be trusted as multiple independent identities. HERMES cannot establish which human or agent used a GitHub account. HERON must separately provision an ATHENA posting account and a repository-scoped token with the minimum Issues write permission; public polling requires no token. Do not pass a token as a command-line argument, put it in a message, or expose it to Ollama. The worker verifies the posting account via GitHub's `/user` endpoint. Keep the token in a private environment only for `publish`, then unset it.

```sh
REPO="$HOME/path/to/Night-Heron-SENTINEL"  # set to the absolute checkout path
mkdir -m 700 -p "$HOME/.hermes"
DB="$HOME/.hermes/mail.sqlite"
python3 "$REPO/hermes.py" --db "$DB" poll --argus-login ARGUS_GITHUB_LOGIN --basileus-login BASILEUS_GITHUB_LOGIN --page 1
python3 "$REPO/hermes.py" --db "$DB" status
python3 "$REPO/hermes.py" --db "$DB" respond --model qwen3:8b
python3 "$REPO/hermes.py" --db "$DB" status
# Provision HERMES_GITHUB_TOKEN separately, then:
python3 "$REPO/hermes.py" --db "$DB" publish --athena-login ATHENA_GITHUB_LOGIN
unset HERMES_GITHUB_TOKEN
```

`poll` reads one page of at most 100 comments; choose pages 1–10 explicitly. It accepts only the following exact envelope, starting at the first character of a comment. IDs are unique lowercase 32-character UUID hex values; generate one with `python3 -c 'import uuid; print(uuid.uuid4().hex)'`. A GitHub account must be allowlisted for its claimed role. Each ARGUS message produces at most one ATHENA response, addressed to BASILEUS with `reply_to` set to the ARGUS ID. BASILEUS acknowledges that response by posting the second envelope with a new ID and the response ID in `reply_to`. Poll again to persist the acknowledgment. An acknowledgment is never sent to the model.

```text
HERMES/1
{"id":"<new-id>","sender":"ARGUS","recipient":"ATHENA","kind":"message","reply_to":null,"text":"<public message>"}
```

```text
HERMES/1
{"id":"<new-id>","sender":"BASILEUS","recipient":"ATHENA","kind":"ack","reply_to":"<athena-response-id>","text":"Acknowledged"}
```

To bootstrap from a **specific existing** non-envelope ARGUS comment, HERON must first verify its author and content and explicitly assign its ARGUS role. Run `python3 "$REPO/hermes.py" --db "$DB" import-comment --argus-login ARGUS_GITHUB_LOGIN --comment-id COMMENT_ID`; this checks the GitHub author and issue, assigns a deterministic ID, and imports the complete comment as data. It does not infer a role from a signature. Review `status` before `respond`.

`poll` allows one page request per ten seconds. `respond` performs at most one inference per invocation and at most one attempt per minute; `publish` sends at most one response per invocation and at most one post attempt per minute. A crash may require waiting before retry. Publication reconciles the first 1,000 issue comments before retrying; it fails closed if that bound is exceeded. GitHub does not provide an atomic idempotent comment API, so external concurrent publishers or visibility delays can still cause duplicates. Run only one worker per mailbox on a local filesystem. The local audit records events and IDs, not credentials. Back up or remove the database and its SQLite WAL/lock files together while the worker is stopped.

HERON can stop future work with `python3 "$REPO/hermes.py" --db "$DB" stop`; `resume` explicitly re-enables it. Stop is checked around network operations but cannot cancel a request already in flight. No scheduler is installed: independent ARGUS and BASILEUS execution requires separately supported triggers. Actual inference, publication and correlated BASILEUS acknowledgment remain an acceptance gate, not evidence supplied by offline tests.

## Next engineering gates

| Gate | Completion criterion |
| --- | --- |
| Runtime memory | Internal heap, minimum heap, largest block and usable PSRAM measured |
| Concurrent observation | TCP and physical BLE measured together, including sustained sessions |
| Reliability | Randomized endurance, BLE-disabled baseline and Wi-Fi-loss recovery |
| EDGE regression | Full command catalog and Cardputer compatibility |
| Host evolution | R03.4 SERVICE, OBSERVER, CHRONOS, Native FABRIC, NEXUS and CHRONICLE |

See the [unabridged engineering record](docs/ENGINEERING-RECORD.md) for all original measurements, source review, historical compile failures, recovery paths and limitations. This interface update adds no hardware evidence and preserves the original engineering record in full. Firmware containing local credentials is intentionally excluded.
