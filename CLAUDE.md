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
  plugin code "Insp" (never change it). `PluginProcessor` (hosting, state), `PluginEditor` (window), `LiveTap`
  (ring buffer: audio thread writes input before and output after the plugin, channel 1 only, lined up by the
  plugin's latency), `LiveView` (curve, spectra or scope, levels), `Analysis` (spectrum, sine level, peak, RMS; no GUI),
  `Measure` (the offline measurements; no GUI), `Model` (the fit after measuring: EQ before -> clipping curve -> EQ
  after, and its error; no GUI), `CustomAmp` (the model as a custom-amp preset + IR, saved with the report; no GUI),
  `MeasurePanel` (Measure's settings, progress, results, Save report),
  `ResultsView` (tabs: Response, Phase, Levels, EQ split, Gain, THD, Harmonics, H2/H3, Spectra, Curve, Memory, Model,
  Numbers; `plots::` fills a graph from results),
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
- Every check must FAIL when the thing it tests is switched off. Try that once for each new check.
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

- The window is at least 1200 px wide (or as wide as the hosted plugin's own window): with 15 results tabs, at 980 px
  JUCE squeezed their names ("Respons", "Number").

- **juce::Path::isEmpty() is true for a path that only has its start point.** "if (path.isEmpty()) start else
  lineTo" starts a new path at every point and draws nothing. Use a `started` flag. (This hid the live spectrum
  from step 4 until step 6's picture checks.)
- Pictures are checked: a Plot or the LiveView is drawn into an image (createComponentSnapshot) and the checks look
  for the line's colour where the axes put the measured values. The axes are also checked on their own (top of the
  range at the top edge, 1 kHz at its log position): checking the line only against the plot's own xFor/yFor can
  not see a wrong axis.
