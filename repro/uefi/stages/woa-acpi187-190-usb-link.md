# WOA acpi187–acpi190：Windows USB 设备模式 PC 直连、离线管理员修复与维护 helper
> 阶段索引与当前状态见 [README](README.md) 与 [docs/status.md](../../../docs/status.md)。

> **历史阶段说明（2026-12-17 审计；2027-01-01 同步）**：本文件是当时阶段的记录与作者机指纹；
> cleanroom 基线为 **acpi221**；当前仓库额外包含 acpi228 `EbsMarkerDxe` 与 acpi229
> WCN0 中断/Pptt（见 [`woa-acpi228-ebs-diag.md`](woa-acpi228-ebs-diag.md)、
> [`woa-acpi229-wlan-irq.md`](woa-acpi229-wlan-irq.md)）。复现当前固件请用
> [`../README.md`](../README.md) 的完整顺序；如需逐字节复现本阶段，请从本仓库
> git 历史取出当时的 `Dsdt.asl`/源码快照与补丁（例如
> `git log -- repro/uefi/mojitoProductPkg/AcpiTables/Dsdt.asl`）。


**状态：2026-12-16 深夜实机验证。** 本阶段先修复了 USB host 交接的
SimpleInit 旁路（acpi187，Windows 设备管理器 Code 43 消失），随后按用户
优先级转向 **Windows 通过 USB 与宿主机实时通信**：acpi189 在 DSDT 建立
`URS0` 双角色控制器与 `UFN0` 功能子设备，`MojitoLink` 服务切
`RoleSwitchMode=2` 并打开 `GenericUsbFn`；acpi190 修正 UEFI 交接，保留
DWC3 device 状态到 EBS 后再 fence，主机成功枚举
`1209:8752 Generic mojito Windows link`，可通过 `SYSTEM` shell 与分块文件
读写远程管理 Windows。同期离线修复了 `mojito` 账号的管理员组成员关系，
并扩展维护型 WinPE helper 安装链接服务、采集诊断和复制日志。

说明：用户明确表示在有 USB 扩展坞之前不需要 USB host 鼠标（可先用蓝牙
键鼠过渡），当前阶段把 USB 控制器用于 PC 直连调试通道。acpi187 的 host
交接代码保留在固件中但已被 acpi190 的 UFN 分支取代。

## 1. acpi187：SimpleInit `PrepareBoot` 钩子 + USB host 交接

### 问题

SimpleInit 扫描 ESP 后直接 `LoadImage` `/EFI/Microsoft/Boot/bootmgfw.efi`，
绕过 ProductCore 的 `PrepareInstalledSystem`，导致产品固件针对 Windows 的
USB 控制器交接钩子从未执行；Windows 的 xHCI 控制器因此报 Code 43。

### Runtime protocol rev 5 + SimpleInit 调用

- `uefi/core/Protocol/PianoProductRuntime.h`：`PIANO_PRODUCT_RUNTIME_REVISION`
  4 → 5；协议结构末尾增加：
  ```c
  EFI_STATUS (EFIAPI *PrepareBoot)(PIANO_PRODUCT_RUNTIME_PROTOCOL *This,
                                   CONST EFI_DEVICE_PATH_PROTOCOL *Path);
  ```
- `uefi/core/boot/PianoBootPolicy.c`：实现 `PrepareBoot`（要求 APP TPL、
  未 retired/servicesLost；调用 `PianoUsbControllerDiagMarker("prepareboot_enter")`
  后调用 `PianoUsbControllerServicePrepareBoot(Path)`），加入 `mRuntime`；
  同时 `uefi/core/usb/PianoUsbService.h` 增加
  `PianoUsbControllerDiagMarker(CONST CHAR8 *Tag)`。
- pump lib：`PianoProductPumpLib.h/.c` 增加 `PianoProductPrepareBoot` 包装，
  `PianoProductPumpLibNull.c` 返回 `EFI_SUCCESS`。
- `tools/prepare_product_ui.py`：给 SimpleInit `src/boot/efi.c` 注入
  `#include<Library/PianoProductPumpLib.h>`，并在 `LoadImage(dp)` 前调用：
  ```c
  if (PianoProductRebootManaged()) {
    EFI_STATUS ProductStatus = PianoProductPrepareBoot(dp);
    if (EFI_ERROR(ProductStatus))
      tlog_warn("product prepare boot failed: %s", efi_status_to_string(ProductStatus));
  }
  ```
- `tools/simpleinit_build_identity.py`：把 `upstream/simple-init/src/boot/efi.c`
  加入 `PRODUCT_NAVIGATION_SOURCES`，避免 seal 校验与 UI hook 重建不一致。

补丁：`repro/uefi/patches/woa-simpleinit-prepare-boot.patch`（在 SunUEFI
根目录 `git apply`）。

重建后的 SimpleInit / APP 载荷：

| 产物 | 大小 | sha256 |
|---|---:|---|
| `artifacts/simpleinit/product/SimpleInit.efi` | 26,828,800 B | `97fe5022e3f2165e82ba2eae248e6b9854b9bd7bbaf30d8bc0af05bc2bf6368b` |
| `mojito_product_app_payload.bin`（APPv1） | 26,828,864 B | `a67771dee10321f274bd9f6578e910d7c44cb291c1631a448f3566e2cbe79619` |

`mojito_product_prepare.py` 由新 SimpleInit 重新生成
`PianoProductSimpleInitDigest.h`，再构建 FD。

### USB host 交接（acpi187，历史）

- `PianoUsbHost.c/.h` 增加 `PianoUsbHostStartForWindows(Device)`：复用
  `Program/Inspect` 做轻量 DWC3 host 寄存器编程，但不发布 PCI I/O/不绑定
  UEFI xHCI/USB 栈，让 Windows USBXHCI 重新复位接管。
- USB0 SMMU CB 在退出前切成 S1-off identity（`CBAR=0x1F000`、
  `CBA2R=1`、`SCTLR=0`），使 Windows 物理 DMA 可用。
- 该版本 DSDT 的 `USB0` 是 `PNP0D10`；实机确认 Windows 设备管理器 Code 43
  消失。随后因转向设备模式 UFN 通信，acpi189 重写了 DSDT 与 ProductCore
  Windows 分支。

## 2. acpi189 / acpi190：双角色 URS0 + UFN0 与 DWC3 保留交接

### acpi189：DSDT 双角色节点

`repro/uefi/mojitoProductPkg/AcpiTables/Dsdt.asl`（本阶段当时即 acpi190 快照；当前快照已到 acpi228，cleanroom 基线 acpi221）
在 `\_SB` 增加：

```asl
Device (UUPC)                 // PNP0A05 容器，_UID "Mojito USB _UPC Container"
                              // UPCC = Package(4){0xFF, 0x09, 0, 0}
Device (URS0)
{
    Name (_HID, "QCOM0C8B")
    Name (_CID, Package(2) { "PNP0CA1", "QCOMFFE1" })
    Name (_UID, Zero)
    Name (_CCA, One)
    Name (_PLD, Package(1) { ToPLD(...) })
    Method (_STA, 0) { Return (0x0F) }
    Name (_CRS, ResourceTemplate () { Memory32Fixed (ReadWrite, 0x0A600000, 0x00100000) })

    Device (USB0)             // _ADR 0（xHCI host 角色）
    {
        Name (_ADR, Zero)
        Name (_S0W, 0x03)
        Method (_STA) { Return (0x0F) }
        Method (_UPC) { Return (\_SB.UUPC.UPCC) }
        Name (_CRS, ResourceTemplate () {
            Interrupt(ResourceConsumer, Level, ActiveHigh, Shared) { 0x0A5 }
            Interrupt(ResourceConsumer, Level, ActiveHigh, SharedAndWake) { 0x0A2 }
            Interrupt(ResourceConsumer, Level, ActiveHigh, SharedAndWake) { 0x31A }
            Interrupt(ResourceConsumer, Edge, ActiveHigh, SharedAndWake) { 0x318 }
            Interrupt(ResourceConsumer, Edge, ActiveHigh, SharedAndWake) { 0x317 }
        })
        Method (_DSM, 4, Serialized) { ... ToUUID("ce2ee385-00e6-48cb-9f05-2edb927c4899")
            // func0 返回 0x1D，func4 返回 0x02
        }
    }

    Device (UFN0)             // _ADR 1（USB function 角色）
    {
        Name (_ADR, One)
        Name (_S0W, 0x03)
        Method (_STA) { Return (0x0F) }
        Method (_UPC) { Return (\_SB.UUPC.UPCC) }
        Name (_CRS, ResourceTemplate () {
            Interrupt(ResourceConsumer, Level, ActiveHigh, Shared) { 0x0A5 }
            Interrupt(ResourceConsumer, Level, ActiveHigh, SharedAndWake) { 0x0A2 }
        })
        Method (_DSM, 4, Serialized) {
            // fe56cfeb-49d5-4378-a8a2-2978dbe54ad2 func1 -> 0x20
            // 18de299f-9476-4fc9-b43b-8aeb713ed751 func1 -> 0x39
            // 732b85d5-b7a7-4a1b-9ba0-4bbd00ffd511 func9 -> 0x02
        }
    }
}
```

Windows 上 `ACPI\QCOM0C8B\0` 绑定 `urssynopsys.inf` +
`qcursext.inf`（设备管理器显示 `Synopsys USB 3.0 Dual-Role Controller` 及
host 子设备）；`MojitoLink` 默认 `RoleSwitchMode=1`（host），服务改为
`2`（function）并重启 URS 后 `ufxsynopsys` 创建 `GenericUsbFn` 接口。

### acpi189 失败：过早停止 UEFI DWC3 device service

acpi189 的 `PianoUsbControllerServicePrepareBoot` Windows 分支先调用
`RoleStopDevice()`（`PianoDwc3ServiceStop`），恢复 GCTL/DCFG/
GUSB2PHYCFG/USB3PIPECTL 等寄存器并停掉 DWC3 device 控制器。实机
`mojito_link.log` 显示服务找到并激活接口，但 `TRANSFER_OUT` 立即返回
Windows error 170（`ERROR_BUSY`），日志反复
`activated -> rx err=170 -> link loop exit`；主机始终看不到 `1209:8752`。

### acpi190：保留 Live DWC3 状态到 EBS

ProductCore `PianoUsbController.c` Windows/UEFN 分支改为：

```c
BOOLEAN IsWinPath = PathLooksLikeWindows(Path);
BOOLEAN IsLinuxPath = PathLooksLikeLinux(Path);
if (IsWinPath || !IsLinuxPath) {
    // 不停止 device service；保留寄存器/时钟/PHY，冻结 RolePoll
    mRole.BootingFromHost = TRUE;
    mUsbHostForWindows = TRUE;
    // WriteUsbDiag: stage=prepareboot ufn=1 retain=1 ...
    return EFI_SUCCESS;
}
```

- 路径识别：`PathLooksLikeWindows` 匹配 file path 中 `Microsoft` 或
  `bootmgfw`；`PathLooksLikeLinux` 匹配 `BOOTAA64` / `.linux` /
  `SimpleInit`。
- EBS `ServiceExit` 顺序改为：
  1. `PianoUsbHostFenceExit()`
  2. `PianoDwc3ServiceFenceExit()`（halt DWC3）
  3. `UsbSmmuIdentityForExit()`（USB0 owned SMMU CB = S1-off identity：
     `CBAR=0x1F000`、`CBA2R=1`、`SCTLR=0`，沿用 UFS acpi178/181 配方）
- 启动时 `PianoUsbControllerServiceStart` 写 `stage=service_start` 诊断；
  `PianoUsbControllerDiagMarker` 依次追加 `stage=...` 到 persist
  `\sunuefi\usbdiag.txt`（最佳努力）。

实机结果：acpi190 启动 Windows 后，宿主机 `lsusb` 看到
`ID 1209:8752 Generic mojito Windows link`，`MojitoLink` 服务日志
`service running -> usbfn configured -> role 2 set -> initial restart URS ->
initial restart done -> interface found -> activated`，`ping`/`exec` 可用。

### 构建与固件指纹

产品侧补丁：`repro/uefi/patches/woa-usb-ufn-handoff.patch`（对
`Platforms/Xiaomi/mojitoProductPkg/Applications/ProductCore/` 的
`PianoUsbController.c`、`PianoUsbHost.c/.h`；在
`mojito_product_prepare.py` 生成产品包之后、`DeviceBuild.py` 之前于
`Mu-Silicium` 根目录 `patch -p1`）。DSDT 直接用
`repro/uefi/mojitoProductPkg/AcpiTables/Dsdt.asl` 快照。

```bash
# 1) SunUEFI 侧 runtime / SimpleInit hook
git -C "$SUN" apply /path/to/repro/uefi/patches/woa-simpleinit-prepare-boot.patch
# 2) 重新生成 SimpleInit / 产品包（脚本自动写入 digest header）
#    ... prepare_simpleinit / prepare_product / prepare_product_ui / mojito_product_prepare.py
# 3) 用新 digest 重建 SimpleInit / APP 后再放入本次 DSDT 与产品 USB 补丁
cd "$MU" && patch -p1 < /path/to/repro/uefi/patches/woa-usb-ufn-handoff.patch
cp /path/to/repro/uefi/mojitoProductPkg/AcpiTables/Dsdt.asl \
   "$MU/Platforms/Xiaomi/mojitoProductPkg/AcpiTables/Dsdt.asl"
# 4) DeviceBuild.py build + mojito_boot_combined.py + 请求页 seq
```

| 阶段 | FD sha256（3,145,728 B） | 合体 BOOT target=1（seq） | 合体零请求页 |
|---|---|---|---|
| acpi187 | `502a39173c666f433aa88c715b80f806425aa63353b67e8a2d8b072f15cdeff2` | `5246be2e59f7e5b3ae8e9c94c1d8ce7ec3a9ba43b413090d64db79c2f3793d2e`（187） | `71774fca0eccfbfa69b02c7c5fc2491c507d6b7435f4ec0f85161fa8b92c3ab7` |
| acpi189 | `5f66b7c0511e152a932fc257c8e38a6fa53f10d32826560851a17127e12a435f` | `86ebf4c321324c2c0064fd959dd392370d888e8f068fa09f3866edc20fbccd6c`（189） | `def5db96363b2242409696d68ae7d386a8f390b92a6c4eaec5032919b96911ac` |
| acpi190 | `944bdaa33f781064a18d45a96187d1f992fcea51e4fcde7eab26dd98c0055150` | `3c36cbab869bc7f14f8b05ab74973b8b47ef56935414dd65ba6da48bdef2251f`（190） | `06beeb04c4e6f403a72ddcecf9acd62bc974891be437869a5bb166435e585bb4` |

- 写入前 `boot_a` 备份位于作者机 `private/analysis/`：
  `before_acpi189_boot_a.img`（sha256 `5246be2e…`，即 acpi187 镜像）、
  `before_acpi190_boot_a.img`（sha256 `86ebf4c3…`，即 acpi189 镜像）。
- 本阶段结束时设备 `boot_a` = acpi190 target1（seq=190），请求页 target=1
  （UEFI/Windows 默认）。

## 3. Windows 侧：MojitoLink 服务与宿主机客户端

服务 `mojito_link.c`、客户端 `mojitolink.py` 与完整协议/构建/使用说明见
[`repro/woa/link/README.md`](../../woa/link/README.md)。

要点：

- `VID 1209 / PID 8752`，`GenericUsbFn` vendor-specific 接口，bulk IN
  `0x81` / OUT `0x01`（512 B）。
- RPC：`ping`（1）、`exec`（2，`cmd.exe /c` 以 SYSTEM 身份，120 s 超时、
  输出上限约 60 KB）、`readfile`（3，分段读）、`writefile`（4，分块
  写，offset=0 创建/覆盖、offset>0 定位写入）。
- 服务日志 `C:\Windows\Temp\mojito_link.log`；维护 helper
  `DumpLinkState()` 会复制到 ESP `\mjtlog\link_prev.log`。
- 宿主机 udev 规则（普通用户免 root）：
  ```
  SUBSYSTEM=="usb", ATTRS{idVendor}=="1209", ATTRS{idProduct}=="8752", MODE="0666"
  ```
- 实测修复：旧版服务 `ReadFileCmd` 从 Rx 缓冲读取非 NUL 结尾路径导致
  Windows error 2/3；新版按 `len-8` 截断并补 NUL，并支持分块写。
  2026-12-16 深夜实机验证：`ping -> mojito-link`、`exec whoami ->
  nt authority\system`、`read C:\Windows\Temp\mojito_link.log` 6411 B 成功、
  23 B 文本与 139,500 B 二进制写入后回读 `cmp` 一致。
- 服务二进制实测 sha256
  `576fadbdf3911347d0dc873a7b307b1ce4800224daf48234d672fe92d1fb41bf`
  （20,480 B）；在线升级可用计划任务执行 `taskkill` + `copy` + `sc start`
  （见链接 README，避免在服务自己的子进程里终止自身造成死锁）。

## 4. 离线修复 `mojito` 管理员组成员

用户反馈 Windows 登录后 `whoami /groups` 不在
`BUILTIN\Administrators`，设备管理器提示不是管理员。维护 helper
`FixAdminOffline()` 在 WinPE 离线直接改 SAM hive（不改密码）：

1. 复制 `W:\Windows\System32\config\SAM` 到 ESP `\mjtlog\SAM.bak` 备份；
2. `RegLoadKey` 到 `HKLM\MJTSAM`，注意加载后的根键是
   `MJTSAM\SAM\Domains\...`；获取 `SeBackupPrivilege` /
   `SeRestorePrivilege`；
3. `SAM\Domains\Account\Users\Names\mojito` 的默认值（空名称）**type 字段**
   存放 RID（`0x3e8` = 1000），data 为空/零；读取 RID；
4. 从 `SAM\Domains\Account\V` 尾部 12 字节取域 SID 的 3 个 DWORD，拼出用户
   SID `S-1-5-21-<d1>-<d2>-<d3>-<RID>`；
5. **两处都要改**（缺一不可）：
   - `SAM\Domains\Builtin\Aliases\00000220`（Administrators）的 `C` 值
     追加 28 字节 SID 成员项，并将 `UserCount`（偏移 48）加 1；
   - 创建/写入
     `SAM\Domains\Builtin\Aliases\Members\S-1-5-21-<域名>\<RID8hex>`
     默认值：**REG_SZ** 类型但数据为 4 字节小端 DWORD `0x220`；
6. 卸载后重新加载 SAM 校验两处均存在；失败则自动从 `SAM.bak` 还原，
   日志写 ESP `\mjtlog\adminfix.txt`。

验证：用户确认“管理员好了”；随后经 USB link 远程
`whoami /groups | findstr /i Administrators` 显示
`BUILTIN\Administrators ... Enabled`。

## 5. 维护型 WinPE helper 扩展

`repro/woa/ufs-winpe/src/mjt_init.c`（`MJT_MAINT=1`）在原有维护流程上
增加：

- `OfflineConfigureLink()`：加载安装系统 SYSTEM hive（`MJTSYS`），写
  `ControlSet001\Services\MojitoLink`（ImagePath
  `C:\Windows\System32\mojito_link.exe`、Type 0x10、Start 2、ErrorControl 1、
  ObjectName LocalSystem）、`Control\USBFN`（VID/PID/bcd/字符串/
  `CurrentConfiguration=MojitoLink`、`Default`、`Configurations\Default|MojitoLink`
  的 InterfaceList=`GenericUsbFn`、`Interfaces\GenericUsbFn` 的 GUID 与
  端点描述符）、`Enum\ACPI\QCOM0C8B\0\Device Parameters\RoleSwitchMode=2`。
- `DumpLinkState()`：`CreateDirectoryW(S:\mjtlog)` 后写
  `linkstate.txt`（服务键、RoleSwitchMode、USBFN 值），复制
  `C:\Windows\Temp\mojito_link.log` → `S:\mjtlog\link_prev.log`、
  `System.evtx`、`setupapi.dev.log`。
- 复制 `X:\Windows\System32\mjt\mojito_link.exe` 到
  `W:\Windows\System32\mojito_link.exe`；维护弹框/`maint.txt` 增加
  `linkcopy`、`linksvc` 结果与日志尾。
- `OfflineMaint()` 顺序：分配盘符 → `DumpLinkState()` →
  `FixAdminOffline()` → 复制链接服务并配置 → 复制/安装按键驱动 →
  证书/BCD/GPT 校验 → 显示 `mjt maint ...` 并重启。不改 21 号分区数据。

构建与打包同 acpi183（`EXTRA_CFLAGS="-DMJT_MAINT=1"`）；当前源码快照
sha256 `6aa971a5d08a8c08bed8df83767fa6d308e7fe6f4ea4470541e8f5547dff488a`。
作者机最近构建 `mjt_maint_admin.exe` 108,032 B，
sha256 `0c8a001ab14578419507b1152cb94ced7595baf23b59d48c341be5b3a8c8bb88`；
已刷诊断 ESP `esp_maint_diag2.img` 1 GiB，
sha256 `faa180a8eb938a1be5c8800607dfa01dae4e5848516b892c06b1b3b0d77e756f`
（对应 WIM `boot_winpe_maint_diag2.wim` 655,888,333 B，
`9aacaca67794480d23662e0dde8296bc8f813d0796940b9e747d6af63bf43f5b`；
该 ESP 内的 helper 早于 `DumpLinkState` 目录修复，后续需要时用最新源码
重建 WIM/ESP 即可）。

## 6. 实机时间线与验证

1. acpi187：SimpleInit 调 `PrepareBoot`，USB host 交接生效，用户照片确认
   Code 43 消失。
2. 用户明确优先 USB 与 PC 通信（不急于 USB host 鼠标，蓝牙可过渡键鼠）。
3. acpi189：DSDT 加 URS0/UFN0，`MojitoLink` 服务跑起来并激活接口，但
   `TRANSFER_OUT` 返回 error 170；通过 ESP 诊断日志确认
   RoleSwitchMode=2、USBFN 配置、urssynopsys 绑定均正确，定位为 UEFI
   提前 `RoleStopDevice()` 破坏 DWC3 状态。
4. acpi190：保留 DWC3 状态到 EBS；重启 Windows 后宿主机枚举
   `1209:8752`，`ping`/`exec` 立即可用；同时离线 SAM 修复生效，`mojito`
   成为管理员（用户确认 + `whoami /groups` 远端验证）。
5. 升级 `mojito_link.exe` 到修复 `read`/`write` 的新版（经旧协议上传新
   exe 与批处理，再由 SYSTEM 计划任务 `taskkill`/`copy`/`sc start`），
   验证日志读取、文本写入与 139,500 B 分块读写校验。
6. 本阶段结束时设备状态：acpi190 + Windows 11 Pro 26200 桌面；
   USB link 正常；当时无音频端点/正式 GPU/显示/Wi-Fi/蓝牙/电池驱动。
   **后续更新**：Wi‑Fi/蓝牙已由 acpi191–acpi201 打通，见
   [`woa-acpi191-201-wcn-pcie.md`](woa-acpi191-201-wcn-pcie.md)。

## 7. 排错速查

- **Windows 看不到 `1209:8752`**：先看 `C:\Windows\Temp\mojito_link.log`
  是否 `service running`；若 `rx err=170` 循环，确认固件是 acpi190（不是
  acpi189）；若服务未运行，检查 `ImagePath` 与 `sc query MojitoLink`。
- **`exec`/文件操作超时或 Overflow**：客户端需缓冲 64 KiB 读取与正确帧
  切分；不要在每次打开时强制 `set_configuration()`；确认 udev 权限。
- **读文件失败 error 2/3**：部署新版服务（按 payload 长度截断路径并补
  NUL）；旧版服务只能用于 ping/exec/旧格式写。
- **写入后读回不一致**：新版客户端分块大小 = 56,000 - 4 - path - 1，
  检查服务返回的 `written` 是否等于本块长度。
- **维护 helper 提示 `adminfix` 失败**：看 ESP `\mjtlog\adminfix.txt`，
  确认 SAM 结构（Names 默认值 type=RID、Alias C 末项与 Members 映射都
  存在）；失败会自动还原 `SAM.bak`。
- **UEFI 侧诊断**：`persist` 分区 `\sunuefi\usbdiag.txt` 记录
  `stage=service_start`/`stage=prepareboot ... retain=1` 等；如文件写入
  未出现，优先检查 Windows 实际行为与服务日志。

## 8. 后续

- 蓝牙键鼠配对（`nxbt` HCI 已通，见 acpi191–201 阶段）；正式音频
  （WCD9390 + 6× AW88461 + ADSP）、GPU/显示与亮度、电池/充电、传感器/相机。
  Wi‑Fi（WCN7861/PCIe0）已由 acpi192–acpi201 打通。
- 利用 USB link 做增量迭代：经维护 helper 或在线更新服务/驱动、远程
  抓日志与事件，无需重复 EDL；需要重刷固件时再回 EDL 通道。
- 若后续接扩展坞需要 USB host 模式，可基于 `RoleSwitchMode=1` 与
  acpi187 的 host 交接代码继续完善（当前不阻塞主线）。