# UEFI 移植：Lenovo Y900 13（TB522FU / SM8750P）

> 设备：联想拯救者 Y900 13（认证型号 TB522FU，项目代号 mojito）
> SoC：Qualcomm SM8750P（platform `sun`）
> 基座：TianoCore / Mu-Silicium；参照 Project SunUEFI（小米 Pad 8 Pro，同 SoC）
> 状态：**合体 BOOT + 开机选择页 + 产品核心（SimpleInit、USB fastboot、UFS）已实机打通**
> 日期：2026-12-06

## 这是什么

一套面向 TB522FU 的 UEFI 移植工程：把 TianoCore/Mu-Silicium 的 UEFI 产品
装进设备的**合体 BOOT**——原厂 Android 内核与分区完全不动，开机时出现
3 秒选择页，可选 Android 或 UEFI。UEFI 侧提供 SimpleInit 中文菜单、
USB fastboot 服务与 UFS/GPT 访问，并已能从镜像内加载产品应用载荷。

## 已验证的里程碑

| 里程碑 | 结果 |
|---|---|
| 显示继承 3840×2560 | ✅ 实机（非 piano 的 3200×2136） |
| 原厂 Foundation 18 个 DXE 模块 | ✅ 18/18 加载成功（含 SCMI 链） |
| ClockDxe 5 字节延后补丁保住画面 | ✅ |
| 物理音量键（SPMI/PMIC 直读） | ✅ |
| SimpleInit 中文菜单 3840×2560 | ✅ 实机 |
| USB DWC3 fastboot + UFS GPT | ✅ `SunUEFI-piano`，`partition-size:boot_a` |
| 产品 RAM 日志（`oem ramlog`） | ✅ 主机可取回 |
| **合体 BOOT + 开机选择页** | ✅ 默认 Android；音量下+电源进 UEFI |

## 核心设计（合体 BOOT）

```
boot_a（96 MiB）:
  原厂 BOOT v4 头（仅 kernel_size 更新）
  原厂 Android GKI（原样；code1 改为跳选择器）
  [span]          请求页（4 KiB；零=Android，target=1 → UEFI）
  [span+0x1000]   选择器（64 KiB 槽位；绘制/按键/3 秒倒计时）
  [span+0x11000]  扩展 BootShim（写 SUNUEFI-EMBEDv1，搬运 FD 到 0xA7100000）
  产品 FD（3 MiB）
  APPv1 载荷（64 B 头 + SimpleInit 26.8 MB）
  原厂 AVB vbmeta 与 footer 逐字节保留
```

- Android 分支：直接跳原厂 `stext`，寄存器/DTB/initrd 原样。
- UEFI 分支：选择器 → BootShim → EDK2 → ProductCore；应用载荷从
  `0xA7FFF100` 的 EMBED 记录读取并校验（v4 的 boot ramdisk 会被 ABL 忽略，
  vendor_boot 不可改，init_boot 太小——EMBED 是唯一可行通道）。

## 文档

- `里程碑与证据.md`：硬件发现、实验记录、哈希与日志证据。
- `合体BOOT与选择页.md`：布局、选择器实现、EMBED 记录、恢复路径。
- `许可与合规.md`：上游来源、许可矩阵、GPL 方案、不可分发内容。
- `发布清单.md`：公开仓库检查项。

## 许可（摘要）

- 本项目自身代码：**GPL-2.0-only**（整体兼容方案 A）；第三方文件保留各自许可
  （BSD-2-Clause-Patent 等，均与 GPL 兼容）。
- 源自 Project SunUEFI 的文件保留其 SPDX 与版权；Qualcomm/联想原厂二进制
  **不随仓库分发**。
- 详见 `许可与合规.md`。

## AI 协作声明

设备所有者主导决策与全部真机操作；两位 AI 协作者参与实现：

- **GLM-5.3-Flash**：早期实验 1–4（合体 BOOT 直通、请求页、显示几何、Foundation、按键）。
- **DeepSeek Flash**（两次会话）：产品核心编译、v3/合体 BOOT 载荷投递、RAM 日志、
  开机选择页与资料整理。
