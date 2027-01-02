// R09.4 host tests for BLE initialization recovery (01.18).
// Self-contained: includes only BleRecovery.h.
//   c++ -std=c++17 -Wall -Wextra -Werror tests/ble_recovery.cpp -o /tmp/nh-ble-recovery && /tmp/nh-ble-recovery
#include "../firmware/CentinelV8/src/BleRecovery.h"
#include <cstdio>
#include <cstdlib>
#include <vector>

using namespace nh;
static int checks = 0;
#define CHECK(x) do { ++checks; if (!(x)) { std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); std::exit(1); } } while (0)

struct FakeBle {
  enum Mode { OK, FAIL, PARTIAL } mode = OK;
  int begins = 0, ticks = 0;
  bool up_ = false, running_ = false;
  void begin(bool, uint32_t) { ++begins; up_ = mode != FAIL; running_ = mode == OK; }
  void tick(bool, uint32_t) { ++ticks; }
  bool up() { return up_; }
  bool running() { return running_; }
};

int main() {
  // healthy init: one driver begin, state UP
  { FakeBle d; BleRecovery<FakeBle> r(d); r.start(true, 0); CHECK(r.state() == BleRecState::UP && r.up()); CHECK(d.begins == 1);
    r.start(true, 5); CHECK(d.begins == 1); }  // start() again does not re-init an active beacon... see note
  // failed init: bounded retries with backoff, then fallback
  { FakeBle d; d.mode = FakeBle::FAIL; BleRecovery<FakeBle> r(d); r.start(true, 0);
    CHECK(r.state() == BleRecState::RETRY_WAIT && r.backoffMs() == 1000);
    uint32_t t = 0;
    for (int i = 0; i < 200 && r.state() != BleRecState::FALLBACK; ++i) { t += 100; r.tick(true, t); }
    CHECK(r.state() == BleRecState::FALLBACK);
    CHECK(d.begins == BleRecovery<FakeBle>::MAX_ATTEMPTS);
    CHECK(r.backoffMs() == 8000);  // 1s, 2s, 4s, 8s
    int b = d.begins;
    for (int i = 0; i < 100; ++i) { t += 1000; r.tick(true, t); }
    CHECK(d.begins == b);  // no more radio calls after fallback
    CHECK(!r.up());
  }
  // backoff schedule is respected: no attempt before the delay elapses
  { FakeBle d; d.mode = FakeBle::FAIL; BleRecovery<FakeBle> r(d); r.start(true, 0);
    r.tick(true, 999); CHECK(d.begins == 1);
    r.tick(true, 1000); CHECK(d.begins == 2);
    CHECK(r.backoffMs() == 2000);
    r.tick(true, 2999); CHECK(d.begins == 2);
    r.tick(true, 3000); CHECK(d.begins == 3); }
  // partial init (controller up, advertising not confirmed) counts and retries
  { FakeBle d; d.mode = FakeBle::PARTIAL; BleRecovery<FakeBle> r(d); r.start(true, 0);
    CHECK(r.partialFailures() == 1 && r.state() == BleRecState::RETRY_WAIT);
    d.mode = FakeBle::OK; r.tick(true, 1000);
    CHECK(r.state() == BleRecState::UP && d.begins == 2); }
  // runtime refresh failures -> bounded restart
  { FakeBle d; BleRecovery<FakeBle> r(d); r.start(true, 0);
    d.running_ = false;
    r.tick(true, 10); r.tick(true, 20);
    CHECK(r.state() == BleRecState::UP);
    r.tick(true, 30);
    CHECK(r.state() == BleRecState::RETRY_WAIT && r.partialFailures() == 1); }
  // millis rollover
  { FakeBle d; d.mode = FakeBle::FAIL; BleRecovery<FakeBle> r(d); r.start(true, 0xfffffe00u);
    r.tick(true, 0xfffffe00u + 999); CHECK(d.begins == 1);
    r.tick(true, 0xfffffe00u + 1000); CHECK(d.begins == 2); }
  // disabled: no driver calls
  { FakeBle d; BleRecovery<FakeBle> r(d); r.configure(false); r.start(true, 0); r.tick(true, 100000);
    CHECK(r.state() == BleRecState::Disabled && d.begins == 0 && d.ticks == 0); }
  std::printf("PASS ble recovery: healthy, bounded backoff, fallback, partial init, runtime failure, rollover, disabled (%d checks)\n", checks);
  return 0;
}
