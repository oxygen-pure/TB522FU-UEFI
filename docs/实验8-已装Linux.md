# 实验 8：已装 Linux（UKI）—— Fedora 45 经 UEFI 启动

_最后同步：2026-12-12（补充 HDR/传感器/计步与 Fedora root 非破坏复现的
指引；正文的 10.6 s、zram、tty2、suspend/DPMS、boot_a EDL、
时间/RTC 限制与 Fedora 构建内置的 fake-hwclock/chrony 方案见下文）。
原始记录 2026-12-07，结果：通过。_
> **后续变更（2026-12-14/15/16）**：root 已改为单分区 `sda17`（旧
> sda17+sda19 两设备方案被取代）；2026-12-16 为 WOA 将 root 缩至 48 GiB，
> 在 80 GiB 空区建立 19/20/21 号 GPT 分区并离线安装 Windows 11 Pro 26200
> 至登录界面（历史；2026-12-22 已用官方 26300 ISO cleanroom 重装为
> Windows 11 Pro 26300，见 `repro/woa/cleanroom-26300/README.md` 与
> `docs/status.md`）；熄屏→亮屏已修复；
> 电源键改为切换屏幕；sleep target 已 mask。本文中的 32G+96G、
> 128G root、NoAction、"DPMS 不可靠" 等描述只反映当时状态；当前 Fedora
> root 为 24 GiB（2026-12-24 第三轮 cleanroom A 方案；B 方案无 Fedora root）。_
设备从合体 BOOT 的 UEFI 分支进入产品核心，经
`sunuefi_esp` 上的标准 UKI（systemd-stub direct entry）启动主线 7.3.0 内核，
再进入 Fedora 45 Cloud 的 btrfs root（`sunuefi_root`）。USB-NCM/SSH root
shell 正常；16 GB 标称内存中 13.8 GiB 对 Linux 可用（其余为固件 carveout）。
KDE Plasma 桌面、Wi-Fi、蓝牙、六扬声器、触控笔与 Adreno 830 GPU 渲染均已
工作，冷启动到桌面约 **10.6 秒**（kernel 1.9 s + userspace 8.7 s）。
`userdata`/`super` 当时未动（128G 扩容见下文），只写 `boot_a` 与
`sunuefi_esp`。HDR/WCG、传感器/计步和 2026-12-12 的 Fedora root
非破坏复现见 [`硬件能力矩阵.md`](硬件能力矩阵.md) 与 [`../repro/`](../repro/)。_

## 启动链

```
ABL
 └─ boot_a = 合体 BOOT（原厂 GKI + 选择器 + 请求页；选 UEFI 时 target=1，清零为 Android 默认）
     └─ BootShim（EMBEDv1）→ 产品 FD 复制到 0xA7100000
         └─ 产品核心（SimpleInit，5 秒倒计时默认 Linux）
             └─ UEFI Boot Manager 扫描 ESP（GPT 类型 EFI_SYSTEM）
                 └─ \EFI\BOOT\BOOTAA64.EFI = 标准 UKI
                     └─ systemd-stub 262.2 direct entry
                         └─ 内核 EFI stub（FDT 来自 DEVICE_TREE_GUID 配置表）
                             └─ ExitBootServices（产品核校验 + 资源退役）
                                 └─ Linux → 内嵌 initramfs → switch_root
                                     └─ Fedora 45 + ttyGS0 root shell
```

## UKI 的构建

宿主机不需要 `ukify`：`tools/mojito_uki.py` 按 systemd v262.2
`pe_add_sections` 的算法，把 `.osrel` / `.cmdline` / `.linux` 作为新 PE 节
追加到 stub 上（节头填进 `SizeOfHeaders` 的空隙，4 KiB VMA / 512 B raw
对齐，`.linux` 带 `CNT_CODE`），并在宿主侧移植了固件的
`PianoUkiImageKernel` 与 direct-entry 恒等性自检。

stub 用 Debian `systemd-boot-efi_262.2-1_arm64.deb` 里的
`linuxaa64.efi.stub`（sha256 `7c9e61a5…`，与 SunUEFI `config/release.json`
的固定值一致）：

```bash
python3 tools/mojito_uki.py --stub linuxaa64.efi.stub \
    --image arch/arm64/boot/Image \
    --cmdline-file uki_cmdline.txt --out BOOTAA64.EFI
```

ESP 是 1 GiB FAT32（卷标 `SUNUEFI_ESP`），只放
`\EFI\BOOT\BOOTAA64.EFI`。用你自己的 EDL/fastbootd 通道写
`sunuefi_esp`，整分区回读哈希核对。

## 固件侧修改（ProductCore / 内存图）

产品核原本依赖 SunUEFI 自家 SEC 生成的 cold-memory HOB
（`uefi/handoff/early-memory` + BootShim cold objects + SMEM 清单）。
Mu-Silicium 的 mojito 平台包没有这个生产者，因此本轮做了三处 bring-up
降级，并在启动早期补装 FDT 配置表：

1. **无 cold-HOB 时降级内存契约**（`PianoProductMemory.c`）：
   `PianoProductMemoryCheck` 改用实时 EFI 内存图的稳定总量；
   `ValidateCode` 跳过 Capture 但保留 Snapshot/CPU 页表/GCD 校验；
   `ApplyDtb`/`ValidateDtb` 跳过改写；`TablePage` 的页表台账检查降级为
   实时描述符类型 + PAR 翻译校验。cold-HOB 存在时严格路径不变。
   （正式做法仍是移植 `early-memory`，之后可删掉这些降级。）
2. **安装 `DEVICE_TREE_GUID` 配置表**（`PianoProductCore.c`）：Linux EFI
   stub 只认 `dtb=` 或该表；现在启动早期把校验过的 ABL 交接 FDT 装进去。
3. **内存图**（`Library/MemoryMapLib/MemoryMapLib.c`）：原表来自
   piano，低 4 GB 里只有约 424 MB 常规内存，Linux 在 UEFI 下 1.5 秒就
   OOM。修法：保留本机 `xbl_config` 的保留/设备项，把 ABL `/memory`
   的真实 DRAM 减去已描述区间后作为 `EfiConventionalMemory` 追加。
   工具：`tools/mojito_memory_map.py`（见下）。

### 内存图工具

先在 ABL 链路的 Linux 里取出真实 `/memory`：

```bash
cat /proc/device-tree/memory/reg > memory.reg        # 原始二进制
# 串口场景：base64 /proc/device-tree/memory/reg > memory.b64
```

再合并（幂等，可重复执行）：

```bash
python3 tools/mojito_memory_map.py \
  --map "$SUNUEFI_ROOT/upstream/Mu-Silicium/Platforms/Xiaomi/mojitoProductPkg/Library/MemoryMapLib/MemoryMapLib.c" \
  --memory-reg memory.reg
```

mojito 的结果是 45 个原有描述符 + 11 个 DRAM 描述符，合计 14.27 GiB
（高段从 `0x8_80000000` 起）。设备标称 16 GB，bootloader 的 `/memory`
范围合计 15.37 GiB，内核 `MemTotal` 为 14,473,636 kB ≈ 13.8 GiB；差额是
XBL/TZ/Gunyah 与 DT `reserved-memory` 的固件 carveout（Android 同机也是
同一量级）。

## 内核侧修改

1. `arch/arm64/kernel/y900_acm_fdt.h`：`chosen_properties` 增加
   `linux,uefi-system-table`、`linux,uefi-mmap-start`、`-size`、
   `-desc-size`、`-desc-ver`。否则合并后的 FDT 丢掉 EFI 交接属性，内核判为
   非 EFI 启动，在 `check_mmu_enabled_at_boot` 直接 panic
   （“Non-EFI boot detected with MMU and caches enabled”）。ABL 链路
   MMU 关闭，所以从未暴露。
2. 内核命令行关闭 `qcom_scm.probe_edl_return`（Debian 调试补丁的 600 秒
   定时器会把健康系统 `emergency_restart` 进 9008），并固定 `selinux=0`；
   调试用的 `initcall_debug`/`loglevel=8` 不再保留。当前 cmdline 以
   `repro/configs/linux-mojito.fragment` 和 UKI cmdline 文件为准。

## 后续硬件补齐（2026-12-07 深夜）

以下都在同一套 UEFI 链路 + Fedora root 上实机验证。所有专有固件均从
**你自己的设备**提取，本仓库不包含；蓝牙地址等身份数据请用 root-only
的本地文件提供，不要提交。

- **显示 / GPU**：移除 `msm`/`dispcc`/`ktz8866`/`panel` 等命令行
  blacklist，DPU/DSI 原生接管 3840×2560 面板，触摸可用。Adreno 830 需要
  本机原厂签名 `gen80000_zap.mbn`（通用 linux-firmware 版被 TZ 以 -22
  拒绝），且内核 `MSM_PARAM_CHIP_ID` 必须只报基 ID（不拼 speedbin），
  Mesa/freedreno 才能绑定：KWin 使用 `freedreno / Adreno (TM) 830 /
  OpenGL ES 3.2`。
- **Wi-Fi（Peach/WCN7861 ath12k）**：固件七件套从本机 modem 分区
  `image/peach/` 提取，其中 `amss.bin` 必须是完整 `amss20.bin` 容器
  （MHI BHI 镜像，内部为 M3/SBL + Hexagon AMSS），`m3.bin` 必须是
  `phy_ucode20.elf`（PHY ucode），而不是上游 WCN7850 的 m3。加载顺序为
  `pwrseq_qcom_wcn` → `pci_pwrctrl_pwrseq` → `ath12k` → `ath12k_wifi7`；
  NetworkManager 接管后自动连网，开机约 11 秒出现接口。
- **蓝牙（WCN7861 QCA）**：固件用本机 `bluetooth` 分区的
  `brhbtfw20.tlv` + `brhbtnv20.bin`（不是上游 WCN7850 的 hmt 版本）。
  地址在**第一次 setup 内**由 `hci_uart` 的 `qca_bdaddr` 模块参数写入
  （root-only modprobe.d），避免用户态 provisioning 触发第二次完整固件
  setup；开机约 30–35 秒 Powered，BR/EDR + LE + secure-conn + WBS + CIS
  均在位。
- **六扬声器（AW88461）**：ACF 取自本机 vendor 镜像的
  `firmware/aw882xx_acf.bin`；拓扑按公开的 `audioreach-topology` 模板
  （`TB522FU.m4`）用 `m4` + `alsatplg` 编译为
  `qcom/sm8750/TB522FU-tplg.bin`；UCM 装到 `/usr/share/alsa/ucm2/`。
  `snd_soc_wcd939x` 必须随 modules-load 提前加载，否则声卡会因
  “codec dai not found” 一直 deferred。桌面出现 “Internal speakers”
  默认 sink，音量上限按参考保护限制在 767/1023。
- **触控笔（NVTCapacitivePen）**：笔设备本就有，但 DT 没有
  `touchscreen-x-mm/y-mm` 时驱动不给 ABS_X/Y 设 resolution，libinput 会
  忽略整个 tablet。给 `nt36536` 的 TB522FU 变体加面板物理尺寸回退
  （275×183 mm）后，ABS resolution 非零，KWin 接受笔事件。
- **启动时间**：`/efi` automount 因 ESP 的 4K 扇区 FAT 在 Linux vfat 下
  不可挂载（并拖死 dbus-broker 的 mount namespace），已 mask；
  内核按根因补 `CONFIG_ZRAM=m`/`CONFIG_ZSMALLOC=m`（8 GiB lzo-rle swap）；
  `unbound-anchor` 不再阻塞启动；WCN 电源序列在 udev 前显式加载。
  实测 `systemd-analyze`：kernel 1.9 s + userspace 8.7 s = **10.6 s**，
  `graphical.target` 8.7 s、KWin 约 8 s；完整到桌面约 10.6 s。

  Fedora 侧另有一个 tty2 控制台问题（2026-12-08 定位/修复）：
  `mojito-boot-fixes.timer`（`OnBootSec=120s`）会在图形会话起来后重启
  logind，`plasmalogin` 的 `Relogin=true` 会再开一个 autologin 落到 tty2，
  抢走 VT/DRM，屏幕变成启动控制台。配置包已删除 timer、
  `mojito-boot-fixes.service` 提前到 plasmalogin 之前、`Relogin=false`
  （见 `repro/fedora/README.md`）。

### 后续内核侧改动（相对参考内核树）

- `adreno_gpu.c`：`MSM_PARAM_CHIP_ID` 只报基 chip ID（A830）。
- `ath12k`：去掉 FW_INIT 后的固定 `msleep`；QMI 超时放宽（诊断用）；
  `ath12k_core_reset` 在 WMI ready 前也收集/上传 RDDM coredump。
- `hci_qca.c`：新增 `qca_bdaddr` 模块参数（0400），在 `qca_setup`
  第一遍固件下载后直接写控制器地址并同步 `hdev->bdaddr`。
- `nt36536`：TB522FU 变体增加 `panel_x_mm`/`panel_y_mm` 回退。
- 内核配置：`CONFIG_ZRAM=m`、`CONFIG_ZSMALLOC=m`（其余参考
  `tb522fu-debian` 的补丁栈与 `ram-probe.fragment` 不变）。


## 双启动与 128G 扩容（2026-12-07 实机验证）

> **⚠️ 2026-12-08 复查（重要）**：此前这里写 128G 的 f2fs partial-shrink
> “造成应用数据/模块配置被清零”；同日复查**撤回**该结论——搜狗是
> 空 MMKV 库、模块 `module.prop` 是模块自己写坏、dropbox 是未写入的
> extent，均非文件系统损坏。shrink 仍是 WIP、没有安全证明；保留
> Android 数据者先做完整块级备份，详见
> [`警告-128G-userdata-风险.md`](警告-128G-userdata-风险.md)。

**双启动**：`boot_a` 是以原厂 GKI 为基座的合体镜像（只改 `code1`
跳到选择器，Android 分支跳回原厂 `stext` `0x1D16068`）。请求页为零时
默认 Android；3 秒选择页按音量下+电源进 UEFI。此前构建脚本的
`make clean` 没带实际 `OUT` 目录，复用了主线内核的选择器
（`stext 0x1B990F0`），Android 跳进内核中段卡死；脚本已改为
`make clean OUT=...` 并校验选择器的 `(SEL_KREL, STEXT, SHIM_KREL)`
字面量。

**写入通道**：请求页/`boot_a` 必须走 EDL（LUN 4）或等价的可写通道。
从 Fedora/Linux 用 dd 写 `boot_a` 会被 UFS boot LUN **静默丢弃**——
dd 返回成功、cache 读回也变，但重启后仍是旧值（2026-12-08 实测）。

**userdata 414G→318G**：设备 GKI 的 f2fs 没有
`F2FS_IOC_RESIZE_FS`（BTF 无符号，实测 ENOTTY），不能在线收缩；
上游 f2fs-tools 1.16/master 只支持扩容。使用 f2fs-tools
`origin/dev` 的 partial-shrink WIP（含 free-space 检查）：

- 在 TWRP 中解密 userdata；`twrp set tw_mtp_enabled 0`（MTP 会占住
  `/data`，导致 `umount` busy），`twrp unmount /data`；
- 用静态 arm64 的 `fsck.f2fs` 先检查；`resize.f2fs -F -s -t
  <new sectors>` 对解密后的 `/dev/block/dm-*` 离线收缩；再 fsck；
- 改 GPT：userdata 保留 start/type/unique GUID/name，缩小到 318G；
  在尾部新建 96G 分区（Linux filesystem）。

**如果仍要尝试，必须先做完整块级 userdata 备份**；该 WIP 不是上游稳定
功能。本机当时 fsck 前后通过、`/data` 318G、大部分数据在；2026-12-08
曾怀疑部分应用数据/模块配置被清零，同日复查确认这些都是误判（空 MMKV
库、模块自写坏、未写入 extent），**没有发现可归因于 shrink 的损坏**。
但“当时能开机/大部分数据在”仍不等于“已证明无损”，要保留数据就不要
跳过完整备份。

**Linux 空间**：`sunuefi_root` 的 32G 与新 96G 分区用
`btrfs device add -f /dev/sda19 /` 合并为 **128G btrfs**（root 子卷
`/root`，`/home` 在 root 上）。initramfs 必须显式
`mount -o subvol=root,device=/dev/sda19 /dev/sda17 /newroot`，否则内核
不会扫描第二块设备；生成 initramfs 时要优先使用该形式。`df /` = 128G；
请求页清零默认 Android。

## 回退

- 默认 Android：请求页清零（用 EDL 写整分区镜像；Linux dd 不可靠）；
  3 秒选择页按音量下+电源可临时进 UEFI。
- 回纯原厂 Android（不含 UEFI）：用 EDL LUN 4 写回原厂 `boot_a.img`
  （用你备份的哈希核对）；合体镜像本身已能进 Android，通常不需要。
- `sunuefi_esp` 无关键数据，可随时重写。

## 已知限制

- 产品核的内存契约仍是降级状态；正式移植 `early-memory` 后应恢复严格校验。
- Wi-Fi/蓝牙/扬声器的专有固件与蓝牙地址必须由用户从自己的设备提取/私有
  配置，本仓库不含；换固件后需重启（udev 不会为已存在设备重跑 probe）。
- ESP 是 4K 扇区 FAT32：UEFI 能读、Linux vfat 不能挂载；运行期不需要
  `/efi`，因此 mask 了 `efi.automount`/`efi.mount`。
- zram 需要内核 `CONFIG_ZRAM=m`（本机已构建并安装；fragment 已补
  `CONFIG_ZRAM=m`/`CONFIG_ZSMALLOC=m`，见
  `repro/configs/linux-mojito.fragment`）；未开该模块时 zram-generator
  会等 `dev-zram0.device` 很久，拖慢启动。
- **时间 / RTC**：Fedora Cloud 默认 UTC，作者机设为 `Asia/Shanghai`。
  这块板的 PMIC RTC 对 AP **只读**：raw 写返回 `EPERM`，EFI 变量存储
  也是 `ro`（写 `RTCInfo` 返回 `EROFS`），产品核
  `PianoNvRuntimeWriteCheck` 禁止 runtime NV 写入；试过把 offset 存 PMIC
  SDAM，当次 boot 有效但重启被 XBL 清 0。因此 Linux 侧没有可持久化的
  硬件 RTC 存储，`hwclock -w` 不可用，`RTC time` 永远读 1970。构建包用
  `fake-hwclock`（只保存 NTP 已同步时间）+ 1 分钟 timer +
  `mojito-time-sync.service`（网络上线后 `chronyc waitsync`/`makestep`）
  兜底；系统时间在 NTP 后正确。要让硬件 RTC 真持久化，需要改
  PMIC/UEFI 固件权限或提供可写 nvmem/EFI offset，这是平台固件任务，
  不是 Fedora 配置能解决的。
- 扬声器音量上限按参考保护限制在 767/1023；DSP speaker protection 未启用。
- **suspend / DPMS 仍不可靠**：s2idle/deep 都唤不醒，面板 DPMS off/on
  可能黑屏/花屏。作者机的安全配置是电源键 NoAction（**历史记录**：2026-12-15 起电源键已改为切换屏幕开关，见 README）、关闭空闲熄屏/调暗/
  自动休眠（`repro/fedora/powerdevil-safe.conf`），关机用长按电源。
  笔的长期压感/倾斜精度仍待进一步验证。
- **128G 是 btrfs 总量**：`sunuefi_root`（32G）与 `sunuefi_extra`（96G）
  用 `btrfs device add` 合并；`/home` 在 root 子卷里，与 `/` 共享这
  128G，不是独立的 96G 分区。f2fs 缩小用的是 f2fs-tools WIP；2026-12-08
  复查未发现可归因的数据损坏，但仍没有安全证明，**要保留 Android 数据
  就先做完整块级备份**，详见
  [`警告-128G-userdata-风险.md`](警告-128G-userdata-风险.md)。
- 未签名 AVB，只适用于已解锁设备。
