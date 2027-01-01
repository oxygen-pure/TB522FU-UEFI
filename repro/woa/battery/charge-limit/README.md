> **历史归档（2026-12-25）：** 本目录的独立充电阈值 UI 已淘汰，功能并入
> `repro/woa/control-center/` 的 `Mojito 控制中心`；`configure_cleanroom.ps1`
> 默认清理旧的 `充电阈值` 快捷方式/`MojitoChargeLimitUI` 任务。仅保留此目录
> 作为旧版复现记录；除非显式 `-EnableLegacyChargeUI`，不要在新 cleanroom 安装。

# Mojito 充电阈值 UI（Windows）

配套 [`../src/mojito_batt.c`](../src/mojito_batt.c) **0.8.6.0+（当前基线 0.9.1.0；本目录仅历史归档）**
的桌面工具，
用于设置停止/恢复充电电量（默认 80% / 75%），并显示电池状态、ADSP 回读、
下发结果。机制与实机验证见 [`../README.md`](../README.md) §3.4。

- `MojitoChargeLimit.ps1`：WinForms 界面；读写
  `HKLM\SYSTEM\CurrentControlSet\Services\mojito_batt\Parameters` 的
  `ChargeLimitEnable/End/Start`，显示电量、`root\wmi BatteryStatus`
  充放电状态与功率、`ChargeCtrl*` 回读、`ChargeAck/ChargeLastOk/Fails`。
- `MojitoChargeLimit.vbs`：隐藏调用计划任务 `MojitoChargeLimitUI`，避免
  控制台窗口和 UAC 提示。
- `install.ps1`：管理员 PowerShell 中运行，复制文件到
  `C:\ProgramData\MojitoChargeLimit\`，注册 `MojitoChargeLimitUI`
  （当前用户、Interactive、Highest、隐藏 PowerShell），并创建桌面与开始
  菜单快捷方式 `充电阈值.lnk`（图标为 `powercpl.dll`）。

```powershell
# 在解压后的本目录，管理员 PowerShell：
powershell -NoProfile -ExecutionPolicy Bypass -File .\install.ps1
# 指定其他本地用户（在 SYSTEM/其他管理员会话下安装时）：
powershell -NoProfile -ExecutionPolicy Bypass -File .\install.ps1 -User mojito
```

安装后双击桌面/开始菜单“充电阈值”即可。Windows 设置中不提供此设备的
OEM 充电上限页面。停充后系统仍由外接电源供电，电池电量不会下降；如需
恢复充电，将恢复阈值设为低于当前电量并重新应用，或拔掉外接电源让电量
降到恢复阈值以下再接入（详见父 README §3.4、§4.1）。

卸载：删除桌面/开始菜单 `充电阈值.lnk`，注销计划任务
`Unregister-ScheduledTask -TaskName MojitoChargeLimitUI -Confirm:$false`，
并删除 `C:\ProgramData\MojitoChargeLimit\`；驱动参数可保留或删除
`ChargeLimitEnable` 等值恢复默认不限制。
