# WOA 阶段存档：acpi179 —— UEFI 触摸 GPI 占用导致 Fedora 触摸失效与修复
> 阶段索引与当前状态见 [README](README.md) 与 [docs/status.md](../../../docs/status.md)。

> **历史阶段说明（2026-12-17 审计；2027-01-01 同步）**：本文件是当时阶段的记录与作者机指纹；
> cleanroom 基线为 **acpi221**；当前仓库额外包含 acpi228 `EbsMarkerDxe` 与 acpi229
> WCN0 中断/Pptt（见 [`woa-acpi228-ebs-diag.md`](woa-acpi228-ebs-diag.md)、
> [`woa-acpi229-wlan-irq.md`](woa-acpi229-wlan-irq.md)）。复现当前固件请用
> [`../README.md`](../README.md) 的完整顺序；如需逐字节复现本阶段，请从本仓库
> git 历史取出当时的 `Dsdt.asl`/源码快照与补丁（例如
> `git log -- repro/uefi/mojitoProductPkg/AcpiTables/Dsdt.asl`）。


日期：2026-12-16
状态：**已验证（历史过渡修复）** —— acpi179 固件启动 Fedora 后 `nt36536`
正常 probe、下载固件并响应触控（用户实机确认），不再出现 GPI
`EV ALLOCATE` 超时。

> 后续：acpi179 通过禁用 UEFI 触摸解决泄漏，导致 SimpleInit 菜单只能按键
> 操作；**acpi180** 已恢复 UEFI 触摸并在 ExitBootServices 通知中做纯 MMIO
> 的 GPI 清理，UEFI 菜单触摸与 Fedora 触摸均已实机验证正常。当前应使用
> acpi180，见
> [`woa-acpi180-touch-ebs-release.md`](woa-acpi180-touch-ebs-release.md)。

## 现象（acpi175–acpi178）

从 WOA 固件阶段开始，Fedora 45（kernel `7.3.0-tb522fu-probe01+ #22`，
`acpi=off` + 内嵌 DTB）下触控完全失效；WOA 之前的 Fedora 镜像
（`private/analysis/wrapped_boot_dual2.img`，2026-12-07 21:12 构建）是好的。

Fedora 启动日志：

```text
gpi a00000.dma-controller: cmd: EV ALLOCATE completion timeout:2
gpi a00000.dma-controller: error with cmd:EV ALLOCATE ret:-5
gpi a00000.dma-controller: error alloc_ev_chan:-5
geni_spi a90000.spi: error -ENODEV: Failed to get rx DMA ch
geni_spi a90000.spi: FIFO mode disabled, but couldn't get DMA, fall back to FIFO mode
nt36536 spi0.0: SPI transfer timed out
[nt36536] CTP_SPI_WRITE 211: error, ret=-110
[nt36536] nvt_write_addr 256: set page 0x1FB43E failed, ret = -5
[nt36536] nvt_ts_resume 2229: chip is not identified: -5
[nt36536] nvt_ts_resume 2311: resume failed closed: -19 (IRQ off, ESD off)
```

`/proc/interrupts` 中 `a90000.spi` 有 20 次中断，但 `nt36536` 中断为 0；
`NVTCapacitiveTouchScreen` input 设备存在但无事件。

## 根因

WOA 固件使用的 SunUEFI ProductCore 含 UEFI 触摸服务：

- `ProductCore/MojitoTouchProbe.c`：`PianoTouchStart()` / `PianoTouchPump()`；
- `ProductCore/PianoGeniSpiGpi.c`：直接操作 GPI DMA（`GPI_BASE 0xA00000`）
  和 SE4 GENI SPI（`SE_BASE 0xA90000`）做 NT36536 触摸；
- ProductCore 在启动时调用 `PianoTouchStart(Fdt)`；SimpleInit 界面运行时
  通过 product pump 打开 GPI 并下载触摸固件。

WOA 之前的 `wrapped_boot_dual2.img` 构建于 12-07 21:12，而 UEFI 触摸
服务源码时间为 12-07 22:42，旧镜像不含该服务。WOA 固件（acpi175+）重新
从 SunUEFI 源码生成 ProductCore 后带上了该服务。

关键路径问题：SimpleInit 菜单的 **直接 EFI/UKI 启动**（`BOOT_EFI` 路径，
`simple-init/src/boot/efi.c` 直接 `LoadImage`/`StartImage`）不经过
ProductCore 的 `PianoStartBootOption` / `PianoProductOwnersRetire`，
`PianoTouchStop()` 从未被调用；EFI/UKI 调用 `ExitBootServices` 时
ProductCore 的 `ExitFence` 只标记 `ServicesLost`，不释放 GPI。于是 UEFI
触摸服务打开的 GPI instance 1 通道/事件一直留在 allocated 状态，Linux
`gpi` 驱动再次 `EV ALLOCATE` 时超时；GENI SE4 的 FIFO 模式被禁用，
SPI 失去 DMA 后退回 FIFO 失败，导致触摸驱动无法识别芯片。

**不是为 Windows 故意改坏 Fedora 的**：属于 WOA 引入的新版 ProductCore
在 SimpleInit 直接启动路径下的 owner 清理缺口；Windows/WinPE 触摸走
独立的 `mojito_touch` Windows 驱动，不依赖 UEFI 触摸服务。

## 实机证据

清理解锁前的 GPI 寄存器（`GPI_BASE=0xA00000`，`GPI instance 1` 基址
`0x14000`，通过 `/dev/mem` 只读观察）：

| 项 | 值 | 含义 |
|---|---|---|
| `ch0` context | `0x1010001a` | state = 1（allocated） |
| `ch1` context | `0x10100112` | state = 1（allocated） |
| `ev` context | `0x10110012` | state = 1（allocated） |
| `type_irq_msk` / `ch_msk` / `ev_msk` | `0` / `0` / `0` | UEFI 触摸的 polled 配置 |
| `err` | `0x04f85020` | 历史错误，保持不清 |

清理（对 instance 1 的 ch0/ch1/ev 依次发送 reset opcode 9 → dealloc opcode 10，
写对应命令/清中断寄存器）后，状态归零；再重载 `nt36536_ts` / `spi_geni_qcom`
即恢复正常：

```text
[nt36536] nvt_ts_probe 1979: probe complete: follower=1 panel_on=1
[nt36536] nvt_ts_resume 2212: follower resume #1 start
[nt36536] nvt_update_firmware 1012: Update firmware success! <174614 us>
[nt36536] nvt_ts_resume 2301: follower resume #1 complete
[nt36536] fw_ver = 0x14, fw_type = 0x01, x_num=60, y_num=40
[nt36536] nvt_read_pid 591: PID=60B1
```

清理并重启进入 acpi179 后，GPI instance 1 为 **Linux 自己分配**的
期望状态（`ch0=0x1020001a`/`ch1=0x10200112` state=2 started，
`ev=0x10110012` state=1 allocated），触摸正常。

> 判别要点：UEFI 泄漏时三个 context 都是 state=1 且 IRQ mask 全 0；
> Linux `gpi` 正常工作后 ch0/ch1 是 state=2（started），且 `gpi` 中断
> 已注册。

## 修复（acpi179）

在 `ProductCore/PianoProductCore.c` 中不启动 UEFI 触摸服务：

```diff
-  EFI_STATUS TouchStart=PianoTouchStart(Fdt);BOOLEAN TouchStarted=TouchStart==EFI_SUCCESS;
+  // WOA/Linux handoff: keep GPI DMA untouched. The SimpleInit direct-EFI boot
+  // path does not retire the UEFI touch owner before starting an OS, which
+  // leaves GPI channels/event allocated and breaks Linux qup/gpi DMA.
+  EFI_STATUS TouchStart=EFI_NOT_FOUND;BOOLEAN TouchStarted=FALSE;
```

Owner ledger 里有 `AbsentOwnerMask` 分支，`TouchStarted=FALSE` 时把
`PIANO_OWNER_TOUCH|PIANO_OWNER_GPI` 记为 absent，初始化/retire 均合法；
`mSpi.Open` 保持 false，不再触碰 GPI/SE4。

副作用（acpi179 当时；已由 acpi180 解除）：UEFI SimpleInit 启动菜单不再
支持触摸点击，用音量 +/- 与电源键导航即可（ProductSplash 提示一致）；
WinPE 触摸由独立 Windows 驱动负责，不受影响。acpi180 保留 UEFI 触摸并在
EBS 通知里释放 GPI，见
[`woa-acpi180-touch-ebs-release.md`](woa-acpi180-touch-ebs-release.md)。

补丁保存为 `repro/uefi/patches/woa-disable-uefi-touch.patch`，在
`mojito_product_prepare.py` 生成产品包之后、`DeviceBuild.py` 之前应用：

```bash
cd "$MU"
patch -p1 < "$KIT/repro/uefi/patches/woa-disable-uefi-touch.patch"
```

## 构建与指纹

与 acpi178 相同，仅多应用上述补丁：

```bash
SUN=/path/to/Project-SunUEFI
MU=$SUN/upstream/Mu-Silicium
export PATH=$SUN/build/host-tools/usr/bin:$SUN/.venv/bin:$PATH
cd "$MU/Platforms/Xiaomi/mojitoProductPkg"
"$SUN/.venv/bin/python" DeviceBuild.py build
```

| 产物 | sha256 |
|---|---|
| `SILICIUM_UEFI.fd`（acpi179） | `ba8d73dacaa77737e87bd99a631394c42f49b2d2f2508117dce7fdd5cad4cc3c` |
| 合体 BOOT（seq=179,target=1，写完请求页） | `81a5d5003a00e05bdea56ca1598d3d5a7f4a34fc7a26cbe65b3a5d5290e99a37` |

只刷 `boot_a`（EDL LUN4），整分区回读校验；`sunuefi_esp` 不变
（仍为 ufs21 ESP `04c797b1…`，含 UFS 驱动及 WinPE helper）。

## 复现与排查要点

1. **复现 WOA 后 Fedora 触摸失效的判别**：
   - `dmesg | grep -E "gpi|geni_spi|nt36536"` 出现
     `gpi ... EV ALLOCATE completion timeout` 与
     `geni_spi ... FIFO mode disabled, but couldn't get DMA`；
   - 可用 `/dev/mem` 读 GPI instance 1 的 ch0/ch1/ev context 状态
     （state 字段 bits 23:20），若均为 1 且 IRQ mask 为 0，即为 UEFI
     触摸服务泄漏。
2. **临时软件恢复（不用重刷，仅用于诊断/验证）**：
   - 通过 `/dev/mem` 对 instance 1 的 ch0/ch1/event 依次发 reset(9) +
     dealloc(10)；
   - `modprobe -r nt36536_ts spi_geni_qcom`，重载 `spi_geni_qcom` 与
     `nt36536_ts`（`gpi` 若被占用可不卸载；`gpi` 会在 SPI 重新 probe 时
     重新走 DMA 分配）；
   - 注意 `rmmod gpi` 可能因 refcount/busy 失败，不必强求。
3. **当前修复**：acpi180 = acpi178 产品树 + `woa-touch-ebs-release.patch`，
   保留 UEFI 触摸并在 ExitBootServices 通知中做纯 MMIO 的 GPI 清理；
   acpi179 的 `woa-disable-uefi-touch.patch` 仅作为历史过渡记录保留。详见
   [`woa-acpi180-touch-ebs-release.md`](woa-acpi180-touch-ebs-release.md)。
4. 不要将 Linux 正常工作后的 GPI `ch0/ch1 state=2` 误判为泄漏；泄漏时
   三者是 state=1 且 SPI 没有 DMA。