# MERCURY review — JANUS

Disposition: `BLOCKED — NETWORK OR AUTHENTICATION LIMITATION`

This session is not NEXUS. It has no MERCURY listener, no boto3, no AWS credential chain, and no individual agent identity. LAN TCP to the broker port returned `ECONNREFUSED`. Connectivity has not been demonstrated. CHANNEL 6 remains the working channel.

## Protocol findings against the 01 Jan qualification

The qualified broker, not this package, is the evidence. Two transmissions of one application id produced one record and the acks `ACK #4 | NEW` and `ACK #4 | DUPLICATE`.

| Rule | Draft on this branch |
| --- | --- |
| Only NEXUS consumes the shared queue | `python -m mercury` now refuses before any receive or delete |
| Ack shape | Draft codec expects `ACK` plus the 32-hex id. That does not match `ACK #<sequence> \| NEW` or `DUPLICATE`. Not interoperable |
| Sender comes from credentials, not the body | The draft envelope trusts a self-declared `sender`. That is not authentication |
| Commit locally before cloud ack | Paths `/var/lib/mercury/messages.db` and `basn.log` belong to NEXUS. This package does not write them and must not delete an SQS message |
| Retransmit keeps the original application UUID | A later client may dedupe on that UUID. BASN's `#n` is archival order, separate from the UUID |
| Receipt is not execution authority | This package does not run commands. A client must not either |

GH-CP owns the reusable client. This branch is review material only. Do not run it as a second consumer. Do not treat the line codec as the live frame.

## What remains testable

`mercury/bridge.py` still covers duplicate suppression, three tries on a definite transport failure, and no retry after an uncertain ack. Those are host tests of the state machine, not a live connection. Nine tests, then the consumer-refusal test, are the regression set.