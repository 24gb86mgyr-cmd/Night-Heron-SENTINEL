# Mission Control R02 — ARGUS

Candidate, not deployed. Existing offline console and firmware remain unchanged.

## Operation after review

On NEXUS, from a checkout of this branch, run `python3 tools/mission_control.py` as an unprivileged user with read access to the existing status file. No sudo, no service installation. On Mac, open an SSH tunnel: `ssh -N -L 8790:127.0.0.1:8790 broderick@10.0.0.67`. Open http://127.0.0.1:8790 locally. Stop the adapter and tunnel with Ctrl+C. No heartbeat changes.

The adapter binds only loopback, serves only two fixed GET paths, reads a bounded JSON snapshot and selects telemetry fields. It never connects to C5, changes settings, or writes history. Browser refresh is five seconds; hardware cadence is unchanged. Stale or future-dated samples are flagged; radio freshness is independent. Export is manual. Inspect exports before sharing. No credentials belong in Git.

## Recorded recovery evidence — 19 Dec 2026

05:52:39 EST: 6/6 successful probes, zero consecutive misses, median 99.45 ms, latest 156.1 ms, RSSI -54 dBm, channel 44, 5 GHz. NEXUS service memory 16,269,312 bytes; zero automatic restarts. Both IPs retained after reconnection. This is initial recovery evidence, not endurance qualification. Earlier wall-clock timestamps disagree with uptime; clock adjustment is a hypothesis.

## Gates before deployment

- Review source and verify deployed heartbeat source parity with parent repository.
- Test missing, malformed, oversized and stale snapshots; independent stale radio; invalid Host and unsupported paths.
- Test browser layout, export and unavailable/recovery transitions.
- Verify adapter resource use and absence of extra C5 connections.
- Preserve original offline BLE decoder and qualification checklist.
- HERON authorizes merge and deployment separately.

Durable CHRONICLE, physical BLE OBSERVER, automatic qualification and service memory collection are future work, not implemented here.
