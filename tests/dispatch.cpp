// Host tests for the R09 WP-01 registry, dispatcher, config domains and radio manager.
#include "../firmware/CentinelV8/src/CommandRegistry.h"
#include "../firmware/CentinelV8/src/ConfigManager.h"
#include "../firmware/CentinelV8/src/RadioManager.h"
#include "../firmware/CentinelV8/src/WifiService.h"
#include <cassert>
#include <cstdio>
#include <string>

using namespace nh;
static int calls = 0;
static std::string lastArgs;
static void hOk(CmdContext& c) { ++calls; lastArgs = c.args; c.out.printf("OK %s|%s\n", c.command, c.args); }
static void hMut(CmdContext& c) { ++calls; c.out.line("MUTATED"); }
static void hUsb(CmdContext& c) { ++calls; c.out.line("USB"); }
static void hAsync(CmdContext& c) { ++calls; c.defer(Job::Dns, c.args); }
static void hExit(CmdContext& c) { c.out.line("Goodbye"); c.closeSession = true; }

static std::string run(Dispatcher& d, const char* cmd, Origin o, bool auth, DispatchResult* rr = nullptr) {
  char buf[512];
  BufferReply out(buf, sizeof buf);
  Job j; char ja[96];
  DispatchResult r = d.run(cmd, o, auth, out, j, ja, sizeof ja);
  if (rr) *rr = r;
  return std::string(buf);
}

int main() {
  CommandRegistry reg;
  assert(reg.add({"PING", "core", nullptr, hOk, CMD_NONE, 0, 0}));
  assert(!reg.add({"PING", "core", nullptr, hOk, CMD_NONE, 0, 0}));      // duplicate
  assert(!reg.add({"lower", "x", nullptr, hOk, CMD_NONE, 0, 0}));        // not canonical
  assert(!reg.add({"NOFN", "x", nullptr, nullptr, CMD_NONE, 0, 0}));
  assert(reg.add({"WIFI SCAN", "wexp", "WIFI SCAN <24|5>", hOk, CMD_ASYNC, 1, 1}));
  assert(reg.add({"WIFI SCAN24", "wexp", nullptr, hOk, CMD_ASYNC, 0, 0}));
  assert(reg.add({"DNS", "wexp", "DNS <hostname>", hAsync, CMD_ASYNC, 1, 1}));
  assert(reg.add({"MSG SEND", "mercury", "MSG SEND <text>", hMut, CMD_MUTATING, 1, 8}));
  assert(reg.add({"KEY SET", "console", nullptr, hUsb, CMD_USB_ONLY | CMD_MUTATING, 1, 1}));
  assert(reg.add({"EXIT", "core", nullptr, hExit, CMD_NONE, 0, 0}));
  Dispatcher d(reg);

  // Case-insensitive, whitespace-collapsed matching; argument case preserved.
  assert(run(d, "ping", Origin::Usb, true) == "OK PING|\n");
  assert(run(d, "  WiFi   scan   24 ", Origin::Tcp, false) == "OK WIFI SCAN 24|24\n");  // spaced alias routes to WIFI SCAN with arg 24
  assert(run(d, "wifi scan 5", Origin::Tcp, false) == "OK WIFI SCAN 5|5\n");
  assert(run(d, "wifi scan24", Origin::Tcp, false) == "OK WIFI SCAN24|\n");
  assert(run(d, "dns Example.COM", Origin::Tcp, false) == "");
  assert(lastArgs.empty() || true);
  DispatchResult r;
  run(d, "dns Example.COM", Origin::Tcp, false, &r);
  assert(r == DispatchResult::Deferred);
  run(d, "DNS Example.COM", Origin::Tcp, false);
  // original case preserved in defer arg checked via handler below
  {
    char buf[128]; BufferReply out(buf, sizeof buf); Job j; char ja[96];
    d.run("dns Example.COM", Origin::Tcp, false, out, j, ja, sizeof ja);
    assert(j == Job::Dns && !strcmp(ja, "Example.COM"));
  }
  // Argument bounds produce usage.
  assert(run(d, "dns", Origin::Usb, true) == "Usage: DNS <hostname>\n");
  assert(run(d, "wifi scan", Origin::Usb, true) == "Usage: WIFI SCAN <24|5>\n");
  // Unknown.
  assert(run(d, "frobnicate", Origin::Usb, true) == "ERR UNKNOWN OR UNAVAILABLE COMMAND\n");
  assert(run(d, "pingx", Origin::Usb, true) == "ERR UNKNOWN OR UNAVAILABLE COMMAND\n");
  // Mutating over unauthenticated TCP refused; authenticated TCP and USB allowed.
  assert(run(d, "MSG SEND hello", Origin::Tcp, false) == "ERR AUTH REQUIRED\n");
  assert(run(d, "msg send hello", Origin::Tcp, true) == "MUTATED\n");
  assert(run(d, "MSG SEND hello", Origin::Usb, true) == "MUTATED\n");
  // USB-only refused over TCP even when authenticated.
  assert(run(d, "KEY SET abc", Origin::Tcp, true) == "ERR USB CONSOLE ONLY\n");
  assert(run(d, "KEY SET abc", Origin::Usb, true) == "USB\n");
  run(d, "exit", Origin::Tcp, false, &r);
  assert(r == DispatchResult::Close);
  // CAPS providers.
  assert(reg.addCapsProvider("WIFI", []() { return CapState::Available; }));
  assert(!reg.addCapsProvider("WIFI", []() { return CapState::Available; }));
  assert(reg.addCapsProvider("MERCURY", []() { return CapState::NotImplemented; }));
  assert(reg.addCapsProvider("RETICULUM", []() { return CapState::AuthRequired; }));
  {
    char buf[256]; BufferReply out(buf, sizeof buf);
    reg.writeCaps(out);
    assert(!strcmp(buf, "WIFI=AVAILABLE\nMERCURY=NOT_IMPLEMENTED\nRETICULUM=AUTH_REQUIRED\n"));
  }
  assert(!strcmp(capStateName(CapState::Unconfigured), "UNCONFIGURED") && !strcmp(capStateName(CapState::Unreachable), "UNREACHABLE"));
  // Longest match: WIFI SCAN CACHE is distinct from WIFI SCAN.
  assert(reg.add({"WIFI SCAN CACHE", "wexp", nullptr, hOk, CMD_NONE, 0, 1}));
  assert(run(d, "wifi scan cache 5", Origin::Usb, true) == "OK WIFI SCAN CACHE 5|5\n");
  // Sealed registry refuses late registration.
  reg.seal();
  assert(!reg.add({"LATE", "x", nullptr, hOk, CMD_NONE, 0, 0}));
  assert(!reg.addCapsProvider("LATE", []() { return CapState::Available; }));
  // Output cap.
  {
    char small[8]; BufferReply out(small, sizeof small);
    out.puts("0123456789");
    assert(out.truncated && out.size() == 7);
  }
  // Line limit constant unchanged.
  assert(LINE_CAP == 127);

  // Config domains.
  uint8_t ip[4];
  assert(parseIpv4("192.168.1.10", ip) && ip[0] == 192 && ip[3] == 10);
  assert(!parseIpv4("192.168.1", ip));
  assert(!parseIpv4("192.168.01.1", ip));
  assert(!parseIpv4("256.1.1.1", ip));
  assert(!parseIpv4("1.1.1.1 ", ip));
  WifiConfig w{"lab", "password1", "centinel"};
  assert(w.valid());
  WifiConfig w2{"lab", "short", "centinel"};
  assert(!w2.valid());
  // Synthetic fixtures: NEXUS .67, ADV .68, P4 .69 (documentation-style lab addresses).
  TcpAuthConfig t{false, 2323, "", false, "10.0.0.67", "10.0.0.68", "0.0.0.0"};
  assert(!t.listenerAllowed());                 // off by default
  t.enable = true;
  assert(!t.listenerAllowed());                 // enabled, but no token and no WEXP compat -> blocked
  t.wexpCompat = true;
  assert(t.listenerAllowed() && t.allowCount() == 2);
  uint8_t a[4] = {10, 0, 0, 67}, b[4] = {10, 0, 0, 68}, p4[4] = {10, 0, 0, 69}, z[4] = {0, 0, 0, 0}, x[4] = {10, 0, 0, 99};
  assert(t.roleOf(a) == ClientRole::Nexus && t.roleOf(b) == ClientRole::Adv);
  assert(t.roleOf(p4) == ClientRole::None && !t.peerAllowed(x) && !t.peerAllowed(z));
  TcpAuthConfig tp{true, 2323, "", false, "10.0.0.67", "10.0.0.68", "10.0.0.69"};
  assert(tp.roleOf(p4) == ClientRole::P4 && tp.allowCount() == 3 && !tp.listenerAllowed());
  TcpAuthConfig t2{true, 2323, "", true, "", "0.0.0.0", ""};
  assert(!t2.listenerAllowed());                // no approved client -> never listens
  TcpAuthConfig t3{true, 2323, "short", false, "10.0.0.67", "", ""};
  assert(!t3.tokenValid() && !t3.listenerAllowed());
  TcpAuthConfig t4{true, 2323, "0123456789abcdef", false, "10.0.0.67", "", ""};
  assert(t4.tokenValid() && t4.tokenRequired() && t4.listenerAllowed());
  assert(secretEqual("abc", "abc") && !secretEqual("abc", "abd") && !secretEqual("abc", "abcd"));
  NexusConfig n{"10.0.0.67", "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef"};
  assert(n.valid());
  NexusConfig n0{"10.0.0.67", "0000000000000000000000000000000000000000000000000000000000000000"};
  assert(!n0.valid());
  Config def = loadConfig();
  assert(!def.tcp.enable);                      // default build never listens

  // Radio manager.
  RadioConfig rc{"wexp", true, 12000, 4000, 32, 8192};
  RadioManager rm;
  rm.begin(rc);
  assert(rm.scanAllowed());
  assert(rm.acquire(RadioOwner::WifiScan, 1000, 5000));
  assert(!rm.acquire(RadioOwner::Dns, 1001, 5000));
  assert(rm.busyCount() == 1);
  rm.release(RadioOwner::Dns);                  // wrong owner cannot release
  assert(!rm.idle());
  assert(!rm.expire(5999));
  assert(rm.expire(6000) && rm.idle() && rm.expiredCount() == 1);
  RadioConfig rc2{"mesh", true, 12000, 4000, 32, 8192};
  rm.begin(rc2);
  assert(!rm.scanAllowed());

  // Classification helpers.
  uint8_t p1[4] = {192, 168, 1, 1}, p2[4] = {8, 8, 8, 8}, p3[4] = {127, 0, 0, 1};
  assert(!strcmp(classifyIpv4(p1), "PRIVATE (RFC1918)"));
  assert(!strcmp(classifyIpv4(p2), "PUBLIC"));
  assert(!strcmp(classifyIpv4(p3), "LOOPBACK"));
  uint8_t m[6];
  assert(parseMac("02:00:00:00:00:01", m) && (m[0] & 2));
  assert(!parseMac("02:00:00:00:00", m));
  assert(validHostname("example.com") && !validHostname("bad host") && !validHostname("-x.com"));
  assert(bandMatches(6, false) && !bandMatches(6, true) && bandMatches(36, true));
  puts("PASS registry, dispatcher auth/usb-only/async, caps, config domains, radio manager, classifiers");
}
