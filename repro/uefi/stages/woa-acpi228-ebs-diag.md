# acpi228（最终）：EBS 持久诊断探索与当前启动 EBS 诊断

**状态：2027-01-01 实机刷入 `acpi228`（target=1 seq=228 `3d0500e0…`）并启动正常；
当前启动 EBS 诊断变量可读；跨启动持久化在本机 Plan B GPT + UEFI 构建上不可用。**

## 1. 最终实际能力（acpi228）

`EbsMarkerDxe` 在原有 EBS/SVAM 诊断与屏幕色块/文本基础上增加：

- `EbsDiagInit/Write` 通过标准 UEFI 变量（GUID `6D1F8C42-3B7A-4E55-9C0D-2A8E5F71B3D9`，
  与 INF `FILE_GUID` 一致）写入当前启动：
  - `MojitoEbsBoot`：本机无持久 NV，固定为 `1`（本启动序号 fallback）；
  - `MojitoEbsDiag`：ASCII 记录
    `MJEBS1 boot=<n> stage=<n> lay=<old|new|new10248|none> wl=0x... lr=0x...
    ebsc=<calls> ebst=0x<status> sw=... swb=... pf=... pw=... p2=... stub=...
    ac=... am=... ps=... pe=... svc=... svs=... si=... fb=... vb=... w=... h=...
    pitch=...`；
  - `MojitoEbsRaw`：ESP/product-volume 诊断扫描结果
    `stage=<n> sfs=<n>/<status> bio=<n>/<status> wb=<n> m=<F|B|?> load=<status> store=<status> size=<bytes>`；
  - `MojitoEbsPrev`：若找到可写持久存储则放上一轮记录；本机未找到，故为空。
- stage：`1` driver entry/ReadyNotify 初始化、`2` ReadyToBoot、`3` EBS event、
  `4` EBS late probe（`InstallWinloadProbe` 后）；EBS 返回后写 `5` 失败/`6` 成功。
- **屏幕**：原有 ID1/PFR0/PAPI/MB0/MA0/RET 等诊断继续绘制；若加载到上一轮记录，
  在 y=2320 绘制 `PREV ...` 摘要（本机当前无持久记录，未出现）。
- 读取脚本：[`../tools/read_ebsdiag.ps1`](../tools/read_ebsdiag.ps1)
  （需 `SeSystemEnvironmentPrivilege`，SYSTEM/管理员运行）。

当前 `acpi228` 首次启动实测：

```
MojitoEbsBoot: 1 (0x00000001)
MojitoEbsDiag: MJEBS1 boot=1 stage=6 lay=new10248 wl=0x82FB2000 lr=0x82FC97F4
  ebsc=1 ebst=0x0 sw=1 swb=0x82FB2000 pf=0x11 pw=0xAA0803EF p2=0x0 stub=0x2340
  ac=0 am=0 ps=0 pe=0 svc=0 svs=0x0 si=0 fb=0xFC800000 vb=0xD740E800
  w=3840 h=2560 pitch=15360
MojitoEbsRaw: stage=4 sfs=9/0 bio=125/0 wb=0 m=? load=E store=E size=0
```

`stage=6 ebst=0` 证明当前启动完整走过 EBS 钩子/布局识别/probe/返回；
`wf=0/sfs=9/read-only` 表明本机没有可写文件系统或可写 BlockIo 卷。

## 2. 跨启动持久化为何未实现（已实机定位）

按尝试顺序（均实机刷入/回读校验，备份保留在 `private/analysis/`）：

- `acpi222`：首次 `MojitoEbsDiag` 可读；重启后 `Boot` 仍 1、`Prev` 空。
  原因：固件 NV 变量最终依赖 ProductCore `PianoNvFile` 保存到 persist 分区，
  而 B 方案 persist 的 UEFI SimpleFileSystem 为只读（`PianoNvFileStart` 无法提供可写卷）。
- `acpi223/224`：尝试在 ProductCore `PianoNvFile` 的 ExitBootServices 回调强制
  `PianoNvFileSave(TRUE)`；仍无效（persist 只读，且当前构建的 VariableRuntimeDxe
  未打 `prepare_nv_runtime_guard.py` 补丁 `Changes` 不自增）。已回退 ProductCore 修改。
- `acpi225/226`：尝试写 ESP 末尾 64 KiB / product volume SimpleFileSystem 文件
  `\MJEBSDIAG.TXT`；`MojitoEbsRaw` 返回 `sfs=9/0 ... load=E store=E size=0`
  ——9 个 SFS 均为只读，且没有 7–9 MB 可写卷（本机 LUN4 GPT entry 95 为空，
  `PianoUEFI Storage` product volume 未 provision）。
- `acpi227/228`：扩大 BlockIo 句柄扫描缓冲区到 1024 并尝试裸块回退；
  `bio=125/0 wb=0`：125 个 BlockIo 全部 `ReadOnly=TRUE`（原始 UFS BlockIo 由
  `PianoUfsReadOnlyDma` 以 `WriteCallback=NULL` 发布），没有可写卷。

结论：本机当前固件/Plan B GPT 对 UEFI 暴露的所有存储路径均为只读；跨重启持久化需要
另行修改固件存储发布（例如为 ESP/专用保留块增加受控可写 BlockIo）或添加 product
volume GPT entry 95，本轮未做（避免破坏启动/UFS 写安全边界）。

## 3. 指纹与备份（acpi228）

| 产物 | 大小 | sha256 |
|---|---:|---|
| `EbsMarkerDxe.c` | 122,890 B | `91ad42eedcdf2868fe6c65ee07019e560230805adb9869352a006773cb584ddb` |
| `EbsMarkerDxe.inf` | 940 B | `f35b3bd2bc4f3e24b341994cc92cdc3f06024e8763b972886f6692c3f249baee` |
| `read_ebsdiag.ps1` | 3,860 B | `19b7e97337290e28cbb0ccb2c9497c92f783b18b0e1ca6c39242113e03916d84` |
| 候选 FD `fd_acpi228_ebsdiag_bio2.bin` | 3,145,728 B | `e374004cfd98587222494c5d4eadff38b55e8cf5f0bd2b8666ae76b7fe009f9f` |
| 合体 BOOT zero `wrapped_boot_dual2_acpi228_zero.img` | 100,663,296 B | `bba1735de93610ed56ae9a77ec561ce8ddb4e20a0cd7ed295bbfa79b0cc36301` |
| 合体 BOOT target=1 seq=228 | 100,663,296 B | `3d0500e0a6ef6647f34c18396734b573953447b5a15458ce5bec426c9b38e885` |
| 写入前备份 `before_acpi228_boot_a.img`（acpi227） | 100,663,296 B | `fe5ab9a96ba390e84a4446bfd348e01a6fb7a742ed756dd7d811ad8c135822a8` |

B 方案 `prober-0` payload 继续使用 `app_payload_b.bin`（26,828,864 B
`a8c0c013…`）；候选镜像需带 `--app private/woa/full_cleanroom_20261224_b/work/app_payload_b.bin`。

## 4. 构建与刷写（复现）

```bash
SUN=/path/YARP/sources/uefi_ref/Project-SunUEFI
MU=$SUN/upstream/Mu-Silicium
export PATH=$SUN/build/host-tools/usr/bin:$SUN/.venv/bin:$PATH
cd "$MU/Platforms/Xiaomi/mojitoProductPkg" && "$SUN/.venv/bin/python" DeviceBuild.py build
cd /path/YARP
MOJITO_TOOLCHAIN=$SUN/build/host-tools/usr/bin \
  python3 tools/mojito_boot_combined.py \
  --fd private/analysis/fd_acpi228_ebsdiag_bio2.bin \
  --app private/woa/full_cleanroom_20261224_b/work/app_payload_b.bin \
  --out private/analysis/wrapped_boot_dual2_acpi228_zero.img
# 请求页偏移 37556224 写 "MOJREQ1\0" + target=1 + seq=228 -> target1 镜像
tools/edl.sh r boot_a /abs/private/analysis/before_acpi228_boot_a.img --lun=4
tools/edl.sh w boot_a /abs/private/analysis/wrapped_boot_dual2_acpi228_target1.img --lun=4
tools/edl.sh r boot_a /tmp/verify.img --lun=4 && sha256sum /tmp/verify.img   # 3d0500e0…
tools/edl.sh reset
```

Windows 内 `powershell -NoProfile -ExecutionPolicy Bypass -File C:\Windows\Temp\read_ebsdiag.ps1`
可读 `MojitoEbsBoot/Diag/Prev/Raw`。

## 5. 边界

- `acpi228` 只改 `EbsMarkerDxe`（另在 INF 增加 FileInfo/FileSystemInfo GUID 引用）；
  ACPI/显示/驱动栈不变。
- `MojitoEbsBoot` 在本机无跨启动意义（固定 1）；`MojitoEbsPrev`/`PREV` 在本机不产生；
  此前 `acpi222` 文档中“跨启动持久化/Prev”能力在本机只能作为未启用路径。
- 未加入签名式 winload 布局自动识别；仍为三套 `WL_LAYOUT` 硬编码。
