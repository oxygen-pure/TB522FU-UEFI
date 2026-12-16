# UEFI FD / APP 构建素材

本目录补齐 UEFI 侧公开材料缺的一块：**`mojitoProbePkg` 骨架**。它此前只存在
于作者工作树（`upstream/Mu-Silicium/Platforms/Xiaomi/mojitoProbePkg`，未跟踪），
没有它 `tools/mojito_product_prepare.py` 无法从 probe 生成 product，FD 也
无法重建。2026-12-07 clean-room 时发现并打包。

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
| `mojitoProbePkg/` | 25 个作者文件：`DeviceBuild.py`（FD_BASE/FD_SIZE/SecureBoot=0）、`mojitoProbe.dsc/.dec/.fdf`、`mojito.toml`、`piano.toml`、`native-memory-map.json`、`native-modules.json`、`MemoryMapLib`、`ConfigurationMapLib`、`RamLogSerialPortLib`、`Stage0BootManagerLib`（含 `FoundationProbe.c`；`PianoKeys.c/.h` 与 Project-SunUEFI `uefi/core/input/` 逐字节相同，GPL-2.0-only，见 `THIRD_PARTY.md`）、`CapsuleArchNullDxe` |
| `prepare_simpleinit-ui-hooks.patch` | SunUEFI `tools/prepare_simpleinit.py` 的 1 行修复：写 manifest 时 `ui_hooks` 改用最终状态重算，否则 seal 报 `SimpleInit product UI/reboot hooks changed` |
| `woa-simpleinit-prepare-boot.patch` | SunUEFI 根目录应用（`git apply`）：运行时协议 rev5 `PrepareBoot`、`PianoBootPolicy.c`/pump lib 包装、`PianoUsbService.h` 诊断标记、`tools/prepare_product_ui.py` 在 SimpleInit `boot/efi.c` 的 `LoadImage` 前调用 `PianoProductPrepareBoot(dp)`、`simpleinit_build_identity.py` 纳入 `efi.c`（acpi187） |
| `woa-usb-ufn-handoff.patch` | `Mu-Silicium` 根目录 `patch -p1`（在 `mojito_product_prepare.py` 之后）：产品 `PianoUsbController.c` 的 Windows/UEFN 交接（保留 DWC3 状态到 EBS、先 fence 再切 USB0 SMMU identity、诊断标记）与 `PianoUsbHost.c/.h` 的 `PianoUsbHostStartForWindows`（acpi187/190） |
| `product-bringup.patch` | 出货 FD（`075ee657…`）里有、但 `uefi/core` 里没有的 3 处上机修复：`MemoryMapLib.c` 的 DRAM_01..11 真实 16 GB 映射（否则 UEFI 下 Linux 只有约 424 MB）、`PianoProductMemory.c` 的 cold-HOB 回退（`NoColdHob`）、`PianoProductCore.c` 的 direct-entry 诊断。`mojito_product_prepare.py` 之后、`DeviceBuild.py` 之前 `patch -p1` |

生成物不在内：`FoundationProbeTable.h`、`FoundationProbe.fdf.inc` 由
`tools/mojito_uefi_gen_foundation_table.py` 重新生成；`__pycache__` 忽略。
`mojitoProbe.dec` 在作者树本来就是 0 字节（DSC 不依赖其内容），照原样保留。

注意：`sources/uefi_ref/Project-SunUEFI/uefi/platforms/mojitoProbePkg/` 是
早期从 pianoProbePkg 改名来的快照（`DeviceBuild.py` 里还是 `pianoProbePkg`），
**不是**构建源；以本目录为准。

## WOA 阶段固件（acpi175 → acpi181；最终 Windows 离线安装见独立阶段文档）

Windows/WinPE 线的驱动与产品侧改动不在 `mojitoProbePkg` 里，需在
`mojito_product_prepare.py` **生成产品包之后**叠加。当前目录中的
`mojitoProductPkg/Drivers/EbsMarkerDxe/` 与 `mojitoProductPkg/AcpiTables/`
是 **acpi177** 的源码快照：在 acpi175 里程碑基础上，`AcpiTables/Dsdt.asl`
新增了 `Device (UFS0)`（`_HID="MJT8750"`、`_CRS` 0x01D84000/0x31000 +
GSI 297，详见 `stages/woa-acpi177-ufs-acpi.md`；acpi175 完整步骤与指纹见
`stages/woa-acpi175-winpe-setup.md`；早期 acpi160 蓝屏阶段见
`stages/woa-acpi160-bsod.md`）：

```bash
SUN=/path/to/Project-SunUEFI
MU=$SUN/upstream/Mu-Silicium
KIT=/path/to/TB522FU-UEFI

# 1) 放入诊断驱动源码与 ACPI 表（生成步骤会 rmtree 产品目录，必须放在生成之后）
cp -a "$KIT/repro/uefi/mojitoProductPkg/Drivers/EbsMarkerDxe" \
      "$MU/Platforms/Xiaomi/mojitoProductPkg/Drivers/"
cp -a "$KIT/repro/uefi/mojitoProductPkg/AcpiTables" \
      "$MU/Platforms/Xiaomi/mojitoProductPkg/"

# 2) 产品包改动：DSC/FDF 集成（EbsMarkerDxe + AcpiTables）+ LLCC_LPI 行
cd "$MU" && patch -p1 < "$KIT/repro/uefi/patches/woa-diagnostics-product.patch"

# 3) 产品包之外的改动：DEBUG ASSERT 关死循环 + DxeCore 内存图排序
cd "$MU" && patch -p1 < "$KIT/repro/uefi/patches/woa-diagnostics-outside.patch"

# 3b) SecureBootHandler 多 SimpleFileSystem handle 修复
cd "$MU" && patch -p1 < "$KIT/repro/uefi/patches/mu-secureboot-multi-fs.patch"

# 4) 构建与刷写见 docs/WOA-进展.md 与 stages/woa-acpi175-winpe-setup.md
```

acpi175 指纹：FD `eb2d24c532726d2b76eb5e564e3d68a334679ae646c4596533f3d6f665a8a030`；
合体镜像（seq=175,target=1）
`4778ac3ec5b18ecc86dea707738b2b564a203e993cf8a77099555af9ddad285e`；
实机结果为旋转转圈走完后进入 **Windows Setup 语言选择界面**；
同日进一步打通 Setup 界面触屏（驱动/固件重下载/IOCTL→SendInput relay，
不涉及 UEFI FD 改动），见
[`repro/woa/touch-winpe/README.md`](../woa/touch-winpe/README.md) 与
[`stages/woa-touch-winpe-setup.md`](stages/woa-touch-winpe-setup.md)。

acpi177 指纹（DSDT 加 UFS0）：FD
`8ad538f2921711d7b0dc6a1e3c6c47dc0caba973f19bf9466b5c2f9589602d6f`；
合体镜像（seq=177,target=1）
`af0195c507844df87fe800a28ed63879d2d2ef3bc87b1eea4ee9fe7df3453f20`；
实机 WinPE 能枚举到 `ACPI\MJT8750`；后续 ufs18–ufs27 已打通
`mojito_ufs` 并将 Windows 11 Pro 26200 离线安装到 UFS 21 号分区、启动到
Windows 11 登录界面（[`repro/woa/ufs-winpe/README.md`](../woa/ufs-winpe/README.md)
与 [`stages/woa-windows-offline-install.md`](stages/woa-windows-offline-install.md)）。

acpi178 增加 `PianoOwnedSmmuRetainForExit` 的 UFS SMMU identity 修复
（`repro/uefi/patches/woa-ufs-smmu-identity.patch`，
`stages/woa-acpi178-smmu-identity.md`）：FD
`a88c7c0480351d5391304c7532a3511bb53df606955b74535035a4fd73c715d2`，
合体镜像（seq=178,target=1）
`0224fea43ed5358fcf4bc20724c50f74ff0ced5f599f3ed42716b607387becce`。

acpi179 在 acpi178 基础上叠加 `woa-disable-uefi-touch.patch`（SimpleInit
直接启动 EFI/UKI 时 UEFI 触摸服务不退出导致 GPI 泄漏、破坏 Fedora 触摸；
**历史过渡**，副作用是 UEFI 菜单无触摸；详见
`stages/woa-acpi179-touch-gpi-handoff.md`）：FD
`ba8d73dacaa77737e87bd99a631394c42f49b2d2f2508117dce7fdd5cad4cc3c`，
合体镜像（seq=179,target=1）
`81a5d5003a00e05bdea56ca1598d3d5a7f4a34fc7a26cbe65b3a5d5290e99a37`。

acpi180 恢复 UEFI 触摸并在 ExitBootServices 通知里用纯 MMIO 清理 GPI
（不释放 DMA/SMMU，留给 OS）：在 **acpi178 产品树**（不要叠加 acpi179 的
禁用补丁）上应用 `repro/uefi/patches/woa-touch-ebs-release.patch`，
详见 `stages/woa-acpi180-touch-ebs-release.md`。实机验证 UEFI 菜单触摸与
Fedora 触摸均正常；FD
`348ec0ce1afd49f7c55390673bf95762db40336232e35cbd5c7a7cae8e1bd6f7`，
合体镜像（seq=180,target=1）
`20c2977148b4120541bbd30a80913f74ad85b3241309220966b43ee59d9351c2`。

Windows 11 Pro 26200 ARM64 的离线安装（WinPE `diskpart + DISM +
bcdboot`、GPT 新增 19/20/21 号分区、`TreatAsSystem` BCD 修复、ufs22–ufs28
失败链/最终 ufs28 与实机指纹）见
[`stages/woa-windows-offline-install.md`](stages/woa-windows-offline-install.md)
与 [`repro/woa/ufs-winpe/README.md`](../woa/ufs-winpe/README.md)。

acpi181 在 acpi180 产品树上叠加
`repro/uefi/patches/woa-partitiond-bit1-expose.patch`：`PartitionDxe`
创建 GPT 子句柄时不再跳过 `PEntryStatus[i].OsSpecific`（GPT BIT1），与
19/21 号 Windows 分区的 GPT BIT1 属性配合：原厂 UEFI 跳过这两个分区、
保留唯一 Basic Data `modem_a` 供 `SPSSDxe` 预加载（修复 Android 的
`spss auth_and_reset` panic），我们的产品固件仍向 Windows Boot Manager
暴露 Windows 分区。作者机按 patch 重建 FD
`40801aded8ffc44aaeeb879c26c084d9f2009e705a7590b2d8baa3b8a57d84d9`；
实测合体 BOOT（seq=181,target=0）
`e87996c62072f4a0dfd761f99c5227601bfca3c9e80c7dc0b2f0b176459bb96b`；
Android `sys.boot_completed=1`、Windows 到登录界面均已实机验证。完整
步骤/GPT 工具/排错见
[`stages/woa-android-spss-gpt-bit1.md`](stages/woa-android-spss-gpt-bit1.md)。

acpi183 在 acpi182 产品树上增加 `KEY0` 按键 ACPI 节点：`_HID="MJT4B59"`
（EISA 风格 7 字符 HID 后缀必须全十六进制），且无 `_CRS`（驱动直接映射
SPMI arbiter）。配合 `repro/woa/keys-hid/` 的 KMDF/VHF 按键驱动与维护型
WinPE helper（`MJT_MAINT=1`，不清空 Windows），实机音量加/减键有响应。
FD `18c2127b69e232d947102da8fe5a0f8c6f478b0d5527896ae5d1768be3dc123c`；
合体 BOOT（seq=183,target=0）
`b0b87735058168b3e9800c8c16aa4b02261e03845a1fe282b009fd59e8b84a29`、
（seq=183,target=1）
`287e966a324fdbefe5f5bd685670027168fd0d81f830d146d7f04310f9dc4f3e`。
详见 [`stages/woa-acpi183-keys-hid.md`](stages/woa-acpi183-keys-hid.md)。

acpi187–acpi190 在 acpi183 产品树上叠加 USB 设备模式 PC 直连：
`woa-simpleinit-prepare-boot.patch` 给 SimpleInit 增加 `PrepareBoot` 钩子
（runtime rev5；SimpleInit 26,828,800 B `97fe5022…`，APP payload
26,828,864 B `a67771de…`）；`woa-usb-ufn-handoff.patch` 修改产品
`PianoUsbController.c`/`PianoUsbHost.c`（acpi187 host 交接；acpi190
Windows 分支保留 live DWC3 状态到 EBS，服务退出先 fence DWC3 再切 USB0
SMMU CB identity）。`repro/uefi/mojitoProductPkg/AcpiTables/Dsdt.asl`
当前为 acpi190 快照（`UUPC` + `URS0`/`USB0`/`UFN0`）。配合
`repro/woa/link/` 的 `MojitoLink` 服务与 `mojitolink.py`，Windows 以
`1209:8752` 枚举，宿主机获得 SYSTEM shell 与分块文件读写。作者机指纹：
acpi187 FD
`502a39173c666f433aa88c715b80f806425aa63353b67e8a2d8b072f15cdeff2`
/ target1 `5246be2e…`；acpi189 FD `5f66b7c0…` / target1 `86ebf4c3…`；
**acpi190 FD
`944bdaa33f781064a18d45a96187d1f992fcea51e4fcde7eab26dd98c0055150`**，
合体 BOOT（seq=190,target=1）
`3c36cbab869bc7f14f8b05ab74973b8b47ef56935414dd65ba6da48bdef2251f`
（零请求页 `06beeb04…`）。完整步骤/DSDT/协议/排错见
[`stages/woa-acpi187-190-usb-link.md`](stages/woa-acpi187-190-usb-link.md)
与 [`repro/woa/link/README.md`](../woa/link/README.md)。

acpi182 在 acpi181 产品树上给 DSDT 增加 `TCH0` 触摸节点：
`_HID="MJT3653"`，`_CRS` 声明 TLMM `0x0F130000/0x4000`（GPIO48-51）与
`0x0F1A1000/0x2000`（GPIO161/162）。配合 `repro/woa/touch-hid/` 的
KMDF/VHF 驱动（INF 匹配 `ACPI\MJT3653`）与 ufs28 helper，实机进入
Windows 11 桌面、多点触控 HID 可用。作者机 FD
`fa79cb7ec501190c312b764769a1a35643da06629adba05b9503428a9ff7f116`；
合体 BOOT（seq=182,target=0）
`9eae4063e2269acef370e6b8076f21f1b08d9d746cfc0647b1e058eb8ad7c864`、
（seq=182,target=1）
`ddd00b4a77f38747265af3454b13f2df4c2048f32557bc431bcf4ef922b18e60`。
完整步骤/驱动构建/ufs28 指纹见
[`stages/woa-acpi182-touch-hid.md`](stages/woa-acpi182-touch-hid.md) 与
[`repro/woa/touch-hid/README.md`](../woa/touch-hid/README.md)。

说明：

- 两个补丁已在“先回退、再正向应用”的基线副本上验证 `patch -p1` 干净通过。
- 第 3 个补丁里的 `PcdDebugPropertyMask=0x02` 是**诊断期**策略；正式构建是否
  恢复 `0x2F` 需单独评估。
- `GTDT` 的 GSIV（NS PL1 = 30）由 `mojitoProductPkg/AcpiTables/Gtdt.aslc`
  直接带入，不是补丁改动；复现时用 `grep NonSecurePL1TimerGSIV` 核对即可。

## Pin

| 组件 | pin |
|---|---|
| Project-SunUEFI | `cb9518d` |
| upstream/Mu-Silicium | `8471e47`（SunUEFI 子模块记录值） |
| upstream/Mu-Silicium/Mu_Basecore | `64f4789` |
| upstream/simple-init | `3d66a6e7` |
| 固件补丁 | `$SUN/patches/firmware/series.json`（9 个：mu-basecore、mu-silicium、simple-init、input-hotplug 等） |

## 构建顺序（作者机验证过的路径）

```bash
SUN=$PWD/sources/uefi_ref/Project-SunUEFI

# 0) 干净树 + 子模块 + 官方固件补丁 + 本目录的 1 行修复
#    子模块必须在 foundation stage 之前初始化：stage 会往 Binaries/mojito
#    写文件，先写会让 Binaries 子模块 clone 失败。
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
python3 $SUN/tools/apply_firmware_patches.py
git -C $SUN apply repro/uefi/prepare_simpleinit-ui-hooks.patch
# WOA acpi187 起：runtime rev5 PrepareBoot + SimpleInit 加载前钩子
git -C $SUN apply repro/uefi/patches/woa-simpleinit-prepare-boot.patch

# 1) 放回 probe 骨架（本目录提供）
cp -a repro/uefi/mojitoProbePkg \
      $SUN/upstream/Mu-Silicium/Platforms/Xiaomi/mojitoProbePkg

# 2) vendor/mojito（设备私有字节，不入仓）
#    uefi_a dump -> python3 tools/mojito_uefi_foundation_stage.py
#    运行态 /sys/firmware/fdt 去掉 /chosen 的 bootargs/initrd/kaslr-seed/
#    rng-seed/serial-number/uefi-mmap*（只留 stdout-path/phandle）
#    -> vendor/mojito/dtb/mojito.dtb
#    xbl_config_a 偏移 0x8074、142,012 B -> vendor/mojito/dtb/xbl-config.dtb
python3 tools/mojito_uefi_gen_foundation_table.py

# 2b) 真实 DRAM 映射：把 ABL 链 Linux 的 /proc/device-tree/memory/reg 合进
#     probe 的 MemoryMapLib.c（否则 UEFI 下 Linux 只有约 424 MB，会 OOM）。
#     必须在 product prepare 之前跑，product 包会复制这一点。
python3 tools/mojito_memory_map.py \
  --map $SUN/upstream/Mu-Silicium/Platforms/Xiaomi/mojitoProbePkg/Library/MemoryMapLib/MemoryMapLib.c \
  --memory-reg memory.reg

# 3) SimpleInit.efi（出货 26,824,704 B；干净重建 26,828,800 B，4 KiB 差未定位）——需要主机工具链
#    build/host-tools/usr/bin: clang/clang++ 包装器 + clang.real/clang++.real、
#    lld/llvm-objcopy/llvm-rc、iasl、nasm
#    .venv: edk2-pytool-library regex freetype-py
#    主机字体: fonts-noto-cjk（NotoSansCJK-Regular.ttc）
#    必须用 venv 的 Python 跑 prepare 脚本（系统 python 常缺 freetype）。
#    顺序照 SunUEFI build_product.sh：handoff → pump → ui → nv guard。
#    handoff 会把 PianoProductExitLib(Null) 等 stage 进 Mu_Basecore；
#    漏了它 EDK2 报 `error 000E: ... PianoProductExitLibNull.inf`。
$SUN/.venv/bin/python $SUN/tools/prepare_product_handoff.py apply
$SUN/.venv/bin/python $SUN/tools/prepare_product_pump.py apply
$SUN/.venv/bin/python $SUN/tools/prepare_product_ui.py apply
$SUN/.venv/bin/python $SUN/tools/prepare_nv_runtime_guard.py apply
bash $SUN/tools/build_simpleinit.sh --product-gui-pump

# 4) product 包 + 上机修复 + FD
python3 tools/mojito_product_prepare.py
# FatPkg 的 raw-write / NV guard 需要两个协议头（SunUEFI 的 uefi/core/Protocol/）
cp $SUN/uefi/core/Protocol/PianoNvReady.h \
   $SUN/uefi/core/Protocol/PianoRawPartitionWrite.h \
   $SUN/upstream/Mu-Silicium/Mu_Basecore/MdePkg/Include/Protocol/
cp /path/to/repro/uefi/mojitoProductPkg/AcpiTables/Dsdt.asl \
   $SUN/upstream/Mu-Silicium/Platforms/Xiaomi/mojitoProductPkg/AcpiTables/Dsdt.asl
# WOA acpi187/190 产品 USB 交接补丁（相对 Mu-Silicium 根目录）
(cd $SUN/upstream/Mu-Silicium && patch -p1 < /path/to/repro/uefi/patches/woa-usb-ufn-handoff.patch)
cd $SUN/upstream/Mu-Silicium/Platforms/Xiaomi/mojitoProductPkg
patch -p1 < /path/to/repro/uefi/product-bringup.patch   # 必须：DRAM 映射/cold-HOB
python3 DeviceBuild.py build
# -> $SUN/upstream/Mu-Silicium/Build/mojitoProductPkg/DEBUG_CLANGPDB/FV/SILICIUM_UEFI.fd
```

`APP payload`（`SUNUEFI-APPv1` 头 + SimpleInit.efi；当前 acpi190 用
26,828,864 B，sha256 `a67771de…`，SimpleInit 26,828,800 B
`97fe5022…`；历史 26,824,768 B / `397046e9…` 为早期出货快照）由
`tools/mojito_product_image.py` 的 `app_payload()` 组装；
合体双启动镜像用 `tools/mojito_boot_combined.py`（作者机 dual2
`1a09633d…`）。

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
  `prepare_simpleinit.py` 的 `prepare_defaults` 不是可重入的：在已经 apply 过的
  树上再跑会报 `Unexpected SimpleInit config initialization`（或
  `Unexpected SimpleInit startup configuration`）。此时先
  `git checkout -- . && git clean -fd` 回到 pin，再按
  `apply_firmware_patches.py` → pump → ui → build 重来。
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
