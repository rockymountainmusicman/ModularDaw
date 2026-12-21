#pragma once

// Windows: a black title bar on the app's windows (the system draws it white unless asked). Windows 10 takes the
// dark mode flag; Windows 11 also takes the caption and text colours. Elsewhere this does nothing.
#include <juce_gui_basics/juce_gui_basics.h>

inline void darkTitleBar (juce::Component& window)
{
   #if JUCE_WINDOWS
    auto* peer = window.getPeer();
    if (peer == nullptr) return;
    using SetAttr = long (__stdcall*) (void*, unsigned long, const void*, unsigned long);
    static juce::DynamicLibrary dwm ("dwmapi.dll");
    static auto set = (SetAttr) dwm.getFunction ("DwmSetWindowAttribute");
    if (set == nullptr) return;
    auto* h = peer->getNativeHandle();
    const int on = 1;
    if (set (h, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &on, sizeof (on)) != 0)
        set (h, 19 /* the same, before Windows 10 20H1 */, &on, sizeof (on));
    const unsigned long black = 0x00000000, text = 0x00e8e4de, border = 0x00333a87;   // COLORREF is 0x00BBGGRR
    set (h, 35 /* DWMWA_CAPTION_COLOR */, &black, sizeof (black));
    set (h, 36 /* DWMWA_TEXT_COLOR */, &text, sizeof (text));
    set (h, 34 /* DWMWA_BORDER_COLOR */, &border, sizeof (border));
   #else
    juce::ignoreUnused (window);
   #endif
}
