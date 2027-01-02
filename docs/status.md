# 项目状态

_最后同步：2027-01-02（攻坚 4 + 攻坚 3 + cleanroom 修复）：UEFI 当前 **acpi232/seq=232**（FD `57e3826e…`、合体 target1 `7b95755c…`；在 acpi230 静态 `GPU0`/GPU-ADSP-显示所有权迁回 Windows 的基础上补齐 KEY0 `_CRS`：`0x0C400000/0x3000`、`0x0C42D000/0x1000`、`0x0C440000/0x8000`，实机 `pnputil /enum-devices /resources` 验证）。Windows 侧 `qcom_gpu 27.1.2.8`（`oem97.inf`；KMD `mojito_zap.c` 绑核 SMC 完成 ZAP PAS/PIL，`ErhaiGpuZapDiag` Stage=7 Status=0 Retries=1）与 `mojito_batt 0.9.2.4`（`DriverBuild=0x0924`，`mojito_adsp.c/.S` 加载 68 个原厂 ADSP 文件，`AdspLoadStatus=0`；当前构建 `002e3682…` 含 UCSI 超时/Ask 失败处理/GLINK 诊断/STOP-REMOVE FastRPC IRP 清理）；`mojito_ucsi` `2cc371c5…`（0.3.2.0，`oem21.inf`；重试有界/可停止，`SetDataRole`/`SetPowerRole` 返回 `STATUS_NOT_SUPPORTED`，实机 `Polls` 增长/`Fails=0`/`Connected=1`/`PowerMode=3`）、`mojito_touch` **1.3.30.3** `274e9312…`（`oem20.inf`；1.3.30.0 已实测 `\\.\MojitoTouch` KMDF 控制设备 IOCTL 与 helper 接入；1.3.30.1 重启后实测 `PenArmAck=3`/`ControlDeviceStatus=0`/`ControlApiVersion=1`；1.3.30.3 移除控制设备不支持的 `WdfDeviceCreateDeviceInterface` 调用/GUID，已重启实测 `oem20.inf` 加载、`ControlInterfaceStatus` 删除、`Phase=frames-valid`/`FrameBad=0`/`FwRecoveryCount=0`/`PenArmAck=3`）、`mojito_keys` 1.0.1.0 `df52987e…`（ACPI KEY0 `_CRS` 三个 SPMI 窗口，PnP 重启通过）、`mojito_pwr` `b5b223e7…`（24,600 B，`EqGuid` 逐字段比较去除 PowerSetting 回调对 `RtlCompareMemory` 的调用；live stop/start 后 `Ticks`/`Sets` 增长、`SetErrors=0`/`LastStatus=0`；2027-01-02 Driver Verifier `/flags 0x2` 复测仍卡徽标，Ntbtlog 22:51:37 块显示 `mojito_pwr.sys` 已加载、无 bugcheck/Verifier stop，已用 EDL 离线清除 Verifier 恢复桌面；根因待启动阶段标记定位）、`mojito_pen` `1b5917ea…`（24,600 B，新增 `\\.\MojitoPen` WDM 控制设备 `QUERY 0x222500`/`ACTIVITY 0x222504`，并注册 `IRP_MJ_SHUTDOWN` 关机清理；实测 `ControlQueries` 随 helper 增长、`HidActivity` registry 镜像，关机路径待下次重启验证）、`MojitoRefreshApply` `7c74b276…`（20,480 B；BaseRefreshRate 首次 60Hz 保护 + 优先 `\\.\MojitoTouch`/`\\.\MojitoPen` IOCTL、旧注册表回退，已实测 IOCTL 调用计数增长且 144Hz/Base144 保持）、`MojitoPen.dll` `541dd4af…`（27,648 B，ACTIVITY IOCTL 优先）、`mojito_link` `0733752f…`（新增 `host configured`/`host has not configured interface after 10s; waiting` 日志，已重启加载实测）。cleanroom 回归修复：最小配置 `qcom_sensors.exe` `f6c0b2b1…` + 清理 `C:\ProgramData\Qualcomm\Sensors`、7-Zip 26.02 WIM 扁平化、BT 固件哈希/全量传感器哈希与 `och1909` 字符串防呆、DWM 26300 多版本支持、控制中心恢复；显示 3840×2560@144、S0ix 506→507 约 42 s、电池/传感器/UCSI 正常；启动卡徽标/热重启挂起族与 `mojito_pwr` Driver Verifier 挂起仍开放；HT2 已构建 `--fw-copy` GPU 包（INF `Firmware.Files`）与 BaseRefreshRate 修复，待全新 cleanroom 重跑。v3 详见 [v3 README](../repro/woa/gpu/v3/README.md)，阶段说明见 [acpi230 阶段说明](../repro/uefi/stages/woa-acpi230-ht4-win-ownership.md)，审计见 [审计](审计-2026-12-31-可复现性.md)。_

本页是 [README](../README.md) 状态表的完整版，按系统与功能列出当前状态。
逐项硬件证据、未标定/未验证项见 [硬件能力矩阵](硬件能力矩阵.md)；Windows
线的完整调试日志与历史阶段见 [WOA 进展](WOA-进展.md)；Windows 的标准化
安装流程见 [WOA cleanroom 26300](../repro/woa/cleanroom-26300/README.md)。

## 设备与当前基线

- 设备：联想拯救者 Y900 13（TB522FU，`mojito`，SM8750P，16 GB 标称 /
  约 14.7 GiB 可用），原厂系统 ZUX OS 2.5.10.093（Android 17 BETA）。
- 存储布局（主 LUN，4Kn GPT，2026-12-24）：**A 方案三系统**：16 `userdata`
  （**128 GiB**）、17 `sunuefi_root`（**24 GiB** btrfs，subvol `root`，Fedora 45
  完整 KDE 救援系统占约 8.1 GiB）、18 `sunuefi_esp`（1 GiB FAT32，含 Fedora UKI、
  Windows 启动文件、`\FW` 固件）、19 `win_install`（9 GiB NTFS）、
  20 MSR、21 `Windows`（约 **285 GiB** NTFS）。19/21 置 GPT BIT1 以便 Android
  与 Windows 共存。**B 方案纯 WOA（同日纯 9008 实测）**：保留 1–15 平台分区，
  连续槽 16 `sunuefi_esp`（1 GiB）/ 17 `win_install`（9 GiB）/ 18 MSR /
  19 `Windows`（**436.984 GiB**），20–32 清空；**不要留 16/17 空槽**（会导致
  Windows 启动卷映射错位 0x7B）。
- 标准固件快照：**acpi221**（cleanroom/默认；`EbsMarkerDxe` 三套 winload 布局：旧 winload
  26100.6584、官方 26300 的 winload 26100.9444 / ntoskrnl 26300，以及
  Windows 更新 26100.10248 / UBR 10251 及 UBR 10253（与 10248 同一布局）的
  winload/ntoskrnl）。
  作者机指纹：FD `c16a7b9b183b0ca0d9bfc6f23e70f14407fd6b530407850b06743679fb9c49e6`；
  合体 BOOT target=1（seq=221）
  `1c3441f6c5bd5be1d513407665a459878ebe6ee1733e770d1e1f740eff3e241c`；
  零请求页 `455f6bb0841235927fc03ce5bd67b6e879d6274f97a32f19c6ba9c13c1294095`。
  详见 [acpi221 阶段说明](../repro/uefi/stages/woa-acpi221-winload-10248.md)。
  **当前 acpi232（seq=232，2027-01-02 HT3 实机验证）**：在 acpi230 基础上为
  KEY0 增加 `_CRS`（SPMI arbiter v7 observer 窗口 `0x0C400000/0x3000`、
  `0x0C42D000/0x1000`、`0x0C440000/0x8000`），`mojito_keys` 不再依赖无资源
  描述；FD `57e3826e399ce28d0a27ad336ff18aa32185e50c947a73514d0651a66a84ec31`、
  合体 target=1 seq=232
  `7b95755c8391e40f278d9e8deefde861e82502f5e18430284b76103dacb2fb1c`
  （zero `aa701c18…`）；写前备份 `boot_a_before_key0crs.img`（acpi230
  `c2f1a97e…`）；实机 `pnputil /enum-devices /instanceid ACPI\MJT4B59\0 /resources`
  确认三个窗口生效。详见 [`acpi230 阶段说明`](../repro/uefi/stages/woa-acpi230-ht4-win-ownership.md) 与 [`WOA 进展`](WOA-进展.md)。
  **acpi230（seq=230，2027-01-02 HT4 基础）**：在 acpi229 基础上完成
  攻坚 4（HT4），把 GPU ZAP、ADSP PAS/PIL 与 144 Hz 显示时序从 UEFI 预初始化
  迁回 Windows 驱动：DSDT `GPU0` 改为静态设备，`woa-win-firmware-prepareboot.patch`
  移除早期 `MojitoGpuInit()`/`MojitoAdspInit()`/`MojitoDisplayTimingInit()` 调用；
  UEFI 仍保留 DWC3 设备状态交接（见“Windows 睡眠/休眠”与阶段文档 §5）。
  FD `38a1b95dee73d9f07a1fdfb8ee6e24d5faeaa42beb813336926416ef33c65d4a`、
  合体 target=1 seq=230
  `c2f1a97e7b4d9338d8114339d560262001842bf8a93b47bfab138fbd4c995561`
  （zero `50d569d9…`）；写前备份 `before_dwc3_boot_a.img`（seq=230）与
  `backup/before_ht4_boot_a.img`（acpi229 `83cdda43…`）。DWC3 干净 stop
  试验 seq=231 `87097412…` 因 link 不建链已回退。详见
  [`acpi230 阶段说明`](../repro/uefi/stages/woa-acpi230-ht4-win-ownership.md)。
  **历史 acpi229（2027-01-01 深夜实机验证）**：在 acpi228 上仅增加
  `MojitoPcieSsdt.asl` 的 WCN0 `Interrupt { 173 }`（`GIC_SPI 141`→GSIV 173）
  与 `Pptt.aslc`；FD
  `1b4214e189b28bf0a643723fbabed6c0e7170d884550910938e17ab2ef05de12`、
  合体 target=1 seq=229
  `83cdda43b08aa8beb1ae9eada6315eecdd4c128f066de55247ec57f0eff3cfb9`
  （zero `25a5cefa…`）；写前备份 `before_acpi229_boot_a.img`
  `3d0500e0…`。详见 [`acpi229 阶段说明`](../repro/uefi/stages/woa-acpi229-wlan-irq.md)。
  **EBS 诊断（acpi228 增量保留）**：`EbsMarkerDxe` 增加当前
  启动 UEFI 变量 `MojitoEbsBoot/MojitoEbsDiag/MojitoEbsRaw`（`read_ebsdiag.ps1`
  读取）；实测 `stage=6 lay=new10248 ebsc=1 ebst=0 sw=1 pf=0x11`。
  跨启动持久化在本机不可用：persist 只读、product volume GPT entry 95 未
  provision、全部 BlockIo 只读（`sfs=9/0 bio=125/0 wb=0`）；`MojitoEbsPrev`/`PREV`
  本机不产生。候选 FD `e374004c…`、target=1 seq=228 `3d0500e0…`
  （备份 `before_acpi228_boot_a.img` `fe5ab9a9…`）。
- 快速启动：本机必须 **`HiberbootEnabled=0`**（禁用 Fast Startup）。快速启动在
  本机走失败的休眠/Modern Standby 路径，表现为“选关机后黑屏整夜耗电、电源键
  无法开机、需组合键复位”（2027-01-01 实测 90%→32%）；禁用后 16:56 关机关机
  日志完整（1074→6006→Kernel-Power 109 Shutdown Off→Kernel-General 13）且
  电源键可正常开机；2027-01-02 用户实测点关机过夜后电量与关机前基本一致，
  差值很小（用户判断可能为开关机开销；未记录具体百分比）。
  `configure_cleanroom.ps1` 已默认写入，`check_cleanroom.ps1`
  输出 `FastStartup HiberbootEnabled=...`。HT4 测试后 Hibernate 已关闭
  （`powercfg /h off`，无 `hiberfil.sys`）。
- 请求页：`boot_a` 偏移 37,556,224（16 字节 `MOJREQ1\0` + target + seq）；
  当前设备写入 `target=1`（默认 UEFI），清零则默认 Android。
- 设备当前系统：**Windows 11 专业版 26300**（官方
  `Windows11_Client_arm64_zh-cn_26300_9457.iso` cleanroom 安装；2026-12-28
  再次从 9008 QFIL 076 按 B 方案纯 WOA 干净恢复并复测 dev 栈，见上）。
  2026-12-24 第三轮纯 9008 cleanroom 安装时为 UBR 9457；后续 Windows Update
  已升至 26100.10253 / UBR 10253（见下方系统版本行）。
  A 方案保留 Fedora 45 24 GiB 救援 root 与 ESP UKI；B 方案只保留平台分区
  1–15 与 B 布局 Windows（无 Fedora/Android OS 可启动），新 UEFI 默认直启
  Windows，PnP/传感器/显示 144 Hz/电池/音频端点/蓝牙/前后摄/Wi‑Fi 已验证
  （cleanroom 当次未复测音频出声）。

## 启动与安装

| 项目 | 状态 | 说明 |
| --- | --- | --- |
| 合体 BOOT | ✅ 可用 | 原厂 Android 内核保留，只改 code1 入口跳转；3 秒选择页；`boot_a` 经 EDL LUN 4 写入并回读校验 |
| Android 直通 | ✅ 可用 | 请求页清零或在选择页选 Android 进入原厂系统；2026-12-16 acpi181 修复 Windows 分区导致的 SPSS 早期 panic（GPT BIT1 + `PartitionDxe` 放行），之后固件未重测 Android |
| UEFI / SimpleInit | ✅ 可用 | 中文菜单、触屏/音量/电源键、USB fastboot、UFS/GPT、`ramlog` + `get_staged` |
| Fedora 45 启动 | ✅ 可用 | ESP 标准 UKI direct entry → 主线 7.3 内核 → btrfs root；最近整机实机验证在 acpi218（2026-12-21，KDE/触控/音频/Wi‑Fi/BT/传感器）；2026-12-24 A 方案已写入 24 GiB `sunuefi_root` 救援系统但 acpi219–acpi221 后未重新启动 Fedora 复测（见下方 Fedora 节） |
| Windows 11 安装 | ✅ 可用 | 2026-12-24 第三轮纯 9008 cleanroom（官方 26300 ISO，128G/24G/~285G 布局）：WinPE 注入 UFS/触摸/安装助手，Windows 11 Pro Index 3 → UFS 21 号分区；OOBE、MojitoLink、驱动栈与检查脚本全部通过 |
| Windows 启动 | ✅ 可用 | 合体 BOOT → UEFI acpi221（cleanroom 基线；作者机当前 **acpi230/seq=230**：WCN0 中断/Pptt + HT4 所有权迁回 Windows）→ SimpleInit → Windows Boot Manager（Windows 更新 26100.10248/10251 及 10253 已适配） |
| WinPE 触屏输入 | ✅ 历史可用 | acpi175/ufs28 阶段的 WDM+`SendInput` relay；cleanroom 26300 的 WinPE 改为注入正式 KMDF/VHF 触摸驱动到离线系统，不依赖 WinPE 触屏 |
| 9008 EDL 恢复 | ✅ 可用 | 备份 `boot_a` 经 EDL 写回；Linux `dd` 写 UFS boot LUN 会被静默丢弃 |

## UEFI 固件

| 项目 | 状态 | 说明 |
| --- | --- | --- |
| 显示与面板 | ✅ | 3840×2560；UEFI 侧继承原厂显示状态；acpi217–acpi229 的 UEFI 144Hz MDSS 时序已在 **acpi230/HT4 移除**，改由 Windows `qcom_gpu` KMD 在 DPU 初始化/原生模式切换时应用（当前持久化 144 Hz） |
| 触摸 | ✅ | NT36536E，UEFI SimpleInit 菜单可触控；EBS 时释放 GPI 给 Linux/Windows（acpi180） |
| 按键 | ✅ | 音量/电源键 SPMI 直读（菜单导航）；`mojito_keys` 在 Windows 侧提供音量 HID |
| GPU / ADSP / WCN | ✅ | **acpi230/HT4**：GPU ZAP（PAS ID 13，`qcom_gpu 27.1.2.8` `mojito_zap.c`）与 ADSP（`mojito_batt 0.9.2.4` `mojito_adsp.c`）均由 Windows 驱动经标准 PAS/PIL 加载认证，UEFI 不再调用 `MojitoGpuInit`/`MojitoAdspInit`；静态 `GPU0` 在 DSDT；PCIe0/WCN7861 上电十阶段 + 动态 `WCN0` SSDT（acpi192–201）保留 |
| ACPI 设备节点 | ✅ | `GPU0`（静态）、`UFS0`、`TCH0`、`KEY0`、`BTHU`、`MMU0`、`BAT0`、`UCSI`/`CON0`、`UUPC`/`URS0`/`USB0`/`UFN0` |
| 存储 | ✅ | UFS SMMU identity（acpi178）、GPT 读写；Windows 分区 GPT BIT1 对 Android 隐藏 |
| SimpleInit / 应用载荷 | ✅ | APPv1 载荷经 EMBEDv1 记录交接；SimpleInit 26.8 MB（RamLog 基址 `0xA8200000` 避开 ADSP carveout） |
| 升级与复制 | ⚠️ | 干净树可复现构建但非逐字节（编译时间/绝对路径影响哈希）；详见 [UEFI 复现说明](../repro/uefi/README.md) |

## Fedora 45（Linux 主线）

_详细证据见 [硬件能力矩阵](硬件能力矩阵.md)。最近整机验证在 acpi218
（2026-12-21），之后 acpi219–acpi221/cleanroom 未重新启动 Fedora 验证。_

| 功能 | 状态 | 说明 |
| --- | --- | --- |
| 显示 | ✅ | 3840×2560；30/60/90/120/144 Hz seamless 切换；10-bit；HDR/WCG（默认关闭，DPU 输出色彩 + QDCM） |
| GPU | ✅ | Adreno 830，freedreno / KWin；视频编解码 Iris（H.264/HEVC/VP9/AV1，V4L2，需 overlay + 自有固件；VA-API 未接） |
| 触屏 / 触控笔 | ✅ | 触摸四角标定、144Hz falling IRQ；触控笔需 `pen_scan=1`（已由 `mojito-pen-scan.service` + udev 规则持久化），压力/悬停/倾斜/距离可用；`ConditionUser=mojito` 防止 root SSH 触发 touch-init 的 120↔144 循环 |
| 音频 | ✅ | 六扬声器 + 麦克风（`snd_soc_aw88461` ×6；DSP speaker protection 未启用） |
| Wi‑Fi / 蓝牙 | ✅ | WCN7861（ath12k + BT）；6 GHz/速率未专项测 |
| 相机 | ⚠️ | libcamera/PipeWire 1592×1200 ABGR8888/软件 ISP；AE helper 已修；未标定 |
| 传感器 | ⚠️ | accel/方向、环境光、proximity 走 iio；gyro/计步由 `org.mojito.Sensors` D-Bus；无指南针；未标定 |
| 电源 / 电池 | ✅ / ⚠️ | `qcom-battmgr` 遥测、PD 快充、5% 步进充电阈值、睡眠 target 已 mask；USB-C/UCSI 输入功率不可读 |
| 熄屏 / 唤醒 | ✅ | 面板保持供电（`keep_panel_on=1`），DSI/DPU 断电上电 + 补发 `SET_DISPLAY_ON` |
| suspend / NPU / USB host | ❌ / ❌ / ❌ | s2idle 挂死、deep 不可行；CDSP disabled、无 Linux QNN；Fedora USB Host/OTG 实测不可用（用户接鼠标/手机均无充电、无数据；Type-C port0/xHCI 在位不代表可用）；USB-C DP alt 未验证 |
| RTC / 磁吸键盘 / SD | ❌ / ❓ / ➖ | PMIC RTC 对 AP 只读（NTP + fake-hwclock）；键盘未购置；microSD 无硬件 |
| 系统状态 | ✅ | 无振动（设备事实）；无蜂窝/GPS/NFC/指纹 |

## Windows 11 ARM64（WOA 线）

_2026-12-24 第三轮 cleanroom 26300 完成后所有目标 PnP 设备 `OK / CM_PROB_NONE`；2026-12-25 至 2026-12-31 持续更新驱动栈（当前版本见下表与各 README），2026-12-31 迁移到 **v3 GPU 栈**；2027-01-01 修复 Iris 视频硬解（v3 211 UMD/GL/Vulkan/D3D12 + `mojito_refresh_diag` unsigned 17,944 B `5f9e690b…` / 实机签名体 `c2018731…`）；**2027-01-02 攻坚 4**：`qcom_gpu 27.1.2.8`（`oem97.inf`，KMD `mojito_zap.c` 认证 ZAP）与 `mojito_batt 0.9.2.4`（`DriverBuild=0x0924`，Windows 加载 ADSP），UEFI 当前 acpi232（HT4 acpi230 + KEY0 `_CRS`），设备当前显示 3840×2560@144（`RefreshRate/BaseRefreshRate=144/144`，重启/S0ix 后保持），背光 `Raw=509`、亮度 40。详细流程与版本见 [cleanroom 文档](../repro/woa/cleanroom-26300/README.md)、[acpi230 阶段说明](../repro/uefi/stages/woa-acpi230-ht4-win-ownership.md) 与 [审计](审计-2026-12-31-可复现性.md)。_

| 功能 | 当前状态 | 说明 |
| --- | --- | --- |
| 系统版本 | ✅ | Windows 11 专业版 `10.0.26300` ARM64（UBR 10253），cleanroom 来源仅官方 ISO 26300.9457；账户 `mojito` |
| 显示 / GPU | ✅（30–144Hz，v3 栈；视频硬解已修复） | **2027-01-02 攻坚 4 当前：** Erhai 源码 v3 KMD `qcom_gpu` **`27.1.2.8`**（`oem97.inf`，signed sys `0a6f6110…`、inf `56a43e0d…`、unsigned `5fceda18…`；新增 `mojito_zap.c` 在 KMD 内完成 GPU ZAP PAS/PIL，`ErhaiGpuZapDiag` Stage=7 Status=0 Retries=1 Cpu=7；本机原厂 `vpu35_4v.mbn` `58202226…`；旧 26.12.31.6/`oem86.inf` sys `1ca9cb8b…`、inf `8f6cf76a…` 保留回滚）+ 官方 v3 211 UMD/GL/Vulkan/D3D12（`a830_umd_arm64` `96f7748c…`、`a830_gl_arm64` `03461a06…`、`vulkan_freedreno` `d0f3bbfc…`、`a830_d3d12umd_arm64` `82fd86cf…`）；3840×2560 原生 30/60/90/120/144（作者机实测 `ChangeDisplaySettingsExW` 30→120→90→30→144 全 rc=0，硬件 DSI/PLL/INTF 逐档一致；`test_native_refresh.ps1`/`verify_v3_gpu.ps1`）；**2027-01-01 修复 Iris 视频硬解**（SMC STD_CALL + 原厂 VPU 固件，详见 [`repro/woa/gpu/v3/README.md`](../repro/woa/gpu/v3/README.md) §1.2）：本地 H.264/AAC 与 HEVC/AAC 在 Windows 媒体播放器画面正常，Edge 硬件加速本地 H.264 正常，UMD diag 60 帧 `Iris HW Frame … OK`（约 3 ms/帧）。D3D11 `gpubench` 27.41 ms≈36.47 fps、D3D12CreateDevice 12_0 hr=0、Vulkan `vkCreateInstance` rc=0 枚举 1 设备；DWM 启动后 0 崩溃、内存平稳；FurMark 2.11 1080p：OpenGL/Zink 31 fps vs **Vulkan 34 fps**，毒蘑菇 WebGL 轻/中/变态 62/9/0.44 fps（ANGLE 重负载偏慢；满载温度 106–121°C 热降频 900–1050 MHz）；真实游戏/3DMark 未测。`dwmredir.dll` `e1c06362…` 的 0xc00000fd 栈溢出修复保持不变。**旧 137 栈**（`qcom_gpu` 26.12.4.137 144v14+idle-timer、`mojito_refresh` hook-only 18,456 B `4e92988d…`）保留为回滚；v3 详见 [`repro/woa/gpu/v3/README.md`](../repro/woa/gpu/v3/README.md) |
| 功耗 / timer | ✅（v3 KMD 源码已去除 0.5 ms） | v3 KMD 源码 `display-power.c`/`miniport.c` 将 `ExSetTimerResolution(5000,TRUE)` 改为 `TimerResActual=0`，无 0.5 ms timer 请求（`NtQueryTimerResolution` 15.625 ms 级别）；旧 137 栈用 `patch_qcom_gpu_idle_timer.py` 达成同效果（`6e842104…` 签名体，历史）。实际拔电续航与 `qcom_wlan` TWT 仍待测 |
| 内存 / GPU 固定占用 | ✅ 历史 137 栈记录；v3 见备注 | **旧 137：** 2026-12-22 `a830_umd_arm64.dll` descriptor pool 8192→512 sets + slab 32→8 MiB（`patch_a830_umd_memory.py`）曾把空 D3D11 固定占用从 216 降到 ~27 MiB；**v3：** 使用官方 v3 211 UMD（未打旧 137 内存补丁），D3D11/D3D12/Vulkan 均正常、DWM 内存平稳（启动后 commit ~5.3 GB，应用全开时 ~9 GB 属正常）；WebGL 毒蘑菇 变态 3206×1800 实测 GPU 99–100%、GPU 温度峰值 ~114–121°C（FurMark）与 93°C（毒蘑菇中等），无 TDR/WHEA/DWM 崩溃；真实游戏/3DMark 未测 |
| 刷新率切换 | ✅（v3 原生 + 状态/笔时序变体） | **v3 当前：** `mojito_refresh_diag.c` 构建的 unsigned 17,944 B `5f9e690b…`（实机签名体 `c2018731…`）替代 137 hook 驱动，提供 `\\.\MjtRefresh` 状态/笔 `CMD_APPLY`，并通过 `Reserved[0]` bit0 `MJTR_CAP_NATIVE_MODES` 让 `MojitoRefreshApply` 走原生 `ChangeDisplaySettingsExW`（不再只改硬件导致 OS/硬件不一致）；144 持久化启动模式、其他档 flags=0；实测原生 30/60/90/120/144 全通过、重启后 helper 从启动 144 对齐保存档、`Mojito 控制中心` 原生直调与 `ModeSwitchSeq`/`PenWant`/`PenArm` 笔优先逻辑全保留；**2027-01-02** `MojitoRefreshApply.exe` 20,480 B `7c74b276…`（源 `refresh_apply.c`）增加首次启动 60Hz 保护并优先通过 `\\.\MojitoTouch` 与 `\\.\MojitoPen` IOCTL 读取/控制触摸与笔遥测、旧注册表回退；实机 helper 重启后 `ControlQueries`/`ControlSetPen`/pen `ControlQueries` 增长，144 Hz 与 `BaseRefreshRate=144` 保持，触摸 `FrameBad=0`/`FwRecoveryCount=0`（旧 `633add74…`/`8994a2aa…` 保留历史记录）。**历史 137 栈：** native hook-only `mojito_refresh` 18,456 B `4e92988d…`（setter 钩子 `0x2a0d8` 同步 `ctx+0x924`，修复 26300 `ChangeDisplaySettingsEx` 0xC01E0005；2026-12-30 实测 120→144）。旧 hook 驱动不兼容 v3 KMD，仅用于 137/cleanroom 回滚；细节见 [`repro/woa/refresh/README.md`](../repro/woa/refresh/README.md) §6 与 [`repro/woa/gpu/v3/README.md`](../repro/woa/gpu/v3/README.md) |
| 背光 | ✅ | `mojito_bl` Running/System，KTZ8869A/B `PrimaryOk=1`/`SecondaryOk=1`、`Code/Raw` 正常；2026-12-30 共享 i2c11 信号量+懒创建修复（12,304 B `82d9bffd…`，PASSIVE 重试线程 + `SemValid=1`；`mojito_pen` `OBJ_OPENIF` 修复后原生切换错误计数不增长）解决与 `mojito_pen` 并发导致的副 KTZ8869 亮度不一致/屏幕上下渐变，重启后视觉正常、模式切换不再增长 I2C 错误；通过 Windows WMI 亮度接口调节 |
| 触摸 / 按键 / 手写笔 | ✅ | `mojito_touch` **1.3.30.3**（GPIO162 IRQ，TB522FU 110 字节报告，HID 触摸 + Report ID 4 手写笔；2026-12-30 增加 `PenWant`/`PenArm`/`WorkerSeq` 笔引擎门控：120Hz 规范化重使能、144Hz 启动/切换关笔防 FD/FE WDT，修复 1.3.25–1.3.27 的 WDT 与首次拿笔失效；`MojitoPen` 增加 `HidActivity` 快速触发；`MojitoRefreshApply` 笔优先自动 120Hz，`BaseRefreshRate` 保存真实档位）；**2027-01-02 标准化第 1 项：** `mojito_touch 1.3.30.x` 增加 `\\.\MojitoTouch` KMDF 控制设备 IOCTL（`QUERY`/`BUMP_MODE`/`SET_PEN`，共享头 `repro/woa/include/mojito_touch_api.h`）；`MojitoRefreshApply 7c74b276…` 优先 touch/pen IOCTL、注册表兼容回退，worker 继续镜像状态并采纳旧写入；控制中心源码 `BumpModeSwitch` 改为 IOCTL 优先，WinUI 二进制待 Windows 重建；Linux `make_cat.py` catalog 被拒 `0xE000024B`，`build.sh` 支持 Windows `New-FileCatalog` 产物重签；`install_all.ps1` 更新 touch 前停止 helper 避免控制句柄导致“需要重启”。**2027-01-02 触摸驱动 1.3.30.3**（`oem20.inf`，`mojito_touch.sys` 307,736 B `274e9312…`，INF `3e17b152…`）：1.3.30.0 实机 query/bump/setpen、helper IOCTL 轮询、`Phase=touch-parsed`/`FrameBad=0`/`FwRecoveryCount=0` 通过；1.3.30.1 重启后 `PenArmAck=3`、`ControlDeviceStatus=0`、`ControlApiVersion=1`；`WdfDeviceCreateDeviceInterface` 在控制设备上返回 `0xC0000010`，1.3.30.3 移除该调用/GUID 并删除旧 `ControlInterfaceStatus`，已重启实测 `oem20.inf` 加载、`ControlInterfaceStatus` 删除、`Phase=frames-valid`/`FrameBad=0`/`FwRecoveryCount=0`/`PenArmAck=3`。**历史 1.3.29.2**（`oem16.inf`，`mojito_touch.sys` 303,128 B `3178a906…`，INF `b7d4681f…`）：D0Entry VHF/线程失败清理 + 消费 ACPI TCH0 `_CRS`（`CrsCount=2`/`CrsMode=1`），PnP 重启实测通过（`Phase=frames-valid`、`FrameBad=0`、`FwRecoveryCount=0`）；`mojito_keys` **1.0.1.0**（`oem15.inf`，29,720 B `df52987e…`）：消费 ACPI KEY0 `_CRS` 三个 SPMI 窗口（`CrsCount=3`/`CrsMode=7`，旧固件 fallback），PnP 重启通过；**历史 2026-12-31 1.3.29.0**（`oem69.inf`，`mojito_touch.sys` 302,616 B `3f680faf…`）：原生刷新切档（`ChangeDisplaySettingsExW`）时通过控制中心/助手写 `ModeSwitchSeq` + 200 tick hold 抑制 FD/FE WDT 误判、阈值 10→40（控制中心 2026-12-31 起原生直调并自行递增，助手检测 OS 变化再递增一次）；2026-12-29 增加笔报告 `PenBattery`（point_data[78]，实机读 100%）、`PenAuxByte` 校验和、`PenId*`（当前笔返回占位 VID/PID=FFFF，未识别）、压力/倾斜/笔身传感 `PenByte77/PenTouchInfo` 遥测，worker 启动清零 Status；格式 `0x02`（笔尾/橡皮）映射为 HID `Invert`（bit4），`PenTailFrames/Reports` 计数，**用户实测笔尾可作橡皮擦**；`Mojito 控制中心` 新增手写笔页与概览卡片（电量/笔尖/笔尾帧、最近压力倾斜、笔身传感、120Hz/144Hz 一键切换，去掉错误的“侧键”文案）；原装笔无实体侧键，笔身滑动/捏合与笔尾点击/手压在 2026-12-30 完成接入：nxbt 0.2.1 手写笔 BLE shim 完成配对（HID mouse+consumer control 正常、PnP 电量 100%，重启后 401 唤醒自动回连）；`MojitoPen` 助手读取 HID Report ID 2（`0x0601` 双击、`0x0613/0x0612` 上/下滑（PageUp/PageDown）、`0x0619/0x0620` 捏压、`0x0623/0x0624` 笔尾），自动向 FE41 发 `08 05`+`08 06 3F` 使能并写入 `Services\mojito_pen\Status`，控制中心手写笔页新增触膜手势卡片、计数与动作映射下拉框（双击/上滑/下滑/捏压/笔尾，立即写入 Parameters 生效）；常驻 `mojito_pen` 驱动已接入 CPS8601（i2c11 @0x41）+ OCH1909 Hall（@0x0c），仅在磁吸时供电，读取 Qi `0x85/0x84` 包并写 `Present/Docked/Charging/Soc/ChargeState`，控制中心磁吸充电卡片实测显示“磁吸就位：是 · 充电：是 · 笔身电量 97%”；i2c11 命名信号量 `MojitoI2c11` 已在 `mojito_pen` 与 `mojito_bl` 中生效（2026-12-30 `mojito_bl` 首次 `BusLock` 懒创建 + PASSIVE 重试线程，12,304 B `82d9bffd…`；`mojito_pen` 改用 `OBJ_OPENIF` 打开已存在信号量并暴露 `SemValid=1`，原生切换后错误计数不增长）；2026-12-25 修复触摸 `ContactCount=out`（含 TipSwitch=0 释放记录）与真实 ScanTime，用户实测触摸正常；2ms/4ms IRQ 轮询会诱发固件 WDT，已回退 8ms；120Hz 硬件时序下手写笔可用，**144Hz 不支持（OEM 全局手写笔模式强制 120Hz；TDDI 限制）**，90/60/30 暂未支持、短期不跟进，侧键未做；`mojito_keys` 音量键；电源键 `PowerEnable=1`（动作设为关闭显示器）：短按熄屏/亮屏，**长按 5 秒 Win+X 打开电源菜单**（2026-12-24 实机验证，`Status\LongPress` 计数） |
| USB 设备直连 / host | ✅ Host（实机扩展坞） | `MojitoLink`（`1209:8752`）提供 SYSTEM shell 与分块文件读写；当前源码/构建 `mojito_link.exe` `0733752f…`（28,672 B，2027-01-02；已重启加载实测，日志 `host configured`）：function 模式手动角色；启动接口缺失时有界 URS 重启分支（≤2 次），新增 `host configured` / `host has not configured interface after 10s; waiting` 日志；`exec` 15 s 上限 + Job Object 杀进程树（超时 16 s 返回 `0xEE000003`）；主机 `mojitolink.py --wait 180` 对半枚举重试 `set_configuration`（Windows 启动早期 `1209:8752` 先枚举、MojitoLink 服务后 activate，Linux 只自动发一次 SET_CONFIGURATION，失败不会自动重试；不要看到枚举就重启）；2026-12-25 起为**手动角色**：服务启动读 `RoleSwitchMode`，2=function（PC link）/1=host（外设模式，服务空闲），不再自动切换、不在运行时调用 `pnputil /restart-device`；历史 28,672 B `6404275e…` 启动自动恢复版已替换；**Mojito 控制中心 → USB 连接** 写 flag 并重启设备切换（同模式可重启重新初始化）。**2026-12-31 USB-C 扩展坞 Host 验证**：xHCI + `USB2.1 Hub`（`VID_35D6&PID_2510`）+ `USB3.2 Hub`（`VID_35D6&PID_3510`）+ ASUS 鼠标（`VID_0B05&PID_1C0C`）+ Kingston 金士顿 U 盘（`VID_0951&PID_1666`，Ventoy，USB3.2 Hub/SuperSpeed）+ vivo X300（`VID_2D95&PID_6013`，MTP+ADB）+ 扩展坞 PD 充电（`AC=True Chg=True`）全部通过；**USB 选择性暂停 AC/DC 必须为 0**（否则空载 USB2.1 Hub 枚举约 12 s 后被 Kernel-PnP 删除、USB2 鼠标失效；`configure_cleanroom.ps1` 已自动配置，`check_cleanroom.ps1` 输出 `USB_SelectiveSuspend`）；扩展坞 USB3.2 需要正确 USB-C 插头方向（另一面仅枚举 USB2.1 Hub）。已知：重启后偶尔 link 不枚举，可在设备管理器重启 `Synopsys USB 3.0 Dual-Role Controller` 或用控制中心重启；禁止 `pnputil /disable-device`（见 link README §8） |
| 蓝牙 | ✅ 驱动/协议栈/8M + 手写笔配对（2026-12-30） | `nxbt` **0.2.1**（手写笔 `PenShim=1`，地址仅注册表 `PenLo/PenHi`）：完整 WCN7861 Peripheral 初始化 + 8 Mbaud 无 pacing；`Phase=transport`、`BaudActive=8000000`、`PatchSegs=1043`、`NvmSegs=59`、启动 `PhaseMs≈3.3–3.6 s`。Lenovo Tab Pen Pro 2 已配对，Windows 创建 `Bluetooth LE GATT compliant HID device` + HID mouse/consumer，PnP 电量正常，重启后 Qi 401 唤醒自动回连；`PenShim=1` 期间其他 BLE 外设不可被扫描发现（传统蓝牙不受影响）。详见 `repro/woa/wcn/README.md` §4.6 与 `repro/woa/stylus/README.md` |
| Wi‑Fi | ✅ 开源驱动掉线根因修复 | 当前默认开源 `qcom_wlan` **26.12.19.37**（AnyLaySys 源码；当前 `oem89.inf`，历史 19.34 `oem82.inf`、19.29 `oem77.inf`）修复 RadioCap 双频选择、WPA3‑SAE/PMF；19.11–19.34 曾固定 1 ms RX 轮询，19.37 起改为 ACPI 中断事件驱动；修复 WPA3‑SAE/PMF 下 RX ADDBA/A‑MPDU（Block Ack Policy 位误判、action frame 8 字节 CCMP MIC 未剥离），以及主路由 HE AP 的 ADDBA Extension element（EID 159）被误拒；同时按 Linux ath12k 修正 HE160 中心频率与 `WMI_VDEV_START_LDPC_RX_ENABLED`。实机链路 5 GHz 160 MHz 2x2 HE、2.4 Gbps；主路由 实测清华镜像下载 ~30 MB/s（同位置主机 29.8 MB/s）、上传 23.6 MB/s，`BaActiveTid=3/Window=256`；手机 5 GHz 80 MHz 热点 100 MB 单流 135 Mbps (16.9 MB/s)、4 流 346.6 Mbps (43.3 MB/s)。19.10 自适应轮询与 19.12 busy-poll 已废弃/撤销；保留 setup/join 期 `WcnDiag` 诊断（周期性计数器约 1 s 刷新）。旧 Erhai 闭源驱动曾出现“驱动断开→无可见 AP/关联失败 RSSI 255”，保留 WlanSvc 抑制标志、`NoWdiRoamForLimitDetection=1`、`NoWdiRoamForGatewayUnreachable=1`、电源策略与 `MojitoWiFiWatch`。**2026-12-31 间歇掉线根因修复**：`REO2SW0`（ring 0）异常目的环从未被驱动消费，累计 127/128 项填满后固件 RX 数据面停摆（RX 冻结而主机缓冲 4095/4095、队列/Stage8 均正常），3 s 不可达看门狗断链后 teardown 卡 `ReoPending` 15 s 进入 Fatal 需重启；19.27 在 `WcnStage7DpPoll` 消费 ring 0，19.28/19.29 进一步解析异常 LINK_DESC 回收 MSDU 缓冲并经 WBM SW release ring 121 归还 link descriptor；19.27 连续 30 MB/s 下载验证 **68.3 GB 无掉线**（此前 2.9/17.3 GB 必掉）；19.25 另含运行期扫描失败 200 ms 自恢复；19.29 最终版 `oem77.inf` 已安装并完成约 66.7 GB 下载无掉线；**2027-01-01 19.30–19.34 有界停止修复**：worker 3 s 等待、`StopAbandoned` 跳过 Stage8/MHI/TDLS 与 ReleaseHardware 清理、D0Entry `STATUS_DEVICE_BUSY` 防护、CE/MHI/DP/Stage6/7/8/TDLS Stop 早退；`Diag` 加 `D0ExitStage/StopWait/StopAbandoned/ReleaseSkipped/RelStage/St7Stage/DpStage/S8Cln/PrepStage/D0EntStage`。19.32→19.33→19.34 连续在线 `/install` 与多轮 `restart-device` 实测 `RC=0`（4–15 s），WLAN 自动重连 `Up 2.4 Gbps`，终态标记全部完成（`D0ExitStage=5 StopWait=0 RelStage=5 St7Stage=7 DpStage=7 S8Cln=4 PrepStage=2 D0EntStage=3`）；19.30→19.31 首次测试曾挂（仅旧标记 `D0ExitStage=5`），后续全标记回归未复现；**2027-01-01 深夜 19.35–19.37 配合 acpi229 接入 WCN0 ACPI 中断（GSIV 173）**：`IntVector=2048`、`UseInterrupt=1`、ISR/DPC 唤醒 worker（未关联 10 ms watchdog / `JoinAuthorized=1` 后 1000 ms 兜底，不再 1 ms 连续轮询），`IrqCount/DpcCount` 增长、`IsrSpurious=0`，WLAN Up 2.4 Gbps、网关 ping 1–3 ms |
| 电池 / 充电 | ✅ | **`mojito_batt` 0.9.2.4（`DriverBuild=0x0924`，2027-01-02 HT4/HT3）**：当前构建 `mojito_batt.sys` 71,704 B `002e3682…`，INF `3fbb080d…`（历史 69,656 B `92fca85e…`）；新增 UCSI 超时/Ask 失败处理/GLINK 诊断字段（`DiagRxAvail/DiagLastCmd/DiagPumpErr` 等）与 STOP/REMOVE 挂起 FastRPC IRP 清理 `CancelFrpcPending()`；新增 `mojito_adsp.c/.h/.S` 在 Windows `StartDevice` 内加载并认证本机原厂 ADSP 68 文件（DTB PAS `0x24`/0x9ED80000 + Main PAS `1`/0x9EE00000；绑核 SMC、清零 metadata，`AdspLoadStatus=0`、`AdspLoadDiag` Stage=7、DTB Retries=1、Main Retries≈89）；0.9.2.2 将加载放入 worker 线程曾致 0xD1，已回退到 `StartDevice`；电池遥测/充电阈值/物理停充行为延续 0.9.1.0（DesignedCapacity 用属性16、FullChargedCapacity 固定本次启动 `ReportFullUah`，SOC≥98% 学习 `LearnedFullUah`；`ChargeLimitActive/EffStart/EffEnd` 诊断；80/75↔关闭 Ack递增/Fails=0/LastOk=1，物理限流 12400000uA）。历史：`mojito_batt` 0.9.0.9（`DriverBuild=0x0909`；0.9.0.8 解决传感器传输，0.9.0.9 移除开机伪拔插/通知脉冲；现网暂存 `mojito_batt_099.sys`，PnP 元数据仍显示旧 `oem7.inf`/0.9.0.8）+ `BAT0`；PD 快充遥测修复（`Charging=True`、约 32–37 W）、充电阈值 0.8.4–0.8.7 完整停充/恢复周期通过（`BATT_CHG_CTRL_LIM` prop10=0 物理停充，12.4 A 恢复，最终 80/75）；0.8.6 增加启动期通知加固；**0.8.7 将 BatteryClassInitializeDevice 提前到 StartDevice（占位注册）修复启动早期被电源管理器标记 Abandoned 的竞态**（2026-12-23 实测重启后 `ValidBatteryCount=1/AbandonedBatteryCount=0`、`AC=1 Flag=8 Pct=52`、`Win32_Battery 53%`，任务栏电池显示恢复）；**Mojito 控制中心** 电池与充电页（WinUI 3）写入 `ChargeLimitEnable/Start/End` 并显示 ADSP 回读；旧 `充电阈值` 快捷方式已清理 |
| USB-C / PD | ✅（诊断字段有已知限制） | `mojito_ucsi` 0.3.2.0（UcmCx 轮询客户端，每秒 `GET_CONNECTOR_STATUS`，无 UcmCx attach/detach；当前构建 `2cc371c5…` 23,064 B：超时/重试有界、支持 Stop，`SetDataRole`/`SetPowerRole` 改为返回 `STATUS_NOT_SUPPORTED` 不再假报成功；实机 `oem21.inf` 更新后 `Polls` 增长/`Fails=0`/`Connected=1`/`PowerMode=3`/`UcsiOps` 增长）+ `mojito_batt` 0.9.2.4 UCSI bridge（0.9.0.9 起）；2026-12-31 复测：扩展坞 PD 充电器接入时 ADSP PPM 返回 `Connected=0/StatusRaw=0`（同时 USB 数据/PD 充电正常，拔掉 PD 充电器立即恢复 `Connected=1/StatusRaw=0x403d0000/PowerMode=5/PowerDirection=1/PartnerType=2/Partner=1`；PC function 模式正常 `Connected=1/StatusRaw=0x202b0040/PowerMode=3/PowerDirection=0/PartnerType=1`），已确认非驱动解析/初始化问题，详见 [usbc README](../repro/woa/usbc/README.md) 已知限制与 [link README](../repro/woa/link/README.md) §7 |
| 电源模式 | ✅ | `mojito_pwr` Running/Auto，`SetErrors=0`；原生设置页 Power Mode 三档可用；2027-01-02 新构建 `b5b223e7…` 24,600 B（`EqGuid` 逐字段比较，避免 DISPATCH 回调调用 `RtlCompareMemory`），live stop/start 通过 |
| 音频 | ✅ 驱动就绪 | `mojito_audio` 1.1.0.6 + `mojito_batt` 0.9.2.4（音频桥不变）；扬声器与麦克风端点已枚举（`AudStage=11`、`AudAmpMask=63`）；**cleanroom 当次未做播放/录音测试** |
| 相机 | ✅ 前后摄可用 | 后摄 `mojito_cam` 1.0.0.3（`ROOT\CAMERA\0000`）；前摄 `mojito_cam_front` 1.0.6.0（`Root\MojitoCamFront`，SC820ACS）；2026-12-23 在 cleanroom 26300 实测 Camera 应用预览/拍照/前后摄切换正常；前摄色彩已可用但为固定 WB/gamma，与手机相机有差距；**2027-01-02 v3 复测：视频录制已恢复**（`qcom_gpu 27.1.2.8`；后摄/前摄 H264、HEVC、H264+AAC 均生成有效 MP4，不再报 `0xC00D6D76`/0x80070032 或 0 字节；本次样片画面接近纯色/暗场，需明亮场景人工确认内容；脚本 `repro/woa/camera-win/tools/mcarec_video_test.ps1`） |
| 传感器 | ✅ | 加速度计/陀螺仪/环境光/近接（ToF）：`mojito_batt` 0.9.2.4 ADSP GLINK IPCRTR+FastRPC 传输 + `mojito_sensors_live.exe` 开机任务（QRTR `RESUME_TX` 流控修复，记录连续更新；2026-12-30 增加 SSC `proximity` 消息 769，distance cm 写入 record 4）+ VHF HID 驱动 `mojito_sensors` 1.0.0.8（`oem68.inf`，`Root\MojitoSensors`）；Windows 识别为 HID Ambient Light / 3D Gyrometer / 3D Accelerometer / Human Proximity Sensor，派生的 Simple Device Orientation Sensor 自动旋转正常；2026-12-30 WinRT `ProximitySensor.FromId()` 实测 `IsDetected=False DistanceInMillimeters=50`（raw 5 cm），ALS/gyro/accel 读数正常；ALS 色温固定 6500K；**2027-01-02 cleanroom 修复**：全量配置 `qcom_sensors.exe` `674b49a1…` 会加载本机不存在的 `och1909`/`lps22df` 等配置使 ADSP sensor PD 冻结（连带电池/UCSI 状态冻结）；改用最小配置 `f6c0b2b1…`（7 个 JSON）并清理 `C:\ProgramData\Qualcomm\Sensors` 后，5 个传感器设备全部 OK、WinRT accel/light 读数正常。 |
| 网络/远程管理 | ✅ | `WlanSvc` Automatic、定位权限 Allow；`MojitoLink` 认证证书为自签测试证书，系统开启 testsigning |
| Android 共存 | ✅ 结构保持 | A 方案参考布局：GPT 19/21 BIT1 + `PartitionDxe` 放行；cleanroom 重排 GPT/格式化 21 号分区未动 Android 分区，acpi221 后未重测 Android；B 方案当前仅 1–15 平台分区 + Windows（无 Android 用户数据） |
| Fedora 共存 | ✅ 结构保持 | A 方案参考布局：17 root、18 ESP 的 Fedora UKI 与 `/FW` 保留；B 方案当前无 Fedora root；cleanroom 后未启动 Fedora 复测 |

## 2027-01-02 攻坚 3 / cleanroom 回归修复同步

- **Cleanroom 回归**：
  - `stage_external.sh --sensors-exe` 误传全量配置 `qcom_sensors.exe`（`674b49a1…`）导致 ADSP sensor PD 冻结、电池/UCSI 状态冻结；已换回最小配置 `f6c0b2b1…`（7 个配置），并清理 `C:\ProgramData\Qualcomm\Sensors` 旧全量配置（备份 `Sensors_full_bak_20270102`）；5 个传感器设备与 WinRT accel/light 恢复。
  - 防呆：`stage_external.sh` 拒绝已知全量哈希 `674b49a1…`/`3d04025b…` 并扫描嵌入 `och1909` 字符串（`ALLOW_FULL_QCOM_SENSORS=1` 可覆盖）；BT 固件五文件校验原厂 076 哈希（`ALLOW_ANY_BT_FW=1` 可覆盖）；`install_all.ps1 -Phase Stage` 在重启前把旧 `ProgramData\Qualcomm\Sensors` 改名；`check_cleanroom.ps1` 输出 `qcom_sensors` 配置 MINIMAL/FULL、`json.lst` 条目数、QcomSensors/MojitoSensorsLive 状态、`BattAskFails`/`DiagRxAvail`。
  - `prepare_cleanroom_media.sh` 修复 7-Zip ≥26.02 把 WIM 解到 `sources/sources/` 的路径差异；DWM 26300 `dwmredir.dll` `848977ea…` 变体支持与 `MoveFileEx` 两段替换已实机验证；控制中心 WinUI 发布输出恢复并随 deploy 树提供（Linux 不能构建 WinUI，仍需 Windows `dotnet publish` + `CONTROL_CENTER_OUT`）。
  - Link：设备侧日志显示近期每次启动 `MojitoLink` 都走到 `interface found → activated`；`1209:8752` 在 Windows 启动早期枚举而服务稍后 activate，Linux 只自动发一次 `SET_CONFIGURATION`，失败后不重试导致“无提示窗口/半枚举”。主机端应使用 `mojitolink.py --wait 180 ping`；新 `mojito_link.exe` `0733752f…` 增加 `host configured` / `host has not configured interface after 10s; waiting` 日志（已重启加载实测）。
- **HT3 进展**：
  - ACPI KEY0 `_CRS`（acpi232）已实机验证；`mojito_pwr` `40fd5613…`（PowerSetting 回调 IRQL 修复 + 失败清理）与 `mojito_pen` `8ec9c3c6…`（DriverEntry 失败清理，历史；当前 `1b5917ea…` 含 `\\.\MojitoPen` IOCTL 与关机清理）已部署；在线 stop/start 通过。
  - `mojito_touch` 1.3.29.1 `638e4de4…`（D0Entry 失败清理）已部署，PnP 重启通过；`mojito_ucsi` `a3198de8…` PnP 重启通过；`nxbt` PnP 重启通过（子设备短暂 phantom 后恢复）；`mojito_refresh` 服务 stop/start 通过且 144Hz 保持。
  - `mojito_batt` `002e3682…` 已加载：含 UCSI 超时阻塞修复、Ask 失败不退出、GLINK 诊断字段、STOP/REMOVE `CancelFrpcPending()`；`mojito_bl`/`mojito_batt` 在线 REMOVE 不做（背光/电池风险），仅代码审计 + 重启验证。
  - 仍开放：Driver Verifier `/flags 0x2` 对 `mojito_pwr` 仍卡徽标（2027-01-02 22:51:37 失败启动 Ntbtlog 显示 `mojito_pwr.sys` 已加载、停在 `mojito_pen.sys` 后，无 dump/Verifier stop；已 EDL 离线清除 Verifier 恢复；待加启动阶段标记定位）；启动卡徽标/热重启挂起族；`mojito_batt`/`mojito_bl` 在线 REMOVE 残余风险。
- **HT2 预做**：`MojitoRefreshApply` `8994a2aa…`（当前 `7c74b276…`）修复首次启动 60Hz 覆盖 `BaseRefreshRate`（实测强制 60Hz 后 helper 恢复 144 且 Base 保持 144）；已构建 `--fw-copy` GPU 干净安装包（`gpu_v3_fwcopy/gpu_v3_pkg.zip` `f05d313b…`，INF `6ef9697d…` 含 `Firmware.Files=12,qcom-gpu`）；全新 cleanroom 重跑、KMD/UMD 严格配套、DWC3/Hibernate 仍待 HT2。

## 待完善 / 挂起


- **Windows 睡眠/休眠**：短按电源键熄屏、长按 5 秒打开 Win+X 电源菜单已实机验证。**S0 Modern Standby 已实机验证基本链路**（2026-12-31：Idle Timeout 进入 506 → 电源键退出 507；**2027-01-02 HT4 栈复测**：用户短按电源，Event 506 `11:03:51` → 507 `11:04:33` 约 42 s，唤醒后 `qcom_gpu 27.1.2.8` PnP OK、GPU ZAP Stage 7、`mojito_batt 0.9.2.4` `AdspLoadStatus=0`、3840×2560@144、电池/设备/`mojito-link` 正常；原始日志仅存作者私有记录）。**未完成/已知限制**：Task Scheduler `WakeToRun` 自动唤醒定时器未注册生效（`powercfg /waketimers` 空，需手动按电源键）；**Hibernate/S4 未实现**：GPU/ADSP/显示驱动没有 S4 resume 重新初始化路径，2027-01-02 曾创建 6.3 GB `hiberfil.sys` 但未执行休眠测试并已 `powercfg /h off` 关闭（`HibernateEnabled=0`），`SetSuspendState` 不要用于测 Modern Standby。DWC3 仍由 UEFI 保留设备状态交接：seq=231 / FD `0030733b…` 曾在 `PrepareBoot` 调用 `PianoDwc3ServiceStop(EFI_SUCCESS)` 干净 halt，Windows 能进入桌面但 inbox `urssynopsys`/`ufxsynopsys` 不会重新初始化被 halt 的控制器，`1209:8752` link 始终不建立；已回退 seq=230（`c2f1a97e…`），完整迁移需要 Windows 侧 DWC3/PHY 驱动或更轻 handoff。
- **Windows UCSI 状态字段**：扩展坞 PD 充电器接入时 ADSP PPM 返回 `Connected=0/StatusRaw=0`，拔掉 PD 恢复；USB/充电/MojitoLink 手动角色不受影响，属 PPM 固件上报限制（2026-12-31 排查，详见 [usbc README](../repro/woa/usbc/README.md)）。
- **Windows 蓝牙键鼠/耳机配对与输入**：高速波特率与 WCN7861 Peripheral 初始化已修复（当前 `nxbt` 0.2.1，手写笔 `PenShim` 已配对）；其他键鼠/耳机配对仍未实测。
- **Windows 启动卡徽标/转圈与重启后 link 半枚举**：仍未解决（2026-12-23
  照片、2026-12-31 14:02/19:25 等）；已部署 `MojitoBootWatch`（SYSTEM
  AtStartup，采集到 `C:\ProgramData\MojitoDiag\boot\boots\`）并启用
  `bcdedit /set {current} bootlog Yes`（BCD 备份
  `C:\ProgramData\MojitoDiag\boot\bcd_backup_20270101-205142.bcd`）。**2027-01-02 link 时序定位**：设备日志显示近期启动 `MojitoLink` 均 `interface found → activated`，但 `1209:8752` 在 Windows 启动早期就枚举、服务稍后 activate；Linux 只自动发一次 `SET_CONFIGURATION`，失败后不重试（`Other error`/半枚举、无主机提示窗口），需主机 `--wait 180` 重试；新 `mojito_link.exe` `0733752f…` 增加主机 configure 超时日志（已重启加载实测）。真正卡徽标（Windows 未起、USB 完全不枚举）仍需下次复现走 EDL 抓 `Ntbtlog.txt`。
- **Fast Startup / 过夜耗电**：本机必须保持 `HiberbootEnabled=0`（已写入设备
  与 `configure_cleanroom.ps1`）；假关机根因已确认并修复（日志完整 + 电源键
  可开机），2027-01-02 用户实测点关机过夜后电量与关机前基本一致，差值很小
  （用户判断可能为开关机开销；未记录具体百分比）。
- **Windows Wi‑Fi**：开源 `qcom_wlan 26.12.19.37`（`oem89.inf`）已修复
  `REO2SW0` ring 0 长时间下载掉线（19.27–19.29，实测 68.3 GB / 66.7 GB
  无掉线）、19.30–19.34 有界 Stop/D0Exit/ReleaseHardware（在线更新/重启
  `RC=0`）及 19.35–19.37 ACPI WCN0 中断事件驱动（acpi229 GSIV 173，
  `UseInterrupt=1`/`JoinAuthorized=1`/`IsrSpurious=0`，WLAN Up 2.4 Gbps，
  网关 ping 1–3 ms；未关联 10 ms / 已授权 1000 ms 兜底，已去掉 1 ms 连续
  轮询）。TWT 未启用、完整拔电续航未测；19.37 长时 soak/重连压测待做。详见
  [`repro/woa/wcn/qcom-wlan/README.md`](../repro/woa/wcn/qcom-wlan/README.md)。
- **Windows 相机视频录制**：**2027-01-02 复测通过**（`qcom_gpu 27.1.2.8`）：后摄/前摄 MediaCapture 均能生成有效 H264/HEVC/H264+AAC MP4（不再报 `0xC00D6D76`/`0x80070032` 或 0 字节）；本次样片画面接近纯色/暗场，需在明亮场景人工确认画面内容。脚本 `repro/woa/camera-win/tools/mcarec_video_test.ps1`，历史 pre-v3 失败记录见 camera-win README §7。
- **手写笔与刷新率**：Windows 原生刷新率切换已于 2026-12-30 修复（旧 137 hook）并在 2026-12-31 v3 栈上以 `mojito_refresh_diag` 重新验证（见上表、`repro/woa/refresh/README.md` §6 与 `repro/woa/gpu/v3/README.md`），可用 `ChangeDisplaySettingsEx`/设置页或 `Mojito 控制中心` 显示页切换 30/60/90/120/144；手写笔只支持 120Hz 原生时序，30/60/90/144Hz 不产生笔帧，由 `MojitoRefreshApply` 笔优先自动处理（`PenPriority`/`BaseRefreshRate`，拿起笔→120Hz、放回磁吸→恢复用户档位）。触膜手势/笔尾点击与磁吸充电遥测已接入（见上表与 `repro/woa/stylus/README.md`）。
- **v3 GPU / HT4 限制/待办（2027-01-02）：** 当前 KMD **`27.1.2.8`**（`oem97.inf`，`mojito_zap.c` KMD 内 ZAP 认证：绑核 SMC + 清零 metadata + `GpuPower(TRUE)` 后、`GpuStart` 前调用，`ErhaiGpuZapDiag` Stage=7 Status=0 Retries=1）与官方 UMD `211` 仍非上游配套（HT2 处理版本配套）；`user_umd_erhai` 源码构建被未公开的 `hevc-stream.h`/`h264-stream.h` 阻断，未替换 UMD；当前 `oem97` INF 未带 `Firmware.Files`（依赖旧 137 留下的 `drivers\qcom-gpu` 固件和手动放置的原厂 `gen80000_zap.mbn`；`build_v3_kmd.sh --fw-copy` 已构建干净安装包 `gpu_v3_pkg.zip` `f05d313b…`/INF `6ef9697d…` 含 `Firmware.Files=12,qcom-gpu`，但尚未重刷验证，HT2 处理）；`vpu35_4v.mbn` 必须用本机原厂 076 固件（`58202226…`），Erhai 签名版会被 TZ 拒绝；ADSP 68 文件也必须为本机原厂 076/modern 分区提取（`drivers\mojito_adsp\`），cleanroom `stage_external.sh --adsp-fw` 已接入但全新 cleanroom 重跑未做（HT2）；真实游戏/3DMark 未测；FurMark/毒蘑菇温度与 ANGLE 性能见 v3 README；旧 DriverStore 中保留 26.12.31.2/31.6 等回退包；新 GPU 驱动包安装后 Windows 首次启动可能为 60Hz（UEFI 不再预写 144 Hz 时序）；2027-01-02 已修 `MojitoRefreshApply` `8994a2aa…` 首次启动 60Hz 保护（实测强制 OS 60Hz 后重启 helper 自动恢复 144 且 `BaseRefreshRate` 保持 144；`test_native_refresh.ps1 -Rate 144` 仍可用于手动重持久化）。
- **清理/复测项**：cleanroom 26300 未复测音频出声、Android/Fedora 启动（Camera 前后摄预览/拍照/切换已于 2026-12-23 复测；USB-C 扩展坞 Host/USB/PD 充电与 UCSI 状态限制已于 2026-12-31 复测，见上表与 link README）；`mojito_refresh_diag`（v3 状态/笔时序变体）+ `Mojito 控制中心` 已在 26300 实测；旧 hook-only `mojito_refresh` 仅用于 137/cleanroom 回滚（控制
  中心自包含发布、旧 Refresh/充电阈值 UI 已清理）。
- **Linux/硬件**：suspend、NPU、Fedora USB Host/OTG（用户实测接鼠标/手机
  无充电无数据，不可用；DP alt 未验证）、相机/传感器标定、RTC 持久化、
  磁吸键盘、microSD、HDR/游戏基准等见 [硬件能力矩阵](硬件能力矩阵.md)。
