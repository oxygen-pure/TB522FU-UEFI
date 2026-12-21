#!/usr/bin/env python3
"""Patch a WinPE SYSTEM hive to run the cleanroom helper.

Usage: patch_cmdline_only.py <in SYSTEM> <out SYSTEM>

Only sets:
  Setup\\CmdLine = X:\\Windows\\System32\\mjt_init.exe

No mojito_touch service is added in WinPE: the official Windows PE image has
no KMDF/VHF runtime, and the touch driver is injected into the offline Windows
image by the helper instead.

Requires libhivex (Ubuntu/Debian: apt install libhivex0).
"""
import ctypes
import ctypes.util
import os
import shutil
import sys

IMAGE_PATH = r"\SystemRoot\System32\drivers\mojito_touch.sys"
CMD_LINE = r"X:\Windows\System32\mjt_init.exe"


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
        raise SystemExit("usage: patch_system_hive.py <in SYSTEM> <out SYSTEM>")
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

    h = lib.hivex_open(dst.encode(), 4)  # HIVEX_OPEN_WRITE
    if not h:
        raise SystemExit("cannot open %s for writing" % dst)

    def child(parent, name):
        node = lib.hivex_node_get_child(h, parent, name.encode())
        if not node:
            node = lib.hivex_node_add_child(h, parent, name.encode())
        if not node:
            raise SystemExit("cannot create/find key %s" % name)
        return node

    def setval(node, name, typ, data):
        buf = ctypes.create_string_buffer(data)
        v = HiveSetValue(name.encode(), typ, len(data),
                         ctypes.cast(buf, ctypes.c_void_p))
        rv = lib.hivex_node_set_value(h, node, ctypes.byref(v), 0)
        if rv != 0:
            raise SystemExit("setval %s failed: %d" % (name, rv))

    root = lib.hivex_root(h)
    setup = child(root, "Setup")
    setval(setup, "CmdLine", 1, CMD_LINE.encode("utf-16le") + b"\0\0")

    rv = lib.hivex_commit(h, None, 0)
    lib.hivex_close(h)
    if rv != 0:
        raise SystemExit("hivex_commit failed: %d" % rv)
    print("patched SYSTEM hive: Setup\\CmdLine=%s (no touch service)" % CMD_LINE)


if __name__ == "__main__":
    main()