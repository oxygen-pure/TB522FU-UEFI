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
| `repro/uefi/mojitoProbePkg/Library/Stage0BootManagerLib/PianoKeys.c` `.h` | `uefi/core/input/PianoKeys.c` `.h`（逐字节相同） | **GPL-2.0-only** |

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
| `arkylin/y900-linux` | 公共分支 `y900/m184-ctty`：旧 origin tip `623188dd0` → 28 commits 到 `759ead12e`（19 个 arkylin、8 个 `Codex <codex@localhost>`、1 个 `y900 <y900@local>`）→ 后续 3 个 `y900 <y900@local>` 提交 `6a4881cb4`/`9891858db`/`eccf7f8cd`（分支 tip）；再叠加 working patch + 未跟踪源 | 主线 7.3 + Y900 板级 DTS/驱动（内核基底） | 树为 GPL-2.0；`sm8750-lenovo-y900-acm.dts` 等 DTS 文件头为 BSD-3-Clause |
| `yeyebbc/tb522fu-debian` | `e77aeae0`（2026-11-16） | 内核补丁栈/config、音频 m4、显示唤醒/挂起台账参考 | GPL-2.0 |
| `linux-msm/audioreach-topology` | `d6bb205a` | 音频拓扑模板（BSD-3-Clause，见 `repro/audio/`） | BSD-3-Clause |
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
| `bkerler/edl` | GPL-3.0 | 9008 EDL 恢复 |
| TWRP 工具链 / AOSP clang r522817 预编译 | 各自许可 | 交叉编译（选择器、Shim、产品 FD） |
| f2fs-tools `origin/dev` | GPL-2.0 | 128G partial-shrink 的 `fsck.f2fs`/`resize.f2fs` |
| systemd-boot stub（Debian `systemd-boot-efi_262.2-1_arm64.deb`） | LGPL-2.1-or-later | UKI 的 `linuxaa64.efi.stub`（不随仓库分发） |
| Fedora Cloud 45 aarch64 | Fedora 各自许可 | Fedora root 基础镜像（不随仓库分发） |
| Noto CJK（SimpleInit 字体） | OFL-1.1 | 产品 UI 字体（不随仓库分发） |
