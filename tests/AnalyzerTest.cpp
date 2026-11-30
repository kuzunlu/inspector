// Inspector's checks. Loads Inspector Test FX like a DAW does, and drives Inspector's own code (built in) with it.
// Each line says "ok" or "FAIL" with the measured number and the expected one.
//
//   AnalyzerTest <repo folder>     (check.bat passes it)

#include "../plugin/Source/Analysis.h"
#include "../plugin/Source/LiveView.h"
#include "../plugin/Source/PluginEditor.h"
#include "../plugin/Source/PluginProcessor.h"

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

struct Played
{
    double gainDb = 0.0;           // the output's level against the input's
    double worstDifference = 0.0;  // the biggest |output - input|
};

// 1 s of a 1 kHz sine at -6 dBFS, block by block, in both channels.
Played play (juce::AudioProcessor& processor)
{
    processor.setPlayConfigDetails (2, 2, rate, block);
    processor.prepareToPlay (rate, block);

    juce::AudioBuffer<float> buffer (2, block);
    juce::MidiBuffer midi;
    double inOut = 0.0, inIn = 0.0;
    Played result;

    for (int start = 0; start < (int) rate; start += block)
    {
        for (int i = 0; i < block; ++i)
        {
            const auto x = (float) (0.5 * std::sin (2.0 * juce::MathConstants<double>::pi * 1000.0 * (start + i) / rate));
            buffer.setSample (0, i, x);
            buffer.setSample (1, i, x);
        }

        processor.processBlock (buffer, midi);

        for (int i = 0; i < block; ++i)
        {
            const auto x = (float) (0.5 * std::sin (2.0 * juce::MathConstants<double>::pi * 1000.0 * (start + i) / rate));

            for (int ch = 0; ch < 2; ++ch)
            {
                const auto y = buffer.getSample (ch, i);
                inOut += (double) x * y;
                inIn += (double) x * x;
                result.worstDifference = std::max (result.worstDifference, (double) std::abs (y - x));
            }
        }
    }

    processor.releaseResources();
    result.gainDb = 20.0 * std::log10 (inOut / inIn);
    return result;
}

juce::AudioProcessorParameter* findParameter (juce::AudioProcessor& processor, const juce::String& name)
{
    for (auto* parameter : processor.getParameters())
        if (parameter->getName (100) == name)
            return parameter;

    return nullptr;
}

juce::String gainText (double gainDb)
{
    return juce::String (gainDb, 3) + " dB";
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

    {
        std::cout << "Inspector Test FX, loaded directly\n";
        juce::AudioPluginFormatManager formats;
        formats.addFormat (std::make_unique<juce::VST3PluginFormat>());

        auto testFx = loadTestFx (formats, testFxFile);
        check (testFx != nullptr, "loads " + testFxFile.getFullPathName());

        if (testFx != nullptr)
        {
            check (testFx->getName() == "Inspector Test FX", "name: " + testFx->getName());

            // The sine is a float before and after, and 0 dB is exactly 1.0f, so the numbers must stay exactly the same.
            const auto played = play (*testFx);
            check (played.worstDifference == 0.0,
                   "passes through at 0 dB: biggest difference " + dB (played.worstDifference) + " (expected -inf dB)");
        }
    }

    {
        std::cout << "Inspector, no plugin loaded\n";
        InspectorProcessor inspector;
        const auto played = play (inspector);
        check (played.worstDifference == 0.0,
               "passes through: biggest difference " + dB (played.worstDifference) + " (expected -inf dB)");
    }

    {
        std::cout << "Inspector loads Inspector Test FX\n";
        InspectorProcessor inspector;
        const auto error = inspector.loadPlugin (testFxFile);
        auto* testFx = inspector.getPlugin();
        check (error.isEmpty() && testFx != nullptr, "loads it" + (error.isEmpty() ? juce::String() : ": " + error));

        if (testFx != nullptr)
        {
            check (testFx->getName() == "Inspector Test FX", "name: " + testFx->getName());

            // The audio must really go through the plugin: set its Gain to -6 dB (0.375 on its -24..+24 dB range).
            auto* gain = findParameter (*testFx, "Gain");
            check (gain != nullptr, "has its Gain parameter");

            if (gain != nullptr)
                gain->setValue (0.375f);

            const auto played = play (inspector);
            check (std::abs (played.gainDb + 6.0) < 0.001,
                   "the audio goes through it: gain " + gainText (played.gainDb) + " (expected -6.000 dB)");

            // Like a DAW saving the project and opening it again: the same plugin, with its Gain still at -6 dB.
            juce::MemoryBlock state;
            inspector.getStateInformation (state);
            InspectorProcessor restored;
            restored.setStateInformation (state.getData(), (int) state.getSize());
            const auto restoredName = restored.getPlugin() != nullptr ? restored.getPlugin()->getName() : juce::String ("none");
            check (restoredName == "Inspector Test FX", "saved and loaded again: plugin " + restoredName);

            if (restored.getPlugin() != nullptr)
            {
                const auto replayed = play (restored);
                check (std::abs (replayed.gainDb + 6.0) < 0.001,
                       "saved and loaded again: gain " + gainText (replayed.gainDb) + " (expected -6.000 dB)");
            }

            // The window shows the plugin's own window, and closes it before the plugin goes.
            std::unique_ptr<juce::AudioProcessorEditor> editor (inspector.createEditorAndMakeActive());
            auto* inspectorEditor = dynamic_cast<InspectorEditor*> (editor.get());
            check (inspectorEditor != nullptr && inspectorEditor->getPluginEditor() != nullptr,
                   "the window shows the plugin's window");

            inspector.unloadPlugin();
            check (inspectorEditor != nullptr && inspectorEditor->getPluginEditor() == nullptr,
                   "Unload closes the plugin's window");

            const auto unloaded = play (inspector);
            check (unloaded.worstDifference == 0.0,
                   "after Unload it passes through: biggest difference " + dB (unloaded.worstDifference) + " (expected -inf dB)");

            inspector.loadPlugin (testFxFile);
            check (inspectorEditor != nullptr && inspectorEditor->getPluginEditor() != nullptr,
                   "loaded again while the window is open: the window shows it");

            editor.reset();
        }
    }

    {
        std::cout << "Live view: Inspector Test FX at -6 dB with 100 samples of latency\n";
        InspectorProcessor inspector;
        inspector.loadPlugin (testFxFile);
        auto* testFx = inspector.getPlugin();
        auto* gain = testFx != nullptr ? findParameter (*testFx, "Gain") : nullptr;
        auto* latency = testFx != nullptr ? findParameter (*testFx, "Latency") : nullptr;
        check (gain != nullptr && latency != nullptr, "has its Gain and Latency parameters");

        if (gain != nullptr && latency != nullptr)
        {
            gain->setValue (0.375f);              // -6 dB on -24..+24 dB
            latency->setValue (100.0f / 4800.0f);  // 100 samples on 0..4800

            // A VST3 parameter reaches the plugin with the next block, and the latency changes only at prepareToPlay:
            // the first play delivers it, the second one (prepared again) has it.
            play (inspector);
            play (inspector);
            check (inspector.getLatencySamples() == 100,
                   "tells the DAW the plugin's latency: " + juce::String (inspector.getLatencySamples()) + " samples (expected 100)");

            // The newest 4096 output samples, each paired with the input sample that made it (100 samples earlier).
            std::vector<float> in, out;
            const auto read = inspector.liveTap.read (in, out, LiveView::samples);
            check (read, "the live tap has the newest " + juce::String (LiveView::samples) + " samples");

            if (read)
            {
                // A plain gain must give a straight line, exactly: out = gain x in for every pair.
                const auto g = juce::Decibels::decibelsToGain (-6.0f);
                double worst = 0.0;

                for (size_t i = 0; i < in.size(); ++i)
                    worst = std::max (worst, (double) std::abs (out[i] - g * in[i]));

                check (worst < 1e-6, "input-to-output curve is the straight line out = -6 dB x in: biggest distance "
                                         + dB (worst) + " (expected below -120 dB)");

                // What the live view shows.
                const auto frame = LiveView::analyse (in, out, rate);
                const auto inPeakDb = analysis::toDb (frame.inPeak), outPeakDb = analysis::toDb (frame.outPeak);
                const auto gainDb = analysis::toDb (frame.outRms / frame.inRms);
                check (std::abs (inPeakDb + 6.021) < 0.01 && std::abs (outPeakDb + 12.021) < 0.01,
                       "peaks: input " + juce::String (inPeakDb, 3) + " dBFS, output " + juce::String (outPeakDb, 3)
                           + " dBFS (expected -6.021 and -12.021)");
                check (std::abs (gainDb + 6.0) < 0.001, "gain (RMS) " + gainText (gainDb) + " (expected -6.000 dB)");

                // The spectrum: 1 kHz falls between two bins here (85.33 x 11.72 Hz), so this tests the added-up bins.
                const auto inSineDb = analysis::toDb (analysis::sineAmplitude (frame.inSpectrum, 1000.0));
                const auto outSineDb = analysis::toDb (analysis::sineAmplitude (frame.outSpectrum, 1000.0));
                check (std::abs (inSineDb + 6.021) < 0.02 && std::abs (outSineDb + 12.021) < 0.02,
                       "spectrum at 1 kHz: input " + juce::String (inSineDb, 3) + " dBFS, output "
                           + juce::String (outSineDb, 3) + " dBFS (expected -6.021 and -12.021)");
            }
        }
    }

    {
        std::cout << "Inspector opens a project whose plugin is gone\n";
        juce::PluginDescription gone;
        gone.name = "Gone";
        gone.pluginFormatName = "VST3";
        gone.fileOrIdentifier = repo.getChildFile ("build/nowhere/Gone.vst3").getFullPathName();

        juce::XmlElement xml ("Inspector");
        xml.createNewChildElement ("Plugin")->addChildElement (gone.createXml().release());
        juce::MemoryBlock state;
        juce::AudioProcessor::copyXmlToBinary (xml, state);

        InspectorProcessor inspector;
        inspector.setStateInformation (state.getData(), (int) state.getSize());
        check (inspector.getPlugin() == nullptr && inspector.getLoadError().isNotEmpty(),
               "stays empty and says why: \"" + inspector.getLoadError() + "\"");
    }

    std::cout << (failures == 0 ? "All passed\n" : juce::String (failures) + " failed\n");
    return failures == 0 ? 0 : 1;
}
