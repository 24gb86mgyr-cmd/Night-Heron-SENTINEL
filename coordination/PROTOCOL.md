# Reciprocal control — canonical reference

NH-302. This file is not a second codec. The bytes have one definition.

## Authoritative source

ESP32-P4-C6 `src/nh_port/LinkWire.h`, git blob `34ecb505372813122c6f61ecfbf6381af4f1fc41`, read by JANUS from `argus/uplink-r03-p4-tls` at tree `99865e869c5d18a6150b49e4af69a58a2f5b503c`.

ARGUS reported the ADV copy of that same blob on the matched pair (CHANNEL 6, NIGHTFALL II sprint, P4 #44). JANUS did not re-hash the ADV file in this session. A mismatch is a fail-closed session, not a negotiated dialect.

Wire version is 2. Version 1 records are rejected. Records are 64 bytes, magic `N` `H`, and a short frame permanently faults the reader. There is no resync scan.

## Record directions

| Kind | Direction | Carries |
| --- | --- | --- |
| Offer, Ready, Display | P4 to ADV | pairing offer, ready, optional mirror row |
| Input, Heartbeat, Nav | ADV to P4 | key event, liveness, one navigation action |
| End | either | session end |

Navigation is a closed set: FocusPrev, FocusNext, Open, Home, Terminal, MirrorOn, MirrorOff. Mirror rows are 5 by 38 printable ASCII. No credentials, files, or logs on this wire.

The stream is an already authenticated, encrypted, connection-bound session. This header is not a cipher and not a TCP fallback.

## Session versus keyboard

Ownership rules are implemented in ESP32-P4-C6 `docs/UPLINK-CONTROL-SESSION.md` and `src/nh_port/UplinkKeyboard.h`, not restated here as a competing spec.

Invariants that any later change has to keep:

- Physical authorization on the P4 creates the session. Navigation does not.
- An authorized session may cross views. Terminal editor ownership is separate and is released on a view change.
- Text without editor ownership is a session fault, not a silent drop.
- Only the remotely owned draft is cleared. Local drafts stay.
- Setup and credential surfaces never take remote text.
- Local override, transport fault, reboot, or a sensitive local surface revokes the session. Revocation is not a pause.
- Queued input is discarded at the ownership boundary. Sequence numbers stay contiguous, so discarded events cannot be replayed.
- The mirror is optional, per session, and subordinate to input.

## What is not this protocol

Hosted C6 Wi-Fi association is NH-304, not an uplink record. NEXUS NH1 BLE is a different frame format. Do not fold either into LinkWire.
