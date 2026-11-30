// Inspector Test FX: the plugin the checks measure. Its modes are simple and fixed, so the checks know exactly
// what Inspector must find. The audio goes: mode -> gain -> delay (reported as latency, unless switched off).
// Modes: Gain (nothing more), EQ (1st-order high-pass at 200 Hz, then a +6 dB peak at 1 kHz, Q 1),
// Clip (clip (4 x input) at +-0.5, no oversampling), EQ clip EQ (that EQ, then that clip, then a 2nd-order low-pass
// at 3 kHz, Q 0.7071). The defaults leave the audio exactly unchanged.

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_dsp/juce_dsp.h>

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
        addParameter (mode = new juce::AudioParameterChoice (juce::ParameterID { "mode", 1 }, "Mode",
                                                             juce::StringArray { "Gain", "EQ", "Clip", "EQ clip EQ" }, 0));
        addParameter (reportLatency = new juce::AudioParameterBool (juce::ParameterID { "report_latency", 1 },
                                                                    "Report latency", true));
    }

    // The latency changes only here, like in many real plugins (a DAW calls this again after a change).
    void prepareToPlay (double sampleRate, int) override
    {
        delaySamples = latency->get();
        setLatencySamples (reportLatency->get() ? delaySamples : 0);
        delayLine.setSize (2, std::max (1, delaySamples));

        using Coefficients = juce::dsp::IIR::Coefficients<double>;
        const auto highPass = Coefficients::makeFirstOrderHighPass (sampleRate, 200.0);
        const auto peak = Coefficients::makePeakFilter (sampleRate, 1000.0, 1.0, juce::Decibels::decibelsToGain (6.0));
        const auto lowPass = Coefficients::makeLowPass (sampleRate, 3000.0, 0.7071);

        for (auto& f : highPasses)
            f.coefficients = highPass;

        for (auto& f : peaks)
            f.coefficients = peak;

        for (auto& f : lowPasses)
            f.coefficients = lowPass;

        reset();
    }

    void reset() override
    {
        delayLine.clear();
        delayPos = 0;

        for (auto& f : highPasses)
            f.reset();

        for (auto& f : peaks)
            f.reset();

        for (auto& f : lowPasses)
            f.reset();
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
        const auto channels = std::min (buffer.getNumChannels(), 2);
        const auto n = buffer.getNumSamples();

        if (mode->getIndex() == 1)
        {
            for (int ch = 0; ch < channels; ++ch)
                for (int i = 0; i < n; ++i)
                    buffer.setSample (ch, i, (float) peaks[(size_t) ch].processSample (
                                                 highPasses[(size_t) ch].processSample (buffer.getSample (ch, i))));
        }
        else if (mode->getIndex() == 2)
        {
            for (int ch = 0; ch < channels; ++ch)
                for (int i = 0; i < n; ++i)
                    buffer.setSample (ch, i, juce::jlimit (-0.5f, 0.5f, 4.0f * buffer.getSample (ch, i)));
        }
        else if (mode->getIndex() == 3)
        {
            for (int ch = 0; ch < channels; ++ch)
            {
                for (int i = 0; i < n; ++i)
                {
                    const auto c = (size_t) ch;
                    const auto pre = (float) peaks[c].processSample (highPasses[c].processSample (buffer.getSample (ch, i)));
                    buffer.setSample (ch, i, (float) lowPasses[c].processSample (juce::jlimit (-0.5f, 0.5f, 4.0f * pre)));
                }
            }
        }

        buffer.applyGain (juce::Decibels::decibelsToGain (gainDb->get()));

        if (delaySamples == 0)
            return;

        for (int i = 0; i < n; ++i)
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
        stream.writeInt (mode->getIndex());
        stream.writeBool (reportLatency->get());
    }

    void setStateInformation (const void* data, int sizeInBytes) override
    {
        juce::MemoryInputStream stream (data, (size_t) sizeInBytes, false);

        if (sizeInBytes >= (int) sizeof (float))
            *gainDb = stream.readFloat();

        if (sizeInBytes >= (int) (sizeof (float) + sizeof (int)))
            *latency = stream.readInt();

        if (sizeInBytes >= (int) (sizeof (float) + 2 * sizeof (int)))
            *mode = stream.readInt();

        if (sizeInBytes >= (int) (sizeof (float) + 2 * sizeof (int) + 1))
            *reportLatency = stream.readBool();
    }

private:
    // Owned by the AudioProcessor.
    juce::AudioParameterFloat* gainDb = nullptr;
    juce::AudioParameterInt* latency = nullptr;
    juce::AudioParameterChoice* mode = nullptr;
    juce::AudioParameterBool* reportLatency = nullptr;

    int delaySamples = 0;
    juce::AudioBuffer<float> delayLine;
    int delayPos = 0;
    std::array<juce::dsp::IIR::Filter<double>, 2> highPasses, peaks, lowPasses;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (TestFxProcessor)
};
} // namespace

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new TestFxProcessor();
}
