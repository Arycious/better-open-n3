# SPDX-License-Identifier: GPL-3.0-or-later
# Exports ONLY the minimal surgical hooks touching upstream tracked source files
# (excluding prebuilt binaries) to patches/better-open-n3-mini.patch.
param(
    [string]$BaseRef = 'upstream/main',
    [string]$OutPatch = 'patches/better-open-n3-mini.patch'
)
$ErrorActionPreference = 'Stop'
Push-Location (Join-Path $PSScriptRoot '..')
try {
    $OutFull = Join-Path $PWD $OutPatch
    New-Item -ItemType Directory -Force -Path (Split-Path -Parent $OutFull) | Out-Null
    $TrackedSources = @(
        'THIRD_PARTY_NOTICES.md',
        'device/analog-sdr/mod_n3_menu.c',
        'device/analog-sdr/n3_analog_disp.c',
        'device/analog-sdr/n3_analog_launcher.sh',
        'device/analog-sdr/n3_avc.h',
        'device/analog-sdr/n3_guard.h',
        'device/analog-sdr/n3_menu.h',
        'device/analog-sdr/n3_menu_supervisor.sh',
        'device/analog-sdr/n3_ui_draw.h',
        'device/analog-sdr/test_n3_ui.c',
        'src/openn3display/__main__.py',
        'src/openn3display/app.py',
        'src/openn3display/cli.py'
    )
    $DiffLines = & git diff $BaseRef -- @TrackedSources
    if ($LASTEXITCODE) { throw "git diff $BaseRef failed" }
    $Utf8NoBom = New-Object System.Text.UTF8Encoding($false)
    [System.IO.File]::WriteAllText($OutFull, (($DiffLines -join "`n") + "`n"), $Utf8NoBom)
    Write-Host ("Exported clean upstream mini-patch -> {0} ({1} lines)" -f $OutFull, $DiffLines.Count)
} finally {
    Pop-Location
}
