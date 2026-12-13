# Iris (SM8750 video codec) 运行时启用

`video-codec@aa00000`（`qcom,sm8750-iris`）在 y900 DTS 里是 `disabled`，
而当前内核没有编译 `CONFIG_OF_CONFIGFS`，所以用户态没有标准的 DT overlay
入口。本目录的模块在运行时应用一段只改 `status = "okay"` 的 overlay，并复用
内核为这个节点创建的 platform device；`qcom-iris` 随后 probe 出
`/dev/video15`（解码）和 `/dev/video16`（编码）。

这是 bring-up 方案，不是最终形态。正式修法是在 y900 DTS 里把节点置
`okay`，重建 DTB/UKI；届时不需要本模块。

## 构建

需要与目标内核**完全一致**的源码树和构建目录（`O=`），以及 clang/LLVM。
下面的 `<KERNEL_SRC>`、`<KERNEL_BUILD>` 换成自己的路径：

```bash
dtc -@ -I dts -O dtb -o iris-overlay.dtbo iris-overlay.dts
xxd -i iris-overlay.dtbo > iris-overlay.dtbo.h
make -C <KERNEL_SRC> O=<KERNEL_BUILD> M=$PWD ARCH=arm64 LLVM=1 modules
```

`iris-overlay.dtbo.h` 和 `.ko` 是生成物，不要提交。模块的 vermagic 必须与
`uname -r` 一致。

## 固件

从**自己的设备**的 vendor 分区提取。9008 包的 `super_7.img` 是 vendor 的
ext4 镜像（以本机 2.5.10.076 包为例）：

```bash
debugfs -R 'dump /firmware/vpu35_4v.mbn vpu35_p4.mbn' super_7.img
sha256sum vpu35_p4.mbn
# 582022268e8e65498c2ebefef49a63fed76b88f55556c52769dd0609d1ed95d7
sudo install -Dm644 vpu35_p4.mbn /lib/firmware/qcom/vpu/vpu35_p4.mbn
```

主line 驱动请求的是 `qcom/vpu/vpu35_p4.mbn`；厂商文件叫
`vpu35_4v.mbn`，签名镜像改名即可，不要分发厂商二进制。不同固件版本哈希
可能不同，换版本时重新确认。

## 安装与开机加载

```bash
K=$(uname -r)
sudo install -Dm644 mojito_iris_overlay.ko /usr/lib/modules/$K/extra/
sudo depmod -a
printf 'qcom-iris\nmojito_iris_overlay\n' |
  sudo tee /etc/modules-load.d/mojito-iris.conf
```

`qcom-iris` 先加载、overlay 模块后加载，或者反过来都可以：overlay 先建
device 时驱动后绑定，驱动先加载时等 device 出现。内核升级后必须按新内核
重建模块。

clean-room 原位流程（`repro/fedora/`）：`finish-root-on-device.sh` 会写
同样的 `modules-load.d/mojito-iris.conf`，所以 `modules.tar.gz` 必须包含
`extra/mojito_iris_overlay.ko`（RUNBOOK §1.4）；固件由
`extract-vendor-fw.sh` 从本机 vendor 分区提取到
`/usr/lib/firmware/qcom/vpu/vpu35_p4.mbn`。

## 验证

```bash
sudo modprobe qcom-iris
sudo modprobe mojito_iris_overlay
v4l2-ctl -d /dev/video15 --info        # Driver name: iris_driver
v4l2-ctl -d /dev/video15 --list-formats-out
```

H.264 硬解（需要 GStreamer 的 `v4l2h264dec`）：

```bash
gst-launch-1.0 -v filesrc location=test.mp4 ! qtdemux ! h264parse \
  ! v4l2h264dec ! videoconvert ! fakesink
```

本机实测：

- H.264 1280×720/30fps 60 帧（`v4l2h264dec`），输出 NV12（V4L2 行对齐到
  736）；
- HEVC 1280×720/30fps 60 帧（`h265parse ! v4l2h265dec`）；
- VP9 640×360/30fps 30 帧（`vp9parse ! v4l2vp9dec`）；
- AV1 640×360/30fps 29 帧（`av1parse ! v4l2av1dec`）。

各格式 PNG 均为正确的 testsrc 彩条。编码侧 `/dev/video16` 的
`v4l2h264enc`/`v4l2h265enc` 各编 30 帧，输出经宿主 `ffprobe`/`ffmpeg`
验证为有效 H.264 Baseline / HEVC Main。

## 已知限制

- overlay 只改 `status`；live FDT 的节点路径必须是
  `/soc@0/video-codec@aa00000`，换内核/DTB 后先确认路径。
- 卸载 overlay 时内核会打印
  `OF: overlay: WARNING: memory leak ... /status`，并可能把 `status` 留在
  `okay`；这是 bring-up 期的已知副作用，正常开机只加载一次。
- `platform_device_unregister()` 不会清 `OF_POPULATED`，模块在卸载时显式
  清除，否则第二次加载会失败（本目录的代码已处理）。
- 未测：VA-API/浏览器集成。
