# WOA acpi182：ACPI 触摸节点 + KMDF/VHF HID 驱动 + ufs28 到 Windows 桌面
> 阶段索引与当前状态见 [README](README.md) 与 [docs/status.md](../../../docs/status.md)。

> **历史阶段说明（2026-12-17 审计；2027-01-01 同步）**：本文件是当时阶段的记录与作者机指纹；
> cleanroom 基线为 **acpi221**；当前仓库额外包含 acpi228 `EbsMarkerDxe` 与 acpi229
> WCN0 中断/Pptt（见 [`woa-acpi228-ebs-diag.md`](woa-acpi228-ebs-diag.md)、
> [`woa-acpi229-wlan-irq.md`](woa-acpi229-wlan-irq.md)）。复现当前固件请用
> [`../README.md`](../README.md) 的完整顺序；如需逐字节复现本阶段，请从本仓库
> git 历史取出当时的 `Dsdt.asl`/源码快照与补丁（例如
> `git log -- repro/uefi/mojitoProductPkg/AcpiTables/Dsdt.asl`）。


**状态：2026-12-16 晚实机验证。** Windows 11 Pro 26200 ARM64（UFS LUN0
GPT 21 `Windows`）经合体 BOOT（seq=182,target=1）→ UEFI acpi182 →
SimpleInit → Windows Boot Manager 启动，进入 **Windows 11 桌面**，
NT36536 **多点触控 HID 可用**（用户实机确认）。

本阶段结束此前“能到登录界面但无输入、unattend 自动登录不生效、`Other user`”
的状态。

## 1. 根因与方案

上一阶段（ufs27）已把 Windows 装到 UFS 并启动到登录界面，但：

1. UEFI 产品 DSDT 只有 8 个 CPU 节点与 `UFS0`，Windows 没有任何触摸设备
   可绑定，也没有已安装 Windows 可用的触摸驱动（WinPE 的 WDM relay 驱动
   在非 PnP 设备上 `VhfCreate` 失败，且只通过 IOCTL→`SendInput` 注入鼠标）。
2. ufs27 的 `unattend.xml` 使用空白密码、`SkipMachineOOBE=true` /
   `SkipUserOOBE=true`，且没有 `HideLocalAccountScreen` / `SetupComplete.cmd`；
   实机到登录界面显示 `Other user`，本地账户与自动登录都没有生效。

本阶段做了三件事：

- **acpi182 固件**：DSDT 增加 `TCH0` 设备，`_HID "MJT3653"`，声明
  TLMM GPIO 资源；
- **正式 Windows 触摸驱动**：把现有 NT36536 硬件代码（TLMM bitbang SPI、
  复位/固件下载、帧解析、VHF HID 报告描述符）合并进 KMDF 1.33 函数驱动
  （`WdfDriverCreate`/`FxDriverEntry` + VHF），INF 绑定 `ACPI\MJT3653`；
- **ufs28 WinPE helper**：干净重装 21 号分区时预注入触摸驱动与证书，
  改用新 `unattend.xml`（非空密码本地账户 + AutoLogon + 正确的 OOBE
  隐藏项，去掉弃用的 `Skip*`），并写 `SetupComplete.cmd` 二次确保
  `pnputil /add-driver /install` 与日志。

## 2. acpi182：DSDT 触摸节点

在 `mojitoProductPkg/AcpiTables/Dsdt.asl` 的 `Scope (\_SB)` 中，紧跟
`UFS0` 增加：

```asl
Device (TCH0)
{
    Name (_HID, "MJT3653")
    Name (_UID, 0)
    Name (_S0W, 3)
    Method (_STA, 0, NotSerialized) { Return (0x0F) }

    Name (_CRS, ResourceTemplate ()
    {
        Memory32Fixed (ReadWrite, 0x0F130000, 0x00004000)
        Memory32Fixed (ReadWrite, 0x0F1A1000, 0x00002000)
    })
}
```

- `MJT3653` 是自定义 ACPI HID，Windows 枚举为 `ACPI\MJT3653`，不会匹配
  inbox 驱动，由我们的 INF 显式安装。
- `_CRS` 声明 GPIO48-51（TLMM 0xF130000..0xF133FFF）与 GPIO161/162
  （0xF1A1000..0xF1A2FFF）。驱动本身按物理地址映射 TLMM，不依赖
  `EvtDevicePrepareHardware` 分配资源；`_CRS` 只用于资源归属。
- 注意 TLMM 基址是 **0xF100000**（不是 vendor kernel DTB 旧值
  0xF000000），GPIO n 地址 = `0xF100000 + n*0x1000`。

构建（在已应用 acpi181 `PartitionDxe` 补丁的产品树上改 DSDT 后）：

```bash
SUN=/path/to/Project-SunUEFI
export PATH="$SUN/build/host-tools/usr/bin:$SUN/.venv/bin:$PATH"
cd "$SUN/upstream/Mu-Silicium/Platforms/Xiaomi/mojitoProductPkg"
"$SUN/.venv/bin/python" DeviceBuild.py build
# -> Build/mojitoProductPkg/DEBUG_CLANGPDB/FV/SILICIUM_UEFI.fd
```

作者机指纹：
- acpi182 FD sha256
  `fa79cb7ec501190c312b764769a1a35643da06629adba05b9503428a9ff7f116`
  （3,145,728 B；Dsdt.aml 436 B，包含 `TCH0` / `MJT3653`）。
- 合体 BOOT（`MOJITO_ROOT=/path/to/YARP`，
  `MOJITO_TOOLCHAIN=$SUN/build/host-tools/usr/bin`，
  `tools/mojito_boot_combined.py --fd ... --out ...`；随后按下方布局写请求页）：
  - 初始请求页为零：`551e5a3f07a01c4d956951b7851eb564a1eb332786b16480860537af4099a84f`
  - target=0 seq=182（Android 默认）：
    `9eae4063e2269acef370e6b8076f21f1b08d9d746cfc0647b1e058eb8ad7c864`
  - target=1 seq=182（UEFI/Windows 默认）：
    `ddd00b4a77f38747265af3454b13f2df4c2048f32557bc431bcf4ef922b18e60`

请求页在文件偏移 `37556224`（512B 扇区 73352，LUN4 绝对 4K 扇区
122487），前 16 字节为 `"MOJREQ1\0"` + LE32 target + LE32 seq。写入
`boot_a` 必须用 EDL `--lun=4` 或 fastbootd，写完回读验证：

```bash
tools/edl.sh w boot_a /abs/path/wrapped_boot_dual2_acpi182_target1.img --lun=4
tools/edl.sh r boot_a /tmp/boot182_verify.img --lun=4
sha256sum /tmp/boot182_verify.img
```

## 3. Windows 触摸 HID 驱动（KMDF + VHF）

源码与构建：`repro/woa/touch-hid/`。核心改造：

- `MOJITO_DEV` 持有 `WDFDEVICE Device`（不再 `PDEVICE_OBJECT`）；在结构
  之后声明 `WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(MOJITO_DEV, MojitoGetDev)`。
- `DriverEntry` 改为 `WdfDriverCreate(..., MojitoDeviceAdd, ...)`；
  `FxDriverEntry` 入口由 `/entry:FxDriverEntry` + `wdfdriverentry.lib`
  提供。`MojitoDeviceAdd` 注册 `EvtDevicePrepareHardware` /
  `EvtDeviceReleaseHardware` / `EvtDeviceD0Entry` / `EvtDeviceD0Exit`。
- `MojitoD0Entry`：映射 TLMM 六脚（48-51、161、162）→ `ConfigPins` →
  `MojitoVhfCreate`（`WdfDeviceWdmGetDeviceObject(d->Device)`）→ 启动
  `MojitoWorker`；`MojitoD0Exit`：停线程 → `MojitoVhfDelete` → 恢复引脚 →
  解除映射。
- 工作线程只做复位/固件下载/帧读取/解析；`ParseContacts` 输出横屏坐标
  0..3839 / 0..2559，随后 `VhfReadReportSubmit` 提交 10 指 HID 报告
  （Report ID 1 触摸、ID 2 Contact Count Maximum、ID 3 THQA）。
- **不再映射 UEFI GOP framebuffer**：已安装 Windows 持续扫描显示，不再需要
  WinPE 版的 7 色标记和右下角 tick 像素；移除后避免与 Windows 显示栈冲突。
- INF：`Class=HIDClass`，`ACPI\MJT3653`，`LowerFilters=0x00010008,"vhf"`
  （multi-sz append），`AddService=mojito_touch` + `AddService=vhf`，
  `KmdfLibraryVersion=1.33`；`DriverVer 12/16/2026,1.1.0.0`。

关键坑：

- **WinPE 版 VHF 失败不是 VHF API 问题**：在直接 `IoCreateDevice` 的
  非 PnP 设备上 `VhfCreate` 返回 `0xC000000D`；必须以 PnP 函数驱动形式
  绑定 ACPI 设备，并让 `vhf.sys` 作为 lower filter 挂进设备栈。
- **固件下载仍需要**：驱动启动时 `MojitoResetPulse`（GPIO161）并下载
  `novatek_ts_38_new_fw.bin` 到 IC RAM；旧 WinPE 注释“固件已由 UEFI 下载”
  仅适用于 UEFI 触摸服务仍在运行时，Windows 启动后不能依赖它。
- **测试签名**：驱动与 catalog 用自签证书签名；必须 `testsigning on` /
  `nointegritychecks on`，并在已安装 Windows 的 ROOT/TrustedPublisher/
  TestSignRoot 信任该证书（ufs28 helper 离线写注册表 + SetupComplete
  `certutil` 兜底）。
- **离线 DISM 注入**：`dism /Image:W:\ /Add-Driver /Driver:...\mojito_touch.inf
  /ForceUnsigned` 把驱动放入 DriverStore；首次启动 PnP 看到 `ACPI\MJT3653`
  自动匹配，`SetupComplete.cmd` 再执行
  `pnputil /add-driver ... /install` 并记录 `pnputil /enum-devices /class HIDClass`
  与 `Services\mojito_touch\Status` 到 `C:\Windows\Temp\mjt_setupcomplete.log`。

驱动状态可从
`HKLM\SYSTEM\CurrentControlSet\Services\mojito_touch\Status` 查看：
`Phase`、`VhfCreateStatus`、`FrameCount/Ok/Bad`、`TouchFrames`、
`VhfReports`、`FwDownloadStatus/Attempts`、`FwRecoveries`、`FwVer`、
`LastX/LastY`。

## 4. ufs28：ufs27 基础 + 触摸注入 + 修正 unattend

`repro/woa/ufs-winpe/src/mjt_init.c` 当前快照对应 **ufs28**。相对 ufs27：

1. **WinPE WIM 新增**（`/Windows/System32/drivers/mojito_touch/`）：
   `mojito_touch.inf`、`mojito_touch.cat`、`mojito_touch.sys`、`mjt.crt`；
   根目录 `/Windows/System32/drivers/mojito_touch.sys`（旧 WinPE relay
   驱动）保持不动，以免破坏 WinPE 内触屏 relay。
2. **helper 安装**：
   - 复制上述 4 文件到 `W:\Windows\System32\drivers\mojito_touch\`，
     并复制 `.sys` 到 `W:\Windows\System32\drivers\mojito_touch.sys`；
   - `dism /Image:W:\ /Add-Driver /Driver:X:\...\mojito_touch.inf /ForceUnsigned`；
   - 继续原有 UFS 驱动/离线服务/证书注入；
   - 写 `W:\Windows\Panther\unattend.xml` 与
     `W:\Windows\Panther\Unattend\unattend.xml`；
   - 新建 `W:\Windows\Setup\Scripts\SetupComplete.cmd`。
3. **新 unattend**（`repro/woa/ufs-winpe/src/unattend.xml`）：
   - `specialize`：`Microsoft-Windows-Deployment` RunSynchronous 写
     `BypassNRO`、`LabConfig` 的 `BypassTPMCheck`/`BypassSecureBootCheck`/
     `BypassRAMCheck`；`Microsoft-Windows-Shell-Setup` 设
     `ComputerName=MOJITO`、`TimeZone=China Standard Time`。
   - `oobeSystem`：`International-Core` en-US；`OOBE` 使用
     `HideEULAPage`、`HideLocalAccountScreen`、`HideOEMRegistrationScreen`、
     `HideOnlineAccountScreens`、`HideWirelessSetupInOOBE`、`ProtectYourPC=3`，
     **不再使用 `SkipMachineOOBE`/`SkipUserOOBE`**（ufs27 显示 `Other user`
     的直接原因）；
   - `LocalAccounts`: `mojito`（DisplayName `mojito`，Administrators，
     密码 `mojito`，PlainText）——非空密码避免空密码自动登录失败；
   - `AutoLogon`: Enabled，Username `mojito`，密码 `mojito`，`LogonCount=1`。
4. **SetupComplete.cmd**：导入 `mjt.crt` 到 Root/TrustedPublisher，
   `pnputil /add-driver C:\Windows\System32\drivers\mojito_touch\mojito_touch.inf /install`，
   记录 HIDClass 设备、驱动 Status、`bcdedit /enum {current}` 到
   `C:\Windows\Temp\mjt_setupcomplete.log`。

构建 helper 与 WIM/ESP：

```bash
# helper（产物 mjt_init.exe）
SDK_PKG=/path/to/YARP/private/woa/sdk/pkg CLANG_BIN=/path/to/clang/bin \
  bash repro/woa/ufs-winpe/src/build_helper.sh /tmp/mjt_init.exe

# WIM（基线 boot_winpe_touch_ufs27.wim，index 2）
cp boot_winpe_touch_ufs27.wim boot_winpe_touch_ufs28.wim
wimlib-imagex update boot_winpe_touch_ufs28.wim 2 <<'WIMEOF'
add /path/mjt_init.exe /Windows/System32/mjt_init.exe
add /path/mojito_touch.inf /Windows/System32/drivers/mojito_touch/mojito_touch.inf
add /path/mojito_touch.cat /Windows/System32/drivers/mojito_touch/mojito_touch.cat
add /path/mojito_touch.sys /Windows/System32/drivers/mojito_touch/mojito_touch.sys
add /path/mjt.crt /Windows/System32/drivers/mojito_touch/mjt.crt
WIMEOF

# ESP：在 ufs27 ESP 上原位扩展替换 /sources/boot.wim（4K FAT32）
cp --reflink=auto esp_touch_ufs27.img esp_touch_ufs28.img
python3 repro/woa/touch-winpe/src/fat32_ext.py replace \
  esp_touch_ufs28.img /sources/boot.wim boot_winpe_touch_ufs28.wim
```

作者机指纹（2026-12-16 晚）：
- `mjt_init.exe` 74,752 B
  `54155a5c960e0925528dd448195a9a7b74c4f1430b3220494e723f47292301cc`
- `boot_winpe_touch_ufs28.wim` 652,703,637 B
  `c9a17c66db534e050c3f388449817a9705ad1eeed5cc88b1a244e94875886bfb`
- `esp_touch_ufs28.img` 1,073,741,824 B
  `23d1c3fa7d86f311848f3a5e3739d6b86e1bb0b3ecdc335699ee094a78de4a4d`
- `mojito_touch.sys`、`.inf`、`.cat` 见上一节（可复现性：同源码重建尺寸
  相同，PE timestamp/路径与 catalog 时间戳不同，哈希不要求逐字节一致）。

## 5. 实机写入与验证

EDL（LUN4 `boot_a`、LUN0 ESP），写前已有备份：

```bash
tools/edl.sh w boot_a /abs/path/wrapped_boot_dual2_acpi182_target1.img --lun=4
tools/edl.sh r boot_a /tmp/boot182_verify.img --lun=4
tools/edl.sh w sunuefi_esp /abs/path/esp_touch_ufs28.img --lun=0
tools/edl.sh r sunuefi_esp /tmp/esp28_verify.img --lun=0
tools/edl.sh reset
```

实机流程：UEFI → WinPE ufs28 helper 显示 `mjt ufs28 ...` →
`mjt ufs28 INSTALL OK (reboot in 30s)` → 自动重启 → Windows Boot Manager →
首次引导（specialize/oobeSystem + PnP 安装触摸驱动）→ 自动登录到 `mojito`
桌面 → 触屏可用（用户确认）。`mojito_ufs` 仍从 `W:\Windows\System32\drivers\`
加载；`mojito_touch` 以 `ACPI\MJT3653\0` 绑定并创建 VHF HID 子设备。

写入前 `boot_a`（acpi181 target1）备份于作者机
`private/analysis/before_acpi182_boot_a.img`，sha256
`2320497b8757f5db1b1a748b03b89d9b00e2ebfa265dc552ba4b8656792252d8`。

## 6. 排错提示

- 若 `mjt ufs28 FAILED`：看弹框的 `touchcopy` / `touchdrv` /
  `setupcomplete` / `bcd*` 与 `X:\dism_touch_out.txt` 日志；
  `touchcopy` 必须为 5（4 文件 + sys 到 drivers 根），`touchdrv=0`。
- 若 Windows 进入桌面但无触摸：在 Windows 设备管理器看
  `ACPI\MJT3653` 是否有黄色感叹号；检查
  `HKLM\SYSTEM\CurrentControlSet\Services\mojito_touch\Status`：
  - `Phase` 停在 `d0-entry`/`map-failed`：TLMM 映射问题；
  - `VhfCreateStatus` 非 0：检查 `vhf.sys` 服务与 INF `LowerFilters`、
    `testsigning` 是否启用在 BCD 正确启动项；
  - `FrameCount` 0：SPI/复位/固件下载失败，看 `FwDownloadStatus`；
  - `FrameOk` 增长但 `TouchFrames` 0：IC 固件格式或面板未连续刷新
    （Windows 基本显示下应连续刷新；必要时回读 `FwFmtByte/FwByte13`）。
- 若登录界面仍显示 `Other user`：检查
  `C:\Windows\Panther\setuperr.log`、`UnattendGC\setuperr.log` 和
  `C:\Windows\Temp\mjt_setupcomplete.log`；不要再次使用 ufs27 的
  `SkipMachineOOBE/SkipUserOOBE` + 空密码组合，已由 ufs28 取代。
- 若需回退固件：写回 acpi181 target1 备份镜像（sha256 `2320497b…`）；
  分区布局/GPT BIT1 不需要改动。

## 7. 本阶段之后的清单

- 正式显示/GPU（Adreno 830 WDDM/UMD 或参考驱动移植）、亮度/背光；
- 电源/音量按键 HID（SPMI/PMIC）与 USB host（DWC3 host + `PNP0D10`）；
- 电池/充电、音频、传感器/相机等（Wi‑Fi/蓝牙已由 acpi191–acpi201 打通，见
  [`woa-acpi191-201-wcn-pcie.md`](woa-acpi191-201-wcn-pcie.md)）；
- 双启动默认项/菜单整理与恢复通道说明。