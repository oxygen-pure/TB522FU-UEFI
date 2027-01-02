# TB522FU（mojito）完整复现指南

_最后同步：2027-01-02（攻坚 4：UEFI acpi230/seq=230 静态 `GPU0` + Windows 侧 GPU ZAP/ADSP/144 Hz 所有权；`qcom_gpu 27.1.2.8`/`oem97.inf`、`mojito_batt 0.9.2.4`/`DriverBuild=0x0924`；S0ix 506/507 复测；DWC3 仍保留 UEFI 交接、Hibernate 未实现；acpi229 WCN0 中断 + qcom_wlan 19.37 保留；从下面布局/旧版本/128G 记录中分离当前状态）。这是本项目 Fedora/Linux 线的构建/刷写/验证总清单；
**从缩分区之后（合体 BOOT + Fedora）的线性标准流程见
[`RUNBOOK.md`](RUNBOOK.md)**（9008/缩分区路径见其附录 A）。**Windows 11
ARM64（WOA）的当前标准流程已改为官方 26300 ISO cleanroom，见
[`woa/cleanroom-26300/README.md`](woa/cleanroom-26300/README.md)；
当前状态见 [`../docs/status.md`](../docs/status.md)。**_

> **当前布局（2026-12-24 第三轮 cleanroom；2026-12-28 B 方案为主用路径）**：
> - **A 方案（三系统参考）**：16 `userdata` 128 GiB、17 `sunuefi_root` **24 GiB**
>   btrfs（subvol `root`）、18 `sunuefi_esp` 1 GiB、19 `win_install` 9 GiB、
>   20 MSR 16 MiB、21 `Windows` 约 **285 GiB**（19/21 置 GPT BIT1）。
> - **B 方案（纯 WOA，当前主用）**：保留 1–15 平台分区，16 ESP 1 GiB /
>   17 `win_install` 9 GiB / 18 MSR / 19 `Windows` 436.984 GiB，20–32 清空。
>
> 下文 §7 的 128G/两设备（`sda17`+`sda19`）、48G/71G 等为历史方案；旧 128 GiB
> root 与 2026-12-16 的 3 GiB `win_install` 说明为历史容量。当前状态与审计见
> [`../docs/status.md`](../docs/status.md)、[`../docs/审计-2026-12-31-可复现性.md`](../docs/审计-2026-12-31-可复现性.md)、
> [`../docs/实验8-已装Linux.md`](../docs/实验8-已装Linux.md) 与 [`../README.md`](../README.md)。_

## 0. 状态：已实机验证，clean-room 部分通过

> **⚠️ 128G WIP 提示（2026-12-08 复查）**：128G 方案的 f2fs
> partial-shrink 仍是 WIP。作者机复查**未发现**可归因的数据损坏；
> 此前“实测清零”的警告已撤回。该工具没有安全证明，保留 Android
> 数据者请先做完整块级备份。详见
> [`../docs/警告-128G-userdata-风险.md`](../docs/警告-128G-userdata-风险.md)。
> **本指南按“复现者已知悉并自行承担数据丢失风险”编写**；作者不为
> shrink 的安全性背书，也不会再为它做额外防护。

本机（作者设备）已经验证：Android + UEFI 双启动、Fedora 45
root（A 方案单分区 `sda17` **24 GiB**；2026-12-16 的 48 GiB、原 128G 容量与
旧 sda17+sda19 两设备方案为历史见 §7）、Wi-Fi/蓝牙/六扬声器/触控笔/GPU、
10.6 s 启动；**Windows 11 专业版 26300** 于 2026-12-22 用**官方 Windows 11
ARM64 26300.9457 ISO** 完成 cleanroom 安装（A 方案落 UFS 21 号分区；2026-12-24
起的 B 方案纯 WOA 落 19 号分区、默认直启 Windows；cleanroom 基线合体 BOOT
acpi221，作者机当前运行 **acpi230/seq=230**（在 acpi229 WCN0 中断 + Pptt 上完成
HT4：静态 `GPU0`、GPU ZAP/ADSP/144 Hz 显示所有权迁回 Windows；DWC3 保留 UEFI
交接，Hibernate 未实现）；
官方启动文件 + 官方 `boot.wim` 注入 UFS/触摸/安装助手），OOBE 完成、触控
正常、MojitoLink 正常；驱动栈
（2027-01-02 当前：`qcom_smmu`/`qcom_wlan 26.12.19.37`/`qcom_gpu` v3 **27.1.2.8**（`oem97.inf`，Erhai 源码 KMD + KMD 内 `mojito_zap.c` 完成 GPU ZAP PAS/PIL（绑核 SMC/清零 metadata）+ 官方 v3 211 UMD + 本机原厂 `vpu35_4v.mbn`/`gen80000_zap.mbn`；旧 26.12.31.6/137 保留回滚）、`nxbt` 0.2.1、
`mojito_keys`、`mojito_batt` **0.9.2.4**（`DriverBuild=0x0924`，Windows `mojito_adsp.c/.S` 加载认证 `drivers\mojito_adsp\` 68 个原厂 ADSP 文件，`AdspLoadStatus=0`；S0ix 506/507 复测）、`mojito_ucsi` 0.3.1.0、`mojito_audio` 1.1.0.6、
`mojito_cam` 1.0.0.3、`mojito_cam_front` 1.0.6.0、`mojito_sensors` 1.0.0.8、
`mojito_touch` 1.3.29.0、`mojito_bl`、`mojito_pen`、`mojito_pwr`、`mojito_refresh`
（v3 栈为 status/笔时序 `mojito_refresh_diag`，unsigned 17,944 B `223ad2da…` / 实机签名体 `cd2c1021…`；cleanroom 137 默认仍为 native hook-only `4e92988d…`；2026-12-22 初次 cleanroom 安装时的历史版本为 0.9.0.8/0.1.3.0/1.0.0.6/1.3.15.0）重装后
所有目标 PnP 设备 OK，显示支持 3840×2560@30–144（设备当前活动 144，CC 144/144；升级 GPU 包后需重新持久化 144）、Wi‑Fi/PD 快充、电池充电与充电
阈值（80/75 物理停充/恢复；旧 `充电阈值` 桌面 UI 已淘汰，功能并入
`Mojito 控制中心`）、蓝牙 transport、音频端点加载（cleanroom 未复测出声）、
前后摄预览/拍照、环境光/陀螺仪/加速度计 + Simple Device Orientation
自动旋转已实测；Wi‑Fi 掉线根因已修复（19.27–19.34），19.35–19.37 配合 acpi229 接入 WCN0 ACPI 中断（GSIV 173，事件驱动 + 自适应兜底，当前 `oem89.inf`），详见 `docs/status.md`。`mojito_refresh` 137 默认仍为 hook-only 版；v3 栈使用 `mojito_refresh_diag`（KMD 原生 30/60/90/120/144 + 状态/笔时序兼容位），2026-12-31 迁移 v3、2027-01-01 修复 Iris H.264/HEVC 硬解播放（媒体播放器/Edge 硬件加速已实测）、2027-01-02 升至 27.1.2.8/`oem97` 并将 GPU ZAP 迁入 KMD，详见 [`repro/woa/gpu/v3/README.md`](woa/gpu/v3/README.md) 与 [`repro/uefi/stages/woa-acpi230-ht4-win-ownership.md`](uefi/stages/woa-acpi230-ht4-win-ownership.md)；`Mojito 控制中心` 与 Windows 原生“设置 → 高级显示”/`ChangeDisplaySettingsEx` 均支持 30/60/90/120/144 切换；UEFI acpi230 起不再预写 144 Hz，安装后需 `test_native_refresh.ps1 -Rate 144` 持久化。作者机已部署 `MojitoBootWatch` + `bootlog Yes`，启动卡徽标/转圈族仍未解决；`HiberbootEnabled=0`，2027-01-02 实测点关机过夜电量与关机前基本一致，差值很小（用户判断可能为开关机开销）。
详见
[`woa/cleanroom-26300/README.md`](woa/cleanroom-26300/README.md)、
[`../docs/status.md`](../docs/status.md) 与 [`../docs/WOA-进展.md`](../docs/WOA-进展.md)。
2026-12-07 的 clean-room 进展：

- 内核/initramfs/UKI/ESP：在干净树从 pin 重建成功；大小一致，
  Image 哈希因构建时间戳/UTS 不同（功能一致，非 bit-reproducible）。
  2026-12-08 发现 zram/zsmalloc 只在作者机 `.config`、不在 fragment，
  clean-room 内核会缺；已补进 `repro/configs/linux-mojito.fragment` 并
  重建验证。
- 音频：`TB522FU.m4` 找回，m4+`alsatplg` 重建与出货逐字节一致。
- UEFI：干净树从 pin 全链路构建成功（SimpleInit 26,828,800 B，
  FD 3,145,728 B）；尺寸一致。作者机同树重建与出货 FD 只差 7 字节
  编译日期/时间；跨机器哈希因 CLANGDWARF 嵌入绝对路径/时间戳不同
  （非 bit-identical，属预期）。
- **外设/开机速度不在 clean-room 范围**：Wi-Fi、蓝牙、六扬声器依赖设备
  固件（Peach/BT/ADSP/GPU zap/ACF）和 Fedora root 里的 UCM/服务配置；
  10.6 秒开机是作者机 Fedora 的实测，clean-room 只验证了内核驱动编译。
  2026-12-12 已在独立 subvolume 非破坏重建 Fedora root（1681 RPM /
  约 6.3 GiB）并离线验证配置/模块/传感器/相机用户态；128G shrink、
  覆盖式 root 重装仍未做（需要清空或第二台设备）；2026-12-13 已改用官方
  Cloud 基底原位安装并启动，见下文。
- **2026-12-13 设备侧 clean-room 全链路走通（非破坏式，未复用作者 root）**：
  在设备上用 `fedora/packages.txt` 经 USB-NCM 代理 `dnf --installroot` 重建
  1683 包到顶层 subvolume；主机从 pin 重建 Image/initramfs/UKI/ESP
  （Image 38,881,792 B / `cc35f3f5…`）并刷入；安装干净树模块
  （`zram`/`zsmalloc` 是 `=m`，必须 `make modules` 再装入，否则开机慢）、
  用本机 `super` 的 lpunpack 提取 GPU zap（`80eeed4d…`）与 ACF
  （`6cfebc68…`）；子卷切换后实机启动并自动登录 KDE：kwin
  `freedreno / Adreno 830 / OpenGL ES 3.2 Mesa 26.2.8`，DSI
  3840×2560@144 Hz，zram0 8 GiB swap，usb0 10.42.0.1/24，userspace
  12.8 s。`powerdevil-safe.conf` 建议安装（2026-12-14 前为必装；熄屏→亮屏修好后仍推荐，见 `fedora/README.md`）。
  本次新增坑与修法：
  1. 旧 initramfs 生成器用 `echo "root:$6$…"`，双引号让 shell 展开
     `$6` 等变量，root 行被截断；生成器已改单引号，并新增
     `fedora/mojito-shadow-restore` 兜底服务。PAM 读不到用户时
     plasmalogin 会报 “Authentication service cannot retrieve
     authentication info”。
  2. 自动登录失败后**不要只 restart plasmalogin**：tty1 的残留会话
     让 helper `TIOCSCTTY` EPERM、exit 4；改完 shadow/配置要整机重启。
  3. `powerdevil-safe.conf` 不是可选项：空闲 DPMS 关屏会把面板留在
     黑屏或半黑半花状态，暖重启不恢复，需长按电源 10–15 s 冷复位
     （或强制切一次时序重建 DSC）。
  4. `snd-seq` 缺失会让 `systemd-modules-load` 失败（模块安装规则
     `snd_pcm` 触发），不影响桌面。
  5. 外设同轮打通：Wi-Fi（七件套固件 + 两服务，`wlp1s0` 可扫描）、
     蓝牙（boot LUN 的 bluetooth 分区 + `hci_uart.qca_bdaddr` 地址，
     见 `fedora/README.md` 末节）、音频（Internal speakers 默认）、
     触摸（驱动补丁链含 ESD/IRQ 风暴自愈与固件 WDT 检测；`touch-init`
     与 `touch-watchdog` 都随包但**不自动启用**：2026-12-15 实测触摸
     不需要 DSI 模式循环，而循环本身会造成登录闪屏并可能把 DPU 卡死，
     `finish-root-on-device.sh` 直接 mask 用户单元）。
- **2026-12-13 缩分区后原位 clean-room（本轮最终形态）**：把官方
  Fedora 45 Cloud aarch64 基底的 root 分区切片写到 `sda17`，经
  UEFI/UKI/initramfs 启动（串口 root 自动登录、usb0 10.42.0.1），在设备上
  直接跑 `fedora/setup-base.sh`：btrfs 扩到 128G（当时容量；2026-12-16 WOA
  后 root 为 48G）、原位 dnf 1240 包
  （总 1737；2026-12-15 实测 1761）、finish、厂商固件、WiFi/ADSP/BT/音频、传感器文件、
  iio/libssc 与 libcamera 0.7.2。重启后 plasmalogin 自动登录 KDE；
  显示 3840×2560@144 / Adreno 830、触控（风暴 0）、音频、BT（使用你
  自己的地址）、传感器、相机 5×5,731,217 B PPM、WiFi 均通过，
  `systemctl --failed` 为空。新增坑：dnf5 对 plain-http 源不读
  `http_proxy`（openh264 源需 `--setopt=proxy=`）；Cloud 基底首启时
  systemd 会因缺少本内核 zram.ko 卡在 initializing（先解 modules 并
  `modprobe zram`）；串口 root 改为 initramfs 自持救援壳（chroot
  /proc/1/root，不依赖目标 getty/systemd）；Cloud 镜像裁掉
  `/var/lib/logrotate`；`mojito-boot-fixes` 辅助脚本不随包（disable）；
  `firewalld` 停用。详见 `RUNBOOK.md` §3 与坑表。

`verify/` 是必须逐项打勾的清单；在 Fedora 项也通过之前，不要对外
声称“完全可复现”。

## 1. 设备前提

- 联想拯救者 Y900 13（TB522FU，`mojito`，SM8750P），bootloader 已解锁。
- 系统为 ZUX OS 2.5.10.093（A17 BETA）；当前设备可能处于 A 方案（三系统）
  或 B 方案（纯 WOA），分区布局不再是 2026-12-16 的旧 48G/71G：
  - **A 方案**：`sda16` userdata 128 GiB、`sda17` sunuefi_root **24 GiB**、
    `sda18` sunuefi_esp 1 GiB、`sda19` win_install 9 GiB、`sda20` MSR 16 MiB、
    `sda21` Windows 约 285 GiB（19/21 GPT BIT1）。
  - **B 方案**：1–15 平台分区，16 ESP 1 GiB / 17 win_install 9 GiB / 18 MSR /
    19 Windows 436.984 GiB，20–32 清空（17/19 GPT BIT1）。
  注：GPT entry 18/19/20/21 对应 Linux 设备 `sda18`/`sda19`/`sda20`/`sda21`
  （仅 A 方案）；旧 32G+96G 方案的 `sunuefi_extra` 已不存在。
- 能进 9008 EDL（本机 programmer 见 `device/README.md`），并能进
  YARP/TWRP recovery（initramfs 的 ramdisk 来源）。
- 设备 UFS 4K 逻辑扇区；boot_a 在 UFS boot LUN（EDL LUN 4，Linux
  `/dev/sde12`）；主 LUN 为 EDL LUN 0 / Linux `/dev/sda`。
- **先备份**：原厂 `boot_a`（`5cc96eae…`）、GPT、userdata、metadata；
  128G 方案还会缩 userdata，必须先做完整备份（见 §7）。

## 2. 主机前提

- Linux x86_64，Python 3.13（EDL venv）、`git`、`curl`、`ssh/scp`、
  `adb/fastboot`、`mtools`、`dosfstools`、`btrfs-progs`、`f2fs-tools`、
  `aarch64-linux-gnu-gcc`（静态交叉编译 f2fs WIP 工具）、`screen`。
- 本项目用到的 AOSP clang `clang-r522817` 与 build-tools 来自
  YARP/TWRP 树（`twrp/prebuilts/...`）；不是公开仓内容。WOA 自写驱动构建
  默认使用 `twrp/prebuilts/clang/host/linux-x86/clang-r530567/bin`（可用
  `CLANG_BIN` 覆盖），另需 WDK/SDK、`osslsigncode`、`openssl`（见
  `repro/woa/cleanroom-26300/README.md` §1）。
- 网络：GitHub 走系统代理；AOSP/镜像走直连（作者环境）。复现者按
  自己的网络改。
- 至少 100 GB 空闲（root 备份 8.28G、原厂镜像、ESP 1G、中间产物）。

## 3. 必须从你自己的设备提取的 dump

**这些是厂商二进制/设备身份，公开仓不包含。** 具体命令/分区见
`device/README.md`。

| dump | 来源 | 用途 |
|---|---|---|
| 原厂 `boot_a` | `boot_a` | dual2 合体镜像基座；AVB footer |
| GPT（主 LUN + boot LUN） | EDL `printgpt` / `sgdisk --backup` | 分区布局/回滚 |
| `uefi_a` | `uefi_a`（5 MiB） | Lenovo EDK2 DXE 集合，UEFI FD |
| modem `image/` | `modem` 分区 | Wi-Fi（amss20/phy_ucode20/bdwlan/regdb/tmel/aux/qdss）、ADSP |
| bluetooth `image/` | `bluetooth` 分区 | `brhbtfw20.tlv`、`brhbtnv20.bin` |
| GPU zap | `super` 的 `/firmware/gen80000_zap.mbn` | Adreno 830 |
| 音频 ACF | vendor 镜像 `/firmware/aw882xx_acf.bin` | 六扬声器 |
| EDL programmer | 9008 包 `xbl_s_devprg_ns.melf` | EDL 救砖 |
| 蓝牙地址 | 设备设置/原厂 NVM | `qca-bdaddr.conf`（root 0600，**不进仓**） |

## 4. Pinned manifest

| 组件 | 来源 | pin |
|---|---|---|
| Project-SunUEFI | https://github.com/slwyts/Project-SunUEFI | `cb9518d` |
| SunUEFI 子模块 | Mu-Silicium / Mu_Basecore / simple-init | `8471e47` / `64f4789` / `3d66a6e7` |
| SunUEFI 固件补丁 | `patches/firmware/series.json` | 9 个（`apply_firmware_patches.py`） |
| probe 骨架 | `repro/uefi/mojitoProbePkg/` | 25 个作者文件 |
| SimpleInit 修复 | `repro/uefi/prepare_simpleinit-ui-hooks.patch` | 1 行 |
| y900-linux 基底 | https://github.com/arkylin/y900-linux，公共分支 `y900/m184-ctty` | 旧 origin tip `623188dd0` → 28 commits 到 `759ead12e`（19 arkylin + 8 `Codex <codex@localhost>` + 1 `y900 <y900@local>`）→ `0001..0003` 到 `eccf7f8cd` |
| y900 后续提交 | `repro/kernel/commits/0001..0003` | `6a4881cb4`/`9891858db`/`eccf7f8cd`（均为 `y900 <y900@local>`，分支 tip）；若已 checkout `eccf7f8cd` 则已包含，跳过 |
| y900 工作区改动 | `repro/kernel/y900-linux-working.patch` | 127 files, 5996+ |
| y900 无缝刷新 | `repro/kernel/seamless-refresh.patch` | 30/60/90/120/144 async DSI timing |
| 144 触摸 IRQ | `repro/kernel/touch-144-irq-falling.patch` | falling IRQ 修复 144 风暴 |
| 触摸 ESD/风暴自愈 | `repro/kernel/touch-esd-idle-keep-irq.patch` | follower 空闲重下固件 + IRQ 风暴(>300/s)自愈；仅改 nt36536.c/.h，必须在 144 补丁之后 |
| HDR/WCG 属性 | `repro/kernel/hdr-wcg.patch` | post-reset DSI props + 面板合成 EDID（信号链） |
| HDR 输出色彩 | `repro/kernel/hdr-color.patch` | REGDMA3 + IGCv5/GCv2/Gamut v4.3 + 校准加载；修好“惨白”，默认关闭 |
| 快充电流符号 | `repro/kernel/battmgr-current-sign.patch` | 充电状态把固件的负电流归一化为正；否则 UPower/KDE 把快充误报成放电 |
| 面板保留供电 | `repro/kernel/panel-retained-power.patch` | 面板无 Linux 可用 reset；熄屏只 blank 背光，保留面板/DSI（配合 keep_link_on/keep_panel_on） |
| DPU 视频停止顺序 | `repro/kernel/dpu-video-stop-order.patch` | cleanup 先于停 timing；否则下次 enable 的 SSPP fetch 不重启（寄存器对、屏幕黑） |
| DSI disable_video | `repro/kernel/dsi-disable-video.patch` | 停 video 后保留控制器发 DCS；修 SET_DISPLAY_OFF -22 |
| 触摸固件 WDT 恢复 | `repro/kernel/touch-wdt-recovery.patch` | 识别 `fd fd fd…`（固件 WDT 态）并重下；带 report_len/dump 诊断参数 |
| Iris 视频硬解 | `repro/iris/` | overlay 模块源，装进 `modules.tar.gz` 的 `extra/`；固件从自己 vendor 提取 |
| NT36536 驱动 | `repro/kernel/nt36536/` | 未跟踪源文件（与 `repro/kernel/untracked/` 下同名文件一致；apply 时用后者） |
| tb522fu-debian | `sources/uefi_ref/tb522fu-debian` | `e77aeae` |
| f2fs-tools | https://github.com/jaegeuk/f2fs-tools | `origin/dev`（含 partial shrink） |
| Fedora Cloud 45 | Fedora Cloud Base aarch64 | 45 |
| systemd stub | Debian `systemd-boot-efi_262.2-1_arm64.deb` | sha256 `7c9e61a5…` |
| YARP v7 recovery | `builds/YARP-4.0.0-16-...-v7-20261206.img` | sha256 `3a8e2b5a…`（前 16 位） |
| AOSP clang | `clang-r522817`（twrp prebuilts） | — |
| 内核 fragment | `repro/configs/linux-mojito.fragment` | — |

## 5. UEFI 构建

0. 子模块 + 固件补丁 + 我们的 1 行修复（完整清单/顺序见
   [`uefi/README.md`](uefi/README.md)）：除 `Mu-Silicium`、
   `simple-init`、`Mu_Basecore` 外，还要 `simple-init/libs/freetype`、
   Mu-Silicium 的 `Binaries`/`Common/Mu`/`Mu_OEM_Sample`/
   `Silicium-ACPI`/openssl，以及 Mu_Basecore 的 Brotli×2、oniguruma、
   libfdt、mipisyst、libspdm。**必须在 foundation stage 之前**初始化
   `Binaries`（否则 stage 写进去后子模块 clone 失败）→
   `$SUN/.venv/bin/python $SUN/tools/apply_firmware_patches.py`（`$SUN` 为 SunUEFI 树）→
   `git apply repro/uefi/prepare_simpleinit-ui-hooks.patch`。
1. 放回 probe 骨架：`cp -a repro/uefi/mojitoProbePkg
   $SUN/upstream/Mu-Silicium/Platforms/Xiaomi/mojitoProbePkg`
   （此前它只存在于作者工作树，未跟踪；缺了它 product 无法生成）。
2. 准备 `$SUN/vendor/mojito/`：`uefi_a` dump →
   `mojito_uefi_foundation_stage.py`（18 个原生 DXE + EnvDxe，设备私有
   字节，不入仓）；运行态 FDT 清 `/chosen` → `dtb/mojito.dtb`；
   `xbl_config_a` 偏移 `0x8074`、142,012 B → `dtb/xbl-config.dtb`；
   再 `mojito_uefi_gen_foundation_table.py`。
3. SimpleInit（作者机出货 26,824,704 B；干净序列重建 26,828,800 B，
   4 KiB 差尚未定位）：主机需 clang r522817 包装器（含
   `clang.real`/`clang++.real`）、`iasl`/`nasm`、venv
   （`edk2-pytool-library regex freetype-py`）、`fonts-noto-cjk`；
   **必须从干净树开始**，用 venv 的 Python 按 SunUEFI 顺序跑
   `prepare_product_handoff.py apply` → `prepare_product_pump.py apply`
   → `prepare_product_ui.py apply` → `prepare_nv_runtime_guard.py apply`
   → `tools/build_simpleinit.sh --product-gui-pump`。handoff 会把
   `PianoProductExitLib(Null)` 等 stage 进 Mu_Basecore，漏了 EDK2 报
   `error 000E: ... PianoProductExitLibNull.inf`；子模块还要 init
   `libfdt`/`oniguruma`/`mipisyst`/`libspdm`/Brotli 等。prepare 脚本不可
   重入（已 apply 的树重跑会报 `Unexpected SimpleInit config
   initialization`），失败就 `git checkout -- . && git clean -fd` 后按
   固件补丁 → handoff → pump → ui → nv → build 重来。若树里有
   `build/firmware-workspace/.firmware-workspace.json`，改名 `.bak`，
   否则 seal 校验会指向旧工作区。
4. `mojito_product_prepare.py` → 把
   `$SUN/uefi/core/Protocol/PianoNvReady.h`、`PianoRawPartitionWrite.h`
   复制到 `Mu_Basecore/MdePkg/Include/Protocol/`（FatPkg raw-write/NV
   guard 需要，脚本不复制）→ 在 product 包内
   `patch -p1 < repro/uefi/product-bringup.patch`（DRAM_01..11 真实
   16 GB 映射、cold-HOB 回退、direct-entry 诊断；出货 FD 里有、生成脚本
   不产出）→ `python3 DeviceBuild.py build`；FD 在
   `Build/mojitoProductPkg/DEBUG_CLANGPDB/FV/SILICIUM_UEFI.fd`
   （`FD_BASE=0xA7100000`、`FD_SIZE=0x300000`）。
5. 产物：产品 FD `SILICIUM_UEFI.fd`（0x300000 B）。2026-12-11 branding
   后 cleanroom 重建为 `284308a2…`；该 FD 已随 dual2 合体镜像刷入
   `boot_a` 并进入 Fedora。作者机改名前的出货值是 `075ee657…`。
   APP payload（`SUNUEFI-APPv1`，作者机 `397046e9…`，由
   `mojito_product_image.py` 的 `app_payload()` 组装）。
6. 合体 BOOT：`python3 tools/mojito_boot_combined.py`（会自动构建
   selector + BootShim，patch code1，校验 stock vbmeta/footer）。
   - **必须** `make clean OUT=<实际目录>`；工具已改并会校验
     `(SEL_KREL, STEXT, SHIM_KREL)` 字面量。否则会复用上一内核的
     selector（stale stext）导致 Android 跳飞。
   - 作者机 dual2 输出 `private/analysis/wrapped_boot_dual2.img`
     sha256 `1a09633d…`，`stext=0x1D16068`。
7. 选择器：`tools/mojito_bootselect/`；3 s，音量上 Android /
   音量下 UEFI / 电源确认；请求页 `MOJREQ1\0` + target u32，
   清零 = 默认 Android。
8. 刷入：`boot_a`（只写 boot_a，userdata/super 不动）；用
   `dd conv=fsync` 或 EDL，写后整分区回读 sha256。

## 6. 内核 / initramfs / UKI

1. 基底 `arkylin/y900-linux` 的公共分支 `y900/m184-ctty`。推荐
   `git checkout eccf7f8cd`（tip，已含 `759ead12e` 与
   `0001..0003`，**不要再重复 am 这三个提交**）；若要从
   `759ead12e` 开始，则先应用 `repro/kernel/commits/0001..0003`。
   注意 `759` 不是 arkylin 旧默认分支 `y900/diag-7.3` 的 tip
   （`623188dd0`），而是其后的 28 个提交；这 28 个提交的作者为
   19×arkylin、8×`Codex <codex@localhost>`、1×`y900 <y900@local>`。
   然后按 [`kernel/README.md`](kernel/README.md) 的**完整 12 步顺序**应用补丁：
   1 `y900-linux-working.patch` → 2 `seamless-refresh.patch` → 3 放回
   `repro/kernel/untracked/` 全部未跟踪源文件（camera.dtsi、yoga keyboard、
   ov02b10、camss、csi2 PHY、pwrseq WCN、aw88461、nt36536 等；`.orig`/构建产物不要）
   → 4 `touch-144-irq-falling.patch` → 5 `touch-esd-idle-keep-irq.patch`
   → 6 `hdr-wcg.patch` → 7 `battmgr-current-sign.patch`
   → 8 `panel-retained-power.patch` → 9 `dpu-video-stop-order.patch`
   → 10 `dsi-disable-video.patch` → 11 `touch-wdt-recovery.patch`
   → 12 `hdr-color.patch`（必须在 hdr-wcg 之后）。`y900-linux-working.patch`
   不再包含绝对 `.incbin` 路径（上游 6fee4c8e1 已改为相对 objtree 路径）；
   只打 hdr-wcg 时开启 HDR 会惨白；两个 HDR 补丁都打后按
   `repro/display/README.md` 生成/安装校准固件，HDR 才可用（默认关闭）。
   视频硬解（Iris）不在上述内核 patch 中：按 `repro/iris/README.md` 单独
   构建运行时 overlay 模块，装进 `modules.tar.gz` 的
   `.../extra/`；`finish-root-on-device.sh` 写
   `modules-load.d/mojito-iris.conf`（先加载 overlay，udev 再自动加载
   `qcom_iris`）。固件 `vpu35_p4.mbn` 从**自己的** vendor 分区提取
   （`extract-vendor-fw.sh`），不随仓库分发。
2. 配置：defconfig → `repro/configs/linux-mojito.fragment` →
   `tb522fu-debian/configs/ram-probe.fragment`（按 `build-kernel.sh` 顺序，
   Debian fragment 最后合并以保留其 cmdline 优先级；默认 `FRAGMENT` 已指向仓库
   fragment，可用环境变量覆盖）；`build-kernel.sh` 设
   `INITRAMFS_SOURCE` 并强制 cmdline（`selinux=0`、
   `probe_edl_return=0`、去掉显示/触摸 blacklist）。相机模块仍保留在
   cmdline blacklist 里，由 Fedora 侧 `mojito-camera.service` 显式
   `modprobe` 加载（已验证）。fragment 现在包含
   `CONFIG_ZRAM=m`/`CONFIG_ZSMALLOC=m`（8 GiB swap，最终 Fedora 配方的一部分）
   以及相机/dma-heap 项（`CONFIG_VIDEO_QCOM_CAMSS=m`、
   `CONFIG_VIDEO_OV02B10=m`、`CONFIG_DMABUF_HEAPS_SYSTEM=m`）；
   2026-12-08 之前 zram 两项只存在于作者机的 `.config`，clean-room 会缺，
   已补进 fragment。
3. initramfs：`repro/configs/mojito_ramlinux_initramfs.py`（需要
   YARP v7 recovery 镜像作为 ramdisk 来源；用 `YARP_IMG` 指定）。
   生成器先尝试多设备挂载（旧 128G `sda17`+`sda19` 方案需要
   `device=/dev/sda19`），失败后回退普通 `subvol=root` 单分区挂载；当前 24 GiB
   单分区无需设备参数。
   生成器已把该形式放在首位；否则内核不扫描第二块设备，会掉到
   initramfs shell。
4. 构建：`make O=$OUT ARCH=arm64 LLVM=1 -j32 qcom/sm8750-lenovo-y900-acm.dtb Image`；
   Image 作者机 38,881,792 B。
5. UKI：`python3 tools/mojito_uki.py --stub <linuxaa64.efi.stub>
   --image Image --cmdline-file uki_cmdline.txt --out BOOTAA64.EFI`
   （stub 必须 `7c9e61a5…`；工具自带 direct-entry 自检）。
6. ESP：1 GiB，FAT32，**4K 扇区**：
   `truncate -s 1G esp.img; mkfs.vfat -S 4096 -F 32 -n SUNUEFI_ESP esp.img;
   mmd -i esp.img ::/EFI; mmd -i esp.img ::/EFI/BOOT;
   mcopy -o -i esp.img BOOTAA64.EFI ::/EFI/BOOT/BOOTAA64.EFI`。
   作者机 `esp_128g_fix.img` sha256 `a8efcd12…`。
7. 写入 `sunuefi_esp`（主 LUN），回读整分区 sha256。

## 6.5 Audio

- `repro/audio/`：UCM（`TB522FU.conf`/`ucm.tar.gz`）、拓扑二进制
  `TB522FU-tplg.bin` + `decoded.conf` + `manifest/checks`，以及上游
  `audioreach-topology` `d6bb205a`（BSD-3-Clause）的 `topology-src/`。
- **源在**：`TB522FU.m4` + `tb522fu/` 三个子模板来自
  `tb522fu-debian` `e77aeae` 的 `configs/audio/`，已放入
  `repro/audio/tb522fu-m4/`。用 GNU m4 1.4.21（`M4=${M4:-m4}`；不要依赖不可用的 TWRP
  prebuilts `m4`）展开，再
  `alsatplg -c`，作者机得到与出货 `TB522FU-tplg.bin` 逐字节一致的
  `87ab7a2b…`。`decoded.conf` 只是只读解码，不能反编译，重建不要用它。
- ACF `aw88461_acf.bin` 从自己的 vendor 镜像提取；`snd_soc_wcd939x` 随
  modules-load 提前加载。

## 6.6 Camera IPA helper

Fedora 的 libcamera 0.7.2 没有 `ov02b10` 的 `CameraSensorHelper`，
soft IPA 会把增益寄存器值 16 当作 16×，导致 AGC 严重欠曝；它的常见
分辨率表也不含软件 ISP 的真实上限 1592×1200。按
[`camera/README.md`](camera/README.md) 应用
`camera/libcamera-ov02b10-helper.patch` 和
`camera/libcamera-software-isp-max-size.patch`，构建 libcamera。
安装 `libcamera.so` 到 `/usr/lib64`，IPA/tuning 到构建前缀
`/usr/local/lib64/libcamera/ipa` 与
`/usr/local/share/libcamera/ipa/simple`；原文件备份到
`/var/lib/mojito/libcamera-ipa-backup/`。这不是内核/DT 补丁，不改
UKI；`dnf update libcamera` 后需重装。验证：AGC 日志应为
`gain 1-15.5`，`cam -I` 和 `pw-dump` 应出现 `1592x1200`。

## 6.7 Sensors (SSC)

传感器走 ADSP 的 SSC：QRTR service 400 → `hexagonrpcd`（HexagonFS，
vendor `sensors/config` + persist registry）→ libssc → iio-sensor-proxy 3.9
的 SSC 后端。存在性以 Android `dumpsys sensorservice` 为准：ICM4X6XA
accel/gyro、STK6B9X light、ADS610X0 ToF proximity、QTI step
detector/counter；**没有磁力计/指南针**（平板）。按
[`sensors/README.md`](sensors/README.md)：

1. 构建/安装 libssc 0.4.4 与 hexagonrpc 0.5.0 到 `/usr/local`；
2. 用 `-Dssc-support=enabled` 重编 iio-sensor-proxy 3.9，应用
   `sensors/iio-sensor-proxy-ssc-claim.patch`，替换
   `/usr/libexec/iio-sensor-proxy`；
3. 安装 `sensors/81-mojito-ssc-accel.rules`、`mojito-hexagonrpcd.service`
   和 iio retry drop-in；
4. 安装 gyro/计步 D-Bus 服务：`mojito-sensors.py` →
   `/usr/local/sbin/mojito-sensors`，`mojito-sensorsctl.py` →
   `/usr/local/bin/mojito-sensorsctl`，`org.mojito.Sensors.conf` →
   `/etc/dbus-1/system.d/`，`org.mojito.Sensors.service` →
   `/usr/share/dbus-1/system-services/`，`mojito-sensors.service` →
   `/etc/systemd/system/`，然后 `enable --now`。它直连 libssc，提供
   `HasGyroscope/GyroscopeX/Y/Z` 和 `StepCount/StepCountChanged`；
   `StepCount` 是本地加速度峰值检测（实走 16 步计 16），持久化在
   `/var/lib/mojito/steps`；
5. 用 `sensors/extract-sensor-files.sh` 从自己的 super/persist 提取
   vendor 配置和 registry（厂商数据，不随仓库分发）；
6. 重启 Fedora（SSC 需要干净启动）。

`hw_platform` 默认 MTP；若 accel/rotv 不出现，试 QRD 后重启两个服务。

## 6.8 HDR / WCG

按 §6 应用 `hdr-wcg.patch` + `hdr-color.patch` 后，KWin 6.8.4 会把 DSI
判为 HDR/WCG capable，可开 10bpc/BT2020/PQ；`drm_info` 应显示
`max bpc=10`、`Colorspace=BT2020_RGB` 和 PQ HDR metadata。DPU 侧由
REGDMA3 把 IGCv5（PQ/γ2.2 反 gamma）、Gamut v4.3（17³ BT2020→P3）和
GCv2（1280 点面板 gamma）写进两个 DSPP；校准来自设备自带 QDCM，
按 `repro/display/README.md` 生成
`/lib/firmware/qcom/sm8750/mojito-boe-display.bin`。

验证必须用原生 PQ 片源（`repro/display/make_hdr_test_clips.py` + mpv
`--target-colorspace-hint=yes`）：灰阶 0–1000 nit 应清晰分阶，BT2020
原色应饱和、同亮度 sRGB 原色落在其内。**浏览器 HDR 测试页在 Linux 上
不成立**（TestUFO：Firefox 仅 macOS 支持 WCG/HDR；Chromium 需实验
特性），不要作为判据。HDR 默认关闭；开启后桌面是“SDR 内容映射进
PQ”，SDR 亮度设得太低会显得发灰，可用
`kscreen-doctor output.DSI-1.sdr-brightness.1000` 调整。EDID 的 DTD
仍是 1080p60 占位（真实 pixel clock 1.4346 GHz 超出字段），KWin 不从
EDID 取模式。

## 7. Fedora root 与 128G

> 本节是 2026-12-16 之前的 128G Fedora root 历史方案；当前 A 方案 root 为
> **24 GiB** 单分区（16 `userdata` 128 GiB/19 `win_install`/20 MSR/21 Windows），
> B 方案无 Fedora root。见 `docs/WOA-进展.md` 与 `woa/cleanroom-26300/README.md`。

1. Fedora 45 Cloud aarch64 解到 `sunuefi_root`（btrfs，subvol
   `root`），`btrfs filesystem resize max /`；KDE、NetworkManager、
   resolved、UCM、服务等按 `fedora/README.md` + `fedora-configs.tar.gz`。
   **注意 tty2 控制台问题**：配置包已删除
   `mojito-boot-fixes.timer`，`mojito-boot-fixes.service` 改为
   `After=dbus-broker.service`/`Before=plasmalogin.service`，
   `plasmalogin` autologin 设 `Relogin=false`。安装后
   `systemctl disable --now mojito-boot-fixes.timer` +
   `systemctl enable mojito-boot-fixes.service`。不要启用 120s timer：
   它会在图形会话起来后重启 logind，`Relogin=true` 会再开一个 autologin
   落到 tty2，抢走 VT/DRM，屏幕变成启动控制台。
   **不缩分区重建 Fedora root（2026-12-12 实跑）**：如果只想验证
   Fedora 侧、不想动现有数据，可在现有 btrfs 上新建 subvolume，按
   `repro/fedora/packages.txt` 的包名清单用
   `dnf --installroot=... --releasever=45` 重建（作者机 1681 RPM /
   约 6.3 GiB），再应用 `fedora-configs.tar.gz`、干净树
   `make modules_install INSTALL_MOD_PATH=目标`、以及 sensors/camera
   的自定义用户态。完整命令、坑和离线验证见
   [`fedora/README.md`](fedora/README.md) 的“非破坏性 Fedora root 复现”。
   这份 root 可以完全不改启动项，也不需要缩 userdata。
   **系统更新前**先看 [`fedora/README.md`](fedora/README.md) 的
   “系统更新策略”：至少排除 `libcamera*`、`iio-sensor-proxy` 和
   `kernel*`，否则会覆盖自编译组件/多装无用内核。
2. 128G（按复现者自行承担数据丢失风险处理）：
   - **⚠️ 风险（2026-12-08 复查）**：这个 f2fs partial-shrink 是 WIP。
     作者机复查**未发现**可归因的数据损坏：此前列出的搜狗“13 个文件”
     实为 12 个空 MMKV 库（加 1 个非零词典），模块 `module.prop` 是
     模块当天自己写坏，dropbox 是未写入的 extent。该工具仍没有安全
     证明；保留数据者先做完整块级备份。详见
     [`../docs/警告-128G-userdata-风险.md`](../docs/警告-128G-userdata-风险.md)。
   - 如果仍要尝试：先做**完整块级 userdata 备份**（作者机没有做完整备份，
     只留了 1.14 GiB 元数据快照；不要照抄这个选择），并确认能完整恢复。
   - f2fs WIP：从 f2fs-tools `origin/dev` 静态交叉编译 arm64
     `fsck.f2fs`/`resize.f2fs`；TWRP 内 `twrp set tw_mtp_enabled 0`
     （MTP 会占住 /data）→ `twrp unmount /data` → `fsck.f2fs -f
     /dev/block/dm-*` → `resize.f2fs -F -s -t <new sectors>
     /dev/block/dm-*`（作者机 414G→318G，`-t 83361792`）→ 再 fsck。
   - GPT：userdata 保留 start/type/GUID/name，缩到 318G；尾部新建
     96G 的 `sunuefi_extra`（Linux filesystem）。
   - root 128G：`btrfs device add -f /dev/sda19 /`（root 与 extra
     两个设备；`/home` 在 root 上）。**initramfs 必须显式
     `device=/dev/sda19`**（见 §6）。
   - 作者机 `df /` 128G（8.5G used / 119G free）；`/home/mojito`
     53M；`sshd active`。
3. 回退：`btrfs device remove /dev/sda19 /` + 旧 ESP；或直接用
   root 备份恢复。

## 8. 刷写与启动

1. `boot_a` = dual2（stock GKI + selector）；用 EDL `--lun=4` 写整分区
   镜像并回读哈希（Linux dd 写入不可靠）。
2. 请求页：清零 = 默认 Android；写 target=1 = 默认 UEFI。
   boot_a 页偏移 37,556,224 B（4K block 9168，512B sector 73352）。
   **不要从 Fedora/Linux 用 dd 写这个页**：`boot_a` 在 UFS boot LUN 上，
   Linux 侧写入会被静默丢弃——`dd` 返回成功、cache 读回也变，但
   `drop_caches` 后仍是旧值，重启不生效。必须走 EDL（
   `tools/edl.sh w boot_a <整分区镜像> --lun=4`，在镜像里改好请求页）
   或等价的可写通道；作者机 2026-12-08 实测。
3. 选择页：3 s；音量上 Android / 音量下 UEFI / 电源确认。
4. UEFI → BootShim → 产品核 → ESP UKI → Fedora。首次启动建议接
   USB-NCM + 串口（ttyGS0），sshd 可能要手动 enable。
5. Android 侧 data 318G；Fedora 侧 root 128G；两者独立。

## 9. 验证（必须逐项）

- `sha256sum boot_a` = dual2；`sha256sum sunuefi_esp` = ESP。
- Android：`getprop sys.boot_completed`=1，`df -h /data`=318G，
  原数据在。
- Fedora（本节为历史 128G 两设备方案；当前 A 方案 24 GiB 单分区、B 方案
  无 Fedora root，当前验证见 `docs/status.md` 与 `RUNBOOK.md`）：
  `uname -r`=7.3.0-tb522fu-probe01+；历史 128G 时 `df -h /`=128G、
  `btrfs filesystem show /`=2 devices；`ls /home/mojito`；
  `systemctl is-active sshd`。
- 双启动（历史默认 Android）：当前 B 方案固件默认 Windows（`boot.default=prober-0`，
  menu 关闭），A/选择器固件可用音量下+电源进 UEFI；详见 `docs/status.md`。
- 相机：`systemctl is-active mojito-camera.service`；`cam -l` 列出
  OV02B10；`cam -c1 -C1 --file=/tmp/cam.ppm` 生成 1592×1200 帧；
  `wpctl status` 有 “Built-in Back Camera”；`pipewiresrc` 抓
  1280×720/1592×1200 PNG（见 `repro/fedora/README.md`）。
  `LIBCAMERA_LOG_LEVELS=IPASoft:DEBUG cam ...` 应显示 `gain 1-15.5`；
  若显示 `gain 16-248` 或 “Failed to create camera sensor helper”，
  按 `repro/camera/README.md` 安装 OV02B10 helper。
- 传感器：`systemctl is-active mojito-hexagonrpcd iio-sensor-proxy
  mojito-sensors`；`busctl get-property net.hadess.SensorProxy
  /net/hadess/SensorProxy net.hadess.SensorProxy HasAccelerometer` = true；
  `LightLevel` 非 0；`HasProximity` = true；`monitor-sensor` 在翻转设备时
  打印 orientation changed（初始可能是 `undefined`，第一次方向变化后才
  更新）。`mojito-sensorsctl` 的 `HasGyroscope` = true、`GyroscopeX/Y/Z`
  有数值；拿起设备走十余步，`StepCount` 应从 0 增长并保持（作者机
  16/16）；`journalctl -u mojito-sensors -b` 无报错。
- HDR/WCG（默认关闭，可用）：`kscreen-doctor -o` 应显示
  `HDR: disabled`（而非 `incapable`）、`Color resolution ... [8; 10]`；
  `drm_info` 的 DSI connector 有 `max bpc`、`Colorspace`、
  `HDR_OUTPUT_METADATA`。开启 HDR/WCG 后 `drm_info` 应为
  `max bpc=10`、`Colorspace=BT2020_RGB`、PQ metadata；再用
  `repro/display/` 的原生 PQ 片源确认 0–1000 nit 灰阶顺序正确、
  BT2020 原色饱和。浏览器 HDR 测试页在 Linux 上不成立。
- `verify/README.md` 有完整清单/哈希。

## 10. 已知坑（逐条）

1. **selector stale stext**：`make clean` 没带 OUT → 复用旧
   selector（`0x1B990F0`）→ Android 跳飞。必须 clean 实际 OUT +
   校验字面量。
2. **initramfs 多设备**：不显式 `device=/dev/sda19` → 内核不扫描
   第二设备 → initramfs shell。生成器已优先该形式。
3. **MTP 占用 /data**：`umount` busy；先 `twrp set
   tw_mtp_enabled 0` 再 `twrp unmount /data`。
4. **f2fs shrink**：GKI 的 f2fs 没有 `F2FS_IOC_RESIZE_FS`（BTF/
   ENOTTY）；只能用 f2fs-tools `origin/dev` WIP 离线 shrink；务必
   完整备份。
5. **ESP 4K FAT**：Linux vfat 挂不上；运行期 mask efi.automount/
   efi.mount；写 ESP 用 raw dd/mtools（`-S 4096`）。
6. **ABL boot LUN**：boot_a 在 UFS boot LUN（EDL LUN 4）；主 LUN 是
   LUN 0；EDL 写 boot_a 要 `--lun=4`，ESP/GPT 是 LUN 0。
7. **EDL**：programmer 必须是你自己 9008 包的
   `xbl_s_devprg_ns.melf`；写前确认备份。
8. **YARP ramdisk**：initramfs 生成器依赖 YARP v7 recovery 的
   ramdisk；用 `YARP_IMG` 指向你自己的镜像。
9. **固件**：Wi-Fi 的 amss 是整个 amss20 BHI 容器、m3 是
   phy_ucode20；BT 是 brh* 不是 hmt*；换固件必须重启（udev 不重
   probe）。
10. **蓝牙地址**：`qca-bdaddr` 是 root-only 私有配置，不进仓；
    用你自己的地址。
11. **display/GPU**：zap 必须是原厂签名；MSM_PARAM_CHIP_ID 只报
    基 ID；不要手动 rebind msm-mdss。
12. **USB**：NCM configfs 必须相对链接；不要运行时 unbind；串口
    第一命令常失败，重试。
13. **suspend / DPMS**：这台机器的 s2idle/deep 都唤不醒；面板 reset
    （GPIO 98）和 TE（GPIO 86）是 TUIC-secure，Linux 没有硬件复位手段。
    **熄屏→亮屏已修复**：`keep_panel_on=1`
    （`/etc/modprobe.d/mojito-display.conf`，finish 脚本写入）+
    `repro/kernel/panel-retained-power.patch`——面板保持供电/初始化，
    DSI 链路和 DPU 正常断电/上电，背光关闭；触摸唤醒后链路以
    `clk_status=0x8047c3` 重启，连续 3 次验证恢复。亮屏时会补发一次
    `SET_DISPLAY_ON`（熄屏让 DSI 链路断电后 DDIC 可能锁住输出，表现为
    背光亮+KWin 报 On 但屏黑）。全保留 fallback：
    再加 `msm.keep_link_on=1`。代价：熄屏时面板供电保留；真正的
    suspend/resume 仍未解决。作者机的安全配置（电源键切换屏幕开关、
    关闭空闲熄屏/调暗/自动休眠，`repro/fedora/powerdevil-safe.conf`）
    仍是默认；现在也可以自行在 KDE 里开启空闲熄屏。关机用长按电源。
    **sleep/suspend/hibernate/hybrid-sleep target 已 mask**（s2idle 卡在
    `PM: suspend entry`，deep 无法恢复；电源键熄屏走 DPMS，不受影响）；
    以后调试挂起时先解除 mask 并把内核 console 挪到串口/netconsole。
    KDE 三个电源挡位经 tuned-ppd 映射：power-saver 使用
    `mojito-powersave`（CPU 小核 2.2GHz/大核 2.8GHz、GPU 832MHz），
    balanced/performance 保持 stock（schedutil 全频 / performance governor）。
14. **tty2 控制台**：`mojito-boot-fixes.timer` 的 120s logind 重启 +
    plasmalogin `Relogin=true` 会在开机约 2 分钟后把活动 VT 切到 tty2，
    屏幕只剩启动日志。按 §7 的修正配置处理（删 timer、service 提前、
    `Relogin=false`）。
15. **boot_a 请求页写入**：Fedora/Linux 下对 `boot_a` 的 dd 是“假成功”
    （UFS boot LUN 写保护）：dd 返回 0、cache 读回也变，但重启后仍是旧值。
    必须用 EDL LUN 4 写整分区镜像（在镜像里改好页）；写后用 `edl.sh r`
    回读校验，不要相信 Linux 侧 dd 的读回。
16. **128G shrink 仍是 WIP**：f2fs partial-shrink（`resize.f2fs -F -s`）
    在作者机复查（2026-12-08）**未发现可归因的数据损坏**；此前“搜狗
    13 个文件/模块 `module.prop`/dropbox 被清零”是误判（空 MMKV、
    模块自写坏、未写入 extent）。但它没有安全证明，保留 Android 数据
    就先做完整块级备份；不要把它当成“已证明无损”。
    详见 [`../docs/警告-128G-userdata-风险.md`](../docs/警告-128G-userdata-风险.md)。

17. **相机 dma-buf**：libcamera 走 `V4L2_MEMORY_DMABUF`，必须加载
    `system_heap`（`CONFIG_DMABUF_HEAPS_SYSTEM=m`）并让
    `/dev/dma_heap/system` 对 `video` 组可读写；不要把 `reserved`/
    `default_cma_region` 开放给用户（libcamera 会先选 CMA heap，
    4 个 7.6 MB buffer 就 ENOMEM）。相机模块被强制 cmdline 黑名单，
    `mojito-camera.service` 显式 `modprobe`；GStreamer `v4l2src`
    不支持 packed `pBAA`，应用走 PipeWire/libcamera，raw 用 `v4l2-ctl`。

18. **SSC 传感器**：`fastrpc` 在 blacklist 里，需显式 `modprobe`（服务
    已做）；Fedora 的 `80-iio-sensor-proxy.rules` 只给 fastrpc 设备打
    `ssc-light ssc-compass` 标签，必须加 `81-mojito-ssc-accel.rules`；
    iio 3.9 的 claim 竞争需要 `iio-sensor-proxy-ssc-claim.patch`；
    vendor `sensors/config` 和 persist registry 不随仓库分发；SSC 需要
    干净重启。`AccelerometerOrientation` 初始可能是 `undefined`，翻转
    一次后才更新。gyro/计步不在 iio 里，走 `mojito-sensors` D-Bus
    服务；若 `HasGyroscope=false`，检查 `GI_TYPELIB_PATH` 是否指向
    `/usr/local/lib64/girepository-1.0`。

19. **HDR 属性并不等于可用 HDR**：`hdr-wcg.patch` 必须把属性挂在
    `drm_mode_config_reset()` 之后。放在 `msm_dsi_manager_connector_init()`
    里会因 bridge connector `state == NULL` 空指针，`oops=panic` 直接
    硬复位；DSI 也没有 `colorspace_property`，要先
    `drm_mode_create_dp_colorspace_property()`。属性之后还必须有
    `hdr-color.patch` + 校准固件：DPU 没有 `regdma` DT 区时
    `dpu_lutdma_init()` 返回 NULL，三个 DSPP 色彩块全旁路，表现为
    “PQ 当 SDR、画面惨白”。浏览器 HDR 测试页在 Linux 上不成立，
    验证用 `repro/display/` 的原生 PQ 片源。

## 11. 回滚

- 纯原厂 Android：EDL 写回 stock `boot_a`（`5cc96eae…`），整分区
  回读；userdata 不动。
- 回 32G root：`btrfs device remove /dev/sda19 /`（`/home` 随 root 回到
  32G；若要用旧的 96G `/home` 布局，重新把 sda19 挂到 `/home`），写回
  旧 ESP（`esp_ncm_readback.img` / 设备 `/tmp/esp-old.img`）。
- Fedora root 备份：作者机曾生成 `/tmp/fedora-root-20261207.btrfs`
  （8.28G，sha256 `6be2633c…`），但临时文件未随包保留；复现前请自己
  备份 root（或直接从 `sunuefi_root` 恢复）。
- 任意失败：EDL 救砖（programmer + `tools/edl.sh`）。

## 12. 不包含

- 任何厂商固件、`uefi_a`、stock boot、EDL programmer、Google/
  Qualcomm/Lenovo 二进制、YARP 镜像、Fedora Cloud 镜像、systemd
  stub、AOSP clang。全部由复现者从自己的设备/公开下载获取。
- 设备序列号、蓝牙地址、Wi-Fi MAC、SSID、LAN IP、用户数据。
- 作者的 `private/` 与记忆；本目录的 `repro/` 是唯一可公开的构建
  材料。

## 13. Clean-room 检查表（2026-12-12：非破坏性部分重跑）

- [x] 干净目录 checkout 本仓 + 按 §4 取全部 pin。
- [x] 按 §3 从自己的设备 dump 必要素材（uefi_a、xbl-config、FDT、触摸固件）。
- [x] §5 UEFI FD/APP；尺寸一致，作者机同树 FD 与出货只差 7 字节日期/时间。
- [x] §6 Image/UKI/ESP；Image 38,881,792 B、UKI 39,014,400 B、ESP 1 GiB；
      哈希因时间戳/绝对路径不同（非 bit-identical）。
- [x] §6 干净树应用 `commits/0001..0003` + working + seamless +
      untracked + touch + hdr-wcg 全部通过；initramfs 重建
      9,266,636 B / `30f5c658…`，与作者机逐字节一致；干净 `.config`
      与作者机只差 `CONFIG_INITRAMFS_SOURCE` 路径；dtb 大小一致
      （133,568 B，哈希不同）；`make modules` 后 `msm.ko`
      2,098,024 B / `c571cb16…`，与设备运行模块逐字节一致。
- [x] 音频 m4 重建与出货逐字节一致（`87ab7a2b…`）；zram fragment 已补。
- [x] Fedora 配置包解包后 38 个常规文件与设备 `/etc`/`/usr/local` 逐文件
      sha256 一致（wants 链接目标也一致）；sensor/HDR 运行态检查
      通过（HDR 只验证 capable/属性，颜色问题见 §6.8）。
- [x] §7 非破坏性 Fedora root：在现有 btrfs 新建 subvolume，按
      `fedora/packages.txt` 重建 1681 RPM / 约 6.3 GiB；`mojito` 用户、
      配置包、`msm.ko`（`c571cb16…`）与四套自定义用户态
      （libssc/hexagonrpc/iio/libcamera，版本一致但哈希不同）均离线
      验证。
- [x] 2026-12-13 设备侧全链路（非破坏式）：1683 包 dnf 到顶层 subvolume、
      干净树 Image/initramfs/UKI/ESP 刷入、`make modules` 装入、
      lpunpack 提 GPU/音频固件、子卷切换、实机启动 + mojito 自动登录
      KDE（freedreno Adreno 830、3840×2560@144、zram 8G、12.8 s
      userspace）。见 §0 新增条目。
- [ ] §7 的 128G shrink / 覆盖式 root 重装（需要清空设备或第二台设备；
      shrink 风险由复现者自行承担）。
- [ ] §8 刷写 + 双启动的 clean-room 复验（本次只验证了 UEFI 默认启动；
      selector 的 Android 分支未重跑）。
- [ ] 外设（Wi-Fi/蓝牙/音频/相机/传感器）的运行时复验；GPU/显示/触控
      链路本次已随桌面验证。
- [x] 结果写进 `verify/README.md`；对外只宣称“构建/尺寸可复现”，
      不宣称“逐字节可复现”。
- [ ] 任何一步与本文不一致：先修文档/脚本，再重跑；**不要**在
      clean-room 通过前宣称完全可复现。


## WOA（Windows/WinPE，独立实验线）

与 Fedora/Linux 线并行，共用同一份合体 BOOT 固件。**当前标准流程与最新
状态**见：

- 标准化安装（只使用官方 Windows 11 ARM64 26300.9457 ISO）：
  [`woa/cleanroom-26300/README.md`](woa/cleanroom-26300/README.md)
  （helper 构建、官方 `boot.wim`/BCD 处理、GPT/`win_install`、ESP 组装、
  EDL 刷写、驱动部署与验证；2026-12-24 第三轮 A 三系统与 B 纯 WOA 均实机
  通过，2026-12-28 B 方案复测；Windows 11 Pro 26300 UBR 10253，OOBE/触控/
  MojitoLink 与所有目标 PnP 设备 OK）。
- 当前状态与待完善项：[`../docs/status.md`](../docs/status.md)
  （v3 `mojito_refresh_diag`/Mojito 控制中心与 Windows 原生“设置 → 高级
  显示”/`ChangeDisplaySettingsEx` 均可切换 30/60/90/120/144、26300 登录 DWM
  稳定；cleanroom 未复测音频出声；Camera 前后摄预览/拍照/切换已于 2026-12-23
  复测，视频录制在 2027-01-01 Iris 修复后尚未复测；传感器于 2026-12-24 实测；
  Wi‑Fi 19.37 已修复掉线/有界停止并接入 ACPI 中断事件驱动，当前 `oem89.inf`；PD 快充与充电阈值已
  在 cleanroom 实测；启动卡徽标/转圈与 link 半枚举仍未解决，`MojitoBootWatch`
  + `bootlog Yes` 待取证；2027-01-02 实测点关机过夜电量与关机前基本一致）。
- 完整调试时间线与各阶段根因/指纹：[`../docs/WOA-进展.md`](../docs/WOA-进展.md)。
- 固件快照与补丁：[`uefi/README.md`](uefi/README.md)（最近实机运行
  **acpi230/seq=230**：在 acpi229 WCN0 `GIC_SPI 141`→GSIV 173 中断 + `Pptt.aslc`
  基础上完成攻坚 4——静态 `GPU0`、移除 UEFI GPU ZAP/ADSP/144 Hz 预初始化，
  所有权迁回 Windows 驱动；DWC3 仍保留 UEFI 交接，Hibernate 未实现；指纹与
  验证见 [`uefi/stages/woa-acpi230-ht4-win-ownership.md`](uefi/stages/woa-acpi230-ht4-win-ownership.md)，
  历史 acpi229 见 [`uefi/stages/woa-acpi229-wlan-irq.md`](uefi/stages/woa-acpi229-wlan-irq.md)）。
  acpi228 EbsMarkerDxe 支持三套 winload/ntoskrnl 布局（旧 26100.6584、
  官方 26300 winload 26100.9444、Windows 更新 26100.10248/10253）并保留
  当前启动 EBS 诊断变量 `MojitoEbsBoot/MojitoEbsDiag/MojitoEbsRaw`；
  跨启动持久化受本机只读存储限制未实现，详见
  [`uefi/stages/woa-acpi228-ebs-diag.md`](uefi/stages/woa-acpi228-ebs-diag.md)、
  [`uefi/stages/README.md`](uefi/stages/README.md)。注意本机必须
  `HiberbootEnabled=0`（禁用快速启动；`configure_cleanroom.ps1` 已写入），
  否则“关机”会落入失败快速启动/Modern Standby 路径导致假关机与整夜耗电；
  2027-01-02 实测点关机过夜电量与关机前基本一致，差值很小。
- 驱动源码/构建说明索引：[`woa/README.md`](woa/README.md)。2027-01-02 当前
  栈：`mojito_batt` **0.9.2.4**（`DriverBuild=0x0924`，69,656 B `92fca85e…`，
  INF `3fbb080d…`；Windows `mojito_adsp.c/.S` 加载 68 个原厂 ADSP 文件，
  `AdspLoadStatus=0`，S0ix 506/507 已复测）、`mojito_touch` **1.3.29.0**（`oem69.inf`，`3f680faf…`，源
  `7344e2db…`）、`mojito_sensors` **1.0.0.8**（`oem68.inf`）、`mojito_ucsi`
  **0.3.1.0**、`mojito_audio` 1.1.0.6、`mojito_cam` 1.0.0.3、`mojito_cam_front`
  1.0.6.0、`mojito_bl` `82d9bffd…`、`mojito_pen` `8d94060d…`、`mojito_refresh`
  v3 diag（unsigned 17,944 B `223ad2da…` / 实机签名体 `cd2c1021…`；137 hook-only
  18,456 B `4e92988d…` 保留回滚）、`MojitoRefreshApply` 18,944 B `0bd2008c…`、
  Control Center DLL 238,592 B `5655CF89…`、`nxbt` **0.2.1**、`qcom_wlan`
  **26.12.19.37**（`oem89.inf`，含 REO2SW0 ring0 掉线修复、有界 Stop/D0Exit/
  ReleaseHardware 与 acpi229 WCN0 GSIV 173 中断事件驱动）、`qcom_gpu` v3 **27.1.2.8**（`oem97.inf`，signed sys 335,904 B `0a6f6110…`、unsigned 334,336 B `5fceda18…`、INF 8,767 B `56a43e0d…`；KMD `mojito_zap.c` 内完成 GPU ZAP Stage=7/Status=0/Retries=1；官方 v3 211
  UMD + 原厂 `vpu35_4v.mbn` `58202226…` / `gen80000_zap.mbn` `80eeed4d…`）、`mojito_link` **`1b845590…`**
  （25,600 B，5s 有界 exec 与启动不重启 URS）、`mojito_keys`、`dwmredir.dll`
  补丁 `e1c06362…`；`MojitoBootWatch` + `bootlog Yes`；`HiberbootEnabled=0`。
  cleanroom 全新 v3+HT4 组合重跑尚未执行（HT2 待办）；当前脚本已支持
  `stage_external.sh --gpu-v3-zip --gpu-fw ... --adsp-fw ...`。
  历史版本（0.9.1.0/0.9.0.8/0.1.3.0/1.0.0.6/1.3.15.0/nxbt 0.1.62、qcom_gpu 26.12.31.6）保留在各 README 与
  [`../docs/WOA-进展.md`](../docs/WOA-进展.md)。
- 阶段存档：[`uefi/stages/`](uefi/stages/)（acpi160–acpi230）。
