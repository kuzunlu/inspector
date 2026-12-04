# Inspector

A JUCE app and VST3 plugin that loads another plugin (VST3) and measures it from the OUTSIDE, like an engineer
measures a real pedal: known test signals in, compare what comes out, then fit a simple model and explain it
section by section ("EQ, then a clipping curve, then EQ, plus a memory effect"). The user's goal: to LEARN what
effects in closed plugins (for example Neural DSP's overdrives) really do.

**Never publish measured models of paid plugins.** The repo is PUBLIC, so measured reports and fits of other
plugins never go in git: Inspector saves them outside the repo by default, and `.gitignore` blocks `reports/`.
Only numbers measured on Inspector Test FX (our own plugin) may be committed.

## Commands

C++ (JUCE 9.0.5 as a git submodule in `libs/JUCE`, commit d60b7a7, the same as custom-amp; Build Tools 18 is installed):

```
build.bat                                                   # Inspector (VST3 + app), Inspector Test FX, AnalyzerTest
build.bat --target AnalyzerTest                             # only one target (and what it needs)
build\AnalyzerTest_artefacts\Release\AnalyzerTest.exe .     # the checks
check.bat                                                   # EVERY check: build, then AnalyzerTest
build\AnalyzerTest_artefacts\Release\AnalyzerTest.exe . --pictures <folder>   # PNGs of Inspector's window (off screen)
powershell -ExecutionPolicy Bypass -File release.ps1 -Version 0.2.0   # a release (asks; -Yes only when the user said so)
```

Releases: `release.ps1` tags here, runs check.bat, builds `installer\Inspector.iss` (Inno Setup; never change its AppId)
and two zips into build\release, then pushes the tag and makes the GitHub release with gh. Inspector Test FX is never
in a release. The plugin shows the version git describe finds, so it must be built after tagging (the script does).

`--pictures` draws Inspector's window without running the app: Test FX (EQ clip EQ) with the generator's 220 Hz
sine, the Live panel, then the Measure panel with each results tab. The loaded plugin's own window is a native
window: it can not be drawn off screen, so that area stays empty in the pictures (in the app the plugin shows there).

Clone with `git submodule update --init` to get JUCE.
From Git Bash, call the .bat files with their full path (`cmd //c "C:\\inspector\\build.bat"`): `build.bat` alone is
"not recognized" there.
`C:\Python314\python.exe` (NumPy, Pillow, OpenCV) may be used for one-off measuring in the scratchpad, never in
the project.

## Layout

- `plugin/Source/`: Inspector (one target, VST3 + Standalone). Company "Kursat", manufacturer code "Kurs",
  plugin code "Insp" (never change it). `PluginProcessor` (hosting two chains, state), `Chain` (PluginChain: up to 6 plugins in series; ChainProcessor: a chain, or chain 1 - chain 2, as one AudioProcessor for Measure), `PluginEditor` (window, its Size box and scrolling page, its chain rows), `NativeClip` (cuts a hosted plugin's native window to the scrolling view; Windows only), `LiveTap`
  (ring buffer: audio thread writes input before and output after the plugin, channel 1 only, lined up by the
  plugin's latency), `LiveView` (curve, spectra or scope, levels), `Analysis` (spectrum, sine level, peak, RMS; no GUI),
  `Measure` (the offline measurements; no GUI), `Model` (the fit after measuring: EQ before -> clipping curve -> EQ
  after, and its error; no GUI), `CustomAmp` (the model as a custom-amp preset + IR, saved with the report; no GUI),
  `MeasurePanel` (Measure's settings, progress, results, Save report),
  `ResultsView` (tabs: Response, Phase, Stereo, CPU, Levels, EQ split, Gain, THD, Harmonics, By frequency, Spectra,
  Curve, Memory, Model, Numbers; `plots::` fills a graph from results),
  `Plot` (a simple graph: grid, labels, lines (solid or dashed) or bars), `Report` (saves report.txt, CSVs and PNGs),
  `SignalGenerator` (live mode's test signals: on the audio thread, before the tap and the plugin, it replaces
  the input in every input channel; a DI file is swapped in under a SpinLock the audio thread only tries).
- `testfx/Source/`: Inspector Test FX, a VST3 only for the checks (plugin code "Itfx"). Its modes are simple and
  fixed (planned: eq alone, hard clip, eq -> clip -> eq, bias-shift memory, compressor/sag, gate), so a FAIL always
  means Inspector is wrong. Change its numbers only on purpose, together with the checks. Today: mode -> gain ->
  delay. Mode: Gain (nothing), EQ (1st-order high-pass 200 Hz, then +6 dB peak at 1 kHz Q 1), Clip
  (clip (4 x in) at +-0.5, no oversampling), EQ clip EQ (that EQ, that clip, then a 2nd-order low-pass at 3 kHz,
  Q 0.7071), and three with memory, all from the power over the last 1 ms (one period of 1 kHz, so no ripple):
  Compressor (threshold -23 dB RMS, 4:1, gain reduction in dB moves with 10 ms up / 200 ms down), Gate (open above
  -60 dB RMS, gain moves with 1 ms), Bias shift (tanh (4 x + b) - tanh (b); b goes toward -0.5 x RMS with 20 ms
  growing / 100 ms shrinking). The checks set the mode by name (setMode): a choice reaches the plugin as
  index / (choices - 1), so adding a mode moves every value. Gain -24..+24 dB. Right gain -24..+24 dB: only the
  right output, after Gain (-6 dB is x 0.50119, not 0.5: the expected mid and side come from that). Work 0..5000 us:
  busy-waits that long at the start of every block (Inspector's CPU meter reads +200.0 to +200.4 us for 200). Latency: a plain delay, 0..4800 samples, taking
  effect at prepareToPlay; "Report latency" off hides it (to check the click). reset() clears filters and delay.
  The defaults leave the audio exactly unchanged.
  A VST3 parameter set from the host reaches the plugin with the next processed block, not before prepareToPlay.
- `tests/AnalyzerTest.cpp`: the checks.

custom-amp (C:\custom-amp) is NOT part of this project. It was only an example of how the user sets up and releases
projects. It may be used as a manual "real world" test, never in check.bat (the user keeps changing it).

## Habits (keep them)

- Checks print "ok"/"FAIL" lines with the measured number and the expected one.
- Every check must FAIL when the thing it tests is switched off. Try that once for each new check. (A break script
  backs files up, breaks them, builds, runs, and writes them back: never edit sources while one runs, or the
  write-back throws the edit away. It happened once, 2026-12-02.)
- Report measured numbers, not "it sounds right". The user often can not listen while we work.
- Spectrum levels: `analysis::sineAmplitude` adds the power of the bins around a frequency and divides by the
  window's noise bandwidth (Blackman-Harris: 2.0 bins). Without that division an absolute level is 3 dB high
  (custom-amp's SignalView skips it because it only uses ratios). Checked: 1 kHz between two bins reads -6.021 dBFS
  for a 0.5 sine.
- Expected numbers come from an independent exact calculation where possible: the EQ from the filter design's
  exact magnitude, the clip from the exact DFT of one whole period of the SAMPLED clipped sine (so the aliasing of
  a plugin without oversampling is in the expected value too).
- No Python in the project.
- Releases are made locally with a `release.ps1` (no GitHub Actions minutes). Pushing a tag is the publishing step:
  always ask the user first.

## The plan

1. Setup: git, JUCE, CMake, build.bat, check.bat, this file, .gitignore. (done)
2. One target, VST3 + Standalone, named "Inspector". (done: passes audio through)
3. Load a VST3 and show its editor; live audio passes through it. (done: Load plugin menu of the normal VST3
   folders + Browse, Unload; the state keeps the plugin and its own state; Inspector leaves itself out of the menu
   and will not load itself)
4. Live mode for guitar: live input-to-output curve, input and output spectrum, levels. The audio thread only copies
   input and output into a ring buffer (no allocation); the screen reads it about 30 times a second. (done)
5. Offline Measure (live audio stops; one thread, chosen sample rate and block size, so results repeat exactly):
   latency (a click), small-signal response (Farina sweep at -40 dBFS), level sweep at 100 Hz / 1 kHz / 3 kHz
   (gain, THD, H2-H9, even against odd), and the input-to-output curve (line or loop). (done; results as text.
   The harmonic responses from the sweep come with step 8's sweeps at several levels.)
5b. Live signal generator (the user's wish, after step 5): a Source menu in live mode that replaces the guitar
   input: sine, two tones, level ramp / bursts, the user's own DI file (WAV) in a loop. Level in dBFS, frequency
   where it makes sense. (done: ramp -60 dBFS to the level in 3 s and back; bursts 0.2 s loud then 30 dB softer
   every 1 s; two tones each at half the level; the file's first channel, read between samples at its own rate.
   Measure keeps its own signals: they must start at sample 0 with phase 0 for the exact checks.)
6. Results view and "Save report" (outside the repo). (done: Documents\Inspector reports\<plugin> <date time>\
   with report.txt, response.csv, levels.csv, curve.csv and a PNG of each graph; Show report opens the folder.
   The checks save into the Temp folder and delete it; set INSPECTOR_KEEP_REPORT to keep it and look at the PNGs.)
7. AnalyzerTest + check.bat against Inspector Test FX's modes, including the live curve. (done along the way, step
   by step. The modes still planned, eq -> clip -> eq, bias shift, compressor/sag and gate, come with step 8's
   memory tests and the fit, which need them.)
8. Part 1 done: sweeps at -60, -40, -20, -10, 0 dBFS (tabs Levels and EQ split, "response by level.csv").
   Part 2 done: memory (tab Memory: Steps with attack and release, After loud, Gate; steps/after loud/gate CSVs).
   Part 3 done: intermod (1 + 1.2 kHz), aliasing (5 kHz at 0 dBFS), noise floor, H2/H3 by input frequency from the
   sweeps (tabs H2/H3 and Spectra). Test FX got a Noise knob (white noise of a known RMS, seed reset in reset()).
   The rest, in this order (the user's call, 2026-11-30: analyse and visualise first, MODELLING LAST): pictures of
   the app and a better UI (done), release.ps1 (done: v0.1.0), the user tries the app on a real plugin (not yet),
   Part 4 done (2026-12-01): the Wiener-Hammerstein fit with its error in dB (`Model`, tab Model, model CSVs and
   PNGs). Part 5 done (2026-12-01): the model as a custom-amp preset (to A/B it), saved with every report.
9. Plugin Doctor's features, one by one (the user, 2026-12-01: "try to match all parts"), each with its own look:
   A/B overlay (done: "Hold as B" keeps the results in the processor; every graph is drawn from A, then from B into
   a spare Plot, whose lines go under A's dimmer (alpha 0.5) and dashed, bars beside A's; axes widen on A's tick
   step; Numbers shows B's numbers after A's), phase / group delay / impulse response (done: tab Phase, from the
   -40 dBFS sweep; phase.csv, impulse.csv), oscilloscope (done: Live mode's View box picks Spectrum or Scope;
   the scope starts at the input's rising zero crossing after it went below -10% of its peak, shows 3 periods of
   the generator's tone (2 to 40 ms; 20 ms for the guitar or a file), input grey and output orange, each over its
   own peak, lined up by the latency like the curve), aliasing sweep (done: a sine at 0 dBFS every 100 Hz from
   100 Hz to 20 kHz, 0.15 s each; on the Spectra tab a spectrogram (Plot's image, one column per tone, colour
   squared so the strong lines stand out: plain levels drowned the 3rd harmonic's V in weak products) and "not
   harmonics" by frequency; aliasing sweep.csv), stereo (done: tab Stereo, from the -40 dBFS sweep with the same
   signal into both inputs: left, right, mid (L + R) / 2, side (L - R) / 2; the numbers say "mono out" when right =
   left; stereo.csv), CPU (done: tab CPU; every processBlock of a 1 kHz tone timed, 1 s at each block size from 32
   to the measuring one (the plugin is prepared for that; bigger needs a bigger block size chosen), the first tenth
   left out, median and worst; cpu.csv). All six parts done.
10. Everything else in Plugin Doctor's manual (v2.6, read 2026-12-01; the user: "partial ones included"), one by one:
   live harmonics (done), THD and H2 to H7 by frequency (done), SMPTE IMD (done), square / saw / triangle (done),
   a delay slider for the curve (done), a noise ("Random") response with coherence (done), quick repeat (done:
   Settings::quick = only the click and the -40 dBFS sweep; the panel's "Repeat quickly" toggle starts the next
   quick one when one finishes (MeasurePanel::shouldRepeat); quick results can not be saved as a report), settable
   dynamics (done: Settings' step levels and times and the level sweeps' range, in the "More settings..." box; defaults as
   before; checked with the compressor: steps -50 -> 0 -> -50 dBFS settle at the exact -14.992 dB), more block
   sizes (done: measure::performanceSizes, the powers of 2 from 32 and 1.5 times them), bypass (done: live audio
   only, around the plugin, the live tap's latency 0 while bypassed; Measure still measures the plugin), snapshot
   (done: a PNG of the open panel in Documents\Inspector reports\Snapshots; the plugin's own native window can not be
   drawn into a picture), A - B view (done: "Show A - B" with B held; plots::difference subtracts B's line read at
   A's x, between B's points), zoom and pan (done: Plot keeps a zoom apart from its own ranges, with the axis names
   it belongs to, so it stays when the same graph is filled again and goes when the axes change; xFor / yFor use
   the range on show; dragZoom / wheel are what the mouse calls, the checks call them too), real-time speed (done:
   Settings::speed, in the "More settings..." box with the dynamics; real-time speeds pace the blocks by the clock
   AND tell the plugin it runs in real time, setNonRealtime (false): some plugins sound different offline), L/R
   and M/S for more analyses (done: every level sweep point also has right, mid and side gain and THD; the Stereo
   tab shows them at 1 kHz). ALL DONE (2026-12-03). Last, and only after asking the user (they change
   Inspector's structure): two chains of up to 6 plugins (DONE 2026-12-03, the user asked; see "Two chains"
   below), external hardware, a command line (not asked for).
   The Measure panel's left column is full: the bottom buttons are laid out first and the progress text gets what
   is left (it squashed "Clear B" to a thin line once).

## Two chains: what was learned (keep these rules)

- `PluginChain` (Chain.h): up to 6 plugins in series, each with its own bypass and work buffer; it fits each plugin's
  channel count the way the single plugin was before. `ChainProcessor` makes a chain one AudioProcessor for Measure,
  or with a second chain Plugin Doctor's "1 - 2": the same input through both, chain 1 minus chain 2, the one with
  less latency delayed to line up (a null test). InspectorProcessor owns `chains[2]`, plays chains[playing], reports
  the playing chain's latency (bypassed plugins left out), and keeps the old API: loadPlugin = first in chain 1 (in
  place of the one there), getPlugin() = chain 1's first, unloadPlugin = both chains empty.
- Every change goes through changeChains: the plugins' windows close first (a plugin must not be deleted while its
  window is open), the change happens under the audio lock, the removed plugin is deleted after, outside the lock.
  No changes while measuring (refused or ignored).
- Measure: chain 2 empty = chain 1 as before (the same name, so nothing else changed). With chain 2: "1|2" measures
  both, and chain 2's results become B (held) in every graph, unless chain 2's half was cancelled; "1 - 2" measures
  the difference signal. Checked: Test FX 0 dB (100 samples late) - (-6 dB) = -6.041 dB flat, phase 0, latency 100;
  identical chains cancel to -200 dB.
- The window: two chain rows under the top bar (Play, a name button per plugin = show its window, M = bypass, X =
  remove, + Add; "Measure: 1|2 / 1 - 2" once chain 2 has plugins). A slot button's click rebuilds the row, deleting
  the button whose click is running: so slot clicks only post their action (MessageManager::callAsync, with a
  SafePointer). The checks click them and run the message loop (AnalyzerTest is built with
  JUCE_MODAL_LOOPS_PERMITTED=1 for runDispatchLoopUntil; Inspector itself is not).
- The project keeps both chains (each plugin's description, own state and bypass), the playing chain and the compare;
  old projects (one <Plugin> right under <Inspector>) open into chain 1; a plugin that is gone is left out, the window
  says why.
- Tested hard: 400 random steps (add, remove, bypass, switch, compare, measure, play) with the window open, checking
  after every step that the reported latency is the playing chain's, the rows have one button per plugin and the
  shown window belongs to the chosen plugin; and 80 changes while another thread plays (9700 blocks, no crash).
- play()'s lateGainDb is over a half second that is not a whole number of 1 kHz periods: a delay moves it by about
  0.001 dB, so checks with latency allow 0.005 dB.

## Harmonics: what was learned (keep these rules)

- Live harmonics (`analysis::harmonics`, Live's View box: Harmonics; and on the spectrum): with the generator's sine,
  H2 to H9, THD (H2-H9 like Measure), THD+N (everything 20 Hz to 20 kHz but the fundamental's 11 bins), and the
  "mirrored" ones (Plugin Doctor's words: harmonics above half the rate "reflected off the Nyquist frequency"). A
  harmonic above half the rate can wrap past the rate (H11 of 4600 Hz: 50.6 kHz -> 2.6 kHz) or reflect off half of it
  (H7: 32.2 kHz -> 15.8 kHz): the checks need both, only the first did not catch a missing reflection. Test FX Clip at
  1 kHz, 0 dBFS: THD 41.611%, H3 -9.64 dB, THD+N 43.069%, exactly the DFT of one 48-sample period (H2 to H20).
- Sweep harmonics H2 to H7 (tab By frequency, with THD by frequency): harmonic k is L ln k early in the sweep, so H6
  and H7 are only 0.12 s apart, but one 0.17 s window (a quarter before the harmonic) for every order is enough: the
  next lower order lands on its faded end. (Tried 2026-12-01: windows that fit between the neighbours changed the
  bias shift's H7 by 0.1 dB, so no check could FAIL without them; back to one window.) The fundamental and the
  reference are read through the same window. Clip at 1 kHz: H5 -14.57 (exact -14.29), H7 -18.13 (exact -17.53: a
  hard clip without oversampling leaks aliasing into the harmonic windows), H4 / H6 (not there) -52 / -48 dB, THD
  -8.05 dB (exact -7.86). Bias shift (even and odd together; at a steady 0 dBFS b = -0.354, so tanh (4 x + b) -
  tanh (b)): H2 to H7 within 0.13 dB of exact.
- SMPTE IMD (Measure, Spectra tab around 7 kHz; and a Live source): 60 Hz + 7 kHz at 4:1 (0.8 and 0.2 of the
  level), the sidebands 7 kHz +- n 60 Hz (n = 1 to 10) as power against 7 kHz, from a 0.68 s FFT (60 Hz's own
  harmonics sit 20 Hz from the sidebands: 116 x 60 = 6960). Both tones repeat every 2400 samples at 48 kHz, so the
  exact DFT of one period is the expected answer: Test FX Clip 0.000% / 123.302% / 210.298% at -20 / -10 / 0 dBFS
  (over 100% is right: the strong 60 Hz pushes the small 7 kHz into the clip and chops it).
- Square, saw, triangle (Live sources, for the scope like Plugin Doctor's): PolyBLEP corners; square and saw still
  alias at about -40 dB at 1.1 kHz (and lose 0.12 dB at H3; a cleaner wave needs additive synthesis or oversampling
  on the audio thread), the triangle -57 dB. The Source menu says so; the harmonics view uses the sine.
- New generator kinds go at the END of SignalGenerator::Kind: the Source menu's item ids are the kind + 1.
- Live Delay slider (processor.liveDelay, -480 to +4800 samples): pairs each output sample with the input sample that
  much further back than the reported latency, for the curve and the scope (a plugin that hides its latency shows a
  loop that is not there; checked: hidden 100 samples, Delay +100 gives the exact line again).

## Noise response: what was learned (keep these rules)

- Response tab, "White noise" (Plugin Doctor's "Random"): uniform white noise (fixed seed) for 8 s at -40 and 0 dBFS
  peak; Welch with Hann pieces of 0.68 s, half overlapping, from 0.5 s in, lined up by the latency. Response =
  |sum cross| / sum input power over each 1/48-octave band; coherence = |cross|^2 / (input x output power).
- Pieces of 0.17 s smeared the response over +-12 Hz: the EQ's steep slope at 100 Hz read 0.32 dB off (now 0.038).
- Exact for a clipper without memory and uniform noise up to A: gain g = E[x f(x)] / E[x^2], coherence =
  g^2 E[x^2] / E[f(x)^2], the same at every frequency. Test FX Clip at 0 dBFS: -2.530 dB (exact -2.544),
  coherence 0.8111 (exact 0.8097); at -40 dBFS 12.041 dB, coherence 1. Single narrow low bands scatter up to about
  1 dB at coherence 0.81 (a fifth of the output looks like noise to the straight line); the mean is exact.
   Aliasing sweep checks use an exact fact: a tone whose period is a whole number of samples (48000 / 4800 = 10)
   repeats exactly, so even a hard clip's aliases land on its own harmonics (Clip: -87.5 dB at 4800, -126.8 at
   3000), while 4600 Hz reads -15 dB and its 11th harmonic folds to exactly 2600 Hz (-23.8 dB; 2700 Hz -121.5).

## Phase, group delay, impulse response: what was learned

- The sweep's two parts start the same time before their peaks (out at the latency), so out / in has the latency
  taken off. Phase per point = the angle of the least-squares ratio over its band (sum out x conj (in) / sum |in|^2).
  EQ: within 0.064 degrees of the exact filters (JUCE's getPhaseForFrequency), 30 Hz to 15 kHz.
- **Group delay is a slope, so it shows every small phase error.** Between neighbouring points it was 0.06 ms off
  at 190 Hz (points 2.7 Hz apart). Now: the turn across the point's own band added up bin by bin, and where the band
  is under 4 bins wide, the turn over 4 bins read between bins (whole bins drew steps). Within 0.0037 ms from 50 Hz,
  0.016 ms from 30 to 50 Hz; below about 40 Hz it wobbles (the 0.68 s window), and the graph says so.
- Impulse response: out / in per bin, held below 10 Hz, faded (raised cosine) from 20 kHz to half the rate, inverse
  FFT; shown from -2 ms to where 99.9% of the energy is out (5 to 300 ms). Matches the exact filters' impulse,
  band-limited the same way, to 0.000% of the peak.
- Plot: a NaN y leaves a gap in a line; the phase graph puts one where it wraps from +180 to -180.

## Measuring: what was learned (keep these rules)

- **Never call setRateAndBufferSizeDetails before preparing a hosted plugin.** JUCE's VST3 host skips
  prepareToPlay when the plugin is active and getBlockSize() already equals the new size; setting it first makes it
  skip always, so the plugin keeps buffers for the old (smaller) block: wrong numbers, then heap corruption. Its own
  prepareToPlay sets rate and block size. Check: "blocks of 256, then 1024 without releaseResources" (-15.3 dB and a
  crash with the bug).
- **A VST3 plugin is prepared on the message thread** (JUCE asserts it). So Measure prepares the plugin there
  (beginMeasuring: releaseResources, setNonRealtime (true), prepareToPlay), the background thread only plays the
  signals, and the processor's timer gives the plugin back on the message thread (endMeasuring).
  The releaseResources first matters when the measuring settings equal the live ones and for offline mode;
  Test FX behaves the same either way, so no check can see it.
- **Farina window:** the sweep starts at 10 Hz though results start at 20 Hz, is 6 s long, and the window is 0.68 s
  starting a quarter before the linear peak (H2's part is L ln 2 = 0.55 s earlier). With a 3 s sweep from 20 Hz and
  the window starting 64 samples before the peak, the EQ's low end was 0.45 dB off (the pulse rings before its
  peak at the band's low end). Now: within 0.005 dB above 30 Hz, 0.03 dB at 20-30 Hz, at 48 and 96 kHz.
  The response is the output's windowed part divided by the input's (both deconvolved the same way), so the FFT
  scale and the fades cancel.
- **Loop or line:** each falling sample against the rising half read between its two nearest samples. A sharp
  clip corner alone gives up to one sample step (1.3% at 4x, 50 Hz, 48 kHz), so a loop starts at 5%. (Averaging per
  input bin gave 1.5% for a pure clip: the steep slope inside a bin.)

- **EQ before or after the clipping** (splitEq): change = response at 0 dBFS minus at -40 dBFS. When the loud
  sweep clips hard, the clipper's fundamental is about the same at every frequency (describing function about
  4/pi x clip level / its input), so the pre-EQ is flattened away: before = -(change - change at 1 kHz), after =
  small-signal minus before. "Clips enough" = gain drops at least 3 dB (100 Hz to 5 kHz); "EQ before" = the change
  spreads at least 1 dB from 50 Hz to 3 kHz. Only up to 3 kHz: above that a loud sweep through a plugin without
  oversampling aliases and ripples the response by about +-0.5 dB (Test FX Clip alone: 3.8 dB spread to 10 kHz,
  0.58 dB to 3 kHz). Checked on EQ clip EQ: the guess is within 0.10 dB of the true filters from 100 Hz to 3 kHz
  (0.27 dB before the band average below). Where even the loud sweep does not clip (below 30 Hz there), "before"
  goes flat.
- **Points and precision (the user asked for less jagged graphs, 2026-11-30).** Responses (and H2/H3 by
  frequency): a point every 1/48 octave, each the energy of all FFT bins in its own band, out against in
  (bandGain); where a band holds fewer than 2 bins (low end) it reads between the two nearest. Level sweeps: 1 dB
  steps (67 levels; the 1 dB compression point came out -16.05 for the exact -16.05). Gate: the 2 dB scan, then
  the gap halved 7 times (threshold -56.992 for the exact -56.990). Spectra, steps, after loud and curve were
  already dense. H2 of a symmetric clip stays rough: it is leaked aliasing, i.e. noise, not too few points.
  Cost: the check program went from 22 to 53 s.

- **Memory times.** The gain over time is the 1 kHz part of 2 ms windows (2 periods: harmonics cancel), every
  0.5 ms. "At once" is the window 5 ms after a change: a plain EQ rings for a moment when a tone suddenly changes
  level (it read -1.3 dB in the first 2 ms, which looked like an attack). A time is from there to 63% of the rest of
  the change, so exp (-t / tau) reads exactly tau whatever the start (checked: Test FX compressor 9.99 ms for 10;
  release 197.3 ms, which is exactly what 200 ms gives when after 1 s it has not quite reached 0). Changes faster
  than about 3 ms count as "at once".
- **juce::Decibels::decibelsToGain gives exactly 0 at -100 dB and below** (its default "minus infinity"). Measure
  uses its own gainFor (pow 10). The gate test fed pure silence at -100 dBFS before that, and 0 / 0 read as 0 dB.

- **Floors of part 3's measures.** "Not harmonics" (aliasing) can not go below about -88 dB: the Blackman-Harris
  side lobes (-92 dB each) added up over thousands of bins (a plain EQ reads -88.4). H2/H3 from the sweep: a plugin
  that aliases leaks into the harmonic windows, more at high input frequencies (Test FX's hard clip: H2 that is not
  there reads -57 dB at 1 kHz, about -30 dB at 5 kHz). H3 there matches the steady sine within 0.1 dB (-9.74 / -9.64).
- Two tones 1 + 1.2 kHz repeat every 200 Hz, so at 48 kHz every product and alias lands on a 200 Hz grid and the
  exact DFT of 240 samples is the expected answer (IMD 51.01% both). 5 kHz at 48 kHz repeats every 48 samples.

## Model: what was learned (keep these rules)

- **The model:** EQ before (Measure's EQ-split guess, 0 dB at 1 kHz; flat when there is no EQ before) -> a curve
  with slope 1 at 0 -> EQ after (holds all the gain). The curve: x / (1 + |x|^knee)^(1 / knee) in clip levels, the
  + side clip x sqrt (asymmetry), the - side clip / sqrt (asymmetry). Knee about 2.7 is tanh (within 1.7% of the clip
  level); 100 (the top limit) is a hard clip. Three numbers: clip level (dBFS of a 1 kHz input peak), asymmetry,
  knee.
- **Fitted only to the level sweeps** (gain of the fundamental fully; THD and H2 a quarter, both floored at 0.1%):
  a rough search (clip level every 3 dB x 8 knees, every 3rd point), then the simplex twice. The responses at each
  sweep level are NOT used for the fit: they are the real test of the model (30 Hz to 5 kHz; above that aliasing).
- **With a sine in, the filters' phases do not matter:** the curve sees a sine of |pre (f)| x level, and harmonic k
  only gets |post (k f)|. So the model's numbers come from one period of the curve (128 points, harmonics by DFT),
  no time-domain filters. A response at level L = small-signal + fundamental gain of the curve at |pre| x L - the same
  at -40 dBFS (the -40 dBFS sweep may already bend a little; Test FX can not show that, it is linear there).
- Test FX: Clip -17.99 dBFS (true -18.06), EQ clip EQ -23.77 (true -23.89 = -18.06 - the EQ's +5.85 dB at 1 kHz), knee
  at the top limit, asymmetry 0.00; responses off by 0.10 dB RMS (worst -0.77 dB at 30 Hz where the EQ split goes
  flat). The small rest: the plugin clips sampled (no oversampling), the model is continuous. Compressor: 8 dB RMS
  off (it is not a curve: memory). Bias shift: knee 2.2, + side 3.7 dB higher.
- Breaks tried, each FAILs: no EQ before (EQ clip EQ clips at -16.3, 3.1 dB RMS off), knee fixed at 2.7, no
  asymmetry (bias shift), "always clips" (EQ alone), model = measured (compressor 0.00 dB off). The -40 dBFS
  correction can not be seen by any check (Test FX is linear at -40).
- Points above the noise (+20 dB) and above a gate (+10 dB) only. Near a gate at 100 Hz the THD still misses (the
  1 ms gate chatters on a 100 Hz sine).

## The custom-amp preset: what was learned (keep these rules)

- custom-amp (read only, never changed from here) runs `eq` and `gain` blocks oversampled (8x at 48 kHz) and allows
  an `ir` block only at the end. So: EQ before -> `eq` block of filter bands (fitted), curve -> `gain` block, EQ
  after -> `ir` block (a minimum-phase WAV next to the preset, at the measuring rate, 16384 samples, the drive
  taken back off). `auto_level: false` (else custom-amp changes the level), `coupling_nf: 0` (else a 7.2 Hz
  input capacitor). Its gain block's own 10 Hz DC high-pass stays (can not be turned off).
- Its `custom` curve is the model's curve family exactly: x / (1 + |x / level|^p)^(1 / p), p = 2^(3 (1 - softness)),
  so p goes 1 to 8 only; a symmetric knee of 30 or more becomes the `hard` curve (exact). The drive brings the clip
  level to 1. Checked: bias shift's curve 0.00000000 clip levels off.
- Bands: the cookbook filters' analog forms (custom-amp runs them at 384 kHz). Fitted from 100 Hz to 3 kHz only
  (below, the EQ split goes flat where even the loud sweep does not clip hard: from 50 Hz the bands copied that dip).
  One band at a time picks greedily and told a bad story (4 bands for a high-pass and a peak), so every kind goes
  first once and the fewest bands win: a band must help 0.05 dB RMS and counts 0.05 dB (the split is only good to
  about 0.1 dB). EQ clip EQ: highpass1 223 Hz, peak 1003 Hz +5.5 dB q 1.13, peak 2.7 kHz -0.4 dB (true 200 Hz,
  1 kHz +6 dB q 1), within 0.16 dB of the true EQ. The checks work the bands out with custom-amp's DIGITAL formulas.
- The whole chain at small signals (bands + level + drive + the IR's own DFT) is within 0.003 dB of the measured
  response, 30 Hz to 15 kHz.
- Manual A/B (2026-12-01, custom-amp's `EngineTest render` on the exported Test FX EQ clip EQ preset, sines at 100 Hz,
  1 kHz, 3 kHz from -40 to 0 dBFS, against Test FX worked out exactly in Python in the scratchpad): the fundamental
  within 0.26 dB everywhere (worst 100 Hz at 0 dBFS), THD close (100 Hz -10 dBFS: 3.9% against 5.3%, near the
  clip point, where the fitted high-pass's 223 Hz against the true 200 Hz drives a little less).

## Drawing: what was learned

- The page under the top bar is at least 1200 px wide (or as wide as the hosted plugin's own window): with 15 results
  tabs, at 980 px JUCE squeezed their names ("Respons", "Number").
- **Window size (the user, 2026-12-04: a big plugin made the window bigger than the screen, and it could not be
  made smaller again).** The window is resizable (600 x 300 and up, a corner to drag), opens at its last size or
  1400 x 900, cut to the screen less 20 x 70. Only the user changes it: a plugin's window or the Measure panel never
  make it grow; under the fixed top bar a Viewport scrolls the page (chain rows, plugin window, panel), and the open
  panel gets all the room below the plugin. The Size box sets the PAGE, not the window (the user, 2026-12-04: "I want
  to see things bigger", and a window bigger than the screen can not be scrolled: its scroll bars are off screen):
  Small 1200 x 750 (a new window; in most windows it just fills the view), Medium 1600 x 1000, Large 2400 x 1500,
  never smaller than the view. Window size and page size are kept in the processor and the project.
- **Tooltips need a juce::TooltipWindow** (the editor has one): without it setTooltip shows nothing, which is how the
  first four tooltips went unseen until 2026-12-04. Every button, box, slider and results tab has one (checked).
- **The manual is README.md** (the user, 2026-12-04: "it is really difficult to understand how to use it"), with
  pictures of Test FX in docs/images (made with --pictures). Change it together with the UI. The release notes
  link to it.
- Plot takes the mouse wheel only over its axes; inside the graph it passes the wheel on, so the page scrolls.
- **juce::Viewport::isVerticalScrollBarShown() only says a scroll bar is ALLOWED** (always true by default), not that
  it shows: checks use getVerticalScrollBar().isVisible().
- **juce's setResizeLimits resizes the editor at once** (setBoundsConstrained: 0 x 0 becomes the smallest size) and so
  calls resized(): read anything resized() overwrites before calling it.
- **A hosted plugin's window is a native child window: it draws over everything JUCE paints there** (scroll bars, the
  top bar) and JUCE does not cut it at a Viewport's edge. `NativeClip` cuts it (SetWindowRgn) to the part in the
  view, after every layout and scroll and once the window is on the screen. The mouse wheel over the plugin goes to
  the plugin. A hosted plugin only makes its native window when shown, so the check shows Inspector's window for a
  moment at -10000, -10000.

- **juce::Path::isEmpty() is true for a path that only has its start point.** "if (path.isEmpty()) start else
  lineTo" starts a new path at every point and draws nothing. Use a `started` flag. (This hid the live spectrum
  from step 4 until step 6's picture checks.)
- Pictures are checked: a Plot or the LiveView is drawn into an image (createComponentSnapshot) and the checks look
  for the line's colour where the axes put the measured values. The axes are also checked on their own (top of the
  range at the top edge, 1 kHz at its log position): checking the line only against the plot's own xFor/yFor can
  not see a wrong axis.
