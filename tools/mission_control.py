"""Read-only Mission Control R02. Run locally; no hardware requests."""
import argparse
import json
from datetime import datetime, timezone
from http.server import BaseHTTPRequestHandler, HTTPServer
from pathlib import Path

MAX_BYTES = 262144
FIELDS = ("state", "checked", "last_ok", "rtt_ms", "probes", "passed",
          "consecutive_misses", "recoveries", "median_ms", "p95_ms")
RADIO = ("rssi_dbm", "channel", "band", "nexus_reported")

def snapshot(path):
    with path.open("rb") as stream:
        raw = stream.read(MAX_BYTES + 1)
    if len(raw) > MAX_BYTES:
        raise ValueError("oversize snapshot")
    data = json.loads(raw)
    checked = datetime.fromisoformat(data["checked"])
    age = (datetime.now(timezone.utc) - checked).total_seconds()
    result = {key: data.get(key) for key in FIELDS}
    result["age_seconds"] = round(age, 1)
    result["fresh"] = 0 <= age <= 90
    result["radio"] = {key: (data.get("radio") or {}).get(key) for key in RADIO}
    radio_checked = data.get("radio_checked")
    radio_age = (datetime.now(timezone.utc) - datetime.fromisoformat(radio_checked)).total_seconds() if radio_checked else None
    result["radio_fresh"] = radio_age is not None and 0 <= radio_age <= 90
    result["history"] = [{"at": row.get("at"), "ms": row.get("ms")} for row in data.get("history", [])[-120:]]
    return result

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--status", type=Path, default=Path("/run/nh-sentinel-watch/status.json"))
    parser.add_argument("--port", type=int, default=8790)
    args = parser.parse_args()
    html = Path(__file__).resolve().parent.parent / "docs" / "mission-control-r02.html"
    class Handler(BaseHTTPRequestHandler):
        def setup(self):
            super().setup()
            self.connection.settimeout(3)
        def do_GET(self):
            if self.headers.get("Host") not in (f"127.0.0.1:{args.port}", f"localhost:{args.port}"):
                self.send_error(403)
                return
            try:
                if self.path == "/":
                    body, kind = html.read_bytes(), "text/html; charset=utf-8"
                elif self.path == "/status":
                    body, kind = json.dumps(snapshot(args.status), allow_nan=False).encode(), "application/json"
                else:
                    self.send_error(404)
                    return
            except (OSError, ValueError, TypeError, KeyError, AttributeError):
                self.send_error(503, "Snapshot unavailable")
                return
            self.send_response(200)
            self.send_header("Content-Type", kind)
            self.send_header("Content-Length", str(len(body)))
            self.send_header("Cache-Control", "no-store")
            self.send_header("X-Content-Type-Options", "nosniff")
            self.send_header("Content-Security-Policy", "default-src 'none'; script-src 'unsafe-inline'; style-src 'unsafe-inline'; connect-src 'self'; base-uri 'none'; frame-ancestors 'none'")
            self.end_headers()
            self.wfile.write(body)
        def log_message(self, *args):
            pass
    with HTTPServer(("127.0.0.1", args.port), Handler) as server:
        server.serve_forever()

if __name__ == "__main__":
    main()
