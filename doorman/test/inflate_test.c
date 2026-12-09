/* The stub's inflate (dongle-fw/src/inflate.h) on the host, for inflate_test.py: reads [u32 raw][u32 n][stream]
   records from stdin, prints "ok <crc>" or "bad" for each. The sink refuses to write past raw (it would abort). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "inflate.h"
typedef struct { uint8_t *buf; uint32_t n, cap; } out_t;
static void put(void *c, uint8_t b) { out_t *o = c; if (o->n >= o->cap) abort(); o->buf[o->n++] = b; }
static uint8_t get(void *c, uint32_t pos) { out_t *o = c; if (pos >= o->n) abort(); return o->buf[pos]; }
static uint32_t crc32(const uint8_t *p, uint32_t n)
{
  uint32_t c = 0xFFFFFFFFu;
  while (n--) { c ^= *p++; for (int k = 0; k < 8; k++) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u))); }
  return ~c;
}
int main(void)
{
  uint32_t h[2];
  while (fread(h, 4, 2, stdin) == 2) {
    uint8_t *in = malloc(h[1] ? h[1] : 1);
    if (fread(in, 1, h[1], stdin) != h[1]) return 2;
    out_t o = { malloc(h[0] ? h[0] : 1), 0, h[0] };
    const lz_sink_t k = { put, get, &o };
    if (inflate_raw(in, h[1], h[0], &k) && o.n == h[0]) printf("ok %08x\n", crc32(o.buf, o.n)); else printf("bad\n");
    free(in); free(o.buf);
  }
  return 0;
}
