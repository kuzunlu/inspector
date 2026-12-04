#pragma once

#include "LiveView.h"
#include "MeasurePanel.h"
#include "PluginProcessor.h"

#include <juce_gui_basics/juce_gui_basics.h>

// The two chain rows under Inspector's top bar: for each chain a Play button, a button per plugin (its name: shows its
// window; M: bypass; X: remove), and "+ Add". With plugins in chain 2, what Measure compares: 1|2 or 1 - 2.
class ChainStrip final : public juce::Component
{
public:
    explicit ChainStrip (InspectorProcessor&);

    std::function<void (int chain, int index)> onShow;        // a plugin's name was clicked
    std::function<void (int chain, juce::Component& button)> onAdd;

    // Builds the buttons again from the processor's chains.
    void refresh();
    void resized() override;
    void paint (juce::Graphics&) override;

    static constexpr int rowHeight = 30;

    // The buttons, for the checks: a plugin's name, M and X buttons, a chain's Add and Play buttons, the compare ones.
    juce::TextButton* nameButton (int chain, int index) const;
    juce::TextButton* bypassButton (int chain, int index) const;
    juce::TextButton* removeButton (int chain, int index) const;
    juce::TextButton* addButton (int chain) const      { return adds[(size_t) chain].get(); }
    juce::TextButton* playButton (int chain) const     { return plays[(size_t) chain].get(); }
    juce::TextButton* compareButton (bool difference) const  { return (difference ? differenceButton : bothButton).get(); }

private:
    struct SlotButtons
    {
        std::unique_ptr<juce::TextButton> name, bypass, remove;
    };

    InspectorProcessor& processor;
    std::array<std::vector<SlotButtons>, 2> slots;
    std::array<std::unique_ptr<juce::TextButton>, 2> adds, plays;
    std::unique_ptr<juce::TextButton> bothButton, differenceButton;
};

// Inspector's window: a bar (bypass, panels, size, snapshot), and under it a page that scrolls when the window is
// smaller than it: the two chain rows, the shown plugin's own window below them, and the live view or the Measure
// panel below that. The window is dragged to any size (it opens fitted to the screen, and only the user changes
// it: a plugin's big window scrolls instead of making it grow). The Size box sets the page: Small, Medium or Large,
// which can be bigger than the screen, to see the graphs bigger; the page always fills the window at least.
class InspectorEditor final : public juce::AudioProcessorEditor,
                              private juce::ComponentListener
{
public:
    explicit InspectorEditor (InspectorProcessor&);
    ~InspectorEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;

    // The processor calls these around a change of the chains: the plugin's window must go before the plugin does.
    void pluginChanging();
    void pluginChanged();
    void chainsChanged();  // only bypass or the playing chain changed: no window to close

    // Shows this plugin's own window (the processor keeps which one).
    void showPlugin (int chain, int index);

    // Snapshot: a PNG of the panel that is open (Live or Measure; the whole window when none is), saved in folder
    // (by default Documents\Inspector reports\Snapshots). The loaded plugin's own window is a native window, which
    // can not be drawn into a picture, so it is not in it. Returns the file, or nothing when it could not be written.
    juce::File saveSnapshot (const juce::File& folder);

    juce::AudioProcessorEditor* getPluginEditor() const  { return pluginEditor.get(); }
    ChainStrip& getChainStrip()                           { return strip; }

    // The Size box: the page 0 small, 1 medium, 2 large.
    void chooseSize (int size);
    juce::Viewport& getView()                             { return view; }
    juce::ComboBox& getSizeBox()                          { return sizeBox; }
    static constexpr int minimumWindowWidth = 600, minimumWindowHeight = 300;

private:
    using Panel = InspectorProcessor::Panel;

    // What scrolls under the bar.
    struct Page final : public juce::Component
    {
        std::function<void (juce::Graphics&)> onPaint;
        void paint (juce::Graphics& g) override  { onPaint (g); }
    };

    struct PageView final : public juce::Viewport
    {
        std::function<void()> onScroll;
        void visibleAreaChanged (const juce::Rectangle<int>&) override  { if (onScroll != nullptr) onScroll(); }
    };

    void parentHierarchyChanged() override;

    void componentMovedOrResized (juce::Component&, bool wasMoved, bool wasResized) override;
    void showPanel (Panel panel);
    int panelHeight() const;
    juce::Rectangle<int> fitted (juce::Rectangle<int> size) const;
    void layoutPage();
    void paintPage (juce::Graphics&);
    void clipPlugin();
    void showLoadMenu (int chain, juce::Component& button);
    void browse (int chain);
    void load (int chain, const juce::File& file);

    InspectorProcessor& processor;
    juce::TooltipWindow tooltips { this, 700 };  // without one, JUCE shows no tooltips
    juce::TextButton bypassButton { "Bypass" }, liveButton { "Live" }, measureButton { "Measure" },
        snapshotButton { "Snapshot" };
    juce::Label status;
    juce::ComboBox sizeBox;
    PageView view;
    Page page;
    ChainStrip strip { processor };
    std::unique_ptr<juce::AudioProcessorEditor> pluginEditor;
    std::unique_ptr<juce::FileChooser> chooser;
    juce::StringArray menuFiles;
    LiveView liveView { processor };
    MeasurePanel measurePanel { processor };

    // The page's smallest size: 1200 wide (every results tab's name, six plugins in a chain row), and the panels'
    // heights (more room makes them bigger).
    static constexpr int barHeight = 36, liveHeight = 276, measureHeight = 420, minimumWidth = 1200;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (InspectorEditor)
};
