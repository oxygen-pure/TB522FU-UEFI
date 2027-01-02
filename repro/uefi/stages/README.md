# WOA 阶段存档索引

按时间列出 WOA 线的 UEFI 阶段记录。**标准快照为 acpi221**（cleanroom 基线）；
作者机当前运行 **acpi230（seq=230）**：acpi229 的 WCN0 中断 + Pptt 之上，HT4 把
GPU ZAP/ADSP/144 Hz 显示所有权迁回 Windows 驱动（2027-01-02 实机验证，含 S0ix
506/507；DWC3 仍由 UEFI 保留交接，Hibernate 未实现）。下文标注“现行”的
页面仍为现行能力说明，其余均为历史阶段存档（保留当时结论与作者机指纹，
逐字节复刻需从 git 历史取当时的 overlay/补丁）。完整时间线
与最新状态见 [docs/WOA-进展.md](../../../docs/WOA-进展.md) 与
[docs/status.md](../../../docs/status.md)。

| 阶段 | 主题 | 状态 |
| --- | --- | --- |
| [woa-acpi230-ht4-win-ownership.md](woa-acpi230-ht4-win-ownership.md) | 攻坚 4：GPU ZAP/ADSP/显示所有权迁回 Windows 驱动（静态 `GPU0`、`qcom_gpu 27.1.2.8`、`mojito_batt 0.9.2.4`、S0ix 验证；DWC3/Hibernate 边界） | **实机运行验证（acpi230/seq=230，2027-01-02；当前）** |
| [woa-acpi229-wlan-irq.md](woa-acpi229-wlan-irq.md) | WCN0 `_CRS` 补 `GIC_SPI 141`（GSIV 173）中断资源 + `Pptt.aslc`；qcom_wlan 19.37 事件驱动唤醒 | 实机运行验证（acpi229，2027-01-01；当前基线组成部分，保留） |
| [woa-acpi228-ebs-diag.md](woa-acpi228-ebs-diag.md) | EbsMarkerDxe 当前启动 EBS 诊断变量（MojitoEbsBoot/Diag/Raw）与屏幕诊断；跨启动持久化受只读存储限制未实现 | 实机运行验证（acpi228，2027-01-01；历史） |
| [woa-acpi221-winload-10248.md](woa-acpi221-winload-10248.md) | EbsMarkerDxe 第三套 winload/ntoskrnl 布局；Windows 更新 26100.10248/10251 卡徽标修复（现网 UBR 10253 沿用） | **cleanroom 基线**（2026-12-22 夜间，2026-12-24 复核） |
| [woa-acpi220-winload-26300.md](woa-acpi220-winload-26300.md) | EbsMarkerDxe 双 winload/ntoskrnl 布局；官方 26300 WinPE 卡徽标修复 | 沿用（2026-12-22） |
| [woa-acpi219-ucsi.md](woa-acpi219-ucsi.md) | ACPI UCSI 节点 + Windows 原生 UCM/PD 栈（`mojito_ucsi`） | 沿用 |
| [woa-acpi218-firmware-prepareboot.md](woa-acpi218-firmware-prepareboot.md) | GPU ZAP/ADSP 初始化移到 Windows `PrepareBoot`，修复 Fedora 启动 | 沿用 |
| [woa-acpi217-display-144.md](woa-acpi217-display-144.md) | UEFI 144Hz MDSS 时序 + Windows 固定 144Hz（`qcom_gpu` 补丁） | 沿用 |
| [woa-acpi216-adsp-battery.md](woa-acpi216-adsp-battery.md) | UEFI PAS/PIL 加载 ADSP + `BAT0` + `mojito_batt` 真实电池 | 沿用 |
| [woa-acpi208-gpu-zap.md](woa-acpi208-gpu-zap.md) | 标准 PAS/PIL 认证 ZAP 后动态安装 `GPU0` SSDT（Adreno 830） | 沿用 |
| [woa-acpi191-201-wcn-pcie.md](woa-acpi191-201-wcn-pcie.md) | PCIe0/WCN7861 十阶段初始化 + 动态 `WCN0` SSDT + `nxbt` 蓝牙 | 历史里程碑（沿用） |
| [woa-acpi187-190-usb-link.md](woa-acpi187-190-usb-link.md) | SimpleInit `PrepareBoot`、URS0/UFN0、DWC3 交接、`MojitoLink`、管理员离线修复 | 历史（沿用） |
| [woa-acpi183-keys-hid.md](woa-acpi183-keys-hid.md) | `KEY0`/`MJT4B59` + `mojito_keys` 实体按键 HID + 维护 helper | 历史（沿用） |
| [woa-acpi182-touch-hid.md](woa-acpi182-touch-hid.md) | `TCH0`/`MJT3653` + KMDF/VHF 触摸 HID + ufs28 到桌面 | 历史（沿用） |
| [woa-android-spss-gpt-bit1.md](woa-android-spss-gpt-bit1.md) | Windows 分区 GPT BIT1 + `PartitionDxe` 修复 Android SPSS panic | 历史（沿用） |
| [woa-acpi179-touch-gpi-handoff.md](woa-acpi179-touch-gpi-handoff.md) | UEFI 触摸 GPI 占用导致 Fedora 触摸失效 | 历史过渡（被 acpi180 取代） |
| [woa-acpi180-touch-ebs-release.md](woa-acpi180-touch-ebs-release.md) | 恢复 UEFI 触摸 + EBS 释放 GPI | 历史（沿用） |
| [woa-acpi178-smmu-identity.md](woa-acpi178-smmu-identity.md) | UFS SMMU CB identity/bypass | 历史（沿用） |
| [woa-acpi177-ufs-acpi.md](woa-acpi177-ufs-acpi.md) | DSDT ACPI `UFS0` 节点 | 历史（沿用） |
| [woa-acpi175-winpe-setup.md](woa-acpi175-winpe-setup.md) | WinPE 完整启动进入 Windows Setup | 历史里程碑 |
| [woa-touch-winpe-setup.md](woa-touch-winpe-setup.md) | WinPE Setup 触屏 WDM relay | 历史里程碑 |
| [woa-windows-offline-install.md](woa-windows-offline-install.md) | Windows 11 Pro 26200 离线安装到 UFS（ufs22–ufs27） | 历史（已由 cleanroom 26300 取代） |
| [woa-acpi202-gpu-display.md](woa-acpi202-gpu-display.md) | 静态 `GPU0` + `qcom_gpu` 显示/背光首次打通 | 历史（被 acpi208 取代） |
| [woa-acpi160-bsod.md](woa-acpi160-bsod.md) | WinPE 内核启动到蓝屏 0x1E | 历史起点 |
