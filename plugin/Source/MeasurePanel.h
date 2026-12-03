#pragma once

#include "PluginProcessor.h"
#include "ResultsView.h"

#include <juce_gui_basics/juce_gui_basics.h>

// The Measure panel: sample rate, block size, Start / Cancel, the progress, the results (graphs and numbers), saving
// them as a report, and A/B: "Hold as B" keeps these results, and the graphs draw them under the next ones.
class MeasurePanel final : public juce::Component,
                           private juce::Timer
{
public:
    explicit MeasurePanel (InspectorProcessor&);

    // Repeat quickly: after a quick measurement finishes (not cancelled, no error), the next one starts.
    static bool shouldRepeat (bool repeatOn, const measure::Results& last);

    void paint (juce::Graphics&) override;
    void resized() override;
    void visibilityChanged() override;

private:
    void timerCallback() override;
    void startOrCancel();
    void startQuick();
    void showDynamics();
    void saveReport();
    void holdOrClear();
    void updateHoldButton();

    InspectorProcessor& processor;
    juce::ComboBox rateBox, blockBox;
    juce::Label rateLabel { {}, "Sample rate" }, blockLabel { {}, "Block size" }, progressLabel;
    juce::TextButton startButton { "Measure" }, saveButton { "Save report" }, showButton { "Show report" },
        holdButton { "Hold as B" };
    juce::ToggleButton repeatButton { "Repeat quickly (response only)" };
    juce::TextButton dynamicsButton { "More settings..." };
    juce::ToggleButton differenceButton { "Show A - B" };
    double progress = 0.0;
    juce::ProgressBar progressBar { progress };
    ResultsView resultsView;
    std::shared_ptr<const measure::Results> shownResults;
    juce::File lastReport;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MeasurePanel)
};
