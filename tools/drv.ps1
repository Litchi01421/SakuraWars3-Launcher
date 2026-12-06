param(
  [string]$Plan = '',
  [string]$Shot = '',
  [int]$Wait = 0,
  [switch]$Kill,
  [switch]$Boot,
  [int]$Emit = 0
)
$ErrorActionPreference = 'Continue'
$G = 'D:\Sakura3green-test\Sakura3green'
$LIVE = 'D:\Sakura3green-test\captures\live'
New-Item -ItemType Directory -Force -Path $LIVE | Out-Null

function Get-GameProc {
  Get-Process -Name 'Sakura3' -ErrorAction SilentlyContinue | Select-Object -First 1
}
function Send-Plan([string[]]$steps) {
  ($steps -join "`r`n") + "`r`n" | Set-Content "$G\drive.txt" -Encoding ASCII
  '' | Set-Content "$G\drive.reload" -Encoding ASCII
  "plan sent: $($steps.Count) lines"
}
function Take-Shot([string]$name) {
  if (-not ('SHW' -as [type])) { Add-Type @"
using System;using System.Runtime.InteropServices;
public class SHW{[DllImport("user32.dll")]public static extern bool GetWindowRect(IntPtr h,out RSW r);
public struct RSW{public int L,T,Rr,B;}}
"@ }
  $p = Get-GameProc
  if (-not $p) { return 'no game' }
  Add-Type -AssemblyName System.Drawing
  $r = New-Object SHW+RSW
  [SHW]::GetWindowRect($p.MainWindowHandle, [ref]$r) | Out-Null
  $w = $r.Rr - $r.L; $h = $r.B - $r.T
  if ($w -lt 100) { return 'bad window' }
  $bmp = New-Object System.Drawing.Bitmap $w, $h
  $g = [System.Drawing.Graphics]::FromImage($bmp)
  $g.CopyFromScreen($r.L, $r.T, 0, 0, (New-Object System.Drawing.Size $w, $h))
  $path = Join-Path $LIVE "$name.png"
  $bmp.Save($path, [System.Drawing.Imaging.ImageFormat]::Png)
  $g.Dispose(); $bmp.Dispose()
  "shot $path $((Get-Item $path).Length)"
}
function Get-Emit2 {
  $log = "$G\Sakura3.log"
  if (-not (Test-Path $log)) { return -1 }
  $p = Get-GameProc
  if (-not $p) { return -1 }
  $pat = "p$($p.Id)]"
  $tail = Get-Content $log -Tail 400 -ErrorAction SilentlyContinue | Where-Object { $_ -like "*$pat*stats: emit*" }
  if (-not $tail) { return -2 }
  $last = $tail[-1]
  if ($last -match 'emit ok=(\d+)') { return [int]$matches[1] }
  return -3
}

if ($Kill) {
  Get-Process -Name 'Sakura3' -ErrorAction SilentlyContinue | Stop-Process -Force
  Start-Sleep 3
  'killed'
}
if ($Boot) {
  Remove-Item "$G\drive.txt" -ErrorAction SilentlyContinue
  Remove-Item "$G\drive.reload" -ErrorAction SilentlyContinue
  $exe = Join-Path $G 'Sakura3Launcher.exe'
  $p = Start-Process -FilePath $exe -ArgumentList '--game', $G -PassThru -WindowStyle Minimized
  "launcher pid=$($p.Id)"
  for ($i = 0; $i -lt 40; $i++) {
    Start-Sleep 1
    $g = Get-GameProc
    if ($g) { "game pid=$($g.Id) after $($i+1)s"; break }
  }
}
if ($Plan) { Send-Plan ($Plan -split ';') }
if ($Wait -gt 0) { Start-Sleep $Wait }
if ($Shot) { Take-Shot $Shot }
if ($Emit -gt 0) { "emit=$(Get-Emit2)" }
