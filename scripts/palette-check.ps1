# Usage: .\scripts\palette-check.ps1 -Png <file> -Theme <key> [-Panel]
# Counts pixels whose RGB is not one of the theme's three colours. PASS when 0, else FAIL and exit 1.
# -Panel: the Settings window, which has six colours of its own and shows every theme's two swatch colours.
param(
  [Parameter(Mandatory = $true)][string]$Png,
  [Parameter(Mandatory = $true)][string]$Theme,
  [switch]$Panel
)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing

$palettes = @{
  mono       = @('000000', 'AAAAAA', 'FFFFFF')
  bluescreen = @('0000AA', 'AAAAAA', 'FFFFFF')
  terminal   = @('001100', '22CC44', 'CCFFCC')
  radiation  = @('171200', 'E6B800', 'FFF0A6')
  paper      = @('F4F1E8', '666666', '000000')
  acid       = @('E3E5DE', '5A6310', '161616')
  blood      = @('E3E5DE', 'B8141F', '161616')
}
# ground, ink, screen, screen ink, picture on the ground, picture on the screen
$panels = @{
  mono       = @('FFFFFF', '000000', '000000', 'FFFFFF', '808080', '9E9E9E')
  bluescreen = @('C6CAD6', '00005C', '0000AA', 'FFFFFF', '636599', '9E9EDF')
  terminal   = @('001100', '22CC44', '001A06', 'CCFFCC', '116F22', '7EA881')
  radiation  = @('171200', 'E6B800', 'E6B800', '171200', '7F6500', '665100')
  paper      = @('F4F1E8', '000000', '1B1A17', 'F4F1E8', '7A7974', 'A29F99')
  acid       = @('E3E5DE', '161616', 'C3D428', '171A08', '7D7E7A', '586114')
  blood      = @('E3E5DE', '161616', 'B8141F', 'E3E5DE', '7D7E7A', 'D39695')
}
$swatches = @('B8141F', 'C3D428', '161616', 'FFFFFF', '000000', 'C6CAD6', '0000AA', '22CC44', '001100', 'E6B800', '171200', 'F4F1E8', '1B1A17')
$key = $Theme.ToLowerInvariant()
if (-not $palettes.ContainsKey($key)) { Write-Host "FAIL: unknown theme '$Theme'"; exit 1 }
if (-not (Test-Path -LiteralPath $Png)) { Write-Host "FAIL: file not found: $Png"; exit 1 }

$allowed = New-Object 'System.Collections.Generic.HashSet[int]'
$colours = if ($Panel) { $panels[$key] + $swatches } else { $palettes[$key] }
foreach ($h in $colours) { [void]$allowed.Add([Convert]::ToInt32($h, 16)) }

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
