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

`fedora-configs.tar.gz` 是作者机 `/etc` 的安全子集：

- systemd：`mojito-boot-fixes`、`mojito-shadow-restore`、
  `mojito-wcn-pwrseq-early`、`mojito-wifi-coldplug`、`fake-hwclock-*`、
  `tb522fu-bluetooth-address@`（模板已 mask；地址由 root-only
  `qca-bdaddr.conf` 提供）、`efi.automount`/`efi.mount`（masked，
  ESP 是 4K 扇区 FAT）、`unbound-anchor`（masked）。
- modprobe：`ath12k-debug`、`cfg80211-regdom`、`firewalld-sysctls`、
  `pwrseq-debug`、`qmi-debug`、`tuned`。
- NetworkManager/resolved/modules-load/plasmalogin/systemd-network/udev。
- ALSA UCM：`sm8750/TB522FU.conf`、`Qualcomm/sm8750/TB522FU/HiFi.conf`。

**不包含**（必须由复现者自己提供）：`qca-bdaddr.conf`（蓝牙地址）、
`99-mojito-dns.conf`（作者 LAN）、`/etc/shadow`、SSH 公钥、`/home`、
`/etc/ssh`、任何固件二进制。`80-tb522fu-bluetooth.rules` 只触发设置
地址的服务，不含地址本身。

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
