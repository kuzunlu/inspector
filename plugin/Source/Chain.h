#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include <memory>
#include <vector>

// Up to six plugins in series, each one with its own bypass. Like Plugin Doctor's chains.
// Not thread-safe by itself: InspectorProcessor holds its lock around process() on the audio thread and around every
// change on the message thread.
class PluginChain
{
public:
    static constexpr int maxPlugins = 6;

    struct Slot
    {
        std::unique_ptr<juce::AudioPluginInstance> plugin;
        juce::PluginDescription description;
        bool bypassed = false;
        juce::AudioBuffer<float> work;  // one channel for each of the plugin's inputs or outputs, whichever is more
    };

    int size() const                                   { return (int) slots.size(); }
    bool empty() const                                 { return slots.empty(); }
    bool full() const                                  { return size() >= maxPlugins; }
    const Slot& slot (int index) const                 { return slots[(size_t) index]; }
    juce::AudioPluginInstance* plugin (int index) const;  // nullptr when there is no such slot

    // Changes. insert gives the slot a work buffer for blocks of `block` samples (the plugin must already be prepared
    // for that when the chain is). remove hands the plugin back, to be deleted outside the lock.
    bool insert (int index, Slot slot, int block);
    std::unique_ptr<juce::AudioPluginInstance> remove (int index);
    void setBypassed (int index, bool bypassed);

    // Every plugin (message thread for VST3). prepare also makes the work buffers.
    void prepare (double rate, int block);
    void release();
    void reset();
    void setNonRealtime (bool nonRealtime);

    // The plugins that are not bypassed, their latencies added up.
    int latency() const;

    // The plugins in order, in place, on the first `channels` channels of buffer (a plugin with other channel counts
    // gets our first channel in its extra inputs, and its first output in our extra channels). Bypassed ones are left
    // out. Blocks longer than the prepared size pass through unchanged.
    void process (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi, int channels);

    // "Amp > Cab", or "" when empty.
    juce::String names() const;

private:
    std::vector<Slot> slots;
};

// A chain as one AudioProcessor, for Measure: it measures it like any plugin. With a second chain it is Plugin Doctor's
// "1 - 2": the same input through both, the first's output minus the second's, the one with less latency delayed to
// line up with the other (a null test: identical chains give silence). It uses the chains; InspectorProcessor owns them
// and keeps the audio thread away while this measures.
class ChainProcessor final : public juce::AudioProcessor
{
public:
    ChainProcessor (PluginChain& first, PluginChain* second, juce::String name);

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;
    void reset() override;
    void setNonRealtime (bool isNonRealtime) noexcept override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override             { return nullptr; }
    bool hasEditor() const override                                 { return false; }
    const juce::String getName() const override                     { return name; }
    bool acceptsMidi() const override                               { return false; }
    bool producesMidi() const override                              { return false; }
    double getTailLengthSeconds() const override                    { return 0.0; }
    int getNumPrograms() override                                   { return 1; }
    int getCurrentProgram() override                                { return 0; }
    void setCurrentProgram (int) override                           {}
    const juce::String getProgramName (int) override                { return {}; }
    void changeProgramName (int, const juce::String&) override      {}
    void getStateInformation (juce::MemoryBlock&) override          {}
    void setStateInformation (const void*, int) override            {}

private:
    // Delays a buffer's channels by a fixed number of samples (a ring per channel).
    struct Delay
    {
        juce::AudioBuffer<float> ring;
        int samples = 0, position = 0;
        void prepare (int channels, int delaySamples);
        void process (juce::AudioBuffer<float>& buffer, int channels, int n);
        void clear();
    };

    PluginChain& first;
    PluginChain* second;
    juce::String name;
    juce::AudioBuffer<float> other;  // the second chain's copy of the input
    Delay firstDelay, secondDelay;
};
