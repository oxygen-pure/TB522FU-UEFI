# Fedora root 构建与配置

Fedora 45 Cloud aarch64，btrfs（`sunuefi_root`，subvol `root`）；128G 方案
把 `sunuefi_extra` 96G 用 `btrfs device add` 并入 root。启动链见
`../REPRODUCE.md` §6、§7。

> **⚠️ 128G 需要先缩 userdata**：该 f2fs partial-shrink 是 WIP。作者机
> 复查（2026-12-08）**未发现**可归因的数据损坏，但工具没有安全证明；
> 想保留 Android 数据的人先做完整块级备份，详见
> [`../../docs/警告-128G-userdata-风险.md`](../../docs/警告-128G-userdata-风险.md)。

## 2026-12-12 非破坏性 Fedora root 复现

不缩分区、不覆盖现有 root：在现有 btrfs 上新建 subvolume，按作者机
已装包名重建一份 Fedora 45 root，再应用本目录配置包、干净树内核模块
和自定义用户态。作者机结果：**1681 个 RPM、约 6.3 GiB**；包版本取自
复现当天的 Fedora 45 `fedora`/`updates`（不是逐字节同版本），
`packages.txt` 是作者机包名清单（sha256 `d41ddb2a…`）。

```bash
# 1) 独立 subvolume；不要动 / 和现有数据
btrfs subvolume create /repro-fedora-45
mkdir -p /repro-fedora-45/{proc,sys,dev,run,etc}
mount --bind /proc /repro-fedora-45/proc
mount --bind /sys  /repro-fedora-45/sys
mount --bind /dev  /repro-fedora-45/dev
mount --bind /run  /repro-fedora-45/run
cp /etc/resolv.conf /repro-fedora-45/etc/resolv.conf

# 2) 按包名安装（--skip-unavailable 跳过仓库里没有的旧包/第三方包）
# dnf.conf 里的 proxy 若不可达，复制一份去掉 proxy；同时 unset 代理环境变量
cp /etc/dnf/dnf.conf /tmp/dnf-noproxy.conf && sed -i '/^proxy=/d' /tmp/dnf-noproxy.conf
env -u http_proxy -u https_proxy -u HTTP_PROXY -u HTTPS_PROXY \
  dnf --config=/tmp/dnf-noproxy.conf --installroot=/repro-fedora-45 \
  --releasever=45 --use-host-config \
  --repo=fedora,updates,fedora-cisco-openh264 \
  --setopt=install_weak_deps=False -y \
  install --skip-unavailable $(cat packages.txt)

# 3) 用户、配置包、内核模块
chroot /repro-fedora-45 /usr/sbin/useradd -u 1000 -U -m \
  -G wheel,video,audio,input,render -s /bin/bash mojito
tar xzf fedora-configs.tar.gz -C /repro-fedora-45
# 用干净树构建的模块；推荐直接 make modules_install INSTALL_MOD_PATH=目标
make -C <y900-linux> O=<out> ARCH=arm64 LLVM=1 \
  INSTALL_MOD_PATH=/repro-fedora-45 modules_install
depmod -b /repro-fedora-45 7.3.0-tb522fu-probe01+
```

注意事项（本轮实际踩到）：

- dnf 安装早期可能报 `/etc/passwd`/`/etc/group` 不存在（包顺序），
  不影响最终安装；`useradd` 放在 dnf 之后。
- **不要**把 `tar czf ... -C modstage .` 生成的 `./` 模块包直接以 root
  解到目标根：`./` 会把目标 root 的属主改成打包用户，并可能用普通
  目录覆盖 `/lib -> usr/lib` 符号链接。用 `make modules_install`，
  或 `tar --no-same-owner` 并先确认 `/lib` 是符号链接。
- 在宿主机上用 `systemctl --root=/repro-fedora-45 is-enabled ...`
  检查；不要在 chroot 里再传 `--root=/repro-fedora-45`（会变成
  目标内的 `/repro-fedora-45/repro-fedora-45`）。
- dnf 还会装一个 Fedora 官方 `7.3.8` 内核并生成它的 initramfs；UEFI
  Image 用的是自建的 `7.3.0-tb522fu-probe01+`，两者互不影响。

验证（离线，不需要启动这份 root）：

```bash
chroot /repro-fedora-45 /usr/bin/rpm -qa | wc -l          # 1681
chroot /repro-fedora-45 /usr/bin/rpm -q plasma-desktop kwin iio-sensor-proxy libcamera
chroot /repro-fedora-45 /usr/bin/id mojito                 # uid=1000, video/input/render...
systemctl --root=/repro-fedora-45 is-enabled mojito-sensors mojito-hexagonrpcd iio-sensor-proxy
sha256sum /repro-fedora-45/usr/lib/modules/7.3.0-tb522fu-probe01+/kernel/drivers/gpu/drm/msm/msm.ko
# 期望 c571cb16…（与作者机运行模块逐字节一致）
```

自定义用户态按 [`../sensors/README.md`](../sensors/README.md) 与
[`../camera/README.md`](../camera/README.md) 在该 root 内构建：
libssc 0.4.4、hexagonrpc 0.5.0、iio-sensor-proxy 3.9（claim 补丁）、
libcamera 0.7.2（两个补丁）。本轮四者都在该 root 内编译安装成功；
libcamera 的 `libcamera.so.0.7.2` 与两个 IPA 文件按 camera README 安装，
IPA 里确认有 `CameraSensorHelperOv02b10`。**与作者机运行中的二进制
哈希不同**（libssc/hexagonrpc/iio/libcamera 的构建路径、时间戳和
编译选项不同；版本号一致），不是 bit-identical。
**这份 root 没有改启动项、没有启动过**；启动链本身的验证见
`../REPRODUCE.md` §8/§9。

## 系统更新策略（2026-12-12）

dnf 本身可用；`dnf check-update` 返回 100 只是“有更新”，不是错误。
如果报“could not connect ... over proxy 10.42.0.215”，是旧的宿主代理：
检查并去掉 `/etc/dnf/dnf.conf` 和 `/etc/profile.d/mojito-proxy.sh` 里的
不可达 proxy；这台设备直连 Fedora 镜像即可。

**不要直接 `dnf upgrade`。** 下面这些包被本项目替换/自编译，RPM
更新会覆盖它们：

| 包 | 被覆盖的东西 | 后果 | 恢复 |
|---|---|---|---|
| `libcamera` `libcamera-ipa` `libcamera-tools` `pipewire-plugin-libcamera` | 带 `ov02b10` helper + 1592×1200 补丁的 `libcamera.so.0.7.2` 和 IPA | 相机回到欠曝/无全分辨率 | 按 [`../camera/README.md`](../camera/README.md) 重编/安装 |
| `iio-sensor-proxy` | 带 SSC 后端和 claim 补丁的 `/usr/libexec/iio-sensor-proxy` | accel/光感/接近失效 | 按 [`../sensors/README.md`](../sensors/README.md) 重编/替换 |
| `kernel*` | Fedora 内核 RPM（UEFI 实际启动的是自定义 7.3.0 UKI） | 多装一个内核、跑 dracut/kernel-install；对 UEFI 启动无帮助 | 排除即可，不需要重装自定义内核 |

`libssc`、`hexagonrpc`、`mojito-sensors` 在 `/usr/local`，不是 RPM，dnf
不会动；但 `pipewire`/`wireplumber` 大版本更新可能影响相机链路，更新后
要复验。

推荐的一次性更新命令：

```bash
sudo dnf --exclude=libcamera,libcamera-ipa,libcamera-tools,pipewire-plugin-libcamera,iio-sensor-proxy,kernel,kernel-core,kernel-modules-core,kernel-modules-extra,kernel-headers upgrade
```

如果长期固定，可在 `/etc/dnf/dnf.conf` 加一行（glob 会挡住这些包的
安全更新，按需使用）：

```ini
exclude=libcamera* iio-sensor-proxy kernel* pipewire-plugin-libcamera
```

更新后复验：

```bash
cam -l
cam -c1 -C1 --file=/tmp/cam.ppm
/usr/local/bin/mojito-sensorsctl
kscreen-doctor -o | grep -E "HDR:|Color resolution"
```

相机/传感器异常时，按上面两个 README 重装对应组件即可；不用重刷
UEFI/ESP。Fedora 45→46 的大版本升级不支持直接做，等于重跑 Fedora
配方。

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
- `packages.txt`：作者机 1681 个已装包名清单（sha256 `d41ddb2a…`），
  用于非破坏性 Fedora root 重建；不含版本号，dnf 取当时的 Fedora 45
  最新版本。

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
