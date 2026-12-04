# Makes a release on this PC, without GitHub Actions:
#
#   powershell -ExecutionPolicy Bypass -File release.ps1 -Version 0.2.0
#
# 1. Checks: main is clean, the same as GitHub's main, the tag is new, gh is logged in.
# 2. Tags v<Version> HERE first (Inspector shows the version git describe finds when it is built).
# 3. Runs check.bat (build and every check). If anything fails, the tag is removed again.
# 4. Makes the installer (Inno Setup) and the two zips in build\release\. Inspector Test FX is not in them.
# 5. Asks you (or not, with -Yes: only when you already said to release), then pushes the tag and creates the
#    GitHub release with the three files (gh).
#
# Needs Inno Setup 6 and the GitHub CLI (both installed with winget, pinned: JRSoftware.InnoSetup 6.7.3,
# GitHub.cli 2.106.0) and a one-time "gh auth login".

param([Parameter(Mandatory = $true)][string]$Version, [switch]$Yes)

# Not "Stop": Windows PowerShell 5.1 would stop at the first line a program writes to stderr (gh and git do that
# even when all is well). Every step checks its exit code instead.
$ErrorActionPreference = "Continue"
Set-Location $PSScriptRoot
$tag = "v$Version"

function Stop-Release ([string]$why) {
    Write-Host "Not released: $why" -ForegroundColor Red
    exit 1
}

if ($Version -notmatch '^\d+\.\d+\.\d+$') { Stop-Release "the version must look like 0.2.0" }

$gh = (Get-Command gh -ErrorAction SilentlyContinue).Source
if (-not $gh) { $gh = "$env:ProgramFiles\GitHub CLI\gh.exe" }
if (-not (Test-Path $gh)) { Stop-Release "the GitHub CLI is not installed (winget install --id GitHub.cli --version 2.106.0 --exact)" }

$iscc = @("$env:LOCALAPPDATA\Programs\Inno Setup 6\ISCC.exe", "${env:ProgramFiles(x86)}\Inno Setup 6\ISCC.exe", "$env:ProgramFiles\Inno Setup 6\ISCC.exe") |
    Where-Object { Test-Path $_ } | Select-Object -First 1
if (-not $iscc) { Stop-Release "Inno Setup 6 is not installed (winget install --id JRSoftware.InnoSetup --version 6.7.3 --exact)" }

& $gh auth status *> $null
if ($LASTEXITCODE -ne 0) { Stop-Release "gh is not logged in: run 'gh auth login' once" }

if ((git rev-parse --abbrev-ref HEAD) -ne "main") { Stop-Release "you are not on main" }
if (git status --porcelain) { Stop-Release "there are uncommitted changes (git status)" }
git fetch --quiet origin
if ((git rev-parse HEAD) -ne (git rev-parse origin/main)) { Stop-Release "main is not the same as GitHub's main: push (or pull) first" }
if (git tag --list $tag) { Stop-Release "the tag $tag already exists here" }
if (git ls-remote --tags origin "refs/tags/$tag") { Stop-Release "the tag $tag already exists on GitHub" }

git tag $tag
Write-Host "Tagged $tag here (not pushed yet). Running every check..." -ForegroundColor Cyan
& cmd /c "`"$PSScriptRoot\check.bat`""
if ($LASTEXITCODE -ne 0) {
    git tag -d $tag | Out-Null
    Stop-Release "a check failed (the tag $tag was removed again)"
}

$out = Join-Path $PSScriptRoot "build\release"
if (Test-Path $out) { Remove-Item $out -Recurse -Force -ErrorAction Stop }
New-Item -ItemType Directory $out -ErrorAction Stop | Out-Null

& $iscc /Q "/DAppVersion=$Version" installer\Inspector.iss
if ($LASTEXITCODE -ne 0) { git tag -d $tag | Out-Null; Stop-Release "the installer did not build" }
$installer = Get-Item "build\installer\Inspector-Setup-$Version.exe"
Copy-Item $installer.FullName $out
Compress-Archive -Path "build\Inspector_artefacts\Release\VST3\Inspector.vst3" -DestinationPath "$out\Inspector-VST3-$tag.zip"
Compress-Archive -Path "build\Inspector_artefacts\Release\Standalone\Inspector.exe" -DestinationPath "$out\Inspector-App-$tag.zip"
$files = Get-ChildItem $out | ForEach-Object { $_.FullName }

Write-Host ""
Write-Host "Ready to publish $tag with:" -ForegroundColor Cyan
Get-ChildItem $out | ForEach-Object { Write-Host ("  {0}  ({1:N1} MB)" -f $_.Name, ($_.Length / 1MB)) }

if (-not $Yes) {
    $answer = Read-Host "Push the tag and create the GitHub release now? (yes/no)"
    if ($answer -ne "yes") {
        git tag -d $tag | Out-Null
        Stop-Release "you said no (the tag $tag was removed again; the files stay in build\release)"
    }
}

$notes = @(
    "Inspector loads other VST3 plugins (two chains of up to six) and measures them from the outside: what the EQ does, how and where it clips, which harmonics it adds, whether the EQ is before or after the clipping, and the memory (compression, sag or bias shift, gate). It fits a simple model (EQ, clipping curve, EQ) and can save it as a custom-amp preset. Live mode shows the input-to-output curve, the spectrum, a scope and the harmonics while you play, or with its own test signals. Two chains can be compared side by side or as a null test (1 - 2)."
    ""
    "**Easiest:** run ``$($installer.Name)``. It installs the VST3 plugin (your DAW lists it under **Kursat**) and the standalone app (Start menu: **Inspector**)."
    ""
    "**Or by hand:** unzip ``Inspector-VST3-$tag.zip`` and copy the ``Inspector.vst3`` folder to ``C:\Program Files\Common Files\VST3\``, then rescan plugins. ``Inspector-App-$tag.zip`` has the standalone app."
    ""
    "In the app: **+ Add** a plugin to chain 1 (and chain 2 to compare), set its knobs, then **Live** (play, or pick a test signal) or **Measure** (offline: live audio is silent while it runs). **Save report** writes the graphs and the numbers to ``Documents\Inspector reports``. Needs 64-bit Windows."
    ""
    "**How to use it:** the manual is on the project page: https://github.com/kuzunlu/inspector#readme. In the app, rest the mouse on any button, box or tab for a short tip. Drag the window's edge to resize it; the **Size** box makes the page bigger (it scrolls)."
    ""
    "For your own learning: please do not publish measured models of paid plugins."
) -join "`n"

git push origin $tag
if ($LASTEXITCODE -ne 0) { Stop-Release "the tag could not be pushed (it is still here: git tag -d $tag to remove it)" }
& $gh release create $tag @files --verify-tag --title "Inspector $tag" --notes $notes
if ($LASTEXITCODE -ne 0) { Stop-Release "gh could not create the release (the tag is on GitHub; try: gh release create $tag build\release\*)" }
Write-Host "Released $tag." -ForegroundColor Green
