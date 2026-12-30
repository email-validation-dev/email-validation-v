/*
 * SHA-256 (FIPS 180-4), HMAC-SHA256 (RFC 2104), a constant-time comparison and strict base64 (RFC 4648 §4), for
 * webhook signatures only. Private to the SDK; tests prove them against the FIPS 180-4 and RFC 4231 vectors.
 */
#include "internal.h"

#include <string.h>

static const uint32_t K[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
};

static uint32_t rotr(uint32_t x, unsigned n) { return (x >> n) | (x << (32 - n)); }

static void compress(uint32_t h[8], const unsigned char block[64]) {
  uint32_t w[64];
  for (unsigned i = 0; i < 16; i++) {
    w[i] = (uint32_t)block[4 * i] << 24 | (uint32_t)block[4 * i + 1] << 16 | (uint32_t)block[4 * i + 2] << 8 |
           (uint32_t)block[4 * i + 3];
  }
  for (unsigned i = 16; i < 64; i++) {
    uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
    uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
    w[i] = w[i - 16] + s0 + w[i - 7] + s1;
  }
  uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], k = h[7];
  for (unsigned i = 0; i < 64; i++) {
    uint32_t S1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25);
    uint32_t ch = (e & f) ^ (~e & g);
    uint32_t t1 = k + S1 + ch + K[i] + w[i];
    uint32_t S0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22);
    uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
    uint32_t t2 = S0 + maj;
    k = g;
    g = f;
    f = e;
    e = d + t1;
    d = c;
    c = b;
    b = a;
    a = t1 + t2;
  }
  h[0] += a;
  h[1] += b;
  h[2] += c;
  h[3] += d;
  h[4] += e;
  h[5] += f;
  h[6] += g;
  h[7] += k;
  ev_secure_zero(w, sizeof w);
}

void ev_sha256_init(ev_sha256 *s) {
  static const uint32_t iv[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                                 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
  memcpy(s->h, iv, sizeof iv);
  s->total = 0;
  s->used = 0;
}

void ev_sha256_update(ev_sha256 *s, const void *data, size_t len) {
  const unsigned char *p = data;
  s->total += (uint64_t)len;
  if (s->used > 0) {
    size_t take = 64 - s->used;
    if (take > len) {
      take = len;
    }
    memcpy(s->block + s->used, p, take);
    s->used += take;
    p += take;
    len -= take;
    if (s->used < 64) {
      return;
    }
    compress(s->h, s->block);
    s->used = 0;
  }
  while (len >= 64) {
    compress(s->h, p);
    p += 64;
    len -= 64;
  }
  if (len > 0) {
    memcpy(s->block, p, len);
    s->used = len;
  }
}

void ev_sha256_final(ev_sha256 *s, unsigned char out[EV_SHA256_LEN]) {
  uint64_t bits = s->total * 8;
  s->block[s->used++] = 0x80;
  if (s->used > 56) {
    memset(s->block + s->used, 0, 64 - s->used);
    compress(s->h, s->block);
    s->used = 0;
  }
  memset(s->block + s->used, 0, 56 - s->used);
  for (unsigned i = 0; i < 8; i++) {
    s->block[56 + i] = (unsigned char)(bits >> (56 - 8 * i));
  }
  compress(s->h, s->block);
  for (unsigned i = 0; i < 8; i++) {
    out[4 * i] = (unsigned char)(s->h[i] >> 24);
    out[4 * i + 1] = (unsigned char)(s->h[i] >> 16);
    out[4 * i + 2] = (unsigned char)(s->h[i] >> 8);
    out[4 * i + 3] = (unsigned char)s->h[i];
  }
  ev_secure_zero(s, sizeof *s);
}

void ev_sha256_digest(const void *data, size_t len, unsigned char out[EV_SHA256_LEN]) {
  ev_sha256 s;
  ev_sha256_init(&s);
  ev_sha256_update(&s, data, len);
  ev_sha256_final(&s, out);
}

void ev_hmac_init(ev_hmac *h, const unsigned char *key, size_t key_len) {
  unsigned char k[64];
  memset(k, 0, sizeof k);
  if (key_len > 64) {
    ev_sha256_digest(key, key_len, k); /* a key longer than a block is hashed first */
  } else if (key_len > 0) {
    memcpy(k, key, key_len);
  }
  unsigned char pad[64];
  for (unsigned i = 0; i < 64; i++) {
    pad[i] = (unsigned char)(k[i] ^ 0x36);
  }
  ev_sha256_init(&h->inner);
  ev_sha256_update(&h->inner, pad, sizeof pad);
  for (unsigned i = 0; i < 64; i++) {
    pad[i] = (unsigned char)(k[i] ^ 0x5c);
  }
  ev_sha256_init(&h->outer);
  ev_sha256_update(&h->outer, pad, sizeof pad);
  ev_secure_zero(k, sizeof k);
  ev_secure_zero(pad, sizeof pad);
}

void ev_hmac_update(ev_hmac *h, const void *data, size_t len) { ev_sha256_update(&h->inner, data, len); }

void ev_hmac_final(ev_hmac *h, unsigned char out[EV_SHA256_LEN]) {
  unsigned char inner[EV_SHA256_LEN];
  ev_sha256_final(&h->inner, inner);
  ev_sha256_update(&h->outer, inner, sizeof inner);
  ev_sha256_final(&h->outer, out);
  ev_secure_zero(inner, sizeof inner);
}

void ev_hmac_sha256(const unsigned char *key, size_t key_len, const void *data, size_t len,
                    unsigned char out[EV_SHA256_LEN]) {
  ev_hmac h;
  ev_hmac_init(&h, key, key_len);
  ev_hmac_update(&h, data, len);
  ev_hmac_final(&h, out);
}

bool ev_ct_equal(const unsigned char *a, size_t a_len, const unsigned char *b, size_t b_len) {
  if (a_len != b_len) {
    return false; /* lengths are public (a MAC is always 32 bytes) */
  }
  volatile unsigned char diff = 0;
  for (size_t i = 0; i < a_len; i++) {
    diff = (unsigned char)(diff | (a[i] ^ b[i]));
  }
  return diff == 0;
}

void ev_secure_zero(void *p, size_t len) {
  volatile unsigned char *v = p;
  while (len-- > 0) {
    *v++ = 0;
  }
}

/* ---- base64 ---- */

static const char B64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

static int b64_value(unsigned char c) {
  if (c >= 'A' && c <= 'Z') {
    return c - 'A';
  }
  if (c >= 'a' && c <= 'z') {
    return c - 'a' + 26;
  }
  if (c >= '0' && c <= '9') {
    return c - '0' + 52;
  }
  if (c == '+') {
    return 62;
  }
  if (c == '/') {
    return 63;
  }
  return -1;
}

size_t ev_base64_max_decoded(size_t len) { return len / 4 * 3; }

bool ev_base64_decode(const char *in, size_t len, unsigned char *out, size_t *out_len) {
  if (len % 4 != 0) {
    return false; /* padding is required */
  }
  size_t n = 0;
  for (size_t i = 0; i < len; i += 4) {
    bool last = i + 4 == len;
    int v[4];
    for (size_t j = 0; j < 4; j++) {
      unsigned char c = (unsigned char)in[i + j];
      if (c == '=' && last && j >= 2) {
        v[j] = -2;
      } else {
        v[j] = b64_value(c);
        if (v[j] < 0) {
          return false;
        }
      }
    }
    if (v[2] == -2 && v[3] != -2) {
      return false; /* "x=" followed by a character */
    }
    uint32_t bits = (uint32_t)v[0] << 18 | (uint32_t)v[1] << 12;
    /* Trailing bits that are not zero are accepted, as the other official SDKs' decoders do. */
    if (v[2] == -2) {
      out[n++] = (unsigned char)(bits >> 16);
      continue;
    }
    bits |= (uint32_t)v[2] << 6;
    if (v[3] == -2) {
      out[n++] = (unsigned char)(bits >> 16);
      out[n++] = (unsigned char)(bits >> 8);
      continue;
    }
    bits |= (uint32_t)v[3];
    out[n++] = (unsigned char)(bits >> 16);
    out[n++] = (unsigned char)(bits >> 8);
    out[n++] = (unsigned char)bits;
  }
  *out_len = n;
  return true;
}

void ev_base64_encode(const unsigned char *in, size_t len, ev_buf *out) {
  for (size_t i = 0; i < len; i += 3) {
    size_t rest = len - i;
    uint32_t bits = (uint32_t)in[i] << 16;
    if (rest > 1) {
      bits |= (uint32_t)in[i + 1] << 8;
    }
    if (rest > 2) {
      bits |= (uint32_t)in[i + 2];
    }
    char q[4];
    q[0] = B64[(bits >> 18) & 0x3F];
    q[1] = B64[(bits >> 12) & 0x3F];
    q[2] = rest > 1 ? B64[(bits >> 6) & 0x3F] : '=';
    q[3] = rest > 2 ? B64[bits & 0x3F] : '=';
    ev_buf_append(out, q, 4);
  }
}
