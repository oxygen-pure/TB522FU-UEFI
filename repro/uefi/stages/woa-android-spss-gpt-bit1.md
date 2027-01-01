# WOA 阶段存档：Windows 分区导致 Android SPSS 崩溃与 GPT BIT1 修复（acpi181）
> 阶段索引与当前状态见 [README](README.md) 与 [docs/status.md](../../../docs/status.md)。

> **历史阶段说明（2026-12-17 审计；2027-01-01 同步）**：本文件是当时阶段的记录与作者机指纹；
> cleanroom 基线为 **acpi221**；当前仓库额外包含 acpi228 `EbsMarkerDxe` 与 acpi229
> WCN0 中断/Pptt（见 [`woa-acpi228-ebs-diag.md`](woa-acpi228-ebs-diag.md)、
> [`woa-acpi229-wlan-irq.md`](woa-acpi229-wlan-irq.md)）。复现当前固件请用
> [`../README.md`](../README.md) 的完整顺序；如需逐字节复现本阶段，请从本仓库
> git 历史取出当时的 `Dsdt.asl`/源码快照与补丁（例如
> `git log -- repro/uefi/mojitoProductPkg/AcpiTables/Dsdt.asl`）。


日期：2026-12-16 晚
状态：**已实机验证** —— Android 恢复启动到 `sys.boot_completed=1`（ZUX OS
076，`TB522FU_PRC/TB522FU:17/CQ2A.260712.001/10.076.261103C`）；Windows 11
Pro 26200 ARM64 仍能经 UEFI SimpleInit 启动到登录界面（用户实机确认）。

> **后续进展**：本页验证时 Windows 到登录界面（`Other user`）；后续
> acpi182 + ufs28 已进入 Windows 桌面且触摸 HID 可用，见
> [`woa-acpi182-touch-hid.md`](woa-acpi182-touch-hid.md)。

## 现象

安装 Windows 后，在 3 秒选择页选 Android（请求页 `target=0` 或音量上）会在
开机约 2.4 秒时早期崩溃/重启。不是分区损坏：Android 的 `super`/`userdata`
未被改写，`modem_a` 的 FAT16 内容与 076 包 `NON-HLOS.bin` 前缀逐字节一致，
`spss1p.*` 文件哈希与包内相同。

## 根因链

用只读 EDL 读取 `rawdump`（LUN0）与 `logfs`（LUN4）后得到两条关键证据：

1. **Android 内核 panic**（`rawdump` 的 `dmesg_dumps.bin`）：
   ```text
   [    2.376219][ T1049] Kernel panic - not syncing: Panicking, auth and reset failed for remoteproc 188101c.remoteproc-spss
   ```
   调用栈：`spdaemon` → `spcom_device_ioctl` → `rproc_boot` → `rproc_start`
   → `spss_start+0x1c0/0x1d4 [qcom_spss]`。`spss_start` 在
   `qcom_scm_pas_auth_and_reset()` 失败时直接 panic。
2. **原厂 UEFI 的 SPSS 预加载失败**（`logfs` 的 `UEFILOG*.TXT`）：
   ```text
   - ... SPSSDxe.efi
   Overriding PIL cfg by caller
   [MountFatExt] Failed to get unique handle
   pil-SPSS Mount partition return Not Found
   pil-SPSS Failed to get MDT size
   pil-SPSS Failed to load metadata
   pil-SPSS Failed to boot subsys
   SPSSLib:: SPSSLib_LoadSPSS ProcessPilImageExt = Load Error
   ```
   SPSS 正常由原厂 UEFI 预加载（`spss_utils.c` 注释也确认 UEFI 加载后内核只
   在 SSR 时走 PIL）；UEFI 预加载失败后，Android 内核的 `qcom_spss` 回退路径
   在 `auth_and_reset` 阶段失败并触发 panic。
3. **为什么 `MountFatExt` 找不到唯一分区**：
   - `xbl-config.dtb` 的 `/soc/pil/pil_images/SPSS_CFG` 中
     `PartiGuid = <0xebd0a0a2 0xb9e54433 0x87c068b6 0xb72699c7>`
     （Microsoft **Basic Data** 类型 GUID），`ImagePath = "\image\spss1t"`。
   - 原厂 UEFI 的 EDK2 `PartitionDxe` 会根据 LUN0/LUN4 的 GPT 创建分区
     BlockIO handle；`PILDxe` 的 `MountFatExt` 通过 `PartiGuid` 找唯一
     Basic Data 分区。
   - 原布局中只有 LUN4 `modem_a` 是 Basic Data（LUN0 旧 16 分区没有 Basic
     Data；17 `sunuefi_root` 是 Linux、18 `sunuefi_esp` 是 EFI System）。
     2026-12-16 为 Windows 新增的 LUN0 **19 `win_install`** 与 **21
     `Windows`** 两个分区都是 Basic Data，于是三个 Basic Data 分区导致
     “无法得到唯一 handle”，`SPSSDxe` 找不到 FAT 分区而加载失败。

```text
EDK2 GptLib/PartitionDxe 逻辑（与本机 Mu-Silicium 源码一致）：
  GptLib.c: Attributes & BIT1  -> PEntryStatus[i].OsSpecific = TRUE
  PartitionDxe/Gpt.c: OsSpecific 的分区跳过，不创建 BlockIO 子句柄
```

## 修复

需要同时满足两个互不冲突的目标：

- **原厂 UEFI**（开机后先于选择器运行，负责 SPSSDxe）：只看得到唯一的
  Basic Data `modem_a`；
- **我们的 SunUEFI 产品固件**（负责 SimpleInit → Windows Boot Manager）：
  仍能看到 Windows 分区，Windows 才能启动。

### 1. GPT：给 19/21 号分区设置属性 BIT1（OS-specific / no-BlockIO）

原厂 UEFI 的 `PartitionDxe` 会跳过属性位 1（`Attributes & 2`）的分区；
`win_install`/`Windows` 的类型 GUID 保持 Basic Data 不变（Windows 内核看到
的 GPT 类型仍是标准 Basic Data）。这样原厂 UEFI 只暴露 `modem_a` 一个 Basic
Data 分区，SPSSDxe 恢复预加载；Android 正常启动。

工具：`tools/mojito_gpt_hide_windows.py`（`--clear` 可撤销）。用 EDL 只读
LUN0 GPT 的 4 个 4Kn 扇区后在本机生成新文件：

```bash
tools/edl.sh rs 1 1 /tmp/p_hdr.bin --lun=0
tools/edl.sh rs 2 1 /tmp/p_ent.bin --lun=0
tools/edl.sh rs 123871230 1 /tmp/b_ent.bin --lun=0
tools/edl.sh rs 123871231 1 /tmp/b_hdr.bin --lun=0

python3 tools/mojito_gpt_hide_windows.py \
  --p-hdr /tmp/p_hdr.bin --p-ent /tmp/p_ent.bin \
  --b-ent /tmp/b_ent.bin --b-hdr /tmp/b_hdr.bin \
  --outdir /tmp/gptbit1
# 输出 p_ent.bin / p_hdr.bin / b_ent.bin / b_hdr.bin

# 写前确认 GPT 备份在位；EDL 路径必须绝对
tools/edl.sh ws 2 /tmp/gptbit1/p_ent.bin --lun=0
tools/edl.sh ws 1 /tmp/gptbit1/p_hdr.bin --lun=0
tools/edl.sh ws 123871230 /tmp/gptbit1/b_ent.bin --lun=0
tools/edl.sh ws 123871231 /tmp/gptbit1/b_hdr.bin --lun=0
```

写后读回 `rs 1/2/123871230/123871231` 比对哈希，确认主/备 entries 中
`win_install` 与 `Windows` 的 attributes 为 `0x0000000000000002`（原为 0），
其余分区与 CRC 校验通过。作者机文件指纹：

| 文件 | sha256 |
|---|---|
| `p_ent.bin` = `b_ent.bin` | `430e5d06a61a915ddf66657251228fc6180519252fee37cded4a6c36f727d6a5` |
| `p_hdr.bin` | `edaffc9c46b9fc15250376e21261a0da3c8a27340aa75b224b21406b43629b3e` |
| `b_hdr.bin` | `245505ddb5dff42ba86fde5b960ae0426b6b5b030d2d84eaf569317ea8c510fb` |

仅修 Android 时做到这里即可（不改 `boot_a`）：请求页设 `target=0`，或
在 3 秒选择页选 Android。下一次原厂 UEFI 的 SPSSDxe 会成功，Android 不再
panic。

### 2. 产品固件：`PartitionDxe` 不跳过 BIT1 分区（Windows 必需）

`tools/mojito_gpt_add_windows.py` 生成的 19/21 分区保持 Basic Data 类型；
但我们的 SunUEFI 产品固件如果沿用 EDK2 原逻辑，会同样跳过 BIT1 分区，导致
SimpleInit/Windows Boot Manager 看不到 Windows 分区。补丁
`repro/uefi/patches/woa-partitiond-bit1-expose.patch` 修改
`Mu_Basecore/MdeModulePkg/Universal/Disk/PartitionDxe/Gpt.c`：创建子句柄时
不再因 `PEntryStatus[Index].OsSpecific`（即 GPT BIT1）跳过分区。

在已有 acpi180 产品树上叠加（之后构建 FD，组装合体镜像）：

```bash
SUN=/path/to/Project-SunUEFI
MU=$SUN/upstream/Mu-Silicium
KIT=/path/to/TB522FU-UEFI

cd "$MU" && patch -p1 < "$KIT/repro/uefi/patches/woa-partitiond-bit1-expose.patch"

export PATH=$SUN/build/host-tools/usr/bin:$SUN/.venv/bin:$PATH
cd "$MU/Platforms/Xiaomi/mojitoProductPkg"
"$SUN/.venv/bin/python" DeviceBuild.py build
# 产物: $MU/Build/mojitoProductPkg/DEBUG_CLANGPDB/FV/SILICIUM_UEFI.fd

cd /path/to/YARP
python3 tools/mojito_boot_combined.py \
  --fd "$MU/Build/mojitoProductPkg/DEBUG_CLANGPDB/FV/SILICIUM_UEFI.fd" \
  --out private/analysis/wrapped_boot_dual2_acpi181.img
# 请求页写成 MOJREQ1\0 + u32 target + u32 seq=181（offset 37556224）
python3 - <<'PY'
import struct
p='private/analysis/wrapped_boot_dual2_acpi181.img'
d=bytearray(open(p,'rb').read()); o=37556224
d[o:o+16]=b'MOJREQ1\x00'+struct.pack('<II',0,181)   # target=0 Android 默认；1=UEFI 默认
open(p,'wb').write(d)
PY

tools/edl.sh w boot_a /abs/path/wrapped_boot_dual2_acpi181.img --lun=4
tools/edl.sh r boot_a /tmp/boot181_verify.img --lun=4
sha256sum /abs/path/wrapped_boot_dual2_acpi181.img /tmp/boot181_verify.img
tools/edl.sh reset
```

注意：`acpi181` 是在 acpi180（含触摸 EBS 修复）之上只叠加 `PartitionDxe`
这一处产品改动，未改 `boot_a` 的选择器、内核或 Android 分支。

### 指纹（2026-12-16 实机）

| 产物 | sha256 |
|---|---|
| `SILICIUM_UEFI.fd`（按本仓 patch 对原始 CRLF 源树重建） | `40801aded8ffc44aaeeb879c26c084d9f2009e705a7590b2d8baa3b8a57d84d9` |
| 作者机实测 FD（同源码，编辑时临时 LF 行尾；仅调试信息差异） | `961fe77f7e851d2f0f28ed2b3e379bf68b8f156c02788d112c80fd3a74d9434c` |
| 实测合体 BOOT（seq=181, target=0） | `e87996c62072f4a0dfd761f99c5227601bfca3c9e80c7dc0b2f0b176459bb96b` |
| 实测合体 BOOT（seq=181, target=1，仅请求页 target 不同） | `2320497b8757f5db1b1a748b03b89d9b00e2ebfa265dc552ba4b8656792252d8` |

> FD 哈希差异说明：作者首次编辑 `Gpt.c` 时编辑器把 CRLF 变成了 LF，编译进
> `PartitionDxe` 的 DWARF 源码校验/调试段不同，导致整个 LZMA FV 不同；代码段
> 语义一致。按仓库 patch 在原始 CRLF 树上构建得到 `40801ade…`，两者均包含
> “创建子句柄时不跳过 OsSpecific”的改动。若需逐字节复现实测 FD，按本仓流程
> 使用原始 CRLF 文件并应用 patch 即可复现 `40801ade…`（功能与实测等价）。

## 实机验证

- **Android**：写回 `acpi181`（`boot_a` LUN4 回读哈希一致）后，`boot_a` 请求页
  `target=0`，重启自动进 Android：
  ```text
  getprop sys.boot_completed        -> 1
  getprop ro.build.fingerprint      -> Lenovo/TB522FU_PRC/TB522FU:17/CQ2A.260712.001/10.076.261103C:user/release-keys
  getprop ro.boot.slot_suffix       -> _a
  ```
  用户也确认 3 秒选择页选 Android 正常启动。
- **Windows**：请求页改为 `target=1`（或 3 秒选择页选 UEFI）→ SimpleInit
  菜单选 **启动 Windows** → Windows Boot Manager → Windows 11 登录界面
  （`Other user`）；用户实机确认正常。
- 当时设备（2026-12-16 晚）为 `acpi181`，请求页 `target=1`（UEFI 默认）；
  Android 仍可在 3 秒选择页按音量上进入，或把请求页 target 改 0 设为默认。

## 复现/排错要点

1. **先辨别 panic 归属**：`rawdump` 里 `dmesg_dumps.bin` 显示
   `auth and reset failed for remoteproc ...spss` 时，不要先怀疑分区损坏；
   先看 `logfs` 的 `UEFILOG*.TXT` 是否有 `[MountFatExt] Failed to get unique
   handle` / `pil-SPSS Mount partition return Not Found`。
2. **不要用改分区类型 GUID 来代替 BIT1**：`win_install`/`Windows` 必须保持
   Basic Data GUID 供 Windows 内核识别卷；BIT1 是 UEFI 固件层的“隐藏/不建
   BlockIO”属性，对 Windows 内核的 GPT 类型判断影响较小（本机已验证）。
3. **两边缺一不可**：只改 GPT BIT1 会让原厂 UEFI 正常、Android 正常，但
   产品固件（acpi180）也会跳过 Windows 分区 → Windows 不可启动；必须同时
   应用 `PartitionDxe` 补丁并重刷 `boot_a`（acpi181）。
4. 改 GPT 前保存主/备 4 个扇区；任何 `diskpart`/Windows 操作后重新核对
   entries 与 CRC；`--clear` 可恢复原属性（但 Android 会重新陷入 SPSS
   panic）。
5. 作者机只读诊断与原始 GPT 备份在 `private/analysis/androidfix_20261216/`
   （不入库）；其中 `boot_a.img` 是修复前 acpi180 整分区读回，`restore_*`
   是改 BIT1 前 GPT 四扇区。