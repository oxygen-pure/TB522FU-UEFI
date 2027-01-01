# TB522FU（mojito）标准复现流程 — Fedora 救援/构建基线（合体 BOOT + Fedora）

_2026-12-31 审计更新。**本流程是方案 A（Android+Fedora 救援+Windows）的
Fedora 45 救援基线**：主 LUN 4Kn GPT 按第三轮 cleanroom 分区（`userdata`
**128 GiB** / `sunuefi_root` **24 GiB** / `sunuefi_esp` 1 GiB，19 `win_install`
9 GiB / 20 MSR 16 MiB / 21 `Windows` 约 285 GiB；历史 318G/48G/71G 与
Fedora-only 128G 已取代）。**方案 B（纯 WOA，当前主用）没有 Fedora root，
从纯 stock 076 QFIL 起按 `woa/cleanroom-26300/README.md` §3.1 执行。**
本流程覆盖 Fedora 45 救援系统的构建/启动/外设与 9008 刷写细节；
从纯 9008 到 Windows 驱动栈的完整 A 方案脚本路径见
[`woa/cleanroom-26300/README.md`](woa/cleanroom-26300/README.md)。
**Windows 11（WOA）线的安装、驱动与状态见
[`woa/cleanroom-26300/README.md`](woa/cleanroom-26300/README.md) 与
[`../docs/status.md`](../docs/status.md)（cleanroom 基线 acpi221 / 作者机当前 acpi229 WCN0 中断 + Pptt 版，官方 26300 ISO
cleanroom；`Mojito 控制中心` 与 Windows 原生“设置 → 高级显示”/
`ChangeDisplaySettingsEx` 的 30/60/90/120/144 刷新率切换均已可用
（2026-12-30 修复）。）**_

细节原理见 `REPRODUCE.md`、`fedora/README.md`、`sensors/README.md`、
`camera/README.md`。

## 0. 起点检查与产物

- GPT（主 LUN，4K 扇区，2026-12-24 第三轮 cleanroom 起）：`#16 userdata`
  **128 GiB**、`#17 sunuefi_root` **24 GiB**（Fedora 45 KDE 救援，实测
  8.1 GiB 已用）、`#18 sunuefi_esp` 1 GiB、`#19 win_install` 9 GiB、
  `#20 MSR` 16 MiB、`#21 Windows` 约 **285 GiB**；历史 318G/48G/71G 与
  Fedora-only 128G 已取代。新 GPT 由 `woa/cleanroom-26300/src/gpt_resize_win.py`
  生成并输出 `layout.json`；第三轮已实机验证。详见 `../docs/status.md`。
  **⚠️ Android 共存必需**：19/21 号 Windows 分区与 LUN4 `modem_a` 同为
  Microsoft Basic Data，会让原厂 UEFI 的 SPSSDxe 找不到唯一分区、Android
  启动在 `qcom_spss auth_and_reset` panic。必须给 19/21 号分区设置 GPT 属性
  BIT1，并在产品固件中应用
  `repro/uefi/patches/woa-partitiond-bit1-expose.patch`（acpi181），详见
  `repro/uefi/stages/woa-android-spss-gpt-bit1.md`。WOA 标准固件为 **acpi221**
  （EbsMarkerDxe 三套 winload/ntoskrnl 布局；ACPI/产品补丁沿用 acpi219）；作者机当前运行 **acpi229**
  （WCN0 中断 + Pptt；acpi228 EBS 诊断保留，跨启动持久化未实现），
  Windows 11 Pro 26300 官方 ISO cleanroom（现网 UBR 10253）见
  `repro/woa/cleanroom-26300/README.md`；历史阶段索引见
  `repro/uefi/stages/README.md`。
- boot_a 在 UFS boot LUN（EDL LUN4 / Linux `/dev/sde12`）；已有 stock
  `boot_a` 备份（基线 `5cc96eae…`）；9008 EDL 救砖通道可用。
- bootloader 已解锁；私有数据（WiFi 密码、蓝牙地址、序列号）不进仓。
- 构建宿主：当前能启动的 Fedora root（dnf 可用），或外部 Fedora
  （USB/容器）——`dnf --installroot` 必须在 Linux 上跑。

产物检查点（尺寸必须一致；哈希因时间戳/路径不同而不同）：

| 产物 | 检查点 |
|---|---|
| 内核 Image | 38,881,792 B |
| initramfs | 9,267,504 B |
| UKI BOOTAA64.EFI | 39,014,400 B |
| ESP | 1 GiB，FAT32，4K 扇区 |
| dual2 合体 BOOT | 100,663,296 B（boot_a 整分区） |
| Fedora root | 官方 Cloud 基底原位 dnf 约 1240 包（总 1737；2026-12-15 实测 1761），当前 `/` **24 GiB**（2026-12-24 第三轮实测 8.1 GiB 已用、16 GiB 可用；48G/128G 为历史） |
| `fedora-configs.tar.gz` | `f0e928bfda694e5e4525515b729d11fc16158a9536424aa46fc6fbf20d16a9af` |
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
# 基底 y900/m184-ctty：759ead12e 或 tip eccf7f8cd（以 repro/kernel/README.md 为准）
# 若从旧基底 759ead12e 起，先应用上游 0001..0003 提交补丁（repro/kernel/commits/*.patch），
# 再应用本仓库补丁；从 tip 起则直接应用下面补丁。
# for p in repro/kernel/commits/*.patch; do git apply "$p"; done
git apply y900-linux-working.patch
git apply seamless-refresh.patch
cp -a repro/kernel/untracked/. .
git apply touch-144-irq-falling.patch      # 必须在 untracked 之后
git apply touch-esd-idle-keep-irq.patch    # 必须在 touch-144 之后
git apply hdr-wcg.patch
git apply battmgr-current-sign.patch
git apply panel-retained-power.patch
git apply dpu-video-stop-order.patch
git apply dsi-disable-video.patch
git apply touch-wdt-recovery.patch
git apply hdr-color.patch                 # 必须在 hdr-wcg.patch 之后
# repro/configs/build-kernel.sh：defconfig → repro/configs/linux-mojito.fragment
# → tb522fu-debian/configs/ram-probe.fragment（最后合并，其 cmdline 优先），
# 产出 Image + dtb。完整 12 步顺序见 repro/kernel/README.md。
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
# 替换已有 ESP 里的 UKI（4K 扇区 FAT，mount/mtools 不可用）：
python3 tools/fat32.py replace esp.img /EFI/BOOT/BOOTAA64.EFI BOOTAA64.EFI
```

**必须** `make clean OUT=<实际目录>` 后再构建选择器，否则复用旧内核的
selector（stale stext）会让 Android 跳飞。请求页 target=1 = UEFI 默认
（本流程需要）；Android 默认则清零。

### 1.4 打包给设备的 serve 目录

`fedora-configs.tar.gz`、`modules.tar.gz`（`make modules_install
INSTALL_MOD_PATH=/tmp/stage`；再把 `repro/iris` 构建的
`mojito_iris_overlay.ko` 装进
`/tmp/stage/lib/modules/7.3.0-tb522fu-probe01+/extra/`，否则 Iris 视频
不会随系统启动——`finish-root-on-device.sh` 只写 modules-load 配置）、
`gpu-fw.tar.gz`
（解压后的 `qcom/gen80000_{gmu.bin,sqe.fw,aqe.fw}`）、`packages.txt`、
`fedora/*.sh`（入口 `setup-base.sh`）、`repro/fedora/kscreenlockerrc`、
`repro/fedora/powerdevil-safe.conf`（`finish-root-on-device.sh` 需要）、
`sensors/extract-sensor-files.sh`、
`camera/*.patch`、`libssc.tar.gz`、`hexagonrpc.tar.gz`、
`libcamera-0.7.2.tar.gz`、`TB522FU-tplg.bin`。

主机起 HTTP 服务（绑定 NCM 地址）供设备 curl：

```bash
HOST_NCM=<HOST_NCM_IP>   # 你的主机 USB-NCM 地址
python3 -m http.server 8001 --bind "$HOST_NCM" --directory .
```

## 2. 刷写（只动 boot_a 与 ESP，不碰 userdata/GPT）

1. `boot_a` 写 dual2（EDL LUN4，或 Android fastbootd），整分区回读哈希。
2. `sunuefi_esp` 写 1 GiB ESP（主 LUN，`sda18`），回读哈希。
3. 请求页保持 target=1。重启进 UEFI → UKI → initramfs。

## 3. 设备侧：Fedora root + 外设（原位，官方 Cloud 基底）

本轮（2026-12-13）验证的标准路径：先把官方 Fedora Cloud aarch64 基底
写到 `sunuefi_root`，经 UEFI/UKI/initramfs 启动，再在设备上原位执行
`setup-base.sh`。不需要外部构建宿主，也不需要 root-new 子卷切换；
§3.6 保留旧的 root-new 路径作备选。

### 3.1 NCM 与 serve（主机，无需 sudo）

```bash
nmcli device set enx021122334466 managed yes
nmcli connection add type ethernet ifname enx021122334466 con-name mojito-ncm \
  ipv4.method manual ipv4.addresses <HOST_NCM_IP>/24 ipv6.method link-local
nmcli connection up mojito-ncm
python3 tools/mojito_usb_proxy.py --bind :: --port 8899
python3 -m http.server 8001 --bind 0.0.0.0 --directory <含 serve.tar.gz 的目录>
```

### 3.2 写入官方 Cloud 基底

主机下载 Fedora 45 Cloud Base aarch64 磁盘镜像（5 GiB GPT），只取 Linux
root 分区切片写进 `/dev/sda17`（当前 24 GiB 分区；2026-12-16 WOA 前为
48/128 GiB，**不要**把整盘镜像写进分区）：

- 从 YARP/adb：`adb push fedora45-lxroot.img /data/local/tmp/`；YARP 内
  `dd if=/data/local/tmp/fedora45-lxroot.img of=/dev/block/by-name/sunuefi_root
  bs=4M conv=fsync`，回读 5 GiB 校验 sha256（本轮 `41d37d8b…`）。
- 或在任意 Linux：`dd if=fedora45-lxroot.img of=<sunuefi_root> bs=4M
  conv=fsync`。

### 3.3 启动基底并拿到 root

合体 BOOT/ESP 已按 §2 刷好（请求页 target=1）。initramfs 会建 ACM+NCM
gadget（usb0 = 10.42.0.1/24），修正 `/etc/shadow` 的 root 行，并挂载
sda17 的 `subvol=root`。

串口 root 由 **initramfs 自持的救援壳**提供：它在 `switch_root` 之前就在
ttyGS0 上启动，等目标 PID 1 出现后 `chroot /proc/1/root` 进入目标 root。
它不依赖目标 root 可写，也不依赖目标 systemd 启动 getty；即使目标卡在
`initializing`（Cloud 基底首启常见：基底没有本内核的 zram.ko，
`dev-zram0.device` 会卡住启动队列），串口仍能进 root。

串口（`/dev/ttyACM0`，115200）应出现 `bash-5.x#`（Fedora）或 `#`。
主机把 SSH 公钥追加到 `/root/.ssh/authorized_keys`，之后直接
`ssh root@10.42.0.1`（本轮全程这样驱动）。

### 3.4 原位安装（setup-base.sh）

设备（root）：

```bash
mkdir -p /var/tmp/serve
curl -o /var/tmp/serve.tar.gz http://<HOST_NCM_IP>:8001/serve.tar.gz
tar xzf /var/tmp/serve.tar.gz -C /var/tmp/serve
# 首启 systemd 可能停在 initializing（基底无本内核 zram.ko，
# dev-zram0.device 卡队列）。先装模块并加载 zram，队列即恢复：
tar xzf /var/tmp/serve/modules.tar.gz -C /usr/lib --no-same-owner
depmod -a 7.3.0-tb522fu-probe01+ && modprobe zram
# 蓝牙地址是你设备的私有数据：用 BT_ADDR=... 传入，或放到
# /var/tmp/serve/bt_addr。不提供也能继续，只是 BT 用默认地址。
BT_ADDR=<你的蓝牙地址> bash /var/tmp/serve/setup-base.sh
```

脚本依次做：

- `btrfs filesystem resize max /`（4.9G → 当前分区上限：2026-12-24 起为
  24 GiB；旧 48G/128G 为历史）；
- `dnf install` 1240 包。**必须**带
  `--setopt=proxy=http://<HOST_NCM_IP>:8899`：dnf5 对 plain-http 源不读
  `http_proxy`，而设备此时没有 DNS；fedora-cisco-openh264 是 http 源，
  失败会让整笔事务中止（本轮实测）。失败即退出，不继续后面的步骤；
- `finish-root-on-device.sh`：mojito 用户、配置包、内核模块、GPU fw、
  shadow 快照；禁用 `mojito-boot-fixes`（辅助脚本不随包分发，enable 会
  203/EXEC）和 `firewalld`（本内核起不来，作者机也是停的）；补
  `/var/lib/logrotate`（Cloud 镜像裁掉了这个空目录）；
- 厂商固件：`lpunpack -p vendor_a` 取 GPU zap / ACF / 触摸固件，以及
  Iris 视频固件（`vpu35_4v.mbn` → `qcom/vpu/vpu35_p4.mbn`）；
- WiFi 七件套 / ADSP / BT / TPLG；传感器配置与 persist registry；
- libssc + hexagonrpc + 打补丁的 iio-sensor-proxy，libcamera 0.7.2
  （源码包由 setup-base 复制到 `/var/tmp`，两个构建脚本只认那里）。

末尾必须是 `DNF_EXIT=0`、`FINISH_EXIT=0`、`VENDOR_FW_DONE`、
`provisioned`、`SENSORS_DONE`、`CAMERA_DONE`、`SETUP_DONE`。

### 3.5 首次启动与验收

```bash
sync; reboot
```

UEFI → UKI → initramfs → sda17 `subvol=root`；plasmalogin 自动登录
`mojito`（Relogin=false）；`mojito-touch-init` 与 `mojito-touch-watchdog`
都被 mask（触摸不需要 DSI 模式循环，见 §5）。
验收见 §4。相机取帧：

```bash
LIBCAMERA_LOG_LEVELS=IPASoft:DEBUG cam -c1 -C5 --file=/tmp/cam-#.ppm
# 每帧 5,731,217 B；IPASoft: Exposure 4-1215, gain 1-15.5
```

WiFi 凭据是用户私有数据，新 root 里没有：由用户在桌面里连接（连上后
`wlp1s0` 获得路由器地址，直连 HTTPS 正常）。设备无 RTC，时钟由
`mojito-time-sync` 在起网后校正。

### 3.6 备选：以现有 Fedora 作宿主（root-new）

启动现有 root，建顶层 `root-new`，用 `build-root-on-device.sh` 以
`dnf --installroot` 构建，完成后 `mv root root-old && mv root-new root`；
失败可回滚。`packages.txt` 先放到设备上：

```bash
install -m600 /var/tmp/serve/packages.txt /root/packages.txt
PROXY=http://<HOST_NCM_IP>:8899 NEW=/mnt/top/root-new PKGS=/root/packages.txt \
  bash build-root-on-device.sh
SRC=/var/tmp/serve bash finish-root-on-device.sh
```

之后的固件/provision/传感器步骤与 §3.4 相同；切换：

```bash
sync
mv /mnt/top/root /mnt/top/root-old
mv /mnt/top/root-new /mnt/top/root
sync; reboot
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
| 触控 | nt36536 空闲 IRQ 几乎不增长；无需登录时的 DSI 循环（`touch-init` 已 mask）。若出现风暴，驱动会检测固件 WDT 态并重下固件，同时有 `irq storm ... reload firmware` 兜底 |
| 音频 | Internal speakers，`paplay` 返回 0 |
| WiFi | `wlp1s0` 已连 SSID（密码用户提供） |
| 蓝牙 | `Controller <addr> (public)`，Powered，可扫描 |
| 电池 | UPower battery，charging，ADSP running |
| 传感器 | 三服务 active；`HasAccelerometer=true`；gyro 有值 |
| 相机 | `cam -l` 无 helper 警告；`-I` 有 1592×1200；PPM 5,731,217 B |

已知无害：`systemd-modules-load` 缺 `snd-seq`；`firewalld` 已停；
`monitor-sensor` 从 SSH 跑被 polkit 拒（无本地 seat）；
`iio-sensor-proxy` 首启可能没 claim 到加速度计（`HasAccelerometer=false`），
`systemctl restart iio-sensor-proxy` 即可。

## 5. 坑表

| 坑 | 处理 |
|---|---|
| initramfs `echo "root:$6$..."` 展开截断 | 生成器已改单引号；配置包带 shadow-restore |
| autologin 失败后只 restart plasmalogin | tty1 残留致 TIOCSCTTY EPERM；整机重启 |
| 不装 powerdevil-safe | 历史上空闲 DPMS 会留下黑/半黑半花；2026-12-14 起熄屏→亮屏已修好，但仍建议装（统一电源策略与电源键行为） |
| 面板坏状态 | 长按电源 10–15 s 冷复位，或强制切一次时序 |
| BT 固件路径 | `brhperinv20.bin` 放 `qca/` 根；地址参数属 `hci_uart` |
| 改 BT 固件后热重载 | `-110` 超时，必须整机重启 |
| camera service 不启动 | 配置包已带 enable 链接 |
| Codeberg 慢 | 主机下载 + scp |
| `pkill -f` 自匹配 | 用 `[p]attern` 或 fuser |
| `sudo sh -c` 里 `$u` 被外层展开 | 写字面量或转义 |
| scp 相对路径 | 工具 cwd 会变，用绝对路径 |
| 触摸空闲风暴 | 2026-12-15 定位：风暴时芯片上报 `fd fd fd…`，即固件进了看门狗复位态（厂商驱动对此有专门判断）。驱动现在按厂商做法检测该模式并重下固件（`firmware WDT state:`），失败的兜底仍是 `irq storm ... reload firmware`。空闲 host-read 不能可靠预防（仍有间歇风暴），动画 keepalive 与 userspace watchdog 都保持移除 |
| 屏幕自动锁屏后“睡死” | 禁用 kscreenlocker 自动锁屏（`kscreenlockerrc`），面板 off 时 TDDI 会风暴；touch user unit 必须带 XDG_RUNTIME_DIR/DBUS_SESSION_BUS_ADDRESS |
| 开机 X11 helper 全崩（kaccess/xembedsniproxy/gmenudbusmenuproxy/xwaylandvideobridge SIGABRT） | `/`、`/etc`、`/usr` 被误 chown 给桌面用户 → tmpfiles 不建 `/tmp/.X11-unix` → KWin 报 `Failed to create Xwayland connection sockets`，Xwayland 起不来。finish 修复顶层属主并写 tmpfiles；检查 `pgrep Xwayland` |
| accounts-daemon 226/NAMESPACE | 缺 `/run/systemd/seats`；`/usr/lib/tmpfiles.d/mojito-runtime.conf` 创建 |
| 登录后闪屏 / DPU vblank/frame-done 卡死 | `mojito-touch-init` 的 120/144 循环；触摸不需要它。finish 已 mask 用户单元，需要时手动跑（脚本头有说明） |
| 系统监视器报“缺少部分传感器”、GPU 无读数 | KDE 的 GPU 插件只枚举 PCI 设备（AMD/Intel/NVIDIA vendor ID），msm GPU 是 platform device 且没有 `gpu_busy_percent`，所以永远没有 `gpu/all/usage`。可把 `~/.local/share/plasma-systemmonitor/overview.page` 里的 GPU pie（`Face-*` + 对应 section）改成 `isSeparator=true` 消除警告（先备份）；否则忽略该警告即可 |
| 电池健康显示 0% | UPower 比 qcom_battmgr 早启动，读到 `charge_full=0`/无电压（日志 `no valid voltage ... assuming 10V`）后把 `energy-full` 锁成 0；内核侧 `state_of_health`/`charge_full` 正常。`mojito-upower-refresh.service` 在电池报出真实 `charge_full` 后重启一次 upower（finish 写入并 enable）；手动 `systemctl restart upower` 也可立即恢复 |
| 充电阈值读回与写入不一致 | 固件按 5% 步进量化：写 `end=51,start=46` 读回 `end=55,start=50`。设置后以读回值为准 |
| 到阈值瞬间电流为负 | 到 `Full` 的切换瞬间电池电流会短暂出现 -4~-6 A（电源路径切换），随后归 0；不是放电故障 |
| 任何 sleep 尝试都会卡死 | 2026-12-15 分层：`freezer`/`devices` 通过，`platform`（noirq 之后）卡死，RTC 闹钟和电源键都唤不醒；Wi-Fi/ADSP/cpuidle 已排除。无持久内核日志（ramoops 写不进、pstore_blk 在 panic 上下文不可用），继续排查需先修日志通道。deep 还会掉电面板、无 reset 可恢复。finish 已 mask `sleep/suspend/hibernate/hybrid-sleep`；电源键熄屏走 DPMS，不受影响 |
| Cloud 基底 dnf 整笔失败（openh264） | dnf5 对 plain-http 源不读 `http_proxy`，设备此时无 DNS；加 `--setopt=proxy=http://<HOST_NCM_IP>:8899` |
| dnf 全部包 `signature is not live` | Cloud 基底无 RTC，时钟停在镜像构建日；Fedora 45 的签名 key 2026-10-16 才生效。`setup-base.sh` 现在先从主机 HTTP `Date` 头对时再跑事务（2026-12-15 实测） |
| dnf 卡在 openh264 镜像中止 | 仓库 metalink 指向 `codecs`→`ciscobinary`，TLS 经 NCM 中继走不通；`setup-base.sh` 自动回退到 `fedora,updates`，`gstreamer1-plugin-openh264`/`openh264` 被 `--skip-unavailable` 跳过，需要时在主机下好 rpm 后本地安装 |
| `uresourced` SIGABRT | 本内核上崩溃，core 又让 `drkonqi-coredump-processor@*` 失败；`finish-root-on-device.sh` 已 disable（commit aa031ee） |
| 串口没有 root（首启停在 login） | 旧 initramfs 依赖目标 systemd 的 serial-getty，未启动即失联；现由 initramfs 自持救援壳（switch_root 前启动，chroot /proc/1/root），不依赖目标 systemd |
| 首启 systemd 停在 initializing | 基底没有本内核 zram.ko，`dev-zram0.device` 卡启动队列；解 modules.tar.gz + `depmod` + `modprobe zram` 即恢复，或用串口救援壳直接跑 setup |
| `mojito-boot-fixes` 203/EXEC | 辅助脚本不随包分发；finish 明确 disable（timer 也禁） |
| `firewalld` failed | 本内核起不来；finish disable（作者机同样是停的） |
| `logrotate` failed（stub state file） | Cloud 镜像裁掉空的 `/var/lib/logrotate`；finish 建目录 |
| 传感器/相机脚本报 missing `/var/tmp/*.tar.gz` | 两个脚本只认 `/var/tmp`；由 `setup-base.sh` 复制源码包 |

## 6. 回滚

- 新 root 失败：`mv root root-new.bak; mv root-old root`（空盘重建则重跑
  §3）。
- ESP 失败：写回备份 ESP。
- boot_a/变砖：9008 EDL。
- 回 Android：EDL 写回 stock `boot_a`（`5cc96eae…`），userdata 不动。

## 附录 A：从 9008 全量（历史手动路径 → 2026-12-24 A 方案脚本）

**2026-12-24 起推荐直接用 A 方案脚本**（纯 9008 实机验证通过）：
先按 [`docs/WOA-预9008与QFIL-076标准流程.md`](../docs/WOA-预9008与QFIL-076标准流程.md)
进入 9008 并做 QFIL 076（完整 XML 列表 + 绝对 `image/` 路径 + stock GPT 读取），
再 `edl_flash_cleanroom.sh`（`FLASH_BOOT_A=1 BOOT_IMG=... FEDORA_IMG=...`；
内部完成新 GPT 128G/24G/285G、Fedora root、ESP、`win_install` 与
`fix_boot_slot.py` 槽修补）→ 见
[`woa/cleanroom-26300/README.md`](woa/cleanroom-26300/README.md) 的 Fedora
`setup-base.sh` 与 Windows 两阶段部署。此路径 2026-12-24 实机跑了 8 次启动。

以下为 2026-12-16 的手动历史路径，保留作原理参考：

1. 9008 刷 076：`tools/edl.sh qfil`（LUN0 save_persist + rawprogram1..5 +
   patch0..5）。
2. f2fs 缩 userdata：TWRP 内 `resize.f2fs -s -t 83361792 /dev/block/dm-*`
   （不要 `-F`；先完整备份）。
3. GPT：userdata 缩到 318G；尾部建 `sunuefi_root` 128G、`sunuefi_esp`
   1G；`sgdisk --verify`。（历史 Fedora-only 布局；2026-12-16 WOA 随后把
   `sunuefi_root` 缩至 48G，并在 80G 空区建 19 `win_install`/20 MSR/
   21 `Windows`，见 `docs/WOA-进展.md` 与
   `repro/uefi/stages/woa-windows-offline-install.md`。）
4. 之后接本文件 §1（构建）→ §2（刷写）→ §3（Fedora）。
