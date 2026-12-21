# WOA acpi208：UEFI 标准 PAS/PIL ZAP 加载收口（Adreno 830）

> 阶段索引与当前状态见 [README](README.md) 与 [docs/status.md](../../../docs/status.md)。

**状态：2026-12-17 上午实机验证。** 在 acpi202（Erhai `qcom_gpu` 26.12.4.137 +
自写 `mojito_bl` 背光）基础上，acpi208 把 GPU 从“DSDT 静态暴露 `GPU0`”改为
**UEFI 标准 PAS/PIL 认证加载 ZAP，成功后才动态安装 `GPU0` SSDT**：

- UEFI 读取 ESP 上的 `\fw\gen80000_zap.mbn`（本机原厂签名版），按 Qualcomm
  ELF32 MDT 布局组装 metadata，依次调用 GPU PAS ID 13 的
  `PAS_INIT_IMAGE` → `PAS_MEM_SETUP` → `PAS_AUTH_AND_RESET`；
- 认证成功后将 PT_LOAD 段写入 GPU micro-code carveout `0x9b09a000/0x2000`；
- 仅当 `AUTH_AND_RESET` 成功且 `InstallAcpiTable` 成功时，才安装动态 SSDT
  `MojitoGpuSsdt`（`Device (GPU0)`，`_HID="HMRG0830"`，`_CRS` 与 acpi202 相同）；
- Windows 启动后 `ACPI\HMRG0830\0` Present=OK（`qcom_gpu=Running`）：
  WDDM 3.1、3840×2560@119 Hz、`D3D11CreateDevice(HARDWARE)` 返回 `S_OK` /
  FL `11_0`；`mojito_bl` 亮度 30%/75% 调节正常（重启后再次进入 UEFI 仍
  Stage 10、GPU OK）。

> 边界：未运行游戏/3DMark/144 Hz/HDR/WGC；GPU 驱动/UMD 仍为 Erhai 参考
> 包二进制（不随仓库分发）；`gen80000_zap.mbn` 需从**本机原厂 vendor 分区**
> 取得，仓库不包含该签名二进制。

## 1. 为什么 acpi202 不够“标准”

acpi202 把 `GPU0` 无条件写进 DSDT，Windows 侧 `qcom_gpu` 在作者机碰巧能
自行启动 D3D11；但 Erhai 参考流程（`TECHNICAL.md §1.1`）要求 UEFI 先做
PAS/PIL ZAP 认证加载，再让 `GPU0` 对 OS 可见：

- 原厂 Android/Linux 都通过 `qcom_scm` PAS 调用（GPU PAS ID 13）让 TZ 认证
  `gen80000_zap.mbn` 并释放 GPU；
- ZAP 签名与设备/SoC 绑定：Erhai 包里的 `gen80000_zap.mbn`
  sha256 `c67fa4d6c78357a7d04cee8fbc450e88ed351e423a9a679d823c2cbca1af4432`
  在 mojito 上 `PAS_INIT_IMAGE` 返回 `a0=0xffcfffbb`（TZ 认证失败）；
- mojito 076 固件包 vendor 镜像 `/firmware/gen80000_zap.mbn` 为
  sha256 `80eeed4d09cb1e22b6b1532da161e3b50079338ca2f28ee7fb01a6bf6a7bf8f0`
  （12,088 B，ELF32，PT_LOAD 948 B，hash 段偏移 `0x2000 / 0xf38`）。

## 2. UEFI 侧实现（`MojitoGpuInit.c`）

源码在 [`repro/uefi/mojitoProductPkg/Applications/ProductCore/`](../mojitoProductPkg/Applications/ProductCore/)：
`MojitoGpuInit.c/.h`、`MojitoGpuSsdt.asl/.h`，由 `woa-gpu-zap.patch` 接入
`ProductCore.inf`，并在 `PianoProductCore.c` 的 `MojitoPcieInit()` 之后调用。

### 2.1 文件查找与 metadata

1. 枚举 `EFI_SIMPLE_FILE_SYSTEM_PROTOCOL`，依次尝试
   `\fw\gen80000_zap.mbn`、`\EFI\MOJITO\gen80000_zap.mbn`；
2. 校验 ELF32 头（`e_phentsize=0x20`、`e_phnum≥2`、首个 phdr 非 PT_LOAD）；
3. 找 `(p_flags & 0x07000000) == 0x02000000` 的 hash 段，按 Linux
   `qcom_mdt_read_metadata()` 组装 `ehdr (0x94) + hash (0xf38)` 的连续
   metadata（4,044 B）；
4. PT_LOAD 段：`p_paddr=0x1000`、`p_filesz=p_memsz=0x3b4`、flags
   `0x08000007`（RELOCATABLE）；`min=0x1000`、`max=0x2000`、`mem_size=0x1000`。

### 2.2 PAS 调用（与 Linux/ScmDxeCompat 相同 SMC ABI）

| 步骤 | SMC ID | ParamId | 参数 | 结果检查 |
|---|---|---|---|---|
| `PAS_INIT_IMAGE` | `0x02000201` | `0x82` | `{13, metadata_phys}` | `a0=0 && a1=0` |
| `PAS_MEM_SETUP` | `0x02000202` | `0x03` | `{13, 0x9b09a000, 0x1000}` | `a0=0 && a1=0` |
| `PAS_AUTH_AND_RESET` | `0x02000205` | `0x01` | `{13}` | `a0=0 && a1=0` |

- SMC 调用：`a0 = SmcId | 0x40000000`、`a1 = ParamId`、`a2..a5 = 参数[0..3]`；
- **正返回值重试**：TZ 可能返回 `a0=1`（`QCOM_SCM_INTERRUPTED`）；按 Linux
  `__scm_smc_do_quirk` / ScmDxeCompat `0x7244` 语义，把 `a0` 设为该正值重发，
  并把首次/上次返回的 `x6` 作为 token 传回（`ARM_SMCCC_QUIRK_QCOM_A6`）。
  重试时若丢失 `x6`，TZ 会返回 `a0=0xffffffffffffffff`（详见排错）；
- **metadata 页不可回收**：TZ 会对 metadata blob 开 XPU/内存保护。作者机
  在 `PAS_INIT` 失败后 `FreePages` 该页，后续 DXE 池复用该页触发数据中止
  （`EbsMarkerDxe` 红屏 `FAR` 落在 metadata 页内）；现改为
  `EfiReservedMemoryType` 分配且永不释放；
- **`\fw\gen80000_zap.mbn` 不能放错签名**：必须用本机原厂 vendor 的 ZAP，
  不能用 Erhai/OnePlus Pad 2 Pro 包的版本。

### 2.3 GPU0 可见性门控

- `Dsdt.asl` 不再包含 `GPU0`（只剩注释指向 `MojitoGpuInit`）；
- `MojitoGpuInit` 在 `AUTH_AND_RESET` 成功后才 `InstallDynamicGpuAcpi()`
  安装 `MojitoGpuSsdt.aml`（194 B，`GPU0` `_HID="HMRG0830"`，`_CRS` 与
  acpi202 完全一致）；
- 任一 PAS 步骤失败则不安装 SSDT，Windows 看不到 `ACPI\HMRG0830`（不会
  出现“节点在但 GPU 未认证”的半可用状态）。

### 2.4 Foundation 与 QCOM_SCM_PROTOCOL 说明

- Foundation 原生模块扩到 20 个：在原有 18 个基础上加入本机 `uefi_a` 的
  `ShmBridgeDxeLA`（GUID `41ebb6a6-…`）与 `ScmDxeCompat`（GUID `4b4973ee-…`），
  `tools/mojito_uefi_foundation_stage.py` / `tools/mojito_product_prepare.py`
  已同步；`NativeProbe.c` 增加每个原生模块的 Load/Start 结果记录与
  `ShmBridge` 协议门控；`ConfigurationMapLib.c` 补 `SmcInvokeConfig=0x20040100`；
- 作者机实测：`ShmBridgeDxeLA` 加载成功且协议存在；`ScmDxeCompat` 在
  `TZ_OS` 日志客户端注册阶段返回 `EFI_DEVICE_ERROR`（最小产品环境缺少
  其初始化前置），因此没有安装 `QCOM_SCM_PROTOCOL`；
- `MojitoGpuInit` 优先 `LocateProtocol(gQcomScmProtocolGuid)`，找不到时
  自动走**直连 SIP SMC**（上表的同一 ABI/同一结果检查）。acpi208 实测
  `Flags=0x3fe` 中 `RAW_SMC` 位为 1、`SCM_FOUND` 为 0，三次调用
  `a0/a1` 均为 0，Stage 10 成功。

## 3. 诊断

### 3.1 UEFI 变量 `MojitoGpuDiag`

GUID `{5B7E3C91-2D4A-4F18-9C63-1A8E4DF270B5}`，224 字节（`<IIIIII` 起：
Magic `'MJGP'`、Version=1、Stage、Flags、PasId=13、ScmRevision；
`FileBytes`、`MetadataBytes`、`EhdrBytes`、`HashBytes`、`MinAddr`、`MaxAddr`、
`MemSize`、`SegmentPaddr`、`SegmentMemSz`、`Status`、`ScmStatus[3]`、
`TzResult[3]`、`AcpiInstalled`、`ShmBridgeLoadResult`、`ScmLoadResult`、
`ShmBridgeAttempted`、`ScmAttempted`、`ShmBridgeProtocol`、`ScmProtocol`、
`RawSmcUsed`、`MetadataAddr`、`RawSmcA0[3]`）。acpi208 成功值：

```
Stage=10 Flags=0x3fe Status=0
FileBytes=12088 MetadataBytes=4044 EhdrBytes=0x94 HashBytes=0xf38
MinAddr=0x1000 MaxAddr=0x2000 MemSize=0x1000 SegmentPaddr=0x1000 SegmentMemSz=0x3b4
ScmStatus[0..2]=0 TzResult[0..2]=0 RawSmcA0[0..2]=0 RawSmcUsed=1 AcpiInstalled=1
MetadataAddr=0xd3211000
```

读取需要 `SeSystemEnvironmentPrivilege`（以 SYSTEM/admin 调
`GetFirmwareEnvironmentVariableW` 并先 `AdjustTokenPrivileges`；普通
`Get-FirmwareType` 无权）。作者机也尝试由 UEFI 写 `\fw\gpudiag.txt`，但
UEFI 下该 FAT 卷写路径未成功落盘；**以 UEFI 变量 + 开机画面摘要为准**。
开机画面摘要格式为 `st <Stage> fl <Flags> a0 <RawA0[0]> tz <TzResult[0]>
init <ScmStatus[0]> gpu <AcpiInstalled>`。

### 3.2 Windows 验证

- `PnP`: `ACPI\HMRG0830\0` Status=OK、Present=True、Problem=None；
  `qcom_gpu` / `qcom_smmu` / `mojito_bl` 均 Running；
- D3D11 硬件设备：`HRL=00000000 FL=0xB000`；`dxdiag` WDDM 3.1 / FL 11_0；
- 亮度：`mojito_bl` Status `PrimaryOk=1/SecondaryOk=1/Errors=0`，
  WMI 30% → `Code=702/Raw=351`，75% → `Code=2567/Raw=1283`。

## 4. 指纹（acpi208）

| 产物 | 大小 | sha256 |
|---|---:|---|
| `SILICIUM_UEFI.fd`（product FD） | 3,145,728 B | `f5f4623978754a3eb9e9e02ebadddfca81057c68460070e103a96fb695bb50ee` |
| 合体 BOOT target=1（seq=208） | 100,663,296 B | `f955c0c5566eb87b733d9bf5dd7d24b4b50dff723eeef36bd8349170ea0bb1a9` |
| 合体 BOOT 零请求页 | 100,663,296 B | `2134971fd97fd71b811149e26897147f420a262973f89eb85387b11d293a5ab6` |
| 原厂 `gen80000_zap.mbn`（本机 vendor 提取） | 12,088 B | `80eeed4d09cb1e22b6b1532da161e3b50079338ca2f28ee7fb01a6bf6a7bf8f0` |

- acpi208 写入 `boot_a` 前备份：作者机 `private/analysis/before_acpi208_boot_a.img`
  = acpi207 target1 `b9205f0140081c968cae92ca4ed71ff055cc629cb099e5c50188b6bc055b13d9`；
  EDL 写后回读哈希与 target1 一致；
- 历史 acpi202 指纹保留于 [`woa-acpi202-gpu-display.md`](woa-acpi202-gpu-display.md)：
  FD `25b248d5…`、target1 `e6ad880c…`（seq=202）、零请求页 `52dae671…`。

## 5. 复现步骤

1. 按 [`../README.md`](../README.md) 的干净构建链，叠加
   `repro/uefi/mojitoProductPkg/`（现为 acpi208 快照：`Dsdt.asl` 无 `GPU0`，
   含 `MojitoGpuInit.*`、`MojitoGpuSsdt.*`）并依序应用补丁，其中
   `woa-gpu-zap.patch` 排在 `woa-pcie-wcn.patch` 之后；
2. 从本机原厂固件 vendor 分区提取 `firmware/gen80000_zap.mbn`（作者机从
   076 固件包 `super_7.img` 的 `/firmware/gen80000_zap.mbn` 取得），校验
   sha256 `80eeed4d…`，放到 ESP 任意 FAT 卷的 `\fw\gen80000_zap.mbn`
   （本机为 `SUNUEFI_ESP` 的 `S:\fw\gen80000_zap.mbn`）；仓库不提供该二进制；
3. 构建 FD（`DeviceBuild.py build`）并组装合体 BOOT（`target=1, seq=208`），
   EDL 备份/写入/回读/复位；
4. Windows 侧按 [`repro/woa/gpu/README.md`](../../woa/gpu/README.md) 与
   [`repro/woa/backlight/README.md`](../../woa/backlight/README.md) 配置驱动和
   `mojito_bl`；读取 `MojitoGpuDiag` 确认 `Stage=10`、`AcpiInstalled=1`。

## 6. 排错

- **`Stage 5` / `INIT DEVICE ERROR` 且 `RawSmcA0[0]=0xffcfffbb`**：
  ZAP 签名不是本机的（例如放了 Erhai 的 `c67fa4d6…`）；换成原厂
  `80eeed4d…`；
- **`RawSmcA0[0]=0x1` 后重试返回 `0xffffffffffffffff`**：重试遗漏了
  首调返回的 `x6` token（`ARM_SMCCC_QUIRK_QCOM_A6`）；按 2.2 带回 x6；
- **`PAS_INIT` 失败后 DXE 红屏 `FAR` 在 metadata 页内**：metadata 页被 TZ
  XPU 保护后又被 `FreePages` 回收复用；必须用 `EfiReservedMemoryType`
  且不释放；
- **Windows 无 `ACPI\HMRG0830`**：先看 `MojitoGpuDiag` 的 Stage/Flags；
  ZAP 文件缺失、ELF 校验失败、PAS 失败或 `InstallDynamicGpuAcpi` 失败都会
  不暴露 `GPU0`；`Stage=10, ACPI_OK=1` 才应出现节点；
- **`Stage=1` 且 `ScmProtocol=0`**：`ScmDxeCompat` 未能安装
  `QCOM_SCM_PROTOCOL`，此时应看到 `RawSmcUsed=1` 且后续阶段正常；
  如果 Stage 仍停在 1，检查是否把直连 SMC 后备删掉了；
- **GPU 服务/驱动问题**、**亮度问题**：见
  [`repro/woa/gpu/README.md`](../../woa/gpu/README.md) 与
  [`repro/woa/backlight/README.md`](../../woa/backlight/README.md)。
