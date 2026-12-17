#!/usr/bin/env python3
"""Stage mojito native Foundation modules from the captured uefi_a image.

Writes:
  <sunuefi>/vendor/mojito/native/<Name>.efi/.depex
  <sunuefi>/vendor/mojito/early-dxe/EnvDxeEnhanced/{efi,depex,inf,provenance.json}
  <sunuefi>/vendor/mojito/manifest.json
  <musilicium>/Binaries/mojito/ProductFoundation/<Name>/<Name>.efi
  <musilicium>/Binaries/mojito/Stage0/EnvDxeEnhanced/{efi,depex,inf}

Local-only vendor bytes; never publish (Lenovo firmware). Read-only consumer of
the private capture, writes only inside the working source tree.
"""
import hashlib, json, struct, sys, uuid
from pathlib import Path

import os
ROOT = Path(os.environ.get("MOJITO_ROOT", Path(__file__).resolve().parents[1]))
SUN = Path(os.environ.get("SUNUEFI_ROOT", ROOT / "sources/uefi_ref/Project-SunUEFI"))
MU = SUN / "upstream/Mu-Silicium"
IMG = ROOT / "private/analysis/uefi_a.img"
BUNDLE = SUN / "vendor/mojito"

NATIVE_NAMES = ("SmemDxe", "DALSys", "ChipInfo", "PlatformInfoDxeDriver",
                "HWIODxeDriver", "ULogDxe", "CmdDbDxe", "PwrUtilsDxe",
                "RpmhDxe", "NpaDxe", "VcsDxe", "MailboxDxe", "QcomScmiDxe", "ClockDxe",
                "HALIOMMU", "DALTLMM", "Qup", "I2C",
                "ShmBridgeDxeLA", "ScmDxeCompat")
ENV_NAME = "EnvDxeEnhanced"

TYPES = {0x01,0x02,0x03,0x04,0x05,0x06,0x07,0x08,0x09,0x0a,0x0b,0x0c,0x0d,0x0e,0xf0}

def guid(x): return str(uuid.UUID(bytes_le=x))

def sections(data):
    off = 0
    while off + 4 <= len(data):
        sz = int.from_bytes(data[off:off+3], "little"); t = data[off+3]; hdr = 4
        if sz == 0xFFFFFF:
            sz = struct.unpack_from("<Q", data, off+4)[0]; hdr = 12
        if sz < hdr or off + sz > len(data): break
        yield t, data[off+hdr:off+sz]
        off = (off + sz + 3) & ~3

def ui(body):
    for t, d in sections(body):
        if t == 0x15:
            try: return d.decode("utf-16-le").rstrip("\x00")
            except Exception: pass
    return None

def good(fv, off, flen):
    if off + 24 > flen: return None
    g = fv[off:off+16]
    if g in (b"\xff"*16, b"\x00"*16): return None
    t = fv[off+18]; sz = int.from_bytes(fv[off+20:off+23], "little"); hdr = 24
    if sz == 0xFFFFFF:
        sz = struct.unpack_from("<Q", fv, off+24)[0]; hdr = 32
    if t not in TYPES or sz < hdr or off + sz > flen: return None
    return g, t, sz, hdr

def first_file(fv, flen):
    for off in range(0x48, min(flen, 0x8000), 8):
        r = good(fv, off, flen)
        if not r: continue
        nxt = (off + r[2] + 7) & ~7
        if nxt + 24 > flen or good(fv, nxt, flen) or fv[nxt:nxt+16] in (b"\xff"*16, b"\x00"*16):
            return off
    return None

def walk_fv(fv, base_off):
    flen = struct.unpack_from("<Q", fv, 0x20)[0]
    off = first_file(fv, flen)
    while off is not None:
        r = good(fv, off, flen)
        if not r: return
        g, t, sz, hdr = r
        body = fv[off+hdr:off+hdr+sz]
        yield g, body, base_off + off
        off = (off + sz + 7) & ~7

def main():
    b = IMG.read_bytes()
    # outer FV at 0x1000 with its EFI file chain at 0x1FE8; nested FVs are LZMA
    # sections. The extractor reuses the already-decoded FVs when present.
    decoded = []
    for foff, fsz in ((0x4e238, 0x0a0a56), (0xeec90, 0x0a0874)):
        sec = b[foff+24:foff+24+fsz]
        sz = int.from_bytes(sec[0:3], "little")
        dataoff = struct.unpack_from("<H", sec, 20)[0]
        data = sec[dataoff:sz]
        import lzma
        out = lzma.LZMADecompressor(format=lzma.FORMAT_ALONE).decompress(data)
        if out[0x30:0x34] != b"_FVH":
            raise SystemExit("nested FV signature missing")
        decoded.append(out[8:])  # EDK2 LZMA payload carries an 8-byte lead

    found = {}
    for fv in decoded:
        for g, body, off in walk_fv(fv, 0):
            name = ui(body)
            if not name: continue
            pe = dp = None
            for t, d in sections(body):
                if t == 0x10: pe = d
                elif t == 0x13: dp = d
            if pe:
                found[name] = {"guid": guid(g), "pe": pe, "depex": dp, "offset": off}

    missing = [n for n in (*NATIVE_NAMES, ENV_NAME) if n not in found]
    if missing:
        raise SystemExit("missing native modules: " + ", ".join(missing))

    (BUNDLE / "native").mkdir(parents=True, exist_ok=True)
    envdir = BUNDLE / "early-dxe" / ENV_NAME
    envdir.mkdir(parents=True, exist_ok=True)
    manifest = {"source": {"partition": "uefi_a", "image_sha256": hashlib.sha256(b).hexdigest(),
                           "captured_bytes": len(b), "device": "TB522FU/mojito"},
                "note": "Lenovo vendor firmware bytes; local build input only, not for distribution.",
                "native": {}, "early_dxe": {}}

    stage_pf = MU / "Binaries/mojito/ProductFoundation"
    for name in NATIVE_NAMES:
        row = found[name]
        (BUNDLE / "native" / f"{name}.efi").write_bytes(row["pe"])
        depex = row["depex"] or b"\x06\x08"
        (BUNDLE / "native" / f"{name}.depex").write_bytes(depex)
        dst = stage_pf / name; dst.mkdir(parents=True, exist_ok=True)
        (dst / f"{name}.efi").write_bytes(row["pe"])
        manifest["native"][name] = {
            "file_guid": row["guid"],
            "pe_bytes": len(row["pe"]),
            "pe_sha256": hashlib.sha256(row["pe"]).hexdigest(),
            "depex_bytes": len(depex),
            "depex_sha256": hashlib.sha256(depex).hexdigest(),
            "fv_file_offset": row["offset"],
        }

    env = found[ENV_NAME]
    depex = env["depex"] or b"\x06\x08"
    for d in (envdir, MU / "Binaries/mojito/Stage0" / ENV_NAME):
        d.mkdir(parents=True, exist_ok=True)
        (d / f"{ENV_NAME}.efi").write_bytes(env["pe"])
        (d / f"{ENV_NAME}.depex").write_bytes(depex)
    inf = f"""[Defines]
  INF_VERSION = 0x0001001B
  BASE_NAME = {ENV_NAME}
  FILE_GUID = {env['guid']}
  MODULE_TYPE = DXE_DRIVER
  VERSION_STRING = 1.0
  ENTRY_POINT = EfiEntry
[Binaries.AARCH64]
  PE32|{ENV_NAME}.efi|*
  DXE_DEPEX|{ENV_NAME}.depex|*
"""
    (envdir / f"{ENV_NAME}.inf").write_text(inf)
    (MU / "Binaries/mojito/Stage0" / ENV_NAME / f"{ENV_NAME}.inf").write_text(inf)
    provenance = {
        "source_partition": "uefi_a",
        "file_guid": env["guid"],
        "pe_sha256": hashlib.sha256(env["pe"]).hexdigest(),
        "depex_sha256": hashlib.sha256(depex).hexdigest(),
        "note": "Extracted unchanged from the device uefi_a firmware volume.",
    }
    (envdir / "provenance.json").write_text(json.dumps(provenance, indent=2, sort_keys=True) + "\n")
    manifest["early_dxe"] = provenance

    dtb_dir = BUNDLE / "dtb"
    if dtb_dir.is_dir():
        manifest["dtb"] = {
            item.name: {"bytes": item.stat().st_size,
                        "sha256": hashlib.sha256(item.read_bytes()).hexdigest()}
            for item in sorted(dtb_dir.glob("*.dtb"))
        }
    (BUNDLE / "manifest.json").write_text(json.dumps(manifest, indent=2, sort_keys=True) + "\n")

    # ClockDxe must be the display-preserving derived image (5-byte deferral),
    # otherwise the next rebuild silently loses it.
    import sys
    sys.path.insert(0, str(ROOT / "tools"))
    import mojito_inherited_clock
    derived, meta = mojito_inherited_clock.derive(found["ClockDxe"]["pe"])
    (stage_pf / "ClockDxe" / "ClockDxe.efi").write_bytes(derived)
    (stage_pf / "ClockDxe" / "ClockDxe.provenance.json").write_text(
        json.dumps(meta, indent=2, sort_keys=True) + "\n")
    print("ClockDxe derived:", meta["derived_sha256"])
    print(f"staged {len(NATIVE_NAMES)} native modules + {ENV_NAME}")
    print(f"bundle: {BUNDLE}")
    print("ClockDxe pe_sha256:", manifest["native"]["ClockDxe"]["pe_sha256"])
    print("NpaDxe    pe_sha256:", manifest["native"]["NpaDxe"]["pe_sha256"])
    print("VcsDxe    pe_sha256:", manifest["native"]["VcsDxe"]["pe_sha256"])

if __name__ == "__main__":
    main()
