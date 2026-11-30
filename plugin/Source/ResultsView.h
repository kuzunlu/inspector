#pragma once

#include "Measure.h"
#include "Plot.h"

#include <memory>

// Fill a plot from measured results. The results view and the report's pictures both use these.
namespace plots
{
void response (Plot&, const measure::Results&);
void levels (Plot&, const measure::Results&);
void eqSplit (Plot&, const measure::Results&);
void gain (Plot&, const measure::Results&);
void thd (Plot&, const measure::Results&);
void harmonics (Plot&, const measure::Results&, double hz, double inDb);
void curve (Plot&, const measure::Results&);
void steps (Plot&, const measure::Results&);
void afterLoud (Plot&, const measure::Results&);
void gate (Plot&, const measure::Results&);
} // namespace plots

// Measure's results as tabs: Response, Levels, EQ split, Gain, THD, Harmonics (pick the frequency and level), Curve,
// Memory (pick Steps, After loud or Gate), Numbers.
class ResultsView final : public juce::Component
{
public:
    ResultsView();
    ~ResultsView() override;

    void setResults (std::shared_ptr<const measure::Results> results);
    void setText (const juce::String& text);  // on the Numbers tab, before there are results
    void resized() override;

    Plot& getResponsePlot()  { return responsePlot; }

private:
    void showHarmonics();
    void showMemory();

    static constexpr int numbersTab = 8;

    // A tab that lays out its children whenever the tabs resize it.
    struct Tab final : public juce::Component
    {
        std::function<void()> onResize;
        void resized() override  { if (onResize != nullptr) onResize(); }
    };

    std::shared_ptr<const measure::Results> results;
    juce::TabbedComponent tabs { juce::TabbedButtonBar::TabsAtTop };
    Plot responsePlot, levelsPlot, eqSplitPlot, gainPlot, thdPlot, curvePlot, harmonicsPlot, memoryPlot;
    Tab harmonicsTab, memoryTab;
    juce::ComboBox harmonicsHz, harmonicsLevel, memoryChoice;
    juce::TextEditor numbers;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ResultsView)
};
