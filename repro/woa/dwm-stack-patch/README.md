# DWM `0xc00000fd` stack overflow fix（dwmredir 线程栈补丁）

**状态：根因已定位并在 device 上验证修复（2026-12-28）。** 修复对象是
Windows 11 26H2 build 26300 ARM64 的系统文件 `C:\Windows\System32\dwmredir.dll`
（10.0.26100.1，218,112 B）。此补丁不是驱动，不修改 UEFI/内核；Windows
更新可能覆盖 `dwmredir.dll`，更新后需重新核对指纹并按本文重打。

## 现象

老毛病：`dwm.exe` 在开机/登录/锁屏或桌面空闲时随机崩溃，事件日志为
`Application Error` / WER `APPCRASH dwm.exe`，异常码 `0xc00000fd`
（`STATUS_STACK_OVERFLOW`），故障模块 `ntdll.dll`，不同次崩溃的偏移变化
（`0x2cc6c/0x8b46c/0x8ef08/0x90af8/0x9163c/0x94f9c/0x95b84/0x97b94…`）。
多数时候 Windows 自动重启 DWM 后桌面恢复；若发生在启动/锁屏阶段，可能黑屏
或卡在徽标。

## 根因（minidump 证据）

WER 在 `C:\ProgramData\Microsoft\Windows\WER\Temp` 留下的两个 DWM minidump
（2026-12-28 14:05:15、15:09:46）以及 LocalDumps 全内存 dump（15:51:04）
给出同一调用链和栈溢出线程：

- 崩溃线程是 **DWM LPC Port Thread**（TEB `StackBase-StackLimit` 仅
  `0x1f000` ≈ 124 KiB；该线程在 `dwmredir.dll` 的 `DwmRegisterWindowNotificationHandlerEx`
  附近创建：`CreateThread(NULL, 0x20000, ..., STACK_SIZE_PARAM_IS_A_RESERVATION)`）。
- 调用链：
  `DWM LPC Port Thread (dwmredir.dll)` → `uDWM.dll` → `dcomp.dll` → `d2d1.dll`
  → `d3d11.dll` → `a830_umd_arm64.dll+0xc7d34`（Adreno D3D11 UMD）
  → `vulkan_freedreno.dll+0x1cfa4c`（RVA `0x1cf9c8` 函数）→ `ucrtbase!_malloc_base`
  → `ntdll!RtlAllocateHeap` → 内部 ntdll 调用 → 下一个函数序言
  `stp x19,x20,[sp,#-0x40]!` 触碰未提交栈页，触发 `0xc00000fd`。
- `vulkan_freedreno.dll` RVA `0x1cf9c8` 函数序言：
  ```asm
  mov  x15, #0x11a0
  bl   __chkstk probe
  sub  sp, sp, x15, lsl #4     ; 0x11a0 << 4 = 0x11a00 = 72,192 B
  ```
  单帧就要约 70.5 KiB 栈；在 DWM 已有的 ~30 KiB 调用栈上叠加，超过 DWM LPC Port
  Thread 的 128 KiB 预留栈，导致 malloc 内部下一帧溢出。
- 该 `vulkan_freedreno.dll` 随 `qcom_gpu` DriverStore 包安装，由 D3D11 UMD
  调用做 shader 编译；不是 `dwm.exe` 自身递归。

## 修复

把 `dwmredir.dll` 创建 DWM LPC Port Thread 时的栈预留从 `0x20000`（128 KiB）
改为 `0x100000`（1 MiB）。单条 ARM64 指令补丁：

- 文件 RVA：`0x28648`（文件偏移 `0x27a48`）
- 原指令：`41 00 a0 d2` = `mov x1, #0x20000`
- 新指令：`01 02 a0 d2` = `mov x1, #0x100000`
- 原版 SHA-256：`77b03cf28f83b95d6a98771f074f76dbf30888ce8ce0e8a4a45829485be5792b`
- 补丁版 SHA-256：`e1c06362dbb3ac0e9fc9d64ffed35bcf1bf86408ea5b33bcb2da478777e0f67a`

本目录文件：

| 文件 | 说明 |
|---|---|
| `patch_dwmredir.py` | 主机 Linux/Python 用：校验原版指纹并生成补丁版 `dwmredir.dll` |
| `install_dwm_patch.ps1` | 设备 Windows 用：`-Auto` 设备端自补丁 / `-Patched` 安装 / `-Rollback` 回滚；校验哈希、备份、修复 ACL、两段式 pending rename |

### cleanroom 自动化（2026-12-28 起）

`repro/woa/build_all.sh` 会把本目录的 `install_dwm_patch.ps1` 复制到
`deploy/scripts/`；`cleanroom-26300/src/configure_cleanroom.ps1` 在最后自动调用：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File C:\Windows\Temp\deploy\scripts\install_dwm_patch.ps1 -Auto
```

`-Auto` 在设备上直接读取 `C:\Windows\System32\dwmredir.dll`，校验原版
SHA-256（`77b03cf2…`）后把偏移 `0x27A48` 的 `41 00 A0 D2` 改成
`01 02 A0 D2`，验证补丁版 SHA-256（`e1c06362…`），再备份、套 ACL、写两段式
pending rename；**重启后生效**。已打过补丁时幂等退出；遇到未知哈希（如
Windows 更新换了 `dwmredir.dll`）会拒绝修改并让 `configure_cleanroom.ps1`
记录 WARN。`configure_cleanroom.ps1 -SkipDwmPatch` 可关闭。
`check_cleanroom.ps1` 会输出 `dwmredir.dll sha256=... state=PATCHED/UNPATCHED/UNKNOWN`。

### 手动安装步骤（实机已验证）

1. 从设备取原版 `C:\Windows\System32\dwmredir.dll`，在主机生成补丁版：
   ```bash
   python3 repro/woa/dwm-stack-patch/patch_dwmredir.py dwmredir.dll dwmredir_patched.dll
   ```
   把 `dwmredir_patched.dll` 放到设备 `C:\Windows\Temp\dwmredir_patched.dll`。
2. 在设备上以管理员/SYSTEM 运行：
   ```powershell
   powershell -NoProfile -ExecutionPolicy Bypass -File install_dwm_patch.ps1 -Patched C:\Windows\Temp\dwmredir_patched.dll
   ```
   脚本会保存原版到 `C:\ProgramData\MojitoDiag\backup\dwmredir.dll.orig`，
   给工作副本套用 `dwmcore.dll` 的 ACL（保证 `Users` / `ALL APPLICATION PACKAGES`
   可读），并额外授予 `SYSTEM:F`，再写两段式
   `PendingFileRenameOperations`：旧文件→`C:\Windows\System32\dwmredir.dll.wrpbak`，
   新文件→`C:\Windows\System32\dwmredir.dll`。
3. 重启设备。验证：
   - `C:\Windows\System32\dwmredir.dll` SHA-256 为 `e1c06362…`；
   - `dwm.exe`/`explorer.exe` 正常运行，事件日志无新的 `dwm.exe c00000fd`；
   - 部署时生成的 `dwmredir.dll.wrpbak` 为原版；清理后备份保留在
     `C:\ProgramData\MojitoDiag\backup\dwmredir.dll.orig`。

### 关键坑（本次调试记录）

- **不能只写一对替换操作覆盖已存在的目标**：`PendingFileRenameOperations` 对
  “新文件→已存在的目标”不会覆盖；必须先 `旧→.wrpbak`，再 `新→目标` 两段式。
- **不能丢失系统文件 ACL**：第一次成功替换时新文件继承了 `Temp` 的 ACL，缺少
  `Users` / `ALL APPLICATION PACKAGES:(RX)`，`dwm.exe` 启动时报
  `0xc0000022`（STATUS_ACCESS_DENIED），屏幕黑（有背光）且无 DWM/explorer。
  重做时把 `dwmcore.dll` ACL 完整套到工作副本，再授予 `SYSTEM:F` 让 SMSS
  可以执行 pending rename。
- **不要动亮度**：调试过程中 `WmiMonitorBrightness.CurrentBrightness` 在本机
  回读为 0，但实际亮度可正常由用户设为约 40%；不要把该 0 当作真实亮度，更不要
  擅自设 100 覆盖用户设置。

### 回滚

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File install_dwm_patch.ps1 -Rollback
```

然后重启；或把 `C:\ProgramData\MojitoDiag\backup\dwmredir.dll.orig` 配合
正确 ACL 恢复到 `System32\dwmredir.dll` 并重启。回滚对象哈希应为
`77b03cf2…`。

## 验证记录（2026-12-28）

- 补丁前事件日志当天有 18 次 `dwm.exe 0xc00000fd`，最近崩溃 16:24:09；
  打补丁后两次完整重启（16:29、16:48）均正常启动 DWM，至 16:53 累计
  约 20 分钟无新 DWM 崩溃。
- 补丁版 `dwmredir.dll` 哈希 `e1c06362…`、`.wrpbak` 原版哈希 `77b03cf2…`；
  `explorer`、DWM、MojitoLink 正常；

> 注意：这是针对 **Windows 10.0.26100/26300 ARM64 build `dwmredir.dll`
> 10.0.26100.1** 的精确补丁；系统更新更换该 DLL 后 `-Auto` 会检测到未知
> 哈希并拒绝修改，需重新定位 `CreateThread` 的 `0x20000` 立即数，不能盲目
> 复用偏移。
