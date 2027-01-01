# WOA 阶段存档：acpi178 —— EBS 时把 UFS SMMU CB 切成 identity/bypass
> 阶段索引与当前状态见 [README](README.md) 与 [docs/status.md](../../../docs/status.md)。

> **历史阶段说明（2026-12-17 审计；2027-01-01 同步）**：本文件是当时阶段的记录与作者机指纹；
> cleanroom 基线为 **acpi221**；当前仓库额外包含 acpi228 `EbsMarkerDxe` 与 acpi229
> WCN0 中断/Pptt（见 [`woa-acpi228-ebs-diag.md`](woa-acpi228-ebs-diag.md)、
> [`woa-acpi229-wlan-irq.md`](woa-acpi229-wlan-irq.md)）。复现当前固件请用
> [`../README.md`](../README.md) 的完整顺序；如需逐字节复现本阶段，请从本仓库
> git 历史取出当时的 `Dsdt.asl`/源码快照与补丁（例如
> `git log -- repro/uefi/mojitoProductPkg/AcpiTables/Dsdt.asl`）。


日期：2026-12-16
状态：**已验证** —— 配合 WinPE passive-init 驱动 `ufs18`，UFS 驱动完成初始化
（`HwStep=8 HwErr=0`、`prob=0`、服务 running、发现 123,871,232 块 4Kn 介质）。

## 背景

`ufs18`（passive initialization 修复）已能完整进入 UFS 初始化，MMIO 读到
`CAP=0xD5C7031F VER=0x400 HCS=0x10F HCE=1 MCFG=0`，但 `AdminSendNop` 失败
（`HwStep=4 HwErr=4`）。原因：

- SunUEFI 的 `PianoOwnedSmmu` 为 UFS stream `0x60` 创建并保留了一个 SMMU
  domain（页表只映射 UEFI 自己的 DMA 缓冲）；EBS 时
  `PianoOwnedSmmuRetainForExit` 保留该映射。
- 同 SoC 参考 `nx789j-woa/PLAN.md` 记录：apps SMMU `sCR0.USFCFG=1`
  （未匹配 stream 会 FAULT），UFS 的 SID 0x60 必须落在对 HLOS RAM 做
  identity/bypass 的 context bank 上，Windows UFS 驱动才能用物理地址 DMA。
- 因此不能简单清 SMR/S2CR（会变成 unmatched → fault），而要把该 CB 改成
  S1-off identity bank：与 haotian 已验证的 bypass 编码一致：
  `CBAR=0x0001F000`、`CBA2R=VA64 (1)`、`SCTLR=0`，并保持 SMR/S2CR 指向该 CB。

## 改动

只改一个文件（生成产品包之后叠加）：

`Platforms/Xiaomi/mojitoProductPkg/Applications/ProductCore/PianoOwnedSmmu.c`

```c
// PianoOwnedSmmuRetainForExit(): 对 DeviceIndex==0 (UFS)
UINT8 Cb     = C->After.Device[0].ContextBank;
UINTN Gr1    = (UINTN)C->After.Base + (1U << C->After.PageShift);
UINTN CbBase = (UINTN)C->After.Base + C->After.ContextBase + ((UINTN)Cb << C->After.PageShift);
MmioWrite32(Gr1 + 4U*Cb,        0x0001F000U); // CBAR
MmioWrite32(Gr1 + 0x800U + 4U*Cb, 1U);        // CBA2R VA64
MmioWrite32(CbBase + 0x00U,     0U);          // SCTLR = 0 (S1 off identity)
MemoryFence();
```

补丁保存在 `repro/uefi/patches/woa-ufs-smmu-identity.patch`：
```bash
cd "$MU"
patch -p1 < "$KIT/repro/uefi/patches/woa-ufs-smmu-identity.patch"
```

## 构建与指纹

```bash
SUN=/path/to/Project-SunUEFI
MU=$SUN/upstream/Mu-Silicium
KIT=/path/to/TB522FU-UEFI
export PATH=$SUN/build/host-tools/usr/bin:$SUN/.venv/bin:$PATH
cd "$MU/Platforms/Xiaomi/mojitoProductPkg"
"$SUN/.venv/bin/python" DeviceBuild.py build
# FD -> $MU/Build/mojitoProductPkg/DEBUG_CLANGPDB/FV/SILICIUM_UEFI.fd
```

| 产物 | sha256 |
|---|---|
| `SILICIUM_UEFI.fd`（acpi178） | `a88c7c0480351d5391304c7532a3511bb53df606955b74535035a4fd73c715d2` |
| 合体 BOOT（seq=178,target=1，写完请求页） | `0224fea43ed5358fcf4bc20724c50f74ff0ced5f599f3ed42716b607387becce` |

ESP 沿用 `ufs18`（`esp_touch_ufs18.img` sha256
`65a58db07d4a6141351a757dac920ecdf9048ddc012f1412f78fe07a0590c1f9`，
含 passive-init 驱动与诊断 helper）；只刷 `boot_a`（EDL LUN 4）。

## 实机结果（2026-12-16 10:23）

配合 `ufs18` post-probe：

- `CM rc=0 st=0x01800A prob=0 ProbStatus=0`（设备启动成功）
- `bind svc=mojito_ufs`，`Svc state=4 (RUNNING)`
- `FaStep=4`、`FaMmio=1`、`FaMapBus=15`、`FaDma=0xE3EAA000`
- `HwStep=8`、`HwErr=0`
- `CAP=0xD5C7031F`、`VER=0x400`、`HCS=0x10F`、`HCE=1`、`MCFG=0`
- `Blocks=123871232 (0x07622000)`（4Kn 介质，约 472.5 GiB）
- SetupAPI `Device Install exit SUCCESS`

结论：EBS 后 UFS SMMU 对 stream 0x60 走 identity，Windows 驱动 DMA/NOP/
设备激活/分区发现全部跑通，`HwInitialize` 完整返回 TRUE。

## 后续结果（2026-12-16 中午，ufs19–ufs21）

- **ufs19 驱动**：未初始化时 `EXECUTE_SCSI` 返回 `SRB_STATUS_BUSY`，passive
  init 完成后调用 `StorPortNotification(BusChangeDetected, Ext, 0)` 触发
  Storport 重新扫描。实机：`PD0 err=0 len=0x76220 MiB`、`RD=0 got=8192
  GPT=1`、`Layout style=1(GPT) parts=18`、可写/在线/非只读、`San=1`；
  `diskpart` 显示 Disk 0 Online 472 GB 952 MB、Type UFS。
- **ufs21 helper / Setup 日志**：`setupact.log` 中 `GatherDiskInfo` 已完整
  枚举 Disk 0（`LENOVO MOJITO UFS WIN SCSI Disk Device`、GPT、4Kn、
  507,376,566,272 B、`20 region(s), 18 partition(s)`），证明 UEFI→WinPE→
  Storport→Setup 的 UFS 链路全部打通。
- 当时（2026-12-16 中午）的安装阻塞是磁盘没有可安装空间（仅 953 MiB
  未分配，18 个分区均为 Android/Fedora 类型）；随后已完成 80 GiB GPT
  规划与 Windows 11 Pro 26200 离线安装并启动到 Windows 11 登录界面，见
  [`woa-windows-offline-install.md`](woa-windows-offline-install.md)。
  镜像指纹与完整记录见
  [`repro/woa/ufs-winpe/README.md`](../../woa/ufs-winpe/README.md) 与
  `docs/WOA-进展.md`「2026-12-16 中午/下午」各节。

## 2026-12-16 下午补充：acpi179（Fedora 触摸与 GPI 交接）

WOA 固件带 UEFI 触摸服务后，SimpleInit 直接启动 Fedora EFI/UKI 的路径不会
调用 ProductCore 的 owner retirement，导致 GPI instance 1 的 ch0/ch1/event
留在 allocated 状态，Fedora Linux `gpi` 驱动 `EV ALLOCATE` 超时、SPI 无
DMA、触摸失效。acpi179 在 `PianoProductCore.c` 禁用 UEFI 触摸启动
（`woa-disable-uefi-touch.patch`）后 Fedora 触摸恢复；详见
[`woa-acpi179-touch-gpi-handoff.md`](woa-acpi179-touch-gpi-handoff.md)。
随后 acpi180 在 acpi178 基础上改用 ExitBootServices 通知做纯 MMIO 的 GPI
清理，恢复 UEFI 菜单触摸并保持 Fedora 触摸正常，详见
[`woa-acpi180-touch-ebs-release.md`](woa-acpi180-touch-ebs-release.md)。