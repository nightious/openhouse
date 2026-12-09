#!/usr/bin/env python3
"""Packs a bank image for the install image's payload (src/lz_unpack.h has the format).

usage: lzpack.py IN.bin OUT.lz
       lzpack.py --deflate IN.bin OUT.df   raw deflate instead (src/inflate.h), for the stubs that unpack it
Optimal parse (the fewest bytes over the whole image, not the longest match each time) over hash-chain
matches, or greedy when that is smaller; checks its own output with a Python unpacker before writing it.
"""
import struct
import sys
import zlib

MAGIC = 0x5A4C484F
MIN_MATCH = 4
WINDOW = 65535
CHAIN = 256          # candidates tried per position


def ext(n):
    out = bytearray()
    n -= 15
    while n >= 255:
        out.append(255)
        n -= 255
    out.append(n)
    return out


def sequence(lits, off, mlen):
    lit_n = len(lits)
    m = None if off is None else mlen - MIN_MATCH
    token = (min(lit_n, 15) << 4) | (0 if m is None else min(m, 15))
    out = bytearray([token])
    if lit_n >= 15:
        out += ext(lit_n)
    out += lits
    if off is not None:
        out += struct.pack('<H', off)
        if m >= 15:
            out += ext(m)
    return out


def pack(data):
    n = len(data)
    heads = {}
    out = bytearray()
    lit_start = 0
    i = 0

    def insert(p):
        if p + MIN_MATCH <= n:
            heads.setdefault(data[p:p + MIN_MATCH], []).append(p)

    while i < n:
        best_len, best_off = 0, 0
        if i + MIN_MATCH <= n:
            cands = heads.get(data[i:i + MIN_MATCH], ())
            tried = 0
            for p in reversed(cands):
                if i - p > WINDOW:
                    break
                l = MIN_MATCH
                while i + l < n and data[p + l] == data[i + l]:
                    l += 1
                if l > best_len:
                    best_len, best_off = l, i - p
                tried += 1
                if tried >= CHAIN:
                    break
        if best_len >= MIN_MATCH:
            out += sequence(data[lit_start:i], best_off, best_len)
            for p in range(i, i + best_len):
                insert(p)
            i += best_len
            lit_start = i
        else:
            insert(i)
            i += 1
    out += sequence(data[lit_start:n], None, 0)
    return bytes(out)


def ext_len(n):
    """Extension bytes a count of n (literals, or match length - 4) takes."""
    return 0 if n < 15 else 1 + (n - 15) // 255


def matches(data):
    """For each position: the longest match (length, offset) found, (0, 0) when none."""
    n = len(data)
    heads = {}
    out = [(0, 0)] * n
    for i in range(n):
        best_len, best_off = 0, 0
        if i + MIN_MATCH <= n:
            key = data[i:i + MIN_MATCH]
            cands = heads.get(key)
            if cands:
                tried = 0
                for p in reversed(cands):
                    if i - p > WINDOW:
                        break
                    l = MIN_MATCH
                    while i + l < n and data[p + l] == data[i + l]:
                        l += 1
                    if l > best_len:
                        best_len, best_off = l, i - p
                    tried += 1
                    if tried >= CHAIN:
                        break
                cands.append(i)
            else:
                heads[key] = [i]
        out[i] = (best_len, best_off)
    return out


def pack_optimal(data):
    """The cheapest path through the image: a literal costs 1 byte (and an extension byte at each run length
    15, 270, ...), a match of any length up to the longest found its token, offset and extension bytes."""
    n = len(data)
    found = matches(data)
    INF = 1 << 60
    cost = [INF] * (n + 1)
    lit = [0] * (n + 1)          # literals since the last match, on the cheapest path to here
    back = [None] * (n + 1)      # (from, length, offset) of the match that ends here, None: a literal
    cost[0] = 0
    for i in range(n):
        c = cost[i]
        if c >= INF:
            continue
        r = lit[i]
        lc = c + 1 + (1 if r + 1 == 15 or (r + 1 > 15 and (r + 1 - 15) % 255 == 0) else 0)
        if lc < cost[i + 1]:
            cost[i + 1], lit[i + 1], back[i + 1] = lc, r + 1, None
        L, off = found[i]
        if L >= MIN_MATCH:
            lens = range(MIN_MATCH, L + 1) if L <= 48 else list(range(MIN_MATCH, 48)) + [L]
            for l in lens:
                mc = c + 1 + 2 + ext_len(l - MIN_MATCH)
                j = i + l
                if mc < cost[j] or (mc == cost[j] and back[j] is None):
                    cost[j], lit[j], back[j] = mc, 0, (i, l, off)
    seqs = []
    i = n
    while i > 0:
        b = back[i]
        if b is None:
            i -= 1
        else:
            seqs.append(b)
            i = b[0]
    seqs.reverse()
    out = bytearray()
    pos = 0
    for start, l, off in seqs:
        out += sequence(data[pos:start], off, l)
        pos = start + l
    out += sequence(data[pos:n], None, 0)
    return bytes(out)


def unpack(s, raw):
    out = bytearray()
    i = 0

    def rd_ext(v):
        nonlocal i
        if v != 15:
            return v
        while True:
            b = s[i]
            i += 1
            v += b
            if b != 255:
                return v

    while i < len(s):
        t = s[i]
        i += 1
        lit = rd_ext(t >> 4)
        out += s[i:i + lit]
        i += lit
        if i == len(s):
            break
        off = s[i] | s[i + 1] << 8
        i += 2
        mlen = rd_ext(t & 15) + MIN_MATCH
        for _ in range(mlen):
            out.append(out[-off])
    assert len(out) == raw
    return bytes(out)


DF_MAGIC = 0x4644484F


def main():
    args = sys.argv[1:]
    deflate = args[:1] == ['--deflate']
    if deflate:
        args = args[1:]
    data = open(args[0], 'rb').read()
    if len(data) % 4:
        sys.exit('lzpack: image size not a multiple of 4')
    if deflate:
        c = zlib.compressobj(9, zlib.DEFLATED, -15, 9)
        stream = c.compress(data) + c.flush()
        if zlib.decompress(stream, -15) != data:
            sys.exit('lzpack: round trip failed')
    else:
        stream = min(pack(data), pack_optimal(data), key=len)
        if unpack(stream, len(data)) != data:
            sys.exit('lzpack: round trip failed')
    crc = zlib.crc32(data) & 0xFFFFFFFF
    payload = struct.pack('<IIII', DF_MAGIC if deflate else MAGIC, len(data), crc, len(stream)) + stream
    payload += b'\xff' * (-len(payload) % 4)
    open(args[1], 'wb').write(payload)


if __name__ == '__main__':
    main()
