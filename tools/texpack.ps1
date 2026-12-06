# texpack.ps1 - texture-level HD pack builder (v2, scale-out)
#
#   powershell -File texpack.ps1 -Texdumps "d1,d2,d3" [-Master ...] [-Limit 200] [-SkipAI] [-Deploy]
#
# For every unique texture in the given texdump dirs it writes one HD tile:
#   <master>\<key>.raw     uint32 w,h + BGRA rows (Scale x size, alpha kept)
# <key> is the runtime key for a FULL-TILE draw (UV normalised to 0..1 by the hook).
# Existing files are never rebuilt, so runs accumulate and can be re-run safely.
param(
    [string[]]$Texdumps = @("D:\Sakura3green-test\Sakura3green\texdump"),
    [string]$Master  = "D:\Sakura3green-test\hdwork\hdpack_tex",
    [string]$Work    = "D:\Sakura3green-test\hdwork\texwork",
    [int]$Scale = 4,
    [int]$Noise = 1,
    [int]$MinW = 16,
    [int]$MinH = 16,
    [int]$MaxW = 512,
    [int]$MaxH = 512,
    [int]$Limit = 0,
    [switch]$SkipAI,
    [switch]$Deploy,
    [string]$Log = "D:\Sakura3green-test\Sakura3Launcher\dist\obs\texpack.log"
)
$ErrorActionPreference = "Continue"
Add-Type -AssemblyName System.Drawing
$tools = "D:\Sakura3green-test\Sakura3Launcher\tools"
$w2x   = "C:\Users\QC\AppData\Local\Sakura3Build\waifu2x\waifu2x-ncnn-vulkan-20220728-windows"
New-Item -ItemType Directory -Force -Path $Master, $Work | Out-Null
function L($m) { "[{0}] {1}" -f (Get-Date -Format 'HH:mm:ss'), $m | Add-Content $Log -Encoding UTF8 }
function Get-Md5($path) {
    # Get-FileHash is unavailable in some hosted runspaces; use .NET directly
    $md5 = [System.Security.Cryptography.MD5]::Create()
    try { $fs = [System.IO.File]::OpenRead($path); return ([BitConverter]::ToString($md5.ComputeHash($fs)) -replace '-','') }
    finally { if ($fs) { $fs.Dispose() }; $md5.Dispose() }
}

$okFmt = @(21, 22, 23, 25, 26)
$jobs = New-Object System.Collections.Generic.List[object]
$seen = @{}
foreach ($dir in $Texdumps) {
    $idx = Join-Path $dir 'index.txt'
    if (-not (Test-Path $idx)) { continue }
    foreach ($line in [System.IO.File]::ReadAllLines($idx)) {
        if ($line -notmatch '^(\d+) ([ts])(\d+)x(\d+) fmt=(\d+) pool=(\d+) pitch=(\d+)') { continue }
        $id = [int]$matches[1]; $pfx = $matches[2]; $w = [int]$matches[3]; $h = [int]$matches[4]
        $fmt = [int]$matches[5]; $pool = [int]$matches[6]; $pitch = [int]$matches[7]
        if ($w -lt $MinW -or $h -lt $MinH -or $w -gt $MaxW -or $h -gt $MaxH) { continue }
        if ($okFmt -notcontains $fmt) { continue }
        if ($pool -eq 0) { continue }
        $file = Join-Path $dir ("{0}{1}_{2}x{3}_f{4}.raw" -f $pfx, $id, $w, $h, $fmt)
        if (-not (Test-Path $file)) { continue }
        if ($seen.ContainsKey($file)) { continue }
        $seen[$file] = 1
        $jobs.Add([pscustomobject]@{ File = $file; W = $w; H = $h; Pitch = $pitch; Fmt = $fmt; Area = ($w * $h) })
    }
}
# big art first: backgrounds before icons
$jobs = @($jobs | Sort-Object -Property Area -Descending)
L ("scan: {0} candidate files from {1} dirs" -f $jobs.Count, $Texdumps.Count)

$made = 0; $skip = 0; $dupe = 0; $fail = 0; $ai = 0
$t0 = Get-Date
$hashSeen = @{}
foreach ($j in $jobs) {
    if ($Limit -gt 0 -and $made -ge $Limit) { L "limit reached ($Limit)"; break }
    if (-not (Test-Path $j.File)) { $skip++; continue }   # dump dir was archived mid-pass
    $md5 = (Get-Md5 $j.File)
    if ($hashSeen.ContainsKey($md5)) { $dupe++; continue }
    $hashSeen[$md5] = 1

    $key = (& "$tools\texkey.exe" $j.File $j.Pitch $j.H).Trim()
    if (-not $key) { $fail++; continue }
    $dst = Join-Path $Master ("{0}.raw" -f $key)
    if (Test-Path $dst) { $skip++; continue }

    $bmp = Join-Path $Work ("{0}.bmp" -f $key)
    $png = Join-Path $Work ("{0}_x{1}.png" -f $key, $Scale)
    $big = Join-Path $Work ("{0}_x{1}.bmp" -f $key, $Scale)
    & "$tools\raw2bmp32.exe" $j.File $bmp $j.W $j.H $j.Pitch $j.Fmt | Out-Null
    if (-not (Test-Path $bmp)) { $fail++; continue }

    if ($SkipAI) {
        & "$tools\up4.exe" $bmp $big $Scale 0.55 | Out-Null
    } else {
        if (Test-Path $png) { Remove-Item $png -Force }
        & "$w2x\waifu2x-ncnn-vulkan.exe" -i $bmp -o $png -n $Noise -s $Scale `
            -m "$w2x\models-upconv_7_anime_style_art_rgb" -f png 2>&1 | Out-Null
        if (-not (Test-Path $png)) { $fail++; Remove-Item $bmp -Force -ErrorAction SilentlyContinue; continue }
        try {
            $b = [System.Drawing.Bitmap]::FromFile($png)
            $b.Save($big, [System.Drawing.Imaging.ImageFormat]::Bmp)
            $b.Dispose()
        } catch { $fail++; continue }
        $ai++
    }
    if (-not (Test-Path $big)) { $fail++; continue }
    & "$tools\bmp2hd.exe" $big $dst | Out-Null
    if (Test-Path $dst) {
        $made++
        Add-Content (Join-Path $Master 'manifest.csv') ("{0},{1},{2},{3},{4}" -f $key, $j.W, $j.H, $j.Fmt, $j.File) -Encoding UTF8
    } else { $fail++ }
    Remove-Item $bmp, $png, $big -Force -ErrorAction SilentlyContinue
    if (($made % 20) -eq 0 -and $made -gt 0) { L ("progress made={0} ai={1} skip={2} dupe={3} fail={4}" -f $made, $ai, $skip, $dupe, $fail) }
}

$total = (Get-ChildItem $Master -File -Filter *.raw).Count
$dt = ((Get-Date) - $t0).TotalSeconds
L ("done: made={0} ai={1} skipped={2} duplicate={3} fail={4} master={5} in {6:N1}s" -f $made, $ai, $skip, $dupe, $fail, $total, $dt)

if ($Deploy) {
    $dest = "D:\Sakura3green-test\Sakura3green\hdpack"
    if (Test-Path $dest -PathType Leaf) { Remove-Item $dest -Force }
    New-Item -ItemType Directory -Force -Path $dest | Out-Null
    Get-ChildItem $Master -File -Filter *.raw | ForEach-Object {
        Copy-Item $_.FullName (Join-Path $dest $_.Name) -Force
    }
    $n = (Get-ChildItem $dest -File -Filter *.raw).Count
    New-Item -ItemType File -Path "D:\Sakura3green-test\Sakura3green\hdreload" -Force | Out-Null
    L ("deployed -> {0} ({1} files), hdreload signalled" -f $dest, $n)
}
