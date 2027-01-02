# R09 WP-01 production build notes — CENTINEL v8.1.0-r09-wp01-candidate

Unconfigured build (no `LocalConfig.h`), so the image contains no credentials and, with defaults, **does not open TCP/2323**. Not flashed.

## Toolchain

- arduino-cli 1.6.1
- esp32:esp32 core 4.0.0 (ESP-IDF 5.x bundled by the core)
- FQBN: `esp32:esp32:esp32c5:PartitionScheme=huge_app,CDCOnBoot=cdc` (same as `.github/workflows/v8.yml`; huge_app is a compile candidate, not proof of physical partition compatibility)

```sh
arduino-cli core install esp32:esp32@4.0.0 --additional-urls https://espressif.github.io/arduino-esp32/package_esp32_index.json
arduino-cli compile --fqbn esp32:esp32:esp32c5:PartitionScheme=huge_app,CDCOnBoot=cdc --output-dir build firmware/CentinelV8
```

Host tests:

```sh
c++ -std=c++17 -Wall -Wextra -Werror tests/protocol.cpp -o /tmp/nh-protocol && /tmp/nh-protocol
c++ -std=c++17 -Wall -Wextra -Werror tests/ble_health.cpp -o /tmp/nh-ble && /tmp/nh-ble
c++ -std=c++17 -Wall -Wextra -Werror tests/txguard.cpp -o /tmp/nh-txguard && /tmp/nh-txguard
c++ -std=c++17 -Wall -Wextra -Werror tests/dispatch.cpp -o /tmp/nh-dispatch && /tmp/nh-dispatch
python3 -m unittest discover -s tests -v
```

## Result (local build on the agent box, 2027-01-02)

- Compile: SUCCESS. Sketch 1,553,497 bytes (49% of 3,145,728). Globals 77,860 bytes (23% of 327,680).
- Host tests: protocol, ble_health, txguard, dispatch PASS; Python unittest 22 tests OK.

## Artifact SHA-256 (unconfigured build)

| File | Bytes | SHA-256 |
|---|---:|---|
| CentinelV8.ino.bin | 1553600 | `a3237838a9a8b166196a4117cf2a28e476bc218a05b478f1577adca1e4a7df0e` |
| CentinelV8.ino.bootloader.bin | 20192 | `220c608be4e85261881b1d2aa87e0aacf5f4e03ddc66468d36fb3a482559b317` |
| CentinelV8.ino.partitions.bin | 3072 | `aaae2888c5a6a348004b5b436f47abb25ae32e72d9003902955a998eda723edd` |
| CentinelV8.ino.merged.bin | 4194304 | `d2d8282e5f3d374d932115b9ae3a219685aaa93dc8f720846f0f2525d5d0dc85` |
| CentinelV8.ino.elf | 25625032 | `017c3f69ab656acbb5b26171680c61c44c1df490c81eb7a1a7ba4b9fcdf47544` |

Arduino builds embed build paths/timestamps in some outputs, so a rebuild elsewhere may differ byte for byte; compare sources and toolchain first. A configured build (with `LocalConfig.h`) has different hashes and must not be published.

## Source SHA-256 (working tree at build time)

| File | SHA-256 |
|---|---|
| firmware/CentinelV8/CentinelV8.ino | `49839b6cfd78f82a68f5fc9142286d1c1e36699c1ea69950b55d229ce6768641` |
| firmware/CentinelV8/Config.example.h | `c1d2d86ad5fc1aeeed041ce56df54dc2a48209a27eb8dc4fc85cb0f64e68666e` |
| firmware/CentinelV8/src/BleHealth.h | `0406e88af0fb38e208347e4915fbaf2cb497fd6d76d1a29054b4a19f161cdb12` |
| firmware/CentinelV8/src/CommandRegistry.h | `3914f2d58033b532f6bebf264a2dfd0ee6cf1aa9113c4f5e7be90d084762e985` |
| firmware/CentinelV8/src/Commands.h | `8b45d9b850c6a3f9bddd6e255fbc7446c623996b6c661f9ff3983cfc44df8948` |
| firmware/CentinelV8/src/ConfigManager.h | `c83cdcdc1e620d1866bbd634b552ecb5daebe932db5590faf9e17b09c62a2a9d` |
| firmware/CentinelV8/src/NexusLink.h | `cbdd344711595bff9f219b6ac7680ac75372b0420f82eea2edee50683b6fcc47` |
| firmware/CentinelV8/src/Protocol.h | `112be8fab3928ee0300836a6f82d5d0782bf451c00331bfecf575e8d1bd7b488` |
| firmware/CentinelV8/src/RadioManager.h | `d16a00b773f4f99fbd5f51306e2b84c36c0880015fc36f31c98c60a3b3831774` |
| firmware/CentinelV8/src/TxGuard.h | `225d1aee42f6b68e7613869a8efb8205302371fb10f6874ef3c5d0907886be89` |
| firmware/CentinelV8/src/WifiService.h | `7f5db030ff3d7b1e10c6c0d2224a7a0994d5a394d35540d61fbe27915853ce7b` |

## Enabling TCP for WEXP clients

In private `LocalConfig.h`: `NH_TCP_ENABLE 1`, the approved client addresses (`NH_NEXUS_IP`, `NH_ADV_IP`/`NH_PHOSPHOR_IP`, `NH_P4_IP`), and either `NH_TCP_AUTH_TOKEN` (clients must send `AUTH <token>` first) or `NH_TCP_WEXP_COMPAT 1` for legacy Cardputer mode 26 clients. Before flashing, keep a full private flash backup of the installed image for USB restore.
