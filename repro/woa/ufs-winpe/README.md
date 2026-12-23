# WinPE 内部 UFS 存储驱动与 Windows 离线安装（历史阶段 + 驱动源码归档）

> **2026-12-22 更新**：Windows 安装的当前标准流程已改为**官方 26300 ISO
> cleanroom**，见 [`../cleanroom-26300/README.md`](../cleanroom-26300/README.md)
> （当时 acpi220，现网 acpi221 + 官方启动文件/BCD + 官方 `boot.wim` 注入 helper；不再使用
> Tiny11/旧 ufs28 WinPE）。本目录继续作为 `mojito_ufs`、旧 helper 维护路径
> 与历史阶段的源码/档案；下列“状态”为 2026-12-17 当时记录。

**历史状态（2026-12-17 凌晨，当时 acpi201 + 维护型 helper）：Windows 11 Pro 26200
ARM64 已离线安装到 UFS LUN0 并启动到 Windows 11 桌面，HID 多点触控、
音量按键、USB 设备模式 PC 直连、离线管理员修复、Wi‑Fi（`qcom_wlan`/`qcom_smmu`）
与蓝牙（`nxbt`）可用**（ufs28 + acpi182 完成
桌面/触屏，acpi183 完成按键，acpi187–190 USB 直连，acpi191–201 打通
WCN7861 Wi‑Fi/蓝牙，acpi208 完成 UEFI PAS/PIL ZAP 收口并动态暴露 GPU0 + Adreno 830 GPU 与 KTZ8869 背光）。WinPE 下
`mojito_ufs`（Storport miniport，ufs19 驱动不变）使
`\\.\PhysicalDrive0` 在线可读写；**ufs28** helper 在 ufs27 流程上预注入
KMDF/VHF 触摸驱动（`mojito_touch`，`ACPI\MJT3653`）、证书、修正的
`unattend.xml`（本地管理员 `mojito`/密码 `mojito` + AutoLogon，去掉
`SkipMachineOOBE/SkipUserOOBE`）与 `SetupComplete.cmd`，完成
`diskpart` + `dism /Apply-Image` + `bcdboot` + BCD `TreatAsSystem=1`，
经合体 BOOT（acpi182，seq=182,target=1）→ UEFI → SimpleInit → Windows Boot
Manager 首次启动自动登录到桌面。历史 ufs27 已到 Windows 登录界面
（`Other user`）、无输入驱动；历史记录保留在下方。

本目录记录驱动/offline 安装的实测结论、诊断工具与当前源码快照；完整进度与
时间线见 [`docs/WOA-进展.md`](../../../docs/WOA-进展.md)、
[`repro/uefi/stages/woa-windows-offline-install.md`](../../uefi/stages/woa-windows-offline-install.md)、
[`repro/uefi/stages/woa-acpi187-190-usb-link.md`](../../uefi/stages/woa-acpi187-190-usb-link.md)、
[`repro/woa/link/README.md`](../link/README.md)、
[`repro/uefi/stages/woa-acpi183-keys-hid.md`](../../uefi/stages/woa-acpi183-keys-hid.md)、
[`repro/uefi/stages/woa-acpi182-touch-hid.md`](../../uefi/stages/woa-acpi182-touch-hid.md)、
[`repro/uefi/stages/woa-acpi191-201-wcn-pcie.md`](../../uefi/stages/woa-acpi191-201-wcn-pcie.md)、
[`repro/woa/wcn/README.md`](../wcn/README.md)
和 [`repro/uefi/stages/woa-acpi178-smmu-identity.md`](../../uefi/stages/woa-acpi178-smmu-identity.md)。

## 2026-12-17 凌晨更新：acpi191–acpi201 Wi‑Fi/蓝牙打通

- PCIe0/WCN7861：`MojitoPcieInit` 十阶段 + 动态 SSDT `WCN0`
  （PARF/DBI/CFG0/BAR0 四窗口）+ DBI MSI target；Windows `qcom_smmu` /
  `qcom_wlan` Running，主 Wi‑Fi 适配器 `Up/Connected`。
- 蓝牙：DSDT `BTHU`/`HMRB7861` + `nxbt`（`Baud=0` 115200 workaround，
  `Phase=transport`、`ChildD0=1`）→ `Bluetooth Radio`/LE/BTHBRB/RFCOMM/PAN。
- 复现/排错见 [`repro/uefi/stages/woa-acpi191-201-wcn-pcie.md`](../../uefi/stages/woa-acpi191-201-wcn-pcie.md)
  与 [`repro/woa/wcn/README.md`](../wcn/README.md)。

## 2026-12-16 深夜更新（三）：acpi187–acpi190 USB 直连 + 管理员离线修复

- **acpi187**：`woa-simpleinit-prepare-boot.patch` 给 runtime protocol rev5
  增加 `PrepareBoot` 并在 SimpleInit `boot/efi.c` 的 `LoadImage` 前调用；
  `woa-usb-ufn-handoff.patch` 的 `PianoUsbHostStartForWindows` 完成轻量
  host 交接，Windows 设备管理器 Code 43 消失（历史）。
- **acpi189/acpi190**：DSDT 改为 `UUPC` + `URS0`（`QCOM0C8B`）及
  `USB0`/`UFN0` 子设备；acpi189 因 UEFI 提前 `RoleStopDevice` 恢复 DWC3
  寄存器导致 `MojitoLink` 的 `TRANSFER_OUT` 返回 error 170；acpi190
  Windows 分支保留 live DWC3 状态到 EBS，EBS 先 `PianoUsbHostFenceExit`
  → `PianoDwc3ServiceFenceExit` → `UsbSmmuIdentityForExit`。实机枚举
  `1209:8752 Generic mojito Windows link`，Host `ping`/`exec`（SYSTEM）/
  `read`/`write` 验证通过（139,500 B 写入回读一致）。链接服务/协议/客户端
  见 [`../link/README.md`](../link/README.md)。
- **维护 helper 新能力**：
  - `FixAdminOffline()`：备份 SAM 后从 `Names\mojito` 默认值 type 字段
    读 RID（0x3e8），修改 Administrators 的 `C` 成员表并写
    `Aliases\Members\S-1-5-21-<domain>\<RID>` 映射（REG_SZ 4 字节
    `0x220`），重载校验；失败还原备份。用户确认“管理员好了”，远端
    `whoami /groups` 显示 Administrators Enabled。
  - `OfflineConfigureLink()`：写 `Services\MojitoLink`（ImagePath
    `C:\Windows\System32\mojito_link.exe`）、`Control\USBFN` 配置与
    `RoleSwitchMode=2`；复制 `X:\Windows\System32\mjt\mojito_link.exe`
    到 `W:\Windows\System32\mojito_link.exe`。
  - `DumpLinkState()`：创建 `S:\mjtlog`，写 `linkstate.txt`，复制
    `mojito_link.log`、`System.evtx`、`setupapi.dev.log`；维护日志/弹框新增
    `linkcopy`、`linksvc`。
- **源码快照**：`src/mjt_init.c` 当前 sha256
  `6aa971a5d08a8c08bed8df83767fa6d308e7fe6f4ea4470541e8f5547dff488a`；
  最近构建 helper `mjt_maint_admin.exe` 108,032 B
  `0c8a001ab14578419507b1152cb94ced7595baf23b59d48c341be5b3a8c8bb88`；
  诊断 ESP `esp_maint_diag2.img` `faa180a8…`
  （WIM `boot_winpe_maint_diag2.wim` `9aacaca6…`）。
- **指纹**：acpi190 FD
  `944bdaa33f781064a18d45a96187d1f992fcea51e4fcde7eab26dd98c0055150`；
  合体 BOOT（seq=190,target=1）
  `3c36cbab869bc7f14f8b05ab74973b8b47ef56935414dd65ba6da48bdef2251f`
  （零请求页 `06beeb04…`）；`mojito_link.exe` 20,480 B
  `576fadbdf3911347d0dc873a7b307b1ce4800224daf48234d672fe92d1fb41bf`。
  详见
  [`repro/uefi/stages/woa-acpi187-190-usb-link.md`](../../uefi/stages/woa-acpi187-190-usb-link.md)。

## 2026-12-16 晚更新（二）：维护型 helper `maint keys` + acpi183

- **目的**：桌面可用后，后续驱动迭代不再清空重装 Windows 21 号分区。
  同一 `mjt_init.c` 支持 `-DMJT_MAINT=1` 编译出维护版 helper。
- **固件 acpi183**：DSDT 新增 `KEY0`（`_HID="MJT4B59"`）；FD
  `18c2127b69e232d947102da8fe5a0f8c6f478b0d5527896ae5d1768be3dc123c`；
  合体 BOOT（seq=183,target=1）
  `287e966a324fdbefe5f5bd685670027168fd0d81f830d146d7f04310f9dc4f3e`
  （target=0 `b0b87735…`）。
- **按键驱动**：`mojito_keys`（KMDF 1.33 + VHF，`ACPI\MJT4B59`）只读
  SPMI arbiter v7 observer（PMK8550 PON PPID 0x013 + PM8550 GPIO6 PPID
  0x18D），20 ms 去抖轮询，VHF 报 System Control/Consumer；默认
  `PowerEnable=0` 只报音量键。源码/构建见
  [`../keys-hid/README.md`](../keys-hid/README.md)。
- **维护 helper 流程（`OfflineMaint`）**：`diskpart` 只分配盘符
  （21→W、18→S，**不 format/不 dism apply**）→ 复制 `mojito_keys.{inf,cat,sys}`
  与 `mjt.crt` 到 `W:\Windows\System32\drivers\mojito_keys\` 及根目录
  `.sys` → `dism /Image:W:\ /Add-Driver /...\mojito_keys.inf /ForceUnsigned`
  → 离线证书 → 备份/删除 WinPE BCD、`bcdboot W:\Windows /s S: /f UEFI`
  重建 Windows BCD、设 `testsigning`/`nointegritychecks`/`hypervisorlaunchtype
  off`/`recoveryenabled no`、写 `TreatAsSystem=1` → 必要时恢复 GPT 快照 →
  `mjt maint keys OK (reboot in 15s)` 自动重启。失败弹框显示
  `snap/dp/copy/dism/sys/sw/cert/bcd*` 与日志。
- **构建**：
  `EXTRA_CFLAGS="-DMJT_MAINT=1" bash src/build_helper.sh /path/mjt_maint_keys.exe`；
  WIM 基线 `boot_winpe_touch_ufs28.wim` 替换 `/Windows/System32/mjt_init.exe`
  并新增 `/Windows/System32/drivers/mojito_keys/{inf,cat,sys,mjt.crt}`；
  再原位替换 ESP `/sources/boot.wim`。
- **WIM 打包补充（acpi187–190 起）**：除上述按键驱动外，还需把
  `repro/woa/link/src/build.sh` 构建的 `mojito_link.exe` 加入
  `/Windows/System32/mjt/mojito_link.exe`；helper 会复制到已安装 Windows
  的 `System32` 并写服务配置。指纹见下方 acpi190 条目。
- **指纹**：`mjt_maint_keys.exe`
  `d339ee7d45856cbeff562dcac9c63072e1cf088e124f5d89e15719e5d5149081`
  （66,048 B）、`boot_winpe_maint_keys.wim`
  `e0d92643c07c4edb2a7fbffa419cbdc0aa4709b949b77e107f2c9177e6b71a00`
  （654,291,701 B）、`esp_maint_keys.img`
  `900ea36d0feeb4b86d48329cca7c5997aeca847094de3e778b51d77c3661311e`
  （1 GiB）；`mojito_keys.sys` `e876572c…`、`.inf` `2dabc58d…`、`.cat`
  `54d9d4f2…`。
- **实机**：EDL 写 acpi183 boot_a + `esp_maint_keys.img` 回读一致；维护
  helper 更新已安装 Windows（未清空 21 号分区）并重建 BCD；用户确认
  **音量加/减键有反应**。当前无音频驱动/端点，音量滑块不随动、系统静音；
  电源键默认不上报。完整步骤/排错见
  [`repro/uefi/stages/woa-acpi183-keys-hid.md`](../../uefi/stages/woa-acpi183-keys-hid.md)。

## 2026-12-16 晚更新：ufs28 + acpi182 —— 到 Windows 桌面，触摸 HID 可用

- **固件 acpi182**：DSDT 新增 `TCH0`（`_HID="MJT3653"`，`_CRS` 声明
  TLMM 0x0F130000/0x4000 与 0x0F1A1000/0x2000）；FD
  `fa79cb7ec501190c312b764769a1a35643da06629adba05b9503428a9ff7f116`；
  合体 BOOT（seq=182,target=1）
  `ddd00b4a77f38747265af3454b13f2df4c2048f32557bc431bcf4ef922b18e60`
  （target=0 `9eae4063…`）。
- **触摸驱动**：`mojito_touch` 改为 KMDF 1.33 PnP 函数驱动 + VHF HID，
  绑定 `ACPI\MJT3653`，INF `LowerFilters="vhf"`、`KmdfLibraryVersion=1.33`；
  启动时复位 + 下载 NT36536 固件并提交 10 指 HID 报告；不再映射 GOP
  framebuffer。源码/构建见 [`../touch-hid/README.md`](../touch-hid/README.md)。
- **ufs28 helper**：在 ufs27 流程上增加 WinPE
  `X:\Windows\System32\drivers\mojito_touch\{inf,cat,sys,mjt.crt}`，
  复制到 Windows 并 `dism /Add-Driver /ForceUnsigned`；新
  `unattend.xml`（`mojito`/`mojito` 本地管理员 + AutoLogon +
  `HideLocalAccountScreen` 等，移除 `SkipMachineOOBE/SkipUserOOBE`）；
  写 `W:\Windows\Setup\Scripts\SetupComplete.cmd`（certutil +
  `pnputil /add-driver /install` + 日志到
  `C:\Windows\Temp\mjt_setupcomplete.log`）。
- **指纹**：helper `54155a5c960e0925528dd448195a9a7b74c4f1430b3220494e723f47292301cc`
  （74,752 B）、`boot_winpe_touch_ufs28.wim`
  `c9a17c66db534e050c3f388449817a9705ad1eeed5cc88b1a244e94875886bfb`
  （652,703,637 B）、`esp_touch_ufs28.img`
  `23d1c3fa7d86f311848f3a5e3739d6b86e1bb0b3ecdc335699ee094a78de4a4d`
  （1 GiB）；`mojito_touch.sys` `58129f77…`、`.inf` `a20b10bf…`、`.cat`
  `91b484d0…`。
- **实机**：EDL 写 acpi182 boot_a（LUN4）+ ufs28 ESP（LUN0）回读一致 →
  WinPE 自动清空重装 21 号分区 → Windows 首次启动 → 自动登录 `mojito` 桌面，
  用户确认触屏可用。完整步骤/排错见
  [`repro/uefi/stages/woa-acpi182-touch-hid.md`](../../uefi/stages/woa-acpi182-touch-hid.md)。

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
   - **ufs18 修复验证（已构建；后续实机验证通过，见 ufs19–ufs27）**：恢复全量
     FindAdapter 返回 FOUND；`HaotianUfsInitialize` 在 DIRQL 只注册
     passive 回调并返回 TRUE；原全部 HwInitialize 逻辑移入
     `HaotianUfsPassiveInitialize`（PASSIVE_LEVEL；写 `HwPassive=1`、
     `HwStep/HwErr`、MMIO/队列/UFS 初始化）。
6. **UEFI 侧 UFS 交接事实**（供后续参考）：`PianoUfsReadOnlyDma.c` 的
   `PianoUfsExitBoot` 调用 `HaltService()`（`Quiesce()` 停 legacy 队列、
   清 `IE=0`），并保留 DMA/SMMU 映射与时钟（`PianoUfsRetainClocks()`）；
   没有关闭 HCE/掉时钟。驱动 `HwInitialize` 预期 HCE=1 并重新配置队列。

## 诊断 helper（`src/mjt_init.c`，WinPE Setup CmdLine）

本目录快照是 **ufs28** WinPE helper（历史）（在 ufs27 干净重装流程上增加触摸驱动
注入、新 unattend 与 SetupComplete；同时保留早期的 UFS/Setup 诊断弹框与
relay 触屏），流程（诊断段为历史中间版本，最终安装见下方 ufs28 小节）：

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

## 驱动源码（`src/`，本目录快照）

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
- `mjt_init.c`：**本目录 helper 源码快照**（sha256
  `6aa971a5d08a8c08bed8df83767fa6d308e7fe6f4ea4470541e8f5547dff488a`）：
  含 ufs28 干净重装流程（ufs27 + 触摸驱动离线注入 + 新 `unattend.xml`
  `mojito`/`mojito` + AutoLogon + `SetupComplete.cmd`）与
  `#ifdef MJT_MAINT` 的维护模式 `OfflineMaint()`（不 format，只更新已安装
  Windows 的驱动/证书/BCD；当前含 `FixAdminOffline()` 离线 SAM 管理员修复、
  `OfflineConfigureLink()` 安装 `MojitoLink` 服务/USBFN/RoleSwitchMode、
  `DumpLinkState()` 采集 link 诊断并复制日志；WIM 需提供
  `/Windows/System32/mjt/mojito_link.exe`）；保留早期 UFS/Setup 诊断、
  ufs23/ufs26 日志诊断、ufs24/ufs25 BCD/TreatAsSystem 逻辑；内嵌公开测试
  证书 `g_cert[]`（私钥不入库）。`setupcomplete.cmd` 为写入已安装 Windows
  的脚本快照。
- `loadcfg.c`：helper 的 `_load_config_used` 最小定义（`/include:g_anchor` 之外
  链接所需）。
- `build_helper.sh`：用 `clang-19`/`lld-link` + SDK/WDK 头/库重建
  `mjt_init.exe` 的脚本（用法见下；重建哈希因 PE timestamp/路径不同不要求
  逐字节一致）。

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
```

helper（ufs28）重建（作者机验证脚本，产物 74,752 B；实机 exe sha256
`54155a5c…`；另一次重建哈希可能因 PE timestamp/路径不同而不同）：

```bash
SDK_PKG=/path/to/sdk/pkg CLANG_BIN=/path/to/clang-r530567/bin \
  bash repro/woa/ufs-winpe/src/build_helper.sh /tmp/mjt_init.exe
# 注意：g_cert[] 内嵌的公钥证书必须与实际签名 mojito_ufs.sys/.cat 的证书匹配；
# 若换用自己的测试证书，需要同步更新 mjt_init.c 中的 g_cert[]（私钥不入库）。
```

WIM 组装（基线 `boot_winpe_touch_setup.wim`；ufs28 另需加入 KMDF/VHF 触摸
驱动与公开测试证书，路径放在 `drivers/mojito_touch/` 子目录，保留根目录
旧 WinPE relay 驱动）：

```bash
cp boot_winpe_touch_setup.wim boot_winpe_touch_ufsN.wim
wimlib-imagex update boot_winpe_touch_ufsN.wim 2 <<'EOF'
add /path/to/mjt_init.exe /Windows/System32/mjt_init.exe
add /path/to/mojito_ufs.inf /Windows/System32/drivers/mojito_ufs/mojito_ufs.inf
add /path/to/mojito_ufs.cat /Windows/System32/drivers/mojito_ufs/mojito_ufs.cat
add /path/to/mojito_ufs.sys /Windows/System32/drivers/mojito_ufs/mojito_ufs.sys
add /path/to/mojito_ufs.sys /Windows/System32/drivers/mojito_ufs.sys
# ufs28:
add /path/mojito_touch.inf /Windows/System32/drivers/mojito_touch/mojito_touch.inf
add /path/mojito_touch.cat /Windows/System32/drivers/mojito_touch/mojito_touch.cat
add /path/mojito_touch.sys /Windows/System32/drivers/mojito_touch/mojito_touch.sys
add /path/mjt.crt /Windows/System32/drivers/mojito_touch/mjt.crt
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
| ufs18 ESP（HwInitialize→PassiveInitialize 修复；后续实机验证通过） | `65a58db07d4a6141351a757dac920ecdf9048ddc012f1412f78fe07a0590c1f9` |
| ufs19 ESP（BUSY-while-init + BusChangeDetected；PD0 上线） | `05d4c9c2c6ec3c6a9fb443f9f22f1dabccf5c6016f90874013c72ee4584fb248` |
| ufs20 ESP（ProbeDiskExtra 诊断：Attrs/Geom/Layout/diskpart） | `1ac194b73254266df6f36e00528efd0da5c9aa6f747298367ed35fab111ad103` |
| ufs21 ESP（Setup DiskInfo 日志取证；去掉 ProbeDiskExtra） | `04c797b1462017a2fd1964fc5375fb55987844a42c7e99cf79bb71a55839d78e` |
| ufs22 ESP（离线 DISM 安装首次成功；BCD 缺 TreatAsSystem） | `4babb58e4097c88b55a124b4101bdb2d63de36dcc26f871b090570e29e253efa` |
| ufs23 ESP（安装后日志诊断；抓到 BCD File is not system store） | `411b1d34290449e1283be151caa9b89d2c8a623f875718b7efaca32610c64d98` |
| ufs24 ESP（删除旧 BCD 重新 bcdboot；TreatAsSystem 仍为 0） | `74a2b006a711020636c5ac47859b6548c3457bcacd2874f76f8b39516152afa0` |
| ufs25 ESP（RegLoadKey 补 TreatAsSystem=1 成功；后续 generalization state 6） | `b73e6931fa4abdbac7f96c3dbd12dc2a03c372e020ff16ec22847a8a5a9366c7` |
| ufs26 ESP（新失败日志诊断；确认 GeneralizationState [6]） | `b6ede42078637c2faa723ea76351598bd69ea05a8814bbf3ee0a0cb415e41b4b` |
| ufs27 ESP（**最终**：干净重装 + BCD TreatAsSystem；启动到 Windows 11 登录界面） | `bdc87df619f68f6139e6f69005fc12ca254d35d89693da19afacacc3f49909c9` |
| ufs27 `mjt_init.exe`（历史） | `b13c6f339c359facb3c4bf992219ce1539d134b5d39febd30d666f1966700659` |
| ufs28 `mjt_init.exe` | `54155a5c960e0925528dd448195a9a7b74c4f1430b3220494e723f47292301cc` |
| ufs28 `boot_winpe_touch_ufs28.wim` | `c9a17c66db534e050c3f388449817a9705ad1eeed5cc88b1a244e94875886bfb` |
| ufs28 `esp_touch_ufs28.img` | `23d1c3fa7d86f311848f3a5e3739d6b86e1bb0b3ecdc335699ee094a78de4a4d` |
| acpi190 FD | `944bdaa33f781064a18d45a96187d1f992fcea51e4fcde7eab26dd98c0055150` |
| acpi190 合体 BOOT（seq=190,target=1） | `3c36cbab869bc7f14f8b05ab74973b8b47ef56935414dd65ba6da48bdef2251f` |
| acpi190 合体零请求页 | `06beeb04c4e6f403a72ddcecf9acd62bc974891be437869a5bb166435e585bb4` |
| `esp_maint_diag2.img`（usbfn/link 诊断维护 ESP） | `faa180a8eb938a1be5c8800607dfa01dae4e5848516b892c06b1b3b0d77e756f` |
| `boot_winpe_maint_diag2.wim` | `9aacaca67794480d23662e0dde8296bc8f813d0796940b9e747d6af63bf43f5b` |
| `mjt_maint_admin.exe`（维护 helper 快照，108,032 B） | `0c8a001ab14578419507b1152cb94ced7595baf23b59d48c341be5b3a8c8bb88` |
| `mojito_link.exe`（20,480 B） | `576fadbdf3911347d0dc873a7b307b1ce4800224daf48234d672fe92d1fb41bf` |
| acpi183 FD | `18c2127b69e232d947102da8fe5a0f8c6f478b0d5527896ae5d1768be3dc123c` |
| acpi183 合体 BOOT（seq=183,target=1） | `287e966a324fdbefe5f5bd685670027168fd0d81f830d146d7f04310f9dc4f3e` |
| `mjt_maint_keys.exe`（maint keys helper） | `d339ee7d45856cbeff562dcac9c63072e1cf088e124f5d89e15719e5d5149081` |
| `boot_winpe_maint_keys.wim` | `e0d92643c07c4edb2a7fbffa419cbdc0aa4709b949b77e107f2c9177e6b71a00` |
| `esp_maint_keys.img` | `900ea36d0feeb4b86d48329cca7c5997aeca847094de3e778b51d77c3661311e` |
| ufs27 `boot_winpe_touch_ufs27.wim`（650,997,103 B） | `ae9f4d4c651dab7f8ec8a29aabbfee266a7adbee2cd37d5ebd60bfd24379e93a` |
| `install.esd`（Windows 11 Pro 26200.6584 ARM64） | `842061048e58c8a9ce6706ae4e4126baa345084ad0958e6f0a9035346edd7b23` |
| `win_install.img`（3 GiB 4Kn NTFS，含 install.esd） | `c78f053306d83583195e1d14e19c7eda9e1b8501ffa4b973ec434f1a9cb4062c` |

注：ufs10/ufs11 等中间镜像与日志在作者机 `private/woa/`（不入库）；
hash 为当时刷入 `sunuefi_esp` 的镜像值。当前驱动源码快照对应 ufs19
`mojito_ufs.c`，helper 源码快照对应 **maint keys**（`20fcd2ec…`，含 ufs28
重装与 `MJT_MAINT` 维护两种编译模式；ufs28 实机 exe `54155a5c…`，maint keys
实机 exe `d339ee7d…`）。

## 下一步

1. ~~Windows 首次登录/OOBE + 触摸 HID~~：已完成（ufs28 + acpi182）。
2. ~~音量按键 + 非破坏性维护 helper~~：已完成（acpi183 + maint keys；
   音量键有响应，当前无音频端点）。
3. ~~USB 设备模式 PC 直连 + 离线管理员修复~~：已完成（acpi187–acpi190 +
   `MojitoLink`；SYSTEM shell 与分块文件读写验证通过）。
4. ~~Wi‑Fi/蓝牙驱动~~：Wi‑Fi（acpi192–201 `qcom_smmu`/`qcom_wlan`）与
   蓝牙（acpi191/201 `nxbt`）已打通，见
   [`repro/woa/wcn/README.md`](../wcn/README.md)；蓝牙键鼠配对与高速波特率
   待验证。
5. ~~显示/GPU + 亮度/背光~~：已完成（acpi208 + `qcom_gpu` + `mojito_bl`，
   见 [`repro/uefi/stages/woa-acpi208-gpu-zap.md`](../../uefi/stages/woa-acpi208-gpu-zap.md)、
   [`woa-acpi202-gpu-display.md`](../../uefi/stages/woa-acpi202-gpu-display.md)）。
6. 正式 Windows 驱动：音频（WCD9390 + 6× AW88461 + ADSP，有端点后音量
   滑块才会动）、电池/充电、传感器/相机；USB host 鼠标（用户暂不需要，
   后续接扩展坞时再做）。
7. 双启动默认项/启动菜单整理；保留恢复通道。

## 2026-12-16 下午更新：ufs22–ufs27 —— Windows 11 Pro 离线安装到 UFS

- 见独立阶段存档
  [`repro/uefi/stages/woa-windows-offline-install.md`](../../uefi/stages/woa-windows-offline-install.md)
  与 `docs/WOA-进展.md`。要点：
  - Setup GUI 磁盘页为空且 ESP 无 `install.esd`，改用 WinPE 离线
    `diskpart + dism /Apply-Image + bcdboot`；
  - 80 GiB 空区新增 19 `win_install`（3 GiB NTFS，install.esd）、20 MSR
    （16 MiB）、21 `Windows`（76.98 GiB NTFS），复用 18 `sunuefi_esp`；
    工具 `tools/mojito_gpt_add_windows.py`，
    `tools/make_mojito_win_install_img.sh`；
  - **BCD `TreatAsSystem` 坑**：ufs22 装好后 Sysprep 报
    `BCD: File is not system store ... Status=[0xC0000098]`；重新 bcdboot
    （ufs24）仍 `TreatAsSystem=0`，ufs25 用 `RegLoadKey` 给
    `Description\TreatAsSystem` 写 REG_DWORD 1 才通过；但首次失败已留下
    `GeneralizationState=6`，下一次启动 `windeploy.exe` 报
    `0x8030000C`，必须干净重装（ufs27）；
  - ufs27 实机汇总全 0：`snap=1 dp=0 esd=1 apply=0 copy=4 drv=0 sys=0 sw=0
    cert=0/0 bcdbak=1 bcddel=1 bcdboot=0 bcdedit=0 bcdpatch=0 bcdsz=20480
    treat=1 gptfix=0`；重启到 Windows 11 登录界面。
  - **Android 共存坑（2026-12-16 晚已修）**：19/21 号分区是 Microsoft
    Basic Data，与 LUN4 `modem_a` 冲突，原厂 UEFI `SPSSDxe` 的
    `MountFatExt` 找不到唯一 Basic Data 分区 → SPSS 预加载失败 → Android
    内核 `qcom_spss auth_and_reset` panic。修复：19/21 号 GPT 属性置 BIT1
    （`tools/mojito_gpt_hide_windows.py`）+ 产品固件 `PartitionDxe` 放行
    BIT1（`repro/uefi/patches/woa-partitiond-bit1-expose.patch`，acpi181）。
    详见 [`repro/uefi/stages/woa-android-spss-gpt-bit1.md`](../../uefi/stages/woa-android-spss-gpt-bit1.md)。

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
  结论（2026-12-16 中午当时状态）：Setup 完整识别 Disk 0；磁盘页为空是因为
  没有可安装区域（整盘仅余 953 MiB 未分配），下一步需先划出 Windows 分区空间。
  该下一步已完成：Fedora root 缩至 48 GiB、建立 19/20/21 号分区并离线安装
  Windows 11 Pro 26200 到登录界面，见
  [`woa-windows-offline-install.md`](../../uefi/stages/woa-windows-offline-install.md)。
