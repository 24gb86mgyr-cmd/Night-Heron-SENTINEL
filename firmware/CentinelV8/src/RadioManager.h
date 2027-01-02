#pragma once
#include <stdint.h>
#include "ConfigManager.h"

// R09 WP-01 radio arbitration. The ESP32-C5 has one RF path shared by 2.4 GHz
// Wi-Fi, 5 GHz Wi-Fi and IEEE 802.15.4 (time-division coexistence); this
// manager makes ownership explicit so diagnostic jobs never overlap.
//
//   Idle  --acquire(owner)-->  Owned(owner)  --release(owner)-->  Idle
//
// A second acquire while owned returns false (BUSY). Ownership carries a
// deadline; expire() releases a stale owner so a lost completion cannot wedge
// the radio. Pure logic, host-tested.

namespace nh {

enum class RadioOwner : uint8_t { None, WifiScan, Dns, Ble, Mesh154 };

inline const char* radioOwnerName(RadioOwner o) {
  switch (o) {
    case RadioOwner::WifiScan: return "WIFI_SCAN";
    case RadioOwner::Dns: return "DNS";
    case RadioOwner::Ble: return "BLE";
    case RadioOwner::Mesh154: return "802.15.4";
    default: return "NONE";
  }
}

class RadioManager {
 public:
  void begin(const RadioConfig& cfg) { cfg_ = &cfg; owner_ = RadioOwner::None; }

  bool acquire(RadioOwner who, uint32_t now, uint32_t budgetMs) {
    if (who == RadioOwner::None) return false;
    expire(now);
    if (owner_ != RadioOwner::None) { ++busy_; return false; }
    owner_ = who;
    since_ = now;
    budget_ = budgetMs;
    return true;
  }
  void release(RadioOwner who) { if (owner_ == who) owner_ = RadioOwner::None; }
  bool expire(uint32_t now) {
    if (owner_ != RadioOwner::None && uint32_t(now - since_) >= budget_) { owner_ = RadioOwner::None; ++expired_; return true; }
    return false;
  }
  RadioOwner owner() const { return owner_; }
  bool idle() const { return owner_ == RadioOwner::None; }
  uint32_t busyCount() const { return busy_; }
  uint32_t expiredCount() const { return expired_; }
  const RadioConfig* config() const { return cfg_; }
  // Profile gate: scans only in the wexp profile and when enabled.
  bool scanAllowed() const { return cfg_ && cfg_->scanEnable && cfg_->wexp(); }

 private:
  const RadioConfig* cfg_ = nullptr;
  RadioOwner owner_ = RadioOwner::None;
  uint32_t since_ = 0, budget_ = 0, busy_ = 0, expired_ = 0;
};

}  // namespace nh
