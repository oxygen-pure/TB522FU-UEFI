# 工具与环境变量

## 依赖

- Python 3（仅标准库）
- 交叉工具链（clang/lld/llvm-objcopy/llvm-nm）：默认从 `MOJITO_TOOLCHAIN`
  目录查找（默认 `<repo>/build/host-tools/usr/bin`）。
- **Project SunUEFI 树**（外部依赖，不随本仓库分发）：
  - `SUNUEFI_ROOT` 指向其根目录；默认 `<repo>/sources/uefi_ref/Project-SunUEFI`。
  - `mojitoProductPkg` 的构建、SimpleInit 产物与 mkbootimg 均在该树内。
- **你自己设备导出的素材**（不随本仓库分发）：
  - `uefi_a` 分区 dump（`mojito_uefi_foundation_stage.py` 的输入）；
  - 运行态 DTB / `xbl_config` dump；
  - 原厂 `boot_a.img`（合体镜像的基座，`MOJITO_STOCK_BOOT` 可指定）；
  - 产品 FD 与 APPv1 载荷（由构建流程生成）。

## 环境变量

| 变量 | 默认 | 说明 |
|---|---|---|
| `MOJITO_ROOT` | 仓库根 | 项目根目录 |
| `SUNUEFI_ROOT` | `<root>/sources/uefi_ref/Project-SunUEFI` | SunUEFI 参考树 |
| `MOJITO_STOCK_BOOT` | `<root>/private/backup/yarp_backup/boot_a.img` | 原厂 boot_a 基座 |
| `MOJITO_TOOLCHAIN` | `<root>/build/host-tools/usr/bin` | clang/lld/objcopy/nm |
| `MOJITO_SERIAL` | 空 | `adb -s` 目标序列号（可选） |

## 顺序

1. `mojito_uefi_foundation_stage.py`（从自有 `uefi_a` 生成 vendor bundle）
2. `mojito_uefi_gen_foundation_table.py`（表 + FDF include）
3. `mojito_inherited_clock.py`（ClockDxe 延后派生，可选重放）
4. `mojito_product_prepare.py`（组装 `mojitoProductPkg`）
5. 在 `mojitoProductPkg` 目录运行 `python3 DeviceBuild.py build`（SunUEFI 树内）
6. `mojito_product_image.py --v3-keep-avb`（v3 实验镜像，可选）
7. `mojito_boot_combined.py`（**合体镜像**；自动编译选择器与 BootShim）

## 注意

- 所有脚本只在本机生成/校验镜像，不自动刷写设备。
- `mojito_boot_repack.py` 生成/解析请求页（512B，sector 73352）。
- 刷入与恢复请按 `docs/合体BOOT与选择页.md` 的说明，并自备 EDL 恢复手段。
