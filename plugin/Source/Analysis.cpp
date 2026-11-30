#include "Analysis.h"

#include <juce_dsp/juce_dsp.h>

#include <cmath>

namespace analysis
{
Spectrum spectrum (const float* x, int n, double sampleRate)
{
    jassert (juce::isPowerOfTwo (n) && n >= 256);
    const auto order = juce::roundToInt (std::log2 (n));
    juce::dsp::FFT fft (order);
    std::vector<float> data ((size_t) (2 * n), 0.0f);
    double windowSum = 0.0, windowSquares = 0.0;

    for (int i = 0; i < n; ++i)
    {
        const double a = juce::MathConstants<double>::twoPi * i / (n - 1);
        const double w = 0.35875 - 0.48829 * std::cos (a) + 0.14128 * std::cos (2 * a) - 0.01168 * std::cos (3 * a);
        data[(size_t) i] = (float) (x[i] * w);
        windowSum += w;
        windowSquares += w * w;
    }

    fft.performFrequencyOnlyForwardTransform (data.data(), true);

    Spectrum s;
    s.binHz = sampleRate / n;
    s.noiseBandwidthBins = n * windowSquares / (windowSum * windowSum);
    s.amplitude.resize ((size_t) (n / 2 + 1));

    for (size_t b = 0; b < s.amplitude.size(); ++b)
        s.amplitude[b] = (float) (2.0 * data[b] / windowSum);

    return s;
}

double sineAmplitude (const Spectrum& s, double hz)
{
    const auto centre = juce::roundToInt (hz / s.binHz);
    const auto last = (int) s.amplitude.size() - 1;
    double power = 0.0;

    for (int b = std::max (0, centre - 5); b <= std::min (last, centre + 5); ++b)
        power += (double) s.amplitude[(size_t) b] * s.amplitude[(size_t) b];

    return std::sqrt (power / s.noiseBandwidthBins);
}

double peak (const float* x, int n)
{
    double p = 0.0;

    for (int i = 0; i < n; ++i)
        p = std::max (p, (double) std::abs (x[i]));

    return p;
}

double rms (const float* x, int n)
{
    double sum = 0.0;

    for (int i = 0; i < n; ++i)
        sum += (double) x[i] * x[i];

    return n > 0 ? std::sqrt (sum / n) : 0.0;
}

double toDb (double value)
{
    return 20.0 * std::log10 (std::max (value, 1e-10));
}
} // namespace analysis
