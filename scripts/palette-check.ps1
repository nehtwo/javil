# Usage: .\scripts\palette-check.ps1 -Png <file> -Theme <key>
# Counts pixels whose RGB is not one of the theme's three colours. PASS when 0, else FAIL and exit 1.
param(
  [Parameter(Mandatory = $true)][string]$Png,
  [Parameter(Mandatory = $true)][string]$Theme
)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing

$palettes = @{
  mono       = @('000000', 'AAAAAA', 'FFFFFF')
  bluescreen = @('0000AA', 'AAAAAA', 'FFFFFF')
  terminal   = @('001100', '22CC44', 'CCFFCC')
  radiation  = @('171200', 'E6B800', 'FFF0A6')
  paper      = @('F4F1E8', '666666', '000000')
}
$key = $Theme.ToLowerInvariant()
if (-not $palettes.ContainsKey($key)) { Write-Host "FAIL: unknown theme '$Theme'"; exit 1 }
if (-not (Test-Path -LiteralPath $Png)) { Write-Host "FAIL: file not found: $Png"; exit 1 }

$allowed = New-Object 'System.Collections.Generic.HashSet[int]'
foreach ($h in $palettes[$key]) { [void]$allowed.Add([Convert]::ToInt32($h, 16)) }

$full = (Resolve-Path -LiteralPath $Png).Path
$bmp = New-Object System.Drawing.Bitmap($full)
try {
  $w = $bmp.Width; $h = $bmp.Height
  $rect = New-Object System.Drawing.Rectangle(0, 0, $w, $h)
  $data = $bmp.LockBits($rect, [System.Drawing.Imaging.ImageLockMode]::ReadOnly, [System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
  try {
    $stride = $data.Stride
    $bytes = New-Object byte[] ($stride * $h)
    [System.Runtime.InteropServices.Marshal]::Copy($data.Scan0, $bytes, 0, $bytes.Length)
  } finally { $bmp.UnlockBits($data) }
} finally { $bmp.Dispose() }

$stray = 0
$first = New-Object System.Collections.Generic.List[string]
for ($y = 0; $y -lt $h; $y++) {
  $row = $y * $stride
  for ($x = 0; $x -lt $w; $x++) {
    $i = $row + $x * 4
    $rgb = ([int]$bytes[$i + 2] -shl 16) -bor ([int]$bytes[$i + 1] -shl 8) -bor [int]$bytes[$i]
    if ($bytes[$i + 3] -ne 255 -or -not $allowed.Contains($rgb)) {
      $stray++
      if ($first.Count -lt 8) { $first.Add(('({0},{1})=#{2:X6}/a{3}' -f $x, $y, $rgb, $bytes[$i + 3])) }
    }
  }
}
if ($stray -eq 0) { Write-Host "PASS ($w x $h, $Theme)"; exit 0 }
Write-Host "FAIL: $stray stray pixels, first: $($first -join ' ')"
exit 1
