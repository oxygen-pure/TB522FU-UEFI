# TB522FU UEFI（mojito）

联想拯救者 Y900 13（TB522FU，SM8750P）的 UEFI 移植，基于 TianoCore/Mu-Silicium，
参照同 SoC 的 [Project SunUEFI](https://github.com/slwyts/Project-SunUEFI)。

UEFI 以**合体 BOOT** 的形式放在 `boot_a`：原厂 Android 内核保留，开机先出
3 秒选择页，默认进 Android，按音量下 + 电源进 UEFI（可选的 128G 扩容会缩小
`userdata`，见实验 8 文档）。

## 目前可用

- 3840×2560 显示继承（直接用 ABL 初始化好的屏幕，不重新初始化）
- 原厂 Foundation 18 个 DXE 驱动，含 SCMI 时钟链
- 音量键 / 电源键（SPMI 直读，不依赖驱动）
- SimpleInit 中文菜单
- 触摸屏（Novatek NT36536E，GENI SPI + GPI DMA），菜单可直接用手指操作
- UEFI 内 USB fastboot（主机看到 `SunUEFI-piano`）和 UFS/GPT 读写
- 固件日志：`fastboot oem ramlog` + `fastboot get_staged`
- **已装 Linux**：ESP（`sunuefi_esp`）上的标准 UKI 经 systemd-stub direct
  entry 启动主线内核（Fedora 45 实测），16 GB 标称 / 13.8 GiB 可用内存、
  USB-NCM/SSH root shell、KDE Plasma、Wi-Fi、蓝牙、六扬声器、触控笔与
  Adreno GPU 渲染均工作，冷启动到桌面约 8 秒；**Android/UEFI 双启动已实机
  验证**（默认 Android）；Linux 空间 **128G = 32G root + 96G `/home`**
  （128G 扩容的步骤与风险见实验 8）；详见
  [docs/实验8-已装Linux.md](docs/实验8-已装Linux.md)

## 怎么工作

`boot_a` 里依次是：原厂 BOOT 头 → 原厂 GKI（只改了 code1 的跳转）→ 请求页 →
选择器 → BootShim → 产品 FD → 应用载荷。

选择器画在 ABL 留下的 framebuffer 上，用来选 Android 或 UEFI。Android 分支直接
跳回原厂 `stext`；UEFI 分支由 BootShim 把 FD 搬到 `0xA7100000`，在 `0xA7FFF100`
写一条 EMBED 记录，产品核从这条记录里读取并校验应用载荷。

UEFI 分支里，产品核先跑 SimpleInit 菜单，然后由 UEFI Boot Manager 扫描 ESP：
`\EFI\BOOT\BOOTAA64.EFI` 是标准 UKI（systemd-stub + `.linux`），内核 EFI
stub 从 `DEVICE_TREE_GUID` 配置表取 FDT，ExitBootServices 前由产品核完成校验
和资源退役。启动镜像的构建见 `tools/mojito_uki.py` 与
[docs/实验8-已装Linux.md](docs/实验8-已装Linux.md)。

细节见 [docs/设计说明.md](docs/设计说明.md)。

## 编译

需要 Project SunUEFI 源码树、clang/LLD 交叉工具链，以及从自己设备导出的
`uefi_a` 等素材（这些不随仓库提供）。步骤见 [tools/README.md](tools/README.md)。

## 刷入与恢复

合体镜像写到 `boot_a`，默认进 Android。刷之前务必备份原厂 `boot_a` 并确认能进
9008 EDL。步骤见 [docs/刷入与恢复.md](docs/刷入与恢复.md)。

## 限制

- 未签名 AVB，只适用于已解锁设备。
- 触摸屏固件是厂商二进制，不随仓库分发；要自己从设备的 vendor 分区里取
  `novatek_ts_38_new_fw.bin`（见 tools/README.md）。
- 触摸服务目前纯轮询，未接 GIC 中断；磁吸键盘没接（这台机器本来也没有）。
- Linux 启动依赖 ESP 上的 UKI 与关闭了 `probe_edl_return` 的内核；内核侧
  需要保留 `linux,uefi-*` FDT 属性（见实验 8 文档）。
- 产品核的内存契约在无 cold-HOB 时是 bring-up 降级状态，正式做法是移植
  SunUEFI 的 early-memory/SMEM 生产者。
- 系统 OTA 会重写 `boot_a`，选择页和 UEFI 会一起消失，需要重新刷。

## 致谢

UEFI 基座、SimpleInit 菜单和选择器的思路都来自 SunUEFI；完整上游、提交与
许可见 [THIRD_PARTY.md](THIRD_PARTY.md)。

## 许可

本项目代码 GPL-2.0，见 [LICENSE](LICENSE)；第三方文件保留各自许可。
