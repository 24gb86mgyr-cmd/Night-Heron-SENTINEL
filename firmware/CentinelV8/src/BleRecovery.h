#pragma once
#include <stddef.h>
#include <stdint.h>

// R09.2: BLE initialization recovery (host-testable policy, no Arduino deps).
//
// Wraps a BLE beacon driver (BleHealth on target) and supervises it:
//   * detects failed init (driver reports not up after begin)
//   * detects partial init (controller up but advertising never confirmed)
//   * retries with exponential backoff, bounded to MAX_ATTEMPTS total attempts
//   * after the budget is spent, falls back to FALLBACK: BLE stays off, no
//     further radio calls, and the rest of the firmware keeps running
//   * at runtime, consecutive refresh failures trigger a bounded restart
//     through the same retry budget
//   * if the driver later reports healthy again, the attempt budget resets
// tick() never blocks and makes at most one driver call per invocation.
//
// Driver concept:
//   void begin(bool wifi, uint32_t now);
//   void tick(bool wifi, uint32_t now);
//   bool up();       // controller initialized and advertising armed
//   bool running();  // up and last refresh succeeded

namespace nh {

enum class BleRecState : uint8_t { IDLE, UP, RETRY_WAIT, FALLBACK, Disabled };

inline const char* bleRecStateName(BleRecState s) {
  switch (s) {
    case BleRecState::IDLE: return "IDLE";
    case BleRecState::UP: return "UP";
    case BleRecState::RETRY_WAIT: return "RETRY_WAIT";
    case BleRecState::FALLBACK: return "FALLBACK";
    case BleRecState::Disabled: return "DISABLED";
  }
  return "IDLE";
}

template <typename Driver>
class BleRecovery {
 public:
  static constexpr uint8_t MAX_ATTEMPTS = 5;
  static constexpr uint32_t BASE_BACKOFF_MS = 1000;
  static constexpr uint32_t MAX_BACKOFF_MS = 16000;
  static constexpr uint8_t RUNTIME_FAIL_LIMIT = 3;

  explicit BleRecovery(Driver& d) : d_(d) {}

  void configure(bool enable) { enabled_ = enable; if (!enable) state_ = BleRecState::Disabled; }

  // Called once Wi-Fi is up (same trigger as the original ble.begin()).
  void start(bool wifi, uint32_t now) {
    if (!enabled_) { state_ = BleRecState::Disabled; return; }
    // Idempotent: never re-initialize a beacon that is already up or a
    // recovery sequence that is already running.
    if (state_ != BleRecState::IDLE) return;
    attempt(wifi, now);
  }

  void tick(bool wifi, uint32_t now) {
    if (!enabled_ || state_ == BleRecState::Disabled || state_ == BleRecState::FALLBACK || state_ == BleRecState::IDLE) return;
    if (state_ == BleRecState::RETRY_WAIT) {
      if (uint32_t(now - retryAt_) >= backoff_) attempt(wifi, now);
      return;
    }
    // UP: let the driver refresh, then check health.
    d_.tick(wifi, now);
    if (d_.running()) { runtimeFails_ = 0; if (attempts_ > 1 && stableSince_ && uint32_t(now - stableSince_) >= STABLE_MS) attempts_ = 1; return; }
    if (!d_.up()) { ++initFailures_; scheduleRetry(now); return; }
    if (++runtimeFails_ >= RUNTIME_FAIL_LIMIT) { ++partialFailures_; runtimeFails_ = 0; scheduleRetry(now); }
  }

  BleRecState state() const { return state_; }
  bool up() const { return state_ == BleRecState::UP && d_.up(); }
  uint8_t attempts() const { return attempts_; }
  uint16_t initFailures() const { return initFailures_; }
  uint16_t partialFailures() const { return partialFailures_; }
  uint32_t backoffMs() const { return backoff_; }

 private:
  static constexpr uint32_t STABLE_MS = 300000;

  void attempt(bool wifi, uint32_t now) {
    ++attempts_;
    ++totalAttempts_;
    d_.begin(wifi, now);
    if (d_.up() && d_.running()) { state_ = BleRecState::UP; runtimeFails_ = 0; stableSince_ = now; return; }
    if (d_.up()) ++partialFailures_; else ++initFailures_;
    scheduleRetry(now);
  }

  void scheduleRetry(uint32_t now) {
    if (attempts_ >= MAX_ATTEMPTS) { state_ = BleRecState::FALLBACK; return; }
    backoff_ = BASE_BACKOFF_MS << (attempts_ - 1);
    if (backoff_ > MAX_BACKOFF_MS) backoff_ = MAX_BACKOFF_MS;
    retryAt_ = now;
    state_ = BleRecState::RETRY_WAIT;
  }

  Driver& d_;
  bool enabled_ = true;
  BleRecState state_ = BleRecState::IDLE;
  uint8_t attempts_ = 0, runtimeFails_ = 0;
  uint16_t initFailures_ = 0, partialFailures_ = 0, totalAttempts_ = 0;
  uint32_t backoff_ = BASE_BACKOFF_MS, retryAt_ = 0, stableSince_ = 0;
};

}  // namespace nh
