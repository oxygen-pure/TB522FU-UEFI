#!/usr/bin/env bash
# Build the 3 GiB 4Kn-NTFS win_install partition image containing sources/install.esd.
# Usage: make_mojito_win_install_img.sh <windows-arm64.iso> <out.img>
# Requires: 7z (p7zip), mkntfs (ntfs-3g), ntfscp (ntfs-3g). Input ISO is not redistributed.
set -euo pipefail
ISO=${1:?usage: $0 <windows-arm64.iso> <out.img>}
OUT=${2:?usage: $0 <windows-arm64.iso> <out.img>}
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT
7z e -y -o"$TMP" "$ISO" sources/install.esd >/dev/null
truncate -s 3G "$OUT"
mkntfs -F -Q -s 4096 -c 4096 -L WININSTALL "$OUT" >/dev/null
ntfscp -f "$OUT" "$TMP/install.esd" /install.esd
echo "install.esd:"; sha256sum "$TMP/install.esd"
echo "win_install.img:"; sha256sum "$OUT"
