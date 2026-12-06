param(
    [Parameter(Mandatory=$true)][string]$Folder,
    [string]$Pattern = '*.mp4',
    [int]$ExpectedWidth = 0,
    [int]$ExpectedHeight = 0,
    [int]$ExpectedFPS = 0,
    [double]$MaxVideoGapMs = 0,
    [ValidateSet('Any','Present','Absent')][string]$Audio = 'Any',
    [string]$ToolsDirectory = ''
)
$ErrorActionPreference = 'Stop'
$bin = $ToolsDirectory
if (!$bin) {
    $ffmpeg = Get-Command ffmpeg -ErrorAction SilentlyContinue
    if (!$ffmpeg) { throw 'Supply -ToolsDirectory pointing to development-only FFmpeg and FFprobe. The recorder itself does not use either tool.' }
    $bin = Split-Path $ffmpeg.Source -Parent
}
$clips = @(Get-ChildItem -LiteralPath $Folder -Filter $Pattern | Where-Object Name -NotLike '*.partial.mp4')
if (!$clips.Count) { throw 'No completed MP4 clips found.' }
foreach ($clip in $clips) {
    $probe = & "$bin\ffprobe.exe" -v error -show_entries stream=codec_name,codec_type,codec_tag_string,width,height,avg_frame_rate,sample_rate:format=duration,size -of json $clip.FullName
    if ($LASTEXITCODE -ne 0) { throw "Probe failed: $($clip.Name)" }
    $info = ($probe -join "`n") | ConvertFrom-Json
    if ($info.streams[0].codec_name -ne 'hevc' -or [double]$info.format.duration -le 0) { throw "Invalid HEVC recording: $($clip.Name)" }
    $video = $info.streams | Where-Object codec_type -eq 'video' | Select-Object -First 1
    $audioTracks = @($info.streams | Where-Object codec_type -eq 'audio')
    if ($ExpectedWidth -and $video.width -ne $ExpectedWidth) { throw "Wrong width: $($clip.Name)" }
    if ($ExpectedHeight -and $video.height -ne $ExpectedHeight) { throw "Wrong height: $($clip.Name)" }
    $rate = $video.avg_frame_rate -split '/'
    $fps = [double]$rate[0] / [double]$rate[1]
    # Live capture preserves clock timing when the desktop/GPU misses a deadline.
    if ($ExpectedFPS -and [Math]::Abs($fps - $ExpectedFPS) -gt [Math]::Max(0.5, $ExpectedFPS * 0.01)) { throw "Wrong frame rate: $fps" }
    if ($Audio -eq 'Present' -and (!$audioTracks.Count -or $audioTracks[0].codec_name -ne 'aac')) { throw 'Expected an AAC microphone track.' }
    if ($Audio -eq 'Absent' -and $audioTracks.Count) { throw 'Microphone-off capture unexpectedly contains audio.' }
    $packetJson = & "$bin\ffprobe.exe" -v error -select_streams v:0 -show_packets -show_entries packet=duration_time -of json $clip.FullName
    if ($LASTEXITCODE -ne 0) { throw "Frame timing probe failed: $($clip.Name)" }
    $durations = @(($packetJson | ConvertFrom-Json).packets | ForEach-Object { [double]$_.duration_time * 1000 })
    if (!$durations.Count) { throw "No timed video frames: $($clip.Name)" }
    $largestGap = ($durations | Measure-Object -Maximum).Maximum
    if ($MaxVideoGapMs -gt 0 -and $largestGap -gt $MaxVideoGapMs) { throw "Video frame gap $largestGap ms exceeds $MaxVideoGapMs ms: $($clip.Name)" }
    # Preserve the input time base while decoding; rounding AAC-offset video to
    # a whole-frame null-muxer time base can otherwise produce false DTS warnings.
    & "$bin\ffmpeg.exe" -v error -xerror -i $clip.FullName -map 0 -enc_time_base:v demux -fps_mode passthrough -f null NUL
    if ($LASTEXITCODE -ne 0) { throw "Decode failed: $($clip.Name)" }
    Write-Host "$($clip.Name): HEVC, $($video.width)x$($video.height), $fps FPS, max frame gap $largestGap ms, $($audioTracks.Count) audio track(s), $($info.format.duration)s, decode OK"
}
