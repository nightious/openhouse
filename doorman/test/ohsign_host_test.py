#!/usr/bin/env python3
"""ohsign_check (doorman/common/ohsign.c) built for this PC and attacked directly: every trailer bit flipped, image
bits flipped, malleated signatures (S + L, which some Ed25519 checks accept), small-order points, lengths that wrap,
and the RFC 8032 test vector. usage: python3 doorman/test/ohsign_host_test.py   (needs cc, pip install cryptography)"""
import ctypes, hashlib, pathlib, random, struct, subprocess, sys, tempfile
REPO = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / 'scripts'))
import ohsign
from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey

L = 2**252 + 27742317777372353535851937790883648493
fails = 0
def check(ok, what):
    global fails
    print(('  ok   ' if ok else '  FAIL ') + what); fails += not ok

tmp = pathlib.Path(tempfile.mkdtemp())
so = tmp / 'ohsign.so'
mc = REPO / 'doorman' / 'third_party' / 'monocypher'
subprocess.run(['cc', '-O2', '-shared', '-fPIC', '-fsanitize=address,undefined', '-I', str(mc), '-o', str(so),
                str(REPO / 'doorman/common/ohsign.c'), str(mc / 'monocypher.c'), str(mc / 'monocypher-ed25519.c')], check=True)
# (ASan needs to be first in the process: run the checks in a child with it preloaded)
if '--child' not in sys.argv:
    asan = subprocess.run(['cc', '-print-file-name=libasan.so'], capture_output=True, text=True).stdout.strip()
    import os
    sys.exit(subprocess.run([sys.executable, '-I', __file__, '--child', str(so)], env=dict(os.environ, LD_PRELOAD=asan,
                            ASAN_OPTIONS='detect_leaks=0')).returncode)
lib = ctypes.CDLL(sys.argv[sys.argv.index('--child') + 1])
lib.ohsign_check.argtypes = [ctypes.c_char_p, ctypes.c_uint32, ctypes.c_uint16, ctypes.c_uint16, ctypes.c_uint32, ctypes.c_char_p]
priv = Ed25519PrivateKey.generate()
pub = ohsign.public_bytes(priv)

def chk(img, kind=1, target=0x204, minv=5, key=pub):
    img = bytes(img)
    return lib.ohsign_check(img, len(img), kind, target, minv, key)

rnd = random.Random(1)
image = bytes(rnd.getrandbits(8) for _ in range(8192))
good = image + ohsign.trailer(priv, image, 1, 0x204, 7)
check(chk(good) == 0, 'a signed image passes')
check(chk(good, minv=7) == 0 and chk(good, minv=8) == ohsign_E_OLD if (ohsign_E_OLD := 5) else 0, 'version: 7 >= 7 passes, needs 8 refused')
bad = [i for i in range(80 * 8) if chk(bytearray(good[:-80]) + bytes(b ^ (1 << (i % 8)) if j == i // 8 else b
                                                                for j, b in enumerate(good[-80:]))) == 0]
check(not bad, f'all 640 trailer bits flipped one at a time: {len(bad)} still pass')
bad = 0
for _ in range(2000):
    t = bytearray(good); i = rnd.randrange(len(image) * 8); t[i // 8] ^= 1 << (i % 8); bad += chk(bytes(t)) == 0
check(not bad, f'2000 random image bits flipped: {bad} still pass')
S = int.from_bytes(good[-32:], 'little')
mall = good[:-32] + (S + L).to_bytes(32, 'little')
check(chk(mall) != 0, 'malleated signature (S + L) refused')
check(chk(good[:-64] + bytes(32) + good[-32:]) != 0, 'R = 0 refused')
ident = (1).to_bytes(32, 'little')                     # the identity point, small order
check(chk(good[:-64] + ident + bytes(32)) != 0, 'R = identity, S = 0 refused')
check(chk(good, key=ident) != 0 and chk(good, key=bytes(32)) != 0, 'small-order / zero public keys refused')
for n in (0, 1, 79, 80, 81, 1103, 1104):
    check(chk(good[:n]) != 0 if n < len(good) else True, f'a {n}-byte buffer refused')
for lie in (0, 1, 0xFFFFFFFF, 0xFFFFFFB0, len(image) - 4, len(image) + 4, 0x80000000):
    t = bytearray(good); struct.pack_into('<I', t, len(image) + 12, lie)
    check(chk(bytes(t)) != 0, f'image length in the trailer {lie:#x} refused')
small = image[:1020]
check(chk(small + ohsign.trailer(priv, small, 1, 0x204, 7, check=False)) != 0, 'a validly signed 1020-byte image refused (OHSIGN_MIN)')
# RFC 8032 7.1 test 2 key and message, through Monocypher directly
lib.crypto_ed25519_check.argtypes = [ctypes.c_char_p, ctypes.c_char_p, ctypes.c_char_p, ctypes.c_size_t]
pk = bytes.fromhex('3d4017c3e843895a92b70aa74d1b7ebc9c982ccf2ec4968cc0cd55f12af4660c')
sig = bytes.fromhex('92a009a9f0d4cab8720e820b5f642540a2b27b5416503f8fb3762223ebdb69da'
                    '085ac1e43e15996e458f3613d0f11d8c387b2eaeb4302aeeb00d291612bb0c00')
check(lib.crypto_ed25519_check(sig, pk, b'\x72', 1) == 0 and lib.crypto_ed25519_check(sig, pk, b'\x73', 1) != 0,
      'RFC 8032 test 2 verifies, a changed message doesn\'t')
print('ohsign host test: ' + ('all passed' if not fails else f'{fails} FAILED')); sys.exit(1 if fails else 0)
