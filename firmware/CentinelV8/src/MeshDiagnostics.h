#pragma once
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include "Protocol.h"

// R09.3: NH-MESH / Reticulum read-only diagnostic adapter (host-testable).
//
// Verbs match the operator work on the ADV/P4 side:
//   MESH RNS CAPS          which Reticulum diagnostics this build can answer
//   MESH RNS STATUS        stack state, identity presence, counters
//   MESH RNS ANNOUNCES     recently heard announces
//   MESH RNS PATHS         known paths
//   MESH RNS INTERFACES    configured interfaces and their state
//
// All verbs are read-only: they never transmit, announce, or change mesh state.
//
// Result vocabulary (kept distinct):
//   UNSUPPORTED   this build/port does not implement the diagnostic at all
//                 (no NH-MESH/Reticulum port linked, or the port does not
//                 expose that table)
//   UNAVAILABLE   the diagnostic is implemented, but its data cannot be read
//                 right now (stack down, not configured, cache not ready)
//   AVAILABLE / UNCONFIGURED / UNREACHABLE   normal state of an implemented,
//                 readable diagnostic
//
// The CentinelV8 baseline contains no NH-MESH/Reticulum port, so the default
// backend is NullMeshBackend and every MESH RNS verb answers UNSUPPORTED.
//
// Output is bounded: at most MAX_ROWS rows per listing, each row limited to
// ROW_CAP bytes, control bytes replaced. Backends must be non-blocking.

namespace nh {
namespace mesh {

enum class MeshState : uint8_t { Unsupported, Unconfigured, Unreachable, Available };

inline const char* meshStateName(MeshState s) {
  switch (s) {
    case MeshState::Unsupported: return "UNSUPPORTED";
    case MeshState::Unconfigured: return "UNCONFIGURED";
    case MeshState::Unreachable: return "UNREACHABLE";
    case MeshState::Available: return "AVAILABLE";
  }
  return "UNSUPPORTED";
}

enum class Diag : uint8_t { Status, Announces, Paths, Interfaces };

class MeshBackend {
 public:
  virtual ~MeshBackend() {}
  virtual MeshState state() const = 0;
  // Does the port implement this diagnostic at all?
  virtual bool supports(Diag d) const { (void)d; return false; }
  // Is its data readable right now? Only consulted when supports() is true.
  virtual bool readable(Diag d) const { (void)d; return true; }
  virtual bool status(char* out, size_t cap) const { (void)out; (void)cap; return false; }
  virtual size_t count(Diag d) const { (void)d; return 0; }
  virtual bool row(Diag d, size_t i, char* out, size_t cap) const { (void)d; (void)i; (void)out; (void)cap; return false; }
};

class NullMeshBackend : public MeshBackend {
 public:
  MeshState state() const override { return MeshState::Unsupported; }
};

class MeshOut {
 public:
  virtual ~MeshOut() {}
  virtual void line(const char* s) = 0;
};

class MeshDiagnostics {
 public:
  static constexpr size_t MAX_ROWS = 16;
  static constexpr size_t ROW_CAP = 120;
  static constexpr const char* USAGE = "Usage: MESH RNS CAPS|STATUS|ANNOUNCES|PATHS|INTERFACES";

  explicit MeshDiagnostics(const MeshBackend& b) : b_(b) {}
  const MeshBackend& backend() const { return b_; }

  // Result word for one diagnostic.
  const char* result(Diag d) const {
    if (b_.state() == MeshState::Unsupported || !b_.supports(d)) return "UNSUPPORTED";
    if (!b_.readable(d)) return "UNAVAILABLE";
    return meshStateName(b_.state());
  }

  // Returns false if cmd is not a MESH command.
  bool command(const char* cmd, MeshOut& out) const {
    if (strncasecmp(cmd, "MESH", 4) || (cmd[4] && cmd[4] != ' ')) return false;
    if (strlen(cmd) > LINE_CAP) { out.line("ERR COMMAND TOO LONG"); return true; }
    char tok[3][16] = {{0}};
    int nt = 0;
    const char* p = cmd + 4;
    while (*p) {
      while (*p == ' ') ++p;
      if (!*p) break;
      if (nt == 3) { out.line(USAGE); return true; }
      size_t n = 0;
      while (p[n] && p[n] != ' ') {
        char c = p[n];
        if (n < sizeof tok[0] - 1) tok[nt][n] = (c >= 'a' && c <= 'z') ? char(c - 32) : c;
        ++n;
      }
      if (n >= sizeof tok[0]) { out.line(USAGE); return true; }
      ++nt;
      p += n;
    }
    if (nt < 2 || strcmp(tok[0], "RNS")) { out.line(USAGE); return true; }
    const char* sub = tok[1];
    char l[ROW_CAP + 48];
    if (!strcmp(sub, "CAPS")) {
      snprintf(l, sizeof l, "MESH RNS CAPS=%s", b_.state() == MeshState::Unsupported ? "UNSUPPORTED" : meshStateName(b_.state()));
      out.line(l);
      snprintf(l, sizeof l, "MESH RNS STATUS=%s ANNOUNCES=%s PATHS=%s INTERFACES=%s",
               result(Diag::Status), result(Diag::Announces), result(Diag::Paths), result(Diag::Interfaces));
      out.line(l);
      out.line("MESH RNS MODE=READ_ONLY");
      return true;
    }
    if (!strcmp(sub, "STATUS")) {
      const char* r = result(Diag::Status);
      char buf[ROW_CAP];
      if (!strcmp(r, "UNSUPPORTED") || !strcmp(r, "UNAVAILABLE") || !b_.status(buf, sizeof buf)) {
        snprintf(l, sizeof l, "MESH RNS STATUS=%s", !strcmp(r, "UNSUPPORTED") ? "UNSUPPORTED" : "UNAVAILABLE");
        out.line(l);
        return true;
      }
      buf[ROW_CAP - 1] = 0;
      snprintf(l, sizeof l, "MESH RNS STATUS=%s %s", r, buf);
      out.line(l);
      return true;
    }
    if (!strcmp(sub, "ANNOUNCES")) { list(out, "ANNOUNCES", Diag::Announces); return true; }
    if (!strcmp(sub, "PATHS")) { list(out, "PATHS", Diag::Paths); return true; }
    if (!strcmp(sub, "INTERFACES")) { list(out, "INTERFACES", Diag::Interfaces); return true; }
    out.line(USAGE);
    return true;
  }

 private:
  void list(MeshOut& out, const char* what, Diag d) const {
    char l[ROW_CAP + 48];
    const char* r = result(d);
    if (!strcmp(r, "UNSUPPORTED") || !strcmp(r, "UNAVAILABLE")) { snprintf(l, sizeof l, "MESH RNS %s=%s", what, r); out.line(l); return; }
    size_t count = b_.count(d);
    size_t shown = count < MAX_ROWS ? count : MAX_ROWS;
    snprintf(l, sizeof l, "MESH RNS %s=%s count=%u shown=%u", what, r, unsigned(count), unsigned(shown));
    out.line(l);
    for (size_t i = 0; i < shown; ++i) {
      char row[ROW_CAP];
      row[0] = 0;
      if (!b_.row(d, i, row, sizeof row)) { snprintf(l, sizeof l, "  [%u] UNAVAILABLE", unsigned(i)); out.line(l); continue; }
      row[ROW_CAP - 1] = 0;
      for (char* q = row; *q; ++q) if ((unsigned char)*q < 0x20 || (unsigned char)*q > 0x7E) *q = '?';
      snprintf(l, sizeof l, "  %s", row);
      out.line(l);
    }
    if (count > shown) { snprintf(l, sizeof l, "  ... %u more (row cap %u)", unsigned(count - shown), unsigned(MAX_ROWS)); out.line(l); }
  }
  const MeshBackend& b_;
};

}  // namespace mesh
}  // namespace nh
