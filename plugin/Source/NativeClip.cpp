#include "NativeClip.h"

#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #define WIN32_LEAN_AND_MEAN
 #include <windows.h>
#endif

#include <juce_gui_extra/juce_gui_extra.h>

#if JUCE_WINDOWS
namespace
{
void clipEach (juce::Component& parent, juce::Viewport& viewport)
{
    for (auto* child : parent.getChildren())
    {
        auto* native = dynamic_cast<juce::HWNDComponent*> (child);
        auto* peer = child->getPeer();

        if (native == nullptr || peer == nullptr || native->getHWND() == nullptr)
        {
            clipEach (*child, viewport);
            continue;
        }

        // In the window's own pixels, the way JUCE places it (HWNDComponent: the area covered times the scale).
        auto& top = peer->getComponent();
        const auto scale = (float) peer->getPlatformScaleFactor();
        const auto whole = (peer->getAreaCoveredBy (*native).toFloat() * scale).getSmallestIntegerContainer();
        const auto view = top.getLocalArea (&viewport, juce::Rectangle<int> (viewport.getViewWidth(), viewport.getViewHeight()));
        const auto shown = (view.toFloat() * scale).getSmallestIntegerContainer().getIntersection (whole) - whole.getPosition();
        const auto hwnd = (HWND) native->getHWND();

        if (shown == whole.withZeroOrigin())
            SetWindowRgn (hwnd, nullptr, TRUE);
        else
            SetWindowRgn (hwnd, CreateRectRgn (shown.getX(), shown.getY(), shown.getRight(), shown.getBottom()), TRUE);  // Windows owns the region
    }
}
} // namespace

void clipNativeWindows (juce::Component& pluginEditor, juce::Viewport& viewport)
{
    clipEach (pluginEditor, viewport);
}

juce::Rectangle<int> nativeShownArea (juce::Component& pluginEditor)
{
    for (auto* child : pluginEditor.getChildren())
    {
        if (auto* native = dynamic_cast<juce::HWNDComponent*> (child); native != nullptr && native->getHWND() != nullptr)
        {
            const auto hwnd = (HWND) native->getHWND();
            RECT r;

            if (GetWindowRgnBox (hwnd, &r) == ERROR)  // no region: not cut
            {
                GetWindowRect (hwnd, &r);
                return { r.right - r.left, r.bottom - r.top };
            }

            return { r.left, r.top, r.right - r.left, r.bottom - r.top };
        }

        if (const auto area = nativeShownArea (*child); ! area.isEmpty())
            return area;
    }

    return {};
}
#else
void clipNativeWindows (juce::Component&, juce::Viewport&) {}
juce::Rectangle<int> nativeShownArea (juce::Component&) { return {}; }
#endif
