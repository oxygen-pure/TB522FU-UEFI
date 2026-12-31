# WOA `qcom_wlan` 更新流程与在线更新规避说明（2026-12-28）

> 适用于本机 TB522FU WOA（Windows 11 ARM64 26300，Plan B 纯 WOA / acpi221）
> 的开源 Wi‑Fi 驱动 `qcom_wlan`（WCN7861）。目标：日后更新驱动时不再触发
> “`pnputil /install` 卡停旧驱动 → 重启后 WLAN 显示 Disabled”的已知陷阱。

## 1. 铁律（今后所有更新都按这个来）

1. **禁止对正在运行的 WLAN 在线执行 `pnputil /add-driver qcom_wlan.inf /install`**。
   `Get-NetAdapter -Name WLAN` 为 `Up` 或 `qcom_wlan` 服务正在运行时，不要用
   `/install`、`Update-Driver`、`pnputil /restart-device ACPI\HMRW7861\0` 等
   会触发“停止旧驱动”的动作。
2. **`qcom_wlan` 的更新统一经 cleanroom 首启/Stage 流程带入**：
   `build_all.sh` 构建 → `stage_external.sh` 保留 `deploy/pkg_wlan/` →
   `install_all.ps1 -Phase Stage` 只用 `pnputil /add-driver` 把包放进
   DriverStore → 重启时由 PnP 绑定新驱动。此时旧 `qcom_wlan` 尚未启动，
   不会走在线停止路径，也不会留下 Disabled 状态。
3. **日常使用、普通重启、Windows Update 其他组件不会触发该问题**；
   该陷阱只来自“运行中在线替换 `qcom_wlan`”。当前设备已固定为
   `qcom_wlan 26.12.19.29`（`oem77.inf`）；DriverStore 仍保留早期测试包
   `oem25`、`oem73`–`oem76` 等（回滚/历史用，可用 `pnputil /enum-drivers`
   核对并按需清理；当前活动绑定为 `oem77.inf`）。

## 2. 为什么必须规避（已实机观察）

- `qcom_wlan` 的停止/卸载收尾路径（`WcnEvtD0ExitPreInterruptsDisabled` 等
  worker 线程等待 + NetAdapterCx/MHI 收尾）在 Windows 要求的时间内可能不返回，
  `pnputil /install` 就无限停在“停止旧驱动”。
- 实机补充（2026-12-31）：旧驱动已经处于掉线后 **Fatal** 状态时，停止路径必挂
  （19.25→19.26 实测，只能强制冷重启恢复）；旧驱动健康时，独立计划任务
  `/install` 可能成功返回 RC=0（19.24→19.25、19.26→19.27 实测，WLAN 短暂
  Disabled 后恢复），但这仍属应急手段，不改变“禁止在线 /install”的规避规则。
- 强制结束 `pnputil` 后，NDIS 接口已处于 `AdminStatus=Down`（`Disabled`）；
  普通重启会保留这个状态，所以重启后 WLAN 仍显示 Disabled。
- **长按电源键约 10 秒强制断电重启**可清掉该状态，新驱动会正常启动并连接。
- 这不是 `qcom_wlan` 的 Wi‑Fi 收发缺陷，也不是每天都会发生的故障；它是
  **在线更新流程**的缺陷。驱动 Stop 路径本身尚未改代码根治（需要再做一版
  并反复在线更新验证），因此现阶段从流程上彻底规避。

## 3. 日后更新场景速查

### 场景 A：新 cleanroom / 维护窗口重装（推荐，已验证）

按 [`repro/woa/cleanroom-26300/README.md`](../repro/woa/cleanroom-26300/README.md)
正常流程执行即可：

```bash
# 1) 构建（自动包含最新开源 qcom_wlan，输出 deploy/pkg_wlan）
CONTROL_CENTER_OUT=/path/to/control-center-publish-out \
  bash repro/woa/build_all.sh <YARP_ROOT> <OUT>

# 2) 放入外部输入；stage_external 会保留 build_all 的 pkg_wlan
bash repro/woa/cleanroom-26300/src/stage_external.sh <OUT>/deploy \
  --erhai-pack /path/to/ErhaiPack \
  --gpu-fw /path/to/gpu-fw --wcn-fw /path/to/wcn-fw --bt-fw /path/to/bt-fw \
  --sensors-exe /path/to/qcom_sensors.exe --devcon /path/to/devcon.exe

# 3) 装好 Windows 后（首次进入桌面）
powershell -NoProfile -ExecutionPolicy Bypass \
  -File C:\Windows\Temp\deploy\scripts\install_all.ps1 -Phase Stage
# 重启：PnP 绑定新 qcom_wlan；随后 -Phase Devices + configure_cleanroom.ps1
```

关键点：

- Stage 阶段只 `pnputil /add-driver`（**不带 `/install`**），不要手工补
  `pnputil /install qcom_wlan.inf`。
- 若只是更新驱动，仍建议把新 `pkg_wlan` 放进下一次 cleanroom 部署树，在
  cleanroom 的 Stage/首启窗口完成；不要在已联网的桌面在线替换。
- `qcom_wlan` 源码/构建规则仍按 [`repro/woa/wcn/qcom-wlan/README.md`](../repro/woa/wcn/qcom-wlan/README.md)；
  版本号、DriverVer、签名 catalog 由 `build_all.sh`/cleanroom 自动处理。

### 场景 B：已有 Windows 设备，需要单独更新 `qcom_wlan`

**当前没有已验证的“已装系统上免重装、免冷重启”的安全在线更新路径。**
按流程优先选择：

1. 把更新纳入下一次 cleanroom / 维护窗口（场景 A）；或
2. 使用离线维护环境（WinPE/干净系统）在 `qcom_wlan` 未加载时安装新包，
   再启动 Windows 绑定；不要在正常桌面上在线 `/install`。

如果确实无法走上述路径、且必须在这台已运行的设备上换包，只能按下面的
**应急流程**操作（需要人在设备旁，准备强制冷重启；不要把它写成自动更新）：

1. 先确认新包来自 `build_all.sh` 且签名/catalog 有效；备份/记录当前版本
   （当前基线 `26.12.19.29`、`oem77.inf`）。
2. 把新包放到 `C:\Windows\Temp\qcom_wlanNN\pkg`；用设备上的 `New-FileCatalog
   -CatalogVersion 2.0` + `Set-AuthenticodeSignature`（`deploy\certs\mjt.pfx`，
   口令 `mojito`）重签 catalog。
3. **在独立进程/计划任务里**启动 `pnputil /add-driver <inf> /install`，不要
   让 MojitoLink 的同步 `exec` 等它（避免主机超时断开、MojitoLink 回包卡住）。
4. 轮询 `Win32_PnPSignedDriver` / `DEVPKEY_Device_DriverVersion` 直到绑定版本
   变为新版本（通常几秒）；若 `pnputil` 仍挂着，结束它。
5. 此时 WLAN 可能显示 Disabled；**不要**反复执行
   `netsh interface set interface admin=enable`、`Enable-NetAdapter` 或
   `pnputil /restart-device`（已知无效或会卡住）。
6. 插上充电器，长按电源键约 10 秒强制冷重启；开机后确认 WLAN 自动 `Up`
   并连接 `ImmortalWrt`。
7. 按第 4 节验证。此流程已在 19.21→19.23→19.24 更新中实战走通，但会丢失
   一次正常关机并需要物理按键，因此仅作为应急，不作为常规流程。

### 场景 C：Windows Update / 系统升级之后

- 普通 Windows Update 不会主动更新自签名 `qcom_wlan`；若更新后 Wi‑Fi 异常，
  先查驱动版本/绑定是否仍是 `oem77.inf`，必要时按场景 A 重新 cleanroom 带入。
- 不要为了“回退”或“重装”对运行中的 WLAN 在线 `/install`；用 cleanroom
  的 Stage 包覆盖部署树后重装，或走场景 B 应急流程。
- 任何更新前保留当前 `deploy/pkg_wlan`（19.29）与 cleanroom 产物；旧
  DriverStore 测试包按需清理，当前绑定与回滚包以 `pnputil /enum-drivers`
  核对（当前基线 `oem77.inf`）。

### 场景 D：意外触发后的恢复（WLAN 显示 Disabled）

1. 插上充电器（强制冷重启需要电量）；
2. 长按电源键约 10 秒强制断电重启；等待 link 回来（`1209:8752` 偶尔需几十秒）；
3. `Get-NetAdapter -Name WLAN` 应恢复 `Status=Up`、`AdminStatus=Up`、
   `LinkSpeed` 约 `2.4 Gbps`（160 MHz；80 MHz 约 `1.2 Gbps`）；
4. 若仍为 Disabled：确认 PnP 状态（`CM_PROB_NONE`/`OK`）；不要用
   `netsh admin=enable`（曾导致卡死）；必要时按场景 A 重新 cleanroom 恢复。
5. link 本身不响应时（USB 1209:8752 存在但 RPC 超时）：多半是 host 端
   MojitoLink 客户端超时断开；避免长耗时同步命令，必要时强制重启。

## 4. 更新后的验收清单

- `Get-PnpDeviceProperty -InstanceId 'ACPI\HMRW7861\0' -KeyName DEVPKEY_Device_DriverVersion`
  与 `DEVPKEY_Device_DriverInfPath` 指向预期版本/包（当前基线
  `26.12.19.29`、`oem77.inf`）；
- `Get-NetAdapter -Name WLAN`：`Status=Up`、`AdminStatus=Up`、`LinkSpeed` 约
  `2.4 Gbps`（160 MHz HE）；
- `Get-Process pnputil` 无残留挂起进程；
- 网关 ping 正常；用主路由外网镜像或同网段主机测下载（160 MHz 参考值：
  清华镜像约 30 MB/s）；
- 若更新包含功能改动，按对应驱动 README 的验证项补测。

## 5. 变更纪律

- 今后修改 `repro/woa/wcn/qcom-wlan/` 后，**只走 `build_all.sh` → cleanroom
  `Stage` 路径**发布/安装；不要在设备运行 WLAN 时现场 `/install`。
- 若将来要实现“在线更新也能正常停止旧驱动”，需要单独修改 `src/driver.c`
  Stop 路径（当前未做），把旧驱动停止做成可超时返回、可复查，并重新做
  多轮在线更新回归后才可解除本规避规则。
- 本文与 `docs/交接-2026-12-28-woa.md`、`docs/status.md`、
  `repro/woa/wcn/qcom-wlan/README.md` 同步维护。
