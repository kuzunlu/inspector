// Inspector's checks. Loads Inspector Test FX like a DAW does, and drives Inspector's own code (built in) with it.
// Each line says "ok" or "FAIL" with the measured number and the expected one.
//
//   AnalyzerTest <repo folder>     (check.bat passes it)

#include "../plugin/Source/Analysis.h"
#include "../plugin/Source/CustomAmp.h"
#include "../plugin/Source/LiveView.h"
#include "../plugin/Source/MeasurePanel.h"
#include "../plugin/Source/NativeClip.h"
#include "../plugin/Source/PluginEditor.h"
#include "../plugin/Source/PluginProcessor.h"
#include "../plugin/Source/Report.h"
#include "../plugin/Source/ResultsView.h"

#include <juce_dsp/juce_dsp.h>

#include <cmath>
#include <complex>
#include <iostream>
#include <thread>

namespace
{
int failures = 0;

void check (bool ok, const juce::String& what)
{
    std::cout << (ok ? "  ok    " : "  FAIL  ") << what << std::endl;  // flushed: a crash must not hide the lines before it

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
    double lateGainDb = 0.0;       // RMS out against in over the last half: right also when the output comes late
};

// 1 s of a 1 kHz sine at -6 dBFS, block by block, in both channels. Prepares the processor first; release = false
// leaves it prepared afterwards (like a DAW that keeps playing).
Played play (juce::AudioProcessor& processor, int blockSize = block, bool release = true)
{
    processor.setPlayConfigDetails (2, 2, rate, blockSize);
    processor.prepareToPlay (rate, blockSize);

    juce::AudioBuffer<float> buffer (2, blockSize);
    juce::MidiBuffer midi;
    double inOut = 0.0, inIn = 0.0, lateIn = 0.0, lateOut = 0.0;
    Played result;

    for (int start = 0; start < (int) rate; start += blockSize)
    {
        for (int i = 0; i < blockSize; ++i)
        {
            const auto x = (float) (0.5 * std::sin (2.0 * juce::MathConstants<double>::pi * 1000.0 * (start + i) / rate));
            buffer.setSample (0, i, x);
            buffer.setSample (1, i, x);
        }

        processor.processBlock (buffer, midi);

        for (int i = 0; i < blockSize; ++i)
        {
            const auto x = (float) (0.5 * std::sin (2.0 * juce::MathConstants<double>::pi * 1000.0 * (start + i) / rate));

            for (int ch = 0; ch < 2; ++ch)
            {
                const auto y = buffer.getSample (ch, i);
                inOut += (double) x * y;
                inIn += (double) x * x;
                result.worstDifference = std::max (result.worstDifference, (double) std::abs (y - x));

                if (start >= (int) rate / 2)
                {
                    lateIn += (double) x * x;
                    lateOut += (double) y * y;
                }
            }
        }
    }

    if (release)
        processor.releaseResources();

    result.gainDb = 20.0 * std::log10 (inOut / inIn);
    result.lateGainDb = 10.0 * std::log10 (lateOut / lateIn);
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

// Sets a Test FX parameter by its value on 0 to 1. It reaches the plugin with the next processed block.
void setParameter (juce::AudioProcessor& p, const juce::String& name, float normalised)
{
    if (auto* parameter = findParameter (p, name))
        parameter->setValue (normalised);
    else
        check (false, "Test FX has no parameter " + name);
}

// Test FX's Mode by its name (as in TestFxProcessor.cpp). A choice reaches the plugin as index / (choices - 1).
void setMode (juce::AudioProcessor& p, const juce::String& name)
{
    const juce::StringArray modes { "Gain", "EQ", "Clip", "EQ clip EQ", "Compressor", "Gate", "Bias shift" };
    if (! modes.contains (name))
        check (false, "Test FX has a mode " + name);

    setParameter (p, "Mode", (float) modes.indexOf (name) / (float) (modes.size() - 1));
}

// Test FX's EQ, exactly: the same filter designs as in TestFxProcessor.cpp, their magnitude in dB.
double testFxEqDb (double hz, double sampleRate)
{
    using Coefficients = juce::dsp::IIR::Coefficients<double>;
    const auto highPass = Coefficients::makeFirstOrderHighPass (sampleRate, 200.0);
    const auto peak = Coefficients::makePeakFilter (sampleRate, 1000.0, 1.0, juce::Decibels::decibelsToGain (6.0));
    return 20.0 * std::log10 (highPass->getMagnitudeForFrequency (hz, sampleRate)
                              * peak->getMagnitudeForFrequency (hz, sampleRate));
}

// Test FX's EQ as a complex number: magnitude and phase of the same filter designs.
std::complex<double> testFxEq (double hz, double sampleRate)
{
    using Coefficients = juce::dsp::IIR::Coefficients<double>;
    const auto highPass = Coefficients::makeFirstOrderHighPass (sampleRate, 200.0);
    const auto peak = Coefficients::makePeakFilter (sampleRate, 1000.0, 1.0, juce::Decibels::decibelsToGain (6.0));
    return std::polar (highPass->getMagnitudeForFrequency (hz, sampleRate) * peak->getMagnitudeForFrequency (hz, sampleRate),
                       highPass->getPhaseForFrequency (hz, sampleRate) + peak->getPhaseForFrequency (hz, sampleRate));
}

// Test FX's Clip on a sampled sine, exactly: the DFT of one whole period (rate / hz samples) of clip (4 x a sin), with
// the same float steps as Measure's sine and the plugin. Aliasing included: that is what a plugin without
// oversampling really puts out.
struct ExactClip
{
    double gainDb = 0.0, thdPercent = 0.0;
    std::vector<double> harmonicsDb;
};

ExactClip exactClip (double hz, double db, double sampleRate)
{
    const auto period = (int) std::lround (sampleRate / hz);
    const auto amplitude = juce::Decibels::decibelsToGain (db);
    std::vector<float> x ((size_t) period), y ((size_t) period);

    for (int i = 0; i < period; ++i)
    {
        x[(size_t) i] = (float) (amplitude * std::sin (juce::MathConstants<double>::twoPi * hz * i / sampleRate));
        y[(size_t) i] = juce::jlimit (-0.5f, 0.5f, 4.0f * x[(size_t) i]);
    }

    const auto harmonic = [period] (const std::vector<float>& s, int k)
    {
        std::complex<double> sum;

        for (int i = 0; i < period; ++i)
            sum += (double) s[(size_t) i] * std::polar (1.0, -juce::MathConstants<double>::twoPi * k * i / period);

        return 2.0 * std::abs (sum) / period;
    };

    ExactClip e;
    const auto out1 = harmonic (y, 1);
    e.gainDb = 20.0 * std::log10 (out1 / harmonic (x, 1));
    double sum = 0.0;

    for (int k = 2; k <= 9 && k * hz <= 20000.0; ++k)
    {
        const auto a = harmonic (y, k);
        e.harmonicsDb.push_back (20.0 * std::log10 (std::max (a / out1, 1e-30)));
        sum += a * a;
    }

    e.thdPercent = 100.0 * std::sqrt (sum) / out1;
    return e;
}

// values[i] at the hz[i] nearest to `at`.
double valueNear (const std::vector<double>& hz, const std::vector<double>& values, double at)
{
    size_t best = 0;

    for (size_t i = 0; i < hz.size(); ++i)
        if (std::abs (hz[i] - at) < std::abs (hz[best] - at))
            best = i;

    return values.empty() ? 0.0 : values[best];
}

// The response at the 1/24-octave point nearest to hz.
double responseAt (const measure::Results& r, double hz)
{
    size_t best = 0;

    for (size_t i = 0; i < r.responseHz.size(); ++i)
        if (std::abs (r.responseHz[i] - hz) < std::abs (r.responseHz[best] - hz))
            best = i;

    return r.responseDb[best];
}

// The biggest difference between the measured response and `expected`, from 20 Hz to 15 kHz, and where it is.
struct ResponseError
{
    double db = 0.0, hz = 0.0;
};

ResponseError worstResponseError (const measure::Results& r, const std::function<double (double)>& expected)
{
    ResponseError worst;

    for (size_t i = 0; i < r.responseHz.size(); ++i)
    {
        const auto error = std::abs (r.responseDb[i] - expected (r.responseHz[i]));

        if (r.responseHz[i] >= 20.0 && r.responseHz[i] <= 15000.0 && error > worst.db)
            worst = { error, r.responseHz[i] };
    }

    return worst;
}

bool sameResults (const measure::Results& a, const measure::Results& b)
{
    if (a.measuredLatency != b.measuredLatency || a.responseDb != b.responseDb || a.curveOut != b.curveOut
        || a.levelSweeps.size() != b.levelSweeps.size())
        return false;

    for (size_t s = 0; s < a.levelSweeps.size(); ++s)
        for (size_t i = 0; i < a.levelSweeps[s].points.size(); ++i)
        {
            const auto& p = a.levelSweeps[s].points[i];
            const auto& q = b.levelSweeps[s].points[i];

            if (p.gainDb != q.gainDb || p.thdPercent != q.thdPercent || p.harmonicsDb != q.harmonicsDb)
                return false;
        }

    return true;
}

const measure::LevelSweep* findSweep (const measure::Results& r, double hz)
{
    for (const auto& sweep : r.levelSweeps)
        if (sweep.hz == hz)
            return &sweep;

    return nullptr;
}
} // namespace

// Closes Inspector's window the way a host must: tell the processor first, then delete it. (Its "active editor" is
// a plain pointer: without this, the next createEditorAndMakeActive gives nothing. JUCE's VST3 host window does it
// for a loaded plugin's window by itself.)
void closeWindow (juce::AudioProcessor& processor, std::unique_ptr<juce::AudioProcessorEditor>& editor)
{
    if (editor != nullptr)
        processor.editorBeingDeleted (editor.get());

    editor.reset();
}

// The first child (at any depth) of this type.
template <typename Type>
Type* findChild (juce::Component& parent)
{
    for (auto* child : parent.getChildren())
    {

        if (auto* found = dynamic_cast<Type*> (child))
            return found;

        if (auto* found = findChild<Type> (*child))
            return found;
    }

    return nullptr;
}

void savePicture (juce::Component& c, const juce::File& file)
{
    // The loaded plugin's own window is a native window: it can not be drawn off screen (it crashed), so it is hidden.
    if (auto* editor = dynamic_cast<InspectorEditor*> (&c))
        if (auto* pluginEditor = editor->getPluginEditor())
            pluginEditor->setVisible (false);

    const auto image = c.createComponentSnapshot (c.getLocalBounds(), false, 1.0f);
    file.deleteFile();
    juce::FileOutputStream stream (file);
    juce::PNGImageFormat().writeImageToStream (image, stream);
    std::cout << "  " << file.getFullPathName() << std::endl;
}

// AnalyzerTest <repo> --pictures <folder>: Inspector's window, drawn off screen, with Test FX (EQ clip EQ) and the
// generator's 220 Hz sine: the Live panel, then the Measure panel with each results tab.
int makePictures (const juce::File& testFxFile, const juce::File& folder)
{
    folder.createDirectory();
    InspectorProcessor inspector;

    if (inspector.loadPlugin (testFxFile).isNotEmpty())
        return 1;

    setMode (*inspector.getPlugin(), "EQ clip EQ");
    inspector.generator.hz = 220.0;
    inspector.generator.levelDb = -12.0;
    inspector.generator.kind = SignalGenerator::Kind::sine;
    play (inspector, block, false);

    {
        inspector.panel = InspectorProcessor::Panel::live;
        std::unique_ptr<juce::AudioProcessorEditor> editor (inspector.createEditorAndMakeActive());

        if (auto* live = findChild<LiveView> (*editor))
            live->update();

        savePicture (*editor, folder.getChildFile ("1 live.png"));
        closeWindow (inspector, editor);
    }

    {
        inspector.liveGraph = InspectorProcessor::LiveGraph::scope;
        std::unique_ptr<juce::AudioProcessorEditor> editor (inspector.createEditorAndMakeActive());

        if (auto* live = findChild<LiveView> (*editor))
            live->update();

        savePicture (*editor, folder.getChildFile ("1 live scope.png"));
        closeWindow (inspector, editor);
        inspector.liveGraph = InspectorProcessor::LiveGraph::harmonics;
        editor.reset (inspector.createEditorAndMakeActive());

        if (auto* live = findChild<LiveView> (*editor))
            live->update();

        savePicture (*editor, folder.getChildFile ("1 live harmonics.png"));
        closeWindow (inspector, editor);
        inspector.liveGraph = InspectorProcessor::LiveGraph::spectrum;
    }

    inspector.releaseResources();
    inspector.measureNow ({}, nullptr);
    inspector.panel = InspectorProcessor::Panel::measure;
    std::unique_ptr<juce::AudioProcessorEditor> editor (inspector.createEditorAndMakeActive());

    if (auto* tabs = findChild<juce::TabbedComponent> (*editor))
    {
        for (int i = 0; i < tabs->getNumTabs(); ++i)
        {
            tabs->setCurrentTabIndex (i);
            savePicture (*editor, folder.getChildFile (juce::String (i + 2) + " measure "
                                                       + tabs->getTabNames()[i].replace ("/", " ") + ".png"));
        }
    }

    closeWindow (inspector, editor);

    // A/B: the EQ clip EQ results held as B, then Test FX's Clip alone measured as A.
    inspector.held = inspector.getResults();
    setMode (*inspector.getPlugin(), "Clip");
    play (inspector, block, false);
    inspector.releaseResources();
    inspector.measureNow ({}, nullptr);
    editor.reset (inspector.createEditorAndMakeActive());

    if (auto* tabs = findChild<juce::TabbedComponent> (*editor))
    {
        for (const auto* name : { "Response", "Gain" })
        {
            tabs->setCurrentTabIndex (tabs->getTabNames().indexOf (name));
            savePicture (*editor, folder.getChildFile (juce::String ("A-B ") + name + ".png"));
        }
    }

    closeWindow (inspector, editor);

    // Both chains filled: chain 1 with two plugins (the second bypassed), chain 2 with one and playing, 1 - 2 chosen.
    inspector.addPlugin (0, testFxFile);
    inspector.addPlugin (1, testFxFile);
    inspector.setPluginBypassed (0, 1, true);
    inspector.setPlaying (1);
    inspector.compare = InspectorProcessor::Compare::difference;
    inspector.panel = InspectorProcessor::Panel::none;
    editor.reset (inspector.createEditorAndMakeActive());
    savePicture (*editor, folder.getChildFile ("chains.png"));
    closeWindow (inspector, editor);
    return 0;
}

// Two chains of up to six plugins (Plugin Doctor's), on Test FX: in series, latency, bypass, the limit, which plays,
// measuring both or 1 - 2, cancel, no changes while measuring, the project, the window's chain rows, a long random
// run of changes, and changes while another thread plays.
void twoChainChecks (const juce::File& testFxFile, const juce::File& repo)
{
    const auto gainOf = [] (juce::AudioProcessor* p, double db) { setParameter (*p, "Gain", (float) ((db + 24.0) / 48.0)); };
    const auto latencyOf = [] (juce::AudioProcessor* p, int samples) { setParameter (*p, "Latency", (float) samples / 4800.0f); };
    const auto gainValue = [] (juce::AudioProcessor* p) { return findParameter (*p, "Gain")->getValue() * 48.0 - 24.0; };
    const auto flatWithin = [] (const std::vector<double>& hz, const std::vector<double>& db, double expected)
    {
        double worst = db.empty() ? 99.0 : 0.0;

        for (size_t i = 0; i < hz.size() && i < db.size(); ++i)
            if (hz[i] >= 20.0 && hz[i] <= 15000.0)
                worst = std::max (worst, std::abs (db[i] - expected));

        return worst;
    };

    std::cout << "Two chains: plugins in series\n";
    {
        InspectorProcessor inspector;
        const auto e1 = inspector.addPlugin (0, testFxFile), e2 = inspector.addPlugin (0, testFxFile);
        gainOf (inspector.getPlugin (0, 0), -6.0);
        gainOf (inspector.getPlugin (0, 1), -3.0);
        play (inspector);  // delivers the parameters
        const auto series = play (inspector);
        check (e1.isEmpty() && e2.isEmpty() && inspector.getChain (0).size() == 2 && inspector.getChain (1).empty()
                   && std::abs (series.gainDb + 9.0) < 0.001,
               "two Test FX in chain 1 (-6 and -3 dB): " + gainText (series.gainDb) + " (expected -9.000 dB)" + e1 + e2);

        // Their latencies add up (100 + 50), and the live view lines up by all of it.
        latencyOf (inspector.getPlugin (0, 0), 100);
        latencyOf (inspector.getPlugin (0, 1), 50);
        play (inspector);
        const auto late = play (inspector);
        std::vector<float> in, out;
        inspector.liveTap.read (in, out, LiveView::samples);
        const auto g = juce::Decibels::decibelsToGain (-9.0f);
        double worst = in.empty() ? 1.0 : 0.0;

        for (size_t i = 0; i < in.size(); ++i)
            worst = std::max (worst, (double) std::abs (out[i] - g * in[i]));

        // (lateGainDb's half second is not a whole number of periods, so a delay moves it by up to about 0.002 dB.)
        check (inspector.getLatencySamples() == 150 && std::abs (late.lateGainDb + 9.0) < 0.005 && worst < 1e-5,
               "latencies 100 + 50: reported " + juce::String (inspector.getLatencySamples()) + " samples, gain "
                   + gainText (late.lateGainDb) + ", the live curve off the line by " + dB (worst)
                   + " (expected 150, -9.000 dB, below -100 dB)");

        // Bypass the second: -6 dB and 100 samples; on again: -9 dB and 150.
        inspector.setPluginBypassed (0, 1, true);
        const auto one = play (inspector);
        const auto oneLatency = inspector.getLatencySamples();
        inspector.setPluginBypassed (0, 1, false);
        const auto both = play (inspector);
        check (std::abs (one.lateGainDb + 6.0) < 0.005 && oneLatency == 100 && std::abs (both.lateGainDb + 9.0) < 0.005
                   && inspector.getLatencySamples() == 150,
               "the second bypassed: " + gainText (one.lateGainDb) + ", " + juce::String (oneLatency) + " samples; on again: "
                   + gainText (both.lateGainDb) + ", " + juce::String (inspector.getLatencySamples())
                   + " samples (expected -6.000, 100, -9.000, 150)");

        // At most six: the seventh is refused, with the reason.
        for (int i = 2; i < PluginChain::maxPlugins; ++i)
            inspector.addPlugin (0, testFxFile);

        const auto seventh = inspector.addPlugin (0, testFxFile);
        check (inspector.getChain (0).size() == 6 && inspector.getChain (0).full() && seventh.contains ("full"),
               "six plugins in chain 1, the seventh refused: \"" + seventh + "\"");

        // Removing the first: the second (-3 dB, 50 samples) moves up, the order stays.
        inspector.removePlugin (0, 0);
        play (inspector);
        const auto after = play (inspector);
        check (inspector.getChain (0).size() == 5 && std::abs (gainValue (inspector.getPlugin (0, 0)) + 3.0) < 0.01
                   && inspector.getLatencySamples() == 50 && std::abs (after.lateGainDb + 3.0) < 0.005,
               "the first removed: the first is now the -3 dB one (" + juce::String (gainValue (inspector.getPlugin (0, 0)), 2)
                   + " dB), " + juce::String (inspector.getLatencySamples()) + " samples, gain " + gainText (after.lateGainDb)
                   + " (expected -3, 50, -3.000 dB)");
    }

    {
        // The chain itself keeps the limit too (not only Inspector's adding): a seventh is refused, and an empty slot
        // (no plugin) as well.
        juce::AudioPluginFormatManager formats;
        formats.addFormat (std::make_unique<juce::VST3PluginFormat>());
        PluginChain chain;
        auto accepted = 0;

        for (int i = 0; i < 7; ++i)
        {
            PluginChain::Slot slot;
            slot.plugin = loadTestFx (formats, testFxFile);
            accepted += chain.insert (chain.size(), std::move (slot), block) ? 1 : 0;
        }

        const auto emptyRefused = ! chain.insert (0, PluginChain::Slot {}, block);
        check (accepted == 6 && chain.size() == 6 && emptyRefused,
               "PluginChain on its own: " + juce::String (accepted) + " of 7 taken, an empty slot refused ("
                   + (emptyRefused ? "yes" : "no") + ") (expected 6, yes)");
    }

    std::cout << "Two chains: which one plays\n";
    {
        InspectorProcessor inspector;
        inspector.addPlugin (0, testFxFile);
        inspector.addPlugin (1, testFxFile);
        gainOf (inspector.getPlugin (0, 0), -6.0);
        gainOf (inspector.getPlugin (1, 0), 6.0);
        play (inspector);
        const auto first = play (inspector);
        inspector.setPlaying (1);
        play (inspector);  // chain 2 gets its parameter with its first block
        const auto second = play (inspector);
        inspector.removePlugin (1, 0);
        const auto empty = play (inspector);
        check (std::abs (first.gainDb + 6.0) < 0.001 && std::abs (second.gainDb - 6.0) < 0.001 && std::abs (empty.gainDb) < 0.001
                   && inspector.getPlaying() == 1,
               "chain 1 (-6 dB) plays " + gainText (first.gainDb) + "; chain 2 (+6 dB) " + gainText (second.gainDb)
                   + "; an empty chain 2 passes it through: " + gainText (empty.gainDb) + " (expected -6, +6, 0)");
    }

    // Plays a little through each chain, so both have their parameters (a VST3 parameter reaches the plugin with its
    // next processed block, and chain 2 is only processed while it plays); chain 1 plays afterwards.
    const auto deliver = [] (InspectorProcessor& inspector)
    {
        inspector.setPlaying (1);
        play (inspector);
        inspector.setPlaying (0);
        play (inspector);
    };

    measure::Settings quick;
    quick.quick = true;

    std::cout << "Two chains: measuring both, and 1 - 2\n";
    {
        InspectorProcessor inspector;
        inspector.addPlugin (0, testFxFile);
        inspector.addPlugin (1, testFxFile);
        gainOf (inspector.getPlugin (0, 0), -6.0);
        gainOf (inspector.getPlugin (1, 0), 6.0);
        deliver (inspector);
        const auto a = inspector.measureNow (quick, nullptr);
        const auto b = inspector.held;
        const auto aOff = flatWithin (a.responseHz, a.responseDb, -6.0);
        const auto bOff = b != nullptr ? flatWithin (b->responseHz, b->responseDb, 6.0) : 99.0;
        check (aOff < 0.01 && bOff < 0.01 && a.pluginName == "Chain 1: Inspector Test FX" && b != nullptr
                   && b->pluginName == "Chain 2: Inspector Test FX",
               "1|2: chain 1 off -6 dB by " + juce::String (aOff, 4) + " dB, chain 2 (now B) off +6 dB by " + juce::String (bOff, 4)
                   + " dB; names \"" + a.pluginName + "\", \"" + (b != nullptr ? b->pluginName : juce::String ("none")) + "\"");

        // 1 - 2 with the same gain in both: they cancel exactly.
        inspector.compare = InspectorProcessor::Compare::difference;
        gainOf (inspector.getPlugin (1, 0), -6.0);
        deliver (inspector);
        const auto null = inspector.measureNow (quick, nullptr);
        const auto loudest = null.responseDb.empty() ? 0.0 : *std::max_element (null.responseDb.begin(), null.responseDb.end());
        check (loudest < -150.0 && null.pluginName.startsWith ("1 - 2"),
               "1 - 2 of the same chain: the loudest point of the response " + juce::String (loudest, 1)
                   + " dB (expected below -150: they cancel); \"" + null.pluginName + "\"");

        // 0 dB against -6 dB, chain 1 100 samples late: 1 - 0.50119 = 0.49881 (-6.041 dB), flat, lined up by the 100.
        gainOf (inspector.getPlugin (0, 0), 0.0);
        latencyOf (inspector.getPlugin (0, 0), 100);
        deliver (inspector);
        const auto difference = inspector.measureNow (quick, nullptr);
        const auto expected = 20.0 * std::log10 (1.0 - std::pow (10.0, -6.0 / 20.0));
        const auto off = flatWithin (difference.responseHz, difference.responseDb, expected);
        auto phase = 0.0;

        for (size_t i = 0; i < difference.responseHz.size() && i < difference.phaseDeg.size(); ++i)
            if (difference.responseHz[i] >= 20.0 && difference.responseHz[i] <= 15000.0)
                phase = std::max (phase, std::abs (difference.phaseDeg[i]));

        check (off < 0.01 && phase < 0.5 && difference.measuredLatency == 100 && difference.reportedLatency == 100,
               "1 - 2 (0 dB, 100 samples late) - (-6 dB): off " + juce::String (expected, 3) + " dB by " + juce::String (off, 4)
                   + " dB, phase within " + juce::String (phase, 3) + " degrees, latency " + juce::String (difference.measuredLatency)
                   + " measured, " + juce::String (difference.reportedLatency) + " reported (expected below 0.01, below 0.5, 100, 100)");

        // The other way round: chain 2 the late one (70 samples), chain 1 on time. Each chain's own delay lines it up.
        latencyOf (inspector.getPlugin (0, 0), 0);
        latencyOf (inspector.getPlugin (1, 0), 70);
        deliver (inspector);
        const auto other = inspector.measureNow (quick, nullptr);
        const auto otherOff = flatWithin (other.responseHz, other.responseDb, expected);
        check (otherOff < 0.01 && other.reportedLatency == 70,
               "1 - 2 with chain 2 the late one (70 samples): off " + juce::String (expected, 3) + " dB by " + juce::String (otherOff, 4)
                   + " dB, latency " + juce::String (other.reportedLatency) + " (expected below 0.01, 70)");
        latencyOf (inspector.getPlugin (1, 0), 0);
        latencyOf (inspector.getPlugin (0, 0), 100);
        deliver (inspector);

        // Live audio still goes through chain 1 alone afterwards.
        inspector.compare = InspectorProcessor::Compare::both;
        const auto live = play (inspector);
        check (std::abs (live.lateGainDb) < 0.005 && inspector.getLatencySamples() == 100,
               "afterwards live audio goes through chain 1: " + gainText (live.lateGainDb) + ", " + juce::String (inspector.getLatencySamples())
                   + " samples (expected 0.000 dB, 100)");
    }

    std::cout << "Two chains: cancelled while measuring chain 2, and no changes while measuring\n";
    {
        InspectorProcessor inspector;
        inspector.addPlugin (0, testFxFile);
        inspector.addPlugin (1, testFxFile);
        deliver (inspector);
        inspector.held = nullptr;
        const auto a = inspector.measureNow (quick, [] (double p) { return p < 0.75; });
        const auto afterCancel = play (inspector);
        check (! a.cancelled && inspector.held == nullptr && ! inspector.isMeasuring() && std::abs (afterCancel.gainDb) < 0.001,
               juce::String ("cancelled in chain 2's half: chain 1's results kept (") + (a.cancelled ? "no" : "yes")
                   + "), B left as it was (" + (inspector.held == nullptr ? "yes" : "no") + "), live audio back ("
                   + gainText (afterCancel.gainDb) + ")");

        juce::String added;
        auto changed = false;
        inspector.measureNow (quick, [&] (double)
        {
            if (added.isEmpty())
            {
                added = inspector.addPlugin (0, testFxFile);
                inspector.removePlugin (1, 0);
                inspector.setPluginBypassed (0, 0, true);
                changed = inspector.getChain (0).size() != 1 || inspector.getChain (1).size() != 1 || inspector.getChain (0).slot (0).bypassed;
            }

            return true;
        });

        check (added.contains ("Wait") && ! changed && inspector.getChain (0).size() == 1 && inspector.getChain (1).size() == 1,
               "while measuring, adding is refused (\"" + added + "\"), removing and bypassing do nothing");
    }

    std::cout << "Two chains: measuring the Measure button's way (a background thread, results handed back on a timer)\n";
    {
        InspectorProcessor inspector;
        inspector.addPlugin (0, testFxFile);
        inspector.addPlugin (1, testFxFile);
        gainOf (inspector.getPlugin (0, 0), -6.0);
        gainOf (inspector.getPlugin (1, 0), 6.0);
        deliver (inspector);
        inspector.held = nullptr;

        const auto waitUntilDone = [&inspector]
        {
            for (int i = 0; i < 600 && inspector.isMeasuring(); ++i)
                juce::MessageManager::getInstance()->runDispatchLoopUntil (50);
        };

        const auto started = inspector.startMeasuring (quick);
        waitUntilDone();
        const auto a = inspector.getResults();
        const auto b = inspector.held;
        const auto afterwards = play (inspector);
        const auto ok = started.isEmpty() && ! inspector.isMeasuring() && a != nullptr && b != nullptr
                        && flatWithin (a->responseHz, a->responseDb, -6.0) < 0.01 && flatWithin (b->responseHz, b->responseDb, 6.0) < 0.01
                        && std::abs (afterwards.gainDb + 6.0) < 0.001;

        // Cancelled at once: it stops, and B is not replaced by a cancelled chain 2.
        const auto heldBefore = inspector.held;
        inspector.startMeasuring (quick);
        inspector.cancelMeasuring();
        waitUntilDone();
        const auto cancelledOk = ! inspector.isMeasuring() && inspector.getResults() != nullptr && inspector.getResults()->cancelled
                                 && inspector.held == heldBefore;

        // A report of chain results ("Chain 1: ..." has a colon, which a folder name can not have).
        const auto folder = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("inspector-check-chains");
        folder.deleteRecursively();
        const auto saved = a != nullptr ? report::save (*a, folder) : juce::String ("no results");  // into Temp, not Documents
        const auto namedFolder = a != nullptr ? report::newFolder (*a) : juce::File();
        const auto legal = namedFolder.getFileName().startsWith ("Chain 1") && ! namedFolder.getFileName().containsChar (':');
        folder.deleteRecursively();

        check (ok && cancelledOk && saved.isEmpty() && legal,
               juce::String ("measured on the thread: both chains, chain 2 as B, live audio back (") + (ok ? "yes" : "NO")
                   + "); cancelled at once, B kept (" + (cancelledOk ? "yes" : "NO") + "); a report of it saved (" + (saved.isEmpty() ? "yes" : saved)
                   + "), its folder named \"" + namedFolder.getFileName() + "\"");
    }

    std::cout << "Two chains: the project keeps both\n";
    {
        InspectorProcessor first;
        first.addPlugin (0, testFxFile);
        first.addPlugin (0, testFxFile);
        first.addPlugin (1, testFxFile);
        gainOf (first.getPlugin (0, 0), -6.0);
        gainOf (first.getPlugin (0, 1), -3.0);
        gainOf (first.getPlugin (1, 0), 6.0);
        deliver (first);
        first.setPluginBypassed (0, 1, true);
        first.setPlaying (1);
        first.compare = InspectorProcessor::Compare::difference;
        juce::MemoryBlock state;
        first.getStateInformation (state);

        InspectorProcessor second;
        second.setStateInformation (state.getData(), (int) state.getSize());
        const auto same = second.getChain (0).size() == 2 && second.getChain (1).size() == 1
                          && ! second.getChain (0).slot (0).bypassed && second.getChain (0).slot (1).bypassed
                          && ! second.getChain (1).slot (0).bypassed && second.getPlaying() == 1
                          && second.compare == InspectorProcessor::Compare::difference && second.getLoadError().isEmpty()
                          && std::abs (gainValue (second.getPlugin (0, 0)) + 6.0) < 0.01
                          && std::abs (gainValue (second.getPlugin (0, 1)) + 3.0) < 0.01
                          && std::abs (gainValue (second.getPlugin (1, 0)) - 6.0) < 0.01;
        const auto playsTwo = play (second);
        check (same && std::abs (playsTwo.gainDb - 6.0) < 0.001,
               juce::String ("saved and opened again: both chains, the bypass, the gains, chain 2 playing, 1 - 2 (")
                   + (same ? "yes" : "no") + "); it plays chain 2: " + gainText (playsTwo.gainDb) + " (expected +6.000 dB)");

        // An old project (one plugin, right under <Inspector>) opens into chain 1.
        juce::XmlElement old ("Inspector");
        auto* pluginXml = old.createNewChildElement ("Plugin");
        pluginXml->addChildElement (first.getChain (0).slot (0).description.createXml().release());
        juce::MemoryBlock pluginState, oldState;
        first.getPlugin (0, 0)->getStateInformation (pluginState);
        pluginXml->createNewChildElement ("State")->addTextElement (pluginState.toBase64Encoding());
        juce::AudioProcessor::copyXmlToBinary (old, oldState);
        InspectorProcessor fromOld;
        fromOld.setStateInformation (oldState.getData(), (int) oldState.getSize());
        const auto oldGain = fromOld.getPlugin() != nullptr ? gainValue (fromOld.getPlugin()) : 99.0;  // (no plugin: a FAIL, not a crash)
        check (fromOld.getChain (0).size() == 1 && fromOld.getChain (1).empty() && std::abs (oldGain + 6.0) < 0.01,
               "an old project (one plugin) opens into chain 1, its gain kept: " + juce::String (oldGain, 2) + " dB");

        // A plugin that is gone is left out, the others load, and the window says why.
        juce::PluginDescription gone;
        gone.name = "Gone";
        gone.pluginFormatName = "VST3";
        gone.fileOrIdentifier = repo.getChildFile ("build/nowhere/Gone.vst3").getFullPathName();
        juce::XmlElement mixed ("Inspector");
        auto* chainXml = mixed.createNewChildElement ("Chain");
        chainXml->setAttribute ("index", 0);
        chainXml->createNewChildElement ("Plugin")->addChildElement (first.getChain (0).slot (0).description.createXml().release());
        chainXml->createNewChildElement ("Plugin")->addChildElement (gone.createXml().release());
        juce::MemoryBlock mixedState;
        juce::AudioProcessor::copyXmlToBinary (mixed, mixedState);
        InspectorProcessor fromMixed;
        fromMixed.setStateInformation (mixedState.getData(), (int) mixedState.getSize());
        check (fromMixed.getChain (0).size() == 1 && fromMixed.getLoadError().contains ("Gone"),
               "a project with one plugin gone: the other loads (" + juce::String (fromMixed.getChain (0).size())
                   + "), and it says why: \"" + fromMixed.getLoadError() + "\"");
    }

    std::cout << "Two chains: the window's chain rows\n";
    {
        InspectorProcessor inspector;
        inspector.addPlugin (0, testFxFile);
        inspector.addPlugin (0, testFxFile);
        inspector.addPlugin (1, testFxFile);
        inspector.panel = InspectorProcessor::Panel::none;
        std::unique_ptr<juce::AudioProcessorEditor> editor (inspector.createEditorAndMakeActive());
        auto* window = dynamic_cast<InspectorEditor*> (editor.get());
        auto& strip = window->getChainStrip();
        const auto settle = [] { juce::MessageManager::getInstance()->runDispatchLoopUntil (50); };

        const auto buttonsRight = strip.nameButton (0, 0) != nullptr && strip.nameButton (0, 1) != nullptr && strip.nameButton (0, 2) == nullptr
                                  && strip.nameButton (1, 0) != nullptr && strip.addButton (0)->isVisible() && strip.addButton (1)->isVisible()
                                  && strip.compareButton (false)->isVisible() && strip.playButton (0)->getToggleState()
                                  && strip.nameButton (0, 0)->getToggleState();

        strip.nameButton (1, 0)->onClick();
        settle();
        const auto shown = inspector.shownChain == 1 && inspector.shownIndex == 0 && window->getPluginEditor() != nullptr
                           && window->getPluginEditor()->getAudioProcessor() == inspector.getPlugin (1, 0)
                           && strip.nameButton (1, 0)->getToggleState();

        strip.bypassButton (0, 1)->onClick();
        settle();
        const auto bypassedNow = inspector.getChain (0).slot (1).bypassed && strip.bypassButton (0, 1)->getToggleState();

        strip.removeButton (0, 0)->onClick();
        settle();
        const auto removed = inspector.getChain (0).size() == 1 && strip.nameButton (0, 1) == nullptr && inspector.getChain (0).slot (0).bypassed;

        strip.playButton (1)->onClick();
        strip.compareButton (true)->onClick();
        const auto played = inspector.getPlaying() == 1 && strip.playButton (1)->getToggleState() && ! strip.playButton (0)->getToggleState()
                            && inspector.compare == InspectorProcessor::Compare::difference && strip.compareButton (true)->getToggleState();

        strip.removeButton (1, 0)->onClick();
        settle();
        const auto noCompare = inspector.getChain (1).empty() && ! strip.compareButton (false)->isVisible()
                               && window->getPluginEditor() != nullptr && window->getPluginEditor()->getAudioProcessor() == inspector.getPlugin (0, 0);

        for (int i = 1; i < PluginChain::maxPlugins; ++i)
            inspector.addPlugin (0, testFxFile);

        const auto fullHidesAdd = ! strip.addButton (0)->isVisible() && strip.nameButton (0, 5) != nullptr;
        closeWindow (inspector, editor);

        check (buttonsRight && shown && bypassedNow && removed && played && noCompare && fullHidesAdd,
               juce::String ("chain rows: the buttons (") + (buttonsRight ? "yes" : "NO") + "), a name shows that plugin's window ("
                   + (shown ? "yes" : "NO") + "), M bypasses (" + (bypassedNow ? "yes" : "NO") + "), X removes (" + (removed ? "yes" : "NO")
                   + "), play and 1 - 2 (" + (played ? "yes" : "NO") + "), no compare without chain 2, the window falls back to chain 1 ("
                   + (noCompare ? "yes" : "NO") + "), a full chain hides + Add (" + (fullHidesAdd ? "yes" : "NO") + ")");
    }

    std::cout << "Two chains: a long random run\n";
    {
        InspectorProcessor inspector;
        inspector.setPlayConfigDetails (2, 2, rate, block);
        inspector.prepareToPlay (rate, block);
        inspector.panel = InspectorProcessor::Panel::none;
        std::unique_ptr<juce::AudioProcessorEditor> editor (inspector.createEditorAndMakeActive());
        auto* window = dynamic_cast<InspectorEditor*> (editor.get());
        juce::Random random (42);
        juce::AudioBuffer<float> buffer (2, block);
        juce::MidiBuffer midi;
        juce::String broken;
        int adds = 0, removes = 0, bypasses = 0, switches = 0, measures = 0, blocks = 0;

        for (int step = 0; step < 400 && broken.isEmpty(); ++step)
        {
            const auto chain = random.nextInt (2);
            const auto what = random.nextInt (100);

            if (what < 25)
            {
                if (inspector.addPlugin (chain, testFxFile).isEmpty())
                {
                    ++adds;
                    latencyOf (inspector.getPlugin (chain, inspector.getChain (chain).size() - 1), random.nextInt (5) * 10);
                }
            }
            else if (what < 45)
            {
                inspector.removePlugin (chain, random.nextInt (7) - 1);  // sometimes no such plugin
                ++removes;
            }
            else if (what < 60)
            {
                inspector.setPluginBypassed (chain, random.nextInt (7) - 1, random.nextBool());
                ++bypasses;
            }
            else if (what < 70)
            {
                inspector.setPlaying (chain);
                ++switches;
            }
            else if (what < 74)
            {
                inspector.compare = random.nextBool() ? InspectorProcessor::Compare::both : InspectorProcessor::Compare::difference;
            }
            else if (what < 77)
            {
                inspector.measureNow (quick, nullptr);
                ++measures;
            }
            else
            {
                for (int b = 0; b < 4; ++b)
                {
                    for (int i = 0; i < block; ++i)
                    {
                        const auto x = 0.25f * std::sin (0.07f * (float) (blocks * block + i));
                        buffer.setSample (0, i, x);
                        buffer.setSample (1, i, x);
                    }

                    inspector.processBlock (buffer, midi);
                    ++blocks;
                }
            }

            // The rules: at most six, the reported latency is the playing chain's (bypassed ones left out), the chain
            // rows hold one name button per plugin, and the shown window belongs to a plugin that is there.
            auto latency = 0;
            const auto& playingChain = inspector.getChain (inspector.getPlaying());

            for (int i = 0; i < playingChain.size(); ++i)
                if (! playingChain.slot (i).bypassed)
                    latency += playingChain.slot (i).plugin->getLatencySamples();

            for (int c = 0; c < 2; ++c)
            {
                if (inspector.getChain (c).size() > PluginChain::maxPlugins)
                    broken = "chain " + juce::String (c + 1) + " has " + juce::String (inspector.getChain (c).size()) + " plugins";

                if (window->getChainStrip().nameButton (c, inspector.getChain (c).size() - 1) == nullptr && ! inspector.getChain (c).empty())
                    broken = "chain " + juce::String (c + 1) + "'s row lacks a button";

                if (window->getChainStrip().nameButton (c, inspector.getChain (c).size()) != nullptr)
                    broken = "chain " + juce::String (c + 1) + "'s row has a button too many";
            }

            if (inspector.getLatencySamples() != latency)
                broken = "reported latency " + juce::String (inspector.getLatencySamples()) + ", the playing chain's " + juce::String (latency);

            const auto* shownEditor = window->getPluginEditor();

            if (shownEditor != nullptr && shownEditor->getAudioProcessor() != inspector.getPlugin (inspector.shownChain, inspector.shownIndex))
                broken = "the window shows a plugin that is not the chosen one";

            if (broken.isNotEmpty())
                broken = "step " + juce::String (step) + ": " + broken;
        }

        closeWindow (inspector, editor);
        check (broken.isEmpty() && adds > 20 && removes > 20 && measures > 3,
               "400 random steps (" + juce::String (adds) + " added, " + juce::String (removes) + " removes, " + juce::String (bypasses)
                   + " bypasses, " + juce::String (switches) + " switches, " + juce::String (measures) + " measurings, "
                   + juce::String (blocks) + " blocks): " + (broken.isEmpty() ? juce::String ("every rule held") : broken));
    }

    std::cout << "Two chains: changes while another thread plays\n";
    {
        InspectorProcessor inspector;
        inspector.setPlayConfigDetails (2, 2, rate, block);
        inspector.prepareToPlay (rate, block);
        std::atomic<bool> stop { false };
        std::atomic<int> played { 0 };
        std::atomic<bool> loud { false };

        std::thread audio ([&]
        {
            juce::AudioBuffer<float> buffer (2, block);
            juce::MidiBuffer midi;

            while (! stop)
            {
                for (int ch = 0; ch < 2; ++ch)
                    for (int i = 0; i < block; ++i)
                        buffer.setSample (ch, i, 0.25f * std::sin (0.07f * (float) i));

                inspector.processBlock (buffer, midi);

                if (buffer.getMagnitude (0, block) > 4.0f)  // Test FX at 0 dB never makes it louder
                    loud = true;

                ++played;
            }
        });

        juce::Random random (7);

        for (int step = 0; step < 80; ++step)
        {
            const auto chain = random.nextInt (2);

            switch (random.nextInt (4))
            {
                case 0:  inspector.addPlugin (chain, testFxFile); break;
                case 1:  inspector.removePlugin (chain, random.nextInt (std::max (1, inspector.getChain (chain).size()))); break;
                case 2:  inspector.setPluginBypassed (chain, 0, random.nextBool()); break;
                default: inspector.setPlaying (chain); break;
            }
        }

        stop = true;
        audio.join();
        check (played > 50 && ! loud && inspector.getChain (0).size() <= 6 && inspector.getChain (1).size() <= 6,
               "80 changes while another thread played " + juce::String (played.load()) + " blocks: no crash, nothing wrong in the audio");
    }
}

// Inspector's window: any size, opened fitted to the screen (a plugin does not make it grow; the page scrolls instead),
// the Size box's page sizes (Large is bigger than the screen and scrolls), both kept (also in the project), the open
// panel taking the room there is, and the loaded plugin's native window cut where it scrolls out of the view.
void windowSizeChecks (const juce::File& testFxFile)
{
    std::cout << "Inspector: window and page sizes, scrolling\n";
    InspectorProcessor inspector;
    const auto* display = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay();

    // Expected: the size made smaller to fit the main screen, less 20 x 70 for the window's edges and title bar.
    const auto fit = [display] (int w, int h)
    {
        const auto area = display != nullptr ? display->userBounds.toNearestInt() : juce::Rectangle<int> (100000, 100000);
        return juce::Rectangle<int> (std::min (w, area.getWidth() - 20), std::min (h, area.getHeight() - 70));
    };
    const auto sizeText = [] (juce::Component& c) { return juce::String (c.getWidth()) + " x " + juce::String (c.getHeight()); };
    const auto boxText = [] (InspectorEditor* w) { return w != nullptr ? w->getSizeBox().getText() : juce::String ("no window"); };
    const auto yesNo = [] (bool b) { return juce::String (b ? "yes" : "no"); };

    inspector.panel = InspectorProcessor::Panel::none;
    std::unique_ptr<juce::AudioProcessorEditor> editor (inspector.createEditorAndMakeActive());
    auto* window = dynamic_cast<InspectorEditor*> (editor.get());

    if (window == nullptr)
    {
        check (false, "Inspector's window opens");
        return;
    }

    auto* view = &window->getView();
    auto* page = view->getViewedComponent();
    check (editor->getLocalBounds() == fit (1400, 900) && boxText (window) == "Small" && page->getWidth() == view->getWidth()
               && page->getHeight() == view->getHeight() && ! view->getVerticalScrollBar().isVisible() && ! view->getHorizontalScrollBar().isVisible(),
           "a new window: " + sizeText (*editor) + ", page \"" + boxText (window) + "\" " + sizeText (*page) + " in a view of "
               + sizeText (*view) + " (expected " + fit (1400, 900).toString() + ", \"Small\" filling the view, no scroll bars)");

    // The Size box sets the page, not the window. Large is bigger than the screen: it scrolls both ways.
    window->getSizeBox().setSelectedItemIndex (1, juce::sendNotificationSync);
    const auto medium = page->getBounds().withZeroOrigin();
    window->getSizeBox().setSelectedItemIndex (2, juce::sendNotificationSync);
    const auto scrolls = view->getVerticalScrollBar().isVisible() && view->getHorizontalScrollBar().isVisible();
    check (medium == juce::Rectangle<int> (1600, 1000) && page->getWidth() == 2400 && page->getHeight() == 1500 && scrolls
               && editor->getLocalBounds() == fit (1400, 900) && boxText (window) == "Large",
           "Size box: page Medium " + medium.toString() + ", Large " + sizeText (*page) + " (scrolls both ways: " + yesNo (scrolls)
               + "), the window stays " + sizeText (*editor) + " (expected 0 0 1600 1000, 2400 x 1500, yes, "
               + fit (1400, 900).toString() + ")");

    // Dragged to another size: the window and the page size stay (the next window, and the project).
    editor->setSize (1100, 700);
    closeWindow (inspector, editor);
    editor.reset (inspector.createEditorAndMakeActive());
    window = dynamic_cast<InspectorEditor*> (editor.get());
    juce::MemoryBlock state;
    inspector.getStateInformation (state);
    InspectorProcessor reopened;
    reopened.setStateInformation (state.getData(), (int) state.getSize());
    check (editor->getWidth() == 1100 && editor->getHeight() == 700 && boxText (window) == "Large" && reopened.windowWidth == 1100
               && reopened.windowHeight == 700 && reopened.pageSize == 2,
           "dragged to 1100 x 700: the next window " + sizeText (*editor) + " \"" + boxText (window) + "\"; the project keeps "
               + juce::String (reopened.windowWidth) + " x " + juce::String (reopened.windowHeight) + ", page "
               + juce::String (reopened.pageSize) + " (expected 1100 x 700 \"Large\", 1100 x 700, 2)");
    closeWindow (inspector, editor);

    // A window bigger than the screen (a big plugin made it so before) opens fitted to the screen.
    inspector.windowWidth = 6000;
    inspector.windowHeight = 5000;
    editor.reset (inspector.createEditorAndMakeActive());
    check (editor->getLocalBounds() == fit (6000, 5000),
           "kept at 6000 x 5000: it opens at " + sizeText (*editor) + " (expected " + fit (6000, 5000).toString() + ")");
    closeWindow (inspector, editor);

    // The smallest window: loading a plugin and opening Measure do not make it grow; the page scrolls instead.
    inspector.pageSize = 0;
    inspector.windowWidth = InspectorEditor::minimumWindowWidth;
    inspector.windowHeight = InspectorEditor::minimumWindowHeight;
    editor.reset (inspector.createEditorAndMakeActive());
    inspector.loadPlugin (testFxFile);
    inspector.panel = InspectorProcessor::Panel::measure;
    closeWindow (inspector, editor);
    editor.reset (inspector.createEditorAndMakeActive());
    window = dynamic_cast<InspectorEditor*> (editor.get());
    auto* plugin = window != nullptr ? window->getPluginEditor() : nullptr;
    auto* panel = findChild<MeasurePanel> (*editor);

    if (plugin == nullptr || panel == nullptr)
    {
        check (false, "the smallest window: Test FX's window and the Measure panel are there");
        closeWindow (inspector, editor);
        return;
    }

    view = &window->getView();
    page = view->getViewedComponent();
    const auto pageHigh = std::max (750, 2 * ChainStrip::rowHeight + plugin->getHeight() + 420);
    view->setViewPosition (0, page->getHeight());
    const auto bottomShown = view->getViewArea().contains (panel->getBounds().getBottomLeft() - juce::Point<int> (0, 1));
    check (editor->getWidth() == 600 && editor->getHeight() == 300 && page->getWidth() == 1200 && page->getHeight() == pageHigh
               && view->getVerticalScrollBar().isVisible() && view->getHorizontalScrollBar().isVisible() && bottomShown,
           "the smallest window with a plugin and Measure: " + sizeText (*editor) + ", the page " + sizeText (*page)
               + " scrolls (across " + yesNo (view->getHorizontalScrollBar().isVisible()) + ", down "
               + yesNo (view->getVerticalScrollBar().isVisible()) + "), scrolled down the panel's bottom shows (" + yesNo (bottomShown)
               + ") (expected 600 x 300, 1200 x " + juce::String (pageHigh) + ", yes, yes, yes)");

    // The plugin's native window, cut where it scrolls out. A hosted plugin only makes its native window when shown, so
    // Inspector's window is shown for a moment, far off the screens.
    editor->setTopLeftPosition (-10000, -10000);
    editor->addToDesktop (0);
    editor->setVisible (true);
    const auto scale = editor->getPeer() != nullptr ? (float) editor->getPeer()->getPlatformScaleFactor() : 1.0f;
    view->setViewPosition (100, 100);
    const auto cut = nativeShownArea (*plugin);
    const auto cutExpected = ((view->getViewArea().getIntersection (plugin->getBounds()) - plugin->getPosition()).toFloat() * scale)
                                 .getSmallestIntegerContainer();
    editor->setSize (1400, 900);
    view->setViewPosition (0, 0);
    const auto whole = nativeShownArea (*plugin);
    const auto wholeExpected = (plugin->getLocalBounds().toFloat() * scale).getSmallestIntegerContainer();
    check (! cut.isEmpty() && cut == cutExpected && cut != wholeExpected && whole == wholeExpected,
           "the plugin's own window scrolled 100 right and 100 down in the smallest window: shows " + cut.toString()
               + "; at 1400 x 900, not scrolled: " + whole.toString() + " (expected " + cutExpected.toString() + ", "
               + wholeExpected.toString() + ": all)");
    editor->removeFromDesktop();

    // More room: the open panel takes all of it (bigger graphs), in a bigger window and on a bigger page.
    const auto room = view->getViewHeight() - 2 * ChainStrip::rowHeight - plugin->getHeight();
    const auto inWindow = panel->getBounds().withZeroOrigin();
    window->chooseSize (2);
    const auto onLarge = 1500 - 2 * ChainStrip::rowHeight - plugin->getHeight();
    check (inWindow == juce::Rectangle<int> (1400, std::max (420, room)) && panel->getWidth() == 2400
               && panel->getHeight() == onLarge,
           "the Measure panel: " + inWindow.toString() + " at 1400 x 900 on a Small page, " + sizeText (*panel)
               + " on a Large page (expected 0 0 1400 " + juce::String (std::max (420, room)) + ", 2400 x " + juce::String (onLarge) + ")");
    closeWindow (inspector, editor);

    // The mouse wheel inside a graph scrolls the page; over the graph's y axis it moves the graph, not the page.
    {
        juce::Viewport scroller;
        Plot plot;
        plot.setSize (800, 1600);
        scroller.setViewedComponent (&plot, false);
        scroller.setSize (400, 300);
        const auto turn = [&plot] (juce::Point<float> at)
        {
            const auto now = juce::Time::getCurrentTime();
            const juce::MouseEvent e (juce::Desktop::getInstance().getMainMouseSource(), at, {}, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                                      &plot, &plot, now, at, now, 0, false);
            plot.mouseWheelMove (e, { 0.0f, -0.5f, false, false, false });
        };
        turn (plot.plotArea().getCentre());
        const auto inside = scroller.getViewPositionY();
        scroller.setViewPosition (0, 0);
        turn ({ plot.plotArea().getX() - 10.0f, plot.plotArea().getCentreY() });
        const auto onAxis = scroller.getViewPositionY();
        check (inside > 0 && onAxis == 0,
               "the mouse wheel down inside a graph scrolls the page " + juce::String (inside) + " px; over its axis "
                   + juce::String (onAxis) + " px (expected more than 0, 0)");
    }
}

// Tooltips: the window has a TooltipWindow (without one JUCE shows none), and every button, box and slider of
// Inspector's own (top bar, chain rows, Live and Measure panels, the results tabs) has a tooltip. The loaded plugin's
// window, scroll bars and the choice boxes inside the results tabs are left out.
void tooltipChecks (const juce::File& testFxFile)
{
    std::cout << "Inspector: tooltips\n";
    InspectorProcessor inspector;
    inspector.loadPlugin (testFxFile);
    inspector.addPlugin (1, testFxFile);  // chain 2 filled: the 1|2 and 1 - 2 buttons show
    std::unique_ptr<juce::AudioProcessorEditor> editor (inspector.createEditorAndMakeActive());
    auto* window = dynamic_cast<InspectorEditor*> (editor.get());
    juce::StringArray missing;
    int controls = 0;

    std::function<void (juce::Component&)> walk = [&] (juce::Component& c)
    {
        for (auto* child : c.getChildren())
        {
            if (child == (window != nullptr ? window->getPluginEditor() : nullptr) || dynamic_cast<juce::ScrollBar*> (child) != nullptr)
                continue;

            if (auto* tabs = dynamic_cast<juce::TabbedComponent*> (child))
            {
                for (int i = 0; i < tabs->getNumTabs(); ++i, ++controls)
                    if (tabs->getTabbedButtonBar().getTabButton (i)->getTooltip().isEmpty())
                        missing.add ("tab " + tabs->getTabNames()[i]);

                continue;  // the choice boxes inside the tabs explain themselves
            }

            auto* tip = dynamic_cast<juce::SettableTooltipClient*> (child);

            if (tip != nullptr && (dynamic_cast<juce::Button*> (child) != nullptr || dynamic_cast<juce::ComboBox*> (child) != nullptr
                                   || dynamic_cast<juce::Slider*> (child) != nullptr))
            {
                ++controls;

                if (tip->getTooltip().isEmpty())
                    missing.add (child->getName().isNotEmpty() ? child->getName()
                                 : dynamic_cast<juce::Button*> (child) != nullptr ? dynamic_cast<juce::Button*> (child)->getButtonText()
                                                                                  : juce::String (typeid (*child).name()));
            }

            walk (*child);
        }
    };

    if (editor != nullptr)
        walk (*editor);

    const auto hasWindow = editor != nullptr && findChild<juce::TooltipWindow> (*editor) != nullptr;
    check (hasWindow && controls >= 40 && missing.isEmpty(),
           "tooltips: a tooltip window (" + juce::String (hasWindow ? "yes" : "no") + "), " + juce::String (controls)
               + " controls, without a tooltip: " + (missing.isEmpty() ? juce::String ("none") : missing.joinIntoString (", "))
               + " (expected yes, at least 40, none)");
    closeWindow (inspector, editor);
}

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

    if (argc >= 4 && juce::String (argv[2]) == "--pictures")
        return makePictures (testFxFile, juce::File::getCurrentWorkingDirectory().getChildFile (argv[3]));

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

        // Not itself: not in the Load plugin menu, and not through Browse either (the plugin it holds stays).
        const auto self = repo.getChildFile ("build/Inspector_artefacts/Release/VST3/Inspector.vst3");
        const auto selfError = inspector.loadPlugin (self);
        check (self.exists() && selfError.contains ("can not load itself") && inspector.getPlugin() == testFx,
               "Inspector.vst3 (Browse): \"" + selfError + "\", Test FX stays loaded");
        const auto listed = InspectorProcessor::withoutInspector (
            { "C:\\VST3\\Inspector.vst3", "C:\\VST3\\Inspector Test FX.vst3", "C:\\VST3\\Other\\Amp.vst3" });
        check (listed.joinIntoString ("|") == "C:\\VST3\\Inspector Test FX.vst3|C:\\VST3\\Other\\Amp.vst3",
               "the Load plugin menu leaves out Inspector.vst3: " + listed.joinIntoString (", "));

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

            // Bypass: the audio goes around the plugin (0 dB), and back through it when it is off.
            inspector.bypassed = true;
            const auto around = play (inspector);
            inspector.bypassed = false;
            const auto through = play (inspector);
            check (std::abs (around.gainDb) < 0.001 && std::abs (through.gainDb + 6.0) < 0.001,
                   "Bypass: gain " + gainText (around.gainDb) + " bypassed, " + gainText (through.gainDb)
                       + " again without it (expected 0.000 and -6.000 dB)");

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

            closeWindow (inspector, editor);
        }
    }

    {
        // Some DAWs call prepareToPlay again with a new block size without releaseResources in between.
        std::cout << "Inspector: the DAW changes the block size while playing\n";
        InspectorProcessor inspector;
        inspector.loadPlugin (testFxFile);

        if (auto* testFx = inspector.getPlugin())
        {
            setParameter (*testFx, "Gain", 0.375f);  // -6 dB
            play (inspector, 256, false);
            const auto bigger = play (inspector, 1024);
            check (std::abs (bigger.gainDb + 6.0) < 0.001,
                   "blocks of 256, then 1024 without releaseResources: gain " + gainText (bigger.gainDb)
                       + " (expected -6.000 dB)");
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

            // Bypassed, the plugin's 100 samples are not in the way: the live view pairs input and output with no
            // latency, and they are the same.
            {
                inspector.bypassed = true;
                play (inspector);
                std::vector<float> bin, bout;
                inspector.liveTap.read (bin, bout, LiveView::samples);
                double worst = 0.0;

                for (size_t i = 0; i < bin.size(); ++i)
                    worst = std::max (worst, (double) std::abs (bout[i] - bin[i]));

                check (inspector.liveTap.getLatency() == 0 && ! bin.empty() && worst == 0.0,
                       "bypassed: the live tap's latency " + juce::String (inspector.liveTap.getLatency())
                           + ", output minus input at most " + dB (worst) + " (expected 0 and -inf)");
                inspector.bypassed = false;
                play (inspector);
            }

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

                // The plugin hides its latency: the live view then pairs each output sample with the wrong input
                // sample (a loop instead of the line). The Delay slider (+100 samples) lines them up again.
                if (auto* report = findParameter (*testFx, "Report latency"))
                {
                    report->setValue (0.0f);
                    play (inspector);
                    play (inspector);
                    const auto worstWith = [&inspector, g] (int delay)
                    {
                        inspector.liveDelay = delay;
                        LiveView view (inspector);
                        view.update();
                        double worst = 0.0;

                        for (size_t i = 0; i < view.getFrame().in.size(); ++i)
                            worst = std::max (worst, (double) std::abs (view.getFrame().out[i] - g * view.getFrame().in[i]));

                        return view.getFrame().in.size() == (size_t) LiveView::samples ? worst : 1.0;
                    };

                    const auto off = worstWith (0), lined = worstWith (100), early = worstWith (-100);
                    check (inspector.liveTap.getLatency() == 0 && off > 0.1 && lined < 1e-6 && early > 0.1,
                           "hidden latency: curve off the line by " + juce::String (off, 3) + " with Delay 0, " + dB (lined)
                               + " with Delay +100, " + juce::String (early, 3) + " with -100 (expected above 0.1, below -120 dB, above 0.1)");
                    inspector.liveDelay = 0;
                    report->setValue (1.0f);
                    play (inspector);
                    play (inspector);
                }
            }
        }
    }

    {
        std::cout << "Live harmonics: Test FX's Clip with the generator's sine at 0 dBFS\n";
        InspectorProcessor inspector;
        inspector.loadPlugin (testFxFile);

        if (auto* testFx = inspector.getPlugin())
        {
            setMode (*testFx, "Clip");
            inspector.generator.kind = SignalGenerator::Kind::sine;
            inspector.generator.levelDb = 0.0;
            inspector.generator.hz = 1000.0;
            play (inspector);
            play (inspector);  // the mode reaches the plugin with the first block

            std::vector<float> in, out;
            inspector.liveTap.read (in, out, LiveView::samples);
            const auto frame = LiveView::analyse (in, out, rate, 1000.0);
            const auto& h = frame.harmonics;

            // The exact DFT of one sampled period (48 samples) of clip (4 sin): every alias lands on a harmonic, so
            // THD+N is all the harmonics up to 20 kHz together.
            const auto exact = exactClip (1000.0, 0.0, rate);
            double first = 0.0, all = 0.0;

            for (int k = 1; k <= 20; ++k)
            {
                std::complex<double> sum;

                for (int i = 0; i < 48; ++i)
                {
                    const auto x = (float) std::sin (juce::MathConstants<double>::twoPi * i / 48.0);
                    sum += (double) juce::jlimit (-0.5f, 0.5f, 4.0f * x) * std::polar (1.0, -juce::MathConstants<double>::twoPi * k * i / 48.0);
                }

                const auto a = 2.0 * std::abs (sum) / 48.0;
                (k == 1 ? first : all) += k == 1 ? a : a * a;
            }

            const auto exactThdn = 100.0 * std::sqrt (all) / first;
            const auto quietestMirrored = h.mirrored.empty() ? -200.0 : h.mirrored.front().db;
            check (std::abs (h.thdPercent - exact.thdPercent) < 0.01 * exact.thdPercent && h.db.size() == 8
                       && std::abs (h.db[1] - exact.harmonicsDb[1]) < 0.1 && std::abs (h.thdnPercent - exactThdn) < 0.01 * exactThdn
                       && quietestMirrored < -80.0,
                   "1 kHz: THD " + juce::String (h.thdPercent, 3) + "% (exact " + juce::String (exact.thdPercent, 3) + "), H3 "
                       + juce::String (h.db.size() > 1 ? h.db[1] : 0.0, 2) + " dB (exact " + juce::String (exact.harmonicsDb[1], 2)
                       + "), THD+N " + juce::String (h.thdnPercent, 3) + "% (exact, H2 to H20: " + juce::String (exactThdn, 3)
                       + "), loudest mirrored " + juce::String (quietestMirrored, 1) + " dB (expected within 1%, 0.1 dB, 1%, none)");

            // 4600 Hz: the 11th harmonic (50.6 kHz) folds back to 2600 Hz, between the harmonics.
            inspector.generator.hz = 4600.0;
            play (inspector);
            inspector.liveTap.read (in, out, LiveView::samples);
            const auto high = LiveView::analyse (in, out, rate, 4600.0);
            // H7 (32.2 kHz) is above half the rate: it reflects off 24 kHz down to 48 - 32.2 = 15.8 kHz. H11 (50.6 kHz)
            // wraps past the rate to 2.6 kHz.
            double at2600 = -200.0, at15800 = -200.0;

            for (const auto& m : high.harmonics.mirrored)
            {
                if (m.order == 11 && std::abs (m.hz - 2600.0) < 1.0)
                    at2600 = m.db;

                if (m.order == 7 && std::abs (m.hz - 15800.0) < 1.0)
                    at15800 = m.db;
            }

            check (at2600 > -30.0 && at2600 < -18.0 && at15800 > -30.0 && high.harmonics.thdnPercent > high.harmonics.thdPercent,
                   "4600 Hz: H7 reflected to 15800 Hz at " + juce::String (at15800, 1) + " dB, H11 to 2600 Hz at "
                       + juce::String (at2600, 1) + " dB (expected above -30, and -30 to -18: the sweep read -23.8); THD+N "
                       + juce::String (high.harmonics.thdnPercent, 1) + "% above THD " + juce::String (high.harmonics.thdPercent, 1) + "%");

            // The Harmonics view draws H3's bar (odd: orange) up to its level, and not higher.
            inspector.generator.hz = 1000.0;
            play (inspector);
            inspector.liveGraph = InspectorProcessor::LiveGraph::harmonics;
            {
                LiveView view (inspector);
                view.setSize (1200, 276);
                view.update();
                const auto image = view.createComponentSnapshot (view.getLocalBounds(), false, 1.0f);
                const auto box = view.harmonicsBox();
                const auto x = juce::roundToInt (box.getX() + box.getWidth() / 8.0f * 1.5f);
                const auto top = LiveView::barTop (box, exact.harmonicsDb[1]);
                const auto orange = [&image, x] (float y)
                {
                    const auto c = image.getPixelAt (x, juce::roundToInt (y));
                    return c.getRed() > 200 && c.getGreen() > 110 && c.getGreen() < 190 && c.getBlue() < 90;
                };

                check (orange (top + 3.0f) && orange (box.getBottom() - 3.0f) && ! orange (top - 4.0f),
                       "the Harmonics view draws H3's bar from the bottom up to " + juce::String (exact.harmonicsDb[1], 1) + " dB");

                // Its axis on its own: 0 dB at the top of the box, -120 dB at the bottom, -60 dB in the middle.
                check (std::abs (LiveView::barTop (box, 0.0) - box.getY()) < 0.01f
                           && std::abs (LiveView::barTop (box, -120.0) - box.getBottom()) < 0.01f
                           && std::abs (LiveView::barTop (box, -60.0) - box.getCentreY()) < 0.01f,
                       "the Harmonics view's axis: 0 dB at the top, -60 dB in the middle, -120 dB at the bottom");
            }

            inspector.liveGraph = InspectorProcessor::LiveGraph::spectrum;

            // Snapshot: a PNG of the open panel (Live here: the spectrum's orange is in it), or of the whole window when
            // no panel is open.
            {
                const auto folder = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("inspector-check-snapshot");
                folder.deleteRecursively();
                inspector.panel = InspectorProcessor::Panel::live;
                std::unique_ptr<juce::AudioProcessorEditor> editor (inspector.createEditorAndMakeActive());
                auto* window = dynamic_cast<InspectorEditor*> (editor.get());

                auto liveHeight = 0, liveWidth = 0;

                if (auto* live = findChild<LiveView> (*editor))
                {
                    live->update();
                    liveHeight = live->getHeight();
                    liveWidth = live->getWidth();
                }

                const auto liveFile = window != nullptr ? window->saveSnapshot (folder) : juce::File();
                const auto liveImage = juce::ImageFileFormat::loadFrom (liveFile);
                int orange = 0;

                for (int y = 0; y < liveImage.getHeight(); ++y)
                    for (int x = 0; x < liveImage.getWidth(); ++x)
                    {
                        const auto c = liveImage.getPixelAt (x, y);
                        orange += c.getRed() > 200 && c.getGreen() > 100 && c.getGreen() < 190 && c.getBlue() < 110 ? 1 : 0;
                    }

                closeWindow (inspector, editor);
                inspector.panel = InspectorProcessor::Panel::none;
                editor.reset (inspector.createEditorAndMakeActive());
                window = dynamic_cast<InspectorEditor*> (editor.get());
                const auto wholeFile = window != nullptr ? window->saveSnapshot (folder) : juce::File();
                const auto wholeImage = juce::ImageFileFormat::loadFrom (wholeFile);
                const auto wholeOk = wholeImage.getWidth() == editor->getWidth() && wholeImage.getHeight() == editor->getHeight();
                closeWindow (inspector, editor);
                inspector.panel = InspectorProcessor::Panel::live;

                check (liveImage.getWidth() == liveWidth && liveHeight > 0 && liveImage.getHeight() == liveHeight && orange > 100
                           && wholeOk && liveFile.isAChildOf (folder),
                       "Snapshot: the Live panel " + juce::String (liveImage.getWidth()) + " x " + juce::String (liveImage.getHeight())
                           + " with " + juce::String (orange) + " orange pixels; with no panel the whole window ("
                           + (wholeOk ? "yes" : "no") + ") (expected " + juce::String (liveWidth) + " x "
                           + juce::String (liveHeight) + ", over 100, yes)");
                folder.deleteRecursively();
            }
        }
    }

    {
        std::cout << "Live signal generator, alone (48 kHz)\n";
        SignalGenerator generator;
        generator.prepare (rate);

        // n samples of the chosen signal.
        const auto render = [&generator] (SignalGenerator::Kind kind, double seconds)
        {
            generator.kind = SignalGenerator::Kind::input;
            generator.render (nullptr, 0);  // so the next signal starts from its beginning
            generator.kind = kind;
            std::vector<float> x ((size_t) std::lround (seconds * rate));

            for (size_t start = 0; start < x.size(); start += (size_t) block)
                generator.render (x.data() + start, (int) std::min ((size_t) block, x.size() - start));

            return x;
        };

        // The sine's level at this time: the peak of one period (1 ms) around it, in dBFS.
        const auto levelAt = [] (const std::vector<float>& x, double seconds)
        {
            const auto centre = (int) std::lround (seconds * rate);
            return analysis::toDb (analysis::peak (x.data() + centre - 24, 48));
        };

        const auto toneDb = [] (const std::vector<float>& x, double hz)
        {
            const auto n = 8192;
            return analysis::toDb (analysis::sineAmplitude (analysis::spectrum (x.data() + x.size() - n, n, rate), hz));
        };

        generator.hz = 1000.0;
        generator.hz2 = 1200.0;
        generator.levelDb = -20.0;

        const auto sine = render (SignalGenerator::Kind::sine, 0.5);
        check (std::abs (toneDb (sine, 1000.0) + 20.0) < 0.01,
               "sine 1 kHz at -20 dBFS: " + juce::String (toneDb (sine, 1000.0), 3) + " dBFS (expected -20.000)");

        const auto twoTones = render (SignalGenerator::Kind::twoTones, 0.5);
        const auto peakDb = analysis::toDb (analysis::peak (twoTones.data(), (int) twoTones.size()));
        check (std::abs (toneDb (twoTones, 1000.0) + 26.021) < 0.01 && std::abs (toneDb (twoTones, 1200.0) + 26.021) < 0.01
                   && peakDb <= -20.0 && peakDb > -20.1,
               "two tones at -20 dBFS: 1 kHz " + juce::String (toneDb (twoTones, 1000.0), 3) + ", 1.2 kHz "
                   + juce::String (toneDb (twoTones, 1200.0), 3) + " dBFS, peak " + juce::String (peakDb, 3)
                   + " (expected -26.021 each, peak -20)");

        const auto smpte = render (SignalGenerator::Kind::smpte, 1.0);
        const auto smpteLow = [&smpte] (double hz)
        {
            const auto n = 32768;  // bins of 1.5 Hz: 60 Hz is far from its neighbours
            return analysis::toDb (analysis::sineAmplitude (analysis::spectrum (smpte.data() + smpte.size() - n, n, rate), hz));
        };
        const auto smptePeak = analysis::toDb (analysis::peak (smpte.data(), (int) smpte.size()));
        check (std::abs (smpteLow (60.0) + 21.938) < 0.01 && std::abs (smpteLow (7000.0) + 33.979) < 0.01 && smptePeak <= -20.0,
               "SMPTE at -20 dBFS: 60 Hz " + juce::String (smpteLow (60.0), 3) + ", 7 kHz " + juce::String (smpteLow (7000.0), 3)
                   + " dBFS, peak " + juce::String (smptePeak, 3) + " (expected -21.938 = 4/5, -33.979 = 1/5, at most -20)");

        // Square, saw and triangle at 1100 Hz (48000 / 1100 is not whole, so the wave's own aliasing lands between its
        // harmonics): the fundamental and one harmonic against their Fourier series. PolyBLEP softens the corners over
        // one sample on each side: square and saw still alias at about -40 dB (and lose 0.12 dB at H3), fine for the
        // scope they are for; the triangle needs nothing (-57 dB).
        generator.hz = 1100.0;

        for (const auto& [kind, name, fundamental, order, harmonic] :
             { std::tuple { SignalGenerator::Kind::square, "square", 4.0 / juce::MathConstants<double>::pi, 3, 1.0 / 3.0 },
               std::tuple { SignalGenerator::Kind::saw, "saw", 2.0 / juce::MathConstants<double>::pi, 2, 0.5 },
               std::tuple { SignalGenerator::Kind::triangle, "triangle", 8.0 / std::pow (juce::MathConstants<double>::pi, 2.0), 3, 1.0 / 9.0 } })
        {
            const auto wave = render (kind, 0.5);
            const auto spectrum = analysis::spectrum (wave.data() + wave.size() - 8192, 8192, rate);
            const auto h = analysis::harmonics (spectrum, 1100.0, 20000.0);
            const auto expectedDb = -20.0 + 20.0 * std::log10 (fundamental), expectedHarmonic = 20.0 * std::log10 (harmonic);
            const auto measuredDb = analysis::toDb (h.fundamental), measuredHarmonic = h.db[(size_t) order - 2];
            const auto mirrored = h.mirrored.empty() ? -200.0 : h.mirrored.front().db;
            check (std::abs (measuredDb - expectedDb) < 0.05 && std::abs (measuredHarmonic - expectedHarmonic) < 0.2 && mirrored < -38.0,
                   juce::String (name) + " 1100 Hz at -20 dBFS: fundamental " + juce::String (measuredDb, 3) + " dBFS (expected "
                       + juce::String (expectedDb, 3) + "), H" + juce::String (order) + " " + juce::String (measuredHarmonic, 2)
                       + " dB (expected " + juce::String (expectedHarmonic, 2) + "), loudest mirrored " + juce::String (mirrored, 1)
                       + " dB (expected within 0.05, 0.2 and below -38)");
        }

        generator.hz = 1000.0;
        const auto ramp = render (SignalGenerator::Kind::ramp, 6.0);
        juce::String rampText;
        double rampError = 0.0;

        // Straight in dB: -60 + 40 x t / 3 going up, and back down after 3 s.
        for (const auto [seconds, expected] : { std::pair { 0.01, -59.867 }, std::pair { 1.5, -40.0 },
                                                std::pair { 2.99, -20.133 }, std::pair { 4.5, -40.0 } })
        {
            rampText << juce::String (levelAt (ramp, seconds), 2) << " ";
            rampError = std::max (rampError, std::abs (levelAt (ramp, seconds) - expected));
        }

        check (rampError < 0.05, "level ramp to -20 dBFS at 0.01, 1.5, 2.99, 4.5 s: " + rampText
                                     + "dBFS (expected -59.87 -40.00 -20.13 -40.00)");

        const auto bursts = render (SignalGenerator::Kind::bursts, 1.5);
        const auto burst1 = levelAt (bursts, 0.1), soft = levelAt (bursts, 0.5), burst2 = levelAt (bursts, 1.1);
        check (std::abs (burst1 + 20.0) < 0.01 && std::abs (soft + 50.0) < 0.01 && std::abs (burst2 + 20.0) < 0.01,
               "bursts at -20 dBFS at 0.1, 0.5, 1.1 s: " + juce::String (burst1, 2) + " " + juce::String (soft, 2) + " "
                   + juce::String (burst2, 2) + " dBFS (expected -20 -50 -20)");

        // A DI file: 0.5 s of 440 Hz at -12 dBFS, at 44.1 kHz (a whole number of periods, so the loop has no seam).
        const auto wav = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("inspector-check-di.wav");
        {
            juce::AudioBuffer<float> di (1, 22050);

            for (int i = 0; i < di.getNumSamples(); ++i)
                di.setSample (0, i, (float) (juce::Decibels::decibelsToGain (-12.0)
                                             * std::sin (juce::MathConstants<double>::twoPi * 440.0 * i / 44100.0)));

            wav.deleteFile();
            std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::FileOutputStream> (wav);
            auto writer = juce::WavAudioFormat().createWriterFor (stream, juce::AudioFormatWriterOptions{}
                                                                              .withSampleRate (44100.0)
                                                                              .withNumChannels (1)
                                                                              .withBitsPerSample (24));
            writer->writeFromAudioSampleBuffer (di, 0, di.getNumSamples());
        }

        const auto loadError = generator.loadFile (wav);
        generator.fileGainDb = -6.0;
        const auto file = render (SignalGenerator::Kind::file, 1.5);  // three times round the loop
        check (loadError.isEmpty() && std::abs (toneDb (file, 440.0) + 18.0) < 0.05,
               "DI file (440 Hz at -12 dBFS, 44.1 kHz) with -6 dB gain, played at 48 kHz in a loop: "
                   + juce::String (toneDb (file, 440.0), 3) + " dBFS (expected -18.0)" + loadError);
        check (generator.loadFile (wav.getSiblingFile ("not-there.wav")).isNotEmpty(), "a file that is not there: says why");
        wav.deleteFile();
    }

    {
        std::cout << "Live signal generator through Inspector (Test FX at -6 dB)\n";
        InspectorProcessor inspector;
        inspector.loadPlugin (testFxFile);

        if (auto* testFx = inspector.getPlugin())
        {
            setParameter (*testFx, "Gain", 0.375f);  // -6 dB
            inspector.generator.hz = 500.0;
            inspector.generator.levelDb = -20.0;
            inspector.generator.kind = SignalGenerator::Kind::sine;
            play (inspector);  // its own 1 kHz input is replaced by the 500 Hz sine

            std::vector<float> in, out;
            inspector.liveTap.read (in, out, LiveView::samples);
            const auto frame = LiveView::analyse (in, out, rate);
            const auto in500 = analysis::toDb (analysis::sineAmplitude (frame.inSpectrum, 500.0));
            const auto out500 = analysis::toDb (analysis::sineAmplitude (frame.outSpectrum, 500.0));
            const auto in1k = analysis::toDb (analysis::sineAmplitude (frame.inSpectrum, 1000.0));
            check (std::abs (in500 + 20.0) < 0.01 && std::abs (out500 + 26.0) < 0.01 && in1k < -100.0,
                   "the 500 Hz sine replaces the input: in " + juce::String (in500, 3) + ", out " + juce::String (out500, 3)
                       + " dBFS, the input's own 1 kHz " + juce::String (in1k, 1)
                       + " dBFS (expected -20, -26, below -100)");

            // The live view draws it: orange (the output) in the curve's box and in the spectrum's box.
            {
                LiveView view (inspector);
                view.setSize (900, 276);
                view.update();
                const auto image = view.createComponentSnapshot (view.getLocalBounds(), false, 1.0f);
                const auto boxTop = LiveView::controlsHeight, boxBottom = 276 - 6, curveRight = 6 + (boxBottom - boxTop);
                int curvePixels = 0, spectrumPixels = 0;

                for (int y = boxTop; y < boxBottom; ++y)
                    for (int x = 6; x < 900 - 176; ++x)
                    {
                        const auto c = image.getPixelAt (x, y);

                        if (c.getRed() > 200 && c.getGreen() > 100 && c.getGreen() < 190 && c.getBlue() < 110)
                            ++(x < curveRight ? curvePixels : spectrumPixels);
                    }

                check (curvePixels > 100 && spectrumPixels > 100,
                       "the live view draws the output: " + juce::String (curvePixels) + " orange pixels in the curve, "
                           + juce::String (spectrumPixels) + " in the spectrum (expected over 100 each)");
            }

            // The scope, with Test FX also 100 samples late: it starts at the input's rising zero crossing, shows 3
            // periods, and lines the output up by the latency (a plain gain: each wave over its own peak is the same).
            setParameter (*testFx, "Latency", 100.0f / 4800.0f);
            play (inspector);
            play (inspector);  // prepared again: the latency is there now
            inspector.liveGraph = InspectorProcessor::LiveGraph::scope;
            {
                LiveView view (inspector);
                view.setSize (900, 276);
                view.update();
                const auto image = view.createComponentSnapshot (view.getLocalBounds(), false, 1.0f);

                std::vector<float> scopeIn, scopeOut;
                inspector.liveTap.read (scopeIn, scopeOut, LiveView::samples);
                const auto inPeak = analysis::peak (scopeIn.data(), (int) scopeIn.size());
                const auto outPeak = analysis::peak (scopeOut.data(), (int) scopeOut.size());
                const auto window = LiveView::scopeWindow (rate, SignalGenerator::Kind::sine, 500.0);
                const auto start = LiveView::scopeStart (scopeIn, inPeak, window);
                const auto rising = start > 0 && scopeIn[(size_t) start - 1] < 0.0f && scopeIn[(size_t) start] >= 0.0f;
                double worstShape = 0.0;

                for (int i = 0; i < window; ++i)
                    worstShape = std::max (worstShape, std::abs (scopeOut[(size_t) (start + i)] / outPeak - scopeIn[(size_t) (start + i)] / inPeak));

                check (window == 288 && rising && worstShape < 0.01,
                       "scope: " + juce::String (window) + " samples (3 periods of 500 Hz), from a rising zero crossing ("
                           + (rising ? "yes" : "no") + "); output against input, each over its own peak, off by at most "
                           + juce::String (worstShape, 4) + " (expected 288, yes, below 0.01: lined up by the 100 samples)");

                // The orange line where scopePoint puts each output sample (every 6th), within 2 pixels.
                const auto box = view.scopeBox();
                int missed = 0, tried = 0;

                for (int i = 0; i < window; i += 6, ++tried)
                {
                    const auto point = LiveView::scopePoint (box, i, window, scopeOut[(size_t) (start + i)], outPeak);
                    auto found = false;

                    for (int dx = -2; dx <= 2 && ! found; ++dx)
                        for (int dy = -2; dy <= 2 && ! found; ++dy)
                        {
                            const auto c = image.getPixelAt (juce::roundToInt (point.x) + dx, juce::roundToInt (point.y) + dy);
                            found = c.getRed() > 200 && c.getGreen() > 100 && c.getGreen() < 190 && c.getBlue() < 110;
                        }

                    missed += found ? 0 : 1;
                }

                check (missed == 0, "the scope draws the output where it is: " + juce::String (tried - missed) + " of "
                                        + juce::String (tried) + " points on the orange line");

                // Its axes on their own: up is up (a wave's peak 45% of the box above the middle), time goes right.
                const auto top = LiveView::scopePoint (box, 0, window, 1.0, 1.0);
                const auto end = LiveView::scopePoint (box, window - 1, window, -1.0, 1.0);
                check (std::abs (top.y - (box.getCentreY() - 0.45f * box.getHeight())) < 0.01f && std::abs (top.x - box.getX()) < 0.01f
                           && std::abs (end.x - box.getRight()) < 0.01f && end.y > box.getCentreY(),
                       "scope axes: the peak 45% of the box above the middle, the first sample at the left, the last at the right");
            }

            inspector.liveGraph = InspectorProcessor::LiveGraph::spectrum;
            setParameter (*testFx, "Latency", 0.0f);
            play (inspector);
            play (inspector);

            inspector.generator.kind = SignalGenerator::Kind::input;
            const auto back = play (inspector);
            check (std::abs (back.gainDb + 6.0) < 0.001,
                   "back to the input: gain " + gainText (back.gainDb) + " (expected -6.000 dB)");
        }
    }

    {
        std::cout << "Measure: Inspector Test FX at -6 dB with 100 samples of latency\n";
        InspectorProcessor inspector;
        inspector.loadPlugin (testFxFile);
        auto* testFx = inspector.getPlugin();
        check (testFx != nullptr, "loads Inspector Test FX");

        if (testFx != nullptr)
        {
            setParameter (*testFx, "Gain", 0.375f);              // -6 dB
            setParameter (*testFx, "Latency", 100.0f / 4800.0f);  // 100 samples
            play (inspector);                                     // delivers them (Measure prepares the plugin again)

            // Like a DAW that is playing: Inspector is prepared, and its audio thread keeps calling processBlock.
            inspector.setPlayConfigDetails (2, 2, rate, block);
            inspector.prepareToPlay (rate, block);
            double liveWhileMeasuring = -1.0;

            const auto r = inspector.measureNow ({}, [&] (double)
            {
                if (liveWhileMeasuring < 0.0)
                {
                    juce::AudioBuffer<float> buffer (2, block);
                    juce::MidiBuffer midi;

                    for (int i = 0; i < block; ++i)
                    {
                        const auto x = 0.5f * std::sin (0.1f * (float) i);
                        buffer.setSample (0, i, x);
                        buffer.setSample (1, i, x);
                    }

                    inspector.processBlock (buffer, midi);
                    liveWhileMeasuring = buffer.getMagnitude (0, block);
                }

                return true;
            });

            check (liveWhileMeasuring == 0.0, "live audio is silent while it measures: output peak "
                                                  + dB (liveWhileMeasuring) + " (expected -inf dB)");
            check (r.measuredLatency == 100 && r.reportedLatency == 100,
                   "latency: measured " + juce::String (r.measuredLatency) + ", reported "
                       + juce::String (r.reportedLatency) + " samples (expected 100 and 100)");

            const auto flat = worstResponseError (r, [] (double) { return -6.0; });
            check (flat.db < 0.01, "small-signal response is flat at -6 dB: off by at most " + juce::String (flat.db, 4)
                                       + " dB from 20 Hz to 15 kHz (expected below 0.01)");

            // The noise response is lined up by the latency too: flat at -6 dB, coherence 1.
            {
                double worst = 0.0, lowest = 1.0;

                for (const auto& n : r.noiseResponses)
                    for (size_t i = 0; i < r.responseHz.size(); ++i)
                        if (r.responseHz[i] >= 50.0 && r.responseHz[i] <= 15000.0)
                        {
                            worst = std::max (worst, std::abs (n.db[i] + 6.0));
                            lowest = std::min (lowest, n.coherence[i]);
                        }

                check (r.noiseResponses.size() == 2 && worst < 0.01 && lowest > 0.9999,
                       "noise responses after 100 samples of latency: off -6 dB by at most " + juce::String (worst, 4)
                           + " dB, coherence at least " + juce::String (lowest, 5) + ", 50 Hz to 15 kHz (expected below 0.01, above 0.9999)");
            }

            // The latency is taken off: no phase turn, no group delay, and the impulse at 0 ms.
            double worstPhase = 0.0, worstDelay = 0.0;

            for (size_t i = 0; i < r.responseHz.size() && i < r.phaseDeg.size(); ++i)
                if (r.responseHz[i] >= 20.0 && r.responseHz[i] <= 15000.0)
                {
                    worstPhase = std::max (worstPhase, std::abs (r.phaseDeg[i]));
                    worstDelay = std::max (worstDelay, std::abs (r.groupDelayMs[i]));
                }

            const auto peakAt = (size_t) std::distance (r.impulse.begin(), std::max_element (r.impulse.begin(), r.impulse.end(),
                                                         [] (double x, double y) { return std::abs (x) < std::abs (y); }));
            const auto peakMs = r.impulse.empty() ? 99.0 : r.impulseMs[peakAt];
            check (! r.phaseDeg.empty() && worstPhase < 0.5 && worstDelay < 0.01 && std::abs (peakMs) < 0.01 && r.impulse[peakAt] > 0.0,
                   "after the latency: phase within " + juce::String (worstPhase, 3) + " degrees, group delay within "
                       + juce::String (worstDelay, 4) + " ms (20 Hz to 15 kHz), impulse peak at " + juce::String (peakMs, 3)
                       + " ms, " + (r.impulse.empty() ? juce::String ("none") : juce::String (r.impulse[peakAt], 3))
                       + " (expected below 0.5, below 0.01, 0 ms, above 0)");

            if (const auto* sweep = findSweep (r, 1000.0))
            {
                double worstGain = 0.0, worstThd = 0.0;

                for (const auto& p : sweep->points)
                {
                    worstGain = std::max (worstGain, std::abs (p.gainDb + 6.0));
                    worstThd = std::max (worstThd, p.thdPercent);
                }

                check (worstGain < 0.01 && worstThd < 0.001 && ! sweep->compressionInDb,
                       "level sweep at 1 kHz: gain off by at most " + juce::String (worstGain, 4) + " dB, THD at most "
                           + juce::String (worstThd, 5) + "%, compression "
                           + (sweep->compressionInDb ? "found" : "none") + " (expected below 0.01, below 0.001, none)");
            }

            check (! r.isLoop(), "input-to-output curve is a line: gap " + juce::String (100.0 * r.loopWidth, 3) + "%");

            // Afterwards the live audio goes through the plugin again (RMS: the output is 100 samples late here).
            inspector.releaseResources();
            const auto after = play (inspector);
            check (std::abs (after.lateGainDb + 6.0) < 0.001 && ! inspector.isMeasuring(),
                   "afterwards the live audio goes through it again: gain (RMS) " + gainText (after.lateGainDb)
                       + " (expected -6.000 dB)");

            std::cout << "Measure: the plugin hides its latency\n";
            setParameter (*testFx, "Report latency", 0.0f);
            play (inspector);
            const auto hidden = inspector.measureNow ({}, nullptr);
            check (hidden.measuredLatency == 100 && hidden.reportedLatency == 0,
                   "latency: measured " + juce::String (hidden.measuredLatency) + ", reported "
                       + juce::String (hidden.reportedLatency) + " samples (expected 100 and 0)");

            std::cout << "Measure: EQ (high-pass 200 Hz, +6 dB peak at 1 kHz)\n";
            setParameter (*testFx, "Gain", 0.5f);  // 0 dB
            setParameter (*testFx, "Latency", 0.0f);
            setParameter (*testFx, "Report latency", 1.0f);
            setMode (*testFx, "EQ");
            play (inspector);

            measure::Results eq48;

            for (const auto settings : { measure::Settings { 48000.0, 512 }, measure::Settings { 96000.0, 64 } })
            {
                const auto eq = inspector.measureNow (settings, nullptr);

                if (settings.sampleRate == 48000.0)
                    eq48 = eq;
                const auto eqRate = settings.sampleRate;
                const auto error = worstResponseError (eq, [eqRate] (double hz) { return testFxEqDb (hz, eqRate); });
                check (error.db < 0.05,
                       "at " + juce::String (eqRate, 0) + " Hz, blocks of " + juce::String (settings.blockSize)
                           + ": response off by at most " + juce::String (error.db, 4) + " dB (at "
                           + juce::String (error.hz, 0) + " Hz) from the exact filter, 20 Hz to 15 kHz (expected below 0.05); at 100 Hz "
                           + juce::String (responseAt (eq, 100.0), 2) + " dB, at 1 kHz "
                           + juce::String (responseAt (eq, 1000.0), 2) + " dB");

                if (settings.sampleRate == 48000.0)
                    check (eq.isLoop(), "input-to-output curve is a loop (the high-pass turns the phase at 50 Hz): gap "
                                            + juce::String (100.0 * eq.loopWidth, 1) + "% (expected above 1%)");
            }

            {
                // The phase and the group delay against the filters' exact phase (and its slope, from points 0.1 Hz
                // apart), 30 Hz to 15 kHz.
                double phaseWorst = 0.0, delayWorst = 0.0, phaseAt = 0.0, delayAt = 0.0, lowDelayWorst = 0.0;

                for (size_t i = 0; i < eq48.responseHz.size(); ++i)
                {
                    const auto hz = eq48.responseHz[i];

                    if (hz < 30.0 || hz > 15000.0)
                        continue;

                    const auto exactPhase = std::arg (testFxEq (hz, rate)) * 180.0 / juce::MathConstants<double>::pi;
                    const auto phaseMiss = std::abs (std::remainder (eq48.phaseDeg[i] - exactPhase, 360.0));
                    const auto turn = std::arg (testFxEq (hz + 0.05, rate) / testFxEq (hz - 0.05, rate));
                    const auto exactDelay = -1000.0 * turn / (juce::MathConstants<double>::twoPi * 0.1);
                    const auto delayMiss = std::abs (eq48.groupDelayMs[i] - exactDelay);

                    if (phaseMiss > phaseWorst)
                    {
                        phaseWorst = phaseMiss;
                        phaseAt = hz;
                    }

                    if (hz < 50.0)
                    {
                        lowDelayWorst = std::max (lowDelayWorst, delayMiss);
                    }
                    else if (delayMiss > delayWorst)
                    {
                        delayWorst = delayMiss;
                        delayAt = hz;
                    }
                }

                // Below 50 Hz the sweep's window (0.68 s) cuts the slow ringing a little, as for the level (0.03 dB).
                check (phaseWorst < 1.0 && delayWorst < 0.005 && lowDelayWorst < 0.04,
                       "EQ: phase off the exact filters by at most " + juce::String (phaseWorst, 3) + " degrees (at "
                           + juce::String (phaseAt, 0) + " Hz, 30 Hz to 15 kHz), group delay by " + juce::String (delayWorst, 4)
                           + " ms (at " + juce::String (delayAt, 0) + " Hz) from 50 Hz to 15 kHz, by "
                           + juce::String (lowDelayWorst, 4) + " ms from 30 to 50 Hz (expected below 1, 0.005 and 0.04); at 100 Hz "
                           + juce::String (valueNear (eq48.responseHz, eq48.phaseDeg, 100.0), 1) + " degrees");

                // The impulse response against the exact filters' one, band-limited the same way (their response held
                // below 10 Hz, faded from 20 kHz to half the rate), with the same 0.68 s window's FFT size.
                constexpr int order = 15;
                constexpr int size = 1 << order;
                const auto binHz = rate / size;
                const auto lowBin = (int) std::ceil (10.0 / binHz), highBin = (int) std::floor (20000.0 / binHz);
                std::vector<std::complex<float>> spectrum ((size_t) size), time ((size_t) size);

                for (int k = 0; k <= size / 2; ++k)
                {
                    auto h = testFxEq (juce::jlimit (lowBin, highBin, k) * binHz, rate);

                    if (k > highBin)
                        h *= 0.5 + 0.5 * std::cos (juce::MathConstants<double>::pi * (k - highBin) / (size / 2 - highBin));

                    spectrum[(size_t) k] = std::complex<float> (h);

                    if (k > 0 && k < size / 2)
                        spectrum[(size_t) (size - k)] = std::conj (spectrum[(size_t) k]);
                }

                juce::dsp::FFT fft (order);
                fft.perform (spectrum.data(), time.data(), true);
                double worst = 0.0, top = 0.0;

                for (size_t i = 0; i < eq48.impulse.size(); ++i)
                {
                    const auto index = ((int) std::lround (eq48.impulseMs[i] * rate / 1000.0) + size) % size;
                    worst = std::max (worst, std::abs (eq48.impulse[i] - time[(size_t) index].real()));
                    top = std::max (top, std::abs ((double) time[(size_t) index].real()));
                }

                check (! eq48.impulse.empty() && worst < 0.01 * top,
                       "EQ: impulse response (" + juce::String (eq48.impulseMs.front(), 0) + " to "
                           + juce::String (eq48.impulseMs.back(), 1) + " ms) off the exact filters' by at most "
                           + juce::String (100.0 * worst / std::max (top, 1e-30), 3) + "% of its peak (expected below 1%)");
            }

            {
                // Where the phase wraps (+170 to -170 degrees), the graph leaves a gap instead of a line across it.
                measure::Results wraps;
                wraps.responseHz = { 100.0, 200.0, 400.0 };
                wraps.phaseDeg = { 170.0, -170.0, -160.0 };
                Plot plot;
                plot.setSize (900, 450);
                plots::phase (plot, wraps);
                const auto image = plot.createComponentSnapshot (plot.getLocalBounds(), false, 1.0f);
                const auto area = plot.plotArea();
                const auto lineIn = [&] (double hz)
                {
                    for (auto y = (int) area.getY() + 1; y < (int) area.getBottom() - 1; ++y)
                    {
                        const auto c = image.getPixelAt (juce::roundToInt (plot.xFor (hz)), y);

                        if (c.getRed() > 200 && c.getGreen() > 110 && c.getGreen() < 190 && c.getBlue() < 90)
                            return true;
                    }

                    return false;
                };

                check (! lineIn (141.0) && lineIn (283.0),
                       juce::String ("phase wrapping from +170 to -170 degrees leaves a gap (no line at 141 Hz: ")
                           + (lineIn (141.0) ? "there is one" : "none") + "; the line goes on after it, at 283 Hz: "
                           + (lineIn (283.0) ? "yes" : "no") + ")");
            }

            {
                // A plugin that treats both sides alike: right = left, and the side is silent.
                double difference = 0.0, loudestSide = -200.0;

                for (size_t i = 0; i < eq48.responseHz.size() && i < eq48.rightDb.size(); ++i)
                {
                    difference = std::max (difference, std::abs (eq48.rightDb[i] - eq48.responseDb[i]));
                    loudestSide = std::max (loudestSide, eq48.sideDb[i]);
                }

                check (eq48.stereoOut && ! eq48.rightDb.empty() && difference < 0.001 && loudestSide < -120.0
                           && eq48.summary().contains ("mono out"),
                       "EQ (both sides alike): right differs from left by at most " + juce::String (difference, 5)
                           + " dB, the side at most " + juce::String (loudestSide, 1) + " dB; the numbers say \"mono out\"");
            }

            {
                // Quick (for Repeat quickly): only the click and the -40 dBFS sweep, the response as exact as the full one.
                measure::Settings quickSettings;
                quickSettings.quick = true;
                const auto quick = inspector.measureNow (quickSettings, nullptr);
                const auto error = worstResponseError (quick, [] (double hz) { return testFxEqDb (hz, 48000.0); });
                check (quick.levelResponses.size() == 1 && quick.levelSweeps.empty() && quick.aliasingSweep.inHz.empty()
                           && quick.noiseResponses.empty() && ! quick.model.found && ! quick.phaseDeg.empty() && error.db < 0.05
                           && quick.summary().contains ("Quick measuring"),
                       "quick: " + juce::String ((int) quick.levelResponses.size()) + " sweep, "
                           + juce::String ((int) quick.levelSweeps.size()) + " level sweeps, response off the exact filter by "
                           + juce::String (error.db, 4) + " dB, phase " + (quick.phaseDeg.empty() ? "missing" : "there")
                           + " (expected 1, 0, below 0.05, there)");

                // It repeats after a finished quick measurement only: not after a full one, not after Cancel.
                auto cancelled = quick;
                cancelled.cancelled = true;
                check (MeasurePanel::shouldRepeat (true, quick) && ! MeasurePanel::shouldRepeat (false, quick)
                           && ! MeasurePanel::shouldRepeat (true, eq48) && ! MeasurePanel::shouldRepeat (true, cancelled),
                       "Repeat quickly starts the next one after a finished quick measurement only");

                // Speed: fast (offline: the plugin is told so) against 4 x real time (paced by the clock, the plugin told
                // it runs in real time). The same numbers either way. The quick measuring plays about 8 s of audio.
                const auto timed = [&inspector] (double speed, bool& offline)
                {
                    measure::Settings settings;
                    settings.quick = true;
                    settings.speed = speed;
                    const auto start = juce::Time::getMillisecondCounterHiRes();
                    const auto result = inspector.measureNow (settings, [&] (double)
                    {
                        offline = inspector.getPlugin()->isNonRealtime();
                        return true;
                    });
                    return std::pair { result, (juce::Time::getMillisecondCounterHiRes() - start) / 1000.0 };
                };

                auto fastOffline = false, slowOffline = true;
                const auto [fast, fastSeconds] = timed (0.0, fastOffline);
                const auto [slow, slowSeconds] = timed (4.0, slowOffline);
                const auto audioSeconds = (1.0 + 0.05 + 6.0 + 1.0);
                check (fastOffline && ! slowOffline && fastSeconds < 0.5 * slowSeconds && slowSeconds > audioSeconds / 4.0 - 0.05
                           && slowSeconds < audioSeconds / 4.0 + 1.5 && fast.responseDb == slow.responseDb,
                       "speed: fast took " + juce::String (fastSeconds, 2) + " s (told offline: " + (fastOffline ? "yes" : "no")
                           + "), 4 x real time " + juce::String (slowSeconds, 2) + " s (told offline: " + (slowOffline ? "yes" : "no")
                           + "), the same response (" + (fast.responseDb == slow.responseDb ? "yes" : "no") + ") (expected under half of 4 x real time (a busy PC slows both), yes, about "
                           + juce::String (audioSeconds / 4.0, 1) + " s, no, yes)");
            }

            check (! eq48.clipsEnoughToSplit() && eq48.loudCompressionDb < 0.05 && eq48.eqChangeDb < 0.05,
                   "EQ alone, sweeps from -40 to 0 dBFS: gain drops " + juce::String (eq48.loudCompressionDb, 3)
                       + " dB, shape changes " + juce::String (eq48.eqChangeDb, 3)
                       + " dB: \"hardly clips, can not be told\" (expected below 0.05 and 0.05)");

            std::cout << "Graphs: zoom and pan\n";
            {
                const auto near = [] (double a, double b) { return std::abs (a - b) < 0.01; };
                Plot plot;
                plot.setSize (900, 450);
                const auto fillPlain = [&plot]
                {
                    plot.clear();
                    plot.xLabel = "x";
                    plot.yLabel = "y";
                    plot.xMin = 0.0;
                    plot.xMax = 10.0;
                    plot.yMin = 0.0;
                    plot.yMax = 10.0;
                    plot.xTicks = ticksBetween (0.0, 10.0, 2.0);
                    plot.yTicks = plot.xTicks;
                };

                // A rectangle dragged down and right, from (2, 8) to (4, 6): exactly that on show, ticks inside it.
                fillPlain();
                const auto area = plot.plotArea();
                plot.dragZoom ({ plot.xFor (2.0), plot.yFor (8.0) }, { plot.xFor (4.0), plot.yFor (6.0) });
                auto ticksInside = plot.shownXTicks().size() >= 3;

                for (const auto t : plot.shownXTicks())
                    ticksInside = ticksInside && t >= 2.0 - 1e-9 && t <= 4.0 + 1e-9;

                const auto zoomed = plot.isZoomed() && near (plot.xFor (2.0), area.getX()) && near (plot.xFor (4.0), area.getRight())
                                    && near (plot.yFor (8.0), area.getY()) && near (plot.yFor (6.0), area.getBottom()) && ticksInside;

                // Filled again with the same axes (a new measurement): it stays. Dragged up and left: all of it again.
                fillPlain();
                const auto kept = plot.isZoomed() && near (plot.xFor (2.0), area.getX());
                plot.dragZoom ({ area.getRight() - 10.0f, area.getBottom() - 10.0f }, { area.getX() + 10.0f, area.getY() + 10.0f });
                const auto whole = ! plot.isZoomed() && near (plot.xFor (0.0), area.getX());

                // The wheel below the graph moves x by a tenth (0.25 of a step); with Ctrl, left of it, it zooms y to 1..9.
                plot.wheel ({ area.getCentreX(), area.getBottom() + 10.0f }, 0.25f, false);
                const auto moved = near (plot.xValue (area.getX()), 1.0) && near (plot.xValue (area.getRight()), 11.0);
                plot.wheel ({ area.getX() - 10.0f, area.getCentreY() }, 0.25f, true);
                const auto zoomedY = near (plot.yValue (area.getY()), 9.0) && near (plot.yValue (area.getBottom()), 1.0);

                // Other axes in the same place (another graph): the zoom goes.
                plot.xLabel = "seconds";
                const auto dropped = ! plot.isZoomed() && near (plot.xFor (0.0), area.getX());

                check (zoomed && kept && whole && moved && zoomedY && dropped,
                       juce::String ("zoom: a dragged rectangle (") + (zoomed ? "yes" : "NO") + "), kept on new data (" + (kept ? "yes" : "NO")
                           + "), all again up-left (" + (whole ? "yes" : "NO") + "), the wheel moves x (" + (moved ? "yes" : "NO")
                           + ") and zooms y with Ctrl (" + (zoomedY ? "yes" : "NO") + "), gone with other axes (" + (dropped ? "yes" : "NO") + ")");
            }
            {
                // The EQ's response zoomed to 500 Hz - 2 kHz on its log axis: 1 kHz in the middle, the line still where
                // the axes put the measured value, and log ticks that include 1 kHz.
                Plot plot;
                plot.setSize (900, 450);
                plots::response (plot, eq48);
                plot.zoomTo (500.0, 2000.0, 0.0, 12.0);
                const auto image = plot.createComponentSnapshot (plot.getLocalBounds(), false, 1.0f);
                const auto area = plot.plotArea();
                const auto x = plot.xFor (1000.0), y = plot.yFor (responseAt (eq48, 1000.0));
                auto onLine = false;

                for (int dy = -2; dy <= 2 && ! onLine; ++dy)
                {
                    const auto c = image.getPixelAt (juce::roundToInt (x), juce::roundToInt (y) + dy);
                    onLine = c.getRed() > 200 && c.getGreen() > 110 && c.getGreen() < 190 && c.getBlue() < 90;
                }

                const auto ticks = plot.shownXTicks();
                check (std::abs (x - area.getCentreX()) < 0.01f && onLine && std::find (ticks.begin(), ticks.end(), 1000.0) != ticks.end()
                           && ticks.front() >= 500.0 && ticks.back() <= 2000.0,
                       "zoomed response (500 Hz - 2 kHz): 1 kHz at the middle (" + juce::String (x - area.getCentreX(), 3)
                           + " px off), the line at " + juce::String (responseAt (eq48, 1000.0), 2) + " dB there ("
                           + (onLine ? "yes" : "NO") + "), " + juce::String ((int) ticks.size()) + " ticks from "
                           + juce::String (ticks.empty() ? 0.0 : ticks.front()) + " to " + juce::String (ticks.empty() ? 0.0 : ticks.back()) + " Hz");
            }

            std::cout << "Results view: the EQ's response graph\n";
            {
                // The line must go through the right pixels: at each frequency, the measured value where the axes put it.
                Plot plot;
                plot.setSize (900, 450);
                plots::response (plot, eq48);
                const auto image = plot.createComponentSnapshot (plot.getLocalBounds(), false, 1.0f);
                const juce::Colour line (0xffff9933);

                const auto lineNear = [&image, line] (float x, float y)
                {
                    for (int dx = -2; dx <= 2; ++dx)
                        for (int dy = -2; dy <= 2; ++dy)
                        {
                            const auto c = image.getPixelAt (juce::roundToInt (x) + dx, juce::roundToInt (y) + dy);

                            if (std::abs (c.getRed() - line.getRed()) + std::abs (c.getGreen() - line.getGreen())
                                    + std::abs (c.getBlue() - line.getBlue()) < 60)
                                return true;
                        }

                    return false;
                };

                juce::String found;
                auto allOnLine = true, noneOffLine = true;

                for (const auto hz : { 50.0, 100.0, 1000.0, 5000.0 })
                {
                    const auto x = plot.xFor (hz), y = plot.yFor (responseAt (eq48, hz));
                    const auto on = lineNear (x, y), below = lineNear (x, y + 25.0f);
                    allOnLine = allOnLine && on;
                    noneOffLine = noneOffLine && ! below;
                    found << juce::String (hz, 0) << " Hz at (" << juce::roundToInt (x) << ", " << juce::roundToInt (y) << ")"
                          << (on ? "" : " NOT ON THE LINE") << (below ? " ALSO 25 BELOW" : "") << "  ";
                }

                const auto ok = allOnLine && noneOffLine;
                check (ok, "the line is drawn at the measured values: " + found + "and not 25 pixels below them");

                // The axes themselves, from the plot area alone: top of the range at the top edge, louder is higher,
                // and 1 kHz on the log axis at log (1000 / 20) / log (top / 20) of the width.
                const auto area = plot.plotArea();
                const auto x1k = area.getX() + area.getWidth() * (float) (std::log (1000.0 / 20.0) / std::log (plot.xMax / 20.0));
                check (std::abs (plot.yFor (plot.yMax) - area.getY()) < 0.01f && std::abs (plot.yFor (plot.yMin) - area.getBottom()) < 0.01f
                           && std::abs (plot.xFor (20.0) - area.getX()) < 0.01f && std::abs (plot.xFor (1000.0) - x1k) < 0.01f,
                       "the axes: " + juce::String (plot.yMax, 0) + " dB at the top edge (y " + juce::String (plot.yFor (plot.yMax), 1)
                           + ", edge " + juce::String (area.getY(), 1) + "), 1 kHz at x " + juce::String (plot.xFor (1000.0), 1)
                           + " (expected " + juce::String (x1k, 1) + ")");

                if (! ok)
                {
                    const auto file = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("inspector-check-response.png");
                    file.deleteFile();
                    juce::FileOutputStream stream (file);
                    juce::PNGImageFormat().writeImageToStream (image, stream);
                    std::cout << "        (the picture: " << file.getFullPathName() << ")\n";
                }
            }

            std::cout << "Measure: Clip (clip (4 x input) at +-0.5)\n";
            setMode (*testFx, "Clip");
            play (inspector);
            const auto clip = inspector.measureNow ({}, nullptr);

            for (const auto hz : measure::levelSweepHz)
            {
                const auto* sweep = findSweep (clip, hz);

                if (sweep == nullptr)
                    continue;

                double worstGain = 0.0, worstThd = 0.0, worstHarmonic = 0.0;

                for (const auto& p : sweep->points)
                {
                    const auto e = exactClip (hz, p.inDb, rate);
                    worstGain = std::max (worstGain, std::abs (p.gainDb - e.gainDb));
                    worstThd = std::max (worstThd, std::abs (p.thdPercent - e.thdPercent) / std::max (e.thdPercent, 1.0));

                    for (size_t k = 0; k < p.harmonicsDb.size() && k < e.harmonicsDb.size(); ++k)
                        if (e.harmonicsDb[k] > -60.0)  // the harmonics that are there
                            worstHarmonic = std::max (worstHarmonic, std::abs (p.harmonicsDb[k] - e.harmonicsDb[k]));
                }

                check (worstGain < 0.01 && worstThd < 0.01 && worstHarmonic < 0.05,
                       "level sweep at " + juce::String (hz, 0) + " Hz against the exact DFT, -60 to +6 dBFS: gain off by "
                           + juce::String (worstGain, 4) + " dB, THD by " + juce::String (100.0 * worstThd, 3)
                           + "%, harmonics above -60 dB by " + juce::String (worstHarmonic, 3)
                           + " dB (expected below 0.01 dB, 1%, 0.05 dB)");
            }

            if (const auto* sweep = findSweep (clip, 1000.0))
            {
                // The exact input level of the 1 dB compression, by bisection on the exact gain.
                const auto smallExact = exactClip (1000.0, -40.0, rate).gainDb;
                double low = -18.0, high = 0.0;

                for (int i = 0; i < 40; ++i)
                {
                    const auto mid = 0.5 * (low + high);
                    (exactClip (1000.0, mid, rate).gainDb > smallExact - 1.0 ? low : high) = mid;
                }

                check (std::abs (sweep->smallSignalGainDb - 12.0412) < 0.001,
                       "small-signal gain " + gainText (sweep->smallSignalGainDb) + " (expected +12.041 dB = 4x)");
                check (sweep->compressionInDb && std::abs (*sweep->compressionInDb - low) < 0.1,
                       "1 dB compression at " + (sweep->compressionInDb ? juce::String (*sweep->compressionInDb, 2) : juce::String ("none"))
                           + " dBFS in (exact " + juce::String (low, 2) + "; the sweep has 1 dB steps)");

                const auto dbs = measure::levelSweepDbs();
                const auto& top = sweep->points[(size_t) std::distance (dbs.begin(), std::find (dbs.begin(), dbs.end(), 0.0))];
                check (top.evenOddDb < -60.0, "at 0 dBFS the even harmonics are missing (symmetric clipping): even-odd "
                                                  + juce::String (top.evenOddDb, 1) + " dB (expected below -60)");
            }

            float worstCurve = 0.0f;

            for (size_t i = 0; i < clip.curveIn.size(); ++i)
                worstCurve = std::max (worstCurve, std::abs (clip.curveOut[i] - juce::jlimit (-0.5f, 0.5f, 4.0f * clip.curveIn[i])));

            check (! clip.curveIn.empty() && worstCurve == 0.0f && ! clip.isLoop(),
                   "input-to-output curve is exactly clip (4 x in): biggest difference " + dB (worstCurve)
                       + ", a line (gap " + juce::String (100.0 * clip.loopWidth, 3) + "%)");

            const auto again = inspector.measureNow ({}, nullptr);
            check (sameResults (clip, again), "measuring again gives exactly the same numbers");

            check (clip.clipsEnoughToSplit() && ! clip.hasEqBeforeClipping(),
                   "Clip alone, sweeps from -40 to 0 dBFS: gain drops " + juce::String (clip.loudCompressionDb, 2)
                       + " dB, shape changes " + juce::String (clip.eqChangeDb, 3)
                       + " dB: \"any EQ is after the clipping\" (expected at least 3, below 1)");

            std::cout << "Measure: white noise response and coherence\n";
            {
                // EQ alone: a filter, so the noise response is the filter and the coherence is 1.
                double worstEq = 0.0, lowestEqCoherence = 1.0, worstEqAt = 0.0;

                for (const auto& n : eq48.noiseResponses)
                    for (size_t i = 0; i < eq48.responseHz.size(); ++i)
                        if (eq48.responseHz[i] >= 100.0 && eq48.responseHz[i] <= 15000.0)
                        {
                            const auto miss = std::abs (n.db[i] - testFxEqDb (eq48.responseHz[i], rate));

                            if (miss > worstEq)
                            {
                                worstEq = miss;
                                worstEqAt = eq48.responseHz[i];
                            }

                            lowestEqCoherence = std::min (lowestEqCoherence, n.coherence[i]);
                        }

                check (eq48.noiseResponses.size() == 2 && worstEq < 0.1 && lowestEqCoherence > 0.999,
                       "EQ: noise responses (-40 and 0 dBFS) off the exact filter by at most " + juce::String (worstEq, 3)
                           + " dB (at " + juce::String (worstEqAt, 0) + " Hz), coherence at least " + juce::String (lowestEqCoherence, 5)
                           + ", 100 Hz to 15 kHz (expected below 0.1 and above 0.999)");

                // Clip: for uniform noise up to +-A through clip (4 x) at +-0.5, the best straight line has the gain
                // E[x f(x)] / E[x^2], and coherence g^2 E[x^2] / E[f(x)^2], the same at every frequency (the clip has no
                // memory). Worked out exactly here (the integrals in closed form). Single points scatter: at coherence
                // 0.81 a fifth of the output looks like noise to the straight line, and the narrow low bands hold few
                // bins (1.07 dB at worst; the same every run, the noise has a fixed seed).
                const auto expectFor = [] (double peak)
                {
                    const auto c = std::min (peak, 0.125);  // where the clip starts (4 x = 0.5), or the peak if it never clips
                    const auto exf = (4.0 * c * c * c / 3.0 + 0.25 * (peak * peak - c * c)) / peak;
                    const auto eff = (16.0 * c * c * c / 3.0 + 0.25 * (peak - c)) / peak;
                    const auto exx = peak * peak / 3.0;
                    const auto g = exf / exx;
                    return std::pair { 20.0 * std::log10 (g), g * g * exx / eff };
                };

                juce::String text;
                auto ok = clip.noiseResponses.size() == 2;

                for (const auto& n : clip.noiseResponses)
                {
                    double sum = 0.0, coherenceSum = 0.0, worst = 0.0;
                    int count = 0;
                    const auto [expectedDb, expectedCoherence] = expectFor (std::pow (10.0, n.levelDb / 20.0));

                    for (size_t i = 0; i < clip.responseHz.size(); ++i)
                        if (clip.responseHz[i] >= 200.0 && clip.responseHz[i] <= 15000.0)
                        {
                            sum += n.db[i];
                            coherenceSum += n.coherence[i];
                            worst = std::max (worst, std::abs (n.db[i] - expectedDb));
                            ++count;
                        }

                    const auto mean = sum / std::max (1, count), meanCoherence = coherenceSum / std::max (1, count);
                    ok = ok && std::abs (mean - expectedDb) < 0.05 && worst < 1.5 && std::abs (meanCoherence - expectedCoherence) < 0.01;
                    text << juce::String (n.levelDb, 0) << " dBFS: " << juce::String (mean, 3) << " dB (exact "
                         << juce::String (expectedDb, 3) << ", worst point " << juce::String (worst, 2) << " off), coherence "
                         << juce::String (meanCoherence, 4) << " (exact " << juce::String (expectedCoherence, 4) << ")  ";
                }

                check (ok, "Clip, white noise, 200 Hz to 15 kHz: " + text
                               + "(expected the mean within 0.05 dB, every point within 1.5 dB, coherence within 0.01)");
            }

            std::cout << "Measure: EQ clip EQ (that EQ, clip (4 x), low-pass 3 kHz): where is the EQ?\n";
            setMode (*testFx, "EQ clip EQ");
            play (inspector);
            const auto split = inspector.measureNow ({}, nullptr);
            {
                // The truth: before = Test FX's EQ (0 dB at 1 kHz), after = the 3 kHz low-pass with the rest of the
                // small-signal gain (4 x and the EQ's own gain at 1 kHz), so before + after = the small-signal response.
                using Coefficients = juce::dsp::IIR::Coefficients<double>;
                const auto lowPass = Coefficients::makeLowPass (rate, 3000.0, 0.7071);
                double worstBefore = 0.0, worstAfter = 0.0, beforeAt = 0.0, afterAt = 0.0;

                for (size_t i = 0; i < split.responseHz.size(); ++i)
                {
                    const auto hz = split.responseHz[i];

                    if (hz < 100.0 || hz > 3000.0)
                        continue;

                    const auto trueBefore = testFxEqDb (hz, rate) - testFxEqDb (1000.0, rate);
                    const auto trueAfter = 20.0 * std::log10 (lowPass->getMagnitudeForFrequency (hz, rate) * 4.0)
                                         + testFxEqDb (1000.0, rate);

                    if (std::abs (split.preEqDb[i] - trueBefore) > worstBefore)
                    {
                        worstBefore = std::abs (split.preEqDb[i] - trueBefore);
                        beforeAt = hz;
                    }

                    if (std::abs (split.postEqDb[i] - trueAfter) > worstAfter)
                    {
                        worstAfter = std::abs (split.postEqDb[i] - trueAfter);
                        afterAt = hz;
                    }
                }

                // Its 3 kHz low-pass spreads the click: the peak comes 3 samples late, the start does not.
                check (split.measuredLatency == 0 && split.reportedLatency == 0,
                       "latency: " + juce::String (split.measuredLatency) + " samples measured, " + juce::String (split.reportedLatency)
                           + " reported (expected 0 and 0: the filters move the click's peak, not its start)");

                check (split.hasEqBeforeClipping(),
                       "gain drops " + juce::String (split.loudCompressionDb, 1) + " dB, shape changes "
                           + juce::String (split.eqChangeDb, 1) + " dB: \"there is EQ before the clipping\"");

                // The guess is off where the clipping is not hard enough (the describing function is not yet 4 / pi r)
                // and by aliasing. With each point the energy of its own 1/48 octave: at most 0.10 dB here (it was
                // 0.27 dB at 2.5 kHz reading only the nearest bins).
                check (worstBefore < 0.2 && worstAfter < 0.2,
                       "the guess from 100 Hz to 3 kHz: before off by at most " + juce::String (worstBefore, 2) + " dB (at "
                           + juce::String (beforeAt, 0) + " Hz), after by " + juce::String (worstAfter, 2) + " dB (at "
                           + juce::String (afterAt, 0) + " Hz) (expected below 0.2); at 200 Hz before "
                           + juce::String (valueNear (split.responseHz, split.preEqDb, 200.0), 2) + " dB (true "
                           + juce::String (testFxEqDb (200.0, rate) - testFxEqDb (1000.0, rate), 2) + ")");
            }

            std::cout << "Model: EQ before -> clipping curve -> EQ after\n";
            {
                // The truth: Clip is clip (4 x) at +-0.5, so it clips at an input peak of 0.125 (-18.06 dBFS). In EQ
                // clip EQ the EQ before lifts 1 kHz first, so a 1 kHz input clips that much lower.
                const auto clipAloneDb = 20.0 * std::log10 (0.5 / 4.0);
                const auto clipAfterEqDb = clipAloneDb - testFxEqDb (1000.0, rate);

                for (const auto* m : { &clip, &split })
                {
                    const auto& f = m->model;
                    const auto expected = m == &clip ? clipAloneDb : clipAfterEqDb;
                    const auto clipDb = 20.0 * std::log10 (f.curve.clip);
                    const auto asymmetryDb = 20.0 * std::log10 (f.curve.asymmetry);
                    check (f.found && f.clips && std::abs (clipDb - expected) < 0.2 && f.curve.knee >= 12.0
                               && std::abs (asymmetryDb) < 0.2,
                           juce::String (m == &clip ? "Clip" : "EQ clip EQ") + ": the curve clips at " + juce::String (clipDb, 2)
                               + " dBFS (true " + juce::String (expected, 2) + "), knee " + juce::String (f.curve.knee, 1)
                               + " (expected 12 or more: hard), + side " + juce::String (asymmetryDb, 2)
                               + " dB higher (expected 0)");
                    // The worst response miss is at the low end, where even the loudest sweep does not clip hard
                    // and the EQ split goes flat; the worst THD miss at the clip point, where THD jumps.
                    check (f.responseRmsDb < 0.2 && std::abs (f.responseWorstDb) < 1.0 && f.gainRmsDb < 0.2
                               && std::abs (f.gainWorstDb) < 0.3 && std::abs (f.thdWorstDb) < 6.0,
                           "  the model against the measurements (expected RMS below 0.2 dB, worst below 1 dB, 0.3 dB, 6 dB): responses RMS " + juce::String (f.responseRmsDb, 3)
                               + " dB, worst " + juce::String (f.responseWorstDb, 2) + " dB (" + juce::String (f.responseWorstHz, 0)
                               + " Hz, " + juce::String (f.responseWorstLevelDb, 0) + " dBFS); level sweeps RMS "
                               + juce::String (f.gainRmsDb, 3) + " dB, worst " + juce::String (f.gainWorstDb, 2) + " dB ("
                               + juce::String (f.gainWorstHz, 0) + " Hz, " + juce::String (f.gainWorstInDb, 0)
                               + " dBFS); THD worst " + juce::String (f.thdWorstDb, 1) + " dB ("
                               + juce::String (f.thdWorstHz, 0) + " Hz, " + juce::String (f.thdWorstInDb, 0) + " dBFS)");
                }

                check (eq48.model.found && ! eq48.model.clips,
                       "EQ alone: the curve does not clip at the measured levels (clip level "
                           + juce::String (20.0 * std::log10 (eq48.model.curve.clip), 1) + " dBFS); responses RMS "
                           + juce::String (eq48.model.responseRmsDb, 3) + " dB");
            }

            std::cout << "A/B: EQ clip EQ (A) with EQ alone held as B\n";
            {
                ResultsView view;
                view.setSize (1000, 500);
                view.setResults (std::make_shared<const measure::Results> (split));
                view.setHeld (std::make_shared<const measure::Results> (eq48));
                auto& plot = view.getResponsePlot();
                plot.setSize (900, 450);
                view.setResults (std::make_shared<const measure::Results> (split));  // again, at this size

                const Plot::Series* a = nullptr;
                const Plot::Series* b = nullptr;

                for (const auto& s : plot.series)
                    (s.dashed ? b : a) = &s;

                auto sameAsB = b != nullptr && b->points.size() == eq48.responseDb.size() && b->colour.getAlpha() < 200;

                for (size_t i = 0; sameAsB && i < b->points.size(); ++i)
                    sameAsB = b->points[i].y == eq48.responseDb[i];

                const auto lo = std::min (*std::min_element (split.responseDb.begin(), split.responseDb.end()),
                                          *std::min_element (eq48.responseDb.begin(), eq48.responseDb.end()));
                const auto hi = std::max (*std::max_element (split.responseDb.begin(), split.responseDb.end()),
                                          *std::max_element (eq48.responseDb.begin(), eq48.responseDb.end()));
                check (plot.series.size() == 2 && a != nullptr && sameAsB && plot.yMin <= lo && plot.yMax >= hi
                           && plot.note.contains ("B = Inspector Test FX"),
                       "the response graph holds A (solid) and B (dashed, dimmer: alpha " + juce::String (b != nullptr ? b->colour.getAlpha() : 0)
                           + ", B's own numbers), axes " + juce::String (plot.yMin, 0) + " to " + juce::String (plot.yMax, 0)
                           + " dB hold both (" + juce::String (lo, 1) + " to " + juce::String (hi, 1) + ")");

                // B's dimmer colour (half over the plot's background) where the axes put B's values; dashes have gaps,
                // so look 6 pixels to each side. A's line must still be there too.
                const auto image = plot.createComponentSnapshot (plot.getLocalBounds(), false, 1.0f);
                const auto colourNear = [&image] (float x, float y, juce::Colour c, int across)
                {
                    for (int dx = -across; dx <= across; ++dx)
                        for (int dy = -2; dy <= 2; ++dy)
                        {
                            const auto p = image.getPixelAt (juce::roundToInt (x) + dx, juce::roundToInt (y) + dy);

                            if (std::abs (p.getRed() - c.getRed()) + std::abs (p.getGreen() - c.getGreen())
                                    + std::abs (p.getBlue() - c.getBlue()) < 30)
                                return true;
                        }

                    return false;
                };

                const auto dim = Plot::panel.interpolatedWith (juce::Colour (0xffff9933), 0.5f);
                juce::String missed;

                for (const auto hz : { 50.0, 100.0, 200.0, 500.0, 2000.0, 5000.0 })
                {
                    if (! colourNear (plot.xFor (hz), plot.yFor (responseAt (eq48, hz)), dim, 6))
                        missed << " B at " << juce::String (hz, 0) << " Hz";

                    if (! colourNear (plot.xFor (hz), plot.yFor (responseAt (split, hz)), juce::Colour (0xffff9933), 2))
                        missed << " A at " << juce::String (hz, 0) << " Hz";
                }

                check (missed.isEmpty(), "both lines are drawn where the axes put them, 50 Hz to 5 kHz" + (missed.isEmpty() ? juce::String() : ": missing" + missed));

                const auto text = view.getNumbersText();
                check (text.contains ("B (held") && text.fromFirstOccurrenceOf ("B (held", false, false).contains (eq48.summary().upToFirstOccurrenceOf ("\n", false, false))
                           && text.fromFirstOccurrenceOf ("B (held", false, false).contains ("Model:"),
                       "the Numbers tab has B's numbers after A's");

                // A - B: one line, A's response minus B's at every point (the same points here), on an axis around it.
                view.setDifference (true);
                auto exactDifference = plot.series.size() == 1 && plot.series[0].points.size() == split.responseDb.size();
                auto lowest = 1e30, highest = -1e30;

                for (size_t i = 0; exactDifference && i < plot.series[0].points.size(); ++i)
                {
                    const auto expected = split.responseDb[i] - eq48.responseDb[i];
                    exactDifference = std::abs (plot.series[0].points[i].y - expected) < 1e-9;
                    lowest = std::min (lowest, expected);
                    highest = std::max (highest, expected);
                }

                check (exactDifference && plot.title.startsWith ("A - B") && plot.yMin <= lowest && plot.yMax >= highest,
                       "Show A - B: the response graph is A minus B at every point, " + juce::String (lowest, 1) + " to "
                           + juce::String (highest, 1) + " dB, inside the axis " + juce::String (plot.yMin, 1) + " to "
                           + juce::String (plot.yMax, 1));

                // Between B's points: B goes from (0, 0) to (4, 8), A is 10 at 1, 2 and 3: A - B is 8, 6, 4.
                Plot plotA, plotB;
                plotA.series.push_back ({ {}, juce::Colours::orange, { { 1.0, 10.0 }, { 2.0, 10.0 }, { 3.0, 10.0 } } });
                plotB.series.push_back ({ {}, juce::Colours::orange, { { 0.0, 0.0 }, { 4.0, 8.0 } } });
                plots::difference (plotA, plotB, "test");
                const auto& d = plotA.series[0].points;
                check (d.size() == 3 && d[0].y == 8.0 && d[1].y == 6.0 && d[2].y == 4.0,
                       "A - B reads B between its points: " + juce::String (d[0].y) + ", " + juce::String (d[1].y) + ", "
                           + juce::String (d[2].y) + " (expected 8, 6, 4)");

                view.setDifference (false);
                check (plot.series.size() == 2, "Show A - B off: B is back under A (" + juce::String ((int) plot.series.size()) + " lines)");

                view.setHeld (nullptr);
                check (plot.series.size() == 1 && ! plot.series[0].dashed && ! plot.note.contains ("B ="),
                       "Clear B: only A is left (" + juce::String ((int) plot.series.size()) + " line)");

                // The axes widen on A's tick step when B goes beyond them (here a linear axis, both ways).
                Plot wide, other;
                wide.xMin = 0.0; wide.xMax = 10.0; wide.xTicks = { 0.0, 2.0, 4.0, 6.0, 8.0, 10.0 };
                wide.yMin = 0.0; wide.yMax = 10.0; wide.yTicks = wide.xTicks;
                other.xMin = -3.0; other.xMax = 5.0; other.yMin = 1.0; other.yMax = 13.0;
                plots::overlay (wide, other, "test");
                check (wide.xMin == -4.0 && wide.xMax == 10.0 && wide.yMin == 0.0 && wide.yMax == 14.0 && wide.yTicks.front() == 0.0
                           && wide.yTicks.back() == 14.0 && wide.yTicks.size() == 8,
                       "axes widen to hold B on A's 2-unit ticks: x " + juce::String (wide.xMin) + " to " + juce::String (wide.xMax)
                           + ", y " + juce::String (wide.yMin) + " to " + juce::String (wide.yMax) + " (expected -4 to 10, 0 to 14)");
            }

            std::cout << "Measure: memory\n";
            for (const auto* m : std::initializer_list<const measure::Results*> { &eq48, &clip })
                check (! m->attackMs && ! m->releaseMs && ! m->recoveryMs && ! m->gateClosedAtDb
                           && std::abs (m->stepUpSettledDb - m->stepUpInstantDb) < 0.05,
                       juce::String (m == &clip ? "Clip" : "EQ") + ": the step changes the gain at once ("
                           + juce::String (m->stepUpInstantDb, 2) + " dB) and it stays (" + juce::String (m->stepUpSettledDb, 2)
                           + " dB): no attack, release, change after loud, or gate");

            std::cout << "Measure: aliasing sweep (a sine at 0 dBFS every 100 Hz)\n";
            {
                const auto& sweep = clip.aliasingSweep;
                const auto at = [&sweep] (double hz)
                {
                    for (size_t i = 0; i < sweep.inHz.size(); ++i)
                        if (std::abs (sweep.inHz[i] - hz) < 1.0)
                            return i;

                    return (size_t) 0;
                };

                // A tone whose period is a whole number of samples (48000 / 3000 = 16 ...) repeats exactly, so even a hard
                // clip's aliases land on its own harmonics; 4600 and 5800 Hz do not repeat that way.
                juce::String text;
                auto dividesOk = true, othersOk = true;

                for (const auto hz : { 3000.0, 4000.0, 4800.0, 6000.0 })
                {
                    const auto db = sweep.notHarmonicsDb[at (hz)];
                    dividesOk = dividesOk && db < -80.0;
                    text << juce::String (hz, 0) << " Hz " << juce::String (db, 1) << ", ";
                }

                for (const auto hz : { 4600.0, 5800.0 })
                {
                    const auto db = sweep.notHarmonicsDb[at (hz)];
                    othersOk = othersOk && db > -40.0;
                    text << juce::String (hz, 0) << " Hz " << juce::String (db, 1) << ", ";
                }

                check (sweep.inHz.size() == 200 && sweep.inHz.front() == 100.0 && sweep.inHz.back() == 20000.0 && dividesOk && othersOk,
                       "Clip: " + juce::String ((int) sweep.inHz.size()) + " tones; not harmonics: " + text
                           + "dB (expected below -80 where 48000 / f is whole, above -40 at 4600 and 5800)");

                // At 4600 Hz, harmonic 11 (50.6 kHz) folds back to 48 - 50.6 = 2.6 kHz. Every alias of 4600 Hz lands on
                // a multiple of 200 Hz (both divide by 200), so 2.7 kHz stays dark.
                const auto& db = sweep.spectraDb[at (4600.0)];
                const auto bin = [&sweep] (double hz) { return (size_t) std::lround (hz / sweep.binHz); };
                const auto levelAround = [&] (double hz)
                {
                    auto loudest = -200.0f;

                    for (auto b = bin (hz) - 2; b <= bin (hz) + 2; ++b)
                        loudest = std::max (loudest, db[b]);

                    return (double) loudest;
                };

                const auto alias = levelAround (2600.0), empty = levelAround (2700.0), itself = levelAround (4600.0);
                check (alias > -40.0 && empty < -85.0 && itself > -1.5 && itself < 0.1,
                       "Clip at 4600 Hz, against its own fundamental (" + juce::String (itself, 2)
                           + " dB, between bins): the 11th harmonic folded back to 2600 Hz at " + juce::String (alias, 1)
                           + " dB, 2700 Hz " + juce::String (empty, 1) + " dB (expected -1.5 to 0, above -40, below -85)");

                auto worstLinear = -200.0;

                for (const auto v : eq48.aliasingSweep.notHarmonicsDb)
                    worstLinear = std::max (worstLinear, v);

                check (! eq48.aliasingSweep.inHz.empty() && worstLinear < -80.0,
                       "EQ alone (no clipping): not harmonics at most " + juce::String (worstLinear, 1)
                           + " dB over the whole sweep (expected below -80)");

                // The spectrogram: bright where (4600 Hz in, 2600 Hz out) is, dark at (4800 Hz in, 2600 Hz out), as the
                // axes put them; and the axes on their own (half the rate at the top, 10 kHz in at its share of the width).
                Plot plot;
                plot.setSize (900, 450);
                plots::aliasingMap (plot, clip);
                const auto image = plot.createComponentSnapshot (plot.getLocalBounds(), false, 1.0f);
                const auto brightness = [&image] (juce::Point<float> p)
                { return image.getPixelAt (juce::roundToInt (p.x), juce::roundToInt (p.y)).getBrightness(); };
                const auto bright = brightness ({ plot.xFor (4600.0), plot.yFor (2600.0) });
                const auto dark = brightness ({ plot.xFor (4800.0), plot.yFor (2600.0) });
                const auto area = plot.plotArea();
                check (bright > 0.6f && dark < 0.3f && plot.yMax == 24000.0
                           && std::abs (plot.xFor (10000.0) - (area.getX() + area.getWidth() * (float) ((10000.0 - 50.0) / (20050.0 - 50.0)))) < 0.01f,
                       "the spectrogram: brightness " + juce::String (bright, 2) + " at 4600 Hz in / 2600 Hz out, "
                           + juce::String (dark, 2) + " at 4800 / 2600 (expected above 0.6 and below 0.3); top "
                           + juce::String (plot.yMax, 0) + " Hz (expected 24000)");
            }

            std::cout << "Measure: intermodulation, aliasing, noise, harmonics by frequency\n";
            {
                // One whole period of Test FX's clip on a sampled signal, as amplitudes at multiples of `gridHz`
                // (exact DFT; aliasing included).
                const auto exactLines = [] (const std::function<double (int)>& signal, int period)
                {
                    std::vector<double> lines ((size_t) period / 2 + 1);

                    for (size_t k = 0; k < lines.size(); ++k)
                    {
                        std::complex<double> sum;

                        for (int i = 0; i < period; ++i)
                            sum += (double) juce::jlimit (-0.5f, 0.5f, 4.0f * (float) signal (i))
                                 * std::polar (1.0, -juce::MathConstants<double>::twoPi * (double) k * i / period);

                        lines[k] = 2.0 * std::abs (sum) / period;
                    }

                    return lines;
                };

                // Intermodulation at 0 dBFS: 1 kHz + 1.2 kHz repeat every 240 samples (200 Hz).
                const auto f1 = measure::intermodHz1, f2 = measure::intermodHz2;
                const auto twoTones = exactLines ([=] (int i)
                {
                    return (float) (0.5 * (std::sin (juce::MathConstants<double>::twoPi * f1 * i / rate)
                                           + std::sin (juce::MathConstants<double>::twoPi * f2 * i / rate)));
                }, 240);
                const auto line = [&twoTones] (double hz) { return twoTones[(size_t) juce::roundToInt (hz / 200.0)]; };
                double products = 0.0;
                std::vector<int> done;

                for (int m = -5; m <= 5; ++m)
                    for (int k = -5; k <= 5; ++k)
                    {
                        const auto hz = m * f1 + k * f2;

                        if (m != 0 && k != 0 && std::abs (m) + std::abs (k) <= 5 && hz >= 20.0 && hz <= 20000.0
                            && std::find (done.begin(), done.end(), juce::roundToInt (hz)) == done.end())
                        {
                            done.push_back (juce::roundToInt (hz));
                            products += line (hz) * line (hz);
                        }
                    }

                const auto exactImd = 100.0 * std::sqrt (products / (line (f1) * line (f1) + line (f2) * line (f2)));
                const auto exactLow = 20.0 * std::log10 (line (2.0 * f1 - f2) / (0.5 * (line (f1) + line (f2))));
                const auto& im = clip.intermod.back();
                check (im.levelDb == 0.0 && std::abs (im.imdPercent - exactImd) < 0.01 * exactImd && std::abs (im.lowDb - exactLow) < 0.05,
                       "Clip, two tones at 0 dBFS: IMD " + juce::String (im.imdPercent, 2) + "%, 800 Hz (2f1-f2) "
                           + juce::String (im.lowDb, 2) + " dB (exact DFT: " + juce::String (exactImd, 2) + "% and "
                           + juce::String (exactLow, 2) + " dB)");

                // Aliasing: 5 kHz at 48 kHz repeats every 48 samples (5 cycles): lines every 1 kHz.
                const auto loud = exactLines ([] (int i)
                { return (float) std::sin (juce::MathConstants<double>::twoPi * measure::aliasingHz * i / rate); }, 48);
                double aliases = 0.0;
                int strongest = 1;

                for (int k = 1; k <= 20; ++k)
                    if (k % 5 != 0)
                    {
                        aliases += loud[(size_t) k] * loud[(size_t) k];

                        if (strongest % 5 == 0 || loud[(size_t) k] > loud[(size_t) strongest])
                            strongest = k;
                    }

                const auto exactAliasing = 10.0 * std::log10 (aliases / (loud[5] * loud[5]));
                check (std::abs (clip.aliasingDb - exactAliasing) < 0.1 && juce::roundToInt (clip.aliasingPeakHz / 1000.0) == strongest,
                       "Clip, 5 kHz at 0 dBFS: not harmonics " + juce::String (clip.aliasingDb, 2) + " dB, the strongest at "
                           + juce::String (juce::roundToInt (clip.aliasingPeakHz)) + " Hz (exact DFT: "
                           + juce::String (exactAliasing, 2) + " dB, at " + juce::String (strongest * 1000) + " Hz)");

                // SMPTE IMD: 60 Hz and 7 kHz both repeat every 2400 samples at 48 kHz (a 20 Hz grid), so the exact DFT
                // of one sampled period of clip (4 x (0.8 sin 60 + 0.2 sin 7000)) is the expected answer.
                {
                    juce::String text;
                    auto ok = clip.smpte.size() == measure::intermodLevelsDb.size() && ! eq48.smpte.empty();

                    for (const auto& m : clip.smpte)
                    {
                        const auto amplitude = std::pow (10.0, m.levelDb / 20.0);
                        std::vector<float> y (2400);

                        for (int i = 0; i < 2400; ++i)
                        {
                            const auto x = (float) (amplitude * (0.8 * std::sin (juce::MathConstants<double>::twoPi * 60.0 * i / 48000.0)
                                                                 + 0.2 * std::sin (juce::MathConstants<double>::twoPi * 7000.0 * i / 48000.0)));
                            y[(size_t) i] = juce::jlimit (-0.5f, 0.5f, 4.0f * x);
                        }

                        const auto at = [&y] (double hz)
                        {
                            std::complex<double> sum;

                            for (int i = 0; i < 2400; ++i)
                                sum += (double) y[(size_t) i] * std::polar (1.0, -juce::MathConstants<double>::twoPi * hz * i / 48000.0);

                            return 2.0 * std::abs (sum) / 2400.0;
                        };

                        double sidebands = 0.0;

                        for (int k = 1; k <= 10; ++k)
                            sidebands += std::pow (at (7000.0 - 60.0 * k), 2.0) + std::pow (at (7000.0 + 60.0 * k), 2.0);

                        const auto exact = 100.0 * std::sqrt (sidebands) / at (7000.0);
                        ok = ok && std::abs (m.imdPercent - exact) < 0.01 * exact + 0.001;
                        text << juce::String (m.levelDb, 0) << " dBFS: " << juce::String (m.imdPercent, 3) << "% (exact "
                             << juce::String (exact, 3) << ")  ";
                    }

                    ok = ok && eq48.smpte.back().imdPercent < 0.001;
                    check (ok, "Clip, SMPTE IMD (60 Hz + 7 kHz, 4:1): " + text + "; EQ alone "
                                   + juce::String (eq48.smpte.empty() ? -1.0 : eq48.smpte.back().imdPercent, 5)
                                   + "% (expected within 1%, and below 0.001%)");
                }

                // Harmonics by frequency from the 0 dBFS sweep, against the level sweep's exact H3 at 1 kHz.
                const auto& h = clip.harmonicResponses.back();
                const auto h3 = valueNear (h.orders[1].hz, h.orders[1].db, 1000.0), h2 = valueNear (h.orders[0].hz, h.orders[0].db, 1000.0);
                const auto exactH3 = exactClip (1000.0, 0.0, rate).harmonicsDb[1];
                // No H2 in a symmetric clip, but this hard clip's aliasing and other harmonics leak into H2's window
                // at about -57 dB.
                check (h.levelDb == 0.0 && std::abs (h3 - exactH3) < 0.5 && h2 < -50.0,
                       "Clip, from the 0 dBFS sweep at 1 kHz: H3 " + juce::String (h3, 2) + " dB, H2 " + juce::String (h2, 1)
                           + " dB (the steady sine's exact H3 " + juce::String (exactH3, 2) + " dB; no H2: below -50)");

                // H4 to H7 too: H5 and H7 against the exact DFT; H4 and H6 are not there, so any level is leakage. THD
                // (H2 to H7) against the exact one. The sweep method reads a hard clip without oversampling a little
                // low at the high orders (aliasing leaks into the harmonic windows): H7 0.6 dB.
                {
                    const auto exact = exactClip (1000.0, 0.0, rate);
                    const auto at = [&h] (int k) { return valueNear (h.orders[(size_t) k - 2].hz, h.orders[(size_t) k - 2].db, 1000.0); };
                    double exactPower = 0.0;

                    for (int k = 2; k <= 7; ++k)
                        exactPower += std::pow (10.0, exact.harmonicsDb[(size_t) k - 2] / 10.0);

                    const auto thd = valueNear (h.thd.hz, h.thd.db, 1000.0), exactThd = 10.0 * std::log10 (exactPower);
                    check (h.orders.size() == 6 && std::abs (at (5) - exact.harmonicsDb[3]) < 1.0 && std::abs (at (7) - exact.harmonicsDb[5]) < 1.0
                               && at (4) < -40.0 && at (6) < -40.0 && std::abs (thd - exactThd) < 0.3,
                           "Clip, 0 dBFS sweep at 1 kHz: H5 " + juce::String (at (5), 2) + " (exact " + juce::String (exact.harmonicsDb[3], 2)
                               + "), H7 " + juce::String (at (7), 2) + " (exact " + juce::String (exact.harmonicsDb[5], 2) + "), H4 "
                               + juce::String (at (4), 1) + ", H6 " + juce::String (at (6), 1) + " dB, THD (H2-H7) " + juce::String (thd, 2)
                               + " dB (exact " + juce::String (exactThd, 2) + ") (expected within 1 dB, H4 and H6 below -40, THD within 0.3)");
                }

                // A linear plugin makes none of these.
                auto eqH = -200.0;

                for (const auto& response : eq48.harmonicResponses)
                    for (const auto& order : response.orders)
                        eqH = std::max (eqH, valueNear (order.hz, order.db, 1000.0));

                // "Not harmonics" can not go below about -88 dB: the window's side lobes (-92 dB each), added up.
                check (eq48.intermod.back().imdPercent < 0.001 && eq48.aliasingDb < -85.0 && eqH < -80.0 && eq48.noiseRmsDb <= -199.0,
                       "EQ: IMD " + juce::String (eq48.intermod.back().imdPercent, 5) + "%, not harmonics "
                           + juce::String (eq48.aliasingDb, 1) + " dB, H2 to H7 at most " + juce::String (eqH, 1)
                           + " dB, noise " + (eq48.noiseRmsDb <= -199.0 ? juce::String ("none") : juce::String (eq48.noiseRmsDb, 1))
                           + " (expected below 0.001%, -85 dB, -80 dB, none)");
            }

            setMode (*testFx, "Compressor");
            play (inspector);
            const auto comp = inspector.measureNow ({}, nullptr);
            {
                // -10 dBFS peak = power 0.05 = -13.01 dB RMS: 9.99 dB over the threshold, 3/4 of it taken off.
                const auto reduction = 0.75 * (10.0 * std::log10 (0.5 * 0.1) + 23.0);
                check (std::abs (comp.stepUpSettledDb + reduction) < 0.05,
                       "Compressor: at -10 dBFS the gain settles at " + juce::String (comp.stepUpSettledDb, 3) + " dB (expected "
                           + juce::String (-reduction, 3) + ")");
                // The release from 5 ms after the step down (reduction R e^(-0.005 / 0.2)) to 63% of the way to where it
                // is after 1 s (R e^(-0.97 / 0.2): not quite 0 yet), so a little under 200 ms.
                const auto atOnce = reduction * std::exp (-0.005 / 0.2), after1s = reduction * std::exp (-0.97 / 0.2);
                const auto release = 200.0 * std::log (atOnce / (atOnce - (1.0 - std::exp (-1.0)) * (atOnce - after1s)));
                check (comp.attackMs && std::abs (*comp.attackMs - 10.0) < 0.5 && comp.releaseMs
                           && std::abs (*comp.releaseMs - release) < 1.0,
                       "Compressor: attack " + (comp.attackMs ? juce::String (*comp.attackMs, 2) : juce::String ("none"))
                           + " ms, release " + (comp.releaseMs ? juce::String (*comp.releaseMs, 1) : juce::String ("none"))
                           + " ms (expected 10 and " + juce::String (release, 1) + ": time constants 10 and 200 ms)");
            }

            {
                // Settable dynamics: steps -50 -> 0 -> -50 dBFS for 0.3 / 0.8 / 1.5 s, level sweeps -80 to 0 dBFS.
                // At 0 dBFS peak (-3.01 dB RMS) the compressor takes 3/4 of the 19.99 dB over -23 off: 14.99 dB.
                measure::Settings dynamics;
                dynamics.stepLowDb = -50.0;
                dynamics.stepHighDb = 0.0;
                dynamics.stepLowSeconds = 0.3;
                dynamics.stepHighSeconds = 0.8;
                dynamics.stepBackSeconds = 1.5;
                dynamics.sweepFromDb = -80;
                dynamics.sweepToDb = 0;
                const auto custom = inspector.measureNow (dynamics, nullptr);
                const auto reduction = 0.75 * (10.0 * std::log10 (0.5) + 23.0);
                const auto atOnce = reduction * std::exp (-0.005 / 0.2), afterBack = reduction * std::exp (-(1.5 - 0.03) / 0.2);
                const auto release = 200.0 * std::log (atOnce / (atOnce - (1.0 - std::exp (-1.0)) * (atOnce - afterBack)));
                const auto* sweep = findSweep (custom, 1000.0);
                const auto top = sweep != nullptr && ! sweep->points.empty() ? sweep->points.back().gainDb - sweep->smallSignalGainDb : 0.0;
                Plot stepsPlot;
                plots::steps (stepsPlot, custom);
                check (std::abs (custom.stepUpSettledDb + reduction) < 0.05 && custom.attackMs && std::abs (*custom.attackMs - 10.0) < 0.5
                           && custom.releaseMs && std::abs (*custom.releaseMs - release) < 1.0 && sweep != nullptr
                           && sweep->points.size() == 81 && sweep->points.front().inDb == -80.0 && std::abs (top + reduction) < 0.1
                           && std::abs (stepsPlot.xMax - 2.6) < 1e-9 && custom.summary().contains ("Steps -50 -> 0 -> -50 dBFS"),
                       "Compressor, steps -50 -> 0 -> -50 dBFS (0.3 / 0.8 / 1.5 s): settles at " + juce::String (custom.stepUpSettledDb, 3)
                           + " dB, attack " + (custom.attackMs ? juce::String (*custom.attackMs, 2) : juce::String ("none"))
                           + " ms, release " + (custom.releaseMs ? juce::String (*custom.releaseMs, 1) : juce::String ("none"))
                           + " ms; level sweep -80 to 0 dBFS: " + juce::String (sweep != nullptr ? (int) sweep->points.size() : 0)
                           + " points, at 0 dBFS " + juce::String (top, 3) + " dB against small signals; steps graph "
                           + juce::String (stepsPlot.xMax, 1) + " s (expected " + juce::String (-reduction, 3) + ", 10, "
                           + juce::String (release, 1) + ", 81, " + juce::String (-reduction, 3) + ", 2.6 s)");
            }

            setMode (*testFx, "Gate");
            play (inspector);
            const auto gate = inspector.measureNow ({}, nullptr);
            // It opens at -60 dB RMS: a sine's peak is 3.0103 dB above its RMS, so at -56.9897 dBFS peak.
            const auto gateExpected = -60.0 + 10.0 * std::log10 (2.0);
            check (gate.gateClosedAtDb && *gate.gateClosedAtDb == -58.0 && gate.gateOpenAtDb && *gate.gateOpenAtDb == -56.0
                       && gate.gateThresholdDb && std::abs (*gate.gateThresholdDb - gateExpected) < 0.02
                       && gate.gateGainDb.front() < -60.0,
                   "Gate: closes below " + (gate.gateThresholdDb ? juce::String (*gate.gateThresholdDb, 3) : juce::String ("none"))
                       + " dBFS (between the 2 dB steps " + (gate.gateClosedAtDb ? juce::String (*gate.gateClosedAtDb, 0) : juce::String ("none"))
                       + " and " + (gate.gateOpenAtDb ? juce::String (*gate.gateOpenAtDb, 0) : juce::String ("none"))
                       + "); at -100 dBFS " + juce::String (gate.gateGainDb.front(), 1)
                       + " dB (expected " + juce::String (gateExpected, 3) + " within 0.02, -58, -56, below -60 dB)");

            setMode (*testFx, "Bias shift");
            play (inspector);
            const auto bias = inspector.measureNow ({}, nullptr);
            {
                // The bias after 1 s at 0 dBFS, and where it goes with the soft tone (-0.5 x RMS), with 100 ms.
                const auto soft = juce::Decibels::decibelsToGain (-30.0);
                const auto b0 = -0.5 * std::sqrt (0.5), bEnd = -0.5 * std::sqrt (0.5) * soft;
                const auto biasAt = [=] (double t) { return bEnd + (b0 - bEnd) * std::exp (-t / 0.1); };

                // The soft tone's gain through tanh (4 x + b) - tanh (b): its fundamental over one period, exactly.
                const auto gainAt = [soft] (double b)
                {
                    double sum = 0.0;

                    for (int i = 0; i < 1000; ++i)
                    {
                        const auto theta = juce::MathConstants<double>::twoPi * i / 1000.0;
                        sum += (std::tanh (4.0 * soft * std::sin (theta) + b) - std::tanh (b)) * std::sin (theta);
                    }

                    return 2.0 * sum / 1000.0 / soft;
                };

                const auto changeAt = [&] (double t) { return 20.0 * std::log10 (gainAt (biasAt (t)) / gainAt (bEnd)); };

                // Like Inspector: from 5 ms after the loud part to 63% of the way back to 0.
                const auto first = changeAt (0.005);
                auto t = 0.005;

                while (changeAt (t) < std::exp (-1.0) * first)
                    t += 0.00001;

                const auto expectedMs = 1000.0 * (t - 0.005);
                check (std::abs (bias.afterLoudChangeDb - first) < 0.05 && bias.recoveryMs
                           && std::abs (*bias.recoveryMs - expectedMs) < 1.0,
                       "Bias shift: a soft note right after loud playing: gain " + juce::String (bias.afterLoudChangeDb, 3)
                           + " dB, back with " + (bias.recoveryMs ? juce::String (*bias.recoveryMs, 1) + " ms" : juce::String ("none"))
                           + " (expected " + juce::String (first, 3) + " dB and " + juce::String (expectedMs, 1)
                           + " ms: the bias goes with 100 ms, the gain with about half that)");
                // Even and odd harmonics together: at a steady 0 dBFS the bias settles at b = -0.5 x RMS = -0.354, so the
                // curve is tanh (4 x + b) - tanh (b), whose harmonics at 1 kHz come from the DFT of one period. H6 and H7
                // are about as loud here, and only 0.12 s apart in the sweep: each must come through its own window.
                {
                    const auto b = -0.5 * std::sqrt (0.5);
                    std::complex<double> f[8];

                    for (int i = 0; i < 4800; ++i)
                    {
                        const auto theta = juce::MathConstants<double>::twoPi * i / 4800.0;
                        const auto y = std::tanh (4.0 * std::sin (theta) + b) - std::tanh (b);

                        for (int k = 1; k <= 7; ++k)
                            f[k] += y * std::polar (1.0, -k * theta);
                    }

                    const auto& h = bias.harmonicResponses.back();
                    juce::String text;
                    double worst = 0.0;

                    for (int k = 2; k <= 7; ++k)
                    {
                        const auto exact = 20.0 * std::log10 (std::abs (f[k]) / std::abs (f[1]));
                        const auto measured = valueNear (h.orders[(size_t) k - 2].hz, h.orders[(size_t) k - 2].db, 1000.0);
                        worst = std::max (worst, std::abs (measured - exact));
                        text << "H" << k << " " << juce::String (measured, 2) << " (" << juce::String (exact, 2) << ")  ";
                    }

                    check (worst < 1.0, "Bias shift, 0 dBFS sweep at 1 kHz: " + text + "dB, at most " + juce::String (worst, 2)
                                            + " dB off the steady curve's exact ones (expected below 1)");
                }

                check (bias.afterLoudThdPercent > 5.0 * bias.aloneThdPercent,
                       "Bias shift: the soft note's THD right after loud " + juce::String (bias.afterLoudThdPercent, 2)
                           + "%, alone " + juce::String (bias.aloneThdPercent, 3) + "% (expected over 5 times)");
            }

            // The model has no memory: on the compressor its error must show that. On the bias shift (tanh (4 x + b) -
            // tanh (b) with b below 0, so the + side reaches 1 - tanh (b) and the - side only -1 - tanh (b)) the curve
            // must come out soft and higher on the + side.
            check (comp.model.found && comp.model.responseRmsDb > 3.0,
                   "Compressor: the model (no memory) is far off: responses RMS " + juce::String (comp.model.responseRmsDb, 2)
                       + " dB (expected over 3)");
            const auto biasAsymmetryDb = 20.0 * std::log10 (bias.model.curve.asymmetry);
            check (bias.model.found && bias.model.clips && bias.model.curve.knee < 4.0 && biasAsymmetryDb > 1.0,
                   "Bias shift: the curve's knee " + juce::String (bias.model.curve.knee, 2) + " (expected soft, below 4: tanh is about 2.7), + side "
                       + juce::String (biasAsymmetryDb, 2) + " dB higher (expected over 1)");

            // Noise: Test FX adds white noise of -80 dB RMS.
            setMode (*testFx, "Gain");
            setParameter (*testFx, "Noise", 60.0f / 100.0f);  // -80 on -140..-40
            play (inspector);
            const auto noisy = inspector.measureNow ({}, nullptr);
            check (std::abs (noisy.noiseRmsDb + 80.0) < 0.1,
                   "Noise: silence in gives " + juce::String (noisy.noiseRmsDb, 2) + " dBFS RMS (Test FX adds -80.00)");
            setParameter (*testFx, "Noise", 0.0f);  // off
            play (inspector);

            // Stereo: Test FX's right output 6 dB down. Left 1, right g = 10^(-6/20) = 0.50119: mid (1 + g) / 2
            // (-2.492 dB), side (1 - g) / 2 (-12.062 dB).
            setParameter (*testFx, "Right gain", 18.0f / 48.0f);  // -6 dB on -24..+24
            play (inspector);
            const auto wide = inspector.measureNow ({}, nullptr);
            {
                const auto worst = [&wide] (const std::vector<double>& db, double expected)
                {
                    double miss = 0.0;

                    for (size_t i = 0; i < wide.responseHz.size() && i < db.size(); ++i)
                        if (wide.responseHz[i] >= 20.0 && wide.responseHz[i] <= 15000.0)
                            miss = std::max (miss, std::abs (db[i] - expected));

                    return db.empty() ? 99.0 : miss;
                };

                const auto g = std::pow (10.0, -6.0 / 20.0);
                const auto half = -6.0, mid = 20.0 * std::log10 ((1.0 + g) / 2.0), side = 20.0 * std::log10 ((1.0 - g) / 2.0);
                const auto l = worst (wide.responseDb, 0.0), rr = worst (wide.rightDb, half), m = worst (wide.midDb, mid),
                           sd = worst (wide.sideDb, side);
                check (wide.stereoOut && l < 0.01 && rr < 0.01 && m < 0.01 && sd < 0.01,
                       "Right gain -6 dB: left, right, mid, side off their exact 0, -6.000, " + juce::String (mid, 3) + ", "
                           + juce::String (side, 3) + " dB by at most "
                           + juce::String (l, 4) + ", " + juce::String (rr, 4) + ", " + juce::String (m, 4) + ", "
                           + juce::String (sd, 4) + " dB, 20 Hz to 15 kHz (expected below 0.01 each)");

                // The level sweeps in stereo too: at every level of every sweep, right, mid and side against left by
                // exactly the same amounts; and the Stereo tab's gain graph draws those numbers.
                double worstLevels = 0.0;
                size_t points = 0;

                for (const auto& sweep : wide.levelSweeps)
                    for (const auto& p : sweep.points)
                    {
                        worstLevels = std::max ({ worstLevels, std::abs (p.rightGainDb - p.gainDb - half),
                                                  std::abs (p.midGainDb - p.gainDb - mid), std::abs (p.sideGainDb - p.gainDb - side) });
                        ++points;
                    }

                Plot plot;
                plots::stereoLevels (plot, wide, true, false);
                const auto& oneK = wide.levelSweeps[1].points;
                const auto drawn = plot.series.size() == 2 && plot.series[1].points.size() == oneK.size()
                                   && plot.series[0].points.back().y == oneK.back().midGainDb
                                   && plot.series[1].points.back().y == oneK.back().sideGainDb;
                check (points == 3 * measure::levelSweepDbs().size() && worstLevels < 0.01 && drawn,
                       "Right gain -6 dB, level sweeps: right, mid and side against left off -6.000, " + juce::String (mid, 3)
                           + ", " + juce::String (side, 3) + " dB by at most " + juce::String (worstLevels, 4) + " dB over "
                           + juce::String ((int) points) + " points; the Stereo tab draws mid and side ("
                           + (drawn ? "yes" : "no") + ") (expected below 0.01, yes)");
            }

            setParameter (*testFx, "Right gain", 0.5f);  // 0 dB
            play (inspector);

            // CPU: Test FX waits 200 us in every block. The time per block must grow by that much at every block size
            // (against the same plugin without it, measured just before), and the share must be time / block time.
            setParameter (*testFx, "Work", 200.0f / 5000.0f);
            play (inspector);
            const auto busy = inspector.measureNow ({}, nullptr);
            setParameter (*testFx, "Work", 0.0f);
            play (inspector);
            {
                juce::String text;
                const auto sizes = measure::performanceSizes (512);
                auto ok = sizes == std::vector<int> { 32, 48, 64, 96, 128, 192, 256, 384, 512 }
                          && busy.performance.size() == sizes.size() && wide.performance.size() == sizes.size();

                for (size_t i = 0; ok && i < busy.performance.size(); ++i)
                {
                    const auto& b = busy.performance[i];
                    const auto extra = b.medianUs - wide.performance[i].medianUs;
                    const auto share = 100.0 * b.medianUs / (1e6 * b.blockSize / rate);
                    ok = ok && b.blockSize == sizes[i] && extra > 190.0 && extra < 240.0 && std::abs (b.percent - share) < 1e-9
                         && b.worstUs >= b.medianUs;
                    text << b.blockSize << ": +" << juce::String (extra, 1) << " us (" << juce::String (b.percent, 1) << "%)  ";
                }

                check (ok, "Work 200 us per block, blocks of 32, 48, 64 ... 512: " + text
                               + "(expected +190 to +240 us each, the share = median / block time, worst >= median)");
            }

            std::cout << "Save report (into a temporary folder)\n";
            {
                check (report::defaultParent().getFileName() == "Inspector reports" && ! report::defaultParent().isAChildOf (repo),
                       "reports go to " + report::defaultParent().getFullPathName() + ", outside the repo");

                const auto folder = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("inspector-check-report");
                folder.deleteRecursively();
                const auto error = report::save (split, folder);

                juce::StringArray missing;

                for (const auto* name : { "report.txt", "response.csv", "response by level.csv", "levels.csv", "curve.csv",
                                          "response.png", "response by level.png", "eq split.png", "gain.png", "thd.png",
                                          "curve.png", "harmonics 100 Hz 0 dBFS.png", "harmonics 1000 Hz 0 dBFS.png",
                                          "harmonics 3000 Hz 0 dBFS.png", "steps.csv", "after loud.csv", "gate.csv",
                                          "steps.png", "after loud.png", "gate.png", "harmonics by frequency.csv",
                                          "intermod.csv", "h2 to h7 by frequency.png", "thd by frequency.png",
                                          "thd by frequency.csv", "two tones 0 dBFS.png", "aliasing.png",
                                          "smpte imd.csv", "smpte imd 0 dBFS.png",
                                          "noise.png", "model.csv", "model levels.csv", "model curve.csv",
                                          "model curve.png", "model response.png", "model gain.png", "model thd.png",
                                          "phase.csv", "impulse.csv", "phase.png", "group delay.png", "impulse.png",
                                          "noise response.csv", "noise response 0 dBFS.png", "coherence.png",
                                          "aliasing sweep.csv", "aliasing map.png", "aliasing by frequency.png",
                                          "stereo.csv", "stereo left right.png", "stereo mid side.png", "cpu.csv", "cpu.png",
                                          customamp::presetFileName, customamp::irFileName })
                    if (folder.getChildFile (name).getSize() == 0)
                        missing.add (name);

                check (error.isEmpty() && missing.isEmpty(), "writes all 55 files" + (missing.isEmpty() ? juce::String()
                                                                                                         : ", missing: " + missing.joinIntoString (", "))
                                                                 + error);

                // The CSVs read back to the same numbers.
                juce::StringArray responseLines, levelLines;
                responseLines.addLines (folder.getChildFile ("response.csv").loadFileAsString().trim());
                levelLines.addLines (folder.getChildFile ("levels.csv").loadFileAsString().trim());
                double worst = 0.0;

                for (int i = 1; i < responseLines.size() && (size_t) i <= split.responseDb.size(); ++i)
                    worst = std::max (worst, std::abs (juce::StringArray::fromTokens (responseLines[i], ",", {})[1].getDoubleValue()
                                                       - split.responseDb[(size_t) i - 1]));

                const auto& point = split.levelSweeps[1].points.back();  // 1 kHz, +6 dBFS
                const auto row = juce::StringArray::fromTokens (levelLines[2 * (int) split.levelSweeps[1].points.size()], ",", {});
                check ((size_t) responseLines.size() == split.responseHz.size() + 1 && worst < 1e-5
                           && levelLines.size() == 1 + 3 * (int) measure::levelSweepDbs().size()
                           && std::abs (row[3].getDoubleValue() - point.gainDb) < 1e-5 && row[1].getDoubleValue() == 6.0,
                       "the CSVs hold the results: " + juce::String (responseLines.size() - 1) + " response points (off by at most "
                           + juce::String (worst, 7) + " dB), " + juce::String (levelLines.size() - 1)
                           + " level points; 1 kHz at +6 dBFS: gain " + row[3] + " dB");

                const auto picture = juce::ImageFileFormat::loadFrom (folder.getChildFile ("response.png"));
                check (picture.getWidth() == 900 && picture.getHeight() == 450,
                       "response.png is a picture of 900 x 450: " + juce::String (picture.getWidth()) + " x "
                           + juce::String (picture.getHeight()));
                check (folder.getChildFile ("report.txt").loadFileAsString().contains ("do not publish"),
                       "report.txt says not to publish it");

                std::cout << "The model as a custom-amp preset (EQ clip EQ)\n";
                {
                    const auto preset = customamp::make (split);

                    // The bands, worked out the way custom-amp does: its digital filters (the formulas of its
                    // Filters.cpp) at 8 x 48 kHz, as it runs them. Independent of Inspector's analog forms.
                    const auto digitalDb = [] (const customamp::Band& b, double hz)
                    {
                        const auto coreRate = 8.0 * 48000.0;
                        const auto pi = juce::MathConstants<double>::pi;
                        double b0 = 1.0, b1 = 0.0, b2 = 0.0, a1 = 0.0, a2 = 0.0;

                        if (b.kind == "highpass1" || b.kind == "lowpass1")
                        {
                            const auto k = std::tan (pi * b.freq / coreRate);
                            b0 = b.kind == "highpass1" ? 1 / (1 + k) : k / (1 + k);
                            b1 = b.kind == "highpass1" ? -1 / (1 + k) : k / (1 + k);
                            a1 = (k - 1) / (k + 1);
                        }
                        else
                        {
                            const auto w0 = 2 * pi * b.freq / coreRate, cosW = std::cos (w0), alpha = std::sin (w0) / (2 * b.q);
                            const auto a = std::pow (10.0, b.gainDb / 40), sq = 2 * std::sqrt (a) * alpha;
                            double n[3], d[3];

                            if (b.kind == "lowpass")
                            {
                                n[0] = (1 - cosW) / 2; n[1] = 1 - cosW; n[2] = (1 - cosW) / 2;
                                d[0] = 1 + alpha; d[1] = -2 * cosW; d[2] = 1 - alpha;
                            }
                            else if (b.kind == "highpass")
                            {
                                n[0] = (1 + cosW) / 2; n[1] = -(1 + cosW); n[2] = (1 + cosW) / 2;
                                d[0] = 1 + alpha; d[1] = -2 * cosW; d[2] = 1 - alpha;
                            }
                            else if (b.kind == "peak")
                            {
                                n[0] = 1 + alpha * a; n[1] = -2 * cosW; n[2] = 1 - alpha * a;
                                d[0] = 1 + alpha / a; d[1] = -2 * cosW; d[2] = 1 - alpha / a;
                            }
                            else if (b.kind == "lowshelf")
                            {
                                n[0] = a * ((a + 1) - (a - 1) * cosW + sq); n[1] = 2 * a * ((a - 1) - (a + 1) * cosW);
                                n[2] = a * ((a + 1) - (a - 1) * cosW - sq);
                                d[0] = (a + 1) + (a - 1) * cosW + sq; d[1] = -2 * ((a - 1) + (a + 1) * cosW);
                                d[2] = (a + 1) + (a - 1) * cosW - sq;
                            }
                            else
                            {
                                n[0] = a * ((a + 1) + (a - 1) * cosW + sq); n[1] = -2 * a * ((a - 1) + (a + 1) * cosW);
                                n[2] = a * ((a + 1) + (a - 1) * cosW - sq);
                                d[0] = (a + 1) - (a - 1) * cosW + sq; d[1] = 2 * ((a - 1) - (a + 1) * cosW);
                                d[2] = (a + 1) - (a - 1) * cosW - sq;
                            }

                            b0 = n[0] / d[0]; b1 = n[1] / d[0]; b2 = n[2] / d[0]; a1 = d[1] / d[0]; a2 = d[2] / d[0];
                        }

                        const auto z = std::polar (1.0, -2 * pi * hz / coreRate);
                        return 20.0 * std::log10 (std::abs ((b0 + b1 * z + b2 * z * z) / (1.0 + a1 * z + a2 * z * z)));
                    };

                    const auto bandsDb = [&] (double hz)
                    {
                        auto db = preset.eqLevelDb;

                        for (const auto& b : preset.bands)
                            db += digitalDb (b, hz);

                        return db;
                    };

                    double worstBands = 0.0, worstAt = 0.0;

                    for (const auto hz : split.responseHz)
                    {
                        if (hz < 100.0 || hz > 3000.0)
                            continue;

                        const auto miss = std::abs (bandsDb (hz) - (testFxEqDb (hz, rate) - testFxEqDb (1000.0, rate)));

                        if (miss > worstBands)
                        {
                            worstBands = miss;
                            worstAt = hz;
                        }
                    }

                    juce::StringArray bandText;

                    for (const auto& b : preset.bands)
                        bandText.add (b.kind + " " + juce::String (b.freq, 0) + " Hz"
                                      + (b.kind == "peak" || b.kind.endsWith ("shelf") ? " " + juce::String (b.gainDb, 2) + " dB" : juce::String())
                                      + (b.kind == "peak" || b.kind == "highpass" || b.kind == "lowpass" ? " q " + juce::String (b.q, 2) : juce::String()));

                    // The story, too: a 1st-order high-pass near 200 Hz and a peak near 1 kHz of about +6 dB.
                    const auto has = [&preset] (const juce::String& kind, double lowHz, double highHz, double lowDb, double highDb)
                    {
                        for (const auto& b : preset.bands)
                            if (b.kind == kind && b.freq >= lowHz && b.freq <= highHz && b.gainDb >= lowDb && b.gainDb <= highDb)
                                return true;

                        return false;
                    };

                    check (preset.fitRmsDb < 0.1 && worstBands < 0.2 && preset.bands.size() <= 3
                               && has ("highpass1", 170.0, 235.0, 0.0, 0.0) && has ("peak", 950.0, 1050.0, 5.0, 7.0),
                           "EQ before as bands: " + bandText.joinIntoString (", ") + ", level " + juce::String (preset.eqLevelDb, 2)
                               + " dB; " + juce::String (preset.fitRmsDb, 3) + " dB RMS from the guess, at most "
                               + juce::String (worstBands, 3) + " dB from the true EQ (at " + juce::String (worstAt, 0)
                               + " Hz) from 100 Hz to 3 kHz (expected below 0.1 and 0.2, at most 3 bands, among them highpass1 170-235 Hz and a "
                               "peak 950-1050 Hz of +5 to +7 dB; true: highpass1 200 Hz, peak 1 kHz +6 dB q 1)");

                    check (preset.hard && std::abs (preset.driveDb + 20.0 * std::log10 (split.model.curve.clip)) < 1e-6,
                           "the curve: \"hard\" with drive " + juce::String (preset.driveDb, 2)
                               + " dB, so it clips where the model does (expected a hard curve)");

                    // The files: the JSON's blocks, and the IR's own magnitude (its DFT) against what it should do.
                    // Then the whole chain at small signals (bands + level + drive + IR) against the measured response.
                    const auto json = juce::JSON::parse (folder.getChildFile (customamp::presetFileName));
                    const auto* chain = json["chain"].getArray();
                    juce::StringArray types;

                    if (chain != nullptr)
                        for (const auto& entry : *chain)
                            types.add (entry["type"].toString());

                    std::unique_ptr<juce::AudioFormatReader> reader (juce::WavAudioFormat().createReaderFor (
                        new juce::FileInputStream (folder.getChildFile (customamp::irFileName)), true));
                    double worstIr = 0.0, worstChain = 0.0, worstIrAt = 0.0, worstChainAt = 0.0;

                    if (reader != nullptr)
                    {
                        juce::AudioBuffer<float> ir (1, (int) reader->lengthInSamples);
                        reader->read (&ir, 0, ir.getNumSamples(), 0, true, false);
                        const auto drive = (double) json["chain"][types.indexOf ("gain")]["drive_db"];

                        for (size_t i = 0; i < split.responseHz.size(); ++i)
                        {
                            const auto hz = split.responseHz[i];

                            if (hz < 30.0 || hz > 15000.0)
                                continue;

                            // The IR's magnitude at exactly this frequency: its DFT there.
                            std::complex<double> sum;

                            for (int n = 0; n < ir.getNumSamples(); ++n)
                                sum += (double) ir.getSample (0, n) * std::polar (1.0, -juce::MathConstants<double>::twoPi * hz * n / reader->sampleRate);

                            const auto irDb = 20.0 * std::log10 (std::abs (sum));
                            const auto missIr = std::abs (irDb - preset.postDb[i]);
                            const auto missChain = std::abs (bandsDb (hz) + drive + irDb - split.responseDb[i]);

                            if (missIr > worstIr)
                            {
                                worstIr = missIr;
                                worstIrAt = hz;
                            }

                            if (missChain > worstChain)
                            {
                                worstChain = missChain;
                                worstChainAt = hz;
                            }
                        }
                    }

                    check (types.joinIntoString (",") == "eq,gain,ir" && ! (bool) json["auto_level"]
                               && json["chain"][1]["curve"].toString() == "hard" && reader != nullptr && worstIr < 0.1
                               && worstChain < 0.1,
                           "the files: blocks " + types.joinIntoString (", ") + ", auto_level "
                               + json["auto_level"].toString() + "; the IR's own magnitude off by at most "
                               + juce::String (worstIr, 3) + " dB (" + juce::String (worstIrAt, 0)
                               + " Hz), the whole chain at small signals off the measured response by "
                               + juce::String (worstChain, 3) + " dB (" + juce::String (worstChainAt, 0)
                               + " Hz), 30 Hz to 15 kHz (expected eq, gain, ir, false, below 0.1 and 0.1)");
                }

                {
                    // A soft, uneven curve (bias shift): custom-amp's custom curve x / (1 + |x / level|^p)^(1 / p),
                    // with its p = 2^(3 (1 - softness)), behind the drive, must be the model's curve.
                    const auto preset = customamp::make (bias);
                    const auto drive = std::pow (10.0, preset.driveDb / 20.0);
                    const auto p = std::pow (2.0, 3.0 * (1.0 - preset.softness));
                    double worstShape = 0.0;

                    for (int i = -400; i <= 400; ++i)
                    {
                        const auto u = 4.0 * bias.model.curve.clip * i / 400.0;
                        const auto x = drive * u;
                        const auto level = x >= 0 ? preset.top : preset.bottom;
                        const auto custom = x / std::pow (1 + std::pow (std::abs (x / level), p), 1 / p);
                        worstShape = std::max (worstShape, std::abs (custom / drive - bias.model.curve (u)) / bias.model.curve.clip);
                    }

                    check (! preset.hard && ! preset.kneeCapped && worstShape < 1e-6,
                           "Bias shift's curve as custom-amp's custom curve (top " + juce::String (preset.top, 3) + ", bottom "
                               + juce::String (preset.bottom, 3) + ", softness " + juce::String (preset.softness, 3)
                               + ", drive " + juce::String (preset.driveDb, 2) + " dB): off by at most "
                               + juce::String (worstShape, 8) + " clip levels (expected below 1e-6)");
                }

                // Set INSPECTOR_KEEP_REPORT to look at the pictures afterwards.
                if (juce::SystemStats::getEnvironmentVariable ("INSPECTOR_KEEP_REPORT", {}).isEmpty())
                {
                    folder.deleteRecursively();
                }
                else
                {
                    report::save (comp, folder.getSiblingFile (folder.getFileName() + " compressor"));
                    report::save (gate, folder.getSiblingFile (folder.getFileName() + " gate"));
                    report::save (bias, folder.getSiblingFile (folder.getFileName() + " bias shift"));
                    report::save (clip, folder.getSiblingFile (folder.getFileName() + " clip"));
                    std::cout << "        (kept: " << folder.getFullPathName() << ", and with compressor, gate, bias shift)\n";
                }
            }

            std::cout << "Measure: Cancel\n";
            const auto cancelled = inspector.measureNow ({}, [] (double p) { return p < 0.1; });
            check (cancelled.cancelled && ! inspector.isMeasuring(), "stops when asked, and live audio comes back");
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

    twoChainChecks (testFxFile, repo);
    windowSizeChecks (testFxFile);
    tooltipChecks (testFxFile);

    std::cout << (failures == 0 ? "All passed\n" : juce::String (failures) + " failed\n");
    return failures == 0 ? 0 : 1;
}
