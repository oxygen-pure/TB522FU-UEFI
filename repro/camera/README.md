# 相机：libcamera `ov02b10` sensor helper

OV02B10 的模拟增益寄存器是 8-bit：`0x10 = 1x`、`0x18 = 1.5x`、……、
`0xf8 = 15.5x`。libcamera 0.7.2 没有 `ov02b10` 的
`CameraSensorHelper`，soft IPA 会把原始寄存器值 `16` 当作 **16 倍增益**，
AGC 因此严重欠曝（作者机同一场景均值约 20/255，画面近黑）。

补一个 helper：

- 增益：`gain = code / 16`（`AnalogueGainLinear{ 1, 0, 0, 16 }`）；
- 黑电平：暗帧实测 `0x40 @ 10-bit`，即 16-bit 的 `4096`。

装好后 AGC 日志从 `gain 16-248` 变成 `gain 1-15.5`，同一场景均值约
46/255，画面可辨认。**这不是完整标定**：仍然没有 `ov02b10.yaml` 的
CCM/ALSC/AWB 数据，颜色和噪声还是软件 ISP 的默认值。

## 补丁

`libcamera-ov02b10-helper.patch`，针对 libcamera **v0.7.2** 的
`src/ipa/libipa/camera_sensor_helper.cpp`。

## 构建 / 安装（Fedora 45 aarch64 实测）

依赖：

```bash
dnf install gcc gcc-c++ meson ninja-build pkgconf-pkg-config \
  libdrm-devel libevent-devel libyaml-devel python3-ply \
  gnutls-devel libudev-devel mesa-libEGL-devel mesa-libGLES-devel
```

源码与构建：

```bash
curl -L -o libcamera-0.7.2.tar.gz \
  https://github.com/libcamera-org/libcamera/archive/refs/tags/v0.7.2.tar.gz
tar xzf libcamera-0.7.2.tar.gz
cd libcamera-0.7.2
patch -p1 < /path/to/libcamera-ov02b10-helper.patch
meson setup build -Dpipelines=simple -Dipas=simple \
  -Dcam=disabled -Dqcam=disabled -Dgstreamer=disabled \
  -Dpycamera=disabled -Dtest=false -Ddocumentation=disabled \
  -Dlc-compliance=disabled
ninja -C build
```

只替换 soft IPA 模块即可，系统自带的 libcamera 0.7.2 会加载它
（构建机与设备同架构；作者机直接在设备上编译）：

```bash
sudo mkdir -p /var/lib/mojito/libcamera-ipa-backup
sudo cp -a /usr/lib64/libcamera/ipa/ipa_soft_simple.so \
  /var/lib/mojito/libcamera-ipa-backup/ipa_soft_simple.so.orig
sudo cp -a /usr/lib64/libcamera/ipa/ipa_soft_simple.so.sign \
  /var/lib/mojito/libcamera-ipa-backup/ipa_soft_simple.so.sign.orig
sudo install -m755 build/src/ipa/simple/ipa_soft_simple.so \
  /usr/lib64/libcamera/ipa/ipa_soft_simple.so
sudo install -m644 build/src/ipa/simple/ipa_soft_simple.so.sign \
  /usr/lib64/libcamera/ipa/ipa_soft_simple.so.sign
```

`dnf update libcamera` 会覆盖这个文件；升级后重装一次。回滚就把
`/var/lib/mojito/libcamera-ipa-backup/` 里的原文件拷回。

## 验证

```bash
cam -l
# 不再出现 "Failed to create camera sensor helper for ov02b10"

LIBCAMERA_LOG_LEVELS=IPASoft:DEBUG cam -c1 -C5 --file=/tmp/cam-#.ppm
# 期望：IPASoft: Exposure 4-1215, gain 1-15.5 (...)
```

PipeWire/WirePlumber 会缓存已加载的 IPA，替换后重启桌面会话的
WirePlumber：

```bash
systemctl --user restart wireplumber
```

作者机实测：`cam` 的 1592×1200 帧均值从约 20 升到约 46；PipeWire
1280×720 帧也从近黑变为可辨认的键盘/屏幕。画面仍偏暗/有噪声，
属于未标定 + 低照度，不是采集链路问题。

## 未做

- `ov02b10.yaml` 标定（CCM、ALSC、AWB 增益）；
- `camera_sensor_properties.cpp` 里的 OV02B10 静态属性/延迟；
- PipeWire 全分辨率（插件目前只接受 640×480/1280×720）。
