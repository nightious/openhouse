#!/usr/bin/env python3
"""Runs a Valve radio's Doorman install image (the boot stub with bank A packed) in Unicorn against a modelled
nRF52840 flash (writes only clear bits, erase and write need NVMC's enable), started as Valve's bootloader starts an
app, and checks the stub in each case: moving an old app over, self-updates, interrupted and corrupt updates, a
reinstall, and nothing to run (it must hand over to Valve's bootloader). Never touched: the bootloader's own image,
the pages Valve's stock app keeps its data in, the pairing page and the bootloader.
usage: python3 valve_stub_emu.py doorman/dongle-fw/build/zips/idx.zip   (needs: pip install unicorn)"""
import struct, sys, zipfile, zlib, random
from unicorn import *
from unicorn.arm_const import *

APP, BANK_A, BANK_B, BANK_SIZE, PAIR, BOOT = 0x26000, 0x40000, 0x88000, 0x48000, 0xDF000, 0xE0000
NVMC, GPREGRET, AIRCR, VTOR = 0x4001E000, 0x4000051C, 0xE000ED0C, 0xE000ED08
MAGIC = 0x4B42484F

z = zipfile.ZipFile(sys.argv[1])
image, bank_a, bank_b = z.read('image.bin'), z.read('bank-a.bin'), z.read('bank-b.bin')
# A signed package's bank images end in a signature (doorman/common/ohsign.h) that the install image's packed bank A
# doesn't carry: compare without it.
unsigned = lambda b: b[:-80] if len(b) >= 80 and b[-80:-76] == b'OHSG' else b
bank_a, bank_b = unsigned(bank_a), unsigned(bank_b)
# A signed package's bank images end in a signature (doorman/common/ohsign.h) that the install image's packed bank A
# doesn't carry: compare without it.
unsigned = lambda b: b[:-80] if len(b) >= 80 and b[-80:-76] == b'OHSG' else b
bank_a, bank_b = unsigned(bank_a), unsigned(bank_b)
fails = 0


def check(ok, what):
    global fails
    print(('  ok   ' if ok else '  FAIL ') + what)
    fails += not ok


def crc32(b): return zlib.crc32(b) & 0xFFFFFFFF


class Chip:
    def __init__(self):
        self.flash = bytearray(b'\xff' * 0x100000)
        self.config = 0
        self.gpregret = 0
        self.vtor = 0
        self.locked = []          # (lo, hi): writes there don't stick (a protected region)
        self.bad = []

    def run(self, steps=60_000_000):
        uc = Uc(UC_ARCH_ARM, UC_MODE_THUMB | UC_MODE_MCLASS)
        uc.mem_map(0, 0x100000)
        uc.mem_write(0, bytes(self.flash))
        uc.mem_map(0x20000000, 0x40000)
        uc.mem_map(0x40000000, 0x20000)
        uc.mem_map(0xE000E000, 0x1000)
        uc.mem_write(NVMC + 0x400, struct.pack('<I', 1))   # READY
        self.result = None
        chip = self

        def wr(uc, access, addr, size, value, _):
            if addr < 0x100000:
                old = int.from_bytes(chip.flash[addr:addr + size], 'little')
                if chip.config != 1:
                    chip.bad.append(('write without WEN', hex(addr)))
                    new = old
                elif any(lo <= addr < hi for lo, hi in chip.locked):
                    new = old
                else:
                    if old & value != value:
                        chip.bad.append(('write over unerased bits', hex(addr)))
                    new = old & value
                chip.flash[addr:addr + size] = new.to_bytes(size, 'little')
                chip.fix = (addr, size, new)
            elif addr == NVMC + 0x504:
                chip.config = value
            elif addr == NVMC + 0x508:
                if chip.config != 2: chip.bad.append(('erase without EEN', hex(value)))
                elif not any(lo <= value < hi for lo, hi in chip.locked):
                    chip.flash[value:value + 0x1000] = b'\xff' * 0x1000
                chip.fix = (value, 0x1000, None)
            elif addr == GPREGRET:
                chip.gpregret = value
            elif addr == VTOR:
                chip.vtor = value
            elif addr == AIRCR and value == 0x05FA0004:
                chip.result = ('reset', chip.gpregret)
                uc.emu_stop()

        chip.fix = None

        def code(uc, addr, size, _):
            if chip.fix:   # flash writes follow the modelled chip, not what the CPU stored
                a, n, v = chip.fix
                chip.fix = None
                uc.mem_write(a, bytes(chip.flash[a:a + n]))
            if BANK_A + 0x1000 <= addr < PAIR:
                chip.result = ('jump', addr)
                uc.emu_stop()
            if addr < APP or addr >= PAIR:
                chip.result = ('wild', addr)
                uc.emu_stop()

        uc.hook_add(UC_HOOK_MEM_WRITE, wr)
        uc.hook_add(UC_HOOK_CODE, code)
        sp, pc = struct.unpack_from('<II', self.flash, APP)
        uc.reg_write(UC_ARM_REG_SP, sp)
        try:
            uc.emu_start(pc | 1, 0xFFFFFFFF, count=steps)
        except UcError as e:
            self.result = ('error', str(e), hex(uc.reg_read(UC_ARM_REG_PC)))
        if self.result is None: self.result = ('stuck', hex(uc.reg_read(UC_ARM_REG_PC)))
        if self.fix: a, n, v = self.fix; self.fix = None
        return self.result

    def header(self, base):
        return struct.unpack_from('<5I', self.flash, base)

    def put_bank(self, base, img, seq, origin, header=True):
        self.flash[base:base + BANK_SIZE] = b'\xff' * BANK_SIZE
        self.flash[base + 0x1000:base + 0x1000 + len(img)] = img
        if header: self.flash[base:base + 20] = struct.pack('<5I', MAGIC, seq, len(img), crc32(img), origin)


def reset_vector(img, base): return struct.unpack_from('<I', img, 4)[0] & ~1


def fresh(old_app_junk=True):
    c = Chip()
    if old_app_junk:   # whatever ran before: stock Valve app / old single image, possibly long
        rnd = random.Random(7)
        c.flash[APP:APP + 0x60000] = bytes(rnd.getrandbits(8) for _ in range(0x60000))
    c.flash[PAIR:PAIR + 16] = b'PAIRINGS-KEEP-ME'
    c.flash[BOOT:BOOT + 16] = b'VALVE-BOOTLOADER'
    c.flash[0xD0000:PAIR] = bytes([0x5A]) * (PAIR - 0xD0000)   # Valve's app data pages
    c.flash[APP:APP + len(image)] = image                 # what Valve's bootloader writes
    c.flash[APP + len(image):(APP + len(image) + 0xFFF) & ~0xFFF] = b'\xff' * (((APP + len(image) + 0xFFF) & ~0xFFF) - APP - len(image))
    return c


def untouched(c, before, what):
    check(c.flash[APP:APP + len(image)] == image, what + ': the bootloader\'s image (stub + payload) unchanged')
    check(c.flash[PAIR:PAIR + 16] == b'PAIRINGS-KEEP-ME', what + ': pairing page kept')
    check(c.flash[BOOT:BOOT + 16] == b'VALVE-BOOTLOADER', what + ': bootloader untouched')
    check(c.flash[0xD0000:PAIR] == bytes([0x5A]) * (PAIR - 0xD0000), what + ': 0xD0000-0xDEFFF (Valve app data) untouched')
    check(not c.bad, what + ': flash used like the chip allows ' + (str(c.bad[:3]) if c.bad else ''))


print('1. migration: Valve\'s bootloader just wrote the stub image over an old app (junk in both banks)')
c = fresh()
r = c.run()
h = c.header(BANK_A)
check(r == ('jump', reset_vector(bank_a, BANK_A)), f'boots bank A\'s reset handler ({r})')
check(c.vtor == BANK_A + 0x1000, f'VTOR at bank A\'s vector table ({hex(c.vtor)})')
check(bytes(c.flash[BANK_A + 0x1000:BANK_A + 0x1000 + len(bank_a)]) == bank_a, 'bank A holds bank-a.bin byte for byte')
check(h[0] == MAGIC and h[1] == 1 and h[2] == len(bank_a) and h[3] == crc32(bank_a), f'bank A header {[hex(x) for x in h]}')
untouched(c, None, 'migration')
origin = h[4]

print('2. the next start: nothing to install, bank A again')
c.bad.clear(); before = bytes(c.flash)
r = c.run()
check(r == ('jump', reset_vector(bank_a, BANK_A)), f'boots bank A ({r})')
check(bytes(c.flash) == before, 'flash not written')

print('3. after a self-update into bank B (cmd 0x40-0x42)')
c.put_bank(BANK_B, bank_b, 2, origin)
r = c.run()
check(r == ('jump', reset_vector(bank_b, BANK_B)), f'boots bank B ({r})')
check(c.vtor == BANK_B + 0x1000, 'VTOR at bank B')

print('4. an update into bank A that stopped before its header (unplugged mid-write)')
c.put_bank(BANK_A, bank_a[:len(bank_a) // 2], 3, origin, header=False)
r = c.run()
check(r == ('jump', reset_vector(bank_b, BANK_B)), f'still boots bank B ({r})')

print('5. an update whose image is corrupt (header written, CRC doesn\'t match)')
c.put_bank(BANK_A, bank_a, 3, origin)
c.flash[BANK_A + 0x2000] ^= 0xFF
r = c.run()
check(r == ('jump', reset_vector(bank_b, BANK_B)), f'boots bank B, skipping the bad bank ({r})')

print('6. the installer flashes again over a radio on bank B (a rescue or downgrade): the new install wins')
c = fresh(False)
c.put_bank(BANK_B, bank_b, 7, 0x12345678)              # a chain from another payload
r = c.run()
check(r == ('jump', reset_vector(bank_a, BANK_A)), f'boots the newly installed bank A ({r})')
check(c.header(BANK_A)[1] == 8, f'its sequence is above bank B\'s ({c.header(BANK_A)[1]})')
untouched(c, None, 'reinstall')

print('7. bank A can\'t be written (a protected region): no bank to run')
c = fresh()
c.locked = [(BANK_A, BANK_A + BANK_SIZE)]
c.flash[BANK_A:BANK_A + BANK_SIZE] = b'\xff' * BANK_SIZE
r = c.run()
check(r == ('reset', 0xB1), f'restarts into Valve\'s bootloader (GPREGRET 0xB1) instead of hanging ({r})')

print('8. nothing in either bank and no payload magic (a damaged install image)')
c = fresh(False)
c.flash[BANK_A:BANK_B + BANK_SIZE] = b'\xff' * (BANK_B + BANK_SIZE - BANK_A)
# break the payload: the stub's own code stays, the packed data goes
c.flash[APP + 0x1000:APP + len(image)] = b'\x00' * (len(image) - 0x1000)
r = c.run()
check(r == ('reset', 0xB1), f'restarts into Valve\'s bootloader ({r})')

print('FAILED: %d' % fails if fails else 'all passed')
sys.exit(1 if fails else 0)
