# CENTINEL v8.0 NEXUS candidate
Clean replacement, not recovered v7.1.1. Preserve the complete current flash privately before replacement. Do not erase flash or change partition settings without verifying the board and backup. Configured binaries contain credentials.
- Framed TCP/2323, matching request IDs, one-shot frames, read-only legacy diagnostic subset. TCP accepts the configured NEXUS IPv4 and optionally PHOSPHOR IPv4; IP allowlisting is not cryptographic command authentication. USB CLI works offline.
- HMAC-SHA256 telemetry every 15 seconds, UDP/5515 to NEXUS from local port 5516. Signed matching acknowledgments, random boot ID, monotonic sequence and receiver challenge; 45s freshness. No command channel over UDP, no confidentiality. MQTT native TLS remains deferred; existing FABRIC stays unchanged. Receiver SQLite journal and local service logs are separate from existing CHRONICLE until integration is validated.
- Wi-Fi reconnect and autonomous diagnostics do not depend on NEXUS. Host loss does not reset the C5.
- BLE, Wi-Fi survey, ESP-NOW, Zigbee/Thread, raw capture and legacy bench modes are not implemented here. Unsupported commands are explicit errors, not success claims. MeshCore remains on PHOSPHOR's SX1262.
- MYAP reports current associated AP only, not a survey. NTP may use the configured public time server when network permits.
## Local build
Run python3 tools/configure.py from this repository on Mac. LocalConfig.h and the pairing key are not committed. Use Arduino ESP32 core 4.0.0 and prior validated C5 board/flash/partition settings. CI uses ESP32C5 Dev Module, huge_app as a compile candidate only, not proof of physical flash compatibility.
Verify in Arduino IDE first. For rollback use a full private flash backup with the exact same physical board and confirmed security/flash settings; do not share it.
## Receiver
Copy receiver.py and private pairing key to NEXUS. Run python3 receiver.py --bind 10.0.0.67 --peer 10.0.0.92 --key /path/to/key --db /path/to/centinel-v8.sqlite. Restrict to the authorized LAN and update DHCP addresses if changed. No wildcard or public listener. Run in foreground for initial qualification; supervised deployment is a separate acceptance step.
## Acceptance
1. Native parser and Python receiver tests; target compile.
2. Backup the existing physical flash; verify configuration and correct USB device.
3. Verify VERSION and PING locally, then TCP via FABRIC.
4. Start receiver, confirm signed telemetry and NEXUS STATUS authenticated.
5. Stop receiver; ensure status goes stale while PING continues. Restart receiver; verify new challenge and recovery.
6. Confirm heap, reconnect, old command compatibility, and restore if needed.
No hardware testing, production deployment, or flash is implied by this source commit.
