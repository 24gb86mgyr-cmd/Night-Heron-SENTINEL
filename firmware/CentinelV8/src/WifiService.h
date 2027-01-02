#pragma once
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "CommandRegistry.h"
#include "ConfigManager.h"

// R09 WP-01 Wi-Fi diagnostics service: bounded, non-blocking scans and DNS.
//
// Scans use the asynchronous WiFi.scanNetworks(true) API and are polled from
// loop(); DNS uses lwIP dns_gethostbyname() with a completion callback. Neither
// blocks the dispatcher task. Both have deadlines and output caps.
//
// Legacy WEXP band semantics: WIFI SCAN24 lists 2.4 GHz results (channels
// 1-14), WIFI SCAN5 lists 5 GHz results (channels > 14). The scan itself is
// the driver's normal scan; results are filtered by channel afterwards.

namespace nh {

inline const char* bandOf(int channel) { return channel >= 1 && channel <= 14 ? "2.4 GHz" : channel > 14 ? "5 GHz" : "UNKNOWN"; }
inline bool bandMatches(int channel, bool fiveGhz) { return fiveGhz ? channel > 14 : (channel >= 1 && channel <= 14); }

// Local classification only (legacy "lookup ip" / "lookup mac"): no vendor or
// geolocation service is contacted.
inline const char* classifyIpv4(const uint8_t b[4]) {
  if (b[0] == 10 || (b[0] == 172 && b[1] >= 16 && b[1] <= 31) || (b[0] == 192 && b[1] == 168)) return "PRIVATE (RFC1918)";
  if (b[0] == 127) return "LOOPBACK";
  if (b[0] == 169 && b[1] == 254) return "LINK-LOCAL";
  if (b[0] == 100 && b[1] >= 64 && b[1] <= 127) return "SHARED (CGNAT RFC6598)";
  if (b[0] == 0) return "UNSPECIFIED";
  if (b[0] >= 224 && b[0] <= 239) return "MULTICAST";
  if (b[0] >= 240) return "RESERVED";
  if (b[0] == 192 && b[1] == 0 && b[2] == 2) return "DOCUMENTATION";
  if (b[0] == 198 && b[1] == 51 && b[2] == 100) return "DOCUMENTATION";
  if (b[0] == 203 && b[1] == 0 && b[2] == 113) return "DOCUMENTATION";
  return "PUBLIC";
}

inline bool parseMac(const char* s, uint8_t out[6]) {
  if (!s || strlen(s) != 17) return false;
  for (int i = 0; i < 6; ++i) {
    uint8_t v = 0;
    for (int k = 0; k < 2; ++k) {
      char c = s[i * 3 + k];
      v = uint8_t(v << 4);
      if (c >= '0' && c <= '9') v |= uint8_t(c - '0');
      else if (c >= 'a' && c <= 'f') v |= uint8_t(c - 'a' + 10);
      else if (c >= 'A' && c <= 'F') v |= uint8_t(c - 'A' + 10);
      else return false;
    }
    out[i] = v;
    if (i < 5 && s[i * 3 + 2] != ':' && s[i * 3 + 2] != '-') return false;
  }
  return true;
}

inline bool validHostname(const char* s) {
  size_t n = s ? strlen(s) : 0;
  if (!n || n > 253) return false;
  if (s[0] == '.' || s[0] == '-' || s[n - 1] == '.') return false;
  for (size_t i = 0; i < n; ++i) {
    char c = s[i];
    if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '.')) return false;
  }
  return true;
}

}  // namespace nh

#if defined(ARDUINO)
#include <Arduino.h>
#include <WiFi.h>
#include <esp_wifi.h>
#include <lwip/dns.h>
#include <lwip/tcpip.h>

namespace nh {

struct ScanRow { char ssid[33]; uint8_t bssid[6]; int8_t rssi; uint8_t channel; uint8_t auth; };

class WifiService {
 public:
  enum class State : uint8_t { Idle, Scanning, ScanDone, Resolving, DnsDone };

  void begin(const RadioConfig& r) { radio_ = &r; }

  bool busy() const { return state_ == State::Scanning || state_ == State::Resolving; }

  // Starts an async scan. Returns false if busy, disabled or not associated.
  bool startScan(bool fiveGhz, uint32_t now) {
    if (busy() || !radio_ || !radio_->scanEnable || WiFi.status() != WL_CONNECTED) return false;
    WiFi.scanDelete();
    int16_t rc = WiFi.scanNetworks(true, true);
    if (rc == WIFI_SCAN_FAILED) return false;
    five_ = fiveGhz;
    started_ = now;
    state_ = State::Scanning;
    return true;
  }

  bool startDns(const char* host, uint32_t now) {
    if (busy() || !radio_ || WiFi.status() != WL_CONNECTED || !validHostname(host)) return false;
    snprintf(host_, sizeof host_, "%s", host);
    dnsDone_ = false;
    dnsOk_ = false;
    state_ = State::Resolving;
    started_ = now;
    ip_addr_t addr;
    LOCK_TCPIP_CORE();
    err_t e = dns_gethostbyname(host_, &addr, &WifiService::dnsFound, this);
    UNLOCK_TCPIP_CORE();
    if (e == ERR_OK) { dnsFound(nullptr, &addr, this); }
    else if (e != ERR_INPROGRESS) { dnsDone_ = true; dnsOk_ = false; }
    return true;
  }

  // Poll from loop(). Returns true when a job finished (result ready).
  bool poll(uint32_t now) {
    if (state_ == State::Scanning) {
      int16_t n = WiFi.scanComplete();
      if (n >= 0) { collect(n); state_ = State::ScanDone; return true; }
      if (n == WIFI_SCAN_FAILED || elapsed(now, started_, radio_->scanTimeoutMs)) {
        WiFi.scanDelete();
        failed_ = true;
        rows_ = 0;
        state_ = State::ScanDone;
        return true;
      }
    } else if (state_ == State::Resolving) {
      if (dnsDone_) { state_ = State::DnsDone; return true; }
      if (elapsed(now, started_, radio_->dnsTimeoutMs)) { dnsOk_ = false; timedOut_ = true; state_ = State::DnsDone; return true; }
    }
    return false;
  }

  bool resultReady() const { return state_ == State::ScanDone || state_ == State::DnsDone; }

  void format(Reply& out) {
    if (state_ == State::ScanDone) {
      if (failed_) out.line("ERR WIFI SCAN FAILED OR TIMED OUT");
      else {
        out.printf("WIFI SCAN %s: %u found%s\n", five_ ? "5" : "24", unsigned(matched_), matched_ > rows_ ? " (output capped)" : "");
        for (uint8_t i = 0; i < rows_; ++i) printRow(out, rowsBuf_[i], i);
      }
    } else if (state_ == State::DnsDone) {
      if (dnsOk_) out.printf("DNS %s -> %u.%u.%u.%u\n", host_, dnsIp_[0], dnsIp_[1], dnsIp_[2], dnsIp_[3]);
      else out.printf("ERR DNS %s: %s\n", host_, timedOut_ ? "TIMEOUT" : "NOT RESOLVED");
    }
    release();
  }

  // Cached, capped copy of the last successful scan per band.
  bool cacheFresh(bool five, uint32_t now, uint32_t maxAgeMs) const {
    const ScanCache& c = cache_[five ? 1 : 0];
    return c.valid && elapsed(now, c.at, maxAgeMs) == false;
  }
  bool cacheValid(bool five) const { return cache_[five ? 1 : 0].valid; }
  uint32_t cacheAgeMs(bool five, uint32_t now) const { return now - cache_[five ? 1 : 0].at; }
  void formatCache(bool five, uint32_t now, Reply& out) const {
    const ScanCache& c = cache_[five ? 1 : 0];
    if (!c.valid) { out.printf("ERR NO CACHED WIFI SCAN %s\n", five ? "5" : "24"); return; }
    out.printf("WIFI SCAN %s CACHE: %u found%s age %lu s\n", five ? "5" : "24", unsigned(c.matched), c.matched > c.rows ? " (output capped)" : "",
               (unsigned long)((now - c.at) / 1000));
    for (uint8_t i = 0; i < c.rows; ++i) printRow(out, c.buf[i], i);
  }

  void release() {
    if (state_ == State::ScanDone) WiFi.scanDelete();
    state_ = State::Idle;
    failed_ = timedOut_ = false;
  }

  const char* stateName() const {
    switch (state_) {
      case State::Idle: return "IDLE";
      case State::Scanning: return "SCANNING";
      case State::Resolving: return "RESOLVING";
      default: return "RESULT";
    }
  }

 private:
  static void printRow(Reply& out, const ScanRow& r, uint8_t i) {
    out.printf("%2u %-32s %02X:%02X:%02X:%02X:%02X:%02X ch %3u %4d dBm %s\n", unsigned(i + 1), r.ssid[0] ? r.ssid : "<hidden>",
               r.bssid[0], r.bssid[1], r.bssid[2], r.bssid[3], r.bssid[4], r.bssid[5], unsigned(r.channel), int(r.rssi), authName(r.auth));
  }
  static const char* authName(uint8_t a) {
    switch (a) {
      case WIFI_AUTH_OPEN: return "OPEN";
      case WIFI_AUTH_WEP: return "WEP";
      case WIFI_AUTH_WPA_PSK: return "WPA";
      case WIFI_AUTH_WPA2_PSK: return "WPA2";
      case WIFI_AUTH_WPA_WPA2_PSK: return "WPA/WPA2";
      case WIFI_AUTH_WPA3_PSK: return "WPA3";
      case WIFI_AUTH_WPA2_WPA3_PSK: return "WPA2/WPA3";
      default: return "OTHER";
    }
  }
  void collect(int16_t n) {
    rows_ = 0;
    matched_ = 0;
    uint8_t cap = radio_->scanMaxRows < MAX_ROWS ? radio_->scanMaxRows : MAX_ROWS;
    for (int16_t i = 0; i < n; ++i) {
      int ch = WiFi.channel(i);
      if (!bandMatches(ch, five_)) continue;
      ++matched_;
      if (rows_ >= cap) continue;
      ScanRow& r = rowsBuf_[rows_++];
      snprintf(r.ssid, sizeof r.ssid, "%s", WiFi.SSID(i).c_str());
      const uint8_t* b = WiFi.BSSID(i);
      if (b) memcpy(r.bssid, b, 6); else memset(r.bssid, 0, 6);
      r.rssi = int8_t(WiFi.RSSI(i));
      r.channel = uint8_t(ch);
      r.auth = uint8_t(WiFi.encryptionType(i));
    }
    ScanCache& c = cache_[five_ ? 1 : 0];
    memcpy(c.buf, rowsBuf_, sizeof rowsBuf_);
    c.rows = rows_;
    c.matched = matched_;
    c.at = millis();
    c.valid = true;
  }
  static void dnsFound(const char*, const ip_addr_t* addr, void* arg) {
    auto* self = static_cast<WifiService*>(arg);
    if (addr && IP_IS_V4(addr)) {
      const uint8_t* p = reinterpret_cast<const uint8_t*>(&addr->u_addr.ip4.addr);
      memcpy(self->dnsIp_, p, 4);
      self->dnsOk_ = true;
    } else self->dnsOk_ = false;
    self->dnsDone_ = true;
  }

  static constexpr uint8_t MAX_ROWS = 40;
  const RadioConfig* radio_ = nullptr;
  State state_ = State::Idle;
  bool five_ = false, failed_ = false, timedOut_ = false;
  uint32_t started_ = 0;
  ScanRow rowsBuf_[MAX_ROWS]{};
  uint8_t rows_ = 0;
  unsigned matched_ = 0;
  char host_[254]{};
  volatile bool dnsDone_ = false, dnsOk_ = false;
  uint8_t dnsIp_[4]{};
  struct ScanCache { ScanRow buf[MAX_ROWS]{}; uint8_t rows = 0; unsigned matched = 0; uint32_t at = 0; bool valid = false; };
  ScanCache cache_[2];
};

}  // namespace nh
#endif
