# Checks the instant replay process end to end on a stand-in game. Windows PowerShell 5.1.
# Usage: .\scripts\replay-check.ps1 [-Exe build\javil.exe] [-Probe build\javil_probe.exe]
# Builds nothing. Each pass starts a hidden PowerShell that shows a window this script made (title `replay stand-in`,
# a moving box) and loops a sine tone, runs `javil.exe --replay-test` on that process with a 1 minute buffer and a
# save after 70 s, then checks the clip with javil_probe: 59.9 s up to a minute plus one keyframe gap (never short of
# the minute), starting with a keyframe, a sound track that is not silent, a picture that still moves late in the
# clip, and the buffer folder gone.
# Pass 2 closes the stand-in's window at 20 s and opens a new one in the same process; the replay must follow it
# (otherwise the last frame would repeat to the end and the late frames would match). Prints `pass 1 ok` / `pass 2 ok`
# (or FAIL lines) and exits 1 on any failure. Pass 1 also starts a second replay on the same process while the first
# runs: it must give up after 5 s (one replay at a time) without making its buffer.
# Only the processes it starts are stopped (by pid), nothing is sent to any window, settings.ini is only read, and
# everything is written under %TEMP%\javil-tests\ and deleted at the end.
param([string]$Exe = 'build\javil.exe', [string]$Probe = 'build\javil_probe.exe')

$ErrorActionPreference = 'Stop'
$Exe = (Resolve-Path $Exe).Path
$Probe = (Resolve-Path $Probe).Path
$root = Join-Path $env:TEMP ('javil-tests\replay-check-' + [guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Force $root | Out-Null

# A 2 s, 440 Hz stereo tone at 48 kHz, 16-bit (played in a loop by the stand-in).
function Write-Tone([string]$path) {
    $rate = 48000; $frames = $rate * 2
    $fs = [System.IO.File]::Create($path)
    $w = New-Object System.IO.BinaryWriter($fs)
    $data = $frames * 4
    $w.Write([Text.Encoding]::ASCII.GetBytes('RIFF')); $w.Write([int](36 + $data))
    $w.Write([Text.Encoding]::ASCII.GetBytes('WAVEfmt ')); $w.Write([int]16); $w.Write([int16]1); $w.Write([int16]2)
    $w.Write([int]$rate); $w.Write([int]($rate * 4)); $w.Write([int16]4); $w.Write([int16]16)
    $w.Write([Text.Encoding]::ASCII.GetBytes('data')); $w.Write([int]$data)
    for ($i = 0; $i -lt $frames; $i++) {
        $v = [int16](8000 * [Math]::Sin(2 * [Math]::PI * 440 * $i / $rate))
        $w.Write($v); $w.Write($v)
    }
    $w.Close()
}

# The stand-in game: its own PowerShell process, a window with a moving box, the tone looping. With -Recreate it
# closes the window after that many seconds and opens a new one. It ends by itself after -Seconds.
$standIn = @'
param([string]$Wav, [string]$Ready, [int]$Recreate = 0, [int]$Seconds = 200)
Add-Type -AssemblyName System.Windows.Forms, System.Drawing
function New-StandIn([int]$left) {
    $f = New-Object System.Windows.Forms.Form
    $f.Text = 'replay stand-in'; $f.Width = 640; $f.Height = 400; $f.StartPosition = 'Manual'
    $f.Left = $left; $f.Top = 40; $f.BackColor = [System.Drawing.Color]::DarkSlateBlue; $f.ShowInTaskbar = $false
    $b = New-Object System.Windows.Forms.Panel; $b.Width = 60; $b.Height = 60; $b.BackColor = 'Orange'
    $f.Controls.Add($b); $f.Show()
    return @($f, $b)
}
$player = New-Object System.Media.SoundPlayer($Wav)
$player.PlayLooping()
$form, $box = New-StandIn 40
$sw = [Diagnostics.Stopwatch]::StartNew()
[IO.File]::WriteAllText($Ready, 'ready')
$x = 0; $recreated = $false
while ($sw.Elapsed.TotalSeconds -lt $Seconds) {
    if ($Recreate -gt 0 -and -not $recreated -and $sw.Elapsed.TotalSeconds -ge $Recreate) {
        $recreated = $true
        $form.Close(); $form.Dispose()
        Start-Sleep -Milliseconds 700  # no window at all for a moment
        $form, $box = New-StandIn 80
    }
    $x = ($x + 7) % 560; $box.Left = $x
    [System.Windows.Forms.Application]::DoEvents()
    Start-Sleep -Milliseconds 30
}
$player.Stop(); $form.Close()
'@

function Invoke-Pass([int]$n, [int]$recreate) {
    $dir = Join-Path $root "pass$n"
    New-Item -ItemType Directory -Force $dir | Out-Null
    $wav = Join-Path $dir 'tone.wav'; $ready = Join-Path $dir 'ready.txt'; $script = Join-Path $dir 'stand-in.ps1'
    $buffer = Join-Path $dir 'buffer'; $clip = Join-Path $dir 'clip.mp4'; $out = Join-Path $dir 'out.txt'
    Write-Tone $wav
    Set-Content -Path $script -Value $standIn -Encoding UTF8
    $game = $null; $javil = $null; $fail = @()
    try {
        $game = Start-Process -FilePath 'powershell.exe' -WindowStyle Hidden -PassThru -ArgumentList @(
            '-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', "`"$script`"", '-Wav', "`"$wav`"", '-Ready', "`"$ready`"",
            '-Recreate', "$recreate")
        $deadline = (Get-Date).AddSeconds(30)
        while (-not (Test-Path $ready) -and (Get-Date) -lt $deadline) { Start-Sleep -Milliseconds 100 }
        if (-not (Test-Path $ready)) { throw 'the stand-in did not start' }
        Start-Sleep -Seconds 1
        $javil = Start-Process -FilePath $Exe -PassThru -NoNewWindow -RedirectStandardOutput $out -ArgumentList @(
            '--replay-test', '--pid', "$($game.Id)", '--minutes', '1', '--buffer', "`"$buffer`"", '--save-after', '70',
            '--out', "`"$clip`"")
        $null = $javil.Handle  # keeps ExitCode readable after it exits
        if ($n -eq 1) {
            # A second replay process while one runs: it waits 5 s for the first, then gives up without a buffer.
            Start-Sleep -Seconds 2
            $buffer2 = Join-Path $dir 'buffer2'; $out2 = Join-Path $dir 'out2.txt'
            $second = Start-Process -FilePath $Exe -PassThru -NoNewWindow -RedirectStandardOutput $out2 -ArgumentList @(
                '--replay-test', '--pid', "$($game.Id)", '--minutes', '1', '--buffer', "`"$buffer2`"", '--save-after',
                '1', '--out', "`"$(Join-Path $dir 'clip2.mp4')`"")
            $null = $second.Handle
            if (-not $second.WaitForExit(20000)) { Stop-Process -Id $second.Id -Force; $fail += 'second replay hung' }
            $line2 = if (Test-Path $out2) { (Get-Content $out2 -Raw).Trim() } else { '' }
            Write-Host "pass ${n}: second replay: exit=$($second.ExitCode) $line2"
            if ($second.ExitCode -ne 3 -or $line2 -notmatch '^failed state=5 ' -or (Test-Path $buffer2)) {
                $fail += 'a second replay process was not turned away'
            }
        }
        if (-not $javil.WaitForExit(180000)) { $fail += 'javil did not exit within 180 s' }
        $line = if (Test-Path $out) { (Get-Content $out -Raw).Trim() } else { '' }
        Write-Host "pass ${n}: exit=$($javil.ExitCode) $line"
        if ($javil.HasExited -and $javil.ExitCode -ne 0) { $fail += "exit code $($javil.ExitCode)" }
        if ($line -notmatch '^saved=') { $fail += 'no saved= line' }
        if (Test-Path $buffer) { $fail += 'the buffer folder was left behind' }
        if (-not (Test-Path $clip)) {
            $fail += 'no clip'
        } else {
            $info = (& $Probe $clip | Out-String).Trim()
            Write-Host "pass ${n}: $info"
            $ms = if ($info -match 'duration_ms=(\d+)') { [int64]$Matches[1] } else { -1 }
            if ($info -notmatch 'audio=1') { $fail += 'no audio stream' }
            $keys = (& $Probe $clip --keyframes | Select-Object -Last 1)
            Write-Host "pass ${n}: $keys"
            # The clip starts at the last keyframe at or before the minute, so it can run over by one keyframe gap.
            $gap = if ($keys -match 'max_key_gap_ms=([\d.]+)') { [double]$Matches[1] } else { 2000 }
            $max = 60000 + $gap + 500
            if ($ms -lt 59900 -or $ms -gt $max) { $fail += "duration $ms ms is not 59.9 s to $max ms" }
            if ($keys -notmatch 'first_key_ms=0\.0 ') { $fail += 'the clip does not start with a keyframe' }
            $rms = @(& $Probe $clip --audio-rms 1000 | Where-Object { $_ -match '^rms ' } |
                     ForEach-Object { [double]($_ -split ' ')[2] })
            $loud = @($rms | Where-Object { $_ -gt 0.01 }).Count
            Write-Host "pass ${n}: $loud of $($rms.Count) seconds of sound above 0.01 rms"
            if ($loud -lt [Math]::Max(1, $rms.Count / 2)) { $fail += 'the sound is mostly silent' }
            # Late in the clip (in pass 2, well after the new window came) the box still moves: frames differ.
            $hashes = @(foreach ($t in 40000, 40500, 41300) {
                $png = Join-Path $dir "frame-$t.png"
                & $Probe $clip --frame $t $png | Out-Null
                if (Test-Path $png) { (Get-FileHash $png -Algorithm SHA256).Hash }
            })
            $distinct = @($hashes | Sort-Object -Unique).Count
            Write-Host "pass ${n}: $distinct distinct of $($hashes.Count) late frames"
            if ($hashes.Count -ne 3 -or $distinct -lt 2) { $fail += 'the picture stopped moving' }
        }
    } catch {
        $fail += "$_"
    } finally {
        if ($javil -and -not $javil.HasExited) { Stop-Process -Id $javil.Id -Force }
        if ($game -and -not $game.HasExited) { Stop-Process -Id $game.Id -Force }
    }
    if ($fail.Count -eq 0) { Write-Host "pass $n ok"; return $true }
    foreach ($f in $fail) { Write-Host "pass ${n}: FAIL $f" }
    return $false
}

$ok = $true
try {
    if (-not (Invoke-Pass 1 0)) { $ok = $false }
    if (-not (Invoke-Pass 2 20)) { $ok = $false }
} finally {
    Start-Sleep -Milliseconds 500  # let the stopped processes release their files
    Remove-Item -Recurse -Force $root -ErrorAction SilentlyContinue
    $parent = Join-Path $env:TEMP 'javil-tests'
    if ((Test-Path $parent) -and -not (Get-ChildItem $parent -Force)) { Remove-Item $parent -Force }
}
if (-not $ok) { exit 1 }
