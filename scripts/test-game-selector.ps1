param(
    [string]$FixtureDirectory = 'G:\Codex\Temp\plastumrec-game-tests',
    [string]$OutputDirectory = 'G:\Codex\Temp\plastumrec-selector-tests',
    [string]$Ffmpeg = 'G:\Codex\Temp\plastumrec-test-tools\ffmpeg.exe'
)
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'game-test-process.ps1')
$root = Split-Path $PSScriptRoot -Parent
$fixtureExe = Join-Path $FixtureDirectory 'GameFixture.exe'
$testExe = Join-Path $root 'build\UiContract.exe'
foreach ($file in @($fixtureExe,$testExe,$Ffmpeg)) { if (!(Test-Path -LiteralPath $file)) { throw "Required test artifact is missing: $file" } }
$runId = (Get-Date -Format 'yyyyMMdd-HHmmss-fff') + '-' + [Guid]::NewGuid().ToString('N').Substring(0,8)
$folder = Join-Path $OutputDirectory $runId
New-Item -ItemType Directory -Force $folder | Out-Null
$fixtures = @()
$test = $null
try {
    foreach ($renderer in @('dx11','dx12')) {
        $log = Join-Path $folder "$renderer-fixture.log"
        $errorLog = Join-Path $folder "$renderer-fixture.err"
        $fixture = Start-Process -FilePath $fixtureExe -ArgumentList @($renderer,'50','fixed','640','360') -WindowStyle Hidden -PassThru -RedirectStandardOutput $log -RedirectStandardError $errorLog
        $fixtures += $fixture
        $ready = $false
        for ($attempt=0; $attempt -lt 50; ++$attempt) {
            if ([PlastumRecFixtureProcess]::WaitForSingleObject($fixture.Handle,0) -ne 258) { throw "The $renderer fixture exited before initialization." }
            if ((Test-Path -LiteralPath $log) -and (Select-String -LiteralPath $log -Pattern '^READY ' -Quiet)) { $ready=$true; break }
            Start-Sleep -Milliseconds 100
        }
        if (!$ready) { throw "The $renderer fixture did not initialize." }
    }
    $testLog = Join-Path $folder 'selector.log'
    $testError = Join-Path $folder 'selector.err'
    $test = Start-Process -FilePath $testExe -ArgumentList @('--selector-integration',$fixtures[0].Id,$fixtures[1].Id,('"'+$folder+'"')) -WindowStyle Hidden -PassThru -RedirectStandardOutput $testLog -RedirectStandardError $testError
    $wait = [PlastumRecFixtureProcess]::WaitForSingleObject($test.Handle,30000)
    Get-Content -LiteralPath $testLog
    Get-Content -LiteralPath $testError
    if ($wait -ne 0) { throw "Selector integration did not finish: native wait=$wait." }
    [uint32]$code=0
    if (![PlastumRecFixtureProcess]::GetExitCodeProcess($test.Handle,[ref]$code) -or $code -ne 0) { throw "Selector integration failed: exit code $code." }
    if (!(Select-String -LiteralPath $testLog -Pattern '^Game selector integration passed:' -Quiet)) { throw 'Selector integration produced no completion marker.' }
    $clips = @(Get-ChildItem -LiteralPath $folder -Filter '*.mp4')
    if ($clips.Count -ne 1) { throw 'Expected one finalized integration recording.' }
    & $Ffmpeg -v error -i $clips[0].FullName -f null -
    if ($LASTEXITCODE -ne 0) { throw 'The integration MP4 failed full decoding.' }
    Write-Output "Verified selected-application recording: $($clips[0].FullName)"
} finally {
    if ($test) {
        if ([PlastumRecFixtureProcess]::WaitForSingleObject($test.Handle,0) -eq 258) {
            [void][PlastumRecFixtureProcess]::TerminateProcess($test.Handle,1)
            [void][PlastumRecFixtureProcess]::WaitForSingleObject($test.Handle,5000)
        }
        $test.Dispose()
    }
    foreach ($fixture in $fixtures) { try { Complete-GameTestFixture $fixture } finally { $fixture.Dispose() } }
}
