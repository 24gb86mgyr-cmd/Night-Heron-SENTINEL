"""One-shot bridge. Refuses to run until the frame flag is explicit.

Credentials come only from the AWS default chain inside boto3. This process
does not accept key arguments and does not create or reconfigure the queue.
"""
import argparse
import sys
import tempfile

from mercury.bridge import QUEUE_URL, LocalMercury, Store, check_queue, pump


class BotoQueue:
    def __init__(self, client, url):
        self.client = client
        self.url = check_queue(url)

    def receive(self):
        response = self.client.receive_message(
            QueueUrl=self.url, MaxNumberOfMessages=1, WaitTimeSeconds=1, VisibilityTimeout=30)
        messages = response.get("Messages") or []
        if not messages:
            return None
        item = messages[0]
        return {"body": item.get("Body", ""), "receipt": item.get("ReceiptHandle", "")}

    def delete(self, receipt):
        self.client.delete_message(QueueUrl=self.url, ReceiptHandle=receipt)


def main(argv):
    parser = argparse.ArgumentParser(description="one-shot MERCURY bridge")
    parser.add_argument("--once", action="store_true")
    parser.add_argument("--queue-url", default=QUEUE_URL)
    parser.add_argument("--accept-unverified-frame", action="store_true")
    parser.add_argument("--db")
    args = parser.parse_args(argv)
    if not args.once or not args.accept_unverified_frame:
        print("refusing: live MERCURY framing is unverified; pass --once --accept-unverified-frame", file=sys.stderr)
        return 2
    try:
        check_queue(args.queue_url)
    except Exception:
        print("refusing: queue url is not the authorized Mercury queue", file=sys.stderr)
        return 2
    try:
        import boto3
    except ImportError:
        print("boto3 is not installed; no queue call was made", file=sys.stderr)
        return 3
    path = args.db or tempfile.mkstemp(prefix="mercury-", suffix=".sqlite")[1]
    client = boto3.client("sqs", region_name="us-east-1")
    status = pump(BotoQueue(client, args.queue_url), Store(path), LocalMercury())
    print(status)
    return 0 if status in ("idle", "acked", "duplicate") else 1


if __name__ == "__main__":
    raise SystemExit(main(sys.argv[1:]))
