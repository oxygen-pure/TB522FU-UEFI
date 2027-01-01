# WOA acpi191–acpi201：PCIe0 / WCN7861 Wi-Fi + Bluetooth 打通

> **历史阶段记录（cleanroom 基线 acpi221 / 当前 acpi228 均沿用 WCN0 动态 SSDT）**：文中“必须 Baud=0/115200、高速蓝牙未调通”为当时状态；2026-12-28 起 `nxbt 0.2.1` 已用 8 Mbaud + 完整 WCN7861 Peripheral 初始化（`PhaseMs≈3.3–3.6 s`），2026-12-30 起支持手写笔 `PenShim`，见 `repro/woa/wcn/README.md`。

> 阶段索引与当前状态见 [README](README.md) 与 [docs/status.md](../../../docs/status.md)。

**状态：2026-12-17 凌晨实机验证。** acpi201 固件下，Windows 11 Pro 26200
ARM64 同时具备可用 Wi‑Fi 与蓝牙：

- Wi‑Fi：`ACPI\HMRW7861\0` 绑定 `qcom_wlan`（`oem7.inf`）且状态 OK，
  `qcom_smmu`（`oem6.inf`，`ACPI\HMRI8750\0`）Running；主 `Wi-Fi` 适配器
  `Status=Up / MediaConnectionState=Connected`，此前实机扫描
  `netsh wlan show networks mode=bssid` 可见 5 个 2.4/5 GHz 802.11ax 网络；
- 蓝牙：`ACPI\HMRB7861\0` 绑定 `nxbt`（`oem5.inf`）且状态 OK；
  `nxbt` 完成 `bt-version → bt-rampatch → transport`（`PatchSegs=0x413`、
  `NvmSegs=0x3b`、`ChildD0=1`、`EvtDelivered≥0x33`、`Dropped/Overruns/Stray=0`），
  Windows 枚举出 `Bluetooth Radio`（`NXBT\BTHMINI\...`）、LE 枚举器、
  BTHBRB/RFCOMM/PAN 等，`bthserv`/`BTAGService`/`BthAvctpSvc` 运行中。

> 验证边界（如实记录）：Wi‑Fi 驱动启动、扫描与适配器 `Connected` 已实测；
> 蓝牙 HCI 传输与 Windows 蓝牙协议栈启动已实测。**尚未实测具体蓝牙键鼠
> 配对/输入**，也尚未优化 `Baud=0x11` 的高速波特率切换（当前用
> `Baud=0` 在 115200 下完成 rampatch/NVM 下载，功能正常）。
> 文档不含 SSID、MAC、蓝牙地址、序列号；设备私有固件与驱动二进制不入仓。

## 1. acpi191：Bluetooth DSDT 节点与 nxbt 初版

`repro/uefi/mojitoProductPkg/AcpiTables/Dsdt.asl` 在 `Scope (\_SB)` 增加：

```asl
Device (BTHU)
{
    Name (_HID, "HMRB7861")
    Name (_UID, 0)
    Name (_CCA, 1)
    Name (_S0W, 3)
    Method (_STA, 0, NotSerialized) { Return (0x0F) }
    Name (_CRS, ResourceTemplate ()
    {
        Memory32Fixed (ReadWrite, 0x00898000, 0x00004000)
        Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive) { 0x000001ED }
    })
}
```

- 对应 QUP2 SE6 / UART14（GENI UART），`_CRS` 暴露 16 KiB SE 窗口与
  GSI `0x1ED`。Erhai 参考驱动 `qcom_bt.sys` 也按 `HMRB7861` 查找该窗口，
  但其在本机到登录界面会卡死，已卸载弃用；当前用 `nxbt`。
- `nxbt`（源码见 `repro/woa/wcn/`）是 KMDF 1.33 总线驱动，直接初始化
  GCC QUPv3 wrap2/S6 时钟、QUP2 interconnect BCM、GPIO24–27，轮询 GENI
  UART，运行高通蓝牙上电流程，并创建 `MS_BTHX_BTHMINI` 子设备，让系统
  `bthmini.sys`/BthPort 接上 HCI。
- 关键改动（相对 `devnotcc/nx789j-woa @88cff07` 的 MIT `nxbt.c`，仅 1 处）：
  `BtPowerCycle()` 原本只允许 PMIC BT_EN 初始值 `0x80`，否则跳过（注释
  “not ours to touch”）。mojito 没有用户态 `nxkeys` 预先拉起 BT_EN，
  POR 值为 `0x00`；补丁允许 `0x00` 或 `0x80`，由驱动写 `0x00 → 0x80`
  （SPMI PPID `0x58A`、DIG_OUT_SOURCE_CTL `0x44`，只写该寄存器）。
- 配置（`HKLM\SYSTEM\CurrentControlSet\Services\nxbt\Parameters`）：
  `Mode=3`、`FwDir=\??\C:\Windows\System32\drivers\wcn7861-bt\`、
  `BtEnCycle=1`、`StartDelayMs=3000`、`Baud=0`。
- `Baud=0` 是当前已验证的 workaround：默认 `0x11` 会在
  `bt-version` 后尝试切高速波特率并停在 `bt-baud`/`bt-baud-no-answer`；
  设为 0 跳过波特率切换，UART 保持 115200 完成 rampatch/NVM 下载。
- 固件（从本机 stock 蓝牙固件提取，不入仓）：
  - `brhbtfw20.tlv`：由 stock `brhbtfw20.device.tlv` 改名，253,428 B，
    sha256 `1d55257cab6b5002463f9271f2d7285b67b22473d78503ab3805559c6b823334`；
  - `brhbtnv20.bin`：stock NVM，14,139 B，sha256
    `34450975983f8a26a32ab067489e3f7bcdd55378ce322271921918491a42b284`。
  - 驱动按 `BtBoardId` 选 `brhbtnv20.b<bdi>`，本机 `BtBoardId=0` 回退到
    `brhbtnv20.bin`；`address.bin` 不被 `nxbt` 使用，也不要放入公开仓库。
  - 本地蓝牙地址由芯片 NVM 在运行时读取（`BdAddrRead`），不写入文档/仓库。

## 2. PCIe0 / WCN7861 硬件与地址

WCN7861（Peach v2，PCIe ID `17cb:110e`）挂在 SM8750 PCIe0 根复合体下：

| 模块 | 基址 / 窗口 | 说明 |
|---|---|---|
| PCIe0 PARF | `0x01C00000` | 窗口映射 `0x01C00000/0x100000`（`MemoryMapLib`） |
| PCIe0 PHY | `0x01C06000` | QMP Gen3x2 PHY 寄存器 |
| DBI / ELBI / iATU | `0x40000000` / `0x40000F20` / `0x40001000` | DWC 根复合体寄存器 |
| CFG0 | `0x40100000` | ECAM/CFG0（Bus 1 Dev 0 Fn 0），`0x40000000/0x04000000` |
| EP MEM / BAR0 | `0x40300000..0x43FFFFFF` / `0x40400000` | BAR0 由 UEFI 分配 2 MiB |
| AOSS QMP | `0x0C300000` | IPCC MPROC `0x00406000`，`wlan_pdc` PDC 消息 |
| GCC | `0x00100000` | GDSC / CBCR / RCGR / BCR |
| TCSR | `0x0F204008` | PCIe0 CLKREF 请求（BIT0） |
| TLMM | `0x0F000000` 窗口，GPIO 寄存器实际 `0x0F100000 + n*0x1000` | 见下方 GPIO 表 |
| APPS RSC DRV2 | `0x16520000` | 旧版 Stage2 直接 TCS 方案已由 RPMh 取代 |
| APPS SMMU | `0x15000000/0x100000` | DSDT `MMU0`；运行时交给 Windows `qcom_smmu` |

GPIO（TLMM，实际 GPIO 寄存器基址 `0x0F100000`）：

| GPIO | 用途 | UEFI 配置 |
|---:|---|---|
| 16 | `WLAN_EN` | 输出高，16 mA，pull-up |
| 18 | `WCN_SW_CTRL` | func1 |
| 19 | `WCN_SW` | func1 |
| 102 | `PCIE0_PERST#` | Stage3 输出低保持复位；Stage8 输出高释放 |
| 103 | `PCIE0_CLKREQ#` | func1，pull-up |
| 104 | `PCIE0_WAKE#` | func0，pull-up |
| 202 | `WLAN_HOST_SOL` | func0，4 mA，pull-down |

动态 ACPI 节点（`MojitoPcieSsdt.asl` → `MojitoPcieSsdt.h`，166 B AML，
OEMID `SUNUEF`、表 ID `MOJPCI`、revision 2、checksum `0x21`）：

```asl
Device (WCN0)
{
    Name (_HID, "HMRW7861")
    Name (_UID, 0)
    Name (_CCA, 1)
    Name (_S0W, 3)
    Method (_STA, 0) { Return (0x0F) }
    Name (_CRS, ResourceTemplate ()
    {
        Memory32Fixed (ReadWrite, 0x01C00000, 0x00003000)  // PARF
        Memory32Fixed (ReadWrite, 0x40000000, 0x00001000)  // DBI
        Memory32Fixed (ReadWrite, 0x40100000, 0x00001000)  // CFG0
        Memory32Fixed (ReadWrite, 0x40400000, 0x00200000)  // BAR0
    })
}
```

`qcom_wlan` 的资源解析要求**四个窗口地址精确匹配**；acpi199 只暴露
CFG0/BAR0 两个窗口时驱动安装即失败（`CM_PROB_FAILED_INSTALL` /
`0xC0000182`）。SSDT 由 `MojitoPcieInit` 在 Stage 9 成功（link up、
端点探测到 `17cb:110e`、BAR0 已分配）后通过
`EFI_ACPI_TABLE_PROTOCOL` 动态安装。

## 3. UEFI 侧 `MojitoPcieInit` 十阶段

源码：`repro/uefi/mojitoProductPkg/Applications/ProductCore/MojitoPcieInit.c`
（`MojitoPcieInit.h` / `MojitoPcie0PhySeq.h` / `MojitoPcieSsdt.*` 同目录；
由 `woa-pcie-wcn.patch` 接入 `ProductCore.inf` 和 `PianoProductCore.c`，
在 foundation + ESP 发布之后、`PianoNvFileStart()` 之前调用；失败非致命）。

| Stage | 动作 | 关键实现/失败记录 |
|---:|---|---|
| 0 | 进入 | `Diag.Magic='HTPC'`、`Version=4` |
| 1 | AOSS QMP `wlan_pdc` | `0x0C300000` mailbox + IPCC `0x00406000`，有界轮询；`QmpErrMask` |
| 2 | Peach v2 PMIC rails | Foundation `RpmhDxe` + `CmdDbDxe` 协议（不直接写 RSC）；按 CmdDb 名查资源并 vote；`VrmErrMask`/`Stage2Dbg` |
| 3 | TLMM GPIO | 上表 GPIO；`WLAN_EN` 后等 50 ms |
| 4 | GDSC / 时钟 / TCSR | core+PHY GDSC（`GCC_PCIE_0_CFG_GDSCR`/`GCC_PCIE_0_PHY_CFG_GDSCR`）；AUX 19.2 MHz、PHY RCHNG 100 MHz、PIPE 先用 BI_TCXO(2)；`GCC_VOTE_0` 置 BIT11/12/19/20/22、`GCC_VOTE_2` 置 BIT0–6；11 个 CBCR 轮询，HWCG 位 0/2/4 仅记录不强判 fail（`CoreFailMask` 掩码 `0x7EA`） |
| 5 | 复位序列 / PARF 模式 | 写 BCR/GDSC 复位并按 300/1500/1500 µs 释放；检查 GDSC 状态位 16；`PARF_DEVICE_TYPE=4`（RC）；清 `PARF_CESTA_CONFIG` BIT0 把 CLKREQ# 路由到 SW |
| 6 | QMP Gen3x2 PHY 上电 | 按 `MojitoPcie0PhySeq.h` 写 PHY 寄存器与延时；PIPE mux 切到 PHY；轮询 `PHY+0x414` BIT6 清零（最多 50 ms） |
| 7 | PARF / iATU base / BDF→SID / DBI RC | `PARF+0x350=0x40000000`、ATU base `0x40001000`、SLV size hi `0x80000000`；`PARF_SYS_CTRL` bit20、`MHI_CLOCK_RESET_CTRL` bit4、`NO_SNOOP_OVERRIDE` bits 3/1；清 256 项 BDF→SID 表，按 CRC8 写 RC/EP 项；DBI class/rev `06040000`、单功能 Type-1、bus 0/1/1、MEM window `0x40300000..0x43FFFFFF`、prefetch 关闭、IO+MEM+BusMaster；**DBI+0x820=0x40100000、DBI+0x824=0**（DWC RC MSI target，见下） |
| 8 | PERST# 释放 + LTSSM | 输出高，20 ms 后写 `PARF_LTSSM \|= BIT8`；轮询 `PARF_LTSSM & 0x3F == 0x11`（L0）、`DBI+0x80 BIT29`（DLLLA）、`ELBI_SYS_STTS BIT10`；再等 10 ms EP latency |
| 9 | iATU / 探测 / BAR0 / SMMU | Region0 CFG0 `0x40100000..+0xFFF → 0x01000000`；Region1 MEM `0x40300000..0x43FFFFFF` 1:1；轮询 CFG0 VD 直到 `17cb:110e`；BAR0=0x40400000，CMD 置 MEM/BusMaster/INTxDisable；读 BAR0+0x08 MHI_VER；MMIO 用 `EFI_CPU_ARCH_PROTOCOL` 同步/SError guard 捕获异常；**不预配置 APPS SMMU bypass** |
| 10 | 动态 SSDT | `InstallDynamicPcieAcpi()` 安装 `WCN0`；`Diag.AcpiInstalled=1` |

### 3.1 Stage 2：RPMh/CmdDb rail 列表

Power rail 名来自 `CmdDbDxe`（SM8750 peach 配置），通过 `RpmhDxe`
`Find/Issue/Churn` vote；`Find` 对尚未 vote 的资源返回 `EFI_SUCCESS` 且
`Resource==NULL`，必须允许并首次创建资源；每次 vote 取 `MAX(old, want)`
避免降低已有电压。LDO 模式设 7（HPM），SMPS 模式保持原值：

| CmdDb 名 | 电压 (mV) | LDO HPM | 用途 |
|---|---:|---|---|
| `ldof1` | 880 | ✅ | PCIe0 PHY |
| `ldog3` | 1200 | ✅ | PCIe0 PLL |
| `ldof3` | 1800 | ✅ | Peach IO |
| `ldof2` | 1200 | ✅ | Peach IO12 |
| `smpd4` | 950 | — | Peach AON |
| `smpf5` | 876 | — | Peach DIG |
| `smpi7` | 1312 | — | Peach RFA2 |
| `smpg3` | 1860 | — | Peach RFA1 |

`Stage2Dbg` 每个 rail 占 4 bit，错误码：

| 码 | 含义 |
|---:|---|
| 0 | 成功 |
| 1 | `WcnRpmhInit()` 失败（协议缺失/版本不符/ValidDrv/Create 失败） |
| 2 | CmdDb `Address()` 失败或返回的 base 不在 `4xxxx00` 形态 |
| 3 | `Find()` 返回错误 |
| 4 | 已有 Resource 地址不符或票数链表异常 |
| 5 | `Issue()`/`Churn()` vote 失败 |

### 3.2 两个决定性修复（acpi200 → acpi201）

1. **DWC RC MSI target**：Stage 7 写
   `DBI+0x820 = 0x40100000 (CFG0 base)`、`DBI+0x824 = 0`。Windows
   `qcom_wlan` 会从根复合体读取该 MSI 接收地址并写入端点 MSI capability；
   若为 0，驱动在硬件初始化阶段拒绝设备（与 `0xC0000182` 失败同路径）。
   该值与 Linux DesignWare host `PCIE_MSI_ADDR_LO/HI` 的选择一致。
2. **SMMU 所有权留给 Windows**：acpi198/acpi199 的 UEFI 代码曾给 WLAN
   SID `0x1400`/`0x1401` 预占 APPS SMMU SMR slot（129/130），结果 Windows
   `qcom_smmu.sys` 注册 WLAN client `(SID 0x1400, mask 1)` 时检测到重复
   SMR，返回 client status 2，`qcom_wlan` worker 失败（`0xC000000D`）。
   acpi201 将 `ConfigureAppsSmmuPcieBypass()` 保留但用永不置位的
   `Diag.Flags BIT30` 门控，使函数仍被引用而运行时跳过；SMMU 配置完全
   交给 Windows `qcom_smmu`。`qcom_wlan` 驱动依赖 `qcom_smmu`，前者在
   `D0Entry` 等待设备就绪事件（最长 15 s），随后调用 WifiCx 注册
   SetDevice/Station/Band/PhyCapabilities。

### 3.3 诊断变量 `MojitoPcieDiag`

GUID `{6C3A91D4-4E8B-49A2-91F0-2D8C7B4E6A11}`，112 字节 `Version=4`
（结构见 `MojitoPcieInit.c` 的 `MOJITO_PCIE_DIAG`）。acpi201 实测值示例
（全部小端）：

| 字段 | 值 | 说明 |
|---|---:|---|
| `Magic` | `HTPC` | `0x48545043` |
| `Version` / `Stage` | 4 / 10 | 走到 Stage 10 |
| `Flags` | `0x80000000` | BIT31 = EP/BAR0/MHI_VER 读取成功 |
| `VrmErrMask` / `QmpErrMask` | 0 / 0 | 8 个 rail、QMP 均成功 |
| `CoreGdscCfg` / `PhyGdscCfg` | `0x04070000` / `0x04070000` | GDSC 状态 |
| `CbcrFailMask` | 0 | 11 个 CBCR 均未报核心失败 |
| `PhyStatus` | `0x86` | `PHY+0x414` |
| `LtssmState` | `0x111` | LTSSM L0 |
| `RcVenDev` | `0x011c17cb` | 根复合体 `17cb:011c` |
| `EpVenDev` | `0x110e17cb` | 端点 `17cb:110e` |
| `EpBar0` / `EpCmd` | `0x40400004` / `0x00100406` | BAR0 与命令寄存器 |
| `EpMhiVer` | `0xdeadbeef` | BAR0+0x08 守卫读 |
| `SmmuIdr0/1` | 0 / 0 | 未读（交给 Windows） |
| `SmmuBypassCb`/`SmmuSlot0`/`SmmuSlot1` | `0xFFFFFFFF` ×3 | 未配置 |
| `AcpiInstalled` | 1 | `WCN0` SSDT 安装成功 |

在 Windows 内读取（需 `SeSystemEnvironmentPrivilege`；PowerShell 调
`GetFirmwareEnvironmentVariableExW`，GUID 如上，先 `AdjustTokenPrivileges`
启用权限，再用 1024 字节缓冲读取并十六进制打印）。屏幕阶段日志由
`PianoProductBootLogMessage` 输出（Stage 变化时刷新）。

## 4. acpi191–acpi201 迭代与指纹

FD 均 3,145,728 B；合体 BOOT 均 100,663,296 B（stock GKI + selector +
BootShim + FD + APPv1，APP payload 26,828,864 B / `a67771de…`）。
`target1` 为请求页 target=1（UEFI 默认）的哈希；`zero` 为请求页清零
（Android 默认）的哈希。

| 版本 | FD sha256 | 合体 BOOT target1 / zero sha256 | 结果 |
|---|---|---|---|
| acpi191 | `37f9d688371cc1fc7686e8fd95170f53d9ced1a1a05cc3b6b52ee654fe3cc732` | `741817233d94494566dd901308482faff92b2c8da379d15c9ca80d48f44522e9` / `c0f2673ad82bb3973c558622460e206edee305002a53d760eb98ef4e9069973d` | DSDT 增加 `BTHU`；nxbt 安装后 `bt-version` 成功，Baud=0x11 停在 `bt-baud` |
| acpi192 | `f3805b16dde14e1bcf9734b31272975eb92fdff8b8fdf08a00f57406e0e14993` | `6591e44b46b30402f7bf9af32f7e63b7dc1f61ce13bbda77a22e1a0a38b9fb52` / `eb7c155953d9d220f5d5a6b3bac94e78497412fcb75d1b1525e0700bdfa8fb45` | DSDT 增加 `MMU0`；独立 `MojitoPcieInitDxe` DXE 驱动早期调度卡死（未到 Windows） |
| acpi193 | `6163e8ef5f1083afe9ff5eb7eb2322c5faced76e40877d260104a8a78db62d8a` | `5d3c77ab219993fb2daf08a1f1e607ccd492e19f2f74c8f7ef371311fba7656c` / `ec8a326b164f0249245d9fbd1fd6a9ca470c79c5c84c76b3f5955e207920ccbe` | 卡死（进 CrashDump）；诊断屏停在早期阶段 |
| acpi194 | `a94a56a8af3a1888f308b3b122e0016b19a47b3dd439909f6ad3e65e2be38b71` | `55e80e7d8791404867d1fc1836d1b8a585246378edc5d0cb55747085c7ee68ce` / `7129ffa9ec3e6ad1d129551bb2283775d580d7c0dbdd930df66d1d654a935a89` | 把 PCIe 初始化移入 `ProductCore`（`MojitoPcieInit.c`）后仍卡死 |
| acpi195 | `ed0585ee23369e98434891682f244ef3351b063f2ae5a78913dc5fb4cc7588f8` | `f6c282f710895d9223ea70dd86af9cefda9dd550c4a2ec8de0e08f39f80196ff` / `e0b64d37f5936de680924cb16ce7722a7e41dc7a958bf02db0066f3af3c16c01` | 修正 PARF/BAR0 映射与 rail 名称错误；可进 Windows 看到诊断 Stage 推进 |
| acpi196 | `d22490d6a0ec6b44b0d9dbed2c795f8404b7bcc88b165d30aac22259097b431c` | `748307f2e02b218fd4e6a282263cff3a0f98e8330c4f3693cd928b2149352641` / `e4751ebfaab272e89823203b14ed70cb6c3ac8de388da36a9e0b7a62409ceab9` | 直接向 RPMh 传数字 VRM 地址；Stage2 卡死 |
| acpi197 | `b535ba6fae4247e62112260347ed52a15863837ee6e37b4bb4ec7f177631c7bb` | `be265abd2cc7cbf89add3d3bec1b2c5108a92019cc72d89d0f7e8b4e3355a3e5` / `0bfe2bb02d02b88cf417c87e8dff30c56e33937db6ff22791cc76a2f189cf396` | 改用 CmdDb 名字 + `Find`，但把未 vote 的 NULL Resource 当错误；`VrmErrMask=0xFF`、Stage8 链路失败 |
| acpi198 | `1d1b5d8a1727ff819d57ca2f8fa68bfb1f980730e952523f31debaeddf50fedc` | `ec672bc4857e2462a516894ba7f490e8e2bf233d4b03e9f4e2b8b17d9d040ff3` / `55fc4f12b2b6a32a4dfc7ef941be25f308dd4748cfe618aac572fa4a8c538e0c` | 放宽 NULL Resource 并 `MAX(old,want)`；rails/QMP 全通过、link up（L0 `0x111`、EP `17cb:110e`），但 SMMU 槽位因 `NumSmr=132 > 128` 被拒 |
| acpi199 | `54d69e5cd01c842cbae2bdd429230198e523f6a1426995dcd20b253349b578e2` | `c015af71ce3409d7b1ea26707a306dbb475ae0fd08d331b14c35a1ad8a7df164` / `1819eb34c5e02c9a68b2cfeb695333bff60cadcfa8a045b329ad2ffe58031017` | SMR 数组扩到 256、预占 129/130 槽，`AcpiInstalled=1`，Windows 出现 `ACPI\HMRW7861`；但 SSDT 仅 2 个 `_CRS` 窗口，`qcom_wlan` 安装失败 `0xC0000182` |
| acpi200 | `567342edeb63896b40c0156d24afea5c952907b62174db589e0e9d3c49b31bc6` | `585010b3062ca21e104f0b604032999b63ca4ff3d2a90004c8089e5398913f81` / `f7111e60b9eb4c6f5509252f7113eb8fc0eda1271ff160b590d254b471cfdc50` | SSDT 扩为四窗口（PARF/DBI/CFG0/BAR0）；`qcom_smmu`/`qcom_wlan` 安装成功，但 `qcom_wlan` 启动失败 `CM_PROB_FAILED_START`（约 15 s 后 `0xC000009E`） |
| **acpi201** | `dbfc3dd1fdbefc56943bcf091fcd34f66d277b61aacedaea1a51f52a735451c3` | `26a2205240bdaf794a003b8e4112b6ca9c9f16c9cd99651710745520d1ea05d2` / `7e9cf1d7ae563943014e4793be0175a792d583627bbccd4a2e12301ee487cbd1` | 写 DBI MSI target + 跳过 UEFI SMMU 预配置：Wi‑Fi 与蓝牙全部可用 |

acpi201 写入 `boot_a` 前备份为作者机
`private/analysis/before_acpi201_boot_a.img`（即 acpi200 target1）；
acpi201 设备 `boot_a` 写后回读哈希一致。本阶段结束时设备 `boot_a` 为 acpi201
target1（seq 请求页见上表；`target=1` 默认进 UEFI/Windows）。

## 5. 复现：UEFI 产品固件

前置与公共构建步骤见 [`../README.md`](../README.md)。从干净 pinned 树：

1. 完成 SunUEFI/SimpleInit/UEFI 基础构建到 `mojito_product_prepare.py`
   （含 `woa-simpleinit-prepare-boot.patch` 与 SimpleInit 重建）。
2. 生成产品包后叠加本仓库快照（**生成脚本会 rmtree 产品目录，必须
   在其后复制**）：

   ```bash
   SUN=/path/to/Project-SunUEFI
   MU=$SUN/upstream/Mu-Silicium
   KIT=/path/to/TB522FU-UEFI
   P=$MU/Platforms/Xiaomi/mojitoProductPkg

   cp -a "$KIT/repro/uefi/mojitoProductPkg/." "$P/"
   # 含 AcpiTables、Applications/AcpiProbe、Applications/ProductCore/MojitoPcie*、
   # Drivers/EbsMarkerDxe
   (cd "$P" && patch -p1 < "$KIT/repro/uefi/product-bringup.patch")
   cd "$MU"
   for p in woa-diagnostics-product woa-ufs-smmu-identity woa-touch-ebs-release \
            woa-usb-ufn-handoff woa-pcie-wcn woa-diagnostics-outside \
            mu-secureboot-multi-fs woa-partitiond-bit1-expose; do
     patch -p1 < "$KIT/repro/uefi/patches/$p.patch"
   done
   export PATH=$SUN/build/host-tools/usr/bin:$SUN/.venv/bin:$PATH
   cd "$P" && $SUN/.venv/bin/python DeviceBuild.py build
   # FD: $MU/Build/mojitoProductPkg/DEBUG_CLANGPDB/FV/SILICIUM_UEFI.fd (3,145,728 B)
   ```

   说明：`mojito_product_prepare.py` 已生成 `MemoryMapLib` 的
   `UFS_HCI`/`PCIE_0_WRAPPER`/`PCIE_0_ECAM_MEM` 行和
   `PianoProductExitLibNull`；`woa-diagnostics-product.patch` 在
   `product-bringup.patch` 之后应用，补充 `EnableACPIFallback=1`、ACPI
   表模块与 `AcpiProbe`/`EbsMarkerDxe`、`LLCC_LPI` 映射。该补丁已按
   “干净生成 tree + product-bringup”基线重新生成并验证 `patch -p1`
   无 fuzz 通过。`mojitoProductPkg` 的 `PianoProductExitLibNull`、
   `AcpiProbe` 与 `AcpiTables` 集成是 acpi175+ 复现所必需，此前 README
   漏列；本次审计已补齐。
3. 合体 BOOT + 请求页 + EDL 刷写（`boot_a` 在 LUN4；先备份）：

   ```bash
   cd "$YARP"
   python3 tools/mojito_boot_combined.py \
     --fd "$MU/Build/mojitoProductPkg/DEBUG_CLANGPDB/FV/SILICIUM_UEFI.fd" \
     --out private/analysis/wrapped_boot_dual2_acpi201.img
   python3 - <<'PY'
   import struct
   p='private/analysis/wrapped_boot_dual2_acpi201.img'
   d=bytearray(open(p,'rb').read()); o=37556224
   d[o:o+16]=b'MOJREQ1\x00'+struct.pack('<II',1,201)
   open(p,'wb').write(d)
   PY
   # 建议先备份 boot_a:
   tools/edl.sh r boot_a /abs/path/before_acpi201_boot_a.img --lun=4
   tools/edl.sh w boot_a /abs/path/wrapped_boot_dual2_acpi201.img --lun=4
   tools/edl.sh r boot_a /tmp/verify.img --lun=4
   sha256sum /tmp/verify.img   # 应与目标镜像一致
   tools/edl.sh reset
   ```

   作者机指纹：FD `dbfc3dd1…`，target1 合体镜像 `26a22052…`，零请求页
   `7e9cf1d7…`。不同绝对路径/时间戳下重建 FD 字节可能不同（CLANGDWARF
   嵌入路径、构建时间），功能应一致；不要把作者哈希当作 bit-reproducible
   承诺。

## 6. 复现：Windows Wi‑Fi（qcom_smmu + qcom_wlan）

参考驱动包来自 Erhai/一加平板 2 Pro WOA 项目
（`zlj857857-alt/onepluspad-2pro-woa @051f87a9`，仅作参考/自备驱动包，
**二进制与证书不随本仓库分发**；也不包含在 `repro/` 中）。复现者需
自行取得合法驱动包或从自己的设备/厂商渠道准备对应 SM8750 Peach v2
驱动；步骤对文件哈希做记录以便核对。

1. **准备 Windows**：测试签名模式已开（`testsigning on` +
   `nointegritychecks on`）；Windows RTC 每次启动可能回到 2024-04-01，
   安装/验收前先把系统时间设到当前 2026 年日期（例如
   `Set-Date -Date "2026-12-17 12:00"`），否则证书有效期/驱动时间校验
   可能失败。
2. **安装参考包测试证书**：按驱动包自带说明将其 `erhai_driver_codesign.cer`、
   `erhai_test.cer` 加到 `LocalMachine\Root` 与 `TrustedPublisher`（作者机
   用维护 helper/命令行 `certutil -addstore -f Root ...` /
   `certutil -addstore -f TrustedPublisher ...`；证书文件不入仓库）。
3. **复制 Wi‑Fi 固件七件套**到已安装 Windows：
   `C:\Windows\System32\drivers\wcn7861\`。来源是本机 stock modem
   `image/peach/` 与 `image/`（不能用 Erhai 包中另一机型的固件）：

   | Windows 文件名 | 本机来源（stock modem 解包） | 大小 | sha256 |
   |---|---|---:|---|
   | `amss.bin` | `peach/amss20.bin`（完整 BHI 容器） | 6,963,264 | `270e3be72100df37ba82c18f4be7b7bfdd041ca918a25a80de077db975f0e48d` |
   | `board.bin` | `peach/bdwlan.elf` | 125,420 | `1a6dd9f0bb264f365d0efb4a01205a884eb09f363c2d3b7a1189caebf832db46` |
   | `m3.bin` | `peach/phy_ucode20.elf` | 290,816 | `abadac3b27987b14e14734af3dbe67a9bd4acbf44afc227681e338f2913eeb0c` |
   | `tmel.bin` | `tmel_peach_20.elf` | 63,780 | `bdd87062361ba7e786847ee5e762ab0e940869ad23abf43e6655028a579a3d70` |
   | `aux_ucode.bin` | `peach/aux_ucode20.elf` | 61,440 | `6bf34205685a1f995154c2359f0915446760f173b0fea7b04fe688c11eba9c65` |
   | `regdb.bin` | `peach/regdb.bin` | 24,278 | `780b55e63b1b3e200907c61bcbdf9d30618104fb696730e2996e99f3b19b2b6d` |
   | `qdss_trace_config.bin` | `peach/qdss_trace_config_v2.cfg` | 6,237 | `94251904525f36f69092db8abde1f5198bd32c8c5fa482448e7076e0e3bc0eab` |

4. **安装 `qcom_smmu`**（先于 WLAN）：
   ```bat
   pnputil /add-driver C:\path\to\pkg_smmu\qcom_smmu.inf /install
   ```
   期望绑定 `ACPI\HMRI8750\0`（`HMRI8750` 来自 DSDT `MMU0`，窗口
   `0x15000000/0x100000`，GSI `0x61`）；服务 `qcom_smmu`，`Start=0`，
   `Boot Bus Extender`，状态 Running/Boot。作者机安装为 `oem6.inf`。
5. **修正 `qcom_wlan` INF 并重签 catalog**：原始包 `qcom_wlan.inf` 的
   `[Version]` 缺少 `CatalogFile=`，Windows 会报“third-party INF does not
   contain digital signature information”。步骤：
   - 在 `qcom_wlan.inf` 的 `[Version]` 加 `CatalogFile=qcom_wlan.cat`；
   - 在 Windows 上用系统自带 `New-FileCatalog` 对包目录生成**未签名**
     catalog（`New-FileCatalog -Path <pkgdir> -CatalogFilePath
     qcom_wlan_unsigned.cat -CatalogVersion 2.0`；注意 Windows 原生 catalog
     对 PE 成员使用 Authenticode 摘要，跳过 CheckSum、security directory
     与证书表，`repro/woa/ufs-winpe/src/make_cat.py` 已补上
     `pe_digest_bytes()` 修复）；
   - 把未签名 catalog 复制回 Linux 主机，用本地测试证书重签：
     ```bash
     python3 repro/woa/wcn/src/sign_windows_cat.py \
       qcom_wlan_unsigned.cat qcom_wlan.cat /path/mjt.crt /path/mjt.key
     ```
     （脚本复用 `make_cat.py` 的 DER 辅助并保留 catalog 成员信息；需要
     Python `asn1crypto` + `cryptography`）。把签名后的 `qcom_wlan.cat`
     放回包目录（与修改后的 `qcom_wlan.inf`、`qcom_wlan.sys` 同目录）；
     作者机参考包文件哈希：`qcom_wlan.sys`
     `596cfdd21e2179e464abc3c8f4ae8c07a81171d57f1e035a34e8d29301a1924a`、
     修改后 `qcom_wlan.inf`
     `21429ae8eae51982bec7fdd04fe68d47d0191f92f555bd9dc402597d20bc1c87`。
6. **安装 `qcom_wlan`**：
   ```bat
   pnputil /add-driver C:\path\to\pkg_wlan\qcom_wlan.inf /install
   ```
   期望绑定 `ACPI\HMRW7861\0`（动态 SSDT `WCN0`），`Class=Net`，
   `qcom_wlan` 依赖 `qcom_smmu`，5 个 WifiCx/NetAdapterCx 接口，作者机
   安装为 `oem7.inf`。
7. **启用 WlanSvc/定位权限**（`netsh wlan show networks` 需要位置权限）：
   - `sc config WlanSvc start= auto` 并启动；
   - 设置
     `HKLM\SOFTWARE\Microsoft\Windows\CurrentVersion\CapabilityAccessManager\ConsentStore\location\Value=Allow`；
   - 设置 `HKLM\SYSTEM\CurrentControlSet\Services\lfsvc\Service\Configuration\Status=1`，
     启动 `lfsvc`。
8. **验证（脱敏）**：
   - `Get-PnpDevice`：`Qualcomm WCN7861 Wi-Fi Adapter`（`ACPI\HMRW7861\0`）
     OK，`Qualcomm SM8750 SMMU`（`ACPI\HMRI8750\0`）OK；
   - `Get-Service qcom_smmu,qcom_wlan`：Running；
   - `Get-NetAdapter`：主 `Wi-Fi` 接口 `Status=Up`、`Connected`（作者机
     2026-12-17 实机状态；不记录 SSID/MAC）；
   - `netsh wlan show networks mode=bssid`：作者机曾列出 5 个
     2.4/5 GHz 802.11ax 网络；用户提供密码后可关联。

**排错**：
- `qcom_wlan` 安装报签名错误 → INF 未加 `CatalogFile=` 或 catalog 仍为
  原始未覆盖 INF 的签名；按第 5 步重做（先 `Set-Date` 到 2026 年）。
- 设备管理器 `CM_PROB_FAILED_INSTALL` / `0xC0000182` → 检查动态 SSDT
  是否 4 个 `_CRS` 窗口齐全（PARF `0x01C00000/0x3000`、DBI
  `0x40000000/0x1000`、CFG0 `0x40100000/0x1000`、BAR0
  `0x40400000/0x200000`）且 `MojitoPcieDiag.Stage=10`、`AcpiInstalled=1`。
- `CM_PROB_FAILED_START` / 约 15 s 后 `0xC000009E` → 多为 DBI MSI target
  为 0（确认固件为 acpi201+）或 UEFI 仍在 SMMU 里预占了 SMR slot
  （确认 Stage 9 未调用 `ConfigureAppsSmmuPcieBypass`）。
- 找不到 Wi‑Fi 网络 → 先看 `WlanSvc` 是否运行、位置权限/`lfsvc`，再核对
  七件套固件哈希与目录名。
- 若需重新绑定驱动：`pnputil /restart-device "ACPI\HMRW7861\0"`（在测试
  签名环境中）。

## 7. 复现：Windows 蓝牙（nxbt）

源码与构建脚本在 `repro/woa/wcn/`；完整参数/构建/安装/排错见
[`repro/woa/wcn/README.md`](../../woa/wcn/README.md)。要点：

- 源码 `nxbt.c` 来自 `devnotcc/nx789j-woa @88cff07`（MIT），本仓库仅
  改动 `BtPowerCycle()` 允许初始 `0x00`；`nxbt.inf` 绑定
  `ACPI\HMRB7861` / `ACPI\VEN_HMRB&DEV_7861`，KMDF 1.33，子设备
  `MS_BTHX_BTHMINI`；
- 构建：
  ```bash
  SDK_PKG=/path/to/sdk/pkg CLANG_BIN=/path/to/clang19/bin \
  CERT=/path/to/mjt.crt KEY=/path/to/mjt.key OSSLSIGNCODE=osslsigncode \
    bash repro/woa/wcn/src/build.sh /path/to/YARP /tmp/nxbt_out
  ```
  输出 `nxbt.sys`/`nxbt.inf`/`nxbt.cat`；作者机产物哈希：`nxbt.sys`
  `61b2391e577a471cc657637a9dca912909f0b8fcc0e6d3c6f736a789d2aa369e`、
  `nxbt.inf` `296ec7f3c10c2d97953c9efc53d81fd96d7298f12bee81381dcf065b37c002a6`
  （重建时 PE 时间戳/签名时间导致 `nxbt.sys`/`nxbt.cat` 哈希变化，
  功能一致）。
- 将 stock 蓝牙固件 `brhbtfw20.device.tlv` → `brhbtfw20.tlv`、
  `brhbtnv20.bin` 复制到
  `C:\Windows\System32\drivers\wcn7861-bt\`（不要放在公开目录）；
- 安装/更新：`pnputil /add-driver <dir>\nxbt.inf /install`（若已安装
  旧版，用 `pnputil /delete-driver oemN.inf /uninstall /force` 或直接
  更新 DriverStore 后重启；作者机 `oem5.inf`）；设置注册表
  `HKLM\SYSTEM\CurrentControlSet\Services\nxbt\Parameters`：
  `Mode=3`、`FwDir=\??\C:\Windows\System32\drivers\wcn7861-bt\`、
  `Baud=0`、`BtEnCycle=1`、`StartDelayMs=3000`；确保 `bthserv` 为
  Automatic/已启动。
- 验证：`ACPI\HMRB7861\0` 状态 OK、`nxbt` Running；`Phase=transport`、
  `PatchSegs=0x413`、`NvmSegs=0x3b`、`BtBoardId=0`、
  `NvmFile=brhbtnv20.bin`、`ChildD0=1`、`EvtDelivered>0`、
  `Dropped/Overruns/Stray=0`；`Bluetooth Radio`
  （`NXBT\BTHMINI\...`）与 LE/BTHBRB/RFCOMM/PAN 子设备均 OK。

## 8. 排错：UEFI 侧

- **卡死/重启**：先看屏幕 Stage 日志与 `MojitoPcieDiag` 变量；没有
  输出时进 9008 读 rawdump（CrashDump 会落盘），或退回到 acpi201 验证
  过的 boot_a 备份。
- **Stage 2 失败**：看 `VrmErrMask` 哪一位与 `Stage2Dbg` nibble；确认
  `RpmhDxe`/`CmdDbDxe` 在 foundation 阶段已加载且 `CmdDb.Address()`
  返回 `4xxxx00`；不要直接写数字 VRM 地址（acpi196 会卡死）。
- **Stage 8 链路失败**：确认 `PhyStatus`、`LtssmState`、`EpVenDev`；
  检查 GPIO102 PERST#、PHY 序列与 `PARF_LTSSM BIT8`。`EpVenDev` 仍为
  `0xFFFFFFFF` 时先查 iATU Region0 CFG0 映射与 DBI RC bus 号（0/1/1）。
- **Stage 9 异常**：MMIO guard 会记录 `SmmuFaultStep/Esr/Far`；若在
  非 SMMU 访问上异常，检查 `MemoryMapLib` 的 PCIe 窗口（`PCIE_0_WRAPPER`
  `0x01C00000/0x100000`、`PCIE_0_ECAM_MEM` `0x40000000/0x04000000`）。
- **Windows 完全看不到 `WCN0`**：确认 `Diag.Stage=10` 且
  `AcpiInstalled=1`；SSDT 头 166 B 已核对，若重建产品需重新生成
  `MojitoPcieSsdt.h`（`iasl -tc MojitoPcieSsdt.asl`）。
- **蓝牙 `Phase=bt-baud` 卡住**：当前必须 `Baud=0`（115200 直通）；
  `0x11` 高速切换尚未调通。`Phase=bt-version-no-answer` 检查
  `BtEnCycle=1`、`BtEnCyclePhase=9`、`BtEnCycleVals=0x800000`（
  `0x00→0x80` 生效）与 `FwDir` 中 `brhbtfw20.tlv`。

## 9. 后续

> **后续进展（2026-12-17 上午）**：acpi202 增加静态 `GPU0` 并打通
> Adreno 830 GPU / 显示与 KTZ8869 背光（[`woa-acpi202-gpu-display.md`](woa-acpi202-gpu-display.md)）；
> acpi208 进一步完成 UEFI 标准 PAS/PIL ZAP 认证加载 + 动态 `GPU0` SSDT
> （[`woa-acpi208-gpu-zap.md`](woa-acpi208-gpu-zap.md)）。

- 蓝牙：调通 3 Mbps 高速波特率切换（当前 115200 workaround）、实测
  键鼠配对/输入；音频（WCD9390 + 6× AW88461 + ADSP）、GPU/显示与亮度、
  电池/充电、传感器/相机仍待做。
- Wi‑Fi：6 GHz/Wi‑Fi 7 速率、休眠/省电、漫游与吞吐未专项测试。
