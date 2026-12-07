param(
  [string]$Movie = 'D:\Sakura3green-test\Sakura3green\MOVDATA\OP1.dat',
  [int]$Start = 50,
  [int]$Dur = 10,
  [string]$Out = 'D:\Sakura3green-test\deliverable\OP1_4K_sample.mp4'
)
$ErrorActionPreference = 'Continue'
$py = 'D:\Sakura3green-test\work\.venv\Scripts\python.exe'
$ff = & $py -c "import imageio_ffmpeg;print(imageio_ffmpeg.get_ffmpeg_exe())"
$w2x = 'C:\Users\QC\AppData\Local\Sakura3Build\waifu2x\waifu2x-ncnn-vulkan-20220728-windows\waifu2x-ncnn-vulkan.exe'
$root = 'D:\Sakura3green-test\deliverable\film4k'
$sd = Join-Path $root 'sd'
$x4 = Join-Path $root 'x4'
New-Item -ItemType Directory -Force -Path $sd, $x4 | Out-Null
Remove-Item (Join-Path $sd '*') -Force -ErrorAction SilentlyContinue
Remove-Item (Join-Path $x4 '*') -Force -ErrorAction SilentlyContinue

"[1/4] decode $Start..$($Start+$Dur)s"
& $ff -hide_banner -loglevel error -ss $Start -t $Dur -i $Movie -vf "scale=640:480,setsar=1" -fps_mode passthrough (Join-Path $sd 'f%04d.png')
$n1 = (Get-ChildItem $sd -Filter '*.png').Count
"frames(sd)=$n1"

"[2/4] waifu2x 4x"
& $w2x -i $sd -o $x4 -n 1 -s 4 -m 'models-upconv_7_anime_style_art_rgb' -f png 2>&1 | Select-Object -Last 1
$n2 = (Get-ChildItem $x4 -Filter '*.png').Count
"frames(x4)=$n2"

"[3/4] encode"
& $ff -hide_banner -loglevel error -y -framerate 30 -i (Join-Path $x4 'f%04d.png') -ss ($Start + 0.4) -t $Dur -i $Movie -map 0:v -map 1:a -c:v libx264 -preset medium -crf 18 -pix_fmt yuv420p -c:a aac -b:a 192k -shortest $Out
if (Test-Path $Out) { "[4/4] ok bytes=" + (Get-Item $Out).Length } else { "[4/4] FAILED" }
