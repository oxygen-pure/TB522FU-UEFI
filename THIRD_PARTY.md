# 第三方来源与许可

## Project SunUEFI

来源：[Project SunUEFI](https://github.com/slwyts/Project-SunUEFI)，pinned 提交 `cb9518dffce62383e8217e84f4fcc544250e0f05`（2026-12-05）；
其 Mu-Silicium 子模块为 `8471e47f5248ebbffc2e6196b683204163efe155`。

| 本仓库文件 | 原路径 | 许可 |
|---|---|---|
| `tools/mojito_bootselect/BootSelect.c` `.h` | `uefi/handoff/bootselect/` | BSD-2-Clause-Patent |
| `tools/mojito_bootselect/BootRequest.c` `.h` | 同上 | BSD-2-Clause-Patent |
| `tools/mojito_bootselect/EarlySplash.c` | 同上（已按 mojito 3840×2560 适配） | BSD-2-Clause-Patent |
| `tools/mojito_bootselect/EarlyTrace.h` | 同上 | BSD-2-Clause-Patent |
| `tools/mojito_bootselect/EarlyMmio.S` | 同上 | BSD-2-Clause-Patent |
| `tools/mojito_bootselect/EarlyKeys.c` `.h` | 同上 | **GPL-2.0-only** |
| `repro/uefi/mojitoProbePkg/Library/Stage0BootManagerLib/PianoKeys.c` + `PianoKeysLifecycle.h` | `uefi/core/input/PianoKeys.c` + `PianoKeysLifecycle.h`（逐字节相同） | **GPL-2.0-only** |

选择器通过对 SunUEFI 树的本地引用构建（`ProductSplash.c` / `ProductSplashAssets.h`，
BSD-2-Clause-Patent），这两份文件不复制进本仓库，构建时从 `SUNUEFI_ROOT` 读取。

## nx789j-woa（蓝牙 nxbt 驱动，MIT）

来源：[devnotcc/nx789j-woa](https://github.com/devnotcc/nx789j-woa)，pinned 提交
`88cff07d949f2e22ee559b52350e5efbe1e26560`（MIT License，见其 `LICENSE`）。

| 本仓库文件 | 原路径 | 许可 | 改动 |
|---|---|---|---|
| `repro/woa/wcn/src/nxbt.c` | `ui/bt/nxbt/nxbt.c` | MIT | 仅 `BtPowerCycle()` 一处：允许 PMIC BT_EN 初始值 `0x00`（mojito 无 `nxkeys` 预拉高）并写 `0x00→0x80` |
| `repro/woa/wcn/src/nxbt.inf` | `ui/bt/nxbt/nxbt.inf`（适配 mojito 设备描述） | MIT | 设备描述/版本字符串调整；保留 `ACPI\HMRB7861` 与 `MS_BTHX_BTHMINI` 结构 |
| `repro/woa/battery/src/mojito_batt.c` | `ui/power/nxbatt/nxbatt.c`（另见 `adsp/nxbatt/`） | MIT | 适配 mojito ADSP pmic_glink SMEM/GLINK 常量、属性/容量换算、本地完成不支持的 battery IOCTL、容量变化通知与注册后通知脉冲；0.4.0.0 增加 UCSI bridge（owner 0x800B，参考同一文件 0.4.x 的 `\Callback\NxUcsi` 设计，改名为 `\Callback\MojitoUcsi`）；0.7.1.0 增加 `adsp_apps` AudioReach GPR 通道、`kGraph0`/`kGraph40` 打开与 `\Device\MojitoAdsp` IOCTL 桥；0.7.2.0 修复开机重放残留 `GprTxData`/`PcmLoadSeq`（音频传输参考 Linux `q6apm`/GPR 协议布局，非复制代码）；0.8.0–0.8.5 移除 PD 快充负电流误判，增加充电阈值（ADSP opcode `0x48` 属性 24–26 与 `BAT_PROP_SET(0x31)` 属性 10 `BATT_CHG_CTRL_LIM` 物理停充/恢复，协议行为参考 Linux `qcom_battmgr.c`，非复制代码）；0.8.6.0 延长启动期电池类状态通知/更新脉冲；0.8.7.0 在 StartDevice 以占位数据注册电池类修复启动 Abandoned 竞态；0.9.0.0–0.9.0.8 增加 GLINK `IPCRTR`/`fastrpcglink-apps-dsp` 通道、FastRPC flat-buffer IOCTL 0x22608c、qcom_smmu AUDO SID 配置、`\Device\QcomSensorData`/`\Device\MojitoSsc`/`\Device\AlsCharge` 节点与传感器记录缓存（协议参考设备逆向分析与 Linux qcom_glink/qrtr 行为，非复制代码）；INF/build.sh 为本项目编写 |
| `repro/woa/usbc/src/mojito_ucsi.c` | `ui/usbc/nxucsi.c` | MIT | 适配 mojito：ACPI `MJTUC001`、`mojito_ucsi` 服务/注册表、`\Callback\MojitoUcsi`；增加 ADSP PPM 命令完成 CCI 轮询（PPM_RESET/ACK_CC_CI/CommandComplete）后调用 `UcmUcsiPpmNotification`、命令日志 `CmdLog`、power-managed UCSI 请求队列、D0Entry 预热 PPM_RESET 并跳过类扩展重复 reset（规避 ADSP ~1.2 s reset > UcmUcsiCx ~500 ms 超时）等改动 |
| `repro/woa/usbc/src/mojito_ucsi_if.h` | `ui/usbc/nxucsi_if.h` | MIT | 重命名为 `MOJITO_UCSI_*` 接口/`\Callback\MojitoUcsi`；结构布局沿用 48 字节 UCSI block 与单槽请求 |
| `repro/woa/power/src/mojito_pwr.c` | `ui/power/nxclk/nxclk.c` | MIT | 适配 mojito：改名/服务键 `mojito_pwr`，扩展 Windows 11 Power mode overlay GUID（含 High/Ultimate Performance），SCMI 响应缓冲与 domain/level 诊断，TSENS 读取失败时不强制降频；启动时为三个 overlay 幂等补齐 EPP 设置使原生设置页显示 Power Mode；保留 CPUCP SCMI DVFS 与电源设置回调 |
| `repro/woa/power/src/loadcfg.c` | `drivers/loadcfg.c` | MIT | ARM64 IMAGE_LOAD_CONFIG_DIRECTORY64（SecurityCookie 偏移 0x58、大小 0x148） |

`repro/woa/wcn/src/build.sh`、`repro/woa/battery/src/build.sh`、
`repro/woa/usbc/src/build.sh`、`repro/woa/power/src/build.sh`、`nxbt.inf`
的设备描述调整、`mojito_batt.inf` 与 `mojito_ucsi.inf` 为本项目编写，
按本仓库 GPL-2.0 分发；本项目不重新许可 nx789j-woa 的代码。nxbt/nxbatt/
nxucsi/nxclk 来源的 MIT 许可全文如下：

```text
MIT License

Copyright (c) 2026 nx789j-woa contributors

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

## SM8750 PCIe0/WCN7861 参考资料（未复制第三方代码）

`repro/uefi/mojitoProductPkg/Applications/ProductCore/MojitoPcieInit.c`、
`MojitoPcie0PhySeq.h`、`MojitoPcieSsdt.asl/.h` 为本项目编写的 UEFI 代码
（BSD-2-Clause-Patent）；寄存器地址、GPIO/rail 表与 PHY 初始化序列等
硬件事实对照了 SM8750 厂商 DT/内核模块与公开参考项目（包括
Project-SunUEFI 的 SM8750 补丁、haotian 平台资料等）。未复制第三方
驱动源码。

## Microsoft Simple Audio Sample（MIT）

来源：[microsoft/Windows-driver-samples](https://github.com/microsoft/Windows-driver-samples) 的
`audio/simpleaudiosample`（MIT License；作者机 2026-12-21 取得，见
[`LICENSE-MS-SAMPLE.txt`](repro/woa/audio/LICENSE-MS-SAMPLE.txt) 与
[`README-MS-SAMPLE.md`](repro/woa/audio/README-MS-SAMPLE.md)）。

| 本仓库文件 | 原路径 | 许可 | 改动 |
|---|---|---|---|
| `repro/woa/audio/src/Source/Main/adapter.cpp`、`common.cpp`、`minwavert.cpp`、`minwavertstream.cpp`、`basetopo.cpp`、`mintopo.cpp`、`NewDelete.cpp`、`Source/Filters/*`、`Source/Utilities/*`、`Source/Inc/*`（除 `mojito_dsp.h`） | `audio/simpleaudiosample/Source/...` | MIT | 移除所有 WDF/KMDF 依赖（纯 WDM PortCls）、改为本地 mojito 端点/驱动对象/INF；`minwavertstream.cpp` 增加 WaveRT 包队列与 DSP 线程；`adapter.cpp` 的 `MojitoTrace` 改写自有 `Parameters` 键 |
| `repro/woa/audio/src/Source/Main/mojito_dsp.cpp`、`.h`、`Source/Inc/audio_cmd_blobs.h`（构建生成）、`a5_capture_pkts.h`（构建生成）、`acf_regs.h`（构建生成） | 本项目新写 | GPL-2.0 | ADSP GPR 传输/路由、AudioReach 播放图/PRM/TDM/SMMU/AW88461 初始化、PCM 提交，以及 WCD9390 采集硬件初始化/采集图/共享内存读取/活性重试 |
| `repro/woa/audio/src/Source/Main/mojito_audio.inf`、`build.sh`、`tools/*`（含 `gen_a5_capture.py`、`miccap.cpp`、`mcarec_test.ps1`） | 本项目新写 | GPL-2.0 | INF、构建脚本、ACF/命令/播放图/采集图包生成器与采集测试工具 |

Microsoft 样本代码保留原版权头；本项目不重新许可该部分。MIT 许可全文：

```text
Copyright (c) Microsoft Corporation. All rights reserved.

MIT License

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

AW88461 的厂商 ACF 二进制（`aw882xx_acf.bin`）及由其生成的
`acf_regs.h` 不随仓库分发；构建时由使用者从自己设备/固件提取后通过
`repro/woa/audio/tools/gen_acf.py` 生成。AudioReach 拓扑/包格式与设备
配置参考 Linux 音频驱动（`sound/soc/qcom/qdsp6/q6apm*.c`、`audioreach.h`、
`sound/soc/codecs/lpass-tx-macro.c`、`wcd939x.c`、`wcd939x-sdw.c` 等，
GPL-2.0）与 [yeyebbc/tb522fu-debian](https://github.com/yeyebbc/tb522fu-debian) 的 BSD-3-Clause 拓扑模板；WCD9390 采集侧
寄存器序列/延时、SWR2/TX macro 配置与 AudioReach 采集图包格式均据上述
Linux 驱动整理（`a5_capture_pkts.h` 由 `tools/gen_a5_capture.py` 生成，
不随仓库保存；原厂固件/寄存器表不包含在仓库中）。

## Windows 相机驱动（Linux 表参考，GPL-2.0）

`repro/woa/camera-win/src/cam2_tables.h` 的 DPHY5 / OV02B10 初始化表由
Linux 主线 `drivers/phy/qualcomm/phy-qcom-mipi-csi2-sm8750.c` 与
`drivers/media/i2c/ov02b10.c` 的寄存器表整理生成；`mojito_cam.c` 中的
CAMCC/CSIPHY/CSID/VFE 初始化序列同样参考上述 Linux 驱动与 `camcc-sun`
的寄存器操作顺序（GPL-2.0）。`repro/woa/camera-win/src/` 其余驱动代码、
INF 与 `build.sh` 为本项目新写，按本仓库 GPL-2.0 分发。AVStream 描述符
写法参考 Microsoft Windows-driver-samples 的 `avshws` / `avscamera` 样例
（MIT），未复制其代码；驱动中不包含或分发任何厂商二进制或固件。

## Erhai / 一加平板 2 Pro WOA 驱动包（仅参考，不包含）

Wi‑Fi 驱动验证参考了公开 WOA 参考项目
[zlj857857-alt/onepluspad-2pro-woa](https://github.com/zlj857857-alt/onepluspad-2pro-woa)（作者机查阅提交
`051f87a9fa0048f271aa82b348d2581fce639ca8`）所用的 SM8750 Peach v2 参考
驱动包（`qcom_smmu.sys`、`qcom_wlan.sys`、相关 INF/catalog/测试证书）。
**本仓库不包含该驱动包的任何二进制、证书或固件**；`repro/woa/wcn/README.md`
只记录安装步骤、INF/catalog 修改与自备文件的哈希；`repro/woa/gpu/README.md`
记录其 GPU 驱动（`qcom_gpu.sys`/UMD/固件，从 `01_DriverPack.zip` 自备）与
catalog 重签步骤。2026-12-31 起新增 v3 栈复现
[`repro/woa/gpu/v3/`](repro/woa/gpu/v3/README.md)：基于同一上游仓库
pinned 提交 `df4d7bdc4a3339d51d9ea1c2545072a237a6e282` 的源码，用
`mojito_v3_kmd.patch`（本项目 GPL-2.0 补丁，7 个 `kernel_km_erhai_gpu` 文件，含 `iris.c`）
重建 mojito KMD；官方 v3 包 `Erhai-WoA-Drivers-Standard-1226-1942.zip`
（sha256 `fc85b90c…`）只由使用者自行取得并提供路径，仓库不包含其
UMD/GL/Vulkan/D3D12/固件/证书/源码全文；上游仓库没有显式 LICENSE 文件，
`NOTICE.md` 声明原创 GPU KMD/D3D11 UMD 版权归其作者，使用者须自行确认
许可与合法副本；固件仍从自己设备的 stock 分区提取/旧驱动目录继承。`repro/woa/backlight/src/mojito_bl.c` 是本项目
按 KTZ8869A/B 硬件事实与 Linux `ktz8866.c`/mojito DTS 编写的 GPL-2.0
驱动（未复制 Erhai `erhai_bl.sys` 二进制），仅实现其 `\Device\ErhaiBacklight`
IOCTL 兼容接口。`repro/woa/gpu/patch_qcom_gpu_144.py`、
`patch_qcom_gpu_multimode.py`、`repro/woa/refresh/src/mojito_refresh.c` 与
`repro/woa/refresh/src/mojito_refresh_diag.c` 均为本项目编写的 GPL-2.0
补丁/代码，只记录对用户自备 `qcom_gpu.sys`（26.12.4.137 旧栈或 v3 源码
重建 26.12.31.6）的偏移、接口事实与 mojito 时序实现，不包含或分发其
二进制、UMD、证书或固件；旧 `Mojito Refresh.exe`/`mojito_rate_ui.c` 已淘汰
并从仓库移除。`repro/woa/gpu/v3/probes/` 三个探针为本项目 GPL-2.0 测试代码。

## AnyLaySys qcom-wlan（WCN7861 Wi‑Fi 开源源码驱动）

来源：[AnyLaySys/woa_oneplus_ace5_pro](https://github.com/AnyLaySys/woa_oneplus_ace5_pro)，
pinned 提交 `edf722772aba19589a64fef9eeff7a3cd40d2cad`（上游仓库 `LICENSE`
为 AGPL‑3.0，原文随源码放在
`repro/woa/wcn/qcom-wlan/LICENSE-UPSTREAM-AGPL-3.0.txt`）。

| 本仓库文件 | 原路径 | 许可 | 改动 |
|---|---|---|---|
| `repro/woa/wcn/qcom-wlan/src/`（57 个文件） | `src/qcom-wlan/` | 仓库级 AGPL‑3.0；其中 33 个文件带 `SPDX-License-Identifier: BSD-3-Clause-Clear` | 版本 `26.12.19.37`（19.35–19.37 增加 ACPI WCN0 GSIV 173 中断事件驱动）；`capabilities.c` 的 `WcnRadioCaps()` 优先选双频 `Bands=3` radio cap；`stage7.c` 关闭 TWT、19.24 起 `Jstart` 设置 `WMI_VDEV_START_LDPC_RX_ENABLED` 且 preferred streams 用实际 RF chains；19.19 移除强制 `WcnStationPower(FALSE)` 保留固件 Wi‑Fi 省电；受保护 action frame 剥离 8 字节 CCMP MIC 后交给 ADDBA 解析；`aggregation.c` 修正 ADDBA Block Ack Policy 位判断并回 immediate Block Ack，19.24 解析/回带 HE AP ADDBA Extension element (EID 159)；`phy.c` 19.24 修正 HE160 `band_center_freq1/2`；19.27–19.29 修复 `REO2SW0` ring 0 异常环（消费/回收）；19.30–19.34 有界 Stop/D0Exit/ReleaseHardware（3 s `StopAbandoned` + 早退/Diag 标记）；`driver.c` 仍使用固定 1 ms RX 轮询（19.10 自适应与 19.12 busy-poll 已废弃；更彻底方案需 ACPI `GIC_SPI 141` 中断资源）；保留 setup/join 期 `WcnDiag` 诊断 instrumentation（非周期性）；新增 `compat.S`；`kmdf/qcom_wlan.inx` DriverVer 升级 |
| `repro/woa/wcn/qcom-wlan/qcom-smmu/client.h`、`abi.h` | `src/qcom-smmu/` | 仓库级 AGPL‑3.0 | 原样复制（`pcie.c` 的 `../qcom-smmu/client.h` 引用） |
| `repro/woa/wcn/qcom-wlan/build.sh` | 本项目新写 | GPL-2.0 | Linux clang‑19/lld‑link + WDK/WDF 1.33 交叉构建、签名、生成 catalog；构建时生成 WDF 头副本与 `TLVGeneratorParser.hpp` 符号链接 |

2026-12-28 已随 dev 分支审计合并到 main；本项目不重新许可上游文件。AGPL‑3.0
与本仓库 GPL-2.0 的兼容性请在对外分发/再分发二进制前复核。

## Mu-Silicium / EDK2 / Project Mu

构建依赖（不随本仓库分发）：BSD-2-Clause-Patent 为主，文件级许可见其仓库。

## 原厂固件

联想/高通的原厂 UEFI 驱动（`uefi_a` 中的 PE）**不随本仓库分发**；
用户需从自己的设备导出后由 `mojito_uefi_foundation_stage.py` 使用。

## 3. UEFI 基座（经 SunUEFI 使用的上游链）

| 项目 | 仓库 / 提交 | 作用 | 许可 |
|---|---|---|---|
| TianoCore EDK2 | github.com/tianocore/edk2 | UEFI 基础代码 | BSD-2-Clause-Patent |
| Mu-Silicium | `Project-Silicium/Mu-Silicium @8471e47f` | 高通平台集成 | BSD-2-Clause-Patent |
| Mu_Basecore | `microsoft/mu_basecore @64f47893` | Mu 核心 | BSD-2-Clause-Patent |
| Mu Common (mu_plus) | `microsoft/mu_plus @566cf5c8` | Mu 公共包 | BSD-2-Clause-Patent |
| Mu OEM Sample | `microsoft/mu_oem_sample @9292f925` | OEM 参考 | BSD-2-Clause-Patent |
| Device-Binaries | `Project-Silicium/Device-Binaries @9f4dbfd7` | 上游二进制子模块（构建依赖，不随本仓库分发） | 见其仓库 |
| Silicium-ACPI | `Project-Silicium/Silicium-ACPI @f50bc115` | ACPI 参考 | 见其仓库 |
| simple-init | `BigfootACA/simple-init @3d66a6e7` | SimpleInit 图形菜单（产品 UI） | **LGPL-3.0** |
| mu_wide_platforms | `sunflower2333/mu_wide_platforms` | Piano 平台/ACPI 参考（经 SunUEFI） | 见其仓库 |

> SimpleInit.efi 由 simple-init（LGPL-3.0）构建；本仓库不分发该二进制，
> 分发时需按 LGPL 提供对应源码与许可。

## 4. Linux 侧上游（已使用）

| 项目 | 提交 | 作用 | 许可 |
|---|---|---|---|
| [arkylin/y900-linux](https://github.com/arkylin/y900-linux) | 公共分支 `y900/m184-ctty`：旧 origin tip `623188dd0` → 28 commits 到 `759ead12e`（19 个 arkylin、8 个 `Codex <codex@localhost>`、1 个 `y900 <y900@local>`）→ 后续 3 个 `y900 <y900@local>` 提交 `6a4881cb4`/`9891858db`/`eccf7f8cd`（分支 tip）；再叠加 working patch + 未跟踪源 | 主线 7.3 + Y900 板级 DTS/驱动（内核基底） | 树为 GPL-2.0；`sm8750-lenovo-y900-acm.dts` 等 DTS 文件头为 BSD-3-Clause |
| [yeyebbc/tb522fu-debian](https://github.com/yeyebbc/tb522fu-debian) | `e77aeae0`（2026-11-16） | 内核补丁栈/config、音频 m4、显示唤醒/挂起台账参考 | GPL-2.0 |
| [linux-msm/audioreach-topology](https://github.com/linux-msm/audioreach-topology) | `d6bb205a` | 音频拓扑模板（BSD-3-Clause，见 `repro/audio/`） | BSD-3-Clause |
| SunUEFI 的 Linux 上游 | 见其 `docs/devel/upstreams.md` | linux-piano / debian-piano / piano-firmware / piano-sensors 等（参考） | 见各自仓库 |

> **基底 pin 说明**：`759ead12e` 不是 arkylin 旧默认分支 `y900/diag-7.3`
> 的 tip（那是 `623188dd0`），而是公共分支 `y900/m184-ctty` 上的提交，
> 28 个 commit 里包含 19 个 arkylin 提交和 8 个 `Codex <codex@localhost>`、
> 1 个 `y900 <y900@local>` 提交。复现时 `git clone` 后 checkout
> `y900/m184-ctty`（tip `eccf7f8cd`，已含 `759` 与 `0001..0003`），或
> checkout `759` 后再应用 `commits/0001..0003`；两条路径等价。

### 4.1 initramfs 内嵌的上游二进制

UEFI 的 Linux `Image` 内嵌 initramfs（`CONFIG_INITRAMFS_SOURCE`），其中
的用户态来自 recovery ramdisk 构建输入（镜像不随仓库分发）：

| 二进制/库 | 上游 | 许可 |
|---|---|---|
| `toybox`（sh/mount/dd/... applets） | toybox | BSD-2-Clause |
| `sgdisk` | gptfdisk | GPL-2.0 |
| `fsck.f2fs` / `make_f2fs` | f2fs-tools | GPL-2.0 |
| `mke2fs` | e2fsprogs | GPL-2.0 |
| `linker64` + bionic 依赖闭包 | AOSP bionic | Apache-2.0 |

项目自己的 `init`/`switchroot` 在 `private/linux/initramfs_bin/`（GPL-2.0）。
因此分发**构建出的 Image** 时，需按上述项目的 GPL/BSD/Apache 许可提供
对应源码/许可；该 recovery 镜像本身不在本仓库。

### 4.2 Fedora 侧传感器/相机用户态

| 项目 | 版本/来源 | 许可 | 用途 |
|---|---|---|---|
| libssc | 0.4.4，Codeberg `DylanVanAssche/libssc` | GPL-3.0 | SSC QMI/GI 库；`mojito-sensors` 通过 GI 使用 |
| hexagonrpc | 0.5.0，`linux-msm/hexagonrpc` | GPL-3.0 | `hexagonrpcd` 提供 HexagonFS |
| iio-sensor-proxy | 3.9，GitLab `hadess/iio-sensor-proxy` | GPL-3.0 | SSC 后端；`repro/sensors/iio-sensor-proxy-ssc-claim.patch` 也是 GPL-3.0 |
| libcamera | 0.7.2，`libcamera-org/libcamera` | LGPL-2.1-or-later（核心；IPA 模块各自许可） | 相机；`repro/camera/*.patch` 随上游许可 |

这些库/守护进程不随本仓库分发源码或二进制；仓库只带构建说明和补丁。
`repro/sensors/mojito-sensors.py`、`mojito-sensorsctl.py` 和
`repro/uefi/...` 中的项目自有代码按本仓库 GPL-2.0。

内核补丁与未跟踪源在 `repro/kernel/`（GPL-2.0）；Fedora `/etc` 子集在
`repro/fedora/`，不含厂商固件、序列号、蓝牙地址或 Wi-Fi 身份数据。

## 5. 工具与构建依赖（不随本仓库分发）

| 项目 | 许可 | 用途 |
|---|---|---|
| AOSP `mkbootimg`（经 Mu-Silicium `Resources/Scripts`） | Apache-2.0 | 生成 boot 镜像 |
| AOSP `unpack_bootimg.py`（`tools/unpack_bootimg.py`） | Apache-2.0 | 从 YARP v7 boot 镜像解出 ramdisk（initramfs 生成器） |
| `tools/lz4legacy.py`（作者实现） | 随项目 | 纯 Python LZ4 legacy ramdisk 解码，无外部依赖 |
| `bkerler/edl` | GPL-3.0 | 9008 EDL 恢复 |
| TWRP 工具链 / AOSP clang r522817 预编译 | 各自许可 | 交叉编译（选择器、Shim、产品 FD） |
| f2fs-tools `origin/dev` | GPL-2.0 | 128G partial-shrink 的 `fsck.f2fs`/`resize.f2fs` |
| systemd-boot stub（Debian `systemd-boot-efi_262.2-1_arm64.deb`） | LGPL-2.1-or-later | UKI 的 `linuxaa64.efi.stub`（不随仓库分发） |
| Fedora Cloud 45 aarch64 | Fedora 各自许可 | Fedora root 基础镜像（不随仓库分发） |
| Noto CJK（SimpleInit 字体） | OFL-1.1 | 产品 UI 字体（不随仓库分发） |
| wimlib / wimtools、libhivex（hivex） | LGPL-3.0-or-later / LGPL-2.1-or-later | 官方 `boot.wim`/BCD 处理脚本在宿主使用（不随仓库分发） |
| ntfs-3g（`mkntfs`/`ntfscp`） | GPL-2.0 | 生成 9 GiB `win_install` NTFS 镜像（不随仓库分发） |
| osslsigncode | GPL-2.0 | 测试签名相机驱动（不随仓库分发） |
| 7-Zip | LGPL-2.1-or-later | 从 ISO 提取 WIM/启动文件（不随仓库分发） |
| Windows ADK `devcon.exe` | Microsoft 许可 | 在设备上创建 `ROOT\MojitoAudio`/`Root\MojitoCam` 根设备节点（不随仓库分发） |
