# TB522FU（mojito）标准复现流程 — 起点：缩分区之后（合体 BOOT + Fedora）

_2026-12-13 v2。**默认起点**：GPT 已经是 128G 方案（userdata 318G /
sunuefi_root 128G / sunuefi_esp 1G），设备能进 UEFI，手上有一份可运行的
Fedora root 作为“构建宿主”。本流程从刷合体 BOOT 与重建 Fedora root 开始；
从 9008 救砖包 + f2fs 缩分区的完整路径见附录 A。_

细节原理见 `REPRODUCE.md`、`fedora/README.md`、`sensors/README.md`、
`camera/README.md`。

## 0. 起点检查与产物

- GPT（主 LUN，4K 扇区）：`#16 userdata` 318G、`#17 sunuefi_root` 128G、
  `#18 sunuefi_esp` 1G；`sgdisk --verify` 无问题。
- boot_a 在 UFS boot LUN（EDL LUN4 / Linux `/dev/sde12`）；已有 stock
  `boot_a` 备份（基线 `5cc96eae…`）；9008 EDL 救砖通道可用。
- bootloader 已解锁；私有数据（WiFi 密码、蓝牙地址、序列号）不进仓。
- 构建宿主：当前能启动的 Fedora root（dnf 可用），或外部 Fedora
  （USB/容器）——`dnf --installroot` 必须在 Linux 上跑。

产物检查点（尺寸必须一致；哈希因时间戳/路径不同而不同）：

| 产物 | 检查点 |
|---|---|
| 内核 Image | 38,881,792 B |
| initramfs | 9,266,636 B |
| UKI BOOTAA64.EFI | 39,014,400 B |
| ESP | 1 GiB，FAT32，4K 扇区 |
| dual2 合体 BOOT | 100,663,296 B（boot_a 整分区） |
| Fedora root | `dnf --installroot` 1683 包，`/` 128G |
| `fedora-configs.tar.gz` | 本轮 `137e1717…` |
| 第三方源码 | libssc `ca672ff0…`、hexagonrpc `9a0d218e…`、libcamera 0.7.2 `edc431e9…` |

## 1. 主机侧：下载与构建

### 1.1 下载源码（GitHub 走主机系统代理；Codeberg 慢，主机下载）

```bash
P=http://127.0.0.1:7897     # 按自己环境改
curl -x $P -L -o libcamera-0.7.2.tar.gz \
  https://github.com/libcamera-org/libcamera/archive/refs/tags/v0.7.2.tar.gz
curl -x $P -L -o hexagonrpc.tar.gz \
  https://github.com/linux-msm/hexagonrpc/archive/refs/heads/main.tar.gz
curl -L -o libssc.tar.gz \
  https://codeberg.org/DylanVanAssche/libssc/archive/main.tar.gz
```

设备直连 Codeberg 约 1 KB/s，不要在设备上拉大文件；`scp` 经 NCM 传。

### 1.2 内核（补丁顺序固定）

```bash
# 基底 y900/m184-ctty：759ead12e 或 tip eccf7f8cd
git apply y900-linux-working.patch
git apply seamless-refresh.patch
cp -a repro/kernel/untracked/. .
git apply touch-144-irq-falling.patch      # 必须在 untracked 之后
git apply touch-esd-idle-keep-irq.patch    # 必须在 touch-144 之后
git apply hdr-wcg.patch
# repro/configs/build-kernel.sh：defconfig + 两个 fragment，产出 Image + dtb
```

`touch-esd-idle-keep-irq.patch`：无中断自愈（≤3 次）、IRQ >300/s 风暴重下
固件（带退避）、空闲丢弃式读帧（host-read keepalive）。补丁链已验证：
厂商基线 + touch-144 + touch-esd = 实际编译驱动（`.c`/`.h` 逐字节一致）。
15 分钟隔离实测（无 keepalive/无 watchdog）boot 后 14 分钟 0 风暴。

### 1.3 initramfs / UKI / ESP / 合体 BOOT

```bash
python3 repro/configs/mojito_ramlinux_initramfs.py   # YARP_IMG=自己的 v7
python3 tools/mojito_uki.py --stub linuxaa64.efi.stub --image Image \
  --cmdline-file uki_cmdline.txt --out BOOTAA64.EFI
# ESP: truncate 1G; mkfs.vfat -S 4096 -F 32 -n SUNUEFI_ESP; EFI/BOOT/BOOTAA64.EFI
python3 tools/mojito_boot_combined.py    # dual2；校验 (SEL_KREL, STEXT, SHIM_KREL)
```

**必须** `make clean OUT=<实际目录>` 后再构建选择器，否则复用旧内核的
selector（stale stext）会让 Android 跳飞。请求页 target=1 = UEFI 默认
（本流程需要）；Android 默认则清零。

### 1.4 打包给设备的 serve 目录

`fedora-configs.tar.gz`、`modules.tar.gz`（`make modules_install
INSTALL_MOD_PATH=/tmp/stage` 后打包 `/lib/modules`）、`gpu-fw.tar.gz`
（解压后的 `qcom/gen80000_{gmu.bin,sqe.fw,aqe.fw}`）、`packages.txt`、
`fedora/*.sh`、`sensors/extract-sensor-files.sh`、`camera/*.patch`。

主机起 HTTP 服务（绑定 NCM 地址）供设备 curl：

```bash
python3 -m http.server 8000 --bind 10.42.0.215 --directory .
```

## 2. 刷写（只动 boot_a 与 ESP，不碰 userdata/GPT）

1. `boot_a` 写 dual2（EDL LUN4，或 Android fastbootd），整分区回读哈希。
2. `sunuefi_esp` 写 1 GiB ESP（主 LUN，`sda18`），回读哈希。
3. 请求页保持 target=1。重启进 UEFI → UKI → initramfs。

## 3. 设备侧：Fedora root + 外设

### 3.1 NCM（无需 sudo 的主机配置）

```bash
nmcli device set enx021122334466 managed yes
nmcli connection add type ethernet ifname enx021122334466 con-name mojito-ncm \
  ipv4.method manual ipv4.addresses 10.42.0.215/24 ipv6.method link-local
nmcli connection up mojito-ncm
python3 tools/mojito_usb_proxy.py --bind 0.0.0.0 --port 8899
```

### 3.2 root 构建方式（二选一）

- **保留现有 Fedora 作宿主（推荐）**：启动当前 root，建顶层 `root-new`，
  构建完成后 `mv root root-old && mv root-new root`；失败可回滚。
- **空盘重建**：需要外部 Fedora 作构建宿主（USB/容器）；把
  `sunuefi_root`（`/dev/sda17`）格式化为 btrfs，建顶层 `root`，直接把
  `NEW=/mnt/top/root` 作为目标；无需 swap。

`build-root-on-device.sh` 两个场景都支持（`NEW` 指向目标子卷）。

### 3.3 构建与配置

```bash
# 设备上（root 权限）：
# packages.txt 要在设备上（serve 目录里带一份）：
install -m600 /var/tmp/cleanroom-serve/packages.txt /root/packages.txt
PROXY=http://10.42.0.215:8899 NEW=/mnt/top/root-new PKGS=/root/packages.txt \
  bash build-root-on-device.sh                 # 1683 包，末尾 DNF_EXIT=0
SRC=/tmp bash finish-root-on-device.sh         # 用户/配置包/模块/GPU fw/shadow 基线
bash extract-vendor-fw.sh                      # GPU zap / ACF / 触摸固件
mount -o ro /dev/disk/by-partlabel/modem_b /mnt/modem
mkdir -p /mnt/bt
mount -o ro "/dev/$(lsblk -lno NAME,PARTLABEL | awk '$2=="bluetooth_a"{print $1; exit}')" /mnt/bt
MODEM=/mnt/modem BT_PART=/mnt/bt TPLG=/tmp/TB522FU-tplg.bin \
  bash provision-peripherals.sh                # WiFi/ADSP/BT/音频 + 服务
bash extract-sensor-files.sh                   # vendor/persist 传感器文件
```

传感器/相机的用户态（libssc/hexagonrpc/iio、libcamera）**装到运行中的
root**，所以安排在首次启动之后（§3.5）；现在只把 serve 目录放到持久位置：

```bash
mkdir -p /var/tmp/cleanroom-serve
cp -a /tmp/cleanroom-serve/. /var/tmp/cleanroom-serve/
```

BT 地址（私有）：`/etc/modprobe.d/qca-bdaddr.conf`
`options hci_uart qca_bdaddr=XX:XX:XX:XX:XX:XX`（0600）；
`brhperinv20.bin` 必须放 `qca/` 根。

### 3.4 切换并首次启动

```bash
sync
mv /mnt/top/root /mnt/top/root-old    # 空盘重建时跳过
mv /mnt/top/root-new /mnt/top/root    # 空盘重建时无此步
sync; reboot
```

首次启动：plasmalogin 自动登录 `mojito`；登录后 8 s
`mojito-touch-init` 做一次 144→120→144 初始化触摸；
`mojito-touch-watchdog` 兜底。配置包已含这两个 user unit 和相机 enable。

### 3.5 首次启动后：传感器/相机用户态

```bash
# 在新 root 里（root 权限）：
SRC=/var/tmp/cleanroom-serve bash build-sensors-on-device.sh
bash build-camera-on-device.sh
# 两个脚本都会安装到当前运行的系统；完成后按 §4 验收
```

## 4. 验收

```bash
bash hwcheck.sh     # 设备上 root
```

| 项 | 期望 |
|---|---|
| 会话 | `mojito` 自动登录，tty1 |
| 渲染 | `freedreno / Adreno 830 / OpenGL ES 3.2` |
| 显示 | 3840×2560@144，brightness>0，DPMS On |
| 触控 | nt36536 空闲 IRQ 几乎不增长；`follower resume` + 固件成功；异常时驱动有 `irq storm ... reload firmware` |
| 音频 | Internal speakers，`paplay` 返回 0 |
| WiFi | `wlp1s0` 已连 SSID（密码用户提供） |
| 蓝牙 | `Controller <addr> (public)`，Powered，可扫描 |
| 电池 | UPower battery，charging，ADSP running |
| 传感器 | 三服务 active；`HasAccelerometer=true`；gyro 有值 |
| 相机 | `cam -l` 无 helper 警告；`-I` 有 1592×1200；PPM 5,731,217 B |

已知无害：`systemd-modules-load` 缺 `snd-seq`；`firewalld` 已停；
`monitor-sensor` 从 SSH 跑被 polkit 拒（无本地 seat）。

## 5. 坑表

| 坑 | 处理 |
|---|---|
| initramfs `echo "root:$6$..."` 展开截断 | 生成器已改单引号；配置包带 shadow-restore |
| autologin 失败后只 restart plasmalogin | tty1 残留致 TIOCSCTTY EPERM；整机重启 |
| 不装 powerdevil-safe | 空闲 DPMS 留下黑/半黑半花；必装 |
| 面板坏状态 | 长按电源 10–15 s 冷复位，或强制切一次时序 |
| BT 固件路径 | `brhperinv20.bin` 放 `qca/` 根；地址参数属 `hci_uart` |
| 改 BT 固件后热重载 | `-110` 超时，必须整机重启 |
| camera service 不启动 | 配置包已带 enable 链接 |
| Codeberg 慢 | 主机下载 + scp |
| `pkill -f` 自匹配 | 用 `[p]attern` 或 fuser |
| `sudo sh -c` 里 `$u` 被外层展开 | 写字面量或转义 |
| scp 相对路径 | 工具 cwd 会变，用绝对路径 |
| 触摸空闲风暴 | 驱动 host-read 空闲读帧已实测预防（15 分钟 0 风暴）；风暴时自愈重下；动画 keepalive 已移除 |
| 屏幕自动锁屏后“睡死” | 禁用 kscreenlocker 自动锁屏（`kscreenlockerrc`），面板 off 时 TDDI 会风暴；touch user unit 必须带 XDG_RUNTIME_DIR/DBUS_SESSION_BUS_ADDRESS |

## 6. 回滚

- 新 root 失败：`mv root root-new.bak; mv root-old root`（空盘重建则重跑
  §3）。
- ESP 失败：写回备份 ESP。
- boot_a/变砖：9008 EDL。
- 回 Android：EDL 写回 stock `boot_a`（`5cc96eae…`），userdata 不动。

## 附录 A：从 9008 全量（本轮实际路径）

1. 9008 刷 076：`tools/edl.sh qfil`（LUN0 save_persist + rawprogram1..5 +
   patch0..5）。
2. f2fs 缩 userdata：TWRP 内 `resize.f2fs -s -t 83361792 /dev/block/dm-*`
   （不要 `-F`；先完整备份）。
3. GPT：userdata 缩到 318G；尾部建 `sunuefi_root` 128G、`sunuefi_esp`
   1G；`sgdisk --verify`。
4. 之后接本文件 §1（构建）→ §2（刷写）→ §3（Fedora）。
