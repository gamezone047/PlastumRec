param([switch]$CaptureDiagnostics)
$ErrorActionPreference = 'Stop'
$diagnosticDefine = if ($CaptureDiagnostics) { '/DPLASTUMREC_CAPTURE_PROFILE' } else { '' }
$root = Split-Path $PSScriptRoot -Parent
$vcvars = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\2017\Community\VC\Auxiliary\Build\vcvars64.bat"
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
if (Test-Path $vswhere) {
    $vs = & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if ($vs) { $vcvars = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat' }
}
New-Item -ItemType Directory -Force "$root\build" | Out-Null
$content = @"
@echo off
call "$vcvars" >nul
if errorlevel 1 exit /b 1
cd /d "$root\build"
cl /nologo /std:c++17 /EHsc /O2 /MT /W4 /utf-8 /DUNICODE /D_UNICODE /DNOMINMAX /DWIN32_LEAN_AND_MEAN "$root\tests\native_smoke.cpp" /Fe:NativeSmoke.exe /link user32.lib gdi32.lib ole32.lib oleaut32.lib uuid.lib d3d11.lib dxgi.lib mfplat.lib mf.lib mfuuid.lib wmcodecdspuuid.lib winmm.lib propsys.lib
if errorlevel 1 exit /b 1
cl /nologo /std:c++17 /EHsc /O2 /MT /W4 /utf-8 /DUNICODE /D_UNICODE /DNOMINMAX /DWIN32_LEAN_AND_MEAN "$root\tests\cursor_test.cpp" /Fe:CursorTest.exe /link user32.lib gdi32.lib d3d11.lib dxgi.lib ole32.lib mfplat.lib mfuuid.lib
if errorlevel 1 exit /b 1
cl /nologo /std:c++17 /EHsc /O2 /MT /W4 /utf-8 /DUNICODE /D_UNICODE /DNOMINMAX /DWIN32_LEAN_AND_MEAN "$root\tests\updater_tests.cpp" /Fe:UpdaterTests.exe /link user32.lib shell32.lib winhttp.lib bcrypt.lib
if errorlevel 1 exit /b 1
cl /nologo /std:c++17 /EHsc /O2 /MT /W4 /utf-8 /DUNICODE /D_UNICODE /DNOMINMAX /DWIN32_LEAN_AND_MEAN $diagnosticDefine "$root\tests\engine_smoke.cpp" /Fe:EngineSmoke.exe /link user32.lib gdi32.lib ole32.lib oleaut32.lib uuid.lib d3d11.lib dxgi.lib mfplat.lib mf.lib mfuuid.lib wmcodecdspuuid.lib winmm.lib propsys.lib
if errorlevel 1 exit /b 1
rc /nologo /i "$root" /fo app.res "$root\src\app.rc"
if errorlevel 1 exit /b 1
cl /nologo /std:c++17 /EHsc /O2 /MT /W4 /utf-8 /DUNICODE /D_UNICODE /DNOMINMAX /DWIN32_LEAN_AND_MEAN "$root\tests\ui_contract.cpp" app.res /Fe:UiContract.exe /link user32.lib gdi32.lib ole32.lib oleaut32.lib uuid.lib d3d11.lib dxgi.lib mfplat.lib mf.lib mfuuid.lib wmcodecdspuuid.lib winmm.lib propsys.lib comctl32.lib shell32.lib gdiplus.lib winhttp.lib bcrypt.lib uxtheme.lib dwmapi.lib
if errorlevel 1 exit /b 1
cl /nologo /std:c++17 /EHsc /O2 /MT /W4 /utf-8 /DUNICODE /D_UNICODE /DNOMINMAX /DWIN32_LEAN_AND_MEAN "$root\tests\ui_preview.cpp" app.res /Fe:UiPreview.exe /link user32.lib gdi32.lib ole32.lib oleaut32.lib uuid.lib d3d11.lib dxgi.lib mfplat.lib mf.lib mfuuid.lib wmcodecdspuuid.lib winmm.lib propsys.lib comctl32.lib shell32.lib gdiplus.lib winhttp.lib bcrypt.lib uxtheme.lib dwmapi.lib
if errorlevel 1 exit /b 1
cl /nologo /std:c++17 /EHsc /O2 /MT /W4 /utf-8 /DUNICODE /D_UNICODE /DNOMINMAX /DWIN32_LEAN_AND_MEAN "$root\tests\desktop_motion.cpp" /Fe:DesktopMotion.exe /link user32.lib gdi32.lib ole32.lib oleaut32.lib uuid.lib d3d11.lib dxgi.lib mfplat.lib mf.lib mfuuid.lib wmcodecdspuuid.lib winmm.lib propsys.lib
if errorlevel 1 exit /b 1
cl /nologo /std:c++17 /EHsc /O2 /MT /W4 /utf-8 /DUNICODE /D_UNICODE /DNOMINMAX /DWIN32_LEAN_AND_MEAN /DPLASTUMREC_TEST_LEGACY "$root\tests\desktop_motion.cpp" /Fe:DesktopMotionLegacy.exe /link user32.lib gdi32.lib ole32.lib oleaut32.lib uuid.lib d3d11.lib dxgi.lib mfplat.lib mf.lib mfuuid.lib wmcodecdspuuid.lib winmm.lib propsys.lib
if errorlevel 1 exit /b 1
cl /nologo /std:c++17 /EHsc /O2 /MT /W4 /utf-8 /DUNICODE /D_UNICODE /DNOMINMAX /DWIN32_LEAN_AND_MEAN "$root\tests\motion_test.cpp" /Fe:MotionTest.exe /link user32.lib gdi32.lib ole32.lib oleaut32.lib uuid.lib d3d11.lib dxgi.lib mfplat.lib mf.lib mfuuid.lib wmcodecdspuuid.lib winmm.lib propsys.lib
"@
$file = Join-Path $root 'build\compile-smoke.cmd'
[IO.File]::WriteAllText($file,$content)
& $env:ComSpec /c $file
if ($LASTEXITCODE -ne 0) { throw 'Smoke-test build failed.' }
