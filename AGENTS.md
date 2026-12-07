# Project instructions

## Release delivery preference

- Publish future application updates to `gamezone047/PlastumRec` on GitHub, with the standalone binary attached to a versioned release as `PlastumRec.exe`.
- Do not manually overwrite, copy new builds into, or replace the user's installed local EXE, including `standalone/PlastumRec.exe`. Preserve its settings. The user wants to launch that existing EXE themselves to observe automatic updating from GitHub.
- Do not launch the user's installed EXE during release work, since that could trigger its automatic update before the user tests it.
- Compile locally as needed and run update tests only with isolated test copies. Build outputs are development artifacts, not installation updates.
- After publishing and verifying a new release, remove older GitHub releases and their binary assets so only the latest release/build remains. Preserve source history and tags unless explicitly asked otherwise.
- Keep the README's direct latest-release download link prominent. It must download only `PlastumRec.exe`, not a source archive or asset bundle.
- The user authorized embedding a temporary game-capture DLL inside the standalone EXE. The app may extract it for direct game capture and clean it up after the game releases it; no separate helper download is required.

## Storage preference

- Keep this project in its existing directory on G:.
- Place agent-created temporary files and downloaded test dependencies in `G:\Codex\Temp`, and discretionary caches in `G:\Codex\Cache`.
- Do not change system-wide TEMP/TMP settings or relocate existing projects.
