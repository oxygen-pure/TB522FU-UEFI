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
  FD/APP 的 clean-room 尚未跑，只做到“素材齐全”。
- 仍未做：UEFI FD/APP、Fedora root/128G 的 clean-room 重装；按清单继续。

## clean-room（尚未执行的部分）

- [ ] 干净 checkout + 全部 pin。
- [ ] 设备 dump 全部就位并记录哈希。
- [ ] UEFI FD/APP/dual2 哈希一致。
- [ ] Image/UKI/ESP 哈希一致。
- [ ] Fedora root 128G、`/home`、sshd。
- [ ] 双启动 + Android 数据。
- [ ] 把结果写进本文件；通过前不宣称“可复现”。
