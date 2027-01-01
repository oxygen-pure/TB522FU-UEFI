# WOA 阶段存档：acpi175 —— WinPE 完整启动进入 Windows Setup 界面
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
ntoskrnl → Windows 内核初始化 → 转圈 → WinPE 用户态 → Windows Setup 语言选择界面）。

实机结果（acpi175 镜像，`IMG_20261215_165331.jpg`）：

- Windows 徽标 + 旋转转圈正常走完；
- 进入 WinPE 桌面/安装程序，屏幕显示 **Windows Setup** 窗口：
  - `Language to install: English (United States)`
  - `Time and currency format: English (United States)`
  - `Keyboard or input method: US`
  - `Enter your language and other preferences and click "Next" to continue.`

这证明合体 BOOT 上的 UEFI 已经能完整启动 Windows ARM64 WinPE：
内核初始化、内核自身异常/中断、UEFI runtime services 虚拟地址转换、
WinPE 用户态与启动界面均工作。距离之前 acpi160 的蓝屏 0x1E 已解决。

## 固件与镜像的精确指纹（2026-12-15 实测）

| 产物 | 大小 | sha256 |
|---|---|---|
| `SILICIUM_UEFI.fd`（product FD） | 3,145,728 B | `eb2d24c532726d2b76eb5e564e3d68a334679ae646c4596533f3d6f665a8a030` |
| 合体 BOOT 镜像（seq=175, target=1） | 100,663,296 B | `4778ac3ec5b18ecc86dea707738b2b564a203e993cf8a77099555af9ddad285e` |
| `EbsMarkerDxe.c` 源码快照 | — | `d3e0a1f743a9fba4b45fc0523d6b8d86b87609aefa319786fcfac568a46434cc` |

**复验**：2026-12-15 用本目录保存的 `EbsMarkerDxe.c` 快照重建 FD，得到与上表
逐字节一致的 FD sha256 `eb2d24c5…`；再按下文步骤重新组装合体镜像并写请求页
应得到 `4778ac3e…`。

> 注意（沿用 `repro/uefi/README.md` 的复现边界）：不同绝对路径/主机字体构建
> 的 SimpleInit 与带 `-g` 调试信息的 FD 字节可能不同；上面哈希是在作者机
> 同一构建路径下重建验证的。功能行为应一致。

## 本阶段改动清单（相对 acpi160 快照）

只有 `EbsMarkerDxe.c` 一个源文件发生变化：

1. **真正转发固件 `SetVirtualAddressMap`（关键修复）**
   - 打开 `SVAM_FORWARD=1`；在驱动内增加 32KB `mSvamStack`、64KB
     `mSvamMapCopy` 和 `mSvamCtx`。
   - `HookedSvam` 被 winload 调用时（仍在 loader 上下文 D）先把传入的
     `VirtualMap` 按 `MemoryMapSize` 复制到驱动 BSS 的低地址缓冲
     `mSvamMapCopy` 并 `CleanCache`（`VirtualMap` 本身位于 loader VA，
     固件页表世界访问不到；acpi174 实测会触发 `ESR 96000004`，
     `FAR=FFFFF801D3921770`）。
   - 通过 naked 函数 `CallSvamFw` 在 `mSvamStack` 上保存 loader 上下文
     （TTBR0/TTBR1/TCR/SCTLR/MAIR/DAIF/SP），用与 `LocalSwitch` 相同序列切到
     固件页表世界（`mFwMm`），调用原始 `RuntimeDriverSetVirtualAddressMap`
     （传入低地址的 map 副本），返回后切回 loader 上下文并恢复栈/寄存器。
   - 修复 `mOriginalSvam` 被自己覆盖的问题：EBS 重装钩子时仅在
     `gRT->SetVirtualAddressMap != HookedSvam` 时才更新 `mOriginalSvam`。
   - 屏幕上新增 `SV1`/`SV2` 标记（x=1400,y=2000），分别表示已切到固件世界
     即将调用原 SVAM / 原 SVAM 已返回（仅在调试卡住时可见）。
   - 效果：`RuntimeDriverSetVirtualAddressMap` 正常发出
     `VirtualAddressChange` 事件（`VariableRuntimeDxe` 等驱动把内部指针由物理
     地址转换为 VirtualStart 虚拟地址）、执行
     `PeCoffLoaderRelocateImageForRuntime`，并把 gRT/gST 条目转换为虚拟地址。

2. **保留的 ntoskrnl bugcheck 诊断桩（默认不触发）**
   - 仍把 249 个字的 `mBcStub` 写入 ntos `.text` 未用零间隙 RVA `0x6211C0`
     （原 0xE41 字节对齐空隙，位于向量 thunk 表 `0x622000` 之前），并把
     bugcheck 核心 RVA `0x25C650` 首指令改为 `b 0x6211C0`。
   - 仅在发生 bugcheck 时，用 ntos 自身的 `InbvEnableDisplayString` /
     `InbvDisplayString` 打印 `BUGCHECK/C/P1..P5/LR/I0/I1/HF/MNF/PB/PS/PN`
     并停机；正常启动路径不触发，无副作用（EBS 屏上显示
     `BCSTUB 249 249` 表示 248 字桩 + 1 条 hook 写入成功）。
   - 该桩的定位记录见 `docs/WOA-进展.md` 的 acpi164–acpi172 小节：
     它定位了 0x1E 的现场（VariableRuntimeDxe 中
     `mVariableModuleGlobal->FvbInstance` 仍为物理地址 `0xd785e298`）。

3. **其余 acpi160 补丁全部保留**
   - winload：NOP `Wl+0x173D4`、NOP `Wl+0x20EC4`（跳过 0x1c98d8 PTE 遍历）、
     `Wl+0x5C290` 返回 `STATUS_OBJECT_NAME_NOT_FOUND`、SVAM 调用点
     `Wl+0x17A10` 重定向到 `HookedSvam`；
   - 上下文 D 切换、异常处理（`mExcStack`/高 VA ELR 保护）、
     ntoskrnl AMU 两处绕过（RVA `0x48C0F4`、`0x49E7A0`）；
   - ACPI 表与 `repro/uefi/patches/` 三个补丁不变。

## 从零复现步骤

前置：按 `repro/uefi/README.md` 完成到 `python3 tools/mojito_product_prepare.py`
（含 Project-SunUEFI `cb9518d`、子模块 pin、`apply_firmware_patches.py`、
`prepare_simpleinit-ui-hooks.patch`、`mojitoProbePkg`、`vendor/mojito` 的
DTB/设备 dump、SimpleInit 构建，以及 `mojitoProductPkg` 生成）。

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

# 2) WOA 层覆盖（必须在 mojito_product_prepare.py 之后，脚本会 rmtree）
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
# 期望：eb2d24c532726d2b76eb5e564e3d68a334679ae646c4596533f3d6f665a8a030

# 4) 合体 BOOT 镜像 + 请求页（seq=175, target=1）
cd $YARP
python3 tools/mojito_boot_combined.py \
  --fd $MU/Build/mojitoProductPkg/DEBUG_CLANGPDB/FV/SILICIUM_UEFI.fd \
  --out private/analysis/wrapped_boot_dual2_acpi175.img
python3 - <<'PY'
import struct
p='private/analysis/wrapped_boot_dual2_acpi175.img'
d=bytearray(open(p,'rb').read()); o=37556224
d[o:o+16]=b'MOJREQ1\x00'+struct.pack('<II',1,175)
open(p,'wb').write(d)
PY
sha256sum private/analysis/wrapped_boot_dual2_acpi175.img
# 期望：4778ac3ec5b18ecc86dea707738b2b564a203e993cf8a77099555af9ddad285e

# 5) 刷写（EDL，boot_a 在 LUN 4；已有 private/backup 17 分区备份）
tools/edl.sh w boot_a --lun=4 $YARP/private/analysis/wrapped_boot_dual2_acpi175.img
tools/edl.sh reset
```

### WinPE ESP 内容（启动 Windows 路径的前提）

与本仓库 acpi160 阶段相同（`private/woa/esp_winpe/`）：

- `EFI/Microsoft/Boot/bootmgfw.efi`（2,698,184 B，sha256 `efcc8844…`）
- `EFI/Microsoft/Boot/bcd`（20,480 B，sha256 `4f182470…`；两个启动对象
  `hypervisorlaunchtype` 均为 Off）
- `sources/boot.wim`（615,574,057 B，sha256 `a32a79a7…`）
- 其余 `EFI/Microsoft/Boot/*`、`boot/boot.sdi` 等（来自
  `private/woa/tiny11core_25H2_arm64.iso`，sha256 前缀 `dbc533be…`）

把该目录内容放到 FAT32 ESP 根目录；`boot.wim` 由 bootmgfw/BCD 从
`\sources\boot.wim` 加载为 WinPE ramdisk。

## 预期结果与已知遗留

- 预期：开机 → UEFI 选择页（BOOT 请求页 target=1）→ EbsMarkerDxe 诊断屏 →
  Windows 徽标 + 转圈 → **Windows Setup 语言选择界面**。
- 本阶段遗留（历史上）：WinPE 安装界面之后的输入（触摸/键盘）、内部 UFS
  存储识别、系统安装/驱动适配当时尚未打通；本阶段只证明 WinPE 能在本机完整
  启动到 GUI。后续 UFS 与 Windows 11 离线安装已完成，见
  [`woa-windows-offline-install.md`](woa-windows-offline-install.md)；已安装
  Windows 内输入 HID/正式驱动仍待做。