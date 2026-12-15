#!/usr/bin/env bash
# Generate a self-signed code-signing cert/key pair and the C header embedded
# in mjt_init.exe (which adds the cert to WinPE's local machine stores at boot).
set -euo pipefail
here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
out=${1:?usage: gen_cert.sh <out-dir> [common-name]}
cn=${2:-"mojito touch test"}
mkdir -p "$out"
sed "s|^CN = .*|CN = ${cn}|" "$here/mjt_openssl.cnf" > "$out/mjt.cnf"
openssl req -x509 -newkey rsa:2048 -nodes -days 3650 \
  -keyout "$out/mjt.key" -out "$out/mjt.crt" -config "$out/mjt.cnf"
python3 "$here/make_cert_header.py" "$out/mjt.crt" "$out/mjt_cert.h"
sha256sum "$out/mjt.crt" "$out/mjt.key" "$out/mjt_cert.h"
