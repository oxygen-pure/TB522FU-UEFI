# 相机：libcamera `ov02b10` helper + 全分辨率

这里有两个独立的 libcamera 补丁，都是 Fedora 45 aarch64 / libcamera
0.7.2 上实测的：

1. **AE helper**：OV02B10 的模拟增益寄存器是 8-bit：`0x10 = 1x`、
   `0x18 = 1.5x`、……、`0xf8 = 15.5x`。libcamera 0.7.2 没有
   `ov02b10` 的 `CameraSensorHelper`，soft IPA 会把原始寄存器值 `16`
   当作 **16 倍增益**，AGC 因此严重欠曝（同一场景均值约 20/255）。
2. **全分辨率**：libcamera 的 `StreamFormats::sizes()` 只从固定的常见
   分辨率表里挑落在 range 内的尺寸；软件 ISP 的真实上限是
   **1592×1200**（debayer 对 packed 10-bit 的 4×2 pattern 保留边框，
   `(1600 - 8) & ~3 = 1592`），它不在常见表里，所以 PipeWire 只能到
   1536×864 / 1400×1050。补丁把 range 的 `max` 也加入 size 列表。

装好后：

- AGC 日志从 `gain 16-248` 变成 `gain 1-15.5`，同一场景均值约 46/255；
- `cam -I` 和 `pw-dump` 都出现 `1592x1200`，`pipewiresrc` 能直接抓
  1592×1200。

**这不是完整标定**：仍然没有 `ov02b10.yaml` 的 CCM/ALSC/AWB 数据，
颜色和噪声还是软件 ISP 的默认值。

## 补丁

针对 libcamera **v0.7.2**：

- `libcamera-ov02b10-helper.patch`：
  `src/ipa/libipa/camera_sensor_helper.cpp`，加
  `CameraSensorHelperOv02b10`（`gain=code/16`，黑电平 `4096`，暗帧实测
  `0x40 @ 10-bit`）。
- `libcamera-software-isp-max-size.patch`：
  `src/libcamera/stream.cpp`，在 range 的离散尺寸列表末尾补上
  `limit.max`（如果还不在列表里）。

## 构建 / 安装（Fedora 45 aarch64 实测）

依赖：

```bash
dnf install gcc gcc-c++ meson ninja-build pkgconf-pkg-config patch \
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
patch -p1 < /path/to/libcamera-software-isp-max-size.patch
meson setup build -Dpipelines=simple -Dipas=simple \
  -Dcam=disabled -Dqcam=disabled -Dgstreamer=disabled \
  -Dpycamera=disabled -Dtest=false -Ddocumentation=disabled \
  -Dlc-compliance=disabled
ninja -C build
```

默认 meson 前缀是 `/usr/local`，因此**新的 libcamera 会去
`/usr/local/lib64/libcamera/ipa` 找 IPA、去
`/usr/local/share/libcamera/ipa/simple` 找 tuning 数据**；库本身仍要装到
系统的 `/usr/lib64` 让 PipeWire/`cam` 加载。作者机实测的安装步骤：

```bash
sudo mkdir -p /var/lib/mojito/libcamera-ipa-backup
sudo cp -a /usr/lib64/libcamera.so.0.7.2 \
  /var/lib/mojito/libcamera-ipa-backup/libcamera.so.0.7.2.orig
sudo cp -a /usr/lib64/libcamera/ipa/ipa_soft_simple.so \
  /var/lib/mojito/libcamera-ipa-backup/ipa_soft_simple.so.orig
sudo cp -a /usr/lib64/libcamera/ipa/ipa_soft_simple.so.sign \
  /var/lib/mojito/libcamera-ipa-backup/ipa_soft_simple.so.sign.orig

sudo install -m755 build/src/libcamera/libcamera.so.0.7.2 \
  /usr/lib64/libcamera.so.0.7.2
sudo mkdir -p /usr/local/lib64/libcamera/ipa
sudo install -m755 build/src/ipa/simple/ipa_soft_simple.so \
  /usr/local/lib64/libcamera/ipa/ipa_soft_simple.so
sudo install -m644 build/src/ipa/simple/ipa_soft_simple.so.sign \
  /usr/local/lib64/libcamera/ipa/ipa_soft_simple.so.sign
sudo mkdir -p /usr/local/share/libcamera/ipa/simple
sudo install -m644 src/ipa/simple/data/uncalibrated.yaml \
  /usr/local/share/libcamera/ipa/simple/uncalibrated.yaml
sudo ldconfig
```

`/usr/lib64/libcamera/ipa/ipa_soft_simple.so`（系统 IPA）可以保留 helper
版本作为回滚用；新 libcamera 实际使用的是 `/usr/local/...` 这一份。
`dnf update libcamera` 会覆盖 `/usr/lib64/libcamera.so.0.7.2` 和系统 IPA，
升级后需要重装一次；`/usr/local` 的文件不会被 dnf 动。

回滚：把 `/var/lib/mojito/libcamera-ipa-backup/` 里的
`libcamera.so.0.7.2.orig`、`ipa_soft_simple.so.orig`、
`.sign.orig` 拷回系统路径，`ldconfig`，再重启 WirePlumber。

## 验证

```bash
cam -l
# 不再出现 "Failed to create camera sensor helper for ov02b10"

cam -c1 -I
# 尺寸列表里应有 1592x1200

LIBCAMERA_LOG_LEVELS=IPASoft:DEBUG cam -c1 -C5 --file=/tmp/cam-#.ppm
# 期望：IPASoft: Exposure 4-1215, gain 1-15.5 (...)
```

WirePlumber/PipeWire 会缓存已经加载的 libcamera/IPA；替换后重启桌面会话的
WirePlumber（不必重启 PipeWire 服务）：

```bash
systemctl --user restart wireplumber
```

查 PipeWire 的尺寸表/抓全分辨率：

```bash
id=$(wpctl status | grep -o '[0-9]*\. Built-in Back Camera' | cut -d. -f1)
pw-dump "$id" | grep -o '"width": 1592, "height": 1200'
gst-launch-1.0 -v pipewiresrc target-object="$id" num-buffers=1 \
  ! video/x-raw,width=1592,height=1200 ! videoconvert ! pngenc \
  ! filesink location=/tmp/cam-full.png
```

## 为什么不是 1600×1200

软件 ISP 的 debayer 对 packed 10-bit Bayer 用 4×2 的 pattern，并在左右各留
一个 pattern 宽度做插值边界，所以输出宽度是 `(1600 - 2*4) & ~3 = 1592`；
高度是 `1200`。要输出 1600 宽只能减少边界，会引入边缘伪影，不是真正的
“全分辨率”。`1592×1200` 是当前软件 ISP 的真实最大输出。

## 未做

- `ov02b10.yaml` 标定（CCM、ALSC、AWB 增益），需要色卡/灰卡；
- `camera_sensor_properties.cpp` 里的 OV02B10 静态属性/延迟（只是警告）；
- 让软件 ISP 输出 1600 宽（会牺牲边缘插值）。
