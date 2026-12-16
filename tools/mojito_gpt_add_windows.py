#!/usr/bin/env python3
"""Add win_install (3 GiB), MSR (16 MiB), Windows (~77 GiB) in the 80 GiB gap.

Inputs (raw 4Kn GPT sectors read via EDL):
  --p-hdr primary header LBA1
  --p-ent primary entries LBA2
  --b-ent backup entries LBA123871230
  --b-hdr backup header LBA123871231
Outputs new files in --outdir (p_ent.bin, p_hdr.bin, b_ent.bin, b_hdr.bin).
No writes to the device are performed by this script.
"""
import argparse, struct, zlib, hashlib, os, uuid

SECTOR = 4096
GAP_START, GAP_END = 102393512, 123365031
P19 = (102393856, 103180287, 'win_install',
       'c38d95bb-1841-43bb-80d4-6d4e06ea73ab',
       'ebd0a0a2-b9e5-4433-87c0-68b6b72699c7')
P20 = (103180288, 103184383, 'Microsoft reserved partition',
       '65097272-a536-408e-80e1-fbf468afb421',
       'e3c9e316-0b5c-4db8-817d-f92df00215ae')
P21 = (103184384, 123365031, 'Windows',
       'bfe52fae-f7ba-41b5-8384-d7c445378220',
       'ebd0a0a2-b9e5-4433-87c0-68b6b72699c7')


def crc32(b):
    return zlib.crc32(b) & 0xffffffff


def guid_bytes(s):
    return uuid.UUID(s).bytes_le


def parse_header(sec):
    if sec[:8] != b'EFI PART':
        raise SystemExit('bad GPT signature')
    rev, hsz, hcrc, res = struct.unpack_from('<IIII', sec, 8)
    if hsz < 92 or hsz > len(sec):
        raise SystemExit('bad header size')
    cur, bak, first, last = struct.unpack_from('<QQQQ', sec, 24)
    disk_guid = sec[56:72]
    elba, num, esz, ecrc = struct.unpack_from('<QIII', sec, 72)
    body = bytearray(sec[:hsz])
    body[16:20] = b'\0\0\0\0'
    if crc32(body) != hcrc:
        raise SystemExit('header CRC mismatch')
    return dict(rev=rev, hsz=hsz, hcrc=hcrc, cur=cur, bak=bak, first=first,
                last=last, disk_guid=disk_guid, elba=elba, num=num, esz=esz,
                ecrc=ecrc)


def fix_hdr(sec):
    hsz = struct.unpack_from('<I', sec, 12)[0]
    h = bytearray(sec[:hsz])
    h[16:20] = b'\0\0\0\0'
    struct.pack_into('<I', h, 16, crc32(h))
    sec[:hsz] = h


def name_of(e):
    return e[56:128].decode('utf-16le', 'replace').split('\0')[0]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--p-hdr', required=True)
    ap.add_argument('--p-ent', required=True)
    ap.add_argument('--b-ent', required=True)
    ap.add_argument('--b-hdr', required=True)
    ap.add_argument('--outdir', required=True)
    args = ap.parse_args()

    ph = bytearray(open(args.p_hdr, 'rb').read())
    pe = bytearray(open(args.p_ent, 'rb').read())
    be = bytearray(open(args.b_ent, 'rb').read())
    bh = bytearray(open(args.b_hdr, 'rb').read())
    if len(ph) != SECTOR or len(bh) != SECTOR:
        raise SystemExit('header file size != 4096')
    hp = parse_header(ph)
    hb = parse_header(bh)
    if hp['cur'] != 1 or hp['elba'] != 2:
        raise SystemExit('unexpected primary header geometry')
    if hb['cur'] != 123871231 or hb['elba'] != 123871230:
        raise SystemExit('unexpected backup header geometry')
    if hp['num'] != hb['num'] or hp['num'] < 21:
        raise SystemExit('unexpected entry count %d' % hp['num'])
    if len(pe) != hp['num'] * hp['esz'] or len(be) != hb['num'] * hb['esz']:
        raise SystemExit('entries file size mismatch')
    if pe != be:
        raise SystemExit('primary and backup entries differ before edit')
    if crc32(pe) != hp['ecrc'] or crc32(be) != hb['ecrc']:
        raise SystemExit('entries CRC mismatch before edit')

    ents = {}
    for i in range(hp['num']):
        e = pe[i * hp['esz']:(i + 1) * hp['esz']]
        if e[:16] == b'\0' * 16:
            continue
        st, en = struct.unpack_from('<QQ', e, 32)
        ents[name_of(e)] = (i, st, en, e)

    for name in ('sunuefi_root', 'sunuefi_esp'):
        if name not in ents:
            raise SystemExit('missing existing partition %s' % name)
    if ents['sunuefi_root'][2] != 102393511:
        raise SystemExit('sunuefi_root end %d != 102393511' % ents['sunuefi_root'][2])
    if ents['sunuefi_esp'][1] != 123365032:
        raise SystemExit('sunuefi_esp start %d != 123365032' % ents['sunuefi_esp'][1])
    for i in range(18, hp['num']):
        e = pe[i * hp['esz']:(i + 1) * hp['esz']]
        if e[:16] != b'\0' * 16:
            raise SystemExit('entry slot %d is not free' % i)

    if P19[0] < GAP_START or P21[1] > GAP_END:
        raise SystemExit('new partitions outside gap')
    if P21[1] != GAP_END:
        raise SystemExit('Windows partition does not reach gap end')

    def make_entry(st, en, name, guid, ptype):
        e = bytearray(128)
        e[0:16] = guid_bytes(ptype)
        e[16:32] = guid_bytes(guid)
        struct.pack_into('<QQQ', e, 32, st, en, 0)
        nm = name.encode('utf-16le')[:72]
        e[56:56 + len(nm)] = nm
        return e

    for idx, (st, en, name, guid, ptype) in enumerate((P19, P20, P21), start=18):
        e = make_entry(st, en, name, guid, ptype)
        pe[idx * hp['esz']:(idx + 1) * hp['esz']] = e
        be[idx * hb['esz']:(idx + 1) * hb['esz']] = e

    pe_crc = crc32(pe)
    be_crc = crc32(be)
    struct.pack_into('<I', ph, 88, pe_crc)
    struct.pack_into('<I', bh, 88, be_crc)
    fix_hdr(ph)
    fix_hdr(bh)

    # verify new tables
    hp2 = parse_header(ph)
    hb2 = parse_header(bh)
    assert hp2['ecrc'] == pe_crc and hb2['ecrc'] == be_crc
    assert crc32(pe) == pe_crc and crc32(be) == be_crc
    for st, en, name, guid, ptype in (P19, P20, P21):
        found = None
        for i in range(hp2['num']):
            e = pe[i * hp2['esz']:(i + 1) * hp2['esz']]
            if name_of(e) == name:
                found = (i, *struct.unpack_from('<QQ', e, 32))
        if not found or found[1:] != (st, en):
            raise SystemExit('verify failed for %s' % name)

    os.makedirs(args.outdir, exist_ok=True)
    outs = {
        'p_ent.bin': bytes(pe),
        'p_hdr.bin': bytes(ph),
        'b_ent.bin': bytes(be),
        'b_hdr.bin': bytes(bh),
    }
    for fn, data in outs.items():
        with open(os.path.join(args.outdir, fn), 'wb') as f:
            f.write(data)
    print('new layout:')
    for i in range(hp2['num']):
        e = pe[i * hp2['esz']:(i + 1) * hp2['esz']]
        if e[:16] == b'\0' * 16:
            continue
        st, en = struct.unpack_from('<QQ', e, 32)
        print('  %2d %-32s %12d..%12d  (%d sectors)' % (i + 1, name_of(e), st, en, en - st + 1))
    print('primary entries CRC %08x header CRC %08x' % (pe_crc, struct.unpack_from('<I', ph, 16)[0]))
    print('backup  entries CRC %08x header CRC %08x' % (be_crc, struct.unpack_from('<I', bh, 16)[0]))
    for fn in sorted(outs):
        p = os.path.join(args.outdir, fn)
        print(fn, len(outs[fn]), hashlib.sha256(outs[fn]).hexdigest())


if __name__ == '__main__':
    main()