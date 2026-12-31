/* vk_json.h -- reading a JSON answer held whole in memory (a weather forecast, a table of rates: a few KB), with
 * no library: a value is a range [p, e) of the text, found by its key in an object (that object's own members, not
 * a nested object's), walked as an array's elements, read as a number in fixed point, as a string (escapes decoded
 * to UTF-8), or kept as its text (a rate read exactly elsewhere).
 *
 *   ej_t root = { text, text + n };
 *   ej_t cur = ej_key(root, "current");                  // .p == 0: no such key
 *   int32_t t10 = ej_fixed(ej_key(cur, "temperature_2m"), 1, &ok);   // tenths
 *   ej_t arr = ej_key(ej_key(root, "daily"), "time"), el;
 *   for (ej_t it = ej_first(arr); ej_next(&it, &el); ) ...
 *
 * Nothing is trusted: every scan stops at the range's end; a malformed text gives empty ranges, never a read past.
 * No libc: the same code runs in an app and in its host test (tests/essentials/ess_json_test.c). */
#ifndef VK_JSON_H
#define VK_JSON_H

#include <stdint.h>

typedef struct { const char* p; const char* e; } ej_t;   /* p == 0: none */

static inline const char* ej__ws(const char* q, const char* e) { while (q < e && (*q == ' ' || *q == '\t' || *q == '\n' || *q == '\r')) q++; return q; }
/* past a string that begins at q (its opening quote) */
static const char* ej__str_end(const char* q, const char* e) {
  if (q >= e || *q != '"') return e;
  for (q++; q < e; q++) {
    if (*q == '\\') { q++; continue; }
    if (*q == '"') return q + 1;
  }
  return e;
}
/* past the value that begins at q */
static const char* ej__skip(const char* q, const char* e) {
  q = ej__ws(q, e);
  if (q >= e) return e;
  if (*q == '"') return ej__str_end(q, e);
  if (*q == '{' || *q == '[') {
    int depth = 0;
    while (q < e) {
      const char c = *q;
      if (c == '"') { q = ej__str_end(q, e); continue; }
      if (c == '{' || c == '[') depth++;
      else if (c == '}' || c == ']') { depth--; if (!depth) return q + 1; }
      q++;
    }
    return e;
  }
  while (q < e && *q != ',' && *q != '}' && *q != ']' && *q != ' ' && *q != '\n' && *q != '\r' && *q != '\t') q++;   /* a number, true, false, null */
  return q;
}
static inline int ej_ok(ej_t v) { return v.p != 0 && v.p < v.e; }
static inline int ej_is_null(ej_t v) { return ej_ok(v) && v.e - v.p == 4 && v.p[0] == 'n'; }
/* The value of `key` among the object v's own members. */
static ej_t ej_key(ej_t v, const char* key) {
  ej_t none = { 0, 0 };
  if (!ej_ok(v)) return none;
  const char* q = ej__ws(v.p, v.e);
  if (q >= v.e || *q != '{') return none;
  q++;
  uint32_t kl = 0;
  while (key[kl]) kl++;
  for (;;) {
    q = ej__ws(q, v.e);
    if (q >= v.e || *q == '}') return none;
    if (*q != '"') return none;
    const char* ks = q + 1;
    const char* ke = ej__str_end(q, v.e);
    if (ke >= v.e) return none;
    const int match = (uint32_t)(ke - 1 - ks) == kl && !__builtin_memcmp(ks, key, kl);
    q = ej__ws(ke, v.e);
    if (q >= v.e || *q != ':') return none;
    q = ej__ws(q + 1, v.e);
    const char* ve = ej__skip(q, v.e);
    if (match) { ej_t r = { q, ve }; return r; }
    q = ej__ws(ve, v.e);
    if (q < v.e && *q == ',') q++;
  }
}
/* An array's elements: it = ej_first(arr); while (ej_next(&it, &el)) ... */
static inline ej_t ej_first(ej_t arr) {
  ej_t none = { 0, 0 };
  if (!ej_ok(arr)) return none;
  const char* q = ej__ws(arr.p, arr.e);
  if (q >= arr.e || *q != '[') return none;
  ej_t it = { q + 1, arr.e };
  return it;
}
static int ej_next(ej_t* it, ej_t* el) {
  if (!it->p) return 0;
  const char* q = ej__ws(it->p, it->e);
  if (q < it->e && *q == ',') q = ej__ws(q + 1, it->e);
  if (q >= it->e || *q == ']') { it->p = 0; return 0; }
  const char* ve = ej__skip(q, it->e);
  if (ve <= q) { it->p = 0; return 0; }
  el->p = q; el->e = ve;
  it->p = ve;
  return 1;
}
/* An object's members: it = ej_mfirst(obj); while (ej_mnext(&it, key, sizeof key, &val)) ... (a key longer than the
 * room: cut). */
static inline ej_t ej_mfirst(ej_t obj) {
  ej_t none = { 0, 0 };
  if (!ej_ok(obj)) return none;
  const char* q = ej__ws(obj.p, obj.e);
  if (q >= obj.e || *q != '{') return none;
  ej_t it = { q + 1, obj.e };
  return it;
}
static uint32_t ej_str(ej_t v, char* out, uint32_t cap);
static int ej_mnext(ej_t* it, char* key, uint32_t cap, ej_t* val) {
  if (!it->p) return 0;
  const char* q = ej__ws(it->p, it->e);
  if (q < it->e && *q == ',') q = ej__ws(q + 1, it->e);
  if (q >= it->e || *q != '"') { it->p = 0; return 0; }
  const char* ke = ej__str_end(q, it->e);
  ej_t k = { q, ke };
  ej_str(k, key, cap);
  q = ej__ws(ke, it->e);
  if (q >= it->e || *q != ':') { it->p = 0; return 0; }
  q = ej__ws(q + 1, it->e);
  const char* ve = ej__skip(q, it->e);
  if (ve <= q) { it->p = 0; return 0; }
  val->p = q; val->e = ve;
  it->p = ve;
  return 1;
}
/* A number as an integer times 10^scale (rounded half away from zero; scale 0..6). *ok 0: not a number. */
static int32_t ej_fixed(ej_t v, int scale, int* ok) {
  if (ok) *ok = 0;
  if (!ej_ok(v)) return 0;
  const char* q = ej__ws(v.p, v.e);
  int neg = 0, any = 0, frac = 0, seen_dot = 0, ex = 0;
  int64_t m = 0;
  if (q < v.e && (*q == '-' || *q == '+')) { neg = *q == '-'; q++; }
  for (; q < v.e; q++) {
    const char c = *q;
    if (c == '.') { if (seen_dot) break; seen_dot = 1; continue; }
    if (c < '0' || c > '9') break;
    any = 1;
    if (m < 100000000000000ll) { m = m * 10 + (c - '0'); if (seen_dot) frac++; }
    else if (!seen_dot) ex++;
  }
  if (!any) return 0;
  if (q < v.e && (*q == 'e' || *q == 'E')) {
    q++;
    int eneg = 0, ev = 0;
    if (q < v.e && (*q == '-' || *q == '+')) { eneg = *q == '-'; q++; }
    for (; q < v.e && *q >= '0' && *q <= '9'; q++) if (ev < 100) ev = ev * 10 + (*q - '0');
    ex += eneg ? -ev : ev;
  }
  int shift = scale - frac + ex;   /* value = m * 10^(ex - frac); wanted * 10^scale */
  while (shift > 0) { if (m > 922337203685477ll) return 0; m *= 10; shift--; }
  int64_t rem = 0, div = 1;
  while (shift < 0 && div < 1000000000000000000ll / 10) { div *= 10; shift++; }
  if (shift < 0) m = 0;
  else if (div > 1) { rem = m % div; m /= div; if (rem * 2 >= div) m++; }
  if (m > 2147483647ll) return 0;
  if (ok) *ok = 1;
  return (int32_t)(neg ? -m : m);
}
/* A number's text as it stands ("1.0801"), for an exact reading elsewhere: its length (0: not a number). */
static uint32_t ej_numtext(ej_t v, char* out, uint32_t cap) {
  if (!ej_ok(v) || !cap) { if (cap) out[0] = 0; return 0; }
  const char* q = ej__ws(v.p, v.e);
  uint32_t o = 0;
  for (; q < v.e && o + 1 < cap; q++) {
    const char c = *q;
    if (!((c >= '0' && c <= '9') || c == '.' || c == '-' || c == '+' || c == 'e' || c == 'E')) break;
    out[o++] = c;
  }
  out[o] = 0;
  return o;
}
static inline int ej__hex(char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; }
static uint32_t ej__utf8(char* o, uint32_t room, uint32_t cp) {
  if (cp < 0x80u) { if (room < 1) return 0; o[0] = (char)cp; return 1; }
  if (cp < 0x800u) { if (room < 2) return 0; o[0] = (char)(0xC0u | (cp >> 6)); o[1] = (char)(0x80u | (cp & 63u)); return 2; }
  if (cp < 0x10000u) { if (room < 3) return 0; o[0] = (char)(0xE0u | (cp >> 12)); o[1] = (char)(0x80u | ((cp >> 6) & 63u)); o[2] = (char)(0x80u | (cp & 63u)); return 3; }
  if (room < 4) return 0;
  o[0] = (char)(0xF0u | (cp >> 18)); o[1] = (char)(0x80u | ((cp >> 12) & 63u)); o[2] = (char)(0x80u | ((cp >> 6) & 63u)); o[3] = (char)(0x80u | (cp & 63u));
  return 4;
}
/* A string's text, escapes decoded (\uXXXX and its pairs to UTF-8), cut at a character to fit cap. Its length; 0 and
 * "" for none or not a string. */
static uint32_t ej_str(ej_t v, char* out, uint32_t cap) {
  uint32_t o = 0;
  if (!cap) return 0;
  out[0] = 0;
  if (!ej_ok(v)) return 0;
  const char* q = ej__ws(v.p, v.e);
  if (q >= v.e || *q != '"') return 0;
  for (q++; q < v.e && *q != '"'; q++) {
    uint32_t cp = (uint8_t)*q, k;
    if (*q == '\\' && q + 1 < v.e) {
      q++;
      switch (*q) {
        case 'n': cp = '\n'; break; case 't': cp = '\t'; break; case 'r': cp = '\r'; break; case 'b': cp = 8; break; case 'f': cp = 12; break;
        case 'u': {
          if (q + 4 >= v.e) { cp = 0xFFFDu; break; }
          cp = 0;
          for (int i = 1; i <= 4; i++) { const int h = ej__hex(q[i]); if (h < 0) { cp = 0xFFFDu; break; } cp = cp << 4 | (uint32_t)h; }
          q += 4;
          if (cp >= 0xD800u && cp < 0xDC00u && q + 6 < v.e && q[1] == '\\' && q[2] == 'u') {
            uint32_t lo = 0; int bad = 0;
            for (int i = 3; i <= 6; i++) { const int h = ej__hex(q[i]); if (h < 0) { bad = 1; break; } lo = lo << 4 | (uint32_t)h; }
            if (!bad && lo >= 0xDC00u && lo < 0xE000u) { cp = 0x10000u + ((cp - 0xD800u) << 10) + (lo - 0xDC00u); q += 6; } else cp = 0xFFFDu;
          } else if (cp >= 0xD800u && cp < 0xE000u) cp = 0xFFFDu;
          k = ej__utf8(out + o, cap - 1 - o, cp);
          if (!k) { out[o] = 0; return o; }
          o += k;
          continue;
        }
        default: cp = (uint8_t)*q; break;   /* \" \\ \/ */
      }
    }
    if (o + 1 >= cap) break;
    out[o++] = (char)cp;
  }
  /* (cut inside a character: its lead byte and followers off) */
  if (o && ((uint8_t)out[o - 1] & 0x80u)) {
    uint32_t s = o;
    while (s > 0 && ((uint8_t)out[s - 1] & 0xC0u) == 0x80u) s--;
    if (s > 0) { const uint8_t l = (uint8_t)out[s - 1]; const uint32_t need = l >= 0xF0 ? 4 : l >= 0xE0 ? 3 : l >= 0xC0 ? 2 : 1; if (o - (s - 1) < need) o = s - 1; }
  }
  out[o] = 0;
  return o;
}

#endif
