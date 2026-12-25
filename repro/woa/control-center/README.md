# Mojito 控制中心（WinUI 3，Windows 11 设置风格）

**状态：2026-12-25 实机运行验证（Windows 11 26300 ARM64）**。单窗口 WinUI 3
（Windows App SDK 1.8，浅色 Mica + NavigationView + 卡片），替代此前分散的
`MojitoLink`、`充电阈值`、`Mojito Refresh` 快捷方式，桌面只保留一个
**`Mojito 控制中心`** 图标。

## 功能

- **概览**：电池电量/充电状态/充电上限、当前硬件刷新率、USB 角色与
  MojitoLink 服务状态；快速操作（立即息屏、打开 Windows 显示设置、刷新状态）。
- **电池与充电**：读写 `Services\mojito_batt\Parameters` 的
  `ChargeLimitEnable` / `ChargeLimitEnd`（55–100，步进 5）/
  `ChargeLimitStart`（50–95，步进 5）；切换开关与滑块自动保存（350 ms 防抖），
  约 5 秒下发到 ADSP；显示驱动回读 `ChargeCtrlSeen/End/Start`、
  `ChargeCmdTarget/Start`、`ChargeAck/LastOk/Fails/Result`。
- **显示**：通过 `\\.\MjtRefresh`（`IOCTL 0x222080`）直接设置 30/60/90/120/144 Hz
  DSI/INTF/PLL 硬件时序，读回当前时序（与 `../refresh/src/mojito_rate_ui.c`
  相同表和匹配逻辑）；**屏幕保持常亮**（PowerWrite AC/DC `VIDEOIDLE=0`，
  关闭时恢复 5 分钟）；立即息屏；打开 Windows 显示设置。
- **USB 连接**：读取 `Enum\ACPI\QCOM0C8B\0\Device Parameters\RoleSwitchMode`，
  两个按钮分别写 `C:\ProgramData\MojitoLink\force_function.flag` /
  `force_host.flag`（由 `MojitoLink` 服务设置目标角色并重启 Windows）；
  当前已是目标模式时询问是否直接重启以重新初始化 USB；另有独立
  “重启设备（重新初始化 USB）”。

## 依赖与构建

- Windows 11 ARM64，已安装 **Windows App Runtime 1.8**（本机
  `8000.994.2142.0`；无打包模式 `WindowsPackageType=None`、
  `WindowsAppSDKSelfContained=false`）。
- **.NET 8 SDK** + NuGet 包 `Microsoft.WindowsAppSDK 1.8.260101001`、
  `Microsoft.Windows.SDK.BuildTools 10.0.26100.9457`。在 Windows 上：

```powershell
cd repro/woa/control-center/src
dotnet publish MojitoControlCenter.csproj -c Release -r win-arm64 `
  --self-contained true -p:WindowsAppSDKSelfContained=false -o ..\out
```

> 构建必须在 Windows 上进行（XAML 编译器 `XamlCompiler.exe` 与 MakePri 是
> Windows 工具；Linux 交叉构建只能编译无 XAML 代码）。本机离线构建使用
> `RestoreSources` 指向本地 NuGet 目录，源码不依赖具体缓存路径。

## 安装

管理员 PowerShell：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File install.ps1 -SourceDir .\out
```

`install.ps1` 复制发布目录到 `C:\Program Files\MojitoControlCenter\`，删除旧的
`C:\Program Files\MojitoLink`、`MojitoLink*.lnk`、`充电阈值.lnk`、
启动目录的 `Mojito Refresh.exe`，在公共桌面、`mojito` 桌面与开始菜单建立
唯一快捷方式 **`Mojito 控制中心.lnk`**，并确保 `MojitoLink` 服务为
自动启动 + 3/5/10 秒失败重启。应用 manifest 请求管理员权限（需要写
HKLM 电池参数、Power 设置和刷新率 IOCTL）；启动时会有一次 UAC 确认。

## 实机验证（2026-12-25）

- 发布在设备本机（.NET SDK 8.0.428）编译成功，安装到
  `C:\Program Files\MojitoControlCenter\`（单图标），UIA 与截屏确认四页
  布局、Mica/卡片/NavigationView 均为 WinUI 3 设置风格。
- 充电开关经 UIA 切换：注册表 `ChargeLimitEnable` 0→1→0 正常写回；滑块
  联动、驱动回读文本显示正常。
- 刷新率经 UIA 切到 120 Hz 再切回 144 Hz，`RefreshStatusText` 确认
  “已应用 120 Hz / 144 Hz 硬件时序”，当前硬件率读回 144 Hz。
- 屏幕常亮开关关闭→开启：`KeepAwakeStatusText` 更新，`powercfg` 当前
  AC/DC 显示器超时最终恢复 0。
- 2026-12-25 晚：用户实测外设模式/连接电脑切换正常；`DesiredRole` 失配
  模拟验证 `startup raw role=1` / `startup desired role=2` 时自动恢复
  `RoleSwitchMode=2` 并回到 function/link。

## 边界

- 刷新率写入依赖 `mojito_refresh`（hookless，AUTO_START）；原生 Windows
  设置页的刷新率切换仍不可用，不要用原生页面测试。
- 切换 USB 模式/重新初始化依赖 `MojitoLink` 服务与重启；若开机后主机看不到
  `1209:8752`，可在设备管理器对 `Synopsys USB 3.0 Dual-Role Controller`
  执行“重启设备”（勿选禁用设备），或使用控制中心的“重启设备（重新初始化 USB）”。
- 充电上限只在 `mojito_batt` 驱动正常时生效；设置后查看“驱动状态”。
