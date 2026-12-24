<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
# Analog NTSC latency and LCD timing on Goggles N3

Bench notes, 2026-12-20. N3 e3t_zv300, firmware 01.00.0900.
See [sync holdover PR](https://github.com/nitinbngowda/OpenN3Display/pull/40) for CVBS recovery.
The experimental builds below are local. Keep Adaptive as the quality baseline.
The first LCD investigation only read device state and inspected stock binaries. Later sections change the timing:
see [Low Latency Mode integration](#low-latency-mode-integration) for what this branch ships.

## Summary for review

The trials used one Goggles N3 and an NTSC source on A1. The session
build with bilinear BOB, immediate submission and a phase-selected
59.940059 Hz LCD reported two glass-to-glass counts of 15 camera frames
(62.5 ms at 240 fps). The earlier counts were 17 frames (70.8 ms at
240 fps), with the baseline LCD frequency unconfirmed. The operator
reported the counts and the recordings were not a timestamp-matched
A/B pair. The session controller restored 60 Hz on exit.

| Follow-up | N3 bench result | Measurement boundary |
| --- | --- | --- |
| 48-line final NTSC strip | Median last sample to VIDEO0 submission fell from about 3.18 to 2.64 ms | Renderer submission |
| Immediate M7 USB call | Mean ready-to-call delay fell from 473.32 to 0.305 µs. The send held the producer for 60.43 µs on average. | USB call entry |
| USB slots sent by the stream task (2026-12-22) | Last samples of a field reached the host 0.24-0.25 ms earlier at p50. The decoded field was ready 0.12 ms earlier at p50 and 0.40 ms later at p95. Rejected. | Decoder commit |
| Last rows shared between the scaler threads, drawing on wake (2026-12-22) | Decoded field to VIDEO0 fell by 0.17 ms at p50 and 0.10 ms at p95. Adopted. | Renderer submission |
| Early publication by the I/Q thread (2026-12-22) | Last read to decoder commit fell by about 0.08 ms at p50 and p95. Adopted. | Decoder commit |
| Status line cache, normal mode (2026-12-22) | Decoded field to VIDEO0 fell by 0.54 ms at p50 and 0.80 ms at p95. Adopted. | Renderer submission |
| Low Latency Ultra (Beam), 12000 us phase target (2026-12-22) | A field ended 2.2-3.1 ms before its LCD scan, p50 per lock, against 5.7-6.3 ms with Standard in other sessions. Optional. | LCD phase, not optical |
| Beam V4 with 1 ms added phase margin | Last 40 s LCD drops/repeats fell from 13/14 to 4/4. Estimated slot activation moved from −0.439 to +1.674 ms relative to the final sample. | Controller estimates |

The 15-frame result predates the strip, M7 and Beam changes. The later
measurements describe separate pipeline stages and cannot be summed
into a glass-to-glass estimate. The prototypes were tested in local
bench builds on the earlier base. The rows marked Adopted or Optional
are in this branch. See "On the v0.6.3 base" for the check after the rebase.

## What was measured

| Experiment | Observation | Decision |
| --- | --- | --- |
| v0.6.1 plus holdover | 17-18 camera frames at 240 fps (71-75 ms), consistent with earlier phone test | No regression visible at that resolution |
| BOB with immediate submission | Slight subjective loss of detail. Recording completed without a reported crash | Candidate for optional low latency mode |
| Bilinear vs bicubic BOB | About 0.9 ms less scaling CPU time per field, only 0.12-0.14 ms less from last sample to submission (about 3.10 ms) | Prefer bilinear for this mode |
| Beam V2 and V3 | V2 had a visible cadence complaint. V3 tested cuts at rows 800 and 528. The row 800 variant combines current upper rows with older lower rows | Compare per region |
| BOB vs Beam 800, phone clip 20261220_182625.mp4 | Approximate paired estimates of 92 to 70 ms and 73 to 82 ms from partial reference visibility. Opposite directions | No repeatable gain established |
| Waiting until 1.5 or 3.5 ms before predicted VSYNC | More drops and repeats | Keep immediate submission |
| Hardware scaling | VIDEO0 returned -1001. No V2D node found | No successful 960x540 scaling test |

Only camera measurements include the entire optical path. Internal timestamps
cannot establish a glass-to-glass improvement. Local evidence directories under
`build/` include beamab, lcdpace, stripbench, videoqueue and rftiming.
Logs and proprietary binaries are excluded from this note.

### VIDEO0 and capture

BOB bilinear immediate, four NV12 slots at 1920x1080, stride 2048.
Match QPUT to QVIEW by physical slot, bracket the change between polls
and track QRET separately. In 90 s, 5373 submissions, 5252 observed,
5015 with uncertainty at most 4 ms. Median poll interval 2.08 ms.
Estimated submission to visible slot median 7.74 ms, p95 15.78 ms.
Median recycle 26.29 ms. Counters reported 116 drops and 143 repeats.
Unobserved slots cannot automatically be counted as drops. Slot visibility
does not measure panel scanout or light emission.

In a separate 67 s RX32 run, typical 16 KiB reads were spaced about 928 us
apart with about 10 us copy time. M7 lag had 250 us resolution and median
zero. All 198 apparent 5-7 ms gaps coincided with incomplete instrumentation
around the initial 64 KiB and asynchronous reads before synchronous fallback.
No confirmed overrun or sample hole. Instrument those paths before attributing
a latency spike to USB.

## LCD timing evidence

**PROVEN on this unit** from /proc/display/status and /proc/display/timing.
VOP0 runs free-run offline blending, RGB 8-bit, MIPI-DSI, BOE ek7930_re.
Active and native timing match. VOP1 is unused with active clock zero.

| Profile | Pixel clock | H active/front/back/sync | V active/front/back/sync | Hz |
| --- | ---: | --- | --- | ---: |
| VOP0 | 148500000 | 1920/190/88/2 | 1080/12/31/2 | 60 |
| VOP1 probe only | 62530000 | 1280/64/12/10 | 720/28/14/2 | 59.916215 |

**PROVEN in the device tree** under /sys/firmware/devicetree/base.
soc/lcdc@f3480000 is enabled, soc/vop_lcdc@f3480000 disabled.
dsi_host0 is enabled on VOP0, dsi_host1 disabled. Both enabled-controller
VOP nodes specify next-cfg-offset-to-vsync = 1000 (units unverified).
Follow the first clocks cell named pix_clk as a big-endian phandle.

| VOP | Gate | 8-bit divider in clk_div10 | Parent |
| --- | --- | --- | --- |
| 0 | lcdc_main_pixelclk 0xca | main_pixel_clk_div 0x1ad, shift 8 | media0_pll_clk 0x1a1 |
| 1 | lcdc_sub_pixelclk 0xcf | sub_pixel_clk_div 0x1ae, shift 16 | media0_pll_clk 0x1a1 |

Both gates and dividers carry dji,set-rate-parent. The shared parent
divides media0_pll (0x19a) by two. Its reference is clk_tcxo (38.4 MHz).
The PLL declares dji,no-change-rate, dji,skip-def-rate and a default of
2376 MHz. That default divided by 2 and 8 matches 148.5 MHz. Live divider
values remain unknown because debugfs clk_summary denied access.
The same parent is an input option for eMMC and DSU muxes. Avoid PLL changes.

### Timing generator ABI

**PROVEN by static inspection** of libduml_hal.so at 0xcaa30 and the
help strings and argument setup in test_disp. The tool was never executed.
HAL dispatch accepts five values. Kernel support remains untested.

| Value | Observed meaning | Reference at offset +4 |
| ---: | --- | --- |
| 0 | FREE_RUN | skipped |
| 1 | LOCK_VOP_VSYNC | signed VOP ID |
| 2 | LOCK_EXT_VSYNC | unsigned EXT_SENSOR (0) or EXT_DISP (1) |
| 3 | unnamed | skipped |
| 4 | unnamed | skipped |

Jump table 0x52fcf contains 4,0,2,4,4 relative to dispatch base 0xcaaf0.
Common fields include flags +8, H/V delays +12/+14 (units unknown)
and a byte +24. Flag 1 copies timing from the reference VOP.
The help range 0-3 only names modes 0-2. Shared packing cannot establish
equivalence of modes 0, 3 and 4.

In libdisp_eng.so, DisplayEngine::openDisplayEngine checks byte +0xe4
at 0x4820. On this branch w20 becomes 1. A successful output_src_set
at 0x4848 branches to 0x48f8. The call at 0x4914 requests mode 1,
reference VOP0 and flag 1. This is evidence of a stock caller requesting
VOP synchronization. It does not show an active reference tracking CVBS.
The destination and final byte +24 were not established here.

timing_set_sync at the HAL backend 0xceec0 takes a 12-byte request
consistent with bpc, output format and VIC. No phase input identified.
qsync_set, dsync_init and pushframe_dsync wrappers exist but platform
dispatch slots 0x40, 0x288 and 0x298 were unpopulated in the inspected
initializer. No software trigger for EXT_VSYNC identified. Analog receives
samples via USB and recovers field timing in software.

## Calculations and open tests

Logged rates of 59.9394 fields/s and 60.0001 VSYNC/s predict one full
phase slip every 1 / abs(delta Hz), about 16.5 s. At fixed 148.5 MHz,
refresh = clock / (H total * V total). The following are calculations only.

| Totals | Hz | Nominal time per slip vs measured source |
| --- | ---: | ---: |
| 2200 x 1125 | 60.000000 | 16.5 s |
| 2200 x 1126 | 59.946714 | 137 s |
| 2218 x 1117 | 59.939310 | about 3 h at constant rounded rates |

The last pair would mean HFP 208 and VFP 4 with other intervals fixed.
The tiny residual is sensitive to measurement error and oscillator drift.
Panel limits, MIPI link constraints and driver acceptance are unknown.
At H total 2200 the target averages 1126.1374 lines. Alternating 1126
and 1127 would require safe per-frame blanking updates, never established.
Matching average frequency can freeze a bad phase. A useful controller
also needs feedback from submission to VSYNC and a way to adjust phase.

Next, inspect timing_detail_set callers for a live update path versus a
full modeset, check for validated porch limits and measure field-to-VSYNC
phase over repeated runs. Compare drops, repeats and queue percentiles
against immediate BOB, then verify optically at 240 fps. Require explicit
approval before any active timing test. No proven NTSC genlock yet.


## Can the LCD change vertical blanking while scanning?

Read-only follow-up, 2026-12-20. Static results apply to this firmware.
No test_disp command, timing ioctl or port transition was issued.

### Dedicated front porch control

**PROVEN (static)**. test_disp advertises `set_qsync $vfp $enable`.
At 0x366c4 it passes a 32-bit VFP and an enable byte at +4. Both this
call and 0x4d5ec check the return code. In libduml_hal.so the wrapper
at 0x64710 requires dispatch slot +0x40. The platform initializer writes
+0x30/+0x38 at 0xc922c and resumes at +0x48 in the table, leaving +0x40
empty. With the observed zero-initialized table the expected result is
-1009 (0x64730), before any driver call. This is a prediction, not a
measured error. No usable QSync backend found on N3.

### Full timing request

**PROVEN (static)**. The test_disp handler at 0x30180 passes an existing
display handle and a complete timing structure. The handler itself does
not disable or enable the port around this call. Its format string at
0x16975 and stores identify vertical active/start/end/total at byte
offsets 0x18/0x1c/0x20/0x24. The native values derived from proc are
1080/1092/1094/1125. A one-line front porch increase would shift start,
end and total together. Increasing total alone changes the back porch.

timing_set2 with type 1 and timing_detail_set share slot +0xf8.
display_timing_detail_set (0xc45c0) checks the open handle, then
ioctl_disp_vop_s_timing_detail (0xccee0) copies 52 bytes into a
zeroed 0x420-byte request at +0x18 and issues one ioctl (0xc4204423).
No separate userspace wait for VSYNC or port restart in that path.
In libdisp_eng.so the two detail calls (0x42b8 and 0x4e7c) occur in
openDisplayEngine and its mirror counterpart before port enable.
setTiming and setDisplayTiming at 0x6520 and 0x6530 only update object
state. No example of per-field timing updates found in that library.

**UNRESOLVED**. The kernel may reject a running port, restart the link
or latch timing at a frame boundary. A single ioctl does not distinguish
these outcomes. /proc/display/feature advertises clip and bkg on VOP0.
The enabled DSI host reports fix_mipi_clk 0x1e0a6e00 and continuous_clk
0. Neither property proves seamless changes. Kernel symbols were denied
and no standalone LCDC module was available for inspection.

### Phase-control implications

At 2200 pixels per line and 148.5 MHz, one line takes 14.815 us.
The measured source needs about 16.85 us more per field than nominal
60 Hz. A fixed +1 line still slips. If seamless updates are established,
+1 and +2 lines could bracket the reference. A one-line correction
relative to the average per field takes about 9 s to move 8 ms at 60 Hz.
Frequency matching alone may leave a large initial wait.

Before considering a feedback loop, obtain driver evidence or separate
approval for a supervised continuity test. Compare timestamped VSYNC
intervals, readback, port status, drops and repeats against baseline.
Check optical continuity independently. Even a successful return and
changed timing readback cannot establish uninterrupted scanout.
Do not automate repeated changes without a verified recovery path.

## Live VFP test, 2026-12-20

**PROVEN on N3**. With stock UI running and VIDEO0 unused, the detailed
timing request changed the measured VSYNC rate. No Analog launch or
explicit port cycle was needed. The readback matched the requested timing
after 200 ms and again before restoration. Both requests returned zero
(32 and 153 us in userspace). The device performed its own timed restore.

| Stage | VFP | Vertical start/end/total | Fitted VSYNC | Fit samples |
| --- | ---: | --- | ---: | ---: |
| Before | 12 | 1092/1094/1125 | 60.0002 Hz | 235 |
| About four seconds | 13 | 1093/1095/1126 | 59.9481 Hz | 227 |
| Restored | 12 | 1092/1094/1125 | 60.0010 Hz | 246 |

Local artifacts: build/vfpcheck.c and build/vfpcheck.log. Poll VOP0 in
/proc/display/irq, timestamp changes with CLOCK_MONOTONIC and fit time
against VSYNC count separately, excluding 100 ms around each request.
Polling has jitter. The fitted period increased by 14.48 us versus
14.81 us predicted. No optical measurement was taken.

**Transition cost**. All 732 observed VSYNC counts were consecutive
(159868 through 160599), ERROR stayed zero. The two longest observed
intervals were 23.579 and 23.817 ms at the two changes. Only on those
steps did both CFG and BLANK fail to increment. No counter reset was
observed. Internal link restart or a visible glitch cannot be excluded.
Avoid per-field use of this request. The earlier alternating-line
proposal assumes seamless changes and is unsupported by this run.

**Restore scope**. All 13 timing words matched the original on repeated
readback. VOP0 returned to 148.5 MHz, 1080p60, VFP 12, free-run, DSI on.
The active RES label changed from 2022 active[native] to 1000 active.
The 2022 native profile remains listed unchanged. The detail request
restores the numeric timing but does not restore the profile identifier.
No separate preset switch or reboot was attempted.

## Fixed refresh with Analog running, 2026-12-20

**PROVEN for one A/B/A run**. VIDEO0, immediate bilinear BOB.
20 s at baseline, 36.2 s with HFP 208 and VFP 4, then about 20 s
restored. Active readback was 59.939309 Hz (2218 x 1117 totals).
Both requests succeeded. All 13 original words and the initial RES 1000
active label were verified after restore. IRQ ERROR stayed zero.
No submission errors. The 2022 native entry stayed unchanged.

| Stage | Fitted VSYNC Hz | Queue median / p95 ms | Sample to push median ms | Drop / repeat | Counter span s | Push phase R |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Before | 59.99994 | 7.48 / 15.39 | 3.21 | 16 / 25 | 18.02 | 0.111 |
| Fixed | 59.93875 | 12.15 / 12.90 | 3.21 | 1 / 1 | 34.04 | 0.978 |
| Restored | 59.99937 | 7.37 / 15.75 | 3.22 | 33 / 35 | 19.02 | 0.107 |

Exclude 0.5 s at each stage boundary. Difference the first and last
LCDCTR totals inside each window. Drops and repeats are driver counts.
Estimate queue time as above with 1058, 2001 and 1079 bounded samples.
Fit monotonic IRQ observation times against VSYNC counts. R is the mean
unit-vector magnitude of submission phases modulo that fitted period
(1 = identical phases). Poll timing introduces offset and jitter.
Source generation fit was about 59.9401 Hz. In the fixed window median
submission to next fitted IRQ observation was 14.16 ms. This differs
from the plane slot estimate. Neither establishes optical latency.

Four-second queue medians stayed between 12.08 and 12.20 ms at fixed
refresh, including the final partial window. The phase stayed concentrated
but landed late for the next update. Far fewer cadence errors and lower
p95 coincided with about 4.7 ms worse typical queue time. No long-term
lock established. Next test should control initial phase and repeat across
starts before selecting a default. Confirm with 240 fps footage.

Local evidence in build/fixedn3.log, fixedrender.log, fixedn3.c and
fixedanalysis.py (run from repo root). No changes to shipped code.

## Initial phase selection, 2026-12-20

**PROVEN in one run**. Same fixed timing as above. At 60 Hz, estimate
the circular phase of QPUT starts and QVIEW VSYNC timestamps over 600 ms
using 16683.333 and 16666.667 us respectively. The previous switch
shifted VSYNC by roughly 7-8 ms. Wait for three estimates 45 ms apart
inside 12.70-13.05 ms before one switch. Trigger was 12.993 ms.
No further correction during the 36.2 s fixed interval.

| Stage | Fitted Hz | Queue median / p95 ms | Drop / repeat | Counter span s |
| --- | ---: | ---: | ---: | ---: |
| Before, phase 0 | 59.99993 | 8.31 / 15.94 | 34 / 36 | 25.03 |
| Selected, phase 0 | 59.93943 | 3.05 / 4.80 | 3 / 3 | 28.03 |
| Selected, phase 4 | 59.94034 | 3.98 / 4.94 | 0 / 0 | 4.01 |
| Restored, phase 4 | 59.99963 | 8.27 / 15.49 | 16 / 17 | 18.02 |

Same exclusions as above. The renderer crossed its 90 s benchmark
boundary 30.28 s into the fixed interval. Split there because LCD sample
logging ended. The previous 12.15 ms run is a separate trial.
During selected phase 0, 1705 bounded samples gave median lower/upper
estimates 1.93/4.47 ms. All 1751 matched samples gave median 3.14 ms.
Four-second medians were 2.72, 2.80, 2.88, 2.89, 3.53, 3.88, 3.59 and
3.96 ms (last partial). The 2-3 ms target was not sustained. Push phase
R was 0.984. Sample-to-push median was 3.20 ms. No submission or IRQ
errors. This measures slot changes, not photons. Repeat across starts
and longer runs before assuming stable phase or a glass-to-glass gain.

Both timing requests succeeded. Verified all 13 original words, 60 Hz,
HFP 190, VFP 12 and initial active RES 1000. Local build artifacts:
phaseinit.c, phaseinit.log, phaserender.log and phaseanalysis.py.

## Five-minute phase drift test, 2026-12-20

**PROVEN for this run**. Trigger 13.010 ms, one switch, 300.200 s
at 2218 x 1117, no phase corrections. Immediate BOB with bilinear vertical
scaling throughout. The phase 4 transition at benchmark second 90 keeps
vlinear=1 and sends no new deinterlace command. Detailed LCD sample
lines stop there. QPUT, QVIEW, LCDCTR and IRQ monitoring continue.
Do not extrapolate the early sample-to-push measurements across five minutes.

| Stage | Fitted Hz | Queue median / p95 ms | Drop / repeat | Counter span s |
| --- | ---: | ---: | ---: | ---: |
| Before | 59.99999 | 8.06 / 15.86 | 33 / 34 | 31.04 |
| Selected | 59.93929 | 4.07 / 5.71 | 23 / 23 | 298.30 |
| Restored | 60.00016 | 9.18 / 15.69 | 15 / 17 | 18.02 |

| Minute | Queue median / p95 ms | Median push to fitted VSYNC ms | Drop / repeat |
| ---: | ---: | ---: | ---: |
| 1 | 2.34 / 3.05 | 4.32 | 9 / 9 |
| 2 | 2.73 / 4.73 | 5.06 | 7 / 7 |
| 3 | 4.30 / 5.09 | 5.83 | 1 / 1 |
| 4 | 4.42 / 5.68 | 6.61 | 3 / 3 |
| 5 | 4.65 / 6.32 | 7.36 | 3 / 3 |

Exclude 0.5 s on each side of the stage boundaries. Difference the
nearest available driver totals at minute boundaries. During fixed
refresh, 17930 submissions, 17905 matched, 17258 bounded to 4 ms.
Only two bounded midpoints exceeded 10 ms. Median with all matches
was 4.09 ms. No submission or IRQ errors. These are internal timings.

Fit 30 ten-second medians against time. Push to next fitted IRQ drifted
+0.762 ms/min (12.7 ppm), from 4.02 to 7.70 ms. Queue midpoint drift
was +0.632 ms/min with a less linear trajectory (2.31 to 5.24 ms).
Early source estimate 59.94005 Hz vs 59.93929 Hz measured refresh
predicts about +0.76 ms/min, consistent with the observed phase drift.
Phase selection alone did not hold 2-3 ms. The first two minutes had
16 of 23 drops. Check the latency/cadence tradeoff before tightening
the target. Next compare a closer static timing against this run before
considering periodic switches and their transition cost.

Verified the original 13 timing words and 60 Hz, HFP 190, VFP 12,
active RES 1000. Local build artifacts longphase.c, longphase.log,
longrender.log and longanalysis.py. No optical latency claim.

### Bench conclusion and remaining headroom

The five-minute run was a successful proof of concept for lower queue
latency and smoother cadence. Relative to the initial 60 Hz window,
median queue time fell from 8.06 to 4.07 ms and p95 from 15.86 to
5.71 ms. Further tuning is optional for this milestone.

**No automatic LCD phase recovery yet.** The temporary longphase.c
helper calls predict() only before the switch. It then holds the timing
for 300 seconds and restores the baseline on a timer. Drops and repeats
do not indicate that the LCD phase was corrected. CVBS sync recovery
operates separately. The five-minute result does not establish a bound
on queue latency in longer sessions.

Possible refinement: reduce the residual frequency mismatch first.
If long runs still require rephasing, evaluate a sustained phase-error
threshold with hysteresis and a cooldown. Measure transition glitches
and extra drops before enabling any automatic adjustment. No threshold
or live recovery procedure has been validated.

## Refined NTSC timing and automatic phase recovery, 2026-12-21

**PROVEN on one N3 bench run**. The existing BOB bilinear immediate
renderer was unchanged. The temporary controller in build/relock.c uses
2145 x 1155 totals (HFP 135, VFP 42). At 148.5 MHz this gives exactly
60000/1001 Hz by calculation. The fitted IRQ rate was 59.940071 Hz.
The helper reads the renderer log for phase and queue estimates. It is
a bench prototype, not a shipped or persistent setting.

A deliberately late start (trigger 3.286 ms) tested recovery without
waiting for natural drift. Once per second the controller examines 600 ms
of recent submissions and VSYNC events, requiring at least 20 of each,
circular concentration >=0.86 and 18 bounded slot observations. Six
consecutive valid window medians outside 1.2-6 ms and at least 9 s in
mode trigger recovery. It restores 60 Hz to sweep phase, then requests
the refined timing after three estimates within 0.23 ms of 13.2 ms.
The observed trigger was 13.377 ms. Re-arm requires a 2-5 ms median,
with 60 s cooldown and at most two corrections in this harness.
Only the upper threshold and one correction were exercised.

| Stage | Median / p95 queue ms | Drops / repeats | Counter span s |
| --- | ---: | ---: | ---: |
| Initial 60 Hz | 6.38 / 15.70 | 13 / 14 | 20.02 |
| Deliberately late | 10.25 / 11.54 | 0 / 0 | 7.01 |
| Recovery including edges | See below | 16 / 13 | 6.01 |
| Refined after correction | 3.10 / 4.88 | 24 / 24 | 298.31 |
| Restored 60 Hz | 8.30 / 15.82 | 14 / 15 | 16.02 |

The controller detected the late phase after 9.26 s. The 60 Hz sweep
lasted 4.86 s. Its interior queue median was 14.30 ms. Counters bracketing
both switches include adjacent time due to one-second sampling. IRQ
poll intervals reached 22.72 and 27.90 ms at the recovery edges.
Recovery can visibly disrupt cadence. Prefer initial selection and rare
corrections. Do not enable periodic switching by default.

| Minute after recovery | Queue median / p95 ms | Drops / repeats |
| --- | ---: | ---: |
| 1 | 2.75 / 4.74 | 5 / 5 |
| 2 | 2.82 / 4.82 | 7 / 7 |
| 3 | 3.10 / 4.88 | 4 / 4 |
| 4 | 3.83 / 4.93 | 5 / 5 |
| 5 | 4.00 / 5.00 | 3 / 3 |

300.49 s in refined mode after correction. Same fitting, trimming and
slot matching as the prior five-minute run. Of 17946 submissions, 17919
matched and 17367 had uncertainty <=4 ms. Fitted push-to-IRQ drift fell
from +0.762 to +0.083 ms/min (89% reduction across separate runs).
Queue midpoint drift fell from +0.632 to +0.345 ms/min. The queue did
not stay at 2-3 ms. No second intervention, submission or IRQ errors.
The previous steady run had 23 drops and 23 repeats, so no improvement
in those counts was demonstrated. No optical measurement was made.

Verified all 13 original timing words, HFP 190, VFP 12, RES 1000 active
and 60 Hz. Local build evidence: relock.c, relock.log, relockrender.log
and relockanalysis.py. Before integration, validate repeated starts,
natural drift, low-side recovery and the visible cost of the sweep.

### User-reported camera counts, 2026-12-21

The operator reported 17, 17 and 17 camera frames. At the previous
240 fps capture rate this would be 70.8 ms each, within the earlier
17-18 frame range. Capture rate and active LCD timing during these
three trials remain unconfirmed. The controller restored 60 Hz at
the end of the run. Do not attribute these counts to the refined mode
or infer an optical improvement without matching the capture interval.

## Session controller and camera measurements, 2026-12-21

The PC-launched experimental renderer (build/sessionll) runs BOB bilinear
with initial phase selection and automatic recovery for the session.
A short exit test logged LL restored=1 and read back 60 Hz. The native
menu still uses a separate build.

The operator reported 15 and 15 camera frames. At the requested 240 fps
this is 62.50 ms each, compared with the earlier 17/17/17 counts
(70.83 ms), a difference of 8.33 ms or 11.8%. The same renderer process
was observed at 59.940059 Hz before and after the report. Its log showed
one activation and no intervening recalibration. The earlier baseline
was likely at 60 Hz but was not timestamp-matched. Counts were supplied
by the operator. No independent footage review or paired A/B measurement
was performed. These trials do not establish a typical or guaranteed gain.

### NTSC strip scheduling on the N3 (2026-12-21)

Bench only. Same BOB bilinear renderer, immediate submit, automatic LCD phase and A1 source. The daemon changes the row boundary used by both strip scheduling and late-field concealment. Four strips still cover rows [0,240). Two timed runs switched every 1,280 completed fields. Values below are medians of the renderer's two-second window p50 and p95 values from the interior of each stage, in ms from last required samples arriving to VIDEO0 submission. LCD counters are deltas over ~18 s per stage and include startup or phase changes when present.

| Run | Rows | p50 | p95 | LCD drop / repeat |
| --- | --- | ---: | ---: | ---: |
| 1 | 60/60/60/60 | 3.175 | 3.785 | 8 / 16 |
| 1 | 72/72/72/24 | 3.853 | 4.531 | 0 / 0 |
| 1 | 60/60/60/60 | 3.179 | 3.756 | 1 / 1 |
| 1 | 72/72/72/24 | 4.053 | 4.524 | 0 / 0 |
| 2 | 60/60/60/60 | 3.196 | 3.630 | 24 / 31 |
| 2 | 64/64/64/48 | 2.665 | 3.012 | 0 / 0 |
| 2 | 66/66/66/42 | 2.645 | 3.078 | 2 / 7 |
| 2 | 60/60/60/60 | 3.179 | 3.587 | 6 / 6 |

Prefer 64/64/64/48 for the next experiment. The 20 us p50 difference with 66 is too small to resolve reliably. Mean decoder cost increased from ~7.35 to 7.53 ms vs 7.64 for 66. With 72, q_us grew from ~470 to ~1000 us and renderer work from ~5.35 to ~6.24 ms. LCD counters alone cannot establish causality. Earlier submission may simply increase LCD wait at fixed phase. No new camera measurement.

Host replay of reg1617/pr-bbdump.bin yielded 47 fields, first lock at 46 ms and recovery within 17 ms after zeroing or randomizing the middle third for the baseline, 72 and 64 variants. reg1617/bbdump.bin yielded no fields on baseline or 72 and provides no validation.

USB unchanged. See ANALOG_RESEARCH.md section 36 W5/W6. Host reads are 16 KiB with next epoch prequeued. The AP sends available 8 KiB slots together and delays one RTOS tick when empty. The residual wake delay needs producer timestamps before attributing any gain to a different USB strategy. No RF hook changes.

Fixed 64/64/64/48 NTSC BOB follow-up (build/strip64). Across interior windows the median p50/p95 was 2.637/2.986 ms. Estimated LCD wait ~2.74 ms. LCD counters advanced 5/5 over the final 38 s and 22/38 across 50 s including initial acquisition. The launcher exited normally and the LCD returned to 60 Hz. The fixed bench version remains installed under /data for PC launch. Pre-test backup in build/grid-before-3wwd4x9l.
### M7 USB queue, 2026-12-21 (A1, NTSC BOB 64/64/64/48)

A 64 s PC-launched test used the same decoder and renderer. Arm GCC 14.2 reproduced the original AP image byte for byte. To fit the 24 KiB limit, the temporary AP build omitted the unused raw IQ streaming command. No change to scheduling. The producer recorded DWT cycles just before publishing each ready slot (including deferred CP completion). Each successful payload batch shared one timestamp immediately before usb_send_all. Unsigned differences at nominal 624 cycles/us, 25 us bins. Counts exclude short headers. The measurement ends before driver and wire time and excludes slot fill time.

| Previous empty-ring delay | Slots | Batches | Mean us | p50 us | p95 us |
| --- | ---: | ---: | ---: | ---: | ---: |
| No | 1373 | 1315 | 292.94 | 275–300 | 500–525 |
| Yes | 68977 | 36368 | 476.91 | 475–500 | 900–925 |
| Combined | 70350 | 37683 | 473.32 | 450–475 | 900–925 |

Two cumulative snapshots during streaming (build/m7q/early.bin and late.bin). The second covers only the first part of the session. Delta 17280 slots, mean 473.92 us. Means truncate individual samples to whole us. Overall p99 925–950 us, max 1009.9 us, 28 slots >= 1 ms. A batch following a sleep can include slots published at different times. This association does not establish the gain of event-driven wakeup. Host completion batching and LCD phase may absorb any saving. No optical claim. Restored the AP image and manifest, verified package hashes, radio revert, menu and 60 Hz.
### USB dispatch on slot publication (2026-12-21)

No verified FreeRTOS notification API was available in the N3 hook. This bench variant calls the USB send routine synchronously on publication with a single writer, removing the separate TX task for this test. An asynchronous wakeup remains untested. Same temporary raw-IQ command omission, A1, 64 s, BOB 64/64/64/48, LCD guard and decoder. Local artifacts in build/m7event and prior build/m7q. Original AP and checksums restored, RF revert, menu and 60 Hz verified.

| Metric | Tick worker | Direct callback |
| --- | ---: | ---: |
| Full slots at second snapshot | 70350 | 83150 |
| Mean ready to USB call (us) | 473.32 | 0.305 |
| Max ready to USB call (us) | 1009.89 | 16.71 |
| Decoder q_us, median of window averages after first five reports | 472.5 | 240.5 |
| Median window p50 / p95 arrival to VIDEO0 (us) | 2652.5 / 3080 | 2626.5 / 3087.5 |
| Estimated LCD queue median (us) | 2771 | 2804.5 |
| LCD drop / repeat over ~62 s | 26 / 36 | 7 / 13 |
| LCD drop / repeat final ~50 s | 6 / 17 | 2 / 10 |
| Cumulative holes first to last report | 0 to 2 | 8 to 8 |

In the callback snapshot row 0 sums raw cycles, row 1 sums truncated us inside usb_send_all (mean 60.43 us, max 116.11 us). All ready-to-call delays below 25 us. Block counts reflect different snapshot times. The callback holds the producer during each send and prevents batching. Check startup holes with repeated cold starts before adoption. q_us measures excess samples when decoding starts and cannot be added to the M7 saving. One session per variant, no optical measurement or causal claim about LCD counters.

### USB slots sent by the stream task (2026-12-22)

**Rejected.** The data reaches the host earlier, but the host spends
more time decoding it, and the slowest fields finish later.

No wake primitive could be verified in the N3 AP image, so there is
still no event-driven wakeup. In this bench image the stream task sends
a finished slot itself while the CP has a job, the TX task is idle and
two USB requests are free. The TX task keeps checking the ring on every
1 ms tick and sends whatever is left. Cold epochs and 20 MHz stay on the
original path, and four faults turn the assist off. It is a compile-time
option, off by default. The default build is byte-identical to the
shipped AP image. The option leaves 5 of the 24576 bytes free and omits
the boot log texts and the unused USB throughput command.

One N3, A1 NTSC at -20 dB, 10 MHz QUAD4R I/Q, the same instrumented
daemon and renderer in all sessions. Order: stock, assist, assist,
stock. The first 300 fields of each session were left out. Lateness is
measured against a straight line through the field clock, refitted every
300 fields and set at the 2nd percentile of arrivals. Arrival is the host
read that carries the last samples of a field. Ready is the decoder
commit against the same line.

| Metric | Stock 1 | Assist 1 | Assist 2 | Stock 2 |
| --- | ---: | ---: | ---: | ---: |
| Fields | 3600 | 3600 | 3600 | 1200 |
| Arrival p50 / p95 / p99 (us) | 421 / 809 / 977 | 174 / 724 / 1007 | 174 / 716 / 1020 | 415 / 803 / 962 |
| Arrival to ready p50 / p95 (us) | 2255 / 2526 | 2397 / 3150 | 2385 / 3133 | 2266 / 2586 |
| Ready p50 / p95 / p99 (us) | 2676 / 3202 / 3447 | 2562 / 3606 / 3931 | 2555 / 3608 / 3960 | 2677 / 3205 / 3407 |
| Decoder time per field, median of reports (us) | 9170 | 10616 | 10557 | 9207 |
| Most common size of that last read (KiB) | 16 | 8 | 8 | 16 |
| Holes at the last report | 3 | 0 | 0 | 3 |

- The gain at arrival just missed the limit set before the test, 0.25 ms
  at p50 in both pairs.
- Decoder time rose by about 1.4 ms per field. Each sent slot ends one
  host read, so reads per field rose from 52 to 82 and the I/Q thread woke
  more often. Waking it 45 more times per field, with the stock image,
  cost 0.94 ms in the [bench below](#iq-thread-wakeups-and-early-publication-2026-12-22).
  About 0.5 ms is still unexplained.
- The assist sent about 3600 slots per second with no faults. The longest
  USB call took 77848 cycles, about 125 us at the nominal 624 MHz.
- The assist lost no slots in about 128 s and stock lost some in both
  sessions. Four sessions are too few to compare loss rates.
- The second stock session ended after 25 s, when the test script stopped
  on a ring overrun of the stock image.
- The floor is fitted per session, so the ready times assume the same
  minimum arrival delay in both images. No optical measurement was made.

The original AP image was restored after each block, with both copies
checked by hash. Reopen this only with a daemon that does not wake the I/Q
thread for every read.

### IQ thread wakeups and early publication (2026-12-22)

**Adopted: publish the sample the decoder waits for first.** The I/Q
thread demodulated up to 32 KiB before the decoder saw any of it. When the
decoder waits for a sample inside that chunk, the thread now ends the chunk
at the filter tile that holds the sample, publishes it, and goes on with
the rest at once (`iq_cut_at_need` in s2_sdr_daemon_n3.c). It never holds
samples back.

One daemon alternated three variants in 10 s blocks over five sessions,
with the stock AP image, Low Latency and NTSC A1: 5400 fields each. The
95 % intervals come from resampling blocks within a session.

| Metric, us | Before | 45 extra wakes per field | Early publication | Change, early publication |
| --- | ---: | ---: | ---: | ---: |
| Decoder time per field, mean | 9045 | 9989 | 9136 | +91 (68 to 115) |
| Last read to commit, p50 | 2223 | 2460 | 2146 | -77 (-86 to -67) |
| Last read to commit, p95 | 2488 | 3006 | 2412 | -76 (-89 to -54) |
| Ready against the field clock, p50 | 2650 | 2892 | 2552 | -98 (-108 to -88) |
| Ready against the field clock, p95 | 3174 | 3404 | 3013 | -161 (-180 to -142) |

Count on about 0.08 ms: the ready times rest on a fitted field clock, and
the fitted USB arrival also moved by 40 us, which this change should not
cause. The order of the variants was fixed. There were no late fields, no
RT or I/Q drops and no freezes. tests/test_iq_need_cut.py runs the ring and
wait code on host threads for NTSC and PAL strip ends and checks that no
wait times out, that no sample stays unpublished and that the bytes do not
change. Live PAL was not tested.

### Beam V4 bench (2026-12-21)

**Deferred then, later shipped as [Ultra](#ultra).** It writes to a surface
after VIDEO0 submission, which can cause tearing or expose stale rows, so
Standard submits complete surfaces.

NTSC A1, 64/64/64/48 BOB bilinear and synchronous M7 USB callback. Compared with prior build/m7event. Submit after line 560 with previous lower image prefilled, race the third strip into the same submitted surface and finish the bottom on commit. Experimental post-submit writes can tear or leave stale rows. No proof of panel scan position. A no-signal launch was excluded. First signal run (build/beam4) stayed at 60 Hz. For build/beam4b phase acquisition uses the circular VSYNC and push phases independently of the available queue matches, two hits within 310 us, then at least eight clean matches for queue monitoring. Confirmed 59.940059 Hz and return to 60 Hz.

| Variant | Drop / repeat ~62 s | Last 50 s | Last 40 s |
| --- | ---: | ---: | ---: |
| BOB immediate, locked | 7 / 13 | 2 / 10 | 0 / 0 |
| Beam V4, unlocked | 50 / 66 | 37 / 40 | n/a |
| Beam V4, locked | 29 / 39 | 18 / 29 | 13 / 14 |

Last 45 s, join QPUT to physical slot changes in QVIEW, polling brackets <=4 ms, latest matching push within 15 ms. Median midpoint relative to arrival of final required samples was +5.294 ms for BOB (2648 matches) and -0.439 ms for V4 (2100 matches). Median bracket endpoints +4.360 to +6.211 and -1.968 to +1.130 ms respectively. Sampling and selection bias are possible. Negative values reflect early submission. No optical measurement. Median estimated VIDEO0 wait 2.801 vs 2.014 ms. Last 50 s V4 had 3004 matched early updates with both later writes completed. Of these, 2901 had a recent VSYNC estimate, median push -2.457 ms and finish +2.461 ms relative to final samples. Final 40 s still showed extra drops. Try increasing phase margin by ~1 ms before adoption and validate top, center and bottom optically. Restored original M7 and pre-test 48-line package with hashes, UI and RF checked.

### Beam V4 phase target +1 ms (build/beam4c, 2026-12-21)

Changed only seekphase(13200) to seekphase(14200) vs beam4b. A1 NTSC, BOB bilinear 64/64/64/48, immediate M7 callback, 560-line cut, 64 s launcher. Both locked at 59.940059 Hz. Target is a pre-switch phase, so a 1 ms change does not impose an identical queue change.

| Metric | beam4b | beam4c |
| --- | ---: | ---: |
| Phase at switch (ms) | 13.424 | 14.332 |
| Median locked phase (ms) | 4.316 | 5.673 |
| Median estimated VIDEO0 wait (ms) | 2.014 | 4.272 |
| Median slot change vs final sample, last 45 s (ms) | -0.439 | +1.674 |
| Matched observations | 2100 | 2483 |
| LCD drops / repeats, ~62 s | 29 / 39 | 20 / 30 |
| Final ~50 s | 18 / 29 | 9 / 20 |
| Final ~40 s | 13 / 14 | 4 / 4 |

Same slot matching as above. Median bracket endpoints +0.694 and +2.729 ms for beam4c. Final 40 s losses near 30, 56, 57 and 62 s. Among 2989 final-50 s early writes with VSYNC estimates, median submit -2.457 ms, completion +2.289 ms relative to last sample. One estimated bottom deadline miss by 2.81 ms, no optical verification. A single run per target cannot isolate scheduling jitter. Restored pre-test package, checked hashes, native RF, menu and 60 Hz.

## Remaining low-latency work on dev

1. **Measure a matched optical baseline.** On the current dev build,
   compare Quality, bilinear BOB with immediate submission at 60 Hz,
   and the same BOB path with phase selection at 59.940059 Hz. Add the
   48-line final strip as a separate change. Film the same timer and
   eyepiece at 240 fps with the camera and transmitter fixed. Record
   session timing, field cadence, drops and repeats alongside repeated
   starts. Exercise natural drift, both recovery thresholds, signal
   loss, exit and the return to 60 Hz. The five-minute bench test
   exercised one forced late-phase recovery.
2. **Measure the last strip to VIDEO0 handoff.** The renderer stages
   rows into a free surface while waiting for commit. Time the copy of
   remaining rows, HUD composition, surface availability and the push
   separately. Try moving eligible work earlier while holding the
   surface until it is complete and preserving commit metadata. The
   earlier late-latch estimate in the
   [Analog audit](audit/2026-12-20-analog-audit.md#44-l4-present-earlier)
   was modelled and also changed when HUD metadata became visible.
   The maintainer's live VIDEO0 measurements supported a latest-wins
   policy, so a cap on in-flight surfaces has low priority.
3. **Close the USB and decoder timing gaps.** Timestamp the initial
   64 KiB, async URB completions and synchronous fallback, then track
   the same data through the IF LPF worker and into the decoder on the
   current dev build. The earlier trace could not attribute the
   apparent startup gaps to USB. Compare startup holes and steady-state
   p95 with repeated A/B runs before adopting the synchronous M7
   callback. It removes a polling delay but holds the producer during
   each send. An asynchronous wake remains untested. Sending from the
   stream task was tested on 2026-12-22 and rejected, see
   [the results](#usb-slots-sent-by-the-stream-task-2026-12-22).

### Last strip and USB timing on dev c265e63, 2026-12-21

Two temporary 45 s sessions on NTSC A1, QUAD4R, BOB, four strips
64/64/64/48, immediate complete surfaces at stock 60 Hz with dev M7.
First run used vertical bilinear only (horizontal cubic). Second run
used bilinear on both axes. Both restored the previous package and O4.

Join daemon and display by baseband timestamp, discard the first 180
renderer records, require 240 rows, a closing strip starting at 192 and
ordered timestamps. The second run yielded 2442 matches. Times in µs.

| Step | Median | p95 |
| --- | ---: | ---: |
| USB delivery to IF worker start | 28 | 128 |
| IF worker start to baseband publication | 215 | 228 |
| Baseband to decoder start | 20 | 148 |
| Closing decoder step | 1936 | 2157 |
| Decoder end to commit marker | 58 | 109 |
| Commit marker to renderer observation | 118 | 150 |
| Metadata, HUD preparation and overlay setup | 56 | 67 |
| Finish scaling including pixel composition | 1283 | 2091 |
| VIDEO0 call duration | 36 | 43 |
| Baseband to push entry | 3501 | 4365 |
| USB delivery to push entry | 3740 | 4604 |

USB delivery is the host callback for the last input contributing to
the worker chunk. It excludes producer delay and wire time. The trace
covered initial reads, asynchronous completions and synchronous fallback
(15, 37 and 2602 field endings respectively before filtering). The first
run had 3563/4431 µs baseband to push and 1371/2191 µs finish time.
All second-run perf reports had zero rtdrop, late, holes and iqdrop.
Renderer median 59.9 fps, H-sync 100%. Per-field logging adds overhead.
Prior firmware timings used a different pipeline. Profile closing decode
and final scaling workers before changing USB scheduling. No optical test.

### Early scaling within the last 48 lines

A 45 s bench on the same dev base used NTSC A1 at -20 dB, bilinear BOB,
64/64/64/48 rows, immediate complete VIDEO0 surfaces and stock 60 Hz.
The final strip retained its sample deadline, sync and chroma setup.
The decoder rendered its first 24 rows and published them to SHM when
all were valid, then rendered the rest. Chroma smoothing bypassed the
split. The renderer reused the earlier rows after commit. The previous
renderer and M7 were used unchanged.

| Stage (µs) | Prior median / p95 | Early scale median / p95 |
| --- | ---: | ---: |
| Closing decoder step | 1936 / 2157 | 2338 / 2610 |
| Scale and composition after commit | 1283 / 2091 | 1192 / 1388 |
| Baseband to VIDEO0 | 3501 / 4365 | 3763 / 4366 |
| Host USB delivery to VIDEO0 | 3740 / 4604 | 3998 / 4589 |

The comparison joined 2442 and 2459 fields after warm-up. The renderer
staged about 962 output rows instead of 860. The median early publication
was 926 µs before commit. The split reduced the scaling tail but made
the decoder step longer. End-to-end submission median worsened by
258 µs and p95 was effectively unchanged. The run reported 59.9 median
renderer fps and zero RT drops, IQ drops, holes and late fields.
Keep the single dispatch for now. The experimental package was removed
and the validated HSync package restored with matching hashes.

### Profiling the single-pass 48-line decoder

NTSC A1 at -20 dB on the dev bench base. BOB bilinear, unchanged
64/64/64/48 strip schedule, immediate complete VIDEO0 surfaces at 60 Hz.
Alternated worker settings every 480 fields within a 69 s run. Only the
closing strip changed worker counts. Each row reports median / p95 in µs,
after discarding 3.5 s at startup.

| Closing strip workers | Fields | Decode | Baseband to VIDEO0 | Host USB to VIDEO0 |
| --- | ---: | ---: | ---: | ---: |
| Original dispatch | 1974 | 1948 / 2166 | 3484 / 4301 | 3723 / 4539 |
| One helper for row rendering | 949 | 2181 / 2463 | 3790 / 4498 | 4013 / 4743 |
| One helper for sync measurement and line loading | 960 | 2002 / 2247 | 3506 / 4299 | 3740 / 4539 |

With original dispatch the medians were 217 µs for sync measurement,
16 µs for grid fitting, 281 µs for line loading, and 1410 µs for chroma
preparation and row rendering together. Chroma preparation alone was
33 µs. Reducing helpers in the measurement/loading stages saved 48 µs
in median measurement but added 109 µs in loading. Keep original
dispatch. Row rendering is the largest remaining target. The run
reported 59.9 median renderer fps, zero RT drops, IQ drops and late
fields, and one additional transport hole after the first report.
The initial attempt lost ADB during radio bring-up. The clean retry
restored the validated HSync package and verified its checksums.

### FP16 YUV block width

Alternated 64- and 128-pixel blocks every 480 fields in the closing
strip only. Original workers, NTSC A1 at -20 dB, one-pass 48-line final
strip, bilinear BOB, 60 Hz and immediate complete VIDEO0 surfaces.
The wider block reduces repeated work at internal boundaries. A
separate 20-field comparison inside the run rendered each candidate
line both ways. All 960 YUV rows and their brightness histogram
updates matched exactly. These samples cover this live signal.

| Block | Fields | Row render and chroma prep median / p95 (µs) | Closing decode median / p95 (µs) | USB to VIDEO0 median / p95 (µs) |
| --- | ---: | ---: | ---: | ---: |
| 64 pixels | 1966 | 1403 / 1619 | 1954 / 2188 | 3726 / 4575 |
| 128 pixels | 1911 | 1397 / 1614 | 1933 / 2181 | 3703 / 4542 |

Median USB-to-VIDEO0 improved by 23 µs and p95 by 33 µs in this run.
The 6 µs median change inside row rendering is too small to justify
adopting the wider block. Both variants ran at about 59.9 fps and all
reports showed zero RT drops, IQ drops, transport holes and late fields.
The original HSync package was restored and verified. Bench source
and logs are under build/yuv128.

### Final scaler worker balance

A 69 s NTSC A1 run alternated row splits every 480 three-worker
dispatches, repeating the original split between cycles. BOB bilinear,
64/64/64/48 strips, stock 60 Hz and immediate complete VIDEO0 surfaces.
Profiles use wall time, so worker execution includes scheduler
preemption. The first 180 rendered fields were excluded.

| Main / helper 1 / helper 2 | Matched fields | Final scale median / p95 (µs) | USB to VIDEO0 median / p95 (µs) |
| --- | ---: | ---: | ---: |
| 42 / 29 / 29 | 1951 | 1254 / 1989 | 3703 / 4556 |
| 52 / 24 / 24 | 960 | 1175 / 1753 | 3621 / 4386 |
| 34 / 33 / 33 | 960 | 1328 / 1993 | 3764 / 4534 |

For 42/29/29 the typical split was 92/64/64 rows. Median worker
durations were 561/1070/918 µs. The helpers started a median of
31/26 µs after enqueue, with p95 of 291/267 µs. One of the two
helpers finished last in every matched baseline frame. Main thread
wait after its own rows fell from 662/1342 µs to 442/1017 µs
(median/p95) at 52/24/24. Helper 2 still finished last in 585 out of
960 fields. The candidate reduced USB-to-VIDEO0 median by 82 µs
and p95 by 170 µs. This was a single session and ends at submission.

Signal was about -20 dB, renderer 59.9 fps and H-sync 100%. The last
daemon report had zero RT drops, IQ drops, late fields and transport
holes. Restored and verified the validated HSync package after the
test. Bench renderer and traces are in build/scalework.

Shared rows replaced 52/24/24 as the low-latency split on 2026-12-22,
see the next section. Keep the 64-pixel YUV blocks and the single-pass
48-line final strip. The next optical comparison should hold these
settings fixed and vary only the LCD timing and phase. Pair 60 Hz
with phase-selected 59.940059 Hz on the current dev build, recording
drops, repeats and recovery events. Separately, measure the interval
from VIDEO0 slot activation to light emission at top, center and
bottom. Slot activation and buffer recycling alone cannot locate
panel scanout.

### Last rows shared between the scaler threads (2026-12-22)

**Adopted for Low Latency.** The fixed 52/24/24 split above made the
renderer wait for a helper that the decoder's threads had preempted. The
three threads now take the last rows from one counter: the renderer from
the top, four rows at a time, and the helpers from the bottom, a third of
the rest at a time. The last 32 rows are left to the renderer. A helper
that has not woken by the end is not waited for. The renderer also draws
a new field as soon as it wakes, without another turn of its loop. This
second change applies to every mode. The normal split stayed 42/29/29 in this
test; the shared rows now run in every mode too (see Low Latency Mode integration).

NTSC A1 on one N3, Low Latency, 2 s blocks alternating in two sessions
(3185 fields before, 3068 after).

| Decoded field to VIDEO0, us | p50 | p95 | p99 |
| --- | ---: | ---: | ---: |
| Before, session 1 / 2 | 2756 / 2801 | 3287 / 3338 | 3611 / 3620 |
| After, session 1 / 2 | 2608 / 2613 | 3201 / 3243 | 3411 / 3421 |
| Pooled change | -169 | -97 | -212 |

The 95 % interval of the p50 change, by block bootstrap, is -204 to -135
us. Drawing on wake alone gave -92 us and the shared rows another -77 us.
The shared rows on their own made p90 85 us worse than drawing on wake
alone; both together are still 88 us better than before at p90. Polling for the commit instead of
sleeping gained only 20 us more and cost 0.7 ms of FIFO CPU time per
field, so it was dropped. The output is byte-identical to one thread's,
on the host for 240, 288, 480 and 576 lines (tests/test_tail_workers.py)
and in 54 fields on the N3. Live PAL was not tested.

### FP16 YUV stage profile

Sampled 3924 in-color FP16 YUV rows in the last 48-line strip during
one 45 s NTSC A1 run. The hardware counter measured wall time within
five pixel stages. Percentages are fractions of the sum of those
stages, not fractions of the entire decoder or optical latency.

| Stage | Share |
| --- | ---: |
| Convert input to FP16 | 3.6% |
| Adaptive comb | 37.9% |
| Band-pass, carrier demodulation and luma | 19.6% |
| Chroma low-pass and edge attenuation | 17.5% |
| Pack video-range YUV | 21.3% |

With BOB bilinear, scale split 52/24/24 and immediate complete surfaces,
the unprofiled frames within the same run measured 3.648/4.476 ms from
host USB delivery to VIDEO0 (median/p95). Sampled frames measured
3.657/4.480 ms. Renderer was at 59.9 fps and 100% H-sync, with no RT
drops, IQ drops, holes or late fields in the daemon reports. The strongest
candidate is the adaptive comb. Inspect generated ARM code and measure
an alternative against the scalar result before changing its blend rules.
The previous HSync package was restored and verified. Local traces
and sources are in build/yuvdetail.

### Explicit NEON adaptive comb

Clang already generated FP16 vector instructions for the original
comb. A bench variant expressed the two neighbor errors, masks and
blend with explicit NEON intrinsics, leaving the scalar tail and
64-pixel blocks in place. The candidate was used only after an
on-device comparison found zero differences in 960 color YUV rows
and their brightness histogram deltas.

One 69 s run at A1 alternated the comb implementation every 480
fields in the closing strip. BOB bilinear, 52/24/24 scaler split,
single-pass 48-line final strip and immediate complete VIDEO0 surfaces
at 60 Hz. Times are median / p95 in µs after excluding warm-up and
the dual-render check.

| Comb | Matched fields | Row rendering and preparation | Closing decode | Host USB to VIDEO0 |
| --- | ---: | ---: | ---: | ---: |
| Original | 1975 | 1225 / 1589 | 1804 / 2135 | 3578 / 4348 |
| Explicit NEON | 1912 | 1196 / 1560 | 1763 / 2111 | 3536 / 4281 |

The submission improvement was 42 µs median and 67 µs p95 in this
session. The trace does not measure optical latency. The renderer
reported 59.9 fps and 100% H-sync with no RT drops, IQ drops, holes
or late fields across the daemon reports. The first attempt lost ADB
and was excluded. Restored and verified the HSync package after the
successful retry. Sources and traces are in build/combneon.

### Interleaved repeat on N3

A 112 s NTSC A1 run (about -20 dB) used the prior bilinear BOB
bench renderer, 52/24/24 scale split, stock LCD timing and immediate
complete VIDEO0 surfaces. Only the final 48-row decoder strip
varied. The daemon alternated the original and candidate paths
in 360-field blocks. Short or incomplete blocks were excluded.

| Path | Matched fields | Closing decode p50 / p95 (µs) | USB to VIDEO0 p50 / p95 (µs) |
| --- | ---: | ---: | ---: |
| Original, 64 pixels | 2740 | 1950 / 2182 | 3645 / 4447 |
| Original comb, 128 pixels | 1720 | 1948 / 2176 | 3652 / 4440 |

The 128-pixel path matched all 960 live rows checked against the
original. USB-to-VIDEO0 median moved +7 µs and p95 moved -7 µs
when pooled. The per-block median deltas changed sign. This run
does not show a stable latency gain.

The explicit NEON variant failed one of 960 live row comparisons.
The check combined YUV bytes and histogram counters, so the log
does not localize the discrepancy. The candidate was gated off for
the rest of the run. Its fallback intervals were excluded from the
timing table. The earlier run had passed 960 comparisons on its own
signal and measured a small improvement.

All 52 decoder reports showed 60 fps, zero RT drops, IQ drops,
transport holes and late fields. Restored the pre-test package,
verified its hashes, and checked the LCD at 60 Hz with stock O4.
Bench files and traces are under `build/decoder-kernel-ab`.

### Reusing FP16 input samples in the adaptive comb

The last NTSC strip has 48 visible rows. It waits for the final row
and comb look-ahead, measures horizontal edges and updates the line
grid, interpolates the composite samples, walks the burst reference
in row order and renders three slices of 16 rows in parallel. The
partial field remains available to the scaler while earlier strips
are staged. Horizontal measurement, line loading and row rendering
each have their own dispatch.
The combined phase-locked run measured 1942 / 2162 µs (median / p95)
from start to finish of the closing decoder step.

In the HYBRID FP16 path, the interpolator already produces half
precision before widening the samples for burst measurement and
despiking. The renderer narrows the same samples again when a line
is used as the center and as either comb neighbor. An isolated
prototype keeps the interpolated half values alongside the original
float lines, preserves the float burst math and converts a despiked
center from the original scratch buffer. It leaves the comb equations,
64-pixel blocks and worker dispatch intact. This adds 183296 B to
decoder state. The NDK's AArch64 listing contains 52 static `fcvtn`
instructions inside the FP16 YUV renderer versus 132 in the baseline;
these counts describe emitted code, including alternate branches.

The N3 path renders planar YUV directly and scales to NV12 for VIDEO0.
An RGB conversion kernel would target a different output path.
Fixed-point SIMD is already used for the temporal grain filter and
scaler. Changing the comb's arithmetic to fixed point would also
change its rounding and needs a separate image-quality comparison.
The prior 128-pixel block experiment showed little change at the
submission boundary. Future unrolling experiments should first
target the narrow loops with actual instruction dependencies and
compare register spills and full closing-strip time.

Six replay pairs cover two NTSC BBD1 captures in normal color,
with despike enabled, and in forced monochrome. Each pair produced
47 fields, all with a full 48-row closing strip. Complete YUV fields,
row validity flags, sync metadata and auto-level values matched
byte for byte in all 282 field comparisons. The replay feeds
captured baseband bytes and skips BBD1 event metadata.

Replay version, assembly and local instructions are in
`build/decoder-fp16-cache`. QEMU exercises the ARM FP16 instructions
and provides an output comparison. N3 timing remains open. Use a
live interleaved A/B that measures line loading and rendering
separately, then closing decoder and USB-to-VIDEO0 median/p95.
Keep 48 rows in one pass, BOB bilinear, 52/24/24 and immediate
complete surfaces. The added writes at load time and working-set
size may offset the faster render path.

### Live N3 timing with the FP16 sample cache

The first session reached usable A1 reception near its end and was
excluded. The repeat ran for 108 s with NTSC A1 at about -20 dB,
bilinear BOB, 52/24/24 scale split, stock 60 Hz LCD timing and
immediate complete VIDEO0 surfaces. Both paths used 64-pixel
blocks, the original comb and a single 48-line closing strip.
The same daemon switched modes at field boundaries. Its live
reference check matched all 960 YUV rows and histogram updates.

| Mode | Matched fields | Line loading p50 / p95 (µs) | Row render and preparation p50 / p95 (µs) | Closing decode p50 / p95 (µs) | USB to VIDEO0 p50 / p95 (µs) |
| --- | ---: | ---: | ---: | ---: | ---: |
| Original | 2600 | 285 / 484 | 1437 / 1641 | 1981 / 2210 | 3670 / 4501 |
| Cached FP16 | 3272 | 289 / 491 | 1382 / 1582 | 1930 / 2145 | 3614 / 4380 |

All five cache windows lowered the median USB-to-VIDEO0 time
against neighboring control windows, by 42 to 108 µs. Closing
decode median improved by 42 to 67 µs across those comparisons.
In pooled samples the submission improvement was 56 µs median
and 121 µs at p95. This is CPU-to-submission timing on one N3.
The renderer stayed near 60 fps. All decoder reports showed
zero RT drops, IQ drops and late fields. The cumulative transport
hole counter rose from 2 to 5 across the session.

The cache added 183296 B to decoder state. Both test modes shared
that layout, so the A/B isolates the effect of filling and reusing
the cache within that build. The pre-test package was restored and
verified, and stock O4 and 60 Hz display timing were confirmed.
Traces are under `build/decoder-cache-ab/run2`.

## Combined N3 latency map

Bench base c265e63 on one N3, NTSC A1 at about -20 dB, normal dev M7,
BOB bilinear, last 48 lines in one pass, 64-pixel YUV blocks, 52/24/24
scaler split and immediate complete VIDEO0 surfaces. The main run
lasted 255 s. The renderer/daemon join used baseband timestamps. The
display join matched physical slot reuse to submission time, kept
activation brackets no wider than 4 ms and used their midpoints.
Unmatched activations were excluded. Timing begins at host delivery
of the last contributing input and does not measure optical latency.

| LCD stage | Fields / bounded activations | USB to VIDEO0 median / p95 (ms) | VIDEO0 to slot activation median / p95 (ms) | USB to slot activation median / p95 (ms) | Drops / repeats |
| --- | ---: | ---: | ---: | ---: | ---: |
| Initial 60 Hz | 1952 / 1759 | 3.67 / 4.71 | 7.81 / 15.66 | 11.81 / 19.34 | 44 / 56 in 31.1 s |
| Phase-selected 59.940059 Hz | 11627 / 11084 | 3.62 / 4.39 | 2.86 / 4.79 | 6.48 / 8.36 | 39 / 42 in 193.2 s |
| Restored 60 Hz | 1334 / 1242 | 3.63 / 4.43 | 6.97 / 15.01 | 10.74 / 18.96 | 13 / 14 in 21.0 s |

The controller selected the phase after 34.7 s and stayed locked for
about 196 s with no recalibration. Median queue time in successive
30 s windows ranged from 2.82 to 2.89 ms. The per-second queue
estimates had a fitted slope of roughly 0.065 ms/min. The session
verified the original timing before exit. All 119 daemon reports
showed 60 decoder fps, zero RT drops, IQ drops, late fields or
freezes. The cumulative transport-hole count rose from 1 to 13.

For the slowest 5% of initial 60 Hz USB-to-push samples, median
closing decode was 1.98 ms versus 1.95 ms overall. Median final
scale was 2.76 ms versus 1.20 ms, and main-thread wait after
its own rows was 1.92 ms versus 0.45 ms. In the slowest 5% of
USB-to-slot samples, the median queue wait was 15.98 ms with
scale at 1.20 ms. These are two distinct bottlenecks. Helper
wall time includes scheduler preemption. In the locked window
the helpers started after medians of 31 and 26 µs with p95 of
279 and 252 µs. They finished last in 11493 of 11627 fields.

The 21980 sampled color rows apportioned pixel-stage time as
4.2% input conversion, 37.4% adaptive comb, 19.9% band-pass and
luma, 18.3% chroma low-pass and 20.1% YUV output. The profiler
changed USB-to-push median from 3.621 to 3.629 ms in interleaved
locked windows. This estimates the sampling cost only. Plane
polling and common logging were active in both sets.

A separate lighter 66 s session at 60 Hz toggled only the OSD
status line in memory. No persistent settings changed.

| Status line | Matched fields | Final scale median / p95 (ms) | USB to VIDEO0 median / p95 (ms) |
| --- | ---: | ---: | ---: |
| On | 619 | 1.20 / 1.96 | 3.65 / 4.57 |
| Off | 691 | 0.63 / 1.10 | 3.11 / 3.64 |
| On again | 1988 | 1.16 / 1.69 | 3.63 / 4.35 |

The first shorter OSD run showed a similar reduction but lost
sync before a useful final control window, including 0% H-sync
at reported -20 dB. This was a dev bench package and the trace
did not determine the cause. The repeat had one acquisition,
zero holes and no late fields in 30 reports. The validated
HSync commit 863de36 passed both captured BBD1 replays and the
synthetic weak-signal suite under WSL. Live fades and a paired
240 fps capture were outside the automatic session. DVR was
not exercised because the recording filesystem was not mounted.

Sources, traces and analysis scripts are in build/n3-latency-map,
build/n3-latency-control and build/n3-latency-control-repeat.
Restored O4, 60 Hz and the validated HSync package and checked
the installed manifest.

### User optical readings with automatic phase selection

The PC-launched optical bench kept the 52/24/24 split, bilinear BOB,
64/64/64/48 strips and immediate complete surfaces. The operator
reported 14, 16, 15 and 16 frames at 240 fps (58.3, 66.7, 62.5 and
66.7 ms). Median 64.6 ms, range 58.3–66.7 ms. The controller first
locked at 59.940059 Hz 26.39 s after launch. It initiated a
recalibration after about 199 s in that mode and locked again
13.19 s later. The live readback after the report confirmed
59.940059 Hz and 100% H-sync. The clip times were not synchronized
with the log and there was no matched 60 Hz optical control in
this session. Earlier frame counts provide historical context.

### Reusing the status-line composition

The bench cached ordered pixel blend operations for an unchanged
status line. Each new field still supplied the underlying video
pixels. A change to the UI items invalidated the cache. This
restricted experiment applied to a single live status area and
used the original path for other layouts. Every rebuild checked
the cached blend against the original using a varied video row.

One 87 s session alternated cache on/off every 480 frames, with BOB
bilinear, single-pass 48-line final strip, 52/24/24 scaling and
immediate complete surfaces. Compare only stable phase-selected
59.940059 Hz windows, excluding 2.5 s after timing changes.

| Status composition | Fields | Final scale median / p95 (ms) | USB to VIDEO0 median / p95 (ms) |
| --- | ---: | ---: | ---: |
| Original | 2286 | 1.162 / 1.715 | 3.619 / 4.376 |
| Cached | 1936 | 0.869 / 1.304 | 3.348 / 3.810 |

The two rebuilds checked 410 rows with zero differences. Rebuild
fields including validation took 5.33 and 8.35 ms from USB to
submission. The cached-arm maximum was 13.60 ms, so the p95
gain does not eliminate isolated stalls. There was one cumulative
transport hole and zero late fields, RT drops or IQ drops in the
daemon reports. Renderer was at 59.9 fps and 100% H-sync.
The test restored the previous automatic-phase package and 60 Hz.
See build/osd-cache for the bench sources and logs.

**Adopted on 2026-12-22** in n3_ui_cache.h. The status line is cut into
parts, such as the dB text or the battery, and each part is found again by
all that its items say. A changed part is drawn from its items in the same
picture and recorded after that picture went out, two parts at most each
time, so there is no rebuild before a submission. The cache takes about
700 KB of memory.

The final renderer ran in normal mode with Status on for 116 s, with the
cache on and off in alternate 2 s reports, 29 each. Values are medians of
the reports, with 95 % bootstrap intervals for the difference.

| Per report, us | Cached | Uncached | Difference |
| --- | ---: | ---: | ---: |
| Final scale, mean | 3107 | 4122 | -1015 (-1113 to -884) |
| Decoded field to VIDEO0, p50 | 7062 | 7602 | -540 (-1418 to -405) |
| Decoded field to VIDEO0, p95 | 8500 | 9295 | -795 (-884 to -601) |

The slowest single picture was 17.9 ms cached and 13.5 ms uncached, so
isolated stalls remain. Low Latency still keeps Status Off: there the
cached line would cost 0.17-0.35 ms p50 of final scale. On the N3, 60
redrawn pictures matched the cached ones byte for byte. One N3, NTSC.

The open menu benefits too. In normal mode with the main menu open, the
renderer ran at about 50 fps before this branch (c265e63), 52 fps before
the cache and the wake change, and 58 fps now, one session each.


## Low Latency Mode integration

Low Latency Mode is in Settings and defaults to Off. Standard selects HYBRID with BOB,
bilinear upscaling and immediate submission of completed surfaces.
Switching modes takes effect between two fields: the decoder keeps its lock
and the renderer drops the rows it had scaled. It does not
change the user's saved normal-mode decoder, status or filter preferences.

Three of the changes measured above do not depend on the mode and are always
on: NTSC fields are decoded in strips of 64/64/64/48 lines (PAL keeps four of
72; Standard and Ultra now use six, see below), on ARM FP16 the YUV renderer reuses the interpolated half-precision
samples, and the three scaler threads share the final rows. On two NTSC captures replayed under QEMU
(27 fields, eight comparisons) the FP16 reuse gave the same bytes. The strips
do not: the line grid is refitted after each strip, so the rounding moves,
mostly in rows 61-64 and 181-185, where the old and new strips meet. About 1 %
of the bytes moved by more than two codes in colour. Vertical and temporal
noise stayed within 0.2 %. The LCD phase change stays in Low Latency, because a
switch between 60 and 59.94 Hz could blank the panel (see "Blackouts at a timing change").

The strips and the shared rows were also compared with Low Latency Off on
2026-12-22: one 50 s run, NTSC, old and new in turn every second. The FP16
reuse was on in both. Last samples to VIDEO0 submission, in ms:

| Measured from | p50 old / new | p95 old / new |
| --- | --- | --- |
| USB arrival of the last samples | 4.02 / 3.67 | 4.43 / 4.63 |
| The signal's own field clock | 4.07 / 3.76 | 4.86 / 4.41 |

The higher p95 in the first row comes from the reference, not from later
pictures. The last samples arrive in USB packets about 1 ms apart, so that
time moves by +-0.6 ms around the signal, which has a constant field period.
The new path follows it less, because an early last packet still waits for the
strip before it. Against the field clock the new path is faster at every
percentile from p5 to p99 (p95 -0.45 ms, 95 % interval -0.55 to -0.35), and the
steps between submissions are more even (standard deviation 0.52 ms, was 0.75).
Compare the p95 of two schedules against the field clock.

Colour and Status are in Settings. Status is forced Off, Decoder is
held at HYBRID, and Chroma smooth and Streak filter are forced Off in Standard
and Ultra. The joystick can focus these tiles to display the reason.
Weak-signal adapt updates comb and grain thresholds during line
decoding. Mono comb is used when color is off. Both stay available.
The Streak filter runs before the comb and is disabled in the preset
following the strong-signal timing below. These filters can still
affect the final strip's cost. Chroma smooth processes neighboring YUV
rows during render and finishes strip boundaries after the render
workers complete, so this mode skips it.

Low Latency Mode also selects a phase for the LCD when the decoder
reports stable NTSC BOB from the live renderer. A watcher reads
submission and VSYNC timestamps from shared memory. It recognizes
the validated N3 stock timing before setting 59.940059 Hz, monitors
the phase for drift and returns to the original 60 Hz timing when
disabled or when the renderer stops. Normal mode and PAL use the
stock timing. The phase estimate uses submission and VSYNC timestamps
rather than measuring buffer activation or emitted light.

On N3 e3t_zv300, the integrated renderer switched to 59.940059 Hz,
restored 60 Hz when Low Latency was turned Off, and switched again
when turned on again. Forcing PAL with the same NTSC source restored
60 Hz, and returning to NTSC reacquired 59.940059 Hz. Both a normal
Analog exit and a renderer SIGKILL restored 60 Hz with the stock O4
radio. The production renderer was installed after the test. This
checks the PAL transition and timing fallback. Live PAL video and a
paired 240 fps measurement of this menu preset remain open.

### Shorter closing strips and no Quad (2026-12-22)

In Standard and Ultra an NTSC field is decoded in six strips of 64/64/32/32/24/24 lines. The last strip can only start when the
field has ended, so a shorter one is ready sooner. 24 lines is the least that the decoder still splits over three
threads. The first two strips stay at 64, because Ultra's upper 560 rows need exactly 128 lines. PAL and Low Latency Off
keep their strips.

One N3, NTSC on F1 at about -54 dB, 10 MHz, dev af97fa1 with this branch. A bench receiver switched the strips in one session,
6 to 8 s each, in the order given and then reversed. Median of the 2 s reports of a visit, averaged over the two visits (5 to 10 reports per cell), in us; 59.5 fps or more, no RT drop and no late field
throughout, one new sync search in the Dual session.

| Dual, lines per strip | Standard, last samples to VIDEO0 p50 / p95 | Ultra, last samples to lower rows drawn p50 / p95 | Decoding per field |
| --- | ---: | ---: | ---: |
| 64/64/64/48 (before) | 2202 / 2432 | 2890 / 3082 | 7163-7302 |
| 64/64/48/40/24 | 1646 / 2180 | 1696 / 2201 | 7381-7481 |
| **64/64/32/32/24/24** | **1503 / 1707** | **1498 / 1778** | 7380-7484 |
| 8 of 30 (`exp_strips8`) | 1568 / 1826 | 1860 / 2124 | 7542-7688 |
| 64/64/64/24/24 | 1606 / 2394 | 1711 / 2725 | 7274-7302 |
| 64/64/40/36/36 | 1892 / 2114 | 2255 / 2484 | 7433-7476 |
| 40/44/44/32/32/24/24 | 1510 / 1685 | 1469 / 1833 | 7665-7754 |

Antenna 3 alone gave the same: about 2176 to 1502 in Standard and 2917 to 1444 in Ultra. In Ultra the smallest time left before the scan
rose from 3.7-4.4 to 4.9-5.5 ms. These are times inside the goggles, not light on the panel. The LCD phase of Standard follows the submission. That of Ultra
counts from the end of the field, so there the gain is reserve and not an earlier picture as long as the phase target stays.

On two recorded NTSC captures (23 fields) about 1 % of the bytes moved by more than two codes against four strips, and vertical
and temporal noise changed by 0.2 % or less. With eight strips it was 2.3 %. Not looked at on the panel yet.

Quad takes about 3 ms more to decode, so Standard and Ultra run it as Dual. The setting is kept and Quad returns with
Off. Only the antennas asked for in the stream change: the radio stays tuned for four chains, as after a change from Quad to
Dual in the menu, so there is no retune. The decoder has to lock again. In two such changes from the command file (to Dual and to
antenna 3, Low Latency Off) the reports are 11 and 8 pictures short, 0.13 to 0.19 s. A third one, at the end of a battery, did not lock again in
20 s with the carrier present; the cause is open. The change by the Low Latency setting itself has not run on the goggles yet.

#### Scaling the last strip while it is decoded (Low Latency, NTSC)

With six strips the renderer still scales about 108 output rows after the commit, alone on Core 3: 585 to 610 us per field in
Standard and Ultra on 23 December 2026. Now the decoder's threads take the rows of the last strip one at a time from the top, and each finished row goes to the renderer at once.
The picture is byte-identical on the synthetic signals of `test_cvbs.c` and on 47 recorded fields.

On the goggles (23 December 2026, two antennas) the last samples reach the submission 0.37 ms sooner in Standard and 0.35 ms in
Ultra, and 188 comparisons of stored fields were identical. Standard sets its LCD phase
from the submissions at the lock, within 0.4 ms, so there it becomes latency. In Ultra it is only reserve. For the bench:
the file `no_tail_overlap` (read at start) or `set-tail-overlap 0` in `analog.cmd` turns it off.

### Changing the mode in flight

Low Latency on or off used to reset the decoder in the middle of a field. In a
240 fps film (one change each way, strong signal), new pictures stopped for 37 ms
going from Off to Standard and for 69 ms from Ultra to Off, and the picture stayed
noisier for about 0.5 s and 0.3 s. The decoder now changes its output format
between two fields and keeps the lock, colour and levels. Standard and Ultra
decode alike, so that step never had the gap.

On generated signals no field is lost, NTSC and PAL. With the HYBRID decoder in
both modes, the decoded fields match a run without the change byte for byte
(`test_mode_swap` in test_cvbs.c).

One N3, NTSC on R1 at -47 dB, 2026-12-22, each version started once. The mode was
changed 15 times from the menu, then the decoder preset 6 times with `set-preset`:

| | Before | Now |
| --- | ---: | ---: |
| New locks during these changes | 16 | 0 |
| Off to Standard: changes that skipped a field | 3 of 5 | 0 of 5 |
| Ultra to Off: changes that skipped a field | 5 of 5 | 1 of 5 |

The one left (55 ms, two fields) is the return of the LCD to 60 Hz, during which
the renderer draws nothing. It comes only when the LCD was locked. The noise
after a change was not filmed again.

### Blackouts at a timing change

**Since 2026-12-23 the renderer changes the timing without the gap described below** (`n3_lcd_regs.h`), and the driver's
own change is only the fallback. Filmed at 30 fps on one N3, the panel went black at 1 of 696 such changes (28 of them in the
running app, none black). That is not shown to be better than the driver's change with the renderer quiet (1 of 440, below).

The controller takes new timing words only when its output is turned on. The driver turns it off, sleeps and turns it on
again; the watcher does both at once through `/dev/mem`, 37 us after the end of a picture, when the panel gets
no picture anyway. It writes the words the driver itself writes for these timings, in the display controller
(`0xf3480000`) and the DSI host (`0xf3502000`). About 1 change in 100 leaves the host reporting underflows for every line
(`INT_ST1` bit 19, some 220,000 interrupts a second on core 0); left alone, that hung the goggles after about three
minutes. A reset of the host's logic in a later gap cures it. A longer time off, the reset while the output is off, and
command mode during the change did not prevent it.

**The reset must not be in the same gap as the change.** It prevents the failures there (0 in 704 changes, against 12 in
1031), and a first version did so. From one VSYNC to the next it never took more than 17.4 ms, but a film showed the panel
black for 33-100 ms at every one of its 13 changes. So a steady VSYNC does not prove that the panel stays lit.
A second film (30 fps, one N3, Analog open in Off, a change every 400 ms) took the parts one by one, each in two
blocks, the second time in reverse order:

| In one gap | Times | Panel black | Seen otherwise |
| --- | ---: | ---: | --- |
| Output off and on to 2145x1155 or back, and the reset | 32 | **32** | |
| Nothing | 32 | 0 | nothing |
| The reset alone | 32 | 0 | nothing |
| Output off and on, the same timing | 100 | 0 | a glitch, mostly in one film frame |
| Output off and on, one line more or less | 100 | 0 | a glitch, mostly in one film frame |
| Output off and on, 2145x1155 or back (what the renderer does) | 100 | 0 | a glitch, mostly in one film frame; about 1 in 10 moves the picture sideways |

The picture comes back in its place. Two of the last 100 left a failing link: the picture was washed out or displaced for
about 0.1 s, until the reset in a later gap, and not black. The longest glitch was about 0.2 s.

Two more films of the same day, what the renderer does only:

| Film | Changes | Panel black | Seen otherwise |
| --- | ---: | ---: | --- |
| The renderer's code by a bench tool, every 400 ms | 200 | 1, nearly the whole picture for one film frame | a glitch at most changes |
| The running app, modes changed from the menu | 14 | 0 | one Ultra period of 42 s: the whole picture jumped sideways 92 times |
| 2145x1155 and 2216x1118, held for 3 s each | 168 | 0 | three periods with 10 jumps each |

**The jumps.** Each is as wide as the horizontal blanking and some 70 pixels: the start of a line is lost. In the last film the
link's error word was read about every ms. In 14 of 168 periods, in three groups, it reported one underflow in every frame,
which mostly lasts through later changes. All jumps fell into 3 of these 14 periods, the ones at 2216x1118; the others looked normal. The other 154
periods had none. A reset of the link in a later gap ended the errors both times it met them, and no jump or blackout followed
any of 21 resets. The film of the app has no such log, so that its jumps were the same thing is likely, not shown.

So the watcher also resets a link that shows an error at four passes in a row (about 0.2 s), at most three times without a clean
pass between. The driver's interrupt for this error is off while the watcher runs, as it clears the word.
Filmed with this repair: 200 changes by the bench tool, 600 ms apart, and 14 in the running app. The watcher reset the link
four times, one of them in an Ultra period of 42 s in the app. The film has four jumps away from a change, each a single one some
0.3 s after a change, which fits those resets (the log has no times). No period went on jumping, and the panel never went black.

The watcher reads the DSI host's error word at every pass (45 ms). A link that fails is reset, up to three times, and
else the driver starts the display again. The driver does not know of these changes: it answers 60 Hz, also in
`/proc/display/timing`. If it starts the display again by itself, the LCD is at 60 Hz, and the watcher notices and locks
again. All of this is lost with the power. It is used only when the DSI host has the version found on the N3 and every
word is one the driver writes; otherwise everything below still applies.

The driver's own change:

Changing the panel between 60 and 59.94 Hz sometimes blanks it: it goes dark
from top to bottom, stays black for about 70 ms and comes back. In four 240 fps
films of one N3 in which the bench switched on purpose:

| Films | Timing changes | Blackouts |
| --- | ---: | ---: |
| Three, renderer drawing as usual | 775 | 6 |
| One, renderer quiet during the change | 440 | 1 |

Every timing request restarts the panel's timing, also one with the timing it
already has, and leaves a gap of about 24 ms without a VSYNC. The longer that gap, the
more often the panel goes black. The renderer's own drawing makes it longer, so the
renderer now draws nothing during a change. The picture stands still for 41 ms
at the median, as before.

Two 30 fps films of the same N3 on 2026-12-22, camera on the panel, Low Latency Off, one
change every 200 ms by a bench tool. The rates are for comparison only: in use
changes are minutes apart.

| Gap without VSYNC, renderer drawing (v0.6.3 with an earlier version of this mode) | Timing changes | Blackouts |
| --- | ---: | ---: |
| Under 25.5 ms | 587 | 17 (3 %) |
| 25.5 to 26 ms | 227 | 38 (17 %) |
| 26 to 27 ms | 239 | 68 (28 %) |
| 27 to 28 ms | 217 | 81 (37 %) |
| 28 to 29 ms | 131 | 71 (54 %) |
| 29 to 30 ms | 28 | 19 (68 %) |
| 30 ms or more (few, and read less reliably) | 27 | 4 (15 %) |

| This version, blocks of 45 s in the order drawing, quiet, quiet, drawing | Timing changes | Blackouts | Gap over 25.5 ms |
| --- | ---: | ---: | ---: |
| Renderer drawing | 450 | 38 | 38 % |
| Renderer quiet during the change | 450 | 6 | 2 % |

The difference is not chance (Fisher p < 0.001). All 6 left had a gap of 24.5 ms or
more, and none of the 375 quiet changes below that went black. Freezing the
whole renderer gives the same gaps as pausing it, and a higher priority for the process that
asks for the change made no difference.

The rest of the long gaps came from the receiver. The display driver does a change in two kernel threads
(`vop0_rt_work_th` and `vop0_dly_work_t`) at the lowest real-time priority, and the decoder's threads run above them. So
for the time of a change the renderer's watcher raises those two and puts the decoder's threads at normal
scheduling. It gives the driver's threads back what they had, and the decoder takes its own priority again after
60-100 ms, so a watcher that dies leaves the decoder as it was. The sessions below were started from the PC. Opened from
the goggles' own menu the receiver has another process name (`odji_s2_sdr_dae`), which the watcher first did not look for;
it does now, but no gap has been measured in such a session. Not filmed yet; 198 changes each, mixed order, one start:

| Renderer quiet, and | Median gap | Over 24.5 ms | Longest |
| --- | ---: | ---: | ---: |
| nothing else | 23.80 ms | 24 | 25.7 ms |
| the driver's threads first | 23.49 ms | 9 | 25.3 ms |
| the decoder at normal scheduling | 23.56 ms | 4 | 26.4 ms |
| both (this version) | 23.48 ms | 2 | 24.54 ms |

In
use the timing changes when Low Latency locks, recalibrates (two changes, at
least 120 s apart, but 9 s after a change to a channel whose camera does not fit, or after more than 3 s without a
picture), has no signal for 45 s or ends, never in normal mode.

### Ultra

The Low Latency Mode tile steps through Off, Standard and Ultra (`low_latency=0/1/2` in analog.conf; older builds read 2
as 1). Ultra is the Beam of the bench sections, and the code and the log still say beam. It is meant for a pilot who accepts complete frames now and then in exchange for an earlier picture.
A field goes to VIDEO0 with its upper 560 rows drawn, and the renderer draws the other rows before the LCD
scan reaches them (`beam_send` in n3_analog_disp.c, the rules in n3_beam.h).

Ultra runs only with stable NTSC, the LCD locked at 59.94 Hz and nothing to draw over the picture. The menu, a
message, the search or no-signal card, the receiver's own line and playback all bring back
the complete frame with its usual overlay from the next field on. So do an unknown VSYNC, too little time before
the scan, and a frame still waiting in VIDEO0. A field sent early that does not end in time is replaced by the newest
complete one, and Ultra stays off for a second. Until then the bottom rows show the field before: that is the tearing the menu warns about. The low-battery beep comes from another thread.

Recording keeps Ultra on. Neither format reads the surface on the LCD: when a field is complete the receiver copies it to
the AVI recorder (two fields, 307 KB each, on the decoder's thread), and the MP4 worker copies it from the shared picture
in its own process. With the SD busy the new field is left out of the clip, and nobody waits. In the seven N3 bench runs of
2026-12-22 that recorded MP4 to the internal memory with Ultra on, 3982 of 4181 fields went out early and none came late;
the smallest margin was 3.5 ms, against 3.2 ms without recording. On 2026-12-23 an MP4 + HUD clip of 161 s to an SD
card lost no picture in Standard or Ultra (about 20 s of it in Ultra). With the mode off the recorder runs out of CPU time and
loses pictures, on `dev` too (issue 68). AVI with Ultra is not measured yet. The Status line is off in this mode, so the red recording mark does not show.

The time from the end of a field to the next VSYNC, averaged, decides the lock: 12000 ± 400 us before the timing change
and a new calibration outside 1000-7500 us after it. In one N3 session on 2026-12-22 that alternated with 13800 us, four
locks each, a field ended 2.2-3.1 ms before its scan (p50 per lock) instead of 4.4-4.7 ms. No field came late, and the
smallest margin was 4.1 ms. The price: complete frames in this mode (menu, message, weak signal) are ready after
that VSYNC and wait for the next one, about 19 ms after the end of the field. While Ultra is selected the log has one more line
every 2 s: fields sent early, the others by reason, and the smallest time left before the scan.

In that session a field ended 2.1-2.6 ms before the VSYNC that showed it in Ultra. In Standard it was 5.6 ms after a lock and
3.7 ms before the next one, because the camera's fields came 6 ppm slower than the LCD. The difference, 1-3.5 ms, is under one
frame of a 240 fps film.

Since 23 December 2026 the lock for Ultra, and its range, is 1 ms earlier (for the bench: the us written in
`/data/local/tmp/odji/exp_beam_early`, 0 for the phase before). Both limits were read from a 90 s Ultra session of 2026-12-23, one
antenna: the upper rows were pushed 3.4 ms before the end of the field and up to 1.8 ms later than that mean, against 1.25 ms
that a push needs before the VSYNC, and the lower rows were ready with 5.5 ms or more to spare. So the push is the limit. In a
PC model Ultra keeps running down to a VSYNC at the end of the field, and with two antennas falls back about 5 times a minute
0.5 ms below that. The file is only read before a lock, so it adds no timing change.

With both changes on before Analog opened (23 December 2026, two antennas, four locks each way, read 2.5 to 9 s after the lock), a field
ended 1.78 ms before its VSYNC in Ultra instead of 2.80 (1.02 +- 0.12 less) and 5.15 ms instead of 5.58 in Standard (0.44 +- 0.18 less, from
the last strip's rows alone). 16 minutes of Ultra had no late field, no VSYNC gap and no link fault, and two recalibrations. About once a minute Ultra
fell back for 0.2 s because the display queue was not free, with one field lost; the usual phase does that too, 0.4 times a minute in one earlier
10-minute session, so whether the earlier phase makes it more frequent is open. Light was not measured.

A trace showed why: the display had kept a surface one refresh longer although the next one came 3 to 6 ms before the VSYNC; the reason is not
known. Two ready surfaces come back together and the newer one is shown, so Ultra now sends the next field early all the same and it takes the late
one's place. In 5.2 minutes on the goggles that happened 5 times: no pause (it was about 12 fields each time) and no late field. A second late
surface in a row still causes the pause. For the bench: the file `no_beam_replace` turns it off.

A 120 fps film (23 December 2026, two antennas, strong signal) compared the phase before with all three changes, two blocks
of 30 s each, with moving bars and the field number drawn on three rows. No field was torn and no picture was black. A
picture stayed one refresh too long twice before and three times now, once for 48 ms: that was a pause.

**One field with poor sync (24 December 2026).** A sudden change of light can spoil the sync pulses of one field. Fewer than half of them
on time ended Ultra's early rows for about 20 fields (0.33 s), each shown one refresh late. Now one such field that ends on time is
accepted, and after a longer disturbance Ultra begins again by replacing the queued frame. On the goggles, with one poor field forced every
300: 20 fields not early each time before, none in 9 events now. With a real torch (11 light changes recorded, no field with poor sync
among them) one change still caused a pause of 12 fields, when the receiver lost two fields. Counted in 240 fps frames from the torch to the screen, two
antennas: Standard 12 14 13 12 14 12 (53.5 ms), Ultra 10 13 11 11 12 13 12 12 (49 ms). The difference, 4.5 ms, has an error of about 5 ms.

**Weak signal (23 December 2026).** Below -62 dB the HUD shows its left corner, and anything drawn turns Ultra's early rows off. Its complete
frames then wait for the next refresh: 17 ms from the end of a field to its VSYNC, against 5 ms in Standard. In 18 minutes on the goggles 95 % of
the fields went early at -60 dB, 80 % at -62, 54 % at -63 and 15 % at -64. So Ultra now runs as Standard when the mean signal of the last 2 s is
below -62 dB, or at the first loss of sync below that, once the channel has had 3 s with sync. It stays so for 30 s and until the signal has been at -61 dB or better, with sync, for 3 s
(`ultra_held` in n3_beam.h). Not while the menu is open, and the menu goes on saying Ultra. For the bench: the file `no_ultra_hold` turns it off.

Each way moves the LCD to the other phase: about 12 s at 60 Hz to Standard, 2 s back. At -70 dB the first version found no lock in 45 s, because it
needs 3 s without a gap to measure the phase, and the time to the VSYNC went from 5 to 17 ms. The phase of the lock just left is known, though,
and at 60 Hz it moves 1 ms a second, so now the lock can also be made by counting. It is given up after 3 s without a picture, when the camera may
have restarted, and after a channel change or a failed link. A camera that restarts in less than 3 s can still give a wrong lock, corrected once
the phase can be measured. All this is shown by the simulated display only: in the goggles runs since then the measured lock came first.

On the goggles, two antennas: Standard locked 12.1 s after the signal fell to -64 to -73 dB, a field ended 5.1 ms before its VSYNC there, and Ultra
came back by itself with every field early (1.7 ms). With the transmitter switched off for about 16 s and for a minute the programs kept running,
the picture was there again with the signal, and Ultra about 10 s later.

Two fields may end up to 2 ms more or less than one period apart. With two antennas the samples arrive in 1 ms steps,
and the first limit of 1.4 ms made Ultra fall back 23 times in one session of about a minute (four antennas: 3 times). In the logs of
both, the next field came at most 1.4 ms later than predicted with either limit.
With 2 ms Ultra fell back 2 times in the same scenario.

`exp_race` (n3_vsync.h) also hands a picture over early, by its own rule. It waits in Standard and Ultra.

### On the v0.6.3 base (2026-12-22)

One N3, NTSC A1, the renderer and receiver of this branch on dev 9d6d3ba, with the launcher that was installed before.
The first three rows used the previous radio image, the last two the v0.6.3 `s2_ap_hook.bin`. The menu, the lock, recording to internal memory, playback and the return
to 60 Hz worked, with no late field and no RT or I/Q drop.

| Ultra session | Antennas in use | Falls back to complete frames, outside the menu | Late |
| --- | --- | ---: | ---: |
| Before the rebase, 1.4 ms limit | two | 23 | 0 |
| After the rebase, 1.4 ms limit, path mode check left out | four | 3 | 0 |
| After the rebase, 2 ms limit | two | 2 | 0 |
| Same, v0.6.3 radio image | one (see below) | 4 | 0 |
| Same, v0.6.3 radio image, path mode check left out | four | 0 | 0 |

In all 15 starts whose log was kept, with the check in place the receiver used two antennas although Quad was selected: `quad_path_align` runs before the first
tune, when the radio still reports 4,4,4,4 (not calibrated), and the check after the tune then finds mixed modes (2,3,3,3, 2,2,3,3
or 2,3,3,2). Two of the 15 went on to one antenna, both with 2,3,3,2: the two-antenna stream was duplicated (dup=1), the
re-clock aligned the modes and returned to Quad, and Quad then failed its rate check three times. A third start
(log not kept) also ended on one antenna. That is 3 of 8 starts with the v0.6.3 image and 0 of 8 with the previous one, which
never drew 2,3,3,2: too few to say whether the image is the cause.
This comes from dev and is not changed here. SD card recording with the mode off loses pictures (issue 68).

A 416 s film at 240 fps of the later build showed the 440 timing changes above and no dark band in the stretches with
test bars in Standard (8 s) and Ultra (14 s). A clip recorded in that session kept all its 305 frames.

Hardware scaling remains bench work. The M7 USB variants are not in
this branch, and the one tested on 2026-12-22 was rejected. Further A/B studies should measure the individual weak-signal
filters under fades. The glass-to-glass counts in the phase-controlled
bench section came from a separate build.

Menu previews are rendered locally by the same native UI drawing
routines. [Main menu](screenshots/analog-low-latency-1.png), [Settings with Low Latency Off](screenshots/analog-low-latency-2.png),
[Standard](screenshots/analog-low-latency-3.png) and [Ultra](screenshots/analog-low-latency-4.png).


## Filter latency at strong NTSC signal

One 122 s interleaved A/B at A1, -20 dB and 100% H-sync used
BOB bilinear, 64/64/64/48 lines, original comb, FP16 cache,
52/24/24 scaling and complete immediate VIDEO0 submissions.
The daemon overrode one filter per comparison in memory.
All comparisons used the same radio rate, including the two
forced monochrome windows. Excluded the first 60 and last 15
matched fields of each window.

| Setting change | Fields (control / candidate) | Closing decode delta p50 / p95 (µs) | USB to VIDEO0 delta p50 / p95 (µs) |
| --- | ---: | ---: | ---: |
| Weak-signal adapt Off → On | 690 / 2459 | +8 / +6 | +8 / +17 |
| Streak filter Off → On | 2459 / 689 | +532 / +672 | +938 / +1082 |
| Chroma smooth Off → On | 2459 / 686 | 0 / -2 | -11 / -38 |
| Mono comb Off → On in monochrome | 690 / 689 | +346 / +399 | +316 / +109 |

The color reference used Weak-signal adapt On, Streak filter Off
and Chroma smooth Off. The monochrome pair kept the same base
filters and varied only Mono comb. Both Streak windows had slower
closing decode and USB submission than their adjacent color
controls. Chroma smooth was within session variation at this signal
level. The earlier fused-NEON study in ANALOG_RESEARCH.md §37.4
measured about +0.82 ms of total field decode time with Chroma
smooth on in a different configuration, so the present result
is limited to strong reception and this critical-path measurement.

The existing weak-signal threshold changes were inexpensive in
this strong-signal run. Streak filter has a clear speed/quality
trade-off, and Mono comb also adds measurable decode time in
monochrome. The test measures latency and cadence. A controlled
fade or image-quality comparison was outside this session.
The 56 decoder reports showed 60 fps and no RT drops, IQ drops
or late fields. The cumulative USB hole count stayed at 1.
The prior package, stock O4 and 60 Hz were restored and verified.
Bench traces are in `build/decoder-filters-ab`.
