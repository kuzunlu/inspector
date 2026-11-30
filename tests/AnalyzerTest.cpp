// Inspector's checks. Loads Inspector Test FX like a DAW does and checks what comes out.
// Each line says "ok" or "FAIL" with the measured number and the expected one.
//
//   AnalyzerTest <repo folder>     (check.bat passes it)

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_events/juce_events.h>

#include <cmath>
#include <iostream>

namespace
{
int failures = 0;

void check (bool ok, const juce::String& what)
{
    std::cout << (ok ? "  ok    " : "  FAIL  ") << what << "\n";

    if (! ok)
        ++failures;
}

constexpr double rate = 48000.0;
constexpr int block = 256;

juce::String dB (double value)
{
    return value > 0.0 ? juce::String (20.0 * std::log10 (value), 1) + " dB" : juce::String ("-inf dB");
}

std::unique_ptr<juce::AudioPluginInstance> loadTestFx (juce::AudioPluginFormatManager& formats, const juce::File& file)
{
    juce::OwnedArray<juce::PluginDescription> types;

    for (auto* format : formats.getFormats())
        format->findAllTypesForFile (types, file.getFullPathName());

    if (types.isEmpty())
        return nullptr;

    juce::String error;
    auto plugin = formats.createPluginInstance (*types[0], rate, block, error);

    if (plugin == nullptr)
        std::cout << "  " << error << "\n";

    return plugin;
}

// 1 s of a 1 kHz sine at -6 dBFS, block by block, in both channels. Returns the biggest |output - input|.
double passThroughError (juce::AudioPluginInstance& plugin)
{
    plugin.setPlayConfigDetails (2, 2, rate, block);
    plugin.prepareToPlay (rate, block);

    juce::AudioBuffer<float> buffer (2, block);
    juce::MidiBuffer midi;
    double worst = 0.0;

    for (int start = 0; start < (int) rate; start += block)
    {
        for (int i = 0; i < block; ++i)
        {
            const auto x = (float) (0.5 * std::sin (2.0 * juce::MathConstants<double>::pi * 1000.0 * (start + i) / rate));
            buffer.setSample (0, i, x);
            buffer.setSample (1, i, x);
        }

        plugin.processBlock (buffer, midi);

        for (int i = 0; i < block; ++i)
        {
            const auto x = (float) (0.5 * std::sin (2.0 * juce::MathConstants<double>::pi * 1000.0 * (start + i) / rate));
            worst = std::max ({ worst, (double) std::abs (buffer.getSample (0, i) - x), (double) std::abs (buffer.getSample (1, i) - x) });
        }
    }

    plugin.releaseResources();
    return worst;
}
} // namespace

int main (int argc, char* argv[])
{
    juce::ScopedJuceInitialiser_GUI gui;

    if (argc < 2)
    {
        std::cout << "Usage: AnalyzerTest <repo folder>\n";
        return 1;
    }

    const juce::File repo (juce::File::getCurrentWorkingDirectory().getChildFile (argv[1]));
    const auto testFxFile = repo.getChildFile ("build/InspectorTestFx_artefacts/Release/VST3/Inspector Test FX.vst3");

    juce::AudioPluginFormatManager formats;
    formats.addFormat (std::make_unique<juce::VST3PluginFormat>());

    std::cout << "Loading Inspector Test FX\n";
    auto testFx = loadTestFx (formats, testFxFile);
    check (testFx != nullptr, "loads " + testFxFile.getFullPathName());

    if (testFx != nullptr)
    {
        check (testFx->getName() == "Inspector Test FX", "name: " + testFx->getName());

        // The sine is a float before and after, so passing it through must give back exactly the same numbers.
        const auto error = passThroughError (*testFx);
        check (error == 0.0, "pass-through: biggest difference " + dB (error) + " (expected -inf dB)");
    }

    std::cout << (failures == 0 ? "All passed\n" : juce::String (failures) + " failed\n");
    return failures == 0 ? 0 : 1;
}
