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
    double toneHz = 0.0;              // the generator's sine, when it is the source (0: none)
    analysis::Harmonics harmonics;    // of the output, for that tone
};

// Live mode: while you play, the input-to-output curve, the input and output spectrum (or the scope: both waves over
// time; or the harmonics of the generator's sine: H2 to H9, THD, THD+N and the mirrored ones), and the levels.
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

    // toneHz: the sine the generator plays (0 when the source is something else): its harmonics are worked out too.
    static LiveFrame analyse (std::vector<float> in, std::vector<float> out, double sampleRate, double toneHz = 0.0);

    // Reads the newest input and output and repaints (the timer calls it; so do the checks). Output sample i is paired
    // with input sample i, `delay` samples (processor.liveDelay) further back than the reported latency.
    void update();
    const LiveFrame& getFrame() const  { return frame; }
    static constexpr int minDelay = -480, maxDelay = 4800;

    // The scope: it starts at the input's first rising zero crossing (after the input went below -10% of its peak)
    // and shows `window` samples: 3 periods of the generator's tone (2 to 40 ms), or 20 ms for the guitar or a file.
    static int scopeStart (const std::vector<float>& in, double peak, int window);
    static int scopeWindow (double sampleRate, SignalGenerator::Kind kind, double hz);
    // Where the scope draws, and where sample i of its window lands for a value (each wave is scaled to its own peak).
    juce::Rectangle<float> scopeBox() const;
    // The harmonics view: its bars' box, and the top of the bar for a level (dB against the fundamental, 0 to -120).
    juce::Rectangle<float> harmonicsBox() const;
    static float barTop (juce::Rectangle<float> box, double db);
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
    void paintHarmonics (juce::Graphics&, juce::Rectangle<float> area) const;
    juce::Rectangle<float> middleArea() const;  // the spectrum's or the scope's
    void paintLevels (juce::Graphics&, juce::Rectangle<float> area) const;

    InspectorProcessor& processor;
    LiveFrame frame;
    std::vector<float> in, out;

    juce::ComboBox source, view;
    double rate = 48000.0;
    juce::Slider frequency, frequency2, level, delay;
    juce::TextButton loadFileButton { "Load file..." };
    juce::Label fileName;
    std::unique_ptr<juce::FileChooser> chooser;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LiveView)
};
