# 工具与环境变量

## 依赖

- Python 3（仅标准库）
- 交叉工具链（clang/lld/llvm-objcopy/llvm-nm）：默认从 `MOJITO_TOOLCHAIN`
  目录查找；未设置时先查 `<MOJITO_ROOT>/build/host-tools/usr/bin`，再回退
  `$SUNUEFI_ROOT/build/host-tools/usr/bin`。
- **Project SunUEFI 树**（外部依赖，不随本仓库分发）：
  - `SUNUEFI_ROOT` 指向其根目录；默认 `<repo>/sources/uefi_ref/Project-SunUEFI`。
  - `mojitoProductPkg` 的构建、SimpleInit 产物与 mkbootimg 均在该树内。
  - **完整 UEFI 构建顺序和依赖以 `../repro/uefi/README.md` 为准**：子模块
    （Mu-Silicium/Common/Binaries、Mu_Basecore 的 Brotli/fdt/oniguruma 等）、
    Stuart extdeps、SimpleInit、`prepare_product_handoff/pump/ui/nv_runtime_guard`、
    `PianoNvReady.h`/`PianoRawPartitionWrite.h`、`product-bringup.patch`
    都在那里；本文件只是工具索引。
- **你自己设备导出的素材**（不随本仓库分发）：
  - `uefi_a` 分区 dump（`mojito_uefi_foundation_stage.py` 的输入）；
  - 运行态 DTB / `xbl_config` dump；
  - 原厂 `boot_a.img`（合体镜像的基座，`MOJITO_STOCK_BOOT` 可指定）；
  - 触摸固件 `novatek_ts_38_new_fw.bin`，放到 `private/touch/`（厂商二进制，
    不随仓库分发）。提取方法：
    - 有 9008 救砖包时，包里的 vendor 分区镜像可直接用 debugfs 取
      （本机这版包的 `super_7.img` 恰好是 vendor_a）：
      `debugfs -R 'dump /firmware/novatek_ts_38_new_fw.bin /tmp/fw.bin' super_7.img`
    - 或从已 root 的设备：`adb pull /vendor/firmware/novatek_ts_38_new_fw.bin`
  - 产品 FD 与 APPv1 载荷（由构建流程生成）。

## 环境变量

| 变量 | 默认 | 说明 |
|---|---|---|
| `MOJITO_ROOT` | 当前检出根（自包含布局：`private/`、`sources/` 在其下） | 项目/工作区根目录；在 `YARP/release/TB522FU-UEFI` 嵌套布局下设为 `$YARP_ROOT` |
| `SUNUEFI_ROOT` | `<root>/sources/uefi_ref/Project-SunUEFI` | SunUEFI 参考树 |
| `MOJITO_STOCK_BOOT` | `<root>/private/backup/yarp_backup/boot_a.img` | 原厂 boot_a 基座（未设置时先找该路径，再自动匹配 `<root>/private/backup_*/yarp_backup/boot_a.img`；也可按自己的备份路径设置） |
| `MOJITO_TOOLCHAIN` | `<root>/build/host-tools/usr/bin`（不存在时回退 `$SUNUEFI_ROOT/build/host-tools/usr/bin`） | clang/lld/objcopy/nm |
| `MOJITO_SERIAL` | 空 | `adb -s` 目标序列号（可选） |

## 顺序

1. `mojito_uefi_foundation_stage.py`（从自有 `uefi_a` 生成 vendor bundle）
2. `mojito_uefi_gen_foundation_table.py`（表 + FDF include）
3. `mojito_inherited_clock.py`（ClockDxe 延后派生，可选重放）
4. `mojito_product_prepare.py`（组装 `mojitoProductPkg`）
   - 之前先按 `repro/uefi/README.md` 跑 `prepare_product_handoff/pump/ui/
     nv_runtime_guard`、补两个协议头、应用 `product-bringup.patch`。
5. 在 `mojitoProductPkg` 目录运行 `python3 DeviceBuild.py build`（SunUEFI 树内；
   需要 `stuart_update` 或缓存好的 `Mu-Basetools`/`mu_nasm`/`onecrypto-bin`）
6. `mojito_product_image.py --v3-keep-avb`（v3 实验镜像，可选）
7. `mojito_boot_combined.py`（**合体镜像**；自动编译选择器与 BootShim）
8. `mojito_memory_map.py`（可选：把本机 ABL `/memory` 的真实 DRAM 合并进
   `MemoryMapLib.c`；`product-bringup.patch` 已带作者机的 DRAM 表）
9. `mojito_uki.py`（用 systemd stub 生成 `\EFI\BOOT\BOOTAA64.EFI` 标准 UKI；
   ESP 写入用你自己的 EDL/fastbootd 通道）
10. `../repro/configs/mojito_ramlinux_initramfs.py`（生成内核内嵌 initramfs；
    需要 YARP v7 recovery 镜像作 ramdisk；**两设备** 128G（sda17+sda19）
    需要显式 `device=/dev/sda19`，**单分区** sda17 方案不需要——生成器
    先试多设备挂载，失败后回退到普通 `subvol=root`）
11. `../repro/configs/build-kernel.sh`（y900-linux + 补丁 + config +
    initramfs；`ROOT=` 指向你的工作区；fragment 已含 zram/zsmalloc）
12. `mojito_gpt_shrink.py`（历史：Fedora root 在线缩至 48 GiB；当前 A 方案为 24 GiB root，
    重排用 `repro/woa/cleanroom-26300/src/gpt_resize_win.py`；写盘后校验 CRC）
13. `mojito_gpt_add_windows.py`（历史：2026-12-16 从 80 GiB 空区生成初始
    19/20/21 分区；当前 A 方案重排用
    `repro/woa/cleanroom-26300/src/gpt_resize_win.py`：16 `userdata` 128 GiB、
    17 `sunuefi_root` 24 GiB、19 `win_install` 9 GiB、20 MSR、21 `Windows`
    约 285 GiB；B 方案（当前主用）为 16 ESP/17 `win_install`/18 MSR/19 `Windows`
    436.984 GiB）
14. `make_mojito_win_install_img.sh`（历史：从 Windows ARM64 ISO 的
    `sources/install.esd` 生成 3 GiB 4Kn-NTFS `win_install.img`；当前官方
    26300 cleanroom 改用 `repro/woa/cleanroom-26300/src/make_install_img.sh`
    生成 9 GiB `install.wim` 镜像；ISO/ESD/WIM 不随仓库分发）
15. `mojito_gpt_hide_windows.py`（给 A 方案 19 `win_install` / 21 `Windows`
    或 B 方案 17 `win_install` / 19 `Windows` 设置 GPT 属性 BIT1；`--clear` 撤销。原厂 UEFI 的 `SPSSDxe` 要求唯一的
    Microsoft Basic Data 分区（`modem_a`），否则 Android 启动会在
    `qcom_spss auth_and_reset` panic；产品固件需同时应用
    `repro/uefi/patches/woa-partitiond-bit1-expose.patch` 才能继续看到
    Windows 分区。步骤见
    `repro/uefi/stages/woa-android-spss-gpt-bit1.md`）

## USB-NCM 代理

`mojito_usb_proxy.py --bind <HOST_NCM_IP> --port 8899` 是 `repro/RUNBOOK.md` /
`repro/fedora/setup-base.sh` 使用的用户态 HTTP CONNECT + 明文 HTTP 代理
（仅标准库），让设备经 USB-NCM 用主机的网络执行 dnf。绑定 IPv6 可用
`--bind ::`（双栈）；不要把主机私网 IP 写死到脚本里，按实际 NCM 接口改。

## 注意

- 所有脚本只在本机生成/校验镜像，不自动刷写设备。
- 本仓库提供 `tools/edl.sh` 作为 bkerler/edl 的可移植封装（自动定位工作区
  `YARP_ROOT`，默认使用 `$YARP_ROOT/sources/edl` 与 SunUEFI venv；可用
  `EDL_SOURCE`/`EDL_PYTHON`/`EDL_DEPS` 覆盖）。**EDL programmer
  `xbl_s_devprg_ns.melf` 与原厂固件不随仓库分发**，需从自己的设备/固件包
  提取并通过 `EDL_LOADER` 或默认
  `$YARP_ROOT/private/firmware_TZ_2.5.10.076/.../image/xbl_s_devprg_ns.melf`
  提供；`sources/edl` 需自备 bkerler/edl 检出版本。若使用自己的 EDL/QFIL
  流程，保持 `edl w/r/printgpt` 与 LUN 0/4 语义等价即可。
- `mojito_boot_repack.py` 生成/解析请求页（boot_a 内 4 KiB 区域的前
  512B，sector 73352）。写 `boot_a` 必须走 EDL（LUN 4）/fastbootd；
  Fedora/Linux 的 dd 会被 UFS boot LUN 静默丢弃，写后要用 `edl.sh r`
  回读校验。
- `mojito_boot_combined.py` 构建选择器前会 `make clean OUT=<实际目录>`，并
  校验选择器的 `(SEL_KREL, STEXT, SHIM_KREL)` 字面量；手动构建时务必清理
  实际 OUT，否则会复用上一内核的选择器对象，Android 分支可能跳到错误地址。
- `mojito_touch_probe.c/.h`：NT36536 触摸传输、固件下载、MT-B 解析与
  AbsolutePointer 服务；`oem touchprobe <0..17>` 保留分阶段诊断。
- `mojito_uki.py` 只需 stub、内核 Image 和命令行文件；stub 用 Debian
  `systemd-boot-efi` 的 `linuxaa64.efi.stub`（sha256 见实验 8 文档）。
- `mojito_memory_map.py` 的输入是 ABL 链路 Linux 里的
  `/proc/device-tree/memory/reg`（原始二进制或其 base64）；脚本幂等。
- `mojito_serial.py`：`/dev/ttyACM*`（作者机常为 `ttyACM1`）上的简单
  命令/读取助手（不需要 root）。
- 刷入与恢复请按 `docs/刷入与恢复.md` 的说明，并自备 EDL 恢复手段。
