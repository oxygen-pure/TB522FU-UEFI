# Windows 音频（`mojito_audio.sys` WaveRT 扬声器 + 麦克风端点）

**状态：2026-12-22 实机验证（历史环境 acpi219/26200；Windows 11 ARM64，
`mojito_audio` 1.1.0.6 + `mojito_batt` 0.7.2.0）。2026-12-22 官方 26300
cleanroom（现网 acpi221 + `mojito_batt` 0.9.0.8，音频桥行为不变）已安装
同版本驱动并加载扬声器/麦克风端点（`AudStage=11`、`AudAmpMask=63`）；
按用户要求 cleanroom 当次**未做**播放/录音测试。**
Windows 默认扬声器端点 `Speakers (Mojito TB522FU Speakers (AW88461))`
通过 ADSP AudioReach 与 6 颗 AW88461 功放正常播放 PCM；**2026-12-22
`mojito_audio` 1.1.0.6 修复音量/静音未实际作用于 PCM 的问题**：驱动按
Windows 端点拓扑下发的 dB 值查表做 16-bit PCM 软件缩放/静音（50% 音量
= -10.5 dB、Q15 增益 9783；静音输出全 0），用 440 Hz 播放 + WCD9390 麦克风
回采实测未静音 50% 幅值约 `2.05e-3`、`mute=1` 降到约 `4.6e-5`（底噪）。
**2026-12-21 深夜新增 WCD9390 SoundWire 麦克风采集端点**
`Microphone Array (Mojito TB522FU Speakers (AW88461))`：WASAPI 共享捕获、
WinRT `MediaCapture` 纯音频 AAC 录音，以及扬声器 440 Hz 播放与麦克风
同时采集（录到 440 Hz 能量）均已实机验证。**`mojito_batt` 0.7.2.0 修复
开机重放残留 `GprTxData`（旧 408 B `kGraph40`）导致图 `0x4010` 重复
（status 24 = `AR_EDUPLICATE`）/播放无声**：重启验证 `Graph0Status=0`、
`Graph40Status=0`。Windows Camera 应用的视频录制仍未打通，根因是
Media Foundation 视频编码/D3D 类型管线（不是麦克风缺失，见
[`../camera-win/README.md`](../camera-win/README.md)）。

本驱动是 [Microsoft Simple Audio Sample](https://github.com/microsoft/Windows-driver-samples/tree/main/audio/simpleaudiosample)
（MIT，许可全文见 [`LICENSE-MS-SAMPLE.txt`](LICENSE-MS-SAMPLE.txt)，
原 README 见 [`README-MS-SAMPLE.md`](README-MS-SAMPLE.md)）的本地改编：
移除全部 WDF/KMDF 依赖（纯 WDM PortCls），接上 `mojito_batt.sys` 提供的
ADSP GPR 传输，驱动 AudioReach 拓扑、TDM、SMMU 与功放，并新增 WCD9390 →
SoundWire → LPASS 的 PCM 采集路径。

## 1. 文件

| 路径 | 说明 |
|---|---|
| `src/Source/` | 驱动源码（14 个 `.cpp` + 头文件）；`Main/mojito_audio.inf` 为设备 INF（DriverVer `12/22/2026,1.1.0.6`） |
| `src/build.sh` | 主机构建/签名脚本（clang-19 + WDK 10.0.26100.0 ARM64 库） |
| `tools/gen_acf.py` | 从**使用者自己的**原厂 `aw882xx_acf.bin` 生成 `acf_regs.h`（不入库） |
| `tools/gen_cmds.py` | 生成 `audio_cmd_blobs.h`（PRM 时钟 + 10 个 SET_CFG + prepare/start，共 15 包） |
| `tools/gen_graph.py` | 生成 `graph_pkts.h`（`kGraph0` / `kGraph40`，供 `mojito_batt` 打开图） |
| `tools/gen_a5_capture.py` | 生成 `a5_capture_pkts.h`（WCD9390 采集图 0x4009/0x4003 的 18 个包） |
| `tools/miccap.cpp`、`tools/mcarec_test.ps1` | WASAPI 共享捕获自测（写 `C:\Windows\Temp\miccap.log/.raw`）与 WinRT `MediaCapture` 纯音频 AAC 录制示例 |
| `../battery/src/mojito_batt.c`、`.inf`、`graph_pkts.h` | 0.7.2.0：`adsp_apps` GPR 通道、图打开与 `\Device\MojitoAdsp` 桥（0.7.1.0 加入）；0.7.2.0 修复开机重放残留 host 调试包；当前 0.9.0.8 保留音频桥并增加传感器 GLINK/FastRPC |

`acf_regs.h`、`audio_cmd_blobs.h`、`a5_capture_pkts.h` 不随仓库保存，构建时在
输出目录 `gen/` 生成；`repro/woa/battery/src/graph_pkts.h` 是生成结果
（与 `tools/gen_graph.py` 输出逐字节一致），被 `mojito_batt.c` 直接
`#include`。`gen_a5_capture.py` 生成的包与作者机验证版本除首行注释外
逐字节一致。

## 2. 硬件与软件链路

### 2.1 扬声器播放

- **SoC / 声音后端**：SM8750P（mojito）。AudioReach 前端图 `0x4001`
  （`WR_SH 0x6001 → PCM_DEC 0x6002 → PCM_CNV 0x6003 → LOG 0x6004`），
  后端图 `0x4010`（`LOG 0x6100 → MFC 0x6101 → TDM_RX 0x6102`），两图
  通过 `0x6004 → 0x6100` 连接。两张图由 `mojito_batt` 在 ADSP 通道就绪后
  打开一次，音频驱动直接发配置/提交数据，**不要关闭或重开这两张图**；
  驱动重载后若图已被启动，再发 `SET_CFG` 会被 DSP 以非零状态拒绝。
- **TDM / 功放**：SECONDARY TDM（LPAIF idx 1），8 slot × 32 bit，48 kHz，
  BCLK 12.288 MHz（PRM clock ID `0x202`），slot mask `0xff`，lane mask `2`
  （GPIO121 SCK / GPIO123 WS / GPIO124 DATA1），sync_src=1、
  data_out_enable=1、sync_mode=0。6 颗 AW88461 通过 I2C2/I2C6（TLMM
  GPIO40/41、56/57 位模拟 I2C）加载原厂 ACF profile 并启动；GPIO120 为
  共享复位；`AudAmpMask=63`。
- **音频数据路径**：Windows 共享模式端点格式 48 kHz / 16-bit / stereo，
  事件驱动 WaveRT，缓冲区 3840 B（2 × 1920 B 包）。驱动在
  `SetWritePacket` 中把 Windows 刚写完的 1920 B 包按 `PacketNumber`
  复制进 8 槽内核队列，DSP 线程把队列包写入 64 KiB 非缓存连续缓冲
  （8 × 1920 B），经 `DATA_CMD_WR_SH_MEM_EP_DATA_BUFFER_V2`
  （`src_port=0x10000000`、`dest_port=0x6001`、`flags=0xFF00`）送给
  ADSP。**关键修复**：不能用模拟线性位置从 `m_pDmaBuffer` 任意偏移取样，
  否则会把相邻包拼错产生“电流声”；必须按 `SetWritePacket` 的包边界取数。
- **mfc / TDM 配置**：MFC 输出 8ch / 32-bit，声道映射
  `FL FR LFE FC LS RS LB RB = [1,2,6,3,4,5,8,9]`，MFC 配置 blob 与
  Linux `TB522FU.m4` 的 `device40.mfc1_cfg` 一致；与 Linux
  `sc8280xp_be_hw_params_fixup` 对 TB522FU 的 8ch S32_LE 后端要求一致。
- **音量/静音**：功放硬件衰减固定在 `profile_volume + 256`（约 −24 dB，
  对齐 Linux DTS `awinic,maximum-volume = <767>` = 1023−767，安全余量）。
  Windows 通过端点拓扑的 volume/mute 节点下发控制（`CSimpleAudioHW` 保存
  状态）；**0.7.2.0 对应的音频驱动为 1.1.0.6：`CMiniportTopologySimpleAudioSample::PropertyHandlerGeneric`
  在收到扬声器 SET 音量/静音后调用 `MojitoDspSetSpeakerVolume/Mute`，
  `MojitoDspSubmit` 在提交到共享内存前对 16-bit PCM 做软件缩放或清零**
  （-96..0 dB、0.5 dB 步进查表 Q15，`AudVolRaw/AudVolSteps/AudGainQ15/AudMute`
  调试值可读；`kshelper.cpp` 的 `ALL_CHANNELS_ID` 循环上界修正为
  `MaxChannels`，并区分扬声器/麦克风拓扑只对扬声器缩放）。实测 50% 音量
  = `AudVolRaw=4294279168`（-10.5 dB）、`AudVolSteps=21`、`AudGainQ15=9783`。

### 2.2 `mojito_batt.sys` 0.7.2.0 音频桥

在原有 ADSP `PMIC_RTR_ADSP_APPS` 通道旁，同一 GLINK 线程打开第二个逻辑
通道 `adsp_apps`（ALCID=2），20 个 512 B intent，向 AudioReach 发
`APM_CMD_GET_SPF_STATE` 并在通道就绪后打开 `kGraph0`（0x4001）与
`kGraph40`（0x4010）。对内核音频驱动暴露 `\Device\MojitoAdsp`：

| IOCTL | 码 | 行为 |
|---|---|---|
| SEND | `0x83002000` | 用户缓冲区即 GPR 包；在 `GprLock` 下选空闲远端 intent 发送 |
| RECV（旧接口） | `0x83002004` | 输入前 4 字节为超时，保留兼容 |
| FLUSH | `0x83002008` | 清空 16×512 B 接收环 |
| RECV_NB | `0x8300200c` | 非阻塞取一包；空/超时返回负 `STATUS_IO_TIMEOUT` |
| RECV_WAIT | `0x83002010` | 固定等待 20 ms 取一包 |

`OnGpr` 把所有收到的 GPR 包副本入环（`GprLock` 保护、`GprRxEvt` 唤醒）；
跳过 `0x05001004`（写完成）的调试日志以免每条完成包都写注册表。

**0.7.2.0 开机重放修复**：`PollGprReg` 的注册表调试桥（供 `apm.py`/`gprcmd.ps1`
发测试包）此前在每次开机时 `RegSeqLast=0`，会把上次遗留的 `GprTxData`
（例如 408 B 的 `kGraph40`）自动重放一次；若它先于 `mojito_batt` 自己的
`kGraph0` 发出，会打开图 `0x4010` 并使随后 `kGraph40` 返回 status 24
（`AR_EDUPLICATE`，duplicate subgraph/connection），播放初始化失败并
影响 `audiodg`。0.7.2.0 在 `Worker` 打开注册表键后把 `RegSeqLast`/`RegTxDone`
初始化为 `GprTxSeq` 现值、`PcmLoadedSeq` 初始化为 `PcmLoadSeq` 现值，
只响应之后新的 host 写入。重启后验证 `Graph0Status=0`、`Graph40Status=0`、
`GraphRsp=2`。

### 2.3 WCD9390 麦克风采集（A5）

- **硬件链路**：WCD9390（SoundWire 从设备 dev 1，挂在 SWR2 主控
  `0x07630000`）→ LPASS TX macro `0x06AE0000` / VA macro `0x07660000`
  → AudioReach 采集图。
- **电源/时钟**：RPMh `apps_rsc`（`0x16520000`，TCS base `0xd00`，stride
  672）写 S3G `0x40500` 1904 mV、L15B `0x40b00` 1800 mV、BOB1 `0x40000`
  3032 mV（S3G 是 L15B 输入，必须先开）；Q6PRM（GPR 端口 2 / iid 2）投票
  `LPASS_HW_MACRO` = 1、`LPASS_HW_DCODEC` = 2（param `0x08001032`），请求
  `TX_CORE_MCLK` `0x30c` 与 `VA_CORE_MCLK` `0x307` 19.2 MHz、attr=1、
  root=0（param `0x0800102C`）。
- **引脚/宏单元**：LPASS TLMM `0x07760000` pin0=`0x804`、pin1/2/14=`0x806`
  （function 1 = `swr_tx_clk`/`swr_tx_data`，slew 位）；VA macro
  `0=1, 4=3→1, 0x80=2, 8=3→1, 0xD0/0xD4/0xD8=0xCC`；TX macro
  `0x8=2→3→1` 复位后写入 8 个 decimator 的路径配置，含
  `0x00D0=0, 0x00D4=0`（`SWR_AMIC0/1_CTL`，Linux `lpass-tx-macro.c`
  要求）与 `0x042C=0x0A` 等。
- **SWR2 主控**：`0x008=1` 软复位（150 µs），`0x101c/0x105c=0x0f`（两
  bank frame ctrl），`0x500=1` 自动枚举，`0x1048` no-pings 0x1f，
  `0x18=1`，`0x5060=1` 启动帧发生器并等待 `0x5064 & 1`；`0x314=0x80000007`、
  `0x04=1,2 / 0x5008=0xffffffff / 0x5004=0x1ffff / 0x04=3 / 0x5060=1`；
  主控 port2 配置 `0x1224=0x0f000001, 0x1228=2, 0x1264=1, 0x1268=2`。
- **WCD9390 初始化**：主 TLMM GPIO101 低有效复位（拉低 50 µs → 释放）；
  轮询 SWR2 `0x1090` 的 slave status 等待 dev1 上线；通过 SWR 命令 FIFO
  写 40 个 probe 寄存器 + 37 个 capture 寄存器（`0x5020` 写；读用
  `0x5024` 且不能 `WrSync` 轮询该地址——它读后自减；读状态在 `0x5050`、
  数据在 `0x5040`，cmd id = `(data>>8)&0xf`）。写表包含 Linux regmap
  默认值 `0x3029=0x55, 0x3136=0x00, 0x346d=0x0e`；等待点：`0x3001=0xc0`
  预充 10 ms、micbias 使能（`0x3025=0x64`）后 2 ms、采集表结束 2 ms、
  attach 后 5 ms。从设备 DP1 配置 `0x120=0x0f, 0x122=1, 0x128=2,
  0x130=0, 0x132=1, 0x138=2`。
- **AudioReach 采集图/模块**：
  - 设备子图 `0x4009`：`CODEC_DMA_TX1 0x6090`（module
    `0x07001024`，lpaif_type=1、intf_idx=4、data_format=1、48 kHz/16-bit/
    stereo）→ `LOG 0x6091`（`0x0700101a`，code 0x19ab）；
  - 流子图 `0x4003`：`LOG 0x6020`（code 0x19af）→ `MFC 0x6021`
    （`0x07001015`）→ `PCM_CNV 0x6022`（`0x07001003`）→ `PCM_ENC 0x6023`
    （`0x07001004`）→ `RD_SH 0x6024`（`0x07001001`）；
  - 交叉连接 `0x6091 端口1 → 0x6020 端口2`；图栈 8192、pos 4、dom 2、
    cap `0x0b001001`。
  - `SET_CFG` 顺序：BE `codec_dma_cfg`（EP 格式 `0x08001017`、frame size
    `0x08001018`、codec DMA intf `0x08001063`、power mode `0x08001176`）、
    BE log enable `0x08001026`/config `0x08001031`、FE 同样、FE MFC fmt
    `0x08001024`、FE PCM fmt `0x08001008`（cnv/enc，interleave 1）。
  - 准备/启动/停止/关闭图 `0x01001001/2/3/4`，响应为
    `GPR_BASIC_RSP_RESULT 0x02001005`（orig 在 rsp+24、status 在 rsp+28）。
- **共享内存与 PCM 读取**：在 `OpenDev/OpenStream` + 8 个配置之后发送
  `APM_CMD_SHARED_MEM_MAP_REGIONS 0x0100100C`（pool 3、1 region、flag 0、
  物理地址低/高（高=1 为 LPASS stream tag/SID）、size 65536；响应
  `0x02001001` 的 handle 在 rsp+24）；关闭时在 Stop 后、Close 前发
  `APM_CMD_SHARED_MEM_UNMAP_REGIONS 0x0100100D`（handle 在 +24，**必须把
  APM cmd header 的 payload_size=4 放在 +36**，与 Linux q6apm 布局一致；
  否则会失败并影响后续 APM 状态）。64 KiB 非缓存连续缓冲（<4 GiB），
  8 个 1920 字节周期槽，槽步长 8192 字节（8×8 KiB）；读取命令
  `DATA_CMD_RD_SH_MEM_EP_DATA_BUFFER_V2 0x0400100B`（src_port
  `0x10000000`、dst_port `0x6024`、token=slot、buf_addr_lsw=phys+slot×8192、
  msw=1、map handle、size=1920），响应 `0x05001005`（token +16、status
  +24、size +40 等）。每收到一个完成响应立即重发该槽读取；响应 size 可能
  是 0x240/0x780 等短包，按实际字节入 64 KiB 环形缓冲，供 WaveRT 捕获
  线程读取（`MojitoDspCaptureRead`，欠载补零）。
- **采集端点**：INF 增加 `WaveMicArray1` / `TopologyMicArray1` 接口
  （`KSCATEGORY_CAPTURE` 等），`KSNODETYPE_MICROPHONE_ARRAY`
  `{DFF21BE5-F70F-11D0-B917-00A0C9223196}`、FormFactor=4、事件驱动 1；
  采集格式表改为 16-bit 48 kHz stereo（`nAvgBytesPerSec=192000`,
  `nBlockAlign=4`），Windows 引擎 mix format 为 32-bit float stereo。
  端点友好名当前仍带父设备名（`Microphone Array (Mojito TB522FU Speakers
  (AW88461))`），属 INF 显示名细节。
- **初始化稳定性与自动重试**：实机发现硬件初始化偶尔把模拟/采集路径留在
  “全 0 或全 0xFFFF” 静音状态（寄存器快照与正常态一致，SWR/WCD 写入无
  错误；单独 `CapHwInit` 重跑可随机恢复）。驱动在 `MojitoDspCaptureOpen`
  中启动采集线程后先做活性检查：扫描前几个 chunk，若 16-bit 样本出现
  `|s| > 6` 则判定有效；若只看到 0/±1（最多等约 200 ms/3 个 chunk），
  关闭图、unmap、重新 `CapHwInit` 后重试，最多 12 次；失败次数写入
  `AudCapRetry`/`AudCapAttempts`。该机制在多次驱动重载/多次打开中实现
  100% 有效采集（个别轮次需要 2–4 次尝试）。
- **驱动 GPR 路由/关闭**：单接收线程把 GPR 包按 opcode 分流到 `gCtrlQ`、
  `gWrDoneQ`（0x05001004）、`gRdDoneQ`（0x05001005）三个 32 槽队列；
  `MojitoDspShutdown()` 在 `DriverUnload` 中停止采集/接收线程并关闭句柄，
  避免 PnP 重载后悬挂。播放/采集共享 `gCmdMutex` 与 SMMU 注册。

### 2.4 扬声器 & 麦克风启动/验证要点

- `MojitoDspReady`（首个渲染流创建时）同步执行一次：打开
  `\Device\MojitoAdsp`、清空接收环、分配 64 KiB 非缓存连续内存、注册
  SMMU 音频 SID `0x1001/mask 0x80`、`0x1041/mask 0x20`、映射 TLMM、
  复位 GPIO120、I2C 写 6 颗 AW88461 ACF、配置 TDM 引脚、发 PRM 时钟、
  映射共享内存、10 个 SET_CFG、Prepare/Start 两图、启动 6 颗功放
  （`AudAmpMask=63`）、恢复 I2C/TLMM（保留 TDM 引脚路由）。
- 播放 DSP 线程每 1 ms 收完成包（`0x05001004`，按 `buf_addr_lsw` 匹配
  8 个槽），空闲 100 ms 等待；`SetState` 用 `KeSetEvent` 唤醒。
- 复现/排错时注意：**不要在音频流活跃时反复 Disable/Enable PnP 设备或
  在线替换 DriverStore 文件**；正常安装/更新后重启 Windows。一次 Windows
  启动内 `mojito_batt` 只打开一次播放图，若测试中手动关闭了图 0x4001/
  0x4010 或音频驱动重载后 DSP 图已启动，重新初始化播放需重启。

## 3. 依赖的自备文件（不随仓库分发）

### 3.1 AW88461 ACF 固件

`aw882xx_acf.bin` 是厂商 ACF 二进制，来自使用者自己设备/固件的
`/firmware/aw882xx_acf.bin`（4,112 B；作者机 sha256
`6cfebc681b481343c7b7505b1e956e7a3e1f1fefde57c8beec2e02ff4f3a5986`）。
`tools/gen_acf.py` 读取其中 6 个 HDR_REG profile（每段
`uint32 count=75` + 75×(uint16 reg, uint16 val)），另存到输出目录
`gen/acf_regs.h`。**仓库不包含该固件或其派生寄存器表。**

### 3.2 构建环境

- WDK 10.0.26100.0 ARM64（头文件 + `ntoskrnl.lib hal.lib portcls.lib ks.lib
  wdm.lib wdmsec.lib wdmguid.lib stdunk.lib libcntpr.lib
  bufferoverflowfastfailk.lib`）；
- AOSP clang-19 / lld-link（作者机使用 `clang-r530567`）；
- `osslsigncode`（或 `SignTool`）与本地测试证书/私钥（不入库）；
- Python 3（生成 `acf_regs.h`、`audio_cmd_blobs.h`、`a5_capture_pkts.h`）。

## 4. 构建与签名

```bash
# 在 release/TB522FU-UEFI 下（YARP_ROOT 指向你的工作区根）
ACF_BIN=/path/to/aw882xx_acf.bin \
  CERT=/path/to/mjt.crt KEY=/path/to/mjt.key \
  OSSLSIGNCODE=/path/to/osslsigncode \
  bash repro/woa/audio/src/build.sh /path/to/YARP /tmp/audio_out
# 输出：/tmp/audio_out/mojito_audio.sys（已签名）、mojito_audio.inf、
#       gen/acf_regs.h、gen/audio_cmd_blobs.h、gen/a5_capture_pkts.h、
#       build/*.obj
# 若提供 UNSIGNED_CAT=/tmp/audio_unsigned.cat，还会生成 mojito_audio.cat
```

Windows 上生成可被 `pnputil` 接受的 catalog：

```powershell
# staging 目录只放 mojito_audio.sys / mojito_audio.inf / mojito_audio.cat 前两个
New-FileCatalog -Path C:\Windows\Temp\mjt_audio `
  -CatalogFilePath C:\Windows\Temp\mjt_audio_unsigned.cat -CatalogVersion 2.0
# 取回 unsigned.cat 到主机后用本地证书重签：
UNSIGNED_CAT=/tmp/mjt_audio_unsigned.cat \
  OSSLSIGNCODE=/path/to/osslsigncode CERT=... KEY=... ACF_BIN=... \
  bash repro/woa/audio/src/build.sh /path/to/YARP /tmp/audio_out
# 上传 mojito_audio.cat 到 staging 目录
```

**作者机产物指纹（Windows 11 26200 ARM64，2026-12-22，扬声器+麦克风 `mojito_audio` 1.1.0.6 + `mojito_batt` 0.7.2.0）**：

| 产物 | 大小 | sha256 |
|---|---:|---|
| `mojito_audio.inf`（DriverVer `12/22/2026,1.1.0.6`） | 5,235 B | `d9f9dabdfc712b9d6a7fa5b14d01f039c68faaf182b65e084db08616f3e12ffa` |
| `mojito_audio.sys`（已签名；本机经 DriverStore `mojito_audio.inf_arm64_9be0be534183dc6a` 替换加载） | 110,032 B | `7126120b977fb5c4bfa8fd1317d86324d64cbc0a2c439c05eede01db7225090e` |
| `mojito_audio.cat`（签名） | 2,173 B | `0c6927d6ac0e7b84fad04cab0e472888a2088abc8a270600185f6596c47fd05d` |
| `mojito_batt.sys`（0.7.2.0，已签名） | 37,328 B | `63b723cad3b8200d3b191ef15b4cd492f21b1037f9347509f3997f18acd68e86` |
| `mojito_batt.inf`（0.7.2.0） | 866 B | `9e6a6a46a7c0de0a07092a26f692e5dae8f26b11abf40463aee4f6bd09976bfe` |
| `mojito_batt.c` | — | `84c3d1d7eb93fcd6497222056ae74a99fbcbe66741a525ddb68a14d8de6e9967` |
| `graph_pkts.h` | 5,431 B | `df250a8a4035546b0dac63887858618b081dd6718608557e7f3d218fcea0d834` |
| `mojito_dsp.cpp` | — | `70e7ce39b3a5fb1171f9611ed86ca3fcb001164ae4cfacb1c2c78e5452987847` |
| `basetopo.cpp` | — | `ed9aa13c9fc7ee29036dc0a5fd4dcc134b48e0145697198bfb5ccdcfcd879ea1` |
| `kshelper.cpp` | — | `d23f7c4203497d7e66a080b4249260ab5d5ea28cc7955c2ef81a08119d80654a` |
| `minwavertstream.cpp` | — | `6afb667cf1fba4f9327883c99b60585141efd227bedccddde7a48b003caf6270` |
| `adapter.cpp` | — | `5155edab96f8012bd94354a106cf886dd4ba30dc5856d389f6f095082a04c85a` |
| `mojito_dsp.h` | — | `32c3840997f82f4f2df44f2ab9020db4b2abc4a3d5f61ee0c1606fe2b4b43066` |

历史指纹（2026-12-21，`mojito_audio` 1.1.0.5 + `mojito_batt` 0.7.1.0）：
audio inf `47aa8dfb…` / sys 107,984 B `19cd5d14…` / cat `079d5ee1…`；
battery sys 37,400 B `d423fbc2…` / inf `73520110…` / c `afcdc75e…`。

说明：PE 头的 `TimeDateStamp` 与 Authenticode 签名时间随构建时刻变化，
因此重新链接/签名后的 `.sys` 文件级 sha256 会与上表不同；代码节
（`.text`/`.rdata`/`.pdata`/`INIT`/`PAGE`）应与安装版一致（可先用
`llvm-objdump -h` 或比较节哈希验证）。`build.sh` 生成
`audio_cmd_blobs.h`/`a5_capture_pkts.h` 与验证构建逐字节一致；
`gen_graph.py` 生成的 `graph_pkts.h` 与
`repro/woa/battery/src/graph_pkts.h` 逐字节一致。

## 5. 安装与验证

```powershell
# 测试签名 + 安装本地测试证书后
pnputil /add-driver C:\Windows\Temp\mjt_audio\mojito_audio.inf /install
# 或 devcon install C:\Windows\Temp\mjt_audio\mojito_audio.inf ROOT\MojitoAudio
# 更新已安装设备时务必提升 INF DriverVer；安装/更新后重启 Windows，
# 让 mojito_batt 重新与 ADSP 握手并加载干净的音频端点。
```

验证：

- `Get-PnpDevice -PresentOnly | ? FriendlyName -like '*Mojito*Speakers*'`：
  `ROOT\MEDIA\0000` OK、服务 `mojito_audio`，端点
  `Speakers (Mojito TB522FU Speakers (AW88461))` 为当前默认输出；
- 播放 48 kHz/16-bit/stereo WAV（例如 440 Hz、2 s）应清晰无电流声；
  音量键/滑块可调音量；开发期用 8 s 测试音确认
  `806 writes / 808 completions / 0 errors / 0 queue drops`，首包数据与 WAV
  波形一致；

> 交叉编译 `miccap.exe`（与驱动同一 WDK/SDK；路径按实际目录替换）：
>
> ```bash
> P=/path/to/sdk/pkg; B=/path/to/clang/bin
> $B/clang++ --target=aarch64-pc-windows-msvc -fms-extensions \
>   -fms-compatibility -nostdinc -O2 -c -ffreestanding -fno-stack-protector \
>   -mstrict-align -D_ARM64_=1 -DARM64=1 -D_WIN64=1 \
>   -DNTDDI_VERSION=0x0A000010 -D_WIN32_WINNT=0x0A00 \
>   -isystem "$P/wdk/c/Include/10.0.26100.0/km/crt" \
>   -isystem "$P/sdkbase/c/Include/10.0.26100.0/um" \
>   -isystem "$P/sdkbase/c/Include/10.0.26100.0/shared" \
>   -isystem "$P/sdkbase/c/Include/10.0.26100.0/ucrt" \
>   -o /tmp/miccap.obj repro/woa/audio/tools/miccap.cpp
> $B/lld-link /subsystem:console /machine:arm64 /entry:mainCRTStartup \
>   /nodefaultlib /out:/tmp/miccap.exe \
>   /libpath:"$P/sdk/c/um/arm64" /libpath:"$P/sdk/c/ucrt/arm64" \
>   /tmp/miccap.obj kernel32.Lib Ole32.Lib ucrt.lib ntstc_libcmt.lib
> ```
- **麦克风**：
  - `tools/miccap.cpp` 在主机交叉编译为 `miccap.exe`（clang++/lld-link，
    `kernel32.Lib Ole32.Lib ucrt.lib ntstc_libcmt.lib`）后复制到设备运行；
    独立 WASAPI 共享捕获测试，端点枚举应为 1 个采集设备，mix format
    2ch/48k/32-bit float，3.5 s 约 350 个 10 ms 包、16-bit 样本大量非零
    （作者机 `nz≈3.3e5 / 3.36e5`、`avgAbs≈50–400`、`peak≈1e3–9e3`），
    `AudCapRx≈0x160`、`AudCapUnder≈7–8`（启动期）、`AudCapRetry/Attempts`
    显示初始化尝试次数（正常 1–4）；
  - WinRT `MediaCapture` 纯音频录制（`StreamingCaptureMode.Audio` +
    `MediaEncodingProfile.CreateM4a(Auto)`）生成 3.05 s / 78 KB 左右、
    48 kHz stereo AAC，`ffmpeg volumedetect` 非静音（作者机 mean≈−43 dB、
    max≈−22 dB）；
  - 扬声器播放 440 Hz 同时运行 `miccap`：0.5–2.0 s 内 440 Hz 幅度约
    `5e-3`（1.1.0.5）；1.1.0.6 在 50% 端点音量下约 `2.05e-3`，静音时降到
    约 `4.6e-5`，确认采集的是真实声学信号、播放/采集可并行且静音生效；
- 音量/静音回归：播放 440 Hz 时分别以 `IAudioEndpointVolume` 设 50% /
    `mute=1` 并用 `miccap` 回采；同时检查注册表
    `mojito_audio\AudVolRaw / AudVolSteps / AudGainQ15 / AudMute`；
- 不播放时不应有持续音/明显噪声；服务依赖 `mojito_batt`（0.7.2.0+）。

排错：
- 如果换用旧的 `mojito_batt`（无 `adsp_apps` GPR 桥），
  `MojitoDspReady` 会在图配置阶段超时，端点设备存在但无声；先安装 0.7.2.0+。
- 若重启后播放无声且 `mojito_batt\Parameters` 中 `Graph40Status=24`
  （`AR_EDUPLICATE`），检查是否残留 `GprTxSeq/GprTxData` 被开机重放
  （见 2.2 节）；0.7.2.0 已从驱动层禁止重放旧值，必要时移除这两个注册表值
  后重启，并确认 `Graph0Status=0`、`Graph40Status=0`。
- 如果装的是旧驱动包导致设备仍加载旧 `.sys`，检查
  `DEVPKEY_Device_DriverVersion` 和 `sc qc mojito_audio` 的
  `DriverStore` 目录；同一 DriverVer 重新 `devcon install` 不会替换已绑定
  驱动，需提升版本号后用 `pnputil /add-driver ... /install` 或重启。
- 采集偶发静音（全 0/0xFF）：工作驱动已内置活性检查与最多 12 次
  `CapHwInit`+图重开重试；若仍失败，检查 `mojito_audio\AudCapErr/
  AudCapRetry/AudCapAttempts/AudCapF0/AudCapFSz`。播放初始化失败时检查
  `AudStage/AudErr/AudRdStatus`，并确认未关闭/破坏 DSP 图 0x4001/0x4010
  （它们由 `mojito_batt` 打开一次）；测试时避免在流活动期重载驱动。

## 6. 已知限制 / 后续

- **Windows Camera 视频录制仍失败**（不是麦克风问题）：`MediaCapture`
  `StartRecordToStorageFileAsync`/`StopRecordAsync` 在 H264/HEVC 下报
  `0xC00D6D76 MF_E_UNSUPPORTED_D3D_TYPE` 或 `0x80070032`，产出 0 字节
  mp4；纯音频 AAC 采集正常，合成 H264 `SinkWriter` 正常。详见
  [`../camera-win/README.md`](../camera-win/README.md)。
- 麦克风采集端点名为 `Microphone Array (Mojito TB522FU Speakers
  (AW88461))`（使用设备显示名，`DeviceNameMic` 尚未改变端点侧名称）；
  采集端点 UI/APO 未定制，Windows 引擎做 16-bit→float 转换。
- 硬件初始化偶发静音由驱动内部重试规避，未定位到单一寄存器/时序根因
  （正常/失败态 WCD9390/TX macro/SWR2 寄存器快照一致，重跑 `CapHwInit`
  可随机恢复；`0x3001` 预充、micbias、attach 等已按 Linux 硬件要求加延时）。
- 首次流初始化同步执行 `MojitoDspReady`（约 1 s），后续流复用 `gReady`；
  麦克风首次打开含活性检查/重试，约几十 ms 到数百 ms。
- 功放硬件增益固定在 −24 dB 安全余量，未做硬件音量控制；端点音量/静音
  由驱动在 16-bit PCM 上软件缩放（不是 Windows 引擎缩放，也不是功放硬件
  音量）；不同格式/采样率的 PCM 若未来改变需同步调整缩放假设；
- 驱动中的 `Aud*`/`AudCap*` 调试写注册表代码属于开发期残留（仅写
  `mojito_audio\...`，失败时静默），不影响播放/采集；
- 该设备从 Windows 重启后会停在 UEFI SimpleInit 菜单，需要手动选择
  Windows；这是本机启动链行为，与音频驱动无关。

## 7. 来源与许可

- 驱动框架改编自 Microsoft `Windows-driver-samples/audio/simpleaudiosample`
  （MIT，见 `LICENSE-MS-SAMPLE.txt`）；`Source/` 中保留 Microsoft 版权头，
  本地修改（`mojito_dsp.*`、`minwavertstream.*`、`adapter.cpp`、INF、
  `build.sh` 等）按本仓库 GPL-2.0 分发；不重新许可 Microsoft 样本代码。
- AudioReach 包格式、拓扑/MFC/TDM 参数与 AW88461 序列参考 Linux 主线
  y900-linux（GPL-2.0）与 `tb522fu-debian` 的 BSD-3-Clause 拓扑模板；原厂 ACF 二进制不包含在仓库中。
- WCD9390 采集侧寄存器序列/延时参考 Linux `sound/soc/codecs/
  lpass-tx-macro.c`、`wcd939x.c`、`wcd939x-sdw.c`、`wcd939x.h` 与
  `sound/soc/qcom/qdsp6/q6apm*.c`/`audioreach.h`（GPL-2.0）；采集图包由
  `tools/gen_a5_capture.py` 生成，原厂固件/寄存器表不包含在仓库中。
