#include "LiveView.h"

namespace
{
const juce::Colour panelColour (0xff262626), gridColour (0xff3a3a3a), textColour (0xffd0d0d0);
const juce::Colour inColour (0xff9a9a9a), outColour (0xffff9933);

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

    loadFileButton.onClick = [this] { chooseFile(); };
    fileName.setText (generator.getFile().getFileName(), juce::dontSendNotification);

    for (auto* c : std::initializer_list<juce::Component*> { &source, &frequency, &frequency2, &level, &loadFileButton,
                                                              &fileName })
        addChildComponent (c);

    source.setVisible (true);
    sourceChanged();
}

void LiveView::sourceChanged()
{
    auto& generator = processor.generator;
    const auto kind = (Kind) (source.getSelectedId() - 1);
    generator.kind = kind;

    const auto isFile = kind == Kind::file;
    frequency.setVisible (kind != Kind::input && ! isFile);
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

LiveFrame LiveView::analyse (std::vector<float> in, std::vector<float> out, double sampleRate)
{
    LiveFrame f;
    const auto n = (int) in.size();
    f.inPeak = analysis::peak (in.data(), n);
    f.outPeak = analysis::peak (out.data(), n);
    f.inRms = analysis::rms (in.data(), n);
    f.outRms = analysis::rms (out.data(), n);
    f.inSpectrum = analysis::spectrum (in.data(), n, sampleRate);
    f.outSpectrum = analysis::spectrum (out.data(), n, sampleRate);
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
    if (! processor.liveTap.read (in, out, samples))
        return;

    const auto rate = processor.getSampleRate() > 0.0 ? processor.getSampleRate() : 48000.0;
    frame = analyse (in, out, rate);
    repaint();
}

void LiveView::paint (juce::Graphics& g)
{
    g.fillAll (juce::Colour (0xff1e1e1e));
    auto area = getLocalBounds().withTrimmedTop (controlsHeight).toFloat().reduced (6.0f, 0.0f).withTrimmedBottom (6.0f);
    const auto curve = area.removeFromLeft (area.getHeight());
    area.removeFromLeft (6.0f);
    const auto levels = area.removeFromRight (170.0f);
    area.removeFromRight (6.0f);

    paintCurve (g, curve);
    paintSpectrum (g, area);
    paintLevels (g, levels);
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
    g.drawText ("Spectrum, dBFS", whole.reduced (6.0f, 3.0f).removeFromTop (16.0f), juce::Justification::centredLeft);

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
