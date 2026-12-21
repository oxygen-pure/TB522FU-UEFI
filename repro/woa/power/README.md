# Windows 电源模式 CPU SCMI 驱动（`mojito_pwr.sys`）

**状态：2026-12-21 实机验证（acpi219 + `mojito_pwr` 0.1）。** 本目录提供
`mojito_pwr.sys`：把 Windows 11 的“电源模式”选择（最佳能效 / 平衡 / 最佳
性能）映射为 CPUCP SCMI performance protocol（0x13）的 CPU 频率上下限与
自适应 DVFS，解决本机 `Kernel-Processor-Power` 没有 ACPI `_CPC`/PEP
性能状态、电源模式切换不生效的问题。

> 说明：这是 SCMI CPU 电源驱动，使用 Windows ACPI 电源设置回调
> （`PoRegisterPowerSettingCallback`）监听电源模式；不需要修改 UEFI/DSDT
> （acpi219 保持），也不依赖额外用户态服务。

## 硬件与协议

- CPU 拓扑：8 核，domain 0 = cpu0–5（6×性能核，384–3532.8 MHz，16 级），
  domain 1 = cpu6–7（2×prime 核，1017.6–4473.6 MHz，16 级；CPUCP 在双
  prime 核忙碌时由固件封顶约 4.09 GHz）。
- CPUCP SCMI：shmem 物理地址 `0x17B4E000`，TX doorbell `0x17830000 +
  0x104`（SM8750 布局，与 `sm8750.dtsi` 的 `sram@17b4e000` /
  `mailbox@16430000` 对应）；SCMI protocol `0x13`。
- 驱动启动时查询 `PERF_PROTOCOL_VERSION (0x0)`、`PERF_PROTOCOL_ATTRIBUTES (0x1)`、
  `PERF_DESCRIBE_DOMAIN (0x3)`、`PERF_LEVEL_GET (0x8)`，通过
  `PERF_LEVEL_SET (0x7)` 写频率等级；实测 `ScmiVersion=0x00040000`、
  `ScmiDomains=2`、`Dom0SustKHz=3532800`、`Dom1SustKHz=4089600`、
  `Dom0InitLevel=8`、`Dom1InitLevel=0`、`LastStatus=0`。
- 自适应 governor（每个 40 ms，可用 `PeriodMs` 调整）：读取每个 CPU 的
  `ZwQuerySystemInformation(8)` busy/idle 统计，取每个 cluster 最忙的核心，
  选择覆盖 `busy * current * Headroom` 的最强 SCMI level；下降沿有
  `DownHoldMs`（默认 200 ms）和一个步进最多降 4 级限制；空闲回落到
  384 MHz / 1017.6 MHz。温度限制默认交给 Qualcomm CPUCP/LMh 固件；
  `Eco=1` 时按 TSENS hotspot 做 90 °C/±5 °C 的软上限（`ThermalC10` 等可调）。

## Windows 电源模式映射

驱动注册以下 `PoRegisterPowerSettingCallback`：
`GUID_POWERSCHEME_PERSONALITY`、`GUID_POWER_SAVING_STATUS`、
`GUID_ACDC_POWER_SOURCE`、`GUID_PROCESSOR_PERF_ENERGY_PERFORMANCE_PREFERENCE`，
并读取 `HKLM\SYSTEM\CurrentControlSet\Control\Power\User\PowerSchemes` 的
`ActiveOverlayAcPowerScheme` / `ActiveOverlayDcPowerScheme`（每 1 s 刷新）：

| Windows 电源模式 | Overlay GUID | `PowerMode` | 行为 |
|---|---|---:|---|
| 最佳能效 / 节能模式 / Power Saver | `961cc777-2547-4f9d-8174-7d86181b8a7a` | 0 | `maxL0=10`（2.40 GHz）、`maxL1=9`（3.072 GHz）、`headroom=115`、`Eco=1` |
| 平衡（默认/无 overlay） | — / `00000000-…` | 1 | 全范围 `0..15`、`headroom=125`、`Eco=0` |
| 最佳性能 / High Performance / Ultimate Performance | `ded574b5-45a0-4f42-8737-46345c09c238`、`3af9b8d9-7c97-431d-ad78-34a8bfea439f`、`e9a42b02-d5df-448d-aa00-03f14749eb61` | 2 | `minL0=8`（2.75 GHz）、`minL1=6`（2.44 GHz）、全范围上限、`headroom=160` |

`FollowPowerMode=1`（默认）时，以上映射覆盖手动 `Mode/MinLevel/MaxLevel`；
将它设为 `0` 可恢复手动控制。所有参数在服务和驱动注册表键
`HKLM\SYSTEM\CurrentControlSet\Services\mojito_pwr` 下；每次 1 s 重新读取。
DC（电池）模式读取 `ActiveOverlayDcPowerScheme`，未设置时按平衡处理。

## 构建与签名

```bash
cd repro/woa/power
YARP_ROOT=/path/to/YARP
OUT=$PWD/out
OSSLC=/path/to/osslsigncode CERT=/path/to/mjt.crt KEY=/path/to/mjt.key \
  src/build.sh "$YARP_ROOT" "$OUT"
# -> out/mojito_pwr.sys（clang-19/lld-link，装载 loadcfg.c，ARM64 WDM）
```

驱动是 legacy kernel service（无 PnP INF）；在 Windows 上以测试证书签名
后安装（测试签名环境，证书需信任）：

```powershell
Copy-Item C:\Windows\Temp\mojito_pwr.sys C:\Windows\System32\drivers\mojito_pwr.sys -Force
sc.exe create mojito_pwr type= kernel start= auto binPath= '\SystemRoot\System32\drivers\mojito_pwr.sys' DisplayName= 'Mojito TB522FU CPU power modes (SCMI)'
sc.exe start mojito_pwr
# 卸载: sc.exe stop mojito_pwr; sc.exe delete mojito_pwr
```

## 实机验证（2026-12-21，acpi219）

- 安装后服务自动运行：`Get-Service mojito_pwr` = Running / Automatic；
  SCMI 诊断见上，`SetErrors=0`、`LastStatus=0`。
- 用 `PowerSetActiveOverlayScheme`（Windows 设置电源模式使用的同一 API）
  切换模式，并在 8 线程 CPU 负载下读取驱动注册表：

| 电源模式 | PowerMode | Overlay | 负载下 Cur0 / MHz0 | Cur1 / MHz1 | SetErrors |
|---|---:|---:|---|---|---:|
| 平衡 | 1 | 1 | 15 / 3532 MHz | 3 / 1689 MHz | 0 |
| 最佳能效 | 0 | 0 | 10 / 2400 MHz | 0 / 1017 MHz | 0 |
| 最佳性能 | 2 | 2 | 15 / 3532 MHz | 6 / 2438 MHz | 0 |
| 平衡（恢复） | 1 | 1 | 15 / 3532 MHz | 0 / 1017 MHz | 0 |

空闲时自动回落到 384 MHz / 1017 MHz；`Sets` 增长、`SetErrors=0`。

### 重启验证（2026-12-21 下午）

`shutdown /r /f` 重启 Windows 后：
- `Get-Service mojito_pwr` = `Running` / `Automatic`；
- SCMI 诊断保持 `ScmiVersion=0x00040000`、`ScmiDomains=2`、
  `Dom0SustKHz=3532800`、`Dom1SustKHz=4089600`、`Dom0InitLevel=8`、
  `Dom1InitLevel=0`、`LastStatus=0`、`SetErrors=0`；
- 默认平衡模式 `PowerMode=1`、`OverlayClass=1`；启动负载下
  `Cur0=15`（3532 MHz）、`Cur1=15`（4473 MHz）、`Sets` 增长（实机 22 次）；
- 同一启动中 `ACPI\MJTUC001\0`（`mojito_ucsi` 0.1.3.0）与
  `ACPI\MJTB0001\0`（`mojito_batt` 0.4.0.0）均为 OK，触控/按键/蓝牙设备
  正常；重启后无需手动起服务。

## 诊断

```powershell
Get-ItemProperty HKLM:\SYSTEM\CurrentControlSet\Services\mojito_pwr |
  Select-Object PowerMode,AcDc,EnergySaver,Epp,OverlayClass,PersonalityClass,
    PowerCbCount,Mode,FollowPowerMode,Cur0,MHz0,Cur1,MHz1,Util0,Util1,
    SocC10,EffEco,Throttle,PeakThrottle,Sets,SetErrors,Ticks,LastStatus,
    ScmiVerStatus,ScmiVersion,ScmiDomStatus,ScmiDomains,
    Dom0Status,Dom0Attr,Dom0SustKHz,Dom0InitLevel,
    Dom1Status,Dom1Attr,Dom1SustKHz,Dom1InitLevel
```

常用调参（写入服务键后 1 s 生效）：`FollowPowerMode=0` 手动；
`Mode=0` 固定（`Level0/Level1`）、`Mode=1` 自动、`Mode=2` 固定最高；
`MinLevel0/1`、`MaxLevel0/1`、`Headroom`、`DownHoldMs`、`PeriodMs`；
`Eco=0/1` 与 `ThermalC10/ThermalBandC10/ThermalFloor/HotC10`。

## 指纹与署名

| 文件 | 大小/说明 | sha256 |
|---|---|---|
| `src/mojito_pwr.c` | 源码（MIT 改编自 nx789j-woa `ui/power/nxclk/nxclk.c`） | `3aa9e438318580600706ff593aa507a2f9af5c7c2a2fb0b06bc48137e8fc9675` |
| `src/loadcfg.c` | 最小 ARM64 IMAGE_LOAD_CONFIG_DIRECTORY64（改编自 nx789j-woa `drivers/loadcfg.c`） | `93f96d3ba8fbbd64599542aac7bc7b243ec0214fb42e4dd3bfe6c0b26aeb6cb6` |
| `mojito_pwr.sys`（作者机签名后） | 21,528 B，ARM64 kernel service | `9a84c4f7ed555b19de2e1681c1072261a6f8a9b22ac7f1aed88e37cd91e8a269` |

MIT 许可全文与改动说明见仓库根目录 `THIRD_PARTY.md`。测试证书/私钥不随
仓库分发。边界：未在电池（DC）下单独测试电源模式；未改动 UEFI/DSDT；
未测试深度休眠/CPU hotplug；Windows 电源模式 UI 本身由系统提供，本驱动
只响应其 overlay/电源设置。
