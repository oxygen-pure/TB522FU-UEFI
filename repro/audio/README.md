# Audio（六扬声器 / SM8750 + AW88461）

## 文件

| 文件 | 说明 |
|---|---|
| `TB522FU.conf` | UCM（`/usr/share/alsa/ucm2/...` 的源） |
| `ucm.tar.gz` | 按 `/usr/share/alsa/ucm2` 展开的 UCM 包 |
| `TB522FU-tplg.bin` | AudioReach 拓扑（10,276 B；装到 `/lib/firmware/qcom/sm8750/TB522FU-tplg.bin`） |
| `tb522fu-m4/` | 拓扑源模板：`TB522FU.m4` + `tb522fu/{module_tdm,module_mfc_cfg,subgraph-stream-playback}.m4`，来自 `tb522fu-debian` `e77aeae`（BSD-3-Clause） |
| `decoded.conf` | `alsatplg -d` 的只读解码（缺 SectionData，不能反编译；重建请用 m4） |
| `checks.json` / `manifest.json` | 生成/校验记录与哈希 |
| `source.json` | 上游 `linux-msm/audioreach-topology` `d6bb205a`（BSD-3-Clause）与参考项目 |
| `topology-src/` | 上游模板树（BSD-3-Clause，见其中的 LICENSE） |
| `../fedora/fedora-configs.tar.gz` 内 | UCM 安装后的实际文件 |

## 源与重建（2026-12-07 已闭环）

`TB522FU.m4` 没有丢：它在 `sources/uefi_ref/tb522fu-debian` 的
`configs/audio/` 里（recipe commit `e77aeae`），本目录的 `tb522fu-m4/`
就是该版本的拷贝。之前“m4 丢失 / `decoded.conf` 不能反编译”的判断是
搜索输出被截断造成的误判；`decoded.conf` 确实不能反编译，但不再需要它。

从 m4 重建（规范要求 GNU m4 1.4.21；主机已装 `m4` 即可，TWRP prebuilts 里的 `m4` 仅作可选来源，部分主机不可用）：

```bash
M4="${M4:-m4}"   # 或指向你的 GNU m4 1.4.21
$M4 -I repro/audio/tb522fu-m4 -I repro/audio/topology-src \
    repro/audio/tb522fu-m4/TB522FU.m4 > /tmp/TB522FU.conf
alsatplg -c /tmp/TB522FU.conf -o /tmp/TB522FU-tplg.bin
```

作者机结果：sha256 `87ab7a2b…`，与出货 `TB522FU-tplg.bin` **逐字节一致**
（`alsatplg` 会打印两条 route 警告，属于正常现象，输出仍正确）。
`manifest.json` / `checks.json` 是当时脚本的审计记录。

## ACF

`aw88461_acf.bin` 是厂商二进制，从自己的 vendor 镜像 `/firmware/aw882xx_acf.bin`
提取（4,112 B，作者机 `6cfebc68…`），装为
`/lib/firmware/qcom/sm8750/lenovo/tb522fu/aw88461_acf.bin`。

## 安装要点

- `snd_soc_wcd939x` 必须随 modules-load 提前加载，否则声卡 deferred。
- 拓扑文件名必须是 `qcom/sm8750/TB522FU-tplg.bin`（AudioReach 从 card driver+model
  生成该名，DT 不要写 firmware-name）。
- UCM 装到 `/usr/share/alsa/ucm2/`；WirePlumber 应出现 “Internal speakers”。
- 音量上限按参考保护限制 767/1023；DSP speaker protection 未启用。
