# Windows USB 设备模式 PC 直连（MojitoLink，acpi187–acpi190）

**状态：2027-01-01 健壮性版（`mojito_link.exe` `1b845590…`，25,600 B）已在
纯 WOA 26300 cleanroom 实机部署并验证 function/link。** 相比 2026-12-31 版：
删除了启动时自动 `pnputil /restart-device "ACPI\QCOM0C8B\0"` 恢复（主机未
配置/接口缺失时只等待重试，避免与主机枚举竞态）；`exec` 改为 15 s 上限
并通过 Job Object 终止整个子进程树；宿主机 `mojitolink.py open_dev` 在
设备刚启动/半枚举/未配置时按等待窗口重试。已在连续两次重启后验证启动日志
无 `restart URS`/`host not configured`，服务直接 `activated` 且主机 `ping`
正常；`exec Start-Sleep 60` 16 s 内返回超时状态且服务保持可用。
在 acpi221 + Windows 11 Pro
26300 ARM64 上，`MojitoLink` 服务只做 PC link（function 角色）：启动读取
`RoleSwitchMode`，2=function（打开 GenericUsbFn 接口提供 `1209:8752`），
1=host（服务空闲，鼠标/手机/键盘可用，PC link 关闭）。角色切换完全手动：
用户在 WinUI 3 **Mojito 控制中心**（[`../control-center/README.md`](../control-center/README.md)）
选择模式，服务写入 `RoleSwitchMode` 后重启 Windows 让 URS 以目标角色初始化；
角色切换/正常运行时不再调用 `pnputil /restart-device`，也没有自动 host/function 切换；2027-01-01 起启动阶段也**不再自动重启 URS**（接口缺失或主机未配置时仅按秒轮询等待；见 §2）。
2026-12-24 的动态自动角色版本已弃用（曾出现 60 秒 `restart URS timeout`、
外设不工作/插回 PC 后 link 不枚举；复现注意事项见 §8）。
宿主机 Linux 通过 `mojitolink.py` 获得 SYSTEM 权限远程 shell 与分块文件读写。

相关阶段记录见
[`../../uefi/stages/woa-acpi187-190-usb-link.md`](../../uefi/stages/woa-acpi187-190-usb-link.md)，
维护 helper 见 [`../ufs-winpe/README.md`](../ufs-winpe/README.md)。

## 1. 由谁组成

| 组件 | 位置 | 说明 |
|---|---|---|
| DSDT URS/UFN 节点 | `repro/uefi/mojitoProductPkg/AcpiTables/Dsdt.asl` | `UUPC` + `URS0`（`QCOM0C8B`，`PNP0CA1`/`QCOMFFE1`）+ `USB0`/`UFN0` 子设备；Windows `urssynopsys`/`ufxsynopsys` 绑定 |
| UEFI 交接 | `repro/uefi/patches/woa-usb-ufn-handoff.patch` | ProductCore `PrepareBoot` Windows/UEFN 分支保留 UEFI DWC3 device 状态到 EBS；EBS 先 halt/fence DWC3，再把 USB0 SMMU CB 切成 S1-off identity |
| SimpleInit 运行钩子 | `repro/uefi/patches/woa-simpleinit-prepare-boot.patch` | `PianoProductRuntime` rev5 增加 `PrepareBoot`；SimpleInit 在 `LoadImage` 任何 OS EFI 前调用 `PianoProductPrepareBoot(dp)` |
| Windows 服务 | `src/mojito_link.c` | 原生 ARM64 Win32 服务（`mainCRTStartup` 入口，无 CRT）；按启动时的 `RoleSwitchMode` 进入 function（打开 `GenericUsbFn` 并处理 RPC）或 host（空闲）；消费 `force_function.flag` / `force_host.flag`，写 `RoleSwitchMode` 后重启，不做运行时 URS PnP 重启 |
| 桌面控制中心 | `../control-center/src/` | WinUI 3 单窗口 app（Settings 风格）：概览、电池充电上限、显示刷新率/常亮、USB 模式手动切换 |
| 宿主机客户端 | `src/mojitolink.py` | pyusb 客户端；`ping` / `exec` / `read` / `write` |
| 离线安装 | `../ufs-winpe/src/mjt_init.c` | 维护 helper `OfflineConfigureLink()` 写服务和 USBFN 注册表并复制 `mojito_link.exe`；`DumpLinkState()` 采集链接诊断 |

## 2. Windows 侧配置

服务启动时自己重建/确认以下键（离线 helper 同样写入）：

- `HKLM\SYSTEM\CurrentControlSet\Services\MojitoLink`
  - `ImagePath = C:\Windows\System32\mojito_link.exe`（**不要**写
    `\SystemRoot\...`，用户态服务 SCM 启动失败）
  - `Type = 0x10`、`Start = 2`、`ErrorControl = 1`、
    `ObjectName = LocalSystem`
- `HKLM\SYSTEM\CurrentControlSet\Control\USBFN`
  - `VID = 0x1209`、`PID = 0x8752`、`bcdDevice = 0x0101`
  - `ManufacturerString = mojito`、`ProductString = mojito Windows link`、
    `SerialNumberString = MOJITO0001`
  - `CurrentConfiguration = MojitoLink`
  - `Default`、`Configurations\Default`（`InterfaceList=GenericUsbFn`）、
    `Configurations\MojitoLink`（`InterfaceList=GenericUsbFn`）
  - `Interfaces\GenericUsbFn`：
    `InterfaceGuid={6D1E0B9A-4C2F-4B8E-9A8A-5E2F1C3D7A01}`，
    端点描述符 bulk IN `0x81` / OUT `0x01`，512 字节。
- `HKLM\SYSTEM\CurrentControlSet\Enum\ACPI\QCOM0C8B\0\Device Parameters\RoleSwitchMode = 2`
  （1=host，2=function）。

服务循环（2026-12-25 手动角色版）：

1. 启动以持久 `Services\MojitoLink\Parameters\DesiredRole` 为权威（缺失时回退
   `RoleSwitchMode`），读取实际 `RoleSwitchMode` 并记录 `startup raw role` /
   `startup desired role`；两者不一致时服务把 `RoleSwitchMode` 恢复为
   `DesiredRole`（驱动/系统可能在启动中改写该值），再按 `DesiredRole` 进入
   function/host 分支；
   - **function 模式**：写 USBFN 配置；通过 `CM_Get_Device_Interface_ListW`
     找 `{6D1E0B9A-4C2F-4B8E-9A8A-5E2F1C3D7A01}`，打开后
     `IOCTL_CLASS_INFO_EX(0x22C03A)` 取管道、`IOCTL_ACTIVATE(0x22C02C)` 激活；
     用 overlapped `TRANSFER_OUT(0x22C016)` / `TRANSFER_IN_ZLP(0x22C011)`
     收发帧。`ERROR_BUSY(170)` / `ERROR_OPERATION_ABORTED(995)` 视为对端尚未
     `SET_CONFIGURATION`，保持句柄每 250 ms 重试；接口缺失时每 2 秒重试并
     记录一次 `interface missing; waiting`；
   - **host 模式**：服务空闲（不配置 USBFN、不打开 link 接口），由 URS
     提供 xHCI 主机角色；PC link 不可用是预期行为。
2. **手动切换**：控制中心写 `C:\ProgramData\MojitoLink\force_function.flag`
   或 `force_host.flag`；服务在 `WorkerLoop` / `LinkLoop` 消费并删除 flag：
   - 两个 flag 都无条件执行 `SetRoleSwitchMode(target)`、写入
     `DesiredRole/CurrentRole/WantedRole` 并 `shutdown.exe /r /t 2 /f`，即使目标
     与当前角色相同也重启以重新初始化 USB（控制中心“已是当前模式”路径同样
     走 flag，不再用 registry 猜测）；
   - `SERVICE_CONTROL_STOP` 处理修正为 control=1（此前写 0 导致 `sc stop`
     超时）；`ServiceMain` 仍不写 `RoleSwitchMode`。
3. **启动不自动重启 URS（2027-01-01 起）**：旧版在启动后 10 s 内未收到主机
   配置/帧时自动调用 2 次 `pnputil /restart-device "ACPI\QCOM0C8B\0"`；实践
   表明 URS 重启会和主机枚举竞争，可能留下半枚举/Configuration not set，且
   历史上出现过 60 s 卡死。当前版本全部删除该自动恢复与 `RestartUrsBounded`：
   - function 模式激活后若主机尚未 `SET_CONFIGURATION`（持续 `rx err=170`）
     或未收到帧，`LinkLoop` 保持接口句柄并每 250 ms 重试；
   - 接口缺失时记录一次 `interface missing; waiting` 后每 1 s 重试；
   - 主机侧 `mojitolink.py open_dev(wait)` 在临时无设备/未配置时轮询重试
     （`find`/`get_active_configuration`/`set_configuration`），直到超时。
   实测两次正常重启与 `sc stop/start` 服务重启均无需 URS 重启即可由主机
   完成配置并恢复 `ping`。
4. 服务停止/关机时**不再覆盖 `RoleSwitchMode`**，以免破坏用户选择的 host/function；
   控制中心在目标与当前相同时提供直接重启设备以重新初始化 USB 的入口。
5. 日志写到 `C:\Windows\Temp\mojito_link.log`，每行带 `[GetTickCount]` 时间戳；
   正常日志包含 `startup raw role=` / `startup desired role=`、
   `usbfn configured; function mode`、`interface found`、`activated`、
   `host configured`（2027-01-02 新 `0733752f…` 28,672 B 增加）、
   `link loop exit`、手动切换 `manual switch ...; reboot`。若主机长时间未发
   `SET_CONFIGURATION`，新构建记录一次 `host has not configured interface
   after 10s; waiting`；接口缺失时仅记录一次 `interface missing; waiting`。
   2027-01-02 定位：设备侧近期每次启动都正常 `interface found → activated`；
   Windows 启动早期 `1209:8752` 先枚举而服务稍后 activate，Linux 首次自动
   `SET_CONFIGURATION` 失败后不会重试，主机需用 `--wait 180` 重试（见 §5）。
6. 历史动态版（2026-12-24）曾按 `mojito_ucsi` 状态自动切 host/function，
   使用 `pnputil /restart-device "ACPI\QCOM0C8B\0"`；该路径偶发 60 秒卡死并
   导致外设不工作/link 不枚举，已移除。相关排错警告仍见 §8（特别是永远不要
   对 URS 执行 `pnputil /disable-device`）。

Registry 注意点：`USBFN\Default` 与 `Configurations\Default` 必须存在，
`Interfaces\GenericUsbFn` 不要写 `InterfaceNumber`；类驱动必须发
`ACTIVATE_USB_BUS`，否则 UFX 不会 Run。

## 3. 链路协议

宿主 -> Windows 帧：`[LE32 len][op u8 + payload]`（`len = len(op+payload)`），
Windows 回复：`[LE32 len][LE32 status + data]`。

| op | 名称 | 请求 payload | 回复 data | 说明 |
|---|---|---|---|---|
| 1 | ping | 无 | `"mojito-link\n"`（status=0） | 健康检查 |
| 2 | exec | UTF-8 命令（无 NUL） | `u32 status + u32 exit_code + output` | `cmd.exe /c <cmd>`，SYSTEM 身份，**15 s 超时**（Job Object 杀进程树，超时 exit_code=`0xEE000003`），输出上限约 60 KB |
| 3 | readfile | `u32 offset + u32 maxlen + path` | `u32 status + u32 n + bytes` | 路径按 payload 长度截断并补 NUL；偏移读，客户端每块 56,000 B 循环直到短读 |
| 4 | writefile | `u32 offset + path\0 + data` | `u32 status + u32 written` | offset=0 时 `CREATE_ALWAYS`，否则 `OPEN_EXISTING` + 定位；客户端分块写，返回长度校验 |

Windows 错误码直接放在 `status`（例如找不到文件为 `0x2`）。

## 4. 构建服务

```bash
SDK_PKG=/path/to/sdk/pkg CLANG_BIN=/path/to/clang/bin \
  bash repro/woa/link/src/build.sh /tmp/mojito_link.exe
```

- 需要 `clang-19` + `lld-link` + Windows SDK/WDK 头文件（`SDK_PKG` 布局同
  `repro/woa/ufs-winpe/src/build_helper.sh`）。
- 必须加 `-mno-stack-arg-probe`，否则 ARM64 链接报未定义 `__chkstk`；
  入口 `/entry:mainCRTStartup`，`/include:g_anchor` 保留入口段。
- 当前实机二进制 `mojito_link.exe` 25,600 B，sha256
  `1b845590ebf0177e530b2b260f51b9eea9a8738a705ff45348b43ff3e6103d44`
  （2027-01-01 健壮性版；`build.sh` 加 `/Brepro`，源 `mojito_link.c`
  `6633e4d3…`、`build.sh` `c6f5fb63…`、`mojitolink.py` `56a3c98f…`）。
  历史版本：28,672 B `6404275e…`（2026-12-31 启动恢复版）、21,504 B
  `e7f2104e…`、28,160 B `e0a8b72b…`。

## 5. 宿主机使用

依赖 `pyusb`，并需要 udev 让普通用户可读写设备节点：

```bash
# /etc/udev/rules.d/99-mojito-link.rules
SUBSYSTEM=="usb", ATTRS{idVendor}=="1209", ATTRS{idProduct}=="8752", MODE="0666"
# sudo udevadm control --reload-rules && sudo udevadm trigger
```

作者机使用 venv python + 工作区 `.edl-deps`：

```bash
export PYTHONPATH=/path/to/YARP/.edl-deps
PY=/path/to/Project-SunUEFI/.venv/bin/python

# 确认枚举：lsusb 应显示 ID 1209:8752 Generic mojito Windows link
# 注意：1209:8752 在 Windows 启动早期就会出现，但 MojitoLink 服务稍后才
# activate 接口；Linux 首次自动 SET_CONFIGURATION 若撞在激活前会失败且不重试，
# 表现为“已枚举但半枚举/无提示窗口”。启动后请用 --wait 180 等主机侧重试成功。
$PY repro/woa/link/src/mojitolink.py --wait 180 ping
$PY repro/woa/link/src/mojitolink.py exec 'whoami'
$PY repro/woa/link/src/mojitolink.py exec 'sc query MojitoLink'
$PY repro/woa/link/src/mojitolink.py read 'C:\Windows\Temp\mojito_link.log' /tmp/link.log
$PY repro/woa/link/src/mojitolink.py write /tmp/mojito_link.exe 'C:\Windows\System32\mojito_link_new.exe'
```

客户端初始化只在设备没有活动配置时调用 `set_configuration`，避免每次
进程启动重置接口；`open_dev` 在 `--wait N` 窗口内对“设备刚消失/尚未活动
配置/配置失败”循环重试；读端按 64 KiB 读入缓冲区再按协议长度切片，避免
短读触发 `Overflow`。`read`/`write` 的参数顺序分别是
`read <winpath> <localpath>`、`write <localpath> <winpath>`。服务刚重启或
系统启动 URS 重置期间建议用 `--wait 180`（至少 60–90 秒，覆盖 Windows
桌面与 MojitoLink 服务激活窗口；不要看到 `1209:8752` 就立刻重启设备）。
新服务的 `mojito_link.log` 会额外记录 `host configured` 或
`host has not configured interface after 10s; waiting`，用于区分主机未重试
还是设备接口未激活。

## 6. 在线更新服务

新服务文件可先用当前链路写到 `C:\Windows\System32\mojito_link_new.exe`，
再用一个**脱离服务进程的 SYSTEM 计划任务**停止/替换/启动，避免服务在
自己的 `exec` 子进程里被终止造成死锁：

```bat
@echo off
ping -n 5 127.0.0.1 >nul
taskkill /F /IM mojito_link.exe >nul 2>&1
ping -n 2 127.0.0.1 >nul
copy /Y C:\Windows\System32\mojito_link_new.exe C:\Windows\System32\mojito_link.exe
sc start MojitoLink
```

```bat
schtasks /Create /TN MjtLinkUpd /TR "C:\Windows\Temp\do_upd.bat" /SC ONCE /ST 00:00 /RU SYSTEM /F
schtasks /Run /TN MjtLinkUpd
```

服务启动后 URS 会重置 USB 设备，主机端 `1209:8752` 会短暂消失再出现
（实测约 2 秒），随后 `ping` 恢复。旧版服务的 `read`/`write` 协议与新
客户端不兼容；从旧版升级时要么走维护 helper，要么用旧格式 `op4
(path\0data)` 上传新 exe 与批处理后再重启。

## 7. 实机验证记录（2026-12-16 深夜）

- 设备枚举：`Bus 005 Device 080: ID 1209:8752 Generic mojito Windows link`。
- `ping` -> `mojito-link`；
- `exec whoami` -> `nt authority\system`；
- `exec 'whoami /groups | findstr /i Administrators'` ->
  `BUILTIN\Administrators ... Enabled`（离线 SAM 修复已生效，见维护 helper）；
- `read C:\Windows\Temp\mojito_link.log` -> 6411 B 成功；
- `write` 23 B 文本 + 139,500 B 二进制后 `read` 回读，`cmp` 完全一致
  （sha256 `fbbef02f…`）。

**2026-12-24 USB host/function 动态角色验证：**
- `mojito_ucsi` 0.3.1.0（UcmCx 轮询客户端，1 秒 `GET_CONNECTOR_STATUS`）+
  `mojito_link.exe` 28,160 B `4e7ac09f…`。
- 拔掉 PC 后自动 `RoleSwitchMode=1`（host）；先后接手机、鼠标，UCSI 均报
  `Connected=1, PowerDirection=1`（provider/source），两个外设均可用；
  外设拔掉后 host 保持，不自动退出。
- 插回 PC 后约 12 秒（连续 PC 型状态）切回 `RoleSwitchMode=2`；
  `pnputil /restart-device` 实测 79–94 ms，随后 `interface found/activated`
  与主机 `ping` 自动恢复；重复拔插一次同样恢复。

**2026-12-24 深夜手动开关与重试冷却验证：**
- 设备上在线替换为 29,184 B `7c321682…` 服务（原 `28,160 B E0A8B72B…`），
  安装 `install_manual_switch.ps1` 后桌面/开始菜单/公共桌面均出现
  `MojitoLink 连接电脑`（19 字符 .lnk），`C:\ProgramData\MojitoLink` 已授予
  `BUILTIN\Users:(OI)(CI)(M)`，服务 recovery 为 restart 3/5/10 秒。
- 手工写 `force_function.flag` 后日志出现 `link loop exit` →
  `manual force function` → `restart URS ms=188` → `manual restart URS done`
  → `interface found/activated`；主机侧 `1209:8752` 断开约 3 秒后重新枚举，
  `ping` 恢复，flag 被服务删除。

**2026-12-25 手动角色服务与 WinUI 3 控制中心：**
- `mojito_link.exe` 更新为 21,504 B `d98e8429…`：启动日志
  `startup role=2` / `usbfn configured; function mode` / `interface found` /
  `activated`；`force_function.flag` 被消费并记录 `manual function requested; already function`，
  link 保持可用。
- **2026-12-31 启动自动恢复验证**：00:56 重启后主机 `1209:8752` 未配置；新服务
  日志 `[22250] host not configured after startup wait` →
  `restart URS try=1 ms=2093`（仍 170）→ `try=2 ms=78` → 重新 activated，
  约 57 s 后主机自动恢复 `ping`，无需人工拔插；00:51 的一次正常启动则直接
  `activated` 后由主机配置成功。旧版此处需设备管理器“重启设备”或拔插 USB-C。
- **2027-01-01 健壮性版实机验证**：`mojito_link.exe` 25,600 B `1b845590…`
  在线部署后，连续两次正常重启/服务重启的日志均为 `startup raw role=2` →
  `usbfn configured; function mode` → `interface found` → `activated`，无
  `restart URS` / `host not configured`；主机 `mojitolink.py --wait` 直接
  `ping` 恢复。`exec 'powershell ... Start-Sleep -Seconds 60'` 实测约 16 s
  返回超时（exit_code `0xEE000003` → 客户端退出码 3），服务进程存活且后续
  `ping`/`exec` 正常；Job Object 失败时回退 `TerminateProcess`。
- 2026-12-25 晚修复验证：`DesiredRole` + `RoleSwitchMode` 失配模拟（raw=1, desired=2）
  重启服务后日志 `startup raw role=1` / `startup desired role=2` /
  `restore RoleSwitchMode=2` → `function mode` → link 恢复；用户确认控制中心
  外设模式/连接电脑切换测试正常（`RoleSwitchMode=2`, `DesiredRole=2`）。
- 控制中心（WinUI 3）实机验证：四页导航/卡片/Settings 风格；充电开关
  UIA 切换 → `ChargeLimitEnable` 0→1→0 正常写入；刷新率 120→144 均返回
  “已应用 … 硬件时序”；屏幕常亮关闭→开启后 `powercfg` AC/DC `VIDEOIDLE`
  恢复 0。USB 模式按钮沿用本服务 flag 流程，本次未实际点击切换。

**2026-12-31 USB-C 扩展坞 Host 角色实机验证：**
- 控制中心同路径（`force_host.flag`）切换并重启后 `RoleSwitchMode=1`、
  `DesiredRole=1`、`MojitoLink` 为 `host mode idle`；xHCI
  `URS\VEN_QCOM&DEV_0C8B&HOST\...` 与扩展坞两个 Hub
  `USB\VID_35D6&PID_2510`（USB2.1 Hub）、`USB\VID_35D6&PID_3510`
  （USB3.2 Hub）均正常枚举。
- **必须关闭 USB 选择性暂停**：默认 AC/DC=1 时，空载的 USB2.1 Hub 在枚举
  约 12 s 后被 Kernel-PnP 事件 1010 记为“在总线上报告为缺少”并删除，导致
  USB2 鼠标无反应、后续 U 盘也不再枚举；把 `powercfg` USB 设置（子组
  `2a737441-1930-4402-8d77-b2bebba308a3`、设置
  `48e6b7a6-50f5-4782-a5d4-53bb8f07e226`）的 AC/DC 都设为 `0` 后冷启动，
  两个 Hub、ASUS 鼠标与 Kingston U 盘稳定在线。
- **USB-C 插头方向**：一面只能枚举 `USB2.1 Hub`（USB2 回退），翻 180°
  后 `USB3.2 Hub` 才出现，U 盘改挂 USB3.2 Hub 走 SuperSpeed；重启时扩展坞
  已插着也可能只出现 USB2.1 Hub，翻面/重插即可恢复。使用扩展坞时保持能出
  USB3.2 的朝向。
- 外设实测：ASUS 鼠标 `VID_0B05&PID_1C0C`（HID mouse+keyboard，挂 USB2.1
  Hub）、Kingston DataTraveler 3.0 `VID_0951&PID_1666`（Ventoy，挂 USB3.2
  Hub，SuperSpeed）、vivo X300 `VID_2D95&PID_6013`（MTP + ADB）；扩展坞
  PD 口接 PD 充电器时电池 `AC=True Chg=True`。
- **UCSI 状态限制**：扩展坞 PD 充电器接入时 `mojito_ucsi` 的
  `Connected/StatusRaw=0`（ADSP PPM 仍发 connector-change 通知但
  `GET_CONNECTOR_STATUS` 的 `MESSAGE_IN` 全 0）；仅拔掉 PD 充电器立即恢复
  `Connected=1, StatusRaw=0x403d0000, PowerMode=5, PowerDirection=1,
  PartnerType=2, Partner=1`。USB/充电不受影响，详见
  [`../usbc/README.md`](../usbc/README.md) 已知限制。
- 复现注意：Host 模式下 PC link 按设计不可用；远程诊断需在切换前安装独立
  WiFi 通道，且该通道仅作实验诊断，不属于产品。`configure_cleanroom.ps1`
  已自动把 USB 选择性暂停 AC/DC 设为 0；`check_cleanroom.ps1` 输出
  `USB_SelectiveSuspend AC=0 DC=0`。

## 8. 排错

> **2026-12-25 实机踩坑警告（host/function 切换；复现前必读）**
>
> - **不要**对 `ACPI\QCOM0C8B\0` 执行 `pnputil /disable-device`。它返回
>   `3010`（待重启完成），下次重启后 Windows 会把 URS 控制器直接禁用，
>   `1209:8752` 不再枚举；只能在设备管理器启用
>   `Synopsys USB 3.0 Dual-Role Controller`（或管理员 PowerShell 执行
>   `pnputil /enable-device "ACPI\QCOM0C8B\0"`，必要时再重启）恢复。
> - **不要**用 `devcon restart "@ACPI\QCOM0C8B\0"` 做替代：它返回 `rc=1` 并
>   提示 `Requires reboot`，并不会现场重启设备。
> - 历史动态版与旧自动恢复版（均已删除）在 host/function 切换或长时间运行后调用
>   `pnputil /restart-device` 偶发卡死 60 秒并持续超时；当前 1b845590 版已删除
>   动态切换、看门狗和启动后自动 `pnputil /restart-device`，接口缺失或主机未
>   配置时只轮询等待。复现机上仍不要用无限自动重启看门狗或反复 disable/remove
>   测试 URS；如果重启后 link 不枚举，操作设备管理器“重启设备”或在控制中心点
>   “重启设备（重新初始化 USB）”。排查时可查看 `C:\ProgramData\MojitoDiag\boot`
>   的 `MojitoBootWatch` 取证（见 `../diagnostics/README.md`）。

- 主机看不到 `1209:8752`：打开 **Mojito 控制中心 → USB 连接**，确认当前
  `RoleSwitchMode=2`；若已是 function，点“连接电脑”会提示重启设备以重新
  初始化 USB（或直接“重启设备”）。仍不出现时在设备管理器对
  `Synopsys USB 3.0 Dual-Role Controller` 执行“重启设备”（**不要**禁用）。
  再看 `C:\Windows\Temp\mojito_link.log`（旧日志经 `DumpLinkState` 复制到
  ESP `\mjtlog\link_prev.log`）。若反复 `activated -> rx err=170`，是
  acpi189 早期 UEFI 停止 DWC3 device service 导致寄存器被恢复；换 acpi190
  （保留 DWC3 状态到 EBS）。
- 服务不启动：确认 `ImagePath` 是 `C:\Windows\System32\mojito_link.exe`；
  检查 `sc query MojitoLink`、`setupapi.dev.log` 中 `ACPI\QCOM0C8B\0` 是否
  绑定 `urssynopsys.inf` + `qcursext.inf`。
- 角色仍为 host：当前为**手动角色**，检查 `Services\MojitoLink\Parameters`
  的 `DesiredRole/CurrentRole` 与 `ACPI\QCOM0C8B\0\Device Parameters` 的
  `RoleSwitchMode`（1=host，2=function）；必要时在控制中心点“连接电脑”并重启。
  用 `../usbc/scripts/usb_role_status.ps1` 查看 UCSI/URS/xHCI 状态；扩展坞接 PD
  充电器时 UCSI `Connected=0` 是已知 PPM 上报限制，不代表角色切换失败（见 §7）。
- USB host 外设不枚举：先确认 `RoleSwitchMode=1`、`ACPI\QCOM0C8B\0` 已重启
  且 xHCI 子设备/`USBXHCI` 出现；若仍无 VBUS/设备，检查 ADSP pmic_glink
  UCSI 的 `PowerDirection` 与 USB-C 线缆/供电（host 需端口供电）。外设插入
  后 UCSI 要 6–8 秒才从 consumer 过渡到 provider/source，属正常现象。
- USB-C 扩展坞场景（2026-12-31）：
  - 空载 USB2.1 Hub 枚举约 12 s 后消失 / USB2 鼠标失效：确认 USB 选择性
    暂停 AC/DC 都为 0（`powercfg /q SCHEME_CURRENT 2a737441-1930-4402-8d77-b2bebba308a3 48e6b7a6-50f5-4782-a5d4-53bb8f07e226`）；
    清零并冷启动后恢复；`configure_cleanroom.ps1` 已自动配置。
  - 只看到 `USB2.1 Hub`（`PID_2510`）看不到 `USB3.2 Hub`（`PID_3510`）：
    翻转 USB-C 接头 180° 重插（或先拔插扩展坞）；这是朝向/线序差异，不是软件。
  - 扩展坞接 PD 充电器时 `mojito_ucsi` 报 `Connected=0/StatusRaw=0`：已知
    ADSP PPM 上报限制，USB Hub/外设/PD 充电均正常，拔掉 PD 充电器立即恢复；
    不要据此判断角色或供电失败。
  - 扩展坞不供电、Hub 全消失：检查扩展坞 PD 输入是否接 PD 充电器；扩展坞
    供电断开时 Hub 不会枚举，电池显示 `AC=False`。
- 设备枚举 `1209:8752` 但主机报 `Configuration not set`：先在主机查是否
  有残留 `mojitolink.py` 进程占用接口；服务日志若反复
  `activated -> rx err=170 -> link loop exit`，是旧版 5 秒重枚举循环，
  升级到 `4e7ac09f…` 版服务后应保持接口不关闭。
- 主机 `Overflow (errno 75)`：请求长度小于设备回复；客户端应使用 64 KiB
  缓冲读取再切帧。
- 主机第一次命令后超时：不要在每次 `open_dev` 强制 `set_configuration()`；
  当前客户端仅在 `get_active_configuration()` 失败时才 `set_configuration()`，
  并在 `--wait` 窗口内重试半枚举状态。服务端 `exec` 现在 15 s 上限（Job
  Object 杀子进程树），超时返回 `0xEE000003`，不会让 link 永久卡住；仍
  不要在 `exec` 里启动后台常驻进程/大文件阻塞命令。
- 主机命令偶发超时后，先 `ping` 并检查是否仍有旧 `mojitolink.py` 进程占用
  接口；服务每次只处理单请求，若客户端被杀可能收到旧响应，重试即可恢复。
- 设备节点权限：检查 udev 规则 `MODE="0666"`（不要写成 `MODE=="0666"`）
  并重载规则。

## 9. 指纹

| 产物 | sha256 |
|---|---|
| `mojito_link.c`（**当前 2027-01-01 健壮性版**） | `6633e4d3c0debeebf68bebd04db18bd676730440bb167df5ccda63520a531e27` |
| `mojitolink.py`（**当前 open_dev 重试版**） | `56a3c98f558a5f1503bfb812391f6d618ca47826a324bfc57c303e5b1a75a228` |
| `build.sh` | `c6f5fb63aefdb85c89653f34063623ace4ab09d5cb6627eb84ebd4acb245f433` |
| `mojito_link.c`（2026-12-31 启动自动恢复版，历史） | `ebf3e1bae4422956796d897e2e4566e2b2537390751be10606558d06639f6b26` |
| `mojito_link.c`（历史手动角色版） | `ef03aa82a892e3955e43430eae514a786c339ea8a3e2eb89d964cc72288e6b85` |
| 实测 `mojito_link.exe`（25,600 B，**当前**） | `1b845590ebf0177e530b2b260f51b9eea9a8738a705ff45348b43ff3e6103d44` |
| 旧版 `mojito_link.exe`（28,672 B，2026-12-31 启动恢复版） | `6404275e80079bce9c1ad0eee5424aac40ca270b6d13f85ff6da5ca01219cad1` |
| 实测 `mojito_link.exe`（28,160 B，动态角色版） | `4e7ac09fea08f7c03df958dbb0f4519ecb2e65ee966b551e190f34998adaf57d` |
| 旧手动开关版 `mojito_link.exe`（29,184 B，历史） | `7c321682881b1fba3e3f73216e65c543dfb730875363085ea5abfa9a862a7fc8` |
| 手动角色版 `mojito_link.exe`（21,504 B，已实机验证） | `e7f2104e2e5e9f3d58998277a895a6382d22d127054da705ec130600687dab4d` |