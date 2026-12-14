# mojito DPU 输出色彩（HDR/WCG）

`build_mojito_display.py` 把设备自带的 QDCM 校准转成 DPU 需要的
`DPUCOLR1` 固件；`make_hdr_test_clips.py` 生成用于实机验证的 PQ 测试片。

## 1. 取校准

QDCM JSON 在设备 odm 分区里（Android 侧）：

```
/odm/etc/display/qdcm_calib_data_mojito_boe_nt36536e_38_dvt2.json
```

它是厂商数据，**不要随仓库分发**。从自己的设备/vendor 镜像取出后：

```bash
python3 repro/display/build_mojito_display.py \
    --source qdcm_calib_data_mojito_boe_nt36536e_38_dvt2.json \
    --output mojito-boe-display.bin
```

参考输出：53,590 B，sha256 `c1e40cf07457169341db09323abd654a9cd8f301f7d594eb5eb116f4ee11222c`。
使用 `VividHDRe` 模式（peak 1199.92 nit、min 0.920、GC Custom 0、
Gamut Custom 2），面板 id 3。

装到 rootfs：`/lib/firmware/qcom/sm8750/mojito-boe-display.bin`。

## 2. 内核侧

`repro/kernel/hdr-wcg.patch` 先提供 DSI 的 max bpc/HDR metadata/
Colorspace 属性和合成 EDID；`repro/kernel/hdr-color.patch` 再补：

- `regdma` 内存区（`sm8750.dtsi` 的 `0x0af80000/0x7000`，没有它
  `dpu_lutdma_init()` 直接返回 NULL，色彩块全部旁路）；
- REGDMA3 `dpu_lutdma` + DPU DSPP 的 IGCv5（1025 点 PQ/gamma2.2
  反 gamma，带 dither）、GCv2（1280 点高精度面板 gamma）、Gamut v4.3
  （17³ BT2020→P3）编程；
- EDID 的 HDR 静态元数据改成真实面板值（1207 nit 峰值、604 nit
  帧平均、0.09 nit 黑位），否则 KWin 按 497 nit 做 tone mapping，
  1000 nit 内容会比 SDR 白还暗；
- 校准加载：识别 `lenovo,y900-boe-nt36536e`，加载
  `qcom/sm8750/mojito-boe-display.bin`。

应用顺序见 `repro/kernel/README.md`（`hdr-color.patch` 在 `hdr-wcg.patch`
之后）。

## 3. 验证

浏览器里的 HDR 测试页在 Linux 上不可用：TestUFO 官方说明 Firefox
只在 macOS 支持 WCG/HDR，Chromium 需要实验特性；页面实际按 SDR 渲染，
不能作为判据。用原生 PQ 片源（mpv + `wp_color_manager_v1`）：

```bash
python3 repro/display/make_hdr_test_clips.py --out /tmp/hdr
# 把 gray_hdr264.mkv / color_hdr264.mkv 拷到设备，然后
mpv --vo=gpu-next --hwdec=no --no-audio --loop=inf --fs \
    --target-colorspace-hint=yes /path/gray_hdr264.mkv
```

- `gray_hdr264.mkv`：10 段竖直灰阶，从左到右 0/5/10/50/100/203/400/
  600/800/1000 nit（PQ、BT.2020）；正确时阶梯清晰、最右最亮。
- `color_hdr264.mkv`：上行 BT.2020 红/绿/蓝/白，下行同亮度 sRGB
  等效原色；正确时上行饱和原色，下行是更浅的橙红/黄绿/浅蓝。

实机结论（2026-12-14）：灰阶与色块均正确；SDR 路径保持色彩块旁路
（HDR 关闭时无额外处理）。

## 4. 开关

HDR 默认关闭。需要时（KDE 6.5 里 HDR 与 WCG 必须一起打开）：

```bash
kscreen-doctor output.DSI-1.wcg.enable output.DSI-1.hdr.enable
kscreen-doctor output.DSI-1.sdr-brightness.1000   # 桌面 SDR 白点
```

关闭：`kscreen-doctor output.DSI-1.hdr.disable output.DSI-1.wcg.disable`。

HDR 模式下桌面是“SDR 内容映射进 PQ”：SDR 亮度设得低会显得发灰，
按喜好调 `sdr-brightness`（参考 200–1000 nit）。