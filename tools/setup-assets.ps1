# Copy logo into Assets and convert to multi-size app.ico (PNG-embedded entries)
Add-Type -AssemblyName System.Drawing
$src = 'D:\AI-Prg\WRAP-logo.png'
$assets = Join-Path $PSScriptRoot '..\Assets'
New-Item -ItemType Directory -Force $assets | Out-Null
Copy-Item $src (Join-Path $assets 'WRAP-logo.png') -Force
$img = [System.Drawing.Image]::FromFile($src)
$sizes = 16,32,48,64,128,256
$ms = New-Object System.IO.MemoryStream
$bw = New-Object System.IO.BinaryWriter($ms)
$bw.Write([uint16]0); $bw.Write([uint16]1); $bw.Write([uint16]$sizes.Count)
$pngs = @()
foreach ($s in $sizes) {
  $bmp = New-Object System.Drawing.Bitmap $s,$s,([System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
  $g = [System.Drawing.Graphics]::FromImage($bmp)
  $g.InterpolationMode = 'HighQualityBicubic'; $g.Clear([System.Drawing.Color]::Transparent)
  $r = [Math]::Min($s/$img.Width, $s/$img.Height)
  $w = [int]($img.Width*$r); $h = [int]($img.Height*$r)
  $g.DrawImage($img, [int](($s-$w)/2), [int](($s-$h)/2), $w, $h); $g.Dispose()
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
