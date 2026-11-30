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
} // namespace measure
