# Windows 电源模式 CPU SCMI 驱动（`mojito_pwr.sys`）

**状态：2026-12-21 实机验证（acpi219 + `mojito_pwr`）；2026-12-22 官方
26300 cleanroom（acpi220，现网 acpi221）上 `mojito_pwr` Running/Automatic，
`PowerMode=1`、`Sets` 增长、`SetErrors=0`、`LastStatus=0`。2027-01-02
标准化第 4 项：`EqGuid` 改为逐字段比较，去掉 `PowerSettingCb`（可能运行在
DISPATCH_LEVEL）对 `RtlCompareMemory` 的调用；新构建 24,600 B
`b5b223e7…` 已 live `sc stop/start` 替换，`Ticks`/`Sets` 持续增长、
`SetErrors=0`/`LastStatus=0`。**2027-01-02 Driver Verifier 复测**：
`verifier /flags 0x2 /driver mojito_pwr.sys` 重启仍卡徽标；失败启动
`Ntbtlog.txt`（22:51:37 块）显示 `mojito_pwr.sys` 已加载，随后停在
`mojito_pen.sys` 附近，无 bugcheck/dump/Verifier stop。经 EDL 用
`recover_verifier_ht3.py` 离线清除 Verifier 设置（3 sectors 写入+回读
校验）后正常进入桌面；`mojito_pwr` Running、`SetErrors=0`。根因未隔离，
可能与该机启动卡徽标族重叠；下一步需给驱动加启动阶段标记再定位。** 本目录提供
`mojito_pwr.sys`：把 Windows 11 的“电源模式”选择（最佳能效 / 平衡 / 最佳
性能）映射为 CPUCP SCMI performance protocol（0x13）的 CPU 频率上下限与
自适应 DVFS，解决本机 `Kernel-Processor-Power` 没有 ACPI `_CPC`/PEP
性能状态、电源模式切换不生效的问题；并在启动时补齐 Windows 设置页识别
Power Mode 所需的 overlay 注册表项，让原生设置入口可见。

> 说明：这是 SCMI CPU 电源驱动，使用 Windows ACPI 电源设置回调
> （`PoRegisterPowerSettingCallback`）监听电源模式；不需要修改 UEFI/DSDT
> （acpi219 保持），也不依赖额外用户态服务。设置页的 Power Mode 入口由
> Windows 提供，驱动只补齐系统缺失的 overlay 设置数据。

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

### 原生设置页 Power Mode 入口

干净安装的 Windows 11 25H2 上，设置页 Power & battery 默认不显示 Power Mode
卡片：`PowerGetOverlaySchemes` 返回 0（系统内部会读取各 overlay 方案下的设置
值做校验），因为本机 DSDT 没有 `_CPC`/PEP，Windows 安装时三个标准 overlay
方案（`961cc777…`、`3af9b8d9…`、`ded574b5…`）下没有任何处理器设置键。驱动在
`DriverEntry` 幂等创建
`PowerSchemes\<overlay>\54533251-82be-4824-96c1-47b60b740d00\36687f9e-e3a5-4dbf-b1dc-15eb381c6863`
（EPP 设置，缺失时写入 AC/DC 默认值：能效 overlay 100/100，两个性能 overlay
0/0；不覆盖已有值，不改动 Balanced 方案，也不改 UEFI/DSDT）。之后
`PowerGetOverlaySchemes` 返回 3 个 overlay，设置页出现 Power Mode 卡片及
Plugged in / On battery 两行。

实测（Windows 11 25H2 26200.6584，英文 UI）下拉选项为
**Recommended / Better Performance / Best Performance**；该版本此平台 UI
没有单独的 Best power efficiency 选项（能效 overlay `961cc777…` 与
Energy saver 仍可在驱动侧触发 `PowerMode=0`）：

| 设置页选项 | 写入的 ActiveOverlay GUID | 驱动 `PowerMode` |
|---|---|---:|
| Recommended | `00000000-0000-0000-0000-000000000000`（平衡） | 1 |
| Better Performance | `3af9b8d9-7c97-431d-ad78-34a8bfea439f` | 2 |
| Best Performance | `ded574b5-45a0-4f42-8737-46345c09c238` | 2 |

Plugged in 写 `ActiveOverlayAcPowerScheme`，On battery 写
`ActiveOverlayDcPowerScheme`；驱动每秒读取二者。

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

原生设置页实点验证（2026-12-21，更新驱动后）：
- `System → Power & battery → Power Mode` 显示 Plugged in / On battery 两行，
  下拉为 Recommended / Better Performance / Best Performance；
- Plugged in 选择 Better Performance → `ActiveOverlayAc=3af9b8d9…`、
  `PowerMode=2`；Best Performance → `ActiveOverlayAc=ded574b5…`、
  `PowerMode=2`；Recommended → `ActiveOverlayAc=00000000-…`、`PowerMode=1`；
- On battery 选择 Best Performance → `ActiveOverlayDc=ded574b5…`；两行随后
  均恢复 Recommended（`ActiveOverlayAc/Dc=00000000-…`、`PowerMode=1`）。

### 重启验证（2026-12-21 下午；含原生设置页补键）

更新驱动（23,576 B `6079ab21…`）后先删除三个 overlay 方案下的 EPP 设置键，
确认 `PowerGetOverlaySchemes` 回到 0，再正常重启 Windows：
- `Get-Service mojito_pwr` = `Running` / `Automatic`，驱动哈希
  `6079ab212570431f2f5d5032cd7e7fde78dff56f5553f1938afdf293539781ba`；
- 驱动 `DriverEntry` 自动补回三个 overlay 的
  `54533251-82be-4824-96c1-47b60b740d00\36687f9e-…` EPP 设置，
  `PowerGetOverlaySchemes` 返回 `r=0 n=3`（`3af9b8d9…`、`961cc777…`、
  `ded574b5…`）；Balanced 方案未改动；
- SCMI 诊断保持 `ScmiVersion=0x00040000`、`ScmiDomains=2`、
  `Dom0SustKHz=3532800`、`Dom1SustKHz=4089600`、`Dom0InitLevel=8`、
  `Dom1InitLevel=0`、`LastStatus=0`、`SetErrors=0`；
- 默认平衡模式 `PowerMode=1`、`OverlayClass=1`、`ActiveOverlayAc/Dc=0`；
  启动采样时 `Cur0=11/2745 MHz`、`Cur1=15/4473 MHz`、`Sets=35`、`SetErrors=0`；
- 重启后打开 `System → Power & battery` 仍显示 Power Mode 卡片及
  Recommended 值；`ACPI\MJT3653\0`、`ACPI\MJTUC001\0`、`ACPI\MJTB0001\0`
  均为 OK；重启后无需手动起服务。

更早的 `shutdown /r /f` 验证（驱动 0.1，21,528 B `9a84c4f7…`）：
`PowerMode=1`、`OverlayClass=1`、`Cur0=15`（3532 MHz）、`Cur1=15`
（4473 MHz）、`Sets` 增长（实机 22 次），UCSI/battery/touch 正常。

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
| `src/mojito_pwr.c` | 源码（MIT 改编自 nx789j-woa `ui/power/nxclk/nxclk.c`） | `91351f0fea9190cdf807873416e33d393d0a4b6bccfdd6a38c83b49e0724bbdf` |
| `src/loadcfg.c` | 最小 ARM64 IMAGE_LOAD_CONFIG_DIRECTORY64（改编自 nx789j-woa `drivers/loadcfg.c`） | `93f96d3ba8fbbd64599542aac7bc7b243ec0214fb42e4dd3bfe6c0b26aeb6cb6` |
| `mojito_pwr.sys`（作者机当前签名后） | 24,600 B，ARM64 kernel service（2027-01-02 `b5b223e7…`；旧 23,576 B `6079ab21…`） | `b5b223e7aa41d09c9e75c60c98dce690a3ffe63a20086aef31e12a66dfdfc8fb` |

MIT 许可全文与改动说明见仓库根目录 `THIRD_PARTY.md`。测试证书/私钥不随
仓库分发。边界：未做电池供电拔线续航测试（仅验证 AC/DC overlay 写入）；
未改动 UEFI/DSDT；未测试深度休眠/CPU hotplug；Windows 电源模式 UI 本身由
系统提供，本驱动补齐其 overlay 校验数据并响应 overlay/电源设置。
