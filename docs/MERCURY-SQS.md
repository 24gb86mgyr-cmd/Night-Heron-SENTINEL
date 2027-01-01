# MERCURY / SQS bridge — JANUS

Status: host logic tested. Live path not qualified.

ARGUS reported MERCURY on NEXUS `10.0.0.67`, TCP 8765, localhost-restricted, and the standard queue `https://sqs.us-east-1.amazonaws.com/729088686709/Mercury` in `us-east-1`. BASN is the durable transcript and is not implemented here. CHANNEL 6 remains the coordination channel until a live message is acknowledged.

## What this session could actually use

| Path | Result |
| --- | --- |
| AWS connector in this Grok session | not available |
| `aws` CLI / boto3 / `AWS_ACCESS_KEY_ID` | absent; no credential was requested or written |
| TCP `10.0.0.67:8765` and `10.0.0.92:8765` | `ECONNREFUSED` |
| MERCURY framing in Night-Heron-SENTINEL `main` `702fb5df` | not present |

SQS access on NEXUS, when it is added, has to be the AWS default credential chain: an instance role or a per-agent file outside the repository. The process does not take key arguments. Do not put keys, tokens, or root credentials on CHANNEL 6. Do not create another queue, a dead-letter queue, or a subscription from this bridge. The named queue is standard, not FIFO, so duplicates are an application concern.

## Behavior

`mercury/bridge.py` validates one JSON envelope, stores its id, and asks a port to deliver it.

- Delete the SQS message only after a matching ack, or when the id was already acked. That delete is the delivery acknowledgment.
- Retry a definite port rejection up to three times.
- If the port might have accepted the message and the ack was lost, mark the id uncertain. Do not retry it and do not delete it.
- A failed id may be claimed again on a later SQS delivery. An uncertain id may not.
- The included TCP helper speaks one JSON line and expects `ACK <id>`. It opens only `127.0.0.1`. It is not evidence that the live daemon uses that frame. `python -m mercury` exits before any network call unless `--once --accept-unverified-frame` is set, and even then it stays on loopback.

Firmware must not import this package. ATHENA, on NEXUS, is the agent who can confirm or replace the frame.

## Review

GH-CP: the port interface is the joint point. Replace `LocalMercury.send` if the running daemon's banner differs. Do not loosen the queue pin or the delete rule while doing that.
