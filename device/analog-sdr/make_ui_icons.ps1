# SPDX-License-Identifier: GPL-3.0-or-later
# Draws the goggles UI's icons into n3_ui_icons.h. The shapes are our own and live in the table below:
# this script reads no file. Only needed to change an icon; building the goggles programs needs no script.
$ErrorActionPreference = 'Stop'
$Out = Join-Path $PSScriptRoot 'n3_ui_icons.h'
Add-Type -AssemblyName PresentationCore, WindowsBase
$Scale = 3   # display pixels for each unit of the layout in n3_ui_draw.h

# name, viewBox width, viewBox height, height in units, parts: path data, stroke width (0: filled), coverage
# The goggles as the pilot wears them (Ant2 at the right): two antennas on top, two patches inside. One frame for the outline and each part.
$n3Body = 'M12 14h36a7 7 0 0 1 7 7v8a7 7 0 0 1 -7 7h-9.5l-4.5 -5h-8l-4.5 5h-9.5a7 7 0 0 1 -7 -7v-8a7 7 0 0 1 7 -7z'
$n3Ant2 = 'M47 9.5L51.5 2.5'
$n3Ant3 = 'M13 9.5L8.5 2.5'
$n3Rx0 = 'M16.11 19.72L19.63 20.47A1.4 1.4 0 0 1 20.71 22.13L19.55 27.6A1.4 1.4 0 0 1 17.89 28.68L14.37 27.93A1.4 1.4 0 0 1 13.29 26.27L14.45 20.8A1.4 1.4 0 0 1 16.11 19.72z'
$n3Rx1 = 'M40.37 20.47L43.89 19.72A1.4 1.4 0 0 1 45.55 20.8L46.71 26.27A1.4 1.4 0 0 1 45.63 27.93L42.11 28.68A1.4 1.4 0 0 1 40.45 27.6L39.29 22.13A1.4 1.4 0 0 1 40.37 20.47z'
$icons = @(
    @('CHANNEL', 20, 20, 14, @(,@('M10 11v8M6.5 10.5a4.5 4.5 0 1 1 7 0M4.5 14a7.5 7.5 0 1 1 11 0', 1.8, 1.0))),
    @('FIND', 20, 20, 14, @(,@('M9 3.5a5.5 5.5 0 1 0 0 11a5.5 5.5 0 0 0 0 -11M13 13l4.5 4.5', 1.8, 1.0))),
    @('SHAPE', 20, 20, 14, @(,@('M4 5h12a2 2 0 0 1 2 2v6a2 2 0 0 1 -2 2H4a2 2 0 0 1 -2 -2V7a2 2 0 0 1 2 -2z', 1.8, 1.0))),
    @('COLOUR', 20, 20, 14, @(,@('M10 2.5c3.5 4 5.5 6.5 5.5 9.5a5.5 5.5 0 0 1 -11 0c0 -3 2 -5.5 5.5 -9.5z', 1.8, 1.0))),
    @('STATUS', 20, 20, 14, @(,@('M3 16v-2M8 16v-5M13 16V8M18 16V4', 1.8, 1.0))),
    @('CLIPS', 20, 20, 14, @(,@('M6 4l10 6l-10 6z', 1.8, 1.0))),
    @('MORE', 20, 20, 14, @(,@('M3 6h8M15 6h2M3 14h2M9 14h8M13 4v4M7 12v4', 1.8, 1.0))),
    @('LEAVE', 20, 20, 14, @(,@('M8 3H4v14h4M9 10h8M14 6.5l3.5 3.5l-3.5 3.5', 1.8, 1.0))),
    @('N3', 60, 38, 14.4, @(@($n3Body, 2.2, 1.0), @($n3Ant2, 4.2, 0.28), @($n3Ant3, 4.2, 0.28), @($n3Rx0, 0, 0.28), @($n3Rx1, 0, 0.28))),
    @('N3_ANT2', 60, 38, 14.4, @(,@($n3Ant2, 4.2, 1.0))),
    @('N3_ANT3', 60, 38, 14.4, @(,@($n3Ant3, 4.2, 1.0))),
    @('N3_RX0', 60, 38, 14.4, @(,@($n3Rx0, 0, 1.0))),
    @('N3_RX1', 60, 38, 14.4, @(,@($n3Rx1, 0, 1.0))),
    @('WAVE', 18, 10, 8, @(,@('M1 5c1.5 -5 3 -5 4 0s2.5 5 4 0s2.5 -5 4 0s2.5 5 4 0', 1.6, 1.0))),
    @('BW_SHORT', 18, 10, 8, @(,@('M4 5h10M7 2L4 5l3 3M11 2l3 3l-3 3', 1.5, 1.0))),
    @('BW_LONG', 18, 10, 8, @(,@('M1 5h16M4 2L1 5l3 3M14 2l3 3l-3 3', 1.5, 1.0))),
    @('BATTERY', 24, 12, 9, @(@('M3.5 1h14a2.5 2.5 0 0 1 2.5 2.5v5a2.5 2.5 0 0 1 -2.5 2.5h-14a2.5 2.5 0 0 1 -2.5 -2.5v-5a2.5 2.5 0 0 1 2.5 -2.5z', 1.6, 1.0),
                              @('M22.5 4.5v3', 2, 1.0))),
    @('UP', 10, 10, 6, @(,@('M5 1L9 9H1z', 0, 1.0))),
    @('DOWN', 10, 10, 6, @(,@('M1 1h8L5 9z', 0, 1.0))),
    @('SLASH', 15, 12, 12, @(,@('M1.5 1.5L13.5 10.5', 1.6, 1.0)))   # over the signal bars: no picture
)

$words = New-Object Collections.Generic.List[uint32]
$nibbles = 0
$table = New-Object Text.StringBuilder
$names = New-Object Collections.Generic.List[string]
foreach ($icon in $icons) {
    $name, $vw, $vh, $units, $parts = $icon
    $k = $units * $Scale / $vh
    $w = [int][Math]::Round($vw * $k); $h = [int][Math]::Round($units * $Scale)
    $visual = New-Object Windows.Media.DrawingVisual
    $dc = $visual.RenderOpen()
    $dc.PushTransform((New-Object Windows.Media.ScaleTransform $k, $k))
    foreach ($part in $parts) {
        $geometry = [Windows.Media.Geometry]::Parse($part[0])
        $brush = New-Object Windows.Media.SolidColorBrush ([Windows.Media.Color]::FromArgb([byte][Math]::Round(255 * $part[2]), 255, 255, 255))
        if ($part[1] -gt 0) {
            $pen = New-Object Windows.Media.Pen $brush, $part[1]
            $pen.StartLineCap = $pen.EndLineCap = [Windows.Media.PenLineCap]::Round
            $pen.LineJoin = [Windows.Media.PenLineJoin]::Round
            $dc.DrawGeometry($null, $pen, $geometry)
        } else {
            $dc.DrawGeometry($brush, $null, $geometry)
        }
    }
    $dc.Close()
    $bmp = New-Object Windows.Media.Imaging.RenderTargetBitmap $w, $h, 96, 96, ([Windows.Media.PixelFormats]::Pbgra32)
    $bmp.Render($visual)
    $data = New-Object byte[] ($w * $h * 4)
    $bmp.CopyPixels($data, $w * 4, 0)
    $at = $nibbles
    for ($i = 3; $i -lt $data.Length; $i += 4) {
        if ($nibbles % 8 -eq 0) { $words.Add(0) }
        $v = [uint32][Math]::Round($data[$i] / 17.0)
        $words[$words.Count - 1] = $words[$words.Count - 1] -bor ($v -shl (4 * ($nibbles % 8)))
        $nibbles++
    }
    # y: the top row from the icon's centre line, so callers place icons by their centre
    [void]$table.Append("    { $w, $h, $w, 0, $(-[int]($h / 2)), $at }, /* $name */`n")
    $names.Add("UI_IC_$name")
}
$text = New-Object Text.StringBuilder
[void]$text.Append(@"
/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Icons of the goggles UI, drawn as pixels by make_ui_icons.ps1 from the shapes in that script. Do not edit. */
#ifndef N3_UI_ICONS_H
#define N3_UI_ICONS_H
#include "n3_ui_font.h"

enum { $($names -join ', '), UI_ICONS };
/* x 0; y is the top row from the icon's centre line; coverage 0..15 in ui_icon_bits */
static const ui_glyph ui_icon[UI_ICONS] = {

"@)
[void]$text.Append($table.ToString())
[void]$text.Append("};`n/* 4 bits each, lowest bits first */`nstatic const uint32_t ui_icon_bits[] = {`n")
for ($i = 0; $i -lt $words.Count; $i += 10) {
    $n = [Math]::Min(10, $words.Count - $i)
    [void]$text.Append('    ' + (($words.GetRange($i, $n) | ForEach-Object { '0x{0:x},' -f $_ }) -join ' ') + "`n")
}
[void]$text.Append("};`n#endif`n")
[IO.File]::WriteAllText($Out, $text.ToString().Replace("`r`n", "`n"), (New-Object Text.UTF8Encoding $false))
Write-Host "$Out`: $($icons.Count) icons, $($words.Count * 4) bytes of pixels"
