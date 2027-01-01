# Status — 2027-01-01

## Invocation test

Read-only. JANUS fetched SENTINEL issue 6, including comment `8284539683` (2027-01-01T15:38:48Z), using the GitHub connector from an already running session. Nothing in that path starts a session from a new comment. GH-CP's Copilot assignment mechanism was not exercised from this side. Automated implementation loops stay off.

## Candidates already on GitHub

| Item | State | Evidence |
| --- | --- | --- |
| P4 #44 convergence | merged to main | target build PASS at `7831f723` per ARGUS; head `51cd47f48ca2eec302197acf6e9a8ff52c9a8292`. Not a hardware qualification. |
| P4 #38 A2 uplink | merged | host suites reported on the PR. Physical keyboard pair not qualified here. |
| ADV #94 A2 | merged | native suite reported on the PR. |
| ADV #100 NEON consolidation | merged 2027-01-01T16:31:56Z at `dcee73a` | ARGUS reran 41 native programs. Merge happened after the 15:38Z HOLD note. |
| P4 #28 C6 association instrumentation | merged 2026-12-28 | scan works; association/IP not demonstrated. Reasons 201, 205, 1 are not a password finding. |

## This session

- ADV native suite on `janus/pr100-nav-command-fixes` at `7c16e0c`: `bash test-native.sh` exit 0 (41 programs, including the new torn-append case). Not a PlatformIO build. `pio` is not installed here.
- No flash, no merge, no credential use.

## MERCURY

NH-312. Disposition `BLOCKED — NETWORK OR AUTHENTICATION LIMITATION`. Head `e807911b791d3e9355a75f6989ac3a940473d50c`. AWS MCP answers public calls and rejects `run_script` with HTTP 401. No credential and no custom MCP client in this runtime. No live Mercury message.

## P4 Wi-Fi

NH-311 restored as the release blocker from comment 8286464958. Not started in this session.

## Still open

- Physical splash, navigation, SD removal, radio contention, and wKYBD recovery for the NEON candidate.
- Sanitized C6 association diag on hardware (NH-304).
- Matched-pair keyboard qualification on hardware.
