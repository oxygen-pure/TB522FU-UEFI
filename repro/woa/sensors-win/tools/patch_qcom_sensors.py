#!/usr/bin/env python3
"""Patch qcom_sensors.exe's embedded HexagonFS archive with mojito sensor configs.

The archive is a sequence of [u32 pathlen][u32 datalen][path][data] entries.
We keep the exact total size so the PE resource directory does not need resizing.
"""
import os, struct, sys, hashlib

SRC = sys.argv[1]
CFG = sys.argv[2]
OUT = sys.argv[3]
REG = sys.argv[4] if len(sys.argv) > 4 else None

def parse_archive(d):
    i = 0; out = []
    while i + 8 <= len(d):
        pl, dl = struct.unpack_from('<II', d, i); i += 8
        if i + pl + dl > len(d):
            raise SystemExit(f'bad archive at {i}')
        path = d[i:i+pl].decode('latin1'); i += pl
        data = d[i:i+dl]; i += dl
        out.append((path, data))
    if i != len(d):
        raise SystemExit(f'trailing bytes {len(d)-i}')
    return out

def build_archive(entries):
    out = bytearray()
    for path, data in entries:
        pb = path.encode('latin1')
        out += struct.pack('<II', len(pb), len(data)) + pb + data
    return bytes(out)

raw = open(SRC, 'rb').read()
# locate resource data via pefile
import pefile
pe = pefile.PE(data=raw)
rva = None; size = None
for e in pe.DIRECTORY_ENTRY_RESOURCE.entries:
    if e.id == 10:
        for e2 in e.directory.entries:
            if e2.id == 101:
                for e3 in e2.directory.entries:
                    rva = e3.data.struct.OffsetToData
                    size = e3.data.struct.Size
if rva is None:
    raise SystemExit('resource not found')
# map rva to file offset
off = pe.get_offset_from_rva(rva)
blob = raw[off:off+size]
entries = parse_archive(blob)
print('source entries', len(entries), 'blob', size, 'rva', hex(rva), 'off', hex(off))

cfg_files = {}
for name in os.listdir(CFG):
    p = os.path.join(CFG, name)
    if os.path.isfile(p):
        cfg_files[name] = open(p, 'rb').read()
json_lst = cfg_files['json.lst']
lst_names = set(json_lst.decode('latin1').split())

new_entries = []
seen_cfg = set()
for path, data in entries:
    if path == '/vendor/etc/sensors/config/json.lst':
        new_entries.append((path, json_lst))
    elif path == '/odm/etc/sensor/config/json_list':
        new_entries.append((path, b''))
    elif path.startswith('/odm/etc/sensor/config/'):
        pass
    elif path.startswith('/vendor/etc/sensors/config/'):
        name = path.rsplit('/', 1)[-1]
        if name in cfg_files:
            new_entries.append((path, cfg_files[name]))
            seen_cfg.add(name)
        elif name in lst_names:
            # referenced by mojito json.lst but not in our extracted config dir: keep original
            new_entries.append((path, data))
            seen_cfg.add(name)
        else:
            # unreferenced Erhai config: drop to make room
            pass
    else:
        new_entries.append((path, data))

# add mojito configs not present in the original archive
for name in sorted(cfg_files):
    if name in seen_cfg or name == 'json.lst':
        continue
    new_entries.append(('/vendor/etc/sensors/config/' + name, cfg_files[name]))
    seen_cfg.add(name)
# json.lst may reference optional files absent from the extracted config dir;
# provide empty JSON objects so the sensor PD loader does not fail on open.
for name in sorted(lst_names):
    if name in seen_cfg:
        continue
    new_entries.append(('/vendor/etc/sensors/config/' + name, b'{}\n'))
    seen_cfg.add(name)
# add the device's persist sensor registry (calibration + registry state)
if REG and os.path.isdir(REG):
    for name in sorted(os.listdir(REG)):
        fp = os.path.join(REG, name)
        if os.path.isfile(fp):
            new_entries.append(('/mnt/vendor/persist/sensors/registry/registry/' + name, open(fp, 'rb').read()))
# sns_reg_config references these property files; provide empty placeholders
for path in ('/mnt/vendor/persist/sensors/registry/file1',
             '/mnt/vendor/persist/sensors/registry/file2',
             '/mnt/vendor/persist/sensors/registry/registry/sns_registry'):
    new_entries.append((path, b''))

out = build_archive(new_entries)
print('built entries', len(new_entries), 'size', len(out), 'target', size)
if len(out) > size:
    raise SystemExit(f'archive too large by {len(out)-size} bytes')
if len(out) < size:
    pad = size - len(out)
    # filler entry: 8-byte header + path + data
    path = '/vendor/etc/sensors/config/zz_mojito_pad.json'
    pb = path.encode('latin1')
    if pad < 8 + len(pb):
        raise SystemExit('not enough room for filler header')
    data = b' ' * (pad - 8 - len(pb))
    out += struct.pack('<II', len(pb), len(data)) + pb + data
    print('filler', len(data), 'bytes')
assert len(out) == size
patched = bytearray(raw)
patched[off:off+size] = out
open(OUT, 'wb').write(patched)
print('wrote', OUT, 'sha256', hashlib.sha256(patched).hexdigest())
