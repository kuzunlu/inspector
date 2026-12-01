// Inspector Test FX: the plugin the checks measure. Its modes are simple and fixed, so the checks know exactly
// what Inspector must find. The audio goes: mode -> gain -> delay (reported as latency, unless switched off).
// Modes: Gain (nothing more), EQ (1st-order high-pass at 200 Hz, then a +6 dB peak at 1 kHz, Q 1),
// Clip (clip (4 x input) at +-0.5, no oversampling), EQ clip EQ (that EQ, then that clip, then a 2nd-order low-pass
// at 3 kHz, Q 0.7071). Noise adds white noise of a known RMS at the end. Right gain changes only the right output
// (after Gain), so Inspector's stereo view has something to find. Work waits (busy, like real processing) a set time
// in every block, for Inspector's CPU meter. The defaults leave the audio exactly unchanged.
// Modes with memory, all from the power over the last 1 ms (one period of 1 kHz: no ripple for the checks' tones):
//   Compressor: threshold -23 dB RMS, ratio 4; the gain reduction (dB) moves with 10 ms when it grows (attack) and
//               200 ms when it shrinks (release).
//   Gate:       open (gain 1) above -60 dB RMS, closed (0) below; the gain moves with 1 ms.
//   Bias shift: tanh (4 x + b) - tanh (b), where b moves toward -0.5 x RMS with 20 ms when it grows and 100 ms when
//               it shrinks: after loud playing the curve is off-centre for a while, like a tube stage's bias.

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_dsp/juce_dsp.h>

namespace
{
// The power (mean of x^2) over the last 1 ms.
struct Power
{
    std::vector<double> squares;
    size_t pos = 0;
    double sum = 0.0;

    void prepare (double sampleRate)
    {
        squares.assign ((size_t) std::lround (0.001 * sampleRate), 0.0);
        reset();
    }

    void reset()
    {
        std::fill (squares.begin(), squares.end(), 0.0);
        pos = 0;
        sum = 0.0;
    }

    double next (float x)
    {
        const auto square = (double) x * x;
        sum += square - squares[pos];
        squares[pos] = square;
        pos = (pos + 1) % squares.size();
        return std::max (sum, 0.0) / (double) squares.size();
    }
};

// One step of a one-pole smoother with time constant `seconds`.
double coefficient (double seconds, double sampleRate)
{
    return std::exp (-1.0 / (seconds * sampleRate));
}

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
                                                             juce::StringArray { "Gain", "EQ", "Clip", "EQ clip EQ",
                                                                                 "Compressor", "Gate", "Bias shift" },
                                                             0));
        addParameter (reportLatency = new juce::AudioParameterBool (juce::ParameterID { "report_latency", 1 },
                                                                    "Report latency", true));
        addParameter (noiseDb = new juce::AudioParameterFloat (juce::ParameterID { "noise_db", 1 }, "Noise",
                                                               juce::NormalisableRange<float> (-140.0f, -40.0f), -140.0f,
                                                               juce::AudioParameterFloatAttributes().withLabel ("dB RMS (-140 = off)")));
        addParameter (rightGainDb = new juce::AudioParameterFloat (juce::ParameterID { "right_gain_db", 1 }, "Right gain",
                                                                   juce::NormalisableRange<float> (-24.0f, 24.0f), 0.0f,
                                                                   juce::AudioParameterFloatAttributes().withLabel ("dB")));
        addParameter (workUs = new juce::AudioParameterInt (juce::ParameterID { "work_us", 1 }, "Work", 0, 5000, 0,
                                                            juce::AudioParameterIntAttributes().withLabel ("us per block")));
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

        for (auto& p : powers)
            p.prepare (sampleRate);

        attack = coefficient (0.010, sampleRate);
        release = coefficient (0.200, sampleRate);
        gateSmooth = coefficient (0.001, sampleRate);
        biasCharge = coefficient (0.020, sampleRate);
        biasRelease = coefficient (0.100, sampleRate);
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

        for (auto& p : powers)
            p.reset();

        memory = { 0.0, 0.0 };
        random.setSeed (1);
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
        if (const auto us = workUs->get(); us > 0)
        {
            const auto end = juce::Time::getHighResolutionTicks() + juce::Time::secondsToHighResolutionTicks (us / 1e6);

            while (juce::Time::getHighResolutionTicks() < end)
            {
            }
        }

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
        else if (mode->getIndex() >= 4)
        {
            for (int ch = 0; ch < channels; ++ch)
                for (int i = 0; i < n; ++i)
                    buffer.setSample (ch, i, withMemory ((size_t) ch, buffer.getSample (ch, i)));
        }

        buffer.applyGain (juce::Decibels::decibelsToGain (gainDb->get()));

        if (channels > 1)
            buffer.applyGain (1, 0, n, juce::Decibels::decibelsToGain (rightGainDb->get()));

        // White noise of this RMS (even between -a and a has RMS a / sqrt 3), the same every time after reset().
        if (noiseDb->get() > -139.9f)
        {
            const auto a = std::pow (10.0, noiseDb->get() / 20.0) * std::sqrt (3.0);

            for (int i = 0; i < n; ++i)
                for (int ch = 0; ch < channels; ++ch)
                    buffer.setSample (ch, i, buffer.getSample (ch, i) + (float) (a * (2.0 * random.nextDouble() - 1.0)));
        }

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
    // Compressor, Gate and Bias shift. memory[c] is the gain reduction in dB, the gate's gain, or the bias b.
    float withMemory (size_t c, float x)
    {
        const auto power = powers[c].next (x);
        const auto db = 10.0 * std::log10 (power + 1e-30);
        auto& m = memory[c];

        switch (mode->getIndex())
        {
            case 4:
            {
                const auto target = std::max (0.0, (1.0 - 1.0 / 4.0) * (db + 23.0));
                const auto a = target > m ? attack : release;
                m = target + (m - target) * a;
                return (float) (x * std::pow (10.0, -m / 20.0));
            }

            case 5:
            {
                const auto target = db > -60.0 ? 1.0 : 0.0;
                m = target + (m - target) * gateSmooth;
                return (float) (x * m);
            }

            default:
            {
                const auto target = -0.5 * std::sqrt (power);
                const auto a = std::abs (target) > std::abs (m) ? biasCharge : biasRelease;
                m = target + (m - target) * a;
                return (float) (std::tanh (4.0 * x + m) - std::tanh (m));
            }
        }
    }

    // Owned by the AudioProcessor.
    juce::AudioParameterFloat* gainDb = nullptr;
    juce::AudioParameterInt* latency = nullptr;
    juce::AudioParameterChoice* mode = nullptr;
    juce::AudioParameterBool* reportLatency = nullptr;
    juce::AudioParameterFloat* noiseDb = nullptr;
    juce::AudioParameterFloat* rightGainDb = nullptr;
    juce::AudioParameterInt* workUs = nullptr;
    juce::Random random;

    int delaySamples = 0;
    juce::AudioBuffer<float> delayLine;
    int delayPos = 0;
    std::array<juce::dsp::IIR::Filter<double>, 2> highPasses, peaks, lowPasses;
    std::array<Power, 2> powers;
    std::array<double, 2> memory {};
    double attack = 0.0, release = 0.0, gateSmooth = 0.0, biasCharge = 0.0, biasRelease = 0.0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (TestFxProcessor)
};
} // namespace

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new TestFxProcessor();
}
