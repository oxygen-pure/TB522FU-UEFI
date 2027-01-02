# Windows 原生 USB-C / PD（UcmCx 轮询客户端 over ADSP pmic_glink）

**状态：`mojito_ucsi` 0.3.2.0 + `mojito_batt` 0.9.1.0 UCSI bridge（acpi221 基线 +
26300；2026-12-31 复测 UCSI 状态字段；2027-01-02 0.3.2.0 将 UcmCx
`EvtSetDataRole`/`EvtSetPowerRole` 改为返回 `STATUS_NOT_SUPPORTED`，不再在未切换
角色时返回成功，符合 UcmCx 客户端契约；实机 `oem21.inf` 更新后 `Polls` 持续增长、
`Fails=0`、`Connected=1`、`PowerMode=3`、`UcsiOps` 增长/`UcsiFails=0`）。0.3.1.0 为 UcmCx 客户端，自己作为
UCSI OPM 每秒 `GET_CONNECTOR_STATUS` 并写注册表，**仅用于状态导出/诊断**。
USB 数据角色自 2026-12-25 起为手动切换（Mojito 控制中心 → USB 连接写
`RoleSwitchMode`/`DesiredRole` 并重启）；不再由 UCSI 驱动 `MojitoLink`
自动切换（2026-12-24 的动态角色实验已删除）。详见
[`../link/README.md`](../link/README.md) 与 `scripts/usb_role_status.ps1`。**
本目录提供 `mojito_ucsi.sys`：通过 `mojito_batt` 的 ADSP pmic_glink GLINK
bridge 驱动 UCSI 1.1 PPM，解析 Type-C 连接/PD 状态。0.1.x–0.2.x 曾使用
Windows 自带 `UcmUcsiCx` 类扩展；0.3.0.0 改为 UcmCx client + 1 秒主动轮询
（ADSP 主动通知不可靠）；0.3.1.0 **去掉 `UcmConnectorTypeCAttach/Detach`
调用**，只保留状态导出，避免与 URS PnP 热切换并发竞争。0.3.2.0 修正角色回调
返回值（`2cc371c5…`，23,064 B；INF `72a0b6f9…`；cat `d4a04874…`）。

## 架构

```text
mojito_ucsi.sys (ACPI\MJTUC001, Class=UCM, KMDF 1.33, UcmCx client)
        │  worker thread: 1 s GET_CONNECTOR_STATUS (CONTROL 0x12)
        │  48-byte UCSI block, CCI poll + ACK_CC_CI
        │  kernel callback \Callback\MojitoUcsi
        ▼
mojito_batt.sys (single owner of ADSP pmic_glink channel, UCSI bridge)
        │  owner 0x800B, opcodes 0x11 READ_BUF / 0x12 WRITE_BUF / 0x13 NOTIFY
        ▼
ADSP pmic_glink UCSI 1.1 PPM (started by UEFI MojitoAdspInit)
```

- `mojito_batt.sys` 是 ADSP SMEM GLINK 通道唯一 owner（同时服务 battmgr
  owner `0x800A`）；`\Callback\MojitoUcsi` 提供同步请求/响应和异步通知。
- `mojito_ucsi.sys` 0.3.1.0：`D0Entry` 启动系统线程，先 `PPM_RESET`
  （轮询 `CCI.ResetCompleted`，最多 10 秒）并 `SET_NOTIFICATION_ENABLE
  (0xDA05)`，之后每秒发 `GET_CONNECTOR_STATUS(1)`，解析
  `MESSAGE_IN[2]`（powerMode/connected/powerDirection）和 `MESSAGE_IN[3]`
  （partner type），写入 `Services\mojito_ucsi\Parameters`。**不再调用
  `UcmConnectorTypeCAttach/Detach`**：角色切换由 `MojitoLink` 写
  `RoleSwitchMode` + 重启 URS 完成，UcmCx 连接器事件只会增加并发 PnP 风险。
- UEFI DSDT 增加 ACPI 设备 `\_SB.UCSI`（`_HID "MJTUC001"`）和子节点
  `CON0`（`_ADR 0`、`_UPC` 指向 `UUPC`、`_PLD` 与 URS0/USB0/UFN0 同
  GroupToken/Position），见
  [`../../uefi/stages/woa-acpi219-ucsi.md`](../../uefi/stages/woa-acpi219-ucsi.md)。

## 文件

| 文件 | 说明 |
|---|---|
| `src/mojito_ucsi.c` | KMDF UcmCx 轮询客户端（0.3.1.0），适配 TB522FU；MIT，改编自 `nx789j-woa ui/usbc/nxucsi.c` / `nxucm.c` |
| `src/mojito_ucsi_if.h` | `mojito_batt` ↔ `mojito_ucsi` 的 callback/请求结构，MIT |
| `src/mojito_ucsi.inf` | `Class=UCM`，绑定 `ACPI\MJTUC001`，依赖 `UcmCx0101`，服务 `mojito_ucsi`，DriverVer `12/25/2026,0.3.1.0` |
| `src/build.sh` | clang-19 + lld-link + WDK（`ucm/1.0/UcmCxStub.lib`）构建与签名 |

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
2. 当前基线为 `mojito_batt 0.9.1.0` + `mojito_ucsi 0.3.1.0`（`oem8.inf` 视
   安装顺序而定）；推荐直接用 cleanroom 的 `install_all.ps1 -Phase Stage` /
   `-Phase Devices`。手工安装时把两个包放入临时目录，在 Windows 上生成 catalog
   并签名；证书需在 `LocalMachine\Root` 与 `TrustedPublisher` 信任（测试签名已开启时）。
3. 安装并重启（新 `mojito_batt` 需要在重启后加载 UCSI bridge）：

```powershell
pnputil /add-driver C:\Windows\Temp\batt0910\mojito_batt.inf /install
pnputil /add-driver C:\Windows\Temp\ucsi031\mojito_ucsi.inf /install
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

## 历史实机验证（2026-12-21，acpi219 + `mojito_batt` 0.4.0.0 + `mojito_ucsi` 0.1.3.0 UcmUcsiCx）
（以下 0.1.x 记录保留作 PD/UCSI 协议依据；0.3.1.0 的 host/function 行为见
[`../link/README.md`](../link/README.md) §7。）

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
- **边界**：DP alt-mode、PPS 电压请求（`SetPowerLevel`）未测；Windows
  UCM UI 视觉控件未逐项测试。USB-C host/function 数据角色为手动切换（控制中心
  → USB 连接写 `RoleSwitchMode`/`DesiredRole` 并重启），UCSI 驱动不控制数据角色；
  2026-12-31 扩展坞 Host 实机验证见 link README §7。

## 诊断

`mojito_ucsi\Parameters` 包含 `Phase`、`PpmStart`、`WarmReset`、`WarmReads`、
`WarmStatus`、`SkipReset`、`Sends`、`Gets`、`Notifies`、`Fails`、
`LastCci`、`LastCtrlLo`、`TraceN`、`StatusRaw`、`Connected`、`PowerMode`、
`PowerDirection`、`PartnerType`、`Partner`、`Attached`（每笔 GLINK
READ/WRITE 的 `op/status/Control/CCI` 环）以及 `CmdLogN`/`CmdLog`
（每条 UCSI 命令的 `{ctrl_lo, ctrl_hi, cci, MESSAGE_IN[0..3], sends}`，
64 项环）。`mojito_batt\Parameters` 包含 `UcsiBridge`、`UcsiOps`、
`UcsiFails`。`MOJITO_UCSI_CALLBACK_NAME` 为 `\Callback\MojitoUcsi`。

## 已知限制：扩展坞 PD 供电时 PPM 返回未连接（2026-12-31）

`mojito_ucsi` 0.3.1.0 的 `Connected/StatusRaw/PowerMode/PowerDirection/PartnerType/Partner`
字段在 **扩展坞 PD 输入接 PD 充电器给平板充电** 时恒为 0（`StatusRaw=0`），即使：

- `Polls/Sends` 正常递增、`Fails=0`，`GET_CONNECTOR_STATUS` 命令成功返回
  9 字节且 `MESSAGE_IN` 全 0；
- ADSP PPM 在拔插扩展坞/PD 时仍触发连接器变化通知（`Notifies/Kicks` 增加）；
- 两个 USB Hub、鼠标、U 盘、手机 MTP/ADB 与 PD 充电全部正常。

对照结果：

- 仅拔掉扩展坞 PD 充电器（扩展坞仍连接）：立即恢复
  `Connected=1, StatusRaw=0x403d0000, PowerMode=5, PowerDirection=1,
  PartnerType=2, Partner=1`；
- Function 模式连接 PC：`Connected=1, StatusRaw=0x202b0040, PowerMode=3,
  PowerDirection=0, PartnerType=1, Partner=2`；
- 排除驱动侧原因：在 `PPM_RESET` 后补发 `GET_CAPABILITY (0x06)` /
  `GET_CONNECTOR_CAPABILITY (0x07)`、跳过 `PPM_RESET` 运行、
  `pnputil /restart-device ACPI\MJTUC001\0` 均不改变 0。实验驱动
  0.3.2.0/0.3.3.0 已卸载，设备保持原版 0.3.1.0（`oem8.inf`）。

结论：这是 ADSP pmic_glink UCSI PPM 在扩展坞 PD 透传充电状态下的上报行为，
不是 `mojito_ucsi` 解析/初始化 bug。该字段仅作诊断；`MojitoLink` 当前为手动
角色（`RoleSwitchMode`/`DesiredRole`），充电走 ADSP 电池通道，均不依赖 UCSI
状态。实机验证步骤与复现说明见
[`../link/README.md`](../link/README.md) §7。

## 指纹

| 产物 | 大小 | sha256 |
|---|---:|---|
| `repro/woa/usbc/src/mojito_ucsi.c`（0.3.1.0） | — | `db61e23e9d8f16bec33f0d45550dc6b3331a46a25e980854ba660e192a9ee49d` |
| `repro/woa/usbc/src/mojito_ucsi.c`（0.1.3.0，历史） | — | `afcd16e71b1f892a3ecf83e0bd7cbd2f3c1735f7ac5f0633e0a932efa1522aac` |
| `mojito_ucsi_if.h` | — | `0237929c580c67cb3f6d1ccc27881d5029327f813b64f999977cd8a0429f9fd7` |
| `mojito_ucsi.inf`（0.3.1.0） | 949 B | `a1f547b26087696b9b96417db1dd6e01209dcabe68dc09b50b7d107d5fedff88` |
| `mojito_ucsi.sys`（0.3.1.0，作者机构建） | 23,064 B | `4907614113499ac63cc2a7ab4f4ab2d0b169646b7758892f67e3b2236b470e15` |
| `mojito_ucsi.inf`（0.1.3.0，历史） | 949 B | `347228630a9eb08ad11249cb7a0eca6f45f65f52a9ccc4b8acc814d21aab6d84` |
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
bridge 设计。`UcmCx`/`UcmUcsiCx` 头文件与 Stub 来自 Windows WDK，不随仓库分发。
