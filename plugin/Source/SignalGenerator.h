#pragma once

#include <juce_audio_formats/juce_audio_formats.h>

#include <atomic>
#include <cstdint>
#include <memory>

// Live mode's own test signals. While one is chosen it replaces the input (the guitar), so you can hear and see what
// the plugin does with a known signal while you turn its knobs.
class SignalGenerator
{
public:
    // New kinds go at the end (the Source menu uses these numbers).
    enum class Kind { input = 0, sine, twoTones, ramp, bursts, file, smpte, square, saw, triangle };

    // Any thread: what to play. The audio thread reads these at each block.
    std::atomic<Kind> kind { Kind::input };
    std::atomic<double> hz { 1000.0 }, hz2 { 1200.0 };
    std::atomic<double> levelDb { -20.0 };    // the peak level in dBFS (two tones: both together)
    std::atomic<double> fileGainDb { 0.0 };   // the DI file's gain

    // Ramp: a sine from -60 dBFS up to the level in rampSeconds, then down again in rampSeconds.
    static constexpr double rampSeconds = 3.0, rampLowDb = -60.0;
    // Bursts: burstSeconds at the level, then burstDropDb softer until the next burst, every burstPeriod seconds.
    static constexpr double burstSeconds = 0.2, burstPeriod = 1.0, burstDropDb = 30.0;
    // SMPTE: 60 Hz at 4/5 of the level and 7 kHz at 1/5 (12 dB down), for intermodulation.
    // Square and saw: corners softened over one sample on each side (PolyBLEP); they still alias at about -40 dB
    // (1.1 kHz at 48 kHz), fine for the scope they are for (use the sine for harmonics). Triangle as it is (its
    // harmonics fall 12 dB per octave: -57 dB). All at Freq, peak = the level.
    static constexpr double smpteLowHz = 60.0, smpteHighHz = 7000.0;

    // Message thread: loads a sound file (its first channel) to play in a loop. Returns an error text, or "".
    juce::String loadFile (const juce::File& file);
    juce::File getFile() const;

    // Audio thread. ---------------------------------------------------------
    void prepare (double sampleRate) noexcept;

    // Writes n samples of the chosen signal; false (nothing written) when the input is chosen. A newly chosen
    // signal starts from its beginning.
    bool render (float* out, int n) noexcept;

private:
    struct Sound
    {
        juce::AudioBuffer<float> samples;
        double sampleRate = 48000.0;
        juce::File file;
    };

    double rate = 48000.0, phase = 0.0, phase2 = 0.0, filePos = 0.0;
    int64_t samplesDone = 0;
    Kind lastKind = Kind::input;

    // The audio thread only tries this lock (silence for one block if it is busy); the message thread holds it only
    // while it swaps the pointer, and deletes the old sound itself.
    mutable juce::SpinLock soundLock;
    std::unique_ptr<Sound> sound;
};
