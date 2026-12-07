# Fedora root 构建与配置

Fedora 45 Cloud aarch64，btrfs（`sunuefi_root`，subvol `root`）；128G 方案
把 `sunuefi_extra` 96G 用 `btrfs device add` 并入 root。启动链见
`../REPRODUCE.md` §6、§7。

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
  `TB522FU-tplg.bin` 由项目的 `TB522FU.m4` + `m4`/`alsatplg` 生成，
  来源/哈希见 `../audio/source.json`、`manifest.json`。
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
