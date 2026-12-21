#!/usr/bin/env bash
# Build the 9 GiB 4Kn-NTFS win_install partition image containing install.wim.
# Usage: make_install_img.sh <official install.wim> <out.img>
# Requires: mkntfs / ntfscp (ntfs-3g). The official ISO/image is not redistributed.
set -euo pipefail
WIM=${1:?usage: $0 <official install.wim> <out.img>}
OUT=${2:?usage: $0 <official install.wim> <out.img>}
[ -f "$WIM" ] || { echo "missing $WIM" >&2; exit 1; }

truncate -s 9G "$OUT"
mkntfs -F -Q -s 4096 -c 4096 -L WININSTALL "$OUT" >/dev/null
ntfscp -f "$OUT" "$WIM" /install.wim
echo "install.wim:"; sha256sum "$WIM"
echo "win_install_9g.img:"; sha256sum "$OUT"
