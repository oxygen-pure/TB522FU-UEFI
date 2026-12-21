# Windows 原生 USB-C / PD（UcmUcsiCx over ADSP pmic_glink）

**状态：2026-12-21 实机验证（`mojito_ucsi` 0.1.3.0 + `mojito_batt`
0.4.0.0）；2026-12-22 官方 26300 cleanroom 已安装 0.1.3.0 + `mojito_batt`
0.7.2.0，`ACPI\MJTUC001\0` OK、UCM 驱动加载，cleanroom 未复测 PD 插拔。**
本目录提供标准 Windows UCSI PPM client `mojito_ucsi.sys`：它把
ADSP 的 pmic_glink UCSI 1.1 服务接入 Windows 自带的 `UcmUcsiCx` / USB
Connector Manager 栈，让 Windows 原生 UCSI/UCM 逻辑处理 Type-C 连接状态、
PD 合约、PDO 和电源角色；不是自写电源 UI，也不依赖 `MojitoLink` 做 PD 判断。
0.1.3.0 增加 D0Entry 预热 `PPM_RESET`，修复冷启动/设备重启时
`UcmUcsiCx` 约 500 ms 超时早于 ADSP PPM 约 0.5–1.3 s reset 完成导致的
`Command Timeout` / `CM_PROB_FAILED_POST_START`。

## 架构

```text
Windows UCM / UcmUcsiCx.sys (inbox)
        │  IOCTL_UCMUCSI_PPM_SEND/GET_UCSI_DATA_BLOCK + UcmUcsiPpmNotification
        ▼
mojito_ucsi.sys   (ACPI\MJTUC001, Class=UCM, KMDF 1.33)
        │  48-byte UCSI block / notifications
        │  kernel callback \Callback\MojitoUcsi
        ▼
mojito_batt.sys 0.4.0.0  (single owner of ADSP pmic_glink channel)
        │  owner 0x800B, opcodes 0x11 READ_BUF / 0x12 WRITE_BUF / 0x13 NOTIFY
        ▼
ADSP pmic_glink UCSI 1.1 PPM (started by UEFI MojitoAdspInit)
```

- `mojito_batt.sys` 是现有 ADSP SMEM GLINK 通道的唯一 owner（同时服务
  battmgr owner `0x800A`）；新增 UCSI bridge，通过内核 callback 对象
  `\Callback\MojitoUcsi` 向 `mojito_ucsi.sys` 提供同步请求/响应和异步通知。
  源码见 [`../battery/src/mojito_batt.c`](../battery/src/mojito_batt.c)。
- `mojito_ucsi.sys` 是标准 `UcmUcsiCx` client：实现 PPM 对象、UCSI 命令
  请求队列、`UcmUcsiPpmNotification` 通知和单连接器集合。ADSP PPM 对部分
  命令完成不单独发 `UC_UCSI_USBC_NOTIFY_IND`，因此驱动在每次 SEND 后轮询
  CCI（`PPM_RESET` 等 `ResetCompleted`、`ACK_CC_CI` 等 `AckComplete`、其余等
  `CommandComplete`），再通知类扩展；ADSP 主动通知（插拔/状态变化）走
  `BridgeCb`。
- **启动 reset 时序（0.1.3.0）**：ADSP pmic_glink PPM 完成 `PPM_RESET` 约需
  0.5–1.3 s，超过 `UcmUcsiCx` 约 500 ms 命令超时。驱动在 `D0Entry` 调用
  `UcmUcsiPpmStart` 前先经 bridge 发一条预热 `PPM_RESET` 并轮询等待
  `ResetCompleted`（10 ms 间隔、最多 5 s；实机启动约 45 次读、设备重启约
  122 次读），随后类扩展发出的首条 `PPM_RESET` 不再重复写 ADSP
  （`SkipReset=1`），直接用已完成的 CCI 向其发通知；后续 UCSI 命令照常
  由 ADSP 处理。
- UEFI DSDT 增加 ACPI 设备 `\_SB.UCSI`（`_HID "MJTUC001"`）和子节点
  `CON0`（`_ADR 0`、`_UPC` 指向 `UUPC`、`_PLD` 与 URS0/USB0/UFN0 同
  GroupToken/Position），见
  [`../../uefi/stages/woa-acpi219-ucsi.md`](../../uefi/stages/woa-acpi219-ucsi.md)。

## 文件

| 文件 | 说明 |
|---|---|
| `src/mojito_ucsi.c` | KMDF `UcmUcsiCx` PPM client，适配 TB522FU；MIT，改编自 `nx789j-woa ui/usbc/nxucsi.c` |
| `src/mojito_ucsi_if.h` | `mojito_batt` ↔ `mojito_ucsi` 的 callback/请求结构，MIT |
| `src/mojito_ucsi.inf` | `Class=UCM`，绑定 `ACPI\MJTUC001`，依赖 `UcmUcsiCx`，服务 `mojito_ucsi`，DriverVer `12/21/2026,0.1.3.0` |
| `src/build.sh` | clang-19 + lld-link + WDK（`UcmUcsi/1.0/UcmUcsiCxStub.lib`）构建与签名 |

## 构建

```bash
cd repro/woa/usbc
YARP_ROOT=/path/to/YARP
OUT=$PWD/out
OSSLSIGNCODE=/path/to/osslsigncode \
CERT=/path/to/mjt.crt KEY=/path/to/mjt.key \
  src/build.sh "$YARP_ROOT" "$OUT"
# -> out/package/mojito_ucsi.sys + mojito_ucsi.inf
```

`mojito_batt.sys` 0.4.0.0 同样需要重建（`src/build.sh` 会自动加入
`../usbc/src` include 路径）：

```bash
cd ../battery && OSSLSIGNCODE=... CERT=... KEY=... \
  src/build.sh "$YARP_ROOT" "$OUT_BATT"
```

**Catalog**：Windows `pnputil /add-driver` 需要 Windows `New-FileCatalog`
生成的 catalog；Linux `make_cat.py` 生成的 `.cat` 在作者机上报
`0xE000024B`（hash not present in catalog）。在 Windows 上对
`mojito_ucsi.sys` + `mojito_ucsi.inf` 所在目录执行：

```powershell
New-FileCatalog -Path C:\Windows\Temp\ucsi013 -CatalogFilePath C:\Windows\Temp\ucsi013\mojito_ucsi.cat -CatalogVersion 2.0
Set-AuthenticodeSignature -FilePath C:\Windows\Temp\ucsi013\mojito_ucsi.cat -Certificate $cert -HashAlgorithm SHA256
```

（`mojito_batt` 同理；也可把无签名 catalog 用 `UNSIGNED_CAT=...` 传给
`build.sh` 重新签名。）

## 安装（Windows，test signing，管理员）

1. 刷入 acpi219 或更高版本的 UEFI（含 `\_SB.UCSI`/`CON0`），确认设备管理器
   出现 `ACPI\MJTUC001\0`（未装驱动时可能带感叹号）。
2. 将 `mojito_batt 0.4.0.0` 和 `mojito_ucsi 0.1.3.0` 放入两个临时目录，
   分别在 Windows 上生成 catalog 并签名；证书需在 `LocalMachine\Root` 与
   `TrustedPublisher` 信任（测试签名已开启时）。`mojito_batt 0.4.0.0`
   本次未改动。
3. 安装并重启（新 `mojito_batt` 需要在重启后加载 UCSI bridge）：

```powershell
pnputil /add-driver C:\Windows\Temp\batt040\mojito_batt.inf /install
pnputil /add-driver C:\Windows\Temp\ucsi013\mojito_ucsi.inf /install
# 重启 Windows
```

4. 重启后验证：

```powershell
Get-PnpDevice | ? { $_.InstanceId -match 'MJTUC001|MJTB0001' }
Get-PnpDeviceProperty -InstanceId 'ACPI\MJTUC001\0' -KeyName DEVPKEY_Device_DriverVersion
Get-PnpDeviceProperty -InstanceId 'ACPI\MJTB0001\0' -KeyName DEVPKEY_Device_DriverVersion
Get-ItemProperty 'HKLM:\SYSTEM\CurrentControlSet\Services\mojito_ucsi\Parameters'
Get-ItemProperty 'HKLM:\SYSTEM\CurrentControlSet\Services\mojito_batt\Parameters'
```

## 实机验证（2026-12-21，acpi219 + `mojito_batt` 0.4.0.0 + `mojito_ucsi` 0.1.3.0）

**0.1.3.0 启动/重启验证（2026-12-21 下午）**：
- 重启 Windows 后 `ACPI\MJTUC001\0` 立即为 UCM 类、Status OK
  （`CM_PROB_NONE`）、DriverVer `0.1.3.0`；`ACPI\MJTB0001\0` 为
  `0.4.0.0` OK；`Win32_Battery` 正常（58%）。
- `mojito_ucsi\Parameters`：`Phase=ppm started`、`PpmStart=0`、
  `WarmReset=1`、`WarmReads=45`、`WarmStatus=0`、`SkipReset=1`、
  `Sends=15`、`Gets=1`、`Notifies=39`、`Fails=0`；启动后 UCM 事件日志无
  Command Timeout/失败记录。
- `mojito_batt\Parameters`：`UcsiBridge=1`、`UcsiOps=100`、`UcsiFails=0`。
- 设备重启（`pnputil /restart-device`）也可正常初始化：`WarmReset=1`、
  `SkipReset=1`、11 条 UCM 命令完成、`Fails=0`。

以下 UCSI/PD 行为在 0.1.2.0 实抓验证；0.1.3.0 只增加启动预热 reset，
未改动命令/通知/PDO 逻辑：

- 设备状态：`ACPI\MJTUC001\0` 为 `UCM` 类、`Mojito TB522FU USB-C (UCSI over
  ADSP)`、Status OK（`CM_PROB_NONE`）；`mojito_ucsi` 服务 Running，
  `Bridge=1`、`PpmStart=0`、`Fails=0`。
- **UCM 初始化**：`UcmUcsiCx` 依次发送 `PPM_RESET (0x01)` →
  `SET_NOTIFICATION_ENABLE (0x05)` → `GET_CAPABILITY (0x06)` →
  `GET_CONNECTOR_CAPABILITY (0x07)` → `GET_CONNECTOR_STATUS (0x12)` →
  `ACK_CC_CI (0x04)` → `SET_NOTIFICATION_ENABLE (mask 0xDA05)` → `ACK_CC_CI`，
  全部 `CCI` 成功且 `Fails=0`。
- **连接 PC USB 时**：`GET_CONNECTOR_STATUS` 返回
  `PowerOperationMode=1 (DefaultUsb)`、`ConnectStatus=1`、
  `PowerDirection=0 (Consumer)`、`PartnerType=1 (DFP)`；`GET_CAPABILITY`
  返回 UCSI 版本 `0x0130`（1.3）。
- **插拔 PD 充电器**（设备侧 CmdLog 实抓）：
  - 拔掉 PC USB 后 UCM 收到 ConnectorChange 并重新查询；
  - 插上 PD 充电器后 `GET_CONNECTOR_STATUS` 返回
    `PowerOperationMode=3 (PD)`、`ConnectStatus=1`、`PowerDirection=0
    (Consumer)`、`PartnerType=1 (DFP)`；
  - Windows 随后发送两条 `GET_PDOS (0x10)`，收到充电器 Source PDO：
    `5V/3A、9V/3A、12V/3A、15V/3A` 以及 `20V/5A + PPS APDO`；
  - 期间 UCM 还发送 `SET_UOR (0x09)` 等角色命令并完成 ACK；`mojito_batt`
    记录 `Batt=Charging`，电量在 PD 阶段上升（如 63% → 64%）；
  - 拔掉 PD 并插回 PC 后 UCM 再次正确识别 DefaultUsb/DFP/Consumer。
- **未验证/边界**：本次只验证 Type-C 电源/PD/UCSI 连接状态；USB-C host
  数据角色切换（xHCI）和 DP alt-mode 未测；PDO/PPS 只读取未请求
  `SetPowerLevel`；未测试 Windows UCM UI 的每个视觉控件；`MojitoLink`
  仍负责 PC 设备模式的角色/UFN 控制（`RoleSwitchMode=2`），与 UCSI
  电源栈并存。

## 诊断

`mojito_ucsi\Parameters` 包含 `Phase`、`PpmStart`、`WarmReset`、`WarmReads`、
`WarmStatus`、`SkipReset`、`Sends`、`Gets`、`Notifies`、`Fails`、
`LastCci`、`LastCtrlLo`、`TraceN`（每笔 GLINK
READ/WRITE 的 `op/status/Control/CCI` 环）以及 `CmdLogN`/`CmdLog`
（每条 UCSI 命令的 `{ctrl_lo, ctrl_hi, cci, MESSAGE_IN[0..3], sends}`，
64 项环）。`mojito_batt\Parameters` 包含 `UcsiBridge`、`UcsiOps`、
`UcsiFails`。`MOJITO_UCSI_CALLBACK_NAME` 为 `\Callback\MojitoUcsi`。

## 指纹

| 产物 | 大小 | sha256 |
|---|---:|---|
| `repro/woa/usbc/src/mojito_ucsi.c`（0.1.3.0） | — | `afcd16e71b1f892a3ecf83e0bd7cbd2f3c1735f7ac5f0633e0a932efa1522aac` |
| `mojito_ucsi_if.h` | — | `0237929c580c67cb3f6d1ccc27881d5029327f813b64f999977cd8a0429f9fd7` |
| `mojito_ucsi.inf`（0.1.3.0） | 949 B | `347228630a9eb08ad11249cb7a0eca6f45f65f52a9ccc4b8acc814d21aab6d84` |
| `mojito_ucsi.sys`（签名后，作者机） | 22,040 B | `78e181f192f07e6cd1e45013f536e0d5658277ab78ce2fdacdedcc63bb469a7e` |
| `mojito_ucsi.cat`（New-FileCatalog 重签，作者机） | 2,165 B | `b4fa16eea1c043a2a624ed42b708d1499a816263c9a53b038fdb145358d5d880` |
| `repro/woa/battery/src/mojito_batt.c`（0.4.0.0） | — | `90065992bc4928ce8cffa013d0aa7986be1242af400e19a1b8dd7dabf42f773e` |
| `mojito_batt.inf`（0.4.0.0） | 866 B | `7334623e50779e8460f00b59b4b7d46d2a4309af77c4ee075b8e512033b5c5fb` |
| `mojito_batt.sys`（签名后，作者机） | 25,624 B | `5c42ef82718845bebd4fd244367808f8eaef3d2c9fd26016a56be9bc0df1f6df` |

签名后 sys 的哈希会随构建时间戳/签名变化；以源码与 INF 为准。原厂
ADSP 固件、测试证书私钥不随仓库分发。

## 署名

`mojito_ucsi.c` / `mojito_ucsi_if.h` 改编自 `nx789j-woa`
（`ui/usbc/nxucsi.c`、`nxucsi_if.h`，MIT，Copyright (c) 2026 nx789j-woa
contributors）；MIT 许可全文与改动说明见仓库根目录 `THIRD_PARTY.md`。
`mojito_batt.c` 的 UCSI bridge 同样改编自 `nxbatt` 0.4.x 的 `\Callback\NxUcsi`
bridge 设计。`UcmUcsiCx` 头文件/Stub 来自 Windows WDK，不随仓库分发。
