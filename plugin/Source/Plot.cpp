#include "Plot.h"

#include <cmath>

const juce::Colour Plot::background (0xff1e1e1e), Plot::panel (0xff262626), Plot::grid (0xff3a3a3a),
    Plot::text (0xffd0d0d0);

juce::Colour Plot::colourForHz (double hz)
{
    if (hz < 300.0)
        return juce::Colour (0xff4da3ff);

    if (hz < 2000.0)
        return juce::Colour (0xffff9933);

    return juce::Colour (0xff66cc66);
}

void Plot::clear()
{
    title = xLabel = yLabel = note = {};
    xTicks.clear();
    yTicks.clear();
    xTickText = yTickText = nullptr;
    series.clear();
    image = {};
    barWidth = 0.0;
    logX = false;
}

juce::Rectangle<float> Plot::plotArea() const
{
    // Room at the top for the title and, on its own line, the note.
    return getLocalBounds().toFloat().withTrimmedLeft (56.0f).withTrimmedRight (12.0f).withTrimmedTop (40.0f)
        .withTrimmedBottom (36.0f);
}

float Plot::xFor (double x) const
{
    const auto area = plotArea();
    const auto t = logX ? std::log (x / xMin) / std::log (xMax / xMin) : (x - xMin) / (xMax - xMin);
    return area.getX() + area.getWidth() * (float) t;
}

float Plot::yFor (double y) const
{
    const auto area = plotArea();
    return area.getBottom() - area.getHeight() * (float) ((y - yMin) / (yMax - yMin));
}

void Plot::paint (juce::Graphics& g)
{
    g.fillAll (background);
    const auto area = plotArea();
    g.setColour (panel);
    g.fillRect (area);

    if (image.isValid())
    {
        // Each pixel a sharp block: no blurring between the columns (one per tone).
        g.setImageResamplingQuality (juce::Graphics::lowResamplingQuality);
        g.drawImage (image, area);
    }

    g.setFont (11.0f);

    for (const auto x : xTicks)
    {
        const auto px = xFor (x);
        g.setColour (grid);
        g.drawVerticalLine ((int) px, area.getY(), area.getBottom());
        g.setColour (text.withAlpha (0.7f));
        g.drawText (xTickText != nullptr ? xTickText (x) : juce::String (x),
                    juce::Rectangle<float> (px - 30.0f, area.getBottom() + 2.0f, 60.0f, 14.0f), juce::Justification::centred);
    }

    for (const auto y : yTicks)
    {
        const auto py = yFor (y);
        g.setColour (grid);
        g.drawHorizontalLine ((int) py, area.getX(), area.getRight());
        g.setColour (text.withAlpha (0.7f));
        g.drawText (yTickText != nullptr ? yTickText (y) : juce::String (y),
                    juce::Rectangle<float> (0.0f, py - 7.0f, area.getX() - 4.0f, 14.0f), juce::Justification::right);
    }

    g.setColour (text);
    g.setFont (12.0f);
    g.drawText (xLabel, juce::Rectangle<float> (area.getX(), area.getBottom() + 17.0f, area.getWidth(), 16.0f),
                juce::Justification::centred);
    g.setFont (juce::FontOptions (13.0f, juce::Font::bold));
    g.drawText (title + (yLabel.isNotEmpty() ? "   (" + yLabel + ")" : juce::String()),
                juce::Rectangle<float> (area.getX(), 3.0f, area.getWidth(), 18.0f), juce::Justification::left);
    g.setFont (12.0f);
    g.setColour (juce::Colour (0xffffc266));
    g.drawText (note, juce::Rectangle<float> (area.getX(), 20.0f, area.getWidth(), 16.0f), juce::Justification::left);

    {
        juce::Graphics::ScopedSaveState state (g);
        g.reduceClipRegion (area.toNearestInt());

        for (const auto& s : series)
        {
            g.setColour (s.colour);

            if (s.bars)
            {
                const auto width = barWidth > 0.0 ? xFor (xMin + barWidth) - xFor (xMin)
                                                  : std::max (4.0f, area.getWidth() / (float) std::max<size_t> (12, xTicks.size() * 2));

                for (const auto& p : s.points)
                {
                    const auto top = yFor (p.y);
                    g.fillRect (juce::Rectangle<float> (xFor (p.x) - width / 2.0f, top, width, area.getBottom() - top));
                }

                continue;
            }

            // (Not path.isEmpty(): a path with only its start point still counts as empty.)
            juce::Path path;
            auto started = false;

            for (const auto& p : s.points)
            {
                if (! std::isfinite (p.y))  // a gap: the line starts again at the next point
                {
                    started = false;
                    continue;
                }

                const juce::Point<float> point (xFor (p.x), yFor (p.y));

                if (started)
                    path.lineTo (point);
                else
                    path.startNewSubPath (point);

                started = true;
            }

            if (s.dashed)
            {
                const float dashes[] = { 6.0f, 4.0f };
                juce::Path dashed;
                juce::PathStrokeType (1.6f).createDashedStroke (dashed, path, dashes, 2);
                g.fillPath (dashed);
            }
            else
            {
                g.strokePath (path, juce::PathStrokeType (1.6f));
            }
        }
    }

    // The names, inside the top right corner.
    auto legend = area.reduced (6.0f).removeFromTop (16.0f);

    for (auto it = series.rbegin(); it != series.rend(); ++it)
    {
        if (it->name.isEmpty())
            continue;

        g.setColour (it->colour);
        g.drawText (it->name, legend.removeFromRight (70.0f), juce::Justification::right);
    }
}

std::vector<double> ticksBetween (double lo, double hi, double step)
{
    std::vector<double> ticks;

    for (auto t = std::ceil (lo / step - 1e-9) * step; t <= hi + 1e-9; t += step)
        ticks.push_back (std::abs (t) < 1e-9 ? 0.0 : t);

    return ticks;
}

void niceRange (double& lo, double& hi, double step, double minimumSpan)
{
    if (hi - lo < minimumSpan)
    {
        const auto middle = 0.5 * (lo + hi);
        lo = middle - minimumSpan / 2.0;
        hi = middle + minimumSpan / 2.0;
    }

    lo = std::floor (lo / step) * step;
    hi = std::ceil (hi / step) * step;
}
