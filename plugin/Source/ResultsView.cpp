#include "ResultsView.h"

#include <cmath>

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

void levelAxis (Plot& p)
{
    p.xMin = -60.0;
    p.xMax = 6.0;
    p.xTicks = ticksBetween (-60.0, 6.0, 6.0);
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
    levelAxis (p);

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
    levelAxis (p);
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
    p.title = "Steps -40, -10, -40 dBFS (1 kHz): gain against before";
    p.yLabel = "dB";
    p.xLabel = "seconds";
    p.xMin = 0.0;
    p.xMax = 2.0;
    p.xTicks = ticksBetween (0.0, 2.0, 0.25);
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
    p.title = "H2 and H3 by input frequency (" + dbText (levelDb) + " dBFS sweep)";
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

        for (const auto* line : { &h.h2, &h.h3 })
        {
            Plot::Series s { line == &h.h2 ? "H2 (even)" : "H3 (odd)",
                             line == &h.h2 ? juce::Colour (0xff4da3ff) : juce::Colour (0xffff9933), {}, false };

            for (size_t i = 0; i < line->hz.size(); ++i)
                s.points.push_back ({ line->hz[i], std::max (line->db[i], p.yMin) });

            p.series.push_back (std::move (s));
        }
    }

    p.note = "aliasing leaks in, more at high Hz (Test FX clip: -57 dB at 1k, -30 dB at 5k)";
}

void spectrum (Plot& p, const measure::Results& r, int choice)
{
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
        byFrequencyLevel.addItem (dbText (db) + " dBFS sweep", juce::roundToInt (db) + 1000);

    byFrequencyLevel.setSelectedId (1000, juce::dontSendNotification);  // 0 dBFS
    byFrequencyLevel.onChange = [this] { showByFrequency(); };

    for (size_t i = 0; i < measure::intermodLevelsDb.size(); ++i)
        spectrumChoice.addItem ("Two tones at " + dbText (measure::intermodLevelsDb[i]) + " dBFS", (int) i + 1);

    spectrumChoice.addItem ("5 kHz at 0 dBFS (aliasing)", 4);
    spectrumChoice.addItem ("Silence (noise floor)", 5);
    spectrumChoice.setSelectedId (3, juce::dontSendNotification);
    spectrumChoice.onChange = [this] { showSpectrum(); };

    modelChoice.addItem ("The clipping curve", 1);
    modelChoice.addItem ("Response at each level", 2);
    modelChoice.addItem ("Gain", 3);
    modelChoice.addItem ("THD", 4);
    modelChoice.setSelectedId (1, juce::dontSendNotification);
    modelChoice.onChange = [this] { showModel(); };

    for (auto* tab : { &byFrequencyTab, &spectrumTab, &modelTab })
    {
        auto* box = tab == &byFrequencyTab ? &byFrequencyLevel : tab == &spectrumTab ? &spectrumChoice : &modelChoice;
        auto* plot = tab == &byFrequencyTab ? &byFrequencyPlot : tab == &spectrumTab ? &spectrumPlot : &modelPlot;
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
    tabs.addTab ("Response", tabColour, &responsePlot, false);
    tabs.addTab ("Levels", tabColour, &levelsPlot, false);
    tabs.addTab ("EQ split", tabColour, &eqSplitPlot, false);
    tabs.addTab ("Gain", tabColour, &gainPlot, false);
    tabs.addTab ("THD", tabColour, &thdPlot, false);
    tabs.addTab ("Harmonics", tabColour, &harmonicsTab, false);
    tabs.addTab ("H2/H3", tabColour, &byFrequencyTab, false);
    tabs.addTab ("Spectra", tabColour, &spectrumTab, false);
    tabs.addTab ("Curve", tabColour, &curvePlot, false);
    tabs.addTab ("Memory", tabColour, &memoryTab, false);
    tabs.addTab ("Model", tabColour, &modelTab, false);
    tabs.addTab ("Numbers", tabColour, &numbers, false);
    tabs.setCurrentTabIndex (numbersTab);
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

    numbers.setText (results->summary());

    if (results->error.isNotEmpty() || results->cancelled)
    {
        tabs.setCurrentTabIndex (numbersTab);
        return;
    }

    plots::response (responsePlot, *results);
    plots::levels (levelsPlot, *results);
    plots::eqSplit (eqSplitPlot, *results);
    plots::gain (gainPlot, *results);
    plots::thd (thdPlot, *results);
    plots::curve (curvePlot, *results);

    harmonicsHz.clear (juce::dontSendNotification);
    harmonicsLevel.clear (juce::dontSendNotification);

    for (const auto hz : measure::levelSweepHz)
        harmonicsHz.addItem (hzText (hz) + " Hz", juce::roundToInt (hz));

    for (const auto db : measure::levelSweepDbs())
        harmonicsLevel.addItem (dbText (db) + " dBFS in", juce::roundToInt (db) + 1000);

    harmonicsHz.setSelectedId (1000, juce::dontSendNotification);
    harmonicsLevel.setSelectedId (1000, juce::dontSendNotification);  // 0 dBFS
    showHarmonics();
    showMemory();
    showByFrequency();
    showSpectrum();
    showModel();

    if (tabs.getCurrentTabIndex() == numbersTab)
        tabs.setCurrentTabIndex (0);

    repaint();
}

void ResultsView::showHarmonics()
{
    if (results != nullptr)
        plots::harmonics (harmonicsPlot, *results, harmonicsHz.getSelectedId(), harmonicsLevel.getSelectedId() - 1000);

    harmonicsPlot.repaint();
}

void ResultsView::showMemory()
{
    if (results != nullptr)
    {
        if (memoryChoice.getSelectedId() == 1)
            plots::steps (memoryPlot, *results);
        else if (memoryChoice.getSelectedId() == 2)
            plots::afterLoud (memoryPlot, *results);
        else
            plots::gate (memoryPlot, *results);
    }

    memoryPlot.repaint();
}

void ResultsView::showByFrequency()
{
    if (results != nullptr)
        plots::harmonicsByFrequency (byFrequencyPlot, *results, byFrequencyLevel.getSelectedId() - 1000);

    byFrequencyPlot.repaint();
}

void ResultsView::showSpectrum()
{
    if (results != nullptr)
        plots::spectrum (spectrumPlot, *results, spectrumChoice.getSelectedId() - 1);

    spectrumPlot.repaint();
}

void ResultsView::showModel()
{
    if (results != nullptr)
    {
        if (modelChoice.getSelectedId() == 1)
            plots::modelCurve (modelPlot, *results);
        else if (modelChoice.getSelectedId() == 2)
            plots::modelResponse (modelPlot, *results);
        else if (modelChoice.getSelectedId() == 3)
            plots::modelGain (modelPlot, *results);
        else
            plots::modelThd (modelPlot, *results);
    }

    modelPlot.repaint();
}

void ResultsView::resized()
{
    tabs.setBounds (getLocalBounds());
}
