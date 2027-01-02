# 官方 Windows 11 ARM64 26300 ISO cleanroom（TB522FU / mojito）

**状态：2026-12-24 第三轮纯 9008 实测完成（A 方案 128G/24G/~285G；2026-12-28 B 方案为主用路径并复测，之后项目状态见
[`docs/status.md`](../../../docs/status.md)）。方案 A/B 共用同一套构建/部署/配置
自动化（`build_all.sh` + `cleanroom-26300/src/*`），最新 WOA 特性只维护一份；
B 为主路径，A 通过 `--plan a` / `LAYOUT_PLAN=a` 及对应 ESP/boot_a/Fedora 镜像复现。**

> **2027-01-02 攻坚 4 同步说明**：cleanroom 默认脚本仍以 137 GPU 栈为基线；
> 作者机当前状态为 **v3 GPU overlay + HT4**（UEFI acpi230/seq=230，`qcom_gpu
> 27.1.2.8`/`oem97.inf` KMD 内 ZAP 认证 + 官方 v3 211 UMD + 本机原厂
> `vpu35_4v.mbn` + `mojito_refresh_diag` 144 持久化；`mojito_batt 0.9.2.4`
> Windows ADSP 加载 68 文件；`qcom_wlan 26.12.19.37`/`oem89.inf`（WCN0 GSIV 173
> 中断）+ `HiberbootEnabled=0` + `MojitoBootWatch`；S0ix 506/507 已复测）。
> `stage_external.sh --gpu-v3-zip` 可把 `build_v3_kmd.sh` 产物接入 cleanroom
> （写 `deploy/GPU-STACK.txt=stack=v3`；`--gpu-fw` 必须含原厂签名
> `gen80000_zap.mbn` 并覆盖 `pkg_gpu/gen80000_zap.mbn`），新增
> `--adsp-fw <dir>` 校验并复制 68 个本机原厂 ADSP 文件到
> `deploy/firmware/mojito_adsp`（`install_all.ps1` 复制到
> `drivers\mojito_adsp`）；`install_all.ps1`/`configure_cleanroom.ps1`
> 自动安装 `mojito_refresh_v3_diag.sys`。**该 v3+HT4 cleanroom 组合尚未在
> 全新 9008 cleanroom 完整实机重跑**（已列入攻坚 2，详见 `../gpu/v3/README.md`）。

> **2026-12-24 B 方案（纯 WOA）纯 9008 实测通过**：先用 9008 QFIL 076 全量包恢复
> stock GPT/平台分区/LUN1–5 固件，再从刚恢复的纯 stock GPT 生成**连续**的 B 布局：
> 1–15 平台分区保留、16 `sunuefi_esp`（1 GiB，固定 GUID）、17 `win_install`
> （9 GiB）、18 MSR、19 `Windows`（**436.984 GiB**），20–32 槽清空；不再使用
> 带空槽的 18/19/20/21 槽位（空槽会导致 Windows 启动卷映射错位 →
> `INACCESSIBLE_BOOT_DEVICE (0x7B)`）。persist 只删除旧的 `/sunuefi` 配置与
> NVRAM 后回写，官方 26300 ISO 自动完成 WinPE 安装/OOBE、两阶段驱动部署和
> cleanroom 配置；最终 PnP 无错误，传感器、144 Hz 显示、电池 80/75 阈值、音频、
> 蓝牙、前后摄和 Wi‑Fi 全部正常。
> B 方案 UEFI 默认 Windows：内置 SimpleInit 静态配置改为
> `boot.default = "prober-0"`、`boot.timeout = 0`、`boot.uefi_bootmenu = false`，
> linux 项 `show=false/enabled=false`，并同步更新 APPv1 头 SHA256 与 ProductCore
> `SimpleInit` digest/FD（实测 `boot_a` `189cd784…`、FD `c43b6b24…`、SimpleInit
> `9ae2e6ba…`）。不能只靠 persist 里的配置：只读 ext4 上 SimpleInit 的
> `FILE_FLAG_CREATE` 会触发 `EROFS`（日志 `fs: open ... Read-only file system`）。
> `gpt_resize_win.py --plan b` 现直接从 stock 076 GPT 构建紧凑布局；
> `edl_backup.sh` 会按主/备 GPT 头动态读取 stock 的备份入口表 LBA。

> **2026-12-25 标准化更新**：新增 `repro/woa/build_all.sh` 与
> `repro/woa/cleanroom-26300/src/{stage_external.sh,prepare_cleanroom_media.sh,install_all.ps1,configure_cleanroom.ps1,check_cleanroom.ps1}`、
> `repro/woa/wcn/scripts/wifi_watch.ps1`，把“驱动构建 → 外部输入 staging →
> 介质/ESP 组装 → 两阶段部署 → post-install 配置/检查”串成标准流程。
> 下面 §2–§6 的手工命令保留作为原理说明与兜底；两条路径等价。
> 上述标准化脚本已完成离线校验（构建/staging/WIM-ESP 组帧/语法）；
> **2026-12-24 第三轮纯 9008 实机验证通过**：128 GiB `userdata` / 24 GiB
> Fedora 救援 root / ~285 GiB Windows 布局，`fix_boot_slot.py` 自动执行
> `BOOT_SLOT_OK` 并连续 8 次启动跨过旧 7 次阈值。 只使用官方 consumer ISO
`Windows11_Client_arm64_zh-cn_26300_9457.iso`（SHA-256
`cd573df724862300895d0f5d0836e663756d22cc4e964c752efdc05b4fc09e8b`，8,852,006,912 B）
作为 Windows 镜像/启动文件来源，不依赖 Tiny11/旧 ufs28 WinPE。结果：

- 纯官方 26300 WinPE 在 acpi220 固件下正常启动到 Windows Setup
  （无 UFS 驱动时停在“安装驱动程序以显示硬件”页，属预期）；
- 用官方 26300 启动文件 + 官方 `boot.wim`（仅把 `SYSTEM\Setup\CmdLine` 改为
  `X:\Windows\System32\mjt_init.exe` 并注入 UFS/触摸驱动与安装助手）完成
  Windows 11 专业版（Index 3）到 UFS 21 号分区的 cleanroom 离线安装；
- OOBE 完成、进入桌面、触屏正常、MojitoLink (`1209:8752`) 正常；
- 重装 WOA 驱动栈后所有目标设备 OK（详见“驱动栈部署”与“实测结果”）。

> **关键前提：UEFI 固件必须为 acpi221 或更高（Windows 更新 26100.10248/10251，
> 以及现网 26100.10253，需要第三套 winload/ntoskrnl 布局；acpi220 仅支持
> 6584/9444）。** 官方 26300 的
> `winload.efi`（10.0.26100.9444）布局与旧 WinPE（26100.6584）不同；
> acpi219 的 `EbsMarkerDxe` 只硬编码旧布局，导致官方 WinPE 卡在静态徽标。
> acpi221 同时支持三套 winload/ntoskrnl 布局，详见
> [`../../uefi/stages/woa-acpi221-winload-10248.md`](../../uefi/stages/woa-acpi221-winload-10248.md)
> 与 [`woa-acpi220-winload-26300.md`](../../uefi/stages/woa-acpi220-winload-26300.md)。

## 1. 文件与工具

本目录：

| 文件 | 说明 |
|---|---|
| `src/build_cleanroom_helper.sh` | 给 `repro/woa/ufs-winpe/src/mjt_init.c` 应用 `mjt_init_26300.patch` 并构建 `mjt_init.exe` |
| `src/mjt_init_26300.patch` | 对线上 helper 的 cleanroom 改动：`install.esd→install.wim`、`/Index:1→3`、zh-CN locale、复制/配置 `mojito_link.exe`、状态框文字 |
| `src/patch_cmdline_only.py` | 只把 WinPE `SYSTEM\Setup\CmdLine` 设为 `mjt_init.exe`（不启动触摸服务；官方 WinPE 没有 KMDF/VHF 运行库） |
| `src/patch_winpe_bootwim.sh` | 从官方 `boot.wim` 镜像 2 生成 cleanroom WinPE WIM |
| `src/make_install_img.sh` | 生成 9 GiB 4Kn NTFS `win_install`（内含完整官方 `install.wim`） |
| `src/gpt_resize_win.py` | 布局生成：默认 A 方案重排 16–21（16 `userdata`=128 GiB、17 `sunuefi_root`=24 GiB、19=9 GiB `win_install`、20=MSR、21=Windows≈285 GiB）；`--plan b` 从纯 stock 076 GPT 保留 1–15 并构建连续 16 `sunuefi_esp`/17 `win_install`/18 MSR/19 `Windows`≈437 GiB；输出 `layout.json` |
| `src/fat32_replace_first.py` | 先释放旧簇再替换 ESP 内文件（替换 ~700 MB `boot.wim` 时必需） |
| `src/edl_backup.sh` / `src/edl_flash_cleanroom.sh` | EDL 备份当前 GPT/ESP（可选 persist；纯 stock B 无 `sunuefi_esp`，需 `BACKUP_ESP=0`）与按 4Kn LBA 写入 cleanroom 布局；`LAYOUT_PLAN=b ESP_IMG=... PERSIST_IMG=...` 支持纯 WOA B 方案 |
| `src/fix_boot_slot.py` | 重置 LUN4 GPT 的 Android A/B 槽属性：`boot_a` 标记 active+successful+最大重试，核心/备份 GPT CRC 一并重算 |
| `src/prepare_cleanroom_media.sh` | 从官方 ISO 一键生成 WinPE WIM、9 GiB install 镜像并组装 helper ESP（`ESP_BACKUP` 克隆现有 A 方案 ESP，或 `ESP_FRESH=1` 新建纯 B ESP；`LAYOUT_PLAN=a|b` 决定 helper 分区号；自动修复 4Kn FAT 目录/长文件名） |
| `src/stage_external.sh` | 把 Erhai 参考驱动、设备固件、补丁后的 `qcom_sensors.exe` 与 `devcon.exe` 放入 `build_all.sh` 的 deploy 树；`--gpu-v3-zip` 可接入 v3 GPU 包并写 `GPU-STACK.txt=stack=v3`（`--gpu-fw` 必带原厂 `gen80000_zap.mbn`）；`--adsp-fw <dir>` 校验/复制 68 个 ADSP 文件到 `deploy/firmware/mojito_adsp` |
| `src/install_all.ps1` | 两阶段部署：Stage（证书/固件/catalog/DriverStore/kernel service）→ 重启 → Devices（root 设备/QcomSensors/MojitoSensorsLive）；按 `GPU-STACK.txt` 选择 137 hook 或 v3 diag 刷新驱动 |
| `src/configure_cleanroom.ps1` / `src/check_cleanroom.ps1` | post-install 配置（nxbt/WLAN/定位/Wi‑Fi 抑制/watch/充电阈值参数/USB 选择性暂停 AC/DC 禁用（USB-C 扩展坞 Host 稳定性）/**禁用快速启动 `HiberbootEnabled=0`（避免本机假关机/整夜耗电；2027-01-01 实测）**/`MojitoBootWatch` 启动/重启/link 取证任务（`-SkipBootWatch` 可关闭，见 `../diagnostics/README.md`）/`mojito_refresh` 服务并清理旧 UI；v3 stack 自动替换 diag 驱动）与只读检查（输出 `FastStartup HiberbootEnabled=...`、`MojitoBootWatch`、`GPU-STACK`/`bootlog` 与最新取证目录） |
| `src/edl_flash_cleanroom.sh` | EDL 刷写 GPT/ESP/win_install；**必须 `CONFIRM_FLASH=1`**，先完整 preflight（GPT 备份、ESP 1GiB、win_install 9GiB、可选的 boot_a/Fedora/persist）再写设备，旧 `boot_a_before.img` 自动轮转；可选 `FLASH_BOOT_A=1 BOOT_IMG=...` 备份并回读校验 `boot_a` |
| `../../woa/build_all.sh` | 构建全部自写驱动/工具，产出 `deploy/`（设备部署树）与 `stage/`（WinPE helper 输入） |

宿主工具：`7z`、`wimlib-imagex`（wimtools + libwim15t64）、`libhivex0`（供
`patch_cmdline_only.py` / `patch_bcd.py` 或直接使用 `hivexsh`）、ntfs-3g
（`mkntfs`、`ntfscp`）、`dosfstools`（`mkfs.vfat`，仅 `ESP_FRESH=1` 新建纯 B
ESP 时需要）、`openssl`（`build_all.sh` 生成 `deploy/certs/mjt.pfx`，缺它
设备端 catalog 重签会失败）、`git`/`curl`/`unzip`（获取 Erhai 源码/v3 包时
按需）、Python 3；设备操作沿用仓库 `tools/edl.sh`（需自备 bkerler/edl
源码与 programmer，见 `tools/README.md`）与 `tools/fat32.py`（已支持 4Kn FAT
的 mkdir/add/copy-tree）。构建驱动另需 `clang-19`/`lld-link`/`llvm-dlltool`、
WDK/SDK（见 `../touch-winpe/src/setup_sdk.sh`）与 `osslsigncode`；默认 WOA
工具链为 `twrp/prebuilts/clang/host/linux-x86/clang-r530567/bin`（可用
`CLANG_BIN` 覆盖；仓库不分发 clang，需自行按 AOSP 预编译包获取同版本）；
在线 catalog/传感器补丁另需 Python `asn1crypto`、`cryptography`、`pefile`；
`mojitolink.py` 需 `pyusb`（建议用 venv）。

### 1.1 标准流程（2026-12-25 起）

> **第 0 步（9008 入口与 QFIL 076 原厂基线）**：本流程从“设备已在 9008”开始；
> 进入 9008、纯 076 QFIL 全量恢复（含纯 stock GPT 备份读取）的标准手工步骤见
> [`docs/WOA-预9008与QFIL-076标准流程.md`](../../../docs/WOA-预9008与QFIL-076标准流程.md)。
> 纯 B 方案请先按该文档 §2 做 QFIL 076、§3 读 stock GPT，再从本文 §3.1 继续。

前提：**方案 A** 需已完成 UEFI/Fedora 基线（24 GiB Fedora 救援 root、ESP 含 `/FW`/UKI 备份，见 [`../../RUNBOOK.md`](../../RUNBOOK.md)）；**方案 B** 从纯 stock 076（9008 QFIL 恢复后）直接开始，不要求已有 Fedora 基线或 ESP 备份。两种方案都需合法取得 Erhai 参考包 + 本机 stock 固件 dump。

```bash
KIT=/path/to/TB522FU-UEFI
YARP_ROOT=/path/to/YARP
OUT=/path/to/woa-out
WORK=/path/to/cleanroom-work

# 1) 构建自写驱动/工具（含开源 qcom_wlan 26.12.19.37、nxbt 0.2.1），产出 deploy/ 与 stage/
#    控制中心是 Windows-only WinUI 构建：先按 ../control-center/README.md 在 Windows
#    dotnet publish；把输出目录给 CONTROL_CENTER_OUT（或放 $OUT/control-center）。
#    方案 A 用默认 HELPER_PLAN=a；方案 B 用 HELPER_PLAN=b 并传 SDK_PKG 构建 B helper。
#    证书缺失时 build_all 自动生成 $OUT/certs/mjt.{crt,key}（helper 会嵌入同一证书）。
HELPER_PLAN=b SDK_PKG="$SDK_PKG" \
CONTROL_CENTER_OUT=/path/to/control-center-publish-out \
  bash "$KIT/repro/woa/build_all.sh" "$YARP_ROOT" "$OUT"

# 1b) （当前作者机里程碑，v3 GPU 栈；只复现 137 cleanroom 基线可跳过）
#     按 ../gpu/v3/README.md §2 生成 v3 包：需要 pinned Erhai 源码 df4d7bd…、
#     官方 v3 包 Erhai-WoA-Drivers-Standard-1226-1942.zip（fc85b90c…）和本机
#     原厂 super_7.img /firmware/vpu35_4v.mbn（58202226…）：
#     bash "$KIT/repro/woa/gpu/v3/build_v3_kmd.sh" "$YARP_ROOT" "$WORK/gpu_v3" \
#       --erhai-src /path/to/erhai-woa --erhai-pkg /path/to/Erhai-WoA-Drivers-Standard-1226-1942.zip \
#       --vpu-fw "$YARP_ROOT/private/linux/iris-overlay/vpu35_p4.mbn"
#     当前实机 oem97 包不加 --fw-copy；全新干净安装建议加 --fw-copy（INF 不同）。
#     当前默认版本 27.1.2.8（KMD 内含 mojito_zap.c，需同时放入原厂 gen80000_zap.mbn）。

# 2) 放入外部输入（Erhai 包、本机固件、补丁后的 qcom_sensors.exe、devcon）
bash "$KIT/repro/woa/cleanroom-26300/src/stage_external.sh" "$OUT/deploy" \
  --erhai-pack /path/to/ErhaiPack \
  --gpu-fw /path/to/gpu-fw --adsp-fw /path/to/adsp-fw \
  --wcn-fw /path/to/wcn-fw --bt-fw /path/to/bt-fw \
  --sensors-exe /path/to/qcom_sensors_min.exe --devcon /path/to/devcon.exe
#    --sensors-exe 必须是“精简配置”补丁版（约 7 个 pakala_* 配置）；全量配置版
#    会加载本机不存在的 och1909/lps22df 等传感器并使 ADSP sensor PD 冻结，
#    stage_external.sh 会按已知哈希和嵌入 och1909 字符串拒绝（详见 §传感器说明）。
#    当前 v3+HT4 状态：追加 --gpu-v3-zip "$WORK/gpu_v3/gpu_v3_pkg.zip"（跳过 Erhai 137
#    pkg_gpu 补丁并写 GPU-STACK.txt=stack=v3；--gpu-fw 必带本机原厂签名
#    gen80000_zap.mbn，拒绝 Erhai 版 c67fa4d6…，并覆盖 pkg_gpu/gen80000_zap.mbn）；
#    --adsp-fw 校验并复制 68 个原厂 ADSP 文件到 deploy/firmware/mojito_adsp；
#    137 基线不要加 --gpu-v3-zip。stage_external 会保留 build_all 的开源 pkg_wlan。

# 3) 备份当前 GPT/ESP；用官方 ISO 生成 WIM、win_install 与 helper ESP
#    方案 A（已有 ESP 备份）：
YARP_ROOT="$YARP_ROOT" WORK="$WORK" \
  bash "$KIT/repro/woa/cleanroom-26300/src/edl_backup.sh"
STAGE="$OUT/stage" ESP_BACKUP="$WORK/backup/esp_current.img" LAYOUT_PLAN=a \
  bash "$KIT/repro/woa/cleanroom-26300/src/prepare_cleanroom_media.sh" \
  /path/to/Windows11_Client_arm64_zh-cn_26300_9457.iso "$WORK"
#    方案 B 纯 stock 没有 sunuefi_esp：备份必须 BACKUP_ESP=0；helper 用
#    ESP_FRESH=1 LAYOUT_PLAN=b（从官方 ISO 新建 1 GiB FAT32 4Kn ESP）。
#    若 build_all 已用 HELPER_PLAN=b 生成 plan B mjt_init.exe，则 prepare 不再
#    需要 SDK_PKG；否则需 SDK_PKG=... 才会重建 plan B helper。
YARP_ROOT="$YARP_ROOT" WORK="$WORK" LAYOUT_PLAN=b BACKUP_ESP=0 \
  bash "$KIT/repro/woa/cleanroom-26300/src/edl_backup.sh"
STAGE="$OUT/stage" ESP_FRESH=1 LAYOUT_PLAN=b \
  bash "$KIT/repro/woa/cleanroom-26300/src/prepare_cleanroom_media.sh" \
  /path/to/Windows11_Client_arm64_zh-cn_26300_9457.iso "$WORK"

# 4) EDL 刷写（设备在 9008；破坏性操作需 CONFIRM_FLASH=1；先刷 acpi221 cleanroom
#    基线合体 BOOT，再写新 GPT/ESP/win_install；方案 A 另加 FEDORA_IMG 与 24G root）
#    当前作者机运行 acpi230/seq=230（HT4：静态 GPU0 + GPU/ADSP/显示所有权迁回
#    Windows；DWC3 保留交接；指纹见 repro/uefi/stages/woa-acpi230-ht4-win-ownership.md）；
#    本次 cleanroom 重跑仍从 acpi221 基线开始。
CONFIRM_FLASH=1 BOOT_IMG=/path/to/wrapped_boot_dual2_acpi221_target1.img FLASH_BOOT_A=1 \
FEDORA_IMG=/path/to/fedora45-lxroot.img \
  YARP_ROOT="$YARP_ROOT" WORK="$WORK" LAYOUT_PLAN=a \
  bash "$KIT/repro/woa/cleanroom-26300/src/edl_flash_cleanroom.sh"
```

重启后按布局启动：**方案 A** 在 SimpleInit 选择“启动 Windows”两次完成 WinPE
离线安装/OOBE；**方案 B** 已内置 `boot.default=prober-0` / `timeout=0` /
无菜单，重启会自动进入 Windows/WinPE，不需要按键选择。进入桌面后通过
MojitoLink 把 `$OUT/deploy` 整体复制到 `C:\Windows\Temp\deploy`，再在管理员
PowerShell 顺序执行：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File C:\Windows\Temp\deploy\scripts\install_all.ps1 -Phase Stage
# 重启 Windows（方案 A 在 SimpleInit 再选一次；方案 B 自动进入），让电池/UCSI/GPU/触摸/SMMU/WLAN/蓝牙/按键绑定
powershell -NoProfile -ExecutionPolicy Bypass -File C:\Windows\Temp\deploy\scripts\install_all.ps1 -Phase Devices
powershell -NoProfile -ExecutionPolicy Bypass -File C:\Windows\Temp\deploy\scripts\configure_cleanroom.ps1
# 必须重启：configure_cleanroom.ps1 会自动安排 DWM dwmredir.dll 补丁（PendingFileRenameOperations）
# 重启后确认 dwmredir.dll 为 e1c06362…，再用 check_cleanroom.ps1 与 sensors-win/scripts/verify_sensors.ps1 验证
# v3 栈（stage_external --gpu-v3-zip）会由 configure_cleanroom 自动装
# mojito_refresh_v3_diag.sys；重启后运行 gpu/v3/verify_v3_gpu.ps1 应输出
# 27.1.2.8 且 V3_VERIFY_OK；首次启动若是 60Hz，用 test_native_refresh.ps1 -Rate 144
# 恢复并持久化（见 gpu/v3/README.md §3.2）。
```

注意：
- **Windows 时钟**：官方 26300 cleanroom 首次启动 RTC 可能仍是 2024 年；在
  `install_all.ps1 -Phase Stage` 前先把系统时间设到当前日期（2026+，可联网校时或
  `Set-Date`），否则证书尚未生效，`Set-AuthenticodeSignature` 会报
  `no signer certificate`，随后 `pnputil` 的驱动包也会被拒。
- **A/B 槽重试计数（2026-12-24 实测）**：自定义 `boot_a` 的 AVB 校验不会通过，原厂 UEFI 每次启动都会扣减
  LUN4 GPT 分区属性里的槽重试计数（`Active Slot _a ... retry count 6→0`），约 7 次启动后
  `boot_a` 被置为 unbootable，下一次开机直接 CrashDump、连 SimpleInit 菜单都不出现。
  `edl_flash_cleanroom.sh` 现在会自动调用 `src/fix_boot_slot.py`，把 `boot_a` 槽属性重置为
  `priority=3/active/max_retry/successful/无 unbootable`（`0x007f…`）并重写主/备 GPT CRC。
  不要只依赖 `edl.py setactiveslot a`：它在槽已 active 时会早退，不会清 unbootable/重试计数。
  2026-12-24 第三轮 9008 全流程已实测：`edl_flash_cleanroom.sh` 自动调用
  `fix_boot_slot.py` 并输出 `BOOT_SLOT_OK`（主/备 `boot_a=0x7f…` 校验通过），随后
  设备连续启动 8 次仍正常进入 Windows/Fedora，未再出现 CrashDump。
- `install_all.ps1` 在 Stage 会把本地用户 `mojito` 设为管理员、密码 `mojito`、永不过期并启用自动登录；
  创建 `mojito_bl`/`mojito_pen`/`mojito_pwr`/`mojito_refresh` 内核服务后会回读校验，
  Devices 阶段会补装 `mojito_touch` 与 `mojito_ucsi`（UCSI 首次启动的 PnP 绑定可能因 ADSP
  未就绪失败，必须 `/install` 补装）。`mojito_pen` 以 `demand` 创建，由登录任务
  `MojitoPen`（助手）在用户会话中启动并采集磁吸充电/触膜手势状态与
  `HidActivity`；`MojitoRefreshRestore` 运行刷新率/电池动态刷新/笔优先自动
  120Hz 助手，`control-center/install.ps1` 会初始化 `BaseRefreshRate`/
  `PenPriority=1` 并立即启动该任务。
- `install_all.ps1 -Phase Stage` 只用 `pnputil /add-driver` 把驱动包放入
  DriverStore，**不对 `mojito_batt.inf` 做 live `/install`**（已知会触发
  秒卡徽标）；驱动在重启时由 PnP 绑定。证书/驱动 catalog 在设备上用
  `New-FileCatalog` + `Set-AuthenticodeSignature`（部署树里的 `certs/mjt.pfx`，
  口令 `mojito`）自动重签，避免 Linux 生成的 catalog 被 Windows 拒绝。
- `stage_external.sh` 默认用 `patch_qcom_gpu_multimode.py`（144v14）、
  `patch_qcom_gpu_idle_timer.py`（跳过 StartDevice 的 0.5 ms timer 请求）和
  `patch_a830_umd_memory.py` 处理 Erhai `pkg_gpu`；`--no-gpu-patch` 可关闭。
  **注意：不加 `--gpu-v3-zip` 时仍是 137 旧栈 cleanroom 默认流程。** 2026-12-31
  作者机迁移到 **v3 GPU 栈 overlay**（Erhai 源码 KMD 27.1.2.8 + KMD 内
  `mojito_zap.c` + 官方 v3 211 UMD + 本机原厂 `vpu35_4v.mbn`/`gen80000_zap.mbn`
  + `mojito_refresh_diag`；`mojito_batt 0.9.2.4` 加载 ADSP）；2027-01-01 起
  `stage_external.sh --gpu-v3-zip` + `GPU-STACK.txt` 已把 v3 接入
  install_all/configure 自动化（选择 diag 刷新驱动），但**该 v3+HT4 cleanroom
  组合尚未在全新 9008 cleanroom 完整重跑**（HT2 待办；作者机当前实机状态
  见 [`../gpu/v3/README.md`](../gpu/v3/README.md)）。
- 仍需自备/不可分发的输入不变：官方 ISO、Erhai 参考包中的 `pkg_smmu`/`pkg_gpu`
  与证书（`pkg_wlan` 已由 `build_all.sh` 从 `repro/woa/wcn/qcom-wlan` 构建，
  不再采用 Erhai 闭源 Wi-Fi；仅当未构建 qcom_wlan 时才 fallback 并告警）、
  本机固件 dump、`devcon.exe`、补丁后的 `qcom_sensors.exe`、预构建的
  WinUI 3 控制中心发布目录；`devcon` 与 `qcom_sensors.exe` 的放置由
  `stage_external.sh` 完成。

不随仓库分发、需自备/自行构建的输入与产物（仓库不提交二进制）：
- `mjt.crt` / `mjt.key` 自签测试证书（`build_all.sh` 在缺失时会自动生成 `$OUT/certs/mjt.{crt,key}`，也可用你自己的证书）；
- `mojito_ufs`（`.inf/.sys/.cat`）、`mojito_touch`（`.inf/.sys/.cat`）、
  `mojito_link.exe` 的构建产物（源码/构建脚本见
  [`../ufs-winpe/README.md`](../ufs-winpe/README.md)、
  [`../touch-hid/README.md`](../touch-hid/README.md)、
  [`../link/README.md`](../link/README.md)）；
- Erhai 参考驱动包中的 `qcom_gpu` / `qcom_smmu` 及其证书（`qcom_wlan` 已由
  `build_all.sh` 构建开源版，不再需要 Erhai 闭源包）、`qcom-gpu` GPU 固件；
  v3 overlay 另需 pinned Erhai 源码 `df4d7bd…`（自行 clone）与官方 v3 包
  `Erhai-WoA-Drivers-Standard-1226-1942.zip`（sha256 `fc85b90c…`）；
- 从本机 stock 固件提取的 WCN7861 Wi-Fi 七件套与 WCN7861 蓝牙固件；
- 自写驱动（由 `build_all.sh` 构建，不随仓库提交二进制）：`mojito_keys` / `mojito_batt` **0.9.2.4**（`DriverBuild=0x0924`；0.9.2.4 Windows ADSP PAS/PIL 加载 + 0.9.0.8 传感器传输 + 0.9.0.9 去伪拔插 + 0.9.1.0 稳定容量遥测/阈值诊断）/ `mojito_ucsi` 0.3.2.0（`2cc371c5…`，角色回调返回 `STATUS_NOT_SUPPORTED`）/
  `mojito_audio` 1.1.0.6 / `mojito_cam` 1.0.0.3 / `mojito_cam_front` 1.0.6.0 /
  `mojito_touch` **1.3.30.3**（`\\.\MojitoTouch` KMDF 控制设备 IOCTL + D0Entry 失败清理 + ACPI TCH0 `_CRS`；`oem20.inf`，`mojito_touch.sys` 307,736 B `274e9312…`；1.3.30.0/1.3.30.1/1.3.30.3 已实测，1.3.30.3 移除控制设备不支持的 device interface 调用，重启后 `ControlInterfaceStatus` 删除/`FrameBad=0`/`FwRecoveryCount=0`/`PenArmAck=3`）/ `mojito_sensors` **1.0.0.8** + `mojito_sensors_live.exe` / `mojito_bl` /
  `mojito_pen` / `mojito_pwr` / `mojito_refresh`（137 默认 hook-only 18,456 B `4e92988d…`；v3 overlay 为 status/笔时序 diag，unsigned 17,944 B `5f9e690b…` / 实机签名体 `c2018731…`（`Reserved[0]` bit0 原生能力））；`mojito_batt` 当前源构建含 UCSI 超时/Ask 失败/GLINK 诊断/STOP-REMOVE FastRPC IRP 清理（作者机 `002e3682…`），`mojito_ucsi` 含重试有界/Stop 支持与角色回调 `STATUS_NOT_SUPPORTED`（作者机 `2cc371c5…`）；
- 充电阈值/刷新率/USB 手动角色/手写笔 UI：`Mojito 控制中心`（WinUI 发布目录按
  `../control-center/README.md` 在 Windows 上发布 `out/`；`MojitoRefreshApply.exe`
  由 `build_all.sh` 的 `refresh` 组件在 Linux 用 clang 交叉构建并自动写入
  `deploy/control-center/`（也可按 README 手动构建覆盖），`MojitoPen` 助手可在 Windows 或
  Linux 上用 .NET 8 `dotnet publish ... -p:EnableWindowsTargeting=true` 发布，
  把 `MojitoPen` 发布目录放到 `out\MojitoPen\` 后一起随 `configure_cleanroom`
  部署；`control-center/install.ps1` 会安装助手、注册 `MojitoPen` 登录任务并
  启动 `MojitoRefreshRestore`）；旧 `repro/woa/battery/charge-limit/`
  仅历史归档，默认不再安装。`MojitoPen` 助手与 `mojito_pen` 驱动细节见
  `../stylus/README.md`、`../stylus/helper/README.md`、`../stylus/pen/README.md`。

## 2. 从官方 ISO 生成 WinPE 安装镜像

以下命令均在 Linux 宿主执行，变量按实际路径设置。

```bash
ISO=Windows11_Client_arm64_zh-cn_26300_9457.iso
WORK=/path/to/cleanroom-work
mkdir -p "$WORK/iso_extract" "$WORK/iso_boot" "$WORK/iso_full" "$WORK/stage"

# 1) 提取官方 WIM 与启动文件
7z x -y -o"$WORK/iso_extract" "$ISO" sources/install.wim sources/boot.wim
7z x -y -o"$WORK/iso_full"  "$ISO" \
  'EFI/Microsoft/Boot' 'boot/boot.sdi'
7z x -y -o"$WORK/iso_boot"  "$ISO" 'efi/boot/bootaa64.efi' \
  'EFI/Microsoft/Boot/bcd' 'EFI/Microsoft/Boot/boot.stl' \
  'EFI/Microsoft/Boot/winsipolicy.p7b' 'EFI/Microsoft/Boot/bootmgr.efi'
# 官方 install.wim: de1c9b5b...（7,864,545,655 B，Index 3=Windows 11 专业版）
# 官方 boot.wim:    d331c473...（700,187,372 B，Index 2=Windows Setup）
# 官方 bootaa64.efi/bootmgfw.efi: fae47d78...；bootmgr.efi: aac2b943...
```

构建 cleanroom helper（与作者机产物同源；时间戳/路径不同哈希可能变化）：

```bash
SDK_PKG=/path/to/sdk/pkg CLANG_BIN=/path/to/clang-19/bin \
  bash repro/woa/cleanroom-26300/src/build_cleanroom_helper.sh "$WORK/stage/mjt_init.exe"
```

在 `stage/` 按以下结构放置文件（`mjt.crt` 为测试证书公钥）：

```text
$WORK/stage/
  mjt_init.exe
  mojito_link.exe
  mojito_ufs/{mojito_ufs.inf,mojito_ufs.cat,mojito_ufs.sys}
  mojito_touch/{mojito_touch.inf,mojito_touch.cat,mojito_touch.sys,mjt.crt}
```

生成 WIM（官方镜像 2 + 替换 `SYSTEM` + 注入 helper/drivers）：

```bash
WIMLIB=wimlib-imagex \
  bash repro/woa/cleanroom-26300/src/patch_winpe_bootwim.sh \
  "$WORK/iso_extract/boot.wim" "$WORK/boot_winpe_cleanroom_26300_v2.wim" "$WORK/stage"
```

作者机实际使用指纹：`mjt_init.exe` 79,872 B
`ae21a1c12508493932ccb3aee67bd4e2484e4e7cfa36755af7e417ee8c1ae649`；
`boot_winpe_cleanroom_26300_v2.wim` 702,852,938 B
`b044b86ad481499ebe16e0c4191e4b2377efeb7dcffcf22c2d85426a026418f8`
（Boot Index 2）。用上面的脚本重新构建 helper 得到同为 79,872 B 的
`mjt_init.exe`（本次验证 sha256 `73934b5f…`）；PE 时间戳/构建路径等
元数据不同，哈希不要求逐字节一致。

官方 BCD 需要打开测试签名/关闭完整性校验才能让 WinPE 加载自签
`mojito_ufs`：

```bash
python3 repro/woa/touch-winpe/src/patch_bcd.py \
  "$WORK/iso_boot/bcd" "$WORK/iso_boot/bcd_patched"
# 作者机产物: 20,480 B sha256 9e6a7046accca7da10e18ae9dd94dbc12760ce3902534dd6b7d399177424ab7f
```

## 3. GPT 与安装介质

推荐布局（2026-12-24 起，`gpt_resize_win.py` 默认值；可 `--userdata-gib` /
`--root-gib` 覆盖）：

| # | 名称 | 默认大小 | 说明 |
|---|---|---|---|
| 16 | `userdata` | **128 GiB** | Android 用户数据（不再占 318G） |
| 17 | `sunuefi_root` | **24 GiB** | Fedora 45 完整 KDE 救援系统（实测占用 8.2 GiB，余量约 15 GiB） |
| 18 | `sunuefi_esp` | 1 GiB | 保持原位置不动（在 Windows 之后） |
| 19 | `win_install` | 9 GiB | 4Kn NTFS 安装镜像载荷（GPT BIT1） |
| 20 | MSR | 16 MiB | Microsoft reserved |
| 21 | `Windows` | 剩余约 **285 GiB** | Windows 11（GPT BIT1） |

清理重建前先用 `edl_backup.sh` 备份当前主/备 GPT 扇区与 ESP；写入前务必
确认备份在位。

```bash
# 备份（设备进 9008 后运行；脚本等待 EDL 最多 30 分钟）
YARP_ROOT=/path/to/YARP WORK="$WORK" \
  bash repro/woa/cleanroom-26300/src/edl_backup.sh

# 生成重排后的 GPT 扇区与 layout.json（16=128G、17=24G、19=9G、20=16M、21≈285G）
python3 repro/woa/cleanroom-26300/src/gpt_resize_win.py \
  --p-hdr "$WORK/backup/p_hdr.bin" --p-ent "$WORK/backup/p_ent.bin" \
  --b-ent "$WORK/backup/b_ent.bin" --b-hdr "$WORK/backup/b_hdr.bin" \
  --outdir "$WORK/gpt_new"

# 9 GiB 4Kn NTFS win_install（内含官方 install.wim）
bash repro/woa/cleanroom-26300/src/make_install_img.sh \
  "$WORK/iso_extract/install.wim" "$WORK/win_install_9g.img"
# 作者机产物 sha256: ab2f963f34b1c9a2c440907a0fd87e2edf9e780ac3319c30e8a944df8ab2ed93
```

### 3.1 B 方案（纯 WOA，从纯 stock 076 GPT）

```bash
# 9008 QFIL 076 整包恢复原厂基线后（设备仍在 9008），动态读取 stock GPT 备份；
# 备份文件放到 $WORK/backup/{p_hdr,p_ent,b_hdr,b_ent}.bin，然后：
# 先为 B 构建 B 分区号 helper ESP（若还没有）：STAGE=$OUT/stage ESP_FRESH=1 \
#   LAYOUT_PLAN=b bash .../prepare_cleanroom_media.sh <ISO> "$WORK"
CONFIRM_FLASH=1 YARP_ROOT=/path/to/YARP WORK="$WORK" LAYOUT_PLAN=b \
FLASH_BOOT_A=1 BOOT_IMG=/path/to/wrapped_boot_b_win.img \
ESP_IMG="$WORK/esp_install_26300_v2.img" \
PERSIST_IMG="$WORK/persist_clean.img" \
  bash repro/woa/cleanroom-26300/src/edl_flash_cleanroom.sh
```

B 布局固定：16 `sunuefi_esp`（123365032..123627175）、17 `win_install`（9 GiB）、
18 MSR（16 MiB）、19 `Windows`（至 123365031，436.984 GiB）；20..32 清空。
`esp_install_26300_v2.img` 内的 WinPE helper 需使用 B 分区号（ESP/win_install/Windows =
diskpart 16/17/19）：用 `LAYOUT_PLAN=b` 构建 `mjt_init.exe`（`build_cleanroom_helper.sh`
内部把 `select partition 18/19/21` 重映射为 16/17/19），纯 stock 起点没有 ESP
备份时用 `ESP_FRESH=1` 从官方 ISO 新建 1 GiB FAT32 4Kn ESP（`prepare_cleanroom_media.sh`
§1.1 第 3 步）；`BOOT_IMG` 需使用默认 `prober-0` Windows 的 `boot_a`（`189cd784…`），否则
SimpleInit 仍按内置默认配置走旧 Linux/菜单。2026-12-24 实测纯净安装后 C: 为
**436.984 GiB**，`check_cleanroom.ps1` 无 BAD 设备、无 PnP 错误。

## 4. 组装 helper ESP

以**当前合并 ESP 的备份**（`backup/esp_current.img`）为底，保留 `/FW`
（ADSP + ZAP 固件）与 `/EFI/BOOT/BOOTAA64.EFI`（Fedora UKI），做以下替换：

```bash
cp "$WORK/backup/esp_current.img" "$WORK/esp_work.img"
python3 repro/woa/cleanroom-26300/src/fat32_replace_first.py \
  "$WORK/esp_work.img" /sources/boot.wim "$WORK/boot_winpe_cleanroom_26300_v2.wim"
python3 repro/woa/cleanroom-26300/src/fat32_replace_first.py \
  "$WORK/esp_work.img" /EFI/Microsoft/Boot/bcd "$WORK/iso_boot/bcd_patched"
# 将官方 26300 的 EFI/Microsoft/Boot 文件（bootmgfw.efi/BOOTMGR.EFI/
# boot.stl/winsipolicy.p7b/fonts/resources 等）复制进 ESP 对应目录；
# bootmgfw.efi 使用官方 bootaa64.efi（fae47d78...），bootmgr.efi 使用官方
# install.wim 内的 bootmgr（aac2b943...）。sources/boot.sdi 保持官方。
```

作者机实测 helper ESP 1 GiB sha256：
`0b05e22d29ab667bf28e38919bc4fadcc1012ec22d5fc25c0f218976ce3996c2`
（`esp_install_26300_v2.img`）。

## 5. 刷写与首次安装

先用 acpi221 合体 BOOT 刷写 `boot_a`（LUN4，EDL），再刷 GPT/ESP/
`win_install`（LUN0，EDL）。所有写入都必须回读校验；`edl_flash_cleanroom.sh`
从 `gpt_new/layout.json` 读取各分区起始 LBA，按 4Kn 写 GPT 主/备表、ESP、
`win_install` 并 reset。**方案 A** 传入 `FEDORA_IMG` 时还会把 Fedora Cloud root 镜像写入
`sunuefi_root`（17 号）起始 LBA 并回读校验 btrfs 超级块；方案 B 没有该分区，不要传 `FEDORA_IMG`。

```bash
CONFIRM_FLASH=1 FEDORA_IMG=/path/to/fedora45-lxroot.img \
YARP_ROOT=/path/to/YARP WORK="$WORK" \
  bash repro/woa/cleanroom-26300/src/edl_flash_cleanroom.sh
```

设备重启后：

1. 方案 A 在 SimpleInit 选择 **启动 Windows**；方案 B 的静态配置
   `boot.default=prober-0` / `timeout=0` / 无菜单，会自动进入 Windows；
2. WinPE 运行 `mjt_init.exe`（官方 26300 内核 + zh-CN 界面），依次
   `diskpart` 分配盘符（19→N、21→W、18→S）、格式化 21 号为 NTFS、
   `dism /Apply-Image /ImageFile:N:\install.wim /Index:3 /ApplyDir:W:\`；
3. 复制/注入 `mojito_ufs`、`mojito_touch` 与测试证书，写 zh-CN
   unattend / `SetupComplete.cmd`、复制 `mojito_link.exe` 并写
   `Services\MojitoLink` 与 USBFN 配置；
4. `bcdboot W:\Windows /s S: /f UEFI` 重建 BCD，写 `TreatAsSystem=1`、
   `testsigning on`、`nointegritychecks on`、`hypervisorlaunchtype off`；
   显示 `mjt cleanroom 26300 INSTALL OK (reboot in 30s)` 后自动重启；
5. 方案 A 再次 SimpleInit 选择 **启动 Windows**；方案 B 自动重启进入 Windows，完成 OOBE 进入桌面。

## 6. 驱动栈部署（到桌面后，通过 MojitoLink）

> **MojitoLink 复现注意（2026-12-25 实机踩坑）**：不要用
> `pnputil /disable-device "ACPI\QCOM0C8B\0"` 测试 USB 角色；它返回 3010，
> 下次重启后 URS 控制器会被禁用，`1209:8752` 不再枚举，需要在设备管理器启用
> `Synopsys USB 3.0 Dual-Role Controller` 才能恢复。`devcon restart` 只返回
> `Requires reboot`，不能替代 `pnputil /restart-device`。若 `mojito_link.log`
> 连续出现 `restart URS timeout`，说明 PnP 重启已卡死，重启 Windows 是可靠
> 恢复方式；详见 [`../link/README.md`](../link/README.md) §8。
>
> **2026-12-25 桌面控制中心**：`repro/woa/control-center/` 提供 WinUI 3
> `Mojito 控制中心`（充电阈值、刷新率/常亮、USB 手动模式），在 Windows 上用
> .NET 8 SDK 发布（csproj 默认 `WindowsAppSDKSelfContained=true`，约 226 MB，
> 不依赖系统预装 Windows App Runtime）；将 `out/` 与 `install.ps1` 放到
> `C:\Windows\Temp\deploy\control-center\` 后，`install_manual_switch.ps1`
> 会优先安装它并清理旧 `MojitoLink` / `充电阈值` / `Mojito Refresh` 的程序、
> 进程、快捷方式、启动项和旧任务；桌面（公共桌面）与开始菜单各只留一个
> `Mojito 控制中心.lnk`。未放入时回退到旧单页 Win32 `MojitoLink`（仅
> Linux-only 构建的过渡兜底，不安装旧充值/刷新 UI）。
>
> **2026-12-28 cleanroom 复测**：全新 B 方案 cleanroom 中在设备上清空
> `bin/obj` 后按标准 `dotnet publish` 得到完整 PRI（1.36 MB，内嵌 XBF）
> 并安装 500 文件，UIA 四页/充电/144 Hz/USB 验证通过；`qcom_wlan` dev
> 2026-12-28 为 26.12.19.24（固定 1 ms 轮询 + WPA3‑SAE/PMF 下 ADDBA/A‑MPDU
> 修复 + HE AP ADDBA Extension EID 159/HE160/LDPC）；2026-12-31 升至 19.29（REO2SW0 ring 0 掉线修复），2027-01-01 升至 19.34（有界 Stop/D0Exit），深夜 19.35–19.37 接入 ACPI WCN0 中断（当前 `oem89.inf`）；主路由 160 MHz 下载
> ~30 MB/s、手机 80 MHz 热点单流 135 Mbps / 4 流 346.6 Mbps，见
> [`../wcn/qcom-wlan/README.md`](../wcn/qcom-wlan/README.md)）。
>
> **全新复现的 USB 角色冲突警告（2026-12-25）**：`MojitoLink` 的手动方案
> 现阶段只用于开发/测试。cleanroom 部署（Stage/Devices/驱动安装）期间必须
> 保持 **连接电脑（function 模式，`DesiredRole=2`）**，不要切到 **外设模式**
> （host：接鼠标/键盘/手机，PC 链路 `1209:8752` 会消失）。若在驱动部署完成
> 前误切外设，接上外设用触摸打开控制中心点回“连接电脑”并等待重启；没有
> 外设时可用触摸屏操作。不要在 `ACPI\QCOM0C8B\0` 上执行
> `pnputil /disable-device`（会返回 3010 并在下次启动禁用 URS，导致 link
> 丢失，只能设备管理器启用/管理员 `pnputil /enable-device` + 重启设备）。
> 复现完成前不要把外设模式写进模板或自动化重启流程。
>
> **2026-12-25 起 §6.1–6.2 的自动化入口是 `src/install_all.ps1`**：
> `-Phase Stage` 导入证书、复制固件、在设备上重签所有 catalog、把 PnP 驱动
> 加入 DriverStore（不做 live `/install`）并创建 kernel service；重启后再
> `-Phase Devices` 创建 root 设备、配置 `QcomSensors` 与 `MojitoSensorsLive`；
> 最后运行 `src/configure_cleanroom.ps1`（其中会调用
> `src/install_manual_switch.ps1` 安装桌面/开始菜单控制中心或兜底
> `MojitoLink` 快捷方式并设置服务恢复策略）。以下分项是手工兜底与原理说明。
> 二进制不随仓库分发，使用自己的合法包/测试证书；`C:\Windows\Temp\deploy`
> 是设备上的暂存根目录。

### 6.1 证书与固件

将 `mjt.crt` 与 Erhai 参考包测试证书（`erhai_driver_codesign.cer`、
`erhai_test.cer`）导入 `LocalMachine\Root` 与 `TrustedPublisher`（`certutil
-addstore -f Root ...` / `-addstore -f TrustedPublisher ...`）；把 Windows RTC
设置到当前 2026 年日期后再用 `pnputil`。

固件目录（本机 stock 固件，不要用 Erhai 参考包里的 WCN 固件，两者大小/哈希
不同）：

- `C:\Windows\System32\drivers\qcom-gpu\`：`gen80000_gmu.bin`
  (`1ad8175e…`)、`gen80000_sqe.fw` (`9c8f009b…`)、`gen80000_aqe.fw`
  (`f04cb97e…`)；
- `C:\Windows\System32\drivers\wcn7861\`：`amss.bin` (`270e3be7…`,
  6,963,264 B)、`board.bin` (`1a6dd9f0…`, 125,420 B)、`m3.bin`
  (`abadac3b…`, 290,816 B)、`tmel.bin` (`bdd87062…`, 63,780 B)、
  `aux_ucode.bin` (`6bf34205…`, 61,440 B)、`regdb.bin` (`780b55e6…`,
  24,278 B)、`qdss_trace_config.bin` (`94251904…`, 6,237 B)；
- `C:\Windows\System32\drivers\wcn7861-bt\`：`brhbtfw20.tlv`
  (`1d55257c…`, 253,428 B，来自 stock `brhbtfw20.device.tlv`)、
  `brhbtnv20.bin` (`34450975…`, 14,139 B)、`brhperifw20.tlv`
  (`a17b3a67…`, 20,724 B)、`brhperinv20.bin` (`d962f191…`, 741 B)、
  `tmel_peach_20.elf` (`bdd87062…`, 63,780 B)；后三个用于 8 Mbaud
  Peripheral 初始化。

### 6.2 驱动安装

驱动包放在 `C:\Windows\Temp\deploy\<pkg>\`。Windows 26300 对新组装的包
要求 catalog 与目录内容严格匹配；作者机 cleanroom 对 `qcom_smmu`、
`qcom_wlan`、`qcom_gpu`、`mojito_keys`、`nxbt`、`mojito_cam` 均在设备上用
`New-FileCatalog -CatalogPath ... -CatalogVersion 2.0` 重新生成未签名
catalog，再在宿主用本地测试证书（`sign_windows_cat.py`）重签；其余包直接
使用已有签名 catalog。

- **SMMU/Wi-Fi**：`qcom_smmu`（`ACPI\HMRI8750`）、`qcom_wlan`
  （`ACPI\HMRW7861`，INF 需在 `[Version]` 加 `CatalogFile=qcom_wlan.cat`）；
  先装 SMMU 再装 WLAN。`sc config WlanSvc start= auto`，另写位置权限
  `ConsentStore\location\Value=Allow` 与 `lfsvc` 配置。
- **GPU/显示（137 默认流程；作者机 2026-12-31 已切 v3 overlay，见 `../gpu/v3/README.md`）**：Erhai `pkg_gpu` 全部文件 + `qcom_gpu.sys` 替换为 144v14 +
  idle-timer 已签名版本（未签名体 220,808 B `e24e50c9…`；作者机签名体
  220,688 B `6e842104…`，cleanroom 本地重签后哈希随签名时间变化）+
  上述 3 个 GPU 固件 + 重签 catalog；安装后应出现 `ACPI\HMRG0830\0` OK、
  `qcom_gpu` Running、`3840x2560@144`。2026-12-29 修复：跳过
  `StartDevice` 的 `ExSetTimerResolution(5000, TRUE)`，空闲
  `NtQueryTimerResolution` 从 5000（0.5 ms）回到 156250（15.625 ms）；
  详见 [`../gpu/README.md`](../gpu/README.md) §3.5。**内存修复（2026-12-22）**：可用
  [`../gpu/patch_a830_umd_memory.py`](../gpu/patch_a830_umd_memory.py) 修改
  `a830_umd_arm64.dll`（descriptor pool 8192→512、slab 32→8 MiB），重签并
  保持 ACL 可被 `Users`/`ALL APPLICATION PACKAGES` 读取，再重签 catalog；
  开机 Commit 约 8.27→5.18 GB；2026-12-22 WebGL 3200×1800「毒蘑菇」压力测试通过
（内存 7.0/14.7 GB 稳定、无泄漏/TDR；详见 [`../gpu/README.md`](../gpu/README.md) §0）。
- **蓝牙**：`nxbt` **0.2.1**（`ACPI\HMRB7861`；0.1.62 完整 WCN7861 Peripheral 初始化 +
  8 Mbaud 无 pacing，0.2.1 增加手写笔 `PenShim`），注册表
  `HKLM\SYSTEM\CurrentControlSet\Services\nxbt\Parameters`：
  `Mode=3`、`FwDir=\??\C:\Windows\System32\drivers\wcn7861-bt\`、
  `BtEnCycle=1`、`StartDelayMs=500`、`Baud=0x15`、`BaudPeri=1`、
  `PeriFull=1`、`SegGapUs=0`（`configure_cleanroom.ps1` 自动写入）。
  `PhaseMs≈3.3–3.6 s`；修复 GENI RX 重启后 partial-word 与 `0xFD→0xFC`
  唤醒应答；保留空闲自适应轮询 10 ms/释放 timer resolution、失败 BT_EN 重试。
  手写笔配对需要手工写 `PenShim=1` 与私有地址 `PenLo/PenHi`（见 `../wcn/README.md` §4.6）。
- **按键**：`mojito_keys`（`ACPI\MJT4B59`）；v2 长按 5 秒 Win+X。
  `configure_cleanroom.ps1` 会写入 `Status\PowerEnable=1`、
  `Status\LongPressMs=5000`，解除隐藏并把电源按钮动作设为「关闭显示器」
  （`PowerButtonAction=4`，AC+DC），然后重启 `ACPI\MJT4B59\0` 让驱动重读；
  可用 `-SkipPowerKey` 跳过。驱动默认 `PowerEnable=0`，不执行此步骤则
  电源键无动作。
- **电池/充电**：`mojito_batt` **0.9.2.4**（`DriverBuild=0x0924`，`ACPI\MJTB0001`；
  0.9.2.4 Windows `mojito_adsp.c/.S` 加载 `drivers\mojito_adsp\` 68 个原厂 ADSP
  文件，绑核 SMC+清零 metadata，`AdspLoadStatus=0`；电池类 0.8.7.0 Placeholder
  ClassInit + 0.9.0.8 GLINK IPCRTR/FastRPC 传感器传输 + 0.9.0.9 去伪拔插 +
  0.9.1.0 稳定 `ReportFullUah`/Design=prop16 容量遥测与阈值诊断；当前源构建含
  UCSI 超时/Ask 失败/GLINK 诊断/STOP-REMOVE FastRPC IRP 清理，作者机 71,704 B
  `002e3682…`，历史 69,656 B `92fca85e…`）。**严禁在运行中的系统上对
  `mojito_batt.inf` 执行 `pnputil /add-driver ... /install` 或重启
  `ACPI\MJTB0001\0`**（已知会触发秒卡徽标）；`install_all.ps1 -Phase Stage`
  只做 `pnputil /add-driver` 入 DriverStore，重启时由 PnP 绑定。现网升级
  也可手工暂存 `C:\Windows\System32\drivers\mojito_batt_0924.sys`
  （service ImagePath 指向该文件；当前 build_all/install_all 尚未自动完成这一步），详见
  [`../battery/README.md`](../battery/README.md) §3.3/§3.4/§3.5。默认
  80/75 阈值由 `configure_cleanroom.ps1` 配置；阈值与刷新率 UI 统一由
  `Mojito 控制中心` 提供（旧 `充电阈值.lnk` / `MojitoChargeLimitUI` 已
  淘汰并由 installer/configure 清理；可用参数改初始阈值或 `-SkipChargeLimit`）。
- **USB-C/PD**：`mojito_ucsi` 0.3.2.0（`ACPI\MJTUC001`，依赖
  `mojito_batt`）。扩展坞 PD 充电时 UCSI `Connected/StatusRaw=0` 属 ADSP
  PPM 上报限制（USB/充电正常，拔 PD 恢复），详见
  [`../link/README.md`](../link/README.md) §7 与
  [`../usbc/README.md`](../usbc/README.md) 已知限制。
- **音频（不测声）**：`mojito_audio` 1.1.0.6（`ROOT\MojitoAudio`，INF
  声明硬编码 id，需用 `devcon.exe install ...\mojito_audio.inf
  ROOT\MojitoAudio` 创建根设备节点）；依赖 `mojito_batt` 0.7.2.0+（当前 0.9.2.4）。
- **相机**：后摄 `mojito_cam` 1.0.0.3（`Root\MojitoCam`）、前摄
  `mojito_cam_front` 1.0.6.0（`Root\MojitoCamFront`）；重新签名
  `mojito_cam*_unsigned.sys` 并重签 catalog，再 `devcon.exe install
  ...\mojito_cam.inf Root\MojitoCam` / `...\mojito_cam_front.inf Root\MojitoCamFront`。
- **传感器**：`mojito_sensors` **1.0.0.8**（`Root\MojitoSensors`，VHF HID）+
  `C:\Windows\System32\mojito_sensors_live.exe`（计划任务
  `MojitoSensorsLive`，SYSTEM、开机延迟 15 s）+ `QcomSensors` 服务
  （`C:\Windows\System32\qcom_sensors.exe`，使用精简配置归档，依赖
  `mojito_batt`）；需先部署 `mojito_batt` 0.9.2.4。安装/验证步骤见
  [`../sensors-win/README.md`](../sensors-win/README.md)。
  注意：若从全量配置版换成精简配置版，必须同时删除/改名
  `C:\ProgramData\Qualcomm\Sensors`（旧的 `json.lst` 和 40 个
  `pakala_*.json` 会残留并被继续读取）；全量配置版会加载本机不存在的
  `och1909`/`lps22df` 等传感器并导致 ADSP sensor PD 挂掉，连带电池/UCSI
  冻结。`stage_external.sh` 已拒绝两个已知全量配置版哈希（674b49a1… /
  3d04025b…），如确需使用可设 `ALLOW_FULL_QCOM_SENSORS=1`。
- **背光**：`mojito_bl` 为无 INF 内核服务：
  `copy mojito_bl.sys C:\Windows\System32\drivers\` +
  `sc create mojito_bl type= kernel start= system binPath=
  C:\Windows\System32\drivers\mojito_bl.sys`。
- **CPU 电源模式**：`mojito_pwr.sys` 无 INF：
  `sc create mojito_pwr type= kernel start= auto binPath=
  C:\Windows\System32\drivers\mojito_pwr.sys`。
- **触摸/UFS**：已由 helper 离线注入（cleanroom WIM 内为 `mojito_touch`
  1.2.0.0；`mojito_ufs` 为启动必需）。`build_all.sh` 当前构建
  `mojito_touch` **1.3.30.3**（`oem20.inf`；1.3.15 ContactCount/ScanTime、1.3.24 笔尾橡皮/
  电量遥测、`PenWant`/`PenArm`/`WorkerSeq` 120Hz 重使能 + 1.3.29 `ModeSwitchSeq` 切档
  FD/FE WDT 抑制 + 1.3.29.1 D0Entry 失败清理 + 1.3.29.2 ACPI TCH0 `_CRS` +
  1.3.30 `\\.\MojitoTouch` 控制设备 IOCTL；120Hz 笔可用，30/60/90/144Hz 无笔帧，由 `MojitoRefreshApply` 自动笔优先切 120Hz），由
  `install_all.ps1 -Phase Devices` 升级绑定（先停 helper 再更新驱动，避免控制设备
  句柄使 PnP 更新要求重启；touch catalog 需用 Windows `New-FileCatalog v2` 重签），见
  [`../touch-hid/README.md`](../touch-hid/README.md)。
- 运行 `src/configure_cleanroom.ps1` 完成按键/电源按钮动作（`PowerEnable=1`、
  `LongPressMs=5000`、`PowerButtonAction=4`）、nxbt/WLAN/定位、Wi-Fi 抑制标志
  （`NoDisconnectForLimitDetection`/`NoDisableEnableForLimitDetection`/
  `NoWdiRoamForLimitDetection`/`NoWdiRoamForGatewayUnreachable`、PCIe ASPM
  关闭、无线节能最高性能）、`MojitoWiFiWatch` 取证任务、`MojitoBootWatch`
  启动/link 取证任务（见 `../diagnostics/README.md`）、充电阈值 80/75 与
  阈值数据；`QcomSensors`/`MojitoSensorsLive` 由 `install_all.ps1 -Phase Devices`
  配置。`configure_cleanroom.ps1` 总是启用 `mojito_refresh` 服务自动启动并清理旧
  `Mojito Refresh.exe`/`MojitoRefreshDriver`（cleanroom 默认 137 为 hook-only；
  v3 overlay 部署后替换为 status/笔时序 `mojito_refresh_diag`，见 6.3）；
  刷新率 UI 统一由 `Mojito 控制中心` 提供，Windows 原生设置/标准
  `ChangeDisplaySettingsEx` 也已可用（见 6.3）。

### 6.2.1 自动化补充（2026-12-28 晚）

- **最新 Wi-Fi 驱动**：`build_all.sh` 默认包含 `qcom_wlan` 组件（
  `repro/woa/wcn/qcom-wlan/build.sh`，26.12.19.37），输出
  `deploy/pkg_wlan/{qcom_wlan.sys,qcom_wlan.inf,qcom_wlan.cat}`；
  `stage_external.sh --erhai-pack` 会保留该包而不被 Erhai 闭源 `pkg_wlan`
  覆盖（只有未构建时才 fallback 并告警）。**更新纪律：cleanroom Stage/离线
  首启绑定仍是首选；19.34 起在线 `/install` 与 `restart-device` 已在有界
  Stop 修复下实测 `RC=0`（独立 SYSTEM 任务），旧版（<19.34）仍禁止在线
  `/install`。详见 [`docs/WOA-qcom_wlan-更新说明.md`](../../../docs/WOA-qcom_wlan-更新说明.md)。**
- **DWM 栈补丁自动化**：`build_all.sh` 把 `install_dwm_patch.ps1` 复制到
  `deploy/scripts/`；`configure_cleanroom.ps1` 默认调用
  `install_dwm_patch.ps1 -Auto`，在设备上把原版 `dwmredir.dll`
  （`77b03cf2…`）补成 `e1c06362…`、备份原版、套 `dwmcore.dll` ACL 并写
  **两段式** `PendingFileRenameOperations`（保留其它无关 pending rename 项）；**重启后
  生效**。已打过则幂等；未知 Windows Update 版会拒绝修改并记录 WARN。
  `-SkipDwmPatch` 可关闭；`check_cleanroom.ps1` 输出
  `dwmredir.dll sha256=... state=PATCHED/UNPATCHED/UNKNOWN`。
- **控制中心**：WinUI 3 的 XAML 编译是 Windows-only，`build_all.sh` 通过
  `CONTROL_CENTER_OUT`（或 `$OUT/control-center`）接收 `dotnet publish` 输出
  目录并复制到 `deploy/control-center`（自动补入仓库的 `install.ps1`）。
  `MojitoRefreshApply.exe` 由默认 `build_all.sh` 的 `refresh` 组件从仓库源码
  构建并覆盖进 `deploy/control-center/`（无需预置旧二进制）；发布目录还需包含
  `MojitoPen/`（.NET 8 发布，可用 `-p:EnableWindowsTargeting=true` 在 Linux
  交叉发布）；缺失时告警并回退旧 `MojitoLink` 单页 UI。
- **Windows catalog 构建**：`build_all.sh` 支持 `TOUCH_UNSIGNED_CAT`、
  `BATT_UNSIGNED_CAT`、`UCSI_UNSIGNED_CAT`（Windows `New-FileCatalog
  -CatalogVersion 2.0` 生成的 unsigned `.cat`），在 Linux 重签为可被
  `pnputil` 接受的 `mojito_touch.cat`/`mojito_batt.cat`/`mojito_ucsi.cat`
  并复制到 `deploy/`；未提供时 touch 回退 `make_cat.py`（Windows 可能报
  `0xE000024B`），battery/ucsi 仅产出 sys+inf。
- **方案 A/B**：以下流程 A/B 共用；B 用 `LAYOUT_PLAN=b` + B 的 ESP helper/
  `prober-0` boot_a，A 用默认 `--plan a` + `FEDORA_IMG` + A 的 boot_a/ESP。

### 6.3 Windows 26300 刷新率切换：控制中心 + 原生设置均可用（2026-12-30 修复）

> **2026-12-31 晚 v3 栈说明：** 本节 hook-only `mojito_refresh` 18,456 B
> `4e92988d…` 仍用于 137 默认 cleanroom/回滚；v3 KMD `27.1.2.8` 下改用
> `mojito_refresh_diag.c`（unsigned 17,944 B `5f9e690b…`，实机签名体 `c2018731…`，报告
> `Reserved[0]` bit0 原生能力让 helper 走原生 `ChangeDisplaySettingsExW`），
> 部署脚本/验证见 [`../gpu/v3/README.md`](../gpu/v3/README.md)。

2026-12-22 旧版 `mojito_refresh.sys` 在 26300 登录时因同时安装
`qcom_gpu` hook+skip 补丁触发 `dwm.exe` 栈溢出（`0xc00000fd`），随后临时改为
hookless（`EnsureAutoPatched()` 直接返回，只保留 IOCTL 服务；17,944 B
`bdf4cd18…`）。**2026-12-30 已修复原生刷新率切换**：`mojito_refresh.sys`
升级为 native hook-only 版（18,456 B `4e92988d…`，源 `mojito_refresh.c`
`5ce8bfb6…` + `setter_hook.S` `848260bf…`），开机自动校验 v14 特征并安装
`DxgkDdiCommitVidPn` setter 调用点 `0x2a0d8` 钩子；钩子先调用原 setter
`0x140011dbc`，同步 `qcom_gpu` 上下文 `ctx+0x924` 刷新率字段，再写 MDSS
DSI/INTF/PLL 时序（不安装旧 `0x2c34c` skip）。

- 根因：原生模式切换的 `DXGDEVICE::SetDisplayMode` 用
  `IsFreqWithinToleranceRange` 比较新 GDMI 刷新率与主 allocation
  `DescribeAllocation` 刷新率；`qcom_gpu` 的 `DescribeAllocation` 从
  `ctx+0x924` 读旧值 144，切 120 时失败返回 `0xC01E0005`，导致每源 bit9
  未置位、DWM 报 `0xC01E0019` 并循环释放/重设 owner → 黑屏回滚。钩子同步
  `ctx+0x924` 后原生切换全程成功。
- 2026-12-30 实机验证：`ChangeDisplaySettingsExW` 在 3840×2560 切
  120→144 均 rc=0，OS 报告 `3840x2560@120/144`、MDSS 寄存器与模式表逐项
  一致（120：`025a005a/0b120112/0b2b02a9`、`001dc338`、`48/ab/2`；144：
  `02400040/0a360036/0a4f0267`、`0018d080`、`d5/b8/2`）；钩子
  `installed=1 mode=2`、`hookcalls 2→3`；助手日志
  `saved=120 activity=5` / `saved=144 activity=5`，`RefreshRate`/
  `BaseRefreshRate` 同步。重启后服务 Auto/Running，开机即安装钩子并保持
  144 模式与 DWM 稳定。
- 旧独立 `Mojito Refresh.exe` 已淘汰；`Mojito 控制中心` 2026-12-31 起显示页
  直接调用 Windows 原生 `EnumDisplaySettingsW`/`ChangeDisplaySettingsExW`
  提供 30/60/90/120/144 五档切换；**仅 144 Hz 以 `CDS_UPDATEREGISTRY` 持久化
  为启动模式，其他档 flags=0**，并在切换前递增 `ModeSwitchSeq`；驱动 IOCTL 仅保留
  状态/诊断。`MojitoRefreshApply.exe`（20,480 B `7c74b276…`）仍负责登录恢复、
  电池动态、笔优先与外部 OS 模式变化同步，并优先通过 `\\.\MojitoTouch` 与
  `\\.\MojitoPen` IOCTL（`QUERY`/`BUMP_MODE`/`SET_PEN`/`ACTIVITY`）与触摸/笔
  驱动交互、旧注册表路径回退；启动发现 OS 非 144 时先持久化切
  144 再以非持久方式切到 `BaseRefreshRate`，外部切非 144 也短暂经 144 重置
  启动持久值（修复陈旧 120Hz 配置导致的开机长黑屏）；每次原生切档递增
  `ModeSwitchSeq`，配合 `mojito_touch 1.3.29.0` 抑制切档 FD/FE WDT 误判。UIA 实机逐档
  120→90→60→30→144：OS/注册表/MDSS 时序一致，`HookCalls` 0→5，
  `ModeSwitchSeq` 每次 +2，`FwRecoveryCount` 不增长。
  `mojito_link.exe` 2027-01-01 健壮性版 `1b845590…` 删除启动自动 URS 重启
  （接口缺失/主机未配置时只轮询等待，主机侧 `open_dev(wait)` 重试）；见
  [`../link/README.md`](../link/README.md) §2/§8。
- **手写笔自动 120Hz（2026-12-30）**：`MojitoRefreshApply.exe` 以
  `PenPriority=1` 做笔优先切换：离开磁吸/触膜活动时只切硬件 MDSS 时序到
  120（不调用 `ChangeDisplaySettingsExW`、不改 Windows 系统模式，因此不闪屏），
  随后通过 `\\.\MojitoTouch` `SET_PEN`（旧路径 `mojito_touch\Status\PenWant=1`/`PenArm`）由 1.3.30.x 重发
  `0x7B`+`0x7F 0x10`；放回时先 `PenWant=0` 并保持 120 时序 250 ms 再切回
  `BaseRefreshRate`。Windows 原生模式切换仅用于用户/应用改档（系统设置或
  `RefreshRate` 变化时助手调用 `ChangeDisplaySettingsExW`）。`BaseRefreshRate`
  防止控制中心启动覆盖笔模式；启动时若笔在磁吸外不自动切 120；助手重启检测到
  活动笔会话会直接接管。实机验证笔可正常书写、放回/拿起不闪屏。
  详见 [`../refresh/README.md`](../refresh/README.md) 与
  [`../control-center/README.md`](../control-center/README.md)。
- 历史教训：2026-12-22 无钩子对照（`installed=0 mode=0 qcomBase=0`）确认原厂
  `qcom_gpu` 自身也黑屏回滚，当时只观察到 Windows 报 120 而 MDSS 仍 144、
  SSPP 切黑缓冲，误判为 legacy Blt Present 路径；旧 hook-only（1936bb6
  `b757e6b1…`）未同步 `ctx+0x924` 且提前返回，旧 hook+skip 会栈溢出，均已
  废弃。完整根因链见 [`../refresh/README.md`](../refresh/README.md) §6。

## 7. 作者机 cleanroom 实测结果（2026-12-22，含 2026-12-24 更新）

> **2026-12-24 补充**：设备升级 `mojito_batt` 0.9.0.8 + `mojito_sensors`
> 1.0.0.6 + `mojito_cam_front` 1.0.6.0 后，PnP Sensor 类新增
> `HID Ambient Light Sensor` / `HID 3D Gyrometer Sensor` /
> `HID 3D Accelerometer Sensor` 与系统派生的 `Simple Device Orientation
> Sensor`，WinRT 实测 accel/gyro/light 读数与自动旋转正常；前后摄 Camera
> 应用预览/拍照/切换正常；`Win32_Battery`/`QcomSensors` 正常。

- 系统：Windows 11 专业版，`Version 10.0.26300` / `BuildNumber 26300`，
  ARM64，用户 `MOJITO\mojito`；OOBE 完成、触控正常。
- PnP：`MJT3653`（触摸）、`ROOT\CAMERA\0000`（相机）、`MJTUC001`
  （UCSI）、`MJT4B59`（按键）、`HMRB7861`（BT）、`HMRG0830`（GPU）、
  `MJTB0001`（电池）、`HMRI8750`（SMMU）、`HMRW7861`（Wi-Fi）、
  `ROOT\MEDIA\0000`（音频）全部 `OK / CM_PROB_NONE`，无异常设备。
- 服务：`qcom_smmu` Boot、`qcom_wlan`/`qcom_gpu`/`mojito_touch`/
  `mojito_batt`/`mojito_ucsi`/`mojito_audio`/`mojito_cam`/`nxbt`/
  `mojito_keys`、`mojito_refresh` Running；`mojito_bl` Running/System、
  `mojito_pwr` Running/Automatic（137 历史基线 `mojito_refresh` 为 hook-only 版；v3 overlay 使用 `mojito_refresh_diag`，见 6.3）。
- 显示/GPU：`Win32_VideoController` = Qualcomm Adreno 830，
  `3840 x 2560`，`144`；`dwm` 与 `explorer` 正常运行。
- 背光：`mojito_bl\Status` `Stage=259`、`PrimaryOk=1`、`SecondaryOk=1`、
  `PrimaryErrors=0`、`SecondaryErrors=0`。
- 电池：`Win32_Battery` 75%、充电中；root\wmi `BatteryStatus`
  `Charging=True`、`PowerOnline=True`、`Voltage≈4030mV`。
- 蓝牙：`nxbt` 0.2.1（历史验证为 0.1.62）`Phase=transport`、`BaudActive=8000000`、
  `PhaseMs≈3.3–3.6 s`、`PatchSegs=0x413`、`NvmSegs=0x3b`、`ChildD0=1`、
  `Bluetooth Radio`/BTH 服务 OK（键鼠配对未测）。
- 电源模式：`mojito_pwr` `PowerMode=1`、`Sets` 增长、`SetErrors=0`、
  `LastStatus=0`；`Cur0=11/2745 MHz`、`Cur1=15/4473 MHz`。
- 音频：端点 `Speakers (Mojito TB522FU Speakers (AW88461))` 与麦克风数组
  已枚举，`mojito_audio` Running，`AudStage=11`、`AudAmpMask=63`；
  **本次 cleanroom 按要求未做任何播放/录音测试**。
- 相机：`ROOT\CAMERA\0000` OK、`mojito_cam` Running；2026-12-22 cleanroom
  当次未打开 Camera 应用，2026-12-23 复测前后摄预览/拍照/切换正常（`mojito_cam_front` 1.0.6.0）。
- Wi-Fi：`qcom_wlan` Running；2026-12-22 当次 cleanroom 未配置无线连接。后续
  连接主路由联网；2026-12-31 已修复 `REO2SW0` ring 0 掉线根因（19.27–19.29），
  2027-01-01 19.34 增加有界 Stop/D0Exit、19.37 增加 WCN0 中断事件驱动（当前 `oem89.inf`，在线更新/重启
  `RC=0`），WLAN Up 2.4 Gbps；TWT 未启用、完整拔电续航待测。
- 传感器：2026-12-24 部署 `mojito_sensors` 1.0.0.6（2026-12-30 更新到 **1.0.0.8** 增加 ToF Proximity）后新增 HID Ambient Light /
  3D Gyrometer / 3D Accelerometer 与 Simple Device Orientation，WinRT
  读数与自动旋转正常（详见 [`../sensors-win/README.md`](../sensors-win/README.md)）。

## 8. 复现指纹

| 对象 | 大小 | sha256 |
|---|---:|---|
| 官方 ISO | 8,852,006,912 | `cd573df724862300895d0f5d0836e663756d22cc4e964c752efdc05b4fc09e8b` |
| 官方 `install.wim` | 7,864,545,655 | `de1c9b5b7d1a7c3eaf946f38d99024d8be3f6dad037f01e29fea5daf75fae4c9` |
| 官方 `boot.wim` | 700,187,372 | `d331c473ed54fdaf22f555e53365af11d4f42d6fa7eeb5099424506f0a2bb290` |
| `mjt_init.exe` | 79,872 | `ae21a1c12508493932ccb3aee67bd4e2484e4e7cfa36755af7e417ee8c1ae649` |
| cleanroom WinPE WIM (v2) | 702,852,938 | `b044b86ad481499ebe16e0c4191e4b2377efeb7dcffcf22c2d85426a026418f8` |
| helper ESP (`esp_install_26300_v2.img`) | 1,073,741,824 | `0b05e22d29ab667bf28e38919bc4fadcc1012ec22d5fc25c0f218976ce3996c2` |
| `win_install_9g.img` | 9,663,676,416 | `ab2f963f34b1c9a2c440907a0fd87e2edf9e780ac3319c30e8a944df8ab2ed93` |
| acpi221 FD（cleanroom 基线） | 3,145,728 | `c16a7b9b183b0ca0d9bfc6f23e70f14407fd6b530407850b06743679fb9c49e6` |
| acpi221 合体 target1 (seq=221，基线) | 100,663,296 | `1c3441f6c5bd5be1d513407665a459878ebe6ee1733e770d1e1f740eff3e241c` |
| acpi230 FD（当前 HT4：静态 GPU0 + 移除 UEFI 预初始化） | 3,145,728 | `38a1b95dee73d9f07a1fdfb8ee6e24d5faeaa42beb813336926416ef33c65d4a` |
| acpi230 合体 target1 (seq=230，当前) | 100,663,296 | `c2f1a97e7b4d9338d8114339d560262001842bf8a93b47bfab138fbd4c995561` |
| acpi230 zero 合体（当前） | 100,663,296 | `50d569d96d09e471bbca9833f3c3042197dbbbd85b74fb9e7aaaf5b6b1520f0b` |
| acpi229 FD（历史 WCN0 中断 + Pptt） | 3,145,728 | `1b4214e189b28bf0a643723fbabed6c0e7170d884550910938e17ab2ef05de12` |
| acpi229 合体 target1 (seq=229，历史) | 100,663,296 | `83cdda43b08aa8beb1ae9eada6315eecdd4c128f066de55247ec57f0eff3cfb9` |
| acpi229 zero 合体（历史） | 100,663,296 | `25a5cefa0f4f61529d88f7f0a2abac7c942ec7342cdfbd1db9dcac754a697a80` |
| acpi228 FD（历史 EBS 诊断） | 3,145,728 | `e374004cfd98587222494c5d4eadff38b55e8cf5f0bd2b8666ae76b7fe009f9f` |
| acpi228 合体 target1 (seq=228，历史) | 100,663,296 | `3d0500e0a6ef6647f34c18396734b573953447b5a15458ce5bec426c9b38e885` |
| acpi228 zero 合体（历史） | 100,663,296 | `bba1735de93610ed56ae9a77ec561ce8ddb4e20a0cd7ed295bbfa79b0cc36301` |
| acpi220 FD（历史） | 3,145,728 | `7d18fb214c73c1f9ecb9269bb512afdc0aea2e1d368e59503c4390acca81078e` |
| acpi220 合体 target1（历史） | 100,663,296 | `151fea1c211a27a0ed24b78da6861a458d31293df65863460698fa303121a834` |

> 2026-12-25 起 `prepare_cleanroom_media.sh` 自动重建的 `boot_winpe_cleanroom_26300_v2.wim`
> 与 helper ESP 因 wimlib 版本/PE 时间戳不同，文件级哈希会变化；关键载荷应逐项匹配：
> `bootmgfw.efi` `fae47d78…`、`BOOTMGR.EFI` `aac2b943…`（install.wim 内 bootmgr）、
> `bcd` `9e6a7046…`、`boot.stl` `4e08347d…`、`winsipolicy.p7b` `186d4262…`、
> `boot.sdi` `cd2c00ce…`。作者机 2026-12-25 重建实测通过 4Kn FAT `fsck.vfat -n`。

## 9. 边界与后续

- 官方 WinPE 本身不含 UFS 驱动，所以纯官方 ESP 会停在 Setup“缺少媒体
  驱动程序”页；这是预期诊断步骤，正式安装必须使用本目录的 helper ESP。
- 2026-12-22 cleanroom 当次未重测扬声器/麦克风出声、相机应用预览/拍照、
  蓝牙键鼠配对、Wi-Fi 上网、USB-C PD 插拔；后续 2026-12-23 已复测前后摄
  Camera 应用预览/拍照/切换、已配置 Wi-Fi 联网（但 `qcom_wlan` 间歇掉线
  待解），2026-12-24 已实测传感器与自动旋转；音频出声与蓝牙键鼠配对、
  USB-C PD 插拔仍待复测，驱动/服务/设备状态已确认。
- `mojito_refresh` 在 Windows 26300 上的登录 DWM 栈溢出已通过移除 legacy
  skip、保留 hook-only 并在钩子中同步 `qcom_gpu` `ctx+0x924` 解决（见 6.3）；
  `Mojito 控制中心` 与 Windows 原生“设置 → 高级显示”/标准
  `ChangeDisplaySettingsEx` 的 30/60/90/120/144 切换均已可用。
- 仍不随仓库分发任何 Windows 镜像、厂商固件、Erhai 驱动二进制或测试签名
  私钥。
