# TB522FU（mojito）完整复现指南

_最后同步：2026-12-21。这是本项目的构建/刷写/验证总清单；**从缩分区之后
（合体 BOOT + Fedora）的线性标准流程见 [`RUNBOOK.md`](RUNBOOK.md)**（9008/缩分区
路径见其附录 A）。注意 root 方案：**当前标准是单分区 `sda17`（2026-12-16
为 WOA 从 128 GiB 缩至 48 GiB；80 GiB 空区已建 19 `win_install` /
20 MSR / 21 `Windows` 并离线安装 Windows 11，见
[`uefi/stages/woa-windows-offline-install.md`](uefi/stages/woa-windows-offline-install.md)）**；
下文 §6/§8 仍保留旧的“32G + 96G 两设备”（`sda17`+`sda19`）变体，涉及
`device=/dev/sda19` 的段落只适用于后者；旧的 128 GiB root 说明为历史容量。
硬件细节见 [`../docs/实验8-已装Linux.md`](../docs/实验8-已装Linux.md) 与
[`../README.md`](../README.md)。_

## 0. 状态：已实机验证，clean-room 部分通过

> **⚠️ 128G WIP 提示（2026-12-08 复查）**：128G 方案的 f2fs
> partial-shrink 仍是 WIP。作者机复查**未发现**可归因的数据损坏；
> 此前“实测清零”的警告已撤回。该工具没有安全证明，保留 Android
> 数据者请先做完整块级备份。详见
> [`../docs/警告-128G-userdata-风险.md`](../docs/警告-128G-userdata-风险.md)。
> **本指南按“复现者已知悉并自行承担数据丢失风险”编写**；作者不为
> shrink 的安全性背书，也不会再为它做额外防护。

本机（作者设备）已经验证：Android + UEFI 双启动、Fedora 45
root（btrfs，当前单分区 `sda17`；2026-12-16 为 WOA 缩至 48 GiB，原
128G 容量与旧 sda17+sda19 两设备方案为历史，见 §6）、
Wi-Fi/蓝牙/六扬声器/触控笔/GPU、10.6 s 启动；Windows 11 Pro 26200
已离线安装到 UFS 21 号分区，经 acpi219 + 维护 helper 启动到桌面，触摸 HID、
音量按键、管理员账号、USB 设备模式 PC 直连（`MojitoLink`：SYSTEM shell +
分块文件读写）、Wi‑Fi（`qcom_smmu`/`qcom_wlan`，主适配器 Connected）、
蓝牙（`nxbt`，HCI transport + Bluetooth Radio/协议栈）、Adreno 830 GPU
（acpi217：UEFI 144Hz MDSS 时序 + `qcom_gpu` 144v8 补丁，
`qcom_gpu` 26.12.4.137，WDDM 3.1，D3D11 硬件 FL 11_0，固定
3840×2560@144，硬件/Win32/会话枚举均 144；2026-12-21 起可用
144v14 五模式补丁 + `mojito_refresh.sys` + `Mojito Refresh.exe`
独立工具切换 30/60/90/120/144 硬件时序，Windows 保持 144；**Windows
原生设置切换仍黑屏回滚，未修复**；2026-12-21 修复 NT36536 触摸空闲
WDT 卡顿：`mojito_touch` 1.2.0.0 改为 GPIO162 IRQ 触发读取 +
TB522FU 110 字节报告，实机与重启后空闲/触摸验证；acpi218 将 GPU ZAP/ADSP
PAS 初始化移到 `PrepareBoot` 的 Windows 路径，修复 Fedora 启动回归；
acpi219 增加 ACPI UCSI 设备，`mojito_ucsi` 0.1.3.0（D0Entry 预热
`PPM_RESET`，修复启动超时）+ `mojito_batt` 0.7.2.0（0.4.0.0 起包含 UCSI bridge，0.7.2.0 修复开机 GPR 重放）让 Windows 原生
UcmUcsiCx 栈接管 USB-C/PD/PDO/热插拔；`mojito_pwr` SCMI CPU 驱动接通
Windows 电源模式（最佳能效/平衡/最佳性能三档实测；驱动启动补齐 overlay
EPP 设置，原生设置页 Power Mode 可见并可实点切换，重启保持）、
亮度（`mojito_bl` KTZ8869A/B，
通过 Windows WMI 亮度接口调节以保持滑块同步）与真实电池/充电状态
（acpi216：UEFI PAS/PIL ADSP + `BAT0`/`mojito_batt`）、Windows 扬声器 +
WCD9390 麦克风音频（`mojito_audio` 1.1.0.6 + `mojito_batt` 0.7.2.0，AudioReach
+ TDM + 6× AW88461 播放与 SWR2/TX macro 采集；1.1.0.6 修复静音/音量软件
缩放，0.7.2.0 修复开机重放旧 GprTxData 导致图 0x4010 duplicate/无声；
WASAPI/AAC 录音与并行播放实测，见 `woa/audio/README.md`）以及 Windows 相机预览/拍照（`mojito_cam`
1.0.0.3，Camera 应用可用，视频录制仍受 MF 视频编码/D3D 类型管线限制，见
`woa/camera-win/README.md`）可用（USB host、蓝牙键鼠配对与高速波特率、
HDR/游戏基准等仍待做）。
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
- 系统为 ZUX OS 2.5.10.093（A17 BETA）；分区布局与本文一致：
  `sda16` userdata、`sda17` sunuefi_root（当前 48 GiB，原 128G）、
  `sda18` sunuefi_esp、`sda19` win_install（3 GiB，2026-12-16）、
  `sda20` MSR（16 MiB）、`sda21` Windows（76.98 GiB，2026-12-16）。
  注：GPT entry 18/19/20/21 对应 Linux 设备 `sda18`/`sda19`/`sda20`/`sda21`；
  旧 32G+96G 方案的 `sunuefi_extra`（`sda19`）已不存在。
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
  YARP/TWRP 树（`twrp/prebuilts/...`）；不是公开仓内容。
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
   `python3 tools/apply_firmware_patches.py` →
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
   然后应用 `y900-linux-working.patch`，再应用
   `repro/kernel/seamless-refresh.patch`（30/60/90/120/144 Hz 无缝刷新）；然后把
   `repro/kernel/untracked/` 里**全部未跟踪源文件**按相对路径放回树
   （camera.dtsi、yoga keyboard、ov02b10、camss、csi2 PHY、pwrseq WCN、
   aw88461、nt36536 等；`.orig`/构建产物不要）。这些不在 `git diff` 里，
   漏一个 dtb/模块就编不过（2026-12-07 clean-room 实际踩到 camera.dtsi）。
   然后应用 `repro/kernel/touch-144-irq-falling.patch`（触摸 IRQ 改
   falling、checksum 改为告警）；它修改 `nt36536.c`/`nt36536.h` 和 y900 DTS，
   必须在 untracked 触摸源放回之后再应用。**接着**应用
   `repro/kernel/touch-esd-idle-keep-irq.patch`（follower 空闲/IRQ 风暴时
   重下固件的自愈；只改 `nt36536.c`/`nt36536.h`，必须在 144 补丁之后）。
   触摸补丁之后应用 `repro/kernel/hdr-wcg.patch`（只改 `msm_kms.c`）：在
   `drm_mode_config_reset()` 后给 DSI 挂 `max bpc`/`Colorspace`/
   `HDR_OUTPUT_METADATA`，并给无 EDID 的内屏补合成 EDID。再应用
   `repro/kernel/hdr-color.patch`（DPU 输出色彩：DTS regdma 区、
   REGDMA3/IGCv5/GCv2/Gamut v4.3、校准加载和 EDID 亮度修正）。
   只打 hdr-wcg 时开启 HDR 会惨白；两个补丁都打后按
   `repro/display/README.md` 生成/安装校准固件，HDR 才可用（默认关闭）。
   视频硬解（Iris）不在上述内核 patch 中：按 `repro/iris/README.md` 单独
   构建运行时 overlay 模块，装进 `modules.tar.gz` 的
   `.../extra/`；`finish-root-on-device.sh` 写
   `modules-load.d/mojito-iris.conf`（先加载 overlay，udev 再自动加载
   `qcom_iris`）。固件 `vpu35_p4.mbn` 从**自己的** vendor 分区提取
   （`extract-vendor-fw.sh`），不随仓库分发。
2. 配置：defconfig + `tb522fu-debian/configs/ram-probe.fragment` +
   `repro/configs/linux-mojito.fragment`；`build-kernel.sh` 设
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
   **128G root 必须在挂载时显式**：
   `mount -t btrfs -o rw,subvol=root,device=/dev/sda19 /dev/sda17 /newroot`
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
  `repro/audio/tb522fu-m4/`。用 m4 1.4.21（主机没有可用 TWRP
  prebuilts 的 `build-tools/linux-x86/bin/m4`）展开，再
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

> 本节是 2026-12-16 之前的 128G Fedora root 历史方案；当前设备 root 为 48 GiB
> 单分区并新增 19/20/21 号 Windows 分区，见 `docs/WOA-进展.md` 与
> `uefi/stages/woa-windows-offline-install.md`。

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
- Fedora（历史 128G 两设备方案；当前 48G 单分区见 WOA 文档）：
  `uname -r`=7.3.0-tb522fu-probe01+；当时 `df -h /`=128G；
  当时 `btrfs filesystem show /`=2 devices；`ls /home/mojito`；
  `systemctl is-active sshd`。
- 双启动：默认 Android；音量下+电源进 Fedora。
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

与 Fedora/Linux 线并行、互不耦合。当前状态（2026-12-21 下午，**acpi219 +
固定 144Hz + WCN7861 Wi‑Fi/蓝牙 + 真实电池 + 原生 UCSI/PD；Fedora 启动已恢复**）：Windows 11 Pro 26200 ARM64 已离线安装到 UFS 21 号
分区，经同一合体 BOOT 固件（seq=219,target=1）启动到 **Windows 11 桌面**；
**NT36536 多点触控 HID**（acpi182/ufs28）、**音量加/减键**（acpi183 +
`mojito_keys`）、**离线管理员修复**（`mojito` ∈ Administrators）、
**USB 设备模式 PC 直连**（acpi187–acpi190，`MojitoLink` 提供 `1209:8752`
枚举 / SYSTEM shell / 分块文件读写）、**Wi‑Fi**（acpi192–acpi201：UEFI
PCIe0 十阶段初始化 + 动态 SSDT `WCN0` 四窗口 + DBI MSI target +
`qcom_smmu`/`qcom_wlan`，主 `Wi‑Fi` 适配器 `Up/Connected`）、**蓝牙**
（acpi191 `BTHU`/`HMRB7861` + acpi201 `nxbt`：`Phase=transport`、
`PatchSegs=0x413`、`NvmSegs=0x3b`、`ChildD0=1`，`Bluetooth Radio` 与
LE/BTHBRB/RFCOMM/PAN 枚举、`bthserv`/`BTAGService`/`BthAvctpSvc` 运行）
与**真实电池/充电状态**（acpi216/acpi219：UEFI PAS/PIL ADSP + `BAT0`/`MJTB0001` +
`mojito_batt` 0.7.1.0 + UCSI bridge）均已实机验证。**2026-12-21 晚新增
Windows 扬声器音频**：`mojito_batt` 0.7.1.0 提供 `adsp_apps` AudioReach GPR
桥，`mojito_audio` 1.0.2.0（纯 WDM PortCls WaveRT）经 ADSP 图 0x4001/0x4010
+ TDM + 6× AW88461 播放 48k/16-bit stereo，音量键/滑块可调，最大音量可接受。
**2026-12-21 深夜 `mojito_audio` 1.1.0.5 加入 WCD9390 SoundWire 麦克风采集
端点**（WASAPI 共享捕获、WinRT 纯音频 AAC 录音、440 Hz 扬声器+采集并行均
实测；初始化偶发静音由活性检查+重试规避）；**2026-12-22 `mojito_audio`
1.1.0.6 修复音量/静音未实际作用于 PCM（按端点 dB 软件缩放），`mojito_batt`
0.7.2.0 修复开机重放残留 `GprTxData`（旧 `kGraph40`）导致图 0x4010
duplicate/重启无声；重启后 `Graph0Status=0`、`Graph40Status=0`，50% 音量
与 mute 均经 440 Hz+麦克风回采验证**；同日 `mojito_cam` 1.0.0.3 打通
Camera 预览/拍照，但 Camera 视频录制仍因 MF 视频编码/D3D 类型管线失败（非
麦克风问题）。电源键默认不上报；USB host 鼠标等正式驱动待做；蓝牙键鼠配对
与高速波特率、HDR/游戏基准未验证。
显示/GPU 与亮度由 acpi217 + `qcom_gpu` 144v8 打通：UEFI `MojitoDisplayTiming`
把 MDSS 切到 3840×2560@144（硬件 144.00Hz），`qcom_gpu` 144v8 补丁
（26.12.4.137，WDDM 3.1，D3D11 硬件 FL 11_0）使 `Win32_VideoController`
与活动会话枚举固定 3840×2560@144；2026-12-21 起增加 `qcom_gpu` 144v14
五模式补丁 + `mojito_refresh.sys` + `Mojito Refresh.exe` 独立工具，已实测
30/60/90/120/144 硬件切换（Windows 保持 144；**原生 Windows 设置切换
仍黑屏约 15 秒后回滚，未修复**）；同日修复 Windows NT36536 触摸空闲
WDT 卡顿（`mojito_touch` 1.2.0.0，GPIO162 IRQ 触发读取 + 110 字节报告，
实机空闲/触摸 + 重启后空闲/触摸验证）；acpi218 把 GPU ZAP/ADSP PAS 初始化
从早期 ProductCore 移到 `PrepareBoot` 的 Windows 路径，Fedora 恢复进入
KDE 桌面；acpi219 增加 `\_SB.UCSI`（`MJTUC001`）+ `CON0`，`mojito_ucsi`
0.1.3.0（D0Entry 预热 `PPM_RESET`，规避 ADSP 约 1.2 s reset > UcmUcsiCx
约 500 ms 超时导致的 Code 43）+ `mojito_batt`（0.4.0.0 起 UCSI bridge；
0.7.1.0 增加 AudioReach GPR 音频桥）将 ADSP 的 pmic_glink UCSI 接入 Windows
原生 `UcmUcsiCx` 栈；重启后 UCM 设备 OK，
`WarmReset=1`/`SkipReset=1`/`Fails=0`；PC 连接识别 DefaultUsb/Consumer/DFP，
PD 充电器识别 PD 模式并读取 5/9/12/15V 3A、20V 5A+PPS PDO，热插拔与充电
正常；`mojito_pwr` SCMI CPU 驱动监听 Windows 电源模式 overlay，实测
最佳能效/平衡/最佳性能改变 CPU 频率（`SetErrors=0`，`start=auto` 重启
自动加载）；驱动启动时幂等补齐三个 overlay 的 EPP 设置，原生设置页
`System → Power & battery → Power Mode` 卡片可见并实点切换
（Recommended / Better Performance / Best Performance，AC/DC 两行），
重启保持；
`mojito_bl`（KTZ8869A/B 双芯）通过
Windows WMI 亮度接口调节（30%/75% 实测、重启保持）。acpi181 修复了 19/21 号
Windows 分区与原厂 UEFI `SPSSDxe` 的唯一 Basic Data 分区冲突导致的
**Android 早期 panic**（GPT BIT1 + `PartitionDxe` 放行；Android
`sys.boot_completed=1`）。

- **Windows 音频（扬声器 + 麦克风，2026-12-22，`mojito_audio` 1.1.0.6 + `mojito_batt` 0.7.2.0）**：
  [`repro/woa/audio/README.md`](woa/audio/README.md)、
  [`repro/woa/battery/README.md`](woa/battery/README.md)
  （`mojito_batt` 增加 `\Device\MojitoAdsp` AudioReach GPR 桥；WaveRT 扬声器
  端点经 ADSP 图 0x4001/0x4010 + PRM/TDM + SMMU + 6× AW88461 播放；WaveRT
  包边界队列修复电流声；1.1.0.5 新增 WCD9390 SoundWire 麦克风采集端点
  WaveMicArray1/TopologyMicArray1，采集图 0x4009/0x4003、共享内存映射/
  读取与初始化活性重试，WASAPI/AAC 录音与并行播放已实测；1.1.0.6 修复
  音量/静音软件缩放，0.7.2.0 修复开机重放旧 `GprTxData`/图 0x4010 duplicate）
- **Windows 相机（2026-12-21，`mojito_cam` 1.0.0.3）**：
  [`repro/woa/camera-win/README.md`](woa/camera-win/README.md)
  （OV02B10 → NV12 AVStream；Windows Camera 应用预览/拍照可用；YUY2 导致
  DXGI_ERROR_DEVICE_REMOVED 的根因与修复、驱动内 180° 旋转、`cam2_tables.h`
  GPL-2.0 归属；麦克风已由 `mojito_audio` 1.1.0.6 打通（含音量/静音软件缩放），视频录制仍失败，
  受 MF 视频编码/D3D 类型管线限制，非麦克风问题）
- **Windows 刷新率独立工具（2026-12-21，acpi217 + qcom_gpu 144v14）**：
  [`repro/woa/refresh/README.md`](woa/refresh/README.md)、
  [`repro/woa/gpu/patch_qcom_gpu_multimode.py`](woa/gpu/patch_qcom_gpu_multimode.py)
  （30/60/90/120/144 硬件切换；原生 Windows 设置切换仍黑屏回滚）
- **Windows NT36536 触摸空闲卡顿修复（2026-12-21，mojito_touch 1.2.0.0）**：
  [`repro/woa/touch-hid/README.md`](woa/touch-hid/README.md)、
  [`repro/woa/touch-hid/src/mojito_touch.c`](woa/touch-hid/src/mojito_touch.c)
- **Fedora 启动修复（2026-12-21 下午，acpi218）**：
  [`repro/uefi/stages/woa-acpi218-firmware-prepareboot.md`](uefi/stages/woa-acpi218-firmware-prepareboot.md)、
  [`repro/uefi/patches/woa-win-firmware-prepareboot.patch`](uefi/patches/woa-win-firmware-prepareboot.patch)
  （GPU ZAP/ADSP 初始化移到 Windows `PrepareBoot`；Fedora 恢复 KDE 桌面）
- **Windows 电源模式（2026-12-21，`mojito_pwr` SCMI CPU 驱动）**：
  [`repro/woa/power/README.md`](woa/power/README.md)
  （最佳能效/平衡/最佳性能实测生效；启动补齐 overlay EPP 设置使原生设置页
  Power Mode 可见并可实点切换，重启保持；`start=auto` 重启自动启动；
  不改 UEFI/DSDT）
- **Windows 原生 USB-C/PD（2026-12-21，acpi219 + UcmUcsiCx）**：
  [`repro/woa/usbc/README.md`](woa/usbc/README.md)、
  [`repro/uefi/stages/woa-acpi219-ucsi.md`](uefi/stages/woa-acpi219-ucsi.md)
  （`mojito_ucsi` 0.1.3.0 + `mojito_batt` 0.7.2.0（0.4.0.0 起 UCSI bridge）；PD 模式/PDO/热插拔验证；
  0.1.3.0 D0Entry 预热 `PPM_RESET` 修复启动超时）
- **UEFI 144Hz + Windows 固定 144Hz（2026-12-17 下午，acpi217）**：
  [`repro/uefi/stages/woa-acpi217-display-144.md`](uefi/stages/woa-acpi217-display-144.md)、
  [`repro/woa/gpu/README.md`](woa/gpu/README.md)、
  [`repro/woa/gpu/patch_qcom_gpu_144.py`](woa/gpu/patch_qcom_gpu_144.py)
- **Windows 真实电池 + UEFI ADSP PAS/PIL（2026-12-17 下午，acpi216）**：
  [`repro/uefi/stages/woa-acpi216-adsp-battery.md`](uefi/stages/woa-acpi216-adsp-battery.md)、
  [`repro/woa/battery/README.md`](woa/battery/README.md)
- **Windows Adreno 830 GPU + 显示/背光（2026-12-17 上午，acpi208）**：
  [`repro/uefi/stages/woa-acpi208-gpu-zap.md`](uefi/stages/woa-acpi208-gpu-zap.md)、
  [`repro/uefi/stages/woa-acpi202-gpu-display.md`](uefi/stages/woa-acpi202-gpu-display.md)、
  [`repro/woa/gpu/README.md`](woa/gpu/README.md)、
  [`repro/woa/backlight/README.md`](woa/backlight/README.md)
- **Windows WCN7861 Wi‑Fi + 蓝牙（2026-12-17 凌晨，acpi191–acpi201）**：
  [`repro/uefi/stages/woa-acpi191-201-wcn-pcie.md`](uefi/stages/woa-acpi191-201-wcn-pcie.md)、
  [`repro/woa/wcn/README.md`](woa/wcn/README.md)
  （PCIe0 十阶段、动态 `WCN0`/四窗口、DBI MSI target、SMMU 所有权、
  acpi191–201 迭代指纹、qcom_wlan catalog 重签、nxbt 构建/注册表/固件映射）
- **Windows USB 设备模式 PC 直连 + 离线管理员修复（2026-12-16 深夜，acpi187–acpi190）**：
  [`repro/uefi/stages/woa-acpi187-190-usb-link.md`](uefi/stages/woa-acpi187-190-usb-link.md)、
  [`repro/woa/link/README.md`](woa/link/README.md)
  （SimpleInit `PrepareBoot` 钩子、URS0/UFN0 DSDT、DWC3 保留交接、
  `MojitoLink` 协议/构建/客户端、SAM 管理员离线修复、helper 扩展与指纹）
- **Windows 实体按键 + 维护型 helper（2026-12-16 晚，acpi183）**：
  [`repro/uefi/stages/woa-acpi183-keys-hid.md`](uefi/stages/woa-acpi183-keys-hid.md)、
  [`repro/woa/keys-hid/README.md`](woa/keys-hid/README.md)
- **Windows 11 桌面 + 触摸 HID（2026-12-16 晚，acpi182 + ufs28）**：
  [`repro/uefi/stages/woa-acpi182-touch-hid.md`](uefi/stages/woa-acpi182-touch-hid.md)、
  [`repro/woa/touch-hid/README.md`](woa/touch-hid/README.md)
- **Windows 11 Pro 26200 离线安装（2026-12-16，ufs22–ufs27）**：
  [`repro/uefi/stages/woa-windows-offline-install.md`](uefi/stages/woa-windows-offline-install.md)
- **Android 共存修复（2026-12-16 晚，acpi181）**：
  [`repro/uefi/stages/woa-android-spss-gpt-bit1.md`](uefi/stages/woa-android-spss-gpt-bit1.md)
- **UFS 驱动与离线安装 helper（ufs18–ufs28）**：
  [`repro/woa/ufs-winpe/README.md`](woa/ufs-winpe/README.md)
- **WinPE Setup 触屏（2026-12-15）**：
  [`repro/woa/touch-winpe/README.md`](woa/touch-winpe/README.md) 与
  [`repro/uefi/stages/woa-touch-winpe-setup.md`](uefi/stages/woa-touch-winpe-setup.md)
- **acpi175/177/178/179/180**：
  [`repro/uefi/stages/woa-acpi175-winpe-setup.md`](uefi/stages/woa-acpi175-winpe-setup.md)、
  [`woa-acpi177-ufs-acpi.md`](uefi/stages/woa-acpi177-ufs-acpi.md)、
  [`woa-acpi178-smmu-identity.md`](uefi/stages/woa-acpi178-smmu-identity.md)、
  [`woa-acpi179-touch-gpi-handoff.md`](uefi/stages/woa-acpi179-touch-gpi-handoff.md)、
  [`woa-acpi180-touch-ebs-release.md`](uefi/stages/woa-acpi180-touch-ebs-release.md)
- 早期 acpi160 蓝屏 0x1E 阶段：
  [`repro/uefi/stages/woa-acpi160-bsod.md`](uefi/stages/woa-acpi160-bsod.md)
- 驱动/ACPI 源码：`repro/uefi/mojitoProductPkg/`（`AcpiTables/` 当前 acpi216+、
  `Applications/AcpiProbe/`、`Applications/ProductCore/MojitoPcie*`、
  `MojitoGpu*`、`MojitoAdspInit*`、`MojitoDisplayTiming*`、
  `Drivers/EbsMarkerDxe/`）；WOA 补丁：`repro/uefi/patches/woa-*.patch`
  （含 acpi217 `woa-display-144.patch`、acpi218
  `woa-win-firmware-prepareboot.patch`）、`mu-secureboot-multi-fs.patch`；
  Windows USB-C/UCSI 驱动 `repro/woa/usbc/`（`mojito_ucsi` 0.1.3.0）；
  Windows 电源模式驱动 `repro/woa/power/`（`mojito_pwr`）；
  Windows `qcom_gpu` 144v8/144v14 补丁脚本
  `repro/woa/gpu/patch_qcom_gpu_144.py`、
  `repro/woa/gpu/patch_qcom_gpu_multimode.py`、刷新率驱动与 UI
  `repro/woa/refresh/`；完整干净构建顺序与审计结论见
  [`repro/uefi/README.md`](uefi/README.md)
- 过程与调试结论：`docs/WOA-进展.md`
