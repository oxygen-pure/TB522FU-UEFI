# qcom_wlan（WCN7861 Wi‑Fi 开源源码驱动，dev 分支）

**状态：2026-12-25 实验性 dev 快照（未合并 main）。** 用开源
[`AnyLaySys/woa_oneplus_ace5_pro`](https://github.com/AnyLaySys/woa_oneplus_ace5_pro)
的 `src/qcom-wlan`（pinned 提交 `edf722772aba19589a64fef9eeff7a3cd40d2cad`，
上游版本 `26.12.19.3`）替换只枚举 802.11ac、链路 173.3 Mbps 的 Erhai 闭源
`qcom_wlan.sys`。本快照版本 `26.12.19.10`，在 stock 076 固件 / Windows 11
26300 ARM64 / acpi221 / 5 GHz ch36 160 MHz 802.11ax WPA3‑H2E AP 上完成
局部验证；19.10 的自适应轮询尚未复测，详见下文。

## 目录

| 路径 | 说明 |
|---|---|
| `src/` | 上游 `src/qcom-wlan/` 源码快照 + 本项目改动 + `compat.S`（ARM64 MSVC `/GS`/interlocked/byteswap 辅助）；`src/kmdf/qcom_wlan.inx` 的 `DriverVer` 已升到 `12/19/2026,26.12.19.10` |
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
2. **关闭 TWT/省电（`src/stage7.c`，已实机验证）**
   `WcnStage7Service()` 不再调用 `WcnTwtService()`；join 进入
   `State>=9 && Authorized` 后发送一次 `WcnStationPower(Dev,J,FALSE)`
   （WMI `0x9001`，tag `0x6c` `{tlv, vdev, 0}`），重试至多 3 次并写
   `Diag`。该项单独存在时 ping 仍约 100 ms，说明延迟主因不是省电。
3. **RX 轮询延迟修复（`src/driver.c`，19.9 实机验证；19.10 自适应待复测）**
   `WcnEvtIsr()` 从未被调用（`IrqCount=0/DpcCount=0`）：WCN0 的动态 SSDT
   `_CRS` 目前只声明 4 个内存窗口，没有中断资源，WDF
   `WdfInterruptGetInfo` 返回 `Vector=0/MessageSignaled=0`。工作线程因此
   只能靠 `WcnWait(Dev,100)` 每 100 ms 轮询一次 DP completion ring，造成
   gateway ping ~100 ms 且单流 TCP 吞吐仅 ~50 Mbps。
   - 19.9：`WcnWait(Dev,1)`，RX 延迟立刻降到 1–4 ms；
   - 19.10：自适应 1 ms（最近 50 ms 内有 `RxFrames/TxFrames` 活动或
     `WorkEvent` 唤醒）→ 50 ms 空闲，并去掉每 10 次循环写 5 个注册表值的
     周期性诊断输出。
4. **临时诊断 instrumentation（dev 快照保留）**
   `WcnDiag/WcnDiagBlob` 把 radio cap、扫描/PHY 结果、`PsOffStatus`、
   MSI/IRQ 计数等写到
   `HKLM\SYSTEM\CurrentControlSet\Services\qcom_wlan\Diag`；合并 main 前应
   移除（或至少关闭周期性写入）。
5. **构建适配**：`build.sh`、`src/compat.S`、`src/kmdf/qcom_wlan.inx`
   的 DriverVer；上游 `.vcxproj` 不用于 Linux 交叉构建。

## 许可

上游仓库 `LICENSE` 为 **AGPL-3.0**（原文见
[`LICENSE-UPSTREAM-AGPL-3.0.txt`](LICENSE-UPSTREAM-AGPL-3.0.txt)）；
`src/` 中 33 个文件头带 `SPDX-License-Identifier: BSD-3-Clause-Clear`，
其余文件无文件级 SPDX。本项目不重新许可这些上游文件；`build.sh`、
`compat.S` 为本项目新增（GPL-2.0）。该目录只用于 dev 分支实验，合并或
对外分发前请先复核 AGPL/BSD 与本仓库 GPL-2.0 的许可兼容性。

## 实测结果（2026-12-25，stock 076 固件，Windows 26300/acpi221）

| 版本 | 改动/验证 |
|---|---|
| 26.12.19.3 | 上游源码首次交叉构建；仍 173.3 Mbps/802.11ac（RadioCap 选错） |
| 26.12.19.6 | 双频 RadioCap 修复：`WLAN Up 2.4 Gbps`、802.11ax、5 GHz ch36、160 MHz HE、WPA3 H2E、RSSI -35；`Diag`: `PhyRate=2401960/CapBands=3/WidthCode1=9/CapEhtValid=1`；ping 网关 ~100 ms，旧单线程测试 50 Mbps/4 流 164 Mbps |
| 26.12.19.7 | 发送 `WcnStationPower(FALSE)` 成功（`PsOff=1/PsOffStatus=0`）但 ping 仍 ~100 ms，排除省电为唯一原因 |
| 26.12.19.8 | 诊断确认 `IrqCount=0/DpcCount=0`、`IntVector=0/IntMsgSig=0`；`MsiAddrLo=0x40100000`、`MultiMsi=1` |
| 26.12.19.9 | `WcnWait(1)`：10 次 ping 为 1–4 ms（1 次 152 ms 异常，平均 17 ms）；100 MB 单流 HTTP 163.6 Mbps，4 并发（多线程 HTTP 服务）总吞吐 209.2 Mbps；仍 2.4 Gbps/802.11ax；通过标准 `pnputil /add-driver … /install` 安装为 `oem27.inf` |
| 26.12.19.10 | 自适应 1 ms/50 ms、去掉周期诊断写；源码构建通过并已尝试安装为 `oem28.inf`，设备端重启/复测未完成（用户结束当晚会话） |

### 已明确的边界/下一步

- **未验证/未完成**：19.10 设备端验证；长时间稳定性/间歇掉线复测；
  真实吞吐上限（当前测试可能受 AP 转发/主机 TCP 窗口影响，不能把
  209 Mbps 当作 2.4 Gbps 链路的驱动上限）；与 WlanSvc 掉线抑制标志
  的配合。
- **更彻底的中断方案（待做）**：给 WCN0 动态 SSDT 的 `_CRS` 添加
  PCIe0 MSI 中断资源（SM8750 DTS `pcie0` 的 `msi0 = GIC_SPI 141`），让
  WDF 连上中断后移除 1 ms 轮询；这需要改
  `repro/uefi/mojitoProductPkg/Applications/ProductCore/MojitoPcieSsdt.asl`
  并重刷 UEFI，尚未实施。
- **固件**：只能使用本机 stock 076 七件套（§3.1）；不要换 Erhai/Ace5 的
  WCN 固件。
- **驱动更新注意**：在线 `pnputil /add-driver … /install` 替换正在运行的
  `qcom_wlan` 可能长时间停在停止旧驱动，WLAN 变 Disabled，甚至让关机挂起；
  出现该状态需强制重启后从 DriverStore 新版本启动。更新前保留旧包/备份，
  每次只操作一个版本。

## 构建

```bash
SDK_PKG=/path/YARP/private/woa/sdk/pkg \
CLANG_BIN=/path/clang-19/bin \
CERT=/path/mjt.crt KEY=/path/mjt.key \
OSSLSIGNCODE=/path/osslsigncode \
  bash repro/woa/wcn/qcom-wlan/build.sh /path/YARP /tmp/qcom_wlan_out
```

产物在 `/tmp/qcom_wlan_out/package/`：`qcom_wlan.sys`（已用 osslsigncode
签名）、`qcom_wlan.inf`（由 `src/kmdf/qcom_wlan.inx` 展开 `$ARCH$`/
`$KMDFVERSION$`，`DriverVer=12/19/2026,26.12.19.10`）、`qcom_wlan.cat`
（`make_cat.py` 生成并签名）。构建时间戳/签名时间变化会使 `.sys`/`.cat`
哈希变化，不要求逐字节一致；作者机 19.9/19.10 构建的 `.sys` 约 417,296 B。
编译参数固定：`-D_KERNEL_MODE=1 -DNET_VERSION_MAJOR=2 -DNET_VERSION_MINOR=5
-DWIFI_VERSION_MAJOR=1 -DWIFI_VERSION_MINOR=2`，C++ 使用
`-std=c++17 -fno-exceptions -fno-rtti -fno-threadsafe-statics`，链接
`wdfdriverentry wdfldr wificxstub netadaptercxstub WificxTLVGenParse cng
fwpkclnt netio bufferoverflowfastfailk ntoskrnl hal`。

## 安装/验证概要

1. 测试签名已开启并信任本地测试证书；RTC 先设到 2026 年。
2. `pnputil /add-driver C:\Windows\Temp\qcom_wlan_dbgN\qcom_wlan.inf /install`
   （需在设备上按 `install_all` 约定用 `New-FileCatalog` + 自签证书或用
   `build.sh` 生成的 `.cat`；安装后确认
   `DEVPKEY_Device_DriverVersion=26.12.19.10`，服务 `qcom_wlan` Running）。
3. 验证：`Get-NetAdapter -Name WLAN` 应为 `Up 2.4 Gbps`；`ping 192.168.1.1`
   应低延迟；用 `curl` 对同网段主机测试吞吐；`Diag` 仅用于 dev 诊断。
