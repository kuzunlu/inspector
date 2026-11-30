#pragma once

#include "PluginProcessor.h"

#include <juce_gui_basics/juce_gui_basics.h>

// Inspector's window: a bar to load a plugin, and the loaded plugin's own window below it.
class InspectorEditor final : public juce::AudioProcessorEditor,
                              private juce::ComponentListener
{
public:
    explicit InspectorEditor (InspectorProcessor&);
    ~InspectorEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;

    // The processor calls these around a plugin change: the old plugin's window must go before the plugin does.
    void pluginChanging();
    void pluginChanged();

    juce::AudioProcessorEditor* getPluginEditor() const  { return pluginEditor.get(); }

private:
    void componentMovedOrResized (juce::Component&, bool wasMoved, bool wasResized) override;
    void showLoadMenu();
    void browse();
    void load (const juce::File& file);
    void updateSize();

    InspectorProcessor& processor;
    juce::TextButton loadButton { "Load plugin..." }, unloadButton { "Unload" };
    juce::Label status;
    std::unique_ptr<juce::AudioProcessorEditor> pluginEditor;
    std::unique_ptr<juce::FileChooser> chooser;
    juce::StringArray menuFiles;

    static constexpr int barHeight = 36;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (InspectorEditor)
};
