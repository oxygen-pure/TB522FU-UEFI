# Windows USB 设备模式 PC 直连（MojitoLink，acpi187–acpi190）

**状态：2026-12-16 深夜实机验证（Windows 11 Pro 26200）；2026-12-22
官方 26300 cleanroom 上仍然正常（`1209:8752` 枚举、`ping`/SYSTEM exec
可用），当前固件 acpi221（2026-12-24 复核）。** 在 acpi190 固件 + Windows 11 Pro 26200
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
| Windows 服务 | `src/mojito_link.c` | 原生 ARM64 Win32 服务（`mainCRTStartup` 入口，无 CRT）；注册 USBFN 配置、设 `RoleSwitchMode=2`、重启 URS、打开 `GenericUsbFn` 接口并处理 RPC |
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

服务循环：

1. 重写 USBFN 配置，设 `RoleSwitchMode=2`；
2. 无条件执行一次 `pnputil.exe /restart-device "ACPI\QCOM0C8B\0"` 并等 3 秒；
3. 通过 `CM_Get_Device_Interface_ListW` 找
   `{6D1E0B9A-4C2F-4B8E-9A8A-5E2F1C3D7A01}`，打开后
   `IOCTL_CLASS_INFO_EX(0x22C03A)` 取管道、`IOCTL_ACTIVATE(0x22C02C)` 激活；
4. 用 overlapped `TRANSFER_OUT(0x22C016)` / `TRANSFER_IN_ZLP(0x22C011)`
   收发帧；日志写到 `C:\Windows\Temp\mojito_link.log`。
5. 接口暂不可用时最多重试 20 次 URS 重启（每次 5 秒）；服务停止由
   `SERVICE_CONTROL_STOP` 置位退出。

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
- 作者机实测二进制 `mojito_link.exe` 20,480 B，sha256
  `576fadbdf3911347d0dc873a7b307b1ce4800224daf48234d672fe92d1fb41bf`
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

## 8. 排错

- 主机看不到 `1209:8752`：看 `C:\Windows\Temp\mojito_link.log`（旧日志
  经 `DumpLinkState` 复制到 ESP `\mjtlog\link_prev.log`）。若反复
  `activated -> rx err=170`，是 acpi189 早期 UEFI 停止 DWC3 device
  service 导致寄存器被恢复；换 acpi190（保留 DWC3 状态到 EBS）。
- 服务不启动：确认 `ImagePath` 是 `C:\Windows\System32\mojito_link.exe`；
  检查 `sc query MojitoLink`、`setupapi.dev.log` 中 `ACPI\QCOM0C8B\0` 是否
  绑定 `urssynopsys.inf` + `qcursext.inf`。
- 角色仍为 host：确认 `RoleSwitchMode=2` 已写且设备/URS 已重启。
- 主机 `Overflow (errno 75)`：请求长度小于设备回复；客户端应使用 64 KiB
  缓冲读取再切帧。
- 主机第一次命令后超时：不要在每次 `open_dev` 强制 `set_configuration()`。
- 设备节点权限：检查 udev 规则 `MODE="0666"`（不要写成 `MODE=="0666"`）
  并重载规则。

## 9. 指纹

| 产物 | sha256 |
|---|---|
| `mojito_link.c`（源码快照） | `3c7119c2e732ca2f2059c47c16001c16e7ddfcf87621f0a39edac5d84349e078` |
| `mojitolink.py` | `54a0ecce2d7c716ef5c4e37a2a2d304bab147e0b1d0e15baecc93961fc4e6825` |
| `build.sh` | `0f0dd66df056c8d9bbc4df0aea512b2574c30fec3e2bf5b210711b08f4f0e998` |
| 实测 `mojito_link.exe`（20,480 B） | `576fadbdf3911347d0dc873a7b307b1ce4800224daf48234d672fe92d1fb41bf` |