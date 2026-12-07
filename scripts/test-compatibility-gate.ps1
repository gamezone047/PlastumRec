param([string]$OutputDirectory='G:\Codex\Temp\plastumrec-game-tests')
$ErrorActionPreference='Stop'
. (Join-Path $PSScriptRoot 'game-test-process.ps1')
$test=Join-Path $OutputDirectory 'GameCaptureTest.exe'
$run=Join-Path $OutputDirectory ('compatibility-policy-'+[Guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $run | Out-Null
function Invoke-PolicyTest {
    param([string[]]$Arguments,[string]$Name,[string]$Expected)
    $log=Join-Path $run "$Name.log"; $errors=Join-Path $run "$Name.err"
    $process=Start-Process -FilePath $test -ArgumentList $Arguments -WindowStyle Hidden -PassThru -RedirectStandardOutput $log -RedirectStandardError $errors
    $handle=$process.Handle
    try {
        $wait=[PlastumRecFixtureProcess]::WaitForSingleObject($handle,10000)
        Get-Content -LiteralPath $log; Get-Content -LiteralPath $errors
        [uint32]$code=0
        if($wait -ne 0 -or ![PlastumRecFixtureProcess]::GetExitCodeProcess($handle,[ref]$code) -or $code -ne 0) { throw "Compatibility test failed: native wait=$wait, code=$code." }
        if(!(Select-String -LiteralPath $log -Pattern $Expected -Quiet)) { throw 'Compatibility test did not report completion.' }
    } finally {
        if([PlastumRecFixtureProcess]::WaitForSingleObject($handle,0) -eq 258) {
            [void][PlastumRecFixtureProcess]::TerminateProcess($handle,1)
            [void][PlastumRecFixtureProcess]::WaitForSingleObject($handle,5000)
        }
        $process.Dispose()
    }
}
Invoke-PolicyTest @('--compatibility-gate') 'capability' '^PASS: border-free capability gate'
# Only this owned fixture is given the denied executable basename. The native
# recorder still validates its actual PID/window/process identity. No installed
# game is located, launched, renamed, or captured by this test.
$alias=Join-Path $run 'dota2.exe'
Copy-Item -LiteralPath (Join-Path $OutputDirectory 'GameFixture.exe') -Destination $alias
$before=$env:PLASTUMREC_TEST_OFFSCREEN
$env:PLASTUMREC_TEST_OFFSCREEN='1'
$fixture=$null
try {
    $log=Join-Path $run 'fixture.log'; $errors=Join-Path $run 'fixture.err'
    $fixture=Start-Process -FilePath $alias -ArgumentList @('dx11','20','fixed','640','360') -WindowStyle Hidden -PassThru -RedirectStandardOutput $log -RedirectStandardError $errors
    $ready=$false
    for($i=0;$i -lt 50;++$i) {
        if($fixture.HasExited) { throw "Owned policy fixture failed: $(Get-Content -LiteralPath $errors -Raw)" }
        if(Select-String -LiteralPath $log -Pattern '^READY ' -Quiet) { $ready=$true; break }
        Start-Sleep -Milliseconds 100
    }
    if(!$ready) { throw 'Owned policy fixture did not initialize.' }
    Invoke-PolicyTest @($fixture.Id,('"'+(Join-Path $run 'must-not-exist.mp4')+'"'),'--reject-window-copy') 'blocked-legacy' '^PASS: production recorder rejected owned dota2.exe'
} finally {
    try { if($fixture) { Complete-GameTestFixture $fixture } }
    finally {
        if($fixture) { $fixture.Dispose() }
        $env:PLASTUMREC_TEST_OFFSCREEN=$before
        Remove-Item -LiteralPath $alias -ErrorAction SilentlyContinue
    }
}
Write-Output "Compatibility policy logs: $run"
