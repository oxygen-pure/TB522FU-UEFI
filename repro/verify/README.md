# 验证清单

> **2026-12-31 审计状态：下方“作者机镜像哈希 / 最小验证 / clean-room 清单”主体是
> 2026-12-07 至 2026-12-16 的 Fedora clean-room 历史记录，其中 318G `/data`、
> 128G/48G root、Windows 71G、默认 Android 等数字均已过时。** 当前标准入口与
> 最新状态见：[项目状态](../../docs/status.md)、[WOA cleanroom 26300](../woa/cleanroom-26300/README.md)、
> [Fedora RUNBOOK](../RUNBOOK.md) 与 [可复现性审计](../../docs/审计-2026-12-31-可复现性.md)。

## 当前布局与快速验证（2027-01-02 攻坚 4 里程碑）

- 方案 A（三系统参考）：16 `userdata` 128 GiB / 17 `sunuefi_root` 24 GiB /
  18 `sunuefi_esp` 1 GiB / 19 `win_install` 9 GiB / 20 MSR / 21 `Windows` ~285 GiB；
  GPT BIT1 在 19/21。
- 方案 B（当前主用，纯 WOA）：1–15 平台分区；16 `sunuefi_esp` 1 GiB /
  17 `win_install` 9 GiB / 18 MSR / 19 `Windows` 436.984 GiB；GPT BIT1 在 17/19。
- 固件：cleanroom 基线 **acpi221**；作者机当前运行 **acpi230/seq=230**（在 acpi229
  WCN0 `GIC_SPI 141`→GSIV 173 中断 + `Pptt.aslc` 基础上完成 HT4：静态 `GPU0`、
  移除 UEFI GPU ZAP/ADSP/144 Hz 预初始化；DWC3 保留 UEFI 交接，Hibernate 未实现；
  指纹见 `repro/uefi/stages/woa-acpi230-ht4-win-ownership.md`，FD `38a1b95d…`/
  target1 `c2f1a97e…`/zero `50d569d9…`；acpi229 历史 `83cdda43…`；acpi228 EBS
  诊断保留，`MojitoEbsBoot/Diag/Raw` 仅当前启动可读，跨启动持久化受只读存储限制未实现）。
- 当前 WOA 栈（2027-01-02 攻坚 4）：`mojito_batt` **0.9.2.4**（`DriverBuild=0x0924`，
  `C:\Windows\System32\drivers\mojito_batt_0924.sys` 69,656 B `92fca85e…`，INF
  `3fbb080d…`；Windows `mojito_adsp.c/.S` 加载 68 个本机原厂 ADSP 文件，
  `AdspLoadStatus=0`、DTB Retries=1/Main≈89；S0ix 506 11:03:51→507 11:04:33 约
  42 s 复测通过后 GPU ZAP/ADSP/144/电池/link 正常）、
  `mojito_touch` 1.3.29.0（`oem69.inf`，`3f680faf…`）、
  **`qcom_gpu` v3 27.1.2.8（`oem97.inf`，signed sys 335,904 B `0a6f6110…`，
  unsigned 334,336 B `5fceda18…`，INF 8,767 B `56a43e0d…`；KMD 内 `mojito_zap.c`
  完成 GPU ZAP：`ErhaiGpuZapDiag` Stage=7 Status=0 Retries=1 Cpu=7；官方 v3 211 UMD
  `96f7748c…`/GL `03461a06…`/Vulkan `d0f3bbfc…`/D3D12 `82fd86cf…`；本机原厂
  `vpu35_4v.mbn` 2,409,160 B `58202226…` 与 `gen80000_zap.mbn`
  `80eeed4d…`）**、
  **`mojito_refresh` v3 状态/笔时序变体（unsigned 17,944 B `223ad2da…`、实机签名体 `cd2c1021…`）**
  （`mojito_refresh_diag.c`；旧 137 hook-only 18,456 B `4e92988d…` 仅用于 137 回滚）、
  `MojitoRefreshApply` 18,944 B `0bd2008c…`、
  `MojitoControlCenter.dll` 238,592 B `5655CF89…`、
  `mojito_bl` 12,304 B `82d9bffd…`、`mojito_pen` 21,016 B `8d94060d…`、
  `mojito_link` **25,600 B `1b845590…`**（2027-01-01 健壮性版）、`nxbt` 0.2.1、
  `qcom_wlan` **26.12.19.37**（`oem89.inf`；421,392 B `34f697a2…`，ACPI WCN0 中断事件驱动：`IntVector=2048`、`UseInterrupt=1`、`JoinAuthorized=1`、`IsrSpurious=0`，未关联 10 ms / 已授权 1000 ms 兜底）、
  `mojito_sensors` 1.0.0.8（`oem68.inf`）、`HiberbootEnabled=0`（禁用快速
  启动，避免假关机/整夜耗电；`configure_cleanroom.ps1` 写入；2027-01-02 实测
  点关机过夜电量与关机前基本一致）；`bootlog Yes`
  已启用（BCD 备份 `C:\ProgramData\MojitoDiag\boot\bcd_backup_20270101-205142.bcd`）。
- 当前设备活动显示 3840×2560@144 Hz（`RefreshRate/BaseRefreshRate=144/144`；
  v3 原生五档 30/60/90/120/144 已实测），亮度 40、`mojito_bl Raw=509`、
  `PrimaryErrors=SecondaryErrors=0`、`SemValid=1`；常驻任务 **`MojitoBootWatch`** /
  `MojitoPen` / `MojitoRefreshRestore` / `MojitoSensorsLive` / `MojitoWiFiWatch`。
  （旧 31.2/`oem72` 的 `42bbf24f…`/`96a0f375…` 为历史记录。）
- WOA 验证命令：`check_cleanroom.ps1`（只读，含 GPU-STACK/bootlog/BootWatch）、
  `repro/woa/gpu/v3/verify_v3_gpu.ps1`（只读；默认断言 `27.1.2.8`；PnP/驱动/
  MjtRefresh 硬件档位/DWM/触控/笔/背光/内存/GPU PerfStats）、
  `repro/woa/gpu/v3/probes/`（D3D11 `gpubench`、D3D12 `d3d12mini`、Vulkan
  `vkmini`）、`repro/woa/sensors-win/scripts/verify_sensors.ps1` 与
  `repro/uefi/tools/read_ebsdiag.ps1`；详见
  [cleanroom README](../woa/cleanroom-26300/README.md) §1.1/§7/§8 与
  [v3 README](../woa/gpu/v3/README.md)。
- Windows S0 Modern Standby（2026-12-31 首测；2027-01-02 HT4 栈复测）：Idle Timeout/
  短按电源进入 506、电源键退出 507（HT4：506 `11:03:51` → 507 `11:04:33` 约 42 s），
  唤醒后 GPU ZAP Stage 7、ADSP `AdspLoadStatus=0`、144 Hz、电池/link 正常；
  Task Scheduler `WakeToRun` 自动唤醒未生效。**Hibernate/S4 未实现**：无 GPU/ADSP/
  显示 resume 初始化路径，HT4 测试后已 `powercfg /h off`（无 hiberfil），
  `SetSuspendState` 不要用于测 Modern Standby。
- 构建可复现性（作者机 2026-12-31 复核）：`build_all.sh --only battery,refresh,bl,pen`
  在 `/tmp/woa-audit-out` 干净构建通过；`MojitoRefreshApply.exe` 两次构建
  同为 `0bd2008c…`；`mojito_batt` 加 `/Brepro` 后 unsigned 两次同为
  `34d3a82f…`（签名产物随签名时刻变化；HT4 0.9.2.4 构建 69,656 B
  `92fca85e…`/INF `3fbb080d…`）；**v3 27.1.2.8**：`build_v3_kmd.sh`
  `/Brepro` 默认（无 `--fw-copy`）unsigned 334,336 B `5fceda18…`、signed 335,904 B
  `0a6f6110…`，INF 8,767 B `56a43e0d…`；`--fw-copy` 可构建但 INF 哈希不同
  （干净安装用，HT2 待验证）；旧 31.6 `a2d120e4…`/`1ca9cb8b…`/`8f6cf76a…` 与
  31.2 `729fb198…`/`42bbf24f…` 为历史。`build_diag.sh` unsigned 两次同为
  `223ad2da…`（17,944 B；实机签名体 `cd2c1021…`）；`gpu/v3/verify_v3_gpu.ps1` 与
  `make_catalog.ps1` 已实机只读/临时目录验证；其余驱动源码/构建脚本请按各 README。

---

## 历史 clean-room 清单（2026-12-07–16，仅存档；数字与布局已过时）

本目录记录作者机的期望哈希与最小验证命令。复现时把“作者机”列换成
你自己的输入哈希，但**输出**（dual2/Image/ESP/root 大小/双启动）应
一致。

> **⚠️ 128G 提示（2026-12-08 复查）**：128G 方案的 f2fs partial-shrink
> 仍是 WIP。作者机复查**未发现**可归因的数据损坏；此前“实测清零”
> 的警告已撤回。该工具没有安全证明，想保留 Android 数据的人先做完整
> 块级备份。详见
> [`../../docs/警告-128G-userdata-风险.md`](../../docs/警告-128G-userdata-风险.md)。
>
> **2026-12-16 布局更新**：作者机 Fedora root 已为 WOA 从 128 GiB 缩至
> 48 GiB，空闲 80 GiB 已建 19/20/21 号 Windows 分区并离线安装 Windows 11
> （见 `../../docs/WOA-进展.md`）；本清单中的 `128G`、`df -h / = 128G`、
> `/home` 等条目针对 2026-12-16 之前的 128G clean-room 目标，复现当前设备时
> 以 48 GiB root + Windows 分区为准。
>
> **2026-12-22 cleanroom / 2026-12-24 更新**：官方 Windows 11 ARM64 26300
> ISO cleanroom 已完成（现固件 acpi221，Windows 11 Pro 26300 安装到 21 号
> 分区，现网 UBR 10253；驱动栈重装，所有目标 PnP 设备 OK；`mojito_batt`
> 0.9.0.8 + `mojito_sensors` 1.0.0.6 已接入环境光/陀螺仪/加速度计与自动
> 旋转）；当前状态见 [`../../docs/status.md`](../../docs/status.md) 与
> [`../woa/cleanroom-26300/README.md`](../woa/cleanroom-26300/README.md)；
> Windows 传感器验证脚本见
> [`../woa/sensors-win/scripts/verify_sensors.ps1`](../woa/sensors-win/scripts/verify_sensors.ps1)。
> 本页的 WOA/Windows 哈希为历史阶段记录。

## 作者机镜像哈希

| 产物 | sha256（前 16） |
|---|---|
| 原厂 boot_a | `5cc96eae41268d8a` |
| dual2 boot_a（改名前的旧版） | `1a09633de16702bc` |
| dual2 boot_a（2026-12-11 branding，已刷入） | `c94461b6b700155a` |
| 产品 FD（改名前的出货） | `075ee657f91dfca2` |
| 产品 FD（2026-12-11 branding 后，已随 dual2 刷入） | `284308a256333cd1` |
| APP payload（未 branding 构建） | `397046e9749896f6` |
| 128G Image | 38,881,792 B |
| ESP（128G fix，旧） | `a8efcd12f6360299` |
| ESP（救援壳基线，2026-12-13；1 GiB / 4K 扇区 FAT） | `45be411b…` |
| UKI（救援壳基线，2026-12-13；39,014,400 B） | `135de0a8…` |
| UKI（HDR 输出色彩版，2026-12-14 作者机；39,014,400 B） | `a9af752d…` |
| dual2 合体 BOOT（作者机当时设备；100,663,296 B） | `1a09633d…` |
| Fedora root 备份 | 作者机曾生成 `6be2633c18c2864a`（8.28 GB），未随包保留 |
| YARP v7 镜像 | `3a8e2b5ae29758a2` |
| systemd stub | `7c9e61a5b168725e` |

> 2026-12-11 的 branding 只改用户可见的 fastboot/USB 字符串；cleanroom
> 重建的 FD 是 3,145,728 B / `284308a2…`，完整 UEFI-only 产品镜像
> （FD + APP + stock boot 头）是 100,663,296 B / `38cdd730…`；新的 dual2
> 合体镜像（默认 Android）是 100,663,296 B / `c94461b6…`，内嵌 FD
> `284308a2…`、APP `086ba75d…`。**dual2 已在作者机用 EDL 刷入
> `boot_a`，回读哈希一致并进入 Fedora 45；UEFI-only 镜像未刷。**
> `075ee657…` 是改名前的出货 FD，用于对照，不要把两个哈希混用。
> 2026-12-13/15 的救援壳基线：ESP `45be411b…`、UKI `135de0a8…`、
> initramfs `0d7d6121…`（9,267,504 B）、dual2 `1a09633d…`（请求页 target=1）。
> `c94461b6…` 是 Android 默认的同代 dual2 变体。
> 2026-12-14 加入 `hdr-color.patch` 后作者机 UKI 为 `a9af752d…`（含
> regdma DTB）；干净重建因构建路径/时间戳不同，哈希预期会变。

branding 检查（构建后，`SUN` 指向 SunUEFI 树）：

```bash
SUN=/path/to/SunUEFI
grep -a 'SunUEFI-mojito' \
  "$SUN/upstream/Mu-Silicium/Build/mojitoProductPkg/DEBUG_CLANGPDB/AARCH64/PianoProductCore.efi"
# 应命中；再确认旧串不存在：
! grep -a 'SunUEFI-piano\|OKAYpiano-sunuefi' \
  "$SUN/upstream/Mu-Silicium/Build/mojitoProductPkg/DEBUG_CLANGPDB/AARCH64/PianoProductCore.efi"
```

## 最小验证

```bash
# Android
adb shell 'getprop sys.boot_completed; df -h /data | tail -1'
# 期望 1；/data 318G

# Fedora
ssh root@10.42.0.1 'uname -r; df -h /; btrfs filesystem show /; ls /home; du -sh /home/mojito'
# 期望 7.3.0-tb522fu-probe01+；/ 128G；2 devices；/home/mojito 53M

# 相机（libcamera / PipeWire，2026-12-12）
ssh root@10.42.0.1 'systemctl is-active mojito-camera.service; ls -l /dev/dma_heap/system'
ssh root@10.42.0.1 'runuser -u mojito -- env XDG_RUNTIME_DIR=/run/user/1000 \
  cam -l'
# 期望 active；system 为 root:video 0660；cam -l 列出 OV02B10
ssh root@10.42.0.1 'runuser -u mojito -- env XDG_RUNTIME_DIR=/run/user/1000 \
  cam -c1 -C1 --file=/tmp/cam.ppm; ls -l /tmp/cam.ppm'
# 期望 5,731,217 B PPM（1592×1200 RGB）
ssh root@10.42.0.1 'runuser -u mojito -- env XDG_RUNTIME_DIR=/run/user/1000 \
  LIBCAMERA_LOG_LEVELS=IPASoft:DEBUG cam -c1 -C1 --file=/tmp/cam2.ppm 2>&1 \
  | grep -E "gain 1-15.5|Failed to create camera sensor helper"'
# 期望 gain 1-15.5；出现 Failed ... 时按 repro/camera/README.md 装 helper

# 传感器（SSC）
ssh root@10.42.0.1 'systemctl is-active mojito-hexagonrpcd iio-sensor-proxy mojito-sensors'
ssh root@10.42.0.1 'busctl get-property net.hadess.SensorProxy \
  /net/hadess/SensorProxy net.hadess.SensorProxy HasAccelerometer'
ssh root@10.42.0.1 'busctl get-property net.hadess.SensorProxy \
  /net/hadess/SensorProxy net.hadess.SensorProxy LightLevel'
ssh root@10.42.0.1 'busctl get-property net.hadess.SensorProxy \
  /net/hadess/SensorProxy net.hadess.SensorProxy HasProximity'
ssh root@10.42.0.1 'timeout 5 monitor-sensor 2>&1 | head -6'
# 期望三个服务 active；HasAccelerometer=true；LightLevel 非 0；
# HasProximity=true；monitor-sensor 有 accelerometer + ambient light。
# 翻转设备后 AccelerometerOrientation 会变化（初始可能 undefined）。

# gyro / 计步（org.mojito.Sensors D-Bus）
ssh root@10.42.0.1 '/usr/local/bin/mojito-sensorsctl'
# 期望 HasGyroscope=true、GyroscopeX/Y/Z 有数值；
# 拿起设备走十余步，StepCount 应从 0 增长并保持（作者机 16/16）。

# HDR/WCG（只验证信号链；面板颜色不对，验证完关闭）
ssh root@10.42.0.1 'runuser -u mojito -- env XDG_RUNTIME_DIR=/run/user/1000 \
  WAYLAND_DISPLAY=wayland-1 kscreen-doctor -o | \
  grep -E "HDR:|Wide Color Gamut|Color resolution"'
# 期望 HDR: disabled（不是 incapable）、Color resolution range [8; 10]
ssh root@10.42.0.1 'drm_info 2>/dev/null | grep -E "max bpc|Colorspace|HDR_OUTPUT_METADATA"'
# 期望三个属性都存在；HDR 关闭时 Colorspace=Default
# 可选 HDR 检查：kscreen-doctor output.DSI-1.wcg.enable
# output.DSI-1.hdr.enable 后应为 Colorspace=BT2020_RGB、max bpc=10、
# PQ metadata；再用 repro/display/ 的原生 PQ 片源验证灰阶/色块
# （浏览器测试页在 Linux 上无效）。默认保持关闭。

# Android dumpsys sensorservice 为准：有 accel/gyro/light/proximity/step，
# 没有磁力计/指南针。

# 双启动
# 默认 Android；重启，3s 选择页按音量下+电源 → Fedora
```

## 2026-12-12 非破坏性复现（HDR/传感器状态）

从 `759ead12e` 干净 worktree 重跑，不改设备分区/root：

- 补丁顺序：`commits/0001..0003` → `y900-linux-working.patch` →
  `seamless-refresh.patch` → `untracked/` 全部文件 →
  `touch-144-irq-falling.patch` → `hdr-wcg.patch` → `hdr-color.patch`；
  全部
  `git apply --check` 通过。
- initramfs：用 `repro/configs/mojito_ramlinux_initramfs.py` +
  YARP v7 镜像重建，**9,266,636 B，sha256 `30f5c658…`，与作者机逐字节
  一致**。
- dtb 133,568 B（大小一致；哈希 `43ae2b64…` 与作者机不同，构建路径/
  顺序差异）。
- Image **38,881,792 B**；UKI **39,014,400 B**（stub 131,584 B，
  direct-entry 自检通过；哈希与作者机不同，非 bit-reproducible）。
- modules：`make modules` 成功；`msm.ko` **2,098,024 B，
  sha256 `c571cb16…`，与设备上正在运行的模块逐字节一致**
  （模块层 bit-reproducible；设备无需重装即可确认）。
- 干净 `.config` 与作者机 `.config` 只差 `CONFIG_INITRAMFS_SOURCE`
  的临时路径。
- Fedora 配置包：解包后 38 个常规文件与设备 `/etc`/`/usr/local` 逐文件
  sha256 一致，3 个 wants 链接目标一致；本轮发现并修正设备上两处漂移
  （iio retry drop-in 曾为空文件、`mojito-boot-fixes.service` 是旧版），
  修正后全部一致。
- 运行态：`mojito-hexagonrpcd`/`iio-sensor-proxy`/`mojito-sensors`
  均 active；gyro 三轴有值；`StepCount` 17（含实走 16）；
  `kscreen-doctor` 报 `HDR: disabled`（不是 incapable），
  `max bpc=10`、`Colorspace` 枚举含 BT2020、HDR metadata blob 为 0；
  运行中的 msm.ko 即上述 bit-identical 的 `c571cb16…`。
- Fedora root（非破坏，2026-12-12）：现有 btrfs 上新建
  `/repro-fedora-45` subvolume，按 `fedora/packages.txt` 用 dnf
  `--installroot` 重建 **1681 RPM / 约 6.3 GiB**；创建 `mojito`
  (uid/gid 1000, wheel/video/audio/input/render)、应用配置包、
  `make modules_install`（`msm.ko` `c571cb16…`），并在该 root 内重建
  libssc 0.4.4、hexagonrpc 0.5.0、iio-sensor-proxy 3.9（claim 补丁）、
  libcamera 0.7.2（两个补丁，IPA 含 `CameraSensorHelperOv02b10`）。
  `systemctl --root` 显示三个 mojito/iio 服务 enabled；配置包关键文件
  与当前 root 哈希一致。**未改启动项、未启动这份 root**；自定义用户态
  版本一致但哈希不同（构建路径/时间戳），不是 bit-identical。
- **未做**：128G shrink、覆盖式 Fedora root 重装、刷写/双启动复验；
  这些是破坏性步骤，需要清空设备或第二台设备。按复现者自行承担
  数据丢失风险处理。

## 历史 clean-room（2026-12-07 已跑 kernel/UKI/ESP + UEFI）

- 干净目录 + 公开 repro；y900 分支 `y900/m184-ctty`：`759ead12e` +
  `commits/0001..0003`（等价 tip `eccf7f8cd`）+
  `y900-linux-working.patch` + `seamless-refresh.patch` +
  `touch-144-irq-falling.patch` + `hdr-wcg.patch` + `hdr-color.patch` +
  `repro/kernel/untracked/` 全部未跟踪源；
  initramfs 9,266,636 B；Image 38,881,792 B；UKI 39,014,400 B；
  ESP 1 GiB（FAT 4K）。
- 结果：**构建成功**；Image sha256 `b05b0c29…`（2026-12-08 补 zram 后
  重建为 `66729de2…`）与作者机 `72cb5249…` 不同（构建时间戳/UTS/
  绝对路径等非确定性），**不是 bit-reproducible**，功能一致。
- 本轮修复的遗漏：`sm8750-lenovo-y900-camera.dtsi` 等 21 个未跟踪源文件
  已加入 `repro/kernel/untracked/`；第一次 clean-room 因为漏了它们
  在 dtb 处失败。
- UEFI 侧同类遗漏：`mojitoProbePkg`（25 个作者文件）此前只存在于工作树，
  已加入 `repro/uefi/`；`prepare_simpleinit.py` 的 1 行修复也已成补丁。
  出货 product 包里还有 3 处脚本不产出的上机修复（DRAM_01..11、
  cold-HOB 回退、direct-entry 诊断），已成 `repro/uefi/product-bringup.patch`。
- UEFI SimpleInit 腿（2026-12-07）：从干净 simple-init 树按
  pin → 固件补丁 → pump → ui → build 重建成功（26,828,800 B，
  `a6b100a0…`）。出货是 26,824,704 B / `6fcf5ecc…`；再试回退出货树缺少的
  `bootdef.c` include、`uefi_pointer.c` hotplug，并换用出货记录的 Noto CJK
  SC 字体（`a87df318…`），仍得到 26,828,800 B（哈希变、尺寸不变）。
  **4 KiB 差异根因未定位，APP 尚未逐字节复现**；干净序列是规范路径，
  功能待上机确认。
- UEFI product 腿（作者机同树）：用 `repro/uefi/mojitoProbePkg` 重新生成
  product 包（SimpleInit 摘要 `6fcf5ecc…`）并打 `product-bringup.patch`，
  `DeviceBuild.py build` 成功。FD 与出货 `075ee657…` 的差异只有
  **7 个字节**（`Dec 6 2026`/`06:24:53` 的编译日期时间字符串），其余
  3 MiB 逐字节一致；product 源与出货包一致（仅少一个 `.orig` 备份）。
- UEFI clean-room（2026-12-07，fresh clone `cb9518d` + 全部 pin + 本地
  设备 dump）：按 `repro/uefi/README.md` 的顺序
  （子模块 → 固件补丁 → probe → foundation → handoff/pump/ui/nv →
  SimpleInit → product prepare → 协议头 → bring-up patch → DeviceBuild）
  **全链路成功**。SimpleInit 26,828,800 B / `4d919aa6…`；FD
  3,145,728 B / `ca17c08b…`。作者机干净构建是 `a6b100a0…`；差异来自
  二进制里嵌入的绝对构建路径（clean SimpleInit 有 31 处
  `cleanroom/uefi/sun`），不是源差异；product 源只差生成的 SimpleInit
  摘要和 `PianoExt4Lib.inf` 的绝对路径。与出货 FD `075ee657…` 字节差
  851,511（路径/摘要/时间戳），尺寸一致。**结论：构建可复现、尺寸可
  复现；跨机器的字节不可复现（CLANGDWARF 带 -g 嵌入绝对路径）。**
- 本轮 clean-room 发现并补进 README 的遗漏：
  `prepare_product_handoff.py apply` / `prepare_nv_runtime_guard.py apply`、
  `simple-init/libs/freetype`、Mu-Silicium 的 5 个子模块、Mu_Basecore 的
  6 个子模块、`PianoNvReady.h`/`PianoRawPartitionWrite.h` 两个协议头、
  Stuart 外部依赖（`Mu-Basetools`/`mu_nasm`/`onecrypto-bin`）。
- Audio：`TB522FU.m4` 已找回（`tb522fu-debian` `e77aeae`
  `configs/audio/`，已放 `repro/audio/tb522fu-m4/`）；用 m4 展开 +
  `alsatplg -c` 重建的 `TB522FU-tplg.bin` 与出货逐字节一致
  （`87ab7a2b…`）。`decoded.conf` 不能反编译，仅作阅读。
- **2026-12-08 追加**：内核 fragment 原先缺 `CONFIG_ZRAM=m`/
  `CONFIG_ZSMALLOC=m`（只在作者机 `.config` 里），clean-room 内核会没有
  zram。已补进 `repro/configs/linux-mojito.fragment` 并用它重建
  clean-room 内核：`CONFIG_ZRAM=m`/`CONFIG_ZSMALLOC=m` 已确认，Image
  仍是 38,881,792 B（sha256 `66729de2…`）；与上一次 clean-room 的
  `b05b0c29…` 差异来自重建时间戳（zram 是模块，不改 Image 尺寸）。
- **模块没进 clean-room**：Wi-Fi/蓝牙/音频/GPU/zram 都是 `=m`，运行时
  需要把 `make modules_install` 装到 Fedora root 的
  `/lib/modules/<ver>/`；clean-room 只验证了内核配置与 Image，没有重装/
  安装模块树，作者机的模块来自作者构建。完整 Fedora 复现时必须在 §7
  补这一步。
- **会话/tty2**：`mojito-boot-fixes.timer`（120s）在图形会话起来后重启
  logind，`plasmalogin` 的 `Relogin=true` 会再开一个 autologin 落到
  tty2，抢走 VT/DRM，屏幕变成启动控制台。`repro/fedora/` 已修正
  （删 timer、service 提前到 plasmalogin 之前、`Relogin=false`）；
  作者机禁用 timer + `Relogin=false`。
- **外设/开机速度不在 clean-room 范围**：Wi-Fi、蓝牙、六扬声器依赖设备
  固件和 Fedora root 的 UCM/服务配置；10.6 秒开机是作者机 Fedora 的
  实测。clean-room 只验证了内核驱动编译，没有重装 Fedora/固件，不能
  宣称“外设已复现”。
- 仍未做：Fedora root/128G 的 clean-room 重装（需要清空设备或第二台
  设备）、外设/开机速度的 clean-room 复验、双启动的实机复验；按清单继续。

## clean-room 清单

- [x] 干净 checkout + 全部 pin（kernel + UEFI）。
- [x] 设备 dump 就位并记录哈希（`uefi_a`、xbl-config、FDT、触摸固件）。
- [x] UEFI FD/APP 构建成功，尺寸一致；哈希因绝对路径/时间戳不同
      （**非 bit-identical**，属预期）。
- [x] Image/UKI/ESP 构建成功，尺寸一致；哈希不同（同上）。
- [x] zram/zsmalloc 补进 fragment 并重建 clean-room 配置（Image 38,881,792 B）。
- [ ] 模块 `make modules_install` 到 Fedora root + Wi-Fi/蓝牙/音频/GPU
      运行时复验。
- [ ] 相机应用层（libcamera/PipeWire）clean-room 复验；当前是作者机
      实测，配置已进 `repro/fedora/fedora-configs.tar.gz`。
- [ ] 传感器 SSC（accel/orientation/light）clean-room 复验；需要
      libssc/hexagonrpcd 构建、带 SSC 的 iio-sensor-proxy，以及从
      自己设备提取 vendor/persist 配置（`repro/sensors/`）。
- [ ] Fedora root 128G、`/home`、sshd（需清空或第二台设备；
      partial-shrink 是 WIP、未证明无损，见页首提示）。
- [ ] 双启动 + Android 数据的实机复验。
- [x] 把结果写进本文件；对外只宣称“构建/尺寸可复现”，不宣称
      “逐字节可复现”。
