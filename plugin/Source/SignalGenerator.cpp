#include "SignalGenerator.h"

#include <cmath>

namespace
{
constexpr double twoPi = juce::MathConstants<double>::twoPi;

double gainFor (double db)
{
    return std::pow (10.0, db / 20.0);
}
} // namespace

juce::String SignalGenerator::loadFile (const juce::File& file)
{
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    const std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));

    if (reader == nullptr)
        return "Can not read " + file.getFileName() + " (WAV, AIFF or FLAC)";

    // Up to 10 minutes: enough for any riff.
    const auto length = (int) std::min (reader->lengthInSamples, (juce::int64) (600.0 * reader->sampleRate));

    if (length <= 0)
        return file.getFileName() + " is empty";

    auto newSound = std::make_unique<Sound>();
    newSound->samples.setSize (1, length);
    newSound->sampleRate = reader->sampleRate;
    newSound->file = file;
    reader->read (&newSound->samples, 0, length, 0, true, false);

    {
        const juce::SpinLock::ScopedLockType lock (soundLock);
        std::swap (sound, newSound);
    }

    return {};  // the old sound (now in newSound) is deleted here, on the message thread
}

juce::File SignalGenerator::getFile() const
{
    const juce::SpinLock::ScopedLockType lock (soundLock);
    return sound != nullptr ? sound->file : juce::File();
}

void SignalGenerator::prepare (double sampleRate) noexcept
{
    rate = sampleRate;
    lastKind = Kind::input;  // start the signal again
}

bool SignalGenerator::render (float* out, int n) noexcept
{
    const auto k = kind.load();

    if (k != lastKind)
    {
        phase = phase2 = filePos = 0.0;
        samplesDone = 0;
        lastKind = k;
    }

    if (k == Kind::input)
        return false;

    if (k == Kind::file)
    {
        const juce::SpinLock::ScopedTryLockType lock (soundLock);

        if (! lock.isLocked() || sound == nullptr)
        {
            std::fill (out, out + n, 0.0f);
            return true;
        }

        // Read between samples (straight line), at the file's own rate, in a loop.
        const auto gain = gainFor (fileGainDb.load());
        const auto* data = sound->samples.getReadPointer (0);
        const auto length = sound->samples.getNumSamples();
        const auto speed = sound->sampleRate / rate;

        for (int i = 0; i < n; ++i)
        {
            const auto index = (int) filePos;
            const auto fraction = filePos - index;
            const auto next = index + 1 < length ? index + 1 : 0;
            out[i] = (float) (gain * (data[index] + fraction * (data[next] - data[index])));
            filePos += speed;

            if (filePos >= length)
                filePos -= length;
        }

        return true;
    }

    const auto level = levelDb.load();
    const auto amplitude = gainFor (level);
    const auto step = twoPi * hz.load() / rate, step2 = twoPi * hz2.load() / rate;
    const auto rampSamples = (int64_t) std::llround (rampSeconds * rate);
    const auto burstSamples = (int64_t) std::llround (burstSeconds * rate);
    const auto burstPeriodSamples = (int64_t) std::llround (burstPeriod * rate);

    for (int i = 0; i < n; ++i)
    {
        auto a = amplitude;
        auto x = std::sin (phase);

        switch (k)
        {
            case Kind::twoTones:
                x = 0.5 * (x + std::sin (phase2));
                break;

            case Kind::ramp:
            {
                // Up in dB in rampSeconds, then down again.
                const auto t = samplesDone % (2 * rampSamples);
                const auto fraction = t < rampSamples ? (double) t / (double) rampSamples
                                                      : 2.0 - (double) t / (double) rampSamples;
                a = gainFor (rampLowDb + fraction * (level - rampLowDb));
                break;
            }

            case Kind::bursts:
                if (samplesDone % burstPeriodSamples >= burstSamples)
                    a = amplitude * gainFor (-burstDropDb);
                break;

            case Kind::input:
            case Kind::sine:
            case Kind::file:
                break;
        }

        out[i] = (float) (a * x);
        phase += step;
        phase2 += step2;

        if (phase >= twoPi)
            phase -= twoPi;

        if (phase2 >= twoPi)
            phase2 -= twoPi;

        ++samplesDone;
    }

    return true;
}
