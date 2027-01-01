# Time from starting the picker to its dimming overlay being visible. Windows PowerShell 5.1.
# Usage: .\scripts\overlay-latency.ps1 [-Runs 5] [-LimitMs 200]
# Starts the real recorder, `javil.exe --record region`, with a Stopwatch and polls for a visible window of class
# "javil.overlay" (the picker's per-monitor dimming windows, shown before Direct2D loads) owned by that process. A running
# tray refuses the recorder's Hello (it did not start it), so the recorder runs without a tray and nothing is
# recorded: each one is killed while it is still picking. The first run is a warm-up (a freshly
# built exe is scanned by antivirus on first start) and is reported but not judged. PASS if every judged run is
# <= -LimitMs. Each recorder is killed after it is measured.
param([int]$Runs = 5, [int]$LimitMs = 200)

$ErrorActionPreference = 'Stop'
$exe = Join-Path $PSScriptRoot '..\build\javil.exe'
if (-not (Test-Path $exe)) { Write-Output "FAIL: $exe not found"; exit 1 }

Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
using System.Text;
public static class OverlayProbe {
  delegate bool EnumProc(IntPtr h, IntPtr lp);
  [DllImport("user32.dll")] static extern bool EnumWindows(EnumProc cb, IntPtr lp);
  [DllImport("user32.dll")] static extern bool IsWindowVisible(IntPtr h);
  [DllImport("user32.dll")] static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
  [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern int GetClassName(IntPtr h, StringBuilder s, int n);
  // True when process `pid` has a visible top-level window of class `cls`.
  public static bool Visible(uint pid, string cls) {
    bool found = false;
    var sb = new StringBuilder(64);
    EnumWindows((h, lp) => {
      uint p; GetWindowThreadProcessId(h, out p);
      if (p != pid || !IsWindowVisible(h)) return true;
      sb.Length = 0; GetClassName(h, sb, 64);
      if (sb.ToString() == cls) { found = true; return false; }
      return true;
    }, IntPtr.Zero);
    return found;
  }
}
'@

function Measure-Once {
  $sw = [Diagnostics.Stopwatch]::StartNew()
  $p = Start-Process -FilePath $exe -ArgumentList '--record', 'region' -PassThru
  try {
    while (-not [OverlayProbe]::Visible([uint32]$p.Id, 'javil.overlay')) {
      if ($p.HasExited) { return -1 }
      if ($sw.ElapsedMilliseconds -gt 5000) { return -2 }
    }
    return $sw.ElapsedMilliseconds
  } finally {
    Stop-Process -Id $p.Id -Force -ErrorAction SilentlyContinue
    $p.WaitForExit(2000) | Out-Null
  }
}

$warm = Measure-Once
Write-Output "warm-up: $warm ms (not judged)"
$times = @()
for ($i = 1; $i -le $Runs; $i++) {
  Start-Sleep -Milliseconds 300
  $t = Measure-Once
  if ($t -lt 0) { Write-Output "FAIL: run $i - overlay never appeared ($(if ($t -eq -1) { 'process exited' } else { 'timeout' }))"; exit 1 }
  Write-Output "run ${i}: $t ms"
  $times += $t
}
$max = ($times | Measure-Object -Maximum).Maximum
$median = ($times | Sort-Object)[[int][Math]::Floor($times.Count / 2)]
if ($max -le $LimitMs) {
  Write-Output "PASS: overlay visible in at most $max ms (median $median ms, limit $LimitMs ms)"
  exit 0
}
Write-Output "FAIL: overlay took up to $max ms (median $median ms, limit $LimitMs ms)"
exit 1
