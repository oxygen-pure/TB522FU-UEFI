#!/usr/bin/env python3
"""Create case-insensitive header aliases in an extracted WDK/SDK tree.

Linux builds hit case-sensitive filesystem mismatches (e.g. DriverSpecs.h ->
driverspecs.h, WdfQueryInterface.h -> wdfqueryinterface.h). For every header
we create lowercase / Capitalized-first aliases, and for every #include name
referenced in the headers we create an exact-case symlink when a
case-insensitive match exists in that include directory.

Usage: sdk_case_links.py <sdk_pkg_dir>
"""
import os
import re
import sys

INC_RE = re.compile(rb'#\s*include\s*[<"]([^>"]+)[>"]')


def alias_for(name):
    out = {name.lower()}
    if name:
        out.add(name[0].upper() + name[1:].lower())
    return out


def main():
    if len(sys.argv) != 2:
        raise SystemExit("usage: sdk_case_links.py <sdk_pkg_dir>")
    pkg = sys.argv[1]
    roots = [
        os.path.join(pkg, "wdk", "c", "Include"),
        os.path.join(pkg, "sdkbase", "c", "Include"),
    ]
    # Collect referenced include basenames from all headers under both trees.
    refs = set()
    for root in roots:
        if not os.path.isdir(root):
            continue
        for dirpath, _, files in os.walk(root):
            for name in files:
                if not name.lower().endswith((".h", ".hpp", ".hh", ".idl")):
                    continue
                p = os.path.join(dirpath, name)
                if os.path.islink(p):
                    continue
                try:
                    data = open(p, "rb").read()
                except OSError:
                    continue
                for m in INC_RE.finditer(data):
                    s = m.group(1).decode("latin1")
                    if "/" in s or "\\" in s:
                        s = s.replace("\\", "/").split("/")[-1]
                    refs.add(s)

    made = 0
    for root in roots:
        if not os.path.isdir(root):
            continue
        for dirpath, dirs, files in os.walk(root):
            # Build case-insensitive filename map.
            entries = set(files)
            lower_map = {}
            for name in entries:
                p = os.path.join(dirpath, name)
                if os.path.islink(p) or not os.path.isfile(p):
                    continue
                lower_map.setdefault(name.lower(), name)
            want = set()
            for name in entries:
                p = os.path.join(dirpath, name)
                if not os.path.islink(p) and os.path.isfile(p):
                    want |= alias_for(name)
            for ref in refs:
                tgt = lower_map.get(ref.lower())
                if tgt:
                    want.add(ref)
            for name in sorted(want):
                if name in entries:
                    continue
                if name.lower() not in lower_map:
                    continue
                dst = os.path.join(dirpath, name)
                src = os.path.join(dirpath, lower_map[name.lower()])
                if not os.path.lexists(dst):
                    os.symlink(os.path.basename(src), dst)
                    made += 1
    print("created %d case-insensitive header symlinks" % made)


if __name__ == "__main__":
    main()