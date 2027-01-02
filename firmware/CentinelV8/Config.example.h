#pragma once
// Copy or generate LocalConfig.h; never commit it.
// R09.4 RC-CORE: configuration is split into independent domains. Only the
// macros you set matter; every new macro defaults to the safe value shown here.
// Legacy macros (NH_WEXP_IP, NH_NEXUS_ENABLED) remain accepted as aliases.

// --- Wi-Fi station ---
#define NH_WIFI_SSID ""
#define NH_WIFI_PASSWORD ""
#define NH_WIFI_HOSTNAME "centinel"

// --- TCP/2323 command listener and approved clients ---
// Off by default. When enabled, only approved clients are accepted: NEXUS,
// the Cardputer ADV and the ESP32-P4. With no approved client it never starts.
#define NH_TCP_ENABLE 0
#define NH_TCP_PORT 2323
// Shared token, 16..64 printable ASCII. When set, every TCP connection must
// send "AUTH <token>" first. Without a token the listener stays off unless
// NH_TCP_WEXP_COMPAT is 1.
#define NH_TCP_AUTH_TOKEN ""
// Legacy WEXP clients (Cardputer mode 26) cannot send AUTH. Set to 1 to admit
// approved, allowlisted clients without a token; mutating commands stay
// refused over TCP in that mode.
#define NH_TCP_WEXP_COMPAT 0
// Cardputer ADV address. NH_ADV_IP is the canonical name; NH_PHOSPHOR_IP is
// the historical alias. Defining both to different non-zero addresses is an
// error (see ConfigManager.h).
#define NH_PHOSPHOR_IP "0.0.0.0"
// #define NH_ADV_IP "0.0.0.0"
// ESP32-P4 address. NH_WEXP_IP is accepted as an alias of NH_P4_IP.
#define NH_P4_IP "0.0.0.0"
// #define NH_WEXP_IP "0.0.0.0"

// --- NEXUS telemetry (HMAC-SHA256 UDP/5515) ---
// Separate from the TCP admission address. NH_NEXUS_ENABLED=0 disables
// telemetry even when NH_NEXUS_IP is set.
#define NH_NEXUS_IP "10.0.0.67"
#define NH_TELEMETRY_KEY ""
#define NH_NEXUS_ENABLED 1

// --- BLE health beacon ---
#define NH_BLE_ENABLE 1

// --- Radio profile ---
#define NH_RADIO_PROFILE "wexp"
#define NH_RADIO_SCAN_ENABLE 1
