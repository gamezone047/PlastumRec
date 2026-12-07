param(
    [string]$OutputDirectory = 'G:\Codex\Temp\plastumrec-game-tests',
    [ValidateSet('both', 'dx11', 'dx12')][string]$Renderer = 'both',
    [ValidateSet('both', 'close', 'resize', 'soak')][string]$SourceEnd = 'both'
)
$ErrorActionPreference = 'Stop'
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
        if($ending -eq 'soak') { $lifetime=150; $width=1920; $height=1080 }
        $fixture = Start-Process -FilePath (Join-Path $OutputDirectory 'GameFixture.exe') -ArgumentList @($api, $lifetime, 'fixed', $width, $height) -WindowStyle Hidden -PassThru -RedirectStandardOutput $log -RedirectStandardError $errorLog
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
            $process = Start-Process -FilePath $test -ArgumentList @($fixture.Id, ('"' + $folder + '"'), $ending) -WindowStyle Hidden -Wait -PassThru -RedirectStandardOutput $testLog -RedirectStandardError $testError
            try {
                Get-Content -LiteralPath $testLog
                Get-Content -LiteralPath $testError
                if ($process.ExitCode -ne 0) { throw "The $api $ending lifecycle test failed with exit code $($process.ExitCode)." }
            } finally { $process.Dispose() }
        } finally {
            try { Complete-GameTestFixture $fixture } finally { $fixture.Dispose() }
        }
    }
}
