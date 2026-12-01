#include "CustomAmp.h"

#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_dsp/juce_dsp.h>

#include <cmath>
#include <complex>

namespace customamp
{
namespace
{
double toDb (double gain)
{
    return 20.0 * std::log10 (std::max (gain, 1e-30));
}

double gainFor (double db)
{
    return std::pow (10.0, db / 20.0);
}

// values (dB on hz) read between the two nearest points on a log frequency axis; the end values beyond the ends.
double dbAt (const std::vector<double>& hz, const std::vector<double>& db, double at)
{
    if (hz.empty())
        return 0.0;

    if (at <= hz.front())
        return db.front();

    if (at >= hz.back())
        return db.back();

    const auto i = (size_t) (std::upper_bound (hz.begin(), hz.end(), at) - hz.begin()) - 1;
    const auto t = std::log (at / hz[i]) / std::log (hz[i + 1] / hz[i]);
    return db[i] + t * (db[i + 1] - db[i]);
}

const juce::StringArray kinds { "highpass1", "lowpass1", "highpass", "lowpass", "lowshelf", "highshelf", "peak" };

// A band's numbers for the search: log2 of the frequency, then the gain (shelves, peak), then log2 of q (highpass,
// lowpass, peak).
bool hasGain (const juce::String& kind)  { return kind == "lowshelf" || kind == "highshelf" || kind == "peak"; }
bool hasQ (const juce::String& kind)     { return kind == "highpass" || kind == "lowpass" || kind == "peak"; }

std::vector<double> numbersOf (const Band& b)
{
    std::vector<double> x { std::log2 (b.freq) };

    if (hasGain (b.kind))
        x.push_back (b.gainDb);

    if (hasQ (b.kind))
        x.push_back (std::log2 (b.q));

    return x;
}

Band bandFrom (const juce::String& kind, const std::vector<double>& x)
{
    Band b;
    b.kind = kind;
    b.freq = std::pow (2.0, juce::jlimit (std::log2 (20.0), std::log2 (20000.0), x[0]));
    size_t i = 1;

    if (hasGain (kind))
        b.gainDb = juce::jlimit (-24.0, 24.0, x[i++]);

    if (hasQ (kind))
        b.q = std::pow (2.0, juce::jlimit (std::log2 (0.3), std::log2 (8.0), x[i]));

    return b;
}

std::vector<double> stepsFor (const juce::String& kind)
{
    std::vector<double> step { 0.5 };

    if (hasGain (kind))
        step.push_back (2.0);

    if (hasQ (kind))
        step.push_back (0.5);

    return step;
}

// What the bands should match: the EQ before on its points from fitFromHz to fitToHz.
struct Target
{
    std::vector<double> hz, db;
};

// The bands' sum at each target point, dB, leaving out band `skip`.
std::vector<double> sumOf (const std::vector<Band>& bands, const Target& t, size_t skip = SIZE_MAX)
{
    std::vector<double> sum (t.hz.size(), 0.0);

    for (size_t k = 0; k < bands.size(); ++k)
        if (k != skip)
            for (size_t i = 0; i < t.hz.size(); ++i)
                sum[i] += bandDb (bands[k], t.hz[i]);

    return sum;
}

// How far the fixed bands (their sum at each point: `others`) and `band` (if any) are from the target (RMS, dB),
// with the level that fits best (the mean of what is left).
double miss (const std::vector<double>& others, const Band* band, const Target& t, double* level = nullptr)
{
    std::vector<double> rest (t.hz.size());
    double mean = 0.0;

    for (size_t i = 0; i < t.hz.size(); ++i)
    {
        rest[i] = t.db[i] - others[i] - (band != nullptr ? bandDb (*band, t.hz[i]) : 0.0);
        mean += rest[i] / (double) t.hz.size();
    }

    double sum = 0.0;

    for (const auto r : rest)
        sum += (r - mean) * (r - mean);

    if (level != nullptr)
        *level = mean;

    return std::sqrt (sum / (double) std::max<size_t> (1, rest.size()));
}

double miss (const std::vector<Band>& bands, const Target& t, double* level = nullptr)
{
    return miss (sumOf (bands, t), nullptr, t, level);
}

// Refines `band` with the others fixed.
Band refine (const Band& band, const std::vector<double>& others, const Target& t)
{
    const auto cost = [&] (const std::vector<double>& x)
    {
        const auto trial = bandFrom (band.kind, x);
        return miss (others, &trial, t);
    };

    return bandFrom (band.kind, model::nelderMead (numbersOf (band), stepsFor (band.kind), cost, 200));
}

// Bands one at a time: each time the kind and place that take away the most of what is left, then every band again
// with the others fixed. The first band is always of kind `first`. Stops at 6 bands, below 0.05 dB RMS, or when a
// band helps less than 0.05 dB (the EQ split itself is only good to about 0.1 dB: smaller steps chase its errors).
std::vector<Band> fitBandsFrom (const juce::String& first, const Target& t, double& level, double& rms)
{
    std::vector<Band> bands;
    rms = miss (bands, t, &level);

    while (bands.size() < 6 && rms > 0.05)
    {
        const auto others = sumOf (bands, t);
        Band best;
        auto bestRms = rms;

        for (const auto& kind : kinds)
        {
            if (bands.empty() && kind != first)
                continue;

            // The best start on a grid (every third of an octave), then the search from there.
            auto startRms = 1e30;
            Band start;

            for (double hz = 20.0; hz <= 20000.0; hz *= std::pow (2.0, 1.0 / 3.0))
                for (const auto gainDb : hasGain (kind) ? std::vector<double> { -12.0, -6.0, -3.0, 3.0, 6.0, 12.0 } : std::vector<double> { 0.0 })
                    for (const auto q : hasQ (kind) ? std::vector<double> { 0.7, 1.4, 2.8 } : std::vector<double> { 0.707 })
                    {
                        const Band trial { kind, hz, q, gainDb };
                        const auto r = miss (others, &trial, t);

                        if (r < startRms)
                        {
                            startRms = r;
                            start = trial;
                        }
                    }

            const auto refined = refine (start, others, t);
            const auto r = miss (others, &refined, t);

            if (r < bestRms)
            {
                bestRms = r;
                best = refined;
            }
        }

        if (best.kind.isEmpty() || bestRms > rms - 0.05)
            break;

        bands.push_back (best);

        for (int pass = 0; pass < 3; ++pass)
            for (size_t i = 0; i < bands.size(); ++i)
                bands[i] = refine (bands[i], sumOf (bands, t, i), t);

        rms = miss (bands, t, &level);
    }

    return bands;
}

// One band at a time picks greedily: one wide band can take the first step and leave a worse story (a high-pass and
// a peak came out as four bands). So every kind gets to go first, and the result that is good with the fewest bands
// wins: each band counts as 0.05 dB RMS more.
std::vector<Band> fitBands (const Target& t, double& level, double& rms)
{
    std::vector<Band> best;
    auto bestScore = 1e30;

    for (const auto& first : kinds)
    {
        double l = 0.0, r = 0.0;
        auto bands = fitBandsFrom (first, t, l, r);
        const auto score = r + 0.05 * (double) bands.size();

        if (score < bestScore)
        {
            bestScore = score;
            best = bands;
            level = l;
            rms = r;
        }
    }

    return best;
}

// A minimum-phase impulse response with the magnitude db (on hz) at this rate: the real cepstrum of the log
// magnitude, folded onto positive times (Oppenheim and Schafer). The last 2048 samples fade out.
std::vector<float> minimumPhase (const std::vector<double>& hz, const std::vector<double>& db, double rate)
{
    constexpr int order = 15;
    constexpr int n = 1 << order;
    juce::dsp::FFT fft (order);
    std::vector<juce::dsp::Complex<float>> a ((size_t) n), b ((size_t) n);

    for (int k = 0; k < n; ++k)
    {
        const auto f = (k <= n / 2 ? k : n - k) * rate / n;
        a[(size_t) k] = { (float) (std::log (10.0) * dbAt (hz, db, f) / 20.0), 0.0f };
    }

    fft.perform (a.data(), b.data(), true);  // the cepstrum (JUCE's inverse divides by n)

    for (int k = 0; k < n; ++k)
        a[(size_t) k] = { b[(size_t) k].real() * (k == 0 || k == n / 2 ? 1.0f : (k < n / 2 ? 2.0f : 0.0f)), 0.0f };

    fft.perform (a.data(), b.data(), false);

    for (auto& v : b)
        v = std::exp (std::complex<float> (v));

    fft.perform (b.data(), a.data(), true);
    std::vector<float> ir ((size_t) irLength);
    constexpr int fade = 2048;

    for (int i = 0; i < irLength; ++i)
    {
        const auto t = i < irLength - fade ? 1.0 : 0.5 * (1.0 + std::cos (juce::MathConstants<double>::pi * (i - (irLength - fade)) / fade));
        ir[(size_t) i] = (float) (a[(size_t) i].real() * t);
    }

    return ir;
}

juce::var bandVar (const Band& b)
{
    auto* o = new juce::DynamicObject();
    o->setProperty ("kind", b.kind);
    o->setProperty ("freq", std::round (b.freq * 10.0) / 10.0);

    if (hasGain (b.kind))
        o->setProperty ("gain_db", std::round (b.gainDb * 1000.0) / 1000.0);

    if (hasQ (b.kind))
        o->setProperty ("q", std::round (b.q * 10000.0) / 10000.0);

    return o;
}
} // namespace

double bandDb (const Band& b, double hz)
{
    using C = std::complex<double>;
    const auto x = hz / b.freq;

    if (b.kind == "highpass1")
        return toDb (x / std::sqrt (1.0 + x * x));

    if (b.kind == "lowpass1")
        return toDb (1.0 / std::sqrt (1.0 + x * x));

    // The cookbook filters' analog forms (R. Bristow-Johnson), s on the band's frequency.
    const C s (0.0, x);
    const auto a = std::pow (10.0, b.gainDb / 40.0), q = b.q, shelf = std::sqrt (a) / q;
    C h;

    if (b.kind == "lowpass")
        h = 1.0 / (s * s + s / q + 1.0);
    else if (b.kind == "highpass")
        h = s * s / (s * s + s / q + 1.0);
    else if (b.kind == "peak")
        h = (s * s + s * a / q + 1.0) / (s * s + s / (a * q) + 1.0);
    else if (b.kind == "lowshelf")
        h = a * (s * s + shelf * s + a) / (a * s * s + shelf * s + 1.0);
    else  // highshelf
        h = a * (a * s * s + shelf * s + 1.0) / (s * s + shelf * s + a);

    return toDb (std::abs (h));
}

double preDb (const Preset& p, double hz)
{
    auto db = p.eqLevelDb;

    for (const auto& b : p.bands)
        db += bandDb (b, hz);

    return db;
}

Preset make (const measure::Results& r)
{
    Preset p;
    const auto& m = r.model;

    if (! m.found)
        return p;

    if (r.hasEqBeforeClipping())
    {
        Target t;

        for (size_t i = 0; i < r.responseHz.size(); i += 2)  // every 1/24 octave is plenty for bands
            if (r.responseHz[i] >= fitFromHz && r.responseHz[i] <= fitToHz)
            {
                t.hz.push_back (r.responseHz[i]);
                t.db.push_back (m.preDb[i]);
            }

        p.bands = fitBands (t, p.eqLevelDb, p.fitRmsDb);
    }

    // The curve: the drive brings the clip level to 1, so a symmetric hard clip is exactly the "hard" curve, and the
    // custom curve's top and bottom are the two sides' clip levels.
    const auto clipDb = toDb (m.curve.clip);
    p.driveDb = juce::jlimit (-12.0, 60.0, -clipDb);
    const auto level = gainFor (p.driveDb) * m.curve.clip;
    p.hard = m.curve.knee >= 30.0 && std::abs (toDb (m.curve.asymmetry)) < 0.1 && std::abs (p.driveDb + clipDb) < 1e-9;
    p.top = juce::jlimit (0.05, 20.0, level * std::sqrt (m.curve.asymmetry));
    p.bottom = juce::jlimit (0.05, 20.0, level / std::sqrt (m.curve.asymmetry));
    p.kneeCapped = ! p.hard && m.curve.knee > 8.0;
    p.softness = juce::jlimit (0.0, 1.0, 1.0 - std::log2 (m.curve.knee) / 3.0);  // custom-amp's power is 2^(3 (1 - softness))

    // The EQ after: the small-signal response without the EQ before, the curve's own bend at -40 dBFS and the drive.
    p.postDb.resize (r.responseHz.size());

    for (size_t i = 0; i < r.responseHz.size(); ++i)
    {
        const auto pre = preDb (p, r.responseHz[i]);
        p.postDb[i] = r.responseDb[i] - pre - model::fundamentalDb (m.curve, gainFor (pre) * gainFor (-40.0)) - p.driveDb;
    }

    return p;
}

juce::String save (const measure::Results& r, const juce::File& folder)
{
    if (! r.model.found)
        return {};

    const auto p = make (r);
    const auto& m = r.model;

    juce::Array<juce::var> chain;

    if (! p.bands.empty())
    {
        auto* eq = new juce::DynamicObject();
        eq->setProperty ("type", "eq");
        juce::Array<juce::var> bands;

        for (const auto& b : p.bands)
            bands.add (bandVar (b));

        eq->setProperty ("bands", bands);
        eq->setProperty ("level_db", std::round (p.eqLevelDb * 1000.0) / 1000.0);
        chain.add (eq);
    }

    auto* gain = new juce::DynamicObject();
    gain->setProperty ("type", "gain");
    gain->setProperty ("drive_db", std::round (p.driveDb * 1000.0) / 1000.0);
    gain->setProperty ("coupling_nf", 0);  // no input capacitor: the measured low end is all in the EQs

    if (p.hard)
    {
        gain->setProperty ("curve", "hard");
    }
    else
    {
        gain->setProperty ("curve", "custom");
        gain->setProperty ("top", std::round (p.top * 10000.0) / 10000.0);
        gain->setProperty ("top_softness", std::round (p.softness * 1000.0) / 1000.0);
        gain->setProperty ("bottom", std::round (p.bottom * 10000.0) / 10000.0);
        gain->setProperty ("bottom_softness", std::round (p.softness * 1000.0) / 1000.0);
    }

    chain.add (gain);

    auto* ir = new juce::DynamicObject();
    ir->setProperty ("type", "ir");
    ir->setProperty ("file", irFileName);
    chain.add (ir);

    juce::String notes;
    notes << "Made by Inspector " << INSPECTOR_VERSION << " from measurements of " << r.pluginName << " at "
          << juce::String (r.settings.sampleRate, 0) << " Hz, " << r.when.formatted ("%Y-%m-%d") << ": EQ before ("
          << (p.bands.empty() ? juce::String ("none") : juce::String ((int) p.bands.size()) + " bands, " + juce::String (p.fitRmsDb, 2) + " dB RMS from the measured guess")
          << ") -> clipping curve (knee " << juce::String (m.curve.knee, 1)
          << (p.kneeCapped ? ", here softness 0 = knee 8, custom-amp's hardest" : juce::String())
          << ") -> EQ after (the IR). The model was " << juce::String (m.responseRmsDb, 2)
          << " dB RMS off the measured responses. No memory: no attack, release or sag. For your own learning only: "
             "do not publish models of paid plugins.";

    auto* preset = new juce::DynamicObject();
    preset->setProperty ("name", "Model of " + r.pluginName);
    preset->setProperty ("notes", notes);
    preset->setProperty ("auto_level", false);
    preset->setProperty ("chain", chain);

    const auto json = juce::JSON::toString (juce::var (preset), juce::JSON::FormatOptions {}.withMaxDecimalPlaces (4));

    if (! folder.getChildFile (presetFileName).replaceWithText (json))
        return "Could not write " + juce::String (presetFileName);

    const auto samples = minimumPhase (r.responseHz, p.postDb, r.settings.sampleRate);
    juce::AudioBuffer<float> buffer (1, (int) samples.size());
    buffer.copyFrom (0, 0, samples.data(), (int) samples.size());

    const auto wav = folder.getChildFile (irFileName);
    wav.deleteFile();
    std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::FileOutputStream> (wav);
    auto writer = juce::WavAudioFormat().createWriterFor (stream, juce::AudioFormatWriterOptions {}
                                                                      .withSampleRate (r.settings.sampleRate)
                                                                      .withNumChannels (1)
                                                                      .withBitsPerSample (32)
                                                                      .withSampleFormat (juce::AudioFormatWriterOptions::SampleFormat::floatingPoint));

    if (writer == nullptr || ! writer->writeFromAudioSampleBuffer (buffer, 0, buffer.getNumSamples()))
        return "Could not write " + juce::String (irFileName);

    return {};
}
} // namespace customamp
