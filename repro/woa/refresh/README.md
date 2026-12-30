# Windows 硬件刷新率切换（mojito_refresh 内核驱动）

**状态：2026-12-30（笔优先自动 120Hz 落地；内核驱动 2026-12-25 hookless 未变）。
内核驱动 `mojito_refresh.sys` 继续保留；旧的独立
`Mojito Refresh.exe`、桌面/启动快捷方式与 `MojitoRefreshDriver` 任务已淘汰。**
刷新率 UI 统一由 WinUI 3 **`Mojito 控制中心`** 提供（见
[`../control-center/README.md`](../control-center/README.md)）：它通过本驱动
IOCTL `0x222080` 切换 30/60/90/120/144 Hz 硬件时序并把选择持久化到
`Services\MojitoControlCenter\Parameters\RefreshRate`。登录后 +20 s 的
`MojitoRefreshRestore` 任务（`MOJITO\<User>` 交互会话）运行
`MojitoRefreshApply.exe`：插电应用保存值；用电池且保存 144/`DynamicRefresh=1`
时按最近输入在 120 Hz（活跃，兼容手写笔）与 60 Hz（空闲 8 s）间自动切换
（软件动态刷新，非 Windows 原生 DRR；控制中心显示页有开关）。2026-12-30 起同
一助手提供**笔优先自动切换**（`PenPriority=1`）：笔离开磁吸位或触摸膜有动作即
切 120Hz 并让 `mojito_touch` 重发笔使能/扫描，放回磁吸恢复 `BaseRefreshRate`
保存的用户档位；详见下文“手写笔与刷新率”。Windows 原生“设置 → 显示 → 高级显示”
刷新率切换仍黑屏后回滚，未修复（待完善）。

在 acpi217 固件、`qcom_gpu` 144v14 五模式补丁（见
[`../gpu/README.md`](../gpu/README.md)）与 `mojito_refresh.sys` 下：

- 30/60/90/120/144 Hz 五个硬件时序通过 IOCTL 直接切换本机 MDSS
  DSI/INTF/PLL 时序（Windows 自身保持 3840×2560@144 模式）；
- 当前部署的 `mojito_refresh.sys` 为 **hookless 版**（源
  `59e297a3…`，签名产物 17,944 B `bdf4cd18…`）：`EnsureAutoPatched()`
  默认直接返回，不安装任何 `qcom_gpu` 运行时补丁，只用 IOCTL 提供服务；
- Windows 原生设置选择非 144 Hz 时，`qcom_gpu` 的 legacy Blt
  Present/内部帧缓冲路径会把 SSPP 切到全黑缓冲，约 15 秒后 Windows
  自动回滚。**已用无钩子对照测试确认原厂 `qcom_gpu` 自身也会黑屏**
  （见 §6），因此这不是 `mojito_refresh` 钩子造成的，CommitVidPn 提前
  返回也无法绕过该路径；原生设置切换仍需后续工作。
- **手写笔与刷新率（2026-12-23 记录，2026-12-30 自动笔优先落地）**：OEM 在
  Android 中明确说明开启全局手写笔功能时刷新率会降到 120Hz；Windows 侧实测
  NT36536 手写笔只在硬件 120Hz 时序下产生笔帧（144/90/60/30Hz 均无笔帧；
  尝试 144 + 额外垂直消隐/改 PLL 会破坏面板/TDDI，已放弃）。2026-12-30 起
  `MojitoRefreshApply.exe` 自动处理：`PenPriority=1`（默认）时，笔离开磁吸位
  （`Services\mojito_pen\Status\HallNear=0`）、触摸膜报告（`HidActivity` 递增，
  包括拿起笔的 `0x0605`）或 TDDI 笔帧任一出现即切换到 120Hz，并向
  同时写 `PenWant`（目标 120Hz 为 1，否则 0）与递增的 `PenArm`，让
  `mojito_touch 1.3.28.0` 在 120Hz 下执行规范化笔使能、在 144Hz 下关闭笔引擎
  （避免 FD/FE WDT）；助手还跟踪 `WorkerSeq` 在触摸 worker 重启时重发使能；
  笔放回磁吸位后
  恢复用户选择的档位。用户真实选择保存在 `BaseRefreshRate`；笔模式期间
  `RefreshRate` 临时暴露为 120，避免控制中心启动时的 `ApplySavedRefreshIfNeeded`
  把基础档位（如 144）盖回正在使用的笔时序；助手还每 200ms 读回实际 MDSS
  时序，发现被外部改掉会重新施加目标并重发 `PenArm`。实测（2026-12-30）：
  磁吸位保持 144Hz，拿起笔自动 120Hz 且笔首次接触即可用，放回磁吸恢复
  144Hz；30/60/90/144Hz 下真实笔帧仍不可用（TDDI 原生 120Hz 限制）。

## 1. 组成与文件

```text
repro/woa/refresh/
├── README.md
└── src/
    ├── mojito_refresh.c   # 内核驱动：MDSS 时序切换（qcom_gpu 钩子代码保留但默认关闭）
    └── build.sh           # 编译/签名 mojito_refresh.sys
```

- 驱动服务名 `mojito_refresh`，设备接口 `\Device\MjtRefresh`
  （符号链接 `\DosDevices\MjtRefresh`），IOCTL `0x222080`。
- 刷新率选择与持久化在 WinUI 3 `Mojito 控制中心`；旧
  `Mojito Refresh.exe`（9,728 B，历史 sha256 `e85134ff…`）、
  `mojito_rate_ui.c`/`build_ui.sh` 已从仓库与设备移除，不再构建或安装。
- 作者机构建产物指纹（重建时间戳/签名时间不同会改变哈希）：
  - `mojito_refresh.sys`（当前部署的 hookless 版）17,944 B，sha256
    `bdf4cd1885e97b5dcd55f02ad682af39ae416863807b0b45a8e218139a1d68e3`；
    历史/研究版本：hook-only 尝试版 `b757e6b1…`（18,456 B，未修复原生
    设置）、旧 hook+skip `c1353038…`（18,456 B，26300 登录可能触发 DWM
    栈溢出）
  - 源文件：`mojito_refresh.c` `59e297a3…`（hookless 当前版）。

## 2. 工作原理

### 2.1 MDSS 时序表（3840×2560，DSC）

驱动把 MDSS 寄存器页映射为非缓存 I/O：

- INTF1/INTF2：物理基址 `0x0AE36000` / `0x0AE37000`（映射 `0x2000`）；
- DSI0/PHY0/DSI1：物理基址 `0x0AE94000`（映射 `0x3000`）。

| 刷新率 | DSI HV (`+0x24`) | DSI V (`+0x28`) | DSI TOT (`+0x2c`) | DSI HS (`+0x30`) | DSI VS (`+0x38`) | INTF Vperiod (`+0x0c`) | PLL lo/mid/hi |
|---:|---|---|---|---|---|---|---|
| 144 | `0x02400040` | `0x0a360036` | `0x0a4f0267` | `0x00100000` | `0x00020000` | `0x0018d080` | `0xd5` / `0xb8` / `0x02` |
| 120 | `0x025a005a` | `0x0b120112` | `0x0b2b02a9` | `0x001a0000` | `0x00020000` | `0x001dc338` | `0x48` / `0xab` / `0x02` |
| 90 | `0x02ea00ea` | `0x0a360036` | `0x0a4f03d9` | `0x00100000` | `0x00020000` | `0x0027b820` | `0xec` / `0xc3` / `0x02` |
| 60 | `0x025a005a` | `0x0b120112` | `0x165702a9` | `0x001a0000` | `0x00020000` | `0x003b8670` | `0x48` / `0xab` / `0x02` |
| 30 | `0x025a005a` | `0x0b120112` | `0x2caf02a9` | `0x001a0000` | `0x00020000` | `0x00770ce0` | `0x48` / `0xab` / `0x02` |

`CMD_APPLY` 的实际切换顺序（已在作者机验证不会丢链路/黑屏）：

1. 在旧时序仍输出时重调 PHY PLL（`CORE=0x12`、`DEC=0x1a`、写
   `LO/MID/HI`、`LOCKDET=0x40`、`LOCKDLY=0x06`、`CMODE=0x00`，轮询
   `PLL_STATUS` bit0 锁定）；
2. 关闭 INTF1/INTF2 并等待 10 ms，让旧帧完整结束；
3. 写 DSI0/1 与 INTF1/INTF2 的新时序，等待 2 ms；
4. 重新使能 INTF1/INTF2，等待 5 ms 返回。

`CMD_STATUS` 返回当前 DSI/INTF/PLL 寄存器值；UI 根据寄存器匹配表显示
“当前硬件刷新率”。

### 2.2 qcom_gpu 运行时钩子（研究代码，当前默认关闭）

源码中保留了 `qcom_gpu` 的 `DxgkDdiCommitVidPn`（RVA `0x29ec8`）setter
调用点 `0x2a0d8`（原字 `0x97ff9f39`）钩子研究代码：跳板先调用 setter
`0x140011dbc`，再调用 `MjtRefreshHook(ctx, rate)` 重写 MDSS 时序并跳到
清理路径 `0x2a114` 提前返回，另含旧 `0x2c34c` legacy-surface skip 代码。
**当前 hookless 版 `EnsureAutoPatched()` 直接返回，不安装任何钩子/skip**；
驱动只提供 IOCTL `0x222080` 的 `CMD_APPLY`/`CMD_STATUS` 服务。

原因：2026-12-22 晚在 26300 cleanroom 上先用 hook-only 版尝试修复原生
Settings 切换，并用无钩子诊断版做了对照，结果两者都出现黑屏回滚（见
§6）。钩子安装前会校验 `qcom_gpu` 144v14 五模式特征字（`0x11dbc` 入口
`0xd10243ff`、`0x11dc4` 字 `0x51007828`、`0x11dcc` 字 `0x7101f91f`），
不匹配则拒绝打补丁并报告 `installed=0`。驱动服务设为 `start=auto`
（`sc config mojito_refresh start= auto`）并保持 Running；旧
`MojitoRefreshDriver` 计划任务已移除，开机由服务自启动，刷新率恢复由
控制中心注册的 `MojitoRefreshRestore` 任务完成。

## 3. 构建

依赖与 `repro/woa/backlight/`、`repro/woa/battery/` 相同：clang-19 +
lld-link + WDK Kernel 10.0.26100.0 ARM64（含 `aux_klib.lib`），以及
`osslsigncode` + 本地测试签名证书。

```bash
SDK_PKG=/path/to/sdk/pkg \
CLANG_BIN=/path/to/clang-19/bin \
CERT=/path/to/mjt.crt KEY=/path/to/mjt.key \
OSSLSIGNCODE=osslsigncode \
  bash repro/woa/refresh/src/build.sh /path/to/YARP /tmp/refresh_out
# 产物: /tmp/refresh_out/mojito_refresh_unsigned.sys + mojito_refresh.sys
```

刷新率前端不在本目录构建；WinUI 3 控制中心在 Windows 上构建，见
[`../control-center/README.md`](../control-center/README.md)。

## 4. 安装（测试签名环境）

1. 先完成 `repro/woa/gpu/README.md` 第 3 节的 `qcom_gpu` 144v14 五模式
   补丁与就地替换，并确认 144 Hz 正常启动；
2. 部署驱动（作者机用 `MojitoLink` 的 SYSTEM `exec`）：

```bat
copy /Y C:\Windows\Temp\mojito_refresh.sys C:\Windows\System32\drivers\mojito_refresh.sys
sc create mojito_refresh type= kernel start= auto ^
  binPath= C:\Windows\System32\drivers\mojito_refresh.sys ^
  DisplayName= "Mojito MDSS Refresh Timing"
sc start mojito_refresh
```

3. 确保服务开机自启（无需旧 `MojitoRefreshDriver` 计划任务）：

```bat
sc config mojito_refresh start= auto
sc failure mojito_refresh reset= 86400 actions= restart/3000/restart/5000/restart/10000
```

4. 安装 WinUI 3 `Mojito 控制中心`；它的 `install.ps1` 会清理旧
   `Mojito Refresh.exe` 与 `MojitoRefreshDriver` 任务，并注册
   `MojitoRefreshRestore`（SYSTEM，开机 +20 s）。

## 5. 使用与验证

- 打开 `Mojito 控制中心` → 显示页，选择 30/60/90/120/144 Hz；控制中心
  通过本驱动 IOCTL 切换 MDSS 时序并显示当前硬件刷新率，成功后将选择写入
  `RefreshRate`。登录后任务 `MojitoRefreshRestore` 运行
  `MojitoRefreshApply.exe`：插电应用 `RefreshRate`；电池 + `RefreshRate=144`
  + `DynamicRefresh=1` 时 8 s 无输入降到 `BatteryIdleRate`（默认 60），有输入
  升到 `BatteryActiveRate`（默认 120），参数在
  `Services\MojitoControlCenter\Parameters` 下。
- 作者机实测：30/60/90/120/144 五档均能切换，画面/触控正常；
  `Get-CimInstance Win32_VideoController | Select CurrentRefreshRate`
  在硬件时序切换下保持 144；v14 `qcom_gpu` 向 Windows 枚举出 5 个模式
  （3840×2560 @ 30/60/90/120/144），但 **原生 Windows 设置切换仍未修复**
  （见 §6）。
- **手写笔自动切换（2026-12-30 实机验收；1.3.28 触摸/首次拿笔回归修复后）**：`Parameters\PenPriority`（默认 1）
  开启；`BaseRefreshRate` 保存用户真实档位（Control Center 改刷新率时更新），
  笔离座/触膜活动期间硬件与 `RefreshRate` 临时为 120Hz，放回磁吸恢复
  `BaseRefreshRate`。用户实测“拿笔自动 120、第一下可用、放回自动回 144”；
  30/60/90/144Hz 本身仍不支持笔（需 120Hz 原生时序）。
- **26300 cleanroom 验证（2026-12-22，hookless 版）**：重启登录后
  `dwm.exe` 稳定（无 `0xc00000fd`）；通过同一 IOCTL 路径依次切换
  30/60/90/120/144 并回到 144，DSI/INTF/PLL 寄存器与模式表逐项一致，
  DWM 无异常事件。2026-12-25 控制中心已接管选择与持久化，旧 UI 已移除。
- 检查服务：`sc query mojito_refresh` 应为 `RUNNING`、`StartType=Automatic`；
  检查控制中心任务：`Get-ScheduledTask -TaskName MojitoRefreshRestore`。
- 回退：`sc stop mojito_refresh` 卸载会解除 MDSS 映射；当前 hookless 版
  不修改 qcom_gpu；重启后硬件回到 UEFI 设定的 144 Hz。

## 6. Windows 原生刷新率切换（未修复，待完善）

**现状**：在 Windows“设置 → 显示 → 高级显示”选择 120 Hz（或其他
非 144 模式）后，画面变黑，约 15 秒后 Windows 自动回滚到 144 Hz；
“保留这些显示设置?”确认框在物理屏幕上不可见。当前可用方案是
`Mojito 控制中心` 显示页的五档硬件时序切换。

**无钩子对照测试（2026-12-22 19:33，官方 26300 cleanroom）**：
使用不安装任何 `qcom_gpu` 补丁的诊断驱动（`installed=0`、`mode=0`、
`qcomBase=0`），在原生 Settings 里选择 120 Hz，并直接读 MDSS 寄存器
（`INTF1 +0x0c`、`DSI0 +0x24`、PHY PLL）与 SSPP0（`0xAE05000`）：
- 144 Hz 起始：SSPP S0=`e92fe000`，格式 `0x236ff`，像素采样
  `ffeef5f9…`（有桌面内容）；INTF1 period=`0018d080`、DSI0 H=`02400040`、
  PLL=`d5/b8`；
- 选 120 后 T+1…T+15：Windows 报告 `3840x2560@120`，但 MDSS 时序寄存器
  **始终未变**（仍是 144 的 `0018d080/02400040/d5/b8`）；SSPP 在 T+1
  已切到 S0=`eddfe000`、格式 `0x237ff`，像素采样 `ff000000`（全不透明
  黑）；
- T+16：Windows 回滚 144，SSPP 回到桌面表面，像素恢复 `ffeef5f9…`。
- 结论：**原厂 `qcom_gpu` 自己就无法完成原生 Settings 模式切换**，
  黑屏不是 `mojito_refresh` 引入的。

**hook-only 尝试（commit 1936bb6，`b757e6b1…`）为何未成功**：
CommitVidPn setter 钩子会把 MDSS 时序切到 120，且 T+1…T+5 期间 SSPP
仍在 DWM 桌面表面、内容正常；但约 5–6 秒后 Windows 发出特殊
**Blt Present（Flags=0x1）**（源 allocation segment 2 VA `0x280000000`，
目标 segment 1 VA `0x70000000`，目标为内部/UEFI 帧缓冲），把 SSPP 切到
内部帧缓冲后画面全黑，约 15 秒后自动回滚。源码分析显示该路径的源
surface CPU 映射采样全 0、目标帧缓冲也被清零；此前尝试修正
`0x26d30` Present 解析、强制 GPU blit（提交 poll 超时 `0xC00000B5` /
LiveKernelEvent 141 / `dwm.exe` 崩溃）均无效。1936bb6 的“原生设置已
修复”验证主要依据 `ChangeDisplaySettingsExW` 返回值、UIA 对话框文本和
GDI 截图，未以物理 SSPP 扫描内容为准，因此结论不成立。

**旧版 hook+skip 风险**：同时安装 `0x2a0d8` hook、`0x2c34c` skip 并
继续执行 CommitVidPn，会在 26300 登录时触发 `dwm.exe` 0xc00000fd 栈
溢出。当前设备已恢复 hookless 驱动（源 `59e297a3…`，签名 17,944 B
`bdf4cd18…`），服务 Running，独立 UI 可用，显示固定 144 Hz。
原生 Settings 切换仍未解决；在修复前请使用 `Mojito 控制中心` 显示页，
避免在原生设置里切非 144 Hz 后 15 秒内断电，以免 Windows 把非 144 模式
保存到下次启动配置。

## 7. 许可与来源

`repro/woa/refresh/src/mojito_refresh.c` 为本项目编写的 GPL-2.0 代码。
寄存器地址/时序表来自本机 UEFI 144Hz 时序与 MDSS 实测；qcom_gpu 内部
RVA 与钩子模式来自对本机合法取得的 Erhai 26.12.4.137 驱动的分析，未包含
或复制任何厂商二进制。Erhai 参考包来源与许可说明见
[`THIRD_PARTY.md`](../../../THIRD_PARTY.md)。
