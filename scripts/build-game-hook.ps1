$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (!$vs) { $vs = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\2017\Community" }
$vcvars = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'
New-Item -ItemType Directory -Force "$root\build" | Out-Null
$command = @"
@echo off
call "$vcvars" >nul
if errorlevel 1 exit /b 1
cd /d "$root\build"
cl /nologo /O2 /MT /W3 /DWIN32_LEAN_AND_MEAN /D_CRT_SECURE_NO_WARNINGS /c "$root\third_party\minhook\src\buffer.c" "$root\third_party\minhook\src\hook.c" "$root\third_party\minhook\src\trampoline.c" "$root\third_party\minhook\src\hde\hde64.c"
if errorlevel 1 exit /b 1
cl /nologo /std:c++17 /EHsc /O2 /MT /W4 /utf-8 /DUNICODE /D_UNICODE /DNOMINMAX /DWIN32_LEAN_AND_MEAN /LD "$root\src\game_hook.cpp" buffer.obj hook.obj trampoline.obj hde64.obj /Fe:PlastumRecCapture.dll /link user32.lib d3d11.lib d3d12.lib dxgi.lib
"@
$file = Join-Path $root 'build\compile-game-hook.cmd'
[IO.File]::WriteAllText($file, $command)
& $env:ComSpec /c $file
if ($LASTEXITCODE -ne 0) { throw 'Game capture helper build failed.' }
