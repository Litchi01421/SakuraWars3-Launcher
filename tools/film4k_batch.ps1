param(
  [string]$Filter = 'OP*.dat',
  [int]$MaxFiles = 99,
  [int]$Crf = 18,
  [switch]$KeepFrames
)
$ErrorActionPreference = 'Continue'
$py  = 'D:\Sakura3green-test\work\.venv\Scripts\python.exe'
$ff  = & $py -c "import imageio_ffmpeg;print(imageio_ffmpeg.get_ffmpeg_exe())"
$w2x = 'C:\Users\QC\AppData\Local\Sakura3Build\waifu2x\waifu2x-ncnn-vulkan-20220728-windows\waifu2x-ncnn-vulkan.exe'
$src = 'D:\Sakura3green-test\Sakura3green\MOVDATA'
$outDir = 'D:\Sakura3green-test\deliverable\film4k_out'
$work = 'D:\Sakura3green-test\deliverable\film4k_work'
$log  = 'D:\Sakura3green-test\Sakura3Launcher\dist\obs\film4k_batch.log'
New-Item -ItemType Directory -Force -Path $outDir, $work, (Join-Path $work 'sd'), (Join-Path $work 'x4') | Out-Null
function L($m) { $line = "[{0}] {1}" -f (Get-Date -Format 'HH:mm:ss'), $m; $line | Tee-Object -FilePath $log -Append }

$files = Get-ChildItem $src -Filter $Filter | Sort-Object Name | Select-Object -First $MaxFiles
L "batch start filter=$Filter files=$($files.Count) crf=$Crf"
$i = 0
foreach ($f in $files) {
  if (Test-Path 'D:\Sakura3green-test\deliverable\STOP') { L 'STOP file found, abort'; break }
  $i++
  $out = Join-Path $outDir ($f.BaseName + '_4k.mp4')
  if ((Test-Path $out) -and (Get-Item $out).Length -gt 100000) { L "[$i/$($files.Count)] skip $($f.Name) (exists)"; continue }
  $sd = Join-Path $work 'sd'; $x4 = Join-Path $work 'x4'
  Remove-Item (Join-Path $sd '*') -Force -ErrorAction SilentlyContinue
  Remove-Item (Join-Path $x4 '*') -Force -ErrorAction SilentlyContinue
  $t0 = Get-Date
  L "[$i/$($files.Count)] $($f.Name) $( [math]::Round($f.Length/1MB,1) ) MB"
  & $ff -hide_banner -loglevel error -i $f.FullName -vf "scale=640:480,setsar=1" -fps_mode passthrough (Join-Path $sd 'f%05d.png')
  $n = (Get-ChildItem $sd -Filter '*.png').Count
  if ($n -eq 0) { L "  decode failed"; continue }
  & $w2x -i $sd -o $x4 -n 1 -s 4 -m 'models-upconv_7_anime_style_art_rgb' -f png -j 1:2:1 2>&1 | Out-Null
  $n2 = (Get-ChildItem $x4 -Filter '*.png').Count
  L "  frames sd=$n x4=$n2"
  & $ff -hide_banner -loglevel error -y -framerate 30 -i (Join-Path $x4 'f%05d.png') -i $f.FullName `
    -map 0:v -map 1:a -c:v libx264 -preset medium -crf $Crf -pix_fmt yuv420p -c:a aac -b:a 192k -shortest $out
  if (Test-Path $out) {
    $sec = [int]((Get-Date) - $t0).TotalSeconds
    L "  ok $((Get-Item $out).Name) $([math]::Round((Get-Item $out).Length/1MB,1)) MB in ${sec}s"
  } else { L '  ENCODE FAILED' }
}
L 'batch done'
