#pragma once

#include "Measure.h"
#include "Plot.h"

#include <memory>

// Fill a plot from measured results. The results view and the report's pictures both use these.
namespace plots
{
void response (Plot&, const measure::Results&);
// The noise response at noiseLevelsDb[index] (with the sweep's for comparison), and the coherence at every noise level.
void noiseResponse (Plot&, const measure::Results&, size_t index);
void coherence (Plot&, const measure::Results&);
void phase (Plot&, const measure::Results&);
void groupDelay (Plot&, const measure::Results&);
void impulse (Plot&, const measure::Results&);
// Stereo: left and right, or mid and side (the -40 dBFS sweep).
void stereo (Plot&, const measure::Results&, bool midSide);
// Stereo on the 1 kHz level sweep: the fundamental's gain (or THD), left and right, or mid and side.
void stereoLevels (Plot&, const measure::Results&, bool midSide, bool thd);
// CPU: the median and the worst time per block, as a share of the block's time, at each block size.
void cpu (Plot&, const measure::Results&);
void levels (Plot&, const measure::Results&);
void eqSplit (Plot&, const measure::Results&);
void gain (Plot&, const measure::Results&);
void thd (Plot&, const measure::Results&);
void harmonics (Plot&, const measure::Results&, double hz, double inDb);
void curve (Plot&, const measure::Results&);
void steps (Plot&, const measure::Results&);
void afterLoud (Plot&, const measure::Results&);
void gate (Plot&, const measure::Results&);
void harmonicsByFrequency (Plot&, const measure::Results&, double levelDb);
void thdByFrequency (Plot&, const measure::Results&, double levelDb);
// choice: 0, 1, 2 = two tones at intermodLevelsDb; 3 = the loud 5 kHz tone; 4 = silence (noise); 5 = the aliasing
// sweep's spectrogram; 6 = the aliasing sweep's "not harmonics" by input frequency; 7, 8, 9 = SMPTE IMD at
// intermodLevelsDb (around 7 kHz).
void spectrum (Plot&, const measure::Results&, int choice);
void aliasingMap (Plot&, const measure::Results&);
void aliasingByFrequency (Plot&, const measure::Results&);
// The spectrogram's colour for a level (dB against the fundamental): dark below -120 dB, dim at -60, orange at -35,
// white at 0.
juce::Colour aliasingColour (double db);
// The model: its curve, and the model against the measurements (dashed).
void modelCurve (Plot&, const measure::Results&);
void modelResponse (Plot&, const measure::Results&);
void modelGain (Plot&, const measure::Results&);
void modelThd (Plot&, const measure::Results&);
// A/B: b's lines drawn dimmer and dashed under a's (bars beside them), the axes widened to hold both; label names B
// in the note.
void overlay (Plot& a, const Plot& b, const juce::String& label);
// A - B: each of a's lines minus b's line with the same place in the list, read at a's x (between b's points when
// they differ), on an axis around the differences. Not for a picture (the spectrogram): that says so.
void difference (Plot& a, const Plot& b, const juce::String& label);
} // namespace plots

// Measure's results as tabs: Response (the sweep, the noise responses, coherence), Phase (pick phase, group delay or the impulse response), Stereo (left and
// right, or mid and side), CPU, Levels, EQ split, Gain, THD, Harmonics (pick the frequency and level),
// H2/H3 (by input frequency; pick the sweep level), Spectra (two tones, loud 5 kHz, silence), Curve, Memory (pick
// Steps, After loud or Gate), Model (pick the curve, or the model against the responses, gain or THD), Numbers.
class ResultsView final : public juce::Component
{
public:
    ResultsView();
    ~ResultsView() override;

    void setResults (std::shared_ptr<const measure::Results> results);
    void setText (const juce::String& text);  // on the Numbers tab, before there are results
    void setHeld (std::shared_ptr<const measure::Results> held);  // B, to compare with (nullptr: none)
    void setDifference (bool showAMinusB);                         // with B held: A - B instead of B under A
    void resized() override;

    Plot& getResponsePlot()  { return responsePlot; }
    juce::String getNumbersText() const  { return numbers.getText(); }

private:
    void showHarmonics();
    void showMemory();
    void showByFrequency();
    void showSpectrum();
    void showModel();
    void showPhase();
    void showStereo();
    void showResponse();
    void redraw();
    // Fills the plot from the results, then B's lines under them when there is a held measurement.
    void fill (Plot&, const std::function<void (Plot&, const measure::Results&)>& draw);

    static constexpr int numbersTab = 14;

    // A tab that lays out its children whenever the tabs resize it.
    struct Tab final : public juce::Component
    {
        std::function<void()> onResize;
        void resized() override  { if (onResize != nullptr) onResize(); }
    };

    std::shared_ptr<const measure::Results> results, held;
    bool showDifference = false;
    juce::TabbedComponent tabs { juce::TabbedButtonBar::TabsAtTop };
    Plot responsePlot, levelsPlot, eqSplitPlot, gainPlot, thdPlot, curvePlot, harmonicsPlot, memoryPlot, byFrequencyPlot,
        spectrumPlot, modelPlot, phasePlot, stereoPlot, cpuPlot;
    Tab harmonicsTab, memoryTab, byFrequencyTab, spectrumTab, modelTab, phaseTab, stereoTab, responseTab;
    juce::ComboBox harmonicsHz, harmonicsLevel, memoryChoice, byFrequencyLevel, spectrumChoice, modelChoice, phaseChoice,
        stereoChoice, responseChoice;
    juce::TextEditor numbers;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ResultsView)
};
