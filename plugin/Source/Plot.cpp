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

juce::String Plot::axesName() const
{
    return xLabel + "|" + yLabel + (logX ? "|log" : "|lin");
}

Plot::Range Plot::shown() const
{
    if (zoom && zoom->axes == axesName())
        return zoom->range;

    return { xMin, xMax, yMin, yMax };
}

float Plot::xFor (double x) const
{
    const auto area = plotArea();
    const auto r = shown();
    const auto t = logX ? std::log (x / r.x0) / std::log (r.x1 / r.x0) : (x - r.x0) / (r.x1 - r.x0);
    return area.getX() + area.getWidth() * (float) t;
}

float Plot::yFor (double y) const
{
    const auto area = plotArea();
    const auto r = shown();
    return area.getBottom() - area.getHeight() * (float) ((y - r.y0) / (r.y1 - r.y0));
}

double Plot::xValue (float px) const
{
    const auto area = plotArea();
    const auto r = shown();
    const auto t = (double) ((px - area.getX()) / area.getWidth());
    return logX ? r.x0 * std::pow (r.x1 / r.x0, t) : r.x0 + t * (r.x1 - r.x0);
}

double Plot::yValue (float py) const
{
    const auto area = plotArea();
    const auto r = shown();
    return r.y0 + (double) ((area.getBottom() - py) / area.getHeight()) * (r.y1 - r.y0);
}

void Plot::zoomTo (double x0, double x1, double y0, double y1)
{
    if (x1 > x0 && y1 > y0 && (! logX || x0 > 0.0))
        zoom = Zoom { { x0, x1, y0, y1 }, axesName() };
}

void Plot::resetZoom()
{
    zoom.reset();
}

bool Plot::isZoomed() const
{
    return zoom && zoom->axes == axesName();
}

void Plot::dragZoom (juce::Point<float> from, juce::Point<float> to)
{
    if (to.x > from.x + 4.0f && to.y > from.y + 4.0f)
        zoomTo (xValue (from.x), xValue (to.x), yValue (to.y), yValue (from.y));
    else if (to.x < from.x - 4.0f && to.y < from.y - 4.0f)
        resetZoom();
}

void Plot::wheel (juce::Point<float> at, float delta, bool zoomAxis)
{
    const auto area = plotArea();
    auto r = shown();
    const auto onY = at.x < area.getX(), onX = at.y > area.getBottom();

    if (! onX && ! onY)
        return;

    // Zoom: delta > 0 = closer (a smaller range around its middle). Move: a tenth of the range per step.
    const auto scale = zoomAxis ? std::pow (0.8, (double) delta * 4.0) : 1.0;
    const auto shift = zoomAxis ? 0.0 : (double) delta;

    if (onY)
    {
        const auto middle = 0.5 * (r.y0 + r.y1), half = 0.5 * (r.y1 - r.y0) * scale, move = shift * 0.4 * (r.y1 - r.y0);
        r.y0 = middle - half + move;
        r.y1 = middle + half + move;
    }
    else if (logX)
    {
        const auto middle = std::sqrt (r.x0 * r.x1), half = std::pow (r.x1 / r.x0, 0.5 * scale), move = std::pow (r.x1 / r.x0, shift * 0.4);
        r.x0 = middle / half * move;
        r.x1 = middle * half * move;
    }
    else
    {
        const auto middle = 0.5 * (r.x0 + r.x1), half = 0.5 * (r.x1 - r.x0) * scale, move = shift * 0.4 * (r.x1 - r.x0);
        r.x0 = middle - half + move;
        r.x1 = middle + half + move;
    }

    zoomTo (r.x0, r.x1, r.y0, r.y1);
}

namespace
{
// A tick step of 1, 2 or 5 x 10^n giving about `count` ticks over span.
double niceStep (double span, double count)
{
    const auto raw = span / count;
    const auto power = std::pow (10.0, std::floor (std::log10 (raw)));

    for (const auto m : { 1.0, 2.0, 5.0, 10.0 })
        if (m * power >= raw)
            return m * power;

    return 10.0 * power;
}
} // namespace

std::vector<double> Plot::shownXTicks() const
{
    if (! isZoomed())
        return xTicks;

    const auto r = shown();

    if (! logX)
        return ticksBetween (r.x0, r.x1, niceStep (r.x1 - r.x0, 6.0));

    // 1, 2, 5 x 10^n inside; all of 1 to 9 x 10^n when that gives fewer than three.
    for (const auto mantissas : { std::vector<double> { 1.0, 2.0, 5.0 }, std::vector<double> { 1, 2, 3, 4, 5, 6, 7, 8, 9 } })
    {
        std::vector<double> ticks;

        for (auto decade = std::pow (10.0, std::floor (std::log10 (r.x0))); decade <= r.x1; decade *= 10.0)
            for (const auto m : mantissas)
                if (m * decade >= r.x0 && m * decade <= r.x1)
                    ticks.push_back (m * decade);

        if (ticks.size() >= 3 || mantissas.size() == 9)
            return ticks;
    }

    return {};
}

std::vector<double> Plot::shownYTicks() const
{
    if (! isZoomed())
        return yTicks;

    const auto r = shown();
    return ticksBetween (r.y0, r.y1, niceStep (r.y1 - r.y0, 6.0));
}

void Plot::paint (juce::Graphics& g)
{
    g.fillAll (background);
    const auto area = plotArea();
    g.setColour (panel);
    g.fillRect (area);

    if (image.isValid())
    {
        // Each pixel a sharp block: no blurring between the columns (one per tone). Zoomed: only its part on show.
        const auto r = shown();
        const auto w = (double) image.getWidth(), h = (double) image.getHeight();
        const auto sx = (int) std::floor ((r.x0 - xMin) / (xMax - xMin) * w), ex = (int) std::ceil ((r.x1 - xMin) / (xMax - xMin) * w);
        const auto sy = (int) std::floor ((yMax - r.y1) / (yMax - yMin) * h), ey = (int) std::ceil ((yMax - r.y0) / (yMax - yMin) * h);
        g.setImageResamplingQuality (juce::Graphics::lowResamplingQuality);
        g.drawImage (image, (int) area.getX(), (int) area.getY(), (int) area.getWidth(), (int) area.getHeight(),
                     juce::jlimit (0, (int) w - 1, sx), juce::jlimit (0, (int) h - 1, sy),
                     juce::jmax (1, juce::jmin ((int) w, ex) - juce::jlimit (0, (int) w - 1, sx)),
                     juce::jmax (1, juce::jmin ((int) h, ey) - juce::jlimit (0, (int) h - 1, sy)));
    }

    g.setFont (11.0f);

    // Zoomed in on a linear axis, the ticks can fall between whole numbers that the graph's own labels round away.
    const auto tickText = [this] (const std::function<juce::String (double)>& own, const std::vector<double>& ticks, bool linear, double v)
    {
        const auto step = ticks.size() > 1 ? ticks[1] - ticks[0] : 1.0;

        if (isZoomed() && linear && step < 1.0)
            return juce::String (v, juce::jlimit (1, 4, (int) std::ceil (-std::log10 (step))));

        return own != nullptr ? own (v) : juce::String (v);
    };

    const auto xs = shownXTicks(), ys = shownYTicks();

    for (const auto x : xs)
    {
        const auto px = xFor (x);
        g.setColour (grid);
        g.drawVerticalLine ((int) px, area.getY(), area.getBottom());
        g.setColour (text.withAlpha (0.7f));
        g.drawText (tickText (xTickText, xs, ! logX, x),
                    juce::Rectangle<float> (px - 30.0f, area.getBottom() + 2.0f, 60.0f, 14.0f), juce::Justification::centred);
    }

    for (const auto y : ys)
    {
        const auto py = yFor (y);
        g.setColour (grid);
        g.drawHorizontalLine ((int) py, area.getX(), area.getRight());
        g.setColour (text.withAlpha (0.7f));
        g.drawText (tickText (yTickText, ys, true, y),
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
                const auto width = barWidth > 0.0 ? xFor (shown().x0 + barWidth) - xFor (shown().x0)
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

    if (dragging)
    {
        g.setColour (text.withAlpha (0.8f));
        g.drawRect (juce::Rectangle<float> (dragFrom, dragTo), 1.0f);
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

void Plot::mouseDown (const juce::MouseEvent& e)
{
    dragFrom = dragTo = e.position;
    dragging = true;
}

void Plot::mouseDrag (const juce::MouseEvent& e)
{
    dragTo = e.position;
    repaint();
}

void Plot::mouseUp (const juce::MouseEvent& e)
{
    dragging = false;
    dragZoom (dragFrom, e.position);
    repaint();
}

void Plot::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& details)
{
    // The wheel only moves or zooms over an axis; elsewhere it goes on to the page, which scrolls.
    if (e.position.x >= plotArea().getX() && e.position.y <= plotArea().getBottom())
        return juce::Component::mouseWheelMove (e, details);

    wheel (e.position, details.deltaY, e.mods.isCtrlDown());
    repaint();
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
