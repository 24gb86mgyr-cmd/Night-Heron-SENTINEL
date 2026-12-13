# SENTINEL / Operator guide

[Home](../README.md) · [Engineering record](ENGINEERING-RECORD.md) · [Offline console](sentinel-console.html)

## Read-only checks

Replace DEVICE_IP with the authorized lab device address. Commands are read-only; a listening port alone does not establish correct framing.

```sh
DEVICE_IP='REPLACE_WITH_AUTHORIZED_DEVICE_IP'
printf '@C5 a1b2c3d4 VERSION\n' | nc -w 10 "$DEVICE_IP" 2323
printf '@C5 a1b2c3d5 PING\n' | nc -w 10 "$DEVICE_IP" 2323
```

Verify matching BEGIN and END identifiers and the expected payload. The recorded version was v7.1.1-ble-health-core4-candidate, not a guarantee of the currently installed build.

## BLE interpretation

Match the service-data UUID documented in the [engineering record](ENGINEERING-RECORD.md#ble-health-experiment). Decode eight bytes using little-endian sequence and uptime. Under the reported mapping, flags 0x05 indicate Wi-Fi connected, no allocator-visible PSRAM and internal free heap below 64 KiB. This is not proof of physical PSRAM presence, identity, authorization or live status. Record independent receipt time; the 30-second nominal sampling interval is not the receiver delivery interval.

## Recovery and updates

Preserve the known working local recovery sketches and private header described in the [engineering record](ENGINEERING-RECORD.md#provenance-and-recovery). Retain verified toolchain and partition settings. The historical v6 compile failure did not change the installed device; do not bypass native frame validation.

[Espressif USB flasher](https://espressif.github.io/esptool-js/) is USB serial, not wireless. [WEXP maintenance guide](https://github.com/24gb86mgyr-cmd/BitPirateC5WirelessExpander/blob/main/docs/FIRMWARE-UPDATE.md) describes potential OTA requirements, not verified SENTINEL support. No firmware image is supplied here. Do not erase or guess offsets.

## Qualification

Keep TCP and BLE evidence separate until concurrently measured. Use the [acceptance register](ENGINEERING-RECORD.md#acceptance-register) to plan runtime memory, sustained-session, Wi-Fi-loss and EDGE regression tests. Keep services on a trusted local network; no public exposure or port forwarding. The offline console sends no network requests, stores no telemetry and performs no firmware writes.
