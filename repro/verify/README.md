# 验证清单

本目录记录作者机的期望哈希与最小验证命令。复现时把“作者机”列换成
你自己的输入哈希，但**输出**（dual2/Image/ESP/root 大小/双启动）应
一致。

## 作者机镜像哈希

| 产物 | sha256（前 16） |
|---|---|
| 原厂 boot_a | `5cc96eae41268d8a` |
| dual2 boot_a | `1a09633de16702bc` |
| 产品 FD | `075ee657f91dfca2` |
| APP payload | `397046e9749896f6` |
| 128G Image | 38,881,792 B |
| ESP（128G fix） | `a8efcd12f6360299` |
| Fedora root 备份 | `6be2633c18c2864a`（8.28 GB） |
| YARP v7 镜像 | `3a8e2b5ae29758a2` |
| systemd stub | `7c9e61a5b168725e` |

## 最小验证

```bash
# Android
adb shell 'getprop sys.boot_completed; df -h /data | tail -1'
# 期望 1；/data 318G

# Fedora
ssh root@10.42.0.1 'uname -r; df -h /; btrfs filesystem show /; ls /home; du -sh /home/mojito'
# 期望 7.3.0-tb522fu-probe01+；/ 128G；2 devices；/home/mojito 53M

# 双启动
# 默认 Android；重启，3s 选择页按音量下+电源 → Fedora
```

## clean-room（2026-12-07 已跑 kernel/UKI/ESP，未跑 UEFI/Fedora）

- 干净目录 + 公开 repro；y900 基底 `759ead12e`；3 个 commit +
  `y900-linux-working.patch` + `repro/kernel/untracked/` 全部未跟踪源；
  initramfs 9,266,636 B；Image 38,881,792 B；UKI 39,014,400 B；
  ESP 1 GiB（FAT 4K）。
- 结果：**构建成功**；Image sha256 `b05b0c29…` 与作者机
  `72cb5249…` 不同（构建时间戳/UTS 等非确定性），**不是
  bit-reproducible**，功能一致。
- 本轮修复的遗漏：`sm8750-lenovo-y900-camera.dtsi` 等 21 个未跟踪源文件
  已加入 `repro/kernel/untracked/`；第一次 clean-room 因为漏了它们
  在 dtb 处失败。
- UEFI 侧同类遗漏：`mojitoProbePkg`（25 个作者文件）此前只存在于工作树，
  已加入 `repro/uefi/`；`prepare_simpleinit.py` 的 1 行修复也已成补丁。
  出货 product 包里还有 3 处脚本不产出的上机修复（DRAM_01..11、
  cold-HOB 回退、direct-entry 诊断），已成 `repro/uefi/product-bringup.patch`。
- UEFI SimpleInit 腿（2026-12-07）：从干净 simple-init 树按
  pin → 固件补丁 → pump → ui → build 重建成功（26,828,800 B，
  `a6b100a0…`）。出货是 26,824,704 B / `6fcf5ecc…`；再试回退出货树缺少的
  `bootdef.c` include、`uefi_pointer.c` hotplug，并换用出货记录的 Noto CJK
  SC 字体（`a87df318…`），仍得到 26,828,800 B（哈希变、尺寸不变）。
  **4 KiB 差异根因未定位，APP 尚未逐字节复现**；干净序列是规范路径，
  功能待上机确认。
- UEFI product 腿：用 `repro/uefi/mojitoProbePkg` 重新生成 product 包
  （`mojito_product_prepare.py` 成功，SimpleInit 摘要 `6fcf5ecc…`）并打
  `product-bringup.patch`，`DeviceBuild.py build` 成功。FD 与出货
  `075ee657…` 的差异只有 **7 个字节**（`Dec 6 2026`/`06:24:53` 的编译
  日期时间字符串），其余 3 MiB 逐字节一致；product 源与出货包一致
  （仅少一个 `.orig` 备份）。这是作者机同树重建，还不是干净树。
- Audio：`TB522FU.m4` 已找回（`tb522fu-debian` `e77aeae`
  `configs/audio/`，已放 `repro/audio/tb522fu-m4/`）；用 m4 展开 +
  `alsatplg -c` 重建的 `TB522FU-tplg.bin` 与出货逐字节一致
  （`87ab7a2b…`）。`decoded.conf` 不能反编译，仅作阅读。
- 仍未做：UEFI FD/APP、Fedora root/128G 的 clean-room 重装；按清单继续。

## clean-room（尚未执行的部分）

- [ ] 干净 checkout + 全部 pin。
- [ ] 设备 dump 全部就位并记录哈希。
- [ ] UEFI FD/APP/dual2 哈希一致。
- [ ] Image/UKI/ESP 哈希一致。
- [ ] Fedora root 128G、`/home`、sshd。
- [ ] 双启动 + Android 数据。
- [ ] 把结果写进本文件；通过前不宣称“可复现”。
