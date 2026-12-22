# Mojito 充电阈值 (mojito_batt 0.8.5.0：ADSP 0x48 阈值 + prop10 物理停充)
$ErrorActionPreference = 'Stop'
$principal = New-Object Security.Principal.WindowsPrincipal([Security.Principal.WindowsIdentity]::GetCurrent())
if (-not $principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
    $psi = New-Object System.Diagnostics.ProcessStartInfo
    $psi.FileName = 'powershell.exe'
    $psi.Arguments = '-NoProfile -ExecutionPolicy Bypass -File "' + $PSCommandPath + '"'
    $psi.UseShellExecute = $true
    $psi.Verb = 'runas'
    [System.Diagnostics.Process]::Start($psi) | Out-Null
    exit
}
Add-Type -AssemblyName System.Windows.Forms
Add-Type -AssemblyName System.Drawing
[System.Windows.Forms.Application]::EnableVisualStyles()
$Parameters = 'HKLM:\SYSTEM\CurrentControlSet\Services\mojito_batt\Parameters'

function Get-Dword([string]$Name, $Default = $null) {
    try {
        $v = Get-ItemProperty -Path $Parameters -Name $Name -ErrorAction Stop
        return [int64]$v.$Name
    } catch { return $Default }
}
function Set-Dword([string]$Name, [int]$Value) {
    New-ItemProperty -Path $Parameters -Name $Name -PropertyType DWord -Value $Value -Force | Out-Null
}

$form = New-Object System.Windows.Forms.Form
$form.Text = 'Mojito 充电阈值'
$form.ClientSize = New-Object System.Drawing.Size(470, 430)
$form.StartPosition = 'CenterScreen'
$form.FormBorderStyle = 'FixedDialog'
$form.MaximizeBox = $false
$form.MinimizeBox = $true
$form.Font = New-Object System.Drawing.Font('Microsoft YaHei UI', 9.5)

$lblBattery = New-Object System.Windows.Forms.Label
$lblBattery.Location = New-Object System.Drawing.Point(20, 15)
$lblBattery.Size = New-Object System.Drawing.Size(430, 48)
$lblBattery.Text = '正在读取电池状态...'
$form.Controls.Add($lblBattery)

$chkEnable = New-Object System.Windows.Forms.CheckBox
$chkEnable.Location = New-Object System.Drawing.Point(20, 72)
$chkEnable.Size = New-Object System.Drawing.Size(430, 26)
$chkEnable.Text = '启用充电上限（关闭 = 允许充满到 100%）'
$form.Controls.Add($chkEnable)

$lblEnd = New-Object System.Windows.Forms.Label
$lblEnd.Location = New-Object System.Drawing.Point(20, 115)
$lblEnd.Size = New-Object System.Drawing.Size(230, 24)
$lblEnd.Text = '停止充电电量（%）'
$form.Controls.Add($lblEnd)
$numEnd = New-Object System.Windows.Forms.NumericUpDown
$numEnd.Location = New-Object System.Drawing.Point(310, 112)
$numEnd.Size = New-Object System.Drawing.Size(90, 26)
$numEnd.Minimum = 55
$numEnd.Maximum = 100
$numEnd.Increment = 5
$numEnd.Value = 80
$form.Controls.Add($numEnd)

$lblStart = New-Object System.Windows.Forms.Label
$lblStart.Location = New-Object System.Drawing.Point(20, 155)
$lblStart.Size = New-Object System.Drawing.Size(230, 24)
$lblStart.Text = '恢复充电电量（%）'
$form.Controls.Add($lblStart)
$numStart = New-Object System.Windows.Forms.NumericUpDown
$numStart.Location = New-Object System.Drawing.Point(310, 152)
$numStart.Size = New-Object System.Drawing.Size(90, 26)
$numStart.Minimum = 50
$numStart.Maximum = 95
$numStart.Increment = 5
$numStart.Value = 75
$form.Controls.Add($numStart)

$lblHelp = New-Object System.Windows.Forms.Label
$lblHelp.Location = New-Object System.Drawing.Point(20, 195)
$lblHelp.Size = New-Object System.Drawing.Size(430, 74)
$lblHelp.Text = "规则：达到停止电量后停止充电，低于恢复电量后恢复充电。`r`n停止范围 55–100%，恢复范围 50–95%；固件通常按 5% 步进量化。`r`nWindows 设置里没有此设备的充电阈值页面，请用本工具调节；修改后约 5 秒内下发到 ADSP。"
$form.Controls.Add($lblHelp)

$lblApplied = New-Object System.Windows.Forms.Label
$lblApplied.Location = New-Object System.Drawing.Point(20, 278)
$lblApplied.Size = New-Object System.Drawing.Size(430, 78)
$lblApplied.BorderStyle = 'FixedSingle'
$lblApplied.Padding = New-Object System.Windows.Forms.Padding(6)
$lblApplied.Text = '驱动状态读取中...'
$form.Controls.Add($lblApplied)

$btnApply = New-Object System.Windows.Forms.Button
$btnApply.Location = New-Object System.Drawing.Point(240, 372)
$btnApply.Size = New-Object System.Drawing.Size(100, 34)
$btnApply.Text = '应用'
$form.Controls.Add($btnApply)
$btnClose = New-Object System.Windows.Forms.Button
$btnClose.Location = New-Object System.Drawing.Point(350, 372)
$btnClose.Size = New-Object System.Drawing.Size(100, 34)
$btnClose.Text = '关闭'
$form.Controls.Add($btnClose)

function Update-Ui {
    try {
        $b = Get-CimInstance Win32_Battery -ErrorAction SilentlyContinue | Select-Object -First 1
        $w = Get-CimInstance -Namespace root/wmi -ClassName BatteryStatus -ErrorAction SilentlyContinue | Select-Object -First 1
        $ps = [System.Windows.Forms.SystemInformation]::PowerStatus
        $pctText = ''
        $plugText = ''
        if ($b) { $pctText = "$($b.EstimatedChargeRemaining)%" }
        else {
            $p = [int][math]::Round($ps.BatteryLifePercent * 100)
            if ($p -ge 0 -and $p -le 100) { $pctText = "$p%" } else { $pctText = '未知' }
        }
        if ($w) {
            if ($w.Charging) { $plugText = '充电中' }
            elseif ($w.Discharging) { $plugText = '放电中' }
            elseif ($w.PowerOnline) { $plugText = '已接通电源' }
            else { $plugText = '电池供电' }
            if ($w.ChargeRate -gt 0) { $plugText += (" {0:N1} W" -f ($w.ChargeRate / 1000.0)) }
        } elseif ($b) {
            $st = [int]$b.BatteryStatus
            if ($st -eq 1) { $plugText = '放电中' }
            elseif ($st -in 6,7,8,9) { $plugText = '充电中' }
            elseif ($st -in 2,3) { $plugText = '已接通电源' }
            elseif ($st -eq 4) { $plugText = '低电量' }
            else { $plugText = "状态 $st" }
        } else {
            if ($ps.PowerLineStatus -eq [System.Windows.Forms.PowerLineStatus]::Online) { $plugText = '已接通电源' } else { $plugText = '电池供电' }
        }
        $lblBattery.Text = "电池：$pctText   $plugText"
        $seen = Get-Dword 'ChargeCtrlSeen' 0
        $en = Get-Dword 'ChargeLimitEnable' 0
        $limEnd = Get-Dword 'ChargeLimitEnd' 80
        $limStart = Get-Dword 'ChargeLimitStart' 75
        $cmdEnd = Get-Dword 'ChargeCmdTarget' -1
        $cmdStart = Get-Dword 'ChargeCmdStart' -1
        $lastOk = Get-Dword 'ChargeLastOk' 0
        $fails = Get-Dword 'ChargeFails' 0
        $ack = Get-Dword 'ChargeAck' 0
        $res = Get-Dword 'ChargeResult' 0
        $lines = @()
        if ($en -eq 1) { $lines += "设置：停止 $limEnd% / 恢复 $limStart%" }
        else { $lines += '设置：不限制（充满 100%）' }
        if (($seen -band 0x06000000) -eq 0x06000000) {
            $ctrlEnd = Get-Dword 'ChargeCtrlEnd' -1
            $ctrlStart = Get-Dword 'ChargeCtrlStart' -1
            $lines += "ADSP 回报：停止 $ctrlEnd% / 恢复 $ctrlStart%"
        } elseif ($cmdEnd -ge 0) {
            $lines += "已下发目标：停止 $cmdEnd% / 恢复 $cmdStart%（等待 ADSP 回报）"
        } else {
            $lines += 'ADSP 回报：等待驱动读取（新驱动需重启生效）'
        }
        if ($lastOk -eq 1) { $lines += "驱动状态：已应用（Ack=$ack）" }
        elseif ($fails -gt 0) { $lines += "驱动状态：下发失败 ×$fails（Result=0x$('{0:X}' -f $res)）" }
        else { $lines += "驱动状态：等待下发（Ack=$ack）" }
        $lblApplied.Text = ($lines -join "`r`n")
    } catch {
        $lblBattery.Text = '读取状态失败：' + $_.Exception.Message
    }
}

# Load current settings
$initEn = Get-Dword 'ChargeLimitEnable' $null
$initEnd = Get-Dword 'ChargeLimitEnd' $null
$initStart = Get-Dword 'ChargeLimitStart' $null
$chkEnable.Checked = ($initEn -ne $null -and $initEn -ne 0)
if ($initEnd -ne $null -and $initEnd -ge 55 -and $initEnd -le 100) { $numEnd.Value = $initEnd }
if ($initStart -ne $null -and $initStart -ge 50 -and $initStart -le 95 -and $initStart -lt $numEnd.Value) { $numStart.Value = $initStart }
elseif ($numStart.Value -ge $numEnd.Value) { $numStart.Value = [Math]::Max(50, $numEnd.Value - 5) }
$numEnd.Enabled = $chkEnable.Checked
$numStart.Enabled = $chkEnable.Checked

$chkEnable.Add_CheckedChanged({ $numEnd.Enabled = $chkEnable.Checked; $numStart.Enabled = $chkEnable.Checked })
$btnApply.Add_Click({
    try {
        if ($chkEnable.Checked -and $numStart.Value -ge $numEnd.Value) {
            [System.Windows.Forms.MessageBox]::Show('恢复充电电量必须低于停止充电电量。', 'Mojito 充电阈值', [System.Windows.Forms.MessageBoxButtons]::OK, [System.Windows.Forms.MessageBoxIcon]::Warning) | Out-Null
            return
        }
        Set-Dword 'ChargeLimitEnable' ($(if ($chkEnable.Checked) { 1 } else { 0 }))
        Set-Dword 'ChargeLimitEnd' ([int]$numEnd.Value)
        Set-Dword 'ChargeLimitStart' ([int]$numStart.Value)
        Update-Ui
    } catch {
        [System.Windows.Forms.MessageBox]::Show('写入设置失败：' + $_.Exception.Message, 'Mojito 充电阈值', [System.Windows.Forms.MessageBoxButtons]::OK, [System.Windows.Forms.MessageBoxIcon]::Error) | Out-Null
    }
})
$btnClose.Add_Click({ $form.Close() })
$timer = New-Object System.Windows.Forms.Timer
$timer.Interval = 2000
$timer.Add_Tick({ Update-Ui })
$form.Add_Shown({ Update-Ui; $timer.Start() })
$form.Add_FormClosed({ $timer.Stop(); $timer.Dispose() })
[void]$form.ShowDialog()
