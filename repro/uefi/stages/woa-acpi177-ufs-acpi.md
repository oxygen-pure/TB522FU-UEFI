# WOA 阶段存档：acpi177 —— DSDT 增加 ACPI UFS0 节点
> 阶段索引与当前状态见 [README](README.md) 与 [docs/status.md](../../../docs/status.md)。

> **历史阶段说明（2026-12-17 审计；2027-01-01 同步）**：本文件是当时阶段的记录与作者机指纹；
> cleanroom 基线为 **acpi221**；当前仓库额外包含 acpi228 `EbsMarkerDxe` 与 acpi229
> WCN0 中断/Pptt（见 [`woa-acpi228-ebs-diag.md`](woa-acpi228-ebs-diag.md)、
> [`woa-acpi229-wlan-irq.md`](woa-acpi229-wlan-irq.md)）。复现当前固件请用
> [`../README.md`](../README.md) 的完整顺序；如需逐字节复现本阶段，请从本仓库
> git 历史取出当时的 `Dsdt.asl`/源码快照与补丁（例如
> `git log -- repro/uefi/mojitoProductPkg/AcpiTables/Dsdt.asl`）。


日期：2026-12-15
状态（历史阶段）：UEFI 侧可复现、当时 Windows 侧 UFS 驱动仍在定位。
后续 ufs18–ufs27 已打通 UFS 并离线安装 Windows 11 Pro 26200 到 UFS 21 号
分区、启动到 Windows 11 登录界面，见
[`repro/woa/ufs-winpe/README.md`](../../woa/ufs-winpe/README.md)、
[`woa-windows-offline-install.md`](woa-windows-offline-install.md) 与
`docs/WOA-进展.md` 最新一节。

## 为什么加这个节点

acpi175 已能启动 WinPE Setup 且触屏可用，但 WinPE / Windows 安装程序看不到
内部 UFS。没有 ACPI 设备节点时尝试过用 `SwDeviceCreate` 造软件 PnP 设备：
INF 能装、服务能绑定，但 Storport 的 AddDevice 返回失败（`prob=31
CM_PROB_FAILED_ADD`、`ProbStatus=0xC000000E STATUS_NO_SUCH_DEVICE`，自研
`mojito_ufs` 与 inbox `storufs` 都一样）。因此需要一个真实 ACPI 总线设备，
由 PnP 分配 `_CRS` 资源后交给 Storport miniport。

## DSDT 改动

`repro/uefi/mojitoProductPkg/AcpiTables/Dsdt.asl` 在 `Scope (\_SB)` 末尾增加：

```asl
        Device (UFS0)
        {
            Name (_HID, "MJT8750")
            Name (_UID, 0)
            Name (_CCA, 1)
            Name (_S0W, 3)
            Method (_STA, 0, NotSerialized) { Return (0x0F) }

            Name (_CRS, ResourceTemplate ()
            {
                Memory32Fixed (ReadWrite, 0x01D84000, 0x00031000)
                Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive)
                    { 297 }
            })
        }
```

取值依据：

- **HID**：`MJT8750`，与自研 `mojito_ufs.inf` 的
  `%DeviceDesc% = MojitoUfs_Inst, ACPI\MJT8750` 对应。
  - 曾试过 `QCOM24A5`（acpi176）：WinPE 启动时 inbox `storufs.inf` 会自动
    匹配 `ACPI\QCOM24A5` 并开始初始化 UFS，实机表现为徽标下转圈不停
    （或转完后黑屏），因此不再让启动阶段的 inbox 驱动自动绑定；改由
    WinPE helper 在我们的 `mojito_ufs` 安装完成后显式启动设备。
- **MMIO 窗**：`Memory32Fixed(0x01D84000, 0x31000)` 覆盖 sm8750 DT 的
  `ufs@1d84000` 两段资源：
  - `0x01D84000` 长度 `0x3000`（std）
  - `0x01DA0000` 长度 `0x15000`（mcq）
  并集为 `0x01D84000..0x01DB5000`，长度 `0x31000`。
- **中断 GSI 297**：sm8750 DT `ufs@1d84000` 写的是
  `interrupts = <GIC_SPI 265 IRQ_TYPE_LEVEL_HIGH>`；ACPI GSI = GIC SPI +
  32 = 265 + 32 = 297（`0x129`，与 haotian/NP05J 的 UFS DSDT 节点一致）。
- `_CCA=1`（DT `dma-coherent`）、`_S0W=3`（与 haotian UFS0 节点一致）。

## 构建与指纹

前置同 [`woa-acpi175-winpe-setup.md`](woa-acpi175-winpe-setup.md)；在
`mojito_product_prepare.py` 生成产品包之后，用本仓库的 `AcpiTables/` 覆盖
（已包含 acpi175 的全部 ACPI 表 + 本 UFS0 节点）。

```bash
SUN=/path/to/Project-SunUEFI
MU=$SUN/upstream/Mu-Silicium
KIT=/path/to/TB522FU-UEFI
cp -a "$KIT/repro/uefi/mojitoProductPkg/AcpiTables" \
      "$MU/Platforms/Xiaomi/mojitoProductPkg/"
export PATH=$SUN/build/host-tools/usr/bin:$SUN/.venv/bin:$PATH
cd "$MU/Platforms/Xiaomi/mojitoProductPkg"
"$SUN/.venv/bin/python" DeviceBuild.py build
sha256sum "$MU/Build/mojitoProductPkg/DEBUG_CLANGPDB/FV/SILICIUM_UEFI.fd"
```

作者机产物指纹（2026-12-15）：

| 产物 | sha256 |
|---|---|
| `Dsdt.asl`（含 UFS0/MJT8750） | `82e5acb822dbd6f526730d0f199a303766644e71247da0cdbd06bedb09bad3fa` |
| `SILICIUM_UEFI.fd`（acpi177） | `8ad538f2921711d7b0dc6a1e3c6c47dc0caba973f19bf9466b5c2f9589602d6f` |
| 合体 BOOT（seq=177, target=1，写完请求页） | `af0195c507844df87fe800a28ed63879d2d2ef3bc87b1eea4ee9fe7df3453f20` |

合体镜像 + 请求页（写入 `MOJREQ1\0` + `u32 target=1` + `u32 seq=177`）：

```bash
cd /path/to/YARP
python3 tools/mojito_boot_combined.py \
  --fd "$MU/Build/mojitoProductPkg/DEBUG_CLANGPDB/FV/SILICIUM_UEFI.fd" \
  --out private/analysis/wrapped_boot_dual2_acpi177.img
python3 - <<'PY'
import struct
p='private/analysis/wrapped_boot_dual2_acpi177.img'
d=bytearray(open(p,'rb').read()); o=37556224
d[o:o+16]=b'MOJREQ1\x00'+struct.pack('<II',1,177)
open(p,'wb').write(d)
PY
sha256sum private/analysis/wrapped_boot_dual2_acpi177.img
```

刷写（EDL，boot_a 在 UFS boot LUN 4）：

```bash
tools/edl.sh w boot_a --lun=4 /abs/path/wrapped_boot_dual2_acpi177.img
# 回读校验通过后
tools/edl.sh reset
```

## 实机结果（配合 WinPE helper）

- acpi177 启动可到达 WinPE 用户态（helper 弹 `mjt UFS stage1`）。
- ACPI 设备枚举成功：
  - `found=ACPI\MJT8750\0`、`hwid=ACPI\MJT8750`
  - 安装驱动前 `prob=28`（`CM_PROB_FAILED_INSTALL`），
    `ProbStatus=0xC0000490`（`STATUS_PNP_NO_COMPAT_DRIVERS`）——
    因为 `MJT8750` 不匹配任何 inbox 驱动，这正是预期状态。
- 随后 helper 安装自研 `mojito_ufs` 时触发了新的卡点（驱动启动挂起/冻结）。
  详细实验记录、现象与当前定位步骤见 `repro/woa/ufs-winpe/README.md` 与
  `docs/WOA-进展.md`。