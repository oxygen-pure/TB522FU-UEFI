# Kernel patches

基底：`arkylin/y900-linux` 公共分支 `y900/m184-ctty`。推荐 checkout
`eccf7f8cd`（已含 `759ead12e` 与 `commits/0001..0003`，不要再重复
`git am`）；若从 `759ead12e` 开始，先应用 `commits/0001..0003`。
`759` 距旧 origin tip `623188dd0` 有 28 个提交（19 arkylin、
8 `Codex <codex@localhost>`、1 `y900 <y900@local>`）。

应用顺序：

1. `y900-linux-working.patch`（y900 板级/显示/触摸/相机/音频等主线移植）
2. `seamless-refresh.patch`（120/144/90/60/30 Hz 无缝刷新）
3. 把 `repro/kernel/untracked/` 的全部未跟踪源文件按相对路径放回树
4. `touch-144-irq-falling.patch`（触摸 IRQ 改为厂商的 falling；必须在
   `untracked/drivers/input/touchscreen/nt36536/` 放回之后应用）
5. `touch-esd-idle-keep-irq.patch`（follower 空闲/IRQ 风暴时重下固件；
   必须在 144 补丁之后，`REPRODUCE.md` §6 也列了这一步）
6. `hdr-wcg.patch`（HDR/WCG：DSI 属性、BT2020 Colorspace、面板 EDID）
7. `battmgr-current-sign.patch`（qcom-battmgr 快充电流符号归一化；可独立应用）
8. `panel-retained-power.patch`（熄屏只关背光、保留面板/DSI；依赖第 1 步后的面板驱动）
9. `dpu-video-stop-order.patch`（DPU 视频 disable 先 cleanup 再停 timing；修黑屏）
10. `dsi-disable-video.patch`（停视频后保留控制器发 DCS；修 SET_DISPLAY_OFF -22）
11. `touch-wdt-recovery.patch`（触摸固件 WDT 态检测 + 重下；含诊断参数）
12. `hdr-color.patch`（DPU 输出色彩：REGDMA3 + IGCv5/GCv2/Gamut v4.3 +
    校准加载；必须在 `hdr-wcg.patch` 之后）

`hdr-wcg.patch`（基于 `touch-144-irq-falling.patch` 之后的树）：

- 在 `msm_drm_kms_init()` 的 `drm_mode_config_reset()` **之后**给 DSI
  connector attach `max bpc`(8..10)、`HDR_OUTPUT_METADATA` 和
  `Colorspace`(BT2020_RGB/YCC)。不能在 connector init 里做：bridge
  connector 此时 `state == NULL`，会空指针并触发 `oops=panic`；
- `msm_kms.c` 里带一份 256 字节合成 EDID（10-bit RGB、BT2020、ST2084/PQ、
  497/400/0.052 nits）。这块内屏没有 EDID，KWin 6.8 的 HDR 判定要求
  EDID 声明 PQ/BT2020；DTD 是合规占位（真实 pixel clock 1.4346 GHz
  超出 EDID 字段），KWin 不从 EDID 取模式。

实测：KWin 6.8.4 从 `HDR: incapable` 变为可开；开启后 `drm_info` 显示
`max bpc=10`、`Colorspace=BT2020_RGB`、PQ/BT2020 的 HDR metadata，
系统稳定。只应用本补丁时画面会惨白（信号是 PQ，但 DPU 没有色彩处理）；
`hdr-color.patch` 会接上 DPU 色彩块，并把这份 EDID 的 HDR 静态元数据
从 497/400 nits 修正为真实面板的 1207/604 nits。默认关闭，此时 KWin
把 HDR 内容 tone-map 到 SDR，颜色正常。

`hdr-color.patch`（依赖 `hdr-wcg.patch` 及前面的面板/DPU 补丁）：

- `sm8750.dtsi` 补 `regdma` 内存区（`0x0af80000/0x7000`）。没有这个
  region，`dpu_lutdma_init()` 返回 NULL，三块色彩全部旁路——这是
  本机 HDR 一直“信号通、画面不对”的直接原因之一。
- 新增 REGDMA3 `dpu_lutdma`、GCv2、IGCv5、Gamut v4.3 和
  `dpu_output_color`，并在 DSPP/CTL/catalog/atomic_check 里接好：
  PQ（or BT2020 SDR）→ IGC 反 gamma → Gamut 17³（BT2020→P3）→
  GC 面板 gamma → DSC/DSI。
- `dpu_output_color_init()` 从 `msm_drm_kms_init()` 的 connector 循环
  调用（reset 之前 connector 没有 state），识别
  `lenovo,y900-boe-nt36536e` 并加载 panel id 3 的
  `qcom/sm8750/mojito-boe-display.bin`。
- 校准固件由 `repro/display/build_mojito_display.py` 从设备自带 QDCM
  的 `VividHDRe` 模式生成（peak 1199.92 nit、min 0.920、GC Custom 0、
  Gamut Custom 2）；QDCM 是厂商数据，不随仓库分发。

实机验证（2026-12-14，原生 PQ 片源，见 `repro/display/README.md`）：
0–1000 nit 灰阶阶梯顺序/区分正确；BT2020 原色饱和、同亮度 sRGB 原色
落在其内；SDR 路径（HDR 关闭）色彩块保持旁路。**浏览器的 HDR 测试页
在 Linux 上不成立**（TestUFO 官方：Firefox 仅 macOS 支持 WCG/HDR），
不要用它判断。默认关闭，需要时
`kscreen-doctor output.DSI-1.wcg.enable output.DSI-1.hdr.enable`。

`battmgr-current-sign.patch`（可独立应用）：

- SM8750 的 ADSP 在快充（PD 9 V、约 50 W）时把 `current_now` 报成负值，
  而 `status` 仍是 `Charging`。UPower 1.91 的
  `up-device-supply-battery.c` 有一条 workaround：`status=charging` 但
  `current_now < 0` 时改判 `discharging`，于是 KDE 电池图标显示“正在放电
  49 W”。
- `qcom_battmgr_bat_get_property()` 在 `status == CHARGING` 且值为负时对
  `CURRENT_NOW` / `POWER_NOW` 取绝对值。
- 实测（2026-12-13，原厂充电器）：9.6 V、`current_now` +10.5–11.5 A、
  70%→74%、UPower 全程 `charging`；修前同条件报 `discharging`。

`panel-retained-power.patch`（依赖 `y900-linux-working.patch` 后的面板驱动）：

- TB522FU 的面板 reset（GPIO 98）和 TE（GPIO 86）是 **TUIC-secure** 的
  TLMM 页，Linux 不能 request；驱动里 `reset_gpio` 为空，冷启动能亮是
  因为 ABL 已经初始化了面板。
- 面板一旦被 DSI/供电真正断电再上电，驱动自己的初始化序列无法可靠地把
  它救回来：KWin 报 DPMS On、合成器截图正常，物理屏却是带背光的黑。
  参考项目 tb522fu-debian 也把这个记为公开遗留项。
- 修法：`keep_panel_on=1`（`/etc/modprobe.d/mojito-display.conf`，由
  `finish-root-on-device.sh` 写入）让面板保持供电和初始化状态；DSI 链路
  和 DPU 仍正常断电/上电，本补丁把面板 disable/enable 的提前返回改成
  “只 blank/unblank 背光”，refresh-only 模式切换不受影响。
- 链路重启是可行的：面板保留后，DPMS off 只关背光和链路；on 时链路重新
  初始化（`clk_status=0x8047c3`），桌面恢复。
- 实测（2026-12-14）：连续 3 次 30 s 空闲 DPMS 熄屏→触摸唤醒均恢复；
  无 `SET_DISPLAY_OFF`/`vdds`/vblank 错误；重启后 modprobe.d 自动生效。
- **2026-12-15 补充**：空闲熄屏（PowerDevil `TurnOffDisplayWhenIdle`，
  作者机 30 min）会让 DSI 链路断电；链路重启时 DDIC 可能把输出锁在
  关闭状态——背光正常、KWin 报 On，物理屏却黑。现在亮屏时补发一次
  `SET_DISPLAY_ON`（不重跑初始化、不切供电），实测电源键正常节奏与
  1 秒内连按都能恢复。
- 全保留 fallback：再设 `msm.keep_link_on=1`（DSI 链路也不断电）。
- 代价：熄屏时面板供电仍保留（省背光、PHY/PLL/DPU）；真正的
  suspend/resume 仍是独立遗留项。

`dpu-video-stop-order.patch`（来自 Project-SunUEFI 0229）：

- `dpu_encoder_phys_vid_disable()` 原来先停 timing engine、等 vsync，最后才
  `dpu_encoder_helper_phys_cleanup()`。video 模式的 CTL flush 只在帧边界被
  消费；停掉 timing 后 cleanup 的 flush 会被随后的 CTL_START 吞掉，旧配置
  留在 shadow 寄存器里，下次 enable 时 SSPP fetch 不重启——寄存器读回全对，
  屏幕只出 mixer 的 border 色（黑）。
- 修法：cleanup 提前到停 timing engine 之前（仍先断开 slave 的 master-timing
  mux），让 flush 在帧边界消费。

`dsi-disable-video.patch`：

- DPMS 关屏时 `dsi_mgr_bridge_disable()` 先调用 `msm_dsi_host_disable()`，
  把控制器整个关掉；随后面板的 `novatek_disable()` 再发
  `SET_DISPLAY_OFF` 就会以 -EINVAL(-22) 失败，面板收不到关屏/睡眠命令。
- 新增 `msm_dsi_host_disable_video()`：停 video、sw reset，再
  `dsi_video_idle()` 让控制器保持 ENABLE 但无 timing engine，面板的 DCS
  仍可发出；真正的关控制器留到 post_disable/power_off。
- `power_off` 里清 `enabled`/`video_engine_started`，避免下次 power_on 的
  状态残留。
- 注意：这修的是 DCS 可达性；y900 面板真正的“断电→上电”仍依赖
  `keep_panel_on`（见 panel 补丁），因为面板没有 Linux 可用的 reset。

`seamless-refresh.patch` 基于 `y900-linux-working.patch` 应用后的树，改动：

- `msm_atomic_check()` 识别 refresh-only commit（同分辨率、clock/vtotal 变化），
  通过 `y900_dsi_refresh_only()` 发布状态；
- DSI bridge 在此状态下跳过 panel/link 关断，`dsi_mgr_bridge_mode_set()` 调
  `msm_dsi_host_async_timing_update()`：重算 link clock 并原位重写两条 DSI 的 timing；
- panel 驱动在该状态下跳过 disable/unprepare/re-init；
- panel mode 表加入 144/90/60/30 Hz（120 仍为默认 preferred）。

`touch-wdt-recovery.patch`：

- 风暴时触摸芯片上报 `fd fd fd…`（`byte1..6 ∈ {0xFD,0xFE}`），这是
  Novatek 固件看门狗复位态；厂商驱动 `nvt_spi_wdt_fw_recovery()` 连续
  >10 帧即判定并重下固件。本驱动此前只按 IRQ 速率兜底，会白等约 3 秒。
- 现在按同样规则计数，交给 ESD 工作线程（进程上下文）重下固件
  （follower 走 `nvt_update_firmware_no_eng_reset()`），日志
  `firmware WDT state: re-downloading firmware`；速率兜底保留。
- 附带两个默认关闭的诊断参数：`report_len_override`（厂商 SPI 处理函数
  读 80 字节，本变体写 109，可运行时对比）与 `report_dump`（限速打印
  前 96 字节，用于确认 FD 模式）。
- 2026-12-15 实测：10 分钟屏幕常亮 + 3.5 分钟熄屏，IRQ 均 0/s、无风暴；
  `report_len_override=65/121` 会立即诱发中断（长度语义敏感），但 80 与
  109 都能保持安静，说明读长度不是风暴的唯一诱因。

`touch-144-irq-falling.patch`：

- 厂商触摸节点用 `novatek,irq-gpio = <&tlmm 162 0x2001>`（falling/active-low），
  y900 DTS 原来写成 `IRQ_TYPE_EDGE_RISING`；144 下会产生 IRQ 风暴和坏帧；
- 驱动和 DTS 都改为 `IRQ_TYPE_EDGE_FALLING`，`irq_trigger` 参数默认 2；
- NT36536 的 report checksum 改为“告警但继续解析”，与厂商 IRQ 路径一致。

实测（2026-12-12，TB522FU + Fedora 45，内核 7.3.0-tb522fu-probe01+）：
KDE 在 **30/60/90/120/144 Hz** 之间切换，显示和触摸都正常；dmesg 可见两条
DSI 分别写入对应 timing，没有 panel off/on；144 冷启动也验证过。

注意：

- KDE 的 `kwinoutputconfig.json` 可以持久化 144；本机最终默认 144。
- `keep_link_on` / `keep_panel_on` 模块参数是调试兜底，正常自动路径不需要设置。
- 触摸 checksum 只是告警；若后续发现坏帧可再收紧。
