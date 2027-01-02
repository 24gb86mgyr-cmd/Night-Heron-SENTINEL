#pragma once
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "Protocol.h"

// R09 WP-01 modular command dispatcher: the single authoritative command path
// for USB serial and TCP/2323. Modules register commands here; nothing else
// parses or dispatches command text.
//
// Registration API (for other work packages, e.g. WP-08 MERCURY):
//
//   bool nh::CommandRegistry::add(const nh::CommandSpec& spec);
//
//   struct nh::CommandSpec {
//     const char* name;    // canonical UPPERCASE verb, e.g. "MSG SEND"; matched
//                          // case-insensitively, longest registered name wins
//     const char* module;  // owner label for COMMANDS / diagnostics
//     const char* usage;   // optional one-line usage, shown on bad argument count
//     nh::CmdHandler handler;          // void (*)(nh::CmdContext&)
//     uint8_t flags;       // nh::CMD_MUTATING | CMD_USB_ONLY | CMD_ASYNC | CMD_HIDDEN
//     uint8_t minArgs, maxArgs;        // argument count bounds (space separated)
//   };
//
//   * Input lines are limited to nh::LINE_CAP = 127 characters (Protocol.h);
//     longer or non-printable lines are rejected before dispatch.
//   * CMD_MUTATING marks a command that changes state. Over TCP it runs only on
//     a token-authenticated connection; otherwise the reply is
//     "ERR AUTH REQUIRED". USB serial is treated as physically authorized.
//   * CMD_ASYNC handlers start a bounded job through ctx.defer() and return;
//     the dispatcher finishes the response (and the @C5 END marker) when the
//     job completes or times out. The loop task is never blocked by a handler.
//   * add() returns false for duplicates, bad names, a full table, or after
//     the registry is sealed (seal() is called once setup registration ends).

namespace nh {

class Reply {
 public:
  virtual ~Reply() {}
  virtual size_t write(const char* data, size_t n) = 0;
  size_t puts(const char* s) { return write(s, strlen(s)); }
  size_t line(const char* s) { size_t n = puts(s); return n + write("\n", 1); }
  size_t println(const char* s) { return line(s); }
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

// Fixed-capacity reply buffer with a byte cap. Overflow sets truncated and
// drops the rest; the dispatcher appends a truncation notice.
class BufferReply : public Reply {
 public:
  BufferReply(char* buf, size_t cap) : buf_(buf), cap_(cap) { buf_[0] = 0; }
  size_t write(const char* data, size_t n) override {
    size_t room = cap_ - 1 - len_;
    if (n > room) { n = room; truncated = true; }
    memcpy(buf_ + len_, data, n);
    len_ += n;
    buf_[len_] = 0;
    return n;
  }
  const char* data() const { return buf_; }
  size_t size() const { return len_; }
  void clear() { len_ = 0; truncated = false; buf_[0] = 0; }
  bool truncated = false;

 private:
  char* buf_;
  size_t cap_, len_ = 0;
};

enum CmdFlags : uint8_t {
  CMD_NONE = 0,
  CMD_MUTATING = 1 << 0,
  CMD_USB_ONLY = 1 << 1,
  CMD_ASYNC = 1 << 2,
  CMD_HIDDEN = 1 << 3,
};

enum class Origin : uint8_t { Usb, Tcp };
enum class Job : uint8_t { None, WifiScan24, WifiScan5, Dns };

// Copy of args with trailing spaces/tabs removed (bounded).
inline const char* trimArgs(const char* args, char* buf, size_t cap) {
  snprintf(buf, cap, "%s", args ? args : "");
  size_t n = strlen(buf);
  while (n && (buf[n - 1] == ' ' || buf[n - 1] == '\t')) buf[--n] = 0;
  return buf;
}

struct CmdContext {
  Reply& out;
  Origin origin;
  bool authenticated;   // USB, or TCP session that passed AUTH
  const char* command;  // canonical full command
  const char* args;     // text after the matched name, original case, trimmed
  uint8_t argc;
  Job deferJob = Job::None;
  char deferArg[96] = {0};
  bool closeSession = false;
  void defer(Job j, const char* arg = "") {
    deferJob = j;
    snprintf(deferArg, sizeof deferArg, "%s", arg ? arg : "");
  }
};

using CmdHandler = void (*)(CmdContext&);

struct CommandSpec {
  const char* name;
  const char* module;
  const char* usage;
  CmdHandler handler;
  uint8_t flags;
  uint8_t minArgs;
  uint8_t maxArgs;
};

constexpr size_t REGISTRY_CAP = 72;

// Uppercase ASCII and collapse runs of spaces/tabs; trims both ends.
inline void canonical(const char* in, char* out, size_t cap) {
  size_t w = 0;
  bool space = true;
  for (; *in && w + 1 < cap; ++in) {
    char c = *in;
    if (c == ' ' || c == '\t') { if (!space) out[w++] = ' '; space = true; continue; }
    space = false;
    out[w++] = (c >= 'a' && c <= 'z') ? char(c - 'a' + 'A') : c;
  }
  if (w && out[w - 1] == ' ') --w;
  out[w] = 0;
}

inline uint8_t countArgs(const char* s) {
  uint8_t n = 0;
  bool in = false;
  for (; *s; ++s) {
    if (*s == ' ' || *s == '\t') in = false;
    else if (!in) { in = true; if (n < 255) ++n; }
  }
  return n;
}


// ---- CAPS provider hook -------------------------------------------------
// Other work packages (unified CAPS, BLE recovery, NH-MESH/Reticulum, Mercury)
// report their capability state here instead of editing the CAPS handler.
//
//   bool nh::CommandRegistry::addCapsProvider(const char* name, nh::CapsProvider fn);
//   using nh::CapsProvider = nh::CapState (*)();
//   enum class nh::CapState { Available, Unconfigured, Unreachable, AuthRequired, NotImplemented };
//
// CAPS prints one "NAME=STATE" line per provider, in registration order.
// Providers must be fast and non-blocking (no radio, network or flash I/O).
enum class CapState : uint8_t { Available, Unconfigured, Unreachable, AuthRequired, NotImplemented };
inline const char* capStateName(CapState s) {
  switch (s) {
    case CapState::Available: return "AVAILABLE";
    case CapState::Unconfigured: return "UNCONFIGURED";
    case CapState::Unreachable: return "UNREACHABLE";
    case CapState::AuthRequired: return "AUTH_REQUIRED";
    default: return "NOT_IMPLEMENTED";
  }
}
using CapsProvider = CapState (*)();
struct CapsEntry { const char* name; CapsProvider fn; };
constexpr size_t CAPS_CAP = 16;

class CommandRegistry {
 public:
  bool add(const CommandSpec& s) {
    if (sealed_ || !s.name || !*s.name || !s.handler || count_ >= REGISTRY_CAP) return false;
    if (strlen(s.name) > 40 || s.minArgs > s.maxArgs) return false;
    for (const char* p = s.name; *p; ++p)
      if (!((*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') || *p == ' ' || *p == '-' || *p == '_')) return false;
    if (find(s.name)) return false;
    specs_[count_++] = s;
    return true;
  }
  bool addCapsProvider(const char* name, CapsProvider fn) {
    if (sealed_ || !name || !*name || !fn || capsCount_ >= CAPS_CAP) return false;
    for (size_t i = 0; i < capsCount_; ++i) if (!strcmp(caps_[i].name, name)) return false;
    caps_[capsCount_++] = {name, fn};
    return true;
  }
  size_t capsCount() const { return capsCount_; }
  void writeCaps(Reply& out) const {
    for (size_t i = 0; i < capsCount_; ++i) out.printf("%s=%s\n", caps_[i].name, capStateName(caps_[i].fn()));
  }
  void seal() { sealed_ = true; }
  bool sealed() const { return sealed_; }
  size_t size() const { return count_; }
  const CommandSpec& at(size_t i) const { return specs_[i]; }

  const CommandSpec* find(const char* name) const {
    for (size_t i = 0; i < count_; ++i) if (!strcmp(specs_[i].name, name)) return &specs_[i];
    return nullptr;
  }

  // Longest registered name that equals cmd or is a prefix followed by a space.
  const CommandSpec* match(const char* cmd, const char** argsOut) const {
    const CommandSpec* best = nullptr;
    size_t bestLen = 0;
    for (size_t i = 0; i < count_; ++i) {
      size_t n = strlen(specs_[i].name);
      if (strncmp(cmd, specs_[i].name, n)) continue;
      if (cmd[n] != 0 && cmd[n] != ' ') continue;
      if (!best || n > bestLen) { best = &specs_[i]; bestLen = n; }
    }
    if (best && argsOut) {
      const char* a = cmd + bestLen;
      while (*a == ' ') ++a;
      *argsOut = a;
    }
    return best;
  }

 private:
  CommandSpec specs_[REGISTRY_CAP]{};
  size_t count_ = 0;
  bool sealed_ = false;
  CapsEntry caps_[CAPS_CAP]{};
  size_t capsCount_ = 0;
};

enum class DispatchResult : uint8_t { Done, Deferred, Close };

class Dispatcher {
 public:
  explicit Dispatcher(CommandRegistry& reg) : reg_(reg) {}

  DispatchResult run(const char* rawCommand, Origin origin, bool authenticated, Reply& out, Job& job, char* jobArg, size_t jobArgCap) {
    job = Job::None;
    char cmd[LINE_CAP + 1];
    if (strlen(rawCommand) > LINE_CAP) { out.line("ERR COMMAND TOO LONG"); return DispatchResult::Done; }
    canonical(rawCommand, cmd, sizeof cmd);
    if (!*cmd) { out.line("ERR EMPTY COMMAND"); return DispatchResult::Done; }
    const char* args = "";
    const CommandSpec* s = reg_.match(cmd, &args);
    if (!s) { out.line("ERR UNKNOWN OR UNAVAILABLE COMMAND"); return DispatchResult::Done; }
    if ((s->flags & CMD_USB_ONLY) && origin != Origin::Usb) { out.line("ERR USB CONSOLE ONLY"); return DispatchResult::Done; }
    if ((s->flags & CMD_MUTATING) && origin == Origin::Tcp && !authenticated) { out.line("ERR AUTH REQUIRED"); return DispatchResult::Done; }
    uint8_t argc = countArgs(args);
    if (argc < s->minArgs || argc > s->maxArgs) {
      if (s->usage) out.printf("Usage: %s\n", s->usage);
      else out.line("ERR INVALID ARGUMENTS");
      return DispatchResult::Done;
    }
    const char* origArgs = originalArgs(rawCommand, countArgs(cmd) - argc);
    char trimmed[LINE_CAP + 1];
    origArgs = trimArgs(origArgs, trimmed, sizeof trimmed);
    CmdContext ctx{out, origin, authenticated, cmd, origArgs, argc};
    s->handler(ctx);
    if (ctx.deferJob != Job::None) {
      job = ctx.deferJob;
      snprintf(jobArg, jobArgCap, "%s", ctx.deferArg);
      return DispatchResult::Deferred;
    }
    return ctx.closeSession ? DispatchResult::Close : DispatchResult::Done;
  }

 private:
  // Skip the first skip whitespace-separated tokens of raw, return remainder trimmed.
  static const char* originalArgs(const char* raw, uint8_t skip) {
    const char* p = raw;
    for (uint8_t i = 0; i < skip; ++i) {
      while (*p == ' ' || *p == '\t') ++p;
      while (*p && *p != ' ' && *p != '\t') ++p;
    }
    while (*p == ' ' || *p == '\t') ++p;
    return p;
  }
  CommandRegistry& reg_;
};

}  // namespace nh
