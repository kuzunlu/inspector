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
    const auto step = twoPi * (k == Kind::smpte ? smpteLowHz : hz.load()) / rate;
    const auto step2 = twoPi * (k == Kind::smpte ? smpteHighHz : hz2.load()) / rate;
    const auto dt = step / twoPi;  // one sample, as a share of a period

    // The step that a jump in a wave needs, spread over the sample on each side of it (t: where in the period).
    const auto polyBlep = [dt] (double t)
    {
        if (t < dt)
        {
            const auto x = t / dt;
            return x + x - x * x - 1.0;
        }

        if (t > 1.0 - dt)
        {
            const auto x = (t - 1.0) / dt;
            return x * x + x + x + 1.0;
        }

        return 0.0;
    };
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

            case Kind::smpte:
                x = 0.8 * x + 0.2 * std::sin (phase2);
                break;

            case Kind::square:
            {
                const auto t = phase / twoPi;
                x = (t < 0.5 ? 1.0 : -1.0) + polyBlep (t) - polyBlep (std::fmod (t + 0.5, 1.0));
                break;
            }

            case Kind::saw:
            {
                const auto t = std::fmod (phase / twoPi + 0.5, 1.0);  // through 0 going up at the start, like the sine
                x = 2.0 * t - 1.0 - polyBlep (t);
                break;
            }

            case Kind::triangle:
                x = 1.0 - 4.0 * std::abs (std::fmod (phase / twoPi + 0.25, 1.0) - 0.5);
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
