# Signed over-the-air firmware

Over the air (a repeater updated through its main), dongle firmware built with a key only takes images signed with it. Over USB, or through a device's wired
updater, anything installs. Builds without a key are test builds: they check nothing.

- Key: `scripts/ohsign.py genkey` gives `OHSK1-<64 hex>` (an Ed25519 seed). It goes in `OPENHOUSE_SIGNING_KEY`
  locally and in the GitHub secret of the same name. The Makefiles write `build*/ohsign_key.h` with the public half
  on every make, and print a WARNING when there's no key.
- Trailer (`doorman/common/ohsign.h`): 80 bytes at the image's end: `OHSG`, kind, target, version, image_len, then
  a signature over the first 16 bytes and SHA-512(image). Monocypher 4.0.2 (`doorman/third_party/monocypher`).
- Dongle (repeater updates relayed by its main, `remote_run`): `CMD_BANK_COMMIT` needs a signature when any part
  of the session came over the air (`upd_remote`). Target = board | SoftDevice layout | bank, version > the
  running one. Status 4 = unsigned, 5 = too many sessions.
- Device radios aren't signed: only their own dongle reaches them (link keys, `link-keys.md`).
- Over-the-air bank sessions are rationed: 16, then one per 10 min of running time (`.noinit`, survives resets).
- Packaging: `scripts/stage-firmwares.py` signs when the key is set (`ohsign.py sign-firmwares`). CI's `build.yml`
  is always unsigned; `build-and-sign.yml` (owner only) calls it with `release: true` and fails without the key.
- Tests: `doorman/test/ohsign_pentest.py` (the real firmware in Unicorn, built signed and unsigned with a
  throwaway key), `doorman/test/ohsign_host_test.py` (natively, under ASan/UBSan, plus RFC 8032).

