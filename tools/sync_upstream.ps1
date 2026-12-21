# SPDX-License-Identifier: GPL-3.0-or-later
# Syncs upstream updates from https://github.com/nitinbngowda/OpenN3Display.git
# while keeping all Custom OSD, Dual-Mode Field Stream, Analog Boost & Motorola APK extensions intact,
# then automatically rebuilds ARM64 device binaries, OpenN3Field-Motorola.apk, and OpenN3Display.exe!
param(
    [string]$UpstreamUrl = 'https://github.com/nitinbngowda/OpenN3Display.git',
    [string]$Branch = 'main',
    [switch]$Rebase,
    [switch]$AutoStash,
    [switch]$SkipRebuild,
    [switch]$SkipExe
)
$ErrorActionPreference = 'Stop'
Push-Location (Join-Path $PSScriptRoot '..')
try {
    $remotes = git remote
    if ($remotes -notcontains 'upstream') {
        Write-Host "Adding upstream remote -> $UpstreamUrl"
        git remote add upstream $UpstreamUrl
        if ($LASTEXITCODE) { throw 'Failed to add upstream remote' }
    }

    $stashed = $false
    $dirty = git status --porcelain --untracked-files=no
    if ($dirty) {
        if ($AutoStash) {
            Write-Host 'Stashing tracked mini-patch changes before upstream pull...'
            git stash push -m 'sync_upstream tracked mini-patch'
            if ($LASTEXITCODE) { throw 'git stash failed' }
            $stashed = $true
        } else {
            throw 'Working tree has uncommitted tracked changes. Commit them first or pass -AutoStash.'
        }
    }

    Write-Host "Fetching upstream/$Branch..."
    git fetch upstream $Branch
    if ($LASTEXITCODE) { throw 'git fetch upstream failed' }

    $incoming = git log --oneline "HEAD..upstream/$Branch"
    if (-not $incoming) {
        Write-Host "Already up to date with upstream/$Branch."
    } else {
        Write-Host "Incoming commits from upstream/${Branch}:"
        $incoming | ForEach-Object { Write-Host "  $_" }
        if ($Rebase) {
            git rebase "upstream/$Branch"
        } else {
            git merge --no-edit "upstream/$Branch"
        }
        if ($LASTEXITCODE) {
            throw 'Merge/rebase reported conflicts. Resolve them, then run device/analog-sdr/build_userspace.ps1.'
        }
    }

    if ($stashed) {
        Write-Host 'Re-applying local tracked mini-patch...'
        git stash pop
        if ($LASTEXITCODE) { throw 'git stash pop reported conflicts' }
    }

    if (-not $SkipRebuild) {
        $ndkDefault = Join-Path $env:LOCALAPPDATA 'Android\Sdk\ndk\26.1.10909125'
        if (Test-Path -LiteralPath $ndkDefault) {
            Write-Host 'Rebuilding stripped ARM64 userspace binaries & manifests...'
            & powershell -NoProfile -ExecutionPolicy Bypass -File device/analog-sdr/build_userspace.ps1 -Ndk $ndkDefault
            if ($LASTEXITCODE) { throw 'build_userspace.ps1 failed after upstream sync' }
        }

        if (-not $SkipExe -and (Test-Path -LiteralPath '.venv/Scripts/python.exe')) {
            Write-Host 'Rebuilding standalone dist/OpenN3Display.exe...'
            $env:PATH = "$PWD\.venv\Scripts;$env:PATH"
            & powershell -NoProfile -ExecutionPolicy Bypass -File build_exe.ps1
            if ($LASTEXITCODE) { throw 'build_exe.ps1 failed after upstream sync' }
        }
    }

    Write-Host 'Upstream sync & full rebuild complete.'
} finally {
    Pop-Location
}
