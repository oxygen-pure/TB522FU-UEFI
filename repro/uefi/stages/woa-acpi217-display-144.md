# WOA acpi217：UEFI 144Hz 显示时序 + Windows 固定 3840×2560@144

> 阶段索引与当前状态见 [README](README.md) 与 [docs/status.md](../../../docs/status.md)。

**状态：2026-12-17 实机验证。** 在 acpi216（ADSP PAS/PIL + Windows 真实
电池）基础上，acpi217 把 UEFI 继承给 Windows 的 MDSS 时序从 120Hz 切到
144Hz，并用 `qcom_gpu.sys` 144v8 补丁让 Windows 也使用/报告 144Hz。

- 硬件：DSI0/DSI1 与 DPU INTF1/INTF2 为 144Hz 时序；DSI PLL0 分数
  `0x2b8d5`、锁定状态 `0x51`；DPU INTF1 2s 帧计数 288（144.00Hz）；
- Windows：`Win32_VideoController` `Current/Min/MaxRefreshRate=144`，
  3840×2560；活动会话 `EnumDisplaySettings` 唯一模式
  `3840x2560@144 bpp=32` / 当前 144；
- 显示画面正常；亮度调节正常（直接 IOCTL 设背光后滑块初始位置可能与
  实际亮度不同步，手动滑一下即同步，属已知细节）。

> 边界：本阶段 UEFI/驱动基线为固定 144 模式；**2026-12-21 补充**：
> Windows 侧已用 `qcom_gpu` 144v14 五模式补丁 +
> [`../../woa/refresh/README.md`](../../woa/refresh/README.md)
> （`mojito_refresh.sys` + `Mojito Refresh.exe`）实现 30/60/90/120/144
> 硬件时序切换（Windows 保持 144）；Windows 原生设置里的刷新率切换在
> 当时（2026-12-22）仍黑屏回滚（无钩子对照确认原厂 `qcom_gpu` 自身也会
> 失败），**2026-12-30 已由 `mojito_refresh` native hook 修复（同步
> `ctx+0x924` + MDSS 时序，详见 `repro/woa/refresh/README.md` §6）**。
> 未做游戏/3DMark/续航复测；原厂固件、
> 驱动二进制、测试证书不随仓库分发。

## 1. UEFI 侧（`MojitoDisplayTiming.c/.h`）

源码见
[`../../mojitoProductPkg/Applications/ProductCore/MojitoDisplayTiming.c`](../mojitoProductPkg/Applications/ProductCore/MojitoDisplayTiming.c)
/.h，由 [`woa-display-144.patch`](../patches/woa-display-144.patch) 接入
`ProductCore.inf` 并在 `PianoProductCore.c` 启动选项窗口之前调用
`MojitoDisplayTimingInit()`；同补丁在 `MemoryMapLib.c` 加入
`MDSS 0xAE00000/0xA0000` MMIO 映射。

时序来自 y900-linux `seamless-refresh.patch`（per bonded-DSI link：
htotal 4048/2=2024 → DSC compressed 616，vtotal 2640；hfp40/hsa16/hbp48，
vfp26/vsa2/vbp52）：

- DSI0 `0xAE94000` / DSI1 `0xAE96000`（物理偏移已含 6G `+4` 头）：
  `ACTIVE_H +0x24=0x02400040`、`ACTIVE_V +0x28=0x0A360036`、
  `TOTAL +0x2C=0x0A4F0267`、`ACTIVE_HSYNC +0x30=0x00100000`、
  `VSYNC_HPOS +0x34=0`、`VSYNC_VPOS +0x38=0x00020000`、
  `HS_TIMER_CTRL +0xBC=0x0003FD08`、`MISR_VIDEO_CTRL +0xA4=0x00010100`、
  `TIMING_FLUSH +0x1E4=1`；
- INTF1 `0xAE36000` / INTF2 `0xAE37000`：
  `HSYNC_CTL +0x08=0x02680010`、`VSYNC_PERIOD_F0 +0x0C=0x0018D080`、
  `VSYNC_PULSE_F0 +0x14=0x000004D0`、`V_START +0x1C=0x000081F0`、
  `V_END +0x24=0x001891EF`、`HCTL +0x3C=0x023F0040`、
  `DATA_HCTL +0x64=0x017F0040`、`FETCH_START +0x170=0x0018CD19`；
  `INTF_CONFIG`/`INTF_CONFIG2` 保持继承值；
- 顺序：先停 INTF1/2 timing engine（`+0x0=0`，等 2ms），写 DSI/INTF
  时序，重新使能 INTF（等 5ms），再改 PHY0 PLL0（`0xAE95000+0x500`）：
  `+0xBC=0x12`、`+0xE0=0x1A`、`+0xE4=0xD5`、`+0xE8=0xB8`、`+0xEC=0x02`、
  `+0x158=0x40`、`+0x194=0x06`、`+0x250=0x00`，读 `+0x1B0` bit0 锁相；
  帧率 = 234,178,560 / (616×2640) = 144.000000 Hz。

构建与刷写见 [`../README.md`](../README.md)；acpi217 产物指纹：

- FD（3,145,728 B）sha256
  `ecd0dc9c363c135699281d14baa2822f7dfe4afc63de9bb35aa9452bed8b9fc6`；
- 合体 BOOT target=1 sha256
  `dd9b3adc98307686d5e3691303eabe88e0155c01d70d4fac3c6ed535de93eabe`；
- 零请求页 sha256
  `c46d3fae8a49bfa474a5d19931d3be0c48403452b406e455c2f78797b43a56a6`。

## 2. Windows 侧（`qcom_gpu.sys` 144v8）

Windows 实际读取/展示刷新率的链路与补丁细节见
[`../../woa/gpu/README.md`](../../woa/gpu/README.md) 第 3 节与
[`patch_qcom_gpu_144.py`](../../woa/gpu/patch_qcom_gpu_144.py)：
在原始 Erhai `qcom_gpu.sys`（26.12.4.137，220,808 B，sha256
`72112edd…`）上修 15 个 32-bit 指令字 + `.rdata` 刷新率表项 0→144，
重点是 setter 显示状态兜底分支改为成功，否则表项 0=144 会卡联想徽标。
签名后大小 220,688 B、sha256
`f289fbf417156072bee1a703c064864cc548d42ad9d0ee3e3a420a5bd4442514`；
就地替换旧 DriverStore 目录的 `qcom_gpu.sys`（pending rename，重启两次）。

## 3. 实机验证记录

- UEFI/硬件：`verify_disp.ps1`（physdiag 读 MDSS 寄存器 + INTF 帧计数）：
  DSI/INTF 寄存器与上表一致，`PLL0 frac hi=2 mid=0xb8 lo=0xd5 status=0x51`，
  `INTF1 frames 2s: delta=288 (144.00 Hz)`；
- Windows：`Win32_VideoController` `CurrentRefreshRate=144`，
  `MinRefreshRate=144`，`MaxRefreshRate=144`，3840×2560；
  活动会话 `EnumDisplaySettings` 为 `3840x2560@144 bpp=32`；
- 重启后仍保持 144（正常重启/多次冷启动）；`mojito_bl` 背光正常；
- 亮度同步：不要用 `\Device\ErhaiBacklight` IOCTL 直接写背光（会绕过
  `qcom_gpu`/Windows 亮度缓存，滑块约 25% 而实际约 75%）；改用 WMI
  `WmiMonitorBrightnessMethods.WmiSetBrightness(0, 75)`，实测
  `WmiMonitorBrightness.CurrentBrightness=75`、`mojito_bl Status.Code=2567`。
  若已经用原始 IOCTL 设过，调用一次 WmiSetBrightness 即可同步。

## 4. 排错与恢复

- 若开机卡 Lenovo 徽标转圈：多为把刷新率表项 0 改成 144 但没打
  setter 兜底补丁（`0x140012058` 分支仅 120 返回成功）；MojitoLink
  服务仍可通过 USB 响应，重新上传原始签名 `qcom_gpu.sys` 并用
  pending rename 重启两次即可恢复；
- 若活动会话枚举到 0 个模式：检查是否误 NOP 了 `0x140012434` 的三处
  分支；固定 144 不需要放开多模式分支；
- 不要把注册表 `GraphicsDrivers\Configuration\BOE...` 仍为 120 当作
  失败；以活动会话 `EnumDisplaySettings` / `Win32_VideoController` /
  寄存器读回为准。