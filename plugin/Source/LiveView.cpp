#include "LiveView.h"

namespace
{
const juce::Colour panelColour (0xff262626), gridColour (0xff3a3a3a), textColour (0xffd0d0d0);
const juce::Colour inColour (0xff9a9a9a), outColour (0xffff9933), mirroredColour (0xff4da3ff);

constexpr double quiet = 1e-4;  // -80 dBFS: below this the input counts as silence

juce::String dbText (double value, const juce::String& unit)
{
    const auto db = analysis::toDb (value);
    return (db > 0.0 ? "+" : "") + juce::String (db, 1) + " " + unit;
}
} // namespace

LiveView::LiveView (InspectorProcessor& p)
    : processor (p)
{
    setOpaque (true);
    auto& generator = processor.generator;

    source.addItem ("Input (guitar)", (int) Kind::input + 1);
    source.addItem ("Sine", (int) Kind::sine + 1);
    source.addItem ("Two tones", (int) Kind::twoTones + 1);
    source.addItem ("Level ramp (-60 dBFS up and down, 3 s each way)", (int) Kind::ramp + 1);
    source.addItem ("Bursts (0.2 s loud, 0.8 s 30 dB softer)", (int) Kind::bursts + 1);
    source.addItem ("DI file (loop)", (int) Kind::file + 1);
    source.addItem ("SMPTE IMD (60 Hz + 7 kHz, 4:1)", (int) Kind::smpte + 1);
    source.addItem ("Square (for the scope; aliases itself at about -40 dB)", (int) Kind::square + 1);
    source.addItem ("Saw (for the scope; aliases itself at about -40 dB)", (int) Kind::saw + 1);
    source.addItem ("Triangle", (int) Kind::triangle + 1);
    source.setSelectedId ((int) generator.kind.load() + 1, juce::dontSendNotification);
    source.onChange = [this] { sourceChanged(); };

    for (auto* slider : { &frequency, &frequency2 })
    {
        slider->setSliderStyle (juce::Slider::LinearBar);
        slider->setRange (20.0, 20000.0, 1.0);
        slider->setSkewFactorFromMidPoint (1000.0);
    }

    frequency.setValue (generator.hz.load(), juce::dontSendNotification);
    frequency2.setValue (generator.hz2.load(), juce::dontSendNotification);
    frequency.onValueChange = [this] { processor.generator.hz = frequency.getValue(); };
    frequency2.onValueChange = [this] { processor.generator.hz2 = frequency2.getValue(); };

    // The level slider is the peak level for a test signal, and the gain for a file.
    level.setSliderStyle (juce::Slider::LinearBar);
    level.onValueChange = [this]
    {
        if (processor.generator.kind.load() == Kind::file)
            processor.generator.fileGainDb = level.getValue();
        else
            processor.generator.levelDb = level.getValue();
    };

    view.addItem ("Spectrum", 1);
    view.addItem ("Scope", 2);
    view.addItem ("Harmonics", 3);
    view.setSelectedId ((int) processor.liveGraph + 1, juce::dontSendNotification);
    view.onChange = [this]
    {
        processor.liveGraph = (InspectorProcessor::LiveGraph) (view.getSelectedId() - 1);
        repaint();
    };

    delay.setSliderStyle (juce::Slider::LinearBar);
    delay.setRange (minDelay, maxDelay, 1.0);
    delay.setValue (processor.liveDelay, juce::dontSendNotification);
    delay.onValueChange = [this] { processor.liveDelay = (int) delay.getValue(); };
    nameSlider (delay, "Delay", "samples", 0);

    loadFileButton.onClick = [this] { chooseFile(); };
    source.setTooltip ("What goes into the plugins: your input (guitar), or a test signal that replaces it");
    frequency.setTooltip ("The test tone's frequency");
    frequency2.setTooltip ("The second tone's frequency");
    level.setTooltip ("The test signal's level: its peak in dBFS (0 dBFS is the loudest a digital signal can be)");
    loadFileButton.setTooltip ("Choose a DI recording (WAV, AIFF or FLAC) to play in a loop");
    delay.setTooltip ("Moves the output against the input in the curve and the scope. Use it when a plugin reports a "
                      "wrong latency: the curve then shows a loop that is not really there.");
    view.setTooltip ("The middle graph: Spectrum (frequencies), Scope (the waveforms), or Harmonics (needs the Sine source)");
    fileName.setText (generator.getFile().getFileName(), juce::dontSendNotification);

    for (auto* c : std::initializer_list<juce::Component*> { &source, &frequency, &frequency2, &level, &loadFileButton,
                                                              &fileName })
        addChildComponent (c);

    source.setVisible (true);
    addAndMakeVisible (view);
    addAndMakeVisible (delay);
    sourceChanged();
}

void LiveView::sourceChanged()
{
    auto& generator = processor.generator;
    const auto kind = (Kind) (source.getSelectedId() - 1);
    generator.kind = kind;

    const auto isFile = kind == Kind::file;
    frequency.setVisible (kind != Kind::input && ! isFile && kind != Kind::smpte);
    frequency2.setVisible (kind == Kind::twoTones);
    level.setVisible (kind != Kind::input);
    loadFileButton.setVisible (isFile);
    fileName.setVisible (isFile);

    nameSlider (frequency, kind == Kind::twoTones ? "Tone 1" : "Freq", "Hz", 0);
    nameSlider (frequency2, "Tone 2", "Hz", 0);

    if (isFile)
    {
        level.setRange (-24.0, 24.0, 0.1);
        nameSlider (level, "Gain", "dB", 1);
        level.setValue (generator.fileGainDb.load(), juce::dontSendNotification);
    }
    else
    {
        level.setRange (-60.0, 6.0, 0.1);
        nameSlider (level, "Level", "dBFS peak", 1);
        level.setValue (generator.levelDb.load(), juce::dontSendNotification);
    }

    resized();
}

// The slider's box shows its name and unit: "Freq 220 Hz". Typing a number (with or without them) sets it.
void LiveView::nameSlider (juce::Slider& slider, const juce::String& name, const juce::String& unit, int decimals)
{
    slider.textFromValueFunction = [name, unit, decimals] (double value)
    { return name + "  " + juce::String (value, decimals) + " " + unit; };
    slider.valueFromTextFunction = [] (const juce::String& text)
    { return text.retainCharacters ("0123456789.-").getDoubleValue(); };
    slider.updateText();
}

void LiveView::chooseFile()
{
    chooser = std::make_unique<juce::FileChooser> ("Choose a DI recording", juce::File(), "*.wav;*.aif;*.aiff;*.flac");
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                          [this] (const juce::FileChooser& fc)
                          {
                              const auto file = fc.getResult();

                              if (file == juce::File())
                                  return;

                              const auto error = processor.generator.loadFile (file);
                              fileName.setText (error.isEmpty() ? file.getFileName() : error, juce::dontSendNotification);
                          });
}

void LiveView::resized()
{
    // Left to right, only what this source uses: no gaps.
    auto row = getLocalBounds().removeFromTop (controlsHeight).reduced (6, 4);
    view.setBounds (row.removeFromRight (110));
    row.removeFromRight (6);
    delay.setBounds (row.removeFromRight (170));
    row.removeFromRight (6);
    source.setBounds (row.removeFromLeft (220));

    for (const auto& [component, width] : { std::pair<juce::Component*, int> { &loadFileButton, 100 }, { &frequency, 170 },
                                            { &frequency2, 170 }, { &level, 210 } })
    {
        if (component->isVisible())
        {
            row.removeFromLeft (6);
            component->setBounds (row.removeFromLeft (width));
        }
    }

    row.removeFromLeft (6);
    fileName.setBounds (row);
}

void LiveView::visibilityChanged()
{
    if (isShowing())
        startTimerHz (30);
    else
        stopTimer();
}

LiveFrame LiveView::analyse (std::vector<float> in, std::vector<float> out, double sampleRate, double toneHz)
{
    LiveFrame f;
    const auto n = (int) in.size();
    f.inPeak = analysis::peak (in.data(), n);
    f.outPeak = analysis::peak (out.data(), n);
    f.inRms = analysis::rms (in.data(), n);
    f.outRms = analysis::rms (out.data(), n);
    f.inSpectrum = analysis::spectrum (in.data(), n, sampleRate);
    f.outSpectrum = analysis::spectrum (out.data(), n, sampleRate);
    f.toneHz = toneHz;

    if (toneHz > 0.0)
        f.harmonics = analysis::harmonics (f.outSpectrum, toneHz, std::min (20000.0, 0.45 * sampleRate));

    f.in = std::move (in);
    f.out = std::move (out);
    return f;
}

void LiveView::timerCallback()
{
    update();
}

void LiveView::update()
{
    // The extra delay: read more, then pair each output sample with the input sample `extra` further back.
    const auto extra = juce::jlimit (minDelay, maxDelay, processor.liveDelay);

    if (! processor.liveTap.read (in, out, samples + std::abs (extra)))
        return;

    if (extra > 0)
    {
        in.resize ((size_t) samples);
        out.erase (out.begin(), out.begin() + extra);
    }
    else if (extra < 0)
    {
        in.erase (in.begin(), in.begin() - extra);
        out.resize ((size_t) samples);
    }

    rate = processor.getSampleRate() > 0.0 ? processor.getSampleRate() : 48000.0;
    const auto& generator = processor.generator;
    frame = analyse (in, out, rate, generator.kind.load() == Kind::sine ? generator.hz.load() : 0.0);
    repaint();
}

void LiveView::paint (juce::Graphics& g)
{
    g.fillAll (juce::Colour (0xff1e1e1e));
    auto area = getLocalBounds().withTrimmedTop (controlsHeight).toFloat().reduced (6.0f, 0.0f).withTrimmedBottom (6.0f);
    const auto curve = area.removeFromLeft (area.getHeight());
    const auto levels = area.removeFromRight (170.0f);

    paintCurve (g, curve);

    if (processor.liveGraph == InspectorProcessor::LiveGraph::scope)
        paintScope (g, middleArea());
    else if (processor.liveGraph == InspectorProcessor::LiveGraph::harmonics)
        paintHarmonics (g, middleArea());
    else
        paintSpectrum (g, middleArea());

    paintLevels (g, levels);
}

juce::Rectangle<float> LiveView::middleArea() const
{
    auto area = getLocalBounds().withTrimmedTop (controlsHeight).toFloat().reduced (6.0f, 0.0f).withTrimmedBottom (6.0f);
    area.removeFromLeft (area.getHeight() + 6.0f);
    area.removeFromRight (170.0f + 6.0f);
    return area;
}

juce::Rectangle<float> LiveView::harmonicsBox() const
{
    auto box = middleArea().reduced (6.0f, 0.0f).withTrimmedTop (22.0f).withTrimmedBottom (16.0f);
    return box.removeFromLeft (box.getWidth() * 0.55f).withTrimmedLeft (34.0f);
}

float LiveView::barTop (juce::Rectangle<float> box, double db)
{
    return box.getY() + box.getHeight() * (float) (-juce::jlimit (-120.0, 0.0, db) / 120.0);
}

// The generator's sine through the plugin: H2 to H9 as bars (dB against the fundamental), THD and THD+N, and on the
// right the mirrored harmonics: those above half the rate that fold back down between the real ones (aliasing).
void LiveView::paintHarmonics (juce::Graphics& g, juce::Rectangle<float> whole) const
{
    g.setColour (panelColour);
    g.fillRect (whole);
    g.setColour (textColour);
    g.setFont (juce::FontOptions (12.0f, juce::Font::bold));
    const auto title = whole.reduced (6.0f, 3.0f).removeFromTop (16.0f);

    if (frame.toneHz <= 0.0 || frame.inPeak < quiet)
    {
        g.drawText ("Harmonics", title, juce::Justification::centredLeft);
        g.setFont (12.0f);
        g.drawText (frame.toneHz <= 0.0 ? "Pick Sine as the source to see its harmonics" : "No input", whole,
                    juce::Justification::centred);
        return;
    }

    const auto& h = frame.harmonics;
    g.drawText ("Harmonics of " + juce::String (juce::roundToInt (frame.toneHz)) + " Hz     THD "
                    + juce::String (h.thdPercent, 2) + "%   THD+N " + juce::String (h.thdnPercent, 2) + "%",
                title, juce::Justification::centredLeft);

    const auto box = harmonicsBox();
    g.setFont (11.0f);

    for (int db = 0; db >= -120; db -= 20)
    {
        g.setColour (gridColour);
        g.drawHorizontalLine ((int) barTop (box, db), box.getX(), box.getRight());
        g.setColour (textColour.withAlpha (0.6f));
        g.drawText (juce::String (db), juce::Rectangle<float> (box.getX() - 34.0f, barTop (box, db) - 7.0f, 30.0f, 14.0f),
                    juce::Justification::right);
    }

    const auto slot = box.getWidth() / 8.0f;

    for (size_t i = 0; i < h.orders.size(); ++i)
    {
        const auto x = box.getX() + slot * (float) (h.orders[i] - 2);
        const auto top = barTop (box, h.db[i]);
        g.setColour (h.orders[i] % 2 == 0 ? juce::Colour (0xff4da3ff) : outColour);
        g.fillRect (juce::Rectangle<float> (x + slot * 0.2f, top, slot * 0.6f, box.getBottom() - top));
        g.setColour (textColour);
        g.drawText ("H" + juce::String (h.orders[i]), juce::Rectangle<float> (x, box.getBottom() + 1.0f, slot, 14.0f),
                    juce::Justification::centred);
        g.drawText (juce::String (juce::roundToInt (std::max (h.db[i], -199.0))),
                    juce::Rectangle<float> (x, std::max (box.getY(), top - 14.0f), slot, 13.0f), juce::Justification::centred);
    }

    // The mirrored ones, loudest first.
    auto list = whole.reduced (6.0f, 3.0f).withTrimmedTop (22.0f);
    list.removeFromLeft (box.getRight() - whole.getX() + 6.0f);
    g.setColour (mirroredColour);
    g.setFont (juce::FontOptions (12.0f, juce::Font::bold));
    g.drawText ("Mirrored (aliasing)", list.removeFromTop (16.0f), juce::Justification::centredLeft);
    g.setFont (11.0f);
    auto shown = 0;

    for (const auto& m : h.mirrored)
    {
        if (m.db < -100.0 || list.getHeight() < 14.0f)
            break;

        g.drawText ("H" + juce::String (m.order) + " folds to " + juce::String (m.hz / 1000.0, 2) + " kHz: "
                        + juce::String (m.db, 1) + " dB",
                    list.removeFromTop (14.0f), juce::Justification::centredLeft);
        ++shown;
    }

    if (shown == 0)
    {
        g.setColour (textColour.withAlpha (0.7f));
        g.drawText ("none above -100 dB", list.removeFromTop (14.0f), juce::Justification::centredLeft);
    }
}

juce::Rectangle<float> LiveView::scopeBox() const
{
    return middleArea().reduced (6.0f, 0.0f).withTrimmedTop (22.0f).withTrimmedBottom (16.0f);
}

int LiveView::scopeWindow (double sampleRate, Kind kind, double hz)
{
    const auto usesTone = kind == Kind::sine || kind == Kind::twoTones || kind == Kind::ramp || kind == Kind::bursts
                       || kind == Kind::square || kind == Kind::saw || kind == Kind::triangle;
    const auto seconds = kind == Kind::smpte ? 0.04 : usesTone ? juce::jlimit (0.002, 0.04, 3.0 / hz) : 0.02;
    return (int) std::lround (seconds * sampleRate);
}

int LiveView::scopeStart (const std::vector<float>& in, double peak, int window)
{
    auto armed = false;

    for (int i = 1; i + window <= (int) in.size(); ++i)
    {
        armed = armed || in[(size_t) i - 1] < -0.1 * peak;

        if (armed && in[(size_t) i - 1] < 0.0f && in[(size_t) i] >= 0.0f)
            return i;
    }

    return 0;
}

juce::Point<float> LiveView::scopePoint (juce::Rectangle<float> box, int i, int window, double value, double peak)
{
    return { box.getX() + box.getWidth() * (float) i / (float) std::max (1, window - 1),
             box.getCentreY() - (float) (value / std::max (peak, quiet)) * box.getHeight() * 0.45f };
}

// Input (grey) and output (orange) over time, from the input's rising zero crossing, each scaled to its own peak:
// the shapes and the timing are compared (the levels are on the right). Lined up by the latency, like the curve.
void LiveView::paintScope (juce::Graphics& g, juce::Rectangle<float> whole) const
{
    g.setColour (panelColour);
    g.fillRect (whole);
    g.setColour (textColour);
    g.setFont (juce::FontOptions (12.0f, juce::Font::bold));
    g.drawText ("Scope, each to its own peak", whole.reduced (6.0f, 3.0f).removeFromTop (16.0f), juce::Justification::centredLeft);

    const auto box = scopeBox();
    const auto window = scopeWindow (rate, processor.generator.kind.load(), processor.generator.hz.load());
    const auto ms = 1000.0 * (window - 1) / rate;
    const auto step = ms > 20.0 ? 5.0 : (ms > 8.0 ? 2.0 : (ms > 4.0 ? 1.0 : 0.5));

    g.setFont (11.0f);

    for (auto t = 0.0; t <= ms + 1e-9; t += step)
    {
        const auto x = box.getX() + box.getWidth() * (float) (t / ms);
        g.setColour (gridColour);
        g.drawVerticalLine ((int) x, box.getY(), box.getBottom());
        g.setColour (textColour.withAlpha (0.7f));
        g.drawText (juce::String (t, step < 1.0 ? 1 : 0) + (t == 0.0 ? " ms" : ""),
                    juce::Rectangle<float> (x - 20.0f, box.getBottom() + 1.0f, 40.0f, 14.0f), juce::Justification::centred);
    }

    g.setColour (gridColour);

    for (const auto v : { -1.0, 0.0, 1.0 })
        g.drawHorizontalLine ((int) scopePoint (box, 0, window, v, 1.0).y, box.getX(), box.getRight());

    if (frame.inPeak < quiet || (int) frame.in.size() < window)
    {
        g.setColour (textColour);
        g.drawText ("No input", box, juce::Justification::centred);
        return;
    }

    const auto start = scopeStart (frame.in, frame.inPeak, window);

    for (const auto* wave : { &frame.in, &frame.out })
    {
        const auto peak = wave == &frame.in ? frame.inPeak : frame.outPeak;
        juce::Path path;

        for (int i = 0; i < window; ++i)
        {
            const auto point = scopePoint (box, i, window, (*wave)[(size_t) (start + i)], peak);

            if (i == 0)
                path.startNewSubPath (point);
            else
                path.lineTo (point);
        }

        g.setColour (wave == &frame.in ? inColour : outColour);
        g.strokePath (path, juce::PathStrokeType (1.4f));
    }

    g.setFont (12.0f);
    const auto legend = whole.reduced (6.0f, 3.0f).removeFromTop (16.0f);
    g.setColour (outColour);
    g.drawText ("output", legend, juce::Justification::centredRight);
    g.setColour (inColour);
    g.drawText ("input", legend.withTrimmedRight (52.0f), juce::Justification::centredRight);
}

// Each input sample against the output sample it became. Both axes are scaled to their own peak, so the shape fills
// the box at any level: a straight line = only a gain; bent ends = clipping; a loop or a cloud = filters before the
// clipping, or a memory effect (compression, sag).
void LiveView::paintCurve (juce::Graphics& g, juce::Rectangle<float> area) const
{
    g.setColour (panelColour);
    g.fillRect (area);

    // A title above and the scales below, outside the box, so they never cover the curve.
    auto box = area.reduced (6.0f);
    const auto title = box.removeFromTop (16.0f);
    const auto scales = box.removeFromBottom (16.0f);
    box = box.withSizeKeepingCentre (std::min (box.getWidth(), box.getHeight()), std::min (box.getWidth(), box.getHeight()));

    g.setColour (textColour);
    g.setFont (juce::FontOptions (12.0f, juce::Font::bold));
    g.drawText ("Input to output", title, juce::Justification::centredLeft);
    g.setColour (gridColour);
    g.drawRect (box);
    g.drawHorizontalLine ((int) box.getCentreY(), box.getX(), box.getRight());
    g.drawVerticalLine ((int) box.getCentreX(), box.getY(), box.getBottom());
    g.drawLine ({ box.getBottomLeft(), box.getTopRight() }, 1.0f);
    g.setFont (11.0f);

    if (frame.inPeak < quiet)
    {
        g.setColour (textColour);
        g.drawText ("No input", box, juce::Justification::centred);
        return;
    }

    const auto inScale = 1.0 / frame.inPeak;
    const auto outScale = 1.0 / std::max (frame.outPeak, quiet);
    const auto inside = box.reduced (2.0f);
    g.setColour (outColour.withAlpha (0.6f));

    for (size_t i = 0; i < frame.in.size(); ++i)
    {
        const auto x = inside.getCentreX() + (float) (frame.in[i] * inScale) * inside.getWidth() * 0.5f;
        const auto y = inside.getCentreY() - (float) (frame.out[i] * outScale) * inside.getHeight() * 0.5f;
        g.fillRect (x - 0.75f, y - 0.75f, 1.5f, 1.5f);
    }

    g.setColour (textColour.withAlpha (0.8f));
    g.drawText ("in " + dbText (frame.inPeak, "dBFS") + "   out " + dbText (frame.outPeak, "dBFS"), scales,
                juce::Justification::centred);
}

// Input (grey) and output (orange) spectrum, 20 Hz to 20 kHz on a log scale, 0 to -120 dBFS.
void LiveView::paintSpectrum (juce::Graphics& g, juce::Rectangle<float> whole) const
{
    g.setColour (panelColour);
    g.fillRect (whole);

    // The frequencies are written below the lines, not on them.
    auto area = whole.reduced (6.0f, 0.0f).withTrimmedTop (22.0f);
    const auto labels = area.removeFromBottom (16.0f);

    g.setColour (textColour);
    g.setFont (juce::FontOptions (12.0f, juce::Font::bold));
    g.drawText ("Spectrum, dBFS" + (frame.toneHz > 0.0 && frame.inPeak >= quiet
                                        ? "     THD " + juce::String (frame.harmonics.thdPercent, 2) + "%   THD+N "
                                              + juce::String (frame.harmonics.thdnPercent, 2) + "%"
                                        : juce::String()),
                whole.reduced (6.0f, 3.0f).removeFromTop (16.0f), juce::Justification::centredLeft);

    const auto xFor = [area] (double hz) { return area.getX() + area.getWidth() * (float) (std::log10 (hz / 20.0) / 3.0); };
    const auto yFor = [area] (double db) { return area.getY() + area.getHeight() * (float) (-std::max (db, -120.0) / 120.0); };

    g.setFont (11.0f);

    for (const auto hz : { 50.0, 100.0, 200.0, 500.0, 1000.0, 2000.0, 5000.0, 10000.0 })
    {
        g.setColour (gridColour);
        g.drawVerticalLine ((int) xFor (hz), area.getY(), area.getBottom());
        g.setColour (textColour.withAlpha (0.7f));
        g.drawText (hz < 1000.0 ? juce::String ((int) hz) : juce::String ((int) (hz / 1000.0)) + "k",
                    juce::Rectangle<float> (xFor (hz) - 20.0f, labels.getY(), 40.0f, labels.getHeight()),
                    juce::Justification::centred);
    }

    for (int db = -20; db > -120; db -= 20)
    {
        g.setColour (gridColour);
        g.drawHorizontalLine ((int) yFor (db), area.getX(), area.getRight());
        g.setColour (textColour.withAlpha (0.6f));
        g.drawText (juce::String (db), juce::Rectangle<float> (area.getX() + 3.0f, yFor (db) - 14.0f, 40.0f, 14.0f),
                    juce::Justification::left);
    }

    const auto drawSpectrum = [&] (const analysis::Spectrum& s, juce::Colour colour)
    {
        // (Not path.isEmpty(): a path with only its start point still counts as empty.)
        juce::Path path;
        auto started = false;

        for (size_t b = 1; b < s.amplitude.size(); ++b)
        {
            const auto hz = (double) b * s.binHz;

            if (hz < 20.0 || hz > 20000.0)
                continue;

            const juce::Point<float> point (xFor (hz), yFor (analysis::toDb (s.amplitude[b])));

            if (started)
                path.lineTo (point);
            else
                path.startNewSubPath (point);

            started = true;
        }

        g.setColour (colour);
        g.strokePath (path, juce::PathStrokeType (1.2f));
    };

    if (frame.inSpectrum.amplitude.empty())
        return;

    drawSpectrum (frame.inSpectrum, inColour);
    drawSpectrum (frame.outSpectrum, outColour);

    // The generator's sine: each harmonic's number above its peak, and the mirrored ones (aliasing) in blue.
    if (frame.toneHz > 0.0 && frame.inPeak >= quiet)
    {
        const auto& h = frame.harmonics;
        const auto base = analysis::toDb (h.fundamental);
        g.setFont (11.0f);

        const auto mark = [&] (double hz, double db, const juce::String& text, juce::Colour colour)
        {
            if (hz < 20.0 || hz > 20000.0 || db < -110.0)
                return;

            const auto y = yFor (base + db) - 15.0f;
            g.setColour (colour);
            g.drawText (text, juce::Rectangle<float> (xFor (hz) - 15.0f, std::max (area.getY(), y), 30.0f, 13.0f),
                        juce::Justification::centred);
        };

        for (size_t i = 0; i < h.orders.size(); ++i)
            mark (h.orders[i] * frame.toneHz, h.db[i], juce::String (h.orders[i]), outColour.brighter (0.4f));

        for (const auto& m : h.mirrored)
            mark (m.hz, m.db, juce::String (m.order), mirroredColour);
    }

    g.setFont (12.0f);
    const auto legend = whole.reduced (6.0f, 3.0f).removeFromTop (16.0f);
    g.setColour (outColour);
    g.drawText ("output", legend, juce::Justification::centredRight);
    g.setColour (inColour);
    g.drawText ("input", legend.withTrimmedRight (52.0f), juce::Justification::centredRight);
}

void LiveView::paintLevels (juce::Graphics& g, juce::Rectangle<float> area) const
{
    g.setColour (panelColour);
    g.fillRect (area);

    // A small name and a big number for each.
    const auto silent = frame.inPeak < quiet;
    const std::pair<juce::String, juce::String> items[] {
        { "Input peak", dbText (frame.inPeak, "dBFS") },
        { "Output peak", dbText (frame.outPeak, "dBFS") },
        { "Gain (RMS)", silent ? juce::String ("--") : dbText (frame.outRms / frame.inRms, "dB") },
        { "Latency", juce::String (processor.liveTap.getLatency()) + " samples" },
    };

    auto rows = area.reduced (10.0f, 6.0f);

    for (const auto& [name, value] : items)
    {
        auto row = rows.removeFromTop (rows.getHeight() / 4.0f > 44.0f ? 44.0f : rows.getHeight() / 4.0f);
        g.setColour (textColour.withAlpha (0.6f));
        g.setFont (11.0f);
        g.drawText (name, row.removeFromTop (14.0f), juce::Justification::left);
        g.setColour (name.startsWith ("Output") ? outColour : textColour);
        g.setFont (juce::FontOptions (18.0f, juce::Font::bold));
        g.drawText (value, row.removeFromTop (22.0f), juce::Justification::left);
    }
}
