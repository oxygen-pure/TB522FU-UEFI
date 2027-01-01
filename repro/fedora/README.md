# Fedora root 构建与配置

Fedora 45 Cloud aarch64，btrfs（`sunuefi_root`，subvol `root`）；当前 A 方案
root 为 **24 GiB**（16 `userdata` 128 GiB / 18 ESP / 19 `win_install` / 20 MSR /
21 Windows 约 285 GiB，见 `repro/woa/cleanroom-26300/README.md`）；B 方案
（当前主用）没有 Fedora root。128G 合并 `sunuefi_extra` 与 48G/71G 为历史方案。
启动链见 `../REPRODUCE.md` §6、§7。

> **⚠️ 128G 需要先缩 userdata**：该 f2fs partial-shrink 是 WIP。作者机
> 复查（2026-12-08）**未发现**可归因的数据损坏，但工具没有安全证明；
> 想保留 Android 数据的人先做完整块级备份，详见
> [`../../docs/警告-128G-userdata-风险.md`](../../docs/警告-128G-userdata-风险.md)。

## 2026-12-12 非破坏性 Fedora root 复现

不缩分区、不覆盖现有 root：在现有 btrfs 上新建 subvolume，按作者机
已装包名重建一份 Fedora 45 root，再应用本目录配置包、干净树内核模块
和自定义用户态。作者机 2026-12-12 subvolume 流程结果：**1681 个 RPM、约 6.3 GiB**
（原位流程的总包数是 1737，2026-12-15 实测 1761）；包版本取自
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
如果报“could not connect ... over proxy <HOST_NCM_IP>”，是旧的宿主代理：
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
systemctl disable mojito-boot-fixes.service   # 辅助脚本不随包分发
```

作者机当前采用的最小修复是：禁用 timer + `Relogin=false`，**不启用**早期
service。配置包只带 unit、不带 `/usr/local/sbin/mojito-boot-fixes`；如果
enable 它，每次启动都会 203/EXEC 失败（2026-12-13 clean-room 实测），所以
`finish-root-on-device.sh` 明确 disable。确实需要早期修复时，重启对应服务
（NetworkManager/bluetooth），不要重启 systemd-logind。

## 电源策略：必装（2026-12-08 初版，2026-12-14 修订）

`suspend`（s2idle/deep）仍不能恢复，所以策略保持禁用自动挂起、默认不做
空闲熄屏/调暗。**熄屏/亮屏本身已经修好**（2026-12-14）：面板保持供电和
初始化，DSI 链路和 DPU 正常断电/上电（`keep_panel_on=1`，见
`repro/kernel/panel-retained-power.patch`），实测连续 3 次熄屏→触摸唤醒
恢复。因此电源键可以安全地做“切换屏幕开关”：

- `PowerButtonAction=128`（ToggleScreenOnOff）：短按熄屏，再按或触摸亮屏；
- 长按 10–15 秒仍是硬件强制关机；
- 自动挂起、空闲熄屏/调暗默认关闭；需要空闲熄屏可在 KDE 里自行开启。

`finish-root-on-device.sh` 会把本文件装到 `~mojito/.config/powerdevilrc`
（首次启动前就位）。完整文件见本目录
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
PowerButtonAction=128
AutoSuspendAction=0
AutoSuspendIdleTimeoutSec=0
```

`Battery`/`LowBattery` 两个 profile 同样设置。短按电源键 = 屏幕开/关
（不是挂起）；长按 10–15 秒或系统菜单关机；锁屏用 `Meta+L`。
sleep/suspend/hibernate/hybrid-sleep target 由 finish 脚本 mask：s2idle
卡在 `PM: suspend entry`、deep 无法恢复，DPMS 熄屏不受影响。

### 三个电源挡位（KDE / PPD）

`tuned-ppd` 提供 `net.hadess.PowerProfiles` 接口，KDE 的三个挡位映射到
tuned：

| 挡位 | tuned profile | 实际效果 |
|---|---|---|
| 节能 | `mojito-powersave` | governor 回 `schedutil`，CPU 小核 2.2GHz、大核 2.8GHz、GPU 832MHz |
| 平衡 | `balanced` | schedutil 全频（3.53/4.09GHz、GPU 1.1GHz） |
| 性能 | `throughput-performance` | performance governor（锁高频） |

stock 的 `powersave` profile 在通用 cpufreq 上不会限制最大频率，所以
`power-saver` 和 `balanced` 原本没有区别；kit 写入
`/etc/tuned/profiles/mojito-powersave/` 并在 `/etc/tuned/ppd.conf` 里把
`power-saver` 指过去。三个挡位在 KDE 电源设置里切换即生效。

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
- ADSP：共 68 个文件（`adsp.mdt`、`adsp.b00..b57` + `adsp.b59`、`adsp_dtb.mdt`+`adsp_dtb.b00..b02`、5 个 `.jsn`）；见 `repro/uefi/stages/woa-acpi216-adsp-battery.md`（旧 `b00..b14` 过时）。
- GPU：`super` 的 `/firmware/gen80000_zap.mbn`（原厂签名）。
- 全部从**自己的设备**提取；见 `../device/README.md`。

## 128G 与验证（历史容量方案）

见 `../REPRODUCE.md` §7、§9。当时 `df /` = 128G；
`btrfs filesystem show /` 两个设备；`/home/mojito` 在 root 上。
2026-12-16 后曾为 48 GiB/Windows 71 GiB；2026-12-24 第三轮 cleanroom 将 A
方案调整为 24 GiB root + Windows 约 285 GiB，当前验证见 `../../docs/status.md`
与 `woa/cleanroom-26300/README.md`。

## 2026-12-13 设备侧 clean-room 实测（非破坏式子卷）

按本 README 的非破坏式流程，在设备上从 `packages.txt` 重建了一份
Fedora 45 root（1683 RPM，dnf 退出 0），装入干净树内核模块与 GPU/
音频固件，子卷切换后直接启动到 KDE。关键补充步骤：

1. **root 建在顶层 subvolume**：`dnf --installroot` 的目标必须是
   top-level 的子卷（`mount -t btrfs -o subvolid=5 ...` 后创建），
   最后 `mv root root-old && mv root-new root`；initramfs 只认
   `subvol=root`。
2. **initramfs 的 shadow 处理**：老旧生成器的 `echo "root:$6$…"` 会
   被 shell 展开导致 root 行截断；生成器已改单引号。为兼容旧镜像，
   安装本目录的 `mojito-shadow-restore` 与一份
   `/etc/shadow.mojito-base`，并 enable 配置包里的
   `mojito-shadow-restore.service`（sysinit 阶段恢复完整用户库，早于
   plasmalogin）。否则 PAM 报 “Authentication service cannot retrieve
   authentication info”，autologin 失败。
3. **自动登录失败后整机重启**：只 `systemctl restart plasmalogin`
   会因 tty1 残留会话让 helper `TIOCSCTTY` EPERM（exit 4），一直
   restart 循环；改 shadow/配置后必须 reboot。
4. **powerdevil-safe.conf 建议安装**（历史原因是 DPMS 黑屏，2026-12-14 已修；仍推荐用于统一电源策略/电源键行为，见上一节）。
5. GPU 固件：`qcom/gen80000_{gmu.bin,sqe.fw,aqe.fw}` 需**解压后**放入
   （本内核未开 `CONFIG_FW_LOADER_COMPRESS`，不能直接用 Fedora 的
   `.zst`）；zap 用本机 `super` 提取的 `gen80000_zap.mbn`。
6. `zram`/`zsmalloc` 是模块：必须 `make modules` 后
   `INSTALL_MOD_PATH=<root> modules_install`，并在新 root 里 depmod；
   缺失时 zram-generator 会拖慢启动。

实测结果：mojito 自动登录 KDE；kwin `freedreno / Adreno 830 /
OpenGL ES 3.2 Mesa 26.2.8`；DSI 3840×2560@144 Hz；zram0 8 GiB；
usb0 10.42.0.1/24（NCM）；userspace 12.8 s。`systemd-modules-load`
因缺 `snd-seq` 报错，属已知 cosmetic。

### 触摸：TE 维持 + 风暴自愈（2026-12-13，实机定稿）

记录依据：`docs/设计说明.md`「触摸服务」节——“固件只在屏幕刷新时扫描，所以每帧
翻转右下角一个像素维持 TE”；144 Hz 下降沿 IRQ 见本目录补丁与 `repro/kernel/README.md`。
Linux 侧的坏状态特征：`nt36536` 中断 **~700–800 次/秒但没有触点事件**，
面板仍在显示；一次 DSI mode cycle（unprepare/prepare + 固件重下）能清掉。
好状态空闲时 IRQ 计数几乎不增长。`powerdevil-safe.conf` 关掉了空闲 DPMS，
所以必须由用户态主动维持帧流/自愈。

- 驱动（按 §6 的补丁顺序）：`touch-144-irq-falling.patch` 之后应用
  [`touch-esd-idle-keep-irq.patch`](../kernel/touch-esd-idle-keep-irq.patch)。
  后者把 follower 的“1.5 s 无中断就停 IRQ”改为：不再停 IRQ，并在
  无中断时最多重下固件 3 次（resume 用的 no-eng-reset 路径）后回退；
  同时统计 IRQ 速率，检测到 >300/s 的持续风暴也重下固件（每次
  panel cycle 内带退避）；另在“1.5 s 无中断”时做一次**丢弃式报文读取**
  （host-read keepalive）。**2026-12-13 实测**：风暴 798/790/779 次/秒
  连续三次触发重下后中断计数停住；随后 15 分钟隔离测试（无 keepalive、
  无 watchdog）只出现 boot 初期 2 次风暴，之后约 14 分钟 0 次、IRQ 平稳、
  读失败 0 —— 根因是固件需要主机周期读报文，host-read 即可预防。
- 用户态（`fedora-configs.tar.gz` 已带，但两个 unit 都**不再自动启用**）：
  - `mojito-touch-init.service`：登录后 20 s 强制 `144→120→144`，原本用于
    让触摸 IC 初始化。**2026-12-15 起 mask**：实测触摸不需要这个循环，
    而循环会让登录时闪屏、并可能把 DPU 拖进 vblank 超时后的黑屏。脚本
    保留在包内，仅供手工风暴实验（`systemctl --user start` 前需先
    `unmask`）；`finish-root-on-device.sh` 写入 `~/.config/systemd/user`
    的 `/dev/null` 链接。
  - `mojito-touch-watchdog.service`：[`mojito-touch-watchdog.py`](mojito-touch-watchdog.py)
    每 2 s 采样 `/proc/interrupts` 的 `nt36536` 速率，>300/s 即切
    `120→144` 一次把 IC 拉回。**2026-12-13 原位 clean-room 起不再自动
    启用**：实测它的 DSI 切换会重置驱动的 ESD 重试预算（每 cycle
    3 次重下），切换本身又触发下一轮风暴，形成约 30 秒一次的自持循环，
    用户看到触控周期性中断。停用后 boot 初期约 3 次风暴内自愈，随后
    3 分钟 IRQ 完全静止、0 风暴；驱动 host-read + 风暴重载已足够。
    需要时手工 `systemctl --user start mojito-touch-watchdog`。
- **不放 keepalive（2026-12-13 用户决定）**：此前用“右下角 4×4 像素每
  16 ms 翻转”预防空闲风暴；用户不接受常驻动画窗口，已从配置包移除。
  根因已定位并改在驱动里：固件需要主机周期性读报文，`touch-esd` 补丁在
  1.5 s 无中断时做一次丢弃式读取，即替代了像素 keepalive。15 分钟隔离
  实测（无 keepalive/无 watchdog）boot 后 14 分钟 0 风暴、IRQ 平稳。
- 验证：
  ```bash
  grep " nt36536" /proc/interrupts   # 空闲应几乎不增长；>300/s 为坏状态
  systemctl --user is-active mojito-touch-init
  systemctl --user is-enabled mojito-touch-watchdog   # expected: disabled
  journalctl -b -k | grep 'follower resume'   # 登录后应有 resume + 固件成功
  ```

### 手写笔（2026-12-22/23 cleanroom 修复）

NT36536 的笔扫描在每次固件下载后默认关闭；主线 `nt36536` 驱动把它暴露为
`/sys/bus/spi/devices/spi0.0/pen_scan`（写 1 即发送 Host Cmd
`0x7F 0x10` / `NVT_EXT_PEN_SCAN_ON`）。cleanroom 若只装驱动不会自动打开，
表现为笔悬停/书写无反应。持久化配置：

- `/etc/systemd/system/mojito-pen-scan.service`（oneshot）：
  `ExecStart=/bin/sh -c "echo 1 > /sys/bus/spi/devices/spi0.0/pen_scan"`，
  启用在 `multi-user.target`；对应仓库文件
  [`mojito-pen-scan.service`](mojito-pen-scan.service)。
- `/etc/udev/rules.d/99-mojito-pen-scan.rules`：`spi0.0` probe 时重写 1；
  对应仓库文件 [`99-mojito-pen-scan.rules`](99-mojito-pen-scan.rules)。
- 两个文件都已打进 `fedora-configs.tar.gz`，`finish-root-on-device.sh`
  也会显式安装并建立 `multi-user.target.wants` 链接。

**全局 user unit 与 root SSH 的坑**：`/etc/systemd/user/` 下的
`mojito-touch-init.service` / `mojito-touch-watchdog.service` 对每个有
user manager 的用户都会实例化（包括 root SSH 登录）。旧版没有限制，
root 登录会运行 `mojito-touch-init.sh` 的 `kscreen-doctor 120↔144`
循环，导致面板闪屏/TDDI 反复重下固件/笔间歇失效。现两个 unit 都加了
`ConditionUser=mojito`（桌面 `~/.config/systemd/user` 里的 init 仍 mask）；
`finish-root-on-device.sh` 与配置包同步保留该条件。若手工改 unit，请勿
删除 `ConditionUser=mojito`。

验证：Fedora 下 `event4` 抓到 742 个 pen 事件（压力 0–2921、tilt、
distance、`BTN_TOOL_PEN`/`BTN_TOUCH`），libinput 将 `NVTCapacitivePen`
识别为 tablet（184×275 mm）；用户确认悬停/书写正常。注意 Windows 侧
手写笔也要求 120Hz 硬件时序（OEM Android 说明：全局手写笔会降到
120Hz），144Hz 下 TDDI 不产生笔帧。

### 屏幕锁屏也会“睡死”（2026-12-13 实机）

`kscreenlocker` 的默认空闲自动锁屏会在十几分钟后锁屏并关掉面板；面板 off
时触摸 IC 进入 ~800/s 风暴，host-read 也救不了（20:52–20:56 实测，风暴
每 ~27 s 一次）。同时 touch 的 user unit 里 `kscreen-doctor` 如果缺
`XDG_RUNTIME_DIR`/`DBUS_SESSION_BUS_ADDRESS`，会以 Qt fatal abort
（SIGABRT），watchdog 的恢复动作失败，屏幕就黑在那里。

处理（已纳入 `finish-root-on-device.sh` 与配置包）：

- `~/.config/kscreenlockerrc`：`Autolock=false`、`LockOnStart=false`、
  `Timeout=0`（本机安全配置的一部分）。
- 两个 touch user unit 都带
  `Environment=XDG_RUNTIME_DIR=/run/user/1000` 与
  `Environment=DBUS_SESSION_BUS_ADDRESS=unix:path=/run/user/1000/bus`。
- 已锁屏时：`loginctl unlock-session <id>`（root）。

### 蓝牙：分区、固件路径与地址（2026-12-13）

- `bluetooth_a/b` 在 **UFS boot LUN**（本机 `/dev/sde7` / `/dev/sde41`，
  8 MiB FAT），**没有** `/dev/disk/by-partlabel` 链接；用
  `lsblk -o NAME,SIZE,PARTLABEL` 找。
- 固件：`brhbtfw20.tlv` → `qca/`；`brhbtnv20.bin` →
  `qca/lenovo/tb522fu/`；`brhperifw20.tlv` → `qca/`；
  **`brhperinv20.bin` → `qca/` 根**（放子目录会 `Peripheral setup
  failed: -2`）；`tmel_peach_20.elf` → `qca/`。
- 地址：内核 `hci_qca.c` 的 `qca_bdaddr` 参数属于 **`hci_uart`** 模块：
  `/etc/modprobe.d/qca-bdaddr.conf` 写
  `options hci_uart qca_bdaddr=XX:XX:XX:XX:XX:XX`（0600，不进仓）。
  写成 `options btqca ...` 会被忽略（unknown parameter）。
- 换固件/改地址必须**整机重启**；`modprobe -r` 热重载会 `-110` 超时。
- 验证：`bluetoothctl show` 有 `Controller <addr> (public)`、
  `Powered: yes`；`bluetoothctl --timeout 10 scan on` 能发现设备。

### 传感器补装实测（2026-12-13，clean-room root）

前置：ADSP `remoteproc0` running；`extract-sensor-files.sh` 已把 vendor/persist
文件放到 `/usr/share/qcom/sm8750/Lenovo/TB522FU/`（138 个 config、registry、
`hw_platform=MTP`）。

- 源码：libssc（Codeberg `main`）、hexagonrpc（GitHub `main`）。**设备直连
  Codeberg 只有 ~1 KB/s**，在主机下载后用 USB-NCM scp 过去更快；GitHub 走
  主机系统代理下载。
- 构建：两者都是 `meson setup build --prefix=/usr/local && ninja -C build &&
  meson install -C build`；然后
  `echo /usr/local/lib64 > /etc/ld.so.conf.d/mojito-local.conf; ldconfig`。
- iio-sensor-proxy 3.9：`dnf download --source --enablerepo=fedora-source
  iio-sensor-proxy`，`rpm2cpio | cpio -idm`，解包 3.9 源码，应用
  [`iio-sensor-proxy-ssc-claim.patch`](../sensors/iio-sensor-proxy-ssc-claim.patch)，
  `PKG_CONFIG_PATH=/usr/local/lib64/pkgconfig meson setup build
  -Dssc-support=enabled -Dtests=false && ninja -C build src/iio-sensor-proxy`；
  备份系统二进制后 `install` 到 `/usr/libexec/iio-sensor-proxy`。
- rules/服务：`81-mojito-ssc-accel.rules`、`iio-sensor-proxy` retry drop-in、
  `mojito-hexagonrpcd`、`mojito-sensors` 都在配置包里；`udevadm
  control --reload-rules; udevadm trigger --subsystem-match=misc`，
  `systemctl enable --now mojito-hexagonrpcd iio-sensor-proxy mojito-sensors`。
- 需要一次干净重启初始化 SSC/QMI。
- 验证：三个服务 active；`HasAccelerometer=true`、`HasProximity=true`；
  `/usr/local/bin/mojito-sensorsctl` 的 gyro 三轴有真实数值、
  `AccelerometerX≈7.75`；`LightLevel` 属性存在（暗环境可为 0）。
  **注意**：`monitor-sensor` 从 SSH 会话运行会因 polkit 没有本地 seat 报
  “Sensor claim not allowed”，在桌面会话里正常。

### 相机补装实测（2026-12-13，clean-room root）

- 内核模块已随树构建：`qcom_camss`、`ov02b10`、`camcc_sm8750`、
  `i2c_qcom_cci`、`phy_qcom_mipi_csi2`；`/dev/dma_heap/system` 由
  `90-mojito-dma-heap.rules` 提供。cmdline 的 blacklist 只拦自动加载，
  `mojito-camera.service` 显式 modprobe。
- **补进配置包的坑**：`mojito-camera.service` 原先没有 enable 链接，clean-room
  会只有单元不启动；本轮已把 `multi-user.target.wants/mojito-camera.service`
  加进 tar。
- libcamera：v0.7.2 源码 + `libcamera-ov02b10-helper.patch` +
  `libcamera-software-isp-max-size.patch`；构建参数见
  [`../camera/README.md`](../camera/README.md)。安装：
  `libcamera.so.0.7.2` → `/usr/lib64/`（先备份到
  `/var/lib/mojito/libcamera-ipa-backup/`），IPA 的 `.so`/`.sign` →
  `/usr/local/lib64/libcamera/ipa/`，`uncalibrated.yaml` →
  `/usr/local/share/libcamera/ipa/simple/`，`ldconfig`，重启用户
  `wireplumber`。
- 验证：`cam -l` 不再出现 “Failed to create camera sensor helper for
  ov02b10”；`cam -c1 -I` 列出 **1592x1200**；`cam -c1 -C5 --file=...`
  得到 5,731,217 B PPM（1592×1200 ABGR8888，~32 fps），AE 日志
  `Exposure 4-1215, gain 1-15.5`；PipeWire 出现
  `ov02b10 [libcamera]` / `Built-in Back Camera` 且 `1592x1200` 在
  尺寸表里。镜头被桌面遮住时画面全黑是正常现象，需对着亮处再拍。

## 2026-12-13 原位 Cloud 基底复现（post-shrink，最终形态）

本轮不再用 `dnf --installroot` 建 root-new，而是把官方 Fedora 45 Cloud
aarch64 的 root 分区切片写到 `sunuefi_root`，经 UEFI/UKI/initramfs 启动后
在设备上原位执行 `setup-base.sh`（RUNBOOK §3）。当时结果：1737 包、`/` 128G（2026-12-16 WOA 后缩至 48G）、
plasmalogin 自动登录 KDE，显示/触控/音频/WiFi/BT/传感器/相机全部通过，
`systemctl --failed` 为空。

新踩的坑（都已进脚本）：

| 现象 | 原因/修法 |
|---|---|
| dnf 在 openh264 处 "All mirrors were tried"，整笔事务中止 | dnf5 对 plain-http 源不读 `http_proxy`；设备此时无 DNS。加 `--setopt=proxy=http://<HOST_NCM_IP>:8899` |
| 串口没有 root（首启停在 login） | 旧 initramfs 依赖目标 systemd 的 serial-getty；现由 initramfs 自持救援壳（switch_root 前启动，chroot /proc/1/root） |
| 首启 systemd 停在 initializing | 基底没有本内核 zram.ko，dev-zram0.device 卡队列；解 modules.tar.gz + depmod + modprobe zram |
| `mojito-boot-fixes` 203/EXEC | 辅助脚本不随包分发；finish 明确 disable（timer 也禁） |
| `firewalld` failed | 本内核起不来；finish disable（作者机也是停的） |
| `logrotate` "stub state file" | Cloud 镜像裁掉空 `/var/lib/logrotate`；finish 建目录 |
| 传感器/相机脚本报 missing `/var/tmp/*.tar.gz` | 两个脚本只认 `/var/tmp`；setup-base 负责复制 |
| GPU fw 解包失败 `//usr/lib/firmware` | 基底还没有该目录；finish 先 `mkdir -p` |
