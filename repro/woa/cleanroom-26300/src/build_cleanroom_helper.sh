#!/usr/bin/env bash
# Build the cleanroom-26300 WinPE helper from the public helper source.
#
# Usage:
#   SDK_PKG=/path/to/sdk/pkg CLANG_BIN=/path/to/clang-19/bin \
#     build_cleanroom_helper.sh [out.exe]
#
# Applies mjt_init_26300.patch to repro/woa/ufs-winpe/src/mjt_init.c:
#   - install.esd -> install.wim, /Index:1 -> /Index:3
#   - zh-CN unattend locales
#   - copy mojito_link.exe and configure the link service in the offline image
#   - cleanroom-26300 status messages
set -euo pipefail
here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
repo=$(cd "$here/../../../.." && pwd)
helper_dir="$repo/repro/woa/ufs-winpe/src"
out=${1:-$PWD/mjt_init.exe}

[ -n "${SDK_PKG:-}" ] || { echo "set SDK_PKG (layout: wdk/c, sdkbase/c, sdk/c)" >&2; exit 1; }
[ -f "$helper_dir/mjt_init.c" ] || { echo "helper source not found: $helper_dir/mjt_init.c" >&2; exit 1; }

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cp "$helper_dir/mjt_init.c" "$helper_dir/loadcfg.c" "$helper_dir/build_helper.sh" "$work/"
patch -p1 -d "$work" < "$here/mjt_init_26300.patch"
SDK_PKG="$SDK_PKG" CLANG_BIN="${CLANG_BIN:-$(command -v clang-19)}" \
  bash "$work/build_helper.sh" "$out"
