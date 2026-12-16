# Windows 11 已安装系统的 NT36536 HID 触摸驱动（KMDF + VHF）

**状态：2026-12-16 晚实机验证** —— Windows 11 Pro 26200 ARM64 安装到
UFS 21 号分区后，通过 acpi182 的 ACPI 设备 `MJT3653` 绑定本驱动，
用户确认已进入桌面且多点触控 HID 可用。

本目录是 **已安装 Windows** 使用的正式 PnP 驱动源码；WinPE 安装阶段的
WDM + `SendInput` relay 驱动仍保留在 [`../touch-winpe/`](../touch-winpe/README.md)
作为历史阶段，不加载本驱动。

## 文件

| 文件 | 说明 |
|---|---|
| `src/mojito_touch.c` | KMDF 1.33 函数驱动 + VHF HID digitizer：TLMM GPIO48-51 bitbang SPI（QUP1 SE4 引脚）、GPIO161 reset、GPIO162 IRQ/状态；启动时复位并下发内嵌 NT36536 固件（`novatek_ts_38_new_fw.bin` 由 `make_fw.py` 生成，仓库不含固件字节）；10 指 HID 报告描述符（Report ID 1 触摸、ID 2 最大触点数、ID 3 THQA），坐标 0..3839 / 0..2559 横屏映射 |
| `src/mojito_touch.inf` | `Class=HIDClass`，匹配 `ACPI\MJT3653`，`LowerFilters="vhf"`，`KmdfLibraryVersion=1.33`，服务 `mojito_touch`（并声明 inbox `vhf` 服务）；`DriverVer 12/16/2026,1.1.0.0` |
| `src/build.sh` | 用 WDK/SDK 头文件与 clang-19/lld-link 构建，`/entry:FxDriverEntry`，链接 `wdfdriverentry.lib wdfldr.lib vhfkm.lib`，自签 `.sys` 并生成签名 `.cat` |
| `src/vhf_compat.S` | ARM64 MSVC `/GS` 与 interlocked 兼容辅助函数 |

## 驱动模型与要点

- 设备节点由 UEFI 产品固件 DSDT 提供（acpi182）：
  `Device (TCH0)`，`_HID "MJT3653"`、`_UID 0`、`_S0W 3`、`_STA 0x0F`，
  `_CRS` 声明 TLMM 0xF130000/0x4000（GPIO48-51）与 0xF1A1000/0x2000
  （GPIO161/162）。
- 启动路径：KMDF `EvtDeviceD0Entry` 映射 TLMM 并配置 6 个引脚 → `VhfCreate`
  创建虚拟 HID 设备 → 启动系统线程；工作线程复位触摸 IC、下载固件、读
  `EVENT_BUF` 帧并调用 `VhfReadReportSubmit`。`EvtDeviceD0Exit` 停线程、
  删除 VHF、恢复引脚、解除映射。
- **与 WinPE 版的关键区别**：
  - 驱动是真正的 PnP 函数驱动（`WdfDriverCreate` + `FxDriverEntry`），
    不再是自建设备对象；这正是 VHF `VhfCreate` 能在已安装 Windows 中成功
    的前提（WinPE 非 PnP 设备上 `VhfCreate` 返回 `0xC000000D`）。
  - 已安装系统里 Windows 持续刷新显示，驱动不再映射/写 UEFI GOP
    framebuffer（WinPE 版的 7 色状态标记和右下角 tick 像素关闭），避免与
    Windows 显示栈争用。
  - INF 改用 `[Mojito_Install.NTarm64]` 节并声明 `vhf` 服务；测试签名证书
    由 ufs28 离线导入 ROOT/TrustedPublisher/TestSignRoot，BCD 开启
    `testsigning`/`nointegritychecks`。
- 固件下载与 WDT（`0xFD/0xFE` 帧）恢复逻辑沿用 WinPE 验证过的 UART/SPI
  时序；驱动状态写到
  `HKLM\SYSTEM\CurrentControlSet\Services\mojito_touch\Status`
  （`Phase`、`VhfCreateStatus`、`FrameCount/Ok/Bad`、`TouchFrames`、
  `VhfReports`、`FwDownloadStatus/Attempts/Recoveries`、`FwVer` 等）。

## 构建

准备 WDK/SDK 与测试证书（见 `../touch-winpe/README.md`，`setup_sdk.sh`、
`gen_cert.sh`），然后：

```bash
cd repro/woa/touch-hid
YARP_ROOT=/path/to/YARP
OUT=$PWD/out
# 如尚未生成证书：
../touch-winpe/src/gen_cert.sh "$OUT"
OSSLSIGNCODE=$(command -v osslsigncode) \
CERT=$OUT/mjt.crt KEY=$OUT/mjt.key \
  src/build.sh "$YARP_ROOT" "$OUT"
```

产物：`out/package/mojito_touch.sys`、`.inf`、`.cat`。作者机**实机刷入
ufs28 的产物**指纹：
- `mojito_touch.sys`（签名后 294,424 B）
  sha256 `58129f77499fc4d35c32c6084e45ecb5f9fd024bd932c838f66709f597404408`
- `mojito_touch.inf` sha256 `a20b10bfe1ab78c1cb58876a07a410a391ced50076f30e7e68be59c08918ff14`
- `mojito_touch.cat` sha256 `91b484d04324aded65116421825c1b0aa4e3d5930f62c0d5c6f3b61dc53c2669`

可复现性说明：同一源码/工具链重建出的 `.sys` 大小相同（签名后 294,424 B），
但 PE timestamp/编译路径与 catalog 时间戳/随机数不同，**哈希不要求逐字节
一致**；判据是大小、签名有效、PE ARM64 驱动结构、能加载且触摸工作。
作者机另一次重建得到 `.sys` `3999faf9…`。

## 安装/部署

完整离线部署流程见 ufs28 helper：
[`../ufs-winpe/README.md`](../ufs-winpe/README.md) 与阶段文档
[`../../uefi/stages/woa-acpi182-touch-hid.md`](../../uefi/stages/woa-acpi182-touch-hid.md)。
要点：把 `.inf/.cat/.sys/mjt.crt` 放进 WinPE 的
`X:\Windows\System32\drivers\mojito_touch\`，helper 复制到 Windows
`System32\drivers\mojito_touch\` 并执行
`dism /Image:W:\ /Add-Driver /Driver:...\mojito_touch.inf /ForceUnsigned`；
离线把测试证书写入 ROOT/TrustedPublisher/TestSignRoot；首次启动
`SetupComplete.cmd` 再执行 `certutil` + `pnputil /add-driver /install` 并记录
PnP 状态，BCD 保持 `testsigning on`。
