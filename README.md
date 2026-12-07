# PlastumRec

Native Windows C++17 game recorder with a dark-gray interface, generated illustrated banner, custom red **rec** branding, and matching application icon. Windows 10/11, 64-bit. Captures the selected running DirectX 11 or DirectX 12 application without a yellow capture border.

## Download

### [Download PlastumRec.exe — Windows 64-bit](https://github.com/gamezone047/PlastumRec/releases/latest/download/PlastumRec.exe)

This link downloads **only the standalone application EXE** from the latest release. No source code, asset folders, or manual ZIP extraction is needed; the icon, artwork, and game-capture helper are built into the app. Save it in a writable folder and run it. Future versions update automatically from GitHub.

[Latest release notes](https://github.com/gamezone047/PlastumRec/releases)

## Standalone executable

Run the downloaded `PlastumRec.exe`. Copy **just that file** wherever you want to keep it. No installer, FFmpeg, separate DLL download, image files, or Visual C++ runtime installation is needed. It uses Windows components and the installed graphics driver. For direct game capture, the EXE automatically extracts its embedded helper DLL to an application-specific temporary location and loads it into the selected game.

Application files and recordings:

- `plastumrec.ini` beside the executable, for settings.
- MP4 recordings and saved replays in your chosen destination.
- A temporary game-capture helper DLL, extracted automatically from the EXE.

Keep the executable in a writable folder to save settings and install updates. Replay stays in RAM: no temporary clips, buffer directories, or logs. Updates temporarily create `.update.exe`, `.replacement.exe`, and `.previous.exe` files beside the app and clean them up after replacement. The app creates the chosen destination directory if necessary. The helper stops copying frames when recording stops. Cleanup is attempted when capture stops. Windows can keep the DLL loaded until the game exits; if it is still in use, cleanup is retried on a subsequent app launch. After an application update, a game still holding an older helper must be restarted before the new helper can be used. No capture is uploaded.

## Use

1. Run a supported 64-bit DirectX 11 or DirectX 12 game/application and select it from **Application**. The list shows window titles, executable names and process IDs so you can distinguish several running applications. **Refresh** updates the list; opening the dropdown also refreshes it. Your choice is saved immediately and restored on the next launch, even if the application's window title or process ID changes. If the saved application is not running, its choice is retained; start it and refresh. If several windows of that application are running, choose the intended window. Click Record/Start or press **F9** to capture the selected application regardless of which window has focus. Stop before changing the capture source. There is no automatic desktop-capture fallback.
2. Select the destination with **Browse**, then choose resolution, FPS, and video quality. Defaults are Native game resolution, 30 FPS, and Balanced quality.
3. The large two-position switch selects **Record mode** on the left or **Replay mode** on the right. The selected half is highlighted. Click the desired side, use Left/Right while focused, or press Space to toggle. Clicking the selected mode does nothing. Changing the mode does not start an idle recorder. The selected mode is remembered between launches. Restoring Replay mode leaves the buffer idle until Start is pressed.
4. In **Record mode**, one full-width **Record / Stop** button starts and finishes a normal MP4. Save replay is hidden.
5. In **Replay mode**, **Start / Stop** controls the rolling RAM buffer and **Save replay** exports the retained footage. Replay length is editable only in this mode (4–3600 seconds). Save is enabled only with footage available. Stop preserves the buffer; Start begins a fresh buffer. Each successful save consumes its interval so subsequent saved clips do not overlap.
6. **Include system audio** is on by default. **Include microphone audio** is optional and off by default. Both are mixed into a single AAC track when enabled. System audio includes all playback on the selected Windows output device; it is not restricted to the captured game.

| Action | Default shortcut |
|---|---|
| Start / Stop in either mode | F9 |
| Save replay | F11 |

Settings still save and apply live, without an Apply button or a permanent explanatory label. Dropdowns and audio toggles apply immediately; typed values apply after a 500 ms pause. Custom Start/Stop and Save replay shortcuts are preserved. Duplicate or conflicting shortcuts are rejected. The main button and F9 both toggle capture. Repeated commands are ignored while a capture command is pending.

**Output brightness** adjusts saved video from **25% to 200%**. **100%** preserves the original picture; lower values darken it, and higher values brighten it. **Reset** returns to 100%. The value is remembered between launches. Slider changes apply after a brief pause while dragging, including during active recording. They affect new frames without splitting the MP4 or clearing replay history; footage already buffered or saved retains its original brightness. The control does not alter the game, monitor brightness or Windows display settings.

If recordings look overexposed, try a lower output brightness and compare a short clip. This is a manual adjustment of the captured SDR image. It cannot recover highlight detail that was already clipped during capture. OLED describes the panel technology; diagnosing HDR-related overexposure requires knowing the game's and Windows' HDR settings. Proper HDR capture preserves the HDR pixels and then converts them to SDR with tone mapping, as described in [Microsoft's HDR capture guidance](https://learn.microsoft.com/en-us/windows/win32/direct3darticles/high-dynamic-range#capturing-hdr-and-wcg-screen-content). Full HDR capture and tone mapping are not implemented in this release.

Changing resolution, FPS, quality, or audio safely finalizes the manual file and continues in a new MP4, or restarts replay history. Changing modes during capture continues in the new mode. Save wanted replay footage before changing capture format or mode. Replay length, destination, and shortcuts update without restarting capture. A new destination affects subsequently created files. Invalid partial text edits leave the last valid settings active. Closing PlastumRec finalizes manual recording and discards unsaved replay. If the game closes or its capture surface changes size, capture stops and any existing replay stays available to save. Start again after the game is ready.

The recording-priority option and its GPU scheduling changes have been removed. Legacy PrioritizeRecording and Display entries are ignored and removed on the next settings save. Normal Windows GPU scheduling is used.

## Encoding and memory

Video is H.265/HEVC Main, 8-bit 4:2:0, in MP4 with `hvc1` tagging. System audio uses WASAPI loopback capture on the default Windows playback device selected when recording starts. Optional microphone capture uses the selected input. Both sources are aligned to the video clock and mixed into one AAC stereo track at 48 kHz / 128 kbps. When both sources are enabled, each is reduced to 70% before mixing, with clipping protection. The unchecked microphone option does not open or capture the microphone endpoint. Record uses the current checkbox state even when Apply was not pressed. Disable both audio options for video-only files. If Windows or another app monitors microphone audio into the playback device (for example, Listen to this device), that monitored sound is already part of system audio; turn off that external monitoring to exclude it. Silence from either source does not stall the other. Restart capture if the playback device changes; audio routed to a different device or protected/exclusive playback might not be captured.



High quality, Balanced, and Smaller files use NVIDIA quality targets 22, 26, and 30. Windows encoder controls can differ. Size depends on motion, resolution, and quality. Scaling preserves aspect ratio with black padding where needed. Record uses the currently selected FPS immediately. After warm-up, the status line shows the achieved submission rate, target, and new capture-frame delivery rate (for example, `60.0/60 FPS; 59.8 fresh`), refreshed about every five seconds. A large difference indicates that encoded frames are repeating the last available capture image. Fresh counts newly delivered game frames, not a pixel-change analysis or a measurement of the game's FPS. A paused or minimized game may stop presenting new frames. FPS is a target: missed capture deadlines extend frame durations to preserve real-time playback. 4K and 120 FPS require adequate hardware.

Direct game capture copies frames from the selected application's DirectX presentation path into a fixed set of shared GPU textures. The recorder scales and encodes those frames separately. When all capture textures are busy, the helper skips a frame rather than waiting for the recorder. This path does not create a Windows Graphics Capture session and does not request the yellow monitor-edge indicator. It also excludes other desktop windows from the video. The small red rec indicator remains visible during capture.

The capture helper supports 64-bit DirectX 11 and DirectX 12 SDR applications using 8-bit RGBA/BGRA swap chains. DirectX 12 frames are transferred through Windows' D3D11-on-12 interoperability API. If the helper cannot start, the app first checks for Windows' modern border-free window-capture capability. On supported systems it requires explicit access from Windows and verifies that the session's border requirement is off before starting. Permission denial or a failed border check stops capture. No yellow-border session is used as a fallback. The selected process and window identity stay fixed, and only its client image is copied.

When those border-control APIs are absent (including the tested Windows 10 system), the previous `PrintWindow` compatibility path remains available, except for Dota 2. That legacy method can cause some applications to visibly flicker, so it is never used for `dota2.exe`. Dota 2 uses direct capture or permitted border-free Windows capture; if neither starts, the app reports a compatibility error. Selecting DirectX 11 and restarting Dota 2 may enable direct capture, but it does not guarantee success. A successful compatibility choice is remembered for that running window during the recorder session, so Stop/Start does not repeat the failed helper startup. None of these methods falls back to capturing the desktop.

Window copying runs on a separate worker with reusable image buffers and at most one completed image waiting for the recorder. It stops making requests while the recorder has an unread image, rather than repeatedly copying frames that will be discarded. After a synchronous copy, it leaves at least the same amount of time for recovery before the next request. Fast copies can still reach the selected FPS; expensive copies automatically run less often to reduce their impact on gameplay. This limits the worker's copy duty, not the game's total GPU usage or FPS loss.

A slow or unresponsive application cannot indefinitely block the recorder's Stop command. Capture stops if image delivery hangs, preserving any completed replay. A minimized game may pause image delivery. Compatibility depends on the application's rendering behavior; some games return black or stale images or do not support window copying. It uses CPU image transfer before GPU scaling/encoding, so its fresh-image rate can be below the selected output FPS. **Gameplay takes priority in this fallback:** a 60 FPS file can contain repeated images when copying the game is expensive. In one synthetic test, this safeguard reduced fresh recording images from approximately 56 to 26 per second. Direct game capture does not use this recovery delay. A specific improvement in gameplay FPS has not been verified in WoW.

GPU-aware Windows HEVC encoders receive a fixed pool of GPU textures directly. Encoders that reject this setup retry memory input with a reused transfer texture. NVIDIA's direct encoder remains available automatically. Unchanged images reuse their converted output until the source, cursor or brightness changes, avoiding repeated full-frame GPU processing.

The fixed encoder queue keeps memory independent of session length, and Stop drains completed output. A replay includes the latest completed frames. Game rendering, capture transfer, scaling, and encoding still share available hardware resources, so the selected FPS is a target, not a guarantee. A successful decode or a file reporting 60 FPS alone does not establish smooth motion; direct-capture validation must check the changing image contents as well.

A single capture/encode pipeline runs only after Record is pressed. Replay stores compressed packets in RAM with a 512 MiB target cap, trimmed at keyframes. If the requested duration exceeds available buffer space, the app retains a shorter history and reports this. An export temporarily keeps its snapshot alive while capture continues, so total process memory can exceed the ring's cap. Long manual recordings stream directly to the final MP4.

Saved replay begins on a keyframe within the requested interval. It never exceeds the chosen duration and can be up to approximately two seconds shorter because it is copied without re-encoding. During warm-up it contains only available footage. Export copies encoded packets without another encode. Recording starts at the next forced keyframe. Save can run concurrently with capture; only one replay export runs at a time. **Save replay is available only in replay mode with footage buffered**, including after Stop. After a successful save, previously saved video/audio is removed from the eligible buffer. A forced keyframe starts the next segment while capture continues. Saving a paused buffer twice is prevented; failed exports do not advance the save boundary. A compact, non-interactive **Replay saved · 00:30.0** notification appears immediately to the right of the red **rec** indicator at the top-left for 3.5 seconds. Saving after Stop keeps the same notification position without making **rec** reappear. The notification does not appear on failure and is excluded from capture on supported Windows versions.

## Limitations

- Tested on NVIDIA hardware. Intel/AMD and Windows software HEVC paths need validation on matching systems.
- The application selector supports 64-bit DirectX 11 and DirectX 12 applications. Direct capture requires an 8-bit RGBA/BGRA SDR swap chain; its window-copy fallback depends on the selected game's compatibility. DirectX 9/10, OpenGL, Vulkan, 32-bit games, and protected capture surfaces are not validated or supported. Direct capture uses the game's graphics adapter; window copying uses the adapter for its monitor. Multi-adapter systems still need validation.
- HDR tone mapping, webcam video, region capture, and automatic Windows startup are not implemented.
- A game closing, changing its capture surface, or losing its graphics device can interrupt capture. Locked desktops, protected content, and disconnected devices can also interrupt capture. Reopen after changing microphone devices. Windows desktop-app microphone permission must allow access.
- MP4 metadata is finalized when recording stops. A crash, forced termination, or disk failure can leave the requested MP4 incomplete. There are deliberately no on-disk recovery buffers. Unsaved replay is lost on exit.

## Build

Install Visual Studio / Build Tools with **Desktop development with C++** and Windows SDK 10.0.17763 or newer (including Direct3D 11/12 headers):

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\build.ps1
```

Builds the capture helper first, then compiles C++17 with optimization, `/W4`, static C++ runtime, embedded manifest, artwork, icon, helper DLL, and license notices into `bin\PlastumRec.exe`. Distribute only that EXE; the DLL in the build directory is a development artifact. Alternatively:

```powershell
cmake -S . -B build-cmake -A x64
cmake --build build-cmake --config Release
```

`third_party/nvEncodeAPI.h` is NVIDIA's MIT-licensed API header, version 12.1. `third_party/minimp4.h` is the CC0 MP4 muxer; its HEVC configuration record is patched to carry encoder SPS profile/tier/level information and 4:2:0 metadata. The helper uses the BSD-licensed MinHook 1.3.4 sources under `third_party/minhook`; it is compiled and embedded rather than downloaded at runtime. Notices are embedded and available through **About**. See `third_party/NOTICES.txt` for source locations and terms.

Brand sources are in `assets`; `GENERATION.md` records their generation prompts. `scripts/build-icon.ps1` produces the multi-resolution Windows icon from `icon-generated.png`.

## Validation

Native smoke tests cover 720p/30 without audio and 1080p/60 with AAC microphone capture. Interactive tests cover the standalone UI, RAM replay, Record/Stop/Save hotkeys, and replay arming without capture, Record starting RAM capture, Stop preserving the buffer, and saving after Stop. Completed outputs are probed and fully decoded using development-only FFmpeg tools; the application does not invoke them.

```powershell
.\scripts\build-smoke.ps1
.\scripts\verify-clips.ps1 -Folder 'G:\path\to\test-clips' -ToolsDirectory 'G:\path\to\development-tools'
```

Earlier standalone tests checked that the selected output folder remained empty while replay ran. Version 2.0 additionally extracts the embedded capture helper temporarily; the download still needs no accompanying files. The executable imports Windows system libraries only. Updater tests cover numeric versions, draft/prerelease exclusion, allowed release URLs, SHA-256 verification, and invalid executables.

## Recording indicator

A small red **rec** indicator appears at the top-left of the primary display only while capture is running (manual recording or replay capture). It is hidden on startup, while replay is merely armed, and after Stop. The FPS counter has been removed. The indicator is click-through, does not take focus, remains visible when the recorder is minimized, and is excluded from recording on supported Windows versions.

This is a desktop overlay. It stays above normal, windowed 3D, and borderless-fullscreen windows, but cannot reliably cover exclusive-fullscreen games, protected surfaces, other topmost overlays, or the secure desktop.

The unchanged recording indicator is not repeatedly raised or repainted on the one-second status timer. It updates when recording starts/stops or display geometry changes, avoiding unnecessary fullscreen composition changes.

## Automatic updates and publishing

Repository: https://github.com/gamezone047/PlastumRec

The app checks the latest published stable GitHub Release once at startup. There is no hourly polling or Check updates button. Restart the app to check again. A higher numeric `vMAJOR.MINOR.PATCH` version with an asset named exactly `PlastumRec.exe` is downloaded over HTTPS. The expected asset URL is restricted to this repository; its GitHub SHA-256 digest and size are checked, and the executable must be Windows x64. No GitHub token is stored in the app. Offline/rate-limited checks leave recording available.

Installation waits until no capture or unsaved replay is active. The new EXE waits for the current process to exit, replaces it, restarts the app, and removes the old backup. INI settings and saved videos are preserved. No installer or admin rights are required in a writable folder. Publishing access to the repository controls which binaries the app trusts. Binaries are not Authenticode-signed.

To publish a new build:

1. Update `PLASTUMREC_VERSION` in `src/version.hpp`, build and test, then commit and push to `main`.
2. Create release notes and run `scripts/publish-release.ps1 -Version 1.2.0 -NotesFile path/to/notes.txt`. This builds and uploads a **draft** release.
3. Test the asset and publish the draft on GitHub. Alternatively, upload the tested EXE manually to a new GitHub Release tagged with the matching version. Name the asset `PlastumRec.exe` and mark the stable release as latest.

Drafts, prereleases, equal versions, and downgrades are ignored. Keep version tags immutable and increment the version for every new build. Only the latest release/build is retained on GitHub. Builds from v1.1.0 onward update automatically; older pre-updater builds need the current EXE installed manually once.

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


### v2.0.0 changes and checks

- Direct capture of a selected running 64-bit DirectX 11 or DirectX 12 SDR application replaces the production desktop-capture path.
- The standalone EXE embeds and extracts its capture helper. Stopping capture stops frame copying; DLL cleanup respects the game's module lifetime.
- Source closure or resize stops capture while retaining an existing replay for saving. The application never switches to desktop capture automatically.
- A bounded three-texture queue preserves captured frames in order when GPU completion arrives in bursts. Startup discards frames captured before the encoder is ready. This avoids dropping queued images and repeatedly encoding the previous image.
- Owned DirectX 11/12 moving-counter fixtures verify the actual decoded picture contents, including capture while another window completely covers the fixture. Native 1080p60 baseline checks passed. With artificial GPU load averaging about 97.5% and peaking at 98%, DX11 delivered 360 distinct images in 360 encoded frames; DX12 delivered 335 distinct images with no steady-state source-image loss and no hold longer than two frames. The final DX12 check after the startup fix preserved all 326 source images at about 96% average GPU usage; the source itself rendered roughly 54 FPS under that load.
- A two-minute native 1080p60 replay soak saved four non-overlapping clips totaling 118 seconds. All decoded successfully. Private memory varied by about 1.45 MiB after warm-up and handle count by one. Three clips had no repeated counter images; one repeated a single image once.
- Stop/restart reused one helper, closing/resizing the source retained the replay, an older loaded helper was rejected with a restart-game instruction, and test applications fully exited without hanging. The release executable's embedded artwork, icon, notices and x64 helper are checked with `PlastumRec.exe --self-check` without starting its UI or updater.
- Validation used test applications on Windows 10 with an RTX 3070. A real-game test and the originally reported two-hour session have not been repeated. These results do not guarantee 60 distinct frames per second for every game or GPU load.

Repeatable direct-capture checks (development only):

```powershell
.\scripts\build-game-tests.ps1
.\scripts\test-game-capture.ps1
.\scripts\test-game-lifecycle.ps1
.\scripts\test-game-lifecycle.ps1 -Renderer dx12 -SourceEnd soak
```

### v2.0.1 changes and checks

- Added an Application selector and Refresh button. Explicit selection replaces foreground-based guessing, including when several graphics applications are running.
- The selected executable is saved in `plastumrec.ini` and restored when the app is reopened. Missing applications retain their default; duplicate windows require an explicit choice. Window handles and process IDs are never saved as a persistent default.
- Selection is locked during capture. Refresh preserves the selected live window, and starting capture validates its process identity so a stale window cannot redirect recording to another application.
- Saved paths use an ASCII encoding of UTF-8 so non-English folder names survive existing ANSI settings files. UI checks cover persisted defaults, restarted applications, unavailable targets, duplicate windows and selection locking. A two-application integration check verifies F9 targets the chosen window while the other has focus and produces a decodable MP4.

### v2.0.2 changes and checks

- Added automatic border-free window copying for the selected application when its direct-capture helper cannot start. Selection, saved defaults, audio settings, Record/Replay modes and the standalone EXE distribution remain the same.
- Fixed helper startup for applications with filtered message loops. Memory-only startup diagnostics distinguish an absent helper from graphics initialization; an absent bootstrap falls back sooner.
- Window copying uses a separate worker and three reusable image buffers. Stop waits at most 250 ms for that worker. A stalled worker retains its own resources safely; duplicate workers for that process are rejected until it finishes, and the total outstanding worker count is bounded.
- A native 2560×1440 WoW window-copy probe returned 146 distinct nonblack images in 3.012 seconds (about 48 FPS), without a yellow border. WoW was subsequently closed, so final integrated recording tests used off-screen test applications. A two-hour gameplay session has not been repeated.
- Off-screen DirectX 11/12 moving-counter recordings passed content checks while covered by another off-screen window. The compatibility path delivered 294 distinct images in 360 encoded DX11 frames and 358 in 359 DX12 frames; neither held one image for more than two encoded frames. No helper was loaded for forced compatibility tests.
- Stop/Start, source closure and source resize passed for both compatibility fixtures; completed replays remained available to save. Blocked-call lifetime and shutdown bounds were reviewed in code; a synchronous API hang was not reproduced.
- Automatic fallback was exercised with a DirectX 12 fixture whose 10-bit surface the direct helper rejects: the window-copy result contained 360 distinct images in 360 frames, and restarting capture reused that backend in 141 ms. Normal direct-capture regression checks produced 359 distinct images in 360 frames for both DirectX 11 and 12, with a maximum hold of two frames.
- A 30-second native 1080p60 compatibility replay soak saved three non-overlapping clips totaling 28 seconds. After warm-up, private memory varied by 344,064 bytes, handle count by two, and GDI object count stayed constant. All seven lifecycle/soak replay clips fully decoded; none of the three soak clips held one counter image for more than two encoded frames.
- The release EXE's embedded artwork, icon, notices and helper passed its noninteractive self-check. It imports Windows system libraries only; updater metadata, version, digest and invalid-image checks passed.

Silent development checks keep fixtures entirely outside the virtual desktop and do not activate them:

```powershell
.\scripts\build-game-tests.ps1
.\scripts\test-game-capture.ps1 -WindowCopy -Quiet
.\scripts\test-game-capture.ps1 -AutoFallback -Quiet -Renderer dx12
.\scripts\test-game-lifecycle.ps1 -WindowCopy -Quiet
.\scripts\test-game-lifecycle.ps1 -WindowCopy -Quiet -Renderer dx12 -SourceEnd soak
.\scripts\test-filtered-startup.ps1 -Quiet
```

### v2.0.3 changes and checks

- Added a dark Output brightness slider with a percentage readout and Reset button. The 25–200% value defaults to 100%, saves automatically and is restored on startup.
- Brightness applies on the GPU before H.265 encoding, including the captured cursor. At 100% the adjustment pass is bypassed. Adjusted capture reuses one additional GPU image; no CPU image readback, runtime shader compiler or extra distributed files are required.
- Live changes preserve a manual recording's file and the existing replay history. Already encoded footage is not changed retroactively.
- The shader source is `src/brightness.hlsl`; regenerate its embedded bytecode with `scripts/build-brightness-shaders.ps1` after editing it.
- Silent GPU tests verified exact identity at 100%, darker/brighter gradient and color-bar pixels, preserved black and alpha, and unchanged source pixels. One continuous H.265 encode switched 100% → 50% → 150% → 100%; the decoded neutral patch measured RGB 128 → 64 → 192 → 128 across its 240 frames.
- Hidden UI tests covered the actual startup loader, missing/default and out-of-range values, automatic saving, reset, debounce and capture-state controls. Off-screen engine tests retained a single six-second manual file through a brightness change and saved two non-overlapping replay intervals totaling 9.05 seconds without discarding earlier footage. All outputs decoded with the expected brightness transitions.

```powershell
.\scripts\build-brightness-tests.ps1
.\scripts\test-brightness.ps1
.\scripts\build-game-tests.ps1 -ReuseHelper
.\scripts\test-game-lifecycle.ps1 -WindowCopy -Quiet -Renderer dx12 -SourceEnd brightness
.\scripts\test-game-lifecycle.ps1 -WindowCopy -Quiet -Renderer dx12 -SourceEnd brightness-manual
```

### v2.0.4 changes and checks

- Moved the saved-replay notification beside **rec**, with a compact one-line duration. A private inactive-desktop test verified its placement, click-through/no-activation behavior, stopped-replay position and 3.5-second hiding.
- Removed repeated z-order/show/repaint operations for an unchanged recording indicator. One hundred repeated active/idle ticks produced no position or paint invalidation in the regression check.
- Added strictly gated modern Windows capture after direct capture fails. Missing border-control APIs are detected before requesting access or creating a session; a denied permission, failed runtime capability or non-disabled border prevents capture. The existing WoW-compatible path remains available on older Windows.
- Disabled the repaint-based fallback for Dota 2 in response to a reported screen-flicker problem. The exact cause on the reporting PC is unconfirmed; this is a compatibility safeguard, not a claim that every possible flicker cause is fixed.
- The Windows 10 capability test verified zero permission requests, session creations and session starts. The Windows 11 successful-capture branch and Dota 2 gameplay could not be exercised on this test system. Support for every game, rendering API or protection system is not guaranteed.
- Silent six-second recording regressions decoded all 360 frames for direct DX11, forced window-copy and automatic compatibility capture. Their longest repeated-image runs were two, three and two frames respectively; a cached compatibility restart took 172 ms. An owned test fixture with the Dota 2 executable name was rejected before legacy capture, without producing a recording.

```powershell
.\scripts\build-hud-test.ps1
.\scripts\test-hud.ps1
.\scripts\test-compatibility-gate.ps1
```

### v2.0.5 performance work and checks

- Limited synchronous window-copy work with consumer backpressure and a recovery interval after each copy. A deterministic test replaces only the system-call boundary with a slow synchronous service on an owned offscreen window: it verified no unnecessary calls while paused, recovery gaps of at least 31 ms, 26 distinct copied frames, stale-frame rejection on resume and a 0.15 ms Stop. This test simulates a slow source; it does not measure WoW gameplay.
- Removed a redundant GPU flush before the encoder's existing submission and reused the CPU compatibility path's readback texture. Shared-texture ownership flushes remain in place.
- Added pooled GPU input to compatible Windows HEVC encoders. Fixed asynchronous encoder unlock ordering and wait for an explicit drain-complete event rather than assuming pending frames finish within 200 ms. GPU input, forced memory input and simulated GPU-setup rejection each encoded and decoded exactly 120 correctly ordered test frames. Input submission averaged 0.70 ms/frame on the GPU path versus 3.86 ms/frame with memory input in this isolated test; these figures are not gameplay FPS measurements.
- Verified converted-image reuse with byte-identical NV12 output and no additional conversion for 20 unchanged frames. Brightness changes, cursor appearance/movement/removal and new source images invalidated the cache correctly, without manipulating the user's cursor.
- Silent animated DX11 recording decoded 601 distinct images in 601 frames. The final window-copy test decoded 601 frames with 264 distinct images and no repeated-image run longer than three frames. The slower fresh-image rate is the deliberate fallback trade-off described above.
- Off/on/recovery game-fixture benchmarks did not reproduce the reported gameplay FPS drop. Background variation was substantial, so no numerical gameplay FPS improvement is claimed. Real gameplay and long sessions still need confirmation; zero-overhead recording is not promised.

Development checks (all test outputs stay on G:):

```powershell
.\scripts\build-window-copy-budget-test.ps1
.\scripts\test-window-copy-budget.ps1
.\scripts\build-windows-encoder-test.ps1
.\scripts\build-recording-overhead.ps1
.\scripts\test-recording-overhead.ps1 -Backend auto
.\scripts\test-recording-overhead.ps1 -Backend window-copy
```
