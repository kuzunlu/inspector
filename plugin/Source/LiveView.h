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

// Live mode: while you play, the input-to-output curve, the input and output spectrum (or the scope: both waves over
// time), and the levels.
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

    // The scope: it starts at the input's first rising zero crossing (after the input went below -10% of its peak)
    // and shows `window` samples: 3 periods of the generator's tone (2 to 40 ms), or 20 ms for the guitar or a file.
    static int scopeStart (const std::vector<float>& in, double peak, int window);
    static int scopeWindow (double sampleRate, SignalGenerator::Kind kind, double hz);
    // Where the scope draws, and where sample i of its window lands for a value (each wave is scaled to its own peak).
    juce::Rectangle<float> scopeBox() const;
    static juce::Point<float> scopePoint (juce::Rectangle<float> box, int i, int window, double value, double peak);

private:
    using Kind = SignalGenerator::Kind;

    void timerCallback() override;
    void sourceChanged();
    void chooseFile();
    static void nameSlider (juce::Slider& slider, const juce::String& name, const juce::String& unit, int decimals);
    void paintCurve (juce::Graphics&, juce::Rectangle<float> area) const;
    void paintSpectrum (juce::Graphics&, juce::Rectangle<float> area) const;
    void paintScope (juce::Graphics&, juce::Rectangle<float> area) const;
    juce::Rectangle<float> middleArea() const;  // the spectrum's or the scope's
    void paintLevels (juce::Graphics&, juce::Rectangle<float> area) const;

    InspectorProcessor& processor;
    LiveFrame frame;
    std::vector<float> in, out;

    juce::ComboBox source, view;
    double rate = 48000.0;
    juce::Slider frequency, frequency2, level;
    juce::TextButton loadFileButton { "Load file..." };
    juce::Label fileName;
    std::unique_ptr<juce::FileChooser> chooser;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LiveView)
};
