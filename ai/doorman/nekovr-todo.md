# NekoVR: to do

Read `nekovr.md` first (hardware, tests, safety). This file reflects `master` 90b005b + #225 as of 2026-12-06.
Open items are ranked; done items are kept as one line each so nobody redoes them.

## Open

### 4. Hardware checks still to run
The 4-radio board has been flashed and restored with the Index build (`nekovr.md` Test log). The `nekovr` build hasn't
been on hardware yet.
* **The `nekovr` build:** flash it on one radio of the 4-radio board, then check the installer, the
  manager and SteamVR all see it.
* **Tracking:** pair a Doorman device through a NekoVR radio and check it tracks. Doorman pairs only with
  Doorman-firmware devices (`README.md`: Vive Tracker 1.0, Index controller family; only the Index
  controller has been tested). Most NekoVR owners use stock trackers.
* **Loss with several Doorman radios on one board:** 2–4 radios, over-the-air sync (`protocol.md` "Dongles
  in step") on vs off.
  * `dongle.py sync [SECS] | on|off` (cmd `0x44`) reaches the radio builds.
  * `open_dev` prefers real "Doorman Dongle"s, so with one plugged in, pick the radio with `DONGLE=<serial>`.
  * This test decides whether wired board sync is ever needed (Not now).
* **The 4-of-7 rule on the 7-radio board** (ports 1, 3, 5, 7): it overwrites NekoVR's app on 4 radios,
  and that board holds the only copy left. Back it up first (Not now) or accept the loss.
* **Several `6767:0727` radios at once in the SteamVR driver** (`host.md`).

### 6. The Linux DFU port can stall at `close` (analysis, not fixed)
* **The stall is at `close`, not on write.** `nordic_dfu.cpp:207` opens the port blocking, and only reads
  time out (`VTIME`). On a wedge, the tty waits up to 30 s (`closing_wait`) to send queued data at `close`:
  2 waits after a failed `ValveBootloaderInfo` (then `ValveBootloaderExit`, `radio.cpp:1097`), 1 after a
  failed `Flash`.
* **Paced Valve-bootloader path (NekoVR, Index): no hang.** One write is outstanding at a time, so a wedge
  costs up to 60 s, then the job fails.
* **Unpaced Nordic DFU path: a real hang is possible.** cdc-acm has 16 write buffers, one per `write()`,
  ≤1280 B each. A bootloader with MTU below about 520 (or the fallback MTU 64) needs more than 16 writes per
  4 KB object, so on a wedge the 17th blocking `write()` never returns.
* **Fix when needed:** a bounded drain in Linux `Port::Close()`: check `TIOCOUTQ` every 50 ms for ≤500 ms
  (no sleep when it's already 0; an `ioctl` error means done), then `tcflush(TCOFLUSH)`. It needs a kernel
  whose cdc-acm has `flush_buffer` (about ≥6.6; not 6.1). Add a write timeout only for small-MTU
  bootloaders.
* Untestable while pacing prevents the wedge.

### 7. Single-radio NekoVR dongles (needs a probe first)
* They're probably not behind a WCH hub, so `FindNekoVrRadios` (hub + port) never finds them.
* On NekoVR's app they show nowhere; on Valve's (`-RYB`) they show on the Valve Index page.
* Probe a real one with `snap.ps1` in each state first: VID:PID, serial, parent.
* Strap pins of NekoVR's 2021 single dongle: `nekovr.md` "Strap pins".

### 8. Other multi-radio boards could pass as a NekoVR receiver (needs a check)
* Any board with `-<n>YX` or `-RYB` radios behind a WCH `1A86:8091`/`809E` hub with 3+ radios is listed as a
  NekoVR receiver, and Flash all overwrites it.
* Kotletka-Dongle 2.0 is the known candidate. Its README describes "Tundra SW" (radios on one board synced
  over GPIO), but says Kotletka's own dongles need no wire between them (they sync over USB SOF).
* Risk is low: a DIY board most likely runs Valve's app, which Restore puts back. Run `snap.ps1` on a real
  board to close it.

### 9. Restore from file (only if NekoVR sends their app)
* A `.bin` through the same flasher would give a true restore. The NekoVR app to ask for is version
  1619830293, 172672 B.

## Not now
* **Wired board sync, LED pin, TX power parity:**
  * Doorman's over-the-air sync already lines up radios that hear each other.
  * Revisit only if the loss test in 4 shows loss.
  * Then, in order: redo the Valve-app disassembly (pins in `nekovr.md` are unconfirmed), trace the board and
    put a scope on the sync pins, and use SWD last.
* **Backing up NekoVR's app:** impossible over USB (no read opcode); SWD only.
  * Tools: `swd.ps1` / `nrfswd.tcl`, never run yet.
  * Run `lock` first. If the chip is locked, stop: unlocking erases it.
  * Measure VDD first (it may be 1.8 V; the Pico drives 3.3 V).
  * One dump could restore the 4-radio board (all 8 radios read carry the same app).

## Done
* **Manager + updater: the `nekovr` build updates from the installer** (`DongleState::SingleImageRadio()`, unit test), #225.
* **Installer moves Index-build radios onto the `nekovr` build** (NekoVR page `wanted` + verify need `NekoRadio()`; Update Dongles picks `NekoImage()` for a receiver's radio), #225.
* **Installer hides a busy NekoVR radio from the ProMicro pages** (`WatchDongles` filters "Doorman NekoVR Radio"), #225.
* **`dongle.py` leftovers:** `crash-test` takes only "Doorman Dongle"; asked for a radio, `flash`/`dfu`/`bank-update`/`crash-test` say it's a radio; the empty product string is noted in `dongle-fw.md`, #225.
* **Paced Valve-bootloader DFU** (#206, `nordic_dfu.cpp:708`), tested 12-04 19:56 and 12-05.
* **"Stopped answering" error** for a wedged radio (`radio.cpp:1094`, translated).
* **Restore wording:** home tile "Replaces openhouse's firmware with Valve's"; the NekoVR page warns NekoVR's firmware can't come back.
* **`dongle.py` reaches radio builds** (prefix rule: `nekovr.md` Tools).
* **#206/#207 review follow-ups A–E:** installer errors through `TR()` (a few diagnostics and progress lines stay English), Index-only restore texts, `dongle.py flash`/`bank-update` wait for the same dongle (untested on two), the Index page drops NekoVR radios.
* **NekoVR receiver page** (`nekovr.md` "Doorman on these radios"; hub port via `NekoVrHubPort`, whose parser `ParseNekoVrHubPort` has a unit test). Tested 12-05 on the 4-radio board, before addb849 and the `nekovr` build.
* **Board descriptor** `doorman/boards/nekovr.json` (54fe10f): id 23, its own build, staged with every board's zip.
