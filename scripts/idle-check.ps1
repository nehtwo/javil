# Measures the idle javil tray process (javil.exe with no arguments). Windows PowerShell 5.1.
# Usage: .\scripts\idle-check.ps1 [-Seconds 60] [-MaxThreads 1]
# Prints one PASS or FAIL line per check and exits 1 if any check fails.
# Windows adds a few short-lived worker threads at start-up (measured: 4 threads 10 s after launch, 1 by 60 s),
# so run this at least a minute after launching javil.
param([int]$Seconds = 60, [int]$MaxThreads = 1)

$ErrorActionPreference = 'Stop'
$limitBytes = 5242880
$banned = @('d3d11.dll', 'dxgi.dll', 'd2d1.dll', 'dwrite.dll', 'mfplat.dll', 'mfreadwrite.dll', 'mf.dll',
            'winmm.dll', 'audioses.dll', 'mmdevapi.dll', 'windowscodecs.dll')

# The command line after the executable path ("C:\x\javil.exe" args  or  C:\x\javil.exe args).
function Get-Arguments([string]$commandLine) {
    if ($null -eq $commandLine) { return $null }
    $c = $commandLine.Trim()
    if ($c.StartsWith('"')) {
        $end = $c.IndexOf('"', 1)
        if ($end -lt 0) { return '' }
        return $c.Substring($end + 1).Trim()
    }
    $space = $c.IndexOf(' ')
    if ($space -lt 0) { return '' }
    return $c.Substring($space + 1).Trim()
}

function Get-JavilProcesses {
    @(Get-CimInstance Win32_Process -Filter "Name = 'javil.exe'" | ForEach-Object {
        [pscustomobject]@{ Id = [int]$_.ProcessId; Args = (Get-Arguments $_.CommandLine) }
    })
}

$failed = $false
function Report([bool]$ok, [string]$pass, [string]$fail) {
    if ($ok) { Write-Output "PASS: $pass" } else { Write-Output "FAIL: $fail"; $script:failed = $true }
}

$trays = @(Get-JavilProcesses | Where-Object { $_.Args -eq '' })
if ($trays.Count -ne 1) {
    Write-Output "FAIL: expected 1 idle javil.exe tray process (no arguments), found $($trays.Count)"
    exit 1
}
$trayId = $trays[0].Id

$p = Get-Process -Id $trayId
$cpu0 = $p.TotalProcessorTime
$priv0 = $p.PrivateMemorySize64
$threads0 = $p.Threads.Count
Write-Output ("tray pid {0}: cpu {1:N4} s, private {2:N0} bytes, threads {3}; waiting {4} s" -f `
    $trayId, $cpu0.TotalSeconds, $priv0, $threads0, $Seconds)

Start-Sleep -Seconds $Seconds

$p = Get-Process -Id $trayId -ErrorAction SilentlyContinue
if ($null -eq $p) {
    Write-Output "FAIL: tray process $trayId exited during the measurement"
    exit 1
}
$cpu1 = $p.TotalProcessorTime
$priv1 = $p.PrivateMemorySize64
$threads1 = $p.Threads.Count
$privMax = [Math]::Max($priv0, $priv1)

Report ($cpu1 -le $cpu0) `
    ("cpu time unchanged over {0} s ({1:N4} s -> {2:N4} s)" -f $Seconds, $cpu0.TotalSeconds, $cpu1.TotalSeconds) `
    ("cpu time increased over {0} s ({1:N4} s -> {2:N4} s)" -f $Seconds, $cpu0.TotalSeconds, $cpu1.TotalSeconds)

Report ($privMax -lt $limitBytes) `
    ("private bytes under {0:N0} ({1:N0} -> {2:N0})" -f $limitBytes, $priv0, $priv1) `
    ("private bytes {0:N0} not under {1:N0} ({2:N0} -> {3:N0})" -f $privMax, $limitBytes, $priv0, $priv1)

Report ([Math]::Max($threads0, $threads1) -le $MaxThreads) `
    ("thread count at most {0} ({1} -> {2})" -f $MaxThreads, $threads0, $threads1) `
    ("thread count above {0} ({1} -> {2})" -f $MaxThreads, $threads0, $threads1)

$modules = @($p.Modules | ForEach-Object { $_.ModuleName.ToLowerInvariant() })
$loaded = @($banned | Where-Object { $modules -contains $_ })
Report ($loaded.Count -eq 0) `
    ("no banned modules loaded ({0} modules)" -f $modules.Count) `
    ("banned modules loaded: {0}" -f ($loaded -join ', '))

$children = @(Get-JavilProcesses | Where-Object { $_.Args -match '^--(record|settings)\b' })
Report ($children.Count -eq 0) `
    'no javil.exe --record or --settings process' `
    ("child processes still running: {0}" -f (($children | ForEach-Object { "$($_.Id) $($_.Args)" }) -join '; '))

if ($failed) { exit 1 }
exit 0
