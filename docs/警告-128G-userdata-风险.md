# 128G 方案（f2fs partial-shrink）风险说明与作者机复查

_2026-12-08 初版；同日复查后**撤回**“实测造成数据丢失”的结论。
2026-12-22 补注：2026-12-16 起 WOA 已将 `sunuefi_root` 缩至 48 GiB 并
划出 80 GiB Windows 分区（2026-12-24 进一步调整为 A 方案 24 GiB root + ~285 GiB Windows）；本文的 128G 方案为历史方案，仍采用者需按本文
风险自行处理。_

## 复查结论

此前本文称：128G 方案里的 f2fs partial-shrink 在作者机“造成应用数据/
模块配置被清零”。复查后撤回该结论——**逐项检查没有发现可归因于 shrink
的文件系统数据损坏**。当时的“证据”分别是空文件、应用/模块自己写坏的
文件、以及从未写入的 extent，不是“曾经有数据、后来被清零”。

撤回不代表 shrink 已被证明安全：它仍是 f2fs-tools `origin/dev` 的 WIP，
作者机没有完整块级备份，**不能证明对所有数据都无损**。但公开文档不应
再把“数据丢失”写成已实测事实。

## 当时的“证据”逐项复查

### 搜狗输入法的 4 KiB 文件：空 MMKV 库，不是丢失

`/data/data/com.sohu.inputmethod.sogou.oem/files/mmkv/` 下 12 个数据
文件是 4 KiB 全零，但这是 **MMKV 空库的合法形态**：

- MMKV 数据文件前 4 字节是 actual size；这 12 个文件都是 `00 00 00 00`
  （0 条记录）。
- 同目录的 `.crc` 文件都还在，前 4 字节 CRC 也是 0（空数据的 CRC），
  偏移 4 的版本字段是 `01 00 00 00`，其余为 0。
- 同机对照：`com.lerist.andvm` 的空 MMKV 也是 `00000000|00000000`
  （data 头 | crc）；非空的 `com.lenovo.xbb/files/mmkv/mmkv.default`
  则是 data 头 `fa0c0000`（actual size 3322）、CRC `5faca5a5`。
- 第 13 个文件 `files/dict/inputstatic.dat`（8920 B）内容非零，不是
  被清零的词典。
- 这些文件的 mtime/ctime 仍是 11-14 / 12-02，早于 12-07 的 shrink；
  空库在 shrink 前就已存在，不是 shrink 之后被改写。

### KernelSU 模块的 `module.prop`：模块自己写坏，不是 f2fs

`CRecordEvolution` 和 `droidspaces` 的 `module.prop` 确实有零内容，
但时间戳显示它们是 **2026-12-08 当天、shrink 之后**由模块/App 自己
写出的：

| 文件 | 大小 | mtime/ctime |
|---|---|---|
| `CRecordEvolution/module.prop` | 451 B | 2026-12-08 22:13:27 |
| `droidspaces/module.prop` | 179 B | 2026-12-08 17:54:46 |

`droidspaces` 的 179 B 全零、`CRecordEvolution` 是零前缀 + 描述文本，
更像各自安装器/守护进程的写缓冲 bug（例如先建占位文件、后填内容失败）。
同机其他模块（`duck-toolbox`、`phdroid`、`zygisk_lsposed` 等）的
`module.prop` 都正常，也说明不是目录级/文件系统级损坏。

### `/data/system/dropbox` 的 557 B 文件：unwritten extent

`SYSTEM_BOOT@1796540389801.txt` 读出来是 0，但 FIEMAP 显示它只有
一个 **unwritten** extent（`physical=0`、`flags` 含
`FIEMAP_EXTENT_UNWRITTEN`），即文件被创建/预留了大小但从未真正写入。
这不是“写好的 dropbox 内容后来被清零”。

### 块地址与 fsck：都在当前文件系统内

用 FIEMAP 读 12 个搜狗文件的物理块（单位换算成 4 KiB 块）：

| 文件 | physical（字节） | 4 KiB 块号 |
|---|---|---|
| `mmkv/app` | 242,959,986,688 | 59,316,403 |
| `mmkv/settings_mmkv_multi_process` | 242,959,953,920 | 59,316,395 |
| `dict/inputstatic.dat` | 91,909,537,792 | 22,438,852 |

当前 f2fs 的 `block_count` 是 83,361,792 块（318 GiB），这些块号都
**在文件系统内**，不在被截掉的 96 GiB 尾部（旧 414G 的最后约
25,165,824 块）。shrink 前后 `fsck.f2fs -f` 都通过，
`valid_block_count` 不变（0x2935c25），`dmesg` 无 f2fs I/O error，
新写 4 MB 随机文件/小文件校验通过。

## 仍然成立的风险

- partial-shrink 是 WIP，不是上游稳定功能；作者机只做了 1.14 GiB 元数据
  快照，没有完整块级备份。**没有安全证明**，不等于“已证明会丢数据”。
- 如果要在意数据的机器上做 128G：先做完整块级 userdata 备份，或不要
  原地缩（保留 32G root + 96G `/home`，见 `repro/REPRODUCE.md` §7）。
- 已经缩过的机器：目前没有发现可归因的损坏；担心就跑一次离线
  `fsck.f2fs`（先备份）。应用/模块自身的数据问题按应用/模块排查，
  不要归因于 shrink。

## 相关

- 刷写/写入通道：[`刷入与恢复.md`](刷入与恢复.md)
- 复现步骤：[`../repro/REPRODUCE.md`](../repro/REPRODUCE.md) §7
- 实验 8 记录：[`实验8-已装Linux.md`](实验8-已装Linux.md)
