/* When the USB fail-safe comes on (main.c). On its own so tests/unit/test_doorman_dongles.cpp runs it too.

   It's for a host that can't keep the dongle at all: in it only interface 0 is left, which can't carry the devices, so
   it costs all tracking until a restart. A dongle that drops now and then and is back in a second or two is better off
   without it. So a try of the host's counts only when it led nowhere: a bus reset less than FS_STABLE_MS after the
   dongle was configured, or two in a row that never got it configured (an enumeration takes one or two; Windows
   retrying a device it has no bandwidth for, Code 10, never configures it). FS_TRIES of them within FS_WINDOW_MS make
   the fail-safe, and FS_STABLE_MS of being configured starts the count over. */
#pragma once
#include <stdint.h>

#define FS_TRIES      3
#define FS_WINDOW_MS  120000u
#define FS_STABLE_MS  10000u
#define FS_BACK_MS    10000u

typedef struct {
    uint32_t seen, tries[FS_TRIES], conf_ms, quiet_since, back_ms;   /* conf_ms and back_ms are 0 for none */
    uint8_t unconf, n, was_quiet;
} failsafe_t;

/* Every main loop pass. resets: bus resets so far; quiet: suspended or no VBUS; armed: a host uses the dongle.
   Returns 0, or why the fail-safe comes on: 1 dropped soon after being configured, 2 never configured. */
static inline int failsafe_step(failsafe_t *f, uint32_t now, int mounted, int quiet, uint32_t resets, int armed)
{
    if (mounted && resets == f->seen) {
        if (!f->conf_ms) f->conf_ms = now | 1u;
        f->unconf = 0;
        if (now - f->conf_ms >= FS_STABLE_MS && now - f->conf_ms < 0x80000000u) f->n = 0;
    }
    /* Unplugged (a receiver hub that keeps its own power stays on) or the PC asleep: the bus goes quiet, then the host
       sets the dongle up again with a few resets. Those aren't a failing port: the count starts over, and resets in
       the first FS_BACK_MS after it don't count. A host retrying a failing setup leaves the bus idle only briefly. */
    /* Keep the exact tick, including zero: rounding up would underflow on a same-tick return. */
    if (quiet && !f->was_quiet) f->quiet_since = now;
    if (!quiet && f->was_quiet && now - f->quiet_since >= 1000u) {
        f->n = 0; f->conf_ms = 0; f->unconf = 0; f->back_ms = now | 1u;
    }
    f->was_quiet = quiet != 0;
    if (f->back_ms && now - f->back_ms >= FS_BACK_MS && now - f->back_ms < 0x80000000u) f->back_ms = 0;
    if (resets == f->seen) return 0;
    const uint32_t fresh = resets - f->seen;
    f->seen = resets;
    if (f->back_ms || !armed) { f->conf_ms = 0; f->unconf = 0; return 0; }
    int kind = 0;
    for (uint32_t i = 0; i < fresh; i++) {
        int tried = 0;
        if (f->conf_ms) {
            const uint32_t up = now - f->conf_ms;
            f->conf_ms = 0;
            if (up < FS_STABLE_MS || up >= 0x80000000u) tried = 1;
        } else if (++f->unconf >= 2) { f->unconf = 0; tried = 2; }
        if (!tried) continue;
        kind = tried;
        for (int k = FS_TRIES - 1; k > 0; k--) f->tries[k] = f->tries[k - 1];
        f->tries[0] = now;
        if (f->n < FS_TRIES) f->n++;
    }
    if (!kind || f->n < FS_TRIES || now - f->tries[FS_TRIES - 1] > FS_WINDOW_MS) return 0;
    return kind;
}
