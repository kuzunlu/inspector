#pragma once

#include "Model.h"

#include <juce_audio_processors/juce_audio_processors.h>

#include <functional>
#include <optional>
#include <vector>

// Offline measurements: known test signals through the plugin, block by block on one thread, at a chosen sample rate
// and block size. The plugin is reset before each measurement, so the same plugin settings always give exactly the
// same numbers. Mono: the signal goes into every plugin input; output channel 1 is measured.
namespace measure
{
struct Settings
{
    double sampleRate = 48000.0;
    int blockSize = 512;
    // Only the click and the -40 dBFS sweep (response, phase, impulse, stereo), for "Repeat quickly": the graphs follow
    // the plugin's knobs. Everything else stays empty.
    bool quick = false;

    // Dynamics (settable, like Plugin Doctor's). Steps: stepLowDb for stepLowSeconds, stepHighDb for stepHighSeconds,
    // then stepLowDb again for stepBackSeconds (each at least 0.2 s). Level sweeps: every 1 dB from sweepFromDb (at
    // most -40: the small-signal gain is read there) to sweepToDb.
    double stepLowDb = -40.0, stepHighDb = -10.0;
    double stepLowSeconds = 0.5, stepHighSeconds = 0.5, stepBackSeconds = 1.0;
    int sweepFromDb = -60, sweepToDb = 6;

    // Speed: 0 = as fast as the plugin goes, told it runs offline (setNonRealtime), like a DAW's offline render.
    // 1 = real time, 2 or 4 = that many times real time: the blocks are paced by the clock, and the plugin is told it
    // runs in real time (some plugins misbehave fed fast, or sound different offline).
    double speed = 0.0;
};

// One sine level of a level sweep.
struct LevelPoint
{
    double inDb = 0.0;                 // the input sine's peak level, dBFS
    double outDb = 0.0;                // the output's fundamental, peak level in dBFS
    double gainDb = 0.0;               // fundamental out against in
    double thdPercent = 0.0;           // H2 to H9 (those below 20 kHz) against the fundamental
    std::vector<double> harmonicsDb;   // H2, H3, ... against the fundamental
    double evenOddDb = 0.0;            // power of the even harmonics against the odd ones (H3, H5...)
    // Stereo: the same for output channel 2 (right; channel 1 again for a plugin with one output), for mid
    // (L + R) / 2 and for side (L - R) / 2: the fundamental's gain against the input, and THD (H2 to H9).
    double rightGainDb = 0.0, midGainDb = 0.0, sideGainDb = -200.0;
    double rightThdPercent = 0.0, midThdPercent = 0.0, sideThdPercent = 0.0;
};

struct LevelSweep
{
    double hz = 0.0;
    std::vector<LevelPoint> points;            // -60 to +6 dBFS in 1 dB steps
    double smallSignalGainDb = 0.0;            // the gain at -40 dBFS
    std::optional<double> compressionInDb;     // input level where the gain is 1 dB below the small-signal gain
    std::optional<double> thdOnePercentInDb;   // input level where THD reaches 1%
};

struct Results
{
    juce::String pluginName, error;
    Settings settings;
    juce::Time when;
    bool cancelled = false;

    // Latency: a click at -20 dBFS; where the output starts (the first sample at 10% of its peak or more: a filter
    // moves the peak later, not the start). Everything after this is lined up with it.
    int reportedLatency = 0, measuredLatency = 0;
    bool latencyFound = false;

    // Small-signal frequency response: an exponential sine sweep (Farina's method) at -40 dBFS.
    // 1/48 octave points from 20 Hz, each the energy of its own band. The output's linear part only: the harmonics
    // are separated out.
    std::vector<double> responseHz, responseDb;

    // Noise response (Plugin Doctor's "Random"): uniform white noise for noiseSeconds at each of noiseLevelsDb (peak).
    // Averaged over many windowed pieces (Welch): response = |cross spectrum| / input spectrum, the best straight
    // line through what comes out (for a filter the same as the sweep; for a clipper less gain); coherence =
    // |cross|^2 / (input x output spectrum), 0 to 1: how much of the output that straight line explains (1 = linear).
    // Both on responseHz, each the sum over the point's band.
    struct NoiseResponse
    {
        double levelDb = 0.0;
        std::vector<double> db, coherence;
    };

    std::vector<NoiseResponse> noiseResponses;

    // From the same sweep, after the latency (the plugin's pure delay taken off): the phase (degrees, -180 to 180)
    // and the group delay (ms: how late each frequency comes out) on responseHz, and the impulse response (the
    // linear part, band-limited to the sweep's 10 Hz to 20 kHz) from 2 ms before the latency on.
    std::vector<double> phaseDeg, groupDelayMs;
    std::vector<double> impulseMs, impulse;

    // Stereo, from the same -40 dBFS sweep (the same signal into every input): the response of output channel 2
    // (right), of mid = (left + right) / 2 and of side = (left - right) / 2, on responseHz. A plugin with one output
    // channel counts as mono: right = left.
    bool stereoOut = false;
    std::vector<double> rightDb, midDb, sideDb;

    // The same sweep at every level of responseLevelsDb, on responseHz.
    struct LevelResponse
    {
        double levelDb = 0.0;
        std::vector<double> db;
    };

    std::vector<LevelResponse> levelResponses;

    // Where the EQ sits: how the response's shape changes from the -40 dBFS sweep to the loudest one.
    double loudCompressionDb = 0.0;  // how much less gain the loudest sweep gets, on average (100 Hz to 5 kHz)
    double eqChangeDb = 0.0;         // how much the shape changes: biggest minus smallest change, 50 Hz to 3 kHz
    // A GUESS, best where the loudest sweep clips hard: the EQ before the clipping (0 dB at 1 kHz) and after it.
    std::vector<double> preEqDb, postEqDb;
    bool clipsEnoughToSplit() const   { return loudCompressionDb >= 3.0; }
    bool hasEqBeforeClipping() const  { return clipsEnoughToSplit() && eqChangeDb >= 1.0; }

    std::vector<LevelSweep> levelSweeps;       // 100 Hz, 1 kHz, 3 kHz

    // A line on a frequency axis: a spectrum to show, or a response.
    struct Line
    {
        std::vector<double> hz, db;
    };

    // Harmonic responses from the same sweeps: H2 to H7 made by each input frequency, against its fundamental, dB.
    // (Harmonic k of a log sweep is the sweep itself, L ln k seconds early, so its part of the deconvolution read at
    // k x f is the harmonic that input frequency f makes.) Input frequencies from 30 Hz up to 20 kHz / k. THD: those
    // that fit below 20 kHz added up (as power), from 30 Hz to 10 kHz, in dB (20 log10 of the ratio).
    struct HarmonicResponse
    {
        double levelDb = 0.0;
        std::vector<Line> orders;  // [0] = H2 ... [5] = H7
        Line thd;
    };

    std::vector<HarmonicResponse> harmonicResponses;  // one per sweep level

    // Intermodulation: two tones (intermodHz), each at half the level, at each of intermodLevelsDb (peak of both).
    // Products m f1 + n f2 of order 2 to 5 below 20 kHz; levels against one tone (the mean of the two).
    struct Intermod
    {
        double levelDb = 0.0;
        double imdPercent = 0.0;                   // all products together, against the two tones together
        double differenceDb = 0.0;                 // f2 - f1
        double lowDb = 0.0, highDb = 0.0;          // 2 f1 - f2 and 2 f2 - f1: next to the tones, the easiest to hear
        Line spectrum;                             // the output, to show
    };

    std::vector<Intermod> intermod;

    // SMPTE intermodulation: 60 Hz and 7 kHz at 4:1 (the high one 12 dB down), the peak of both at each of
    // intermodLevelsDb. IMD: the sidebands 7 kHz +- n x 60 Hz (n = 1 to 10) added up as power, against the 7 kHz tone.
    // A long FFT (0.68 s, bins of 1.5 Hz at 48 kHz): 60 Hz's own harmonics sit only 20 Hz from the sidebands
    // (116 x 60 = 6960 Hz, next to 6940).
    struct Smpte
    {
        double levelDb = 0.0, imdPercent = 0.0;
        Line spectrum;  // 7 kHz +- 600 Hz, every bin (dBFS)
    };

    std::vector<Smpte> smpte;

    // Aliasing: a sine at aliasingHz, 0 dBFS. Everything from 20 Hz to 20 kHz that is not one of its harmonics,
    // against the fundamental (in a plugin that is not noisy, this is aliasing: harmonics above half the sample
    // rate folding back down).
    double aliasingDb = -200.0;
    double aliasingPeakHz = 0.0, aliasingPeakDb = -200.0;  // the strongest of them
    Line aliasingSpectrum;

    // Aliasing sweep: the same, for a sine at 0 dBFS at every aliasingSweepStepHz from that up to 20 kHz. For each
    // tone: everything that is not a harmonic (dB against the fundamental), and the output's spectrum against the
    // fundamental (dB, bins of binHz from 0 Hz, up to half the rate), for the spectrogram.
    struct AliasingSweep
    {
        std::vector<double> inHz, notHarmonicsDb;
        std::vector<std::vector<float>> spectraDb;
        double binHz = 0.0;
    };

    AliasingSweep aliasingSweep;

    // Noise floor: silence in. The output's RMS (dBFS) and its strongest line (hum shows here).
    double noiseRmsDb = -200.0;
    double noisePeakHz = 0.0, noisePeakDb = -200.0;
    Line noiseSpectrum;

    // Memory: how the plugin changes over time. A 1 kHz tone; its gain is read in windows of 2 periods (2 ms), every
    // 0.5 ms. The window 5 ms after a level change is the "at once" value (a plain filter's ringing has died away by
    // then); a time is from there to 63% of the rest of the change (1 - 1/e), so a change like exp (-t / tau) reads
    // exactly tau. Changes faster than about 3 ms count as "at once".
    struct Track
    {
        std::vector<double> seconds, db;
    };

    // Steps (Settings: by default -40 dBFS for 0.5 s, -10 dBFS for 0.5 s, -40 dBFS for 1 s). Gain against the quiet
    // gain before the step.
    Track steps;
    double stepUpInstantDb = 0.0, stepUpSettledDb = 0.0;      // just after the step up; at the end of the loud part
    double stepDownInstantDb = 0.0, stepDownSettledDb = 0.0;  // just after the step down; at the end
    std::optional<double> attackMs, releaseMs;                // only when the gain moves 0.5 dB or more after the step

    // After loud: the soft tone (-30 dBFS) alone, and right after 1 s at 0 dBFS. Its gain against when alone.
    Track afterLoud;
    double afterLoudChangeDb = 0.0;                           // just after the loud part
    double aloneThdPercent = 0.0, afterLoudThdPercent = 0.0;  // THD alone, and at 5 ms after the loud part (2 ms)
    std::optional<double> recoveryMs;                         // only when the change is 0.1 dB or more

    // Gate: 1 kHz from -100 to -30 dBFS in 2 dB steps; gain against the gain at -30 dBFS. Where it closes, the gap
    // between the two levels is halved 7 times (to about 0.02 dB); those levels are in the lists too.
    std::vector<double> gateLevelsDb, gateGainDb;
    std::optional<double> gateClosedAtDb, gateOpenAtDb;       // the last 2 dB step 20 dB down, and the next one up
    std::optional<double> gateThresholdDb;                    // the level where it closes, to about 0.02 dB

    // Input-to-output curve: 2 periods of a 50 Hz sine at 0 dBFS, lined up by the latency.
    std::vector<float> curveIn, curveOut;
    // The biggest gap between the falling and the rising half, / output peak. Up to about one sample step
    // (1.3% for a hard clip at 4x, 50 Hz, 48 kHz) is only the sampling at a sharp corner, so a loop starts at 5%.
    double loopWidth = 0.0;
    bool isLoop() const                        { return loopWidth > 0.05; }

    // CPU: a 1 kHz tone at -20 dBFS, 1 s at each block size (performanceSizes: the powers of 2 from 32 and 1.5 times
    // them, 48, 96, 192 ..., where some plugins are slower) up to the measuring block size (the plugin is
    // prepared for that one; a host may always send fewer samples), each processBlock timed on this PC. The median
    // and the worst time per block (microseconds), and both as a share of the block's own time (100% = no time left).
    struct Performance
    {
        int blockSize = 0;
        double medianUs = 0.0, worstUs = 0.0, percent = 0.0, worstPercent = 0.0;
    };

    std::vector<Performance> performance;

    // The model fitted to all of the above (EQ before -> clipping curve -> EQ after), and how far off it is.
    model::Fit model;

    juce::String summary() const;
};

// Runs every measurement on this plugin, which nothing else may use meanwhile. The caller prepares the plugin at the
// settings' rate and block size first (on the message thread: VST3 wants that). progress (0 to 1) is called often;
// when it returns false, the measuring stops and the results say "cancelled".
Results run (juce::AudioProcessor& plugin, const Settings& settings, const std::function<bool (double)>& progress);

// The level sweep's input levels and frequencies.
std::vector<double> levelSweepDbs (const Settings& settings = {});

// The CPU test's block sizes: 32, 48, 64, 96, 128 ... up to the measuring block size.
std::vector<int> performanceSizes (int blockSize);
inline const std::vector<double> levelSweepHz { 100.0, 1000.0, 3000.0 };

// The intermodulation tones and levels, and the aliasing tone (at 48, 44.1 and 96 kHz its aliases do not land on
// its own harmonics).
inline constexpr double intermodHz1 = 1000.0, intermodHz2 = 1200.0;
inline const std::vector<double> intermodLevelsDb { -20.0, -10.0, 0.0 };
inline constexpr double aliasingHz = 5000.0;
inline constexpr double aliasingSweepStepHz = 100.0;

// The memory tests' tone, and the gate test's levels (-100 to -30 dBFS in 2 dB steps).
inline constexpr double memoryHz = 1000.0;
std::vector<double> gateLevels();

// The response sweep's levels, dBFS peak. -40 is the small-signal one; the last (loudest) one is used for the EQ split.
inline const std::vector<double> responseLevelsDb { -60.0, -40.0, -20.0, -10.0, 0.0 };
inline constexpr int sweepHarmonics = 7;  // the harmonic responses go up to H7
inline const std::vector<double> noiseLevelsDb { -40.0, 0.0 };
inline constexpr double noiseSeconds = 8.0;
} // namespace measure
