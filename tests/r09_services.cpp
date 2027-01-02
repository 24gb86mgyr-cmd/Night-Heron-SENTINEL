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
  bool announces = true, paths = false;     // paths not exposed by this synthetic port
  bool announcesReadable = true;
  size_t ifs = 3;
  mesh::MeshState state() const override { return st; }
  bool supports(mesh::Diag d) const override {
    if (d == mesh::Diag::Paths) return paths;
    if (d == mesh::Diag::Announces) return announces;
    return true;
  }
  bool readable(mesh::Diag d) const override { return d == mesh::Diag::Announces ? announcesReadable : true; }
  bool status(char* out, size_t cap) const override { std::snprintf(out, cap, "id=synthetic ifs=%u", unsigned(ifs)); return true; }
  size_t count(mesh::Diag d) const override { return d == mesh::Diag::Interfaces ? ifs : 20; }
  bool row(mesh::Diag d, size_t i, char* out, size_t cap) const override {
    if (d == mesh::Diag::Interfaces) { std::snprintf(out, cap, "if%u type=synthetic state=UP", unsigned(i)); return true; }
    if (i == 1) { std::snprintf(out, cap, "announce\x01" "odd"); return true; }
    std::snprintf(out, cap, "announce%u hops=1", unsigned(i)); return true;
  }
};

struct Lines : mesh::MeshOut { std::string s; int n = 0; void line(const char* l) override { s += l; s += "\n"; ++n; } };

static void testMesh() {
  mesh::NullMeshBackend none;
  mesh::MeshDiagnostics dn(none);
  Lines o;
  CHECK(dn.command("PING", o) == false);
  for (const char* c : {"MESH RNS CAPS", "MESH RNS STATUS", "MESH RNS ANNOUNCES", "MESH RNS PATHS", "MESH RNS INTERFACES"}) {
    o.s.clear(); CHECK(dn.command(c, o));
    CHECK(o.s.find("UNSUPPORTED") != std::string::npos);
    CHECK(o.s.find("UNAVAILABLE") == std::string::npos);
  }
  CHECK(meshServiceCap(none.state()) == ServiceCap::NotImplemented);

  FakeMesh fm;
  mesh::MeshDiagnostics d(fm);
  o.s.clear(); d.command("mesh rns status", o);
  CHECK(o.s == "MESH RNS STATUS=AVAILABLE id=synthetic ifs=3\n");
  o.s.clear(); d.command("MESH RNS CAPS", o);
  CHECK(o.s.find("STATUS=AVAILABLE ANNOUNCES=AVAILABLE PATHS=UNSUPPORTED INTERFACES=AVAILABLE") != std::string::npos);
  CHECK(o.s.find("READ_ONLY") != std::string::npos);
  o.s.clear(); d.command("MESH RNS INTERFACES", o);
  CHECK(o.s.find("MESH RNS INTERFACES=AVAILABLE count=3 shown=3") != std::string::npos && o.s.find("if2 type=synthetic") != std::string::npos);
  o.s.clear(); o.n = 0; d.command("MESH RNS ANNOUNCES", o);
  CHECK(o.s.find("count=20 shown=16") != std::string::npos && o.s.find("4 more") != std::string::npos);
  CHECK(o.s.find("announce?odd") != std::string::npos);
  CHECK(o.n <= 20);
  // supported table not exposed -> UNSUPPORTED; exposed but unreadable -> UNAVAILABLE
  o.s.clear(); d.command("MESH RNS PATHS", o);
  CHECK(o.s == "MESH RNS PATHS=UNSUPPORTED\n");
  fm.announcesReadable = false;
  o.s.clear(); d.command("MESH RNS ANNOUNCES", o);
  CHECK(o.s == "MESH RNS ANNOUNCES=UNAVAILABLE\n");
  fm.announcesReadable = true;
  // old verbs are not accepted
  o.s.clear(); d.command("MESH STATUS", o);
  CHECK(o.s.find("Usage: MESH RNS") != std::string::npos);
  o.s.clear(); d.command("MESH RNS SEND x", o);
  CHECK(o.s.find("Usage:") != std::string::npos);
  fm.st = mesh::MeshState::Unreachable;
  o.s.clear(); d.command("MESH RNS STATUS", o);
  CHECK(o.s.find("UNREACHABLE") != std::string::npos);
  std::string lng = "MESH " + std::string(130, 'A');
  o.s.clear(); d.command(lng.c_str(), o);
  CHECK(o.s == "ERR COMMAND TOO LONG\n");
  std::puts("PASS NH-MESH RNS diagnostics: null backend UNSUPPORTED, UNSUPPORTED vs UNAVAILABLE, synthetic fixtures, row cap, sanitizing");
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
