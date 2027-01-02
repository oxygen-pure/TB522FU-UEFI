# Windows 相机（`mojito_cam.sys` 后摄 OV02B10 + `mojito_cam_front.sys` 前摄 SC820ACS → NV12 AVStream）

**状态：2026-12-21 后摄实机验证（Windows 11 ARM64；`ROOT\CAMERA\0000`）；
2026-12-23 前摄 `mojito_cam_front` 1.0.6.0 实机验证（`Root\MojitoCamFront`）。
2026-12-22 官方 26300 cleanroom 已安装后摄 1.0.0.3：`ROOT\CAMERA\0000` OK、
`mojito_cam` Running；2026-12-23 在 cleanroom 26300 上验证前后摄 Camera
应用预览/拍照/切换正常（前摄细节见第 9 节）。**
Windows Camera 应用可以实时预览 OV02B10（1600×1200）并拍照（保存到
`C:\Users\<user>\Pictures\Camera Roll\WIN_*.jpg`）。预览方向已修正，用户
确认方向正确。麦克风（WCD9390）已由 `mojito_audio` 1.1.0.6 打通（WASAPI /
WinRT AAC 录音与扬声器同时采集实测正常）。**2027-01-02 复测：v3 GPU
`qcom_gpu 27.1.2.8` 下视频录制已恢复**——MediaCapture 对后摄/前摄均能
生成有效 MP4：H264 纯视频、H264+AAC 音视频、HEVC 纯视频（CPU 内存偏好，
另有默认内存偏好 H264 样本），不再出现 0 字节或 `0xC00D6D76`/
`0x80070032`；详见第 7 节。

本目录只覆盖 Windows 线；Fedora/libcamera 的相机复现见
`repro/camera/`（Linux 侧），两者相互独立。

## 1. 文件

| 路径 | 说明 |
|---|---|
| `src/mojito_cam.c` | 后摄驱动源码（AVStream 相机驱动，OV02B10/CSIPHY5/CSID0/VFE0、NV12 转换、AE、180° 旋转） |
| `src/cam2_tables.h` | 后摄 DPHY5 与 OV02B10 寄存器初始化表（见第 8 节） |
| `src/mojito_cam.inf` | 后摄 INF（Class Camera，`Root\MojitoCam`，DriverVer 1.0.0.3） |
| `src/build.sh` | 后摄主机构建脚本（clang-19 + lld-link + WDK 10.0.26100.0 ARM64 库） |
| `src/mojito_cam_front.c` | 前摄驱动源码（SC820ACS/CSIPHY3/CSID0/VFE0、RGGB demosaic、AE/白平衡/LUT） |
| `src/cam_front_tables.h` | 前摄 DPHY3 与 SC820ACS mode2 寄存器表 |
| `src/cam_front_gamma.h` | 前摄显示 gamma 查找表 |
| `src/mojito_cam_front.inf` | 前摄 INF（Class Camera，`Root\MojitoCamFront`，DriverVer 1.0.6.0） |
| `src/build_front.sh` | 前摄主机构建脚本 |
| `tools/mftest.cpp` | 后摄 Media Foundation `IMFSourceReader` 取帧测试 |
| `tools/mftest_front.cpp` | 前摄取帧测试（NV12 1600×1200，保存第 1/8/20 帧） |
| `tools/mcarec_video_test.ps1` | 前后摄 WinRT `MediaCapture` 视频录制回归（默认 H264，可 `-Codec HEVC` / `-Memory Auto`） |

## 2. 硬件链路（SM8750P / mojito）

- **传感器**：OV02B10，CCI1 i2c0 地址 `0x3c`（7-bit），ID `0x02/0x03 = 0x002b`；
  复位 GPIO109（低有效），MCLK3 GPIO92（function 1，24 MHz），
  CCI1 SDA/SCL = GPIO117/118（GPIO bit-bang + 上拉）。
- **电源**：RPMh `apps_rsc`（`0x16520000`，TCS offset `0xd00`，stride 672）：
  `ldob10`（L10B，DOVDD 1800 mV）、`ldob7`（L7B，AVDD 2880 mV），
  输入 `smpg3`（S3G）必须先开；`ldof1` 880 mV、`ldog3` 1200 mV；`mmcx/mx/xo`
  的 level 通过 RPMh 读写。
- **CAMCC / GDSC**：`0x0ADE0000`；`cam_cc_titan_top_gdsc` GDSCR
  `+0x1134C`/CFG `+0x11350`，TFE0 GDSC `+0x11004`/`+0x11008`。必须先把
  titan_top GDSC 打开（否则 MCLK3 和整个 CAMSS 时钟树停住）。
- **时钟**：CAMCC PLL0/PLL3、RCG（`slow_ahb`、`fast_ahb`、`csid_src`、
  `cphy_rx_src`、`csi5phytimer_src`、`tfe0_src`、`camnoc_rt_axi_src`、
  `tfe1_src`、`tfe2_src`、`xo_src`）与分支（`cam_top_ahb`、`cam_top_fast_ahb`、
  `csid`、`csid_csiphy_rx`、`csiphy5`、`csi5phytimer`、`camnoc_rt_axi`、
  `tfe0_main`、`camnoc_rt_tfe0_main`、`tfe0_main_fast_ahb`、`cpas_vfe1`、
  `cpas_vfe2`、`qdss_debug_xo`）按 Linux `camcc-sun` 序列打开。
  GCC 侧 camera AHB/XO/HF AXI 分支与 BIST AHB 也需保持开启。
- **CSI 接收**：CSIPHY5 `0xADB3000`（DPHY 103 项表、1 条 data lane + clock lane、
  IRQ mask 0、RESET 0x2）；CSID0 `0xAD27000`（VC0/DT 0x2B、1 lane、
  RDI0 1600×1200 packed raw10、AUP/RUP 寄存器更新）；VFE0/TFE0 `0xAC86000`
  （WM 0x2400，FRAME_INCR 9375，3 槽环形缓冲 stride `0x280000`，8 MB 连续
  内存）。
- **SMMU**：通过 `\Device\QcomSmmu` IOCTL `0x22A600` 注册 CAMSS SID `0x1c00`
  （mask 0）。

## 3. 驱动结构

- AVStream 单输出针脚（`PINNAME_VIDEO_CAPTURE`，KSCATEGORY_VIDEO_CAPTURE /
  VIDEO / CAPTURE），媒体类型 **NV12 1600×1200**，2,880,000 B，30 fps
  （`MOJ_FRAME_TIME = 333667`），4 帧分配器。
- 采集线程每 5 ms 轮询 CSID BUF_DONE（`0xA4` bit16），清 `0xAC` bit16，
  把下一空闲槽物理地址写入 VFE `0x2404` 并触发 AUP/RUP。
- 原始帧在缓存区做 raw10 BGGR 解包、双线性 demosaic、LUT（R 1.60 / G 1.00 /
  B 1.35，黑电平 64）、BT.601 limited-range NV12 转换，并计算平均 Y 做自动
  曝光（exp 0x20..0x4BF，gain 0x10..0xF8，写 page1 0x0e/0x0f/0x22，latch 0xfe=2）。
- 暂存 NV12 帧加锁发布；pin process 回调把帧拷到 KS 流缓冲区，填充
  `KSSTREAM_HEADER` 时间戳/时长和 `KS_FRAME_INFO`。
- 诊断：驱动把 `Cam*` DWORD 写到
  `HKLM\SYSTEM\CurrentControlSet\Services\mojito_cam`（上电阶段、时钟、
  pin 状态、帧计数、AE 等），便于实机定位。

### 3.1 关键修复记录

1. **必须先 `Csid0Reset` 再 `Vfe0Start`**，并补齐 `cpas_vfe1`、
   `cpas_vfe2`、`qdss_debug_xo` 三个分支及其 RCG（`tfe1_src`、`tfe2_src`、
   `xo_src`）；否则 CSID 不产生 BUF_DONE，缓冲区全零。
2. **缓存一致性**：原始帧缓冲必须用 `MmCached` 分配并用
   `IoAllocateMdl` + `MmBuildMdlForNonPagedPool`，每次转换前
   `KeFlushIoBuffers(RawMdl, TRUE, TRUE)`。早期 `MmNonCached` 逐字节读导致
   377 ms/帧；修正后约 3–11 ms/帧。
3. **Windows Camera 应用黑屏/`PhotoCaptureStartFailed (0x887A0005)`**：
   根因是驱动只输出 **YUY2**。Camera 应用/FrameServer 的预览和拍照管线
   在 Adreno GPU 上走 D3D 转换时设备被移除。改为 **NV12** 后预览和拍照
   立即正常（FrameServer 日志 MediaType 变为 NV12 1600×1200，
   `BitRate=691200000`，`Stride=1600`）。当前不需要 preview pin、camera
   profile 或 DMFT（单个 capture pin 即可工作）。
4. **方向**：传感器相对设备安装旋转 **180°**。在 INF/设备接口
   `Device Parameters` 设置 `FSSensorOrientation=180` 会让 FrameServer
   出现“FSStream Start → Stop → 重新 Initialization”约 0.8 s 循环并黑屏；
   删除该键值后在驱动里用 `RotateNv12_180()` 对 NV12 平面原地旋转 180°
   （转换耗时仍约 7–11 ms），预览与保存照片方向均正确。

## 4. 构建

前置：能编译 ARM64 Windows 驱动的环境：
- WDK/SDK 10.0.26100.0（含 `wdk/c` 内核库与 `sdkbase/c` 头文件），
  环境变量 `SDK_PKG` 指向该包根目录（含 `wdk/` 与 `sdkbase/`）；
- `clang-19` 与 `lld-link`（`CLANG_BIN`，默认取
  `$YARP_ROOT/twrp/prebuilts/clang/host/linux-x86/clang-r530567/bin`）。

```bash
# 在 YARP 根目录；OUT 可为任意输出目录
bash repro/woa/camera-win/src/build.sh "$PWD" /tmp/mojito_cam_out
# 或自定义 SDK/工具链：
SDK_PKG=/path/to/sdk/pkg CLANG_BIN=/path/to/clang/bin \
  bash repro/woa/camera-win/src/build.sh "$PWD" /tmp/mojito_cam_out
```

产物：`/tmp/mojito_cam_out/mojito_cam_unsigned.sys` 与 `mojito_cam.inf`
（sha256 由脚本打印；PE 时间戳随构建时刻变化）。

## 5. 签名与安装（实机流程）

1. 在 Windows 设备上使用自己的代码签名证书：
   - `Import-PfxCertificate` 导入 `Cert:\LocalMachine\My`；
   - `Set-AuthenticodeSignature -HashAlgorithm SHA256` 给
     `mojito_cam.sys` 签名；
   - `New-FileCatalog -CatalogVersion 2.0` 生成未签名 `mojito_cam.cat` 后重命名为
     `mojito_cam.cat.unsigned`（或直接以该文件名输出），再在下一步签名。
2. 在 Linux 主机用同一证书的 PEM 私钥/证书重新签 catalog
   （脚本 `repro/woa/wcn/src/sign_windows_cat.py`）：
   ```bash
   python3 repro/woa/wcn/src/sign_windows_cat.py mojito_cam.cat.unsigned \
     mojito_cam.cat mjt.crt mjt.key
   ```
3. 把 `mojito_cam.sys`、`mojito_cam.inf`、`mojito_cam.cat` 放同一目录
   （如 `C:\Windows\Temp\mjtcam`），在设备上：
   ```powershell
   pnputil /add-driver C:\Windows\Temp\mjtcam\mojito_cam.inf /install
   ```
   若还没有设备节点，用 WDK ARM64 `devcon.exe` 创建：
   ```powershell
   devcon.exe install C:\Windows\Temp\mjtcam\mojito_cam.inf Root\MojitoCam
   ```
   更新已有驱动只需 `pnputil /add-driver ... /install`（实机从 1.0.0.1
   升级到 1.0.0.3 均成功，PnP 自动重启设备）。
4. 验证：`pnputil /enum-devices /instanceid ROOT\CAMERA\0000 /drivers`
   应显示 `Status: Started`、`Driver Version 1.0.0.3`，服务 `mojito_cam`
   Running。若 Camera 应用仍缓存旧流，关闭 WindowsCamera 或重启 FrameServer：

   ```powershell
   Stop-Process -Name WindowsCamera -Force -ErrorAction SilentlyContinue
   sc.exe stop FrameServer; sc.exe start FrameServer
   ```

## 6. 验证方法

### 6.1 Media Foundation 取帧（`tools/mftest.cpp`）

编译（clang++/lld-link，注意库文件名大小写）：

```bash
P=/path/to/sdk/pkg            # 同 SDK_PKG
YARP_ROOT=$PWD
CC=$YARP_ROOT/twrp/prebuilts/clang/host/linux-x86/clang-r530567/bin/clang++
LD=$YARP_ROOT/twrp/prebuilts/clang/host/linux-x86/clang-r530567/bin/lld-link
$CC --target=aarch64-pc-windows-msvc -fms-extensions -fms-compatibility \
  -nostdinc -O2 -c -ffreestanding -fno-stack-protector -mstrict-align \
  -D_ARM64_=1 -DARM64=1 -D_WIN64=1 -DNTDDI_VERSION=0x0A000010 -D_WIN32_WINNT=0x0A00 \
  -isystem "$P/wdk/c/Include/10.0.26100.0/km/crt" \
  -isystem "$P/sdkbase/c/Include/10.0.26100.0/um" \
  -isystem "$P/sdkbase/c/Include/10.0.26100.0/shared" \
  -isystem "$P/sdkbase/c/Include/10.0.26100.0/ucrt" \
  -o /tmp/mftest.obj repro/woa/camera-win/tools/mftest.cpp
$LD /subsystem:console /machine:arm64 /entry:mainCRTStartup /nodefaultlib \
  /out:/tmp/mftest.exe \
  /libpath:"$P/sdk/c/um/arm64" /libpath:"$P/sdk/c/ucrt/arm64" \
  /tmp/mftest.obj kernel32.Lib Mfplat.lib Mf.lib mfreadwrite.lib Ole32.Lib \
  mfuuid.lib Mfcore.lib ucrt.lib ntstc_libcmt.lib
```

在设备上运行 `mftest.exe`（写 `C:\Windows\Temp\cam\mftest.log`，保存第一帧
与第 30 帧 `mftest_frame*.yuy2`，实际内容为 NV12）：

- `SetCurrentMediaType hr=0x00000000`，`fmt=1600x1200`
- `buf len=2880000 max=2880000`
- 首次运行 40 帧约 1.17 s（39 个有效 sample），帧计数持续增长、drop=0。

### 6.2 Windows Camera 应用

1. 以交互用户会话打开 Camera（`microsoft.windows.camera:` 或
   `explorer shell:AppsFolder\Microsoft.WindowsCamera_8wekyb3d8bbwe!App`）。
2. 约 1 s 内出现实时预览；右侧拍照按钮可拍照，照片保存到
   `C:\Users\<user>\Pictures\Camera Roll\WIN_*.jpg`（1600×1200 JPEG）。
3. 相机驱动注册表状态应显示 `CamPinState=770`（RUN）、`CamFramesDone`
   持续增长、`CamFramesDropped=0`、`CamConvUs` 约 7000–11000。
4. 依赖：WindowsCamera 包 `Microsoft.WindowsCamera_2025.2505.2.0_arm64_`；
   ConsentStore webcam 必须为 Allow。

## 7. 已知限制

- **视频录制（2026-12-23 历史失败；2027-01-02 复测通过）**：麦克风 WCD9390 已由 `mojito_audio`
  1.1.0.6 提供采集端点，WinRT `MediaCapture` 纯音频 AAC 录音（3.05 s、
  48 kHz stereo、非静音）与扬声器+采集同时工作均已实测正常。2026-12-23
  pre-v3 环境下 Camera 应用视频模式与直接 WinRT `MediaCapture` 音视频/纯视频录制失败：
  H264/HEVC `StartRecordToStorageFileAsync`/`StopRecordAsync` 报
  `0xC00D6D76 MF_E_UNSUPPORTED_D3D_TYPE`（CPU memory preference）或
  `0x80070032`/`0x80004005`（默认 GPU 路径，HEVC 伴随
  `MFT_MESSAGE_COMMAND_FLUSH` 错误），产出 0 字节 mp4；Camera 应用点击
  “Take video”后计时器停在 00:00、界面仍可能弹麦克风隐私提示（实际
  ConsentStore 已 Allow 且采集端点存在）。单独用 `IMFSourceReader`
  （`mftest`）取 NV12 帧正常，合成 H264 `SinkWriter` 测试
  （`mfenc`，CPU 内存）也成功，说明问题在 MediaCapture/FrameServer 与
  Adreno D3D/硬件编码器类型协商，而非相机输出或麦克风。
  **2027-01-02 复测结果（`qcom_gpu 27.1.2.8`，`oem5.inf`，v3 Iris 修复后）**：
  MediaCapture 视频录制链路已通，测试脚本 `tools/mcarec_video_test.ps1`：
  - 后摄 `ROOT\CAMERA\0000`：H264 CPU 内存偏好 2.90 s / 167 帧 / 807,742 B；
    HEVC 2.96 s / 67 帧 / 7,051,041 B（1600×1200）。
  - 前摄 `ROOT\CAMERA\0001`：H264 CPU 内存偏好 2.97 s / 50 帧 / 1,063,716 B；
    HEVC 2.9 s / 3,675,981 B（1600×1200）。
  - 默认内存偏好（Auto）H264 纯视频 2.86 s / 50 帧 / 34,269 B；H264+AAC
    音视频 1.64 s / 48 kHz stereo / 74,731 B，均能正常 `StartRecord`/
    `StopRecord`，不再报 `0xC00D6D76`/`0x80070032` 或产出 0 字节。
  - 本次测试环境相机画面接近纯色/暗场（后摄黑、前摄紫），说明录制/编码
    管线正常但样片内容仍需在明亮场景下人工确认画面；驱动计数显示前后摄
    `CamFramesDone` 增长、`CamFramesDropped=0`、`CamConvUs≈4–9 ms`。
  - 2027-01-01 的 v3 GPU 26.12.31.6 修复了 Iris 视频硬解/编码共用初始化
    路径；本次复测确认该修复同时恢复录制。
- **图像调校**：仅使用固定 LUT（R 1.60 / B 1.35）和简单平均亮度 AE，未做
  CCM/AWB/降噪/伽马标定；画面偏软、高光处可能过曝。
- **单输出针脚**：目前只有 capture pin，没有单独 preview/image pin，也未
  提供 camera profile/DMFT；对 Windows Camera 应用已足够，第三方应用兼容
  性未系统测试。
- **调试日志**：驱动仍会把约 100 个 `Cam*` 诊断 DWORD 写入服务注册表键，
  发布前可裁剪。
- **平台相关**：硬件寄存器序列与表来自 SM8750P/mojito；其他平台不适用。

## 8. 第三方与许可

- `src/cam2_tables.h`：由 Linux 主线
  `drivers/phy/qualcomm/phy-qcom-mipi-csi2-sm8750.c` 与
  `drivers/media/i2c/ov02b10.c` 的寄存器表整理生成（**GPL-2.0**），保留
  文件头注释。驱动中的 CSIPHY/CSID/VFE/CAMCC 序列同样参考了上述 Linux
  驱动与 `camcc-sun` 的寄存器操作顺序。
- `src/cam_front_tables.h`：前摄 DPHY3 表参考 Linux
  `phy-qcom-mipi-csi2-sm8750.c`（**GPL-2.0**）；SC820ACS mode2 表来自
  vendor 驱动源码（**GPL-2.0**）。`src/cam_front_gamma.h` 为本地生成的
  1024 项显示 gamma 表。
- AVStream 框架结构参考 Microsoft Windows-driver-samples 的 `avshws` /
  `avscamera` 样例（MIT），仅作为 API/描述符写法参考；驱动实现为本地编写。
- 本目录随 TB522FU UEFI/WOA 复现包提供；若对外分发请遵守上述许可并保留
  本说明。


## 9. 前摄（SC820ACS，`mojito_cam_front.sys` 1.0.6.0）

**状态：2026-12-23 实机验证（Windows 11 ARM64 cleanroom 26300，设备
`Root\MojitoCamFront`）。** Windows Camera 应用可预览/拍照前摄（NV12
1600×1200，保存为 `WIN_*.jpg`），前后摄切换正常；色彩已从不可辨识的
错乱画面修到可正常辨认（肤色/衣物/白墙自然）。固定白平衡 + 简单 gamma，
颜色与手机相机相比仍有硬件/调校差距，未做完整 CCM/AWB/降噪标定。

### 9.1 硬件链路

- **传感器**：SmartSens SC820ACS，CCI0 i2c0 地址 `0x36`（7-bit），
  chip ID `0x3107 = 0xD154`；复位 GPIO15，MCLK1 GPIO90，
  CCI0 SDA/SCL = GPIO115/116；电源 rails `ldo3` 1.84 V、`ldo1` 1.2 V、
  `ldo5` 2.8 V。
- **CSI/VFE**：4-lane D-PHY 340 MHz，CSIPHY3 → CSID0 → VFE0；RGB10
  mode2 输出 1632×1224，VFE 行 stride **2048 B**（2040 packed + 8 pad），
  裁切 X=16/Y=12 得 1600×1200；3 个低 4 GB 缓冲槽 stride `0x280000`，
  FRAME_INCR 9792。
- **RAW10 解包**：标准 MIPI 5 B/4 px。曾验证其他 bit 排列均产生更高
  roughness，确认标准排列正确。

### 9.2 驱动实现与修复记录

1. **Bayer/通道顺序**：mode2 为 **RGGB**（偶行 R/G、奇行 G/B），
   双线性 demosaic 后得到 R/G/B。
2. **粗增益寄存器**：`0x3E08` 必须用标准档 `0x08`（来自 vendor 增益表）；
   早期硬编码 `0x23` 会把 R/G/B 通道响应比例严重扭曲（实测 R/G≈1.29、
   B/G≈1.03 且亮度反常），是画面绿发/红脸、无法靠白平衡修正的根因。
   精细增益用 `0x3E07`；曝光 lines 写 `0x3E20/0x3E00/0x3E01/0x3E02`，
   VTS 写 `0x320E/0x320F`。
3. **白平衡**：线性域先乘 `WbR/WbB` 再查 gamma LUT（不要把白平衡乘在
   gamma 之后）；默认 `WbR=132`、`WbB=150`、`Sat=150`、`ToneWhite=550`、
   `ToneBlack=0`（均可在服务注册表覆盖后重启流试验）。
4. **自动曝光**：早期按全画面平均导致暗背景把增益推到 0xFF 并过曝；
   现在只统计中央 400..1200×300..900 且 raw pair>320 的亮区，
   `AeTargetB=360`，优先加积分时间/VTS（上限 `AeVtsMax=5000`），
   再加 fine gain；每 3 个转换帧更新一次。
5. **CSID 中断与采集**：BUF_DONE 时清 core `0xA4/0xAC`、top
   `0x84/0x8C`、wrapper `0x114/0x11C` 并写 `0x14=1`，避免中断残留
   导致自由跑/旧帧撕裂；同时确认帧时间随 VTS 变化。
6. **停止/重开流**：`CamSignalStop` + 有界 `CamReapThread`（pin STOP
   只等 50 ms，下一次 ACQUIRE 回收最多 1000 ms，DeviceStop 等 2000 ms），
   避免 `KsPinAttemptProcessing` 锁死；Camera 应用切换/重开流正常。
7. **权限**：WindowsCamera 的 webcam 与 microphone 每应用授权需在
   “设置 → 隐私和安全性”里打开（直接写 ConsentStore 无效）；两项打开后
   Camera 应用预览/拍照才可用。

### 9.3 构建与安装

```bash
bash repro/woa/camera-win/src/build_front.sh "$PWD" /tmp/mojito_cam_front_out
# 产物: mojito_cam_front_unsigned.sys + mojito_cam_front.inf
```

签名/新签 catalog 流程同后摄（第 5 节），INF 设备节点为
`Root\MojitoCamFront`，服务名 `mojito_cam_front`。安装/更新后可用
`devcon.exe update ...\mojito_cam_front.inf Root\MojitoCamFront` 或
`pnputil /add-driver ... /install`；旧流缓存需关闭 WindowsCamera 后重开。

### 9.4 已知限制

- 固定白平衡 + gamma，未做完整 AWB/CCM/降噪；室内混合光源下与手机
  相机仍有差距，弱光噪声明显，高光可能偏软。
- 与后摄相同的 Media Foundation 视频录制路径已于 2027-01-02 在 v3 GPU 下复测通过（见第 7 节）；前摄样片同样需在明亮场景人工确认内容。
- 驱动仍会写 `Cam*` 诊断注册表值；`Cam*` 键仅用于调试，不属于稳定接口。
- 仅适用于 SM8750P/mojito 前摄链路（SC820ACS + 本机 CCI/GPIO/PHY）。
