# Windows 硬件刷新率切换（mojito_refresh + Mojito Refresh UI）

**状态：2026-12-22 实机验证（Windows 26200 与官方 26300 cleanroom）。
独立 `Mojito Refresh.exe` 与 Windows 原生“设置 → 显示 → 高级显示”刷新率切换均已实现并验证。**
在 acpi217 固件、`qcom_gpu` 144v14 五模式补丁（见
[`../gpu/README.md`](../gpu/README.md)）与 `mojito_refresh.sys` 下：
- `Mojito Refresh.exe` 的 144/120/90/60/30 Hz 五个按钮可直接切换本机 MDSS
  DSI/INTF/PLL 硬件时序（Windows 自身保持 3840×2560@144 模式）；
- Windows 原生“设置 → 显示 → 高级显示”选择 30/60/90/120/144 Hz 时，
  `mojito_refresh` 的 `qcom_gpu` CommitVidPn 钩子应用同一套 MDSS 时序并
  提前返回成功，画面保持可见、不再出现 15 秒黑屏回滚，Windows 报告的
  刷新率与硬件时序一致。

> **2026-12-22 最终方案（26300 DWM 栈溢出 + 原生切换黑屏均已解决）**：
> 驱动自启动后台线程只在 `qcom_gpu` 的 `DxgkDdiCommitVidPn`
> （`0x140029ec8`）内部 setter 调用点 `0x2a0d8` 安装钩子，**不再安装**
> 旧 `0x2c34c` legacy-surface skip 补丁：跳板先调用原 setter
> （`0x11dbc`），再以 `(ctx, rate)` 调用 `MjtRefreshHook` 直接重写 MDSS
> DSI/INTF/PLL 时序，随后置 `w22=0`（成功）并跳到 CommitVidPn 清理路径
> `0x2a114`，跳过 qcom_gpu 后续 legacy Blt Present/内部帧缓冲 scanout
> 切换（此前黑屏根因）。旧版自动安装 hook+skip 且继续执行 CommitVidPn
> 会在 26300 登录时触发 `dwm.exe` 0xc00000fd；新方案 26300 重启登录
> DWM 稳定，原生模式切换 144→30/60/90/120→144 全部成功且切 120 保持
> 17 秒不回滚（截图确认桌面可见）。

## 1. 组成与文件

```text
repro/woa/refresh/
├── README.md
└── src/
    ├── mojito_refresh.c   # 内核驱动：MDSS 时序切换 + qcom_gpu 运行时钩子
    ├── mojito_rate_ui.c   # 最小 Win32 前端：五个刷新率按钮 + 状态显示
    ├── build.sh           # 编译/签名 mojito_refresh.sys
    └── build_ui.sh        # 编译 Mojito Refresh.exe
```

- 驱动服务名 `mojito_refresh`，设备接口 `\Device\MjtRefresh`
  （符号链接 `\DosDevices\MjtRefresh`），IOCTL `0x222080`。
- UI 为未签名的本地可执行文件，放在桌面与用户启动目录
  （`%APPDATA%\Microsoft\Windows\Start Menu\Programs\Startup`）即可
  随登录启动；退出按钮关闭窗口，不影响驱动。
- 作者机构建产物指纹（重建时间戳/签名时间不同会改变哈希）：
  - `mojito_refresh.sys`（当前最终版，2026-12-22）18,456 B，sha256
    `b757e6b14dd8226bb8e83ac67439f88cf0f1020a79a44befbaa6af3863feb7ce`；
    历史版本：hookless `bdf4cd18…`（17,944 B）、旧 hook+skip
    `c1353038…`（18,456 B）
  - `Mojito Refresh.exe` 9,728 B，sha256
    `e85134ff17acb0339fcdfa9b2ad4cd937358eaf97afdb0358b60749ae32f7a1b`；
  - 源文件：`mojito_refresh.c` `2fd1ff47…`（最终版）、
    `mojito_rate_ui.c` `72c87d17…`。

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

### 2.2 qcom_gpu 运行时钩子（最终版：CommitVidPn 提前返回）

`qcom_gpu` 的 `DxgkDdiCommitVidPn`（RVA `0x29ec8`）在 `/proc` 解析 VidPn
后调用速率 setter `0x140011dbc`（调用点 RVA `0x2a0d8`，原字
`0x97ff9f39`）。驱动自启动后台线程把该调用点替换成 `qcom_gpu+0x301c0`
的跳板（`EnsureAutoPatched()` 只安装此 hook，不安装旧 `0x2c34c` 补丁）：

1. 保存原 `x0/x1`，先调用原 setter（`bl 0x140011dbc`）；
2. 以原 `(ctx, rate)` 调用 `MjtRefreshHook(ctx, rate)`，按 §2.1 表重写
   MDSS DSI0/1、INTF1/2 与 PHY PLL 时序（`HOOK_MODE_APPLY`）；
3. 置 `w22=0`（`STATUS_SUCCESS`），恢复栈后跳到 CommitVidPn 的清理路径
   `0x2a114`，跳过 qcom_gpu 后续 legacy Blt Present/内部帧缓冲更新。

钩子安装前校验 `qcom_gpu` 版本特征（`0x11dbc` 入口 `0xd10243ff`、
`0x11dc4` 字 `0x51007828`、`0x11dcc` 字 `0x7101f91f`，即 144v14 五模式
补丁）；不匹配则拒绝打补丁并报告 `installed=0`。模块基址通过 `AuxKlib`
按 `qcom_gpu` 名称查找（不依赖固定加载地址）；卸载时恢复原调用点。
驱动自启动（`start=auto`），计划任务 `MojitoRefreshDriver`（开机触发
`sc.exe start mojito_refresh`）确保服务运行态。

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

SDK_PKG=/path/to/sdk/pkg \
CLANG_BIN=/path/to/clang-19/bin \
  bash repro/woa/refresh/src/build_ui.sh /path/to/YARP /tmp/refresh_out
# 产物: /tmp/refresh_out/Mojito Refresh.exe
```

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

3. 可选但作者机已配置：创建开机计划任务确保服务启动（SYSTEM）：

```powershell
$act = New-ScheduledTaskAction -Execute 'sc.exe' -Argument 'start mojito_refresh'
$trg = New-ScheduledTaskTrigger -AtStartup
Register-ScheduledTask -TaskName 'MojitoRefreshDriver' -Action $act -Trigger $trg -RunLevel Highest -User 'SYSTEM'
```

4. 把 `Mojito Refresh.exe` 复制到用户桌面（`%USERPROFILE%\Desktop\`）和
   `%APPDATA%\Microsoft\Windows\Start Menu\Programs\Startup\`（作者机
   同时放在用户桌面与启动目录，登录后自动启动）。

## 5. 使用与验证

- 登录桌面后运行 `Mojito Refresh.exe`，窗口显示“当前硬件刷新率: N Hz”
  与五个按钮；点击即切换 MDSS 时序，状态栏会提示“已应用 N Hz 时序
  (Windows 模式保持 144)”。
- 作者机实测：30/60/90/120/144 五个按钮均能切换，画面/触控正常；
  `Get-CimInstance Win32_VideoController | Select CurrentRefreshRate`
  在独立 UI 模式下保持 144；v14 `qcom_gpu` 向 Windows 枚举出 5 个模式
  （3840×2560 @ 30/60/90/120/144），**原生 Windows 设置切换也已修复**
  （见 §6）。
- **26300 cleanroom 验证（2026-12-22，hookless 版历史）**：重启登录后
  `dwm.exe` 稳定（无 `0xc00000fd`），`Mojito Refresh.exe` 随启动目录运行；
  通过同一 IOCTL 路径依次切换 30/60/90/120/144 并回到 144，DSI/INTF/PLL
  寄存器与模式表逐项一致，DWM 无异常事件。
- 检查服务：`sc query mojito_refresh` 应为 `RUNNING`；
  `C:\Windows\Temp\mojito_rate_ui.log` 记录窗口创建/按钮应用日志。
- 回退：`sc stop mojito_refresh` 卸载会恢复 qcom_gpu 两处代码并解除
  MDSS 映射；重启后硬件回到 UEFI 设定的 144 Hz。

## 6. Windows 原生刷新率切换（2026-12-22 已修复）

**历史现象（修复前）**：在 Windows“设置 → 显示 → 高级显示”选择 120 Hz
（或其他非 144 模式）后，约 5–6 秒 SSPP 扫描切到 qcom_gpu 内部帧缓冲
（PA 随启动变化，例如 `0xf0392000`）并全黑；约 15 秒后 Windows 自动
回滚到 144 Hz。确认框不可见；锁屏/桌面背景有时仍短暂正常。

**根因**：qcom_gpu 的 CommitVidPn 在调用速率 setter 后继续走 legacy
**Blt Present（Flags=0x1）**/内部帧缓冲路径：把源 allocation（segment 2
VA `0x280000000`）CPU 拷贝到内部帧缓冲（segment 1 VA `0x70000000`）再
切换 SSPP；该临时路径源 surface 的 CPU 映射采样全 0，目标帧缓冲也全黑，
导致面板黑约 15 秒后被 Windows 确认超时回滚。旧调查还尝试修正
`0x26d30` Present 解析、强制 GPU blit（导致提交 poll 超时 `0xC00000B5` /
LiveKernelEvent 141），均未解决；旧版自动安装 hook+skip 且不提前返回，
在 26300 上还会触发登录时 `dwm.exe` 的 `0xc00000fd` 栈溢出。

**最终修复**：在 CommitVidPn 内 setter 调用点挂钩，按 new rate 用
`MjtRefreshHook` 直接重写 MDSS DSI/INTF/PLL 时序，然后置成功并跳到
`0x2a114` 清理路径提前返回，**跳过 qcom_gpu 后续 legacy present/内部帧
缓冲切换**；不再安装旧 `0x2c34c` skip 补丁。Windows 仍保持/更新自己的
模式状态，硬件刷新率由 MDSS 时序决定；`Mojito Refresh.exe` IOCTL 路径
继续独立可用。

**验证（官方 26300 cleanroom，2026-12-22）**：
- 重启登录：`dwm` 稳定、无 Application Error，`mojito_refresh`
  Running/Automatic，`hookInstalled=1`/`hookMode=2`；
- Windows 原生 `ChangeDisplaySettingsExW`（与“设置 → 高级显示”相同的
  模式切换接口）完成 144→30→60→90→120→144 全五档，均返回成功、
  `EnumDisplaySettings` 与选择一致；
- 切 120 Hz 保持 17 秒未自动回滚，截图确认桌面保持可见，DWM 同一 PID
  无异常；最终驱动重启后复测 144→120→144 仍正常；
- Windows 原生设置会显示正常的“保留这些显示设置?”确认框（画面可见，
  可点击保留）；`Mojito Refresh.exe` 仍保留为独立快捷工具。

**注意**：该修复绑定 qcom_gpu 144v14 五模式补丁的上述特征字；如更换
qcom_gpu 版本，驱动会拒绝打补丁（`installed=0`），原生设置切换会退回
旧缺陷，请先确认/更新钩子偏移。使用旧 hook+skip 版驱动仍可能触发登录
DWM 栈溢出；旧版驱动已备份在 `private/woa/refresh/backup_v1/`。

## 7. 许可与来源

`repro/woa/refresh/src/mojito_refresh.c` 与 `mojito_rate_ui.c` 为本项目
编写的 GPL-2.0 代码。寄存器地址/时序表来自本机 UEFI 144Hz 时序与
MDSS 实测；qcom_gpu 内部 RVA 与钩子模式来自对本机合法取得的 Erhai
26.12.4.137 驱动的分析，未包含或复制任何厂商二进制。Erhai 参考包来源与
许可说明见 [`THIRD_PARTY.md`](../../../THIRD_PARTY.md)。
