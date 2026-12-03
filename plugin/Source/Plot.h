#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <optional>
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

    // Where a value lands, in this component's pixels (on the range on show: the zoom, or all of it).
    juce::Rectangle<float> plotArea() const;
    float xFor (double x) const;
    float yFor (double y) const;
    double xValue (float px) const;
    double yValue (float py) const;

    // Zoom, as in Plugin Doctor: drag a rectangle down and to the right to zoom into it, up and to the left to see it
    // all again; the mouse wheel left of the graph moves it up and down, below it sideways, and with Ctrl it zooms on
    // that axis. The zoom stays while the graph keeps the same axes (a new measurement, Repeat quickly) and goes when
    // they change. The ticks follow it (steps of 1, 2 or 5 x 10^n).
    void zoomTo (double x0, double x1, double y0, double y1);
    void resetZoom();
    bool isZoomed() const;
    void dragZoom (juce::Point<float> from, juce::Point<float> to);   // what a mouse drag does
    void wheel (juce::Point<float> at, float delta, bool zoomAxis);   // what the mouse wheel does
    std::vector<double> shownXTicks() const;
    std::vector<double> shownYTicks() const;

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

    // Colours shared by the results view.
    static const juce::Colour background, panel, grid, text;
    static juce::Colour colourForHz (double hz);  // 100 Hz, 1 kHz, 3 kHz

private:
    struct Range
    {
        double x0, x1, y0, y1;
    };

    juce::String axesName() const;  // the zoom belongs to these axes
    Range shown() const;

    struct Zoom
    {
        Range range;
        juce::String axes;
    };

    std::optional<Zoom> zoom;
    juce::Point<float> dragFrom, dragTo;
    bool dragging = false;
};

// Ticks every `step` from a multiple of it at or below lo, up to hi; and a range that holds lo..hi on that grid.
std::vector<double> ticksBetween (double lo, double hi, double step);
void niceRange (double& lo, double& hi, double step, double minimumSpan);
