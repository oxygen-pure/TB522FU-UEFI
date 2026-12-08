# 警告：128G 方案（f2fs 缩小 userdata）会造成数据丢失

_2026-12-08。作者机实测，不是理论风险。_

## 结论

**如果你在意 Android 数据，不要使用 128G 方案里的 f2fs partial-shrink。**
它用 f2fs-tools `origin/dev` 的 WIP `resize.f2fs -F -s` 离线缩小
`userdata`；作者机在缩小后出现多个文件“大小/mtime 都在、内容变成 0”的
损坏。

## 作者机观察

- 搜狗输入法 `com.sohu.inputmethod.sogou.oem` 的 13 个文件
  （`files/mmkv/*` + `files/dict/inputstatic.dat`）内容清零，mtime 仍是
  11-14 / 12-02（缩小前）。
- KernelSU 模块 `CRecordEvolution`、`droidspaces` 的 `module.prop`
  被清零（前者前缀 0、后者全 0），导致 `ksud` 解析崩溃、模块显示
  unknown。
- `/data/system/dropbox` 的一个文件清零。
- f2fs 总扇区 `83,361,792` ≈ 318 GiB；这些文件已分配 4 KiB 块，不是
  稀疏文件；`dmesg` 没有 f2fs I/O error；新写 4 MB 随机文件、写小文件
  都校验通过——**损坏是历史性的，不是当前写入故障**。
- 高度怀疑是 partial-shrink 把部分已分配块当成空闲块清零/未迁移；
  Fedora/UEFI 使用独立分区，没有写 `/data`，基本可以排除。

## 谁不要用

- 想保留 Android 应用数据、设置、词库、KernelSU 模块配置的人。
- 想“无痛复现”的人：目前没有经过验证的无损 shrink 路径。

## 安全替代

1. **不缩 userdata**：保留 32G `sunuefi_root`，Linux 的 `/home` 放
   `sunuefi_extra` 96G 或外置存储；这是作者机原来的 32G + 96G 布局。
2. 如果一定要 128G root：**完整块级备份 userdata → 重建/扩大分区 →
   恢复数据**，不要用 partial-shrink 原地缩。
3. 任何情况下先做**完整** userdata 备份（不是 1.14 GiB 的元数据快照）；
   备份要能完整恢复并校验。

## 已经缩了怎么办

- 立即备份当前 `/data`；不要再 resize / fsck / 清数据。
- 进 recovery 解密 userdata，离线 `fsck.f2fs -f` 检查/修复元数据
  （修复前先备份）。
- 受影响应用清数据/重装；KernelSU 模块用原包重装（droidspaces 可用
  APK 自带的 `assets/boot-module/module.prop`）。
- 目前没有自动恢复被清零文件内容的办法。

## 文档状态

作者机仍是 318G userdata + 128G root，但这不代表数据安全；在本警告撤销
前，公开文档中的“128G 成功”只表示分区/挂载成功，不表示数据无损。
