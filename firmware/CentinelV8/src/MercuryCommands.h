#pragma once
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "Protocol.h"
#include "MercuryClient.h"

// R09 WP-08: MSG command surface for the MERCURY service adapter.
//
//   MSG CAPS             gateway state (truthful), limits, transport
//   MSG STATUS           queues, counters, last result
//   MSG INBOX [n]        ask the gateway for inbox entries (read-only, async)
//   MSG OUTBOX           local outbound queue (read-only, no gateway call)
//   MSG READ <nonce>     fetch one message by nonce (read-only, async)
//   MSG SEND <to>        mutating: queues the body that follows on the
//                        structured path (@NHM1 frame, see MercuryProtocol.h)
//   MSG ACK <nonce>      mutating: acknowledge a message (async)
//
// Read-only: CAPS STATUS INBOX OUTBOX READ. Mutating: SEND ACK.
// Mutating commands run only on an authenticated path (USB serial, or a TCP
// session that passed WP-01 token AUTH). Otherwise: "ERR AUTH REQUIRED".
// The same rule applies to mutating ops inside a structured frame.
//
// Integration with the single authoritative dispatcher (WP-01 CommandRegistry):
//   mercury_register_commands(registry, service)
// registers the seven MSG verbs. No second dispatcher is created here. When
// CommandRegistry.h is absent (WP-01 not merged), this header still compiles
// and MercuryService::command() can be called from a shim; see
// docs/R09-WP08-MERCURY.md.
//
// Async replies: handlers never wait for the gateway. They answer
// "MSG QUEUED <ticket>" and the result is printed later by poll(), which the
// loop task calls; results are written to the originating console.

#if __has_include("CommandRegistry.h")
#include "CommandRegistry.h"
#define NH_MERCURY_HAVE_REGISTRY 1
#else
#include <stdarg.h>
// WP-01 CommandRegistry not present: minimal stand-in with the same output
// methods so the MSG handlers compile unchanged. Not a dispatcher.
namespace nh {
class Reply {
 public:
  virtual ~Reply() {}
  virtual size_t write(const char* data, size_t n) = 0;
  size_t puts(const char* s) { return write(s, strlen(s)); }
  size_t line(const char* s) { size_t n = puts(s); return n + write("\n", 1); }
  size_t printf(const char* fmt, ...) __attribute__((format(printf, 2, 3))) {
    char buf[256];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    if (n < 0) return 0;
    size_t len = size_t(n) < sizeof buf - 1 ? size_t(n) : sizeof buf - 1;
    return write(buf, len);
  }
};
}  // namespace nh
#endif

namespace nh {
namespace mercury {

enum class Path : uint8_t { Usb, Tcp };

struct Session {
  Path path = Path::Usb;
  bool authenticated = false;  // USB is physically authorized; TCP only after AUTH
  Reply* out = nullptr;        // console for async results (WP-01 Reply)
};

class MercuryService {
 public:
  static constexpr uint32_t BODY_WAIT_MS = 15000;

  MercuryService(Client& c) : client_(c) {}

  Client& client() { return client_; }

  // Handles "MSG ..." command lines (already length-checked by the line reader).
  // Returns false if the command is not an MSG command.
  bool command(const char* cmd, Session& s, Reply& out, uint32_t now) {
    if (strncmp(cmd, "MSG", 3) || (cmd[3] && cmd[3] != ' ')) return false;
    if (strlen(cmd) > LINE_CAP) { err(out, Err::LINE_TOO_LONG); return true; }
    const char* p = cmd + 3;
    while (*p == ' ') ++p;
    char verb[12] = {0};
    size_t vn = 0;
    while (p[vn] && p[vn] != ' ' && vn < sizeof verb - 1) { char c = p[vn]; verb[vn] = (c >= 'a' && c <= 'z') ? char(c - 32) : c; ++vn; }
    const char* args = p + vn;
    while (*args == ' ') ++args;
    Op op = opFromName(verb, strlen(verb));
    if (op == Op::NONE) { out.line("ERR MSG UNKNOWN SUBCOMMAND"); return true; }
    if (opMutating(op) && !authorized(s)) { err(out, Err::AUTH_REQUIRED); return true; }
    uint8_t argc = countArgsLocal(args);
    switch (op) {
      case Op::CAPS:
        if (argc) { usage(out, op); return true; }
        caps(out, now);
        // Refresh the gateway state in the background; never blocks.
        if (client_.state(now) == GwState::UNREACHABLE || client_.state(now) == GwState::AVAILABLE) {
          uint16_t t; if (client_.submit(Op::CAPS, "", now, t) == Err::OK) remember(t, s, out);
        }
        return true;
      case Op::STATUS:
        if (argc) { usage(out, op); return true; }
        status(out, now);
        return true;
      case Op::OUTBOX:
        if (argc) { usage(out, op); return true; }
        outbox(out);
        return true;
      case Op::INBOX: {
        if (argc > 1) { usage(out, op); return true; }
        uint16_t t;
        Err e = client_.submit(Op::INBOX, "", now, t);
        if (e != Err::OK) { err(out, e); return true; }
        remember(t, s, out);
        out.printf("MSG QUEUED %u INBOX\n", unsigned(t));
        return true;
      }
      case Op::READ:
      case Op::ACK: {
        if (argc != 1 || !nonceValid(args)) { usage(out, op); return true; }
        uint16_t t;
        Err e = client_.submit(op, args, now, t);
        if (e != Err::OK) { err(out, e); return true; }
        remember(t, s, out);
        out.printf("MSG QUEUED %u %s\n", unsigned(t), opName(op));
        return true;
      }
      case Op::SEND: {
        if (argc != 1 || !labelKnown(args, true)) { usage(out, op); return true; }
        // Fail early if the gateway cannot accept anything.
        GwState g = client_.state(now);
        if (g == GwState::UNCONFIGURED) { err(out, Err::UNCONFIGURED); return true; }
        if (g == GwState::NOT_IMPLEMENTED) { err(out, Err::NOT_IMPLEMENTED); return true; }
        if (client_.pending() >= MAX_PENDING) { err(out, Err::QUEUE_FULL); return true; }
        await_ = true; awaitPath_ = s.path; awaitAt_ = now;
        snprintf(awaitTo_, sizeof awaitTo_, "%s", args);
        awaitOut_ = &out;
        out.printf("MSG SEND READY to=%s; send body as @NHM1 <id> <len> frame within %lu s\n", args, (unsigned long)(BODY_WAIT_MS / 1000));
        return true;
      }
      case Op::NONE: break;
    }
    return true;
  }

  bool awaitingBody(Path path, uint32_t now) {
    if (await_ && elapsed(now, awaitAt_, BODY_WAIT_MS)) { await_ = false; if (awaitOut_) awaitOut_->line("ERR MERCURY TIMEOUT waiting for MSG SEND body"); }
    return await_ && awaitPath_ == path;
  }

  // Structured path entry: header line "@NHM1 <id> <len>" plus payload bytes.
  // Handles a body for a pending MSG SEND, or a self-contained request.
  void structured(const char* header, size_t headerLen, const char* payload, size_t payloadLen,
                  Session& s, Reply& out, uint32_t now) {
    FrameHeader h;
    Err e = frameHeaderParse(header, headerLen, h);
    if (e == Err::OK) e = framePayloadCheck(h, payload, payloadLen);
    if (e != Err::OK) { frameErr(out, h.id, e); await_ = false; return; }
    BodyRequest r;
    e = requestParse(payload, payloadLen, r, arena_, sizeof arena_);
    if (e != Err::OK) { frameErr(out, h.id, e); return; }
    bool waiting = awaitingBody(s.path, now);
    if (r.op == Op::SEND) {
      if (!authorized(s)) { frameErr(out, h.id, Err::AUTH_REQUIRED); return; }
      if (waiting && strcmp(r.to, awaitTo_)) { frameErr(out, h.id, Err::BAD_FIELD); await_ = false; return; }
      await_ = false;
      char nonce[NONCE_LEN + 1];
      e = client_.send(r.to, r.text, r.textLen, r.nonce, now, nonce);
      if (e != Err::OK) { frameErr(out, h.id, e); return; }
      frameOk(out, h.id, "SEND", nonce);
      return;
    }
    if (waiting) { frameErr(out, h.id, Err::BAD_FIELD); return; }
    if (opMutating(r.op) && !authorized(s)) { frameErr(out, h.id, Err::AUTH_REQUIRED); return; }
    if (r.op == Op::OUTBOX) { outbox(out); return; }
    uint16_t t;
    e = client_.submit(r.op, r.id, now, t);
    if (e != Err::OK) { frameErr(out, h.id, e); return; }
    remember(t, s, out);
    char body[64];
    snprintf(body, sizeof body, "{\"ok\":true,\"queued\":%u}", unsigned(t));
    frameReply(out, h.id, body);
  }

  // Call from loop(): advances the client and prints finished results.
  void poll(uint32_t now) {
    client_.tick(now);
    for (Client::Result* r = client_.nextResult(); r; r = client_.nextResult()) {
      Reply* out = nullptr;
      for (auto& w : waiters_) if (w.used && w.ticket == r->ticket) { out = w.out; w.used = false; }
      if (out) {
        if (r->err == Err::OK) { out->printf("MSG RESULT %u %s OK\n", unsigned(r->ticket), opName(r->op)); out->write(r->body, r->len); out->line(""); }
        else out->printf("MSG RESULT %u %s ERR MERCURY %s\n", unsigned(r->ticket), opName(r->op), errName(r->err));
      }
      r->ready = false;
    }
    Session dummy;
    (void)awaitingBody(Path::Usb, now);
    (void)dummy;
  }

 private:
  struct Waiter { bool used = false; uint16_t ticket = 0; Reply* out = nullptr; };

  static bool authorized(const Session& s) { return s.path == Path::Usb || s.authenticated; }
  static uint8_t countArgsLocal(const char* s) { uint8_t n = 0; bool in = false; for (; *s; ++s) { if (*s == ' ') in = false; else if (!in) { in = true; ++n; } } return n; }
  static void err(Reply& out, Err e) { out.printf("ERR MERCURY %s\n", errName(e)); }
  static void usage(Reply& out, Op op) {
    switch (op) {
      case Op::READ: out.line("Usage: MSG READ <nonce>"); break;
      case Op::ACK: out.line("Usage: MSG ACK <nonce>"); break;
      case Op::SEND: out.line("Usage: MSG SEND <to>  (to = BRODERICK|ARGUS|JANUS|GH-CP|GEMINI|ALL)"); break;
      default: out.printf("Usage: MSG %s\n", opName(op)); break;
    }
  }
  void remember(uint16_t t, Session&, Reply& out) {
    Waiter* w = nullptr;
    for (auto& x : waiters_) if (!x.used) { w = &x; break; }
    if (!w) w = &waiters_[0];
    w->used = true; w->ticket = t; w->out = &out;
  }
  void caps(Reply& out, uint32_t now) {
    GwState g = client_.state(now);
    out.printf("MERCURY=%s\n", gwStateName(g));
    out.printf("MERCURY_PROTOCOL=NHM/%u ENVELOPE=MERCURY/1\n", unsigned(PROTO_VERSION));
    out.printf("MERCURY_BODY_MAX=%u LINE_MAX=%u OUTSTANDING_MAX=%u PENDING_MAX=%u\n", unsigned(BODY_MAX), unsigned(LINE_CAP), unsigned(MAX_OUTSTANDING), unsigned(MAX_PENDING));
    out.line("MERCURY_READ=CAPS,STATUS,INBOX,OUTBOX,READ");
    out.line("MERCURY_MUTATING=SEND,ACK (authenticated path only)");
    out.printf("MERCURY_GATEWAY_LINK=%s\n", client_.config().enable ? "CONFIGURED_SETTINGS" : "DISABLED");
  }
  void status(Reply& out, uint32_t now) {
    out.printf("MERCURY: %s\n", gwStateName(client_.state(now)));
    out.printf("Outstanding: %u/%u\n", unsigned(client_.outstanding()), unsigned(MAX_OUTSTANDING));
    out.printf("Pending outbound: %u/%u\n", unsigned(client_.pending()), unsigned(MAX_PENDING));
    out.printf("Timeouts: %lu\n", (unsigned long)client_.timeouts());
    out.printf("Rejected: %lu\n", (unsigned long)client_.rejected());
  }
  void outbox(Reply& out) {
    size_t n = client_.outboxCount();
    out.printf("MSG OUTBOX %u\n", unsigned(n));
    char line[128];
    for (size_t i = 0; i < n; ++i) if (client_.outboxLine(i, line, sizeof line)) out.line(line);
  }
  void frameReply(Reply& out, const char* id, const char* body) {
    char buf[BODY_MAX + 64];
    size_t n = frameWrite(id && *id ? id : "0", body, strlen(body), buf, sizeof buf);
    if (n) out.write(buf, n);
  }
  void frameOk(Reply& out, const char* id, const char* op, const char* nonce) {
    char body[128];
    snprintf(body, sizeof body, "{\"ok\":true,\"op\":\"%s\",\"nonce\":\"%s\",\"state\":\"QUEUED\"}", op, nonce);
    frameReply(out, id, body);
  }
  void frameErr(Reply& out, const char* id, Err e) {
    char body[96];
    snprintf(body, sizeof body, "{\"ok\":false,\"err\":\"%s\"}", errName(e));
    frameReply(out, id, body);
  }

  Client& client_;
  Waiter waiters_[MAX_OUTSTANDING + 1]{};
  bool await_ = false;
  Path awaitPath_ = Path::Usb;
  uint32_t awaitAt_ = 0;
  char awaitTo_[LABEL_MAX + 1] = {0};
  Reply* awaitOut_ = nullptr;
  char arena_[BODY_MAX * 2 + 64]{};
};

}  // namespace mercury
}  // namespace nh

#ifdef NH_MERCURY_HAVE_REGISTRY
namespace nh {
namespace mercury {

inline MercuryService* gService = nullptr;
using ClockFn = uint32_t (*)();
inline ClockFn gClock = nullptr;
inline uint32_t gNow() { return gClock ? gClock() : 0; }

inline void msgHandler(CmdContext& ctx) {
  if (!gService) { ctx.out.line("ERR MERCURY NOT_IMPLEMENTED"); return; }
  Session s;
  s.path = ctx.origin == Origin::Usb ? Path::Usb : Path::Tcp;
  s.authenticated = ctx.authenticated;
  // ctx.command is uppercased by the registry; nonces are lowercase hex, so
  // rebuild the line from the canonical verb plus the original-case args.
  char cmd[LINE_CAP + 1];
  size_t verbLen = strlen(ctx.command) - strlen(ctx.args);
  while (verbLen && ctx.command[verbLen - 1] == ' ') --verbLen;
  snprintf(cmd, sizeof cmd, "%.*s%s%s", int(verbLen), ctx.command, ctx.args[0] ? " " : "", ctx.args);
  gService->command(cmd, s, ctx.out, gNow());
}

}  // namespace mercury
}  // namespace nh
#endif

#ifdef NH_MERCURY_HAVE_REGISTRY
namespace nh {
namespace mercury {

// Single registration point for the WP-01 CommandRegistry. Call once during
// setup, before registry.seal(). Returns false if any verb was rejected.
// Mutating verbs carry CMD_MUTATING so the dispatcher itself refuses them on
// an unauthenticated TCP session ("ERR AUTH REQUIRED"); the handlers repeat
// the check so the rule also holds for structured frames and shim callers.
inline bool mercury_register_commands(CommandRegistry& registry, MercuryService& service, ClockFn clock) {
  gService = &service;
  gClock = clock;
  bool ok = true;
  ok &= registry.add({"MSG CAPS", "mercury", "MSG CAPS", msgHandler, CMD_NONE, 0, 0});
  ok &= registry.add({"MSG STATUS", "mercury", "MSG STATUS", msgHandler, CMD_NONE, 0, 0});
  ok &= registry.add({"MSG INBOX", "mercury", "MSG INBOX [n]", msgHandler, CMD_ASYNC, 0, 1});
  ok &= registry.add({"MSG OUTBOX", "mercury", "MSG OUTBOX", msgHandler, CMD_NONE, 0, 0});
  ok &= registry.add({"MSG READ", "mercury", "MSG READ <nonce>", msgHandler, CMD_ASYNC, 1, 1});
  ok &= registry.add({"MSG SEND", "mercury", "MSG SEND <to>", msgHandler, uint8_t(CMD_MUTATING | CMD_ASYNC), 1, 1});
  ok &= registry.add({"MSG ACK", "mercury", "MSG ACK <nonce>", msgHandler, uint8_t(CMD_MUTATING | CMD_ASYNC), 1, 1});
  return ok;
}

}  // namespace mercury
}  // namespace nh
#endif
