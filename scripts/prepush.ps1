<#
.SYNOPSIS
  Local checks to run before `git push`, so the CI does not find what a machine can find first.

.DESCRIPTION
  Same order as the quick CI: clang-format 18 over the whole repository (as the CI does), build,
  ctest without tst_controls, and clang-tidy on the files scripts/ci-tidy-files.sh picks for the
  commits not yet on origin/main. Stops at the first failure.

  tst_controls (the QML suite) is not run here: it hangs under ctest on some machines. Run its files
  one by one when you touch QML (docs/SETUP.md).

.PARAMETER Preset
  CMake preset to build and test. Default: windows-debug-cc if your CMakeUserPresets.json defines it
  (as CLAUDE.md asks), otherwise windows-debug.
.PARAMETER SkipTests
  Skip ctest.
.PARAMETER SkipTidy
  Skip clang-tidy.
.PARAMETER Base
  Base of the clang-tidy file list (default origin/main).
#>
param(
    [string]$Preset = '',
    [switch]$SkipTests,
    [switch]$SkipTidy,
    [string]$Base = 'origin/main'
)

$ErrorActionPreference = 'Stop'
Set-Location (Split-Path $PSScriptRoot -Parent)

if (-not $Preset) {
    $Preset = 'windows-debug'
    if ((Test-Path 'CMakeUserPresets.json') -and
        (Select-String -Path 'CMakeUserPresets.json' -Pattern '"windows-debug-cc"' -Quiet)) {
        $Preset = 'windows-debug-cc'
    }
}
Write-Host "preset: $Preset"

function Find-Tool([string]$name, [switch]$Optional) {
    $cmd = Get-Command $name -ErrorAction SilentlyContinue
    if ($cmd) { return $cmd.Source }
    # pip puts the Python tools here when --user is used
    $scripts = Get-ChildItem "$env:APPDATA\Python" -Directory -ErrorAction SilentlyContinue |
        ForEach-Object { Join-Path $_.FullName 'Scripts' }
    foreach ($dir in $scripts) {
        $candidate = Join-Path $dir "$name.exe"
        if (Test-Path $candidate) { return $candidate }
    }
    if ($Optional) { return $null }
    throw "$name not found. Install it with: python -m pip install --user $name==18.1.8"
}

function Step([string]$title) { Write-Host "`n== $title" -ForegroundColor Cyan }

# MSVC environment (as CLAUDE.md), and VSLANG so ninja records the header dependencies.
if (-not $env:VSCMD_VER) {
    $vs = & "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * `
        -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    & "$vs\Common7\Tools\Launch-VsDevShell.ps1" -Arch amd64 -HostArch amd64 -SkipAutomaticLocation | Out-Null
    Set-Location (Split-Path $PSScriptRoot -Parent)
}
$env:VSLANG = '1033'
if (-not $env:VCPKG_ROOT) { $env:VCPKG_ROOT = 'C:\vcpkg' }

Step 'clang-format (whole repository, check only: nothing is rewritten)'
$clangFormat = Find-Tool 'clang-format'
$files = @(git ls-files '*.h' '*.cpp')
$bad = @()
for ($i = 0; $i -lt $files.Count; $i += 60) {
    $chunk = $files[$i..([Math]::Min($i + 59, $files.Count - 1))]
    # Windows PowerShell 5.1 turns native stderr into a terminating error under 'Stop'.
    $ErrorActionPreference = 'Continue'
    $out = @(& $clangFormat --dry-run --Werror @chunk 2>&1 | ForEach-Object { "$_" })
    $code = $LASTEXITCODE
    $ErrorActionPreference = 'Stop'
    if ($code) {
        $found = @($out | Where-Object { $_ -match 'error: code should be clang-formatted' } |
            ForEach-Object { ($_ -split ':')[0..1] -join ':' } | Select-Object -Unique)
        if (-not $found) {
            # clang-format itself failed (bad .clang-format, missing file...): do not report "all formatted".
            $out | ForEach-Object { Write-Host "  $_" -ForegroundColor Red }
            exit $code
        }
        $bad += $found
    }
}
if ($bad) { $bad | ForEach-Object { Write-Host "  needs clang-format: $_" -ForegroundColor Red }; exit 1 }
Write-Host "  $($files.Count) files checked, all formatted"

Step "build ($Preset)"
cmake --build --preset $Preset -- -j 2
if ($LASTEXITCODE) { exit $LASTEXITCODE }

if (-not $SkipTests) {
    Step 'ctest (without tst_controls)'
    ctest --preset $Preset -j 1 --timeout 120 --output-on-failure -E '^tst_controls$'
    if ($LASTEXITCODE) { exit $LASTEXITCODE }
}

if (-not $SkipTidy) {
    Step "clang-tidy (files changed since $Base)"
    $tidy = Find-Tool 'clang-tidy' -Optional
    $tidyMajor = 0
    if ($tidy) {
        $prev = $ErrorActionPreference
        $ErrorActionPreference = 'Continue'
        $ver = & $tidy --version 2>&1 | Out-String
        $ErrorActionPreference = $prev
        if ($ver -match 'version (\d+)') { $tidyMajor = [int]$Matches[1] }
    }
    if (-not $tidy -and $env:OS -ne 'Windows_NT') {
        Write-Host '  clang-tidy not found' -ForegroundColor Red
        exit 1
    } elseif ($env:OS -eq 'Windows_NT' -and (-not $tidy -or $tidyMajor -lt 19)) {
        if (-not $tidy) {
            Write-Host '  SKIPPED: clang-tidy not found (Windows needs version 19 or newer). The CI runs it.' -ForegroundColor Yellow
        } else {
            Write-Host "  SKIPPED: clang-tidy $tidyMajor on Windows cannot parse the MSVC STL (needs 19 or newer). The CI runs it." -ForegroundColor Yellow
        }
    } else {
        # (MSVC's STL, STL1000, needs Clang 19+, hence the skip above.)
        # Git's bash: a plain `bash` on PATH can be the WSL one.
        $bash = Join-Path (Split-Path (Split-Path (Get-Command git).Source)) 'bin\bash.exe'
        if (-not (Test-Path $bash)) { $bash = 'bash' }
        # Windows PowerShell 5.1 turns native stderr into a terminating error under 'Stop'.
        $prev = $ErrorActionPreference
        $ErrorActionPreference = 'Continue'
        $raw = & $bash scripts/ci-tidy-files.sh $Base HEAD false 2>&1
        $code = $LASTEXITCODE
        $ErrorActionPreference = $prev
        $raw | Where-Object { $_ -is [System.Management.Automation.ErrorRecord] } |
            ForEach-Object { Write-Host "  $($_.Exception.Message)" }
        if ($code) { Write-Host 'ci-tidy-files.sh failed' -ForegroundColor Red; exit $code }
        $list = @($raw | Where-Object { $_ -isnot [System.Management.Automation.ErrorRecord] -and "$_".Trim() })
        if (-not $list) {
            Write-Host '  no C++ file to analyse'
        } else {
            Write-Host "  $($list.Count) file(s)"
            $extra = @()
            if ($env:OS -eq 'Windows_NT') { $extra = @('--extra-arg=-D_ALLOW_COMPILER_AND_STL_VERSION_MISMATCH') }
            $ErrorActionPreference = 'Continue'
            & $tidy -p "build/$Preset" --quiet @extra @list 2>&1 | ForEach-Object { "$_" }
            $code = $LASTEXITCODE
            $ErrorActionPreference = $prev
            if ($code) { exit $code }
        }
    }
}

Write-Host "`nAll local checks passed. Push once per logical step; the CI decides its level (docs/SETUP.md)." -ForegroundColor Green
