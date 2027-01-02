# WOA 进展（Windows on ARM / WinPE）

> 记录 2026-12-14 起 WOA 线（Windows on ARM / WinPE）的调试里程碑与复现档案。
> 目标是在本机 UEFI（合体 BOOT，`boot_a`）上启动 Windows on ARM，与
> Linux/Fedora 双启动并存。本文只记录可公开的固件/驱动侧事实与复现步骤；
> 镜像、备份和序列号在 `private/`，不进仓库。
>
> **阅读提示**：本文按时间倒序记录（最新在上），保留各阶段当时的结论与
> 指纹。当前状态以 [项目状态](status.md) 和
> [WOA cleanroom 26300](../repro/woa/cleanroom-26300/README.md) 为准；
> 标准固件快照为 **acpi221**（2026-12-22 夜间；UBR 10253 沿用 10248 布局），
> Windows 为官方 26300 ISO cleanroom（Windows Update 已升到 26100.10253 /
> UBR 10253）；**作者机当前运行 acpi232/seq=232**（2027-01-02 攻坚 3：在
> acpi230 的 GPU ZAP/ADSP/144 Hz 所有权迁回 Windows、静态 `GPU0` 基础上，
> 补齐 KEY0 `_CRS` 资源；DWC3 仍由 UEFI 保留交接，Hibernate 未实现）。
> 最新状态与审计记录见下方 2027-01-02（攻坚 3/cleanroom 回归修复/HT2 预做）、
> 2027-01-02（攻坚 4）、
> 2027-01-01（深夜：WCN0 ACPI 中断 + qcom_wlan 19.37 事件驱动；晚：Iris 视频
> 硬解修复与 MojitoBootWatch；凌晨：qcom_wlan 有界停止/MojitoLink 健壮性/
> EBS 诊断）、2026-12-31（深夜 v3 GPU 栈、下午审计/扩展坞）、
> 2026-12-30、2026-12-28、2026-12-25 与 2026-12-24 条目。

## 2027-01-02：攻坚 3 / cleanroom 回归修复 / HT2 预做（acpi232）

- **cleanroom 回归**：
  - 7-Zip ≥26.02 WIM 嵌套路径修复（`prepare_cleanroom_media.sh`）；
  - 全量配置 `qcom_sensors.exe`（`674b49a1…`）导致 ADSP sensor PD 冻结 →
    最小配置 `f6c0b2b1…` + 清理 `C:\ProgramData\Qualcomm\Sensors`；实机 5 个
    传感器与 WinRT accel/light 恢复；
  - `stage_external.sh` 拒绝全量传感器哈希/`och1909` 字符串、校验 BT 原厂
    五文件哈希；`install_all.ps1 -Phase Stage` 排旧传感器配置改名；
    `check_cleanroom.ps1` 输出配置/服务/电池诊断；DWM 26300 变体与
    `MoveFileEx` 替换验证；控制中心 WinUI 发布恢复。
- **HT3**：
  - acpi232/seq=232 KEY0 `_CRS`（FD `57e3826e…`、target1 `7b95755c…`，
    `0x0C400000/0x3000`、`0x0C42D000/0x1000`、`0x0C440000/0x8000`）EDL
    刷写并实机 `pnputil /resources` 验证；
  - `mojito_pwr` `40fd5613…`（PowerSetting 回调 IRQ 修复 + 失败清理）、
    `mojito_pen` `8ec9c3c6…`、`mojito_touch` **1.3.29.1** `638e4de4…`
    （D0Entry VHF/线程失败清理，PnP 重启通过）、`mojito_ucsi` `a3198de8…`
    （重试有界/Stop，PnP 重启通过）、`nxbt` PnP 重启通过、`mojito_refresh`
    stop/start 通过且 144Hz 保持；
  - `mojito_batt` `002e3682…`（71,704 B）加载：UCSI 超时/Ask 失败/GLINK 诊断/
    STOP-REMOVE `CancelFrpcPending()`；`mojito_bl`/`mojito_batt` 在线 REMOVE
    不做（背光/电池风险），仅代码审计 + 重启验证；
  - 资源模型标准化：`mojito_keys` 1.0.1.0 `df52987e…` 消费 ACPI KEY0 `_CRS`
    三个 SPMI 窗口（`CrsCount=3`/`CrsMode=7`，旧固件 fallback）；`mojito_touch`
    1.3.29.2 `3178a906…` 校验/使用 ACPI TCH0 `_CRS`（`CrsCount=2`/`CrsMode=1`）；
    两者 PnP 重启验证通过；
  - **标准化第 8 项（mojito_pen 关机清理）**：`mojito_pen` 注册
    `IoRegisterShutdownNotification` + `IRP_MJ_SHUTDOWN`，关机时停止 worker、
    关闭 CPS 电源、恢复 GPIO127/129 与 i2c11 引脚并写回 Status；新构建
    24,600 B `1b5917ea…` live `sc stop/start` 通过，`QUERY`/`ACTIVITY`/
    `HidActivity` 镜像正常；实际关机路径待下次重启验证。
  - **标准化第 5 项（v3 原生能力显式化）**：`mojito_refresh_diag`
    （unsigned `5f9e690b…` / signed `c2018731…`）不再伪报
    `HookInstalled=1/HookMode=2`，改在 `MJT_REFRESH_REQ.Reserved[0]` 报告
    `MJTR_CAP_NATIVE_MODES (bit0)`，真实 `HookInstalled/HookMode` 保持 0/0；
    `MojitoRefreshApply.exe` `7c74b276…`（20,480 B）识别该能力位（并兼容旧
    hook 状态）；`verify_v3_gpu.ps1` 同步检查 Cap 位。live `sc stop/start`
    + helper 重启后 `MjtRefresh` 状态 `HookInstalled=0/HookMode=0`，144 Hz/
    `BaseRefreshRate=144` 保持。
  - **标准化第 4 项（PowerSetting 回调 IRQL 加固）**：`mojito_pwr`
    （`b5b223e7…`，24,600 B）`EqGuid` 改为逐字段比较，去掉
    `PowerSettingCb` 对 `RtlCompareMemory` 的调用（回调可能运行在
    DISPATCH_LEVEL）；live `sc stop/start` 后服务 Running，`Ticks`/`Sets`
    增长、`SetErrors=0`/`LastStatus=0`。2027-01-02 Driver Verifier
    `/flags 0x2 /driver mojito_pwr.sys` 复测仍卡徽标；失败启动 Ntbtlog
    22:51:37 块显示 `mojito_pwr.sys` 已加载、停在 `mojito_pen.sys` 附近，
    无 bugcheck/dump/Verifier stop；经 EDL `recover_verifier_ht3.py` 离线清除
    Verifier（3 sectors 写入+回读校验）后正常进入桌面，`mojito_pwr` Running/
    `SetErrors=0`。根因待启动阶段标记定位。
  - **标准化第 3 项（UcmCx 契约）**：`mojito_ucsi` 0.3.2.0（`2cc371c5…`，
    23,064 B，`oem21.inf`）将 `EvtSetDataRole`/`EvtSetPowerRole` 由返回成功但
    不切换角色改为返回 `STATUS_NOT_SUPPORTED`，不再违反 UcmCx 客户端契约；
    角色切换仍由 `MojitoLink` 写 `RoleSwitchMode` + 重启完成。live 更新后
    `Polls` 持续增长、`Fails=0`、`Connected=1`、`PowerMode=3`、`UcsiOps` 增长、
    `UcsiFails=0`。
  - **标准化第 2 项（笔/磁吸遥测控制接口）**：`mojito_pen` 新增 WDM 控制设备
    `\\.\MojitoPen`（`\Device\MojitoPen` + DOS 符号链接；共享 ABI 头
    `repro/woa/include/mojito_pen_api.h`）：`QUERY 0x222500` 返回 `Present`/
    `Docked`/`Charging`/`Soc`/`HallNear`/`HidActivity`/`Polls`/`I2cErrors` 等
    144 B 状态，`ACTIVITY 0x222504` 递增/更新时间并镜像回 `Status`；
    `MojitoRefreshApply.exe` `7c74b276…`（20,480 B）优先通过 `\\.\MojitoTouch`
    与 `\\.\MojitoPen` IOCTL 读取状态/活动、旧注册表回退；`MojitoPen.dll`
    `541dd4af…`（27,648 B）优先 `ACTIVITY` IOCTL、回退注册表。
    `mojito_pen.sys` 新构建 `1b5917ea…`（24,600 B，含关机清理）live `sc stop/start` 实测
    `QUERY`/`ACTIVITY`、`ControlQueries` 随 refresh helper 增长、
    `ControlActivityCalls=1` 且 registry `HidActivity=1` 镜像、
    `HallNear/Docked/Present=1`、`Soc=100`、`I2cErrors=0`、`SemValid=1`，
    144 Hz/`BaseRefreshRate=144` 保持。
  - **标准化第 1 项（触摸控制接口）**：`mojito_touch` 1.3.30.x 新增 KMDF 控制设备
    `\\.\MojitoTouch`（`\Device\MojitoTouch` + DOS 符号链接；控制设备不支持
    `WdfDeviceCreateDeviceInterface`，1.3.30.3 移除该调用/GUID，共享 ABI 头
    `repro/woa/include/mojito_touch_api.h`），IOCTL `QUERY 0x222400` /
    `BUMP_MODE 0x222404` / `SET_PEN 0x222408` 管理 `ModeSwitchSeq`/`PenWant`/
    `PenArm`；旧注册表路径保留兼容回退，worker 镜像状态并采纳旧写入。
    1.3.30.0（`2e8db17a…`，307,736 B，`oem17.inf`）实机验证 query/bump/setpen、
    helper 走 IOCTL（`ControlQueries`/`ControlSetPen` 增长）、144 Hz 保持、
    `FrameBad=0`/`FwRecoveryCount=0`；1.3.30.1（`42b0e15e…`，`oem18.inf`）重启后
    实测 `PenArmAck=3` 与注册表一致、`ControlDeviceStatus=0`/`ControlApiVersion=1`；
    1.3.30.3（`274e9312…`，`oem20.inf`）移除控制设备不支持的 device interface
    调用/旧 `ControlInterfaceStatus`；2027-01-02 21:22 重启实测加载 `oem20.inf`、
    `ControlInterfaceStatus` 已删除、`Phase=frames-valid`/`FrameBad=0`/
    `FwRecoveryCount=0`/`PenArmAck=3`（更新时 helper 控制句柄/已 pending 更新使 PnP
    要求重启；`install_all.ps1` 已加停止/恢复 helper）；
    新 `MojitoRefreshApply.exe` `633add74…`（19,968 B）已部署（标准化第 2 项后为
    `7c74b276…`）；控制中心源码
    `BumpModeSwitch` 改为 IOCTL 优先/回退，WinUI 二进制待 Windows 重建；Linux
    `make_cat.py` catalog 被拒 `0xE000024B`，`build.sh` 支持 `UNSIGNED_CAT`
    （Windows New-FileCatalog v2）重签；
  - Link 时序：设备侧每次启动 `interface found → activated`；Windows 启动
    早期 `1209:8752` 先枚举、服务后 activate，Linux 只自动发一次
    `SET_CONFIGURATION` 失败不重试（半枚举/无主机窗口），主机用
    `mojitolink.py --wait 180`；新 `mojito_link.exe` `0733752f…` 增加
    `host configured`/`host has not configured interface after 10s; waiting`
    日志（下次重启加载）；
  - **相机视频录制复测通过（2027-01-02，v3 `qcom_gpu 27.1.2.8`）**：
    `repro/woa/camera-win/tools/mcarec_video_test.ps1` 经 `MojitoLink`
    实机测试后摄/前摄：H264 CPU 内存偏好（后摄 2.90 s/167 帧/807,742 B，
    前摄 2.97 s/50 帧/1,063,716 B）、HEVC（后摄 2.96 s/67 帧/7,051,041 B，
    前摄 2.9 s/3,675,981 B）、默认内存偏好 H264 纯视频 2.86 s/50 帧/34,269 B
    与 H264+AAC 音视频 1.64 s/48 kHz stereo/74,731 B 均生成有效 MP4，
    不再报 `0xC00D6D76`/`0x80070032` 或 0 字节；本次环境画面接近纯色/暗场
    （后摄黑、前摄紫），管线与编码正常但样片内容需明亮场景人工确认；
    前后摄 `CamFramesDone` 增长、`CamFramesDropped=0`、`CamConvUs≈4–9 ms`。
  - 仍开放：`mojito_pwr` Driver Verifier `/flags 0x2` 仍卡徽标（2027-01-02
    22:51:37 失败启动 Ntbtlog 显示 `mojito_pwr.sys` 已加载、无 dump/Verifier
    stop；已 EDL 离线清除并恢复；待加启动阶段标记定位）、启动卡徽标/热重启挂起族、`mojito_batt`/`mojito_bl`
    在线 REMOVE 残余风险。2027-01-02 20:37 一次热重启复现：Windows 干净关机
    （`1074`→`6006` 20:37:51）后转圈结束黑屏无后续，断电重启后 `6005` 20:38:20
    正常进入桌面；无 `Kernel-Power 41`/dump，失败窗口在 Windows 启动前
    （固件/显示交接），待加固件侧启动标记或下次挂起时抓取。
- **HT2 预做**：
  - `MojitoRefreshApply.exe` `8994a2aa…`（19,968 B）首次启动 60Hz 保护，
    实测强制 60Hz 后重启 helper 自动恢复 144 且 `BaseRefreshRate` 保持 144；
    标准化第 1 项后 helper 为 `633add74…`，第 2 项后为 `94524ca9…`，第 5 项后为 `7c74b276…`（新增 touch/pen 控制 IOCTL 优先/回退 + 原生能力位，
    BaseRefreshRate 保护保留）；
  - 构建 `--fw-copy` GPU 包（`gpu_v3_pkg.zip` `f05d313b…`，INF `6ef9697d…`
    含 `Firmware.Files=12,qcom-gpu`）；全新 cleanroom 重跑、KMD/UMD 配套、
    DWC3/Hibernate 仍待 HT2；相机视频录制复测已完成（见上）。

## 2027-01-02：攻坚 4 —— GPU/ADSP/显示所有权迁回 Windows 驱动（acpi230）

> 阶段文档：[`repro/uefi/stages/woa-acpi230-ht4-win-ownership.md`](../repro/uefi/stages/woa-acpi230-ht4-win-ownership.md)；
> GPU：[`repro/woa/gpu/v3/README.md`](../repro/woa/gpu/v3/README.md)；
> 电池/ADSP：[`repro/woa/battery/README.md`](../repro/woa/battery/README.md)。

- **目标**：按用户顺序 `HT4 → HT3 → HT2` 先啃攻坚 4——把仍由 UEFI
  预初始化的 GPU ZAP、ADSP PAS/PIL 与显示 144 Hz 时序迁回 Windows 驱动，
  并补齐 D0Exit/S0ix/Hibernate 的驱动侧生命周期。
- **UEFI（acpi230/seq=230）**：
  - `Dsdt.asl` 写入**静态 `GPU0`**（`HMRG0830`、`_UID 0`、`_CCA 1`、
    `_S0W 3`、`_STA 0x0F`、`Memory32Fixed 0x03D00000/0x000E0000` + 7 个中断
    `0x14C,0x150,0x151,0x2C2,0x2C6,0x2C7,0x73`），不再依赖 ZAP 后动态装 SSDT。
  - `woa-win-firmware-prepareboot.patch` 改为从 `PianoProductCore.c` 移除
    早期 `MojitoGpuInit()`/`MojitoAdspInit()` 调用、移除
    `MojitoDisplayTimingInit()` 调用，且不再注入 PrepareBoot GPU/ADSP 块、
    不再改 `PianoUsbController.c`（DWC3 保留交接）。
  - 产物：FD `38a1b95d…`、合体 target=1 seq=230 `c2f1a97e…`（zero
    `50d569d9…`）；写前备份 `before_ht4_boot_a.img`（acpi229 `83cdda43…`）。
- **Windows GPU `qcom_gpu 27.1.2.8`（`oem97.inf`）**：
  - 新增 `kernel_km_erhai_gpu/mojito_zap.c` + build 脚本干净 SMC helper
    `MojitoZapSmc`（不碰 x18）；`miniport.c` 在 `GpuMultimediaPower(TRUE)` +
    `GpuPower(TRUE)` 之后、`GpuStart()` 之前调用 `A830MojitoGpuZapLoad(a)`。
  - 关键修复：TZ `a0=1` 重试必须用 `KeSetSystemAffinityThreadEx` 绑核
    （否则重试从 1 变 10 万+失败）；metadata 整页清零；ZAP 认证前须先
    `GpuPower(TRUE)`。结果写 `ErhaiGpuZapDiag`（Stage=7 Status=0 Retries=1
    Cpu=7）。
  - `dpu.c` 的 `A830DpuInitialize` 在 DPU 启动后应用 144 Hz 时序；原生模式
    切换沿用 `A830DpuSetRefresh`。指纹：unsigned `5fceda18…`、signed sys
    `0a6f6110…`、inf `56a43e0d…`、本机原厂 `vpu35_4v.mbn` `58202226…`。
- **Windows ADSP / `mojito_batt 0.9.2.4`（`DriverBuild=0x0924`）**：
  - 新增 `mojito_adsp.c/.h/.S`：读取 `drivers\mojito_adsp\` 68 个本机原厂
    ADSP 文件；DTB（PAS `0x24`/`0x9ED80000/0x80000`）→ Main（PAS `1`/
    `0x9EE00000/0x5600000`），PAS_INIT/SETUP/SEGMENTS/AUTH；metadata 清零、
    SMC 绑核（`KeSetSystemAffinityThreadEx`，最多 1,000,000 次重试）；结果
    写 `AdspLoadDiag`（280 B）。
  - `mojito_batt.c` 在 `IRP_MN_START_DEVICE` 创建 worker 前调用
    `MojitoAdspLoad()`。0.9.2.2 曾把加载放进 `PsCreateSystemThread` worker，
    触发 `DRIVER_IRQL_NOT_LESS_OR_EQUAL 0xD1`；经 EDL 离线替换回可用签名版
    并改回 StartDevice。最终 `92fca85e…`/inf `3fbb080d…`，
    `AdspLoadStatus=0`，DTB Retries=1、Main≈89。
- **cleanroom 接入**：`stage_external.sh --adsp-fw <dir>` 校验并复制 68 文件；
  `--gpu-fw` 强制含本机原厂签名 `gen80000_zap.mbn`（拒绝 Erhai `c67fa4d6…`）
  并覆盖 `pkg_gpu/gen80000_zap.mbn`；`install_all.ps1` 复制 `mojito_adsp`
  到驱动目录。
- **实机验证（2027-01-02）**：
  - GPU `27.1.2.8` PnP OK/Running、`Win32_VideoController` 3840×2560@144、
    DWM/触控/笔/音频/相机/传感器/Wi‑Fi 正常；
  - `mojito_batt 0.9.2.4` Running，电池实时充电（约 41–47%），ADSP 0x48
    阈值/传感器/音频桥保持；
  - 原生 144 模式：`test_native_refresh.ps1 -List` 列出 `144/120/90/60/30`，
    `-Rate 144` 返回 `rc=0 persist=True AFTER=144`，重启后保持；
  - **S0ix**：用户短按电源，Event 506 `11:03:51` → 507 `11:04:33`（约 42 s），
    唤醒后 GPU ZAP Stage 7、ADSP `AdspLoadStatus=0`、144 Hz、电池/设备/link
    全部正常；`HiberbootEnabled=0` 过夜关机电量基本不变。
- **DWC3 试验（未采用）**：在 `PrepareBoot` 调用
  `PianoDwc3ServiceStop(EFI_SUCCESS)` 生成 FD `0030733b…`/target1 seq=231
  `87097412…` 刷机，Windows 能多次进桌面但 `1209:8752` link 始终不建链；
  Windows inbox `urssynopsys`/`ufxsynopsys` 不会重新初始化被 halt 的 DWC3。
  已回退 `boot_a` 到 seq=230 `c2f1a97e…`（回读校验），实验补丁移到
  `private/analysis/ht4_20270102/experiments/`，仓库源码恢复保留交接分支。
- **边界/未完成**：Hibernate/S4 尚无 GPU/ADSP/显示的 resume 重新初始化路径，
  测试后已 `powercfg /h off`、无 `hiberfil.sys`，不要用 `SetSuspendState`
  测 S0ix；DWC3 完整迁移待 Windows DWC3/PHY 驱动或更轻 handoff；GPU 在线
  `pnputil /install` 可能短暂黑屏/丢 link（需正常重启），避免在运行中盲换；
  `BaseRefreshRate` 覆盖、KMD/UMD 版本配套、INF `Firmware.Files`、cleanroom
  全新重跑仍属 HT2。

## 2027-01-01（深夜）：WLAN ACPI 中断补全（GIC_SPI 141→GSIV 173）+ qcom_wlan 19.37 事件驱动

> 阶段文档：[`repro/uefi/stages/woa-acpi229-wlan-irq.md`](../repro/uefi/stages/woa-acpi229-wlan-irq.md)；
> 驱动：[`repro/woa/wcn/qcom-wlan/README.md`](../repro/woa/wcn/qcom-wlan/README.md)。

- **目标**：给 WCN0 动态 SSDT 补 `GIC_SPI 141`（PCIe0 `msi0` → ACPI
  `GSIV 173`）中断资源，去掉 `qcom_wlan` 的 1 ms 连续轮询。
- **实现**：
  - `MojitoPcieSsdt.asl` 的 `WCN0._CRS` 增加
    `Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive) { 173 }`，
    重新生成 `MojitoPcieSsdt.h`（AML 166→175 B）；同时按审计修正把
    `Pptt.aslc` 加入 `AcpiTables.inf`。
  - 候选 FD `fd_acpi229_wlanirq.bin` `1b4214e1…`，合体 BOOT target=1 seq=229
    `83cdda43…`；写前备份 `before_acpi229_boot_a.img` `3d0500e0…`；EDL 写入
    回读 `BOOT_A_VERIFY_MATCH` 后启动成功。
  - `qcom_wlan` 升到 **26.12.19.37**（`oem89.inf`，421,392 B
    `34f697a2…`）：`WcnEvtD0EntryPostInterruptsEnabled` 读取 WDF 中断信息，
    `IntVector != 0` 时 `UseInterrupt=1`；`WcnEvtIsr` 清 DBI `0x830` →
    `WcnEvtDpc` 置 `WorkEvent` 唤醒 worker；未关联阶段 10 ms 控制路径
    watchdog，`JoinAuthorized=1` 后改 1000 ms 仅作兜底，**已去掉 1 ms 连续
    轮询**（无中断资源的旧 SSDT 仍保留 1 ms 兼容回退）。`Diag` 新增
    `UseInterrupt`、`JoinStarted/Associated/Authorized` 与
    `IrqCount/DpcCount/WakeCount/TimeoutCount/IsrSpurious`（约 1 s 刷新）。
  - 过渡记录：19.35 用 1000 ms 全局等待时关联超时；19.36 固定 10 ms 可连接
    但仍是 100 Hz 轮询；19.37 改为自适应最终版。
- **实机验证（acpi229 + 19.37/oem89）**：`IntVector=2048`、`UseInterrupt=1`、
  `JoinAuthorized=1`、`IrqCount≈3340`/`DpcCount≈3284`、`IsrSpurious=0`、
  `TimeoutCount` 约每秒一次级别；WLAN `Up 2.4 Gbps`，网关 10 次 ping
  `1,1,2,2,1,2,3,2,3,1 ms`。
- **边界**：仅验证冷/热启动各一次；长时下载 soak、WPA3 重连压测与
  S0/Hibernate 恢复回归待做；acpi229 可回退到 `before_acpi229_boot_a.img`。

## 2027-01-01（晚）：Windows 视频播放全绿屏修复（Iris STD_CALL + 本机原厂 VPU 固件）

> 源码/复现：[`repro/woa/gpu/v3/README.md`](../repro/woa/gpu/v3/README.md) §1.2；
> 最终驱动 `oem86.inf` / `qcom_gpu 26.12.31.6`。

- **现象**：Bilibili 在 Edge 播放时视频区域整块纯绿；进一步测试发现**不只
  Edge**——本地 H.264/AAC（1280×720）与 HEVC/AAC 测试 MP4 在 Windows 媒体
  播放器中同样纯绿，页面/UI/缩略图正常；Edge 关闭硬件加速走软件路径正常。
- **定位**：
  - 自写 Media Foundation 探针 `mfvp`（D3D11 + DXVA/D3D manager）：软件
    解码和 `ID3D11VideoProcessor` NV12→BGRA 均正常；带 D3D manager 的
    DXVA 路径输出 NV12 全零（Y=U=V=0，转 RGB 即纯绿）。
  - UMD diag（`A830_UMD_DIAG_FILE`）：播放器加载 `msmpeg2vdec.dll` +
    `a830_umd_arm64.dll`，`Iris DECODE_OPEN … hr=0xD00000BB`
    （`STATUS_NOT_SUPPORTED`），逐帧 `End frame fail`/`soft_error`。
  - 临时诊断 KMD（26.12.31.3–31.5，`IrisTrace` 注册表）：Iris 初始化在
    `Smc(0xc2000201, 0x82, 9, meta)` 返回 `R0=-1`；把 `iris.c` 的 SMC
    function ID 第 31 位清掉改用 ARM SMCCC **STD_CALL**（与 UEFI
    `MojitoGpuInit`/Linux `qcom_scm` 一致）后，错误变为
    `0xFFCFFFBB`（TZ 固件认证失败，与 GPU ZAP 用错 Erhai 签名相同）；
    原因是驱动包里的 `vpu35_4v.mbn` 为 Erhai/一加平板 2 Pro 签名版
    （`29e07ac6…`），mojito TZ 只认本机 vendor 签名版
    `58202226…`（076 `super_7.img` `/firmware/vpu35_4v.mbn`）。
- **修复**：
  - `mojito_v3_kmd.patch` 新增 `kernel_km_erhai_gpu/iris.c` hunk：
    `Smc()` 使用 `function & 0x7FFFFFFF`（STD_CALL）；
  - `build_v3_kmd.sh` 默认使用本机原厂
    `private/linux/iris-overlay/vpu35_p4.mbn`（`--vpu-fw`/`MOJITO_VPU_FW`
    可覆盖），拒绝 Erhai 签名哈希 `29e07ac6…`，并把该文件打进包/记录
    manifest；默认版本升至 `26.12.31.6`；
  - 最终包 `oem86.inf`：sys 332,320 B
    `1ca9cb8b10e40d178ab003cf88af3db68562191102f739f2aa1451a0c3b2d9fa`，
    inf `8f6cf76a…`，`vpu35_4v.mbn` `58202226…`；`build_v3_kmd.sh`
    unsigned sys 可复现 `a2d120e4…`。
- **验证**：
  - 31.5 诊断版：`IrisTrace` 全阶段 0，`FirmwareReady=1`；UMD diag 连续
    60 帧 `Iris HW Frame #… OK`（1280×720 约 3.0 ms/帧）；媒体播放器
    H.264/HEVC 测试图正常；Edge 新配置默认硬件加速播放本地 H.264 正常。
  - 31.6 最终版（20:22）：`VC=26.12.31.6` PnP OK，`mfvp` DXVA 60 帧
    `Iris HW Frame … OK`（与 31.5 同代码，仅移除诊断 trace）；后续可重新
    开启 Edge 硬件加速（此前关闭只是临时规避）。
  - **注意**：新 GPU 驱动包安装后 Windows 首次启动可能以 60 Hz 默认模式
    启动，`MojitoRefreshApply` 会把这次模式变化当作外部改变而把
    `BaseRefreshRate` 写成 60；本次已用 `test_native_refresh.ps1 -Rate 144`
    恢复并持久化 144（CC 参数 144/144），升级 GPU 驱动包后需重新确认。
    摄像头视频录制共享 Iris/编码 MFT 路径，尚未在修复后复测。
- **启动取证跟进（2027-01-01 20:51）**：按用户指示开启 Windows 启动日志
  `bcdedit /set {current} bootlog Yes`（原 BCD 备份
  `C:\ProgramData\MojitoDiag\boot\bcd_backup_20270101-205142.bcd`，32,768 B；
  确认值 `bootlog Yes`，下次重启生效）。`MojitoBootWatch` 已包含
  `C:\Windows\Ntbtlog.txt` 采集逻辑；启动卡徽标/转圈族仍未解决。

## 2027-01-01（凌晨二，qcom_wlan 有界停止验证 + MojitoLink 健壮性 + EBS 持久诊断候选）

> 三段并行：qcom_wlan 19.30–19.34 有界 Stop/D0Exit；MojitoLink 服务/主机
> 健壮性版；EbsMarkerDxe EBS 诊断 acpi222→acpi228 实机迭代（最终 acpi228 运行，
> 跨启动持久化受只读存储限制未实现）。

- **qcom_wlan 有界停止/在线更新修复（19.30–19.34，当前 `oem82.inf`）**：
  - 原在线 `/install` 停旧驱动无限等待 worker，并把 `WcnStage8Stop`/MHI/
    TDLS 清理与 `ReleaseHardware` 放在无超时路径，`pnputil` 不返回、WLAN
    `Disabled`。19.30 起 `WcnStopWorker(3000ms)`；超时置 `StopAbandoned`
    并让 D0Exit 直接返回，worker 持有 WDF 设备引用，ReleaseHardware 在
    abandoned 时跳过清理/unmap；D0Entry 遇 `Thread!=NULL||StopAbandoned`
    返回 `STATUS_DEVICE_BUSY`；CE/MHI/DP/Stage6/7/8/TDLS 循环加 Stop 早退。
  - 19.32 在 `Diag` 增加 `RelStage/St7Stage/DpStage/S8Cln/PrepStage/D0EntStage`
    细粒度标记；已有 `D0ExitStage/StopWait/StopAbandoned/ReleaseSkipped`。
  - **实测**：19.32→19.33、19.33→19.34 在线 `/install` 均 `RC=0`（约
    4.8 s），`ACTIVE=26.12.19.33/34`、`PNP OK`、WLAN 自动重连 `Up 2.4 Gbps`；
    `pnputil /restart-device ACPI\HMRW7861\0` 多轮 `RC=0`（4–15 s），
    终态标记 `D0ExitStage=5 StopWait=0 RelStage=5 St7Stage=7 DpStage=7
    S8Cln=4 PrepStage=2 D0EntStage=3`，无 `StopAbandoned`/`ReleaseSkipped`。
  - **诚实记录**：一次 19.30→19.31 早期测试 `pnputil` 仍挂 >78 s（当时只有
    `D0ExitStage=5 StopWait=0` 粗标记），结束后正常重启恢复；带全标记的
    后续连续更新/restart 回归未复现，保留 Diag 标记继续跟踪。19.34 构建
    `.sys` 420,368 B `b3eafcd5…`、`.inf` `789cc211…`、设备重签 `.cat`
    `c7effe96…`；文档见
    [`docs/WOA-qcom_wlan-更新说明.md`](../docs/WOA-qcom_wlan-更新说明.md) 与
    [`repro/woa/wcn/qcom-wlan/README.md`](../repro/woa/wcn/qcom-wlan/README.md)。

- **MojitoLink 健壮性版（`1b845590…`，25,600 B）**：
  - 删除 function 启动后自动 `pnputil /restart-device ACPI\QCOM0C8B\0`
    （历史 2 次/10 s 恢复会造成半枚举/Configuration not set 竞态）；接口缺失
    或主机未配置只轮询等待；
  - `exec` 15 s 上限 + Job Object 杀进程树（超时返回 `0xEE000003`，实测
    `Start-Sleep 60` 16 s 返回、服务存活）；主机 `mojitolink.py open_dev`
    在 `--wait` 内对无设备/未配置半枚举重试；
  - 设备在线部署后连续两次重启日志均无 `restart URS`/`host not configured`，
    直接 `activated` 且 `ping` 恢复。文档/指纹见
    [`repro/woa/link/README.md`](../repro/woa/link/README.md)。

- **EBS 卡徽标/UEFI 诊断（acpi222→acpi228 实机迭代，最终 acpi228 运行）**：
  - `EbsMarkerDxe.c` 增加当前启动诊断变量：`MojitoEbsBoot`（无持久 NV 时固定 1）、
    `MojitoEbsDiag`（stage/layout/wl/lr/ebsc/ebst/sw/pf/pw/ac/am/ps/pe/svc/svs/si/fb/vb/w/h/pitch）、
    `MojitoEbsRaw`（SFS/BlockIo 扫描与读写状态诊断）；`read_ebsdiag.ps1` 读取。
    stage：1 entry/ReadyNotify、2 ready_to_boot、3 EBS event、4 EBS late probe、
    5 EBS returned fail、6 EBS returned success；原有屏幕 ID1/PFR0/PACI/EBS 标记保留。
  - 实测（acpi228）：`MojitoEbsDiag: boot=1 stage=6 lay=new10248 wl=0x82FB2000
    lr=0x82FC97F4 ebsc=1 ebst=0x0 sw=1 swb=0x82FB2000 pf=0x11 pw=0xAA0803EF
    w=3840 h=2560`；`MojitoEbsRaw: stage=4 sfs=9/0 bio=125/0 wb=0 m=? load=E
    store=E size=0`。
  - 跨启动持久化失败链（均已实机刷写验证并回读）：acpi222/223/224 的 NV 变量
    因 B 方案 persist 只读 + `PianoNvFile` 无法写 persist（且 VariableRuntimeDxe
    未打 `prepare_nv_runtime_guard.py` 的 Changes 自增补丁）无法保存；acpi225/226
    写 ESP 末尾 64 KiB / product volume SFS 也失败（SFS 全部只读，product 无
    writable 7–9 MB 卷；LUN4 GPT entry 95 为空）；acpi227/228 扩大句柄扫描并回退
    裸 BlockIo，发现 125 个 BlockIo 全部 ReadOnly（`wb=0`）。**本机 UEFI 无
    暴露的可写存储，`MojitoEbsPrev`/`PREV` 跨启动持久化未实现**；若未来重做需
    在固件中开放受控可写 BlockIo/补 product volume GPT entry 95/改 persist 写路径。
  - 最终指纹：FD `e374004cfd98587222494c5d4eadff38b55e8cf5f0bd2b8666ae76b7fe009f9f`；
    zero `bba1735de93610ed56ae9a77ec561ce8ddb4e20a0cd7ed295bbfa79b0cc36301`；
    target=1 seq=228 `3d0500e0a6ef6647f34c18396734b573953447b5a15458ce5bec426c9b38e885`；
    `EbsMarkerDxe.c` `91ad42eedcdf2868fe6c65ee07019e560230805adb9869352a006773cb584ddb`；
    写前备份 `before_acpi228_boot_a.img`（acpi227 `fe5ab9a9…`）。详见
    [`repro/uefi/stages/woa-acpi228-ebs-diag.md`](../repro/uefi/stages/woa-acpi228-ebs-diag.md)。

- **假关机（快速启动/混合关机失败）根因与修复（2027-01-01 下午实测）**：
  - 现象：2026-12-31 夜选择关机后整夜电量 90%→32%，长按电源无法开机，需组合键
    强制复位。事件日志无 `User32 1074`/`EventLog 6006`/`Kernel-General 13`，
    仅 02:28:49–02:29:14 多次 `Kernel-Power 506/507`（Modern Standby，原因
    Power Button），02:29:14 后无日志；次晨启动 `Kernel-Boot 29` 报
    `Windows 无法快速启动，错误状态 0xC000007B`；`Kernel-Power 41`
    `Checkpoint=16/SleepInProgress=6/BootAppStatus=0xC000007B`。当时
    `HiberbootEnabled=1` 且无 `hiberfil.sys`。
  - 根因：Windows Fast Startup/混合关机在本机进入失败的休眠/Modern Standby
    路径，未执行真正 S5 断电；`mojito_keys` 长按电源映射 Win+X 也阻止长按硬复位，
    只能组合键复位。
  - 修复：设置 `HKLM\SYSTEM\CurrentControlSet\Control\Session Manager\Power\HiberbootEnabled=0`
    （禁用快速启动）；已加入 `repro/woa/cleanroom-26300/src/configure_cleanroom.ps1`，
    `check_cleanroom.ps1` 输出 `FastStartup HiberbootEnabled=... (expected 0)`。
  - 验证（2027-01-01 16:56）：正常关机日志完整：
    `16:56:41 User32 1074 StartMenuExperienceHost` →
    `16:56:43 EventLog 6006` → `16:56:48 Kernel-Power 109 Power Action
    Shutdown Off` → `16:56:49 Kernel-General 13`；随后
    `16:56:50 Kernel-General 12` / `16:57:00 EventLog 6005` 启动；用户确认可
    正常关机并用电源键开机。2027-01-02 用户实测：点关机过夜后电量与关机前
    基本一致，差值很小（用户判断可能为开关机开销；未记录具体百分比）。

- **启动/重启转圈 & PC link 不枚举取证准备（2027-01-01 晚，设备离线期间）**：
  - 复核 2026-12-30/31 旧日志（`private/woa/diag_reboot/`）：正常重启路径为
    `User32 1074 → EventLog 6006 → Kernel-Power 109 → Kernel-General 13 →
    下一次启动`；异常重启在 `1074 → 6006` 后缺少 `109`，下一次启动出现
    `Kernel-Power 41 (BugcheckCode=0, 无 minidump)` + `EventLog 6008`，个别
    时刻（14:02）还有连续 `41 (Checkpoint=8)` / `41 (Checkpoint=0)` 与多次
    启动尝试。卡点更像**服务/事件日志停止后、内核电源转换前**的驱动关停/
    I/O 挂起（重启不受 Fast Startup 影响；qcom_wlan 旧版无界 Stop 是一个
    已修复的候选因素，19.34 起有界停止），而不是早段引导失败。
  - Link 不枚举旧日志（`C:\Windows\Temp\mojito_link.log` 尾部）显示旧服务在
    启动后 10 s 主动 `restart URS try=1/2`，并出现 `restart URS timeout;
    terminating pnputil` 与 `interface missing; waiting`；1b845590 已删除该
    竞态恢复，改为接口缺失时持续轮询、主机侧 `open_dev(wait)` 重试。两部分
    都待设备恢复后进行普通重启/重启后 ping 实测确认。
  - 新增 [`repro/woa/diagnostics/`](../repro/woa/diagnostics/README.md)
    （`boot_watch.ps1` + README，只读取证）：SYSTEM AtStartup 任务 `MojitoBootWatch` 每次启动保存
    `C:\ProgramData\MojitoDiag\boot\boots\<boot-time>\`（system/events/
    history-events/diagperf/pnp/link/wlan/ebs + 240 s timeline），已接入
    `configure_cleanroom.ps1`（`-SkipBootWatch` 可关闭）与 `build_all.sh`；
    `check_cleanroom.ps1` 输出任务状态与最新取证目录。
- **MojitoBootWatch 真机部署与 17:38 重启验证（2027-01-01 17:40–17:50）**：
  - 设备上线后部署 `boot_watch.ps1` / `read_ebsdiag.ps1` /
    `usb_role_status.ps1` 到 `C:\ProgramData\MojitoDiag\boot\`；PowerShell
    AST 校验 `SyntaxErrors=0`；`-CollectOnly` 约 8.5 s 完成，
    `boots\manual-20270101-174048` 生成 12 个文件。快照确认 `HiberbootEnabled=0`、
    `battery status=2 pct=25`、EBS `stage=6 lay=new10248 ebst=0x0`、
    `pnp-bad=(none)`、qcom_wlan Diag 终态
    `D0ExitStage=5 StopWait=0 RelStage=5 St7Stage=7 DpStage=7 S8Cln=4
    PrepStage=2 D0EntStage=3`、WLAN `Up 2.4 Gbps`。
  - 已注册 `MojitoBootWatch`（SYSTEM AtStartup，10 min 上限），并手动
    `Start-ScheduledTask` 验证任务可运行：当前启动生成
    `boots\20270101-173914\` 与 `timeline.txt`（5 s 采样；首行
    `role=2 svc=Running urs=OK ... fn=[USBFN\GENERICUSBFN...] dwm=1 explorer=1`）。
  - **17:38 用户从开始菜单重启的实机路径干净**：
    `17:38:29 User32 1074 → 17:38:31 EventLog 6006 → 17:38:36 Kernel-Power
    109 Power Action Reboot → 17:38:49 EventLog 6009/6005`，无 41/6008。
    本次启动 `MojitoLink` 日志为 `startup raw role=2 / startup desired
    role=2 / usbfn configured; function mode / interface found / activated /
    rx err=170`，在主机约 1–2 分钟后连接前一直保持接口（无旧版
    `restart URS`/`pnputil`），主机随后 `ping`/`exec`/`read`/`write` 正常。
    这是 Fast Startup 禁用 + qcom_wlan 19.34 + MojitoLink 1b845590 后的首个
    普通重启干净样本；若再次卡转圈需查看下一次启动的采集目录。
  - **17:54:46 受控重启（MojitoLink `shutdown /r /t 0`）+ 自动取证验证通过**：
    关机路径 `17:54:46.225 User32 1074 (shutdown.exe) → 17:54:49.497 EventLog
    6006 → 17:54:54.455 Kernel-Power 109 Power Action Reboot → 17:55:05.398
    EventLog 6009/6005`，无 41/6008。`MojitoBootWatch` 在启动后约 16 s 自动
    执行（`history.log`：`17:55:11.547 BOOT_WATCH_START ... dir=20270101-175455
    collectOnly=False`），自动生成 `boots\20270101-175455\` 的 boot 快照与
    `timeline.txt`（`dwm=1@sl explorer=1@s1`, `role=2 svc=Running urs=OK`,
    `fn=[USBFN\GENERICUSBFN...]`；EBS `stage=6 lay=new10248 ebst=0x0`；
    `HiberbootEnabled=0`）；主机 17:55:43 `ping` 通过。重启过程中 17:55:25
    曾短暂枚举 `1209:8750 Generic piano fastboot debug`，随后离线并在
    17:55:43 出现 `1209:8752` 且 link 正常（属引导期瞬态，无卡转圈）。
  - 历史 16:30:33 / 16:37:14 / 16:45:47 各有一次 `Kernel-Power 41
    (Bugcheck=0)` + `6008`，没有 1074/109，且此前最后 System 事件是
    7023/时间同步，属于运行中非正常复位；后续由 `MojitoBootWatch` 跟查。

## 2026-12-31（晚，Wi‑Fi qcom_wlan 间歇掉线根因修复：REO2SW0 ring 0）

> 复现/源码：[`repro/woa/wcn/qcom-wlan/README.md`](../repro/woa/wcn/qcom-wlan/README.md)
> 与 `repro/woa/wcn/qcom-wlan/src/{stage7-dp.c,wcn7861.h}`；最终版 `26.12.19.29`。

- **现象**：长时间下载时 WLAN 突然 RX 冻结（`Get-NetAdapterStatistics` ReceivedBytes
  停在 2.9 GB / 17.3 GB 等），但适配器仍 `Up`、`gw=False`；几秒后 WLAN AutoConfig
  8003 ReasonCode=13（驱动不可达看门狗），teardown 卡在 `ReoPending=1/ReoDone=0`
  15 s 进入 Fatal，WLAN 断开且 0 可见网络，只能重启恢复。19.25 的扫描失败修复
  （`ScanFail*` 非空）并非本掉线根因（19.25 掉线时计数为空）。
- **根因**：`dp.c` 初始化了 `REO2SW0`（ring 0，128 项，exception/defrag 目的环），
  但 `stage7-dp.c` 的 `DcompletionRing()` 只轮询 ring 1..8/21/131/128/130/132，
  **从未消费 ring 0**。诊断版（19.26）在 2.895 GB 冻结时抓到 `R id=0 ent=128
  head=0 rdp=1016`（127/128 填满），而主机侧 `RxPosted=4095`、pending=0、
  RxBlocked=0、Stage8/OS ring 全空。ring 0 条目为 `LINK_DESC` +
  `ROUTING_INSTRUCTION`（指向 host LinkBank link descriptor）。
- **修复**：`DcompletionRing` 纳入 id 0；`DrxExcept()` 消费 ring 0：type-0
  直接 `DrxRecycle()` 回收；`LINK_DESC` 解析 `LinkBank` 中最多 6 个 `msdu_link`
  回收 MSDU RX 缓冲，并通过 WBM SW release ring 121 以 `O[2]=0x44`
  （`SW|PUT_IN_IDLE|MSDU_LINK`）归还 link descriptor。19.27 先仅 drain（验证）；
  19.28 加回收；19.29 清理调试快照（DBG_SNAP）为最终版。19.25 保留运行期扫描
  失败 200 ms 自恢复作为独立健壮性修复。
- **验证**：19.27（`oem75.inf`）2026-12-31 22:54 安装后连续 30 MB/s 下载至
  **>60 GB** 保持 `Up`/`gw=True`，ring 0 持续 head=rdp 且回绕 300+ 异常（旧版
  127 项即死），跨越此前 2.9 GB / 17.35 GB 全部失败点；`RxPosted=4095` 不变。
  19.29 最终清理版构建通过（`.sys` 418,320 B `c3b12fb2…`），`oem77.inf` 已实机安装，完成约 66.7 GB 下载无掉线
  稳定；旧 DriverStore 测试包待按需清理。

## 2026-12-31（深夜）：GPU v3 栈迁移（Erhai 源码 KMD 26.12.31.2 + v3 UMD）

> 复现入口与完整脚本/哈希/限制：[`repro/woa/gpu/v3/README.md`](../repro/woa/gpu/v3/README.md)；
> 总审计：[`docs/审计-2026-12-31-可复现性.md`](审计-2026-12-31-可复现性.md) §9。
> 本条目取代旧 137 栈的“当前”描述；旧 137/144v14 保留为回滚。

- **目标与授权**：用户确认“不丢此前成果（手写笔、原生帧率切换等）”，在 2026-12-31 晚
  把旧闭源 `qcom_gpu` 26.12.4.137 + 144v14/idle-timer 栈升级为 **Erhai 开源
  v3 栈**：KMD 由上游 pinned `df4d7bdc4a3339d51d9ea1c2545072a237a6e282`
  （2026-12-30）的源码 + 本项目 `mojito_v3_kmd.patch` 重建为 **26.12.31.2**，
  UMD/GL/Vulkan/D3D12/编解码/固件来自官方 v3 包
  `Erhai-WoA-Drivers-Standard-1226-1942.zip`（sha256 `fc85b90c…`，v3 211）。
  KMD 源码在源码级实现 mojito 3840×2560 五档时序（30/60/90/120/144）、精确
  144 像素时钟（`PixelRate=(W+80)*(H+20)*hz`）、去掉两处 0.5 ms
  `ExSetTimerResolution(5000,TRUE)`；Umd 仍为官方 211（混版限制见下）。
- **安装踩坑与恢复（真机记录）**：
  1. 第一次 31.1 构建曾误签仓库根目录旧 `qcom_gpu.unsigned.sys`（取整版，代码
     与 214 相同），`pnputil /add-driver /install` 报 `oem72.inf` RC=3010
     `CM_PROB_NEED_RESTART`；随后的重启落入 `0xD1` 蓝屏（`ufxsynopsys.sys`，
     独立 UFS 家庭）或 Code 31 `CM_PROB_FAILED_ADD`（`0xC0000182`，基本显示）。
     用 `pnputil /delete-driver oem72.inf /uninstall /force` 删除失败包后自动回到
     `oem71.inf`（214）并恢复显示。
  2. 正确签名 `build_v3_mojito/pkg_gpu/qcom_gpu.unsigned.sys` 并重建 31.2
     （`oem72.inf`）后，在线 `/install` 仍要求重启（RC=3010）；正常重启经
     强制断电/再开机后 PnP OK、`qcom_gpu` Running、`VC 3840×2560@144` 成功。
     **结论：GPU driver store 在线热替换会触发 Code31/待重启状态，重装/排错
     先备份并按 `repro/woa/gpu/v3/README.md` §5 处理。**
  3. 验证 `oem72` 当前 DriverStore `…81b892396342ecfe`：sys 332,320 B
     `42bbf24f…`、inf 8,769 B `96a0f375…`、cat 13,248 B `0bed26c4…`；EDID/
     驱动代码含精确 144 特征（`09d852b90bdc52b9ed1f8052`）；`StartDiag` stage=10。
  4. 冒烟/回滚：`pre_state/pre_gpu_backup.zip`（19 MB）保存旧驱动/注册表导出；
     旧 137 栈保留回滚步骤；未提交私有文件/固件。
- **原生刷新率 & helper 兼容回退根因修复**：
  - v3 KMD 自己处理 30/60/90/120/144 原生时序，旧的 `mojito_refresh` hook
    驱动不适用；改用 `mojito_refresh_diag.c`（状态/笔时序变体，17,944 B
    `c2018731…`），保留 `\\.\MjtRefresh` `IOCTL 0x222080` 的 `CMD_APPLY` 供
    笔优先 120Hz 硬件直写，并报告 `HookInstalled=1/HookMode=2` 兼容位。
  - 该兼容位让 `MojitoRefreshApply` 的 `driver_native_hook()` 为真，从而使用
    原生 `ChangeDisplaySettingsExW` 对齐 OS/硬件；否则会出现“OS 报 144、硬件
    已切 60”的错配（实测发现并修复）。原生五档 30→120→90→30→144 全 rc=0，
    硬件 DSI/PLL/INTF 寄存器逐档匹配；重启后 helper 自动从启动 144 对齐到
    保存档。
  - 所有旧成果保留：触控 `mojito_touch 1.3.29.0`（最终 `touch-parsed`、
    `FC=4576 Ok=4576 Bad=0 TF=4165 Vhf=4517`），手写笔 `PenFrames=50`、
    `PenArm=68/68`、`PenScan=256`（磁吸需多放回几次，已知），`mojito_bl Raw=509`，
    `dwmredir.dll e1c06362…`，DWM 启动后 0 崩溃；首次 60→120 切档曾
    `FwRecoveryCount=1` 后自愈，属已知切档瞬态。
- **GPU API / 性能实测（2026-12-31）**：
  - `gpubench.exe`（D3D11 1920×1080 256-loop 同步 400 帧）：27.41 ms/帧
    ≈36.47 fps，与旧 137 栈 27.55 ms≈36.29 fps 持平（略快 0.5%）；HLSL 编译、
    staging/map 回读正确。
  - `d3d12mini.exe`：`D3D12CreateDevice(12_0) hr=0`；Queue/Allocator/List 成功。
  - `vkmini.exe`：`vulkan-1.dll` 加载、`vkCreateInstance rc=0`、1 个物理设备。
  - FurMark 2.11.0.4（TubaWinUi3 内）：1920×1080 `FurMark (GL)`（OpenGL 4.6
    Compatibility / Zink on Vulkan 1.4 Turnip / Mesa 26.2.4）31 fps（avg30/
    min29/max33，36.41 ms）；切 **Vulkan 原生**（Adreno 830 / Vulkan 1.4.354）
    **34 fps（avg35/min34/max38，27.55 ms）**，提升 ~10–17%。两轮都 99–100%
    满载、1.1 GHz 起步后热降频到 900–1050 MHz、温度 106–121°C（Sensor 读数），
    无 DWM 崩溃/TDR/重置。
  - TubaWinUi3 毒蘑菇 WebGL（ANGLE→D3D11→Vulkan）：轻松 640×360 62 fps
    （avg59/min5，16.1 ms）、中等 1280×720 9 fps（avg9/min7，110 ms）、
    变态 3206×1800 ~0.44 fps（0 FPS、2249–2636 ms，平均 1）；GPU 99–100%
    满载，中等温升 87→93°C；不是挂起，属于重 shader/ANGLE 负载。
  - 与 NX789J（同 SM8750，FurMark 1080p 31–35 fps）相比：**合成 FurMark GPU
    原始能力已同一档**；但真实游戏（CS2 等）与 3DMark 尚未测，且 WebGL/ANGLE
    重负载、持续散热与 UMD/KMD 配套仍是弱项。
- **复现资产（已入库，不包含 Erhai 源码/官方包/固件/证书）**：
  `repro/woa/gpu/v3/{README.md, mojito_v3_kmd.patch, build_v3_kmd.sh,
  make_catalog.ps1, install_v3_gpu.ps1, install_refresh_diag.ps1,
  verify_v3_gpu.ps1, test_native_refresh.ps1, deploy_v3.sh, probes/*}`；
  `repro/woa/refresh/src/mojito_refresh_diag.c` + `build_diag.sh`；`build_all.sh`
  refresh 组件同时构建 hook 与 v3 diag；`repro/woa/gpu/README.md`/`refresh/README.md`/
  `control-center/README.md`/`THIRD_PARTY.md` 已加版本说明。
  `build_v3_kmd.sh` `/Brepro` unsigned 可复现 `729fb198…`，`build_diag.sh`
  unsigned `5f9e690b…`；`verify_v3_gpu.ps1`/`make_catalog.ps1` 已实机只读/临时目录
  验证通过。
- **仍未闭合/风险**：KMD 31.2（源码 214）与官方 UMD 211 混版（上游提醒需配套，
  实测稳定但非官方组合）；`user_umd_erhai` 源码构建缺未公开的
  `hevc-stream.h`/`h264-stream.h`，未替换 UMD；当前 `oem72` INF 未带
  `Firmware.Files`，依赖旧 137 留下的 `drivers\qcom-gpu` 固件（脚本已提供
  `--fw-copy` 干净安装修正但未重刷验证）；真实游戏/3DMark 未测；旧 DriverStore
  仍有 3 个 214 内容目录待清理（保留回退）；`0xD1 ufxsynopsys.sys` 蓝屏与
  link 半枚举/卡徽标属独立 UFS/启动挂起族，未在本次处理。

## 2026-12-31（晚）：USB-C 扩展坞 Host 里程碑与 UCSI 状态字段排查

> 本节晚于下方“2026-12-31（下午）”审计快照；源码无变更，驱动基线仍为
> `mojito_ucsi` 0.3.1.0、`mojito_link` 6404275e，新增 cleanroom 的 USB 电源
> 配置与文档/排错同步。完整细节见
> [`repro/woa/link/README.md`](../repro/woa/link/README.md) §7/§8 与
> [`repro/woa/usbc/README.md`](../repro/woa/usbc/README.md) 已知限制。

- **USB Host + USB-C 扩展坞实机验证（acpi221 / 26300）**：
  - 控制中心同路径 `force_host.flag` 切换并重启后 `RoleSwitchMode=1`、
    `DesiredRole=1`、`MojitoLink` host mode idle；xHCI
    `URS\VEN_QCOM&DEV_0C8B&HOST\...` 正常；扩展坞由 PD 充电器供电，平板经扩展坞充电（`AC=True Chg=True`）。
  - 扩展坞 `USB2.1 Hub`（`VID_35D6&PID_2510`）与 `USB3.2 Hub`
    （`VID_35D6&PID_3510`）均枚举；ASUS 鼠标（`VID_0B05&PID_1C0C`，HID
    mouse+keyboard）、Kingston DataTraveler 3.0 U 盘（`VID_0951&PID_1666`，
    Ventoy，挂 USB3.2 Hub 走 SuperSpeed）、vivo X300（`VID_2D95&PID_6013`，
    MTP+ADB）同时可用；扩展坞 PD 口接 PD 充电器时电池 `AC=True Chg=True`。
  - **USB 选择性暂停必须禁用**：Windows 默认 AC/DC=1 时，空载 USB2.1 Hub 在
    枚举约 12 s 后被 Kernel-PnP 事件 1010 记为“总线上报告缺少，意外删除”，
    USB2 鼠标失效且后续 U 盘不再枚举；把 `powercfg` 子组
    `2a737441-1930-4402-8d77-b2bebba308a3`、设置
    `48e6b7a6-50f5-4782-a5d4-53bb8f07e226` 的 AC/DC 设为 0 并冷启动后，
    两个 Hub、鼠标、U 盘稳定在线。`configure_cleanroom.ps1` 已自动写入；
    `check_cleanroom.ps1` 增加 `USB_SelectiveSuspend AC/DC` 输出。
  - **USB-C 插头方向**：一面只枚举 `USB2.1 Hub`（USB2 回退），翻 180° 后
    `USB3.2 Hub` 出现，U 盘改挂 USB3.2 Hub（SuperSpeed）；开机时坞已插着
    也可能只出 USB2.1 Hub，翻面/重插即可恢复。
  - 复现时 Host 模式 PC link 按设计不可用；本次远程取证用临时 WiFi 诊断桥
    （自定义 SYSTEM 计划任务），已清理，不属于公开产品/构建。
- **UCSI 状态字段排查（ADSP PPM 限制，不改驱动）**：扩展坞 PD 充电器接入时
  `mojito_ucsi` 的 `Connected=0/StatusRaw=0`（`PowerMode/PowerDirection/
  PartnerType=0`），但 `Polls/Sends` 递增、`Fails=0`，且扩展坞/PD 拔插仍触发
  PPM 连接器变化通知（`Notifies/Kicks` 增加）。仅拔掉扩展坞 PD 充电器（坞仍
  连接）立即恢复 `Connected=1/StatusRaw=0x403d0000/PowerMode=5/
  PowerDirection=1/PartnerType=2/Partner=1`；PC function 模式正常
  `Connected=1/StatusRaw=0x202b0040/PowerMode=3/PowerDirection=0/
  PartnerType=1`。排除驱动侧：补发 `GET_CAPABILITY`/
  `GET_CONNECTOR_CAPABILITY`、跳过 `PPM_RESET`、`pnputil /restart-device
  ACPI\MJTUC001\0` 均不改变 0；实验驱动 0.3.2.0/0.3.3.0 已卸载、原版
  0.3.1.0（`oem8.inf`）恢复。USB/充电/MojitoLink 手动角色不受影响；该字段
  在该场景不可用于判断连接状态。
- **重启转圈/link 失败日志核查（未定位卡点）**：14:02 重启异常期间 Event 41
  全部 `BugcheckCode=0`，`C:\Windows\Minidump` 为空、无 `MEMORY.DMP`，
  6008 对应强制断电；启动后 WER 队列中的 dwm/powershell/ControlCenter 崩溃
  是 12-28～12-30 旧报告延迟上报，当前 `dwmredir.dll` e1c06362 正确、DWM 无
  新崩溃。现象更像重启后固件/引导交接卡住再被强制断电，与 EBS 卡徽标同属
  启动链路问题；具体卡点待后续用画面/串口/启动日志复现。

## 2026-12-31（下午）：电池 0.9.1.0、Modern Standby 复测与可复现性审计

> 本节是 2026-12-31 下午审计时的状态；更晚的扩展坞里程碑见上方“2026-12-31（晚）”条目。下方“2026-12-31（凌晨）”中的 `MojitoRefreshApply` 17,408 B
> `81bb0281…`、Control Center DLL 238,080 B `F9829A4D…` 是当日上午中间态，已被
> 本节的 18,944 B `0bd2008c…` / 238,592 B `5655CF89…` 取代。完整审计见
> [`审计-2026-12-31-可复现性.md`](审计-2026-12-31-可复现性.md)。

- **电池遥测/充电阈值（`mojito_batt` 0.9.1.0）**：`DriverBuild=0x0910`，源
  `7d3fa1df…`，inf `67e902cb…`，设备暂存 `mojito_batt_0910.sys` 63,512 B
  `fa9f2353…`（旧 `_099.sys` 保留）；`DesignedCapacity` 用 prop16，
  `FullChargedCapacity` 固定为 `ReportFullUah`（StartDevice 占位/`LearnedFullUah`），
  SOC≥98% 学习 prop17；新增 `ChargeLimitActive/EffStart/EffEnd` 诊断。
  实机 GSP/内核/WMI 百分比一致（24% ↔ 24.00%，WMI 23.998% 边界向下取整 23%），
  80/75↔关闭 `Ack++ / Fails=0 / LastOk=1`、ADSP 回读 75/80↔95/100、prop10
  12400000 µA 恢复。`src/build.sh` 加 `/Brepro`，unsigned 可复现
  `34d3a82f…`（签名产物随签名时刻变化）。
- **启动显示模式安全修复**：Control Center 仅 144Hz `CDS_UPDATEREGISTRY` 持久化；
  非 144 flags=0；助手 `18,944 B 0bd2008c…`（源 `b6e6f0cd…`）启动若 OS 非 144
  先持久化切 144 再 flags=0 切 `BaseRefreshRate`，外部切非 144 也短暂经 144
  重置持久值；Control Center DLL 238,592 B `5655CF89…`（源 `08c672ee…`），
  apphost 276,992 B `9F71B4D5…`。实机 144→120 与外设持久化切档后
  `GraphicsDrivers\VSyncFreq` 保持 144、active 120。
- **Modern Standby（2026-12-31 两次干净复测）**：11:04:28 506 Idle Timeout →
  11:15:16 507 Power Button；11:34:54 506 Idle Timeout → 11:38:15 507 Power Button。
  两次唤醒后 `vc=3840x2560@120`、DSI `025a005a/0b120112`、INTF `001dc338`、
  PLL `48/ab/2`、SSPP 地址有效、`BL Raw=509`、`Monitor Active=True`、亮度 40；
  第一次有桌面截图，第二次用户确认“刚才我按电源键亮了”。`SetSuspendState(false,true,false)`
  10:40 实测进入 Hibernate（SleepStudy Type 5、Event 41 SleepInProgress=5、无
  hiberfil.sys，挂起至强断电）≠ Modern Standby；Task Scheduler `WakeToRun` 定时器
  未注册为有效唤醒源（`powercfg /waketimers` 空、任务未运行），合成鼠标输入可
  退出（507 Input Mouse）。Dec30 18:30 “带背光黑屏”前日志为 `SetHz120 rc=0`
  但 DSI/PLL 仍 144（旧原生刷新 bug），不是 Modern Standby 状态丢失。
- **可复现性审计（2026-12-31）**：全面检查 48+30 篇文档、110 个脚本与补丁；
  修正内核 `y900-linux-working.patch` 绝对 `.incbin`（恢复上游相对路径）、
  补交 `tools/mojito_usb_proxy.py` 与可移植 `tools/edl.sh`、`build-kernel.sh`
  默认 fragment、cleanroom 脚本 B helper 分区号（`PLAN=b`：16/17/19）与纯
  stock `ESP_FRESH=1`、flash preflight/`CONFIRM_FLASH=1`、`stage_external.sh`
  版本日志、`check_cleanroom.ps1` 新字段；同步 README/status/verify/REPRODUCE/
  RUNBOOK/WOA cleanroom/各驱动 README 的版本与布局。未解决/需用户决策项见审计文档
  （最重要：Git 历史仍含已清除的蓝牙 MAC/序列号路径等，需要单独决定是否重写历史）。

## 2026-12-31（凌晨）：里程碑收尾 —— 原生刷新率、无闪屏笔模式、双芯片互斥

- **原生刷新率切换（Windows 设置 / 标准 API）**：`mojito_refresh` native
  hook-only（18,456 B `4e92988d…`）在 `qcom_gpu` setter 调用点 `0x2a0d8`
  挂钩，调用原 setter 后同步 `ctx+0x924` 并写 MDSS 时序；`ChangeDisplaySettingsExW`
  30/60/90/120/144 均正常，根因（`DXGDEVICE::SetDisplayMode` 频率检查
  `0xC01E0005` → DWM `0xC01E0019` 循环）见 §6。
- **助手 `MojitoRefreshApply.exe`（17,408 B `81bb0281…`，源 `aba1ddd6…`）**：
  - 用户/应用/控制中心改档（系统 `RefreshRate` 或 `BaseRefreshRate` 变化）用
    `ChangeDisplaySettingsExW` 原生同步 OS 模式与硬件；
  - **笔模式只做硬件 MDSS 时序切换到 120**（不调用 `ChangeDisplaySettingsExW`，
    Windows 系统模式保持用户档位如 144），因此拿起/放回笔不触发系统模式切换、
    不闪屏；放回先 `PenWant=0` + 120 保持 250 ms 关笔再切回 144；
  - 笔抬起确认 120 后写 `PenWant=1`/递增 `PenArm`；硬件已是 120 也重新 arm；
  - 助手重启若检测到活动笔会话（硬件 120、`PenWant=1`、`PenEnableStatus!=0`）
    直接接管；启动时若笔在磁吸外不自动切 120（消除登录阶段黑屏）；
  - 自动构建已并入 `build_all.sh` 的 `refresh` 组件并覆盖写入
    `deploy/control-center/`。
- **背光/笔 i2c11 互斥最终状态**：`mojito_bl` 12,304 B `82d9bffd…`
  （`BusLock` 懒创建 + PASSIVE 重试线程 + `SemValid/SemAttempts/SemTimeouts`）；
  `mojito_pen` 21,016 B `8d94060d…`（`OBJ_OPENIF` 打开已有信号量 +
  `SemValid/SemTimeouts`）。`SemValid=1`；人工占锁可阻塞 `mojito_bl` IOCTL 并
  使 pen `SemTimeouts` 增加；原生 120↔144 切换期间错误计数不增长。
- **笔端磁吸唤醒**：笔在磁吸外偶发完全无笔帧时，触摸/显示/助手状态正常
  （`PenWant=1`、`En/Scan=256`、`FwRec=0`，BLE 连接/100%）；停掉助手冻结
  所有软件状态后，仅放回磁吸约 2 s 再拿起即恢复写字 → 属笔端磁吸唤醒/复位，
  不是刷新率或触摸驱动问题。
- **全新启动实机验收（2026-12-31）**：`vc=144`、`refresh=144/144`；
  `mojito_bl PrimaryErrors=0/SecondaryErrors=0/SemValid=1/SemTimeouts=0`；
  `mojito_pen SemValid=1/I2cErrors=0`；触摸 `FwRec=0/FrameBad=0`；
  笔拿起可写、放回/拿起不闪屏、放回后系统/硬件同步 144。
- **复现审计（2026-12-31）**：`build_all.sh` 的 `refresh` 组件现在从仓库源码
  自动构建 `MojitoRefreshApply.exe`（`/Brepro`，`build_refresh_apply.sh`
  `d18f1f70…`；连续两次构建 sha256 均为
  `81bb0281f2c3dcdc92f8742db59190a0c9812d91474a3ff5d545463284f52212`）并覆盖
  写入 `deploy/control-center/`（含 `CONTROL_CENTER_OUT` 预构建目录场景）；bl/pen/
  refresh 构建脚本加 `/Brepro`，干净重建通过（bl 12,304 B、pen 21,016 B、
  refresh 18,456 B）；`check_cleanroom.ps1` 增加 `mojito_bl SemValid/SemAttempts/
  SemTimeouts`、`mojito_pen SemValid/SemTimeouts/Polls/I2cErrors`、`mojito_touch`
  pen/WDT 字段与 `mojito_pen` 服务检查；文档指纹/旧说法同步；设备临时任务/文件
  清理（`MojitoRefreshRestore`/`MojitoPen` 运行，helper `81bb0281…`、bl
  `82d9bffd…`、pen `8d94060d…`、refresh `4e92988d…`，`SemValid=1`，bl/pen
  I2C 错误 0）。
- **已知边界**：Windows 原生模式切换（设置/控制中心改档）期间触摸固件可能
  计一次 FD/FE WDT recovery（`FwRecoveryCount` 增加后自动重下固件，Phase
  回到 touch-parsed 正常）；笔模式只切硬件时序，不触发该恢复。
- **2026-12-31 后续修复（1/2/3）**：
  - **MojitoLink 启动自动恢复**：`mojito_link.exe` 28,672 B `6404275e…`
    （`/Brepro`，源 `ebf3e1ba…`/`c6f5fb63…`）；function 模式激活后 10 s 无主机
    配置（持续 `rx err=170`）或接口缺失 6 s，则关闭句柄并执行有界
    `pnputil /restart-device "ACPI\QCOM0C8B\0"`（6 s 超时，最多 2 次）。实机
    00:56 重启复现未配置：日志 `startup host unconfigured; restart URS try=1
    ms=2093`→`try=2 ms=78`→重新 activated，约 57 s 后主机自动恢复 `ping`，
    无需拔插；00:51 正常启动直接成功。
  - **原生切档触摸 WDT 抑制**：`mojito_touch` **1.3.29.0**（`oem69.inf`，
    `mojito_touch.sys` 302,616 B `3f680faf…`，inf `96fbd2d6…`，源
    `7344e2db…`）增加 `ModeSwitchSeq` 读取（每 8 轮≈64 ms，变化则
    `wdtHoldTicks=200`≈1.6 s 清零 WDT 计数）并把连续 FD/FE 阈值 10→40
    （≈0.33 s）；`MojitoRefreshApply.exe` 17,408 B `81bb0281…`（源
    `aba1ddd6…`）在每次原生 `ChangeDisplaySettingsExW` 前递增
    `Services\mojito_touch\Status\ModeSwitchSeq`。实测 Control Center
    120→144 与外部 `ChangeDisplaySettingsExW` 120→144 共 4 次切换，
    `ModeSwitchSeq` 1→5，`FwRecoveryCount` 始终 0，`Phase=frames-valid`。
  - **Control Center WinUI 重建**：设备端 .NET 8 ARM64 SDK + 离线 NuGet feed
    `dotnet publish` 成功（41 s，499 文件，`MojitoControlCenter.pri`
    1,363,032 B，exe 276,992 B `9F71B4D5…`），`install.ps1` 保留
    `MojitoRefreshApply.exe 81bb0281…` 与 `MojitoPen`，安装后 session 1 启动
    验证通过；UI 文本更新为“助手同步 Windows 显示模式”。
  - **开机长黑屏根因/修复**：Windows GraphicsDrivers 持久化配置残留 **120 Hz**
    （`VSyncFreq` 1213632000/10113600），启动按 120 初始化导致黑屏到助手
    logon+20s 切回 144；已用 `CDS_UPDATEREGISTRY` 持久化 144（`1456358400/
    10113600`），助手 `set_os_rate` 改为 `CDS_UPDATEREGISTRY`，启动对齐同样持久化；
    重启后 `vc=144` 直接可用、用户确认“重启过了，没问题啦”。
  - **Control Center 显示页原生直调**：`MainWindow.xaml.cs`（源
    `82121c2b…`）新增 `DEVMODEW` 与 `EnumDisplaySettingsW`/
    `ChangeDisplaySettingsExW`；`ApplyRefreshRate` 直接调用原生显示 API
    （3840×2560、30/60/90/120/144 Hz；当时所有档位均 `CDS_UPDATEREGISTRY`，
    2026-12-31 后续修正为仅 144 持久化），真正切换前先递增
    `mojito_touch\Status\ModeSwitchSeq`，成功后同时写 `RefreshRate` 与
    `BaseRefreshRate`；驱动 IOCTL 仅用于读回硬件时序/钩子状态和笔页诊断，
    UI 不再使用 `CMD_APPLY`。助手仍负责登录恢复、电池动态、笔优先与外部
    OS 模式变化回写。设备端重建 `MojitoControlCenter.dll` 238,080 B
    `F9829A4D…`（apphost `9F71B4D5…` 未变，499 文件，PRI 1,363,032 B），
    `install.ps1` 保留 helper `81bb0281…` 与 `MojitoPen`。UIA 在
    `MOJITO\mojito` 会话逐档点击 120→90→60→30→144：OS 模式、注册表
    `RefreshRate/BaseRefreshRate`、MDSS 硬件时序每次一致（144 收尾）；
    `mojito_refresh` `HookCalls` 0→5、`LastHookRate` 逐档匹配
    （`ApplyCalls` 同步递增是钩子内部施加时序计数，非 UI `CMD_APPLY`）；
    `ModeSwitchSeq` 5→7→9→11→13→15（UI 自增 + 助手 OS 变化回写各一次），
    `FwRecoveryCount` 9→9 不增长；状态文本更新为“已切换到 X Hz（Windows 原生
    显示模式）”。设备端 SDK/feed/临时脚本和测试任务已清理。
  - **电池遥测与充电阈值修复（2026-12-31）**：`mojito_batt` **0.9.1.0**
    （`DriverBuild=0x0910`，63,512 B `fa9f2353…`，源 `mojito_batt.c`
    `7d3fa1df…`、inf `67e902cb…`，经 `mojito_batt_0910.sys` + 服务 ImagePath
    加载，旧 `_099.sys` 未动）。修复遥测百分比不一致：旧版占位注册缓存
    `MaxCapacity=49149 mWh`，但运行时 `DesignedCapacity`/`FullChargedCapacity`
    都误用 ADSP 动态属性 17（满电 47713、低电 46142 mWh），导致
    `GetSystemPowerStatus` 97% vs WMI 100%；新版 `DesignedCapacity` 用属性 16、
    `FullChargedCapacity` 用本次启动固定的 `ReportFullUah`（StartDevice 从
    `LearnedFullUah` 读取，缺失用 12700000 uAh=49149 mWh），
    `Capacity=ReportFull*SOC/10000`；原始属性 17 存 `AdspFullUah`，SOC≥98%
    时学习到 `LearnedFullUah` 供下次启动反映真实满容量。实机重启后
    `SystemBatteryState.MaxCapacity`=WMI `FullChargedCapacity`=Design=49149 mWh，
    GSP `Pct=24` 与内核 24.00% 一致（WMI 在 23.998% 边界向下取整 23%）。
    充电阈值新增 `ChargeLimitActive/EffStart/EffEnd` 诊断并明确 ADSP
    `ChargeCtrlEn=1/95/100` 为“不限制”固件常态；实测切换 80/75→关闭：
    `Ack` 递增、`Fails=0/LastOk=1`，ADSP 回读 75/80→95/100，物理限流恢复
    12400000 uA；Control Center 文案更新为“不限制（充满 100%）/ 阈值目标
    100%/95%/ADSP Enable=1”。
  - **启动显示模式安全修复（2026-12-31）**：发现 Control Center 原生直调
    把 120 Hz 以 `CDS_UPDATEREGISTRY` 持久化后，冷启动会带背光黑屏（启动模式
    set 早于 qcom hook 安装，`hookcalls=0`、`ctxref=0`；助手切到 144 立即恢复）。
    修复：Control Center 只对 144 Hz 用 `CDS_UPDATEREGISTRY`，其他档位 flags=0；
    助手 `MojitoRefreshApply.exe` 改为 18,944 B `0bd2008c…`（源
    `refresh_apply.c` `b6e6f0cd…`），仅持久化 144，启动若 OS 非 144 先原生
    切 144 持久化再切到 `BaseRefreshRate`（不持久化），外部应用/设置切到
    非 144 也短暂经 144 重置启动模式再回目标档。设备端重建 Control Center
    `MojitoControlCenter.dll` 238,592 B `5655CF89…`（源 `MainWindow.xaml.cs`
    `08c672ee…`，apphost 不变）；UIA 验证 144→120 后 active/注册表为 120/120
    但 `GraphicsDrivers` `VSyncFreq` 保持 144（1456358400/10113600）；模拟
    设置型外部 144→120 持久调用后仍保持 144/active120；重启后新增 0.9.1.0
    电池验证通过（验证期间一次重启触发既有 EBS 卡徽标，按恢复流程重启后
    进入系统并完成上述验证）。
- **提交记录**：`64be392`（原生刷新率 + 背光/笔信号量）、`f213028`（活动笔
  会话接管 + 笔端唤醒记录）、`4e3f878`（笔模式硬件-only 消闪）、`7e68373`
  （ADS610X0 ToF）、`34719a8`（复现审计）、`764d2de`（MojitoLink 启动自动恢复
  + 触摸 1.3.29.0 WDT 抑制 + 控制中心重建 + 持久化显示模式；已推送
  `origin/main`）。

## 2026-12-30（更深夜）：Windows 原生刷新率切换修复 + 背光 i2c11 互斥修复

- **原生刷新率切换修复**：`mojito_refresh.sys` 升级 native hook-only 版
  （18,456 B `4e92988d…`，源 `mojito_refresh.c` `5ce8bfb6…` +
  `setter_hook.S` `848260bf…`）：驱动启动时校验 `qcom_gpu` 144v14 特征
  （`0x11dbc` 入口 `0xd10243ff`、`0x11dc4` `0x51007828`、`0x11dcc`
  `0x7101f91f`、`0x2a0d8` 调用点 `0x97ff9f39`），在 `0x2a0d8` 安装
  `bl MjtRefreshSetterTrampoline`，C 钩子先调用原 setter `0x140011dbc`，
  再把 `*(UINT32 *)(ctx+0x924)` 更新为请求 rate，最后 `ApplyTimingCore`
  写 MDSS DSI/INTF/PLL 时序。不安装旧 `0x2c34c` legacy-surface skip。
- **根因**：`dxgkrnl!DXGDEVICE::SetDisplayMode`（`0x29a468`）在
  `0x29a670–0x29a828` 调 `IsFreqWithinToleranceRange`，比较新 GDMI 与主
  allocation 的 `DescribeAllocation` 刷新率；`qcom_gpu!DescribeAllocation`
  （RVA `0x27280`，辅助 `0x1610c`）读 `ctx+0x924` 得到陈旧 144，切 120
  失败返回 `STATUS_GRAPHICS_PRESENT_MODE_CHANGED`（`0xC01E0005`），每源
  bit9 未置位，DWM 调 `PresentMultiPlaneOverlay3` 得
  `STATUS_GRAPHICS_SETDISPLAYMODE_REQUIRED`（`0xC01E0019`），循环
  `SetVidPnSourceOwner`/`ReleaseVidPnSourceOwner` → `ClearPrimaryVidPnSource`
  清 bit8/bit9 → `SetVis(FALSE)`，黑屏约 15 s 回滚。hook 同步 `ctx+0x924`
  后频率检查通过、bit9 保持、呈现正常。
- **助手同步**：`MojitoRefreshApply.exe`（17,408 B `81bb0281…`）增加
  `EnumDisplaySettingsW`/`ChangeDisplaySettingsExW`；hook 激活时（状态
  `installed=1 mode=2`）启动对齐 OS 模式到 `BaseRefreshRate`，检测到原生
  OS 刷新率变化回写 `BaseRefreshRate`/`RefreshRate`，控制中心改
  `RefreshRate` 时反向调用 `ChangeDisplaySettingsExW` 对齐 OS 模式。
  笔模式最终改为**纯硬件 MDSS 时序切换**（不调用 `ChangeDisplaySettingsExW`，
  Windows 系统模式保持用户档位 144，因此放回/拿起不闪屏）；先确认 120 再写
  `PenWant=1`/`PenArm`；离开 120 先 `PenWant=0` 并保持 120 时序 250 ms 再切回
  `BaseRefreshRate`；拿起笔即使硬件已是 120 也重发 `PenArm`。Windows 原生模式
  切换只用于用户/应用改档（系统设置或 `RefreshRate` 变化时）。助手重启检测到
  活动笔会话（硬件 120、`PenWant=1`、`PenEnableStatus!=0`）直接接管；启动时若
  笔在磁吸外不自动切 120。实机验证：笔可正常书写、放回/拿起不闪屏，放回后
  系统/硬件同步回 144。另发现笔在磁吸外偶发无笔帧时触摸/显示/助手状态正常，
  仅放回磁吸约 2 s 再拿起恢复（笔端磁吸唤醒/复位）。
- **实机验证（2026-12-30，acpi221 cleanroom）**：标准
  `ChangeDisplaySettingsExW` 切 120 与 144 均 rc=0，`EnumDisplaySettings`/
  `Win32_VideoController` 分别报告 `3840x2560@120` 与 `@144`；钩子
  `hookcalls` 2→3、`applyCalls` 同步递增；MDSS 寄存器与模式表一致
  （120：`025a005a/0b120112/0b2b02a9`、`intfPeriod=001dc338`、`48/ab/2`；
  144：`02400040/0a360036/0a4f0267`、`0018d080`、`d5/b8/2`）；助手日志
  `saved=120 activity=5` → `saved=144 activity=5`，注册表档位同步。
  重启后服务 Auto/Running，`EnsureAutoPatched` 开机自动挂钩
  （`installed=1 mode=2`，首次 `hookcalls=1`），DWM 无异常。
- **背光渐变修复**：原生刷新测试后出现屏幕上方暗下方亮渐变，定位为双
  KTZ8869 主/副芯片亮度不一致：旧 `mojito_bl.sys` 与 `mojito_pen` 在 i2c11
  并发访问（`SecondaryErrors`/`I2cErrors` 随模式切换增长）。`mojito_bl`
  源码已共享命名信号量 `\BaseNamedObjects\MojitoI2c11`，并改为首次
  `BusLock` 时懒创建/重试（system 启动阶段命名目录可能未就绪）；最终构建
  12,304 B `82d9bffd…` 增加 PASSIVE 重试线程与 `SemValid` 状态；
  `mojito_pen` 修复打开已存在信号量缺少 `OBJ_OPENIF` 导致加锁退化的 bug
  （8d94060d…，状态 `SemValid=1`）。人工占锁可阻塞 `mojito_bl` IOCTL 并使
  pen `SemTimeouts` 增加；原生 120↔144 切换测试中 `SecondaryErrors`/
  `I2cErrors` 均不再增长，用户确认背光视觉正常。
- 文档同步更新：`repro/woa/refresh/README.md` §6、`gpu/README.md`、
  `control-center/README.md`、`backlight/README.md`、`cleanroom-26300/README.md`、
  `docs/status.md` 等。

## 2026-12-30（深夜）：ADS610X0 ToF 原生近接传感器接入

- **目标**：把 SSC 的 ADS610X0 ToF `proximity` 传感器接入 Windows 原生
  `Windows.Devices.Sensors.ProximitySensor`，供标准 API/应用使用。
- **客户端**：`mojito_sensors_live.c` 增加 `proximity` 发现/使能（stream_type=1
  on-change）；解析 SSC 消息 `769`（`near`/`distance`/`accuracy` varint），写入
  `\\.\QcomSensorData` record 4（near +0、distance cm +4、accuracy +8），
  日志记录原始值变化。
- **HID 驱动**：`mojito_sensors` **1.0.0.8** 增加第 4 通道（Report ID 5，
  Record 4）；report descriptor 追加 236 B Human Proximity collection
  （Usage Page 0x20 / Usage 0x12；presence 0x04B1、out-of-range 0x04B3、
  range 0x04B2，unit exp -3 即 mm；总 895 B），feature 24 B（interval 100 ms、
  min 100 ms、range min 0 / max 65535 mm）。原始 distance 按 SSC/Android
  惯例为 cm，驱动 ×10 得到 mm（far=5 → 50 mm）。
- **验证（Windows 11 ARM64 26300，acpi221 cleanroom）**：驱动绑定
  `oem68.inf`（1.0.0.8），恢复后出现 `HID Human Proximity Sensor`
  （`HID\HID_DEVICE_SYSTEM_VHF&COL04`）；`ProximitySensor.GetDeviceSelector()`
  返回 1 个设备，`FromId()` + `GetCurrentReading()` 返回
  `IsDetected=False DistanceInMillimeters=50`；ALS/gyro/accel 读数与 Simple
  Device Orientation 保持正常。`DriverBuild` 诊断新增 `ProxReads/ProxSubmits/
  ProxNear/ProxDistance/ProxAccuracy/FeatProx/RepProx`，`ProxSubmits` 持续增长。
- **产物**：`mojito_sensors.sys` 33,816 B signed `b6300adb…`；`mojito_sensors.inf`
  `07e01111…`（1.0.0.8）；`mojito_sensors_live.exe` 26,624 B `de1868d8…`。
  本机 Linux `make_cat.py` 生成的 catalog 被 `pnputil` 报哈希不符，设备端
  `New-FileCatalog -CatalogVersion 2.0` + `Set-AuthenticodeSignature` 重建后
  安装成功（cleanroom `install_all.ps1` 已采用该流程）。构建/说明见
  `repro/woa/sensors-win/README.md`。

## 2026-12-30（深夜）：触摸 WDT 回归与首次拿笔修复（1.3.26 → 1.3.28）

- **问题**：1.3.25/1.3.27 触摸偶发卡顿，状态显示 `LastF0..F3=0xFDFDFDFD`、
  `FrameBad` 激增、`FwRecoveryCount` 递增（固件 WDT 后重下载约 9–10s，用户
  需要多次点击才恢复），与历史 WDT 同类但触发点变为 144Hz 启动/在线驱动
  更新后的笔命令路径；同时 1.3.26/1.3.27 首次拿笔常无反应、放回磁吸再拿
  才正常。`pnputil /restart-device` 报“设备正在等待系统重新启动”
  （在线驱动安装 pending reboot）。
- **修复（`mojito_touch 1.3.28.0` + `MojitoRefreshApply`）**：
  - `PenWant`：仅当刷新助手切到 120Hz 时写 `PenWant=1`；144Hz 下保持 0，
    worker 启动不再下发笔命令，并在固件下载后执行 `0x7F 0x11`+`0x7B=0`
    笔状态复位；回到 144Hz 时主动关扫描/关 support_pen 并停周期扫描。
  - `PenArm`：120Hz 下执行规范化臂序列 `0x7F 0x11`→`0x7B=0`→`0x7B=1`→
    200ms→`0x7F 0x10`→200ms→`0x7F 0x10`，覆盖首次拿笔单次 enable 不生效
    的问题。
  - `WorkerSeq`：触摸 worker 启动写序号；助手感知重启后若目标为 120Hz
    自动重发 `PenArm`/`PenWant`。
  - 在线 `pnputil /add-driver ... /install` 返回“需要重启计算机”时，必须
    重启后再评估；本次重启到 1.3.28 后用户实测触摸稳定、第一次拿笔即可
    书写、放回恢复 144Hz，`FwRecoveryCount=0`。
  - 构建产物：`mojito_touch.sys` 302,616 B sha256 `8f7f94b8…`，INF
    `DriverVer 12/30/2026,1.3.28.0`，设备绑定 `oem66.inf`。
- **审计复现**：`build_all.sh --only touch` 与 `build_refresh_apply.sh`
  均从当前源码重建；`MojitoPen` 发布沿用 1.3.24+ 的 8.0.428 命令。历史
  1.3.25 部署记录保留在下一节。

## 2026-12-30（晚）：手写笔自动 120Hz（笔优先）与 1.3.25.0 笔重使能

- **目标与结论**：NT36536 TDDI 只在原生 120Hz 时序产生笔帧；30/60/90/144Hz
  下真实笔帧不可用（144 为 qcom_gpu 144v14 超频；OEM Android 全局手写笔模式
  也强制 120Hz）。因此不做“非 120Hz 出笔”，改为**笔优先自动切换**：拿起笔
  →临时 120Hz 并重发笔使能，放回磁吸→恢复用户选择档位。
- **`MojitoRefreshApply.exe`（`repro/woa/control-center/src/refresh_apply.c`）**：
  - 默认 `PenPriority=1`；读取 `Services\mojito_pen\Status` 的 `HallNear`
    （磁吸位/离座，磁吸放回双次 100ms 防抖）与 `HidActivity`（触摸膜任意非零
    报告，含拿笔 `0x0605`，作为快速提前触发），以及 `Services\mojito_touch\Status` 的
    `PenFrames/PenTailFrames/PenIdSeen/PenOtherCount/PenNonFF`；
  - 笔离座/触膜活动→目标 120Hz；笔回磁吸→恢复 `BaseRefreshRate` 保存的
    真实用户档位。`RefreshRate` 在笔模式期间临时写为 120，`BaseRefreshRate`
    保存用户原选择，避免控制中心启动时 `ApplySavedRefreshIfNeeded()` 把
    保存的 144 重新盖到硬件上（2026-12-30 实测根因：重新打开控制中心会把
    硬件从 120 改回 144，导致笔无反应）；用户手动改刷新率会更新
    `BaseRefreshRate` 并覆盖当前笔会话，下次拿起重新进入自动模式；
  - 每 200ms 读取实际 MDSS 时序（IOCTL `CMD_STATUS`），若被其他进程改掉则
    重新施加目标并重写 `PenArm`；启动时从实际硬件率初始化，不因助手重启
    打断正在使用的笔；
  - 写 `Services\mojito_touch\Status\PenArm`（递增）请求触摸驱动重使能。
- **`mojito_touch` 1.3.25.0（`repro/woa/touch-hid/`，设备绑定 `oem1.inf`）**：
  工作线程每 128ms 检查 `PenArm`，变化且非 0 时执行完整重使能序列
  `MojitoPenEnable()`（`0x7B=1`）→ 200ms → `NvtSetPage(EVENT_BUF)` →
  `MojitoPenScanOn()`（`0x7F 0x10`），写 `PenArmAck`/`PenEnableStatus`/
  `PenScanStatus`。解决“切到 120Hz 后硬件已是 120 但笔无反应，必须重启触摸”
  的问题。产物的 `mojito_touch.sys` sha256 `72d04ecf…`（301,592 B），INF
  DriverVer `12/30/2026,1.3.25.0`。
- **`MojitoPen` 助手**：任意非零 Report ID 2（含 `0x0605` 握持/唤醒）都会
  递增 `Services\mojito_pen\Status\HidActivity` 与 `HidActivityTime`；
  助手启动时先写一次 `HidActivity` 建键，避免第一份报告被刷新助手当作基线
  吞掉。Linux 可用 .NET 8 `dotnet publish -p:EnableWindowsTargeting=true`
  交叉发布 win-arm64（实机验证）。
- **其他修复**：磁吸在位时残留 TDDI 笔帧/触摸膜报告不再误触发 120Hz；笔放回
  磁吸瞬间忽略 1.2s 触摸膜报告；`control-center/install.ps1` 初始化
  `BaseRefreshRate`/`PenPriority=1`，注册后立即启动 `MojitoRefreshRestore`
  并加失败重启策略。
- **复现构建（2026-12-30 审计验证）**：
  `bash repro/woa/build_all.sh <YARP_ROOT> <OUT> --only touch` 产出 1.3.25.0
  `mojito_touch.sys`/`inf`（`INF` sha256 `d95d1f4a…`；`sys` PE/签名时间戳
  不同哈希会变，部署产物 `72d04ecf…`）；
  `SDK_PKG=... CLANG_BIN=... bash repro/woa/control-center/src/build_refresh_apply.sh <out.exe>`
  构建 `MojitoRefreshApply.exe`（13,824 B，无警告）；
  `dotnet publish repro/woa/stylus/helper/MojitoPen.csproj -c Release -r win-arm64
  --self-contained true -p:EnableWindowsTargeting=true -o out` 发布 `MojitoPen`。
  设备侧部署已完成并清理临时脚本/任务（仅保留 `MojitoPen`/`MojitoRefreshRestore`/
  `MojitoSensorsLive`/`MojitoWiFiWatch` 等正式任务）。
- **实机验收（2026-12-30 晚）**：用户测试“拿起笔自动 120Hz 且第一次落笔可用、
  放回磁吸自动恢复 144Hz 且不再自行跳 120”；诊断为控制中心重启覆盖 144
  后，改为 `BaseRefreshRate` 方案并确认正常。设备当前 `oem1.inf` 1.3.25.0、
  `PenPriority=1`、`BaseRefreshRate=144`、`RefreshRate=144`（磁吸位）、
  `PenArm=PenArmAck`；清理了历史临时测试任务/脚本（`PenCycle`/`CycleDisp`/
  `ShotNow`/`WakeDisp`/`WakeMouse`/Ble*/BtClassic*/ChkPwrUser 等）与
  `C:\Windows\Temp` 旧诊断文件。

## 2026-12-30：手写笔触膜手势接入与 CPS8601 常驻充电遥测

- **触膜手势协议**：由 `MojitoPen` 助手读取 BLE HID Report ID 2（COL02，21-bit
  自定义 Consumer usage），实测映射：
  `0x0601` 双击，`0x0613` 上滑，`0x0612` 下滑，`0x0619`/`0x0620` 捏压按下/松开，
  `0x0623`/`0x0624` 笔尾按下/松开。原厂 ZUI `BluetoothPenUtils` 的
  `buildTouchfilmEnable` 对应 FE41 命令 `08 06 flags`（bit0 双击、bit1 三击、
  bit2/3 滑动、bit4 捏压、bit5 笔尾）；助手在连接时经 FE40/FE41 写 `08 05`
  （触膜模式）和 `08 06 3F`（全开），笔回执 `08 06 3F 01`；仅有效手势按下事件
  计入 `GestureCount`。默认动作：双击打开控制中心、上滑 PageUp、下滑 PageDown，
  捏压/笔尾默认无操作；均在 `Services\mojito_pen\Parameters` 可调。
- **用户态助手** `repro/woa/stylus/helper/`：`MojitoPen.exe` 由计划任务
  `MojitoPen` 登录后 10s 启动（`MOJITO\mojito` 交互会话 Highest），负责 HID
  读取、FE41 使能、状态写入、`StartService("mojito_pen")`；日志在
  `C:\ProgramData\MojitoPen\MojitoPen.log`。
- **常驻 CPS8601/Hall 驱动** `repro/woa/stylus/pen/`：`mojito_pen.sys`
  - 通过 i2c11（GPIO12/13）初始化并轮询 OCH1909 Hall @0x0c 寄存器 0x14，
    仅 `HallNear=1`（磁吸就位）时给 CPS8601 上电（GPIO127/129），离开即断电；
  - 读取 CPS8601 @0x41 INT，bit5 ASK 时发 FSK 401（`20 04 01 01`）唤醒笔，
    解析 0x85/0x84 包（pen_type、MAC、charging_status、soc），写
    `Services\mojito_pen\Status` 的 `Present/Docked/Charging/Soc/ChargeState` 等；
  - 实机验证：笔在磁吸位 `Present=1/Docked=1/Charging=1/Soc=97..100/ChargeState=1/HallNear=1`，
    控制中心手写笔页磁吸卡片显示“磁吸就位：是 · 充电：是 · 笔身电量 97%”；
    停止驱动时恢复 GPIO 并清空在位状态。
  - i2c11 串行化：`mojito_pen` 与 `mojito_bl` 源码均使用命名信号量
    `\BaseNamedObjects\MojitoI2c11`；当前设备上的 `mojito_bl.sys` 为旧构建，
    为避免重载重置背光暂未替换，运行期间不调背光，下次 cleanroom/重启后生效。
- **清理**：移除旧 `mojito_pen_ctl2` 服务与临时 `.sys`；`mojito_pen` 服务为
  `DEMAND_START`，由助手拉起。
- **用户验收（2026-12-30）**：触膜手势、控制中心“手写笔”页的动作映射
  （双击/上滑/下滑/捏压/笔尾下拉框、启用开关、恢复默认）与磁吸充电显示
  全部实测正常；动作修改立即写入 `Parameters` 生效，无需重启。
- **控制中心手写笔页精简（2026-12-30 晚）**：调试字段合并到底部单一
  “调试信息”卡；顶部状态卡合并 120/144 Hz 模式；新增“手写笔测试区域”
  画笔/压感/坐标测试卡。电量统一：磁吸在位优先 CPS `Soc`，否则优先
  `MojitoPen` 通过 BLE Battery Service 读取的 `BleBattery`，最后回退
  `mojito_touch` 的 `PenBattery`；大卡片与磁吸卡片同源，解决 100% 与 98%
  不一致。
- **注册表键重建事故与修复（2026-12-30 晚）**：`configure_cleanroom.ps1` 曾对已存在的
  `Power\User\PowerSchemes` 等注册表键执行 `New-Item -Path ... -Force`；PowerShell 5.1
  的注册表提供程序会删除并重建该键（已实机最小复现），导致 `PowerSchemes` 子键清空，
  重启后电源按钮动作与 Power Mode 三档消失。已改为先 `Test-Path` 再创建（覆盖
  nxbt/location/lfsvc/Wlansvc/PowerSchemes/mojito_batt/ControlCenter Parameters），并在
  configure 中幂等补回三层 `mojito_pwr` overlay EPP 键（`961cc777`/`3af9b8d9`/`ded574b5`）；
  实机已 `powercfg -restoredefaultschemes` 并恢复 `PBUTTONACTION=4` 与 overlay 键。提交
  `12dc367` 及后续脚本加固已推送 `main`。
- **同类问题审计（2026-12-30）**：全仓 `.ps1` 排查 `New-Item -Force` 注册表重建（已全部改为先
  `Test-Path`）；`control-center/install.ps1` 复制前同时停止 `MojitoRefreshApply`，避免升级/
  重装时文件占用；`mojito_pen` 增加 Hall 初始化失败重试并把错误 power-cycle 移出 i2c 信号量；
  `mojito_bl` 共享信号量等待 2 s 并检查获取结果。

## 2026-12-30：手写笔 BLE 配对（nxbt 0.2.1 手写笔 shim）

- **现象**：Lenovo Tab Pen Pro 2（Maxeye HVE7148T / PARKER-V3）在 Ubuntu BlueZ
  可见（BLE 扩展广播），Windows 设置/扫描始终看不到；Windows
  `BluetoothAdapter.IsExtendedAdvertisingSupported=False`。
- **根因链**：① Windows 只做传统 LE 扫描，收不到扩展广播；② Windows 初始化
  发出的传统 LE 扫描/广播命令会让本控制器随后以 `Command Disallowed` 拒绝
  `LE Extended Create Connection`；③ 笔的 HID Report Map 的 Consumer 报表 21 bit
  未字节对齐，Windows HID 校验失败；④ Windows ATT 长读在笔返回 22 字节 Read
  Response 时按 MTU−1 跳到 offset 122，漏读中间块。
- **修复（`repro/woa/wcn/src/nxbt.c` 0.2.1，`PenShim=1` 门控）**：伪造并拦截
  传统 LE 扫描/广播命令；Windows 扫描时注入传统 ADV_IND；把笔的 LE Create
  Connection 改写为 LE Extended Create Connection 并回写 Legacy Connection
  Complete；双向强制 ATT MTU=23；在 ATT Report Map 响应中补 3 bit padding
  （`95 03 75 01 81 01`）。地址只通过注册表 `PenLo/PenHi`（或 `PenAddr`）提供，
  不入库。
- **验证**：用 `DeviceInformation.Pairing.Custom.PairAsync(ConfirmOnly)` 完成配对；
  Windows 创建 `Bluetooth Low Energy GATT compliant HID device`、`HID-compliant
  mouse`、`HID-compliant consumer control device`；电量 PnP 属性
  `{104EA319-6EE2-4701-BD47-8DDBF425BBE5} 2 = 100`；重启后触发 401 唤醒，笔自动
  回连、HID 节点恢复 OK。注意 `PenShim=1` 期间其他 BLE 外设无法被扫描发现，传统
  蓝牙不受影响；设 `PenShim=0` 并重启蓝牙设备可恢复普通 BLE。

## 2026-12-29：qcom_gpu 空闲 0.5 ms timer 修复

- **问题**：`qcom_gpu.sys` 在 `StartDevice` 的正常/错误两条路径调用
  `ExSetTimerResolution(5000, TRUE)`（5000×100ns=0.5 ms），只有 cleanup
  根据保存的返回值释放；只要 GPU 驱动运行，系统长期处于 0.5 ms timer
  （`NtQueryTimerResolution Current=5000`），`powercfg /energy` 也报告高精度
  timer 请求。
- **修复**：新增 [`repro/woa/gpu/patch_qcom_gpu_idle_timer.py`](../repro/woa/gpu/patch_qcom_gpu_idle_timer.py)，
  将两处 `blr x8`（raw 文件偏移 `0x2578c`/`0x25874`）替换为
  `mov w0, wzr`，使 `str w0,[x19,#2292]` 保存 0：不再请求 timer，cleanup
  的释放分支也跳过；其他指令/PE 数据不变。`stage_external.sh` 已按
  `patch_qcom_gpu_multimode.py → patch_qcom_gpu_idle_timer.py → 签名`
  自动应用。unsigned 输出 sha256 `e24e50c9…`，测试签名体 220,688 B
  sha256 `6e842104…`（签名时间会使签名后哈希变化）。
- **实机验证（2026-12-29）**：按既有 DriverStore 就地替换流程（备份旧驱动
  `C:\ProgramData\MojitoDiag\backup\qcom_gpu_144v14_cur.sys`，旧 hash
  `e8179598…`）重启两次后：`NtQueryTimerResolution` 从 `Current=5000` 变为
  **`Current=156250`（15.625 ms）**；`qcom_gpu` Running、`ACPI\HMRG0830\0`
  OK、`dwm`/`explorer` Responding、`Win32_VideoController` 3840×2560@144、
  WLAN `Up 2.4 Gbps`、启动后 `Application Error` 中 `dwm.exe` 事件 0。
  实际拔电续航和 `qcom_wlan` TWT 仍待测；详见
  [`repro/woa/gpu/README.md`](../repro/woa/gpu/README.md) §3.5。

- **手写笔遥测与控制中心手写笔页（2026-12-29）**：
  - `mojito_touch` 1.3.17/1.3.18：解析格式 `0x01` 笔块 `point_data[78]`
    电量（`PenBattery`，实机原装笔读 100%）、`[79]` 校验和与格式 `0xF1`
    笔 ID（当前返回占位 `FFFF/FFFF`，未识别）；worker 启动清零 Status
    并保留原有 8 ms IRQ/WDT 逻辑。设备实机 `PenFrames=408`、压力 2171、
    倾斜/悬停正常；构建产物 `mojito_touch.sys` 298,520 B sha256
    `12b67599…`，INF `1.3.18.0`，设备绑定 `oem5.inf`（用 `mjt_touch.pfx`
    在设备重签 catalog）。详细记录见
    [`repro/woa/touch-hid/README.md`](../repro/woa/touch-hid/README.md)。
  - `Mojito 控制中心` 新增概览手写笔卡片与“手写笔”页（电量、压力/倾斜/
    侧键/笔 ID 状态、120Hz/144Hz 一键切换）；Linux 无法构建 WinUI，在
    设备上用 `C:\Windows\Temp\ccbuild`（上传 dotnet-sdk-8.0.428-win-arm64
    + nuget_feed 离线源）清空 `bin/obj` 后 `dotnet publish`（PRI 1,360,856 B，
    500 文件），在 `MOJITO\mojito` 交互会话启动验证无崩溃。
  - 磁吸充电：从原厂 `vendor_boot.img` 的 vendor ramdisk 提取到
    `lib/modules/cps_wls_charger.ko`（CPS8601 发射器，i2c11 @0x41，GPIO
    87/127/129，含 `MTPCPS8601`/`MTPBootloader8601` 固件数组）与
    `dhall_och1909.ko`（Hall @0x0c，IRQ GPIO54）；Windows 尚无驱动，
    充电状态/控制待移植，app 已预留 `Services\mojito_pen\Status`
    （Present/Docked/Charging/Soc）。

- **手写笔笔尾/橡皮与 OEM 手势排查（2026-12-29，1.3.19→1.3.24）**：
  抓包确认格式 `0x02` 是笔尾/橡皮接触屏幕（布局同 `0x01`，压力/坐标/
  校验和正常）；1.3.24 将格式 `0x02` 映射为 HID Pen `Invert`（bit4），
  `PenTailFrames/Reports` 入 Status，**用户实测笔尾可作橡皮擦**。用户纠正
  原装笔无实体侧键：笔身滑动/捏合/笔尾手压未出现在 `point_data[77]`
  （`touch_info` 恒 8）；原厂系统框架字符串显示 `CapacitorPenInputManager`
  的 touchfilm（slide/squeeze/double_tap/pressure/tap_two）与
  `BluetoothPenTailInputPolicy` 两条通道。`PenCmd` 触发 `0x7B=0x02` BLE
  配对已确认 firmware 消费（`PenCmdAck=0x01020000`），笔地址从 `0xF0`
  报告读取（仅保存在设备注册表/private，不写入仓库），但笔活动期间重复发命令
  + 85 秒 BLE 扫描未发现笔广播；touchfilm 启用命令/BLE 触发条件仍待查。
  构建指纹与详情见
  [`repro/woa/touch-hid/README.md`](../repro/woa/touch-hid/README.md)；
  控制中心手写笔页同步改为笔尖/笔尾/笔身传感显示。

## 2026-12-28：B 方案纯 WOA cleanroom 恢复；控制中心发布修复；qcom_wlan 19.18/19.19/19.24；蓝牙 nxbt 0.1.62

- **9008 前/QFIL 076 标准化说明**：新增 [`WOA-预9008与QFIL-076标准流程.md`](WOA-预9008与QFIL-076标准流程.md)，把此前零散的“长按电源关机→音量上+下→插 USB”、QFIL `rawprogram_save_persist_unsparse0.xml,rawprogram1..5.xml` + `patch0..5.xml` 完整列表、programmer 哈希、纯 B 方案 stock GPT 四件读取方法（stock 几何 `total_blocks=123871232`、`n=32/e=128`、backup hdr LBA 123871231/entries 123871227）及常见错误固化成文档；不新增脚本（用户决定标准化说明即可）。

- **Wi‑Fi 主路由 160 MHz RX 修复（2026-12-28 晚，qcom_wlan 26.12.19.24，`oem25.inf`）**：用户反馈主路由稍远下载 <1 MB/s、同位置主机 22 MB/s。诊断发现主路由的 ADDBA Request 尾部带 3 字节 **ADDBA Extension element（EID 159, len 1, data 1）**，旧代码 `if (N != 9) return` 把全部请求丢弃（`BaActive=0`、主路由下载仅 ~3 MB/s；手机热点不带扩展所以正常）。`aggregation.c` 解析并接受该 element、HE 链路响应中也回带 EID 159；同时按 Linux ath12k 修正 HE160 `band_center_freq1/2`（5210/5250）与 `WMI_VDEV_START_LDPC_RX_ENABLED`，HE peer 80/160 flags 不再依赖 VHT IE。验证：160 MHz `WLAN Up 2.4 Gbps`、`LiveBaMask=9`/`BaActiveTid=3/Window=256`，清华镜像下载稳定 **~30 MB/s**（29.8/30.0/30.2 MB/s，同位置主机 29.8 MB/s）、上传 23.6 MB/s；80 MHz 对照 8.5 MB/s。清理了测试诊断/开关并删除旧 qcom_wlan DriverStore 包（仅保留 `oem25.inf`）；详见 [`../repro/woa/wcn/qcom-wlan/README.md`](../repro/woa/wcn/qcom-wlan/README.md)。**更新流程固化**：当时禁止对运行中的 WLAN 在线 `/install qcom_wlan.inf`；2027-01-01 19.34 起在线更新已恢复并实测 `RC=0`，规则/应急见 [`WOA-qcom_wlan-更新说明.md`](WOA-qcom_wlan-更新说明.md)。

- **蓝牙高速修复完成（2026-12-28 19:10）**：`nxbt` 0.1.62（`oem40.inf`，Version `0x1003E`）按 Linux `hci_qca` 完整实现 WCN7861 Peripheral 初始化（wake/version/8M 切速/arbitrate → `brhperifw20.tlv` 86 段 + `brhperinv20.bin` 4 段 + reset → TME `tmel_peach_20.elf` 263 段 → activate），随后在 8 Mbaud 下无 pacing 完成 rampatch 1043 段 + NVM 59 段；修复 GENI RX `UartStopRx/StartRx` 后 partial-word 卡住（切速时保持 RX 命令存活，用 manual RFR 暂停芯片）以及 Peripheral/HCI 传输态 `0xFD→0xFC` wake 应答（否则 TME 超时、`BthMini` Code 43）。`StartDelayMs=500`、`Baud=0x15`、`SegGapUs=0`；`Phase=transport`、`BaudActive=8000000`、`ChildD0=1`、`PhaseMs≈3.3–3.6 s`（冷启动 3610 ms）；`Bluetooth Radio` + Enumerator/LE/BTHBRB/RFCOMM/PAN 全部 OK，`bthserv`/`BTAGService`/`BthAvctpSvc` Running，HCI Writes/Reads/EvtDelivered 增长。需 5 个 BT 固件（新增 `brhperifw20.tlv`/`brhperinv20.bin`/`tmel_peach_20.elf`）；旧 nxbt DriverStore 包已删除，仅剩 `oem40.inf`；键鼠/耳机配对仍未实测。
- **Cleanroom 自动化补全（2026-12-28 晚，承接用户“自动化好了”）**：`repro/woa/build_all.sh` 默认新增 `qcom_wlan` 组件，直接构建开源 26.12.19.24 到 `deploy/pkg_wlan/`；`cleanroom-26300/src/stage_external.sh --erhai-pack` 检测到已构建 `pkg_wlan` 就保留，不再用 Erhai 闭源 Wi-Fi 覆盖（缺失才 fallback 告警）。`dwm-stack-patch/install_dwm_patch.ps1` 增加 `-Auto` 设备端自补丁（校验 stock `dwmredir.dll` SHA-256、设备上改 4 字节、备份/ACL/两段式 pending rename，幂等且未知版本拒绝），由 `configure_cleanroom.ps1` 默认调用（`-SkipDwmPatch` 可关闭）；`check_cleanroom.ps1` 输出 dwmredir SHA/状态；`build_all.sh` 另支持 `CONTROL_CENTER_OUT` staging 预构建 WinUI 控制中心（XAML 仍为 Windows-only）。方案 A/B 共享这些自动化脚本，B 为主用路径、A 可用 `--plan a` 按同一流程复现；已用 Linux 实际构建 qcom_wlan（`63224932…` sys）并在设备验证脚本语法与 DWM 补丁算法/幂等路径。
- **DWM `0xc00000fd`（“老毛病”）根因定位与修复（2026-12-28 晚）**：WER
  minidump（14:05、15:09）+ LocalDumps 全dump（15:51）显示崩溃线程固定为
  **DWM LPC Port Thread**（栈预留约 128 KiB）；调用链
  `dwmredir → uDWM → dcomp → d2d1 → d3d11 → a830_umd_arm64.dll+0xc7d34 →
  vulkan_freedreno.dll+0x1cfa4c`，Mesa shader 编译函数 RVA `0x1cf9c8` 序言
  `sub sp, sp, #0x11a00`（72,192 B 栈帧）叠加 DWM 已有调用栈后溢出，最终在
  ntdll 堆分配路径触发 `STATUS_STACK_OVERFLOW`。修复为 `dwmredir.dll` RVA
  `0x28648`（文件偏移 `0x27a48`）`mov x1,#0x20000` → `mov x1,#0x100000`
  （LPC Port Thread 栈预留 128 KiB→1 MiB）；原版 SHA-256 `77b03cf2…`、
  补丁版 `e1c06362…`，备份在 `C:\ProgramData\MojitoDiag\backup\dwmredir.dll.orig`
  （部署时临时 `.wrpbak` 已清理）。部署注意：pending rename
  需两段式（旧→`.wrpbak`、新→目标），且新文件必须继承 `dwmcore.dll` 的 ACL
  （含 Users/ALL APPLICATION PACKAGES 读取）并授予 `SYSTEM:F` 供 SMSS 替换；
  仅替换 ACL 错误会导致 `dwm.exe` `0xc0000022` 黑屏。验证：打补丁前当天
  18 次 DWM 崩溃（最后 16:24:09），打补丁后 16:29、16:48 两次重启均正常，
  至 16:53 超过 20 分钟无新崩溃；电池 23% 充电，屏幕由用户自行使用。
  复现脚本/说明见 [`repro/woa/dwm-stack-patch/`](../repro/woa/dwm-stack-patch/README.md)。
  另：本机 `WmiMonitorBrightness.CurrentBrightness` 曾回读 0 而实际亮度约 40%，
  是回读不准，不可据此修改用户亮度。
- **WOA 线阶段收尾/交接（2026-12-28 晚）**：用户确认设备达到日常可用，
  WOA 线暂停。最终状态、已完成修复、DWM 补丁更新注意、蓝牙高速修复
  （0.1.62）记录、亮度 WMI 回读不可靠、功耗/其他遗留与 Linux→Windows 宿主机
  迁移提示见 [`docs/交接-2026-12-28-woa.md`](交接-2026-12-28-woa.md)。
  当前设备（蓝牙 0.1.62 修复提交后）：Windows 26300 UBR 10251，
  Plan B 纯 WOA/acpi221；DWM `dwmredir.dll` 补丁哈希 `e1c06362…` 生效且
  16:24:30 以后无 DWM `0xc00000fd`；`nxbt` 0.1.62 8 Mbaud 完整 Peripheral
  路径 `Phase=transport`、`PhaseMs≈3.3–3.6 s`、Bluetooth Radio/BTH 服务
  正常；旧 nxbt 测试包已删除、临时脚本已清理、`LocalDumps` 删除、`WerSvc`
  恢复 Manual/Stopped、App/Explorer 正常、WLAN Up 2.4 Gbps。
- **2026-12-28 晚 dev 分支审计与合并**：`main`（`49642a9`）是 dev 的祖先，dev 上
  共 13 个提交（开源 `qcom_wlan` 26.12.19.19 + `nxbt`/`mojito_batt` 修复 +
  控制中心动态刷新/省电策略 + 文档）；审计确认改动仅含源码/脚本/文档/许可文本，
  无二进制、私钥、序列号或 `private/` 内容；`git diff --check` 通过；构建过的
  驱动/控制中心均已在 Plan B cleanroom + acpi221 实机验证。已知遗留：`qcom_wlan`
  保留 setup/join 期 `WcnDiag`（非周期性）；Wi‑Fi 长期稳定性、TWT、蓝牙键鼠配对
  未测；`qcom-wlan` 上游 AGPL-3.0/33 文件 BSD-3-Clause-Clear 与新增 GPL-2.0
  构建文件的对外分发兼容性需继续复核。审计后将 `main` fast-forward 到 dev
  最新提交，保留 `dev` 分支。

- 从 9008 QFIL 076 重新执行 B 方案纯 WOA cleanroom（1–15 平台分区保留，
  16 ESP / 17 win_install / 18 MSR / 19 Windows 436.984 GiB，boot_a B 方案
  + `fix_boot_slot`），Windows 11 26300 安装、Stage/Devices/configure、
  `check_cleanroom` 复测通过；Wi‑Fi 配置写入所有用户配置文件后可跨重启
  自动连接。
- **Mojito 控制中心**：上一轮安装的 704 B 空 `MojitoControlCenter.pri`
  是启动崩溃（`Microsoft.UI.Xaml.dll` `0xc000027b` / `0x802b000a`）的根因；
  删除 `bin/obj` 后标准 `dotnet publish` 生成 1.36 MB 完整 PRI（内嵌
  XBF），安装 500 个文件（无散装 XBF），UIA 验证四页正常、充电回读
  `Ack=2`、144 Hz、USB 连接电脑。
- **`qcom_wlan` 19.10 → 19.18**：19.10 自适应轮询在 cleanroom 中空闲
  ping ~52 ms、重启后偶发 700 ms 尖峰/10% 丢包，19.11 改回固定 1 ms 后
  空闲 2–4 ms、30 次 100 ms 间隔 2–7 ms；19.12 busy-poll 实验吞吐仍
  ~24 Mbps（System CPU 100%），否定轮询休眠假说并撤销。进一步对比手机
  WPA3‑SAE 热点与诊断发现下载卡 ~25–40 Mbps 的根因是 RX ADDBA 协商失败：
  AP 的受保护 action frame 为 49 字节（24 头 + 8 CCMP 头 + 9 ADDBA 体 +
  8 MIC），`JmgmtRx` 未剥离 MIC 导致 ADDBA 请求长度 17≠9 被拒；同时
  `aggregation.c` 把 ADDBA Parameter 的 Block Ack Policy 位（bit1）误作
  A-MPDU 能力位而拒绝 immediate BA。19.18 修复两处后 `BaActive=1`（TID3/
  Window256），手机 5 GHz 80 MHz 热点实测 100 MB 单流 6.20 s = 135 Mbps
  (16.9 MB/s)、4 流 346.6 Mbps (43.3 MB/s)、加载 ping 8–11 ms，安装为
  `oem22.inf`，重启后保持。
- **功耗诊断与电池动态刷新**：`powercfg /energy` 指出 802.11 最大性能、
  PCIe ASPM 关闭、timer resolution 0.5 ms；`nxbt` 永久请求 1 ms timer 并
  1 ms 轮询 UART，`qcom_wlan` 1 ms 轮询且关闭 Wi‑Fi PS/TWT；睡眠报告确认
  Modern Standby DRIPS 正常（12:17–12:38 低功耗阶段 99.6%），12:02–12:16
  不睡是 Windows Update USO Worker/NGEN/DismHost 阻塞。新增软件动态刷新：
  `MojitoRefreshApply.exe` 改为登录后 +20 s 交互任务常驻，插电保持保存值，
  电池且保存 144 Hz 时 8 s 无输入降 60 Hz、最近输入升 120 Hz（手写笔可用），
  模拟输入验证 60→120→60、AC 恢复 144；控制中心显示页新增“电池动态刷新”
  开关（UIA 验证 1→0→1 写回）；DC 电源计划改为 ASPM moderate / Wi‑Fi medium
  省电 / CPU 能效 overlay（AC 保持全性能）；`qcom_wlan` 19.19 移除强制关闭
  Wi‑Fi 省电（TWT 仍未启用），主路由 上 ping 30/30 2–29 ms 平均 8.3 ms；
- **蓝牙/电池驱动省电修复（2026-12-28 晚）**：
  - `nxbt` 0.1.46.0（`oem29.inf`）：rampatch 在 `Baud=0`（115200）下约 22 s，
    偶发中后段 TX 超时/末段 CC 超时导致 `bt-rampatch-failed`；`Download()`
    收发等待/超时提至 10 s，`BtSetup()` 失败自动 `BtPowerCycle`+`UartInit`
    整轮重试最多 3 次（`SetupAttempts`/`SetupRetry`）。setup 保留 1 ms timer；
    transport 空闲 200 tick 后释放 `ExSetTimerResolution` 并改 10 ms 轮询，
    有 HCI I/O 立刻恢复 1 ms；`StatTimer` 默认写盘间隔 2 s→30 s。实测在线
    更新首次失败自动第 2 次成功（`SetupAttempts=2`），冷启动一次成功
    （`SetupAttempts=1`）、`Phase=transport`、Bluetooth Radio OK；空闲
    `TimerOn=0/PollFast=0/WStep=4`、约 81 tick/s（原 ~1000/s）。`Mode=0`
    对照重启后系统 timer resolution 仍 `5000`（0.5 ms），`qcom_gpu.sys` 导入
    `ExSetTimerResolution`，系统 0.5 ms 请求仍有其它来源，nxbt 已不再持有。
    2026-12-28 19:10 起由 **0.1.62**（`oem40.inf`）取代：完整 Peripheral
    初始化 + 8 Mbaud 无 pacing + 500ms 延时，启动 ≈3.3–3.6 s，旧测试包删除；
    上述空闲省电/重试逻辑保留。
  - `mojito_batt` 0.9.0.9（`DriverBuild=0x0909`）：删除 0.8.6 遗留的
    `NotifyPulse`/`Flip` 开机伪拔插与 60 次通知脉冲，只保留 `StartDevice`
    占位电池注册和真实状态变化通知。cleanroom 实测 71.5 s 电池状态稳定
    `AC=1 Flag=10`、`BattNotifyCnt=3/BattUpdateCnt=1`，无周期性 AC 翻转。
    实时部署用 `System32\drivers\mojito_batt_099.sys` + 服务 `ImagePath`
    （避免在线重启电池 PnP）；DriverStore 已 Stage `oem27.inf` 0.9.0.9。
  - 设备旧 nxbt 测试包（oem5/23/24/25/28）已删除；临时构建/测试脚本已清理，
    `C:\Windows\Temp\deploy` 树内 nxbt/mojito_batt 已更新为新包。
- 触摸 `mojito_touch` 1.3.15.0 绑定与 `check_cleanroom` 设备状态正常；
  临时构建/测试脚本与任务已清理，设备仅保留生产任务与 `deploy` 部署树。

## 2026-12-25：Mojito 控制中心自包含、旧 UI 退役、触摸 `1.3.15.0` 修复

- **Mojito 控制中心自包含**：`MojitoControlCenter.csproj` 将
  `WindowsAppSDKSelfContained` 改为 `true`（本机发布 325 文件、约 226 MB），
  cleanroom 不再依赖系统预装 Windows App Runtime 1.8；在 26300 重发布并
  安装，控制中心启动正常。`install.ps1` 会停止旧 `Mojito Refresh` 进程并
  清理 `Mojito Refresh.exe`、`MojitoLink`、`充电阈值` 的旧程序/快捷方式/
  启动项/任务（含 `MojitoRefreshDriver`、`MojitoChargeLimitUI`、
  `C:\ProgramData\MojitoChargeLimit`），只在公共桌面与开始菜单保留一个
  `Mojito 控制中心.lnk`；同时确保 `MojitoLink` 与 `mojito_refresh` 自动启动，
  并注册 `MojitoRefreshRestore`（SYSTEM，开机 +20 s 运行
  `MojitoRefreshApply.exe` 应用保存刷新率）。
- **旧刷新/充电 UI 退役**：删除 `repro/woa/refresh/src/mojito_rate_ui.c`、
  `build_ui.sh` 与 `build_all.sh` 的 `refresh_ui` 目标；`refresh/README.md`
  说明 `mojito_refresh` 内核驱动与 IOCTL，UI 统一迁入控制中心；
  `battery/charge-limit/` 保留为历史归档，默认不再安装。
- **cleanroom 脚本同步**：`configure_cleanroom.ps1` 移除旧 `-EnableRefresh`
  分支，总是启用 hookless `mojito_refresh` 并清理旧 Refresh；旧充电 UI 仅在
  显式 `-EnableLegacyChargeUI` 时安装；`check_cleanroom.ps1` 检查任务更新为
  `MojitoSensorsLive,MojitoWiFiWatch,MojitoRefreshRestore`；cleanroom README
  补充全新复现 USB 角色冲突警告（Stage/Devices 期间保持连接电脑/function
  模式，勿对 `ACPI\QCOM0C8B\0` 执行 `pnputil /disable-device`）。
- **触摸驱动 `mojito_touch` 1.3.15.0（用户实测触摸正常）**：HID
  `ContactCount` 改为整帧 contact record 总数（含 `TipSwitch=0` 释放记录），
  `ScanTime` 改用 `KeQueryPerformanceCounter` 计算真实帧间隔；保留 8 ms
  worker 轮询（2/4 ms 会触发 NT36536 FD/FE 固件 WDT）。120 Hz 手写笔可用，
  144 Hz 不支持；90/60/30 Hz 暂未支持，用户决定短期不跟进。源码已清理
  1.3.16 临时 `DbgSeq` 调试通道并回到 1.3.15.0（指纹见
  [`repro/woa/touch-hid/README.md`](../repro/woa/touch-hid/README.md)）。
- **Wi‑Fi 开源源码驱动（2026-12-28 已合并 main）**：从
  AnyLaySys `woa_oneplus_ace5_pro`（pin `edf7227…`）的 `src/qcom-wlan`
  交叉构建 26.12.19.24，替代只枚举 802.11ac/173.3 Mbps 的 Erhai 闭源包。
  修复 `WcnRadioCaps()` 选双频 `Bands=3` 条目后，stock 076 固件实机
  `WLAN Up 2.4 Gbps / 802.11ax / 5 GHz HE`；确认 WCN0 动态 SSDT `_CRS`
  无中断资源（`WdfInterruptGetInfo` `Vector=0`、`MessageSignaled=0`、
  `IrqCount/DpcCount=0`），工作线程只能轮询；19.9 改 1 ms 后网关 ping
  从 ~100 ms 降至 1–4 ms。19.10 自适应 1 ms/50 ms 在 2026-12-28 cleanroom
  复测失败（空闲 ping ~52 ms、偶发 700 ms 尖峰）；19.11 改回固定 1 ms
  后空闲 2–4 ms、30 次 100 ms 间隔 2–7 ms。19.12 busy-poll 实验吞吐仍
  ~24 Mbps（System CPU 100%），排除轮询休眠。最终定位并修复 WPA3‑SAE/PMF
  下 RX ADDBA/A‑MPDU 协商（Block Ack Policy 位误判 + 受保护 action frame
  8 字节 CCMP MIC 未剥离），19.18 安装为 `oem22.inf`；手机 5 GHz 80 MHz
  热点实测单流 135 Mbps (16.9 MB/s)、4 流 346.6 Mbps (43.3 MB/s)、加载
  ping 8–11 ms，重启后保持。源码保留 setup/join 期 `Diag` instrumentation（非周期性），
  上游许可为 AGPL-3.0（33 文件 SPDX BSD-3-Clause-Clear，见
  `THIRD_PARTY.md`）；彻底方案需给 UEFI WCN0 SSDT 添加 `GIC_SPI 141`
  中断资源并重刷固件。详见
  [`repro/woa/wcn/qcom-wlan/README.md`](../repro/woa/wcn/qcom-wlan/README.md)。
- **文档审计**：`README.md`、`docs/status.md`、`repro/REPRODUCE.md`、
  `repro/RUNBOOK.md`、`repro/woa/README.md`、`repro/woa/refresh/README.md`、
  `repro/woa/control-center/README.md`、`repro/woa/cleanroom-26300/README.md`
  已同步控制中心/触摸/旧 UI 退役状态；`battery/charge-limit` 标为历史归档，
  `THIRD_PARTY.md` 移除已删除的 `mojito_rate_ui.c` 引用。

## 2026-12-24：USB-C host/function 动态角色 + cleanroom 标准化部署脚本

- **USB host/function 动态角色（实机验证）**：`mojito_ucsi` 0.3.1.0 改为
  UcmCx 轮询客户端（每秒 `GET_CONNECTOR_STATUS`，`oem64.inf`，sys 23,064 B
  `49076141…`），不调用 `UcmConnectorTypeCAttach/Detach`，把
  `Valid/Connected/PowerDirection/PartnerType/Partner/StatusRaw` 写入
  `Services\mojito_ucsi\Parameters`。`MojitoLink`（28,160 B `4e7ac09f…`）
  按 `PowerDirection` 动态写 `Enum\ACPI\QCOM0C8B\0\Device Parameters` 的
  `RoleSwitchMode`（1=host / 2=function）：拔掉 PC 进入 host，**host 保持
  跨任意多次外设插拔**；host 下连续 12 秒检测到 PC 特征后切回 function。
  2026-12-24 实机：手机、鼠标先后识别正常；插回 PC 后 `pnputil
  /restart-device` 79–94 ms 完成，`1209:8752` link 自动恢复，重复拔插一次
  同样通过。同时修掉 `ERROR_BUSY(170)` 5 秒重枚举循环（旧版会表现为设备
  枚举但 `Configuration not set`）。旧的 `dwm.exe 0xc00000fd` / DWM 栈溢出
  与 `ResourceTimeout` 崩溃族仍属独立未解问题。
- **cleanroom 标准化脚本（离线校验，整机待实机验证）**：新增
  `repro/woa/build_all.sh`、`repro/woa/cleanroom-26300/src/{stage_external.sh,prepare_cleanroom_media.sh,install_all.ps1}`，
  扩展 `configure_cleanroom.ps1`/`check_cleanroom.ps1`/`edl_flash_cleanroom.sh`、
  `tools/fat32.py` 与 `repro/woa/wcn/scripts/wifi_watch.ps1`；把驱动构建、
  外部输入 staging、官方 ISO→WinPE/ESP 组帧、EDL 刷写、两阶段驱动部署和
  post-install 配置/检查串成 §1.1 标准流程。离线验证通过（构件构建、
  staging、WIM/ESP 组帧与 fsck、shell/python 语法），PowerShell 脚本与
  从 9008 起的完整 cleanroom 流程尚未在设备端执行。
- **公开输入边界不变**：Elhai 参考驱动包（`qcom_gpu`/`qcom_wlan`/`qcom_smmu`）、
  本机固件 dump、官方 Windows ISO、`devcon.exe`、自签测试证书私钥不随仓库
  分发，由使用者自备。

## 2026-12-24：Windows 原生传感器（环境光 / 陀螺仪 / 加速度计 + 自动旋转）

- **目标**：把 ADSP SSC 的 ICM4X6XA（加速度计+陀螺仪）与 STK6B9X（环境光）
  接入 Windows 原生传感器栈，供 `Windows.Devices.Sensors` 与系统自动旋转使用，
  不影响电池/音频/UCSI/网络。
- **底层链路**：`mojito_batt` 0.9.0.8 扩展为 ADSP GLINK 唯一 owner，新增
  `IPCRTR` 与 `fastrpcglink-apps-dsp` 通道、FastRPC 传输（`\Device\AlsCharge`
  0x22608c、`qcom_smmu` 0x22a600 tag AUDO、低 4 GiB buffer、per-open
  client_id、并发 slot、listener poll）、`\Device\QcomSensorData` 0x20 B
  记录缓存及 `\Device\MojitoSsc`，保留电池/音频/UCSI 路径（详见
  `repro/woa/battery/README.md` §3.5）。`QcomSensors` 服务使用从本机配置
  裁剪的 HexagonFS 归档；用户态 `mojito_sensors_live.exe`（开机计划任务
  `MojitoSensorsLive`）发现并使能 accel/gyro/ambient_light，解析 SSC 上报并
  写入记录 0/2/3。
- **关键修复 A — QRTR 流控**：ADSP 每个 QRTR v1 data packet 可带 `confirm_rx`
  （header offset 16）；接收端未回 `QRTR_TYPE_RESUME_TX` (7) 时，发送端在
  10 个未确认包后停发，并会把 ADSP SSC 服务阻塞到需重启复位。客户端按
  `qrtr_send_resume_tx` 格式回 20 B `qrtr_ctrl_pkt`（cmd=7、client.node=1、
  client.port=本端 dst_port），修复后 ALS/gyro/accel 记录连续刷新。
- **关键修复 B — 传感器呈现**：自写 KMDF+VHF HID 驱动 `mojito_sensors.sys`
  1.0.0.6（`Root\MojitoSensors`，service `mojito_sensors`）每 5 ms 轮询
  `\Device\QcomSensorData` 记录，按 HID Sensor 规范提交 3 个 top-level
  collection（report ID 1=ALS、3=Gyrometer、4=Accelerometer，描述符取自
  qcom_sensors.sys 的前三个 collection）；响应 GET/SET_FEATURE（连接类型/
  reportingState/powerState/reportInterval/minInterval/sensitivity/range）与
  GET_INPUT_REPORT，VHF ready token 由 `EvtVhfReadyForNextReadReport` 提供。
  旧 `qcom_sensors.sys` + `ACPI\HMRS0001`/SwDeviceCreate 方案会触发秒卡徽标，
  已永久弃用。
- **坐标/符号**：Accelerometer 按 Windows 重力向量约定（屏幕朝上 FaceUp 时
  Z=-1G，与 Android +1G 相反）并使用厂商 `.orient`（x=-y,y=+x,z=+z）：
  `ox=rawY, oy=-rawX, oz=-rawZ`；Gyro 保持 `ox=-rawY, oy=rawX, oz=rawZ`。
  未翻转加速度计时自动旋转会 180° 上下颠倒；修正后
  `SimpleOrientationSensor.GetCurrentOrientation()` 返回 `NotRotated`。
- **验证（2026-12-24，cleanroom 26300 / UBR 10253）**：
  `Windows.Devices.Sensors` 实测 Accelerometer `(-0.011, -0.795, -0.590) g`、
  Gyrometer `(0.305, -0.183, -0.854) deg/s`、LightSensor `51.73 lux`；
  系统自动生成 `Simple Device Orientation Sensor` 并可用；设备管理器中
  `HID Ambient Light Sensor` / `HID 3D Gyrometer Sensor` /
  `HID 3D Accelerometer Sensor` 全部 `OK/CM_PROB_NONE`；无应用订阅时系统会
  把 gyro/ALS 置于 D4（正常），调用 API/订阅时自动恢复流；`QcomSensors`
  运行、`Win32_Battery` 正常（AC，~31–33%）。
- **清理/复现**：清理 phantom HID Sensor 子设备、旧 mojito_sensors 驱动包
  `oem61..oem67`（保留 `oem68`/1.0.0.6）、旧 `mojito_batt_092..097.sys`、
  `mjtdiag*.sys` 与 MjtDiag* 服务及测试临时文件；驱动有效签名 sys
  `a75aa4d0…`（31,256 B），INF 1.0.0.6，live client
  `01fb0732…`（25,088 B）。repro 源码/构建/部署/验证脚本位于
  `repro/woa/sensors-win/`；battery repro 同步 0.9.0.8 源码。
- **边界**：ADS610X0 ToF 距离传感器尚未接入；ALS 色温固定 6500 K；Windows
  SensorService 未主动请求的 gyro/ALS 保持 D4；驱动安装在同一设备重启（非系统
  重启）下已验证可重载，跨系统重启自动加载留待下次自然重启确认。

## 2026-12-23（下午）：Windows 更新 10253 布局未变、`mojito_batt` 0.8.7.0 修复启动电池 Abandoned、Wi‑Fi Bad L3 断线链定位

- **Windows 更新**：cleanroom 26300 从 UBR 10251 升到 **10253**；`winload.efi`
  `697baba4…`（10.0.26100.9949）、`ntoskrnl.exe` `c1ef6094…`（10248）与
  `bootmgfw.efi` `ba41dcd7…` 的哈希均未变化，**acpi221 直接正常过徽标**，
  不需要新增 `EbsMarkerDxe` 布局。更新前已通过 EDL 读回备份 `boot_a`
  （acpi221 target1 `1c3441f6…`，与本地镜像一致）。
- **电池启动竞态修复 `mojito_batt` 0.8.7.0（oem59.inf）**：多次启动后
  `GetSystemPowerStatus` 返回 `AC=1 Flag=128 Pct=255`，任务栏电池图标/百分比
  消失，但 `Win32_Battery`/`mojito_batt` 正常；`Kernel-Power` 事件 521 显示
  正常启动为 `ValidBatteryCount=1/AbandonedBatteryCount=0`，故障启动为
  `0/1`。根因是 0.8.6 及更早在 ADSP worker 就绪后才调用
  `BatteryClassInitializeDevice`，电源管理器在启动早期先枚举并把电池标为
  Abandoned，之后 60 次 status notify 无法恢复。0.8.7 改为在
  `IRP_MN_START_DEVICE` 成功后立即以有效占位数据注册电池类（50.00%、
  12.7 Ah、Tag=1/Valid=1），再启动 worker，ADSP 真数据由 `Publish()` 刷新。
  实机重启验证：`ValidBatteryCount=1/AbandonedBatteryCount=0`、
  `GetSystemPowerStatus=AC=1 Flag=8 Pct=52`、`Win32_Battery=53%`、
  `ACPI\MJTB0001\0` OK、`BattInitSt/BattNotifySt/BattUpdateSt=0`；驱动
  版本 0.8.7.0，sys sha256 `a1c77c08…`，cat `e3c67d94…`。
- **Wi‑Fi 掉线分析**：WLAN trace（`C:\Windows\System32\LogFiles\WMI\Wifi.etl`）
  与 WLAN AutoConfig 日志显示掉线前出现 `Bad L3 connectivity reported`，
  随后恢复状态机请求 `Roam`/`Reset`/`DisconnectAndBlock`，最终
  `Upcall_Disconnect` 使主接口断开；之后 `qcom_wlan` 重连出现
  `WLAN_REASON_CODE_ASSOCIATION_FAILURE` / `NO_VISIBLE_AP`（RSSI 255）。
  注册表 `HKLM\SOFTWARE\Microsoft\Wlansvc` 已有
  `NoDisconnectForLimitDetection=1`、`NoDisableEnableForLimitDetection=1`，
  本次新增 `NoWdiRoamForLimitDetection=1`、`NoWdiRoamForGatewayUnreachable=1`
  以阻止 WDI Roam 路径；重启后 WLAN 当前连接稳定，长期效果仍待观察。
  `MojitoWiFiWatch` 计划任务持续每 5 s 记录并抓取掉线现场。

## 2026-12-23：前摄 SC820ACS 驱动（`mojito_cam_front` 1.0.6.0）

- **目标**：补齐 Windows 线最后缺失的前摄（SmartSens SC820ACS，I2C 0x36，
  ID 0x3107=0xD154；CSIPHY3→CSID0→VFE0，mode2 1632×1224 RAW10，2048 B
  行 stride，裁切 16/12 输出 1600×1200；NV12 写入 AVStream，服务名
  `mojito_cam_front`，设备 `Root\MojitoCamFront`，INF DriverVer 1.0.6.0）。
- **根因修复记录**：
  1. 粗增益寄存器 `0x3E08` 早期取 `0x23` 会把 R/G/B 通道响应比例扭歪，
     是绿发/红脸、无法靠白平衡补救的主因；改用标准增益档 `0x08` +
     精细增益 `0x3E07`。mode2 Bayer 确认为 **RGGB**。
  2. 白平衡改为在线性域先乘 `WbR/WbB` 再查 gamma LUT；修正自动曝光为
     中央亮区（raw pair>320）统计、目标 360、优先积分/VTS（上限 5000）
     再加 gain，消除高光过曝；最终默认 `WbR=132/WbB=150/Sat=150/
     ToneWhite=550/ToneBlack=0`。
  3. 补齐 CSID BUF_DONE 中断清除（core `0xA4/0xAC`、top `0x84/0x8C`、
     wrapper `0x114/0x11C`、`0x14=1`），修复自由跑/旧帧撕裂；把 pin STOP
     改为有界等待/延迟回收，修复 `KsPinAttemptProcessing` 卡死；关闭
     WindowsCamera 再重开切换正常。
  4. WindowsCamera 的 webcam 与 microphone 每应用授权需在“设置 → 隐私”
     打开（直接改 ConsentStore 无效）；两项打开后预览/拍照可用。
- **验证**：2026-12-23 在 cleanroom 26300 上实机验证前摄预览/拍照、
  与后摄切换、关闭重开；与用户真实场景对比后确认画面可正常辨认，颜色
  与手机相机仍有硬件/调校差距（固定 WB/gamma、无完整 CCM/AWB/降噪）。
  repro 源码/构建脚本/说明已加入 `repro/woa/camera-win/`（第 9 节）。
- 当前设备已清理实验脚本/截图/测试照片与调试注册表覆盖值，恢复原有
  `MojitoChargeLimitUI` / `MojitoRefreshDriver` / `MojitoWiFiWatch` 任务；
  驱动最终默认值已写入 1.0.6.0，无原始帧 dump。

## 2026-12-23：Windows 手写笔支持（120Hz 限制确认）与 Fedora cleanroom 手写笔修复

**Windows 手写笔（`mojito_touch` 1.3.11.0）**：
- 在 VHF HID 描述符中增加第二个 Digitizers/Pen 集合（Report ID 4，10 字节：
  Flags TipSwitch/InRange/Barrel/SecondaryBarrel、X/Y、TipPressure、
  X/Y Tilt）；解析 NT36536 报告 `point_data[66..79]` 的笔块（format 0x01：
  rawX=67<<8|68、rawY=69<<8|70、pressure=71<<8|72、tilt=73/74、
  distance=75<<8|76、btn=77），映射
  `displayX=rawY/10`、`displayY=(25599-rawX)/10`，压力上限 4095、tilt ±60°，
  Windows 枚举为 `HID-compliant pen`。侧键/蓝牙私有功能暂不处理（用户决定，
  OEM 耦合复杂）。
- 启动/固件重下后发 `0x7B=0x01` 使能笔邮箱，约 2 s 后再发一次并延迟
  200 ms 发 `0x7F 0x10`（EXT PEN_SCAN_ON）；工作线程约每 3 s 重发扫描
  命令，WDT 恢复后重新走延迟使能；移除 GPIO161 reset 脉冲（避免扰动共享
  TDDI/面板状态）。去掉诊断期每帧写 `Status` 注册表与临时 PenEcho/PenPost
  字段，恢复每 32 帧写状态（1.3.11.0，2026-12-23 实机安装并重启绑定；
  笔逻辑沿用 1.3.10.0 已验证代码，仅去掉诊断写入）。
- **刷新率限制**：120Hz 硬件时序下手写笔正常（记录到 PenFrames/PenReports
  及坐标/悬停 distance/压力）；144Hz 下命令确认被固件消费但无任何笔帧。
  **OEM 在 Android 系统说明中明确写明：开启全局手写笔功能时刷新率会下调到
  120Hz**，这是 TDDI/固件设计约束。尝试在 144Hz 下增加垂直消隐（80→300 行）
  并通过改 PLL 或压缩水平消隐（104→56 行）维持 144Hz，均导致面板花屏、
  TDDI 失效（切回 120 恢复），已放弃。当前 Windows 默认 UEFI 继承 144Hz，
  用笔前需用 `Mojito Refresh.exe` 点 120Hz（Windows 模式仍保持 144）；
  重启后需重新切 120Hz。
- 本次 144 实验确认了 C-PHY 3nm PHY 的时钟时序表（bitclk 1.024Gbps：
  `TIMING_CTRL_5=43`、`_6=10`；1.110Gbps 为 46/11），但该改动不进入正式
  refresh 驱动；设备最终部署 hookless `mojito_refresh`（`bdf4cd18…`）+
  `mojito_touch` 1.3.11.0。

**Fedora cleanroom 手写笔配置（已写入并持久化，仓库 repro 已同步）**：
- 主线 `nt36536` 的笔扫描在每次固件下载后默认关闭，sysfs
  `/sys/bus/spi/devices/spi0.0/pen_scan` 写 1 → `0x7F 0x10`；原 cleanroom
  未配置该开关导致笔无反应。已在设备安装并随仓库提供：
  `mojito-pen-scan.service`（oneshot 写 `pen_scan=1`，multi-user.target 启用）
  与 `99-mojito-pen-scan.rules`（spi0.0 reprobe 时重写）。
- `/etc/systemd/user/mojito-touch-init.service` 与
  `mojito-touch-watchdog.service` 是全局 user unit，root SSH 登录也会实例化
  用户管理器并触发 `kscreen-doctor 120↔144` 循环（面板闪屏、触摸固件反复
  重下/WDT）。已给两 unit 增加 `ConditionUser=mojito`（桌面用户的 home
  unit 仍 mask）；`finish-root-on-device.sh` 与 `fedora-configs.tar.gz`
  同步更新（含上述 service/udev 规则）。
- 验证：Fedora `event4` 记录到 742 个 pen 事件（压力 0–2921、tilt、
  distance、BTN_TOOL_PEN/BTN_TOUCH），libinput 将 `NVTCapacitivePen`
  识别为 tablet（184×275 mm）；用户确认手写笔悬停/书写正常。

## 2026-12-22（夜间）：acpi221 适配 Windows 更新 26100.10248（卡 Windows 徽标修复）

**现象**：Windows Update 重启后停在 Windows 徽标、无转圈，强制断电后进入
WinRE“选择键盘布局”页；`boot_a`/请求页仍为 acpi220/target=1，ESP 启动文件
与 BCD 被更新；WinSxS 出现 `winload/ntoskrnl 10.0.26100.10248` 新组件
（系统 UBR 10251）。

**根因**：acpi220 的 `EbsMarkerDxe` 仅识别旧 winload 26100.6584 与
26100.9444 两套布局；10248 新布局匹配失败，EBS/AMU/SVAM 补丁未装 → 卡徽标。

**修复与验证**：`EbsMarkerDxe.c` 新增 `mLayoutNew10248` 第三套布局
（`Trials` 2→3；`RetRva 0x177F4` 等 17 项偏移已与 10248 二进制逐项核对，
源码 sha `11d422ff…`）；重编 FD `c16a7b9b…`、合体 target1（seq=221）
`1c3441f6…`，经 EDL 写 `boot_a`（LUN4）并回读校验。刷入后选 Windows，系统
继续转圈完成先前在 30% 被关机中断的剩余更新，随后正常进入桌面（Windows 11
专业版 26300 UBR 10251，3840×2560@144，DWM 正常）。

**Windows 更新处置流程（已记录）**：
1. 更新前备份 `boot_a` 与当前可用固件镜像指纹，确认 9008 EDL 可用；
2. 更新重启卡 Windows 徽标时先查 WinSxS 的 `winload`/`ntoskrnl` 新版本目录；
3. 若布局未支持：进 9008 EDL，写入已含该布局的合体 BOOT 到 `boot_a`（LUN4），
   回读哈希一致后重启，在 SimpleInit 选“启动 Windows”；
4. 更新在 30%/中途被断电：同一流程即可让 Windows 继续完成更新，不要清 ESP
   或重装；误入 WinRE 键盘布局页（无触摸）则强制断电，改从 SimpleInit 进
   Fedora/EDL 处理；
5. 后续更新若出现更新布局，按 stage 文档 §2/§4 定位偏移并新增 `WL_LAYOUT`。

详见 [`repro/uefi/stages/woa-acpi221-winload-10248.md`](../repro/uefi/stages/woa-acpi221-winload-10248.md)。

## 2026-12-22（夜间）：原生 Settings 刷新率切换仍未修复 — 无钩子对照 + 回退 hookless

**结论**：2026-12-22 傍晚曾把只用 `CommitVidPn` setter 钩子的方案
（1936bb6，`b757e6b1…`）当作“原生设置切换已修复”，但随后用物理
MDSS/SSPP 扫描内容复核发现：在“设置 → 显示 → 高级显示”选 120 Hz 后，
约 5 秒 Windows 发出特殊 **Blt Present（Flags=0x1）**，把 SSPP 切到
黑色内部帧缓冲（源 surface CPU 映射采样全 0、目标全黑），约 15 秒后
自动回滚 144；确认框在物理屏幕上不可见。傍晚验证依据的
`ChangeDisplaySettingsExW` 返回值、UIA 文本与 GDI 截图不能证明物理
扫描内容，因此“已修复”结论不成立。

**无钩子对照（2026-12-22 19:33，官方 26300 cleanroom）**：安装不修改
qcom_gpu 的诊断驱动（`installed=0`、`mode=0`、`qcomBase=0`；源码
`refresh_diag_nohook_sample.c` 保留在 `private/woa/refresh/diag/`），
在原生 Settings 选择 120 Hz，直接读 MDSS 与 SSPP：
- 144 Hz 起始：SSPP S0=`e92fe000`、格式 `0x236ff`、像素采样
  `ffeef5f9…`（有桌面内容）；INTF1 period=`0018d080`、DSI0 H=`02400040`、
  PLL=`d5/b8`；
- T+1…T+15：Windows 报告 `3840x2560@120`，但 MDSS 时序寄存器**未变**
  （仍为 144 的 `0018d080/02400040/d5/b8`）；SSPP 在 T+1 已切到
  S0=`eddfe000`、格式 `0x237ff`，像素采样 `ff000000`（全不透明黑）；
- T+16：Windows 回滚 144，SSPP 回到桌面表面，内容恢复 `ffeef5f9…`。
- 结论：**原厂 `qcom_gpu` 自身同样无法完成原生 Settings 模式切换**，
  黑屏不是 `mojito_refresh` 钩子造成的；`CommitVidPn` 钩子也无法绕过
  Windows 确认流程的特殊 Blt Present/内部帧缓冲路径。此前尝试修正
  `0x26d30` Present 解析、强制 GPU blit（`0xC00000B5`、LiveKernelEvent
  141、`dwm.exe` 崩溃）均无效，已放弃该方向。

**最终状态**：回退并部署 hookless 驱动（源 `59e297a3…`，签名 17,944 B
`bdf4cd18…`）：`EnsureAutoPatched()` 直接返回、不安装 qcom_gpu 补丁；
服务 Running，DWM 稳定，设备 3840×2560@144；独立
`Mojito Refresh.exe` 30/60/90/120/144 五档硬件时序切换可用。原生
Settings 刷新率切换仍未修复（待完善）；详见
[`repro/woa/refresh/README.md`](../repro/woa/refresh/README.md) §6。

## 2026-12-22（傍晚，历史尝试，结论已被夜间对照推翻）：CommitVidPn 钩子版

曾尝试只在 `qcom_gpu` `CommitVidPn` setter 调用点 `0x2a0d8` 安装钩子
（1936bb6，`b757e6b1…`，源 `2fd1ff47…`）：先调用原 setter，再以
`MjtRefreshHook(ctx, rate)` 重写 MDSS DSI/INTF/PLL 时序，置 `w22=0`
并跳到清理路径 `0x2a114` 提前返回，不再安装旧 `0x2c34c` skip 补丁。
当时以 `ChangeDisplaySettingsExW` 全五档返回成功、切 120 保持 17 秒、
GDI 截图/UIA 确认框作为“修复”依据；后续物理 SSPP 复核证明这些验证
不充分（原生 Settings 仍黑屏回滚，见上一节）。该版本的正面结论仅是：
相比旧 hook+skip 版，26300 重启登录不再出现 `dwm.exe 0xc00000fd` 栈
溢出。最终以 hookless 版为准；旧 hook+skip 驱动备份在
`private/woa/refresh/backup_v1/`。

## 2026-12-22（下午二）：刷新率工具 26300 恢复（hookless `mojito_refresh`）+ Wi-Fi 自动取证

**背景**：官方 26300 cleanroom 上启用旧版 `mojito_refresh.sys` 后登录时
`dwm.exe` 栈溢出（`0xc00000fd`，`ntdll.dll`）；旧版驱动启动时自动安装
`qcom_gpu` 运行时补丁（`0x2a0d8` setter hook + `0x2c34c` legacy surface
skip），原生 Settings 切换也仍黑屏回滚（后续夜间无钩子对照确认仍未修复，见上）。

**修复**：`mojito_refresh.c` 的 `EnsureAutoPatched()` 默认直接返回，不再
自动安装 qcom_gpu hook/skip 补丁；保留原代码供后续研究原生设置切换。
`Mojito Refresh.exe` 继续通过 IOCTL `CMD_APPLY` 直接重写 MDSS
DSI/INTF/PLL 时序。构建产物：`mojito_refresh.sys` 17,944 B
`bdf4cd18…`（hookless，`build.sh` 重建时间戳不同会变哈希），源文件
`mojito_refresh.c` `59e297a3…`；旧 hook 版 18,456 B `c1353038…` 备份在
`private/woa/refresh/backup_v1/`。

**26300 cleanroom 实机验证（2026-12-22）**：
- 服务 `mojito_refresh` Running/Automatic，重启登录后 `dwm.exe` 稳定、
  Application 日志无崩溃，桌面与 explorer 正常；
- `Mojito Refresh.exe` 随用户启动目录运行（`mojito_rate_ui.log` 到达
  message loop）；
- 通过 IOCTL 依次应用 30/60/90/120/144 Hz 并回到 144：DSI0_H
  `0x025A005A/0x025A005A/0x02EA00EA/0x025A005A/0x02400040`、
  INTF period 与 PLL 寄存器逐项匹配模式表，`hookInstalled=0`，
  DWM 全程保持同一 PID、无异常事件；
- **Windows 原生“设置 → 显示 → 高级显示”切换仍黑屏回滚**（2026-12-22
  夜间无钩子对照确认原厂 `qcom_gpu` 自身也会失败）；独立 UI 切换
  （Windows 模式保持 144）为当前可用方案。

**Wi‑Fi 掉线持续观测**：2026-12-22 下午多次复现 `qcom_wlan`
（26.12.1.100）掉线：主接口在 15:02、15:23、15:53 等时间固定出现
`11004 无线安全功能已停止` → `8003 网络被驱动程序断开连接` → 自动重连
`关联时驱动程序已断开连接` → `无可见连接接入点 RSSI 255`，之后
`WLAN`/`WLAN 4` 均断开，扫描/关联路径不可用；主机同一 AP 稳定、无睡眠/
唤醒/PNP/WER 错误，NDIS Operational 无事件，`ResetRecoveryHistory` 未更新。
在线 `Restart-NetAdapter WLAN` 会卡住并可能把主接口留在 Disabled，需重启
恢复。设备已安装 `MojitoWiFiWatch` 计划任务（SYSTEM 开机自启），每 5 s
观察 `WLAN` 状态，检测到 Up→断开后等待 35 s 自动保存 WLAN 事件、NDIS
日志、WLAN report、适配器/PnP/注册表快照到
`C:\ProgramData\MojitoDiag\wifi\`（保留最近 5 次）；15:53:31 的掉线已由
它成功捕获到 `20261222-155439`。根因仍待驱动层/固件进一步定位；恢复
手段为重启 Windows（重启后连接恢复）。

**0.8.6.0 电池状态通知加固（2026-12-22 傍晚）**：0.8.5 及更早偶发启动后
Windows 电源管理器未收到电池状态：`GetSystemPowerStatus` 返回 `AC=1
Flag=128 LifePct=255`，任务栏电池图标消失、Settings 电源页显示 100% 假值，
而 `Win32_Battery`/root\wmi `BatteryStatus` 正常（实际约 57% 充电中）。
0.8.6.0（`oem6.inf`，sys 41,496 B `21e67c55…`，源 `f0d877eb…`，cat
`cbc30bb8…`）在 `ClassInit` 后把通知窗口延长到 60 个 sweep（约 5 分钟），
每 sweep 调用 `BatteryClassStatusNotify`、每 6 个 sweep 调用
`BatteryClassUpdateData`（当前真实 AC 状态），并在 pulse 48/36/24/12
重放伪拔线/恢复脉冲，以覆盖 Explorer/电源服务晚初始化窗口；诊断寄存器
`BattInitSt/BattNotifySt/BattUpdateSt=0`、`BattNotifyCnt/BattUpdateCnt`
增长。重启后实测 `GetSystemPowerStatus=AC=1 Flag=8 LifePct=57`，任务栏
电池图标恢复。Wi‑Fi 妥协措施：PCIe ASPM 关闭（AC/DC=0）、无线适配器
节能最高性能（AC/DC=0）、`MojitoWiFiWatch` 继续捕获下一次掉线；
`qcom_wlan` 26.12.1.100 掉线根因仍待驱动/固件层定位。

## 2026-12-22（下午）：PD 快充遥测修复 + 用户充电阈值（`mojito_batt` 0.8.5.0）

**目标**：修复 PD 快充下 `Charging=False/ChargeRate=0` 误判；实现用户可调的
停止/恢复充电阈值、物理停充与桌面 UI。

**遥测修复**：移除 `Publish`/`BQueryStatus0` 中旧版“负电流（`< -30 mA`）
视为未充电”的弱 USB 保护（SM8750 ADSP 快充上报负电流，Linux
`qcom_battmgr.c` 同样规范化符号）；实测 PD 快充 `Charging=True`、
`ChargeRate≈32–37 W`、电量 15%→21% 约 1%/min。

**充电阈值机制（关键发现）**：
- 仅用 `0x48 BATTMGR_CHG_CTRL_LIMIT_EN`（属性 24/25/26）时，ADSP 接受请求、
  回读正确并在阈值翻转状态/`Charging=False`，但**不切断实际充电电流**：
  0.8.0/0.8.1 两次实测（80/75、95/90）均继续充到 100%，周期重发与 PD
  切换重发 0x48 都无效；
- 真正物理停充是 `BAT_PROP_SET (0x31)` 写属性 10 `BATT_CHG_CTRL_LIM` = 0；
  写回属性 11 最大值 `12,400,000 µA`（12.4 A）恢复。0.8.2 raw battmgr 通道
  实测 PD 快充中写 0：raw 电流 `-3.96 A → 0 mA`、电池电压回落约 100 mV、
  PD 输入 `2990 → ~730 mA`、AC 在线、不充不放；
- 驱动滞回：原始 SOC（属性 4，×100）≥ End×100 置 `ChgLimStopped=1` →
  prop10=0，≤ Start×100 清除 → prop10=limMax；启动时已 ≥End 也立即停充；
  停充态且 AC 在线且 `|Prop[9]| > 400 mA` 时每轮重发 prop10=0（0.8.4），
  并在配置/适配器签名/电池状态变化时重发 0x48（移除周期重发避免竞态）；
- 参数 `HKLM\SYSTEM\CurrentControlSet\Services\mojito_batt\Parameters`
  下 `ChargeLimitEnable/End/Start`（当前 1/80/75）；诊断 `ChargeCtrl*`、
  `ChargeLimitStopped/Cmd/Ack/Fails`、`ChargeCmd*`、`ChargeLastOk`；
- 桌面 UI：`repro/woa/battery/charge-limit/MojitoChargeLimit.ps1` +
  `.vbs` + `install.ps1`，注册 `MojitoChargeLimitUI` 隐藏计划任务并创建
  桌面/开始菜单 `充电阈值.lnk`（无 UAC/控制台，图标 `powercpl.dll`）。

**实机验证（官方 26300 cleanroom，acpi220）**：
- 0.8.3（95/90）：97–98% 时应用限制，13:42:46 电流收敛 0、`usbI≈728 mA`、
  `usbV=8957 mV`、`rate=0`；0.8.3 设 96/95 后拔线放电到 ≤95% 再插 PD
  于 14:04:06 恢复快充 `-6230 mA`；
- 0.8.4（96/95 完整周期）：96% 停充 `I 1286→58→0 mA`、`V=4402 mV`、
  `usbI 600–970 mA`、`rate=0`；拔 PD 放电至 92–93%（≤95）自动恢复 prop10；
  14:24:36 重插 PD 恢复快充 `-5100 mA`；充回 96% 于 14:27:21 自动停充
  （`I=0`、`V=4421 mV`、`rem 46127 flat`）；
- 0.8.5 最终清理版：移除 `Dbg*`/`BmTest` 调试寄存器与临时通道，`oem22.inf`，
  `mojito_batt.sys` 40,472 B `1f86334f…`、签名 cat `c0e34966…`；重启后
  绑定确认；最终 80/75，`ChargeCtrl 75/80`、`ChargeLimitStopped=1`、
  `ChargeLimitCmd=0`、`Ack=59`、`Fails=0`、`LastOk=1`，电量 88% 高于停止
  阈值时 WMI `PowerOnline=True/Charging=False/ChargeRate=0`；UI 安装与
  截图验证显示“设置 80/75 / ADSP 回报 80/75 / 已应用 Ack=1”。

**踩坑**：DriverStore 残留多个 `mojito_batt` 包时，重启后 Windows 可能
回退旧绑定（实测 0.8.4/oem21 覆盖 0.8.5/oem22）；删除旧 oem 包（活动旧包
用 `/uninstall /force`）、确认 `DEVPKEY_Device_DriverInfPath` 为 `oem22.inf`
后重启即可。热替换驱动瞬间旧 ADSP GLINK worker 未释放会暂时无电池，重启
恢复。0.8.4 升级时残留的 `Dbg*` 寄存器值可手动清理。详见
[`repro/woa/battery/README.md`](../repro/woa/battery/README.md) §3.4 与
[`repro/woa/battery/charge-limit/`](../repro/woa/battery/charge-limit/README.md)。

## 2026-12-22（上午）：Windows 26300 开机 GPU 内存异常根因与修复

**现象**：cleanroom 26300 开机内存占用 70%+；`qcom_gpu` 设备重启释放约
7.8 GB；空 `D3D11CreateDevice` 每个设备固定占约 216 MiB。

**根因**：Erhai 自研 `a830_umd_arm64.dll` + Turnip/WDDM 栈：每个 D3D11 设备
创建两个 `maxSets=8192` 的 Vulkan descriptor pool（2×0x4B80000 = 151 MiB），
且内部 slab 分配器为小块 buffer/image 各预申请 32 MiB `VkDeviceMemory`
（2×0x2000000 = 64 MiB）；`qcom_gpu.sys` 把这些页都用 MDL 锁成不可换页系统
内存。全量 Windows 开机十几个进程各建 D3D11 设备 → 约 6 GB 锁死。上游
OnePlus Pad 2 Pro issue #2 同样报告 220 MiB/空设备。

**修复**：`repro/woa/gpu/patch_a830_umd_memory.py` 把两个 descriptor pool
缩为 512 sets（计数同比例，保持每 set 容量），slab 32 MiB→8 MiB（按需再扩）；
配套重新生成并签名 `qcom_gpu.cat`（含 144v14 `qcom_gpu.sys`）。
结果：空设备固定占用 **216→~27 MiB**；cleanroom 26300 开机 Commit
**8.27→5.18 GB**，可用 **6.4→9.2 GB**，3840×2560@144、DWM/Explorer/Notepad
正常。
**重负载压测（2026-12-22）**：`TubaWinUi3 2.0.0` 内置 WebView2「毒蘑菇测试」
3200×1800（720p×2.5）最高压运行：GPU 3D 引擎原始计数多帧峰值 **120–134%**
（任务管理器平滑 45–76%）、GPU 温度 **82°C**，CPU 仅 2–13%，单帧约 2.3–3.0 s
（覆盖层取整显示 0 FPS）；系统内存 **7.0/14.7 GB（48%）**、可用约 8.0 GB、
Commit 6.9–7.1 GB 稳定，非分页池 221 MB 稳定；DWM 单实例，无 TDR/WHEA 事件；
停止后 Commit 回落 5.72 GB、可用 9.11 GB。结论：512-set pool + 8 MiB slab
足以支撑该重载，瓶颈是 GPU 执行而非内存容量（如遇 descriptor 池不足可用
`--sets 1024/2048`）；该轻量驱动未暴露 Adreno 频率/功耗，无法确认是否满频；
大型游戏/3DMark 未测。
**踩坑**：替换 DriverStore DLL 时 ACL 只允许 SYSTEM/Administrators 会导致
DWM 加载 UMD 失败、黑屏（背光）且 `dwmcore.dll 0x889800b0` 循环崩溃；必须
先 `icacls ... /grant *S-1-5-32-545:(RX) *S-1-15-2-1:(RX)`。
详见 [`repro/woa/gpu/README.md`](../repro/woa/gpu/README.md) §0。

## 2026-12-22（凌晨三）：官方 26300 ISO cleanroom 完成 + acpi220（EbsMarker 双 winload 布局）

**目标**：只用官方 Windows 11 ARM64 26300.9457 ISO 做一次 WOA cleanroom
安装（不依赖 Tiny11/旧 ufs28 WinPE），并把复现步骤脚本化。

**根因与修复（acpi220）**：
- 官方 26300 `winload.efi`（10.0.26100.9444）布局与旧 WinPE
  （26100.6584）不同；旧 `EbsMarkerDxe` 把 EBS 返回点 `0x173C4`、上下文 D
  `0x31F420`、ntoskrnl 入口/AMU 地址等全部写死，新 winload 返回点低 12 位
  为 `0x534`，导致 EBS 钩子整段跳过（上下文恢复、SVAM 重定向、页表遍历
  NOP、LocalSwitch、ntos AMU 补丁均未执行），官方 WinPE 卡在静态徽标。
  纯官方未修改 WinPE 同样复现，排除 helper/BCD/驱动因素。
- acpi220 的 `EbsMarkerDxe.c` 引入 `WL_LAYOUT` 双布局表（旧 26100.6584
  与新 26100.9444/ntoskrnl 26300），所有偏移经新旧二进制逐项核对：
  EBS 返回点 `0x17534`、上下文恢复 `0x17544`（`0x9400C737`）、
  switch helper `0x49220`、SVAM `0x17B78`、`RtlQueryFeatureConfiguration`
  `0x609C8`、最终跳板 walker `0x2166C`（`0x9406C6C7`）、上下文 D
  `0x338B80`、F7 `0x338E98`、交接栈 `0x338CD8`、ntos 入口 `0xAA2B90`、
  AMU 补丁 `0x487DE4`/`0x49A770`；旧布局 offset 与旧 bugcheck stub 保留。
- 指纹：FD `7d18fb214c73c1f9ecb9269bb512afdc0aea2e1d368e59503c4390acca81078e`；
  合体 BOOT target=1（seq=220）
  `151fea1c211a27a0ed24b78da6861a458d31293df65863460698fa303121a834`；
  zero `82a06515309b32908ff4549787a74a839a28dc58774bb32f448177e356bd3f86`。
  详见 [`repro/uefi/stages/woa-acpi220-winload-26300.md`](../repro/uefi/stages/woa-acpi220-winload-26300.md)。

**cleanroom 实测（官方 ISO 26300.9457，SHA-256 `cd573df7…`）**：
- 纯官方 26300 WinPE ESP（官方 BCD/bootmgfw/boot.sdi + 未修改 `boot.wim`）
  在 acpi220 下越过徽标，进入 Windows Setup“安装驱动程序以显示硬件”
  页面（无 UFS 驱动，预期）；证明修复生效。
- helper ESP（官方 26300 启动文件 + 官方 `boot.wim` 仅把 `SYSTEM\Setup\
  CmdLine` 改为 `mjt_init.exe`，注入 `mojito_ufs`/`mojito_touch`/helper，
  WIM sha `b044b86a…`，ESP sha `0b05e22d…`）完成 Windows 11 专业版
  Index 3（`install.wim` 9 GiB `win_install` 分区，镜像 sha `ab2f963f…`）
  到 UFS 21 号分区的离线安装；helper 指纹 `ae21a1c1…`；OOBE 完成、
  触控正常、MojitoLink 正常。
- cleanroom 重装驱动栈后（Erhai qcom_smmu/qcom_wlan/qcom_gpu 144v14、
  nxbt、mojito_keys、mojito_batt 0.7.2.0（后升级 0.8.5.0，见顶部
  2026-12-22 下午节）、mojito_ucsi 0.1.3.0、
  mojito_audio 1.1.0.6、mojito_cam 1.0.0.3、mojito_bl、mojito_pwr）：
  `MJT3653`/`ROOT\CAMERA\0000`/`MJTUC001`/`MJT4B59`/`HMRB7861`/
  `HMRG0830`/`MJTB0001`/`HMRI8750`/`HMRW7861`/`ROOT\MEDIA\0000` 全部 OK，
  无异常设备；GPU 3840×2560@144，DWM 正常；电池 75% 充电中；BT
  `Phase=transport`；`mojito_pwr` `SetErrors=0`；音频端点/驱动已加载
  （`AudStage=11`、`AudAmpMask=63`），按用户要求未做任何播放/录音测试；
  Wi-Fi 驱动 Running/未连接。
- **发现（历史，2026-12-22 下午已修复）**：旧版 `mojito_refresh.sys` 在
  Windows 26300 登录时因自动 qcom_gpu hook/skip 补丁导致 `dwm.exe`
  栈溢出（`0xc00000fd` in `ntdll.dll`，DWM 10.0.26100.9278 / ntdll
  10.0.26100.9457；Dwminit 显示设备 Qualcomm Adreno 830），表现为锁屏
  正常、桌面有背光黑屏；停止并禁用服务/任务/启动项后桌面恢复。hookless
  版本已修复该崩溃（见顶部 2026-12-22 下午二节）。
- **屏幕刷新率状态**：独立 `Mojito Refresh.exe` 在 26300 已恢复可用
  （30/60/90/120/144 硬件时序切换，Windows 模式固定 144）；
  Windows 原生设置切换仍黑屏回滚（待完善，见顶部夜间对照）。
- 复现脚本与详细步骤见
  [`repro/woa/cleanroom-26300/README.md`](../repro/woa/cleanroom-26300/README.md)
  （含 helper 构建、官方 boot.wim/BCD 处理、GPT/win_install、ESP 组装、
  EDL 刷写、驱动部署与 `mojito_refresh` 注意事项）。

## 2026-12-22（凌晨二）：Windows 音频静音/音量与重启无声修复（`mojito_audio` 1.1.0.6 + `mojito_batt` 0.7.2.0）

**现象**：Windows 下把扬声器调成静音后仍有声音；重启一次后，音量滑块/
系统提示音完全无声。

**根因与修复**：
- **静音/音量无效**：`mojito_audio` 1.1.0.5 的端点拓扑 volume/mute 节点只
  保存属性，Windows 把音量/静音当作硬件已处理，驱动未缩放 PCM。1.1.0.6 在
  扬声器拓扑收到 SET 属性后调用 `MojitoDspSetSpeakerVolume/Mute`；驱动把
  Windows 下发的 `-96..0 dB`（0.5 dB 步进）查表换算为 Q15 增益，在
  `MojitoDspSubmit` 提交共享内存前对 16-bit PCM 做软件缩放，静音时输出全 0。
  `kshelper.cpp` 同时把 `ALL_CHANNELS_ID` 音量/静音循环上界修正为
  `MaxChannels`，并在拓扑层区分扬声器/麦克风（仅扬声器驱动 PCM 缩放）。
- **重启后无声**：`mojito_batt 0.7.1.0` 的注册表调试桥（`GprTxSeq/GprTxData`）
  开机时 `RegSeqLast=0`，会把上次调试残留的 408 B `kGraph40` 包先于
  `kGraph0` 重放；DSP 已创建图 `0x4010`，随后 `mojito_batt` 自己再发
  `kGraph40` 返回 status 24（`AR_EDUPLICATE`），播放初始化失败（并伴随
  `audiodg` 挂起）。0.7.2.0 启动时把 `RegSeqLast`/`RegTxDone` 初始化为
  `GprTxSeq` 现值、`PcmLoadedSeq` 初始化为 `PcmLoadSeq` 现值，只接受此后
  新的 host GPR 写入；残留注册表值已清理。

**实机验证（2026-12-22，重启后）**：
- `Graph0Status=0`、`Graph40Status=0`、`GraphRsp=2`、`AudStage=11`、
  `AudAmpMask=63`；
- Windows 50% 端点音量下发 `AudVolRaw=4294279168`（-10.5 dB）、
  `AudVolSteps=21`、`AudGainQ15=9783`；440 Hz 测试音 + WCD9390 麦克风回采
  在 50% 未静音时 440 Hz 幅值约 `2.05e-3`；
- 端点 `mute=1` 后同法回采降到 `4.6e-5`（底噪），确认静音生效；测试后已恢复
  未静音 50%；
- 产物指纹：`mojito_audio.sys` 110,032 B `7126120b…`、INF `d9f9dabd…`、
  cat `0c6927d6…`；`mojito_batt.sys` 37,328 B `63b723ca…`、INF `9e6a6a46…`、
  cat `fe732851…`。源码与复现细节见
  [`repro/woa/audio/README.md`](../repro/woa/audio/README.md) 与
  [`repro/woa/battery/README.md`](../repro/woa/battery/README.md)。

## 2026-12-22（凌晨）：Windows 充电基线测试（历史记录；遥测与充电阈值已由 0.8.5 完成）

**目的**：在 Windows 下实测原厂 PD 充电器充电曲线，为后续“充电阈值/停止充电”
功能提供基线；同时用 Wi‑Fi 反向 TCP 遥测持续记录（Windows 主动出站连接主机监听端口，每 2 秒上报电量/电压/容量/充电状态，不依赖 USB 数据线）。

**实测结果（设备与主机同一 Wi‑Fi 网段，USB 数据线可断开）**：
- 快充开始：23:15:21，51%，电池电压 3.86 V；23:59:08 到 100%（4.529 V），
  用时约 **43.8 分钟**；满容量 48,049 mWh；按容量增量折合平均约 **31.7 W**；
- 90% 后进入恒压收尾（电压峰值约 4.557 V，随后回落至 4.54–4.55 V）；
  100% 后约 5.7 分钟内保持 100%、电压 4.53–4.54 V，未过充；
- 全程 50.6 分钟、1502 条采样无断连/丢包；当前 Windows 默认直接充到 100%，
  尚无用户可设的充电阈值。

**发现的问题（挂起，未部署修改）**：
- PD 快充切换后 `root\wmi BatteryStatus` 的 `Charging` 变为 `False`、
  `ChargeRate` 变为 `0`（普通 5 V 输入时正常显示 `Charging=True`、约 6 W），
  但电量/电压/容量持续上升。根因与 Linux 主线 `qcom_battmgr.c` 注释一致：
  SM8750 ADSP 固件在快充时把 `BATT_CURR_NOW` 上报为**负值**，而
  `mojito_batt` 原有的“弱 USB 源负电流视为未充电”判断误把快充判成未充电。
- 已确认 SM8750 battmgr 具备官方充电控制接口（属性 24/25/26：
  `BATT_CHG_CTRL_EN/START_THR/END_THR`，请求 opcode `0x48`
  `BATTMGR_CHG_CTRL_LIMIT_EN`，字段 `enable/target_soc/delta_soc`；
  停止阈值 55–100%、恢复阈值 50–95%），可用于后续充电阈值/停止充电实现。
- **挂起项**：遥测字段修复（`mojito_batt` 去除负电流误判、规范化功率符号）
  和充电阈值/停充功能均尚未部署/验证；当前 `mojito_batt` 为 0.7.2.0，但
  只加入上方音频桥 GPR 开机重放修复，不含遥测修改，充电遥测/阈值仍保持
  0.7.1.0 行为并挂起。

## 2026-12-21（深夜二）：Windows 麦克风（`mojito_audio` 1.1.0.5，WCD9390 SoundWire 采集）

**目标**：在 Windows 上补齐 WCD9390 内部麦克风采集端点，使 WASAPI /
WinRT 应用可录音，并复测 Camera 视频录制。

**实现**（详见 [`repro/woa/audio/README.md`](../repro/woa/audio/README.md)）：
- `mojito_audio` 1.1.0.5 在原有扬声器 WaveRT 端点旁新增
  `WaveMicArray1`/`TopologyMicArray1` 采集接口端（`KSCATEGORY_CAPTURE`，
  `KSNODETYPE_MICROPHONE_ARRAY`，FormFactor=4，事件驱动；格式 48 kHz /
  16-bit / stereo，Windows 引擎 mix format 32-bit float stereo）。端点
  当前显示为 `Microphone Array (Mojito TB522FU Speakers (AW88461))`。
- **采集硬件链**：RPMh `apps_rsc` 供电 S3G 1904 mV / L15B 1800 mV /
  BOB1 3032 mV；Q6PRM 投票 LPASS/DCODEC 并请求 `TX_CORE_MCLK 0x30c` 与
  `VA_CORE_MCLK 0x307` 19.2 MHz；LPASS TLMM pin0/1/2/14 配成 SWR TX
  引脚；VA/TX macro 初始化（含 Linux 要求的 `SWR_AMIC0/1_CTL=0`）；
  SWR2 主控复位/枚举/帧发生器；GPIO101 复位 WCD9390（dev1 attach），经
  SoundWire 写 40 个 probe + 37 个 capture 寄存器（含 `0x3029=0x55`、
  `0x3136=0`、`0x346d=0x0e` 与 DP1/port2 通道配置），按 Linux 硬件要求
  加入预充/ micbias / settle 延时。
- **AudioReach 采集**：图 `0x4009`（`CODEC_DMA_TX1 0x6090 → LOG 0x6091`）
  与 `0x4003`（`LOG 0x6020 → MFC 0x6021 → PCM_CNV 0x6022 → PCM_ENC
  0x6023 → RD_SH 0x6024`），交叉 `0x6091→0x6020`；图开/配置完成后
  `APM_CMD_SHARED_MEM_MAP_REGIONS` 映射 64 KiB 非缓存连续缓冲（8 槽 ×
  8192 字节步长），以 `DATA_CMD_RD_SH_MEM_EP_DATA_BUFFER_V2`（1920 B/
  周期）读取并持续重发；关闭时按 Linux q6apm 布局发送
  `APM_CMD_SHARED_MEM_UNMAP_REGIONS`（`+36 payload_size=4`，修正了此前
  的 APM 状态污染）。64 KiB 环形缓冲 + 活性检查：若开头 chunk 仅 0/±1
  则关闭图、重新初始化硬件并重试（最多 12 次），规避偶发的初始化后
  静音态（正常/失败态 WCD/TX/SWR 寄存器快照一致）。
- GPR 单接收线程按 opcode 分发到 control / write-done / read-done 三个
  队列；`MojitoDspShutdown()` 在 DriverUnload 停线程并关句柄。

**实机验证（2026-12-21）**：
- WASAPI `miccap`：采集端点 1 个，2ch/48k/32-bit float；3.5 s 约 350 个
  10 ms 包，`nz≈3.3e5/3.36e5`、`avgAbs≈50–400`、`peak≈1e3–9e3`；
  `AudCapUnder≈7–8`（启动期）、`AudCapUnmap=0`；多次驱动重载/多次打开
  自动重试后均成功；
- WinRT `MediaCapture` 纯音频 AAC：`mcarec_test.m4a` 3.03 s、48 kHz
  stereo、约 78 KB，`ffmpeg volumedetect` mean≈−43 dB、max≈−22 dB；
- 扬声器 440 Hz 播放 + `miccap` 同时运行：0.5–2.0 s 内 440 Hz 幅度
  ≈`5e-3`，停音后≈`2e-5`；同时验证播放/采集共存；
- Camera 应用视频录制复测仍失败：直接 WinRT `MediaCapture` 音视频/纯视频
  H264/HEVC 报 `0xC00D6D76 MF_E_UNSUPPORTED_D3D_TYPE` 或 `0x80070032`，
  0 字节 mp4；纯音频录音正常、合成 H264 `SinkWriter` 正常，确认是 MF
  视频编码/D3D 类型管线问题，而非麦克风缺失（详见相机 README）。

**边界**：麦克风采集端点名称仍带父设备显示名；初始化偶发静音仅由重试
规避，未定位单一寄存器/时序根因；Camera 视频录制仍失败；HDR/游戏基准、
拔线放电/充满截止未测。

## 2026-12-21（深夜）：Windows 相机（`mojito_cam` 1.0.0.3，OV02B10 NV12 AVStream）

**目标**：在 Windows 上打通 C1 OV02B10 相机，使 Camera 应用可以实时预览
并拍照。

**实现**（[`repro/woa/camera-win/README.md`](../repro/woa/camera-win/README.md)）：
- `mojito_cam.sys` 是单输出针脚的 AVStream 相机驱动（`PINNAME_VIDEO_CAPTURE`，
  同时注册 KSCATEGORY_VIDEO_CAMERA/VIDEO/CAPTURE），输出 **NV12 1600×1200**
  （2,880,000 B，30 fps 媒体类型，4 帧分配器）。
- 硬件链路：OV02B10（CCI1 0x3c，ID 0x002b，GPIO109 复位、GPIO92 MCLK3、
  GPIO117/118 CCI）→ RPMh `ldob7`/`ldob10` + `smpg3` 等电源 →
  CAMCC `cam_cc_titan_top_gdsc` + PLL/RCG/分支 → CSIPHY5（1 lane + clock，
  103 项 DPHY 表）→ CSID0（raw10 BGGR 1600×1200，RDI0 VC0/DT 0x2b）→
  VFE0/TFE0（WM 0x2400，3 槽环形缓冲）→ `\Device\QcomSmmu` SID `0x1c00`。
- 采集线程每 5 ms 轮询 CSID BUF_DONE，推进 VFE 地址；raw10 解包、双线性
  demosaic、固定 LUT（R 1.60 / G 1.00 / B 1.35，黑电平 64）转 BT.601
  limited-range NV12，按平均 Y 做 AE（exp 0x20..0x4BF，gain 0x10..0xF8）。
- 关键修复：
  1. 必须先 `Csid0Reset` 再 `Vfe0Start`，并补齐 `cpas_vfe1`、`cpas_vfe2`、
     `qdss_debug_xo` 分支及 `tfe1_src`/`tfe2_src`/`xo_src` RCG，否则 CSID
     不产生 BUF_DONE。
  2. raw 缓冲改用 `MmCached` + MDL + 转换前 `KeFlushIoBuffers`，转换从
     377 ms/帧降到 3–11 ms/帧。
  3. **Camera 应用黑屏根因是驱动只输出 YUY2**：Windows 11 Camera 应用在
     Adreno GPU 上对 YUY2 走 D3D 转换时报
     `PhotoCaptureStartFailed (0xA00F4250 / 0x887A0005 DXGI_ERROR_DEVICE_REMOVED)`，
     FrameServer 只完成 Initialization/SetOutputType 而不发起 FSStream Start。
     改为 NV12 后预览与拍照立即正常（FrameServer MediaType 变为 NV12
     1600×1200，Stride 1600）。
  4. 传感器相对设备安装旋转 180°。接口 `FSSensorOrientation=180` 会让
     FrameServer 进入 FSStream Start→Stop→重试循环并黑屏；改为在驱动里对
     NV12 平面原地 `RotateNv12_180()`，预览与保存照片方向均正确（用户确认）。
- 安装：设备节点 `ROOT\CAMERA\0000`（`devcon install ... Root\MojitoCam`），
  驱动经 `pnputil /add-driver ... /install` 从 1.0.0.1 升到 1.0.0.3；
  WindowsCamera 包 `Microsoft.WindowsCamera_2025.2505.2.0_arm64_`。

**实机验证（2026-12-21）**：
- `mftest.exe`（MF SourceReader，请求 NV12）`SetCurrentMediaType hr=0`，
  `fmt=1600x1200`，`buf len=2880000`，40 帧约 1.17 s（39 个 sample）；
- Windows Camera 应用实时预览正常，`CamPinState=770`（RUN）、
  `CamFramesDone` 持续增长、`CamFramesDropped=0`、`CamConvUs≈7–11 ms`；
- Camera 应用拍照成功，JPEG 保存到
  `C:\Users\<user>\Pictures\Camera Roll\WIN_YYYYMMDD_HH_MM_SS_Pro.jpg`
  （1600×1200）；用户确认预览方向正确；
- 复现包：`repro/woa/camera-win/`（驱动源码、`cam2_tables.h`、INF、
  `build.sh`、`tools/mftest.cpp`、README）；`cam2_tables.h` 来自 Linux
  `phy-qcom-mipi-csi2-sm8750.c` / `ov02b10.c`（GPL-2.0），已在
  `THIRD_PARTY.md` 归属。

**边界**：Camera 应用预览/拍照已通；视频模式与直接 WinRT `MediaCapture`
音视频/纯视频录制仍失败（H264/HEVC 报 `0xC00D6D76
MF_E_UNSUPPORTED_D3D_TYPE` 或 `0x80070032`，0 字节 mp4）；麦克风 WCD9390
已由 `mojito_audio` 1.1.0.5 打通（纯音频 AAC 录音正常，问题不是麦克风
缺失），后续需查 MF 视频编码/D3D 类型协商；图像仅固定 LUT + 平均亮度
AE，未做 CCM/AWB/降噪标定；单 capture pin，无 preview/image pin、camera
profile 或 DMFT；驱动仍保留 `Cam*` 诊断注册表写入。

## 2026-12-21（晚）：Windows 扬声器音频（`mojito_audio` 1.0.2.0 + `mojito_batt` 0.7.1.0）

**目标**：为 Windows 增加原生默认扬声器输出端点，先打通本机 ADSP
AudioReach + Secondary TDM + 6× AW88461 的播放链路（麦克风/相机另行）。

**实现**：
- `mojito_batt` 0.7.1.0：在同一 ADSP GLINK 线程打开第二个逻辑通道
  `adsp_apps`（ALCID=2，20 × 512 B intents），发 `APM_CMD_GET_SPF_STATE`，
  通道就绪后发送 `kGraph0`（0x4001）/`kGraph40`（0x4010）的
  `APM_CMD_GRAPH_OPEN`；新增 `\Device\MojitoAdsp` 桥（SEND
  `0x83002000`、RECV_NB `0x8300200c`、RECV_WAIT `0x83002010` 20 ms、FLUSH
  `0x83002008`），`OnGpr` 把收到的 GPR 包放入 16 × 512 B 环；
  原有电池/UCSI 路径不变。详见 [`repro/woa/battery/README.md`](../repro/woa/battery/README.md)。
- `mojito_audio` 1.0.2.0（[`repro/woa/audio/README.md`](../repro/woa/audio/README.md)）：
  改编自 Microsoft Simple Audio Sample（MIT，移除 WDF/KMDF，纯 WDM
  PortCls），注册 `Speakers (Mojito TB522FU Speakers (AW88461))`；WaveRT
  48 kHz / 16-bit / stereo 事件驱动、3840 B（2 × 1920 B 包）。`SetWritePacket`
  按包边界把数据复制到 8 槽内核队列，DSP 线程写入 64 KiB 非缓存连续缓冲
  并以 `DATA_CMD_WR_SH_MEM_EP_DATA_BUFFER_V2`（`0x0400100A`）提交到 WR_SH
  `0x6001`；`MojitoDspReady` 完成 SMMU SID `0x1001/0x1041` 注册、TLMM 位
  模拟 I2C 加载 6 颗 AW88461 ACF、TDM 引脚（GPIO121/123/124）、PRM 时钟
  `0x202`=12.288 MHz、共享内存映射、10 个 SET_CFG（PCM_DEC/CNV 2ch
  16-bit、WR_SH 16-bit 48k、MFC 8ch 32-bit、TDM 8×32-bit）、两图
  prepare/start 与 6 颗功放启动（`AudAmpMask=63`）。硬件衰减固定在
  profile + 256（对齐 Linux `awinic,maximum-volume=<767>`，约 −24 dB
  安全余量）。
- 关键修复：此前按模拟线性位置从 `m_pDmaBuffer` 任意偏移取样，会把相邻
  包拼错，听到的“电流声/杂音”即来源于此；改为在 `SetWritePacket` 中按
  1920 B 包边界取数后恢复正常。
- 仓库整理：新增 `repro/woa/audio/`（源码、`build.sh`、`tools/gen_acf.py`、
  `gen_cmds.py`、`gen_graph.py`、README、Microsoft MIT 许可文本）；
  `repro/woa/battery/src/graph_pkts.h` 入仓并可由生成器逐字节复现；
  ACF 二进制不入库，构建时由使用者自己的 `aw882xx_acf.bin` 生成
  `acf_regs.h`；`THIRD_PARTY.md` 增补 Microsoft 样本 MIT 归属。

**实机验证（2026-12-21，acpi219，Windows 11 26200 ARM64）**：
- `ROOT\MEDIA\0000` 绑定 `mojito_audio` 1.0.2.0（DriverStore
  `mojito_audio.inf_arm64_87d64b4c81eac49c`，发布名 `oem39.inf`），默认
  端点 `Speakers (Mojito TB522FU Speakers (AW88461))`；开发期 t15 以 8 s
  440 Hz 测试音测得 806 writes / 808 completions / 808 rx / `DspErrs=0` /
  队列丢弃 0，抓取的第 51 包波形与 WAV 一致；
- 正式构建用户确认：播放正常、无“电流声”，Windows 音量键/滑块可调，
  最大音量可接受（“这个音量可以了”）；
- 旧测试包 `mojito_audt3..15`/`mojito_audtest`/`mojito_audprobe` 已删除，
  仅保留正式 `mojito_audio` 包；主机重启后本机会停在 UEFI SimpleInit
  菜单，需手动选择 Windows；
- 指纹：`mojito_audio.sys` 89,624 B
  `5d46c4e3550a0b8baec0b066319978b813c7d8a6ec7f2f7019b33a8eaf629188`；
  `mojito_audio.inf` `3030596a…`；`mojito_audio.cat` `d1a60404…`；
  `mojito_batt.sys` 37,400 B `d423fbc2…`；
  `mojito_batt.c` `afcdc75e…`；PE 时间戳与签名时间随构建时刻变化，
  代码节内容一致，详见 audio README。

**边界（当时状态）**：仅扬声器输出；Windows 麦克风（WCD9390 SoundWire）与
相机未做（后续已补齐，见上方 1.1.0.5 音频与相机章节）；
驱动首次流初始化同步完成 DSP 启动（约 1 s）；功放无硬件音量控制。

## 2026-12-21（下午）：Windows 电源模式切换 SCMI CPU 驱动（`mojito_pwr`）

**背景**：DSDT 只有 8 个 `ACPI0007` CPU 设备、没有 `_CPC`/`_PSS`/PEP，
Windows `Kernel-Processor-Power` 性能状态为 None。Windows 11 设置里的
“最佳能效/平衡/最佳性能”只会写 PowerSchemes overlay，不会改变 CPU 频率。

**实现**：新增 [`repro/woa/power/`](../repro/woa/power/README.md)
`mojito_pwr.sys`（ARM64 WDM kernel service，MIT 改编自 nx789j-woa
`ui/power/nxclk/nxclk.c`）：
- 经 CPUCP SCMI performance protocol `0x13`（shmem `0x17B4E000`，
  doorbell `0x17830000+0x104`）控制两个 CPU cluster：domain 0 =
  cpu0–5（384–3532.8 MHz，16 级），domain 1 = cpu6–7（1017.6–4473.6 MHz，
  16 级）；启动时查询 SCMI 版本/域/等级并写入注册表诊断。
- 每 40 ms 读取每 CPU busy/idle，按 `busy * current * Headroom` 选最低
  SCMI 等级（schedutil 风格），`DownHoldMs=200` 抑制降频抖动；空闲回到
  384/1017 MHz；默认把温度上限交给 CPUCP/LMh 固件，`Eco=1` 时可用 TSENS
  做可选的 90 °C 软上限。
- 用 `PoRegisterPowerSettingCallback` 监听 personality/节能/AC-DC/EPP，并
  每秒读取 `ActiveOverlayAc/DcPowerScheme`，映射 Windows 电源模式：
  - 最佳能效 `961cc777-…`（或节能模式/Power Saver）→ `PowerMode=0`，
    `maxL0=10`（2.40 GHz）、`maxL1=9`（3.072 GHz）、`headroom=115`、`Eco=1`；
  - 平衡 → `PowerMode=1`，全范围、`headroom=125`；
  - 最佳性能（`ded574b5-…`、`3af9b8d9-…`、`e9a42b02-…`）→ `PowerMode=2`，
    `minL0=8`、`minL1=6`、全范围、`headroom=160`。
- `FollowPowerMode=1` 为默认；设为 0 可手动用 `Mode`/`MinLevel*`/
  `MaxLevel*` 等注册表项控制。**不需要改 UEFI/DSDT**（acpi219 保持不变）。
- 原生设置页入口：本机无 `_CPC`/PEP 时，Windows 安装的三个标准 overlay
  方案（`961cc777…`、`3af9b8d9…`、`ded574b5…`）下没有任何处理器设置键，
  `PowerGetOverlaySchemes` 返回 0，设置页隐藏 Power Mode。驱动在
  `DriverEntry` 幂等补齐
  `PowerSchemes\<overlay>\54533251-82be-4824-96c1-47b60b740d00\36687f9e-e3a5-4dbf-b1dc-15eb381c6863`
  （EPP 设置；缺失时才写，能效 100/100，高性能 0/0；不覆盖已有值、不改
  Balanced 方案），使 `PowerGetOverlaySchemes` 返回 3。

**实机验证（2026-12-21，acpi219）**：
- 服务 `mojito_pwr` 自动启动 Running；SCMI 查询：
  `ScmiVersion=0x00040000`、`ScmiDomains=2`、`Dom0SustKHz=3532800`、
  `Dom1SustKHz=4089600`、`Dom0InitLevel=8`、`Dom1InitLevel=0`、
  `LastStatus=0`、`SetErrors=0`。
- 用 `PowerSetActiveOverlayScheme`（Windows 设置使用的同一 API）切换模式，
  8 线程 CPU 负载下读取注册表：
  - 平衡：`PowerMode=1`、`Cur0=15/3532 MHz`、`Cur1=3/1689 MHz`；
  - 最佳能效：`PowerMode=0`、`Cur0=10/2400 MHz`、`Cur1=0/1017 MHz`；
  - 最佳性能：`PowerMode=2`、`Cur0=15/3532 MHz`、`Cur1=6/2438 MHz`；
  - 恢复平衡后空闲回落 `Cur0=0/384 MHz`、`Cur1=0/1017 MHz`；
    全程 `SetErrors=0`。
- 原生设置页实测（2026-12-21，更新驱动后）：`System → Power & battery →
  Power Mode` 出现 Plugged in / On battery 两行，选项为 Recommended /
  Better Performance / Best Performance；实点 Better Performance →
  `ActiveOverlayAc=3af9b8d9…`、`PowerMode=2`，Best Performance →
  `ded574b5…`、`PowerMode=2`，Recommended → 零 GUID、`PowerMode=1`；
  On battery 选择 Best Performance 写入 `ActiveOverlayDc=ded574b5…`；
  两行随后恢复 Recommended（`ActiveOverlayAc/Dc=0`、`PowerMode=1`）。
- 重启验证（2026-12-21 下午）：先删除三个 overlay 的 EPP 设置键使
  `PowerGetOverlaySchemes` 回到 0，再 `shutdown /r /f` 重启；服务自动
  `Running`/`Automatic`，驱动 `DriverEntry` 自动补回三个 overlay 设置，
  `PowerGetOverlaySchemes` 返回 `r=0 n=3`；SCMI 仍返回
  `ScmiVersion=0x00040000`、`ScmiDomains=2`、`Dom0SustKHz=3532800`、
  `Dom1SustKHz=4089600`、`Dom0InitLevel=8`、`Dom1InitLevel=0`、
  `LastStatus=0`、`SetErrors=0`；默认 `PowerMode=1`、`OverlayClass=1`、
  `ActiveOverlayAc/Dc=0`；重启后设置页仍显示 Power Mode 卡片；同启动
  UCSI/battery/touch 均正常。

**指纹**：`mojito_pwr.c`
`90416d2cda7494957e6013ebe1ab3c79d87d6e24f0534ebdb13623a71a974203`；
`loadcfg.c` `93f96d3b…`；作者机签名后 `mojito_pwr.sys` 23,576 B
`6079ab212570431f2f5d5032cd7e7fde78dff56f5553f1938afdf293539781ba`。
完整参数/诊断见 [`repro/woa/power/README.md`](../repro/woa/power/README.md)。
边界：未做电池供电拔线续航测试（仅验证 AC/DC overlay 写入）；未测深度
休眠/CPU hotplug；Windows 电源模式 UI 由系统提供（当前平台该版本显示
Recommended / Better Performance / Best Performance），驱动补齐其 overlay
校验数据并响应。

## 2026-12-21（下午）：acpi219 + Windows 原生 UCSI/PD 接管

**目标**：不再用自定义状态/工具拼 USB-C 电源管理，改由 Windows 自带
`UcmUcsiCx` / USB Connector Manager 栈通过标准 UCSI 处理 Type-C 连接状态、
PD 合约、PDO 和电源角色。

**实现**：
- UEFI DSDT 增加 `\_SB.UCSI`（`_HID "MJTUC001"`、`_UID 0`、`_STA 0x0F`）
  与子节点 `CON0`（`_ADR 0`、`_UPC` 指向 `UUPC`、`_PLD` 与 URS0/USB0/UFN0
  同 GroupToken `1`/GroupPosition `1`）；无新增产品补丁，仅更新
  `repro/uefi/mojitoProductPkg/AcpiTables/Dsdt.asl` 并重建 FD。
- `mojito_batt.sys` 升级 `0.4.0.0`：仍为 ADSP `pmic_glink` 通道唯一 owner，
  在同一 GLINK 线程中增加 UCSI owner `0x800B`（`0x11 READ_BUF`、
  `0x12 WRITE_BUF`、`0x13 NOTIFY`）的桥接，通过内核 callback
  `\Callback\MojitoUcsi` 向 `mojito_ucsi` 提供请求/响应/通知。
- 新驱动 `mojito_ucsi.sys` `0.1.2.0`：KMDF `UcmUcsiCx` PPM client，绑定
  `ACPI\MJTUC001`，Class=UCM，依赖 `UcmUcsiCx`；在每次 SEND 后轮询 CCI
  完成（PPM_RESET→ResetCompleted、ACK_CC_CI→AckComplete、其余→
  CommandComplete）并调用 `UcmUcsiPpmNotification`，ADSP 主动插拔通知走
  callback；诊断写入 `Services\mojito_ucsi\Parameters`（含 `CmdLog`）。

**实机验证（acpi219 + `mojito_batt` 0.4.0.0 + `mojito_ucsi` 0.1.2.0，PD/状态验证）**：
- `ACPI\MJTUC001\0` 为 UCM 类 `Mojito TB522FU USB-C (UCSI over ADSP)`、
  Status OK；`mojito_ucsi` Running、`Bridge=1`、`PpmStart=0`、`Fails=0`；
  `ACPI\MJTB0001\0` 电池 0.4.0.0 仍 OK、`Win32_Battery` 正常。
- `UcmUcsiCx` 完成标准初始化：`PPM_RESET` → `SET_NOTIFICATION_ENABLE` →
  `GET_CAPABILITY`（UCSI 1.3）→ `GET_CONNECTOR_CAPABILITY` →
  `GET_CONNECTOR_STATUS` → `ACK_CC_CI` → `SET_NOTIFICATION_ENABLE(0xDA05)`
  → `ACK_CC_CI`，全程无失败。
- 连接 PC（`MojitoLink` 设备模式）：`GET_CONNECTOR_STATUS` =
  `PowerOperationMode=1 (DefaultUsb)`、`ConnectStatus=1`、
  `PowerDirection=0 (Consumer)`、`PartnerType=1 (DFP)`。
- 插拔 PD 充电器（设备侧 CmdLog 实抓）：拔 PC 后 UCM 收到 ConnectorChange
  并重新查询；插 PD 后状态为 `PowerOperationMode=3 (PD)`、`ConnectStatus=1`、
  `PowerDirection=0 (Consumer)`、`PartnerType=1 (DFP)`；Windows 发出两条
  `GET_PDOS (0x10)`，读到 Source PDO `5V/3A、9V/3A、12V/3A、15V/3A` 及
  `20V/5A + PPS APDO`；随后 `SET_UOR (0x09)` 等角色命令正常 ACK，期间电量
  63%→64%；拔 PD、插回 PC 后恢复 DefaultUsb/DFP/Consumer，`MojitoLink`
  链路正常恢复。

**指纹**：FD（3,145,728 B）
`16cce94e2f30c25004d7d2118140d64910f439cad863ff20a39e7d05004d1357`；
合体 BOOT target=1（seq=219）
`2bfaa87af2854a0d63354a8c7bfab7af1ba3ba8ce044f2443508b65e32c80cfd`；
零请求页 `ba2390604f68c9e65357e3a54df293c009d8fc0e38ef20fe1154de1332db2d19`；
`Dsdt.asl` `f4f72903f7dcb5e5c01b455fe1f1ee305bcbf012fc25925e4f66b63ffc717069`；
写入前备份 acpi218 target=1/seq=218
`cf5fb6155e2cd7f32d2c789af68317e4182c14cc84191d8cd355ccf3a83ad91d`。
**2026-12-21 下午补充（`mojito_ucsi` 0.1.3.0，启动超时修复）**：重启/冷
启动时发现 `ACPI\MJTUC001` 会出现 `CM_PROB_FAILED_POST_START`：ADSP
pmic_glink PPM 完成 `PPM_RESET` 约需 0.5–1.3 s，超过 `UcmUcsiCx` 约 500 ms 的
命令超时（事件日志 `UCSI Command: PpmReset` / `Command Timeout`）。
0.1.3.0 在 `D0Entry` 调用 `UcmUcsiPpmStart` 前先经 bridge 发一条预热
`PPM_RESET` 并等待 `ResetCompleted`（10 ms 轮询，最多 5 s），随后类扩展
发出的首条 `PPM_RESET` 不再重复下发（`SkipReset=1`），直接用已完成的 CCI
发通知。重启验证：`ACPI\MJTUC001\0` Status OK、`WarmReset=1`、
`WarmReads=45`、`SkipReset=1`、`Sends=15`、`Notifies=39`、`Fails=0`，
启动后无 UCM 失败事件；`mojito_batt` 保持 0.4.0.0 不改，PD/UCSI 状态
处理逻辑不变（0.1.3.0 只补 D0Entry 预热 reset，UCM 初始化已复验；PD
热插拔逻辑不在本次改动内，沿用 0.1.2.0 验证结果）。
驱动源码/产物指纹见
[`repro/woa/usbc/README.md`](../repro/woa/usbc/README.md) 与
[`repro/woa/battery/README.md`](../repro/woa/battery/README.md)；
阶段文档
[`repro/uefi/stages/woa-acpi219-ucsi.md`](../repro/uefi/stages/woa-acpi219-ucsi.md)。
边界：USB-C host 角色切换（xHCI）、DP alt-mode、PPS 电压请求、Windows
UI 逐项视觉未测；`MojitoLink` 角色服务（`RoleSwitchMode=2`）继续保留。

## 2026-12-21（下午）：acpi218 —— GPU/ADSP 初始化移到 Windows PrepareBoot，修复 Fedora 启动

**现象**：从 SimpleInit 启动 Fedora 后，内核 log 滚动一段时间即黑屏，随后
重新走启动流程（自动重启）。Fedora 最后明确验证在 acpi180，此后 acpi181–217
的改动未回测 Fedora；ESP 原版 clean-room UKI 与 48 GiB root 分区均完好。

**根因（串口日志定位）**：用临时诊断 UKI（同一内核加 `console=ttyGS0
ignore_loglevel` 并启用 `CONFIG_U_SERIAL_CONSOLE=y`）抓到启动在约 3.7 秒处
突然中断，最后几行是：

```
remoteproc remoteproc0: powering up adsp
remoteproc remoteproc0: Booting fw image qcom/sm8750/lenovo/tb522fu/adsp.mdt, size 8604
```

acpi216 的 `MojitoAdspInit()` 在 UEFI 早期通过 PAS/PIL 认证 ADSP 后，
TZ 对 ADSP carveout（`0x9EE00000..0xA4400000`）开 XPU 保护；Fedora 主线
`qcom_q6v5_pas` 随后再次把 `adsp.mdt` 写入同一 carveout，触发保护/复位。
acpi208 的 `MojitoGpuInit()` 同样会提前认证 GPU ZAP 并写 GPU carveout，
Linux Adreno 驱动也会自行加载 ZAP，因此一并延后。

**修复**：产品树补丁
[`repro/uefi/patches/woa-win-firmware-prepareboot.patch`](../repro/uefi/patches/woa-win-firmware-prepareboot.patch)：
`PianoProductCore.c` 移除早期 `MojitoGpuInit()`/`MojitoAdspInit()` 调用；
`PianoUsbController.c` 在 `PianoUsbControllerServicePrepareBoot()` 已有的
Windows 路径分支（`IsWinPath || !IsLinuxPath`）首次执行两者（静态标志只执行
一次），Fedora/Linux 路径保持 carveout 原样让 Linux 自行加载。补丁位于
`woa-display-144.patch` 之后；`MojitoDisplayTimingInit()` 仍保持早期执行。

**实机验证**：
- Windows（刷入 acpi218 后）：`ACPI\HMRG0830\0` GPU OK，`qcom_gpu` Running，
  3840×2560@144（Current 144 / Min 30 / Max 144）；`ACPI\MJTB0001\0` 电池
  OK、`mojito_batt` Running、真实电量 63%；`mojito_touch`/`mojito_refresh`/
  `mojito_bl` 均 Running；
- Fedora（恢复原版 ESP UKI）：进入 KDE 桌面，`systemctl is-system-running`
  = `running`、无 failed unit，`remoteproc0 adsp running`，GMU firmware
  `v5.1.25`，msm 原生显示初始化，触控设备 `NVTCapacitiveTouchScreen` 存在，
  13 GiB 可用内存 + 8 GiB zram swap。

**指纹**：FD（3,145,728 B）
`c90216f9ba64eb95474b88711c56f305c3eb8a38f4faa025dac8a898083fb647`；
合体 BOOT target=1（seq=218）
`cf5fb6155e2cd7f32d2c789af68317e4182c14cc84191d8cd355ccf3a83ad91d`；
零请求页 `e647177558cc45356c507a4269c1110b5a722e2200fecbabc4f4ce18b90489ea`；
写入前备份 acpi217 target=1 / seq=217
`dd9b3adc98307686d5e3691303eabe88e0155c01d70d4fac3c6ed535de93eabe`。
完整复现见
[`repro/uefi/stages/woa-acpi218-firmware-prepareboot.md`](../repro/uefi/stages/woa-acpi218-firmware-prepareboot.md)。

## 2026-12-21：Windows 刷新率切换（独立工具可用；原生设置仍未修复）

**交付状态**：在 acpi217（UEFI/MDSS 144Hz 时序）之上新增 Windows 侧
多刷新率方案：

- `qcom_gpu.sys` 144v14 五模式补丁
  （[`repro/woa/gpu/patch_qcom_gpu_multimode.py`](../repro/woa/gpu/patch_qcom_gpu_multimode.py)）
  让 Windows 枚举 3840×2560@30/60/90/120/144；原厂驱动需自备，仓库只含
  补丁脚本与哈希；
- `mojito_refresh.sys`（[`repro/woa/refresh/`](../repro/woa/refresh/README.md)）
  直接重写 MDSS DSI0/1、INTF1/2 与 PHY PLL 寄存器，完成 30/60/90/120/144
  五档硬件时序切换；早期版本曾自动安装 qcom_gpu hook/skip，因 26300 登录
  DWM 栈溢出及原生设置未修复，当前已回退为 hookless（钩子代码保留默认关闭）；
- `Mojito Refresh.exe` 独立 Win32 小工具（桌面 + 用户启动目录）提供五个
  刷新率按钮和当前硬件刷新率显示；切换时 Windows 自身保持
  3840×2560@144 模式不变，触控与显示正常；作者机人工验证
  30/60/90/120/144 全部可用。

**原生设置状态（2026-12-22 夜仍为未修复缺陷）**：Windows“设置 → 显示 → 高级显示”的
原生刷新率切换仍会黑屏。选 120 Hz 后约 5–6 秒 qcom_gpu 走 legacy Blt Present
（Flags=0x1，源 segment 2 VA `0x280000000`、目标 segment 1 VA
`0x70000000`）并把 SSPP 切到内部帧缓冲（PA 随启动变化）；即使修正
Present 的 allocation-list 解析（私有字段已正确、resolver 成功、CPU copy
`0x1b78c` 实际执行 11 次），源 surface 的 CPU 映射采样仍全 0、目标帧缓冲
全黑，约 15 秒后 Windows 自动回滚到 144。尝试强制 GPU blit 会在内部
submit 轮询超时（`0xC00000B5`），并曾触发 `LiveKernelEvent 141` /
`dwm.exe` 崩溃，故已放弃该方向。2026-12-22 晚进一步用无钩子诊断驱动
做对照：原厂 `qcom_gpu` 自身也会让 Windows 报 120 而 MDSS 时序不变、
SSPP 切全黑，证明问题在 qcom_gpu/Windows 确认流程而非本驱动钩子；
原生设置切换属于未解决缺陷。工作区 `repro/woa/refresh/README.md` 第 6
节记录了现象、无钩子对照、已排除项与恢复注意。

**复现素材与构建指纹**：
- 驱动：`mojito_refresh.c`（`a0b91979…`）、`build.sh`；签名后
  `mojito_refresh.sys` 18,456 B `c1353038…`；
- UI：`mojito_rate_ui.c`（`72c87d17…`）、`build_ui.sh`；
  `Mojito Refresh.exe` 9,728 B `e85134ff…`；
- qcom_gpu 144v14：输入原厂 220,808 B `72112edd…` → 未签名输出
  220,808 B `7e43a24b…`；作者机签名后 220,696 B `ce0a6c08…`；
- 作者机当前安装验证：`mojito_refresh` 服务 Running、`qcom_gpu` 磁盘为
  已签名的 144v14 驱动、Windows 144 Hz、DWM 正常；所有诊断用内存钩子
  已清理，不留在系统。

## 2026-12-21（下午）：NT36536 触摸空闲卡顿修复

**现象与根因**：旧版 Windows 触摸驱动 `mojito_touch` 1.1.0.0（ufs28）
工作线程每 8 ms 无条件轮询 `EVENT_BUF`。实测空闲约 10 秒后 NT36536
开始返回 `0xFD`（或 `0xFE`）帧，驱动进入 WDT 恢复：GPIO161 复位 +
位操作 SPI 重下载 253,952 B 固件（每次约 9–10 秒）；之后约 10 秒再次
`FD`，形成约 20 秒周期，表现为触控卡住/等待后需要多点几次。连续触摸
58 秒期间不会进入该状态；关闭恢复后芯片停在 `FD/FE`，触控完全不响应。
单独修正报告长度（TB522FU 109 字节 → 总 SPI 110 字节）、
`reset_clear_len=7`/`crc_enable_len=3` 或去掉每帧 set-page，在持续
8 ms 轮询下仍会空闲进入 `FD/FE`；空闲完全不读 60 秒后第一次帧仍有效，
但随后连续读取 9 帧后进入 `FE`。结论：空闲时持续轮询 `EVENT_BUF`
会让固件进入 WDT 复位态。

**修复**：
- 按原厂/Linux 中断路径，配置 TLMM GPIO162 下降沿中断
  （`INTR_CFG=0x31B`，raw status/falling/APSS/enable；`INTR_STATUS`
  +0x0C bit0 置位后写 0 清除）；空闲时不发 SPI 读，只在中断置位时
  读取一帧。
- 读帧按 TB522FU 变体：`report_len=109`（`BbXfer` 总 110 字节，
  `point_data[1..108]=rx[2..109]`），循环前仅 `NvtSetPage(EVENT_BUF)`
  一次；固件启动命令长度改为 `clear[7]`、`crc[3]`。
- WDT 恢复保留并完善：首次连续 >10 帧 `FD/FE` 即触发（不再被初始
  帧计数阈值延迟）；恢复前向 VHF 提交松手报告，恢复后重设 page 并
  清除 GPIO162 中断状态。

**实机验证（Windows 11 Pro 26200 ARM64，acpi217 + qcom_gpu 144v14）**：
- 部署 `oem29.inf`（DriverVer `12/21/2026,1.2.0.0`，签名后
  `mojito_touch.sys` 294,936 B `ed444dac…`）后，空闲约 2 分钟计数
  完全不变（`FrameCount=832/FrameOk=832/FrameBad=0/FwRecoveryCount=0`），
  空闲后首次触摸正常；连续触摸
  `FrameCount=1280/FrameOk=1280/FrameBad=0/TouchFrames=1273/VhfReports=1278/FwRecoveryCount=0`，
  松手后中断/帧计数停止，无粘键。
- 重启 Windows 后仍绑定 `oem29.inf / 1.2.0.0`，设备
  `ACPI\MJT3653\0` OK，显示保持 144Hz，`Mojito Refresh` 服务 Running。
  重启后早期使用中记录到 1 次恢复事件（`FrameBad=10`/`FwRecoveryCount=1`），
  用户确认当时触控正常；随后空闲 3 分钟计数稳定，空闲后首次触摸正常
  （`TouchFrames` 1226→1544、`FrameOk` 1270→1590，`FrameBad`/
  `FwRecoveryCount` 未增加）。旧的测试 oem 包已清理，测试证书
  私钥已从设备 `LocalMachine\My` 移除。
- 复现与源码指纹见
  [`repro/woa/touch-hid/README.md`](../repro/woa/touch-hid/README.md)
  与 `repro/woa/touch-hid/src/mojito_touch.c`（`792b473e…`）、
  `mojito_touch.inf`（`fdbcb595…`）。

## 历史快照（2026-12-25：acpi221 + Windows 11 Pro 26300 UBR 10253 / Fedora 45；已过时，当前见 2026-12-31 与 status.md）

> **最新（2026-12-25）**：官方 26300 ISO cleanroom 的 Windows 11 专业版
> 26300（UFS 21 号分区，UBR 10253，acpi221）所有目标 PnP 设备 OK；驱动栈为
> `mojito_batt` 0.9.0.8（电池类沿用 0.8.7.0 修复，新增 GLINK IPCRTR/FastRPC
> 传感器传输）、`mojito_sensors` 1.0.0.6 VHF HID 传感器驱动（环境光/陀螺仪/
> 加速度计 + Simple Device Orientation，WinRT 实测读数正常）、`mojito_touch`
> 1.3.15.0（ContactCount/ScanTime 修复，用户实测触摸正常；120Hz 手写笔可用、
> 144Hz 不支持、90/60/30 暂不跟进）、`mojito_cam` 1.0.0.3 +
> `mojito_cam_front` 1.0.6.0（前后摄预览/拍照）、`mojito_audio` 1.1.0.6、
> `mojito_ucsi` 0.1.3.0、`mojito_pwr`、`mojito_bl`、`mojito_refresh` hookless、
> `qcom_gpu` 144v14、`qcom_wlan`/`qcom_smmu`、`nxbt`；Wi‑Fi 可用但 `qcom_wlan`
> 偶发掉线（NCSI Bad L3→WLAN AutoConfig→重连失败 RSSI 255，已加抑制标志与
> `MojitoWiFiWatch` 取证，长期稳定性待验证；开源 `qcom_wlan`
> 26.12.19.24 已修复双频 RadioCap、固定 1 ms RX 轮询、ADDBA/A‑MPDU（含主路由 ADDBA Extension EID 159）、HE160 中心频率与 LDPC RX；26.12.19.19 已修复双频 RadioCap、固定 1 ms RX 轮询与 ADDBA/A‑MPDU
> （手机热点单流 135 Mbps/4 流 346.6 Mbps），2026-12-28 已合并 main，详见
> [`repro/woa/wcn/qcom-wlan/README.md`](../repro/woa/wcn/qcom-wlan/README.md)）；
> 自包含 WinUI 3 `Mojito 控制中心`
> 提供充电阈值、30/60/90/120/144 刷新率与 USB 手动角色（旧独立
> `Mojito Refresh.exe`/充电阈值 UI 已淘汰），Windows 原生设置切换仍黑屏回滚
> （待完善）；相机视频录制、Windows 电源键/睡眠、蓝牙键鼠配对、ADS610X0 ToF
> 未完成；cleanroom 未复测音频出声。详见 [项目状态](status.md) 与
> [cleanroom 26300](../repro/woa/cleanroom-26300/README.md)。

**以下为 2026-12-22 凌晨阶段总结（历史版本/细节，保留作过程记录）**

**已完成里程碑**

- **Windows 音频（扬声器 + 麦克风，2026-12-22，已验证）：`mojito_audio` 1.1.0.6 + `mojito_batt` 0.7.2.0**：
  纯 WDM PortCls WaveRT 扬声器端点经 ADSP AudioReach + Secondary TDM +
  6× AW88461 播放 48 kHz/16-bit stereo；`SetWritePacket` 包边界队列修复
  电流声；默认端点 `Speakers (Mojito TB522FU Speakers (AW88461))` 可用，
  音量键/滑块可调，最大音量可接受。WCD9390 SoundWire 麦克风采集端点
  `Microphone Array (Mojito TB522FU Speakers (AW88461))` 已打通：WASAPI
  共享捕获与 WinRT AAC 录音正常，扬声器 440 Hz + 采集并行正常；初始化
  偶发静音由驱动活性检查+重试规避。1.1.0.6 修复音量/静音实际作用于 PCM
  （按拓扑 dB 软件缩放），0.7.2.0 修复开机重放残留 `GprTxData` 导致图 0x4010
  duplicate/重启无声；重启后 50% 音量与 mute 均经 440 Hz+麦克风回采验证。
  详见
  [`repro/woa/audio/README.md`](../repro/woa/audio/README.md)、
  [`repro/woa/battery/README.md`](../repro/woa/battery/README.md)。
- **Windows 相机（2026-12-21 深夜，预览/拍照已验证）：`mojito_cam` 1.0.0.3**：
  OV02B10 → CSIPHY5/CSID0/VFE0 单 capture pin AVStream，输出 NV12
  1600×1200（驱动内 180° 旋转）；Windows Camera 应用实时预览与拍照正常，
  用户确认方向；视频录制仍受 Media Foundation 视频编码/D3D 类型管线限制
  （`MF_E_UNSUPPORTED_D3D_TYPE`/0 字节 mp4，非麦克风问题）。详见
  [`repro/woa/camera-win/README.md`](../repro/woa/camera-win/README.md)。
- **Windows 电池遥测与充电阈值（2026-12-22，已验证）：`mojito_batt` 0.8.5.0**：
  PD 快充 51%→100% 基线约 43.8 分钟、满充后稳定保持；移除负电流误判后
  PD 快充遥测 `Charging=True`、约 32–37 W；用户阈值（当前 80/75）经 ADSP
  `0x48` 回读 + `BAT_PROP_SET(0x31)` 属性 10 `BATT_CHG_CTRL_LIM`=0 物理停充
  （12.4 A 恢复），0.8.4 完整停充/恢复周期与 0.8.5 最终绑定均实测通过；
  桌面 `充电阈值` UI（`repro/woa/battery/charge-limit/`）已安装。详见
  [`repro/woa/battery/README.md`](../repro/woa/battery/README.md) §3.4。
- **Windows 电源模式切换（2026-12-21 下午，已验证）：`mojito_pwr` SCMI CPU 驱动**：
  监听 Windows 11 Power mode overlay，经 CPUCP SCMI protocol 0x13 控制
  cpu0–5/cpu6–7 两个 cluster；平衡 3532 MHz、能效上限 2400 MHz、性能至少
  2438 MHz、空闲回落 384/1017 MHz，`SetErrors=0`；驱动启动时自动补齐三个
  overlay 的 EPP 设置，Windows 原生 `System → Power & battery → Power Mode`
  卡片可见并可实点切换（Recommended / Better Performance / Best Performance，
  AC/DC 两行），重启保持；不改 UEFI。详见
  [`repro/woa/power/README.md`](../repro/woa/power/README.md)。
- **acpi219（在 acpi221 中沿用，已验证）：ACPI UCSI 设备 + Windows 原生 UCSI/PD 栈接管**：
  DSDT 新增 `\_SB.UCSI`（`_HID MJTUC001`）+ `CON0`；Windows `mojito_batt`
  0.4.0.0（UCSI owner 0x800B bridge）与 `mojito_ucsi` 0.1.3.0（`UcmUcsiCx`
  PPM client，含 D0Entry 预热 PPM_RESET）让原生栈识别 DefaultUsb/PD、读取
  Source PDO 并处理插拔；
  指纹见上方 acpi219 小节与
  [`repro/uefi/stages/woa-acpi219-ucsi.md`](../repro/uefi/stages/woa-acpi219-ucsi.md)。
- **acpi218（在 acpi219 中沿用，已验证）：GPU/ADSP 初始化改为 Windows PrepareBoot，修复 Fedora 启动**：
  `MojitoGpuInit()`/`MojitoAdspInit()` 从早期 ProductCore 移到
  `PianoUsbControllerServicePrepareBoot()` 的 Windows 路径；Fedora/Linux
  路径不再提前认证 ADSP/GPU carveout。Windows GPU/电池/144Hz 保持，Fedora
  恢复进入 KDE 桌面。指纹见上方 acpi218 小节与
  [`repro/uefi/stages/woa-acpi218-firmware-prepareboot.md`](../repro/uefi/stages/woa-acpi218-firmware-prepareboot.md)。
- **acpi217（在 acpi218 中沿用，已验证）：UEFI 144Hz 显示时序 + Windows 固定 3840×2560@144**：
- UEFI 新增 `MojitoDisplayTiming.c/.h`（`woa-display-144.patch` 接入
  ProductCore，并在 `MemoryMapLib.c` 映射 MDSS `0xAE00000/0xA0000`）：
  先停 DPU INTF1/2 timing engine，写 DSI0/1 与 INTF1/2 的 144Hz
  DSC 时序（htotal 4048/2=2024→compressed 616、vtotal 2640），再改
  PHY0 PLL0 分数 `0x2ab07→0x2b8d5`（VCO 1,024,531,200Hz，状态 `0x51`
  锁定），硬件实测 INTF1 288 帧/2s = 144.00Hz；Dsi/DPU 详细寄存器表见
  [`repro/uefi/stages/woa-acpi217-display-144.md`](../repro/uefi/stages/woa-acpi217-display-144.md)；
- Windows 侧对原厂 Erhai 26.12.4.137 `qcom_gpu.sys` 应用 144v8 补丁
  （[`repro/woa/gpu/patch_qcom_gpu_144.py`](../repro/woa/gpu/patch_qcom_gpu_144.py)）：
  刷新率表 `.rdata 0x140031858` 首项 120→144、StartDevice 内部
  `ctx+0x924` 与 setter 白名单/兜底分支放行 144、像素时钟去掉 10kHz
  取整（1,456,358,400 / 10,113,600 = 144.0000Hz）；就地替换旧
  DriverStore 的 `qcom_gpu.sys`（pending rename，重启两次）后：
  `Win32_VideoController` Current/Min/MaxRefreshRate=144，活动会话
  `EnumDisplaySettings` 唯一模式 `3840x2560@144 bpp=32`，重启后保持；
- 亮度同步：不要用 `\Device\ErhaiBacklight` IOCTL 直接写背光（会绕过
  Windows 亮度缓存，滑块约 25% 而实际约 75%）；改用 WMI
  `WmiMonitorBrightnessMethods.WmiSetBrightness(0, 75)`（实测
  `WmiMonitorBrightness.CurrentBrightness=75`、`mojito_bl Status.Code=2567`），
  或滑一下滑块同步；
- 指纹：FD `ecd0dc9c363c135699281d14baa2822f7dfe4afc63de9bb35aa9452bed8b9fc6`；
  合体 target=1 `dd9b3adc98307686d5e3691303eabe88e0155c01d70d4fac3c6ed535de93eabe`
  （seq=217）/ zero `c46d3fae8a49bfa474a5d19931d3be0c48403452b406e455c2f78797b43a56a6`；
  `qcom_gpu.sys` 144v8 签名后 220,688 B `f289fbf4…`；详见
  [`repro/uefi/stages/woa-acpi217-display-144.md`](../repro/uefi/stages/woa-acpi217-display-144.md)
  与 [`repro/woa/gpu/README.md`](../repro/woa/gpu/README.md)。
- **acpi216（历史，已验证）：标准 UEFI PAS/PIL 启动 ADSP + Windows 真实电池**：
- `MojitoAdspInit.c/.h` 从 ESP `\fw\adsp\` 读取本机原厂 Lenovo 076 ADSP
  固件（68 文件：`adsp.mdt` 8,604 B、`adsp_dtb.mdt` 4,044 B、58 个
  `adsp.b*` + 3 个 `adsp_dtb.b*` + 5 个 jsn），先加载 `adsp_dtb.mdt`
  （PAS `0x24`，carveout `0x9ED80000/0x80000`，MemSize `0x28000`），
  再加载 `adsp.mdt` + 56 个数据段（PAS `1`，carveout
  `0x9EE00000/0x5600000`，MemSize `0x5600000`）；`PAS_INIT_IMAGE(0x82)`
  → `PAS_MEM_SETUP(0x03)` → `PAS_AUTH_AND_RESET(0x01)`；
- TZ 对约 29 MB ADSP 鉴权会多次返回 `a0=1`，重试上限提高到 **100000**
  并保留 x6 token（`ARM_SMCCC_QUIRK_QCOM_A6`）；主 ADSP 基址固定
  `0x9EE00000`（改 `0x89E00000` 时 `PAS_MEM_SETUP` 返回
  `a0=0xffffffffffffffff,a1=3`）；metadata 页用 `EfiReservedMemoryType`
  不释放；acpi216 默认始终完整加载/认证，不读任何 ESP config/marker；
- `MojitoAdspDiag`（GUID `{7A6B2C41-9E1D-4B7A-8C3E-5D2AF164908B}`，312 B）
  实测 `Stage=5 / Flags=0x1ffe / Status=0 / RawSmcUsed=1`，DTB/Main 的
  `ScmStatus/TzResult/RawA0` 全 0（`LoadedFiles=1` 与 `56`）；
- 红屏根因：ADSP carveout `0x9EE00000..0xA4400000` 与
  `Display_Demura`/SimpleInit 日志环 `0xA3500000` 重叠，认证后 TZ 开
  XPU 保护导致 `FAR A3500000 / ESR 96000010`；`RamOnlySerialPortLib/RamLog.c`
  与 `PianoDwc3Device` 基址改为 `0xA8200000`，SimpleInit 重建为
  26,828,800 B `594ca7f1…`，APP payload 26,828,864 B `3cfb23b6…`；
- Windows：DSDT `BAT0`（`_HID="MJTB0001"`）绑定自写 Battery-class
  miniport `mojito_batt` 0.3.0.0（`ACPI\MJTB0001`，SMEM GLINK
  `PMIC_RTR_ADSP_APPS`/battmgr owner `0x800A`，opcode `0x30/0x32`）：
  `Win32_Battery` 正常、root\wmi `BatteryStatus` `Charging=True/
  PowerOnline=True/Voltage≈3713mV/RemainingCapacity≈17.8Wh`、
  `GetSystemPowerStatus AC=1 Flag=8 LifePct=37`；`qcom_gpu`/`mojito_bl`
  同时运行；删除 ESP `base.txt` 后连续重启 3 次保持；
- 冻结根因：`BatteryClassIoctl` 返回 `STATUS_NOT_SUPPORTED` 的 IOCTL
  （如 `0x294050`）被旧驱动转发给 ACPI PDO 导致设备栈硬挂起；改为在
  `Ioctl` 本地完成 IRP 后稳定；
- 指纹：FD `890f547fa629423f97d0f37ee0ca44bb0b4ab3e4dc40ecc0c9c5c0a02d3a7fca`；
  合体 target=1 `a0cf4d894dce522ecf2ab0b33e63bba108656e2a15fb745bc2512970944aa7cc`
  （seq=216）/ zero `6013966240bf5ef31236f13a822e46f67a837f80c150756bf0963bb3072b46e1`；
  `mojito_batt.sys` 23,576 B `c6b7c052…`；详见
  [`repro/uefi/stages/woa-acpi216-adsp-battery.md`](../repro/uefi/stages/woa-acpi216-adsp-battery.md)
  与 [`repro/woa/battery/README.md`](../repro/woa/battery/README.md)。
- **acpi208（历史）：UEFI 标准 PAS/PIL ZAP 认证加载 + GPU0 动态 SSDT**：
- `GPU0` 从 DSDT 移到 `MojitoGpuSsdt`；`MojitoGpuInit.c` 读取 ESP 上的
  本机原厂 `\fw\gen80000_zap.mbn`（sha256
  `80eeed4d09cb1e22b6b1532da161e3b50079338ca2f28ee7fb01a6bf6a7bf8f0`，
  从本机 076 固件 vendor 提取），按 Qualcomm ELF32 MDT 组装 metadata，
  依次调用 GPU PAS ID 13 的 `PAS_INIT_IMAGE`（`0x02000201/0x82`）→
  `PAS_MEM_SETUP`（`0x02000202/0x03`）→ `PAS_AUTH_AND_RESET`
  （`0x02000205/0x01`），并处理 TZ 的 `a0=1` 正返回重试 + x6 token
  （`ARM_SMCCC_QUIRK_QCOM_A6`）；metadata 页用 `EfiReservedMemoryType`
  保留不回收（TZ 会做 XPU 保护）；
- 只有 `AUTH_AND_RESET` 成功后 UEFI 才动态安装 `GPU0` SSDT；`MojitoGpuDiag`
  UEFI 变量（GUID `{5B7E3C91-2D4A-4F18-9C63-1A8E4DF270B5}`，224 B）实测
  `Stage=10 / Flags=0x3fe / RawSmcUsed=1 / AcpiInstalled=1`，三次 SMC
  `a0/a1` 全 0；Foundation 增加 `ShmBridgeDxeLA`+`ScmDxeCompat`（20 个原生
  模块）；`ScmDxeCompat` 在本机最小环境初始化返回 `EFI_DEVICE_ERROR`，
  故 `MojitoGpuInit` 走同一 ABI 的直连 SIP SMC 后备；
- Windows：`ACPI\HMRG0830\0` OK/Present、`qcom_gpu` Running、WDDM 3.1、
  3840×2560@119 Hz、D3D11 硬件 FL `11_0`；`mojito_bl` 亮度 30%/75% 正常；
  普通重启再次进入 UEFI 仍 Stage 10、GPU OK。
- 指纹：FD `f5f4623978754a3eb9e9e02ebadddfca81057c68460070e103a96fb695bb50ee`；
  合体 target=1 `f955c0c5566eb87b733d9bf5dd7d24b4b50dff723eeef36bd8349170ea0bb1a9`
  （seq=208）/ zero `2134971fd97fd71b811149e26897147f420a262973f89eb85387b11d293a5ab6`;
  详见 [`repro/uefi/stages/woa-acpi208-gpu-zap.md`](../repro/uefi/stages/woa-acpi208-gpu-zap.md)、
  [`repro/woa/gpu/README.md`](../repro/woa/gpu/README.md)、
  [`repro/woa/backlight/README.md`](../repro/woa/backlight/README.md)。
  ZAP 二进制与 Erhai 驱动/UMD 不随仓库分发。
- **acpi202（历史）：Adreno 830 GPU + 显示/背光首次打通**：静态 DSDT
  `GPU0`（`_HID="HMRG0830"`）+ Erhai `qcom_gpu` 26.12.4.137，未使用 UEFI
  ZAP/PIL；指纹 FD `25b248d5…` / target1 `e6ad880c…`（seq=202）/ zero
  `52dae671…`，详见 [`repro/uefi/stages/woa-acpi202-gpu-display.md`](../repro/uefi/stages/woa-acpi202-gpu-display.md)。
- **acpi191–acpi201（历史里程碑，已验证）：WCN7861 Wi‑Fi + 蓝牙打通**：
- acpi191 DSDT 增加 `BTHU`（`HMRB7861`，QUP2 SE6/UART14 `0x00898000/0x4000`，
  GSI `0x1ED`）并安装 `nxbt` 总线驱动；acpi192 增加 `MMU0`（`HMRI8750`，
  `0x15000000/0x100000`，GSI `0x61`）并开始 PCIe0 初始化迭代。
- acpi192–acpi201 完成 `MojitoPcieInit` 十阶段：AOSS QMP WLAN PDC、8 路
  Peach v2 PMIC rail（RPMh/CmdDb vote）、TLMM GPIO、GDSC/时钟、复位、
  SM8750 QMP Gen3x2 PHY、PARF/DBI/iATU、BDF→SID 表、PERST/LTSSM L0、
  EP `17cb:110e` 探测与 BAR0 `0x40400000`、动态 SSDT `WCN0`（PARF/DBI/
  CFG0/BAR0 四窗口）。acpi201 修复 DBI MSI target（`DBI+0x820=0x40100000`、
  `+0x824=0`）并跳过 UEFI APPS SMMU 预占（留给 Windows `qcom_smmu`），
  `qcom_wlan` 启动成功；主 Wi‑Fi 适配器 `Up/Connected`。
- 蓝牙：`nxbt`（改编自 `nx789j-woa` MIT 源，允许 BT_EN 初始 `0x00`）在
  `Baud=0`（115200）下完成 `bt-version → bt-rampatch → transport`
  （`PatchSegs=0x413`、`NvmSegs=0x3b`、`ChildD0=1`、`EvtDelivered≥0x33`），
  Windows 枚举 `Bluetooth Radio` 与 LE/BTHBRB/RFCOMM/PAN，协议栈服务运行。
  `Baud=0x11` 高速切换、蓝牙键鼠配对未验证。
- 指纹：acpi201 FD `dbfc3dd1fdbefc56943bcf091fcd34f66d277b61aacedaea1a51f52a735451c3`；
  合体 BOOT target=1 `26a2205240bdaf794a003b8e4112b6ca9c9f16c9cd99651710745520d1ea05d2`
  （seq=201）/ zero `7e9cf1d7ae563943014e4793be0175a792d583627bbccd4a2e12301ee487cbd1`。
  完整步骤/迭代表/排错见
  [`repro/uefi/stages/woa-acpi191-201-wcn-pcie.md`](../repro/uefi/stages/woa-acpi191-201-wcn-pcie.md)
  与 [`repro/woa/wcn/README.md`](../repro/woa/wcn/README.md)。
- **acpi175**：WinPE 完整启动到 Windows Setup 语言/时区/键盘选择界面
  （[`repro/uefi/stages/woa-acpi175-winpe-setup.md`](../repro/uefi/stages/woa-acpi175-winpe-setup.md)）。
- **WinPE Setup 触屏**：NT36536E WDM 驱动 + 固件重下载/WDT 恢复 +
  IOCTL→用户态 `SendInput` relay，Setup 语言界面可触屏点击
  （[`repro/woa/touch-winpe/README.md`](../repro/woa/touch-winpe/README.md)）。
- **acpi177 / acpi178**：DSDT 增加 ACPI `UFS0`（`_HID="MJT8750"`），
  `PianoOwnedSmmu` 在 EBS 把 UFS stream 0x60 的 CB 切成 S1-off identity；
  配合 ufs18 passive initialization 修复，UFS Storport 驱动完整初始化
  （[`repro/uefi/stages/woa-acpi178-smmu-identity.md`](../repro/uefi/stages/woa-acpi178-smmu-identity.md)）。
- **ufs19–ufs21：UFS 磁盘全链路打通**：`\\.\PhysicalDrive0` 在线可读写
  （`GetLastError=0`、`IOCTL_DISK_IS_WRITABLE` 成功、`READ` 8 KiB 读到
  `EFI PART`、`IOCTL_DISK_GET_DRIVE_LAYOUT_EX` GPT 18 分区）；`diskpart`
  显示 `Disk 0 Online 472 GB 952 MB`、`LENOVO MOJITO UFS WIN SCSI Disk
  Device`、`Type : UFS`；Windows Setup `GatherDiskInfo` 完整识别 Disk 0
  （UFS / GPT / 507,376,566,272 B / 4Kn / 18 分区 / 20 region）。详见
  [`repro/woa/ufs-winpe/README.md`](../repro/woa/ufs-winpe/README.md)。

- **acpi179（历史过渡）：修复 WOA 固件下 Fedora 触摸失效**：UEFI ProductCore
  的触摸服务在 SimpleInit 直接启动 EFI/UKI 时未被 retire，留下 GPI
  instance 1 的 ch0/ch1/event allocated，Linux `gpi` EV ALLOCATE 超时 →
  SPI 无 DMA → `nt36536` 无法识别；acpi179 禁用 UEFI 触摸启动（GPI 保持
  干净），Fedora 触摸恢复正常，但副作用是 UEFI 菜单无触摸。详见
  [`repro/uefi/stages/woa-acpi179-touch-gpi-handoff.md`](../repro/uefi/stages/woa-acpi179-touch-gpi-handoff.md)。
- **acpi180（已验证）：恢复 UEFI 触摸并在 EBS 清理 GPI**：在 acpi178
  基础上保留 `PianoTouchStart`，并在触摸服务注册 ExitBootServices 通知
  （`TouchExitFence`）；EBS 时以纯 MMIO 停止/重置/释放 GPI instance 1 的
  ch0/ch1/event 并恢复 SE/GPI 寄存器（不调用 boot services、不释放 DMA/
  SMMU，留给 OS）。实测 UEFI SimpleInit 菜单触摸正常，启动 Fedora 后触摸
  也正常。详见
  [`repro/uefi/stages/woa-acpi180-touch-ebs-release.md`](../repro/uefi/stages/woa-acpi180-touch-ebs-release.md)。
- **acpi187–acpi190（历史阶段，已验证）：USB 设备模式 PC 直连 + 管理员离线修复**：
  acpi187 给 SimpleInit 增加 `PrepareBoot` 运行钩子（runtime rev5），在
  `LoadImage` OS EFI 前调用 ProductCore `PianoUsbControllerServicePrepareBoot`，
  并在 DSDT `USB0`/`PNP0D10` 上完成 DWC3 host 交接（Windows Code 43 消失；
  后续按用户优先级转向 UFN）。acpi189 把 DSDT 改为 `UUPC` + `URS0`
  （`QCOM0C8B`/`PNP0CA1`/`QCOMFFE1`）及 `USB0`/`UFN0` 双角色子设备，
  Windows `urssynopsys` 绑定；`MojitoLink` 服务设 `RoleSwitchMode=2`、
  打开 `GenericUsbFn`，但因 UEFI 提前 `RoleStopDevice` 恢复 DWC3 寄存器导致
  `TRANSFER_OUT` 返回 error 170。**acpi190 改为保留 UEFI DWC3 device 状态
  到 EBS（先 fence DWC3 再切 USB0 SMMU identity）**，实机枚举
  `1209:8752 Generic mojito Windows link`，Host 端 `ping`/`exec`（SYSTEM）
  与分块 `read`/`write` 均验证通过。维护 helper 离线修 SAM（Alias C +
  Members 映射）使 `mojito` 成为管理员（用户确认），并安装 link 服务、
  采集诊断日志。详见
  [`repro/uefi/stages/woa-acpi187-190-usb-link.md`](../repro/uefi/stages/woa-acpi187-190-usb-link.md)
  与 [`repro/woa/link/README.md`](../repro/woa/link/README.md)。
- **acpi183（历史阶段，已验证）：实体按键 HID + 非破坏性维护型 WinPE helper**：
  DSDT 增加 `KEY0`（`_HID="MJT4B59"`；ACPI EISA HID 后缀必须全十六进制，
  故不是 `MJTKEY1`）；`mojito_keys` 为 KMDF 1.33 + VHF 驱动，只读 SPMI
  arbiter v7 observer 读取 PMK8550 PON（PPID 0x013，RT_STS 0x1310）与
  PM8550 GPIO6（PPID 0x18D，STATUS 0x8D10），20 ms 去抖轮询并向 VHF 提交
  System Control/Consumer 报告；音量加/减键实机有响应（当前无音频驱动/
  端点，音量滑块不随动、系统静音），电源键默认不上报（`PowerEnable=0`，
  避免未验证的睡眠）。维护型 helper（`MJT_MAINT=1`）只给已安装 Windows
  离线复制/`dism /Add-Driver` 驱动、确认证书、重建 BCD 与
  `TreatAsSystem=1`（不格式化/不重装 21 号分区），重建 WinPE WIM/ESP，
  回读校验后重启。详见
  [`repro/uefi/stages/woa-acpi183-keys-hid.md`](../repro/uefi/stages/woa-acpi183-keys-hid.md)
  与 [`repro/woa/keys-hid/README.md`](../repro/woa/keys-hid/README.md)。
- **acpi182（已验证）：ACPI 触摸节点 + KMDF/VHF HID 驱动 + ufs28
  到 Windows 桌面**：DSDT 增加 `TCH0`（`_HID="MJT3653"`，`_CRS` 声明
  TLMM 0xF130000/0x4000 与 0xF1A1000/0x2000）；`mojito_touch` 改为
  KMDF 1.33 PnP 函数驱动 + VHF HID digitizer（`ACPI\MJT3653`，INF
  `LowerFilters="vhf"`，10 指触摸报告，启动时复位/下载固件，不再写
  framebuffer 调试标记）；ufs28 helper 干净重装 21 号分区时预注入触摸驱动
  与测试证书，改用非空密码本地账户 `mojito`（密码 `mojito`）+ AutoLogon
  + 去掉弃用 `SkipMachineOOBE/SkipUserOOBE` 的 unattend，并写
  `SetupComplete.cmd` 二次 `pnputil /add-driver /install`。实机进入
  Windows 11 桌面，多点触控 HID 可用（用户确认）。详见
  [`repro/uefi/stages/woa-acpi182-touch-hid.md`](../repro/uefi/stages/woa-acpi182-touch-hid.md)
  与 [`repro/woa/touch-hid/README.md`](../repro/woa/touch-hid/README.md)。
- **acpi181（历史，已验证）：修复 Windows 分区导致的 Android SPSS 崩溃**：
  19 `win_install` / 21 `Windows` 同为 Microsoft Basic Data，与原厂 UEFI
  `SPSSDxe`/`PILDxe` 的唯一分区查找冲突 → SPSS 预加载失败 → Android 内核
  `qcom_spss auth_and_reset` panic。修复：两分区 GPT 属性置 BIT1
  （`tools/mojito_gpt_hide_windows.py`）+ 产品 `PartitionDxe` 忽略
  OsSpecific/BIT1 跳过（`repro/uefi/patches/woa-partitiond-bit1-expose.patch`）。
  实机验证 Android `sys.boot_completed=1`、Windows 仍到登录界面。详见
  [`repro/uefi/stages/woa-android-spss-gpt-bit1.md`](../repro/uefi/stages/woa-android-spss-gpt-bit1.md)。
- **安装空间已划出**：Fedora btrfs root 在线缩到 48 GiB，GPT `sunuefi_root`
  从 128 GiB 缩到 48 GiB（主/备分区表 CRC 校验通过），在 `sunuefi_root`
  与 `sunuefi_esp` 之间留出 **80.0 GiB** 未分配空间；Android `userdata`
  未动。
- **Windows 11 Pro 26200 ARM64 离线安装成功（ufs22–ufs27，2026-12-16 下午）**：
  Setup 图形安装器磁盘页不列出该盘且 ESP 缺 `install.esd`，改用 WinPE 内
  `diskpart + dism /Apply-Image + bcdboot` 离线安装；80 GiB 空区划为
  19 号 `win_install`（3 GiB NTFS，放 install.esd）、20 号 MSR（16 MiB）、
  21 号 `Windows`（76.98 GiB NTFS），复用现有 18 号 `sunuefi_esp`。
  ufs27 完成干净 DISM 应用、UFS 驱动/证书/unattend 注入、BCD 新建并写
  `Description\TreatAsSystem=1`；实机启动到 **Windows 11 登录界面**
  （`Other user`），UFS 驱动与显示工作。详见
  [`repro/uefi/stages/woa-windows-offline-install.md`](../repro/uefi/stages/woa-windows-offline-install.md)。

**阶段总结（2026-12-21 下午，历史：acpi219 + 固定 144Hz + WCN7861 + Adreno 830/背光 + 真实电池 + 原生 UCSI/PD + 电源模式 SCMI）：桌面、触屏、音量键、GPU/显示 144Hz、亮度、PC 直连、Wi‑Fi、蓝牙、电池/充电状态、Windows 原生 USB-C/PD 栈与三档电源模式可用；Fedora 启动恢复正常。该阶段验证环境为 Windows 11 Pro 26200，2026-12-22 已由官方 26300 cleanroom 取代，当前状态见 [status.md](status.md)**

- Windows 11 Pro 26200 ARM64 已安装在 UFS 21 号分区，经 `合体 BOOT（seq=219,
  target=1）→ UEFI acpi219 → SimpleInit → Windows Boot Manager` 启动，
  本地账户 `mojito`（密码 `mojito`），已离线修复为 Administrators 组成员；
- acpi182 DSDT `TCH0`（`MJT3653`）+ ufs28 注入 KMDF/VHF `mojito_touch`：
  多点触控 HID 可用；acpi183 `KEY0`（`MJT4B59`）+ `mojito_keys`：
  音量加/减键有响应；当前无音频驱动/音频端点，音量滑块不随动；电源键
  默认不上报（`PowerEnable=0`）；
- **acpi190 `URS0`/`UFN0` + `MojitoLink`**：Windows 以 USB 设备模式
  `1209:8752 Generic mojito Windows link` 枚举，宿主机通过
  `repro/woa/link/src/mojitolink.py` 获得 SYSTEM shell 与分块文件读写
  （`ping`/`exec`/`read`/`write` 实机验证；139,500 B 写入回读一致）；
- 维护型 WinPE helper 增加离线 SAM 管理员修复、link 服务/USBFN 配置与
  日志诊断采集，后续驱动迭代不重装 Windows；
- **acpi191–acpi201 Wi‑Fi/蓝牙**：DSDT 增加 `BTHU`/`MMU0`；ProductCore
  `MojitoPcieInit` 完成 PCIe0/WCN7861 上电、BAR0 与动态 SSDT `WCN0`；
  Windows `qcom_smmu` + `qcom_wlan` 运行，主 `Wi‑Fi` 适配器 `Up/Connected`；
  蓝牙 `nxbt` 完成 rampatch/NVM（`Phase=transport`、`ChildD0=1`），
  `Bluetooth Radio` 与 LE/BTHBRB/RFCOMM/PAN 枚举、`bthserv` 等运行中；
  当前以 `Baud=0`（115200）工作，键鼠配对与高速切换未验证；
- **acpi208 GPU/显示/背光（标准 ZAP）**：`MojitoGpuInit` 经 PAS/PIL 认证
  本机原厂 ZAP 后动态安装 `GPU0`（`HMRG0830`）；`qcom_gpu` 26.12.4.137
  运行于 `ACPI\HMRG0830\0`（OK），D3D11 硬件 FL 11_0；自写
  `mojito_bl` 驱动 KTZ8869A/B 双芯，亮度 30%/75% 实测、重启保持，
  经 Windows WMI 亮度接口调节（`WmiMonitorBrightnessMethods`，
  避免直接 `ErhaiBacklight` IOCTL 造成滑块/实际不同步）；
- **acpi216 ADSP + 真实电池**：`MojitoAdspInit` 经 PAS/PIL 认证加载本机
  原厂 ADSP（ESP `\fw\adsp\` 68 文件，`MojitoAdspDiag` Stage=5
  Flags=0x1ffe）；DSDT 增加 `BAT0`（`MJTB0001`）；自写 `mojito_batt`
  0.3.0.0 Battery miniport 经 SMEM GLINK battmgr 读取真实电量/充电状态：
  `Win32_Battery`、root\wmi `BatteryStatus`（`Charging=True/
  PowerOnline=True/Voltage≈3713mV`）、`GetSystemPowerStatus`
  （`AC=1 Flag=8 LifePct=37`）；SimpleInit 日志环搬到 `0xA8200000`
  避免与已认证 ADSP carveout 冲突；连续重启保持；
- **acpi217 固定 144Hz（2026-12-17 下午）**：`MojitoDisplayTiming` 在
  UEFI 把 DSI0/1 + DPU INTF1/2 + PHY0 PLL0 切到 3840×2560@144（硬件
  288 帧/2s = 144.00Hz，PLL `0x2b8d5` 锁定）；`qcom_gpu.sys` 144v8 补丁
  （刷新率表首项 144、setter 白名单/兜底放行、像素时钟精确
  1,456,358,400/10,113,600=144.0000）使 Windows 固定 3840×2560@144：
  `Win32_VideoController` Current/Min/MaxRefreshRate=144、活动会话
  `EnumDisplaySettings` 唯一模式 144、重启保持；
- **Windows 原生 USB-C/PD（acpi219，2026-12-21 更新）**：`mojito_ucsi`
  0.1.3.0（UcmUcsiCx PPM client，D0Entry 预热 PPM_RESET 规避 ADSP 0.5–1.3 s
  reset > UcmUcsiCx 500 ms 超时）+ `mojito_batt` 0.4.0.0 UCSI bridge；
  `UcmUcsiCx` 完成标准初始化，PC 连接识别 DefaultUsb/Consumer/DFP，PD
  充电器识别 PD 模式并读取 5/9/12/15V 3A、20V 5A+PPS PDO；电池 63%→64%；
  旧 `MojitoLink` 设备模式并存正常；
- **Windows 电源模式（2026-12-21 更新）**：`mojito_pwr` SCMI CPU 驱动把
  Windows 电源模式映射到 CPUCP SCMI 频率等级；实测平衡 3532 MHz、能效上限
  2400 MHz、性能≥2438 MHz、空闲 384/1017 MHz，所有 SCMI 写 `SetErrors=0`；
  启动时自动补齐三个 overlay 的 EPP 设置，原生设置页 Power Mode 卡片可见
  （Recommended / Better Performance / Best Performance，AC/DC 两行）并
  实点生效、重启保持；不改 UEFI/DSDT；
- **刷新率切换（2026-12-22 夜更新）**：`qcom_gpu` 144v14 五模式补丁 +
  `mojito_refresh`（hookless）完成独立 `Mojito Refresh.exe`
  30/60/90/120/144 硬件时序切换（Windows 保持 144）；Windows 原生
  “设置 → 高级显示”切换仍黑屏约 15 秒后回滚，无钩子对照确认原厂
  `qcom_gpu` 自身同样失败（待完善）；详见上方 2026-12-22 夜间小节与
  `repro/woa/refresh/README.md` §6。
- USB host 鼠标（用户暂不需要，可蓝牙过渡键鼠）尚未适配；Windows 麦克风
  （WCD9390）已通（`mojito_audio` 1.1.0.5，WASAPI/AAC 录音与并行播放实测）；
  Windows 相机已在 Camera 应用中预览/拍照可用（`mojito_cam` 1.0.0.3），
  Camera 视频录制仍受 MF 视频编码/D3D 类型管线限制（非麦克风问题）；HDR/
  游戏基准、拔线放电/充满截止/任务栏图标视觉确认未测。

**总体进度（WOA 线）**

| 阶段 | 状态 |
|---|---|
| UEFI 替代固件启动 Windows | ✅ 已通（acpi175） |
| WinPE / Windows Setup GUI | ✅ 已通 |
| WinPE 触屏输入 | ✅ 已通 |
| WinPE 识别内部 UFS / 磁盘 | ✅ 已通（ufs19–ufs21；Setup DiskInfo 确认 Disk 0） |
| Fedora 触摸（WOA 固件下） | ✅ 已通（acpi180：保留 UEFI 触摸 + EBS GPI 释放） |
| UEFI 菜单触摸（WOA 固件） | ✅ 已通（acpi180 恢复） |
| Windows 安装空间 | ✅ 已划出 80 GiB（sunuefi_root 缩到 48 GiB）；19/20/21 号分区已建立 |
| 把 Windows 装到 UFS 分区 | ✅ 已通（2026-12-16 ufs27 离线 DISM 安装 26200；2026-12-22 官方 26300 ISO cleanroom 装 26300 Pro） |
| Android 与 Windows 共存 | ✅ 已通（2026-12-16 晚 acpi181：GPT 19/21 BIT1 + `PartitionDxe` 放行；Android `sys.boot_completed=1`，Windows 到登录界面） |
| 首次启动 Windows 到桌面 | ✅ 已通（acpi182 + ufs28：AutoLogon 用 `mojito` 进入桌面，2026-12-16 晚） |
| 基本驱动（显示/触屏/按键/USB/电源/电池/音频/相机/传感器） | ⚠️ 显示/GPU + 触摸/手写笔 HID + 音量键 + 亮度 + USB 设备模式直连 + 真实电池/充电遥测 + 扬声器 + 麦克风音频 + 前后摄预览/拍照 + 环境光/陀螺仪/加速度计/ToF 近接与自动旋转可用；键盘/USB host/电源键待做；相机视频录制受 MF D3D 管线限制 |
| Windows 显示 / GPU | ✅ 已通（acpi217：UEFI 144Hz MDSS 时序 + `qcom_gpu` 144v8/144v14 补丁，26.12.4.137 WDDM 3.1；3840×2560，D3D11 硬件 FL 11_0；`mojito_refresh` hookless + `Mojito 控制中心`（旧独立 `Mojito Refresh.exe` 已淘汰）在 26200/26300 实测 30/60/90/120/144 硬件时序切换、登录 DWM 稳定；Windows 原生“设置 → 高级显示”切换仍黑屏回滚（无钩子对照确认原厂 `qcom_gpu` 自身也会失败，待完善）；HDR/基准未测） |
| Windows 亮度 / 背光 | ✅ 已通（`mojito_bl` KTZ8869A/B 双 I2C bit-bang；亮度 30%/75% 实测、重启保持；经 Windows WMI 亮度接口调节以保持滑块同步） |
| Windows 电池 / 充电遥测 | ✅ 已通（acpi216/acpi219：UEFI PAS/PIL 启动 ADSP + `BAT0`/`MJTB0001` + `mojito_batt` 0.9.0.8（电池类 0.8.7.0 修复）SMEM GLINK battmgr + UCSI/GPR 桥 + 开机 GPR 重放修复；真实电量/电压/充电状态，重启保持；2026-12-22 充电基线：51%→100% 约 43.8 分钟、满充稳定保持；0.8.0 移除负电流误判后 PD 快充 `Charging=True`、约 32–37 W；0.8.3–0.8.5 实现并验证充电阈值（`0x48` 回读 + `BATT_CHG_CTRL_LIM` prop10=0 物理停充/12.4 A 恢复，80/75 最终配置；旧 `充电阈值` 桌面 UI 已淘汰，由 `Mojito 控制中心` 提供），完整停充/恢复周期通过；0.8.6 加固启动期电源管理器通知，修复偶发任务栏电池图标消失/`GetSystemPowerStatus` 128/255；未测长期拔线续航） |
| Windows USB-C / PD | ✅ 已通（acpi219 + `mojito_ucsi` 0.1.3.0 `UcmUcsiCx` PPM client（D0Entry 预热 PPM_RESET）+ `mojito_batt` 0.9.0.8（0.4.0.0 起 UCSI bridge）；`UcmUcsiCx` 标准初始化、PC 连接 DefaultUsb/Consumer/DFP、PD 充电器识别 PD 模式并读取 5/9/12/15V 3A、20V 5A+PPS PDO、热插拔/充电正常；host 角色/xHCI、DP alt-mode、PPS 电压请求未测） |
| Windows 音频（扬声器 + 麦克风） | ✅ 已通（2026-12-22：`mojito_batt` 0.9.0.8（AudioReach GPR 桥与开机重放修复保留）+ `mojito_audio` 1.1.0.6 纯 WDM PortCls WaveRT；扬声器经图 0x4001/0x4010 + TDM + 6× AW88461 播放 48 kHz/16-bit stereo；WCD9390 SoundWire 采集经图 0x4009/0x4003 + SWR2/TX macro 输入 WASAPI，AAC 录音/并行播放实测；初始化偶发静音由重试规避；音量/静音由拓扑属性触发 16-bit PCM 软件缩放，440 Hz 回采验证 50% 与 mute 生效） |
| Windows 相机（OV02B10 + SC820ACS） | ✅ 预览/拍照已通（后摄 `mojito_cam` 1.0.0.3，1600×1200 NV12，驱动内 180° 旋转；前摄 `mojito_cam_front` 1.0.6.0，1600×1200 NV12 RGGB；2026-12-23 cleanroom 26300 Camera 应用预览/拍照/切换正常，用户确认方向；视频录制仍失败，受 MF 视频编码/D3D 类型管线限制，非麦克风问题；无图像标定） |
| Windows 传感器（SSC/VHF HID） | ✅ 已通（2026-12-30：`mojito_batt` 0.9.0.9 GLINK IPCRTR/FastRPC 传输 + `mojito_sensors_live.exe` 开机任务（新增 SSC `proximity` 消息 769 → record 4）+ `mojito_sensors` 1.0.0.8 VHF HID；Windows 识别 HID Ambient Light / 3D Gyrometer / 3D Accelerometer / Human Proximity（ADS610X0 ToF，Usage 0x20/0x12）+ Simple Device Orientation；WinRT 实测 ALS/gyro/accel/ProximitySensor 读数与自动旋转正常；ALS 色温固定 6500K） |
| Windows 电源模式（CPU DVFS） | ✅ 已通（`mojito_pwr` SCMI CPU 驱动；最佳能效/平衡/最佳性能实际改变 CPU 频率并空闲回落；驱动补 overlay EPP 设置使原生设置页 Power Mode 可见并可实点切换，重启保持；不改 UEFI/DSDT） |
| Windows Wi‑Fi（WCN7861/PCIe0） | ⚠️ 可用但会间歇掉线（acpi192–201：UEFI PCIe0 十阶段 + 动态 `WCN0` 四窗口 + DBI MSI target + `qcom_smmu`/`qcom_wlan`；可连接并联网；2026-12-23 trace 定位 NCSI Bad L3 → WLAN AutoConfig 恢复 → `qcom_wlan` 重连失败 RSSI 255，已加 WlanSvc 抑制标志与 `MojitoWiFiWatch` 取证，长期稳定性待验证；6 GHz/Wi‑Fi 7 未专项测） |
| Windows 蓝牙（WCN7861 UART） | ✅ HCI/协议栈已通（acpi191 `BTHU` + `nxbt`；2026-12-28 晚 0.1.62 完整 Peripheral + 8 Mbaud、`PhaseMs≈3.3–3.6 s`、`Bluetooth Radio`/LE/BTHBRB 等 OK；键鼠配对未验证） |
| 完整日用手感（音频/电池/休眠等） | ⬜ 长期工作 |

## 关键结论（复现时不要重复踩坑）

### 1. 内存图是好的，不要按“16 GiB 连续”去改 DRAM 行

`MemoryMapLib.c` 里的高 DRAM 行来自 `mojito.dtb` 的 `/memory` 节点，正确值是：

| 行 | 基址 | 长度 |
|---|---|---|
| DRAM_08 | `0x880000000` | `0x2F6FD000` |
| DRAM_09 | `0x8B0000000` | `0x5500000` |
| DRAM_10 | `0x8C0000000` | `0x140000000` |
| DRAM_11 | `0xA00000000` | `0x200000000` |

这是 **低窗口 2–4 GB + 高窗口 34–48 GB** 的 16 GB 布局，不是 0–16 GB。
曾按“减去 0x780000000 拼成连续 16 GiB”去改，结果把不存在的 7.8 GB 标成
RAM，DxeCore 的 `CopyMem` 写内存图缓冲区时触发**外部中止**（ESR `0x96000010`）。
最终内存图实测：`MAP N164 D48 V1 TOT14188M OVL0 Z0 UAL0`（干净）。

### 2. EBS 之后固件自己关掉了 GIC，需要重新打开

`Mu_Basecore/ArmPkg/Drivers/ArmGicDxe/GicV3/ArmGicV3Dxe.c` 的
ExitBootServices 回调会：禁用所有 SPI/PPI、`ArmGicV3DisableInterruptInterface()`
（清 `ICC_IGRPEN1`）、`ArmGicDisableDistributor()`（清 GICD 组使能）。

要在 EBS 之后继续收中断（调试采样用），必须依次恢复：

1. **GICR 唤醒**：`GICR_WAKER`（RD base + 0x14）清 `ProcessorSleep`（bit1），
   等 `ChildrenAsleep`（bit2）为 0。
2. **CPU 接口**：`ICC_PMR_EL1 = 0xF0`、`ICC_IGRPEN1_EL1 = 1`。
   `ICC_SRE_EL1` 应为 `7`。
3. **Distributor**：本机 `GICD_CTLR` 的 **DS=1（单安全态）**，组使能位是
   **bit0**（不是 bit1）。写 `GICD_CTLR |= bit0|bit1` 后要**轮询 RWP（bit31）**
   直到清零。实测读回 `0xD3` 表示生效。
4. **PPI 使能**：在 GICR 的 SGI 帧（GICR base + 0x10000）的
   `GICR_ISENABLER0`（+0x100）写对应 bit；优先级在 `+0x400+intid`。

### 3. 本机定时器中断是 PPI 30，不是架构默认的 14

`Gtdt.aslc` 写的是：

- Secure PL1 timer GSIV = 29
- **Non-Secure PL1 timer GSIV = 30**
- Virtual timer GSIV = 27
- NS PL2 timer GSIV = 26

采样器要同时使能 PPI 14 和 30，IRQ handler 接受任意 PPI（INTID < 32），
实机中断号显示 `I1E`（30）。GTDT 的值与硬件一致。

### 4. IRQ 向量不要早装；EBS 前会被写坏

诊断驱动曾在 driver entry 就改写 `VBAR+0x280` 的 IRQ 槽并跳到一个裸函数
`IrqEntry`。实机多次出现 `IrqEntry` 的第一条指令被改写
（`D102C3FF` → `8000C3FF` / `D6DF0E08`），EBS 前的中断一进就未定义指令。

可靠做法：

- entry 时只做备份（`CopyMem(backup, IrqEntry, 0x60)`）；
- **EBS 成功返回后**再从备份修复 `IrqEntry`、刷 I-cache、安装 IRQ 跳板
  （同时装 `VBAR+0x080` 和 `+0x280`，兼容 SP_EL0/SP_ELx），然后 arm 定时器。

### 5. DEBUG 构建的 ASSERT 会静默死循环

`SiliciumPkg.dsc.inc` 里 DEBUG 的 `PcdDebugPropertyMask` 原为 `0x2F`
（assert + deadloop）。定位阶段曾出现“EBS→SVAM 后无异常卡死”，与 ASSERT
死循环特征一致。诊断构建可临时改为 `0x02`（只保留打印）排除干扰；
正式构建是否恢复需单独评估。

### 6. WCN7861 UEFI 上电必须走 RPMh + CmdDb（acpi196/197 教训）

- 不要直接向 RPMh 传数字 VRM 地址（acpi196 Stage2 卡死）；先用 Foundation
  `CmdDbDxe.Address(name)` 拿 rail base，再经 `RpmhDxe.Find/Issue/Churn`
  vote。8 个 rail：`ldof1` 880 mV HPM、`ldog3` 1200 HPM、`ldof3` 1800 HPM、
  `ldof2` 1200 HPM、`smpd4` 950、`smpf5` 876、`smpi7` 1312、`smpg3` 1860。
- `Rpmh->Find` 对尚未 vote 的资源返回 `EFI_SUCCESS` 且 `Resource==NULL`；
  把它当错误会使全 rail 失败（acpi197 `VrmErrMask=0xFF`）。首次 vote 创建
  资源，取 `MAX(old,want)` 避免降已有的票。
- TLMM GPIO 寄存器实际基址是 `0x0F100000`（不是厂商 DTB 的 `0x0F000000`）；
  `MojitoPcieInit.c` 用 `TLMM_BASE 0x0F000000 + 0x100000 + n*0x1000`。

### 7. Windows qcom_wlan 的三个硬约束（acpi199–201）

1. 动态 SSDT `WCN0` 必须给齐四个精确 `_CRS` 内存窗口：
   PARF `0x01C00000/0x3000`、DBI `0x40000000/0x1000`、
   CFG0 `0x40100000/0x1000`、BAR0 `0x40400000/0x200000`。
2. Stage 7 必须写 DWC RC 内部 MSI target：
   `DBI+0x820=0x40100000`（CFG0 base）、`DBI+0x824=0`；否则
   `qcom_wlan` 硬件初始化失败（`0xC000009E` 等）。
3. APPS SMMU 由 Windows `qcom_smmu.sys` 独占：它注册 WLAN client
   `(SID 0x1400, mask 1)`。UEFI 提前占用 SMR slot 会让 `qcom_smmu` 报
   client status 2，`qcom_wlan` 返回 `0xC000000D`；acpi201 用永不置位的
   `Diag.Flags BIT30` 跳过 `ConfigureAppsSmmuPcieBypass()`。

### 8. Windows 蓝牙 nxbt：BT_EN 与 Baud

- mojito 没有用户态 `nxkeys` 预拉高 BT_EN，PMIC POR 为 `0x00`；`nxbt.c`
  仅改一处允许 `0x00` 并写 `0x00→0x80`（SPMI PPID `0x58A`、SID5 GPIO3、
  `DIG_OUT_SOURCE_CTL 0x44`），设 `BtEnCycle=1`。
- `Baud=0x11` 旧简化路径会在 `bt-version` 后卡 `bt-baud`/`bt-baud-no-answer`；
  2026-12-28 19:10 起 `nxbt` 0.1.62 完整实现 Peripheral 初始化，默认
  `Baud=0x15`（8 Mbaud）、`SegGapUs=0`、`StartDelayMs=500`，`Phase=transport`、
  `PhaseMs≈3.3–3.6 s`、`ChildD0=1`、蓝牙协议栈正常；`Baud=0` 115200 路径
  仍保留作排错回退；另需 `brhperifw20.tlv`/`brhperinv20.bin`/`tmel_peach_20.elf`
  三个 Peripheral/TME 固件。
- 固件必须用本机 stock：`brhbtfw20.device.tlv → brhbtfw20.tlv`、
  `brhbtnv20.bin`（`BtBoardId=0` 回退名）、`brhperifw20.tlv`、
  `brhperinv20.bin`、`tmel_peach_20.elf`；不要用上游 WCN7850 的 hmt，
  也不要复制 `address.bin` 到公开资料。

## 复现步骤

### 构建

完整可复现顺序（干净树 + SimpleInit 重建 + overlay + 13 个产品补丁）见
[`repro/uefi/README.md`](../repro/uefi/README.md)。已生成产品包时的构建命令：

```bash
S=${SUNUEFI_ROOT:-/path/to/Project-SunUEFI}
P=$S/upstream/Mu-Silicium/Platforms/Xiaomi/mojitoProductPkg
export PATH=$S/build/host-tools/usr/bin:$S/.venv/bin:$PATH
cd "$P" && "$S/.venv/bin/python" DeviceBuild.py build
# 产物: $S/upstream/Mu-Silicium/Build/mojitoProductPkg/DEBUG_CLANGPDB/FV/SILICIUM_UEFI.fd
#       （3,145,728 B）
```

### 合体镜像 + 请求页

```bash
cd "$YARP"
python3 tools/mojito_boot_combined.py \
  --fd "$S/upstream/Mu-Silicium/Build/mojitoProductPkg/DEBUG_CLANGPDB/FV/SILICIUM_UEFI.fd" \
  --out private/analysis/wrapped_boot_dual2_acpiNN.img
# 在文件偏移 37556224 写 16 字节请求页: "MOJREQ1\0" + u32 target=1 + u32 seq=NN
```

### 刷写（EDL，boot_a 在 LUN 4）

```bash
tools/edl.sh w boot_a --lun=4 /abs/path/wrapped_boot_dual2_acpiNN_uefi.img
tools/edl.sh reset
```

设备进 9008：长按电源关机 → 音量上+下 → 插 USB。

## 诊断驱动（EbsMarkerDxe）速查

位置：`mojitoProductPkg/Drivers/EbsMarkerDxe/`，`DXE_RUNTIME_DRIVER`。

- 阶段色块：白 ReadyToBoot、红 ExitBootServices、绿 VirtualAddressChange、
  品红 SVAM 钩子、橙 EBS 返回、EBS 成功绿方块。
- 文本：`EBS n S<status>`、`RET S<status> N<calls>`、`ARM t<ctl> f<frq> LR<lr>`、
  `TST c/i/g/h/p/m/s/d`、`GIC f<c>d<t>i`、`H <n> I<intid> ELR <addr>`、
  `E <w0> <w1> <w2> <w3>`。
- 内存图：EBS 前在屏幕上方画 `MAP n/d/v TOT/OVL/Z/UAL` 和全部描述符，
  黑底、20 秒停留，便于拍照（`DumpMemoryMap`）。
- 镜像描述符：`IMG <base> <size> D<idx> t<Type> a<Attr>`。
- 采样器 arm 时机：`mOriginalExitBootServices` 返回成功后（只一次）。

## 早期失败码线索（已解决，保留索引）

2026-12-14 记录的 `0xD7091200` 卡死点后来确认是诊断采样器自身代码，不是
winload；真正卡点（EBS 后 SVAM/页表上下文切换）已在 2026-12-15 下午
acpi173–175 解决。历史细节见下方按时间排序章节与 `repro/uefi/stages/`。

## 下一步（2026-12-17 记录，历史；音频/相机/传感器/Wi‑Fi 诊断等后续已完成）

当前已通：WinPE、Windows 安装与桌面、触摸 HID、音量按键、USB 设备模式
PC 直连、Wi‑Fi（`qcom_wlan`/`qcom_smmu`）、蓝牙 HCI（`nxbt`）、真实电池
（acpi216 ADSP + `mojito_batt`）、固定 144Hz（acpi217 UEFI MDSS +
`qcom_gpu` 144v8）；2026-12-21 acpi218 修复 Fedora 启动回归，acpi219 接入
Windows 原生 UCSI/PD 栈，`mojito_pwr` 接通 Windows 电源模式。下一步：

1. **蓝牙实测与外设**：实测蓝牙键鼠/耳机配对与输入（0.1.62 已修复 8 Mbaud
   高速与启动延迟，`PhaseMs≈3.3–3.6 s`）。
2. **Windows 音频**：WCD9390 + 6× AW88461 + ADSP 音频 DSP/端点驱动；
   当前无音频端点，音量滑块不随动（HID 音量键已通）。
3. ~~显示/GPU 与亮度~~：已完成（acpi202 `qcom_gpu` + `mojito_bl`，acpi208
   完成 UEFI PAS/PIL ZAP 标准收口与 GPU0 动态 SSDT，acpi217 完成 UEFI
   144Hz 时序 + Windows 固定 144Hz 补丁）；2026-12-21 已交付
   144v14 + `mojito_refresh` + `Mojito Refresh.exe` 实现 30/60/90/120/144
   刷新率切换；Windows 原生设置切换仍黑屏回滚（2026-12-22 夜无钩子对照
   确认原厂 `qcom_gpu` 自身也会失败，待完善，见 2026-12-22 夜间小节）；
   HDR/视频硬解与游戏性能、
   驱动安装纳入维护 helper/离线包待做。
4. ~~电池/充电~~：已完成（acpi216 标准 UEFI PAS/PIL 启动 ADSP + 自写
   `mojito_batt` 真实电池遥测/充电状态）；仍待做电源键上报/睡眠策略验证，
   以及拔线放电/充满截止/任务栏视觉确认。
5. **Wi‑Fi/蓝牙深入**：6 GHz/Wi‑Fi 7、吞吐、省电/休眠恢复；蓝牙键鼠
   配对与 `Baud=0x11` 高速切换；继续用维护 helper / MojitoLink 增量更新。
6. 其他：传感器（2026-12-24 已完成 Windows 侧；Linux 仍待标定/ToF）、
   USB host（等扩展坞）等；若需重刷 boot_a 再走 EDL（先用
   `tools/edl.sh r boot_a --lun=4` 备份并回读校验）。

## 本仓库内的复现素材

- `repro/uefi/mojitoProductPkg/Drivers/EbsMarkerDxe/`：EBS/SVAM 诊断驱动
  源码（`EbsMarkerDxe.c/.inf`）：阶段色块、`EBS/RET/ARM/TST/GIC/H/E`
  文本、内存图 dump 与定时器中断采样；acpi220 引入双布局表，acpi221 扩展为三套 `WL_LAYOUT`，同时支持旧 winload 26100.6584、官方 26300 的 winload 26100.9444 / ntoskrnl 26300，以及 Windows 更新 26100.10248/10253 布局。
- `repro/uefi/mojitoProductPkg/AcpiTables/`：当前 **acpi219 沿用（acpi220/221 未改）**
  ACPI 表（`Dsdt.asl` 含 `UFS0`/`TCH0`/`KEY0`/`BTHU`/`MMU0`/`BAT0` + `UCSI`/`CON0`、
  `UUPC`/`URS0`/`USB0`/`UFN0`，`GPU0` 由动态 SSDT 提供；`Fadt`/`Gtdt`/`Madt`/
  `Pptt`/`PianoAcpi.h`/`AcpiTables.inf`）。
- `repro/uefi/mojitoProductPkg/Applications/AcpiProbe/`：ACPI 表探测应用。
- `repro/uefi/mojitoProductPkg/Applications/ProductCore/MojitoPcie*`：
  PCIe0/WCN7861 UEFI 初始化与动态 SSDT（`MojitoPcieInit.c/.h`、
  `MojitoPcie0PhySeq.h`、`MojitoPcieSsdt.asl/.h`）。
- `repro/uefi/mojitoProductPkg/Applications/ProductCore/MojitoGpu*`：
  acpi208 GPU PAS/PIL ZAP 加载器与动态 `GPU0` SSDT（`MojitoGpuInit.c/.h`、
  `MojitoGpuSsdt.asl/.h`）。
- `repro/uefi/mojitoProductPkg/Applications/ProductCore/MojitoAdspInit*`：
  acpi216 原厂 ADSP 的 PAS/PIL 加载/认证（`adsp_dtb.mdt` PAS `0x24` +
  `adsp.mdt` PAS `1`，`MojitoAdspDiag`）。
- `repro/uefi/mojitoProductPkg/Applications/ProductCore/MojitoDisplayTiming*`：
  acpi217 UEFI MDSS 144Hz 时序（`MojitoDisplayTiming.c/.h`）。
- `repro/woa/usbc/`：Windows `mojito_ucsi` 0.1.3.0（`UcmUcsiCx` PPM client，
  D0Entry 预热 PPM_RESET）+ interface + build.sh/README；配套 `mojito_batt`
  0.4.0.0 的 UCSI bridge。
- `repro/woa/power/`：Windows `mojito_pwr`（CPUCP SCMI CPU DVFS + Windows
  电源模式映射）+ build.sh/README。
- `repro/uefi/patches/`：`woa-pcie-wcn.patch`（acpi192–201）、
  `woa-gpu-zap.patch`（acpi208）、`woa-adsp-battery.patch`（acpi216）、
  `woa-adsp-ramlog.patch`（SunUEFI 根目录，acpi216）、
  `woa-display-144.patch`（acpi217）、
  `woa-win-firmware-prepareboot.patch`（acpi218）、
  `woa-usb-ufn-handoff.patch`、`woa-simpleinit-prepare-boot.patch`、
  `woa-touch-ebs-release.patch`、`woa-ufs-smmu-identity.patch`、
  `woa-partitiond-bit1-expose.patch`、`woa-diagnostics-product.patch`、
  `woa-diagnostics-outside.patch`、`mu-secureboot-multi-fs.patch`。
- `repro/woa/wcn/`：Windows `nxbt.c/.inf/build.sh` 与 catalog 重签脚本，
  Wi‑Fi/蓝牙驱动安装、固件映射与验证（参考驱动二进制/固件不入仓）。
- `repro/woa/gpu/`：Windows Adreno 830 `qcom_gpu` 安装/重签 catalog/
  D3D11 验证，`patch_qcom_gpu_144.py`（144v8 固定 144 补丁）、
  `patch_qcom_gpu_multimode.py`（144v14 五模式 30/60/90/120/144 补丁）；
  `repro/woa/refresh/`：`mojito_refresh.c` + `mojito_rate_ui.c` +
  `build.sh`/`build_ui.sh`（MDSS 硬件刷新率切换驱动与独立 UI，含原生
  Windows 设置黑屏问题记录）。
  `repro/woa/backlight/`：`mojito_bl.c` + `build.sh`
  （KTZ8869 A/B 双芯 → `\Device\ErhaiBacklight`）；`repro/woa/battery/`：
  `mojito_batt.c/.inf/build.sh`（ADSP GLINK 电池 miniport、catalog、
  安装与验证）。
- `repro/woa/link/`：`MojitoLink` 服务/客户端源码；`repro/woa/touch-winpe/`、
  `repro/woa/touch-hid/`、`repro/woa/keys-hid/`、`repro/woa/ufs-winpe/`。
- `repro/uefi/stages/`：各阶段文档索引见
  [`README.md`](../repro/uefi/stages/README.md)（当前最新
  `woa-acpi221-winload-10248.md`；acpi175/177/178/179/180/181/182/183/187-190/
  191-201/202/208/216/217/218/219/220 保留）。
- `tools/mojito_boot_combined.py`：合体镜像装配（原厂 BOOT + 选择器 +
  BootShim + FD + APP），母本在 `private/`，不进仓库。

产品侧改动（cleanroom 基线 acpi221；acpi228 为 EbsMarkerDxe EBS 诊断增量；2027-01-01 当时当前 acpi229 另有 WCN0 中断 + Pptt，现行为 acpi230/HT4：支持三套 winload/ntoskrnl 布局；
ACPI/产品补丁沿用 acpi219，acpi218/217/216/208 为基底；均由
`mojito_product_prepare.py` 生成后叠加）：

| 路径 | 改动 |
|---|---|
| `mojitoProductPkg/Library/MemoryMapLib/MemoryMapLib.c` | `UFS_HCI`、`PCIE_0_WRAPPER 0x01C00000/0x100000`、`PCIE_0_ECAM_MEM 0x40000000/0x04000000`、`MDSS 0xAE00000/0xA0000`（acpi217）；`LLCC_LPI 0xFF800000/0x800000`；完整 DRAM 行 |
| `mojitoProductPkg/Library/ConfigurationMapLib/ConfigurationMapLib.c` | `EnableACPIFallback=1`、`SmcInvokeConfig=0x20040100` |
| `mojitoProductPkg/AcpiTables/` | acpi221 基线 / acpi228–229 沿用 acpi219（acpi216 DSDT 基底 + acpi219 `UCSI`/`CON0`）DSDT/FADT/GTDT/MADT/PPTT/Inf 整套（DSDT 含 `BAT0`=`MJTB0001`、`UCSI`=`MJTUC001`+`CON0`、无 `GPU0`，`GPU0` 由 `MojitoGpuSsdt` 动态安装）；GTDT GSIV Secure 29 / NS PL1 30 / Virtual 27 / NS PL2 26 |
| `mojitoProductPkg/Applications/AcpiProbe/` | ACPI 探测应用（DSC/FDF 引用） |
| `mojitoProductPkg/Applications/ProductCore/` | `MojitoPcie*`、`MojitoGpu*`、`MojitoAdsp*`、`MojitoDisplayTiming*` + `ProductCore.inf`（`gEfiAcpiTableProtocolGuid`/`gQcomScmProtocolGuid`）+ `PianoProductCore.c`/`PianoUsbController.c` 调用（acpi218：GPU/ADSP 移至 PrepareBoot 的 Windows 路径）；`NativeProbe.c`/`PianoNativeImages.h` 原生模块结果追踪；`woa-ufs-smmu-identity`、`woa-touch-ebs-release`、`woa-usb-ufn-handoff`、`woa-gpu-zap`、`woa-adsp-battery`、`woa-display-144`、`woa-win-firmware-prepareboot`、`product-bringup` |
| `mojitoProductPkg/mojitoProduct.dsc` + `.fdf` | `PianoProductExitLibNull`、`AcpiTables/AcpiProbe/EbsMarkerDxe` 与 `AcpiTableDxe`/`AcpiPlatformDxe`/`ACPITABLE` |
| `Mo_Basecore`/Mu 根补丁 | `PcdDebugPropertyMask=0x02`、`CoreGetMemoryMap` 排序、SecureBoot 多 FS、PartitionDxe GPT BIT1 放行 |

完整生成顺序见 [`repro/uefi/README.md`](../repro/uefi/README.md)
（生成后复制整个 `repro/uefi/mojitoProductPkg/.` overlay，先
`product-bringup.patch`，再依序 `woa-diagnostics-product` 等产品补丁
（acpi218 表中共 13 个，含 `woa-display-144.patch` 与
`woa-win-firmware-prepareboot.patch`；另加 SunUEFI 根的
`woa-adsp-ramlog.patch`）；
`woa-diagnostics-product.patch` 已按干净基线重生成，包含
`AcpiProbe`/`AcpiTables`/`EbsMarkerDxe` 接线）。

### 验证状态（避免过度声称）

- 已验证：完整干净生成产品包 + overlay + 补丁顺序 `patch -p1`
  无 fuzz，`DeviceBuild.py build` 成功（FD 3,145,728 B）；acpi201 实机
  Wi‑Fi 适配器 `Up/Connected`、蓝牙 `Phase=transport`、`Bluetooth Radio`
  与协议栈枚举；`MojitoPcieDiag` 变量读到 Stage 10/`AcpiInstalled=1`；
  acpi217 实机硬件 144.00Hz、Windows 固定 144Hz 重启保持；2026-12-21
  acpi218 实机 Windows GPU/电池/144Hz 正常，Fedora 恢复进入 KDE 桌面
  （`remoteproc0 adsp running`）；Windows 侧独立刷新率工具（144v14 +
  `mojito_refresh` + UI）30/60/90/120/144 硬件切换人工验证，Windows 原生
  设置切换仍黑屏回滚（2026-12-22 夜间无钩子对照确认原厂 `qcom_gpu`
  自身也会失败，未修复）。
- 历史阶段指纹保留在各自 `stages/` 文档；acpi175 FD 曾逐字节重建复验。
- 不声称 bit-reproducible：构建绝对路径/时间戳、作者 acpi201 树早于
  branding 提交的字符串差异会影响 FD 哈希；功能行为一致。
- 未验证：蓝牙键鼠配对、高速波特率、Wi‑Fi 6 GHz/Wi‑Fi 7 速率、音频/
  USB host、电池拔线放电时长/充满截止/任务栏图标视觉确认；Windows
  原生刷新率设置切换仍未修复（2026-12-22 夜无钩子对照确认原厂
  `qcom_gpu` 自身也会失败）；
  acpi216/acpi217 补丁顺序在临时树 dry-run 与实际构建树验证，未重跑从零
  clean-room 全链路。

## 2026-12-14 晚间进展：winload 越过 EBS 后处理

### 已验证的调用链

用“停机探针”（把 winload 指令改成 `b <stub>`，stub 在 .text 零填充处把整屏
填成纯绿后 `b .`）逐点验证：

- **EBS 返回点 `0x173C4`：命中**（整屏绿）→ winload 确实从
  `ExitBootServices` 返回。
- **`0x17440` / `0x17488` / `0x173D8`：不命中** → 流程在
  `0x173C4`–`0x173D8` 之间停住，且无异常。
- 原因：`w19 != 1` 时，EBS 返回后会先调用 `bl 0x180044D20`（控制台状态机），
  该调用在 EBS 之后**死等且不触发异常**。
- **修复**：把 `0x173D4` 的 `bl 0x180044D20` 改成 `NOP`。改后 `0x173D8`
  命中（整屏绿），winload 继续执行。

### SVAM 调用点

winload 调用 `SetVirtualAddressMap` 用的是它**自己的 RT 表副本**
（`gRT` 表里换指针无效；`SVH` 打印原指针与钩子相同但钩子从未被调用）。
直接改调用点才有效：

- `0x17A10`: `ldr x8,[x8,#56]` → `ldr x15,[pc,#lit]`（lit = 钩子地址）
- `0x17A14`: `mov x15,x8` → `NOP`

### 探针实现要点

- 停机探针：`b <stub>`（相对位移按 `(stub-site)>>2` 编码）；
  填充循环要写 `subs wRd,wRd,#1` 时 **Rd 不能用 31**（Rd=31 是 `cmp`，
  计数器不递减，会写穿 framebuffer 到 4 GB 边界触发外部中止）。
- 本机 `EFI_MEMORY_ATTRIBUTE_PROTOCOL` 不存在（`MAP 0`），但 winload
  `.text` 仍可写（内存保护未启用），无需解只读。
- 探针填充的是 `mFrameBuffer`（`0xFC800000`）+ `y*mPitch + x*4`。

### 新的卡点

越过上述两点后，winload 在 **RVA `0x6EFFC`**（boot option 表查找）出错：

```
ELR 8352EFFC  INS F9400668 (ldr x8,[x19,#8])
FAR FFFFFFF800232B18F8   ← 传入的指针被污染
```

函数原型处 `x19 = x1`，即调用者传入的 boot option 缓冲区指针是垃圾值。
下一步：回溯该指针来源（调用者/loader block 中的 BCD 数据）。

### 新卡点的来源（2026-12-14 20:20）

原版 BCD 写回后同样的异常仍在 → 不是 BCD 数据损坏。回溯到指针的直接来源：

- `0x1CE2C`: `bl 0x18026DD90`（boot option 解析，函数序言是 `pacibsp`），
  返回的两个指针写入结构 `[x19+32]/[x19+40]`。
- `0x1CEB0`–`0x1CF18`: 该结构被拷进全局 `0x31E520`，其中 `+0x50` 就是
  0x6EFFC 使用的 boot option 缓冲区指针。
- 坏值 `0xFFFFFFF800232B18F0` 的形态（高 32 位 `0xFFFFFFF8`、低 32 位
  `0x00232B18F0` 是合理缓冲区地址）与 **PAC 认证失败后的中毒指针**一致，
  怀疑与 Gunyah 的 PAC/密钥处理有关，而非 bootmgr/BCD 数据。

下一步选项：
1. 探针 dump `0x1CE48` 处的两个返回指针（x9/x8），确认是否为 PAC 中毒值；
2. 查 Gunyah 是否 trap PAC（HCR_EL2.API/APK）或密钥不一致；
3. 若确认 PAC，可尝试在 winload 里绕过该认证（风险高，需单独评估）。

## 2026-12-14 22:00 晚间：boot option 越过，加载器 VA 成为新卡点

### 已越过 boot option 查询（0x6EFFC）

winload 的 boot option 存储在 **EBS 之前** 就由早段初始化写好（EBS 钩子里的
`EP` 快照与故障时全局 `0x31E520` 字段一致），指针是加载器空间的带标签 VA
（形如 `0xFFFFF8xx_xxxxxxxx`，高 32 位随启动变化，低 32 位不一定等于物理地址；
有一次低 32 位指向的是 `0xAF` 填充的已释放池，证明不能简单剥标签）。

绕过办法：把 boot option 存储查询函数入口（winload RVA `0x5C290`）改成直接返回
`STATUS_OBJECT_NAME_NOT_FOUND`：

```
movz w0,#0x34 ; movk w0,#0xC000,lsl16 ; ret
```

改后 winload 认为 BCD 选项全部不存在，用内置默认值继续，**越过了 0x6EFFC**，
推进到 RVA `0x17488`（加载器块解引用）。

### 新卡点：加载器块本身是带标签 VA

`0x17488` 是 `ldr x9,[x20,#0xF0]`，`x20` 是 `TransferToKernel` 类函数的
loader block 参数（`0xFFFFF8xx_xxxxxxxx` 形态）。固件页表无法翻译它 ——
`ESR 0x96000004`（translation fault level 0）。

### 决定性证据：固件从未启用过高位 VA 页表

诊断驱动在**驱动加载时**和 **EBS 前后**分别采样页表寄存器：

| 时刻 | TTBR0 | TTBR1 | T0SZ | T1SZ | EPD1 |
|---|---|---|---|---|---|
| 驱动加载（固件基线） | `0xD7FFF000` | `0` | 20 | 0 | 1 |
| EBS 前 | `0xD7FFF000` | `0` | 20 | 48 | 1 |
| EBS 后 | `0xD7FFF000` | `0` | 20 | 48 | 1 |

`EPD1=1` 表示 TTBR1 查表被禁用，`TTBR1` 始终为 0，TTBR0 只覆盖 44 位低地址。
也就是说：**在这个 UEFI 环境里，`0xFFFFF8…` 这些加载器 VA 从来没有可翻译的
页表**。Windows 的 boot 代码把它们当作“稍后由加载器页表映射”的地址保存和传递，
但在这台机器的流程里，解引用发生在映射建立之前。要让 WOA 继续，需要补上
“加载器 VA 空间”这一层（或改写 winload 的加载器块/选项指针为物理地址）。

### 诊断陷阱：不要随手解引用物理地址

固件的 identity map **不保证覆盖整段 DRAM**。探针读 `0xDF168FE0`（在内存图
DRAM 窗口内）触发了 level-2 translation fault，异常落回我们自己的驱动
（`SizeOfImage 0x50000`）。任何“读某个物理地址看看内容”的探针都必须先确认
页表映射，否则会把调试器自己打崩。

### 当前状态

- 固件演进：`acpi98`（OPT NF + SVAM 重定向 + 全局快照）→ `acpi112-114`
  （页表根/表项 dump、上下文探测）→ `acpi115/116`（`AllocatePages` +
  `GetMemoryMap` 钩子，抓 EBS 前“加载器世界”的页表寄存器）。
- **设备当前 `boot_a` 内是 `acpi115`**（2026-12-15 凌晨后台 watcher 实际写入成功，
  镜像 `wrapped_boot_dual2_acpi115.img`，FD `45930bca…`）；改进版 `acpi116`
  （FD `54b6d573…`，镜像 SHA256 前缀 `63292cbf…`）已装配未刷。
- 已知能推进到 `0x17488`，卡在 loader block 的带标签 VA。
- 下一步选项：给 winload 补“加载器 VA 空间”（页表/映射），或在
  `TransferToKernel` 前把 loader block 及其内部指针改成物理地址。

## 2026-12-15 凌晨：同 SoC 参考项目与“加载器世界”定位

### 参考项目（关键）

发现同 SoC（SM8750）的一加平板 2 Pro（erhai）WOA 项目：
<https://github.com/zlj857857-alt/onepluspad-2pro-woa>。它用 **Mu-UEFI 派生固件**
（发布二进制 `erhai-uefi-v21.img`，SHA256 `bd09447e…`，`fastboot boot` 内存引导）
把 Windows 11 ARM64（tiny11core 25H2）跑通，仓库另附技术总账
（TECHNICAL.md，记录装机/驱动/BCD 卡点）。

对其固件的离线分析（2026-12-15 凌晨）：

- FV 为 6 MB LZMA 压缩（外层是 Android boot image + gzip 的 bootshim）。
- 内含自研 EFI 应用 `WindowsBoot`：初始化 PCIe WCN7860、USB Host、ADSP/CDSP/GPU ZAP，
  更新 SMBIOS，打一个 “AMU kernel patch”，然后 `LoadImage`/`StartImage`
  `\EFI\Microsoft\Boot\bootmgfw.efi`。
- 固件内有完整 ACPI（FACP/DSDT/GTDT/APIC/PPTT/DBG2）与 SMBIOS 支持；
  ACPI 里 `GPU0.ZPRD` 等设备节点供 Windows 驱动匹配。
- 未发现 `ntoskrnl`/`winload`/`System32` 路径字符串——其“kernel patch”不是改
  磁盘上的 Windows 内核文件；驱动源码未公开。

结论：同 SoC 上 Mu 系 UEFI **可以**引导 Windows；差异不在“Mu 不可能”，
而在固件/引导流程的具体实现（ACPI、SMBIOS、设备初始化、以及 winload 运行环境）。

### 已排除：hypervisorlaunchtype

参考项目的 BCD 显式设置 `hypervisorlaunchtype off`。解析我们 WinPE 的 BCD
（`private/woa/esp_winpe/EFI/Microsoft/Boot/bcd`，regf 解析）确认两个启动对象的
元素 `250000F0`（即 `BcdOSLoaderInteger_HypervisorLaunchType`，见 phnt `ntbcd.h`：
Class=2/Format=5/Subtype=240 → 0x250000F0）值均为 **0（Off）**，
与参考项目一致。**排除该因素。**

### winload 的上下文切换（新线索）

winload 在 EBS 前后维护两套 CPU 上下文：

- `0x44E00` 读取当前状态值 w19；EBS 前若 `w19 != 1`，调用 `0x44D20(1)`
  **切到固件上下文**（TTBR0=D7FFF000、TTBR1=0、TCR=0x480803514）；
- EBS 返回后若 `w19 != 1`，调用 `0x44D20(w19)` **恢复原上下文**；
- 实测：EBS 前切换成功，**EBS 后恢复挂死**（我们此前用 NOP 跳过，导致后续
  在固件页表下解引用加载器 VA 而缺页）。

恢复函数 `0x438C8` 会写 TTBR0/TTBR1/MAIR/TCR、执行 TLBI，并在必要时
读写 **HCR_EL2**、调用 `hvc #1`（0x10D4 处），即涉及 **EL2/Hypervisor 上下文**。
Gunyah 占据 EL2，这类切换在本机可能被 trap/挂死。

### 页表树事实（离线核对）

- 上下文 D（[[0x31F420]]）保存 TTBR0=0x81AEA000、TTBR1=0x81AEA800、
  TCR=0x5A5112511（T0SZ/T1SZ=17、EPD1=0、IPS=5）。
- 其根表 0x81AEA000 的非零 L0 槽：`0=identity`、`F`、`1ED`（→ PTE_BASE 区
  0xFFFFF680…）、`1EF`（→ 0xFFFFF780…）。这是**内核交接树**。
- 而加载器 VA（0xFFFFF800/1/2/3…）的 L0 索引是 **0x1F0**，**不在该树中**。
- 因此“加载器世界”的页表树另有其根，需在 EBS 前捕获。

### 下一步实验（设备上线后）

1. **acpi115（已构建，FD `45930bca`）**：驱动入口挂钩 `gBS->AllocatePages`，
   记录每次分配时的 TTBR0/TTBR1/TCR 变化（屏幕粉色 `AP` 行）。winload 堆扩容
   必然经过它，可抓到“加载器世界”的真实页表寄存器与树根。
2. 用抓到的树根/上下文复现 0x44D20 的恢复：先手动验证其树映射加载器 VA 与
   帧缓冲（AT 探测），再让 winload 自己恢复。
3. 若恢复路径确实卡在 HCR_EL2/hvc（Gunyah），考虑在 EBS 后由驱动直接写入
   TTBR0/TTBR1/TCR 切到加载器世界（我们的 `LocalSwitch` 已具备该能力），
   并只在需要绘制时切回固件世界。

## 2026-12-15 上午：进入加载器世界，SVAM + 内核页表切换全部通过

上下文切换问题已解决，winload 连续越过多道关卡（每次用一个 UDF 故障探针
定位，异常处理先切回固件世界再画屏）：

- **上下文 D 确认**：EBS 前在 winload 的 `0x173A4`（`bl 0x44D20`）前装寄存器级
  跳板，捕获到切换前状态 `SWC TTBR0=81AEA000 TTBR1=81AEA800 TCR=15B5513511
  SCTLR=30D0595D`。上下文 D 确实是加载器世界（但它在 `0x6320` 之后被 0x440E0
  换成内核交接树；`SWC` 行在 acpi126 屏幕上可读）。
- **策略**：NOP 掉 `0x173D4`（winload 自己的上下文恢复）→ 在 EBS 钩子最末尾
  （所有画屏之后）执行 `LocalSwitch(D0,D1,Dt,Ds,Dm)` 手动切到加载器世界。
  注意：上下文 D 中 **帧缓冲 0xFC800000 未映射**，任何画屏必须发生在切换之前，
  异常处理里也要先用 `mFwMm` 切回固件世界再画（否则自己写 FB 又会 fault）。
- **acpi124**：故障探针放在 SVAM 返回点 `0x17A20` → 命中（ELR `834D7A20`，
  `SV 1 S0`，HookedSvam 被调用一次且成功）。
- **acpi125**：探针放在 `0x6324`（`0x6320 bl 0x440E0` 之后）→ 命中
  （ELR `834C6324`，`PREV D2800042 2A0003F6`，`T1 81AEA800`）：
  **内核页表切换调用已执行并返回**。
- **acpi126（11:22 实机照片）**：探针放在 `0x634C`（`0x6338 bl 0x2a290`
  之后）→ 命中：`EXC ESR 2000000 ELR 834C634C FAR 0 SPSR 800003C5`，
  `FA WINLOAD.SYS B834C0000 0634C S3276K`，`INS 0`，
  `PREV 2A0003F6 36F80076 T1 81AEA800 E 0`，`CPU 80000000 EB 1 S0 SV 1 S0`，
  `CB FFFFFF8023F6BD160 834C62C4`，`MM T0 D7FFF000 T1 0 TCR 480803514
  SCTLR 30D0198D`（异常处理已切回固件世界，故 MM 显示固件值）。
  结论：**`bl 0x2a290` 已返回，winload 进入 loader block (`x26`) 的
  boot-entry 列表迭代（`[x26,#240]` → `+0xea0` 表头，逐项调用
  `0x15910`/`0x5bbf0`）**。
- **acpi127（已构建，FD `ed2d3dda…`，镜像 `9933426b…`）**：探针移到
  `0x6478`（boot-entry 循环汇合点 `mov w22,w0`，空表/迭代结束都会到达），
  异常屏新增 `F6` 行打印 `[Wl+0x31E580]`（`0x6720` 处通过
  `guard_dispatch_icall` 调用的函数指针，启动前为 BSS 0）。
  流程后续：`0x6488` 检查 `[x21+304]` → `0x6720` 调该函数指针
  （w0=1,x1=0,x2=0）→ 返回后 `0x6740` 清理 → `0x683c` 存 cntvct 并
  `bl 0x1080(x26, [Wl+0x31F738])`（0x1080 换栈后 `mov x0,x19; br x20`，
  即调用 `[Wl+0x31F738]`；该指针在 `0x12c80` 由某结构 `[x10+0x38]` 写入）。
  若 `F6` 为 0 或不合理，需查 `0x6720` 的跳转是否落入 0 地址。

- **acpi127（11:30 实机照片）**：探针 `0x6478` 命中（`ELR 834C6478`，
  `SPSR 600003C5`），说明 boot-entry 列表迭代完成、状态非负；
  `F6 8374EE00 0`：`[Wl+0x31E580] = 0x8374EE00` 正好等于
  `winload base 0x834C0000 + 0x28EE00`（函数 0x28EE00，读中断/事件状态字
  并分发处理，接受 w0=1），所以 0x6720 的间接调用对象是合法 winload 函数。
  另外 `R21=8379B078`（0x1802DB078→基址偏移 0x2DB078）、`R19=81AE5EF4`、
  `CB FFFFFF8006A97D160 834C62C4`、`G1 FFFFFF8006A9C1C90 6014` 等与前一版
  形态一致（标签高 32 位随启动变化）。
- **acpi128（已构建，FD `ade0e758…`，镜像 `646cbb12…`）**：探针移到
  `0x6740`（`0x673c blr x15` 返回点），异常屏 `F6` 行追加
  `F7=[Wl+0x31F738] S=[Wl+0x31F578]`。

- **acpi128（11:34 实机照片）**：探针 `0x6740` 命中（`ELR 834C6740`，
  `PREV 52800020 8A0803EF` 即 `movz w0,#1; mov x15,x8` 之后）：
  `0x673c blr x15` 调用 0x28EE00 **已返回**。读数值：
  `F6 8374EE00 0`，`F7 FFFFF801D3287BA0`（`[Wl+0x31F738]`），
  `S FFFFF801CEF09000`（`[Wl+0x31F578]`）。
  静态确认 `0x1080` 是唯一最终转移跳板：`sp=[Wl+0x31F578]` →
  `bl 0x20de0`（整理 loader block `+0x20` 内存描述符链表、合并、清链、
  调 0x5f288/0x5f6d0/0x1c98d8/0x1ca2b0）→ `mov x0,x19; br x20`，
  其中 `x20 = [Wl+0x31F738]`（由 0x12c80 从某结构 `[x10+0x38]` 写入，
  是加载器 VA 空间代码地址），`x0 = loader block`。
  即 `0x6860 bl 0x1080` 就是 winload 把控制权交给内核/交接代码的最后一跳。
- **acpi129（已构建，FD `b2b95d48…`，镜像 `6cba6309…`）**：探针放在
  `0x6860`（`bl 0x1080`，原指令 `0x97FFEA08`），验证清理调用后能否到达
  最终转移。

- **acpi129（11:39 实机照片）**：探针 `0x6860` 命中（`ELR 834C6860`，
  `PREV F9407908 F9006909`）→ 到达最终转移调用 `bl 0x1080` 前。
  到这里 winload 的 EBS、SVAM、页表切换、boot-entry 迭代、收尾回调全部通过。
- **acpi130（已构建，FD `49a894bf…`，镜像 `f21d594a…`）**：删除故障探针，
  让 `0x1080` → 0x20de0（内存描述符收尾）→ `br [Wl+0x31F738]`
  （acpi128 时为 `FFFFF801D3287BA0`）真正执行，观察进入内核或异常。
  其余补丁保持不变（OPT NF、SVAM 重定向、NOP 0x173D4、EBS 末尾 LocalSwitch(D)）。

- **acpi130 实机结果**：无红屏异常、画面停留在 EBS 诊断屏（与 acpi129 前相同），
  说明最终跳板方向没有同步异常可见，但也没有进入可见的内核画面——怀疑卡死
  在 `0x1080` 之后：`mov sp,[0x31F578]` 换栈后 `bl 0x20de0` 若栈/代码在
  当前页表下未映射，异常入口又会用同一个 SP 压栈 → 双重异常静默死循环。
  另一个可能是 0x20de0 内部（PTE_BASE 遍历/描述符合并）或 `br F7` 后卡住。
- **acpi131（已构建，FD `e9785471…`，镜像 `76e4bc1d…`）**：
  1) 故障探针放在 `0x1098`（`0x1094 bl 0x20de0` 返回后的 `mov x0,x19`，
     原指令 `0xAA1303E0`）；
  2) EBS 时用 ProbeD 对 `F7=[Wl+0x31F738]`、`S=[Wl+0x31F578]`、
     `PTE_BASE VA 0xFFFFF6FB7DBEDF68` 分别在上下文 D 和内核配置
     （TCR=0x15B5513511, SCTLR=0x30D0595D, MAIR=FFBB4400,
     TTBR0/1=[0x31F458]/[0x31F460]）下做 AT 探测，屏幕 (1400,400) 起画
     `ATD xyz ATK xyz` / `F7V … S …` / `KPA …`。

- **acpi131 实机结果（两张照片 11:49）**：
  - 右侧新增诊断 `ATD 000 ATK 000`：F 位 0 = **全部翻译成功**
    （PAR 的 ATTR=0xFF 在 bits63:56；PA=PAR bits51:12）：
    `S`(0xFFFFF802E5FE9000) → PA `0x0A6C89000`；
    `F7`(0xFFFFF802EA487BA0) → PA `0x8A5A87000`（高 DRAM 34.5GB 窗口）；
    `PTE_BASE VA 0xFFFFF6FB7DBEDF68` → PA `0x81AEA000`（正好是页表根页）。
    上下文 D 与内核配置（TCR=15B5513511/SCTLR=30D0595D）下都成功。
  - 屏幕上出现蓝色四格 **Windows 徽标**（位于我们文字右侧；之前的照片只拍了
    屏幕左半，所以没看到）。该徽标是 EBS 前 bootmgr/winload 画的启动徽标，
    不代表内核已启动。
  - 绿字 `FP 1098` 被 `MB0` 行遮挡但确实存在（纯绿通道可分离出来）——
    探针已安装。因此 acpi131 很可能执行到了 0x1098 并触发 UDF，但异常处理
    在 `0x1088 mov sp,S` 之后使用 loader VA 栈 S；handler 切回固件世界后
    SP 仍指向 S（TTBR1=0，固件世界不可翻译）→ 压栈再次 fault → 双重异常
    静默死循环（无红屏）。这同时解释了“停在诊断屏”。
- **acpi132（已构建，FD `2cf70321…`，镜像 `048184fd…`）**：
  异常向量跳板（VBAR+0x200/+0x380）新增指令：先 `movz/movk x17,#mExcStackTop;
  mov sp,x17` 切到驱动 BSS 里的 32KB 静态栈，再 `br ExceptionMarker`。
  这样即使异常发生在换栈后的 S 上也能正常切回固件世界画红屏。
  探针保持在 0x1098（验证 `0x20de0` 返回）。

- **acpi133（12:03 照片）**：探针 `0x1080` 命中（`ELR 834C1080`），证明异常
  向量新跳板（先切 `mExcStack` 静态栈）工作正常；`ATD 111 ATK 111` 全部成功
  （改成 1=成功），`KPA A6C89 8A5A87 81AEA`；
  `MST D1 K1 F1 ED70B0060 D70B0000` → `mExcStack` 在 D / 内核配置 / 固件世界
  都映射成功（PA 0xD70B0000）。
- **acpi134/135/136（12:06 / 12:09 / 12:13 照片）**：探针依次推进：
  - `0x20ECC`（页表遍历+TLBI 之后）未命中
  - `0x20EA8`（第一段链表循环之后）命中（`ELR 834E0EA8`）
  - `0x20EC8`（`bl 0x1ca2b0` 前，0x1c98d8 返回后）未命中
  ⇒ 卡在 `0x1c98d8` 页表遍历内部。
- **acpi137（12:20 照片）**：探针 `0x1C9948`（回调 0x20cc0 返回后）命中
  （`ELR 83689948`，base+0x1C9948，`R23 FFFFFF6FB7DBED000`，`R22 834E0CC0`）
  → 首次回调正常返回；卡在后续递归遍历（`0x1c98d8` 从 PTE_BASE[0x1ED]
  起逐层扫 512 项，每个 present 项递归 4 层；自映射/密集页表使遍历量爆炸）。
- **acpi138（12:24 照片）**：把 `0x20ec4` 的 `bl 0x1c98d8`（0x9406A285）
  NOP 跳过该遍历 + 探针 `0x1098` → **命中 `ELR 834C1098`**：`0x20de0`
  返回，成功到达 `mov x0,x19; br x20` 前。
- **acpi139（已构建，FD `2a0b4ebd…`，镜像 `be65ff1c…`）**：保留 NOP 跳过
  `0x1c98d8`，删除所有故障探针，让 `br x20`（跳 `[Wl+0x31F738]` F7，
  PA≈0x8A5A87000）真实执行，观察是否进入 Windows 内核。

### 进入 ntoskrnl（acpi139-145）

- **acpi139**：保留 NOP 跳过 `0x1c98d8`、无探针，`br x20` 真正执行。屏幕仍为
  诊断屏+徽标（徽标为 EBS 前 bootmgr 绘制），无红屏。核对 `F7V=FFFFF80388487BA0`：
  减去 ntoskrnl 入口 RVA `0xA87BA0` 得到基址 `FFFFF8037DC00000`，
  **F7 就是 ntoskrnl.exe 入口点**。
- **acpi140**：新增 `NFW` 行：用 ProbeD 探测 F7 物理页在固件身份映射下可读
  （`NFW 1 8A5A87000 D503237F A9BD53F3 A9015BF5 F90013F7`），4 字与离线
  ntoskrnl 入口完全一致 → 可以通过物理地址给 ntoskrnl 下断点。
- **acpi141**：EBS 时把 ntoskrnl 入口首指令（`0xD503237F`）改成 `udf #0`。
  红屏出现但 `ELR D7090F5C` 是我们 handler 的二次 fault：handler 切回固件世界后
  `ProbeFaultImage` 读高 VA ELR（`0xFFFFF80040E87000`）而固件 TTBR1=0 不可映射。
  这反过来证明 ntoskrnl 入口 UDF 已触发。
- **acpi142**：handler 对 `ELR >= 0xFFFF000000000000` 跳过 ProbeFaultImage/Prev
  读取，画 `FA high <elr>`。红屏干净命中 `ELR FFFFF8003EE87BA0`（= F7V，
  ntos 入口），**内核入口断点确认生效**。
- **acpi143**：断点推进到 ntos `RVA 0xA87D24`（`mrs x8,daif`，在
  `bl 0xa9d7a0(-1)`、`bl 0xa89728`、`bl 0xa9d7a0(0)` 之后）；`NT A87D24
  D53B4228 8A5A87024 / NTP OK 0` 显示已写入，但无红屏 → 未到达。
- **acpi144**：断点提前到 `RVA 0xA87CC4`（第一个 `bl 0xa9d7a0(-1)` 返回后）
  → 命中（`ELR FFFFF8011CA87CC4`，`R23 FFFFF8011CE0980` 等）。所以第一个
  `0xa9d7a0(-1)` 返回了，卡点在 `0xa89728` 或第二个 `0xa9d7a0(0)`。
- **acpi145（已构建，FD `008340c1…`，镜像 `5fa22d78…`）**：断点 `RVA 0xA87CE0`
  （`bl 0xa89728` 返回后的 `mrs x8,daif`，字 `0xD53B4228`）。

## 2026-12-15 下午：进入 ntoskrnl → AMU 内核补丁 → WinPE 转圈 + 蓝屏 0x1E

### winload 最终跳板（acpi130–139）

- acpi130–137：在 `0x1080` 最终跳板（`sp=[Wl+0x31F578]; bl 0x20de0; mov x0,x19;
  br x20`）里逐段排查：
  - `0x1080` 入口命中；`0x20de0` 第一段链表循环通过；卡在 `0x1c98d8`
    页表遍历（首回调返回后递归异常耗时/爆炸）。
  - 处理：EBS 时把 `Wl+0x20EC4` 的 `bl 0x1c98d8`（`0x9406A285`）NOP 跳过；
    之后 `0x20de0` 正常返回，命中 `0x1098`。
- **F7 = `[Wl+0x31F738]` = `ntos_base + 0xA87BA0` = ntoskrnl 入口点**
  （`pacibsp` 开头；`NFW` 行确认物理页首字与离线 `ntoskrnl.exe` 入口完全一致：
  `D503237F A9BD53F3 A9015BF5 F90013F7`）。
- acpi139–142：通过固件身份映射读/写 ntos 物理页下断点（先改入口 UDF 验证），
  handler 对高 VA ELR 跳过 PE 扫描（避免 handler 二次 fault）。

### ntoskrnl 内逐调用定位（acpi143–157）

逐断点确认 `0xa87ba0` 入口函数与 `0xa89728` 大函数内各调用正常返回
（`0xa87cc4`、`0xa89868`、`0xa898d8`、`0xa898fc`、`0xa8991c`、`0xa899a8`、
`0xa899c8`、`0xa87ce0`、`0xa87d24`、`0xa87d48` 等），并发现：
- `0x140509190` 会执行 `msr spsel,#0`（切 SP_EL0）并把 `VBAR_EL1`
  设为内核自己的向量表 `ntos_base + 0x629800`（SP0 同步槽在 `0x629800`，
  IRQ 槽 `0x629880`/`0x629A80`）。异常向量安装因此同时补了 SP0 槽
  （`VBAR+0x000/+0x180`）并准备 `mExcStack` 静态栈。
- **真正卡点（acpi157）**：`ntos RVA 0x48C0F8` 的 `mrs x8, amcntenset0_el0`
  （AMU 寄存器）在 Gunyah 下触发未定义异常（ESR 2000000），对应一加参考项目
  `WindowsBoot` 的 **“AMU kernel patch”**。ntoskrnl 中 AMU 指令仅 3 条：
  `0x48C0F8`（amcntenset0_el0）与 `0x49E7A4/0x49E7AC`（amuserenr_el0）。
- **AMU 绕过补丁**（EBS 时经物理页写入）：
  - `RVA 0x48C0F4`：`cbz w8, skip`（0x340000C8）→ `b skip`（0x14000006）
  - `RVA 0x49E7A0`：`tbz w8,#8, skip`（0x36400088）→ `b skip`（0x14000004）

### 内核跑起来与 PPI 27（acpi158–159）

- acpi158（加 AMU 两处补丁）：内核继续执行，并收到 **INTID 0x1B = 27 =
  GTDT 虚拟定时器 PPI 27** 的中断；被中断时内核 ELR 相对 ntos 基址
  RVA `0x213A38`。此前调试期留在 VBAR 的 `IrqHandler` 在内核页表下写
  帧缓冲导致 data abort（不是内核本身问题）。
- acpi159 把 `IrqHandler` 改为记录 `ELR/IAR` 后主动 UDF：确认
  `R21=0x123`、`R20=0x1B`（PPI27）、`R19=内核 ELR`，证明内核已正常运行。

### 里程碑：acpi160（转圈 + 蓝屏 0x1E）

- acpi160：**不再 NOP 内核 VBAR**（还原本内核在 `0x5091A8` 设 VBAR），
  移除所有 ntos 探针，只保留：
  1. NOP `Wl+0x20EC4` 跳过 `0x1c98d8`；
  2. ntos AMU 两处补丁（`0x48C0F4`、`0x49E7A0`）；
  3. 其余既有 winload/EBS 修补。
- **实机结果（2026-12-15 14:44）**：Windows 徽标 + 旋转转圈动画出现，
  随后进入 Windows 错误界面：
  `Your device ran into a problem and needs to restart.`
  `Stop code: KMODE_EXCEPTION_NOT_HANDLED (0x1E)`
- 指纹：FD `302c569157ea108e36e87fce0b651ef4da4c6030e391766f547a223923aef923`；
  合体镜像（seq=160,target=1）`5f033384d7854af05e72c1d251fd21e240b8b249241ce567ed49741eb1bf907e`。
  用 `repro/uefi/mojitoProductPkg` 的 acpi160 快照重建已复验 FD/镜像
  sha256 逐字节一致。
- 复现材料：`repro/uefi/mojitoProductPkg/`（EbsMarkerDxe + AcpiTables）、
  `repro/uefi/stages/woa-acpi160-bsod.md`、`repro/uefi/patches/`
  （新增 `mu-secureboot-multi-fs.patch`）。

### 遗留与后续尝试（acpi161–163）

- 目标是抓 0x1E 的同步异常现场（ELR/ESR/FAR）：
  - acpi161：保留旧 VBAR（NOP 3 处 `msr vbar_el1`）+ 吞掉 PPI27（EOI +
    推迟 CVAL）→ 停在诊断屏，未到异常。
  - acpi162：混合 VBAR（IRQ 槽跳 Windows 的 `0x629880`/`0x629A80`，sync 槽
    仍归我们的红屏 handler）；IRQ 跳板用 x16 → 会污染被中断代码的 x16 →
    停在诊断屏。
  - acpi163：改用 x18 做 IRQ 跳板（x18 是 AArch64 保留寄存器，Windows 异常入口
    不保存它）→ 仍停在诊断屏；怀疑 NOP `0x509468`/`0x62ABEC` 或混合 VBAR
    路径细节仍影响内核。
- 下一步：回到 acpi160 基线（可正常到蓝屏 0x1E），改用其他手段取 bugcheck
  现场（例如在 ntos bugcheck 路径下断点，或只拦截内核同步向量而让 IRQ
  完全走 kernel VBAR 表）。

## 2026-12-15 下午：0x1E 定位与 WinPE Setup 里程碑（acpi164–175）

### ntoskrnl bugcheck 现场打印（acpi164–172）

- acpi164–166 尝试在 ntos bugcheck 路径（KeBugCheckEx RVA `0x25D380` /
  bugcheck 核心 RVA `0x25C650`）挂钩，但 trap 代码/栈在低地址驱动区，内核最终
  页表下不可访问 → 卡在转圈。
- acpi167 用改写 `mov w0,#0x1e` 多处候选点的办法找现场；acpi168 把 7 个候选点
  分别改成不同停机码（0x3B/0x50/0x7E/0x139/0x0A/0x1A/0x35），实机蓝屏显示
  `KERNEL_SECURITY_CHECK_FAILURE (0x139)`，确定真正的 0x1E 调用点在 ntos
  RVA `0x26B9E0`（`ldrsw x1,[x19]; ldp x3,x4,[x19,#32]; ldr x2,[x19,#16];
  mov w0,#0x1e; bl KeBugCheckEx`，x19 指向 EXCEPTION_RECORD）。
- acpi169 改为把一段位置无关的打印桩写入 ntos `.text` 零间隙 RVA `0x6211C0`
  （0xE41 字节对齐空隙，位于向量 thunk 表 `0x622000` 之前），并让 bugcheck
  核心 `0x25C650` 首指令 `b 0x6211C0`。桩通过 `BL` 调 ntos 自身的
  `InbvEnableDisplayString(1)` / `InbvDisplayString` 打印
  `BUGCHECK/C/P1..P5/LR`，全部指令相对 ntos 基址固定偏移。
- **acpi169 实机结果**：屏幕打印
  `C 000000000000001e`、`P1 ffffffffc0000005`、`P3 0`（读）、
  `P4 00000000d785e398`、`LR fffff800f745d394` →
  ntos 基址 = `LR - 0x25d394 = fffff800f7200000`；P2（出错指令地址）在
  `fffff800f3d7a52c`，低于 ntos 基址，说明是另一个映射镜像。
- acpi170 增加 P2 附近 8 个指令字和 `PsLoadedModuleList` 查找；P2 附近指令为：
  ```
  P2-0x10 ldrb w8,[x8,#0x360]
  P2-0x0c tbz  w8,#0,skip
  P2-0x08 adrp x8, ...
  P2-0x04 ldr  x8,[x8,#0x440]   ; 取出 0xd785e298
  P2      ldr  x8,[x8,#0x100]   ; 读 0xd785e398 -> 0xC0000005
  P2+4    cbz  x8,skip
  ```
  模块链表遍历打印 `MNF`（未找到；P2 不在 Windows 模块链表中）。
- acpi171 增加 `HF` 打印与向下 PE 头扫描；因打印 `HF` 调用
  `InbvDisplayString` 破坏了 caller-saved 的 x9/x10，链表遍历用坏指针再次
  fault → 递归 bugcheck 死循环（录屏中文字快速滚动叠加）。
- acpi172 修复：链表头/指针存 callee-saved 寄存器；所有链表项和扫描页访问前
  用 ntos 导出的 `MmIsAddressValid`（RVA `0x3b26e0`）保护；查到模块后直接
  打印并 spin。实机输出：
  - `PB fffff80303749000`、`PS 0000000000060000`、`PNE`；
  - P2-PB = `0x1152c`，与固件驱动 **`VariableRuntimeDxe.efi`**（SizeOfImage
    `0x60000`，map 中 RVA `0x1152c` 为 `AcquireLockOnlyAtBootTime`）逐字节匹配，
    源码该分支为：
    ```c
    if (AtRuntime()) {
      FvbInstance = mVariableModuleGlobal->FvbInstance; // +0x100
      ...
    }
    ```
    对应全局 `mVariableModuleGlobal`（RVA `0x30440`）当前值为物理低地址
    `0xd785e298` → 读 `0xd785e398` 触发访问违例。
  - 结论：**Windows 内核已经跑到调用 UEFI 变量 runtime service**；因为之前
    固件 `SetVirtualAddressMap` 被跳过，`VariableRuntimeDxe` 的
    `VirtualAddressChange` 回调没有运行，`mVariableModuleGlobal` 等内部指针
    仍为物理地址，而代码已被 winload 映射到高地址运行 → 0x1E。

### 修复 UEFI SetVirtualAddressMap 转发（acpi173–175）

- 回看固件 `MdeModulePkg/Core/RuntimeDxe/Runtime.c` 的
  `RuntimeDriverSetVirtualAddressMap`：它需要依次发出
  `EVT_SIGNAL_VIRTUAL_ADDRESS_CHANGE` 事件（各 runtime 驱动用
  `ConvertPointer` 把内部指针由 PhysicalStart 换成 VirtualStart）、
  `PeCoffLoaderRelocateImageForRuntime` 重定位 runtime 镜像、再把 gRT/gST
  条目转换为虚拟地址。
- acpi173：打开 `SVAM_FORWARD=1`，加 `CallSvamFw` 把栈切到驱动内 32KB
  `mSvamStack`（winload 的栈在 loader VA，固件世界不可访问），切到固件页表
  世界调用原 SVAM，返回后切回 loader 上下文。实机卡徽标；照片 `SVH` 行显示
  `SVH D708370C D708370C` —— EBS 重装钩子时把已经是 `HookedSvam` 的
  `gRT->SetVirtualAddressMap` 又赋给 `mOriginalSvam`，导致 **HookedSvam 递归
  调用自己**。
- acpi174：仅当 `gRT->SetVirtualAddressMap != HookedSvam` 时才更新
  `mOriginalSvam`，保留驱动入口保存的原始 `RuntimeDriverSetVirtualAddressMap`；
  并在固件世界调用前后画 `SV1`/`SV2` 标记。实机进入红屏异常：
  `EXC ESR 96000004`（translation fault level 0）、`ELR D76D0274`、
  `FAR FFFFF801D3921770`（loader VA）—— 固件 SVAM 在固件页表世界直接访问
  winload 传进来的 `VirtualMap`（位于 loader VA）导致缺页。
- acpi175：在 `HookedSvam`（仍在 loader 上下文 D）中先把 `VirtualMap` 按
  `MemoryMapSize` 复制到驱动 BSS 低地址缓冲 `mSvamMapCopy`（64KB，固件/loader
  两个页表世界都映射）并 `CleanCache`，再把副本传给固件 SVAM；其余不变。
- **acpi175 实机结果（`IMG_20261215_165331.jpg`）**：旋转转圈走完，进入
  **Windows Setup 界面**（语言/时区/键盘选择窗口）—— WinPE 完整启动到 GUI！

### 精确指纹

- FD `SILICIUM_UEFI.fd`：`eb2d24c532726d2b76eb5e564e3d68a334679ae646c4596533f3d6f665a8a030`
  （3,145,728 B）
- 合体 BOOT 镜像（seq=175,target=1）：`4778ac3ec5b18ecc86dea707738b2b564a203e993cf8a77099555af9ddad285e`
  （100,663,296 B）
- `EbsMarkerDxe.c` 快照：`d3e0a1f743a9fba4b45fc0523d6b8d86b87609aefa319786fcfac568a46434cc`
  （重建 FD 已验证逐字节一致 `eb2d24c5…`）
- 从零复现文档与步骤：
  `repro/uefi/stages/woa-acpi175-winpe-setup.md`

## 2026-12-15 晚间：WinPE Setup 触屏里程碑（WOA 驱动线）

WinPE 的 Setup 语言/时区/键盘选择界面现已可用**触屏点击**。这一阶段与
acpi175（WinPE 启动到 Setup GUI）衔接，验证了在 Windows PE 内驱动
Novatek NT36536E 并把触摸事件送进安装程序窗口的完整链路。

### 实现

- **WDM 驱动 `mojito_touch.c`（ARM64，Windows PE）**
  - `IoCreateDevice` 控制设备 `\Device\MojitoTouch`，创建
    `\DosDevices\MojitoTouch` 符号链接，支持 demand-start 服务加载
  - 映射 TLMM 6 个引脚：GPIO48/49/50/51（MISO/MOSI/CLK/CS）、GPIO161
    （reset）、GPIO162（IRQ）；引脚驱动/上下拉与 Linux DTS/UEFI PinsWrite
    对齐（48/49 drive2 pull-down，50 drive6 pull-down，51 drive4 pull-up）；
    GPIO 位操作 SPI mode 0
  - 启动时拉 GPIO161 复位脉冲（高 10 ms / 低 60 ms），移植 UEFI
    `MojitoTouchProbe.c` 的 `PianoNvtParseImage` / `DownloadAttempt` /
    `Phase3Recover`，下载 `novatek_ts_38_new_fw.bin` 的 253,952 B 固件
    （按级联头写 ILM/DLM、HW CRC、BootRdy，轮询 reset state 0xA0..0xAF）
  - 运行中检测连续 `0xFD/0xFE` 帧（>10 帧）自动重新复位+下载（WDT 恢复）
  - 读 `EVENT_BUF=0x130900`（122 字节，数据从 `rx[2]` 起，校验
    `sum(point[1..64])+point[65]==0`），解析 16-bit 大端十分之一像素坐标
    （`rawX=(p1<<8)|p2`、`rawY=(p3<<8)|p4`，/10 后映射
    `display X=rawY`、`Y=2559-rawX`）
  - 通过 `IOCTL_MOJITO_GET_TOUCH` 导出最新触点；保留 framebuffer 7 色状态
    标记与 `Services\mojito_touch\Status` 诊断注册表值
- **用户态 helper `mjt_init.exe`（ARM64，无 CRT）**
  - 放在 WinPE `SYSTEM\Setup\CmdLine`（**不是 winpeshl.ini**；Setup 的
    CmdLine 原本直接是 `X:\sources\setup.exe`，winpeshl.ini 根本不会执行）
  - 启动时把内嵌自签测试证书加入 LocalMachine 的
    `ROOT`/`TrustedPublisher`/`TestSignRoot`，启动 `mojito_touch` 服务，
    然后 `CreateProcessW` 拉起 `X:\sources\setup.exe`
  - 后台线程轮询 IOCTL，单指按下/抬起通过 `SendInput` 注入鼠标点击
- **镜像与配置**
  - `boot.wim` index 2 替换 `Windows\System32\config\SYSTEM`（新增
    `ControlSet001\Services\mojito_touch`：Type=1/Start=3/ErrorControl=1/
    Group=Base；`Setup\CmdLine=X:\Windows\System32\mjt_init.exe`），并加入
    签名驱动 `Windows\System32\drivers\mojito_touch.sys` 与
    `Windows\System32\mjt_init.exe`
  - BCD 两个 Setup 启动对象开启 testsigning（`16000049=1`）和
    DisableIntegrityChecks（`16000048=1`）、HypervisorLaunchType=0
  - ESP 镜像原地扩展链替换 `/sources/boot.wim` 与
    `/EFI/Microsoft/Boot/bcd`

### 调试中确认的关键事实

- **Novatek 固件格式字节偏移**：Linux `nvt_get_fw_info()` 的 `buf[0]` 是
  命令字节 `0x78`，所以 `buf[13]` 对应寄存器偏移 **12**；本机固件偏移 12
  为 `0xF1`（16-bit 报告），偏移 13 是 `fw_type=0x01`。最初读成偏移 13，
  把 16-bit 坐标错误按 12-bit 解包，导致点击坐标完全随机（典型乱值
  `lastX=256 lastY=1802`、`downs=97` 反复乱点）。
- **触摸固件 WDT**：Windows PE 启动后 IC 会进入 WDT 态，帧前 6 字节全
  `0xFD/0xFE`（诊断版实测 `Frames=1332 Ok=121 Bad=1211`）。直接写
  framebuffer toggle 像素无效；移植 UEFI 的复位+固件重下载后恢复正常
  （`FwDl=0x00000000 att=1 rec=1 ver=0x20 rst=0xA1`，后续
  `Frames=1144 Ok=1133 Bad=11 TF=180`，自动恢复一次后稳定）。
- **VHF 在 WinPE 非 PnP 设备上失败**：`vhfkm.lib` 的 `VhfCreate` 调
  `IoGetLowerDeviceObject(DeviceObject)` 返回 NULL（创建 WDM 设备没有
  `vhf.sys` lower filter 设备栈），返回 `0xC000000D`
  (`STATUS_INVALID_PARAMETER`)。也验证了 `vhf.sys` 在 WinPE 中存在但属于
  KMDF PnP 驱动，需要 INF `LowerFilters=vhf` 或 HID minidriver 路线。
- **SendInput/SetCursorPos 可用**：预测试框显示 `SetCursorPos(200,200)`
  与 `SendInput move` 返回 1，`GetCursorPos` 随之变化；WinPE session 0
  交互桌面可接收注入点击（鼠标指针可能不可见）。
- **WinPE Setup 的启动链**：`SYSTEM` hive `Setup\CmdLine` 直接是
  `X:\sources\setup.exe`，不经过 `winpeshl.exe`；必须改 CmdLine 才能让
  helper 在 Setup 之前运行。
- **诊断版自测框**：带 20s 自测框/10s 结果框和 1px 窗口动画的里程碑镜像
  `esp_touch_fwdl.img` 在自测框上点击未关闭，但随后进入 Setup 界面时触屏
  可点击（用户实机确认）。干净版已去掉自测框和动画；确切原因未单独复现。

### 精确指纹

- 里程碑触摸 ESP `esp_touch_fwdl.img`（实机 Setup 可点击，含诊断框）：
  `2f66be8eecddb836ba68e42d523d920f53f431b36061e01fad7281a4f790c6a0`
- 干净版 `esp_touch_setup.img`（无诊断框/动画）：
  `532bef4a146c04bf2f549bc8705ba37f1a7fb9e38278e835d49092d48c9137c6`
- 签名驱动 `mojito_touch.sys`：
  `161769a6882f891af96245341256597d35ab81a18b7c623774a3950dc87cd451`
- 干净 helper `mjt_init.exe`：
  `09a556aef63e3cbc741465076c99db9ad84a767df3646685f2c6b981f2629364`
- 触摸固件 `novatek_ts_38_new_fw.bin`（厂商二进制，不随仓库分发）：
  `56b3b2c312ba57336c88070814fa28ff0f4cf5512e097bc24b6472d3e6382e92`
- 补丁后 BCD（20 KiB）：
  `4f182470d54127c4e14eb9dec96386f69b6ebcb8b3e098f714c667f8182c4f78`

从零复现源码/脚本（固件 blob、WinPE/WDK 依赖由使用者自备）：
`repro/woa/touch-winpe/`；阶段存档：
`repro/uefi/stages/woa-touch-winpe-setup.md`。

## 2026-12-15 深夜：ACPI UFS0 与 Windows 存储驱动定位（历史阶段；后续已打通）

**目标**：让 WinPE / Windows 安装程序识别内部 UFS（`\\.\PhysicalDrive0`），
这是 WinPE Setup 之后安装 Windows 的前置条件。**当时状态：尚未打通**，在
定位驱动启动时冻结的位置；后续 ufs18–ufs27 已打通 UFS 并离线安装 Windows 11
Pro 26200 到登录界面（见本页“2026-12-16 下午：Windows 11 Pro 26200 离线安装”
与 [`woa-windows-offline-install.md`](../repro/uefi/stages/woa-windows-offline-install.md)）。
诊断 helper 源码与实验指纹快照见
[`repro/woa/ufs-winpe/`](../repro/woa/ufs-winpe/README.md)；ACPI 节点复现见
[`repro/uefi/stages/woa-acpi177-ufs-acpi.md`](../repro/uefi/stages/woa-acpi177-ufs-acpi.md)。

### 1. 路线选择：SWD 软件设备失败 → 改 ACPI UFS0 节点

最初尝试用 `SwDeviceCreate("SWD", "HTREE\\ROOT\\0", ...)` 造软件 PnP 设备，
硬件 ID 写 `ACPI\MJT8750`（自研 `mojito_ufs.inf`）或 `ACPI\QCOM24A5`
（inbox `storufs.inf`）。结果：

- INF 可安装，服务键创建成功；
- 自研驱动 `DriverEntry` 能执行并写入 `mojito_ufs\Status` 的
  `Entry=1 InitStatus=0`；
- 但设备启动失败：`prob=31`（`CM_PROB_FAILED_ADD`），
  `ProbStatus=0xC000000E`（`STATUS_NO_SUCH_DEVICE`）；
- inbox `storufs` 在同样 SWD 设备上也得到同样的 prob/平台错误
  （`bind svc=storufs`），说明不是驱动代码问题，而是 Storport miniport
  不接受 SWD 总线设备。

因此改用真实 ACPI 总线设备：在 `Dsdt.asl` 增加 `Device (UFS0)`：

- `_HID = "MJT8750"`（先用 `QCOM24A5` 的 acpi176 会让 inbox `storufs`
  在 WinPE 启动阶段自动绑定并卡死在转圈/黑屏，弃用）
- `_UID=0`、`_CCA=1`、`_S0W=3`、`_STA=0x0F`
- `_CRS`：`Memory32Fixed(ReadWrite, 0x01D84000, 0x00031000)` +
  `Interrupt(ResourceConsumer, Level, ActiveHigh, Exclusive) { 297 }`
  - MMIO 长度 0x31000 = sm8750 DT `ufs@1d84000` 的 `0x3000` + mcq
    `0x1da0000/0x15000` 并集（0x1D84000..0x1DB5000）
  - GSI 297 = DT `GIC_SPI 265` + 32

acpi177 指纹：

- `Dsdt.asl`：`82e5acb822dbd6f526730d0f199a303766644e71247da0cdbd06bedb09bad3fa`
- FD `SILICIUM_UEFI.fd`：`8ad538f2921711d7b0dc6a1e3c6c47dc0caba973f19bf9466b5c2f9589602d6f`
- 合体 BOOT（seq=177,target=1，写完请求页）：
  `af0195c507844df87fe800a28ed63879d2d2ef3bc87b1eea4ee9fe7df3453f20`

### 2. WinPE helper 的诊断流程与实测

`mjt_init.exe`（WinPE `SYSTEM\Setup\CmdLine`）在 touch 里程碑基础上叠加 UFS
诊断（源码快照 `repro/woa/ufs-winpe/src/mjt_init.c`）：

1. 弹 `mjt UFS stage1 (auto close 5s)`：证明 WinPE 用户态/helper 正常
   （实测 `CI=0x00280203 TS=1 cert=1/1/1`）。
2. 枚举设备并弹 `mjt UFS pre (auto close 8s)`：
   - acpi177 实测：`prob=28`（`CM_PROB_FAILED_INSTALL`）、
     `ProbStatus=0xC0000490`（`STATUS_PNP_NO_COMPAT_DRIVERS`）、
     `found=ACPI\MJT8750\0`、`hwid=ACPI\MJT8750`、`PD0 err=0x2`（无盘）、
     `copy=1`（`SetupCopyOEMInfW` 成功）。
   - `prob=28/0xC0000490` 是未安装对应驱动时的正常状态。
3. 后台线程执行
   `UpdateDriverForPlugAndPlayDevicesW(0, L"ACPI\\MJT8750", inf, 0x5, &reb)`；
   主线程等待 8 秒后**不调用 SetupDi/CM API**（避免被 PnP 锁阻塞），直接读
   `Services\mojito_ufs\Status` 并弹 `mjt UFS post-probe (auto close 20s)`。
4. 实测（ufs11，驱动里带 `UfsFbMark` 帧缓冲映射）：
   - `install thread done=0`（UpdateDriver 8 秒仍未返回）
   - `SvcReg rc=0`、`svcKey rc=0`、`Img=type2`（REG_EXPAND_SZ）、`Start=0`、
     `sys file sz=0x6218`（驱动文件确实在）
   - `UfsReg rc=0`、`Entry=1`、`InitStatus=err2`（缺失）→ **DriverEntry
     已进入，但没走到 `StorPortInitialize` 返回后的 `InitStatus` 写入**
   - SetupAPI 日志尾：最后停在
     `Install Device: Starting device ACPI\MJT8750\0`
   - 帧缓冲未看到白色标记块。
5. 对照实验（ufs12）：去掉驱动里全部 `UfsFbMark`/`MmMapIoSpaceEx` 调用，
   增加 `Stage=1`（`Entry` 后）/`Stage=2`（`StorPortInitialize` 前）注册表
   标记，helper 打印 `Stage=`。结果：**post-probe 完全不出现**（pre 框关闭后
   系统硬冻结）。说明：
   - ufs11 中 Entry 后的 `MmMapIoSpaceEx`（帧缓冲映射）会阻塞 DriverEntry
     （系统仍活着，所以 post-probe 能显示）；
   - 去掉它后驱动继续进入 `StorPortInitialize`/PnP 设备启动，随即触发
     硬冻结。
6. 当前判别实验（ufs13）：`HaotianUfsFindAdapter` 入口写 `FaStep=0x99` 后
   立即 `return SP_RETURN_BAD_CONFIG`（不碰 ConfigInfo、不调
   `StorPortGetDeviceBase` / `StorPortGetUncachedExtension`、不读 UFS
   MMIO、不进 `HwInitialize`）：
   - 若 post-probe 出现并显示 `Entry=1 Stage=2 InitStatus=0 FaStep=153`
     → `StorPortInitialize`/AddDevice/StartDevice 正常，冻结在 FindAdapter
     后半段或 HwInitialize（优先怀疑首次 MMIO 读 UFS 寄存器）；
   - 若仍无 post-probe → 冻结在 `StorPortInitialize`/AddDevice/StartDevice
     或 PnP 资源分配，与 UFS MMIO 无关。
   - **ufs13 实测结果（2026-12-15 22:55）**：post-probe 正常出现：
     - `install thread done=1 ret=1 err=0`（`UpdateDriverForPlugAndPlayDevicesW`
       成功返回）
     - `CM rc=0 st=0x01802400 prob=10`（`CM_PROB_FAILED_START`），
       `ProbStatus=0xC0000182`（`STATUS_DEVICE_CONFIGURATION_ERROR`，
       对应我们主动返回的 `SP_RETURN_BAD_CONFIG`）
     - `bind svc=mojito_ufs`、`drv={4d36e97b-e325-11ce-bfc1-08002be10318}\0001`
     - `UfsReg rc=0`、`Entry=1`、`Stage=2`、`InitStatus=0`、
       `FaStep=153`（`0x99`）
     - SetupAPI 日志：
       `Install Device: Starting device completed. 01:00:27.776` 后
       `Device not started: Device has problem: 0x0a (CM_PROB_FAILED_START),
       problem status: 0xc0000182`
     - **结论**：`StorPortInitialize`、AddDevice、StartDevice、PnP 资源分配、
       `HwFindAdapter` 入口全部正常；冻结点在 FindAdapter 后半段
       （`StorPortGetDeviceBase` / `StorPortGetUncachedExtension` /
       `StorPortGetPhysicalAddress`）或 `HwInitialize`。
   - **ufs14 实测结果（2026-12-15 23:30）**：恢复全量 `HwFindAdapter`，但在
     `StorPortGetDeviceBase` 成功（写 `FaMmioOk=1`、`FaMapBus`）后立即写
     `FaStep=0x98` 返回 `SP_RETURN_BAD_CONFIG`；post-probe 正常出现：
     - `UpdateDriver` 返回成功（`done=1 ret=1`），
       `prob=10 / ProbStatus=0xC0000182`
     - `Entry=1 Stage=2 InitStatus=0`
     - `FaStep=152 (0x98)`、`FaNb=1`、`FaBus=17`（ACPIBus）、
       `FaMmio=1`、`FaMapBus=15`（PNPBus）
     - `HwStep/HwErr/CAP...` 均缺失（按设计未进 HwInitialize）
     - **结论**：`StorPortGetDeviceBase` 映射 ACPI `_CRS` 资源正常（映射
       0x1D84000 起 0x31000，bus type ACPIBus→PNPBus 同 storufs 约定）。
   - **ufs15 实测结果（2026-12-15 23:36）**：恢复完整 HwFindAdapter（含
     `StorPortGetUncachedExtension`、`StorPortGetPhysicalAddress`、返回
     `SP_RETURN_FOUND`），`HwInitialize` 入口只写 `HwStep=1/HwErr=0x99`
     就返回 FALSE（不做任何 UFS MMIO 读）。**post-probe 未出现**（pre 框
     正常，之后系统冻结）。说明冻结点在：
     - `StorPortGetDeviceBase` 之后、`HwInitialize` 入口之前/返回 FALSE 的
       Storport 启动链路内：`StorPortGetUncachedExtension`、
       `StorPortGetPhysicalAddress`、返回 `SP_RETURN_FOUND` 后的 Storport
       资源/中断/队列初始化；或
     - Storport 对 `HwInitialize` 返回 FALSE 的处理路径。
     （`StorPortGetDeviceBase` 映射本身已由 ufs14 证明正常。）
   - **ufs16 实测结果（2026-12-16 09:50，新证书重建镜像）**：在
     `StorPortGetUncachedExtension` 成功后立即写 `FaStep=0x97` 返回
     `SP_RETURN_BAD_CONFIG`；post-probe 正常出现：
     - `Entry=1 Stage=2 InitStatus=0`
     - `FaStep=151 (0x97)`、`FaNb=1`、`FaBus=17`、`FaMmio=1`、`FaMapBus=15`
     - `prob=10 / ProbStatus=0xC0000182`
     - **结论**：`StorPortGetUncachedExtension(0x2B000)` 本身正常返回；冻结点在
       它之后（`memset(rawVa,0,allocBytes)`、`StorPortGetPhysicalAddress`
       或返回 `SP_RETURN_FOUND` 后的 Storport 启动链路）。
   - **ufs17 实测结果（2026-12-16 09:56）**：在 `memset`/对齐/
     `StorPortGetPhysicalAddress` 成功后写 `FaStep=0x96`、`FaDmaLo` 返回
     `SP_RETURN_BAD_CONFIG`；post-probe 正常出现：
     - `Entry=1 Stage=2 InitStatus=0`
     - `FaStep=150 (0x96)`、`FaDma=0xEE2C8000`（`3995893760`）、
       `FaMmio=1`、`FaMapBus=15`
     - `prob=10 / ProbStatus=0xC0000182`
     - **结论**：`StorPortGetUncachedExtension` 与
       `StorPortGetPhysicalAddress` 都正常返回；冻结点不在 FindAdapter
       的映射/分配/物理地址步骤。
   - **关键发现（2026-12-16）：`HwStorInitialize` 在 DIRQL 调用**。
     WDK 文档明确：`HwStorInitialize` 在 DIRQL 被 Storport 调用，耗时/
     可阻塞初始化应放到 `HwStorPassiveInitializeRoutine`（通过
     `StorPortEnablePassiveInitialization`/`StorPortNotification(
     EnablePassiveInitialization=0x1000, ...)` 注册，Storport 在
     PASSIVE_LEVEL 调用）。我们此前的诊断代码在 `HaotianUfsInitialize`
     （HwInitialize）里调用 `UfsRegDword`（`RtlWriteRegistryValue`）以及
     大量轮询/MMIO 初始化，**在 DIRQL 写注册表会直接冻结/崩溃**。这解释了
     ufs15（HwInitialize 入口只写注册表就 return FALSE）为何没有
     post-probe；之前沿 FindAdapter 后半段的二分走弯了路。
   - **ufs18（修复验证，已构建；后续实机验证通过，见 ufs19–ufs27）**：恢复全量
     FindAdapter 返回 `SP_RETURN_FOUND`；`HaotianUfsInitialize` 改为在
     DIRQL 只调用 `StorPortNotification(0x1000, Ext,
     HaotianUfsPassiveInitialize, &ok)` 并返回 TRUE；把原 HwInitialize
     全部逻辑（`HwPassive=1`、`HwStep/HwErr`、MMIO/队列/UFS 初始化）移入
     `HaotianUfsPassiveInitialize`，在 PASSIVE_LEVEL 执行。预期 post-probe
     能看到 `HwPassive=1` 与 `HwStep` 进度，甚至 `PhysicalDrive0` 出现。

### 3. 相关 UEFI UFS 交接事实（源码阅读记录）

`PianoUfsReadOnlyDma.c` 的 `PianoUfsExitBoot` 在 EBS 时调用
`HaltService()`：`Quiesce()` 停 legacy 队列（`UTRLCNR/UTMRLRSR` 等）并
清 `IE=0`（`Write(0x24,0)`）；同时保留 DMA/SMMU 映射与时钟
（`PianoUfsRetainClocks()`）。它没有清 HCE/关时钟，驱动 `HwInitialize`
预期 HCE=1 并重新托管队列。

### 4. 实验镜像指纹（作者机，2026-12-15）

| 产物 | sha256 / 说明 |
|---|---|
| `esp_touch_ufs10.img`（加 `Entry/Stage` 前的诊断） | `2103efc1a736245074df708bcbab97a600a623cac4eadef0f4de98c8088c0e9c` |
| `esp_touch_ufs11.img`（Entry 先于 FbMark/StorPortInitialize） | `99c7bfd9cb676bf4653ce8e8abf20917acd4b2300d3089e2c09e5b7cafa2bb66` |
| `esp_touch_ufs12.img`（去 FbMark，加 Stage=1/2；系统冻结） | `ff9ea6bdf52b8e3f6f27331c534d7183b03a31224ff2a56f2ff855d1781c7dea` |
| `esp_touch_ufs13.img`（HwFindAdapter 入口早返回判别） | `45c772a262895ddfb4720e586e598e978e263fa181ef75ef5a24f2390dae41c6` |
| `esp_touch_ufs14.img`（GetDeviceBase 后早返回判别） | `215a14404881e368d911dab1d19ac57f19e20c2b71b9fcc29c1c1c651b0541b6` |
| `esp_touch_ufs15.img`（HwInitialize 入口早返回；无 post-probe/冻结） | `f14ecb14a018f3a8a90cc107b23ec66b78db28970883b14527d50e06b1345180` |
| `esp_touch_ufs16.img`（UncachedExtension 后早返回；FaStep=0x97） | `a786ddb7316b8a15944a3ad80178cd678223a1883e74d9b7c20fe3ede3b83626` |
| `esp_touch_ufs17.img`（PhysicalAddress 后早返回；FaStep=0x96/FaDma=0xEE2C8000） | `a372c4c8a51f21163477cdb7b5e991218617c883bd11bc2ab8d0c6dd8350a3f0` |
| `esp_touch_ufs18.img`（HwInitialize→PassiveInitialize 修复；后续实机验证通过） | `65a58db07d4a6141351a757dac920ecdf9048ddc012f1412f78fe07a0590c1f9` |

（ufs3–ufs9 中间镜像、helper 版本与完整日志在作者机 `private/woa/`，不入库；
当前源码快照与构建步骤已收进 `repro/woa/ufs-winpe/`。）


## 2026-12-16 上午：UFS 驱动打通的根因与里程碑（acpi178 + ufs18）

- **passive initialization**：`HwStorInitialize` 在 DIRQL 调用，诊断/初始化的
  注册表写入不能在 HwInitialize 做；ufs18 通过
  `StorPortNotification(EnablePassiveInitialization=0x1000, ...)` 注册
  `HaotianUfsPassiveInitialize`，实际初始化在 PASSIVE_LEVEL 执行。
- **SMMU 根因**：SunUEFI 的 `PianoOwnedSmmu` 在 EBS 保留 UFS 的 SMMU domain；
  同 SoC 参考 `nx789j-woa/PLAN.md` 说明 apps SMMU `sCR0.USFCFG=1`
  （unmatched fault），UFS SID 0x60 的 CB 必须对 HLOS RAM 做 identity/bypass。
- **acpi178 修复**：`PianoOwnedSmmuRetainForExit()` 对 UFS 的所有 CB 保留
  SMR/S2CR 路由，改 `CBAR=0x1F000`、`CBA2R=1`、`SCTLR=0` 为 S1-off
  identity bank。补丁 `repro/uefi/patches/woa-ufs-smmu-identity.patch`；
  指纹见 `repro/uefi/stages/woa-acpi178-smmu-identity.md`（FD
  `a88c7c04…`、合体 BOOT `0224fea4…`）。
- **实机结果（ufs18 驱动 + acpi178 固件）**：`prob=0`、服务 RUNNING、
  `HwStep=8 HwErr=0`、`CAP=0xD5C7031F HCE=1 HCS=0x10F`、
  `Blocks=123871232 (0x07622000)`（4Kn ≈472.5 GiB），SetupAPI
  Device Install SUCCESS。UFS 驱动初始化已打通；下一步确认
  `\\.\PhysicalDrive0` / Windows Setup 磁盘列表，再做安装分区规划。

## 2026-12-16 中午：ufs19–ufs21 —— PhysicalDrive0 上线，Setup 枚举到 Disk 0

- **ufs19（驱动修复：passive init 后重新扫描总线）**：
  - 问题：`HwStorInitialize` 返回 TRUE 时 passive init 尚未完成，首次
    Storport 扫描若早于初始化完成会收到 `SRB_STATUS_NO_DEVICE`；passive
    init 完成后又没有通知 Storport 重新扫描，导致磁盘 PDO 不出现
    （ufs18 时 helper 的 `PhysicalDrive0` 为 `err=2`）。
  - 修复：未初始化时 `EXECUTE_SCSI` 返回 `SRB_STATUS_BUSY`；passive init
    完成并置 `Initialized=TRUE` 后调用
    `StorPortNotification(BusChangeDetected, Ext, 0)`。
  - 实机结果：`PreSrb=0 PreBusy=0 BusChg=1`、`HwStep=8 HwErr=0`、
    `PD0 err=0 len=0x76220 MiB`（483,872 MiB）、`RD=0 got=8192 GPT=1`；
    `DiskClass`/`IOCTL` 探针确认 `W=1`、`Attr=0 off=0 ro=0`、
    `Geom bps=4096 media=12`、`Layout style=1(GPT) parts=18`、
    `San=1`（OnlineAll）；`diskpart` 显示
    `Disk 0 Online 472 GB 952 MB`、`LENOVO MOJITO UFS WIN SCSI Disk Device`、
    `Type : UFS`、`Status : Online`。
- **ufs20 的副作用（已处理）**：helper 的 ProbeDiskExtra 调用了
  `IOCTL_DISK_UPDATE_PROPERTIES` 与 `diskpart`，之后主 GPT 头的
  `partition_entry_lba` 从 `2` 变成 `5`（分区项仍在 LBA2，头 CRC 自洽），
  导致 EDL `w sunuefi_esp` 按 LBA5 找不到分区。已用恢复后的 `entry_lba=2`
  主头（重算 CRC）经 `edl.sh ws 1` 写回并 `printgpt` 验证分区正常；
  ufs21 helper 已去掉 ProbeDiskExtra，避免再次触发。
- **ufs21（Setup DiskInfo 取证）**：helper 读取完整 `setupact.log`，提取
  `DiskInfo:` / `GatherDiskInfo` / `setuperr.log` 显示。实机日志：
  - `GatherDiskInfo_ThreadFunc: Querying/Finished gathering disk information`
  - `DiskInfo:===== Disk number [0] =====`
  - `Friendly name: [LENOVO MOJITO UFS WIN SCSI Disk Device]`
  - `Disk ID guid [{566EA95A-6BFA-3BCB-B63E-C63C149010C0}]`
  - `Size (bytes) [507376566272 / 0x7622000000]`
  - `Sector size (bytes) [4096]`
  - `Disk bus type: [UFS]`
  - `Partition style: GPT`
  - `20 region(s), 18 partition(s), 18 toplevel partition(s)`
  - `Callback_GatherDiskInfo: Exit`
  结论（2026-12-16 中午当时状态）：Setup 确实拿到了完整 Disk 0 信息；
  当时磁盘页没有可选项是因为整盘只剩 953 MiB 未分配、没有可安装区域
  （18 个分区全是 Android/Fedora 分区类型），而非 UFS/驱动问题。随后已缩
  Fedora root 到 48 GiB、建立 19/20/21 号分区并离线安装 Windows 11 Pro
  26200 到登录界面（见本页“2026-12-16 下午：Windows 11 Pro 26200 离线安装”
  一节）。
- **镜像指纹**：ufs19 ESP `05d4c9c2c6ec3c6a9fb443f9f22f1dabccf5c6016f90874013c72ee4584fb248`；
  ufs20 ESP `1ac194b73254266df6f36e00528efd0da5c9aa6f747298367ed35fab111ad103`；
  ufs21 ESP `04c797b1462017a2fd1964fc5375fb55987844a42c7e99cf79bb71a55839d78e`
  （均只刷 `sunuefi_esp`，`boot_a` 保持 acpi178）。


## 2026-12-16 下午：Fedora 触摸回归根因与 acpi179 → acpi180；划出 Windows 80 GiB

### 1. Fedora 触摸失效（WOA 固件副作用，已修）

- 现象：WOA 固件（acpi175–acpi178）启动 Fedora 时触摸失效；
  `dmesg`：`gpi a00000.dma-controller: cmd: EV ALLOCATE completion timeout:2` →
  `geni_spi a90000.spi: Failed to get rx DMA ch` / `FIFO mode disabled` →
  `nt36536 SPI transfer timed out` / `chip is not identified: -5`。
- 根因：WOA 采用的新 SunUEFI ProductCore 带 UEFI 触摸服务
  （`PianoTouchStart`/`PianoTouchPump` + `PianoGeniSpiGpi`，源码时间
  Dec-07 22:42；WOA 前 Fedora 的 `wrapped_boot_dual2.img` 构建于 Dec-07
  21:12，不含此服务）。SimpleInit 直接启动 EFI/UKI 的路径不经过
  ProductCore 的 owner retirement，`PianoTouchStop` 未执行；GPI instance 1
  的 ch0/ch1/event 被留在 allocated（context state=1，IRQ mask 0），
  Linux `gpi` 无法再分配 event，SE4 无 DMA，触摸驱动失败。
- 实机证据：`/dev/mem` 读 GPI instance 1（基址 offset `0x14000`）：
  `ch0=0x1010001a ch1=0x10100112 ev=0x10110012`（state=1），`type_msk/
  ch_msk/ev_msk=0`。向 ch0/ch1/ev 发 reset(9)+dealloc(10) 后重载
  `nt36536_ts`/`spi_geni_qcom`，驱动成功 `Update firmware success!`
  （`fw_ver=0x14`、`PID=60B1`），触摸恢复；acpi179 启动后 GPI.instance1
  为 Linux 正常占用（ch0 `0x1020001a`、ch1 `0x10200112` state=2 started，
  ev `0x10110012` state=1），`nt36536` IRQ 正常增长。
- 历史修复（acpi179，过渡）：`ProductCore/PianoProductCore.c` 不启动 UEFI
  触摸（`TouchStart=EFI_NOT_FOUND; TouchStarted=FALSE;`，owner ledger 按
  absent 分支处理），补丁
  `repro/uefi/patches/woa-disable-uefi-touch.patch`；副作用为 SimpleInit
  菜单改为音量键/电源键导航，WinPE 触摸由独立 Windows 驱动不受影响。
  该副作用已由下方 acpi180 解除。
- 指纹：acpi179 FD `ba8d73dacaa77737e87bd99a631394c42f49b2d2f2508117dce7fdd5cad4cc3c`；
  合体 BOOT（seq=179,target=1）
  `81a5d5003a00e05bdea56ca1598d3d5a7f4a34fc7a26cbe65b3a5d5290e99a37`；
  只刷 `boot_a`（EDL LUN4），回读校验通过；`sunuefi_esp` 仍为 ufs21 ESP
  `04c797b1…`。完整复现/诊断步骤见
  [`repro/uefi/stages/woa-acpi179-touch-gpi-handoff.md`](../repro/uefi/stages/woa-acpi179-touch-gpi-handoff.md)。

### 2. 划出 Windows 80 GiB（缩 Fedora root）

- `btrfs filesystem resize 48G /`（在线；缩前 128G，使用约 14.3 GiB）；
- GPT 主/备分区项更新：`sunuefi_root`（entry start `89810600`）end 从
  `123365031` → `102393511`（48 GiB = `12,582,912` 个 4K 扇区），
  `sunuefi_esp` start `123365032` 不变，中间留出 `20,971,520` 扇区 =
  **80.0 GiB**；重新计算主/备 partition entries CRC 与 header CRC；
- 工具 `tools/mojito_gpt_shrink.py`，实测 `df /` 48G、`/sys/block/sda/sda17/size`
  = `12582912` 扇区；Android `userdata` 未动。

### 3. acpi180：恢复 UEFI 触摸并在 ExitBootServices 清理 GPI（2026-12-16 下午，已验证）

- 背景：acpi179 禁用 UEFI 触摸后 SimpleInit 菜单变成纯按键，用户一度停在
  UEFI 界面。acpi180 改为保留 UEFI 触摸，并在 EBS 通知中处理 GPI 交接。
- 实现（补丁 `repro/uefi/patches/woa-touch-ebs-release.patch`，在 acpi178
  产品树上叠加，**不应用** acpi179 的禁用补丁）：
  - `ProductCore/PianoTouchStart`：创建 `gEfiEventExitBootServicesGuid`
    的 TPL_NOTIFY 事件（`TouchExitFence`）；
  - `TouchExitFence`：若 `mSpi` 仍有 Open/allocated/started/saved 状态，
    调用 `PianoGeniSpiGpiShutdown()`，并清 `mSvc.Started/Unavailable`；
  - `PianoGeniSpiGpiShutdown()`（`PianoGeniSpiGpi.c/.h`）：纯 MMIO 停止
    已启动通道（opcode 2 state 3）、停 SE4、对 ch0/ch1/event 发
    reset(9)+dealloc(10)、逆序恢复 `SeSaved[]`/`Saved[]` 寄存器；不调用
    boot services、不 `PianoDmaFree`、不 `PianoOwnedSmmuClose`（DMA 缓冲
    和 SMMU 路由留给 OS）。
- 实机结果：写入 `boot_a`（EDL LUN4）回读校验通过；reset 回 UEFI 菜单
  **触摸正常**；从 SimpleInit 启动 Fedora（直接 EFI/UKI 路径）后
  **触摸也正常**，不再出现 `gpi ... EV ALLOCATE completion timeout`（用户
  已确认）。
- 指纹：acpi180 FD
  `348ec0ce1afd49f7c55390673bf95762db40336232e35cbd5c7a7cae8e1bd6f7`；
  合体 BOOT（seq=180,target=1）
  `20c2977148b4120541bbd30a80913f74ad85b3241309220966b43ee59d9351c2`；
  `sunuefi_esp` 仍为 ufs21 ESP `04c797b1…` 不改。完整步骤见
  [`repro/uefi/stages/woa-acpi180-touch-ebs-release.md`](../repro/uefi/stages/woa-acpi180-touch-ebs-release.md)。

## 2026-12-16 下午：Windows 11 Pro 26200 离线安装到 UFS（ufs22–ufs27）

### 1. 从 Windows Setup GUI 转向离线 DISM

- Setup `GatherDiskInfo` 已看到 80 GiB 空区（`21 region(s), 18
  partition(s)`），但磁盘选择页仍为空；同时 1 GiB ESP 只有
  `sources/boot.wim`、没有 `sources/install.esd`。Setup GUI 路线不可用
  （与同 SoC 的 nx789j / 一加平板项目一致：它们也用离线 DISM）。
- 安装源：`tiny11core_25H2_arm64.iso`（sha256
  `dbc533be…`）中的 `sources/install.esd`（sha256 `84206104…`，Windows 11
  Pro，26200.6584，ARM64，index 1）。
- `tools/make_mojito_win_install_img.sh` 生成 3 GiB 4Kn NTFS 分区镜像
  `win_install.img`（sha256 `c78f0533…`），内含 `/install.esd`。

### 2. GPT 布局

在 80 GiB 空区（LBA `102393512..123365031`）新增（工具
`tools/mojito_gpt_add_windows.py`）：

| # | 名称 | start..end（4Kn LBA） | 大小 | 类型 |
|---|---|---|---|---|
| 19 | `win_install` | `102393856..103180287` | 3.0 GiB | Basic Data |
| 20 | `Microsoft reserved partition` | `103180288..103184383` | 16 MiB | MSR |
| 21 | `Windows` | `103184384..123365031` | 76.98 GiB | Basic Data |

复用 18 号 `sunuefi_esp` 作为 Windows ESP（不新建 ESP）；主/备 GPT
entries 与 headers 同时更新并校验 CRC；旧 GPT 备份在作者机
`private/analysis/gpt_pre_windows_20261216/`。EDL 写入使用 4Kn 扇区：
`ws 2/1/123871230/123871231`，`printgpt` 确认 19/20/21 号分区。

### 3. ufs22 → ufs27：安装与失败链

- **ufs22**：WinPE helper 安装 UFS 驱动 → `diskpart` 分配 N/W/S、格式化
  21 号 NTFS → `dism /Apply-Image install.esd 1 W:\` → 复制并
  `dism /Add-Driver /ForceUnsigned` 注入 `mojito_ufs` → 离线写 SYSTEM
  服务键/证书存储/unattend → `bcdboot` 到 ESP。首次安装显示
  `mjt ufs22 INSTALL OK`，但启动到 `Getting ready` 后报
  `Windows Setup could not configure Windows to run on this computer's
  hardware.`。
- **ufs23 诊断**：读取已安装 Windows 的
  `Windows\Panther\setuperr.log`，看到
  `SYSPRP BCD: File is not system store. File:
  \Device\HarddiskVolume21\EFI\Microsoft\Boot\BCD` 与
  `Sysprep_Specialize_Bcd: error opening the system store. Status=[0xC0000098]`
  （`STATUS_FILE_INVALID`）。分析 `spbcd.dll`：Sysprep 要求 BCD hive 的
  `Description` 键带 `TreatAsSystem`（REG_DWORD=1）。
- **ufs24**：备份并删除旧 WinPE BCD 后重新 `bcdboot`，新 BCD 仍然
  `TreatAsSystem=0` → 失败（说明不能只依赖 bcdboot）。
- **ufs25**：用 `RegLoadKey` 加载 BCD 临时副本，在
  `MJTHIVE\Description` 写入 `TreatAsSystem=1` 后卸载、校验 ASCII
  `TreatAsSystem` 并替换回 ESP；实机显示
  `mjt ufs25 BCD OK (reboot in 15s) ... patch=0x00000000 ... TreatAsSystem=1`。
  但第一次失败启动已把 generalization state 留在 6，下一次启动
  `UnattendGC\setuperr.log` 报 `[windeploy.exe] Found failed
  generalization state [6]` / `0x8030000C`。
- **ufs27（最终方案）**：只重新格式化 21 号 `Windows` 分区并干净应用
  `install.esd`（不触碰其他分区/ESP 现有文件），同一轮注入驱动/证书/
  unattend，删除旧 BCD 后新建 BCD、写 `TreatAsSystem=1`、校验
  `TreatAsSystem=1`，并快照/必要时恢复主 GPT LBA1..5。实机汇总：

  ```text
  mjt ufs22 offline install
  snap=1 dp=0x00000000 esd=1
  apply=0x00000000 copy=4 drv=0x00000000
  sys=0x00000000 sw=0x00000000 cert=0x00000000/0x00000000
  bcdbak=1 bcddel=1 bcdboot=0x00000000 bcdedit=0x00000000
  bcdpatch=0x00000000 bcdsz=20480 treat=1 gptfix=0
  mjt ufs27 INSTALL OK (reboot in 30s)
  ```

  重启后经 UEFI SimpleInit → **启动 Windows** → Windows Boot Manager，
  实机到达 **Windows 11 登录界面**（`Other user / Please enter a user name
  and password`）。

### 4. 指纹与当前限制

- ufs27 helper 源码
  `repro/woa/ufs-winpe/src/mjt_init.c`（sha256 `5a769d6d…`，ufs27 离线安装
  + BCD 补丁；内嵌公开测试证书）；helper exe `b13c6f33…`；WIM
  `ae9f4d4c…`；ESP `bdc87df6…`。
- 当前限制：Windows 内尚无触摸 HID/键盘/USB host 驱动，登录界面无法输入；
  `unattend.xml` 自动登录未生效（显示 `Other user`），尚未到桌面。
- 完整复现步骤、EDL 命令、失败链与哈希见
  [`repro/uefi/stages/woa-windows-offline-install.md`](../repro/uefi/stages/woa-windows-offline-install.md)。

## 2026-12-17 下午：acpi216 —— UEFI PAS/PIL 启动 ADSP + Windows 真实电池

- **背景**：`pmih0108` 充电/电量计由 ADSP 的 `pmic_glink`/battmgr 固件独占；
  Erhai 参考包 `erhai_batt.sys` 是模拟数据。要让 Windows 读到真实电池，
  必须由 UEFI 按标准 Qualcomm PAS/PIL 启动并认证 ADSP，再由 Windows
  经 SMEM GLINK 与 battmgr 通信。
- **UEFI ADSP 加载**：新增 `MojitoAdspInit.c/.h`，通电后从 ESP
  `\fw\adsp\`（来源于本机原厂 `modem_a.img` `/image/`，68 文件）读取
  `adsp_dtb.mdt`（PAS `0x24`，`0x9ED80000/0x80000`，可重定位，MemSize
  `0x28000`，metadata 4,044 B）与 `adsp.mdt` + 56 个段文件（PAS `1`，
  `0x9EE00000/0x5600000`，58 个 PT_LOAD 含 2 个 BSS-only，metadata
  8,604 B）；ELF 校验/hash 段组装/metadata `EfiReservedMemoryType` 保留；
  `PAS_INIT_IMAGE`→`PAS_MEM_SETUP`→`PAS_AUTH_AND_RESET`。
- **关键约束**：
  - TZ 对约 29 MB ADSP 鉴权持续返回 `a0=1`（`QCOM_SCM_INTERRUPTED`），
    重试上限从 16 提高到 100000，并按 `ARM_SMCCC_QUIRK_QCOM_A6` 保留
    x6 token；
  - 主 ADSP 必须使用原厂 carveout 基址 `0x9EE00000`（换 `0x89E00000`
    时 `PAS_MEM_SETUP` 返回 `a0=0xffffffffffffffff,a1=3`）；
  - metadata 页不能回收复用（TZ XPU 保护）；
  - acpi216 固定完整加载/认证，移除 acpi209–215 的 `base.txt`/marker
    诊断开关。
- **SimpleInit RamLog 冲突**：ADSP carveout 覆盖 `0xA3500000`
  （`Display_Demura`），认证后 TZ 开 XPU 保护；SimpleInit
  `RamOnlySerialPortLib/RamLog.c` 读 Ring 签名触发数据中止红屏
  `EXC ESR 96000010 FAR A3500000`。修复：`RamLog.c` 与
  `PianoDwc3Device.c` 基址改 `0xA8200000`（补丁
  `woa-adsp-ramlog.patch`，并让 `prepare_simpleinit.py` 幂等）；
  SimpleInit 重建 26,828,800 B `594ca7f1…`，APP payload 26,828,864 B
  `3cfb23b6…`。
- **Windows 电池驱动**：DSDT 增加 `BAT0`（`_HID="MJTB0001"`、`_UID=0`、
  `_CCA=0`、`_S0W=3`、`_STA=0x0F`）；自写 `mojito_batt.sys`（0.3.0.0，
  `ACPI\MJTB0001`，Class Battery）使用
  `BATTERY_MINIPORT_INFO_V1_1` + WMI + `BatteryClassStatusNotify`/
  `BatteryClassUpdateData`；SMEM PA `0x81D00000/0x200000`、TCSR mutex
  `0x01F43000`、IPCC `0x00406000` send `0x0C`/signal `(3<<16)|0`、
  remote pid 2、items 478/479/480、channel `PMIC_RTR_ADSP_APPS`、
  battmgr owner `0x800A`、opcode `0x30`/`0x32`；每 0.5 s 轮询，每 10 轮
  全量 sweep + Publish；首次注册后伪拔插刷新任务栏图标；容量/电源状态
  变化触发状态通知。
- **冻结根因**：旧版 `Ioctl` 把 `BatteryClassIoctl` 返回
  `STATUS_NOT_SUPPORTED` 的 IOCTL（如 `IOCTL_BATTERY_CHARGING_SOURCE_CHANGE
  =0x294050`）转发给下层 ACPI PDO，导致设备栈硬挂起（无 bugcheck、
  无 minidump）。修复为本地 `IoCompleteRequest` 返回
  `STATUS_NOT_SUPPORTED`，之后系统稳定。
- **验证**：`MojitoAdspDiag` `Stage=5 Flags=0x1ffe Status=0`；Windows
  `ACPI\MJTB0001\0` OK、`mojito_batt` Running、`Win32_Battery`/
  root\wmi `BatteryStatus`/`GetSystemPowerStatus` 返回真实数据
  （`Charging=True/PowerOnline=True/Voltage=3713mV/Charge%=36/37/
  Flag=8`）；`qcom_gpu`、`mojito_bl` 同时 Running；删除 ESP `base.txt`
  后连续重启验证通过。
- **指纹/复现**：FD `890f547f…`、target1 `a0cf4d89…`（seq=216）、zero
  `60139662…`；`mojito_batt.sys` 23,576 B `c6b7c052…`，INF
  `4fe4b7f5…`；本机 ADSP `adsp.mdt` `0b23e798…`、`adsp_dtb.mdt`
  `7c4b1195…` 不入库。复现见
  [`repro/uefi/stages/woa-acpi216-adsp-battery.md`](../repro/uefi/stages/woa-acpi216-adsp-battery.md)
  与 [`repro/woa/battery/README.md`](../repro/woa/battery/README.md)。

## 2026-12-17 上午：acpi208 —— UEFI 标准 PAS/PIL ZAP 认证加载 + 动态 GPU0 SSDT

- **背景**：acpi202 仅用 DSDT 静态 `GPU0`（`_STA=0x0F`），Erhai 参考流程
  要求 UEFI 先经 PAS/PIL 认证加载 ZAP 再暴露 GPU0；GPU ZAP 签名与设备/
  SoC 绑定，Erhai 包的 `gen80000_zap.mbn`（`c67fa4d6…`）在 mojito
  `PAS_INIT_IMAGE` 返回 `a0=0xffcfffbb`，本机原厂 vendor 的
  `gen80000_zap.mbn`（`80eeed4d…`）才通过。
- **实现**：`MojitoGpuInit.c/.h` + `MojitoGpuSsdt.asl/.h` 加入 ProductCore；
  `Dsdt.asl` 移除 `GPU0`；从 ESP `\fw\gen80000_zap.mbn` 解析 ELF32 MDT，
  组装 metadata（4,044 B），依次调用 PAS_INIT_IMAGE（`0x02000201/0x82`）、
  PAS_MEM_SETUP（`0x02000202/0x03`，`0x9b09a000/0x1000`）、
  PAS_AUTH_AND_RESET（`0x02000205/0x01`）；处理 TZ 的 `a0=1` 重试 +
  `x6` token（`ARM_SMCCC_QUIRK_QCOM_A6`）；metadata 页以
  `EfiReservedMemoryType` 保留（TZ 会 XPU 保护该页，回收复用会触发 DXE
  数据中止红屏）；认证成功后才安装 `GPU0` SSDT。
- **Foundation**：`ShmBridgeDxeLA`/`ScmDxeCompat` 加入 20 个原生模块；
  `ScmDxeCompat` 本机初始化返回 `EFI_DEVICE_ERROR`，故 `MojitoGpuInit`
  优先 `QCOM_SCM_PROTOCOL`，缺失时走同一 ABI 的直连 SIP SMC 后备；
  `ConfigurationMapLib` 补 `SmcInvokeConfig=0x20040100`。
- **验证**：`MojitoGpuDiag`（GUID `{5B7E3C91-2D4A-4F18-9C63-1A8E4DF270B5}`，
  224 B）`Stage=10 Flags=0x3fe Status=0 RawSmcUsed=1 AcpiInstalled=1`，
  三次 SMC `a0/a1` 全 0；Windows `ACPI\HMRG0830\0` OK/Present、
  `qcom_gpu`/`qcom_smmu`/`mojito_bl` Running；D3D11 硬件 FL 11_0、
  WDDM 3.1、3840×2560@119Hz；亮度 30/75% 正常；普通重启再次验证 Stage 10。
- **指纹/复现**：FD `f5f46239…`，target1 `f955c0c5…`（seq=208），zero
  `2134971f…`；本机 ZAP `80eeed4d…` 不入库。详见
  [`repro/uefi/stages/woa-acpi208-gpu-zap.md`](../repro/uefi/stages/woa-acpi208-gpu-zap.md)。

## 2026-12-17 上午：acpi202 —— Adreno 830 GPU 与 KTZ8869 背光/显示（历史）

- **背景**：acpi201 下 Windows 仍用基本显示（`ROOT\BASICDISPLAY\0000`）；
  Erhai 参考包提供 `qcom_gpu.sys`（220,808 B / 26.12.4.137，显示+3D KMD），
  但需要 ACPI `GPU0`（`HMRG0830`）节点；其背光接口通过打开
  `\Device\ErhaiBacklight` 发 `IOCTL 0x22200C` 实现（Erhai 用双 KTZ8868
  + 自己的 `erhai_bl.sys`，不适用于 mojito 的 KTZ8869A/B）。
- **acpi202**：DSDT 增加 `GPU0`（`_HID="HMRG0830"`、`_UID=0`、`_CCA=1`、
  `_S0W=3`、`_STA=0x0F`、`_CRS` Memory32Fixed `0x03D00000/0x000E0000` +
  7 个共享中断 GSI `0x14C/0x150/0x151/0x2C2/0x2C6/0x2C7/0x73`）；
  FD `25b248d53c3d9aa86581c3c88b6bd0bcf086bad2332379fa0031744cc905bfba`，
  合体 target1 `e6ad880c7c536c1efd002819aa25aaa8d6bbf4a3d54ad1ef3744a9c32a3ae420`
  / zero `52dae6710f35d7fb8b088c2c0eefcf4acc0ac03aa7329915f69f68eeeb179f12`。
  实测**不需要** UEFI ZAP/PIL 预加载即可启动 qcom_gpu。
- **Windows GPU 安装**：Erhai 包 23 文件 + `firmware/qcom-gpu/`
  （`gen80000_gmu.bin`/`gen80000_sqe.fw`/`gen80000_aqe.fw` 到
  `C:\Windows\System32\drivers\qcom-gpu\`）；原始 `qcom_gpu.cat` 报
  `0xE000024B`（`pnputil -536870325`），用 Windows `New-FileCatalog
  -CatalogVersion 2.0` 生成未签名 catalog，再经 `sign_windows_cat.py`
  用本地测试证书重签后安装为 `oem8.inf`。结果：`ACPI\HMRG0830\0`
  Class=Display / OK，`Win32_VideoController` = `Qualcomm Adreno 830`
  26.12.4.137 / OK / 3840×2560 / 119Hz；`dxdiag` WDDM 3.1、Feature Levels
  11_0…；D3D11 硬件设备 `S_OK`、FeatureLevel `0xB000`；服务 telemetry
  `ErhaiDpuDiag/Runtime/GpuPerfStats/GpuIrqDiag` 出现。
- **背光 `mojito_bl.sys`**：mojito 背光为 KTZ8869A（i2c10 0x11，SDA GPIO8 /
  SCL GPIO9）与 KTZ8869B（i2c11 0x11，SDA GPIO12 / SCL GPIO13）；驱动
  bit-bang TLMM `0xF100000`，按 stock DTS 初始化序列配置两芯片，提供
  `\Device\ErhaiBacklight` 的 IOCTL `0x222004/0x222008/0x22200C`；
  qcom_gpu 的 raw 0..2047 映射到 KTZ8869 12-bit 0..4095。服务用
  `sc create ... start= system` 加载；`Services\mojito_bl\Status`：
  Stage 259、PrimaryOk=1、SecondaryOk=1、错误 0；WMI 亮度 75%→30%
  （Code 702 / Raw 351）→75%（2567 / 1283）；重启后服务 System 启动、
  GPU 与 75% 亮度保持。
- **指纹/复现**：
  [`repro/uefi/stages/woa-acpi202-gpu-display.md`](../repro/uefi/stages/woa-acpi202-gpu-display.md)、
  [`repro/woa/gpu/README.md`](../repro/woa/gpu/README.md)、
  [`repro/woa/backlight/README.md`](../repro/woa/backlight/README.md)。
- **边界**：qcom_gpu/UMD/固件二进制不随仓库分发；未测 144Hz/HDR/WCG、
  Iris 视频硬解、游戏基准与功耗；未测试音频/电池/相机。

## 2026-12-17 凌晨：acpi191–acpi201 —— PCIe0 / WCN7861 Wi‑Fi + 蓝牙打通

- **acpi191（Bluetooth DSDT + nxbt）**：DSDT 在 `_SB` 增加
  `Device (BTHU)`（`_HID="HMRB7861"`、`_CRS` QUP2 SE6/UART14
  `0x00898000/0x4000` + GSI `0x1ED`）。`nxbt`（MIT 源
  `nx789j-woa @88cff07`，仅改 `BtPowerCycle()` 允许初始 BT_EN `0x00`
  并写 `0x00→0x80`）安装后 `Phase=bt-version-no-answer` /
  `bt-baud`（`Baud=0x11` 高速切换失败）；后续设 `Baud=0` 在 115200 下
  完成 `brhbtfw20.tlv` + `brhbtnv20.bin` 下载，`Phase=transport`、
  `PatchSegs=0x413`、`NvmSegs=0x3b`、`ChildD0=1`、`Bluetooth Radio` 与
  协议栈枚举。Erhai `qcom_bt.sys` 在本机会卡登录界面，已弃用。
- **acpi192–acpi194（PCIe0 接入与早期卡死）**：DSDT 增加 `MMU0`
  （`HMRI8750`,`0x15000000/0x100000`, GSI `0x61`）；acpi192 用独立
  `MojitoPcieInitDxe` DXE 驱动早期调度卡死；acpi193 进 CrashDump；
  acpi194 移入 `ProductCore`（`MojitoPcieInit.c`）仍卡死。诊断变量
  `MojitoPcieDiag`（GUID `{6C3A91D4-...-7B4E6A11}`，112 B Version 4）
  与屏幕 Stage 日志用于逐阶段定位。
- **acpi195–acpi198（Stage2/链路打通）**：acpi195 修 PARF/BAR0 映射与
  rail 名称错误（可进 Windows 看诊断）；acpi196 直接传数字 VRM 地址在
  Stage2 卡死；acpi197 改用 CmdDb 名但把未 vote 的 NULL Resource 当错误，
  `VrmErrMask=0xFF`、Stage8 链路失败；acpi198 放宽 NULL 并用
  `MAX(old,want)`，8 路 rail + QMP 全通过、LTSSM L0 `0x111`、EP
  `17cb:110e`、BAR0 `0x40400000`，SMMU 槽因 `NumSmr=132 > 128` 被拒。
- **acpi199–acpi200（ACPI/驱动安装）**：acpi199 扩 SMR 数组 256、预占
  129/130 槽，`AcpiInstalled=1`，Windows 出现 `ACPI\HMRW7861`；
  动态 SSDT 只有 2 个 `_CRS` 窗口导致 `qcom_wlan` 安装失败 `0xC0000182`。
  acpi200 把 `WCN0` 改为四窗口（PARF `0x01C00000/0x3000`、DBI
  `0x40000000/0x1000`、CFG0 `0x40100000/0x1000`、BAR0
  `0x40400000/0x200000`），SMMU/WLAN 均安装，但 `qcom_wlan` 启动失败
  `CM_PROB_FAILED_START`（约 15 s 后 `0xC000009E`）。
- **acpi201（当前，Wi‑Fi 打通）**：Stage7 写 DWC RC MSI target
  `DBI+0x820=0x40100000`、`+0x824=0`；Stage9 用永不置位的
  `Diag.Flags BIT30` 跳过 `ConfigureAppsSmmuPcieBypass()`，把 APPS SMMU
  留给 Windows `qcom_smmu`（此前 UEFI 预占 SMR 使 `qcom_smmu` client
  status=2、`qcom_wlan` 返回 `0xC000000D`）。修复后 `ACPI\HMRW7861\0`
  OK、`qcom_smmu`/`qcom_wlan` Running、主 Wi‑Fi 适配器 `Up/Connected`；
  扫描可见 5 个 2.4/5 GHz 802.11ax 网络。诊断示例：`Stage=10`、
  `Flags=0x80000000`、`VrmErrMask=0`、`CoreGdscCfg=0x04070000`、
  `PhyStatus=0x86`、`LtssmState=0x111`、`EpVenDev=0x110e17cb`、
  `EpBar0=0x40400004`、`EpMhiVer=0xdeadbeef`、`AcpiInstalled=1`。
- **Windows 侧驱动要点**：Erhai 参考包 `qcom_smmu.sys`/`qcom_wlan.sys`
  需将 `qcom_wlan.inf` 加上 `CatalogFile=qcom_wlan.cat`，用 Windows
  `New-FileCatalog -CatalogVersion 2.0` 生成未签名 catalog，再用本地测试
  证书经 `sign_windows_cat.py` 重签（`make_cat.py` 的 PE Authenticode
  摘要修复）；Wi‑Fi 固件七件套取自本机 stock peach/nonhlos；蓝牙固件为
  `brhbtfw20.tlv`+`brhbtnv20.bin`；注册表 `nxbt\Parameters` 设 `Mode=3`、
  `Baud=0`、`BtEnCycle=1`、`FwDir=...wcn7861-bt\`。
- **指纹**：FD `dbfc3dd1fdbefc56943bcf091fcd34f66d277b61aacedaea1a51f52a735451c3`；
  合体 BOOT target=1 `26a2205240bdaf794a003b8e4112b6ca9c9f16c9cd99651710745520d1ea05d2`
  （seq=201）/ zero `7e9cf1d7ae563943014e4793be0175a792d583627bbccd4a2e12301ee487cbd1`；
  acpi192–200 逐步哈希见
  [`repro/uefi/stages/woa-acpi191-201-wcn-pcie.md`](../repro/uefi/stages/woa-acpi191-201-wcn-pcie.md)。
- 完整复现/排错：
  [`repro/uefi/stages/woa-acpi191-201-wcn-pcie.md`](../repro/uefi/stages/woa-acpi191-201-wcn-pcie.md)、
  [`repro/woa/wcn/README.md`](../repro/woa/wcn/README.md)。

## 2026-12-16 深夜：acpi187–acpi190 —— USB 设备模式 PC 直连与管理员离线修复

- **acpi187（SimpleInit 旁路修复 + USB host 交接）**：SimpleInit 直接
  `LoadImage` Windows Boot Manager，绕过 ProductCore 的
  `PrepareInstalledSystem`，导致 Windows USB host 交接从未执行、设备管理器
  Code 43。新增运行时协议 rev5 `PrepareBoot`：`PianoProductRuntime.h` 扩展
  协议、`PianoBootPolicy.c` 实现（调用
  `PianoUsbControllerDiagMarker` + `PianoUsbControllerServicePrepareBoot`）、
  pump lib 增加 `PianoProductPrepareBoot`、`tools/prepare_product_ui.py`
  给 `simple-init/src/boot/efi.c` 注入加载前调用、`simpleinit_build_identity.py`
  纳入 `efi.c`。重建 SimpleInit 26,828,800 B
  `97fe5022…`，APP payload 26,828,864 B `a67771de…`。DSDT 当时为
  `USB0`/`PNP0D10`，`PianoUsbHostStartForWindows`（轻量 host 编程，不发布
  PCI/xHCI）与 `Program/Inspect` 生效，Code 43 消失；后因用户优先 USB
  通信改为 UFN。
- **acpi189（双角色 DSDT + MojitoLink 失败定位）**：DSDT 替换为 `UUPC`
  容器 + `URS0`（`_HID QCOM0C8B`、`_CID PNP0CA1/QCOMFFE1`、`_PLD ToPLD`、
  `_CRS` 0x0A600000/0x100000）含 `USB0`（`_ADR 0`，IRQ 0xA5/0xA2/0x31A/
  0x318/0x317，`_DSM ce2ee385` func0=0x1D func4=2）与 `UFN0`（`_ADR 1`，
  IRQ 0xA5/0xA2，`_DSM fe56cfeb` func1=0x20、`18de299f` func1=0x39、
  `732b85d5` func9=2）。Windows `urssynopsys.sys` + `qcursext.inf` 正常绑定；
  `MojitoLink` 服务（`0x22C03A` 取管道、`0x22C02C` 激活、
  `0x22C016`/`0x22C011` 批量收发）能启动并 `activated`，但
  `TRANSFER_OUT` 立即 error 170（`ERROR_BUSY`）循环。通过 ESP 诊断
  （`linkstate.txt`、`link_prev.log`、`setupapi.dev.log`）确认配置/绑定
  正确，根因是 acpi189 的 UEFI Windows 分支先 `RoleStopDevice()` 恢复
  DWC3 寄存器并停止 device 控制器，Windows `ufxsynopsys` 无法再拉起。
- **acpi190（保留 DWC3 状态到 EBS）**：`PianoUsbControllerServicePrepareBoot`
  Windows/UEFN 分支不再停止 device service，仅设
  `BootingFromHost=TRUE`/`mUsbHostForWindows=TRUE` 冻结 RolePoll 并保留
  寄存器/时钟/PHY；`ServiceExit` 顺序改为
  `PianoUsbHostFenceExit` → `PianoDwc3ServiceFenceExit`（halt DWC3）→
  `UsbSmmuIdentityForExit`（USB0 owned SMMU CB → CBAR=0x1F000、CBA2R=1、
  SCTLR=0）。实机 Windows 启动后主机 `lsusb`：
  `ID 1209:8752 Generic mojito Windows link`；`MojitoLink` 日志
  `usbfn configured → role 2 set → initial restart URS → interface found →
  activated`，`ping`/`exec whoami` 成功返回 `nt authority\system`。
- **MojitoLink 协议与在线升级**：`ping`/`exec`/`readfile`/`writefile` 四个
  操作；修复旧版 read 路径未按 payload 截断/补 NUL 导致 error 2/3，并改为
  分块 `writefile`（offset + path\0 + data）。2026-12-16 深夜实机验证
  `read C:\Windows\Temp\mojito_link.log` 6411 B、`write/read` 23 B 与
  139,500 B 二进制 `cmp` 一致；服务 exe 20,480 B
  `576fadbdf3911347d0dc873a7b307b1ce4800224daf48234d672fe92d1fb41bf`。
  宿主机需要 udev 规则
  `SUBSYSTEM=="usb", ATTRS{idVendor}=="1209", ATTRs{idProduct}=="8752", MODE="0666"`。
- **离线管理员修复**：`FixAdminOffline()` 备份 SAM 到 ESP，加载
  `MJTSAM\SAM\...`，从 `Names\mojito` 默认值的 **type 字段**读取 RID
  `0x3e8`；同时更新 `Builtin\Aliases\00000220` 的 `C` 成员表（追加
  28 字节用户 SID、UserCount+1）与
  `Aliases\Members\S-1-5-21-<domain>\<RID8hex>` 默认值（REG_SZ 存 4 字节
  LE `0x220`），重载校验失败自动还原。用户确认“管理员好了”，远端
  `whoami /groups` 显示 Administrators Enabled。
- **维护 helper 扩展**：`OfflineConfigureLink()` 写 `Services\MojitoLink`
  （ImagePath `C:\Windows\System32\mojito_link.exe`、Type 0x10、Start 2）、
  `Control\USBFN` 全部配置与 `RoleSwitchMode=2`；`DumpLinkState()` 写
  `S:\mjtlog\linkstate.txt` 并复制 link 日志/System.evtx/setupapi.dev.log；
  维护流程复制 `mojito_link.exe` 到 Windows 并采集诊断。
- **指纹**：acpi187 FD `502a3917…` / target1 `5246be2e…`（seq=187）；
  acpi189 FD `5f66b7c0…` / target1 `86ebf4c3…`（seq=189）；
  acpi190 FD `944bdaa3…` / target1 `3c36cbab…`（seq=190）/ zero
  `06beeb04…`。补丁
  `repro/uefi/patches/woa-simpleinit-prepare-boot.patch`、
  `repro/uefi/patches/woa-usb-ufn-handoff.patch`；DSDT 与 link 源文件已入仓。
- 完整步骤/配置/协议/排错见
  [`repro/uefi/stages/woa-acpi187-190-usb-link.md`](../repro/uefi/stages/woa-acpi187-190-usb-link.md)
  与 [`repro/woa/link/README.md`](../repro/woa/link/README.md)。

## 2026-12-16 晚（三）：acpi183 + 维护型 helper + 音量按键 HID

- **背景与目标**：桌面/触屏已可用，下一步补实体按键并建立**不重装
  Windows** 的增量驱动更新路径（后续音频/Wi-Fi/GPU 等都需要）。
- **acpi183**：`Dsdt.asl` 增加 `Device (KEY0)`，`_HID="MJT4B59"`（首次用
  `MJTKEY1` 被 iasl 以 `_HID suffix must be all hex digits` 拒绝）、
  `_UID=0`、`_STA=0x0F`。FD
  `18c2127b69e232d947102da8fe5a0f8c6f478b0d5527896ae5d1768be3dc123c`；
  合体 BOOT target=0
  `b0b87735058168b3e9800c8c16aa4b02261e03845a1fe282b009fd59e8b84a29`、
  target=1
  `287e966a324fdbefe5f5bd685670027168fd0d81f830d146d7f04310f9dc4f3e`
  （seq=183）。
- **按键驱动**：`repro/woa/keys-hid/` 的 `mojito_keys`（KMDF 1.33 + VHF）
  只读 SPMI arbiter v7 observer（CORE 0x0C400000/0x3000、CFG
  0x0C42D000/0x1000、OBS 0x0C440000/0x8000），查 PPID `0x013`
  （PON RT_STS 0x1310 bit7 电源/bit6 音量减）与 `0x18D`（GPIO6 STATUS
  0x8D10 bit0 低有效音量加），20 ms 轮询 + 2 次去抖；VHF 报告 ID1
  System Control / ID2 Consumer。默认 `PowerEnable=0`，只报音量键。驱动/
  INF/CAT sha256 `e876572c…` / `2dabc58d…` / `54d9d4f2…`。
- **维护型 helper**：同一 `mjt_init.c` 增加 `#ifdef MJT_MAINT` 的
  `OfflineMaint()`：分配 W/S 盘符（不 format）→ 复制 `mojito_keys` 文件并
  `dism /Image:W:\ /Add-Driver /ForceUnsigned` → 离线证书 → 重建 Windows
  BCD（`testsigning`/`nointegritychecks`/`TreatAsSystem=1`）→ 可选恢复
  GPT 快照 → 自动重启。构建加 `EXTRA_CFLAGS="-DMJT_MAINT=1"`。指纹：
  `mjt_maint_keys.exe`
  `d339ee7d45856cbeff562dcac9c63072e1cf088e124f5d89e15719e5d5149081`
  （66,048 B）、WIM
  `e0d92643c07c4edb2a7fbffa419cbdc0aa4709b949b77e107f2c9177e6b71a00`
  （654,291,701 B）、ESP
  `900ea36d0feeb4b86d48329cca7c5997aeca847094de3e778b51d77c3661311e`。
- **实机**：EDL 写 acpi183 boot_a + maintenance ESP 均回读一致（原
  boot_a/ESP 备份在 `private/analysis/`）；维护 helper 未清空 Windows，重建
  BCD 后回 Windows；用户确认**音量加/减键有反应**，因尚无音频驱动/端点，
  音量滑块不变、系统静音、图标静音；判定按键驱动与维护链路成功。
- 完整步骤/构建/排错见
  [`repro/uefi/stages/woa-acpi183-keys-hid.md`](../repro/uefi/stages/woa-acpi183-keys-hid.md)。

## 2026-12-16 晚（二）：acpi182 + ufs28 + KMDF/VHF 触摸 HID 到 Windows 桌面

- **背景**：ufs27 已安装 Windows 并到登录界面，但无输入驱动且 unattend 显示
  `Other user`。根因：① DSDT 无触摸设备、WinPE WDM relay 驱动在非 PnP
  设备上 `VhfCreate` 返回 `0xC000000D`；② ufs27 unattend 使用空密码 +
  弃用的 `SkipMachineOOBE/SkipUserOOBE`，本地账户/自动登录未生效。
- **固件 acpi182**：`mojitoProductPkg/AcpiTables/Dsdt.asl` 新增
  `Device (TCH0)`：`_HID "MJT3653"`、`_UID 0`、`_S0W 3`、`_STA 0x0F`、
  `_CRS` Memory32Fixed `0x0F130000/0x4000`（GPIO48-51）与
  `0x0F1A1000/0x2000`（GPIO161/162）。FD sha256
  `fa79cb7ec501190c312b764769a1a35643da06629adba05b9503428a9ff7f116`；
  合体 BOOT target=0 `9eae4063e2269acef370e6b8076f21f1b08d9d746cfc0647b1e058eb8ad7c864`、
  target=1 `ddd00b4a77f38747265af3454b13f2df4c2048f32557bc431bcf4ef922b18e60`
  （seq=182）。
- **触摸驱动**：`repro/woa/touch-hid/` 是正式安装版源码：KMDF 1.33 函数驱动
  + VHF，`ACPI\MJT3653`，INF `LowerFilters="vhf"` / `KmdfLibraryVersion
  =1.33`，`EvtDeviceD0Entry` 映射 TLMM → `VhfCreate` → 工作线程复位/下载
  固件/轮询 8ms 帧 → `VhfReadReportSubmit`；10 指报告 ID 1/2/3；已安装系统
  不再映射 UEFI GOP framebuffer（去掉 WinPE 7 色标记与 tick）。驱动/INF/CAT
  sha256 `58129f77…` / `a20b10bf…` / `91b484d0…`。
- **ufs28 helper**：在 ufs27 流程上增加 WinPE WIM
  `X:\Windows\System32\drivers\mojito_touch\{inf,cat,sys,mjt.crt}`，复制到
  `W:\Windows\System32\drivers\mojito_touch\` 并
  `dism /Add-Driver /ForceUnsigned`；新 unattend（非空密码 `mojito` 本地
  管理员 + AutoLogon LogonCount=1 + Hide* OOBE 项，**移除 SkipMachineOOBE/
  SkipUserOOBE**）；写 `W:\Windows\Setup\Scripts\SetupComplete.cmd`
  进行 certutil 信任与 `pnputil /add-driver /install` 并记录日志。指纹：
  helper `54155a5c960e0925528dd448195a9a7b74c4f1430b3220494e723f47292301cc`
  （74,752 B）、WIM
  `c9a17c66db534e050c3f388449817a9705ad1eeed5cc88b1a244e94875886bfb`
  （652,703,637 B）、ESP
  `23d1c3fa7d86f311848f3a5e3739d6b86e1bb0b3ecdc335699ee094a78de4a4d`
  （1 GiB）。
- **实机验证**：EDL 写入 acpi182 boot_a（LUN4）与 ufs28 ESP（LUN0）均回读
  一致；重启进入 ufs28 WinPE 自动清空重装 21 号分区 → 自动重启 → Windows
  首次启动到 `mojito` 桌面，用户确认**触屏可用**。写入前 boot_a 备份
  `private/analysis/before_acpi182_boot_a.img`（acpi181 target1
  `2320497b…`）。
- 完整步骤/构建/排错/指纹见
  [`repro/uefi/stages/woa-acpi182-touch-hid.md`](../repro/uefi/stages/woa-acpi182-touch-hid.md)。

## 2026-12-16 晚：Windows 分区导致 Android SPSS 崩溃与 GPT BIT1 修复（acpi181）

- **现象**：安装 Windows 后，从 3 秒选择页/请求页进 Android 会在约 2.4 秒
  早期崩溃；`rawdump` 的 `dmesg_dumps.bin` 显示
  `Kernel panic - not syncing: Panicking, auth and reset failed for remoteproc 188101c.remoteproc-spss`
  （调用栈 `spdaemon → spcom_device_ioctl → rproc_boot → spss_start`）。
- **根因**：`logfs` 的 UEFI 日志显示 `SPSSDxe`/`PILDxe` 报
  `[MountFatExt] Failed to get unique handle`、`pil-SPSS Mount partition
  return Not Found`。`xbl-config.dtb` 的 SPSS 配置以 Microsoft Basic Data
  GUID `ebd0a0a2-b9e5-4433-87c0-68b6b72699c7` 查找唯一 FAT 分区；原来只有
  LUN4 `modem_a`，新增的 LUN0 19 `win_install`、21 `Windows` 也是 Basic
  Data，共 3 个 → UEFI 的 SPSS 预加载失败；Android 内核回退加载 SPSS 时
  `qcom_scm_pas_auth_and_reset()` 失败并触发 vendor panic。不是分区损坏：
  `modem_a` 内容与 076 包 `NON-HLOS.bin` 前缀逐字节一致、`spss1p.*` 哈希
  相同。
- **修复（两步缺一不可）**：
  1. GPT 主/备 19/21 号分区属性置 **BIT1**（`tools/mojito_gpt_hide_windows.py`，
     `--clear` 可撤销），原厂 UEFI `PartitionDxe` 按 EDK2 `OsSpecific` 规则
     跳过 BIT1 分区，只看到唯一 Basic Data `modem_a`，Android 恢复；
  2. 产品固件在 `Mu_Basecore/.../PartitionDxe/Gpt.c` 创建子句柄时不再因
     `PEntryStatus[Index].OsSpecific` 跳过，补丁
     `repro/uefi/patches/woa-partitiond-bit1-expose.patch`，重建 acpi181
     合体 BOOT；否则我们的 UEFI 也看不到 Windows 分区。
- **指纹**：按补丁对原始 CRLF 源树重建 FD
  `40801aded8ffc44aaeeb879c26c084d9f2009e705a7590b2d8baa3b8a57d84d9`
  （作者机实测镜像 FD `961fe77f…`，仅编辑时 LF/CRLF 导致调试段差异）；
  实测合体 BOOT（seq=181,target=0）
  `e87996c62072f4a0dfd761f99c5227601bfca3c9e80c7dc0b2f0b176459bb96b`；
  （seq=181,target=1）
  `2320497b8757f5db1b1a748b03b89d9b00e2ebfa265dc552ba4b8656792252d8`；
  BIT1 GPT 主 entries/HDR 与备 HDR 指纹见
  [`repro/uefi/stages/woa-android-spss-gpt-bit1.md`](../repro/uefi/stages/woa-android-spss-gpt-bit1.md)。
- **实机验证**：Android 启动到 `sys.boot_completed=1`（`ro.build.fingerprint`
  `Lenovo/TB522FU_PRC/TB522FU:17/CQ2A.260712.001/10.076.261103C:user/release-keys`、
  slot `_a`）；用户确认 3 秒选择页选 Android 正常；UEFI 菜单选 Windows 仍到
  Windows 11 登录界面。设备当前为 acpi181、请求页 `target=1`（UEFI 默认，
  音量上进 Android；改 target=0 则 Android 默认）。
- 全部步骤/命令/指纹/排错见
  [`repro/uefi/stages/woa-android-spss-gpt-bit1.md`](../repro/uefi/stages/woa-android-spss-gpt-bit1.md)。
