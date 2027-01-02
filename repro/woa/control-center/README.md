# Mojito 控制中心（WinUI 3，Windows 11 设置风格）

**状态：2026-12-31 实机运行验证（Windows 11 26300 ARM64；显示页改为直接调用
Windows 原生显示 API，保留笔优先自动 120Hz 与触摸 1.3.29.0 WDT 抑制）。**单窗口 WinUI 3
（Windows App SDK 1.8，浅色 Mica + NavigationView + 卡片），替代并清理此前分散的
`MojitoLink`、`充电阈值`、`Mojito Refresh` 程序/快捷方式/任务；桌面（公共桌面）
与开始菜单只保留一个 **`Mojito 控制中心`** 图标，不再向启动目录放任何快捷方式
或旧 UI。

> **2026-12-31 晚 v3 GPU 栈说明：** Helper 二进制/源码未变
> （`MojitoRefreshApply.exe` 18,944 B `0bd2008c…`）。v3 KMD 下使用
> `repro/woa/refresh/src/mojito_refresh_diag.c` 构建的状态/笔时序驱动；它
> 在状态里报告 `Reserved[0]` bit0 `MJTR_CAP_NATIVE_MODES` 作为原生切档就绪能力（不再伪报 `HookInstalled/HookMode`），
> 使 helper 的 `driver_native_hook()` 走原生 `ChangeDisplaySettingsExW`
> 并同步 OS/硬件，而不是只写 MDSS；笔优先 120Hz 仍由 helper 通过
> `\\.\MjtRefresh` `CMD_APPLY` 直接切硬件时序。详见
> [`../gpu/v3/README.md`](../gpu/v3/README.md) 与
> [`../refresh/README.md`](../refresh/README.md)。
>
> **2027-01-02 标准化第 1 项（控制接口）：** `mojito_touch 1.3.30.x` 新增
> `\\.\MojitoTouch` KMDF 控制设备（`repro/woa/include/mojito_touch_api.h`）。
> 新 helper `MojitoRefreshApply.exe` `7c74b276…`（20,480 B，源
> `refresh_apply.c`）优先用 `QUERY`/`BUMP_MODE`/`SET_PEN` IOCTL 读写
> `WorkerSeq`/笔活动计数/`ModeSwitchSeq`/`PenWant`/`PenArm`，并通过
> `\\.\MojitoPen` `QUERY` 读取 `HallNear`/`HidActivity`；IOCTL 不可用时
> 回退旧 `Services\mojito_touch\Status` / `mojito_pen\Status` 注册表；驱动
> 继续镜像状态/遥测并采纳旧注册表写入。`MainWindow.xaml.cs` 的
> `BumpModeSwitch` 也已改为优先 `BUMP_MODE`、失败回退注册表，但 WinUI 二进制
> 需在 Windows 上重建（Linux 无法执行 XamlCompiler.exe），当前部署的控制中心
> 仍走注册表回退。

## 功能

- **概览**：电池电量/充电状态/充电上限、当前硬件刷新率、USB 角色与
  MojitoLink 服务状态；快速操作（立即息屏、打开 Windows 显示设置、刷新状态）。
- **电池与充电**：读写 `Services\mojito_batt\Parameters` 的
  `ChargeLimitEnable` / `ChargeLimitEnd`（55–100，步进 5）/
  `ChargeLimitStart`（50–95，步进 5）；切换开关与滑块自动保存（350 ms 防抖），
  约 5 秒下发到 ADSP；显示驱动回读 `ChargeCtrlSeen/End/Start`、
  `ChargeCmdTarget/Start`、`ChargeAck/LastOk/Fails/Result`。关闭限制时
  ADSP 原生回读 `ChargeCtrlEn=1 / Start=95 / End=100` 是固件常态（API 始终
  enable=1，target=100/delta=5 表示不限制），UI 明确显示“不限制（充满 100%）/
  阈值目标 100% / 95%”，不再让用户误以为阈值仍生效。
- **显示**：2026-12-31 起显示页改档直接调用 Windows 原生显示 API
  `EnumDisplaySettingsW` + `ChangeDisplaySettingsExW`（3840×2560、
  30/60/90/120/144 Hz）；137 栈由 `mojito_refresh` hook-only 驱动同步 MDSS
  时序与 qcom 上下文，v3 栈由 KMD 原生实现时序、`mojito_refresh_diag` 仅保留
  状态/笔时序兼容接口；真正切换前先在 UI 侧递增
  `Services\mojito_touch\Status\ModeSwitchSeq`（配合触摸 1.3.29.0 的 WDT 抑制，
  不必等助手检测），成功后写 `RefreshRate` 与 `BaseRefreshRate`。**只有
  144 Hz 用 `CDS_UPDATEREGISTRY` 持久化为 Windows 启动模式**；30/60/90/120
  用 flags=0 仅切换当前会话，不写启动模式。原因：冷启动直接按非 144 档
  （实测 120 Hz）初始化面板会带背光黑屏——启动模式设置早于 qcom setter 钩子
  安装；`MojitoRefreshApply.exe` 启动时若发现 OS 不是 144，先原生切到 144
  并持久化，再以不持久化方式切到 `BaseRefreshRate`；正常开机始终 144，登录
  +20 s 后助手再原生切到用户档位（120/90/60/30），下次启动不会再黑屏。
  外部应用/Windows 设置切到非 144 时，助手检测到 OS 变化后也会短暂经 144
  重置持久化启动模式再回到目标档。驱动 `\\.\MjtRefresh`（`IOCTL 0x222080`）
  仅用于读回硬件时序/钩子状态和笔页诊断，UI 不再用 `CMD_APPLY` 改档（旧
  `mojito_rate_ui.c` 已移除）。`MojitoRefreshApply.exe` 仍负责登录恢复、
  电池动态刷新、笔优先策略，以及外部 OS 模式变化的回写（保持
  `BaseRefreshRate`/`RefreshRate` 一致）。
  登录后 +20 s 的任务 `MojitoRefreshRestore`（`MOJITO\<User>` 交互会话，
  Highest，无执行时长限制）运行 `MojitoRefreshApply.exe`，启动时应用上次
  选择并常驻检测输入；**电池动态刷新**（2026-12-28）：插电时应用保存的
  `RefreshRate`；用电池且 `RefreshRate=144`、`DynamicRefresh=1` 时，最近
  `BatteryIdleMs`（默认 8000 ms）内有键鼠/触摸输入则用 `BatteryActiveRate`
  （默认 120 Hz，兼容手写笔），无输入后降到 `BatteryIdleRate`（默认 60 Hz）；
  手动选 30/60/90/120 时按固定值走。显示页提供“电池动态刷新”开关，
  直接读写 `DynamicRefresh`（UIA 已验证 1→0→1 写回）；这是基于硬件时序 IOCTL 的软件策略，
  不是 Windows 原生 DRR；全屏视频/游戏无输入时也会在 8 s 后降 60 Hz。
  **笔优先自动切换（2026-12-30）**：`MojitoRefreshApply.exe` 读取
  `Services\mojito_pen\Status` 的 `HallNear`/`HidActivity` 与
  `Services\mojito_touch\Status` 的笔帧计数；笔离开磁吸位（或触摸膜有动作，
  包括拿起笔的 `0x0605`）即通过 IOCTL 切到 120Hz 并向触摸驱动
  `Status\PenWant=1` + `Status\PenArm` 递增请求，让 `mojito_touch 1.3.29.0`
  执行规范化重使能（关扫描/support 0 → support 1 → 200ms → scan×2）；笔放回磁吸位（双次防抖）
  恢复用户档位。`PenPriority`（默认 1）为开关；真实用户选择存在
  `BaseRefreshRate`，笔模式期间 `RefreshRate` 临时为 120，防止控制中心启动时
  `ApplySavedRefreshIfNeeded` 把保存的 144 覆盖到硬件；助手每 200ms 校验实际
  MDSS 时序并在被覆盖时重新施加目标。2026-12-30 笔时序加固：切到 120 并确认
  硬件到位后才写 `PenWant=1` 并递增 `PenArm`；**笔模式只切硬件 MDSS 时序
  120，不调用 `ChangeDisplaySettingsExW`、不改 Windows 系统模式**，因此拿起/
  放回不闪屏（系统设置仍显示用户档位如 144）；离开笔模式先写 `PenWant=0` 并
  保持 120 时序 250 ms 让触摸关笔，再切回 `BaseRefreshRate`；目标为 120
  （电池动态/基础 120）时保持 120。笔拿起时即使硬件已是 120 也重发 `PenArm`；
  助手重启若检测到活动笔会话（硬件 120、`PenWant=1`、`PenEnableStatus!=0`）
  直接接管；启动时若笔在磁吸外不自动切 120。Windows 原生模式切换用于用户/
  应用改档（系统设置或 `RefreshRate` 变化时助手用 `ChangeDisplaySettingsExW`
  同步）；**2026-12-31 启动模式安全修复后，助手只在目标为 144 Hz 时使用
  `CDS_UPDATEREGISTRY` 持久化启动模式，非 144 用 flags=0 仅切当前会话**；若
  检测到启动于非 144（旧持久化配置），先持久化切 144 再以非持久方式切回
  `BaseRefreshRate`；外部应用/设置切非 144 也短暂经 144 重置启动模式再回目标档
  （避免启动使用陈旧 120Hz 配置而长黑屏）；每次原生切档前递增
  `Services\mojito_touch\Status\ModeSwitchSeq`，配合 `mojito_touch 1.3.29.0`
  抑制切档瞬时 FD/FE WDT 误判。实机验证笔可正常书写、放回/拿起不闪屏、Windows 模式与硬件在放回后
  同步回 144（30/60/90/144 真实笔帧仍受 TDDI 原生 120Hz 限制）。
  **屏幕保持常亮**（PowerWrite AC/DC `VIDEOIDLE=0`，关闭时恢复 5 分钟）；
  立即息屏；打开 Windows 显示设置。
- **手写笔**（2026-12-29，2026-12-30 扩展）：概览页手写笔卡片；独立“手写笔”页读取
  `HKLM\SYSTEM\CurrentControlSet\Services\mojito_touch\Status` 的
  `PenFrames/PenTailFrames/PenTailReports/PenBattery/PenAuxByte/PenPressure/
  PenTiltX/PenTiltY/PenByte77/PenTouchInfo/PenId*`，显示手写笔电量、
  笔尖/笔尾帧数、最近压力/倾斜、笔身传感原始值、笔 ID 状态；
  **不再标注“侧键”**（原装笔无实体侧键）。提供“切换到 120 Hz（手写笔模式）”
  和“恢复 144 Hz”按钮（复用 `mojito_refresh` 与 `RefreshRate` 持久化）。
  手写笔页 2026-12-30 重构为：顶部状态卡（电量大字 + 磁吸/连接状态 + 手势摘要 + 120/144 Hz 模式按钮）、
  **触膜手势**卡（`GestureName/GestureLast/GestureTime/GestureCount/TouchfilmEnabled` 与
  **双击/上滑/下滑/捏压/笔尾 5 个动作下拉框 + 总开关 + 恢复默认动作按钮**，直接写
  `Services\mojito_pen\Parameters` 的 `DoubleTapAction/SwipeUpAction/SwipeDownAction/
  SqueezeAction/TailAction/ActionEnable`，立即生效；动作包括无操作、复制/粘贴、
  PageUp/PageDown、音量/静音、播放暂停/切曲、撤销、截图、打开控制中心、显示桌面、任务视图）、
  **磁吸充电**卡（`Present/Docked/Charging/Soc/ChargeState`，显示磁吸就位/充电中/已充满/
  笔身电量）、**手写笔测试区域**卡（可在区域内用笔/鼠标/触摸书写，显示设备类型、压力、
  坐标并清空）和底部单一的**调试信息**卡（触摸报告/CPS/BLE/触摸三路电量、Hall 原始值、
  手势 raw 与笔 ID 等诊断聚合）。电量统一优先顺序：磁吸在位用 CPS `Soc`，否则用
  `MojitoPen` 从 BLE Battery Service 读取的 `BleBattery`，最后回退触摸驱动的 `PenBattery`，
  大电量卡片与磁吸充电卡片始终使用同一数值。
- **USB 连接**：读取 `Services\MojitoLink\Parameters\DesiredRole`（服务持久
  权威，缺失才回退 `RoleSwitchMode`）；两个按钮无论当前显示为何都写
  `C:\ProgramData\MojitoLink\force_function.flag` /
  `force_host.flag`（服务无条件设置目标角色并重启 Windows，已是当前模式
  也重启以重新初始化 USB）；另有独立“重启设备（重新初始化 USB）”。

## 依赖与构建

- Windows 11 ARM64；`MojitoControlCenter.csproj` 默认
  `WindowsPackageType=None`、**`WindowsAppSDKSelfContained=true`**（自带
  Windows App SDK 1.8 运行时，发布目录约 226 MB），不再依赖机器预装
  Windows App Runtime 1.8，适合全新 cleanroom 复现。若改为 `false` 则要求
  系统已安装 Windows App Runtime 1.8（本机 `8000.994.2142.0`）。
- **.NET 8 SDK** + NuGet 包 `Microsoft.WindowsAppSDK 1.8.260101001`、
  `Microsoft.Windows.SDK.BuildTools 10.0.26100.9457`。在 Windows 上：

```powershell
cd repro/woa/control-center/src
dotnet publish MojitoControlCenter.csproj -c Release -r win-arm64 `
  --self-contained true -p:WindowsAppSDKSelfContained=true -o ..\out
```

> **全新 cleanroom 构建注记（2026-12-28）**：如果之前在设备上用过
> `EnableMsixTooling=false` 或手动生成 PRI，必须删除 `bin/`、`obj/` 后
> 重新执行上面的标准 `dotnet publish`。否则增量构建可能保留一个 704 B 的
> 空 `MojitoControlCenter.pri` 且发布目录缺少内嵌 XBF，应用启动即崩在
> `Microsoft.UI.Xaml.dll`（`0xc000027b`/`0x802b000a`）。正确产物 PRI 约
> 1.36 MB（内嵌 `App.xbf`/`MainWindow.xbf`），无需散装 XBF 文件。

> **2026-12-31 重建验证（当时版）**：在 Windows ARM64 设备上安装 .NET 8 SDK（`win-arm64`）
> + 离线 NuGet feed，执行同一条 `dotnet publish ... -o out` 成功（41 s，
> 499 文件，`MojitoControlCenter.pri` 1,363,032 B，`MojitoControlCenter.exe`
> 276,992 B `9F71B4D5…`）；`install.ps1` 当时保留 `MojitoRefreshApply.exe`
> `81bb0281…`（历史值，当前见下方 `0bd2008c…`）与 `MojitoPen` 目录，安装后实机启动验证（session 1 PID 存活）并
> 更新状态文字为“助手同步 Windows 显示模式”。

> **2026-12-31 原生直调重建验证（当时版，后续被下方 `5655CF89…` 电池/启动模式版取代）**：`MainWindow.xaml.cs` 源 `82121c2b…`；设备端
> `dotnet publish` 24 s，499 文件，`MojitoControlCenter.pri` 1,363,032 B；apphost
> `MojitoControlCenter.exe` 276,992 B `9F71B4D5…`（未变），托管程序集
> `MojitoControlCenter.dll` 238,080 B `F9829A4D79D22CCB5E5E07096C105602A4B06927244DF4C027189F68A6D927ED`（历史值）；
> `install.ps1` 保留 `MojitoRefreshApply.exe 81bb0281…` 与 `MojitoPen`。UIA
> 实机逐档点击 120→90→60→30→144：每次 OS 模式、`RefreshRate/BaseRefreshRate`
> 与 MDSS 硬件时序一致；`mojito_refresh` `HookCalls` 0→5、`LastHookRate`
> 逐档匹配（`ApplyCalls` 同步增加是钩子内部施加时序的计数，不是 UI 走
> `CMD_APPLY`）；`ModeSwitchSeq` 每次 +2（UI 自增 + 助手检测 OS 变化回写），
> `FwRecoveryCount` 9→9 不增长；状态文本显示“已切换到 X Hz（Windows 原生显示
> 模式）”。验证后已清理设备端 SDK/feed/临时脚本与测试任务。

> **2026-12-31 电池/启动模式修复重建**：`MainWindow.xaml.cs` 源
> `08c672ee…`，`MojitoControlCenter.dll` 238,592 B
> `5655CF89F9E0652491FFEBEBE1D3C0560823D0FF53475DBE406D29D9AAAD3D73`
> （apphost `9F71B4D5…` 未变，499 文件，PRI 1,363,032 B）；重编助手
> `MojitoRefreshApply.exe` 18,944 B `0bd2008c…`（源 `refresh_apply.c`
> `b6e6f0cd…`，两次 `/Brepro` 构建一致），安装保留 `MojitoPen`。UIA 实测
> 144→120：active/OS 与 `RefreshRate/BaseRefreshRate` 为 120/120，但
> `GraphicsDrivers\Configuration` 的 `VSyncFreq` 仍为 144
> (`1456358400/10113600`)；模拟 Windows 设置外部 `ChangeDisplaySettingsExW`
> 144→120（带 `CDS_UPDATEREGISTRY`）后持久值仍被助手重置为 144、active 120；
> 电池页文案实测包含“不限制（充满 100%）/ 阈值目标 100% / 95% / ADSP Enable=1”。
> 同时验证助手重启时非 144 启动恢复路径（144→120 两次原生切换，hook 调用计数
> 增加 2、持久启动模式保持 144）。设备端 SDK/feed/临时脚本后续清理。

同时发布 `MojitoPen` 手写笔助手（可选但推荐；不发布时控制中心仍可显示已有状态，
但触膜手势和 `mojito_pen` 服务自动拉起不会启用）：

```powershell
cd repro\woa\stylus\helper
dotnet publish MojitoPen.csproj -c Release -r win-arm64 --self-contained true -o out
# 把 out\ 整个目录复制到 Control Center 发布目录下的 MojitoPen\ 子目录
```

`MojitoRefreshApply.exe` 是无 CRT 原生 ARM64 小工具（源码 `src/refresh_apply.c`，
**18,944 B sha256 `0bd2008cbed22287f5e7b07ece1306f7246e0d49fac3abea8e1b6baed08904c5`**；
历史 17,408 B `81bb0281…` 已随 2026-12-31 启动模式安全修复被取代），
Linux 交叉构建后放进 `out/`（`build_refresh_apply.sh` 链接 `/Brepro`，
所以同一源码产物 sha256 可复现；链接 kernel32/AdvAPI32/User32，因动态刷新与原生
模式同步使用 `GetSystemPowerStatus`/`GetLastInputInfo`/`EnumDisplaySettingsW`/
`ChangeDisplaySettingsExW`；还读 `mojito_touch`/`mojito_pen` Status 并写
`PenArm`/`RefreshRate`/`BaseRefreshRate`，且仅对 144 持久化启动模式）：

```bash
SDK_PKG=/path/to/sdk/pkg CLANG_BIN=/path/to/clang/bin \
  bash src/build_refresh_apply.sh /path/to/out/MojitoRefreshApply.exe
```

> 控制中心 WinUI XAML 必须在 Windows 上构建（`XamlCompiler.exe`/MakePri 是
> Windows 工具）；Linux 交叉构建只能编译 `MojitoRefreshApply.exe` 与
> `MojitoPen`（2026-12-30 已验证 .NET 8 SDK 在 Linux 上 `dotnet publish`
> `MojitoPen.csproj -c Release -r win-arm64 --self-contained true
> -p:EnableWindowsTargeting=true -o out` 可用）。本机离线构建使用
> `RestoreSources` 指向本地 NuGet 目录，源码不依赖具体缓存路径。

## 安装

管理员 PowerShell：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File install.ps1 -SourceDir .\out
```

`install.ps1` 复制发布目录到 `C:\Program Files\MojitoControlCenter\`，停止旧
`Mojito Refresh` 进程并清理 `Mojito Refresh.exe`、`MojitoLink`、`充电阈值`
的旧程序/快捷方式/启动项/任务（包括启动目录、`MojitoRefreshDriver`、
`MojitoChargeLimitUI`、`C:\ProgramData\MojitoChargeLimit`），只在**公共桌面**
与开始菜单程序目录建立 **`Mojito 控制中心.lnk`**（不再建用户桌面/启动目录
重复项），确保 `MojitoLink` 与 `mojito_refresh` 服务自动启动、恢复策略已设，
并注册/立即启动 `MojitoRefreshRestore` 任务（`MOJITO\<User>` 交互会话 Highest，
登录后 +20 s，无执行时长限制，运行 `MojitoRefreshApply.exe` 应用保存刷新率、
执行电池动态刷新与笔优先 120Hz），同时创建
`Services\MojitoControlCenter\Parameters` 下的默认值（`RefreshRate=144`、
`BaseRefreshRate`（缺失时取当前 RefreshRate）、`PenPriority=1`、
`DynamicRefresh=1`、`BatteryIdleRate=60`、`BatteryActiveRate=120`、
`BatteryIdleMs=8000`）。应用 manifest 请求管理员权限（写 HKLM 电池参数、
显示/触摸状态参数与 Power 设置；`MjtRefresh` IOCTL 仅作状态/诊断读取）；
启动时会有一次 UAC 确认。

## 实机验证（2026-12-25）

- 发布在设备本机（.NET SDK 8.0.428）编译成功，安装到
  `C:\Program Files\MojitoControlCenter\`（单图标），UIA 与截屏确认四页
  布局、Mica/卡片/NavigationView 均为 WinUI 3 设置风格。
- 充电开关经 UIA 切换：注册表 `ChargeLimitEnable` 0→1→0 正常写回；滑块
  联动、驱动回读文本显示正常。
- 刷新率经 UIA 切到 120 Hz 再切回 144 Hz：`RefreshRate` 保存值 120→144，
  `MojitoRefreshApply.exe` 日志 `apply rate=144 status=0x0 ok=1`，任务
  `MojitoRefreshRestore` 已注册；当前硬件率读回 144 Hz。
- 屏幕常亮开关关闭→开启：`KeepAwakeStatusText` 更新，`powercfg` 当前
  AC/DC 显示器超时最终恢复 0。
- 2026-12-25 晚：用户实测外设模式/连接电脑切换正常；`DesiredRole` 失配
  模拟验证 `startup raw role=1` / `startup desired role=2` 时自动恢复
  `RoleSwitchMode=2` 并回到 function/link。
- 2026-12-25 夜：改为 `WindowsAppSDKSelfContained=true` 在本机重建并安装
  （325 个文件、226 MB），启动正常；清理了启动目录里仍在运行的旧
  `Mojito Refresh.exe`（此前文件被进程占用，删除日志误报已删）以及重复
  快捷方式，桌面/开始菜单只各留一个 `Mojito 控制中心.lnk`，启动目录无
  应用快捷方式。
- 2026-12-28 全新 B 方案 cleanroom：清空 `bin/obj` 后标准 `dotnet publish`
  生成完整 1.36 MB PRI（内嵌 XBF）；安装 500 个文件（无散装 XBF），UIA
  验证四页正常、充电上限回读 `Ack=2`、当前 144 Hz、USB 连接电脑模式正常，
  重启后从桌面/计划任务手动启动也正常。
- 2026-12-29 手写笔页：设备上清空 `bin/obj` 后标准 `dotnet publish`（PRI
  1,360,856 B，500 文件），在 `MOJITO\mojito` 交互会话启动验证无崩溃；
  手写笔报告 `PenFrames=408`、`PenBattery=100`、压力/倾斜正常；app 读取
  驱动 Status 并显示手写笔页/概览卡片。1.3.24.0 后再次重建安装（用户会话
  PID 8852 运行正常），页面改为笔尖/笔尾/笔身传感原始值；用户确认触摸与
  笔尖测量正常、笔尾可作为橡皮擦。
- 2026-12-28 电池动态刷新：临时 `TestForceDc=1`（仅测试构建，最终源码已移除）
  下 Helper 日志 `apply rate=60 ok=1` → 模拟鼠标输入后 `apply rate=120 ok=1`
  → 8 s 无输入回到 `apply rate=60 ok=1`；移除测试键回到 AC 后
  `apply rate=144 ok=1`。最终二进制 `D3987472…`（5,120 B）以 `MOJITO\mojito`
  Session 1 运行，任务 `AtLogOn +20s / Interactive / Highest / PT0S`。
  2026-12-28 重建 WinUI 控制中心（500 文件，PRI 1,359,120 B），UIA 确认显示页
  出现“电池动态刷新”开关：初始 On，切换后 `DynamicRefresh=0`、状态文字变为
  “已关闭：始终使用上方选择的刷新率”；再切回 On 后注册表恢复 `1`。

- 2026-12-30 笔优先自动切换：`MojitoRefreshApply.exe` + `mojito_touch 1.3.28.0`
  + `MojitoPen`（`HidActivity`）实机验证：磁吸位 144Hz；拿起笔自动切 120Hz 并
  重发 `0x7B`/`0x7F 0x10`（`PenArmAck` 递增，`PenFrames` 正常）；放回磁吸自动回到
  144Hz 且不误跳 120；`BaseRefreshRate=144`/`RefreshRate` 随笔模式在 144/120 间
  切换，控制中心重启不再覆盖笔模式。用户确认“现在正常了”。
- 2026-12-30 原生刷新率切换修复（native hook-only `mojito_refresh` 18,456 B
  `4e92988d…` + 当时 `MojitoRefreshApply.exe` 17,408 B `81bb0281…`，后者
  2026-12-31 更新为 18,944 B `0bd2008c…`）：标准
  `ChangeDisplaySettingsExW` 切 120→144 均 rc=0，OS `3840x2560@120/144`，
  MDSS 寄存器与模式表一致，钩子 `installed=1 mode=2` 且 `hookcalls` 递增，
  助手日志 `activity=5`、`RefreshRate`/`BaseRefreshRate` 同步；重启后服务
  自动加载钩子、144 模式正常。修复细节见 `../refresh/README.md` §6。

## 边界

- 刷新率写入依赖 `mojito_refresh` 服务（137 用 hook-only 修复版；v3 用 status/笔时序 `mojito_refresh_diag`；均 AUTO_START）；
  Windows 原生设置页和标准 `ChangeDisplaySettingsEx` 均可切换 30/60/90/120/144。
  手写笔只在 **120Hz 原生时序**有笔帧，30/60/90/144Hz 本身不支持（TDDI/固件限制）；日常使用由
  笔优先自动切换处理（拿起笔→120Hz，放回磁吸→恢复 `BaseRefreshRate` 144Hz），
  无需手动切换。`mojito_touch 1.3.29.0` 在切 120 后通过 `PenArm` 重发
  `0x7B`+`0x7F 0x10` 重使能；格式 `0x02` 笔尾报告映射为 HID Invert/Eraser；
  笔身滑动/捏合由 `MojitoPen` 通过 BLE touchfilm 手势接入；磁吸充电由
  `mojito_pen`（CPS8601 + OCH1909 Hall）读取并在手写笔页显示。
- 电池动态刷新是用户态软件策略（`GetLastInputInfo` + `mojito_refresh` 硬件
  时序 IOCTL），不是 Windows 原生 DRR：只检测最近输入，不分析画面内容；
  全屏视频/游戏无输入时会在 8 s 后降到 60 Hz，需要高刷新时可手动在控制中心
  固定 120/144，或把 `DynamicRefresh` 设为 0。
- 切换 USB 模式/重新初始化依赖 `MojitoLink` 服务与重启；若开机后主机看不到
  `1209:8752`，可在设备管理器对 `Synopsys USB 3.0 Dual-Role Controller`
  执行“重启设备”（勿选禁用设备），或使用控制中心的“重启设备（重新初始化 USB）”。
- 充电上限只在 `mojito_batt` 驱动正常时生效；设置后查看“驱动状态”。
