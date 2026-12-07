param([string]$OutputDirectory='G:\Codex\Temp\plastumrec-window-budget-tests')
$ErrorActionPreference='Stop'
$root=Split-Path $PSScriptRoot -Parent
$vswhere="${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs=if(Test-Path -LiteralPath $vswhere) { & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath }
if(!$vs) { $vs="${env:ProgramFiles(x86)}\Microsoft Visual Studio\2017\Community" }
$vcvars=Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'
if(!(Test-Path -LiteralPath $vcvars)) { throw 'Visual C++ Build Tools were not found.' }
New-Item -ItemType Directory -Force $OutputDirectory | Out-Null
$command=@"
@echo off
call "$vcvars" >nul
if errorlevel 1 exit /b 1
cd /d "$OutputDirectory"
cl /nologo /std:c++17 /EHsc /O2 /MT /W4 /utf-8 /DUNICODE /D_UNICODE /DNOMINMAX /DWIN32_LEAN_AND_MEAN "$root\tests\window_copy_budget_test.cpp" /Fe:WindowCopyBudgetTest.exe /link user32.lib gdi32.lib d3d11.lib dxgi.lib
"@
$file=Join-Path $OutputDirectory 'build-window-copy-budget-test.cmd'
[IO.File]::WriteAllText($file,$command)
& $env:ComSpec /c $file
if($LASTEXITCODE -ne 0) { throw 'Window-copy budget test build failed.' }
