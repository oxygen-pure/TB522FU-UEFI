#!/usr/bin/env python3
"""Build the TB522FU GPT layouts (LUN0, 4Kn, 123871232 sectors).

Plan A (default, three-system reference):
  16 userdata          128 GiB   Android
  17 sunuefi_root       24 GiB   Fedora 45 KDE rescue (full KDE uses ~8.1 GiB)
  18 sunuefi_esp         1 GiB   unchanged, stays after Windows
  19 win_install         9 GiB   4Kn NTFS installer payload
  20 MSR                16 MiB
  21 Windows           rest      (~285 GiB)

Plan B (WOA-only reference, user 2026-12-24):
  Start from the pure stock 076 GPT (partitions 1..15 + slot 16
  userdata), keep platform partitions 1..15 byte-for-byte, clear stock
  slot 16, and build contiguous GPT slots 1..19:
  16 sunuefi_esp         1 GiB   fixed ESP range/GUID at the disk tail
  17 win_install         9 GiB   4Kn NTFS installer payload
  18 MSR                16 MiB
  19 Windows            rest (~437 GiB)
  Slots 20..num_entries are cleared. Contiguity matters: Windows boot
  maps the UEFI partition number/volume ordinal from the GPT entry
  sequence, and leaving holes at 16/17 caused INACCESSIBLE_BOOT_DEVICE
  (0x7B). (No Android/Fedora OS remains bootable; platform partitions
  1..15 are retained only for the stock bootloader/AVB chain.)

Preserves the type GUID / unique GUID / name of moved partitions and computes
primary/backup entry-array and header CRCs. Writes `layout.json` with the
resulting start/end LBAs for the flash script.

Usage:
  gpt_resize_win.py --p-hdr p_hdr.bin --p-ent p_ent.bin --b-ent b_ent.bin \
    --b-hdr b_hdr.bin --outdir gpt_new [--plan a|b] \
    [--userdata-gib 128] [--root-gib 24]
"""
import argparse
import hashlib
import json
import os
import struct
import uuid
import zlib

SECTOR = 4096
GIB_SECTORS = 1024 * 1024 * 1024 // SECTOR  # 262144 sectors per GiB
WIN_INSTALL_SECTORS = 9 * GIB_SECTORS
MSR_SECTORS = 16 * 1024 * 1024 // SECTOR
DISK_LAST_LBA = 123871231
ESP_START = 123365032
ESP_END = 123627175
GAP_END = ESP_START - 1

# Fixed B-plan entries (slots 16..19). Reusing the established unique GUIDs
# keeps the existing WinPE/ESP media and Windows BCD device elements valid;
# the plan B layout is contiguous so Windows boot volume numbering matches
# the UEFI GPT slot number.
B_ENTRIES = {
    16: ('sunuefi_esp', 'c12a7328-f81f-11d2-ba4b-00a0c93ec93b', 'fc7c0ca8-fe3b-4e15-97af-f563e42f0cd8', 0),
    17: ('win_install', 'ebd0a0a2-b9e5-4433-87c0-68b6b72699c7', 'c38d95bb-1841-43bb-80d4-6d4e06ea73ab', 0x2),
    18: ('Microsoft reserved partition', 'e3c9e316-0b5c-4db8-817d-f92df00215ae', '65097272-a536-408e-80e1-fbf468afb421', 0),
    19: ('Windows', 'ebd0a0a2-b9e5-4433-87c0-68b6b72699c7', 'bfe52fae-f7ba-41b5-8384-d7c445378220', 0x2),
}
STOCK_BASE_NAMES = ('proinfo', 'lenovolock', 'oemowninfo', 'ssd', 'persist',
                    'misc', 'keystore', 'frp', 'super', 'vbmeta_system_a',
                    'vbmeta_system_b', 'metadata', 'rawdump', 'dataext_a', 'dataext_b')


def make_b_entry(n, st, en):
    name, typ, guid, attr = B_ENTRIES[n]
    e = bytearray(128)
    e[0:16] = uuid.UUID(typ).bytes_le
    e[16:32] = uuid.UUID(guid).bytes_le
    struct.pack_into('<QQQ', e, 32, st, en, attr)
    nb = name.encode('utf-16le')
    if len(nb) > 72:
        raise SystemExit(f'plan B entry name too long: {name}')
    e[56:56 + len(nb)] = nb
    return bytes(e)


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
    ap.add_argument('--plan', choices=('a', 'b'), default='a',
                    help='a = Android + Fedora rescue + Windows; b = WOA-only')
    ap.add_argument('--userdata-gib', type=int, default=128,
                    help='plan A Android userdata size in GiB')
    ap.add_argument('--root-gib', type=int, default=24,
                    help='plan A Fedora sunuefi_root size in GiB')
    a = ap.parse_args()
    if a.plan == 'a':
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
    if hb['cur'] != DISK_LAST_LBA or not (hb['elba'] < hb['cur'] and hb['elba'] >= hb['cur'] - 32):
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
    if a.plan == 'a':
        for n, nm in {18: 'sunuefi_esp', 19: 'win_install', 20: 'Microsoft reserved partition',
                      21: 'Windows'}.items():
            if n not in ents or ents[n][0] != nm:
                raise SystemExit(f'partition {n}: expected {nm!r}, got {ents.get(n, ("missing",))[0]!r}')
        if ents[18][1] != ESP_START or ents[18][2] != ESP_END:
            raise SystemExit('ESP location changed')
        if (ents[19][1] != ents[20][1] - WIN_INSTALL_SECTORS or
                ents[20][1] != ents[21][1] - MSR_SECTORS):
            raise SystemExit('install/MSR/Windows chain moved unexpectedly')
        if ents[16][0] != 'userdata' or ents[17][0] != 'sunuefi_root':
            raise SystemExit('plan A requires 16=userdata and 17=sunuefi_root')
        if ents[15][2] + 1 != ents[16][1]:
            raise SystemExit('partition 15/16 boundary changed')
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
        if not (ud_start <= ud_end < root_start <= root_end < p19s <= p19e < p20s <= p20e < p21s <= p21e == GAP_END):
            raise SystemExit('new layout overflow/overlap')
        # slot -> (source slot, start, end, attr)
        new = {
            16: (16, ud_start, ud_end, ents[16][3]),
            17: (17, root_start, root_end, ents[17][3]),
            19: (19, p19s, p19e, 0x2),
            20: (20, p20s, p20e, 0),
            21: (21, p21s, p21e, 0x2),
        }
        clear = []
        layout_items = ((16, 'userdata'), (17, 'sunuefi_root'), (18, 'sunuefi_esp'),
                        (19, 'win_install'), (20, 'msr'), (21, 'windows'))
        layout_names = ('userdata', 'sunuefi_root', 'win_install', 'msr', 'windows', 'sunuefi_esp')
    else:
        for n in range(1, 16):
            if n not in ents:
                raise SystemExit(f'plan B requires platform partition {n}')
        if tuple(ents[n][0] for n in range(1, 16)) != STOCK_BASE_NAMES:
            raise SystemExit('plan B source must be stock 076 (partitions 1..15 names)')
        base_start = ents[15][2] + 1
        p19s = base_start
        p19e = p19s + WIN_INSTALL_SECTORS - 1
        p20s = p19e + 1
        p20e = p20s + MSR_SECTORS - 1
        p21s = p20e + 1
        p21e = GAP_END
        if not (base_start <= p19s <= p19e < p20s <= p20e < p21s <= p21e == GAP_END):
            raise SystemExit('plan B layout overflow/overlap')
        if not (p21e < ESP_START and ESP_START == p21e + 1 and ESP_END < hp['last']):
            raise SystemExit('plan B ESP boundary mismatch')
        # Plan B is built directly from pure stock GPT (or any layout whose
        # 1..15 platform entries are stock): keep 1..15 byte-for-byte, replace
        # everything from slot 16 onward with contiguous 16..19, zero 20..num.
        new = {}
        clear = list(range(20, hp['num'] + 1))
        layout_items = ((16, 'sunuefi_esp'), (17, 'win_install'),
                        (18, 'msr'), (19, 'windows'))
        layout_names = ('sunuefi_esp', 'win_install', 'msr', 'windows')
        print('current 1..8:', [(n, ents[n][0], ents[n][1], ents[n][2]) for n in range(1, 9)])
        print('current 9..15 kept; stock slots 16.. cleared; building compact B 16..19; clearing 20..%d' % hp['num'])

    pe_src, be_src = bytes(pe), bytes(be)
    if a.plan == 'a':
        # (source slot, start, end, attr); copy source entry bytes (type/GUID/name kept)
        # before clearing slots so compacting movements never read overwritten entries.
        for n, (src_n, st, en, attr) in new.items():
            so = (src_n - 1) * hp['esz']
            do = (n - 1) * hp['esz']
            e = bytearray(pe_src[so:so + hp['esz']])
            if e[:16] == b'\0' * 16:
                raise SystemExit(f'empty source entry {src_n}')
            struct.pack_into('<QQQ', e, 32, st, en, attr)
            pe[do:do + hp['esz']] = e
            be[do:do + hb['esz']] = e
        for n in clear:
            off = (n - 1) * hp['esz']
            pe[off:n * hp['esz']] = bytes(hp['esz'])
            be[off:n * hb['esz']] = bytes(hb['esz'])
    else:
        # Keep 1..15 stock entries verbatim; rebuild 16..19 with fixed B entries;
        # zero everything above 19 in both primary and backup arrays.
        pe = bytearray(hp['num'] * hp['esz'])
        be = bytearray(hb['num'] * hb['esz'])
        for n in range(1, 16):
            off = (n - 1) * hp['esz']
            e = pe_src[off:off + hp['esz']]
            if len(e) != hp['esz'] or e[:16] == b'\0' * 16:
                raise SystemExit(f'empty stock entry {n}')
            pe[off:off + hp['esz']] = e
            be[off:off + hb['esz']] = e
        specs = {16: (ESP_START, ESP_END), 17: (p19s, p19e),
                 18: (p20s, p20e), 19: (p21s, p21e)}
        for n, (st, en) in specs.items():
            e = make_b_entry(n, st, en)
            if hp['esz'] != 128 or hb['esz'] != 128:
                raise SystemExit('plan B expects 128-byte GPT entries')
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

    layout = {'plan': a.plan}
    for n, nm in layout_items:
        if a.plan == 'a':
            if nm == 'sunuefi_esp':
                st, en, attr = ents[n][1], ents[n][2], ents[n][3]
            elif n in new:
                _, st, en, attr = new[n]
            else:
                st, en, attr = ents[n][1], ents[n][2], ents[n][3]
        else:
            _name, _typ, _guid, attr = B_ENTRIES[n]
            st, en = specs[n]
        layout[nm] = {
            'number': n, 'start': st, 'end': en, 'sectors': en - st + 1,
            'gib': round((en - st + 1) * SECTOR / (1024 ** 3), 4), 'attr': attr,
        }
    with open(os.path.join(a.outdir, 'layout.json'), 'w') as f:
        json.dump(layout, f, indent=2)
        f.write('\n')

    print('new layout:')
    for nm in layout_names:
        x = layout[nm]
        print(f"  {x['number']:2d} {nm:12s} {x['start']:9d}..{x['end']:9d} "
              f"{x['gib']:8.3f} GiB attr={x['attr']:#x}")
    print('cleared slots:', ','.join(str(n) for n in clear) or '(none)')
    print('p_ent CRC %08x p_hdr CRC %08x' % (pe_crc, struct.unpack_from('<I', ph, 16)[0]))
    for fn in sorted(outs):
        print(fn, len(outs[fn]), crc32_file(os.path.join(a.outdir, fn)))


if __name__ == '__main__':
    main()
