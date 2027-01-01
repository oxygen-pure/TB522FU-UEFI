# 设备侧 dump 清单（不随仓库分发）

所有厂商二进制/身份数据都由复现者从**自己的 TB522FU**提取。作者机的
哈希仅用于一致性核对；你的设备出厂系统为 ZUX OS 2.5.10.093，而 9008
恢复包/提取素材为 **2.5.10.076**（`docs/WOA-预9008与QFIL-076标准流程.md`）；
同一固件版本时哈希应一致。

## 1. 原厂 boot_a

```bash
adb shell "su -c 'dd if=/dev/block/by-name/boot_a of=/sdcard/boot_a_stock.img bs=1M'"
adb pull /sdcard/boot_a_stock.img
sha256sum boot_a_stock.img        # 作者机 5cc96eae41268d8a…
```

这只是**读**。写 `boot_a` 必须走 EDL LUN 4（或 fastbootd）：UFS boot LUN
会静默丢弃 Fedora/Linux 的 dd 写入（dd 返回成功但重启后仍是旧值）。

## 2. GPT

- 主 LUN（EDL LUN 0）：`tools/edl.sh printgpt --lun=0` 或
  `sgdisk --backup`。
- boot LUN（EDL LUN 4）：`tools/edl.sh printgpt --lun=4`；boot_a 在
  `/dev/sde12`。当前布局（2026-12-24 起）：
  - **A 方案（三系统参考）**：`#16 userdata` 128 GiB、`#17 sunuefi_root`
    **24 GiB**、`#18 sunuefi_esp` 1 GiB、`#19 win_install` 9 GiB、
    `#20 MSR`、`#21 Windows` 约 285 GiB；
  - **B 方案（纯 WOA 主用）**：1–15 平台分区，`#16 sunuefi_esp` 1 GiB、
    `#17 win_install` 9 GiB、`#18 MSR`、`#19 Windows` 436.984 GiB，20–32 清空。
  历史 48G/71G 与 128G 两设备方案的 `extra #19` 已不存在。改 GPT 前先备份；
  详见 `docs/WOA-进展.md` 与 `repro/woa/cleanroom-26300/README.md`。

## 3. uefi_a（Lenovo EDK2 DXE 集合）

```bash
adb shell "su -c 'dd if=/dev/block/by-name/uefi_a of=/sdcard/uefi_a.img bs=1M'"
adb pull /sdcard/uefi_a.img
```

5 MiB；`tools/mojito_uefi_foundation_stage.py` 用它生成 vendor bundle。

## 4. 无线/ADSP 固件

从 `modem` 分区（`/dev/block/by-name/modem`，FAT）的 `image/` 取：

- Wi-Fi：`peach/amss20.bin`（整个 BHI 容器；作者机 `270e3be7…`）、
  `peach/phy_ucode20.elf`（`abadac3b…`）、`peach/bdwlan.elf`
  （`1a6dd9f0…`）、`regdb`、`tmel_peach_20.elf`、`aux_ucode20.elf`、
  `qdss_trace_config_v2.cfg`。
- ADSP：共 **68 个文件**（`adsp.mdt`、`adsp.b00..b57` + `adsp.b59` 共 58 段、`adsp_dtb.mdt`+`adsp_dtb.b00..b02`、`adspr/adsps/adspua/adspuo/battmgr.jsn`）；完整清单/哈希见 `repro/uefi/stages/woa-acpi216-adsp-battery.md`（`adsp.b29`/`b58` 为 BSS-only，无文件）。旧文档的 `adsp.b00..b14` 已过时。
- BT：`bluetooth` 分区的 `image/brhbtfw20.tlv`（`1d55257c…`）、
  `brhbtnv20.bin`（`34450975983f8a26a32ab067489e3f7bcdd55378ce322271921918491a42b284`，14,139 B）；peri 三件套 `brhperifw20.tlv`、
  `brhperinv20.bin`、`tmel_peach_20.elf`。

注意：BT 不是上游 WCN7850 的 `hmt*`；Wi-Fi 的 `m3.bin` 必须是
`phy_ucode20.elf`，`amss.bin` 必须是完整 `amss20.bin`。

## 5. GPU / 音频

- `gen80000_zap.mbn`：从 `super` 的 `/firmware/` 提取；必须原厂签名
  （作者机 `80eeed4d…`，12,088 B）。
- `vpu35_4v.mbn`（Iris 视频固件）：从自己 076 包 `super_7.img` 的
  `/firmware/vpu35_4v.mbn` 提取，2,409,160 B，
  sha256 `582022268e8e65498c2ebefef49a63fed76b88f55556c52769dd0609d1ed95d7`；
  Linux 下装为 `qcom/vpu/vpu35_p4.mbn`，Windows v3 包通过
  `build_v3_kmd.sh --vpu-fw` 使用。Erhai 签名版 `29e07ac6…` 会被本机 TZ
  拒绝（`PAS_INIT_IMAGE` 0xFFCFFFBB）。
- `aw882xx_acf.bin`：vendor 镜像 `/firmware/`（作者机 `6cfebc68…`，
  4,112 B），装为 `qcom/sm8750/lenovo/tb522fu/aw88461_acf.bin`。

## 6. EDL programmer

9008 包里的 `image/xbl_s_devprg_ns.melf`（作者机
`72c7b57d…`）。`tools/edl.sh` 通过 `EDL_LOADER` 指向你自己的 programmer（默认查找工作区 `private/firmware_TZ_2.5.10.076/...`）。

## 7. 身份数据（仅本机）

- 蓝牙地址：设备设置/原厂 NVM；写入 `/etc/modprobe.d/qca-bdaddr.conf`
  （root 0600，**不进任何提交**）。
- Wi-Fi MAC/SSID/LAN IP、序列号：不要提交。

## 8. YARP v7 recovery

initramfs 生成器需要 YARP v7 镜像作为 ramdisk 来源：

```bash
ls builds/YARP-4.0.0-16-TB522FU-yarp-local-landscape-v7-20261206.img
sha256sum ...   # 作者机 3a8e2b5a…
```

YARP 是独立产物（`oxygen-pure/YARP-TB522FU`）；镜像不随 UEFI 仓分发。
用你自己的 YARP 构建或同版本镜像。
