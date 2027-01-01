# WOA 阶段存档：Windows 11 Pro 26200 ARM64 离线安装到 UFS（ufs22–ufs27）
> 阶段索引与当前状态见 [README](README.md) 与 [docs/status.md](../../../docs/status.md)。

> **历史阶段说明（2026-12-17 审计；2027-01-01 同步）**：本文件是当时阶段的记录与作者机指纹；
> cleanroom 基线为 **acpi221**；当前仓库额外包含 acpi228 `EbsMarkerDxe` 与 acpi229
> WCN0 中断/Pptt（见 [`woa-acpi228-ebs-diag.md`](woa-acpi228-ebs-diag.md)、
> [`woa-acpi229-wlan-irq.md`](woa-acpi229-wlan-irq.md)）。复现当前固件请用
> [`../README.md`](../README.md) 的完整顺序；如需逐字节复现本阶段，请从本仓库
> git 历史取出当时的 `Dsdt.asl`/源码快照与补丁（例如
> `git log -- repro/uefi/mojitoProductPkg/AcpiTables/Dsdt.asl`）。


> **历史阶段**：本页记录 ufs22–ufs27 到登录界面（`Other user`）。随后
> **ufs28 + acpi182** 修正 unattend/OOBE、注入 KMDF/VHF 触摸驱动与
> SetupComplete，已实机进入 Windows 桌面且触摸可用，见
> [`woa-acpi182-touch-hid.md`](woa-acpi182-touch-hid.md) 与
> [`../../woa/ufs-winpe/README.md`](../../woa/ufs-winpe/README.md)。

日期：2026-12-16 下午
状态：**已实机到达 Windows 11 登录界面** —— Windows 11 Pro
（build 26200.6584，ARM64）经离线 DISM 安装到内部 UFS LUN0 的 21 号 GPT
分区，经 `合体 BOOT → UEFI → SimpleInit → Windows Boot Manager` 启动到
Windows 11 登录界面（照片：`Other user / Please enter a user name and
password`）。`mojito_ufs` 驱动在 Windows 启动阶段加载成功，系统分区可读写，
显示由 UEFI GOP/基本显示驱动工作。

**尚未完成（不要误读为桌面可用）**：Windows 首次配置/登录尚未完成；本镜像
内还没有 Windows 版触摸 HID/键盘驱动，当前登录界面无法操作；`unattend.xml`
没有产生预期的 `mojito` 自动登录（显示 `Other user`）。当时 GPU、Wi-Fi/蓝牙、
音频、电池/充电、USB host 等正式 Windows 驱动都未做（Wi‑Fi/蓝牙后续已由
acpi191–acpi201 打通，见 [`woa-acpi191-201-wcn-pcie.md`](woa-acpi191-201-wcn-pcie.md)）。

## 为什么不用 Windows Setup 图形安装器

1. 将 Fedora root 缩到 48 GiB 后，Setup `setuperror` 日志已经能读到
   `21 region(s), 18 partition(s)`（新的 80 GiB 空区已被识别），但 Setup
   磁盘选择页仍然是空的（`BlockExplanations`/UI 过滤，未解决）。
2. 当前 ESP 为 1 GiB，只有 `\sources\boot.wim`，没有 2.4 GiB 的
   `sources\install.esd`，Setup GUI 本身也无法完成安装。
3. 同 SoC 的 `nx789j-woa` / `onepluspad-2pro-woa` 都采用 **WinPE 内
   `diskpart` + `dism /Apply-Image` + `bcdboot`** 的离线安装方式；本项目
   采用同一路线，所有步骤由 ufs27 helper 自动化。

## 最终磁盘布局（LUN0，4Kn，总 123,871,232 扇区）

原有 17 个 Android/Fedora 分区不变；`sunuefi_root`（17）已缩至 48 GiB：
start `89810600`, end `102393511`；`sunuefi_esp`（18）start `123365032`,
end `123627175`。两者之间的空闲区 `102393512..123365031`
（20,971,520 扇区 = **80.0 GiB**）新增 3 个 GPT 分区：

| # | 名称 | 起始 LBA | 结束 LBA | 大小 | GPT 类型 | 唯一 GUID |
|---|---|---|---|---|---|---|
| 19 | `win_install` | `102393856` | `103180287` | 3.0 GiB（786,432 扇区） | Basic Data | `c38d95bb-1841-43bb-80d4-6d4e06ea73ab` |
| 20 | `Microsoft reserved partition` | `103180288` | `103184383` | 16 MiB（4,096 扇区） | MSR | `65097272-a536-408e-80e1-fbf468afb421` |
| 21 | `Windows` | `103184384` | `123365031` | 76.98 GiB（20,180,648 扇区） | Basic Data | `bfe52fae-f7ba-41b5-8384-d7c445378220` |

- 没有新建 ESP：继续复用现有 18 号 `sunuefi_esp`（FAT32 4Kn，EFI System
  Partition）；Windows 启动文件/BCD 由 `bcdboot W:\Windows /s S: /f UEFI`
  写入该分区，旧 WinPE BCD 备份为 `\EFI\Microsoft\Boot\bcd.winpe`。
- 物理顺序为分区 17 → 19 → 20 → 21 → 18（18 号 ESP 在物理末尾）。分区号
  按 GPT entry 索引（19/20/21），`diskpart`/helper 的操作以此编号为准。
- GPT 主表：LBA1 头、LBA2 起 entries（`num=32, entry_size=128`，
  32×128=4096 B 恰好 1 个 4Kn 扇区）；备表：LBA `123871230` entries、
  LBA `123871231` header。主/备 entries CRC 与 header CRC 均重算。
- 旧 GPT 备份：`private/analysis/gpt_pre_windows_20261216/`
  （`lun0_head6_pre.bin` sha256 `d4acfa09…`、`p_ent.bin`/`b_ent.bin`
  sha256 `a320b15c…`）。
- 新 GPT 文件（`new/`）：
  - `p_ent.bin` = `b_ent.bin` = `7c99a0cbc0bb506d73041460d37785b85fd66bd932d493fc3d1c3e7366c94b49`
  - `p_hdr.bin` = `f5900b7305090cdcf1bc4a386fdcfbd281cc808de752cd62102069d134af5ec9`
  - `b_hdr.bin` = `0a944ff64730942e6445a8aef95f4d4cc8743a42825bf4775cd8134631ce8dab`
- 工具：[`tools/mojito_gpt_add_windows.py`](../../../tools/mojito_gpt_add_windows.py)
  （读取 EDL 回读的 4 个原始文件，校验原布局、空闲槽位和 CRC，输出新
  entries/headers；不直接写设备）。
- **⚠️ Android 共存必读（2026-12-16 晚修复）**：19 `win_install` 与
  21 `Windows` 都是 Microsoft Basic Data，与 LUN4 `modem_a` 撞车；原厂
  UEFI 的 `SPSSDxe`/`PILDxe` 通过 Basic Data GUID 查找唯一 FAT 分区，
  多出这两个分区后找不到唯一 handle → SPSS 预加载失败 → Android 内核
  `qcom_spss auth_and_reset` panic。修复：给 19/21 号分区设置 GPT 属性
  BIT1（`tools/mojito_gpt_hide_windows.py`，原厂 UEFI 会跳过 BIT1 分区），
  并在产品固件中应用
  [`repro/uefi/patches/woa-partitiond-bit1-expose.patch`](../patches/woa-partitiond-bit1-expose.patch)
  重新生成 acpi181 合体 BOOT（我们的产品固件忽略 BIT1 跳过逻辑，Windows
  仍可见）。完整步骤/指纹/排错见
  [`woa-android-spss-gpt-bit1.md`](woa-android-spss-gpt-bit1.md)。

## 安装源与 `win_install` 分区

- 来源：`tiny11core_25H2_arm64.iso`（作者机 `private/woa/`，不随仓库分发；
  sha256 `dbc533be2e3a679c548eb9e11b7827d0be9b7aea8d9fea8288fceba4965139e1`）
  内的 `sources/install.esd`（sha256
  `842061048e58c8a9ce6706ae4e4126baa345084ad0958e6f0a9035346edd7b23`，
  wimlib 信息：Windows 11 Pro，ARM64，index 1，build 26200.6584）。
- 用 [`tools/make_mojito_win_install_img.sh`](../../../tools/make_mojito_win_install_img.sh)
  生成 3 GiB 4Kn-NTFS 分区镜像：`truncate -s 3G`、`mkntfs -F -Q -s 4096
  -c 4096 -L WININSTALL`、`ntfscp -f ... install.esd /install.esd`。
- 产物 `win_install.img`：3,221,225,472 B，sha256
  `c78f053306d83583195e1d14e19c7eda9e1b8501ffa4b973ec434f1a9cb4062c`；
  `ntfsls -l` 可见根目录 `install.esd` 2,426,462,140 B。
- 该分区不依赖 Windows 挂载：WinPE helper 将分区 19 分配为 `N:`，直接
  用 `N:\install.esd` 作为 DISM 镜像源。

## WinPE 安装 helper（最终 ufs27）

源码快照：[`repro/woa/ufs-winpe/src/mjt_init.c`](../../woa/ufs-winpe/src/mjt_init.c)
（sha256 `5a769d6df0b7e8fc4cc3241d71d810e14841d16579db9435b10c72c0d438b443`；
内含公开测试证书 `g_cert[]` 与 `unattend.xml` 字符串，私钥不入库）。驱动
仍为 ufs19 `mojito_ufs`（`src/mojito_ufs.c` sha256 `42e0cf2f…`）。

构建：

```bash
cd /path/to/TB522FU-UEFI
SDK_PKG=/path/to/private/woa/sdk/pkg \
CLANG_BIN=/path/to/clang-r530567/bin \
  bash repro/woa/ufs-winpe/src/build_helper.sh /tmp/mjt_init.exe
# 作者机产物 70,144 B；因 PE timestamp/绝对路径不同，重建哈希不要求逐字节一致
# 作者机实机产物 sha256: b13c6f339c359facb3c4bf992219ce1539d134b5d39febd30d666f1966700659
```

把 helper 放进 WinPE `boot.wim` index 2（基线为 touch-winpe 构建的
`boot_winpe_touch_setup.wim`，其 SYSTEM hive 已将 `Setup\CmdLine` 改为
`X:\Windows\System32\mjt_init.exe`；再按 ufs-winpe README 把已签名
`mojito_ufs.inf/.cat/.sys` 放到 `/Windows/System32/drivers/mojito_ufs/`
与 `/Windows/System32/drivers/mojito_ufs.sys`）：

```bash
cp boot_winpe_touch_ufs21.wim boot_winpe_touch_ufs27.wim
wimlib-imagex update boot_winpe_touch_ufs27.wim 2 <<'EOF'
add /tmp/mjt_init.exe /Windows/System32/mjt_init.exe
EOF
# 作者机 WIM sha256: ae9f4d4c651dab7f8ec8a29aabbfee266a7adbee2cd37d5ebd60bfd24379e93a (650,997,103 B)
```

替换 ESP 镜像中的 `/sources/boot.wim`（基线 ESP 为 ufs21 镜像
`esp_touch_ufs21.img`，sha256 `04c797b1…`，保留原 WinPE BCD/BOOTAA64）：

```bash
cp --reflink=auto esp_touch_ufs21.img esp_touch_ufs27.img
python3 repro/woa/touch-winpe/src/fat32_ext.py replace \
  esp_touch_ufs27.img /sources/boot.wim boot_winpe_touch_ufs27.wim
# 作者机 ESP sha256: bdc87df619f68f6139e6f69005fc12ca254d35d89693da19afacacc3f49909c9 (1 GiB)
```

ufs27 helper 启动后执行（同一轮完成，避免失败状态残留）：

1. 安装并启动 WinPE 下的 `mojito_ufs`（沿用 ufs18–ufs21 的 PASSIVE
   init + BusChangeDetected 流程），确认 `\\.\PhysicalDrive0` 可读写。
2. `diskpart`：分区 19 分配 `N:`；分区 21 `format fs=ntfs quick label=Windows`
   并分配 `W:`；分区 18 分配 `S:`。
3. `dism /Apply-Image /ImageFile:N:\install.esd /Index:1 /ApplyDir:W:\`
   （DISM 26100 应用 26200 ESD）。
4. 注入 UFS 驱动：复制 `mojito_ufs.inf/.cat/.sys` 到
   `W:\Windows\System32\drivers\mojito_ufs\`，执行
   `dism /Image:W:\ /Add-Driver /Driver:... /ForceUnsigned`；同时离线编辑
   `W:\Windows\System32\config\SYSTEM`（`RegLoadKey`）创建
   `ControlSet001\Services\mojito_ufs`（boot start、SCSI Miniport、
   `ImagePath=\SystemRoot\System32\drivers\mojito_ufs.sys`、PnpInterface/
   BusType/IoTimeoutValue 等，与 INF 一致）。
5. 离线编辑 `W:\Windows\System32\config\SOFTWARE`，用
   `CERT_STORE_PROV_REG` 把 helper 内嵌的公钥测试证书写入 `ROOT`、
   `TrustedPublisher`、`TestSignRoot` 存储。
6. 写入 `W:\Windows\Panther\unattend.xml` 与
   `W:\Windows\Panther\Unattend\unattend.xml`（内容见
   [`src/unattend.xml`](../../woa/ufs-winpe/src/unattend.xml)；当前实机观察
   到它没有产生自动登录，留待后续排查）。
7. **BCD 重建 + `TreatAsSystem=1`**：备份旧 WinPE BCD 为 `bcd.winpe`；
   删除 `S:\EFI\Microsoft\Boot\BCD` 与 `BCD.LOG*`；运行
   `bcdboot W:\Windows /s S: /f UEFI` 新建 system store；运行
   `bcdedit /store S:\EFI\Microsoft\Boot\BCD /set {default} testsigning on`
   （以及 `nointegritychecks on`、`hypervisorlaunchtype off`、
   `recoveryenabled no`）；把 BCD 复制到 `BCD.tmp`，`RegLoadKey` 为
   `HKLM\MJTHIVE`，在 `MJTHIVE\Description` 写
   `TreatAsSystem`（REG_DWORD=1）后卸载，校验文件里出现 ASCII 字符串
   `TreatAsSystem`，再替换回正式 BCD 并删除 `BCD.LOG*`。
8. 安装前读取并保存主 GPT LBA1..5；安装结束对比，若 `diskpart` 改动了
   主 GPT 头则写回原值（ufs27 实测 `gptfix=0`，未改动）。
9. 成功时显示汇总并 30 s 后 `wpeutil reboot`。ufs27 实机汇总（照片
   `IMG_20261216_133003.jpg`）：

```text
mjt ufs22 offline install
snap=1 dp=0x00000000 esd=1
apply=0x00000000 copy=4 drv=0x00000000
sys=0x00000000 sw=0x00000000 cert=0x00000000/0x00000000
bcdbak=1 bcddel=1 bcdboot=0x00000000 bcdedit=0x00000000
bcdpatch=0x00000000 bcdsz=20480 treat=1 gptfix=0
mjt ufs27 INSTALL OK (reboot in 30s)
```

## 启动流程与实机结果

刷写顺序（全部 EDL，设备在 9008）：

```bash
# 1) 读原 GPT 并生成新主/备表（见上文工具）
tools/edl.sh rs 1 1  /tmp/p_hdr.bin --lun=0
tools/edl.sh rs 2 1  /tmp/p_ent.bin --lun=0
tools/edl.sh rs 123871230 2 /tmp/b_both.bin --lun=0
# 拆分 b_both.bin 为 b_ent.bin(前 4096 B)/b_hdr.bin(后 4096 B)
python3 tools/mojito_gpt_add_windows.py --p-hdr /tmp/p_hdr.bin --p-ent /tmp/p_ent.bin \
  --b-ent /tmp/b_ent.bin --b-hdr /tmp/b_hdr.bin --outdir /tmp/gptnew
# 2) 写新 GPT（4Kn 扇区单位；先写 entries 后写 header）
tools/edl.sh ws 2 /tmp/gptnew/p_ent.bin --lun=0
tools/edl.sh ws 1 /tmp/gptnew/p_hdr.bin --lun=0
tools/edl.sh ws 123871230 /tmp/gptnew/b_ent.bin --lun=0
tools/edl.sh ws 123871231 /tmp/gptnew/b_hdr.bin --lun=0
tools/edl.sh printgpt   # 应看到 19 win_install / 20 MSR / 21 Windows
# 3) 刷 ESP 与安装源分区
tools/edl.sh w sunuefi_esp /abs/path/esp_touch_ufs27.img --lun=0
tools/edl.sh rs 102393856 1 /tmp/win_head.bin --lun=0   # 核对起始扇区
tools/edl.sh ws 102393856 /abs/path/win_install.img --lun=0
tools/edl.sh reset
```

复位后 UEFI SimpleInit 选 **启动 Windows**（WinPE，ufs27）→ 自动安装并
自动重启；回 UEFI 菜单再选 **启动 Windows** → Windows Boot Manager →
Windows 11 登录界面。实机 `Windows 11` 蓝色锁屏/登录界面照片：
`IMG_20261216_133431.jpg`（`Other user`）。

## 失败链与关键坑（这次不要重复踩）

1. **Windows Setup 图形安装器不可用**：80 GiB 新空区已被 `GatherDiskInfo`
   识别（`21 region(s), 18 partition(s)`）但磁盘页为空；且 ESP 缺
   `install.esd`。不要在这上面继续耗时，直接走离线 DISM。
2. **Sysprep BCD 必须带 `TreatAsSystem` 标记**：第一次安装（ufs22）完成后
   Windows 启动到 `Getting ready`，然后报
   `Windows Setup could not configure Windows to run on this computer's
   hardware.`；`Windows\Panther\setuperr.log` 关键行：
   ```text
   SYSPRP BCD: File is not system store.
     File: \Device\HarddiskVolume21\EFI\Microsoft\Boot\BCD Status: 0
   SYSPRP Sysprep_Specialize_Bcd: error opening the system store. Status=[0xC0000098]
   ```
   `spbcd.dll` 的 `Sysprep_Specialize_Bcd` 会读取 BCD hive 的
   `System\Description\TreatAsSystem`（REG_DWORD=1）；原 WinPE BCD 和
   “删除旧 BCD 后重新 bcdboot”的新 BCD **都可能没有这个值**（ufs24 实测
   `bcd_sz=20480 TreatAsSystem=0`），所以 ufs25 必须用 `RegLoadKey`/
   `RegSetValueExW` 显式补写；ufs25 实测 `patch=0 TreatAsSystem=1`。
3. **不要在 Sysprep 失败过的镜像上继续启动**：第一次 specialize 失败后
   Windows 写入失败状态，下一次启动 `UnattendGC\setuperr.log` 报
   ```text
   [windeploy.exe] Found failed generalization state [6] -> system is in an invalid state
   [windeploy.exe] Failure occured during online installation; cannot complete at this time [0x8030000C]
   ```
   仅修 BCD 不够，需重新干净 DISM 应用镜像（ufs27 做法）或在离线
   SYSTEM hive 清理 `Setup\Status\SysprepStatus`（未采用）。
4. **GPT 写入单位与备份**：LUN0 是 4Kn，EDL `rs`/`ws` 的 sector 参数是
   4Kn 扇区；主 entries 在 LBA2，备 entries 在 LBA123871230。`diskpart`
   或 `IOCTL_DISK_UPDATE_PROPERTIES` 曾把主头 `partition_entry_lba` 改成 5
   （ufs20 旧问题），helper 现在会快照/恢复 LBA1..5；写 GPT 前务必用
   `tools/mojito_gpt_add_windows.py` 先校验原布局和 CRC。
5. **UFS Windows 驱动与证书**：安装镜像时除 `dism /Add-Driver` 外，还需
   离线写 `SYSTEM` 服务键、把自签证书写入 `SOFTWARE` 的 ROOT/
   TrustedPublisher，并在 BCD 开 `testsigning`/`nointegritychecks`；
   `mojito_ufs` 才能作为 boot-start 驱动在 Windows 内核启动时挂载系统盘。
6. **不要混淆 WinPE 和已安装 Windows 的 BCD**：WinPE 的 BCD 来自
   `boot_winpe_touch_setup`，不是标准 system store；重建/替换 BCD 前先备份
   `bcd.winpe`，并关闭 `BCD.LOG*` 残留。

## 产物指纹（2026-12-16 实机）

| 产物 | sha256 |
|---|---|
| `install.esd`（Windows 11 Pro 26200.6584 ARM64） | `842061048e58c8a9ce6706ae4e4126baa345084ad0958e6f0a9035346edd7b23` |
| `win_install.img`（3 GiB 4Kn NTFS，含 install.esd） | `c78f053306d83583195e1d14e19c7eda9e1b8501ffa4b973ec434f1a9cb4062c` |
| 新 GPT primary entries | `7c99a0cbc0bb506d73041460d37785b85fd66bd932d493fc3d1c3e7366c94b49` |
| 新 GPT primary header | `f5900b7305090cdcf1bc4a386fdcfbd281cc808de752cd62102069d134af5ec9` |
| 新 GPT backup header | `0a944ff64730942e6445a8aef95f4d4cc8743a42825bf4775cd8134631ce8dab` |
| helper `mjt_init.exe`（ufs27） | `b13c6f339c359facb3c4bf992219ce1539d134b5d39febd30d666f1966700659` |
| `boot_winpe_touch_ufs27.wim` | `ae9f4d4c651dab7f8ec8a29aabbfee266a7adbee2cd37d5ebd60bfd24379e93a` |
| `esp_touch_ufs27.img` | `bdc87df619f68f6139e6f69005fc12ca254d35d89693da19afacacc3f49909c9` |
| acpi180 FD（Windows 安装时 boot_a 的基线） | `348ec0ce1afd49f7c55390673bf95762db40336232e35cbd5c7a7cae8e1bd6f7` |
| acpi180 合体 BOOT（seq=180,target=1） | `20c2977148b4120541bbd30a80913f74ad85b3241309220966b43ee59d9351c2` |
| acpi181 FD（Android 共存修复；按补丁重建） | `40801aded8ffc44aaeeb879c26c084d9f2009e705a7590b2d8baa3b8a57d84d9` |
| acpi181 合体 BOOT（seq=181,target=0 Android 默认，实测） | `e87996c62072f4a0dfd761f99c5227601bfca3c9e80c7dc0b2f0b176459bb96b` |
| acpi181 合体 BOOT（seq=181,target=1 UEFI 默认，实测） | `2320497b8757f5db1b1a748b03b89d9b00e2ebfa265dc552ba4b8656792252d8` |

> 历史中间 ESP（ufs22–ufs26）与失败日志保存在作者机 `private/woa/`，
> 阶段哈希：ufs22 `4babb58e…`、ufs23 `411b1d34…`、ufs24 `74a2b006…`、
> ufs25 `b73e6931…`、ufs26 `b6ede420…`、ufs27 `bdc87df6…`。ufs27 助手的
> 源码快照是本仓库 `repro/woa/ufs-winpe/src/mjt_init.c`，之前各版仅保留
> 在本机 `.ufs2x.c.bak`，不再分叉维护。

## 当前下一步（历史，已被 ufs28 取代）

- ~~进入 Windows 首次登录/OOBE/触摸 HID~~：ufs28 + acpi182 已完成，实机
  进入桌面且触摸可用，见 [`woa-acpi182-touch-hid.md`](woa-acpi182-touch-hid.md)。
- 之后按正式驱动清单推进：显示/GPU、亮度/背光、USB host、按键、电源/电池、
  音频、传感器/相机；以及双系统启动菜单/默认启动项设置（Wi‑Fi/蓝牙已由
  acpi191–acpi201 打通）。
- 相关文件：[Windows 离线安装工具](../../../tools/mojito_gpt_add_windows.py)、
  [win_install 镜像脚本](../../../tools/make_mojito_win_install_img.sh)、
  [helper 构建脚本](../../woa/ufs-winpe/src/build_helper.sh)、
  [ufs-winpe README](../../woa/ufs-winpe/README.md)。