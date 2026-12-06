param(
    [string]$Out = "dist",
    [string]$MingwRoot = "",
    [string]$MinHookRoot = ""
)

# ---------------------------------------------------------------------------
#  Sakura Wars 3 Launcher / S3Hook.dll  build script
#
#  需要 i686 (32-bit) MinGW-w64 GCC 与 MinHook 源码。
#  两者都可放在任意位置，用参数或环境变量指定：
#     -MingwRoot   含 i686-w64-mingw32-gcc.exe 的目录（会递归查找）
#     -MinHookRoot MinHook 源码根目录（含 include\MinHook.h 与 src\hook.c）
#  环境变量：SAKURA3_MINGW / SAKURA3_MINHOOK
# ---------------------------------------------------------------------------

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $MyInvocation.MyCommand.Path

function Resolve-Tool([string]$explicit, [string]$envName, [string]$default, [string]$what, [string]$pattern) {
    $cands = @()
    if ($explicit) { $cands += $explicit }
    if ($envName -and (Test-Path "Env:$envName")) { $cands += (Get-Item "Env:$envName").Value }
    if ($default) { $cands += $default }
    foreach ($c in $cands) {
        if (-not $c) { continue }
        if (Test-Path -LiteralPath $c) {
            if (Test-Path -LiteralPath $c -PathType Leaf) { return $c }
            $hit = Get-ChildItem -LiteralPath $c -Recurse -Filter $pattern -ErrorAction SilentlyContinue | Select-Object -First 1
            if ($hit) { return $hit.FullName }
        }
    }
    throw "$what not found. Pass it with a parameter or set the environment variable. Last tried: $($cands -join ' | ')"
}

$gcc = Resolve-Tool $MingwRoot 'SAKURA3_MINGW' "$env:LOCALAPPDATA\Sakura3Build\mingw32" 'i686-w64-mingw32-gcc.exe' 'i686-w64-mingw32-gcc.exe'
$mh  = Resolve-Tool $MinHookRoot 'SAKURA3_MINHOOK' "$env:LOCALAPPDATA\Sakura3Build\minhook\minhook-master" 'MinHook.h' 'MinHook.h'
$mh  = Split-Path -Parent (Split-Path -Parent $mh)   # ...\minhook-master\include\MinHook.h -> ...\minhook-master

$outDir = Join-Path $root $Out
New-Item -ItemType Directory -Force -Path $outDir | Out-Null

$cflags = @(
    '-O2', '-s', '-Wall', '-Wno-unused-function',
    '-D_WIN32_WINNT=0x0601', '-DWINVER=0x0601', '-DMH_STATIC',
    "-I$root\src", "-I$mh\include"
)

$mhSrc = @(
    "$mh\src\hook.c", "$mh\src\buffer.c", "$mh\src\trampoline.c",
    "$mh\src\hde\hde32.c", "$mh\src\hde\hde64.c"
)

Write-Host "== gcc      : $gcc"
Write-Host "== minhook  : $mh"

Write-Host "== building S3Hook.dll =="
$hookSrc = @("$root\src\hook.c", "$root\src\log.c") + $mhSrc
$a1 = $cflags + @('-shared', '-o', "$outDir\S3Hook.dll") + $hookSrc + `
      @('-Wl,--enable-stdcall-fixup', '-static-libgcc', '-lkernel32', '-luser32', '-lpsapi', '-lgdi32')
& $gcc @a1
if ($LASTEXITCODE -ne 0) { throw "hook build failed" }

Write-Host "== building Sakura3Launcher.exe =="
$a2 = $cflags + @('-mwindows', '-o', "$outDir\Sakura3Launcher.exe",
                 "$root\src\launcher.c", "$root\src\log.c") + `
      @('-static-libgcc', '-lkernel32', '-luser32')
& $gcc @a2
if ($LASTEXITCODE -ne 0) { throw "launcher build failed" }

Copy-Item "$root\Sakura3.ini" $outDir -Force -ErrorAction SilentlyContinue

Write-Host "== done =="
Get-ChildItem $outDir | Select-Object Name, Length | Format-Table -AutoSize
