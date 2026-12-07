param([string]$OutputDirectory = 'G:\Codex\Temp\plastumrec-game-tests', [switch]$FixtureOnly, [switch]$SkipFixture,
      [switch]$ReuseHelper)
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = if (Test-Path $vswhere) { & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath }
if (!$vs) {
    $legacy = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\2017\Community"
    if (Test-Path "$legacy\VC\Auxiliary\Build\vcvars64.bat") { $vs = $legacy }
    else { throw 'Install Visual C++ Build Tools.' }
}
New-Item -ItemType Directory -Force $OutputDirectory | Out-Null
$OutputDirectory = (Resolve-Path -LiteralPath $OutputDirectory).Path
$vcvars = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'
$command = @"
@echo off
call "$vcvars" >nul
if errorlevel 1 exit /b 1
cd /d "$OutputDirectory"
"@
if (!$SkipFixture) {
    $command += [Environment]::NewLine + @"
cl /nologo /std:c++17 /EHsc /O2 /MT /W4 /utf-8 /DUNICODE /D_UNICODE /DNOMINMAX /DWIN32_LEAN_AND_MEAN "$root\tests\game_fixture.cpp" /Fe:"$OutputDirectory\GameFixture.exe" /link user32.lib d3d11.lib d3d12.lib d3dcompiler.lib dxgi.lib winmm.lib
if errorlevel 1 exit /b 1
"@
}
if (!$FixtureOnly) {
    if (!$ReuseHelper) { & (Join-Path $PSScriptRoot 'build-game-hook.ps1') }
    $hook = Join-Path $root 'build\PlastumRecCapture.dll'
    if (!(Test-Path -LiteralPath $hook)) { throw 'Build PlastumRecCapture.dll first, or pass -FixtureOnly.' }
    $resource = Join-Path $OutputDirectory 'game-hook-test.rc'
    [IO.File]::WriteAllText($resource, '205 RCDATA "' + $hook.Replace('\','\\') + '"' + [Environment]::NewLine)
    $command += [Environment]::NewLine + @"
rc /nologo /fo game-hook-test.res "$resource"
if errorlevel 1 exit /b 1
cl /nologo /std:c++17 /EHsc /O2 /MT /W4 /utf-8 /DUNICODE /D_UNICODE /DNOMINMAX /DWIN32_LEAN_AND_MEAN "$root\tests\game_capture_test.cpp" game-hook-test.res /Fe:"$OutputDirectory\GameCaptureTest.exe" /link user32.lib gdi32.lib ole32.lib oleaut32.lib uuid.lib d3d11.lib dxgi.lib mfplat.lib mf.lib mfuuid.lib wmcodecdspuuid.lib winmm.lib propsys.lib
if errorlevel 1 exit /b 1
cl /nologo /std:c++17 /EHsc /O2 /MT /W4 /utf-8 /DUNICODE /D_UNICODE /DNOMINMAX /DWIN32_LEAN_AND_MEAN "$root\tests\game_lifecycle.cpp" game-hook-test.res /Fe:"$OutputDirectory\GameLifecycle.exe" /link user32.lib gdi32.lib ole32.lib oleaut32.lib uuid.lib d3d11.lib dxgi.lib mfplat.lib mf.lib mfuuid.lib wmcodecdspuuid.lib winmm.lib propsys.lib
if errorlevel 1 exit /b 1
"@
}
$file = Join-Path $OutputDirectory 'build-game-tests.cmd'
[IO.File]::WriteAllText($file, $command)
& $env:ComSpec /c $file
if ($LASTEXITCODE -ne 0) { throw 'Game fixture build failed.' }
if (!$SkipFixture) { Write-Host "Built $OutputDirectory\GameFixture.exe" }
if (!$FixtureOnly) { Write-Host "Built $OutputDirectory\GameCaptureTest.exe" }
