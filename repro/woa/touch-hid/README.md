# Windows 11 已安装系统的 NT36536 HID 触摸驱动（KMDF + VHF）

**状态：2027-01-02 标准化第 1 项——`mojito_touch` 1.3.30.3 增加标准 KMDF 控制设备
`\\.\MojitoTouch`（`\Device\MojitoTouch`，`\DosDevices\MojitoTouch` 符号链接；控制设备
不支持 `WdfDeviceCreateDeviceInterface`，不声明设备接口 GUID）：请求状态
`ModeSwitchSeq`/`PenWant`/`PenArm` 由驱动共享状态持有，用户态通过
`IOCTL_MOJITO_TOUCH_QUERY`（`0x222400`）、`IOCTL_MOJITO_TOUCH_BUMP_MODE`
（`0x222404`）、`IOCTL_MOJITO_TOUCH_SET_PEN`（`0x222408`）访问（共享 ABI 头
`repro/woa/include/mojito_touch_api.h`）；`MojitoRefreshApply` 优先走 IOCTL、旧注册表
路径保留为兼容回退，worker 继续把状态/遥测镜像到 `Status` 并采纳旧工具写入。
1.3.30.0（`2e8db17a…`，307,736 B，`oem17.inf`）已实测 query/bump/setpen、helper 走
IOCTL、触摸 `FrameBad=0`/`FwRecoveryCount=0`；1.3.30.1（`42b0e15e…`，`oem18.inf`，
增加启动读取 `PenArmAck`）重启后实测 `PenArmAck=3` 与注册表一致、`ControlDeviceStatus=0`/
`ControlApiVersion=1`，但 `WdfDeviceCreateDeviceInterface` 返回 `0xC0000010`；1.3.30.2
移到 `WdfControlFinishInitializing` 之后仍同错；1.3.30.3（`274e9312…`，`oem20.inf`）
移除该 device interface 调用与 GUID 声明、仅保留符号链接并删除旧 `ControlInterfaceStatus`；
重启后实测 `oem20.inf` 加载、`ControlInterfaceStatus` 已删除、`Phase=frames-valid`、
`FrameBad=0`、`FwRecoveryCount=0`、`PenArmAck=3`、`CrsMode=1`/`CrsCount=2`。更早的 1.3.29.2 记录保留如下：**

**2027-01-02 实机部署 1.3.29.2（Windows 11 26300 cleanroom，绑定
`oem16.inf`）：在 1.3.29.1 基础上把 TLMM GPIO 页映射改为消费/校验 ACPI TCH0
`_CRS` 的 translated memory windows（`CrsCount=2`、`CrsMode=1`；无 `_CRS`
的旧固件保留 fallback）；实机 `pnputil /add-driver /install` 与
`pnputil /restart-device ACPI\MJT3653\0` 通过，`Phase=frames-valid`、
`FrameBad=0`、`FwRecoveryCount=0`。**
1.3.29.1（2027-01-02）：D0Entry 的 VHF/系统线程失败清理
（失败时恢复引脚、解除 TLMM 映射并写 `Phase=vhf-failed/thread-failed`，
避免 PnP/Power 重试路径泄漏资源）。
1.3.29.0（2026-12-31 实机部署 1.3.29.0（Windows 11 26300 cleanroom，绑定
`oem69.inf`）：在 1.3.28.0 基础上增加原生刷新模式切换 WDT 抑制
（`ModeSwitchSeq` + 200 tick hold + 连续 FD/FE 阈值 10→40），修复系统设置/
控制中心切 120/30/144 时触摸固件误判 WDT 并重下固件（`FwRecoveryCount`
增长）；切档实测 `FwRecoveryCount` 保持 0。**
1.3.28.0（2026-12-30 深夜，绑定 `oem66.inf`）在 1.3.25.0（`Status\PenArm` 重使能）基础上修复 144Hz 启动
笔命令触发的 FD/FE WDT 回归并稳定首次拿笔：增加 `PenWant` 门控（仅 120Hz
使能笔引擎，144Hz 启动/切换时主动关笔扫描与 support_pen）、`WorkerSeq`
重启感知、规范化双扫描臂序列和 120/144 切换后的笔状态复位。用户重启
1.3.28 后实测触摸稳定、第一次拿笔即可书写、放回磁吸自动恢复 144Hz。
1.3.24.0 笔尾/橡皮、1.3.15.0 触摸上报修复均经用户实机确认。**
2026-12-22 官方 26300 cleanroom 中 1.2.0.0 随 WinPE 镜像注入离线系统，
OOBE 后触控正常（用户确认）；2026-12-23 在 1.3.11.0 上增加 NT36536 手写笔
（Report ID 4）支持，**120Hz 硬件时序下用户实测可用**；144Hz 下 TDDI 不
产生笔帧（OEM Android 全局手写笔模式本身会强制降到 120Hz，见下文）。 2026-12-25
的 1.3.15.0 修复触摸 HID 的 ContactCount/ScanTime（见“2026-12-25 触摸上报
修复”）。Windows 11 Pro 26200 ARM64 安装到 UFS
21 号分区后，通过 acpi182 的 ACPI 设备
`MJT3653` 绑定本驱动；桌面触控与多点触控正常。2026-12-21 修复了空闲
约 10 秒后触摸芯片进入 `FD/FE` 固件 WDT 状态、触发约 9–10 秒固件
重下载导致的触控卡住问题（见“2026-12-21 空闲卡顿修复”一节）。

本目录是 **已安装 Windows** 使用的正式 PnP 驱动源码；WinPE 安装阶段的
WDM + `SendInput` relay 驱动仍保留在 [`../touch-winpe/`](../touch-winpe/README.md)
作为历史阶段，不加载本驱动。

## 文件

| 文件 | 说明 |
|---|---|
| `src/mojito_touch.c` | KMDF 1.33 函数驱动 + VHF HID digitizer：TLMM GPIO48-51 bitbang SPI（QUP1 SE4 引脚）、GPIO161 reset、GPIO162 falling-edge IRQ；启动时复位并下发内嵌 NT36536 固件（`novatek_ts_38_new_fw.bin` 由 `make_fw.py` 生成，仓库不含固件字节）；空闲时不轮询 EVENT_BUF，仅在 GPIO162 下降沿中断时读帧（TB522FU 变体 109 字节报告）；HID 报告描述符含 10 指触摸（Report ID 1、ID 2、ID 3）与手写笔 Digitizers Pen（Report ID 4），坐标 0..3839 / 0..2559 横屏映射；笔块 `point_data[66..79]`、压力 0..4095、tilt ±60° |
| `src/mojito_touch.inf` | `Class=HIDClass`，匹配 `ACPI\MJT3653`，`LowerFilters="vhf"`，`KmdfLibraryVersion=1.33`，服务 `mojito_touch`（并声明 inbox `vhf` 服务）；`DriverVer 01/02/2027,1.3.30.3` |
| `src/build.sh` | 用 WDK/SDK 头文件与 clang-19/lld-link 构建，`/entry:FxDriverEntry`，链接 `wdfdriverentry.lib wdfldr.lib vhfkm.lib`，自签 `.sys` 并生成签名 `.cat`；支持 `UNSIGNED_CAT=<Windows New-FileCatalog v2 产物>` 用 `sign_windows_cat.py` 重签（`build_all.sh` 用 `TOUCH_UNSIGNED_CAT` 传入） |
| `../include/mojito_touch_api.h` | 用户/内核共享的 `\\.\MojitoTouch` IOCTL 编号与 `MOJITO_TOUCH_QUERY`/`MOJITO_TOUCH_PEN_CTL` 结构 |
| `src/vhf_compat.S` | ARM64 MSVC `/GS` 与 interlocked 兼容辅助函数 |

## 驱动模型与要点

- 设备节点由 UEFI 产品固件 DSDT 提供（acpi182）：
  `Device (TCH0)`，`_HID "MJT3653"`、`_UID 0`、`_S0W 3`、`_STA 0x0F`，
  `_CRS` 声明 TLMM 0xF130000/0x4000（GPIO48-51）与 0xF1A1000/0x2000
  （GPIO161/162）。
- 启动路径：KMDF `EvtDeviceD0Entry` 映射 TLMM 并配置 6 个引脚 → `VhfCreate`
  创建虚拟 HID 设备 → 启动系统线程；工作线程复位触摸 IC、下载固件、读
  `EVENT_BUF` 帧并调用 `VhfReadReportSubmit`。`EvtDeviceD0Exit` 停线程、
  删除 VHF、恢复引脚、解除映射。
- **与 WinPE 版的关键区别**：
  - 驱动是真正的 PnP 函数驱动（`WdfDriverCreate` + `FxDriverEntry`），
    不再是自建设备对象；这正是 VHF `VhfCreate` 能在已安装 Windows 中成功
    的前提（WinPE 非 PnP 设备上 `VhfCreate` 返回 `0xC000000D`）。
  - 已安装系统里 Windows 持续刷新显示，驱动不再映射/写 UEFI GOP
    framebuffer（WinPE 版的 7 色状态标记和右下角 tick 像素关闭），避免与
    Windows 显示栈争用。
  - INF 改用 `[Mojito_Install.NTarm64]` 节并声明 `vhf` 服务；测试签名证书
    由 ufs28 离线导入 ROOT/TrustedPublisher/TestSignRoot，BCD 开启
    `testsigning`/`nointegritychecks`。
- 固件下载与 WDT（`0xFD/0xFE` 帧）恢复逻辑沿用 WinPE 验证过的 UART/SPI
  时序；驱动状态写到
  `HKLM\SYSTEM\CurrentControlSet\Services\mojito_touch\Status`
  （`Phase`、`VhfCreateStatus`、`FrameCount/Ok/Bad`、`TouchFrames`、
  `VhfReports`、`FwDownloadStatus/Attempts/Recoveries`、`FwVer`、`IrqEdges` 等）。

## 2026-12-21 空闲卡顿修复

**现象与根因排查**

- 旧版 ufs28 驱动（1.1.0.0）的工作线程每 8 ms 无条件轮询 `EVENT_BUF`，
  并且按通用 NT36536 变体读取 122 字节 SPI（`CTP_SPI_READ(121)`）。
- 实测空闲约 10 秒后芯片开始连续返回 `0xFD`（或 `0xFE`）帧；驱动按
  WDT 恢复流程复位并重下载 253,952 B 固件，位操作 SPI 下每次约
  9–10 秒；之后约 10 秒再次进入 `FD`，形成约 20 秒周期。用户感知为
  触控卡住、要等一阵/多点几次。关闭恢复后芯片停留在 `FD/FE`，触控
  完全不响应；连续触摸期间（58 秒）不会进入该状态。
- 单纯把报告长度改为 TB522FU 的 109 字节（总 SPI 110 字节）、
  调整 `reset_clear_len=7`/`crc_enable_len=3`、去掉每帧重复 set-page，
  在持续 8 ms 轮询下仍会在空闲后进入 `FD/FE`；即使在空闲时完全停止
  读 60 秒，再连续读取 9 帧后也会进入 `FE`。因此问题与**空闲时持续
  轮询 EVENT_BUF** 相关，而不是单次读长度本身。

**修复**

1. **改中断驱动**：配置 TLMM GPIO162 为下降沿中断
   （`INTR_CFG=0x31B`：raw status、falling edge、polarity=1、target
   APSS、enable；`INTR_STATUS` 位于 +0x0C，bit0 置位后写 0 清除）。
   工作线程空闲时不发 SPI 读，只有 `INTR_STATUS` 置位时才读取一帧；
   收到松手帧后中断停止，不再轮询。
2. **按 TB522FU 变体读帧**：`report_len=109`，`BbXfer` 共 110 字节、
   从 `rx[2..]` 复制 108 字节到 `point_data[1..108]`；进入循环前只做
   一次 `NvtSetPage(EVENT_BUF)`，循环中不再每帧重设 page（与 Linux/
   原厂中断路径一致）。
3. **按变体下发启动命令**：`reset_clear_len=7`、`crc_enable_len=3`
   （`clear[7]={0x60,0x00}`、`crc[3]={0x50,0xAE}`）。
4. **保留并完善 WDT 恢复**：首次检测到 >10 帧 `FD/FE` 即可恢复
   （不再被初始帧计数阈值延迟）；恢复前向 VHF 提交松手报告、恢复后
   重设 `EVENT_BUF` page 并清除 GPIO162 中断状态，避免恢复后遗留
   粘住的触点或旧中断。

**验证（2026-12-21，acpi217 + qcom_gpu 144v14，3840×2560@144）**

- 部署 `oem29.inf`（DriverVer `12/21/2026,1.2.0.0`）后：空闲约 2 分钟
  计数器完全不变（`FrameCount=832/FrameOk=832/FrameBad=0/FwRecoveryCount=0`），
  之后第一次触摸正常响应；连续触摸统计
  `FrameCount=1280/FrameOk=1280/FrameBad=0/TouchFrames=1273/VhfReports=1278/FwRecoveryCount=0`；
  松手后中断与帧计数停止，无粘键。
- 重启 Windows 后仍自动绑定 `oem29.inf` / `1.2.0.0`，
  `ACPI\MJT3653\0` Status=OK，`Win32_VideoController`=144Hz，
  `Mojito Refresh` 服务 Running。重启后早期使用中记录到一次恢复事件
  （`FwRecoveryCount=1`/`FrameBad=10`），用户确认当时触控正常；随后
  空闲 3 分钟计数稳定，空闲后首次触摸正常（`TouchFrames` 1226→1544、
  `FrameOk` 1270→1590，`FrameBad`/`FwRecoveryCount` 未再增加），
  松手后计数停止。

## 2026-12-23 手写笔支持（1.3.11.0）

**协议与 HID 映射**

- NT36536 报告在 `point_data[66..79]` 带 14 字节笔数据；`point_data[66]==0x01`
  时有效：raw X=`67<<8|68`、raw Y=`69<<8|70`、pressure=`71<<8|72`、
  tiltX=`73`、tiltY=`74`（int8）、distance=`75<<8|76`、btn1=`77&1`、
  btn2=`(77>>1)&1`，`0xFF` 表示无笔。坐标与触摸同一控制器坐标系：
  `displayX = rawY/10`、`displayY = (25599 - rawX)/10`。
- VHF HID 描述符在原触摸集合后增加第二个顶层 Digitizers/Pen 集合，
  Report ID 4（10 字节）：Flags（bit0 Tip Switch、bit1 In Range、bit2
  Barrel Switch、bit3 Secondary Barrel）、X/Y 16-bit、Tip Pressure、
  X/Y Tilt。Windows 枚举为 `HID-compliant pen`；按键先不处理（OEM 私有
  功能与蓝牙耦合复杂）。
- 控制命令：启动/固件重下后先发 `0x7B=0x01`（Host Cmd `0x50`，support_pen
  mailbox），约 2 秒后再发一次 `0x7B=0x01`，等 200 ms 后发
  `0x7F 0x10`（EXT PEN_SCAN_ON）；工作线程约每 3 秒重发 scan 命令，
  WDT 固件重下后自动重新走延迟使能流程。GPIO161 reset 脉冲已从驱动路径
  移除（不触碰共享 TDDI/面板状态）。

**刷新率限制（OEM 说明）**

- 手写笔只在 **120Hz 硬件时序**下产生笔帧；120Hz 下记录到
  `PenFrames=366 / PenReports=371`（rawX/rawY 映射、悬停 distance=1、
  落笔 pressure>0 均正常）。
- 144Hz 硬件时序下命令被固件确认消费（PenScan/Enable post=0x00），但
  完全没有笔帧。**OEM 在 Android 系统说明中明确写明：开启全局手写笔
  功能时刷新率会下调到 120Hz**——这是 TDDI/固件设计约束，不是 Windows
  驱动缺陷。尝试在 144Hz 下把垂直消隐从 80 行扩展到 300 行（配 PLL
  改频或压缩水平消隐至 56 行）都导致面板花屏/TDDI 失效，已放弃，不要
  在 144Hz 下重复该实验。
- Windows 默认由 UEFI 继承 144Hz；**2026-12-30 起**由 `MojitoRefreshApply.exe`
  做笔优先自动切换（拿起笔/触膜活动 → 120Hz，并写 `Status\PenArm` 让本驱动
  重发 `0x7B`+`0x7F 0x10`；放回磁吸 → 恢复用户档位 144）；也可在
  `Mojito 控制中心` 显示页手动选 120Hz。30/60/90/144Hz 下 TDDI 仍不产生
  笔帧；详见 [`../refresh/README.md`](../refresh/README.md)。

**1.3.11.0 清理与验证**

- 去掉诊断期每帧写 `Status` 注册表与 `PenEcho/PenPost` 等临时字段，
  恢复每 32 帧写一次状态；保留 `PenFrames/PenReports/PenScanStatus/
  PenEnableStatus` 等少量排查计数。
- 2026-12-23 实机安装并重启绑定 `oem29.inf` / 1.3.11.0（`ACPI\MJT3653\0`
  OK）；120Hz 下手写笔功能沿用 1.3.10.0 已验证代码（用户确认 1.3.10.0 下
  “120 下笔正常”），1.3.11.0 仅移除诊断写入；重启后初始化状态
  `PenScanStatus=0x100`、`PenEnableStatus=0x100`、`PenDeferredDone=1`。
  构建产物：`mojito_touch.sys`（签名后 297,496 B）sha256
  `dcd0a3cbaff80482f2a3633f37ee16da94877d61bd11aecfe089d1c7a73257da`，
  `mojito_touch.inf`（DriverVer 12/23/2026,1.3.11.0）。

## 2026-12-25 触摸上报修复（1.3.15.0）

**根因与修复**

- Windows Touchscreen HID 规范要求 `Contact Count` 表示**该帧上报的全部
  contact record 数量（包括 TipSwitch=0 的抬起 record）**。旧代码只填
  active 数量：单指抬起帧为 `ContactCount=0` 却带一个 TipSwitch=0 record，
  不符合规范；触摸按住/抬起/快速点击与双击事件因此不可靠（用户反馈手指
  不能双击打开应用、部分场景卡手，而手写笔正常）。改为
  `rep.ContactCount = (UCHAR)out`（active + 明确释放的旧 contact 数）。
- `Scan Time` 原来是伪递增每帧 +80（8 ms）；现在用
  `KeQueryPerformanceCounter` 计算真实帧间隔（100 µs 单位，16-bit 回绕），
  符合 Windows HID digitizer 的相对时间语义。
- 增加 `PenNonFF/PenDbg0/PenDbg1` 诊断计数（非 0xFF 笔块及前 8 字节），
  用于后续 90/60/30 Hz 笔帧排查；默认每 32 帧写入一次 `Status`。
- **不要缩短 IRQ 轮询到 2 ms/4 ms**：1.3.12/1.3.14 把 worker 改成更短的
  等待并用立即检查 IRQ 状态，空闲一段时间后触摸固件进入 FD/FE 看门狗
  状态（`FrameBad` 快速增加、`FwRecoveryCount` 递增），约 2 分钟仍卡在
  128 帧；恢复原 8 ms 等待/清理顺序后 1.3.13/1.3.15 稳定。该 TDDI 的
  EVENT_BUF 读取节奏不能随意加快。

**验证状态**：1.3.15.0 已通过 `pnputil /add-driver ... /install` +
`/restart-device ACPI\MJT3653\0` 在 26300 实机绑定（`oem19.inf`，
`DEVPKEY_Device_DriverVersion=1.3.15.0`，设备 OK）；用户实测触摸正常（双击/
跟手问题解决）。90/60/30 Hz 手写笔暂未支持，用户确认短期不跟进。产物指纹：
- `mojito_touch.sys`（签名后 298,008 B）sha256
  `ab01928e016178d04382aac10fc10a7e0190458f34055b686d684503ce2793cd`
- `mojito_touch.inf`（DriverVer 12/25/2026,1.3.15.0）sha256
  `659c76f844403f54dbc53ff741fc0a1d86ff48fd45764ae0531a7f3ffb82ec43`
- `mojito_touch.cat` 重新签名会变；设备端用 Windows `New-FileCatalog
  -CatalogVersion 2.0` + `Set-AuthenticodeSignature` 生成并签名后安装。
- 旧 1.3.11.0 记录：`mojito_touch.sys` 297,496 B
  `dcd0a3cbaff80482f2a3633f37ee16da94877d61bd11aecfe089d1c7a73257da`。

## 2026-12-29 手写笔电量/ID 遥测（1.3.17.0 → 1.3.18.0）

- `point_data[66..79]` 笔块中 `[78]` 为笔电量字节（0..100），`[79]` 为
  14 字节块校验和；格式 `0x01` 时驱动记录 `PenBattery` / `PenAuxByte`。
  实机（原装磁吸手写笔）`PenFrames=408`，`PenBattery=100`（100%）；
  压力 2171、倾斜等报告均正常；`PenAuxByte=0xFA`。
- 格式 `0xF1` 的笔 ID 报告（`[67..73]` packed sn/vid/pid、`[75]` type）
  记录 `PenIdValid/PenIdType/PenIdVid/PenIdPid/PenIdSn/PenIdSeen`；当前
  笔返回 `type=6, VID=0xFFFF, PID=0xFFFF, SN=0x3FFFFF`（占位/空数据，
  尚未取得真实笔型号，保留字段后续排查）。格式 `0xF0` MAC 未解析。
- 1.3.18.0 在 worker 启动时清零 `PenFrames/PenReports/PenBattery/PenAuxByte/
  PenId*` 并写回 Status，避免重启后 app 读到上一次会话的旧电量。
- 这支原装磁吸笔**没有实体侧键**；`PenButtons` 低两位在实测中恒为 0。
  `point_data[77]` 高 6 位 `touch_info` 记录为 `PenTouchInfo`，但常规书写/
  笔尾划屏期间实测恒为 8（未发现笔身滑动/捏合变化）。在 `Mojito 控制中心`
  手写笔页显示笔尖/笔尾帧数、最近压力/倾斜、笔身传感原始字节/`touch_info`、
  电量，并提供 120 Hz / 144 Hz 一键切换。
- 构建产物（Linux 交叉构建，PE timestamp 使 sys 哈希不逐字节固定）：
  `mojito_touch.sys` 298,520 B sha256
  `12b675995f6161e91361cf1b9b49f1fe2191719e5eb73957d0c7f8b49dfaf445`，
  `mojito_touch.inf` DriverVer `12/29/2026,1.3.18.0` sha256
  `6944660f4c2245494f84f8e4b1c27ad6d889f9d29b437493bd5823071ab6f1d4`；
  设备上用 `mjt_touch.pfx`（口令 `mjt`）重新生成 catalog 并
  `pnputil /add-driver ... /install` 绑定为 `oem5.inf`。原 1.3.15.0
  触摸逻辑（8 ms worker、ContactCount/ScanTime 修复、WDT 恢复）未改。
- 磁吸充电：原厂 `vendor_boot` 中有 `cps_wls_charger.ko`（CPS8601
  无线充电发射器，i2c11 @0x41，GPIO 87/127/129）与 `dhall_och1909.ko`
  （Hall 磁吸检测，i2c11 @0x0c，IRQ GPIO54）；Windows 尚无驱动，充电
  状态/控制暂未接入 app，后续从该模块移植（含 MTPCPS8601/MTPBootloader8601
  固件表与寄存器序列）。

## 2026-12-29 笔尾/橡皮与 OEM 手势排查（1.3.19.0 → 1.3.24.0）

- **格式 `0x02` = 笔尾/橡皮头接触屏幕**：布局与 `0x01` 相同
  （`[67..68]` rawX、`[69..70]` rawY、`[71..72]` pressure、`[73..74]`
  tilt、`[75..76]` distance、`[77]` 含 `0x20`、`[78]` 电量、`[79]` 校验和）。
  抓包时一段连续笔迹（压力约 865→2783）即用户用笔尾划屏产生。
  1.3.24.0 将格式 `0x02` 作为 **Eraser** 上报：HID Pen 描述符在 Flags 中加入
  `Usage (Invert)`（bit4），提交 `Flags|=0x10`；`PenTailFrames/PenTailReports`
  记入 Status。用户实测**笔尾可作为橡皮擦使用**（2026-12-29）。
- **笔身滑动/捏合/笔尾手压未出现在 inband 笔块**：`touch_info` 恒为 8，
  用户多次上下滑动后 `PenTouchChanges=1/PenTouchHist=8`。原厂系统框架
  （super_4 字符串）显示两条可能通道：
  - `CapacitorPenInputManager` / `PEN_TOUCH_FILM_SLIDE / SQUEEZE /
    DOUBLE_TAP / PRESSURE / TAP_TWO`、`TOUCHFILM_MODE_A/B`、`TOUCH_INFORMATION`
    → 笔身电容传感需触控固件 **touchfilm** 模式；Windows 驱动尚未发现/发送
    启用命令。
  - `BluetoothPenInputManager` / `BluetoothPenTailInputPolicy`、`PEN_TAIL_CLICK`、
    `ZuiPenHapticPolicy` → 笔尾点击/双击/触觉，可能走 BLE（笔 MAC 由
    `0xF0` 报告读取笔地址（地址仅保存在设备注册表/private，不写入仓库）。
- **BLE 配对排查**：`1.3.21–1.3.23` 增加 `Status\PenCmd` 触发（`0x7B`
  support_pen，低字节 1/2/3；`0x102/0x202` 可重复发 2），确认 firmware 消费
  `0x7B=0x02`（`PenCmdAck=0x01020000`）；但在用户保持笔活动期间每 1.5 秒
  重发并做 85 秒 BLE 主动扫描（同一扫描能看到附近 24 个 BLE 设备），
  仍未看到笔 MAC 的广播。下一步需继续查 touchfilm 启用命令或 BLE 配对
  触发条件。
- 构建产物（1.3.24.0）：`mojito_touch.sys` 301,080 B sha256
  `200d7e42e4793a25a29e916ded78b674dee3a3532dbe60dfed865ec8c54fe4ba`，
  `mojito_touch.inf` DriverVer `12/29/2026,1.3.24.0` sha256
  `53c25c8129a53a455e83ad8e88f6921fe69ea5c3d8e0857a8d2020469e081562`，
  设备绑定 `oem20.inf`；HID 触摸/笔设备枚举 OK。

## 2026-12-30 刷新率切换后的笔重使能（1.3.25.0）

- **问题**：刷新率从 144Hz 切到 120Hz 后，TDDI 的笔引擎/扫描状态可能不再生效；
  只靠每 3s 重发 `0x7F 0x10` 不足以保证笔立即有坐标帧。表现为硬件已 120Hz
  但笔无反应，重新插拔/重新初始化触摸后恢复。
- **实现**：工作线程（`MOJITO_DEV` 新增 `LastPenArm`）每 128ms（16 ticks）
  读取 `Services\mojito_touch\Status\PenArm`；值变化且非 0 时执行完整重使能
  `MojitoPenEnable()`（`0x7B=1`）→ `NvtStallMs(200)` → `NvtSetPage(EVENT_BUF)`
  → `MojitoPenScanOn()`（`0x7F 0x10`），并立即写回 `PenEnableStatus`、
  `PenScanStatus`、`PenArmAck`。启动时读取现有 `PenArm` 作为基线，避免重复
  触发；WDT 恢复仍走原有 firmware 下载 + `MojitoPenEnable` + 延迟扫描。
- **主机配合**：`MojitoRefreshApply.exe` 每次切换到 120Hz 后递增 `PenArm`
  （非 120Hz 不写）；`MojitoPen` 助手用 `HidActivity` 提前触发 120Hz，
  让笔还在磁吸位/刚离座、尚未进入屏幕范围时完成重使能；笔放回磁吸后恢复
  基础档位。实测（2026-12-30）：`PenArm=PenArmAck` 递增、`PenEnableStatus/
  PenScanStatus=256`，正常拿笔书写 `PenFrames` 增长、笔尖可用；笔在非
  120Hz 仍不产生笔帧。**注意**：若在笔已贴近屏幕时强行切时序/重使能，TDDI
  可能需要笔离开屏幕范围再进入（或放回磁吸再拿起）才重新捕获，正常从磁吸
  拿起→自动 120Hz 流程不受影响。
- **构建产物（1.3.25.0）**：`mojito_touch.sys` 301,592 B sha256
  `72d04ecf4daec9a6673e21d7998091f190175d535cc6d5ff3c9f8ae41788f6b2`；
  `mojito_touch.inf` DriverVer `12/30/2026,1.3.25.0` sha256
  `d95d1f4a85efb86780a77d5c4378a865101f92434bd6fa3f71186f33f23577a6`；
  设备上重签 catalog 后 `pnputil /add-driver ... /install` 绑定 `oem1.inf`。
- **触摸/笔 HID 逻辑未改**：8ms IRQ worker、110 字节报告、WDT 恢复、
  HID 触摸/笔（Report ID 4）均沿用 1.3.24.0。

## 2026-12-30 深夜：1.3.26 → 1.3.28 修复 144Hz WDT 与首次拿笔

- **现象**：1.3.25/1.3.27 在 144Hz 启动/使用后触摸偶尔卡住，`Status` 显示
  `LastF0..F3=0xFDFDFDFD`、`FrameBad` 激增、`FwRecoveryCount` 递增（固件
  WDT 后重新下载约 9–10s，期间只有多点几次才恢复）；1.3.26 曾要求
  `pnputil /restart-device` 被系统拒绝（“设备正在等待系统重新启动”），
  说明在线更新处于 pending reboot 状态，进一步污染了观察。
- **根因/修复**：
  1. 1.3.25 在启动/延迟阶段无条件下发 `0x7B support_pen` + `0x7F 0x10
     scan`，在 144Hz 下会把 TDDI 带入 FD/FE WDT 循环。1.3.26 起改为
     **`PenWant` 门控**：仅当刷新助手切到 120Hz 并写 `PenWant=1` +
     `PenArm` 时使能笔引擎；启动时 `PenWant=0` 不再发笔命令，并在固件
     下载后执行一次关笔序列（`0x7F 0x11` + `0x7B=0`）把笔状态复位。
  2. 1.3.26/1.3.27 首次拿笔单次 `0x7B=1`+`0x7F 0x10` 可能被固件忽略，
     第二次经过关笔后才生效。1.3.27/1.3.28 的 `MojitoPenArmSequence`
     固定为：`0x7F 0x11`（关扫描）→ `0x7B=0`（关 support_pen）→
     `0x7B=1` → 200ms → `0x7F 0x10` → 200ms → `0x7F 0x10`，即复现
     第二次拿笔成功的路径。
  3. 触摸 worker 启动写 `WorkerSeq`；`MojitoRefreshApply` 感知其变化，
     若当前目标为 120Hz 则重写 `PenWant=1` + 递增 `PenArm`，覆盖 PnP
     重启/驱动重载后的重新使能。回到 144Hz 时写 `PenWant=0`，worker
     发送 `0x7F 0x11` + `0x7B=0` 并停掉周期扫描。
  4. 驱动在线 `pnputil /add-driver ... /install` 返回“需要重启计算机”时，
     必须重启后再评估触摸稳定性（`restart-device` 会被 pending reboot 拒绝）。
- **用户验收（2026-12-30 深夜）**：重启到 1.3.28.0 后触摸稳定，
  第一次拿笔即可书写，放回磁吸自动恢复 144Hz；`FwRecoveryCount=0`、
  `PenWant/PenArm/PenArmAck` 状态正常。
- **构建产物（1.3.28.0）**：`mojito_touch.sys` 302,616 B sha256
  `8f7f94b8fcc6b123862e591ce0996d88a4bb7b46ba7e54cefae765f7bc000902`；
  `mojito_touch.inf` DriverVer `12/30/2026,1.3.28.0` sha256
  `18f11234d1a5c0925a8648b3a71e47db0c318e80bc4fa656e98e3c02dc24b8a8`；
  设备绑定 `oem66.inf`。旧 1.3.25.0 记录保留在下一节。

## 2026-12-31：1.3.29.0 原生刷新切档 WDT 抑制

- **现象**：`MojitoRefreshApply`/Windows 设置通过 `ChangeDisplaySettingsExW`
  原生切换刷新率（120/30/144）时，TDDI 在模式切换短暂看不到显示同步而输出
  一串 FD/FE 帧；旧阈值 `wdtCount>10` 会把短暂过渡误判为固件 WDT，触发
  `MojitoDownloadFirmware`，`FwRecoveryCount` +1。触摸最终可恢复，但计数增长
  且切换期间多一次重下固件。
- **修复（1.3.29.0）**：
  - worker 每 8 轮读取 `mojito_touch\Status\ModeSwitchSeq`；检测到变化时
    设置 `wdtHoldTicks=200`（约 1.6 s）并清零 `wdtCount`，期间忽略连续
    FD/FE 误判；
  - WDT 连续帧阈值从 `>10` 提升到 `>40`（约 0.33 s@120Hz），真正持续 WDT 仍
    会在 hold 结束后恢复；
  - `MojitoRefreshApply` 每次原生 `ChangeDisplaySettingsExW` 切档前递增
    `ModeSwitchSeq`（启动对齐、`RefreshRate` 注册表变化、系统设置外部变化
    检测分支都会写）。
- **验证**：设备更新为 `1.3.29.0`（`oem69.inf`）并重启；Control Center 改档
  120→144 与外部 `ChangeDisplaySettingsExW`（模拟系统设置）120→144 共 4 次
  切换，`ModeSwitchSeq` 1→5，`FwRecoveryCount` 始终为 0，触摸
  `Phase=frames-valid` 稳定。
- **构建产物（1.3.29.0）**：`mojito_touch.sys` 302,616 B sha256
  `3f680faf511cf6fe655add6cf2b873bb6657604998e441eb5e3a346fa978e576`；
  `mojito_touch.inf` DriverVer `12/31/2026,1.3.29.0` sha256
  `96fbd2d62925dfa82bccce6be0f58dbb0a16b36483907970b7ff4a3dc30ed9c7`；
  源 `mojito_touch.c` `7344e2db…`；设备端用 `New-FileCatalog` +
  `mjt_touch.pfx` 重建 catalog（2,173 B `0f8d98e9…`）后
  `pnputil /add-driver ... /install`，绑定 `oem69.inf`。

## 2027-01-02：1.3.29.1 D0Entry 失败路径清理

- **改动**：`MojitoD0Entry` 在 `MojitoVhfCreate` 失败时恢复引脚、`UnmapAll`、
  写 `Phase=vhf-failed` 并返回错误；`PsCreateSystemThread` 失败时删除 VHF、
  恢复引脚、解除映射并写 `Phase=thread-failed`，避免 PnP/Power 重试路径留下
  已映射 TLMM/引脚状态。
- **验证**：`pnputil /add-driver ... /install` 升级到 `oem14.inf` /
  `1.3.29.1`（原 1.3.29.0 `e8be9b8b…` 备份）；`pnputil /restart-device
  ACPI\MJT3653\0` 通过，HID 触摸/笔设备 OK，`Phase=touch-parsed`、
  `FrameBad=0`、`FwRecoveryCount=0`。
- **构建产物（1.3.29.1）**：`mojito_touch.sys` 303,128 B sha256
  `638e4de45e359527ce37e543ece12d915481963ce15d148e74d5760eed290e87`；
  `mojito_touch.inf` DriverVer `01/02/2027,1.3.29.1` sha256
  `6e4127c1192a956ca47df18a5bcefdcdae1be9b1629ba83cb3d1542adddd59b6`；
  `mojito_touch.cat` 2,181 B `9c5dd60d088b253e1067b3c388c1796eb6db43cd19ca361395f80df484737c12`。

## 2027-01-02：1.3.30.x 标准控制设备 IOCTL 接口（标准化第 1 项）

- **目标**：移除 `MojitoRefreshApply`/控制中心与 `mojito_touch` 之间对
  `Services\mojito_touch\Status` 的私有双向注册表耦合，改为标准 KMDF 控制设备
  + `METHOD_BUFFERED` IOCTL，同时保留旧注册表路径作为兼容回退。
- **驱动侧**：
  - `DriverEntry` 创建 KMDF 控制设备 `\Device\MojitoTouch` + 符号链接
    `\DosDevices\MojitoTouch`（`\\.\MojitoTouch`）；SDDL 允许 SYSTEM 与
    Administrators（helper 为 Highest 交互任务，控制中心 requireAdministrator）。
    `WdfDeviceCreateDeviceInterface` 在该控制设备上返回
    `STATUS_INVALID_DEVICE_REQUEST`（`0xC0000010`），1.3.30.3 起不再调用/声明 GUID。
  - 共享状态用 `KSPIN_LOCK` 保护；请求状态 `ModeSwitchSeq`/`PenWant`/`PenArm`
    由驱动持有，worker 每 64/128 ms 镜像回 `Status` 并采纳旧工具直接写注册表的
    变化（实测旧路径写 `ModeSwitchSeq=42` 后查询立即读到 42）。
  - IOCTL（共享头 `repro/woa/include/mojito_touch_api.h`）：
    `QUERY=0x222400`（返回 `MOJITO_TOUCH_QUERY`，188 B，含请求状态、`WorkerSeq`、
    笔遥测/计数与 `ControlQueries/ControlBumps/ControlSetPen` 调用计数）、
    `BUMP_MODE=0x222404`（递增 `ModeSwitchSeq`）、`SET_PEN=0x222408`
    （`Want` + 可选 `Arm` 递增请求）。
  - 诊断仍写 `Status`：`ControlDeviceStatus=0`、`ControlApiVersion=1`；1.3.30.3
    删除旧 `ControlInterfaceStatus` 值。
- **用户态**：
  - `MojitoRefreshApply.exe` `633add74…`（19,968 B）每 100 ms 优先 `QUERY` 取
    `WorkerSeq`/`PenWant`/`PenEnableStatus`/笔活动计数，`BUMP_MODE` 替代写
    `ModeSwitchSeq`，`SET_PEN` 替代写 `PenWant`/`PenArm`；任一 IOCTL 失败自动回退
    旧注册表读写。实测重启 helper 后 `ControlQueries`/`ControlSetPen` 随轮询增长，
    144 Hz、`BaseRefreshRate=144`、`Phase=touch-parsed`、`FrameBad=0`、
    `FwRecoveryCount=0`。
  - `MojitoControlCenter` 源码 `BumpModeSwitch` 已改为优先 `BUMP_MODE`、失败回退
    注册表；WinUI 二进制需在 Windows 上重建（Linux 无法运行 XamlCompiler.exe），
    当前已部署控制中心仍走注册表回退（驱动会镜像，功能不受影响）。
- **实机部署注意**：
  - Linux `make_cat.py` 生成的 catalog 被本机 `pnputil` 拒绝
    `0xE000024B`；`build.sh` 现支持 `UNSIGNED_CAT=<Windows New-FileCatalog v2 产物>`
    调用 `sign_windows_cat.py` 重签（与 usbc 相同流程）。
  - 更新 touch 驱动前必须停止 `MojitoRefreshRestore`/`MojitoRefreshApply`：
    helper 每 100 ms 打开 `\\.\MojitoTouch`，打开的控制设备句柄会让 PnP 更新
    转为“需要重启”而不是原地重启。`install_all.ps1` 已加入停止/恢复 helper。
  - 1.3.30.3 产物：`mojito_touch.sys` 307,736 B
    `274e93126d50693a5c0d0c69dc24e7ee40780e900b3d035a85f556aae17b82c8`；
    INF `3e17b15240a489d61465ee17b116b98a9eaf66d02897e3a5133aef22f8289f43`
    （`01/02/2027,1.3.30.3`）；cat（Windows unsigned cat 重签）
    `7a497b0cc7ad021ce1234e14e4e6feefa73929eece21fdb8f4555f842c058e5f`。
  - 1.3.30.1 已重启实测 `PenArmAck=3`/`ControlDeviceStatus=0`/`ControlApiVersion=1`；
    1.3.30.2/1.3.30.3 已安装为 `oem19.inf`/`oem20.inf`；2027-01-02 21:22
    重启加载 1.3.30.3 后复核通过：`ControlInterfaceStatus` 已删除、`Phase=frames-valid`、
    `FrameCount/FrameOk` 增长且 `FrameBad=0`、`FwRecoveryCount=0`、`PenArmAck=3`。

## 2027-01-02：1.3.29.2 消费 ACPI _CRS 资源

- **改动**：`MojitoPrepareHardware` 读取 TCH0 `_CRS` 的 translated memory
  windows 存入设备上下文；`MapAll` 映射每个 GPIO 页前校验地址落在声明窗口内
  （`CrsCount=2`、`CrsMode=1`），无 `_CRS` 的旧固件保留硬编码 fallback。
- **验证**：`pnputil /add-driver /install` 升级到 `oem16.inf` / `1.3.29.2`；
  `pnputil /restart-device ACPI\MJT3653\0` 通过，`Phase=frames-valid`、
  `CrsMode=1`、`FwRecoveryCount=0`，HID 触摸/笔 OK。
- **构建产物（1.3.29.2）**：`mojito_touch.sys` 303,128 B sha256
  `3178a90679bd3fa95938aa5bf63a621d451c968d42929bd085ba9a5b815839f8`；
  `mojito_touch.inf` DriverVer `01/02/2027,1.3.29.2` sha256
  `b7d4681fded53f985f2f5e539fe735bb8bcc266ac24cb299f16ac7fb46ca935c`；
  `mojito_touch.cat` `e4a8f54c14c864157a47200413becf892b9f908a9bbdff4dc308556cac34b5c8`。

## 构建

准备 WDK/SDK 与测试证书（见 `../touch-winpe/README.md`，`setup_sdk.sh`、
`gen_cert.sh`），然后：

```bash
cd repro/woa/touch-hid
YARP_ROOT=/path/to/YARP
OUT=$PWD/out
# 如尚未生成证书：
../touch-winpe/src/gen_cert.sh "$OUT"
OSSLSIGNCODE=$(command -v osslsigncode) \
CERT=$OUT/mjt.crt KEY=$OUT/mjt.key \
  src/build.sh "$YARP_ROOT" "$OUT"
```

产物：`out/package/mojito_touch.sys`、`.inf`、`.cat`。作者机**2026-12-21
修复版实机产物**指纹：
- `mojito_touch.sys`（签名后 294,936 B）
  sha256 `ed444dacc606da0223fbc88640401a47e0f98390007ef2146e55a087409fba43`
- `mojito_touch.inf`（DriverVer 12/21/2026,1.2.0.0）sha256
  `fdbcb595ca1a096ba30de8337f8725bed1dab6a5f236735e944488a5ff76987e`
- `mojito_touch.cat`（Windows `New-FileCatalog` + 测试证书签名，2,173 B）sha256
  `4c803a37776f4822bef1820aba81ef1d1c0ab19b74fee334b90ca4b71ea7c534`
- 源文件：`mojito_touch.c` sha256 `792b473e…`。

可复现性说明：同一源码/工具链重建出的 `.sys` 大小相同（签名后
294,936 B），但 PE timestamp/编译路径与 catalog 时间戳/随机数不同，
**哈希不要求逐字节一致**；判据是大小、签名有效、PE ARM64 驱动结构、
能加载且触摸/空闲 soak 工作。若 `pnputil /add-driver` 报
`0xE000024B`（hash not present in catalog），可在 Windows 上重新用
`New-FileCatalog -CatalogVersion 2.0` 生成 catalog 后以测试证书
`Set-AuthenticodeSignature` 签名（作者机最终部署采用此方式）。

## 安装/部署

完整离线部署流程见 ufs28 helper：
[`../ufs-winpe/README.md`](../ufs-winpe/README.md) 与阶段文档
[`../../uefi/stages/woa-acpi182-touch-hid.md`](../../uefi/stages/woa-acpi182-touch-hid.md)。
要点：把 `.inf/.cat/.sys/mjt.crt` 放进 WinPE 的
`X:\Windows\System32\drivers\mojito_touch\`，helper 复制到 Windows
`System32\drivers\mojito_touch\` 并执行
`dism /Image:W:\ /Add-Driver /Driver:...\mojito_touch.inf /ForceUnsigned`；
离线把测试证书写入 ROOT/TrustedPublisher/TestSignRoot；首次启动
`SetupComplete.cmd` 再执行 `certutil` + `pnputil /add-driver /install` 并记录
PnP 状态，BCD 保持 `testsigning on`。

已安装 Windows 上更新驱动（作者机 2026-12-21 验证）：

```powershell
pnputil /add-driver C:\Windows\Temp\touch\mojito_touch.inf /install
# 成功后 Get-PnpDeviceProperty -InstanceId 'ACPI\MJT3653\0' 显示新 oemXX.inf / 1.2.0.0
# 旧版测试 oem 包可用 pnputil /delete-driver <oemXX.inf> /force 清理（保留当前活动包）
```
