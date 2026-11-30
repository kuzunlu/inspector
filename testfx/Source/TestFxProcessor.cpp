// Inspector Test FX: the plugin the checks measure. Its modes are simple and fixed, so the checks know exactly
// what Inspector must find. For now it has one mode: a plain gain (0 dB by default = the audio passes through
// unchanged).

#include <juce_audio_processors/juce_audio_processors.h>

namespace
{
class TestFxProcessor final : public juce::AudioProcessor
{
public:
    TestFxProcessor()
        : AudioProcessor (BusesProperties()
                              .withInput ("Input", juce::AudioChannelSet::stereo(), true)
                              .withOutput ("Output", juce::AudioChannelSet::stereo(), true))
    {
        addParameter (gainDb = new juce::AudioParameterFloat (juce::ParameterID { "gain_db", 1 }, "Gain",
                                                              juce::NormalisableRange<float> (-24.0f, 24.0f), 0.0f,
                                                              juce::AudioParameterFloatAttributes().withLabel ("dB")));
    }

    void prepareToPlay (double, int) override {}
    void releaseResources() override {}

    bool isBusesLayoutSupported (const BusesLayout& layouts) const override
    {
        const auto out = layouts.getMainOutputChannelSet();

        if (out != juce::AudioChannelSet::mono() && out != juce::AudioChannelSet::stereo())
            return false;

        return layouts.getMainInputChannelSet() == out;
    }

    // 0 dB is exactly 1.0f, so the default changes nothing.
    void processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&) override
    {
        buffer.applyGain (juce::Decibels::decibelsToGain (gainDb->get()));
    }

    using AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override             { return new juce::GenericAudioProcessorEditor (*this); }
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

    void getStateInformation (juce::MemoryBlock& destData) override
    {
        juce::MemoryOutputStream (destData, false).writeFloat (gainDb->get());
    }

    void setStateInformation (const void* data, int sizeInBytes) override
    {
        if (sizeInBytes >= (int) sizeof (float))
            *gainDb = juce::MemoryInputStream (data, (size_t) sizeInBytes, false).readFloat();
    }

private:
    juce::AudioParameterFloat* gainDb = nullptr;  // owned by the AudioProcessor


    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (TestFxProcessor)
};
} // namespace

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new TestFxProcessor();
}
