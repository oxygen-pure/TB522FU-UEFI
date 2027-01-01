# qcom_wlan（WCN7861 Wi‑Fi 开源源码驱动）

**状态：2026-12-28 已随 dev 分支审计合并到 main（2026-12-25 首次实验 + 2026-12-28 Plan B cleanroom 复测）。** 用开源
[`AnyLaySys/woa_oneplus_ace5_pro`](https://github.com/AnyLaySys/woa_oneplus_ace5_pro)
的 `src/qcom-wlan`（pinned 提交 `edf722772aba19589a64fef9eeff7a3cd40d2cad`，
上游版本 `26.12.19.3`）替换只枚举 802.11ac、链路 173.3 Mbps 的 Erhai 闭源
`qcom_wlan.sys`。本快照版本 `26.12.19.37`，在 stock 076 固件 / Windows 11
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
System CPU 占满一核），已撤销。19.23/19.24 进一步定位并修复主路由（5 GHz 160 MHz 802.11ax）专属问题：该 AP 在 ADDBA
Request/Response 后附加 3 字节 **ADDBA Extension element（EID 159, len 1,
data 1）**，旧代码 `if (N != 9) return` 把请求全部丢弃，导致
`BaActive=0`、主路由下载仅 ~3 MB/s；解析并回带 extension 后 160 MHz
`BaActiveTid=3/Window=256`，主路由清华镜像下载稳定 **~30 MB/s**
（与同位置主机 29.8 MB/s 一致），上传 23.6 MB/s。同时按 Linux ath12k
修正 HE160 `band_center_freq1/2`（5210/5250）与
`WMI_VDEV_START_LDPC_RX_ENABLED`。

2026-12-31 进一步定位并修复长时间下载间歇掉线的真正根因：驱动创建了
**REO2SW0 异常目的环（ring 0，128 项）却从未消费**；异常/去分片 link
descriptor 进入 ring 0，累计 127 项填满后固件整个 RX 数据面停摆（RX 冻结、
主机 RX 缓冲 4095/4095 与队列均正常）。19.27 在 `WcnStage7DpPoll` 中消费
ring 0，19.28/19.29 进一步解析 ring 0 的 LINK_DESC 条目，回收其中 MSDU
缓冲并把 link descriptor 经 WBM SW release ring 121 归还 WBM
（`DrxExcept`/`DrxRecycle`/`DrxReturnLink`）。19.27 在 30 MB/s 连续下载下
验证超过 **68.3 GB**（此前在 2.9 GB / 17.3 GB 必掉），ring 0 始终 head=rdp
并回绕 300+ 异常；19.29 为清理调试代码后的最终版。另 19.25 将运行期扫描
失败从永久锁死改为 200 ms 后自动恢复（不再因后台扫描失败断开活动连接），
作为独立健壮性修复保留。

2027-01-01 晚进一步修复**停止/在线更新路径**并升级到 `26.12.19.34`：新增
3 s 有界 `WcnStopWorker`（超时置 `StopAbandoned`，D0Exit 不触碰硬件/
NetAdapterCx 并直接返回，worker 持有 WDF 设备引用、ReleaseHardware 在
abandoned 时跳过清理与取消映射）；CE/MHI/DP/Stage6/7/8/TDLS 服务循环加入
`Stop` 早退；`Diag` 增加 `D0ExitStage/StopWait/StopAbandoned/ReleaseSkipped/
RelStage/St7Stage/DpStage/S8Cln/PrepStage/D0EntStage` 阶段标记。19.32→19.33→
19.34 连续在线 `/install` 与多轮 `pnputil /restart-device ACPI\HMRW7861\0`
实测 `RC=0`（约 4–15 s），WLAN 自动重连 `Up 2.4 Gbps`，标记终态
`D0ExitStage=5 StopWait=0 RelStage=5 St7Stage=7 DpStage=7 S8Cln=4 PrepStage=2
D0EntStage=3`（无 `StopAbandoned`/`ReleaseSkipped`）。19.30→19.31 曾出现一次
`pnputil` 仍挂（旧版仅见 `D0ExitStage=5`），带全标记后的多次在线更新和
restart-device 回归未复现，保留标记继续跟踪。

2027-01-01 深夜 19.35–19.37 完成 **ACPI 中断 + 事件驱动唤醒**（配合 acpi229
WCN0 SSDT `Interrupt { 173 }` = `GIC_SPI 141`）：驱动读取 WDF
`WDF_INTERRUPT_INFO`，`IntVector != 0` 时置 `UseInterrupt=1`，由
`WcnEvtIsr` 清 DBI `0x830` → `WcnEvtDpc` 置 `WorkEvent` 唤醒 worker；
未关联阶段保留 10 ms 控制路径 watchdog，`JoinAuthorized=1` 后改 1000 ms
仅作兜底，不再 1 ms 连续轮询。`Diag` 增加 `UseInterrupt`、
`JoinStarted/Associated/Authorized`、`IrqCount/DpcCount/WakeCount/
TimeoutCount/IsrSpurious`（约每秒刷新）。19.35 用 1000 ms 全局等待时关联
超时；19.36 固定 10 ms 可连接但仍有 100 Hz 轮询；19.37 为自适应最终版。
实机 acpi229 + `oem89.inf`：`IntVector=2048`、`UseInterrupt=1`、
`JoinAuthorized=1`、`IrqCount/DpcCount` 增长、`IsrSpurious=0`，
WLAN `Up 2.4 Gbps`，网关 ping 1–3 ms。

## 目录

| 路径 | 说明 |
|---|---|
| `src/` | 上游 `src/qcom-wlan/` 源码快照 + 本项目改动 + `compat.S`（ARM64 MSVC `/GS`/interlocked/byteswap 辅助）；`src/kmdf/qcom_wlan.inx` 的 `DriverVer` 已升到 `01/01/2027,26.12.19.37` |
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
   默认 Wi‑Fi 省电；TWT 仍未启用（不宣告）。19.19 在 主路由 上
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
     element（EID 159）；主路由 实测 `BaReqLen=12`（`... 9f 01 01`）。
     `aggregation.c` 现在校验并解析尾部 element、保存 NO_FRAG/buffer-size，
     并在 HE 链路响应中也回带 EID 159（12 字节响应，与 Linux mac80211
     `ieee80211_add_addbaext` 一致）。修复后主路由 160 MHz `LiveBaMask=9`、
     `BaActiveTid=3/Window=256`，主路由下载 ~30 MB/s。
   - 19.24 同时按 Linux ath12k 修正：HE160 的 `band_center_freq1` 发主 80
     MHz 中心、`band_center_freq2` 发 160 MHz 中心（`src/phy.c`），
     `Jstart` 加 `WMI_VDEV_START_LDPC_RX_ENABLED`（bit 3）且 preferred
     Tx/Rx streams 用实际 RF chain 数（`src/stage7.c`），HE peer 的
     80/160 flags 不再依赖 VHT IE。
5. **REO 异常环（REO2SW0 ring 0）消费与缓冲回收（`src/stage7-dp.c`，19.27/19.29 实机验证）**
   `dp.c` 在 `WcnDpInitialize` 创建了 `REO2SW0`（ring 0，128 项 8 dword）
   作为 exception/defrag 目的环，但 `stage7-dp.c` 的 `DcompletionRing()` 原先
   只轮询 ring 1..8/21/131/128/130/132，**从未消费 ring 0**。在持续下载时
   ring 0 会积累异常条目（`buffer_type=LINK_DESC`、`push_reason=ROUTING_
   INSTRUCTION`，指向 host `LinkBank` 的 link descriptor）；到 127/128 项时
   环满，固件 REO RX 数据面整体停摆（主机侧 `RxPosted=4095/pending=0/
   RxBlocked=0`，TCP RX 冻结；3 s 不可达看门狗随后断开连接，teardown 卡在
   `ReoPending` 15 s 后进入 Fatal，需重启恢复）。修复：
   - `DcompletionRing()` 纳入 `Id==0`，`WcnStage7DpPoll()` 调用
     `DrxExcept(D,B)`；`DrxExcept` 解析 MSDU/LINK_DESC 两类条目。
   - `DrxRecycle()`：按 `JRXPPT` cookie 与 buffer address 校验，把异常条目
     引用的 MSDU RX buffer 标记回收并压入 `RxPending` 供 `Drefill` 重新发布。
   - LINK_DESC 条目：B0/B1 映射到 `D->Dp.LinkBank[0..2]`，解析最多 6 个
     `msdu_link[i]`（offset 32、stride 16）并回收其 MSDU 缓冲；随后通过
     `DrxReturnLink()` 在 WBM SW release ring 121 填 8 dword 描述符
     `O[0]=B[0], O[1]=B[1], O[2]=0x44`（`REL_SRC_MODULE_SW=4 |
     PUT_IN_IDLE<<3 | DESC_TYPE_MSDU_LINK<<6`）归还 WBM，避免 link
     descriptor 泄漏。
   - 验证：19.27 在 主路由 160 MHz 连续下载 30 MB/s 达 68.3 GB+，ring 0
     持续 head=rdp（`r0` 回绕 300+ 次，`ex=317`），未再掉线；19.29 清理诊断
     后的最终版。
6. **运行期扫描失败自恢复（`src/stage6.c`、`src/stage7.c`，19.25 实机验证）**
   `S6Fail` 原先将 `Dev->Scan.Failed` 置 TRUE 后永不清除：后台扫描失败会使
   `WcnStage6Rescan` 持续返回 `STATUS_DEVICE_NOT_READY`，且 `Jservice` 会
   因 `Scan.Failed` 断开活动连接。19.25 记录 `FailedAt/FailCount`，在
   `Passed && 200 ms` 后清理 runtime scan 状态并写 `ScanRecoverCount`，
   `Jservice` 不再因后台扫描失败断开活动 join。该项与掉线根因（5）无关，
   是独立的健壮性修复；`WcnDiag` 保留非周期性的 `ScanFail*/ScanRecover*`。
7. **保留的诊断 instrumentation（非周期性）**
   `WcnDiag/WcnDiagBlob` 在初始化/扫描/关联 select 路径把 radio cap、扫描/PHY 结果、MSI 计数等写到
   `HKLM\SYSTEM\CurrentControlSet\Services\qcom_wlan\Diag`；不在数据路径周期写，
   不影响空闲；后续可按需精简。19.26/19.27/19.28 曾带临时 `DbgSnap` 周期快照
   用于定位 ring 0，19.29 已移除。
8. **有界停止/在线更新路径（`src/driver.c` 等，19.30–19.34 实机验证）**
   旧停止路径在 `WcnEvtD0ExitPreInterruptsDisabled` 无限等待 worker，且
   `WcnStage8Stop`/`WcnMhiPowerDown`/`WcnTdlsPowerDown` 与 `ReleaseHardware`
   清理没有超时边界；在线 `pnputil /install` 或 `restart-device` 会卡在停止
   旧驱动，`pnputil` 不返回、WLAN 变 Disabled。19.30 引入：
   - worker 在创建前由 D0Entry 持有 `WdfObjectReference(Device)`，退出时
     `WdfObjectDereference`；
   - `WcnStopWorker(Dev, 3000)` 等待 worker 3 s；超时置 `StopAbandoned`，
     D0Exit 直接成功返回，不调用 Stage8Stop/MHI/TDLS powerdown；D0Entry 在
     `Thread != NULL || StopAbandoned` 时返回 `STATUS_DEVICE_BUSY`；
   - `ReleaseHardware` 发现 `StopAbandoned` 写 `ReleaseSkipped=1` 并跳过
     Stage7/Dp cleanup 与 MMIO unmap，避免与仍在运行的 worker 并发；
   - `ce.c`/`mhi.c`/`stage7-dp.c`/`stage6.c`/`stage7.c`/`stage8.cpp`/
     `tdls.c` 的 receive/poll/service 循环在 `Dev->Stop` 时早退，缩短
     worker 收尾时间；
   - 19.32 在 `ReleaseHardware`、`WcnStage7Cleanup`、`WcnDpCleanup`、
     `S8Cleanup`、`PrepareHardware`、`D0Entry` 增加 Diag 阶段标记，用于定位
     剩余停止/重启卡点。
   - 验证：19.32→19.33、19.33→19.34 在线 `/install` 均 `RC=0`（约 5 s），
     `Active=26.12.19.33/34`、`PNP OK`、WLAN 自动重连 `Up 2.4 Gbps`；
     `pnputil /restart-device ACPI\HMRW7861\0` 多轮 `RC=0`（4–15 s）且
     WLAN 恢复；终态标记 `D0ExitStage=5 StopWait=0 RelStage=5 St7Stage=7
     DpStage=7 S8Cln=4 PrepStage=2 D0EntStage=3`。19.30→19.31 曾出现一次
     `pnputil` 挂住 >78 s（`D0ExitStage=5`），后续全标记测试未复现，暂保留
     诊断标记继续观察。
9. **构建适配**：`build.sh`、`src/compat.S`、`src/kmdf/qcom_wlan.inx`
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
| 26.12.19.18 | 移除临时诊断、保留两处 ADDBA/PMF 修复；2026-12-28 cleanroom 重启后 `oem22.inf` 实测手机 5 GHz 80 MHz WPA3‑SAE 热点：100 MB 单流 6.20 s = 135 Mbps (16.9 MB/s)，4 流合计 346.6 Mbps (43.3 MB/s)，加载 ping 8–11 ms，手机热点 profile 自动连接 |
| 26.12.19.19 | 移除强制 `WcnStationPower(FALSE)`，保留固件 Wi‑Fi 省电；主路由 上 `oem26.inf` 链路 2.4 Gbps，30 次快速 ping 2–29 ms 平均 8.3 ms（较长尾），已与动态刷新/电池电源策略一起部署；TWT 与长时间稳定性待验证 |
| 26.12.19.23 | 诊断版（带 Live* Diag）：修复主路由 ADDBA Extension EID 159、HE160 中心频率、LDPC RX；80 MHz 下 `LiveBaMask=9`，下载 8.5 MB/s |
| 26.12.19.24 | 清理诊断/测试开关后的最终版：主路由 160 MHz `WLAN Up 2.4 Gbps`、`BaActiveTid=3/Window=256`，清华镜像下载稳定 ~30 MB/s（29.8/30.0/30.2，主机同位置 29.8 MB/s）、上传 23.6 MB/s；`oem25.inf`，保留固件 Wi‑Fi 省电；TWT 仍未启用；长时间稳定性待继续观察 |
| 26.12.19.25 | 运行期扫描失败自恢复（`S6Fail` 200 ms 恢复、Jservice 不再因 Scan.Failed 断连、Diag `ScanFail*/ScanRecover*`）；`oem73.inf`；**未解决间歇掉线**（随后 21:56 仍出现 RX 冻结，Diag 扫描计数为空；证明掉线根因不是扫描锁死） |
| 26.12.19.26 | 诊断版：每 5 s 把 DP 环/缓冲/Stage8/worker 快照写 `Diag\DbgSnap`；`oem74.inf`；22:22 下载至 2.895 GB 复现，快照确认 `RxPosted=4095/pending=0/RxBlocked=0` 且 ring 0 满（127/128），锁定根因 |
| 26.12.19.27 | 修复 ring 0：`WcnStage7DpPoll` 消费 `REO2SW0` 异常环并回收 type-0 缓冲（仍带 DbgSnap）；`oem75.inf`；22:54 安装，连续 30 MB/s 下载至 68.3 GB+ 无掉线（超过旧 2.9 GB/17.35 GB 失败点），`ex=452`、ring 0 保持 head=rdp 回绕；仅 drain 不回收 LINK_DESC 内 MSDU，长时会缓慢泄漏缓冲 |
| 26.12.19.28 | 增加 LINK_DESC 异常条目解析：`DrxExcept` 读 LinkBank link descriptor、回收 6 个 `msdu_link` 中的 RX 缓冲并通过 WBM ring 121 以 `PUT_IN_IDLE` 归还 link descriptor；带 DbgSnap 诊断，待验证回收计数 |
| 26.12.19.29 | 清理 DbgSnap/周期诊断后的最终版（保留 ring 0 消费+回收与 19.25 扫描恢复；无周期性 Diag 写）；`oem77.inf` 实机安装（2027-01-01 00:00），WLAN Up 2.4 Gbps、网关可达，恢复下载并完成约 66.7 GB 下载无掉线，17+ 异常回收验证来自 19.28 同源逻辑 |
| 26.12.19.30 | 有界 D0Exit/worker 停止路径（`WcnStopWorker` 3 s 超时、`StopAbandoned`、worker 设备引用、Stop 早退）；`oem78.inf` 在线安装后旧停止路径仍挂，重启后 WLAN 恢复、`26.12.19.30` 加载；后续 19.32+ 全链路验证 |
| 26.12.19.31–33 | 19.31 版本号验证包；19.32 增加 `ReleaseHardware/WcnStage7Cleanup/WcnDpCleanup/S8Cleanup/PrepareHardware/D0Entry` 阶段标记；19.33 用于在线 `/install` 回归（19.32→19.33/19.33→19.34 均成功，WLAN 自动重连） |
| 26.12.19.34 | 19.30 有界停止 + 19.32 阶段标记；`oem82.inf` 实机运行；连续在线安装与 `restart-device` 回归 `RC=0`，WLAN Up 2.4 Gbps；Diag 终态标记全部完成 |
| 26.12.19.35–37 | **当前版本 19.37**：ACPI WCN0 GSIV 173 中断（`acpi229`）事件驱动；19.35 1000 ms 全局等待关联超时；19.36 固定 10 ms 可连接；19.37 未关联 10 ms / `JoinAuthorized` 后 1000 ms 兜底（无 1 ms 连续轮询）；`oem89.inf` 实机运行，WLAN Up 2.4 Gbps、网关 ping 1–3 ms |

### 已明确的边界/下一步

- **已验证**：19.27 在 160 MHz 主路由连续下载 30 MB/s 至 **68.3 GB+**
  （此前 2.9 GB / 17.3 GB 必掉）保持 `Up`、网关可达，ring 0 持续消费并回绕
  300+ 异常；19.24 的 160 MHz 吞吐（~30 MB/s）与低延迟保持。**19.28/19.29**
  加入 LINK_DESC/MSDU 回收；19.28 诊断版实测异常 17/17 回收、`RxExceptUnknown=0`、WBM ring 121 归还；19.29 为清理诊断版本，`oem77.inf` 实机安装并恢复下载，完成约 66.7 GB 下载无掉线。
- **ACPI 中断 + 事件驱动（19.35–19.37，acpi229）**：WCN0 SSDT 已补
  PCIe0 MSI 中断资源（`GIC_SPI 141` → `GSIV 173`），WDF 中断
  `IntVector=2048`、`UseInterrupt=1`；worker 由 ISR/DPC 唤醒，未关联阶段
  10 ms watchdog / 已授权 1000 ms 兜底，不再连续 1 ms 轮询。实测
  `IrqCount/DpcCount≈3340/3284`、`IsrSpurious=0`、WLAN Up 2.4 Gbps、
  网关 10 次 ping `1,1,2,2,1,2,3,2,3,1 ms`。详见
  [`../../../uefi/stages/woa-acpi229-wlan-irq.md`](../../../uefi/stages/woa-acpi229-wlan-irq.md)。
- **未验证/未完成**：更高 AP/6 GHz 吞吐上限未测（手机 5 GHz 80 MHz 热点
  4 流 346.6 Mbps 已接近手机实测 30–50 MB/s）；19.37 的长时下载 soak、
  WPA3 重连压测与 S0/Hibernate 恢复回归待做；`WcnDiag` 仅初始化/扫描/
  关联与扫描失败事件写（新增计数器约 1 s 刷新）。
- **固件**：只能使用本机 stock 076 七件套（§3.1）；不要换 Erhai/Ace5 的
  WCN 固件。
- **驱动更新注意**：19.34 的有界 Stop/D0Exit/ReleaseHardware 修复已把
  在线更新/设备重启卡死风险收敛——19.32→19.33→19.34 连续在线
  `pnputil /add-driver … /install` 与多轮 `pnputil /restart-device
  ACPI\HMRW7861\0` 实测均 `RC=0`（约 4–15 s），WLAN 自动重连 `Up 2.4
  Gbps`；`Diag` 终态标记 `D0ExitStage=5 StopWait=0 RelStage=5 St7Stage=7
  DpStage=7 S8Cln=4 PrepStage=2 D0EntStage=3`。历史的 `Disable-NetAdapter` 后
  重启需 `pnputil /enable-device` 的流程不再需要。**仍建议优先走 cleanroom
  `Stage`/离线首启绑定**；若在线更新，使用独立 SYSTEM 计划任务运行并检查
  `pnputil` 是否在 15 s 内返回、`Diag` 终态标记与 `Get-NetAdapter -Name WLAN`
  是否恢复 Up；若极端情况下 `pnputil` 仍卡住，可结束 `pnputil` 后正常重启
  （强制长按仅作为 Disabled 持久化的最后手段）。详细场景与验收清单见
  [`docs/WOA-qcom_wlan-更新说明.md`](../../../../docs/WOA-qcom_wlan-更新说明.md)。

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
`$KMDFVERSION$`，`DriverVer=01/01/2027,26.12.19.37`）、`qcom_wlan.cat`
（`make_cat.py` 生成并签名）。构建时间戳/签名时间变化会使 `.sys`/`.cat`
哈希变化，不要求逐字节一致；作者机 19.37 版 `.sys` 421,392 B、sha256
`34f697a2398167a92e2cd17eb63dfe64c7996dad65f1fc2c324b3b04ee216d0e`，`.inf`
`bdf659a582c0ddf972656cb681e4d82ae21575f5baf29113428886ef536de366`，
构建 `.cat` `e5a012b1649df49b0acc6d2b9bd8222a1c913bc73f24558ebd83a2fbb5eebabf`
（设备端 catalog 重签）；19.34 历史 `.sys` 420,368 B `b3eafcd5…`、`.inf`
`789cc211…`；19.29 418,320 B `c3b12fb2…`。**注意**：2026-12-28 设备端 `pnputil /add-driver`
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
   当前基线：`DEVPKEY_Device_DriverVersion=26.12.19.37`、`oem89.inf`（历史 19.34/oem82）
   （历史验证版 `oem77.inf` 19.29、`oem75.inf` 19.27 保留在 DriverStore）。
   19.34 起在线 `/install` 与 `restart-device` 已经多轮实测 `RC=0`，但常规
   更新仍建议先走 cleanroom/Stage 或独立 SYSTEM 计划任务并观察 `Diag` 标记；
   更新流程、应急恢复与验收清单见
   [`docs/WOA-qcom_wlan-更新说明.md`](../../../../docs/WOA-qcom_wlan-更新说明.md)。
3. 验证：`Get-NetAdapter -Name WLAN` 应为 `Up 2.4 Gbps`；`ping <网关>`
   应低延迟；主路由外网镜像下载约 30 MB/s（160 MHz）；`Diag` 仅用于 dev 诊断。
