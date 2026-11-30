#include "PluginEditor.h"

InspectorEditor::InspectorEditor (InspectorProcessor& p)
    : AudioProcessorEditor (p)
{
    setSize (600, 400);
}

void InspectorEditor::paint (juce::Graphics& g)
{
    g.fillAll (juce::Colour (0xff1e1e1e));
    g.setColour (juce::Colours::white);
    g.setFont (20.0f);
    g.drawText (juce::String ("Inspector ") + INSPECTOR_VERSION, getLocalBounds(), juce::Justification::centred);
}
