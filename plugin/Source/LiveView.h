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
class LiveView final : public juce::Component,
                       private juce::Timer
{
public:
    static constexpr int samples = 4096;  // 85 ms at 48 kHz

    explicit LiveView (InspectorProcessor&);

    void paint (juce::Graphics&) override;
    void visibilityChanged() override;

    static LiveFrame analyse (std::vector<float> in, std::vector<float> out, double sampleRate);

private:
    void timerCallback() override;
    void paintCurve (juce::Graphics&, juce::Rectangle<float> area) const;
    void paintSpectrum (juce::Graphics&, juce::Rectangle<float> area) const;
    void paintLevels (juce::Graphics&, juce::Rectangle<float> area) const;

    InspectorProcessor& processor;
    LiveFrame frame;
    std::vector<float> in, out;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LiveView)
};
