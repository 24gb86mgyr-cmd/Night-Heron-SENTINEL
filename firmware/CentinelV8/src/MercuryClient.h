#pragma once
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "MercuryProtocol.h"
#include "MercuryConfig.h"

// R09 WP-08: MERCURY client state machine.
//
// Non-blocking: every call returns immediately; tick() performs a bounded
// amount of work and never waits on the network. All storage is fixed size
// (no heap allocation after construction).
//
//   outstanding  requests handed to the transport and awaiting a reply: max 2
//                (reads and gateway checks; sends in flight count too)
//   pending      outbound MSG SEND entries not yet confirmed: max 8
//
// Overflow is rejected, never dropped silently: a 3rd concurrent request gets
// BUSY, a 9th pending send gets QUEUE_FULL.
//
// Sends keep their nonce across retries (MERCURY rule) and are retried at most
// twice on timeout/unreachable, then marked FAILED.
//
// Truthful gateway state (CAPS):
//   UNCONFIGURED     adapter disabled or gateway settings incomplete
//   NOT_IMPLEMENTED  configured, but this build has no gateway transport
//   AUTH_REQUIRED    gateway settings lack a valid token, or the gateway
//                    rejected our credentials on the last exchange
//   AVAILABLE        only after a gateway CAPS/STATUS exchange succeeded
//                    within the freshness window
//   UNREACHABLE      configured, transport present, but no fresh success
//                    (never checked, timed out, connect failed, stale)

namespace nh {
namespace mercury {

enum class Link : uint8_t { IDLE, PENDING, DONE, FAILED, AUTH_REJECTED, UNSUPPORTED };

// Non-blocking transport. start() must not block; poll() returns PENDING until
// the exchange finishes. Response bytes are the gateway reply payload (JSON).
class Transport {
 public:
  virtual ~Transport() {}
  virtual bool implemented() const { return true; }
  virtual bool start(Op op, const char* payload, size_t len, uint32_t now) = 0;
  virtual Link poll(uint32_t now, const char*& resp, size_t& len) = 0;
  virtual void close() = 0;
};

// Default transport: no gateway link in this build. Reports UNSUPPORTED so
// CAPS says NOT_IMPLEMENTED instead of pretending the gateway is reachable.
class NullTransport : public Transport {
 public:
  bool implemented() const override { return false; }
  bool start(Op, const char*, size_t, uint32_t) override { return false; }
  Link poll(uint32_t, const char*&, size_t&) override { return Link::UNSUPPORTED; }
  void close() override {}
};

enum class GwState : uint8_t { UNCONFIGURED, UNREACHABLE, AUTH_REQUIRED, AVAILABLE, NOT_IMPLEMENTED };

inline const char* gwStateName(GwState s) {
  switch (s) {
    case GwState::UNCONFIGURED: return "UNCONFIGURED";
    case GwState::UNREACHABLE: return "UNREACHABLE";
    case GwState::AUTH_REQUIRED: return "AUTH_REQUIRED";
    case GwState::AVAILABLE: return "AVAILABLE";
    case GwState::NOT_IMPLEMENTED: return "NOT_IMPLEMENTED";
  }
  return "UNREACHABLE";
}

enum class SendState : uint8_t { EMPTY, QUEUED, SENDING, SENT, FAILED };
inline const char* sendStateName(SendState s) {
  switch (s) {
    case SendState::QUEUED: return "QUEUED";
    case SendState::SENDING: return "SENDING";
    case SendState::SENT: return "SENT";
    case SendState::FAILED: return "FAILED";
    case SendState::EMPTY: break;
  }
  return "EMPTY";
}

using NonceFn = void (*)(char out[NONCE_LEN + 1]);

constexpr size_t MAX_OUTSTANDING = 2;
constexpr size_t MAX_PENDING = 8;
constexpr size_t RESULT_CAP = 1280;
constexpr uint32_t FRESH_MS = 60000;
constexpr uint8_t SEND_TRIES = 3;

class Client {
 public:
  struct Result {
    bool ready = false;
    uint16_t ticket = 0;
    Op op = Op::NONE;
    Err err = Err::OK;
    char body[RESULT_CAP] = {0};
    size_t len = 0;
  };

  Client(Transport& t, const GatewayConfig& cfg, NonceFn nonce) : t_(t), cfg_(cfg), nonce_(nonce) {}

  GwState state(uint32_t now) const {
    if (!cfg_.enable || !cfg_.hostValid() || !cfg_.agentValid()) return GwState::UNCONFIGURED;
    if (!GatewayConfig::tokenOk(cfg_.token)) return GwState::AUTH_REQUIRED;
    if (!t_.implemented()) return GwState::NOT_IMPLEMENTED;
    if (authRejected_) return GwState::AUTH_REQUIRED;
    if (lastOk_ && !elapsedMs(now, lastOkAt_, FRESH_MS)) return GwState::AVAILABLE;
    return GwState::UNREACHABLE;
  }

  size_t outstanding() const { return outstanding_; }
  size_t pending() const {
    size_t n = 0;
    for (const auto& s : sends_) if (s.state == SendState::QUEUED || s.state == SendState::SENDING) ++n;
    return n;
  }
  size_t outboxCount() const { size_t n = 0; for (const auto& s : sends_) if (s.state != SendState::EMPTY) ++n; return n; }
  uint32_t timeouts() const { return timeouts_; }
  uint32_t rejected() const { return rejected_; }
  const GatewayConfig& config() const { return cfg_; }

  // Queues a read-only gateway request (CAPS probe, STATUS, INBOX, READ) or a
  // mutating ACK. Returns Err::OK and a ticket, or the rejection reason.
  Err submit(Op op, const char* id, uint32_t now, uint16_t& ticket) {
    if (op == Op::SEND || op == Op::NONE) return Err::BAD_ARGS;
    Err gate = gateFor(op, now);
    if (gate != Err::OK) return gate;
    if (outstanding_ >= MAX_OUTSTANDING) { ++rejected_; return Err::BUSY; }
    Slot* s = freeSlot();
    if (!s) { ++rejected_; return Err::BUSY; }
    s->used = true; s->op = op; s->started = false; s->queuedAt = now;
    snprintf(s->id, sizeof s->id, "%s", id ? id : "");
    s->ticket = nextTicket();
    ticket = s->ticket;
    ++outstanding_;
    return Err::OK;
  }

  // Queues an outbound message. nonce may be "" to generate one; retries keep it.
  Err send(const char* to, const char* text, size_t textLen, const char* nonce, uint32_t now, char nonceOut[NONCE_LEN + 1]) {
    Err gate = gateFor(Op::SEND, now);
    if (gate != Err::OK) return gate;
    if (!labelKnown(to, true)) return Err::BAD_FIELD;
    Err why;
    if (!textValid(text, textLen, why)) return why;
    if (nonce && *nonce && !nonceValid(nonce)) return Err::BAD_FIELD;
    if (pending() >= MAX_PENDING) { ++rejected_; return Err::QUEUE_FULL; }
    Send* s = nullptr;
    for (auto& x : sends_) if (x.state == SendState::EMPTY) { s = &x; break; }
    if (!s) {  // outbox history full: recycle the oldest finished entry
      for (auto& x : sends_) if (x.state == SendState::SENT || x.state == SendState::FAILED) { if (!s || int32_t(x.seq - s->seq) < 0) s = &x; }
    }
    if (!s) { ++rejected_; return Err::QUEUE_FULL; }
    *s = Send{};
    s->state = SendState::QUEUED; s->seq = ++seq_; s->queuedAt = now;
    snprintf(s->to, sizeof s->to, "%s", to);
    memcpy(s->text, text, textLen); s->text[textLen] = 0; s->textLen = textLen;
    if (nonce && *nonce) snprintf(s->nonce, sizeof s->nonce, "%s", nonce);
    else nonce_(s->nonce);
    strcpy(nonceOut, s->nonce);
    return Err::OK;
  }

  // Local outbox listing (no gateway call).
  size_t outboxLine(size_t i, char* out, size_t cap) const {
    size_t k = 0;
    for (const auto& s : sends_) {
      if (s.state == SendState::EMPTY) continue;
      if (k++ != i) continue;
      int n = snprintf(out, cap, "OUT %s to=%s state=%s tries=%u", s.nonce, s.to, sendStateName(s.state), unsigned(s.tries));
      return n < 0 ? 0 : size_t(n);
    }
    return 0;
  }

  // Oldest finished result for a ticket; caller copies then releaseResult().
  Result* result(uint16_t ticket) { for (auto& r : results_) if (r.ready && r.ticket == ticket) return &r; return nullptr; }
  Result* nextResult() { for (auto& r : results_) if (r.ready) return &r; return nullptr; }

  void tick(uint32_t now) {
    // 1. Progress the in-flight exchange.
    if (active_) {
      const char* resp = nullptr; size_t rlen = 0;
      Link l = t_.poll(now, resp, rlen);
      bool timeout = elapsedMs(now, activeAt_, cfg_.timeoutMs);
      if (l == Link::PENDING && !timeout) return;
      t_.close();
      finish(l, timeout && l == Link::PENDING, resp, rlen, now);
      active_ = nullptr;
      return;  // one completion per tick keeps work bounded
    }
    // 2. Start the next request: queued requests first, then outbound sends.
    for (auto& s : slots_) {
      if (s.used && !s.started) { startSlot(s, now); return; }
    }
    if (outstanding_ < MAX_OUTSTANDING) {
      Send* best = nullptr;
      for (auto& s : sends_) if (s.state == SendState::QUEUED && (!best || int32_t(s.seq - best->seq) < 0)) best = &s;
      if (best && gateFor(Op::SEND, now) == Err::OK) startSend(*best, now);
      else if (best) { best->state = SendState::FAILED; }
    }
  }

 private:
  struct Slot { bool used = false, started = false; Op op = Op::NONE; uint16_t ticket = 0; uint32_t queuedAt = 0; char id[NONCE_LEN + 1] = {0}; };
  struct Send {
    SendState state = SendState::EMPTY; uint8_t tries = 0; uint32_t seq = 0, queuedAt = 0;
    char to[LABEL_MAX + 1] = {0}; char nonce[NONCE_LEN + 1] = {0};
    char text[TEXT_MAX + 1] = {0}; size_t textLen = 0;
  };

  static bool elapsedMs(uint32_t now, uint32_t then, uint32_t ms) { return uint32_t(now - then) >= ms; }
  uint16_t nextTicket() { if (++ticket_ == 0) ++ticket_; return ticket_; }
  Slot* freeSlot() { for (auto& s : slots_) if (!s.used) return &s; return nullptr; }

  Err gateFor(Op, uint32_t now) const {
    GwState g = state(now);
    switch (g) {
      case GwState::UNCONFIGURED: return Err::UNCONFIGURED;
      case GwState::NOT_IMPLEMENTED: return Err::NOT_IMPLEMENTED;
      case GwState::AUTH_REQUIRED: return cfg_.enable && GatewayConfig::tokenOk(cfg_.token) ? Err::AUTH_REQUIRED : Err::AUTH_REQUIRED;
      default: return Err::OK;  // AVAILABLE or UNREACHABLE: attempt, result decides
    }
  }

  void startSlot(Slot& s, uint32_t now) {
    char payload[160];
    int n;
    if ((s.op == Op::READ || s.op == Op::ACK)) n = snprintf(payload, sizeof payload, "{\"v\":1,\"op\":\"%s\",\"id\":\"%s\"}", opName(s.op), s.id);
    else n = snprintf(payload, sizeof payload, "{\"v\":1,\"op\":\"%s\"}", opName(s.op));
    s.started = true;
    if (n < 0 || !t_.start(s.op, payload, size_t(n), now)) { complete(s, Err::UNREACHABLE, nullptr, 0, now); return; }
    active_ = &s; activeSend_ = nullptr; activeAt_ = now;
  }

  void startSend(Send& s, uint32_t now) {
    Envelope e{};
    snprintf(e.from, sizeof e.from, "%s", cfg_.agent);
    snprintf(e.to, sizeof e.to, "%s", s.to);
    snprintf(e.nonce, sizeof e.nonce, "%s", s.nonce);
    memcpy(e.text, s.text, s.textLen + 1); e.textLen = s.textLen;
    char env[ENVELOPE_CAP]; size_t elen = 0;
    char payload[ENVELOPE_CAP + 64]; size_t plen = 0;
    s.state = SendState::SENDING; ++s.tries;
    if (envelopeEncode(e, env, sizeof env, elen) != Err::OK) { s.state = SendState::FAILED; return; }
    // Gateway SEND payload: {"v":1,"op":"SEND","envelope":"MERCURY/1 {...}"}
    auto lit = [&](const char* x) { size_t n = strlen(x); memcpy(payload + plen, x, n); plen += n; };
    lit("{\"v\":1,\"op\":\"SEND\",\"envelope\":");
    if (!jsonQuote(env, elen, payload, sizeof payload, plen)) { s.state = SendState::FAILED; return; }
    lit("}");
    payload[plen] = 0;
    ++outstanding_;
    if (!t_.start(Op::SEND, payload, plen, now)) { --outstanding_; sendFailed(s); return; }
    activeSend_ = &s; active_ = reinterpret_cast<Slot*>(&s); activeAt_ = now; activeIsSend_ = true;
  }

  void sendFailed(Send& s) {
    if (s.tries < SEND_TRIES) s.state = SendState::QUEUED;
    else s.state = SendState::FAILED;
  }

  void complete(Slot& s, Err e, const char* resp, size_t rlen, uint32_t) {
    Result* r = nullptr;
    for (auto& x : results_) if (!x.ready) { r = &x; break; }
    if (!r) r = &results_[0];  // overwrite oldest slot deterministically
    r->ready = true; r->ticket = s.ticket; r->op = s.op; r->err = e;
    r->len = 0;
    if (resp && e == Err::OK) { r->len = rlen < RESULT_CAP - 1 ? rlen : RESULT_CAP - 1; memcpy(r->body, resp, r->len); }
    r->body[r->len] = 0;
    s.used = false;
    if (outstanding_) --outstanding_;
  }

  void finish(Link l, bool timedOut, const char* resp, size_t rlen, uint32_t now) {
    Err e = Err::OK;
    if (timedOut) { e = Err::TIMEOUT; ++timeouts_; }
    else if (l == Link::FAILED) e = Err::UNREACHABLE;
    else if (l == Link::AUTH_REJECTED) e = Err::AUTH_REQUIRED;
    else if (l == Link::UNSUPPORTED) e = Err::NOT_IMPLEMENTED;
    else if (l != Link::DONE) e = Err::GATEWAY_ERROR;
    if (e == Err::OK) {
      if (!resp || rlen > BODY_MAX) e = Err::TOO_LARGE;
      else if (!utf8Valid(resp, rlen)) e = Err::BAD_UTF8;
    }
    if (l == Link::AUTH_REJECTED) authRejected_ = true;
    if (e == Err::OK) { lastOk_ = true; lastOkAt_ = now; authRejected_ = false; }
    else if (e == Err::TIMEOUT || e == Err::UNREACHABLE) lastOk_ = false;

    if (activeIsSend_) {
      Send& s = *activeSend_;
      if (outstanding_) --outstanding_;
      if (e == Err::OK) s.state = SendState::SENT;
      else if (e == Err::AUTH_REQUIRED || e == Err::NOT_IMPLEMENTED) s.state = SendState::FAILED;
      else sendFailed(s);
      activeIsSend_ = false; activeSend_ = nullptr;
      return;
    }
    complete(*active_, e, resp, rlen, now);
  }

  Transport& t_;
  GatewayConfig cfg_;
  NonceFn nonce_;
  Slot slots_[MAX_OUTSTANDING]{};
  Send sends_[MAX_PENDING]{};
  Result results_[MAX_OUTSTANDING + 1]{};
  size_t outstanding_ = 0;
  Slot* active_ = nullptr;
  Send* activeSend_ = nullptr;
  bool activeIsSend_ = false;
  uint32_t activeAt_ = 0;
  uint16_t ticket_ = 0;
  uint32_t seq_ = 0, timeouts_ = 0, rejected_ = 0;
  bool lastOk_ = false, authRejected_ = false;
  uint32_t lastOkAt_ = 0;
};

}  // namespace mercury
}  // namespace nh
