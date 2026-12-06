param([Parameter(Mandatory=$true)][ValidatePattern('^\d+\.\d+\.\d+$')][string]$Version,
      [Parameter(Mandatory=$true)][string]$NotesFile)
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$versionHeader = Get-Content -Raw (Join-Path $root 'src\version.hpp')
if ($versionHeader -notmatch ('#define PLASTUMREC_VERSION "' + [regex]::Escape($Version) + '"')) {
    throw 'Set PLASTUMREC_VERSION in src/version.hpp to the release version first.'
}
if (!(Test-Path -LiteralPath $NotesFile -PathType Leaf)) { throw 'Release notes file is missing.' }
if (git -C $root status --porcelain) { throw 'Commit source changes before publishing a release.' }
& (Join-Path $PSScriptRoot 'build.ps1')
$tag = "v$Version"
gh release create $tag (Join-Path $root 'bin\PlastumRec.exe') --repo gamezone047/PlastumRec --target main --title "PlastumRec $Version" --notes-file $NotesFile --draft
if ($LASTEXITCODE -ne 0) { throw 'Draft release upload failed.' }
Write-Host "Draft uploaded. Test the build, then publish the draft at https://github.com/gamezone047/PlastumRec/releases ."
