# 传感器：SSC / hexagonrpcd / libssc / iio-sensor-proxy

mojito 的传感器挂在 ADSP 的 **Snapdragon Sensor Core (SSC)** 上。这条链路
不经过 AP 的 I2C/IIO，而是：

```
iio-sensor-proxy (SSC backend)
  -> libssc (GLib/QMI, AF_QIPCRTR)
  -> SSC service 400 on the ADSP
  <- hexagonrpcd serves HexagonFS files (vendor config + persist registry)
```

2026-12-12 实机结果（Fedora 45）：

- **环境光**：`monitor-sensor` 有 ambient light，约 20–45 lux；
- **加速度计/方向**：`HasAccelerometer=true`，`AccelerometerOrientation`
  随设备翻转变化（例如 `bottom-up` → `left-up`），KDE 可用来自动旋转；
- **陀螺仪**：SSC 有 `gyro`，`ssccli --sensor=gyroscope` 能读出数据；
  Android sensor list 也有 ICM4X6XA gyroscope；iio-sensor-proxy 没有
  gyro D-Bus 属性，改由 `org.mojito.Sensors` 服务暴露三轴数据；
- **接近（proximity）**：SSC 暴露 ADS610X0 ToF，iio 的
  `HasProximity=true`；
- **指南针/磁力计**：Android sensor list 没有磁力计/指南针（平板），
  SSC 也没有 `mag`/`rotv`，iio 报 “No compass”；
- **计步**：Android 有 QTI `step_detector`/`pedometer`，但 libssc 和
  iio-sensor-proxy 都没有 step counter 类/属性；`org.mojito.Sensors`
  用加速度模长的本地峰值检测提供 `StepCount`。2026-12-12 实走验证：
  连续走约 16 步，StepCount 从 0 增到 16，静止后保持 16；
- 没有做传感器标定。

> vendor `sensors/config` 和 persist `registry` 是设备厂商数据，**不随仓库
> 分发**。用 `extract-sensor-files.sh` 从自己的设备提取。

## 1. 内核 / ADSP 前置

- ADSP remoteproc 必须正常启动（`remoteproc0`，`adsp.mdt`）。
- `fastrpc` 在强制 cmdline 的 `modprobe.blacklist` 里；`mojito-hexagonrpcd`
  用显式 `modprobe fastrpc` 绕过。加载后出现
  `/dev/fastrpc-adsp-secure`（只有 secure 节点）。
- QRTR 内核模块（`qrtr`、`qrtr_smd`）已在主线配置里；`qrtr-lookup`
  应能看到 service 400 “Snapdragon Sensor Core service”。

## 2. 提取 vendor / persist 文件

```bash
dnf install android-tools       # provides lpunpack
./extract-sensor-files.sh       # root; default HWP=MTP
```

脚本只读挂载 `super` 的 `vendor_a`（约 2.3 GiB）和 `persist`，复制到
`/usr/share/qcom/sm8750/Lenovo/TB522FU/sensors/`：

```
sensors/config/      <- /vendor/etc/sensors/config
sensors/sns_reg.conf <- /vendor/etc/sensors/sns_reg_config
sensors/registry/    <- /mnt/vendor/persist/sensors/registry/registry
socinfo/             <- soc_id/machine/family/revision + hw_platform
```

`hw_platform` 默认 `MTP`（作者机可用）。如果 SSC 找不到 accel/rotv，
可以试 `QRD` 后重启服务：

```bash
echo QRD | sudo tee /usr/share/qcom/sm8750/Lenovo/TB522FU/socinfo/hw_platform
sudo systemctl restart mojito-hexagonrpcd iio-sensor-proxy
```

## 3. 构建/安装 libssc + hexagonrpc

依赖（Fedora 45）：

```bash
dnf install gcc gcc-c++ meson ninja-build pkgconf-pkg-config patch \
  glib2-devel libqmi-devel gobject-introspection-devel \
  protobuf3-c-devel protobuf3-c-compiler protobuf3-compiler \
  python3-devel json-c-devel
```

**libssc 0.4.4**（Codeberg）：

```bash
curl -L -o libssc.tar.gz \
  https://codeberg.org/DylanVanAssche/libssc/archive/main.tar.gz
tar xzf libssc.tar.gz
cd libssc-*        # archive may unpack to libssc/
meson setup build --prefix=/usr/local
ninja -C build
meson install -C build
```

**hexagonrpc 0.5.0**（linux-msm）：

```bash
curl -L -o hexagonrpc.tar.gz \
  https://github.com/linux-msm/hexagonrpc/archive/refs/heads/main.tar.gz
tar xzf hexagonrpc.tar.gz
cd hexagonrpc-main
meson setup build --prefix=/usr/local
ninja -C build
meson install -C build
```

本地库搜索路径：

```bash
echo /usr/local/lib64 | sudo tee /etc/ld.so.conf.d/mojito-local.conf
sudo ldconfig
```

安装服务：

```bash
sudo install -m644 mojito-hexagonrpcd.service \
  /etc/systemd/system/mojito-hexagonrpcd.service
sudo systemctl daemon-reload
sudo systemctl enable --now mojito-hexagonrpcd.service
```

## 4. 重编 iio-sensor-proxy（SSC 后端）

Fedora 的 `iio-sensor-proxy 3.9` 默认没有 libssc 后端。取 Fedora SRPM
（或上游 3.9 源码）并应用 claim 补丁：

```bash
dnf install libgudev-devel polkit-devel
dnf download --source iio-sensor-proxy
rpm2cpio iio-sensor-proxy-3.9-*.src.rpm | cpio -idmv
tar xf iio-sensor-proxy-3.9.tar.*
cd iio-sensor-proxy-3.9
patch -p1 < /path/to/iio-sensor-proxy-ssc-claim.patch
PKG_CONFIG_PATH=/usr/local/lib64/pkgconfig \
  meson setup build --prefix=/usr/local -Dssc-support=enabled -Dtests=false
ninja -C build src/iio-sensor-proxy
```

补丁解决 SSC 的 claim 竞争：客户端可能在异步 discovery 完成前 claim，
原代码只在客户端数等于 1 时启动驱动，导致 accel 永远不 `set_polling`。
补丁在 claim 时幂等调用 `driver_set_polling()`。

替换系统二进制（保留备份）：

```bash
cp -a /usr/libexec/iio-sensor-proxy /var/lib/mojito/iio-sensor-proxy.orig
sudo install -m755 build/src/iio-sensor-proxy /usr/libexec/iio-sensor-proxy
```

安装 udev 规则和重试 drop-in：

```bash
sudo install -m644 81-mojito-ssc-accel.rules /etc/udev/rules.d/
sudo mkdir -p /etc/systemd/system/iio-sensor-proxy.service.d
sudo install -m644 iio-sensor-proxy-retry.conf \
  /etc/systemd/system/iio-sensor-proxy.service.d/10-mojito-retry.conf
sudo udevadm control --reload-rules
sudo udevadm trigger --subsystem-match=misc
sudo systemctl daemon-reload
sudo systemctl enable --now iio-sensor-proxy.service
```

`81-mojito-ssc-accel.rules` 是必需的：Fedora 的
`80-iio-sensor-proxy.rules` 只给 fastrpc 设备打 `ssc-light ssc-compass`
标签，漏了 `ssc-accel`/`ssc-proximity`，所以 accel 和 proximity 驱动
不会被探测。规则同时设置
`ACCEL_MOUNT_MATRIX="0,1,0;-1,0,0;0,0,1"`。vendor
`icm4x6xa_0_platform.orient` 的原始映射是 `x=-y, y=+x, z=+z`
（`0,-1,0;1,0,0;0,0,1`），实测横竖正确但上下反；取它绕 Z 的 180°
旋转后横竖/上下均实机确认正常。矩阵行用分号、列用逗号。

## 5. gyro/计步：mojito-sensors

iio-sensor-proxy 3.9 没有 gyro/step 接口，`mojito-sensors` 直接经 libssc
GI 打开 SSC gyroscope + accelerometer，在 system bus 上暴露
`org.mojito.Sensors`：

- `HasGyroscope`、`GyroscopeX/Y/Z`、`GyroscopeChanged(ddd)`；
- `HasAccelerometer`、`AccelerometerX/Y/Z`；
- `StepCount`、`StepCountChanged(t)`。

安装（`GI_TYPELIB_PATH` 指向 libssc 的 introspection 文件）：

```bash
sudo install -m755 mojito-sensors.py /usr/local/sbin/mojito-sensors
sudo install -m755 mojito-sensorsctl.py /usr/local/bin/mojito-sensorsctl
sudo install -m644 org.mojito.Sensors.conf /etc/dbus-1/system.d/
sudo install -m644 org.mojito.Sensors.service \
  /usr/share/dbus-1/system-services/
sudo install -m644 mojito-sensors.service /etc/systemd/system/
sudo systemctl daemon-reload
sudo systemctl enable --now mojito-sensors.service
```

验证：

```bash
systemctl status mojito-sensors
/usr/local/bin/mojito-sensorsctl
# 或
busctl get-property org.mojito.Sensors /org/mojito/Sensors \
  org.mojito.Sensors GyroscopeX
busctl get-property org.mojito.Sensors /org/mojito/Sensors \
  org.mojito.Sensors StepCount
```

计步算法：用加速度模长减慢速重力估计得到动态分量，低于 0.30 重新
armed，超过 1.20 且距上一步 >0.30 s 记一步；计数持久化到
`/var/lib/mojito/steps`。2026-12-12 实走约 16 步，StepCount 0→16，
静止后不再增长；阈值对正常步行有效，跑步/手持晃动的误计尚未测试。
服务日志：`journalctl -u mojito-sensors -b`。

## 6. 重启并验证

SSC/QMI 状态需要一次干净重启（或至少重启 ADSP）；服务已 enabled，
重启时选 Fedora。启动后：

```bash
systemctl status mojito-hexagonrpcd iio-sensor-proxy
busctl get-property net.hadess.SensorProxy /net/hadess/SensorProxy \
  net.hadess.SensorProxy HasAccelerometer       # 期望 true
busctl get-property net.hadess.SensorProxy /net/hadess/SensorProxy \
  net.hadess.SensorProxy LightLevel             # 非 0
busctl get-property net.hadess.SensorProxy /net/hadess/SensorProxy \
  net.hadess.SensorProxy HasProximity           # true
monitor-sensor
```

把设备横/竖翻转，`monitor-sensor` 应打印
`Accelerometer orientation changed: ...`；`AccelerometerOrientation`
初始可能是 `undefined`，第一次方向变化后才更新。
原始 SSC 值可以直接用 `ssccli --sensor=accelerometer` 看。

## 7. 已知限制

- 没有 `ov02b10.yaml` 之外的传感器标定；光感/加速度是 SSC 默认标定。
- 指南针/磁力计：Android sensor list 没有这个硬件（平板），SSC 也没有
  `mag`/`rotv`，iio compass 不会启用；proximity 已启用。
- 计步：Android 有 QTI step detector/counter，但 libssc/iio 没有对应
  类；`org.mojito.Sensors` 提供本地峰值检测，正常步行已验证（16/16），
  跑步/晃动误计未测。
- 陀螺仪通过 `org.mojito.Sensors`（libssc）提供，iio-sensor-proxy 没有
  gyro 属性；没有做陀螺零偏/标定。
- `dnf update iio-sensor-proxy` 会覆盖 `/usr/libexec/iio-sensor-proxy`；
  升级后按第 4 节重装。`dnf update libssc` 不在 Fedora 仓库，不影响。
- `hexagonrpcd` 的 HexagonFS 是只读的；DSP 对 registry 的写请求会被拒绝
  （日志里 `Tried to open .../DIR for writing`），但当前读取/传感器工作正常。

## 文件

- `iio-sensor-proxy-ssc-claim.patch`：iio 3.9 的 claim 启动修复；
- `81-mojito-ssc-accel.rules`：给 fastrpc misc 设备补 `ssc-accel`/
  `ssc-proximity` 标签，并设置 accel mount matrix；
- `mojito-hexagonrpcd.service`：开机加载 fastrpc 并运行 hexagonrpcd；
- `iio-sensor-proxy-retry.conf`：iio 启动时传感器未就绪则重试；
- `mojito-sensors.py` / `mojito-sensors.service`：gyro + 计步 D-Bus 服务；
- `org.mojito.Sensors.conf` / `org.mojito.Sensors.service`：system bus
  策略与激活文件；
- `mojito-sensorsctl.py`：读取 gyro/accel/StepCount 的 CLI；
- `extract-sensor-files.sh`：从自己的 super/persist 提取 vendor 配置和 registry。
