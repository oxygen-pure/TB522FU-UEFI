# mojito_pen（CPS8601 磁吸充电 / 笔在位遥测驱动）

`mojito_pen.sys` 是常驻内核驱动，替代实验性的 `ctl/`：

- 通过 i2c11（GPIO12 SDA / GPIO13 SCL，bit-bang，CPS8601 @0x41）读取中断状态；
  收到笔的 Qi ASK（INT bit5）时发送 Lenovo FSK 401（`20 04 01 01`）唤醒笔的
  BLE 广播，并读取 `0x40` 起的 9 字节 Qi 包：
  - `0x85`：[pen_type, MAC 6 字节逆序, soc]
  - `0x84` 子类型 2：[charging_status, pen_type, soc]
    （charging_status 1=充电中 2=已满 3/4=高低温停充 5=电量过低 0=未充电）
- 通过 i2c11 @0x0c 初始化并轮询 OCH1909 Hall（寄存器 0x14）：只有 Hall 检测到
  笔磁吸就位时才给 CPS8601 上电（GPIO127 boost / GPIO129 en）；笔离开后立即断电，
  不在磁吸位时不驱动线圈。Hall 数值范围沿用原厂 `dhall_och1909.ko` 的 NEAR 判定。
- 向 `HKLM\SYSTEM\CurrentControlSet\Services\mojito_pen\Status` 写入：
  `Present` / `Docked` / `Charging` / `Soc` / `ChargeState` / `PenType` /
  `QiSeen` / `FskSent` / `Polls` / `I2cErrors` / `LastStatus` / `LastPkt` /
  `HallNear` / `HallRaw` 等；不删除同键下 `MojitoPen` 助手写的 `Gesture*` 值。
  `Mojito 控制中心` 手写笔页的“磁吸充电”卡片直接读取这些值。
- **标准控制设备（2027-01-02 标准化第 2 项）**：创建 WDM 控制设备
  `\Device\MojitoPen` + `\DosDevices\MojitoPen`（`\\.\MojitoPen`，共享 ABI 头
  `repro/woa/include/mojito_pen_api.h`）：
  - `IOCTL_MOJITO_PEN_QUERY`（`0x222500`，METHOD_BUFFERED）：返回
    `MOJITO_PEN_QUERY`（144 B：`Present`/`Docked`/`Charging`/`Soc`/`ChargeState`/
    `PenType`/`HallNear`/`HallRaw`/`Polls`/`I2cErrors`/`HidActivity`/
    `HidActivityTime`/`SemValid`/`ControlQueries`/`ControlActivityCalls` 等）；
  - `IOCTL_MOJITO_PEN_ACTIVITY`（`0x222504`）：递增 `HidActivity`、更新时间并
    镜像回 `Status`，供 `MojitoPen` 助手在触膜活动时调用；
  - `MojitoRefreshApply` 优先通过 `QUERY` 读取 `HallNear`/`HidActivity`（旧注册表
    回退）；`MojitoPen` 助手优先 `ACTIVITY` IOCTL（旧注册表回退）。
  - 2027-01-02 新构建 `mojito_pen.sys` 24,600 B `1b5917ea…`（增加 `IRP_MJ_SHUTDOWN` 关机清理：停止 worker、关 CPS 电源、恢复 GPIO127/129 与 i2c11 引脚并写回 Status；旧 23,576 B `8de83091…`；更旧 21,016 B
    `8ec9c3c6…`/`8d94060d…`）；live `sc stop/start` 实测 `QUERY`/`ACTIVITY`、`IRP_MJ_SHUTDOWN` 已注册（下次关机/重启验证）、
    `ControlQueries` 随 refresh helper 轮询增长、`ControlActivityCalls=1` 且
    registry `HidActivity=1` 镜像、`HallNear/Docked/Present=1`、`Soc=100`、
    `I2cErrors=0`、`SemValid=1`。
- i2c11 与 `mojito_bl` 共享：驱动获取命名信号量
  `\BaseNamedObjects\MojitoI2c11`（先 `ZwCreateSemaphore` + `OBJ_OPENIF`，
  已存在则打开；状态写 `SemValid`/`SemTimeouts`），`mojito_bl` 使用同名信号量
  （首次 `BusLock` 懒创建 + PASSIVE 重试线程，状态 `SemValid/SemAttempts/
  SemTimeouts`）；每次事务前还检查 SDA/SCL 空闲。2026-12-30 修复了 pen 驱动
  `ZwCreateSemaphore` 未加 `OBJ_OPENIF` 导致打开已存在信号量失败、退化为不
  加锁轮询的问题（新构建 `8d94060d…`，21,016 B；源 `efa2ee3e…`）。设备实测
  `SemValid=1`；人工占锁会阻塞 `mojito_bl` IOCTL 并使 pen `SemTimeouts` 增加；
  原生 120↔144 切换期间 `I2cErrors`/`SecondaryErrors` 不再增长，双 KTZ8869
  亮度一致。
- **笔端唤醒**：2026-12-31 实测笔在磁吸外偶发无笔帧时，触摸驱动已 arm
  （`PenWant=1`、`PenEnableStatus=256`、`PenScanStatus=256`、`FwRec=0`）、
  系统/硬件 120；停掉 `MojitoRefreshApply` 冻结所有软件状态不变，仅把笔放回
  磁吸约 2 s 再拿起即恢复写字 → 该现象属笔端磁吸唤醒/复位，不是刷新率或触摸
  pen 引擎命令问题。

## 构建

```bash
bash repro/woa/stylus/pen/src/build.sh <YARP_ROOT> <OUT_DIR>
# 产物: <OUT_DIR>/mojito_pen.sys
```

## 安装 / 启动

驱动是签名内核服务，建议 `start= demand`，由登录后的 `MojitoPen` 助手自动
`StartService("mojito_pen")`（避免与开机早期背光初始化争用 i2c11）：

```powershell
Copy-Item mojito_pen.sys C:\Windows\System32\drivers\mojito_pen.sys -Force
sc.exe create mojito_pen type= kernel start= demand binPath= '\??\C:\Windows\System32\drivers\mojito_pen.sys'
sc.exe start mojito_pen
```

停止/卸载：`sc.exe stop mojito_pen`（驱动会关闭 CPS 电源、恢复 GPIO127/129 与
i2c11 引脚并清空 Present/Docked）。
