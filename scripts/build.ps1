$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
& (Join-Path $PSScriptRoot 'build-game-hook.ps1')
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
if (!(Test-Path $vswhere)) { throw 'Install Visual Studio Build Tools with Desktop development with C++.' }
$vs = & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (!$vs) {
    $legacy = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\2017\Community"
    if (Test-Path "$legacy\VC\Auxiliary\Build\vcvars64.bat") { $vs = $legacy }
    else { throw 'No Visual C++ compiler found. Install the Desktop development with C++ workload.' }
}
New-Item -ItemType Directory -Force "$root\build", "$root\bin" | Out-Null
$vcvars = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'
$build = @"
@echo off
call "$vcvars" >nul
if errorlevel 1 exit /b 1
cd /d "$root\build"
rc /nologo /i "$root" /fo app.res "$root\src\app.rc"
if errorlevel 1 exit /b 1
cl /nologo /std:c++17 /EHsc /O2 /MT /W4 /utf-8 /DUNICODE /D_UNICODE /DNOMINMAX /DWIN32_LEAN_AND_MEAN "$root\src\main.cpp" app.res /Fe:"$root\bin\PlastumRec.exe" /link /SUBSYSTEM:WINDOWS /MANIFEST:EMBED user32.lib gdi32.lib comctl32.lib ole32.lib oleaut32.lib shell32.lib uuid.lib gdiplus.lib d3d11.lib dxgi.lib mfplat.lib mf.lib mfuuid.lib wmcodecdspuuid.lib winmm.lib propsys.lib winhttp.lib bcrypt.lib uxtheme.lib dwmapi.lib
"@
$file = Join-Path $root 'build\compile.cmd'
[IO.File]::WriteAllText($file, $build)
& $env:ComSpec /c $file
if ($LASTEXITCODE -ne 0) { throw 'Build failed.' }
Write-Host "Built $root\bin\PlastumRec.exe"
