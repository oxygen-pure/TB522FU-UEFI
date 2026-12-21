# WOA acpi216：标准 UEFI PAS/PIL 启动 ADSP + Windows 真实电池

> 阶段索引与当前状态见 [README](README.md) 与 [docs/status.md](../../../docs/status.md)。

**状态：2026-12-17 下午实机验证。** 在 acpi208（标准 GPU ZAP/PIL + 动态
`GPU0` SSDT）基础上，acpi216 完成 ADSP 的标准 UEFI PAS/PIL 加载与 TZ 认证，
并把 Windows 侧电池从“无驱动/参考包假驱动”推进到**自写 Battery-class
miniport 读取本机真实电量计**：

- UEFI 从 ESP `\fw\adsp\` 读取本机原厂 Lenovo 076 ADSP 固件（68 个文件），
  先加载 `adsp_dtb.mdt`（PAS `0x24`），再加载 `adsp.mdt` + 56 个段文件
  （PAS `1`），经 `PAS_INIT_IMAGE` → `PAS_MEM_SETUP` →
  `PAS_AUTH_AND_RESET` 完成 TZ 认证；
- `MojitoAdspDiag`（312 B）实测 `Stage=5`、`Flags=0x1ffe`、`Status=0`，
  DTB/主镜像的 `ScmStatus/TzResult/RawA0` 全 0；
- DSDT 增加 `BAT0`（`_HID="MJTB0001"`）；Windows `mojito_batt.sys`
  （0.3.0.0，`ACPI\MJTB0001`，Class Battery）经 SMEM GLINK 打开
  `PMIC_RTR_ADSP_APPS` / battmgr，读取真实电池属性；
- Windows 实测：`Win32_Battery` 名称/电量正常、root\wmi `BatteryStatus`
  `Charging=True/PowerOnline=True/Voltage≈3713mV/RemainingCapacity≈17.8Wh`、
  `GetSystemPowerStatus AC=1 Flag=8(充电中) LifePct=37`；`qcom_gpu`、
  `mojito_bl` 同时 Running；删除 ESP 诊断配置并连续重启 3 次后保持。

> 边界：未做拔线放电时长/充满截止/任务栏图标逐像素验证；ADSP 固件、
> 电池驱动签名证书/私钥不随仓库分发；ADSP 固件必须取自本机原厂固件包或
> 设备自身 `modem` 分区。

## 1. 为什么需要 UEFI 启动 ADSP

- mojito 的 `pmih0108` 充电 IC / 电量计由 ADSP 上的 `pmic_glink` battmgr
  服务独占；Linux 由 `remoteproc_adsp` + `pmic-glink` + `qcom_battmgr`
  使用它；
- Windows 没有可用的原生 ADSP 启动路径（参考包 Erhai 的
  `erhai_batt.sys` 是模拟数据，不是真实电量计）；必须由 UEFI 用标准
  Qualcomm PAS/PIL 认证并释放 ADSP，再在 Windows 与 ADSP 的 GLINK 通道
  通信；
- 与 acpi208 的 GPU ZAP 加载相同：UEFI 直接通过 SIP SMC 调用 TZ PAS
  服务（`QCOM_SCM_PROTOCOL` 在本机最小环境未安装时走直连后备）。

## 2. UEFI 侧实现（`MojitoAdspInit.c`）

源码在
[`../../mojitoProductPkg/Applications/ProductCore/MojitoAdspInit.c`](../mojitoProductPkg/Applications/ProductCore/MojitoAdspInit.c)
/.h，由
[`woa-adsp-battery.patch`](../patches/woa-adsp-battery.patch) 接入
`ProductCore.inf`，在 `PianoProductCore.c` 的 `MojitoGpuInit()` 之后调用。
acpi216 已移除 acpi209–215 的诊断用 config/marker（`base.txt`、`skip`、
`noauth_*` 等），固定为完整加载 + 认证。

### 2.1 固件文件与 ELF 组装

ESP `\fw\adsp\` 的 68 个文件（从本机原厂 modem/`modem_a.img` 的
`/image/` 提取）：

- `adsp.mdt`（8,604 B，sha256
  `0b23e79821f03e438a88eefb2b1a7dfe358f3cea47a08042944503c91b583a35`）；
- `adsp.b00`..`adsp.b57`、`adsp.b59`（58 个文件；`adsp.b29`/`adsp.b58`
  为 BSS-only 段，无对应文件）；
- `adsp_dtb.mdt`（4,044 B，sha256
  `7c4b11959d610b5cb98d8a67f56fbc8e99685a15f14ca31ec3ce50cc2117dc19`）
  + `adsp_dtb.b00`..`b02`；
- `adspr.jsn`、`adsps.jsn`、`adspua.jsn`、`adspuo.jsn`、`battmgr.jsn`。

加载器逻辑（同 `MojitoGpuInit` 的 MDT 读取方式）：

1. 枚举所有 SimpleFileSystem handle，读取 `\fw\adsp\adsp_dtb.mdt` 与
   `\fw\adsp\adsp.mdt`（每文件上限 1 MiB）；
2. 校验 ELF32 头、phdr 表（`e_phentsize=0x20`、`2 ≤ e_phnum ≤ 128`）、
   首 phdr 非 PT_LOAD；找 `(p_flags & (7<<24)) == (2<<24)` 的 hash 段；
3. metadata = 首段（ELF 头+phdr）`HeaderSize` + hash 段 `HashSize`；
   若 hash 不在 MDT 内则读取对应 `bNN` 文件；分配
   `EfiReservedMemoryType` 页、拷贝并 `WriteBackDataCacheRange`；
4. 统计 PT_LOAD 中非 hash、`p_memsz!=0` 的可加载段，若任一段带
   `BIT27`（RELOCATABLE）则后续段按 `p_paddr - MinAddr` 重定位到
   carveout 基址；检查总跨度 `MemSize ≤ carveout size`；
5. 调用 `PAS_INIT_IMAGE` →（可重定位镜像）`PAS_MEM_SETUP` → 读取每个段
   `bNN` 到 carveout（BSS 部分清零）→ `WriteBackDataCacheRange` →
   `PAS_AUTH_AND_RESET`。

### 2.2 固定 carveout 与 SMC ABI

| 镜像 | PAS ID | carveout base/size | 实际段跨度 | metadata | 段数/文件数 |
|---|---:|---|---|---|---|
| `adsp_dtb.mdt` | `0x24` | `0x9ED80000 / 0x80000` | `0x28000`（Min `0x9F280000`） | 4,044 B | 1 / 1 |
| `adsp.mdt` | `1` | `0x9EE00000 / 0x5600000` | `0x5600000`（Min `0x9EE00000`，Max `0xA4400000`） | 8,604 B | 58 / 56 |

PAS/SMC 常量与 GPU ZAP 相同：`PAS_INIT_IMAGE=0x02000201`（ParamId
`0x82`）、`PAS_MEM_SETUP=0x02000202`（`0x03`）、
`PAS_AUTH_AND_RESET=0x02000205`（`0x01`）；调用时
`a0 = SmcId | 0x40000000`、`a1 = ParamId`。

两个关键实测约束：

- **重试上限 100000**：TZ 在认证约 29 MB ADSP 时反复返回 `a0=1`
  （`QCOM_SCM_INTERRUPTED`），每次需把 `a0` 设为上一次返回值重试并保留
  `a0` 返回的 `x6` token（`ARM_SMCCC_QUIRK_QCOM_A6`）。最初 16 次重试
  在 TZ 仍返回 `a0=1` 时就放弃，导致 `PAS_INIT/SETUP/AUTH` 报错；
- **主 ADSP 基址必须是 `0x9EE00000`**：测试改到 `0x89E00000` 时
  `PAS_MEM_SETUP` 返回 `a0=0xffffffffffffffff, a1=3`；TZ 拒绝非原厂
  carveout 位置。metadata 页用 `EfiReservedMemoryType` 且永不释放
  （TZ 会开 XPU 保护）。

### 2.3 诊断变量 `MojitoAdspDiag`

GUID `{7A6B2C41-9E1D-4B7A-8C3E-5D2AF164908B}`，312 B（8×u32 头 +
`Status` u64 + DTB 136 B + Main 136 B；每个 image 含
`FileBytes/MinAddr/MaxAddr/MemSize/MetadataAddr/MetadataBytes/Segments/
LoadedFiles/Relocatable/ScmStatus[3]/TzResult[3]/RawA0[3]/CarveoutBase`）。
acpi216 成功值：

```
hdr: Magic='MJAD' Version=1 Stage=5 Flags=0x1ffe ScmRevision=0
     ScmProtocol=0 RawSmcUsed=1 Reserved=0 Status=0
Dtb:  FileBytes=4044 Min=0x9f280000 Max=0x9f2a8000 MemSize=0x28000
      MetadataAddr=0xd30b4000 MetadataBytes=4044 Segments=1 LoadedFiles=1
      Relocatable=1 ScmStatus/TzResult/RawA0=0 Base=0x9ed80000
Main: FileBytes=8604 Min=0x9ee00000 Max=0xa4400000 MemSize=0x5600000
      MetadataAddr=0xd30b1000 MetadataBytes=8604 Segments=58 LoadedFiles=56
      Relocatable=1 ScmStatus/TzResult/RawA0=0 Base=0x9ee00000
```

`Flags=0x1ffe` = bits 1..12 全置位（FILES/DTB ELF+INIT+SETUP+SEGMENTS+
AUTH/MAIN ELF+INIT+SETUP+SEGMENTS+AUTH），bit0 `SCM_FOUND` 为 0、
bit12 `RAW_SMC` 为 1；无任何诊断跳过位（BIT13..17 为 0）。

### 2.4 SimpleInit RamLog 冲突（acpi209 红屏根因）

ADSP carveout `0x9EE00000..0xA4400000` 包含 `Display_Demura`
（`0xA3500000..`）；ADSP 认证后 TZ 对该范围开 XPU 保护。acpi209 首次认证
成功后，SimpleInit 在 `RamOnlySerialPortLib/RamLog.c` 读取
`0xA3500000` 的 Ring 签名触发数据中止（用户实拍红屏）：

```
EXC ESR 96000010 ELR D168CC78 FAR A3500000 INS B9400108  ; ldr w8,[x8]
```

修复在 SunUEFI 根目录（新补丁 [`woa-adsp-ramlog.patch`](../patches/woa-adsp-ramlog.patch)）：

- `uefi/components/product-support/Library/RamOnlySerialPortLib/RamLog.c`
  基址改 `0xA8200000`（与 `MojitoRamLogSerialPortLib`/ProductCore 日志环一致）；
- `PianoDwc3Device.c` 的 `PIANO_USB_CONSOLE_BASE` 后备值同步 `0xA8200000`；
- `tools/prepare_simpleinit.py` 增加幂等判断，允许重复重建 SimpleInit。

重建指纹：SimpleInit 26,828,800 B /
`594ca7f160bb097c313cb505edc431c6ba14afbad219172b256eeb61622627f5`；
APP payload 26,828,864 B /
`3cfb23b6c08206d10fe96cea9e70be8f4559ffd84191da489f6ababb42528a1f`。

## 3. ACPI 与 Windows 驱动

- `Dsdt.asl` 新增：

  ```asl
  Device (BAT0) {
      Name (_HID, "MJTB0001")
      Name (_UID, 0)
      Name (_CCA, 0)
      Name (_S0W, 3)
      Method (_STA, 0, NotSerialized) { Return (0x0F) }
  }
  ```

- `mojito_batt.sys`（0.3.0.0，`repro/woa/battery/`）：Battery-class
  miniport，SMEM/TCSR/IPCC/GLINK 常量、属性语义、构建与 catalog 流程、
  验证命令与排错见 [`repro/woa/battery/README.md`](../../woa/battery/README.md)。
  最关键修复：`BatteryClassIoctl` 返回 `STATUS_NOT_SUPPORTED` 的 IOCTL
  （`0x294050` 等）必须在 `Ioctl` 本地完成 IRP，不能转发给下层 ACPI PDO，
  否则 `Publish` 返回后设备栈硬挂起（无 bugcheck、无 minidump）。

## 4. 指纹（acpi216）

| 产物 | 大小 | sha256 |
|---|---:|---|
| `SILICIUM_UEFI.fd`（product FD） | 3,145,728 B | `890f547fa629423f97d0f37ee0ca44bb0b4ab3e4dc40ecc0c9c5c0a02d3a7fca` |
| 合体 BOOT target=1（seq=216） | 100,663,296 B | `a0cf4d894dce522ecf2ab0b33e63bba108656e2a15fb745bc2512970944aa7cc` |
| 合体 BOOT 零请求页 | 100,663,296 B | `6013966240bf5ef31236f13a822e46f67a837f80c150756bf0963bb3072b46e1` |
| SimpleInit | 26,828,800 B | `594ca7f160bb097c313cb505edc431c6ba14afbad219172b256eeb61622627f5` |
| APP payload | 26,828,864 B | `3cfb23b6c08206d10fe96cea9e70be8f4559ffd84191da489f6ababb42528a1f` |
| `mojito_batt.c` | — | `347a71c05b34295f9bedc4cd0591194f6573e5641d641abe3d5727636974eec7` |
| `mojito_batt.sys`（0.3.0.0） | 23,576 B | `c6b7c0527b0b3ffcce679632faa70f4958e53a1c8cf95f1c90f4b785c72903a3` |
| `mojito_batt.inf` | 866 B | `4fe4b7f5a75922e8e899700825dc67e632bef7ab619a9a72cdb0dc53261d9191` |
| `mojito_batt.cat`（本机测试证书重签） | 2,165 B | `2259829471e207c75f86c01498540f645c1e82c546100ee0708f497cb563cdb9` |
| 本机原厂 `adsp.mdt`（不入库） | 8,604 B | `0b23e79821f03e438a88eefb2b1a7dfe358f3cea47a08042944503c91b583a35` |
| 本机原厂 `adsp_dtb.mdt`（不入库） | 4,044 B | `7c4b11959d610b5cb98d8a67f56fbc8e99685a15f14ca31ec3ce50cc2117dc19` |

- 写入 `boot_a` 前备份：`private/analysis/before_acpi216_boot_a.img`
  = acpi215 target1 `0aa5b7d819a9984958b0feee8f8f3bbe7d93bd64d441986a1792dc57c23f936c`；
  EDL 写后回读哈希与 target1 一致；ESP `\fw\adsp\` 68 个文件，删除
  `base.txt` 后重启仍正常加载。
- 历史阶段：acpi208 FD `f5f46239…` / target1 `f955c0c5…`（GPU ZAP）保留于
  [`woa-acpi208-gpu-zap.md`](woa-acpi208-gpu-zap.md)。

## 5. 复现步骤

1. 按 [`../README.md`](../README.md) 的干净构建链，先对 SunUEFI 根目录应用
   `prepare_simpleinit-ui-hooks.patch` → `woa-simpleinit-prepare-boot.patch`
   → `woa-adsp-ramlog.patch`（含 RamLog 基址与 prepare_simpleinit 幂等），
   再重建 SimpleInit（`build_simpleinit.sh --product-gui-pump`）与
   `mojito_product_image.py` APP payload；
2. 复制更新后的 `repro/uefi/mojitoProductPkg/` overlay（新增
   `Applications/ProductCore/MojitoAdspInit.c/.h`，`Dsdt.asl` 含 `BAT0`）；
3. Mu-Silicium 根目录依序应用补丁，`woa-adsp-battery.patch` 排在
   `woa-gpu-zap.patch` 之后、`woa-diagnostics-outside.patch` 之前；
4. 从本机原厂 modem/076 固件提取 `\fw\adsp\` 68 个文件到 ESP，校验
   `adsp.mdt`/`adsp_dtb.mdt` 哈希；无需任何 `base.txt`/marker；
5. 构建 FD（3,145,728 B）、组装合体 BOOT target=1（seq=216），EDL 备份/
   写入/回读/复位；
6. Windows 侧按 [`repro/woa/battery/README.md`](../../woa/battery/README.md)
   构建/重签 catalog/安装 `mojito_batt`，重启后用第 4 节的命令验证；
   读取 `MojitoAdspDiag` 应为 `Stage=5 Flags=0x1ffe`。

## 6. 排错

- **红屏 `FAR A3500000` / `ESR 96000010`**：SimpleInit 日志环在 ADSP
  carveout 内；确认应用了 `woa-adsp-ramlog.patch` 并重建了 SimpleInit
  与 APP payload（`RamLog.c` 基址 `0xA8200000`）；
- **`MojitoAdspDiag` 中 `PAS_INIT_IMAGE` 返回 `a0=1` 后失败**：重试上限
  不足或重试未传 `x6` token；用 100000 次并按 `ARM_SMCCC_QUIRK_QCOM_A6`
  保留 x6；
- **`PAS_MEM_SETUP` 返回 `a0=-1,a1=3`**：主 ADSP 基址不是原厂
  `0x9EE00000`；不要覆盖 base；
- **ADSP 认证成功但 SimpleInit 仍红屏/挂起**：检查 `Display_Demura`
  `0xA3500000` 与 ADSP carveout 重叠；确认 `RamOnlySerialPortLib` 与
  `PianoDwc3Device` 均使用 `0xA8200000`；
- **Windows 无电池设备**：见 [`repro/woa/battery/README.md`](../../woa/battery/README.md)
  §5（先看 ADSP 变量与 68 个文件，再检查驱动安装/重启）；
- **Windows 冻结**：检查 `BatteryClassIoctl` 不支持的 IOCTL 是否已本地
  完成；旧驱动曾把 `IOCTL_BATTERY_CHARGING_SOURCE_CHANGE=0x294050`
  透传给 ACPI PDO 导致硬挂起。
