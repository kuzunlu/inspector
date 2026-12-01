#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <vector>

// A simple graph: a grid with labels, and lines or bars. Used by the results view and by the report's pictures.
class Plot final : public juce::Component
{
public:
    struct Series
    {
        juce::String name;
        juce::Colour colour;
        std::vector<juce::Point<double>> points;  // a y that is not a number (NaN) leaves a gap in a line
        bool bars = false;  // bars from the bottom up to each point, instead of a line through them
        bool dashed = false;
    };

    juce::String title, xLabel, yLabel, note;  // note: top right, for example "a LOOP"
    double xMin = 0.0, xMax = 1.0, yMin = 0.0, yMax = 1.0;
    bool logX = false;
    std::vector<double> xTicks, yTicks;
    std::function<juce::String (double)> xTickText, yTickText;
    std::vector<Series> series;
    juce::Image image;  // drawn under the grid and the lines, stretched over the whole plot area (a spectrogram)
    double barWidth = 0.0;  // in x units (a linear x axis); 0: worked out from the number of ticks

    void clear();

    // Where a value lands, in this component's pixels.
    juce::Rectangle<float> plotArea() const;
    float xFor (double x) const;
    float yFor (double y) const;

    void paint (juce::Graphics&) override;

    // Colours shared by the results view.
    static const juce::Colour background, panel, grid, text;
    static juce::Colour colourForHz (double hz);  // 100 Hz, 1 kHz, 3 kHz
};

// Ticks every `step` from a multiple of it at or below lo, up to hi; and a range that holds lo..hi on that grid.
std::vector<double> ticksBetween (double lo, double hi, double step);
void niceRange (double& lo, double& hi, double step, double minimumSpan);
