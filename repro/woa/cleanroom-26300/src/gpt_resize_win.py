#!/usr/bin/env python3
"""Build the recommended TB522FU dual-boot GPT layout (LUN0, 4Kn, 123871232 sectors).

Default layout (2026-12-24 recommended for users):
  16 userdata          128 GiB   (was 318 GiB)
  17 sunuefi_root       24 GiB   (Fedora rescue; full KDE install uses ~8.2 GiB)
  18 sunuefi_esp         1 GiB   (unchanged, remains after Windows)
  19 win_install         9 GiB   4Kn NTFS installer payload
  20 MSR                16 MiB
  21 Windows           rest      (~285 GiB)

Preserves every partition's type GUID / unique GUID / name and all entries
outside 16..21.  Recomputes the primary/backup entry-array CRC and header CRC.
Also writes `layout.json` in outdir with the resulting start/end LBAs for the
flash script.

Usage:
  gpt_resize_win.py --p-hdr p_hdr.bin --p-ent p_ent.bin --b-ent b_ent.bin \
    --b-hdr b_hdr.bin --outdir gpt_new [--userdata-gib 128] [--root-gib 24]
"""
import argparse
import hashlib
import json
import os
import struct
import zlib

SECTOR = 4096
GIB_SECTORS = 1024 * 1024 * 1024 // SECTOR  # 262144 sectors per GiB
WIN_INSTALL_SECTORS = 9 * GIB_SECTORS
MSR_SECTORS = 16 * 1024 * 1024 // SECTOR
DISK_LAST_LBA = 123871231
ESP_START = 123365032
ESP_END = 123627175
GAP_END = ESP_START - 1


def crc32(b):
    return zlib.crc32(b) & 0xffffffff


def crc32_file(path):
    return hashlib.sha256(open(path, 'rb').read()).hexdigest()


def parse_header(sec, label):
    if sec[:8] != b'EFI PART':
        raise SystemExit(f'{label}: bad GPT signature')
    rev, hsz, hcrc, _res = struct.unpack_from('<IIII', sec, 8)
    if hsz < 92 or hsz > len(sec):
        raise SystemExit(f'{label}: bad header size {hsz}')
    cur, bak, first, last = struct.unpack_from('<QQQQ', sec, 24)
    disk_guid = sec[56:72]
    elba, num, esz, ecrc = struct.unpack_from('<QIII', sec, 72)
    body = bytearray(sec[:hsz])
    body[16:20] = b'\0\0\0\0'
    if crc32(body) != hcrc:
        raise SystemExit(f'{label}: header CRC mismatch')
    if num == 0 or esz < 128 or esz > SECTOR or num * esz > 1024 * 1024:
        raise SystemExit(f'{label}: bad GPT geometry num={num} esz={esz}')
    return dict(rev=rev, hsz=hsz, hcrc=hcrc, cur=cur, bak=bak, first=first, last=last,
                disk_guid=disk_guid, elba=elba, num=num, esz=esz, ecrc=ecrc)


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
    for x in ('p-hdr', 'p-ent', 'b-ent', 'b-hdr', 'outdir'):
        ap.add_argument('--' + x, required=True)
    ap.add_argument('--userdata-gib', type=int, default=128,
                    help='Android userdata size in GiB (default 128)')
    ap.add_argument('--root-gib', type=int, default=24,
                    help='Fedora sunuefi_root size in GiB (default 24)')
    a = ap.parse_args()
    if a.userdata_gib < 32:
        raise SystemExit('userdata too small (need >= 32 GiB)')
    if a.root_gib < 12:
        raise SystemExit('root too small (need >= 12 GiB)')

    ph = bytearray(open(a.p_hdr, 'rb').read())
    pe = bytearray(open(a.p_ent, 'rb').read())
    be = bytearray(open(a.b_ent, 'rb').read())
    bh = bytearray(open(a.b_hdr, 'rb').read())
    if len(ph) != SECTOR or len(bh) != SECTOR:
        raise SystemExit('header size')
    hp = parse_header(ph, 'primary')
    hb = parse_header(bh, 'backup')
    if hp['cur'] != 1 or hp['elba'] != 2:
        raise SystemExit('primary geometry')
    if hb['cur'] != DISK_LAST_LBA or hb['elba'] != DISK_LAST_LBA - 1:
        raise SystemExit('backup geometry')
    if hp['num'] != hb['num'] or hp['num'] < 21:
        raise SystemExit('entry count')
    if len(pe) != hp['num'] * hp['esz'] or len(be) != hb['num'] * hb['esz']:
        raise SystemExit('entry sizes')
    if pe != be:
        raise SystemExit('primary/backup entries differ')
    if crc32(pe) != hp['ecrc'] or crc32(be) != hb['ecrc']:
        raise SystemExit('entries CRC mismatch')
    if hp['num'] != hb['num'] or hp['esz'] != hb['esz']:
        raise SystemExit('primary/backup geometry mismatch')

    ents = {}
    for i in range(hp['num']):
        e = pe[i * hp['esz']:(i + 1) * hp['esz']]
        if e[:16] == b'\0' * 16:
            continue
        st, en, attr = struct.unpack_from('<QQQ', e, 32)
        ents[i + 1] = (name_of(e), st, en, attr, e)
    expected_names = {
        16: 'userdata', 17: 'sunuefi_root', 18: 'sunuefi_esp',
        19: 'win_install', 20: 'Microsoft reserved partition', 21: 'Windows',
    }
    for n, nm in expected_names.items():
        if n not in ents or ents[n][0] != nm:
            raise SystemExit(f'partition {n}: expected {nm!r}, got {ents.get(n, ("missing",))[0]!r}')
    if ents[15][2] + 1 != ents[16][1]:
        raise SystemExit('partition 15/16 boundary changed')
    if ents[18][1] != ESP_START or ents[18][2] != ESP_END:
        raise SystemExit('ESP location changed')
    print('current 16..21:', [(n, ents[n][0], ents[n][1], ents[n][2], ents[n][3])
                              for n in (16, 17, 18, 19, 20, 21)])

    ud_start = ents[16][1]
    ud_end = ud_start + a.userdata_gib * GIB_SECTORS - 1
    root_start = ud_end + 1
    root_end = root_start + a.root_gib * GIB_SECTORS - 1
    p19s = root_end + 1
    p19e = p19s + WIN_INSTALL_SECTORS - 1
    p20s = p19e + 1
    p20e = p20s + MSR_SECTORS - 1
    p21s = p20e + 1
    p21e = GAP_END
    if not (ents[16][1] <= ud_end < root_start <= root_end < p19s <= p19e < p20s <= p20e < p21s <= p21e == GAP_END):
        raise SystemExit('new layout overflow/overlap')

    # (start, end, attr) for partitions that move/resize; type/GUID/name bytes are kept.
    new = {
        16: (ud_start, ud_end, ents[16][3]),
        17: (root_start, root_end, ents[17][3]),
        19: (p19s, p19e, 0x2),
        20: (p20s, p20e, 0),
        21: (p21s, p21e, 0x2),
    }
    for n, (st, en, attr) in new.items():
        e = pe[(n - 1) * hp['esz']:n * hp['esz']]
        if e[:16] == b'\0' * 16:
            raise SystemExit(f'empty entry {n}')
        struct.pack_into('<QQQ', e, 32, st, en, attr)
        pe[(n - 1) * hp['esz']:n * hp['esz']] = e
        be[(n - 1) * hb['esz']:n * hb['esz']] = e
    pe_crc = crc32(pe)
    be_crc = crc32(be)
    struct.pack_into('<I', ph, 88, pe_crc)
    struct.pack_into('<I', bh, 88, be_crc)
    fix_hdr(ph)
    fix_hdr(bh)
    hp2 = parse_header(ph, 'primary-out')
    hb2 = parse_header(bh, 'backup-out')
    assert hp2['ecrc'] == pe_crc and hb2['ecrc'] == be_crc
    assert crc32(pe) == pe_crc and crc32(be) == be_crc and pe == be

    os.makedirs(a.outdir, exist_ok=True)
    outs = {'p_ent.bin': bytes(pe), 'p_hdr.bin': bytes(ph),
            'b_ent.bin': bytes(be), 'b_hdr.bin': bytes(bh)}
    for fn, data in outs.items():
        open(os.path.join(a.outdir, fn), 'wb').write(data)

    layout = {}
    for n, nm in ((16, 'userdata'), (17, 'sunuefi_root'), (18, 'sunuefi_esp'),
                  (19, 'win_install'), (20, 'msr'), (21, 'windows')):
        st, en, attr = ents[n][1], ents[n][2], ents[n][3]
        if n in new:
            st, en, attr = new[n]
        layout[nm] = {
            'number': n, 'start': st, 'end': en, 'sectors': en - st + 1,
            'gib': round((en - st + 1) * SECTOR / (1024 ** 3), 4), 'attr': attr,
        }
    with open(os.path.join(a.outdir, 'layout.json'), 'w') as f:
        json.dump(layout, f, indent=2)
        f.write('\n')

    print('new layout:')
    for nm in ('userdata', 'sunuefi_root', 'win_install', 'msr', 'windows', 'sunuefi_esp'):
        x = layout[nm]
        print(f"  {x['number']:2d} {nm:12s} {x['start']:9d}..{x['end']:9d} "
              f"{x['gib']:8.3f} GiB attr={x['attr']:#x}")
    print('p_ent CRC %08x p_hdr CRC %08x' % (pe_crc, struct.unpack_from('<I', ph, 16)[0]))
    for fn in sorted(outs):
        print(fn, len(outs[fn]), crc32_file(os.path.join(a.outdir, fn)))


if __name__ == '__main__':
    main()
