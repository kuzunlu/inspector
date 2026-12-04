#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

// A loaded plugin's own window is a native window: JUCE moves it with its component but does not cut it at the edges
// of a scrolling view, so the part scrolled out would draw over the scroll bars and Inspector's top bar. This cuts
// every native window inside pluginEditor to the part that shows in the viewport. (Windows only; elsewhere nothing.)
void clipNativeWindows (juce::Component& pluginEditor, juce::Viewport& viewport);

// For the checks: the part of the first native window inside pluginEditor that is not cut away, in that window's own
// pixels (all of it when it is not cut); nothing when there is no native window.
juce::Rectangle<int> nativeShownArea (juce::Component& pluginEditor);
