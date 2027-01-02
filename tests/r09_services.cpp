// R09.2 host tests: BLE init recovery, NH-MESH diagnostics, service CAPS.
//   c++ -std=c++17 -Wall -Wextra -Werror tests/r09_services.cpp -o /tmp/nh-r09 && /tmp/nh-r09
#include "../firmware/CentinelV8/src/ServiceCaps.h"
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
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

static void testBle() {
  // healthy init
  { FakeBle d; BleRecovery<FakeBle> r(d); r.start(true, 0); CHECK(r.state() == BleRecState::UP && r.up()); CHECK(d.begins == 1);
    CHECK(bleRecoveryCap(r) == ServiceCap::Available); }
  // failed init: bounded retries with backoff, then fallback
  { FakeBle d; d.mode = FakeBle::FAIL; BleRecovery<FakeBle> r(d); r.start(true, 0);
    CHECK(r.state() == BleRecState::RETRY_WAIT && r.backoffMs() == 1000);
    CHECK(bleRecoveryCap(r) == ServiceCap::Unreachable);
    uint32_t t = 0;
    std::vector<uint32_t> waits;
    for (int i = 0; i < 200 && r.state() != BleRecState::FALLBACK; ++i) {
      uint32_t before = r.attempts();
      t += 100; r.tick(true, t);
      if (r.attempts() != before && r.state() == BleRecState::RETRY_WAIT) waits.push_back(r.backoffMs());
    }
    CHECK(r.state() == BleRecState::FALLBACK);
    CHECK(d.begins == BleRecovery<FakeBle>::MAX_ATTEMPTS);
    CHECK(r.backoffMs() == 8000);  // 1s, 2s, 4s, 8s
    int b = d.begins;
    for (int i = 0; i < 100; ++i) { t += 1000; r.tick(true, t); }
    CHECK(d.begins == b);  // no more radio calls after fallback
    CHECK(!r.up() && bleRecoveryCap(r) == ServiceCap::Unreachable);
  }
  // partial init (controller up, advertising not confirmed) counts and retries
  { FakeBle d; d.mode = FakeBle::PARTIAL; BleRecovery<FakeBle> r(d); r.start(true, 0);
    CHECK(r.partialFailures() == 1 && r.state() == BleRecState::RETRY_WAIT);
    d.mode = FakeBle::OK; r.tick(true, 1000);
    CHECK(r.state() == BleRecState::UP && d.begins == 2); }
  // runtime refresh failures -> bounded restart
  { FakeBle d; BleRecovery<FakeBle> r(d); r.start(true, 0);
    d.running_ = false;  // up but refresh failing
    r.tick(true, 10); r.tick(true, 20);
    CHECK(r.state() == BleRecState::UP);
    r.tick(true, 30);
    CHECK(r.state() == BleRecState::RETRY_WAIT && r.partialFailures() == 1); }
  // disabled
  { FakeBle d; BleRecovery<FakeBle> r(d); r.configure(false); r.start(true, 0);
    CHECK(r.state() == BleRecState::Disabled && d.begins == 0);
    CHECK(bleRecoveryCap(r) == ServiceCap::Unconfigured); }
  std::puts("PASS BLE recovery: healthy, failed init bounded backoff + fallback, partial init, runtime failure, disabled");
}

struct FakeMesh : mesh::MeshBackend {
  mesh::MeshState st = mesh::MeshState::Available;
  bool peers = true, paths = false;
  size_t ifs = 3;
  mesh::MeshState state() const override { return st; }
  bool hasPeers() const override { return peers; }
  bool hasPaths() const override { return paths; }
  bool status(char* out, size_t cap) const override { std::snprintf(out, cap, "id=synthetic ifs=%u", unsigned(ifs)); return true; }
  size_t interfaceCount() const override { return ifs; }
  bool interfaceRow(size_t i, char* out, size_t cap) const override { std::snprintf(out, cap, "if%u type=synthetic state=UP", unsigned(i)); return true; }
  size_t peerCount() const override { return 20; }
  bool peerRow(size_t i, char* out, size_t cap) const override {
    if (i == 1) { std::snprintf(out, cap, "peer\x01" "odd"); return true; }
    std::snprintf(out, cap, "peer%u hops=1", unsigned(i)); return true;
  }
};

struct Lines : mesh::MeshOut { std::string s; int n = 0; void line(const char* l) override { s += l; s += "\n"; ++n; } };

static void testMesh() {
  mesh::NullMeshBackend none;
  mesh::MeshDiagnostics dn(none);
  Lines o;
  CHECK(dn.command("PING", o) == false);
  for (const char* c : {"MESH STATUS", "MESH INTERFACES", "MESH PEERS", "MESH PATHS"}) { o.s.clear(); CHECK(dn.command(c, o)); CHECK(o.s.find("NOT_IMPLEMENTED") != std::string::npos); }
  CHECK(meshServiceCap(none.state()) == ServiceCap::NotImplemented);

  FakeMesh fm;
  mesh::MeshDiagnostics d(fm);
  o.s.clear(); d.command("mesh status", o);
  CHECK(o.s == "MESH STATUS=AVAILABLE id=synthetic ifs=3\n");
  o.s.clear(); d.command("MESH INTERFACES", o);
  CHECK(o.s.find("MESH INTERFACES=AVAILABLE count=3 shown=3") != std::string::npos && o.s.find("if2 type=synthetic") != std::string::npos);
  o.s.clear(); o.n = 0; d.command("MESH PEERS", o);
  CHECK(o.s.find("count=20 shown=16") != std::string::npos && o.s.find("4 more") != std::string::npos);
  CHECK(o.s.find("peer?odd") != std::string::npos);
  CHECK(o.n <= 20);
  o.s.clear(); d.command("MESH PATHS", o);
  CHECK(o.s == "MESH PATHS=NOT_IMPLEMENTED\n");
  o.s.clear(); d.command("MESH SEND x", o);
  CHECK(o.s.find("Usage:") != std::string::npos);
  fm.st = mesh::MeshState::Unreachable;
  o.s.clear(); d.command("MESH STATUS", o);
  CHECK(o.s.find("UNREACHABLE") != std::string::npos);
  std::string lng = "MESH " + std::string(130, 'A');
  o.s.clear(); d.command(lng.c_str(), o);
  CHECK(o.s == "ERR COMMAND TOO LONG\n");
  std::puts("PASS NH-MESH diagnostics: null backend NOT_IMPLEMENTED, synthetic fixtures, row cap, sanitizing");
}

static void testCaps() {
  CHECK(!std::strcmp(serviceCapName(mercuryServiceCap(mercury::GwState::AVAILABLE)), "AVAILABLE"));
  CHECK(!std::strcmp(serviceCapName(mercuryServiceCap(mercury::GwState::UNCONFIGURED)), "UNCONFIGURED"));
  CHECK(!std::strcmp(serviceCapName(mercuryServiceCap(mercury::GwState::UNREACHABLE)), "UNREACHABLE"));
  CHECK(!std::strcmp(serviceCapName(mercuryServiceCap(mercury::GwState::AUTH_REQUIRED)), "AUTH_REQUIRED"));
  CHECK(!std::strcmp(serviceCapName(mercuryServiceCap(mercury::GwState::NOT_IMPLEMENTED)), "NOT_IMPLEMENTED"));
  CHECK(meshServiceCap(mesh::MeshState::Available) == ServiceCap::Available);
  std::puts("PASS service CAPS state mapping");
}

int main() {
  testBle();
  testMesh();
  testCaps();
  std::printf("PASS r09 services (%d checks)\n", checks);
}
