# Windows 电池（ADSP pmic_glink + `mojito_batt.sys`）

**状态：2027-01-02 攻坚 4/3 后设备运行 `mojito_batt` 0.9.2.4（源码/安装包版本；
`DriverBuild=0x0924`）**：当前构建 `mojito_batt.sys` 71,704 B
`002e3682241548e53ebaa0425db561f38fd49302933d3ae85c903354da8ab82d`，
INF `3fbb080d20c9b3c5807e5dfaef3048540f188a70fea177ad98ba53845779ab80`
（历史 69,656 B `92fca85e…`）。2027-01-02 HT3 增加 UCSI 超时/Ask 失败处理、
GLINK 诊断字段（`DiagRxAvail/DiagLastCmd/DiagPumpErr` 等）与 STOP/REMOVE
挂起 FastRPC IRP 清理 `CancelFrpcPending()`；实机重启加载并验证电池/UCSI/
传感器/音频桥正常。
**HT4 起 ADSP 由本驱动在 Windows 内通过标准 PAS/PIL 加载认证**（新增
`mojito_adsp.c/.h/.S`，见 §2），UEFI acpi230 不再调用 `MojitoAdspInit()`：
读取 `\SystemRoot\System32\drivers\mojito_adsp\` 下 68 个本机原厂文件，
绑核 SMC + metadata 清零，`AdspLoadStatus=0`、`AdspLoadDiag` Stage=7、
DTB Retries=1、Main≈89、CPU=5；必须在 `StartDevice` 内加载（0.9.2.2 放
worker 线程曾触发 `0xD1`）。电池容量遥测/充电阈值/物理停充/传感器传输/
UCSI/AudioReach 桥继承 0.9.1.0–0.9.0.9。
0.9.1.0 修复电池遥测百分比不一致：Windows 电源管理器在 `StartDevice` 占位
注册时缓存 FullChargedCapacity/MaxCapacity；旧版占位默认 12.7 Ah
（49149 mWh），但运行时 `BatteryInformation.DesignedCapacity` 与
`FullChargedCapacity` 都误用 ADSP 动态属性 17（满电 47713 mWh、低电
46142 mWh），导致 `GetSystemPowerStatus` 按 49149 分母算 97% 而
`Win32_Battery` 报 100%。0.9.1.0 改为：`DesignedCapacity` 用属性 16；
`FullChargedCapacity` 使用本 boot 固定 `ReportFullUah`（`StartDevice` 从
`Parameters\LearnedFullUah` 读取，缺失用 `DEFAULT_UAH=12700000 uAh`
= 49149 mWh），`BatteryStatus.Capacity = ReportFull * SOC / 10000`；原始
属性 17 存 `AdspFullUah`，仅当 SOC ≥ 98% 时更新 `LearnedFullUah` 供下次
启动使用（首 boot 健康度按设计容量占位，满充学习并下一次启动后反映真实
满容量）。实测重启后内核 `MaxCapacity` = WMI `FullChargedCapacity` =
`DesignedCapacity` = 49149 mWh，`GetSystemPowerStatus=24%` 与内核
`SystemBatteryState` 24.00% 一致（WMI `EstimatedChargeRemaining` 在
23.998% 边界向下取整为 23%，属 API 取整差异）。诊断字段
`DesignUah`/`ReportFullUah`/`AdspFullUah`/`LearnedFullUah`。
0.9.0.9 的 ADSP/传感器/UCSI 传输与 0.8.7.0 占位注册修复继续沿用。
0.9.0.8 的电池类历史验证（2026-12-23，
`oem59.inf`，新增 ADSP GLINK IPCRTR + FastRPC 传感器传输，见 §3.5，电池类
行为沿用 0.8.7.0）见下文；0.8.7.0 修复启动期电池被 Windows 电源管理器标记为 **Abandoned** 的问题
（`Kernel-Power` 521 `ValidBatteryCount=0 / AbandonedBatteryCount=1`，
`GetSystemPowerStatus` 返回 128/255，任务栏电池图标/百分比消失而
`Win32_Battery` 仍正常）。0.8.6 的 60 次 post-boot 通知脉冲无法恢复已 Abandoned
的电池；0.8.7.0 在 `StartDevice` 阶段先以安全占位数据调用
`BatteryClassInitializeDevice` 注册有效电池，再在 ADSP worker 拿到真实属性后
由 `Publish()` 刷新。重启实测 `ValidBatteryCount=1 / AbandonedBatteryCount=0`、
`GetSystemPowerStatus = AC=1 Flag=8 Pct=52`、`Win32_Battery 53%`、
`BattInitSt/BattNotifySt/BattUpdateSt=0`，任务栏电池显示恢复。0.8.6.0
（`oem6.inf`，`mojito_batt.sys` 41,496 B `21e67c55…`）保留为历史回退包。
阈值配置 `ChargeLimitEnable/End/Start = 1/80/75`，ADSP 回读 `75/80`；
旧桌面工具 `充电阈值.lnk` 与 `MojitoChargeLimitUI` 计划任务已淘汰（目录
[`charge-limit/`](charge-limit/) 仅历史归档）；当前充电阈值/刷新率/USB
角色 UI 统一由 `../control-center/` 的 `Mojito 控制中心` 提供。
0.4.0.0 在 0.3.0.0 基础上增加 UCSI bridge，供
[`../usbc/`](../usbc/README.md) 的 `UcmUcsiCx` 标准 USB-C/PD 驱动使用；电池
遥测链路不变。本机
`pmih0108` 充电/电量计由 ADSP 固件独占；UEFI 通过标准 Qualcomm PAS/PIL
认证加载本机原厂 ADSP（`\fw\adsp\`），Windows 侧自写 Battery-class miniport
经 SMEM GLINK 的 `PMIC_RTR_ADSP_APPS` / battmgr 读取真实电池数据：

- UEFI `MojitoAdspDiag`：`Stage=5`、`Flags=0x1ffe`（DTB + 主 ADSP 全部
  ELF/INIT/SETUP/SEGMENTS/AUTH 成功，`RawSmcUsed=1`）、所有 `ScmStatus/TzResult/RawA0=0`；
- Windows：`ACPI\MJTB0001\0` `Status=OK`、`mojito_batt` Running；
  `Win32_Battery` 与 root\wmi `BatteryStatus` 返回真实数据
  （`Charging=True`、`PowerOnline=True`、`Voltage≈3713 mV`、
  `RemainingCapacity≈17.8 Wh`、`EstimatedChargeRemaining=36/37%`）；
- `GetSystemPowerStatus`: `ACLineStatus=1`、`BatteryFlag=8`（充电中）、
  `BatteryLifePercent=37`；连续重启后保持，`qcom_gpu` 与 `mojito_bl`
  同时正常运行。

> 边界：已验证充电态、重启后遥测、PD 快充遥测，以及 0.8.4/0.8.5 充电阈值
> 停充/恢复完整周期（见 3.4、4.1）；未做长期电池续航、任务栏图标逐像素
> 截图验证。停充由 ADSP 的 `BATT_CHG_CTRL_LIM`（属性 10）执行，本驱动负责
> 阈值下发与停/复充滞回；原厂 ADSP 固件二进制不随仓库分发，需从自己的
> 设备/固件包提取。

## 1. 硬件与软件栈

- 电量计/充电 IC：`pmih0108`，由 ADSP 的 `pmic_glink` / battmgr 固件管理；
- Linux 对应链路：`remoteproc_adsp` → `pmic_glink` → `qcom_battmgr`；
- Windows 对应链路：**HT4 起由 `mojito_batt.sys` 自身在 Windows 内执行
  ADSP PAS/PIL 加载认证**（`mojito_adsp.c`）→ 打开 SMEM GLINK 通道
  `PMIC_RTR_ADSP_APPS`，发送 battmgr property get 请求；
- ACPI：`Dsdt.asl` 增加 `Device (BAT0)`：
  `_HID="MJTB0001"`、`_UID=0`、`_CCA=0`、`_S0W=3`、`_STA=0x0F`；
  INF 绑定 `ACPI\MJTB0001`，Class `Battery`，服务 `mojito_batt`。

## 2. Windows 侧 ADSP PAS/PIL（0.9.2.4 起，HT4 当前）

源码：[`src/mojito_adsp.c`](src/mojito_adsp.c)、[`src/mojito_adsp.h`](src/mojito_adsp.h)、
[`src/mojito_adsp_smc.S`](src/mojito_adsp_smc.S)（无 x18 副作用 SMC helper）。
`src/build.sh` 同时编译三者并链接进 `mojito_batt.sys`。

- **固件位置**：`\SystemRoot\System32\drivers\mojito_adsp\` 下 68 个本机原厂
  076 文件（与历史 UEFI ESP `\fw\adsp\` 相同的 `adsp.mdt`/`adsp.bNN`/
  `adsp_dtb.mdt`/`adsp_dtb.bNN`/`*.jsn`；不含厂商二进制于仓库）。
  cleanroom `stage_external.sh --adsp-fw <dir>` 校验并复制到
  `deploy/firmware/mojito_adsp`，`install_all.ps1` 再复制到系统盘该目录。
- **加载顺序**：在 `IRP_MN_START_DEVICE` 中、创建 GLINK worker 线程前调用
  `MojitoAdspLoad()`；**不得**移入 `PsCreateSystemThread` worker（0.9.2.2
  曾因此导致 `DRIVER_IRQL_NOT_LESS_OR_EQUAL 0xD1` 蓝屏，EDL 离线替换恢复）。
- **PAS ID/布局**：
  - DTB（PAS `0x24`，carveout `0x9ED80000/0x80000`）：1 个可重定位 PT_LOAD，
    MemSize `0x28000`，metadata 4,044 B；
  - Main（PAS `1`，carveout `0x9EE00000/0x5600000`）：58 个 PT_LOAD（56 个
    文件段 + 2 个 BSS-only），MemSize `0x5600000`，metadata 8,604 B；
  - 每个镜像：`PAS_INIT_IMAGE(0x82) → PAS_MEM_SETUP(0x03, relocatable) →
    逐段复制 bNN、清零 BSS → PAS_AUTH_AND_RESET(0x01)`；SMC ID
    `0x02000201/202/205`，参数 `a0 = SmcId | 0x40000000`（STD_CALL）。
- **关键约束**：
  - **metadata 整页清零**：分配 `EfiRuntime`/非分页缓冲后清零，再填 ELF 头 +
    hash 段；不清理残留会使 TZ 认证失败；
  - **SMC 绑核**：`QCOM_SCM_INTERRUPTED` 返回 `a0=1` 时必须在
    `KeSetSystemAffinityThreadEx(1ULL << cpu)` 下重试并保留 x6 token
    （`ARM_SMCCC_QUIRK_QCOM_A6`），结束后
    `KeRevertToUserAffinityThreadEx`；跨核迁移会让重试从 1 暴涨到 18k/200k+
    并失败；重试上限 1,000,000（Main 镜像约 29 MB，不能过早放弃）；
  - 使用干净的 `MojitoAdspSmc` 汇编 helper（不读写 x18；与 `mojito_adsp_smc.S`
    一致），C 侧只传 x0–x5 并取回 a0/x6。
- **诊断**：`HKLM\SYSTEM\CurrentControlSet\Services\mojito_batt\Parameters\
  AdspLoadStatus`（成功 `0`）与 `AdspLoadDiag`（280 B：`Stage/Status/Reserved`
  （CPU）+ DTB/Main 各自 `Retries/Reserved(Cpu)/LastToken` 与
  `ScmStatus/TzResult/RawA0`）；实机 Stage=7、DTB Retries=1、Main≈89、
  CPU=5。`DriverBuild=0x0924`。

## 2. UEFI 侧（`MojitoAdspInit.c`，acpi216–acpi229 历史）

> **acpi230/HT4 起 UEFI 不再调用 `MojitoAdspInit()`**；`woa-win-firmware-prepareboot.patch`
> 已移除早期调用，以下为历史 UEFI 加载链路与诊断参考，仅用于旧固件回退/对照。

源码在 [`../../uefi/mojitoProductPkg/Applications/ProductCore/MojitoAdspInit.c`](../../uefi/mojitoProductPkg/Applications/ProductCore/MojitoAdspInit.c)
（`MojitoAdspInit.h`），由 `woa-adsp-battery.patch` 接入 `ProductCore.inf`，
在 `PianoProductCore.c` 的 `MojitoGpuInit()` 之后调用；acpi218 起这两个
Windows 专用初始化都延迟到 `PrepareBoot` 的 Windows 路径执行（Fedora 路径
不提前认证 ADSP/GPU carveout）。acpi216 为最终生产默认：**始终完整加载 +
认证**，不读取任何 ESP 配置/跳过 marker。

### 2.1 ESP 固件文件（来自本机原厂 modem 分区）

把本机原厂 `/firmware/` 中的 ADSP 文件提取到 ESP 任意 FAT 卷的
`\fw\adsp\`（作者机从 076 固件包 `modem_a.img` 的 `/image/` 提取）：

- `adsp.mdt`（8,604 B，sha256
  `0b23e79821f03e438a88eefb2b1a7dfe358f3cea47a08042944503c91b583a35`）；
- `adsp.b00`..`adsp.b57`、`adsp.b59`（58 个段文件；ELF 中另有 BSS-only
  段没有对应文件）；
- `adsp_dtb.mdt`（4,044 B，sha256
  `7c4b11959d610b5cb98d8a67f56fbc8e99685a15f14ca31ec3ce50cc2117dc19`）
  与 `adsp_dtb.b00`..`b02`；
- `adspr.jsn`、`adsps.jsn`、`adspua.jsn`、`adspuo.jsn`、`battmgr.jsn`；

共 68 个文件。仓库不包含这些原厂签名二进制。

### 2.2 PAS/PIL 调用

| 镜像 | PAS ID | carveout 基址/大小 | ELF 布局 | PAS 序列 |
|---|---:|---|---|---|
| `adsp_dtb.mdt` | `0x24` | `0x9ED80000 / 0x80000` | 1 个可重定位 PT_LOAD，`MemSize=0x28000`，metadata 4,044 B | `PAS_INIT_IMAGE(0x82)` → `PAS_MEM_SETUP(0x03)` → `PAS_AUTH_AND_RESET(0x01)` |
| `adsp.mdt` | `1` | `0x9EE00000 / 0x5600000` | 58 个可加载 PT_LOAD（56 个来自文件，2 个 BSS-only），`MemSize=0x5600000`，metadata 8,604 B | 同上 |

- SMC ID：`0x02000201/0x202/0x205`；`a0 = SmcId | 0x40000000`、
  `a1 = ParamId`、`a2..a5 = 参数`；
- **正返回重试**：TZ 返回 `a0=1`（`QCOM_SCM_INTERRUPTED`）时把 `a0` 设为
  返回值重试，并保留 `x6` token（`ARM_SMCCC_QUIRK_QCOM_A6`）。ADSP 镜像
  约 29 MB，**重试上限必须足够大**（本实现 `100000`；最初 16 次会在 TZ
  仍返回 `a0=1` 时提前放弃，导致 `PAS_INIT/SETUP/AUTH` 失败）；
- **metadata 页**：`EfiReservedMemoryType` 分配且不释放，组装
  `ELF 头/phdr + hash 段` 后 `WriteBackDataCacheRange`，再交给 TZ；
  TZ 会对 metadata 做 XPU/内存保护，不能回收复用；
- **基址固定**：TZ 要求主 ADSP 使用原厂 carveout 基址 `0x9EE00000`；
  把主镜像换到 `0x89E00000` 时 `PAS_MEM_SETUP` 返回 `a0=0xffffffffffffffff,
  a1=3`；
- 加载段后对 carveout 做 `WriteBackDataCacheRange`，再 `AUTH_AND_RESET`；
- `QCOM_SCM_PROTOCOL` 不存在时走直连 SIP SMC（与 GPU 的 ZAP 加载同一后备）。

### 2.3 诊断变量 `MojitoAdspDiag`

GUID `{7A6B2C41-9E1D-4B7A-8C3E-5D2AF164908B}`，312 B；acpi216 成功值：

```
Magic='MJAD' Version=1 Stage=5 Flags=0x1ffe RawSmcUsed=1 Status=0
Dtb:  FileBytes=4044  MinAddr=0x9f280000 MaxAddr=0x9f2a8000 MemSize=0x28000
      MetadataBytes=4044 Segments=1 LoadedFiles=1 Relocatable=1
      ScmStatus/TzResult/RawA0 全 0 CarveoutBase=0x9ed80000
Main: FileBytes=8604  MinAddr=0x9ee00000 MaxAddr=0xa4400000 MemSize=0x5600000
      MetadataBytes=8604 Segments=58 LoadedFiles=56 Relocatable=1
      ScmStatus/TzResult/RawA0 全 0 CarveoutBase=0x9ee00000
```

读取命令（需要 `SeSystemEnvironmentPrivilege`）见 acpi208 阶段文档的
PowerShell 片段，变量名改为 `MojitoAdspDiag`、GUID 用上面的值。

### 2.4 SimpleInit RamLog 与 ADSP carveout 的冲突

`0x9EE00000..0xA4400000` 是 86 MiB ADSP carveout，其中也包含
`Display_Demura`（`0xA3500000..`）区域。ADSP 认证完成后 TZ 对该 carveout
开 XPU 保护，SimpleInit 的 `RamOnlySerialPortLib/RamLog.c` 若仍从
`0xA3500000` 读 Ring 签名会数据中止：

```
EXC ESR 96000010 ELR D168CC78 FAR A3500000 INS B9400108
```

修复（`woa-adsp-ramlog.patch`，SunUEFI 根目录）：
- `uefi/components/product-support/Library/RamOnlySerialPortLib/RamLog.c`
  的 Ring 基址改为 ProductCore 的日志环 `0xA8200000`；
- `PianoDwc3Device.c` 的 `PIANO_USB_CONSOLE_BASE` 后备值同步为
  `0xA8200000`（DSC 构建选项此前已是该值）；
- `prepare_simpleinit.py` 的 `prepare_defaults()` 增加已打补丁检测，使
  SimpleInit 可重复构建（重复执行不再报 `Unexpected SimpleInit config
  initialization`）。

作者机重建指纹：SimpleInit 26,828,800 B /
`594ca7f160bb097c313cb505edc431c6ba14afbad219172b256eeb61622627f5`；
APP payload 26,828,864 B /
`3cfb23b6c08206d10fe96cea9e70be8f4559ffd84191da489f6ababb42528a1f`。
（干净树绝对路径不同会改变 CLANGDWARF 调试路径，尺寸一致、哈希可不同。）

### 2.5 UCSI bridge（0.4.0.0）

`mojito_batt` 继续作为 `PMIC_RTR_ADSP_APPS` 通道的唯一 owner，并在同一
GLINK 线程中增加 pmic_glink UCSI client（owner `0x800B`，与 Linux
`ucsi_glink` 相同）：

- `0x11 READ_BUF`：请求 ADSP UCSI data block（48 字节 UCSI v1 结构 +
  `ret_code`）；
- `0x12 WRITE_BUF`：写入 48 字节 data block（CONTROL 等）并返回
  `ret_code`；
- `0x13 NOTIFY`：ADSP 主动通知（插拔/状态变化）。

桥接接口在 [`../usbc/src/mojito_ucsi_if.h`](../usbc/src/mojito_ucsi_if.h)：
`mojito_batt` 注册内核 callback `\Callback\MojitoUcsi`，`mojito_ucsi.sys`
以 `ExNotifyCallback(MOJITO_UCSI_SUBMIT, &req)` 提交同步 READ/WRITE 请求，
`mojito_batt` 在 GLINK 工作线程中完成并通过 `MOJITO_UCSI_NOTIFY` 转发
ADSP 通知。诊断在 `Services\mojito_batt\Parameters`：
`UcsiBridge`、`UcsiOps`、`UcsiFails`。完整的 Windows UCSI/PD 验证见
[`../usbc/README.md`](../usbc/README.md)。

### 2.6 AudioReach GPR 音频桥（0.7.1.0，0.7.2.0 开机重放修复）

0.7.1.0 在同一 GLINK 线程中打开第二个逻辑通道 `adsp_apps`（ALCID=2，
20 × 512 B intents），向 APM 发 `GET_SPF_STATE`，并在通道就绪后自动发送
`kGraph0`（0x4001）/`kGraph40`（0x4010）的 `APM_CMD_GRAPH_OPEN`（包数据在
[`src/graph_pkts.h`](src/graph_pkts.h)，由 `repro/woa/audio/tools/gen_graph.py`
生成）。对内核音频驱动创建设备 `\Device\MojitoAdsp`（符号链接
`\DosDevices\MojitoAdsp`），支持：

| IOCTL | 码 | 说明 |
|---|---|---|
| SEND | `0x83002000` | 发送任意 GPR 包（`GprLock` 串行化） |
| RECV | `0x83002004` | 旧接口，输入前 4 字节为超时 |
| FLUSH | `0x83002008` | 清空 16 × 512 B 接收环 |
| RECV_NB | `0x8300200c` | 非阻塞取包（空时返回负 `STATUS_IO_TIMEOUT`） |
| RECV_WAIT | `0x83002010` | 固定 20 ms 等待取包 |

所有收到的 GPR 包经 `OnGpr` 入环（`GprLock` + `GprRxEvt`）；写完成包
（`0x05001004`）不再写注册表诊断。音频路径的详细构建/验证见
[`../audio/README.md`](../audio/README.md)。

**0.7.2.0 开机重放修复**：`PollGprReg` 的注册表调试桥（`GprTxSeq`/`GprTxData`
给 `apm.py`/`gprcmd.ps1` 使用）此前在开机时 `RegSeqLast=0`，会把上次遗留的
`GprTxData` 自动重放一次；若残留的是 `kGraph40`（408 B），它会先于
`mojito_batt` 自己的 `kGraph0` 打开图 `0x4010`，使随后 `kGraph40` 返回
status 24（`AR_EDUPLICATE`），播放驱动初始化失败并导致重启后无声/`audiodg`
挂起。0.7.2.0 在 `Worker` 打开注册表键后把 `RegSeqLast`/`RegTxDone` 设为
`GprTxSeq` 现值、`PcmLoadedSeq` 设为 `PcmLoadSeq` 现值，只接受之后新的 host
写入；实测重启后 `Graph0Status=0`、`Graph40Status=0`、`GraphRsp=2`。

## 3. Windows 驱动（`mojito_batt.sys` 0.9.2.4 / 电池类 0.8.7.0）

源码：[`src/mojito_batt.c`](src/mojito_batt.c) + [`src/mojito_adsp.c`](src/mojito_adsp.c)
+ [`src/mojito_adsp.h`](src/mojito_adsp.h) + [`src/mojito_adsp_smc.S`](src/mojito_adsp_smc.S)，
INF：[`src/mojito_batt.inf`](src/mojito_batt.inf)，构建脚本：
[`src/build.sh`](src/build.sh)。改编自 `nx789j-woa` 的 MIT 许可
`adsp/nxbatt`（含 0.4.x UCSI bridge），适配 mojito 的 SMEM 分区/通道与
电池属性语义。

### 3.1 协议常量

| 项 | 值 |
|---|---|
| SMEM PA / size | `0x81D00000 / 0x200000` |
| TCSR mutex | `0x01F43000`（lock 3，`$TOC` 位于 SMEM 末尾 `-0x1000`） |
| IPCC | `0x00406000`，发送偏移 `0x0C`，signal `(3<<16)|0`（LPASS=3） |
| GLINK remote pid | 2（lpass/ADSP） |
| SMEM items | `478` descriptor、`479` fifo0(tx)、`480` fifo1(rx) |
| Channel / LCID | `PMIC_RTR_ADSP_APPS` / 1 |
| battmgr owner | `0x800A` |
| battmgr opcodes | `0x30` BAT_PROP_GET、`0x31` BAT_PROP_SET、`0x32` USB_PROP_GET、`0x48` `BATTMGR_CHG_CTRL_LIMIT_EN`（`enable,target_soc,delta_soc`） |
| 充电控制属性 | 24 `BATT_CHG_CTRL_EN`、25 `START_THR`（50–95）、26 `END_THR`（55–100）；10 `BATT_CHG_CTRL_LIM`（0=物理停充，恢复用属性 11 `LIM_MAX`，本机 12,400,000 µA） |
| UCSI owner / opcodes | `0x800B`；`0x11` READ_BUF、`0x12` WRITE_BUF、`0x13` NOTIFY |
| UCSI bridge | `\Callback\MojitoUcsi`（`MOJITO_UCSI_SUBMIT` / `MOJITO_UCSI_NOTIFY`） |
| 电池属性索引 | 0 状态、1 健康、2 在位、3 充电类型、4 容量（%×100）、5 SOH、7 电压、9 电流（µA，快充负值）、10/11 充电限流、12 温度、15 循环、16 设计容量、17 满容量、20 预计时间、22 功率、24–26 充电阈值等 |
| USB 属性索引 | 0 在线、1 电压、3 电流、4 最大电流、5 输入限流、6 类型、7 适配器类型 |

GLINK 轮询线程：映射 SMEM/mutex/IPCC → 等待远端 FIFO → `VERSION/OPEN`
握手 → 每 0.5 s 轮询；每 10 轮（约 5 s）做一次完整属性 sweep 并 `Publish`；
其余轮次只问 USB online/电压，USB 插拔变化时快速补问电量/状态/电流并发布。

### 3.2 电池类接口与状态映射

- `BATTERY_MINIPORT_INFO_V1_1`（含 `Fdo`）+ WMI 回调
  （`IoWMIRegistrationControl`、`BatteryClassSystemControl`、`BatteryClassQueryWmiDataBlock`）；
- 容量/满充使用 `NOMINAL_MV=3870` 做 `uAh→mWh` 换算；0.9.1.0 起
  `DesignedCapacity` 用属性 16，`FullChargedCapacity` 用本次启动固定的
  `ReportFullUah`（StartDevice 占位注册值/上次 `LearnedFullUah`），避免
  Windows 内核缓存的 MaxCapacity 与 ADSP 动态属性 17 不一致导致
  `GetSystemPowerStatus` 百分比偏差；ADSP 原始属性 17 保存在 `AdspFullUah`，
  SOC≥98% 时学习写入 `LearnedFullUah` 供下次启动；
- ADSP 拔线后有时仍报 USB online=1，驱动用 USB 电压 `<3.5 V` 强制在线=0；
  0.8.0 起移除旧版“弱 USB 源负电流（`< -30 mA`）判成未充电”的保护：SM8750
  ADSP 在 PD 快充时把电流上报为负值（与 Linux `qcom_battmgr.c` 注释一致），
  `Publish`/`BQueryStatus0` 改为按状态属性/在线状态直接映射，PD 快充遥测
  `Charging=True` 与约 32–37 W 功率恢复显示；
- 首次注册电池类后做一次短暂“伪拔线→恢复”以触发任务栏重建图标
  （Explorer 启动后才出现的电池，Windows 只在 AC 线变化时刷新图标）；
- `BatteryClassStatusNotify` 在首次有效、电源状态变化、容量百分比变化、
  阈值命中以及注册后 6 个 sweep 内触发；USB 状态变化时调用
  `BatteryClassUpdateData`；
- **关键修复（必须保留）**：`BatteryClassIoctl` 对不支持的 IOCTL
  （`STATUS_NOT_SUPPORTED`，例如 `IOCTL_BATTERY_CHARGING_SOURCE_CHANGE =
  0x294050`）不会完成 IRP，miniport 若把它转发给下层 ACPI PDO 会使设备栈
  硬挂起（表现为 `Publish` 返回后整机冻结、无 bugcheck）。驱动必须本地
  完成 IRP：

  ```c
  if (x->Class) st = BatteryClassIoctl(x->Class, I);
  if (st == STATUS_NOT_SUPPORTED) {
      I->IoStatus.Status = STATUS_NOT_SUPPORTED;
      I->IoStatus.Information = 0;
      IoCompleteRequest(I, IO_NO_INCREMENT);
      return STATUS_NOT_SUPPORTED;
  }
  return st;
  ```

### 3.3 构建、catalog 与安装

```bash
# 1) 主机构建 + Authenticode 签名（需 WDK 10.0.26100.0 ARM64 库，含 battc.lib/wmilib.lib）
SDK_PKG=/path/to/sdk/pkg \
CLANG_BIN=/path/to/clang-19/bin CERT=/path/mjt.crt KEY=/path/mjt.key \
  bash repro/woa/battery/src/build.sh /path/to/YARP /tmp/batt_out
# -> mojito_batt.sys（0.9.2.4 为 69,656 B，签名后
#    92fca85e…；/Brepro 可复现 unsigned，签名哈希随签名时刻变化）、mojito_batt.inf
#    0.9.2.4 构建源码 hash 见 §3.3 末尾；ADSP 固件需单独放
#    System32\drivers\mojito_adsp\（cleanroom 用 stage_external.sh --adsp-fw）

# 2) Windows 上生成可被 pnputil 接受的 catalog（离线 make_cat.py 布局会被拒：
#    "hash for INF not present in catalog"）
#    staging 目录只放 mojito_batt.sys / mojito_batt.inf
powershell -NoProfile -Command "New-FileCatalog -Path C:\Windows\Temp\batt `
  -CatalogFilePath C:\Windows\Temp\batt_unsigned.cat -CatalogVersion 2.0"
# 把 unsigned.cat 取回主机后重签成 mojito_batt.cat：
UNSIGNED_CAT=/tmp/batt_unsigned.cat ... bash repro/woa/battery/src/build.sh ...
#    （或直接调用 repro/woa/wcn/src/sign_windows_cat.py）

# 3) 上传 staging 文件与 ADSP 固件（68 文件 → System32\drivers\mojito_adsp\）。
#    **不要对运行中的系统执行 pnputil /add-driver ... /install**（或重启
#    ACPI\MJTB0001\0），已知会触发秒卡徽标/挂起；只 Stage 后重启由 PnP 绑定：
#    powershell -ExecutionPolicy Bypass -File C:\Windows\Temp\deploy\scripts\install_all.ps1 -Phase Stage
#    重启 Windows（让 ADSP 在 StartDevice 内重新加载/GLINK 握手并由 PnP 绑定）
# 现网服务 ImagePath 暂存方式（0.9.2.4 手工步骤，尚无脚本）：
#   copy /Y C:\Windows\Temp\batt\mojito_batt.sys C:\Windows\System32\drivers\mojito_batt_0924.sys
#   sc config mojito_batt binPath= C:\Windows\System32\drivers\mojito_batt_0924.sys
#   （sc config 需要重启生效；不要在运行中重启电池 PnP）
```

INF `DriverVer = 01/02/2027,0.9.2.4`（0.9.2.4 增加 Windows 侧 ADSP PAS/PIL
加载；容量遥测/阈值/传感器/UCSI/音频桥沿用 0.9.1.0–0.9.0.9）；catalog 需要
用本地测试证书重签，测试证书/私钥不随仓库分发。**0.9.2.2 的 worker 线程加载
蓝屏教训**：`MojitoAdspLoad()` 必须在 `IRP_MN_START_DEVICE` 同步执行完毕，
不得放进 `PsCreateSystemThread` worker；恢复需 EDL 离线替换系统盘旧 `.sys`
或正常启动旧版，勿在线重启电池 PnP。

**多版本并存/回退注意**：DriverStore 中保留旧 `mojito_batt.inf_arm64_*`
包时，Windows 重启后可能仍选中旧绑定（实测 0.8.4/oem21 覆盖 0.8.5/oem22）。
更新后先确认 PnP 绑定，再删除旧驱动包（旧包可先备份到私有目录）：

```powershell
pnputil /delete-driver oemXX.inf /force                 # 非活动旧版本
pnputil /delete-driver oemYY.inf /uninstall /force       # 活动旧版本
pnputil /scan-devices
Get-PnpDeviceProperty -InstanceId 'ACPI\MJTB0001\0' `
  -KeyName DEVPKEY_Device_DriverInfPath   # 以实际发布的 oemXX.inf 为准
Get-PnpDeviceProperty -InstanceId 'ACPI\MJTB0001\0' `
  -KeyName DEVPKEY_Device_DriverVersion   # 发布包应为 0.9.2.4；现网 _0924 暂存方式下 PnP 元数据可能仍是旧包版本
# 现网可用服务 ImagePath 暂存：C:\Windows\System32\drivers\mojito_batt_0924.sys
# （service ImagePath 指向该文件；0.9.2.4 尚无自动脚本），升级后确认 sc qc mojito_batt。
# 重启 Windows 完成旧包卸载/GLINK 重新握手
```

从 0.8.1–0.8.4 升级时，注册表 `Parameters` 下可能残留 `Dbg*` 调试值；
0.8.5 已不再写入，但不会自动删除旧值，可手动清理。

**源码/产物指纹（0.9.2.4，2027-01-02）**：
`signed mojito_batt.sys` 69,656 B
`92fca85ef49419495dd2ff6bf377b13632344c59212a6d5e1d4d9b01ab3e7491`；
`mojito_batt.inf`
`3fbb080d20c9b3c5807e5dfaef3048540f188a70fea177ad98ba53845779ab80`；
`mojito_batt.c`
`bc1ca1660fc7034b9d112967cbc3cbdc7de98fb29ffb99236aec99d86c93adb5`；
`mojito_adsp.c`
`86f36b26f9090365f7633a0daa8b9080d33628fdc1bd42105edf0e9c205e300a`；
`mojito_adsp.h`
`1e7925b3df11896e39d10966efb91129377b923f0e0ba824cc383ff49f6889ff`；
`mojito_adsp_smc.S`
`f762524a08eedda50d5e354651f9d04bbce4204911807ff92da72a4ada2d65f6`；
`src/build.sh`
`c69c57b66aa5afa92ef96fa80bd9594896cb775ad91f2bf4709aa812bd07e932`。
**2027-01-02 HT3 当前构建**：`signed mojito_batt.sys` 71,704 B
`002e3682241548e53ebaa0425db561f38fd49302933d3ae85c903354da8ab82d`
（含 UCSI 超时缩短/Ask 失败不退出/每轮只服务一次 UCSI、`DiagRxAvail/DiagLastCmd/
DiagPumpErr` 等 GLINK 诊断、`BattAskFails`、STOP/REMOVE `CancelFrpcPending()`）；
已实机加载，电池/UCSI/传感器/音频桥正常；`mojito_batt.inf` 仍 `3fbb080d…`。
历史 **0.9.1.0（2026-12-31）**：`mojito_batt.c`
`7d3fa1dfa9fffc31e9ba2b17559f50a1c8f5c64b0e7025d108360b86384d5ed1`；
`mojito_batt.inf` `67e902cbcae7ffd8282f2d1ba88d71ea1be1c26c5832fa28ed4c7d8a6f566c90`；
`src/build.sh` `bb6e3454…`（已加 `/Brepro`，两次重建 unsigned
`mojito_batt_unsigned.sys` 均为 34d3a82f…；签名后 `mojito_batt.sys` 63,512 B，
签名时刻不同哈希会变；设备现网 `mojito_batt_0910.sys` 为加 `/Brepro` 前同源
签名产物 63,512 B `fa9f2353e78c9f4125b184a637f66d10849cd98dde292b6d3abaa3d9d1e5f958`）。
历史 0.9.0.9（2026-12-28）：`mojito_batt.c`
`1caa2ac5bb89789d0a15c0a1c86ba55ae51486a58cc0f73bc85047fb031aa5f7`；
`mojito_batt.inf` `7c8b4694497bc7322e84f89c757aeb0189c6517114c6def57c82bbaac7dee648`；
`src/build.sh` 重建（`mjt.crt` 自签）`mojito_batt.sys` 62,488 B
`0791afdf9050e9d1a32987284a7ac91c94a4f17b64986dbabd37d3a2e9d8c518`；
历史设备暂存 `C:\Windows\System32\drivers\mojito_batt_099.sys` 同哈希
（`build.sh` 重建时 PE TimeDateStamp/签名时刻不同，代码节一致）。
历史 0.9.0.8：`mojito_batt.c`
`543c9e2789b0cc78b40dc6fbac16724dfc5f4ce6096ba16ada7143d546bdba1d`、
`mojito_batt.inf` `a0700730…`、sys 63,000 B `4ff24d2d…`（设备暂存件
`mojito_batt_098.sys` `14c3c92d…`）。
历史 0.8.7.0：`mojito_batt.c`
`a8c80489392fbf9d0bff777fc44c94519a16286fcc7cd7f65dcb80b7a673f103`，
`mojito_batt.inf` `22784667…`，cat `e3c67d94…`，sys 42,008 B `a1c77c08…`；
`graph_pkts.h` 未变 `df250a8a…`。

### 3.4 用户充电阈值与物理停充（0.8.0–0.8.6）

**参数**（`HKLM\SYSTEM\CurrentControlSet\Services\mojito_batt\Parameters`）：

- `ChargeLimitEnable`（DWORD，1 启用 / 0 关闭；键不存在时驱动不做任何充电控制）；
- `ChargeLimitEnd`（55–100，默认 80，停止充电电量）；
- `ChargeLimitStart`（50–95，默认 75，恢复充电电量，必须小于 End；固件按 5% 步进量化）。
- 驱动每 ~5 s sweep 读取一次，修改后无需重启；当前界面由
  [`../control-center/`](../control-center/README.md) 的 `Mojito 控制中心`
  提供（旧 [`charge-limit/`](charge-limit/) 仅历史归档，已淘汰）。Windows
  设置没有此设备的 OEM 充电上限页面。

**两层机制（实测结论）**：

1. **阈值上报层**：`BATTMGR_CHG_CTRL_LIMIT_EN (0x48)` 请求
   `{enable=1, target_soc=End, delta_soc=End-Start}`，ADSP 接受并回读属性
   24/25/26，达到阈值时也会把 battmgr 状态/`Charging` 翻成 `False`，但
   **不会切断实际充电电流**。0.8.0/0.8.1 实测 79–80% 与 95–96% 状态已翻转，
   电流仍保持 ~-4 A 并继续充到 100%；PD 切换/周期重发 0x48 也无效。
   因此 0.8.4 起不再周期重发 0x48，只在配置变化、USB/适配器签名或电池
   状态变化时重发，用于 ADSP 状态与 UI 回读一致。
2. **物理停充层**：`BAT_PROP_SET (0x31)` 写属性 10
   `BATT_CHG_CTRL_LIM`：`0` = 停充；写回属性 11 最大值（本机
   `12,400,000 µA` = 12.4 A）恢复充电。0.8.2 用临时 raw battmgr 通道实测：
   PD 快充中写 0 后原始电流 `-3.96 A → 0 mA`、电池电压回落约 100 mV、
   PD 输入 `2990 → ~730 mA`、AC 仍在线、状态不充不放。

**滞回逻辑（`ApplyChargeConfig`）**：

- 用原始属性 4（SOC×100，如 9600 = 96%）；SOC ≥ End×100 置
  `ChgLimStopped=1` → prop10=0；SOC ≤ Start×100 清 `ChgLimStopped=0` →
  prop10=limMax。启动/重新初始化时若已 ≥End 也立即停充；
- 停充态下若 AC 在线且 `|Prop[9]| > 400 mA`（0.8.3 曾出现 prop10=0 与
  0x48 状态翻转的竞态），每轮重发 prop10=0，直到实际电流收敛到 0（0.8.4）；
- 禁用限制时写回 limMax，并仍发送 `0x48 {enable=1, target=100, delta=5}`：
  这与 Linux `qcom_battmgr` 一致（固件 API 始终 enable=1，100/95 即“不限制”），
  因此 ADSP 回读 `ChargeCtrlEn=1/Start=95/End=100` 是固件常态，不代表限制
  仍生效；0.9.1.0 增加 `ChargeLimitActive`（有效开关）、
  `ChargeLimitEffStart/EffEnd`（有效目标）明确语义，Control Center 关闭时
  显示“不限制（充满 100%）/ 阈值目标 100%/95%”。诊断寄存器：
  `ChargeCtrlEn/Start/End`、`ChargeCtrlSeen`、
  `ChargeCmdTarget/Start/Delta/Limit`、`ChargeLimitActive/EffStart/EffEnd`、
  `ChargeSent/Ack/Result/RspLen/Fails/LastOk`（0x48 回执）、
  `ChargeLimitStopped`、`ChargeLimitCmd`（最近一次 prop10 目标值）、
  `ChargeLimitAck`、`ChargeLimitFails`。2026-12-31 实测启用 80/75：驱动
  `CmdTarget=80/CmdStart=75/Active=1/Ack=2/Fails=0/LastOk=1`，ADSP 回读
  1/75/80；关闭后驱动与 ADSP 回到 `Active=0/CmdTarget=100/CmdStart=95`、
  `CtrlEn=1/Start=95/End=100`，物理限流恢复 `12400000`。

**实机验证（2026-12-22，官方 26300 cleanroom）**：

| 版本 | 测试 | 结果 |
|---|---|---|
| 0.8.0 / 0.8.1 | 80/75、95/90 仅 0x48 | ADSP 状态/回读翻转但电流继续充到 100% → 失败，定位需 prop10 |
| 0.8.2 | 临时 raw battmgr 通道 SET prop10 | `SET(0x31) prop10=0` 物理停充，`12.4 A` 恢复；两者均被 ADSP 接受并回读 |
| 0.8.3 | 95/90，97–98% 时设置限制 | 13:42:32 状态/电流开始下降，13:42:46 收敛 `I=0`、`usbI≈728 mA`、`usbV=8957 mV`、`rate=0` |
| 0.8.4 | 96/95 完整周期 | 96% 停充 `I 1286→58→0 mA`、`V=4402 mV`、`usbI 600–970 mA`、`rate=0`；拔 PD 放电至 92–93%（≤95）自动恢复 prop10；14:24:36 重插 PD 恢复快充 `raw I=-5100 mA`；充回 96% 于 14:27:21 自动停充（`I=0`、`V=4421 mV`、`rem 46127 flat`） |
| 0.8.5（最终） | 清理调试通道后，固定 80/75 | 绑定 `oem22.inf`、sys `1f86334f…`；`ChargeCtrl 75/80`、`ChargeLimitStopped=1`、`ChargeLimitCmd=0`、`ChargeLimitAck=59`、`Fails=0`、`LastOk=1`；电量 88% 高于 80 停止阈值时 WMI `PowerOnline=True/Charging=False/ChargeRate=0` |

**桌面 UI（历史归档，已淘汰）/ 复现安装**：[`charge-limit/MojitoChargeLimit.ps1`](charge-limit/MojitoChargeLimit.ps1)
为 WinForms 工具（显示电量、`root\wmi BatteryStatus` 充放电与功率、设置值与
ADSP 回读、Ack/失败计数；写入上述三个注册表值）；`MojitoChargeLimit.vbs`
通过隐藏计划任务启动以避开 UAC 提示和控制台窗口；
[`charge-limit/install.ps1`](charge-limit/install.ps1) 复制文件到
`C:\ProgramData\MojitoChargeLimit\`、注册 `MojitoChargeLimitUI`（当前用户，
Interactive，Highest，隐藏 PowerShell）并创建桌面/开始菜单 `充电阈值.lnk`。
2026-12-22 在设备上实测安装成功，快捷方式/任务正常，UI 截图验证显示
“设置 80/75 / ADSP 回报 80/75 / 已应用 Ack=1”；文件指纹：
`MojitoChargeLimit.ps1` `fda4beaa…`（9,420 B）、`MojitoChargeLimit.vbs`
`f3215329…`（104 B）、`install.ps1` `6f9c486d…`。

**0.8.6.0 电源管理器通知加固（2026-12-22）**：0.8.5 及之前偶发启动后
`GetSystemPowerStatus` 返回 `AC=1 Flag=128 LifePct=255`（无系统电池/未知），
任务栏电池图标消失、Settings 电源页显示 100% 假状态，而 `Win32_Battery`/
root\wmi `BatteryStatus` 仍准确；原因是电池类设备的启动通知/AC 状态变化
可能早于 Explorer/电源管理器初始化。0.8.6 在 `ClassInit` 后把通知窗口延长
到 60 个 sweep（约 5 分钟），每个 sweep 调用 `BatteryClassStatusNotify`，
每 6 个 sweep 调用 `BatteryClassUpdateData`（当前真实 AC 状态），并在
pulse 48/36/24/12 时重放伪拔线/恢复脉冲，确保至少一次通知在电源管理器
就绪之后到达。诊断寄存器 `BattInitSt`、`BattNotifySt`、`BattUpdateSt`
（均为 0=STATUS_SUCCESS）、`BattNotifyCnt`、`BattUpdateCnt`；实测重启后
`GetSystemPowerStatus=AC=1 Flag=8 LifePct=57`、WMI `Charging=True`。

**0.8.7.0 启动期电池 Abandoned 修复（2026-12-23）**：0.8.6.0 仍偶发在启动早期
被电源管理器判为 Abandoned：`Kernel-Power` 事件 521 记录
`ValidBatteryCount=0 / AbandonedBatteryCount=1`（对比正常启动为 `1/0`），
此时 `GetSystemPowerStatus` 固定为 `AC=1 Flag=128 Pct=255`，后续即使
`BattNotifyCnt=60`、USB 重插/AC 状态变化也无法恢复。根因是
`BatteryClassInitializeDevice` 仍在 worker 中等待 ADSP 属性就绪后才调用；
启动很快时电源管理器先完成枚举并把该电池标为 Abandoned。0.8.7.0 把
`BatteryClassInitializeDevice` 移到 `IRP_MN_START_DEVICE` 成功之后，在
启动 worker 之前用有效占位值（50.00%、默认容量 12.7 Ah）设置 `Tag=1`/
`Valid=1` 并注册电池类，ADSP 真数据到达后在 `Publish()` 中替换并发送通知。
实测重启后 `ValidBatteryCount=1 / AbandonedBatteryCount=0`、
`GetSystemPowerStatus=AC=1 Flag=8 Pct=52`、`Win32_Battery` 53%，
任务栏电池图标与百分比恢复。诊断寄存器仍为 `BattInitSt/BattNotifySt/BattUpdateSt=0`。

**0.9.0.9 移除开机伪拔插脉冲（2026-12-28）**：0.8.6 遗留的 `NotifyPulse=60`
（约每 4 s 一次 `BatteryClassStatusNotify`、每 6 次 `SendChargingUpdate`、
每 12 次 `Flip` 伪造一次 AC→电池切换，持续约 4 分钟）在 0.8.7.0 占位注册
修复后已无必要，却带来周期性假拔插功耗/状态抖动。0.9.0.9 删除
`NotifyPulse`/`Flip` 逻辑，仅在 `StartDevice` 占位注册电池、在真实状态/
USB/电量变化时通知；`DriverBuild=0x0909` 标记新二进制。实测 cleanroom
26300（AC 充电中）71.5 s 内电池状态稳定、`BattNotifyCnt=3`（仅占位→真实
状态及一次电量变化）、`BattUpdateCnt=1`（首次 AC 在线），无周期性翻转，
`BattInitSt/BattNotifySt/BattUpdateSt=0`。部署时未用在线电池 PnP 更新，
而是复制到 `System32\drivers\mojito_batt_099.sys` 并把服务 `ImagePath`
指向该文件后重启；PnP 设备元数据暂仍显示旧 `oem7.inf`/0.9.0.8。

### 3.5 传感器传输扩展（0.9.0.0–0.9.0.8，2026-12-24）

`mojito_batt` 0.9.0.x 在原有电池/音频/UCSI 功能之上扩展为 ADSP GLINK 的唯一
owner，供 Windows 传感器链路使用（上层实现见
[`../sensors-win/README.md`](../sensors-win/README.md)）：

- **GLINK 逻辑通道**：新增 `IPCRTR`（`SLCID=3`，IPCRTR QRTR/QMI，8 个 4096 B
  host RX intent）与 `fastrpcglink-apps-dsp`（`FLCID=4`，FastRPC，8 个 1024 B
  intent），与 `PMIC_RTR_ADSP_APPS`（LCID 1）、`adsp_apps`（ALCID 2）并存；
  G_OPEN/G_OPEN_ACK 后才 advertise intent，禁止重复 G_OPEN。
- **FastRPC 内核传输**：设备 `\Device\AlsCharge`，IOCTL `0x226090`（ready）与
  `0x22608c`（flat buffer：句柄/sc/status/描述符表/0x90 起 payload）；支持
  INIT_ATTACH/CREATE_STATIC/remote_handle_open、listener poll（handle=7，
  `sc=0x06020200`，输出长度取 ADSP 写入的 out0+0xc）和最多 8 个并发 pending
  slot；每个文件对象保存 per-open client_id，消息 `fastrpc_msg.pid` 对
  handle!=1 发送该 client_id；所有连续缓冲使用低 4 GiB
  (`lo=0x80000000, hi=0xFFFFFFFF`)，`qcom_smmu.sys` 0x22a600 以 tag `"AUDO"`
  配置 4 对 SID（0x1003/0x80、0x1043/0x20、0x1001/0x80、0x1041/0x20）。
- **设备节点**：`\Device\QcomSensorData`（IOCTL `0x226098`：输入 4 B record id，
  输出 0x20 B 记录：record 0 ALS、record 2 gyro、record 3 accel，`+0x14` 状态、
  `+0x18` InterruptTime 时间戳由驱动填）、`\Device\QcomHaptics`
  （`0x226094/0x2260cc` 返回零）、`\Device\MojitoSsc`（自定义 IOCTL
  `0x8300:0x900` send / `0x901` recv / `0x902` status / `0x903` set record，
  16 项 4 KiB RX ring）。
- 修复记录：0.9.0.4 去除 DISPATCH 级别 `ZwFlushKey`、0.9.0.5 per-open
  client_id、0.9.0.6 listener poll 输出长度、0.9.0.8 取消 per-PD 串行限制、
  注册表诊断计数写入；`DriverBuild=0x970`。实机 clean 启动：`QcomSensors`
  auto 服务 FastRPC Tx/Rx=310/308、`FrpcBad=0`，`mojito_sensors_live.exe`
  持续写入 ALS/gyro/accel 记录；电池类 `Win32_Battery`/UCSI 同步保持正常。

## 4. 验证

```powershell
Get-CimInstance Win32_Battery | Format-List Name,BatteryStatus,EstimatedChargeRemaining,DesignVoltage,Status
Get-CimInstance -Namespace root\wmi -ClassName BatteryStatus |
  Format-List RemainingCapacity,Charging,Discharging,PowerOnline,Voltage
# GetSystemPowerStatus（C# P/Invoke）
```

acpi216 + 0.3.0.0 作者机实测（删除 ESP `base.txt` 后连续重启 3 次）：

```
Win32_Battery: Name=Mojito TB522FU Battery Status=2 Charge%=36 DesignV=3713
BatteryStatus (root\wmi): ACPI\MJTB0001\0_0 RemainingCapacity=17778
  Charging=True Discharging=False PowerOnline=True Voltage=3713
GetSystemPowerStatus: AC=1 Flag=8 LifePct=37 SysStatus=0 LifeTime=-1 FullLife=-1
```

驱动/服务：

```powershell
sc query mojito_batt     # STATE 4 RUNNING
```

**2027-01-02 HT4 实测**：`mojito_batt 0.9.2.4` Running，
`HKLM\...\Services\mojito_batt\Parameters\AdspLoadStatus=0`，
`AdspLoadDiag` Stage=7、DTB Retries=1、Main≈89、CPU=5；电池实时充电
（约 41–47%）、`Win32_Battery`/`GetSystemPowerStatus` 正常；S0ix 506/507
唤醒后 `AdspLoadStatus` 仍为 0，GPU ZAP/144 Hz/电池/link 均正常。
历史 UEFI 加载：`MojitoAdspDiag` 为 `Stage=5 / Flags=0x1ffe / Status=0`、
`qcom_gpu` 与 `mojito_bl` 同时 Running；重启后电池节点和遥测保持。0.4.0.0 实测电池类
遥测仍正常（PD 充电阶段电量 63%→64%，`Win32_Battery` OK），并同时向
`mojito_ucsi` 提供 UCSI bridge（`UcsiBridge=1`、`UcsiFails=0`）；完整
UCSI/PD 交换记录见 [`../usbc/README.md`](../usbc/README.md)。

### 4.1 充电基线测试与历史限制（2026-12-22，0.8.x 已解决）

- **测试方法**：Windows 设备与记录主机接入同一 Wi‑Fi；设备侧后台脚本每 2 秒
  经 TCP 反向上报 `Win32_Battery`、root\wmi `BatteryStatus` 与
  `BatteryFullChargedCapacity`（主动出站连接，USB 数据线断开也不影响）。
- **实测基线（0.7.1.0）**：PD 快充 51%（3.86 V）→100%（4.529 V）约
  **43.8 分钟**，满容量 48,049 mWh，按容量增量折合平均约 31.7 W；90% 后
  恒压收尾（峰值约 4.557 V），100% 后 5.7 分钟保持 100%、电压稳定在
  4.53–4.54 V，无过充；当前无充电阈值，默认直接充满。
- **历史限制（0.8.0 已修复）**：PD 快充切换后 `BatteryStatus.Charging=False`、
  `ChargeRate=0`，但电量/电压/容量正常上升；原因是 SM8750 ADSP 在快充时把
  `BATT_CURR_NOW` 报成负值，旧版 `Publish`/`BQueryStatus0` 中“负电流视为
  未充电”的弱 USB 源保护误判。Linux 主线 `qcom_battmgr.c` 对同样现象有
  注释和符号规范化处理。0.8.0 移除该误判后实测 PD 快充
  `Charging=True`、`ChargeRate≈32–33.5 W`、电量 15%→21%（约 1%/min）；
  0.8.5 保留此修复。
- **充电阈值/停充（0.8.0–0.8.5 已实现并验证）**：0x48 仅更新 ADSP 阈值
  状态/回读，不切断实际电流；物理停充由 `0x31 SET prop10=0` 完成，
  `prop10=12.4 A` 恢复，完整停充/恢复周期见 3.4。恢复滞回需要电量降到
  恢复阈值以下：停充时 AC 保持在线、系统由外接电源供电，电池电量基本
  不下降；若要自动恢复，需要拔掉外接电源让电量降至 `ChargeLimitStart`
  以下（或调高阈值/关闭限制），再接入电源。

## 5. 排错

- **Windows 无 `ACPI\MJTB0001` / 无电池**：HT4 起先读 `AdspLoadStatus`
  与 `AdspLoadDiag`（`Services\mojito_batt\Parameters`），确认 Stage=7、
  Status=0、DTB/Main Retries 正常；若不是，检查
  `System32\drivers\mojito_adsp\` 68 个本机原厂文件是否齐全、`adsp.mdt`/
  `adsp_dtb.mdt` 哈希是否与上表一致；旧固件回退时才读 UEFI
  `MojitoAdspDiag`（Stage=5/Flags=0x1ffe）。ADSP 未运行则 `mojito_batt`
  的 SMEM 握手会超时退出，不会创建电池类。
- **升级 0.9.2.x 蓝屏 0xD1**：确认 `MojitoAdspLoad()` 位于 `StartDevice`
  同步路径而非 worker 线程（0.9.2.2 教训）；通过 EDL 离线替换系统盘
  `mojito_batt_0924.sys` 或回退旧 `_0910.sys` 后正常重启修复。
- **装/更新驱动后服务 Running 但无电池**：热替换时 ADSP 上仍保留旧 worker
  打开的 GLINK 通道/FIFO 状态；重启 Windows 后重新握手即可。作者机实测
  热装 oem10 后当次无电池，重启后正常。
- **重启后仍加载旧驱动版本**：DriverStore 中残留多个 `mojito_batt` oem 包
  时，PnP 可能回退旧绑定（实测 0.8.5 被 0.8.4 覆盖）。按 3.3 删除旧包
  （活动旧包用 `/uninstall`）、确认 `DEVPKEY_Device_DriverInfPath` 与
  `DEVPKEY_Device_DriverVersion` 后重启。
- **限制已达停止阈值但没断电/仍充电**：检查 `ChargeLimitStopped=1`、
  `ChargeLimitCmd=0`、`ChargeLimitAck` 是否增长、`ChargeLimitFails=0`；
  若 0x48 回读正确但电流仍大，确认驱动是否为 0.8.3+（prop10 逻辑）。
  若关闭限制，`ChargeLimitEnable=0` 后驱动应写回 12.4 A。
- **`Publish` 后整机冻结、无 bugcheck**：旧版把
  `IOCTL_BATTERY_CHARGING_SOURCE_CHANGE (0x294050)` 等不支持的 IOCTL
  转发给 ACPI PDO 导致死锁/挂起；按 3.2 在 `Ioctl` 本地完成
  `STATUS_NOT_SUPPORTED`。
- **`pnputil` 报 “hash for INF not present in catalog”**：不要在 Linux 用
  `make_cat.py` 生成最终 catalog；在 Windows 用 `New-FileCatalog
  -CatalogVersion 2.0` 生成未签名 catalog，再用本地证书重签。
- **`GetSystemPowerStatus` 显示 `Flag=128 / LifePct=255`**：若
  `Kernel-Power` 事件 521 为 `ValidBatteryCount=0 / AbandonedBatteryCount=1`，
  说明电源管理器已在启动早期把电池标为 Abandoned（0.8.6.0 及更早的延迟注册
  竞态）；状态通知脉冲、USB 重插都不能撤销，需 0.8.7.0 的 `StartDevice`
  提前注册修复并重启。若只是 Explorer 缓存晚刷新（Valid=1 但图标未出现），
  再尝试伪 AC 翻转或重启 Explorer。
- **ADSP 认证失败/超时**：HT4 Windows loader 已用 1,000,000 重试上限并
  **绑定当前 CPU**（`KeSetSystemAffinityThreadEx`，否则重试暴涨失败）、
  metadata 整页清零、保留 x6 token；确认主 ADSP 固定使用 `0x9EE00000`
  （不能换成 `0x89E00000`）。旧 UEFI loader 的上限 100000 仅历史参考。
- **SimpleInit 红屏 `FAR A3500000`**：ADSP 认证后 carveout 被 XPU 保护，
  SimpleInit 日志环必须改用 `0xA8200000`（见 2.4）。
