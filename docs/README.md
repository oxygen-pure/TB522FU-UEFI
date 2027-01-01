# 文档

[项目首页](../README.md) 介绍项目与快速开始，[项目状态](status.md) 列出
Fedora 45 与 Windows 11（WOA）当前可用范围与未完成项。

## 我想了解现状

| 页面 | 内容 |
| --- | --- |
| [项目状态](status.md) | 当前固件、启动/安装、Fedora 与 Windows 功能状态、待完善项 |
| [硬件能力矩阵](硬件能力矩阵.md) | 逐项硬件证据与 Fedora 45 实测（含未标定/未验证项） |
| [WOA 进展](WOA-进展.md) | Windows/WinPE 线按时间倒序的调试日志、根因与指纹（最新 2027-01-01） |
| [WOA cleanroom 26300](../repro/woa/cleanroom-26300/README.md) | 官方 26300 ISO cleanroom 的标准流程、脚本与实测结果 |
| [交接 2026-12-28 WOA](交接-2026-12-28-woa.md) | WOA 线 2026-12-28 历史快照（当前状态见 status.md）；DWM 修复、蓝牙/功耗遗留、宿主机迁移交接 |
| [可复现性审计 2026-12-31](审计-2026-12-31-可复现性.md) | 全仓文档/脚本审计：已修阻断项、未脚本化/手工流程计数、过时项同步、历史泄露与外部依赖风险 |

## 我想安装、刷入或恢复

| 页面 | 内容 |
| --- | --- |
| [刷入与恢复](刷入与恢复.md) | 备份、EDL 写 `boot_a`、请求页、回 Android、9008 恢复与 OTA |
| [实验 8：已装 Linux](实验8-已装Linux.md) | Fedora 45 经 UEFI/UKI 启动的完整记录与限制 |
| [设计说明](设计说明.md) | 合体 BOOT 布局、选择器、EMBED 记录、请求页与触摸服务 |
| [128G 风险说明](警告-128G-userdata-风险.md) | f2fs partial-shrink 复查结论与仍然成立的风险 |
| [移植记录](移植记录.md) | 早期硬件坑、实验与 2026-12 里程碑（历史记录） |

## 我想构建或复现

| 页面 | 内容 |
| --- | --- |
| [完整复现指南](../repro/REPRODUCE.md) | 构建、刷写、验证总清单与版本/哈希记录 |
| [标准复现流程](../repro/RUNBOOK.md) | 从缩分区后的线性安装流程（合体 BOOT + Fedora） |
| [UEFI 复现说明](../repro/uefi/README.md) | 产品 FD/SimpleInit 构建顺序、补丁列表与指纹 |
| [WOA 复现索引](../repro/woa/README.md) | Windows 驱动、cleanroom、固件与编译说明的总入口 |
| [验证清单](../repro/verify/README.md) | 逐项打勾的验证命令与作者机期望哈希 |
| [阶段存档索引](../repro/uefi/stages/README.md) | acpi160–acpi228 各阶段记录与状态 |
| [工具说明](../tools/README.md) | 合体镜像、UKI、GPT、内存图等脚本及环境变量 |
| [第三方来源](../THIRD_PARTY.md) | 上游仓库、提交与许可 |

## 目录约定

| 目录 | 内容 |
| --- | --- |
| `docs/` | 项目状态、设计说明与调试档案 |
| `repro/uefi/` | UEFI 产品 overlay 源码快照、补丁、阶段存档 |
| `repro/woa/` | WOA 各驱动源码/构建脚本与 cleanroom 流程 |
| `repro/kernel/`、`repro/configs/` | Linux 内核补丁、配置与内核构建 |
| `repro/fedora/`、`repro/audio/`、`repro/camera/`、`repro/sensors/`、`repro/display/`、`repro/iris/` | Fedora root、音频、相机、传感器、HDR、视频编解码复现 |
| `repro/device/`、`repro/verify/` | 设备侧自备 dump 清单与验证清单 |
| `tools/` | 宿主机 Python/Shell 工具 |
