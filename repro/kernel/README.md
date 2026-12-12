# Kernel patches

应用顺序：

1. `y900-linux-working.patch`（y900 板级/显示/触摸/相机/音频等主线移植）
2. `seamless-refresh.patch`（120/144/90/60/30 Hz 无缝刷新）
3. 把 `repro/kernel/untracked/` 的全部未跟踪源文件按相对路径放回树
4. `touch-144-irq-falling.patch`（触摸 IRQ 改为厂商的 falling；必须在
   `untracked/drivers/input/touchscreen/nt36536/` 放回之后应用）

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

- HDR/WCG 不在本 patch 范围。
- KDE 的 `kwinoutputconfig.json` 可以持久化 144；本机最终默认 144。
- `keep_link_on` / `keep_panel_on` 模块参数是调试兜底，正常自动路径不需要设置。
- 触摸 checksum 只是告警；若后续发现坏帧可再收紧。
