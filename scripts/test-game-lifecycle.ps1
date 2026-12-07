param(
    [string]$OutputDirectory = 'G:\Codex\Temp\plastumrec-game-tests',
    [ValidateSet('both', 'dx11', 'dx12')][string]$Renderer = 'both',
    [ValidateSet('both', 'close', 'resize', 'soak', 'brightness', 'brightness-manual')][string]$SourceEnd = 'both',
    [switch]$WindowCopy,
    [switch]$Quiet
)
$ErrorActionPreference = 'Stop'
if($Quiet) { $env:PLASTUMREC_TEST_OFFSCREEN='1' }
. (Join-Path $PSScriptRoot 'game-test-process.ps1')
$test = Join-Path $OutputDirectory 'GameLifecycle.exe'
if (!(Test-Path -LiteralPath $test)) { throw 'Build GameLifecycle.exe before running this test.' }
$renderers = if ($Renderer -eq 'both') { @('dx11', 'dx12') } else { @($Renderer) }
$endings = if ($SourceEnd -eq 'both') { @('close', 'resize') } else { @($SourceEnd) }
$runId = (Get-Date -Format 'yyyyMMdd-HHmmss-fff') + '-' + [Guid]::NewGuid().ToString('N').Substring(0,8)
foreach ($api in $renderers) {
    foreach ($ending in $endings) {
        $folder = Join-Path $OutputDirectory "$api-$ending-$runId"
        New-Item -ItemType Directory -Force $folder | Out-Null
        $log = Join-Path $folder 'fixture.log'
        $errorLog = Join-Path $folder 'fixture.err'
        $lifetime=45; $width=640; $height=360
        if($ending -eq 'soak') { $lifetime=150; if($WindowCopy) { $lifetime=60 }; $width=1920; $height=1080 }
        $fixture = Start-Process -FilePath (Join-Path $OutputDirectory 'GameFixture.exe') -ArgumentList @($api, $lifetime, 'fixed', $width, $height) -WindowStyle Hidden -PassThru -RedirectStandardOutput $log -RedirectStandardError $errorLog
        # Retain the native process object before the close-case test exits it.
        # First opening Process.Handle after exit can yield no handle in WinPS.
        $fixtureHandle = $fixture.Handle
        try {
            $ready = $false
            for ($attempt=0; $attempt -lt 50; ++$attempt) {
                if ($fixture.HasExited) { throw "The $api fixture exited: $(Get-Content -LiteralPath $errorLog -Raw)" }
                if ((Test-Path -LiteralPath $log) -and (Select-String -LiteralPath $log -Pattern '^READY ' -Quiet)) { $ready=$true; break }
                Start-Sleep -Milliseconds 100
            }
            if (!$ready) { throw "The $api fixture did not initialize." }
            $testLog = Join-Path $folder 'lifecycle.log'
            $testError = Join-Path $folder 'lifecycle.err'
            $arguments=@($fixture.Id, ('"' + $folder + '"'), $ending)
            if($WindowCopy) { $arguments+='--window-copy' }
            $process = Start-Process -FilePath $test -ArgumentList $arguments -WindowStyle Hidden -PassThru -RedirectStandardOutput $testLog -RedirectStandardError $testError
            $processHandle=$process.Handle
            try {
                $timeout=60000; if($ending -eq 'soak' -and !$WindowCopy) { $timeout=150000 }
                $wait=[PlastumRecFixtureProcess]::WaitForSingleObject($processHandle,$timeout)
                Get-Content -LiteralPath $testLog
                Get-Content -LiteralPath $testError
                if($wait -ne 0) { throw "The $api $ending lifecycle process did not finish: native wait=$wait." }
                [uint32]$code=0
                if(![PlastumRecFixtureProcess]::GetExitCodeProcess($processHandle,[ref]$code) -or $code -ne 0) {
                    throw "The $api $ending lifecycle test failed with exit code $code."
                }
                # Security quarantine can terminate startup without a useful
                # .NET exit code; no completion marker is never a successful run.
                if (!(Select-String -LiteralPath $testLog -Pattern '^PASS:' -Quiet)) {
                    throw "The $api $ending lifecycle test produced no completion marker. Check startup output and security quarantine."
                }
            } finally {
                if([PlastumRecFixtureProcess]::WaitForSingleObject($processHandle,0) -eq 258) {
                    [void][PlastumRecFixtureProcess]::TerminateProcess($processHandle,1)
                    [void][PlastumRecFixtureProcess]::WaitForSingleObject($processHandle,5000)
                }
                $process.Dispose()
            }
        } finally {
            try { Complete-GameTestFixture $fixture } finally { $fixture.Dispose() }
        }
    }
}
