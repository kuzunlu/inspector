#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "Chain.h"
#include "LiveTap.h"
#include "Measure.h"
#include "SignalGenerator.h"

#include <array>
#include <atomic>
#include <memory>

// Inspector: loads other plugins (VST3) and measures them from the outside. Two chains of up to six plugins each (like
// Plugin Doctor's): live audio goes through the playing chain; an empty chain passes it through unchanged.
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

    // Both chains (which plugins, their own states, their bypass), which one plays, the comparing.
    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    // Message thread only. ---------------------------------------------------
    // loadPlugin puts the plugin in this .vst3 first in chain 1, in place of the one there; addPlugin adds one at the
    // end of a chain (0 or 1). They return an error text, or "" when it worked. unloadPlugin empties both chains.
    juce::String loadPlugin (const juce::File& file);
    juce::String addPlugin (int chain, const juce::File& file);
    void removePlugin (int chain, int index);
    void setPluginBypassed (int chain, int index, bool bypassed);
    void unloadPlugin();
    juce::AudioPluginInstance* getPlugin() const        { return chains[0].plugin (0); }  // chain 1's first
    juce::AudioPluginInstance* getPlugin (int chain, int index) const  { return chains[(size_t) chain].plugin (index); }
    const PluginChain& getChain (int chain) const       { return chains[(size_t) chain]; }
    juce::String getLoadError() const                   { return loadError; }  // why saved plugins did not load again

    // Which chain the live audio goes through (0 or 1).
    void setPlaying (int chain);
    int getPlaying() const                              { return playing.load(); }

    // With plugins in chain 2, Measure measures both chains (chain 2's results become B: both show in every graph),
    // or Plugin Doctor's "1 - 2": the same signal through both, chain 1's output minus chain 2's (a null test).
    enum class Compare { both, difference };
    Compare compare = Compare::both;

    // Which plugin's own window the editor shows (kept while the window is closed).
    int shownChain = 0, shownIndex = 0;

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
    enum class LiveGraph { spectrum, scope, harmonics };
    LiveGraph liveGraph = LiveGraph::spectrum;  // live mode's middle graph
    // Live mode: extra samples between input and output on top of the reported latency (some plugins report a wrong
    // latency, or none: the curve then shows a loop that is not there).
    int liveDelay = 0;
    // Inspector's window: its size (0: not set yet) and the page size chosen in its Size box (0 small, 1 medium,
    // 2 large). Saved with the project.
    int windowWidth = 0, windowHeight = 0, pageSize = 0;

    // Bypass (live audio only, for listening with and without): the audio goes around the plugin, and the live view
    // pairs input and output with no latency. Measure still measures the plugin.
    std::atomic<bool> bypassed { false };

    // Measuring. ---------------------------------------------------------------
    // Message thread: measures chain 1 (and chain 2, or 1 - 2: see Compare) on a background thread. Live audio is
    // silent until it is done. Returns why it can not start, or "".
    juce::String startMeasuring (const measure::Settings& settings);
    void cancelMeasuring()                                     { cancelRequested = true; }
    bool isMeasuring() const                                   { return measuring.load(); }
    double getMeasureProgress() const                          { return measureProgress.load(); }
    std::shared_ptr<const measure::Results> getResults() const;
    measure::Settings measureSettings;                         // what the window last chose
    std::shared_ptr<const measure::Results> held;               // A/B: results kept to compare with (message thread)

    // Message thread: measures now, on this thread, and keeps the results (the checks use it); chain 2's become held.
    // Live audio is silent meanwhile; afterwards the plugins are prepared for it again.
    measure::Results measureNow (const measure::Settings& settings, const std::function<bool (double)>& progress);

private:
    void runPlugin (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi);

    // Message thread (a VST3 plugin must be prepared there): hand the plugins to the measuring and back.
    void beginMeasuring (const measure::Settings& settings);
    void endMeasuring (std::shared_ptr<const measure::Results> finished, std::shared_ptr<const measure::Results> second);
    void timerCallback() override;  // gives the plugins back when the background measuring is done
    // Measures what beginMeasuring set up: the first target, then the second (if any) unless cancelled.
    std::pair<std::shared_ptr<const measure::Results>, std::shared_ptr<const measure::Results>>
        measureTargets (const measure::Settings& settings, const std::function<bool (double)>& progress);

    juce::String loadFile (int chain, int index, bool replace, const juce::File& file);
    juce::String loadInto (int chain, int index, bool replace, const juce::PluginDescription& description,
                           const juce::MemoryBlock* state, bool slotBypassed);
    // Changes the chains under the lock, with the plugins' windows closed meanwhile (a plugin must not be deleted while
    // its window is open).
    void changeChains (const std::function<void()>& change);
    void updateLatency();  // the playing chain's, reported to the host and used by the live view

    juce::AudioPluginFormatManager formats;
    juce::String loadError;

    // The audio thread holds the lock while it uses the chains; changes hold it only while they change them.
    juce::CriticalSection pluginLock;
    std::array<PluginChain, 2> chains;
    std::atomic<int> playing { 0 };
    bool prepared = false;
    double currentRate = 48000.0;
    int currentBlock = 512;

    // While true, the audio thread leaves the plugin alone (it checks under pluginLock) and outputs silence.
    std::atomic<bool> measuring { false }, cancelRequested { false };
    std::atomic<double> measureProgress { 0.0 };
    std::unique_ptr<juce::Thread> measureThread;
    mutable juce::CriticalSection resultsLock;
    std::shared_ptr<const measure::Results> results, finishedResults, finishedSecond;  // finished = from the thread
    std::unique_ptr<ChainProcessor> measuredFirst, measuredSecond;                    // while measuring

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (InspectorProcessor)
};
