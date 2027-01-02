#pragma once
#include <Arduino.h>
#include <WiFi.h>
#include <esp_system.h>
#include <time.h>
#include "BleHealth.h"
#include "CommandRegistry.h"
#include "ConfigManager.h"
#include "NexusLink.h"
#include "RadioManager.h"
#include "WifiService.h"

// R09 WP-01 built-in command modules. Each module registers its own commands
// with the CommandRegistry; the .ino contains no command parsing.
//
//   core     PING VERSION INFO STATUS SYSTEM UPTIME MEMORY TIME CAPS HELP ...
//   wexp     COMMANDS LS WIFI HELP WIFI SCAN24 WIFI SCAN5 DNS LOOKUP SELFTEST
//   nexus    NEXUS STATUS
//   ble      BLE STATUS
//   bridge   BRIDGE STATUS
//   config   CONFIG STATUS (never prints secrets)

namespace nh {

struct Runtime {
  const Config* cfg = nullptr;
  NexusLink* nexus = nullptr;
  BleHealth* ble = nullptr;
  WifiService* wifi = nullptr;
  RadioManager* radio = nullptr;
  CommandRegistry* registry = nullptr;
  const char* version = "";
  const IPAddress* nexusIp = nullptr;
  bool wifiConfigured = false;
  bool tcpListening = false;
  bool tcpTokenRequired = false;
  uint32_t tcpServed = 0;
  uint32_t tcpRejected = 0;
  uint32_t tcpAuthFailures = 0;
  uint32_t commandsRun = 0;
};

// Adapts nh::Reply to Arduino Print for existing modules (BleHealth::status).
class ReplyPrint : public Print {
 public:
  explicit ReplyPrint(Reply& r) : r_(r) {}
  size_t write(uint8_t b) override { char c = char(b); return r_.write(&c, 1); }
  size_t write(const uint8_t* b, size_t n) override { return r_.write(reinterpret_cast<const char*>(b), n); }
 private:
  Reply& r_;
};

inline Runtime& rt() { static Runtime r; return r; }

inline const char* bandNow() { int c = WiFi.channel(); return bandOf(c); }

inline void printInfo(Reply& out) {
  out.printf("Chip: ESP32-C5\nFirmware: %s\nIP: %s\nRSSI: %d\nFree heap: %lu\n", rt().version,
             WiFi.localIP().toString().c_str(), int(WiFi.RSSI()), (unsigned long)ESP.getFreeHeap());
}
inline void printStatus(Reply& out) {
  bool up = WiFi.status() == WL_CONNECTED;
  out.printf("Wi-Fi: %s\n", up ? "CONNECTED" : "DISCONNECTED");
  if (up) out.printf("SSID: %s\nRSSI: %d\nChannel: %d\nBand: %s\n", WiFi.SSID().c_str(), int(WiFi.RSSI()), int(WiFi.channel()), bandNow());
  out.printf("TCP: %u %s\nNEXUS: %s\n", unsigned(rt().cfg->tcp.port), rt().tcpListening ? "LISTENING" : "OFF", rt().nexus->state(millis()));
}

// ---- core ----
inline void cmdPing(CmdContext& c) { c.out.line("PONG FROM ESP32-C5"); }
inline void cmdVersion(CmdContext& c) { c.out.printf("ESP32-C5 BRIDGE VERSION: %s\nTCP: %u\n", rt().version, unsigned(rt().cfg->tcp.port)); }
inline void cmdInfo(CmdContext& c) { printInfo(c.out); }
inline void cmdStatus(CmdContext& c) { printStatus(c.out); }
inline void cmdSystem(CmdContext& c) { printInfo(c.out); printStatus(c.out); c.out.printf("Reset reason: %d\n", int(esp_reset_reason())); }
inline void cmdUptime(CmdContext& c) { c.out.printf("Uptime (s): %lu\n", (unsigned long)(millis() / 1000)); }
inline void cmdMemory(CmdContext& c) {
  c.out.printf("Free heap: %lu\nMin free: %lu\nMax alloc: %lu\nPSRAM: %lu\n", (unsigned long)ESP.getFreeHeap(),
               (unsigned long)ESP.getMinFreeHeap(), (unsigned long)ESP.getMaxAllocHeap(), (unsigned long)ESP.getPsramSize());
}
inline void cmdChannel(CmdContext& c) { c.out.printf("Channel: %d\nBand: %s\n", int(WiFi.channel()), bandNow()); }
inline void cmdNetinfo(CmdContext& c) {
  c.out.printf("IP: %s\nGateway: %s\nSubnet: %s\nRSSI: %d\n", WiFi.localIP().toString().c_str(), WiFi.gatewayIP().toString().c_str(),
               WiFi.subnetMask().toString().c_str(), int(WiFi.RSSI()));
}
inline void cmdMyap(CmdContext& c) {
  c.out.printf("Associated AP only (no scan)\nSSID: %s\nChannel: %d\nRSSI: %d\n", WiFi.SSID().c_str(), int(WiFi.channel()), int(WiFi.RSSI()));
}
inline void cmdTime(CmdContext& c) {
  time_t t = time(nullptr);
  if (t < 1704067200) c.out.line("ERR CLOCK NOT SYNCHRONIZED");
  else c.out.printf("UTC epoch: %lld\n", (long long)t);
}
inline void cmdCaps(CmdContext& c) {
  c.out.println("TCP=FRAMED_READ_ONLY\nNEXUS=HMAC_TELEMETRY_V1\nWIFI=ASSOCIATION_DIAGNOSTICS");
  c.out.printf("BLE=%s\n", rt().ble->up() ? "HEALTH_ADV_NONCONN" : "HEALTH_ADV_NONCONN_DOWN");
  c.out.println("ZIGBEE=NOT_IMPLEMENTED\nTHREAD=NOT_IMPLEMENTED\nLORA=EXTERNAL_PHOSPHOR\nCAPTURE=NOT_IMPLEMENTED");
  c.out.printf("SCAN=%s\nDNS=ASYNC_BOUNDED\nDISPATCH=REGISTRY_V1\n", rt().radio->scanAllowed() ? "ASYNC_BOUNDED" : "DISABLED");
  c.out.printf("TCP_LISTENER=%s\nTCP_AUTH=%s\n", rt().tcpListening ? "ON" : "OFF",
               rt().tcpTokenRequired ? "TOKEN" : (rt().cfg->tcp.wexpCompat ? "ALLOWLIST_WEXP_COMPAT" : "NONE"));
  rt().registry->writeCaps(c.out);
}

// Built-in CAPS providers.
inline CapState capWifi() { return !rt().wifiConfigured ? CapState::Unconfigured : WiFi.status() == WL_CONNECTED ? CapState::Available : CapState::Unreachable; }
inline CapState capTcp() {
  const TcpAuthConfig& t = rt().cfg->tcp;
  if (!t.enable) return CapState::Unconfigured;
  if (!t.listenerAllowed()) return CapState::AuthRequired;
  return rt().tcpListening ? CapState::Available : CapState::Unreachable;
}
inline CapState capNexus() {
  if (!rt().cfg->nexus.valid()) return CapState::Unconfigured;
  const char* st = rt().nexus->state(millis());
  return !strcmp(st, "AUTHENTICATED") ? CapState::Available : CapState::Unreachable;
}
inline CapState capBle() { return !rt().cfg->ble.enable ? CapState::Unconfigured : rt().ble->up() ? CapState::Available : CapState::Unreachable; }
inline CapState capScan() { return rt().radio->scanAllowed() ? CapState::Available : CapState::NotImplemented; }
inline CapState capZigbee() { return CapState::NotImplemented; }
inline bool registerBuiltinCaps(CommandRegistry& reg) {
  bool ok = true;
  ok = reg.addCapsProvider("WIFI", capWifi) && ok;
  ok = reg.addCapsProvider("TCP", capTcp) && ok;
  ok = reg.addCapsProvider("NEXUS", capNexus) && ok;
  ok = reg.addCapsProvider("BLE", capBle) && ok;
  ok = reg.addCapsProvider("WIFI_SCAN", capScan) && ok;
  ok = reg.addCapsProvider("ZIGBEE", capZigbee) && ok;
  ok = reg.addCapsProvider("THREAD", capZigbee) && ok;
  return ok;
}
inline void listCommands(Reply& out, bool verbose) {
  CommandRegistry& r = *rt().registry;
  if (!verbose) {
    bool first = true;
    for (size_t i = 0; i < r.size(); ++i) {
      const CommandSpec& s = r.at(i);
      if (s.flags & CMD_HIDDEN) continue;
      if (!first) out.puts(" ");
      out.puts(s.name);
      first = false;
    }
    out.puts("\n");
    return;
  }
  for (size_t i = 0; i < r.size(); ++i) {
    const CommandSpec& s = r.at(i);
    if (s.flags & CMD_HIDDEN) continue;
    out.printf("%-20s %-7s%s%s%s\n", s.name, s.module, (s.flags & CMD_MUTATING) ? " mutating" : "",
               (s.flags & CMD_USB_ONLY) ? " usb-only" : "", (s.flags & CMD_ASYNC) ? " async" : "");
  }
}
inline void cmdCommands(CmdContext& c) { listCommands(c.out, false); }
inline void cmdLs(CmdContext& c) {
  if (c.argc == 0) { listCommands(c.out, false); return; }
  char a[8], t[LINE_CAP + 1];
  canonical(trimArgs(c.args, t, sizeof t), a, sizeof a);
  if (!strcmp(a, "-L")) listCommands(c.out, true);
  else if (!strcmp(a, "-V")) cmdVersion(c);
  else if (!strcmp(a, "-A") || !strcmp(a, "-AL") || !strcmp(a, "-LA")) listCommands(c.out, true);
  else c.out.line("Usage: LS [-L|-A|-AL|-LA|-V]");
}
inline void cmdHelp(CmdContext& c) {
  if (c.argc == 0) { listCommands(c.out, false); return; }
  char name[LINE_CAP + 1];
  canonical(c.args, name, sizeof name);
  const CommandSpec* s = rt().registry->find(name);
  if (!s) { c.out.line("ERR UNKNOWN OR UNAVAILABLE COMMAND"); return; }
  c.out.printf("%s [%s]%s\n", s->name, s->module, s->usage ? "" : "");
  if (s->usage) c.out.printf("Usage: %s\n", s->usage);
}
inline void cmdReadme(CmdContext& c) { c.out.line("CENTINEL V8 / NEXUS-aware engineering candidate with restored WEXP diagnostics. No LoRa hardware on C5."); }
inline void cmdEthics(CmdContext& c) { c.out.line("Authorized equipment only; read-only diagnostics; no remote shell or capture."); }
inline void cmdAliases(CmdContext& c) { c.out.line("LS=COMMANDS; WIFI SCAN 24=WIFI SCAN24; WIFI SCAN 5=WIFI SCAN5; WIFI DNS <host>=DNS <host>; WIFI INFO=NETINFO; WIFI CHANNEL=CHANNEL"); }
inline void cmdNotImpl(CmdContext& c) { c.out.line("ERR NOT IMPLEMENTED IN V8 CANDIDATE"); }
inline void cmdExit(CmdContext& c) { c.out.line("Goodbye"); c.closeSession = true; }

// ---- wexp ----
inline void cmdWifiHelp(CmdContext& c) {
  c.out.line("WIFI HELP");
  c.out.line("WIFI INFO        station network information (NETINFO)");
  c.out.line("WIFI CHANNEL     current channel and band");
  c.out.line("WIFI SCAN24      list 2.4 GHz access points (async, bounded)");
  c.out.line("WIFI SCAN5       list 5 GHz access points (async, bounded)");
  c.out.line("WIFI DNS <host>  resolve a hostname (async, bounded)");
  c.out.line("Station credentials are set in LocalConfig.h at build time; no remote Wi-Fi configuration.");
}
constexpr uint32_t SCAN_CACHE_TTL_MS = 15000;
inline void startScan(CmdContext& c, bool five) {
  Runtime& r = rt();
  if (!r.radio->scanAllowed()) { c.out.line("ERR UNSUPPORTED: Wi-Fi scanning disabled by radio profile"); return; }
  if (WiFi.status() != WL_CONNECTED) { c.out.line("ERR WIFI NOT CONNECTED"); return; }
  if (r.wifi->cacheFresh(five, millis(), SCAN_CACHE_TTL_MS)) { r.wifi->formatCache(five, millis(), c.out); return; }
  if (!r.radio->acquire(RadioOwner::WifiScan, millis(), r.cfg->radio.scanTimeoutMs + 1000)) {
    if (r.wifi->cacheValid(five)) { r.wifi->formatCache(five, millis(), c.out); return; }
    c.out.line("ERR BUSY: radio job in progress");
    return;
  }
  if (!r.wifi->startScan(five, millis())) { r.radio->release(RadioOwner::WifiScan); c.out.line("ERR WIFI SCAN START FAILED"); return; }
  c.defer(five ? Job::WifiScan5 : Job::WifiScan24);
}
inline void cmdScan24(CmdContext& c) { startScan(c, false); }
inline void cmdScan5(CmdContext& c) { startScan(c, true); }
// "WIFI SCAN 24" / "WIFI SCAN 5" / "WIFI SCAN24" / "WIFI SCAN5"
inline void cmdWifiScan(CmdContext& c) {
  char a[8], t[LINE_CAP + 1];
  canonical(trimArgs(c.args, t, sizeof t), a, sizeof a);
  if (!strcmp(a, "24")) startScan(c, false);
  else if (!strcmp(a, "5")) startScan(c, true);
  else c.out.line("Usage: WIFI SCAN <24|5>");
}
inline void startDns(CmdContext& c) {
  Runtime& r = rt();
  char host[96];
  trimArgs(c.args, host, sizeof host);
  if (!validHostname(host)) { c.out.line("ERR INVALID HOSTNAME"); return; }
  if (WiFi.status() != WL_CONNECTED) { c.out.line("ERR WIFI NOT CONNECTED"); return; }
  if (!r.radio->acquire(RadioOwner::Dns, millis(), r.cfg->radio.dnsTimeoutMs + 1000)) { c.out.line("ERR BUSY: radio job in progress"); return; }
  if (!r.wifi->startDns(host, millis())) { r.radio->release(RadioOwner::Dns); c.out.line("ERR DNS START FAILED"); return; }
  c.defer(Job::Dns, host);
}
inline void cmdDns(CmdContext& c) { startDns(c); }
inline void cmdLookup(CmdContext& c) {
  char kind[8] = {0};
  const char* p = c.args;
  size_t k = 0;
  while (*p && *p != ' ' && k < sizeof kind - 1) kind[k++] = *p++;
  while (*p == ' ') ++p;
  canonical(kind, kind, sizeof kind);
  if (!strcmp(kind, "IP")) {
    char tb[LINE_CAP + 1];
    p = trimArgs(p, tb, sizeof tb);
    uint8_t b[4];
    if (!parseIpv4(p, b)) { c.out.line("ERR INVALID IPV4"); return; }
    c.out.printf("LOOKUP IP %s: %s (local classification)\n", p, classifyIpv4(b));
  } else if (!strcmp(kind, "MAC")) {
    char tm[LINE_CAP + 1];
    p = trimArgs(p, tm, sizeof tm);
    uint8_t m[6];
    if (!parseMac(p, m)) { c.out.line("ERR INVALID MAC"); return; }
    bool multi = m[0] & 1, local = m[0] & 2;
    c.out.printf("LOOKUP MAC %s: %s, %s (local classification)\n", p, multi ? "MULTICAST" : "UNICAST", local ? "LOCALLY ADMINISTERED" : "UNIVERSAL");
  } else c.out.line("Usage: LOOKUP <IP a.b.c.d|MAC aa:bb:cc:dd:ee:ff>");
}
inline void cmdSelftest(CmdContext& c) {
  Runtime& r = rt();
  unsigned pass = 0, total = 0;
  auto check = [&](const char* name, bool ok) { ++total; if (ok) ++pass; c.out.printf("%s %s\n", ok ? "PASS" : "FAIL", name); };
  check("registry sealed", r.registry->sealed());
  check("registry populated", r.registry->size() >= 20);
  check("heap > 32 KiB", ESP.getFreeHeap() > 32768);
  check("wifi configured", r.wifiConfigured);
  check("wifi connected", WiFi.status() == WL_CONNECTED);
  check("tcp listener policy consistent", !r.tcpListening || r.cfg->tcp.listenerAllowed());
  check("tcp token well formed", r.cfg->tcp.tokenValid());
  check("radio idle or owned", r.radio->idle() || r.wifi->busy());
  check("radio job state matches", r.wifi->busy() != r.radio->idle());
  check("nexus key valid or unset", !r.cfg->nexus.key[0] || r.cfg->nexus.valid());
  check("psram or internal heap", ESP.getFreeHeap() > 0);
  c.out.printf("SELFTEST %u/%u %s\n", pass, total, pass == total ? "PASS" : "FAIL");
}
// WIFI SCAN CACHE [24|5]: cached results only, never touches the radio.
inline void cmdScanCache(CmdContext& c) {
  Runtime& r = rt();
  if (c.argc == 0) {
    r.wifi->formatCache(false, millis(), c.out);
    r.wifi->formatCache(true, millis(), c.out);
    return;
  }
  char a[8], t[LINE_CAP + 1];
  canonical(trimArgs(c.args, t, sizeof t), a, sizeof a);
  if (!strcmp(a, "24")) r.wifi->formatCache(false, millis(), c.out);
  else if (!strcmp(a, "5")) r.wifi->formatCache(true, millis(), c.out);
  else c.out.line("Usage: WIFI SCAN CACHE [24|5]");
}
inline void cmdWifiStatus(CmdContext& c) { c.out.printf("WIFI JOB: %s\nRADIO OWNER: %s\n", rt().wifi->stateName(), radioOwnerName(rt().radio->owner())); }

// ---- nexus / ble / bridge / config ----
inline void cmdNexusStatus(CmdContext& c) {
  c.out.printf("NEXUS: %s\nHost: %s\nTelemetry: HMAC-SHA256 UDP/5515\n", rt().nexus->state(millis()), rt().nexusIp->toString().c_str());
}
inline void cmdBleStatus(CmdContext& c) { ReplyPrint adapter(c.out); rt().ble->status(adapter); }
inline void cmdBridgeStatus(CmdContext& c) {
  c.out.printf("Bridge: READ_ONLY\nConnections: %lu\nRejected peers: %lu\nAuth failures: %lu\nNEXUS: %s\n", (unsigned long)rt().tcpServed,
               (unsigned long)rt().tcpRejected, (unsigned long)rt().tcpAuthFailures, rt().nexus->state(millis()));
}
inline void cmdConfigStatus(CmdContext& c) {
  const Config& g = *rt().cfg;
  c.out.printf("WIFI: %s\n", g.wifi.valid() ? "CONFIGURED" : "NOT CONFIGURED");
  c.out.printf("TCP: %s port %u, approved clients %u (NEXUS/ADV/P4), auth %s\n", g.tcp.enable ? "ENABLED" : "DISABLED", unsigned(g.tcp.port), g.tcp.allowCount(),
               g.tcp.tokenRequired() ? (g.tcp.tokenValid() ? "TOKEN" : "TOKEN INVALID") : (g.tcp.wexpCompat ? "ALLOWLIST (WEXP COMPAT)" : "NONE - LISTENER BLOCKED"));
  c.out.printf("TCP POLICY: %s\n", g.tcp.listenerAllowed() ? "LISTENER PERMITTED" : "LISTENER OFF");
  c.out.printf("NEXUS: %s\n", g.nexus.valid() ? "CONFIGURED" : "NOT CONFIGURED");
  c.out.printf("BLE: %s\n", g.ble.enable ? "ENABLED" : "DISABLED");
  c.out.printf("RADIO PROFILE: %s, scan %s\n", g.radio.profile, g.radio.scanEnable ? "ENABLED" : "DISABLED");
}

inline bool registerBuiltinCommands(CommandRegistry& reg) {
  const CommandSpec specs[] = {
    {"PING", "core", nullptr, cmdPing, CMD_NONE, 0, 0},
    {"VERSION", "core", nullptr, cmdVersion, CMD_NONE, 0, 0},
    {"INFO", "core", nullptr, cmdInfo, CMD_NONE, 0, 0},
    {"STATUS", "core", nullptr, cmdStatus, CMD_NONE, 0, 0},
    {"SYSTEM", "core", nullptr, cmdSystem, CMD_NONE, 0, 0},
    {"UPTIME", "core", nullptr, cmdUptime, CMD_NONE, 0, 0},
    {"MEMORY", "core", nullptr, cmdMemory, CMD_NONE, 0, 0},
    {"CHANNEL", "core", nullptr, cmdChannel, CMD_NONE, 0, 0},
    {"WIFI CHANNEL", "wexp", nullptr, cmdChannel, CMD_NONE, 0, 0},
    {"NETINFO", "core", nullptr, cmdNetinfo, CMD_NONE, 0, 0},
    {"WIFI INFO", "wexp", nullptr, cmdNetinfo, CMD_NONE, 0, 0},
    {"MYAP", "core", nullptr, cmdMyap, CMD_NONE, 0, 0},
    {"TIME", "core", nullptr, cmdTime, CMD_NONE, 0, 0},
    {"CAPS", "core", nullptr, cmdCaps, CMD_NONE, 0, 0},
    {"COMMANDS", "wexp", nullptr, cmdCommands, CMD_NONE, 0, 0},
    {"LS", "wexp", "LS [-L|-A|-AL|-LA|-V]", cmdLs, CMD_NONE, 0, 1},
    {"HELP", "core", "HELP [command]", cmdHelp, CMD_NONE, 0, 3},
    {"HELP ALL", "core", nullptr, cmdCommands, CMD_NONE, 0, 0},
    {"MENU", "core", nullptr, cmdCommands, CMD_NONE, 0, 0},
    {"DICT", "core", nullptr, cmdCommands, CMD_NONE, 0, 0},
    {"README", "core", nullptr, cmdReadme, CMD_NONE, 0, 0},
    {"ABOUT", "core", nullptr, cmdReadme, CMD_NONE, 0, 0},
    {"ETHICS", "core", nullptr, cmdEthics, CMD_NONE, 0, 0},
    {"ALIASES", "core", nullptr, cmdAliases, CMD_NONE, 0, 0},
    {"BASELINE STATUS", "core", nullptr, cmdNotImpl, CMD_NONE, 0, 0},
    {"ENOW STATUS", "core", nullptr, cmdNotImpl, CMD_NONE, 0, 0},
    {"TARGET SHOW", "core", nullptr, cmdNotImpl, CMD_NONE, 0, 0},
    {"EXIT", "core", nullptr, cmdExit, CMD_NONE, 0, 0},
    {"QUIT", "core", nullptr, cmdExit, CMD_NONE, 0, 0},
    {"WIFI HELP", "wexp", nullptr, cmdWifiHelp, CMD_NONE, 0, 0},
    {"WIFI SCAN24", "wexp", nullptr, cmdScan24, CMD_ASYNC | CMD_MUTATING, 0, 0},
    {"WIFI SCAN5", "wexp", nullptr, cmdScan5, CMD_ASYNC | CMD_MUTATING, 0, 0},
    {"WIFI SCAN", "wexp", "WIFI SCAN <24|5>", cmdWifiScan, CMD_ASYNC | CMD_MUTATING, 1, 1},
    {"WIFI SCAN CACHE", "wexp", "WIFI SCAN CACHE [24|5]", cmdScanCache, CMD_NONE, 0, 1},
    {"DNS", "wexp", "DNS <hostname>", cmdDns, CMD_ASYNC | CMD_MUTATING, 1, 1},
    {"WIFI DNS", "wexp", "WIFI DNS <hostname>", cmdDns, CMD_ASYNC | CMD_MUTATING, 1, 1},
    {"LOOKUP", "wexp", "LOOKUP <IP a.b.c.d|MAC aa:bb:cc:dd:ee:ff>", cmdLookup, CMD_NONE, 2, 2},
    {"SELFTEST", "wexp", nullptr, cmdSelftest, CMD_NONE, 0, 0},
    {"WIFI STATUS", "wexp", nullptr, cmdWifiStatus, CMD_NONE, 0, 0},
    {"NEXUS STATUS", "nexus", nullptr, cmdNexusStatus, CMD_NONE, 0, 0},
    {"BLE STATUS", "ble", nullptr, cmdBleStatus, CMD_NONE, 0, 0},
    {"BRIDGE STATUS", "bridge", nullptr, cmdBridgeStatus, CMD_NONE, 0, 0},
    {"CONFIG STATUS", "config", nullptr, cmdConfigStatus, CMD_NONE, 0, 0},
  };
  bool ok = true;
  for (const auto& s : specs) ok = reg.add(s) && ok;
  return ok;
}

// Extension hook for other work packages. Define this function (non-weak) in
// any translation unit compiled into the sketch to register commands and CAPS
// providers, e.g. WP-08 MERCURY:
//
//   namespace nh { void registerExternalCommands(CommandRegistry& reg) {
//     reg.add({"MSG CAPS", "mercury", nullptr, cmdMsgCaps, CMD_NONE, 0, 0});
//     reg.add({"MSG SEND", "mercury", "MSG SEND <text>", cmdMsgSend, CMD_MUTATING, 1, 8});
//     reg.addCapsProvider("MERCURY", mercuryCapState);
//   } }
//
// It is called once from setup(), before the registry is sealed. Names are
// canonical UPPERCASE; the input line limit is nh::LINE_CAP (127).
__attribute__((weak)) void registerExternalCommands(CommandRegistry&) {}

}  // namespace nh
