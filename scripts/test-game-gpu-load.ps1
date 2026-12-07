param(
    [string]$OutputDirectory = 'G:\Codex\Temp\plastumrec-game-tests',
    [ValidateSet('both', 'dx11', 'dx12')][string]$Renderer = 'both',
    [ValidateRange(1,2)][int]$InFlight = 2,
    [ValidateRange(320,3840)][int]$Width = 1920,
    [ValidateRange(160,2160)][int]$Height = 1080
)
$ErrorActionPreference = 'Stop'
$stamp = (Get-Date -Format 'yyyyMMdd-HHmmss-fff') + '-' + [Guid]::NewGuid().ToString('N').Substring(0,8)
$gpuLog = Join-Path $OutputDirectory "gpu-${InFlight}slot-$stamp.csv"
$loadLog = Join-Path $OutputDirectory "gpu-${InFlight}slot-$stamp.log"
$loadError = Join-Path $OutputDirectory "gpu-${InFlight}slot-$stamp.err"
$sampler=$null; $loader=$null; $failures=0; $windows=@()
$renderers = if($Renderer -eq 'both') { @('dx11','dx12') } else { @($Renderer) }
try {
    # Separate finite invocations flush each row immediately; killing a looping
    # nvidia-smi process can otherwise leave its buffered output file empty.
    $sampler = Start-Job -ArgumentList $gpuLog,(Get-Command nvidia-smi).Source -ScriptBlock {
        param($path,$smi)
        for($i=0;$i -lt 100;++$i) {
            & $smi '--query-gpu=timestamp,utilization.gpu,utilization.encoder' '--format=csv,noheader,nounits' | Add-Content -LiteralPath $path -Encoding utf8
            Start-Sleep -Milliseconds 400
        }
    }
    $arguments=@('30'); if($InFlight -eq 2) { $arguments+='queued' }
    $loader=Start-Process -FilePath (Join-Path $OutputDirectory 'GpuLoad.exe') -ArgumentList $arguments -WindowStyle Hidden -PassThru -RedirectStandardOutput $loadLog -RedirectStandardError $loadError
    Start-Sleep -Milliseconds 1200
    foreach($api in $renderers) {
        $started=Get-Date
        try { & (Join-Path $PSScriptRoot 'test-game-capture.ps1') -OutputDirectory $OutputDirectory -Renderer $api -Width $Width -Height $Height }
        catch { Write-Output "GPU LOAD TEST FAILURE ($api): $_"; ++$failures }
        $windows+=@{api=$api;start=$started;end=(Get-Date)}
    }
} finally {
    if($loader) {
        if(!$loader.HasExited -and !$loader.WaitForExit(15000)) { $loader.Kill(); $loader.WaitForExit() }
        $loader.Dispose()
    }
    if($sampler) { Stop-Job $sampler; Receive-Job $sampler; Remove-Job $sampler }
}
Get-Content -LiteralPath $loadLog
Get-Content -LiteralPath $loadError
$rows=@(Import-Csv -LiteralPath $gpuLog -Header time,gpu,encoder)
foreach($window in $windows) {
    $samples=@($rows | Where-Object { [datetime]$_.time -ge $window.start -and [datetime]$_.time -le $window.end })
    if(!$samples.Count) { throw "No GPU telemetry samples were collected for $($window.api)." }
    $gpu=$samples|ForEach-Object {[double]$_.gpu}|Measure-Object -Average -Minimum -Maximum
    $enc=$samples|ForEach-Object {[double]$_.encoder}|Measure-Object -Average -Minimum -Maximum
    [pscustomobject]@{renderer=$window.api;samples=$samples.Count;gpuAverage=$gpu.Average;gpuMin=$gpu.Minimum;gpuMax=$gpu.Maximum;encoderAverage=$enc.Average;start=$window.start;end=$window.end}|ConvertTo-Json -Compress
}
Write-Output "Telemetry: $gpuLog"
if($failures) { throw "$failures GPU-loaded motion tests failed." }
