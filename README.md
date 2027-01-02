# TB522FU UEFI（mojito）

联想拯救者 Y900 13（TB522FU，代号 `mojito`，骁龙 8 至尊版 SM8750P）的 UEFI
固件与多系统启动适配。固件基于 [TianoCore EDK2](https://github.com/tianocore/edk2)
和 [Mu-Silicium](https://github.com/Project-Silicium/Mu-Silicium)，合体 BOOT、
启动选择器与 SimpleInit 菜单方案参考同 SoC 的
[Project SunUEFI](https://github.com/slwyts/Project-SunUEFI)。

原厂 Android 内核保留在原位，UEFI 以**合体 BOOT** 的形式附加在 `boot_a`
中：开机先出现 3 秒选择页，可以进入原厂 Android，也可以进入 UEFI 启动
**Fedora 45 Linux** 或 **Windows 11 ARM64**。Android 的 AVB、OTA 与
Recovery 路径不被替换，Fedora 与 Windows 各自使用独立分区。

> [!IMPORTANT]
> 仅适用于已解锁 Bootloader 的 TB522FU（基线为 ZUX OS 2.5.10.093 /
> Android 17 BETA）。本项目不提供签名或官方支持；刷机前请自行确认能进入
> 9008 EDL，并备份 `boot_a`、GPT 与 `userdata`。

> [!WARNING]
> **当前主用路径为纯 WOA 方案 B（2026-12-28 复测）**：从纯 9008 QFIL 076 开始，
> 保留 1–15 平台分区，连续 16 `sunuefi_esp`（1 GiB）/ 17 `win_install`（9 GiB）/
> 18 MSR / 19 `Windows`（**436.984 GiB**），20–32 清空；新 UEFI 默认直启 Windows。
> **方案 A（2026-12-24 第三轮 cleanroom 实测的三系统参考布局）**：16
> `userdata` **128 GiB** + 17 `sunuefi_root` **24 GiB** + 18 `sunuefi_esp` 1 GiB
> + 19 `win_install` 9 GiB + 20 MSR + 21 `Windows` **约 285 GiB**。
> 全流程脚本与步骤见 [WOA cleanroom 26300](repro/woa/cleanroom-26300/README.md)，
> Fedora 救援系统构建/启动细节见 [RUNBOOK](repro/RUNBOOK.md)。
> 旧的 318G/48G/71G 布局与 Fedora-only 128G 方案为历史。
> 仍在旧数据上做 128G f2fs `partial-shrink` 的人请先阅读
> [128G 风险说明](docs/警告-128G-userdata-风险.md)。
>
> **可复现性审计（2026-12-31）**：标准化入口、手工/脚本化缺口、外部不可分发
> 输入与文档过时项清单见 [全面审计](docs/审计-2026-12-31-可复现性.md)。

## 能做什么

- **合体 BOOT 双启动**：保留原厂 Android 内核，只改入口跳转到选择器；
  请求页（4 KiB）控制默认目标，清零默认 Android，`target=1` 默认 UEFI。
- **Fedora 45 桌面**：ESP 上的标准 UKI 经 UEFI direct entry 启动主线
  7.3 内核与 Fedora 45 KDE；显示 3840×2560（30/60/90/120/144 Hz 无缝切换）、
  HDR/WCG、触摸与触控笔、Adreno 830 GPU、Wi‑Fi/蓝牙、六扬声器与麦克风、
  相机、传感器、电池/PD 充电与电源模式。
- **Windows 11 ARM64（WOA 线）**：官方 Windows 11 ARM64 26300 ISO cleanroom
  （Windows 11 专业版，2026-12-24 第三轮 A 三系统实测；2026-12-24/28 B 纯 WOA
  主用：UFS 19 号 Windows、默认直启，现网 UBR 10253；A 方案 Windows 在 21 号
  分区、128G/24G/285G 布局）；同一条合体 BOOT 启动链进入 Windows 桌面；
  触摸/音量键/手写笔、Adreno 830 原生 30/60/90/120/144 Hz（v3 KMD **27.1.2.8** + v3 UMD；当前保存/活动 144）、本地 H.264/HEVC 硬件解码播放（Windows 媒体播放器与 Edge 硬件加速，2027-01-01 修复）、亮度、Wi‑Fi/蓝牙、
  真实电池、原生 USB-C/PD、电源模式、扬声器/麦克风、前后摄预览/拍照、环境光/
  陀螺仪/加速度计与 ToF 近接、自动旋转均有实机验证；**2027-01-02 攻坚 4** 把 GPU ZAP、ADSP 加载与 144 Hz 显示所有权迁回 Windows 驱动（`qcom_gpu 27.1.2.8`、`mojito_batt 0.9.2.4`），S0 Modern Standby
  进入/电源键唤醒（506/507）复测通过（自动唤醒定时器未生效；DWC3 仍由 UEFI 保留交接，Hibernate 未实现）。详见
  [WOA cleanroom 文档](repro/woa/cleanroom-26300/README.md)、[攻坚 4 阶段说明](repro/uefi/stages/woa-acpi230-ht4-win-ownership.md) 与 [项目状态](docs/status.md)。
- **Mojito 控制中心（WinUI 3 设备管理软件）**：自包含 WinUI 3（Windows App
  SDK 1.8，Windows 11 设置风格）应用，统一管理充电阈值、显示刷新率
  （30/60/90/120/144 Hz、屏幕常亮/立即息屏）、USB 手动角色（连接电脑/外设并
  重启）以及电池/刷新率/USB 状态概览；替代旧 `MojitoLink` / `充电阈值` /
  `Mojito Refresh` 独立 UI，cleanroom 部署时优先安装。源码、构建与安装见
  [`repro/woa/control-center/`](repro/woa/control-center/README.md)。
- **统一 UEFI 核心**：同一份产品 FD 同时用于合体 BOOT、SimpleInit 菜单
  与 Windows/WinPE 交接，标准快照为 acpi221（EbsMarkerDxe 支持旧
  winload 26100.6584、官方 26300 的 26100.9444 与 Windows 更新
  26100.10248/10253（UBR 10253）三套布局）；作者机当前运行 **acpi230**
  （seq=230，2027-01-02：在 acpi229 WCN0 `_CRS` GIC_SPI 141→GSIV 173 中断 +
  Pptt.aslc 基础上，移除 UEFI 早期 GPU ZAP/ADSP/144 Hz 初始化，`GPU0` 静态
  写入 DSDT，由 Windows 驱动拥有；acpi228/229 EBS 诊断保留，跨启动持久化受
  只读存储限制未实现）。

## 开机时发生什么

`boot_a` 中原厂 BOOT 头与 GKI 内核保持原样，只在原内核入口处改一条跳转
指令，把执行流交给选择器：

```mermaid
flowchart LR
    A["原厂引导程序<br/>XBL / ABL"] --> B["合体 BOOT 选择器<br/>3 秒 · 音量键切换 / 电源确认"]
    B -->|"Android"| C["原厂 Android 内核<br/>ZUX OS"]
    B -->|"UEFI"| D["UEFI 产品核<br/>SimpleInit 菜单"]
    D --> E["Fedora 45<br/>ESP UKI → btrfs root"]
    D --> F["Windows 11 ARM64<br/>Windows Boot Manager"]
    D -.-> G["9008 EDL 恢复<br/>备份 boot_a 回写"]
```

- 选择器画在 ABL 留下的 framebuffer（`0xFC800000`，3840×2560）上，直接读
  SPMI 按键；选择只影响本次启动，不写请求页。
- 请求页位于 `boot_a` 偏移 37,556,224（4 KiB）：`MOJREQ1\0` + target + seq；
  清零或损坏时安全回落到 Android。
- UEFI 分支通过 BootShim 把产品 FD 搬到 `0xA7100000`，并用 `SUNUEFI-EMBEDv1`
  记录交接 APPv1 载荷（SimpleInit）；产品核校验记录、映射范围与 SHA-256。
- SimpleInit 之后由 UEFI Boot Manager 扫描 ESP：`\EFI\BOOT\BOOTAA64.EFI`
  是 Fedora UKI；选择 Windows 时由 Windows Boot Manager 启动 Windows 分区（方案 A 为 21 号，方案 B 为 19 号）。
- 请求页、`boot_a` 与 GPT 的写入必须走 **EDL（LUN 4 / LUN 0）** 并回读
  校验；从 Linux 直接用 `dd` 写 UFS boot LUN 会被静默丢弃。

更完整的镜像布局、EMBED 记录与触摸服务说明见
[设计说明](docs/设计说明.md)。

## 目前状态

| 功能 | Fedora 45 | Windows 11（WOA） | 说明 |
| --- | --- | --- | --- |
| 启动 | ✅ | ✅ | 合体 BOOT 选择页；Android 保留；Fedora 最近验证于 acpi218，Windows 于 acpi221 cleanroom 基线（作者机当前 **acpi232/seq=232**：WCN0 中断/Pptt + GPU ZAP/ADSP/显示所有权迁回 Windows + KEY0 `_CRS` 资源补全） |
| 显示 | ✅ | ✅ | Linux：3840×2560，30/60/90/120/144 Hz，HDR/WCG；Windows：**v3 KMD 27.1.2.8** 原生实现 30/60/90/120/144 时序 + `mojito_refresh` 状态/笔时序变体（`HookInstalled=1/HookMode=2` 兼容位）+ **Mojito 控制中心** 与 Windows 原生设置/`ChangeDisplaySettingsEx` 均支持五档切换（2026-12-31 实测 30→120→90→30→144 全通过；2027-01-02 起 UEFI 不再预写 144 Hz 时序，由 KMD `DpuInitialize`/原生模式切换拥有，持久化 144 重启/S0ix 后保持；旧 137 栈的 hook-only `mojito_refresh` 仅用于回滚，见 [`repro/woa/gpu/v3/README.md`](repro/woa/gpu/v3/README.md)）；DWM `0xc00000fd` 老毛病已通过 `dwmredir` LPC 线程栈补丁修复（128 KiB→1 MiB，2026-12-28 实机验证，见 [`repro/woa/dwm-stack-patch/README.md`](repro/woa/dwm-stack-patch/README.md)） |
| GPU | ✅ | ✅ | Adreno 830；Windows **v3 栈** `qcom_gpu` **27.1.2.8**（`oem97.inf`，Erhai 源码 + mojito 补丁 KMD + 官方 v3 211 UMD/GL/Vulkan/D3D12，D3D11 FL 11_0、D3D12 12_0、Vulkan 1.4 已验证；**2027-01-02 攻坚 4** GPU ZAP PAS/PIL 认证迁入 KMD `mojito_zap.c`（绑核 SMC + 清零 metadata + `GpuPower(TRUE)` 后认证，`ErhaiGpuZapDiag` Stage=7 Status=0 Retries=1），ACPI `GPU0` 静态在 DSDT；2027-01-01 修复 Iris 视频硬解：STD_CALL SMC + 本机原厂 `vpu35_4v.mbn`，本地 H.264/HEVC 在媒体播放器与 Edge 硬件加速播放正常）；旧 137 栈（26.12.4.137 144v14+idle-timer）保留为回滚；FurMark 1080p Vulkan 34 fps（GL/Zink 31 fps），毒蘑菇轻/中/变态 62/9/0.44 fps，真实游戏/3DMark 未测；详见 [`repro/woa/gpu/v3/README.md`](repro/woa/gpu/v3/README.md) |
| 触摸 / 按键 | ✅ | ✅ | NT36536E；Linux 触控笔已配置 `pen_scan` 持久化；Windows `mojito_touch` 1.3.29.2（`oem16.inf`，触摸 HID ContactCount/ScanTime 修复，Report ID 4 手写笔；`PenWant`/`PenArm`/`WorkerSeq` 120Hz 重使能 + `ModeSwitchSeq` 切档 WDT 抑制 + D0Entry 失败清理 + ACPI TCH0 `_CRS` 资源；**手写笔仅 120Hz 原生时序可用**，`MojitoRefreshApply` 自动笔优先切 120Hz；144Hz/90/60/30Hz 无笔帧）、音量键（`mojito_keys` 1.0.1.0 消费 ACPI KEY0 `_CRS`）、电源键（短按熄屏/亮屏，长按 5 秒 Win+X 电源菜单） |
| 音频 | ✅ | ✅ | Linux 六扬声器 + 麦克风；Windows `mojito_audio` 1.1.0.6 + `mojito_batt` 0.9.2.4（音频桥不变；cleanroom 已加载端点，未复测出声） |
| 相机 | ⚠️ | ✅ | Linux libcamera/PipeWire 未标定；Windows 后摄 `mojito_cam` 1.0.0.3 + 前摄 `mojito_cam_front` 1.0.6.0 预览/拍照，视频录制尚未在 2027-01-01 Iris 硬解修复后复测（原 MF 编码/D3D 管线失败） |
| 传感器 | ⚠️ | ✅ | Linux accel/环境光/proximity 走 iio、gyro/计步走 D-Bus，未标定；Windows `mojito_sensors` 1.0.0.8 VHF HID + 开机 SSC 客户端：环境光/陀螺仪/加速度计 + ADS610X0 ToF Human Proximity（`ProximitySensor`）+ Simple Device Orientation 自动旋转 |
| Wi‑Fi / 蓝牙 | ✅ | ✅ / ✅ | WCN7861；开源源码驱动 `qcom_wlan` **26.12.19.37**（已合入 `main`；2027-01-01 增加有界 Stop/D0Exit/ReleaseHardware 修复、ACPI WCN0 GSIV 173 中断事件驱动，在线更新/设备重启实测 `RC=0`，当前设备 `oem89.inf`）：双频 RadioCap 修复后 5 GHz 160 MHz 802.11ax 链路 2402 Mbps（原 Erhai 二进制仅 802.11ac/173.3 Mbps）；修复 WPA3‑SAE/PMF 下 RX A‑MPDU/ADDBA 协商（Block Ack Policy 位误判 + 受保护 action frame 未剥 8 字节 CCMP MIC + HE AP 的 ADDBA Extension element EID 159 被误拒），并按 Linux ath12k 修正 HE160 中心频率与 LDPC RX；手机 5 GHz 80 MHz 热点实测 **100 MB 单流 135 Mbps (16.9 MB/s)、4 流 346.6 Mbps (43.3 MB/s)**；主路由 160 MHz 实测 **下载 ~30 MB/s（与主机同位置 29.8 MB/s 一致）、上传 23.6 MB/s**；19.11 固定 1 ms 轮询空闲 ping 2–4 ms（19.10 自适应因 ~52 ms/700 ms 尖峰废弃）；19.19 起保留固件 Wi‑Fi 省电（TWT 未启用）；2026-12-31 修复 REO2SW0（ring 0）异常环未消费导致的长时间下载掉线（19.27 连续 30 MB/s 下载验证 >68 GB 无掉线；19.28/19.29 补齐异常 LINK_DESC 的 MSDU/link descriptor 回收；19.29 最终版 oem77 完成约 66.7 GB 下载无掉线；19.34 修复在线更新卡停旧驱动：worker 3 s 有界等待、超时 `StopAbandoned` 跳过清理、CE/MHI/DP/Stage6/7/8/TDLS Stop 早退，`Diag` 终态标记全通过）；蓝牙 `nxbt` 0.2.1 transport + 手写笔 `PenShim`（完整 WCN7861 Peripheral 初始化 + 8 Mbaud 无 pacing + 500 ms 启动延时，`PhaseMs≈3.3–3.6 s`，Bluetooth Radio/BTH 服务正常，Lenovo Tab Pen Pro 2 已配对；其他键鼠/耳机配对未验证）；TWT 未启用、完整拔电续航待测；**2027-01-01 深夜** 19.35–19.37 配合 acpi229 接入 WCN0 ACPI 中断（`GIC_SPI 141`→GSIV 173），`UseInterrupt=1`、`IntVector=2048`、`JoinAuthorized=1`、`IsrSpurious=0`，ISR/DPC 唤醒 worker（未关联 10 ms watchdog / 已授权 1000 ms 兜底，不再 1 ms 连续轮询），网关 10 次 ping 1–3 ms |
| 电池 / 充电 | ✅ | ✅ | Linux `qcom-battmgr`；Windows 真实电池 via **Windows 驱动内 ADSP PAS/PIL 加载**（`mojito_batt` **0.9.2.4**，`DriverBuild=0x0924`，`mojito_adsp.c/.S` 从 `drivers\mojito_adsp\` 读取 68 个本机原厂文件；绑核 SMC + 清零 metadata，`AdspLoadStatus=0`，DTB Retries=1/Main≈89；0.9.2.2 worker 加载曾触发 0xD1，现固定 `StartDevice` 内加载；继承 0.9.1.0 的 GSP/WMI/内核容量百分比修复，Design=prop16/Full=稳定 `ReportFullUah`，SOC≥98% 学习下一次满充；`ChargeLimitActive/EffStart/EffEnd` 诊断；0.9.0.9 起移除开机伪拔插脉冲），原生 UCSI/PD；PD 快充遥测修复，**Mojito 控制中心** 电池与充电页可调停止/恢复电量（ADSP `0x48` 阈值 + `BATT_CHG_CTRL_LIM` 物理停充，80/75 实机验证；ADSP 回读 `ChargeCtrlEn=1/95/100` 为不限制常态） |
| USB | ✅ 设备模式 / ❌ Host | ✅ Host（扩展坞） | **Fedora**：USB-NCM/SSH 设备模式可用；**USB Host/OTG 实测不可用**（接鼠标/手机均无充电、无数据；`pmic_glink_altmode`/xHCI 在位于不代表可用），USB-C DP alt 未验证。**Windows**：`MojitoLink`（`1209:8752`，SYSTEM shell/文件读写）只做 PC link；**Mojito 控制中心 → USB 连接** 手动切换 function / 外设（Host）并重启生效，不再自动切换、不在运行时调用 `pnputil`；2027-01-02 `mojito_link` 新构建 `0733752f…` 增加主机 configure 超时日志；设备启动早期 `1209:8752` 先枚举而服务稍后 activate，Linux 只自动发一次 `SET_CONFIGURATION` 失败后不重试，主机需用 `mojitolink.py --wait 180`（窗口/提示在主机配置成功后出现；不要看到枚举就重启）。2026-12-31 扩展坞 Host 实测：xHCI + `USB2.1 Hub`/`USB3.2 Hub`、ASUS 鼠标、Kingston U 盘、vivo X300（MTP+ADB）与扩展坞 PD 充电均正常；**必须关闭 USB 选择性暂停 AC/DC**（否则空载 USB2.1 Hub 约 12 s 掉线），且 USB-C 接头方向决定是否出现 USB3.2 Hub（cleanroom `configure_cleanroom.ps1` 已禁用选择性暂停）。扩展坞 PD 充电时 `mojito_ucsi` 状态字段 `Connected=0` 是 ADSP PPM 上报限制，USB/充电不受影响。已知重启后偶尔 link 不枚举，可在设备管理器重启 `Synopsys USB 3.0 Dual-Role Controller` 或用控制中心重启 |
| 电源模式 | ✅ | ✅ | Linux tuned-ppd；Windows `mojito_pwr` SCMI 三档 CPU 频率 + 原生设置卡片 |

逐项验证记录、指纹与未验证项见 [项目状态](docs/status.md) 与
[硬件能力矩阵](docs/硬件能力矩阵.md)。Windows/WOA 的完整调试时间线见
[WOA 进展](docs/WOA-进展.md)。

### 尚未完成 / 待完善

- **suspend / Hibernate**：Linux s2idle 走不完挂起，RTC/电源键唤不醒；deep 不可行
  （面板无 Linux 可用复位）。Windows 11 已实测 **S0 Modern Standby** 进入/电源键唤醒（`506 Idle Timeout → 507 Power Button`，2027-01-02 在 HT4 栈下复测 11:03:51→11:04:33 约 42 s：GPU ZAP Stage 7、`AdspLoadStatus=0`、144 Hz、电池/设备/link 均恢复）；Task Scheduler `WakeToRun` 自动唤醒未生效。**Hibernate/S4 未实现**：GPU/ADSP/显示驱动没有 S4 resume 重新初始化路径，`powercfg /h off` 已恢复无 `hiberfil.sys`；`SetSuspendState` 不要用于测 Modern Standby，详见 [`docs/status.md`](docs/status.md) 与 [攻坚 4 阶段说明](repro/uefi/stages/woa-acpi230-ht4-win-ownership.md)。
- **攻坚 4 剩余边界**：DWC3 在 UEFI `PrepareBoot` 干净 stop 的试验（seq=231 `87097412…`）导致 Windows inbox `urssynopsys`/`ufxsynopsys` 无法重新初始化被 halt 的控制器、MojitoLink 始终不建链；已回退 seq=230（`c2f1a97e…`），DWC3 仍由 UEFI 保留状态交接，后续需要 Windows 侧 DWC3/PHY 驱动或更轻 handoff。GPU 在线 `pnputil /install` 可能短暂黑屏/丢失 link，更新后正常重启恢复。
- **NPU**：Linux CDSP 在 DTS 中 `disabled`，缺少 Linux QNN 运行时；Windows
  侧没有 CDSP/QNN/HTP 驱动栈与 ARM64 QNN 运行时，基本不可行，暂挂。
- **Fedora USB Host/OTG**：用户实测接鼠标/手机均无充电、无数据，结论为不可用（不是未验证）；USB-C DP alt 未验证。Windows 外设角色（手动切换）已通过 USB-C 扩展坞验证鼠标/U 盘/手机与 PD 充电（需禁用 USB 选择性暂停并注意 USB-C 朝向），见上表与 [link README](repro/woa/link/README.md) §7。
- **Windows UCSI 状态上报**：扩展坞 PD 充电器接入时 ADSP PPM 返回 `Connected=0/StatusRaw=0`（拔掉 PD 充电器立即恢复）；USB/充电/MojitoLink 手动角色均不受影响，详见 [usbc README](repro/woa/usbc/README.md)。
- **microSD / 磁吸键盘**：无硬件/配件未验证。
- **Fast Startup / 过夜耗电**：本机必须 `HiberbootEnabled=0`（已写入设备并加入 `configure_cleanroom.ps1`）；假关机根因已确认并修复，2027-01-02 用户实测点关机过夜后电量与关机前基本一致，差值很小（用户判断可能为开关机开销；未记录具体百分比）。
- **Windows 启动卡徽标/转圈与 link 半枚举**：仍未解决；已部署 `MojitoBootWatch`（采集到 `C:\ProgramData\MojitoDiag\boot\boots\`）并启用 `bcdedit bootlog Yes`（BCD 备份 `bcd_backup_20270101-205142.bcd`），待下次复现取证。
- **Windows Wi‑Fi 间歇掉线（2026-12-31 根因修复）**：原 `qcom_wlan` 从未消费
  `REO2SW0`（ring 0）异常目的环，127/128 项填满后固件 RX 数据面停摆（主机
  RX 缓冲/队列均正常），随后 3 s 不可达看门狗断链、teardown 卡 `ReoPending`
  进入 Fatal 需重启。19.27 起在 `WcnStage7DpPoll` 消费 ring 0，19.28/19.29
  解析异常 LINK_DESC 回收 MSDU 缓冲并经 WBM SW release ring 121 归还 link
  descriptor；19.27 连续 30 MB/s 下载实测 **68.3 GB 无掉线**（此前 2.9 GB /
  17.3 GB 必掉）。19.30–19.34 增加有界 Stop/D0Exit/ReleaseHardware，修复
  在线更新/停止旧驱动卡死（实测 `RC=0`）；旧版下的 NCSI/WLAN AutoConfig
  抑制标志与 `MojitoWiFiWatch` 取证保留。**2027-01-01 深夜** 19.35–19.37
  接入 acpi229 WCN0 ACPI 中断（GSIV 173），worker 改为 ISR/DPC 事件唤醒
  （未关联 10 ms / 已授权 1000 ms 兜底），去掉 1 ms 连续轮询。
- **Windows Wi‑Fi 开源源码驱动（已合入 `main`）**：AnyLaySys `qcom_wlan`
  26.12.19.37（当前 `oem89.inf`）已修复双频 RadioCap、WPA3‑SAE/PMF 下 RX ADDBA/A‑MPDU（历史固定 1 ms 轮询；当前已改为 ACPI 中断事件驱动，空闲 ping 2–4 ms）、
  WPA3‑SAE/PMF 下 RX A‑MPDU/ADDBA（Block Ack Policy 位误判、受保护 action
  frame 未剥 8 字节 CCMP MIC）、主路由 HE AP 的 ADDBA Extension element
  （EID 159）被误拒（含 HE160 中心频率/LDPC RX 修正）以及上述 REO ring 0
  异常环掉线根因；19.25 另含运行期扫描失败 200 ms 自恢复。2026-12-28 手机
  80 MHz 热点实测单流 135 Mbps、4 流 346.6 Mbps；主路由 160 MHz 实测下载
  ~30 MB/s（同位置主机 29.8 MB/s）、上传 23.6 MB/s；19.10 自适应轮询与
  19.12 busy-poll 已废弃/撤销。保留 setup/join 期诊断（周期性计数器约 1 s 刷新）；
  WCN0 SSDT 中断资源（`GIC_SPI 141`→GSIV 173）已在 acpi229 补全，19.37
  驱动已切到事件驱动 + 自适应兜底（无 1 ms 连续轮询）。详见
  [`repro/woa/wcn/qcom-wlan/README.md`](repro/woa/wcn/qcom-wlan/README.md)。
- **Windows 相机视频录制**：2027-01-01 修复 Iris 硬解/编码共用初始化路径后尚未复测（原 MF 编码/D3D 类型管线失败）。
- **Windows 蓝牙键鼠/耳机配对**：未完成（`nxbt 0.2.1` 高速 8 Mbaud + WCN7861 Peripheral 初始化已正常，手写笔 BLE 已配对；其他键鼠/耳机未验证）。**Windows 休眠**未验证（`SetSuspendState` 测试实际进入 Hibernate 并挂起，需强断电；S0 Modern Standby 已实测基本进入/电源键唤醒，自动唤醒定时器未生效）。
- **相机标定、Linux 传感器标定、HDR/游戏基准、任务栏电池图标视觉**：未完成。
- 当前 A 方案 Fedora root 为 24 GiB；Android 128G `userdata` 在 cleanroom 后尚未
  启动，首次使用 Android 前需按 128G 初始化/处理 f2fs；旧数据上的 f2fs
  `partial-shrink` 仍为 WIP。

## 快速开始

### 参考方案 A：Android + Fedora 救援 + WOA（三系统）

| # | 分区 | 大小 | 说明 |
|---|---|---|---|
| 16 | `userdata` | **128 GiB** | 原厂 Android 用户数据 |
| 17 | `sunuefi_root` | **24 GiB** | Fedora 45 完整 KDE 救援系统（实测占用约 8.1 GiB） |
| 18 | `sunuefi_esp` | 1 GiB | Fedora UKI、Windows 启动文件、`\FW` 固件 |
| 19 | `win_install` | 9 GiB | 官方 26300 `install.wim` 载荷（GPT BIT1） |
| 20 | MSR | 16 MiB | Microsoft reserved |
| 21 | `Windows` | **约 285 GiB** | Windows 11 ARM64（GPT BIT1） |

从 9008 全量 076 开始的完整脚本路径：`edl_backup.sh` → `gpt_resize_win.py`
（生成 `layout.json`）→ `edl_flash_cleanroom.sh`（`boot_a`/GPT/24G Fedora root/
ESP/`win_install`/`fix_boot_slot.py`）→ Fedora `setup-base.sh` →
Windows WinPE/OOBE → `install_all.ps1 -Phase Stage` → 重启 → `install_all.ps1 -Phase Devices` →
`configure_cleanroom.ps1` → `check_cleanroom.ps1`。详见
[WOA cleanroom 26300](repro/woa/cleanroom-26300/README.md) 与
[RUNBOOK](repro/RUNBOOK.md)。2026-12-24 已实机走通并验证 8 次启动；
ABI/A-B 槽修补由 `fix_boot_slot.py` 自动完成。2026-12-28 起 `build_all.sh`
构建开源 `qcom_wlan 26.12.19.37` 与 `nxbt 0.2.1`，`configure_cleanroom.ps1` 自动
应用 DWM 栈补丁（重启生效）；A/B 共用同一套自动化，B 为主用路径。

### 参考方案 B：纯 WOA（Windows-only，无 Fedora / 无 Android 用户数据）

从**纯 stock 076 GPT**（先用 9008 QFIL 076 全量包恢复，设备仍在 9008）开始，
保留 1–15 平台分区（仅供原厂 bootloader/AVB 链），清空原 16 `userdata`，
构造连续的 B 布局；**没有 Android `userdata` 与 Fedora root**。2026-12-24
纯 9008 实测完成，Windows 默认直启：

| # | 分区 | 大小 | 说明 |
|---|---|---|---|
| 16 | `sunuefi_esp` | 1 GiB | 磁盘尾部固定位置/GUID；WinPE 与 Windows 启动文件 |
| 17 | `win_install` | 9 GiB | 4Kn NTFS 载荷，内含官方 26300 `install.wim`（GPT BIT1） |
| 18 | MSR | 16 MiB | Microsoft reserved |
| 19 | `Windows` | **436.984 GiB** | Windows 11 ARM64（GPT BIT1） |
| 20–32 | — | — | 清空，不能保留空洞 |

前置差异（相对 A 方案）：

- 准备使用 **B 专用**的 UEFI 合体 BOOT（内置 SimpleInit 静态配置
  `boot.default="prober-0"`、`boot.timeout=0`、`boot.uefi_bootmenu=false`，
  linux 项 `show=false/enabled=false`；实测 `boot_a` `189cd784…`、FD
  `c43b6b24…`、SimpleInit `9ae2e6ba…`）。只靠 persist 配置无效——UEFI 下
  persist 为只读 ext4，`FILE_FLAG_CREATE` 会返回 `EROFS`，所以默认目标必须
  编进固件。
- WinPE helper ESP 的 `diskpart` 使用 B 分区号（ESP/`win_install`/Windows =
  16/17/19）；`BOOT_IMG` 必须是默认 `prober-0` Windows 的 `boot_a`，否则
  SimpleInit 仍走旧 Linux/菜单。
- 刷写前把动态读取的 stock GPT 备份（`p_hdr.bin`/`p_ent.bin`/`b_hdr.bin`/
  `b_ent.bin`）和 ESP/`persist_clean.img` 放到 `$WORK`，然后：

```bash
# 0) 先完成纯 stock 076 的 9008 QFIL 恢复（设备仍在 9008），动态备份 stock GPT/ESP/persist：
#    $WORK/backup/{p_hdr,p_ent,b_hdr,b_ent}.bin、esp_current.img、persist_clean.img

# 1) 生成连续 B 布局（16 ESP / 17 win_install 9G / 18 MSR / 19 Windows ≈437G）
python3 repro/woa/cleanroom-26300/src/gpt_resize_win.py --plan b \
  --p-hdr "$WORK/backup/p_hdr.bin" --p-ent "$WORK/backup/p_ent.bin" \
  --b-ent "$WORK/backup/b_ent.bin" --b-hdr "$WORK/backup/b_hdr.bin" \
  --outdir "$WORK/gpt_new"

# 2) 刷写 boot_a（LUN4）+ B GPT/ESP/win_install（LUN0），回读校验
# 纯 stock 起点：STAGE=$OUT/stage ESP_FRESH=1 LAYOUT_PLAN=b \
#   bash repro/woa/cleanroom-26300/src/prepare_cleanroom_media.sh <ISO> "$WORK"
CONFIRM_FLASH=1 YARP_ROOT=/path/to/YARP WORK="$WORK" LAYOUT_PLAN=b \
FLASH_BOOT_A=1 BOOT_IMG=/path/to/wrapped_boot_b_win.img \
ESP_IMG="$WORK/esp_install_26300_v2.img" \
PERSIST_IMG="$WORK/persist_clean.img" \
  bash repro/woa/cleanroom-26300/src/edl_flash_cleanroom.sh
```

随后 SimpleInit 默认进入 Windows WinPE 安装（diskpart→apply `install.wim`→
BCD/证书/`mojito_ufs`/`mojito_touch`→自动重启→OOBE），再按
`install_all.ps1 -Phase Stage` → 重启 → `install_all.ps1 -Phase Devices` → `configure_cleanroom.ps1`（自动
应用 DWM 补丁，需重启）→ `check_cleanroom.ps1` 完成部署与检查。完整步骤、指纹与排错见
[WOA cleanroom 26300 §3.1](repro/woa/cleanroom-26300/README.md)；
`gpt_resize_win.py`/`edl_backup.sh` 会按主/备 GPT 头动态读取 stock 备份表，
`fix_boot_slot.py` 自动修补 Android A/B 槽属性。B 方案实测 C: 436.984 GiB、
`check_cleanroom.ps1` 无 BAD 设备/PnP 错误。

### 准备与备份

- 设备：TB522FU（`mojito`），SM8750P，UFS 4K 逻辑扇区；
  `boot_a` 在 UFS boot LUN（EDL LUN 4）。
- 先备份原厂 `boot_a`、GPT、`userdata` 与各分区（哈希留档），并确认能进
  9008 EDL（详见 [刷入与恢复](docs/刷入与恢复.md)）。
- 仓库提供 `tools/edl.sh` 封装（bkerler/edl），自动定位工作区并可覆盖
  `EDL_LOADER`/`EDL_SOURCE`/`EDL_PYTHON`；**原厂 programmer 与固件不随仓库
  分发**，需自备（详见 [tools/README.md](tools/README.md)）。

### 构建 UEFI

完整依赖（SunUEFI 源码树、子模块、SimpleInit、补丁顺序与指纹）见
[UEFI 复现说明](repro/uefi/README.md)。产品包生成后：

```bash
cd <SUNUEFI>/upstream/Mu-Silicium/Platforms/Xiaomi/mojitoProductPkg
PATH=$SUNUEFI/build/host-tools/usr/bin:$PATH $SUNUEFI/.venv/bin/python DeviceBuild.py build
# 产物: Build/mojitoProductPkg/DEBUG_CLANGPDB/FV/SILICIUM_UEFI.fd (3 MiB)

python3 tools/mojito_boot_combined.py --fd <fd> --out <combined.img>
# 在文件偏移 37556224 写 16 字节请求页: "MOJREQ1\0" + u32 target=1 + u32 seq=NN
```

### Fedora / Linux

从缩分区后的起点走线性流程见
[RUNBOOK](repro/RUNBOOK.md)；完整构建/刷写/验证总清单见
[REPRODUCE](repro/REPRODUCE.md)；已装系统启动记录见
[实验 8](docs/实验8-已装Linux.md)。内核、补丁与设备树在 `repro/kernel/`、
`repro/configs/`，Fedora 配置包在 `repro/fedora/`，UKI 生成用
`tools/mojito_uki.py`。

### Windows 11（WOA cleanroom）

只使用官方 Windows 11 ARM64 26300 ISO 的完整步骤（helper 构建、官方
`boot.wim`/BCD 处理、GPT/`win_install`、ESP 组装、EDL 刷写、驱动部署）见
[WOA cleanroom 26300](repro/woa/cleanroom-26300/README.md)。各驱动源码与
复现说明在 `repro/woa/<主题>/`，阶段记录在 `repro/uefi/stages/`。

驱动部署同时安装 **Mojito 控制中心**（WinUI 3 设备管理软件）：先在 Windows 上
用 .NET 8 SDK 按 [`repro/woa/control-center/README.md`](repro/woa/control-center/README.md)
发布自包含 `out/`，cleanroom 的 `install_manual_switch.ps1` 会优先安装它；负责
充电阈值、显示刷新率/常亮、USB 手动角色和设备状态概览。

### 刷入与恢复

合体镜像写 `boot_a`（EDL LUN 4），写入后必须回读校验；恢复时写回备份的
`boot_a` 并重置。步骤、请求页用法与 OTA 注意事项见
[刷入与恢复](docs/刷入与恢复.md)。

## 仓库结构

```text
docs/          项目状态、设计说明、硬件矩阵与调试档案
repro/         复现素材：uefi/（固件源码与阶段存档）、woa/（Windows 驱动与 cleanroom）、
               kernel/ fedora/ audio/ camera/ sensors/ display/ iris/ device/ verify/
tools/         合体 BOOT、镜像、GPT、UKI、内存图等构建与检查脚本
THIRD_PARTY.md 上游来源、第三方代码与许可
LICENSE        本项目许可（GPL-2.0）
```

## 文档

[文档索引](docs/README.md) · [项目状态](docs/status.md) ·
[设计说明](docs/设计说明.md) · [刷入与恢复](docs/刷入与恢复.md) ·
[硬件能力矩阵](docs/硬件能力矩阵.md) · [WOA 进展](docs/WOA-进展.md) ·
[WOA cleanroom 26300](repro/woa/cleanroom-26300/README.md) ·
[Mojito 控制中心](repro/woa/control-center/README.md) ·
[UEFI 复现](repro/uefi/README.md) · [WOA 复现索引](repro/woa/README.md) ·
[阶段存档](repro/uefi/stages/README.md) · [完整复现指南](repro/REPRODUCE.md) ·
[运行手册](repro/RUNBOOK.md) · [验证清单](repro/verify/README.md) ·
[工具说明](tools/README.md) · [第三方来源](THIRD_PARTY.md)

## 站在谁的肩膀上

合体 BOOT、选择器与 SimpleInit 菜单来自
[Project SunUEFI](https://github.com/slwyts/Project-SunUEFI)；UEFI 基础为
[TianoCore EDK2](https://github.com/tianocore/edk2)、
[Mu-Silicium](https://github.com/Project-Silicium/Mu-Silicium) 与
[simple-init](https://github.com/BigfootACA/simple-init)；Linux 主线与
Y900 板级起点为 [arkylin/y900-linux](https://github.com/arkylin/y900-linux)，
音频拓扑模板来自
[yeyebbc/tb522fu-debian](https://github.com/yeyebbc/tb522fu-debian) 与
[linux-msm/audioreach-topology](https://github.com/linux-msm/audioreach-topology)，
Windows 蓝牙/电源/UCSI 驱动参考
[devnotcc/nx789j-woa](https://github.com/devnotcc/nx789j-woa)。完整上游、
提交与许可见 [THIRD_PARTY.md](THIRD_PARTY.md)。

## 许可

本项目代码以 GPL-2.0 分发，见 [LICENSE](LICENSE)；第三方文件保留各自许可
与版权声明。
