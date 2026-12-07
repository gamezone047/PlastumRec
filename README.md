# PlastumRec

Native Windows C++17 display recorder with a dark-gray interface, generated illustrated banner, custom red **rec** branding, and matching application icon. Windows 10/11, 64-bit.

## Download

### [Download PlastumRec.exe — Windows 64-bit](https://github.com/gamezone047/PlastumRec/releases/latest/download/PlastumRec.exe)

This link downloads **only the standalone application EXE** from the latest release. No source code, asset folders, or ZIP extraction is needed; the icon and artwork are built into the app. Save it in a writable folder and run it. Future versions update automatically from GitHub.

[Latest release notes](https://github.com/gamezone047/PlastumRec/releases)

## Standalone executable

Run the downloaded `PlastumRec.exe`. Copy **just that file** wherever you want to keep it. No installer, FFmpeg, extracted libraries, image files, or Visual C++ runtime installation is needed. It uses Windows components and the installed graphics driver.

Normal recording writes only:

- `plastumrec.ini` beside the executable, for settings.
- MP4 recordings and saved replays in your chosen destination.

Keep the executable in a writable folder to save settings and install updates. Replay stays in RAM: no temporary clips, buffer directories, or logs. Updates temporarily create `.update.exe`, `.replacement.exe`, and `.previous.exe` files beside the app and clean them up after replacement. The app creates the chosen destination directory if necessary. No capture is uploaded.

## Use

1. Select the destination with **Browse**, then choose resolution, FPS, and video quality. The Windows **primary display** is always captured, using its owning graphics adapter. Old Display settings are ignored. Defaults are Native resolution, 30 FPS, and Balanced quality.
2. The large two-position switch selects **Record mode** on the left or **Replay mode** on the right. The selected half is highlighted. Click the desired side, use Left/Right while focused, or press Space to toggle. Clicking the selected mode does nothing. Changing the mode does not start an idle recorder. The selected mode is remembered between launches. Restoring Replay mode leaves the buffer idle until Start is pressed.
3. In **Record mode**, one full-width **Record / Stop** button starts and finishes a normal MP4. Save replay is hidden.
4. In **Replay mode**, **Start / Stop** controls the rolling RAM buffer and **Save replay** exports the retained footage. Replay length is editable only in this mode (4–3600 seconds). Save is enabled only with footage available. Stop preserves the buffer; Start begins a fresh buffer. Each successful save consumes its interval so subsequent saved clips do not overlap.
5. **Include system audio** is on by default. **Include microphone audio** is optional and off by default. Both are mixed into a single AAC track when enabled.

| Action | Default shortcut |
|---|---|
| Start / Stop in either mode | F9 |
| Save replay | F11 |

Settings still save and apply live, without an Apply button or a permanent explanatory label. Dropdowns and audio toggles apply immediately; typed values apply after a 500 ms pause. Custom Start/Stop and Save replay shortcuts are preserved. Duplicate or conflicting shortcuts are rejected. The main button and F9 both toggle capture. Repeated commands are ignored while a capture command is pending.

Changing resolution, FPS, quality, or audio safely finalizes the manual file and continues in a new MP4, or restarts replay history. Changing modes during capture continues in the new mode. Save wanted replay footage before changing capture format or mode. Replay length, destination, and shortcuts update without restarting capture. A new destination affects subsequently created files. Invalid partial text edits leave the last valid settings active. Closing finalizes manual recording and discards unsaved replay.

The recording-priority option and its GPU scheduling changes have been removed. Legacy PrioritizeRecording and Display entries are ignored and removed on the next settings save. Normal Windows GPU scheduling is used.

## Encoding and memory

Video is H.265/HEVC Main, 8-bit 4:2:0, in MP4 with `hvc1` tagging. System audio uses WASAPI loopback capture on the default Windows playback device selected when recording starts. Optional microphone capture uses the selected input. Both sources are aligned to the video clock and mixed into one AAC stereo track at 48 kHz / 128 kbps. When both sources are enabled, each is reduced to 70% before mixing, with clipping protection. The unchecked microphone option does not open or capture the microphone endpoint. Record uses the current checkbox state even when Apply was not pressed. Disable both audio options for video-only files. If Windows or another app monitors microphone audio into the playback device (for example, Listen to this device), that monitored sound is already part of system audio; turn off that external monitoring to exclude it. Silence from either source does not stall the other. Restart capture if the playback device changes; audio routed to a different device or protected/exclusive playback might not be captured.



High quality, Balanced, and Smaller files use NVIDIA quality targets 22, 26, and 30. Windows encoder controls can differ. Size depends on motion, resolution, and quality. Scaling preserves aspect ratio with black padding where needed. Record uses the currently selected FPS immediately. After warm-up, the status line shows the achieved submission rate, target, and new capture-frame delivery rate (for example, `60.0/60 FPS; 59.8 fresh`), refreshed about every five seconds. A large difference indicates that encoded frames are repeating the last available capture image. Fresh counts newly delivered capture frames, not a pixel-change analysis or the game's FPS; static scenes and the desktop compositor can also affect it. FPS is a target: missed capture deadlines extend frame durations to preserve real-time playback. 4K and 120 FPS require adequate hardware.

Capture uses DXGI Desktop Duplication for the primary monitor. The app does not create a Windows Graphics Capture session, so it no longer triggers the yellow monitor-edge indicator. The small red rec indicator remains visible during capture. Capture uses deadline-based high-resolution waits and Windows multimedia scheduling. On supported NVIDIA drivers, a fixed eight-frame GPU queue lets capture continue while earlier frames encode; completed output is collected in order, and Stop drains the queue. Drivers without asynchronous support retain synchronous encoding. Transparent and inverted cursors are composited on the GPU without a desktop readback. Shaders are embedded in the EXE. These changes avoid per-frame CPU waits and keep queue memory independent of session length. Submitted frames can briefly lag in the encoder under load, so a replay includes the latest completed frames.

If the game stays smooth but the capture rate drops, leave GPU headroom by limiting the game's frame rate or reducing its graphics load. A fully occupied GPU can still delay desktop capture and encoding; selecting 60 FPS cannot guarantee 60 captured frames per second. A visible moving-counter test reproduced severe freezes at 99% GPU use even when the file reported a much higher FPS. Capping the running game at 30 FPS reduced GPU use to 21%; capture then delivered smooth counter changes and 60 encoded FPS. A 30 FPS game still contributes only 30 game images per second. The required game cap depends on available GPU headroom; 30 FPS is not an application requirement. Capture still needs GPU headroom for consistent frame delivery.

A single capture/encode pipeline runs only after Record is pressed. Replay stores compressed packets in RAM with a 512 MiB target cap, trimmed at keyframes. If the requested duration exceeds available buffer space, the app retains a shorter history and reports this. An export temporarily keeps its snapshot alive while capture continues, so total process memory can exceed the ring's cap. Long manual recordings stream directly to the final MP4.

Saved replay begins on a keyframe within the requested interval. It never exceeds the chosen duration and can be up to approximately two seconds shorter because it is copied without re-encoding. During warm-up it contains only available footage. Export copies encoded packets without another encode. Recording starts at the next forced keyframe. Save can run concurrently with capture; only one replay export runs at a time. **Save replay is available only in replay mode with footage buffered**, including after Stop. After a successful save, previously saved video/audio is removed from the eligible buffer. A forced keyframe starts the next segment while capture continues. Saving a paused buffer twice is prevented; failed exports do not advance the save boundary. A centered, non-interactive notification displays **Replay saved** and the saved video duration for 3.5 seconds after successful export. It does not appear on failure and is excluded from capture on supported Windows versions.

## Limitations

- Tested on NVIDIA hardware. Intel/AMD and Windows software HEVC paths need validation on matching systems.
- Capture follows the Windows primary monitor and selects its owning DXGI adapter. Secondary displays cannot be selected. Multi-adapter selection is implemented but has only been tested on the available hardware. Rotated displays are currently unsupported.
- HDR tone mapping, webcam video, region capture, and automatic Windows startup are not implemented.
- Locked desktops, protected content, display changes, and disconnected devices can interrupt capture. Reopen after changing microphone devices. Windows desktop-app microphone permission must allow access.
- MP4 metadata is finalized when recording stops. A crash, forced termination, or disk failure can leave the requested MP4 incomplete. There are deliberately no on-disk recovery buffers. Unsaved replay is lost on exit.

## Build

Install Visual Studio / Build Tools with **Desktop development with C++** and Windows SDK 10.0.17763 or newer (including C++/WinRT headers):

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\build.ps1
```

Compiles C++17 with optimization, `/W4`, static C++ runtime, embedded manifest, artwork, icon, and license notices into `bin\PlastumRec.exe`. That file is also standalone. Alternatively:

```powershell
cmake -S . -B build-cmake -A x64
cmake --build build-cmake --config Release
```

`third_party/nvEncodeAPI.h` is NVIDIA's MIT-licensed API header, version 12.1. `third_party/minimp4.h` is the CC0 MP4 muxer; its HEVC configuration record is patched to carry encoder SPS profile/tier/level information and 4:2:0 metadata. Neither requires a shipped DLL. Notices are embedded and available through **About**. See `third_party/NOTICES.txt` for source locations and terms.

Brand sources are in `assets`; `GENERATION.md` records their generation prompts. `scripts/build-icon.ps1` produces the multi-resolution Windows icon from `icon-generated.png`.

## Validation

Native smoke tests cover 720p/30 without audio and 1080p/60 with AAC microphone capture. Interactive tests cover the standalone UI, RAM replay, Record/Stop/Save hotkeys, and replay arming without capture, Record starting RAM capture, Stop preserving the buffer, and saving after Stop. Completed outputs are probed and fully decoded using development-only FFmpeg tools; the application does not invoke them.

```powershell
.\scripts\build-smoke.ps1
.\scripts\verify-clips.ps1 -Folder 'G:\path\to\test-clips' -ToolsDirectory 'G:\path\to\development-tools'
```

The standalone folder was checked before replay saving: only the EXE and settings file existed, and the selected output folder remained empty while replay ran. The executable imports Windows system libraries only and needs no accompanying runtime DLLs. Updater tests cover numeric versions, draft/prerelease exclusion, allowed release URLs, SHA-256 verification, and invalid executables.

## Recording indicator

A small red **rec** indicator appears at the top-left of the primary display only while capture is running (manual recording or replay capture). It is hidden on startup, while replay is merely armed, and after Stop. The FPS counter has been removed. The indicator is click-through, does not take focus, remains visible when the recorder is minimized, and is excluded from recording on supported Windows versions.

This is a desktop overlay. It stays above normal, windowed 3D, and borderless-fullscreen windows, but cannot reliably cover exclusive-fullscreen games, protected surfaces, other topmost overlays, or the secure desktop.

## Automatic updates and publishing

Repository: https://github.com/gamezone047/PlastumRec

The app checks the latest published stable GitHub Release once at startup. There is no hourly polling or Check updates button. Restart the app to check again. A higher numeric `vMAJOR.MINOR.PATCH` version with an asset named exactly `PlastumRec.exe` is downloaded over HTTPS. The expected asset URL is restricted to this repository; its GitHub SHA-256 digest and size are checked, and the executable must be Windows x64. No GitHub token is stored in the app. Offline/rate-limited checks leave recording available.

Installation waits until no capture or unsaved replay is active. The new EXE waits for the current process to exit, replaces it, restarts the app, and removes the old backup. INI settings and saved videos are preserved. No installer or admin rights are required in a writable folder. Publishing access to the repository controls which binaries the app trusts. Binaries are not Authenticode-signed.

To publish a new build:

1. Update `PLASTUMREC_VERSION` in `src/version.hpp`, build and test, then commit and push to `main`.
2. Create release notes and run `scripts/publish-release.ps1 -Version 1.2.0 -NotesFile path/to/notes.txt`. This builds and uploads a **draft** release.
3. Test the asset and publish the draft on GitHub. Alternatively, upload the tested EXE manually to a new GitHub Release tagged with the matching version. Name the asset `PlastumRec.exe` and mark the stable release as latest.

Drafts, prereleases, equal versions, and downgrades are ignored. Keep version tags immutable and increment the version for every new build. The current release is v1.8.1. Only the latest release/build is retained on GitHub. Builds from v1.1.0 onward update automatically; older pre-updater builds need the current EXE installed manually once.

### v1.2.0 checks

- Captured a controlled 997 Hz playback tone with the microphone disabled and verified the tone in the saved AAC track.
- Fully decoded system-only, microphone-only, mixed, and video-only outputs; replay and manual recordings both passed.
- Hidden-control tests verified F9/F10/F11, system-audio default, Save gating for manual/armed/active/stopped replay states, dark background, and duration formatting.
- UI screenshot review was unavailable in the build environment because its automation sandbox could not initialize. The compiled UI and control behavior were tested; visual appearance still needs interactive review.

### v1.3.0 checks

- Changed visible controls from stale 30 FPS / microphone-on settings to 60 FPS / microphone-off without Apply; the Record settings snapshot reflected the new values.
- Captured using a deliberately invalid microphone ID with microphone disabled, verifying that disabled input is not opened.
- Checked the red recording indicator is hidden while idle, visible during capture, and hidden after Stop.
- Saved two clips from one continuous capture and verified their original source timestamp intervals do not overlap; a repeated save of consumed paused footage was rejected.

### v1.4.0 checks

- Hidden-control tests verified no Apply button, editable settings during capture, immediate dropdown/checkbox application, debounced typed values, settings persistence, and invalid partial edits retaining the last valid values.
- Active capture test switched 60 FPS with audio to 30 FPS without audio; the old file finalized and recording continued in a new file.
- Replay-duration changes preserve the current history rather than restarting the buffer.

### v1.5.0 checks

- GPU cursor rendering was compared pixel-by-pixel with GDI on synthetic textures: arrow, I-beam, inverted monochrome cursor, and clipping at screen edges.
- Replay saves, non-overlapping source intervals, Stop/draining, manual recording, live audio/FPS changes, and live mode switches passed integration tests. Saved outputs fully decoded as HEVC MP4, with AAC present or absent as configured.
- A repeatable bounded-memory soak is available as `build\EngineSmoke.exe G:\Codex\Temp\plastumrec-soak 180` after `scripts\build-smoke.ps1`. It uses 1080p60 NVENC, system audio on, microphone off, a 30-second ring, periodic process-resource measurements and two replay exports. The optional final argument is real elapsed seconds, not an accelerated clock.
- The three-minute final soak passed and both roughly 29.6-second replays fully decoded with AAC audio. Private process memory was about 229 MiB at the end, and GDI object count stayed at four. Under concurrent gameplay load, these clips averaged about 44 and 51 FPS, so this is not a claim of sustained 60 FPS on a saturated GPU.
- Profiling found substantial synchronous encoder and cursor waits under gameplay GPU load. Queued encoding and GPU cursor compositing removed those per-frame CPU waits. Near-full GPU utilization still reduced throughput; the low-load comparison reached 60 FPS. These tests are not a two-hour gameplay reproduction, and the original reported clip was unavailable.
- Cursor shader bytecode is checked in and embedded. After editing `src/cursor.hlsl`, regenerate it with `scripts\build-cursor-shaders.ps1` using the Windows SDK.

### v1.5.1 checks

- The supplied problem clip averaged 30.2 FPS with a 233 ms maximum frame gap. Successful decoding alone was insufficient to validate recording smoothness.
- Tests now check actual packet durations as well as average FPS. `scripts\verify-clips.ps1` accepts `-MaxVideoGapMs` to reject long frame gaps.
- Hidden-control tests verify the new option defaults off, applies immediately, and persists. Engine tests verify live enable/disable without losing replay history, restoration on Stop and exception unwinding, and unchanged CPU priority.
- The soak harness now defaults to production-equivalent capture code. Optional detailed profiling can be compiled with `scripts\build-smoke.ps1 -CaptureDiagnostics`; it is not present in the release EXE. Compare with `build\EngineSmoke.exe G:\Codex\Temp\priority-on 120 priority-on` or an isolated `priority-off` run. These modes use the actual saved setting and verify priority restoration on Stop.
- Early prioritized tests reached 60 FPS with 16.7 ms frame gaps, but a repeat still had a 100 ms gap. The option is therefore opt-in, not a guarantee of sustained 60 FPS or a claim that the original two-hour issue is fully resolved.
- Final production-equivalent prioritized clips averaged 57.6 and 59.0 FPS, with maximum frame gaps of 83.3 and 50 ms. They decoded successfully, but did not satisfy the strict 60 FPS / 25 ms smoothness gate. Live-toggle, Stop, exception and failed-startup priority restoration tests passed. This release adds the optional mode; it is not presented as a complete stutter fix.

### v1.6.0 checks

- Reproduced the reported visual stutter using an independently painted on-screen counter. The saturated-GPU baseline encoded 122 frames in six seconds but showed only 23 different counter values. This would not be caught by container FPS or successful decoding alone.
- Added `DesktopMotion.exe` and `tests/verify_motion.py` to check decoded counter changes and maximum image holds; `DesktopMotionLegacy.exe` exercises the compatibility backend. The fixture is a small, nonactivating topmost window shown for six seconds. Its paint count is not a DWM presentation count.
- Final preferred-path motion check: 360 encoded frames, 221 distinct counter values, longest unchanged counter three frames. The original bad clip failed the same checker. The compatibility path delivered about 30 fresh frames/sec with the 30 FPS game cap (174 distinct counter values, longest hold four frames), so its motion check used a 150-change threshold instead of the preferred path's 180-change threshold.
- Added `MotionTest.exe` to feed 120 alternating black/white pictures through the production GPU scaler and NVENC; every decoded picture passed in order.
- New Windows capture path, fixed pool, no simultaneous legacy session, cached conversion on missing frames, and monotonically increasing video-processor frame indices.
- With GPU headroom, verified live settings/audio changes, replay arming, non-overlapping saves, Stop/start cleanup, recording priority restoration, and hidden UI/updater contracts. Disabled microphone was tested with an invalid input ID.
- A three-minute 1080p60 replay soak with system audio passed. Both saved clips decoded at 60 FPS with a maximum packet gap of 16.667 ms. Private memory settled near 263–265 MiB, handles fell to 517, and GDI objects stayed at four. A short soak and motion checks do not replace a two-hour gameplay reproduction. Full-GPU saturation remains a practical limit; keep a game frame cap that leaves room for capture.

Example content checks (development-only FFmpeg and Python 3; no dependencies added to the application):

```powershell
.\build\DesktopMotion.exe G:\Codex\Temp\motion.mp4
py -3 .\tests\verify_motion.py G:\Codex\Temp\motion.mp4 --min-changes 150 --ffmpeg G:\Codex\Temp\plastumrec-test-tools\ffmpeg.exe
.\build\MotionTest.exe G:\Codex\Temp\alternating.mp4
py -3 .\tests\verify_motion.py G:\Codex\Temp\alternating.mp4 --mode alternating --ffmpeg G:\Codex\Temp\plastumrec-test-tools\ffmpeg.exe
```

### v1.7.0 checks

- One capture action in Record mode; two in Replay mode. Mode badge, button text/width, Save visibility and gating, and duration availability are covered by hidden-control tests.
- Actual button and F9 start/stop routing, F10 stop with retained replay, live audio/settings, non-overlapping saves, and startup-only updater completion are exercised with isolated tests.
- Recording-priority code was removed, not merely hidden. Tests check that capture leaves GPU and CPU priority unchanged. Old priority/display keys are retired when settings save.
- Primary monitor selection enumerates adapters and matches the Windows monitor handle; it does not assume DXGI output zero. The recording indicator also uses the primary monitor.
- `UiPreview.exe` renders the application's own hidden controls to development-only PNGs for layout review. No installed EXE is launched or replaced during release validation.


### v1.7.1 checks

- Replaced the mode checkbox and badge with one full-width segmented switch. Tests cover right-side pointer selection, left-arrow selection, selected-mode no-ops, action labels, and capture controls.


### v1.8.0 checks

- Removed the separate Stop shortcut field and registration; only Start/Stop and Save replay remain. Existing custom shortcuts retain their original settings keys.
- The selected mode persists immediately. An isolated engine restart verifies restored Replay mode stays idle, then starts and stops RAM capture correctly.
- Retired controls and settings are covered by regression tests. Mode switching, capture toggles, remaining hotkeys, live settings, and startup-only updates remain covered.


### v1.8.1 checks

- Removed the Windows Graphics Capture session entirely to eliminate its yellow monitor outline on Windows 10. Primary-monitor capture now uses DXGI Desktop Duplication.
- Recording/replay controls, remembered idle mode, live settings, audio, and the red rec indicator remain in place. The border-producing session cannot be silently re-enabled by fallback.
- Frame delivery under heavy GPU load can differ between capture methods. Rotated monitors remain unsupported with this path.
- UI/hotkey/remembered-mode, audio/replay lifecycle, cursor rendering, and full MP4 decoding passed. All 120 synthetic alternating pictures decoded correctly.
- The motion stress test failed at 98% GPU load: only 23 distinct fixture images in 153 encoded frames over six seconds. This is a confirmed performance trade-off, accepted for removing the border; a game FPS cap may be necessary. It is not claimed as a stutter fix.
