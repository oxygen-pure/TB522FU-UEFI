# WinPE Setup 触屏（2026-12-15 里程碑，历史阶段）

> **已安装 Windows 使用新的 KMDF + VHF HID 驱动**（2026-12-16 晚，acpi182 +
> ufs28）：见 [`../touch-hid/README.md`](../touch-hid/README.md) 与阶段文档
> [`../../uefi/stages/woa-acpi182-touch-hid.md`](../../uefi/stages/woa-acpi182-touch-hid.md)。
> 本目录保留 WinPE 安装阶段的 WDM 驱动 + `SendInput` relay 作为历史复现档案；
> ufs28 WIM 仍把旧驱动放在 `/Windows/System32/drivers/mojito_touch.sys` 供
> WinPE 内触屏使用，新驱动放在其下的 `mojito_touch/` 子目录。

Windows Setup 语言选择界面现在可以用触屏点击操作。这是 WOA 线第一个
**WinPE 输入驱动里程碑**：驱动在 Windows PE 中重新下载并保持 NT36536E
触摸固件运行，读取 EVENT_BUF 0x130900 的 16-bit 10-finger 协议帧，通过
IOCTL 交给用户态 `mjt_init.exe`，再用 `SendInput` 注入鼠标移动/点击。

完整进度与调试过程见 [`docs/WOA-进展.md`](../../../docs/WOA-进展.md) 以及
[`repro/uefi/stages/woa-touch-winpe-setup.md`](../../uefi/stages/woa-touch-winpe-setup.md)。

## 已验证结果

- 2026-12-15 实机：`esp_touch_fwdl.img`（sha256 `2f66be8e…`，见下表）
  经 acpi175 合体 BOOT → WinPE → Setup 语言界面，**触屏点击可操作**。
- 驱动启动后：
  - GPIO161 复位 + 下载 253,952 B mojito 触摸固件（UEFI `MojitoTouchProbe`
    算法移植），`FwDl=0 / att=1 / rst=0xA1`
  - 偶发固件 WDT（连续 `0xFD/0xFE` 帧）自动检测并重下载，之后稳定
    （诊断版实测 `Frames=1144 Ok=1133 Bad=11 TF=180`）
  - `IOCTL_MOJITO_GET_TOUCH` 返回触点；用户态 relay 在 Setup 语言界面
    实测可点击下拉框/按钮
- 注意：`fwdl` 镜像是带 20+10 秒诊断对话框的里程碑版；`esp_touch_setup.img`
  是去掉对话框和窗口动画的干净版（同一驱动与 relay，已构建并刷入；后续
  已被 ufs22–ufs27 的 ESP 镜像继承/取代，后者实机安装 Windows 11 到登录
  界面，见 `repro/woa/ufs-winpe/README.md`）。

## 验证过的产物指纹（2026-12-15 作者机）

| 产物 | 大小 | sha256 |
|---|---|---|
| 基线 WinPE ESP 镜像（设备原 ESP 读回） | 1,073,741,824 B | `3f57b58b53364ae016f1599dc9f9634c27e7b244a912020421add7500885b36f` |
| 基线 `boot.wim`（Tiny11 25H2 ARM64） | 615,574,057 B | `a32a79a72b61cf76183b4221c1d15a3d9b62a773f6daefe2858e1d1f3c0cd551` |
| 基线 `BCD`（16 KiB，未开 testsigning） | 16,384 B | `b90ef16b94c3dda7d76cc39840befaa9786887517445c3b6f47ebc806d0ab105` |
| 触摸固件 `novatek_ts_38_new_fw.bin`（不随仓库分发） | 253,952 B | `56b3b2c312ba57336c88070814fa28ff0f4cf5512e097bc24b6472d3e6382e92` |
| 签名驱动 `mojito_touch.sys` | 286,744 B | `161769a6882f891af96245341256597d35ab81a18b7c623774a3950dc87cd451` |
| 干净版 helper `mjt_init.exe` | 15,872 B | `09a556aef63e3cbc741465076c99db9ad84a767df3646685f2c6b981f2629364` |
| 诊断版 helper `mjt_init.exe`（fwdl 镜像内） | 22,016 B | `62dd19e2df5b3658c486877670d4aadde97e088d423bcbcaa492d5f536c883be` |
| 补丁后 SYSTEM hive | 4,718,592 B | `c5ca65109e10e26ed090830685cbe3e731b48cde03854f2bf208ffc7b187cb05` |
| 补丁后 BCD（20 KiB） | 20,480 B | `4f182470d54127c4e14eb9dec96386f69b6ebcb8b3e098f714c667f8182c4f78` |
| 里程碑 `boot_winpe_touch_fwdl.wim` | 633,666,049 B | `8f3760bd3f52a560d853abdb3b7a21ab491c0ce13ff1ad91caaca741d8f351f3` |
| 里程碑 `esp_touch_fwdl.img`（实机确认 Setup 可点击） | 1,073,741,824 B | `2f66be8eecddb836ba68e42d523d920f53f431b36061e01fad7281a4f790c6a0` |
| 干净版 `boot_winpe_touch_setup.wim` | 635,221,237 B | `775173b270e90832038af30fc3dadd3b1caa7dfa81e7dac837c09afa45b0f189` |
| 干净版 `esp_touch_setup.img` | 1,073,741,824 B | `532bef4a146c04bf2f549bc8705ba37f1a7fb9e38278e835d49092d48c9137c6` |

> **字节可复现边界**：PE 头有 link timestamp / checksum，Authenticode 签名带
> signingTime；libhivex 重写 hive 时的 cell 布局也取决于输入。用下面的脚本
> 从同样输入重建，功能一致，但 `mojito_touch.sys`、`mjt_init.exe`、
> `SYSTEM`、`BCD` 的 sha256 不会逐字节等于上表（作者机核验过：同源重建的
> 未签名驱动/helper 与上表产物只差 PE timestamp/checksum 4 字节；需在同一
> 路径、同一时间、同一 hive 镜像上才可能逐字节一致）。上表是**实机验证的
> 指纹档案**，脚本是**可重复构建步骤**。

## 硬件与协议要点

- 触摸 IC：Novatek NT36536E，SPI 引脚 TLMM GPIO48/49/50/51（MISO/MOSI/CLK/CS），
  复位 GPIO161，IRQ GPIO162；TLMM 基址 `0xF100000`，`CFG=+0x00`、
  `IN_OUT=+0x04`（bit0 输入/bit1 输出）、`INTR_CFG=+0x08`。
- 驱动用 GPIO 位操作 SPI mode 0；上电/恢复时先拉高 GPIO161 复位 10 ms、
  拉低保持 60 ms，再按 `MojitoTouchProbe.c` 的算法写入 ILM/DLM、CRC、
  BootRdy 并轮询 reset state 0xA0..0xAF。
- 帧：`EVENT_BUF=0x130900`，读 122 字节，数据从 `rx[2]` 起（`point[1..]`）；
  校验 `sum(point[1..64]) + point[65] == 0`。
- **FWINFO 偏移坑**：Linux `nvt_get_fw_info()` 的 `buf[0]` 是命令字节
  `0x78`，所以它的 `buf[13]` 对应寄存器偏移 **12**；固件在此为 `0xF1`
  （16-bit 大端、十分之一像素坐标），偏移 13 是 `fw_type=0x01`。驱动实际
  用 `info[12]`（并保存 `info[13]` 作诊断）。
- 坐标映射：`rawX=(p1<<8)|p2`, `rawY=(p3<<8)|p4`，`rawX/=10`, `rawY/=10`，
  屏幕 `X=rawY`、`Y=2559-rawX`。
- **固件 WDT**：Windows 启动后触摸 IC 会进入 WDT（帧前 6 字节全 `0xFD` 或
  `0xFE`）。从 UEFI `MojitoTouchProbe.c` 移植了 `PulseReset + DownloadFirmware`
  到驱动；启动时重下载一次，运行中检测到 >10 帧 `0xFD/0xFE` 自动恢复。
- **VHF 失败原因**：WinPE 里我们直接 `IoCreateDevice` 的 WDM 设备没有
  `vhf.sys` lower filter，`vhfkm.lib` 的 `VhfCreate` 调
  `IoGetLowerDeviceObject` 返回 NULL，最终 `0xC000000D`。VHF/HID 正式驱动
  需要 PnP 设备栈 + INF `LowerFilters=vhf`；当前 WinPE 阶段用用户态
  relay 绕过，后续正式系统驱动可参考 `haotiantouch`（HID minidriver）或
  `nx789j-woa/Project-WyUEFI`（KMDF+VHF）源码。

## 从零复现

### 0. 前置

- 已按 [`repro/uefi/stages/woa-acpi175-winpe-setup.md`](../../uefi/stages/woa-acpi175-winpe-setup.md)
  得到能启动到 Windows Setup 的 acpi175 固件（`boot_a` 合体镜像）。
- 一个可用的 WinPE ESP 1 GiB 镜像（FAT32 4K 扇区）及其中基线文件：
  - `/sources/boot.wim`（`a32a79a7…`）
  - `/EFI/Microsoft/Boot/bcd`（原始 16 KiB 或已调 20 KiB 都可）
  设备原 ESP 读回可用 `tools/edl.sh r sunuefi_esp <abs-path> --lun=0`
  （必须用绝对路径；先确认分区名）。
- 从自己的设备提取触摸固件到 `private/touch/novatek_ts_38_new_fw.bin`：
  `adb pull /vendor/firmware/novatek_ts_38_new_fw.bin`，或从 9008 包
  `super_7.img` 用 `debugfs` 取；sha256 必须是
  `56b3b2c3…`。**仓库不包含这个厂商二进制。**
- 说明：下文 `tools/edl.sh` 是作者工作区的 EDL 封装（bkerler/edl + 本机
  programmer），不在本仓库内；请用你自己的 EDL 流程等价替换（分区名/LUN 用法
  不变）。
- 主机工具（Ubuntu 24.04 验证）：
  ```bash
  sudo apt install -y clang-19 lld-19 unzip curl openssl wimtools libhivex0 osslsigncode python3
  ```
  clang/lld 也可直接用项目 `twrp/prebuilts/clang/host/linux-x86/clang-r530567/bin`
  （`CLANG_BIN` 指过去）。`osslsigncode` 若系统没有，可解包 Ubuntu deb 到
  任意目录并用 `OSSLSIGNCODE=/abs/path/osslsigncode` 指定。
- 准备 WDK/SDK 头文件与 lib：
  ```bash
  export WORKSPACE=/path/to/YARP        # 放 private/、tools/ 的工作区
  cd repro/woa/touch-winpe
  src/setup_sdk.sh "$WORKSPACE/private/woa/sdk/pkg"
  ```
  脚本从 nuget.org 下载并解压：
  - `Microsoft.Windows.WDK.ARM64` 10.0.26100.6584
  - `Microsoft.Windows.SDK.CPP` 10.0.26100.9457
  - `Microsoft.Windows.SDK.CPP.arm64` 10.0.26100.9457
  并自动生成 Linux 大小写不敏感的 4000+ 个头文件别名、修补 WDK `intrin.h`
  的 clang-19 `__prefetch(void*)` 条件。

### 1. 生成证书并构建驱动/helper

```bash
cd repro/woa/touch-winpe
OUT=$PWD/out
src/gen_cert.sh "$OUT"        # 生成 out/mjt.key, out/mjt.crt, out/mjt_cert.h
OSSLSIGNCODE=$(command -v osslsigncode || echo /abs/path/osslsigncode) \
CERT=$OUT/mjt.crt KEY=$OUT/mjt.key \
  src/build.sh "$WORKSPACE" "$OUT"
```

输出：
- `out/package/mojito_touch.sys`（Authenticode 自签测试签名）
- `out/package/mjt_init.exe`（内嵌公钥证书；启动时把它加入
  LocalMachine 的 `ROOT`/`TrustedPublisher`/`TestSignRoot`）

说明：
- `src/mojito_touch.c` 内嵌固件来自 `make_fw.py` 生成的
  `out/gen/mojito_touch_fw.c`，仓库不提交固件字节。
- 如果 `osslsigncode` 报 `Overwriting an existing file is not supported`，
  删掉旧的 `mojito_touch.sys` 再跑（脚本已先 `rm -f`）。
- 预期产物体积约：驱动 286,744 B（签名后），helper 15,872 B；未签名驱动约
  285,184 B。

### 2. 组装触屏 ESP

```bash
src/make_winpe_touch_esp.sh \
  --base-esp /path/to/baseline_esp.img \
  --boot-wim /path/to/baseline/sources/boot.wim \
  --bcd /path/to/baseline/EFI/Microsoft/Boot/bcd \
  --driver "$OUT/package/mojito_touch.sys" \
  --helper "$OUT/package/mjt_init.exe" \
  --out "$OUT/esp_touch.img"
```

脚本完成：
1. `wimlib-imagex extract boot.wim 2 /Windows/System32/config/SYSTEM`
2. `patch_system_hive.py`：在 `ControlSet001\Services` 下添加 demand-start
   服务 `mojito_touch`（Type=1, Start=3, ErrorControl=1, Group=Base,
   ImagePath=`\SystemRoot\System32\drivers\mojito_touch.sys`），并把
   `Setup\CmdLine` 从 `X:\sources\setup.exe` 改成
   `X:\Windows\System32\mjt_init.exe`。
   > **关键**：WinPE Setup 的 boot.wim 不经过 `winpeshl.ini`；`Setup\CmdLine`
   > 直接启动 setup.exe。把 helper 挂到 `winpeshl.ini` 不会运行。
3. `wimlib-imagex update boot.wim 2` 替换 SYSTEM、添加驱动与 helper。
4. `patch_bcd.py`：给两个 Setup 启动对象（`{7619dcc8…}`、`{7619dcc9…}`）
   添加 `16000048=1`（DisableIntegrityChecks）、`16000049=1`
   （AllowPrereleaseSignatures/testsigning）、`250000F0=0`
   （HypervisorLaunchType=Off）、`250000E0=1`、`26000090/91=1`。
5. 用 `fat32_ext.py` 在 ESP 镜像中**原地扩展链**替换
   `/sources/boot.wim` 和 `/EFI/Microsoft/Boot/bcd`（1 GiB ESP 没有足够
   空间另分配整份 600+ MB WIM），回读校验哈希。

产物：`out/esp_touch.img`。若用作者机的基线输入，构建出的镜像哈希通常与上表
不同（时间戳/hivex 布局），属正常。

### 3. 刷写与验证

设备先进入 9008 EDL。**写分区前确认 `private/backup_*` 备份在位**。

```bash
# 绝对路径！tools/edl.sh 会 cd 到 sources/edl
tools/edl.sh w sunuefi_esp /abs/path/esp_touch.img --lun=0
tools/edl.sh r sunuefi_esp /abs/path/esp_readback.img --lun=0
sha256sum /abs/path/esp_touch.img /abs/path/esp_readback.img
tools/edl.sh reset
```

重启后经 acpi175 合体 BOOT 进入 Windows Setup 语言界面；触摸点击应立即生效
（relay 在后台，无需等待）。若 EDL 写入失败/连接卡住，重新进 9008 再跑；
`tools/edl.sh` 在 `sources/edl` 目录下运行，所有读写路径必须绝对路径。

## 调试/诊断（源码内保留）

- 驱动在 framebuffer 左上角（x=8,y=8，每格 8×8，间隔 12px）画状态标记：
  - 0 白：FB 映射成功
  - 1 黄：TLMM 6 个引脚映射/配置成功
  - 2 橙：SPI 传输执行
  - 3 绿：收到校验通过的帧
  - 4 青：解析到触点
  - 5 洋红：用户态 relay 已通过 IOCTL 连接
  - 6 蓝：relay 读到 Count>0（触摸状态已送达用户态）
  - 7 红：保留（VHF 失败）
- 驱动状态写入
  `HKLM\SYSTEM\CurrentControlSet\Services\mojito_touch\Status`：
  `Phase`、`FrameCount/Ok/Bad`、`TouchFrames`、`FwDownloadStatus`、
  `FwDownloadAttempts`、`FwRecoveryCount`、`FwVer`、`FwResetState`、
  `FwFmtByte`、`FwByte13`、`Format16`、`LastX/Y`。
- `mjt_init.exe` 在启动 Setup 前会先加证书并启动服务；若服务未能运行，会弹
  12 秒诊断框并显示上述注册表值（正常路径无弹窗）。

## 已知限制 / 下一步

- 当前是 **WinPE 安装阶段**的输入桥：触摸转成单指鼠标事件（`SendInput`），
  不是真正的多指 HID。正式 Windows 驱动应改用 PnP：
  - 方案 A：`HidRegisterMinidriver`（`hidclass.sys`），参考
    `MSFKXM-SM8750-WoA/drivers/haotiantouch/`（SM8750 ARM64 完整源码）；
  - 方案 B：KMDF + VHF + INF `LowerFilters=vhf`，参考
    `nx789j-woa/ui/touch/nxtouch/` 或 `Project-WyUEFI/windows/drivers/np05j-syna-touch/`。
- `mjt_init.exe` 用 `SendInput` 需要当前桌面可交互；它在 `Setup\CmdLine`
  启动的 session 0 交互桌面中工作。鼠标指针在 WinPE 中可能不可见，但点击事件
  已生效。
- WDT 恢复逻辑只在启动时和运行期 0xFD/0xFE 帧检测时触发；若重新下载失败会
  每 128 帧重试。
- 本阶段（WinPE Setup 触屏 relay）未做键盘与已安装 Windows 内的正式输入
  HID/驱动；后续已由 `repro/woa/touch-hid/`（当前 `mojito_touch` 1.3.25.0）
  与 `repro/woa/keys-hid/`（`mojito_keys`）完成并实机验证。UFS 存储链路与
  Windows 离线安装记录见 `repro/woa/ufs-winpe/`（ufs27：Windows 11 Pro
  26200 历史阶段；当前 cleanroom 26300 流程见
  `repro/woa/cleanroom-26300/README.md`）与
  `docs/WOA-进展.md`、`repro/uefi/stages/woa-windows-offline-install.md`。