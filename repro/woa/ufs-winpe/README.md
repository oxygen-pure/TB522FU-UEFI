# WinPE 内部 UFS 存储驱动 bring-up（2026-12-16，已打通）

**状态：UFS 已打通；Windows Setup 已完整识别 Disk 0**（UFS / GPT /
4Kn / 18 分区）。当前阻塞是 **UFS 整盘没有可安装空间**（只剩 953 MiB
未分配，18 个分区均为 Android/Fedora 类型），Setup 磁盘页因此没有可选项。
本目录记录驱动 bring-up 的实测结论、诊断工具与当前源码快照；完整进度与
时间线见 [`docs/WOA-进展.md`](../../../docs/WOA-进展.md) 和
[`repro/uefi/stages/woa-acpi178-smmu-identity.md`](../../uefi/stages/woa-acpi178-smmu-identity.md)。

## 当前目标与结论摘要

目标：在 acpi177 固件（DSDT 带 ACPI `UFS0`，`_HID="MJT8750"`）下，让自研
Storport miniport `mojito_ufs`（源码源自 `haotianufs`/Windows 11 ARM64
`storufs.sys` 的适配版）绑定 ACPI 设备，暴露 `\\.\PhysicalDrive0`。

已经实机验证的结论：

1. **SWD 软件设备不可用**：用 `SwDeviceCreate` 创建 `SWD\SWD\MJT8750`
   （或 `QCOM24A5`），INF 可安装、服务 `mojito_ufs` / inbox `storufs` 都能
   绑定，但 Storport AddDevice 失败：
   - `prob=31`（`CM_PROB_FAILED_ADD`）
   - `ProbStatus=0xC000000E`（`STATUS_NO_SUCH_DEVICE`）
   - 自研驱动与 inbox `storufs` 结果相同 → Storport miniport 需要真实总线
     （ACPI）设备。
2. **inbox `storufs` 自动绑定 `ACPI\QCOM24A5` 会卡死启动**：acpi176 用
   `_HID="QCOM24A5"` 时，WinPE 启动阶段 inbox 驱动自动尝试初始化 UFS，
   实机表现为徽标下转圈不停。因此 acpi177 改用 `_HID="MJT8750"`，不匹配
   inbox，由 helper 显式安装/启动我们的驱动。
3. **ACPI 设备枚举成功**（acpi177）：
   - `found=ACPI\MJT8750\0`，`hwid=ACPI\MJT8750`
   - 安装前 `prob=28`（`CM_PROB_FAILED_INSTALL`），
     `ProbStatus=0xC0000490`（`STATUS_PNP_NO_COMPAT_DRIVERS`）
   - `PD0 err=2`（`ERROR_FILE_NOT_FOUND`），`len=0`
4. **INF 安装与服务键落地**：
   - `SetupCopyOEMInfW` 返回 1
   - `Services\mojito_ufs` 存在（`SvcReg rc=0` / `svcKey rc=0`）
   - `ImagePath` 为 `REG_EXPAND_SZ`（工具显示 `type2`）
   - `Start=0`（boot start）、`sys file sz=0x6218`
5. **卡点：PnP 启动设备时挂起/冻结**
   - `UpdateDriverForPlugAndPlayDevicesW` 在
     `SetupAPI: Install Device: Starting device ACPI\MJT8750\0` 处不返回
     （8 秒后 install thread `done=0`）。
   - ufs11 版本（DriverEntry 里 Entry 之后调用过 `UfsFbMark(1)` 映射
     framebuffer，再 `StorPortInitialize`）post-probe 显示：`Entry=1`、
     `InitStatus` 缺失；说明 `DriverEntry` 已开始执行但没走到写
     `InitStatus`。当时 helper 还能显示 box，说明系统未完全冻结。
   - ufs12 去掉所有 framebuffer 映射调用、加 `Stage=1/2` 后，**post-probe
     完全不出现**（系统在 pre 框消失后硬卡死）。因此 `UfsFbMark(1)` 的
     `MmMapIoSpaceEx` 在 DriverEntry/设备启动上下文里会把 DriverEntry 挡在
     Entry 之后（系统仍可运行 helper）；去掉它之后驱动继续前进并触发冻结。
   - **ufs13 判别结果（2026-12-15 22:55）**：`HwFindAdapter` 入口仅写
     `FaStep=0x99` 后返回 `SP_RETURN_BAD_CONFIG`（不碰 ConfigInfo、不调
     `StorPortGetDeviceBase`/`StorPortGetUncachedExtension`、不读 UFS MMIO、
     不运行 `HwInitialize`），实机结果：
     - `install thread done=1 ret=1 err=0`
     - `CM rc=0 st=0x01802400 prob=10`（`CM_PROB_FAILED_START`）、
       `ProbStatus=0xC0000182`（`STATUS_DEVICE_CONFIGURATION_ERROR`）
     - `bind svc=mojito_ufs`、`drv={4d36e97b-e325-11ce-bfc1-08002be10318}\0001`
     - `UfsReg rc=0`、`Entry=1`、`Stage=2`、`InitStatus=0`、`FaStep=153`
     - SetupAPI：`Starting device completed` → `Device not started:
       Device has problem: 0x0a (CM_PROB_FAILED_START), problem status:
       0xc0000182`
     - **结论**：`StorPortInitialize`、AddDevice、StartDevice、PnP 资源分配、
       `HwFindAdapter` 入口都正常；冻结点在 FindAdapter 后半段或
       `HwInitialize`。
   - **ufs14 判别结果（2026-12-15 23:30）**：恢复全量 `HwFindAdapter`，在
     `StorPortGetDeviceBase` 成功后立即写 `FaStep=0x98` 返回
     `SP_RETURN_BAD_CONFIG`；post-probe 正常出现：
     - `Entry=1 Stage=2 InitStatus=0`
     - `FaStep=152 (0x98)、FaNb=1、FaBus=17、FaMmio=1、FaMapBus=15`
     - `prob=10 / ProbStatus=0xC0000182`（预期失败码）
     - **结论**：`StorPortGetDeviceBase` 映射正常（ACPIBus→PNPBus）。
   - **ufs15 判别结果（2026-12-15 23:36）**：恢复完整 HwFindAdapter
     （含 `StorPortGetUncachedExtension`/`StorPortGetPhysicalAddress`/
     返回 FOUND），但 `HwInitialize` 入口只写 `HwStep=1/HwErr=0x99` 就
     返回 FALSE；**post-probe 不出现**（pre 框正常，之后系统冻结）。
     结论：冻结在 `StorPortGetDeviceBase` 之后、`HwInitialize` 入口前/返回
     FALSE 的链路内。
   - **ufs16 判别结果（2026-12-16 09:50，新测试证书）**：在
     `StorPortGetUncachedExtension` 成功后立即写 `FaStep=0x97` 返回
     `SP_RETURN_BAD_CONFIG`；post-probe 正常出现：
     - `Entry=1 Stage=2 InitStatus=0`
     - `FaStep=151 (0x97)`、`FaNb=1`、`FaBus=17`、`FaMmio=1`、`FaMapBus=15`
     - `prob=10 / ProbStatus=0xC0000182`
     - **结论**：`StorPortGetUncachedExtension` 正常；冻结在它之后
       （memset/对齐/`StorPortGetPhysicalAddress`/返回 FOUND 后 Storport
       启动链路）。
   - **ufs17 判别结果（2026-12-16 09:56）**：在 `memset`/对齐/
     `StorPortGetPhysicalAddress` 成功后写 `FaStep=0x96`、`FaDmaLo` 返回
     `SP_RETURN_BAD_CONFIG`；post-probe 正常出现：
     - `FaStep=150 (0x96)`、`FaDma=0xEE2C8000`、`FaMmio=1`、`FaMapBus=15`
     - `prob=10 / ProbStatus=0xC0000182`
     - **结论**：UncachedExtension 与 PhysicalAddress 都正常。
   - **关键根因（2026-12-16）**：WDK 文档规定 `HwStorInitialize` 在
     **DIRQL** 调用；延迟/可阻塞初始化必须放到
     `HwStorPassiveInitializeRoutine`（用 `StorPortEnablePassiveInitialization`
     或等价 `StorPortNotification(0x1000, ...)` 注册，Storport 在
     PASSIVE_LEVEL 调用）。此前诊断在 HwInitialize 入口调用
     `UfsRegDword`（`RtlWriteRegistryValue`）以及重初始化，在 DIRQL 写
     注册表导致冻结——解释了 ufs15 无 post-probe，也说明 ufs12 的冻结
     很可能是同一原因，而不是 Storport 启动阶段/MMIO 本身。
   - **ufs18 修复验证（已构建，30min 后台等 EDL，待实机）**：恢复全量
     FindAdapter 返回 FOUND；`HaotianUfsInitialize` 在 DIRQL 只注册
     passive 回调并返回 TRUE；原全部 HwInitialize 逻辑移入
     `HaotianUfsPassiveInitialize`（PASSIVE_LEVEL；写 `HwPassive=1`、
     `HwStep/HwErr`、MMIO/队列/UFS 初始化）。
6. **UEFI 侧 UFS 交接事实**（供后续参考）：`PianoUfsReadOnlyDma.c` 的
   `PianoUfsExitBoot` 调用 `HaltService()`（`Quiesce()` 停 legacy 队列、
   清 `IE=0`），并保留 DMA/SMMU 映射与时钟（`PianoUfsRetainClocks()`）；
   没有关闭 HCE/掉时钟。驱动 `HwInitialize` 预期 HCE=1 并重新配置队列。

## 诊断 helper（`src/mjt_init.c`，WinPE Setup CmdLine）

当前快照是叠加了 UFS 诊断弹框的 WinPE helper（基于 touch 里程碑的
`mjt_init.c`），流程：

1. `RunDiag()`：加自签证书到 ROOT/TrustedPublisher/TestSignRoot，启动
   `mojito_touch`。
2. 弹 `mjt UFS stage1 (auto close 5s)`：证明 WinPE 用户态/helper 已运行。
3. `EnumerateUfsDevice`/`QueryUfsDevState`/`QueryUfsServiceState`，弹
   `mjt UFS pre (auto close 8s)`：显示 `prob/ProbStatus/svc/state/PD0/
   found/hwid/copy`。
4. `SetupCopyOEMInfW` 后，后台线程调用
   `UpdateDriverForPlugAndPlayDevicesW(..., L"ACPI\\MJT8750", ...)`；主线程
   等待 8 秒（**不调用 SetupDi/CM API**，避免被 PnP 锁阻塞），直接读
   `Services\mojito_ufs\Status` 注册表并弹 `mjt UFS post-probe (auto close
   20s)`：显示 `install thread done/ret/err`、`svcKey/Img/Start`、驱动文件
   大小、`UfsReg rc` 与驱动写入的 `Entry/Stage/InitStatus/FaStep/FaNb/
   FaBus/FaMmio/FaMapBus/HwStep/HwErr/CAP/VER/HCS/HCE/MCFG/Blocks`。
   若 `g_instDone` 非 0 才再调用 QueryUfsDevState/Service 刷新最终状态。
5. 弹框自动关闭后 `CreateProcessW(X:\sources\setup.exe)` 启动 Setup。

注册表状态由驱动 `UfsRegDword()` 写入
`HKLM\SYSTEM\CurrentControlSet\Services\mojito_ufs\Status`（RtlWriteRegistryValue，
`RTL_REGISTRY_SERVICES`）。

## 驱动源码（`src/`，当前快照）

- `mojito_ufs.c/.h`：从 `haotianufs` 适配的 Storport miniport（SM8750 UFS
  HCI 轮询/queue 实现、诊断注册表值、`PORT_CONFIGURATION_INFORMATION` /
  `HW_INITIALIZATION_DATA` / `SCSI_REQUEST_BLOCK` 布局静态断言）。
  **本快照对应 ufs19 全量实现**：passive initialization（DIRQL 只注册
  `HaotianUfsPassiveInitialize` 并返回 TRUE）；未初始化时 `EXECUTE_SCSI`
  返回 `SRB_STATUS_BUSY`；passive init 完成置 `Initialized=TRUE` 后调用
  `StorPortNotification(BusChangeDetected, Ext, 0)` 触发重新扫描；全 LUN0
  暴露（`WinStartLba=0`、`WinBlockCount=Lun0TotalBlocks`）。
- `mojito_ufs.inf`：`Class=SCSIAdapter`、`StartType=0`、
  `LoadOrderGroup=SCSI Miniport`，匹配 `ACPI\MJT8750` 与
  `ACPI\QCOM24A5`；`PnpInterface` 键同 haotianufs。
- `ntoskrnl.def` / `storport.def`：给 `llvm-dlltool` 生成 import lib；
  驱动 import `StorPortInitialize/GetDeviceBase/GetUncachedExtension/
  GetPhysicalAddress/GetVirtualAddress/GetScatterGatherList/StallExecution/
  Notification`、`RtlCreateRegistryKey/RtlWriteRegistryValue/DbgPrintEx`。
- `make_cat.py`：自签 catalog 生成（与 touch 里程碑同一套自签测试证书，
  私钥不入库）。
- `mjt_init.c`：诊断 helper 源码快照（内嵌公钥测试证书；实际构建见
  [`repro/woa/touch-winpe/README.md`](../touch-winpe/README.md) 的 SDK/证书
  流程）。

## 构建（作者机验证命令，WIP）

```bash
# 驱动（需 WDK/SDK 头/库来自 touch-winpe 的 setup_sdk.sh）
BIN=/path/to/clang-r530567/bin
cd repro/woa/ufs-winpe
$BIN/llvm-dlltool -m arm64 -d src/ntoskrnl.def -l /tmp/ntoskrnl.lib
# storport.lib 由 storport.def 生成（需要 WDK storport.h 符号表；作者机沿用已有 build/storport.lib）
$BIN/clang-19 --target=aarch64-pc-windows-msvc -O2 -Wall -Wextra \
  -Wno-unused-function -ffreestanding -fno-builtin -fno-stack-protector \
  -funwind-tables -mno-outline-atomics -fshort-wchar \
  -c src/mojito_ufs.c -o /tmp/mojito_ufs.obj
$BIN/lld-link /OUT:/tmp/mojito_ufs.sys /SUBSYSTEM:NATIVE,10.0 /DRIVER \
  /ENTRY:DriverEntry /NODEFAULTLIB /DYNAMICBASE /HIGHENTROPYVA /NXCOMPAT \
  /TSAWARE:NO /FIXED:NO /RELEASE /tmp/mojito_ufs.obj \
  /tmp/storport.lib /tmp/ntoskrnl.lib
# 用自签证书签名 .sys（osslsigncode），再用 src/make_cat.py 生成 .cat
# helper mjt_init.exe：clang --target=aarch64-pc-windows-msvc 构建后
# lld-link /subsystem:windows /entry:mainCRTStartup /nodefaultlib /dynamicbase
#   /include:g_anchor /machine:arm64，链接 kernel32/AdvAPI32/Crypt32/User32/
#   ntdll/swdevice/SetupAPI/newdev/cfgmgr32。
```

WIM 组装（基线 `boot_winpe_touch_setup.wim`）：

```bash
cp boot_winpe_touch_setup.wim boot_winpe_touch_ufsN.wim
wimlib-imagex update boot_winpe_touch_ufsN.wim 2 <<'EOF'
add /path/to/mjt_init.exe /Windows/System32/mjt_init.exe
add /path/to/mojito_ufs.inf /Windows/System32/drivers/mojito_ufs/mojito_ufs.inf
add /path/to/mojito_ufs.cat /Windows/System32/drivers/mojito_ufs/mojito_ufs.cat
add /path/to/mojito_ufs.sys /Windows/System32/drivers/mojito_ufs/mojito_ufs.sys
add /path/to/mojito_ufs.sys /Windows/System32/drivers/mojito_ufs.sys
EOF
# 再按 touch-winpe 的 fat32_ext.py 替换 ESP 的 /sources/boot.wim
```

## 实机指纹（2026-12-15）

| 产物 | sha256 |
|---|---|
| acpi177 FD | `8ad538f2921711d7b0dc6a1e3c6c47dc0caba973f19bf9466b5c2f9589602d6f` |
| acpi177 合体 BOOT（seq=177,target=1） | `af0195c507844df87fe800a28ed63879d2d2ef3bc87b1eea4ee9fe7df3453f20` |
| ufs12 ESP（无 post-probe，系统冻结） | `ff9ea6bdf52b8e3f6f27331c534d7183b03a31224ff2a56f2ff855d1781c7dea` |
| ufs13 ESP（HwFindAdapter 早返回判别实验） | `45c772a262895ddfb4720e586e598e978e263fa181ef75ef5a24f2390dae41c6` |
| ufs14 ESP（GetDeviceBase 后早返回） | `215a14404881e368d911dab1d19ac57f19e20c2b71b9fcc29c1c1c651b0541b6` |
| ufs15 ESP（HwInitialize 入口早返回；无 post-probe/冻结） | `f14ecb14a018f3a8a90cc107b23ec66b78db28970883b14527d50e06b1345180` |
| ufs16 ESP（UncachedExtension 后早返回；FaStep=0x97） | `a786ddb7316b8a15944a3ad80178cd678223a1883e74d9b7c20fe3ede3b83626` |
| ufs17 ESP（PhysicalAddress 后早返回；FaStep=0x96/FaDma=0xEE2C8000） | `a372c4c8a51f21163477cdb7b5e991218617c883bd11bc2ab8d0c6dd8350a3f0` |
| ufs18 ESP（HwInitialize→PassiveInitialize 修复，待实机） | `65a58db07d4a6141351a757dac920ecdf9048ddc012f1412f78fe07a0590c1f9` |
| ufs19 ESP（BUSY-while-init + BusChangeDetected；PD0 上线） | `05d4c9c2c6ec3c6a9fb443f9f22f1dabccf5c6016f90874013c72ee4584fb248` |
| ufs20 ESP（ProbeDiskExtra 诊断：Attrs/Geom/Layout/diskpart） | `1ac194b73254266df6f36e00528efd0da5c9aa6f747298367ed35fab111ad103` |
| ufs21 ESP（Setup DiskInfo 日志取证；去掉 ProbeDiskExtra） | `04c797b1462017a2fd1964fc5375fb55987844a42c7e99cf79bb71a55839d78e` |

注：ufs10/ufs11 等中间镜像与日志在作者机 `private/woa/`（不入库）；
hash 为当时刷入 `sunuefi_esp` 的镜像值。当前源码快照对应 ufs19 驱动 + ufs21
helper。

## 下一步

1. **划出 Windows 可安装空间**（当前卡点）：整盘仅余 953 MiB 未分配，
   18 个分区均为 Android/Fedora 类型。需从现有分区划出约 64–80 GiB
   （候选：缩 Fedora root `sunuefi_root` 128G 或缩 Android `userdata`
   318G），再让 Windows Setup 创建/格式化 Windows 分区。
2. 安装 Windows 到 UFS 分区，首次启动到桌面；之后补正式触摸 HID、键盘、
   GPU/显示/电源等驱动。

## 2026-12-16 10:23 更新：UFS 驱动初始化成功（acpi178 + ufs18）

- 根因：`HwStorInitialize` 是 DIRQL，需用 passive init 回调；另 UEFI 保留的
  UFS SMMU domain 需在 EBS 改成 S1-off identity bank（`CBAR=0x1F000`、
  `CBA2R=1`、`SCTLR=0`，保留 SMR/S2CR）。补丁见
  `repro/uefi/patches/woa-ufs-smmu-identity.patch`，阶段文档
  `repro/uefi/stages/woa-acpi178-smmu-identity.md`。
- ufs18 + acpi178 实机：`prob=0`、`Svc state=4 RUNNING`、`HwStep=8`、
  `HwErr=0`、`CAP=0xD5C7031F`、`HCE=1`、`HCS=0x10F`、`MCFG=0`、
  `Blocks=123871232 (0x07622000)`。驱动已完整初始化并发现介质。

## 2026-12-16 中午更新：ufs19–ufs21（PhysicalDrive0 与 Setup DiskInfo）

- **ufs19**：修复 passive init 与 Storport 扫描的竞态：初始化完成前
  `EXECUTE_SCSI` 返回 `SRB_STATUS_BUSY`；passive init 完成后调用
  `StorPortNotification(BusChangeDetected, Ext, 0)` 重新扫描。实测
  `PreSrb=0 PreBusy=0 BusChg=1`、`PD0 err=0 len=0x76220 MiB`、
  `RD=0 got=8192 GPT=1`。随后磁盘探针确认 `W=1 Attr=0 off=0 ro=0`、
  `Geom bps=4096 media=12`、`Layout style=1(GPT) parts=18`、`San=1`
  （OnlineAll）；`diskpart` 显示 `Disk 0 Online 472 GB 952 MB`、
  `LENOVO MOJITO UFS WIN SCSI Disk Device`、`Type : UFS`、`Status : Online`。
- **ufs20 注意**：helper 中 `ProbeDiskExtra` 的 `IOCTL_DISK_UPDATE_PROPERTIES`
  / `diskpart` 之后，主 GPT 头 `partition_entry_lba` 被改为 `5`（分区项仍在
  LBA2），导致 EDL 按 GPT 头找分区失败；已用修正为 `entry_lba=2`、重算 CRC
  的主头写回 LBA1 并 `printgpt` 验证 18 分区正常。ufs21 已移除整个
  ProbeDiskExtra。
- **ufs21 / Setup 日志**：helper 读取完整 `setupact.log` 提取 `DiskInfo:`
  行，实机输出：
  `Disk number [0]`、`LENOVO MOJITO UFS WIN SCSI Disk Device`、
  `Disk ID guid [{566EA95A-6BFA-3BCB-B63E-C63C149010C0}]`、
  `Size (bytes) [507376566272 / 0x7622000000]`、`Sector size (bytes) [4096]`、
  `Disk bus type: [UFS]`、`Partition style: GPT`、
  `20 region(s), 18 partition(s), 18 toplevel partition(s)`，
  `Callback_GatherDiskInfo: Exit`。
  结论：Setup 完整识别 Disk 0；磁盘页为空是因为没有可安装区域（整盘仅余
  953 MiB 未分配），下一步需先划出 Windows 分区空间。
