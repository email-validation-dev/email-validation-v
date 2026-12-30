/*
 * A small, strict JSON reader (RFC 8259) and a compact writer. The reader refuses anything outside the grammar
 * (trailing commas, comments, leading zeros, single quotes, bare control characters, invalid escapes, lone
 * surrogates), invalid UTF-8 (overlong forms, encoded surrogates, values above U+10FFFF) and nesting deeper than
 * EV_JSON_MAX_DEPTH, so its recursion is bounded. Every length is checked before it is used; values live in an arena.
 */
#include "internal.h"

#include <string.h>

typedef struct parser {
  const unsigned char *p;
  const unsigned char *end;
  ev_arena *arena;
  bool oom;
} parser;

typedef struct node {
  const emailval_json *value;
  const char *key;
  size_t key_len;
  struct node *next;
} node;

static const emailval_json *parse_value(parser *ps, int depth);

static void skip_ws(parser *ps) {
  while (ps->p < ps->end && (*ps->p == ' ' || *ps->p == '\t' || *ps->p == '\n' || *ps->p == '\r')) {
    ps->p++;
  }
}

static emailval_json *new_value(parser *ps, emailval_json_type type) {
  emailval_json *v = ev_arena_alloc(ps->arena, sizeof *v);
  if (v == NULL) {
    ps->oom = true;
    return NULL;
  }
  v->type = type;
  return v;
}

static int hex_digit(unsigned char c) {
  if (c >= '0' && c <= '9') {
    return c - '0';
  }
  if (c >= 'a' && c <= 'f') {
    return c - 'a' + 10;
  }
  if (c >= 'A' && c <= 'F') {
    return c - 'A' + 10;
  }
  return -1;
}

/* Reads 4 hex digits at p (bounds checked by the caller). */
static long read_hex4(const unsigned char *p) {
  long v = 0;
  for (int i = 0; i < 4; i++) {
    int d = hex_digit(p[i]);
    if (d < 0) {
      return -1;
    }
    v = v * 16 + d;
  }
  return v;
}

static size_t put_utf8(unsigned char *out, unsigned long cp) {
  if (cp < 0x80) {
    out[0] = (unsigned char)cp;
    return 1;
  }
  if (cp < 0x800) {
    out[0] = (unsigned char)(0xC0 | (cp >> 6));
    out[1] = (unsigned char)(0x80 | (cp & 0x3F));
    return 2;
  }
  if (cp < 0x10000) {
    out[0] = (unsigned char)(0xE0 | (cp >> 12));
    out[1] = (unsigned char)(0x80 | ((cp >> 6) & 0x3F));
    out[2] = (unsigned char)(0x80 | (cp & 0x3F));
    return 3;
  }
  out[0] = (unsigned char)(0xF0 | (cp >> 18));
  out[1] = (unsigned char)(0x80 | ((cp >> 12) & 0x3F));
  out[2] = (unsigned char)(0x80 | ((cp >> 6) & 0x3F));
  out[3] = (unsigned char)(0x80 | (cp & 0x3F));
  return 4;
}

/* Length of the valid UTF-8 sequence at p (at most end - p bytes), or 0 when it is not valid. */
static size_t utf8_seq(const unsigned char *p, const unsigned char *end) {
  size_t avail = (size_t)(end - p);
  unsigned char c = p[0];
  if (c < 0x80) {
    return 1;
  }
  unsigned char lo = 0x80, hi = 0xBF;
  size_t n;
  if (c >= 0xC2 && c <= 0xDF) {
    n = 2;
  } else if (c == 0xE0) {
    n = 3;
    lo = 0xA0;
  } else if (c >= 0xE1 && c <= 0xEC) {
    n = 3;
  } else if (c == 0xED) {
    n = 3;
    hi = 0x9F; /* no UTF-16 surrogates */
  } else if (c >= 0xEE && c <= 0xEF) {
    n = 3;
  } else if (c == 0xF0) {
    n = 4;
    lo = 0x90;
  } else if (c >= 0xF1 && c <= 0xF3) {
    n = 4;
  } else if (c == 0xF4) {
    n = 4;
    hi = 0x8F; /* nothing above U+10FFFF */
  } else {
    return 0;
  }
  if (avail < n) {
    return 0;
  }
  if (p[1] < lo || p[1] > hi) {
    return 0;
  }
  for (size_t i = 2; i < n; i++) {
    if (p[i] < 0x80 || p[i] > 0xBF) {
      return 0;
    }
  }
  return n;
}

/* Parses a string starting at the opening quote; the decoded bytes are NUL-terminated in the arena. */
static bool parse_string(parser *ps, const char **out, size_t *out_len) {
  ps->p++; /* the opening quote */
  const unsigned char *start = ps->p;
  /* first pass: find the closing quote (skipping escaped characters) to size the output */
  const unsigned char *q = start;
  while (q < ps->end && *q != '"') {
    if (*q == '\\') {
      q++;
      if (q >= ps->end) {
        return false;
      }
    }
    q++;
  }
  if (q >= ps->end) {
    return false;
  }
  size_t raw = (size_t)(q - start); /* decoded text is never longer than its source */
  size_t cap;
  if (!ev_add(raw, 1, &cap)) {
    return false;
  }
  unsigned char *dst = ev_arena_alloc(ps->arena, cap);
  if (dst == NULL) {
    ps->oom = true;
    return false;
  }
  size_t n = 0;
  const unsigned char *p = start;
  while (p < q) {
    unsigned char c = *p;
    if (c < 0x20) {
      return false; /* bare control character */
    }
    if (c == '\\') {
      if (q - p < 2) {
        return false;
      }
      unsigned char e = p[1];
      p += 2;
      switch (e) {
      case '"':
      case '\\':
      case '/':
        dst[n++] = e;
        break;
      case 'b':
        dst[n++] = '\b';
        break;
      case 'f':
        dst[n++] = '\f';
        break;
      case 'n':
        dst[n++] = '\n';
        break;
      case 'r':
        dst[n++] = '\r';
        break;
      case 't':
        dst[n++] = '\t';
        break;
      case 'u': {
        if (q - p < 4) {
          return false;
        }
        long cp = read_hex4(p);
        p += 4;
        if (cp < 0) {
          return false;
        }
        if (cp >= 0xDC00 && cp <= 0xDFFF) {
          return false; /* a low surrogate alone */
        }
        if (cp >= 0xD800 && cp <= 0xDBFF) {
          if (q - p < 6 || p[0] != '\\' || p[1] != 'u') {
            return false; /* a high surrogate alone */
          }
          long low = read_hex4(p + 2);
          if (low < 0xDC00 || low > 0xDFFF) {
            return false;
          }
          p += 6;
          cp = 0x10000 + ((cp - 0xD800) << 10) + (low - 0xDC00);
        }
        n += put_utf8(dst + n, (unsigned long)cp);
        break;
      }
      default:
        return false;
      }
      continue;
    }
    size_t len = utf8_seq(p, q);
    if (len == 0) {
      return false;
    }
    memcpy(dst + n, p, len);
    n += len;
    p += len;
  }
  dst[n] = '\0';
  ps->p = q + 1;
  *out = (const char *)dst;
  *out_len = n;
  return true;
}

static bool is_digit(unsigned char c) { return c >= '0' && c <= '9'; }

static const emailval_json *parse_number(parser *ps) {
  const unsigned char *start = ps->p;
  const unsigned char *p = ps->p;
  bool neg = false;
  if (p < ps->end && *p == '-') {
    neg = true;
    p++;
  }
  if (p >= ps->end || !is_digit(*p)) {
    return NULL;
  }
  if (*p == '0') {
    p++;
    if (p < ps->end && is_digit(*p)) {
      return NULL; /* leading zero */
    }
  } else {
    while (p < ps->end && is_digit(*p)) {
      p++;
    }
  }
  const unsigned char *int_end = p;
  bool integer = true;
  if (p < ps->end && *p == '.') {
    integer = false;
    p++;
    if (p >= ps->end || !is_digit(*p)) {
      return NULL;
    }
    while (p < ps->end && is_digit(*p)) {
      p++;
    }
  }
  if (p < ps->end && (*p == 'e' || *p == 'E')) {
    integer = false;
    p++;
    if (p < ps->end && (*p == '+' || *p == '-')) {
      p++;
    }
    if (p >= ps->end || !is_digit(*p)) {
      return NULL;
    }
    while (p < ps->end && is_digit(*p)) {
      p++;
    }
  }
  emailval_json *v = new_value(ps, EMAILVAL_JSON_NUMBER);
  if (v == NULL) {
    return NULL;
  }
  v->num = ev_arena_strndup(ps->arena, (const char *)start, (size_t)(p - start));
  if (v->num == NULL) {
    ps->oom = true;
    return NULL;
  }
  if (integer) {
    /* accumulate negatively so that INT64_MIN fits */
    int64_t acc = 0;
    bool fits = true;
    for (const unsigned char *d = neg ? start + 1 : start; d < int_end; d++) {
      int digit = *d - '0';
      if (acc < (INT64_MIN + digit) / 10) {
        fits = false;
        break;
      }
      acc = acc * 10 - digit;
    }
    if (fits && !neg) {
      if (acc == INT64_MIN) {
        fits = false;
      } else {
        acc = -acc;
      }
    }
    v->is_int = fits;
    v->i = fits ? acc : 0;
  }
  ps->p = p;
  return v;
}

static bool literal(parser *ps, const char *word) {
  size_t n = strlen(word);
  if ((size_t)(ps->end - ps->p) < n || memcmp(ps->p, word, n) != 0) {
    return false;
  }
  ps->p += n;
  return true;
}

/* Turns the list into arrays in the arena. */
static bool finish_container(parser *ps, emailval_json *v, node *head, size_t count, bool object) {
  v->count = count;
  if (count == 0) {
    return true;
  }
  size_t bytes;
  if (!ev_mul(count, sizeof *v->items, &bytes)) {
    return false;
  }
  v->items = ev_arena_alloc(ps->arena, bytes);
  if (v->items == NULL) {
    ps->oom = true;
    return false;
  }
  if (object) {
    size_t kb, lb;
    if (!ev_mul(count, sizeof *v->keys, &kb) || !ev_mul(count, sizeof *v->key_lens, &lb)) {
      return false;
    }
    v->keys = ev_arena_alloc(ps->arena, kb);
    v->key_lens = ev_arena_alloc(ps->arena, lb);
    if (v->keys == NULL || v->key_lens == NULL) {
      ps->oom = true;
      return false;
    }
  }
  /* the list was built in reverse */
  size_t i = count;
  for (node *n = head; n != NULL; n = n->next) {
    i--;
    v->items[i] = n->value;
    if (object) {
      v->keys[i] = n->key;
      v->key_lens[i] = n->key_len;
    }
  }
  return true;
}

static const emailval_json *parse_container(parser *ps, int depth, bool object) {
  if (depth >= EV_JSON_MAX_DEPTH) {
    return NULL;
  }
  ps->p++; /* the opening bracket */
  emailval_json *v = new_value(ps, object ? EMAILVAL_JSON_OBJECT : EMAILVAL_JSON_ARRAY);
  if (v == NULL) {
    return NULL;
  }
  const unsigned char close = object ? '}' : ']';
  node *head = NULL;
  size_t count = 0;
  skip_ws(ps);
  if (ps->p < ps->end && *ps->p == close) {
    ps->p++;
    return v;
  }
  for (;;) {
    node *n = ev_arena_alloc(ps->arena, sizeof *n);
    if (n == NULL) {
      ps->oom = true;
      return NULL;
    }
    skip_ws(ps);
    if (object) {
      if (ps->p >= ps->end || *ps->p != '"' || !parse_string(ps, &n->key, &n->key_len)) {
        return NULL;
      }
      skip_ws(ps);
      if (ps->p >= ps->end || *ps->p != ':') {
        return NULL;
      }
      ps->p++;
    }
    n->value = parse_value(ps, depth + 1);
    if (n->value == NULL) {
      return NULL;
    }
    n->next = head;
    head = n;
    count++;
    skip_ws(ps);
    if (ps->p >= ps->end) {
      return NULL;
    }
    if (*ps->p == ',') {
      ps->p++;
      continue;
    }
    if (*ps->p == close) {
      ps->p++;
      break;
    }
    return NULL;
  }
  return finish_container(ps, v, head, count, object) ? v : NULL;
}

static const emailval_json *parse_value(parser *ps, int depth) {
  skip_ws(ps);
  if (ps->p >= ps->end) {
    return NULL;
  }
  switch (*ps->p) {
  case '{':
    return parse_container(ps, depth, true);
  case '[':
    return parse_container(ps, depth, false);
  case '"': {
    const char *s;
    size_t len;
    if (!parse_string(ps, &s, &len)) {
      return NULL;
    }
    emailval_json *v = new_value(ps, EMAILVAL_JSON_STRING);
    if (v != NULL) {
      v->str = s;
      v->str_len = len;
    }
    return v;
  }
  case 't':
  case 'f': {
    bool value = *ps->p == 't';
    if (!literal(ps, value ? "true" : "false")) {
      return NULL;
    }
    emailval_json *v = new_value(ps, EMAILVAL_JSON_BOOL);
    if (v != NULL) {
      v->boolean = value;
    }
    return v;
  }
  case 'n':
    return literal(ps, "null") ? new_value(ps, EMAILVAL_JSON_NULL) : NULL;
  default:
    return parse_number(ps);
  }
}

const emailval_json *ev_json_parse(ev_arena *arena, const char *text, size_t len, bool *oom) {
  parser ps = {(const unsigned char *)text, (const unsigned char *)text + len, arena, false};
  if (oom != NULL) {
    *oom = false;
  }
  if (text == NULL) {
    return NULL;
  }
  const emailval_json *v = parse_value(&ps, 0);
  if (v != NULL) {
    skip_ws(&ps);
    if (ps.p != ps.end) {
      v = NULL; /* trailing content */
    }
  }
  if (oom != NULL) {
    *oom = ps.oom;
  }
  return v;
}

/* ---- numbers ---- */

double ev_parse_double(const char *s, size_t len) {
  size_t i = 0;
  bool neg = false;
  if (i < len && (s[i] == '-' || s[i] == '+')) {
    neg = s[i] == '-';
    i++;
  }
  uint64_t mant = 0;
  int digits = 0;
  long exp10 = 0;
  for (; i < len && s[i] >= '0' && s[i] <= '9'; i++) {
    if (digits < 19) {
      mant = mant * 10 + (uint64_t)(s[i] - '0');
      if (mant != 0) {
        digits++;
      }
    } else {
      exp10++;
    }
  }
  if (i < len && s[i] == '.') {
    for (i++; i < len && s[i] >= '0' && s[i] <= '9'; i++) {
      if (digits < 19) {
        mant = mant * 10 + (uint64_t)(s[i] - '0');
        if (mant != 0) {
          digits++;
        }
        exp10--;
      }
    }
  }
  if (i < len && (s[i] == 'e' || s[i] == 'E')) {
    i++;
    bool eneg = false;
    if (i < len && (s[i] == '-' || s[i] == '+')) {
      eneg = s[i] == '-';
      i++;
    }
    long e = 0;
    for (; i < len && s[i] >= '0' && s[i] <= '9'; i++) {
      if (e < 100000) {
        e = e * 10 + (s[i] - '0');
      }
    }
    exp10 += eneg ? -e : e;
  }
  double v = (double)mant;
  if (exp10 > 0) {
    for (long k = 0; k < exp10 && k < 400; k++) {
      v *= 10.0;
    }
  } else {
    for (long k = 0; k > exp10 && k > -400; k--) {
      v /= 10.0;
    }
  }
  return neg ? -v : v;
}

/* ---- comparison and writing ---- */

static const emailval_json *member(const emailval_json *o, const char *key, size_t key_len) {
  const emailval_json *found = NULL;
  for (size_t i = 0; i < o->count; i++) {
    if (o->key_lens[i] == key_len && memcmp(o->keys[i], key, key_len) == 0) {
      found = o->items[i]; /* the last of a repeated name, as most readers do */
    }
  }
  return found;
}

bool ev_json_equal(const emailval_json *a, const emailval_json *b) {
  if (a == NULL || b == NULL) {
    return a == b;
  }
  if (a->type != b->type) {
    return false;
  }
  switch (a->type) {
  case EMAILVAL_JSON_NULL:
    return true;
  case EMAILVAL_JSON_BOOL:
    return a->boolean == b->boolean;
  case EMAILVAL_JSON_NUMBER:
    if (a->is_int && b->is_int) {
      return a->i == b->i;
    }
    return ev_streq(a->num, b->num) ||
           ev_parse_double(a->num, strlen(a->num)) == ev_parse_double(b->num, strlen(b->num));
  case EMAILVAL_JSON_STRING:
    return a->str_len == b->str_len && memcmp(a->str, b->str, a->str_len) == 0;
  case EMAILVAL_JSON_ARRAY:
    if (a->count != b->count) {
      return false;
    }
    for (size_t i = 0; i < a->count; i++) {
      if (!ev_json_equal(a->items[i], b->items[i])) {
        return false;
      }
    }
    return true;
  case EMAILVAL_JSON_OBJECT:
    if (a->count != b->count) {
      return false;
    }
    for (size_t i = 0; i < a->count; i++) {
      const emailval_json *other = member(b, a->keys[i], a->key_lens[i]);
      if (other == NULL || !ev_json_equal(member(a, a->keys[i], a->key_lens[i]), other)) {
        return false;
      }
    }
    return true;
  }
  return false;
}

void ev_json_write_string(ev_buf *b, const char *s, size_t len) {
  static const char hex[] = "0123456789abcdef";
  ev_buf_putc(b, '"');
  size_t run = 0; /* bytes copied as they are, flushed in one append */
  for (size_t i = 0; i < len; i++) {
    unsigned char c = (unsigned char)s[i];
    const char *esc = NULL;
    char u[7];
    switch (c) {
    case '"':
      esc = "\\\"";
      break;
    case '\\':
      esc = "\\\\";
      break;
    case '\b':
      esc = "\\b";
      break;
    case '\f':
      esc = "\\f";
      break;
    case '\n':
      esc = "\\n";
      break;
    case '\r':
      esc = "\\r";
      break;
    case '\t':
      esc = "\\t";
      break;
    default:
      if (c < 0x20) {
        u[0] = '\\';
        u[1] = 'u';
        u[2] = '0';
        u[3] = '0';
        u[4] = hex[c >> 4];
        u[5] = hex[c & 0xF];
        u[6] = '\0';
        esc = u;
      }
    }
    if (esc != NULL) {
      ev_buf_append(b, s + i - run, run);
      run = 0;
      ev_buf_puts(b, esc);
    } else {
      run++;
    }
  }
  ev_buf_append(b, s + len - run, run);
  ev_buf_putc(b, '"');
}

void ev_json_write(ev_buf *b, const emailval_json *v) {
  if (v == NULL) {
    ev_buf_puts(b, "null");
    return;
  }
  switch (v->type) {
  case EMAILVAL_JSON_NULL:
    ev_buf_puts(b, "null");
    return;
  case EMAILVAL_JSON_BOOL:
    ev_buf_puts(b, v->boolean ? "true" : "false");
    return;
  case EMAILVAL_JSON_NUMBER:
    ev_buf_puts(b, v->num);
    return;
  case EMAILVAL_JSON_STRING:
    ev_json_write_string(b, v->str, v->str_len);
    return;
  case EMAILVAL_JSON_ARRAY:
  case EMAILVAL_JSON_OBJECT: {
    bool object = v->type == EMAILVAL_JSON_OBJECT;
    ev_buf_putc(b, object ? '{' : '[');
    for (size_t i = 0; i < v->count; i++) {
      if (i > 0) {
        ev_buf_putc(b, ',');
      }
      if (object) {
        ev_json_write_string(b, v->keys[i], v->key_lens[i]);
        ev_buf_putc(b, ':');
      }
      ev_json_write(b, v->items[i]);
    }
    ev_buf_putc(b, object ? '}' : ']');
    return;
  }
  }
}

/* ---- public read API ---- */

emailval_json_type emailval_json_type_of(const emailval_json *value) {
  return value == NULL ? EMAILVAL_JSON_NULL : value->type;
}

const emailval_json *emailval_json_get(const emailval_json *object, const char *key) {
  if (object == NULL || key == NULL || object->type != EMAILVAL_JSON_OBJECT) {
    return NULL;
  }
  return member(object, key, strlen(key));
}

size_t emailval_json_size(const emailval_json *value) {
  if (value == NULL || (value->type != EMAILVAL_JSON_ARRAY && value->type != EMAILVAL_JSON_OBJECT)) {
    return 0;
  }
  return value->count;
}

const emailval_json *emailval_json_at(const emailval_json *value, size_t index) {
  if (index >= emailval_json_size(value)) {
    return NULL;
  }
  return value->items[index];
}

const char *emailval_json_key_at(const emailval_json *object, size_t index) {
  if (emailval_json_type_of(object) != EMAILVAL_JSON_OBJECT || index >= object->count) {
    return NULL;
  }
  return object->keys[index];
}

const char *emailval_json_string(const emailval_json *value, size_t *len) {
  if (value == NULL || value->type != EMAILVAL_JSON_STRING) {
    return NULL;
  }
  if (len != NULL) {
    *len = value->str_len;
  }
  return value->str;
}

bool emailval_json_int(const emailval_json *value, int64_t *out) {
  if (value == NULL || value->type != EMAILVAL_JSON_NUMBER || !value->is_int) {
    return false;
  }
  if (out != NULL) {
    *out = value->i;
  }
  return true;
}

bool emailval_json_double(const emailval_json *value, double *out) {
  if (value == NULL || value->type != EMAILVAL_JSON_NUMBER) {
    return false;
  }
  if (out != NULL) {
    *out = ev_parse_double(value->num, strlen(value->num));
  }
  return true;
}

bool emailval_json_bool(const emailval_json *value, bool *out) {
  if (value == NULL || value->type != EMAILVAL_JSON_BOOL) {
    return false;
  }
  if (out != NULL) {
    *out = value->boolean;
  }
  return true;
}
