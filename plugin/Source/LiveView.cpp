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
        slider->setTextValueSuffix (" Hz");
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

    if (isFile)
    {
        level.setRange (-24.0, 24.0, 0.1);
        level.setTextValueSuffix (" dB gain");
        level.setValue (generator.fileGainDb.load(), juce::dontSendNotification);
    }
    else
    {
        level.setRange (-60.0, 6.0, 0.1);
        level.setTextValueSuffix (" dBFS peak");
        level.setValue (generator.levelDb.load(), juce::dontSendNotification);
    }

    resized();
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
    auto row = getLocalBounds().removeFromTop (controlsHeight).reduced (6, 4);
    source.setBounds (row.removeFromLeft (200));
    row.removeFromLeft (6);

    if (loadFileButton.isVisible())
    {
        loadFileButton.setBounds (row.removeFromLeft (100));
        row.removeFromLeft (6);
        level.setBounds (row.removeFromLeft (170));
        row.removeFromLeft (6);
        fileName.setBounds (row);
        return;
    }

    frequency.setBounds (row.removeFromLeft (150));
    row.removeFromLeft (6);
    frequency2.setBounds (row.removeFromLeft (150));
    row.removeFromLeft (6);
    level.setBounds (row.removeFromLeft (170));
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
    g.setColour (gridColour);
    g.drawHorizontalLine ((int) area.getCentreY(), area.getX(), area.getRight());
    g.drawVerticalLine ((int) area.getCentreX(), area.getY(), area.getBottom());
    g.drawLine ({ area.getBottomLeft(), area.getTopRight() }, 1.0f);
    g.setFont (12.0f);

    if (frame.inPeak < quiet)
    {
        g.setColour (textColour);
        g.drawText ("No input", area, juce::Justification::centred);
        return;
    }

    const auto inScale = 1.0 / frame.inPeak;
    const auto outScale = 1.0 / std::max (frame.outPeak, quiet);
    const auto box = area.reduced (4.0f);
    g.setColour (outColour.withAlpha (0.6f));

    for (size_t i = 0; i < frame.in.size(); ++i)
    {
        const auto x = box.getCentreX() + (float) (frame.in[i] * inScale) * box.getWidth() * 0.5f;
        const auto y = box.getCentreY() - (float) (frame.out[i] * outScale) * box.getHeight() * 0.5f;
        g.fillRect (x - 0.75f, y - 0.75f, 1.5f, 1.5f);
    }

    g.setColour (textColour);
    g.drawText ("out " + dbText (frame.outPeak, "dBFS"), area.reduced (4.0f), juce::Justification::topLeft);
    g.drawText ("in " + dbText (frame.inPeak, "dBFS"), area.reduced (4.0f), juce::Justification::bottomRight);
}

// Input (grey) and output (orange) spectrum, 20 Hz to 20 kHz on a log scale, 0 to -120 dBFS.
void LiveView::paintSpectrum (juce::Graphics& g, juce::Rectangle<float> area) const
{
    g.setColour (panelColour);
    g.fillRect (area);

    const auto xFor = [area] (double hz) { return area.getX() + area.getWidth() * (float) (std::log10 (hz / 20.0) / 3.0); };
    const auto yFor = [area] (double db) { return area.getY() + area.getHeight() * (float) (-std::max (db, -120.0) / 120.0); };

    g.setFont (11.0f);

    for (const auto hz : { 100.0, 1000.0, 10000.0 })
    {
        g.setColour (gridColour);
        g.drawVerticalLine ((int) xFor (hz), area.getY(), area.getBottom());
        g.setColour (textColour.withAlpha (0.6f));
        g.drawText (hz < 1000.0 ? "100 Hz" : juce::String ((int) (hz / 1000.0)) + " kHz",
                    juce::Rectangle<float> (xFor (hz) + 3.0f, area.getBottom() - 15.0f, 60.0f, 14.0f),
                    juce::Justification::left);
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
    g.setColour (inColour);
    g.drawText ("input", area.reduced (6.0f, 4.0f), juce::Justification::topRight);
    g.setColour (outColour);
    g.drawText ("output", area.reduced (6.0f, 4.0f).withTrimmedTop (15.0f), juce::Justification::topRight);
}

void LiveView::paintLevels (juce::Graphics& g, juce::Rectangle<float> area) const
{
    g.setColour (panelColour);
    g.fillRect (area);
    g.setColour (textColour);
    g.setFont (13.0f);

    const auto silent = frame.inPeak < quiet;
    const juce::StringArray lines {
        "Input peak   " + dbText (frame.inPeak, "dBFS"),
        "Output peak  " + dbText (frame.outPeak, "dBFS"),
        "Gain (RMS)   " + (silent ? juce::String ("--") : dbText (frame.outRms / frame.inRms, "dB")),
        "Latency      " + juce::String (processor.liveTap.getLatency()) + " samples",
    };

    auto row = area.reduced (8.0f).removeFromTop (20.0f);

    for (const auto& line : lines)
    {
        g.drawText (line, row, juce::Justification::left);
        row.translate (0.0f, 22.0f);
    }
}
