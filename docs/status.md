# 项目状态

_最后同步：2026-12-31 凌晨（里程碑收尾：笔模式改为硬件-only 120 时序（不触发 Windows 模式切换、无闪屏），原生刷新率切换仅用于用户/应用改档；`build_all.sh refresh` 自动构建并注入 `MojitoRefreshApply.exe` 17,408 B `81bb0281…`；全新启动验收 `bl/pen SemValid=1`、`PrimaryErrors/SecondaryErrors/I2cErrors=0`、触摸 `FwRec=0/FrameBad=0`）。2026-12-30 深夜（**Windows 原生刷新率切换已修复**：`mojito_refresh` 升级 native hook-only 版（18,456 B `4e92988d…`），在 `qcom_gpu` setter 调用点 `0x2a0d8` 挂钩、调用原 setter 后同步 `ctx+0x924` 刷新率并写 MDSS 时序；标准 `ChangeDisplaySettingsEx` 与 Windows 设置页 30/60/90/120/144 可用，重启后开机自动挂钩、DWM 稳定，`MojitoRefreshApply.exe`（17,408 B `81bb0281…`）双向同步 OS 模式与 `RefreshRate`/`BaseRefreshRate`；**背光渐变修复**：`mojito_bl` 与 `mojito_pen` 共享命名信号量 `MojitoI2c11` 并改为首次 `BusLock` 懒创建，新构建 12,304 B `82d9bffd…`（PASSIVE 重试线程 + `SemValid`），`mojito_pen` 改用 `OBJ_OPENIF` 打开共享信号量（`8d94060d…`，`SemValid=1`），原生 120↔144 切换期间两侧错误计数不再增长，用户确认视觉正常）。2026-12-30 晚（ADS610X0 ToF 原生近接传感器接入：`mojito_sensors_live.exe` 发现/使能 SSC `proximity` 并解析消息 769（near/distance cm/accuracy）写入 record 4；`mojito_sensors` 1.0.0.8（`oem67.inf` 实验/最终 `oem68.inf`）追加 236 B Human Proximity collection（Usage 0x20/0x12，Report ID 5，presence 0x04B1 / out-of-range 0x04B3 / range 0x04B2 mm），Windows 识别 `HID Human Proximity Sensor`，WinRT `ProximitySensor.FromId()` 实测 `IsDetected=False DistanceInMillimeters=50`（raw 5 cm），ALS/gyro/accel 正常）；手写笔自动 120Hz：`MojitoRefreshApply` 笔优先 `PenPriority=1`/`BaseRefreshRate`，拿起笔自动切 120Hz 并写 `mojito_touch\Status\PenArm`，`mojito_touch 1.3.28.0` 通过 `PenWant`/`PenArm`/`WorkerSeq` 重使能（144Hz 关笔防 WDT、首次拿笔正常），放回磁吸恢复 144Hz；控制中心启动不再覆盖笔模式；用户实测正常，清理历史临时任务/脚本）；2026-12-30（手写笔 BLE：`nxbt` 0.2.1 增加 `PenShim`（注册表开关）解决 Windows `ExtAdv=False`、传统 LE 命令导致扩展命令被拒、ATT 长读 MTU 与 HID Report Map 21-bit 对齐问题；笔已配对为 Windows HID mouse+consumer+电量 100%，重启后 401 唤醒自动回连；配对工具/说明见 `repro/woa/stylus/` 与 `repro/woa/wcn/README.md` §4.6；手势映射/常驻充电已在后续条目接入）；2026-12-29（手写笔：mojito_touch 1.3.24.0 增加笔尾格式 0x02→HID Invert/Eraser（用户实测可作橡皮擦）及电量/PenId/笔身传感遥测；控制中心新增手写笔页与概览卡片并修正“侧键”文案；qcom_gpu 空闲 0.5 ms timer 修复：`NtQueryTimerResolution` 5000→156250，显示/DWM/PnP/WLAN 正常，见 GPU 行）；2026-12-28（晚间补充：`nxbt` 0.1.46.0 自适应空闲轮询/释放 timer/启动重试已实机验证；`mojito_batt` 0.9.0.9 移除开机伪拔插脉冲，现网 `mojito_batt_099.sys` 已加载；此前从 9008 QFIL 076 按 B 方案纯 WOA cleanroom 再次恢复并复测：控制中心清空 `bin/obj` 后标准 `dotnet publish` 生成 1.36 MB 完整 PRI，安装 500 文件无散装 XBF，UIA 四页/充电 `Ack=2`/144 Hz/USB 连接电脑均正常；`qcom_wlan` 19.10 自适应轮询因 ~52 ms 空闲 RTT/700 ms 尖峰废弃，19.11 固定 1 ms 空闲 2–4 ms；随后定位下载卡 ~25–40 Mbps 的根因是 WPA3‑SAE/PMF 下 RX A‑MPDU/ADDBA 协商失败，19.18 修正 Block Ack Policy 位误判与受保护 action frame 8 字节 CCMP MIC 未剥离后，手机 5 GHz 80 MHz 热点实测 **100 MB 单流 135 Mbps (16.9 MB/s)、4 流 346.6 Mbps (43.3 MB/s)**、加载 ping 8–11 ms，安装为 `oem22.inf`（19.19 移除强制 Wi‑Fi 省电关闭命令，安装为 `oem26.inf`，ping 2–29 ms）；19.12 busy-poll 实验否定了轮询休眠假说并撤销；Wi‑Fi 配置跨重启自动连接、`mojito_touch` 1.3.15.0 绑定正常；此前 2026-12-25 夜（Mojito 控制中心自包含安装、旧 Refresh/充电阈值 UI 淘汰、触摸驱动 1.3.15.0 修复经用户实测触摸正常、手写笔 90/60/30Hz 暂不跟进；新增开源 `qcom_wlan` 26.12.19.10：双频 RadioCap 修复实机 2402 Mbps/802.11ax，1 ms 轮询把网关 ping 降至 1–4 ms；2026-12-24 记录：A 方案三系统 cleanroom：128G `userdata` / 24G Fedora 救援 root / ~285G Windows；同日新增并完成 **B 方案纯 WOA 纯 9008 cleanroom**：16 ESP / 17 `win_install` 9G / 18 MSR / 19 Windows **436.984 GiB**、新 UEFI 默认直启 Windows，官方 26300 ISO 安装+两阶段驱动部署+check_cleanroom 全部通过、PnP 无错误、Wi‑Fi/传感器/144Hz/电池/音频/蓝牙/前后摄正常；`fix_boot_slot.py` 自动修补 + 8 次启动验证；Windows 传感器全链路 + `mojito_batt` 0.9.0.8、Windows 手写笔/OEM 120Hz 限制、Fedora 手写笔持久化配置、acpi221 固件、UBR 10253 布局支持）。 2026-12-28 晚完成 dev 分支审计并合并到 `main`（`qcom_wlan` 19.19、`nxbt` 0.1.46.0、`mojito_batt` 0.9.0.9、控制中心动态刷新）。 2026-12-28 19:10 蓝牙高速修复完成：`nxbt` 0.1.62 完整 Peripheral 初始化 + 8 Mbaud 无 pacing + 500 ms 启动延时，冷启动 `PhaseMs=3610`、`Bluetooth Radio`/BTH 服务全部正常，键鼠/耳机配对未测；详见 [交接 2026-12-28 WOA](交接-2026-12-28-woa.md)；2026-12-28 收尾自动化（`002831b`）：`build_all.sh` 构建开源 `qcom_wlan 19.19`、`stage_external.sh` 保留该包、`configure_cleanroom.ps1` 自动应用 DWM 补丁（`install_dwm_patch.ps1 -Auto`，重启生效）、`check_cleanroom.ps1` 报告 dwmredir 状态，方案 A/B 共用。 2026-12-28 晚 Wi‑Fi RX 再修复并部署 `qcom_wlan 26.12.19.24`（`oem25.inf`）：定位主路由 ImmortalWrt 的 ADDBA Request 尾部 **ADDBA Extension element (EID 159)** 被 `N!=9` 丢弃导致 `BaActive=0`，同时修正 HE160 中心频率与 `LDPC_RX_ENABLED`；160 MHz 下主路由清华镜像下载稳定 **~30 MB/s**（同位置主机 29.8 MB/s）、上传 23.6 MB/s，BA `TID3/Window256` 正常；旧 qcom_wlan DriverStore 测试包已清理仅留 `oem25.inf`。 更新流程已固化：禁止对运行中的 WLAN 在线 `/install qcom_wlan.inf`，今后 `qcom_wlan` 新版本只经 cleanroom Stage/离线首启绑定，详见 [`WOA-qcom_wlan-更新说明.md`](WOA-qcom_wlan-更新说明.md)。_

本页是 [README](../README.md) 状态表的完整版，按系统与功能列出当前状态。
逐项硬件证据、未标定/未验证项见 [硬件能力矩阵](硬件能力矩阵.md)；Windows
线的完整调试日志与历史阶段见 [WOA 进展](WOA-进展.md)；Windows 的标准化
安装流程见 [WOA cleanroom 26300](../repro/woa/cleanroom-26300/README.md)。

## 设备与当前基线

- 设备：联想拯救者 Y900 13（TB522FU，`mojito`，SM8750P，16 GB 标称 /
  约 14.7 GiB 可用），原厂系统 ZUX OS 2.5.10.093（Android 17 BETA）。
- 存储布局（主 LUN，4Kn GPT，2026-12-24）：**A 方案三系统**：16 `userdata`
  （**128 GiB**）、17 `sunuefi_root`（**24 GiB** btrfs，subvol `root`，Fedora 45
  完整 KDE 救援系统占约 8.1 GiB）、18 `sunuefi_esp`（1 GiB FAT32，含 Fedora UKI、
  Windows 启动文件、`\FW` 固件）、19 `win_install`（9 GiB NTFS）、
  20 MSR、21 `Windows`（约 **285 GiB** NTFS）。19/21 置 GPT BIT1 以便 Android
  与 Windows 共存。**B 方案纯 WOA（同日纯 9008 实测）**：保留 1–15 平台分区，
  连续槽 16 `sunuefi_esp`（1 GiB）/ 17 `win_install`（9 GiB）/ 18 MSR /
  19 `Windows`（**436.984 GiB**），20–32 清空；**不要留 16/17 空槽**（会导致
  Windows 启动卷映射错位 0x7B）。
- 固件快照：**acpi221**（`EbsMarkerDxe` 三套 winload 布局：旧 winload
  26100.6584、官方 26300 的 winload 26100.9444 / ntoskrnl 26300，以及
  Windows 更新 26100.10248 / UBR 10251 及 UBR 10253（与 10248 同一布局）的
  winload/ntoskrnl）。
  作者机指纹：FD `c16a7b9b183b0ca0d9bfc6f23e70f14407fd6b530407850b06743679fb9c49e6`；
  合体 BOOT target=1（seq=221）
  `1c3441f6c5bd5be1d513407665a459878ebe6ee1733e770d1e1f740eff3e241c`；
  零请求页 `455f6bb0841235927fc03ce5bd67b6e879d6274f97a32f19c6ba9c13c1294095`。
  详见 [acpi221 阶段说明](../repro/uefi/stages/woa-acpi221-winload-10248.md)。
- 请求页：`boot_a` 偏移 37,556,224（16 字节 `MOJREQ1\0` + target + seq）；
  当前设备写入 `target=1`（默认 UEFI），清零则默认 Android。
- 设备当前系统：**Windows 11 专业版 26300**（官方
  `Windows11_Client_arm64_zh-cn_26300_9457.iso` cleanroom 安装；2026-12-28
  再次从 9008 QFIL 076 按 B 方案纯 WOA 干净恢复并复测 dev 栈，见上）。
  2026-12-24 第三轮纯 9008 cleanroom 为 UBR 9457，尚未跑 Windows Update；
  A 方案保留 Fedora 45 24 GiB 救援 root 与 ESP UKI；B 方案只保留平台分区
  1–15 与 B 布局 Windows（无 Fedora/Android OS 可启动），新 UEFI 默认直启
  Windows，PnP/传感器/显示 144 Hz/电池/音频/蓝牙/前后摄/Wi‑Fi 全部验证通过。

## 启动与安装

| 项目 | 状态 | 说明 |
| --- | --- | --- |
| 合体 BOOT | ✅ 可用 | 原厂 Android 内核保留，只改 code1 入口跳转；3 秒选择页；`boot_a` 经 EDL LUN 4 写入并回读校验 |
| Android 直通 | ✅ 可用 | 请求页清零或在选择页选 Android 进入原厂系统；2026-12-16 acpi181 修复 Windows 分区导致的 SPSS 早期 panic（GPT BIT1 + `PartitionDxe` 放行），之后固件未重测 Android |
| UEFI / SimpleInit | ✅ 可用 | 中文菜单、触屏/音量/电源键、USB fastboot、UFS/GPT、`ramlog` + `get_staged` |
| Fedora 45 启动 | ✅ 可用 | ESP 标准 UKI direct entry → 主线 7.3 内核 → btrfs root；2026-12-24 在 acpi221 + 24 GiB root 实机验证进入 KDE（3840×2560@144、触控、音频、Wi‑Fi/BT、传感器） |
| Windows 11 安装 | ✅ 可用 | 2026-12-24 第三轮纯 9008 cleanroom（官方 26300 ISO，128G/24G/~285G 布局）：WinPE 注入 UFS/触摸/安装助手，Windows 11 Pro Index 3 → UFS 21 号分区；OOBE、MojitoLink、驱动栈与检查脚本全部通过 |
| Windows 启动 | ✅ 可用 | 合体 BOOT → UEFI acpi221 → SimpleInit → Windows Boot Manager（Windows 更新 26100.10248/10251 及 10253 已适配） |
| WinPE 触屏输入 | ✅ 历史可用 | acpi175/ufs28 阶段的 WDM+`SendInput` relay；cleanroom 26300 的 WinPE 改为注入正式 KMDF/VHF 触摸驱动到离线系统，不依赖 WinPE 触屏 |
| 9008 EDL 恢复 | ✅ 可用 | 备份 `boot_a` 经 EDL 写回；Linux `dd` 写 UFS boot LUN 会被静默丢弃 |

## UEFI 固件

| 项目 | 状态 | 说明 |
| --- | --- | --- |
| 显示与面板 | ✅ | 3840×2560；UEFI 侧继承原厂显示状态；acpi217 起 UEFI 切到 144Hz MDSS 时序（硬件实测 144.00 Hz） |
| 触摸 | ✅ | NT36536E，UEFI SimpleInit 菜单可触控；EBS 时释放 GPI 给 Linux/Windows（acpi180） |
| 按键 | ✅ | 音量/电源键 SPMI 直读（菜单导航）；`mojito_keys` 在 Windows 侧提供音量 HID |
| GPU / ADSP / WCN | ✅ | GPU ZAP（PAS ID 13）与 ADSP 固件经标准 PAS/PIL 在 Windows `PrepareBoot` 路径认证（acpi218）；PCIe0/WCN7861 上电十阶段 + 动态 `WCN0` SSDT（acpi192–201） |
| ACPI 设备节点 | ✅ | `UFS0`、`TCH0`、`KEY0`、`BTHU`、`MMU0`、`BAT0`、`UCSI`/`CON0`、`UUPC`/`URS0`/`USB0`/`UFN0` |
| 存储 | ✅ | UFS SMMU identity（acpi178）、GPT 读写；Windows 分区 GPT BIT1 对 Android 隐藏 |
| SimpleInit / 应用载荷 | ✅ | APPv1 载荷经 EMBEDv1 记录交接；SimpleInit 26.8 MB（RamLog 基址 `0xA8200000` 避开 ADSP carveout） |
| 升级与复制 | ⚠️ | 干净树可复现构建但非逐字节（编译时间/绝对路径影响哈希）；详见 [UEFI 复现说明](../repro/uefi/README.md) |

## Fedora 45（Linux 主线）

_详细证据见 [硬件能力矩阵](硬件能力矩阵.md)。最近整机验证在 acpi218
（2026-12-21），之后 acpi219–acpi221/cleanroom 未重新启动 Fedora 验证。_

| 功能 | 状态 | 说明 |
| --- | --- | --- |
| 显示 | ✅ | 3840×2560；30/60/90/120/144 Hz seamless 切换；10-bit；HDR/WCG（默认关闭，DPU 输出色彩 + QDCM） |
| GPU | ✅ | Adreno 830，freedreno / KWin；视频编解码 Iris（H.264/HEVC/VP9/AV1，V4L2，需 overlay + 自有固件；VA-API 未接） |
| 触屏 / 触控笔 | ✅ | 触摸四角标定、144Hz falling IRQ；触控笔需 `pen_scan=1`（已由 `mojito-pen-scan.service` + udev 规则持久化），压力/悬停/倾斜/距离可用；`ConditionUser=mojito` 防止 root SSH 触发 touch-init 的 120↔144 循环 |
| 音频 | ✅ | 六扬声器 + 麦克风（`snd_soc_aw88461` ×6；DSP speaker protection 未启用） |
| Wi‑Fi / 蓝牙 | ✅ | WCN7861（ath12k + BT）；6 GHz/速率未专项测 |
| 相机 | ⚠️ | libcamera/PipeWire 1592×1200 ABGR8888/软件 ISP；AE helper 已修；未标定 |
| 传感器 | ⚠️ | accel/方向、环境光、proximity 走 iio；gyro/计步由 `org.mojito.Sensors` D-Bus；无指南针；未标定 |
| 电源 / 电池 | ✅ / ⚠️ | `qcom-battmgr` 遥测、PD 快充、5% 步进充电阈值、睡眠 target 已 mask；USB-C/UCSI 输入功率不可读 |
| 熄屏 / 唤醒 | ✅ | 面板保持供电（`keep_panel_on=1`），DSI/DPU 断电上电 + 补发 `SET_DISPLAY_ON` |
| suspend / NPU / USB host | ❌ / ❌ / ❌ | s2idle 挂死、deep 不可行；CDSP disabled、无 Linux QNN；Fedora USB Host/OTG 实测不可用（用户接鼠标/手机均无充电、无数据；Type-C port0/xHCI 在位不代表可用）；USB-C DP alt 未验证 |
| RTC / 磁吸键盘 / SD | ❌ / ❓ / ➖ | PMIC RTC 对 AP 只读（NTP + fake-hwclock）；键盘未购置；microSD 无硬件 |
| 系统状态 | ✅ | 无振动（设备事实）；无蜂窝/GPS/NFC/指纹 |

## Windows 11 ARM64（WOA 线）

_2026-12-22 cleanroom 26300 安装并重装驱动栈后，所有目标 PnP 设备
`OK / CM_PROB_NONE`；2026-12-24 部署 `mojito_batt` 0.9.0.8 与
`mojito_sensors` 1.0.0.6 后，新增 HID 传感器设备与 Simple Device Orientation
Sensor 均为 `OK`。下列状态为 2026-12-24 复核后的结果。
详细流程与版本见 [cleanroom 文档](../repro/woa/cleanroom-26300/README.md)。_

| 功能 | 当前状态 | 说明 |
| --- | --- | --- |
| 系统版本 | ✅ | Windows 11 专业版 `10.0.26300` ARM64，cleanroom 来源仅官方 ISO 26300.9457；账户 `mojito` |
| 显示 / GPU | ✅（144Hz） | Adreno 830 `qcom_gpu` 26.12.4.137（144v14 补丁），3840×2560@144，WDDM 3.1，D3D11 硬件 FL 11_0；`dwm`/`explorer` 正常。**DWM `0xc00000fd`（老毛病）根因已定位并修复（2026-12-28）**：DWM LPC Port Thread（128 KiB 栈）调用 D3D11→Adreno UMD→`vulkan_freedreno.dll` shader 编译函数（72 KiB 栈帧）导致栈溢出；`dwmredir.dll` `CreateThread` 栈预留 0x20000→0x100000（SHA-256 原版 `77b03cf2…` → 补丁 `e1c06362…`），两次重启/20+ 分钟无新崩溃，见 [`repro/woa/dwm-stack-patch/README.md`](../repro/woa/dwm-stack-patch/README.md) |
| 功耗 / timer | ✅ 0.5 ms timer 已修复（2026-12-29） | `qcom_gpu.sys` `StartDevice` 两处 `ExSetTimerResolution(5000, TRUE)` 已跳过（`patch_qcom_gpu_idle_timer.py`，144v14 → idle-timer，unsigned `e24e50c9…`，签名体 `6e842104…`）；`NtQueryTimerResolution` 从 5000（0.5 ms）变为 156250（15.625 ms），`qcom_gpu` Running、`ACPI\HMRG0830\0` OK、DWM/explorer、3840×2560@144、WLAN Up 2.4 Gbps 均正常，启动后无 dwm Application Error；旧驱动备份 `C:\ProgramData\MojitoDiag\backup\qcom_gpu_144v14_cur.sys`（`e8179598…`）。实际拔电续航与 `qcom_wlan` TWT 仍待测 |
| 内存 / GPU 固定占用 | ✅ 已修复（重负载通过） | 2026-12-22：`a830_umd_arm64.dll` descriptor pool 8192→512 sets + slab 32→8 MiB（`patch_a830_umd_memory.py`）；空 D3D11 设备固定占用 216→~27 MiB，开机 Commit 8.27→5.18 GB（可用 9.2 GB），3840×2560@144、DWM/Explorer/Notepad 正常；WebGL 3200×1800「毒蘑菇」压力测试通过：GPU 3D 峰值 120–134%（82°C），CPU 2–13%，内存 7.0/14.7 GB（48%）稳定无泄漏，无 TDR/WHEA/DWM 重启；大型游戏/3DMark 未测，轻量 KMD 无 GPU 频率/功耗读数 |
| 刷新率切换 | ✅（原生已修复，2026-12-30） | `mojito_refresh` 升级 **native hook-only** 修复版（18,456 B `4e92988d…`，源 `mojito_refresh.c` `5ce8bfb6…` + `setter_hook.S` `848260bf…`）：校验 `qcom_gpu` 144v14 特征后在 setter 调用点 `0x2a0d8` 挂钩，调用原 setter `0x140011dbc` 后把 `ctx+0x924` 刷新率更新为新 rate 并写 MDSS DSI/INTF/PLL 时序，不装旧 `0x2c34c` skip；根因是 `DXGDEVICE::SetDisplayMode` 的 `IsFreqWithinToleranceRange` 读到 `DescribeAllocation` 返回的陈旧 144 而返回 `0xC01E0005`，导致 DWM 循环释放 owner/黑屏回滚。2026-12-30 实机：`ChangeDisplaySettingsExW` 切 120→144 均 rc=0、OS `3840x2560@120/144`、MDSS 寄存器与模式表一致；Windows 设置页、`Mojito 控制中心` 与第三方应用均可切换；`MojitoRefreshApply.exe`（17,408 B `81bb0281…`）同步 OS 模式与 `RefreshRate`/`BaseRefreshRate`；**2026-12-31 控制中心显示页原生直调**：直接调用 `EnumDisplaySettingsW`/`ChangeDisplaySettingsExW` 并先递增 `ModeSwitchSeq`，IOCTL 仅保留状态/诊断，`MojitoControlCenter.dll` 238,080 B `F9829A4D…`；UIA 逐档 120→90→60→30→144 均一致，`HookCalls` 0→5、`ModeSwitchSeq` 每次 +2、`FwRecoveryCount` 不增长。**2026-12-31 后续启动模式安全修复**：仅 144 Hz 用 `CDS_UPDATEREGISTRY` 持久化为启动模式，其他档 flags=0（120 冷启动会带背光黑屏；助手启动先 144 再切 `BaseRefreshRate`，外部设置切非 144 也短暂重置启动模式）；助手 18,944 B `0bd2008c…`（源 `b6e6f0cd…`），Control Center.dll 238,592 B `5655CF89…`（源 `08c672ee…`）；UIA 144→120 与外部持久 144→120 后 `VSyncFreq` 均保持 144、active120；并保留笔优先自动 120Hz（`PenPriority=1`，`mojito_touch 1.3.28.0` 经 `PenWant`/`PenArm` 重使能；30/60/90/144Hz 真实笔帧仍受 TDDI 原生 120Hz 限制）。详见 `repro/woa/refresh/README.md` §6 |
| 背光 | ✅ | `mojito_bl` Running/System，KTZ8869A/B `PrimaryOk=1`/`SecondaryOk=1`、`Code/Raw` 正常；2026-12-30 共享 i2c11 信号量+懒创建修复（12,304 B `82d9bffd…`，PASSIVE 重试线程 + `SemValid=1`；`mojito_pen` `OBJ_OPENIF` 修复后原生切换错误计数不增长）解决与 `mojito_pen` 并发导致的副 KTZ8869 亮度不一致/屏幕上下渐变，重启后视觉正常、模式切换不再增长 I2C 错误；通过 Windows WMI 亮度接口调节 |
| 触摸 / 按键 / 手写笔 | ✅ | `mojito_touch` **1.3.29.0**（GPIO162 IRQ，TB522FU 110 字节报告，HID 触摸 + Report ID 4 手写笔；2026-12-30 增加 `PenWant`/`PenArm`/`WorkerSeq` 笔引擎门控：120Hz 规范化重使能、144Hz 启动/切换关笔防 FD/FE WDT，修复 1.3.25–1.3.27 的 WDT 与首次拿笔失效；`MojitoPen` 增加 `HidActivity` 快速触发；`MojitoRefreshApply` 笔优先自动 120Hz，`BaseRefreshRate` 保存真实档位）；**2026-12-31 触摸驱动 1.3.29.0**（`oem69.inf`，`mojito_touch.sys` 302,616 B `3f680faf…`）：原生刷新切档（`ChangeDisplaySettingsExW`）时通过控制中心/助手写 `ModeSwitchSeq` + 200 tick hold 抑制 FD/FE WDT 误判、阈值 10→40（控制中心 2026-12-31 起原生直调并自行递增，助手检测 OS 变化再递增一次）；2026-12-29 增加笔报告 `PenBattery`（point_data[78]，实机读 100%）、`PenAuxByte` 校验和、`PenId*`（当前笔返回占位 VID/PID=FFFF，未识别）、压力/倾斜/笔身传感 `PenByte77/PenTouchInfo` 遥测，worker 启动清零 Status；格式 `0x02`（笔尾/橡皮）映射为 HID `Invert`（bit4），`PenTailFrames/Reports` 计数，**用户实测笔尾可作橡皮擦**；`Mojito 控制中心` 新增手写笔页与概览卡片（电量/笔尖/笔尾帧、最近压力倾斜、笔身传感、120Hz/144Hz 一键切换，去掉错误的“侧键”文案）；原装笔无实体侧键，笔身滑动/捏合与笔尾点击/手压在 2026-12-30 完成接入：nxbt 0.2.1 手写笔 BLE shim 完成配对（HID mouse+consumer control 正常、PnP 电量 100%，重启后 401 唤醒自动回连）；`MojitoPen` 助手读取 HID Report ID 2（`0x0601` 双击、`0x0613/0x0612` 上/下滑（PageUp/PageDown）、`0x0619/0x0620` 捏压、`0x0623/0x0624` 笔尾），自动向 FE41 发 `08 05`+`08 06 3F` 使能并写入 `Services\mojito_pen\Status`，控制中心手写笔页新增触膜手势卡片、计数与动作映射下拉框（双击/上滑/下滑/捏压/笔尾，立即写入 Parameters 生效）；常驻 `mojito_pen` 驱动已接入 CPS8601（i2c11 @0x41）+ OCH1909 Hall（@0x0c），仅在磁吸时供电，读取 Qi `0x85/0x84` 包并写 `Present/Docked/Charging/Soc/ChargeState`，控制中心磁吸充电卡片实测显示“磁吸就位：是 · 充电：是 · 笔身电量 97%”；i2c11 命名信号量 `MojitoI2c11` 已在 `mojito_pen` 与 `mojito_bl` 中生效（2026-12-30 `mojito_bl` 首次 `BusLock` 懒创建 + PASSIVE 重试线程，12,304 B `82d9bffd…`；`mojito_pen` 改用 `OBJ_OPENIF` 打开已存在信号量并暴露 `SemValid=1`，原生切换后错误计数不增长）；2026-12-25 修复触摸 `ContactCount=out`（含 TipSwitch=0 释放记录）与真实 ScanTime，用户实测触摸正常；2ms/4ms IRQ 轮询会诱发固件 WDT，已回退 8ms；120Hz 硬件时序下手写笔可用，**144Hz 不支持（OEM 全局手写笔模式强制 120Hz；TDDI 限制）**，90/60/30 暂未支持、短期不跟进，侧键未做；`mojito_keys` 音量键；电源键 `PowerEnable=1`（动作设为关闭显示器）：短按熄屏/亮屏，**长按 5 秒 Win+X 打开电源菜单**（2026-12-24 实机验证，`Status\LongPress` 计数） |
| USB 设备直连 / host | 🟡 手动角色 | `MojitoLink`（`1209:8752`）提供 SYSTEM shell 与分块文件读写；2026-12-31 `mojito_link.exe` `6404275e…`（28,672 B）增加 function 启动自动恢复：主机 10 s 未配置/接口缺失时最多 2 次有界 `pnputil /restart-device ACPI\QCOM0C8B\0`（6 s 超时），实测重启后无人工拔插自动恢复 `ping`；2026-12-25 起改为**手动角色**：服务启动读 `RoleSwitchMode`，2=function（PC link）/1=host（外设模式，服务空闲），不再自动切换、不在运行时调用 `pnputil /restart-device`；**Mojito 控制中心 → USB 连接** 写 flag 并重启设备切换（同模式可重启重新初始化）。已知：重启后偶尔 link 不枚举，可在设备管理器重启 `Synopsys USB 3.0 Dual-Role Controller` 或用控制中心重启；禁止 `pnputil /disable-device`（见 link README §8） |
| 蓝牙 | ✅ 驱动/协议栈/8M + 手写笔配对（2026-12-30） | `nxbt` **0.2.1**（手写笔 `PenShim=1`，地址仅注册表 `PenLo/PenHi`）：完整 WCN7861 Peripheral 初始化 + 8 Mbaud 无 pacing；`Phase=transport`、`BaudActive=8000000`、`PatchSegs=1043`、`NvmSegs=59`、启动 `PhaseMs≈3.3–3.6 s`。Lenovo Tab Pen Pro 2 已配对，Windows 创建 `Bluetooth LE GATT compliant HID device` + HID mouse/consumer，PnP 电量正常，重启后 Qi 401 唤醒自动回连；`PenShim=1` 期间其他 BLE 外设不可被扫描发现（传统蓝牙不受影响）。详见 `repro/woa/wcn/README.md` §4.6 与 `repro/woa/stylus/README.md` |
| Wi‑Fi | ✅ 开源驱动主干修复 / 长期稳定性待验证 | 当前默认开源 `qcom_wlan` 26.12.19.24（AnyLaySys 源码，`oem25.inf`）修复 RadioCap 双频选择、固定 1 ms RX 轮询、WPA3‑SAE/PMF 下 RX ADDBA/A‑MPDU（Block Ack Policy 位误判、action frame 8 字节 CCMP MIC 未剥离），以及主路由 HE AP 的 ADDBA Extension element（EID 159）被误拒；同时按 Linux ath12k 修正 HE160 中心频率与 `WMI_VDEV_START_LDPC_RX_ENABLED`。实机链路 5 GHz 160 MHz 2x2 HE、2.4 Gbps；主路由 ImmortalWrt 实测清华镜像下载 ~30 MB/s（同位置主机 29.8 MB/s）、上传 23.6 MB/s，`BaActiveTid=3/Window=256`；手机 5 GHz 80 MHz 热点 100 MB 单流 135 Mbps (16.9 MB/s)、4 流 346.6 Mbps (43.3 MB/s)。19.10 自适应轮询与 19.12 busy-poll 已废弃/撤销；保留 setup/join 期 `WcnDiag` 诊断（非周期性）。旧 Erhai 闭源驱动曾出现“驱动断开→无可见 AP/关联失败 RSSI 255”，保留 WlanSvc 抑制标志、`NoWdiRoamForLimitDetection=1`、`NoWdiRoamForGatewayUnreachable=1`、电源策略与 `MojitoWiFiWatch`；长期稳定性仍待验证 |
| 电池 / 充电 | ✅ | **`mojito_batt` 0.9.1.0（`DriverBuild=0x0910`，2026-12-31）**：63,512 B `fa9f2353…`，源 `7d3fa1df…`，经 `mojito_batt_0910.sys` 服务路径加载（旧 `_099.sys` 保留）；修复 `GetSystemPowerStatus`/WMI 百分比不一致：DesignedCapacity 用 ADSP 属性16、FullChargedCapacity 固定为本次启动 `ReportFullUah`（StartDevice 占位默认 12.7Ah=49149mWh 或上次 `LearnedFullUah`），原始属性17存 `AdspFullUah` 且 SOC≥98% 学习到 `LearnedFullUah` 供下次启动；实测内核 `MaxCapacity`=WMI FCC=Design=49149mWh，GSP 24% 与 24.00% 一致（WMI 23.998% 边界取整23%）；充电阈值增 `ChargeLimitActive/EffStart/EffEnd`，ADSP Enable=1/95/100 明确为不限制常态，实测 80/75↔关闭 Ack递增/Fails=0/LastOk=1，物理限流 12400000uA；Control Center 文案已说明。历史：`mojito_batt` 0.9.0.9（`DriverBuild=0x0909`；0.9.0.8 解决传感器传输，0.9.0.9 移除开机伪拔插/通知脉冲；现网暂存 `mojito_batt_099.sys`，PnP 元数据仍显示旧 `oem7.inf`/0.9.0.8）+ `BAT0`；PD 快充遥测修复（`Charging=True`、约 32–37 W）、充电阈值 0.8.4–0.8.7 完整停充/恢复周期通过（`BATT_CHG_CTRL_LIM` prop10=0 物理停充，12.4 A 恢复，最终 80/75）；0.8.6 增加启动期通知加固；**0.8.7 将 BatteryClassInitializeDevice 提前到 StartDevice（占位注册）修复启动早期被电源管理器标记 Abandoned 的竞态**（2026-12-23 实测重启后 `ValidBatteryCount=1/AbandonedBatteryCount=0`、`AC=1 Flag=8 Pct=52`、`Win32_Battery 53%`，任务栏电池显示恢复）；**Mojito 控制中心** 电池与充电页（WinUI 3）写入 `ChargeLimitEnable/Start/End` 并显示 ADSP 回读；旧 `充电阈值` 快捷方式已清理 |
| USB-C / PD | ✅ | `mojito_ucsi` 0.3.1.0（UcmCx 轮询客户端，每秒 `GET_CONNECTOR_STATUS`，无 UcmCx attach/detach）+ `mojito_batt` 0.9.0.9 UCSI bridge；动态 host/function 角色 2026-12-24 实测（鼠标/手机/键盘 + PC 自动回切） |
| 电源模式 | ✅ | `mojito_pwr` Running/Auto，`SetErrors=0`；原生设置页 Power Mode 三档可用 |
| 音频 | ✅ 驱动就绪 | `mojito_audio` 1.1.0.6 + `mojito_batt` 0.9.0.9（音频桥不变）；扬声器与麦克风端点已枚举（`AudStage=11`、`AudAmpMask=63`）；**cleanroom 当次未做播放/录音测试** |
| 相机 | ✅ 前后摄可用 | 后摄 `mojito_cam` 1.0.0.3（`ROOT\CAMERA\0000`）；前摄 `mojito_cam_front` 1.0.6.0（`Root\MojitoCamFront`，SC820ACS）；2026-12-23 在 cleanroom 26300 实测 Camera 应用预览/拍照/前后摄切换正常；前摄色彩已可用但为固定 WB/gamma，与手机相机有差距；视频录制仍失败（MF 编码/D3D 管线） |
| 传感器 | ✅ | 加速度计/陀螺仪/环境光/近接（ToF）：`mojito_batt` 0.9.0.9 ADSP GLINK IPCRTR+FastRPC 传输 + `mojito_sensors_live.exe` 开机任务（QRTR `RESUME_TX` 流控修复，记录连续更新；2026-12-30 增加 SSC `proximity` 消息 769，distance cm 写入 record 4）+ VHF HID 驱动 `mojito_sensors` 1.0.0.8（`oem68.inf`，`Root\MojitoSensors`）；Windows 识别为 HID Ambient Light / 3D Gyrometer / 3D Accelerometer / Human Proximity Sensor，派生的 Simple Device Orientation Sensor 自动旋转正常；2026-12-30 WinRT `ProximitySensor.FromId()` 实测 `IsDetected=False DistanceInMillimeters=50`（raw 5 cm），ALS/gyro/accel 读数正常；ALS 色温固定 6500K |
| 网络/远程管理 | ✅ | `WlanSvc` Automatic、定位权限 Allow；`MojitoLink` 认证证书为自签测试证书，系统开启 testsigning |
| Android 共存 | ✅ 结构保持 | GPT 19/21 BIT1 + `PartitionDxe` 放行；cleanroom 重排 GPT/格式化 21 号分区未动 Android 分区，acpi221 后未重测 Android |
| Fedora 共存 | ✅ 结构保持 | 17 root、18 ESP 的 Fedora UKI 与 `/FW` 保留；cleanroom 后未启动 Fedora 复测 |

## 待完善 / 挂起


- **Windows 睡眠/休眠**：短按电源键熄屏、长按 5 秒打开 Win+X 电源菜单已实机验证；睡眠/休眠未做。
- **Windows 蓝牙键鼠/耳机配对与输入**：高速波特率已修复（0.1.62），配对仍未实测。
- **Windows Wi‑Fi 间歇掉线**：NCSI Bad L3 → WLAN AutoConfig 恢复动作 →
  `qcom_wlan` 重连失败（RSSI 255）；已加 WlanSvc 抑制标志与
  `MojitoWiFiWatch` 取证，长期稳定性待验证。
- **Windows Wi‑Fi 开源源码驱动（已合入 `main`）**：双频 RadioCap、固定
  1 ms RX 轮询、WPA3‑SAE/PMF 下 RX ADDBA/A‑MPDU（含 HE AP 的 ADDBA
  Extension EID 159）与 HE160 中心频率/LDPC RX 已修复；主路由 160 MHz
  下载 ~30 MB/s（与主机同位置一致）、上传 23.6 MB/s，手机热点单流
  135 Mbps / 4 流 346.6 Mbps；保留固件 Wi‑Fi 省电与 setup/join 期诊断
  （非周期性）；长期稳定性待复测；更彻底的中断方案需给 WCN0 SSDT
  添加 `GIC_SPI 141` 并重刷 UEFI。详见
  [`repro/woa/wcn/qcom-wlan/README.md`](repro/woa/wcn/qcom-wlan/README.md)。
- **Windows 相机视频录制**：Media Foundation 视频编码/D3D 类型管线限制。
- **手写笔与刷新率**：Windows 原生刷新率切换已于 2026-12-30 修复（见上表与 `repro/woa/refresh/README.md` §6），可用 `ChangeDisplaySettingsEx`/设置页或 `Mojito 控制中心` 显示页切换 30/60/90/120/144；手写笔只支持 120Hz 原生时序，30/60/90/144Hz 不产生笔帧，由 `MojitoRefreshApply` 笔优先自动处理（`PenPriority`/`BaseRefreshRate`，拿起笔→120Hz、放回磁吸→恢复用户档位）。触膜手势/笔尾点击与磁吸充电遥测已接入（见上表与 `repro/woa/stylus/README.md`）。
- **清理/复测项**：cleanroom 26300 未复测音频出声、Camera 预览/拍照、
  USB-C PD 插拔（充电与 PD 快充已在电池阈值测试中验证）、Android/Fedora
  启动；`mojito_refresh` native hook-only + `Mojito 控制中心` 已在 26300 实测（控制
  中心自包含发布、旧 Refresh/充电阈值 UI 已清理）。
- **Linux/硬件**：suspend、NPU、Fedora USB Host/OTG（用户实测接鼠标/手机
  无充电无数据，不可用；DP alt 未验证）、相机/传感器标定、RTC 持久化、
  磁吸键盘、microSD、HDR/游戏基准等见 [硬件能力矩阵](硬件能力矩阵.md)。
