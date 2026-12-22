# Windows 硬件刷新率切换（mojito_refresh + Mojito Refresh UI）

**状态：2026-12-22 实机验证（Windows 26200 与官方 26300 cleanroom）。
独立工具在 26300 上已恢复可用；Windows 原生设置的刷新率切换仍待完善。**
在 acpi217 固件、`qcom_gpu` 144v14 五模式补丁（见
[`../gpu/README.md`](../gpu/README.md)）与 `mojito_refresh.sys` 下，
`Mojito Refresh.exe` 的 144/120/90/60/30 Hz 五个按钮可切换本机 MDSS
DSI/INTF/PLL 硬件时序；Windows 自身保持 3840×2560@144 模式不变
（`Win32_VideoController` / 会话枚举仍为 144），切换后硬件实测为所选
刷新率，触控与显示正常（26200 与 26300 cleanroom 均确认）。

> **重要：不要用 Windows“设置 → 显示 → 高级显示”的原生刷新率下拉框。**
> 原生切换目前仍有黑屏缺陷（见第 6 节），本工具是已交付的替代方案。
>
> **Windows 11 26300 DWM 栈溢出已解决（2026-12-22）**：旧版驱动在
> 启动时自动安装 `qcom_gpu` setter hook 与 legacy-surface skip 补丁，
> 在官方 26300 cleanroom 上导致登录时 `dwm.exe` 栈溢出
> （`0xc00000fd`，`ntdll.dll`）并黑屏。新版默认**关闭自动 qcom_gpu
> 补丁**（`EnsureAutoPatched()` 直接返回），`Mojito Refresh.exe` 仍通过
> IOCTL 直接重写 MDSS 时序；26300 cleanroom 重启登录、DWM 稳定性以及
> 30/60/90/120/144 全五档切换均已实测通过。原生 Windows 设置切换仍
> 黑屏回滚，仍属待完善（§6）。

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
  - `mojito_refresh.sys`（hookless，2026-12-22）17,944 B，sha256
    `bdf4cd1885e97b5dcd55f02ad682af39ae416863807b0b45a8e218139a1d68e3`；
    （历史 hook 版 18,456 B
    `c1353038477857a6eb2370eec992299e13c03432ee572465b4c14b7e924fdba1`）
  - `Mojito Refresh.exe` 9,728 B，sha256
    `e85134ff17acb0339fcdfa9b2ad4cd937358eaf97afdb0358b60749ae32f7a1b`；
  - 源文件：`mojito_refresh.c` `59e297a3…`（hookless）、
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

### 2.2 qcom_gpu 运行时钩子

`DxgkDdiSetTimingsFromVidPn` 路径中的原厂速率 setter 调用点
`qcom_gpu+0x2a0d8`（原指令 `bl qcom_gpu+0x11dbc`，字 `0x97ff9f39`）
会被驱动自启动后台线程替换成 `qcom_gpu+0x301c0` 的跳板：跳板先调用
原 setter（保持驱动内部状态），再调用 `MjtRefreshHook(ctx, rate)` 按
上表重写 MDSS 硬件时序；卸载驱动时恢复原调用点。

同时把 `qcom_gpu+0x2c34c` 的内部 legacy surface 更新函数入口改成
`mov w0,#1; ret`（`0x52800020 0xd65f03c0`），避免模式切换期间它用旧
surface 覆盖扫描输出；卸载时恢复原两字。

钩子安装前会校验 `qcom_gpu` 版本特征（`0x11dbc` 入口
`0xd10243ff`、`0x11dc4` 字 `0x51007828`、`0x11dcc` 字 `0x7101f91f`），
即本仓库的 **144v14 五模式补丁**；不匹配则拒绝打补丁（状态
`installed=0`），不会盲目修改未知版本。模块基址通过 `AuxKlib` 按
`qcom_gpu` 名称查找（不依赖固定加载地址）。

驱动自启动（`start= auto`），另有计划任务 `MojitoRefreshDriver`（开机
触发，`sc.exe start mojito_refresh`）确保服务处于运行态。**2026-12-22
起默认不再自动安装上述 qcom_gpu 钩子/skip 补丁**（`EnsureAutoPatched()`
直接返回）：在 Windows 11 26300 上这些补丁会触发登录时 DWM 栈溢出；
直接 MDSS 时序切换（IOCTL `CMD_APPLY`/UI 按钮）不依赖它们。相关代码保留
在源文件中供后续研究原生 Settings 切换。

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
  始终保持 144；v14 `qcom_gpu` 向 Windows 枚举出 5 个模式
  （3840×2560 @ 30/60/90/120/144），但不要通过 Windows 设置去切换。
- **26300 cleanroom 验证（2026-12-22，hookless 版）**：重启登录后
  `dwm.exe` 稳定（无 `0xc00000fd`），`Mojito Refresh.exe` 随启动目录运行；
  通过同一 IOCTL 路径依次切换 30/60/90/120/144 并回到 144，DSI/INTF/PLL
  寄存器与模式表逐项一致，DWM 无异常事件。
- 检查服务：`sc query mojito_refresh` 应为 `RUNNING`；
  `C:\Windows\Temp\mojito_rate_ui.log` 记录窗口创建/按钮应用日志。
- 回退：`sc stop mojito_refresh` 卸载会恢复 qcom_gpu 两处代码并解除
  MDSS 映射；重启后硬件回到 UEFI 设定的 144 Hz。

## 6. 已知问题：Windows 原生设置切换仍不可用

**现象**：在 Windows“设置 → 显示 → 高级显示”选择 120 Hz（或其他
非 144 模式）后，约 5–6 秒左右 SSPP 扫描切到 qcom_gpu 内部帧缓冲
（PA 随启动变化，例如 `0xf0392000`）并全黑；约 15 秒后 Windows 自动
回滚到 144 Hz 恢复画面；确认框“Keep these display settings?”在物理
屏幕上不可见（UI 自动化树中仍能查到该对话框节点）。

**已定位的范围（2026-12-21 调查，尚未修复）**：

- 不是硬件计时表或 UI 的问题：单独关闭 setter 计时钩子或单独恢复
  `0x2c34c` 后仍会黑屏回滚（两者同时恢复的 stock 对照尚未测）；独立 UI
  不经过 Windows 模式切换，工作正常。
- 特殊路径中 Windows 发起 legacy **Blt Present（Flags=0x1）**：
  allocation list 源为 segment 2 / GPU VA `0x280000000`，目标为
  segment 1 / GPU VA `0x70000000`（内部帧缓冲）。修正 `qcom_gpu+0x26d30`
  的 Present 解析后私有字段正确（src seg=2、VA=`0x280000000`；
  dst seg=1、VA=`0x70000000`），resolver 两个调用均成功，worker 实际
  执行了 11 次 CPU copy（`0x1b78c`）。
- 但源 surface 的 CPU 映射（segment 2 PFN 表）采样像素全为 0，目标帧
  缓冲也保持全 0；因此黑屏。原因可能是源 allocation 在该临时路径中
  本来未填充，或 PFN/缓存一致性还有问题。
- 尝试强制走 GPU blit（resolver type 标志）会导致内部提交 poll 超时
  `0xC00000B5`，并在多次测试后触发 `LiveKernelEvent 141` /
  `dwm.exe` 崩溃；该方向已停止，不再启用。
- 结论：Windows 原生刷新率切换属于**未解决缺陷**。请使用
  `Mojito Refresh.exe`；若误用设置导致黑屏，等待约 15 秒自动回滚为
  144 Hz，若配置被保存为 120 导致开机黑屏，需要先在登录前恢复 144
  （作者机通过 Winlogon 桌面调用 `ChangeDisplaySettingsExW(144)` 并
  改写 `GraphicsDrivers\Configuration` 的 VSync/HSync/PixelRate 为
  `1456358400/10113600` 等 144 值），再重启进入桌面。

## 7. 许可与来源

`repro/woa/refresh/src/mojito_refresh.c` 与 `mojito_rate_ui.c` 为本项目
编写的 GPL-2.0 代码。寄存器地址/时序表来自本机 UEFI 144Hz 时序与
MDSS 实测；qcom_gpu 内部 RVA 与钩子模式来自对本机合法取得的 Erhai
26.12.4.137 驱动的分析，未包含或复制任何厂商二进制。Erhai 参考包来源与
许可说明见 [`THIRD_PARTY.md`](../../../THIRD_PARTY.md)。
