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
5. `hdr-wcg.patch`（HDR/WCG：DSI 属性、BT2020 Colorspace、面板 EDID）
6. `battmgr-current-sign.patch`（qcom-battmgr 快充电流符号归一化；可独立应用）
7. `panel-retained-power.patch`（熄屏只关背光、保留面板/DSI；依赖第 1 步后的面板驱动）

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
`max bpc=10`、`Colorspace=BT2020_RGB`、PQ/BT2020/400 nits 的 HDR
metadata，系统稳定。**但画面惨白**：面板/DPU 没有 HDR 色彩处理，仍按
SDR gamma 解释 PQ；需要厂商面板 HDR 序列或 DPU 色彩管理。默认关闭，
此时 KWin 把 HDR 内容 tone-map 到 SDR，颜色正常。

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
- 修法：`keep_link_on=1` + `keep_panel_on=1`（`/etc/modprobe.d/mojito-display.conf`，
  由 `finish-root-on-device.sh` 写入）让熄屏保留 DSI 链路和面板初始化
  状态；本补丁把面板 disable/enable 的提前返回改成“只 blank/unblank
  背光”，refresh-only 模式切换不受影响。
- 实测（2026-12-14）：30 s 空闲 DPMS 熄屏→触摸唤醒，屏幕正常恢复；
  重启后 modprobe.d 自动生效。代价：熄屏时面板/DSI 仍供电，只省背光；
  真正的 suspend/resume 仍是独立遗留项。

`seamless-refresh.patch` 基于 `y900-linux-working.patch` 应用后的树，改动：

- `msm_atomic_check()` 识别 refresh-only commit（同分辨率、clock/vtotal 变化），
  通过 `y900_dsi_refresh_only()` 发布状态；
- DSI bridge 在此状态下跳过 panel/link 关断，`dsi_mgr_bridge_mode_set()` 调
  `msm_dsi_host_async_timing_update()`：重算 link clock 并原位重写两条 DSI 的 timing；
- panel 驱动在该状态下跳过 disable/unprepare/re-init；
- panel mode 表加入 144/90/60/30 Hz（120 仍为默认 preferred）。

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
