# 复现素材

按两条线组织：**Fedora 45（Linux）** 与 **Windows 11 ARM64（WOA）**，共同
使用同一份 UEFI 固件（`uefi/`）。

| 目录/文件 | 内容 |
| --- | --- |
| [REPRODUCE.md](REPRODUCE.md) | 构建、刷写、验证总清单（含版本、哈希、历史 clean-room 记录） |
| [RUNBOOK.md](RUNBOOK.md) | 从缩分区后起点安装合体 BOOT + Fedora 的线性流程 |
| [verify/README.md](verify/README.md) | 逐项打勾的验证清单与作者机期望哈希 |
| [uefi/README.md](uefi/README.md) | UEFI 产品 FD/SimpleInit 构建顺序、补丁列表、acpi221 基线与 acpi228 EBS 诊断指纹 |
| [uefi/stages/README.md](uefi/stages/README.md) | acpi160–acpi228 各阶段说明与存档索引（当前运行 acpi228） |
| [woa/README.md](woa/README.md) | WOA 驱动源码、cleanroom 26300、编译与安装说明的总入口 |
| [kernel/README.md](kernel/README.md) | 主线内核补丁清单与说明 |
| [configs/](configs/) | 内核 fragment、内核构建脚本、initramfs 生成器 |
| [fedora/README.md](fedora/README.md) | Fedora 45 root 构建、配置包与设备侧原位安装 |
| [audio/README.md](audio/README.md) | ALSA UCM 与 AudioReach 拓扑（六扬声器/麦克风） |
| [camera/README.md](camera/README.md) | libcamera OV02B10 软件 ISP、AE helper 与 PipeWire |
| [sensors/README.md](sensors/README.md) | SSC 传感器链路（hexagonrpcd/libssc/iio-sensor-proxy） |
| [display/README.md](display/README.md) | HDR/WCG 验证片源与显示相关脚本 |
| [iris/README.md](iris/README.md) | Iris 视频编解码运行时 overlay 与固件安装 |
| [device/README.md](device/README.md) | 必须由复现者从自己设备提取的 dump/固件清单 |
| [patches/](patches/) | 其他设备侧/Runtime 补丁（Adreno chip-id、ath12k、HCI、笔） |
