// R09 WP-08 host tests for the MERCURY service adapter, with a synthetic
// (fake) gateway transport. Build:
//   c++ -std=c++17 -Wall -Wextra -Werror tests/mercury.cpp -o /tmp/nh-mercury && /tmp/nh-mercury
#include "../firmware/CentinelV8/src/MercuryCommands.h"
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

using namespace nh;
using namespace nh::mercury;

static int checks = 0;
#define CHECK(x) do { ++checks; if (!(x)) { std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)

// ---------------------------------------------------------------- fake gateway
struct FakeGateway : Transport {
  bool impl = true;
  Link result = Link::DONE;
  std::string reply = "{\"ok\":true}";
  bool hang = false;           // never completes -> client timeout
  int starts = 0;
  std::vector<std::string> sent;
  Op lastOp = Op::NONE;
  bool active = false;
  bool implemented() const override { return impl; }
  bool start(Op op, const char* p, size_t n, uint32_t) override { ++starts; lastOp = op; sent.push_back(std::string(p, n)); active = true; return true; }
  Link poll(uint32_t, const char*& r, size_t& n) override {
    if (hang) return Link::PENDING;
    r = reply.data(); n = reply.size();
    return result;
  }
  void close() override { active = false; }
};

static int nonceSeq = 0;
static void fakeNonce(char out[NONCE_LEN + 1]) {
  snprintf(out, NONCE_LEN + 1, "8f93942e-8448-4924-bf3a-%012d", ++nonceSeq);
}

static GatewayConfig goodCfg() {
  GatewayConfig g;
  g.enable = true; g.host = "192.0.2.10"; g.port = 9443; g.agent = "GH-CP";
  g.token = "synthetic-token-0001"; g.timeoutMs = 1000;
  return g;
}

struct Capture : Reply {
  std::string s;
  size_t write(const char* d, size_t n) override { s.append(d, n); return n; }
};

static const char* N1 = "8f93942e-8448-4924-bf3a-9657449a808a";

static void testEnvelope() {
  Envelope e{};
  strcpy(e.from, "ARGUS"); strcpy(e.to, "JANUS"); strcpy(e.nonce, N1);
  strcpy(e.text, "Radio check"); e.textLen = strlen(e.text);
  char out[ENVELOPE_CAP]; size_t n = 0;
  CHECK(envelopeEncode(e, out, sizeof out, n) == Err::OK);
  std::string want = std::string("MERCURY/1 {\"from\":\"ARGUS\",\"to\":\"JANUS\",\"text\":\"Radio check\",\"nonce\":\"") + N1 + "\"}";
  CHECK(std::string(out, n) == want);
  Envelope d{}; char arena[4096];
  CHECK(envelopeDecode(out, n, d, arena, sizeof arena) == Err::OK);
  CHECK(!strcmp(d.from, "ARGUS") && !strcmp(d.to, "JANUS") && !strcmp(d.nonce, N1) && !strcmp(d.text, "Radio check"));
  // UTF-8 and escaping round trip
  strcpy(e.text, "caf\xC3\xA9 \"quoted\" \\ back"); e.textLen = strlen(e.text);
  CHECK(envelopeEncode(e, out, sizeof out, n) == Err::OK);
  CHECK(envelopeDecode(out, n, d, arena, sizeof arena) == Err::OK);
  CHECK(!strcmp(d.text, e.text));
  // bad labels / nonce / unknown sender
  strcpy(e.from, "MALLORY");
  CHECK(envelopeEncode(e, out, sizeof out, n) == Err::BAD_FIELD);
  std::string bad = std::string("MERCURY/1 {\"from\":\"ARGUS\",\"to\":\"JANUS\",\"text\":\"x\",\"nonce\":\"nope\"}");
  CHECK(envelopeDecode(bad.data(), bad.size(), d, arena, sizeof arena) == Err::BAD_FIELD);
  std::string extra = std::string("MERCURY/1 {\"from\":\"ARGUS\",\"to\":\"JANUS\",\"text\":\"x\",\"nonce\":\"") + N1 + "\",\"z\":1}";
  CHECK(envelopeDecode(extra.data(), extra.size(), d, arena, sizeof arena) == Err::BAD_FIELD);
  CHECK(envelopeDecode("HERMES/1 {}", 11, d, arena, sizeof arena) == Err::BAD_FRAME);
  std::puts("PASS envelope encode/decode");
}

static void testLengths() {
  // UTF-8 validator
  CHECK(utf8Valid("abc", 3));
  CHECK(utf8Valid("\xC3\xA9", 2));
  CHECK(!utf8Valid("\xC0\xAF", 2));          // overlong
  CHECK(!utf8Valid("\xE0\x80\xAF", 3));      // overlong
  CHECK(!utf8Valid("\xED\xA0\x80", 3));      // surrogate
  CHECK(!utf8Valid("\xF4\x90\x80\x80", 4));  // > U+10FFFF
  CHECK(!utf8Valid("\xE2\x82", 2));          // truncated
  CHECK(!utf8Valid("\x80", 1));              // stray continuation
  Err why;
  std::string t1024(1024, 'a'), t1025(1025, 'a');
  CHECK(textValid(t1024.data(), t1024.size(), why));
  CHECK(!textValid(t1025.data(), t1025.size(), why) && why == Err::TOO_LARGE);
  CHECK(!textValid("a\nb", 3, why));
  // multibyte boundary: 512 x 2-byte = 1024 ok, +1 byte too large
  std::string mb; for (int i = 0; i < 512; ++i) mb += "\xC3\xA9";
  CHECK(textValid(mb.data(), mb.size(), why));
  mb += "a";
  CHECK(!textValid(mb.data(), mb.size(), why) && why == Err::TOO_LARGE);

  // frame header
  FrameHeader h;
  CHECK(frameHeaderParse("@NHM1 abc 1024", 14, h) == Err::OK && h.len == 1024 && !strcmp(h.id, "abc"));
  CHECK(frameHeaderParse("@NHM1 abc 1025", 14, h) == Err::TOO_LARGE);
  CHECK(frameHeaderParse("@NHM1 abc 0", 11, h) == Err::BAD_LENGTH);
  CHECK(frameHeaderParse("@NHM1 abc", 9, h) == Err::BAD_LENGTH);
  CHECK(frameHeaderParse("@NHM1 a!c 4", 11, h) == Err::BAD_FRAME);
  CHECK(frameHeaderParse("@NHM2 abc 4", 11, h) == Err::BAD_FRAME);
  CHECK(frameHeaderParse("@NHM1 abc 99999999999", 21, h) == Err::TOO_LARGE);

  // structured request payload at the boundary
  auto payload = [](size_t textLen) {
    std::string p = "{\"op\":\"SEND\",\"to\":\"ARGUS\",\"text\":\"" + std::string(textLen, 'x') + "\"}";
    return p;
  };
  char arena[4096]; BodyRequest r;
  std::string p = payload(1024);
  CHECK(p.size() > BODY_MAX);  // JSON wrapper makes payload exceed 1024 before text does
  // Build a payload of exactly 1024 bytes.
  std::string base = "{\"op\":\"SEND\",\"to\":\"ARGUS\",\"text\":\"";
  size_t overhead = base.size() + 2;
  std::string exact = base + std::string(BODY_MAX - overhead, 'y') + "\"}";
  CHECK(exact.size() == 1024);
  CHECK(requestParse(exact.data(), exact.size(), r, arena, sizeof arena) == Err::OK && r.textLen == BODY_MAX - overhead);
  std::string over = exact + " ";
  CHECK(requestParse(over.data(), over.size(), r, arena, sizeof arena) == Err::TOO_LARGE);
  std::string badUtf = "{\"op\":\"SEND\",\"to\":\"ARGUS\",\"text\":\"\xC3\"}";
  CHECK(requestParse(badUtf.data(), badUtf.size(), r, arena, sizeof arena) == Err::BAD_UTF8);
  std::string longText = base + std::string(1025, 'y') + "\"}";
  CHECK(requestParse(longText.data(), longText.size() > BODY_MAX ? BODY_MAX : longText.size(), r, arena, sizeof arena) != Err::OK);
  std::string unk = "{\"op\":\"SEND\",\"to\":\"ARGUS\",\"text\":\"hi\",\"exec\":\"1\"}";
  CHECK(requestParse(unk.data(), unk.size(), r, arena, sizeof arena) == Err::BAD_FIELD);
  std::string uo = "{\"op\":\"DELETE\"}";
  CHECK(requestParse(uo.data(), uo.size(), r, arena, sizeof arena) == Err::UNKNOWN_OP);
  // payload length check
  FrameHeader h2; frameHeaderParse("@NHM1 q 5", 9, h2);
  CHECK(framePayloadCheck(h2, "hello", 5) == Err::OK);
  CHECK(framePayloadCheck(h2, "hell", 4) == Err::LENGTH_MISMATCH);
  CHECK(framePayloadCheck(h2, "\xC3\x28xxx", 5) == Err::BAD_UTF8);
  // frame writer round trip
  char fb[1200];
  size_t fn = frameWrite("q", "hello", 5, fb, sizeof fb);
  CHECK(fn && !std::strncmp(fb, "@NHM1 q 5\nhello\n", fn));
  // command line limit unchanged
  CHECK(LINE_CAP == 127);
  std::puts("PASS length limits: 1024 boundary, overlong, invalid UTF-8, frame header");
}

static void testCapsTruth() {
  FakeGateway gw;
  GatewayConfig c = goodCfg();
  uint32_t now = 1000;
  // unconfigured
  GatewayConfig off = c; off.enable = false;
  Client c0(gw, off, fakeNonce);
  CHECK(c0.state(now) == GwState::UNCONFIGURED);
  GatewayConfig nohost = c; nohost.host = "";
  Client c1(gw, nohost, fakeNonce);
  CHECK(c1.state(now) == GwState::UNCONFIGURED);
  // missing token -> AUTH_REQUIRED
  GatewayConfig notok = c; notok.token = "";
  Client c2(gw, notok, fakeNonce);
  CHECK(c2.state(now) == GwState::AUTH_REQUIRED);
  // configured, never checked -> UNREACHABLE, not AVAILABLE
  Client c3(gw, c, fakeNonce);
  CHECK(c3.state(now) == GwState::UNREACHABLE);
  // no transport -> NOT_IMPLEMENTED
  FakeGateway none; none.impl = false;
  Client c4(none, c, fakeNonce);
  CHECK(c4.state(now) == GwState::NOT_IMPLEMENTED);
  uint16_t t;
  CHECK(c4.submit(Op::STATUS, "", now, t) == Err::NOT_IMPLEMENTED);
  CHECK(c0.submit(Op::STATUS, "", now, t) == Err::UNCONFIGURED);
  // successful check -> AVAILABLE; goes stale -> UNREACHABLE
  uint16_t tk;
  CHECK(c3.submit(Op::CAPS, "", now, tk) == Err::OK);
  c3.tick(now); c3.tick(now);
  CHECK(c3.state(now) == GwState::AVAILABLE);
  CHECK(c3.state(now + FRESH_MS) == GwState::UNREACHABLE);
  // auth rejected
  FakeGateway ga; ga.result = Link::AUTH_REJECTED;
  Client c5(ga, c, fakeNonce);
  CHECK(c5.submit(Op::STATUS, "", now, tk) == Err::OK);
  c5.tick(now); c5.tick(now);
  CHECK(c5.state(now) == GwState::AUTH_REQUIRED);
  std::puts("PASS CAPS truthful states");
}

static void testOutstandingOverflow() {
  FakeGateway gw; gw.hang = true;
  GatewayConfig c = goodCfg();
  Client cl(gw, c, fakeNonce);
  uint16_t a, b, d;
  CHECK(cl.submit(Op::INBOX, "", 0, a) == Err::OK);
  CHECK(cl.submit(Op::STATUS, "", 0, b) == Err::OK);
  CHECK(cl.outstanding() == 2);
  CHECK(cl.submit(Op::INBOX, "", 0, d) == Err::BUSY);  // 3rd outstanding
  CHECK(cl.outstanding() == 2);
  std::puts("PASS outstanding overflow: 3rd request rejected BUSY");
}

static void testPendingOverflow() {
  FakeGateway gw; gw.hang = true;
  GatewayConfig c = goodCfg();
  Client cl(gw, c, fakeNonce);
  char nonce[NONCE_LEN + 1];
  for (int i = 0; i < 8; ++i) CHECK(cl.send("ARGUS", "hello", 5, "", 0, nonce) == Err::OK);
  CHECK(cl.pending() == 8);
  CHECK(cl.send("ARGUS", "hello", 5, "", 0, nonce) == Err::QUEUE_FULL);  // 9th pending
  CHECK(cl.pending() == 8);
  // retry keeps caller nonce
  std::puts("PASS pending overflow: 9th outbound rejected QUEUE_FULL");
}

static void testTimeoutAndUnavailable() {
  GatewayConfig c = goodCfg();
  // timeout
  FakeGateway gw; gw.hang = true;
  Client cl(gw, c, fakeNonce);
  uint16_t t;
  CHECK(cl.submit(Op::STATUS, "", 100, t) == Err::OK);
  cl.tick(100);
  cl.tick(100 + c.timeoutMs - 1);
  CHECK(cl.outstanding() == 1);
  cl.tick(100 + c.timeoutMs);
  CHECK(cl.outstanding() == 0);
  Client::Result* r = cl.result(t);
  CHECK(r && r->err == Err::TIMEOUT);
  CHECK(cl.timeouts() == 1);
  CHECK(cl.state(100 + c.timeoutMs) == GwState::UNREACHABLE);

  // gateway unavailable
  FakeGateway down; down.result = Link::FAILED;
  Client cu(down, c, fakeNonce);
  CHECK(cu.submit(Op::INBOX, "", 0, t) == Err::OK);
  cu.tick(0); cu.tick(0);
  r = cu.result(t);
  CHECK(r && r->err == Err::UNREACHABLE);
  CHECK(cu.state(0) == GwState::UNREACHABLE);
  // send to unavailable gateway: retried with same nonce, then FAILED
  char nonce[NONCE_LEN + 1];
  CHECK(cu.send("JANUS", "retry me", 8, N1, 0, nonce) == Err::OK && !strcmp(nonce, N1));
  for (int i = 0; i < 12; ++i) cu.tick(uint32_t(i));
  CHECK(cu.pending() == 0);
  char line[160];
  CHECK(cu.outboxLine(0, line, sizeof line));
  CHECK(strstr(line, N1) && strstr(line, "FAILED") && strstr(line, "tries=3"));
  int sends = 0;
  for (auto& s : down.sent) if (s.find("\"op\":\"SEND\"") != std::string::npos) { ++sends; CHECK(s.find(N1) != std::string::npos); }
  CHECK(sends == 3);
  std::puts("PASS timeout and gateway unavailable (send retried 3x, same nonce, then FAILED)");
}

static std::string frame(const char* id, const std::string& payload) {
  return std::string("@NHM1 ") + id + " " + std::to_string(payload.size());
}

static void testCommands() {
  FakeGateway gw;
  GatewayConfig c = goodCfg();
  Client cl(gw, c, fakeNonce);
  MercuryService svc(cl);
  Session usb; usb.path = Path::Usb; usb.authenticated = true;
  Session tcp; tcp.path = Path::Tcp; tcp.authenticated = false;
  Session tcpAuth; tcpAuth.path = Path::Tcp; tcpAuth.authenticated = true;
  Capture out;
  CHECK(svc.command("PING", usb, out, 0) == false);
  CHECK(svc.command("MSG CAPS", usb, out, 0));
  CHECK(out.s.find("MERCURY=UNREACHABLE") != std::string::npos);
  CHECK(out.s.find("AVAILABLE") == std::string::npos);
  out.s.clear();
  CHECK(svc.command("MSG STATUS", tcp, out, 0));
  CHECK(out.s.find("Outstanding: 1/2") != std::string::npos);

  // unauthenticated mutating rejection on command line
  out.s.clear();
  CHECK(svc.command("MSG SEND ARGUS", tcp, out, 0));
  CHECK(out.s == "ERR MERCURY AUTH_REQUIRED\n");
  out.s.clear();
  CHECK(svc.command("MSG ACK 8f93942e-8448-4924-bf3a-9657449a808a", tcp, out, 0));
  CHECK(out.s == "ERR MERCURY AUTH_REQUIRED\n");
  CHECK(cl.pending() == 0);

  // authenticated send: command line then structured body
  out.s.clear();
  CHECK(svc.command("MSG SEND ARGUS", usb, out, 10));
  CHECK(out.s.find("MSG SEND READY to=ARGUS") != std::string::npos);
  CHECK(svc.awaitingBody(Path::Usb, 10));
  std::string body = "{\"op\":\"SEND\",\"to\":\"ARGUS\",\"text\":\"Radio check\"}";
  std::string hdr = frame("s1", body);
  out.s.clear();
  svc.structured(hdr.c_str(), hdr.size(), body.data(), body.size(), usb, out, 11);
  CHECK(out.s.find("\"ok\":true") != std::string::npos && out.s.find("\"state\":\"QUEUED\"") != std::string::npos);
  CHECK(cl.pending() == 1);
  // authenticated TCP may mutate
  out.s.clear();
  CHECK(svc.command(N1, tcpAuth, out, 12) == false);
  std::string ack = std::string("MSG ACK ") + N1;
  CHECK(svc.command(ack.c_str(), tcpAuth, out, 12));
  CHECK(out.s.find("MSG QUEUED") != std::string::npos);

  // structured mutating from unauthenticated TCP rejected
  out.s.clear();
  svc.structured(hdr.c_str(), hdr.size(), body.data(), body.size(), tcp, out, 13);
  CHECK(out.s.find("AUTH_REQUIRED") != std::string::npos);
  CHECK(cl.pending() == 1);
  std::string ab = std::string("{\"op\":\"ACK\",\"id\":\"") + N1 + "\"}";
  std::string ah = frame("a1", ab);
  out.s.clear();
  svc.structured(ah.c_str(), ah.size(), ab.data(), ab.size(), tcp, out, 13);
  CHECK(out.s.find("AUTH_REQUIRED") != std::string::npos);

  // structured read-only allowed on unauthenticated TCP
  for (uint32_t i = 14; i < 20; ++i) svc.poll(i);  // drain earlier requests
  std::string rb = "{\"op\":\"STATUS\"}";
  std::string rh = frame("r1", rb);
  out.s.clear();
  svc.structured(rh.c_str(), rh.size(), rb.data(), rb.size(), tcp, out, 14);
  CHECK(out.s.find("\"queued\"") != std::string::npos);

  // overlong structured body rejected
  std::string big(1025, 'z');
  std::string bh = "@NHM1 b1 1025";
  out.s.clear();
  svc.structured(bh.c_str(), bh.size(), big.data(), big.size(), usb, out, 15);
  CHECK(out.s.find("TOO_LARGE") != std::string::npos);

  // body wait timeout
  out.s.clear();
  svc.command("MSG SEND JANUS", usb, out, 100);
  CHECK(!svc.awaitingBody(Path::Usb, 100 + MercuryService::BODY_WAIT_MS));

  // command line over 127 rejected
  std::string lng = "MSG READ " + std::string(130, 'a');
  out.s.clear();
  svc.command(lng.c_str(), usb, out, 0);
  CHECK(out.s.find("LINE_TOO_LONG") != std::string::npos);

  // drive the client and collect async results
  for (uint32_t i = 20; i < 40; ++i) svc.poll(i);
  CHECK(cl.pending() == 0);
  CHECK(gw.starts >= 2);
  std::puts("PASS MSG commands, structured path, unauthenticated mutating rejection");
}

static void testUnconfiguredCommands() {
  FakeGateway gw;
  GatewayConfig c = goodCfg(); c.enable = false;
  Client cl(gw, c, fakeNonce);
  MercuryService svc(cl);
  Session usb; usb.authenticated = true;
  Capture out;
  svc.command("MSG CAPS", usb, out, 0);
  CHECK(out.s.find("MERCURY=UNCONFIGURED") != std::string::npos);
  out.s.clear();
  svc.command("MSG INBOX", usb, out, 0);
  CHECK(out.s == "ERR MERCURY UNCONFIGURED\n");
  CHECK(gw.starts == 0);
  std::puts("PASS unconfigured gateway reports UNCONFIGURED and sends nothing");
}

int main() {
  testEnvelope();
  testLengths();
  testCapsTruth();
  testOutstandingOverflow();
  testPendingOverflow();
  testTimeoutAndUnavailable();
  testCommands();
  testUnconfiguredCommands();
  std::printf("PASS mercury: all fixtures (%d checks)\n", checks);
  return 0;
}
