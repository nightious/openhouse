/* ohauth.h's primitives on the host (auth_host_test.py runs it): reads lines "op hex..." and prints results. */
#include <stdio.h>
#include <stdlib.h>
#include "ohauth.h"
static int hex(const char *s, uint8_t *out) { int n = 0; unsigned v; while (sscanf(s + 2 * n, "%2x", &v) == 1) out[n++] = (uint8_t)v; return n; }
static void put(const uint8_t *p, int n) { for (int i = 0; i < n; i++) printf("%02x", p[i]); printf("\n"); }
int main(void)
{
  static char line[20000]; static uint8_t a[4096], b[4096];
  while (fgets(line, sizeof line, stdin)) {
    char op[16], x[9000] = "", y[9000] = "";
    int outlen = 0;
    if (sscanf(line, "%15s %d %8999s %8999s", op, &outlen, x, y) < 2) continue;
    const int na = strcmp(x, "-") ? hex(x, a) : 0, nb = strcmp(y, "-") ? hex(y, b) : 0;
    uint8_t o[64];
    if (!strcmp(op, "sip")) { ohauth_sip_t s; ohauth_sip_init(&s, a); ohauth_sip_update(&s, b, (uint32_t)nb); ohauth_sip_final(&s, o); put(o, 8); }
    else if (!strcmp(op, "b2s")) { ohauth_b2s_t c; ohauth_b2s_init(&c, (uint8_t)outlen, na ? a : 0, (uint8_t)na); ohauth_b2s_update(&c, b, (uint32_t)nb); ohauth_b2s_final(&c, o); put(o, outlen); }
  }
  return 0;
}
