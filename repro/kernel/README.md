# Kernel patches

应用顺序：

1. `y900-linux-working.patch`（y900 板级/显示/触摸/相机/音频等主线移植）
2. `seamless-refresh.patch`（本目录，120/144/60 Hz 无缝切换）
3. 把 `repro/kernel/untracked/` 的全部未跟踪源文件按相对路径放回树
4. `touch-144-retry.patch`（144 下 NT36536 报告撕裂时短延迟重读；必须在
   `untracked/drivers/input/touchscreen/nt36536/` 放回之后应用）

`seamless-refresh.patch` 基于 `y900-linux-working.patch` 应用后的树，改动：

- `msm_atomic_check()` 识别 refresh-only commit（同分辨率、clock/vtotal 变化），
  通过 `y900_dsi_refresh_only()` 发布状态；
- DSI bridge 在此状态下跳过 panel/link 关断，`dsi_mgr_bridge_mode_set()` 调
  `msm_dsi_host_async_timing_update()`：重算 link clock 并原位重写两条 DSI 的 timing；
- panel 驱动在该状态下跳过 disable/unprepare/re-init；
- panel mode 表加入 144/90/60/30 Hz（120 仍为默认 preferred）。

`touch-144-retry.patch` 在 NT36536 的 report checksum 失败时，短延迟重读
121 字节帧两次再丢弃。它只能让 144 下的 checksum 失败短时归零；运行一段
时间后控制器仍会持续返回坏帧，触摸再次失效，属于缓解不是根治。

实测（2026-12-12，TB522FU + Fedora 45，内核 7.3.0-tb522fu-probe01+）：
KDE 在 120/144/60 之间切换，144 和 60 画面正常；dmesg 可见两条 DSI 分别写入
`616x2640`（144）和 `682x5720`（60）的 timing，没有 panel off/on。

注意：

- **触摸**：144 下 checksum 问题只能用 `touch-144-retry.patch` 短时缓解，
  长时间仍失效；144 触摸不可靠，120 为安全默认。
- 90/30 Hz 已加入 mode 表，但还未实机验证；HDR/WCG 不在本 patch 范围。
- KDE 的 `kwinoutputconfig.json` 若持久化 144，144 冷启动显示可以起来，但
  触摸不可靠；建议默认配置 120。
- `keep_link_on` / `keep_panel_on` 模块参数是本 patch 的调试兜底，正常自动路径
  不需要设置。
