# WOA 阶段存档：acpi160 —— WinPE 内核启动到蓝屏 0x1E
> 阶段索引与当前状态见 [README](README.md) 与 [docs/status.md](../../../docs/status.md)。

> **历史阶段说明（2026-12-17 审计；2027-01-01 同步）**：本文件是当时阶段的记录与作者机指纹；
> cleanroom 基线为 **acpi221**；当前仓库额外包含 acpi228 `EbsMarkerDxe` 与 acpi229
> WCN0 中断/Pptt（见 [`woa-acpi228-ebs-diag.md`](woa-acpi228-ebs-diag.md)、
> [`woa-acpi229-wlan-irq.md`](woa-acpi229-wlan-irq.md)）。复现当前固件请用
> [`../README.md`](../README.md) 的完整顺序；如需逐字节复现本阶段，请从本仓库
> git 历史取出当时的 `Dsdt.asl`/源码快照与补丁（例如
> `git log -- repro/uefi/mojitoProductPkg/AcpiTables/Dsdt.asl`）。


日期：2026-12-15
状态：**可从零复现的里程碑**（UEFI → combined BOOT → winload → EBS/SVAM →
ntoskrnl → Windows 内核初始化 → 旋转转圈 → 蓝屏界面）。

实机结果（acpi160 镜像）：

- 屏幕先出现 Windows 启动徽标与旋转转圈（bootvid 已初始化、内核时钟中断
  PPI 27 正常工作）；
- 随后进入 Windows 错误页：
  - `Your device ran into a problem and needs to restart. We'll restart for you.`
  - `Stop code: KMODE_EXCEPTION_NOT_HANDLED (0x1E)`

说明内核已经完整跑过早期初始化（含 AMU 绕过、定时器中断、异常分发），
遗留问题是下面要定位的一个内核态未处理同步异常（0x1E）。

## 固件与镜像的精确指纹（2026-12-15 实测）

| 产物 | 大小 | sha256 |
|---|---|---|
| `SILICIUM_UEFI.fd`（product FD） | 3,145,728 B | `302c569157ea108e36e87fce0b651ef4da4c6030e391766f547a223923aef923` |
| 合体 BOOT 镜像（seq=160, target=1） | 100,663,296 B | `5f033384d7854af05e72c1d251fd21e240b8b249241ce567ed49741eb1bf907e` |

**复验**：2026-12-15 用本目录保存的 `EbsMarkerDxe.c` 快照（sha256
`61003f21a6e25d55124b5220734583033d75567674d9b80ae4fec8153dba8fc9`）
重建 FD、再按下面的步骤重新组装并写请求页，得到的 FD 与整镜像 sha256
与上表**逐字节一致**。

> 注意（沿用 `repro/uefi/README.md` 的复现边界）：不同绝对路径/主机字体构建
> 的 SimpleInit 与带 `-g` 调试信息的 FD 字节可能不同；上面哈希是在作者机
> 同一构建路径下重建验证的。功能行为应一致。

## 本阶段改动清单（相对 2026-12-14 的诊断版本）

1. `repro/uefi/mojitoProductPkg/Drivers/EbsMarkerDxe/`
   - `EbsMarkerDxe.c`：acpi160 快照（`61003f21…`）。关键点：
     - **winload 补丁**：NOP `Wl+0x173D4`（跳过其上下文恢复）；NOP
       `Wl+0x20EC4` 的 `bl 0x1c98d8`（跳过在自映射页表上递归爆炸的 PTE 遍历，
       否则 winload 在最终跳板内挂死）；`Wl+0x5C290` 改为返回
       `STATUS_OBJECT_NAME_NOT_FOUND`（绕开损坏的 boot option 指针）；
       把 winload 的 SVAM 调用点 `Wl+0x17A10` 重定向到 `HookedSvam`
       （不调用固件 SVAM，只把 runtime 描述符的 VirtualStart 设成 PhysicalStart）。
     - **EBS 末尾上下文切换**：`LocalSwitch` 到 winload 的上下文 D
       （TTBR0/1、TCR、SCTLR、MAIR 取自 `Wl+0x31F420` 各字段）。
     - **异常处理**：VBAR 槽（SP0/SPx 的 sync/SError = `+0x000/+0x180/+0x200/+0x380`）
       装到 `ExceptionMarker`，先切到驱动 BSS 的 32KB `mExcStack` 再进 C handler；
       切回固件世界（`mFwMm`）画红屏；对高地址 ELR 跳过 PE 扫描。
     - **内核入口与 AMU patch**：EBS 时通过固件身份映射读 ntoskrnl 物理页并
       改写两处：
       - `ntos RVA 0x48C0F4`：`cbz w8, skip` → `b skip`（跳过
         `mrs x8, amcntenset0_el0` —— Gunyah 下读 AMU 寄存器会触发
         未定义异常，即参考项目所称的“AMU kernel patch”）；
       - `ntos RVA 0x49E7A0`：`tbz w8,#8,skip` → `b skip`（跳过
         `amuserenr_el0` 访问）。
     - 本阶段**不**改 Windows 的 VBAR：内核在 `0x140509190` 自己设置
       `VBAR_EL1 = ntos_base + 0x629800` 并使用自己的 IRQ/异常处理
       （定时器 PPI 27 正常送到内核）。
   - `EbsMarkerDxe.inf`：增加 `gEfiMemoryAttributeProtocolGuid`。
2. `repro/uefi/mojitoProductPkg/AcpiTables/`
   - 产品 ACPI 表：`Dsdt.asl`（8× `ACPI0007` CPU）、`Fadt.aslc`（HW-reduced +
     PSCI）、`Gtdt.aslc`（Secure 29 / NS PL1 30 / Virtual 27 / NS PL2 26）、
     `Madt.aslc`（8× GICC + GICD，**无 ITS**，避免 Gunyah 保护的 ITS 寄存器）、
     `Pptt.aslc`、`PianoAcpi.h`、`AcpiTables.inf`。
3. `patches/woa-diagnostics-product.patch`：把 `EbsMarkerDxe.inf` 加进 DSC/FDF，
   打开 `AcpiTables.inf`（AcpiTableDxe/AcpiPlatformDxe + ACPITABLE RuleOverride），
   并给 `MemoryMapLib.c` 补 LLCC_LPI 映射。
4. `patches/woa-diagnostics-outside.patch`：`PcdDebugPropertyMask=0x02`（避免
   DEBUG ASSERT 死循环）；DxeCore `GetMemoryMap` 增加按 PhysicalStart 排序。
5. `patches/mu-secureboot-multi-fs.patch`：`SecureBootHandlerLib` 的
   `FileSystemCallback` 支持多个 SimpleFileSystem handle（多分区 ESP 必需）。

## 从零复现步骤

前置：按 `repro/uefi/README.md` 的 `Pin` 与“构建顺序”完成到
`python3 tools/mojito_product_prepare.py`（含 Project-SunUEFI `cb9518d`、
子模块 pin、`apply_firmware_patches.py`、`prepare_simpleinit-ui-hooks.patch`、
`mojitoProbePkg`、`vendor/mojito` 的 DTB/设备 dump、SimpleInit 构建，
以及 `mojitoProductPkg` 生成）。

```bash
SUN=/path/to/Project-SunUEFI
MU=$SUN/upstream/Mu-Silicium
KIT=/path/to/TB522FU-UEFI
YARP=/path/to/YARP

# 1) 现有的上机修复（README 步骤 4 的后半段）
cp $SUN/uefi/core/Protocol/PianoNvReady.h \
   $SUN/uefi/core/Protocol/PianoRawPartitionWrite.h \
   $MU/Mu_Basecore/MdePkg/Include/Protocol/
cd $MU/Platforms/Xiaomi/mojitoProductPkg
patch -p1 < $KIT/repro/uefi/product-bringup.patch

# 2) WOA 层覆盖（注意必须在 mojito_product_prepare.py 之后，脚本会 rmtree）
cp -a $KIT/repro/uefi/mojitoProductPkg/Drivers/EbsMarkerDxe \
      $MU/Platforms/Xiaomi/mojitoProductPkg/Drivers/
cp -a $KIT/repro/uefi/mojitoProductPkg/AcpiTables \
      $MU/Platforms/Xiaomi/mojitoProductPkg/
cd $MU
patch -p1 < $KIT/repro/uefi/patches/woa-diagnostics-product.patch
patch -p1 < $KIT/repro/uefi/patches/woa-diagnostics-outside.patch
patch -p1 < $KIT/repro/uefi/patches/mu-secureboot-multi-fs.patch

# 3) 构建 FD
export PATH=$SUN/build/host-tools/usr/bin:$SUN/.venv/bin:$PATH
cd $MU/Platforms/Xiaomi/mojitoProductPkg
$SUN/.venv/bin/python DeviceBuild.py build
sha256sum $MU/Build/mojitoProductPkg/DEBUG_CLANGPDB/FV/SILICIUM_UEFI.fd
# 期望：302c569157ea108e36e87fce0b651ef4da4c6030e391766f547a223923aef923

# 4) 合体 BOOT 镜像 + 请求页（seq=160, target=1）
cd $YARP
python3 tools/mojito_boot_combined.py \
  --fd $MU/Build/mojitoProductPkg/DEBUG_CLANGPDB/FV/SILICIUM_UEFI.fd \
  --out private/analysis/wrapped_boot_dual2_acpi160.img
python3 - <<'PY'
import struct
p='private/analysis/wrapped_boot_dual2_acpi160.img'
d=bytearray(open(p,'rb').read()); o=37556224
d[o:o+16]=b'MOJREQ1\x00'+struct.pack('<II',1,160)
open(p,'wb').write(d)
PY
sha256sum private/analysis/wrapped_boot_dual2_acpi160.img
# 期望：5f033384d7854af05e72c1d251fd21e240b8b249241ce567ed49741eb1bf907e

# 5) 刷写（EDL，boot_a 在 LUN 4；已有 private/backup 17 分区备份）
tools/edl.sh w boot_a --lun=4 $YARP/private/analysis/wrapped_boot_dual2_acpi160.img
tools/edl.sh reset
```

### WinPE ESP 内容（启动 Windows 路径的前提）

UEFI 的 SimpleInit 检测到 ESP 上 `\EFI\Microsoft\Boot\bootmgfw.efi` 会列出
“启动 Windows”。本阶段实机 ESP 的 WinPE 内容（`private/woa/esp_winpe/`）：

- `EFI/Microsoft/Boot/bootmgfw.efi`（2,698,184 B，sha256 `efcc8844…`）
- `EFI/Microsoft/Boot/bcd`（20,480 B，sha256 `4f182470…`；两个启动对象
  `hypervisorlaunchtype` 均为 Off）
- `sources/boot.wim`（615,574,057 B，sha256 `a32a79a7…`）
- 其余 `EFI/Microsoft/Boot/*`、`boot/boot.sdi` 等（来自
  `private/woa/tiny11core_25H2_arm64.iso`，sha256 前缀 `dbc533be…`）

把该目录内容放到 FAT32 ESP 根目录；`boot.wim` 由 bootmgfw/BCD 从
`\sources\boot.wim` 加载为 WinPE ramdisk。

## 预期结果与已知遗留

- 预期：开机 → UEFI 诊断屏（EbsMarkerDxe 文本）→ Windows 徽标/转圈 →
  蓝屏 `KMODE_EXCEPTION_NOT_HANDLED (0x1E)`。
- 遗留：0x1E 对应的未处理内核同步异常尚未定位（之后尝试的
  acpi161–acpi163 为抓该异常的调试构建，未包含在本阶段快照内）。
