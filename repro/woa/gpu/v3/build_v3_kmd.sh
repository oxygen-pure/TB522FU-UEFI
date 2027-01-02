#!/usr/bin/env bash
# Build the mojito-adapted Erhai v3 qcom_gpu KMD and stage a ready-to-import
# driver package from the official Erhai v3 driver release.
#
# Usage:
#   build_v3_kmd.sh <YARP_ROOT> <OUT_DIR> [options]
#
# Options:
#   --version X.Y.Z.W      DriverVer version (default 27.1.2.8)
#   --erhai-src DIR        Erhai git checkout at pinned commit
#                          df4d7bdc4a3339d51d9ea1c2545072a237a6e282
#                          (default $YARP_ROOT/private/woa/upstream_refs/erhai-woa)
#   --erhai-pkg ZIP        Official Erhai-WoA-Drivers-Standard-1226-1942.zip
#                          (default $YARP_ROOT/private/woa/upstream_refs/packages/...)
#   --vpu-fw FILE          Stock mojito /firmware/vpu35_4v.mbn extracted from the
#                          device's own vendor image (default
#                          $YARP_ROOT/private/linux/iris-overlay/vpu35_p4.mbn,
#                          e.g. super_7.img from the 076 package).  The Erhai
#                          signed copy is rejected by mojito TZ (0xFFCFFFBB).
#   --fw-copy              Add Firmware.Files so a clean system receives
#                          gen80000_{aqe.fw,gmu.bin,sqe.fw} under
#                          System32\drivers\qcom-gpu. The author's live
#                          package already had these from the previous driver,
#                          so its exact INF was built without this flag.
#   --unsigned             Also leave qcom_gpu.unsigned.sys; skip signing.
#   --allow-pkg-sha        Accept an official package zip with a different hash
#                          (not recommended; manifest records actual hash).
#   --allow-other-commit   Accept an Erhai source HEAD different from the pinned
#                          commit (default: fail; manifest records actual HEAD).
#
# Env:
#   SDK_PKG   WDK/SDK root (default $YARP_ROOT/private/woa/sdk/pkg)
#   CLANG_BIN clang-19/lld-link/llvm-rc bin dir
#             (default $YARP_ROOT/twrp/prebuilts/clang/host/linux-x86/clang-r530567/bin)
#   CERT/KEY  test signing cert/key
#             (default $YARP_ROOT/private/woa/cert/mjt.{crt,key})
#   OSSLSIGNCODE  osslsigncode binary
#
# Inputs are NOT redistributed by this repository. The official package is
# used only for its UMD/GL/Vulkan/D3D12 DLLs, encoder/decoder DLLs and firmware
# blobs; the KMD is rebuilt from the pinned source + mojito_v3_kmd.patch.
set -euo pipefail
if [ $# -lt 2 ]; then sed -n '2,40p' "$0" >&2; exit 2; fi

YARP_ROOT=$(cd -- "$1" && pwd); OUT_RAW=$2; shift 2
KIT=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../../../.." && pwd)
HERE=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
ERHAI_COMMIT=df4d7bdc4a3339d51d9ea1c2545072a237a6e282
PKG_SHA=fc85b90c9026b5240cfd953a800f5dec606b0e31e0d0790a349d9447da41fcb4
VERSION=27.1.2.8
ERHAI_SRC=${ERHAI_SRC:-$YARP_ROOT/private/woa/upstream_refs/erhai-woa}
ERHAI_PKG=${ERHAI_PKG:-$YARP_ROOT/private/woa/upstream_refs/packages/Erhai-WoA-Drivers-Standard-1226-1942.zip}
VPU_FW=${MOJITO_VPU_FW:-$YARP_ROOT/private/linux/iris-overlay/vpu35_p4.mbn}
FW_COPY=0
DO_SIGN=1
ALLOW_SHA=0
ALLOW_COMMIT=0
while [ $# -gt 0 ]; do
  case "$1" in
    --version) VERSION=${2:?}; shift 2 ;;
    --erhai-src) ERHAI_SRC=${2:?}; shift 2 ;;
    --erhai-pkg) ERHAI_PKG=${2:?}; shift 2 ;;
    --vpu-fw) VPU_FW=${2:?}; shift 2 ;;
    --fw-copy) FW_COPY=1; shift ;;
    --unsigned) DO_SIGN=0; shift ;;
    --allow-pkg-sha) ALLOW_SHA=1; shift ;;
    --allow-other-commit) ALLOW_COMMIT=1; shift ;;
    -h|--help) sed -n '2,40p' "$0"; exit 0 ;;
    *) echo "unknown argument: $1" >&2; exit 2 ;;
  esac
done
mkdir -p "$OUT_RAW"; OUT=$(cd -- "$OUT_RAW" && pwd)
SDK_PKG=${SDK_PKG:-$YARP_ROOT/private/woa/sdk/pkg}
CLANG_BIN=${CLANG_BIN:-$YARP_ROOT/twrp/prebuilts/clang/host/linux-x86/clang-r530567/bin}
CERT=${CERT:-$YARP_ROOT/private/woa/cert/mjt.crt}
KEY=${KEY:-$YARP_ROOT/private/woa/cert/mjt.key}
OSSLSIGNCODE=${OSSLSIGNCODE:-}
if [ -z "$OSSLSIGNCODE" ]; then
  if command -v osslsigncode >/dev/null 2>&1; then OSSLSIGNCODE=$(command -v osslsigncode)
  elif [ -x "$YARP_ROOT/private/woa/cleanroom_26300/tools_ossl/root/usr/bin/osslsigncode" ]; then
    OSSLSIGNCODE=$YARP_ROOT/private/woa/cleanroom_26300/tools_ossl/root/usr/bin/osslsigncode
    export LD_LIBRARY_PATH="$YARP_ROOT/private/woa/cleanroom_26300/tools_ossl/root/usr/lib/x86_64-linux-gnu${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
  fi
fi
CLANG=$CLANG_BIN/clang-19; CLANGXX=$CLANG_BIN/clang++; LLD=$CLANG_BIN/lld-link; LLVMRC=$CLANG_BIN/llvm-rc
WDK=$SDK_PKG/wdk/c; SDK=$SDK_PKG/sdkbase/c
INC_WDK=$(ls -d "$WDK"/Include/10.0.* | tail -1)
INC_SDK=$(ls -d "$SDK"/Include/10.0.* | tail -1)
LIB_WDK=$(ls -d "$WDK"/Lib/10.0.*/km/ARM64 | tail -1)
[ -x "$CLANG" ] && [ -x "$CLANGXX" ] && [ -x "$LLD" ] && [ -x "$LLVMRC" ] || { echo "missing clang-19 toolchain at $CLANG_BIN" >&2; exit 1; }
[ -d "$INC_WDK" ] && [ -d "$INC_SDK" ] && [ -d "$LIB_WDK" ] || { echo "missing WDK/SDK at $SDK_PKG" >&2; exit 1; }
[ -d "$ERHAI_SRC" ] || { echo "missing Erhai source checkout: $ERHAI_SRC" >&2; exit 1; }
[ -f "$ERHAI_PKG" ] || { echo "missing official Erhai v3 package: $ERHAI_PKG" >&2; exit 1; }
[ -f "$VPU_FW" ] || { echo "missing stock mojito vpu35_4v.mbn: $VPU_FW (extract /firmware/vpu35_4v.mbn from your own stock vendor super_7.img or pass --vpu-fw FILE)" >&2; exit 1; }
VPU_SHA=$(sha256sum "$VPU_FW" | awk '{print $1}')
if [ "$VPU_SHA" = "29e07ac676c657fd3fcda7b04eeda0e5275ad1ebdbd41a6b2293fc44c1108317" ]; then
  echo "refusing Erhai-signed vpu35_4v.mbn ($VPU_SHA): mojito TZ rejects it with 0xFFCFFFBB; pass --vpu-fw <stock mojito file>" >&2; exit 1
fi
if [ "$DO_SIGN" = 1 ]; then
  [ -f "$CERT" ] && [ -f "$KEY" ] || { echo "missing $CERT / $KEY (or pass --unsigned)" >&2; exit 1; }
  [ -x "$OSSLSIGNCODE" ] || { echo "missing osslsigncode (install or set OSSLSIGNCODE)" >&2; exit 1; }
fi
ACTUAL_SHA=$(sha256sum "$ERHAI_PKG" | awk '{print $1}')
if [ "$ALLOW_SHA" != 1 ] && [ "$ACTUAL_SHA" != "$PKG_SHA" ]; then
  echo "official package sha256 mismatch: got $ACTUAL_SHA expected $PKG_SHA (use --allow-pkg-sha only if upstream changed)" >&2; exit 1
fi
if git -C "$ERHAI_SRC" rev-parse HEAD >/dev/null 2>&1; then
  SRC_COMMIT=$(git -C "$ERHAI_SRC" rev-parse HEAD)
  if [ "$SRC_COMMIT" != "$ERHAI_COMMIT" ]; then
    if [ "$ALLOW_COMMIT" = 1 ]; then
      echo "WARN: Erhai source HEAD is $SRC_COMMIT, tested pin is $ERHAI_COMMIT (allowed by --allow-other-commit)" >&2
    else
      echo "Erhai source HEAD $SRC_COMMIT != pinned $ERHAI_COMMIT (checkout the pin or pass --allow-other-commit)" >&2; exit 1
    fi
  fi
else SRC_COMMIT=unknown; echo "WARN: cannot determine Erhai git HEAD (not a git repo?)" >&2; fi

GEN="$OUT/10_显卡与外接DP投屏驱动源码"
BUILD="$OUT/build"; PKG="$OUT/pkg_gpu"
rm -rf "$GEN" "$OUT/erhai_src" "$OUT/obj" "$PKG"
mkdir -p "$GEN/kernel_km_erhai_gpu" "$GEN/kernel_km_base" "$OUT/obj/gpu" "$PKG" "$OUT/erhai_src/08_WiFi无线网卡驱动源码"
cp -a "$ERHAI_SRC/10_显卡与外接DP投屏驱动源码/kernel_km_erhai_gpu/." "$GEN/kernel_km_erhai_gpu/"
cp -a "$ERHAI_SRC/10_显卡与外接DP投屏驱动源码/kernel_km_base/." "$GEN/kernel_km_base/"
cp -f "$ERHAI_SRC/10_显卡与外接DP投屏驱动源码/qcom_gpu.inf" "$GEN/qcom_gpu.inf"
cp -f "$ERHAI_SRC/08_WiFi无线网卡驱动源码/erhai_shims.c" "$OUT/erhai_src/08_WiFi无线网卡驱动源码/erhai_shims.c"
echo "applying $(basename "$HERE/mojito_v3_kmd.patch")"
( cd "$GEN" && patch -p1 --forward --batch < "$HERE/mojito_v3_kmd.patch" >/dev/null )

# Official package files (UMD/GL/Vulkan/D3D12/encoders/decoders/firmware)
TMPP=$(mktemp -d); trap 'rm -rf "$TMPP"' EXIT
python3 - "$ERHAI_PKG" "$TMPP" <<'PY'
import sys, zipfile, pathlib
z=zipfile.ZipFile(sys.argv[1]); out=pathlib.Path(sys.argv[2])
prefix='Erhai-WoA-Drivers-Standard/Drivers/11_qcom_gpu/'
n=0
for info in z.infolist():
    if info.filename.startswith(prefix) and not info.is_dir():
        rel=info.filename[len(prefix):]
        if '/' in rel or rel in ('qcom_gpu.sys','qcom_gpu.cat','qcom_gpu.inf'): continue
        dest=out/rel; dest.parent.mkdir(parents=True,exist_ok=True)
        dest.write_bytes(z.read(info)); n+=1
print(f'extracted {n} package files')
PY
cp -a "$TMPP/." "$PKG/"
# Video firmware is device-signed: replace the Erhai copy with the stock mojito
# /firmware/vpu35_4v.mbn or TZ PAS_INIT_IMAGE fails with 0xFFCFFFBB.
cp -f "$VPU_FW" "$PKG/vpu35_4v.mbn"
echo "using stock mojito VPU firmware $VPU_FW sha256=$VPU_SHA"

# Build mojito INF from pinned upstream INF (version + optional firmware copy)
python3 - "$GEN/qcom_gpu.inf" "$PKG/qcom_gpu.inf" "$VERSION" "$FW_COPY" <<'PY'
import sys, pathlib, re
src=pathlib.Path(sys.argv[1]).read_text(); dst=pathlib.Path(sys.argv[2]); ver=sys.argv[3]; fw=sys.argv[4]=='1'
s=src
s=re.sub(r'(?im)^DriverVer\s*=.*$', f'DriverVer=12/31/2026,{ver}', s, count=1)
if fw:
    s=s.replace('[DestinationDirs]\nDefaultDestDir=13\n', '[DestinationDirs]\nDefaultDestDir=13\nDriver.Files=13\nFirmware.Files=12,qcom-gpu\n', 1)
    s=s.replace('vpu35_4v.mbn=1\n', 'vpu35_4v.mbn=1\ngen80000_aqe.fw=1\ngen80000_gmu.bin=1\ngen80000_sqe.fw=1\n', 1)
    s=s.replace('CopyFiles=Driver.Files\n', 'CopyFiles=Driver.Files,Firmware.Files\n', 1)
    anchor='[Driver.Render]'
    assert anchor in s and '[Firmware.Files]' not in s
    s=s.replace(anchor, '[Firmware.Files]\ngen80000_aqe.fw\ngen80000_gmu.bin\ngen80000_sqe.fw\n\n'+anchor, 1)
    for must in ('Firmware.Files=12,qcom-gpu','CopyFiles=Driver.Files,Firmware.Files','[Firmware.Files]','gen80000_aqe.fw=1','gen80000_gmu.bin=1','gen80000_sqe.fw=1'):
        if must not in s:
            raise SystemExit('ERROR: --fw-copy INF transformation failed; missing ' + must)
dst.write_text(s)
print('INF version', ver, 'fw_copy', fw, 'bytes', len(s))
PY

SRC="$GEN/kernel_km_base/qcom-gpu"; ERHAI_GPU="$GEN/kernel_km_erhai_gpu"
STAGE="$OUT/obj/gpu/stage_src"; mkdir -p "$STAGE/qcom-gpu/wddm"
cp -a "$SRC"/*.c "$SRC"/*.h "$STAGE/qcom-gpu/" 2>/dev/null || true
cp -a "$SRC"/wddm/*.c "$SRC"/wddm/*.h "$SRC"/wddm/*.inc "$SRC"/wddm/*.rc "$SRC"/wddm/*.inx "$STAGE/qcom-gpu/wddm/" 2>/dev/null || true
for sib in "$SRC"/../*; do base=$(basename "$sib"); [ "$base" = "qcom-gpu" ] && continue; ln -sfn "$sib" "$STAGE/$base"; done
for f in uapi.h gpu.h policy.h iris.h iris-memory.h gmu.c gpu.c hardware.c mmu.c iris.c power.c mojito_zap.c; do [ -f "$ERHAI_GPU/$f" ] && cp -f "$ERHAI_GPU/$f" "$STAGE/qcom-gpu/$f"; done
for f in dpu.c dpu.h dp_bridge.h dp_bridge.cpp adapter.h adapter-info.c scheduler.c bridge.c memory.c miniport.c display-power.c display.c gpu-scanout.c gpu-scanout-builder.h scanout.c sparse.inc video-escape.h; do [ -f "$ERHAI_GPU/$f" ] && cp -f "$ERHAI_GPU/$f" "$STAGE/qcom-gpu/wddm/$f"; done
mkdir -p "$STAGE/qcom-gpu/wddm/dp"; cp -af "$ERHAI_GPU/dp"/*.h "$STAGE/qcom-gpu/wddm/dp/"

cat > "$OUT/obj/gpu/smc.S" <<'ASM'
    .text
    .globl MojitoZapSmc
    .p2align 2
MojitoZapSmc:
    stp x19, x20, [sp, #-32]!
    stp x29, x30, [sp, #16]
    mov x19, x0
    ldp x0, x1, [x19]
    ldp x2, x3, [x19, #16]
    ldp x4, x5, [x19, #32]
    ldp x6, x7, [x19, #48]
    smc #0
    stp x0, x1, [x19]
    stp x2, x3, [x19, #16]
    stp x4, x5, [x19, #32]
    stp x6, x7, [x19, #48]
    ldp x29, x30, [sp, #16]
    ldp x19, x20, [sp], #32
    ret
    .globl GpuSmc
    .p2align 2
GpuSmc:
    stp x19, x20, [sp, #-32]!
    stp x29, x30, [sp, #16]
    mov x19, x0
    ldp x0, x1, [x19]
    ldp x2, x3, [x19, #16]
    ldp x4, x5, [x19, #32]
    ldp x6, x7, [x19, #48]
    smc #0
    mrs x18, tpidr_el1
    and x18, x18, #0xfffffffffffff000
    stp x0, x1, [x19]
    stp x2, x3, [x19, #16]
    stp x4, x5, [x19, #32]
    stp x6, x7, [x19, #48]
    ldp x29, x30, [sp, #16]
    ldp x19, x20, [sp], #32
    ret
    .globl IrisSmc
    .p2align 2
IrisSmc:
    stp x19, x20, [sp, #-32]!
    stp x29, x30, [sp, #16]
    mov x19, x0
    ldp x0, x1, [x19]
    ldp x2, x3, [x19, #16]
    ldp x4, x5, [x19, #32]
    ldp x6, x7, [x19, #48]
1:
    smc #0
    mrs x18, tpidr_el1
    and x18, x18, #0xfffffffffffff000
    cmp w0, #1
    b.ne 2f
    ldr x1, [x19, #8]
    ldp x2, x3, [x19, #16]
    ldp x4, x5, [x19, #32]
    ldr x7, [x19, #56]
    b 1b
2:
    stp x0, x1, [x19]
    stp x2, x3, [x19, #16]
    stp x4, x5, [x19, #32]
    stp x6, x7, [x19, #48]
    ldp x29, x30, [sp, #16]
    ldp x19, x20, [sp], #32
    ret
ASM
"$CLANG" --target=aarch64-pc-windows-msvc -c -o "$OUT/obj/gpu/smc.obj" "$OUT/obj/gpu/smc.S"
FLAGS=(
  --target=aarch64-pc-windows-msvc
  -fms-extensions -fms-compatibility -fms-compatibility-version=19.40 -nostdinc
  -O2 -c -ffreestanding -fno-stack-protector -mstrict-align -std=c17
  -D_ARM64_=1 -DARM64=1 -D_WIN64=1 -D_KERNEL_MODE=1
  -DNTDDI_VERSION=0x0A000010 -D_WIN32_WINNT=0x0A00 -DPOOL_NX_OPTIN=1
  -D_UNICODE -DUNICODE
  -I"$STAGE/qcom-gpu" -I"$STAGE/qcom-gpu/wddm" -I"$STAGE"
  -isystem "$INC_WDK/km" -isystem "$INC_WDK/km/crt" -isystem "$INC_WDK/shared"
  -isystem "$INC_SDK/shared" -isystem "$INC_SDK/km"
  -Wno-unknown-pragmas -Wno-ignored-attributes -Wno-microsoft -Wno-pragma-pack
  -Wno-ignored-pragma-intrinsic -Wno-unused-parameter -Wno-unused-function
  -Wno-missing-field-initializers -Wno-duplicate-decl-specifier -Wno-dangling-else
  -Wno-sizeof-array-div -Wno-incompatible-function-pointer-types
)
SHIMS="$OUT/erhai_src/08_WiFi无线网卡驱动源码/erhai_shims.c"
"$CLANG" "${FLAGS[@]}" -fno-builtin -o "$OUT/obj/loadcfg.obj" "$SHIMS"
OBJS=("$OUT/obj/gpu/smc.obj" "$OUT/obj/loadcfg.obj")
for f in gmu.c hardware.c power.c gpu.c mmu.c iris.c mojito_zap.c; do "$CLANG" "${FLAGS[@]}" -o "$OUT/obj/gpu/${f%.c}.obj" "$STAGE/qcom-gpu/$f"; OBJS+=("$OUT/obj/gpu/${f%.c}.obj"); done
for f in dpu.c adapter-info.c scheduler.c shared-memory.c bridge.c memory.c miniport.c display-power.c display.c gpu-scanout.c scanout.c; do "$CLANG" "${FLAGS[@]}" -o "$OUT/obj/gpu/wddm_${f%.c}.obj" "$STAGE/qcom-gpu/wddm/$f"; OBJS+=("$OUT/obj/gpu/wddm_${f%.c}.obj"); done
CPP_FLAGS=(); for fl in "${FLAGS[@]}"; do [ "$fl" = "-std=c17" ] && continue; CPP_FLAGS+=("$fl"); done
CLANG_RES_INC=$("$CLANG" -print-resource-dir)/include
"$CLANGXX" "${CPP_FLAGS[@]}" -std=c++20 -fno-exceptions -fno-rtti -isystem "$CLANG_RES_INC" -I"$STAGE/qcom-gpu/wddm/dp" -o "$OUT/obj/gpu/wddm_dp_bridge.obj" "$STAGE/qcom-gpu/wddm/dp_bridge.cpp"
OBJS+=("$OUT/obj/gpu/wddm_dp_bridge.obj")
GPU_VERSION=$(python3 - "$PKG/qcom_gpu.inf" <<'PY'
import pathlib,re,sys
print(re.search(r'(?im)^DriverVer\s*=\s*[\d/]+,\s*(\d+\.\d+\.\d+\.\d+)\s*$',pathlib.Path(sys.argv[1]).read_text()).group(1))
PY
)
"$CLANG" -E -xc -DRC_INVOKED=1 -D_WIN32=1 -isystem "$INC_SDK/um" -isystem "$INC_SDK/shared" "-DALS_DRIVER_VERSION=${GPU_VERSION//./,}" "-DALS_DRIVER_VERSION_TEXT=$GPU_VERSION" "$SRC/wddm/qcom_gpu.rc" -o "$OUT/obj/gpu/qcom_gpu.pp.rc"
"$LLVMRC" /no-preprocess /fo "$OUT/obj/gpu/qcom_gpu.res" "$OUT/obj/gpu/qcom_gpu.pp.rc"
OBJS+=("$OUT/obj/gpu/qcom_gpu.res")
"$LLD" /driver /subsystem:native,10.0 /dynamicbase /fixed:no /include:ErhaiRelocAnchor /machine:arm64 /entry:DriverEntry /nodefaultlib /release /version:10.0 /tsaware:no /integritycheck /Brepro /out:"$PKG/qcom_gpu.unsigned.sys" "${OBJS[@]}" "/libpath:$LIB_WDK" "/libpath:$WDK" displib.lib wdmsec.lib ntoskrnl.lib hal.lib bufferoverflowfastfailk.lib libcntpr.lib
U_SHA=$(sha256sum "$PKG/qcom_gpu.unsigned.sys" | awk '{print $1}')
cp -f "$PKG/qcom_gpu.unsigned.sys" "$OUT/qcom_gpu.unsigned.sys"
if [ "$DO_SIGN" = 1 ]; then
  "$OSSLSIGNCODE" sign -certs "$CERT" -key "$KEY" -h sha256 -n "Mojito Adreno 830 GPU" -in "$PKG/qcom_gpu.unsigned.sys" -out "$PKG/qcom_gpu.sys" >/dev/null
else
  cp -f "$PKG/qcom_gpu.unsigned.sys" "$PKG/qcom_gpu.sys"
fi
S_SHA=$(sha256sum "$PKG/qcom_gpu.sys" | awk '{print $1}')
rm -f "$PKG/qcom_gpu.unsigned.sys" "$PKG/qcom_gpu.cat"
( cd "$PKG" && find . -maxdepth 1 -type f -printf '%P\n' | sort | xargs sha256sum > "$OUT/package.sha256" )
MAN="$OUT/build_manifest.txt"
{
  echo "build_utc=$(date -u +%Y-%m-%dT%H:%M:%SZ)"
  echo "version=$VERSION"
  echo "fw_copy=$FW_COPY"
  echo "upstream_commit=$SRC_COMMIT"
  echo "official_pkg_sha256=$ACTUAL_SHA"
  echo "vpu_fw_sha256=$VPU_SHA"
  echo "signed=$DO_SIGN"
  echo "unsigned_sys_sha256=$U_SHA"
  echo "signed_sys_sha256=$S_SHA"
  echo "inf_sha256=$(sha256sum "$PKG/qcom_gpu.inf" | awk '{print $1}')"
  echo "package_dir=$PKG"
  cat "$OUT/package.sha256"
} > "$MAN"
python3 - "$PKG" "$OUT/gpu_v3_pkg.zip" <<'PY'
import sys, zipfile, pathlib
pkg=pathlib.Path(sys.argv[1]); out=pathlib.Path(sys.argv[2])
with zipfile.ZipFile(out,'w',zipfile.ZIP_DEFLATED) as z:
    for p in sorted(pkg.rglob('*')):
        if p.is_file(): z.write(p, 'pkg_gpu/'+str(p.relative_to(pkg)))
PY
echo "PACKAGE_DIR=$PKG"
echo "PACKAGE_ZIP=$OUT/gpu_v3_pkg.zip"
echo "MANIFEST=$MAN"
grep -E '^(signed|unsigned_sys|inf_sha|qcom_gpu)' "$MAN" | head -20
echo BUILD_V3_OK
