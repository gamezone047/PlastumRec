param([string]$OutputDirectory='G:\Codex\Temp\plastumrec-overhead-tests')
$ErrorActionPreference='Stop'
$root=Split-Path $PSScriptRoot -Parent
& (Join-Path $PSScriptRoot 'build-game-tests.ps1') -OutputDirectory $OutputDirectory -FixtureOnly
$vcvars="${env:ProgramFiles(x86)}\Microsoft Visual Studio\2017\Community\VC\Auxiliary\Build\vcvars64.bat"
$vswhere="${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
if(Test-Path -LiteralPath $vswhere) {
    $vs=& $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if($vs) { $vcvars=Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat' }
}
if(!(Test-Path -LiteralPath $vcvars)) { throw 'Visual C++ Build Tools were not found.' }
$hook=Join-Path $root 'build\PlastumRecCapture.dll'
if(!(Test-Path -LiteralPath $hook)) { throw 'Build the capture helper first.' }
$resource=Join-Path $OutputDirectory 'overhead-test.rc'
[IO.File]::WriteAllText($resource,'205 RCDATA "'+$hook.Replace('\','\\')+'"'+[Environment]::NewLine)
$command=@"
@echo off
call "$vcvars" >nul
if errorlevel 1 exit /b 1
cd /d "$OutputDirectory"
rc /nologo /fo overhead-test.res "$resource"
if errorlevel 1 exit /b 1
cl /nologo /std:c++17 /EHsc /O2 /MT /W4 /utf-8 /DUNICODE /D_UNICODE /DNOMINMAX /DWIN32_LEAN_AND_MEAN "$root\tests\recording_overhead.cpp" overhead-test.res /Fe:RecordingOverhead.exe /link user32.lib gdi32.lib ole32.lib oleaut32.lib uuid.lib d3d11.lib dxgi.lib mfplat.lib mf.lib mfuuid.lib wmcodecdspuuid.lib winmm.lib propsys.lib
"@
$file=Join-Path $OutputDirectory 'build-overhead.cmd'
[IO.File]::WriteAllText($file,$command)
& $env:ComSpec /c $file
if($LASTEXITCODE -ne 0) { throw 'Recording overhead test build failed.' }
