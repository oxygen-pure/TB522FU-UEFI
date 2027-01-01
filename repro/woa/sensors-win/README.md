# Windows 11 传感器：QRTR/SSC 客户端 + VHF HID 传感器驱动

**状态：2026-12-30 更新（Windows 11 ARM64 26300，TB522FU/mojito）。
传感器链路已连续出数；Windows 识别并对外提供：**
- `HID Ambient Light Sensor`
- `HID 3D Gyrometer Sensor`
- `HID 3D Accelerometer Sensor`
- `HID Human Proximity Sensor`（ADS610X0 ToF，原生 `Windows.Devices.Sensors.ProximitySensor`）
- `Simple Device Orientation Sensor`（Windows 自动派生，自动旋转可用）

WinRT 实测（2026-12-30）：Accelerometer `(0.014, -0.793, -0.599) g`、
Gyrometer `(0.183, -0.183, -0.854) deg/s`、LightSensor `7.046 lux`；
ProximitySensor `FromId` 枚举到 1 个设备，`GetCurrentReading()` 返回
`IsDetected=False DistanceInMillimeters=50`（SSC 原始 distance=5 cm ×10）。
电池/充电、QcomSensors 服务、触摸/手写笔及其他 WOA 驱动在安装和重启
过程中保持正常。

本目录只含源码与脚本，不含固件/二进制/厂商配置。

## 架构

```
ICM4X6XA (accel/gyro)   STK6B9X (ALS)   ADS610X0 ToF (proximity)
        \                  /                 /
        ADSP SSC (QRTR service 0x190, node 5 port 20)
                    ^ QRTR/QMI over IPCRTR GLINK channel
        \\.\MojitoSsc IOCTLs (mojito_batt.sys 0.9.0.8+)
                    |
        mojito_sensors_live.exe (SYSTEM 开机计划任务 MojitoSensorsLive)
          - discovery SUID / get attrs / enable continuous+on-change
          - 解析 SSC indication -> \\.\QcomSensorData record 0/2/3/4
          - proximity 消息 769 (near/distance/accuracy)，raw distance 为 cm
                    |
        \Device\QcomSensorData IOCTL 0x226098 (id -> 0x20-byte record)
                    |
        mojito_sensors.sys (KMDF + VHF, Root\MojitoSensors)
          - 5 ms 轮询 records；VHF READ_REPORT ready token 时提交 input report
          - GET_FEATURE / SET_FEATURE / GET_INPUT_REPORT
                    |
        Windows SensorsHidClassDriver -> 4 个 HID Sensor + Simple Device Orientation
```

前置依赖（不在本目录，复现者需自备）：
- `mojito_batt.sys` 0.9.0.8 或更新（GLINK IPCRTR + FastRPC + `\Device\MojitoSsc` /
  `\Device\QcomSensorData` + `MJT_SSC_SET_RECORD` IOCTL，见 battery 线源码）。
- 补丁过的 `qcom_sensors.exe`（`repro/woa/sensors-win/tools/patch_qcom_sensors.py`：把嵌入归档替换为
  从自己设备提取的精简 `vendor/etc/sensors/config` + persist 注册表，去掉 odm
  配置；部署到 `C:\Windows\System32\qcom_sensors.exe`，服务 `QcomSensors`
  auto-start 依赖 `mojito_batt`）。本仓库不附带高通 exe。

### 获取/补丁 qcom_sensors.exe（复现者步骤）

原始 `qcom_sensors.exe` 来自合法取得的 Erhai 参考 Windows 驱动包；仓库不分发。
配置需要从**自己设备的 stock Android**（或 stock 固件解包）提取：

```bash
# 设备跑 Android 时（或对应分区解包后）：
adb shell su -c 'tar -C /vendor/etc/sensors/config -cf - .' > sensors_config.tar
adb shell su -c 'tar -C /mnt/vendor/persist/sensors/registry/registry -cf - .' > sensors_persist.tar
mkdir -p cfg persist && tar -xf sensors_config.tar -C cfg && tar -xf sensors_persist.tar -C persist
```

精简配置目录至少包含以下 7 个 JSON 与 `json.lst`（`json.lst` 每行一个文件名）：

```text
pakala_ccd_base.json
pakala_default_sensors.json
pakala_irq.json
pakala_power_0.json
pakala_icm4x6xa_0.json
pakala_stk6b9x_0.json
pakala_ads610x_0.json
```

```bash
# 需要 Python 3 + pefile；输出保持原 PE 资源大小不变
PYTHONPATH=/path/to/site-packages python3 tools/patch_qcom_sensors.py \
  /path/to/qcom_sensors_orig.exe /path/to/min_cfg /path/to/qcom_sensors.exe /path/to/persist
# 或由 build_all.sh 直接产出 deploy/sensors/qcom_sensors.exe：
QCOM_SENSORS_ORIG=/path/to/orig.exe SENSOR_CONFIG_DIR=/path/to/min_cfg \
  SENSOR_PERSIST_DIR=/path/to/persist \
  bash repro/woa/build_all.sh /path/to/YARP /path/to/out
```

`install_all.ps1 -Phase Devices` 会复制 `deploy/sensors/qcom_sensors.exe`，创建
`QcomSensors` 服务（auto-start、依赖 `mojito_batt`）并注册 `MojitoSensorsLive`
开机任务。注意：**不要**再安装/绑定旧的 `qcom_sensors.sys` HID miniport 或创建
`ACPI\HMRS0001` 软件设备（会触发秒卡徽标）。

## 关键实现要点

### 1. QRTR 流控（之前只出几条就停的根因）
ADSP 的 QRTR v1 data packet 在 header offset 16 设置 `confirm_rx`（每 5 包一次）。
接收端必须回 `QRTR_TYPE_RESUME_TX` (7)，否则发送端累计 10 个未确认包后停发；
SSC 服务也会因流控阻塞而不再响应新请求（必须重启 Windows 才复位）。
`qrtr_maybe_resume()` 对每个带 confirm_rx 的 v1 包立即回：
- header: `version=1, type=7, src_node/src_port = 本端(node 1, 收到的
  dst_port), dst_node/dst_port = 发送方(src_node/src_port), confirm_rx=0, size=20`
- payload (20B `qrtr_ctrl_pkt`): `cmd=7, client.node=本端 node 1,
  client.port=本端本地端口`
参考 Linux `net/qrtr/af_qrtr.c` 的 `qrtr_send_resume_tx`。客户端不再发送无效的
0xff22 alloc_cid（QRTR 直接用源端口识别客户端）。

### 2. 记录格式与 HID report
- record 0 (ALS): `+0` u32 milli-lux，`+4` u32 color temp（当前固定 650000 = 6500 K）
- record 2 (gyro): `+0/+4/+8` s32 milli-deg/s
- record 3 (accel): `+0/+4/+8` s32 milli-g
- record 4 (proximity): `+0` s32 near（1=near/0=far），`+4` s32 distance（SSC 原始值为 **cm**），`+8` s32 accuracy（0..3）
- record `+0x14` status=0，`+0x18` u64 时间戳（由 mojito_batt 填 InterruptTime）

Input report（byte0 为 Report ID，VHF reportBuffer 含 ID）：
`id, state=2(Ready), event=4(DataUpdated), fields...`
- Report 1 ALS：2×u32 milli-lux, color-temp
- Report 3 Gyro：3×s32，`ox=-rawY, oy=rawX, oz=rawZ`
- Report 4 Accel：3×s32，**`ox=rawY, oy=-rawX, oz=-rawZ`**
  （Windows 报告重力向量，FaceUp 时 Z=-1G，与 Android 的 +1G 相反；
  再叠加厂商 `.orient` x=-y,y=+x,z=+z。方向反了会导致自动旋转 180° 上下颠倒。）
- Report 5 Human Proximity（9 字节）：`id=5, state=2, event=4,
  presence(0x04B1)=near, out_of_range(0x04B3)=!near, u32 range(0x04B2)=distance_mm`。
  SSC 原始 distance 按 Android 惯例为 cm，驱动乘 10 得到 mm（clamp 到 65535 mm）；
  far 样本 `near=0,distance=5` 在 WinRT 显示 `IsDetected=False,
  DistanceInMillimeters=50`。

Feature report 24 字节（与 qcom_sensors 元数据一致）：
`[id, connection, reportingState, powerState, sensorState, isPrimary,
u32 reportIntervalMs(6..9), u32 minIntervalMs(10..13), u16 sensitivity(14..15),
u32 rangeMin(16..19), u32 rangeMax(20..23)]`。proximity 通道为 Report ID 5 /
Record 4，range 字段单位为 mm（descriptor 中 unit exponent -3，逻辑范围
0..65535 mm），初始 feature：interval 100 ms / min 100 ms / sensitivity 0 /
min 0 / max 65535。
GET_FEATURE 返回当前值；SET_FEATURE 保存 reportingState(byte2)、powerState(byte3)、
interval(6..9)、sensitivity(14..15)，并 clamp 到 `[minInterval,60000]`/`>=20 ms`；
有有效记录时 byte4 更新为 2(Ready)。Windows 无应用订阅时会把 gyro/ALS 置
powerState=6 (D4)，驱动只在 2/3 时提交。

### 3. 驱动实现注意
- KMDF 1.33 + VHF（`vhf.h`），INF `Root\MojitoSensors`，`LowerFilters="vhf"`，
  service `mojito_sensors`；与 `mojito_touch` 同款 KMDF/VHF 框架与
  `vhf_compat.S`。
- 必须先清状态再 `VhfStart`：HIDClass 会在 `VhfStart` 内立即排队首个
  READ_REPORT 并触发 `EvtVhfReadyForNextReadReport`，若之后清 `VhfReady`
  会永久丢掉唯一 token（现象：ReportsSubmitted=0 / ReadyCallbacks=1）。
- 每次提交用 `InterlockedCompareExchange(&VhfReady,0,1)` 消耗 token，失败则
  恢复；成功后在下次回调时再提交。报告描述符取 qcom_sensors.sys 的
  ALS/Gyrometer/Accelerometer 三个 top-level collection（659 B，报告 ID 1/3/4），
  并追加 236 B 的 Human Proximity collection（`05 20 09 12`，Report ID 5，
  Human Presence 0x04B1 / Out-of-Range 0x04B3 / Range 0x04B2），总长 895 B；
  Range 特征字段按现有 descriptor 约定顺序为 sensitivity(0x14B2)、
  MIN(0x34B2)、MAX(0x24B2)。
- **禁止**使用旧的 `qcom_sensors.sys` HID miniport / ACPI\HMRS0001
  SwDeviceCreate 方案——此前绑定会触发秒卡徽标；本 VHF 驱动是安全替代。

## 构建与安装

```bash
# 驱动（需要 WDK/SDK 树与 clang-19；证书自签导入设备 TrustedPublisher）
repro/woa/sensors-win/src/build.sh <YARP_ROOT> <OUT_DIR>
# 产物: <OUT_DIR>/package/mojito_sensors.{sys,inf,cat}
# 当前版本 1.0.0.8（2026-12-30 ToF）：signed sys 33,816 B sha256
# b6300adb2f0a63de9d654aff0af844702f034c5a425e388808aaf3552acddc92，
# inf sha256 07e01111066c7d926197eb74ff245f679f9965d70a6530eaf1b33b84212ce3eb，
# 客户端 mojito_sensors_live.exe 26,624 B sha256 de1868d8a8adef93d031a1582d605bcdf5d858cf704332230f1aac45577c6ad2
# （重建会随签名时间变化）

# 用户态客户端
repro/woa/sensors-win/client/build_live.sh <YARP_ROOT> <OUT_DIR>
# 产物: <OUT_DIR>/mojito_sensors_live.exe
```
标准 cleanroom 部署直接使用 `install_all.ps1`（Stage→重启→Devices）与
`configure_cleanroom.ps1`，无需手工执行下面的步骤；手工部署步骤保留如下：
1. 把 `mojito_sensors.{sys,inf,cat}` 放 `C:\Windows\Temp\mjtsensors\`。
   （若自行生成 catalog：signed sys+inf 放只含这两个文件的 staging 目录，
   在设备 Windows PowerShell 用 `New-FileCatalog -Path <dir> -CatalogFilePath
   <dir>\mojito_sensors.cat -CatalogVersion 2.0` 再用 mjt 测试证书
   `Set-AuthenticodeSignature` 签名；2026-12-30 构建用 Linux `make_cat.py`
   生成的 cat 被本机 pnputil 报“文件哈希值不在目录文件中”，设备端
   New-FileCatalog 重建后安装正常。cleanroom 的 `install_all.ps1` 已按此流程
   在设备端重建 catalog。）
2. 把 `mojito_sensors_live.exe` 放 `C:\Windows\Temp\`（或
   `C:\Windows\Temp\deploy\sensors\`，脚本会回退查找）并运行
   `scripts/install_live.ps1` 注册 `MojitoSensorsLive` 计划任务（脚本会复制到
   `C:\Windows\System32\`）
   （SYSTEM，开机延迟 15 s，无限运行，失败 1 分钟重启）。
3. 保证 `QcomSensors` 服务 auto-start 指向 `C:\Windows\System32\qcom_sensors.exe`
   且依赖 `mojito_batt`。
4. 创建 root 设备并安装驱动（首次）：
   ```
   devcon.exe install C:\Windows\Temp\mjtsensors\mojito_sensors.inf Root\MojitoSensors
   ```
   重装顺序：`devcon.exe remove Root\MojitoSensors` 再 install
   （`devcon update` 在 root 设备不存在时会报 “Unable to find any matching devices”）。

## 验证

PowerShell 5.1 可直接调用 WinRT（会自动 await；不要自建 Await 包装）：
```powershell
$Acc=[Windows.Devices.Sensors.Accelerometer,Windows.Devices.Sensors,ContentType=WindowsRuntime]
$Gyro=[Windows.Devices.Sensors.Gyrometer,Windows.Devices.Sensors,ContentType=WindowsRuntime]
$Light=[Windows.Devices.Sensors.LightSensor,Windows.Devices.Sensors,ContentType=WindowsRuntime]
$SOS=[Windows.Devices.Sensors.SimpleOrientationSensor,Windows.Devices.Sensors,ContentType=WindowsRuntime]
$a=$Acc::GetDefault(); $r=$a.GetCurrentReading(); $r.AccelerationX,$r.AccelerationY,$r.AccelerationZ
$g=$Gyro::GetDefault(); $r=$g.GetCurrentReading(); $r.AngularVelocityX,$r.AngularVelocityY,$r.AngularVelocityZ
$l=$Light::GetDefault(); $r=$l.GetCurrentReading(); $r.IlluminanceInLux
$SOS::GetDefault().GetCurrentOrientation()
```
注意光传感器类名是 `LightSensor`、属性 `IlluminanceInLux`（不是
`AmbientLightSensor`/`IlluminanceLux`）。

ProximitySensor 没有 `GetDefault()`，要经 `GetDeviceSelector()` +
`DeviceInformation.FindAllAsync()`（PS5 用 `System.WindowsRuntimeSystemExtensions.AsTask`
手工 await）拿到 ID，再调用 `ProximitySensor.FromId($id).GetCurrentReading()`：

```powershell
$PS=[Windows.Devices.Sensors.ProximitySensor,Windows.Devices.Sensors,ContentType=WindowsRuntime]
$sel=$PS::GetDeviceSelector()   # System.Devices.InterfaceClassGuid:="{5220DAE9-...}"
# 用 AwaitOp 对 FindAllAsync($sel) 取 DeviceInformationCollection，然后：
$s=$PS::FromId($col[0].Id)
$r=$s.GetCurrentReading()
$r.IsDetected; $r.DistanceInMillimeters
```

驱动诊断新增：`HaveLatestMask` bit3、`ProxSubmits/ProxReads/ProxLastTsLo/
ProxNear/ProxDistance/ProxAccuracy/FeatProx/RepProx`（`ProxDistance` 为 SSC
原始 cm 值，`RepProx` 为实际提交的 9 字节 HID report）。

驱动诊断（PASSIVE 时写，最终版每 ~30 s / feature 变化时刷新）：
`HKLM\SYSTEM\CurrentControlSet\Services\mojito_sensors\Parameters`
`DriverBuild, FeatureGets/Sets, ReportsSubmitted/Failed, SubmitAttempts,
ReadyCallbacks, Als/Gyro/Accel/ProxSubmits, LastSetInterval,
FeatAls/Gyro/Accel/Prox, RepAls/Gyro/Accel/Prox`。`scripts/verify_sensors.ps1` 一次跑完 API + 设备 + 电池检查；
`scripts/check_sensors.ps1` 查看 live 进程、日志与电池（records 段仅在可选 `C:\Windows\Temp\readrec.exe` 存在时运行）。

## 已知限制
- ToF 的 `near` 语义按 SSC 响应（1=NEAR）；distance 按 SSC/Android 惯例由
  cm 换算为 mm，accuracy 仅存诊断记录、未映射到 Windows API。
- ALS 色温固定 6500 K。
- 依赖 `mojito_batt` 0.9.0.8 的 GLINK IPCRTR/FastRPC 扩展与
  `\Device\QcomSensorData` 记录缓存；battery repro 已同步 0.9.0.8 源码，
  详见 [`../battery/README.md`](../battery/README.md) §3.5。
- 最终版本的 root 设备安装后可跨重启保留；每次重装会留下 phantom HID
  Sensor 子设备，可用 `pnputil /remove-device <HID\...>` 清理。
