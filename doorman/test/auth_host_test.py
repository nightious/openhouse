#!/usr/bin/env python3
"""ohauth.h's primitives built for this PC (under ASan/UBSan) against references: SipHash-2-4's published vectors,
BLAKE2s (hashlib) keyed and not at every length around its block edges. usage: python3 doorman/test/auth_host_test.py
(needs cc)"""
import hashlib, os, pathlib, random, subprocess, sys, tempfile
sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
from auth_pentest import siphash24
R = pathlib.Path(__file__).resolve().parents[2] / 'doorman'
fails = 0
def check(ok, what):
    global fails
    print(('  ok   ' if ok else '  FAIL ') + what); fails += not ok
exe = pathlib.Path(tempfile.mkdtemp()) / 'auth_host_test'
subprocess.run(['cc', '-O1', '-g', '-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-Wall', '-Wextra',
                '-I', str(R / 'common'), str(R / 'test/auth_host_test.c'), '-o', str(exe)], check=True)
jobs, want = [], []
h = lambda b: b.hex() if b else '-'
# SipHash-2-4 reference vectors (the paper's: key 00..0f, message 00..n-1)
vec = {0: '310e0edd47db6f72', 8: '6224939a79f5f593', 15: 'e545be4961ca29a1', 63: '724506eb4c328a95'}
key = bytes(range(16))
for n, v in vec.items():
    jobs.append(f'sip 0 {key.hex()} {h(bytes(range(n)))}'); want.append(('sip ref', n, v))
rnd = random.Random(7)
for n in list(range(0, 40)) + [63, 64, 65, 200]:
    k, m = os.urandom(16), os.urandom(n)
    jobs.append(f'sip 0 {k.hex()} {h(m)}'); want.append(('sip', n, siphash24(k, m).hex()))
for n in list(range(0, 3)) + [55, 63, 64, 65, 127, 128, 129, 300]:
    for kl in (0, 16, 32):
        for ol in (16, 32):
            k, m = os.urandom(kl), os.urandom(n)
            jobs.append(f'b2s {ol} {h(k)} {h(m)}'); want.append(('b2s', (n, kl, ol), hashlib.blake2s(m, key=k, digest_size=ol).hexdigest()))
jobs.append(f'b2s 32 - {b"abc".hex()}'); want.append(('b2s RFC 7693 "abc"', 3, '508c5e8c327c14e2e1a72ba34eeb452f37458b209ed63a294d999b4c86675982'))
out = subprocess.run([str(exe)], input='\n'.join(jobs) + '\n', capture_output=True, text=True)
got = out.stdout.split()
check(out.returncode == 0 and not out.stderr, f'ran clean under ASan/UBSan {out.stderr[:300]}')
groups = {}
for (what, n, v), g in zip(want, got + [''] * (len(want) - len(got))):
    groups.setdefault(what, []).append(g == v)
for what, oks in groups.items():
    check(all(oks), f'{what}: {sum(oks)}/{len(oks)}')
print('auth host test: ' + ('all passed' if not fails else f'{fails} FAILED')); sys.exit(1 if fails else 0)
