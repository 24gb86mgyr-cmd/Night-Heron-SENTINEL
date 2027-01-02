#pragma once
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include "Protocol.h"

// R09.2: NH-MESH / Reticulum read-only diagnostic adapter (host-testable).
//
// Commands (read-only, never transmit, never change mesh state):
//   MESH STATUS        stack state, identity presence, counters
//   MESH INTERFACES    configured interfaces and their state
//   MESH PEERS         known peers (if the port exposes them)
//   MESH PATHS         known paths (if the port exposes them)
//
// The CentinelV8 baseline (702fb5d) contains no NH-MESH/Reticulum port, so the
// default backend is NullMeshBackend and every MESH command answers
// "MESH <X>=NOT_IMPLEMENTED". A real port supplies a MeshBackend; the command
// formatting and bounds are tested here against synthetic fixtures.
//
// Output is bounded: at most MAX_ROWS rows per listing, each row truncated to
// ROW_CAP bytes. Backends must be non-blocking (read cached state only).

namespace nh {
namespace mesh {

enum class MeshState : uint8_t { NotImplemented, Unconfigured, Unreachable, Available };

inline const char* meshStateName(MeshState s) {
  switch (s) {
    case MeshState::NotImplemented: return "NOT_IMPLEMENTED";
    case MeshState::Unconfigured: return "UNCONFIGURED";
    case MeshState::Unreachable: return "UNREACHABLE";
    case MeshState::Available: return "AVAILABLE";
  }
  return "NOT_IMPLEMENTED";
}

class MeshBackend {
 public:
  virtual ~MeshBackend() {}
  virtual MeshState state() const = 0;
  virtual bool hasPeers() const { return false; }
  virtual bool hasPaths() const { return false; }
  // Write a one-line summary into out. Return false if unsupported.
  virtual bool status(char* out, size_t cap) const { (void)out; (void)cap; return false; }
  virtual size_t interfaceCount() const { return 0; }
  virtual bool interfaceRow(size_t i, char* out, size_t cap) const { (void)i; (void)out; (void)cap; return false; }
  virtual size_t peerCount() const { return 0; }
  virtual bool peerRow(size_t i, char* out, size_t cap) const { (void)i; (void)out; (void)cap; return false; }
  virtual size_t pathCount() const { return 0; }
  virtual bool pathRow(size_t i, char* out, size_t cap) const { (void)i; (void)out; (void)cap; return false; }
};

class NullMeshBackend : public MeshBackend {
 public:
  MeshState state() const override { return MeshState::NotImplemented; }
};

// Minimal output sink so this header does not depend on WP-01 Reply.
class MeshOut {
 public:
  virtual ~MeshOut() {}
  virtual void line(const char* s) = 0;
};

class MeshDiagnostics {
 public:
  static constexpr size_t MAX_ROWS = 16;
  static constexpr size_t ROW_CAP = 120;

  explicit MeshDiagnostics(const MeshBackend& b) : b_(b) {}
  const MeshBackend& backend() const { return b_; }

  // Returns false if cmd is not a MESH command.
  bool command(const char* cmd, MeshOut& out) const {
    if (strncasecmp(cmd, "MESH", 4) || (cmd[4] && cmd[4] != ' ')) return false;
    if (strlen(cmd) > LINE_CAP) { out.line("ERR COMMAND TOO LONG"); return true; }
    char sub[16] = {0};
    const char* p = cmd + 4;
    while (*p == ' ') ++p;
    size_t n = 0;
    while (p[n] && p[n] != ' ' && n < sizeof sub - 1) { char c = p[n]; sub[n] = (c >= 'a' && c <= 'z') ? char(c - 32) : c; ++n; }
    const char* rest = p + n;
    while (*rest == ' ') ++rest;
    if (*rest) { out.line("Usage: MESH STATUS|INTERFACES|PEERS|PATHS"); return true; }
    MeshState st = b_.state();
    if (!strcmp(sub, "STATUS")) {
      char buf[ROW_CAP];
      if (st == MeshState::NotImplemented || !b_.status(buf, sizeof buf)) { out.line("MESH STATUS=NOT_IMPLEMENTED"); return true; }
      char l[ROW_CAP + 32];
      snprintf(l, sizeof l, "MESH STATUS=%s %s", meshStateName(st), buf);
      out.line(l);
      return true;
    }
    if (!strcmp(sub, "INTERFACES")) { list(out, "INTERFACES", st, b_.interfaceCount(), 0); return true; }
    if (!strcmp(sub, "PEERS")) { list(out, "PEERS", b_.hasPeers() ? st : MeshState::NotImplemented, b_.peerCount(), 1); return true; }
    if (!strcmp(sub, "PATHS")) { list(out, "PATHS", b_.hasPaths() ? st : MeshState::NotImplemented, b_.pathCount(), 2); return true; }
    out.line("Usage: MESH STATUS|INTERFACES|PEERS|PATHS");
    return true;
  }

 private:
  void list(MeshOut& out, const char* what, MeshState st, size_t count, int kind) const {
    char l[ROW_CAP + 40];
    if (st == MeshState::NotImplemented) { snprintf(l, sizeof l, "MESH %s=NOT_IMPLEMENTED", what); out.line(l); return; }
    size_t shown = count < MAX_ROWS ? count : MAX_ROWS;
    snprintf(l, sizeof l, "MESH %s=%s count=%u shown=%u", what, meshStateName(st), unsigned(count), unsigned(shown));
    out.line(l);
    for (size_t i = 0; i < shown; ++i) {
      char row[ROW_CAP];
      row[0] = 0;
      bool ok = kind == 0 ? b_.interfaceRow(i, row, sizeof row) : kind == 1 ? b_.peerRow(i, row, sizeof row) : b_.pathRow(i, row, sizeof row);
      if (!ok) { snprintf(l, sizeof l, "  [%u] UNAVAILABLE", unsigned(i)); out.line(l); continue; }
      row[ROW_CAP - 1] = 0;
      for (char* q = row; *q; ++q) if ((unsigned char)*q < 0x20 || (unsigned char)*q > 0x7E) *q = '?';  // never echo control bytes
      snprintf(l, sizeof l, "  %s", row);
      out.line(l);
    }
    if (count > shown) { snprintf(l, sizeof l, "  ... %u more (row cap %u)", unsigned(count - shown), unsigned(MAX_ROWS)); out.line(l); }
  }
  const MeshBackend& b_;
};

}  // namespace mesh
}  // namespace nh
