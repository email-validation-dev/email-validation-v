/* Allocation: the allocator hook, emailval_free-able blocks, arenas and byte buffers. */
#include "internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void *default_alloc(void *ctx, size_t size) {
  (void)ctx;
  return malloc(size);
}

static void default_free(void *ctx, void *ptr) {
  (void)ctx;
  free(ptr);
}

const emailval_allocator ev_default_allocator = {default_alloc, default_free, NULL};

const emailval_allocator *ev_alloc_or_default(const emailval_allocator *a) {
  return (a != NULL && a->alloc != NULL && a->free != NULL) ? a : &ev_default_allocator;
}

bool ev_add(size_t a, size_t b, size_t *out) {
  if (a > SIZE_MAX - b) {
    return false;
  }
  *out = a + b;
  return true;
}

bool ev_mul(size_t a, size_t b, size_t *out) {
  if (a != 0 && b > SIZE_MAX / a) {
    return false;
  }
  *out = a * b;
  return true;
}

/* The header in front of every emailval_free-able block; its size keeps the block aligned for any type. */
typedef union ev_header {
  const emailval_allocator *a;
  max_align_t align;
} ev_header;

void *ev_alloc(const emailval_allocator *a, size_t size) {
  a = ev_alloc_or_default(a);
  size_t total;
  if (!ev_add(size, sizeof(ev_header), &total)) {
    return NULL;
  }
  ev_header *h = a->alloc(a->ctx, total);
  if (h == NULL) {
    return NULL;
  }
  h->a = a;
  return h + 1;
}

void *ev_calloc(const emailval_allocator *a, size_t count, size_t size) {
  size_t total;
  if (!ev_mul(count, size, &total)) {
    return NULL;
  }
  void *p = ev_alloc(a, total);
  if (p != NULL) {
    memset(p, 0, total);
  }
  return p;
}

void emailval_free(void *ptr) {
  if (ptr == NULL) {
    return;
  }
  ev_header *h = (ev_header *)ptr - 1;
  const emailval_allocator *a = h->a;
  a->free(a->ctx, h);
}

/* ---- arena ---- */

typedef struct ev_block {
  struct ev_block *next;
  size_t cap;
  size_t used;
  max_align_t data[];
} ev_block;

struct ev_arena {
  const emailval_allocator *a;
  ev_block *head;
};

#define EV_ARENA_MIN_BLOCK ((size_t)4096)

ev_arena *ev_arena_new(const emailval_allocator *a) {
  a = ev_alloc_or_default(a);
  ev_arena *arena = a->alloc(a->ctx, sizeof(ev_arena));
  if (arena == NULL) {
    return NULL;
  }
  arena->a = a;
  arena->head = NULL;
  return arena;
}

void ev_arena_free(ev_arena *arena) {
  if (arena == NULL) {
    return;
  }
  const emailval_allocator *a = arena->a;
  ev_block *b = arena->head;
  while (b != NULL) {
    ev_block *next = b->next;
    a->free(a->ctx, b);
    b = next;
  }
  a->free(a->ctx, arena);
}

const emailval_allocator *ev_arena_allocator(const ev_arena *arena) { return arena->a; }

void *ev_arena_alloc(ev_arena *arena, size_t size) {
  const size_t align = sizeof(max_align_t);
  size_t rounded;
  if (!ev_add(size, align - 1, &rounded)) {
    return NULL;
  }
  rounded -= rounded % align;
  if (rounded == 0) {
    rounded = align;
  }
  ev_block *b = arena->head;
  if (b == NULL || b->cap - b->used < rounded) {
    size_t cap = rounded > EV_ARENA_MIN_BLOCK ? rounded : EV_ARENA_MIN_BLOCK;
    size_t total;
    if (!ev_add(cap, sizeof(ev_block), &total)) {
      return NULL;
    }
    ev_block *nb = arena->a->alloc(arena->a->ctx, total);
    if (nb == NULL) {
      return NULL;
    }
    nb->cap = cap;
    nb->used = 0;
    nb->next = arena->head;
    arena->head = nb;
    b = nb;
  }
  unsigned char *p = (unsigned char *)b->data + b->used;
  b->used += rounded;
  memset(p, 0, rounded);
  return p;
}

char *ev_arena_strndup(ev_arena *arena, const char *s, size_t len) {
  size_t total;
  if (!ev_add(len, 1, &total)) {
    return NULL;
  }
  char *p = ev_arena_alloc(arena, total);
  if (p == NULL) {
    return NULL;
  }
  if (len > 0) {
    memcpy(p, s, len);
  }
  p[len] = '\0';
  return p;
}

char *ev_arena_strdup(ev_arena *arena, const char *s) { return ev_arena_strndup(arena, s, strlen(s)); }

typedef union ev_model_prefix {
  ev_arena *arena;
  max_align_t align;
} ev_model_prefix;

void *ev_model_new(const emailval_allocator *a, size_t size, ev_arena **arena_out) {
  ev_arena *arena = ev_arena_new(a);
  if (arena == NULL) {
    return NULL;
  }
  size_t total;
  ev_model_prefix *p = NULL;
  if (ev_add(size, sizeof(ev_model_prefix), &total)) {
    p = ev_arena_alloc(arena, total);
  }
  if (p == NULL) {
    ev_arena_free(arena);
    return NULL;
  }
  p->arena = arena;
  *arena_out = arena;
  return p + 1;
}

ev_arena *ev_model_arena(const void *model) { return ((const ev_model_prefix *)model - 1)->arena; }

void ev_model_free(void *model) {
  if (model != NULL) {
    ev_arena_free(ev_model_arena(model));
  }
}

/* ---- buffer ---- */

void ev_buf_init(ev_buf *b, const emailval_allocator *a) {
  b->a = ev_alloc_or_default(a);
  b->data = NULL;
  b->len = 0;
  b->cap = 0;
  b->failed = false;
}

void ev_buf_free(ev_buf *b) {
  emailval_free(b->data);
  b->data = NULL;
  b->len = 0;
  b->cap = 0;
}

bool ev_buf_reserve(ev_buf *b, size_t extra) {
  if (b->failed) {
    return false;
  }
  size_t need;
  /* one more byte for the terminating NUL */
  if (!ev_add(b->len, extra, &need) || !ev_add(need, 1, &need)) {
    b->failed = true;
    return false;
  }
  if (need <= b->cap) {
    return true;
  }
  size_t cap = b->cap < 64 ? 64 : b->cap;
  while (cap < need) {
    if (cap > SIZE_MAX / 2) {
      cap = need;
      break;
    }
    cap *= 2;
  }
  unsigned char *data = ev_alloc(b->a, cap);
  if (data == NULL) {
    b->failed = true;
    return false;
  }
  if (b->len > 0) {
    memcpy(data, b->data, b->len);
  }
  data[b->len] = '\0';
  emailval_free(b->data);
  b->data = data;
  b->cap = cap;
  return true;
}

void ev_buf_append(ev_buf *b, const void *data, size_t len) {
  if (!ev_buf_reserve(b, len)) {
    return;
  }
  if (len > 0) {
    memcpy(b->data + b->len, data, len);
  }
  b->len += len;
  b->data[b->len] = '\0';
}

void ev_buf_puts(ev_buf *b, const char *s) { ev_buf_append(b, s, strlen(s)); }

void ev_buf_putc(ev_buf *b, char c) { ev_buf_append(b, &c, 1); }

void ev_buf_put_i64(ev_buf *b, int64_t v) {
  char tmp[24];
  size_t n = 0;
  /* digits of the magnitude, computed in unsigned to cover INT64_MIN */
  uint64_t u = v < 0 ? (uint64_t)0 - (uint64_t)v : (uint64_t)v;
  do {
    tmp[n++] = (char)('0' + (int)(u % 10));
    u /= 10;
  } while (u != 0);
  if (v < 0) {
    tmp[n++] = '-';
  }
  char out[24];
  for (size_t i = 0; i < n; i++) {
    out[i] = tmp[n - 1 - i];
  }
  ev_buf_append(b, out, n);
}

char *ev_buf_take(ev_buf *b, size_t *len) {
  if (b->failed) {
    ev_buf_free(b);
    return NULL;
  }
  if (b->data == NULL && !ev_buf_reserve(b, 0)) {
    return NULL;
  }
  char *out = (char *)b->data;
  out[b->len] = '\0';
  if (len != NULL) {
    *len = b->len;
  }
  b->data = NULL;
  b->len = 0;
  b->cap = 0;
  return out;
}

/* ---- strings ---- */

size_t ev_strlcpy(char *dst, const char *src, size_t size) {
  size_t len = strlen(src);
  if (size > 0) {
    size_t n = len < size - 1 ? len : size - 1;
    memcpy(dst, src, n);
    dst[n] = '\0';
  }
  return len;
}

size_t ev_snprintf(char *buf, size_t size, const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  char dummy[1];
  int n = vsnprintf(size > 0 ? buf : dummy, size > 0 ? size : sizeof dummy, fmt, ap);
  va_end(ap);
  return n < 0 ? 0 : (size_t)n;
}

bool ev_streq(const char *a, const char *b) { return a != NULL && b != NULL && strcmp(a, b) == 0; }

static char lower(char c) { return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c; }

bool ev_strieq(const char *a, const char *b) {
  if (a == NULL || b == NULL) {
    return false;
  }
  for (; *a != '\0' && *b != '\0'; a++, b++) {
    if (lower(*a) != lower(*b)) {
      return false;
    }
  }
  return *a == *b;
}

bool ev_is_digits(const char *s, size_t len) {
  if (len == 0) {
    return false;
  }
  for (size_t i = 0; i < len; i++) {
    if (s[i] < '0' || s[i] > '9') {
      return false;
    }
  }
  return true;
}
