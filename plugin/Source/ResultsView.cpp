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
void response (Plot& p, const measure::Results& r)
{
    p.clear();
    p.title = "Small-signal response (-40 dBFS sweep)";
    p.yLabel = "dB";
    p.xLabel = "Hz";
    p.logX = true;
    p.xMin = 20.0;
    p.xMax = r.responseHz.empty() ? 20000.0 : r.responseHz.back();
    p.xTickText = hzText;

    for (const auto hz : { 20.0, 50.0, 100.0, 200.0, 500.0, 1000.0, 2000.0, 5000.0, 10000.0, 20000.0 })
        if (hz <= p.xMax * 1.001)
            p.xTicks.push_back (hz);

    auto lo = 0.0, hi = 0.0;

    if (! r.responseDb.empty())
    {
        lo = *std::min_element (r.responseDb.begin(), r.responseDb.end());
        hi = *std::max_element (r.responseDb.begin(), r.responseDb.end());
    }

    niceRange (lo, hi, 6.0, 24.0);
    p.yMin = std::max (lo, hi - 120.0);
    p.yMax = hi;
    p.yTicks = ticksBetween (p.yMin, p.yMax, p.yMax - p.yMin > 60.0 ? 12.0 : 6.0);
    p.yTickText = dbText;

    Plot::Series s { {}, juce::Colour (0xffff9933), {}, false };

    for (size_t i = 0; i < r.responseHz.size(); ++i)
        s.points.push_back ({ r.responseHz[i], r.responseDb[i] });

    p.series.push_back (std::move (s));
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
    tabs.addTab ("Gain", tabColour, &gainPlot, false);
    tabs.addTab ("THD", tabColour, &thdPlot, false);
    tabs.addTab ("Harmonics", tabColour, &harmonicsTab, false);
    tabs.addTab ("Curve", tabColour, &curvePlot, false);
    tabs.addTab ("Numbers", tabColour, &numbers, false);
    tabs.setCurrentTabIndex (5);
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
        tabs.setCurrentTabIndex (5);
        return;
    }

    plots::response (responsePlot, *results);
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

    if (tabs.getCurrentTabIndex() == 5)
        tabs.setCurrentTabIndex (0);

    repaint();
}

void ResultsView::showHarmonics()
{
    if (results != nullptr)
        plots::harmonics (harmonicsPlot, *results, harmonicsHz.getSelectedId(), harmonicsLevel.getSelectedId() - 1000);

    harmonicsPlot.repaint();
}

void ResultsView::resized()
{
    tabs.setBounds (getLocalBounds());
}
