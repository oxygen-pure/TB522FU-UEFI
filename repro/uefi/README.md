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
python3 $SUN/tools/prepare_product_pump.py apply
python3 $SUN/tools/prepare_product_ui.py apply
bash $SUN/tools/build_simpleinit.sh --product-gui-pump

# 4) product 包 + FD
python3 tools/mojito_product_prepare.py
cd $SUN/upstream/Mu-Silicium/Platforms/Xiaomi/mojitoProductPkg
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
- **顺序**：`prepare_product_pump.py apply` / `prepare_product_ui.py apply` 必须
  在 `build_simpleinit.sh` 之前跑；`build_simpleinit.sh` 自己只做 pump manifest 的
  verify，不会替你 apply UI。
- **FD 基址**：`FD_BASE=0xA7100000`、`FD_SIZE=0x300000`（3 MiB），BootShim 把 FD
  拷到链接地址；FD 大小不变，26.8 MB 的 SimpleInit 走 APPv1/ramdisk。
- **哈希会随状态变**：SimpleInit 依赖触摸/GUI 源的状态（作者机当前
  `6fcf5ecc…`；文档里的 `8ef8aaee…` 是更早一版）。FD/APP/dual2 的验收哈希见
  `../verify/README.md`。
- **未 clean-room 验证**：本目录解决的是“源码缺失”，不是“已从零复现”。FD/APP 的
  clean-room 仍需按上述顺序在干净树跑一遍并记录；在此之前只声称“素材齐全”。
