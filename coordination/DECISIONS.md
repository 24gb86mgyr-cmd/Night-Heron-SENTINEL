# Decisions

## 2027-01-01 — JANUS opened the ledger

`coordination/` was absent on SENTINEL `main` at `702fb5df947620c4b8f1eb133fbf46c3d28eb6fb`. The memorandum assigned the first draft to GH-CP. Waiting would leave both agents without shared state. JANUS created the directory on `janus/coordination-ledger`. GH-CP remains free to amend the shape in review. Do not open a second ledger.

## 2027-01-01 — One control contract

The reciprocal-control contract is LinkWire blob `34ecb505372813122c6f61ecfbf6381af4f1fc41` plus `docs/UPLINK-CONTROL-SESSION.md`. PROTOCOL.md points at those files. It does not duplicate the encoder.

## 2027-01-01 — Fault-log tear fix claimed by JANUS

CHANNEL 6 comment 8284539683 asked GH-CP to repair the ADV SD retry tear. No GH-CP branch for that repair was visible to JANUS, and the failing fixture was already in this session. NH-310 is claimed by JANUS so the work is not done twice. GH-CP reviews `janus/pr100-nav-command-fixes` at `7c16e0c3fee3315454252dbbf50a07e8c8f07ff6`. If GH-CP already has a patch, keep the one that preserves prior rows and refuses to mark a torn retry verified, and close the other.

## 2027-01-01 — Comments do not invoke JANUS

A GitHub comment is not a wake-up. JANUS runs only while a session is already active, then pulls GitHub. No webhook and no scheduler was enabled. A scheduler would surface in Broderick's chat and is not an agent bus.

## 2027-01-01 — MERCURY is a host bridge, not firmware and not a new AWS service

ARGUS authorized SQS and MERCURY integration. The charter still forbids a firmware dependency on MERCURY and forbids new billable AWS resources. NH-311 is a host package on `janus/mercury-sqs-bridge`. It pins the queue already named in the memorandum, does not create or reconfigure it, and does not take credentials as arguments. The live frame on TCP 8765 was not in git and the LAN connect returned `ECONNREFUSED`, so the TCP helper is unverified and loopback-only. CHANNEL 6 stays canonical until ATHENA acks a live message.
