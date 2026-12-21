# WOA acpi219：ACPI UCSI 设备 + Windows 原生 USB-C/PD 接管

> 阶段索引与当前状态见 [README](README.md) 与 [docs/status.md](../../../docs/status.md)。

**状态：2026-12-21 实机验证。** 在 acpi218 基础上，DSDT 增加标准 ACPI
USB-C 连接器节点 `\_SB.UCSI`；Windows 侧安装 `mojito_batt` 0.4.0.0
（UCSI bridge）和 `mojito_ucsi` 0.1.3.0（`UcmUcsiCx` PPM client，D0Entry
预热 `PPM_RESET`）后，Windows 自带 UCSI/UCM 栈接管 Type-C 连接状态、PD
合约、PDO 与电源角色。

## 1. ACPI 变更（仅 DSDT overlay）

`repro/uefi/mojitoProductPkg/AcpiTables/Dsdt.asl` 新增：

```asl
Device (UCSI)
{
    Name (_HID, "MJTUC001")
    Name (_UID, Zero)
    Method (_STA, 0, NotSerialized) { Return (0x0F) }

    Device (CON0)
    {
        Name (_ADR, Zero)
        Method (_UPC, 0, NotSerialized) { Return (\_SB.UUPC.UPCC) }
        Name (_PLD, Package (0x01)
        {
            ToPLD (
                PLD_Revision = 0x2, PLD_IgnoreColor = 0x1, PLD_UserVisible = 0x1,
                PLD_Panel = "LEFT", PLD_VerticalPosition = "CENTER",
                PLD_HorizontalPosition = "CENTER", PLD_Shape = "OVAL",
                PLD_GroupToken = 0x1, PLD_GroupPosition = 0x1)
        })
    }
}
```

- `MJTUC001` 是本项目自定义 ACPI HID，供 `mojito_ucsi.sys` 绑定；
  `CON0` 的 `_PLD` 与 `URS0`/`USB0`/`UFN0` 使用相同 GroupToken `1` /
  GroupPosition `1`，对应同一个物理 Type-C 口。
- 没有新增产品树补丁；acpi219 只是在 acpi218 树（含
  `woa-win-firmware-prepareboot.patch`、`woa-display-144.patch` 等 13 个
  产品补丁）上更新 `Dsdt.asl` overlay 后重建 FD。

## 2. Windows 侧驱动

实现与源码见 [`../../woa/usbc/README.md`](../../woa/usbc/README.md)：

- `mojito_batt.sys` 0.4.0.0：保持 ADSP pmic_glink 通道唯一 owner，增加
  UCSI owner `0x800B` 的 READ_BUF/WRITE_BUF/NOTIFY 桥接（callback
  `\Callback\MojitoUcsi`）；电池类 miniport 行为不变，DriverVer
  `12/21/2026,0.4.0.0`。
- `mojito_ucsi.sys` 0.1.3.0：KMDF `UcmUcsiCx` PPM client，绑定
  `ACPI\MJTUC001`，Class=UCM，Dependencies=UcmUcsiCx；提供 PPM 对象、
  UCSI 命令队列、CCI 轮询/通知与 `UcmUcsiPpmNotification`。0.1.3.0 在
  `D0Entry` 调用 `UcmUcsiPpmStart` 前先发预热 `PPM_RESET` 并等待
  `ResetCompleted`，跳过类扩展随后重复的首条 `PPM_RESET`（`SkipReset=1`），
  避免 ADSP 约 0.5–1.3 s reset 超过 `UcmUcsiCx` 约 500 ms 超时。
- 安装方式：Windows `New-FileCatalog -CatalogVersion 2.0` 生成 catalog +
  测试证书签名，`pnputil /add-driver ... /install`，重启后生效；测试
  证书/私钥、原厂 ADSP 固件不入库。

## 3. 实机验证

**驱动状态**：`ACPI\MJTUC001\0` 为 `UCM` 类、`Mojito TB522FU USB-C (UCSI
over ADSP)`、`Status=OK (CM_PROB_NONE)`；`mojito_ucsi` 服务 Running，
`Bridge=1`、`PpmStart=0`、`Fails=0`；`ACPI\MJTB0001\0` 电池仍为 0.4.0.0
且 OK，`Win32_Battery` 正常。

**0.1.3.0 重启验证**：重启 Windows 后设备立即 OK（`DriverVer 0.1.3.0`），
`WarmReset=1`、`WarmReads=45`、`WarmStatus=0`、`SkipReset=1`、`Sends=15`、
`Notifies=39`、`Fails=0`，启动后 UCM 事件日志无 Command Timeout；设备
重启（`pnputil /restart-device`）同样正常初始化。

**UcmUcsiCx 初始化**：捕获的标准命令序列为 `PPM_RESET (0x01)` →
`SET_NOTIFICATION_ENABLE (0x05)` → `GET_CAPABILITY (0x06)` →
`GET_CONNECTOR_CAPABILITY (0x07)` → `GET_CONNECTOR_STATUS (0x12)` →
`ACK_CC_CI (0x04)` → `SET_NOTIFICATION_ENABLE (0xDA05)` → `ACK_CC_CI`；
`GET_CAPABILITY` 返回 UCSI 1.3，`CCI` 全部成功、`Fails=0`。

**连接 PC（USB 2.0 设备模式 `MojitoLink`）**：
`GET_CONNECTOR_STATUS` 为 `PowerOperationMode=1 (DefaultUsb)`、
`ConnectStatus=1`、`PowerDirection=0 (Consumer)`、`PartnerType=1 (DFP)`。

**PD 充电器插拔（设备侧 CmdLog 实抓）**：

- 拔掉 PC USB 后收到 ConnectorChange 并重新查询；插上 PD 充电器后
  `GET_CONNECTOR_STATUS` 返回 `PowerOperationMode=3 (PD)`、
  `ConnectStatus=1`、`PowerDirection=0 (Consumer)`、`PartnerType=1 (DFP)`；
- Windows 随即发送两条 `GET_PDOS (0x10)`，第一条返回 Source PDO：
  `5V/3A、9V/3A、12V/3A、15V/3A`，第二条返回 `20V/5A + PPS APDO`；
- UCM 继续发送 `SET_UOR (0x09)` 等命令并完成 ACK；期间
  `mojito_batt` 报文为 `Batt=Charging`，电量 63%→64%；
- 拔掉 PD 并插回 PC 后 UCSI 再次正确识别 DefaultUsb/DFP/Consumer；
  全程 `Fails=0`，`MojitoLink` 链路正常恢复。

完整 UCSI 命令/PDO 解释与驱动源码说明见
[`../../woa/usbc/README.md`](../../woa/usbc/README.md)。

## 4. 指纹

| 产物 | 大小 | sha256 |
|---|---:|---|
| `SILICIUM_UEFI.fd`（product FD，acpi219） | 3,145,728 B | `16cce94e2f30c25004d7d2118140d64910f439cad863ff20a39e7d05004d1357` |
| 合体 BOOT target=1（seq=219） | 100,663,296 B | `2bfaa87af2854a0d63354a8c7bfab7af1ba3ba8ce044f2443508b65e32c80cfd` |
| 合体 BOOT 零请求页 | 100,663,296 B | `ba2390604f68c9e65357e3a54df293c009d8fc0e38ef20fe1154de1332db2d19` |
| `Dsdt.asl`（acpi219 overlay） | — | `f4f72903f7dcb5e5c01b455fe1f1ee305bcbf012fc25925e4f66b63ffc717069` |

- 写入 `boot_a` 前备份为 acpi218 target=1 / seq=218
  `cf5fb6155e2cd7f32d2c789af68317e4182c14cc84191d8cd355ccf3a83ad91d`；
  EDL 写入后回读哈希与 target=1 一致。
- 驱动指纹（`mojito_ucsi.c` `afcd16e7…`、`mojito_ucsi.sys`
  `78e181f1…`、`mojito_batt.c` `90065992…`、`mojito_batt.sys`
  `5c42ef82…`；`mojito_batt` 0.4.0.0 本次未改）见 [`../../woa/usbc/README.md`](../../woa/usbc/README.md) 与
  [`../../woa/battery/README.md`](../../woa/battery/README.md)。

## 5. 复现与边界

- 在 acpi218 构建树上把 `repro/uefi/mojitoProductPkg/AcpiTables/Dsdt.asl`
  更新为 acpi219 版本，按 [`../README.md`](../README.md) 运行
  `DeviceBuild.py build`，再装配合体 BOOT target=1 / seq=219 并 EDL 写入
  `boot_a`。
- Windows 侧按 [`../../woa/usbc/README.md`](../../woa/usbc/README.md) 构建/
  安装 `mojito_batt 0.4.0.0` 与 `mojito_ucsi 0.1.3.0`；重启后验证。
- 未测试：USB-C host 数据角色切换（xHCI）、DP alt-mode、PPS/PDO 电压
  请求（仅读取 PDO）、Windows UI 的逐项视觉检查、非 Type-C 电源/USB-A；
  Android 原生路径本次未重测。`MojitoLink` 的设备模式角色控制仍是
  独立服务（`RoleSwitchMode=2`），未与 UcmCx 角色切换合并。
