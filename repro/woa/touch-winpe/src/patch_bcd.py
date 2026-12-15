#!/usr/bin/env python3
"""Patch a WinPE BCD hive so the Setup boot entries trust test-signed drivers.

Usage: patch_bcd.py <in bcd> <out bcd>

Adds the same elements as the validated 20 KiB BCD (sha256 4f182470...) to both
Windows Setup OS-loader objects:
  16000048 DisableIntegrityChecks      = 1
  16000049 AllowPrereleaseSignatures   = 1   (testsigning)
  250000E0 BootStatusPolicy            = 1
  250000F0 HypervisorLaunchType        = 0   (off)
  26000090 BootLogInitialization       = 1
  26000091 VerboseObjectLoadMode       = 1

Requires libhivex (Ubuntu/Debian: apt install libhivex0).
"""
import ctypes
import ctypes.util
import os
import shutil
import sys

OBJECTS = [
    "{7619dcc8-fafe-11d9-b411-000476eba25f}",
    "{7619dcc9-fafe-11d9-b411-000476eba25f}",
]
ELEMENTS = [
    ("16000048", b"\x01"),
    ("16000049", b"\x01"),
    ("250000e0", (1).to_bytes(8, "little")),
    ("250000f0", (0).to_bytes(8, "little")),
    ("26000090", b"\x01"),
    ("26000091", b"\x01"),
]


class HiveSetValue(ctypes.Structure):
    _fields_ = [
        ("key", ctypes.c_char_p),
        ("t", ctypes.c_int),
        ("len", ctypes.c_size_t),
        ("value", ctypes.c_void_p),
    ]


def load_hivex():
    candidates = []
    if os.environ.get("HIVEX_LIB"):
        candidates.append(os.environ["HIVEX_LIB"])
    found = ctypes.util.find_library("hivex")
    if found:
        candidates.append(found)
    candidates += [
        "libhivex.so.0",
        "libhivex.so.0.0.0",
        "/usr/lib/x86_64-linux-gnu/libhivex.so.0",
        "/usr/lib/aarch64-linux-gnu/libhivex.so.0",
    ]
    for path in candidates:
        try:
            return ctypes.CDLL(path)
        except OSError:
            pass
    raise SystemExit("libhivex not found (apt install libhivex0, or set HIVEX_LIB)")


def main():
    if len(sys.argv) != 3:
        raise SystemExit("usage: patch_bcd.py <in bcd> <out bcd>")
    src, dst = sys.argv[1], sys.argv[2]
    shutil.copyfile(src, dst)

    lib = load_hivex()
    lib.hivex_open.restype = ctypes.c_void_p
    lib.hivex_open.argtypes = [ctypes.c_char_p, ctypes.c_int]
    lib.hivex_root.restype = ctypes.c_size_t
    lib.hivex_root.argtypes = [ctypes.c_void_p]
    lib.hivex_node_get_child.restype = ctypes.c_size_t
    lib.hivex_node_get_child.argtypes = [ctypes.c_void_p, ctypes.c_size_t, ctypes.c_char_p]
    lib.hivex_node_add_child.restype = ctypes.c_size_t
    lib.hivex_node_add_child.argtypes = [ctypes.c_void_p, ctypes.c_size_t, ctypes.c_char_p]
    lib.hivex_node_set_value.restype = ctypes.c_int
    lib.hivex_node_set_value.argtypes = [ctypes.c_void_p, ctypes.c_size_t,
                                         ctypes.POINTER(HiveSetValue), ctypes.c_int]
    lib.hivex_commit.restype = ctypes.c_int
    lib.hivex_commit.argtypes = [ctypes.c_void_p, ctypes.c_char_p, ctypes.c_int]
    lib.hivex_close.restype = ctypes.c_int
    lib.hivex_close.argtypes = [ctypes.c_void_p]

    h = lib.hivex_open(dst.encode(), 4)
    if not h:
        raise SystemExit("cannot open %s for writing" % dst)
    root = lib.hivex_root(h)
    objects = lib.hivex_node_get_child(h, root, b"Objects")
    if not objects:
        raise SystemExit("BCD hive has no Object key")

    def child(parent, name):
        node = lib.hivex_node_get_child(h, parent, name.encode())
        if not node:
            node = lib.hivex_node_add_child(h, parent, name.encode())
        if not node:
            raise SystemExit("cannot create/find key %s" % name)
        return node

    def set_element(objname, elem, data):
        obj = lib.hivex_node_get_child(h, objects, objname.encode())
        if not obj:
            raise SystemExit("missing BCD object %s" % objname)
        elements = child(obj, "Elements")
        node = child(elements, elem)
        buf = ctypes.create_string_buffer(data)
        v = HiveSetValue(b"Element", 3, len(data), ctypes.cast(buf, ctypes.c_void_p))
        rv = lib.hivex_node_set_value(h, node, ctypes.byref(v), 0)
        if rv != 0:
            raise SystemExit("set BCD element %s/%s failed: %d" % (objname, elem, rv))

    for obj in OBJECTS:
        for elem, data in ELEMENTS:
            set_element(obj, elem, data)

    rv = lib.hivex_commit(h, None, 0)
    lib.hivex_close(h)
    if rv != 0:
        raise SystemExit("hivex_commit failed: %d" % rv)
    print("patched BCD: testsigning/nointegritychecks/hypervisor-off -> %s" % dst)


if __name__ == "__main__":
    main()