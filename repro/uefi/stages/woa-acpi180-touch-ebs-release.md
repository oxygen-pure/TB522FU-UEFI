# WOA 阶段存档：acpi180 —— 恢复 UEFI 触摸并通过 EBS 通知释放 GPI
> 阶段索引与当前状态见 [README](README.md) 与 [docs/status.md](../../../docs/status.md)。

> **历史阶段说明（2026-12-17 审计；2027-01-01 同步）**：本文件是当时阶段的记录与作者机指纹；
> cleanroom 基线为 **acpi221**；当前仓库额外包含 acpi228 `EbsMarkerDxe` 与 acpi229
> WCN0 中断/Pptt（见 [`woa-acpi228-ebs-diag.md`](woa-acpi228-ebs-diag.md)、
> [`woa-acpi229-wlan-irq.md`](woa-acpi229-wlan-irq.md)）。复现当前固件请用
> [`../README.md`](../README.md) 的完整顺序；如需逐字节复现本阶段，请从本仓库
> git 历史取出当时的 `Dsdt.asl`/源码快照与补丁（例如
> `git log -- repro/uefi/mojitoProductPkg/AcpiTables/Dsdt.asl`）。


日期：2026-12-16 下午
状态：**已验证** —— acpi180 启动后 UEFI SimpleInit 菜单触摸正常，启动 Fedora
后 `nt36536` 触摸也正常（用户实机确认）。

## 背景

acpi175–acpi178 固件包含 SunUEFI ProductCore 的 UEFI 触摸服务
（`PianoTouchStart`/`PianoTouchPump` + `PianoGeniSpiGpi`）。SimpleInit
菜单的 **直接 EFI/UKI 启动**（`simple-init/src/boot/efi.c` 的
`run_boot_efi` 直接 `LoadImage`/`StartImage`）不经过 ProductCore 的
`PianoStartBootOption`/`PianoProductOwnersRetire`，因此 `PianoTouchStop`
不会执行；退出固件时 GPI instance 1 的 ch0/ch1/event 仍处于 allocated，
Linux `gpi` 的 `EV ALLOCATE` 超时 → GENI SPI 无 DMA → `nt36536` 触摸失效。
完整证据与寄存器状态见
[`woa-acpi179-touch-gpi-handoff.md`](woa-acpi179-touch-gpi-handoff.md)。

acpi179 的过渡修复直接在 `PianoProductCore.c` 禁用 UEFI 触摸，虽能恢复
Fedora 触摸，但 UEFI SimpleInit 菜单变成纯按键操作（用户曾因此停在 UEFI
界面）。acpi180 保留 UEFI 触摸，并在 **ExitBootServices 通知** 中用纯 MMIO
清理 GPI，覆盖 SimpleInit 直接启动 EFI/UKI 的路径。

## 改动

在 acpi178 的产品树（**不应用** acpi179 的 `woa-disable-uefi-touch.patch`）
上叠加 `repro/uefi/patches/woa-touch-ebs-release.patch`，修改 3 个文件：

### 1. `ProductCore/MojitoTouchProbe.c`

- 引入 `<Guid/EventGroup.h>`，新增 `STATIC EFI_EVENT mTouchExitEvent`；
- `PianoTouchStart()` 在完成 FDT/定时器检查后、置 `mSvc.Started = TRUE`
  之前创建 EBS 通知：
  `gBS->CreateEventEx(EVT_NOTIFY_SIGNAL, TPL_NOTIFY, TouchExitFence, NULL,
  &gEfiEventExitBootServicesGuid, &mTouchExitEvent)`；
- 新增 `TouchExitFence()`：若 `mSpi.Started` 且存在 Open/ChannelAllocated/
  EventAllocated/ChannelStarted/SavedCount/SeSavedCount 中的任一状态，则调用
  `PianoGeniSpiGpiShutdown(&mSpi)`；随后令 `mSvc.Started = FALSE`、
  `mSvc.Unavailable = TRUE`。

正常 ProductCore owner retirement 路径仍走 `PianoTouchStop()` →
`PianoGeniSpiGpiClose()` 的完整清理；此时所有标志已清空，EBS 回调成为
no-op。

### 2. `ProductCore/PianoGeniSpiGpi.c/.h`

新增 `VOID PianoGeniSpiGpiShutdown(PIANO_SPI_GPI *S)`，仅做 MMIO 级释放：

1. 对 `ChannelStarted[0/1]` 发 stop 命令（opcode 2，期望 state 3）；
2. 若 `SerialChanged`，按 `StopSerial` 的序列停止 SE4；
3. 对 `ChannelAllocated[0/1]` 依次发 reset(9) + dealloc(10)；
4. 对 `EventAllocated` 依次发 reset(9) + dealloc(10)；
5. 按保存顺序逆序恢复 `SeSaved[]` 和 `Saved[]` 寄存器；
6. 清除 `Open`/`Started` 标志。

**不调用** boot services、`PianoDmaFree`、`PianoOwnedSmmuClose`：EBS 通知
运行在 TPL_NOTIFY，释放内存/关闭 SMMU 域不是此处的安全操作；DMA 缓冲和
SMMU 路由留给操作系统回收/重新配置（Linux 正常启动后由 `gpi`/IOMMU 接管）。

## 构建

```bash
SUN=/path/to/Project-SunUEFI
MU=$SUN/upstream/Mu-Silicium
KIT=/path/to/TB522FU-UEFI

# 在 mojito_product_prepare.py 生成产品包、acpi175/177/178 改动之后：
cd "$MU" && patch -p1 < "$KIT/repro/uefi/patches/woa-touch-ebs-release.patch"

export PATH=$SUN/build/host-tools/usr/bin:$SUN/.venv/bin:$PATH
cd "$MU/Platforms/Xiaomi/mojitoProductPkg"
"$SUN/.venv/bin/python" DeviceBuild.py build
# 产物: $MU/Build/mojitoProductPkg/DEBUG_CLANGPDB/FV/SILICIUM_UEFI.fd
```

合体镜像与请求页（seq=180,target=1，作者机在 YARP 根目录执行）：

```bash
cd /path/to/YARP
python3 tools/mojito_boot_combined.py \
  --fd "$MU/Build/mojitoProductPkg/DEBUG_CLANGPDB/FV/SILICIUM_UEFI.fd" \
  --out private/analysis/wrapped_boot_dual2_acpi180.img
python3 - <<'PY'
import struct
p='private/analysis/wrapped_boot_dual2_acpi180.img'
d=bytearray(open(p,'rb').read()); o=37556224
d[o:o+16]=b'MOJREQ1\x00'+struct.pack('<II',1,180)
open(p,'wb').write(d)
PY
```

只刷 `boot_a`（EDL LUN4），整分区回读校验：

```bash
tools/edl.sh w boot_a --lun=4 /abs/path/wrapped_boot_dual2_acpi180.img
tools/edl.sh r boot_a /tmp/boot180_verify.img --lun=4
sha256sum /abs/path/wrapped_boot_dual2_acpi180.img /tmp/boot180_verify.img
tools/edl.sh reset
```

ESP 不变，仍为 ufs21（含 UFS 驱动与 WinPE helper）。

## 指纹（2026-12-16 下午实机验证）

| 产物 | sha256 |
|---|---|
| `SILICIUM_UEFI.fd`（acpi180） | `348ec0ce1afd49f7c55390673bf95762db40336232e35cbd5c7a7cae8e1bd6f7` |
| 合体 BOOT（seq=180,target=1） | `20c2977148b4120541bbd30a80913f74ad85b3241309220966b43ee59d9351c2` |
| `sunuefi_esp`（沿用 ufs21） | `04c797b1462017a2fd1964fc5375fb55987844a42c7e99cf79bb71a55839d78e` |

## 实机验证

- 写入 `boot_a`（LUN4）后 `BOOT_VERIFY_OK`，reset 回到 UEFI SimpleInit
  菜单：**菜单触屏可用**（触摸恢复，不再需要按键导航）。
- 从 SimpleInit 启动 Fedora（直接 EFI/UKI 路径）：**触摸正常**，
  `nt36536` 正常 probe/下载固件并响应触控；此前 acpi175–acpi178 的
  `gpi ... EV ALLOCATE completion timeout` 不再出现。
- 结论：acpi180 同时保留 UEFI 触摸并解决了 SimpleInit 直接启动路径的
  GPI 交接问题；acpi179 的触摸禁用补丁仅作为历史阶段存档保留。

## 复现/排错要点

1. 若编译时误用了 acpi179 的 `woa-disable-uefi-touch.patch`，UEFI 菜单会
   再次无触摸；acpi180 构建应以 acpi178 产品树为基线，**不要**应用该
   禁用补丁（或在 acpi179 树上把 `TouchStart` 行恢复为
   `EFI_STATUS TouchStart=PianoTouchStart(Fdt);BOOLEAN TouchStarted=TouchStart==EFI_SUCCESS;`）。
2. EBS 回调中不能调用 boot services、`PianoDmaFree` 或
   `PianoOwnedSmmuClose`；只保留 MMIO 的 stop/reset/dealloc/寄存器恢复。
3. 若 UEFI 触摸正常但 Fedora 触摸又出现 `EV ALLOCATE completion timeout`，
   按 [`woa-acpi179-touch-gpi-handoff.md`](woa-acpi179-touch-gpi-handoff.md)
   的 `/dev/mem` 方法读 GPI instance 1 的 ch0/ch1/ev context（offset
   `0x14000`）确认是否仍为 state=1；并检查 `TouchExitFence` 是否在本次
   固件中执行（`PianoTouchStart` 时 EBS 事件创建是否成功）。
4. GPI 清理只在 `ExitBootServices` 时执行；UEFI 菜单阶段触摸保持可用，
   不要为了“省事”再次全局禁用 `PianoTouchStart`。