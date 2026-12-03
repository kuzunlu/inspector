#include "Measure.h"

#include "Analysis.h"
#include "SignalGenerator.h"

#include <juce_dsp/juce_dsp.h>

#include <algorithm>
#include <numeric>
#include <cmath>
#include <complex>

namespace measure
{
namespace
{
constexpr double twoPi = juce::MathConstants<double>::twoPi;

struct Cancelled {};

// dB to a gain. (Not juce::Decibels::decibelsToGain: it gives exactly 0 at -100 dB and below.)
double gainFor (double db)
{
    return std::pow (10.0, db / 20.0);
}

// Plays signals through the plugin block by block, and keeps the progress.
class Player
{
public:
    Player (juce::AudioProcessor& p, const Settings& s, const std::function<bool (double)>& progressToUse, double totalSeconds)
        : plugin (p), settings (s), progress (progressToUse),
          totalSamples (totalSeconds * s.sampleRate), started (juce::Time::getMillisecondCounterHiRes()),
          buffer (std::max ({ p.getTotalNumInputChannels(), p.getTotalNumOutputChannels(), 1 }), s.blockSize)
    {
    }

    // The plugin's output (channel 1) for this input, the same length. The plugin is reset first. Channel 2 is kept
    // too (right(); channel 1 again for a plugin with one output).
    std::vector<float> play (const std::vector<float>& x)
    {
        plugin.reset();
        std::vector<float> y (x.size());
        lastRight.assign (x.size(), 0.0f);
        const auto ins = plugin.getTotalNumInputChannels();
        const auto outs = plugin.getTotalNumOutputChannels();

        for (size_t start = 0; start < x.size(); start += (size_t) settings.blockSize)
        {
            const auto n = (int) std::min ((size_t) settings.blockSize, x.size() - start);
            juce::AudioBuffer<float> work (buffer.getArrayOfWritePointers(), buffer.getNumChannels(), n);

            for (int ch = 0; ch < work.getNumChannels(); ++ch)
            {
                if (ch < ins)
                    work.copyFrom (ch, 0, x.data() + start, n);
                else
                    work.clear (ch, 0, n);
            }

            midi.clear();
            plugin.processBlock (work, midi);
            pace (n);

            if (outs > 0)
                std::copy (work.getReadPointer (0), work.getReadPointer (0) + n, y.data() + start);

            if (outs > 0)
                std::copy (work.getReadPointer (outs > 1 ? 1 : 0), work.getReadPointer (outs > 1 ? 1 : 0) + n,
                           lastRight.data() + start);

            done += n;

            if (progress != nullptr && ! progress (std::min (1.0, done / totalSamples)))
                throw Cancelled();
        }

        return y;
    }

    const std::vector<float>& right() const  { return lastRight; }

    // Real-time speeds: wait until the clock has caught up with the audio played so far (done + n samples).
    void pace (int n) const
    {
        if (settings.speed <= 0.0)
            return;

        const auto due = started + 1000.0 * (done + n) / (settings.sampleRate * settings.speed);

        while (juce::Time::getMillisecondCounterHiRes() < due)
            juce::Thread::sleep (juce::jmax (0, (int) (due - juce::Time::getMillisecondCounterHiRes()) - 1));
    }

    // How long each processBlock takes (microseconds) on x in blocks of blockSize, after a reset.
    std::vector<double> timeBlocks (const std::vector<float>& x, int blockSize)
    {
        plugin.reset();
        std::vector<double> us;
        const auto ins = plugin.getTotalNumInputChannels();

        for (size_t start = 0; start + (size_t) blockSize <= x.size(); start += (size_t) blockSize)
        {
            juce::AudioBuffer<float> work (buffer.getArrayOfWritePointers(), buffer.getNumChannels(), blockSize);

            for (int ch = 0; ch < work.getNumChannels(); ++ch)
            {
                if (ch < ins)
                    work.copyFrom (ch, 0, x.data() + start, blockSize);
                else
                    work.clear (ch, 0, blockSize);
            }

            midi.clear();
            const auto before = juce::Time::getHighResolutionTicks();
            plugin.processBlock (work, midi);
            const auto after = juce::Time::getHighResolutionTicks();
            us.push_back (1e6 * juce::Time::highResolutionTicksToSeconds (after - before));
            pace (blockSize);
            done += blockSize;

            if (progress != nullptr && ! progress (std::min (1.0, done / totalSamples)))
                throw Cancelled();
        }

        return us;
    }

private:
    juce::AudioProcessor& plugin;
    Settings settings;
    const std::function<bool (double)>& progress;
    double totalSamples, started, done = 0.0;
    juce::AudioBuffer<float> buffer;
    juce::MidiBuffer midi;
    std::vector<float> lastRight;
};

// Silence before each signal, so the plugin starts from rest (some plugins ignore reset()).
constexpr double leadSeconds = 0.05;
constexpr double sweepSeconds = 6.0;
constexpr int gateHalvings = 7;  // 2 dB / 2^7: the gate's threshold to about 0.02 dB

std::vector<float> silence (double seconds, double rate)
{
    return std::vector<float> ((size_t) std::lround (seconds * rate), 0.0f);
}

// A sine from sample 0 (phase 0), with a 5 ms fade-in.
std::vector<float> sine (double hz, double amplitude, double seconds, double rate, size_t lead)
{
    std::vector<float> x (lead + (size_t) std::lround (seconds * rate), 0.0f);
    const auto fade = 0.005 * rate;

    for (size_t i = 0; i < x.size() - lead; ++i)
    {
        const auto ramp = i < fade ? 0.5 - 0.5 * std::cos (juce::MathConstants<double>::pi * (double) i / fade) : 1.0;
        x[lead + i] = (float) (amplitude * ramp * std::sin (twoPi * hz * (double) i / rate));
    }

    return x;
}

int nextPowerOfTwoOrder (size_t n)
{
    int order = 0;

    while (((size_t) 1 << order) < n)
        ++order;

    return order;
}

// a convolved with b (full length), with FFTs. The scale does not matter here: only ratios of two results are used.
std::vector<float> convolve (const std::vector<float>& a, const std::vector<float>& b)
{
    const auto length = a.size() + b.size() - 1;
    const auto order = nextPowerOfTwoOrder (length);
    const auto size = (size_t) 1 << order;
    juce::dsp::FFT fft (order);
    std::vector<float> fa (2 * size, 0.0f), fb (2 * size, 0.0f);
    std::copy (a.begin(), a.end(), fa.begin());
    std::copy (b.begin(), b.end(), fb.begin());
    fft.performRealOnlyForwardTransform (fa.data(), true);
    fft.performRealOnlyForwardTransform (fb.data(), true);

    for (size_t k = 0; k <= size / 2; ++k)
    {
        const std::complex<float> product (std::complex<float> (fa[2 * k], fa[2 * k + 1])
                                           * std::complex<float> (fb[2 * k], fb[2 * k + 1]));
        fa[2 * k] = product.real();
        fa[2 * k + 1] = product.imag();
    }

    fft.performRealOnlyInverseTransform (fa.data());
    fa.resize (length);
    return fa;
}

// The complex spectrum of x (zero-padded to 2^order), bins 0 to size/2.
std::vector<std::complex<double>> complexSpectrum (const std::vector<float>& x, int order)
{
    const auto size = (size_t) 1 << order;
    juce::dsp::FFT fft (order);
    std::vector<float> data (2 * size, 0.0f);
    std::copy (x.begin(), x.begin() + (std::ptrdiff_t) std::min (x.size(), size), data.begin());
    fft.performRealOnlyForwardTransform (data.data(), true);

    std::vector<std::complex<double>> result (size / 2 + 1);

    for (size_t k = 0; k < result.size(); ++k)
        result[k] = { data[2 * k], data[2 * k + 1] };

    return result;
}

void measureLatency (Player& player, const Settings& s, int reported, Results& r)
{
    const auto click = (size_t) std::lround (0.1 * s.sampleRate);
    auto x = silence (1.0 + reported / s.sampleRate, s.sampleRate);
    x[click] = 0.1f;
    const auto y = player.play (x);

    size_t best = 0;

    for (size_t i = 0; i < y.size(); ++i)
        if (std::abs (y[i]) > std::abs (y[best]))
            best = i;

    // The onset, not the peak: filters (a low-pass, a cab IR) spread a click and move its peak later, though the
    // sound is not late (Test FX's EQ clip EQ peaked 3 samples late with no latency). The onset is the first sample
    // at 10% of the peak or more.
    auto onset = best;

    for (auto i = click; i < best; ++i)
    {
        if (std::abs (y[i]) >= 0.1f * std::abs (y[best]))
        {
            onset = i;
            break;
        }
    }

    r.reportedLatency = reported;
    r.latencyFound = std::abs (y[best]) > 1e-5f && best >= click;
    r.measuredLatency = r.latencyFound ? (int) (onset - click) : reported;
}

// The responses' points: every 1/48 octave.
const double pointStep = std::pow (2.0, 1.0 / 48.0);

// |out / in| at a point: the energy of every bin in the point's own band (1/48 octave around it) out against in.
// Averaging all of them (not reading the nearest two) gives less random error and a smoother line where there are
// many bins per point (high frequencies). Where the band holds fewer than 2 bins (low frequencies), it reads between
// the two nearest bins.
double bandGain (const std::vector<std::complex<double>>& out, const std::vector<std::complex<double>>& in, double hz,
                 double binHz)
{
    const auto last = in.size() - 2;
    const auto first = (size_t) std::ceil (hz / std::sqrt (pointStep) / binHz);
    const auto end = std::min ((size_t) std::floor (hz * std::sqrt (pointStep) / binHz), last);

    if (end >= first + 1)
    {
        double outEnergy = 0.0, inEnergy = 0.0;

        for (auto b = first; b <= end; ++b)
        {
            outEnergy += std::norm (out[b]);
            inEnergy += std::norm (in[b]);
        }

        return std::sqrt (outEnergy / std::max (inEnergy, 1e-60));
    }

    const auto position = hz / binHz;
    const auto k = std::min ((size_t) position, last);
    const auto fraction = position - (double) k;
    const auto at = [&] (size_t bin) { return std::abs (out[bin]) / std::max (std::abs (in[bin]), 1e-30); };
    return (1.0 - fraction) * at (k) + fraction * at (k + 1);
}

// out / in at a point as a complex number: the least-squares ratio over the bins of its band (sum of out x conj (in)
// over sum of |in|^2); where the band holds fewer than 2 bins, read between the two nearest.
std::complex<double> bandRatio (const std::vector<std::complex<double>>& out, const std::vector<std::complex<double>>& in,
                                double hz, double binHz)
{
    const auto last = in.size() - 2;
    const auto first = (size_t) std::ceil (hz / std::sqrt (pointStep) / binHz);
    const auto end = std::min ((size_t) std::floor (hz * std::sqrt (pointStep) / binHz), last);

    if (end >= first + 1)
    {
        std::complex<double> cross;
        double inEnergy = 0.0;

        for (auto b = first; b <= end; ++b)
        {
            cross += out[b] * std::conj (in[b]);
            inEnergy += std::norm (in[b]);
        }

        return cross / std::max (inEnergy, 1e-60);
    }

    const auto position = hz / binHz;
    const auto k = std::min ((size_t) position, last);
    const auto fraction = position - (double) k;
    return (1.0 - fraction) * out[k] / in[k] + fraction * out[k + 1] / in[k + 1];
}

// The phase, the group delay and the impulse response from the sweep's two parts (spectra of 2^order points; both
// start the same time before their peaks, so out / in has the latency taken off). The impulse response: out / in
// from lowHz to highHz, the value at lowHz held below it, and above highHz faded to 0 at half the rate (a raised
// cosine), so it rings a little like any band-limited pulse.
void phaseAndImpulse (const std::vector<std::complex<double>>& out, const std::vector<std::complex<double>>& in,
                      double binHz, double lowHz, double highHz, int order, double rate, Results& r)
{
    r.phaseDeg.clear();
    r.groupDelayMs.clear();
    const auto last = in.size() - 2;

    for (const auto hz : r.responseHz)
    {
        r.phaseDeg.push_back (std::arg (bandRatio (out, in, hz, binHz)) * 180.0 / juce::MathConstants<double>::pi);

        // Group delay = - d phase / d omega: the phase's turn across the point's own band, added up bin by bin (each
        // step is small, so it never wraps). Two neighbouring points' phases are too close in Hz at the low end: a
        // 0.06 degree error there was a 0.06 ms error in the delay (one bin: 0.05). Where the band is narrower than 4
        // bins, the turn over 4 bins around the point, read between bins (whole bins drew steps).
        const auto centre = hz / binHz;
        const auto half = centre * (std::sqrt (pointStep) - 1.0);

        if (half < 2.0)
        {
            const auto at = [&] (double position)
            {
                const auto k = std::min ((size_t) position, last);
                const auto t = position - (double) k;
                return (1.0 - t) * out[k] / in[k] + t * out[k + 1] / in[k + 1];
            };

            r.groupDelayMs.push_back (-1000.0 * std::arg (at (centre + 2.0) / at (std::max (0.0, centre - 2.0)))
                                      / (twoPi * 4.0 * binHz));
            continue;
        }

        const auto lo = std::min ((size_t) std::floor (centre - half), last);
        const auto hi = std::min (std::max (lo + 1, (size_t) std::ceil (centre + half)), last + 1);
        auto turn = 0.0;

        for (auto b = lo; b < hi; ++b)
            turn += std::arg ((out[b + 1] / in[b + 1]) / (out[b] / in[b]));

        r.groupDelayMs.push_back (-1000.0 * turn / (twoPi * (double) (hi - lo) * binHz));
    }

    const auto size = (size_t) 1 << order;
    const auto lowBin = (size_t) std::ceil (lowHz / binHz), highBin = (size_t) std::floor (highHz / binHz);
    std::vector<std::complex<float>> spectrum (size), time (size);

    for (size_t k = 0; k <= size / 2; ++k)
    {
        const auto at = std::clamp (k, lowBin, highBin);
        auto h = out[at] / in[at];

        if (k > highBin)
            h *= 0.5 + 0.5 * std::cos (juce::MathConstants<double>::pi * (double) (k - highBin) / (double) (size / 2 - highBin));

        spectrum[k] = std::complex<float> (h);

        if (k > 0 && k < size / 2)
            spectrum[size - k] = std::conj (spectrum[k]);
    }

    juce::dsp::FFT fft (order);
    fft.perform (spectrum.data(), time.data(), true);

    // Shown up to where 99.9% of its energy (after the latency) has come out: at least 5 ms, at most 300 ms.
    double total = 0.0, sum = 0.0;

    for (size_t i = 0; i < size / 2; ++i)
        total += std::norm (time[i]);

    auto end = size / 2;

    for (size_t i = 0; i < size / 2; ++i)
    {
        sum += std::norm (time[i]);

        if (sum >= 0.999 * total)
        {
            end = i;
            break;
        }
    }

    end = juce::jlimit ((size_t) std::lround (0.005 * rate), (size_t) std::lround (0.3 * rate), end);
    const auto before = (size_t) std::lround (0.002 * rate);
    r.impulseMs.clear();
    r.impulse.clear();

    for (size_t i = 0; i < before + end; ++i)
    {
        const auto index = (i + size - before) % size;
        r.impulseMs.push_back (1000.0 * ((double) i - (double) before) / rate);
        r.impulse.push_back (time[index].real());
    }
}

// Farina's method: the sweep x, played through the plugin, convolved with the inverse filter f (x backwards, with
// its low end turned down 6 dB per octave) gives the impulse response. The linear part comes at the latency; each
// harmonic's part comes earlier (H2 by L ln 2 seconds, H3 by L ln 3...), so a window after the linear peak leaves
// them out. The input x convolved with the same f is the reference: response = output part / input part.
// The sweep's peak level is levelDb. Returns the response in dB at r.responseHz (which it fills).
std::vector<double> measureResponse (Player& player, const Settings& s, int latency, double levelDb, Results& r)
{
    const auto rate = s.sampleRate;
    // From 10 Hz, though the results start at 20 Hz: the pulse rings slowly at the band's low end, and a window can
    // not hold all of it, so the low end must be well below the lowest result.
    const auto f1 = 10.0, f2 = std::min (20000.0, 0.45 * rate), seconds = sweepSeconds;
    const auto amplitude = gainFor (levelDb);
    const auto L = seconds / std::log (f2 / f1);
    const auto n = (size_t) std::lround (seconds * rate);
    const auto fade = (size_t) std::lround (0.01 * rate);

    std::vector<float> sweep (n);

    for (size_t i = 0; i < n; ++i)
    {
        const auto t = (double) i / rate;
        auto ramp = 1.0;

        if (i < fade)
            ramp = 0.5 - 0.5 * std::cos (juce::MathConstants<double>::pi * (double) i / (double) fade);
        else if (n - 1 - i < fade)
            ramp = 0.5 - 0.5 * std::cos (juce::MathConstants<double>::pi * (double) (n - 1 - i) / (double) fade);

        sweep[i] = (float) (amplitude * ramp * std::sin (twoPi * f1 * L * (std::exp (t / L) - 1.0)));
    }

    std::vector<float> inverse (n);

    for (size_t i = 0; i < n; ++i)
        inverse[i] = (float) (sweep[n - 1 - i] * std::exp (-((double) i / rate) / L));

    const auto lead = silence (leadSeconds, rate).size();
    auto x = silence (leadSeconds + seconds + 1.0, rate);
    x.resize (x.size() + (size_t) latency, 0.0f);
    std::copy (sweep.begin(), sweep.end(), x.begin() + (std::ptrdiff_t) lead);
    const auto y = player.play (x);

    const auto irIn = convolve (x, inverse);
    const auto irOut = convolve (y, inverse);

    // The window: about 0.68 s, starting a quarter of that before the linear peak (the pulse rings before its peak
    // too; cutting that off would change a filter's low end), with soft ends.
    // The 2nd harmonic's part is L ln 2 = 0.55 s before the peak, so it stays out.
    const auto order = nextPowerOfTwoOrder ((size_t) (0.68 * rate));
    const auto length = (size_t) 1 << order;
    const auto pre = length / 4;
    const auto peakIn = lead + n - 1;
    std::vector<float> partIn (length), partOut (length);
    const auto windowAt = [length] (size_t i)
    {
        const auto edge = length / 8;
        const auto fromEnd = std::min (i, length - 1 - i);
        return fromEnd >= edge ? 1.0 : 0.5 - 0.5 * std::cos (juce::MathConstants<double>::pi * (double) fromEnd / (double) edge);
    };

    for (size_t i = 0; i < length; ++i)
    {
        partIn[i] = (float) (windowAt (i) * irIn[peakIn - pre + i]);
        partOut[i] = (float) (windowAt (i) * irOut[peakIn + (size_t) latency - pre + i]);
    }

    const auto spectrumIn = complexSpectrum (partIn, order);
    const auto spectrumOut = complexSpectrum (partOut, order);
    const auto binHz = rate / (double) length;

    r.responseHz.clear();
    std::vector<double> db;

    for (auto hz = 20.0; hz <= f2 * 1.0001; hz *= pointStep)
    {
        r.responseHz.push_back (hz);
        db.push_back (analysis::toDb (bandGain (spectrumOut, spectrumIn, hz, binHz)));
    }

    if (levelDb == -40.0)
    {
        phaseAndImpulse (spectrumOut, spectrumIn, binHz, f1, f2, order, rate, r);

        // The right channel through the same window; mid and side from the two spectra.
        const auto irRight = convolve (player.right(), inverse);
        std::vector<float> partRight (length);

        for (size_t i = 0; i < length; ++i)
            partRight[i] = (float) (windowAt (i) * irRight[peakIn + (size_t) latency - pre + i]);

        const auto spectrumRight = complexSpectrum (partRight, order);
        std::vector<std::complex<double>> mid (spectrumRight.size()), side (spectrumRight.size());

        for (size_t k = 0; k < mid.size(); ++k)
        {
            mid[k] = 0.5 * (spectrumOut[k] + spectrumRight[k]);
            side[k] = 0.5 * (spectrumOut[k] - spectrumRight[k]);
        }

        r.rightDb.clear();
        r.midDb.clear();
        r.sideDb.clear();

        for (const auto hz : r.responseHz)
        {
            r.rightDb.push_back (analysis::toDb (bandGain (spectrumRight, spectrumIn, hz, binHz)));
            r.midDb.push_back (analysis::toDb (bandGain (mid, spectrumIn, hz, binHz)));
            r.sideDb.push_back (analysis::toDb (bandGain (side, spectrumIn, hz, binHz)));
        }
    }

    // The harmonics' parts: harmonic k is the sweep L ln k seconds early, read through a window of about 0.17 s that
    // starts a quarter before it. The closest neighbours are H6 and H7, L ln (7/6) = 0.12 s apart: the next lower
    // order then lands on the window's faded end, where it counts for nothing (tried: windows that fit between the
    // neighbours changed the bias shift's H7 by 0.1 dB). The fundamental and the reference are read through the
    // same window, so all are smoothed alike.
    const auto partOrder = nextPowerOfTwoOrder ((size_t) (0.17 * rate));
    const auto partLength = (size_t) 1 << partOrder;
    const auto windowed = [&] (const std::vector<float>& ir, double peak)
    {
        std::vector<float> part (partLength);
        const auto start = (size_t) std::lround (peak) - partLength / 4;

        for (size_t i = 0; i < partLength; ++i)
        {
            const auto edge = partLength / 8;
            const auto fromEnd = std::min (i, partLength - 1 - i);
            const auto w = fromEnd >= edge ? 1.0
                                           : 0.5 - 0.5 * std::cos (juce::MathConstants<double>::pi * (double) fromEnd / (double) edge);
            part[i] = (float) (w * ir[start + i]);
        }

        return complexSpectrum (part, partOrder);
    };

    const auto partBinHz = rate / (double) partLength;
    const auto reference = windowed (irIn, (double) peakIn);
    const auto fundamental = windowed (irOut, (double) (peakIn + (size_t) latency));
    Results::HarmonicResponse harmonic;
    harmonic.levelDb = levelDb;

    for (int k = 2; k <= sweepHarmonics; ++k)
    {
        const auto part = windowed (irOut, (double) (peakIn + (size_t) latency) - L * std::log ((double) k) * rate);
        Results::Line line;

        for (auto hz = 30.0; hz * k <= f2 * 1.0001; hz *= pointStep)
        {
            line.hz.push_back (hz);
            line.db.push_back (analysis::toDb (bandGain (part, reference, k * hz, partBinHz))
                               - analysis::toDb (bandGain (fundamental, reference, hz, partBinHz)));
        }

        harmonic.orders.push_back (std::move (line));
    }

    // THD by input frequency: every order that has a point there (it fits below the top), added up as power. All the
    // lines start at 30 Hz with the same step, so point i is the same frequency in each.
    for (size_t i = 0; i < harmonic.orders.front().hz.size(); ++i)
    {
        double power = 0.0;

        for (const auto& line : harmonic.orders)
            if (i < line.db.size())
                power += std::pow (10.0, line.db[i] / 10.0);

        harmonic.thd.hz.push_back (harmonic.orders.front().hz[i]);
        harmonic.thd.db.push_back (10.0 * std::log10 (std::max (power, 1e-30)));
    }

    r.harmonicResponses.push_back (std::move (harmonic));
    return db;
}

// The mean (or the biggest minus the smallest) of values between two frequencies.
double meanBetween (const std::vector<double>& hz, const std::vector<double>& values, double from, double to)
{
    double sum = 0.0;
    int count = 0;

    for (size_t i = 0; i < hz.size(); ++i)
        if (hz[i] >= from && hz[i] <= to)
        {
            sum += values[i];
            ++count;
        }

    return count > 0 ? sum / count : 0.0;
}

double spreadBetween (const std::vector<double>& hz, const std::vector<double>& values, double from, double to)
{
    auto lo = 1e30, hi = -1e30;

    for (size_t i = 0; i < hz.size(); ++i)
        if (hz[i] >= from && hz[i] <= to)
        {
            lo = std::min (lo, values[i]);
            hi = std::max (hi, values[i]);
        }

    return hi >= lo ? hi - lo : 0.0;
}

double valueAt (const std::vector<double>& hz, const std::vector<double>& values, double at)
{
    size_t best = 0;

    for (size_t i = 0; i < hz.size(); ++i)
        if (std::abs (std::log (hz[i] / at)) < std::abs (std::log (hz[best] / at)))
            best = i;

    return values.empty() ? 0.0 : values[best];
}

// Where the EQ sits, from how the response's shape changes between the small and the loudest sweep.
// When the loudest sweep clips hard, the clipper's output is about the same size at every frequency: what the EQ
// before it did is flattened away, and what is after it stays. So the part of the shape that goes away is the pre-EQ.
void splitEq (Results& r)
{
    const std::vector<double>* small = nullptr;
    const std::vector<double>* loud = nullptr;

    for (const auto& level : r.levelResponses)
    {
        if (level.levelDb == -40.0)
            small = &level.db;

        if (level.levelDb == responseLevelsDb.back())
            loud = &level.db;
    }

    if (small == nullptr || loud == nullptr)
        return;

    std::vector<double> change (small->size());

    for (size_t i = 0; i < change.size(); ++i)
        change[i] = (*loud)[i] - (*small)[i];

    r.loudCompressionDb = -meanBetween (r.responseHz, change, 100.0, 5000.0);
    // Only up to 3 kHz: above that, a loud sweep through a plugin without oversampling makes aliasing (harmonics
    // above half the sample rate fold back down), which ripples the measured response by about +-0.5 dB.
    r.eqChangeDb = spreadBetween (r.responseHz, change, 50.0, 3000.0);

    // The pre-EQ is normalised to 0 dB at 1 kHz (only its shape can be known); the post-EQ gets the rest.
    const auto at1k = valueAt (r.responseHz, change, 1000.0);
    r.preEqDb.resize (change.size());
    r.postEqDb.resize (change.size());

    for (size_t i = 0; i < change.size(); ++i)
    {
        r.preEqDb[i] = -(change[i] - at1k);
        r.postEqDb[i] = (*small)[i] - r.preEqDb[i];
    }
}

void measureNoiseResponse (Player& player, const Settings& s, int latency, double levelDb, Results& r)
{
    const auto rate = s.sampleRate;
    const auto lead = silence (leadSeconds, rate).size();
    const auto n = (size_t) std::lround (noiseSeconds * rate);
    const auto amplitude = gainFor (levelDb);
    juce::Random random (1234);  // the same noise every time
    std::vector<float> x (lead + n + (size_t) latency, 0.0f);

    for (size_t i = 0; i < n; ++i)
        x[lead + i] = (float) (amplitude * (2.0 * random.nextDouble() - 1.0));

    const auto y = player.play (x);

    // Welch: pieces of about 0.68 s (like the sweep's window), half overlapping, Hann window, from 0.5 s in (the plugin
    // has settled by then). Pieces of 0.17 s smeared the window over +-12 Hz: the EQ's steep slope at 100 Hz read
    // 0.32 dB off.
    const auto order = nextPowerOfTwoOrder ((size_t) (0.68 * rate));
    const auto length = (size_t) 1 << order;
    std::vector<double> sxx (length / 2 + 1), syy (length / 2 + 1);
    std::vector<std::complex<double>> sxy (length / 2 + 1);
    std::vector<float> a (length), b (length);

    for (auto start = lead + (size_t) (0.5 * rate); start + length <= lead + n; start += length / 2)
    {
        for (size_t i = 0; i < length; ++i)
        {
            const auto w = 0.5 - 0.5 * std::cos (twoPi * (double) i / (double) length);
            a[i] = (float) (w * x[start + i]);
            b[i] = (float) (w * y[start + i + (size_t) latency]);
        }

        const auto fa = complexSpectrum (a, order), fb = complexSpectrum (b, order);

        for (size_t k = 0; k < sxx.size(); ++k)
        {
            sxx[k] += std::norm (fa[k]);
            syy[k] += std::norm (fb[k]);
            sxy[k] += fb[k] * std::conj (fa[k]);
        }
    }

    Results::NoiseResponse response;
    response.levelDb = levelDb;
    const auto binHz = rate / (double) length;

    for (const auto hz : r.responseHz)
    {
        const auto first = std::min ((size_t) std::ceil (hz / std::sqrt (pointStep) / binHz), sxx.size() - 1);
        const auto last = std::max (first, std::min ((size_t) std::floor (hz * std::sqrt (pointStep) / binHz), sxx.size() - 1));
        double xx = 0.0, yy = 0.0;
        std::complex<double> xy;

        for (auto k = first; k <= last; ++k)
        {
            xx += sxx[k];
            yy += syy[k];
            xy += sxy[k];
        }

        response.db.push_back (analysis::toDb (std::abs (xy) / std::max (xx, 1e-60)));
        response.coherence.push_back (std::norm (xy) / std::max (xx * yy, 1e-60));
    }

    r.noiseResponses.push_back (std::move (response));
}

// Where `values` (one per level) first crosses `limit`, as an input level between the two levels around it.
std::optional<double> crossing (const std::vector<double>& levels, const std::vector<double>& values, double limit,
                                bool goingDown, size_t from)
{
    for (size_t i = from + 1; i < levels.size(); ++i)
    {
        const auto crossed = goingDown ? values[i] < limit : values[i] > limit;

        if (crossed)
        {
            const auto t = (limit - values[i - 1]) / (values[i] - values[i - 1]);
            return levels[i - 1] + t * (levels[i] - levels[i - 1]);
        }
    }

    return std::nullopt;
}

LevelSweep measureLevels (Player& player, const Settings& s, double hz)
{
    const auto rate = s.sampleRate;
    const auto lead = silence (leadSeconds, rate).size();
    const auto analysisOrder = nextPowerOfTwoOrder ((size_t) (0.17 * rate));
    const auto n = (size_t) 1 << analysisOrder;
    const auto topHz = std::min (20000.0, 0.45 * rate);

    LevelSweep sweep;
    sweep.hz = hz;

    for (const auto db : levelSweepDbs (s))
    {
        const auto x = sine (hz, gainFor (db), 0.4, rate, lead);
        const auto y = player.play (x);

        // The last n samples: the plugin has settled by then.
        const auto inSpectrum = analysis::spectrum (x.data() + x.size() - n, (int) n, rate);
        const auto outSpectrum = analysis::spectrum (y.data() + y.size() - n, (int) n, rate);
        const auto in1 = analysis::sineAmplitude (inSpectrum, hz);
        const auto out1 = analysis::sineAmplitude (outSpectrum, hz);

        LevelPoint p;
        p.inDb = db;
        p.outDb = analysis::toDb (out1);
        p.gainDb = p.outDb - analysis::toDb (in1);
        double sum = 0.0, even = 0.0, odd = 0.0;

        for (int k = 2; k <= 9 && k * hz <= topHz; ++k)
        {
            const auto a = analysis::sineAmplitude (outSpectrum, k * hz);
            p.harmonicsDb.push_back (analysis::toDb (a / std::max (out1, 1e-30)));
            sum += a * a;
            (k % 2 == 0 ? even : odd) += a * a;
        }

        p.thdPercent = 100.0 * std::sqrt (sum) / std::max (out1, 1e-30);
        p.evenOddDb = 10.0 * std::log10 ((even + 1e-30) / (odd + 1e-30));

        // Right, mid and side: their fundamental against the input, and their THD.
        const auto& right = player.right();
        std::vector<float> mid (n), side (n);

        for (size_t i = 0; i < n; ++i)
        {
            const auto l = y[y.size() - n + i], r = right[right.size() - n + i];
            mid[i] = 0.5f * (l + r);
            side[i] = 0.5f * (l - r);
        }

        const auto channel = [&] (const float* data, double& gainDb, double& thdPercent)
        {
            const auto spectrum = analysis::spectrum (data, (int) n, rate);
            const auto fundamental = analysis::sineAmplitude (spectrum, hz);
            double power = 0.0;

            for (int k = 2; k <= 9 && k * hz <= topHz; ++k)
                power += std::pow (analysis::sineAmplitude (spectrum, k * hz), 2.0);

            gainDb = analysis::toDb (fundamental) - analysis::toDb (in1);
            thdPercent = fundamental > 1e-9 ? 100.0 * std::sqrt (power) / fundamental : 0.0;
        };

        channel (right.data() + right.size() - n, p.rightGainDb, p.rightThdPercent);
        channel (mid.data(), p.midGainDb, p.midThdPercent);
        channel (side.data(), p.sideGainDb, p.sideThdPercent);
        sweep.points.push_back (p);
    }

    std::vector<double> levels, gains, thds;

    for (const auto& p : sweep.points)
    {
        levels.push_back (p.inDb);
        gains.push_back (p.gainDb);
        thds.push_back (analysis::toDb (p.thdPercent / 100.0));
    }

    const auto small = (size_t) std::distance (levels.begin(), std::find (levels.begin(), levels.end(), -40.0));
    sweep.smallSignalGainDb = gains[small];
    sweep.compressionInDb = crossing (levels, gains, sweep.smallSignalGainDb - 1.0, true, small);
    sweep.thdOnePercentInDb = crossing (levels, thds, -40.0, false, small);
    return sweep;
}

// A 1 kHz tone (phase going on across the parts) whose level steps: { seconds, dBFS } for each part. A 5 ms fade-in.
std::vector<float> steppedTone (const std::vector<std::pair<double, double>>& parts, double rate, size_t lead, int latency)
{
    std::vector<float> x (lead, 0.0f);
    const auto fade = 0.005 * rate;
    size_t i = 0;

    for (const auto& [seconds, db] : parts)
    {
        const auto amplitude = gainFor (db);

        for (size_t n = 0; n < (size_t) std::lround (seconds * rate); ++n, ++i)
        {
            const auto ramp = (double) i < fade ? 0.5 - 0.5 * std::cos (juce::MathConstants<double>::pi * (double) i / fade) : 1.0;
            x.push_back ((float) (amplitude * ramp * std::sin (twoPi * memoryHz * (double) i / rate)));
        }
    }

    x.resize (x.size() + (size_t) latency, 0.0f);
    return x;
}

// The amplitude at `hz` in windows of 2 periods, every 0.5 ms, from `from` for `count` samples of x (and of y, which
// is lined up `latency` later): the gain in dB (out against in) at each window's middle, in seconds from `from`.
// k = 1 is the fundamental; k = 2, 3... a harmonic of the output (then against the output's fundamental).
Results::Track gainTrack (const std::vector<float>& x, const std::vector<float>& y, size_t from, size_t count, int latency,
                          double rate)
{
    const auto window = (size_t) std::lround (2.0 * rate / memoryHz);
    const auto hop = std::max<size_t> (1, (size_t) std::lround (0.0005 * rate));
    Results::Track track;

    const auto amplitude = [window, rate] (const float* s, size_t start, double hz)
    {
        std::complex<double> sum;

        for (size_t i = 0; i < window; ++i)
            sum += (double) s[i] * std::polar (1.0, -twoPi * hz * (double) (start + i) / rate);

        return 2.0 * std::abs (sum) / (double) window;
    };

    for (size_t start = from; start + window <= from + count; start += hop)
    {
        const auto in = amplitude (x.data() + start, start, memoryHz);
        const auto out = amplitude (y.data() + start + (size_t) latency, start, memoryHz);
        track.seconds.push_back (((double) (start - from) + 0.5 * (double) window) / rate);
        track.db.push_back (analysis::toDb (out) - analysis::toDb (in));
    }

    return track;
}

double meanOf (const Results::Track& t, double fromSeconds, double toSeconds)
{
    double sum = 0.0;
    int count = 0;

    for (size_t i = 0; i < t.seconds.size(); ++i)
        if (t.seconds[i] >= fromSeconds && t.seconds[i] <= toSeconds)
        {
            sum += t.db[i];
            ++count;
        }

    return count > 0 ? sum / count : 0.0;
}

// The time (ms after `startSeconds`) when the track has gone 63% of the way from `instant` to `settled`.
std::optional<double> timeConstantMs (const Results::Track& t, double startSeconds, double instant, double settled)
{
    const auto target = instant + (1.0 - std::exp (-1.0)) * (settled - instant);
    const auto rising = settled > instant;

    for (size_t i = 1; i < t.seconds.size(); ++i)
    {
        if (t.seconds[i - 1] < startSeconds)
            continue;

        const auto crossed = rising ? t.db[i] >= target : t.db[i] <= target;

        if (crossed)
        {
            const auto f = (target - t.db[i - 1]) / (t.db[i] - t.db[i - 1]);
            return 1000.0 * (t.seconds[i - 1] + f * (t.seconds[i] - t.seconds[i - 1]) - startSeconds);
        }
    }

    return std::nullopt;
}

// The "at once" value after a level change: the window whose middle is settleSeconds after it. Not the very first
// window: a plain filter rings for a moment when a tone suddenly gets louder or softer (an EQ read -1.3 dB in the
// first 2 ms), and that is not compression. A change like exp (-t / tau) still reads exactly tau from there.
constexpr double settleSeconds = 0.005;

double atOnce (const Results::Track& t, double changeSeconds)
{
    for (size_t i = 0; i < t.seconds.size(); ++i)
        if (t.seconds[i] >= changeSeconds + settleSeconds - 1e-9)
            return t.db[i];

    return 0.0;
}

void measureSteps (Player& player, const Settings& s, int latency, Results& r)
{
    const auto rate = s.sampleRate;
    const auto lead = silence (leadSeconds, rate).size();
    const auto low = std::max (0.2, s.stepLowSeconds), high = std::max (0.2, s.stepHighSeconds);
    const auto back = std::max (0.2, s.stepBackSeconds);
    const auto x = steppedTone ({ { low, s.stepLowDb }, { high, s.stepHighDb }, { back, s.stepLowDb } }, rate, lead, latency);
    const auto y = player.play (x);

    auto track = gainTrack (x, y, lead, x.size() - lead - (size_t) latency, latency, rate);
    const auto up = low, down = low + high, end = low + high + back;
    const auto quiet = meanOf (track, up - 0.1, up - 0.01);

    for (auto& db : track.db)
        db -= quiet;

    r.stepUpInstantDb = atOnce (track, up);
    r.stepUpSettledDb = meanOf (track, down - 0.05, down - 0.01);
    r.stepDownInstantDb = atOnce (track, down);
    r.stepDownSettledDb = meanOf (track, end - 0.05, end - 0.01);

    if (std::abs (r.stepUpSettledDb - r.stepUpInstantDb) >= 0.5)
        r.attackMs = timeConstantMs (track, up + settleSeconds, r.stepUpInstantDb, r.stepUpSettledDb);

    if (std::abs (r.stepDownSettledDb - r.stepDownInstantDb) >= 0.5)
        r.releaseMs = timeConstantMs (track, down + settleSeconds, r.stepDownInstantDb, r.stepDownSettledDb);

    r.steps = std::move (track);
}

// THD of y from `start`, over n samples (whole periods of memoryHz): H2 to H9 below 20 kHz against the fundamental.
double thdOver (const std::vector<float>& y, size_t start, size_t n, double rate)
{
    const auto amplitude = [&] (double hz)
    {
        std::complex<double> sum;

        for (size_t i = 0; i < n; ++i)
            sum += (double) y[start + i] * std::polar (1.0, -twoPi * hz * (double) i / rate);

        return 2.0 * std::abs (sum) / (double) n;
    };

    double sum = 0.0;

    for (int k = 2; k <= 9 && k * memoryHz <= std::min (20000.0, 0.45 * rate); ++k)
        sum += std::pow (amplitude (k * memoryHz), 2.0);

    return 100.0 * std::sqrt (sum) / std::max (amplitude (memoryHz), 1e-30);
}

void measureAfterLoud (Player& player, const Settings& s, int latency, Results& r)
{
    const auto rate = s.sampleRate;
    const auto lead = silence (leadSeconds, rate).size();
    const auto window = (size_t) std::lround (2.0 * rate / memoryHz);

    // The soft tone alone: its gain and THD at the end.
    const auto alone = steppedTone ({ { 0.5, -30.0 } }, rate, lead, latency);
    const auto aloneOut = player.play (alone);
    const auto aloneTrack = gainTrack (alone, aloneOut, lead, alone.size() - lead - (size_t) latency, latency, rate);
    const auto aloneGain = meanOf (aloneTrack, 0.40, 0.49);
    const auto tenMs = 5 * window;  // the last 10 periods of the output
    r.aloneThdPercent = thdOver (aloneOut, aloneOut.size() - tenMs, tenMs, rate);

    // The same soft tone right after 1 s at 0 dBFS.
    const auto x = steppedTone ({ { 1.0, 0.0 }, { 1.0, -30.0 } }, rate, lead, latency);
    const auto y = player.play (x);
    const auto softStart = lead + (size_t) std::lround (1.0 * rate);
    auto track = gainTrack (x, y, softStart, x.size() - softStart - (size_t) latency, latency, rate);

    for (auto& db : track.db)
        db -= aloneGain;

    // Like the attack, from settleSeconds after the loud part ended (the track's times count from that moment).
    r.afterLoudChangeDb = atOnce (track, 0.0);
    const auto settled = softStart + (size_t) std::lround (settleSeconds * rate) - window / 2;
    r.afterLoudThdPercent = thdOver (y, settled + (size_t) latency, window, rate);

    if (std::abs (r.afterLoudChangeDb) >= 0.1)
        r.recoveryMs = timeConstantMs (track, settleSeconds, r.afterLoudChangeDb, 0.0);

    r.afterLoud = std::move (track);
}

void measureGate (Player& player, const Settings& s, int latency, Results& r)
{
    const auto rate = s.sampleRate;
    const auto lead = silence (leadSeconds, rate).size();
    const auto n = (size_t) 1 << nextPowerOfTwoOrder ((size_t) (0.08 * rate));

    r.gateLevelsDb.clear();
    r.gateGainDb.clear();

    // The gain at one level, against nothing yet (made relative to -30 dBFS below).
    const auto gainAt = [&] (double db)
    {
        const auto x = steppedTone ({ { 0.3, db } }, rate, lead, latency);
        const auto y = player.play (x);
        const auto end = x.size() - (size_t) latency;
        const auto in = analysis::sineAmplitude (analysis::spectrum (x.data() + end - n, (int) n, rate), memoryHz);
        const auto out = analysis::sineAmplitude (analysis::spectrum (y.data() + end - n + (size_t) latency, (int) n, rate),
                                                  memoryHz);
        return analysis::toDb (out) - analysis::toDb (in);
    };

    for (const auto db : gateLevels())
    {
        r.gateLevelsDb.push_back (db);
        r.gateGainDb.push_back (gainAt (db));
    }

    const auto top = r.gateGainDb.back();

    for (auto& g : r.gateGainDb)
        g -= top;

    r.gateClosedAtDb.reset();
    r.gateOpenAtDb.reset();
    r.gateThresholdDb.reset();

    for (size_t i = r.gateGainDb.size(); i-- > 1;)
    {
        if (r.gateGainDb[i - 1] < -20.0)
        {
            r.gateClosedAtDb = r.gateLevelsDb[i - 1];
            r.gateOpenAtDb = r.gateLevelsDb[i];
            break;
        }
    }

    // Narrow the threshold down: halve the gap between closed and open, keeping the half where it changes.
    if (r.gateClosedAtDb)
    {
        auto closed = *r.gateClosedAtDb, open = *r.gateOpenAtDb;

        for (int i = 0; i < gateHalvings; ++i)
        {
            const auto middle = 0.5 * (closed + open);
            const auto gain = gainAt (middle) - top;
            r.gateLevelsDb.push_back (middle);
            r.gateGainDb.push_back (gain);
            (gain < -20.0 ? closed : open) = middle;
        }

        r.gateThresholdDb = 0.5 * (closed + open);

        // Back in order of level, for the graph and the CSV.
        std::vector<size_t> order (r.gateLevelsDb.size());
        std::iota (order.begin(), order.end(), (size_t) 0);
        std::sort (order.begin(), order.end(), [&r] (size_t a, size_t b) { return r.gateLevelsDb[a] < r.gateLevelsDb[b]; });
        std::vector<double> levels, gains;

        for (const auto i : order)
        {
            levels.push_back (r.gateLevelsDb[i]);
            gains.push_back (r.gateGainDb[i]);
        }

        r.gateLevelsDb = std::move (levels);
        r.gateGainDb = std::move (gains);
    }
}

// A spectrum to show: the highest bin in each 1/96 octave from 20 Hz, in dBFS (so narrow lines stay visible).
Results::Line spectrumLine (const analysis::Spectrum& s, double topHz)
{
    Results::Line line;
    const auto step = std::pow (2.0, 1.0 / 96.0);

    for (auto from = 20.0; from < topHz; from *= step)
    {
        const auto first = (size_t) std::ceil (from / s.binHz);
        const auto last = std::min ((size_t) std::floor (from * step / s.binHz), s.amplitude.size() - 1);
        auto best = 0.0;

        for (auto b = first; b <= last; ++b)
            best = std::max (best, (double) s.amplitude[b]);

        if (first <= last)
        {
            line.hz.push_back (from * std::sqrt (step));
            line.db.push_back (std::max (analysis::toDb (best), -200.0));
        }
    }

    return line;
}

// The output's spectrum over the last n samples of x's signal (lined up by the latency).
analysis::Spectrum outputSpectrum (const std::vector<float>& x, const std::vector<float>& y, int latency, size_t n,
                                   double rate)
{
    const auto end = x.size() - (size_t) latency;
    return analysis::spectrum (y.data() + end - n + (size_t) latency, (int) n, rate);
}

void measureIntermod (Player& player, const Settings& s, int latency, Results& r)
{
    const auto rate = s.sampleRate;
    const auto lead = silence (leadSeconds, rate).size();
    const auto n = (size_t) 1 << nextPowerOfTwoOrder ((size_t) (0.17 * rate));
    const auto topHz = std::min (20000.0, 0.45 * rate);
    const auto f1 = intermodHz1, f2 = intermodHz2;

    r.intermod.clear();

    for (const auto db : intermodLevelsDb)
    {
        // Two tones from sample 0, each at half the level (so the peak of both is the level), with a 5 ms fade-in.
        std::vector<float> x (lead + (size_t) std::lround (0.4 * rate) + (size_t) latency, 0.0f);
        const auto amplitude = 0.5 * gainFor (db), fade = 0.005 * rate;

        for (size_t i = 0; i + lead + (size_t) latency < x.size(); ++i)
        {
            const auto ramp = (double) i < fade ? 0.5 - 0.5 * std::cos (juce::MathConstants<double>::pi * (double) i / fade) : 1.0;
            x[lead + i] = (float) (amplitude * ramp * (std::sin (twoPi * f1 * (double) i / rate) + std::sin (twoPi * f2 * (double) i / rate)));
        }

        const auto y = player.play (x);
        const auto out = outputSpectrum (x, y, latency, n, rate);
        const auto a1 = analysis::sineAmplitude (out, f1), a2 = analysis::sineAmplitude (out, f2);
        const auto tone = std::max (0.5 * (a1 + a2), 1e-30);

        // Every product m f1 + n f2 of order 2 to 5 (both m and n not 0), counted once.
        double sum = 0.0;
        std::vector<int> done;

        for (int m = -5; m <= 5; ++m)
            for (int k = -5; k <= 5; ++k)
            {
                const auto hz = m * f1 + k * f2;
                const auto order = std::abs (m) + std::abs (k);

                if (m == 0 || k == 0 || order > 5 || hz < 20.0 || hz > topHz
                    || std::find (done.begin(), done.end(), juce::roundToInt (hz)) != done.end())
                    continue;

                done.push_back (juce::roundToInt (hz));
                sum += std::pow (analysis::sineAmplitude (out, hz), 2.0);
            }

        Results::Intermod im;
        im.levelDb = db;
        im.imdPercent = 100.0 * std::sqrt (sum / std::max (a1 * a1 + a2 * a2, 1e-60));
        im.differenceDb = analysis::toDb (analysis::sineAmplitude (out, f2 - f1) / tone);
        im.lowDb = analysis::toDb (analysis::sineAmplitude (out, 2.0 * f1 - f2) / tone);
        im.highDb = analysis::toDb (analysis::sineAmplitude (out, 2.0 * f2 - f1) / tone);
        im.spectrum = spectrumLine (out, topHz);
        r.intermod.push_back (std::move (im));
    }
}

// Everything in the output from 20 Hz to topHz that is not within 5 bins of a harmonic of hz (as power: / noise
// bandwidth), dB against the fundamental; and the strongest such bin.
double notHarmonicsDb (const analysis::Spectrum& out, double hz, double topHz, double fundamental, size_t& strongest)
{
    double power = 0.0;
    strongest = 0;

    for (size_t b = 0; b < out.amplitude.size(); ++b)
    {
        const auto at = (double) b * out.binHz;
        const auto nearest = std::max (1.0, std::round (at / hz)) * hz;

        if (at < 20.0 || at > topHz || std::abs (at - nearest) <= 5.0 * out.binHz)
            continue;

        power += (double) out.amplitude[b] * out.amplitude[b];

        if (strongest == 0 || out.amplitude[b] > out.amplitude[strongest])
            strongest = b;
    }

    return 10.0 * std::log10 (std::max (power / out.noiseBandwidthBins, 1e-60) / (fundamental * fundamental));
}

void measureSmpte (Player& player, const Settings& s, int latency, Results& r)
{
    const auto rate = s.sampleRate;
    const auto lead = silence (leadSeconds, rate).size();
    const auto n = (size_t) 1 << nextPowerOfTwoOrder ((size_t) (0.68 * rate));
    const auto low = SignalGenerator::smpteLowHz, high = SignalGenerator::smpteHighHz;
    r.smpte.clear();

    for (const auto db : intermodLevelsDb)
    {
        // From sample 0, with a 5 ms fade-in; 4/5 and 1/5 of the level, so the peak of both is the level.
        std::vector<float> x (lead + (size_t) std::lround (1.0 * rate) + (size_t) latency, 0.0f);
        const auto amplitude = gainFor (db), fade = 0.005 * rate;

        for (size_t i = 0; i + lead + (size_t) latency < x.size(); ++i)
        {
            const auto ramp = (double) i < fade ? 0.5 - 0.5 * std::cos (juce::MathConstants<double>::pi * (double) i / fade) : 1.0;
            x[lead + i] = (float) (amplitude * ramp * (0.8 * std::sin (twoPi * low * (double) i / rate)
                                                       + 0.2 * std::sin (twoPi * high * (double) i / rate)));
        }

        const auto out = outputSpectrum (x, player.play (x), latency, n, rate);
        const auto tone = std::max (analysis::sineAmplitude (out, high), 1e-30);
        double sum = 0.0;

        for (int k = 1; k <= 10; ++k)
            for (const auto sign : { -1.0, 1.0 })
                sum += std::pow (analysis::sineAmplitude (out, high + sign * k * low), 2.0);

        Results::Smpte m;
        m.levelDb = db;
        m.imdPercent = 100.0 * std::sqrt (sum) / tone;

        for (auto b = (size_t) std::ceil ((high - 600.0) / out.binHz); (double) b * out.binHz <= high + 600.0; ++b)
        {
            m.spectrum.hz.push_back ((double) b * out.binHz);
            m.spectrum.db.push_back (std::max (analysis::toDb (out.amplitude[b]), -200.0));
        }

        r.smpte.push_back (std::move (m));
    }
}

void measureAliasing (Player& player, const Settings& s, int latency, Results& r)
{
    const auto rate = s.sampleRate;
    const auto lead = silence (leadSeconds, rate).size();
    const auto n = (size_t) 1 << nextPowerOfTwoOrder ((size_t) (0.68 * rate));
    const auto topHz = std::min (20000.0, 0.45 * rate);

    auto x = sine (aliasingHz, 1.0, 1.0, rate, lead);
    x.resize (x.size() + (size_t) latency, 0.0f);
    const auto y = player.play (x);
    const auto out = outputSpectrum (x, y, latency, n, rate);
    const auto fundamental = std::max (analysis::sineAmplitude (out, aliasingHz), 1e-30);
    size_t strongest = 0;

    r.aliasingDb = notHarmonicsDb (out, aliasingHz, topHz, fundamental, strongest);
    r.aliasingPeakHz = (double) strongest * out.binHz;
    r.aliasingPeakDb = analysis::toDb (analysis::sineAmplitude (out, r.aliasingPeakHz) / fundamental);
    r.aliasingSpectrum = spectrumLine (out, topHz);

    // The sweep: shorter tones (0.15 s, the last 4096 or so samples analysed), one at each step.
    const auto shortN = (size_t) 1 << nextPowerOfTwoOrder ((size_t) (0.085 * rate));
    auto& sweep = r.aliasingSweep;
    sweep = {};

    for (auto hz = aliasingSweepStepHz; hz <= topHz + 1e-9; hz += aliasingSweepStepHz)
    {
        auto tone = sine (hz, 1.0, 0.15, rate, lead);
        tone.resize (tone.size() + (size_t) latency, 0.0f);
        const auto toneOut = outputSpectrum (tone, player.play (tone), latency, shortN, rate);
        const auto toneFundamental = std::max (analysis::sineAmplitude (toneOut, hz), 1e-30);
        std::vector<float> db (toneOut.amplitude.size());

        for (size_t b = 0; b < db.size(); ++b)
            db[b] = (float) std::max (analysis::toDb (toneOut.amplitude[b] / toneFundamental), -200.0);

        sweep.inHz.push_back (hz);
        sweep.notHarmonicsDb.push_back (notHarmonicsDb (toneOut, hz, topHz, toneFundamental, strongest));
        sweep.spectraDb.push_back (std::move (db));
        sweep.binHz = toneOut.binHz;
    }
}

void measureNoise (Player& player, const Settings& s, int latency, Results& r)
{
    const auto rate = s.sampleRate;
    const auto n = (size_t) 1 << nextPowerOfTwoOrder ((size_t) (0.68 * rate));
    const auto topHz = std::min (20000.0, 0.45 * rate);
    const auto x = silence (leadSeconds + 2.5 + latency / rate, rate);
    const auto y = player.play (x);

    // The last 2 s.
    const auto length = (size_t) std::lround (2.0 * rate);
    r.noiseRmsDb = std::max (analysis::toDb (analysis::rms (y.data() + y.size() - length, (int) length)), -200.0);

    const auto out = analysis::spectrum (y.data() + y.size() - n, (int) n, rate);
    const auto first = (size_t) std::ceil (20.0 / out.binHz);
    auto strongest = first;

    for (auto b = first; b < out.amplitude.size() && (double) b * out.binHz <= topHz; ++b)
        if (out.amplitude[b] > out.amplitude[strongest])
            strongest = b;

    r.noisePeakHz = (double) strongest * out.binHz;
    r.noisePeakDb = std::max (analysis::toDb (analysis::sineAmplitude (out, r.noisePeakHz)), -200.0);
    r.noiseSpectrum = spectrumLine (out, topHz);
}

void measureCurve (Player& player, const Settings& s, int latency, Results& r)
{
    const auto rate = s.sampleRate;
    const auto lead = silence (leadSeconds, rate).size();
    auto x = sine (50.0, 1.0, 0.5, rate, lead);
    x.resize (x.size() + (size_t) latency, 0.0f);
    const auto y = player.play (x);

    // The last 2 periods of the sine, each output sample paired with the input sample that made it.
    const auto length = (size_t) std::lround (2.0 * rate / 50.0);
    const auto end = x.size() - (size_t) latency;
    r.curveIn.assign (x.begin() + (std::ptrdiff_t) (end - length), x.begin() + (std::ptrdiff_t) end);
    r.curveOut.assign (y.begin() + (std::ptrdiff_t) (end - length + (size_t) latency), y.end());

    // A loop: for the same input value, the falling half of the sine gives another output than the rising half.
    // Each falling sample is compared with the rising half, read between its two nearest samples.
    std::vector<std::pair<float, float>> rising;

    for (size_t i = 1; i < length; ++i)
        if (r.curveIn[i] > r.curveIn[i - 1])
            rising.emplace_back (r.curveIn[i], r.curveOut[i]);

    std::sort (rising.begin(), rising.end());
    const auto outPeak = std::max (analysis::peak (r.curveOut.data(), (int) length), 1e-30);
    r.loopWidth = 0.0;

    for (size_t i = 1; i < length && rising.size() > 1; ++i)
    {
        const auto in = r.curveIn[i];

        if (r.curveIn[i] >= r.curveIn[i - 1] || in <= rising.front().first || in >= rising.back().first)
            continue;

        const auto above = std::lower_bound (rising.begin(), rising.end(), std::make_pair (in, -1e30f));
        const auto below = above - 1;
        const auto t = (in - below->first) / std::max (above->first - below->first, 1e-30f);
        const auto risingOut = below->second + t * (above->second - below->second);
        r.loopWidth = std::max (r.loopWidth, std::abs (r.curveOut[i] - risingOut) / outPeak);
    }
}

void measurePerformance (Player& player, const Settings& s, Results& r)
{
    const auto x = sine (1000.0, gainFor (-20.0), 1.0, s.sampleRate, 0);
    r.performance.clear();

    for (const auto size : performanceSizes (s.blockSize))
    {
        auto us = player.timeBlocks (x, size);

        // The first tenth warms up (caches, memory the plugin touches for the first time): left out.
        us.erase (us.begin(), us.begin() + (std::ptrdiff_t) (us.size() / 10));
        std::sort (us.begin(), us.end());

        Results::Performance p;
        p.blockSize = size;
        p.medianUs = us.empty() ? 0.0 : us[us.size() / 2];
        p.worstUs = us.empty() ? 0.0 : us.back();
        const auto blockUs = 1e6 * size / s.sampleRate;
        p.percent = 100.0 * p.medianUs / blockUs;
        p.worstPercent = 100.0 * p.worstUs / blockUs;
        r.performance.push_back (p);
    }
}

juce::String dbText (double db, int decimals = 1)
{
    return (db > 0.0 ? "+" : "") + juce::String (db, decimals);
}
} // namespace

std::vector<double> gateLevels()
{
    std::vector<double> dbs;

    for (int db = -100; db <= -30; db += 2)
        dbs.push_back (db);

    return dbs;
}

std::vector<int> performanceSizes (int blockSize)
{
    std::vector<int> sizes;

    for (auto size = 32; size <= blockSize; size *= 2)
    {
        sizes.push_back (size);

        if (size * 3 / 2 <= blockSize)
            sizes.push_back (size * 3 / 2);
    }

    return sizes;
}

std::vector<double> levelSweepDbs (const Settings& settings)
{
    std::vector<double> dbs;

    for (int db = std::min (settings.sweepFromDb, -40); db <= std::max (settings.sweepToDb, -39); ++db)
        dbs.push_back (db);

    return dbs;
}

Results run (juce::AudioProcessor& plugin, const Settings& settings, const std::function<bool (double)>& progress)
{
    Results r;
    r.pluginName = plugin.getName();
    r.stereoOut = plugin.getTotalNumOutputChannels() > 1;
    r.settings = settings;
    r.when = juce::Time::getCurrentTime();

    const auto reported = plugin.getLatencySamples();

    // Seconds of audio in all: the click, the sweeps, the level sweeps, the curve.
    const auto latencySeconds = reported / settings.sampleRate;
    const auto total = settings.quick ? (1.0 + latencySeconds) + (leadSeconds + sweepSeconds + 1.0 + latencySeconds)
                     : (1.0 + latencySeconds)
                     + (double) responseLevelsDb.size() * (leadSeconds + sweepSeconds + 1.0 + latencySeconds)
                     + (double) (levelSweepHz.size() * levelSweepDbs (settings).size()) * (leadSeconds + 0.4)
                     + (leadSeconds + settings.stepLowSeconds + settings.stepHighSeconds + settings.stepBackSeconds
                        + latencySeconds)                                                // steps
                     + (leadSeconds + 0.5 + latencySeconds) + (leadSeconds + 2.0 + latencySeconds)  // after loud
                     + (double) (gateLevels().size() + gateHalvings) * (leadSeconds + 0.3 + latencySeconds)
                     + (double) intermodLevelsDb.size() * (leadSeconds + 0.4 + latencySeconds)  // intermod
                     + (double) intermodLevelsDb.size() * (leadSeconds + 1.0 + latencySeconds)  // SMPTE
                     + (double) noiseLevelsDb.size() * (leadSeconds + noiseSeconds + latencySeconds)  // noise response
                     + (leadSeconds + 1.0 + latencySeconds) + (leadSeconds + 2.5 + latencySeconds)  // aliasing, noise
                     + std::floor (std::min (20000.0, 0.45 * settings.sampleRate) / aliasingSweepStepHz)
                           * (leadSeconds + 0.15 + latencySeconds)                         // aliasing sweep
                     + (double) performanceSizes (settings.blockSize).size()                   // CPU, 1 s per size
                     + (leadSeconds + 0.5 + latencySeconds);
    Player player (plugin, settings, progress, total);

    try
    {
        measureLatency (player, settings, reported, r);

        if (settings.quick)
        {
            r.levelResponses.push_back ({ -40.0, measureResponse (player, settings, r.measuredLatency, -40.0, r) });
            r.responseDb = r.levelResponses.back().db;
            plugin.reset();
            return r;
        }

        for (const auto levelDb : responseLevelsDb)
        {
            r.levelResponses.push_back ({ levelDb, measureResponse (player, settings, r.measuredLatency, levelDb, r) });

            if (levelDb == -40.0)
                r.responseDb = r.levelResponses.back().db;
        }

        splitEq (r);

        for (const auto levelDb : noiseLevelsDb)
            measureNoiseResponse (player, settings, r.measuredLatency, levelDb, r);

        for (const auto hz : levelSweepHz)
            r.levelSweeps.push_back (measureLevels (player, settings, hz));

        measureSteps (player, settings, r.measuredLatency, r);
        measureAfterLoud (player, settings, r.measuredLatency, r);
        measureGate (player, settings, r.measuredLatency, r);
        measureIntermod (player, settings, r.measuredLatency, r);
        measureSmpte (player, settings, r.measuredLatency, r);
        measureAliasing (player, settings, r.measuredLatency, r);
        measureNoise (player, settings, r.measuredLatency, r);
        measureCurve (player, settings, r.measuredLatency, r);
        measurePerformance (player, settings, r);
        r.model = model::fit (r);
    }
    catch (const Cancelled&)
    {
        r.cancelled = true;
    }

    plugin.reset();
    return r;
}

juce::String Results::summary() const
{
    if (error.isNotEmpty())
        return error;

    juce::String s;
    s << pluginName << " at " << juce::String (settings.sampleRate, 0) << " Hz, blocks of " << settings.blockSize << "\n";

    if (cancelled)
        return s + "Cancelled.\n";

    s << "\nLatency: " << measuredLatency << " samples measured (click), " << reportedLatency << " reported";

    if (! latencyFound)
        s << "  (no click came out: using the reported one)";
    else if (measuredLatency != reportedLatency)
        s << "  (they differ!)";

    s << "\n\nResponse (sweep), dB, at each sweep level (-40 dBFS = the small-signal one):\n       Hz";

    for (const auto& level : levelResponses)
        s << juce::String (dbText (level.levelDb, 0) + " dBFS").paddedLeft (' ', 11);

    s << "\n";

    for (const auto hz : { 50.0, 100.0, 200.0, 500.0, 1000.0, 2000.0, 5000.0, 10000.0, 15000.0 })
    {
        s << "  " << juce::String ((int) std::round (hz)).paddedLeft (' ', 7);

        for (const auto& level : levelResponses)
            s << dbText (valueAt (responseHz, level.db, hz), 2).paddedLeft (' ', 11);

        s << "\n";
    }

    if (! stereoOut)
        s << "\nStereo: one output channel (mono).\n";
    else
    {
        auto difference = 0.0, sideAt1k = valueAt (responseHz, sideDb, 1000.0) - valueAt (responseHz, midDb, 1000.0);

        for (size_t i = 0; i < responseHz.size() && i < rightDb.size(); ++i)
            if (responseHz[i] >= 20.0 && responseHz[i] <= 20000.0)
                difference = std::max (difference, std::abs (rightDb[i] - responseDb[i]));

        s << "\nStereo (the same signal into both inputs): right differs from left by at most " << juce::String (difference, 2)
          << " dB (20 Hz to 20 kHz); at 1 kHz side is " << (sideAt1k < -150.0 ? juce::String ("silent") : juce::String (-sideAt1k, 1) + " dB below mid")
          << (difference < 0.01 && sideAt1k < -100.0 ? " (mono out: both sides the same)" : juce::String()) << "\n";
    }

    if (settings.quick)
        return s + "\nQuick measuring (Repeat quickly): only the click and the -40 dBFS sweep (Response, Phase, Stereo). "
                   "Measure without it for everything else.\n";

    s << "\nWhere is the EQ? From -40 to " << dbText (responseLevelsDb.back(), 0) << " dBFS the gain drops by "
      << juce::String (loudCompressionDb, 1) << " dB on average, and the shape changes by " << juce::String (eqChangeDb, 1)
      << " dB (50 Hz to 3 kHz; above that, aliasing can ripple a loud sweep).\n";

    if (! clipsEnoughToSplit())
        s << "  The loudest sweep hardly clips (less than 3 dB), so it can not be told.\n";
    else if (! hasEqBeforeClipping())
        s << "  The shape stays when it clips: any EQ is AFTER the clipping.\n";
    else
    {
        s << "  The shape changes when it clips: there is EQ BEFORE the clipping.\n"
          << "  A guess (best where the loudest sweep clips hard), dB:\n"
          << "       Hz   before (0 at 1 kHz)   after\n";

        for (const auto hz : { 50.0, 100.0, 200.0, 500.0, 1000.0, 2000.0, 5000.0, 10000.0 })
            s << "  " << juce::String ((int) std::round (hz)).paddedLeft (' ', 7)
              << dbText (valueAt (responseHz, preEqDb, hz), 2).paddedLeft (' ', 16)
              << dbText (valueAt (responseHz, postEqDb, hz), 2).paddedLeft (' ', 12) << "\n";
    }

    for (const auto& sweep : levelSweeps)
    {
        s << "\nLevel sweep at " << juce::String (sweep.hz, 0) << " Hz: small-signal gain "
          << dbText (sweep.smallSignalGainDb, 2) << " dB; 1 dB compression at "
          << (sweep.compressionInDb ? dbText (*sweep.compressionInDb) + " dBFS in" : juce::String ("none"))
          << "; THD 1% at "
          << (sweep.thdOnePercentInDb ? dbText (*sweep.thdOnePercentInDb) + " dBFS in" : juce::String ("none")) << "\n";
        s << "   in dBFS   gain dB   THD %    even-odd dB   H2 .. H9 dB\n";

        for (const auto& p : sweep.points)
        {
            if ((int) p.inDb % 6 != 0)
                continue;

            s << "   " << dbText (p.inDb, 0).paddedLeft (' ', 6) << "   " << dbText (p.gainDb, 2).paddedLeft (' ', 7)
              << "   " << juce::String (p.thdPercent, 2).paddedLeft (' ', 6)
              << "   " << dbText (p.evenOddDb, 1).paddedLeft (' ', 7) << "     ";

            for (const auto h : p.harmonicsDb)
                s << juce::String (juce::roundToInt (std::max (h, -199.0))).paddedLeft (' ', 5);

            s << "\n";
        }
    }

    s << "\nHarmonics by input frequency (from the sweeps), dB against the fundamental. A plugin that aliases leaks\n"
         "into these, more toward high frequencies (Test FX's hard clip without oversampling: H2 that is not there\n"
         "reads -57 dB at 1 kHz and -30 dB at 5 kHz), so low values there are not to be trusted:\n"
      << "  sweep dBFS    H2 at 100 Hz   1 kHz   3 kHz     H3 at 100 Hz   1 kHz   3 kHz     THD (H2-H7) at 100 Hz   1 kHz   3 kHz, dB\n";

    for (const auto& h : harmonicResponses)
    {
        s << "  " << dbText (h.levelDb, 0).paddedLeft (' ', 6) << "      ";

        for (const auto* line : { &h.orders[0], &h.orders[1], &h.thd })
        {
            for (const auto hz : { 100.0, 1000.0, 3000.0 })
                s << juce::String (juce::roundToInt (std::max (valueAt (line->hz, line->db, hz), -199.0))).paddedLeft (' ', hz == 100.0 ? 10 : 8);

            s << "     ";
        }

        s << "\n";
    }

    s << "\nIntermodulation: 1 kHz + 1.2 kHz, each at half the level; products against one tone, dB:\n"
      << "  level dBFS    IMD %    200 Hz (f2-f1)   800 Hz (2f1-f2)   1400 Hz (2f2-f1)\n";

    for (const auto& im : intermod)
        s << "  " << dbText (im.levelDb, 0).paddedLeft (' ', 6) << juce::String (im.imdPercent, 3).paddedLeft (' ', 12)
          << juce::String (juce::roundToInt (std::max (im.differenceDb, -199.0))).paddedLeft (' ', 14)
          << juce::String (juce::roundToInt (std::max (im.lowDb, -199.0))).paddedLeft (' ', 18)
          << juce::String (juce::roundToInt (std::max (im.highDb, -199.0))).paddedLeft (' ', 18) << "\n";

    s << "\nSMPTE intermodulation: 60 Hz + 7 kHz at 4:1; sidebands 7 kHz +- n x 60 Hz (n = 1 to 10) against 7 kHz:\n";

    for (const auto& m : smpte)
        s << "  " << dbText (m.levelDb, 0).paddedLeft (' ', 6) << " dBFS   IMD " << juce::String (m.imdPercent, 3) << "%\n";

    s << "\nAliasing: 5 kHz at 0 dBFS; everything that is not a harmonic of it: " << dbText (aliasingDb, 1)
      << " dB against the fundamental; the strongest at " << juce::String (juce::roundToInt (aliasingPeakHz)) << " Hz, "
      << dbText (aliasingPeakDb, 1) << " dB (this measure can not go below about -88 dB)\n";

    s << "Noise floor (silence in): " << (noiseRmsDb <= -199.0 ? juce::String ("silent") : dbText (noiseRmsDb, 1) + " dBFS RMS")
      << (noiseRmsDb <= -199.0 ? juce::String() : "; the strongest line at " + juce::String (juce::roundToInt (noisePeakHz))
                                                     + " Hz, " + dbText (noisePeakDb, 1) + " dBFS")
      << "\n";

    const auto msText = [] (const std::optional<double>& ms)
    { return ms ? juce::String (*ms, 1) + " ms" : juce::String ("none (moves less than 0.5 dB)"); };

    s << "\nMemory (1 kHz). \"At once\" = 5 ms after a change; times are time constants from there to 63% of the rest\n"
         "(changes faster than about 3 ms count as at once).\n"
      << "  Steps " << dbText (settings.stepLowDb, 0) << " -> " << dbText (settings.stepHighDb, 0) << " -> "
      << dbText (settings.stepLowDb, 0) << " dBFS (" << juce::String (settings.stepLowSeconds, 2) << " / "
      << juce::String (settings.stepHighSeconds, 2) << " / " << juce::String (settings.stepBackSeconds, 2)
      << " s), gain against before:\n"
      << "    step up:   " << dbText (stepUpInstantDb, 2) << " dB at once, " << dbText (stepUpSettledDb, 2)
      << " dB at the end; attack " << msText (attackMs) << "\n"
      << "    step down: " << dbText (stepDownInstantDb, 2) << " dB at once, " << dbText (stepDownSettledDb, 2)
      << " dB at the end; release " << msText (releaseMs) << "\n"
      << "  A soft note (-30 dBFS) right after 1 s at 0 dBFS: gain " << dbText (afterLoudChangeDb, 2)
      << " dB against alone; THD " << juce::String (afterLoudThdPercent, 2) << "% (alone "
      << juce::String (aloneThdPercent, 2) << "%); "
      << (recoveryMs ? "back with " + juce::String (*recoveryMs, 1) + " ms" : juce::String ("no change to speak of"))
      << "\n  Gate: "
      << (gateThresholdDb ? "quiet signals vanish below " + dbText (*gateThresholdDb, 2) + " dBFS peak (20 dB or more down)"
                          : juce::String ("none from -100 to -30 dBFS"))
      << "\n";

    s << "\nInput-to-output curve (50 Hz, 0 dBFS): "
      << (isLoop() ? "a LOOP, not a line (gap " + juce::String (100.0 * loopWidth, 1)
                         + "% of the output peak): filters before or after the clipping, or a memory effect"
                   : juce::String ("a line (gap ") + juce::String (100.0 * loopWidth, 2) + "% of the output peak)")
      << "\n";

    if (! performance.empty())
    {
        s << "\nCPU on this PC (a 1 kHz tone; time per processBlock; 100% = it takes all the time the block lasts):\n"
          << "  block   median us   worst us   median %   worst %\n";

        for (const auto& p : performance)
            s << juce::String (p.blockSize).paddedLeft (' ', 7) << juce::String (p.medianUs, 1).paddedLeft (' ', 12)
              << juce::String (p.worstUs, 1).paddedLeft (' ', 11) << juce::String (p.percent, 2).paddedLeft (' ', 11)
              << juce::String (p.worstPercent, 2).paddedLeft (' ', 10) << "\n";
    }

    if (! model.found)
        return s;

    const auto& m = model;
    s << "\nModel: EQ before -> a clipping curve with no memory -> EQ after (\"Wiener-Hammerstein\").\n"
      << "  EQ before: " << (hasEqBeforeClipping() ? "the guess above" : "none (all EQ after the curve)") << "\n";

    if (m.clips)
        s << "  Curve: clips at " << dbText (analysis::toDb (m.curve.clip), 1) << " dBFS (the peak of a 1 kHz input sine); knee "
          << juce::String (m.curve.knee, 1) << ", " << model::kneeText (m.curve.knee) << "; the + side clips "
          << dbText (std::round (10.0 * analysis::toDb (m.curve.asymmetry)) / 10.0 + 0.0, 1) << " dB higher than the - side\n";
    else
        s << "  Curve: it does not clip at the measured levels (up to +6 dBFS): the model is the EQ alone\n";

    s << "  How far off the model is (model minus measured):\n"
      << "    response at each sweep level, 30 Hz to " << juce::String (model::errorTopHz / 1000.0, 0)
      << " kHz (not used for the fit): RMS " << juce::String (m.responseRmsDb, 2) << " dB, worst "
      << dbText (m.responseWorstDb, 2) << " dB (" << juce::String (juce::roundToInt (m.responseWorstHz)) << " Hz, "
      << dbText (m.responseWorstLevelDb, 0) << " dBFS)\n"
      << "    level sweeps, gain of the fundamental: RMS " << juce::String (m.gainRmsDb, 2) << " dB, worst "
      << dbText (m.gainWorstDb, 2) << " dB (" << juce::String (m.gainWorstHz, 0) << " Hz, " << dbText (m.gainWorstInDb, 0)
      << " dBFS in)\n"
      << "    level sweeps, THD (below 0.1% counts as 0.1%): worst " << dbText (m.thdWorstDb, 1) << " dB ("
      << juce::String (m.thdWorstHz, 0) << " Hz, " << dbText (m.thdWorstInDb, 0) << " dBFS in)\n";

    if (attackMs || releaseMs || recoveryMs || gateThresholdDb)
        s << "  This plugin has memory (see Memory above): the model can not follow its attack, release or gate.\n";

    return s;
}
} // namespace measure
