# WOA acpi183：实体按键 HID（电源/音量）+ 非破坏性维护 helper

> **后续状态（2026-12-31）**：`configure_cleanroom.ps1` 默认设置 `PowerEnable=1`、`LongPressMs=5000`、`PBUTTONACTION=4`；S0 Modern Standby 已实机验证可进入/电源键唤醒（120Hz 显示正常，自动唤醒定时器未生效），见 `docs/status.md`。
> 阶段索引与当前状态见 [README](README.md) 与 [docs/status.md](../../../docs/status.md)。

> **历史阶段说明（2026-12-17 审计；2027-01-01 同步）**：本文件是当时阶段的记录与作者机指纹；
> cleanroom 基线为 **acpi221**；当前仓库额外包含 acpi228 `EbsMarkerDxe` 与 acpi229
> WCN0 中断/Pptt（见 [`woa-acpi228-ebs-diag.md`](woa-acpi228-ebs-diag.md)、
> [`woa-acpi229-wlan-irq.md`](woa-acpi229-wlan-irq.md)）。复现当前固件请用
> [`../README.md`](../README.md) 的完整顺序；如需逐字节复现本阶段，请从本仓库
> git 历史取出当时的 `Dsdt.asl`/源码快照与补丁（例如
> `git log -- repro/uefi/mojitoProductPkg/AcpiTables/Dsdt.asl`）。


**状态：2026-12-16 晚实机验证。** Windows 11 Pro 26200 ARM64 已安装
系统上通过 acpi183 的 ACPI 设备 `MJT4B59` 绑定 `mojito_keys`（KMDF 1.33 +
VHF），用户确认 **音量加/减键有反应**。当前 Windows 还没有音频驱动/音频
端点（无扬声器驱动，系统静音、无输出设备），所以系统音量滑块不随按键变化
——按键 HID 链路已通，音量 UI 依赖后续音频驱动。**电源键默认不上报**
（`PowerEnable=0`），避免触发未验证的睡眠/挂起。

本阶段同时引入了 **非破坏性维护型 WinPE helper**：只更新已安装 Windows
的驱动与 BCD，不格式化、不重装 21 号分区。后续驱动迭代都走这条路径。

## 1. acpi183：DSDT 按键节点

在 `mojitoProductPkg/AcpiTables/Dsdt.asl` 的 `Scope (\_SB)` 中增加：

```asl
Device (KEY0)
{
    Name (_HID, "MJT4B59")
    Name (_UID, 0)
    Name (_S0W, 3)
    Method (_STA, 0, NotSerialized) { Return (0x0F) }
}
```

- ACPI HID 规则：EISA 风格 7 字符 HID 的 4 位后缀必须全为十六进制；
  最初写成 `MJTKEY1` 会被 iasl 以 `Error 6035 ... _HID suffix must be all
  hex digits` 拒绝，改为 `MJT4B59`。
- 按键驱动不依赖 PnP 资源（直接映射 SPMI arbiter 寄存器），因此不需要
  `_CRS`。

作者机指纹（在 acpi182 产品树上叠加 KEY0 构建）：
- acpi183 FD sha256
  `18c2127b69e232d947102da8fe5a0f8c6f478b0d5527896ae5d1768be3dc123c`
  （3,145,728 B；Dsdt.aml 480 B，包含 `MJT8750`/`MJT3653`/`MJT4B59`）。
- 合体 BOOT：
  - 初始零请求页 `8f958949e713e264dbc6e1b781bdaba2b47c266be72bb582742a72ec7cc35582`
  - target=0 seq=183（Android 默认）
    `b0b87735058168b3e9800c8c16aa4b02261e03845a1fe282b009fd59e8b84a29`
  - target=1 seq=183（UEFI/Windows 默认）
    `287e966a324fdbefe5f5bd685670027168fd0d81f830d146d7f04310f9dc4f3e`

构建命令与 acpi182 相同：修改 DSDT 后在 `mojitoProductPkg` 运行
`DeviceBuild.py build`；用 `tools/mojito_boot_combined.py`（`MOJITO_ROOT`、
`MOJITO_TOOLCHAIN=$SUN/build/host-tools/usr/bin`）生成合体 BOOT，再把请求页
（文件偏移 `37556224`）写成 `MOJREQ1\0 + target + seq=183`。

## 2. 按键驱动（`repro/woa/keys-hid/`）

- 硬件与 `sm8750-lenovo-y900-acm.dts` / stock DTBO 一致，也直接复用了同
  SoC（SM8750，RedMagic 10 Pro）`nx789j-woa` 已验证的只读 SPMI observer
  方案：
  - SPMI PMIC arbiter v7：`ARB_CORE=0x0C400000`(0x3000)、
    `ARB_CFG=0x0C42D000`(0x1000)、`ARB_OBS=0x0C440000`(0x8000)；
  - 只读 `EXT_READL` observer 请求（写 CMD 到 `OBS + 0x20*APID`，轮询
    `STATUS`，读 `RDATA0`），**不写任何 PMIC 寄存器**；
  - 查找 PPID `0x013`（PMK8550 PON_HLOS）与 `0x18D`（PM8550 GPIO6）：
    `PON RT_STS 0x1310` bit7 电源 / bit6 音量减；GPIO `STATUS 0x8D10`
    bit0 低有效音量加；
  - 20 ms 定时轮询，2 次采样去抖；变化时 VHF 提交：
    Report ID 1 System Control（System Power Down `0x81`）、
    Report ID 2 Consumer Control（Volume Inc `0xE9` / Dec `0xEA`）。
- 与参考驱动相比做了收敛：去掉调试 dump 与无关的 PMIC 写（如 BT enable）；
  默认启用；**`PowerEnable` 默认 0**，只上报音量键；电源键需要时在
  `HKLM\SYSTEM\CurrentControlSet\Services\mojito_keys\Status` 写
  `PowerEnable=1` 并重启（建议先把 Windows 电源按钮动作设为“关闭显示器/不
  操作”，避免未验证的睡眠挂起）。
- INF：`Class=HIDClass`、`ACPI\MJT4B59`、`LowerFilters="vhf"`、
  `KmdfLibraryVersion=1.33`，服务 `mojito_keys`。
- 状态/诊断键（`Services\mojito_keys\Status`）：`Phase`、`ArbVersion`、
  `ArbCount`、`PonApid`、`GpioApid`、`FirstPon`、`FirstGpio`、
  `VhfCreateStatus`、`VhfStartStatus`、`Polls`、`ReadFails`、
  `PressPower/PressUp/PressDown`、`ReportFails`、`State`、`PowerEnable`。

作者机实机指纹：
- `mojito_keys.sys` 28,696 B
  `e876572cba43b41a996c0b3f8a328de1682b09a05f8c21b1055b8587b6e273fc`
- `mojito_keys.inf`
  `2dabc58d3fb05f102b6c1ed5cb10b39e29cf8e643efae6fb5d09e09559504b29`
- `mojito_keys.cat`
  `54d9d4f2b09793aefa8cd1430e164efd47c2425b2f9916cb4499e006ae173084`

（同源码重建尺寸一致，但 PE timestamp/路径与 catalog 时间戳不同，哈希不要求
逐字节一致。）

## 3. 维护型 WinPE helper（`MJT_MAINT=1`）

`repro/woa/ufs-winpe/src/mjt_init.c` 同一源码支持编译期维护模式：

```bash
SDK_PKG=/path/to/sdk/pkg CLANG_BIN=/path/to/clang/bin \
EXTRA_CFLAGS="-DMJT_MAINT=1" \
  bash repro/woa/ufs-winpe/src/build_helper.sh /tmp/mjt_maint_keys.exe
```

维护流程（`OfflineMaint()`）：

1. `diskpart` 只分配盘符：21 号分区 → `W:`、18 号 ESP → `S:`（**不 format、
   不 dism apply**）；读取主 GPT LBA1..5 快照备用；要求
   `W:\Windows\System32\config\SYSTEM` 与 `S:\` 存在。
2. 复制 `X:\Windows\System32\drivers\mojito_keys\{inf,cat,sys,mjt.crt}`
   到 `W:\Windows\System32\drivers\mojito_keys\`，并把 `mojito_keys.sys`
   复制到 `W:\Windows\System32\drivers\mojito_keys.sys`（应得 copy=5）。
3. `dism /Image:W:\ /Add-Driver /Driver:X:\...\mojito_keys.inf
   /ForceUnsigned`（DISM 返回码必须为 0）。
4. `OfflineInstallService()` 复核 UFS 引导服务；`OfflineInstallCert()`
   离线把公开测试证书写入已安装 Windows 的 ROOT/TrustedPublisher/
   TestSignRoot。
5. 备份并删除 ESP 上的 WinPE BCD，`bcdboot W:\Windows /s S: /f UEFI`
   重建 Windows BCD，设 `testsigning on` / `nointegritychecks on` /
   `hypervisorlaunchtype off` / `recoveryenabled no`，再用临时 hive 写
   `Description\TreatAsSystem=1` 并校验 ASCII `TreatAsSystem`。
6. 必要时恢复 GPT 快照；显示 `mjt maint keys OK (reboot in 15s)` 并
   `wpeutil reboot`。失败时停留 WinPE，弹框显示 `snap/dp/copy/dism/sys/sw/
   cert/bcd*` 与日志尾（`X:\dism_maint_keys.txt`、`bcdboot.log` 等）。

WIM（基线 `boot_winpe_touch_ufs28.wim`，index 2）新增/替换：

```bash
cp boot_winpe_touch_ufs28.wim boot_winpe_maint_keys.wim
wimlib-imagex update boot_winpe_maint_keys.wim 2 <<'WIMEOF'
add /path/mjt_maint_keys.exe /Windows/System32/mjt_init.exe
add /path/mojito_keys.inf /Windows/System32/drivers/mojito_keys/mojito_keys.inf
add /path/mojito_keys.cat /Windows/System32/drivers/mojito_keys/mojito_keys.cat
add /path/mojito_keys.sys /Windows/System32/drivers/mojito_keys/mojito_keys.sys
add /path/mjt.crt /Windows/System32/drivers/mojito_keys/mjt.crt
WIMEOF

cp --reflink=auto esp_touch_ufs28.img esp_maint_keys.img
python3 repro/woa/touch-winpe/src/fat32_ext.py replace \
  esp_maint_keys.img /sources/boot.wim boot_winpe_maint_keys.wim
```

作者机指纹：
- `mjt_maint_keys.exe` 66,048 B
  `d339ee7d45856cbeff562dcac9c63072e1cf088e124f5d89e15719e5d5149081`
- `boot_winpe_maint_keys.wim` 654,291,701 B
  `e0d92643c07c4edb2a7fbffa419cbdc0aa4709b949b77e107f2c9177e6b71a00`
- `esp_maint_keys.img` 1,073,741,824 B
  `900ea36d0feeb4b86d48329cca7c5997aeca847094de3e778b51d77c3661311e`

## 4. 实机写入与验证

EDL 写入 `boot_a`（LUN4，acpi183 target1）与 `sunuefi_esp`（LUN0，
`esp_maint_keys.img`），写前备份了原 `boot_a`（acpi182 target1
`ddd00b4a…`）和原 ESP（`a54ec1ca…`）；两次写入回读哈希一致。重启后：

- WinPE 维护 helper 显示 `mjt maint keys OK (reboot in 15s)`（不重装
  Windows，21 号分区数据保留）；
- 自动重启进入 Windows；登录 `mojito` / `mojito`；
- 用户测试：**音量加/减键有反应**；因尚无音频驱动/音频端点，系统音量滑块
  不随动、图标静音（这是扬声器/音频驱动缺失，不是按键驱动问题）。
  本阶段判定按键驱动与维护更新链路成功。

## 5. 排错

- 按键无反应：检查设备管理器是否有 `ACPI\MJT4B59` 设备；看
  `Services\mojito_keys\Status`：
  - `Phase=5`：SPMI arbiter 版本/APID 查找失败（检查 PPID 0x013/0x18D）；
  - `Phase=6`：首次读 PON/GPIO 失败；
  - `Phase=7`/`VhfCreateStatus!=0`：VHF/INF lower filter/测试签名问题；
  - `Polls` 增长但 `PressUp/PressDown` 不增：`ReadFails` 是否增长、按键
    去抖是否被卡住；
  - `PowerEnable=0`（默认）时电源键本来就不上报。
- `mjt maint keys FAILED`：按弹框的 `copy/dism keys/sw/cert/bcd*` 查
  `X:\dism_maint_keys.txt`、`X:\bcdboot.log`、`X:\bcdedit.log`；若只修改了
  驱动、BCD 重建失败，ESP 上仍是 WinPE BCD，需要重新进 EDL 刷回并排查。

## 6. 后续

- 音频（WCD9390 + 6× AW88461 + ADSP 音频 DSP）——本次音量键“有反应但滑块
  不动”说明 HID 已通，下一步是 Windows 音频驱动/端点；
- USB host、GPU/显示（Adreno 830，UEFI 侧 ZAP 前置）、亮度/背光（双
  KTZ8869A/B）、电池/充电（ADSP）等。
- **后续更新（2026-12-17）**：Wi‑Fi/蓝牙已由 acpi191–acpi201 打通
  （见 [`woa-acpi191-201-wcn-pcie.md`](woa-acpi191-201-wcn-pcie.md)）；
  音频端点仍未做。
