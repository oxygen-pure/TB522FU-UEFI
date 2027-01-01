# Windows Adreno 830 GPU（历史 137/144v14 栈；当前为 v3 栈）

> **2027-01-01 晚更新：当前部署的是 Erhai 源码 v3 KMD `26.12.31.6`**
>（`oem86.inf`，`qcom_gpu` 31.6 + 官方 v3 211 UMD/GL/Vulkan/D3D12 + 本机原厂
> `vpu35_4v.mbn`；原生 30/60/90/120/144 切档、触控/手写笔、D3D11/D3D12/Vulkan
> 与 H.264/HEVC 硬解播放均已在实机验证）。
> **新流程、脚本、哈希与已知限制一律以 [v3/README.md](v3/README.md) 为准；**
> 本文 §0–§5 保留为 137 闭源栈（144v14/idle-timer + `mojito_refresh` hook
> 驱动）的历史记录与回滚参考。v3 KMD 下不要使用旧 hook 驱动，改用
> `repro/woa/refresh/src/mojito_refresh_diag.c` 的状态/笔时序变体。

**状态：2026-12-21 更新（Windows 11 Pro 26200 实机验证）；2026-12-22
官方 26300 cleanroom（acpi221/acpi220）安装 144v14 后 `ACPI\HMRG0830\0`
OK、`qcom_gpu` Running、3840×2560@144、DWM 正常；2026-12-30
`mojito_refresh` 升级为 **native hook-only 修复版**（钩子同步 `qcom_gpu`
上下文 `ctx+0x924` 刷新率并写 MDSS 时序），`Mojito 控制中心`、Windows 原生
设置页及标准 `ChangeDisplaySettingsEx` 均可切换 30/60/90/120/144 Hz，重启后
hook 自动加载、DWM 稳定（修复细节见 `../refresh/README.md` §6）。**
acpi217 固件 + 下方 144v8
`qcom_gpu.sys` 补丁可把 Windows 固定到 **3840×2560@144**
（`Win32_VideoController` Current/Min/MaxRefreshRate=144，用户会话
`EnumDisplaySettings` 唯一模式 `3840x2560@144`，硬件 DSI/PLL/INTF
144.00 Hz）；未打补丁的原始驱动基线为 119/120 Hz。2026-12-31 之前作者机使用
3.4 节的 **144v14 五模式补丁**（历史 137 栈）：Windows 枚举出 30/60/90/120/144 五个
3840×2560 模式，切换由 [`../refresh/README.md`](../refresh/README.md)
（`mojito_refresh.sys` + `Mojito 控制中心` / 原生 `ChangeDisplaySettingsEx`）
完成；`mojito_refresh` 通过 `qcom_gpu` setter 钩子同步 qcom 上下文并写 MDSS
DSI/INTF/PLL 时序，OS 模式与硬件时序一致（原生 Settings 也已修复，见
`../refresh/README.md` §6）。acpi208
固件在 UEFI 侧按标准 PAS/PIL 流程认证加载本机原厂
`gen80000_zap.mbn`，成功后才动态安装 `GPU0`（`_HID="HMRG0830"`）SSDT；
Windows 11 Pro 26200 ARM64 绑定 Erhai 参考包 `qcom_gpu.sys`
（26.12.4.137）为显示/3D KMD：

- `ACPI\HMRG0830\0` Class=Display、Status=OK、Problem=None；
- `qcom_gpu` 服务 Running；未打 144v8 补丁时 `Win32_VideoController` 报告
  `Qualcomm Adreno 830 / 26.12.4.137 / Status OK /
  3840x2560 @ 119 Hz`，打补丁后为 144；
- `dxdiag`：WDDM 3.1、DDI 11、Feature Levels `11_0,10_1,10_0,9_3,9_2,9_1`、
  Display Memory 7586 MB / Dedicated 64 MB；
- PowerShell 调用 `D3D11CreateDevice(DriverType=HARDWARE)` 返回
  `S_OK`、FeatureLevel `0xB000`（11_0），创建硬件 3D 设备/上下文成功；
- acpi202 曾用静态 `GPU0` + 不预加载 ZAP；acpi208 已收口为标准 UEFI
  PAS/PIL：必须把**本机原厂** `gen80000_zap.mbn` 放到 ESP 的
  `\fw\gen80000_zap.mbn`，`GPU0` 只在 `AUTH_AND_RESET` 成功后出现。

> 未验证/边界：未运行游戏/3DMark 性能基准（2026-12-22 已完成 WebGL 极端压力
> 测试，见 §0）；30/60/90/120/144 已由
> 144v14 + native hook-only `mojito_refresh`（`Mojito 控制中心` 与 Windows 原生
> `ChangeDisplaySettingsEx` 两条路径）验证切换，2026-12-30 实机确认原生切换
> 120↔144 不再黑屏（见 `../refresh/README.md` §6）；
> 未专项复测 HDR/WCG、视频硬解（Iris）与续航/温度；本目录不包含
> `qcom_gpu.sys`、D3D/Vulkan UMD 或 GPU 固件二进制（来自
> Erhai/OnePlus Pad 2 Pro WOA 参考包，需自行取得合法副本）。

## 0. 26300 cleanroom 内存修复（2026-12-22，可选但推荐）

Erhai `.137` UMD/KMD 在 Windows 11 26300 上每个 D3D11 设备会预分配约
**216 MiB** 不可换页 GPU 内存（与上游 issue #2 一致）：`a830_umd_arm64.dll`
创建两个 `maxSets=8192`、约 124 万 descriptor 的 Vulkan descriptor pool
（2×0x4B80000 = 151 MiB），以及一个内部 slab 分配器为小块 buffer/image 各
申请 32 MiB 的 `VkDeviceMemory`（2×0x2000000 = 64 MiB）。全量 Windows 11
开机有十余个进程创建 D3D11 设备，叠加后开机 Commit 约 8.27 GB。

`patch_a830_umd_memory.py`（仅含偏移/指令，不含厂商二进制）把 descriptor
pool 缩为 **512 sets**（各 descriptor 数量按比例缩放，保持每 set 容量不变：
2×0x4B8000 = 9.4 MiB），并把 slab 分配器从 **32 MiB 改为 8 MiB**
（上限 8 MiB 的单次请求仍满足，后续按需申请新 slab）。空 `D3D11CreateDevice`
固定占用降到 **约 27 MiB**；cleanroom 26300 开机 Commit
**8.27 GB → 5.18 GB**（可用 6.4 → 9.2 GB，3840×2560@144）。DWM、Explorer、
Notepad 已实机验证。

**重负载压力测试（2026-12-22，TubaWinUi3 2.0.0 内置 WebView2「毒蘑菇测试」）**：
3200×1800（720p ×2.5）最高压设置连续运行，帧间截图确认动画正常。唯一 GPU
消耗进程为 WebView2 GPU 进程；原始 GPU Engine 3D 计数多帧峰值 **120–134%**
（任务管理器平滑显示 45–76%），GPU 温度 **82°C**，CPU 仅 2–13%；单帧耗时约
2.3–3.0 s（覆盖层取整显示 0 FPS，平均 1、最低 0）。期间系统内存
**7.0/14.7 GB（48%）**、可用约 **8.0 GB**、Commit 6.9–7.1 GB 稳定，非分页池
221 MB 稳定；DWM 单实例无重启，无 TDR/WHEA 事件；停止后 Commit 回落至
5.72 GB、可用 9.11 GB。结论：512-set descriptor pool + 8 MiB slab 足以承受该
重载，瓶颈在 GPU 执行而非内存容量；若遇到 descriptor 池不足仍可用
`--sets 1024/2048` 重新生成补丁。Windows 侧驱动未暴露 Adreno 频率/功耗读数，
无法直接确认是否满频；大型游戏/3DMark 基准仍未测试。

> **部署关键**：替换 DriverStore 的 `a830_umd_arm64.dll` 前必须确保文件
> ACL 允许 `BUILTIN\Users` 与 `ALL APPLICATION PACKAGES` 读取执行
> （例如 `icacls <dll> /grant *S-1-5-32-545:(RX) *S-1-15-2-1:(RX)`）。
> DWM 不在交互用户令牌下运行，若 ACL 只剩 SYSTEM/Administrators，DWM
> 无法加载 UMD，会黑屏（背光）并在 `dwmcore.dll` 异常 `0x889800b0`
> 循环崩溃。改 DLL 后还需重新生成并签名驱动包 catalog（本机测试签名可用
> `repro/woa/wcn/src/sign_windows_cat.py`）。

## 1. 前置：acpi208 固件 + 本机原厂 ZAP

`repro/uefi/mojitoProductPkg/AcpiTables/Dsdt.asl` 不再包含 `GPU0`；UEFI
`MojitoGpuInit.c` 在 PAS/PIL ZAP 认证成功后动态安装
`MojitoGpuSsdt.asl`（`GPU0`：`HMRG0830`、`_UID=0`、`_CCA=1`、`_S0W=3`、
`_STA=0x0F`；`_CRS` 为 `0x03D00000/0x000E0000` 与 7 个 GPU/GMU 中断 GSI
`0x14C`/`0x150`/`0x151`/`0x2C2`/`0x2C6`/`0x2C7`/`0x73`）。

ZAP 文件必须从**本机原厂 vendor 分区**取得（`/firmware/gen80000_zap.mbn`；
作者机从 076 固件包 `super_7.img` 提取），放到 ESP 任意 FAT 卷的
`\fw\gen80000_zap.mbn`。作者机原厂 ZAP 12,088 B / sha256
`80eeed4d09cb1e22b6b1532da161e3b50079338ca2f28ee7fb01a6bf6a7bf8f0`；
Erhai 包内的 `gen80000_zap.mbn`（`c67fa4d6…`）签名不属于本机，UEFI
`PAS_INIT_IMAGE` 会返回认证失败，不能使用。仓库不包含 ZAP 二进制。

构建/刷写与完整 ZAP 流程见 [`../../uefi/README.md`](../../uefi/README.md) 与
[`../../uefi/stages/woa-acpi208-gpu-zap.md`](../../uefi/stages/woa-acpi208-gpu-zap.md)；
acpi202 静态 `GPU0` 历史见 [`../../uefi/stages/woa-acpi202-gpu-display.md`](../../uefi/stages/woa-acpi202-gpu-display.md)。
acpi208 指纹：FD `f5f4623978754a3eb9e9e02ebadddfca81057c68460070e103a96fb695bb50ee`，
合体 BOOT target=1 `f955c0c5566eb87b733d9bf5dd7d24b4b50dff723eeef36bd8349170ea0bb1a9`，
零请求页 `2134971fd97fd71b811149e26897147f420a262973f89eb85387b11d293a5ab6`。

## 2. 驱动包（自备 23 文件 + 3 固件）

作者机参考文件（Erhai 包 `drivers/02_suite/pkg_gpu/`）：
`qcom_gpu.inf`（`1557c550…`）、`qcom_gpu.sys`
（220,808 B，`72112edd644c54b598708288a9593ac6775c8dbe1e71bf83c292569aa20f4892`）、
`qcom_gpu.cat`、`a830_umd*.dll`/`a830_encoder*/a830_decoder*/a830_gl*`、
`vulkan_freedreno*.dll`、`freedreno_icd*.json`、`msvcp140.dll`、
`vcruntime140.dll`、`gen80000_zap.mbn`、`vpu35_4v.mbn`（驱动包内的
`gen80000_zap.mbn` 仅随包/签名使用；UEFI 实际读取 ESP 上的本机原厂 ZAP，
见第 1 节）；固件目录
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

## 3. 固定 144 Hz（acpi217 + qcom_gpu 144v8）

### 3.1 原理

- `qcom_gpu.sys` 不写 DSI/DPU 时序；Windows 继承 UEFI（acpi217）留下的
  144 Hz 寄存器状态。但驱动自身有三处固定/取整 120 的逻辑，必须一起改：
  1. `DxgkDdiDescribeAllocation` / 模式枚举用 `ctx+0x924`（StartDevice
     初始化为 120）计算像素时钟；
  2. `0x140031858` 的 `.rdata` 刷新率表 `{120,90,72,60}`，在 mojito 上
     `0x140012434` 返回 false 只暴露表项 0（首选模式），所以表项 0 必须
     是 144；
  3. 刷新率 setter `0x140011dbc` 白名单只允许 60/72/90/120，且显示状态
     未就绪时的兜底分支仅对 120 返回成功；**必须把该兜底分支的
     `csel w24,wzr,w8,eq` 改为 `mov w24,wzr`**，否则表项 0 改成 144 后
     Windows 会在开机提交模式时失败并卡在 Lenovo 徽标转圈。
- 像素时钟按 10kHz 取整时 144Hz 实际为 143.999Hz（Win32 报 143）；同时
  NOP 掉两处 `/10000*10000` 取整后，像素时钟为精确
  `1,456,358,400 / 10,113,600 = 144.0000 Hz`，Win32/会话均报 144。
- 补丁脚本 [`patch_qcom_gpu_144.py`](patch_qcom_gpu_144.py) 只含偏移与
  指令字，不含任何厂商二进制；对作者机 Erhai 26.12.4.137 原始
  `qcom_gpu.sys`（220,808 B，sha256
  `72112edd644c54b598708288a9593ac6775c8dbe1e71bf83c292569aa20f4892`）
  输出 220,808 B 未签名文件，sha256
  `668e787f71f7af3376d2679d086a97f230bb1f5ac366ce60c8084b193ad2495d`；
  作者机签名后 220,688 B，sha256
  `f289fbf417156072bee1a703c064864cc548d42ad9d0ee3e3a420a5bd4442514`。

```bash
python3 repro/woa/gpu/patch_qcom_gpu_144.py qcom_gpu.sys -o qcom_gpu_144_unsigned.sys
# 用你自己的测试证书签名（作者机用 osslsigncode sign -certs ... -key ... -h sha256）
```

### 3.2 安装（就地替换原有 DriverStore 文件）

`pnputil /add-driver` 新建包在作者机报 `CM_PROB_FAILED_ADD /
0xC0000182`（即使未改 sys 只 bump 版本），所以沿用已验证的**就地替换**：
把签好名的 `qcom_gpu_144.sys` 上传到
`C:\Windows\Temp\qcom_gpu144.sys`，写入注册表
`HKLM\SYSTEM\CurrentControlSet\Control\Session Manager\PendingFileRenameOperations`
（REG_MULTI_SZ，两行**完整路径**，不要用 PowerShell 拼接路径）：

```
\??\C:\Windows\Temp\qcom_gpu144.sys
!\??\C:\Windows\System32\DriverStore\FileRepository\qcom_gpu.inf_arm64_908dc0619f860d86\qcom_gpu.sys
```

刷新 `SYSTEM` hive 后**正常重启两次**：第一次开机由 Session Manager 完成
文件替换（此时加载的仍是旧镜像），第二次开机才加载新 `qcom_gpu.sys`
（`oem8.inf` 版本号仍显示 26.12.4.137）。第一次重启用
`PendingFileRenameOperations` 写入后必须确认替换前该值不存在，且路径是
字面量完整路径。

### 3.3 验证与注意

- 在活动会话（session 1）里跑 `EnumDisplaySettings`（SYSTEM token+
  `SetTokenInformation(TokenSessionId=1)` 启动的 PowerShell）；session 0
  只会看到 1024×768 默认显示。期望唯一模式
  `3840x2560@144 bpp=32`、当前模式 144。`Win32_VideoController` 在
  session 0 也应报 `CurrentRefreshRate=144`。
- `HKLM\SYSTEM\CurrentControlSet\Control\GraphicsDrivers\Configuration\BOE...`
  可能仍保留旧的 1213630000/10113600（120）值，即使会话/硬件已是 144；
  不要拿它当验证依据，也不要直接改注册表强行改模式（会话会覆盖）。
- 亮度细节：不要用 `\Device\ErhaiBacklight` IOCTL `0x222004` 直接设置
  背光来“调亮”——它会绕过 `qcom_gpu`/Windows 的亮度缓存，导致滑块位置
  与实际亮度不同步（作者机看到滑块约 25% 而实际约 75%）。应通过 Windows
  亮度接口设置（已实测）：
  ```powershell
  $m=Get-CimInstance -Namespace root/WMI -ClassName WmiMonitorBrightnessMethods
  Invoke-CimMethod -InputObject $m -MethodName WmiSetBrightness -Arguments @{Timeout=0; Brightness=75}
  Get-CimInstance -Namespace root/WMI -ClassName WmiMonitorBrightness  # CurrentBrightness=75
  ```
  `mojito_bl` 的 `Status\Code` 会同步变化（75 → 2567）；如果已经用原始
  IOCTL 设过背光，调用一次上面的 `WmiSetBrightness` 即可让滑块与硬件同步。
- 回退：把原始 220,808 B `qcom_gpu.sys`（sha256 `72112edd…`）按同样
  pending-rename 流程换回，重启两次；驱动测试不要改 UEFI/BOOT 分区。
- 固定 144 只需把表项 0 设为 144 并保留 120/90/72 其余项不参与当前
  单模式枚举；不要只 NOP `0x140012434` 的三处分支（作者机实测会让
  Windows 枚举到 0 个模式）。需要多模式时使用 3.4 节的完整 v14 脚本。

### 3.4 五模式（144v14：30/60/90/120/144）与独立刷新率工具

[`patch_qcom_gpu_multimode.py`](patch_qcom_gpu_multimode.py) 在 144v8
基础上增加：

- 模式表改为 `[144, 120, 90, 60, 30]`（`.rdata 0x31858` 四项 +
  `.text` 尾部 cave 里的 30 Hz 表项），模式计数 4→5；
- setter 允许范围 30..156 Hz，并补齐 30 Hz 的校验/提交 helper
  （`.text` 尾部 cave RVA `0x300c4`，`.text` VirtualSize 扩到 `0x2f200`）；
- 模式枚举保护函数 `0x12434` 改为 `mov w0,#1; ret`，让五个模式都暴露；
- 保留 v8 的精确 144.0000 Hz 像素时钟与 setter 兜底放行修补。

```bash
python3 repro/woa/gpu/patch_qcom_gpu_multimode.py qcom_gpu.sys \
  -o qcom_gpu_144v14_unsigned.sys
# 输入 220,808 B sha256 72112edd…；输出 220,808 B sha256
# 7e43a24b94bb4b3b7c8bd6dbb070ea6eff4615475fee0a7c5b778a30d263c8bd
# 作者机签名后 220,696 B sha256
# ce0a6c087472efa42717cbf111947e10efb04dcb8e44df5f594626efca32e19e
```

签名与就地替换流程同 3.2 节。验证：用户会话
`EnumDisplaySettings` 应列出 `3840x2560@30/60/90/120/144`，当前模式
144；`Win32_VideoController` 当前 144。2026-12-30 起
**原生 Windows 设置切换已修复**（见 `../refresh/README.md` §6）：配套
`mojito_refresh.sys` 为 native hook-only 版，通过校验 v14 特征字（`0x11dbc`
`0xd10243ff`、`0x11dc4` `0x51007828`、`0x11dcc` `0x7101f91f`、`0x2a0d8`
`0x97ff9f39`）在 setter 调用点安装钩子，调用原 setter 后同步 `ctx+0x924`
并写 MDSS 时序；qcom_gpu 本体仍不修改。

### 3.5 空闲 timer resolution 修复（2026-12-29）

`qcom_gpu.sys` 在 `StartDevice` 的正常/错误两条路径都会调用
`ExSetTimerResolution(5000, TRUE)`（5000 × 100ns = **0.5 ms**），只在
cleanup 里根据保存的返回值非零时释放。结果是只要 GPU 驱动在运行，系统
长期保持 0.5 ms timer（`powercfg /energy` 也点名该请求），空闲功耗偏高。

[`patch_qcom_gpu_idle_timer.py`](patch_qcom_gpu_idle_timer.py) 把两处
`blr x8`（原始文件偏移 `0x2578c`、`0x25874`；RVA `0x2638c`、`0x26474`）
替换为 `mov w0, wzr`（`0x2a1f03e0`），使随后的
`str w0, [x19, #2292]` 保存 0：不再请求高精度 timer，cleanup 的释放分支
也会跳过。其他指令和 PE 数据不变。

```bash
python3 repro/woa/gpu/patch_qcom_gpu_multimode.py qcom_gpu.sys \
  -o qcom_gpu_144v14_unsigned.sys
python3 repro/woa/gpu/patch_qcom_gpu_idle_timer.py \
  qcom_gpu_144v14_unsigned.sys -o qcom_gpu_144v14_idle_unsigned.sys
# 输入 144v14 unsigned sha256 7e43a24b…；输出 220,808 B unsigned sha256
# e24e50c93dd6b581c5ef5bc44885c392e55d31935ffac52e6db1400c07b78ea3
# 作者机签名体 220,688 B sha256
# 6e84210484cc9fe632d5744b5220bf46a32b7b54958e2ccaf3e5bdf6bef6d82f
# （签名时间会使签名后哈希变化；以 unsigned 哈希和补丁后指令为准）
```

`stage_external.sh` 已按 `multimode → idle_timer → 签名` 顺序自动应用。
设备 2026-12-29（Plan B/acpi221/26300）验证：`NtQueryTimerResolution`
从 `Current=5000` 变为 `Current=156250`（15.625 ms 默认）；`qcom_gpu`
Running、`ACPI\HMRG0830\0` OK、`dwm`/`explorer` Responding、
`Win32_VideoController` `3840x2560@144`、WLAN `Up 2.4 Gbps`，启动后
`Application Error` 中 `dwm.exe` 事件 0。回退：设备备份在
`C:\ProgramData\MojitoDiag\backup\qcom_gpu_144v14_cur.sys`（旧版
220,688 B sha256 `e8179598…`），按 3.2 节 pending-rename 流程换回并重启
两次。注意写入 `PendingFileRenameOperations` 时必须是两条独立的
REG_MULTI_SZ 字符串（显式变量逐条加入，避免 PowerShell 数组+拼接优先级
把两条合成一条）；无需改 UEFI/BOOT。实际拔电续航和 TWT 仍未测。

## 4. 验证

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

## 5. 排错

- `CM_PROB_FAILED_INSTALL`（Problem 28）或 Windows 无 `ACPI\HMRG0830\0`：
  先确认 acpi208+ 固件下 UEFI 变量 `MojitoGpuDiag` 为 `Stage=10`、
  `AcpiInstalled=1`（ZAP 必须在 ESP `\fw\gen80000_zap.mbn` 且为本机原厂
  签名版）；INF 没有匹配或目录缺文件时也会出现。
- `pnputil` 报 `E000024B`/`-536870325`：按 2.1 重新生成并签名 catalog；
  确认 `Set-Date` 已到当前 2026 年（Windows RTC 每次开机可能回到 2024）。
- 设备启动失败/黑屏：确认 `qcom_gpu.sys` 是 220,808 B 稳定版 137；
  Erhai 实验版 138 在作者机记录过黑屏；确认 `qcom_smmu`（`oem6.inf`）已运行。
- 亮度不可调：安装/启动 `mojito_bl` 后重启 GPU 设备或 Windows；查看
  `Services\mojito_bl\Status`（见 backlight README）。
- 不要同时安装 haotian 的 `haotiangpu`（其 INF 绑定其他 HID 且当前为
  WIP/软件光栅化），除非做单独实验。
