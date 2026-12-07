param([string]$OutputDirectory='G:\Codex\Temp\plastumrec-brightness-tests',
      [string]$Ffmpeg='G:\Codex\Temp\plastumrec-test-tools\ffmpeg.exe')
$ErrorActionPreference='Stop'
. (Join-Path $PSScriptRoot 'game-test-process.ps1')
$root=Split-Path $PSScriptRoot -Parent
$run=Join-Path $OutputDirectory ((Get-Date -Format 'yyyyMMdd-HHmmss-fff')+'-'+[Guid]::NewGuid().ToString('N').Substring(0,8))
New-Item -ItemType Directory -Force $run | Out-Null
$clip=Join-Path $run 'brightness.mp4'
$log=Join-Path $run 'test.log'; $errorLog=Join-Path $run 'test.err'
$test=Start-Process -FilePath (Join-Path $OutputDirectory 'BrightnessTest.exe') -ArgumentList ('"'+$clip+'"') -WindowStyle Hidden -PassThru -RedirectStandardOutput $log -RedirectStandardError $errorLog
$handle=$test.Handle
try {
    $wait=[PlastumRecFixtureProcess]::WaitForSingleObject($handle,60000)
    Get-Content -LiteralPath $log; Get-Content -LiteralPath $errorLog
    [uint32]$code=0
    if($wait -ne 0 -or ![PlastumRecFixtureProcess]::GetExitCodeProcess($handle,[ref]$code) -or $code -ne 0) { throw "Brightness test failed: native wait=$wait, code=$code." }
    if(!(Select-String -LiteralPath $log -Pattern '^PASS: one encoder' -Quiet)) { throw 'Brightness test did not report completion.' }
    & py -3 (Join-Path $root 'tests\verify_brightness.py') $clip --ffmpeg $Ffmpeg
    if($LASTEXITCODE -ne 0) { throw 'Decoded brightness values failed.' }
} finally {
    if([PlastumRecFixtureProcess]::WaitForSingleObject($handle,0) -eq 258) {
        [void][PlastumRecFixtureProcess]::TerminateProcess($handle,1)
        [void][PlastumRecFixtureProcess]::WaitForSingleObject($handle,5000)
    }
    $test.Dispose()
}
