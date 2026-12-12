# Fedora root 构建与配置

Fedora 45 Cloud aarch64，btrfs（`sunuefi_root`，subvol `root`）；128G 方案
把 `sunuefi_extra` 96G 用 `btrfs device add` 并入 root。启动链见
`../REPRODUCE.md` §6、§7。

> **⚠️ 128G 需要先缩 userdata**：该 f2fs partial-shrink 是 WIP。作者机
> 复查（2026-12-08）**未发现**可归因的数据损坏，但工具没有安全证明；
> 想保留 Android 数据的人先做完整块级备份，详见
> [`../../docs/警告-128G-userdata-风险.md`](../../docs/警告-128G-userdata-风险.md)。

## 2026-12-08 修复：tty2 控制台 / 重复会话

作者机曾出现：开机约 2 分钟后屏幕变成启动控制台（不是桌面），KWin 还在
tty1 但活动 VT 变成 tty2。根因是：

- `mojito-boot-fixes.timer` 设的是 `OnBootSec=120s`，在图形会话已经起来
  之后才重启 `systemd-logind`；
- `plasmalogin` 的 autologin 配了 `Relogin=true`，logind 重启后会**再开
  一个 autologin 会话**，落到下一个空闲 VT（tty2）；tty1 的旧 KWin 还占着
  DRM，tty2 的新会话拿不到显示，于是 tty2 只剩控制台，VT 也切不回去。

本目录的配置包已修正：

- 删除 `mojito-boot-fixes.timer`；
- `mojito-boot-fixes.service` 改为早期运行：`After=dbus-broker.service`、
  `Before=plasmalogin.service`，`WantedBy=graphical.target`；
- `plasmalogin.conf.d/autologin.conf` 改为 `Relogin=false`。

安装后执行：

```bash
systemctl disable --now mojito-boot-fixes.timer 2>/dev/null
systemctl enable mojito-boot-fixes.service
```

作者机当前采用的最小修复是：禁用 timer + `Relogin=false`（未启用早期
service）。如果某次启动出现 WiFi/蓝牙/会话创建失败，手工跑一次
`/usr/local/sbin/mojito-boot-fixes` 即可。

## 作者机安全配置（可选，2026-12-08）

这台机器的 suspend/DPMS 恢复不可靠：电源键默认会 Sleep 或 PromptLogout，
而面板关屏后再开可能黑屏/花屏。作者机把电源键设为 NoAction 并关闭空闲
熄屏/自动休眠，避免再进入坏状态。完整文件见本目录
[`powerdevil-safe.conf`](powerdevil-safe.conf)；安装：

```bash
install -Dm644 powerdevil-safe.conf ~mojito/.config/powerdevilrc
chown mojito:mojito ~mojito/.config/powerdevilrc
systemctl --user restart plasma-powerdevil
```

内容如下（三个 profile 相同）：

```ini
[AC][Display]
DimDisplayWhenIdle=false
DimDisplayIdleTimeoutSec=0
TurnOffDisplayWhenIdle=false
TurnOffDisplayIdleTimeoutSec=0
TurnOffDisplayIdleTimeoutWhenLockedSec=0
LockBeforeTurnOffDisplay=false

[AC][SuspendAndShutdown]
PowerButtonAction=0
AutoSuspendAction=0
AutoSuspendIdleTimeoutSec=0
```

`Battery`/`LowBattery` 两个 profile 同样设置。之后关机用长按电源
10–15 秒或系统菜单；锁屏用 `Meta+L`。这是作者机的安全折中，不是
“电源键熄屏/亮屏已修好”的声明。

## 配置包

`fedora-configs.tar.gz` 是作者机 `/etc` 的安全子集，外加
`/usr/local/sbin/fake-hwclock`（RTC 兜底脚本）：

- systemd：`mojito-boot-fixes`、`mojito-shadow-restore`、
  `mojito-wcn-pwrseq-early`、`mojito-wifi-coldplug`、`fake-hwclock-*`、
  `mojito-time-sync`、`tb522fu-bluetooth-address@`（模板已 mask；地址由
  root-only `qca-bdaddr.conf` 提供）、`efi.automount`/`efi.mount`
  （masked，ESP 是 4K 扇区 FAT）、`unbound-anchor`（masked）、
  `mojito-hexagonrpcd`（SSC 文件服务）、`iio-sensor-proxy` 的 retry
  drop-in、`mojito-sensors`（gyro/计步 D-Bus；脚本和 D-Bus 策略一并
  打包在 `usr/local/{sbin,bin}` 与 `etc/dbus-1/system.d`）。
- 时区：`etc/localtime -> /usr/share/zoneinfo/Asia/Shanghai`（默认 CST）。
- modprobe：`ath12k-debug`、`cfg80211-regdom`、`firewalld-sysctls`、
  `pwrseq-debug`、`qmi-debug`、`tuned`。
- modules-load：`mojito-audio`、`mojito-camera`（只提前加载
  `system_heap`；相机 camss/CCI/sensor 由 `mojito-camera.service`
  显式 `modprobe`，绕过强制 cmdline 的 `modprobe.blacklist`）。
- Iris 硬解不随配置包提供：模块和 vendor 固件按
  [`../iris/README.md`](../iris/README.md) 构建/提取；装好后
  `/etc/modules-load.d/mojito-iris.conf` 加 `qcom-iris` +
  `mojito_iris_overlay`。
- NetworkManager/resolved/plasmalogin/systemd-network/udev。
- ALSA UCM：`sm8750/TB522FU.conf`、`Qualcomm/sm8750/TB522FU/HiFi.conf`。

**不包含**（必须由复现者自己提供）：`qca-bdaddr.conf`（蓝牙地址）、
`99-mojito-dns.conf`（作者 LAN）、`/etc/shadow`、SSH 公钥、`/home`、
`/etc/ssh`、任何固件二进制。`80-tb522fu-bluetooth.rules` 只触发设置
地址的服务，不含地址本身。

## 相机（libcamera / PipeWire，2026-12-12）

OV02B10 已经在主线上工作，应用层走 libcamera 的 `simple` pipeline +
软件 ISP，再由 PipeWire 暴露给应用。作者机实测：

- `cam -c1 -C1 --file=/tmp/cam.ppm` → 1592×1200 ABGR8888，~32 fps；
- WirePlumber 出现 `media.class=Video/Source`、
  `node.description="Built-in Back Camera"`；
- `pipewiresrc` → PNG，640×480/1280×720/1592×1200 已验证
  （1592 需 `../camera/` 的 range-max 补丁）。
- **AE helper + 全分辨率**：libcamera 0.7.2 没有 `ov02b10` helper，soft
  IPA 会把增益寄存器 16 当成 16×，画面严重欠曝；同时它的常见分辨率表不含
  软件 ISP 的真实上限 1592×1200。按
  [`../camera/README.md`](../camera/README.md) 应用两个 libcamera 补丁并
  构建/安装（`libcamera.so` + `/usr/local` 下的 IPA/tuning），AGC 日志应
  变为 `gain 1-15.5`，PipeWire 应出现 `1592x1200`。`dnf update libcamera`
  会覆盖系统 `libcamera.so`，升级后需重装。

### 依赖/安装

内核必须有：

```text
CONFIG_MEDIA_CONTROLLER=y
CONFIG_VIDEO_DEV=m
CONFIG_V4L2_SUBDEV_API=y
CONFIG_VIDEO_QCOM_CAMSS=m
CONFIG_VIDEO_OV02B10=m
CONFIG_DMABUF_HEAPS=y
CONFIG_DMABUF_HEAPS_SYSTEM=m
```

（`repro/configs/linux-mojito.fragment` 已包含；当前作者机内核还是
旧 cmdline，相机模块在 `modprobe.blacklist` 里，服务会显式加载。）
这些是 `=m`，必须把内核模块（`qcom_camss`、`ov02b10`、
`system_heap` 及依赖）用 `make modules_install` 装进 Fedora root 的
`/lib/modules/<ver>/`，否则 `modprobe` 找不到。

Fedora 包：

```bash
dnf install libcamera libcamera-tools pipewire-plugin-libcamera \
  pipewire-gstreamer gstreamer1-plugins-good
```

把本目录配置包展开到 `/`（至少包含）：

```text
etc/systemd/system/mojito-camera.service
etc/modules-load.d/mojito-camera.conf
etc/udev/rules.d/90-mojito-dma-heap.rules
```

```bash
tar xzf fedora-configs.tar.gz -C /
systemctl daemon-reload
systemctl enable --now mojito-camera.service
udevadm control --reload-rules
udevadm trigger --subsystem-match=dma_heap
usermod -aG video mojito   # 已在该组则忽略
```

`mojito-camera.service` 在 `graphical.target` 之前显式 `modprobe`
相机模块（绕过 cmdline blacklist）；`90-mojito-dma-heap.rules` 把
`/dev/dma_heap/system` 设为 `root:video 0660`。

### 验证

```bash
cam -l
cam -c1 -C1 --file=/tmp/cam.ppm
ls -l /tmp/cam.ppm        # 5,731,217 B PPM（1592×1200 RGB）

# PipeWire（在桌面用户的会话里；node 号用 wpctl status 查）
wpctl status | grep -A2 -B2 'Built-in Back Camera'
gst-launch-1.0 -v pipewiresrc target-object=<id> num-buffers=1 \
  ! video/x-raw,width=1280,height=720 ! videoconvert ! pngenc \
  ! filesink location=/tmp/cam.png
```

`cam` 需要 `XDG_RUNTIME_DIR=/run/user/1000` 和 EGL/Adreno（Mesa）。
若 `cam` 报 `dma-heap allocation failure`，检查：

```bash
ls -l /dev/dma_heap/
# system 必须是 root:video 0660；reserved/default_cma_region 保持 0600
```

libcamera 会先尝试 `reserved` CMA heap；把它开放给用户会 4 个
7.6 MB buffer 就 ENOMEM。不要为了“省事”chmod 666 整个目录。

### 已知限制

- GStreamer `v4l2src` 不能用：它没有 packed 10-bit Bayer 映射，
  pipeline 是 `pBAA`；`bggr`/`bggr10le` 分别是 `BA81`/`BG10`，
  格式不匹配会 `EPIPE`。raw 用 `v4l2-ctl` 直接抓 `pBAA`。
- CSID 980 没有 plain-packing；清 `RDI_CFG1_PACKING_FORMAT_MIPI`
  走 `_2X8_PADHI_LE`/BG10 实测空帧/卡流。
- 没有 `ov02b10.yaml` 标定（CCM/ALSC/AWB），软件 ISP 回退到
  `uncalibrated.yaml`；AE 已由 [`../camera/README.md`](../camera/README.md)
  的 helper 修正，色彩/噪声仍是默认值。
- 软件 ISP 的真实上限是 1592×1200（debayer 左右各留 4 像素边界）；
  range-max 补丁后 PipeWire 可出该尺寸。1600×1200 需要牺牲边缘插值，
  不是真实全分辨率。

## 传感器（SSC，2026-12-12）

加速度/方向 + 环境光 + 接近（proximity）已通过 ADSP SSC 工作；这不是 AP 的 IIO，而是
QRTR service 400 → `hexagonrpcd` → libssc → iio-sensor-proxy 的 SSC 后端。
配置包带：

- `etc/systemd/system/mojito-hexagonrpcd.service`
- `etc/udev/rules.d/81-mojito-ssc-accel.rules`
- `etc/systemd/system/iio-sensor-proxy.service.d/10-mojito-retry.conf`
- `etc/ld.so.conf.d/mojito-local.conf`

但 libssc、hexagonrpc、带 SSC 的 iio-sensor-proxy 二进制不随包分发；
按 [`../sensors/README.md`](../sensors/README.md) 构建/安装，再用
[`../sensors/extract-sensor-files.sh`](../sensors/extract-sensor-files.sh)
从自己的设备提取 vendor `sensors/config` 和 persist registry。装好后
enable 两个服务并重启（SSC/QMI 需要干净启动）。accel 的
`ACCEL_MOUNT_MATRIX` 也在 udev 规则里（vendor orient 的 180° 旋转，
`0,1,0;-1,0,0;0,0,1`；原 vendor 矩阵横竖正确但上下反）。

验证：

```bash
systemctl status mojito-hexagonrpcd iio-sensor-proxy
busctl get-property net.hadess.SensorProxy /net/hadess/SensorProxy \
  net.hadess.SensorProxy HasAccelerometer   # true
busctl get-property net.hadess.SensorProxy /net/hadess/SensorProxy \
  net.hadess.SensorProxy LightLevel
busctl get-property net.hadess.SensorProxy /net/hadess/SensorProxy \
  net.hadess.SensorProxy HasProximity    # true
monitor-sensor
```

翻转设备后 `AccelerometerOrientation` 会变化；Android sensor list 确认
有 gyro 和计步。gyro/计步由 `mojito-sensors` D-Bus 服务提供，用
`mojito-sensorsctl` 读取（实走 16 步计 16）；平板没有磁力计/指南针。

## 时间 / RTC（2026-12-11 实测）

**硬件 RTC 对 AP 是只读的**：`rtc-pm8xxx` 的 raw 计数器写入返回
`EPERM`；`timedatectl set-time` 可以改系统时钟，但 `hwclock -w` 无法
把时间写进 RTC。EFI 变量存储在这台机器上也是只读（`efivarfs` 挂载
`ro`，写 `RTCInfo` 返回 `EROFS`），产品核的
`PianoNvRuntimeWriteCheck` 也明确禁止 runtime NV 写入。还试过把 offset
写进 PMIC SDAM（`spmi_sdam1` 0x50，带 `MOJR` magic）：当次 boot
`hwclock -w` 成功、RTC 读回正确，但**重启后 XBL 把 SDAM 清 0**，不持久。
所以 Linux 侧没有可持久化的硬件 RTC 存储；不要再试
`allow-set-time`/`hwclock -w`/EFI offset/SDAM，这三条都已实测失败。

构建阶段的最终方案（在 Fedora root 构建时从 tarball 安装并 `enable`，
不是首次启动后手敲）：

- `fedora-configs.tar.gz` 带 `etc/localtime -> Asia/Shanghai`（默认 CST，
  别的时区自己改）；
- `usr/local/sbin/fake-hwclock` + `fake-hwclock-load.service` +
  `fake-hwclock-save.timer`：开机先恢复上次保存的时间；`save` 只在
  `timedatectl show -p NTPSynchronized` 为 `yes` 时写状态，避免把
  1970/旧时间覆盖回去；timer 每 1 分钟尝试一次；
- `mojito-time-sync.service`：网络上线后跑 `chronyc waitsync` +
  `chronyc makestep`，不用等 chrony 自己慢慢 step。

安装/确认：

```bash
install -Dm755 fake-hwclock /usr/local/sbin/fake-hwclock
install -d -m 755 /var/lib/fake-hwclock
systemctl enable --now fake-hwclock-load.service \
  fake-hwclock-save.timer mojito-time-sync.service
/usr/local/sbin/fake-hwclock save   # NTPSynchronized=yes 时才会写
```

**边界**：RTC 本身仍读 1970；`timedatectl` 的 `RTC time` 会一直显示
1970。系统时间在 fake-hwclock 恢复 + NTP step 后是正确的。要让硬件
RTC 真持久化，需要改 PMIC/UEFI 固件权限或提供可写 nvmem/EFI offset；
这是平台固件任务，不是 Fedora 配置能解决的。

## 音频

- `../audio/TB522FU.conf`：UCM；`../audio/ucm.tar.gz`：按
  `/usr/share/alsa/ucm2` 展开。
- `../audio/topology-src/`：公开的 audioreach-topology 模板集合；
  `../audio/tb522fu-m4/`：项目的 `TB522FU.m4` + 三个子模板（来自
  `tb522fu-debian` `e77aeae`）。用 m4 展开 + `alsatplg -c` 可逐字节
  重建 `TB522FU-tplg.bin`（`87ab7a2b…`），见 `../audio/README.md`。
- ACF `aw88461_acf.bin` 是厂商二进制，从你自己的 vendor 镜像
  `/firmware/aw882xx_acf.bin` 提取（4,112 B，作者机 `6cfebc68…`）。

## 固件

- Wi-Fi：modem 分区 `image/peach/` 的 `amss20.bin`（整容器）、
  `phy_ucode20.elf`、`bdwlan.elf`、`regdb`、`tmel`、`aux`、`qdss`。
- BT：bluetooth 分区 `image/` 的 `brhbtfw20.tlv`、`brhbtnv20.bin`。
- ADSP：modem `image/` 的 `adsp.mdt`/`adsp.b00..b14`/`adsp_dtb`。
- GPU：`super` 的 `/firmware/gen80000_zap.mbn`（原厂签名）。
- 全部从**自己的设备**提取；见 `../device/README.md`。

## 128G 与验证

见 `../REPRODUCE.md` §7、§9。`df /` = 128G；
`btrfs filesystem show /` 两个设备；`/home/mojito` 在 root 上。
