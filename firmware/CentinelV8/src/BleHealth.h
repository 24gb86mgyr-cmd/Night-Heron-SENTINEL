#pragma once
#include <stddef.h>
#include <stdint.h>
#include "BleRecovery.h"
// SENTINEL BLE health beacon for CENTINEL v8.
//
// Non-connectable legacy service-data advertisement carrying an 8-byte,
// little-endian health record under a fixed 128-bit UUID. Continuity with the
// v7.1.1-ble-health-core4 beacon so existing CoreBluetooth/Bleak decoders match:
//   byte[0]   schema
//   byte[1]   flags
//   byte[2:4] sequence   (u16 LE)
//   byte[4:8] uptime sec (u32 LE)
// Observed v7.1.1 record "010505007d000000" = schema 1, flags 0x05, seq 5, 125 s.
//
// Unlike v7.1.1 the beacon is NOT interlocked with the TCP session: it is
// started once Wi-Fi is up and refreshed on a fixed timer in loop(), so a
// sustained TCP session can no longer defer fresh payloads.
namespace nh {

constexpr char     BLE_HEALTH_UUID[]  = "5c4e2101-7ac0-4b9a-8a13-d652731c9001";
constexpr uint8_t  BLE_HEALTH_SCHEMA  = 1;
constexpr uint32_t BLE_REFRESH_MS     = 30000; // payload refresh cadence
constexpr uint8_t  HF_WIFI            = 0x01;   // Wi-Fi associated
constexpr uint8_t  HF_PSRAM           = 0x02;   // PSRAM allocator-visible
constexpr uint8_t  HF_HEAPLOW         = 0x04;   // free heap below threshold
constexpr uint32_t HF_HEAPLOW_BYTES   = 65536;

// Pure, host-testable payload packer (little-endian, 8 bytes).
inline void packHealth(uint8_t schema, uint8_t flags, uint16_t seq, uint32_t uptimeSec, uint8_t out[8]){
 out[0]=schema; out[1]=flags;
 out[2]=uint8_t(seq); out[3]=uint8_t(seq>>8);
 out[4]=uint8_t(uptimeSec); out[5]=uint8_t(uptimeSec>>8);
 out[6]=uint8_t(uptimeSec>>16); out[7]=uint8_t(uptimeSec>>24);
}
inline uint8_t healthFlags(bool wifi, bool psram, uint32_t freeHeap){
 uint8_t f=0; if(wifi)f|=HF_WIFI; if(psram)f|=HF_PSRAM; if(freeHeap<HF_HEAPLOW_BYTES)f|=HF_HEAPLOW; return f;
}
inline void hexlify(const uint8_t* b, size_t n, char* out){
 const char* h="0123456789abcdef";
 for(size_t i=0;i<n;i++){out[i*2]=h[b[i]>>4];out[i*2+1]=h[b[i]&15];}
 out[n*2]=0;
}

} // namespace nh

#if defined(ARDUINO)
#include <Arduino.h>
#include <BLE.h>       // Arduino-ESP32 4.0.0 BLE (NimBLE-backed): BLEClass BLE, BTStatus, BLEAdvType
#include "Protocol.h"  // nh::elapsed
namespace nh {
// Radio calls implemented against the Arduino-ESP32 4.0.0 BLE API, verified
// against the 4.0.0 library source (libraries/BLE/src). Coexistence with
// Wi-Fi/TCP and PSRAM enumeration remain to be confirmed on hardware.
class BleHealth {
 // Adapter exposing the raw BLE driver to the host-testable BleRecovery policy.
 struct BleDriver {
  BleHealth* h;
  void begin(bool wifi, uint32_t now){ h->rawBegin(wifi, now); }
  void tick(bool wifi, uint32_t now){ h->rawTick(wifi, now); }
  bool up() const { return h->started_&&h->radio_; }
  bool running() const { return h->started_&&h->radio_&&h->lastRefreshOk_; }
 };
 bool started_=false, radio_=false, lastRefreshOk_=false, stackReady_=false;
 uint16_t seq_=0, refreshFails_=0;
 uint32_t lastRefresh_=0; uint8_t flags_=0; uint8_t payload_[8]{};
 BleDriver driver_{this};
 BleRecovery<BleDriver> recovery_{driver_};
 void build(bool wifi, uint32_t now){
  flags_=healthFlags(wifi, ESP.getPsramSize()>0, ESP.getFreeHeap());
  packHealth(BLE_HEALTH_SCHEMA, flags_, seq_, now/1000, payload_);
 }
 // 29-byte legacy structure: flags AD (3) + 128-bit service-data AD (26). A
 // local-name field would push past the 31-byte legacy limit, so none is added.
 BLEAdvertisementData advData(const uint8_t* payload, size_t n) const {
  BLEAdvertisementData d;
  d.setFlags(BLEAdvFlag::BrEdrNotSupported); // LE-only beacon
  d.setServiceData(BLEUUID(BLE_HEALTH_UUID), payload, n);
  return d;
 }
 bool advStart(const uint8_t* payload, size_t n){
  // Never re-initialize a BLE stack that is already active (R09.3 01.18).
  if(!stackReady_){ if(BLE.begin("centinel")!=BTStatus::OK) return false; stackReady_=true; }
  BLEAdvertising adv=BLE.getAdvertising();
  adv.setType(BLEAdvType::NonConnectable);
  adv.setScanResponse(false);
  adv.setInterval(1000,1200); // ms
  adv.setAdvertisementData(advData(payload,n));
  return adv.start()==BTStatus::OK;
 }
 // start() internally stops-and-re-arms if already advertising (verified in the
 // 4.0.0 NimBLE backend), so refreshing the payload needs no explicit stop().
 bool advRefresh(const uint8_t* payload, size_t n){
  BLEAdvertising adv=BLE.getAdvertising();
  adv.setAdvertisementData(advData(payload,n));
  return adv.start()==BTStatus::OK;
 }
 public:
 // Raw driver entry points used by BleRecovery (R09.2). begin() itself only
 // starts the bounded recovery supervisor; the supervisor calls rawBegin().
 void rawBegin(bool wifi, uint32_t now){ build(wifi, now); radio_=advStart(payload_, sizeof payload_); lastRefreshOk_=radio_; started_=true; lastRefresh_=now; }
 void rawTick(bool wifi, uint32_t now){
  if(!started_||!radio_||!elapsed(now,lastRefresh_,BLE_REFRESH_MS)) return;
  lastRefresh_=now; ++seq_; build(wifi, now);
  lastRefreshOk_=advRefresh(payload_, sizeof payload_);
  if(lastRefreshOk_) refreshFails_=0; else ++refreshFails_;
 }
 void begin(bool wifi, uint32_t now){ recovery_.start(wifi, now); }
 void tick(bool wifi, uint32_t now){ recovery_.tick(wifi, now); }
 // Refresh on a fixed cadence, independent of TCP session state. A failed refresh
 // does not tear the controller down: the next attempt comes one interval later
 // (bounded-rate recovery, non-blocking), and the failure count stays visible.
 bool up() const { return recovery_.up(); }              // recovery reports UP and driver armed           // controller initialized + advertising armed
 bool running() const { return recovery_.up()&&lastRefreshOk_; }
 BleRecState recoveryState() const { return recovery_.state(); }
 const char* recoveryName() const { return bleRecStateName(recovery_.state()); }
 void status(Print& out) const {
  char hex[17]; hexlify(payload_, 8, hex);
  const char* st = !started_?"STOPPED":!radio_?"INIT FAILED":lastRefreshOk_?"ADVERTISING":"REFRESH FAILING";
  out.printf("BLE: %s\nMode: NON-CONNECTABLE health adv\nUUID: %s\nAD bytes: 29 (flags + 128-bit service data)\nInterval: ~1000-1200 ms\nRefresh: %lu s (consecutive fails: %u)\nSeq: %u\nFlags: 0x%02x (wifi=%d psram=%d heaplow=%d)\nPayload: %s\n",
   st,BLE_HEALTH_UUID,(unsigned long)(BLE_REFRESH_MS/1000),unsigned(refreshFails_),unsigned(seq_),unsigned(flags_),
   (flags_&HF_WIFI)?1:0,(flags_&HF_PSRAM)?1:0,(flags_&HF_HEAPLOW)?1:0,hex);
 }
};
} // namespace nh
#endif
