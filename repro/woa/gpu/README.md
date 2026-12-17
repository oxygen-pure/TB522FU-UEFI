# Windows Adreno 830 GPU（acpi202 + qcom_gpu.sys）

**状态：2026-12-17 上午实机验证。** acpi202 固件在 DSDT 增加 `GPU0`
（`_HID="HMRG0830"`）后，Windows 11 Pro 26200 ARM64 绑定 Erhai 参考包
`qcom_gpu.sys`（26.12.4.137）为显示/3D KMD：

- `ACPI\HMRG0830\0` Class=Display、Status=OK、Problem=None；
- `qcom_gpu` 服务 Running；`Win32_VideoController` 报告
  `Qualcomm Adreno 830 / 26.12.4.137 / Status OK /
  3840x2560 @ 119 Hz`；
- `dxdiag`：WDDM 3.1、DDI 11、Feature Levels `11_0,10_1,10_0,9_3,9_2,9_1`、
  Display Memory 7586 MB / Dedicated 64 MB；
- PowerShell 调用 `D3D11CreateDevice(DriverType=HARDWARE)` 返回
  `S_OK`、FeatureLevel `0xB000`（11_0），创建硬件 3D 设备/上下文成功；
- 作者机实测**无需** UEFI 预加载 `gen80000_zap.mbn`/PIL，仅静态 `_STA`
  暴露 GPU0 即可启动（但不同驱动/固件版本可能不同，保留 ZAP 作为后续
  排查方向）。

> 未验证/边界：未运行游戏/3DMark 性能基准，未专项测 144 Hz、HDR/WCG、
> 视频硬解（Iris）与续航/温度；本目录不包含 `qcom_gpu.sys`、D3D/Vulkan
> UMD 或 GPU 固件二进制（来自 Erhai/OnePlus Pad 2 Pro WOA 参考包，需
> 自行取得合法副本）。

## 1. 前置：acpi202 固件

`repro/uefi/mojitoProductPkg/AcpiTables/Dsdt.asl` 的 `GPU0` 节点已包含在
acpi202 快照中：`HMRG0830`、`_UID=0`、`_CCA=1`、`_S0W=3`、`_STA` 返回
`0x0F`；`_CRS` 为 `0x03D00000/0x000E0000`（GPU+GPUCC+GPU SMMU）与 7 个
GPU/GMU 中断（GSI `0x14C`/`0x150`/`0x151`/`0x2C2`/`0x2C6`/`0x2C7`/`0x73`）。
构建/刷写见 [`../../uefi/README.md`](../../uefi/README.md) 与
[`../../uefi/stages/woa-acpi202-gpu-display.md`](../../uefi/stages/woa-acpi202-gpu-display.md)。
acpi202 指纹：FD `25b248d53c3d9aa86581c3c88b6bd0bcf086bad2332379fa0031744cc905bfba`，
合体 BOOT target=1 `e6ad880c7c536c1efd002819aa25aaa8d6bbf4a3d54ad1ef3744a9c32a3ae420`，
零请求页 `52dae6710f35d7fb8b088c2c0eefcf4acc0ac03aa7329915f69f68eeeb179f12`。

## 2. 驱动包（自备 23 文件 + 3 固件）

作者机参考文件（Erhai 包 `drivers/02_suite/pkg_gpu/`）：
`qcom_gpu.inf`（`1557c550…`）、`qcom_gpu.sys`
（220,808 B，`72112edd644c54b598708288a9593ac6775c8dbe1e71bf83c292569aa20f4892`）、
`qcom_gpu.cat`、`a830_umd*.dll`/`a830_encoder*/a830_decoder*/a830_gl*`、
`vulkan_freedreno*.dll`、`freedreno_icd*.json`、`msvcp140.dll`、
`vcruntime140.dll`、`gen80000_zap.mbn`、`vpu35_4v.mbn`；固件目录
`firmware/qcom-gpu/`：
`gen80000_gmu.bin`（`1ad8175e…`）、`gen80000_sqe.fw`（`9c8f009b…`）、
`gen80000_aqe.fw`（`f04cb97e…`）。这些二进制不随仓库分发。

### 2.1 重新生成并签名 catalog（必要）

作者机实测原始 `qcom_gpu.cat` 在 Windows 11 26200 上报
`0xE000024B`（`The hash for the file is not present in the specified
catalog file`），`pnputil` 返回 `-536870325`。处理与 `qcom_wlan` 相同：
在 Windows 上用 `New-FileCatalog -CatalogVersion 2.0` 重建未签名 catalog，
再用本地测试证书经 `sign_windows_cat.py` 重签：

```powershell
New-FileCatalog -Path C:\Windows\Temp\gpu202\pkg_gpu `
  -CatalogFilePath C:\Windows\Temp\gpu202\qcom_gpu_unsigned.cat `
  -CatalogVersion 2.0
```

```bash
python3 repro/woa/wcn/src/sign_windows_cat.py \
  qcom_gpu_unsigned.cat qcom_gpu.cat /path/mjt.crt /path/mjt.key
# 覆盖包内 qcom_gpu.cat 后上传
```

作者机重签后 `qcom_gpu.cat` 9,605 B，
sha256 `04d94d67a39e55bc5bbed82e2ca61cd8422fd57b6aed69d34f4e2b32a442b9a2`
（签名时间不同哈希会变）。

### 2.2 部署与安装

1. 将驱动包放到 `C:\Windows\Temp\gpu202\pkg_gpu\`，GPU 固件复制到
   `C:\Windows\System32\drivers\qcom-gpu\`：
   `gen80000_gmu.bin`、`gen80000_sqe.fw`、`gen80000_aqe.fw`；
2. 确认测试签名/本地测试证书已就绪（`mjt.crt` 入 Root/TrustedPublisher；
   若沿用 Erhai 原始签名的 `qcom_gpu.sys`，按 `repro/woa/wcn/README.md`
   同样导入 `erhai_driver_codesign.cer` 与 `erhai_test.cer`），且 Windows
   时钟在 2026-12-17 或更晚（`Set-Date -Date ([datetime]'2026-12-17 08:15:00')`）；
3. `pnputil /add-driver C:\Windows\Temp\gpu202\pkg_gpu\qcom_gpu.inf /install`
   → 作者机发布为 `oem8.inf`，绑定 `ACPI\HMRG0830\0`；
4. 亮度需要 `repro/woa/backlight/` 的 `mojito_bl.sys`（`\Device\ErhaiBacklight`），
   见其 README；把服务设为 `start= system` 可开机自动加载。

## 3. 验证

```powershell
Get-PnpDevice | Where-Object { $_.InstanceId -match 'HMRG0830' } |
  Select Status,Class,FriendlyName,InstanceId,Problem
Get-Service qcom_gpu
Get-CimInstance Win32_VideoController |
  Select Name,DriverVersion,Status,CurrentHorizontalResolution,CurrentVerticalResolution,CurrentRefreshRate
dxdiag /whql:off /t C:\Windows\Temp\dxdiag_gpu.txt
```

D3D11 硬件设备自检（PowerShell P/Invoke `d3d11.dll` 的
`D3D11CreateDevice`，`DriverType=1` HARDWARE，SDKVersion=7）应返回
`HRL=00000000` 且 `FeatureLevel=0xB000`。作者机同时确认 GPU 服务
telemetry 写入 `HKLM\SYSTEM\CurrentControlSet\Services\qcom_gpu`
（`ErhaiDpuDiag`/`ErhaiDpuRuntime`/`ErhaiGpuPerfStats`/`ErhaiGpuIrqDiag`）。

## 4. 排错

- `CM_PROB_FAILED_INSTALL`（Problem 28）：先确认 acpi202+ 固件下存在
  `ACPI\HMRG0830\0`；INF 没有匹配或目录缺文件时会出现。
- `pnputil` 报 `E000024B`/`-536870325`：按 2.1 重新生成并签名 catalog；
  确认 `Set-Date` 已到当前 2026 年（Windows RTC 每次开机可能回到 2024）。
- 设备启动失败/黑屏：确认 `qcom_gpu.sys` 是 220,808 B 稳定版 137；
  Erhai 实验版 138 在作者机记录过黑屏；确认 `qcom_smmu`（`oem6.inf`）已运行。
- 亮度不可调：安装/启动 `mojito_bl` 后重启 GPU 设备或 Windows；查看
  `Services\mojito_bl\Status`（见 backlight README）。
- 不要同时安装 haotian 的 `haotiangpu`（其 INF 绑定其他 HID 且当前为
  WIP/软件光栅化），除非做单独实验。
