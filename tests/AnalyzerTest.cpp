// Inspector's checks. Loads Inspector Test FX like a DAW does, and drives Inspector's own code (built in) with it.
// Each line says "ok" or "FAIL" with the measured number and the expected one.
//
//   AnalyzerTest <repo folder>     (check.bat passes it)

#include "../plugin/Source/Analysis.h"
#include "../plugin/Source/CustomAmp.h"
#include "../plugin/Source/LiveView.h"
#include "../plugin/Source/PluginEditor.h"
#include "../plugin/Source/PluginProcessor.h"
#include "../plugin/Source/Report.h"
#include "../plugin/Source/ResultsView.h"

#include <juce_dsp/juce_dsp.h>

#include <cmath>
#include <complex>
#include <iostream>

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
        inspector.liveScope = true;
        std::unique_ptr<juce::AudioProcessorEditor> editor (inspector.createEditorAndMakeActive());

        if (auto* live = findChild<LiveView> (*editor))
            live->update();

        savePicture (*editor, folder.getChildFile ("1 live scope.png"));
        closeWindow (inspector, editor);
        inspector.liveScope = false;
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
    return 0;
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
            inspector.liveScope = true;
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

            inspector.liveScope = false;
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

            check (! eq48.clipsEnoughToSplit() && eq48.loudCompressionDb < 0.05 && eq48.eqChangeDb < 0.05,
                   "EQ alone, sweeps from -40 to 0 dBFS: gain drops " + juce::String (eq48.loudCompressionDb, 3)
                       + " dB, shape changes " + juce::String (eq48.eqChangeDb, 3)
                       + " dB: \"hardly clips, can not be told\" (expected below 0.05 and 0.05)");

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

                // Harmonics by frequency from the 0 dBFS sweep, against the level sweep's exact H3 at 1 kHz.
                const auto& h = clip.harmonicResponses.back();
                const auto h3 = valueNear (h.h3.hz, h.h3.db, 1000.0), h2 = valueNear (h.h2.hz, h.h2.db, 1000.0);
                const auto exactH3 = exactClip (1000.0, 0.0, rate).harmonicsDb[1];
                // No H2 in a symmetric clip, but this hard clip's aliasing and other harmonics leak into H2's window
                // at about -57 dB.
                check (h.levelDb == 0.0 && std::abs (h3 - exactH3) < 0.5 && h2 < -50.0,
                       "Clip, from the 0 dBFS sweep at 1 kHz: H3 " + juce::String (h3, 2) + " dB, H2 " + juce::String (h2, 1)
                           + " dB (the steady sine's exact H3 " + juce::String (exactH3, 2) + " dB; no H2: below -50)");

                // A linear plugin makes none of these.
                auto eqH = -200.0;

                for (const auto& response : eq48.harmonicResponses)
                    eqH = std::max ({ eqH, valueNear (response.h2.hz, response.h2.db, 1000.0),
                                      valueNear (response.h3.hz, response.h3.db, 1000.0) });

                // "Not harmonics" can not go below about -88 dB: the window's side lobes (-92 dB each), added up.
                check (eq48.intermod.back().imdPercent < 0.001 && eq48.aliasingDb < -85.0 && eqH < -80.0 && eq48.noiseRmsDb <= -199.0,
                       "EQ: IMD " + juce::String (eq48.intermod.back().imdPercent, 5) + "%, not harmonics "
                           + juce::String (eq48.aliasingDb, 1) + " dB, H2/H3 at most " + juce::String (eqH, 1)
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
                auto ok = busy.performance.size() == 5 && wide.performance.size() == 5;

                for (size_t i = 0; ok && i < busy.performance.size(); ++i)
                {
                    const auto& b = busy.performance[i];
                    const auto extra = b.medianUs - wide.performance[i].medianUs;
                    const auto share = 100.0 * b.medianUs / (1e6 * b.blockSize / rate);
                    ok = ok && b.blockSize == 32 << i && extra > 190.0 && extra < 240.0 && std::abs (b.percent - share) < 1e-9
                         && b.worstUs >= b.medianUs;
                    text << b.blockSize << ": +" << juce::String (extra, 1) << " us (" << juce::String (b.percent, 1) << "%)  ";
                }

                check (ok, "Work 200 us per block, blocks of 32 to 512: " + text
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
                                          "intermod.csv", "h2 h3 by frequency.png", "two tones 0 dBFS.png", "aliasing.png",
                                          "noise.png", "model.csv", "model levels.csv", "model curve.csv",
                                          "model curve.png", "model response.png", "model gain.png", "model thd.png",
                                          "phase.csv", "impulse.csv", "phase.png", "group delay.png", "impulse.png",
                                          "aliasing sweep.csv", "aliasing map.png", "aliasing by frequency.png",
                                          "stereo.csv", "stereo left right.png", "stereo mid side.png", "cpu.csv", "cpu.png",
                                          customamp::presetFileName, customamp::irFileName })
                    if (folder.getChildFile (name).getSize() == 0)
                        missing.add (name);

                check (error.isEmpty() && missing.isEmpty(), "writes all 48 files" + (missing.isEmpty() ? juce::String()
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

    std::cout << (failures == 0 ? "All passed\n" : juce::String (failures) + " failed\n");
    return failures == 0 ? 0 : 1;
}
