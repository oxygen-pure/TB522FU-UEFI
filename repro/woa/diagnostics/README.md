# Boot / restart / link evidence capture (`MojitoBootWatch`)

Purpose: collect evidence for two still-open startup symptoms on TB522FU:

1. **Restart / boot spinner**: Windows restarts and stays on the spinning
   screen; the user has to force-off (combo key) and the next boot logs
   Kernel-Power 41 (`BugcheckCode=0`, no minidump) + EventLog 6008.
2. **PC link not enumerating after boot/restart**: `1209:8752` is missing or
   half-enumerated until a manual device restart / control-center action.

The 2026-12-31 14:02 capture (`private/woa/diag_reboot/`) showed a restart
requested by `shutdown.exe` (`1074` -> `6006`) followed by two Kernel-Power
41 events (`Checkpoint=8`, then `0`) and three boot attempts before Windows
came up; Fast Startup was later disabled (`HiberbootEnabled=0`) and fixed
fake shutdown, but ordinary-restart reliability and link enumeration after
boot still need evidence from the next occurrence. No firmware change or
9008 is required for this collector.

## What it does

`boot_watch.ps1` is registered as the SYSTEM AtStartup scheduled task
`MojitoBootWatch` by `configure_cleanroom.ps1` (opt out with
`-SkipBootWatch`). It is read-only:

- takes a full snapshot at startup and a second one after 240 s;
- samples link/USB/desktop state every 5 s into `timeline.txt`;
- stores the newest 12 boot folders under
  `C:\ProgramData\MojitoDiag\boot\boots\<boot-time>`.

Files per boot snapshot (`-boot` and `-end` suffixes; `ebs.txt`, `timeline.txt` and
`history.log` are shared/single files):

| File | Content |
| --- | --- |
| `system-*.txt` | boot time/uptime, battery, video mode, Fast Startup/CrashControl/pending reboot, service states, processes (dwm/explorer/LogonUI/mojito_link), RoleSwitchMode + MojitoLink registry, UCSI fields, BCD, task states, Minidump/MEMORY.DMP/LiveKernelReports listing |
| `events-*.txt` | all System events from 30 min before boot to snapshot time; structured `DATA:` for 41/42/107/109/1001/6008/6009/6005/6006/1074 |
| `history-events-*.txt` | last 72 h of shutdown/crash Event IDs with structured data (shows 41/6008 and prior shutdown path across boots) |
| `diagperf-*.txt` | `Microsoft-Windows-Diagnostics-Performance/Operational` boot/performance events from last 48 h |
| `app-errors-*.txt` | Application error/WER 1000/1001/1002 events from last 24 h (WER may flush stale reports after boot) |
| `pnp-*.txt` / `pnp-bad-*.txt` | USB/URS/UFN/WLAN/GPU/touch/disk PnP devices and any non-OK present device |
| `link-*.txt` | MojitoLink log tail (400 lines) + `usb_role_status.ps1` output (embedded in `link-*.txt`, not a separate file) |
| `wlan-*.txt` | `qcom_wlan\Diag` bounded-stop markers + WLAN adapter state |
| `ebs.txt` | current-boot `MojitoEbsBoot/Diag/Prev/Raw` (if `read_ebsdiag.ps1` is staged) |
| `ntbtlog-*.txt` | tail of `C:\Windows\Ntbtlog.txt` if boot logging is enabled |
| `timeline.txt` | 5 s samples: uptime, role, service, URS/UFN PnP, desktop processes, link log size/last line |

`C:\ProgramData\MojitoDiag\boot\history.log` is the cross-boot index of
watch starts/ends. All files stay on-device under `ProgramData` until copied;
they are diagnostics and may contain device instance IDs (treat as private,
do not commit logs).

## Install / validate on device

`configure_cleanroom.ps1` copies `boot_watch.ps1`, `read_ebsdiag.ps1` (from
`repro/uefi/tools/`) and `usb_role_status.ps1` (from `repro/woa/usbc/scripts/`)
into `C:\ProgramData\MojitoDiag\boot\` and registers `MojitoBootWatch`.
`build_all.sh` stages `boot_watch.ps1`, `read_ebsdiag.ps1` and
`usb_role_status.ps1` into `deploy/scripts/`.

Manual deployment on an existing device (no reboot required):

```powershell
# upload boot_watch.ps1, read_ebsdiag.ps1, usb_role_status.ps1 to
# C:\ProgramData\MojitoDiag\boot\ first, then:
powershell -NoProfile -ExecutionPolicy Bypass -File C:\ProgramData\MojitoDiag\boot\boot_watch.ps1 -CollectOnly
# validate syntax/run, then register the startup task:
$d='C:\ProgramData\MojitoDiag\boot\boot_watch.ps1'
$act=New-ScheduledTaskAction -Execute 'powershell.exe' -Argument ('-WindowStyle Hidden -NoProfile -ExecutionPolicy Bypass -File "'+$d+'"')
$trg=New-ScheduledTaskTrigger -AtStartup
$prn=New-ScheduledTaskPrincipal -UserId 'SYSTEM' -LogonType ServiceAccount -RunLevel Highest
$set=New-ScheduledTaskSettingsSet -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries -StartWhenAvailable -ExecutionTimeLimit (New-TimeSpan -Minutes 10) -MultipleInstances IgnoreNew
Register-ScheduledTask -TaskName 'MojitoBootWatch' -Action $act -Trigger $trg -Principal $prn -Settings $set -Description 'TB522FU boot/restart/link evidence capture' -Force
```

Test flow once the device is online:

1. `-CollectOnly` run: confirm folder under `boots\manual-*` and `ebs.txt`
   reads stage=6; verify the USB role section is populated in `link-boot.txt`.
2. Trigger one ordinary restart (`shutdown /r /t 0`); after boot, inspect
   `boots\<boot-time>\` and `history.log`. Verify clean path
   `1074 -> 6006 -> 109 -> Kernel-General 13 -> next boot 6009`; if it fails,
   the next successful boot's `history-events-end.txt` and `events-end.txt`
   will contain the failed boot's Kernel-Boot/41/6008 timestamps.
3. If the spinner recurs and needs a driver-level trace, optionally enable
   Windows boot logging before the test:
   `bcdedit /set {current} bootlog Yes` (revert with `... bootlog No`).
   The collector copies `C:\Windows\Ntbtlog.txt` to `ntbtlog-*.txt`.
   **Author device state (2027-01-01):** `bootlog Yes` is currently enabled
   (`bcdedit /set {current} bootlog Yes` succeeded; BCD backup saved at
   `C:\ProgramData\MojitoDiag\boot\bcd_backup_20270101-205142.bcd`,
   32,768 B). Takes effect on the next restart.

## How to read a failure

- **No new boot folder + old `history.log` + 41/6008 in System log after next
  boot**: Windows failed before Task Scheduler / services start (boot loader or
  early kernel/driver phase), or was force-off during spinner before the task
  ran. Check `history-events-end.txt` Event 41 structured fields
  (`Checkpoint`, `BootAppStatus`, `SleepInProgress`) and Kernel-Boot events.
- **Boot folder exists, timeline shows no `explorer=1` / no `dwm=1`**:
  Windows kernel started but user session / desktop did not come up; compare
  `diagperf`, `pnp-bad`, and `events` around the hang timestamp.
- **Desktop up but host link missing**: inspect `timeline.txt` transitions of
  `role`, `svc`, `urs=`, `fn=[...]`, and `linklog{}`. Old service restart
  entries (`restart URS`) are absent since MojitoLink 1b845590; if the log
  shows `interface found -> activated -> rx err=170` with no host
  configuration, the device side is waiting for the host; if `interface
  missing; waiting`, URS/DWC3 state is wrong. `link-end.txt` includes
  RoleSwitchMode (`1=host`, `2=function`) and UFN PnP state.
- **EBS/UEFI handoff**: `ebs.txt` has the current boot's `stage`/`ebst`/
  `layout`; if boot dies before Windows, only the UEFI screen diagnostics and
  EBS values on the failed boot are available (persistence is impossible on
  this machine; see `repro/uefi/stages/woa-acpi228-ebs-diag.md`).

## Notes / limits

- Collector does not change USB role, services, drivers, brightness, BCD or
  power state. Fast Startup fix (`HiberbootEnabled=0`) is applied separately
  by `configure_cleanroom.ps1`; see `docs/WOA-进展.md` 2027-01-01.
- `Get-PnpDevice` / WMI queries at startup are read-only but add a few
  seconds of background work for 240 s after each boot; task has a 10 min
  execution limit and `MultipleInstances=IgnoreNew`.
- Do not put serial numbers, MAC addresses, or raw logs from this folder in
  public commits; keep them under `private/` on the host.
