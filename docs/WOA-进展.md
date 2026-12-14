# WOA 进展（Windows on ARM / WinPE）

> 记录 2026-12-14 的调试里程碑。目标是在本机 UEFI（合体 BOOT，`boot_a`）上
> 用同一套固件启动 Windows on ARM（WinPE 起步），与 Linux/Fedora 双启动并存。
> 本文只记录可公开的固件侧事实与复现步骤；镜像、备份和序列号在 `private/`，
> 不进仓库。

## 当前状态（2026-12-14 17:50）

- **ExitBootServices 成功**：`EBS 1 S0`、`RET S0 N1`，传入 MapKey 与当前
  MapKey 一致（实机打印 `MK IN 3BED CUR 3BED`）。
- **卡点**：winload 在 EBS 之后、调用 `SetVirtualAddressMap` 之前停住；
  最小诊断构建（去掉内存图/事件/钩子）现象相同，可排除诊断代码干扰。
- **已能采样卡死位置**：定时器中断采样器工作，实机输出
  `H <n> I1E ELR <addr>`，ELR 稳定在 `0xD7091200`（不是 winload 的
  `0x834C0000`，疑似 bootmgfw/BDS/DXE 模块内的循环，正在确认归属）。

## 关键结论（复现时不要重复踩坑）

### 1. 内存图是好的，不要按“16 GiB 连续”去改 DRAM 行

`MemoryMapLib.c` 里的高 DRAM 行来自 `mojito.dtb` 的 `/memory` 节点，正确值是：

| 行 | 基址 | 长度 |
|---|---|---|
| DRAM_08 | `0x880000000` | `0x2F6FD000` |
| DRAM_09 | `0x8B0000000` | `0x5500000` |
| DRAM_10 | `0x8C0000000` | `0x140000000` |
| DRAM_11 | `0xA00000000` | `0x200000000` |

这是 **低窗口 2–4 GB + 高窗口 34–48 GB** 的 16 GB 布局，不是 0–16 GB。
曾按“减去 0x780000000 拼成连续 16 GiB”去改，结果把不存在的 7.8 GB 标成
RAM，DxeCore 的 `CopyMem` 写内存图缓冲区时触发**外部中止**（ESR `0x96000010`）。
最终内存图实测：`MAP N164 D48 V1 TOT14188M OVL0 Z0 UAL0`（干净）。

### 2. EBS 之后固件自己关掉了 GIC，需要重新打开

`Mu_Basecore/ArmPkg/Drivers/ArmGicDxe/GicV3/ArmGicV3Dxe.c` 的
ExitBootServices 回调会：禁用所有 SPI/PPI、`ArmGicV3DisableInterruptInterface()`
（清 `ICC_IGRPEN1`）、`ArmGicDisableDistributor()`（清 GICD 组使能）。

要在 EBS 之后继续收中断（调试采样用），必须依次恢复：

1. **GICR 唤醒**：`GICR_WAKER`（RD base + 0x14）清 `ProcessorSleep`（bit1），
   等 `ChildrenAsleep`（bit2）为 0。
2. **CPU 接口**：`ICC_PMR_EL1 = 0xF0`、`ICC_IGRPEN1_EL1 = 1`。
   `ICC_SRE_EL1` 应为 `7`。
3. **Distributor**：本机 `GICD_CTLR` 的 **DS=1（单安全态）**，组使能位是
   **bit0**（不是 bit1）。写 `GICD_CTLR |= bit0|bit1` 后要**轮询 RWP（bit31）**
   直到清零。实测读回 `0xD3` 表示生效。
4. **PPI 使能**：在 GICR 的 SGI 帧（GICR base + 0x10000）的
   `GICR_ISENABLER0`（+0x100）写对应 bit；优先级在 `+0x400+intid`。

### 3. 本机定时器中断是 PPI 30，不是架构默认的 14

`Gtdt.aslc` 写的是：

- Secure PL1 timer GSIV = 29
- **Non-Secure PL1 timer GSIV = 30**
- Virtual timer GSIV = 27
- NS PL2 timer GSIV = 26

采样器要同时使能 PPI 14 和 30，IRQ handler 接受任意 PPI（INTID < 32），
实机中断号显示 `I1E`（30）。GTDT 的值与硬件一致。

### 4. IRQ 向量不要早装；EBS 前会被写坏

诊断驱动曾在 driver entry 就改写 `VBAR+0x280` 的 IRQ 槽并跳到一个裸函数
`IrqEntry`。实机多次出现 `IrqEntry` 的第一条指令被改写
（`D102C3FF` → `8000C3FF` / `D6DF0E08`），EBS 前的中断一进就未定义指令。

可靠做法：

- entry 时只做备份（`CopyMem(backup, IrqEntry, 0x60)`）；
- **EBS 成功返回后**再从备份修复 `IrqEntry`、刷 I-cache、安装 IRQ 跳板
  （同时装 `VBAR+0x080` 和 `+0x280`，兼容 SP_EL0/SP_ELx），然后 arm 定时器。

### 5. DEBUG 构建的 ASSERT 会静默死循环

`SiliciumPkg.dsc.inc` 里 DEBUG 的 `PcdDebugPropertyMask` 原为 `0x2F`
（assert + deadloop）。定位阶段曾出现“EBS→SVAM 后无异常卡死”，与 ASSERT
死循环特征一致。诊断构建可临时改为 `0x02`（只保留打印）排除干扰；
正式构建是否恢复需单独评估。

## 复现步骤

### 构建

```bash
S=/home/oxygen/Desktop/YARP/sources/uefi_ref/Project-SunUEFI
P=$S/upstream/Mu-Silicium/Platforms/Xiaomi/mojitoProductPkg
export PATH=$S/build/host-tools/usr/bin:$S/.venv/bin:$PATH
cd $P && $S/.venv/bin/python $P/DeviceBuild.py build
# 产物: $S/upstream/Mu-Silicium/Build/mojitoProductPkg/DEBUG_CLANGPDB/FV/SILICIUM_UEFI.fd
```

### 合体镜像 + 请求页

```bash
cd /home/oxygen/Desktop/YARP
python3 tools/mojito_boot_combined.py \
  --fd $S/upstream/Mu-Silicium/Build/mojitoProductPkg/DEBUG_CLANGPDB/FV/SILICIUM_UEFI.fd \
  --out private/analysis/wrapped_boot_dual2_acpiNN.img
# 在文件偏移 37556224 写 16 字节请求页: "MOJREQ1\0" + u32 target=1 + u32 seq=NN
```

### 刷写（EDL，boot_a 在 LUN 4）

```bash
tools/edl.sh w boot_a --lun=4 /abs/path/wrapped_boot_dual2_acpiNN_uefi.img
tools/edl.sh reset
```

设备进 9008：长按电源关机 → 音量上+下 → 插 USB。

## 诊断驱动（EbsMarkerDxe）速查

位置：`mojitoProductPkg/Drivers/EbsMarkerDxe/`，`DXE_RUNTIME_DRIVER`。

- 阶段色块：白 ReadyToBoot、红 ExitBootServices、绿 VirtualAddressChange、
  品红 SVAM 钩子、橙 EBS 返回、EBS 成功绿方块。
- 文本：`EBS n S<status>`、`RET S<status> N<calls>`、`ARM t<ctl> f<frq> LR<lr>`、
  `TST c/i/g/h/p/m/s/d`、`GIC f<c>d<t>i`、`H <n> I<intid> ELR <addr>`、
  `E <w0> <w1> <w2> <w3>`。
- 内存图：EBS 前在屏幕上方画 `MAP n/d/v TOT/OVL/Z/UAL` 和全部描述符，
  黑底、20 秒停留，便于拍照（`DumpMemoryMap`）。
- 镜像描述符：`IMG <base> <size> D<idx> t<Type> a<Attr>`。
- 采样器 arm 时机：`mOriginalExitBootServices` 返回成功后（只一次）。

## 已知失败码线索

winload 在 EBS 后的 runtime 描述符重定位循环里，若某个指针不在
`RuntimeServicesCode/Data + EFI_MEMORY_RUNTIME` 区间内，会走
`RVA 0x17678` 返回 **`0xC00000BB`（STATUS_NOT_SUPPORTED）**。
后续确认 `0xD7091200` 的归属后，沿这条路径继续。

## 下一步

1. 确认 `0xD7091200` 所属模块（用 `E` 行四个指令字比对 bootmgfw/BdsDxe/
   DxeCore/诊断驱动镜像）。
2. 定位该循环的退出条件，判断是等待某个固件状态还是链表成环。
3. 修正后继续推进到 SVAM / TransferToKernel。

## 本仓库内的复现素材

- `repro/uefi/mojitoProductPkg/Drivers/EbsMarkerDxe/`：诊断驱动的当前源代码
  （`EbsMarkerDxe.c/.inf`）。它是 `DXE_RUNTIME_DRIVER`，提供阶段色块、
  `EBS/RET/ARM/TST/GIC/H/E` 文本、内存图 dump 和定时器中断采样。
- `tools/mojito_boot_combined.py`：合体镜像装配（原厂 BOOT + 选择器 +
  BootShim + FD + APP），母本在 `private/`，不进仓库。

产品侧还需要这些改动（均在本机工作树，按路径核对）：

| 路径 | 改动 |
|---|---|
| `mojitoProductPkg/Library/MemoryMapLib/MemoryMapLib.c` | 新增 `LLCC_LPI` 行（`0xFF800000/0x800000`，reserved/uncached）；DRAM 行保持 DTB 原值 |
| `mojitoProductPkg/AcpiTables/Gtdt.aslc` | 定时器 GSIV：Secure 29 / **NS PL1 30** / Virtual 27 / NS PL2 26；Flags=ALWAYS_ON |
| `mojitoProductPkg/mojitoProduct.dsc` + `.fdf` | 把 `EbsMarkerDxe` 编进产品 FV |
| `Silicon/Silicium/SiliciumPkg/SiliciumPkg.dsc.inc` | 诊断期 DEBUG 的 `PcdDebugPropertyMask` 由 `0x2F` 改 `0x02`（关 ASSERT deadloop）；正式构建需评估 |
| `Mu_Basecore/MdeModulePkg/Core/Dxe/Mem/Page.c` | `CoreGetMemoryMap` 在 `MergeMemoryMap` 前按 `PhysicalStart` 排序（UEFI 规范要求升序） |

### 生成后补丁（已验证可正向应用）

`mojitoProductPkg` 由 `mojitoProbePkg` 经
`tools/mojito_product_prepare.py` 生成，生成脚本会 `rmtree` 产品目录，
因此诊断驱动和产品改动必须在生成之后叠加：

```bash
SUN=/path/to/Project-SunUEFI
MU=$SUN/upstream/Mu-Silicium
KIT=/path/to/TB522FU-UEFI

# 1) 驱动源码（生成之后复制）
cp -a "$KIT/repro/uefi/mojitoProductPkg/Drivers/EbsMarkerDxe" \
      "$MU/Platforms/Xiaomi/mojitoProductPkg/Drivers/"

# 2) 产品包：DSC/FDF 集成 + MemoryMapLib LLCC_LPI 行
cd "$MU" && patch -p1 < "$KIT/repro/uefi/patches/woa-diagnostics-product.patch"

# 3) 产品包之外：DEBUG ASSERT 关死循环 + DxeCore 内存图排序
cd "$MU" && patch -p1 < "$KIT/repro/uefi/patches/woa-diagnostics-outside.patch"
```

两个补丁均在“先回退到基线、再正向应用”的副本上验证过 `patch -p1` 干净通过
（2026-12-14）。`GTDT` 的 GSIV 由产品自带的 `AcpiTables/Gtdt.aslc` 带入，
不需要补丁。

### 验证状态（避免过度声称）

- 已验证：当前工作树构建成功；合体镜像生成与 EDL 刷写链路；实机输出
  `EBS 1 S0`、`RET S0 N1`、`GIC F0 C0 D3 T1 I4000`、`H … I1E ELR …`；
  两个补丁在基线副本上正向应用通过。
- **未完整重跑**：从零 clean-room（新树 + 生成产品 + 打补丁 + 构建 + 刷机）
  尚未在当前会话完整执行一遍。下次复现时按上面的顺序跑，若有差异以实机
  输出为准并回写本文。

## 2026-12-14 晚间进展：winload 越过 EBS 后处理

### 已验证的调用链

用“停机探针”（把 winload 指令改成 `b <stub>`，stub 在 .text 零填充处把整屏
填成纯绿后 `b .`）逐点验证：

- **EBS 返回点 `0x173C4`：命中**（整屏绿）→ winload 确实从
  `ExitBootServices` 返回。
- **`0x17440` / `0x17488` / `0x173D8`：不命中** → 流程在
  `0x173C4`–`0x173D8` 之间停住，且无异常。
- 原因：`w19 != 1` 时，EBS 返回后会先调用 `bl 0x180044D20`（控制台状态机），
  该调用在 EBS 之后**死等且不触发异常**。
- **修复**：把 `0x173D4` 的 `bl 0x180044D20` 改成 `NOP`。改后 `0x173D8`
  命中（整屏绿），winload 继续执行。

### SVAM 调用点

winload 调用 `SetVirtualAddressMap` 用的是它**自己的 RT 表副本**
（`gRT` 表里换指针无效；`SVH` 打印原指针与钩子相同但钩子从未被调用）。
直接改调用点才有效：

- `0x17A10`: `ldr x8,[x8,#56]` → `ldr x15,[pc,#lit]`（lit = 钩子地址）
- `0x17A14`: `mov x15,x8` → `NOP`

### 探针实现要点

- 停机探针：`b <stub>`（相对位移按 `(stub-site)>>2` 编码）；
  填充循环要写 `subs wRd,wRd,#1` 时 **Rd 不能用 31**（Rd=31 是 `cmp`，
  计数器不递减，会写穿 framebuffer 到 4 GB 边界触发外部中止）。
- 本机 `EFI_MEMORY_ATTRIBUTE_PROTOCOL` 不存在（`MAP 0`），但 winload
  `.text` 仍可写（内存保护未启用），无需解只读。
- 探针填充的是 `mFrameBuffer`（`0xFC800000`）+ `y*mPitch + x*4`。

### 新的卡点

越过上述两点后，winload 在 **RVA `0x6EFFC`**（boot option 表查找）出错：

```
ELR 8352EFFC  INS F9400668 (ldr x8,[x19,#8])
FAR FFFFFFF800232B18F8   ← 传入的指针被污染
```

函数原型处 `x19 = x1`，即调用者传入的 boot option 缓冲区指针是垃圾值。
下一步：回溯该指针来源（调用者/loader block 中的 BCD 数据）。

### 新卡点的来源（2026-12-14 20:20）

原版 BCD 写回后同样的异常仍在 → 不是 BCD 数据损坏。回溯到指针的直接来源：

- `0x1CE2C`: `bl 0x18026DD90`（boot option 解析，函数序言是 `pacibsp`），
  返回的两个指针写入结构 `[x19+32]/[x19+40]`。
- `0x1CEB0`–`0x1CF18`: 该结构被拷进全局 `0x31E520`，其中 `+0x50` 就是
  0x6EFFC 使用的 boot option 缓冲区指针。
- 坏值 `0xFFFFFFF800232B18F0` 的形态（高 32 位 `0xFFFFFFF8`、低 32 位
  `0x00232B18F0` 是合理缓冲区地址）与 **PAC 认证失败后的中毒指针**一致，
  怀疑与 Gunyah 的 PAC/密钥处理有关，而非 bootmgr/BCD 数据。

下一步选项：
1. 探针 dump `0x1CE48` 处的两个返回指针（x9/x8），确认是否为 PAC 中毒值；
2. 查 Gunyah 是否 trap PAC（HCR_EL2.API/APK）或密钥不一致；
3. 若确认 PAC，可尝试在 winload 里绕过该认证（风险高，需单独评估）。
