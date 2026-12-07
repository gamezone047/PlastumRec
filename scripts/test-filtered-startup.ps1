param(
    [string]$OutputDirectory = 'G:\Codex\Temp\plastumrec-game-tests',
    [string]$Ffmpeg = 'G:\Codex\Temp\plastumrec-test-tools\ffmpeg.exe',
    [ValidateSet('both','dx11','dx12')][string]$Renderer = 'both',
    [switch]$ExpectTimeout,
    [switch]$Quiet
)
$ErrorActionPreference = 'Stop'
if($Quiet) { $env:PLASTUMREC_TEST_OFFSCREEN='1' }
. (Join-Path $PSScriptRoot 'game-test-process.ps1')
if (!('PlastumRecFilteredPumpNative' -as [type])) {
    Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
using System.Text;
public static class PlastumRecFilteredPumpNative {
    [DllImport("user32.dll", SetLastError=true)] public static extern IntPtr SendMessageTimeoutW(IntPtr window,uint message,UIntPtr wp,IntPtr lp,uint flags,uint timeout,out UIntPtr result);
    [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr window,out uint pid);
    [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetClassNameW(IntPtr window,StringBuilder name,int count);
}
'@
}
$root = Split-Path $PSScriptRoot -Parent
$runId = (Get-Date -Format 'yyyyMMdd-HHmmss-fff') + '-' + [Guid]::NewGuid().ToString('N').Substring(0,8)
$renderers = if ($Renderer -eq 'both') { @('dx11','dx12') } else { @($Renderer) }
foreach ($api in $renderers) {
    $folder = Join-Path $OutputDirectory "filtered-$api-$runId"
    New-Item -ItemType Directory -Force $folder | Out-Null
    $fixtureLog = Join-Path $folder 'fixture.log'
    $fixtureError = Join-Path $folder 'fixture.err'
    $fixture = Start-Process -FilePath (Join-Path $OutputDirectory 'GameFixture.exe') -ArgumentList @($api,'35','filtered') -WindowStyle Hidden -PassThru -RedirectStandardOutput $fixtureLog -RedirectStandardError $fixtureError
    $capture = $null
    $fixtureWindow = [IntPtr]::Zero
    try {
        for ($attempt=0;$attempt -lt 50;++$attempt) {
            if ([PlastumRecFixtureProcess]::WaitForSingleObject($fixture.Handle,0) -ne 258) { throw 'Fixture exited during startup.' }
            if (Test-Path -LiteralPath $fixtureLog) {
                $ready = Select-String -LiteralPath $fixtureLog -Pattern '^READY .*hwnd=(\d+)'
                if ($ready) { $fixtureWindow=[IntPtr]([Int64]$ready.Matches[0].Groups[1].Value); break }
            }
            Start-Sleep -Milliseconds 100
        }
        if ($fixtureWindow -eq [IntPtr]::Zero) { throw 'Fixture did not report its window.' }
        $clip=Join-Path $folder 'capture.mp4'
        $captureLog=Join-Path $folder 'capture.log'
        $captureError=Join-Path $folder 'capture.err'
        $capture=Start-Process -FilePath (Join-Path $OutputDirectory 'GameCaptureTest.exe') -ArgumentList @($fixture.Id,('"'+$clip+'"')) -WindowStyle Hidden -PassThru -RedirectStandardOutput $captureLog -RedirectStandardError $captureError
        $wait=[PlastumRecFixtureProcess]::WaitForSingleObject($capture.Handle,25000)
        Get-Content -LiteralPath $captureLog
        Get-Content -LiteralPath $captureError
        if ($wait -ne 0) { throw "Capture test did not terminate: native wait=$wait." }
        [uint32]$code=0
        if (![PlastumRecFixtureProcess]::GetExitCodeProcess($capture.Handle,[ref]$code)) { throw 'Read capture exit code failed.' }
        if ($ExpectTimeout) {
            if ($code -eq 0 -or !(Select-String -LiteralPath $captureError -Pattern 'No supported DirectX frames|did not start its capture helper' -Quiet)) { throw 'Expected the original filtered-message bootstrap failure.' }
            if (Test-Path -LiteralPath $clip) { throw 'Failed startup unexpectedly created a recording.' }
            Write-Output "REPRODUCED: $api filtered pump prevented the original queued-message bootstrap."
        } else {
            if ($code -ne 0) { throw "Filtered startup capture failed: $code." }
            & $Ffmpeg -v error -i $clip -f null -
            if ($LASTEXITCODE -ne 0) { throw 'Filtered startup recording failed full decoding.' }
            & py -3 (Join-Path $root 'tests\verify_motion.py') $clip --ffmpeg $Ffmpeg --mode game --min-changes 300 --max-hold-frames 3
            if ($LASTEXITCODE -ne 0) { throw 'Filtered startup recording failed content verification.' }
            Write-Output "PASS: $api filtered-message capture and full decode."
        }
    } finally {
        if ($capture) {
            if ([PlastumRecFixtureProcess]::WaitForSingleObject($capture.Handle,0) -eq 258) {
                [void][PlastumRecFixtureProcess]::TerminateProcess($capture.Handle,1)
                [void][PlastumRecFixtureProcess]::WaitForSingleObject($capture.Handle,5000)
            }
            $capture.Dispose()
        }
        try {
            if ($fixtureWindow -ne [IntPtr]::Zero -and [PlastumRecFixtureProcess]::WaitForSingleObject($fixture.Handle,0) -eq 258) {
                [uint32]$owner=0
                [void][PlastumRecFilteredPumpNative]::GetWindowThreadProcessId($fixtureWindow,[ref]$owner)
                $class=New-Object Text.StringBuilder 80
                [void][PlastumRecFilteredPumpNative]::GetClassNameW($fixtureWindow,$class,$class.Capacity)
                if ($owner -eq $fixture.Id -and $class.ToString() -eq 'PlastumRecGameFixture') {
                    [UIntPtr]$result=[UIntPtr]::Zero
                    [void][PlastumRecFilteredPumpNative]::SendMessageTimeoutW($fixtureWindow,0x10,[UIntPtr]::Zero,[IntPtr]::Zero,0x22,2000,[ref]$result)
                }
            }
            Complete-GameTestFixture $fixture
        } finally { $fixture.Dispose() }
    }
}
