# acpi230：攻坚 4 —— GPU/ADSP/显示所有权迁回 Windows 驱动

_2027-01-02 实机验证（acpi229 基线 + HT4 增量）。_
> 后续 acpi232/seq=232 在此基线上仅增加 KEY0 `_CRS`（`0x0C400000/0x3000`、
> `0x0C42D000/0x1000`、`0x0C440000/0x8000`）；FD `57e3826e…`、target1
> `7b95755c…`，已 EDL 刷写并用 `pnputil /enum-devices /resources` 验证。

## 1. 目标与范围

把此前由 UEFI 预初始化的状态迁回 Windows 驱动：

- GPU ZAP PAS/PIL 认证从 UEFI `MojitoGpuInit` 移到 `qcom_gpu` KMD；
- ADSP 68 文件 PAS/PIL 加载从 UEFI `MojitoAdspInit` 移到 `mojito_batt`；
- 144 Hz 显示时序不再由 UEFI `MojitoDisplayTimingInit` 提前写入，由 Windows KMD
  在 DPU 初始化和原生模式切换时拥有；
- DWC3 仍保留 UEFI 设备态交接（见 §5 失败试验）；
- Hibernate/S4 resume 重新初始化路径尚未实现（见 §6）。

## 2. 改动

### UEFI（产品树）

- `AcpiTables/Dsdt.asl`：`GPU0` 改为静态设备（`HMRG0830`，7 个 GIC 中断
  与 `0x03D00000/0x000E0000`，与 `MojitoGpuSsdt.asl` 相同）；不再依赖 ZAP
  成功后动态安装 SSDT。
- `patches/woa-win-firmware-prepareboot.patch`：应用后从
  `PianoProductCore.c` 移除早期 `MojitoGpuInit()`/`MojitoAdspInit()`，
  `PianoUsbControllerServicePrepareBoot()` 不再调用二者，并移除
  `MojitoDisplayTimingInit()` 调用；Linux 路径保持 carveout 不动。
- `MojitoGpuInit.c`、`MojitoAdspInit.c`、`MojitoDisplayTiming.c` 仍保留在源码
  快照/构建中但不再有调用点（历史/诊断参考）。

### Windows GPU（`repro/woa/gpu/v3`）

- `mojito_v3_kmd.patch` 新增 `mojito_zap.c`：读取
  `\SystemRoot\System32\drivers\gen80000_zap.mbn`（回退
  `\SystemRoot\System32\drivers\qcom-gpu\gen80000_zap.mbn`），ELF32 MDT
  校验、连续非缓存 metadata 页（清零）、GPU PAS ID 13
  `PAS_INIT_IMAGE → PAS_MEM_SETUP → 分段写入 0x9B09A000/0x2000 →
  PAS_AUTH_AND_RESET`，结果写 `ErhaiGpuZapDiag`（144 B，含
  `Stage/Status/Retries/Cpu/LastToken`）。
- `miniport.c`：`A830MojitoGpuZapLoad()` 在 `GpuMultimediaPower(TRUE)` 和
  `GpuPower(TRUE)` 之后、`GpuStart()` 之前调用；失败返回错误（不启动未认证
  GPU）。
- `build_v3_kmd.sh`：新增干净 SMC helper `MojitoZapSmc`（不触碰 x18）；
  默认版本 `27.1.2.8`。
- 关键实机约束：
  - TZ PAS/PIL 的 `a0=1` 重试必须**绑定当前 CPU**（`KeSetSystemAffinityThreadEx`），
    否则线程跨核迁移会导致重试数从 1 暴涨到 10 万+并失败；
  - 使用不带 `mrs x18,tpidr_el1` 副作用的 `MojitoZapSmc`；
  - metadata 必须清零；ZAP 认证前要先 `GpuPower(TRUE)`（否则 `PAS_INIT_IMAGE`
    返回错误）。
- `dpu.c`：`A830DpuInitialize()` 在 DPU 启动成功后对 mojito 面板调用
  `MojitoApplyTiming(d, A830RefreshRate(a))`（144 Hz）并同步 Period/Sync/Auto。
- 指纹（27.1.2.8）：unsigned `5fceda18…`，signed `.sys` `0a6f6110…`，
  `.inf` `56a43e0d…`，`vpu35_4v.mbn` 本机原厂 `58202226…`。

### Windows ADSP / 电池（`repro/woa/battery/src`）

- 新增 `mojito_adsp.c`、`mojito_adsp.h`、`mojito_adsp_smc.S`：
  - 读取 `\SystemRoot\System32\drivers\mojito_adsp\` 下本机原厂 68 文件；
  - DTB（PAS `0x24`，`0x9ED80000/0x80000`）→ Main（PAS `1`，
    `0x9EE00000/0x5600000`），`PAS_INIT_IMAGE → PAS_MEM_SETUP`（relocatable）
    →逐段复制 `bNN`、清零 BSS → `PAS_AUTH_AND_RESET`；
  - metadata 页分配后清零；SMC 重试最多 1,000,000 次并按当前 CPU 绑核
    （`KeSetSystemAffinityThreadEx`）；结果写 `Services\mojito_batt\Parameters\AdspLoadDiag`
    （280 B，含 Dtb/Main 的 Retries/CPU/LastToken/SMC/TZ 状态）。
- `mojito_batt.c`：在 `IRP_MN_START_DEVICE` 中、创建 worker 线程前调用
  `MojitoAdspLoad()`（不得放到 worker 线程：0.9.2.2 曾因此触发
  `DRIVER_IRQL_NOT_LESS_OR_EQUAL 0xD1`）。
- 版本 `0.9.2.4`（`DriverBuild=0x0924`，`mojito_batt_0924.sys` `92fca85e…`，
  `.inf` `3fbb080d…`）；cleanroom 从 `deploy/firmware/mojito_adsp/` 复制
  68 个文件到 `System32\drivers\mojito_adsp`。

### 清理/复现脚本

- `repro/woa/cleanroom-26300/src/stage_external.sh` 新增 `--adsp-fw <dir>`
  （校验 68 文件并复制到 `deploy/firmware/mojito_adsp`）；
  `--gpu-fw` 现必须包含原厂签名 `gen80000_zap.mbn`（拒绝 Erhai 版
  `c67fa4d6…`），并覆盖 `pkg_gpu/gen80000_zap.mbn`。
- `install_all.ps1` 的 `Copy-Firmware` 增加 `mojito_adsp → mojito_adsp`。

## 3. 指纹与设备状态（2027-01-02）

| 产物/服务 | 值 |
|---|---|
| UEFI seq=230 FD | 3,145,728 B `38a1b95dee73d9f07a1fdfb8ee6e24d5faeaa42beb813336926416ef33c65d4a` |
| 合体 BOOT target=1 seq=230 | 100,663,296 B `c2f1a97e7b4d9338d8114339d560262001842bf8a93b47bfab138fbd4c995561` |
| 合体 BOOT zero | `50d569d96d09e471bbca9833f3c3042197dbbbd85b74fb9e7aaaf5b6b1520f0b` |
| 前版本 acpi229 target=1 备份 | `83cdda43b08aa8beb1ae9eada6315eecdd4c128f066de55247ec57f0eff3cfb9` |
| GPU 当前 | `qcom_gpu 27.1.2.8`（PnP OK、Running、`Win32_VideoController` 3840×2560@144） |
| ADSP/电池当前 | `mojito_batt 0.9.2.4`（PnP OK、Running、`AdspLoadStatus=0`、电池实时充电） |
| 当前显示 | 3840×2560@144 Hz（原生模式持久化） |

实机验证：

- **GPU ZAP**：`ErhaiGpuZapDiag` Stage=7 Status=0，`Retries=1`，`ErhaiGpuStartDiag`
  stage 10/status 0；GPU0 PnP OK。
- **ADSP**：`AdspLoadStatus=0`，`AdspLoadDiag` Stage=7，DTB Retries=1、
  Main Retries≈89（绑核后；未绑核时曾 18,000+/200,000+ 次失败），电池
  充电与容量实时更新。
- **显示**：`test_native_refresh.ps1 -List` 列出 `144/120/90/60/30`；
  `-Rate 144` 返回 `rc=0 persist=True AFTER=3840x2560@144`；重启后保持 144。
- **S0ix**：用户短按电源熄屏/亮屏，Event 506 `11:03:51` → 507 `11:04:33`
  （约 42 s）；唤醒后 GPU ZAP Stage 7、ADSP `AdspLoadStatus=0`、144 Hz、
  电池/设备/`mojito-link` 全部正常。

## 4. 刷写/回退

```bash
# 备份/写入（boot_a 在 LUN4）
tools/edl.sh r boot_a private/analysis/ht4_20270102/backup/before_dwc3_boot_a.img --lun=4
tools/edl.sh w boot_a private/analysis/ht4_20270102/wrapped_boot_dual2_ht4_target1.img --lun=4
tools/edl.sh r boot_a /tmp/verify.img --lun=4 && sha256sum /tmp/verify.img
tools/edl.sh reset
```

回退顺序：
1. 当前 seq=230：`private/analysis/ht4_20270102/wrapped_boot_dual2_ht4_target1.img`
   （`c2f1a97e…`）
2. 更早 acpi229：`private/analysis/ht4_20270102/backup/before_ht4_boot_a.img`
   （`83cdda43…`）

## 5. DWC3 试验（未采用）

曾构建 `repro/uefi/patches` 外的试验补丁（现在保存在
`private/analysis/ht4_20270102/experiments/woa-ht4-dwc3-stop.patch`）：
在 Windows `PrepareBoot` 路径调用 `PianoDwc3ServiceStop(EFI_SUCCESS)` 干净
停止 DWC3 device service（保留时钟/PHY，EBS 仍切 SMMU identity），生成
FD `0030733b…` / target1 seq=231 `87097412…` 并刷机验证。结果是 Windows
能多次进入桌面但 `1209:8752` link 始终不建立；Windows inbox
`urssynopsys/ufxsynopsys` 不会重新初始化被 halt 的 DWC3 控制器，依赖
UEFI 保留的控制器状态。已回退 `boot_a` 到 seq=230（回读校验一致），
仓库 UEFI 源码恢复为保留交接分支；DWC3 完整迁移仍需 Windows 侧
DWC3/PHY 驱动或更轻的 handoff，未在本次完成。

## 6. 已知边界/未完成

- **Hibernate/S4**：当前设备无 `hiberfil.sys`（测试后已 `powercfg /h off`
  恢复）；GPU/ADSP/显示驱动没有 S4 resume 的重新初始化路径，直接休眠恢复
  可能黑屏/link 丢失，未验证；`SetSuspendState` 仍不要用于测 Modern Standby。
- **DWC3**：UEFI 仍保留 DWC3 device 状态到 EBS（见 §5 失败原因）。
- **显示默认档位**：UEFI 144 Hz 时序移除后，Windows 全新/首次安装首次启动
  可能默认 60 Hz；用 `test_native_refresh.ps1 -Rate 144`（或控制中心/原生
  设置）切到 144 后持久化；`BaseRefreshRate` 覆盖问题按 HT2 处理。
- **GPU 驱动包**：`qcom_gpu 27.1.2.8` 使用 `oem97.inf`，`Firmware.Files`
  和 cleanroom 全新重跑仍按 HT2 处理；GPU 在线 `pnputil /install` 可能
  短暂黑屏/丢失 link，更新后正常重启恢复。
- **ADSP 固件/DWC3/GPU ZAP** 都需要复现者自备本机原厂固件（不随仓库分发）。
