#pragma once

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
};

struct LevelSweep
{
    double hz = 0.0;
    std::vector<LevelPoint> points;            // -60 to +6 dBFS in 2 dB steps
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

    // Latency: a click at -20 dBFS; the output's biggest sample. Everything after this is lined up with it.
    int reportedLatency = 0, measuredLatency = 0;
    bool latencyFound = false;

    // Small-signal frequency response: an exponential sine sweep (Farina's method) at -40 dBFS.
    // 1/24 octave points from 20 Hz. The output's linear part only: the harmonics are separated out.
    std::vector<double> responseHz, responseDb;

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

    // Input-to-output curve: 2 periods of a 50 Hz sine at 0 dBFS, lined up by the latency.
    std::vector<float> curveIn, curveOut;
    // The biggest gap between the falling and the rising half, / output peak. Up to about one sample step
    // (1.3% for a hard clip at 4x, 50 Hz, 48 kHz) is only the sampling at a sharp corner, so a loop starts at 5%.
    double loopWidth = 0.0;
    bool isLoop() const                        { return loopWidth > 0.05; }

    juce::String summary() const;
};

// Runs every measurement on this plugin, which nothing else may use meanwhile. The caller prepares the plugin at the
// settings' rate and block size first (on the message thread: VST3 wants that). progress (0 to 1) is called often;
// when it returns false, the measuring stops and the results say "cancelled".
Results run (juce::AudioProcessor& plugin, const Settings& settings, const std::function<bool (double)>& progress);

// The level sweep's input levels and frequencies.
std::vector<double> levelSweepDbs();
inline const std::vector<double> levelSweepHz { 100.0, 1000.0, 3000.0 };

// The response sweep's levels, dBFS peak. -40 is the small-signal one; the last (loudest) one is used for the EQ split.
inline const std::vector<double> responseLevelsDb { -60.0, -40.0, -20.0, -10.0, 0.0 };
} // namespace measure
