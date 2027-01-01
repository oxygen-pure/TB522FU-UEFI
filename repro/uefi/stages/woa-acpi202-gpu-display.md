# WOA acpi202：Adreno 830 GPU 与 KTZ8869 背光/显示打通

> **历史阶段（cleanroom 基线 acpi221；当前 acpi228）**：本文的 acpi202/208 静态 GPU0 流程已被后续阶段取代；当前用 acpi221 基线/ acpi228 产品 FD 与动态 GPU SSDT，见 [`../README.md`](../README.md) 与 [`woa-acpi221-winload-10248.md`](woa-acpi221-winload-10248.md)。

> 阶段索引与当前状态见 [README](README.md) 与 [docs/status.md](../../../docs/status.md)。

> **历史阶段说明（2026-12-17 ZAP 收口审计）**：本文件记录 acpi202（DSDT 静态
> `GPU0`，无 UEFI ZAP 预加载）的作者机里程碑与指纹；仓库当前 `repro/uefi/`
> 快照、补丁与指纹已更新到 **acpi208（UEFI PAS/PIL ZAP + 动态 GPU0 SSDT）**，
> 见 [`woa-acpi208-gpu-zap.md`](woa-acpi208-gpu-zap.md)。复现当前固件请用
> [`../README.md`](../README.md) 的完整顺序；如需逐字节复现本阶段，请从本仓库
> git 历史（commit `09939a4`）取出当时的 `Dsdt.asl` 与补丁。


**状态：2026-12-17 上午实机验证。** 在 acpi201 基础上，acpi202 只在 DSDT
增加 `GPU0` 节点（`_HID="HMRG0830"`），Windows 11 Pro 26200 ARM64 即可
加载 Erhai 参考包 `qcom_gpu.sys`（26.12.4.137）：

- `ACPI\HMRG0830\0` Class=Display，Status=OK，Problem=None；
- `Win32_VideoController`：`Qualcomm Adreno 830`、`26.12.4.137`、
  `Status=OK`、**3840×2560 @ 119 Hz**；
- `dxdiag`：WDDM 3.1、DDI 11、Feature Levels `11_0,10_1,10_0,9_3,9_2,9_1`、
  Display Memory 7586 MB / Dedicated 64 MB；
- PowerShell P/Invoke `D3D11CreateDevice(DriverType=HARDWARE)` 返回
  `S_OK`、`FeatureLevel=0xB000`（11_0），硬件设备和即时上下文创建成功；
- 配套自写 `mojito_bl.sys`（KTZ8869A/B 双 I2C bit-bang）暴露
  `\Device\ErhaiBacklight` 兼容接口，Windows WMI 亮度可调：
  75% 默认，设 30% → `Code=702/Raw=351`，恢复到 75% →
  `Code=2567/Raw=1283`，主/副芯片 ACK 均成功、错误计数 0；重启后
  `mojito_bl`（System 启动）自动加载，GPU 与 75% 亮度保持。

> 验证边界：未测游戏/3DMark 基准、144 Hz/HDR/WGC、Iris 视频硬解与功耗；
> `qcom_gpu`/UMD/GPU 固件为参考包二进制，不随仓库分发。作者机此路径
> **未使用** UEFI ZAP/PIL 预加载，也未向 ESP 放 `gen80000_zap.mbn`；
> 仅靠静态 `GPU0` ACPI 节点即可启动，未来如遇不同驱动版本需再查 ZAP。

## 1. acpi202：GPU0 ACPI 节点

在 `mojitoProductPkg/AcpiTables/Dsdt.asl` 的 `Scope (\_SB)` 中插入
（位于 `KEY0` 与 `BTHU` 之间；源码已入
`repro/uefi/mojitoProductPkg/AcpiTables/Dsdt.asl`）：

```asl
Device (GPU0)
{
    Name (_HID, "HMRG0830")
    Name (_UID, 0)
    Name (_CCA, 1)
    Name (_S0W, 3)
    Method (_STA, 0, NotSerialized) { Return (0x0F) }

    Name (_CRS, ResourceTemplate ()
    {
        Memory32Fixed (ReadWrite, 0x03D00000, 0x000E0000)
        Interrupt (ResourceConsumer, Level, ActiveHigh, Shared) { 0x0000014C }
        Interrupt (ResourceConsumer, Level, ActiveHigh, Shared) { 0x00000150 }
        Interrupt (ResourceConsumer, Level, ActiveHigh, Shared) { 0x00000151 }
        Interrupt (ResourceConsumer, Level, ActiveHigh, Shared) { 0x000002C2 }
        Interrupt (ResourceConsumer, Level, ActiveHigh, Shared) { 0x000002C6 }
        Interrupt (ResourceConsumer, Level, ActiveHigh, Shared) { 0x000002C7 }
        Interrupt (ResourceConsumer, Level, ActiveHigh, Shared) { 0x00000073 }
    })
}
```

- 内存窗口 `0x03D00000/0x000E0000` 覆盖 SM8750 GPU（`0x3D00000`）、
  GMU（`0x3D6C000`）、GPUCC（`0x3D90000`）、CX_MISC（`0x3D9E000`）与
  Adreno SMMU（`0x3DA0000/0x40000`）。
- 7 个中断沿用同 SoC Erhai 参考 DSDT 的 GPU/GMU/SMMU GSI 集合；
  Linux `sm8750.dtsi` 中 GPU SPI 300→GSI 332(`0x14C`)、GMU SPI 304/305→
  GSI 336/337(`0x150`/`0x151`)，其余对应 GPU 子块/SMMU IRQ。
- Erhai 参考 DSDT 用 `Name (ZPRD, Zero)` + `_STA=ZPRD*0x0F`，并由其
  UEFI `WindowsBoot` 在加载 ZAP 后置 1；本机 acpi202 先采用无条件
  `_STA=0x0F`，实测 `qcom_gpu` 与 D3D11 可用，不需要预置 ZAP。
- `acpi202` 与 `acpi201` 的其它节点（`UFS0`/`TCH0`/`KEY0`/`BTHU`/`MMU0`/
  `UUPC`/`URS0`/`USB0`/`UFN0`）相同。

## 2. Windows GPU 驱动安装（qcom_gpu）

驱动/固件来自 Erhai/一加平板 2 Pro WOA 参考包
（`zlj857857-alt/onepluspad-2pro-woa @051f87a9` 说明的 `01_DriverPack.zip`，
本仓库不包含任何二进制）。完整步骤见
[`repro/woa/gpu/README.md`](../../woa/gpu/README.md)，要点：

1. 23 个驱动文件放同一目录（`qcom_gpu.inf/sys`、`a830_*`、`vulkan_freedreno*`、
   `freedreno_icd*.json`、`msvcp140/vcruntime140`、`gen80000_zap.mbn`、
   `vpu35_4v.mbn`）；`gen80000_gmu.bin`、`gen80000_sqe.fw`、
   `gen80000_aqe.fw` 复制到 `C:\Windows\System32\drivers\qcom-gpu\`。
2. 原始 `qcom_gpu.cat` 在本机 Windows 26200 上校验失败
   （`0xE000024B` / `-536870325`，与 `qcom_wlan` 同类旧 catalog 问题）：
   在 Windows 执行
   `New-FileCatalog -Path <pkg_gpu> -CatalogFilePath qcom_gpu_unsigned.cat -CatalogVersion 2.0`，
   复制回 Linux 后用本地测试证书重签：
   ```bash
   python3 repro/woa/wcn/src/sign_windows_cat.py \
     qcom_gpu_unsigned.cat qcom_gpu.cat /path/mjt.crt /path/mjt.key
   ```
   作者机重签后 catalog 9,605 B，
   sha256 `04d94d67a39e55bc5bbed82e2ca61cd8422fd57b6aed69d34f4e2b32a442b9a2`。
3. `Set-Date` 到当前 2026 年（RTC 每次开机可能回到 2024），然后
   `pnputil /add-driver C:\Windows\Temp\gpu202\pkg_gpu\qcom_gpu.inf /install`：
   作者机发布为 `oem8.inf`，绑定 `ACPI\HMRG0830\0`，服务 `qcom_gpu`
   Running（依赖 `qcom_smmu`，见 acpi201 阶段）。
4. 作者机参考哈希：`qcom_gpu.sys` 220,808 B / 26.12.4.137 /
   `72112edd644c54b598708288a9593ac6775c8dbe1e71bf83c292569aa20f4892`；
   `qcom_gpu.inf` `1557c5502d2cfb45845bb9dc911ec72972772f8810fbe9ce34ca052b464c0cba`；
   `gen80000_gmu.bin` `1ad8175e…`、`gen80000_sqe.fw` `9c8f009b…`、
   `gen80000_aqe.fw` `f04cb97e…`。

## 3. 显示与背光：`mojito_bl.sys`

面板由 UEFI SimpleFb / `qcom_gpu` 显示路径保持；Windows 侧亮度走
`qcom_gpu` 的 `DXGK_BRIGHTNESS_INTERFACE` → 打开
`\Device\ErhaiBacklight` → 发送 `IOCTL 0x22200C`（raw 0..2047）。
由于 Erhai 的 `erhai_bl.sys` 绑定 Erhai 双 KTZ8868 硬件，本机采用自写
`repro/woa/backlight/src/mojito_bl.c`：

- 硬件：KTZ8869A（i2c10，TLMM GPIO8 SDA / GPIO9 SCL，地址 0x11）与
  KTZ8869B（i2c11，GPIO12 SDA / GPIO13 SCL，地址 0x11）；TLMM 基址
  `0x0F100000`，直接 GPIO bit-bang（5 µs 延时），不写 PMIC/QUP/电源；
- 初始化序列（两芯片相同，来自 stock DTS `ktz,init-sequence`）：
  `0c 28, 0d 1e, 0e 1f, 09 99, 02 d2, 15 f5, 03 ed, 14 aa, 11 77, 08 77,
  04 0c, 05 65, 01 01`（默认亮度 1628/4095）；
- 亮度写：`REG 0x04 = code&0xF`、`REG 0x05 = (code>>4)&0xFF`、
  `REG 0x01 = code?1:0`；qcom_gpu 的 0..2047 raw 线性映射到 KTZ8869
  0..4095；
- 设备接口与 `erhai_bl.sys` 一致：`\Device\ErhaiBacklight` +
  `\DosDevices\ErhaiBacklight`；IOCTL `0x222004`（百分比 0..100 设置）、
  `0x222008`（取 raw）、`0x22200C`（raw 0..2047 设置）。
- 构建/安装见 [`repro/woa/backlight/README.md`](../../woa/backlight/README.md)。
  无需 INF：`sc create mojito_bl type= kernel start= system
  binPath= C:\Windows\System32\drivers\mojito_bl.sys`，测试签名 `.sys`。
- 状态键 `HKLM\SYSTEM\CurrentControlSet\Services\mojito_bl\Status`：
  `Stage=259`、`PrimaryOk=1`、`SecondaryOk=1`、`PrimaryErrors=0`、
  `SecondaryErrors=0`、`Code/Raw/LastReg/LastVal`。
- 实测：WMI `WmiMonitorBrightness` 75% → 设 30%（`Code=702`,
  `Raw=351`）→ 设 75%（`Code=2567`, `Raw=1283`）；重启后服务为
  System 自动加载，GPU PnP OK、`Win32_VideoController` 仍为 Adreno 830
  3840×2560@119、WMI 亮度 75%。

## 4. 指纹（acpi202）

| 产物 | 大小 | sha256 |
|---|---:|---|
| `SILICIUM_UEFI.fd`（product FD） | 3,145,728 B | `25b248d53c3d9aa86581c3c88b6bd0bcf086bad2332379fa0031744cc905bfba` |
| 合体 BOOT target=1（seq=202） | 100,663,296 B | `e6ad880c7c536c1efd002819aa25aaa8d6bbf4a3d54ad1ef3744a9c32a3ae420` |
| 合体 BOOT 零请求页 | 100,663,296 B | `52dae6710f35d7fb8b088c2c0eefcf4acc0ac03aa7329915f69f68eeeb179f12` |
| `mojito_bl.c`（公开快照） | — | `71d537997594743244d5d025ee53019ae6603de53ef9708a8f1c43be8cd33744` |
| `mojito_bl.sys`（作者机构建） | 11,280 B | `cf767cef417db13272b64a0592aaf27e306c240f8985dd6a50bbb5c82bf738e7` |

- acpi202 写入 `boot_a` 前备份：作者机
  `private/analysis/before_acpi202_boot_a.img` = acpi201 target1
  `26a2205240bdaf794a003b8e4112b6ca9c9f16c9cd99651710745520d1ea05d2`；
  EDL 写后回读哈希与 target1 一致。
- 当时设备 `boot_a` = acpi202 target1（请求页 target=1，默认
  UEFI/Windows）。

## 5. 复现步骤（固件）

前置：完成 [`../README.md`](../README.md) 的干净构建链（acpi202 快照已
包含 `GPU0`；`mojitoProductPkg/AcpiTables/Dsdt.asl` 直接复制即可）。
若从 acpi201 树升级，只需在 `Dsdt.asl` 加入上面的 `GPU0` 节点后运行
`DeviceBuild.py build`：

```bash
SUN=/path/to/Project-SunUEFI
MU=$SUN/upstream/Mu-Silicium
P=$MU/Platforms/Xiaomi/mojitoProductPkg
export PATH=$SUN/build/host-tools/usr/bin:$SUN/.venv/bin:$PATH
cd "$P" && "$SUN/.venv/bin/python" DeviceBuild.py build
cp -a "$MU/Build/mojitoProductPkg/DEBUG_CLANGPDB/FV/SILICIUM_UEFI.fd" \
      private/analysis/fd_acpi202.bin
cd "$YARP"
python3 tools/mojito_boot_combined.py \
  --fd private/analysis/fd_acpi202.bin \
  --out private/analysis/wrapped_boot_dual2_acpi202_zero.img
python3 - <<'PY'
import struct
p='private/analysis/wrapped_boot_dual2_acpi202_zero.img'
d=bytearray(open(p,'rb').read()); o=37556224
d[o:o+16]=b'\0'*16
open('private/analysis/wrapped_boot_dual2_acpi202_zero.img','wb').write(d)
d[o:o+16]=b'MOJREQ1\0'+struct.pack('<II',1,202)
open('private/analysis/wrapped_boot_dual2_acpi202_target1.img','wb').write(d)
PY
tools/edl.sh r boot_a /abs/path/before_acpi202_boot_a.img --lun=4   # 先备份
tools/edl.sh w boot_a /abs/path/wrapped_boot_dual2_acpi202_target1.img --lun=4
tools/edl.sh r boot_a /tmp/verify202.img --lun=4 && sha256sum /tmp/verify202.img
tools/edl.sh reset
```

Windows 侧再按 `repro/woa/gpu/README.md` 安装 `qcom_gpu` 与
`repro/woa/backlight/README.md` 构建/启动 `mojito_bl` 即可。

## 6. 排错

- **`ACPI\HMRG0830\0` 不存在**：确认刷入 acpi202 target1；ACPI 表没有重新
  编译可 `grep HMRG0830` 检查 `Dsdt.asl` 并清 `Build/mojitoProductPkg` 重编。
- **`qcom_gpu` 安装失败签名/哈希错误**：重签 catalog（见上）；`Set-Date`
  到 2026 年；确认 23 文件齐全。
- **GPU 服务启动失败/黑屏**：确认 `qcom_smmu` Running（acpi201）；不要用
  实验版 138；必要时 EDL 刷回 `before_acpi202_boot_a.img`（acpi201）或
  `before_acpi201_boot_a.img`（acpi200）。
- **亮度 WMI 无效**：`sc query mojito_bl` 是否 Running；`Status` 看
  `PrimaryOk/SecondaryOk`；`LastReg/LastVal` 看最后写寄存器；若 qcom_gpu
  启动早于 mojito_bl，重启 GPU 设备或 Windows。
- **背光不亮/全黑**：把亮度设回 75%（`WmiSetBrightness`）；`sc stop
  mojito_bl` 可卸载并恢复 GPIO 原配置（不碰 PMIC/显示供电）。
