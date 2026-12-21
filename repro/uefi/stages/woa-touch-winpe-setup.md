# WOA 阶段存档：WinPE Setup 触屏（2026-12-15）

> 阶段索引与当前状态见 [README](README.md) 与 [docs/status.md](../../../docs/status.md)。

状态：**WinPE Setup 语言界面触屏可点击**（驱动 + 固件重下载 + IOCTL +
用户态 SendInput relay）。与 acpi175 的 WinPE Setup 里程碑衔接：
acpi175 把 WinPE 启动到语言选择界面，本阶段让该界面可以触控操作。

- 实机确认：`esp_touch_fwdl.img`
  （sha256 `2f66be8eecddb836ba68e42d523d920f53f431b36061e01fad7281a4f790c6a0`）
  进入 Setup 后触屏可点击；其上还带 20 秒自测框 + 10 秒结果框（诊断版 helper）。
- 干净版：`esp_touch_setup.img`
  （sha256 `532bef4a146c04bf2f549bc8705ba37f1a7fb9e38278e835d49092d48c9137c6`）
  去掉诊断框与窗口动画，同一驱动/relay，已构建并刷入。
- 完整源码、构建/签名/组装/刷写脚本与指纹档案：
  [`repro/woa/touch-winpe/`](../../woa/touch-winpe/README.md)

## 做了什么

1. **驱动 `mojito_touch.c`（WDM，ARM64）**
   - 原生 `IoCreateDevice` 控制设备 `\Device\MojitoTouch` + `\DosDevices\MojitoTouch`
   - 映射 TLMM（GPIO48/49/50/51 = MISO/MOSI/CLK/CS，GPIO161 reset，
     GPIO162 IRQ）与 framebuffer；位操作 SPI mode 0 读 EVENT_BUF 0x130900
   - 上电/启动时拉 GPIO161 复位脉冲，移植 UEFI `MojitoTouchProbe.c` 的
     `PianoNvtParseImage` / `DownloadAttempt` / `Phase3Recover`：
     写入 253,952 B mojito 触摸固件（ILM/DLM bank、HW CRC、BootRdy），
     检查 reset state 0xA0..0xAF；运行中检测到连续 `0xFD/0xFE` WDT 帧
     (>10) 自动重下载
   - 解析 16-bit 大端坐标（十分之一像素），映射 `X=rawY`、`Y=2559-rawX`
   - 通过 `IOCTL_MOJITO_GET_TOUCH` 返回最新触点；状态写注册表
     `HKLM\SYSTEM\CurrentControlSet\Services\mojito_touch\Status`
2. **用户态 helper `mjt_init.exe`**
   - 由 `SYSTEM\Setup\CmdLine` 代替 `X:\sources\setup.exe` 启动
     （**WinPE Setup 不读 `winpeshl.ini`**）
   - 把内嵌自签测试证书加入 LocalMachine `ROOT`/`TrustedPublisher`/`TestSignRoot`，
     启动 demand-start 服务 `mojito_touch`，然后拉起真正的 `X:\sources\setup.exe`
   - 后台线程轮询 IOCTL，维护单指按下/抬起并 `SendInput` 注入鼠标移动/点击
3. **SYSTEM hive / BCD / WIM / ESP 补丁**
   - SYSTEM hive 添加服务并把 `Setup\CmdLine` 指向
     `X:\Windows\System32\mjt_init.exe`
   - BCD 给两个 Setup 启动对象开 testsigning/nointegritychecks 并关闭 hypervisor
   - `boot.wim` index 2 替换 SYSTEM、加入签名驱动与 helper
   - ESP 镜像中原地扩展链替换 `/sources/boot.wim` 与 `/EFI/Microsoft/Boot/bcd`

## 关键调试结论（都踩过的坑）

- **固件格式字节偏移**：Linux `nvt_get_fw_info()` 的 `buf[0]` 是命令 `0x78`，
  `buf[13]` 对应寄存器偏移 12；本机固件在偏移 12 为 `0xF1`（16-bit 模式），
  偏移 13 是 `fw_type=0x01`。差异导致按 12-bit 解 16-bit 坐标产生随机点击。
- **固件 WDT**：Windows PE 跑起来后触摸 IC 会进入 `0xFD/0xFE` WDT 态
  （不是显示刷新问题；tickle framebuffer 无效）。移植 UEFI 固件下载/重载后
  稳定：诊断版实测 `Frames=1144 Ok=1133 Bad=11 TF=180`，`FwDl=0 att=1 rst=0xA1`。
- **VHF 不可用在 WinPE 非 PnP 设备**：`vhfkm.lib` 的 `VhfCreate` 调
  `IoGetLowerDeviceObject(DeviceObject)` 返回 NULL（无 `vhf.sys` lower
  filter），返回 `0xC000000D`。正式 PnP/VHF 或 HID minidriver 留待后续。
- **SendInput 可用**：`SetCursorPos`/`SendInput` 均返回 1 且
  `GetCursorPos` 跟随坐标变化；在 Setup session 0 交互桌面可点击窗口。
- **诊断版自测框没有在触摸时关闭，但随后 Setup 界面触屏可点击**：
  - 早期把 helper 挂到 `winpeshl.ini` 完全不会运行（Setup 由 `Setup\CmdLine` 直达）
  - 诊断版 helper 带 20 秒自测框和 1px 窗口动画；同一驱动/relay 在随后进入
    Setup 后确认触屏可点击。干净版去掉了自测框与动画；自测框未关闭的确切
    原因未单独复现（移动窗口/焦点/首次点击激活等皆有可能），不影响 Setup
    触屏结论。
- **坐标校验样本**：`rawA=0A 2E 0C 50 82 02` → id=1, act=2,
  rawX=0x2E0C/10=1178, rawY=0x5082/10=2061 → 映射 `(2061,1381)`。

## 指纹

| 产物 | sha256 |
|---|---|
| 里程碑触摸 ESP `esp_touch_fwdl.img` | `2f66be8eecddb836ba68e42d523d920f53f431b36061e01fad7281a4f790c6a0` |
| 干净版触摸 ESP `esp_touch_setup.img` | `532bef4a146c04bf2f549bc8705ba37f1a7fb9e38278e835d49092d48c9137c6` |
| 签名驱动 `mojito_touch.sys` | `161769a6882f891af96245341256597d35ab81a18b7c623774a3950dc87cd451` |
| 干净 helper `mjt_init.exe` | `09a556aef63e3cbc741465076c99db9ad84a767df3646685f2c6b981f2629364` |
| 固件（不随仓库分发）`novatek_ts_38_new_fw.bin` | `56b3b2c312ba57336c88070814fa28ff0f4cf5512e097bc24b6472d3e6382e92` |
| 补丁后 BCD | `4f182470d54127c4e14eb9dec96386f69b6ebcb8b3e098f714c667f8182c4f78` |

（`esp_touch_fwdl.img` 内的 helper 是带自测框的诊断版
`62dd19e2df5b3658c486877670d4aadde97e088d423bcbcaa492d5f536c883be`。
重建哈希会因 PE 时间戳/签名时间/hivex 布局略有不同，详见
`repro/woa/touch-winpe/README.md`。）

## 从零复现

见 [`repro/woa/touch-winpe/README.md`](../../woa/touch-winpe/README.md)：
- 准备 WDK/SDK：`src/setup_sdk.sh`
- 用自己的设备固件生成 `mojito_touch_fw.c`：`make_fw.py`
- 自签证书并构建/签名：`src/gen_cert.sh` + `src/build.sh`
- 用基线 WinPE ESP/WIM/BCD 组装 ESP：`src/make_winpe_touch_esp.sh`
- EDL 刷写 `sunuefi_esp --lun=0` 并回读校验后复位

## 遗留

- 当前只是 WinPE 安装器的输入桥（单指鼠标注入），不是完整多指 HID 驱动；
  正式 Windows 侧可用 HID minidriver 或 KMDF+VHF+PnP INF。
- 本阶段当时键盘、系统安装、正式驱动适配尚未进行；后续 2026-12-16 已通过
  `repro/woa/ufs-winpe/` 离线安装 Windows 11 Pro 26200 到 UFS 分区并启动到
  Windows 11 登录界面（已安装 Windows 内仍缺正式触摸 HID/键盘/USB 驱动），
  详见 [`woa-windows-offline-install.md`](woa-windows-offline-install.md) 与
  `repro/woa/ufs-winpe/README.md`。