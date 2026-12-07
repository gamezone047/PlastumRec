param(
    [string]$OutputDirectory='G:\Codex\Temp\plastumrec-overhead-tests',
    [ValidateSet('auto','window-copy')][string]$Backend='auto',
    [ValidateRange(0,1000)][int]$GameFps=0,
    [ValidateRange(0,64)][int]$GpuSteps=8,
    [string]$Label='measurement'
)
$ErrorActionPreference='Stop'
. (Join-Path $PSScriptRoot 'game-test-process.ps1')
$run=Join-Path $OutputDirectory ($Label+'-'+$Backend+'-'+[Guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $run | Out-Null
$frameLog=Join-Path $run 'frames.csv'
$fixtureLog=Join-Path $run 'fixture.log'; $fixtureError=Join-Path $run 'fixture.err'
$captureLog=Join-Path $run 'capture.log'; $captureError=Join-Path $run 'capture.err'
$names=@('PLASTUMREC_TEST_OFFSCREEN','PLASTUMREC_TEST_FPS','PLASTUMREC_TEST_GPU_STEPS','PLASTUMREC_TEST_FRAMELOG')
$before=@{}; foreach($name in $names) { $before[$name]=[Environment]::GetEnvironmentVariable($name,'Process') }
$fixture=$null; $capture=$null
try {
    $env:PLASTUMREC_TEST_OFFSCREEN='1'; $env:PLASTUMREC_TEST_FPS="$GameFps"; $env:PLASTUMREC_TEST_GPU_STEPS="$GpuSteps"; $env:PLASTUMREC_TEST_FRAMELOG=$frameLog
    $fixture=Start-Process -FilePath (Join-Path $OutputDirectory 'GameFixture.exe') -ArgumentList @('dx11','55','fixed','1920','1080') -WindowStyle Hidden -PassThru -RedirectStandardOutput $fixtureLog -RedirectStandardError $fixtureError
    $ready=$false
    for($i=0;$i -lt 80;++$i) {
        if($fixture.HasExited) { throw "Fixture exited: $(Get-Content -LiteralPath $fixtureError -Raw)" }
        if(Select-String -LiteralPath $fixtureLog -Pattern '^READY ' -Quiet) { $ready=$true; break }
        Start-Sleep -Milliseconds 100
    }
    if(!$ready) { throw 'Overhead fixture did not initialize.' }
    $clip=Join-Path $run 'recording.mp4'
    $capture=Start-Process -FilePath (Join-Path $OutputDirectory 'RecordingOverhead.exe') -ArgumentList @($fixture.Id,('"'+$clip+'"'),$Backend) -WindowStyle Hidden -PassThru -RedirectStandardOutput $captureLog -RedirectStandardError $captureError
    $handle=$capture.Handle
    $wait=[PlastumRecFixtureProcess]::WaitForSingleObject($handle,45000)
    Get-Content -LiteralPath $captureLog; Get-Content -LiteralPath $captureError
    [uint32]$code=0
    if($wait -ne 0 -or ![PlastumRecFixtureProcess]::GetExitCodeProcess($handle,[ref]$code) -or $code -ne 0) { throw "Benchmark failed: native wait=$wait exit=$code" }
} finally {
    if($capture) {
        if([PlastumRecFixtureProcess]::WaitForSingleObject($capture.Handle,0) -eq 258) { [void][PlastumRecFixtureProcess]::TerminateProcess($capture.Handle,1); [void][PlastumRecFixtureProcess]::WaitForSingleObject($capture.Handle,5000) }
        $capture.Dispose()
    }
    try { if($fixture) { Complete-GameTestFixture $fixture } }
    finally { if($fixture) { $fixture.Dispose() }; foreach($name in $names) { [Environment]::SetEnvironmentVariable($name,$before[$name],'Process') } }
}
$rows=@(Import-Csv -LiteralPath $frameLog)
$phases=@{}
foreach($line in Get-Content -LiteralPath $captureLog) {
    if($line -match '^TIMING frequency=(\d+)') { $frequency=[double]$matches[1] }
    if($line -match '^PHASE (\w+) begin=(\d+) end=(\d+)') { $phases[$matches[1]]=@([long]$matches[2],[long]$matches[3]) }
}
if(!$frequency -or $phases.Count -ne 3) { throw 'Benchmark phase timing is incomplete.' }
$metrics=@{}
foreach($phase in @('baseline','recording','recovery')) {
    $range=$phases[$phase]
    $selected=@($rows | Where-Object { [long]$_.qpc -ge $range[0] -and [long]$_.qpc -le $range[1] })
    if($selected.Count -lt 20) { throw "Insufficient $phase fixture frames." }
    $times=@($selected | ForEach-Object { [double]$_.frame_ms } | Sort-Object)
    $fps=$selected.Count*$frequency/($range[1]-$range[0])
    $metrics[$phase]=[ordered]@{frames=$selected.Count;fps=[math]::Round($fps,2);p50ms=$times[[int][math]::Floor(($times.Count-1)*0.50)];p95ms=$times[[int][math]::Floor(($times.Count-1)*0.95)];p99ms=$times[[int][math]::Floor(($times.Count-1)*0.99)]}
}
$drift=($metrics.recovery.fps/$metrics.baseline.fps-1)*100
$summary=[ordered]@{label=$Label;backend=$Backend;gameFpsCap=$GameFps;gpuSteps=$GpuSteps;source='owned offscreen DX11 synthetic workload';phases=$metrics;recordingFpsChangePercent=[math]::Round(($metrics.recording.fps/$metrics.baseline.fps-1)*100,2);baselineRecoveryDriftPercent=[math]::Round($drift,2);stableBaseline=([math]::Abs($drift) -le 10);limitation='Synthetic offscreen submission/completion timings do not establish gameplay FPS. Background GPU load or clocks can change across phases; compare repeat runs only with a stable baseline.'}
$json=$summary | ConvertTo-Json -Depth 6
$json | Set-Content -LiteralPath (Join-Path $run 'summary.json') -Encoding utf8
Write-Output $json
Write-Output "Benchmark artifacts: $run"
