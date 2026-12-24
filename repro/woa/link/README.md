# Windows USB 设备模式 PC 直连（MojitoLink，acpi187–acpi190）

**状态：2026-12-16 深夜实机验证（Windows 11 Pro 26200）；2026-12-22
官方 26300 cleanroom 上仍然正常（`1209:8752` 枚举、`ping`/SYSTEM exec
可用），当前固件 acpi221（2026-12-24 复核）。2026-12-24 增加 USB
host/function 动态角色：host 模式下 USB 鼠标/手机/键盘可用（`RoleSwitchMode=1`），
拔掉后保持 host 可连续换外设；插回 PC 后约 12 秒自动切回 function 并恢复
`1209:8752`（设备实测，见 §7）。**已知问题（2026-12-25）：** host/function 切换时
`pnputil /restart-device "ACPI\QCOM0C8B\0"` 会偶发卡死 60 秒并持续超时，表现为
鼠标/手机不工作、插回 PC 后 `1209:8752` 不枚举；手动 `MojitoLink 连接电脑` 在
PnP 卡死时也会卡住，可靠恢复只有重启 Windows；复现前必读 §8。** 在 acpi190 固件 + Windows 11 Pro 26200
ARM64 上，`MojitoLink` 服务把 DWC3 切到 USB function 模式，Windows 以
`1209:8752`（`Generic mojito Windows link`）枚举为一个 vendor-specific
批量接口；宿主机 Linux 通过 `mojitolink.py` 获得 **SYSTEM 权限远程 shell**
与 **分块文件读写**。不需要扩展坞、不需要人工在 Windows 上点管理员命令，
也不需要在调试时反复进 9008/EDL。

相关阶段记录见
[`../../uefi/stages/woa-acpi187-190-usb-link.md`](../../uefi/stages/woa-acpi187-190-usb-link.md)，
维护 helper 见 [`../ufs-winpe/README.md`](../ufs-winpe/README.md)。

## 1. 由谁组成

| 组件 | 位置 | 说明 |
|---|---|---|
| DSDT URS/UFN 节点 | `repro/uefi/mojitoProductPkg/AcpiTables/Dsdt.asl` | `UUPC` + `URS0`（`QCOM0C8B`，`PNP0CA1`/`QCOMFFE1`）+ `USB0`/`UFN0` 子设备；Windows `urssynopsys`/`ufxsynopsys` 绑定 |
| UEFI 交接 | `repro/uefi/patches/woa-usb-ufn-handoff.patch` | ProductCore `PrepareBoot` Windows/UEFN 分支保留 UEFI DWC3 device 状态到 EBS；EBS 先 halt/fence DWC3，再把 USB0 SMMU CB 切成 S1-off identity |
| SimpleInit 运行钩子 | `repro/uefi/patches/woa-simpleinit-prepare-boot.patch` | `PianoProductRuntime` rev5 增加 `PrepareBoot`；SimpleInit 在 `LoadImage` 任何 OS EFI 前调用 `PianoProductPrepareBoot(dp)` |
| Windows 服务 | `src/mojito_link.c` | 原生 ARM64 Win32 服务（`mainCRTStartup` 入口，无 CRT）；注册 USBFN 配置、按 `mojito_ucsi` 状态动态切换 `RoleSwitchMode` 1/2、打开 `GenericUsbFn` 接口并处理 RPC |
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

服务循环（0.3.x 动态角色版）：

1. 重写 USBFN 配置；读取 `Services\mojito_ucsi\Parameters` 的 `Valid` /
   `Connected` / `PowerDirection`：
   - `Valid=0`（首次查询前）按 function（role 2）处理，避免启动瞬间误切；
   - `Connected=0` → 准备 host；`Connected=1` 时以 **`PowerDirection`**
     为主信号：0=consumer/sink（PC/充电器）→ function(2)，1=provider/source
     （OTG 鼠标/手机）→ host(1)。PC PD 连接在该 ADSP 上会报
     `PartnerType=2`，不能作为主判据；`PartnerType` 仅缺 `PowerDirection`
     时兜底；
   - **host 模式跨外设保持**：外设拔掉（`Connected=0`）不退出 host，可无限
     次换手机/鼠标/键盘；只有 host 下连续 12 次 1 秒轮询都是
     `Connected=1, PowerDirection=0`（PC 特征）才切回 function。外设插入
     头 6–8 秒会出现同样的假 consumer 状态，必须用 12 秒去抖滤掉；
   - 切 host 时写 `RoleSwitchMode=1` + `RegFlushKey` 后 `pnputil
     /restart-device "ACPI\QCOM0C8B\0"`；成功后立刻把
     `RoleSwitchMode=2` 写回并 flush（作为 next-boot 值，不再重启 URS），
     服务停止时也写 2，避免崩溃/重启后残留 host 角色；
2. host 模式下不尝试打开 GenericUsbFn，只轮询 UCSI 参数；PC 再次接入满足
   12 秒条件后自动切回 function 并重新枚举 `1209:8752`；
3. 通过 `CM_Get_Device_Interface_ListW` 找
   `{6D1E0B9A-4C2F-4B8E-9A8A-5E2F1C3D7A01}`，打开后
   `IOCTL_CLASS_INFO_EX(0x22C03A)` 取管道、`IOCTL_ACTIVATE(0x22C02C)` 激活；
4. 用 overlapped `TRANSFER_OUT(0x22C016)` / `TRANSFER_IN_ZLP(0x22C011)`
   收发帧；日志写到 `C:\Windows\Temp\mojito_link.log`，每行带 `[GetTickCount]`
   时间戳，状态变化记录 `state r=<role> w=<want> c=<conn> d=<dir> t=<ptype>
   x=<raw>`；
   `IOCTL_TRANSFER_OUT` 返回 `ERROR_BUSY(170)`/`ERROR_OPERATION_ABORTED(995)`
   时视为主机尚未 `SET_CONFIGURATION`，保持接口句柄打开并每 250 ms 重试
   （旧版 50 次≈5 秒后退出的逻辑会形成反复重枚举死循环，导致 link 起不来）；
5. 接口暂不可用时最多重试 20 次 URS 重启（每次 5 秒），之后进入 5 秒
   `interface retry cooldown` 并清零计数继续重试，不再永久放弃；服务停止由
   `SERVICE_CONTROL_STOP` 置位退出；
6. **手动重新连接开关**（不改变上述动态角色设计）：桌面/开始菜单快捷方式
   `MojitoLink 连接电脑` 写入 `C:\ProgramData\MojitoLink\force_function.flag`。
   服务在 `WorkerLoop` 或 `LinkLoop` 看到该文件后删除它，记录
   `manual force function` / `manual restart URS done`，强制
   `RoleSwitchMode=2`、清零 `g_pc_seen/pcCount/restarts` 并重启 URS；随后
   30 秒内保持 function 模式，等 UCSI 状态刷新和主机枚举，之后恢复正常
   自动 host/function 逻辑。快捷方式由
   `repro/woa/cleanroom-26300/src/install_manual_switch.ps1` 安装（也由
   `configure_cleanroom.ps1` 自动调用）。

Registry 注意点：`USBFN\Default` 与 `Configurations\Default` 必须存在，
`Interfaces\GenericUsbFn` 不要写 `InterfaceNumber`；类驱动必须发
`ACTIVATE_USB_BUS`，否则 UFX 不会 Run。

## 3. 链路协议

宿主 -> Windows 帧：`[LE32 len][op u8 + payload]`（`len = len(op+payload)`），
Windows 回复：`[LE32 len][LE32 status + data]`。

| op | 名称 | 请求 payload | 回复 data | 说明 |
|---|---|---|---|---|
| 1 | ping | 无 | `"mojito-link\n"`（status=0） | 健康检查 |
| 2 | exec | UTF-8 命令（无 NUL） | `u32 status + u32 exit_code + output` | `cmd.exe /c <cmd>`，SYSTEM 身份，120 s 超时，输出上限约 60 KB |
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
- 当前实机二进制 `mojito_link.exe` 29,184 B，sha256
  `7c321682881b1fba3e3f73216e65c543dfb730875363085ea5abfa9a862a7fc8`
  （源码重建 PE 时间戳/路径可能不同，不要求逐字节一致）。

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
$PY repro/woa/link/src/mojitolink.py ping
$PY repro/woa/link/src/mojitolink.py exec 'whoami'
$PY repro/woa/link/src/mojitolink.py exec 'sc query MojitoLink'
$PY repro/woa/link/src/mojitolink.py read 'C:\Windows\Temp\mojito_link.log' /tmp/link.log
$PY repro/woa/link/src/mojitolink.py write /tmp/mojito_link.exe 'C:\Windows\System32\mojito_link_new.exe'
```

客户端初始化只在设备没有活动配置时调用 `set_configuration`，避免每次
进程启动重置接口；读端按 64 KiB 读入缓冲区再按协议长度切片，避免短读
触发 `Overflow`。`read`/`write` 的参数顺序分别是
`read <winpath> <localpath>`、`write <localpath> <winpath>`。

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
> - `pnputil /restart-device` 在 host/function 切换或长时间运行后偶发卡死
>   60 秒并持续超时；日志表现为连续的 `restart URS timeout` / `restart URS
>   ms=600xx`。服务已有 30 秒 function 宽限、手动 `force_function.flag` 与
>   接口重试冷却，但 PnP 栈一旦卡死，手动快捷方式本身也会卡在同一调用上；
>   **可靠恢复是重启 Windows**。复现机上不要用自动重启看门狗或反复
>   disable/remove 测试 URS。

- 主机看不到 `1209:8752`：先点击桌面 `MojitoLink 连接电脑` 快捷方式，它会
  写 `force_function.flag` 强制 function 模式并重启 URS（仅在 PnP 未卡死时
  有效）；再看 `C:\Windows\Temp\mojito_link.log`（旧日志经
  `DumpLinkState` 复制到 ESP `\mjtlog\link_prev.log`）。若反复
  `activated -> rx err=170`，是 acpi189 早期 UEFI 停止 DWC3 device service
  导致寄存器被恢复；换 acpi190（保留 DWC3 状态到 EBS）。
- 服务不启动：确认 `ImagePath` 是 `C:\Windows\System32\mojito_link.exe`；
  检查 `sc query MojitoLink`、`setupapi.dev.log` 中 `ACPI\QCOM0C8B\0` 是否
  绑定 `urssynopsys.inf` + `qcursext.inf`。
- 角色仍为 host：确认 `Services\mojito_ucsi\Parameters\Valid/Connected/
  PowerDirection` 已由 `mojito_ucsi` 0.3.1.0+ 发布（`Valid=1, Connected=1,
  PowerDirection=0` 应写 `RoleSwitchMode=2`；`mojito_ucsi` 必须运行），并确认
  `MojitoLink` 服务已重启；用 `../usbc/scripts/usb_role_status.ps1` 查看
  UCSI/URS/xHCI 状态。
- USB host 外设不枚举：先确认 `RoleSwitchMode=1`、`ACPI\QCOM0C8B\0` 已重启
  且 xHCI 子设备/`USBXHCI` 出现；若仍无 VBUS/设备，检查 ADSP pmic_glink
  UCSI 的 `PowerDirection` 与 USB-C 线缆/供电（host 需端口供电）。外设插入
  后 UCSI 要 6–8 秒才从 consumer 过渡到 provider/source，属正常现象。
- 设备枚举 `1209:8752` 但主机报 `Configuration not set`：先在主机查是否
  有残留 `mojitolink.py` 进程占用接口；服务日志若反复
  `activated -> rx err=170 -> link loop exit`，是旧版 5 秒重枚举循环，
  升级到 `4e7ac09f…` 版服务后应保持接口不关闭。
- 主机 `Overflow (errno 75)`：请求长度小于设备回复；客户端应使用 64 KiB
  缓冲读取再切帧。
- 主机第一次命令后超时：不要在每次 `open_dev` 强制 `set_configuration()`。
- 设备节点权限：检查 udev 规则 `MODE="0666"`（不要写成 `MODE=="0666"`）
  并重载规则。

## 9. 指纹

| 产物 | sha256 |
|---|---|
| `mojito_link.c`（源码快照，含手动开关/重试冷却） | `c25ae63d8ac2e6c1accd9bf9d50ab688fc3f714ceb297ad294d5b3ff38eae3fa` |
| `mojitolink.py` | `54a0ecce2d7c716ef5c4e37a2a2d304bab147e0b1d0e15baecc93961fc4e6825` |
| `build.sh` | `0f0dd66df056c8d9bbc4df0aea512b2574c30fec3e2bf5b210711b08f4f0e998` |
| 实测 `mojito_link.exe`（28,160 B，动态角色版） | `4e7ac09fea08f7c03df958dbb0f4519ecb2e65ee966b551e190f34998adaf57d` |
| 手动开关版 `mojito_link.exe`（29,184 B；已实机验证） | `7c321682881b1fba3e3f73216e65c543dfb730875363085ea5abfa9a862a7fc8` |