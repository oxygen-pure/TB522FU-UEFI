# Windows WCN7861 Wi‑Fi 与蓝牙（qcom_smmu/qcom_wlan + nxbt）

**状态：2026-12-17 凌晨实机验证（acpi201，Windows 11 Pro 26200）；
2026-12-22 官方 26300 cleanroom（acpi220，现网 acpi221）重装
`qcom_smmu`/`qcom_wlan`/`nxbt` 后驱动均 Running、`nxbt` `Phase=transport`；
后续 cleanroom 已配置 Wi‑Fi 连接 主路由，但 `qcom_wlan` 存在间歇
掉线（2026-12-23 trace：NCSI Bad L3 → WLAN AutoConfig 恢复 → 重连失败
RSSI 255，已加 WlanSvc 抑制标志与 `MojitoWiFiWatch` 取证，长期稳定性待
验证）；蓝牙键鼠配对未验证。2026-12-25 新增开源 `qcom_wlan`
源码驱动实验，2026-12-28 Plan B cleanroom 复测升级为 26.12.19.24：
双频 RadioCap 修复已实机 2402 Mbps/802.11ax；19.10 自适应因空闲
~52 ms/700 ms 尖峰废弃，19.11 固定 1 ms 空闲 2–4 ms；19.12 busy-poll
确认轮询休眠非瓶颈；19.18 修复 WPA3‑SAE/PMF 下 ADDBA 协商（Block Ack
Policy 位误判 + action frame 8 字节 CCMP MIC 未剥离），手机 5 GHz 80 MHz
热点实测 100 MB 单流 135 Mbps (16.9 MB/s)、4 流 346.6 Mbps (43.3 MB/s)、
加载 ping 8–11 ms。2026-12-28 晚 19.24 进一步修复主路由 160 MHz 802.11ax
的 **ADDBA Extension element（EID 159）** 被 `N!=9` 丢弃导致 `BaActive=0`
的问题（同时按 Linux ath12k 修正 HE160 中心频率与 `LDPC_RX_ENABLED`），
主路由 160 MHz 下 `BaActiveTid=3/Window=256`，清华镜像下载 ~30 MB/s
（与主机同位置 29.8 MB/s 一致）、上传 23.6 MB/s。**2026-12-31 定位并修复长时间下载间歇掉线根因（26.12.19.29）**：`REO2SW0`（ring 0）异常目的环从未被消费，127/128 项填满后固件 RX 数据面停摆；现由 `DrxExcept` 消费 ring 0、回收异常 LINK_DESC 的 MSDU 缓冲并通过 WBM ring 121 归还 link descriptor；19.27 连续 30 MB/s 下载已验证到 **68.3 GB** 不再掉线。**2027-01-01 19.30–19.34 修复在线更新/停止旧驱动卡死**：`WcnStopWorker(3 s)` 超时进入 `StopAbandoned` 跳过 Stage8/MHI/TDLS 与 ReleaseHardware 清理，worker 持 WDF 设备引用，CE/MHI/DP/Stage 服务循环 `Stop` 早退；19.32 增加 `RelStage/St7Stage/DpStage/S8Cln/PrepStage/D0EntStage` Diag 标记；19.32→19.33→19.34 在线 `/install` 与多轮 `restart-device` 均 `RC=0`、WLAN 自动重连 `Up 2.4 Gbps`。**2027-01-01 深夜 19.35–19.37 配合 acpi229 接入 WCN0 ACPI 中断（GSIV 173）**：WDF `IntVector=2048`、`UseInterrupt=1`，ISR/DPC 唤醒 worker（未关联 10 ms watchdog / 已授权 1000 ms 兜底，不再 1 ms 轮询）；当前 `oem89.inf`，WLAN Up 2.4 Gbps、网关 ping 1–3 ms。详见
[`qcom-wlan/README.md`](qcom-wlan/README.md) 与 [`docs/WOA-qcom_wlan-更新说明.md`](../../../docs/WOA-qcom_wlan-更新说明.md)。2026-12-28 晚蓝牙高速打通（`nxbt` 0.1.62 完整移植 WCN7861 Peripheral 初始化与
8 Mbaud 运行、0ms pacing、500ms 启动延时）；**2026-12-30 更新 `nxbt` 0.2.1**：
增加手写笔 `PenShim`（注册表 `PenShim=1` + 私有地址 `PenLo/PenHi`），
Lenovo Tab Pen Pro 2 已配对为 HID mouse+consumer+电量；`PhaseMs≈3.3–3.6 s`、
`Bluetooth Radio`/BTH 服务正常，**其他键鼠/耳机配对仍未实测**。
本目录保存本仓库自有的
Windows 侧源码/构建脚本；厂商固件、参考驱动包（`qcom_smmu.sys` /
`qcom_wlan.sys` 及其测试证书）**不随仓库分发**，需从自己的设备提取固件
并按合法来源准备驱动包。完整的 UEFI 侧改动、PCIe0 初始化阶段、迭代历史
与指纹见
[`../../uefi/stages/woa-acpi191-201-wcn-pcie.md`](../../uefi/stages/woa-acpi191-201-wcn-pcie.md)。

## 1. 文件

| 文件 | 说明 |
|---|---|
| `src/nxbt.c` | 改编自 `devnotcc/nx789j-woa @88cff07` 的 MIT `ui/bt/nxbt/nxbt.c`：`BtPowerCycle()` 允许 PMIC BT_EN 初始值 `0x00` 并写 `0x00→0x80`；0.1.46.0 增加空闲自适应轮询/释放 timer resolution、rampatch/NVM 超时、失败后 BT_EN 整轮重试、统计写盘默认 30 s；0.1.62 完整移植 WCN7861 Peripheral 初始化、8 Mbaud 无 pacing rampatch/NVM、GENI RX 保持不重启、HCI IBS `0xFD→0xFC` 应答、默认 `Baud=0x15`/`StartDelayMs=500`；**0.2.1 增加手写笔 BLE `PenShim`（见 §4.6）** |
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
`MojitoWiFiWatch` 任务安装/启动。Wi‑Fi 间歇掉线根因已定位为
`qcom_wlan` 未消费 `REO2SW0` 异常环（见 [`qcom-wlan/README.md`](qcom-wlan/README.md)
与 2026-12-31 版本记录），19.29 已修复；19.34 另有界停止修复；19.37 为当前基线（含 ACPI 中断事件驱动）；
这些 WlanSvc 标志与 `MojitoWiFiWatch`
仍作为旧版驱动/NCSI 路径的独立缓解与取证措施保留。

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
4. 安装 WLAN 驱动：cleanroom Stage/离线首启绑定仍是首选；19.34 起已支持
   运行中在线 `/install`（有界 Stop 修复，独立 SYSTEM 任务，实测 `RC=0`）；
   旧版（<19.34）在线执行会卡停旧驱动，禁止使用。见
   [`docs/WOA-qcom_wlan-更新说明.md`](../../../docs/WOA-qcom_wlan-更新说明.md)）：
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

**当前标准 cleanroom 已默认使用本目录开源驱动（26.12.19.37，设备当前 `oem89.inf`；`oemNN` 随安装顺序变化）**；
以下 Erhai 闭源包仅作早期对照：在 5 GHz ch36 160 MHz 802.11ax AP（同 AP 主机
2161 Mbps）上它只枚举 802.11ac、`LinkSpeed` 173.3 Mbps、实测约 45.9 Mbps，
且禁止换用其 WCN 固件。[`qcom-wlan/`](qcom-wlan/README.md) 为开源驱动：从 AnyLaySys
`woa_oneplus_ace5_pro` `src/qcom-wlan` 交叉构建的开源驱动（当前 26.12.19.37），已完成：

- 修正 `WcnRadioCaps()` 选择双频 `Bands=3` 条目，实机链路
  `Up 2.4 Gbps / 802.11ax / 5 GHz ch36 / 160 MHz / WPA3 H2E`；
- 关闭 TWT（19.19 起不再强制下发关省电命令，保留固件 Wi‑Fi 省电）；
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
- 19.24 修复主路由 HE AP 的 ADDBA Extension element（EID 159）解析/响应
  （`aggregation.c`，HE 链路回带 12 字节响应），并修正 HE160
  `band_center_freq1/2` 与 `WMI_VDEV_START_LDPC_RX_ENABLED`；
  主路由 160 MHz 实测下载 ~30 MB/s、上传 23.6 MB/s，`oem25.inf`；
- 该驱动保留 setup/join 期 `HKLM\SYSTEM\CurrentControlSet\Services\qcom_wlan\Diag`
  诊断写值（非周期性，不影响空闲）；后续可按需精简。**2027-01-01 深夜
  `acpi229` 已给动态 WCN0 SSDT 添加 `GIC_SPI 141`（pcie0 msi0 → GSIV 173）
  中断资源，`qcom_wlan 26.12.19.37` 已切到 ISR/DPC 唤醒（未关联 10 ms /
  已授权 1000 ms 兜底，不再连续 1 ms 轮询）；19.35/19.36 的过渡测试见
  `qcom-wlan/README.md` 与 `../../uefi/stages/woa-acpi229-wlan-irq.md`。**

## 4. 蓝牙：nxbt

### 4.1 固件

放入 `C:\Windows\System32\drivers\wcn7861-bt\`（全部来自本机 stock 固件，
固件二进制不随仓库分发）：
- `brhbtfw20.tlv` ← stock `brhbtfw20.device.tlv`，253,428 B，
  sha256 `1d55257cab6b5002463f9271f2d7285b67b22473d78503ab3805559c6b823334`；
- `brhbtnv20.bin` ← stock NVM，14,139 B，sha256
  `34450975983f8a26a32ab067489e3f7bcdd55378ce322271921918491a42b284`；
- `brhperifw20.tlv` ← stock Peripheral 固件，20,724 B，sha256
  `a17b3a674df2c2536cd71fb6a3fabf230612d42dd8cc33d851bb0eb27632abb4`；
- `brhperinv20.bin` ← stock Peripheral NVM，741 B，sha256
  `d962f191b175e3daba56497ff1a3be436b1db336cef444717441be259093caa2`；
- `tmel_peach_20.elf` ← stock non-HLOS TME 固件，63,780 B，sha256
  `bdd87062361ba7e786847ee5e762ab0e940869ad23abf43e6655028a579a3d70`。

后三个文件是 8 Mbaud Peripheral 初始化必需（`cleanroom-26300/src/stage_external.sh
--bt-fw` 会递归查找并复制这 5 个文件）。不要复制/公开 `address.bin` 或设备
蓝牙地址；`nxbt` 不读 `address.bin`，地址在运行时从芯片/NVM 读取。

### 4.2 构建与签名

```bash
SDK_PKG=/path/to/sdk/pkg \
CLANG_BIN=/path/to/clang-19/bin \
CERT=/path/to/mjt.crt KEY=/path/to/mjt.key \
OSSLSIGNCODE=osslsigncode \
  bash repro/woa/wcn/src/build.sh /path/to/YARP /tmp/nxbt_out
```

产物在 `/tmp/nxbt_out/package/`：`nxbt.sys`、`nxbt.inf`、`nxbt.cat`
（`build.sh` 会打印哈希）。**当前源码为 0.2.1（`DriverVer 12/30/2026,0.2.1.0`）；
下段 0.1.62 为历史验证记录，0.2.1 指纹见 §5。** 作者机 0.1.62 实测：`nxbt.sys` 83,984 B，
sha256 `2d3b7edc503b4e2f0be43902522c94c5450d14e312a985055155933cff228dbf`、
`nxbt.inf` sha256
`9571b43793dca44de924a7f171d04f933ba37868dc1a4c200f7c0ae1570bb58d`；
同源码重建时 PE 时间戳/签名时间变化会导致 `nxbt.sys`/`nxbt.cat` 哈希不同。
`build.sh` 使用的编译/签名参数固定，`/include:NxRelocAnchor` 保留重定位锚点，
`/include:_load_config_used` 提供 ARM64 内核要求的 load config 目录（链接库
提供），入口 `FxDriverEntry`。若目标机 `pnputil` 报“文件哈希值不在指定目录
文件中”，在设备上按 cleanroom 流程用 `New-FileCatalog -CatalogVersion 2.0`
重新生成 catalog 并用本地测试证书 `Set-AuthenticodeSignature` 签名后再安装
（`install_all.ps1` 已自动执行）。

### 4.3 安装与配置

1. 复制 `nxbt.inf`/`nxbt.sys` 与 4.1 的 5 个固件文件到目标 Windows；测试
   证书已导入 Root/TrustedPublisher；`Set-Date` 到 2026 年。若需要重签
   catalog，按 cleanroom 流程在设备上生成并签名 `nxbt.cat`。
2. 安装/更新：
   ```bat
   pnputil /add-driver C:\path\to\nxbt.inf /install
   ```
   0.1.62 在作者机为 `oem40.inf`（旧测试包已删除）；当前源码是 0.2.1
   （`DriverVer 12/30/2026,0.2.1.0`，本机 oem 编号以实际 PnP 为准）。
   `pnputil /add-driver ... /install` 可直接在线更新并重启
   `ACPI\HMRB7861\0`，不影响 MojitoLink；也可仅 Stage 后重启。
3. 设置注册表 `HKLM\SYSTEM\CurrentControlSet\Services\nxbt\Parameters`：
   - `Mode` = `3`（完整蓝牙）
   - `FwDir` = `\??\C:\Windows\System32\drivers\wcn7861-bt\`
   - `BtEnCycle` = `1`（mojito 无 `nxkeys`，由 nxbt 写 BT_EN `0x00→0x80`）
   - `StartDelayMs` = `500`（源码默认也是 500）
   - `Baud` = `0x15`（8 Mbaud；源码默认也是 0x15）
   - `BaudPeri` = `1`、`PeriFull` = `1`（默认即开）
   - `SegGapUs` = `0`（完整 Peripheral 初始化后不需要 rampatch 段间 pacing）
   - 手写笔可选：`PenShim=1`、`PenLo`/`PenHi`（或 `PenAddr` 6 字节；地址是
     私有数据，不写进仓库）。未配对/不需要手写笔时留空或 `0`；`PenShim=1`
     期间其他 BLE 外设不可被 Windows 发现（传统蓝牙不受影响）。
   - 不要设置 0.1.46 时代的失败测试参数（`BaudVerify`、`BaudPeri=0`、
     `NvmDelayMs`、`DnldWaitMs`、`PeriArb/PeriWake/PeriActivate` 等）。
4. 确认 `bthserv` 为 Automatic 并启动（作者机还运行 `BTAGService`、
   `BthAvctpSvc`）。

### 4.4 验证

```powershell
Get-PnpDevice | Where-Object { $_.InstanceId -match 'HMRB7861|NXBT|BTH' } |
  Select Status,Class,FriendlyName,InstanceId,Problem
Get-Service nxbt,bthserv,BTAGService,BthAvctpSvc
Get-ItemProperty HKLM:\SYSTEM\CurrentControlSet\Services\nxbt\Parameters |
  Select Mode,FwDir,Baud,BaudActive,BtEnCycle,StartDelayMs,Phase,PhaseMs,PatchSegs,NvmSegs,ChildD0,Writes,Reads,EvtDelivered,Dropped,Overruns,Stray
```

作者机 2026-12-28 实测（cleanroom 26300 / acpi221，Plan B；0.1.62 历史记录；
2026-12-30 已升级 0.2.1 + 手写笔配对，见 §4.6）：
- `ACPI\HMRB7861\0` = `Mojito WCN7861 Bluetooth UART bus`，状态 OK，`nxbt`
  Running，`Version=0x1003E`（0.1.62）、`oem40.inf`；
- `Phase=transport`、`BaudActive=8000000`、`PatchSegs=1043`（0x413）、
  `NvmSegs=59`（0x3b）、`SetupAttempts=1`、`ChildD0=1`、`Writes`/`Reads`/
  `EvtDelivered` 持续增长，`Overruns=0`；
- **启动耗时**：`PhaseMs≈3.3–3.6 s`（含 500ms 启动延时）；同一配置冷启动
  实测 `3610 ms`；此前 115200 路径 rampatch 约 22 s（且偶发重试到 60–90 s）；
- Windows 设备树出现 `Bluetooth Radio`（`NXBT\BTHMINI\...`）、
  `Microsoft Bluetooth Enumerator`、`Microsoft Bluetooth LE Enumerator`、
  BTHBRB/RFCOMM/PAN，全部状态 OK；`bthserv`/`BTAGService`/`BthAvctpSvc`
  运行中。

**0.1.62 高速/WCN7861 Peripheral 修复（2026-12-28 晚，实机验证）**：
- **完整 Peripheral 初始化**：按 Linux `hci_qca` 逻辑在 HCI setup 前执行
  wake → 版本查询 → Peripheral 切速（8 Mbaud，命令 `0x31 00 F1 FF 02 02 15`）
  → arbitrate；`PeriArbStatus=0` 时下载 `brhperifw20.tlv` 86 段 +
  `brhperinv20.bin` 4 段（tag 17 baud=0x15，tag 27 bit0）→ reset 并等待
  patch 通知 → wake → TME 查询/版本 → 下载 `tmel_peach_20.elf` 263 段并等
  TME 通知 → activate；随后在 8 Mbaud 下做 HCI version、rampatch TLV
  （1043 段 mode 3）、NVM（59 段 mode 0）、HCI_Reset 与 BD_ADDR，最后
  `Phase=transport`。
- **关键 bug 1（GENI RX partial word）**：原 `ChangeBaud`/切速路径调用
  `UartStopRx`+`UartStartRx` 后，GENI RX 只交付 4 字节对齐的前缀，包尾
  1–3 字节会卡住，直到下一次发包/应答才被带出；导致 Peripheral 命令响应
  永远等不到完整包。修复：切速时不重启 RX 命令（仅用 `SE_UART_MANUAL_RFR`
  暂停芯片、改 SE 时钟/分频，再恢复 RFR），HCI/Peripheral 双方均可收全包。
- **关键 bug 2（HCI IBS wake indication）**：TME 下载末段后芯片发 `0xFD`
  wake indication，Peripheral 扫描器与 HCI 解析器都需要回 `0xFC`；否则
  TME 响应等不到，进入 transport 后 `BthMini` 发 HCI 命令会超时并出现
  `Stray` 暴涨。0.1.62 在 setup 与 transport（持 `TxLock`）都处理
  `0xFD→0xFC`；`Phase=transport` 后 Bluetooth Radio/BTH 服务一次通过。
- **无 pacing rampatch/NVM**：完整 Peripheral 初始化后 `SegGapUs=0` 即可在
  8 Mbaud 完成 1043 段 rampatch + 59 段 NVM，无需 Linux 的 24–25ms 段间
  pacing；总 setup 约 2.8–3.1s。旧 0.1.46.0 的空闲自适应轮询/释放 timer
  resolution、10s 超时与失败 BT_EN 重试仍保留。
- **限制**：尚未实测蓝牙键鼠/耳机配对与输入；旧 `Baud=0` 115200 路径仍保留
  在源码作为排错回退（`Baud=0` 且关闭 `PeriFull`），但默认/生产配置为
  8 Mbaud 完整 Peripheral 路径。

### 4.5 排错

- `Phase=bt-peri-failed`：看 `PeriFail`（1 wake / 2 version / 3 clk /
  4 baud switch / 5-6 arbitrate / 7 reset / 8-9 wake2 / 10-13 TME /
  14-17 activate）、`PeriArbStatus`、`PeriLastPkt`、`PeriFwLen/Segs`, `PeriResetResp/Notif`, `PeriTmelLen/Segs/Notif`,
  `PeriActStatus/Notif`。最常见是缺少
  `brhperifw20.tlv`/`brhperinv20.bin`/`tmel_peach_20.elf`（检查 `FwDir`），
  或 `Baud` 没设 `0x15`/`BaudPeri=0`。
- `Phase=bt-version-no-answer`、无字节：检查 `FwDir`/固件文件名、`Baud=0x15`、
  `BtEnCycle=1`；看 `BtEnCyclePhase`/`BtEnCycleBefore`/`BtEnCycleVals`：
  期望 `BtEnCyclePhase=9`、`v0|v1<<8|v2<<16 = 0x800000`（BT_EN 成功拉高）。
- `Phase=bt-baud-failed`/`PeriFail=4`：确认 `BaudPeri=1`、`PeriFull=1`；
  不要用旧 `BaudPeri=0`（HCI `0xFC48`）路径，本芯片该路径无响应。
- `Phase=bt-rampatch-failed`：看 `SetupAttempts`、`SetupRetry`、
  `PatchSegs`/`DnldFailSeg`、`Stray`；若 `Stray` 很大且 `BthMini` Code 43，
  检查 `0xFD→0xFC` 应答是否生效（`WakeIndAckHci`）。源码默认最多重试 3 次。
- `CM_PROB_FAILED_START`/`Code 10`/`Code 43`：检查测试签名、证书时间、
  `nxbt.cat` 与 INF 是否匹配；`pnputil /enum-drivers` 对照原 INF 名与 oemN。
- 没有 `Bluetooth Radio`：确认 `nxbt` 已创建 `MS_BTHX_BTHMINI` 子设备
  （`ChildD0=1`）、`bthserv` 自动启动；必要时 `pnputil /restart-device
  "ACPI\HMRB7861\0"`。
- 不要安装 Erhai `qcom_bt.sys`：本机测试会在登录界面卡死，且已从
  Windows 卸载；请使用本目录的 `nxbt`。


### 4.6 手写笔 BLE shim（0.2.1，2026-12-30）

Lenovo Tab Pen Pro 2（Maxeye HVE7148T / PARKER-V3 V1.38）只发 BLE 扩展广播，
且需要先由 CPS8601 Qi FSK 401 唤醒（见 `repro/woa/stylus/`）。Windows 在这条
BTHX 传输上 `BluetoothAdapter.IsExtendedAdvertisingSupported=False`，因此：

1. Windows 只做传统 LE 扫描，看不到扩展广播；
2. Windows 初始化会发传统 LE 扫描/广播命令（`LE Read Adv TX Power`、
   `Set Adv Params/Data/Enable`、`Set Scan Params/Enable`）。本控制器在这些
   命令之后会以 `Command Disallowed (0x0C)` 拒绝之后的扩展命令；
3. 笔的 HID Report Map 把 Consumer 报表写成 21 bit（未字节对齐），Windows
   HID 校验拒绝；且 Windows ATT 长读在笔返回 22 字节 Read Response 时按
   MTU−1 跳偏移，漏读中间块。

0.2.1 在 nxbt 中按注册表开关 `PenShim=1` 做最小 shim（默认关闭；未配置笔地址
不生效）：

- `PenLo`/`PenHi`（两个 DWORD，或 `PenAddr` REG_BINARY 6 字节，均为 HCI 小端
  地址顺序）提供笔地址；**地址是私密数据，不写入源码/仓库**；
- 拦截并伪造完成传统 LE 扫描/广播命令（2006/2007/2008/2009/200A/200B/200C），
  不转发给控制器；`g_ScanOn` 仍按原命令跟踪；
- Windows 扫描时由 `MaybeInjectAdv` 每秒注入一条传统 `ADV_IND`（public 地址、
  flags + HID UUID 0x1812 + 完整名称 "Lenovo Tab Pen Pro 2"），供
  `BluetoothLEAdvertisementWatcher` / BTHPORT 发现；
- `LE Create Connection`（0x200D）匹配笔地址 public 时改写为
  `LE Extended Create Connection`（0x2043，1M PHY），并把 0x2043 的
  Command Status/Complete 回写为 0x200D、把 `LE Enhanced Connection Complete`
  （0x3E/0x0A）转为 `LE Connection Complete`（0x3E/0x01）；
- ATT `Exchange MTU Response`（0x03）双向改为 23，避免长读漏块；
- 控制器→主机的 ATT Read/Read Blob Response 末尾匹配
  `0A 24 06 81 06 C0` 时，在最终 C0 前插入 `95 03 75 01 81 01`（3 bit
  padding）并把 HCI ACL/L2CAP 长度加 6；Windows HID 解析通过，HID mouse +
  consumer control 创建设备成功、PnP 电量 100%。

配对：当前 Windows 设置扫描不到未配对笔（注入的是传统广播，AEP 列表未验证），
使用 `repro/woa/stylus/pair` 的 `pair <MAC>`（`DevicePairingKinds.ConfirmOnly`
自动接受）完成配对；配对前需 401 唤醒且 `PenShim=1`，并用一次短 BLE watcher
让 BTHPORT 缓存该地址。`unpair` 可解除。

注意事项：

- `PenShim=1` 时传统 LE 扫描/广播不再下发给控制器，**其他 BLE 外设无法被
  Windows 发现**；传统蓝牙 inquiry 仍正常。设 `PenShim=0` 并重启蓝牙设备即
  恢复普通 BLE（笔 shim 同时关闭）。
- shim 只在 `PenShim=1` 且地址匹配时启用；`StatTimer` 仅写诊断键
  `PenShimActive/PenState/AdvInjected/RepMapPatched/MtuPatched`，不覆盖配置键。
- 笔身触摸膜手势（BLE HID Report ID 2）仍是非标准 Consumer usage
  0x0600..0x0624；手势映射、常驻 Qi 充电/电量遥测、与 `mojito_bl` 的 i2c11
  串行化待后续整理。

## 5. 指纹（源码/脚本）

| 文件 | sha256 |
|---|---|
| `src/nxbt.c` (0.1.62，旧) | `7e71bd08a39fa2494ca7723b413bee4d56d3ed5bd5835eee2db71fc1ec63f839` |
| `src/nxbt.inf` (0.1.62，旧) | `9571b43793dca44de924a7f171d04f933ba37868dc1a4c200f7c0ae1570bb58d` |
| `src/nxbt.c` (0.2.1) | `2e8d14b2bfbcd050cfb7484b16ee9ee4f317be2f1c9ae2e690a13a3a9b185d88` |
| `src/nxbt.inf` (0.2.1) | `8f3ff68be7ccf974a5be2c19d55d80f700750c8a963ecafa2fcd88f9e4422254` |
| 作者机构建 `nxbt.sys` 0.2.1（87,568 B） | `1ac946a2cf7ea2b008a9f69f7ef55fe2c8e800a2fd8b436bfa6d130bb4e85740` |
| `src/build.sh` | `9f9b4632c75163ad6e5dcb4008476554c2a229aa6c086f9364b11bbb1648e156` |
| `src/sign_windows_cat.py` | `6f278867a95597220ab7b115e3f155606a30c3c87622b39786e3c55fdd80aec1` |
| 作者机 `nxbt.sys` 0.1.62（83,984 B） | `2d3b7edc503b4e2f0be43902522c94c5450d14e312a985055155933cff228dbf` |
| 作者机 `nxbt.cat`（设备 New-FileCatalog 重建） | `925e4ee648fc4256879d5d2b6e6eb4f89e026340e02461dad219095cc5ad2a60`（重签时随签名/时间变化） |

## 6. 参考与许可

- `nxbt.c` 改编自 MIT 许可的
  [`devnotcc/nx789j-woa`](https://github.com/devnotcc/nx789j-woa) `@88cff07`
  的 `ui/bt/nxbt/nxbt.c`（文件头保留版权/许可说明；本仓库在
  `BtPowerCycle`、空闲轮询/重试、WCN7861 Peripheral 初始化、GENI RX/HCI
  IBS 处理等处扩展）。
- PCIe0/WCN7861 的 UEFI 寄存器序列与硬件事实参考自 SM8750 厂商 DT/
  内核模块及公开参考项目（Project-SunUEFI、haotian 资料等）；未复制
  第三方驱动源码。
- Erhai/一加平板 2 Pro WOA 项目（`zlj857857-alt/onepluspad-2pro-woa
  @051f87a9`）仅作为驱动兼容性与测试证书来源说明；其二进制/证书/固件
  不随本仓库分发。
