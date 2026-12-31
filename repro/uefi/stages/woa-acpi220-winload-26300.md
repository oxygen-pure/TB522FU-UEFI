# acpi220：EbsMarkerDxe 双 winload/ntoskrnl 布局支持（官方 26300 WinPE）

> **历史阶段（已被 acpi221 + dwmredir 补丁 + native hook-only mojito_refresh 取代）**：文中“mojito_refresh 导致 DWM 栈溢出并默认禁用”是当时状态；2026-12-28 后 DWM 栈补丁 `dwmredir.dll e1c06362…`，2026-12-30 起 native hook-only `mojito_refresh` 18,456 B `4e92988d…` 正常启用，见 `docs/status.md`。

> 阶段索引与当前状态见 [README](README.md) 与 [docs/status.md](../../../docs/status.md)。

**状态：2026-12-22 实机验证。** 官方 Windows 11 ARM64 26300 ISO 的
WinPE 在 acpi219 下卡在静态徽标（无转圈），纯官方未修改 WinPE 也复现；
根因是 `EbsMarkerDxe` 所有 winload/ntoskrnl 补丁地址都硬编码为旧版
Windows 11 26100.6584 布局。acpi220 增加对 26300（winload
26100.9444 / ntoskrnl 26300）布局的支持，同时保留旧布局兼容。修复后
纯官方 26300 WinPE 可进入 Windows Setup，helper ESP 完成 Windows 11 Pro
26300 cleanroom 安装（见
[`../../woa/cleanroom-26300/README.md`](../../woa/cleanroom-26300/README.md)）。

## 1. 现象与定位

- acpi219（旧 EbsMarker）下，使用官方 26300 `bootmgfw`/`bcd`/
  `boot.stl`/`winsipolicy` 与官方 `boot.wim` 的纯测试 ESP，启动后停在
  Windows 徽标，无旋转动画；旧 ufs28 WinPE（winload 26100.6584）正常。
- 对比二进制：官方 26300 WinPE 的 `winload.efi` 为 10.0.26100.9444，
  PE `.text` 2,776,148 B（旧版 2,696,172 B），EBS 返回点、上下文 D、
  最终跳板、ntoskrnl 入口与 AMU 指令位置均已变化。
- 旧 `EbsMarkerDxe` 用 `(mEbsLr & 0xFFF) == 0x3C4` / `Wl = mEbsLr -
  0x173C4` 识别 winload；新 winload 返回点低 12 位为 `0x534`，导致
  `InstallWinloadProbe` 整体跳过：没有 NOP 掉 EBS 后上下文恢复、没有
  重定向 SVAM、没有跳过页表遍历、没有 `LocalSwitch(D)`，也没有对
  ntoskrnl 打 AMU 补丁，最终在徽标处挂死。

## 2. acpi220 改动

`repro/uefi/mojitoProductPkg/Drivers/EbsMarkerDxe/EbsMarkerDxe.c`
（sha256 `7e56df5fea61985d24529be1eeecb0dc07c978cf88495d605b1a8ea3644385ca`）
引入 `WL_LAYOUT` 表，在 `HookExitBootServices` 入口按调用者 LR + PE
头 + 关键指令校验选择布局；其余补丁/诊断代码统一使用当前布局的偏移。

| 项 | 旧布局（winload 26100.6584） | 新布局（winload 26100.9444） |
|---|---|---|
| EBS 返回点 `cmp w19,#1` | `0x173C4` | `0x17534` |
| EBS 后上下文恢复 `bl` | `0x173D4` / `0x9400B653` | `0x17544` / `0x9400C737` |
| EBS 前切换调用 / helper | `0x173A4` / `0x44D20`（`0x9400B65F`） | `0x17514` / `0x49220`（`0x9400C743`） |
| SVAM 调用点 `ldr x8,[..]; mov x15,x8` | `0x17A10` | `0x17B78` |
| `RtlQueryFeatureConfiguration` 入口 | `0x5C290` | `0x609C8` |
| 最终跳板 `bl` 页表遍历（NOP） | `0x20EC4` / `0x9406A285` | `0x2166C` / `0x9406C6C7` |
| 上下文 D / 上下文 C | `0x31F420` / `0x31F3C0` | `0x338B80` / `0x338B20` |
| 最终跳转目标 F7 / 交接栈 | `0x31F738` / `0x31F578` | `0x338E98` / `0x338CD8` |
| ntoskrnl 入口 RVA | `0xA87BA0` | `0xAA2B90` |
| AMU 补丁 1（`amcntenset0`） | `0x48C0F4` | `0x487DE4` |
| AMU 补丁 2（`amuserenr`） | `0x49E7A0` | `0x49A770` |

其他细节：
- 新 winload 的上下文结构字段偏移与旧版一致（`+8` SCTLR、`+0x38`
  TTBR0、`+0x40` TTBR1、`+0x48` TCR、`+0x50` MAIR；交接栈 `D+0x158`、
  F7 `D+0x318`）；新 winload 的 `.rdata` 中仍有
  `0x15B5513511` / `0x30D0595D` 页表配置常量。
- 旧布局的 boot-option 存储偏移（`0x31E520`）诊断仅旧版可用；新布局
  跳过该诊断，避免误读。
- 旧 ntoskrnl 的相对调用 bugcheck 打印 stub（`0x25C650 → 0x6211C0`）
  仅旧布局安装；新布局不写该 stub，避免破坏新 ntoskrnl。
- `TryInstallSwitchTrap` 同步支持两套 pre-EBS switch 站点与 helper 目标。

## 3. 构建与刷写

```bash
# 在 acpi219 产品树上更新 EbsMarkerDxe.c 后：
cd sources/uefi_ref/Project-SunUEFI/upstream/Mu-Silicium/Platforms/Xiaomi/mojitoProductPkg
PATH=$SUN/build/host-tools/usr/bin:$PATH \
  $SUN/.venv/bin/python DeviceBuild.py build
# 产出 Build/mojitoProductPkg/DEBUG_CLANGPDB/FV/SILICIUM_UEFI.fd

cd /path/to/YARP
MOJITO_TOOLCHAIN=$SUN/build/host-tools/usr/bin \
  python3 tools/mojito_boot_combined.py \
  --fd private/analysis/fd_acpi220.bin \
  --out private/analysis/wrapped_boot_dual2_acpi220_zero.img
# target1 副本：在文件偏移 37556224 写 16 字节
#   "MOJREQ1\0" + u32 target=1 + u32 seq=220
```

作者机指纹：
- FD（3,145,728 B）：
  `7d18fb214c73c1f9ecb9269bb512afdc0aea2e1d368e59503c4390acca81078e`
- 合体 BOOT target=1（seq=220，100,663,296 B）：
  `151fea1c211a27a0ed24b78da6861a458d31293df65863460698fa303121a834`
- 合体 BOOT zero（默认 Android，100,663,296 B）：
  `82a06515309b32908ff4549787a74a839a28dc58774bb32f448177e356bd3f86`
- `EbsMarkerDxe.efi`（29,184 B）：
  `1e76a39ecb37fb23ba484387be1e7e86e1b7cc6584f05074d291b54b00d6912f`

刷写通过 EDL 写 `boot_a`（LUN4）并回读校验（脚本模式见
`private/woa/flash_acpi220.sh` 与 cleanroom README；写入前确认当前
`boot_a` 已备份）。

## 4. 验证结果（2026-12-22）

1. **纯官方 WinPE**：`esp_test_official.img`（官方 26300 启动树 +
   未修改 `boot.wim`）在 acpi220 下启动，进入 Windows Setup
   “安装驱动程序以显示硬件 / 缺少计算机需要的媒体驱动程序”页面
   （官方 WinPE 无 UFS 驱动，属预期）；证明启动链修复生效。
2. **helper ESP**：官方 26300 启动文件 + 官方 `boot.wim` 仅改
   `Setup\CmdLine` 并注入 `mojito_ufs`/`mojito_touch`/helper 的 ESP
   完成 Windows 11 Pro 26300 安装（`mjt cleanroom 26300 INSTALL OK`），
   OOBE 完成、触控正常、MojitoLink 正常、所有 WOA 设备 OK。
3. **旧布局兼容**：旧 26100.6584 WinPE 的 0x173C4 识别路径与补丁仍保留；
   未在本次 cleanroom 中重新跑旧 WinPE，但代码按原偏移与校验字保持原样。

## 5. 遗留

- Windows 26300 上 `mojito_refresh.sys` 会导致登录时 `dwm.exe` 栈溢出
  （`0xc00000fd`），已在本 cleanroom 中默认禁用；详见
  [`../../woa/cleanroom-26300/README.md`](../../woa/cleanroom-26300/README.md)
  第 6.3 节。
- 后续新 Windows 版本若再次改变 winload/ntoskrnl 布局，应按同样方法
  对照新二进制扩展 `WL_LAYOUT` 表并校验关键指令字。
