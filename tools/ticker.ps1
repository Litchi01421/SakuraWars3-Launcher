param(
  [int]$Minutes = 15,
  [int]$Every = 4500,
  [string]$Keys = '1C',
  [int]$SnapEvery = 4
)
$ErrorActionPreference = 'Continue'
$G = 'D:\Sakura3green-test\Sakura3green'
$OUT = 'D:\Sakura3green-test\captures\tick'
New-Item -ItemType Directory -Force -Path $OUT | Out-Null
Add-Type -AssemblyName System.Drawing
if (-not ('SHT' -as [type])) { Add-Type @"
using System;using System.Runtime.InteropServices;
public class SHT{[DllImport("user32.dll")]public static extern bool GetWindowRect(IntPtr h,out RST r);
public struct RST{public int L,T,Rr,B;}}
"@ }
$p = Get-Process -Name 'Sakura3' -ErrorAction SilentlyContinue | Select-Object -First 1
if (-not $p) { throw 'no game' }
function SaveShot([string]$name) {
  $r = New-Object SHT+RST
  [SHT]::GetWindowRect($p.MainWindowHandle, [ref]$r) | Out-Null
  $ww = $r.Rr - $r.L; $hh = $r.B - $r.T
  if ($ww -lt 100) { return }
  $bmp = New-Object System.Drawing.Bitmap $ww, $hh
  $g = [System.Drawing.Graphics]::FromImage($bmp)
  $g.CopyFromScreen($r.L, $r.T, 0, 0, (New-Object System.Drawing.Size $ww, $hh))
  $bmp.Save((Join-Path $OUT "$name.png"), [System.Drawing.Imaging.ImageFormat]::Png)
  $g.Dispose(); $bmp.Dispose()
}
function Nudge([string]$k) {
  ($k -split ',') | ForEach-Object { "key=$_ hold=130 gap=90" } | Set-Content "$G\drive.txt" -Encoding ASCII
  '' | Set-Content "$G\drive.reload" -Encoding ASCII
}
function Snap {
  '' | Set-Content "$G\texdump.enable" -Encoding ASCII
  Start-Sleep -Milliseconds 1400
  '' | Set-Content "$G\texdump.snap" -Encoding ASCII
  Start-Sleep -Milliseconds 1100
  Remove-Item "$G\texdump.enable" -ErrorAction SilentlyContinue
}
"pid=$($p.Id) start=$(Get-Date -Format HH:mm:ss) keys=$Keys every=$Every"
$t0 = Get-Date
$i = 0
while (((Get-Date) - $t0).TotalMinutes -lt $Minutes) {
  $i++
  Nudge $Keys
  "[$([int]((Get-Date) - $t0).TotalSeconds)s] press#$i"
  if ($i % 10 -eq 0) { SaveShot ('t{0:d3}' -f $i) }
  if ($i % $SnapEvery -eq 0) { Snap; "[$([int]((Get-Date) - $t0).TotalSeconds)s] snap" }
  Start-Sleep -Milliseconds $Every
}
SaveShot 'final'
"done presses=$i at $(Get-Date -Format HH:mm:ss)"
