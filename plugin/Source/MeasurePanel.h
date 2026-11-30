#pragma once

#include "PluginProcessor.h"

#include <juce_gui_basics/juce_gui_basics.h>

// The Measure panel: sample rate, block size, Start / Cancel, the progress, and the results as text.
class MeasurePanel final : public juce::Component,
                           private juce::Timer
{
public:
    explicit MeasurePanel (InspectorProcessor&);

    void paint (juce::Graphics&) override;
    void resized() override;
    void visibilityChanged() override;

private:
    void timerCallback() override;
    void startOrCancel();

    InspectorProcessor& processor;
    juce::ComboBox rateBox, blockBox;
    juce::Label rateLabel { {}, "Sample rate" }, blockLabel { {}, "Block size" }, progressLabel;
    juce::TextButton startButton { "Measure" };
    juce::TextEditor resultsText;
    std::shared_ptr<const measure::Results> shownResults;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MeasurePanel)
};
