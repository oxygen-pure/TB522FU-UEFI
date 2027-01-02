# Windows Adreno 830 v3 GPU 栈（Erhai 源码 KMD + v3 UMD）

**状态：2027-01-02 攻坚 4 后在 `oem97.inf`（`27.1.2.8`）实机部署：
KMD 内 `mojito_zap.c` 完成 GPU ZAP PAS/PIL 认证（`ErhaiGpuZapDiag` Stage=7
Status=0 Retries=1，绑核 SMC + 清零 metadata + `GpuPower(TRUE)` 后调用），
UEFI 不再预初始化 GPU ZAP / 144 Hz 时序（acpi230 静态 `GPU0`）；
3840×2560@30/60/90/120/144 原生切换、触控/手写笔、DWM 0 崩溃、
D3D11/D3D12/Vulkan、H.264/HEVC 硬件解码/播放均验证通过；S0ix 506/507
唤醒后 ZAP/144/驱动保持正常。** 旧 `26.12.31.6`/`oem86.inf` 保留回滚。
上一代 137 闭源栈（`repro/woa/gpu/README.md`）保留为历史/回滚路径；旧的
`mojito_refresh` hook 驱动与 v3 KMD 不兼容，v3 必须改用
`repro/woa/refresh/src/mojito_refresh_diag.c` 构建的状态/笔时序变体。

> 本目录不包含任何厂商二进制、UMD、固件、证书或上游源码全文。Erhai 上游
> 仓库**没有显式许可证文件**（`NOTICE.md` 声明 GPU KMD/D3D11 UMD 版权归项目
> 作者）；请自行取得合法副本，本仓库只提供本项目的补丁、构建/安装/验证脚本与
> 已知哈希。详见 [THIRD_PARTY.md](../../../../THIRD_PARTY.md)。

## 0. 结果摘要（作者机，2027-01-02 HT4；显示/性能数据沿用 2026-12-31 验证）

| 项目 | 结果 |
| --- | --- |
| PnP / 驱动 | `ACPI\HMRG0830\0` OK / `CM_PROB_NONE`；`oem97.inf`；`qcom_gpu` `27.1.2.8`；`qcom_gpu` Running |
| GPU ZAP | KMD `mojito_zap.c` 读取本机原厂 `gen80000_zap.mbn`（PAS ID 13，`0x9B09A000/0x2000`），`GpuMultimediaPower(TRUE)` + `GpuPower(TRUE)` 后、`GpuStart` 前认证；`ErhaiGpuZapDiag` Stage=7 Status=0 Retries=1 Cpu=7、`ErhaiGpuStartDiag` stage=10/status=0 |
| 显示 | `Win32_VideoController` `3840×2560@144 OK`（UEFI acpi230 起不再预写 144；KMD `DpuInitialize`/`A830DpuSetRefresh` 拥有时序；原生五档 30/60/90/120/144 实测，重启/S0ix 后持久化 144） |
| DWM | 稳定运行，启动后 Application Error 1000 中 `dwm.exe` 计数 0；内存平稳（空载 commit ≈5.3 GB；重负载退出后回落） |
| 触控/手写笔 | `mojito_touch 1.3.29.0`；`Phase=touch-parsed`、`FrameBad=0`、手写笔 `PenFrames=50`、`PenArm=68/68`、`PenScan=256`（磁吸唤醒需多放回几次，已知特性） |
| 背光 | `mojito_bl Raw=509`、亮度 40 未改 |
| D3D11 | `gpubench` 1920×1080 256-loop 同步基准：27.41 ms/帧（≈36.47 fps），与旧 137 栈 27.55 ms（≈36.29 fps）持平 |
| D3D12 | `D3D12CreateDevice(12_0) hr=0`；CreateCommandQueue/Allocator/List 成功，设备可 Release |
| Vulkan | `vulkan-1.dll` 加载、`vkCreateInstance rc=0`、`vkEnumeratePhysicalDevices` 枚举到 1 个设备（Adreno 830） |
| 视频硬解/播放 | **2027-01-01 修复并实机验证**：本地 H.264/AAC 与 HEVC/AAC MP4 在 Windows 媒体播放器画面正常；Edge 新配置（硬件加速默认开）播放本地 H.264 正常；UMD diag `Iris HW Frame #… OK`（1280×720 约 3.0 ms/帧，60 帧）；根因与修复见 §1.2 |
| FurMark 2.11.0.4 | 1920×1080：OpenGL 4.6（Zink/Mesa 26.2.4）31 fps（avg 30，36.4 ms）；**Vulkan 原生 34 fps（avg 35，min 34，max 38，27.55 ms）**；满载 1.1 GHz→热降频 900–1050 MHz，温度 106–121°C |
| 毒蘑菇（WebGL/ANGLE） | 轻松 640×360 → 62 fps；中等 1280×720 → 9 fps；变态 3206×1800 → 0 fps（约 0.44 fps，平均 1）；GPU 99–100% 满载，温度峰值 ~93°C（中等档） |
| 已知限制 | 见 §6；真实游戏/3DMark 尚未测 |

## 1. 组成与外部输入

| 输入/产物 | 说明 |
| --- | --- |
| Erhai 源码 | [zlj857857-alt/onepluspad-2pro-woa](https://github.com/zlj857857-alt/onepluspad-2pro-woa)，pinned `df4d7bdc4a3339d51d9ea1c2545072a237a6e282`（2026-12-30）；本仓库补丁 `mojito_v3_kmd.patch`（7 个 `kernel_km_erhai_gpu` 源文件：`adapter.h`/`adapter-info.c`/`display.c`/`display-power.c`/`dpu.c`/`miniport.c`/`iris.c` + HT4 新增 `mojito_zap.c`） |
| 官方 v3 驱动包 | release `v3-drivers-20261226` 的 `Erhai-WoA-Drivers-Standard-1226-1942.zip`（33,773,107 B，sha256 `fc85b90c9026b5240cfd953a800f5dec606b0e31e0d0790a349d9447da41fcb4`）；提供 v3 211 UMD/GL/Vulkan/D3D12/编解码 DLL 与固件；**不含**源码。注意其 `vpu35_4v.mbn` 是 Erhai 设备签名版，不能用于 mojito；包内 `gen80000_zap.mbn` 也是 Erhai 签名版（`c67fa4d6…`），必须替换为本机原厂 `gen80000_zap.mbn`（`80eeed4d…`，见 §2/cleanroom） |
| 视频固件 | 必须用**本机原厂** `vpu35_4v.mbn`（076 `super_7.img` `/firmware/vpu35_4v.mbn`，2,409,160 B，sha256 `582022268e8e65498c2ebefef49a63fed76b88f55556c52769dd0609d1ed95d7`；本地提取路径 `private/linux/iris-overlay/vpu35_p4.mbn`）；Erhai 包内签名版 `29e07ac6…` 会被 mojito TZ 拒绝（`PAS_INIT_IMAGE` 返回 `0xFFCFFFBB`） |
| 版本说明 | v3 包内 UMD/GL/Vulkan/D3D12 为 `26.12.26.211`；本仓库重建的 KMD 当前为 `27.1.2.8`（2027-01-02 HT4，上游源码 214 语义 + mojito 补丁 + `mojito_zap.c`），旧 `26.12.31.6` 保留回滚。混用实测稳定；见 §6 |
| 工具链 | WDK/SDK（`SDK_PKG`，`repro/woa/touch-winpe/src/setup_sdk.sh`），`clang-19`/`lld-link`/`llvm-rc`（默认 `YARP_ROOT/twrp/prebuilts/clang/host/linux-x86/clang-r530567/bin`），`osslsigncode`，测试证书 `CERT`/`KEY`，`python3` |
| 设备 | ARM64 Windows 测试签名模式，`ACPI\HMRG0830\0`；固件 `gen80000_{aqe.fw,gmu.bin,sqe.fw}`（来自设备 stock/官方包）+ 本机原厂 `gen80000_zap.mbn`（`\SystemRoot\System32\drivers\gen80000_zap.mbn` 或 `drivers\qcom-gpu\`）+ 本机原厂 `vpu35_4v.mbn` |
| 不随仓库分发 | Erhai 源码、官方 v3 包、固件、证书私钥、`private/` 下的构建产物 |

### 1.1 mojito KMD 补丁要点

- `A830RefreshRates[5] = {144,120,90,60,30}`（Erhai 原为 `{120,144,90,60}`），
  `A830IsMojitoPanel()` 以 3840×2560 识别本机面板；
- `A830SignalAtRate()` 像素时钟不再按 10 kHz 取整：
  `PixelRate = (Width+80)*(Height+20)*hz` → `VSyncFreq = 144.0000`（否则 Win32 报 143）；
- `A830DisplayStart` 默认 144；`display.c` 回退显示信息 3840×2560；
- `display-power.c` / `miniport.c` 去掉两处 `ExSetTimerResolution(5000, TRUE)`
  （`TimerResActual=0`，避免 0.5 ms 系统 timer 请求）；
- `dpu.c` 增加 DSI0/DSI1 合并映射、Mojito 五档时序表 `MojitoTimings`、
  `MojitoApplyTiming()`（PLL 重调 + INTF 关断/重编程/恢复）及
  `A830DpuSetRefresh()` 的 mojito 原生分支（`A830DpuCanRefresh` 对 mojito 放行）；
  **HT4 起** `A830DpuInitialize()` 在 DPU 启动成功后调用
  `MojitoApplyTiming(d, A830RefreshRate(a))`，UEFI 不再预写 144 Hz；
- **HT4 GPU ZAP（`27.1.2.8`）**：新增 `kernel_km_erhai_gpu/mojito_zap.c`：
  读取 `\SystemRoot\System32\drivers\gen80000_zap.mbn`（回退
  `drivers\qcom-gpu\gen80000_zap.mbn`），校验 ELF32 Qualcomm MDT（148 B ELF +
  3896 B hash），分配非缓存 metadata 页并**整页清零**，GPU PAS ID 13 依次
  `PAS_INIT_IMAGE(0x82) → PAS_MEM_SETUP(0x03) →` 逐段复制到
  `0x9B09A000/0x2000 → PAS_AUTH_AND_RESET(0x01)`；SMC 带 `0x40000000`
  STD_CALL，结果写 `ErhaiGpuZapDiag`（144 B，Stage/Status/SmcA0/TzResult/
  SmcStatus/Retries/Cpu/LastToken）。`build_v3_kmd.sh` 新增无 x18 副作用的
  裸汇编 helper `MojitoZapSmc`；`miniport.c` 在 `GpuMultimediaPower(TRUE)` +
  `GpuPower(TRUE)` 之后、`GpuStart` 之前调用，失败不启动 GPU。
  关键实机约束：TZ 返回 `a0=1`（`QCOM_SCM_INTERRUPTED`）时必须在
  `KeSetSystemAffinityThreadEx(1ULL<<cpu)` 绑核下重试（否则重试数从 1 暴涨到
  10 万+并失败）；ZAP 认证必须在 `GpuPower(TRUE)` 之后，否则
  `PAS_INIT_IMAGE` 返回错误；metadata 必须清零；使用不触碰 x18 的 SMC helper。
- `iris.c`：`Smc()` 将 Iris SMC function ID 的第 31 位清掉，改用 ARM SMCCC
  **STD_CALL**（例如 `0xc2000201` → `0x42000201`）。mojito 的 TZ 对 Iris PIL
  `FAST_CALL` 返回 `x0=-1`（表现为 `STATUS_NOT_SUPPORTED`）；改用与 UEFI
  `MojitoGpuInit`/Linux `qcom_scm` 一致的 STD_CALL 后才会进入真正的
  `PAS_INIT_IMAGE` 认证；
- 构建脚本同时对 `qcom_gpu.rc` 注入 INF 的 `DriverVer`；`/Brepro` 使 unsigned
  可复现（不同机器/临时目录两次构建一致）。

### 1.2 视频硬解绿屏根因与修复（2027-01-01）

现象：本地 H.264/AAC 与 HEVC/AAC MP4 在 Windows 媒体播放器中画面整块纯绿，
Edge 开硬件加速播放同样绿屏；关闭 Edge 硬件加速（软件路径）则正常。

定位链（诊断 KMD `IrisTrace` + UMD `A830_UMD_DIAG_FILE`）：

1. `mfvp` 探针显示：`ID3D11VideoDevice`/`VideoProcessorBlt` 正常，Media
   Foundation 软件解码正常；但带 D3D manager 的 DXVA 路径输出 Y=U=V=0
   （NV12 全零，转 RGB 即纯绿）。
2. 播放器加载 `msmpeg2vdec.dll` + `a830_umd_arm64.dll`；UMD diag 显示
   `Iris DECODE_OPEN … hr=0xD00000BB`（`STATUS_NOT_SUPPORTED`），逐帧
   `End frame fail` / `soft_error`。
3. KMD `IrisTrace`：`Smc(0xc2000201, 0x82, 9, meta)` 返回 `R0=-1`
   （FAST_CALL 被拒绝/无法执行）；把 Iris SMC 改成 STD_CALL 后，
   `PAS_INIT_IMAGE` 返回 `0xFFCFFFBB`（与 GPU ZAP 用错签名相同的 TZ 认证失败）。
4. 原因是驱动包里带了 Erhai 签名的 `vpu35_4v.mbn`（`29e07ac6…`）；mojito 的
   TZ 只认证本机 vendor 签名版 `vpu35_4v.mbn`（`58202226…`，与 Linux Iris
   从 stock `super_7.img` 提取的文件一致）。
5. 两项同时修正（STD_CALL + stock `vpu35_4v.mbn`）后：`PAS_INIT_IMAGE` /
   `PAS_MEM_SETUP` / `PAS_AUTH_AND_RESET` / `0xc2000c08` 全部成功，
   `FirmwareReady=1`；UMD 连续 60 帧 `Iris HW Frame … OK`（1280×720 约
   3.0 ms/帧）；媒体播放器 H.264/HEVC 与 Edge 硬件加速播放画面均正常。
   `build_v3_kmd.sh` 现要求 `--vpu-fw`/默认 stock 固件并在误用 Erhai 签名
   文件时直接拒绝构建。

## 2. 构建（主机 Linux）

```bash
# 1) 准备工具链/证书（或提供自己的 CERT/KEY/OSSLSIGNCODE）
export SDK_PKG=$YARP_ROOT/private/woa/sdk/pkg
export CERT=$YARP_ROOT/private/woa/cert/mjt.crt
export KEY=$YARP_ROOT/private/woa/cert/mjt.key

# 2) 获取 pinned Erhai 源码与官方 v3 包（不随仓库分发）
#    git clone https://github.com/zlj857857-alt/onepluspad-2pro-woa /path/erhai-woa
#    git -C /path/erhai-woa checkout df4d7bdc4a3339d51d9ea1c2545072a237a6e282
#    sha256sum Erhai-WoA-Drivers-Standard-1226-1942.zip  # 期望 fc85b90c...

# 3) 准备本机原厂 vpu35_4v.mbn（从自己设备 stock 076 super_7.img 提取：
#    /firmware/vpu35_4v.mbn，可放到默认 private/linux/iris-overlay/vpu35_p4.mbn
#    或通过 --vpu-fw 指定）；Erhai 签名的副本会被脚本拒绝。
# 4a) 复刻作者机当前 oem97 包（不加 --fw-copy；默认 version=27.1.2.8）
bash repro/woa/gpu/v3/build_v3_kmd.sh "$YARP_ROOT" /tmp/gpu_v3_out \
  --erhai-src /path/erhai-woa \
  --erhai-pkg /path/Erhai-WoA-Drivers-Standard-1226-1942.zip \
  --vpu-fw "$YARP_ROOT/private/linux/iris-overlay/vpu35_p4.mbn"
# 4b) 全新 cleanroom/干净系统：加 --fw-copy 让 INF 自带 gen80000 三固件
#     （包内容相同但 INF 哈希不同，下面 27.1.2.8 指纹对应 4a）
#     bash ...同上... --fw-copy
# 同时把本机原厂 gen80000_zap.mbn 放到驱动查找路径：\SystemRoot\System32\drivers\
# gen80000_zap.mbn 或 drivers\qcom-gpu\gen80000_zap.mbn（官方包内 Erhai 版
# c67fa4d6… 不能用于 mojito；cleanroom stage_external.sh 已自动覆盖）。
# 产物：/tmp/gpu_v3_out/pkg_gpu（内含 qcom_gpu.sys/inf + 31 个官方文件，其中
#       vpu35_4v.mbn 已替换为本机原厂版）、gpu_v3_pkg.zip、build_manifest.txt、
#       package.sha256
```

- 默认 `--fw-copy` **关闭**：复刻作者机当前 `oem97` 包（INF 8,767 B），它依赖
  系统中已有的 `System32\drivers\qcom-gpu\gen80000_{aqe,gmu,sqe}`（旧 137
  驱动安装遗留）和原厂 `gen80000_zap.mbn`；**干净 cleanroom 或首次安装必须加
  `--fw-copy`**，脚本会加入 `Firmware.Files=12,qcom-gpu` 把 3 个固件复制到
  `drivers\qcom-gpu`（INF 哈希随之变化；KMD 代码不变）；ZAP 仍由
  `stage_external.sh --gpu-fw`/手动放置提供。
- 最终 27.1.2.8 实测（`/Brepro`，默认无 `--fw-copy`，使用 stock VPU 固件）：
  unsigned sys 334,336 B `5fceda180439896691506a143f589cd0802aa1948174072ca431b703ce0b96d0`，
  signed sys 335,904 B `0a6f61103d1811e8bb859d356256d089a2e814581e3f8d8c466f37855c094ab7`，
  INF `56a43e0d7bbd063dae38c8854768bddaf4a865322d44de370ccb77932df2ab94`，
  vpu35_4v.mbn 2,409,160 B `582022268e8e65498c2ebefef49a63fed76b88f55556c52769dd0609d1ed95d7`。
  两次重建 unsigned 可复现；签名后哈希随签名时刻变化。
  历史 31.6：unsigned `a2d120e4…`、signed 332,320 B `1ca9cb8b…`、INF
  `8f6cf76a…`。
- 构建会把 `qcom_gpu.rc` 版本资源设为 INF 的 `DriverVer`，但本机 `oem97`
  与官方包对比验证以 `Win32_VideoController.DriverVersion` 与系统 PnP
  DriverVersion 为准。
- `build_v3_kmd.sh` 默认要求 Erhai 源码 HEAD 等于 pinned `df4d7bd…`（否则
  失败；仅显式 `--allow-other-commit` 可继续并在 manifest 记录实际 commit）。
  `--fw-copy` 构建仍可用于干净安装；当前 `oem97` 默认不带 `Firmware.Files`，
  属 HT2 待办。
  cleanroom 集成：`stage_external.sh --gpu-v3-zip "$OUT/gpu_v3_pkg.zip"` 写
  `deploy/GPU-STACK.txt=stack=v3`，`--gpu-fw` 必须包含原厂 `gen80000_zap.mbn`
  （拒绝 Erhai `c67fa4d6…`）并覆盖 `pkg_gpu/gen80000_zap.mbn`；`--adsp-fw`
  复制 ADSP 68 文件。`install_all.ps1`/`configure_cleanroom.ps1` 据此安装
  `mojito_refresh_v3_diag.sys`；**全新 9008 cleanroom 的 v3+HT4 全流程重跑
  仍未执行**（见 `cleanroom-26300/README.md` 顶部说明）。

### 2.1 刷新率状态驱动（v3 专用变体）

```bash
bash repro/woa/build_all.sh "$YARP_ROOT" /tmp/woa-out --only refresh
# 或单独：
CERT=... KEY=... bash repro/woa/refresh/src/build_diag.sh "$YARP_ROOT" /tmp/refresh_out
# 产物：/tmp/woa-out/deploy/gpu_v3/mojito_refresh_v3_diag.sys
```

- `mojito_refresh_diag.c` 去掉 137 hook 驱动的自动补丁线程/`EnsureAutoPatched`，
  保留 `\\.\MjtRefresh` `IOCTL 0x222080` 的 `CMD_APPLY`（笔模式直接写 MDSS
  时序）与状态寄存器读取；状态返回把 `HookInstalled=1,HookMode=2` 作为
  **v3 原生切档就绪**兼容位（`MojitoRefreshApply` 的
  `driver_native_hook()` 据此走原生 `ChangeDisplaySettingsExW`，不再绕过 OS）。
- 可复现 `/Brepro` 构建 unsigned 17,944 B
  `223ad2da6e2c990e1d861e5724c52695817315b2084638c07347190088ed8783`（两次一致）；
  作者机实机签名体 `cd2c1021f0cad2e822097200e1f9470db95283963e091ff0f21158da80e76200`
  （`/Brepro` 之前构建，代码相同，签名哈希随签名时间变化）。
- v3 KMD 下 **不要使用**旧的 `mojito_refresh` hook 驱动
  （`repro/woa/refresh/src/mojito_refresh.c`）：它按 137 KMD 偏移打补丁，
  在 v3 下找不到特征会静默/冲突；`MojitoRefreshApply.exe` 本身无需改动
  （仍为 18,944 B `0bd2008c…`）。

## 3. 部署到设备（推荐流程）

> 前提：设备运行测试签名 Windows 26300 ARM64、`MojitoLink` 可用、已有旧
> GPU 栈及备份。**绝不**在运行的 `qcom_gpu` 上盲目 `/force` 替换或同时安装
> 多个未签名包；先备份旧 DriverStore/注册表（作者机备份在 `private/`，不公开）。
> 新版安装后若 PnP 报 `CM_PROB_NEED_RESTART`（RC=3010），正常重启后运行
> `verify_v3_gpu.ps1`；若重启后 Code 31 `CM_PROB_FAILED_ADD`（0xC0000182），见 §5。

### 3.1 上传 + 生成/签名 catalog（主机，MojitoLink）

```bash
export PYTHONPATH="$YARP_ROOT/.edl-deps"   # 或装好 pyusb 的 python
export CERT=... KEY=...
# 单步脚本（上传包、生成 unsigned cat、主机签名、回传，默认安装并输出后续）
bash repro/woa/gpu/v3/deploy_v3.sh "$YARP_ROOT" /tmp/gpu_v3_out/gpu_v3_pkg.zip

# 若想只暂存/先验证旧包：
bash repro/woa/gpu/v3/deploy_v3.sh "$YARP_ROOT" /tmp/gpu_v3_out/gpu_v3_pkg.zip --skip-install
# 之后在设备上：
#   powershell -NoProfile -ExecutionPolicy Bypass -File C:\Windows\Temp\gpu_v3\install_v3_gpu.ps1 -PkgDir C:\Windows\Temp\gpu_v3\pkg_gpu
```

手工等价步骤（便于审查脚本）：
1. 把 `gpu_v3_pkg.zip`、`make_catalog.ps1`、`install_v3_gpu.ps1`、`verify_v3_gpu.ps1`、
   `install_refresh_diag.ps1` 上传到 `C:\Windows\Temp\gpu_v3\`，解压 zip 得到
   `C:\Windows\Temp\gpu_v3\pkg_gpu`；
2. `make_catalog.ps1 -PkgDir C:\Windows\Temp\gpu_v3\pkg_gpu` → 下载
   `qcom_gpu_unsigned.cat`；在主机用 `repro/woa/wcn/src/sign_windows_cat.py`
   以 `mjt.crt/mjt.key` 签名；回传 `qcom_gpu.cat` 到 `pkg_gpu`；
3. `install_v3_gpu.ps1 -PkgDir C:\Windows\Temp\gpu_v3\pkg_gpu`：校验
   Authenticode，`pnputil /add-driver qcom_gpu.inf /install`，打印 `PNPUTIL_RC`、
   `ACTIVE_INF`、`PNP`；**脚本不会重启**。
4. 重启后运行 `verify_v3_gpu.ps1` 确认 `oemNN.inf` 版本 `27.1.2.8`、PnP OK、
   `qcom_gpu` Running、DWM 0、MjtRefresh 状态；另读
   `HKLM\SYSTEM\CurrentControlSet\Services\qcom_gpu\Parameters\ErhaiGpuZapDiag`
   确认 Stage=7/Status=0。**注意**：在线 `pnputil /install` 多次导致短暂黑屏/
   link 丢失，更新前先备份 DriverStore 并准备 EDL `boot_a` 回退，安装后
   正常重启恢复。
5. **v3 启动并验证后**再装 refresh diag：
   ```bash
   bash repro/woa/gpu/v3/deploy_v3.sh "$YARP_ROOT" /tmp/gpu_v3_out/gpu_v3_pkg.zip \
     --skip-install --refresh-diag /tmp/woa-out/deploy/gpu_v3/mojito_refresh_v3_diag.sys
   ```
   （内部调用 `install_refresh_diag.ps1`：备份旧
   `C:\Windows\System32\drivers\mojito_refresh.sys` 到 `.prev.sys`，停
   `MojitoRefreshRestore`/helper/service，替换为 diag 变体并启动，校验哈希。）
   注意：这只替换系统盘 `drivers\mojito_refresh.sys`，不改变旧的
   `mojito_refresh` 服务注册（ImagePath 指向该路径）。

### 3.2 实机当前状态（2027-01-02 攻坚 4 验证；性能/视频数据沿用 2027-01-01）

- `ACTIVE_INF=oem97.inf`；`qcom_gpu` `27.1.2.8`；
  - `qcom_gpu.sys` 335,904 B signed `0a6f61103d1811e8bb859d356256d089a2e814581e3f8d8c466f37855c094ab7`
    （unsigned `5fceda180439896691506a143f589cd0802aa1948174072ca431b703ce0b96d0`）
  - `qcom_gpu.inf` 8,767 B `56a43e0d7bbd063dae38c8854768bddaf4a865322d44de370ccb77932df2ab94`
  - `qcom_gpu.cat` 测试签名，按本机 catalog 现生成后签名
  - `gen80000_zap.mbn` 本机原厂 `80eeed4d09cb1e22b6b1532da161e3b50079338ca2f28ee7fb01a6bf6a7bf8f0`
    （位于 `System32\drivers\gen80000_zap.mbn` 与 `System32\drivers\qcom-gpu\gen80000_zap.mbn`；
    非 Erhai `c67fa4d6…`）
  - `ErhaiGpuZapDiag`：Stage=7 Status=0 SmcA0/TzResult=0 Retries=1 Cpu=7；
    `ErhaiGpuStartDiag` stage=10/status=0
  - `vpu35_4v.mbn` 2,409,160 B `582022268e8e65498c2ebefef49a63fed76b88f55556c52769dd0609d1ed95d7`（本机原厂 076）
  - `a830_umd_arm64.dll` 1,440,264 B `96f7748c29e106bb3fe8ab75c9ba8b7bd703910ba41f898396f35f1b36c561fe`（官方 v3 211）
  - `a830_d3d12umd_arm64.dll` 3,663,368 B `82fd86cf7b56f7bc306d9898ea329a25383f35dfdcf5559d07a140f43d17f9ec`
  - `a830_gl_arm64.dll` 17,062,920 B `03461a06ac2dc0e34b35e86ecafe454d77e203cca68483338c2b58cf0880bd23`
  - `vulkan_freedreno.dll` 13,582,856 B `d0f3bbfcbee1c39e2caf14021f381f1f99c844f52ebfe043e3faebbb5b62b479`
  - `a830_encoder_arm64.dll` 70,152 B `b039e928fa1faa42b647bcb516c3508e689d520180e2d9b902ff4360a273f923`
  - `a830_decoder_arm64.dll` 69,640 B `f2dd426d3c667a437175c42b3c9c537a8a400b1c4ea1a1854920237b6ae9b97b`
- `mojito_refresh.sys` 为 diag v3 变体（unsigned 17,944 B `223ad2da…`，实机签名体 `cd2c1021…`；`MjtRefresh` 状态
  `Status=0 HookInstalled=1 HookMode=2`）；`mojito_touch.sys` 302,616 B
  `3f680faf…`；`mojito_pen.sys` 21,016 B `8d94060d…`；`mojito_bl.sys` 12,304 B
  `82d9bffd…`；`dwmredir.dll` 218,112 B `e1c06362…`；`MojitoRefreshApply.exe`
  18,944 B `0bd2008c…`；`MojitoControlCenter.dll` 238,592 B `5655CF89…`。
- 视频实测：31.5 诊断版（2027-01-01 20:09）本地 H.264/AAC 8 s、HEVC/AAC 5 s
  MP4 在 Windows 媒体播放器画面正常，Edge 新配置默认硬件加速播放本地 H.264
  正常；31.6 最终版（20:22）`mfvp` DXVA 探针 UMD diag 连续 60 帧
  `Iris HW Frame … OK`（约 3.0 ms/帧；与 31.5 同代码，仅移除 IrisTrace）。
- 当前 `oem97` 包使用来源 INF（`AnyLaySys`）且**未带 `Firmware.Files`**；
  `System32\drivers\qcom-gpu\gen80000_{aqe.fw,gmu.bin,sqe.fw}` 由更早的
  137 安装保留（哈希 `f04cb97e…`/`1ad8175e…`/`9c8f009b…`）；`vpu35_4v.mbn`
  已由构建脚本替换为本机原厂文件并随驱动包复制；ZAP 用本机原厂
  `80eeed4d…` 放在 `System32\drivers\gen80000_zap.mbn`（并同步
  `drivers\qcom-gpu\`）。**2027-01-02 已用 `--fw-copy` 构建干净安装包**
  （`gpu_v3_pkg.zip` `f05d313b…`，INF 8,947 B `6ef9697d…`，含
  `Firmware.Files=12,qcom-gpu` 复制 gen80000 三固件；vpu 为本机原厂
  `58202226…`），尚未在真机重刷验证；干净安装请用 `--fw-copy` + 本机原厂
  `--vpu-fw` + `stage_external.sh --gpu-fw`（见 §2/§6）。
- 注意：新驱动包安装后 Windows 首次启动可能以 60 Hz 默认模式启动；
  **2027-01-02 已修** `MojitoRefreshApply.exe` `8994a2aa…`（19,968 B）：
  启动初期 OS 模式未就绪/为 0 或 60 不写 `BaseRefreshRate`，helper 自己触发
  模式切换后 3 秒内抑制外部变化检测，并在首个有效 OS 模式出现后恢复
  `BaseRefreshRate`；实测强制 OS 60Hz 后重启 helper 自动恢复 144 且
  `BaseRefreshRate` 保持 144（日志 `saved=144 activity=6`）。
  `test_native_refresh.ps1 -Rate 144` 仍可用于手动重持久化。

## 4. 验证脚本与探针

- `verify_v3_gpu.ps1`：只读汇总 PnP/驱动版本、VC、DWM 崩溃、`MjtRefresh`
  状态（硬件时序表检测当前 30/60/90/120/144、`HookInstalled/HookMode`、
  INTF frame 计数）、helper/定时任务、CC 参数、触控/笔/背光/内存、
  `ErhaiGpuPerfStats`（util/avgBusy/PerfIndex/ThermalLimit/freq/temp）。
  成功最后一行 `V3_VERIFY_OK`；脚本不修改系统。
- `test_native_refresh.ps1 -List|-Rate 30|60|90|120|144`：必须在**登录后的
  用户会话**里运行（SYSTEM session 0 枚举会显示 1024x768）。`-Rate` 改
  `ChangeDisplaySettingsExW`，仅在 144 时持久化（`CDS_UPDATEREGISTRY`），其他
  档位 flags=0；改档前自动递增 `mojito_touch\Status\ModeSwitchSeq` 抑制 WDT。
  配合 `verify_v3_gpu.ps1` 的 `HW_RATE` 确认 OS/硬件一致。
- Probes（`probes/`，无 CRT 独立 exe，可由 `build_probes.sh` 构建）：
  `gpubench.exe`（D3D11 1920×1080、HLSL 256-loop、400 帧、同步 query，
  输出 `C:\Windows\Temp\gpubench.txt`）、`d3d12mini.exe`（D3D12CreateDevice +
  Queue/Allocator/List，输出 `d3d12mini.txt`）、`vkmini.exe`（Vulkan loader
  instance + physical device count，输出 `vkmini.txt`）。构建 `gpubench`
  需要 MSVC include 目录（`VC_INC`，`excpt.h` 等）；`d3d12mini`/`vkmini`
  只需要 SDK；详见 `probes/build_probes.sh`。
- 烧机参考（用户实际运行）：FurMark 2.11.0.4 通过 TubaWinUi3 打开；
  FurMark (GL) `1920×1080` ~31 fps（OpenGL 4.6 Compatibility / Zink on
  Vulkan 1.4 Turnip / Mesa 26.2.4），Vulkan 原生 ~34 fps（avg 35）；两者
  均 99–100% 满载、1.1 GHz 起步后 900–1050 MHz 热降频、温度读数
  106–121°C（注意散热，勿长时间跑）。毒蘑菇 WebGL 档位：轻松 640×360
  ~62 fps、中等 1280×720 ~9 fps、变态 3206×1800 ~0.44 fps；非驱动挂起，
  是重 shader/ANGLE 路径负载，DWM 无崩溃/TDR。

## 5. 回滚/故障恢复

- **保留旧包**：升级前备份旧 DriverStore `qcom_gpu.inf_arm64_*` 目录/注册表
  （作者机在 `private/woa/gpu_upgrade_20261231/pre_state/`，不随仓库分发）；
  DriverStore 内旧包（如 oem71 214、旧 137 备份）在没有被删除前可由 Windows
  回退。`pnputil /enum-drivers` 查看 `qcom_gpu.inf` 的 oemNN 编号。
- **安装后重启 Code 31 (`CM_PROB_FAILED_ADD`, `0xC0000182`)**：系统会落回
  基本显示；执行 `pnputil /delete-driver <新oemNN>.inf /uninstall /force`
  删除新包（作者机 31.1 失败时删 `oem72.inf` 后自动回落到旧包），或重新安装
  旧包；确认 PnP OK 后重启。注意 `CM_PROB_NEED_RESTART` 是正常待重启态，不要
  误删正在生效的新包。
- **回到 137 栈**：重新安装旧 `qcom_gpu` 26.12.4.137（含 `patch_qcom_gpu_multimode.py`
  + `idle_timer` 的 `6e842104…` 签名体）和旧 `mojito_refresh` hook 驱动
  （`4e92988d…`），并恢复 `qcom_gpu` 类注册值；不要同时运行 v3 KMD 与旧
  hook 驱动。
- **丢失 native hook/笔时序**：确认 `MojitoRefreshApply` 与 `MojitoRefreshRestore`
  任务；若 `MjtRefresh` 状态 `HookInstalled=0`，说明装的还是老 hook 或没有
  安装 diag 变体，按 §3.1 替换 `drivers\mojito_refresh.sys`。

## 6. 已知限制/未闭合项（审计 §9 同步）

1. **KMD/UMD 版本混用**：当前 KMD 由 Erhai 源码（214 语义）+ mojito 补丁重建为
   `27.1.2.8`（HT4 内含 `mojito_zap.c`），UMD/GL/Vulkan/D3D12 来自官方 v3 包
   （`26.12.26.211`）。上游 README 提醒 KMD/UMD 需配套，可能无法启动；本机
   DWM/D3D11/D3D12/Vulkan/Iris H.264/HEVC 硬解/重启多次稳定，但并非官方配套
   组合；HT2 处理版本配套。若出现渲染异常优先怀疑混版并考虑整体回到
   official 211 或等待上游新包。
2. **源码 UMD 构建未完成**：主机侧已尝试用 `umd_build/`（MSVC 14.44 头/库、
   vkd3d-1.14、mesa-26.2.4、bison/flex）编译 `user_umd_erhai`；`core.cpp` 等
   可编译，但上游未公开 `hevc-stream.h`/`h264-stream.h`（D3D11 视频解码
   H.264/HEVC 路径），无法完整构建/替换 UMD；当前采用官方 UMD 211。
3. **干净安装固件复制**：见 §2/§3.2；当前设备 `oem97` INF 无 `Firmware.Files`，
   依赖旧固件目录；2027-01-02 已用 `build_v3_kmd.sh --fw-copy` 构建干净安装包
   （`gpu_v3_pkg.zip` `f05d313b…` / INF `6ef9697d…`），但尚未在真机重新走完整
   cleanroom 验证（HT2 待办；不改变 KMD 代码）。`vpu35_4v.mbn`
   必须使用本机原厂 stock 固件（§1.2），不能用 Erhai 包内签名版；`--vpu-fw`
   默认路径 `private/linux/iris-overlay/vpu35_p4.mbn`。`gen80000_zap.mbn` 必须
   使用本机原厂 076/modern 的 `80eeed4d…`，不能用官方包内 Erhai 版
   `c67fa4d6…`（TZ 认证失败）。
4. **FurMark/毒蘑菇性能/温度**：FurMark 与同 SoC NX789J 参考（31–35 fps）
   相当；WebGL/ANGLE 重负载（毒蘑菇）明显偏慢（中等 9 fps vs FurMark 31 fps），
   说明 ANGLE/D3D11→Vulkan 路径仍有优化空间；FurMark 温度读数 106–121°C、
   热降频明显，长时间测试注意物理散热。尚无真实游戏/3DMark（3DMark Demo 仅
   Steam 渠道，设备未装 Steam）基准。
5. **触控/笔重启后表现**：重启后偶发需实触唤醒；笔需要磁吸多放几次（已知
   磁吸唤醒特性）；非驱动崩溃。`FwRecoveryCount` 在首次 60→120 切档可能 +1
   后自愈。
6. **旧 DriverStore 残留**：作者机保留多个旧 `qcom_gpu.inf_arm64_*`
   （含 31.1–31.6 诊断/回退包）目录；不影响 PnP 选择（当前最高版本 27.1.2.8
   生效），清理前保留作回退。GPU 在线 `/install` 可能短暂黑屏/丢失 link，
   正常重启后恢复，更新前务必备份并准备 EDL 回退。
7. **视频测试边界**：已实测本地 1280×720 H.264/HEVC（Media Player、Edge
   硬件加速）和 DXVA 60 帧；4K/8K、AV1/VP9、DRM/受保护视频和屏摄/相机
   录制链路尚未专项验证。
8. **旧 137 文档/脚本**：`repro/woa/gpu/README.md` 与旧 patch 保留为历史/回滚；
   本目录脚本优先。

## 7. 许可与来源

- 本项目脚本/补丁（`mojito_v3_kmd.patch`、`build_v3_kmd.sh`、PS 脚本、probes）
  按仓库 GPL-2.0 分发；`mojito_refresh_diag.c` 基于本项目 `mojito_refresh.c`，
  GPL-2.0。
- Erhai 源码（上游无显式 LICENSE 文件，NOTICE 声明原创 GPU KMD/D3D11 UMD
  版权归其作者）和官方 v3 驱动包不随本仓库分发，使用者自行取得并遵守其
  许可；固件从自己的设备提取。`gpubench.cpp`/`d3d12mini.cpp`/`vkmini.cpp`
  为本项目测试代码。
