#pragma once

#include "PluginProcessor.h"

#include <juce_gui_basics/juce_gui_basics.h>

// Inspector's window. For now only the name and the version.
class InspectorEditor final : public juce::AudioProcessorEditor
{
public:
    explicit InspectorEditor (InspectorProcessor&);

    void paint (juce::Graphics&) override;

private:
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (InspectorEditor)
};
