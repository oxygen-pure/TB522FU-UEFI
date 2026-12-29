# 手写笔（Lenovo Tab Pen Pro 2 / Maxeye PARKER-V3）

本目录是 Windows on ARM 手写笔支持的可复现资料：

- `pair/`：配对/解除配对 Windows BLE 设备的最小 C# 工具。笔地址从命令行传入，源码不保存任何设备地址。
- `probe/`：只读探测 i2c11 上的 CPS8601 无线充电芯片（0x41）与 OCH1909 Hall（0x0c），不写外设。
- `ctl/`：CPS8601 控制实验驱动，可发送 Qi FSK 命令 401（唤醒磁吸笔进入 BLE 广播并查询电量/充电）。目前是带诊断字段的实验版本；共享 i2c11 时不要同时调背光，完整产品化（名称 `mojito_pen`、常驻充电遥测、与 `mojito_bl` 串行化）留待后续整理。

## 与 Windows 配对（nxbt 0.2.1 手写笔 shim）

原装笔只发 BLE **扩展广播**，而 Windows 在这条传输上报告
`IsExtendedAdvertisingSupported=False`，并且会先发传统 LE 扫描/广播命令；这会让控制器随后以
`Command Disallowed` 拒绝扩展命令。`nxbt` 0.2.1 增加了一个由注册表开关控制的 shim（细节见
[`../wcn/README.md`](../wcn/README.md) `4.6`）：

1. 通过 `probe`/`ctl` 或已知 Qi 数据得到笔的 6 字节地址（HCI 小端顺序），写入
   `HKLM\SYSTEM\CurrentControlSet\Services\nxbt\Parameters`：
   - `PenLo`（DWORD，前 4 字节小端）、`PenHi`（DWORD，低 2 字节为后 2 字节小端）
   - `PenShim = 1`（DWORD）
   **不要把设备地址提交到仓库。**
2. 让笔贴在磁吸充电位，运行 `ctl` 触发 401 唤醒（或由后续常驻驱动自动做）；笔会开始广播。
3. 用 `pair` 工具配对（本机已安装 .NET 8 SDK 时）：

```powershell
cd repro\woa\stylus\pair
dotnet publish pair.csproj -c Release -r win-arm64 --self-contained true -o out
.\out\pair.exe pair <12位十六进制笔地址>
```

配对使用 `DevicePairingKinds.ConfirmOnly` 自动接受 Just Works，避免无交互会话里默认
`PairAsync` 失败。配对完成后 Windows 会创建：
- `Bluetooth Low Energy GATT compliant HID device` → `HID-compliant mouse` + `HID-compliant consumer control device`；
- BLE 设备节点属性中的电量（`{104EA319-6EE2-4701-BD47-8DDBF425BBE5} 2`，实机 100）；
- `BTHPORT\Parameters\Keys\<adapter>\<笔地址>` 中的 LTK/IRK。

`unpair` 子命令可解除绑定。

## 已知边界

- 开启 `PenShim=1` 时，nxbt 会拦截传统 LE 扫描/广播命令（否则扩展命令会被控制器拒绝），因此
  Windows 在 shim 开启期间只能通过注入的合成广播发现这支笔，**无法发现其他 BLE 外设**；传统
  蓝牙（BR/EDR inquiry）不受影响。设置 `PenShim=0` 并重启蓝牙设备可恢复普通 BLE 扫描，但笔的
  扩展广播/扩展连接 shim 也随之关闭。
- 笔的 HID Report Map 有一个 21-bit 报表（未按字节对齐），Windows HID 校验会拒绝；shim 在
  ATT 响应中补 3 bit padding（`95 03 75 01 81 01` 插在末尾 End Collection 前）。这把 21-bit
  映射成 24-bit，笔实际发送的报表需按 3 字节解析。
- Windows 的 ATT 长读在笔返回 22 字节 Read Response 时会跳到 MTU−1 偏移；shim 双向把
  Exchange MTU Response 强制为 23，使 BLE 长读按 22 字节步进。
- 触摸笔尖/悬停/笔尾由 NT36536 触摸驱动走 HID 笔输入；BLE HID 的 Report ID 2 是笔身触摸膜
  手势（当前上报非标准 Consumer usage 0x0600..0x0624），手势到系统动作的映射和常驻 Qi 充电
  遥测尚未接入控制中心，属于后续工作。
