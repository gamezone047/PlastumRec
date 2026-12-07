param(
    [string]$OutputDirectory = 'G:\Codex\Temp\plastumrec-game-tests',
    [string]$Ffmpeg = 'G:\Codex\Temp\plastumrec-test-tools\ffmpeg.exe',
    [ValidateSet('both', 'dx11', 'dx12')][string]$Renderer = 'both',
    [ValidateRange(320,3840)][int]$Width = 640,
    [ValidateRange(160,2160)][int]$Height = 360,
    [switch]$WindowCopy,
    [switch]$AutoFallback,
    [switch]$Quiet
)
$ErrorActionPreference = 'Stop'
if($WindowCopy -and $AutoFallback) { throw 'Choose forced window copy or automatic fallback, not both.' }
if($Quiet) { $env:PLASTUMREC_TEST_OFFSCREEN='1' }
. (Join-Path $PSScriptRoot 'game-test-process.ps1')
$root = Split-Path $PSScriptRoot -Parent
if (!(Test-Path -LiteralPath $Ffmpeg)) { throw 'Pass -Ffmpeg with the path to ffmpeg.exe.' }
$captureExe = Join-Path $OutputDirectory 'GameCaptureTest.exe'
if (!(Test-Path -LiteralPath $captureExe)) { throw 'GameCaptureTest.exe is missing. Check build output and security quarantine before running this test.' }
$renderers = if ($Renderer -eq 'both') { @('dx11', 'dx12') } else { @($Renderer) }
$runId = (Get-Date -Format 'yyyyMMdd-HHmmss-fff') + '-' + [Guid]::NewGuid().ToString('N').Substring(0,8)
foreach ($api in $renderers) {
    $case = "$api-${Width}x${Height}-$runId"
    $log = Join-Path $OutputDirectory "$case-fixture.log"
    $errorLog = Join-Path $OutputDirectory "$case-fixture.err"
    $clip = Join-Path $OutputDirectory "$case-game-capture.mp4"
    $fixtureMode='fixed'; if($AutoFallback) { $fixtureMode='tenbit' }
    $fixture = Start-Process -FilePath (Join-Path $OutputDirectory 'GameFixture.exe') -ArgumentList @($api, '25', $fixtureMode, $Width, $Height) -WindowStyle Hidden -PassThru -RedirectStandardOutput $log -RedirectStandardError $errorLog
    try {
        $ready = $false
        for ($attempt=0; $attempt -lt 50; ++$attempt) {
            if ($fixture.HasExited) { throw "The $api fixture exited: $(Get-Content -LiteralPath $errorLog -Raw)" }
            if ((Test-Path -LiteralPath $log) -and (Select-String -LiteralPath $log -Pattern '^READY ' -Quiet)) { $ready=$true; break }
            Start-Sleep -Milliseconds 100
        }
        if (!$ready) { throw "The $api fixture did not initialize." }
        $captureLog = Join-Path $OutputDirectory "$case-capture.log"
        $captureError = Join-Path $OutputDirectory "$case-capture.err"
        $arguments=@($fixture.Id, ('"' + $clip + '"'))
        if($WindowCopy) { $arguments+='--window-copy' }
        if($AutoFallback) { $arguments+='--auto-fallback' }
        $capture = Start-Process -FilePath $captureExe -ArgumentList $arguments -WindowStyle Hidden -Wait -PassThru -RedirectStandardOutput $captureLog -RedirectStandardError $captureError
        try {
            Get-Content -LiteralPath $captureLog
            Get-Content -LiteralPath $captureError
            if ($capture.ExitCode -ne 0) { throw "The $api capture test failed with exit code $($capture.ExitCode)." }
        } finally { $capture.Dispose() }
        if (!(Test-Path -LiteralPath $clip)) { throw "The $api capture test did not create its video." }
        $minimumChanges=300; $maximumHold=3
        if($WindowCopy -or $AutoFallback) { $minimumChanges=180; $maximumHold=4 }
        & py -3 (Join-Path $root 'tests\verify_motion.py') $clip --ffmpeg $Ffmpeg --mode game --min-changes $minimumChanges --max-hold-frames $maximumHold
        if ($LASTEXITCODE -ne 0) { throw "The $api decoded-motion verification failed." }
    } finally {
        # This process was created by this test; never close another application.
        try { Complete-GameTestFixture $fixture } finally { $fixture.Dispose() }
    }
}
