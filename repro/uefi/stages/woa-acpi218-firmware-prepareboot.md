# WOA acpi218：GPU/ADSP 初始化改为 Windows PrepareBoot，修复 Fedora 启动

> 阶段索引与当前状态见 [README](README.md) 与 [docs/status.md](../../../docs/status.md)。

**状态：2026-12-21 实机验证。** 在 acpi217 基础上把 UEFI 的 GPU ZAP
认证与 ADSP PAS/PIL 加载从 ProductCore 早期无条件执行，移到
`PrepareBoot` 的 Windows 路径，修复 Fedora 启动回归。

## 1. 现象

Fedora 从 SimpleInit 启动后会滚内核 log，随后黑屏并重新走启动流程。
Fedora 最后一次明确验证是在 acpi180；其后 acpi181–acpi217 加入了
UEFI 触摸/按键/USB/Wi‑Fi/GPU/ADSP/144Hz 等改动，期间没有回测 Fedora。
ESP 的 `\EFI\BOOT\BOOTAA64.EFI` 仍是 clean-room Fedora UKI（内嵌 DTB +
`acpi=off`，命令行含 `panic=5 oops=panic softlockup_panic=1
hung_task_panic=1`，任何 kernel panic/oops 都会在 5 秒后自动重启），
`sunuefi_root`/`sunuefi_esp` 分区本身完好。

## 2. 根因

用临时诊断 UKI（同一内核加 `console=ttyGS0 ignore_loglevel` 并启用
`CONFIG_U_SERIAL_CONSOLE=y`）抓 USB CDC-ACM 串口日志，启动到约 3.7 秒时
日志停在：

```
remoteproc remoteproc0: powering up adsp
remoteproc remoteproc0: Booting fw image qcom/sm8750/lenovo/tb522fu/adsp.mdt, size 8604
```

之后无 panic 文本即中断并复位。原因是 acpi216 的 `MojitoAdspInit()` 在
ProductCore 早期就通过 PAS/PIL 加载并认证了 ADSP；`PAS_AUTH_AND_RESET`
成功后 TZ 对 ADSP carveout（`0x9EE00000..0xA4400000`）开 XPU 保护。
Fedora 主线的 `remoteproc_adsp`（`qcom_q6v5_pas`）启动时再次把
`adsp.mdt` 写入同一块 carveout，触发保护/系统复位，形成重启循环。
同样，acpi208 的 `MojitoGpuInit()` 也会提前认证 GPU ZAP 并写入
GPU micro-code carveout；Linux 的 Adreno 驱动同样会自行加载 ZAP/GPU
固件，因此一并延后。acpi217 的显示时序初始化未造成此问题。

## 3. 修复

产品树补丁
[`woa-win-firmware-prepareboot.patch`](../patches/woa-win-firmware-prepareboot.patch)：

1. `PianoProductCore.c`：移除早期的 `(VOID)MojitoGpuInit();` 和
   `(VOID)MojitoAdspInit();` 调用（保留 `MojitoPcieInit()` 和
   `MojitoDisplayTimingInit()`）；
2. `PianoUsbController.c`：引入 `MojitoGpuInit.h`、`MojitoAdspInit.h`；
   在 `PianoUsbControllerServicePrepareBoot()` 已有的路径分类
   `IsWinPath || !IsLinuxPath` 分支中，首次以静态标志只执行一次：
   `MojitoGpuInit(); MojitoAdspInit();`。
   Fedora/UKI 路径（`PathLooksLikeLinux`，匹配
   `BOOTAA64`/`.linux`/`SimpleInit`）跳过这些 Windows 专用初始化，让
   Linux remoteproc/GPU 驱动自行加载 ADSP/GPU 固件。

补丁应用顺序在 `woa-display-144.patch` 之后（`woa-win-firmware-prepareboot`
为补丁表第 10 个）。

## 4. 实机验证

**Windows 侧（刷入 acpi218 后）**：

- `ACPI\HMRG0830\0` GPU 设备 OK，`qcom_gpu` Running；
  `Win32_VideoController`：3840×2560、`CurrentRefreshRate=144`、
  `MinRefreshRate=30`/`MaxRefreshRate=144`
- `ACPI\MJTB0001\0` 电池 OK，`mojito_batt` Running，`Win32_Battery`
  返回真实电量（验证时 63%）
- `mojito_bl`、`mojito_touch`、`mojito_refresh` 均 Running

**Fedora 侧（恢复原版 ESP UKI 后从 SimpleInit 启动）**：

- 进入 KDE 桌面；`systemctl is-system-running` = `running`，无 failed unit
- `plasmashell` / `kwin_wayland` 正常运行
- `remoteproc0 adsp running`（Linux 自行加载/启动 ADSP）
- `msm` 原生显示栈初始化；GMU firmware `v5.1.25` 加载
- `NVTCapacitiveTouchScreen` 输入设备存在
- `free -h`：13 GiB 可用内存 + 8 GiB zram swap

## 5. 指纹

| 产物 | 大小 | sha256 |
|---|---:|---|
| `SILICIUM_UEFI.fd`（product FD） | 3,145,728 B | `c90216f9ba64eb95474b88711c56f305c3eb8a38f4faa025dac8a898083fb647` |
| 合体 BOOT target=1（seq=218） | 100,663,296 B | `cf5fb6155e2cd7f32d2c789af68317e4182c14cc84191d8cd355ccf3a83ad91d` |
| 合体 BOOT 零请求页 | 100,663,296 B | `e647177558cc45356c507a4269c1110b5a722e2200fecbabc4f4ce18b90489ea` |
| `woa-win-firmware-prepareboot.patch` 改动 | — | 见 [`../patches/woa-win-firmware-prepareboot.patch`](../patches/woa-win-firmware-prepareboot.patch) |

- 写入 `boot_a` 前备份为 acpi217 target=1 / seq=217
  （`dd9b3adc98307686d5e3691303eabe88e0155c01d70d4fac3c6ed535de93eabe`），
  EDL 写入后整分区回读哈希与 target=1 一致。
- 原版 Fedora UKI 已恢复到 `sunuefi_esp`；诊断 UKI 仅用于抓取上述
  remoteproc 停止位置。

## 6. 复现与边界

- 按 [`../README.md`](../README.md) 的构建顺序应用补丁（含
  `woa-display-144.patch` 之后的 `woa-win-firmware-prepareboot.patch`），
  `DeviceBuild.py build` 生成 FD，再装配合体 BOOT 并写请求页
  target=1 / seq=218，EDL 写入 `boot_a`。
- Windows 侧 GPU/ADSP 驱动与测试证书不随仓库分发；ADSP 原厂 68 文件、
  `gen80000_zap.mbn` 与 Fedora UKI 由复现者自备。
- 本次未重跑从零 clone；作者机在现有 acpi217 产品树上应用新补丁并重建
  FD 成功，Windows 与 Fedora 均实机验证；Android 原生路径本次未重测。
