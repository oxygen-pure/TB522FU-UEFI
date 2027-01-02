# Windows 硬件刷新率切换（mojito_refresh 内核驱动）

> **2027-01-02 标准化第 5 项（v3 原生能力显式化）：** `mojito_refresh_diag`
> 不再把 `HookInstalled=1/HookMode=2` 伪装成旧 hook-ready；改为在
> `MJT_REFRESH_REQ.Reserved[0]` 报告 `MJTR_CAP_NATIVE_MODES (bit0)`，真实
> `HookInstalled/HookMode` 保持 0/0。`MojitoRefreshApply.exe` 更新为 20,480 B
> `7c74b276c505f846c60fd4ca6722913b4db1207eb72433ba7f98622b3ac2a254`
> （旧 `94524ca9…`），`driver_native_hook()` 接受 `Reserved0 & 1` 或旧 hook
> 状态；`verify_v3_gpu.ps1` 同步检查 Cap 位。新 diag 构建 unsigned 17,944 B
> `5f9e690bb961e74952513a6a448f02034d5ee9fb5bf79f02affec38d14daba71` /
> 签名 `c2018731…`；live 启停后 `MjtRefresh` 状态 `HookInstalled=0/HookMode=0`、
> helper 正常保持 144 Hz/`BaseRefreshRate=144`。

> **2027-01-02 标准化第 2 项（pen 控制接口）：** `MojitoRefreshApply.exe`
> 更新为 20,480 B `94524ca9…`（后续第 5 项为 `7c74b276…`）
> （旧 19,968 B `633add74…` 备份）：除 `\\.\MojitoTouch` 外，现优先通过
> `\\.\MojitoPen` `IOCTL_MOJITO_PEN_QUERY`（`0x222500`，见
> `repro/woa/include/mojito_pen_api.h`）读取 `HallNear`/`HidActivity`，旧
> `Services\mojito_pen\Status` 注册表路径保留回退。实测 `mojito_pen` 的
> `ControlQueries` 随 100 ms 轮询增长，`HallNear=1`/`HidActivity` 正常，
> 144 Hz 与 `BaseRefreshRate=144` 保持。

> **2027-01-02 标准化第 1 项（touch 控制接口）：** `MojitoRefreshApply.exe`
> 更新为 19,968 B `633add749584941531819e8096675c8737887429557ced8a01c773af6c8d16ed`
> （旧 19,968 B `8994a2aa…` 备份）：`MojitoRefreshApply` 优先通过
> `\\.\MojitoTouch` 控制设备 IOCTL（`QUERY 0x222400` / `BUMP_MODE 0x222404` /
> `SET_PEN 0x222408`，见 `repro/woa/include/mojito_touch_api.h`）读取 `WorkerSeq`/
> 笔活动计数与 `PenWant`/`PenEnableStatus`、递增 `ModeSwitchSeq`、设置
> `PenWant`/`PenArm`；任一 IOCTL 失败时回退旧 `Services\mojito_touch\Status`
> 注册表路径（兼容旧触摸驱动/旧控制中心）。实机重启 helper 后
> `ControlQueries`/`ControlSetPen` 随 100 ms 轮询增长，144 Hz 与
> `BaseRefreshRate=144` 保持、`FrameBad=0`/`FwRecoveryCount=0`。

> **2027-01-02：** `MojitoRefreshApply.exe` 更新为 19,968 B
> `8994a2aa5d491177e1a6aa882f356dbabaa9234e588ff9cb2b3d81c722a4e82c`
> （旧 18,944 B `0bd2008c…` 备份）：增加首次启动 60Hz 保护——helper 启动时
> OS 模式尚未就绪/为 0 或 60 不写入 `BaseRefreshRate`；helper 自己触发的
> 模式切换后 3 秒内抑制“外部变化”检测，并在首个有效 OS 模式出现后恢复
> `BaseRefreshRate`（先 144 持久化 boot mode，再切回保存档位）。实测把 OS
> 强制切到 60Hz 后重启 helper：自动恢复 144Hz，`RefreshRate=144`、
> `BaseRefreshRate=144` 未被写成 60（日志 `saved=144 activity=6`）。


> **2026-12-31 晚（KMD 2027-01-01 更新至 26.12.31.6）— v3 GPU 栈使用状态/笔时序变体
> `mojito_refresh_diag.sys`：** 源码
> [`src/mojito_refresh_diag.c`](src/mojito_refresh_diag.c)，构建
> [`src/build_diag.sh`](src/build_diag.sh)（`build_all.sh --only refresh` 同时
> 产出 `deploy/services/mojito_refresh.sys` 旧 hook 变体和
> `deploy/gpu_v3/mojito_refresh_v3_diag.sys`）。v3 KMD 自己实现
> 30/60/90/120/144 时序，不再需要/不能使用 137 `qcom_gpu` 的 setter 钩子；
> diag 变体保留 `\\.\MjtRefresh` `IOCTL 0x222080` 的 `CMD_APPLY`（助手笔模式
> 直接写 MDSS）与状态读取；2027-01-02 标准化第 5 项起在
> `MJT_REFRESH_REQ.Reserved[0]` 报告 `MJTR_CAP_NATIVE_MODES (bit0)`，不再伪报
> `HookInstalled=1/HookMode=2`，让 `MojitoRefreshApply` 使用原生
> `ChangeDisplaySettingsExW` 对齐 OS（否则只改硬件导致 OS/硬件不一致）。
> `/Brepro` unsigned 17,944 B
> `5f9e690bb961e74952513a6a448f02034d5ee9fb5bf79f02affec38d14daba71`；作者机
> 实机签名体 `c2018731…`。v3 部署/回滚与验证见
> [`../gpu/v3/README.md`](../gpu/v3/README.md)；**v3 下不要安装本页旧 hook
> 驱动**。以下 §0–§6 为 137 闭源栈与旧 hook 方案的历史记录（仍用于默认
> cleanroom 137 路径/回滚）。

**状态：2026-12-31（显示页原生直调、启动模式安全修复；笔优先自动 120Hz 与
Windows 原生刷新率切换已修复）。内核驱动 `mojito_refresh.sys` 为 hook-only
原生模式修复版（18,456 B，hook + `ctx+0x924` 刷新率同步）；旧的独立
`Mojito Refresh.exe`、桌面/启动快捷方式与 `MojitoRefreshDriver` 任务已淘汰。**
刷新率 UI 统一由 WinUI 3 **`Mojito 控制中心`** 提供（见
[`../control-center/README.md`](../control-center/README.md)）：显示页直接调用
Windows 原生 `EnumDisplaySettingsW`/`ChangeDisplaySettingsExW` 切换
30/60/90/120/144 Hz，由本驱动 setter 钩子同步 MDSS 时序，并在切换前递增
`mojito_touch\Status\ModeSwitchSeq`。**只有 144 Hz 持久化为 Windows 启动模式**
（`CDS_UPDATEREGISTRY`）；其他档位用 flags=0 只切当前会话，选择另存到
`Services\MojitoControlCenter\Parameters\RefreshRate` 与 `BaseRefreshRate`。
冷启动直接按非 144（实测 120）初始化会带背光黑屏（boot mode set 早于
qcom 钩子安装）；助手启动时若 OS 不是 144，先原生切 144 并持久化，再以
不持久化方式切到 `BaseRefreshRate`；外部应用/设置切到非 144 时也由助手
短暂经 144 重置启动模式再回目标档。本驱动 IOCTL `0x222080` 保留给状态/诊断
读取（以及助手的笔时序控制），UI 不再用 `CMD_APPLY` 改档。登录后 +20 s 的
`MojitoRefreshRestore` 任务（`MOJITO\<User>` 交互会话）运行
`MojitoRefreshApply.exe`：插电应用保存值；用电池且保存 144/`DynamicRefresh=1`
时按最近输入在 120 Hz（活跃，兼容手写笔）与 60 Hz（空闲 8 s）间自动切换
（软件动态刷新，非 Windows 原生 DRR；控制中心显示页有开关）。2026-12-30 起同
一助手提供**笔优先自动切换**（`PenPriority=1`）：笔离开磁吸位或触摸膜有动作即
切 120Hz 并让 `mojito_touch` 重发笔使能/扫描，放回磁吸恢复 `BaseRefreshRate`
保存的用户档位；详见下文“手写笔与刷新率”。Windows 原生“设置 → 显示 → 高级显示”
与任意应用调用 `ChangeDisplaySettingsEx` / `EnumDisplaySettings` 的刷新率
切换现已可用（30/60/90/120/144 Hz，见 §6）。

在 acpi217 固件、`qcom_gpu` 144v14 五模式补丁（见
[`../gpu/README.md`](../gpu/README.md)）与 `mojito_refresh.sys` 下：

- 30/60/90/120/144 Hz 五个模式可由控制中心显示页、Windows 原生设置或任意
  应用通过 `ChangeDisplaySettingsEx` 切换（控制中心自身也走原生 API）；
  路径都由本驱动钩子写入 MDSS DSI/INTF/PLL 时序，并使 OS 模式与硬件时序一致；
- 当前部署的 `mojito_refresh.sys` 为 **native hook-only 修复版**（18,456 B
  `4e92988d…`）：`EnsureAutoPatched()` 在驱动启动时校验 `qcom_gpu` 144v14
  特征字并安装 `DxgkDdiCommitVidPn` 的 setter 调用点 `0x2a0d8` 钩子；钩子先调用
  原 setter `0x140011dbc`，再把 qcom 上下文刷新率字段 `ctx+0x924` 同步为
  新 rate 并施加 MDSS 时序。不安装旧 `0x2c34c` legacy-surface skip（hook+skip
  会在 26300 登录时触发 `dwm.exe` 0xc00000fd 栈溢出）；
- `MojitoRefreshApply.exe`（18,944 B `0bd2008c…`，源 `refresh_apply.c`
  `b6e6f0cd…`）在 hook 激活时用 `EnumDisplaySettingsW`/
  `ChangeDisplaySettingsExW` 对齐 OS 模式：启动时把 OS 模式对齐到
  `BaseRefreshRate`（仅 144 持久化；非 144 用 flags=0）；若发现启动于非 144
  （旧的持久化模式导致黑屏），先切 144 持久化再切回目标档；检测到原生 OS
  刷新率变化时同步写入 `BaseRefreshRate`/`RefreshRate`；若外部切到非 144，
  短暂经 144 重置启动模式再恢复目标档。控制中心本身直接调用原生 API 改档，
  助手只在其后确认 OS/注册表一致。
- **手写笔与刷新率（2026-12-23 记录，2026-12-30 自动笔优先落地）**：OEM 在
  Android 中明确说明开启全局手写笔功能时刷新率会降到 120Hz；Windows 侧实测
  NT36536 手写笔只在硬件 120Hz 时序下产生笔帧（144/90/60/30Hz 均无笔帧；
  尝试 144 + 额外垂直消隐/改 PLL 会破坏面板/TDDI，已放弃）。2026-12-30 起
  `MojitoRefreshApply.exe` 自动处理：`PenPriority=1`（默认）时，笔离开磁吸位
  （`Services\mojito_pen\Status\HallNear=0`）、触摸膜报告（`HidActivity` 递增，
  包括拿起笔的 `0x0605`）或 TDDI 笔帧任一出现即切换到 120Hz，并向
  同时写 `PenWant`（目标 120Hz 为 1，否则 0）与递增的 `PenArm`，让
  `mojito_touch 1.3.29.0` 在 120Hz 下执行规范化笔使能、在 144Hz 下关闭笔引擎
  （避免 FD/FE WDT）；助手还跟踪 `WorkerSeq` 在触摸 worker 重启时重发使能；
  笔放回磁吸位后
  恢复用户选择的档位。用户真实选择保存在 `BaseRefreshRate`；笔模式期间
  `RefreshRate` 临时暴露为 120，避免控制中心启动时的 `ApplySavedRefreshIfNeeded`
  把基础档位（如 144）盖回正在使用的笔时序；助手还每 200ms 读回实际 MDSS
  时序，发现被外部改掉会重新施加目标并重发 `PenArm`。实测（2026-12-30）：
  磁吸位保持 144Hz，拿起笔自动 120Hz 且笔首次接触即可用，放回磁吸恢复
  144Hz；30/60/90/144Hz 下真实笔帧仍不可用（TDDI 原生 120Hz 限制）。
  笔模式只切硬件 MDSS 时序 120，不调用 `ChangeDisplaySettingsExW`；OS 模式
  始终保持 `BaseRefreshRate`（如 144），放回笔后恢复该档位时序。

## 1. 组成与文件

```text
repro/woa/refresh/
├── README.md
└── src/
    ├── mojito_refresh.c   # 内核驱动：MDSS 时序切换 + qcom_gpu setter 钩子
    ├── setter_hook.S      # ARM64 跳板 MjtRefreshSetterTrampoline
    └── build.sh           # 编译/签名 mojito_refresh.sys
```

- 驱动服务名 `mojito_refresh`，设备接口 `\Device\MjtRefresh`
  （符号链接 `\DosDevices\MjtRefresh`），IOCTL `0x222080`。
- 刷新率选择与持久化在 WinUI 3 `Mojito 控制中心`；旧
  `Mojito Refresh.exe`（9,728 B，历史 sha256 `e85134ff…`）、
  `mojito_rate_ui.c`/`build_ui.sh` 已从仓库与设备移除，不再构建或安装。
- 作者机构建产物指纹（重建时间戳/签名时间不同会改变哈希）：
  - `mojito_refresh.sys`（当前部署的 native hook-only 修复版）18,456 B，
    sha256 `4e92988dce8ed0684df88152921fcafda166dba28c1bbf6214bd5e08e756d881`；
    历史版本：hookless 版 17,944 B `bdf4cd18…`（原生切换未修复）、旧 hook-only
    尝试版 `b757e6b1…`（未同步 `ctx+0x924`）、旧 hook+skip `c1353038…`
    （26300 登录可能触发 DWM 栈溢出）。
  - 源文件：`mojito_refresh.c` `5ce8bfb6…`、`setter_hook.S` `848260bf…`、
    `build.sh` `fc279997…`（链接加 `/Brepro`；helper 同）。
  - 控制中心助手：`MojitoRefreshApply.exe` 18,944 B sha256
    `0bd2008cbed22287f5e7b07ece1306f7246e0d49fac3abea8e1b6baed08904c5`
    （源 `repro/woa/control-center/src/refresh_apply.c` `b6e6f0cd…`；历史
    `81bb0281…`/`aba1ddd6…`）。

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

### 2.2 qcom_gpu setter 钩子（原生模式核心修复）

驱动启动时在 `EnsureAutoPatched()` 中校验 `qcom_gpu` 144v14 五模式特征字
（`0x11dbc` 入口 `0xd10243ff`、`0x11dc4` 字 `0x51007828`、`0x11dcc` 字
`0x7101f91f`、`0x2a0d8` 调用点原字 `0x97ff9f39`），然后在 `0x2a0d8` 安装
`bl MjtRefreshSetterTrampoline`（`setter_hook.S`，保存 `x29/x30` 后调用 C
`MjtRefreshHook(ctx, w1=rate)`）。`MjtRefreshHook` 先调用原 setter
`qcom_gpu+0x11dbc`，记录诊断值，再把 `*(UINT32 *)(ctx+0x924)` 更新为有效
`rate`，最后调用 `ApplyTimingCore(rate, FALSE)` 写入 MDSS 时序。模式不匹配
时拒绝打补丁并报告 `installed=0`；hook 激活后状态为 `installed=1`、
`mode=2`。

**为什么必须同步 `ctx+0x924`**：`dxgkrnl` 的 `DXGDEVICE::SetDisplayMode`
（`0x29a468`，由 `NtGdiDdDDISetDisplayMode` / `DxgkSetDisplayMode` 进入）会在
`0x29a670–0x29a828` 调用 `IsFreqWithinToleranceRange`，把新模式的 GDMI 刷新率
与主 allocation 的 `DescribeAllocation` 返回刷新率比较；`qcom_gpu` 的
`DescribeAllocation`（RVA `0x27280`）从 `ctx+0x924` 读取刷新率，原生模式切换
时该字段保持旧值 144，检查失败返回 `STATUS_GRAPHICS_PRESENT_MODE_CHANGED`
（`0xC01E0005`），导致 `SetDisplayMode` 提前失败、每源 bit9 未置位；DWM 的
`PresentMultiPlaneOverlay3`/呈现检查随后返回
`STATUS_GRAPHICS_SETDISPLAYMODE_REQUIRED`（`0xC01E0019`），DWM 循环释放/重设
VidPn owner（约 75 ms 一次），最终背光黑屏/15 秒回滚。钩子里同步 `ctx+0x924`
后原生切换全程成功。

**不安装 `0x2c34c` legacy-surface skip**：hook + skip 同时启用会在 26300 登录
触发 `dwm.exe` 0xc00000fd 栈溢出；hook-only 已验证稳定。驱动服务保持
`start=auto` 并常驻 Running，开机由服务自启动；旧 `MojitoRefreshDriver` 计划
任务已移除，刷新率恢复由控制中心注册的 `MojitoRefreshRestore` 任务完成。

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
   `MojitoRefreshRestore`（`MOJITO\<User>` 交互会话，`AtLogOn +20 s`，
   `MojitoRefreshApply.exe`）。

## 5. 使用与验证

- 打开 `Mojito 控制中心` → 显示页，或 Windows “设置 → 显示 → 高级显示”，
  选择 30/60/90/120/144 Hz。安装在 hook 激活时，控制中心改 `RefreshRate`
  会经 `MojitoRefreshApply.exe` 调用 `ChangeDisplaySettingsExW` 把 OS 模式切到
  同一档位；反过来，原生设置/应用调用 `ChangeDisplaySettingsExW` 切模式时，
  驱动钩子同步 qcom 上下文并写入 MDSS 时序，助手检测到 OS 刷新率变化后把
  `BaseRefreshRate`/`RefreshRate` 同步回注册表。登录后任务
  `MojitoRefreshRestore` 运行 `MojitoRefreshApply.exe`：启动时若 OS 非 144，
  先持久化切到 144 再以 flags=0 对齐到 `BaseRefreshRate`（当前仅 144 持久化为
  启动模式）；插电应用保存值；电池 + `RefreshRate=144` +
  `DynamicRefresh=1` 时 8 s 无输入降到 `BatteryIdleRate`（默认 60），有输入
  升到 `BatteryActiveRate`（默认 120），参数在
  `Services\MojitoControlCenter\Parameters` 下。
- **2026-12-30 实机验证（native hook-only 版）**：
  - 通过标准 `ChangeDisplaySettingsExW` 在 3840×2560 下切 120 Hz 与 144 Hz，
    返回值 rc=0，`EnumDisplaySettings`/`Win32_VideoController` 分别报告
    `3840x2560@120` 与 `@144`；钩子 `hookcalls` 2→3、`applyCalls` 同步递增；
    MDSS 寄存器与模式表逐项一致：120 为
    `025a005a/0b120112/0b2b02a9`、`intfPeriod=001dc338`、PLL `48/ab/2`；
    144 为 `02400040/0a360036/0a4f0267`、`0018d080`、`d5/b8/2`，
    DWM 无异常、桌面/触控正常；
  - 助手日志出现 `saved=120 activity=5` / `saved=144 activity=5`，
    `Parameters\RefreshRate` 与 `BaseRefreshRate` 随原生切换同步
    120→144；控制中心路径改 `RefreshRate` 也会把 OS 模式对齐到目标档位；
  - 重启持久化：`mojito_refresh` 服务 Auto/Running，`EnsureAutoPatched`
    开机自动安装 hook（`installed=1 mode=2`），首次启动 hookcalls=1，
    硬件为 UEFI 初始 144 时序，DWM 正常；
  - `MojitoRefreshApply.exe`（当时 17,408 B `81bb0281…`，2026-12-31 后续更新为
    18,944 B `0bd2008c…`）笔时序：**笔模式只做
    硬件 MDSS 时序切换（`CMD_APPLY`，不调用 `ChangeDisplaySettingsExW`）**，
    所以拿起/放回笔不会触发 Windows 显示模式切换/黑屏闪烁，系统模式保持用户
    选择的档位（如 144），仅面板内部切到 120；放回磁吸先写 `PenWant=0` 并保持
    120 时序 250 ms 让触摸关笔，再切换回 `BaseRefreshRate`。Windows 原生模式
    切换只用于用户/应用改档（系统设置或 `RefreshRate` 注册表变化时助手调用
    `ChangeDisplaySettingsExW` 同步系统与硬件）。笔抬起在 120 确认后写
    `PenWant=1`/递增 `PenArm`；助手重启若检测到活动笔会话（硬件 120、`PenWant=1`、
    `PenEnableStatus!=0`）会直接接管；启动时若笔在磁吸外不自动切 120（等磁吸
    →拿起/触摸膜/笔帧触发）。当时 `set_os_rate` 使用 `CDS_UPDATEREGISTRY` 持久化
    系统显示模式；**2026-12-31 启动模式安全修复后改为仅目标 144 Hz 持久化，
    非 144 用 flags=0 仅切当前会话（启动于非 144 时先持久化切 144 再用 flags=0
    切回 `BaseRefreshRate`；外部切非 144 也短暂经 144 重置持久值）**；每次原生
    切档前写 `mojito_touch\Status\ModeSwitchSeq`，配合 `mojito_touch 1.3.29.0`
    抑制切档瞬时 FD/FE WDT 误判。用户实测：笔拿起可写、放回/拿起不闪屏，
    系统/硬件在放回后同步回 144（笔使用期间 OS 仍显示 144，实际面板 120，属临时硬件时序）。
    注（2026-12-31）：笔在磁吸外偶发完全无笔帧时，触摸/显示/助手状态均正常
    （`En/Scan=256`、`FwRec=0`）；停掉助手冻结所有软件状态后把笔放回磁吸约
    2 s 再拿起即可恢复写字 → 属笔端磁吸唤醒/复位，不是刷新率或触摸驱动问题。
- **手写笔自动切换（2026-12-30 实机验收；1.3.28 触摸/首次拿笔回归修复后）**：`Parameters\PenPriority`（默认 1）
  开启；`BaseRefreshRate` 保存用户真实档位（Control Center 改刷新率时更新），
  笔离座/触膜活动期间硬件与 `RefreshRate` 临时为 120Hz，放回磁吸恢复
  `BaseRefreshRate`。用户实测“拿笔自动 120、第一下可用、放回自动回 144”；
  30/60/90/144Hz 本身仍不支持笔（需 120Hz 原生时序）。
- **26300 cleanroom 验证（2026-12-22，历史 hookless 版）**：重启登录后
  `dwm.exe` 稳定（无 `0xc00000fd`）；通过同一 IOCTL 路径依次切换
  30/60/90/120/144 并回到 144，DSI/INTF/PLL 寄存器与模式表逐项一致，
  DWM 无异常事件。2026-12-25 控制中心已接管选择与持久化，旧 UI 已移除。
- 检查服务：`sc query mojito_refresh` 应为 `RUNNING`、`StartType=Automatic`；
  检查控制中心任务：`Get-ScheduledTask -TaskName MojitoRefreshRestore`。
- 回退：`sc stop mojito_refresh` 卸载会恢复 `qcom_gpu` 0x2a0d8 调用点并解除
  MDSS 映射；重启后硬件回到 UEFI 设定的 144 Hz。

## 6. Windows 原生刷新率切换（2026-12-30 已修复）

**现状**：Windows“设置 → 显示 → 高级显示”、普通 Win32 应用调用
`ChangeDisplaySettingsEx` / `EnumDisplaySettings` 均可正常选择 30/60/90/120/144 Hz；
不再黑屏回滚。`Mojito 控制中心`、原生设置、第三方应用三条路径最终都由
`mojito_refresh` 同步 MDSS 时序和 qcom 上下文。

**根因链（2026-12-30 定位并验证）**：
1. 原生模式切换先进入 `dxgkrnl!DXGDEVICE::SetDisplayMode`（`0x29a468`，
   `DxgkSetDisplayMode` `0x29cae0` → `DmmSetTimingsOnAdapter` → setter）。
2. `SetDisplayMode` 在 `0x29a670–0x29a828` 用 `IsFreqWithinToleranceRange`
   检查新 GDMI 刷新率与主 allocation `DescribeAllocation` 刷新率是否在容差内；
   `qcom_gpu!DescribeAllocation`（RVA `0x27280`，辅助 `0x1610c`）从
   `ctx+0x924` 读出旧刷新率 144，切 120 时检查失败，返回
   `STATUS_GRAPHICS_PRESENT_MODE_CHANGED`（`0xC01E0005`）。
3. `SetDisplayMode` 因该错误提前退出，每源 bit9（`0x200`）未在 `0x29adf4`
   置位；随后 `ChangeDisplaySettingsEx` 返回失败，DWM 的
   `PresentMultiPlaneOverlay3` / `CheckDevicePresentSettings` 返回
   `STATUS_GRAPHICS_SETDISPLAYMODE_REQUIRED`（`0xC01E0019`）；DWM 反复
   `SetVidPnSourceOwner` / `ReleaseVidPnSourceOwner` →
   `ClearPrimaryVidPnSource` 清 bit8/bit9 → `SetVis(FALSE)`（约 75 ms 一次），
   物理画面黑屏约 15 s 后 Windows 回滚到 144。
4. **修复**：在 `qcom_gpu` setter 调用点 `0x2a0d8` 安装 hook-only 跳板，调用原
   setter `0x140011dbc` 后把 `*(UINT32 *)(ctx+0x924)` 更新为请求 rate，再执行
   `ApplyTimingCore`；不安装旧 `0x2c34c` legacy-surface skip。修复后
   `SetDisplayMode` 频率检查通过、bit9 保持、DWM 正常呈现。

**历史对照与教训**：
- 2026-12-22 无钩子对照（官方 26300 cleanroom）确认原厂 `qcom_gpu` 自身也无法
  完成原生设置切换：选 120 后 Windows 报告 `3840x2560@120`，但 MDSS 寄存器
  始终是 144、SSPP 被切到黑色内部帧缓冲，15 s 后回滚。当时根因被误判为
  legacy Blt Present/内部帧缓冲路径。
- commit 1936bb6 的旧 hook-only 尝试（`b757e6b1…`）在 `0x2a0d8` 调 setter 后
  直接跳到清理路径 `0x2a114` 提前返回、未同步 `ctx+0x924`，且验证只依赖
  `ChangeDisplaySettingsExW` 返回值、UIA 对话框文本和 GDI 截图，因此结论
  不成立；随后旧 hook+skip（同时打 `0x2c34c`）在 26300 登录触发
  `dwm.exe` 0xc00000fd 栈溢出，已废弃。
- 之前尝试的 ClearPrimaryVidPnSource 补丁、HDR/颜色查询伪造、`0x26d30`
  Present 解析修改、强制 GPU blit 等均为下游症状或死路，全部移除。

## 7. 许可与来源

`repro/woa/refresh/src/mojito_refresh.c` 为本项目编写的 GPL-2.0 代码。
寄存器地址/时序表来自本机 UEFI 144Hz 时序与 MDSS 实测；qcom_gpu 内部
RVA 与钩子模式来自对本机合法取得的 Erhai 26.12.4.137 驱动的分析，未包含
或复制任何厂商二进制。Erhai 参考包来源与许可说明见
[`THIRD_PARTY.md`](../../../THIRD_PARTY.md)。
