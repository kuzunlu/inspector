#include "MeasurePanel.h"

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

    resultsText.setMultiLine (true);
    resultsText.setReadOnly (true);
    resultsText.setScrollbarsShown (true);
    resultsText.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 13.0f, juce::Font::plain)));
    resultsText.setText ("Measure plays test signals through the plugin (offline, not in real time) and shows what "
                         "comes out. Set the plugin's knobs first. Live audio is silent while it measures.");

    for (auto* c : std::initializer_list<juce::Component*> { &rateLabel, &rateBox, &blockLabel, &blockBox, &startButton,
                                                              &progressLabel, &resultsText })
        addAndMakeVisible (c);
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
    resultsText.setBounds (area);

    rateLabel.setBounds (left.removeFromTop (20));
    rateBox.setBounds (left.removeFromTop (26));
    left.removeFromTop (6);
    blockLabel.setBounds (left.removeFromTop (20));
    blockBox.setBounds (left.removeFromTop (26));
    left.removeFromTop (12);
    startButton.setBounds (left.removeFromTop (30));
    left.removeFromTop (6);
    progressLabel.setBounds (left.removeFromTop (40));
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

void MeasurePanel::timerCallback()
{
    const auto busy = processor.isMeasuring();
    startButton.setButtonText (busy ? "Cancel" : "Measure");
    rateBox.setEnabled (! busy);
    blockBox.setEnabled (! busy);

    if (busy)
        progressLabel.setText ("Measuring " + juce::String (juce::roundToInt (100.0 * processor.getMeasureProgress())) + "%",
                               juce::dontSendNotification);

    const auto results = processor.getResults();

    if (results != nullptr && results != shownResults)
    {
        shownResults = results;
        resultsText.setText (results->summary());
        progressLabel.setText (results->cancelled ? "Cancelled" : "Done", juce::dontSendNotification);
    }
}
