#include "Model.h"

#include "Measure.h"

#include <juce_core/juce_core.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <functional>

namespace model
{
namespace
{
constexpr double twoPi = juce::MathConstants<double>::twoPi;
constexpr int maxHarmonic = 9;
// One period of the input sine through the curve. Plenty for H1 to H9, even of a hard clip.
constexpr int periodPoints = 128;
// Below this, a THD or a harmonic counts as "not there" when the model is compared (0.1%).
constexpr double floorDb = -60.0;

double toDb (double gain)
{
    return 20.0 * std::log10 (std::max (gain, 1e-30));
}

double gainFor (double db)
{
    return std::pow (10.0, db / 20.0);
}

double square (double x)
{
    return x * x;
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

struct Tables
{
    std::array<double, periodPoints> sine {};
    std::array<std::array<std::complex<double>, periodPoints>, maxHarmonic + 1> turn {};  // e^(-i k t)
};

const Tables& tables()
{
    static const Tables t = []
    {
        Tables made;

        for (int n = 0; n < periodPoints; ++n)
        {
            const auto angle = twoPi * n / periodPoints;
            made.sine[(size_t) n] = std::sin (angle);

            for (int k = 1; k <= maxHarmonic; ++k)
                made.turn[(size_t) k][(size_t) n] = std::polar (1.0, -k * angle);
        }

        return made;
    }();

    return t;
}

// The peak amplitudes of harmonics 1 to `count` of curve (u sin t). The curve is worked out for one quarter of the
// period on each side only: the other quarters repeat those values.
std::array<double, maxHarmonic + 1> harmonicsOf (const Curve& curve, double u, int count)
{
    const auto& t = tables();
    constexpr auto quarter = periodPoints / 4, half = periodPoints / 2;
    std::array<double, quarter + 1> up {}, down {};

    for (int n = 0; n <= quarter; ++n)
    {
        up[(size_t) n] = curve (u * t.sine[(size_t) n]);
        down[(size_t) n] = curve (-u * t.sine[(size_t) n]);
    }

    std::array<double, periodPoints> y {};

    for (int n = 0; n < periodPoints; ++n)
    {
        if (n <= quarter)
            y[(size_t) n] = up[(size_t) n];
        else if (n < half)
            y[(size_t) n] = up[(size_t) (half - n)];
        else if (n <= half + quarter)
            y[(size_t) n] = down[(size_t) (n - half)];
        else
            y[(size_t) n] = down[(size_t) (periodPoints - n)];
    }

    std::array<double, maxHarmonic + 1> amplitudes {};

    for (int k = 1; k <= count; ++k)
    {
        std::complex<double> sum;

        for (int n = 0; n < periodPoints; ++n)
            sum += y[(size_t) n] * t.turn[(size_t) k][(size_t) n];

        amplitudes[(size_t) k] = 2.0 * std::abs (sum) / periodPoints;
    }

    return amplitudes;
}

// The curve's gain for the fundamental of a sine of peak u (its "describing function"), dB.
double fundamentalDb (const Curve& curve, double u)
{
    u = std::max (u, 1e-12);
    return toDb (harmonicsOf (curve, u, 1)[1] / u);
}

const auto smallSignalLevel = gainFor (-40.0);  // the level of Results::responseDb: it may already bend a little

// One level sweep, with the EQ before and the small-signal response at each of its harmonics (index k).
struct Tone
{
    const measure::LevelSweep* sweep = nullptr;
    int count = 1;  // the fundamental and the harmonics that were measured
    std::array<double, maxHarmonic + 1> pre {}, smallDb {};
    std::vector<size_t> used;  // the points to fit: above the noise and the gate
};

// The EQ after at each of the tone's harmonics, dB: the small-signal response without the EQ before, and without the
// curve's own bend at -40 dBFS.
std::array<double, maxHarmonic + 1> postDbs (const Curve& curve, const Tone& tone)
{
    std::array<double, maxHarmonic + 1> post {};

    for (int k = 1; k <= tone.count; ++k)
        post[(size_t) k] = tone.smallDb[(size_t) k] - toDb (tone.pre[(size_t) k])
                         - fundamentalDb (curve, tone.pre[(size_t) k] * smallSignalLevel);

    return post;
}

struct Predicted
{
    double gainDb = 0.0, thdPercent = 0.0, h2Db = -200.0;
};

Predicted predict (const Curve& curve, const Tone& tone, const std::array<double, maxHarmonic + 1>& post, double inDb)
{
    const auto u = std::max (tone.pre[1] * gainFor (inDb), 1e-12);
    const auto h = harmonicsOf (curve, u, tone.count);
    Predicted p;
    p.gainDb = toDb (tone.pre[1]) + post[1] + toDb (h[1] / u);
    double sum = 0.0;

    for (int k = 2; k <= tone.count; ++k)
    {
        const auto db = post[(size_t) k] - post[1] + toDb (h[(size_t) k] / std::max (h[1], 1e-30));
        sum += square (gainFor (db));

        if (k == 2)
            p.h2Db = db;
    }

    p.thdPercent = 100.0 * std::sqrt (sum);
    return p;
}

double thdDb (double percent)
{
    return std::max (toDb (percent / 100.0), floorDb);
}

// Squared misses over the level sweeps: the fundamental's gain counts fully; THD and H2 (below 0.1% they count as
// 0.1%) a quarter. `every`: only every so many points, for the rough first search.
double cost (const Curve& curve, const std::vector<Tone>& tones, size_t every)
{
    double sum = 0.0;

    for (const auto& tone : tones)
    {
        const auto post = postDbs (curve, tone);

        for (size_t n = 0; n < tone.used.size(); n += every)
        {
            const auto& point = tone.sweep->points[tone.used[n]];
            const auto m = predict (curve, tone, post, point.inDb);
            const auto measuredH2 = point.harmonicsDb.empty() ? -200.0 : point.harmonicsDb[0];
            sum += square (m.gainDb - point.gainDb)
                 + 0.25 * (square (thdDb (m.thdPercent) - thdDb (point.thdPercent))
                           + square (std::max (m.h2Db, floorDb) - std::max (measuredH2, floorDb)));
        }
    }

    return sum;
}

// The fit's numbers: the clip level in dB, the asymmetry in dB and log2 of the knee, kept within sensible limits.
using Guess = std::array<double, 3>;

Curve curveFor (const Guess& g)
{
    Curve c;
    c.clip = gainFor (juce::jlimit (-100.0, 40.0, g[0]));
    c.asymmetry = gainFor (juce::jlimit (-20.0, 20.0, g[1]));
    c.knee = std::pow (2.0, juce::jlimit (0.0, 6.65, g[2]));  // 1 to 100
    return c;
}

// The downhill simplex search (Nelder and Mead) from `start`, with a first step of `step` in each number. It stops
// when its corners cost the same to within 1e-6 dB squared.
Guess nelderMead (const Guess& start, const Guess& step, const std::function<double (const Guess&)>& cost, int iterations)
{
    std::array<Guess, 4> p;
    std::array<double, 4> c {};

    for (size_t i = 0; i < 4; ++i)
    {
        p[i] = start;

        if (i > 0)
            p[i][i - 1] += step[i - 1];

        c[i] = cost (p[i]);
    }

    for (int it = 0; it < iterations; ++it)
    {
        std::array<size_t, 4> order { 0, 1, 2, 3 };
        std::sort (order.begin(), order.end(), [&c] (size_t a, size_t b) { return c[a] < c[b]; });
        const auto best = order[0], second = order[2], worst = order[3];

        if (c[worst] - c[best] < 1e-6)
            break;

        Guess centre {};

        for (size_t i = 0; i < 3; ++i)
            for (size_t d = 0; d < 3; ++d)
                centre[d] += p[order[i]][d] / 3.0;

        const auto along = [&] (double t)
        {
            Guess q;

            for (size_t d = 0; d < 3; ++d)
                q[d] = centre[d] + t * (p[worst][d] - centre[d]);

            return q;
        };

        const auto reflected = along (-1.0);
        const auto reflectedCost = cost (reflected);

        if (reflectedCost < c[best])
        {
            const auto expanded = along (-2.0);
            const auto expandedCost = cost (expanded);
            p[worst] = expandedCost < reflectedCost ? expanded : reflected;
            c[worst] = std::min (expandedCost, reflectedCost);
        }
        else if (reflectedCost < c[second])
        {
            p[worst] = reflected;
            c[worst] = reflectedCost;
        }
        else
        {
            const auto contracted = along (reflectedCost < c[worst] ? -0.5 : 0.5);
            const auto contractedCost = cost (contracted);

            if (contractedCost < std::min (reflectedCost, c[worst]))
            {
                p[worst] = contracted;
                c[worst] = contractedCost;
            }
            else
            {
                for (size_t i = 0; i < 4; ++i)
                {
                    if (i == best)
                        continue;

                    for (size_t d = 0; d < 3; ++d)
                        p[i][d] = 0.5 * (p[i][d] + p[best][d]);

                    c[i] = cost (p[i]);
                }
            }
        }
    }

    return p[(size_t) std::distance (c.begin(), std::min_element (c.begin(), c.end()))];
}
} // namespace

double Curve::operator() (double x) const
{
    const auto level = x >= 0.0 ? clip * std::sqrt (asymmetry) : clip / std::sqrt (asymmetry);
    const auto v = std::abs (x) / level;
    // Written two ways so that |v|^knee never overflows.
    const auto bent = v <= 1.0 ? v / std::pow (1.0 + std::pow (v, knee), 1.0 / knee)
                               : 1.0 / std::pow (1.0 + std::pow (v, -knee), 1.0 / knee);
    return std::copysign (level * bent, x);
}

const char* kneeText (double knee)
{
    if (knee < 4.0)
        return "soft (tanh is about 2.7)";

    if (knee < 12.0)
        return "medium";

    return "hard";
}

Fit fit (const measure::Results& r)
{
    Fit f;

    if (r.responseHz.empty() || r.responseDb.size() != r.responseHz.size() || r.levelSweeps.empty())
        return f;

    const auto& hz = r.responseHz;
    f.preDb = r.hasEqBeforeClipping() ? r.preEqDb : std::vector<double> (hz.size(), 0.0);

    // The points to fit: where the output is well above the noise, and the input well above a gate.
    std::vector<Tone> tones;

    for (const auto& sweep : r.levelSweeps)
    {
        Tone t;
        t.sweep = &sweep;
        t.count = 1 + (sweep.points.empty() ? 0 : (int) sweep.points.front().harmonicsDb.size());

        for (int k = 1; k <= t.count; ++k)
        {
            t.pre[(size_t) k] = gainFor (dbAt (hz, f.preDb, k * sweep.hz));
            t.smallDb[(size_t) k] = dbAt (hz, r.responseDb, k * sweep.hz);
        }

        for (size_t i = 0; i < sweep.points.size(); ++i)
        {
            const auto& p = sweep.points[i];

            if ((r.noiseRmsDb <= -199.0 || p.outDb > r.noiseRmsDb + 20.0)
                && (! r.gateThresholdDb || p.inDb > *r.gateThresholdDb + 10.0))
                t.used.push_back (i);
        }

        tones.push_back (std::move (t));
    }

    // A rough search over clip levels and knees (symmetric, every 3rd point), then the simplex from the best.
    Guess best { 40.0, 0.0, std::log2 (2.7) };
    auto bestCost = cost (curveFor (best), tones, 3);

    for (double clipDb = -90.0; clipDb <= 36.0; clipDb += 3.0)
        for (const auto knee : { 1.5, 2.0, 2.7, 4.0, 7.0, 12.0, 25.0, 60.0 })
        {
            const Guess g { clipDb, 0.0, std::log2 (knee) };
            const auto c = cost (curveFor (g), tones, 3);

            if (c < bestCost)
            {
                best = g;
                bestCost = c;
            }
        }

    const auto fullCost = [&tones] (const Guess& g) { return cost (curveFor (g), tones, 1); };
    best = nelderMead (best, { 3.0, 2.0, 1.0 }, fullCost, 150);
    best = nelderMead (best, { 0.5, 0.5, 0.3 }, fullCost, 100);  // once more from there: the simplex can stall
    f.curve = curveFor (best);
    f.found = true;

    // The EQ after, and the model's response at each sweep level against the measured one.
    f.postDb.resize (hz.size());

    for (size_t i = 0; i < hz.size(); ++i)
        f.postDb[i] = r.responseDb[i] - f.preDb[i] - fundamentalDb (f.curve, gainFor (f.preDb[i]) * smallSignalLevel);

    double sum = 0.0;
    int count = 0;

    for (const auto& level : r.levelResponses)
    {
        std::vector<double> db (hz.size());

        for (size_t i = 0; i < hz.size(); ++i)
        {
            const auto pre = gainFor (f.preDb[i]);
            db[i] = r.responseDb[i] - fundamentalDb (f.curve, pre * smallSignalLevel)
                  + fundamentalDb (f.curve, pre * gainFor (level.levelDb));

            if (hz[i] < 30.0 || hz[i] > errorTopHz || (r.gateThresholdDb && level.levelDb < *r.gateThresholdDb + 10.0))
                continue;

            const auto miss = db[i] - level.db[i];
            sum += square (miss);
            ++count;

            if (std::abs (miss) > std::abs (f.responseWorstDb))
            {
                f.responseWorstDb = miss;
                f.responseWorstHz = hz[i];
                f.responseWorstLevelDb = level.levelDb;
            }
        }

        f.levelResponsesDb.push_back (std::move (db));
    }

    f.responseRmsDb = count > 0 ? std::sqrt (sum / count) : 0.0;

    // The level sweeps.
    sum = 0.0;
    count = 0;

    for (const auto& tone : tones)
    {
        const auto post = postDbs (f.curve, tone);
        Fit::Sweep s;

        for (const auto& point : tone.sweep->points)
        {
            const auto m = predict (f.curve, tone, post, point.inDb);
            s.gainDb.push_back (m.gainDb);
            s.thdPercent.push_back (m.thdPercent);
        }

        for (const auto i : tone.used)
        {
            const auto& point = tone.sweep->points[i];
            const auto gainMiss = s.gainDb[i] - point.gainDb;
            const auto thdMiss = thdDb (s.thdPercent[i]) - thdDb (point.thdPercent);
            sum += square (gainMiss);
            ++count;

            if (std::abs (gainMiss) > std::abs (f.gainWorstDb))
            {
                f.gainWorstDb = gainMiss;
                f.gainWorstHz = tone.sweep->hz;
                f.gainWorstInDb = point.inDb;
            }

            if (std::abs (thdMiss) > std::abs (f.thdWorstDb))
            {
                f.thdWorstDb = thdMiss;
                f.thdWorstHz = tone.sweep->hz;
                f.thdWorstInDb = point.inDb;
            }
        }

        // It clips when its loudest point bends by 0.5 dB or more.
        if (! tone.sweep->points.empty())
            f.clips = f.clips || fundamentalDb (f.curve, tone.pre[1] * gainFor (tone.sweep->points.back().inDb)) <= -0.5;

        f.levelSweeps.push_back (std::move (s));
    }

    f.gainRmsDb = count > 0 ? std::sqrt (sum / count) : 0.0;
    return f;
}
} // namespace model
