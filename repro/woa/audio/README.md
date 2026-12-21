# Windows 音频（`mojito_audio.sys` WaveRT 扬声器端点）

**状态：2026-12-21 实机验证（acpi219；Windows 11 ARM64）。**
Windows 默认输出端点 `Speakers (Mojito TB522FU Speakers (AW88461))`
通过 ADSP AudioReach 与 6 颗 AW88461 功放正常播放 PCM；音量键/滑块可调
音量，用户确认音量与最大音量可接受。当前只完成**扬声器播放**；WCD9390
麦克风采集与摄像头不在本里程碑内。

本驱动是 [Microsoft Simple Audio Sample](https://github.com/microsoft/Windows-driver-samples/tree/main/audio/simpleaudiosample)
（MIT，许可全文见 [`LICENSE-MS-SAMPLE.txt`](LICENSE-MS-SAMPLE.txt)，
原 README 见 [`README-MS-SAMPLE.md`](README-MS-SAMPLE.md)）的本地改编：
移除全部 WDF/KMDF 依赖（纯 WDM PortCls），接上 `mojito_batt.sys` 提供的
ADSP GPR 传输，驱动 AudioReach 拓扑、TDM、SMMU 与功放。

## 1. 文件

| 路径 | 说明 |
|---|---|
| `src/Source/` | 驱动源码（14 个 `.cpp` + 头文件）；`Main/mojito_audio.inf` 为设备 INF |
| `src/build.sh` | 主机构建/签名脚本（clang-19 + WDK 10.0.26100.0 ARM64 库） |
| `tools/gen_acf.py` | 从**使用者自己的**原厂 `aw882xx_acf.bin` 生成 `acf_regs.h`（不入库） |
| `tools/gen_cmds.py` | 生成 `audio_cmd_blobs.h`（PRM 时钟 + 10 个 SET_CFG + prepare/start，共 15 包） |
| `tools/gen_graph.py` | 生成 `graph_pkts.h`（`kGraph0` / `kGraph40`，供 `mojito_batt` 打开图） |
| `../battery/src/mojito_batt.c`、`.inf`、`graph_pkts.h` | 0.7.1.0：新增 `adsp_apps` GPR 通道、图打开与 `\Device\MojitoAdsp` 桥 |

`acf_regs.h` 与 `audio_cmd_blobs.h` 不随仓库保存，构建时在输出目录生成；
`repro/woa/battery/src/graph_pkts.h` 是生成结果（与 `tools/gen_graph.py`
输出逐字节一致），被 `mojito_batt.c` 直接 `#include`。

## 2. 硬件与软件链路

- **SoC / 声音后端**：SM8750P（mojito）。AudioReach 前端图 `0x4001`
  （`WR_SH 0x6001 → PCM_DEC 0x6002 → PCM_CNV 0x6003 → LOG 0x6004`），
  后端图 `0x4010`（`LOG 0x6100 → MFC 0x6101 → TDM_RX 0x6102`），两图
  通过 `0x6004 → 0x6100` 连接。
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
- **功放音量**：硬件衰减固定在 `profile_volume + 256`（约 −24 dB，对齐
  Linux DTS `awinic,maximum-volume = <767>` = 1023−767，安全余量）；
  Windows 自身的音频引擎在用户态完成音量/静音缩放，端点拓扑中的
  volume/mute 节点（`CSimpleAudioHW`）只保存状态。

### 2.1 `mojito_batt.sys` 0.7.1.0 音频桥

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

### 2.2 驱动启动流程（`MojitoDspReady`）

`Init`（首个渲染流创建时）同步执行一次，之后 `gReady` 缓存成功状态：

1. 打开 `\Device\MojitoAdsp`，清空接收环；
2. 在 `0x80000000..0xFFFFFFFF` 分配 64 KiB 连续内存（`MmNonCached`），
   通过 `\Device\QcomSmmu` IOCTL `0x22A600` 注册音频 SID
   `0x1001/mask 0x80`、`0x1041/mask 0x20`；
3. 映射 TLMM `0x0F100000`（0x102000），复位脉冲 GPIO120，位模拟 I2C
   给 6 颗 AW88461 写 ACF profile，配置 GPIO121/123/124 为 `i2s1_*`；
4. 发 PRM 时钟请求（`0x0100100F`，clock `0x202`=12288000 Hz）；
5. `APM_CMD_SHARED_MEM_MAP_REGIONS`（`0x0100100C`，lo=物理地址，
   msw=1 即 LPASS stream tag/SID，size=65536）取 map handle；
6. 依次发 10 个 `SET_CFG`：FE/BE LOG 使能与配置、PCM_DEC/CNV 输出格式、
   WR_SH 媒体格式、MFC 输出格式与系数 blob、TDM 配置；
7. Prepare/Start 两个图，等待 20 ms 后启动 6 颗功放（PLL/boost/fault
   检查、TXEN、从 1023 淡入到目标衰减）；
8. 清理阶段恢复 I2C 总线引脚与 TLMM 映射（成功时保留 TDM 引脚路由），
   失败时同时恢复 TDM 引脚原始 CTL 并返回错误。

DSP 线程每 1 ms 收完成包（`0x05001004`，按 `buf_addr_lsw` 匹配 8 个槽），
空闲时 100 ms 等待；`SetState` 通过 `KeSetEvent` 唤醒。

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
- Python 3（生成 `acf_regs.h`、`audio_cmd_blobs.h`）。

## 4. 构建与签名

```bash
# 在 release/TB522FU-UEFI 下（YARP_ROOT 指向你的工作区根）
ACF_BIN=/path/to/aw882xx_acf.bin \
  CERT=/path/to/mjt.crt KEY=/path/to/mjt.key \
  OSSLSIGNCODE=/path/to/osslsigncode \
  bash repro/woa/audio/src/build.sh /path/to/YARP /tmp/audio_out
# 输出：/tmp/audio_out/mojito_audio.sys（已签名）、mojito_audio.inf、
#       gen/acf_regs.h、gen/audio_cmd_blobs.h、build/*.obj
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

**作者机产物指纹（Windows 11 26200 ARM64，2026-12-21）**：

| 产物 | 大小 | sha256 |
|---|---:|---|
| `mojito_audio.inf`（DriverVer `12/21/2026,1.0.2.0`） | 3,887 B | `3030596acc7ae7a51f4abacaf364940c1c5ddc19b020e59ae98dd86adb59bfb4` |
| `mojito_audio.sys`（已签名；DriverStore `mojito_audio.inf_arm64_87d64b4c81eac49c`，发布名 `oem39.inf`） | 89,624 B | `5d46c4e3550a0b8baec0b066319978b813c7d8a6ec7f2f7019b33a8eaf629188` |
| `mojito_audio.cat`（签名） | 2,173 B | `d1a60404e9cb24c09e78b4d8a3aeb66418757ece7c6a7b6acdf6634fcb88134f` |
| `mojito_batt.sys`（0.7.1.0，已签名） | 37,400 B | `d423fbc244e4168279aa9449ec375c25f0e2cc91965da936461f4b02fb629d64` |
| `mojito_batt.inf`（0.7.1.0） | 866 B | `7352011082a359f002d57c68fb9cf9fbec074a3356f2c97a7f68c8de802effc2` |
| `mojito_batt.c` | — | `afcdc75e9ef11d5b904be6a724653d924311fcc0b47ebc30462dfda2a4b875e9` |
| `graph_pkts.h` | 5,431 B | `df250a8a4035546b0dac63887858618b081dd6718608557e7f3d218fcea0d834` |
| `mojito_dsp.cpp` | — | `dde79e4785495cf625ed37db0d578c1568fe0b1d69c6abdf800de6307a2aaa88` |
| `minwavertstream.cpp` | — | `7b9737b8d498aa096ca1abb7cebaa970298264c1deb4485fabce72792c2e3673` |
| `adapter.cpp` | — | `f5a362bce28a355668ed39208c57bb481c07e46e31e434043b3865d362b52c8e` |

说明：PE 头的 `TimeDateStamp` 与 Authenticode 签名时间随构建时刻变化，
因此重新链接/签名后的 `.sys` 文件级 sha256 会与上表不同；代码节
（`.text`/`.rdata`/`.pdata`/`INIT`/`PAGE`）应与安装版一致（可先用
`llvm-objdump -h` 或比较节哈希验证）。`build.sh` 生成
`audio_cmd_blobs.h` 与私有构建逐字节一致；`gen_graph.py` 生成的
`graph_pkts.h` 与 `repro/woa/battery/src/graph_pkts.h` 逐字节一致。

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
- 不播放时不应有持续音/明显噪声；服务依赖 `mojito_batt`（0.7.1.0+）。

排错：如果换用旧的 `mojito_batt`（无 `adsp_apps` GPR 桥），
`MojitoDspReady` 会在图配置阶段超时，端点设备存在但无声；先安装 0.7.1.0。
如果装的是旧驱动包导致设备仍加载旧 `.sys`，检查
`DEVPKEY_Device_DriverVersion` 和 `sc qc mojito_audio` 的
`DriverStore` 目录；同一 DriverVer 重新 `devcon install` 不会替换已绑定
驱动，需提升版本号后用 `pnputil /add-driver ... /install` 或重启。

## 6. 已知限制 / 后续

- 仅扬声器播放（未做 WCD9390 麦克风采集）；
- 首次流初始化同步执行 `MojitoDspReady`（约 1 s），后续流复用 `gReady`；
- 功放硬件增益固定在 −24 dB 安全余量，未做硬件音量控制；
- 端点拓扑的 volume/mute 节点只存状态，PCM 缩放由 Windows 引擎完成；
- 驱动中的 `AudStage`/`AudErr` 调试写注册表代码属于开发期残留（仅写
  `mojito_audio\Parameters`，失败时静默），不影响播放；
- 该设备从 Windows 重启后会停在 UEFI SimpleInit 菜单，需要手动选择
  Windows；这是本机启动链行为，与音频驱动无关。

## 7. 来源与许可

- 驱动框架改编自 Microsoft `Windows-driver-samples/audio/simpleaudiosample`
  （MIT，见 `LICENSE-MS-SAMPLE.txt`）；`Source/` 中保留 Microsoft 版权头，
  本地修改（`mojito_dsp.*`、`minwavertstream.*`、`adapter.cpp`、INF、
  `build.sh` 等）按本仓库 GPL-2.0 分发；不重新许可 Microsoft 样本代码。
- AudioReach 包格式、拓扑/MFC/TDM 参数与 AW88461 序列参考
  `sources/uefi_ref/y900-linux`（GPL-2.0）与 `tb522fu-debian` 的 BSD-3-Clause
  拓扑模板；原厂 ACF 二进制不包含在仓库中。
