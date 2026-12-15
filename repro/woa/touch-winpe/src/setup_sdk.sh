#!/usr/bin/env bash
# Download/extract the NuGet WDK/SDK packages and prepare them for clang-19
# on Linux. Result layout matches private/woa/sdk/pkg/{wdk,sdkbase,sdk}.
#
# Usage: setup_sdk.sh <sdk_pkg_dir> [--skip-download]
set -euo pipefail
here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
pkg=${1:?usage: setup_sdk.sh <sdk_pkg_dir> [--skip-download]}
skip=${2:-}
mkdir -p "$pkg"

fetch() {
  id=$1 ver=$2 dir=$3
  nupkg="$pkg/$dir.nupkg"
  if [ "$skip" != "--skip-download" ] && [ ! -f "$nupkg" ]; then
    url="https://api.nuget.org/v3-flatcontainer/${id}/${ver}/${id}.${ver}.nupkg"
    echo "fetch $url"
    curl -L --fail --retry 3 -o "$nupkg" "$url"
  fi
  if [ ! -d "$pkg/$dir/c" ]; then
    echo "extract $dir"
    mkdir -p "$pkg/$dir"
    unzip -q -o "$nupkg" -d "$pkg/$dir"
  fi
}

fetch microsoft.windows.wdk.arm64 10.0.26100.6584 wdk
fetch microsoft.windows.sdk.cpp 10.0.26100.9457 sdkbase
fetch microsoft.windows.sdk.cpp.arm64 10.0.26100.9457 sdk

python3 "$here/sdk_case_links.py" "$pkg"
python3 "$here/patch_intrin.py" \
  "$pkg/wdk/c/Include/10.0.26100.0/km/crt/intrin.h"
echo "SDK tree ready at $pkg"