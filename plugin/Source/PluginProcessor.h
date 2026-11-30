#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "LiveTap.h"

// Inspector: loads another plugin (VST3) and measures it from the outside.
// Live audio goes through the loaded plugin; with none loaded it passes through unchanged.
class InspectorProcessor final : public juce::AudioProcessor
{
public:
    InspectorProcessor();
    ~InspectorProcessor() override;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;

    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override                                 { return true; }

    const juce::String getName() const override                     { return JucePlugin_Name; }
    bool acceptsMidi() const override                               { return false; }
    bool producesMidi() const override                              { return false; }
    double getTailLengthSeconds() const override                    { return 0.0; }

    int getNumPrograms() override                                   { return 1; }
    int getCurrentProgram() override                                { return 0; }
    void setCurrentProgram (int) override                           {}
    const juce::String getProgramName (int) override                { return {}; }
    void changeProgramName (int, const juce::String&) override      {}

    // The loaded plugin (which one, and its own state).
    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    // Message thread only. ---------------------------------------------------
    // Loads the plugin in this .vst3 and puts it in the audio path. Returns an error text, or "" when it worked.
    juce::String loadPlugin (const juce::File& file);
    void unloadPlugin();
    juce::AudioPluginInstance* getPlugin() const  { return plugin.get(); }
    juce::String getLoadError() const             { return loadError; }  // why the saved plugin did not load again

    // The .vst3 files in the normal VST3 folders. They are only found, not loaded.
    juce::StringArray findInstalledPlugins();

    // The newest input and output, for the live view (the audio thread writes it, the message thread reads it).
    LiveTap liveTap;
    bool showLive = true;  // what the window shows (kept while the window is closed)

private:
    void runPlugin (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi);

    juce::String loadPlugin (const juce::PluginDescription& description, const juce::MemoryBlock* state);
    void swapPlugin (std::unique_ptr<juce::AudioPluginInstance> newPlugin, juce::AudioBuffer<float> newBuffer);

    juce::AudioPluginFormatManager formats;
    juce::PluginDescription pluginDescription;      // of the loaded plugin
    juce::String loadError;

    // The audio thread holds the lock while it uses these; swapPlugin holds it only while it swaps them.
    juce::CriticalSection pluginLock;
    std::unique_ptr<juce::AudioPluginInstance> plugin;
    juce::AudioBuffer<float> pluginBuffer;           // enough channels for the plugin's inputs and outputs
    bool prepared = false;
    double currentRate = 48000.0;
    int currentBlock = 512;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (InspectorProcessor)
};
