param(
  [double]$X = 0.5,
  [double]$Y = 0.5,
  [int]$MoveOnly = 0,
  [int]$HoldMs = 90,
  [switch]$Double
)
Add-Type @"
using System;using System.Runtime.InteropServices;
public class CLK{
 [DllImport("user32.dll")] public static extern bool SetCursorPos(int x,int y);
 [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h,out RECT r);
 [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr h,ref POINT p);
 [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
 [DllImport("user32.dll")] public static extern void mouse_event(uint f,uint dx,uint dy,uint d,IntPtr e);
 [StructLayout(LayoutKind.Sequential)] public struct RECT{public int L,T,R,B;}
 [StructLayout(LayoutKind.Sequential)] public struct POINT{public int X,Y;}
}
"@
$p = Get-Process -Name 'Sakura3' -ErrorAction SilentlyContinue | Select-Object -First 1
if (-not $p) { throw 'no game' }
$rc = New-Object CLK+RECT
[CLK]::GetClientRect($p.MainWindowHandle, [ref]$rc) | Out-Null
$cw = $rc.R - $rc.L; $ch = $rc.B - $rc.T
$px = [int]($cw * $X); $py = [int]($ch * $Y)
$pt = New-Object CLK+POINT
$pt.X = $px; $pt.Y = $py
[CLK]::ClientToScreen($p.MainWindowHandle, [ref]$pt) | Out-Null
[CLK]::SetForegroundWindow($p.MainWindowHandle) | Out-Null
Start-Sleep -Milliseconds 120
[CLK]::SetCursorPos($pt.X, $pt.Y) | Out-Null
Start-Sleep -Milliseconds 150
"client=$cw x $ch  target=$px,$py  screen=$($pt.X),$($pt.Y)"
if (-not $MoveOnly) {
  [CLK]::mouse_event(0x0002, 0, 0, 0, [IntPtr]::Zero)
  Start-Sleep -Milliseconds $HoldMs
  [CLK]::mouse_event(0x0004, 0, 0, 0, [IntPtr]::Zero)
  if ($Double) {
    Start-Sleep -Milliseconds 80
    [CLK]::mouse_event(0x0002, 0, 0, 0, [IntPtr]::Zero)
    Start-Sleep -Milliseconds $HoldMs
    [CLK]::mouse_event(0x0004, 0, 0, 0, [IntPtr]::Zero)
  }
  'clicked'
}
