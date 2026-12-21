# Windows 实体按键驱动（KMDF + VHF，acpi183）

**状态：2026-12-16 晚实机验证（按键 HID 生效）；2026-12-22 cleanroom 26300
中设备 OK、`mojito_keys` Running。** 通过 acpi183 的 ACPI
设备 `MJT4B59` 绑定本驱动；用户确认 **音量加/减键有响应**。acpi183 当时
尚无音频驱动/端点，音量键不会改变音量滑块；2026-12-21 起
[`../audio/README.md`](../audio/README.md) 的 `mojito_audio` 已提供扬声器/
麦克风端点，音量键/滑块可调。
**电源键默认不上报**（`PowerEnable=0`），避免触发未验证的睡眠/挂起；可在
`HKLM\SYSTEM\CurrentControlSet\Services\mojito_keys\Status` 下把
`PowerEnable` 设为 1 再重启启用（建议先配置 Windows 电源按钮行为）。

## 硬件与协议

- SM8750 SPMI PMIC arbiter v7，只读 observer 通道（不写 PMIC）：
  - `ARB_CORE = 0x0C400000`（映射 0x3000）：版本/外设数量/PPID 映射表；
  - `ARB_CFG  = 0x0C42D000`（映射 0x1000）：APID owner；
  - `ARB_OBS  = 0x0C440000`（映射 0x8000）：observer 通道，
    `0x20*APID` 偏移，写 `CMD = (1<<27)|(addr<<4)` 发起 1 字节
    `EXT_READL`，轮询 `STATUS (+0x08)` 的 done/错误位，读 `RDATA0 (+0x18)`。
- 按键（与 `sm8750-lenovo-y900-acm.dts` / stock DTBO 一致）：
  - PMK8550 PON_HLOS，PPID `0x013`，APID 由映射表查找；
    `RT_STS 0x1310`：bit7 = 电源（kpdpwr），bit6 = 音量减（resin）；
  - PM8550 GPIO6，PPID `0x18D`：`STATUS 0x8D10` bit0 = 电平，
    上拉、低有效 = 音量加。
- 轮询 20 ms，连续 2 次采样去抖；变化时通过 VHF 提交 HID 报告：
  - Report ID 1（System Control）：System Power Down（`0x81`）；
  - Report ID 2（Consumer Control）：Volume Increment（`0xE9`）/
    Volume Decrement（`0xEA`）。
- 故障/诊断计数写到
  `HKLM\SYSTEM\CurrentControlSet\Services\mojito_keys\Status`：
  `Phase`、`ArbVersion`、`ArbCount`、`PonApid`、`GpioApid`、`FirstPon`、
  `FirstGpio`、`VhfCreateStatus`、`VhfStartStatus`、`Polls`、`ReadFails`、
  `PressPower/Up/Down`、`ReportFails`、`State`、`PowerEnable`。

## 文件

| 文件 | 说明 |
|---|---|
| `src/mojito_keys.c` | KMDF 1.33 函数驱动 + VHF；ACPI `MJT4B59`；启动时映射 SPMI arbiter、查找两个 APID、读取初值、创建 VHF 定时轮询 |
| `src/mojito_keys.inf` | `Class=HIDClass`、`ACPI\MJT4B59`、`LowerFilters="vhf"`、`KmdfLibraryVersion=1.33`，服务 `mojito_keys` |
| `src/build.sh` | 使用与触摸驱动相同的 WDK/SDK、clang-19/lld-link、自签 `.sys` + `.cat` |
| `src/vhf_compat.S` | ARM64 `/GS`/interlocked 兼容辅助 |

## 构建

```bash
cd repro/woa/keys-hid
YARP_ROOT=/path/to/YARP
OUT=$PWD/out
../touch-winpe/src/gen_cert.sh "$OUT"     # 或复用已有 mjt.crt/mjt.key
OSSLSIGNCODE=$(command -v osslsigncode) \
CERT=$OUT/mjt.crt KEY=$OUT/mjt.key \
  src/build.sh "$YARP_ROOT" "$OUT"
```

作者机实机刷入产物（尺寸/哈希；同源码重建因 PE timestamp/路径与 catalog
时间戳不同，哈希不要求逐字节一致）：
- `mojito_keys.sys` 28,696 B
  `e876572cba43b41a996c0b3f8a328de1682b09a05f8c21b1055b8587b6e273fc`
- `mojito_keys.inf`
  `2dabc58d3fb05f102b6c1ed5cb10b39e29cf8e643efae6fb5d09e09559504b29`
- `mojito_keys.cat`
  `54d9d4f2b09793aefa8cd1430e164efd47c2425b2f9916cb4499e006ae173084`

## 部署

使用维护型 WinPE helper（不重装 Windows）：见
[`../ufs-winpe/README.md`](../ufs-winpe/README.md) 的 `maint keys` 小节与
[`../../uefi/stages/woa-acpi183-keys-hid.md`](../../uefi/stages/woa-acpi183-keys-hid.md)。
维护 helper 把 `.inf/.cat/.sys/mjt.crt` 复制到
`W:\Windows\System32\drivers\mojito_keys\` 与根目录 `.sys`，离线执行
`dism /Image:W:\ /Add-Driver /Driver:...\mojito_keys.inf /ForceUnsigned`，
写入/确认测试证书，重建 BCD（`testsigning`/`nointegritychecks` 与
`TreatAsSystem`），然后重启进入 Windows；首次启动 PnP 看到
`ACPI\MJT4B59` 即安装驱动。
