# UEFI FD / APP 构建素材

本目录补齐 UEFI 侧公开材料缺的一块：**`mojitoProbePkg` 骨架**。它此前只存在
于作者工作树（`upstream/Mu-Silicium/Platforms/Xiaomi/mojitoProbePkg`，未跟踪），
没有它 `tools/mojito_product_prepare.py` 无法从 probe 生成 product，FD 也
无法重建。2026-12-07 clean-room 时发现并打包。

## 文件

| 文件 | 说明 |
|---|---|
| `mojitoProbePkg/` | 25 个作者文件：`DeviceBuild.py`（FD_BASE/FD_SIZE/SecureBoot=0）、`mojitoProbe.dsc/.dec/.fdf`、`mojito.toml`、`piano.toml`、`native-memory-map.json`、`native-modules.json`、`MemoryMapLib`、`ConfigurationMapLib`、`RamLogSerialPortLib`、`Stage0BootManagerLib`（含 `FoundationProbe.c`、mojito 版 `PianoKeys.c`）、`CapsuleArchNullDxe` |
| `prepare_simpleinit-ui-hooks.patch` | SunUEFI `tools/prepare_simpleinit.py` 的 1 行修复：写 manifest 时 `ui_hooks` 改用最终状态重算，否则 seal 报 `SimpleInit product UI/reboot hooks changed` |
| `product-bringup.patch` | 出货 FD（`075ee657…`）里有、但 `uefi/core` 里没有的 3 处上机修复：`MemoryMapLib.c` 的 DRAM_01..11 真实 16 GB 映射（否则 UEFI 下 Linux 只有约 424 MB）、`PianoProductMemory.c` 的 cold-HOB 回退（`NoColdHob`）、`PianoProductCore.c` 的 direct-entry 诊断。`mojito_product_prepare.py` 之后、`DeviceBuild.py` 之前 `patch -p1` |

生成物不在内：`FoundationProbeTable.h`、`FoundationProbe.fdf.inc` 由
`tools/mojito_uefi_gen_foundation_table.py` 重新生成；`__pycache__` 忽略。
`mojitoProbe.dec` 在作者树本来就是 0 字节（DSC 不依赖其内容），照原样保留。

注意：`sources/uefi_ref/Project-SunUEFI/uefi/platforms/mojitoProbePkg/` 是
早期从 pianoProbePkg 改名来的快照（`DeviceBuild.py` 里还是 `pianoProbePkg`），
**不是**构建源；以本目录为准。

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
git -C $SUN submodule update --init upstream/Mu-Silicium upstream/simple-init
git -C $SUN/upstream/Mu-Silicium submodule update --init Mu_Basecore
python3 $SUN/tools/apply_firmware_patches.py
git -C $SUN apply repro/uefi/prepare_simpleinit-ui-hooks.patch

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

# 3) SimpleInit.efi（26,824,704 B）——需要主机工具链
#    build/host-tools/usr/bin: clang/clang++ 包装器 + clang.real/clang++.real、
#    lld/llvm-objcopy/llvm-rc、iasl、nasm
#    .venv: edk2-pytool-library regex freetype-py
#    主机字体: fonts-noto-cjk（NotoSansCJK-Regular.ttc）
#    必须用 venv 的 Python 跑 prepare 脚本（系统 python 常缺 freetype）。
$SUN/.venv/bin/python $SUN/tools/prepare_product_pump.py apply
$SUN/.venv/bin/python $SUN/tools/prepare_product_ui.py apply
bash $SUN/tools/build_simpleinit.sh --product-gui-pump

# 4) product 包 + 上机修复 + FD
python3 tools/mojito_product_prepare.py
cd $SUN/upstream/Mu-Silicium/Platforms/Xiaomi/mojitoProductPkg
patch -p1 < /path/to/repro/uefi/product-bringup.patch   # 必须：DRAM 映射/cold-HOB
python3 DeviceBuild.py build
# -> $SUN/upstream/Mu-Silicium/Build/mojitoProductPkg/DEBUG_CLANGPDB/FV/SILICIUM_UEFI.fd
```

`APP payload`（`SUNUEFI-APPv1` 头 + SimpleInit.efi，作者机 26,824,768 B，
sha256 `397046e9…`）由 `tools/mojito_product_image.py` 的 `app_payload()` 组装；
合体双启动镜像用 `tools/mojito_boot_combined.py`（作者机 dual2
`1a09633d…`）。

## 注意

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
- **验证状态（2026-12-07）**：作者机用本目录的 probe + `product-bringup.patch`
  + 出货 SimpleInit 重建 product FD，与出货 `075ee657…` 只差 7 字节编译日期/
  时间字符串（`Dec 6 2026`/`06:24:53`），其余 3 MiB 逐字节一致。干净树
  （fresh clone + 干净工具链）仍未跑；在此之前只声称“素材齐全 + 作者机
  同树等价”。
