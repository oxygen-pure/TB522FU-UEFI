# acpi221：EbsMarkerDxe 第三套 winload/ntoskrnl 布局（Windows 更新 26100.10248/10251）

> **补充（2026-12-31）**：B 方案纯 WOA 固件的内置 SimpleInit 配置 `boot.default="prober-0"`、`boot.timeout=0`、`boot.uefi_bootmenu=false`（无菜单、无 Fedora root），不能按文中 Plan A 的“在 SimpleInit 选择”操作；恢复/更新 ACPI/启动请参考 `docs/status.md`、`repro/woa/cleanroom-26300/README.md` 与 `docs/审计-2026-12-31-可复现性.md`。

> 阶段索引与当前状态见 [README](README.md) 与 [docs/status.md](../../../docs/status.md)。

**状态：2026-12-22 夜间实机验证；2026-12-23 更新到 UBR 10253 后
`winload.efi`/`ntoskrnl.exe`/`bootmgfw.efi` 哈希未变，acpi221 直接正常过
徽标，无需新布局。** Windows Update 把 cleanroom 26300 的
`winload.efi` / `ntoskrnl.exe` 从 `26100.9444` / `26100.9457` 升到
`26100.10248`（系统 UBR 10251）后，acpi220 因 `EbsMarkerDxe` 不认识新
布局而卡在 Windows 徽标（无转圈）。acpi221 增加第三套 `WL_LAYOUT`
（`mLayoutNew10248`），保持旧 26100.6584 与 9444/9457 兼容；实机刷入
`boot_a`（LUN4）后 Windows 正常过徽标并完成剩余更新进入桌面。

## 1. 现象与根因

- Windows 更新重启（2026-12-22 17:54 前后）后停在 **Windows 徽标、无转圈**；
  强制断电两次后进入 WinRE“选择键盘布局”页（WinRE 无触摸驱动，无法操作）。
- EDL 读回 `boot_a` 仍为 acpi220/target=1（哈希 `151fea1c…`），固件链未损；
  ESP 的 `bootmgfw.efi`/`BOOTMGR.EFI`/`boot.stl`/`boot.pnd.stl`/`bcd` 被
  Windows Update 更新。
- Windows 分区 WinSxS 出现新组件目录
  `arm64_microsoft-windows-b..vironment-os-loader_..._10.0.26100.10248` 与
  `arm64_microsoft-windows-os-kernel_..._10.0.26100.10248`；当前
  `System32\winload.efi` 3,247,952 B（`697baba4…`）、`ntoskrnl.exe`
  11,676,664 B（`c1ef6094…`），与 ISO 9457 的 3,190,032 / 11,582,496 B 不同。
- 根因与 acpi220 记录的旧 WinPE 卡徽标一致：`EbsMarkerDxe` 依赖调用者
  `LR` 低 12 位 + PE 头 + 关键指令字识别 winload 布局；只有 26100.6584 和
  26100.9444 两套硬编码偏移。10248 的返回点/偏移不同，`DetectWinloadLayout`
  匹配失败，winload/ntoskrnl 的 EBS 上下文恢复、SVAM 重定向、AMU 补丁全部
  未安装，最终挂死在徽标。

> 更新过程中曾出现“更新到 30% 关机/断电后无法启动”。在刷入 acpi221 后
> 选择 Windows 启动，系统继续转圈完成剩余更新并正常进入桌面——更新未损坏，
> 只是旧固件无法引导新版 winload。

## 2. acpi221 改动

[`../mojitoProductPkg/Drivers/EbsMarkerDxe/EbsMarkerDxe.c`](../mojitoProductPkg/Drivers/EbsMarkerDxe/EbsMarkerDxe.c)
（sha256 `11d422ff8364538ad0a9c6e2141362dc4ecf17ee314df3a36f83b05a6b59f386`）：

- 新增 `mLayoutNew10248`，`DetectWinloadLayout` 与 `TryInstallSwitchTrap`
  的 `Trials` 从 2 扩到 3（布局名 `new10248`）。
- 新布局偏移逐项与 10248 二进制核对：

| 字段 | 26100.10248 值 | 说明 |
|---|---|---|
| RetRva | `0x177F4` | `cmp w19,#1`（`0x7100067F`） |
| RestoreRva / RestoreWord | `0x17804` / `0x9400C87B` | EBS 后上下文恢复 `bl` |
| PreSwitchRva / PreSwitchWord | `0x177D4` / `0x9400C887` | EBS 前切换调用 |
| SwitchFnRva | `0x499F0` | 上下文切换 helper |
| SvamRva | `0x17E38` | `ldr x8,[..]; mov x15,x8`（+4 为 `0xAA0803EF`） |
| OptFnRva | `0x612B0` | `RtlQueryFeatureConfiguration` 入口 `0xA9BD7BFD` |
| WalkerRva / WalkerWord | `0x226AC` / `0x9406D3D3` | 最终跳板页表遍历 `bl` |
| CtxDOff | `0x33C600` | 由 VPIDR_EL2 初始化处 CtxC `0x33C5A0 + 0x60` |
| F7Off / StkOff | `0x33C8F8` / `0x33C758` | 最终跳转目标 / 交接栈 |
| NtosEntryRva | `0xAB6F20` | ntoskrnl PE entry |
| NtosAmu1Rva | `0x48CD94` | `cbz w8`（`0x340000C8`）→ `b`（`0x14000006`） |
| NtosAmu2Rva | `0x4A0DA0` | `tbz w8,#8`（`0x36400088`）→ `b`（`0x14000004`） |
| NtosBcStub | FALSE | 旧 bugcheck stub 不适用于新布局 |

## 3. 构建与刷写

沿用 [`../README.md`](../README.md) 的构建顺序（产品树已就绪时）：

```bash
SUN=$PWD/sources/uefi_ref/Project-SunUEFI
MU=$SUN/upstream/Mu-Silicium
P=$MU/Platforms/Xiaomi/mojitoProductPkg
# 修改 P/Drivers/EbsMarkerDxe/EbsMarkerDxe.c 后增量构建（约 4 s）
export PATH=$SUN/build/host-tools/usr/bin:$SUN/.venv/bin:$PATH
cd "$P" && $SUN/.venv/bin/python DeviceBuild.py build
# -> $MU/Build/mojitoProductPkg/DEBUG_CLANGPDB/FV/SILICIUM_UEFI.fd

cd /path/to/YARP
MOJITO_TOOLCHAIN=$SUN/build/host-tools/usr/bin \
  python3 tools/mojito_boot_combined.py \
  --fd private/analysis/fd_acpi221.bin \
  --out private/analysis/wrapped_boot_dual2_acpi221_zero.img
# target1 副本：偏移 37556224 写 "MOJREQ1\0" + u32 target=1 + u32 seq=221
tools/edl.sh w boot_a /abs/path/wrapped_boot_dual2_acpi221_target1.img --lun=4
tools/edl.sh r boot_a /tmp/verify.img --lun=4
sha256sum /tmp/verify.img   # 必须等于 target1 镜像哈希
tools/edl.sh reset
```

> `tools/edl.sh` 会切到 `sources/edl` 工作目录，镜像路径必须用**绝对路径**。

作者机构建指纹：

- FD（3,145,728 B）：`c16a7b9b183b0ca0d9bfc6f23e70f14407fd6b530407850b06743679fb9c49e6`
  （`private/analysis/fd_acpi221.bin`）
- 合体 BOOT zero（100,663,296 B）：
  `455f6bb0841235927fc03ce5bd67b6e879d6274f97a32f19c6ba9c13c1294095`
- 合体 BOOT target=1（seq=221，100,663,296 B）：
  `1c3441f6c5bd5be1d513407665a459878ebe6ee1733e770d1e1f740eff3e241c`
- `EbsMarkerDxe.c`：`11d422ff8364538ad0a9c6e2141362dc4ecf17ee314df3a36f83b05a6b59f386`

## 4. Windows 更新处置与恢复流程

适用于本机后续 Windows 更新（尤其是 26300 Beta 分支更新 `winload`/`ntoskrnl`）：

1. **更新前备份**当前 `boot_a`（EDL 读整分区）并保留 `private/analysis/` 下
   的 FD/合体 BOOT 指纹；确认 9008 EDL 可用。
2. **更新重启后卡 Windows 徽标/转圈不走**：
   - 不要反复刷 ESP 或重装系统；先确认 `boot_a` 请求页仍为 `target=1`、
     固件哈希未变；
   - 进 9008 EDL，把已支持当前 winload 布局的合体 BOOT（cleanroom 基线为 acpi221；作者机当前 acpi228
     target1）写入 `boot_a`（LUN4），**回读哈希校验一致**后 `reset`；
   - 在 SimpleInit 菜单选择“启动 Windows”；若更新尚未完成，系统会继续
     转圈完成剩余更新后进入桌面。
3. **更新在 30%/中途被断电/关机**：同上，只需引导进入 Windows，更新会继续
   完成；不要清 ESP、不要删 `WinSxS` 或重装驱动。
4. **误入 WinRE“选择键盘布局”页**（无键盘/触摸驱动）：长按电源强制关机；
   进 SimpleInit 选 Linux（Fedora）或 9008 EDL 处理。不要在该页面停留。
5. **下次更新后若再次卡徽标**：从 Fedora 挂载 Windows 分区，检查 WinSxS
   最新 `winload`/`ntoskrnl` 版本目录（`arm64_microsoft-windows-b..vironment-os-loader_*`、
   `arm64_microsoft-windows-os-kernel_*`）。若出现超过 10248 的新布局：
   - 按本文件 §2 的字段重新定位偏移（EBS 返回/恢复/切换代码模式、VPIDR
     初始化处 CtxC、最终交接全局量、ntoskrnl PE entry 与 AMU 模式字），
     在 `mLayoutNew*` 新增布局并扩 `Trials`；
   - 重新构建 FD、打包合体 BOOT target=1 并用 EDL 刷 `boot_a` 回读校验。
   若暂时只需回退，可从 WinSxS 保留的旧版本目录恢复匹配的
   `winload.efi`/`ntoskrnl.exe`（本机更新保留了 9444/9457 组件目录），但必须
   与旧固件布局匹配且更新可能再次覆盖，不推荐作为长期方案。

## 5. 边界

- acpi221 只新增 winload/ntoskrnl 10248 布局支持；未改动 ACPI/驱动栈；
- Windows 更新后 `mojito_batt` 等驱动状态需在系统中另行核验；
- 本阶段未推送公开仓库前请以本地 `private/analysis/` 指纹与备份为准。
