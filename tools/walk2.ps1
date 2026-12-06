param(
  [int]$Minutes = 20,
  [switch]$NoBoot,
  [int]$StaticSecs = 12
)
$ErrorActionPreference = 'Continue'
$G = 'D:\Sakura3green-test\Sakura3green'
$OUT = 'D:\Sakura3green-test\captures\walk2'
New-Item -ItemType Directory -Force -Path $OUT | Out-Null

Add-Type -AssemblyName System.Drawing
if (-not ('SHW2' -as [type])) { Add-Type @"
using System;using System.Runtime.InteropServices;
public class SHW2{[DllImport("user32.dll")]public static extern bool GetWindowRect(IntPtr h,out RSW2 r);
public struct RSW2{public int L,T,Rr,B;}}
"@ }

function Get-Game { Get-Process -Name 'Sakura3' -ErrorAction SilentlyContinue | Select-Object -First 1 }

if (-not $NoBoot) {
  Get-Process -Name 'Sakura3' -ErrorAction SilentlyContinue | Stop-Process -Force
  Start-Sleep 3
  Remove-Item "$G\drive.txt", "$G\drive.reload" -ErrorAction SilentlyContinue
  Start-Process -FilePath (Join-Path $G 'Sakura3Launcher.exe') -ArgumentList '--game', $G | Out-Null
  for ($i = 0; $i -lt 40; $i++) { Start-Sleep 1; if (Get-Game) { break } }
}
$script:p = Get-Game
if (-not $script:p) { throw 'no game (use without -NoBoot)' }

function Grab([int]$w = 96, [int]$h = 72) {
  $p = $script:p
  if ($p.HasExited) { return $null }
  $r = New-Object SHW2+RSW2
  [SHW2]::GetWindowRect($p.MainWindowHandle, [ref]$r) | Out-Null
  $ww = $r.Rr - $r.L; $hh = $r.B - $r.T
  if ($ww -lt 100) { return $null }
  $full = New-Object System.Drawing.Bitmap $ww, $hh
  $g0 = [System.Drawing.Graphics]::FromImage($full)
  $g0.CopyFromScreen($r.L, $r.T, 0, 0, (New-Object System.Drawing.Size $ww, $hh))
  $g0.Dispose()
  $bmp = New-Object System.Drawing.Bitmap $w, $h
  $g = [System.Drawing.Graphics]::FromImage($bmp)
  $g.InterpolationMode = [System.Drawing.Drawing2D.InterpolationMode]::HighQualityBilinear
  $g.DrawImage($full, 0, 0, $w, $h)
  $g.Dispose(); $full.Dispose()
  $bytes = New-Object byte[] ($w * $h * 3)
  $bd = $bmp.LockBits((New-Object System.Drawing.Rectangle 0,0,$w,$h), [System.Drawing.Imaging.ImageLockMode]::ReadOnly, [System.Drawing.Imaging.PixelFormat]::Format24bppRgb)
  [System.Runtime.InteropServices.Marshal]::Copy($bd.Scan0, $bytes, 0, $bytes.Length)
  $bmp.UnlockBits($bd)
  $bmp.Dispose()
  return $bytes
}

function SaveShot([string]$name) {
  $p = $script:p
  $r = New-Object SHW2+RSW2
  [SHW2]::GetWindowRect($p.MainWindowHandle, [ref]$r) | Out-Null
  $ww = $r.Rr - $r.L; $hh = $r.B - $r.T
  if ($ww -lt 100) { return }
  $bmp = New-Object System.Drawing.Bitmap $ww, $hh
  $g = [System.Drawing.Graphics]::FromImage($bmp)
  $g.CopyFromScreen($r.L, $r.T, 0, 0, (New-Object System.Drawing.Size $ww, $hh))
  $bmp.Save((Join-Path $OUT "$name.png"), [System.Drawing.Imaging.ImageFormat]::Png)
  $g.Dispose(); $bmp.Dispose()
}

function Nudge([string]$keys) {
  ($keys -split ',') | ForEach-Object { "key=$_ hold=120 gap=80" } | Set-Content "$G\drive.txt" -Encoding ASCII
  '' | Set-Content "$G\drive.reload" -Encoding ASCII
}

function Snap {
  '' | Set-Content "$G\texdump.enable" -Encoding ASCII
  Start-Sleep -Milliseconds 1300
  '' | Set-Content "$G\texdump.snap" -Encoding ASCII
  Start-Sleep -Milliseconds 1000
  Remove-Item "$G\texdump.enable" -ErrorAction SilentlyContinue
}

if (-not $NoBoot) {
  Get-Process -Name 'Sakura3' -ErrorAction SilentlyContinue | Stop-Process -Force
  Start-Sleep 3
  Remove-Item "$G\drive.txt", "$G\drive.reload" -ErrorAction SilentlyContinue
  Start-Process -FilePath (Join-Path $G 'Sakura3Launcher.exe') -ArgumentList '--game', $G | Out-Null
  for ($i = 0; $i -lt 40; $i++) { Start-Sleep 1; if (Get-Game) { break } }
  $script:p = Get-Game
}
"pid=$($script:p.Id) start=$(Get-Date -Format HH:mm:ss)"

$keysCycle = @('1C', '1C', '50', '1C', '1C', '50,1C', '4D', '1C', '1C', '30')
$t0 = Get-Date
$prev = $null
$staticN = 0
$idx = 0
$need = [math]::Ceiling($StaticSecs / 2)
while (((Get-Date) - $t0).TotalMinutes -lt $Minutes) {
  $cur = Grab
  if ($null -eq $cur) { Start-Sleep 2; continue }
  if ($null -eq $prev) { $prev = $cur; Start-Sleep 2; continue }
  $sum = 0
  for ($i = 0; $i -lt $cur.Length; $i++) { $d = [int]$cur[$i] - [int]$prev[$i]; if ($d -lt 0) { $d = -$d }; $sum += $d }
  $prev = $cur
  $diff = [math]::Round($sum / $cur.Length, 2)
  $el = [int]((Get-Date) - $t0).TotalSeconds
  if ($diff -lt 1.2) { $staticN++ } else { $staticN = 0 }
  "[$el`s] diff=$diff static=$staticN/$need"
  if ($staticN -ge $need) {
    $k = $keysCycle[$idx % $keysCycle.Count]; $idx++
    $nm = 's{0:d3}' -f $idx
    SaveShot $nm
    Snap
    Nudge $k
    "[$el`s] nudge#$idx keys=$k"
    Start-Sleep -Milliseconds 1800
    $staticN = 0
    $prev = $null
  } else {
    Start-Sleep -Milliseconds 1800
  }
}
SaveShot 'final'
"done idx=$idx at $(Get-Date -Format HH:mm:ss)"
