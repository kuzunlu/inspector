#include "PluginEditor.h"

InspectorEditor::InspectorEditor (InspectorProcessor& p)
    : AudioProcessorEditor (p), processor (p)
{
    loadButton.onClick = [this] { showLoadMenu(); };
    unloadButton.onClick = [this] { processor.unloadPlugin(); };
    liveButton.onClick = [this] { showPanel (processor.panel == Panel::live ? Panel::none : Panel::live); };
    measureButton.onClick = [this] { showPanel (processor.panel == Panel::measure ? Panel::none : Panel::measure); };

    addAndMakeVisible (loadButton);
    addAndMakeVisible (unloadButton);
    addAndMakeVisible (liveButton);
    addAndMakeVisible (measureButton);
    addAndMakeVisible (status);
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
        auto area = getLocalBounds().withTrimmedTop (barHeight);
        area.removeFromBottom (panelHeight());

        g.setColour (juce::Colours::white);
        g.setFont (20.0f);
        g.drawText (juce::String ("Inspector ") + INSPECTOR_VERSION, area, juce::Justification::centred);
    }
}

void InspectorEditor::resized()
{
    auto bar = getLocalBounds().removeFromTop (barHeight).reduced (4);
    loadButton.setBounds (bar.removeFromLeft (120));
    bar.removeFromLeft (4);
    unloadButton.setBounds (bar.removeFromLeft (70));
    bar.removeFromLeft (4);
    liveButton.setBounds (bar.removeFromLeft (60));
    bar.removeFromLeft (4);
    measureButton.setBounds (bar.removeFromLeft (80));
    bar.removeFromLeft (8);
    status.setBounds (bar);
    liveView.setBounds (getLocalBounds().removeFromBottom (liveHeight));
    measurePanel.setBounds (getLocalBounds().removeFromBottom (measureHeight));

    if (pluginEditor != nullptr)
        pluginEditor->setTopLeftPosition (0, barHeight);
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
    auto* plugin = processor.getPlugin();

    if (plugin != nullptr)
    {
        pluginEditor.reset (plugin->hasEditor() ? plugin->createEditorAndMakeActive() : nullptr);

        if (pluginEditor == nullptr)
            pluginEditor = std::make_unique<juce::GenericAudioProcessorEditor> (*plugin);

        addAndMakeVisible (*pluginEditor);
        pluginEditor->addComponentListener (this);
        status.setText (plugin->getName(), juce::dontSendNotification);
    }
    else if (processor.getLoadError().isNotEmpty())
    {
        status.setText (processor.getLoadError(), juce::dontSendNotification);
    }
    else
    {
        status.setText ("No plugin loaded: the audio passes through unchanged", juce::dontSendNotification);
    }

    unloadButton.setEnabled (plugin != nullptr);
    updateSize();
}

void InspectorEditor::componentMovedOrResized (juce::Component&, bool, bool wasResized)
{
    if (wasResized)
        updateSize();
}

void InspectorEditor::showLoadMenu()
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

    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (loadButton),
                        [this] (int result)
                        {
                            if (result == menuFiles.size() + 1)
                                browse();
                            else if (result > 0)
                                load (juce::File (menuFiles[result - 1]));
                        });
}

void InspectorEditor::browse()
{
    const auto vst3Folder = juce::File::getSpecialLocation (juce::File::globalApplicationsDirectory)
                                .getChildFile ("Common Files/VST3");
    chooser = std::make_unique<juce::FileChooser> ("Choose a VST3 plugin", vst3Folder, "*.vst3");

    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                          [this] (const juce::FileChooser& fc)
                          {
                              auto file = fc.getResult();

                              if (file == juce::File())
                                  return;

                              // Most .vst3 plugins are folders: a file chosen inside one means that folder.
                              for (auto f = file.getParentDirectory(); f != f.getParentDirectory(); f = f.getParentDirectory())
                                  if (f.hasFileExtension ("vst3"))
                                      file = f;

                              load (file);
                          });
}

void InspectorEditor::load (const juce::File& file)
{
    const auto error = processor.loadPlugin (file);

    if (error.isNotEmpty())
        status.setText (error, juce::dontSendNotification);
}

void InspectorEditor::updateSize()
{
    if (pluginEditor != nullptr)
        setSize (std::max (minimumWidth, pluginEditor->getWidth()), barHeight + pluginEditor->getHeight() + panelHeight());
    else
        setSize (minimumWidth, barHeight + 200 + panelHeight());

    resized();
}
