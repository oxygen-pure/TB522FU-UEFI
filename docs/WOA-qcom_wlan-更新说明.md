# WOA `qcom_wlan` 更新流程与在线更新说明（2027-01-01 更新）

> 适用于本机 TB522FU WOA（Windows 11 ARM64 26300，Plan B 纯 WOA；作者机当前 acpi230/seq=230，cleanroom 基线 acpi221）
> 的开源 Wi‑Fi 驱动 `qcom_wlan`（WCN7861）。当前基线 **26.12.19.37**
> （`oem89.inf`），已包含有界 Stop/D0Exit/ReleaseHardware 修复与 acpi229 WCN0 ACPI 中断事件驱动。

## 1. 当前规则

1. **日常更新仍优先走 cleanroom/Stage**：`build_all.sh` 构建 →
   `stage_external.sh` 保留 `deploy/pkg_wlan/` → `install_all.ps1 -Phase Stage`
   只用 `pnputil /add-driver` 放入 DriverStore → 重启由 PnP 绑定。该路径不
   经过运行中驱动的停止路径，仍是维护窗口最稳妥方式。
2. **在线更新已恢复可用（19.32+ 实测）**：19.34 起在线
   `pnputil /add-driver <inf> /install` 或 `pnputil /restart-device
   ACPI\HMRW7861\0` 不再出现无限停住；19.32→19.33→19.34 连续在线更新与
   多轮设备重启均 `RC=0`（约 4–15 s），WLAN 自动重连 `Up 2.4 Gbps`。
   19.37 当前版本（`oem89.inf`）沿用同一有界停止逻辑。
3. **在线操作方式**：必须通过独立 SYSTEM 计划任务运行 `pnputil`（或直接
   `schtasks /run`），不要让 MojitoLink 同步 `exec` 等它；更新后检查
   `Diag` 终态标记与 `Get-NetAdapter -Name WLAN`。正常情况下无需重启、
   不需要长按电源。
4. **不要**对 URS `ACPI\QCOM0C8B\0` 执行 `pnputil /disable-device`
   （见 `repro/woa/link/README.md` 的 USB 规则）；该规则与 `qcom_wlan` 无关。
5. 当前设备活动绑定：`26.12.19.37` / `oem89.inf`（PNP OK，WLAN Up
   2.4 Gbps，主路由）。历史 `oem25`、`oem73`–`oem88` 保留在 DriverStore
   作回滚/历史；当前活跃 `oem89.inf`。acpi229 起使用 WCN0 `GSIV 173`
   中断事件驱动（旧 acpi221 无中断资源时自动回退 1 ms 轮询）。

## 2. 19.34 修复内容与历史根因

### 2.1 历史问题（19.29 及更早）

`qcom_wlan` 的 `WcnEvtD0ExitPreInterruptsDisabled` 旧实现会无限等待 worker
线程退出，随后 `WcnStage8Stop`/`WcnMhiPowerDown`/`WcnTdlsPowerDown` 以及
`ReleaseHardware` 清理也无超时边界。在线 `pnputil /install` 需要停止旧驱动时：

- 旧 driver 已在 Fatal 状态时停止路径必挂；
- 即使健康，在线 `/install` 也可能无限卡住（19.25→19.26、19.27→19.28、
  19.28→19.29 等多次实测）；
- 卡住后 NDis 接口进入 `AdminStatus=Down`（`Disabled`），普通重启有时保留
  该状态，历史上只能长按电源约 10 秒强制冷重启恢复。

### 2.2 19.30–19.34 修复

- `driver.c`：worker 创建前由 D0Entry 持有 `WdfObjectReference(Device)`，
  退出时释放；`WcnStopWorker(Dev, 3000)` 设 `Stop` 并最多等 3 s：
  - 成功：`ObDereferenceObject(Thread)`，继续 `WcnStage8Stop` →
    `WcnMhiPowerDown` → `WcnTdlsPowerDown`；
  - 超时：置 `StopAbandoned=TRUE`、写 `StopAbandoned=1`，D0Exit **直接
    返回成功**，不再触碰硬件/NetAdapterCx；
- `WcnEvtReleaseHardware`：若 `StopAbandoned` 则写 `ReleaseSkipped=1` 并跳过
  `WcnStage7Cleanup`/`WcnDpCleanup`/MMIO `MmUnmapIoSpace`；worker 的 WDF 引用
  保证对象/上下文在 worker 真正退出前不被释放；
- `D0Entry`：若 `Thread != NULL || StopAbandoned` 返回 `STATUS_DEVICE_BUSY`；
- 停止早退：`ce.c`（CE 收包循环）、`mhi.c`（control/data event 循环）、
  `stage7-dp.c`（poll/Drefill 循环）、`stage6.c`、`stage7.c`、`stage8.cpp`、
  `tdls.c` 在 `Dev->Stop` 时立即退出当前循环；
- 19.32+ 在 `Diag` 写入阶段标记：
  `D0ExitStage`、`StopWait`、`StopAbandoned`、`ReleaseSkipped`、`RelStage`、
  `St7Stage`、`DpStage`、`S8Cln`、`PrepStage`、`D0EntStage`。

阶段标记含义（正常终态）：

| 标记 | 终态 | 含义 |
|---|---|---|
| `D0ExitStage` | `5` | 1 开始→2 worker 已停→3 Stage8Stop 完→4 MhiPowerDown 完→5 TdlsPowerDown 完；`0x100` = StopAbandoned 路径直接返回 |
| `StopWait` | `0` | worker 等待返回值（`STATUS_SUCCESS`=0；超时非 0） |
| `StopAbandoned` / `ReleaseSkipped` | 空 | 出现 `1` 表示有界放弃/跳过清理路径被触发 |
| `RelStage` | `5` | 1 进入→2 开始 Stage7Cleanup→3 开始 DpCleanup→4 开始 unmap→5 完成 |
| `St7Stage` | `7` | Stage7Cleanup 子步骤（1→2 HotspotDma→join/secondary/p2p→6 TxDma→7 完成） |
| `DpStage` | `7` | DpCleanup 子步骤（rings→LinkBank→Spt→RxBuffer→Rdp/Wrp→Cookie→7 完成） |
| `S8Cln` | `4` | S8Cleanup（1 进入→2 P2p/Hotspot/TdlsDestroy→3 Secondary→4 完成） |
| `PrepStage` | `2` | PrepareHardware（1 进入→2 映射完成；`0x100` 映射失败） |
| `D0EntStage` | `3` | D0Entry（1 进入→2 线程已建→3 Stage8Ready 成功；`0x83` 失败） |

### 2.3 19.35–19.37 ACPI 中断事件驱动（acpi229，2027-01-01 深夜）

- acpi229 的 `MojitoPcieSsdt.asl` 在 `WCN0._CRS` 增加
  `Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive) { 173 }`
  （`GIC_SPI 141` → GSIV 173）。
- 19.35：`UseInterrupt=1` + 1000 ms 全局等待时 `IntVector=2048`、
  `IrqCount/DpcCount` 增长且 `IsrSpurious=0`，但扫描/关联阶段需要更短的
  控制路径 watchdog，导致 WLAN 一直 Disconnected。
- 19.36：固定 10 ms 等待后 WLAN 自动连接 `Up 2.4 Gbps`、网关 ping 1–4 ms，
  但仍有 100 Hz 轮询。
- 19.37（当前）：未关联阶段 10 ms watchdog，`JoinAuthorized=1` 后改
  1000 ms 仅作兜底（无中断资源旧 SSDT 仍保留 1 ms 回退）；`Diag` 增加
  `UseInterrupt`、`JoinStarted/Associated/Authorized`、`IrqCount/DpcCount/
  WakeCount/TimeoutCount/IsrSpurious`。
- 实机验收：`UseInterrupt=1`、`IntVector=2048`、`JoinAuthorized=1`、
  `IrqCount≈3340`/`DpcCount≈3284`、`IsrSpurious=0`、`WLAN Up 2.4 Gbps`，
  网关 10 次 ping 1–3 ms。详见
  [`../repro/uefi/stages/woa-acpi229-wlan-irq.md`](../repro/uefi/stages/woa-acpi229-wlan-irq.md)。

### 2.4 实机验证（2027-01-01）

- `19.32 → 19.33`：在线任务 `RC=0`，耗时约 4.8 s；`ACTIVE=26.12.19.33`、
  `oem81.inf`、`PNP OK`、WLAN 自动恢复 `Up 2.4 Gbps`。
- `19.33 → 19.34`：在线任务 `RC=0`，约 4.8 s；`ACTIVE=26.12.19.34`、
  `oem82.inf`、`PNP OK`、WLAN 自动恢复 `Up 2.4 Gbps`。
- `pnputil /restart-device ACPI\HMRW7861\0`：多轮 `RC=0`（4–15 s），
  WLAN 自动重连；终态标记均为
  `D0ExitStage=5 StopWait=0 ReleaseSkipped=<空> RelStage=5 St7Stage=7 DpStage=7 S8Cln=4 PrepStage=2 D0EntStage=3`。
- 一次 `19.30 → 19.31` 早期测试仍出现 `pnputil` 挂住 >78 s（当时旧版只有
  `D0ExitStage=5 StopWait=0` 标记，无 `RelStage/St7/Dp/D0Ent` 细粒度标记；
  结束 `pnputil` 并正常重启恢复）。后续带全标记的连续在线更新/设备重启
  回归未复现；保留这些 `Diag` 标记用于下次若复现时直接定位。

## 3. 更新场景速查

### 场景 A：cleanroom / 维护窗口重装（仍是最稳妥）

按 [`repro/woa/cleanroom-26300/README.md`](../repro/woa/cleanroom-26300/README.md)
正常流程执行：

```bash
CONTROL_CENTER_OUT=/path/to/control-center-publish-out \
  bash repro/woa/build_all.sh <YARP_ROOT> <OUT>
bash repro/woa/cleanroom-26300/src/stage_external.sh <OUT>/deploy \
  --erhai-pack /path/to/ErhaiPack \
  --gpu-fw /path/to/gpu-fw --wcn-fw /path/to/wcn-fw --bt-fw /path/to/bt-fw \
  --sensors-exe /path/to/qcom_sensors.exe --devcon /path/to/devcon.exe
# 装好 Windows 后：
powershell -NoProfile -ExecutionPolicy Bypass \
  -File C:\Windows\Temp\deploy\scripts\install_all.ps1 -Phase Stage
# 重启由 PnP 绑定新 qcom_wlan
```

### 场景 B：已装系统在线更新（19.34 起已验证可用）

1. 构建新包（`build_all.sh --only qcom_wlan`），确认 `.sys`/`.inf` 签名有效；
2. 上传到 `C:\Windows\Temp\qcom_wlanNN\pkg`；
3. 设备端重新生成并签名 catalog：
   `New-FileCatalog -Path pkg -CatalogFilePath qcom_wlan_unsigned.cat -CatalogVersion 2.0`
   → `Set-AuthenticodeSignature`（`C:\Windows\Temp\deploy\certs\mjt.pfx`，口令
   `mojito`）→ 覆盖 `pkg\qcom_wlan.cat`；用 `Get-AuthenticodeSignature` 确认
   `sys`/`cat` 都是 `Valid`；
4. 先 `pnputil /add-driver <inf>`（仅入 DriverStore）确认 `RC=0`；
5. 再通过**独立 SYSTEM 计划任务**执行：
   `pnputil /add-driver <inf> /install`（或 `pnputil /restart-device
   ACPI\HMRW7861\0` 做不改包的重启验证），等待其返回；通常 4–15 s；
6. 检查 `Get-PnpDeviceProperty` 的版本/`InfPath`、`Get-NetAdapter -Name WLAN`
   为 `Up`、`Diag` 终态标记（§2.2）；WLAN 通常数秒内自动重连；
7. 若 `pnputil` 超过约 30 s 仍未返回，记录 `Diag` 全部标记后结束 `pnputil`，
   再正常重启；超时放弃路径（`StopAbandoned=1`）是安全兜底，下一代标记会
   指出残留卡点。

### 场景 C：Windows Update / 系统升级之后

- 普通 Windows Update 不会主动替换自签名 `qcom_wlan`；若更新后 Wi‑Fi 异常，
  先查活动版本/绑定是否仍为 `oem89.inf`，必要时按场景 A 重新 cleanroom 带入。
- 发生异常先读 `Diag` 标记：`StopAbandoned`/`ReleaseSkipped` 存在表示走了
  有界放弃路径；`RelStage/St7Stage/DpStage/S8Cln/PrepStage/D0EntStage` 可定位
  停在清理还是新实例启动。

### 场景 D：意外触发后的恢复（WLAN 显示 Disabled）

1. 先查 `Get-Process pnputil`；若仍残留则结束它；
2. 普通重启（开始菜单 → 重启）通常即可恢复 `WLAN Up 2.4 Gbps`；
3. 只有普通重启后仍为 `Disabled` 才按旧流程用长按电源约 10 秒强制冷重启；
4. 不要用 `netsh interface set interface admin=enable`（历史上曾导致卡死）；
   不要 `pnputil /disable-device ACPI\HMRW7861\0`；
5. link 本身不响应时（USB 存在但 RPC 超时）：先确认 host 端没有残留
   `mojitolink.py` 进程占用接口，再检查 `C:\Windows\Temp\mojito_link.log`。

## 4. 更新后的验收清单

- `DEVPKEY_Device_DriverVersion` / `DEVPKEY_Device_DriverInfPath` 指向预期版本
  （当前基线 `26.12.19.37` / `oem89.inf`），PNP `OK`、无异常设备；
- `Get-NetAdapter -Name WLAN`：`Status=Up`、`AdminStatus=Up`、约 `2.4 Gbps`
  （或对应链路速率），SSID 自动重连；
- 无残留挂起 `pnputil` 进程；
- `HKLM\SYSTEM\CurrentControlSet\Services\qcom_wlan\Diag` 中确认
  `D0ExitStage=5`、`StopWait=0`、`RelStage=5`、`St7Stage=7`、`DpStage=7`、
  `S8Cln=4`、`PrepStage=2`、`D0EntStage=3`，且无 `StopAbandoned`/`ReleaseSkipped`
  （出现时记录有用定位信息）；acpi229 下另确认 `UseInterrupt=1`、
  `IntVector=2048`、`JoinAuthorized=1`、`IrqCount/DpcCount` 随流量增长、
  `IsrSpurious=0`；
- 网关 ping 正常；需要时用主路由外网镜像测下载（160 MHz 参考 ~30 MB/s）。

## 5. 变更纪律

- `qcom_wlan` 改动仍通过 `repro/woa/wcn/qcom-wlan/` 源码提交；当前基线
  `26.12.19.37`（`src/version.h`、`src/kmdf/qcom_wlan.inx` 同步）；
- 之后每次改动重新构建并保留旧 `deploy/pkg_wlan` 与设备端旧 DriverStore 包
  作为回滚；在线更新按场景 B 执行独立任务并核对 `Diag` 标记；
- 本文与 `repro/woa/wcn/qcom-wlan/README.md`、`repro/woa/wcn/README.md`、
  `docs/status.md`、[`审计-2026-12-31-可复现性.md`](审计-2026-12-31-可复现性.md)
  同步维护。
