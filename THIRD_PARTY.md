# 第三方来源与许可

## Project SunUEFI

来源：`https://github.com/slwyts/Project-SunUEFI`，pinned 提交 `cb9518dffce62383e8217e84f4fcc544250e0f05`（2026-12-05）；
其 Mu-Silicium 子模块为 `8471e47f5248ebbffc2e6196b683204163efe155`。

| 本仓库文件 | 原路径 | 许可 |
|---|---|---|
| `tools/mojito_bootselect/BootSelect.c` `.h` | `uefi/handoff/bootselect/` | BSD-2-Clause-Patent |
| `tools/mojito_bootselect/BootRequest.c` `.h` | 同上 | BSD-2-Clause-Patent |
| `tools/mojito_bootselect/EarlySplash.c` | 同上（已按 mojito 3840×2560 适配） | BSD-2-Clause-Patent |
| `tools/mojito_bootselect/EarlyTrace.h` | 同上 | BSD-2-Clause-Patent |
| `tools/mojito_bootselect/EarlyMmio.S` | 同上 | BSD-2-Clause-Patent |
| `tools/mojito_bootselect/EarlyKeys.c` `.h` | 同上 | **GPL-2.0-only** |

选择器通过对 SunUEFI 树的本地引用构建（`ProductSplash.c` / `ProductSplashAssets.h`，
BSD-2-Clause-Patent），这两份文件不复制进本仓库，构建时从 `SUNUEFI_ROOT` 读取。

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
| `arkylin/y900-linux` | 基底 `759ead12e`；本地 `6a4881cb4`/`9891858db`/`eccf7f8cd` + working patch + 未跟踪源 | 主线 7.3 + Y900 板级 DTS/驱动（内核基底） | GPL-2.0 |
| `yeyebbc/tb522fu-debian` | `e77aeae0`（2026-11-16） | 内核补丁栈/config、音频 m4、显示唤醒/挂起台账参考 | GPL-2.0 |
| `linux-msm/audioreach-topology` | `d6bb205a` | 音频拓扑模板（BSD-3-Clause，见 `repro/audio/`） | BSD-3-Clause |
| SunUEFI 的 Linux 上游 | 见其 `docs/devel/upstreams.md` | linux-piano / debian-piano / piano-firmware / piano-sensors 等（参考） | 见各自仓库 |

内核补丁与未跟踪源在 `repro/kernel/`（GPL-2.0）；Fedora `/etc` 子集在
`repro/fedora/`，不含厂商固件、序列号、蓝牙地址或 Wi-Fi 身份数据。

## 5. 工具与构建依赖（不随本仓库分发）

| 项目 | 许可 | 用途 |
|---|---|---|
| AOSP `mkbootimg`（经 Mu-Silicium `Resources/Scripts`） | Apache-2.0 | 生成 boot 镜像 |
| `bkerler/edl` | GPL-3.0 | 9008 EDL 恢复 |
| TWRP / AOSP clang 预编译工具链 | 各自许可 | 交叉编译（选择器、Shim、产品 FD） |
