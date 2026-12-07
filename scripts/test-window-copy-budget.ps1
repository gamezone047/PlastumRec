param([string]$OutputDirectory='G:\Codex\Temp\plastumrec-window-budget-tests')
$ErrorActionPreference='Stop'
. (Join-Path $PSScriptRoot 'game-test-process.ps1')
$log=Join-Path $OutputDirectory 'budget.log'; $errorLog=Join-Path $OutputDirectory 'budget.err'
$test=Start-Process -FilePath (Join-Path $OutputDirectory 'WindowCopyBudgetTest.exe') -WindowStyle Hidden -PassThru -RedirectStandardOutput $log -RedirectStandardError $errorLog
$handle=$test.Handle
try {
    $wait=[PlastumRecFixtureProcess]::WaitForSingleObject($handle,15000)
    Get-Content -LiteralPath $log; Get-Content -LiteralPath $errorLog
    [uint32]$code=0
    if($wait -ne 0 -or ![PlastumRecFixtureProcess]::GetExitCodeProcess($handle,[ref]$code) -or $code -ne 0) { throw "Window-copy budget test failed: native wait=$wait, code=$code." }
    if(!(Select-String -LiteralPath $log -Pattern '^PASS: simulated slow window-copy budget' -Quiet)) { throw 'Window-copy budget test did not report completion.' }
} finally {
    if([PlastumRecFixtureProcess]::WaitForSingleObject($handle,0) -eq 258) {
        [void][PlastumRecFixtureProcess]::TerminateProcess($handle,1)
        [void][PlastumRecFixtureProcess]::WaitForSingleObject($handle,5000)
    }
    $test.Dispose()
}
