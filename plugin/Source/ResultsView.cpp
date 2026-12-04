#include "ResultsView.h"

#include <cmath>
#include <limits>

namespace
{
juce::String hzText (double hz)
{
    return hz >= 1000.0 ? juce::String (hz / 1000.0, hz >= 10000.0 || std::fmod (hz, 1000.0) == 0.0 ? 0 : 1) + "k"
                        : juce::String (juce::roundToInt (hz));
}

juce::String dbText (double db)
{
    return (db > 0.0 ? "+" : "") + juce::String (juce::roundToInt (db));
}

// THD is drawn in dB (20 log10 of the ratio), labelled in %.
double thdToY (double percent)
{
    return 20.0 * std::log10 (std::max (percent, 1e-4) / 100.0);
}

juce::String percentText (double y)
{
    const auto percent = 100.0 * std::pow (10.0, y / 20.0);
    return (percent >= 1.0 ? juce::String (juce::roundToInt (percent)) : juce::String (percent, (int) std::ceil (-std::log10 (percent) - 1e-9)))
         + "%";
}

void levelAxis (Plot& p, const measure::Results& r)
{
    const auto dbs = measure::levelSweepDbs (r.settings);
    p.xMin = dbs.front();
    p.xMax = dbs.back();
    p.xTicks = ticksBetween (p.xMin, p.xMax, p.xMax - p.xMin > 80.0 ? 12.0 : 6.0);
    p.xTickText = dbText;
    p.xLabel = "input level, dBFS (peak)";
}
} // namespace

namespace plots
{
// The response axes (log Hz, dB) holding every value in `curves`.
void responseAxes (Plot& p, const measure::Results& r, const std::vector<const std::vector<double>*>& curves)
{
    p.xLabel = "Hz";
    p.yLabel = "dB";
    p.logX = true;
    p.xMin = 20.0;
    p.xMax = r.responseHz.empty() ? 20000.0 : r.responseHz.back();
    p.xTickText = hzText;

    for (const auto hz : { 20.0, 50.0, 100.0, 200.0, 500.0, 1000.0, 2000.0, 5000.0, 10000.0, 20000.0 })
        if (hz <= p.xMax * 1.001)
            p.xTicks.push_back (hz);

    auto lo = 1e30, hi = -1e30;

    for (const auto* c : curves)
        for (const auto v : *c)
        {
            lo = std::min (lo, v);
            hi = std::max (hi, v);
        }

    if (lo > hi)
        lo = hi = 0.0;

    niceRange (lo, hi, 6.0, 24.0);
    p.yMin = std::max (lo, hi - 120.0);
    p.yMax = hi;
    p.yTicks = ticksBetween (p.yMin, p.yMax, p.yMax - p.yMin > 60.0 ? 12.0 : 6.0);
    p.yTickText = dbText;
}

Plot::Series curveSeries (const juce::String& name, juce::Colour colour, const std::vector<double>& hz,
                          const std::vector<double>& db)
{
    Plot::Series s { name, colour, {}, false };

    for (size_t i = 0; i < hz.size() && i < db.size(); ++i)
        s.points.push_back ({ hz[i], db[i] });

    return s;
}

void response (Plot& p, const measure::Results& r)
{
    p.clear();
    p.title = "Small-signal response (-40 dBFS sweep)";
    responseAxes (p, r, { &r.responseDb });
    p.series.push_back (curveSeries ({}, juce::Colour (0xffff9933), r.responseHz, r.responseDb));
}

void noiseResponse (Plot& p, const measure::Results& r, size_t index)
{
    p.clear();

    if (index >= r.noiseResponses.size())
        return response (p, r);

    const auto& n = r.noiseResponses[index];
    p.title = "Response to white noise at " + dbText (n.levelDb) + " dBFS peak, and to the -40 dBFS sweep";
    responseAxes (p, r, { &n.db, &r.responseDb });
    p.series.push_back (curveSeries ("sweep", juce::Colour (0xff4da3ff), r.responseHz, r.responseDb));
    p.series.push_back (curveSeries ("noise", juce::Colour (0xffff9933), r.responseHz, n.db));
    p.note = "noise gives the best straight line through what comes out: the same as the sweep for a filter, less "
             "gain where it clips (see Coherence)";
}

void coherence (Plot& p, const measure::Results& r)
{
    p.clear();
    p.title = "Coherence: how much of the output a straight line (a filter) explains, with white noise in";
    responseAxes (p, r, {});
    p.yLabel = {};
    p.yMin = 0.0;
    p.yMax = 1.05;
    p.yTicks = ticksBetween (0.0, 1.0, 0.2);
    p.yTickText = [] (double v) { return juce::String (v, 1); };

    for (size_t i = 0; i < r.noiseResponses.size(); ++i)
    {
        const auto& n = r.noiseResponses[i];
        p.series.push_back (curveSeries (dbText (n.levelDb) + " dBFS", i == 0 ? juce::Colour (0xff4da3ff) : juce::Colour (0xffff9933),
                                         r.responseHz, n.coherence));
    }

    p.note = "1 = a pure filter; lower = distortion (or noise) the filter can not explain";
}

juce::String latencyText (const measure::Results& r)
{
    return "after the latency of " + juce::String (r.measuredLatency) + " samples ("
         + juce::String (1000.0 * r.measuredLatency / r.settings.sampleRate, 2) + " ms)";
}

void phase (Plot& p, const measure::Results& r)
{
    p.clear();
    p.title = "Phase (-40 dBFS sweep)";
    responseAxes (p, r, {});
    p.yLabel = "degrees";
    p.yMin = -180.0;
    p.yMax = 180.0;
    p.yTicks = ticksBetween (-180.0, 180.0, 90.0);
    p.yTickText = [] (double v) { return (v > 0.0 ? "+" : "") + juce::String (juce::roundToInt (v)); };

    // Where it wraps from -180 to +180 (or back), a gap instead of a line across the whole graph.
    Plot::Series s { {}, juce::Colour (0xffff9933), {}, false };

    for (size_t i = 0; i < r.responseHz.size() && i < r.phaseDeg.size(); ++i)
    {
        if (i > 0 && std::abs (r.phaseDeg[i] - r.phaseDeg[i - 1]) > 180.0)
            s.points.push_back ({ r.responseHz[i], std::numeric_limits<double>::quiet_NaN() });

        s.points.push_back ({ r.responseHz[i], r.phaseDeg[i] });
    }

    p.series.push_back (std::move (s));
    p.note = latencyText (r);
}

void groupDelay (Plot& p, const measure::Results& r)
{
    p.clear();
    p.title = "Group delay (-40 dBFS sweep): how late each frequency comes out";
    responseAxes (p, r, {});
    p.yLabel = "ms";

    // The range of the line from 30 Hz up (the lowest points ring with the sweep's own start).
    auto lo = 0.0, hi = 0.0;

    for (size_t i = 0; i < r.responseHz.size() && i < r.groupDelayMs.size(); ++i)
        if (r.responseHz[i] >= 30.0)
        {
            lo = std::min (lo, r.groupDelayMs[i]);
            hi = std::max (hi, r.groupDelayMs[i]);
        }

    const auto step = hi - lo > 10.0 ? 2.0 : (hi - lo > 2.0 ? 0.5 : 0.1);
    niceRange (lo, hi, step, 4.0 * step);
    p.yMin = lo;
    p.yMax = hi;
    p.yTicks = ticksBetween (lo, hi, step);
    p.yTickText = [step] (double v) { return juce::String (v, step < 1.0 ? 1 : 0); };
    p.series.push_back (curveSeries ({}, juce::Colour (0xffff9933), r.responseHz, r.groupDelayMs));
    p.note = latencyText (r) + "; below about 40 Hz the sweep's 0.68 s window makes it wobble";
}

void impulse (Plot& p, const measure::Results& r)
{
    p.clear();
    p.title = "Impulse response (-40 dBFS sweep, the linear part)";
    p.xLabel = "ms";
    p.xMin = r.impulseMs.empty() ? -2.0 : r.impulseMs.front();
    p.xMax = r.impulseMs.empty() ? 5.0 : r.impulseMs.back();
    const auto xStep = p.xMax > 100.0 ? 20.0 : (p.xMax > 20.0 ? 5.0 : 1.0);
    p.xTicks = ticksBetween (p.xMin, p.xMax, xStep);
    p.xTickText = [] (double v) { return juce::String (juce::roundToInt (v)); };

    auto top = 1e-9;

    for (const auto v : r.impulse)
        top = std::max (top, std::abs (v));

    p.yMin = -1.1 * top;
    p.yMax = 1.1 * top;
    p.yTicks = { -top, -top / 2.0, 0.0, top / 2.0, top };
    p.yTickText = [] (double v) { return juce::String (v, std::abs (v) >= 1.0 ? 2 : 3); };
    p.series.push_back (curveSeries ({}, juce::Colour (0xffff9933), r.impulseMs, r.impulse));
    p.note = "0 ms = " + latencyText (r).fromFirstOccurrenceOf ("after ", false, false) + "; 10 Hz to 20 kHz, so it rings a little";
}

void stereo (Plot& p, const measure::Results& r, bool midSide)
{
    p.clear();
    const auto& a = midSide ? r.midDb : r.responseDb;
    const auto& b = midSide ? r.sideDb : r.rightDb;
    p.title = midSide ? "Mid (L + R) / 2 and side (L - R) / 2 (-40 dBFS sweep)" : "Left and right (-40 dBFS sweep)";
    responseAxes (p, r, { &a, &b });

    // Below the axis (a silent side is -200 dB): drawn along the bottom.
    const auto clamped = [&p] (std::vector<double> db)
    {
        for (auto& v : db)
            v = std::max (v, p.yMin);

        return db;
    };

    p.series.push_back (curveSeries (midSide ? "mid" : "left", juce::Colour (0xffff9933), r.responseHz, clamped (a)));
    p.series.push_back (curveSeries (midSide ? "side" : "right", juce::Colour (0xff4da3ff), r.responseHz, clamped (b)));

    if (! r.stereoOut)
    {
        p.note = "one output channel: mono";
    }
    else
    {
        auto difference = 0.0;

        for (size_t i = 0; i < r.responseHz.size() && i < r.rightDb.size(); ++i)
            difference = std::max (difference, std::abs (r.rightDb[i] - r.responseDb[i]));

        p.note = difference < 0.01 ? juce::String ("right = left: mono out (the side is silent)")
                                   : "right differs from left by up to " + juce::String (difference, 2) + " dB";
    }
}

void cpu (Plot& p, const measure::Results& r)
{
    p.clear();
    p.title = "CPU on this PC: time per block against the block's own time";
    p.xLabel = "block size (samples)";
    p.yLabel = "% of real time";
    p.xMin = r.performance.empty() ? 4.5 : std::log2 ((double) r.performance.front().blockSize) - 0.5;
    p.xMax = r.performance.empty() ? 12.5 : std::log2 ((double) r.performance.back().blockSize) + 0.5;
    p.barWidth = 0.12;  // the sizes are 0.4 to 0.6 apart on this axis (log2)
    auto top = 1.0;

    for (const auto& c : r.performance)
        top = std::max (top, c.worstPercent * 1.15);

    auto lo = 0.0;
    const auto step = top > 50.0 ? 20.0 : (top > 10.0 ? 5.0 : (top > 4.0 ? 1.0 : 0.5));
    niceRange (lo, top, step, step);
    p.yMin = 0.0;
    p.yMax = top;
    p.yTicks = ticksBetween (0.0, top, step);
    p.yTickText = [step] (double v) { return juce::String (v, step < 1.0 ? 1 : 0) + "%"; };

    Plot::Series median { "median", juce::Colour (0xffff9933), {}, true };
    Plot::Series worst { "worst", juce::Colour (0xff4da3ff), {}, true };

    for (const auto& c : r.performance)
    {
        const auto x = std::log2 ((double) c.blockSize);
        p.xTicks.push_back (x);
        median.points.push_back ({ x - 0.06, c.percent });
        worst.points.push_back ({ x + 0.06, c.worstPercent });
    }

    p.xTickText = [] (double x) { return juce::String (juce::roundToInt (std::pow (2.0, x))); };
    p.series.push_back (std::move (median));
    p.series.push_back (std::move (worst));
    p.note = r.performance.empty() ? juce::String ("not measured (block size below 32)")
                                   : "measured offline, with nothing else running in Inspector; a DAW adds its own load";
}

void stereoLevels (Plot& p, const measure::Results& r, bool midSide, bool thd)
{
    p.clear();
    p.title = juce::String (thd ? "THD" : "Gain of the fundamental") + " at 1 kHz: " + (midSide ? "mid and side" : "left and right");
    levelAxis (p, r);
    Plot::Series a { midSide ? "mid" : "left", juce::Colour (0xffff9933), {}, false };
    Plot::Series b { midSide ? "side" : "right", juce::Colour (0xff4da3ff), {}, false };
    auto lo = 1e9, hi = -1e9;

    for (const auto& sweep : r.levelSweeps)
    {
        if (sweep.hz != 1000.0)
            continue;

        for (const auto& point : sweep.points)
        {
            const auto first = thd ? thdToY (midSide ? point.midThdPercent : point.thdPercent) : (midSide ? point.midGainDb : point.gainDb);
            const auto second = thd ? thdToY (midSide ? point.sideThdPercent : point.rightThdPercent) : (midSide ? point.sideGainDb : point.rightGainDb);
            a.points.push_back ({ point.inDb, first });
            b.points.push_back ({ point.inDb, second });
            lo = std::min ({ lo, first, std::max (second, first - 60.0) });
            hi = std::max ({ hi, first, second });
        }
    }

    if (thd)
    {
        p.yMin = -100.0;
        p.yMax = 0.0;
        p.yTicks = ticksBetween (-100.0, 0.0, 20.0);
        p.yTickText = percentText;
    }
    else
    {
        if (lo > hi)
            lo = hi = 0.0;

        niceRange (lo, hi, 6.0, 12.0);
        p.yLabel = "dB";
        p.yMin = lo;
        p.yMax = hi;
        p.yTicks = ticksBetween (lo, hi, hi - lo > 48.0 ? 12.0 : 6.0);
        p.yTickText = dbText;
    }

    // Below the axis (a silent side): drawn along the bottom.
    for (auto* s : { &a, &b })
        for (auto& point : s->points)
            point.y = std::max (point.y, p.yMin);

    p.series.push_back (std::move (a));
    p.series.push_back (std::move (b));
    p.note = r.stereoOut ? juce::String ("the same signal into both inputs") : juce::String ("one output channel: mono");
}

void levels (Plot& p, const measure::Results& r)
{
    p.clear();
    p.title = "Response at each sweep level";
    std::vector<const std::vector<double>*> curves;

    for (const auto& level : r.levelResponses)
        curves.push_back (&level.db);

    responseAxes (p, r, curves);

    // From dark (quiet) to bright orange (loud).
    for (size_t i = 0; i < r.levelResponses.size(); ++i)
    {
        const auto t = r.levelResponses.size() > 1 ? (float) i / (float) (r.levelResponses.size() - 1) : 1.0f;
        p.series.push_back (curveSeries (dbText (r.levelResponses[i].levelDb), juce::Colour (0xff4da3ff).interpolatedWith (
                                                                                   juce::Colour (0xffff9933), t),
                                         r.responseHz, r.levelResponses[i].db));
    }

    p.note = "gain drops " + juce::String (r.loudCompressionDb, 1) + " dB from -40 to 0 dBFS; shape changes "
           + juce::String (r.eqChangeDb, 1) + " dB";
}

void eqSplit (Plot& p, const measure::Results& r)
{
    p.clear();
    p.title = "EQ before and after the clipping (a guess)";

    if (! r.clipsEnoughToSplit())
    {
        p.note = "the loudest sweep hardly clips: can not be told";
        responseAxes (p, r, {});
        return;
    }

    if (! r.hasEqBeforeClipping())
    {
        p.note = "the shape stays when it clips: any EQ is after the clipping";
        responseAxes (p, r, { &r.responseDb });
        p.series.push_back (curveSeries ("after", juce::Colour (0xffff9933), r.responseHz, r.responseDb));
        return;
    }

    responseAxes (p, r, { &r.preEqDb, &r.postEqDb });
    p.series.push_back (curveSeries ("before", juce::Colour (0xff4da3ff), r.responseHz, r.preEqDb));
    p.series.push_back (curveSeries ("after", juce::Colour (0xffff9933), r.responseHz, r.postEqDb));
    p.note = "best where the loudest sweep clips hard";
}

void gain (Plot& p, const measure::Results& r)
{
    p.clear();
    p.title = "Gain of the fundamental";
    p.yLabel = "dB";
    levelAxis (p, r);

    auto lo = 1e9, hi = -1e9;
    juce::StringArray compression;

    for (const auto& sweep : r.levelSweeps)
    {
        Plot::Series s { hzText (sweep.hz) + " Hz", Plot::colourForHz (sweep.hz), {}, false };

        for (const auto& point : sweep.points)
        {
            s.points.push_back ({ point.inDb, point.gainDb });
            lo = std::min (lo, point.gainDb);
            hi = std::max (hi, point.gainDb);
        }

        p.series.push_back (std::move (s));

        if (sweep.compressionInDb)
            compression.add (hzText (sweep.hz) + " " + juce::String (*sweep.compressionInDb, 1));
    }

    if (lo > hi)
        lo = hi = 0.0;

    niceRange (lo, hi, 3.0, 12.0);
    p.yMin = std::max (lo, hi - 120.0);
    p.yMax = hi;
    p.yTicks = ticksBetween (p.yMin, p.yMax, p.yMax - p.yMin > 30.0 ? 6.0 : 3.0);
    p.yTickText = dbText;
    p.note = compression.isEmpty() ? "no 1 dB compression" : "1 dB compression at " + compression.joinIntoString (", ") + " dBFS";
}

void thd (Plot& p, const measure::Results& r)
{
    p.clear();
    p.title = "THD (H2 to H9)";
    levelAxis (p, r);
    p.yMin = -100.0;  // 0.001%
    p.yMax = 0.0;     // 100%
    p.yTicks = ticksBetween (-100.0, 0.0, 20.0);
    p.yTickText = percentText;
    juce::StringArray onePercent;

    for (const auto& sweep : r.levelSweeps)
    {
        Plot::Series s { hzText (sweep.hz) + " Hz", Plot::colourForHz (sweep.hz), {}, false };

        for (const auto& point : sweep.points)
            s.points.push_back ({ point.inDb, thdToY (point.thdPercent) });

        p.series.push_back (std::move (s));

        if (sweep.thdOnePercentInDb)
            onePercent.add (hzText (sweep.hz) + " " + juce::String (*sweep.thdOnePercentInDb, 1));
    }

    p.note = onePercent.isEmpty() ? "THD stays below 1%" : "1% at " + onePercent.joinIntoString (", ") + " dBFS";
}

void harmonics (Plot& p, const measure::Results& r, double hz, double inDb)
{
    p.clear();
    p.yLabel = "dB against the fundamental";
    p.xLabel = "harmonic";
    p.xMin = 1.5;
    p.xMax = 9.5;
    p.yMin = -120.0;
    p.yMax = 0.0;
    p.yTicks = ticksBetween (-120.0, 0.0, 20.0);
    p.yTickText = dbText;

    for (int k = 2; k <= 9; ++k)
        p.xTicks.push_back (k);

    p.xTickText = [] (double k) { return "H" + juce::String ((int) k); };
    p.title = "Harmonics at " + hzText (hz) + " Hz, " + dbText (inDb) + " dBFS in";

    for (const auto& sweep : r.levelSweeps)
    {
        if (sweep.hz != hz)
            continue;

        for (const auto& point : sweep.points)
        {
            if (point.inDb != inDb)
                continue;

            Plot::Series even { "even", juce::Colour (0xff4da3ff), {}, true };
            Plot::Series odd { "odd", juce::Colour (0xffff9933), {}, true };

            for (size_t i = 0; i < point.harmonicsDb.size(); ++i)
            {
                const auto k = (int) i + 2;
                (k % 2 == 0 ? even : odd).points.push_back ({ (double) k, std::max (point.harmonicsDb[i], -119.0) });
            }

            p.series.push_back (std::move (even));
            p.series.push_back (std::move (odd));
            p.note = "THD " + juce::String (point.thdPercent, point.thdPercent < 1.0 ? 3 : 1) + "%,  even-odd "
                   + juce::String (point.evenOddDb, 1) + " dB";
        }
    }
}

void curve (Plot& p, const measure::Results& r)
{
    p.clear();
    p.title = "Input-to-output curve (50 Hz, 0 dBFS)";
    p.xLabel = "input";
    p.yLabel = "output";

    double inPeak = 0.001, outPeak = 0.001;

    for (const auto x : r.curveIn)
        inPeak = std::max (inPeak, (double) std::abs (x));

    for (const auto y : r.curveOut)
        outPeak = std::max (outPeak, (double) std::abs (y));

    p.xMin = -inPeak;
    p.xMax = inPeak;
    p.yMin = -outPeak * 1.05;
    p.yMax = outPeak * 1.05;
    p.xTicks = { -inPeak, -inPeak / 2.0, 0.0, inPeak / 2.0, inPeak };
    p.yTicks = { -outPeak, -outPeak / 2.0, 0.0, outPeak / 2.0, outPeak };
    p.xTickText = p.yTickText = [] (double v) { return juce::String (v, 2); };
    p.note = r.isLoop() ? "a LOOP (gap " + juce::String (100.0 * r.loopWidth, 1) + "%): filters around the clipping, or memory"
                        : "a line (gap " + juce::String (100.0 * r.loopWidth, 2) + "%)";

    Plot::Series s { {}, juce::Colour (0xffff9933), {}, false };

    for (size_t i = 0; i < r.curveIn.size(); ++i)
        s.points.push_back ({ r.curveIn[i], r.curveOut[i] });

    p.series.push_back (std::move (s));
}

void overlay (Plot& a, const Plot& b, const juce::String& label)
{
    std::vector<Plot::Series> under;

    for (auto s : b.series)
    {
        s.name = {};
        s.colour = s.colour.withMultipliedAlpha (0.5f);

        if (s.bars)
            for (auto& point : s.points)
                point.x += 0.3;  // beside A's bar
        else
            s.dashed = true;

        under.push_back (std::move (s));
    }

    a.series.insert (a.series.begin(), under.begin(), under.end());

    // Wider axes where B goes beyond A, on A's tick step.
    const auto widen = [] (double& lo, double& hi, std::vector<double>& ticks, double otherLo, double otherHi)
    {
        if (otherLo >= lo - 1e-9 && otherHi <= hi + 1e-9)
            return;

        const auto step = ticks.size() > 1 ? ticks[1] - ticks[0] : (hi - lo) / 4.0;
        lo = std::min (lo, std::floor (otherLo / step) * step);
        hi = std::max (hi, std::ceil (otherHi / step) * step);
        ticks = ticksBetween (lo, hi, step);
    };

    widen (a.yMin, a.yMax, a.yTicks, b.yMin, b.yMax);

    if (! a.logX)
        widen (a.xMin, a.xMax, a.xTicks, b.xMin, b.xMax);

    a.note << (a.note.isEmpty() ? "" : "   |   ") << "dimmer, dashed: B = " << label;
}

void difference (Plot& a, const Plot& b, const juce::String& label)
{
    if (a.image.isValid())
    {
        a.note = "no A - B for this graph (a picture): B is " + label;
        return;
    }

    // b's line read at x: between its two nearest points (its points go up in x).
    const auto valueAt = [] (const std::vector<juce::Point<double>>& points, double x)
    {
        if (points.empty())
            return std::numeric_limits<double>::quiet_NaN();

        if (x <= points.front().x)
            return points.front().y;

        if (x >= points.back().x)
            return points.back().y;

        const auto above = std::lower_bound (points.begin(), points.end(), x, [] (const juce::Point<double>& p, double v) { return p.x < v; });
        const auto below = above - 1;
        const auto t = (x - below->x) / std::max (above->x - below->x, 1e-30);
        return below->y + t * (above->y - below->y);
    };

    std::vector<Plot::Series> lines;
    auto lo = 1e30, hi = -1e30;

    for (size_t i = 0; i < a.series.size() && i < b.series.size(); ++i)
    {
        auto s = a.series[i];

        for (auto& p : s.points)
        {
            p.y -= valueAt (b.series[i].points, p.x);

            if (std::isfinite (p.y))
            {
                lo = std::min (lo, p.y);
                hi = std::max (hi, p.y);
            }
        }

        lines.push_back (std::move (s));
    }

    a.series = std::move (lines);

    if (lo > hi)
        lo = hi = 0.0;

    const auto span = hi - lo;
    const auto step = span > 48.0 ? 12.0 : (span > 12.0 ? 3.0 : (span > 3.0 ? 1.0 : 0.25));
    lo = std::min (lo, 0.0);
    hi = std::max (hi, 0.0);
    niceRange (lo, hi, step, 4.0 * step);
    a.yMin = lo;
    a.yMax = hi;
    a.yTicks = ticksBetween (lo, hi, step);
    a.yTickText = [step] (double v) { return (v > 0.0 ? "+" : "") + juce::String (v, step < 1.0 ? 2 : 0); };
    a.title = "A - B: " + a.title;
    a.note = "A minus B (B = " + label + "); 0 = no change";
}

void modelCurve (Plot& p, const measure::Results& r)
{
    p.clear();
    const auto& m = r.model;
    p.title = "The model's clipping curve (no memory)";
    p.xLabel = "into the curve, as the peak of a 1 kHz input sine (the EQ before is 0 dB at 1 kHz)";
    p.yLabel = "out, before the EQ after";

    // Four times the clip level each way; up to +6 dBFS when it does not clip.
    const auto reach = m.clips ? 4.0 * m.curve.clip : 2.0;
    const auto top = std::max (std::abs (m.curve (reach)), std::abs (m.curve (-reach))) * 1.3;
    p.xMin = -reach;
    p.xMax = reach;
    p.yMin = -top;
    p.yMax = top;
    p.xTicks = { -reach, -reach / 2.0, 0.0, reach / 2.0, reach };
    p.yTicks = { -top / 1.3, -top / 2.6, 0.0, top / 2.6, top / 1.3 };
    const auto decimals = juce::jlimit (0, 6, 2 - (int) std::floor (std::log10 (reach)));
    p.xTickText = p.yTickText = [decimals] (double v) { return juce::String (v, decimals); };

    Plot::Series straight { "no clipping", Plot::text.withAlpha (0.5f), { { -reach, -reach }, { reach, reach } }, false, true };
    Plot::Series bent { "the curve", juce::Colour (0xffff9933), {}, false };

    for (int i = 0; i <= 400; ++i)
    {
        const auto x = reach * (i / 200.0 - 1.0);
        bent.points.push_back ({ x, m.curve (x) });
    }

    p.series.push_back (std::move (straight));
    p.series.push_back (std::move (bent));
    p.note = m.clips ? "clips at " + juce::String (20.0 * std::log10 (m.curve.clip), 1) + " dBFS; knee "
                           + juce::String (m.curve.knee, 1) + ", " + model::kneeText (m.curve.knee) + "; + side "
                           + juce::String (std::round (200.0 * std::log10 (m.curve.asymmetry)) / 10.0 + 0.0, 1) + " dB higher"
                     : juce::String ("it does not clip up to +6 dBFS: the model is the EQ alone");
}

void modelResponse (Plot& p, const measure::Results& r)
{
    p.clear();
    p.title = "Response at each sweep level: measured, and the model (dashed)";
    std::vector<const std::vector<double>*> curves;

    for (const auto& level : r.levelResponses)
        curves.push_back (&level.db);

    for (const auto& db : r.model.levelResponsesDb)
        curves.push_back (&db);

    responseAxes (p, r, curves);

    for (size_t i = 0; i < r.levelResponses.size(); ++i)
    {
        const auto t = r.levelResponses.size() > 1 ? (float) i / (float) (r.levelResponses.size() - 1) : 1.0f;
        const auto colour = juce::Colour (0xff4da3ff).interpolatedWith (juce::Colour (0xffff9933), t);
        p.series.push_back (curveSeries (dbText (r.levelResponses[i].levelDb), colour, r.responseHz, r.levelResponses[i].db));

        if (i < r.model.levelResponsesDb.size())
        {
            auto model = curveSeries ({}, colour, r.responseHz, r.model.levelResponsesDb[i]);
            model.dashed = true;
            p.series.push_back (std::move (model));
        }
    }

    p.note = "the model is off by " + juce::String (r.model.responseRmsDb, 2) + " dB RMS from 30 Hz to "
           + juce::String (model::errorTopHz / 1000.0, 0) + " kHz; worst " + juce::String (r.model.responseWorstDb, 2) + " dB at "
           + hzText (r.model.responseWorstHz) + " Hz, " + dbText (r.model.responseWorstLevelDb) + " dBFS";
}

void modelGain (Plot& p, const measure::Results& r)
{
    gain (p, r);
    p.title = "Gain of the fundamental: measured, and the model (dashed)";

    for (size_t i = 0; i < r.levelSweeps.size() && i < r.model.levelSweeps.size(); ++i)
    {
        const auto& sweep = r.levelSweeps[i];
        Plot::Series s { {}, Plot::colourForHz (sweep.hz), {}, false, true };

        for (size_t k = 0; k < sweep.points.size() && k < r.model.levelSweeps[i].gainDb.size(); ++k)
        {
            const auto db = r.model.levelSweeps[i].gainDb[k];
            s.points.push_back ({ sweep.points[k].inDb, db });
            p.yMin = std::min (p.yMin, std::floor (db / 3.0) * 3.0);
            p.yMax = std::max (p.yMax, std::ceil (db / 3.0) * 3.0);
        }

        p.series.push_back (std::move (s));
    }

    p.yTicks = ticksBetween (p.yMin, p.yMax, p.yMax - p.yMin > 30.0 ? 6.0 : 3.0);
    p.note = "the model is off by " + juce::String (r.model.gainRmsDb, 2) + " dB RMS; worst " + juce::String (r.model.gainWorstDb, 2)
           + " dB at " + hzText (r.model.gainWorstHz) + " Hz, " + dbText (r.model.gainWorstInDb) + " dBFS";
}

void modelThd (Plot& p, const measure::Results& r)
{
    thd (p, r);
    p.title = "THD: measured, and the model (dashed)";

    for (size_t i = 0; i < r.levelSweeps.size() && i < r.model.levelSweeps.size(); ++i)
    {
        const auto& sweep = r.levelSweeps[i];
        Plot::Series s { {}, Plot::colourForHz (sweep.hz), {}, false, true };

        for (size_t k = 0; k < sweep.points.size() && k < r.model.levelSweeps[i].thdPercent.size(); ++k)
            s.points.push_back ({ sweep.points[k].inDb, thdToY (r.model.levelSweeps[i].thdPercent[k]) });

        p.series.push_back (std::move (s));
    }

    p.note = "worst miss " + juce::String (r.model.thdWorstDb, 1) + " dB at " + hzText (r.model.thdWorstHz) + " Hz, "
           + dbText (r.model.thdWorstInDb) + " dBFS (below 0.1% counts as 0.1%)";
}
} // namespace plots

namespace
{
juce::String msText (const std::optional<double>& ms)
{
    return ms ? juce::String (*ms, 1) + " ms" : juce::String ("none");
}

Plot::Series trackSeries (const measure::Results::Track& t)
{
    Plot::Series s { {}, juce::Colour (0xffff9933), {}, false };

    for (size_t i = 0; i < t.seconds.size(); ++i)
        s.points.push_back ({ t.seconds[i], t.db[i] });

    return s;
}

// A dB axis that holds the track, at least `span` dB high, with ticks every `step`.
void dbAxisFor (Plot& p, const std::vector<double>& db, double step, double span)
{
    auto lo = 0.0, hi = 0.0;

    for (const auto v : db)
    {
        lo = std::min (lo, std::max (v, -100.0));
        hi = std::max (hi, v);
    }

    niceRange (lo, hi, step, span);
    p.yMin = lo;
    p.yMax = hi;
    p.yTicks = ticksBetween (lo, hi, step);
    p.yTickText = [] (double v) { return (v > 0.0 ? "+" : "") + juce::String (v, std::abs (v - std::round (v)) > 1e-6 ? 1 : 0); };
}
} // namespace

namespace plots
{
void steps (Plot& p, const measure::Results& r)
{
    p.clear();
    const auto& s = r.settings;
    p.title = "Steps " + dbText (s.stepLowDb) + ", " + dbText (s.stepHighDb) + ", " + dbText (s.stepLowDb)
            + " dBFS (1 kHz): gain against before";
    p.yLabel = "dB";
    p.xLabel = "seconds";
    p.xMin = 0.0;
    p.xMax = std::max (0.2, s.stepLowSeconds) + std::max (0.2, s.stepHighSeconds) + std::max (0.2, s.stepBackSeconds);
    p.xTicks = ticksBetween (0.0, p.xMax, p.xMax > 4.0 ? 0.5 : 0.25);
    p.xTickText = [] (double v) { return juce::String (v, 2); };
    dbAxisFor (p, r.steps.db, 3.0, 12.0);
    p.series.push_back (trackSeries (r.steps));
    p.note = "attack " + msText (r.attackMs) + ", release " + msText (r.releaseMs);
}

void afterLoud (Plot& p, const measure::Results& r)
{
    p.clear();
    p.title = "A soft note (-30 dBFS) after 1 s at 0 dBFS: gain against alone";
    p.yLabel = "dB";
    p.xLabel = "seconds after the loud part";
    p.xMin = 0.0;
    p.xMax = 1.0;
    p.xTicks = ticksBetween (0.0, 1.0, 0.1);
    p.xTickText = [] (double v) { return juce::String (v, 1); };
    dbAxisFor (p, r.afterLoud.db, 0.5, 2.0);
    p.series.push_back (trackSeries (r.afterLoud));
    p.note = "back with " + msText (r.recoveryMs) + "; THD " + juce::String (r.afterLoudThdPercent, 2) + "% (alone "
           + juce::String (r.aloneThdPercent, 2) + "%)";
}

void gate (Plot& p, const measure::Results& r)
{
    p.clear();
    p.title = "Gate: gain at 1 kHz against the gain at -30 dBFS";
    p.yLabel = "dB";
    p.xLabel = "input level, dBFS (peak)";
    p.xMin = -100.0;
    p.xMax = -30.0;
    p.xTicks = ticksBetween (-100.0, -30.0, 10.0);
    p.xTickText = [] (double v) { return juce::String (juce::roundToInt (v)); };
    dbAxisFor (p, r.gateGainDb, 10.0, 40.0);

    Plot::Series s { {}, juce::Colour (0xffff9933), {}, false };

    for (size_t i = 0; i < r.gateLevelsDb.size(); ++i)
        s.points.push_back ({ r.gateLevelsDb[i], std::max (r.gateGainDb[i], p.yMin) });

    p.series.push_back (std::move (s));
    p.note = r.gateThresholdDb ? "quiet signals vanish below " + juce::String (*r.gateThresholdDb, 2) + " dBFS peak"
                               : juce::String ("no gate");
}
void harmonicsByFrequency (Plot& p, const measure::Results& r, double levelDb)
{
    p.clear();
    p.title = "H2 to H7 by input frequency (" + dbText (levelDb) + " dBFS sweep)";
    p.yLabel = "dB against the fundamental";
    p.xLabel = "input Hz";
    p.logX = true;
    p.xMin = 30.0;
    p.xMax = 10000.0;
    p.xTickText = hzText;

    for (const auto hz : { 50.0, 100.0, 200.0, 500.0, 1000.0, 2000.0, 5000.0, 10000.0 })
        p.xTicks.push_back (hz);

    p.yMin = -100.0;
    p.yMax = 0.0;
    p.yTicks = ticksBetween (-100.0, 0.0, 20.0);
    p.yTickText = dbText;

    for (const auto& h : r.harmonicResponses)
    {
        if (h.levelDb != levelDb)
            continue;

        // Even orders in blues, odd ones in oranges, darker as they go up.
        for (size_t o = 0; o < h.orders.size(); ++o)
        {
            const auto k = (int) o + 2;
            const auto base = k % 2 == 0 ? juce::Colour (0xff4da3ff) : juce::Colour (0xffff9933);
            Plot::Series s { "H" + juce::String (k), base.darker (0.25f * (float) ((k - 2) / 2)), {}, false };

            for (size_t i = 0; i < h.orders[o].hz.size(); ++i)
                s.points.push_back ({ h.orders[o].hz[i], std::max (h.orders[o].db[i], p.yMin) });

            p.series.push_back (std::move (s));
        }
    }

    p.note = "aliasing leaks in, more at high Hz (Test FX clip: -57 dB at 1k, -30 dB at 5k)";
}

juce::Colour aliasingColour (double db)
{
    // Squared, so the many quiet products stay dim and the strong lines stand out (-60 dB is a quarter of the way).
    const auto t = (float) std::pow (juce::jlimit (0.0, 1.0, (db + 120.0) / 120.0), 2.0);
    return t < 0.5f ? Plot::panel.interpolatedWith (juce::Colour (0xffff9933), t * 2.0f)
                    : juce::Colour (0xffff9933).interpolatedWith (juce::Colour (0xffffeedd), t * 2.0f - 1.0f);
}

void aliasingMap (Plot& p, const measure::Results& r)
{
    p.clear();
    const auto& a = r.aliasingSweep;
    p.title = "Aliasing sweep: a sine at 0 dBFS at each input frequency, and what comes out";
    p.xLabel = "input Hz";
    p.yLabel = "output Hz";
    const auto half = measure::aliasingSweepStepHz / 2.0;
    p.xMin = a.inHz.empty() ? 0.0 : a.inHz.front() - half;
    p.xMax = a.inHz.empty() ? 20000.0 : a.inHz.back() + half;
    p.yMin = 0.0;
    p.yMax = a.spectraDb.empty() ? 24000.0 : a.binHz * (double) (a.spectraDb.front().size() - 1);
    p.xTicks = ticksBetween (2000.0, p.xMax, 2000.0);
    p.yTicks = ticksBetween (0.0, p.yMax, 4000.0);
    p.xTickText = p.yTickText = [] (double v) { return juce::String (juce::roundToInt (v / 1000.0)) + "k"; };
    p.note = "harmonics: straight lines from the corner; aliases: lines that bounce back down from "
           + juce::String (p.yMax / 1000.0, 1) + " kHz (half the rate); dark: below -120 dB";

    if (a.spectraDb.empty())
        return;

    // One column per tone; each row the loudest bin in its stretch of output frequencies.
    const auto rows = 300;
    p.image = juce::Image (juce::Image::RGB, (int) a.spectraDb.size(), rows, false);

    for (int x = 0; x < (int) a.spectraDb.size(); ++x)
    {
        const auto& db = a.spectraDb[(size_t) x];

        for (int y = 0; y < rows; ++y)
        {
            const auto from = (size_t) ((double) (rows - 1 - y) / rows * (double) (db.size() - 1));
            const auto to = std::max (from, (size_t) ((double) (rows - y) / rows * (double) (db.size() - 1)));
            auto loudest = -200.0f;

            for (auto b = from; b <= to; ++b)
                loudest = std::max (loudest, db[b]);

            p.image.setPixelAt (x, y, aliasingColour (loudest));
        }
    }
}

void aliasingByFrequency (Plot& p, const measure::Results& r)
{
    p.clear();
    const auto& a = r.aliasingSweep;
    p.title = "Aliasing sweep: everything that is not a harmonic, by input frequency (0 dBFS)";
    p.xLabel = "input Hz";
    p.yLabel = "dB against the fundamental";
    p.xMin = 0.0;
    p.xMax = a.inHz.empty() ? 20000.0 : a.inHz.back();
    p.xTicks = ticksBetween (0.0, p.xMax, 2000.0);
    p.xTickText = [] (double v) { return juce::String (juce::roundToInt (v / 1000.0)) + "k"; };
    p.yMin = -120.0;
    p.yMax = 0.0;
    p.yTicks = ticksBetween (-120.0, 0.0, 20.0);
    p.yTickText = dbText;
    p.series.push_back (curveSeries ({}, juce::Colour (0xffff9933), a.inHz, a.notHarmonicsDb));
    p.note = "a tone that divides the sample rate exactly puts its aliases on its own harmonics, so it can dip";
}

void thdByFrequency (Plot& p, const measure::Results& r, double levelDb)
{
    harmonicsByFrequency (p, r, levelDb);
    p.series.clear();
    p.title = "THD (H2 to H7) by input frequency (" + dbText (levelDb) + " dBFS sweep)";
    p.yLabel = {};
    p.yTickText = percentText;

    for (const auto& h : r.harmonicResponses)
    {
        if (h.levelDb != levelDb)
            continue;

        Plot::Series s { {}, juce::Colour (0xffff9933), {}, false };

        for (size_t i = 0; i < h.thd.hz.size(); ++i)
            s.points.push_back ({ h.thd.hz[i], std::max (h.thd.db[i], p.yMin) });

        p.series.push_back (std::move (s));
    }

    p.note = "only the harmonics below 20 kHz count, so it falls toward 10 kHz; aliasing leaks in (see H2 to H7)";
}

void spectrum (Plot& p, const measure::Results& r, int choice)
{
    if (choice == 5)
        return aliasingMap (p, r);

    if (choice == 6)
        return aliasingByFrequency (p, r);

    if (choice >= 7 && choice - 7 < (int) r.smpte.size())
    {
        // Around 7 kHz on a plain Hz axis: the sidebands are 60 Hz apart.
        const auto& m = r.smpte[(size_t) choice - 7];
        p.clear();
        p.title = "SMPTE IMD: 60 Hz + 7 kHz (4:1), " + dbText (m.levelDb) + " dBFS, around 7 kHz";
        p.yLabel = "dBFS";
        p.xLabel = "Hz";
        p.xMin = 6400.0;
        p.xMax = 7600.0;
        for (int k = -5; k <= 5; ++k)  // on 7 kHz and every second sideband
            p.xTicks.push_back (7000.0 + 120.0 * k);

        p.xTickText = [] (double v) { return juce::String (juce::roundToInt (v)); };
        p.yMin = -160.0;
        p.yMax = 0.0;

        if (! m.spectrum.db.empty())
            p.yMin = std::max (-160.0, std::floor ((*std::min_element (m.spectrum.db.begin(), m.spectrum.db.end()) - 5.0) / 20.0) * 20.0);

        p.yTicks = ticksBetween (p.yMin, 0.0, 20.0);
        p.yTickText = dbText;
        Plot::Series s { {}, juce::Colour (0xffff9933), {}, false };

        for (size_t i = 0; i < m.spectrum.hz.size(); ++i)
            s.points.push_back ({ m.spectrum.hz[i], std::max (m.spectrum.db[i], p.yMin) });

        p.series.push_back (std::move (s));
        p.note = "IMD " + juce::String (m.imdPercent, 3) + "%: the sidebands 7 kHz +- n x 60 Hz (n = 1 to 10) against the 7 kHz tone";
        return;
    }

    p.clear();
    p.yLabel = "dBFS";
    p.xLabel = "Hz";
    p.logX = true;
    p.xMin = 20.0;
    p.xMax = 20000.0;
    p.xTickText = hzText;

    for (const auto hz : { 20.0, 50.0, 100.0, 200.0, 500.0, 1000.0, 2000.0, 5000.0, 10000.0, 20000.0 })
        p.xTicks.push_back (hz);

    const measure::Results::Line* line = nullptr;

    if (choice < (int) r.intermod.size())
    {
        const auto& im = r.intermod[(size_t) choice];
        line = &im.spectrum;
        p.title = "Two tones, 1 kHz + 1.2 kHz, " + dbText (im.levelDb) + " dBFS";
        p.note = "IMD " + juce::String (im.imdPercent, 2) + "%; 800 Hz " + juce::String (im.lowDb, 1) + " dB, 1400 Hz "
               + juce::String (im.highDb, 1) + " dB against one tone";
    }
    else if (choice == 3)
    {
        line = &r.aliasingSpectrum;
        p.title = "5 kHz at 0 dBFS: harmonics at 10, 15, 20 kHz; anything else is aliasing";
        p.note = "not harmonics " + juce::String (r.aliasingDb, 1) + " dB; strongest " + juce::String (juce::roundToInt (r.aliasingPeakHz))
               + " Hz";
    }
    else
    {
        line = &r.noiseSpectrum;
        p.title = "Silence in: the noise floor";
        p.note = r.noiseRmsDb <= -199.0 ? juce::String ("silent")
                                        : juce::String (r.noiseRmsDb, 1) + " dBFS RMS; strongest " + juce::String (juce::roundToInt (r.noisePeakHz))
                                              + " Hz";
    }

    p.yMin = -160.0;
    p.yMax = 0.0;

    if (line != nullptr && ! line->db.empty())
        p.yMin = std::max (-160.0, std::floor ((*std::min_element (line->db.begin(), line->db.end()) - 5.0) / 20.0) * 20.0);

    p.yTicks = ticksBetween (p.yMin, p.yMax, 20.0);
    p.yTickText = dbText;

    if (line != nullptr)
    {
        Plot::Series s { {}, juce::Colour (0xffff9933), {}, false };

        for (size_t i = 0; i < line->hz.size(); ++i)
            s.points.push_back ({ line->hz[i], std::max (line->db[i], p.yMin) });

        p.series.push_back (std::move (s));
    }
}
} // namespace plots

ResultsView::ResultsView()
{
    numbers.setMultiLine (true);
    numbers.setReadOnly (true);
    numbers.setScrollbarsShown (true);
    numbers.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 13.0f, juce::Font::plain)));

    harmonicsHz.onChange = [this] { showHarmonics(); };
    harmonicsLevel.onChange = [this] { showHarmonics(); };
    harmonicsTab.addAndMakeVisible (harmonicsHz);
    harmonicsTab.addAndMakeVisible (harmonicsLevel);
    harmonicsTab.addAndMakeVisible (harmonicsPlot);
    for (const auto db : measure::responseLevelsDb)
        byFrequencyLevel.addItem ("H2 to H7, " + dbText (db) + " dBFS sweep", juce::roundToInt (db) + 1000);

    for (const auto db : measure::responseLevelsDb)
        byFrequencyLevel.addItem ("THD, " + dbText (db) + " dBFS sweep", juce::roundToInt (db) + 2000);

    byFrequencyLevel.setSelectedId (1000, juce::dontSendNotification);  // 0 dBFS
    byFrequencyLevel.onChange = [this] { showByFrequency(); };

    for (size_t i = 0; i < measure::intermodLevelsDb.size(); ++i)
        spectrumChoice.addItem ("Two tones at " + dbText (measure::intermodLevelsDb[i]) + " dBFS", (int) i + 1);

    spectrumChoice.addItem ("5 kHz at 0 dBFS (aliasing)", 4);
    spectrumChoice.addItem ("Silence (noise floor)", 5);
    spectrumChoice.addItem ("Aliasing sweep (spectrogram)", 6);
    spectrumChoice.addItem ("Aliasing sweep: not harmonics", 7);

    for (size_t i = 0; i < measure::intermodLevelsDb.size(); ++i)
        spectrumChoice.addItem ("SMPTE IMD at " + dbText (measure::intermodLevelsDb[i]) + " dBFS", (int) i + 8);
    spectrumChoice.setSelectedId (3, juce::dontSendNotification);
    spectrumChoice.onChange = [this] { showSpectrum(); };

    responseChoice.addItem ("Sweep (-40 dBFS)", 1);

    for (size_t i = 0; i < measure::noiseLevelsDb.size(); ++i)
        responseChoice.addItem ("White noise, " + dbText (measure::noiseLevelsDb[i]) + " dBFS peak", (int) i + 2);

    responseChoice.addItem ("Coherence (white noise)", 100);
    responseChoice.setSelectedId (1, juce::dontSendNotification);
    responseChoice.onChange = [this] { showResponse(); };

    stereoChoice.addItem ("Left and right", 1);
    stereoChoice.addItem ("Mid and side", 2);
    stereoChoice.addItem ("Gain at 1 kHz: left and right", 3);
    stereoChoice.addItem ("Gain at 1 kHz: mid and side", 4);
    stereoChoice.addItem ("THD at 1 kHz: left and right", 5);
    stereoChoice.addItem ("THD at 1 kHz: mid and side", 6);
    stereoChoice.setSelectedId (1, juce::dontSendNotification);
    stereoChoice.onChange = [this] { showStereo(); };

    phaseChoice.addItem ("Phase", 1);
    phaseChoice.addItem ("Group delay", 2);
    phaseChoice.addItem ("Impulse response", 3);
    phaseChoice.setSelectedId (1, juce::dontSendNotification);
    phaseChoice.onChange = [this] { showPhase(); };

    modelChoice.addItem ("The clipping curve", 1);
    modelChoice.addItem ("Response at each level", 2);
    modelChoice.addItem ("Gain", 3);
    modelChoice.addItem ("THD", 4);
    modelChoice.setSelectedId (1, juce::dontSendNotification);
    modelChoice.onChange = [this] { showModel(); };

    for (auto* tab : { &byFrequencyTab, &spectrumTab, &modelTab, &phaseTab, &stereoTab, &responseTab })
    {
        auto* box = tab == &byFrequencyTab ? &byFrequencyLevel
                  : tab == &spectrumTab    ? &spectrumChoice
                  : tab == &modelTab       ? &modelChoice
                  : tab == &phaseTab       ? &phaseChoice
                  : tab == &stereoTab      ? &stereoChoice
                                           : &responseChoice;
        auto* plot = tab == &byFrequencyTab ? &byFrequencyPlot
                   : tab == &spectrumTab    ? &spectrumPlot
                   : tab == &modelTab       ? &modelPlot
                   : tab == &phaseTab       ? &phasePlot
                   : tab == &stereoTab      ? &stereoPlot
                                            : &responsePlot;
        tab->addAndMakeVisible (*box);
        tab->addAndMakeVisible (*plot);
        tab->onResize = [tab, box, plot]
        {
            auto area = tab->getLocalBounds();
            box->setBounds (area.removeFromTop (30).reduced (4).removeFromLeft (240));
            plot->setBounds (area);
        };
    }

    memoryChoice.addItem ("Steps (attack, release)", 1);
    memoryChoice.addItem ("After loud (bias shift, sag)", 2);
    memoryChoice.addItem ("Gate", 3);
    memoryChoice.setSelectedId (1, juce::dontSendNotification);
    memoryChoice.onChange = [this] { showMemory(); };
    memoryTab.addAndMakeVisible (memoryChoice);
    memoryTab.addAndMakeVisible (memoryPlot);
    memoryTab.onResize = [this]
    {
        auto area = memoryTab.getLocalBounds();
        memoryChoice.setBounds (area.removeFromTop (30).reduced (4).removeFromLeft (240));
        memoryPlot.setBounds (area);
    };

    harmonicsTab.onResize = [this]
    {
        auto area = harmonicsTab.getLocalBounds();
        auto row = area.removeFromTop (30).reduced (4);
        harmonicsHz.setBounds (row.removeFromLeft (110));
        row.removeFromLeft (6);
        harmonicsLevel.setBounds (row.removeFromLeft (150));
        harmonicsPlot.setBounds (area);
    };

    const auto tabColour = juce::Colour (0xff2d2d2d);
    tabs.addTab ("Response", tabColour, &responseTab, false);
    tabs.addTab ("Phase", tabColour, &phaseTab, false);
    tabs.addTab ("Stereo", tabColour, &stereoTab, false);
    tabs.addTab ("CPU", tabColour, &cpuPlot, false);
    tabs.addTab ("Levels", tabColour, &levelsPlot, false);
    tabs.addTab ("EQ split", tabColour, &eqSplitPlot, false);
    tabs.addTab ("Gain", tabColour, &gainPlot, false);
    tabs.addTab ("THD", tabColour, &thdPlot, false);
    tabs.addTab ("Harmonics", tabColour, &harmonicsTab, false);
    tabs.addTab ("By frequency", tabColour, &byFrequencyTab, false);
    tabs.addTab ("Spectra", tabColour, &spectrumTab, false);
    tabs.addTab ("Curve", tabColour, &curvePlot, false);
    tabs.addTab ("Memory", tabColour, &memoryTab, false);
    tabs.addTab ("Model", tabColour, &modelTab, false);
    tabs.addTab ("Numbers", tabColour, &numbers, false);
    tabs.setCurrentTabIndex (numbersTab);

    // What each tab shows, in a line (its tab's tooltip).
    const juce::StringArray tabTips {
        "How loud each frequency comes out with a quiet signal: the plugin's EQ",
        "Phase, group delay (how late each frequency comes out) and the impulse response",
        "The left and right outputs, and mid and side",
        "How much time the plugin needs on this PC, for each block size",
        "The response at each level from quiet to loud: how the EQ changes when you play harder",
        "A guess at the EQ before the clipping and the EQ after it",
        "The gain at 100 Hz, 1 kHz and 3 kHz for each input level: where it starts to compress",
        "The distortion (THD) for each input level",
        "Each harmonic (H2, H3, ...) at one frequency and level",
        "H2 to H7 and THD by input frequency",
        "Spectra: two tones, a 5 kHz tone, silence (noise), the aliasing sweep and SMPTE IMD",
        "Input against output (50 Hz, 0 dBFS): a straight line is clean, a bend is clipping, a loop is memory",
        "Memory: steps (attack and release), a soft note after a loud one, and the gate",
        "A simple model (EQ, clipping curve, EQ) fitted to the measurements, and how close it comes",
        "Every number as text"
    };
    jassert (tabTips.size() == tabs.getNumTabs());

    for (int i = 0; i < tabs.getNumTabs() && i < tabTips.size(); ++i)
        if (auto* button = tabs.getTabbedButtonBar().getTabButton (i))
            button->setTooltip (tabTips[i]);
    addAndMakeVisible (tabs);
}

ResultsView::~ResultsView()
{
    tabs.clearTabs();
}

void ResultsView::setText (const juce::String& text)
{
    numbers.setText (text);
}

void ResultsView::setResults (std::shared_ptr<const measure::Results> newResults)
{
    results = std::move (newResults);

    if (results == nullptr)
        return;

    if (results->error.isNotEmpty() || results->cancelled)
    {
        numbers.setText (results->summary());
        tabs.setCurrentTabIndex (numbersTab);
        return;
    }

    harmonicsHz.clear (juce::dontSendNotification);
    harmonicsLevel.clear (juce::dontSendNotification);

    for (const auto hz : measure::levelSweepHz)
        harmonicsHz.addItem (hzText (hz) + " Hz", juce::roundToInt (hz));

    for (const auto db : measure::levelSweepDbs (results->settings))
        harmonicsLevel.addItem (dbText (db) + " dBFS in", juce::roundToInt (db) + 1000);

    harmonicsHz.setSelectedId (1000, juce::dontSendNotification);
    harmonicsLevel.setSelectedId (1000, juce::dontSendNotification);  // 0 dBFS
    redraw();

    if (tabs.getCurrentTabIndex() == numbersTab)
        tabs.setCurrentTabIndex (0);
}

void ResultsView::setHeld (std::shared_ptr<const measure::Results> newHeld)
{
    held = std::move (newHeld);

    if (held != nullptr && (held->error.isNotEmpty() || held->cancelled))
        held = nullptr;

    if (results != nullptr && results->error.isEmpty() && ! results->cancelled)
        redraw();
}

void ResultsView::setDifference (bool showAMinusB)
{
    showDifference = showAMinusB;

    if (results != nullptr && results->error.isEmpty() && ! results->cancelled)
        redraw();
}

void ResultsView::redraw()
{
    auto text = results->summary();

    if (held != nullptr)
        text << "\n\n==================== B (held; dimmer and dashed in the graphs) ====================\n\n"
             << held->summary();

    numbers.setText (text);
    showResponse();
    fill (cpuPlot, plots::cpu);
    fill (levelsPlot, plots::levels);
    fill (eqSplitPlot, plots::eqSplit);
    fill (gainPlot, plots::gain);
    fill (thdPlot, plots::thd);
    fill (curvePlot, plots::curve);
    showHarmonics();
    showMemory();
    showByFrequency();
    showSpectrum();
    showModel();
    showPhase();
    showStereo();
    repaint();
}

void ResultsView::fill (Plot& plot, const std::function<void (Plot&, const measure::Results&)>& draw)
{
    draw (plot, *results);

    if (held != nullptr)
    {
        Plot b;
        draw (b, *held);
        const auto label = held->pluginName + " " + held->when.formatted ("%H:%M:%S");

        if (showDifference)
            plots::difference (plot, b, label);
        else
            plots::overlay (plot, b, label);
    }
}

void ResultsView::showHarmonics()
{
    if (results != nullptr)
        fill (harmonicsPlot, [this] (Plot& p, const measure::Results& r)
              { plots::harmonics (p, r, harmonicsHz.getSelectedId(), harmonicsLevel.getSelectedId() - 1000); });

    harmonicsPlot.repaint();
}

void ResultsView::showMemory()
{
    if (results != nullptr)
    {
        if (memoryChoice.getSelectedId() == 1)
            fill (memoryPlot, plots::steps);
        else if (memoryChoice.getSelectedId() == 2)
            fill (memoryPlot, plots::afterLoud);
        else
            fill (memoryPlot, plots::gate);
    }

    memoryPlot.repaint();
}

void ResultsView::showByFrequency()
{
    if (results != nullptr)
        fill (byFrequencyPlot, [this] (Plot& p, const measure::Results& r)
              {
                  const auto id = byFrequencyLevel.getSelectedId();

                  if (id >= 2000)
                      plots::thdByFrequency (p, r, id - 2000);
                  else
                      plots::harmonicsByFrequency (p, r, id - 1000);
              });

    byFrequencyPlot.repaint();
}

void ResultsView::showSpectrum()
{
    if (results != nullptr)
        fill (spectrumPlot, [this] (Plot& p, const measure::Results& r)
              { plots::spectrum (p, r, spectrumChoice.getSelectedId() - 1); });

    spectrumPlot.repaint();
}

void ResultsView::showResponse()
{
    if (results != nullptr)
        fill (responsePlot, [this] (Plot& p, const measure::Results& r)
              {
                  const auto id = responseChoice.getSelectedId();

                  if (id == 100)
                      plots::coherence (p, r);
                  else if (id >= 2)
                      plots::noiseResponse (p, r, (size_t) id - 2);
                  else
                      plots::response (p, r);
              });

    responsePlot.repaint();
}

void ResultsView::showStereo()
{
    if (results != nullptr)
        fill (stereoPlot, [this] (Plot& p, const measure::Results& r)
              {
                  const auto id = stereoChoice.getSelectedId();

                  if (id <= 2)
                      plots::stereo (p, r, id == 2);
                  else
                      plots::stereoLevels (p, r, id == 4 || id == 6, id >= 5);
              });

    stereoPlot.repaint();
}

void ResultsView::showPhase()
{
    if (results != nullptr)
    {
        if (phaseChoice.getSelectedId() == 1)
            fill (phasePlot, plots::phase);
        else if (phaseChoice.getSelectedId() == 2)
            fill (phasePlot, plots::groupDelay);
        else
            fill (phasePlot, plots::impulse);
    }

    phasePlot.repaint();
}

void ResultsView::showModel()
{
    if (results != nullptr)
    {
        if (modelChoice.getSelectedId() == 1)
            fill (modelPlot, plots::modelCurve);
        else if (modelChoice.getSelectedId() == 2)
            fill (modelPlot, plots::modelResponse);
        else if (modelChoice.getSelectedId() == 3)
            fill (modelPlot, plots::modelGain);
        else
            fill (modelPlot, plots::modelThd);
    }

    modelPlot.repaint();
}

void ResultsView::resized()
{
    tabs.setBounds (getLocalBounds());
}
