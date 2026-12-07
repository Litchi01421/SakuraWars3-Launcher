param(
  [string]$Key = 'ENTER',
  [int]$Times = 1,
  [int]$GapMs = 400,
  [switch]$NoFocus,
  [switch]$Quiet
)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Windows.Forms
if (-not ('W32In' -as [type])) {
Add-Type @"
using System;
using System.Runtime.InteropServices;
public class W32In {
  [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int c);
  [DllImport("user32.dll")] public static extern bool IsIconic(IntPtr h);
  [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
  [DllImport("kernel32.dll")] public static extern uint GetCurrentThreadId();
  [DllImport("user32.dll")] public static extern bool AttachThreadInput(uint a, uint b, bool attach);
  [DllImport("user32.dll")] public static extern bool BringWindowToTop(IntPtr h);
  [DllImport("user32.dll")] public static extern IntPtr SetFocus(IntPtr h);
  [DllImport("user32.dll", SetLastError=true)] public static extern uint SendInput(uint n, INPUT[] p, int cb);
  [StructLayout(LayoutKind.Sequential)] public struct INPUT { public uint type; public U u; }
  [StructLayout(LayoutKind.Explicit)] public struct U {
    [FieldOffset(0)] public MOUSEINPUT mi;
    [FieldOffset(0)] public KEYBDINPUT ki;
    [FieldOffset(0)] public HARDWAREINPUT hi;
  }
  [StructLayout(LayoutKind.Sequential)] public struct MOUSEINPUT { public int dx; public int dy; public uint mouseData; public uint dwFlags; public uint time; public IntPtr extra; }
  [StructLayout(LayoutKind.Sequential)] public struct KEYBDINPUT { public ushort wVk; public ushort wScan; public uint dwFlags; public uint time; public IntPtr extra; }
  [StructLayout(LayoutKind.Sequential)] public struct HARDWAREINPUT { public uint uMsg; public ushort wParamL; public ushort wParamH; }
  public static uint Key(ushort vk, ushort scan) {
    INPUT[] a = new INPUT[2];
    a[0].type = 1; a[0].u.ki.wVk = vk; a[0].u.ki.wScan = scan; a[0].u.ki.dwFlags = 0;
    a[1].type = 1; a[1].u.ki.wVk = vk; a[1].u.ki.wScan = scan; a[1].u.ki.dwFlags = 2;
    return SendInput(2, a, Marshal.SizeOf(typeof(INPUT)));
  }
}
"@
}
$p = Get-Process -Name 'Sakura3' -ErrorAction SilentlyContinue | Where-Object { $_.MainWindowHandle -ne 0 } | Select-Object -First 1
if (-not $p) { Write-Output 'ERR no game window'; exit 1 }
$h = $p.MainWindowHandle
if (-not $NoFocus) {
  if ([W32In]::IsIconic($h)) { [W32In]::ShowWindow($h, 9) | Out-Null; Start-Sleep -Milliseconds 300 }
  $fg = [W32In]::GetForegroundWindow()
  if ($fg -ne $h) {
    $tidFg = [W32In]::GetWindowThreadProcessId($fg, [ref]([uint32]0))
    $tidMe = [W32In]::GetCurrentThreadId()
    $tidGm = [W32In]::GetWindowThreadProcessId($h, [ref]([uint32]0))
    [W32In]::AttachThreadInput($tidMe, $tidFg, $true) | Out-Null
    [W32In]::AttachThreadInput($tidMe, $tidGm, $true) | Out-Null
    [W32In]::BringWindowToTop($h) | Out-Null
    [W32In]::SetForegroundWindow($h) | Out-Null
    [W32In]::SetFocus($h) | Out-Null
    [W32In]::AttachThreadInput($tidMe, $tidFg, $false) | Out-Null
    [W32In]::AttachThreadInput($tidMe, $tidGm, $false) | Out-Null
    Start-Sleep -Milliseconds 350
  }
  $now = [W32In]::GetForegroundWindow()
  if (-not $Quiet) { Write-Output ("focus hwnd={0} now={1} match={2}" -f $h, $now, ($now -eq $h)) }
}
switch ($Key.ToUpper()) {
  'ENTER' { $vk = 0x0D; $sc = 0x1C }
  'SPACE' { $vk = 0x20; $sc = 0x39 }
  'ESC'   { $vk = 0x1B; $sc = 0x01 }
  'Z'     { $vk = 0x5A; $sc = 0x2C }
  'X'     { $vk = 0x58; $sc = 0x2D }
  'UP'    { $vk = 0x26; $sc = 0x48 }
  'DOWN'  { $vk = 0x28; $sc = 0x50 }
  'LEFT'  { $vk = 0x25; $sc = 0x4B }
  'RIGHT' { $vk = 0x27; $sc = 0x4D }
  default { $vk = [Convert]::ToInt32($Key, 16); $sc = 0 }
}
for ($i = 0; $i -lt $Times; $i++) {
  $n = [W32In]::Key([uint16]$vk, [uint16]$sc)
  if (-not $Quiet) { Write-Output "sent vk=0x$($vk.ToString('X2')) count=$n" }
  Start-Sleep -Milliseconds $GapMs
}
