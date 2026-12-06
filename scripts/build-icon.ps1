# Package the generated PNG as a multi-resolution Windows icon without sidecar assets at runtime.
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
$root = Split-Path $PSScriptRoot -Parent
$source = [Drawing.Image]::FromFile((Join-Path $root 'assets\icon-generated.png'))
$sizes = @(16,24,32,48,64,128,256)
$payloads = @()
foreach ($size in $sizes) {
    $bitmap = New-Object Drawing.Bitmap $size,$size
    $graphics = [Drawing.Graphics]::FromImage($bitmap)
    $graphics.InterpolationMode = 'HighQualityBicubic'
    $graphics.Clear([Drawing.Color]::Transparent)
    $graphics.DrawImage($source,0,0,$size,$size)
    $memory = New-Object IO.MemoryStream
    $bitmap.Save($memory,[Drawing.Imaging.ImageFormat]::Png)
    $payloads += ,$memory.ToArray()
    $memory.Dispose(); $graphics.Dispose(); $bitmap.Dispose()
}
$source.Dispose()
$file = [IO.File]::Create((Join-Path $root 'assets\app-generated.ico'))
$writer = New-Object IO.BinaryWriter $file
$writer.Write([uint16]0); $writer.Write([uint16]1); $writer.Write([uint16]$sizes.Count)
$offset = 6 + 16 * $sizes.Count
for ($i=0; $i -lt $sizes.Count; $i++) {
    $dim = $sizes[$i] % 256
    $writer.Write([byte]$dim); $writer.Write([byte]$dim); $writer.Write([byte]0); $writer.Write([byte]0)
    $writer.Write([uint16]1); $writer.Write([uint16]32)
    $writer.Write([uint32]$payloads[$i].Length); $writer.Write([uint32]$offset)
    $offset += $payloads[$i].Length
}
foreach ($payload in $payloads) { $writer.Write([byte[]]$payload) }
$writer.Dispose()
