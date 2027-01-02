# MojitoPen helper（手写笔触膜手势 + FE41 使能）

`MojitoPen.exe` 是运行在 `MOJITO\mojito` 交互会话的后台助手：

- 打开手写笔 BLE HID 的 **COL02** 接口，读取 Report ID 2 的 21-bit 自定义
  Consumer usage（原厂笔身触膜手势）。
- 在助手启动、笔 HID 重新打开或重连时，通过已配对笔的 FE40/FE41 GATT
  服务写入 `08 05`（触膜模式）和 `08 06 3F`（全开双击/三击/滑动/捏压/笔尾），
  等待笔回执 `08 06 3F 01` 后标记启用。
- 将状态写入 `HKLM\SYSTEM\CurrentControlSet\Services\mojito_pen\Status`：
  `GestureLast`/`GestureName`/`GestureTime`/`GestureCount`/
  `GestureRawLast`/`TouchfilmEnabled`/`PenHidConnected`，并在连接时读取
  BLE Battery Service（0x180f / 0x2a19）写入 `BleBattery`/`BleBatteryTime`。
  只有有效手势的按下事件计入 `GestureCount`（松开事件只记日志）。
  2026-12-30 起，任意非零 Report ID 2 报告（包括未映射动作的握持/唤醒
  `0x0605`）都会递增 `HidActivity` 并写 `HidActivityTime`，供
  `MojitoRefreshApply.exe` 在笔靠近屏幕前提前切 120Hz；助手启动时会先写一次
  `HidActivity`（沿用既有计数）确保键存在，避免第一份报告被当作基线而漏掉。
  2027-01-02 标准化第 2 项：`MojitoPen` 优先通过 `\\.\MojitoPen`
  `IOCTL_MOJITO_PEN_ACTIVITY`（`0x222504`）上报触膜活动，由 `mojito_pen` 驱动
  递增/镜像 `HidActivity`；IOCTL 不可用时回退旧注册表写入。新发布
  `MojitoPen.dll` 27,648 B `541dd4af…`（Linux `.NET 8 dotnet publish
  -p:EnableWindowsTargeting=true` 构建，live 替换后任务运行正常）。
- 可选把按下事件映射为 Windows 动作；配置在
  `HKLM\SYSTEM\CurrentControlSet\Services\mojito_pen\Parameters`：
  `DoubleTapAction`（默认 7 打开控制中心）、`SwipeUpAction`（默认 3 PageUp）、
  `SwipeDownAction`（默认 4 PageDown）、`SqueezeAction`（默认 0）、
  `TailAction`（默认 0）、`ActionEnable`（默认 1）。

动作编号：0 无 / 1 Ctrl+C / 2 Ctrl+V / 3 PageUp / 4 PageDown / 5 音量+ /
6 音量- / 7 打开控制中心 / 8 Ctrl+Z / 9 Win+Shift+S / 10 播放暂停 /
11 下一曲 / 12 上一曲 / 13 静音 / 14 显示桌面 Win+D / 15 任务视图 Win+Tab。
控制中心手写笔页“触膜手势”卡片可直接修改这些映射和总开关 `ActionEnable`。

笔的 BLE 地址不写入源码/仓库，运行时从 `Services\nxbt\Parameters` 的
`PenLo`/`PenHi` 读取（与 nxbt PenShim 相同来源）。

## 手势 usage 映射

| HID usage（Report ID 2） | 事件 | Android 对应 keycode |
| --- | --- | --- |
| `0x0601` | 双击 | 601 |
| `0x0613` | 上滑（当前标签，Android 侧对应 COPY 278） | 613 |
| `0x0612` | 下滑（当前标签，Android 侧对应 PASTE 279） | 612 |
| `0x0619` / `0x0620` | 捏压按下 / 松开 | 619 / 620 |
| `0x0623` / `0x0624` | 笔尾按下 / 松开 | 623 / 624 |

> 上/下滑方向按 Android ZUI `sendMsgStylusSlideKey` 的 COPY/PASTE 分支标注；
> 如实际方向相反只需交换 `SwipeUpAction`/`SwipeDownAction` 或改标签。

## 构建与安装（Windows 11 ARM64）

```powershell
cd repro\woa\stylus\helper
dotnet publish MojitoPen.csproj -c Release -r win-arm64 --self-contained true -o out
powershell -ExecutionPolicy Bypass -File install.ps1 -SourceDir .\out
```

Linux 交叉发布（2026-12-30 实机用 .NET 8.0.428 验证，无需 Windows SDK）：

```bash
dotnet publish MojitoPen.csproj -c Release -r win-arm64 --self-contained true \
  -p:EnableWindowsTargeting=true -o out
```

`install.ps1` 把发布目录复制到 `C:\Program Files\MojitoPen`，删除旧的测试任务，
注册登录后 10 秒启动的计划任务 `MojitoPen`（`MOJITO\mojito` 交互会话，最高权限），
并立即启动。日志在 `C:\ProgramData\MojitoPen\MojitoPen.log`。

cleanroom 集成：把 `dotnet publish` 输出放到 Control Center 发布目录的
`MojitoPen\` 子目录（即 `CONTROL_CENTER_OUT\MojitoPen`）；`control-center\install.ps1`
会一并安装 `MojitoPen` 助手和登录任务。助手启动时还会通过 `StartService("mojito_pen")`
拉起 `mojito_pen` 内核服务，因此该服务保持 `DEMAND_START` 即可。
