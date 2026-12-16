#!/usr/bin/env python3
"""Set/clear GPT attribute BIT1 on the mojito Windows partitions.

Why: stock mojito UEFI PILDxe/SPSSDxe locates the SPSS firmware by searching
for a unique Microsoft Basic Data partition (xbl-config.dtb SPSS_CFG
PartiGuid = ebd0a0a2-b9e5-4433-87c0-68b6b72699c7). LUN4 modem_a is Basic
Data; the 19 win_install and 21 Windows partitions are also Basic Data, so
mounting SPSS fails and an Android boot panics in qcom_spss auth_and_reset.
Setting GPT attribute BIT1 (EDK2 GptLib OsSpecific / UEFI no-BlockIO) hides
those two partitions from the stock UEFI PartitionDxe while keeping their
type GUIDs for Windows. The SunUEFI product's PartitionDxe is patched to
expose BIT1 entries again (see repro/uefi/patches/woa-partitiond-bit1-expose.patch).

Inputs are the four raw 4Kn LUN0 GPT sectors read via EDL:
  --p-hdr LBA1, --p-ent LBA2, --b-ent LBA123871230, --b-hdr LBA123871231
Outputs p_ent.bin/p_hdr.bin/b_ent.bin/b_hdr.bin in --outdir. No device writes.
Use --clear to remove BIT1 again.
"""
import argparse
import hashlib
import os
import struct
import uuid
import zlib

SECTOR = 4096
BASIC_DATA = 'ebd0a0a2-b9e5-4433-87c0-68b6b72699c7'
TARGET_NAMES = ('win_install', 'Windows')


def crc32(b):
    return zlib.crc32(b) & 0xffffffff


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


def type_of(e):
    return str(uuid.UUID(bytes_le=bytes(e[0:16])))


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--p-hdr', required=True)
    ap.add_argument('--p-ent', required=True)
    ap.add_argument('--b-ent', required=True)
    ap.add_argument('--b-hdr', required=True)
    ap.add_argument('--outdir', required=True)
    ap.add_argument('--clear', action='store_true',
                    help='clear BIT1 instead of setting it')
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

    found = {}
    for i in range(hp['num']):
        e = pe[i * hp['esz']:(i + 1) * hp['esz']]
        if e[:16] == b'\0' * 16:
            continue
        nm = name_of(e)
        if nm in TARGET_NAMES:
            found[nm] = (i, e)

    for nm in TARGET_NAMES:
        if nm not in found:
            raise SystemExit('missing partition %s' % nm)
        idx, e = found[nm]
        if type_of(e) != BASIC_DATA:
            raise SystemExit('%s is not Microsoft Basic Data: %s' % (nm, type_of(e)))
        if idx + 1 not in (19, 21):
            raise SystemExit('%s is entry %d, expected 19/21' % (nm, idx + 1))

    action = 'clear' if args.clear else 'set'
    for nm in TARGET_NAMES:
        idx, _ = found[nm]
        for ent in (pe, be):
            off = idx * hp['esz'] + 48
            attrs = struct.unpack_from('<Q', ent, off)[0]
            attrs = (attrs & ~2) if args.clear else (attrs | 2)
            struct.pack_into('<Q', ent, off, attrs)
        print('%s BIT1 on entry %d %s' % (action, idx + 1, nm))

    pe_crc = crc32(pe)
    be_crc = crc32(be)
    struct.pack_into('<I', ph, 88, pe_crc)
    struct.pack_into('<I', bh, 88, be_crc)
    fix_hdr(ph)
    fix_hdr(bh)

    hp2 = parse_header(ph)
    hb2 = parse_header(bh)
    assert hp2['ecrc'] == pe_crc and hb2['ecrc'] == be_crc
    assert crc32(pe) == pe_crc and crc32(be) == be_crc
    for nm in TARGET_NAMES:
        idx, _ = found[nm]
        for ent, h in ((pe, hp2), (be, hb2)):
            e = ent[idx * h['esz']:(idx + 1) * h['esz']]
            bit1 = bool(int.from_bytes(e[48:56], 'little') & 2)
            if bit1 != (not args.clear):
                raise SystemExit('verify failed for %s' % nm)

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
    print('primary entries CRC %08x header CRC %08x' % (
        pe_crc, struct.unpack_from('<I', ph, 16)[0]))
    print('backup  entries CRC %08x header CRC %08x' % (
        be_crc, struct.unpack_from('<I', bh, 16)[0]))
    for nm in TARGET_NAMES:
        idx, _ = found[nm]
        e = pe[idx * hp2['esz']:(idx + 1) * hp2['esz']]
        print('  %2d %-16s attrs=%#018x type=%s' % (
            idx + 1, nm, int.from_bytes(e[48:56], 'little'), type_of(e)))
    for fn in sorted(outs):
        print(fn, len(outs[fn]), hashlib.sha256(outs[fn]).hexdigest())


if __name__ == '__main__':
    main()