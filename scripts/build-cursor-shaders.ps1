$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$compiler = Get-ChildItem "${env:ProgramFiles(x86)}\Windows Kits\10\bin\*\x64\fxc.exe" | Sort-Object FullName -Descending | Select-Object -First 1
if (!$compiler) { throw 'Install a Windows SDK containing the x64 fxc shader compiler.' }
New-Item -ItemType Directory -Force "$root\build" | Out-Null
& $compiler.FullName /nologo /T vs_4_0 /E vertexMain /Fh "$root\build\cursor_vertex.hpp" /Vn cursorVertex "$root\src\cursor.hlsl"
if ($LASTEXITCODE -ne 0) { throw 'Cursor vertex shader compilation failed.' }
& $compiler.FullName /nologo /T ps_4_0 /E pixelMain /Fh "$root\build\cursor_pixel.hpp" /Vn cursorPixel "$root\src\cursor.hlsl"
if ($LASTEXITCODE -ne 0) { throw 'Cursor pixel shader compilation failed.' }
$text = "// Generated from cursor.hlsl with fxc (vs_4_0 / ps_4_0).`r`n" + (Get-Content "$root\build\cursor_vertex.hpp" -Raw) + (Get-Content "$root\build\cursor_pixel.hpp" -Raw)
[IO.File]::WriteAllText("$root\src\cursor_shaders.hpp",$text)
