param([string]$TemporaryRoot = 'G:\Codex\Temp')
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$compiler = Get-ChildItem "${env:ProgramFiles(x86)}\Windows Kits\10\bin\*\x64\fxc.exe" | Sort-Object FullName -Descending | Select-Object -First 1
if (!$compiler) { throw 'Install a Windows SDK containing the x64 fxc shader compiler.' }
$temporary = Join-Path $TemporaryRoot ('plastumrec-brightness-shaders-' + [Guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Force $temporary | Out-Null
try {
    $vertex = Join-Path $temporary 'brightness_vertex.hpp'
    $pixel = Join-Path $temporary 'brightness_pixel.hpp'
    & $compiler.FullName /nologo /O3 /T vs_4_0 /E vertexMain /Fh $vertex /Vn brightnessVertex "$root\src\brightness.hlsl"
    if ($LASTEXITCODE -ne 0) { throw 'Brightness vertex shader compilation failed.' }
    & $compiler.FullName /nologo /O3 /T ps_4_0 /E pixelMain /Fh $pixel /Vn brightnessPixel "$root\src\brightness.hlsl"
    if ($LASTEXITCODE -ne 0) { throw 'Brightness pixel shader compilation failed.' }
    $text = "// Generated from brightness.hlsl with fxc /O3 (vs_4_0 / ps_4_0).`r`n" + (Get-Content -LiteralPath $vertex -Raw) + (Get-Content -LiteralPath $pixel -Raw)
    [IO.File]::WriteAllText("$root\src\brightness_shaders.hpp",$text)
} finally {
    # Delete only the two explicitly named compiler intermediates we created.
    foreach ($file in @('brightness_vertex.hpp','brightness_pixel.hpp')) {
        $path = Join-Path $temporary $file
        if (Test-Path -LiteralPath $path) { Remove-Item -LiteralPath $path -Force }
    }
    Remove-Item -LiteralPath $temporary
}
