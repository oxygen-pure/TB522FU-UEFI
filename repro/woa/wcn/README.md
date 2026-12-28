# Windows WCN7861 Wi‑Fi 与蓝牙（qcom_smmu/qcom_wlan + nxbt）

**状态：2026-12-17 凌晨实机验证（acpi201，Windows 11 Pro 26200）；
2026-12-22 官方 26300 cleanroom（acpi220，现网 acpi221）重装
`qcom_smmu`/`qcom_wlan`/`nxbt` 后驱动均 Running、`nxbt` `Phase=transport`；
后续 cleanroom 已配置 Wi‑Fi 连接 `ImmortalWrt`，但 `qcom_wlan` 存在间歇
掉线（2026-12-23 trace：NCSI Bad L3 → WLAN AutoConfig 恢复 → 重连失败
RSSI 255，已加 WlanSvc 抑制标志与 `MojitoWiFiWatch` 取证，长期稳定性待
验证）；蓝牙键鼠配对未验证。2026-12-25 新增开源 `qcom_wlan`
源码驱动实验，2026-12-28 Plan B cleanroom 复测升级为 26.12.19.19：
双频 RadioCap 修复已实机 2402 Mbps/802.11ax；19.10 自适应因空闲
~52 ms/700 ms 尖峰废弃，19.11 固定 1 ms 空闲 2–4 ms；19.12 busy-poll
确认轮询休眠非瓶颈；19.18 修复 WPA3‑SAE/PMF 下 ADDBA 协商（Block Ack
Policy 位误判 + action frame 8 字节 CCMP MIC 未剥离），手机 5 GHz 80 MHz
热点实测 100 MB 单流 135 Mbps (16.9 MB/s)、4 流 346.6 Mbps (43.3 MB/s)、
加载 ping 8–11 ms。2026-12-28 已随 dev 分支审计合并到 main，详见
[`qcom-wlan/README.md`](qcom-wlan/README.md)）。**
本目录保存本仓库自有的
Windows 侧源码/构建脚本；厂商固件、参考驱动包（`qcom_smmu.sys` /
`qcom_wlan.sys` 及其测试证书）**不随仓库分发**，需从自己的设备提取固件
并按合法来源准备驱动包。完整的 UEFI 侧改动、PCIe0 初始化阶段、迭代历史
与指纹见
[`../../uefi/stages/woa-acpi191-201-wcn-pcie.md`](../../uefi/stages/woa-acpi191-201-wcn-pcie.md)。

## 1. 文件

| 文件 | 说明 |
|---|---|
| `src/nxbt.c` | 改编自 `devnotcc/nx789j-woa @88cff07` 的 MIT `ui/bt/nxbt/nxbt.c`：`BtPowerCycle()` 允许 PMIC BT_EN 初始值 `0x00`（mojito 无 `nxkeys` 预拉高）并写 `0x00→0x80`；0.1.46.0 增加空闲自适应轮询/释放 timer resolution、rampatch/NVM 10 s 超时、失败后 BT_EN 整轮重试、统计写盘默认 30 s |
| `src/nxbt.inf` | KMDF 1.33 总线驱动，绑定 `ACPI\HMRB7861` / `ACPI\VEN_HMRB&DEV_7861`，子设备 `MS_BTHX_BTHMINI` |
| `src/build.sh` | 用 clang-19 + lld-link + WDK/WDF 1.33 构建 `nxbt.sys`，osslsigncode 签名，调用 `../ufs-winpe/src/make_cat.py` 生成 catalog |
| `src/sign_windows_cat.py` | 重签 Windows `New-FileCatalog` 生成的未签名 catalog（用于修改过的 `qcom_wlan.inf`） |
| `scripts/wifi_watch.ps1` | `MojitoWiFiWatch` 取证脚本：每 5 s 观察 `WLAN` 状态，掉线后保存 WLAN/NDIS 事件、WLAN report、适配器/PnP/注册表快照到 `C:\ProgramData\MojitoDiag\wifi\`（保留最近 5 次） |
| `qcom-wlan/` | AnyLaySys `woa_oneplus_ace5_pro` 的 `src/qcom-wlan` 源码快照（pinned `edf7227…`）+ 双频 RadioCap/RX 轮询/省电修复与 Linux 交叉构建脚本；详见 [`qcom-wlan/README.md`](qcom-wlan/README.md) |

不包含：
- Wi‑Fi / 蓝牙芯片固件（来自本机 stock modem/bluetooth 分区，见下表）；
- Erhai/一加平板 2 Pro WOA 参考包中的 `qcom_smmu.sys`、`qcom_wlan.sys`、
  INF、catalog 与测试证书（参考项目
  `zlj857857-alt/onepluspad-2pro-woa @051f87a9`，仅说明兼容性，不复制
  其二进制；是否可使用请遵循其许可与来源）；
- 本地签名私钥/证书（`mjt.key`/`mjt.crt` 留在作者机 `private/`；复现者
  用自己的测试证书并通过 `CERT`/`KEY` 环境变量传入）。

## 1.1 cleanroom 自动化（2026-12-25）

`repro/woa/cleanroom-26300/src/install_all.ps1` 会安装 `qcom_smmu`/`qcom_wlan`/
`nxbt` 并在设备上重签 catalog；`configure_cleanroom.ps1` 完成 nxbt 参数、
WlanSvc/定位、WlanSvc 掉线抑制标志（`NoDisconnectForLimitDetection`、
`NoDisableEnableForLimitDetection`、`NoWdiRoamForLimitDetection`、
`NoWdiRoamForGatewayUnreachable`）、PCIe ASPM 关闭、无线节能最高性能，以及
`MojitoWiFiWatch` 任务安装/启动。Wi‑Fi 仍为间歇掉线状态（根因未解），这些
是缓解与取证措施，不宣称已修复。

## 2. 前置

- Windows 11 Pro 26200 ARM64 已按仓库 WOA 线安装并进入桌面；测试签名
  已开启（`testsigning on`、`nointegritychecks on`）。
- Windows RTC 每次启动可能回到 2024-04-01；安装驱动/验签前先把时间设到
  当前 2026 年日期（如 `Set-Date -Date "2026-12-17 12:00"`）。
- 构建 nxbt 需要：WDK/SDK（`SDK_PKG` 布局同
  `repro/woa/ufs-winpe/src/build_helper.sh`）、clang‑19/lld‑link（`CLANG_BIN`）、
  `osslsigncode`、本地测试证书/私钥；生成 catalog 需要 Python
  `asn1crypto` + `cryptography`。
- `repro/woa/ufs-winpe/src/make_cat.py` 已包含 PE Authenticode 摘要修复
  （跳过 CheckSum、security directory 与证书表）；旧版本会算出错误的
  成员摘要，Windows 会拒绝加载驱动。

## 3. Wi‑Fi：qcom_smmu + qcom_wlan

UEFI acpi201 负责上电 PCIe0/WCN7861、分配 BAR0 并通过动态 SSDT 暴露
`WCN0`（`HMRW7861`，四个 `_CRS` 窗口：PARF/DBI/CFG0/BAR0）。Windows 侧
`qcom_smmu.sys` 拥有 APPS SMMU（`HMRI8750`），`qcom_wlan.sys` 依赖它并
完成设备初始化。

### 3.1 固件七件套（从本机 stock 固件提取）

复制到 `C:\Windows\System32\drivers\wcn7861\`：

| Windows 文件名 | stock 来源 | 大小 | sha256 |
|---|---|---:|---|
| `amss.bin` | `peach/amss20.bin`（完整 BHI） | 6,963,264 | `270e3be72100df37ba82c18f4be7b7bfdd041ca918a25a80de077db975f0e48d` |
| `board.bin` | `peach/bdwlan.elf` | 125,420 | `1a6dd9f0bb264f365d0efb4a01205a884eb09f363c2d3b7a1189caebf832db46` |
| `m3.bin` | `peach/phy_ucode20.elf` | 290,816 | `abadac3b27987b14e14734af3dbe67a9bd4acbf44afc227681e338f2913eeb0c` |
| `tmel.bin` | `tmel_peach_20.elf` | 63,780 | `bdd87062361ba7e786847ee5e762ab0e940869ad23abf43e6655028a579a3d70` |
| `aux_ucode.bin` | `peach/aux_ucode20.elf` | 61,440 | `6bf34205685a1f995154c2359f0915446760f173b0fea7b04fe688c11eba9c65` |
| `regdb.bin` | `peach/regdb.bin` | 24,278 | `780b55e63b1b3e200907c61bcbdf9d30618104fb696730e2996e99f3b19b2b6d` |
| `qdss_trace_config.bin` | `peach/qdss_trace_config_v2.cfg` | 6,237 | `94251904525f36f69092db8abde1f5198bd32c8c5fa482448e7076e0e3bc0eab` |

注意：至少 `amss.bin` 必须是整个 `amss20.bin` BHI 容器、`m3.bin` 必须是
Mojito 的 `phy_ucode20.elf`（不是上游 WCN7850 或其他机型的同名文件）。

### 3.2 安装步骤

1. 按参考驱动包自带说明把其测试证书（作者机用
   `erhai_driver_codesign.cer`、`erhai_test.cer`）导入
   `LocalMachine\Root` 与 `LocalMachine\TrustedPublisher`（证书不入仓）。
2. 安装 SMMU 驱动（先于 WLAN）：
   ```bat
   pnputil /add-driver C:\path\to\pkg_smmu\qcom_smmu.inf /install
   ```
   期望：`ACPI\HMRI8750\0` 绑定 `qcom_smmu`（`Start=0`、`Boot Bus Extender`、
   Running）；作者机 `oem6.inf`。
3. 处理 `qcom_wlan` INF/catalog：
   - 原始 `qcom_wlan.inf` 缺少 `CatalogFile=qcom_wlan.cat`，直接安装会报
     “third-party INF does not contain digital signature information”。
     在其 `[Version]` 段加一行 `CatalogFile=qcom_wlan.cat`；
   - 在 Windows 上对包含修改后 INF、`qcom_wlan.sys` 的目录执行：
     ```powershell
     New-FileCatalog -Path C:\path\to\pkg_wlan `
       -CatalogFilePath C:\path\to\pkg_wlan\qcom_wlan_unsigned.cat `
       -CatalogVersion 2.0
     ```
     （生成未签名原生 catalog，成员摘要匹配 Windows 校验规则）；
   - 将未签名 catalog 复制到 Linux 主机，用本地测试证书重签：
     ```bash
     python3 repro/woa/wcn/src/sign_windows_cat.py \
       qcom_wlan_unsigned.cat qcom_wlan.cat /path/mjt.crt /path/mjt.key
     ```
     把 `qcom_wlan.cat` 放回包目录（与修改后的 INF/驱动同目录）。
   - 作者机参考哈希：`qcom_wlan.sys`
     `596cfdd21e2179e464abc3c8f4ae8c07a81171d57f1e035a34e8d29301a1924a`，
     修改后 `qcom_wlan.inf`
     `21429ae8eae51982bec7fdd04fe68d47d0191f92f555bd9dc402597d20bc1c87`，
     签名后 `qcom_wlan.cat`
     `f075e4911902a75a54c3de4b4f1776a89788bdf9b0aa5650f4c0817122eac110`
     （catalog 含签名时间，重建不逐字节相同）。
4. 安装 WLAN 驱动：
   ```bat
   pnputil /add-driver C:\path\to\pkg_wlan\qcom_wlan.inf /install
   ```
   期望：`ACPI\HMRW7861\0` 为 `Qualcomm WCN7861 Wi‑Fi Adapter`、`Class=Net`、
   `qcom_wlan` Running、5 个 WifiCx/NetAdapterCx 接口；作者机 `oem7.inf`。
5. 启用定位权限（扫描网络需要）：
   - `sc config WlanSvc start= auto` 并启动；
   - `HKLM\SOFTWARE\Microsoft\Windows\CurrentVersion\CapabilityAccessManager\ConsentStore\location\Value=Allow`；
   - `HKLM\SYSTEM\CurrentControlSet\Services\lfsvc\Service\Configuration\Status=1`
     并启动 `lfsvc`。
6. 验证（脱敏输出）：
   ```powershell
   Get-PnpDevice | Where-Object { $_.InstanceId -match 'HMRW7861|HMRI8750' } |
     Select Status,Class,FriendlyName,InstanceId,Problem
   Get-Service qcom_smmu,qcom_wlan
   Get-NetAdapter | Where-Object { $_.InterfaceDescription -match 'WCN7861' } |
     Select Name,Status,MediaConnectionState
   netsh wlan show networks mode=bssid   # 不记录 SSID/BSSID 到公开文档
   ```
   作者机 acpi201 结果：两个设备 OK、两服务 Running、主 `Wi-Fi` 接口
   `Up/Connected`，扫描曾列出 5 个 2.4/5 GHz 802.11ax 网络。

### 3.3 排错

- 签名错误：`CatalogFile=` 未加或 catalog 未覆盖修改后的 INF；先
  `Set-Date` 到 2026 年再重建/安装。
- `CM_PROB_FAILED_INSTALL` / `0xC0000182`：动态 SSDT 缺少 PARF/DBI/CFG0/BAR0
  四个精确窗口，或 `MojitoPcieDiag` 未到 Stage 10（`AcpiInstalled=0`）。
- `CM_PROB_FAILED_START` / 约 15 s 后 `0xC000009E`：检查 DBI MSI target
  （acpi201+ 必须在 Stage 7 写 `DBI+0x820=0x40100000`、`+0x824=0`）与
  APPS SMMU 是否被 UEFI 预占（Stage 9 不得调用 SMMU bypass）。
- 扫描无结果：检查 `WlanSvc`、定位权限、`lfsvc`、七件套文件大小/哈希。
- `System` 启动顺序：`qcom_smmu` 为 Boot 服务，`qcom_wlan` 依赖它；
  安装顺序或重启后可用 `pnputil /restart-device "ACPI\HMRW7861\0"`。

### 3.4 开源 qcom_wlan 源码驱动（2026-12-25，2026-12-28 合入 main）

main/cleanroom 现有安装路径仍使用 Erhai 参考包的闭源 `qcom_wlan.sys`：
在 5 GHz ch36 160 MHz 802.11ax AP（同 AP 主机 2161 Mbps）上只枚举
802.11ac、`LinkSpeed` 173.3 Mbps、实测约 45.9 Mbps，且禁止换用其 WCN
固件。[`qcom-wlan/`](qcom-wlan/README.md) 为新增开源驱动：从 AnyLaySys
`woa_oneplus_ace5_pro` `src/qcom-wlan` 交叉构建的 26.12.19.19 驱动，已完成：

- 修正 `WcnRadioCaps()` 选择双频 `Bands=3` 条目，实机链路
  `Up 2.4 Gbps / 802.11ax / 5 GHz ch36 / 160 MHz / WPA3 H2E`；
- 关闭 TWT 并下发 WMI 省电关闭命令；
- 确认 WCN0 SSDT 没有中断资源导致 `qcom_wlan` ISR/DPC 从不触发、只能
  100 ms 轮询；19.9 把轮询降到 1 ms 后网关 ping 1–4 ms（平均 17 ms，
  一次 152 ms 异常），100 MB 单流 163.6 Mbps / 4 路并发 209.2 Mbps；
  19.10 的 1 ms 活跃/50 ms 空闲自适应在 2026-12-28 cleanroom 复测中
  空闲 ping ~52 ms、重启后偶发 700 ms 尖峰/10% 丢包，下载仅 25–30 Mbps；
  19.11 改回固定 1 ms 轮询并移除 LastActivity 跟踪，cleanroom 空闲
  ping 2–4 ms、30 次 100 ms 间隔 2–7 ms；19.12 busy-poll 实验吞吐仍
  ~24 Mbps（System CPU 100%），排除轮询休眠；19.18 修复 WPA3‑SAE/PMF
  下 RX ADDBA/A‑MPDU 协商（`aggregation.c` 的 Block Ack Policy 位误判、
  `stage7.c` 未剥离受保护 action frame 尾部 8 字节 CCMP MIC），手机
  5 GHz 80 MHz 热点实测单流 135 Mbps (16.9 MB/s)、4 流 346.6 Mbps
  (43.3 MB/s)、加载 ping 8–11 ms，安装为 `oem22.inf`；
- 19.19 移除了 join 后强制 `WcnStationPower(FALSE)`，保留固件 Wi‑Fi 省电（TWT 仍未启用）；
- 该驱动保留 setup/join 期 `HKLM\SYSTEM\CurrentControlSet\Services\qcom_wlan\Diag`
  诊断写值（非周期性，不影响空闲）；后续可按需精简；更彻底方案是给 UEFI
  动态 WCN0 SSDT 添加 `GIC_SPI 141`（pcie0 msi0）中断资源并去掉轮询，需要重刷 UEFI。

## 4. 蓝牙：nxbt

### 4.1 固件

放入 `C:\Windows\System32\drivers\wcn7861-bt\`：
- `brhbtfw20.tlv` ← stock `brhbtfw20.device.tlv`，253,428 B，
  sha256 `1d55257cab6b5002463f9271f2d7285b67b22473d78503ab3805559c6b823334`；
- `brhbtnv20.bin` ← stock NVM，14,139 B，sha256
  `34450975983f8a26a32ab067489e3f7bcdd55378ce322271921918491a42b284`。

不要复制/公开 `address.bin` 或设备蓝牙地址；`nxbt` 不读 `address.bin`，地址
在运行时从芯片/NVM 读取。

### 4.2 构建与签名

```bash
SDK_PKG=/path/to/sdk/pkg \
CLANG_BIN=/path/to/clang-19/bin \
CERT=/path/to/mjt.crt KEY=/path/to/mjt.key \
OSSLSIGNCODE=osslsigncode \
  bash repro/woa/wcn/src/build.sh /path/to/YARP /tmp/nxbt_out
```

产物在 `/tmp/nxbt_out/package/`：`nxbt.sys`、`nxbt.inf`、`nxbt.cat`
（`build.sh` 会打印哈希）。作者机 0.1.46.0 实测：`nxbt.sys` 65,552 B，
sha256 `a962297995f1a460bcee03700bbfe977361d7ef255a9094d9239fa74f2629a9e`、
`nxbt.inf`
`eee02469fa4479f12d6be4f94517be279d306d0520eb6e83cfd3cfa9d6aa656f`；
同源码重建时 PE 时间戳/签名时间变化会导致 `nxbt.sys`/`nxbt.cat` 哈希不同，
不要求逐字节一致（旧 0.1.41 作者机 `nxbt.sys` 64,528 B
`61b2391e…` 仅作历史对照）。`build.sh` 使用的编译/签名参数固定，`/include:NxRelocAnchor`
保留重定位锚点，`/include:_load_config_used` 提供 ARM64 内核要求的
load config 目录（链接库提供），入口 `FxDriverEntry`。

### 4.3 安装与配置

1. 复制 `nxbt.inf`/`nxbt.sys`/`nxbt.cat` 与两个固件文件到目标 Windows
   （临时目录或 `C:\Windows\System32\drivers\wcn7861-bt\`）。测试证书已
   导入 Root/TrustedPublisher；`Set-Date` 到 2026 年。
2. 安装/更新：
   ```bat
   pnputil /add-driver C:\path\to\nxbt.inf /install
   ```
   作者机 0.1.46.0 为 `oem29.inf`（旧版测试包已删除；0.1.41 历史为
   `oem5.inf`）。`pnputil /add-driver ... /install` 可直接在线更新并重启
   `ACPI\HMRB7861\0`，不影响 MojitoLink；也可仅 Stage 后重启。
3. 设置注册表 `HKLM\SYSTEM\CurrentControlSet\Services\nxbt\Parameters`：
   - `Mode` = `3`（完整蓝牙）
   - `FwDir` = `\??\C:\Windows\System32\drivers\wcn7861-bt\`
   - `BtEnCycle` = `1`（mojito 无 `nxkeys`，由 nxbt 写 BT_EN `0x00→0x80`）
   - `StartDelayMs` = `3000`
   - `Baud` = `0`（**必须**：跳过失败的高速波特率切换，保持 115200）
4. 确认 `bthserv` 为 Automatic 并启动（作者机还运行 `BTAGService`、
   `BthAvctpSvc`）。

### 4.4 验证

```powershell
Get-PnpDevice | Where-Object { $_.InstanceId -match 'HMRB7861|NXBT|BTH' } |
  Select Status,Class,FriendlyName,InstanceId,Problem
Get-Service nxbt,bthserv,BTAGService,BthAvctpSvc
Get-ItemProperty HKLM:\SYSTEM\CurrentControlSet\Services\nxbt\Parameters |
  Select Mode,FwDir,Baud,BtEnCycle,StartDelayMs,Phase,PatchSegs,NvmSegs,BtBoardId,NvmFile,ChildD0,Writes,Reads,EvtDelivered,Dropped,Overruns,Stray
```

作者机 acpi201 结果（2026-12-17）：
- `ACPI\HMRB7861\0` = `Mojito WCN7861 Bluetooth UART bus`，状态 OK，`nxbt`
  Running；
- `Phase=transport`、`PatchSegs=0x413`、`NvmSegs=0x3b`、`BtBoardId=0`、
  `NvmFile=brhbtnv20.bin`、`ChildD0=1`、`Writes`/`Reads`/`EvtDelivered`
  随流量增长（初始验收值 `0x33`/`0x36`/`0x33`）、`Dropped/Overruns/Stray=0`；
- Windows 设备树出现 `Bluetooth Radio`（`NXBT\BTHMINI\...`）、
  `Microsoft Bluetooth Enumerator`、`Microsoft Bluetooth LE Enumerator`、
  BTHBRB/RFCOMM/PAN，全部状态 OK；`bthserv`/`BTAGService`/`BthAvctpSvc`
  运行中。

**0.1.46.0 省电与稳定性修复（2026-12-28，cleanroom 26300 / acpi221 实测）**：
- **启动重试**：`Baud=0`（115200）下 rampatch 下载约需 22 s，控制器偶尔在
  中后段（`DnldTxFailSeg` 0x3bc–0x3c7 附近）或最后一段 CC 处超时，造成
  间歇性 `bt-rampatch-failed`。0.1.46.0 把 `Download()` 的发送/等待 CC
  超时提高到 10 s，并在 `BtSetup()` 失败后 `BtPowerCycle()` + `UartInit()`
  整轮重试最多 3 次（`SetupAttempts`/`SetupRetry`）。实测在线更新后的首次
  尝试失败可自动在第 2 次成功（`SetupAttempts=2`、`Phase=transport`），
  冷启动一次成功（`SetupAttempts=1`）。
- **空闲省电**：setup 阶段保留 1 ms timer resolution；进入 transport 后，
  无 HCI I/O 持续 `FastHoldTicks`（默认 200）就把轮询降到 `IdlePollMs`
  （默认 10 ms）并 `ExSetTimerResolution(0, FALSE)` 释放请求，有读写/收包
  时立刻恢复到 1 ms。实测空闲 `TimerOn=0/PollFast=0/WStep=4`，统计 tick
  约 81/s（原 1 ms 轮询约 1000/s）；`StatTimer` 默认写盘间隔由 2 s 延长到
  `StatMs=30000`。
- **Timer resolution 说明**：本机系统空闲时仍报告 `cur=5000`（0.5 ms），
  把 nxbt `Mode=0` 重启（完全不请求 timer）后仍为 5000，且 `powercfg
  /energy` 仍有 1 个 5000 请求；`qcom_gpu.sys` 导入
  `ExSetTimerResolution`，说明另有核心/显示驱动请求 0.5 ms，nxbt 的释放
  不是系统 0.5 ms 警告的唯一来源，未改动 `qcom_gpu`。
- **部署**：`qcom_wlan`/`mojito_batt` 等其它驱动保持不变；旧 nxbt 测试包
  oem5/23/24/25/28 已从设备 DriverStore 删除，仅保留当前 `oem29.inf`。

**未验证/限制**：尚未实测蓝牙键鼠配对与输入；`Baud=0x11` 高速波特率切换
仍未完成。2026-12-28 晚实验：`Baud=0x11` + `BaudVerify=0` + 默认 Peri
0x31 路径能切到 3.2M 且 rampatch 下载成功（`PatchSegs=1043`，`BaudVia=2`），
但 NVM 第一段等待 CC 超时（`Phase=bt-nvm-failed`、`DnldFailSeg=0`）；
921600 同样在 NVM 第一段失败；`BaudPeri=0`（HCI `0xFC48`）在 3.2M 无响应
（`bt-baud-no-answer`）；关闭 PeriArb/PeriWake 后 rampatch 末段失败
（`bt-rampatch-failed`，`DnldFailSeg=1042`）。当前以 `Baud=0`（115200）
工作正常（rampatch 约 22 s，启动重试可覆盖偶发失败），测试参数已恢复
`Baud=0`，后续重启后恢复。详见 [`docs/交接-2026-12-28-woa.md`](../../../docs/交接-2026-12-28-woa.md)。

### 4.5 排错

- `Phase=bt-version-no-answer`、无字节：检查 `FwDir`/固件文件名、`Baud=0`、
  `BtEnCycle=1`；看 `BtEnCyclePhase`/`BtEnCycleBefore`/`BtEnCycleVals`：
  期望 `BtEnCyclePhase=9`、`v0|v1<<8|v2<<16 = 0x800000`（BT_EN 成功拉高）。
- `Phase=bt-baud` / `bt-baud-no-answer`：将 `Baud` 设为 `0` 并重启设备；
  这是当前已知问题。
- `Phase=bt-rampatch-failed`：0.1.46.0 会自动重试 3 次；看 `SetupAttempts`、
  `SetupRetry`、`TxTimeouts`、`DnldTxFailSeg`/`DnldFailSeg`、`TxStuck*`。
  若 3 次均失败，重启设备（不要反复手动改 `Baud`）；启动后确认
  `Phase=transport`、`SetupAttempts<=3`。
- `CM_PROB_FAILED_START`/`Code 10`：检查测试签名、证书时间、`nxbt.cat`
  与 INF 是否匹配；`pnputil /enum-drivers` 对照原 INF 名与 oemN。
- 没有 `Bluetooth Radio`：确认 `nxbt` 已创建 `MS_BTHX_BTHMINI` 子设备
  （`ChildD0=1`）、`bthserv` 自动启动；必要时 `pnputil /restart-device
  "ACPI\HMRB7861\0"`。
- 不要安装 Erhai `qcom_bt.sys`：本机测试会在登录界面卡死，且已从
  Windows 卸载；请使用本目录的 `nxbt`。

## 5. 指纹（源码/脚本）

| 文件 | sha256 |
|---|---|
| `src/nxbt.c` (0.1.46.0) | `ca53cc3af478e2340b0b1a79e7202493edfa8d758306c23c6611aadec6c647ed` |
| `src/nxbt.inf` (0.1.46.0) | `eee02469fa4479f12d6be4f94517be279d306d0520eb6e83cfd3cfa9d6aa656f` |
| `src/build.sh` | `9f9b4632c75163ad6e5dcb4008476554c2a229aa6c086f9364b11bbb1648e156` |
| `src/sign_windows_cat.py` | `6f278867a95597220ab7b115e3f155606a30c3c87622b39786e3c55fdd80aec1` |
| 作者机 `nxbt.sys` 0.1.46.0（65,552 B） | `a962297995f1a460bcee03700bbfe977361d7ef255a9094d9239fa74f2629a9e` |
| 作者机 `nxbt.cat`（设备 New-FileCatalog 重建） | 哈希随签名/时间变化，以构建输出为准 |

## 6. 参考与许可

- `nxbt.c` 改编自 MIT 许可的
  [`devnotcc/nx789j-woa`](https://github.com/devnotcc/nx789j-woa) `@88cff07`
  的 `ui/bt/nxbt/nxbt.c`（文件头保留版权/许可说明；本仓库改动仅在
  `BtPowerCycle` 一处）。
- PCIe0/WCN7861 的 UEFI 寄存器序列与硬件事实参考自 SM8750 厂商 DT/
  内核模块及公开参考项目（Project-SunUEFI、haotian 资料等）；未复制
  第三方驱动源码。
- Erhai/一加平板 2 Pro WOA 项目（`zlj857857-alt/onepluspad-2pro-woa
  @051f87a9`）仅作为驱动兼容性与测试证书来源说明；其二进制/证书/固件
  不随本仓库分发。
