# UEFI FD / APP 构建素材

本目录补齐 UEFI 侧公开材料缺的一块：**`mojitoProbePkg` 骨架**。它此前只存在
于作者工作树（`upstream/Mu-Silicium/Platforms/Xiaomi/mojitoProbePkg`，未跟踪），
没有它 `tools/mojito_product_prepare.py` 无法从 probe 生成 product，FD 也
无法重建。2026-12-07 clean-room 时发现并打包。

> **工作树当前为 acpi230（seq=230，2027-01-02 攻坚 4）**：在 acpi229（WCN0
> `GIC_SPI 141`→GSIV 173 中断 + `Pptt.aslc`）基础上，把 GPU ZAP、ADSP PAS/PIL
> 与 144 Hz 显示时序从 UEFI 预初始化迁回 Windows 驱动：DSDT `GPU0` 改静态设备，
> `woa-win-firmware-prepareboot.patch` 移除早期 `MojitoGpuInit()`/`MojitoAdspInit()`/
> `MojitoDisplayTimingInit()` 调用且不再注入 PrepareBoot 块；UEFI 保持 DWC3
> 保留状态交接（干净 stop 试验 seq=231 失败已回退）。指纹：FD `38a1b95d…`、
> 合体 target=1 seq=230 `c2f1a97e…`、zero `50d569d9…`；详见
> [`stages/woa-acpi230-ht4-win-ownership.md`](stages/woa-acpi230-ht4-win-ownership.md)。
> 此前 acpi222–acpi229：acpi222–228 为 EBS 诊断演进（`EbsMarkerDxe` 当前启动变量
> `MojitoEbsBoot/MojitoEbsDiag/MojitoEbsRaw` 与 `read_ebsdiag.ps1`；跨启动持久化
> 受只读存储限制未实现，`sfs=9/0 bio=125/0 wb=0`），acpi229 为 WCN0 中断资源 +
> Pptt，见 [`stages/woa-acpi229-wlan-irq.md`](stages/woa-acpi229-wlan-irq.md) 与
> [`stages/woa-acpi228-ebs-diag.md`](stages/woa-acpi228-ebs-diag.md)。
>
> **cleanroom 基线快照：acpi221（2026-12-22 夜间；2026-12-24 复核；当前源码/设备运行 acpi230 见上）**：`EbsMarkerDxe`
> 三套 `WL_LAYOUT`（旧 winload 26100.6584、官方 26300 winload 26100.9444 /
> ntoskrnl 26300、Windows 更新 26100.10248/UBR 10251 及 10253）。指纹：
> FD `c16a7b9b…`、合体 target=1 `1c3441f6…`（seq=221）、零请求页
> `455f6bb0…`；详见下方 `2026-12-22 夜间 acpi221 更新` 与
> [`stages/woa-acpi221-winload-10248.md`](stages/woa-acpi221-winload-10248.md)。
> 以下保留 acpi217–acpi220 的同步记录。

> **2026-12-17 下午同步**：`mojitoProductPkg/` 快照与补丁已更新到
> **acpi217（在 acpi216 ADSP/电池基础上，UEFI 144Hz MDSS 时序 +
> Windows `qcom_gpu` 144v8 固定 3840×2560@144）**；此前快照为 acpi216。
> acpi217 新增 `MojitoDisplayTiming.c/.h`、`woa-display-144.patch`（产品树
> 接入与 `MemoryMapLib.c` 的 MDSS 窗口），Windows 侧补丁脚本见
> [`../woa/gpu/patch_qcom_gpu_144.py`](../woa/gpu/patch_qcom_gpu_144.py)。
> 验证边界见文末“2026-12-17 下午 acpi217 复现更新”。历史 acpi216 的
> ADSP PAS/PIL、DSDT `BAT0`、`woa-adsp-battery.patch` 与
> `woa-adsp-ramlog.patch` 保留。

> **2026-12-21 下午同步（acpi218）**：修复 Fedora 启动回归。新增产品树补丁
> `woa-win-firmware-prepareboot.patch`（GPU ZAP/ADSP PAS 初始化从 ProductCore
> 早期移到 `PrepareBoot` 的 Windows 路径），Fedora 恢复到 KDE 桌面；产品
> overlay 无新增文件。指纹更新到 acpi218（FD `c90216f9…`，target1
> `cf5fb615…`，seq=218），详见文末“2026-12-21 下午 acpi218 复现更新”与
> [`stages/woa-acpi218-firmware-prepareboot.md`](stages/woa-acpi218-firmware-prepareboot.md)。
>
> **2026-12-21 UCSI 更新（acpi219）**：`repro/uefi/mojitoProductPkg/AcpiTables/Dsdt.asl`
> 增加 `\_SB.UCSI`（`_HID "MJTUC001"`）+ `CON0`（`_ADR 0`、`_UPC`、`_PLD`
> 与 URS 同 GroupToken/Position），配合 Windows 侧
> [`../woa/usbc/`](../woa/usbc/README.md) 的 `mojito_ucsi` + `mojito_batt`
> 0.4.0.0 让 Windows 原生 `UcmUcsiCx` 栈接管 USB-C/PD；指纹更新为 FD
> `16cce94e…`、合体 target=1 `2bfaa87a…`（seq=219），详见
> [`stages/woa-acpi219-ucsi.md`](stages/woa-acpi219-ucsi.md)。
>
> **2026-12-21 Windows 侧更新（UEFI 快照 acpi217/acpi218/acpi219）**：
> 新增 `qcom_gpu` 144v14 五模式补丁
> [`../woa/gpu/patch_qcom_gpu_multimode.py`](../woa/gpu/patch_qcom_gpu_multimode.py)
> 与独立刷新率工具 [`../woa/refresh/README.md`](../woa/refresh/README.md)
> （`mojito_refresh.sys` + `Mojito Refresh.exe`），实测 30/60/90/120/144
> 硬件时序切换；Windows 原生设置/`ChangeDisplaySettingsEx` 刷新率切换已于
> 2026-12-30 通过 `mojito_refresh` native hook-only 修复（同步 `qcom_gpu`
> `ctx+0x924` + MDSS 时序，见 `../woa/refresh/README.md` §6）。
> 同日修复 Windows NT36536 触摸空闲 WDT 卡顿
> （[`../woa/touch-hid/README.md`](../woa/touch-hid/README.md)，
> `mojito_touch` 1.2.0.0：GPIO162 IRQ 触发读取 + TB522FU 110 字节报告）。
> UEFI FD/APP 不需要重建。
>
> **2026-12-22 夜间 acpi221 更新（Windows 更新 26100.10248/10251 卡徽标修复）**：
> Windows Update 把 cleanroom 的 `winload.efi`/`ntoskrnl.exe` 升到
> `26100.10248`（UBR 10251）后，acpi220 只认 6584/9444 布局导致卡 Windows
> 徽标；acpi221 新增 `mLayoutNew10248` 第三套布局。指纹：FD `c16a7b9b…`、
> 合体 target=1 `1c3441f6…`（seq=221）、zero `455f6bb0…`；详见
> [`stages/woa-acpi221-winload-10248.md`](stages/woa-acpi221-winload-10248.md)
> （含 Windows 更新中断/卡徽标的处置流程）。
>
> **2026-12-22 acpi220 更新（官方 26300 WinPE / cleanroom）**：
> `EbsMarkerDxe` 增加对 Windows 11 26300（winload 26100.9444 / ntoskrnl
> 26300）PE 布局的支持，同时保留旧 26100.6584 布局；修复官方 26300 ISO
> WinPE 卡静态徽标。指纹更新为 FD `7d18fb21…`、合体 target=1
> `151fea1c…`（seq=220）、zero `82a06515…`，详见
> [`stages/woa-acpi220-winload-26300.md`](stages/woa-acpi220-winload-26300.md)
> 与官方 ISO cleanroom 步骤
> [`../woa/cleanroom-26300/README.md`](../woa/cleanroom-26300/README.md)。

## 命名约定（2026-12-11）

产品/用户可见标识统一用 `mojito`：fastboot 的 `product` 返回
`mojito-sunuefi`，`serialno` 和 USB 描述符是 `SunUEFI-mojito`。
`tools/mojito_product_prepare.py` 在生成 product 包时自动替换这几处字符串。

**不要跟着改**的 `piano`：

- `Piano*` C 文件/符号（`PianoKeys`、`PianoFastboot`、`PianoProduct*` 等）——
  上游 SunUEFI 的 API/文件名，改了会让 downstream 无法同步；
- `\EFI\Piano\...` 启动路径和 `piano.toml`——现有 ESP/构建布局的一部分；
- `xiaomi,piano*` DT compatible（面板/RTC/内存等）——硬件匹配契约，
  改了会直接破坏 Linux 启动或设备探测。

只有用户能看到的字符串才用 `mojito`；内部继承名保留并在文档里注明。

> 2026-12-11 branding 后的 cleanroom FD 是 3,145,728 B / `284308a2…`；
> 该 FD 已随 dual2 合体镜像（`c94461b6…`）刷入 `boot_a` 并进入 Fedora。
> 下文 `075ee657…` 是改名前的出货 FD，保留作对照。

## 文件

| 文件 | 说明 |
|---|---|
| `mojitoProbePkg/` | 25 个作者文件：`DeviceBuild.py`（FD_BASE/FD_SIZE/SecureBoot=0）、`mojitoProbe.dsc/.dec/.fdf`、`mojito.toml`、`piano.toml`、`native-memory-map.json`、`native-modules.json`、`MemoryMapLib`、`ConfigurationMapLib`、`RamLogSerialPortLib`、`Stage0BootManagerLib`（含 `FoundationProbe.c`；`PianoKeys.c` + `PianoKeysLifecycle.h` 与 Project-SunUEFI `uefi/core/input/` 逐字节相同，GPL-2.0-only，见 `THIRD_PARTY.md`）、`CapsuleArchNullDxe` |
| `mojitoProductPkg/` | WOA 产品 overlay 源码快照（不是整包）：`AcpiTables/`（acpi230：acpi216 基底 `UFS0`/`TCH0`/`KEY0`/`BTHU`/`MMU0`/`BAT0` + `UUPC`/`URS0`/`USB0`/`UFN0` + acpi219 `UCSI`/`CON0` + **静态 `GPU0`**（`HMRG0830`，7 中断 + `0x03D00000/0x000E0000`）；FADT/GTDT/MADT/PPTT/AcpiTables.inf）、`Applications/AcpiProbe/`、`Applications/ProductCore/MojitoPcieInit.c/.h` + `MojitoPcie0PhySeq.h` + `MojitoPcieSsdt.asl/.h`（WCN0 动态 SSDT 含 GSIV 173 中断）、`MojitoGpuInit.c/.h` + `MojitoGpuSsdt.asl/.h`（历史/诊断代码，acpi230 起无调用点，GPU ZAP 由 `qcom_gpu` KMD 完成）、`MojitoAdspInit.c/.h`（历史/诊断代码，acpi230 起无调用点，ADSP 由 `mojito_batt` 驱动加载）、`MojitoDisplayTiming.c/.h`（历史/诊断代码，acpi230 起无调用点，144 Hz 由 KMD 应用）、`Drivers/EbsMarkerDxe/`。必须在 `mojito_product_prepare.py` 生成后复制到产品包 |
| `prepare_simpleinit-ui-hooks.patch` | SunUEFI `tools/prepare_simpleinit.py` 的 1 行修复：写 manifest 时 `ui_hooks` 改用最终状态重算，否则 seal 报 `SimpleInit product UI/reboot hooks changed` |
| `woa-simpleinit-prepare-boot.patch` | SunUEFI 根目录应用（`git apply`）：运行时协议 rev5 `PrepareBoot`、`PianoBootPolicy.c`/pump lib 包装、`PianoUsbService.h` 诊断标记、`tools/prepare_product_ui.py` 在 SimpleInit `boot/efi.c` 的 `LoadImage` 前调用 `PianoProductPrepareBoot(dp)`、`simpleinit_build_identity.py` 纳入 `efi.c`（acpi187） |
| `woa-usb-ufn-handoff.patch` | `Mu-Silicium` 根目录 `patch -p1`（在 `mojito_product_prepare.py` 之后）：产品 `PianoUsbController.c` 的 Windows/UEFN 交接（保留 DWC3 状态到 EBS、先 fence 再切 USB0 SMMU identity、诊断标记）与 `PianoUsbHost.c/.h` 的 `PianoUsbHostStartForWindows`（acpi187/190） |
| `woa-win-firmware-prepareboot.patch` | `Mu-Silicium` 根目录 `patch -p1`（在 `woa-display-144.patch` 之后）：**acpi230 起**仅从 `PianoProductCore.c` 移除早期 `MojitoGpuInit()`/`MojitoAdspInit()` 调用，并从 `PianoUsbControllerServicePrepareBoot()` 移除早期 GPU/ADSP 初始化块、移除 `MojitoDisplayTimingInit()` 调用；不修改 `PianoUsbController.c` 的 DWC3 保留交接（acpi218 时期的 PrepareBoot GPU/ADSP 块为历史，已删除） |
| `product-bringup.patch` | 出货 FD（`075ee657…`）里有、但 `uefi/core` 里没有的 3 处上机修复：`MemoryMapLib.c` 的 DRAM_01..11 真实 16 GB 映射（否则 UEFI 下 Linux 只有约 424 MB）、`PianoProductMemory.c` 的 cold-HOB 回退（`NoColdHob`）、`PianoProductCore.c` 的 direct-entry 诊断。`mojito_product_prepare.py` 之后、`DeviceBuild.py` 之前 `patch -p1` |

生成物不在内：`FoundationProbeTable.h`、`FoundationProbe.fdf.inc` 由
`tools/mojito_uefi_gen_foundation_table.py` 重新生成；`__pycache__` 忽略。
`mojitoProbe.dec` 在作者树本来就是 0 字节（DSC 不依赖其内容），照原样保留。

注意：`sources/uefi_ref/Project-SunUEFI/uefi/platforms/mojitoProbePkg/` 是
早期从 pianoProbePkg 改名来的快照（`DeviceBuild.py` 里还是 `pianoProbePkg`），
**不是**构建源；以本目录为准。

## WOA 阶段固件与源码快照（acpi230/HT4 + acpi229 WCN0 中断 + acpi221 基线）

Windows/WinPE 线叠加在 `mojito_product_prepare.py` 生成的产品包之上，**不会**
改 `mojitoProbePkg` 骨架。当前 `repro/uefi/mojitoProductPkg/` 是产品 overlay
（只含需要覆盖/新增的文件）：

- `AcpiTables/`：`Dsdt.asl`（`UFS0`=`MJT8750`、`TCH0`=`MJT3653`、
  `KEY0`=`MJT4B59`、`BTHU`=`HMRB7861`、`MMU0`=`HMRI8750`、`BAT0`=`MJTB0001`、
  `UUPC`/`URS0`/`USB0`/`UFN0` 双角色、`UCSI`=`MJTUC001`/`CON0`，以及
  **acpi230 静态 `GPU0`**=`HMRG0830`（7 中断 + `0x03D00000/0x000E0000`，不再
  依赖动态 SSDT））、`Fadt.aslc`、`Gtdt.aslc`、`Madt.aslc`、`Pptt.aslc`、
  `PianoAcpi.h`、`AcpiTables.inf`；
- `Applications/AcpiProbe/`（ACPI 表探测应用，DSC/FDF 引用）；
- `Applications/ProductCore/MojitoPcieInit.c/.h`、`MojitoPcie0PhySeq.h`、
  `MojitoPcieSsdt.asl/.h`（PCIe0 + WCN7861 + 动态 SSDT `WCN0`）；
- `Applications/ProductCore/MojitoGpuInit.c/.h`、`MojitoGpuSsdt.asl/.h`
  （历史/诊断代码：acpi208 起 UEFI 加载 ZAP 后动态装 `GPU0` SSDT；**acpi230/HT4
  起无调用点**，ZAP PAS/PIL 已迁到 Windows `qcom_gpu` KMD `mojito_zap.c`）；
- `Applications/ProductCore/MojitoAdspInit.c/.h`（历史/诊断代码：acpi216 从 ESP
  `\fw\adsp\` 加载原厂 ADSP；**acpi230/HT4 起无调用点**，现由 `mojito_batt`
  驱动从 `drivers\mojito_adsp\` 加载）；
- `Applications/ProductCore/MojitoDisplayTiming.c/.h`（历史/诊断代码：acpi217
  UEFI 预写 3840×2560@144；**acpi230/HT4 起无调用点**，显示时序由 `qcom_gpu`
  KMD `DpuInitialize`/`A830DpuSetRefresh` 拥有；详见
  [`stages/woa-acpi217-display-144.md`](stages/woa-acpi217-display-144.md)）；
- `Drivers/EbsMarkerDxe/`（EBS/SVAM 诊断驱动；acpi221 起支持三套 `WL_LAYOUT`：
  旧 winload 26100.6584、winload 26100.9444 / ntoskrnl 26300，以及 Windows
  更新 26100.10248 / UBR 10251（10253 沿用同一布局））。

当前 `patches/` 全量补丁与顺序（均在生成产品包之后应用；`product-bringup`
在产品目录，其余在 Mu-Silicium 根目录）：

| 顺序 | 补丁 | 作用/阶段 |
|---:|---|---|
| 1 | `../product-bringup.patch`（相对 `mojitoProductPkg/`） | 真实 DRAM 行、cold-HOB 回退、direct-entry 诊断（acpi160 基础） |
| 2 | `woa-diagnostics-product.patch` | `EnableACPIFallback=1`、`LLCC_LPI` 映射、DSC/FDF 接入 `AcpiTables`/`AcpiProbe`/`EbsMarkerDxe` + `AcpiTableDxe`/`AcpiPlatformDxe`/`ACPITABLE`；**必须在 product-bringup 之后应用** |
| 3 | `woa-ufs-smmu-identity.patch` | UFS stream 0x60 SMMU CB → S1-off identity（acpi178） |
| 4 | `woa-touch-ebs-release.patch` | 触摸 EBS 用纯 MMIO 释放 GPI（acpi180） |
| 5 | `woa-usb-ufn-handoff.patch` | Windows/UEFN DWC3 保留交接、USB0 SMMU identity、`PianoUsbHostStartForWindows`（acpi187/190） |
| 6 | `woa-pcie-wcn.patch` | 接入 `MojitoPcieInit.c` + `gEfiAcpiTableProtocolGuid`，在 ProductCore 发布 ESP 后调用（acpi192–201） |
| 7 | `woa-gpu-zap.patch` | 接入 `MojitoGpuInit.c` + `gQcomScmProtocolGuid`、`MojitoGpuInit()` 调用；`NativeProbe.c`/`PianoNativeImages.h` 增加原生模块结果记录与 `ScmDxeCompat` 门控（acpi208） |
| 8 | `woa-adsp-battery.patch` | 接入 `MojitoAdspInit.c`、`PianoProductCore.c` 调用 ADSP 加载；`PianoDwc3Device.c` 控制台基址 `0xA8200000`；DSDT `BAT0` 由 overlay 快照带入（acpi216） |
| 9 | `woa-display-144.patch` | 接入 `MojitoDisplayTiming.c`（`ProductCore.inf`/`PianoProductCore.c` 在启动窗口前调用）并在 `MemoryMapLib.c` 映射 MDSS `0xAE00000/0xA0000`（acpi217） |
| 10 | `woa-win-firmware-prepareboot.patch` | acpi218 曾把 GPU/ADSP 从早期 ProductCore 移到 `PrepareBoot`；**acpi230 起**仅移除早期 `MojitoGpuInit()`/`MojitoAdspInit()`/`MojitoDisplayTimingInit()` 调用，不注入 PrepareBoot GPU/ADSP 块，不修改 DWC3 保留交接 |
| 11 | `woa-diagnostics-outside.patch` | `PcdDebugPropertyMask=0x02` 关 ASSERT deadloop、DxeCore `GetMemoryMap` 排序 |
| 12 | `mu-secureboot-multi-fs.patch` | `SecureBootHandlerLib` 支持多个 SimpleFileSystem handle |
| 13 | `woa-partitiond-bit1-expose.patch` | `PartitionDxe` 放行 GPT BIT1 的 Windows 分区（acpi181；修复 Android SPSS panic） |

另外：
- SunUEFI 根目录补丁（在重建 SimpleInit 之前）：`prepare_simpleinit-ui-hooks.patch`
  （1 行 manifest 修复）、`woa-simpleinit-prepare-boot.patch`（runtime rev5
  `PrepareBoot` + SimpleInit `LoadImage` 前调用 + `simpleinit_build_identity.py`
  纳入 `efi.c`；acpi187）以及 `woa-adsp-ramlog.patch`（acpi216：
  `RamOnlySerialPortLib/RamLog.c` 基址 `0xA3500000`→`0xA8200000`，避开
  ADSP PAS carveout；`prepare_simpleinit.py` 的 `prepare_defaults` 幂等化，
  允许重复重建 SimpleInit）。
- `woa-disable-uefi-touch.patch` 是 acpi179 的**历史过渡**，已被 `woa-touch-ebs-release.patch`
  取代，当前不要应用。
- 历史阶段文档中出现的旧 `Dsdt.asl` 覆盖步骤仅适用于当时快照；当前统一复制
  整个 `repro/uefi/mojitoProductPkg/.` overlay。各阶段指纹保留为当时作者机记录。
- cleanroom 基线 acpi221 指纹：FD（3,145,728 B）
  `c16a7b9b183b0ca0d9bfc6f23e70f14407fd6b530407850b06743679fb9c49e6`；
  合体 BOOT target=1（seq=221）
  `1c3441f6c5bd5be1d513407665a459878ebe6ee1733e770d1e1f740eff3e241c`；
  零请求页 `455f6bb0841235927fc03ce5bd67b6e879d6274f97a32f19c6ba9c13c1294095`；
  `EbsMarkerDxe.c` `11d422ff8364538ad0a9c6e2141362dc4ecf17ee314df3a36f83b05a6b59f386`。
  详见 [`stages/woa-acpi221-winload-10248.md`](stages/woa-acpi221-winload-10248.md)。
  当前 acpi230/HT4（静态 `GPU0` + 移除 UEFI GPU/ADSP/144 预初始化）指纹：
  FD（3,145,728 B）
  `38a1b95dee73d9f07a1fdfb8ee6e24d5faeaa42beb813336926416ef33c65d4a`；
  合体 BOOT target=1（seq=230）
  `c2f1a97e7b4d9338d8114339d560262001842bf8a93b47bfab138fbd4c995561`；
  零请求页/zero 合体
  `50d569d96d09e471bbca9833f3c3042197dbbbd85b74fb9e7aaaf5b6b1520f0b`；
  详见 [`stages/woa-acpi230-ht4-win-ownership.md`](stages/woa-acpi230-ht4-win-ownership.md)。
  历史 acpi229（WCN0 中断 + Pptt）指纹：FD（3,145,728 B）
  `1b4214e189b28bf0a643723fbabed6c0e7170d884550910938e17ab2ef05de12`；
  合体 BOOT target=1（seq=229）
  `83cdda43b08aa8beb1ae9eada6315eecdd4c128f066de55247ec57f0eff3cfb9`；
  零请求页/zero 合体
  `25a5cefa0f4f61529d88f7f0a2abac7c942ec7342cdfbd1db9dcac754a697a80`；
  详见 [`stages/woa-acpi229-wlan-irq.md`](stages/woa-acpi229-wlan-irq.md)。
  历史 acpi228（EBS 诊断版）指纹：FD（3,145,728 B）
  `e374004cfd98587222494c5d4eadff38b55e8cf5f0bd2b8666ae76b7fe009f9f`；
  合体 BOOT target=1（seq=228）
  `3d0500e0a6ef6647f34c18396734b573953447b5a15458ce5bec426c9b38e885`；
  零请求页/zero 合体
  `bba1735de93610ed56ae9a77ec561ce8ddb4e20a0cd7ed295bbfa79b0cc36301`；
  `EbsMarkerDxe.c`（122,890 B）
  `91ad42eedcdf2868fe6c65ee07019e560230805adb9869352a006773cb584ddb`；
  详见 [`stages/woa-acpi228-ebs-diag.md`](stages/woa-acpi228-ebs-diag.md)。
  历史 acpi220 指纹：FD（3,145,728 B）
  `7d18fb214c73c1f9ecb9269bb512afdc0aea2e1d368e59503c4390acca81078e`；
  合体 BOOT target=1（seq=220）
  `151fea1c211a27a0ed24b78da6861a458d31293df65863460698fa303121a834`；
  零请求页 `82a06515309b32908ff4549787a74a839a28dc58774bb32f448177e356bd3f86`；
  `EbsMarkerDxe.c` `7e56df5fea61985d24529be1eeecb0dc07c978cf88495d605b1a8ea3644385ca`。
  详见 [`stages/woa-acpi220-winload-26300.md`](stages/woa-acpi220-winload-26300.md)
  与 [`../woa/cleanroom-26300/README.md`](../woa/cleanroom-26300/README.md)。
  acpi219 历史指纹：FD（3,145,728 B）
  `16cce94e2f30c25004d7d2118140d64910f439cad863ff20a39e7d05004d1357`；
  合体 BOOT target=1（seq=219）
  `2bfaa87af2854a0d63354a8c7bfab7af1ba3ba8ce044f2443508b65e32c80cfd`；
  零请求页 `ba2390604f68c9e65357e3a54df293c009d8fc0e38ef20fe1154de1332db2d19`；
  `Dsdt.asl` `f4f72903f7dcb5e5c01b455fe1f1ee305bcbf012fc25925e4f66b63ffc717069`。
  acpi218 历史指纹：FD
  `c90216f9ba64eb95474b88711c56f305c3eb8a38f4faa025dac8a898083fb647`；
  合体 BOOT target=1（seq=218）
  `cf5fb6155e2cd7f32d2c789af68317e4182c14cc84191d8cd355ccf3a83ad91d`；
  零请求页 `e647177558cc45356c507a4269c1110b5a722e2200fecbabc4f4ce18b90489ea`。
  acpi217 历史指纹：FD
  `ecd0dc9c363c135699281d14baa2822f7dfe4afc63de9bb35aa9452bed8b9fc6`；
  合体 BOOT target=1（seq=217）
  `dd9b3adc98307686d5e3691303eabe88e0155c01d70d4fac3c6ed535de93eabe`；
  零请求页 `c46d3fae8a49bfa474a5d19931d3be0c48403452b406e455c2f78797b43a56a6`。
  Windows 驱动侧：`qcom_gpu.sys` 144v8/144v14（Erhai 26.12.4.137 原文件
  220,808 B `72112edd…`；v8 输出未签 220,808 B `668e787f…`、签名后
  220,688 B `f289fbf4…`；v14 五模式输出未签 220,808 B `7e43a24b…`、
  签名后 220,696 B `ce0a6c08…`）；详见
  [`../woa/gpu/README.md`](../woa/gpu/README.md)、
  [`../woa/gpu/patch_qcom_gpu_144.py`](../woa/gpu/patch_qcom_gpu_144.py)
  与多模式工具 [`../woa/refresh/README.md`](../woa/refresh/README.md)。
- acpi216 历史指纹：FD（3,145,728 B）
  `890f547fa629423f97d0f37ee0ca44bb0b4ab3e4dc40ecc0c9c5c0a02d3a7fca`；
  合体 BOOT target=1（seq=216）
  `a0cf4d894dce522ecf2ab0b33e63bba108656e2a15fb745bc2512970944aa7cc`；
  零请求页 `6013966240bf5ef31236f13a822e46f67a837f80c150756bf0963bb3072b46e1`。
  SimpleInit 26,828,800 B
  `594ca7f160bb097c313cb505edc431c6ba14afbad219172b256eeb61622627f5`；
  APP payload 26,828,864 B
  `3cfb23b6c08206d10fe96cea9e70be8f4559ffd84191da489f6ababb42528a1f`。
  本机原厂 ADSP 固件（ESP `\fw\adsp\` 共 68 文件，不入库）：
  `adsp.mdt` `0b23e798…`、`adsp_dtb.mdt` `7c4b1195…`。
  acpi208 历史指纹：FD
  `f5f4623978754a3eb9e9e02ebadddfca81057c68460070e103a96fb695bb50ee` /
  target1 `f955c0c5566eb87b733d9bf5dd7d24b4b50dff723eeef36bd8349170ea0bb1a9`
  / zero `2134971fd97fd71b811149e26897147f420a262973f89eb85387b11d293a5ab6`；
  本机原厂 `gen80000_zap.mbn`（ESP `\fw\gen80000_zap.mbn`，不入库）
  `80eeed4d09cb1e22b6b1532da161e3b50079338ca2f28ee7fb01a6bf6a7bf8f0`。
  acpi202（静态 `GPU0`）历史指纹：FD
  `25b248d53c3d9aa86581c3c88b6bd0bcf086bad2332379fa0031744cc905bfba` /
  target1 `e6ad880c7c536c1efd002819aa25aaa8d6bbf4a3d54ad1ef3744a9c32a3ae420`
  / 零请求页 `52dae6710f35d7fb8b088c2c0eefcf4acc0ac03aa7329915f69f68eeeb179f12`。
  acpi201（Wi‑Fi/蓝牙）历史指纹：FD
  `dbfc3dd1fdbefc56943bcf091fcd34f66d277b61aacedaea1a51f52a735451c3` /
  target1 `26a2205240bdaf794a003b8e4112b6ca9c9f16c9cd99651710745520d1ea05d2`。
  历史里程碑：acpi175 WinPE Setup、acpi177/178 UFS、
  acpi179/180 触摸、acpi181 Android 共存、acpi182 触摸 HID、acpi183 按键+
  维护 helper、acpi187–190 USB 直连/管理员修复、acpi191–201 WCN7861、
  acpi202 Adreno 830 GPU/显示/背光、acpi208 UEFI PAS/PIL ZAP 标准收口、
  acpi216 UEFI PAS/PIL 启动 ADSP + Windows 真实电池、acpi220 官方 26300
  WinPE/cleanroom（winload 新布局）、acpi221 Windows 更新 26100.10248/10253
  布局、acpi222–228 当前启动 EBS 诊断变量（跨启动持久化受只读存储限制未实现）。
  完整逐阶段文档见 [`stages/`](stages/)、
  [`stages/woa-acpi191-201-wcn-pcie.md`](stages/woa-acpi191-201-wcn-pcie.md)、
  [`stages/woa-acpi202-gpu-display.md`](stages/woa-acpi202-gpu-display.md)、
  [`stages/woa-acpi208-gpu-zap.md`](stages/woa-acpi208-gpu-zap.md) 与
  [`stages/woa-acpi216-adsp-battery.md`](stages/woa-acpi216-adsp-battery.md)。

## Pin

| 组件 | pin |
|---|---|
| Project-SunUEFI | `cb9518d` |
| upstream/Mu-Silicium | `8471e47`（SunUEFI 子模块记录值） |
| upstream/Mu-Silicium/Mu_Basecore | `64f4789` |
| upstream/simple-init | `3d66a6e7` |
| 固件补丁 | `$SUN/patches/firmware/series.json`（9 个：mu-basecore、mu-silicium、simple-init、input-hotplug 等） |

## 构建顺序（作者机验证路径，2026-12-17 审计更新）

```bash
SUN=$PWD/sources/uefi_ref/Project-SunUEFI
MU=$SUN/upstream/Mu-Silicium
KIT=$PWD/release/TB522FU-UEFI   # 或本仓库检出路径
P=$MU/Platforms/Xiaomi/mojitoProductPkg
export MOJITO_ROOT=$PWD SUNUEFI_ROOT=$SUN MOJITO_TOOLCHAIN=$SUN/build/host-tools/usr/bin
cd "$KIT"   # 后续工具使用相对 tools/ 与 repro/ 路径

# 0) 干净树 + 子模块 + 官方固件补丁 + SimpleInit 侧钩子
git -C $SUN submodule update --init upstream/Mu-Silicium upstream/simple-init
git -C $SUN/upstream/simple-init submodule update --init libs/freetype
git -C $SUN/upstream/Mu-Silicium submodule update --init \
  Binaries Common/Mu Common/Mu_OEM_Sample Mu_Basecore Silicium-ACPI \
  Silicon/Silicium/OpensslPkg/Library/OpensslLib/openssl
git -C $SUN/upstream/Mu-Silicium/Mu_Basecore submodule update --init \
  BaseTools/Source/C/BrotliCompress/brotli \
  MdeModulePkg/Library/BrotliCustomDecompressLib/brotli \
  MdeModulePkg/Universal/RegularExpressionDxe/oniguruma \
  MdePkg/Library/BaseFdtLib/libfdt \
  MdePkg/Library/MipiSysTLib/mipisyst \
  SecurityPkg/DeviceSecurity/SpdmLib/libspdm
$SUN/.venv/bin/python $SUN/tools/apply_firmware_patches.py
git -C $SUN apply "$KIT/repro/uefi/prepare_simpleinit-ui-hooks.patch"
git -C $SUN apply "$KIT/repro/uefi/patches/woa-simpleinit-prepare-boot.patch"
git -C $SUN apply "$KIT/repro/uefi/patches/woa-adsp-ramlog.patch"

# 1) 放回 probe 骨架
cp -a "$KIT/repro/uefi/mojitoProbePkg" "$MU/Platforms/Xiaomi/mojitoProbePkg"

# 2) vendor/mojito（设备私有 DTB，不入仓）
#    uefi_a dump -> python3 tools/mojito_uefi_foundation_stage.py
#    运行态 /sys/firmware/fdt 去掉 /chosen 的 bootargs/initrd/kaslr-seed/
#    rng-seed/serial-number/uefi-mmap*（只留 stdout-path/phandle）
#      -> vendor/mojito/dtb/mojito.dtb
#    xbl_config_a 偏移 0x8074、142,012 B -> vendor/mojito/dtb/xbl-config.dtb
python3 tools/mojito_uefi_gen_foundation_table.py
# 2b) 真实 DRAM 映射（必须在 product prepare 之前）
python3 tools/mojito_memory_map.py \
  --map $MU/Platforms/Xiaomi/mojitoProbePkg/Library/MemoryMapLib/MemoryMapLib.c \
  --memory-reg memory.reg

# 2c) 本机原厂 ADSP 固件放 ESP（不入库，从自己的 076 包/modem 分区提取）
#     \fw\adsp\ 共 68 个文件：adsp.mdt(0b23e798…)、adsp_dtb.mdt(7c4b1195…)、
#     adsp.b00..b57/b59、adsp_dtb.b00..b02、adspr/adsps/adspua/adspuo/battmgr.jsn
#     无需 base.txt 或任何 skip/noauth marker（acpi216 已固定完整认证）。

# 3) SimpleInit.efi（需主机工具链 + venv + Noto CJK 字体；顺序固定）
$SUN/.venv/bin/python $SUN/tools/prepare_product_handoff.py apply
$SUN/.venv/bin/python $SUN/tools/prepare_product_pump.py apply
$SUN/.venv/bin/python $SUN/tools/prepare_product_ui.py apply
$SUN/.venv/bin/python $SUN/tools/prepare_nv_runtime_guard.py apply
bash $SUN/tools/build_simpleinit.sh --product-gui-pump

# 4) 生成产品包 + 协议头
python3 "$KIT/tools/mojito_product_prepare.py"
cp $SUN/uefi/core/Protocol/PianoNvReady.h \
   $SUN/uefi/core/Protocol/PianoRawPartitionWrite.h \
   $MU/Mu_Basecore/MdePkg/Include/Protocol/

# 5) 叠加 WOA overlay（脚本已 rmtree 产品目录，必须在这之后）
cp -a "$KIT/repro/uefi/mojitoProductPkg/." "$P/"
(cd "$P" && patch -p1 < "$KIT/repro/uefi/product-bringup.patch")
cd "$MU"
for p in woa-diagnostics-product woa-ufs-smmu-identity woa-touch-ebs-release \
         woa-usb-ufn-handoff woa-pcie-wcn woa-gpu-zap woa-adsp-battery \
         woa-display-144 woa-win-firmware-prepareboot \
         woa-diagnostics-outside mu-secureboot-multi-fs \
         woa-partitiond-bit1-expose; do
  patch -p1 < "$KIT/repro/uefi/patches/$p.patch"
done

# 6) 构建 FD
export PATH=$SUN/build/host-tools/usr/bin:$SUN/.venv/bin:$PATH
cd "$P" && $SUN/.venv/bin/python DeviceBuild.py build
# -> $MU/Build/mojitoProductPkg/DEBUG_CLANGPDB/FV/SILICIUM_UEFI.fd
#    （必须恰好 3,145,728 B）
```

`APP payload` 由 `tools/mojito_product_image.py` 的 `app_payload()` 组装；
合体双启动镜像用 `tools/mojito_boot_combined.py`（请求页位于文件偏移
`37556224`：`MOJREQ1\0` + u32 target + u32 seq）。当前 SimpleInit/APP 指纹
见上节。

## 注意

- **Stuart 外部依赖**：`DeviceBuild.py` 会检查 `Mu-Basetools`、`mu_nasm`、
  `onecrypto-bin`。干净树先跑 `stuart_update`（`$SUN/.venv/bin/stuart_update
  -c .../DeviceBuild.py`），或把作者机缓存的
  `Mu_Basecore/BaseTools/Bin/Mu-Basetools_extdep`、`mu_nasm_extdep`、
  `CryptoPkg/Binaries/onecrypto-bin_extdep` 原样放回；否则报
  `Dependency 'onecrypto-bin' is not met`。
- **`.firmware-workspace`**：若树里存在 `build/firmware-workspace/`，
  `firmware_workspace.active_root()` 可能把 seal 校验指向旧工作区。作者机的做法是
  把 `build/firmware-workspace/.firmware-workspace.json` 改名为 `.bak`
  （保持改名），让校验落在主树。
- **顺序必须从干净树开始**：`prepare_product_pump.py apply` /
  `prepare_product_ui.py apply` 必须在 `build_simpleinit.sh` 之前跑；
  `build_simpleinit.sh` 自己只做 pump manifest 的 verify，不会替你 apply UI。
  （acpi216 起 `woa-adsp-ramlog.patch` 已使 `prepare_simpleinit.py` 的
  `prepare_defaults` 对 confd 两处补丁幂等，可重复重建 SimpleInit；若仍遇到
  `Unexpected SimpleInit startup configuration`，先 `git checkout -- . &&
  git clean -fd` 回到 pin 再按 `apply_firmware_patches.py` → pump → ui → build 重来。）
- **FD 基址**：`FD_BASE=0xA7100000`、`FD_SIZE=0x300000`（3 MiB），BootShim 把 FD
  拷到链接地址；FD 大小不变，26.8 MB 的 SimpleInit 走 APPv1/ramdisk。
- **SimpleInit 不是逐字节可复现的**：作者机随 dual2 出货的是 26,824,704 B /
  `6fcf5ecc…`；按本 README 的干净序列（pin + 固件补丁 + pump + ui）重建得到
  26,828,800 B / `a6b100a0…`。2026-12-07 还试过回退出货树缺少的
  `bootdef.c` include、`uefi_pointer.c` input-hotplug，并换用出货时记录的
  Noto CJK SC 字体（`a87df318…`，当前主机 TTC 是 `b76b0433…`），结果仍是
  26,828,800 B（哈希变化但尺寸不变），**没有复现出货字节**。差 4 KiB 的根因
  尚未定位；干净序列作为规范构建路径保留（功能待上机确认），但不要声称
  APP 已逐字节复现。FD 的复现结果见 `../verify/README.md`（只差 7 字节
  编译日期/时间）。
- **验证状态（2026-12-07）**：
  - 作者机同树：本目录 probe + `product-bringup.patch` + 出货 SimpleInit，
    重建 FD 与 `075ee657…` 只差 7 字节编译日期/时间
    （`Dec 6 2026`/`06:24:53`），其余 3 MiB 逐字节一致。
  - 干净树（fresh clone `cb9518d` + 全部 pin + 设备 dump）：按本 README
    全链路成功。SimpleInit 26,828,800 B / `4d919aa6…`，FD
    3,145,728 B / `ca17c08b…`。与作者机产物同尺寸但哈希不同：
    CLANGDWARF `-g` 把绝对构建路径写进二进制（clean SimpleInit 有 31 处
    `cleanroom/uefi/sun`），不是源差异；product 源只差生成的 SimpleInit
    摘要和 `PianoExt4Lib.inf` 的绝对路径。**构建与尺寸可复现，字节
    不可复现**（除非在完全相同的绝对路径下构建）。

## 2026-12-17 复现审计

- **已修复的复现缺口**：
  1. `repro/uefi/mojitoProductPkg/AcpiTables/` 曾停留在 acpi177 描述，现更新
     为 acpi201 快照（含 `BTHU`、`MMU0` 等全部节点）；
  2. 新增 `Applications/AcpiProbe/` 与 `MojitoPcie*`/`MojitoGpu*` overlay；acpi208
     将 `GPU0` 从 `Dsdt.asl` 移入 ZAP 成功后才安装的动态 SSDT，并加入本机
     `uefi_a` 的 `ShmBridgeDxeLA`/`ScmDxeCompat`（20 个 Foundation 原生模块）
     与 `ConfigurationMapLib` 的 `SmcInvokeConfig`；背光 `mojito_bl` 复现目录
     `repro/woa/backlight/`、`repro/woa/gpu/`（见 acpi202/acpi208 阶段文档）；旧
     `woa-diagnostics-product.patch` 的 DSC/FDF hunk 假定 `AcpiProbe` 已在树中，
     在干净生成树上失败；现按“干净生成树 + `product-bringup.patch`”基线重新
     生成，补入 `EnableACPIFallback=1`、`AcpiTables`/`AcpiProbe`/`EbsMarkerDxe`
     接线与 ACPI 模块；
  3. `tools/mojito_product_prepare.py` 改为输出 `PianoProductExitLibNull` 与
     与最终树一致的 `UFS_HCI`/`PCIE_0_WRAPPER`/`PCIE_0_ECAM_MEM` 行（旧版
     输出 `PianoProductExitLib` 与重复 USB PHY 行，和 acpi201 作者树不一致）。
- **已验证**：在干净生成的产品树上复制本目录 overlay 并依序应用补丁
  （acpi201 当时为上表前 10 个；cleanroom 基线 acpi221 为 13 个补丁（acpi228 EbsMarkerDxe 诊断增量、acpi229 WCN0 中断 + Pptt）（ACPI/产品补丁沿用 acpi219，EbsMarker 为三布局）：acpi217 新增
  `woa-display-144.patch`，acpi218 新增 `woa-win-firmware-prepareboot.patch`，
  acpi219 仅更新 Dsdt overlay 的 UCSI 节点；另加 SunUEFI 与 SimpleInit 侧
  补丁）后，
  `patch -p1` 全部无 fuzz，`DeviceBuild.py build` 成功，FD 3,145,728 B。
- **验证边界**：作者机 acpi201 产品树早于 2026-12-11 的 `mojito` 品牌
  字符串提交（`PianoFastboot.c`/`PianoUsbControl.c` 仍是旧的 `piano-sunuefi`
  字符串），且含构建路径/时间；因此干净重建的 FD 哈希与作者
  `dbfc3dd1…` 不同，属预期，不声称 bit-reproducible。功能行为一致。
- **仍未包进公开仓**：设备私有固件/DTB、Erhai 参考 Wi‑Fi 驱动二进制与
  测试证书、Windows 测试签名私钥、原始 KO/镜像 dump；按各自文档从自己的
  设备提取/准备。


## 2026-12-17 下午 acpi216 复现更新

- **同步内容**：
  1. overlay `repro/uefi/mojitoProductPkg/` 新增
     `Applications/ProductCore/MojitoAdspInit.c/.h`，`AcpiTables/Dsdt.asl`
     更新为 acpi216（新增 `BAT0`/`MJTB0001`；`GPU0` 仍由动态 SSDT 提供）；
  2. 新增产品树补丁 `woa-adsp-battery.patch`（`ProductCore.inf`/
     `PianoProductCore.c` 接入 ADSP 加载、`PianoDwc3Device.c` 控制台基址
     `0xA8200000`），应用顺序在 `woa-gpu-zap.patch` 之后；
  3. 新增 SunUEFI 根补丁 `woa-adsp-ramlog.patch`（SimpleInit RamLog
     `0xA3500000`→`0xA8200000`，避开已认证 ADSP carveout；`prepare_simpleinit.py`
     幂等化），须在重建 SimpleInit 前应用；
  4. 新增 `repro/woa/battery/`（`README.md`、`src/mojito_batt.c/.inf/build.sh`）
     与阶段文档 [`stages/woa-acpi216-adsp-battery.md`](stages/woa-acpi216-adsp-battery.md)；
  5. fingerprint/构建顺序/补丁表已更新到 acpi216（FD 3,145,728 B /
     `890f547f…`），历史 acpi208 指纹保留。
- **已验证**：在临时树上按“干净 pin 文件 + 现有 SunUEFI 补丁 +
  `woa-adsp-ramlog.patch`”与“acpi208 产品树 + `woa-adsp-battery.patch`”
  顺序 `patch -p1 --dry-run` 全部通过；作者机在现有产品树上 `DeviceBuild.py
  build` 成功，acpi216 实机验证 ADSP `Stage=5/Flags=0x1ffe`、电池/WMI/
  `GetSystemPowerStatus`、GPU、背光与连续重启；ESP 删除 `base.txt` 后仍正常。
- **验证边界**：本次未重新执行从零 clone 的完整 clean-room 构建；作者机
  验证树沿用 acpi208 审计后的生成树。ADSP 原厂固件（68 文件）、
  `mojito_batt` 测试证书/私钥、`gen80000_zap.mbn` 均不随仓库分发。


## 2026-12-17 下午 acpi217 复现更新

- **同步内容**：
  1. overlay `repro/uefi/mojitoProductPkg/Applications/ProductCore/` 新增
     `MojitoDisplayTiming.c/.h`（DSI0/1、DPU INTF1/2、PHY0 PLL0 144Hz 序列）；
  2. 新增产品树补丁 `woa-display-144.patch`（`ProductCore.inf` /
     `PianoProductCore.c` 在启动选项窗口之前调用 `MojitoDisplayTimingInit()`，
     `MemoryMapLib.c` 增加 `MDSS 0xAE00000/0xA0000` 映射），按顺序在
     `woa-adsp-battery.patch` 之后应用；
  3. 新增阶段文档 [`stages/woa-acpi217-display-144.md`](stages/woa-acpi217-display-144.md)；
  4. `repro/woa/gpu/` 新增 [`patch_qcom_gpu_144.py`](../woa/gpu/patch_qcom_gpu_144.py)
     与 GPU README 第 3 节：对用户自备的原始 Erhai 26.12.4.137
     `qcom_gpu.sys` 打 15 个指令字 + 模式表项 0=144，签名后就地替换
     DriverStore 中的 `qcom_gpu.sys`（pending rename，重启两次）；
  5. fingerprint 更新到 acpi217（FD 3,145,728 B / `ecd0dc9c…`，target1
     `dd9b3adc…`），历史 acpi216/acpi208 指纹保留。
- **已验证**：作者机 acpi217 实机：硬件 DSI/PLL/INTF 144.00Hz（2s 288 帧），
  Windows `Win32_VideoController` Current/Min/MaxRefreshRate=144、活动会话
  `EnumDisplaySettings` 唯一模式 `3840x2560@144`；正常重启保持；背光正常
  （直接 IOCTL 设背光后滑块初始位置不同步为已知外观细节，手动滑一下即
  同步）。`woa-display-144.patch` 在作者机最终树 `patch -R --dry-run -p1`
  通过。
- **验证边界**：未重新从零 clone 完整 clean-room；`qcom_gpu` 原厂二进制、
  测试证书/私钥不生成本仓库；本 UEFI 快照的 144Hz 解法本身是固定 144
  模式；Windows 侧多刷新率切换由 144v14 补丁 + `mojito_refresh.sys`
  native hook-only 版 + `Mojito 控制中心`/原生 `ChangeDisplaySettingsEx`
  提供（30/60/90/120/144 已实测，2026-12-30 原生切换修复）。亮度滑块初始位置同步尚未做代码修复
  （属已知细节）。


## 2026-12-21 下午 acpi218 复现更新

- **同步内容**：
  1. 新增产品树补丁 `woa-win-firmware-prepareboot.patch`（`PianoProductCore.c`
     移除早期 `MojitoGpuInit()`/`MojitoAdspInit()` 调用；
     `PianoUsbController.c` 在 `PianoUsbControllerServicePrepareBoot()` 的
     Windows 路径首次调用两者），按顺序在 `woa-display-144.patch` 之后应用；
  2. 新增阶段文档
     [`stages/woa-acpi218-firmware-prepareboot.md`](stages/woa-acpi218-firmware-prepareboot.md)；
  3. 补丁表/构建循环补上此前漏列的 `woa-display-144.patch` 并加入
     `woa-win-firmware-prepareboot.patch`；
  4. fingerprint 更新到 acpi218（FD 3,145,728 B / `c90216f9…`，target1
     `cf5fb615…` seq=218），acpi217/acpi216/acpi208 历史指纹保留。
- **已验证**：作者机在 acpi217 产品树上应用并重建 FD，实机 EDL 写入
  `boot_a` 后回读校验一致；Windows 侧 `ACPI\HMRG0830\0`、`qcom_gpu`、
  `ACPI\MJTB0001\0`、`mojito_batt`、`mojito_touch`、`mojito_refresh`、
  `mojito_bl` 与 144Hz 均正常；原版 Fedora UKI 启动进入 KDE 桌面，
  `remoteproc0 adsp running`、GMU v5.1.25、msm 原生显示初始化、无 failed
  unit。`woa-win-firmware-prepareboot.patch` 在作者机最终树
  `patch -R --dry-run -p1` 通过。
- **验证边界**：未重跑从零 clone 构建；Android 原生路径本次未重测。


## 2026-12-21 acpi219 复现更新（UCSI / Windows 原生 USB-C 电源栈）

- **同步内容**：
  1. `repro/uefi/mojitoProductPkg/AcpiTables/Dsdt.asl` 增加 `\_SB.UCSI`
     （`_HID "MJTUC001"`）+ `CON0`（`_ADR 0`、`_UPC`、`_PLD` 与 URS0 同
     GroupToken/Position）；无新增产品树补丁，仍为 13 个补丁；
  2. 新增阶段文档
     [`stages/woa-acpi219-ucsi.md`](stages/woa-acpi219-ucsi.md) 与 Windows
     UCSI 驱动目录 [`../woa/usbc/`](../woa/usbc/README.md)
     （`mojito_ucsi` 0.1.3.0（D0Entry 预热 `PPM_RESET` 修复启动超时）+
     `mojito_batt` 0.4.0.0 UCSI bridge）；
  3. fingerprint 更新到 acpi219（FD `16cce94e…`、target1 `2bfaa87a…`
     seq=219、zero `ba239060…`），历史 acpi218/217/216/208 指纹保留。
- **已验证**：作者机在现有 acpi218 产品树上更新 DSDT 并重建 FD，EDL 写入
  `boot_a` 后回读校验一致；Windows `ACPI\MJTUC001\0` UCM 设备 OK，
  `UcmUcsiCx` 完成标准初始化；PC 连接识别 DefaultUsb/Consumer/DFP，PD
  充电器插拔识别 `PowerOperationMode=PD` 并发送 `GET_PDOS` 读取 Source
  PDO（5/9/12/15V 3A、20V/5A+PPS），电池由 63%→64%；`MojitoLink` 正常恢复。
  `mojito_ucsi` 0.1.3.0 另经重启验证：`ACPI\MJTUC001\0` OK、
  `WarmReset=1`、`SkipReset=1`、`Sends=15`、`Notifies=39`、`Fails=0`。
- **验证边界**：未测 USB-C host 角色切换/xHCI、DP alt-mode、PPS 电压
  请求、Windows UI 逐项视觉；Android 原生路径本次未重测；未重跑从零
  clean-room。
