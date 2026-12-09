#pragma once
/* Raw deflate (RFC 1951) for the install image's payload on the boards whose bootloader writes one image from the
   app start (Nordic DFU): packed with deflate (tools/lzpack.py --deflate), bank A's image fits beside the stub with
   room to spare (~6 KB more than lz_unpack.h's format). Same sink as lz_unpack.h: output goes straight to flash, and
   a match reads back what's already there. Everything on the stack or const (the stub has no .data or .bss); every
   count is checked, so a damaged stream fails instead of writing past the image. tools/lzcheck.c runs this same code
   on the build host against every image; doorman/test/inflate_test.py fuzzes it against zlib.

   Payload: u32 DF_MAGIC, u32 unpacked size, u32 CRC-32 of the unpacked image (bank_crc32), u32 stream length,
   then the raw deflate stream (padded to a whole word). */
#include <stdint.h>
#include "lz_unpack.h"                                     /* lz_sink_t */

#define DF_MAGIC 0x4644484Fu   /* "OHDF" */

typedef struct {
  const uint8_t *in; uint32_t inlen, incnt, bitbuf, bitcnt;
  uint32_t out, outlen; const lz_sink_t *k; int err;
} inf_t;
typedef struct { uint16_t count[16]; uint16_t *symbol; } inf_huff_t;

static uint32_t inf_bits(inf_t *s, uint32_t need)
{
  uint32_t val = s->bitbuf;
  while (s->bitcnt < need) {
    if (s->incnt >= s->inlen) { s->err = 1; return 0; }
    val |= (uint32_t)s->in[s->incnt++] << s->bitcnt;
    s->bitcnt += 8;
  }
  s->bitbuf = need < 32 ? val >> need : 0;
  s->bitcnt -= need;
  return need ? val & ((1u << need) - 1u) : 0;
}
/* The canonical code from code lengths; < 0: over-subscribed (a valid stream never is). */
static int inf_build(inf_huff_t *h, const uint8_t *length, int n)
{
  uint16_t offs[16];
  for (int len = 0; len < 16; len++) h->count[len] = 0;
  for (int sym = 0; sym < n; sym++) h->count[length[sym]]++;
  if (h->count[0] == n) return 0;                          /* no codes: decoding with it fails */
  int left = 1;
  for (int len = 1; len < 16; len++) { left <<= 1; left -= h->count[len]; if (left < 0) return -1; }
  offs[1] = 0;
  for (int len = 1; len < 15; len++) offs[len + 1] = (uint16_t)(offs[len] + h->count[len]);
  for (int sym = 0; sym < n; sym++) if (length[sym]) h->symbol[offs[length[sym]]++] = (uint16_t)sym;
  return left;
}
static int inf_decode(inf_t *s, const inf_huff_t *h)
{
  int code = 0, first = 0, index = 0;
  for (int len = 1; len < 16; len++) {
    code |= (int)inf_bits(s, 1);
    if (s->err) return -1;
    const int count = h->count[len];
    if (code - count < first) return h->symbol[index + (code - first)];
    index += count; first += count; first <<= 1; code <<= 1;
  }
  return -1;                                               /* ran out of codes */
}
static int inf_codes(inf_t *s, const inf_huff_t *lc, const inf_huff_t *dc)
{
  static const uint16_t lbase[29] = { 3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83,
                                      99, 115, 131, 163, 195, 227, 258 };
  static const uint8_t lext[29] = { 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0 };
  static const uint16_t dbase[30] = { 1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769,
                                      1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577 };
  static const uint8_t dext[30] = { 0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11,
                                    12, 12, 13, 13 };
  for (;;) {
    int sym = inf_decode(s, lc);
    if (sym < 0) return -1;
    if (sym < 256) {
      if (s->out >= s->outlen) return -1;
      s->k->put(s->k->ctx, (uint8_t)sym); s->out++;
    } else if (sym == 256) {
      return 0;
    } else {
      sym -= 257;
      if (sym >= 29) return -1;
      const uint32_t len = lbase[sym] + inf_bits(s, lext[sym]);
      const int ds = inf_decode(s, dc);
      if (ds < 0 || ds >= 30) return -1;
      const uint32_t dist = dbase[ds] + inf_bits(s, dext[ds]);
      if (s->err || dist > s->out || len > s->outlen - s->out) return -1;
      for (uint32_t i = 0; i < len; i++, s->out++) s->k->put(s->k->ctx, s->k->get(s->k->ctx, s->out - dist));
    }
  }
}
static int inf_stored(inf_t *s)
{
  s->bitbuf = 0; s->bitcnt = 0;                            /* to a byte boundary */
  if (s->inlen - s->incnt < 4) return -1;
  const uint32_t len = (uint32_t)s->in[s->incnt] | (uint32_t)s->in[s->incnt + 1] << 8;
  const uint32_t nlen = (uint32_t)s->in[s->incnt + 2] | (uint32_t)s->in[s->incnt + 3] << 8;
  s->incnt += 4;
  if (len != (~nlen & 0xFFFFu) || len > s->inlen - s->incnt || len > s->outlen - s->out) return -1;
  for (uint32_t i = 0; i < len; i++, s->out++) s->k->put(s->k->ctx, s->in[s->incnt++]);
  return 0;
}
static int inf_fixed(inf_t *s)
{
  uint8_t lengths[288 + 30];
  uint16_t lsym[288], dsym[30];
  inf_huff_t lc, dc;                                       /* (no initializer: the stub has no memset) */
  lc.symbol = lsym; dc.symbol = dsym;
  int i = 0;
  for (; i < 144; i++) lengths[i] = 8;
  for (; i < 256; i++) lengths[i] = 9;
  for (; i < 280; i++) lengths[i] = 7;
  for (; i < 288; i++) lengths[i] = 8;
  for (i = 0; i < 30; i++) lengths[288 + i] = 5;
  inf_build(&lc, lengths, 288);
  inf_build(&dc, lengths + 288, 30);
  return inf_codes(s, &lc, &dc);
}
static int inf_dynamic(inf_t *s)
{
  static const uint8_t order[19] = { 16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15 };
  uint8_t lengths[286 + 30];
  uint16_t lsym[286], dsym[30];
  inf_huff_t lc, dc;                                       /* (no initializer: the stub has no memset) */
  lc.symbol = lsym; dc.symbol = dsym;
  const uint32_t nlen = inf_bits(s, 5) + 257, ndist = inf_bits(s, 5) + 1, ncode = inf_bits(s, 4) + 4;
  if (s->err || nlen > 286 || ndist > 30) return -1;
  uint32_t i = 0;
  for (; i < ncode; i++) lengths[order[i]] = (uint8_t)inf_bits(s, 3);
  for (; i < 19; i++) lengths[order[i]] = 0;
  if (s->err || inf_build(&lc, lengths, 19) != 0) return -1;   /* the code-length code must be complete */
  for (i = 0; i < nlen + ndist;) {
    int sym = inf_decode(s, &lc);
    if (sym < 0) return -1;
    if (sym < 16) { lengths[i++] = (uint8_t)sym; continue; }
    uint8_t v = 0;
    uint32_t rep;
    if (sym == 16) { if (i == 0) return -1; v = lengths[i - 1]; rep = 3 + inf_bits(s, 2); }
    else if (sym == 17) rep = 3 + inf_bits(s, 3);
    else rep = 11 + inf_bits(s, 7);
    if (s->err || i + rep > nlen + ndist) return -1;
    while (rep--) lengths[i++] = v;
  }
  if (lengths[256] == 0) return -1;                        /* no end-of-block code */
  const int el = inf_build(&lc, lengths, (int)nlen);
  if (el < 0 || (el > 0 && nlen - lc.count[0] != 1)) return -1;    /* incomplete only for a single code */
  const int ed = inf_build(&dc, lengths + nlen, (int)ndist);
  if (ed < 0 || (ed > 0 && ndist - dc.count[0] != 1)) return -1;
  return inf_codes(s, &lc, &dc);
}
/* Unpacks the raw deflate stream (n bytes) into exactly raw bytes; 0 on a malformed stream or a size mismatch. */
static int inflate_raw(const uint8_t *in, uint32_t n, uint32_t raw, const lz_sink_t *k)
{
  inf_t s = { in, n, 0, 0, 0, 0, raw, k, 0 };
  uint32_t last;
  do {
    last = inf_bits(&s, 1);
    const uint32_t type = inf_bits(&s, 2);
    if (s.err) return 0;
    const int r = type == 0 ? inf_stored(&s) : type == 1 ? inf_fixed(&s) : type == 2 ? inf_dynamic(&s) : -1;
    if (r || s.err) return 0;
  } while (!last);
  return s.out == raw;
}
