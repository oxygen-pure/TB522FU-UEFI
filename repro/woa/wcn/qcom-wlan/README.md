# qcom_wlan（WCN7861 Wi‑Fi 开源源码驱动）

**状态：2026-12-28 已随 dev 分支审计合并到 main（2026-12-25 首次实验 + 2026-12-28 Plan B cleanroom 复测）。** 用开源
[`AnyLaySys/woa_oneplus_ace5_pro`](https://github.com/AnyLaySys/woa_oneplus_ace5_pro)
的 `src/qcom-wlan`（pinned 提交 `edf722772aba19589a64fef9eeff7a3cd40d2cad`，
上游版本 `26.12.19.3`）替换只枚举 802.11ac、链路 173.3 Mbps 的 Erhai 闭源
`qcom_wlan.sys`。本快照版本 `26.12.19.24`，在 stock 076 固件 / Windows 11
26300 ARM64 / acpi221 上验证：2026-12-28 在全新 Plan B 纯 WOA cleanroom
中复测，先确认 19.10 自适应轮询会带来 ~52 ms 空闲 RTT/偶发 700 ms 尖峰
（19.11 固定 1 ms 后空闲 2–4 ms），再定位下载长期卡在 ~25–40 Mbps 的真正
根因是 **WPA3‑SAE/PMF 下 RX ADDBA 聚合协商失败**（两处：ADDBA Parameter
bit1 被误当 A-MPDU 能力位而拒绝立即 Block Ack；受保护 action frame 的
8 字节 CCMP MIC 未剥离使 ADDBA 请求长度变成 17≠9）。19.18 修复后 RX
A-MPDU 正常建立（`BaActive=1/TID3/Window=256`）：手机 5 GHz 80 MHz 热点
（WPA3‑SAE，RSSI -34 dBm，RxMcs 11）下 100 MB 单流 **135 Mbps
(16.9 MB/s)**，4 流合计 **346.6 Mbps (43.3 MB/s)**，加载 ping 8–11 ms。
19.12 的 busy-poll 实验确认轮询休眠不是下载瓶颈（吞吐仍 ~24 Mbps 而
System CPU 占满一核），已撤销。19.23/19.24 进一步定位并修复主路由
ImmortalWrt（5 GHz 160 MHz 802.11ax）专属问题：该 AP 在 ADDBA
Request/Response 后附加 3 字节 **ADDBA Extension element（EID 159, len 1,
data 1）**，旧代码 `if (N != 9) return` 把请求全部丢弃，导致
`BaActive=0`、主路由下载仅 ~3 MB/s；解析并回带 extension 后 160 MHz
`BaActiveTid=3/Window=256`，主路由清华镜像下载稳定 **~30 MB/s**
（与同位置主机 29.8 MB/s 一致），上传 23.6 MB/s。同时按 Linux ath12k
修正 HE160 `band_center_freq1/2`（5210/5250）与
`WMI_VDEV_START_LDPC_RX_ENABLED`。

## 目录

| 路径 | 说明 |
|---|---|
| `src/` | 上游 `src/qcom-wlan/` 源码快照 + 本项目改动 + `compat.S`（ARM64 MSVC `/GS`/interlocked/byteswap 辅助）；`src/kmdf/qcom_wlan.inx` 的 `DriverVer` 已升到 `12/28/2026,26.12.19.24` |
| `qcom-smmu/client.h`、`abi.h` | 上游 `src/qcom-smmu/` 的 SMMU 客户端头文件（`pcie.c` 通过 `../qcom-smmu/client.h` 引用） |
| `build.sh` | 用 clang‑19/lld‑link + WDK/WDF 1.33 构建、签名 `qcom_wlan.sys` 并生成签名 catalog；构建时在 `$OUT/overlay` 生成 WDF 头副本（仅 `wdfrequest.h` 补 `: int` 枚举底层类型）与 `TLVGeneratorParser.hpp` 大小写兼容符号链接 |
| `LICENSE-UPSTREAM-AGPL-3.0.txt` | 上游仓库 `LICENSE` 原文（见“许可”） |

## 相对上游的改动

1. **双频 RadioCap 选择（`src/capabilities.c`，已实机验证）**
   stock 076 固件返回 3 条 `WMI_TLV` 528 radio cap：Occ0 为
   `Mode=0/Pdev=1/Bands=3/WidthCode1=9/HeMcs=0xfffa/EhtValid=1`（双频
   2.4+5 GHz），Occ1 为 `Mode=5/Pdev=1/Bands=1`（仅 2.4 GHz），Occ2 为
   `Mode=5/Pdev=2/Bands=2`（仅 5 GHz）。旧 `WcnRadioCaps()` 的 fallback
   选中 Mode5/Pdev1（Occ1），把驱动限制在 20 MHz/VHT；改为优先选择
   `(C->Bands & 3) == 3` 的条目，解锁 160 MHz/HE。
2. **Wi‑Fi 省电/TWT（`src/stage7.c`，2026-12-28 调整）**
   19.18 之前 `WcnStage7Service()` 不再调用 `WcnTwtService()`，并在
   join `State>=9 && Authorized` 后发送一次 `WcnStationPower(Dev,J,FALSE)`
   （WMI `0x9001`，tag `0x6c` `{tlv, vdev, 0}`）强制关闭固件省电（旧
   调试阶段用于排查延迟）。**19.19 已移除这条强制关闭命令**，保留固件
   默认 Wi‑Fi 省电；TWT 仍未启用（不宣告）。19.19 在 ImmortalWrt 上
   ping 30/30 收到 2–29 ms（平均 8.3 ms；19.18 为 2–4 ms），链路仍
   `Up 2.4 Gbps`；长期掉线与实际续航改善待继续验证。
3. **RX 轮询延迟修复（`src/driver.c`，19.9/19.11 实机验证）**
   `WcnEvtIsr()` 从未被调用（`IrqCount=0/DpcCount=0`）：WCN0 的动态 SSDT
   `_CRS` 目前只声明 4 个内存窗口，没有中断资源，WDF
   `WdfInterruptGetInfo` 返回 `Vector=0/MessageSignaled=0`。工作线程因此
   只能靠 `WcnWait(Dev,100)` 每 100 ms 轮询一次 DP completion ring，造成
   gateway ping ~100 ms 且单流 TCP 吞吐仅 ~50 Mbps。
   - 19.9：`WcnWait(Dev,1)`，RX 延迟立刻降到 1–4 ms；
   - 19.10：尝试自适应 1 ms（最近 50 ms 内有活动）→ 50 ms 空闲，并去掉
     每 10 次循环写 5 个注册表值的周期性诊断输出；cleanroom 复测发现空闲
     RTT 约 52 ms（50 ms 轮询在请求/回复两侧各等一次），重启后仍有偶发
     700 ms 尖峰与丢包，已废弃；
   - 19.11：改回固定 `WcnWait(Dev,1)` 并移除 `LastActivity` 跟踪；cleanroom
     空闲 ping 2–4 ms，30 次 100 ms 间隔 ping 全部 2–7 ms；
   - 19.12：临时 busy-poll（`WcnWait(Dev,0)`）实验吞吐仍 ~24 Mbps、System
     占满一核，否定了“轮询休眠导致 RX 慢”的猜测，已撤销。
4. **RX A-MPDU/ADDBA 修复（`src/aggregation.c`、`src/stage7.c`，19.18/19.24 实机验证）**
   手机 WPA3‑SAE 热点下 `Join.RxFrames` 约 2200 帧/s、`RxMcs=11`、
   `RSSI=-34 dBm` 但吞吐仅 ~25 Mbps；临时 Diag 抓到 AP 的受保护 action
   frame 为 49 字节（24 头 + 8 CCMP 头 + 9 ADDBA 体 + 8 MIC），修复两处：
   - `aggregation.c`：ADDBA Parameter Set 的 `bit1` 是 **Block Ack Policy**
     （0=立即，1=延迟），不是 A-MPDU 支持位。原代码
     `Status=(Params&2)?0:37` 会把普通 AP 的立即 Block Ack 请求回复
     status 37 拒绝；改为接受两种策略并固定回 immediate，响应参数不再置
     `2u`（延迟策略位）。
   - `stage7.c`：`WcnPmfReceive` 返回的 `Off=32` 后仍带 8 字节 CCMP MIC；
     `JmgmtRx` 把 action body 长度减去 8（`Size-Off-8`）后再交给
     `WcnAggregationReceivePeer`，使 ADDBA Request 恢复为 9 字节并被接受。
   修复后 `BaReqLen=9`、`BaRespStatus=0`、`BaActive=1`（TID 3/Window 256），
   下载吞吐从 ~25 Mbps 跳升到单流 135 Mbps、4 流 346.6 Mbps。
   - 19.24 补充：HE AP 可在固定 9 字节请求后追加 ADDBA Extension
     element（EID 159）；主路由 ImmortalWrt 实测 `BaReqLen=12`（`... 9f 01 01`）。
     `aggregation.c` 现在校验并解析尾部 element、保存 NO_FRAG/buffer-size，
     并在 HE 链路响应中也回带 EID 159（12 字节响应，与 Linux mac80211
     `ieee80211_add_addbaext` 一致）。修复后主路由 160 MHz `LiveBaMask=9`、
     `BaActiveTid=3/Window=256`，主路由下载 ~30 MB/s。
   - 19.24 同时按 Linux ath12k 修正：HE160 的 `band_center_freq1` 发主 80
     MHz 中心、`band_center_freq2` 发 160 MHz 中心（`src/phy.c`），
     `Jstart` 加 `WMI_VDEV_START_LDPC_RX_ENABLED`（bit 3）且 preferred
     Tx/Rx streams 用实际 RF chain 数（`src/stage7.c`），HE peer 的
     80/160 flags 不再依赖 VHT IE。
5. **保留的诊断 instrumentation（非周期性）**
   `WcnDiag/WcnDiagBlob` 在初始化/扫描/关联 select 路径把 radio cap、扫描/PHY 结果、MSI 计数等写到
   `HKLM\SYSTEM\CurrentControlSet\Services\qcom_wlan\Diag`；不在数据路径周期写，
   不影响空闲；后续可按需精简。
6. **构建适配**：`build.sh`、`src/compat.S`、`src/kmdf/qcom_wlan.inx`
   的 DriverVer；上游 `.vcxproj` 不用于 Linux 交叉构建。

## 许可

上游仓库 `LICENSE` 为 **AGPL-3.0**（原文见
[`LICENSE-UPSTREAM-AGPL-3.0.txt`](LICENSE-UPSTREAM-AGPL-3.0.txt)）；
`src/` 中 33 个文件头带 `SPDX-License-Identifier: BSD-3-Clause-Clear`，
其余文件无文件级 SPDX。本项目不重新许可这些上游文件；`build.sh`、
`compat.S` 为本项目新增（GPL-2.0）。该目录已合并到 main；对外分发或再分发二进制前，
请按 AGPL‑3.0 履行对应源码义务，并复核 AGPL/BSD 与本仓库 GPL-2.0 的许可兼容性。

## 实测结果（2026-12-25 首次实验 + 2026-12-28 Plan B cleanroom，stock 076 固件，Windows 26300/acpi221）

| 版本 | 改动/验证 |
|---|---|
| 26.12.19.3 | 上游源码首次交叉构建；仍 173.3 Mbps/802.11ac（RadioCap 选错） |
| 26.12.19.6 | 双频 RadioCap 修复：`WLAN Up 2.4 Gbps`、802.11ax、5 GHz ch36、160 MHz HE、WPA3 H2E、RSSI -35；`Diag`: `PhyRate=2401960/CapBands=3/WidthCode1=9/CapEhtValid=1`；ping 网关 ~100 ms，旧单线程测试 50 Mbps/4 流 164 Mbps |
| 26.12.19.7 | 发送 `WcnStationPower(FALSE)` 成功（`PsOff=1/PsOffStatus=0`）但 ping 仍 ~100 ms，排除省电为唯一原因 |
| 26.12.19.8 | 诊断确认 `IrqCount=0/DpcCount=0`、`IntVector=0/IntMsgSig=0`；`MsiAddrLo=0x40100000`、`MultiMsi=1` |
| 26.12.19.9 | `WcnWait(1)`：10 次 ping 为 1–4 ms（1 次 152 ms 异常，平均 17 ms）；100 MB 单流 HTTP 163.6 Mbps，4 并发（多线程 HTTP 服务）总吞吐 209.2 Mbps；仍 2.4 Gbps/802.11ax；通过标准 `pnputil /add-driver … /install` 安装为 `oem27.inf` |
| 26.12.19.10 | 自适应 1 ms/50 ms、去掉周期诊断写；2026-12-28 cleanroom 复测失败：空闲 ping ~52 ms，重启后偶发 700 ms 尖峰/10% 丢包；已由 19.11 取代 |
| 26.12.19.11 | 改回固定 `WcnWait(Dev,1)`、移除 LastActivity 跟踪；2026-12-28 cleanroom 安装为 `oem15.inf`，空闲 ping 2–4 ms，30 次 100 ms 间隔全部 2–7 ms；主机链路退化（-62 dBm）下 100 MB 单流 39.6 Mbps / 4 流 29.4 Mbps / 上传 TCP 70 Mbps（当时仍未发现 ADDBA 问题） |
| 26.12.19.12 | 临时 busy-poll：吞吐仍 ~24 Mbps，System CPU 100%，排除轮询休眠瓶颈；已撤销 |
| 26.12.19.13–17 | 诊断确认 `RxMcs=11/RSSI=-34 dBm/2200 fps`；19.14 修正 ADDBA Policy 位判断，19.17 剥离受保护 action frame 的 CCMP MIC 后 BA 建立；单流 130 Mbps、4 流 341 Mbps（临时诊断版） |
| 26.12.19.18 | 移除临时诊断、保留两处 ADDBA/PMF 修复；2026-12-28 cleanroom 重启后 `oem22.inf` 实测手机 5 GHz 80 MHz WPA3‑SAE 热点：100 MB 单流 6.20 s = 135 Mbps (16.9 MB/s)，4 流合计 346.6 Mbps (43.3 MB/s)，加载 ping 8–11 ms，profile `vivo x300` 自动连接 |
| 26.12.19.19 | 移除强制 `WcnStationPower(FALSE)`，保留固件 Wi‑Fi 省电；ImmortalWrt 上 `oem26.inf` 链路 2.4 Gbps，30 次快速 ping 2–29 ms 平均 8.3 ms（较长尾），已与动态刷新/电池电源策略一起部署；TWT 与长时间稳定性待验证 |
| 26.12.19.23 | 诊断版（带 Live* Diag）：修复主路由 ADDBA Extension EID 159、HE160 中心频率、LDPC RX；80 MHz 下 `LiveBaMask=9`，下载 8.5 MB/s |
| 26.12.19.24 | 清理诊断/测试开关后的最终版：主路由 160 MHz `WLAN Up 2.4 Gbps`、`BaActiveTid=3/Window=256`，清华镜像下载稳定 ~30 MB/s（29.8/30.0/30.2，主机同位置 29.8 MB/s）、上传 23.6 MB/s；`oem25.inf`，保留固件 Wi‑Fi 省电；TWT 仍未启用；长时间稳定性待继续观察 |

### 已明确的边界/下一步

- **未验证/未完成**：19.24 长时间稳定性/间歇掉线复测；更高 AP/6 GHz
  吞吐上限未测（手机 5 GHz 80 MHz 热点 4 流 346.6 Mbps 已接近手机实测
  30–50 MB/s）；与 WlanSvc 掉线抑制标志的配合；`WcnDiag` 诊断后续可按需
  精简（当前仅 setup/join 期写）。
- **更彻底的中断方案（待做）**：给 WCN0 动态 SSDT 的 `_CRS` 添加
  PCIe0 MSI 中断资源（SM8750 DTS `pcie0` 的 `msi0 = GIC_SPI 141`），让
  WDF 连上中断后移除 1 ms 轮询；这需要改
  `repro/uefi/mojitoProductPkg/Applications/ProductCore/MojitoPcieSsdt.asl`
  并重刷 UEFI，尚未实施。
- **固件**：只能使用本机 stock 076 七件套（§3.1）；不要换 Erhai/Ace5 的
  WCN 固件。
- **驱动更新注意**：在线 `pnputil /add-driver … /install` 替换正在运行的
  `qcom_wlan` 可能长时间停在停止旧驱动，WLAN 变 Disabled，甚至让关机挂起
  （2026-12-28 直接在线安装 19.12 时实际卡住过一次，需长按电源+音量减强制
  重启）；出现该状态需强制重启后从 DriverStore 新版本启动。cleanroom 流程
  先 `Disable-NetAdapter -Name WLAN -Confirm:$false` 再
  `pnputil /add-driver … /install`，一次成功；但该禁用状态会被保留，重启后
  设备可能停在 `CM_PROB_DISABLED`，需
  `pnputil /enable-device ACPI\HMRW7861\0` 启用（启用后重启保持 OK）。
  更稳妥是不依赖 `Disable-NetAdapter`，但仍保留旧包/备份和强制重启预案，
  每次只操作一个版本；安装后必须重启加载新驱动（在线安装后旧驱动可能仍在
  内存运行）。**2026-12-28 起流程上彻底规避在线更新：`qcom_wlan` 新版本只经
  cleanroom `Stage`/离线首启绑定，禁止对运行中的 WLAN 现场 `/install`；详细
  场景、应急流程与验收清单见
  [`docs/WOA-qcom_wlan-更新说明.md`](../../../../docs/WOA-qcom_wlan-更新说明.md)。**

## 构建

```bash
SDK_PKG=/path/YARP/private/woa/sdk/pkg \
CLANG_BIN=/path/clang-19/bin \
CERT=/path/mjt.crt KEY=/path/mjt.key \
OSSLSIGNCODE=/path/osslsigncode \
  bash repro/woa/wcn/qcom-wlan/build.sh /path/YARP /tmp/qcom_wlan_out
```

该组件已接入 `repro/woa/build_all.sh`（默认 `qcom_wlan` 组件，输出
`deploy/pkg_wlan/`）；`stage_external.sh --erhai-pack` 检测到 `deploy/pkg_wlan/
qcom_wlan.sys` 时会保留它、不再用 Erhai 闭源 `pkg_wlan` 覆盖（仅在缺失时
legacy fallback 并告警）。cleanroom 标准流程无需单独手动构建。

产物在 `/tmp/qcom_wlan_out/package/`：`qcom_wlan.sys`（已用 osslsigncode
签名）、`qcom_wlan.inf`（由 `src/kmdf/qcom_wlan.inx` 展开 `$ARCH$`/
`$KMDFVERSION$`，`DriverVer=12/28/2026,26.12.19.24`）、`qcom_wlan.cat`
（`make_cat.py` 生成并签名）。构建时间戳/签名时间变化会使 `.sys`/`.cat`
哈希变化，不要求逐字节一致；作者机 19.24 清理版 `.sys` 416,784 B、sha256
`edceea6510a8e16ad335b7818f54c323d2369276be9151a0439ddbcfa1ade107`
（19.18 同尺寸；19.9/19.10 约 417,296 B）。**注意**：2026-12-28 设备端 `pnputil /add-driver`
拒绝过 Linux 侧生成的 `.cat`（`文件的哈希值不在指定的目录文件中`）；干净
部署仍由 cleanroom `install_all.ps1` 的 `Ensure-Catalog` 在 Windows 上用
`New-FileCatalog` + `Set-AuthenticodeSignature` 重签，或手动按同法重签。
编译参数固定：`-D_KERNEL_MODE=1 -DNET_VERSION_MAJOR=2 -DNET_VERSION_MINOR=5
-DWIFI_VERSION_MAJOR=1 -DWIFI_VERSION_MINOR=2`，C++ 使用
`-std=c++17 -fno-exceptions -fno-rtti -fno-threadsafe-statics`，链接
`wdfdriverentry wdfldr wificxstub netadaptercxstub WificxTLVGenParse cng
fwpkclnt netio bufferoverflowfastfailk ntoskrnl hal`。

## 安装/验证概要

1. 测试签名已开启并信任本地测试证书；RTC 先设到 2026 年。
2. **更新统一走 cleanroom 首启/Stage 流程**：`build_all.sh` 构建最新源码 →
   `stage_external.sh` 保留 `deploy/pkg_wlan` → `install_all.ps1 -Phase Stage`
   （仅 `pnputil /add-driver`，**不带 `/install`**）→ 重启由 PnP 绑定新驱动。
   当前基线：`DEVPKEY_Device_DriverVersion=26.12.19.24`、`oem25.inf`。
   **禁止对正在运行的 WLAN 在线执行 `pnputil /add-driver qcom_wlan.inf /install`**
   （会卡停旧驱动，普通重启后 WLAN Disabled，只能长按电源强制冷重启恢复）；
   日后更新流程、应急恢复与验收清单见
   [`docs/WOA-qcom_wlan-更新说明.md`](../../../../docs/WOA-qcom_wlan-更新说明.md)。
3. 验证：`Get-NetAdapter -Name WLAN` 应为 `Up 2.4 Gbps`；`ping 192.168.1.1`
   应低延迟；主路由外网镜像下载约 30 MB/s（160 MHz）；`Diag` 仅用于 dev 诊断。
