#include "PluginEditor.h"

#include "Report.h"

namespace
{
// "On" must be easy to see: the playing chain green, the shown plugin and the chosen comparing orange.
const juce::Colour playingColour (0xff2e7d32), chosenColour (0xffb36b00);
} // namespace

//==============================================================================
ChainStrip::ChainStrip (InspectorProcessor& p)
    : processor (p)
{
    for (int c = 0; c < 2; ++c)
    {
        plays[(size_t) c] = std::make_unique<juce::TextButton> (juce::String::fromUTF8 ("\xe2\x96\xb6 ") + juce::String (c + 1));
        plays[(size_t) c]->setTooltip ("Live audio goes through this chain");
        plays[(size_t) c]->onClick = [this, c] { processor.setPlaying (c); };
        plays[(size_t) c]->setColour (juce::TextButton::buttonOnColourId, playingColour);
        addAndMakeVisible (*plays[(size_t) c]);

        adds[(size_t) c] = std::make_unique<juce::TextButton> ("+ Add");
        adds[(size_t) c]->onClick = [this, c] { if (onAdd != nullptr) onAdd (c, *adds[(size_t) c]); };
        addAndMakeVisible (*adds[(size_t) c]);
    }

    bothButton = std::make_unique<juce::TextButton> ("1|2");
    differenceButton = std::make_unique<juce::TextButton> ("1 - 2");
    bothButton->onClick = [this] { processor.compare = InspectorProcessor::Compare::both; refresh(); };
    differenceButton->onClick = [this] { processor.compare = InspectorProcessor::Compare::difference; refresh(); };
    bothButton->setColour (juce::TextButton::buttonOnColourId, chosenColour);
    differenceButton->setColour (juce::TextButton::buttonOnColourId, chosenColour);
    addChildComponent (*bothButton);
    addChildComponent (*differenceButton);
    refresh();
}

juce::TextButton* ChainStrip::nameButton (int chain, int index) const
{
    return index >= 0 && index < (int) slots[(size_t) chain].size() ? slots[(size_t) chain][(size_t) index].name.get() : nullptr;
}

juce::TextButton* ChainStrip::bypassButton (int chain, int index) const
{
    return index >= 0 && index < (int) slots[(size_t) chain].size() ? slots[(size_t) chain][(size_t) index].bypass.get() : nullptr;
}

juce::TextButton* ChainStrip::removeButton (int chain, int index) const
{
    return index >= 0 && index < (int) slots[(size_t) chain].size() ? slots[(size_t) chain][(size_t) index].remove.get() : nullptr;
}

void ChainStrip::refresh()
{
    for (int c = 0; c < 2; ++c)
    {
        auto& row = slots[(size_t) c];
        const auto& chain = processor.getChain (c);
        row.clear();

        // A slot button's click changes the chains, which builds these buttons again: deleting the button whose click
        // is still running. So the clicks only post their action, to run right after.
        const auto later = [this] (std::function<void()> action)
        {
            juce::MessageManager::callAsync ([strip = juce::Component::SafePointer<ChainStrip> (this), action]
            {
                if (strip != nullptr)
                    action();
            });
        };

        for (int i = 0; i < chain.size(); ++i)
        {
            SlotButtons b;
            b.name = std::make_unique<juce::TextButton> (chain.slot (i).plugin->getName());
            b.name->setToggleState (processor.shownChain == c && processor.shownIndex == i, juce::dontSendNotification);
            b.name->setTooltip ("Show its window");
            b.name->setColour (juce::TextButton::buttonOnColourId, chosenColour);
            b.name->onClick = [this, later, c, i] { later ([this, c, i] { if (onShow != nullptr) onShow (c, i); }); };

            b.bypass = std::make_unique<juce::TextButton> ("M");
            b.bypass->setTooltip ("Bypass (mute) this plugin");
            b.bypass->setToggleState (chain.slot (i).bypassed, juce::dontSendNotification);
            b.bypass->setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xffb04040));
            b.bypass->onClick = [this, later, c, i]
            {
                later ([this, c, i]
                {
                    if (i < processor.getChain (c).size())
                        processor.setPluginBypassed (c, i, ! processor.getChain (c).slot (i).bypassed);
                });
            };

            b.remove = std::make_unique<juce::TextButton> ("X");
            b.remove->setTooltip ("Remove this plugin");
            b.remove->onClick = [this, later, c, i] { later ([this, c, i] { processor.removePlugin (c, i); }); };

            for (auto* button : { b.name.get(), b.bypass.get(), b.remove.get() })
                addAndMakeVisible (*button);

            row.push_back (std::move (b));
        }

        adds[(size_t) c]->setVisible (! chain.full());
        plays[(size_t) c]->setToggleState (processor.getPlaying() == c, juce::dontSendNotification);
    }

    const auto two = ! processor.getChain (1).empty();
    bothButton->setVisible (two);
    differenceButton->setVisible (two);
    bothButton->setToggleState (processor.compare == InspectorProcessor::Compare::both, juce::dontSendNotification);
    differenceButton->setToggleState (processor.compare == InspectorProcessor::Compare::difference, juce::dontSendNotification);
    resized();
    repaint();
}

void ChainStrip::resized()
{
    for (int c = 0; c < 2; ++c)
    {
        auto row = getLocalBounds().removeFromTop (rowHeight * (c + 1)).removeFromBottom (rowHeight).reduced (4, 3);
        plays[(size_t) c]->setBounds (row.removeFromLeft (44));
        row.removeFromLeft (8);

        if (c == 1)
        {
            differenceButton->setBounds (row.removeFromRight (56));
            row.removeFromRight (2);
            bothButton->setBounds (row.removeFromRight (48));
            row.removeFromRight (70);  // "Measure:"
        }

        for (auto& b : slots[(size_t) c])
        {
            b.name->setBounds (row.removeFromLeft (100));
            b.bypass->setBounds (row.removeFromLeft (24));
            b.remove->setBounds (row.removeFromLeft (24));
            row.removeFromLeft (8);
        }

        adds[(size_t) c]->setBounds (row.removeFromLeft (64));
    }
}

void ChainStrip::paint (juce::Graphics& g)
{
    g.fillAll (juce::Colour (0xff262626));

    if (bothButton->isVisible())
    {
        g.setColour (juce::Colour (0xffd0d0d0));
        g.setFont (12.0f);
        g.drawText ("Measure:", juce::Rectangle<int> (bothButton->getX() - 68, bothButton->getY(), 64, bothButton->getHeight()),
                    juce::Justification::centredRight);
    }
}

//==============================================================================
InspectorEditor::InspectorEditor (InspectorProcessor& p)
    : AudioProcessorEditor (p), processor (p)
{
    bypassButton.setClickingTogglesState (true);
    bypassButton.setToggleState (processor.bypassed.load(), juce::dontSendNotification);
    bypassButton.onClick = [this] { processor.bypassed = bypassButton.getToggleState(); };
    liveButton.onClick = [this] { showPanel (processor.panel == Panel::live ? Panel::none : Panel::live); };
    measureButton.onClick = [this] { showPanel (processor.panel == Panel::measure ? Panel::none : Panel::measure); };
    snapshotButton.onClick = [this]
    {
        const auto file = saveSnapshot (report::defaultParent().getChildFile ("Snapshots"));
        status.setText (file == juce::File() ? juce::String ("Could not save the snapshot") : "Snapshot saved: " + file.getFullPathName(),
                        juce::dontSendNotification);
    };
    strip.onShow = [this] (int chain, int index) { showPlugin (chain, index); };
    strip.onAdd = [this] (int chain, juce::Component& button) { showLoadMenu (chain, button); };

    addAndMakeVisible (bypassButton);
    addAndMakeVisible (liveButton);
    addAndMakeVisible (measureButton);
    addAndMakeVisible (snapshotButton);
    addAndMakeVisible (status);
    addAndMakeVisible (strip);
    addChildComponent (liveView);
    addChildComponent (measurePanel);

    pluginChanged();
    showPanel (processor.panel);
}

void InspectorEditor::showPanel (Panel panel)
{
    processor.panel = panel;
    liveButton.setToggleState (panel == Panel::live, juce::dontSendNotification);
    measureButton.setToggleState (panel == Panel::measure, juce::dontSendNotification);
    liveView.setVisible (panel == Panel::live);
    measurePanel.setVisible (panel == Panel::measure);
    updateSize();
}

int InspectorEditor::panelHeight() const
{
    switch (processor.panel)
    {
        case Panel::live:    return liveHeight;
        case Panel::measure: return measureHeight;
        case Panel::none:    break;
    }

    return 0;
}

InspectorEditor::~InspectorEditor()
{
    pluginChanging();
}

void InspectorEditor::paint (juce::Graphics& g)
{
    g.fillAll (juce::Colour (0xff1e1e1e));
    g.setColour (juce::Colour (0xff2d2d2d));
    g.fillRect (0, 0, getWidth(), barHeight);

    if (pluginEditor == nullptr)
    {
        auto area = getLocalBounds().withTrimmedTop (topHeight());
        area.removeFromBottom (panelHeight());

        g.setColour (juce::Colours::white);
        g.setFont (20.0f);
        g.drawText (juce::String ("Inspector ") + INSPECTOR_VERSION, area, juce::Justification::centred);
    }
}

void InspectorEditor::resized()
{
    auto bar = getLocalBounds().removeFromTop (barHeight).reduced (4);
    bypassButton.setBounds (bar.removeFromLeft (70));
    bar.removeFromLeft (4);
    liveButton.setBounds (bar.removeFromLeft (60));
    bar.removeFromLeft (4);
    measureButton.setBounds (bar.removeFromLeft (80));
    bar.removeFromLeft (4);
    snapshotButton.setBounds (bar.removeFromRight (90));
    bar.removeFromRight (4);
    bar.removeFromLeft (4);
    status.setBounds (bar);
    strip.setBounds (0, barHeight, getWidth(), 2 * ChainStrip::rowHeight);
    liveView.setBounds (getLocalBounds().removeFromBottom (liveHeight));
    measurePanel.setBounds (getLocalBounds().removeFromBottom (measureHeight));

    if (pluginEditor != nullptr)
        pluginEditor->setTopLeftPosition (0, topHeight());
}

void InspectorEditor::pluginChanging()
{
    if (pluginEditor != nullptr)
    {
        pluginEditor->removeComponentListener (this);
        pluginEditor.reset();
    }
}

void InspectorEditor::pluginChanged()
{
    // The shown plugin: the one chosen, or else the first there is.
    auto* plugin = processor.getPlugin (processor.shownChain, processor.shownIndex);

    for (int c = 0; c < 2 && plugin == nullptr; ++c)
        if ((plugin = processor.getPlugin (c, 0)) != nullptr)
        {
            processor.shownChain = c;
            processor.shownIndex = 0;
        }

    if (plugin != nullptr)
    {
        pluginEditor.reset (plugin->hasEditor() ? plugin->createEditorAndMakeActive() : nullptr);

        if (pluginEditor == nullptr)
            pluginEditor = std::make_unique<juce::GenericAudioProcessorEditor> (*plugin);

        addAndMakeVisible (*pluginEditor);
        pluginEditor->addComponentListener (this);
    }

    chainsChanged();
    updateSize();
}

void InspectorEditor::chainsChanged()
{
    strip.refresh();
    bypassButton.setEnabled (! processor.getChain (0).empty() || ! processor.getChain (1).empty());

    if (processor.getLoadError().isNotEmpty())
        status.setText (processor.getLoadError(), juce::dontSendNotification);
    else if (auto* plugin = processor.getPlugin (processor.shownChain, processor.shownIndex))
        status.setText ("Chain " + juce::String (processor.shownChain + 1) + ": " + plugin->getName() + "     (playing: chain "
                            + juce::String (processor.getPlaying() + 1) + ")",
                        juce::dontSendNotification);
    else
        status.setText ("No plugins: the audio passes through unchanged. Add one with + Add.", juce::dontSendNotification);
}

void InspectorEditor::showPlugin (int chain, int index)
{
    if (processor.getPlugin (chain, index) == nullptr)
        return;

    pluginChanging();
    processor.shownChain = chain;
    processor.shownIndex = index;
    pluginChanged();
}

juce::File InspectorEditor::saveSnapshot (const juce::File& folder)
{
    juce::Component* shown = liveView.isVisible() ? static_cast<juce::Component*> (&liveView)
                           : measurePanel.isVisible() ? static_cast<juce::Component*> (&measurePanel)
                                                       : static_cast<juce::Component*> (this);
    const auto image = shown->createComponentSnapshot (shown->getLocalBounds(), false, 1.0f);
    const auto name = juce::File::createLegalFileName ((processor.getPlugin() != nullptr ? processor.getPlugin()->getName() : juce::String ("Inspector"))
                                                       + " " + juce::Time::getCurrentTime().formatted ("%Y-%m-%d %H-%M-%S"));
    const auto file = folder.getNonexistentChildFile (name, ".png", false);

    if (! folder.createDirectory())
        return {};

    juce::FileOutputStream stream (file);
    return stream.openedOk() && juce::PNGImageFormat().writeImageToStream (image, stream) ? file : juce::File();
}

void InspectorEditor::componentMovedOrResized (juce::Component&, bool, bool wasResized)
{
    if (wasResized)
        updateSize();
}

void InspectorEditor::showLoadMenu (int chain, juce::Component& button)
{
    // Only the files are listed: a plugin is opened when it is chosen, not before.
    menuFiles = processor.findInstalledPlugins();
    juce::PopupMenu menu;

    for (int i = 0; i < menuFiles.size(); ++i)
        menu.addItem (i + 1, juce::File (menuFiles[i]).getFileNameWithoutExtension());

    if (menuFiles.isEmpty())
        menu.addItem (-1, "No plugins in the normal VST3 folders", false);

    menu.addSeparator();
    menu.addItem (menuFiles.size() + 1, "Browse...");

    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (button),
                        [this, chain] (int result)
                        {
                            if (result == menuFiles.size() + 1)
                                browse (chain);
                            else if (result > 0)
                                load (chain, juce::File (menuFiles[result - 1]));
                        });
}

void InspectorEditor::browse (int chain)
{
    const auto vst3Folder = juce::File::getSpecialLocation (juce::File::globalApplicationsDirectory)
                                .getChildFile ("Common Files/VST3");
    chooser = std::make_unique<juce::FileChooser> ("Choose a VST3 plugin", vst3Folder, "*.vst3");

    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                          [this, chain] (const juce::FileChooser& fc)
                          {
                              auto file = fc.getResult();

                              if (file == juce::File())
                                  return;

                              // Most .vst3 plugins are folders: a file chosen inside one means that folder.
                              for (auto f = file.getParentDirectory(); f != f.getParentDirectory(); f = f.getParentDirectory())
                                  if (f.hasFileExtension ("vst3"))
                                      file = f;

                              load (chain, file);
                          });
}

void InspectorEditor::load (int chain, const juce::File& file)
{
    const auto error = processor.addPlugin (chain, file);

    if (error.isNotEmpty())
        status.setText (error, juce::dontSendNotification);
    else
        showPlugin (chain, processor.getChain (chain).size() - 1);  // the new one's window
}

void InspectorEditor::updateSize()
{
    if (pluginEditor != nullptr)
        setSize (std::max (minimumWidth, pluginEditor->getWidth()), topHeight() + pluginEditor->getHeight() + panelHeight());
    else
        setSize (minimumWidth, topHeight() + 200 + panelHeight());

    resized();
}
