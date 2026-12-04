#include "MeasurePanel.h"

#include "Report.h"

#include <array>

namespace
{
const int rates[] { 44100, 48000, 88200, 96000 };

// The "More settings" box: the speed, the steps' levels and times, and the level sweeps' range. It edits the settings
// directly.
class DynamicsBox final : public juce::Component
{
public:
    explicit DynamicsBox (measure::Settings& s)
    {
        speed.addItem ("Speed: fast (offline)", 1);
        speed.addItem ("Speed: real time", 2);
        speed.addItem ("Speed: 2 x real time", 3);
        speed.addItem ("Speed: 4 x real time", 4);
        speed.setSelectedId (s.speed >= 4.0 ? 4 : s.speed >= 2.0 ? 3 : s.speed >= 1.0 ? 2 : 1, juce::dontSendNotification);
        speed.onChange = [this, &s] { s.speed = std::array<double, 4> { 0.0, 1.0, 2.0, 4.0 }[(size_t) speed.getSelectedId() - 1]; };
        addAndMakeVisible (speed);
        add ("Steps: low level", "dBFS", -80.0, 0.0, 1.0, s.stepLowDb, [&s] (double v) { s.stepLowDb = v; });
        add ("Steps: high level", "dBFS", -60.0, 6.0, 1.0, s.stepHighDb, [&s] (double v) { s.stepHighDb = v; });
        add ("Steps: low for", "s", 0.2, 5.0, 0.1, s.stepLowSeconds, [&s] (double v) { s.stepLowSeconds = v; });
        add ("Steps: high for", "s", 0.2, 5.0, 0.1, s.stepHighSeconds, [&s] (double v) { s.stepHighSeconds = v; });
        add ("Steps: low again for", "s", 0.2, 5.0, 0.1, s.stepBackSeconds, [&s] (double v) { s.stepBackSeconds = v; });
        add ("Level sweeps from", "dBFS", -100.0, -40.0, 1.0, s.sweepFromDb, [&s] (double v) { s.sweepFromDb = (int) v; });
        add ("Level sweeps to", "dBFS", -20.0, 12.0, 1.0, s.sweepToDb, [&s] (double v) { s.sweepToDb = (int) v; });
        setSize (300, 8 + 30 * ((int) sliders.size() + 1));
    }

    void resized() override
    {
        auto area = getLocalBounds().reduced (4);
        speed.setBounds (area.removeFromTop (30).reduced (0, 2));

        for (auto& slider : sliders)
            slider->setBounds (area.removeFromTop (30).reduced (0, 2));
    }

private:
    void add (const juce::String& name, const juce::String& unit, double lo, double hi, double step, double value,
              std::function<void (double)> onChange)
    {
        auto slider = std::make_unique<juce::Slider> (juce::Slider::LinearBar, juce::Slider::TextBoxLeft);
        slider->setRange (lo, hi, step);
        slider->setValue (value, juce::dontSendNotification);
        slider->textFromValueFunction = [name, unit, step] (double v) { return name + "  " + juce::String (v, step < 1.0 ? 1 : 0) + " " + unit; };
        slider->valueFromTextFunction = [] (const juce::String& text) { return text.retainCharacters ("0123456789.-").getDoubleValue(); };
        slider->updateText();
        auto* raw = slider.get();
        slider->onValueChange = [raw, onChange] { onChange (raw->getValue()); };
        addAndMakeVisible (*slider);
        sliders.push_back (std::move (slider));
    }

    juce::ComboBox speed;
    std::vector<std::unique_ptr<juce::Slider>> sliders;
};
const int blocks[] { 32, 64, 128, 256, 512, 1024, 2048, 4096 };
} // namespace

MeasurePanel::MeasurePanel (InspectorProcessor& p)
    : processor (p)
{
    setOpaque (true);

    for (const auto rate : rates)
        rateBox.addItem (juce::String (rate) + " Hz", rate);

    for (const auto block : blocks)
        blockBox.addItem (juce::String (block), block);

    rateBox.setSelectedId ((int) processor.measureSettings.sampleRate, juce::dontSendNotification);
    blockBox.setSelectedId (processor.measureSettings.blockSize, juce::dontSendNotification);
    rateBox.onChange = [this] { processor.measureSettings.sampleRate = rateBox.getSelectedId(); };
    blockBox.onChange = [this] { processor.measureSettings.blockSize = blockBox.getSelectedId(); };
    startButton.onClick = [this] { startOrCancel(); };
    saveButton.onClick = [this] { saveReport(); };
    showButton.onClick = [this] { lastReport.revealToUser(); };
    holdButton.onClick = [this] { holdOrClear(); };
    dynamicsButton.onClick = [this] { showDynamics(); };
    rateBox.setTooltip ("The sample rate the plugins run at while measuring");
    blockBox.setTooltip ("The block size the plugins get while measuring");
    dynamicsButton.setTooltip ("The speed (offline or real time), the step test's levels and times, and the level sweeps' range");
    startButton.setTooltip ("Start measuring, or cancel. Live audio is silent while it runs.");
    repeatButton.setTooltip ("Measure only the response, again and again: the graphs follow the plugin's knobs as you turn them");
    holdButton.setTooltip ("Hold as B: keep these results to compare with the next measuring (B is drawn dimmer and dashed). "
                           "Clear B: forget them.");
    differenceButton.setTooltip ("Draw A minus B instead of both");
    saveButton.setTooltip ("Save the graphs (PNG), the numbers (report.txt) and the data (CSV) in a new folder in "
                           "Documents\\Inspector reports");
    showButton.setTooltip ("Open the folder of the last saved report");
    differenceButton.onClick = [this] { resultsView.setDifference (differenceButton.getToggleState()); };
    repeatButton.onClick = [this]
    {
        if (repeatButton.getToggleState() && ! processor.isMeasuring())
            startQuick();
    };
    saveButton.setEnabled (false);
    showButton.setEnabled (false);
    progressLabel.setJustificationType (juce::Justification::topLeft);
    progressLabel.setMinimumHorizontalScale (1.0f);  // wrap long text to more lines instead of squeezing it

    resultsView.setText ("Measure plays test signals through the plugin (offline, not in real time) and shows what "
                         "comes out. Set the plugin's knobs first. Live audio is silent while it measures.\n\n"
                         "Save report puts the graphs, the numbers and the data (CSV) in a new folder in\n"
                         + report::defaultParent().getFullPathName() + "\n(outside any project, on purpose).");

    for (auto* c : std::initializer_list<juce::Component*> { &rateLabel, &rateBox, &blockLabel, &blockBox, &startButton,
                                                              &progressLabel, &holdButton, &saveButton, &showButton, &repeatButton,
                                                              &dynamicsButton, &differenceButton,
                                                              &resultsView })
        addAndMakeVisible (c);

    addChildComponent (progressBar);  // only while measuring

    resultsView.setHeld (processor.held);
    timerCallback();
    updateHoldButton();  // show results that are already there (the window was closed and opened again)
}

void MeasurePanel::paint (juce::Graphics& g)
{
    g.fillAll (juce::Colour (0xff1e1e1e));
}

void MeasurePanel::resized()
{
    auto area = getLocalBounds().reduced (6);
    auto left = area.removeFromLeft (170);
    area.removeFromLeft (6);
    resultsView.setBounds (area);

    rateLabel.setBounds (left.removeFromTop (20));
    rateBox.setBounds (left.removeFromTop (26));
    left.removeFromTop (6);
    blockLabel.setBounds (left.removeFromTop (20));
    blockBox.setBounds (left.removeFromTop (26));
    left.removeFromTop (6);
    dynamicsButton.setBounds (left.removeFromTop (26));
    left.removeFromTop (12);
    startButton.setBounds (left.removeFromTop (30));
    left.removeFromTop (4);
    repeatButton.setBounds (left.removeFromTop (24));
    left.removeFromTop (4);
    progressBar.setBounds (left.removeFromTop (20));
    left.removeFromTop (4);

    // The buttons at the bottom first: the progress text gets what is left between.
    showButton.setBounds (left.removeFromBottom (28));
    left.removeFromBottom (6);
    saveButton.setBounds (left.removeFromBottom (28));
    left.removeFromBottom (12);
    differenceButton.setBounds (left.removeFromBottom (24));
    left.removeFromBottom (2);
    holdButton.setBounds (left.removeFromBottom (28));
    left.removeFromBottom (4);
    progressLabel.setBounds (left);
}

void MeasurePanel::visibilityChanged()
{
    if (isShowing())
        startTimerHz (10);
    else
        stopTimer();
}

void MeasurePanel::startOrCancel()
{
    if (processor.isMeasuring())
    {
        repeatButton.setToggleState (false, juce::dontSendNotification);
        processor.cancelMeasuring();
        return;
    }

    repeatButton.setToggleState (false, juce::dontSendNotification);
    auto settings = processor.measureSettings;
    settings.quick = false;
    const auto error = processor.startMeasuring (settings);
    progressLabel.setText (error, juce::dontSendNotification);
}

void MeasurePanel::showDynamics()
{
    juce::CallOutBox::launchAsynchronously (std::make_unique<DynamicsBox> (processor.measureSettings),
                                            dynamicsButton.getScreenBounds(), nullptr);
}

void MeasurePanel::startQuick()
{
    auto settings = processor.measureSettings;
    settings.quick = true;
    const auto error = processor.startMeasuring (settings);

    if (error.isNotEmpty())
    {
        repeatButton.setToggleState (false, juce::dontSendNotification);
        progressLabel.setText (error, juce::dontSendNotification);
    }
}

bool MeasurePanel::shouldRepeat (bool repeatOn, const measure::Results& last)
{
    return repeatOn && last.settings.quick && ! last.cancelled && last.error.isEmpty();
}

void MeasurePanel::saveReport()
{
    if (shownResults == nullptr)
        return;

    const auto folder = report::newFolder (*shownResults);
    const auto error = report::save (*shownResults, folder);

    if (error.isEmpty())
    {
        lastReport = folder;
        showButton.setEnabled (true);
    }

    progressLabel.setText (error.isEmpty() ? "Saved: " + folder.getFileName() : error, juce::dontSendNotification);
}

void MeasurePanel::holdOrClear()
{
    processor.held = processor.held == nullptr ? shownResults : nullptr;
    resultsView.setHeld (processor.held);
    updateHoldButton();
}

void MeasurePanel::updateHoldButton()
{
    holdButton.setButtonText (processor.held == nullptr ? "Hold as B" : "Clear B");
    differenceButton.setEnabled (processor.held != nullptr);
    holdButton.setEnabled (processor.held != nullptr
                           || (shownResults != nullptr && shownResults->error.isEmpty() && ! shownResults->cancelled));
}

void MeasurePanel::timerCallback()
{
    const auto busy = processor.isMeasuring();
    startButton.setButtonText (busy ? "Cancel" : "Measure");
    rateBox.setEnabled (! busy);
    blockBox.setEnabled (! busy);

    progress = processor.getMeasureProgress();
    progressBar.setVisible (busy);

    if (busy)
        progressLabel.setText ("Measuring... live audio is silent until it is done.", juce::dontSendNotification);

    const auto results = processor.getResults();

    if (results != nullptr && results != shownResults)
    {
        shownResults = results;
        resultsView.setHeld (processor.held);  // measuring both chains makes chain 2 the new B
        resultsView.setResults (results);
        saveButton.setEnabled (results->error.isEmpty() && ! results->cancelled && ! results->settings.quick);
        updateHoldButton();
        progressLabel.setText (results->cancelled ? juce::String ("Cancelled")
                                                  : "Done: " + results->pluginName + " at "
                                                        + juce::String (results->settings.sampleRate / 1000.0, 1) + " kHz"
                                                        + (results->settings.quick ? " (quick)" : ""),
                               juce::dontSendNotification);

        if (! busy && shouldRepeat (repeatButton.getToggleState(), *results))
            startQuick();
    }
}
