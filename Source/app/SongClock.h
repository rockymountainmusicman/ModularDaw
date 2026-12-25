#pragma once

// The song clock: where the tape is in the song, as BAR . BEAT . TICK (960 ticks a beat) in large lit digits, with the
// time, the song's length and a strip of the whole song under them. When MIDI sections are duplicated, the end of
// each new copy is marked on the strip and called out on the clock ("Copy 3 ends: bar 25"), so you can watch the song
// grow as you build it. The transport bar has a compact one; click it for a large one in a window of its own, where a
// click on the strip or on a copy's end puts the tape there. Bars or time can be the large reading: click the small one
// to swap them (the app remembers the choice).
#include <juce_gui_basics/juce_gui_basics.h>
#include <cmath>
#include <vector>
#include <array>

class SongClock final : public juce::Component, public juce::SettableTooltipClient
{
public:
    struct BarBeat { int bar = 1, beat = 1, tick = 0; };

    // quarter notes (the reel's beats) to bars, beats of the time signature and ticks
    static BarBeat barBeat (double quarters, int num, int den)
    {
        num = std::max (1, num); den = std::max (1, den);
        const double bpb = num * 4.0 / den, beatLen = 4.0 / den;
        const double q = std::max (0.0, quarters) + 1.0e-9;
        const double bar = std::floor (q / bpb);
        const double inBar = q - bar * bpb;
        const double beat = std::min ((double) num - 1, std::floor (inBar / beatLen));
        const int tick = std::clamp ((int) ((inBar - beat * beatLen) / beatLen * 960.0), 0, 959);
        return { (int) bar + 1, (int) beat + 1, tick };
    }
    static juce::String barText (double quarters, int num, int den)
    {
        const auto b = barBeat (quarters, num, den);
        return juce::String (b.bar) + "." + juce::String (b.beat);
    }
    static juce::String timeText (double seconds)
    {
        seconds = std::max (0.0, seconds);
        const int mins = (int) (seconds / 60.0);
        return juce::String (mins).paddedLeft ('0', 2) + ":" + juce::String (seconds - 60.0 * mins, 2).paddedLeft ('0', 5);
    }

    explicit SongClock (bool isBig = false) : big (isBig) { setRepaintsOnMouseActivity (false); }

    // where the copies of duplicated sections end, in quarter notes
    struct Mark { double end = 0; int number = 1; };

    // from the app's timer
    void update (int64_t position, double sampleRate, double bpm, int num, int den, int64_t songEnd, bool recording, const juce::String& countIn)
    {
        pos = position; sr = std::max (1.0, sampleRate); tempo = std::clamp (bpm, 20.0, 400.0); numerator = num; denominator = den;
        end = songEnd; rec = recording; count = countIn;
        repaint();
    }
    void setMarks (const std::vector<Mark>& m, juce::uint32 flashUntilMs) { marks = m; flashUntil = flashUntilMs; repaint(); }

    std::function<void (int64_t)> onLocate;   // big clock: a click on the strip or a copy's end
    std::function<void()> onClick;            // compact clock: open the big one
    std::function<void()> onClear;            // big clock: clear the copies' ends
    std::function<void (bool)> onSwap;        // the small reading was clicked: time large (true) or bars large (false)
    void setTimeLarge (bool t) { if (t != timeLarge) { timeLarge = t; repaint(); } }
    bool isTimeLarge() const { return timeLarge; }

    double quarters() const { return (double) pos / sr * tempo / 60.0; }
    int64_t sampleOfQuarter (double q) const { return (int64_t) (q * 60.0 / tempo * sr); }

    // the clock as one line (the floating transport shows it)
    juce::String text() const
    {
        if (count.isNotEmpty()) return count;
        const auto b = barBeat (quarters(), numerator, denominator);
        return juce::String (b.bar).paddedLeft ('0', 3) + "." + juce::String (b.beat) + "." + juce::String (b.tick).paddedLeft ('0', 3)
             + "   " + timeText ((double) pos / sr);
    }

    void paint (juce::Graphics& g) override
    {
        auto r = getLocalBounds().toFloat().reduced (1.0f);
        const float rad = big ? 10.0f : 5.0f;
        // a glass face in a black bezel
        g.setColour (juce::Colour (0xff050607)); g.fillRoundedRectangle (r, rad);
        juce::ColourGradient glass (juce::Colour (0xff141a1c), r.getX(), r.getY(), juce::Colour (0xff080b0c), r.getX(), r.getBottom(), false);
        g.setGradientFill (glass); g.fillRoundedRectangle (r.reduced (2.0f), rad - 1.0f);
        g.setColour (juce::Colour (0x22ffffff)); g.drawRoundedRectangle (r.reduced (2.0f), rad - 1.0f, 1.0f);
        g.setColour (juce::Colour (0x10ffffff)); g.fillRoundedRectangle (r.reduced (3.0f).withHeight (r.getHeight() * 0.42f), rad - 2.0f);

        const auto lit = rec ? juce::Colour (0xffff6b5e) : juce::Colour (0xff7ff0c0);
        const auto dim = juce::Colour (0xff3f6a5a);
        const auto amber = juce::Colour (0xffffb84a);
        const auto mono = juce::Font::getDefaultMonospacedFontName();
        auto face = r.reduced (big ? 18.0f : 8.0f, big ? 12.0f : 2.0f);

        const float stripH = big ? 34.0f : 3.0f;
        auto strip = face.removeFromBottom (stripH);
        if (! big) face.removeFromBottom (1.0f);
        else face.removeFromBottom (10.0f);

        const bool flashing = ! marks.empty() && juce::Time::getMillisecondCounter() < flashUntil;
        if (count.isNotEmpty())
        {
            g.setColour (amber);
            g.setFont (juce::FontOptions (mono, face.getHeight() * (big ? 0.5f : 0.8f), juce::Font::bold));
            g.drawText (count.toUpperCase(), face, juce::Justification::centred);
        }
        else if (big) paintBig (g, face, lit, dim, amber, mono, flashing);
        else paintCompact (g, face, lit, dim, amber, mono, flashing);

        paintStrip (g, strip, lit, amber);
    }

    void mouseUp (const juce::MouseEvent& e) override
    {
        if (swapArea.contains (e.position)) { if (onSwap) onSwap (! timeLarge); return; }
        if (! big) { if (onClick) onClick(); return; }
        if (clearArea.contains (e.position)) { if (onClear) onClear(); return; }
        for (auto& [area, at] : markAreas) if (area.contains (e.position)) { if (onLocate) onLocate (sampleOfQuarter (at)); return; }
        if (stripArea.contains (e.position) && onLocate)
        {
            const double span = spanQuarters();
            onLocate (sampleOfQuarter (span * (e.position.x - stripArea.getX()) / std::max (1.0f, stripArea.getWidth())));
        }
    }

    juce::MouseCursor getMouseCursor() override { return juce::MouseCursor::PointingHandCursor; }

private:
    bool big;
    int64_t pos = 0, end = 0;
    double sr = 48000.0, tempo = 120.0;
    int numerator = 4, denominator = 4;
    bool rec = false;
    juce::String count;
    std::vector<Mark> marks;
    juce::uint32 flashUntil = 0;
    juce::Rectangle<float> stripArea, clearArea, swapArea;
    bool timeLarge = false;
    std::vector<std::pair<juce::Rectangle<float>, double>> markAreas;

    // the strip shows the song plus a bar of room, at least 8 bars, and every copy's end
    double spanQuarters() const
    {
        const double bpb = std::max (1, numerator) * 4.0 / std::max (1, denominator);
        double last = std::max ((double) end / sr * tempo / 60.0, quarters());
        for (auto& m : marks) last = std::max (last, m.end);
        return std::max (8.0 * bpb, (std::ceil (last / bpb) + 1.0) * bpb);
    }

    // BAR . BEAT . TICK set side by side and centred in area; returns the middle of each part (for captions)
    std::array<float, 3> paintDigits (juce::Graphics& g, juce::Rectangle<float> area, const BarBeat& b, juce::Colour lit, const juce::String& mono, float size) const
    {
        const juce::String parts[3] = { juce::String (b.bar).paddedLeft ('0', 3), "." + juce::String (b.beat), "." + juce::String (b.tick).paddedLeft ('0', 3) };
        return paintParts (g, area, parts, lit, mono, size);
    }
    // the time as the large reading: MM:SS large, hundredths small
    std::array<float, 3> paintTime (juce::Graphics& g, juce::Rectangle<float> area, double seconds, juce::Colour lit, const juce::String& mono, float size) const
    {
        seconds = std::max (0.0, seconds);
        const int mins = (int) (seconds / 60.0);
        const int secs = (int) (seconds - 60.0 * mins);
        const int hund = std::clamp ((int) ((seconds - 60.0 * mins - secs) * 100.0), 0, 99);
        const juce::String parts[3] = { juce::String (mins).paddedLeft ('0', 2), ":" + juce::String (secs).paddedLeft ('0', 2), "." + juce::String (hund).paddedLeft ('0', 2) };
        return paintParts (g, area, parts, lit, mono, size);
    }
    std::array<float, 3> paintParts (juce::Graphics& g, juce::Rectangle<float> area, const juce::String (&parts)[3], juce::Colour lit, const juce::String& mono, float size) const
    {
        const juce::Font bigF (juce::FontOptions (mono, size, juce::Font::bold)), smallF (juce::FontOptions (mono, size * 0.52f, juce::Font::bold));
        float w[3];
        for (int i = 0; i < 3; ++i) { juce::GlyphArrangement ga; ga.addLineOfText (i < 2 ? bigF : smallF, parts[i], 0, 0); w[i] = ga.getBoundingBox (0, -1, true).getWidth() + size * 0.06f; }
        float x = area.getCentreX() - (w[0] + w[1] + w[2]) * 0.5f;
        std::array<float, 3> mid {};
        for (int i = 0; i < 3; ++i)
        {
            g.setFont (i < 2 ? bigF : smallF);
            g.setColour (i < 2 ? lit : lit.withAlpha (0.7f));
            // the tick sits on the same baseline as the big digits
            auto r = juce::Rectangle<float> (x, area.getY(), w[i] + 2.0f, area.getHeight());
            if (i == 2) r = r.withTrimmedTop (size * 0.36f).withHeight (area.getHeight() - size * 0.36f + size * 0.08f);
            g.drawText (parts[i], r, juce::Justification::centredLeft, false);
            mid[(size_t) i] = x + w[i] * 0.5f;
            x += w[i];
        }
        return mid;
    }

    void paintCompact (juce::Graphics& g, juce::Rectangle<float> face, juce::Colour lit, juce::Colour dim, juce::Colour amber, const juce::String& mono, bool flashing)
    {
        const auto b = barBeat (quarters(), numerator, denominator);
        auto right = face.removeFromRight (face.getWidth() * 0.36f);
        swapArea = right;
        const float h = face.getHeight();
        if (timeLarge) paintTime (g, face.expanded (0, h * 0.15f), (double) pos / sr, lit, mono, h * 1.3f);
        else paintDigits (g, face.expanded (0, h * 0.15f), b, lit, mono, h * 1.3f);
        juce::ignoreUnused (dim);
        // the time and the song's length, or the last copy's end just after a duplicate
        g.setFont (juce::FontOptions (h * 0.46f, juce::Font::bold));
        if (flashing)
        {
            const auto& m = marks.back();
            g.setColour (amber);
            g.drawText ("COPY " + juce::String (m.number) + " ENDS", right.removeFromTop (h * 0.5f), juce::Justification::centredRight);
            g.drawText ("BAR " + barText (m.end, numerator, denominator), right, juce::Justification::centredRight);
        }
        else
        {
            g.setColour (lit.withAlpha (0.9f));
            g.drawText (timeLarge ? "BAR " + juce::String (b.bar) + "." + juce::String (b.beat) : timeText ((double) pos / sr),
                        right.removeFromTop (h * 0.5f), juce::Justification::centredRight);
            g.setColour (dim.brighter (0.4f));
            g.drawText ("OF " + timeText ((double) end / sr), right, juce::Justification::centredRight);
        }
    }

    void paintBig (juce::Graphics& g, juce::Rectangle<float> face, juce::Colour lit, juce::Colour dim, juce::Colour amber, const juce::String& mono, bool flashing)
    {
        const auto b = barBeat (quarters(), numerator, denominator);
        auto list = face.removeFromRight (std::min (260.0f, face.getWidth() * 0.3f));
        auto captions = face.removeFromTop (face.getHeight() * 0.13f);
        auto bottom = face.removeFromBottom (face.getHeight() * 0.24f);
        const float h = face.getHeight();
        const auto mid = timeLarge ? paintTime (g, face, (double) pos / sr, lit, mono, h * 1.0f) : paintDigits (g, face, b, lit, mono, h * 1.0f);
        g.setFont (juce::FontOptions (captions.getHeight() * 0.8f, juce::Font::bold));
        g.setColour (dim.brighter (0.5f));
        const char* barNames[3] = { "BAR", "BEAT", "TICK" };
        const char* timeNames[3] = { "MIN", "SEC", "1/100" };
        const char* const* names = timeLarge ? timeNames : barNames;
        for (int i = 0; i < 3; ++i) g.drawText (names[i], juce::Rectangle<float> (mid[(size_t) i] - 60.0f, captions.getY(), 120.0f, captions.getHeight()), juce::Justification::centred);
        // time, length, tempo
        g.setFont (juce::FontOptions (mono, bottom.getHeight() * 0.6f, juce::Font::bold));
        g.setColour (lit.withAlpha (0.9f));
        swapArea = bottom.removeFromLeft (bottom.getWidth() * 0.4f);
        g.drawText (timeLarge ? juce::String (b.bar).paddedLeft ('0', 3) + "." + juce::String (b.beat) + "." + juce::String (b.tick).paddedLeft ('0', 3)
                              : timeText ((double) pos / sr), swapArea, juce::Justification::centredLeft);
        g.setFont (juce::FontOptions (std::min (22.0f, bottom.getHeight() * 0.42f), juce::Font::bold));
        g.setColour (dim.brighter (0.5f));
        g.drawFittedText ("SONG " + timeText ((double) end / sr) + "  (" + juce::String (barBeat ((double) end / sr * tempo / 60.0, numerator, denominator).bar - 1) + " BARS)   "
                    + juce::String (tempo, 1) + " BPM  " + juce::String (numerator) + "/" + juce::String (denominator), bottom.toNearestInt(), juce::Justification::centredLeft, 1, 0.6f);
        // the copies' ends
        markAreas.clear();
        list.removeFromLeft (14.0f);
        g.setColour (juce::Colour (0x22ffffff)); g.fillRect (list.withWidth (1.0f).translated (-8.0f, 0.0f));
        auto head = list.removeFromTop (26.0f);
        g.setFont (juce::FontOptions (15.0f, juce::Font::bold));
        g.setColour (flashing ? amber : dim.brighter (0.6f));
        g.drawText ("COPIES END AT", head, juce::Justification::centredLeft);
        if (! marks.empty())
        {
            clearArea = head.removeFromRight (54.0f).reduced (0, 3);
            g.setColour (juce::Colour (0xff2a3034)); g.fillRoundedRectangle (clearArea, 3.0f);
            g.setColour (juce::Colour (0xffc9ced4)); g.setFont (juce::FontOptions (12.0f)); g.drawText ("Clear", clearArea, juce::Justification::centred);
        }
        else clearArea = {};
        g.setFont (juce::FontOptions (mono, 17.0f, juce::Font::bold));
        const int rows = std::max (1, (int) (list.getHeight() / 24.0f));
        const int first = std::max (0, (int) marks.size() - rows);
        if (marks.empty())
        {
            g.setColour (dim.brighter (0.3f)); g.setFont (juce::FontOptions (13.0f));
            g.drawFittedText ("Duplicate a MIDI section (Ctrl D) and the end of each copy shows here.", list.removeFromTop (60.0f).toNearestInt(), juce::Justification::topLeft, 3);
        }
        for (int i = first; i < (int) marks.size(); ++i)
        {
            auto line = list.removeFromTop (24.0f);
            const auto& m = marks[(size_t) i];
            const bool newest = i == (int) marks.size() - 1;
            g.setColour (newest && flashing ? amber : lit.withAlpha (0.85f));
            g.drawText (juce::String (m.number).paddedLeft (' ', 2) + "  BAR " + barText (m.end, numerator, denominator), line, juce::Justification::centredLeft);
            g.setColour (dim.brighter (0.3f));
            g.drawText (timeText (m.end * 60.0 / tempo), line, juce::Justification::centredRight);
            markAreas.push_back ({ line, m.end });
        }
    }

    void paintStrip (juce::Graphics& g, juce::Rectangle<float> strip, juce::Colour lit, juce::Colour amber)
    {
        stripArea = strip;
        const double span = spanQuarters();
        const double bpb = std::max (1, numerator) * 4.0 / std::max (1, denominator);
        auto x = [&] (double q) { return strip.getX() + (float) (q / span) * strip.getWidth(); };
        g.setColour (juce::Colour (0xff1b2326)); g.fillRoundedRectangle (strip, big ? 4.0f : 1.5f);
        // the song so far
        const double songQ = (double) end / sr * tempo / 60.0;
        g.setColour (lit.withAlpha (0.18f)); g.fillRoundedRectangle (strip.withRight (x (songQ)), big ? 4.0f : 1.5f);
        if (big)
        {
            const int bars = (int) (span / bpb);
            const int every = bars > 64 ? 8 : bars > 32 ? 4 : bars > 16 ? 2 : 1;
            g.setFont (juce::FontOptions (11.0f));
            for (int k = 0; k <= bars; k += every)
            {
                const float xx = x (k * bpb);
                g.setColour (juce::Colour (0x33ffffff)); g.fillRect (xx, strip.getY(), 1.0f, strip.getHeight() * 0.35f);
                g.setColour (juce::Colour (0x88c9ced4)); g.drawText (juce::String (k + 1), juce::Rectangle<float> (xx + 2.0f, strip.getY(), 30.0f, strip.getHeight() * 0.45f), juce::Justification::centredLeft);
            }
        }
        // the copies' ends
        for (size_t i = 0; i < marks.size(); ++i)
        {
            const bool newest = i + 1 == marks.size();
            g.setColour (amber.withAlpha (newest ? 1.0f : 0.6f));
            const float xx = x (marks[i].end);
            g.fillRect (xx - 1.0f, strip.getY() - (big ? 2.0f : 1.0f), 2.0f, strip.getHeight() + (big ? 4.0f : 2.0f));
            if (big)
            {
                g.setFont (juce::FontOptions (11.0f, juce::Font::bold));
                g.drawText (juce::String (marks[i].number), juce::Rectangle<float> (xx - 12.0f, strip.getBottom() - 14.0f, 10.0f, 12.0f), juce::Justification::centredRight);
            }
        }
        // the playhead
        g.setColour (juce::Colours::white);
        g.fillRect (x (quarters()) - 1.0f, strip.getY() - (big ? 3.0f : 1.0f), 2.0f, strip.getHeight() + (big ? 6.0f : 2.0f));
    }
};
