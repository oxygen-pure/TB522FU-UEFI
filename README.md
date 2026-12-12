# TB522FU UEFI（mojito）

联想拯救者 Y900 13（TB522FU，SM8750P）的 UEFI 移植，基于 TianoCore/Mu-Silicium，
参照同 SoC 的 [Project SunUEFI](https://github.com/slwyts/Project-SunUEFI)。

UEFI 以**合体 BOOT** 的形式放在 `boot_a`：原厂 Android 内核保留，开机先出
3 秒选择页。请求页清零时默认进 Android；把请求页 target 设为 1 可默认进 UEFI。
可选的 128G 扩容会缩小 `userdata`，见实验 8 文档。

**与 YARP 的关系**：YARP（recovery gui2）是独立产物。UEFI **不使用
YARP 的设备树**——YARP 的 TWRP 设备树仓里没有 DTS/DTB/DTBO；UEFI 的
运行时 FDT 是设备 stock Lenovo/ABL 快照，Linux 板级 DTS 来自
`arkylin/y900-linux`（BSD-3-Clause）。唯一跨线使用的是 YARP v7 recovery
镜像的 ramdisk，作为 initramfs 里 toybox/sgdisk/f2fs/e2fs/bionic 的
二进制来源（YARP 镜像本身不随仓库分发）。来源与许可见
[THIRD_PARTY.md §0](THIRD_PARTY.md)。

> **⚠️ 128G 风险提示（2026-12-08 复查）**：128G 方案使用 f2fs
> partial-shrink（WIP）离线缩小 `userdata`。作者机复查**未发现**可归因
> 的数据损坏；此前“实测清零”的警告已撤回。但该工具没有安全证明，
> 要保留数据的人请先做完整块级备份。详见
> [docs/警告-128G-userdata-风险.md](docs/警告-128G-userdata-风险.md)。

> **命名约定（2026-12-11）**：产品/用户可见标识统一用 `mojito`——fastboot
> product 为 `mojito-sunuefi`，USB/serial 为 `SunUEFI-mojito`。从 SunUEFI
> 继承的 `Piano*` C 符号、`\EFI\Piano` 启动路径和 `xiaomi,piano*` DT
> compatible 保留原名：它们是上游 API/硬件契约，改动会破坏 Linux 启动、
> 面板/RTC 匹配和后续与 SunUEFI 同步。

## 目前可用

- 3840×2560 显示继承（直接用 ABL 初始化好的屏幕，不重新初始化）
- **刷新率 30/60/90/120/144**：KDE 设置里可切；refresh-only commit 走
  seamless async DSI timing，不关 panel/link；5 档显示与触控均已实机验证。
- **视频编解码（Iris）**：`/dev/video15` 解码 H.264/HEVC/VP9/AV1，
  `/dev/video16` 编码 H.264/HEVC，实机 testsrc 均验证（`iris_driver`）。
  节点在 DTS 里仍是 `disabled`，当前靠 `repro/iris/` 的运行时 overlay +
  从自己 vendor 提取的 `vpu35_p4.mbn` 启用；VA-API/浏览器集成未测。
- **相机（OV02B10）**：libcamera simple pipeline + 软件 ISP 已出帧
  （`cam` 1592×1200 ABGR8888，~32 fps）；PipeWire 暴露
  “Built-in Back Camera”，GStreamer `pipewiresrc` 640×480/1280×720/
  1592×1200 已验证（1592 需 `repro/camera/` 的 range-max 补丁）。
  把设备抬起后实拍键盘/桌面可见；AE helper 已补（gain 1-15.5，均值
  从约 20 升到约 46），画面仍偏暗/偏糊，标定未做。
  依赖 `system_heap` 与 dma-heap 权限，配置见
  [`repro/fedora/`](repro/fedora/)，AE/全分辨率补丁与构建见
  [`repro/camera/`](repro/camera/)；GStreamer `v4l2src` 不支持 packed
  `pBAA`，raw 抓帧用 `v4l2-ctl`；`ov02b10.yaml` 标定仍未做。
- **传感器（SSC）**：加速度/方向 + 环境光 + 接近（proximity）实机可用
  （iio-sensor-proxy 3.9 SSC 后端 + libssc + hexagonrpcd；翻转时
  orientation 会变化，光感约 20–45 lux）。gyro 和计步由
  `org.mojito.Sensors` D-Bus 服务暴露（实走 16 步计 16；计步为本地
  峰值检测）。**没有磁力计/指南针（平板）**。步骤与补丁见
  [`repro/sensors/`](repro/sensors/)。
- 原厂 Foundation 18 个 DXE 驱动，含 SCMI 时钟链
- 音量键 / 电源键（SPMI 直读，不依赖驱动）
- SimpleInit 中文菜单
- 触摸屏（Novatek NT36536E，GENI SPI + GPI DMA），菜单可直接用手指操作
- UEFI 内 USB fastboot（主机看到 `SunUEFI-mojito`）和 UFS/GPT 读写
- 固件日志：`fastboot oem ramlog` + `fastboot get_staged`
- **已装 Linux**：ESP（`sunuefi_esp`）上的标准 UKI 经 systemd-stub direct
  entry 启动主线内核（Fedora 45 实测），16 GB 标称 / 13.8 GiB 可用内存、
  USB-NCM/SSH root shell、KDE Plasma、Wi-Fi、蓝牙、六扬声器、触控笔与
  Adreno GPU 渲染均工作；zram + 服务调优后冷启动到桌面约 **10.6 秒**；
  **Android/UEFI 双启动已实机验证**；Linux 根文件系统 **128G**（btrfs 两设备：
  32G + 96G，扩容步骤与**WIP 风险/复查**见
  [docs/警告-128G-userdata-风险.md](docs/警告-128G-userdata-风险.md)）；详见
  [docs/实验8-已装Linux.md](docs/实验8-已装Linux.md)。
- **公开复现包**：[`repro/`](repro/) 汇总内核补丁/未跟踪源、UEFI probe 骨架与
  上机补丁、音频 m4、相机 libcamera IPA helper、Fedora `/etc` 子集、
  验证清单与完整 runbook。
- **硬件能力矩阵**：[docs/硬件能力矩阵.md](docs/硬件能力矩阵.md) 逐项列出
  设备实际硬件、Fedora 已发挥/未发挥/未验证（相机应用层、传感器、
  144Hz/HDR、视频硬解、NPU、haptics、USB host/OTG、SD、suspend/DPMS、
  RTC 等）。

## 复现包与 clean-room 状态（2026-12-12）

`repro/REPRODUCE.md` 是构建/刷写/验证总清单，`repro/verify/README.md` 是逐项
打勾的清单。已做过的 clean-room：

- **2026-12-12 HDR/传感器 + Fedora root 复现**：干净树从
  `arkylin/y900-linux` 公共分支 `y900/m184-ctty` 的 `759ead12e`
  （或 tip `eccf7f8cd`）按公开顺序应用 working/seamless/untracked/
  touch/hdr 全部通过；initramfs 重建 `30f5c658…`（9,266,636 B）与
  作者机逐字节一致；Image 38,881,792 B、UKI 39,014,400 B 尺寸一致；
  `msm.ko` 2,098,024 B / `c571cb16…` 与设备运行模块**逐字节一致**；
  Fedora 配置包 38 个常规文件 + wants 链接与设备 `/etc`/`/usr/local` 一致；
  sensor/HDR 运行态检查通过。Fedora root 在独立 btrfs subvolume 里
  非破坏重建（1681 RPM / 约 6.3 GiB），配置包、`mojito` 用户、
  `msm.ko` 和 libssc/hexagonrpc/iio/libcamera 四套自定义用户态均离线
  验证（自定义二进制哈希不同，非 bit-identical）。128G shrink、覆盖式
  root 重装和刷写/双启动复验未做（破坏性，需第二台设备或接受数据
  丢失风险）。

- **内核 / initramfs / UKI / ESP**：干净树从 pin 重建成功，尺寸一致
  （Image 38,881,792 B、UKI 39,014,400 B、ESP 1 GiB）；哈希因构建时间戳/
  绝对路径不同，不是 bit-reproducible。zram/zsmalloc 原先只存在于作者机的
  `.config`、不在 fragment 里，现已补进
  `repro/configs/linux-mojito.fragment`。
- **UEFI FD / SimpleInit**：干净树按
  [`repro/uefi/README.md`](repro/uefi/README.md) 全链路构建成功，尺寸一致
  （SimpleInit 26,828,800 B、FD 3,145,728 B）；作者机同树重建与出货 FD
  只差 7 字节编译日期/时间。跨机器哈希因 CLANGDWARF 嵌入绝对路径而不同。
- **音频**：`TB522FU.m4` 已找回（`tb522fu-debian` `e77aeae`），m4 + `alsatplg`
  重建与出货 `TB522FU-tplg.bin` 逐字节一致（`87ab7a2b…`）。
- **Fedora 用户态**：2026-12-12 已在现有 btrfs 的独立 subvolume 里
  非破坏重建（1681 RPM / 约 6.3 GiB），并完成配置包、`mojito` 用户、
  干净树内核模块、libssc/hexagonrpc/iio/libcamera 的离线验证；
  **没有启动这份 root，也没有覆盖现有 Fedora**。Wi-Fi/蓝牙/六扬声器
  仍依赖设备固件（Peach/BT/ADSP/GPU zap/ACF）、UCM/拓扑与私有配置，
  未在 clean-room 启动复验；128G shrink、覆盖式 root 重装和刷写仍是
  待办（需要清空设备或第二台设备）。
- **开机速度 10.6 秒**是作者机 Fedora 安装的实测值（zram + 服务调优），
  不是 clean-room 的结果。

## 怎么工作

`boot_a` 里依次是：原厂 BOOT 头 → 原厂 GKI（只改了 code1 的跳转）→ 请求页 →
选择器 → BootShim → 产品 FD → 应用载荷。

选择器画在 ABL 留下的 framebuffer 上，用来选 Android 或 UEFI。请求页
（4 KiB，`MOJREQ1\0` + target + seq）清零时直接跳回原厂 `stext`；target=1
时进入 UEFI 分支。UEFI 分支由 BootShim 把 FD 搬到 `0xA7100000`，在
`0xA7FFF100` 写一条 EMBED 记录，产品核从这条记录里读取并校验应用载荷。

UEFI 分支里，产品核先跑 SimpleInit 菜单，然后由 UEFI Boot Manager 扫描 ESP：
`\EFI\BOOT\BOOTAA64.EFI` 是标准 UKI（systemd-stub + `.linux`），内核 EFI
stub 从 `DEVICE_TREE_GUID` 配置表取 FDT，ExitBootServices 前由产品核完成校验
和资源退役。启动镜像的构建见 `tools/mojito_uki.py` 与
[docs/实验8-已装Linux.md](docs/实验8-已装Linux.md)。

细节见 [docs/设计说明.md](docs/设计说明.md)。

## 已知问题与作者机安全配置（2026-12-08）

- **128G 方案仍是 WIP（未证明无损）**：2026-12-08 复查撤回了此前
  “实测造成数据丢失”的结论——搜狗的空 MMKV、模块自写坏的
  `module.prop`、未写入的 dropbox extent 都不是文件系统损坏；
  FIEMAP 块地址与 shrink 前后 fsck 也正常。但 partial-shrink 仍是
  f2fs-tools WIP，保留数据者请先做完整块级备份。详见
  [docs/警告-128G-userdata-风险.md](docs/警告-128G-userdata-风险.md)。
- **相机 AE 已修，标定未做**：补了 libcamera `ov02b10` helper
  （gain 1-15.5），画面亮度明显改善；仍缺 `ov02b10.yaml` 标定，
  色彩/噪声是默认值。GStreamer `v4l2src` 不支持 packed `pBAA`，
  应用请走 PipeWire/libcamera。相机模块被强制 cmdline 黑名单，
  `mojito-camera.service` 用显式 `modprobe` 加载。
- **HDR 信号通但色彩不对 / 传感器剩余 / NPU / USB**：HDR/WCG 已补齐
  DSI 的 `max bpc`/`HDR_OUTPUT_METADATA`/`Colorspace` 和面板 EDID，
  KWin 报 capable，开启后 DRM 状态为 10bpc/BT2020/PQ；**但画面惨白**，
  面板/DPU 仍按 SDR gamma 解释 PQ，默认关闭（SDR 下 HDR 内容由 KWin
  正常 tone-map）；传感器加速度/方向/光感/接近已通，gyro 和计步由
  `org.mojito.Sensors` D-Bus 服务暴露（实走 16 步计 16），且没有
  磁力计/指南针；NPU
  （`remoteproc_cdsp` 在 DTS 里 disabled；vendor QNN/HTP 是 Android
  bionic，Fedora 无 Linux QNN 运行时；用户无 Linux QNN SDK，先挂起）；
  USB host/DP alt 需要外设实测。详见矩阵的“大项排查”一节。
- **suspend 唤不醒**：s2idle/deep 都会让设备睡死（USB/显示全断，只能强制
  断电）。这也是最初“按电源键黑屏回不来”的根因之一。
- **DPMS off/on 不稳定**：面板关屏后再开，可能黑屏或花屏。试过把
  `set_display_on` 移到 DSC PPS 之后的 panel 模块补丁，只做到偶尔成功，
  不可靠。
- **作者机因此采用安全配置**：电源键动作设为 NoAction（按了不动作），
  空闲熄屏/调暗/自动休眠全部关闭。完整配置在
  [`repro/fedora/powerdevil-safe.conf`](repro/fedora/powerdevil-safe.conf)，
  安装方法见 `repro/fedora/README.md`。要关机请**长按电源 10–15 秒**或
  用系统菜单；锁屏用 `Meta+L`。此配置不随公开包强制，复现者可按需改回。
- **tty2 控制台问题**：`mojito-boot-fixes.timer`（`OnBootSec=120s`）会在
  图形会话起来后重启 logind，配合 plasmalogin `Relogin=true` 会再开一个
  autologin 会话到 tty2，抢走 VT/DRM，屏幕变成启动控制台。`repro/fedora/`
  的配置包已改为：删除 timer、boot-fixes 在 plasmalogin 之前运行、
  `Relogin=false`，修复随
  [`repro/fedora/fedora-configs.tar.gz`](repro/fedora/fedora-configs.tar.gz)
  发布。作者机当前禁用了 timer 并设 `Relogin=false`。
- **Fedora 用户态**：2026-12-12 已在独立 subvolume 非破坏重建 Fedora
  root（1681 RPM / 6.3 GiB）并离线验证配置/模块/传感器/相机用户态；
  但 Wi-Fi/蓝牙/扬声器/开机速度仍是作者机实机实测，外设运行时、
  覆盖式 128G root 重装和启动复验仍未做。
- 系统 OTA 会重写 `boot_a`，选择页和 UEFI 会一起消失，需要重新刷。

## 编译

需要 Project SunUEFI 源码树、clang/LLD 交叉工具链，以及从自己设备导出的
`uefi_a` 等素材（这些不随仓库提供）。完整步骤见
[`repro/REPRODUCE.md`](repro/REPRODUCE.md)；UEFI 侧的依赖/子模块与已知坑见
[`repro/uefi/README.md`](repro/uefi/README.md)。

## 刷入与恢复

合体镜像写到 `boot_a`，默认进 Android（请求页清零）。刷之前务必备份原厂
`boot_a` 并确认能进 9008 EDL。**不要从 Fedora/Linux 用 dd 写 `boot_a`**：
UFS boot LUN 会静默丢弃写入（dd 返回成功但重启后仍是旧值），请求页和
分区写入请走 EDL LUN 4（见 `repro/REPRODUCE.md` §8/§10）。步骤见
[docs/刷入与恢复.md](docs/刷入与恢复.md)。

## 限制

- **128G 扩容使用 WIP，未证明无损**：作者机复查未发现可归因的损坏，
  但 partial-shrink 不是上游稳定功能；要保留 Android 数据的人先做完整
  块级备份，见
  [docs/警告-128G-userdata-风险.md](docs/警告-128G-userdata-风险.md)。
- 未签名 AVB，只适用于已解锁设备。
- 触摸屏固件是厂商二进制，不随仓库分发；要自己从设备的 vendor 分区里取
  `novatek_ts_38_new_fw.bin`（见 tools/README.md）。
- 触摸服务目前纯轮询，未接 GIC 中断。
- 官方磁吸键盘配件是存在的（作者没有购置，因此未验证）。内核树里有
  `lenovo-yoga-keyboard` 驱动（`CONFIG_INPUT_LENOVO_YOGA_KEYBOARD=m`），
  但 cmdline 里 blacklist 了 `lenovo_yoga_keyboard`，UEFI 侧也未接；
  有硬件后可先解 blacklist 验证内核驱动，再接 UEFI 输入。
- Linux 启动依赖 ESP 上的 UKI 与关闭了 `probe_edl_return` 的内核；内核侧
  需要保留 `linux,uefi-*` FDT 属性（见实验 8 文档）。
- 产品核的内存契约在无 cold-HOB 时是 bring-up 降级状态，正式做法是移植
  SunUEFI 的 early-memory/SMEM 生产者。
- suspend 与 DPMS 恢复仍不可靠，见上节。

## 致谢

UEFI 基座、SimpleInit 菜单和选择器的思路都来自 SunUEFI；完整上游、提交与
许可见 [THIRD_PARTY.md](THIRD_PARTY.md)。

## 许可

本项目代码 GPL-2.0，见 [LICENSE](LICENSE)；第三方文件保留各自许可。
