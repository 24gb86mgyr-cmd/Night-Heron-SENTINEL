#pragma once
#include <stdio.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

// R09 WP-08: MERCURY service adapter protocol (host-testable, no Arduino deps).
//
// Two layers, both versioned:
//
// 1. Mailbox envelope, MERCURY/1, exactly as defined by MERCURY-EXCHANGE
//    (argus/exchange-pilot): one line
//      MERCURY/1 {"from":..,"to":..,"text":..,"nonce":..}
//    The C5 never posts to the mailbox itself; the NEXUS gateway does.
//
// 2. Structured path NHM/1 between the operator console and the C5, and
//    between the C5 and the NEXUS MERCURY gateway (LAN). The 127-character
//    command line (nh::LINE_CAP) is unchanged; message bodies travel only on
//    this length-prefixed path:
//      @NHM1 <id> <len>\n<len bytes of JSON>\n
//    <id>  1..32 chars [A-Za-z0-9_-], echoed in the reply (same rule as @C5 ids)
//    <len> decimal UTF-8 byte count of the JSON payload, 1..1024
//    Payload JSON object: {"op":"CAPS|STATUS|INBOX|OUTBOX|READ|SEND|ACK", ...}
//    Replies use the same framing; the payload carries "ok" and, on failure,
//    "err" with one of the codes below.
//
// Limits: payload <= 1024 UTF-8 bytes; MERCURY text <= 1024 UTF-8 bytes
// (the mailbox allows 3000; the C5 starts at the bounded 1024 and reports it
// in MSG CAPS). Text follows the relay rule: no control characters.

namespace nh {
namespace mercury {

constexpr uint8_t PROTO_VERSION = 1;
constexpr char FRAME_MAGIC[] = "@NHM1 ";
constexpr char ENVELOPE_MAGIC[] = "MERCURY/1 ";
constexpr size_t BODY_MAX = 1024;       // structured payload and message text
constexpr size_t ID_MAX = 32;
constexpr size_t TEXT_MAX = 1024;       // UTF-8 bytes
constexpr size_t LABEL_MAX = 16;
constexpr size_t NONCE_LEN = 36;
// Worst-case envelope: magic + keys + escaped text (every byte -> \u00XX).
constexpr size_t ENVELOPE_CAP = 10 + 64 + TEXT_MAX * 6 + NONCE_LEN + 8;

enum class Err : uint8_t {
  OK = 0,
  BAD_FRAME,        // malformed @NHM1 header
  BAD_LENGTH,       // declared length missing, zero or not decimal
  TOO_LARGE,        // declared or actual length above BODY_MAX
  LENGTH_MISMATCH,  // payload shorter/longer than declared
  BAD_UTF8,
  BAD_JSON,
  BAD_FIELD,        // missing/invalid field value
  UNKNOWN_OP,
  LINE_TOO_LONG,    // command line above LINE_CAP
  BAD_ARGS,
  AUTH_REQUIRED,
  UNCONFIGURED,
  UNREACHABLE,
  NOT_IMPLEMENTED,
  BUSY,             // outstanding request limit reached
  QUEUE_FULL,       // pending outbound limit reached
  TIMEOUT,
  NO_BODY,          // MSG SEND without a structured body
  BODY_UNEXPECTED,  // structured frame with no pending MSG SEND
  GATEWAY_ERROR,
};

inline const char* errName(Err e) {
  switch (e) {
    case Err::OK: return "OK";
    case Err::BAD_FRAME: return "BAD_FRAME";
    case Err::BAD_LENGTH: return "BAD_LENGTH";
    case Err::TOO_LARGE: return "TOO_LARGE";
    case Err::LENGTH_MISMATCH: return "LENGTH_MISMATCH";
    case Err::BAD_UTF8: return "BAD_UTF8";
    case Err::BAD_JSON: return "BAD_JSON";
    case Err::BAD_FIELD: return "BAD_FIELD";
    case Err::UNKNOWN_OP: return "UNKNOWN_OP";
    case Err::LINE_TOO_LONG: return "LINE_TOO_LONG";
    case Err::BAD_ARGS: return "BAD_ARGS";
    case Err::AUTH_REQUIRED: return "AUTH_REQUIRED";
    case Err::UNCONFIGURED: return "UNCONFIGURED";
    case Err::UNREACHABLE: return "UNREACHABLE";
    case Err::NOT_IMPLEMENTED: return "NOT_IMPLEMENTED";
    case Err::BUSY: return "BUSY";
    case Err::QUEUE_FULL: return "QUEUE_FULL";
    case Err::TIMEOUT: return "TIMEOUT";
    case Err::NO_BODY: return "NO_BODY";
    case Err::BODY_UNEXPECTED: return "BODY_UNEXPECTED";
    case Err::GATEWAY_ERROR: return "GATEWAY_ERROR";
  }
  return "UNKNOWN";
}

enum class Op : uint8_t { NONE, CAPS, STATUS, INBOX, OUTBOX, READ, SEND, ACK };

inline const char* opName(Op o) {
  switch (o) {
    case Op::CAPS: return "CAPS";
    case Op::STATUS: return "STATUS";
    case Op::INBOX: return "INBOX";
    case Op::OUTBOX: return "OUTBOX";
    case Op::READ: return "READ";
    case Op::SEND: return "SEND";
    case Op::ACK: return "ACK";
    case Op::NONE: break;
  }
  return "NONE";
}

inline bool opMutating(Op o) { return o == Op::SEND || o == Op::ACK; }

inline Op opFromName(const char* s, size_t n) {
  static const Op ops[] = {Op::CAPS, Op::STATUS, Op::INBOX, Op::OUTBOX, Op::READ, Op::SEND, Op::ACK};
  for (Op o : ops) { const char* k = opName(o); if (strlen(k) == n && !memcmp(k, s, n)) return o; }
  return Op::NONE;
}

// ---------------------------------------------------------------- UTF-8
// Strict RFC 3629: rejects overlong forms, surrogates, > U+10FFFF, stray
// continuation bytes and truncated sequences.
inline bool utf8Valid(const char* s, size_t n) {
  size_t i = 0;
  while (i < n) {
    uint8_t c = uint8_t(s[i]);
    size_t need; uint32_t cp; uint32_t min;
    if (c < 0x80) { ++i; continue; }
    else if ((c & 0xE0) == 0xC0) { need = 1; cp = c & 0x1F; min = 0x80; }
    else if ((c & 0xF0) == 0xE0) { need = 2; cp = c & 0x0F; min = 0x800; }
    else if ((c & 0xF8) == 0xF0) { need = 3; cp = c & 0x07; min = 0x10000; }
    else return false;
    if (i + need >= n) return false;
    for (size_t k = 1; k <= need; ++k) {
      uint8_t cc = uint8_t(s[i + k]);
      if ((cc & 0xC0) != 0x80) return false;
      cp = (cp << 6) | (cc & 0x3F);
    }
    if (cp < min || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) return false;
    i += need + 1;
  }
  return true;
}

// Relay rule for MERCURY text: valid UTF-8, nonempty after trimming, no
// C0/C1 controls (so no CR/LF), no U+2028/U+2029, at most TEXT_MAX bytes.
inline bool textValid(const char* s, size_t n, Err& why) {
  if (n > TEXT_MAX) { why = Err::TOO_LARGE; return false; }
  if (!utf8Valid(s, n)) { why = Err::BAD_UTF8; return false; }
  bool blank = true;
  for (size_t i = 0; i < n; ++i) {
    uint8_t c = uint8_t(s[i]);
    if (c < 0x20 || c == 0x7F) { why = Err::BAD_FIELD; return false; }
    if (c == 0xC2 && i + 1 < n && uint8_t(s[i + 1]) >= 0x80 && uint8_t(s[i + 1]) <= 0x9F) { why = Err::BAD_FIELD; return false; }
    if (c == 0xE2 && i + 2 < n && uint8_t(s[i + 1]) == 0x80 && (uint8_t(s[i + 2]) == 0xA8 || uint8_t(s[i + 2]) == 0xA9)) { why = Err::BAD_FIELD; return false; }
    if (c != ' ') blank = false;
  }
  if (!n || blank) { why = Err::BAD_FIELD; return false; }
  why = Err::OK;
  return true;
}

// Agent labels used by MERCURY-EXCHANGE.
inline bool labelKnown(const char* s, bool allowAll) {
  static const char* const labels[] = {"BRODERICK", "ARGUS", "JANUS", "GH-CP", "GEMINI"};
  if (allowAll && !strcmp(s, "ALL")) return true;
  for (const char* l : labels) if (!strcmp(s, l)) return true;
  return false;
}

inline bool nonceValid(const char* s) {
  if (strlen(s) != NONCE_LEN) return false;
  for (size_t i = 0; i < NONCE_LEN; ++i) {
    char c = s[i];
    if (i == 8 || i == 13 || i == 18 || i == 23) { if (c != '-') return false; }
    else if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
  }
  return true;
}

inline bool idValid(const char* s, size_t n) {
  if (!n || n > ID_MAX) return false;
  for (size_t i = 0; i < n; ++i) {
    char c = s[i];
    if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '-' || c == '_')) return false;
  }
  return true;
}

// ---------------------------------------------------------------- JSON
// Minimal bounded JSON reader for flat objects with string/integer/bool
// values. Nested objects/arrays, duplicate keys and trailing data are
// rejected. Strings are unescaped into the caller-provided arena.
struct JsonField { const char* key; const char* val; size_t len; bool isString; };
constexpr size_t JSON_MAX_FIELDS = 12;

class JsonObject {
 public:
  JsonField f[JSON_MAX_FIELDS];
  size_t count = 0;

  const JsonField* get(const char* key) const {
    for (size_t i = 0; i < count; ++i) if (!strcmp(f[i].key, key)) return &f[i];
    return nullptr;
  }
  // Copies a string field into out. Returns false if absent, not a string or too long.
  bool str(const char* key, char* out, size_t cap, size_t* lenOut = nullptr) const {
    const JsonField* x = get(key);
    if (!x || !x->isString || x->len + 1 > cap) return false;
    memcpy(out, x->val, x->len); out[x->len] = 0;
    if (lenOut) *lenOut = x->len;
    return true;
  }

  // arena receives unescaped strings and keys; must outlive this object.
  Err parse(const char* s, size_t n, char* arena, size_t arenaCap) {
    count = 0; a_ = arena; aCap_ = arenaCap; aLen_ = 0; p_ = s; end_ = s + n;
    if (!utf8Valid(s, n)) return Err::BAD_UTF8;
    ws();
    if (!take('{')) return Err::BAD_JSON;
    ws();
    if (take('}')) { ws(); return p_ == end_ ? Err::OK : Err::BAD_JSON; }
    for (;;) {
      if (count >= JSON_MAX_FIELDS) return Err::BAD_JSON;
      ws();
      const char* key; size_t klen;
      if (!string(key, klen)) return bad_;
      for (size_t i = 0; i < count; ++i) if (!strcmp(f[i].key, key)) return Err::BAD_JSON;
      ws();
      if (!take(':')) return Err::BAD_JSON;
      ws();
      JsonField& x = f[count];
      x.key = key;
      if (p_ < end_ && *p_ == '"') {
        if (!string(x.val, x.len)) return bad_;
        x.isString = true;
      } else {
        const char* start = p_;
        if (startsWith("true")) p_ += 4;
        else if (startsWith("false")) p_ += 5;
        else if (startsWith("null")) p_ += 4;
        else {
          if (p_ < end_ && *p_ == '-') ++p_;
          const char* d = p_;
          while (p_ < end_ && *p_ >= '0' && *p_ <= '9') ++p_;
          if (p_ == d || p_ - d > 10) return Err::BAD_JSON;
        }
        x.val = start; x.len = size_t(p_ - start); x.isString = false;
      }
      ++count;
      ws();
      if (take(',')) continue;
      if (take('}')) break;
      return Err::BAD_JSON;
    }
    ws();
    return p_ == end_ ? Err::OK : Err::BAD_JSON;
  }

 private:
  char* a_ = nullptr; size_t aCap_ = 0, aLen_ = 0;
  const char* p_ = nullptr; const char* end_ = nullptr;
  Err bad_ = Err::BAD_JSON;

  void ws() { while (p_ < end_ && (*p_ == ' ' || *p_ == '\t')) ++p_; }
  bool take(char c) { if (p_ < end_ && *p_ == c) { ++p_; return true; } return false; }
  bool startsWith(const char* k) { size_t n = strlen(k); return size_t(end_ - p_) >= n && !memcmp(p_, k, n); }
  bool put(char c) { if (aLen_ + 1 >= aCap_) return false; a_[aLen_++] = c; return true; }
  bool putUtf8(uint32_t cp) {
    if (cp < 0x80) return put(char(cp));
    if (cp < 0x800) return put(char(0xC0 | (cp >> 6))) && put(char(0x80 | (cp & 0x3F)));
    return put(char(0xE0 | (cp >> 12))) && put(char(0x80 | ((cp >> 6) & 0x3F))) && put(char(0x80 | (cp & 0x3F)));
  }
  int hex4(uint32_t& v) {
    if (end_ - p_ < 4) return 0;
    v = 0;
    for (int i = 0; i < 4; ++i) {
      char c = p_[i]; v <<= 4;
      if (c >= '0' && c <= '9') v |= uint32_t(c - '0');
      else if (c >= 'a' && c <= 'f') v |= uint32_t(c - 'a' + 10);
      else if (c >= 'A' && c <= 'F') v |= uint32_t(c - 'A' + 10);
      else return 0;
    }
    p_ += 4;
    return 1;
  }
  bool string(const char*& out, size_t& len) {
    bad_ = Err::BAD_JSON;
    if (!take('"')) return false;
    size_t start = aLen_;
    while (p_ < end_) {
      uint8_t c = uint8_t(*p_++);
      if (c == '"') {
        if (!put(0)) { bad_ = Err::TOO_LARGE; return false; }
        out = a_ + start; len = aLen_ - start - 1;
        return true;
      }
      if (c < 0x20) return false;
      if (c != '\\') { if (!put(char(c))) { bad_ = Err::TOO_LARGE; return false; } continue; }
      if (p_ >= end_) return false;
      char e = *p_++;
      char d = 0;
      switch (e) {
        case '"': d = '"'; break;
        case '\\': d = '\\'; break;
        case '/': d = '/'; break;
        case 'b': d = '\b'; break;
        case 'f': d = '\f'; break;
        case 'n': d = '\n'; break;
        case 'r': d = '\r'; break;
        case 't': d = '\t'; break;
        case 'u': {
          uint32_t cp;
          if (!hex4(cp)) return false;
          if (cp >= 0xD800 && cp <= 0xDBFF) {
            if (end_ - p_ < 6 || p_[0] != '\\' || p_[1] != 'u') return false;
            p_ += 2;
            uint32_t lo;
            if (!hex4(lo) || lo < 0xDC00 || lo > 0xDFFF) return false;
            cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
          } else if (cp >= 0xDC00 && cp <= 0xDFFF) return false;
          if (cp == 0) return false;  // embedded NUL would truncate C strings
          if (cp < 0x10000) { if (!putUtf8(cp)) { bad_ = Err::TOO_LARGE; return false; } }
          else {
            bool ok = put(char(0xF0 | (cp >> 18))) && put(char(0x80 | ((cp >> 12) & 0x3F))) &&
                      put(char(0x80 | ((cp >> 6) & 0x3F))) && put(char(0x80 | (cp & 0x3F)));
            if (!ok) { bad_ = Err::TOO_LARGE; return false; }
          }
          continue;
        }
        default: return false;
      }
      if (!put(d)) { bad_ = Err::TOO_LARGE; return false; }
    }
    return false;
  }
};

// Appends a JSON string literal (with quotes) to out. Returns false on overflow.
inline bool jsonQuote(const char* s, size_t n, char* out, size_t cap, size_t& len) {
  auto put = [&](char c) { if (len + 1 >= cap) return false; out[len++] = c; return true; };
  if (!put('"')) return false;
  static const char* hexd = "0123456789abcdef";
  for (size_t i = 0; i < n; ++i) {
    uint8_t c = uint8_t(s[i]);
    if (c == '"' || c == '\\') { if (!put('\\') || !put(char(c))) return false; }
    else if (c < 0x20) {
      if (!put('\\') || !put('u') || !put('0') || !put('0') || !put(hexd[c >> 4]) || !put(hexd[c & 15])) return false;
    } else if (!put(char(c))) return false;
  }
  if (!put('"')) return false;
  out[len] = 0;
  return true;
}

// ---------------------------------------------------------------- envelope
struct Envelope {
  char from[LABEL_MAX + 1];
  char to[LABEL_MAX + 1];
  char nonce[NONCE_LEN + 1];
  char text[TEXT_MAX + 1];
  size_t textLen;
};

// Encodes "MERCURY/1 {json}". out must hold ENVELOPE_CAP bytes. Validates fields.
inline Err envelopeEncode(const Envelope& e, char* out, size_t cap, size_t& len) {
  len = 0;
  if (!labelKnown(e.from, false)) return Err::BAD_FIELD;
  if (!labelKnown(e.to, true)) return Err::BAD_FIELD;
  if (!nonceValid(e.nonce)) return Err::BAD_FIELD;
  Err why;
  if (!textValid(e.text, e.textLen, why)) return why;
  size_t m = strlen(ENVELOPE_MAGIC);
  if (cap < m + 2) return Err::TOO_LARGE;
  memcpy(out, ENVELOPE_MAGIC, m); len = m;
  auto lit = [&](const char* s) { size_t n = strlen(s); if (len + n + 1 > cap) return false; memcpy(out + len, s, n); len += n; out[len] = 0; return true; };
  bool ok = lit("{\"from\":") && jsonQuote(e.from, strlen(e.from), out, cap, len) &&
            lit(",\"to\":") && jsonQuote(e.to, strlen(e.to), out, cap, len) &&
            lit(",\"text\":") && jsonQuote(e.text, e.textLen, out, cap, len) &&
            lit(",\"nonce\":") && jsonQuote(e.nonce, NONCE_LEN, out, cap, len) && lit("}");
  return ok ? Err::OK : Err::TOO_LARGE;
}

// Decodes one MERCURY/1 line. arena must hold about 2x the line length.
inline Err envelopeDecode(const char* line, size_t n, Envelope& e, char* arena, size_t arenaCap) {
  size_t m = strlen(ENVELOPE_MAGIC);
  if (n <= m || memcmp(line, ENVELOPE_MAGIC, m)) return Err::BAD_FRAME;
  if (n && line[n - 1] == '\r') --n;
  JsonObject o;
  Err r = o.parse(line + m, n - m, arena, arenaCap);
  if (r != Err::OK) return r;
  if (o.count != 4) return Err::BAD_FIELD;
  if (!o.str("from", e.from, sizeof e.from) || !o.str("to", e.to, sizeof e.to) ||
      !o.str("nonce", e.nonce, sizeof e.nonce) || !o.str("text", e.text, sizeof e.text, &e.textLen))
    return Err::BAD_FIELD;
  if (!labelKnown(e.from, false) || !labelKnown(e.to, true) || !nonceValid(e.nonce)) return Err::BAD_FIELD;
  Err why;
  if (!textValid(e.text, e.textLen, why)) return why;
  return Err::OK;
}

// ---------------------------------------------------------------- framing
struct FrameHeader { char id[ID_MAX + 1]; size_t len; };

// Parses the header line "@NHM1 <id> <len>" (without line ending).
inline Err frameHeaderParse(const char* line, size_t n, FrameHeader& h) {
  h.id[0] = 0; h.len = 0;
  size_t m = strlen(FRAME_MAGIC);
  if (n < m || memcmp(line, FRAME_MAGIC, m)) return Err::BAD_FRAME;
  size_t i = m;
  size_t s = i;
  while (i < n && line[i] != ' ') ++i;
  size_t idLen = i - s;
  if (!idValid(line + s, idLen)) return Err::BAD_FRAME;
  if (i >= n || line[i] != ' ') return Err::BAD_LENGTH;
  ++i;
  if (i >= n) return Err::BAD_LENGTH;
  size_t v = 0;
  for (; i < n; ++i) {
    if (line[i] < '0' || line[i] > '9') return Err::BAD_LENGTH;
    v = v * 10 + size_t(line[i] - '0');
    if (v > BODY_MAX) return Err::TOO_LARGE;
  }
  if (v == 0) return Err::BAD_LENGTH;
  memcpy(h.id, line + s, idLen); h.id[idLen] = 0;
  h.len = v;
  return Err::OK;
}

// Writes "@NHM1 <id> <len>\n" + payload + "\n". Returns bytes written or 0.
inline size_t frameWrite(const char* id, const char* payload, size_t n, char* out, size_t cap) {
  if (!n || n > BODY_MAX || !idValid(id, strlen(id))) return 0;
  int h = snprintf(out, cap, "%s%s %u\n", FRAME_MAGIC, id, unsigned(n));
  if (h < 0 || size_t(h) + n + 2 > cap) return 0;
  memcpy(out + h, payload, n);
  out[h + n] = '\n';
  out[h + n + 1] = 0;
  return size_t(h) + n + 1;
}

// Validates a received payload against its declared length.
inline Err framePayloadCheck(const FrameHeader& h, const char* payload, size_t n) {
  if (h.len > BODY_MAX || n > BODY_MAX) return Err::TOO_LARGE;
  if (n != h.len) return Err::LENGTH_MISMATCH;
  if (!utf8Valid(payload, n)) return Err::BAD_UTF8;
  return Err::OK;
}

// ---------------------------------------------------------------- structured request
struct BodyRequest {
  Op op = Op::NONE;
  char to[LABEL_MAX + 1] = {0};
  char nonce[NONCE_LEN + 1] = {0};
  char id[NONCE_LEN + 1] = {0};   // READ / ACK target (message nonce)
  const char* text = nullptr;    // points into arena
  size_t textLen = 0;
};

// Parses a structured-path request payload. Unknown keys are rejected.
inline Err requestParse(const char* payload, size_t n, BodyRequest& r, char* arena, size_t arenaCap) {
  r = BodyRequest{};
  if (n > BODY_MAX) return Err::TOO_LARGE;
  JsonObject o;
  Err e = o.parse(payload, n, arena, arenaCap);
  if (e != Err::OK) return e;
  char op[12];
  if (!o.str("op", op, sizeof op)) return Err::BAD_FIELD;
  r.op = opFromName(op, strlen(op));
  if (r.op == Op::NONE) return Err::UNKNOWN_OP;
  for (size_t i = 0; i < o.count; ++i) {
    const char* k = o.f[i].key;
    bool known = !strcmp(k, "op") || (r.op == Op::SEND && (!strcmp(k, "to") || !strcmp(k, "text") || !strcmp(k, "nonce"))) ||
                 ((r.op == Op::READ || r.op == Op::ACK) && !strcmp(k, "id"));
    if (!known) return Err::BAD_FIELD;
  }
  if (r.op == Op::SEND) {
    if (!o.str("to", r.to, sizeof r.to) || !labelKnown(r.to, true)) return Err::BAD_FIELD;
    const JsonField* t = o.get("text");
    if (!t || !t->isString) return Err::BAD_FIELD;
    Err why;
    if (!textValid(t->val, t->len, why)) return why;
    r.text = t->val; r.textLen = t->len;
    if (o.get("nonce")) { if (!o.str("nonce", r.nonce, sizeof r.nonce) || !nonceValid(r.nonce)) return Err::BAD_FIELD; }
  } else if (r.op == Op::READ || r.op == Op::ACK) {
    if (!o.str("id", r.id, sizeof r.id) || !nonceValid(r.id)) return Err::BAD_FIELD;
  }
  return Err::OK;
}

}  // namespace mercury
}  // namespace nh
