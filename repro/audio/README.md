# Audio（六扬声器 / SM8750 + AW88461）

## 文件

| 文件 | 说明 |
|---|---|
| `TB522FU.conf` | UCM（`/usr/share/alsa/ucm2/...` 的源） |
| `ucm.tar.gz` | 按 `/usr/share/alsa/ucm2` 展开的 UCM 包 |
| `TB522FU-tplg.bin` | AudioReach 拓扑（10,276 B；装到 `/lib/firmware/qcom/sm8750/TB522FU-tplg.bin`） |
| `decoded.conf` | 拓扑的文本解码（可 `alsatplg -c decoded.conf -o TB522FU-tplg.bin` 重建） |
| `checks.json` / `manifest.json` | 生成/校验记录与哈希 |
| `source.json` | 上游 `linux-msm/audioreach-topology` `d6bb205a`（BSD-3-Clause）与参考项目 |
| `topology-src/` | 上游模板树（BSD-3-Clause，见其中的 LICENSE） |
| `../fedora/fedora-configs.tar.gz` 内 | UCM 安装后的实际文件 |

## 缺口（重要）

项目的 **`TB522FU.m4` 源模板不在当前工作区**（生成 `TB522FU-tplg.bin` 后只保留了
binary、`decoded.conf` 和 `manifest`）。因此复现音频拓扑有两条路：

1. 直接使用 `TB522FU-tplg.bin`（哈希在 `manifest.json`）；这是本机实际验证的
   二进制，UCM/ACF 正确时即可工作。
2. `decoded.conf` **不能直接反向编译**：`alsatplg -c` 会报
   `cannot find data 'stream0.wrsh_ep1:tuple0'`（解码输出丢了
   SectionData），所以它不是可重编译的源。当前唯一可复现产物是
   `TB522FU-tplg.bin`；`TB522FU.m4` 源模板丢失，找回后才能从源重建。

`TB522FU.m4` 若以后找回，应补进本目录；在此之前不要声称“从 m4 完整重建”。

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
