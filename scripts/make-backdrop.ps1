# Converts the Settings backdrop artwork into res/backdrop.bin, a 4-bit tone map javil dithers at run time.
#
# Source: "Annunciation with Virgin Mary and Gabriel" line art, Pixabay image 6370414
# (https://pixabay.com/vectors/virgin-mary-annunciation-madonna-6370414/), the 1280 px PNG. Download it yourself and
# pass its path. Output format: "JTM1", width (u16 LE), height (u16 LE), then width*height 4-bit tones, two per byte,
# high nibble first, rows top to bottom. Tone 0 is bare paper, 15 is solid ink.
#
# res/dust.bin, the intro's rare picture, is made the same way (-Out res\dust.bin -Width 905) from a cleaned 905 x 1280 copy
# of the engraving named in THIRD_PARTY_NOTICES.md.
#
# -Contrast c: tones up to c become bare paper and those from 1 - c solid ink, so thin lines stay lines when dithered.
#
#   powershell -File scripts\make-backdrop.ps1 -Source C:\path\to\virgin-mary-6370414_1280.png -Width 905 -Contrast 0.25
param(
  [Parameter(Mandatory = $true)][string]$Source,
  [string]$Out = '',
  [int]$Width = 160,
  [ValidateRange(0.0, 0.45)][double]$Contrast = 0,
  [string]$Preview = ''
)
$ErrorActionPreference = 'Stop'
if (-not $Out) { $Out = Join-Path (Split-Path -Parent $MyInvocation.MyCommand.Path) '..\res\backdrop.bin' }
Add-Type -AssemblyName System.Drawing
Add-Type -ReferencedAssemblies System.Drawing -TypeDefinition @'
using System;
using System.Drawing;
using System.Drawing.Imaging;
using System.Runtime.InteropServices;

public static class Backdrop {
  // Ink coverage per source pixel: alpha times darkness, so transparent paper and white are both 0.
  static double[,] Ink(Bitmap src) {
    var rect = new Rectangle(0, 0, src.Width, src.Height);
    var data = src.LockBits(rect, ImageLockMode.ReadOnly, PixelFormat.Format32bppArgb);
    var buf = new byte[data.Stride * src.Height];
    Marshal.Copy(data.Scan0, buf, 0, buf.Length);
    src.UnlockBits(data);
    var ink = new double[src.Height, src.Width];
    for (int y = 0; y < src.Height; ++y)
      for (int x = 0; x < src.Width; ++x) {
        int i = y * data.Stride + x * 4;
        double a = buf[i + 3] / 255.0;
        double lum = (0.0722 * buf[i] + 0.7152 * buf[i + 1] + 0.2126 * buf[i + 2]) / 255.0;
        ink[y, x] = a * (1.0 - lum);
      }
    return ink;
  }

  public static byte[] Tones(string path, int w, double contrast, out int h) {
    using (var src = new Bitmap(path)) {
      h = (int)Math.Round((double)w * src.Height / src.Width);
      var ink = Ink(src);
      double sx = (double)src.Width / w, sy = (double)src.Height / h;
      var avg = new double[h * w];
      for (int ty = 0; ty < h; ++ty)
        for (int tx = 0; tx < w; ++tx) {
          int x0 = (int)(tx * sx), x1 = Math.Max(x0 + 1, (int)((tx + 1) * sx));
          int y0 = (int)(ty * sy), y1 = Math.Max(y0 + 1, (int)((ty + 1) * sy));
          double sum = 0;
          for (int y = y0; y < y1; ++y)
            for (int x = x0; x < x1; ++x) sum += ink[y, x];
          avg[ty * w + tx] = sum / ((x1 - x0) * (y1 - y0));
        }
      // Stretch the 2nd..98th percentile to the full range so the woodcut's hatching reads as tone, not grey mush.
      var sorted = (double[])avg.Clone();
      Array.Sort(sorted);
      double lo = sorted[(int)(sorted.Length * 0.02)], hi = sorted[(int)(sorted.Length * 0.98)];
      var tones = new byte[h * w];
      for (int i = 0; i < tones.Length; ++i) {
        double v = Math.Min(1.0, Math.Max(0.0, (avg[i] - lo) / Math.Max(hi - lo, 1e-6)));
        v = Math.Min(1.0, Math.Max(0.0, (v - contrast) / (1.0 - 2.0 * contrast)));
        tones[i] = (byte)Math.Round(v * 15.0);
      }
      return tones;
    }
  }
}
'@

$h = 0
$tones = [Backdrop]::Tones((Resolve-Path $Source).Path, $Width, $Contrast, [ref]$h)
$bytes = New-Object System.Collections.Generic.List[byte]
$bytes.AddRange([Text.Encoding]::ASCII.GetBytes('JTM1'))
$bytes.Add([byte]($Width -band 0xFF)); $bytes.Add([byte]($Width -shr 8))
$bytes.Add([byte]($h -band 0xFF)); $bytes.Add([byte]($h -shr 8))
for ($i = 0; $i -lt $tones.Length; $i += 2) {
  $b = $tones[$i] -shl 4
  if ($i + 1 -lt $tones.Length) { $b = $b -bor $tones[$i + 1] }
  $bytes.Add([byte]$b)
}
[IO.File]::WriteAllBytes([IO.Path]::GetFullPath($Out), $bytes.ToArray())
"wrote $Out ($Width x $h, $($bytes.Count) bytes)"

if ($Preview) {
  # Tone map at 4x, grey levels, to eyeball the conversion.
  $bmp = New-Object Drawing.Bitmap ($Width * 4), ($h * 4)
  for ($y = 0; $y -lt $h; ++$y) {
    for ($x = 0; $x -lt $Width; ++$x) {
      $v = 255 - [int]($tones[$y * $Width + $x] * 17)
      $c = [Drawing.Color]::FromArgb($v, $v, $v)
      for ($dy = 0; $dy -lt 4; ++$dy) { for ($dx = 0; $dx -lt 4; ++$dx) { $bmp.SetPixel($x * 4 + $dx, $y * 4 + $dy, $c) } }
    }
  }
  $bmp.Save($Preview)
  $bmp.Dispose()
}
