# 合体 BOOT 与开机选择页（实现说明）

> 目标：Android 原生启动路径零改动，UEFI 作为开机可选项。
> 适用：boot header v4（Android 13+）设备；本项目在 TB522FU 上实机验证。

## 1. 布局与构建

镜像由 `tools/mojito_boot_combined.py` 生成（输入：原厂 `boot_a.img`、
扩展 BootShim、产品 FD、APPv1 载荷）：

```
offset            内容                         说明
0x0000            原厂 BOOT v4 头               仅 kernel_size 更新
0x1000            原厂 GKI + 内嵌 DTB           code1 (kernel+4) 改为跳选择器
span+0x0000       请求页 4 KiB                  sector 73352；零=Android
span+0x1000       选择器（≤64 KiB 槽位）        自研 Entry + piano 移植绘制/按键
span+0x11000      扩展 BootShim（560 B）        写 EMBEDv1、搬运 FD
...               产品 FD（0x300000）
...               APPv1（64 B 头 + 26.8 MB）
尾部              stock AVB vbmeta/footer       逐字节保留
```

- `kernel_size` 覆盖到 APP 末尾（页对齐）；ABL 按 `kernel_size` 整段加载。
- 请求页/选择器/Shim/FD/APP 均在原厂 `image_size` 工作区之后，不会与内核
  BSS/DTB/initrd 重叠；构建器会校验与 stock vbmeta 不重叠。

## 2. 选择器（pre-UEFI）

- 入口：`tools/mojito_bootselect/Entry.S`——保存 x0–x3/SP/DAIF，切私有栈
  （8 KiB，镜像内 NOLOAD 区，槽位零填充），调用 C 主函数后恢复并跳转。
- 逻辑：
  - 读 `Base+span` 的请求页：magic `MOJREQ1\0` + target（1=UEFI）；
  - 默认目标 = 请求页有效 ? UEFI : Android；
  - `PianoEarlyChoose()`（移植自 piano）：在 ABL 留下的 framebuffer
    （`0xFC800000`，3840×2560）画 SELECT STARTUP/ANDROID/UEFI，3 秒倒计时；
    音量上=Android、音量下=UEFI、电源=确认（只影响本次，不写请求页）；
  - 按键由 SPMI 直读（PPID 0x13/0x18D，无 OS 驱动）；读到失败则跳过 UI，
    按默认目标继续（安全回退）。
  - 绘制前置条件：EL1、MMU 关、FDT 内存在内核窗口且含 splash/SPMI 节点；
    任一不满足则跳过 UI（不会卡死）。
- 跳转：Android → `Base+stext`；UEFI → `Base+shim`。
- 与 piano 的差异：去掉其 0xA3500000 trace 环（mojito 该地址是显示 demura 区）；
  请求页沿用本项目单页格式（piano 为 NEXTv1 双页 CRC）。

## 3. EMBEDv1 记录（应用载荷投递）

v4 下 boot ramdisk 被 ABL 忽略，vendor_boot 改动会卡 BL，init_boot 仅 8 MiB，
因此应用载荷走固定交接记录：

```
地址 0xA7FFF100（BootHandoff 区内）
struct { char Magic[16]="SUNUEFI-EMBEDv1"; u32 Version, HeaderBytes=64;
         u64 AppStart, AppSpan, ImageBase, ImageBytes, BootTarget; }
```

- 扩展 BootShim 在跳 FD 前写入：`ImageBase=_Head-SHIM_KERNEL_OFF`、
  `AppStart=_Head+APP_DELTA`、`ImageBytes=APP_DELTA+APP_SPAN+SHIM_KERNEL_OFF`。
- **版本陷阱**：ProductCore 要求 `Version=1 且 BootTarget=0`，或
  `Version=2 且 BootTarget∈[1,3]`；写 v2+0 会立刻 `PAYLOAD FAILED 0 MS`
  （`EFI_SECURITY_VIOLATION`）。本实现使用 **v1 + BootTarget 0**。
- ProductCore 校验：记录结构、映射范围（`Known()`）、APP 头 magic/版本/字节数、
  APP 头内 SHA-256 == 编译期钉住的 SimpleInit 摘要；全部通过才加载。

## 4. 构建命令

```bash
# 1) 产品 FD（mojitoProductPkg）
cd sources/uefi_ref/Project-SunUEFI/upstream/Mu-Silicium/Platforms/Xiaomi/mojitoProductPkg
python3 DeviceBuild.py build     # FV/SILICIUM_UEFI.fd（3 MiB）

# 2) 合体镜像（自动编译选择器与 shim）
cd <repo>
python3 tools/mojito_boot_combined.py
# 产物：private/analysis/wrapped_boot_combined.img + combined-boot.json
```

> 构建依赖本机 `private/` 中的原厂 `boot_a.img` 与 `vendor/mojito` 素材；
> 这些**不随公开仓库分发**（见 `许可与合规.md`）。

## 5. 刷写与恢复（摘要）

- 刷写：`tools/flash_partition.sh <img> by-name/boot_a`（内部 fsync + 整分区
  读回哈希校验）。
- 恢复：9008 EDL 写回原厂 `boot_a.img` 并读回校验（基线哈希见 `里程碑与证据.md`）。
- 临时切 UEFI：向 sector 73352 写入 512 B 请求页（`MOJREQ1` + target=1）；
  清空请求页即恢复"默认 Android"。
- OTA 若重写 `boot_a`，选择页与 UEFI 会被移除，需重新刷入合体镜像。

## 6. 已知限制

- 选择页每次开机固定 3 秒；按键读取失败时无 UI（直接按默认目标启动）。
- 未签名 AVB：仅适用于已解锁设备。
- 触摸屏/磁吸键盘未接入（mojito 面板为 nt36536e，本机无 pogo 键盘）。
