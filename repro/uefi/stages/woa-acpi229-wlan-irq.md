# acpi229：WCN0 ACPI MSI 中断资源（GIC_SPI 141 → GSIV 173）与 WLAN 事件驱动

_2027-01-01 深夜实机验证（acpi228 基线 + 本阶段增量）。_

## 1. 改动

- `repro/uefi/mojitoProductPkg/Applications/ProductCore/MojitoPcieSsdt.asl`：
  `WCN0._CRS` 在 4 个 Memory32Fixed 窗口后新增：

  ```asl
  Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive) { 173 }
  ```

  来源：SM8750 `pcie0` 的 `msi0` = DT `GIC_SPI 141`，ACPI GSIV = SPI + 32 =
  **173**（与 `BTHU`/`UFS0` 相同换算）。DesignWare root complex iMSI 接收器
  的 bank 0 输出 `msi0`，覆盖 endpoint MSI 使用的向量 0/16。
- 重新生成 `MojitoPcieSsdt.h`（AML 166 → 175 B，`iasl 20260408`）。
- 同时把 `Pptt.aslc` 加入 `AcpiTables.inf`（2027-01-01 审计修复；已随本 FD
  重建成功）。
- 不修改 DSDT、EBS marker、display/GPU、SimpleInit 或 APP payload。

## 2. 指纹与备份

| 产物 | 大小 | sha256 |
|---|---:|---|
| `MojitoPcieSsdt.aml` / `MojitoPcieSsdt.h` | 175 B | 见构建树 |
| 候选 FD `private/analysis/fd_acpi229_wlanirq.bin` | 3,145,728 B | `1b4214e189b28bf0a643723fbabed6c0e7170d884550910938e17ab2ef05de12` |
| 合体 BOOT zero | 100,663,296 B | `25a5cefa0f4f61529d88f7f0a2abac7c942ec7342cdfbd1db9dcac754a697a80` |
| 合体 BOOT target=1 seq=229 | 100,663,296 B | `83cdda43b08aa8beb1ae9eada6315eecdd4c128f066de55247ec57f0eff3cfb9` |
| 写入前当前 `boot_a`（acpi228 target1） | 100,663,296 B | `3d0500e0a6ef6647f34c18396734b573953447b5a15458ce5bec426c9b38e885` |

刷写前已按 EDL LUN4 备份当前 `boot_a` 到
`private/analysis/before_acpi229_boot_a.img`；写入后回读校验
`BOOT_A_VERIFY_MATCH`。

## 3. 构建与刷写命令

```bash
# 1) 把 overlay ASL/H 复制到产品树（产品树当前已有其余 acpi228 overlay）
cp repo/repro/uefi/mojitoProductPkg/Applications/ProductCore/MojitoPcieSsdt.asl    repo/repro/uefi/mojitoProductPkg/Applications/ProductCore/MojitoPcieSsdt.h    $MU/Platforms/Xiaomi/mojitoProductPkg/Applications/ProductCore/
# Pptt.aslc 同样已加入产品树 AcpiTables/AcpiTables.inf
cd $MU/Platforms/Xiaomi/mojitoProductPkg && $SUN/.venv/bin/python DeviceBuild.py build

# 2) 合成合体 BOOT（target=1 seq=229 写请求页）
MOJITO_ROOT=$YARP SUNUEFI_ROOT=$SUN MOJITO_TOOLCHAIN=$SUN/build/host-tools/usr/bin   python3 tools/mojito_boot_combined.py --fd private/analysis/fd_acpi229_wlanirq.bin   --app private/woa/full_cleanroom_20261224_b/work/app_payload_b.bin   --out private/analysis/wrapped_boot_dual2_acpi229_wlanirq_zero.img
# Python 在偏移 37556224 写入 b"MOJREQ1\0" + <u32 1> + <u32 229>

# 3) EDL（9008）
tools/edl.sh r boot_a "$PWD/private/analysis/before_acpi229_boot_a.img" --lun=4
tools/edl.sh w boot_a "$PWD/private/analysis/wrapped_boot_dual2_acpi229_wlanirq_target1.img" --lun=4
tools/edl.sh r boot_a /tmp/verify.img --lun=4 && sha256sum /tmp/verify.img
tools/edl.sh reset
```

## 4. Windows 侧验证（qcom_wlan 26.12.19.37 / oem89.inf）

- 驱动在 `WcnEvtD0EntryPostInterruptsEnabled` 读取 WDF `WDF_INTERRUPT_INFO`：
  - acpi228（无中断资源）：`IntVector=0`，`UseInterrupt=0`，保留 1 ms 轮询回退；
  - acpi229：`IntVector=2048`（Windows GIC 向量），`UseInterrupt=1`。
- `WcnEvtIsr` 读 DBI `0x830` 清 pending，`WcnEvtDpc` 置 `WorkEvent` 唤醒 worker；
  worker 在未 `Join.Authorized` 时用 10 ms 控制路径 watchdog，`JoinAuthorized=1`
  后改 1000 ms 仅作安全兜底（不再 1 ms 连续轮询）。
- `Diag` 新增 `UseInterrupt`、`JoinStarted/Associated/Authorized`、`IrqCount/DpcCount/WakeCount/TimeoutCount/IsrSpurious`；每 ~1 s 刷新一次。
- 实机结果（2027-01-01 23:12–23:13，acpi229 + 19.37）：
  - `PNP=DEVPKEY_Device_DriverVersion=26.12.19.37`、`oem89.inf`；
  - `UseInterrupt=1`、`IntVector=2048`、`JoinAuthorized=1`；
  - `IrqCount≈3340`、`DpcCount≈3284`、`IsrSpurious=0`、`TimeoutCount≈542`
    （连续工作后计数随启动时长/流量变化；中断唤醒占主导）；
  - `WLAN Up 2.4 Gbps`，网关 10 次 ping `1,1,2,2,1,2,3,2,3,1 ms`。
  - 历程：19.35 在 1000 ms 兜底等待下关联超时；19.36 用固定 10 ms 可连接
    但仍有 100 Hz 轮询；19.37 为自适应（未关联 10 ms / 已授权 1000 ms）。

## 5. 边界

- 仅验证了 acpi229 热重启/冷启动各一次；未做长时下载 soak、WPA3 重连压测与
  S0/Hibernate 恢复回归。
- `MojitoPcieSsdt.h` 与 `AcpiTables.inf` 变更已随本 FD 构建；产品树现有
  acpi228 EBS 诊断代码保留。
- 回退：EDL 写回 `private/analysis/before_acpi229_boot_a.img`（acpi228 target1）。
