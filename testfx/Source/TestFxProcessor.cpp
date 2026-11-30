// Inspector Test FX: the plugin the checks measure. Its modes are simple and fixed, so the checks know exactly
// what Inspector must find. For now: a plain gain, then a plain delay that it reports as its latency.
// The defaults (0 dB, 0 samples) leave the audio exactly unchanged.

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
        addParameter (latency = new juce::AudioParameterInt (juce::ParameterID { "latency", 1 }, "Latency", 0, 4800, 0,
                                                             juce::AudioParameterIntAttributes().withLabel ("samples")));
    }

    // The latency changes only here, like in many real plugins (a DAW calls this again after a change).
    void prepareToPlay (double, int) override
    {
        delaySamples = latency->get();
        setLatencySamples (delaySamples);
        delayLine.setSize (2, std::max (1, delaySamples));
        delayLine.clear();
        delayPos = 0;
    }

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

        if (delaySamples == 0)
            return;

        const auto channels = std::min (buffer.getNumChannels(), delayLine.getNumChannels());

        for (int i = 0; i < buffer.getNumSamples(); ++i)
        {
            for (int ch = 0; ch < channels; ++ch)
            {
                const auto x = buffer.getSample (ch, i);
                buffer.setSample (ch, i, delayLine.getSample (ch, delayPos));
                delayLine.setSample (ch, delayPos, x);
            }

            delayPos = (delayPos + 1) % delaySamples;
        }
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
        juce::MemoryOutputStream stream (destData, false);
        stream.writeFloat (gainDb->get());
        stream.writeInt (latency->get());
    }

    void setStateInformation (const void* data, int sizeInBytes) override
    {
        juce::MemoryInputStream stream (data, (size_t) sizeInBytes, false);

        if (sizeInBytes >= (int) sizeof (float))
            *gainDb = stream.readFloat();

        if (sizeInBytes >= (int) (sizeof (float) + sizeof (int)))
            *latency = stream.readInt();
    }

private:
    juce::AudioParameterFloat* gainDb = nullptr;  // owned by the AudioProcessor
    juce::AudioParameterInt* latency = nullptr;   // owned by the AudioProcessor

    int delaySamples = 0;
    juce::AudioBuffer<float> delayLine;
    int delayPos = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (TestFxProcessor)
};
} // namespace

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new TestFxProcessor();
}
