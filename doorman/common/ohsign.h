/* Signed over-the-air firmware (ai/doorman/signing.md).
 *
 * Over USB anything installs, as before. Over the air (a repeater's bank update from its main) a dongle firmware
 * built with a signing key (OHSIGN_ENFORCE,
 * build/ohsign_key.h) only takes an image signed with that key, meant for it, and not older than itself.
 * Firmware built without a key (test builds) checks nothing.
 *
 * The signature is a trailer at the end of the image, inside it (its length counts it):
 *   [image_len bytes][trailer: magic "OHSG", kind, target, version, image_len, Ed25519 signature (64)]
 * The signed message is the trailer's first 16 bytes followed by SHA-512 of the image_len bytes before it, so the
 * check streams the image from flash. The key: scripts/ohsign.py. (Device radios aren't signed: only their dongle
 * reaches them, through its link key, ohauth.h.) */
#pragma once
#include <stdint.h>

#define OHSIGN_MAGIC  0x4753484Fu   /* "OHSG" */
#define OHSIGN_LEN    80u
#define OHSIGN_HEAD   16u           /* the signed part of the trailer */
#define OHSIGN_MIN    1024u         /* the smallest image there is (an empty one, signed, mustn't boot) */

enum { OHSIGN_KIND_DONGLE = 1 };
/* The target: its board id, | 0x100 for the SoftDevice layout, | 0x200 bank A / 0x400 bank B (a bank's image only
   runs from the bank it's linked for). */
#define OHSIGN_DONGLE_TARGET(board, sd, bank_b) ((uint16_t)((board) | ((sd) ? 0x100u : 0u) | ((bank_b) ? 0x400u : 0x200u)))

enum {
  OHSIGN_OK = 0,
  OHSIGN_E_SHORT,      /* no room for a trailer */
  OHSIGN_E_MAGIC,      /* no trailer: unsigned */
  OHSIGN_E_LEN,        /* the trailer doesn't sit at the image's end, or no image before it */
  OHSIGN_E_TARGET,     /* signed for another kind of image or device */
  OHSIGN_E_OLD,        /* older than what runs */
  OHSIGN_E_SIG,        /* the signature doesn't match */
};

/* Over-the-air update sessions each erase flash (nRF flash takes ~10,000 erases), so they're rationed against someone
   starting them over and over: OHSIGN_TOKENS to begin with, one more per OHSIGN_REFILL_MS of running time. Kept in
   RAM that survives resets (.noinit); time only counts while running, so resets don't refill it. */
#define OHSIGN_TOKENS     16u
#define OHSIGN_REFILL_MS  600000u
typedef struct { uint32_t magic, tokens, check, acc_ms; } ohsign_budget_t;
static inline int ohsign_take(ohsign_budget_t *b, uint32_t elapsed_ms)
{
  if (b->magic != 0x4F48544Bu || b->check != ~b->tokens || b->tokens > OHSIGN_TOKENS) {   /* power-on: RAM is junk */
    b->magic = 0x4F48544Bu; b->tokens = OHSIGN_TOKENS; b->acc_ms = 0;
  }
  b->acc_ms += elapsed_ms;
  while (b->acc_ms >= OHSIGN_REFILL_MS) { b->acc_ms -= OHSIGN_REFILL_MS; if (b->tokens < OHSIGN_TOKENS) b->tokens++; }
  const int ok = b->tokens > 0;
  if (ok) b->tokens--;
  b->check = ~b->tokens;
  return ok;
}

/* Checks the image (total bytes, the trailer last). 0: signed for kind/target, version >= min_version (callers pass
   their own version + 1: only newer over the air, so two builds sharing a version can't replace each other). */
int ohsign_check(const uint8_t *image, uint32_t total, uint16_t kind, uint16_t target, uint32_t min_version,
                 const uint8_t pub[32]);
