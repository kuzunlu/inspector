#include "MeasurePanel.h"

#include "Report.h"

namespace
{
const int rates[] { 44100, 48000, 88200, 96000 };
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
    saveButton.setEnabled (false);
    showButton.setEnabled (false);
    progressLabel.setJustificationType (juce::Justification::topLeft);
    progressLabel.setMinimumHorizontalScale (1.0f);  // wrap long text to more lines instead of squeezing it

    resultsView.setText ("Measure plays test signals through the plugin (offline, not in real time) and shows what "
                         "comes out. Set the plugin's knobs first. Live audio is silent while it measures.\n\n"
                         "Save report puts the graphs, the numbers and the data (CSV) in a new folder in\n"
                         + report::defaultParent().getFullPathName() + "\n(outside any project, on purpose).");

    for (auto* c : std::initializer_list<juce::Component*> { &rateLabel, &rateBox, &blockLabel, &blockBox, &startButton,
                                                              &progressLabel, &holdButton, &saveButton, &showButton,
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
    left.removeFromTop (12);
    startButton.setBounds (left.removeFromTop (30));
    left.removeFromTop (6);
    progressBar.setBounds (left.removeFromTop (20));
    left.removeFromTop (4);
    progressLabel.setBounds (left.removeFromTop (70));
    showButton.setBounds (left.removeFromBottom (28));
    left.removeFromBottom (6);
    saveButton.setBounds (left.removeFromBottom (28));
    left.removeFromBottom (12);
    holdButton.setBounds (left.removeFromBottom (28));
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
        processor.cancelMeasuring();
        return;
    }

    const auto error = processor.startMeasuring (processor.measureSettings);
    progressLabel.setText (error, juce::dontSendNotification);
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
        resultsView.setResults (results);
        saveButton.setEnabled (results->error.isEmpty() && ! results->cancelled);
        updateHoldButton();
        progressLabel.setText (results->cancelled ? juce::String ("Cancelled")
                                                  : "Done: " + results->pluginName + " at "
                                                        + juce::String (results->settings.sampleRate / 1000.0, 1) + " kHz",
                               juce::dontSendNotification);
    }
}
