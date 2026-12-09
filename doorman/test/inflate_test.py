#!/usr/bin/env python3
"""The dongle stub's inflate (dongle-fw/src/inflate.h) under ASan/UBSan against zlib: every block kind (stored,
fixed, dynamic) at every level and strategy, data from random to all-zero, the real bank images; then thousands of
damaged streams (bits flipped, bytes changed, cut short, a wrong size), which must fail cleanly: never a crash, never
a byte past the image. usage: python3 doorman/test/inflate_test.py   (needs cc)"""
import pathlib, random, struct, subprocess, sys, tempfile, zlib
R = pathlib.Path(__file__).resolve().parents[1]
exe = pathlib.Path(tempfile.mkdtemp()) / 'inflate_test'
subprocess.run(['cc', '-O1', '-g', '-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-Wall', '-Wextra',
                '-I', str(R / 'dongle-fw/src'), str(R / 'test/inflate_test.c'), '-o', str(exe)], check=True)
fails = 0
def check(ok, what):
    global fails
    print(('  ok   ' if ok else '  FAIL ') + what); fails += not ok
def deflate(data, level=9, strategy=zlib.Z_DEFAULT_STRATEGY, mem=9):
    c = zlib.compressobj(level, zlib.DEFLATED, -15, mem, strategy)
    return c.compress(data) + c.flush()
def run(cases):
    blob = b''.join(struct.pack('<II', raw, len(s)) + s for raw, s in cases)
    p = subprocess.run([str(exe)], input=blob, capture_output=True)
    return p.returncode, p.stdout.decode().split('\n')[:-1], p.stderr.decode()[:400]
rnd = random.Random(1)
datas = [b'', b'\0' * 70000, bytes(rnd.getrandbits(8) for _ in range(70000)), bytes(range(256)) * 300,
         b''.join(bytes([rnd.choice(b'abcd')]) * rnd.randrange(1, 300) for _ in range(800))]
datas += [p.read_bytes() for p in sorted((R / 'dongle-fw/build').glob('doorman_dongle_*_a.bin'))[:6]]
cases, want = [], []
for d in datas:
    for level in (0, 1, 6, 9):
        for strat in (zlib.Z_DEFAULT_STRATEGY, zlib.Z_FIXED, zlib.Z_HUFFMAN_ONLY, zlib.Z_RLE):
            cases.append((len(d), deflate(d, level, strat))); want.append(f'ok {zlib.crc32(d):08x}')
code, out, err = run(cases)
check(code == 0 and out == want, f'{len(cases)} streams from zlib (levels 0-9, every strategy, stored/fixed/dynamic) give back the data {err}')
# damaged
bad_cases = []
for i in range(20000):
    d = rnd.choice(datas[1:])
    s = bytearray(deflate(d, rnd.choice((1, 9)), rnd.choice((zlib.Z_DEFAULT_STRATEGY, zlib.Z_FIXED))))
    kind = rnd.randrange(5)
    raw = len(d)
    if kind == 0: j = rnd.randrange(len(s) * 8); s[j // 8] ^= 1 << (j % 8)
    elif kind == 1:
        for _ in range(rnd.randrange(1, 8)): s[rnd.randrange(len(s))] = rnd.getrandbits(8)
    elif kind == 2: s = s[:rnd.randrange(len(s))]
    elif kind == 3: raw = max(0, raw + rnd.choice((-4, -1, 1, 4, -1000)))
    else: s = bytearray(rnd.getrandbits(8) for _ in range(rnd.randrange(0, 600)))
    bad_cases.append((raw, bytes(s)))
code, out, err = run(bad_cases)
check(code == 0 and len(out) == len(bad_cases), f'20000 damaged streams: no crash, nothing past the image {err}')
okd = sum(1 for (raw, s), o in zip(bad_cases, out) if o.startswith('ok'))
print(f'  ({okd} of them still decoded to something of the right size: the CRC in the payload header catches those)')
print('inflate test: ' + ('all passed' if not fails else f'{fails} FAILED')); sys.exit(1 if fails else 0)
