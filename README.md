# TB522FU UEFI（mojito）

联想拯救者 Y900 13（TB522FU，SM8750P）的 UEFI 移植，基于 TianoCore/Mu-Silicium，
参照同 SoC 的 [Project SunUEFI](https://github.com/slwyts/Project-SunUEFI)。

UEFI 以**合体 BOOT** 的形式放在 `boot_a`：原厂 Android 内核保留，开机先出
3 秒选择页。请求页清零时默认进 Android；把请求页 target 设为 1 可默认进 UEFI。
128G 用户数据方案会缩小 `userdata`（Fedora root 最初的标准起点），见实验 8
文档；2026-12-16 为 WOA 又将 `sunuefi_root` 从 128 GiB 缩至 48 GiB，并在
80 GiB 空区建立 19/20/21 号 Windows 分区、离线安装 Windows 11 到桌面
（触控/音量键/Adreno 830 GPU/亮度/Wi-Fi/蓝牙/USB 设备模式 PC 直连可用）。
2026-12-22 进一步用官方 Windows 11 ARM64 26300 ISO 完成 cleanroom 安装
（acpi220 修复 `EbsMarkerDxe` 新旧 winload 布局），驱动栈已恢复；基于当前
cleanroom 26300 情况，**屏幕刷新率切换视为待完善**（`mojito_refresh` 在
26300 上触发 DWM 崩溃而禁用，当前固定 144Hz）。步骤与脚本见
[`repro/woa/cleanroom-26300/README.md`](repro/woa/cleanroom-26300/README.md)
与 `docs/WOA-进展.md`。

> **⚠️ 128G 风险提示（2026-12-08 复查）**：128G 方案使用 f2fs
> partial-shrink（WIP）离线缩小 `userdata`。作者机复查**未发现**可归因
> 的数据损坏；此前“实测清零”的警告已撤回。但该工具没有安全证明，
> 要保留数据的人请先做完整块级备份。详见
> [docs/警告-128G-userdata-风险.md](docs/警告-128G-userdata-风险.md)。

> **命名约定（2026-12-11）**：产品/用户可见标识统一用 `mojito`——fastboot
> product 为 `mojito-sunuefi`，USB/serial 为 `SunUEFI-mojito`。从 SunUEFI
> 继承的 `Piano*` C 符号、`\EFI\Piano` 启动路径和 `xiaomi,piano*` DT
> compatible 保留原名：它们是上游 API/硬件契约，改动会破坏 Linux 启动、
> 面板/RTC 匹配和后续与 SunUEFI 同步。

## 目前状态

日常桌面已经可用：显示/触摸（含熄屏→亮屏）、UEFI 菜单、Fedora 启动与
双启动、GPU、Wi-Fi/蓝牙、六扬声器、USB 设备模式、视频硬解、电源挡位、
HDR/WCG（默认关闭，KDE/播放器按需开启）。相机、传感器、快充是部分
可用；suspend、NPU、USB host 未完成。逐项证据和“未验证”项见
[硬件能力矩阵](docs/硬件能力矩阵.md)。

| 功能 | 状态 | 说明 |
|---|---|---|
| 显示 | ✅ | 3840×2560，30/60/90/120/144 Hz 无缝切换，10-bit |
| HDR / WCG | ✅ | DPU DSPP 输出色彩（REGDMA3 + IGCv5/GCv2/Gamut v4.3，QDCM 校准）；原生 PQ 片源实测灰阶/广色域正确；默认关闭，浏览器测试页不可作判据，详见 `repro/display/` |
| 触摸 | ✅ | NT36536E，四角标定；144 Hz 下 IRQ 已改 falling |
| 触控笔 | ⚠️ | 基本可用；长期压感/倾斜精度未验证 |
| UEFI 菜单/输入 | ✅ | SimpleInit 中文菜单，触屏 + 音量/电源键；USB fastboot、UFS/GPT |
| UEFI 基础 | ✅ | 原厂 Foundation 20 个 DXE 驱动（含 SCMI 时钟链、`ShmBridgeDxeLA`/`ScmDxeCompat`）；音量/电源键 SPMI 直读 |
| UEFI 调试 | ✅ | `fastboot oem ramlog` + `fastboot get_staged` |
| Linux 启动 | ✅ | ESP UKI direct entry，Fedora 45 + KDE；16 GB 标称 / 约 13 GiB 可用；冷启动约 10.6 s |
| 根文件系统 | ✅ | btrfs 单分区（`/dev/sda17`，`subvol=root`，2026-12-16 为 WOA 缩至 48 GiB）；80 GiB 空区已建 19 `win_install` / 20 MSR / 21 `Windows` 分区；旧 128G 与 32G+96G 两设备方案已取代；扩容 [WIP 风险](docs/警告-128G-userdata-风险.md) |
| 双启动 | ✅ | kit 请求页 target=1（默认 UEFI）；清零则默认 Android；`boot_a` 写入只走 EDL |
| Windows/WinPE（WOA） | ✅ 基本可用 | 独立实验线：WinPE 到 Setup 语言界面（acpi175）且 Setup 触屏可点；UFS 磁盘识别与 `mojito_ufs` 驱动打通（ufs18–ufs21）；**Windows 11 Pro 26200 ARM64 已离线安装到 UFS 21 号分区并进入桌面**（ufs28，2026-12-16；DISM apply + UFS/触摸驱动/证书注入 + 修正 unattend/SetupComplete + BCD `TreatAsSystem=1`）；**acpi182 触摸 HID + acpi183 音量键 + acpi187–190 USB 设备模式 PC 直连（`MojitoLink`）**；**acpi201 打通 WCN7861 Wi‑Fi（`qcom_wlan`/`qcom_smmu` 适配器 Connected）与蓝牙（`nxbt` HCI transport + Bluetooth Radio/协议栈）；acpi208 完成 UEFI 标准 PAS/PIL ZAP 认证（本机原厂 `\fw\gen80000_zap.mbn`，GPU PAS ID 13）并动态安装 `GPU0` SSDT，打通 Adreno 830 GPU（qcom_gpu 26.12.4.137，D3D11 硬件 FL 11_0）与 KTZ8869 双芯背光亮度（`mojito_bl`，WMI 可调）；acpi216 完成标准 UEFI PAS/PIL 启动/认证本机 ADSP，自写 `mojito_batt` Battery-class miniport 经 SMEM GLINK 读取真实电量/充电状态（`MJTB0001`）；acpi217 完成 UEFI 144Hz MDSS 时序 + `qcom_gpu` 144v8 补丁，Windows 固定 3840×2560@144（硬件/Win32/会话枚举均为 144）；2026-12-21 增加 `qcom_gpu` 144v14 五模式补丁 + `mojito_refresh.sys` + `Mojito Refresh.exe` 独立工具实现 30/60/90/120/144 硬件时序切换（Windows 保持 144；Windows 原生设置切换仍黑屏回滚，未修复），并修复 Windows NT36536 触摸空闲 WDT 卡顿（GPIO162 IRQ 触发读取 + 110 字节变体报告）；acpi218 将 GPU ZAP/ADSP PAS 初始化移到 `PrepareBoot` 的 Windows 路径，修复 Fedora 启动回归（Fedora 恢复进入 KDE 桌面）；acpi219 增加 ACPI UCSI 设备，`mojito_ucsi` + `mojito_batt` 0.4.0.0 让 Windows 原生 `UcmUcsiCx` 栈接管 USB-C/PD（识别 PD、读取 Source PDO 并处理插拔）；2026-12-21 晚 `mojito_batt` 0.7.1.0 + `mojito_audio` 1.0.2.0 打通 Windows 扬声器播放（AudioReach + TDM + 6× AW88461，音量/静音由系统音量键/滑块控制，已实机验证）；2026-12-21 深夜 `mojito_audio` 1.1.0.5 新增 WCD9390 SoundWire 麦克风采集端点（WASAPI 共享捕获、WinRT AAC 录音、440 Hz 扬声器+采集并行均实机验证，初始化偶发静音由活性检查+重试规避）；`mojito_cam` 1.0.0.3 打通 Windows OV02B10 相机（NV12 AVStream，Camera 应用预览/拍照与方向正常；视频录制仍受 MF 视频编码/D3D 类型管线限制，非麦克风问题）；2026-12-22 `mojito_audio` 1.1.0.6 修复音量/静音 PCM 软件缩放，`mojito_batt` 0.7.2.0 修复重启重放残留 `GprTxData` 导致图 0x4010 duplicate/无声**；acpi181 修复 Windows 分区导致的 Android SPSS 崩溃，Android/Windows/Fedora 共存；Windows USB host/键盘/电源键等正式驱动待做，蓝牙键鼠配对与高速波特率待验证，HDR/游戏基准未测；见 [docs/WOA-进展.md](docs/WOA-进展.md)、[repro/woa/refresh/README.md](repro/woa/refresh/README.md)、[repro/woa/gpu/patch_qcom_gpu_multimode.py](repro/woa/gpu/patch_qcom_gpu_multimode.py)、[repro/uefi/stages/woa-acpi219-ucsi.md](repro/uefi/stages/woa-acpi219-ucsi.md)、[repro/woa/usbc/README.md](repro/woa/usbc/README.md)、[repro/uefi/stages/woa-acpi218-firmware-prepareboot.md](repro/uefi/stages/woa-acpi218-firmware-prepareboot.md)、[repro/uefi/stages/woa-acpi217-display-144.md](repro/uefi/stages/woa-acpi217-display-144.md)、[repro/uefi/stages/woa-acpi216-adsp-battery.md](repro/uefi/stages/woa-acpi216-adsp-battery.md)、[repro/uefi/stages/woa-acpi208-gpu-zap.md](repro/uefi/stages/woa-acpi208-gpu-zap.md)、[repro/woa/gpu/README.md](repro/woa/gpu/README.md)、[repro/woa/battery/README.md](repro/woa/battery/README.md)、[repro/woa/audio/README.md](repro/woa/audio/README.md) |
| GPU | ✅ | Adreno 830，freedreno/KWin |
| Wi-Fi / 蓝牙 | ✅ | ath12k + WCN7861；6 GHz/峰值速率未专项测 |
| 音频 | ✅ | 六扬声器 + 麦克风；DSP speaker protection 未启用 |
| 电池/充电（基础） | ✅ | qcom-battmgr 遥测（电量/电压/电流/温度/循环/健康度）；主机 USB 5 V 与 PD 快充（9.1–9.6 V，电池侧约 48 W）实机验证；热插拔两次均重新协商 PD；UPower 健康度约 97%（启动竞态已修） |
| 充电细节 | ⚠️ | 截止阈值已实测（2026-12-15：49→80% 约 21 分钟 `Fast`，最后 5% 电流 11.8→9.7 A，到 80% 精确 `Full`、电流 0）；阈值被固件量化到 5% 步进；`qcom-battmgr-usb`/UCSI 的输入电压/电流不可用（输入功率无法读，48 W 为电池侧 V×I 估算）；无线充电、关机充电、PDO/PPS 档位、低电重启阈值未验证 |
| USB 设备模式 | ✅ | NCM + SSH root shell |
| 相机 | ⚠️ | libcamera/PipeWire 1592×1200，AE 已修；未标定，色彩/噪声为默认值 |
| 传感器 | ⚠️ | accel/方向/光感/proximity + gyro/计步 D-Bus；无指南针，未标定 |
| 视频编解码 | ⚠️ | Iris 解 H.264/HEVC/VP9/AV1、编 H.264/HEVC；需 overlay + 自有固件，VA-API 未接 |
| USB host / DP alt | ❓ | 端口和驱动在位，未接外设/显示器验证 |

### 内存容量口径（16 GB 标称 / 约 14.7 GiB 可用）

设备标称 16 GB 物理内存，Windows 任务管理器的“总内存”显示约 **14.7 GiB**。
少掉的 1.3 GiB 不是被某个进程占用，而是**硬件/固件保留内存**不进入系统
可用物理内存：

- 实机 Windows `TotalVisibleMemorySize = 15,406,320 KB = 14.69 GiB`
  （`Win32_ComputerSystem.TotalPhysicalMemory` 相同）；与标称 16 GiB 相比
  少约 **1.31 GiB**，即任务管理器/资源监视器口径里的“硬件保留”。
- 16 GB 并非全部交给 HLOS：ABL `/memory` 节点范围合计约 **15.37 GiB**，
  其余约 0.63 GiB 是 XBL/TZ/Gunyah 等固件保留区。
- 在 `/memory` 内，UEFI 与固件又划走一批 carveout（`MemoryMapLib` 保留项）：
  `PIL_Reserved` 约 **407 MiB**（`0x89E00000..0xA3500000`，含 GPU/CDSP/
  modem 等 PIL 固件区）；ADSP 主 carveout 为 `0x9EE00000` 起 **86 MiB**；
  `Display_Demura` 约 **44.5 MiB**（`0xA3500000`）、`Display_Reserved`
  约 **43 MiB**（`0xFC800000`，显示/帧缓冲），以及 UEFI 运行时、ACPI、
  SMEM、AOP、Global_SYNC 等零散保留区。
- 对照：同一台设备在 UEFI 链下的 Fedora 45 `MemTotal` 约 **13.8 GiB**
  （14,473,636 kB，内核自身还会保留一部分）；Android 原生系统可用量也是
  同一量级。

这些 carveout 在启动时由固件/硬件划分，用于 ADSP、GPU、显示等子系统，
无法也不应从 Windows 回收；任务管理器显示的是系统可用物理内存，而非内存
颗粒的标称容量。

### 尚未完成 / 挂起

- **suspend**：s2idle 走不完挂起、RTC 闹钟和电源键都唤不醒，deep 不可行
  （面板无 Linux 可用的复位）；sleep 相关 target 已 mask。熄屏→亮屏本身
  已修好（见下）。
- **NPU**：CDSP 在 DTS 里 `disabled`，vendor QNN/HTP 是 Android bionic。
- **USB host / DP alt、microSD、磁吸键盘**：缺外设/硬件，未验证。
- **相机/传感器标定**：`ov02b10.yaml` 和传感器标定未做。
- **RTC / 充电**：PMIC RTC 对 AP 只读（NTP + fake-hwclock）；
  `qcom-battmgr` 电量/电压/电流/温度/循环正常，USB-C/UCSI 输入可见；
  原厂充电器快充已实测（见上表），PDO/PPS 档位、无线/关机充电仍未验证。

详细证据、哈希和逐项“未验证”列表见
[`docs/硬件能力矩阵.md`](docs/硬件能力矩阵.md)；
构建/刷写/复现见 [`repro/REPRODUCE.md`](repro/REPRODUCE.md)，
安装记录见 [`docs/实验8-已装Linux.md`](docs/实验8-已装Linux.md)。

## 复现包与 clean-room 状态（2026-12-12 起，2026-12-17 更新）

`repro/REPRODUCE.md` 是构建/刷写/验证总清单，`repro/verify/README.md` 是逐项
打勾的清单。已做过的 clean-room：

- **2026-12-12 HDR/传感器 + Fedora root 复现**：干净树从
  `arkylin/y900-linux` 公共分支 `y900/m184-ctty` 的 `759ead12e`
  （或 tip `eccf7f8cd`）按公开顺序应用 working/seamless/untracked/
  touch/hdr 全部通过；initramfs 重建 `30f5c658…`（9,266,636 B）与
  作者机逐字节一致；Image 38,881,792 B、UKI 39,014,400 B 尺寸一致；
  `msm.ko` 2,098,024 B / `c571cb16…` 与设备运行模块**逐字节一致**；
  Fedora 配置包 38 个常规文件 + wants 链接与设备 `/etc`/`/usr/local` 一致；
  sensor/HDR 运行态检查通过。Fedora root 在独立 btrfs subvolume 里
  非破坏重建（1681 RPM / 约 6.3 GiB），配置包、`mojito` 用户、
  `msm.ko` 和 libssc/hexagonrpc/iio/libcamera 四套自定义用户态均离线
  验证（自定义二进制哈希不同，非 bit-identical）。128G shrink、覆盖式
  root 重装和刷写/双启动复验未做（破坏性，需第二台设备或接受数据
  丢失风险）。

- **内核 / initramfs / UKI / ESP**：干净树从 pin 重建成功，尺寸一致
  （Image 38,881,792 B、UKI 39,014,400 B、ESP 1 GiB）；哈希因构建时间戳/
  绝对路径不同，不是 bit-reproducible。zram/zsmalloc 原先只存在于作者机的
  `.config`、不在 fragment 里，现已补进
  `repro/configs/linux-mojito.fragment`。
- **UEFI FD / SimpleInit**：干净树按
  [`repro/uefi/README.md`](repro/uefi/README.md) 全链路构建成功，尺寸一致
  （SimpleInit 26,828,800 B、FD 3,145,728 B）；作者机同树重建与出货 FD
  只差 7 字节编译日期/时间。跨机器哈希因 CLANGDWARF 嵌入绝对路径而不同。

- **WOA 阶段 2026-12-15（acpi175）**：从 `repro/uefi` 的源码快照按
  [repro/uefi/stages/woa-acpi175-winpe-setup.md](repro/uefi/stages/woa-acpi175-winpe-setup.md)
  重建 FD/合体镜像，作者机同路径下与实机验证的 acpi175 产物**逐字节一致**
  （FD `eb2d24c5…`、镜像 `4778ac3e…`），实机复现 WinPE 完整启动进入
  Windows Setup 语言选择界面；早期蓝屏 0x1E 阶段存档见
  [woa-acpi160-bsod.md](repro/uefi/stages/woa-acpi160-bsod.md)。
- **WOA acpi191–acpi201 WCN 复现素材（2026-12-17 审计补齐）**：新增
  [`repro/uefi/stages/woa-acpi191-201-wcn-pcie.md`](repro/uefi/stages/woa-acpi191-201-wcn-pcie.md)
  与 [`repro/woa/wcn/`](repro/woa/wcn/README.md)（`nxbt.c/.inf/build.sh`、
  catalog 重签脚本、Wi‑Fi/蓝牙安装与指纹）；`repro/uefi/` 快照补入
  `Applications/AcpiProbe/` 与 `MojitoPcie*`，`woa-pcie-wcn.patch` 接入
  ProductCore；`woa-diagnostics-product.patch` 已按“干净生成树 +
  product-bringup”基线重生成（补上 `EnableACPIFallback=1`、
  `AcpiTables`/`AcpiProbe`/`EbsMarkerDxe` 接线），
  `tools/mojito_product_prepare.py` 对齐 acpi201 产品树的
  `PianoProductExitLibNull` 与 `UFS_HCI`/`PCIE_0_*` 内存图行。
  干净树“生成 → 复制 overlay → 依序应用补丁”已验证可完整产出与
  acpi201 等价的产品源码树（注释/品牌字符串差异见 repro 文档）。
- **WOA acpi208 标准 ZAP 收口（2026-12-17 上午）**：`GPU0` 移入 ZAP 认证成功后
  才安装的动态 SSDT；`MojitoGpuInit` 走标准 PAS/PIL（`PAS_INIT_IMAGE`/
  `PAS_MEM_SETUP`/`PAS_AUTH_AND_RESET`，GPU PAS ID 13），ZAP 取自本机 076
  固件 vendor（`80eeed4d…`），metadata 保留为 `EfiReservedMemoryType`，SMC
  正返回按 `QCOM_A6` quirk 带 x6 token 重试；`MojitoGpuDiag` 实测 Stage 10 /
  `AcpiInstalled=1`，Windows GPU OK / D3D11 FL 11_0 / 亮度正常，普通重启
  再次通过。acpi208 FD `f5f46239…` / target1 `f955c0c5…` / zero `2134971f…`。
- **WOA acpi202 GPU/显示里程碑（2026-12-17 上午，历史）**：`repro/uefi` DSDT 增加
  `GPU0`（`HMRG0830`），新增 `repro/woa/gpu/README.md`（qcom_gpu 安装、
  catalog 重签、D3D11 硬件验证）与 `repro/woa/backlight/`（`mojito_bl.c`
  源码/构建/安装，KTZ8869A/B 双 I2C bit-bang → `\Device\ErhaiBacklight`）；
  实机 GPU OK、3840×2560@119Hz、WMI 亮度可调并重启保持；acpi202 FD
  `25b248d5…` / target1 `e6ad880c…` / zero `52dae671…`。
- **音频**：`TB522FU.m4` 已找回（`tb522fu-debian` `e77aeae`），m4 + `alsatplg`
  重建与出货 `TB522FU-tplg.bin` 逐字节一致（`87ab7a2b…`）。
- **Fedora 用户态**：2026-12-12 已在现有 btrfs 的独立 subvolume 里
  非破坏重建（1681 RPM / 约 6.3 GiB），并完成配置包、`mojito` 用户、
  干净树内核模块、libssc/hexagonrpc/iio/libcamera 的离线验证；
  该 subvolume 实验没有启动它；2026-12-13 已改用官方 Cloud 基底在设备上
  原位安装并启动（见下）。Wi-Fi/蓝牙/六扬声器
  仍依赖设备固件（Peach/BT/ADSP/GPU zap/ACF）、UCM/拓扑与私有配置，
  未在 clean-room 启动复验；128G shrink、覆盖式 root 重装和刷写仍是
  待办（需要清空设备或第二台设备）。
- **开机速度 10.6 秒**是作者机 Fedora 安装的实测值（zram + 服务调优），
  不是 clean-room 的结果。

## WOA（Windows on ARM）实验线

2026-12-14 起在同一条合体 BOOT 固件上推进 Windows/WinPE，与 Linux 线并行、
互不改动（两线在远程仓库中同等对待：固件侧源码、补丁、复现步骤与指纹均入仓）。

**当前状态（2026-12-21 更新：acpi219 + 固定 144Hz/独立刷新率工具 + WCN7861 + Adreno 830/背光 + 真实电池 + 原生 UCSI/PD + Windows 扬声器音频；Fedora 启动已恢复）**：
Windows 11 Pro（build 26200.6584，ARM64）已离线安装到内部 UFS LUN0 的
21 号分区，经同一合体 BOOT 固件启动到 **Windows 11 桌面**，**NT36536
多点触控、音量键、Adreno 830 GPU/显示、亮度、Wi‑Fi 与蓝牙实机可用**。acpi187 为 SimpleInit 补上
`PrepareBoot` 钩子修复 USB host 交接（Code 43 消失）；**acpi189/acpi190
在 DSDT 增加 `URS0`/`UFN0` 双角色节点，Windows `MojitoLink` 服务把 DWC3
切到 function 模式，宿主机以 `1209:8752` 枚举并获得 SYSTEM 远程 shell 与
分块文件读写**。同时离线修复 SAM 使 `mojito` 账号进入 Administrators
（用户确认；远端 `whoami /groups` 验证），维护型 WinPE helper 增加链接
服务安装/诊断采集。**acpi192–acpi201 打通 PCIe0/WCN7861：UEFI 十阶段
初始化 + 动态 SSDT `WCN0`（PARF/DBI/CFG0/BAR0 四窗口）+ DBI MSI target；
Windows `qcom_smmu`/`qcom_wlan` 驱动运行，主 Wi‑Fi 适配器为 `Up/Connected`；
蓝牙 `nxbt` 完成 rampatch/NVM 并枚举 `Bluetooth Radio` 与协议栈**。
**acpi208 将 `GPU0`（`HMRG0830`）改为 UEFI PAS/PIL 认证加载本机原厂
`gen80000_zap.mbn` 后才安装的动态 SSDT；Windows 绑定 `qcom_gpu.sys`
（26.12.4.137，WDDM 3.1）接管 Adreno 830 显示/3D：`Win32_VideoController`
`OK`、D3D11 硬件设备 FL 11_0（未打 144 补丁时为 119Hz）；自写 `mojito_bl.sys` 以
KTZ8869A/B 双 I2C bit-bang 暴露 `\Device\ErhaiBacklight`，亮度可调
（30%/75% 实测）且重启后保持**。**acpi216 新增标准 UEFI PAS/PIL ADSP
加载/认证（本机原厂 `\fw\adsp\` 68 文件，PAS 0x24 DTB + PAS 1 主镜像，
`MojitoAdspDiag` Stage=5/Flags=0x1ffe），DSDT 增加 `BAT0`（`MJTB0001`），
自写 `mojito_batt.sys`（0.3.0.0 起，现 0.7.2.0：0.4.0.0 UCSI bridge + 0.7.1.0 AudioReach GPR 音频桥 + 0.7.2.0 开机不再重放旧 GPR 调试包）经 SMEM GLINK `PMIC_RTR_ADSP_APPS`/
battmgr 读取真实电池数据：`Win32_Battery` 正常、root\wmi `BatteryStatus`
`Charging=True/PowerOnline=True/Voltage≈3713mV`、`GetSystemPowerStatus`
`AC=1 Flag=8 LifePct=37`，与 GPU/背光同时运行、连续重启保持**。**acpi217
新增 UEFI `MojitoDisplayTiming`（DSI0/1 + DPU INTF1/2 + PHY0 PLL0 切到
3840×2560@144，硬件 288 帧/2s = 144.00Hz），配合 `qcom_gpu` 144v8 补丁
（刷新率表首项 144、setter 兜底放行、精确像素时钟）后，Windows
`Win32_VideoController` 与活动会话 `EnumDisplaySettings` 均为
3840×2560@144 且重启保持；亮度调节需走 Windows WMI 接口（避免直接
`ErhaiBacklight` IOCTL 造成滑块不同步）**。**2026-12-21 刷新率更新：
`qcom_gpu` 144v14 五模式补丁 + `mojito_refresh.sys` + `Mojito Refresh.exe`
独立工具实现 30/60/90/120/144 硬件时序切换（Windows 保持 144，触控/显示
正常）；Windows“设置”原生刷新率切换仍会黑屏约 15 秒后回滚，未修复，
请使用独立工具**（见
[repro/woa/refresh/README.md](repro/woa/refresh/README.md)、
[repro/woa/gpu/patch_qcom_gpu_multimode.py](repro/woa/gpu/patch_qcom_gpu_multimode.py)）。
**2026-12-21 音频里程碑：`mojito_batt` 0.7.1.0 增加 `adsp_apps` AudioReach GPR
桥，`mojito_audio` 1.1.0.5（纯 WDM PortCls WaveRT，Microsoft Simple Audio
Sample 改编）经 ADSP 图 0x4001/0x4010 + TDM + 6× AW88461 播放 48k/16-bit
stereo，默认端点 `Speakers (Mojito TB522FU Speakers (AW88461))` 可用，
音量键/滑块可调，用户确认音量与最大音量可接受；**WCD9390 SoundWire 麦克风
采集端点** `Microphone Array (Mojito TB522FU Speakers (AW88461))` 新增打通：
WASAPI 共享捕获、WinRT `MediaCapture` 纯音频 AAC 录音（3.05 s 非静音）与
440 Hz 扬声器+采集并行均实机验证；采集图 0x4009/0x4003、SWR2/TX macro/
WCD9390 初始化按 Linux 驱动序列实现，初始化偶发静音由驱动活性检查+最多
12 次重试规避。2026-12-22 `mojito_audio` 1.1.0.6 修复音量/静音未实际作用于
PCM（驱动按端点 dB 做软件缩放/静音），`mojito_batt` 0.7.2.0 修复重启时
重放残留 `GprTxData` 导致图 0x4010 duplicate/无声；重启后 `Graph0Status=0`、
`Graph40Status=0`，50% 音量与 `mute=1` 均经 440 Hz 扬声器+麦克风回采验证
（详见 [repro/woa/audio/README.md](repro/woa/audio/README.md)）**。
**2026-12-21 相机里程碑：`mojito_cam` 1.0.0.3（AVStream 单 capture pin，
OV02B10 → CSIPHY5/CSID0/VFE0，NV12 1600×1200，固定 LUT+AE，驱动内 180°
旋转）在 Windows Camera 应用中实时预览并拍照可用，用户确认预览方向正确
（见 [repro/woa/camera-win/README.md](repro/woa/camera-win/README.md)）；
视频录制仍失败（H264/HEVC `MediaCapture`/FrameServer 报
`MF_E_UNSUPPORTED_D3D_TYPE` 等，0 字节 mp4；纯音频录音正常，确认是 MF
视频编码/D3D 类型管线问题，不是麦克风），图像未标定**。电源键默认不上报；
蓝牙键鼠配对/高速波特率未验证；HDR/游戏基准未测。**acpi218 将 GPU ZAP
认证与 ADSP PAS/PIL 加载从 ProductCore 早期移到 `PrepareBoot` 的 Windows
路径：Windows 侧 GPU/电池/144Hz 保持正常，Fedora/Linux 路径不再提前认证
ADSP/GPU carveout，Fedora 恢复进入 KDE 桌面**。**acpi219 增加 ACPI
`\_SB.UCSI`（`MJTUC001`）+ `CON0`，Windows `mojito_ucsi` 0.1.3.0
（UcmUcsiCx PPM client；D0Entry 预热 `PPM_RESET` 规避 ADSP 约 0.5–1.3 s
reset > UcmUcsiCx 约 500 ms 超时）与 `mojito_batt`（0.4.0.0 起 UCSI bridge，0.7.1.0 增加音频 GPR 桥，现 0.7.2.0）将
ADSP pmic_glink UCSI 接入 Windows 原生 UCM 栈：PC/PD 连接、PDO 读取与
热插拔正常；`mojito_pwr` SCMI CPU 驱动把 Windows 11 电源模式（最佳能效/
平衡/最佳性能）映射到 CPUCP 频率等级，三档实测生效、重启自动加载；驱动
启动时自动补齐三个 overlay 的 EPP 设置，Windows 原生 `System → Power &
battery → Power Mode` 卡片可见并可实点切换（Recommended / Better
Performance / Best Performance，Plugged in / On battery 两行），重启保持**。
同日修复了 Windows
分区导致的
**Android SPSS 早期崩溃**（GPT 19/21 BIT1 + acpi181 `PartitionDxe` 放行，
Android `sys.boot_completed=1`）。完整复现见
[repro/uefi/stages/woa-acpi219-ucsi.md](repro/uefi/stages/woa-acpi219-ucsi.md)、
[repro/woa/usbc/README.md](repro/woa/usbc/README.md)、
[repro/woa/power/README.md](repro/woa/power/README.md)、
[repro/uefi/stages/woa-acpi218-firmware-prepareboot.md](repro/uefi/stages/woa-acpi218-firmware-prepareboot.md)、
[repro/uefi/stages/woa-acpi217-display-144.md](repro/uefi/stages/woa-acpi217-display-144.md)、
[repro/woa/gpu/patch_qcom_gpu_144.py](repro/woa/gpu/patch_qcom_gpu_144.py)、
[repro/woa/refresh/README.md](repro/woa/refresh/README.md)、
[repro/uefi/stages/woa-acpi216-adsp-battery.md](repro/uefi/stages/woa-acpi216-adsp-battery.md)、
[repro/woa/battery/README.md](repro/woa/battery/README.md)、
[repro/uefi/stages/woa-acpi208-gpu-zap.md](repro/uefi/stages/woa-acpi208-gpu-zap.md)、
[repro/uefi/stages/woa-acpi202-gpu-display.md](repro/uefi/stages/woa-acpi202-gpu-display.md)、
[repro/woa/gpu/README.md](repro/woa/gpu/README.md)、
[repro/woa/backlight/README.md](repro/woa/backlight/README.md)、
[repro/uefi/stages/woa-acpi191-201-wcn-pcie.md](repro/uefi/stages/woa-acpi191-201-wcn-pcie.md)、
[repro/woa/wcn/README.md](repro/woa/wcn/README.md)、
[repro/uefi/stages/woa-acpi187-190-usb-link.md](repro/uefi/stages/woa-acpi187-190-usb-link.md)、
[repro/woa/link/README.md](repro/woa/link/README.md)、
[repro/uefi/stages/woa-acpi183-keys-hid.md](repro/uefi/stages/woa-acpi183-keys-hid.md)、
[repro/uefi/stages/woa-acpi182-touch-hid.md](repro/uefi/stages/woa-acpi182-touch-hid.md)、
[repro/uefi/stages/woa-android-spss-gpt-bit1.md](repro/uefi/stages/woa-android-spss-gpt-bit1.md)。

| 功能 | 状态 | 说明 |
|---|---|---|
| WinPE / Windows Setup 启动 | ✅ | acpi175：WinPE 完整启动到 Setup 语言选择界面；WinPE 内离线安装器继续沿用 |
| WinPE 触屏输入 | ✅ | NT36536E WDM 驱动 + 固件重下载/WDT 恢复 + IOCTL→用户态 `SendInput` relay |
| 内部 UFS 识别与读写 | ✅ | acpi177 `UFS0` + acpi178 SMMU identity；`mojito_ufs`（passive init + BusChangeDetected）驱动在 WinPE 与已安装 Windows 均加载 |
| Windows 11 安装 | ✅ | ufs27 离线 `diskpart + dism /Apply-Image + bcdboot`：19 `win_install`（3 GiB，install.esd）、20 MSR（16 MiB）、21 `Windows`（76.98 GiB NTFS）；复用 `sunuefi_esp` |
| Windows 首次启动 | ✅ | ufs28 经 Windows Boot Manager 首次启动，specialize/oobeSystem 与 PnP 驱动安装成功，进入桌面（用户确认） |
| Windows 登录 / OOBE | ✅ | 新 unattend：本地管理员 `mojito`（密码 `mojito`）+ AutoLogon（LogonCount=1）+ 隐藏 OOBE/在线账户页 + SetupComplete 二次安装驱动；已不再出现 `Other user` |
| Windows 显示 / GPU | ✅ | acpi217：UEFI 144Hz MDSS 时序 + `qcom_gpu` 144v8/144v14 补丁（26.12.4.137，WDDM 3.1）：固定 3840×2560@144（`Win32_VideoController` Current/Min/MaxRefreshRate=144、活动会话唯一模式 144、硬件 144.00Hz）、D3D11 硬件设备 FL 11_0；144v14 + `mojito_refresh.sys` + `Mojito Refresh.exe` 独立工具已实测 30/60/90/120/144 硬件切换（Windows 保持 144）；acpi218 将 GPU ZAP/ADSP 初始化限制在 Windows `PrepareBoot` 路径；**Windows 原生设置刷新率切换黑屏回滚，未修复**；HDR/游戏基准未测 |
| Windows 亮度 / 背光 | ✅ | `mojito_bl`（KTZ8869A/B 双芯，i2c10 GPIO8/9 + i2c11 GPIO12/13 bit-bang，`\Device\ErhaiBacklight` 兼容 qcom_gpu）；亮度 30%/75% 实测、重启保持；通过 Windows WMI `WmiMonitorBrightnessMethods` 调节以保持滑块同步（避免直接 IOCTL 造成滑块/实际不一致） |
| Windows 触摸 / 按键 / USB | ✅ 触摸 / ✅ 音量键 / ✅ USB 设备模式直连 | acpi182 `TCH0` + `mojito_touch` 多点触控 HID；2026-12-21 修复空闲约 10 秒进入 `FD/FE` WDT 导致的触控卡顿：改用 GPIO162 下降沿中断触发读取（空闲不轮询 EVENT_BUF）、TB522FU 109 字节变体报告（总 SPI 110 字节）、`reset_clear_len=7`/`crc_enable_len=3`，保留并完善 WDT 恢复；`oem29.inf`/1.2.0.0 实机 + 重启验证（空闲 2/3 分钟无新增恢复、触摸正常；重启早期曾记录 1 次恢复计数）；acpi183 `KEY0`/`MJT4B59` + `mojito_keys` 音量加/减键有响应（电源键默认不上报）；acpi190 `URS0`/`UFN0` + `MojitoLink` 提供 `1209:8752` PC 直连（USB host 模式代码在 acpi187 验证过 Code 43 修复，暂不作为当前优先级） |
| Windows 远程管理与管理员 | ✅ | `MojitoLink` 提供 SYSTEM shell 与分段文件读写（`ping`/`exec`/`read`/`write`）；维护 helper 离线修 SAM 使 `mojito` 属于 Administrators（用户确认），无需人工管理员命令 |
| Windows Wi‑Fi | ✅ | acpi201：WCN7861（Peach v2，PCIe `17cb:110e`）+ 动态 SSDT `WCN0` 四窗口 + DBI MSI target；`qcom_smmu`/`qcom_wlan` Running，主 `Wi‑Fi` 适配器 `Up/Connected`（6 GHz/Wi‑Fi 7 速率未专项测；不含 SSID/MAC） |
| Windows 蓝牙 | ✅ 基础可用 | acpi191 `BTHU`/`HMRB7861` + acpi201 `nxbt`：完成 rampatch/NVM（`Phase=transport`、`PatchSegs=0x413`、`NvmSegs=0x3b`、`ChildD0=1`），`Bluetooth Radio` 与 LE/BTHBRB/RFCOMM 等 OK；`Baud=0`（115200）workaround，键鼠配对/高速切换未验证 |
| Windows 电池 | ✅ | acpi216/acpi219：UEFI PAS/PIL 启动/认证 ADSP + `BAT0`/`MJTB0001` + `mojito_batt` 0.7.2.0（SMEM GLINK battmgr + UCSI 0x800B bridge + AudioReach GPR 桥 + 开机 GPR 重放修复）：真实电量/电压/电流/温度/循环/充电状态；`Win32_Battery`、root\wmi `BatteryStatus`、`GetSystemPowerStatus` 实测；重启保持；2026-12-22 充电基线 51%→100% 约 43.8 分钟并稳定保持（PD 快充遥测字段已知异常，修复与充电阈值功能挂起未部署） |
| Windows USB-C / PD | ✅ | acpi219 + `mojito_ucsi` 0.1.3.0（`UcmUcsiCx` PPM client，D0Entry 预热 `PPM_RESET`；修复启动/重启时 ADSP reset 约 0.5–1.3 s 超过 UcmUcsiCx 约 500 ms 超时导致的 Code 43）+ `mojito_batt` 0.7.2.0（0.4.0.0 起的 UCSI bridge 不变）：重启后 `ACPI\MJTUC001\0` UCM 设备 OK、`WarmReset=1`/`SkipReset=1`/`Fails=0`；`UcmUcsiCx` 完成 PPM_RESET/SET_NOTIFICATION_ENABLE/GET_CAPABILITY/GET_CONNECTOR_CAPABILITY/GET_CONNECTOR_STATUS；PC 识别 DefaultUsb/Consumer/DFP，PD 充电器识别 `PowerOperationMode=PD`，`GET_PDOS` 读到 5/9/12/15V 3A、20V 5A+PPS，热插拔/充电正常；未测 host 角色/xHCI、DP alt-mode、PPS 电压请求 |
| Windows 电源模式（CPU DVFS） | ✅ | `mojito_pwr` SCMI CPU 驱动（CPUCP performance protocol 0x13，domain 0 cpu0–5 / domain 1 cpu6–7）：监听 Windows 11 Power mode overlay，实测能效上限 2400/3072 MHz、平衡 3532 MHz、性能 ≥2438 MHz、空闲 384/1017 MHz，`SetErrors=0`；启动时幂等补齐三个 overlay 的 EPP 设置，原生 `System → Power & battery → Power Mode` 卡片可见并可实点切换（Recommended / Better Performance / Best Performance，AC/DC 两行），重启保持；`start=auto` 重启后自动 Running；不改 UEFI/DSDT |
| Windows 音频（扬声器 + 麦克风） | ✅ | 2026-12-22：`mojito_batt` 0.7.2.0（0.7.1.0 加入 AudioReach GPR 桥，0.7.2.0 修复开机重放残留 `GprTxData` 导致图 0x4010 duplicate/无声）；`mojito_audio` 1.1.0.6（纯 WDM PortCls WaveRT，MS Simple Audio Sample MIT 改编）经 ADSP 图 0x4001/0x4010 + PRM/TDM + SMMU + 6× AW88461 播放 48k/16-bit stereo，`SetWritePacket` 按 1920 B 包入队修复电流声；新增 WCD9390 SoundWire 采集端点（图 0x4009/0x4003，SWR2/TX macro，WASAPI/AAC 录音与并行播放实测；初始化偶发静音由活性检查+重试规避）；音量/静音由拓扑属性驱动 16-bit PCM 软件缩放（50% = -10.5 dB/Q15 9783，静音全 0），440 Hz+麦克风回采验证静音生效 |
| Windows 电源键 | ⬜ | 默认不上报；未做 |
| 双启动与共存 | ✅ | Android `userdata` 未动；Fedora root 48 GiB 可用，2026-12-21 acpi218 下 Fedora 已恢复进入 KDE 桌面（ADSP remoteproc 运行、GPU GMU/msm 显示正常）；**2026-12-16 晚修复 Android SPSS 崩溃**（GPT 19/21 BIT1 + acpi181 `PartitionDxe` 放行），Android `sys.boot_completed=1` 与 Windows 桌面/触摸均已实机验证；Windows/Fedora 菜单整理待做 |
| 固件与复现归档 | ✅ | acpi219（acpi218 PrepareBoot 路径分流 + acpi219 ACPI UCSI 设备；保留 acpi217 144Hz、acpi216 ADSP/电池、acpi208 GPU ZAP）：FD `16cce94e…`，合体 BOOT target=1 `2bfaa87a…`（seq=219），零请求页 `ba239060…`；acpi218 历史 FD `c90216f9…`/target1 `cf5fb615…`（seq=218）；acpi217 FD `ecd0dc9c…`/target1 `dd9b3adc…`；本机原厂 ZAP `80eeed4d…` 与 ADSP 68 文件放 ESP 不入库；`repro/uefi` 快照/补丁（含 `woa-win-firmware-prepareboot.patch`）、阶段文档 `woa-acpi219-ucsi.md` / `woa-acpi218-firmware-prepareboot.md`、`repro/woa/usbc/`（`mojito_ucsi` 0.1.3.0 驱动源码/README）、`repro/woa/power/`（`mojito_pwr` SCMI 电源模式驱动源码/README）、`repro/woa/gpu/patch_qcom_gpu_144.py`、`patch_qcom_gpu_multimode.py`、`repro/woa/refresh/`（驱动 + UI 源码）、`repro/woa/touch-hid/`（1.2.0.0 IRQ 触摸驱动）、`repro/woa/battery/`（0.7.2.0 UCSI bridge + AudioReach GPR 桥 + 开机重放修复）、`repro/woa/audio/`（`mojito_audio` 1.1.0.6 驱动源码/生成器/README）、`repro/woa/camera-win/`（相机驱动 1.0.0.3）、`gpu/`、`backlight/` 已更新；acpi218/217/216/208/202/201/190/187/183/182/181 与 ufs22–ufs28 历史归档保留 |

- 阶段记录与全部调试结论：[docs/WOA-进展.md](docs/WOA-进展.md)
- **Windows 音频（扬声器 + 麦克风，2026-12-22，`mojito_audio` 1.1.0.6 + `mojito_batt` 0.7.2.0）**：
  [repro/woa/audio/README.md](repro/woa/audio/README.md)、
  [repro/woa/battery/README.md](repro/woa/battery/README.md)
  （`mojito_batt` 增加 `\Device\MojitoAdsp` AudioReach GPR 桥；WaveRT 扬声器
  端点经 ADSP 图 + TDM + 6× AW88461 播放；1.1.0.5 新增 WCD9390 SoundWire
  麦克风采集端点，WASAPI/AAC 录音与并行播放已实测；1.1.0.6 修复音量/静音
  实际作用于 PCM（软件缩放），0.7.2.0 修复开机重放旧 `GprTxData` 导致图
  0x4010 duplicate/重启无声；重启后 50% 音量与 mute 均经 440 Hz 回采验证）
- **Windows 相机（2026-12-21，`mojito_cam` 1.0.0.3）**：
  [repro/woa/camera-win/README.md](repro/woa/camera-win/README.md)
  （OV02B10 NV12 AVStream，Camera 应用预览/拍照可用；视频录制仍失败，
  受 MF 视频编码/D3D 类型管线限制，非麦克风问题）
- **Windows 刷新率独立工具（2026-12-21，acpi217 + qcom_gpu 144v14）**：
  [repro/woa/refresh/README.md](repro/woa/refresh/README.md)、
  [repro/woa/gpu/patch_qcom_gpu_multimode.py](repro/woa/gpu/patch_qcom_gpu_multimode.py)
  （30/60/90/120/144 硬件切换；原生 Windows 设置切换仍黑屏回滚）
- **Windows NT36536 触摸空闲卡顿修复（2026-12-21，mojito_touch 1.2.0.0）**：
  [repro/woa/touch-hid/README.md](repro/woa/touch-hid/README.md)、
  [repro/woa/touch-hid/src/mojito_touch.c](repro/woa/touch-hid/src/mojito_touch.c)
  （GPIO162 IRQ 触发读取；空闲 WDT `FD/FE` 卡顿修复；重启后仍生效）
- **Windows 电源模式（2026-12-21，`mojito_pwr` SCMI CPU 驱动）**：
  [repro/woa/power/README.md](repro/woa/power/README.md)
  （最佳能效/平衡/最佳性能实测生效；驱动补 overlay EPP 设置使原生设置页
  Power Mode 可见并实点切换，重启保持；`start=auto` 重启自动启动；
  不改 UEFI/DSDT）
- **Windows 原生 USB-C/PD（2026-12-21，acpi219 + UcmUcsiCx）**：
  [repro/woa/usbc/README.md](repro/woa/usbc/README.md)、
  [repro/uefi/stages/woa-acpi219-ucsi.md](repro/uefi/stages/woa-acpi219-ucsi.md)
  （`mojito_ucsi` 0.1.3.0 + `mojito_batt`（0.7.2.0；0.4.0.0 起包含 UCSI bridge）；PD 模式/PDO/热插拔实机
  验证；0.1.3.0 增加 D0Entry 预热 `PPM_RESET` 修复启动超时）
- **Fedora 启动修复（2026-12-21 下午，acpi218）**：
  [repro/uefi/stages/woa-acpi218-firmware-prepareboot.md](repro/uefi/stages/woa-acpi218-firmware-prepareboot.md)、
  [repro/uefi/patches/woa-win-firmware-prepareboot.patch](repro/uefi/patches/woa-win-firmware-prepareboot.patch)
  （GPU ZAP/ADSP 初始化移到 Windows `PrepareBoot`；Fedora 恢复 KDE 桌面）
- **UEFI 144Hz + Windows 固定 144Hz 里程碑（2026-12-17 下午，acpi217）**：
  [repro/uefi/stages/woa-acpi217-display-144.md](repro/uefi/stages/woa-acpi217-display-144.md)、
  [repro/woa/gpu/README.md](repro/woa/gpu/README.md)、
  [repro/woa/gpu/patch_qcom_gpu_144.py](repro/woa/gpu/patch_qcom_gpu_144.py)
- **Windows 真实电池 + UEFI ADSP PAS/PIL 里程碑（2026-12-17 下午，acpi216）**：
  [repro/uefi/stages/woa-acpi216-adsp-battery.md](repro/uefi/stages/woa-acpi216-adsp-battery.md)、
  [repro/woa/battery/README.md](repro/woa/battery/README.md)
- **Windows Adreno 830 GPU + KTZ8869 背光里程碑（2026-12-17 上午，acpi208）**：
  [repro/uefi/stages/woa-acpi208-gpu-zap.md](repro/uefi/stages/woa-acpi208-gpu-zap.md)、
  [repro/uefi/stages/woa-acpi202-gpu-display.md](repro/uefi/stages/woa-acpi202-gpu-display.md)、
  [repro/woa/gpu/README.md](repro/woa/gpu/README.md)、
  [repro/woa/backlight/README.md](repro/woa/backlight/README.md)
- **Windows WCN7861 Wi‑Fi + 蓝牙里程碑（2026-12-17 凌晨，acpi201）**：
  [repro/uefi/stages/woa-acpi191-201-wcn-pcie.md](repro/uefi/stages/woa-acpi191-201-wcn-pcie.md)、
  [repro/woa/wcn/README.md](repro/woa/wcn/README.md)
- **Windows USB 设备模式 PC 直连 + 管理员离线修复（2026-12-16 深夜，acpi187–acpi190）**：
  [repro/uefi/stages/woa-acpi187-190-usb-link.md](repro/uefi/stages/woa-acpi187-190-usb-link.md)、
  [repro/woa/link/README.md](repro/woa/link/README.md)、
  [repro/woa/ufs-winpe/README.md](repro/woa/ufs-winpe/README.md)
- **Windows 实体按键 + 维护型 helper 里程碑（2026-12-16 晚，acpi183）**：
  [repro/uefi/stages/woa-acpi183-keys-hid.md](repro/uefi/stages/woa-acpi183-keys-hid.md)、
  [repro/woa/keys-hid/README.md](repro/woa/keys-hid/README.md)、
  [repro/woa/ufs-winpe/README.md](repro/woa/ufs-winpe/README.md)
- **Windows 11 桌面 + 触摸 HID 里程碑（2026-12-16 晚，acpi182 + ufs28）**：
  [repro/uefi/stages/woa-acpi182-touch-hid.md](repro/uefi/stages/woa-acpi182-touch-hid.md)、
  [repro/woa/touch-hid/README.md](repro/woa/touch-hid/README.md)、
  [repro/woa/ufs-winpe/README.md](repro/woa/ufs-winpe/README.md)
- **Windows 11 Pro 26200 离线安装（2026-12-16，ufs22–ufs27）**：
  [repro/uefi/stages/woa-windows-offline-install.md](repro/uefi/stages/woa-windows-offline-install.md)
- **Android 共存修复（2026-12-16 晚，acpi181）**：GPT 19/21 BIT1 +
  `PartitionDxe` 放行，修复 SPSSDxe 唯一 Basic Data 冲突导致的 Android
  早期 panic；工具 `tools/mojito_gpt_hide_windows.py`，补丁
  `repro/uefi/patches/woa-partitiond-bit1-expose.patch`，阶段文档
  [repro/uefi/stages/woa-android-spss-gpt-bit1.md](repro/uefi/stages/woa-android-spss-gpt-bit1.md)
- **acpi175 可复现阶段**（FD `eb2d24c5…`，合体镜像 `4778ac3e…`，已用源码
  快照重建 FD 逐字节复验）：[repro/uefi/stages/woa-acpi175-winpe-setup.md](repro/uefi/stages/woa-acpi175-winpe-setup.md)
- 早期 acpi160 蓝屏 0x1E 阶段：[repro/uefi/stages/woa-acpi160-bsod.md](repro/uefi/stages/woa-acpi160-bsod.md)
- **WinPE Setup 触屏里程碑**（2026-12-15，驱动源码 + 构建/签名/ESP 组装脚本 + 指纹）：
  [repro/uefi/stages/woa-touch-winpe-setup.md](repro/uefi/stages/woa-touch-winpe-setup.md)、
  [repro/woa/touch-winpe/](repro/woa/touch-winpe/README.md)
- 源码/补丁：[repro/uefi/mojitoProductPkg/](repro/uefi/mojitoProductPkg/)
  （`Drivers/EbsMarkerDxe/`、`AcpiTables/`、`Applications/AcpiProbe/`、
  `Applications/ProductCore/MojitoAdspInit*`/`MojitoPcie*`/`MojitoGpu*` 快照）、
  [repro/uefi/patches/](repro/uefi/patches/)（`woa-diagnostics-product.patch`、
  `woa-ufs-smmu-identity.patch`、`woa-touch-ebs-release.patch`、
  `woa-usb-ufn-handoff.patch`、`woa-pcie-wcn.patch`、`woa-gpu-zap.patch`、
  `woa-adsp-battery.patch`、`woa-adsp-ramlog.patch`、
  `woa-partitiond-bit1-expose.patch`、`woa-simpleinit-prepare-boot.patch`、
  `woa-diagnostics-outside.patch`、`mu-secureboot-multi-fs.patch`）；
  均在 `tools/mojito_product_prepare.py` 生成产品包之后（先复制 overlay）应用，
  完整顺序见 [repro/uefi/README.md](repro/uefi/README.md)

## 怎么工作

`boot_a` 里依次是：原厂 BOOT 头 → 原厂 GKI（只改了 code1 的跳转）→ 请求页 →
选择器 → BootShim → 产品 FD → 应用载荷。

选择器画在 ABL 留下的 framebuffer 上，用来选 Android 或 UEFI。请求页
（4 KiB，`MOJREQ1\0` + target + seq）清零时直接跳回原厂 `stext`；target=1
时进入 UEFI 分支。UEFI 分支由 BootShim 把 FD 搬到 `0xA7100000`，在
`0xA7FFF100` 写一条 EMBED 记录，产品核从这条记录里读取并校验应用载荷。

UEFI 分支里，产品核先跑 SimpleInit 菜单，然后由 UEFI Boot Manager 扫描 ESP：
`\EFI\BOOT\BOOTAA64.EFI` 是标准 UKI（systemd-stub + `.linux`），内核 EFI
stub 从 `DEVICE_TREE_GUID` 配置表取 FDT，ExitBootServices 前由产品核完成校验
和资源退役。启动镜像的构建见 `tools/mojito_uki.py` 与
[docs/实验8-已装Linux.md](docs/实验8-已装Linux.md)。

细节见 [docs/设计说明.md](docs/设计说明.md)。

## 已知问题与作者机安全配置（2026-12-08）

- **128G 方案仍是 WIP（未证明无损）**：2026-12-08 复查撤回了此前
  “实测造成数据丢失”的结论——搜狗的空 MMKV、模块自写坏的
  `module.prop`、未写入的 dropbox extent 都不是文件系统损坏；
  FIEMAP 块地址与 shrink 前后 fsck 也正常。但 partial-shrink 仍是
  f2fs-tools WIP，保留数据者请先做完整块级备份。详见
  [docs/警告-128G-userdata-风险.md](docs/警告-128G-userdata-风险.md)。
- **相机 AE 已修，标定未做**：补了 libcamera `ov02b10` helper
  （gain 1-15.5），画面亮度明显改善；仍缺 `ov02b10.yaml` 标定，
  色彩/噪声是默认值。GStreamer `v4l2src` 不支持 packed `pBAA`，
  应用请走 PipeWire/libcamera。相机模块被强制 cmdline 黑名单，
  `mojito-camera.service` 用显式 `modprobe` 加载。
- **HDR/WCG 已可用（默认关闭）**：DSI 属性/EDID 之外，DPU 侧用
  REGDMA3 驱动 DSPP 的 IGCv5（PQ/γ2.2 反 gamma）、Gamut v4.3
  （17³ BT2020→P3）和 GCv2（1280 点面板 gamma），校准来自设备自带
  QDCM。原生 PQ 片源实测 0–1000 nit 灰阶分阶与 BT2020/sRGB 原色关系
  正确；HDR 关闭时色彩块旁路，SDR 行为不变。**浏览器的 HDR 测试页在
  Linux 上不成立**（Firefox 仅 macOS 支持 WCG/HDR），验证用
  `repro/display/make_hdr_test_clips.py` + mpv
  `--target-colorspace-hint=yes`。HDR 模式下桌面是“SDR 内容映射进
  PQ”，SDR 亮度太低会显得发灰，可用 `sdr-brightness` 调整。
- **传感器剩余 / NPU / USB**：传感器加速度/方向/光感/接近已通，
  gyro 和计步由 `org.mojito.Sensors` D-Bus 服务暴露（实走 16 步计
  16），且没有磁力计/指南针；NPU（`remoteproc_cdsp` 在 DTS 里
  disabled；vendor QNN/HTP 是 Android bionic，Fedora 无 Linux QNN
  运行时；用户无 Linux QNN SDK，先挂起）；USB host/DP alt 需要外设
  实测。详见矩阵的“大项排查”一节。
- **suspend 唤不醒**：s2idle/deep 都会让设备睡死（USB/显示全断，只能强制
  断电）。这也是最初“按电源键黑屏回不来”的根因之一。
- **熄屏/亮屏已修好（2026-12-14/15）**：面板没有 Linux 可用的复位
  （GPIO 98/86 是 TUIC-secure），所以改为“保留面板供电和初始化状态、
  DSI 链路与 DPU 正常断电上电”（`keep_panel_on=1`），亮屏时补发一次
  `SET_DISPLAY_ON`。连续熄屏→唤醒已验证，模式切换与 1 秒内连按也正常；
  补丁见 [`repro/kernel/`](repro/kernel/README.md)。
- **电源键**：短按切换屏幕开/关（`PowerButtonAction=128`），长按
  10–15 秒强制关机；空闲熄屏/自动挂起默认关闭，可在 KDE 里自行开启。
  完整配置在
  [`repro/fedora/powerdevil-safe.conf`](repro/fedora/powerdevil-safe.conf)。
- **sleep/suspend target 已 mask**：s2idle 走不完挂起、也不会被 RTC 或
  电源键唤醒，deep 不可行（面板无法复位）。详见下方 suspend 条目。
- **tty2 控制台问题**：`mojito-boot-fixes.timer`（`OnBootSec=120s`）会在
  图形会话起来后重启 logind，配合 plasmalogin `Relogin=true` 会再开一个
  autologin 会话到 tty2，抢走 VT/DRM，屏幕变成启动控制台。`repro/fedora/`
  的配置包已改为：删除 timer、boot-fixes 在 plasmalogin 之前运行、
  `Relogin=false`，修复随
  [`repro/fedora/fedora-configs.tar.gz`](repro/fedora/fedora-configs.tar.gz)
  发布。作者机当前禁用了 timer 并设 `Relogin=false`。
- **Fedora 用户态（2026-12-13 起，原位流程）**：官方 Cloud 基底写到
  `/dev/sda17`，经 UEFI/UKI/initramfs 启动后在设备上跑 `setup-base.sh`，
  dnf 约 1240 包（总 1737；2026-12-15 实测 1761，随更新增长），KDE 自动
  登录，外设（WiFi/BT/音频/相机/传感器/电源挡位）实机验收。2026-12-15
  另修：UPower 健康度、熄屏→亮屏、开机报错（Xwayland/accounts-daemon）、
  登录闪屏与触摸 DSI 循环。
- 系统 OTA 会重写 `boot_a`，选择页和 UEFI 会一起消失，需要重新刷。

## 编译

需要 Project SunUEFI 源码树、clang/LLD 交叉工具链，以及从自己设备导出的
`uefi_a` 等素材（这些不随仓库提供）。完整步骤见
[`repro/REPRODUCE.md`](repro/REPRODUCE.md)；UEFI 侧的依赖/子模块与已知坑见
[`repro/uefi/README.md`](repro/uefi/README.md)。

## 刷入与恢复

合体镜像写到 `boot_a`；kit 把请求页 target 设为 1（默认 UEFI），清零则默认 Android。刷之前务必备份原厂
`boot_a` 并确认能进 9008 EDL。**不要从 Fedora/Linux 用 dd 写 `boot_a`**：
UFS boot LUN 会静默丢弃写入（dd 返回成功但重启后仍是旧值），请求页和
分区写入请走 EDL LUN 4（见 `repro/REPRODUCE.md` §8/§10）。步骤见
[docs/刷入与恢复.md](docs/刷入与恢复.md)。

## 限制

- **128G 扩容使用 WIP，未证明无损**：作者机复查未发现可归因的损坏，
  但 partial-shrink 不是上游稳定功能；要保留 Android 数据的人先做完整
  块级备份，见
  [docs/警告-128G-userdata-风险.md](docs/警告-128G-userdata-风险.md)。
- 未签名 AVB，只适用于已解锁设备。
- 触摸屏固件是厂商二进制，不随仓库分发；要自己从设备的 vendor 分区里取
  `novatek_ts_38_new_fw.bin`（见 tools/README.md）。
- 官方磁吸键盘配件是存在的（作者没有购置，因此未验证）。内核树里有
  `lenovo-yoga-keyboard` 驱动（`CONFIG_INPUT_LENOVO_YOGA_KEYBOARD=m`），
  但 cmdline 里 blacklist 了 `lenovo_yoga_keyboard`，UEFI 侧也未接；
  有硬件后可先解 blacklist 验证内核驱动，再接 UEFI 输入。
- Linux 启动依赖 ESP 上的 UKI 与关闭了 `probe_edl_return` 的内核；内核侧
  需要保留 `linux,uefi-*` FDT 属性（见实验 8 文档）。
- 产品核的内存契约在无 cold-HOB 时是 bring-up 降级状态，正式做法是移植
  SunUEFI 的 early-memory/SMEM 生产者。
- suspend 仍不可用（s2idle 走不完、deep 不可行），见上节。

## 致谢

UEFI 基座、SimpleInit 菜单和选择器的思路都来自 SunUEFI；完整上游、提交与
许可见 [THIRD_PARTY.md](THIRD_PARTY.md)。

## 许可

本项目代码 GPL-2.0，见 [LICENSE](LICENSE)；第三方文件保留各自许可。
