# Mojito 背光驱动（KTZ8869A/B → `\Device\ErhaiBacklight`）

**状态：2026-12-17 上午实机验证（Windows 11 Pro 26200）；2026-12-22
官方 26300 cleanroom（acpi220，现网 acpi221）上 `mojito_bl` Running/System，
`Stage=259`、`PrimaryOk=1`/`SecondaryOk=1`、错误计数 0；2026-12-30 修复
主/副 KTZ8869 因 i2c11 与 `mojito_pen` 并发访问导致的亮度不一致（屏幕上方暗
下方亮渐变）：`mojito_bl` 与 `mojito_pen` 共享命名信号量
`\BaseNamedObjects\MojitoI2c11`，且 `mojito_bl` 改为首次 `BusLock` 时懒创建/
重试（system 启动阶段命名对象目录可能尚未建立），并新增 PASSIVE 级重试线程
与 `SemValid`/`SemAttempts`/`SemTimeouts` 状态；`mojito_pen` 改为带
`OBJ_OPENIF` 打开已存在信号量并暴露 `SemValid`/`SemTimeouts`。设备已运行新构建，
重启后用户确认背光正常；修复 pen 信号量打开后，原生 120↔144 切换期间
`SecondaryErrors`/`I2cErrors` 均不再增长（人工占锁测试可确认双方互斥：
`ErhaiBacklight` GET 阻塞 2 s、`mojito_pen` 轮询暂停且 `SemTimeouts` 增加）。**
Windows 11 Pro 26200 ARM64 在
acpi208（UEFI PAS/PIL ZAP + 动态 `GPU0`）+ `qcom_gpu.sys` 下，亮度滑块/WMI 可控制本机双 KTZ8869 背光：

- 驱动服务 `mojito_bl`（System 启动）加载成功，`PrimaryOk=1`、
  `SecondaryOk=1`、错误计数 0；
- Windows `WmiMonitorBrightness` 读取 75%，调用 `WmiSetBrightness(30)` 后
  `Status\Code=702 / Raw=351`，恢复 75% 后 `Code=2567 / Raw=1283`；
- 重启 Windows 后服务自动加载、GPU 与亮度状态保持（75%）。

> 未验证/边界：未做整机电流/亮度曲线标定，未验证息屏/挂起后的背光恢复；
> 本驱动仅提供 `qcom_gpu.sys` 亮度接口所需的原始背光控制，不负责面板
> 初始化/显示时序（面板由 UEFI + `qcom_gpu` 显示路径保持）。

## 1. 硬件与接口

mojito 背光为两颗 Kinetic KTZ8869（不是 Erhai 的双 KTZ8868）：

| 芯片 | Linux I2C 总线 | 引脚（SM8750 TLMM） | 7-bit 地址 |
|---|---|---|---:|
| KTZ8869A（主） | `i2c10` @ `0x00888000` | SDA GPIO8 / SCL GPIO9（func qup2_se2） | `0x11` |
| KTZ8869B（副） | `i2c11` @ `0x0088c000` | SDA GPIO12 / SCL GPIO13（func qup2_se3） | `0x11` |

- 本驱动直接以 TLMM GPIO bit-bang（TLMM 寄存器基址 `0x0F100000`，
  GPIO `n` CTL 在 `+n*0x1000`、IO 在 `+4`），5 µs 位延时，100 kHz 级；
  不写 PMIC、不配置 QUP/时钟/电源，不依赖 UEFI I2C 驱动。
- 上电默认序列来自 mojito stock DTS（`sm8750-lenovo-y900-acm.dts`
  的 `ktz,init-sequence`，两芯片相同）：

  ```
  0c 28  0d 1e  0e 1f  09 99  02 d2  15 f5  03 ed  14 aa
  11 77  08 77  04 0c  05 65  01 01
  ```

- KTZ8869 亮度为 12-bit（0..4095）：`REG 0x04 = code & 0xF`、
  `REG 0x05 = (code >> 4) & 0xFF`、`REG 0x01 = code ? 1 : 0`（全局使能）。
- 设备名/符号链接与 Erhai `erhai_bl.sys` 一致：
  `\Device\ErhaiBacklight` + `\DosDevices\ErhaiBacklight`，使未修改的
  `qcom_gpu.sys` 亮度接口（`DXGK_BRIGHTNESS_INTERFACE`）可以直接调用；
  qcom_gpu 发送的 IOCTL 与 erhai_bl 兼容：
  - `0x222004`（`IOCTL_ERHAI_BL_SET`）：输入 `ULONG` 百分比 0..100；
  - `0x222008`（`IOCTL_ERHAI_BL_GET`）：输出 `ULONG` 当前 raw（0..2047）；
  - `0x22200C`（`IOCTL_ERHAI_BL_SET_RAW`）：输入 `ULONG` raw 0..2047；
    本驱动线性映射到 KTZ8869 的 0..4095 并同时写主/副两颗芯片。
  - IOCTL 定义：`CTL_CODE(0x22, 0x801/0x802/0x803, METHOD_BUFFERED, FILE_ANY_ACCESS)`。

## 2. 构建

```bash
SDK_PKG=/path/to/sdk/pkg \
CLANG_BIN=/path/to/clang-19/bin \
CERT=/path/to/mjt.crt KEY=/path/to/mjt.key \
OSSLSIGNCODE=osslsigncode \
  bash repro/woa/backlight/src/build.sh /path/to/YARP /tmp/bl_out
# 产物: /tmp/bl_out/mojito_bl.sys
```

- 参考构建参数与 `repro/woa/wcn/src/build.sh` 相同：clang-19 +
  lld-link + WDK Kernel 10.0.26100.0 ARM64；`/entry:DriverEntry`，
  `ntoskrnl.lib hal.lib bufferoverflowfastfailk.lib`；`osslsigncode`
  用本地测试证书签名（测试签名模式已开启）。
- 作者机源码/产物指纹：
  - 旧版（2026-12-30 前，无 i2c11 信号量/懒创建）：`mojito_bl.c`
    `71d53799…`、`mojito_bl.sys` 11,280 B `cf767cef…`；
  - 中间版（仅懒创建，未暴露诊断）：`mojito_bl.sys` 11,792 B `cd6623e1…`；
  - 当前版（2026-12-30，PASSIVE 信号量重试线程 + 诊断）：
    `mojito_bl.c` `1cd110adebc79b046ab798446957ed446ac3a556125f623d1207afba1a5a602d`；
    `build.sh` `2921decbb1ac23e2b4bbd824d4f50c01b0b10fe559ea92b91abccf62a4ffeb51`；
    `mojito_bl.sys` 12,304 B
    `82d9bffd5388e44ed6a6031d5419a3f022e26368eabbc0361b2decffaf353ac6`
    （重建时间戳/签名时间会改变 `.sys` 哈希，功能一致）。

## 3. 安装（测试签名环境）

无需 INF/catalog；按需求内核服务加载（作者机用 `MojitoLink` 的 SYSTEM
`exec` 完成）：

```bat
copy /Y C:\Windows\Temp\mojito_bl.sys C:\Windows\System32\drivers\mojito_bl.sys
sc create mojito_bl type= kernel start= system ^
  binPath= C:\Windows\System32\drivers\mojito_bl.sys ^
  DisplayName= "Mojito KTZ8869 Backlight"
sc start mojito_bl
```

- `start= system` 使驱动开机自动加载（先于显示/GPU 使用）；
  `sc stop mojito_bl` 可停止并卸载（恢复原 GPIO 配置）。
- 若 `qcom_gpu` 已经运行但未发现新设备，可在启动本驱动后重启 GPU 设备
  （`pnputil /restart-device "ACPI\HMRG0830\0"`）或重启 Windows。
- 检查：`sc query mojito_bl` 应为 `RUNNING`；
  `Get-ItemProperty HKLM:\SYSTEM\CurrentControlSet\Services\mojito_bl\Status`
  应有 `Stage=259`、`PrimaryOk=1`、`SecondaryOk=1`、`PrimaryErrors=0`、
  `SecondaryErrors=0`、`Code/Raw/LastReg/LastVal`，以及 `SemValid=1`、
  `SemAttempts`、`SemTimeouts`（与 `mojito_pen` 共享 `MojitoI2c11` 信号量；
  `SemTimeouts` 只应在人工占锁时增加）。

## 4. 验证亮度

```powershell
Get-CimInstance -Namespace root/wmi -ClassName WmiMonitorBrightness
$m = Get-CimInstance -Namespace root/wmi -ClassName WmiMonitorBrightnessMethods
Invoke-CimMethod -InputObject $m -MethodName WmiSetBrightness -Arguments @{ Timeout=0; Brightness=[byte]50 }
```

作者机实测（75% 默认）：

- `WmiMonitorBrightness.CurrentBrightness=75`；
- 设 30% → `Status.Code=702`、`Raw=351`；设 75% → `Code=2567`、`Raw=1283`；
  主/副芯片 ACK 均成功（`PrimaryOk=1`/`SecondaryOk=1`，错误计数 0）；
- 重启后 `mojito_bl` Running（System），WMI 亮度保持 75%。

## 5. 排错

- **`PrimaryOk=0` / `SecondaryOk=0` 或错误计数增长**：
  - 确认运行的是 acpi208+ 固件（ZAP 认证成功、`GPU0` 已出现）且机型为 mojito（非 Erhai）；
  - 检查 TLMM 页映射 `0xF100000/0x10000` 是否可访问（Windows 内核应允许）；
  - GPIO8/9（i2c10）与 GPIO12/13（i2c11）是否被其他驱动占用；
  - I2C 从机 ACK 失败时检查初始化序列/电源；`LastReg/LastVal` 指示最后访问。
- **WMI 没有亮度类/方法**：确认 `qcom_gpu` 已加载（见 `repro/woa/gpu/README.md`），
  且 `mojito_bl` 已启动；必要时重启 `ACPI\HMRG0830\0` 设备或重启 Windows。
- **亮度不动/屏幕黑**：先用 `WmiSetBrightness` 设 75% 恢复；若仍无反应，
  `sc stop mojito_bl` 卸载会恢复原 GPIO 配置，不会改 PMIC/显示供电。
- 本驱动不写 `0x08` 以外的面板供电/DPU 寄存器；屏幕显示问题请看 GPU/UEFI
  阶段（`repro/uefi/stages/woa-acpi208-gpu-zap.md`、`woa-acpi202-gpu-display.md`）。

## 6. 许可与来源

`repro/woa/backlight/src/mojito_bl.c` 为本项目编写的 GPL-2.0 驱动；
KTZ8869 寄存器/初始化序列与引脚映射来自本机 Linux DTS 与主线
`drivers/video/backlight/ktz8866.c`；IOCTL 兼容性根据 Erhai 参考驱动
`erhai_bl.sys` 的接口事实实现（未包含/复制其二进制）。Erhai 参考包
许可证/来源见 `THIRD_PARTY.md`。

> **2026-12-30**：`mojito_bl` 源码已与 `mojito_pen` 共用命名信号量
> `\BaseNamedObjects\MojitoI2c11` 串行化 i2c11 访问；由于 `mojito_bl` 为
> system 启动，`\BaseNamedObjects` 在 DriverEntry 时可能尚未建立，信号量创建
> 已改为首次 `BusLock` 时懒创建，并在 DriverEntry 启动 PASSIVE 重试线程
> （状态 `SemValid/SemAttempts/SemTimeouts`）。`mojito_pen` 原先直接
> `ZwCreateSemaphore` 打开已存在对象失败会退化成 NULL（未加锁轮询 i2c11），
> 现已改用 `OBJ_OPENIF` 并暴露 `SemValid/SemTimeouts`，设备实测
> `SemValid=1`、原生 120↔144 切换期间两侧错误计数不再增长；背面渐变消失。
