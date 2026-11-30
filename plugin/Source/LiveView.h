#pragma once

#include "Analysis.h"
#include "PluginProcessor.h"

#include <juce_gui_basics/juce_gui_basics.h>

// What the live view shows, worked out from the newest input and output.
struct LiveFrame
{
    std::vector<float> in, out;  // lined up: out[i] is what in[i] became
    analysis::Spectrum inSpectrum, outSpectrum;
    double inPeak = 0.0, outPeak = 0.0, inRms = 0.0, outRms = 0.0;
};

// Live mode: while you play, the input-to-output curve, the input and output spectrum, and the levels.
// It only looks: the sound is not changed. Reads the processor's LiveTap about 30 times a second.
// The row at the top picks the source: the input (guitar), or one of the generator's test signals.
class LiveView final : public juce::Component,
                       private juce::Timer
{
public:
    static constexpr int samples = 4096;  // 85 ms at 48 kHz
    static constexpr int controlsHeight = 32;

    explicit LiveView (InspectorProcessor&);

    void paint (juce::Graphics&) override;
    void resized() override;
    void visibilityChanged() override;

    static LiveFrame analyse (std::vector<float> in, std::vector<float> out, double sampleRate);

    // Reads the newest input and output and repaints (the timer calls it; so do the checks).
    void update();

private:
    using Kind = SignalGenerator::Kind;

    void timerCallback() override;
    void sourceChanged();
    void chooseFile();
    static void nameSlider (juce::Slider& slider, const juce::String& name, const juce::String& unit, int decimals);
    void paintCurve (juce::Graphics&, juce::Rectangle<float> area) const;
    void paintSpectrum (juce::Graphics&, juce::Rectangle<float> area) const;
    void paintLevels (juce::Graphics&, juce::Rectangle<float> area) const;

    InspectorProcessor& processor;
    LiveFrame frame;
    std::vector<float> in, out;

    juce::ComboBox source;
    juce::Slider frequency, frequency2, level;
    juce::TextButton loadFileButton { "Load file..." };
    juce::Label fileName;
    std::unique_ptr<juce::FileChooser> chooser;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LiveView)
};
