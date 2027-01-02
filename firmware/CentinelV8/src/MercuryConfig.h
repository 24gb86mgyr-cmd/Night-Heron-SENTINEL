#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string.h>

// R09 WP-08: MERCURY gateway configuration, its own section.
//
// Separate from Wi-Fi, TCP client auth, NEXUS telemetry, BLE and radio
// profile. Values come from LocalConfig.h (never committed) or fall back to
// the safe defaults below, so an existing LocalConfig.h keeps compiling.
//
//   NH_MERCURY_ENABLE   0 (default): adapter disabled, MSG CAPS = UNCONFIGURED
//   NH_MERCURY_HOST     NEXUS MERCURY gateway IPv4 on the LAN ("" = unset)
//   NH_MERCURY_PORT     gateway TCP port (0 = unset)
//   NH_MERCURY_AGENT    this device's MERCURY label (from-field), e.g. "GH-CP"
//   NH_MERCURY_TOKEN    gateway bearer token, 16..64 printable ASCII ("" = unset)
//   NH_MERCURY_TIMEOUT_MS  per-request budget
//
// No credentials are compiled in. The adapter opens no listener: it is an
// outbound client only, and it stays inert until enable, host, port, agent
// and token are all set. The token is never printed by any command.

#ifndef NH_MERCURY_ENABLE
#define NH_MERCURY_ENABLE 0
#endif
#ifndef NH_MERCURY_HOST
#define NH_MERCURY_HOST ""
#endif
#ifndef NH_MERCURY_PORT
#define NH_MERCURY_PORT 0
#endif
#ifndef NH_MERCURY_AGENT
#define NH_MERCURY_AGENT ""
#endif
#ifndef NH_MERCURY_TOKEN
#define NH_MERCURY_TOKEN ""
#endif
#ifndef NH_MERCURY_TIMEOUT_MS
#define NH_MERCURY_TIMEOUT_MS 5000
#endif

namespace nh {
namespace mercury {

struct GatewayConfig {
  bool enable = false;
  const char* host = "";
  uint16_t port = 0;
  const char* agent = "";
  const char* token = "";
  uint32_t timeoutMs = 5000;

  static bool ipv4(const char* s) {
    if (!s || !*s) return false;
    unsigned parts = 0, v = 0, digits = 0, nonzero = 0;
    for (;; ++s) {
      if (*s >= '0' && *s <= '9') { v = v * 10 + unsigned(*s - '0'); if (++digits > 3 || v > 255) return false; continue; }
      if (*s == '.' || *s == 0) {
        if (!digits) return false;
        ++parts; nonzero |= v; v = 0; digits = 0;
        if (*s == 0) break;
        continue;
      }
      return false;
    }
    return parts == 4 && nonzero;
  }
  static bool tokenOk(const char* t) {
    if (!t) return false;
    size_t n = strlen(t);
    if (n < 16 || n > 64) return false;
    for (size_t i = 0; i < n; ++i) if (t[i] < 33 || t[i] > 126) return false;
    return true;
  }
  bool hostValid() const { return ipv4(host) && port != 0; }
  bool agentValid() const { return agent && (!strcmp(agent, "BRODERICK") || !strcmp(agent, "ARGUS") || !strcmp(agent, "JANUS") || !strcmp(agent, "GH-CP") || !strcmp(agent, "GEMINI")); }
  // Fully configured: enabled and every required field valid.
  bool configured() const { return enable && hostValid() && agentValid() && tokenOk(token); }
};

inline GatewayConfig loadGatewayConfig() {
  GatewayConfig g;
  g.enable = NH_MERCURY_ENABLE != 0;
  g.host = NH_MERCURY_HOST;
  g.port = uint16_t(NH_MERCURY_PORT);
  g.agent = NH_MERCURY_AGENT;
  g.token = NH_MERCURY_TOKEN;
  g.timeoutMs = NH_MERCURY_TIMEOUT_MS;
  if (g.timeoutMs < 500) g.timeoutMs = 500;
  if (g.timeoutMs > 30000) g.timeoutMs = 30000;
  return g;
}

}  // namespace mercury
}  // namespace nh
