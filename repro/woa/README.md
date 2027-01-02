# Windows on ARM（WOA）复现索引

Windows 11 ARM64 线（WOA）与 Fedora 线并行，共用同一份合体 BOOT 固件。
**当前标准流程是官方 26300 ISO cleanroom**：见
[cleanroom-26300/README.md](cleanroom-26300/README.md)。方案 B（纯 WOA）为主用
路径，方案 A（三系统）保留同一自动化流程可复现；2026-12-28 自动化已覆盖
开源 `qcom_wlan 26.12.19.37` 构建、`nxbt 0.2.1`、DWM `dwmredir.dll` 补丁
（`configure_cleanroom.ps1` 自动应用，重启生效）与控制中心 staging。
**2026-12-31 晚新增 v3 GPU 栈 overlay**：[gpu/v3/README.md](gpu/v3/README.md)
（Erhai 源码 KMD **`27.1.2.8`** + 官方 v3 UMD，原生五档刷新/触控/笔/D3D11-12/
Vulkan/Iris H.264+HEVC 硬解播放已实机验证；2027-01-02 攻坚 4 起 KMD 内
`mojito_zap.c` 完成 GPU ZAP PAS/PIL、`mojito_batt 0.9.2.4` 完成 Windows ADSP
加载、UEFI acpi230 静态 `GPU0` 且不再预写 144 Hz；视频修复需要本机原厂
`vpu35_4v.mbn`，见 v3 README §1.2；cleanroom 默认仍是 137，可用
`stage_external.sh --gpu-v3-zip` + `--adsp-fw` 接入 v3+HT4（全新 9008 cleanroom
的 v3+HT4 重跑待 HT2 执行））。

## 标准化构建/部署入口（2026-12-25）

- [`build_all.sh`](build_all.sh)：构建全部自写驱动/工具（`mojito_ufs`/`touch`/
  `keys`/`batt`/`ucsi`/`audio`/前后摄/传感器/`bl`/`pwr`/`refresh`/`nxbt`/
  **`qcom_wlan 26.12.19.37`**/`mojito_link`/`mjt_init`），产出设备部署树
  `deploy/` 与 WinPE helper stage `stage/`；`refresh` 同时构建旧 137 hook
  `deploy/services/mojito_refresh.sys` 和 v3 用状态/笔时序变体
  `deploy/gpu_v3/mojito_refresh_v3_diag.sys`；可选
  `QCOM_SENSORS_ORIG`/`SENSOR_CONFIG_DIR`/`SENSOR_PERSIST_DIR` 生成补丁后的
  `qcom_sensors.exe`；`CONTROL_CENTER_OUT=<dotnet publish 输出目录>` 自动 staging
  控制中心（含 `install.ps1`）。
- [`cleanroom-26300/src/stage_external.sh`](cleanroom-26300/src/stage_external.sh)：
  放入 Erhai 参考包中的 `pkg_smmu`/`pkg_gpu` 与证书、设备固件、`devcon.exe`、
  `qcom_sensors.exe`，默认生成并签名 144v14 `qcom_gpu.sys` + UMD 内存补丁；
  保留 `build_all.sh` 构建的开源 `pkg_wlan`，不再用 Erhai 旧闭源 Wi-Fi 覆盖；
  `--gpu-v3-zip` 接入 v3 包（`--gpu-fw` 必带本机原厂 `gen80000_zap.mbn`，拒绝
  Erhai 签名版 `c67fa4d6…`），`--adsp-fw <dir>` 校验/复制 68 个原厂 ADSP
  文件到 `deploy/firmware/mojito_adsp`（`install_all.ps1` 复制到
  `drivers\mojito_adsp`）。
  **`qcom_wlan` 更新纪律**：cleanroom Stage/离线首启绑定仍是首选；19.34 起
  在线 `/install` 与 `restart-device` 已在有界 Stop 修复下实测 `RC=0`
  （4–15 s，独立 SYSTEM 任务执行）；旧版（<19.34）禁止在线 `/install`。
  详细规则/应急恢复见
  [`docs/WOA-qcom_wlan-更新说明.md`](../../docs/WOA-qcom_wlan-更新说明.md)。
- [`cleanroom-26300/src/prepare_cleanroom_media.sh`](cleanroom-26300/src/prepare_cleanroom_media.sh)：
  官方 ISO → WinPE WIM / 9 GiB install 镜像 / helper ESP。
- **9008 前与 QFIL 076**：进入 9008、原厂 076 QFIL 全量恢复、纯 B 方案 stock GPT
  读取的手工标准化步骤见 [`docs/WOA-预9008与QFIL-076标准流程.md`](../../docs/WOA-预9008与QFIL-076标准流程.md)。
- `install_all.ps1`（Stage→重启→Devices）+ `configure_cleanroom.ps1` +
  `check_cleanroom.ps1`：设备端两阶段驱动部署与 post-install 配置/检查；
  `configure_cleanroom.ps1` 自动调用 `install_dwm_patch.ps1 -Auto` 安排 DWM
  补丁（重启生效，`-SkipDwmPatch` 可关闭），`check_cleanroom.ps1` 检查
  `dwmredir.dll` SHA/state。
- 完整命令见 [`cleanroom-26300/README.md`](cleanroom-26300/README.md) §1.1。

## 当前状态与重要说明

详见 [docs/status.md](../../docs/status.md#windows-11-arm64woa-线)。

- 标准固件快照 **acpi221**（EbsMarkerDxe 三套 winload 布局，支持 Windows
  更新 26100.10248/10251/10253）；作者机当前运行 **acpi232/seq=232**（2027-01-02
  攻坚 4 + 攻坚 3：在 acpi229 WCN0 `GIC_SPI 141`→GSIV 173 中断 + `Pptt.aslc` 基础上，
  静态 `GPU0`，GPU ZAP/ADSP/144 Hz 显示所有权迁回 Windows 驱动 + KEY0 `_CRS` 资源补全；DWC3 仍由 UEFI
  保留交接，Hibernate 未实现）。cleanroom 26300
  已部署 `qcom_smmu`/`qcom_wlan` 26.12.19.37（`oem89.inf`；ACPI 中断事件驱动）、**2027-01-02 起作者机 GPU 为 v3 栈 `qcom_gpu` 27.1.2.8（`oem97.inf`；Erhai 源码 KMD + KMD 内 ZAP 认证 + 官方 v3 211 UMD + 本机原厂 `vpu35_4v.mbn`；视频硬解修复，旧 137 144v14+idle-timer 保留回滚）**、`nxbt` 0.2.1、
  `mojito_keys`（1.0.1.0，消费 ACPI KEY0 `_CRS`）、`mojito_batt` 0.9.2.4（`DriverBuild=0x0924`，Windows ADSP 加载 68 文件，`AdspLoadStatus=0`；当前构建 `002e3682…` 含 UCSI 超时/Ask 失败/GLINK 诊断/CancelFrpcPending；S0ix 506/507 已复测）、`mojito_ucsi` 0.3.2.0（`2cc371c5…`，`SetDataRole`/`SetPowerRole` 返回 `STATUS_NOT_SUPPORTED`，live 更新后 Polls/Fails=0）、`mojito_audio` 1.1.0.6、
  `mojito_cam` 1.0.0.3、`mojito_cam_front` 1.0.6.0、`mojito_touch` **1.3.30.3**（`oem20.inf`，`274e9312…`，ACPI TCH0 `_CRS` + `\\.\MojitoTouch` 控制设备 IOCTL；1.3.30.0/1.3.30.1/1.3.30.3 已实测，1.3.30.3 重启后 `ControlInterfaceStatus` 删除、`Phase=frames-valid`/`FrameBad=0`/`FwRecoveryCount=0`/`PenArmAck=3`）、
  `mojito_sensors` 1.0.0.8（cleanroom 修复为最小配置 `qcom_sensors.exe` `f6c0b2b1…` + 清理 `ProgramData\Qualcomm\Sensors`）、`mojito_bl`（共享 i2c11 信号量+懒创建）、
  `mojito_pwr`、`mojito_refresh`（v3 栈为 status/diag 变体，unsigned 17,944 B `5f9e690b…`/实机签名体 `c2018731…`，`Reserved[0]` bit0 报告原生能力；cleanroom 137 默认仍为 native hook-only `4e92988d…`）、`MojitoRefreshApply` 20,480 B
  `7c74b276…`（BaseRefreshRate 首次 60Hz 保护 + 优先 `\\.\MojitoTouch`/`\\.\MojitoPen` IOCTL、注册表回退）、`MojitoPen.dll` 27,648 B `541dd4af…`、`mojito_pen.sys` 24,600 B `1b5917ea…`（`\\.\MojitoPen` QUERY/ACTIVITY + `IRP_MJ_SHUTDOWN` 关机清理）与 `MojitoControlCenter.dll` 238,592 B `5655CF89…`；Wi‑Fi 连接、PD 快充遥测与
  `mojito_batt` 充电阈值（80/75）在 cleanroom 实测通过；桌面 `充电阈值`/
  `Mojito Refresh` 旧 UI、启动项和任务已淘汰，统一由 WinUI 3 `Mojito 控制中心`
  提供充电阈值、五档硬件刷新率（已实测、持久化）与 USB 手动角色。2026-12-24 起部署 `mojito_batt` 0.9.0.8（新增 ADSP GLINK IPCRTR/FastRPC 传感器传输，
  后续 0.9.1.0 保留传输并修复容量/阈值诊断）+ `mojito_sensors` 1.0.0.8
  VHF HID 传感器驱动：Windows 原生环境光/陀螺仪/加速度计、ADS610X0 ToF
  Human Proximity（`Windows.Devices.Sensors.ProximitySensor`）与 Simple Device
  Orientation 自动旋转已实测可用（见 [`sensors-win/`](sensors-win/README.md)）。
- 2026-12-21 前各驱动 README 中的“Windows 11 Pro 26200”实机验证记录仍是
  其功能和哈希的原始验证环境；2026-12-22 cleanroom 26300 重新验证了
  驱动安装/设备状态/显示 144Hz/DWM/电池/蓝牙状态、Wi‑Fi 联网、PD 快充与
  充电阈值；2026-12-23 在 cleanroom 26300 复测了前后摄 Camera 应用
  预览/拍照/切换（后摄 1.0.0.3、前摄 1.0.6.0）；**音频出声未在 cleanroom
  重新实测**（以各 README 为准，不重复宣称）。
- **刷新率切换（2026-12-30 旧 137 钩子修复；2026-12-31 v3 原生重验）**：
  137 栈用 `mojito_refresh` native hook-only 同步 `qcom_gpu` `ctx+0x924` 与 MDSS；
  **v3 栈（`qcom_gpu` 27.1.2.8，UEFI acpi230 起不再预写 144）KMD 原生实现 30/60/90/120/144 时序**，配
  `mojito_refresh_diag`（状态/笔时序，`Reserved[0]` bit0 报告原生能力）
  让 `MojitoRefreshApply` 走原生 `ChangeDisplaySettingsExW`；实测五档全通过、
  重启后对齐保存档、触控/笔与 `ModeSwitchSeq` 逻辑保留。根因/细节见
  [`refresh/README.md`](refresh/README.md) §6 与 [`gpu/v3/README.md`](gpu/v3/README.md)。
- **标准化第 2 项（2027-01-02，笔/磁吸遥测控制接口）**：`mojito_pen` 新增
  WDM 控制设备 `\\.\MojitoPen`（`\Device\MojitoPen` + DOS 符号链接；共享头
  [`include/mojito_pen_api.h`](include/mojito_pen_api.h)），`QUERY 0x222500`
  返回 `HallNear`/`Docked`/`Present`/`HidActivity` 等，`ACTIVITY 0x222504`
  递增并镜像 `HidActivity`；`MojitoRefreshApply` 优先查询 IOCTL，`MojitoPen`
  助手优先 ACTIVITY IOCTL，旧 `Status` 注册表保留兼容回退。实测
  `mojito_pen.sys` `1b5917ea…`（24,600 B）live 启停、`QUERY`/`ACTIVITY`、
  `ControlQueries` 随 helper 轮询增长、registry 镜像正常，`MojitoRefreshApply`
  `7c74b276…`（20,480 B）与 `MojitoPen.dll` `541dd4af…`（27,648 B）已部署。
- **标准化第 1 项（2027-01-02，触摸控制接口）**：`mojito_touch 1.3.30.x`
  新增 KMDF 控制设备 `\\.\MojitoTouch`（共享 ABI 头
  [`include/mojito_touch_api.h`](include/mojito_touch_api.h)），提供
  `QUERY`/`BUMP_MODE`/`SET_PEN` IOCTL；`MojitoRefreshApply` 与控制中心源码
  改为优先 IOCTL、旧 `Status` 注册表路径保留兼容回退，驱动继续镜像状态并
  采纳旧注册表写入。细节与部署注意见
  [`touch-hid/README.md`](touch-hid/README.md) 2027-01-02 1.3.30.x 节。

## 目录

| 目录 | 内容 |
| --- | --- |
| [cleanroom-26300/](cleanroom-26300/README.md) | 官方 Windows 11 ARM64 26300 ISO cleanroom 全流程与脚本（helper、WIM/BCD、GPT/install、ESP、EDL、两阶段驱动部署、post-install 配置/检查） |
| [ufs-winpe/](ufs-winpe/README.md) | UFS Storport 驱动 `mojito_ufs`、旧 WinPE 离线安装与维护型 helper 源码/历史流程（旧 ufs22–ufs28 方法已由 cleanroom 取代，仍为驱动源码归档） |
| [touch-hid/](touch-hid/README.md) | 已安装 Windows 的 NT36536 KMDF/VHF HID 驱动 `mojito_touch`（**1.3.30.3**，`oem20.inf`：含 ContactCount/ScanTime 修复、笔尾橡皮/电量遥测、`PenWant`/`PenArm`/`WorkerSeq` 120Hz 重使能、`ModeSwitchSeq` 切档 FD/FE WDT 抑制、D0Entry 失败清理、ACPI TCH0 `_CRS` 资源与 `\\.\MojitoTouch` 控制设备 IOCTL；笔仅 120Hz 原生时序可用，自动切换由 refresh 助手完成） |
| [touch-winpe/](touch-winpe/README.md) | 历史 WinPE Setup 触屏 WDM + `SendInput` relay |
| [keys-hid/](keys-hid/README.md) | 实体音量/电源键 KMDF+VHF 驱动 `mojito_keys` |
| [link/](link/README.md) | USB 设备模式 PC 直连 `MojitoLink`（SYSTEM shell + 文件读写） |
| [wcn/](wcn/README.md) | WCN7861 Wi‑Fi（`qcom_smmu`/`qcom_wlan` 安装与 catalog；含开源 `qcom-wlan/` 驱动源码/构建（已合入 `main`））与蓝牙 `nxbt` |
| [gpu/](gpu/README.md) | **当前 v3 栈见 [gpu/v3/](gpu/v3/README.md)**（Erhai 源码 KMD 27.1.2.8 + `mojito_zap.c` KMD 内 ZAP 认证补丁/构建/打包/安装/验证脚本 + probes；Iris 视频硬解修复与 stock VPU/ZAP 固件要求见 v3 README §1.2；旧 26.12.31.6/`oem86` 保留回滚）；[gpu/README.md](gpu/README.md) 保留旧 `qcom_gpu` 26.12.4.137 144v8/v14 补丁与回滚历史 |
| [dwm-stack-patch/](dwm-stack-patch/README.md) | DWM `0xc00000fd` 根因修复：`dwmredir.dll` LPC Port Thread 栈 128 KiB→1 MiB 补丁、安装/回滚脚本与 minidump 分析 |
| [backlight/](backlight/README.md) | KTZ8869A/B 背光驱动 `mojito_bl` |
| [stylus/](stylus/README.md) | Lenovo Tab Pen Pro 2：BLE 配对、`MojitoPen` 触膜手势/`HidActivity` 助手（FE41 触膜使能/手势映射）与 `mojito_pen` CPS8601+OCH1909 磁吸充电遥测驱动；配合 refresh 助手自动笔优先 120Hz |
| [refresh/](refresh/README.md) | 刷新率内核驱动两个变体：137 用 native hook-only `mojito_refresh`，v3 用 `mojito_refresh_diag`（status/笔时序，`Reserved[0]` bit0 原生能力）；`MojitoRefreshApply.exe` 动态刷新/笔优先自动 120Hz 与 26300 已知问题 |
| [control-center/](control-center/README.md) | WinUI 3 `Mojito 控制中心`（充电阈值、原生显示 API 刷新率切换/常亮、USB 手动角色；`WindowsAppSDKSelfContained=true` 自包含发布；仅 144Hz 持久化启动模式，助手 `MojitoRefreshApply` 20,480 B `7c74b276…`（BaseRefreshRate 首次 60Hz 保护 + touch/pen 控制 IOCTL 优先/注册表回退）） |
| [battery/](battery/README.md) | 电池/充电 miniport `mojito_batt` 0.9.2.4（`DriverBuild=0x0924`：电池类 0.8.7.0 修复 + UCSI bridge + AudioReach GPR 桥 + PD 遥测 + 充电阈值/物理停充 + GLINK IPCRTR/FastRPC 传感器传输 + 稳定容量遥测/阈值诊断 + **Windows 侧 ADSP PAS/PIL 加载** `mojito_adsp.c/.S`，绑核 SMC/清零 metadata）；旧 `charge-limit/` 仅历史归档，UI 已并入控制中心 |
| [usbc/](usbc/README.md) | Windows 原生 UCSI/PD 驱动 `mojito_ucsi`（0.3.1.0 UcmCx 轮询，导出 Type-C 状态；扩展坞 PD 充电时 `Connected/StatusRaw=0` 为 ADSP PPM 上报限制，见 usbc README 已知限制） |
| [power/](power/README.md) | 电源模式 SCMI CPU 驱动 `mojito_pwr` |
| [diagnostics/](diagnostics/README.md) | 启动/重启卡转圈与 PC link 不枚举取证采集器 `MojitoBootWatch`（AtStartup SYSTEM 任务；只读取事件日志/PnP/MojitoLink/qcom_wlan/EBS 到 `C:\ProgramData\MojitoDiag\boot`；2027-01-01 已真机部署，AST/`-CollectOnly`/任务运行验证通过） |
| [audio/](audio/README.md) | `mojito_audio` 扬声器 + WCD9390 麦克风（WaveRT）与 ACF/拓扑生成 |
| [camera-win/](camera-win/README.md) | 后摄 OV02B10 `mojito_cam` + 前摄 SC820ACS `mojito_cam_front` AVStream 相机驱动 |
| [sensors-win/](sensors-win/README.md) | SSC 传感器链路（QRTR `RESUME_TX` 流控）+ VHF HID 传感器驱动 `mojito_sensors` 1.0.0.8：环境光/陀螺仪/加速度计/Human Proximity（ADS610X0 ToF）+ Simple Device Orientation |
