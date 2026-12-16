# Render Assets\logo.svg to Assets\logo.png (Edge headless, transparent) and build Assets\app.ico
param([string]$Svg = (Join-Path $PSScriptRoot '..\Assets\logo.svg'))
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
$assets = Join-Path $PSScriptRoot '..\Assets'
$png = Join-Path $assets 'logo.png'
$edge = "${env:ProgramFiles(x86)}\Microsoft\Edge\Application\msedge.exe"
if (-not (Test-Path $edge)) { throw 'msedge.exe not found; render logo.svg to Assets\logo.png manually' }
$svgFull = (Resolve-Path $Svg).Path.Replace('\','/')
$html = Join-Path $env:TEMP 'logo-render.html'
"<html><body style='margin:0;background:transparent'><img src='file:///$svgFull' width='512' height='512'></body></html>" | Set-Content $html -Encoding utf8
Remove-Item $png -ErrorAction SilentlyContinue
& $edge --headless=new --disable-gpu --hide-scrollbars --default-background-color=00000000 --window-size=512,512 --screenshot="$png" "file:///$($html.Replace('\','/'))" | Out-Null
Start-Sleep 2
if (-not (Test-Path $png)) { throw 'render failed' }
$img = [System.Drawing.Image]::FromFile($png)
$sizes = 16,32,48,64,128,256
$ms = New-Object System.IO.MemoryStream
$bw = New-Object System.IO.BinaryWriter($ms)
$bw.Write([uint16]0); $bw.Write([uint16]1); $bw.Write([uint16]$sizes.Count)
$pngs = @()
foreach ($s in $sizes) {
  $bmp = New-Object System.Drawing.Bitmap $s,$s,([System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
  $g = [System.Drawing.Graphics]::FromImage($bmp)
  $g.InterpolationMode = 'HighQualityBicubic'; $g.Clear([System.Drawing.Color]::Transparent)
  $g.DrawImage($img, 0, 0, $s, $s); $g.Dispose()
  $p = New-Object System.IO.MemoryStream
  $bmp.Save($p, [System.Drawing.Imaging.ImageFormat]::Png); $bmp.Dispose()
  $pngs += ,($p.ToArray())
}
$offset = 6 + 16*$sizes.Count
for ($i=0; $i -lt $sizes.Count; $i++) {
  $s = $sizes[$i]; $d = if ($s -ge 256) {0} else {$s}
  $bw.Write([byte]$d); $bw.Write([byte]$d); $bw.Write([byte]0); $bw.Write([byte]0)
  $bw.Write([uint16]1); $bw.Write([uint16]32)
  $bw.Write([uint32]$pngs[$i].Length); $bw.Write([uint32]$offset)
  $offset += $pngs[$i].Length
}
foreach ($b in $pngs) { $bw.Write($b) }
$bw.Flush()
[System.IO.File]::WriteAllBytes((Join-Path $assets 'app.ico'), $ms.ToArray())
$img.Dispose()
Write-Host "OK: $assets"
