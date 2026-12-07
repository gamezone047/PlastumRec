param([string]$OutputDirectory = 'G:\Codex\Temp\plastumrec-game-tests')
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = if (Test-Path $vswhere) { & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath }
if (!$vs) { $vs = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\2017\Community" }
$vcvars = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'
if (!(Test-Path -LiteralPath $vcvars)) { throw 'Install Visual C++ Build Tools.' }
New-Item -ItemType Directory -Force $OutputDirectory | Out-Null
$OutputDirectory = (Resolve-Path -LiteralPath $OutputDirectory).Path
$command = @"
@echo off
call "$vcvars" >nul
if errorlevel 1 exit /b 1
cd /d "$OutputDirectory"
cl /nologo /std:c++17 /EHsc /O2 /MT /W4 /utf-8 /DUNICODE /D_UNICODE /DNOMINMAX /DWIN32_LEAN_AND_MEAN "$root\tests\gpu_load.cpp" /Fe:"$OutputDirectory\GpuLoad.exe" /link user32.lib d3d11.lib d3dcompiler.lib winmm.lib
if errorlevel 1 exit /b 1
"@
$file = Join-Path $OutputDirectory 'build-gpu-load.cmd'
[IO.File]::WriteAllText($file, $command)
& $env:ComSpec /c $file
if ($LASTEXITCODE -ne 0) { throw 'GPU-load fixture build failed.' }
Write-Host "Built $OutputDirectory\GpuLoad.exe"
