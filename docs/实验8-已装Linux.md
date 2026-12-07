# 实验 8：已装 Linux（UKI）—— Fedora 45 经 UEFI 启动

_2026-12-07。结果：通过。设备从合体 BOOT 的 UEFI 分支进入产品核心，经
`sunuefi_esp` 上的标准 UKI（systemd-stub direct entry）启动主线 7.3.0 内核，
再进入 Fedora 45 Cloud 的 btrfs root（`sunuefi_root`），USB CDC-ACM 串口
root shell 正常，13 GiB 内存可见。`userdata`/`super` 未动，只写 `boot_a`
与 `sunuefi_esp`。_

## 启动链

```
ABL
 └─ boot_a = 合体 BOOT（原厂 GKI + 选择器 + 请求页 target=1）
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
（高段从 `0x8_80000000` 起）。内核 `free -h` 显示 13 GiB。

## 内核侧修改

1. `arch/arm64/kernel/y900_acm_fdt.h`：`chosen_properties` 增加
   `linux,uefi-system-table`、`linux,uefi-mmap-start`、`-size`、
   `-desc-size`、`-desc-ver`。否则合并后的 FDT 丢掉 EFI 交接属性，内核判为
   非 EFI 启动，在 `check_mmu_enabled_at_boot` 直接 panic
   （“Non-EFI boot detected with MMU and caches enabled”）。ABL 链路
   MMU 关闭，所以从未暴露。
2. 内核命令行关闭 `qcom_scm.probe_edl_return`（Debian 调试补丁的 600 秒
   定时器会把健康系统 `emergency_restart` 进 9008），并固定 `selinux=0`；
   最终构建不带 `initcall_debug` / `loglevel=8` / `panic=0`。

## 回退

- 默认回 ABL-Linux 分支：合体镜像的请求页归零后写回 `boot_a`；3 秒选择
  菜单仍可临时选 UEFI。
- 回原厂 Android：写回原厂 `boot_a.img`（用你备份的哈希核对）。
- `sunuefi_esp` 无关键数据，可随时重写。

## 已知限制

- 产品核的内存契约仍是降级状态；正式移植 `early-memory` 后应恢复严格校验。
- Fedora 侧网络（ath12k）、键盘、桌面未配置。
- 显示在 UEFI 下走 simpledrm/fbcon；DPU 驱动仍被命令行 blacklist。
- 未签名 AVB，只适用于已解锁设备。
