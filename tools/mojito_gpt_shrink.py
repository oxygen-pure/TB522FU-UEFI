#!/usr/bin/env python3
import struct, zlib, sys

DEV = sys.argv[1] if len(sys.argv) > 1 else '/dev/sda'
APPLY = '--apply' in sys.argv
SECTOR = 4096
NEW_SIZE_SECTORS = 48 * (1024**3) // SECTOR  # 48 GiB = 12,582,912 4K sectors
TARGET = 'sunuefi_root'

def crc32(b):
    return zlib.crc32(b) & 0xffffffff

def parse_header(sec):
    if sec[:8] != b'EFI PART':
        raise SystemExit('bad GPT signature: %r' % sec[:8])
    rev, hsz, hcrc, res = struct.unpack_from('<IIII', sec, 8)
    cur, bak, first, last = struct.unpack_from('<QQQQ', sec, 24)
    disk_guid = sec[56:72]
    elba, num, esz, ecrc = struct.unpack_from('<QIII', sec, 72)
    return dict(rev=rev, hsz=hsz, hcrc=hcrc, cur=cur, bak=bak, first=first, last=last,
                disk_guid=disk_guid, elba=elba, num=num, esz=esz, ecrc=ecrc)

def fix_header_crc(sec):
    hsz = struct.unpack_from('<I', sec, 12)[0]
    h = bytearray(sec[:hsz])
    h[16:20] = b'\0\0\0\0'
    struct.pack_into('<I', h, 16, crc32(h))
    sec[:hsz] = h

def find_target(entries, num, esz):
    for i in range(num):
        e = entries[i*esz:(i+1)*esz]
        if e[:16] == b'\0'*16:
            continue
        name = e[56:128].decode('utf-16le', 'replace').split('\0')[0]
        if name == TARGET:
            return i, name, struct.unpack_from('<QQ', e, 32), e
    raise SystemExit('target partition %s not found' % TARGET)

with open(DEV, 'r+b', buffering=0) as f:
    f.seek(SECTOR)
    psec = bytearray(f.read(SECTOR))
    ph = parse_header(psec)
    print('primary hdr:', {k: (hex(v) if isinstance(v, int) else v.hex()) for k,v in ph.items()})
    f.seek(ph['elba'] * SECTOR)
    pent = bytearray(f.read(ph['num'] * ph['esz']))
    pi, pname, (pstart, pend), pe = find_target(pent, ph['num'], ph['esz'])
    print('primary target idx', pi, pname, 'start', pstart, 'end', pend, 'size', pend-pstart+1)
    if pend - pstart + 1 < NEW_SIZE_SECTORS:
        raise SystemExit('target already smaller')
    pnew_end = pstart + NEW_SIZE_SECTORS - 1
    # verify gap to next partition = 80 GiB
    next_starts = []
    for j in range(ph['num']):
        if j == pi: continue
        e = pent[j*ph['esz']:(j+1)*ph['esz']]
        if e[:16] == b'\0'*16: continue
        st, en = struct.unpack_from('<QQ', e, 32)
        if st > pnew_end:
            next_starts.append((st, j))
    next_start = min(next_starts)[0] if next_starts else ph['last'] + 1
    gap = next_start - (pnew_end + 1)
    print('new primary end', pnew_end, 'next start', next_start, 'gap sectors', gap, 'GiB', gap*SECTOR/(1024**3))
    if gap != 80 * (1024**3) // SECTOR:
        print('WARNING gap not exactly 80GiB')
    if APPLY:
        struct.pack_into('<QQ', pent, pi*ph['esz'] + 32, pstart, pnew_end)
        pecrc = crc32(pent)
        struct.pack_into('<I', psec, 88, pecrc)
        fix_header_crc(psec)
        # read/verify/update backup
        bsec = bytearray((f.seek(ph['bak'] * SECTOR), f.read(SECTOR))[1])
        bh = parse_header(bsec)
        print('backup hdr:', {k: (hex(v) if isinstance(v, int) else v.hex()) for k,v in bh.items()})
        f.seek(bh['elba'] * SECTOR)
        bent = bytearray(f.read(bh['num'] * bh['esz']))
        bi, bname, (bstart, bend), be = find_target(bent, bh['num'], bh['esz'])
        print('backup target idx', bi, bname, 'start', bstart, 'end', bend)
        if (bstart, bend) != (pstart, pend):
            raise SystemExit('backup target mismatch')
        struct.pack_into('<QQ', bent, bi*bh['esz'] + 32, bstart, pnew_end)
        becrc = crc32(bent)
        struct.pack_into('<I', bsec, 88, becrc)
        fix_header_crc(bsec)
        # write all four
        f.seek(ph['elba'] * SECTOR); f.write(pent)
        f.seek(SECTOR); f.write(psec)
        f.seek(bh['elba'] * SECTOR); f.write(bent)
        f.seek(ph['bak'] * SECTOR); f.write(bsec)
        import os
        f.flush(); os.fsync(f.fileno())
        # verify
        f.seek(SECTOR); vpsec = bytearray(f.read(SECTOR)); vph = parse_header(vpsec)
        f.seek(vph['elba']*SECTOR); vpent = f.read(vph['num']*vph['esz'])
        vi, vname, (vs, ve), _ = find_target(vpent, vph['num'], vph['esz'])
        print('VERIFY primary:', vname, vs, ve, 'size sectors', ve-vs+1, 'entries_crc ok', crc32(vpent)==vph['ecrc'])
        f.seek(vph['bak']*SECTOR); vbsec = bytearray(f.read(SECTOR)); vbh = parse_header(vbsec)
        f.seek(vbh['elba']*SECTOR); vbent = f.read(vbh['num']*vbh['esz'])
        vbi, vbname, (vbs, vbe), _ = find_target(vbent, vbh['num'], vbh['esz'])
        print('VERIFY backup:', vbname, vbs, vbe, 'size sectors', vbe-vbs+1, 'entries_crc ok', crc32(vbent)==vbh['ecrc'])
