/* ohsign.h. Built only into firmware with a signing key (and the host tests). */
#include "ohsign.h"
#include <string.h>
#include "monocypher-ed25519.h"

static uint32_t rd32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

int ohsign_check(const uint8_t *image, uint32_t total, uint16_t kind, uint16_t target, uint32_t min_version,
                 const uint8_t pub[32])
{
  if (total < OHSIGN_LEN) return OHSIGN_E_SHORT;
  /* A copy: the image may be flash being looked at, and every field is checked from this one read. */
  uint8_t t[OHSIGN_LEN];
  memcpy(t, image + (total - OHSIGN_LEN), OHSIGN_LEN);
  if (rd32(t) != OHSIGN_MAGIC) return OHSIGN_E_MAGIC;
  const uint32_t image_len = rd32(t + 12);
  if (image_len != total - OHSIGN_LEN || image_len < OHSIGN_MIN) return OHSIGN_E_LEN;
  if ((uint16_t)(t[4] | t[5] << 8) != kind || (uint16_t)(t[6] | t[7] << 8) != target) return OHSIGN_E_TARGET;
  if (rd32(t + 8) < min_version) return OHSIGN_E_OLD;
  uint8_t msg[OHSIGN_HEAD + 64];
  memcpy(msg, t, OHSIGN_HEAD);
  crypto_sha512_ctx h;
  crypto_sha512_init(&h);
  crypto_sha512_update(&h, image, image_len);
  crypto_sha512_final(&h, msg + OHSIGN_HEAD);
  return crypto_ed25519_check(t + OHSIGN_HEAD, pub, msg, sizeof msg) == 0 ? OHSIGN_OK : OHSIGN_E_SIG;
}
