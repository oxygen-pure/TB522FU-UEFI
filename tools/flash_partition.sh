#!/bin/bash
# 分区镜像刷写（自动适配 Android(su) / TWRP recovery(root adbd) 环境 + 强制落盘）
# 用法: flash_partition.sh <镜像文件> <分区设备(如 sde26)> [serial]
set -e
export PATH="$HOME/.bin/platform-tools:$HOME/.bin:$PATH"
IMG="$1"; DEV="$2"; S="${3:-${MOJITO_SERIAL:-}}"
IMG_SHA=$(sha256sum "$IMG" | cut -d' ' -f1)

# root 包装：recovery 环境 adbd 直接是 root；Android 环境需要 su
R="su -c"
adb ${S:+-s $S} shell "id -u" 2>/dev/null | grep -q "^0" && R=""
echo "root 模式: ${R:-adbd-direct}"

echo "=== 推送镜像 ==="
TMP=/data/local/tmp/flash_tmp.img
adb ${S:+-s $S} shell "mkdir -p /data/local/tmp" 2>/dev/null || true
adb ${S:+-s $S} push "$IMG" $TMP 2>&1 | tail -1
PUSH_SHA=$(adb ${S:+-s $S} shell "sha256sum $TMP" | cut -d' ' -f1 | tr -d '\r')
[ "$PUSH_SHA" = "$IMG_SHA" ] || { echo "FAIL: 推送哈希不符"; exit 1; }

echo "=== dd 写入 $DEV（conv=fsync 强制落盘）==="
CMD="dd if=$TMP of=/dev/block/$DEV bs=1048576 conv=fsync"
[ -n "$R" ] && CMD="su -c '$CMD'"
adb ${S:+-s $S} shell "$CMD" 2>&1 | tail -1

echo "=== 丢弃块设备页缓存 ==="
CMD="blockdev --flushbufs /dev/block/$DEV"
[ -n "$R" ] && CMD="su -c '$CMD'"
adb ${S:+-s $S} shell "$CMD" 2>&1 | tail -1

echo "=== 真实读回校验 ==="
CMD="dd if=/dev/block/$DEV bs=1048576 2>/dev/null | sha256sum"
[ -n "$R" ] && CMD="su -c '$CMD'"
RB=$(adb ${S:+-s $S} shell "$CMD" | cut -d' ' -f1 | tr -d '\r')
if [ "$RB" = "$IMG_SHA" ]; then
  echo "UFS 真值校验通过: $RB"
  adb ${S:+-s $S} shell "rm -f $TMP" 2>/dev/null || true
  echo "FLASH_OK"
else
  echo "FAIL: UFS 真值 $RB != $IMG_SHA"
  exit 1
fi
