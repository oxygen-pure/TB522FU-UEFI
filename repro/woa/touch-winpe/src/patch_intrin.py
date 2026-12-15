#!/usr/bin/env python3
"""Allow clang-19 to use the WDK 10.0.26100 crt/intrin.h __prefetch(void*).

Usage: patch_intrin.py <path/to/wdk/.../km/crt/intrin.h>
"""
import sys

OLD = '#if defined(__clang_major__) && (__clang_major__==18)'
NEW = '#if defined(__clang_major__) && (__clang_major__==18 || __clang_major__==19)'


def main():
    if len(sys.argv) != 2:
        raise SystemExit("usage: patch_intrin.py <intrin.h>")
    p = sys.argv[1]
    s = open(p).read()
    if NEW in s:
        print("intrin.h already patched")
        return
    if OLD not in s:
        raise SystemExit("unexpected intrin.h content: clang-18 condition not found")
    open(p, "w").write(s.replace(OLD, NEW, 1))
    print("patched %s (clang-19 __prefetch)" % p)


if __name__ == "__main__":
    main()