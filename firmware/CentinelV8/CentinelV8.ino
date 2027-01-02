#include <Arduino.h>
#include <WiFi.h>
#include <time.h>
#include <esp_system.h>
#include <esp_wifi.h>
#if __has_include("LocalConfig.h")
#include "LocalConfig.h"
#else
#include "Config.example.h"
#endif
#include "src/Protocol.h"
#include "src/NexusLink.h"
#include "src/BleHealth.h"
#include "src/TxGuard.h"
#include "src/ConfigManager.h"
#include "src/CommandRegistry.h"
#include "src/RadioManager.h"
#include "src/WifiService.h"
#include "src/Commands.h"

// R09 WP-01: transport glue only. All command parsing and dispatch lives in
// CommandRegistry/Dispatcher (src/CommandRegistry.h); commands are registered
// by module in src/Commands.h.

static constexpr char VERSION[] = "v8.1.0-r09-wp01-candidate";
static nh::Config cfg;
static nh::NexusLink nexus;
static nh::BleHealth ble;
static nh::WifiService wifiSvc;
static nh::RadioManager radio;
static nh::CommandRegistry registry;
static nh::Dispatcher dispatcher(registry);
static WiFiServer* server = nullptr;
static WiFiClient peer;
static nh::Line tcpLine, usbLine;
static IPAddress nexusIP;
static bool listening = false, wifiConfigured = false, nexusConfigured = false, bleStarted = false;
static uint32_t lastPeer = 0, acceptedAt = 0, lastReconnect = 0;
static bool peerAuthed = false;
static nh::ClientRole peerRole = nh::ClientRole::None;
static uint8_t authAttempts = 0;

// One deferred (async) response at a time, matching the single radio job.
struct Pending {
  bool active = false;
  nh::Origin origin = nh::Origin::Usb;
  bool framed = false;
  char id[33] = {0};
  uint32_t started = 0;
};
static Pending pending;
static char replyBuf[8193];

// Reply sink that writes to a Print (USB Serial or TxGuard-protected TCP).
class PrintReply : public nh::Reply {
 public:
  explicit PrintReply(Print& p) : p_(p) {}
  size_t write(const char* d, size_t n) override { return p_.write(reinterpret_cast<const uint8_t*>(d), n); }
 private:
  Print& p_;
};

static void emitReply(nh::Origin origin, bool framed, const char* id, const char* body, bool truncated) {
  if (origin == nh::Origin::Usb) {
    if (framed) Serial.printf("@C5 BEGIN %s\n", id);
    Serial.print(body);
    if (truncated) Serial.println("[TRUNCATED]");
    if (framed) Serial.printf("@C5 END %s\n", id);
    return;
  }
  if (!peer.connected()) return;
  nh::TxGuard out(peer);
  if (framed) out.printf("@C5 BEGIN %s\n", id);
  out.print(body);
  if (truncated) out.println("[TRUNCATED]");
  if (framed) out.printf("@C5 END %s\n", id);
}

static void closePeer() { peer.stop(); tcpLine.reset(); peerAuthed = false; authAttempts = 0; if (pending.active && pending.origin == nh::Origin::Tcp) { pending.active = false; wifiSvc.release(); radio.release(radio.owner()); } }

// Returns false when the session should close.
static bool execute(nh::Line& line, nh::Origin origin, bool authed) {
  nh::Request r;
  if (!nh::parse(line.buf, r)) {
    if (origin == nh::Origin::Usb) Serial.println("ERR INVALID REQUEST");
    else { nh::TxGuard out(peer); out.println("ERR INVALID REQUEST"); }
    return true;
  }
  if (pending.active) {
    emitReply(origin, r.framed, r.id, "ERR BUSY: previous request still running\n", false);
    return !r.framed;
  }
  static char body[8193];
  nh::BufferReply buf(body, cfg.radio.outputCap < sizeof body ? cfg.radio.outputCap : sizeof body);
  nh::Job job = nh::Job::None;
  char jobArg[96];
  nh::DispatchResult res = dispatcher.run(r.command, origin, authed, buf, job, jobArg, sizeof jobArg);
  ++nh::rt().commandsRun;
  if (res == nh::DispatchResult::Deferred) {
    pending.active = true;
    pending.origin = origin;
    pending.framed = r.framed;
    snprintf(pending.id, sizeof pending.id, "%s", r.id);
    pending.started = millis();
    return true;
  }
  emitReply(origin, r.framed, r.id, buf.data(), buf.truncated);
  if (res == nh::DispatchResult::Close) return false;
  return !r.framed;
}

static void finishPending() {
  if (!pending.active) return;
  uint32_t now = millis();
  radio.expire(now);
  if (!wifiSvc.poll(now)) return;
  static char body[8193];
  nh::BufferReply buf(body, cfg.radio.outputCap < sizeof body ? cfg.radio.outputCap : sizeof body);
  wifiSvc.format(buf);
  radio.release(radio.owner());
  emitReply(pending.origin, pending.framed, pending.id, buf.data(), buf.truncated);
  bool framed = pending.framed;
  nh::Origin o = pending.origin;
  pending.active = false;
  if (framed && o == nh::Origin::Tcp) closePeer();
}


static bool authLine(const char* line) {
  // "AUTH <token>" ; returns true if accepted.
  if (strncmp(line, "AUTH ", 5)) return false;
  return nh::secretEqual(line + 5, cfg.tcp.token);
}

static void serve(uint32_t now) {
  if (!peer.connected()) {
    closePeer();
    WiFiClient incoming = server->accept();
    if (!incoming) return;
    uint32_t raw = uint32_t(incoming.remoteIP());
    uint8_t ip[4] = {uint8_t(raw & 0xff), uint8_t((raw >> 8) & 0xff), uint8_t((raw >> 16) & 0xff), uint8_t((raw >> 24) & 0xff)};
    nh::ClientRole role = cfg.tcp.roleOf(ip);
    if (role == nh::ClientRole::None) { incoming.stop(); ++nh::rt().tcpRejected; return; }
    peerRole = role;
    peer = incoming;
    peer.setNoDelay(true);
    nh::keepalive(peer);
    lastPeer = acceptedAt = now;
    ++nh::rt().tcpServed;
    peerAuthed = !cfg.tcp.tokenRequired();
    authAttempts = 0;
    nh::TxGuard banner(peer);
    banner.printf("ESP32-C5 READY [%s]\n", VERSION);
    if (cfg.tcp.tokenRequired()) banner.println("AUTH REQUIRED");
    if (banner.dead()) { closePeer(); return; }
  }
  // While an async job (scan/DNS) is owed to this peer, the 5 s idle timeout is
  // suspended; the 30 s session cap and the job deadlines still bound it.
  bool owed = pending.active && pending.origin == nh::Origin::Tcp;
  if ((!owed && nh::elapsed(now, lastPeer, 5000)) || nh::elapsed(now, acceptedAt, 30000)) { closePeer(); return; }
  for (unsigned i = 0; i < 128 && peer.available(); ++i) {
    int ch = peer.read();
    if (ch < 0) break;
    lastPeer = now;
    int result = tcpLine.feed(uint8_t(ch));
    if (!result) continue;
    bool keep = true;
    if (result < 0) {
      nh::TxGuard out(peer);
      out.println("ERR LINE LIMIT");
      keep = false;
    } else if (cfg.tcp.tokenRequired() && !peerAuthed) {
      if (authLine(tcpLine.buf)) { peerAuthed = true; nh::TxGuard out(peer); out.println("AUTH OK"); }
      else {
        ++authAttempts;
        ++nh::rt().tcpAuthFailures;
        nh::TxGuard out(peer);
        out.println("ERR AUTH REQUIRED");
        if (authAttempts >= 3) keep = false;
      }
    } else {
      keep = execute(tcpLine, nh::Origin::Tcp, peerAuthed && cfg.tcp.tokenRequired());
    }
    tcpLine.reset();
    if (!keep) { if (!(pending.active && pending.origin == nh::Origin::Tcp)) closePeer(); break; }
  }
}

void setup() {
  Serial.begin(115200);
  cfg = nh::loadConfig();
  wifiConfigured = cfg.wifi.valid();
  nexusConfigured = cfg.nexus.valid() && nexus.configure(cfg.nexus.ip, cfg.nexus.key);
  nexusIP.fromString(nexusConfigured ? cfg.nexus.ip : "0.0.0.0");
  wifiSvc.begin(cfg.radio);
  radio.begin(cfg.radio);
  nh::Runtime& r = nh::rt();
  r.cfg = &cfg;
  r.nexus = &nexus;
  r.ble = &ble;
  r.wifi = &wifiSvc;
  r.radio = &radio;
  r.registry = &registry;
  r.version = VERSION;
  r.nexusIp = &nexusIP;
  r.wifiConfigured = wifiConfigured;
  r.tcpTokenRequired = cfg.tcp.tokenRequired();
  bool regOk = nh::registerBuiltinCommands(registry);
  regOk = nh::registerBuiltinCaps(registry) && regOk;
  nh::registerExternalCommands(registry);  // weak no-op unless another module defines it
  registry.seal();
  Serial.printf("CENTINEL %s\nWi-Fi config: %s\nNEXUS config: %s\nTCP listener: %s\nCommands: %u%s\n", VERSION,
                wifiConfigured ? "READY" : "LOCAL CONFIG REQUIRED", nexusConfigured ? "READY" : "DISABLED",
                cfg.tcp.listenerAllowed() ? "ENABLED" : "OFF", unsigned(registry.size()), regOk ? "" : " (REGISTRATION ERROR)");
  Serial.printf("Boot free heap: %lu  PSRAM: %lu\n", (unsigned long)ESP.getFreeHeap(), (unsigned long)ESP.getPsramSize());
  if (wifiConfigured) {
    WiFi.mode(WIFI_STA);
    WiFi.persistent(false);
    WiFi.setAutoReconnect(true);
    WiFi.setHostname(cfg.wifi.hostname);
    WiFi.begin(cfg.wifi.ssid, cfg.wifi.password);
    esp_err_t ps = esp_wifi_set_ps(WIFI_PS_NONE);
    Serial.printf("WIFI_PS_NONE: %s\n", ps == ESP_OK ? "OK" : esp_err_to_name(ps));
    lastReconnect = millis();
  }
}

void loop() {
  uint32_t now = millis();
  for (unsigned i = 0; i < 128 && Serial.available(); ++i) {
    int c = Serial.read();
    if (c < 0) break;
    int result = usbLine.feed(uint8_t(c));
    if (result) {
      if (result > 0) execute(usbLine, nh::Origin::Usb, true);
      else Serial.println("ERR LINE LIMIT");
      usbLine.reset();
    }
  }
  bool up = wifiConfigured && WiFi.status() == WL_CONNECTED;
  if (up && !listening && cfg.tcp.listenerAllowed()) {
    static WiFiServer srv(cfg.tcp.port, 1);
    server = &srv;
    server->begin();
    listening = bool(*server);
    if (listening) {
      server->setNoDelay(true);
      configTime(0, 0, "pool.ntp.org");
      Serial.printf("TCP READY %s:%u\n", WiFi.localIP().toString().c_str(), unsigned(cfg.tcp.port));
    }
  }
  if (up && !listening && !cfg.tcp.listenerAllowed()) {
    static bool ntpStarted = false;
    if (!ntpStarted) { configTime(0, 0, "pool.ntp.org"); ntpStarted = true; }
  }
  nh::rt().tcpListening = listening;
  if (!up && listening) { closePeer(); server->end(); listening = false; }
  if (wifiConfigured && !up && nh::elapsed(now, lastReconnect, 30000)) { lastReconnect = now; WiFi.reconnect(); }
  if (up && !bleStarted && cfg.ble.enable) { ble.begin(up, now); bleStarted = true; }
  if (cfg.ble.enable) ble.tick(up, now);
  if (up && listening) serve(now);
  finishPending();
  if (nexusConfigured) nexus.tick(now, up);
  delay(2);
}
