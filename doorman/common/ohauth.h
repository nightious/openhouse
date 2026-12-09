/* Dongle <-> device link keys (ai/doorman/link-keys.md).

   A device radio and the dongle it's paired to share a 128-bit key. Once a device has one, what changes it for
   good over the air (a radio update, the bootloader) comes only in POLLs that carry a valid tag under that key;
   everyday downlink (feature reports, commands) needs none, so the slow nRF51 radios never check a tag while
   tracking. Over USB nothing changes.

   The key: the dongle derives each device's key from a secret of its own (its id, an epoch that goes up on every
   handout) and hands it over plainly ('w') when the device has none (the first time it joins with this firmware)
   or just paired: someone recording the air at that moment could learn it. The device keeps it, and locks it once
   the dongle's tagged 'k' shows the dongle kept it too.

   POLL with protected downlink, keyed device: the first frame is [OHAUTH_FRAME_LEN][DML_AUTH][ctr u32][tag x8],
   tag = SipHash-2-4(key, "ohD1" nonce ctr slot frames-after-it). ctr counts up within a session; nonce is the
   device's, new at every join (its 'N' frame), so nothing recorded replays.

   Air updater frames (DML_AIR_UPD):
     device -> dongle  'N' nonce[8] flags [tag8 = SipHash(key, "ohN1" nonce flags), keyed only]
     dongle -> device  'n'                    say 'N' again
     dongle -> device  'w' key[16]            a key (pending on both ends until the device's tagged 'N')
     dongle -> device  'k'                    tagged, nothing else: the dongle kept the key (the device locks it) */
#pragma once
#include <stdint.h>
#include <string.h>

#define DML_AUTH          0xF1u           /* downlink frame op: the POLL's tag */
#define OHAUTH_FRAME_LEN  13u             /* DML_AUTH + ctr[4] + tag[8] */
#define OHAUTH_N_LEN      11u             /* 'N' frame without its tag: F0 'N' nonce[8] flags */
enum {
  OHAUTH_F_KEYED = 0x01,                  /* 'N' flags: has a key (and the tag follows) */
  OHAUTH_F_KEYABLE = 0x02,                /* takes a key now (none yet, not locked yet, or just paired) */
  OHAUTH_F_READY = 0x04,                  /* (always with KEYABLE now; an older radio's exchange key was ready) */
  OHAUTH_F_REJECTED = 0x08,               /* refused a downlink since its last 'N' (a bad or missing tag) */
};
#define OHAUTH_PAIR_WINDOW_MS 60000u      /* after pairing: a new key is taken (device) / handed out (dongle) */

/* ---- SipHash-2-4 (Aumasson, Bernstein), 64-bit output ---- */
#define OHAUTH_ROTL(x, b) (uint64_t)(((x) << (b)) | ((x) >> (64 - (b))))
#define OHAUTH_SIPROUND do { \
    v0 += v1; v1 = OHAUTH_ROTL(v1, 13); v1 ^= v0; v0 = OHAUTH_ROTL(v0, 32); \
    v2 += v3; v3 = OHAUTH_ROTL(v3, 16); v3 ^= v2; \
    v0 += v3; v3 = OHAUTH_ROTL(v3, 21); v3 ^= v0; \
    v2 += v1; v1 = OHAUTH_ROTL(v1, 17); v1 ^= v2; v2 = OHAUTH_ROTL(v2, 32); } while (0)
static inline uint64_t ohauth_le64(const uint8_t *p)
{
  uint64_t v = 0;
  for (int i = 7; i >= 0; i--) v = v << 8 | p[i];
  return v;
}
typedef struct { uint64_t v0, v1, v2, v3; uint8_t buf[8]; uint32_t n; } ohauth_sip_t;
static inline void ohauth_sip_init(ohauth_sip_t *s, const uint8_t key[16])
{
  const uint64_t k0 = ohauth_le64(key), k1 = ohauth_le64(key + 8);
  s->v0 = 0x736f6d6570736575ull ^ k0; s->v1 = 0x646f72616e646f6dull ^ k1;
  s->v2 = 0x6c7967656e657261ull ^ k0; s->v3 = 0x7465646279746573ull ^ k1;
  s->n = 0;
}
__attribute__((noinline, unused)) static void ohauth_sip_block(ohauth_sip_t *s, uint64_t m)
{
  uint64_t v0 = s->v0, v1 = s->v1, v2 = s->v2, v3 = s->v3;
  v3 ^= m; OHAUTH_SIPROUND; OHAUTH_SIPROUND; v0 ^= m;
  s->v0 = v0; s->v1 = v1; s->v2 = v2; s->v3 = v3;
}
__attribute__((noinline, unused)) static void ohauth_sip_update(ohauth_sip_t *s, const uint8_t *p, uint32_t len)
{
  for (uint32_t i = 0; i < len; i++) {
    s->buf[s->n++ & 7] = p[i];
    if ((s->n & 7) == 0) ohauth_sip_block(s, ohauth_le64(s->buf));
  }
}
static inline void ohauth_sip_final(ohauth_sip_t *s, uint8_t out[8])
{
  uint8_t last[8] = { 0 };
  const uint32_t r = s->n & 7;
  for (uint32_t i = 0; i < r; i++) last[i] = s->buf[i];
  last[7] = (uint8_t)s->n;
  ohauth_sip_block(s, ohauth_le64(last));
  uint64_t v0 = s->v0, v1 = s->v1, v2 = s->v2 ^ 0xff, v3 = s->v3;
  OHAUTH_SIPROUND; OHAUTH_SIPROUND; OHAUTH_SIPROUND; OHAUTH_SIPROUND;
  const uint64_t h = v0 ^ v1 ^ v2 ^ v3;
  for (int i = 0; i < 8; i++) out[i] = (uint8_t)(h >> (8 * i));
}
static inline int ohauth_eq8(const uint8_t *a, const uint8_t *b)   /* constant time */
{
  uint8_t d = 0;
  for (int i = 0; i < 8; i++) d |= (uint8_t)(a[i] ^ b[i]);
  return d == 0;
}

/* The POLL tag: over everything after the auth frame (the rest of the POLL's frames). */
__attribute__((noinline, unused)) static void ohauth_poll_tag(const uint8_t key[16], const uint8_t nonce[8], uint32_t ctr, uint8_t slot,
                                   const uint8_t *frames, uint32_t n, uint8_t tag[8])
{
  ohauth_sip_t s;
  ohauth_sip_init(&s, key);
  const uint8_t head[17] = { 'o', 'h', 'D', '1', nonce[0], nonce[1], nonce[2], nonce[3], nonce[4], nonce[5],
                             nonce[6], nonce[7], (uint8_t)ctr, (uint8_t)(ctr >> 8), (uint8_t)(ctr >> 16),
                             (uint8_t)(ctr >> 24), slot };
  ohauth_sip_update(&s, head, sizeof head);
  ohauth_sip_update(&s, frames, n);
  ohauth_sip_final(&s, tag);
}
/* The 'N' tag: the device has the key (and this nonce and these flags are its). */
__attribute__((noinline, unused)) static void ohauth_n_tag(const uint8_t key[16], const uint8_t nonce[8], uint8_t flags, uint8_t tag[8])
{
  ohauth_sip_t s;
  ohauth_sip_init(&s, key);
  const uint8_t m[13] = { 'o', 'h', 'N', '1', nonce[0], nonce[1], nonce[2], nonce[3], nonce[4], nonce[5],
                          nonce[6], nonce[7], flags };
  ohauth_sip_update(&s, m, sizeof m);
  ohauth_sip_final(&s, tag);
}

/* ---- BLAKE2s (RFC 7693): small on a Cortex-M0, where BLAKE2b's 64-bit words cost 16 KB ---- */
typedef struct { uint32_t h[8], t, n; uint8_t b[64]; uint8_t out; } ohauth_b2s_t;
static const uint32_t ohauth_b2s_iv[8] = { 0x6A09E667u, 0xBB67AE85u, 0x3C6EF372u, 0xA54FF53Au,
                                           0x510E527Fu, 0x9B05688Cu, 0x1F83D9ABu, 0x5BE0CD19u };
static const uint8_t ohauth_b2s_sigma[10][16] = {
  { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15 }, { 14, 10, 4, 8, 9, 15, 13, 6, 1, 12, 0, 2, 11, 7, 5, 3 },
  { 11, 8, 12, 0, 5, 2, 15, 13, 10, 14, 3, 6, 7, 1, 9, 4 }, { 7, 9, 3, 1, 13, 12, 11, 14, 2, 6, 5, 10, 4, 0, 15, 8 },
  { 9, 0, 5, 7, 2, 4, 10, 15, 14, 1, 11, 12, 6, 8, 3, 13 }, { 2, 12, 6, 10, 0, 11, 8, 3, 4, 13, 7, 5, 15, 14, 1, 9 },
  { 12, 5, 1, 15, 14, 13, 4, 10, 0, 7, 6, 3, 9, 2, 8, 11 }, { 13, 11, 7, 14, 12, 1, 3, 9, 5, 0, 15, 4, 8, 6, 2, 10 },
  { 6, 15, 14, 9, 11, 3, 0, 8, 12, 2, 13, 7, 1, 4, 10, 5 }, { 10, 2, 8, 4, 7, 6, 1, 5, 15, 11, 9, 14, 3, 12, 13, 0 } };
static inline uint32_t ohauth_rotr32(uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }
__attribute__((noinline, unused)) static void ohauth_b2s_compress(ohauth_b2s_t *c, int last)
{
  uint32_t v[16], m[16];
  for (int i = 0; i < 8; i++) { v[i] = c->h[i]; v[i + 8] = ohauth_b2s_iv[i]; }
  v[12] ^= c->t;                                           /* (inputs here stay far below 4 GB: t's high word is 0) */
  if (last) v[14] = ~v[14];
  for (int i = 0; i < 16; i++) m[i] = (uint32_t)c->b[4 * i] | (uint32_t)c->b[4 * i + 1] << 8 |
                                      (uint32_t)c->b[4 * i + 2] << 16 | (uint32_t)c->b[4 * i + 3] << 24;
  for (int r = 0; r < 10; r++) {
    const uint8_t *s = ohauth_b2s_sigma[r];
    for (int g = 0; g < 8; g++) {
      static const uint8_t idx[8][4] = { { 0, 4, 8, 12 }, { 1, 5, 9, 13 }, { 2, 6, 10, 14 }, { 3, 7, 11, 15 },
                                         { 0, 5, 10, 15 }, { 1, 6, 11, 12 }, { 2, 7, 8, 13 }, { 3, 4, 9, 14 } };
      const int a = idx[g][0], b = idx[g][1], cc = idx[g][2], d = idx[g][3];
      v[a] = v[a] + v[b] + m[s[2 * g]];     v[d] = ohauth_rotr32(v[d] ^ v[a], 16);
      v[cc] = v[cc] + v[d];                 v[b] = ohauth_rotr32(v[b] ^ v[cc], 12);
      v[a] = v[a] + v[b] + m[s[2 * g + 1]]; v[d] = ohauth_rotr32(v[d] ^ v[a], 8);
      v[cc] = v[cc] + v[d];                 v[b] = ohauth_rotr32(v[b] ^ v[cc], 7);
    }
  }
  for (int i = 0; i < 8; i++) c->h[i] ^= v[i] ^ v[i + 8];
}
__attribute__((noinline, unused)) static void ohauth_b2s_update(ohauth_b2s_t *c, const uint8_t *p, uint32_t n)
{
  for (uint32_t i = 0; i < n; i++) {
    if (c->n == 64) { c->t += 64; ohauth_b2s_compress(c, 0); c->n = 0; }
    c->b[c->n++] = p[i];
  }
}
__attribute__((unused)) static void ohauth_b2s_init(ohauth_b2s_t *c, uint8_t outlen, const uint8_t *key, uint8_t keylen)
{
  for (int i = 0; i < 8; i++) c->h[i] = ohauth_b2s_iv[i];
  c->h[0] ^= 0x01010000u ^ ((uint32_t)keylen << 8) ^ outlen;
  c->t = 0; c->n = 0; c->out = outlen;
  if (keylen) { uint8_t blk[64] = { 0 }; memcpy(blk, key, keylen); ohauth_b2s_update(c, blk, 64); }
}
__attribute__((unused)) static void ohauth_b2s_final(ohauth_b2s_t *c, uint8_t *out)
{
  c->t += c->n;
  while (c->n < 64) c->b[c->n++] = 0;
  ohauth_b2s_compress(c, 1);
  for (int i = 0; i < c->out; i++) out[i] = (uint8_t)(c->h[i >> 2] >> (8 * (i & 3)));
}
