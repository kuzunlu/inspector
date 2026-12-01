#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "LiveTap.h"
#include "Measure.h"
#include "SignalGenerator.h"

#include <atomic>
#include <memory>

// Inspector: loads another plugin (VST3) and measures it from the outside.
// Live audio goes through the loaded plugin; with none loaded it passes through unchanged.
class InspectorProcessor final : public juce::AudioProcessor,
                                 private juce::Timer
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

    // The .vst3 files in the normal VST3 folders, without Inspector itself. They are only found, not loaded.
    juce::StringArray findInstalledPlugins();
    static juce::StringArray withoutInspector (juce::StringArray files);

    // The newest input and output, for the live view (the audio thread writes it, the message thread reads it).
    LiveTap liveTap;

    // Live mode's test signals: while one is chosen, it replaces the input.
    SignalGenerator generator;

    // What the window shows under the plugin (kept while the window is closed).
    enum class Panel { none, live, measure };
    Panel panel = Panel::live;
    bool liveScope = false;  // live mode's middle graph: the scope instead of the spectrum

    // Measuring. ---------------------------------------------------------------
    // Message thread: measures the loaded plugin on a background thread. Live audio is silent until it is done.
    // Returns why it can not start, or "".
    juce::String startMeasuring (const measure::Settings& settings);
    void cancelMeasuring()                                     { cancelRequested = true; }
    bool isMeasuring() const                                   { return measuring.load(); }
    double getMeasureProgress() const                          { return measureProgress.load(); }
    std::shared_ptr<const measure::Results> getResults() const;
    measure::Settings measureSettings;                         // what the window last chose
    std::shared_ptr<const measure::Results> held;               // A/B: results kept to compare with (message thread)

    // Message thread: measures now, on this thread, and keeps the results (the checks use it). Live audio is silent
    // meanwhile; afterwards the plugin is prepared for it again.
    measure::Results measureNow (const measure::Settings& settings, const std::function<bool (double)>& progress);

private:
    void runPlugin (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi);

    // Message thread (a VST3 plugin must be prepared there): hand the plugin to the measuring and back.
    void beginMeasuring (const measure::Settings& settings);
    void endMeasuring (std::shared_ptr<const measure::Results> finished);
    void timerCallback() override;  // gives the plugin back when the background measuring is done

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

    // While true, the audio thread leaves the plugin alone (it checks under pluginLock) and outputs silence.
    std::atomic<bool> measuring { false }, cancelRequested { false };
    std::atomic<double> measureProgress { 0.0 };
    std::unique_ptr<juce::Thread> measureThread;
    mutable juce::CriticalSection resultsLock;
    std::shared_ptr<const measure::Results> results, finishedResults;  // finished = from the thread, not handed back yet

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (InspectorProcessor)
};
