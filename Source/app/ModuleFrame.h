#pragma once

// The housings the modules sit in, so each one reads as a solid piece of studio furniture with its edges fixed:
//   desk     the console: hardwood end cheeks either side, a padded armrest along the bottom, a meter-bridge lip on top
//   cabinet  the tape machine (the reel): a brushed-metal transport plate with rounded corners and a screw in each
//   chassis  the outboard rack: a steel cabinet with vented side panels, and a top and bottom trim
// A ModuleFrame holds one child (the module's own view) inside the housing and lays it out in the area the housing
// leaves, with Detach / Dock and Hide on its top edge: docked it sits in the main window, detached in its own window.
// The console's desk is painted straight onto the main window (housing() and inner()). Everything is drawn: no
// images, logos or names of real gear.
#include <juce_gui_basics/juce_gui_basics.h>
#include <array>

class ModuleFrame final : public juce::Component
{
public:
    enum class Style { desk, cabinet, chassis };
    std::function<void()> onDetach, onHide;   // Detach / Dock pressed (the owner moves the frame), Hide pressed

    ModuleFrame (Style s, juce::String label) : style (s), title (std::move (label))
    {
        setOpaque (true);
        for (auto* b : { &detachB, &hideB })
        {
            b->setColour (juce::TextButton::buttonColourId, juce::Colour (0xff24272b));
            b->setColour (juce::TextButton::textColourOffId, juce::Colour (0xffd9dde2));
            addAndMakeVisible (*b);
        }
        detachB.onClick = [this] { if (onDetach) onDetach(); };
        hideB.onClick = [this] { if (onHide) onHide(); };
        hideB.setTooltip ("Put it away (its button in the transport row brings it back)");
        setDocked (true);
    }

    void setDocked (bool d)
    {
        detachB.setButtonText (d ? "Detach" : "Dock");
        detachB.setTooltip (d ? "Take it out into its own window (put it on another screen)" : "Put it back in the main window");
    }

    void setContent (juce::Component* c)
    {
        if (content != nullptr) removeChildComponent (content);
        content = c;
        if (content != nullptr) addAndMakeVisible (content);
        resized();
    }

    // the room a housing leaves inside bounds
    static juce::Rectangle<int> inner (Style st, juce::Rectangle<int> r)
    {
        switch (st)
        {
            case Style::desk:    return r.withTrimmedLeft (kCheek).withTrimmedRight (kCheek).withTrimmedTop (kLip).withTrimmedBottom (kArmrest);
            case Style::cabinet: return r.reduced (kPlate).withTrimmedTop (kBadge);
            case Style::chassis: return r.withTrimmedLeft (kSide).withTrimmedRight (kSide).withTrimmedTop (kTrim + kBadge).withTrimmedBottom (kTrim);
        }
        return r;
    }
    juce::Rectangle<int> contentArea() const { return inner (style, getLocalBounds()); }
    // the frame's size for a module that wants w x h
    static juce::Point<int> outerSize (Style st, int w, int h)
    {
        const auto in = inner (st, { 0, 0, 1000, 1000 });
        return { w + 1000 - in.getWidth(), h + 1000 - in.getHeight() };
    }

    void resized() override
    {
        if (content != nullptr) content->setBounds (contentArea());
        auto bar = juce::Rectangle<int> (0, style == Style::cabinet ? kPlate - 3 : kTrim / 2, getWidth(), kBadge + 2)
                       .withTrimmedRight (style == Style::cabinet ? kPlate + 14 : kSide + 4);
        hideB.setBounds (bar.removeFromRight (48).reduced (2, 1));
        detachB.setBounds (bar.removeFromRight (64).reduced (2, 1));
    }

    void paint (juce::Graphics& g) override { housing (g, style, getLocalBounds(), title); }

    // drawn once per style, size and label, then kept: the grain and brushing are too many lines to redraw at the
    // reel's frame rate
    static void housing (juce::Graphics& g, Style st, juce::Rectangle<int> area, const juce::String& label)
    {
        if (area.isEmpty()) return;
        struct Cached { int style = -1, w = 0, h = 0; juce::String label; juce::Image image; };
        static std::array<Cached, 6> cache;
        static int next = 0;
        Cached* hit = nullptr;
        for (auto& c : cache) if (c.style == (int) st && c.w == area.getWidth() && c.h == area.getHeight() && c.label == label) hit = &c;
        if (hit == nullptr)
        {
            hit = &cache[(size_t) (next++ % (int) cache.size())];
            hit->style = (int) st; hit->w = area.getWidth(); hit->h = area.getHeight(); hit->label = label;
            hit->image = juce::Image (juce::Image::ARGB, area.getWidth(), area.getHeight(), true);
            juce::Graphics ig (hit->image);
            const auto local = area.withZeroOrigin();
            ig.setColour (juce::Colour (0xff0d0e10)); ig.fillRect (local);
            switch (st)
            {
                case Style::desk:    paintDesk (ig, local); break;
                case Style::cabinet: paintCabinet (ig, local, label); break;
                case Style::chassis: paintChassis (ig, local, label); break;
            }
        }
        g.drawImageAt (hit->image, area.getX(), area.getY());
    }

    static constexpr int kCheek = 22, kLip = 10, kArmrest = 18, kPlate = 12, kBadge = 18, kSide = 20, kTrim = 8;

private:
    Style style;
    juce::String title;
    juce::Component* content = nullptr;
    juce::TextButton detachB, hideB { "Hide" };

    // hardwood: a warm base with long, slightly wavy grain lines
    static void wood (juce::Graphics& g, juce::Rectangle<float> r, bool vertical)
    {
        g.setGradientFill (juce::ColourGradient (juce::Colour (0xff5a3520), r.getX(), r.getY(), juce::Colour (0xff3b2214),
                                                 vertical ? r.getRight() : r.getX(), vertical ? r.getY() : r.getBottom(), false));
        g.fillRect (r);
        juce::Random rng (1234);
        const int lines = (int) ((vertical ? r.getWidth() : r.getHeight()) / 2.5f);
        for (int i = 0; i < lines; ++i)
        {
            const float t = (float) i / (float) std::max (1, lines);
            g.setColour (juce::Colour (0xff2a170d).withAlpha (0.18f + 0.2f * rng.nextFloat()));
            juce::Path p;
            if (vertical)
            {
                const float x = r.getX() + t * r.getWidth();
                p.startNewSubPath (x, r.getY());
                for (float y = r.getY(); y <= r.getBottom(); y += 40.0f) p.lineTo (x + std::sin ((y + (float) i * 13.0f) * 0.02f) * 1.2f, y);
            }
            else
            {
                const float y = r.getY() + t * r.getHeight();
                p.startNewSubPath (r.getX(), y);
                for (float x = r.getX(); x <= r.getRight(); x += 40.0f) p.lineTo (x, y + std::sin ((x + (float) i * 13.0f) * 0.02f) * 1.2f);
            }
            g.strokePath (p, juce::PathStrokeType (0.8f));
        }
        g.setColour (juce::Colours::white.withAlpha (0.06f));
        g.drawRect (r, 1.0f);
    }

    static void screw (juce::Graphics& g, juce::Point<float> c, float d)
    {
        auto r = juce::Rectangle<float> (d, d).withCentre (c);
        g.setGradientFill (juce::ColourGradient (juce::Colour (0xffd0d3d6), r.getX(), r.getY(), juce::Colour (0xff6a6e72), r.getRight(), r.getBottom(), false));
        g.fillEllipse (r);
        g.setColour (juce::Colour (0xff3a3d40));
        g.drawLine (c.x - d * 0.32f, c.y - d * 0.12f, c.x + d * 0.32f, c.y + d * 0.12f, 1.3f);
    }

    static void badge (juce::Graphics& g, juce::Rectangle<int> r, juce::Colour ink, const juce::String& title)
    {
        g.setColour (ink);
        g.setFont (juce::FontOptions (11.0f, juce::Font::bold));
        g.drawText (title.toUpperCase(), r, juce::Justification::centred);
    }

    static void paintDesk (juce::Graphics& g, juce::Rectangle<int> area)
    {
        auto r = area.toFloat();
        wood (g, r.removeFromLeft ((float) kCheek), true);
        wood (g, r.removeFromRight ((float) kCheek), true);
        // the meter-bridge lip
        auto lip = r.removeFromTop ((float) kLip);
        g.setGradientFill (juce::ColourGradient (juce::Colour (0xff3a3e44), 0, lip.getY(), juce::Colour (0xff1c1e21), 0, lip.getBottom(), false));
        g.fillRect (lip);
        // the padded armrest: dark leather with a stitched seam
        auto arm = r.removeFromBottom ((float) kArmrest);
        g.setGradientFill (juce::ColourGradient (juce::Colour (0xff2b2522), 0, arm.getY(), juce::Colour (0xff120f0e), 0, arm.getBottom(), false));
        g.fillRoundedRectangle (arm.reduced (0, 1), 6.0f);
        g.setColour (juce::Colour (0x44c9b9a6));
        const float y = arm.getCentreY();
        for (float x = arm.getX() + 6; x < arm.getRight() - 6; x += 9) g.drawLine (x, y, x + 5, y, 1.0f);
    }

    static void paintCabinet (juce::Graphics& g, juce::Rectangle<int> area, const juce::String& title)
    {
        auto r = area.toFloat().reduced (2);
        // brushed metal: fine horizontal streaks over a cool grey
        g.setGradientFill (juce::ColourGradient (juce::Colour (0xff8d9196), 0, r.getY(), juce::Colour (0xff5e6267), 0, r.getBottom(), false));
        g.fillRoundedRectangle (r, 14.0f);
        juce::Random rng (77);
        for (float y = r.getY() + 3; y < r.getBottom() - 3; y += 1.5f)
        {
            g.setColour ((rng.nextBool() ? juce::Colours::white : juce::Colours::black).withAlpha (0.04f + 0.04f * rng.nextFloat()));
            g.drawHorizontalLine ((int) y, r.getX() + 8, r.getRight() - 8);
        }
        g.setColour (juce::Colour (0xff2a2c2f));
        g.drawRoundedRectangle (r, 14.0f, 2.0f);
        // the window the reel shows through, with a dark bezel
        auto win = inner (Style::cabinet, area).toFloat().expanded (3);
        g.setColour (juce::Colour (0xff15171a)); g.fillRoundedRectangle (win, 6.0f);
        g.setColour (juce::Colours::black.withAlpha (0.6f)); g.drawRoundedRectangle (win, 6.0f, 2.0f);
        for (auto c : { r.getTopLeft() + juce::Point<float> (9, 9), r.getTopRight() + juce::Point<float> (-9, 9),
                        r.getBottomLeft() + juce::Point<float> (9, -9), r.getBottomRight() + juce::Point<float> (-9, -9) })
            screw (g, c, 8.0f);
        badge (g, juce::Rectangle<int> (area.getX(), area.getY() + kPlate - 2, area.getWidth(), kBadge), juce::Colour (0xff24272a), title);
    }

    static void paintChassis (juce::Graphics& g, juce::Rectangle<int> area, const juce::String& title)
    {
        auto r = area.toFloat();
        // the cabinet's steel side panels, with a column of vent slots
        auto side = [&] (juce::Rectangle<float> a)
        {
            g.setGradientFill (juce::ColourGradient (juce::Colour (0xff3d4146), a.getX(), 0, juce::Colour (0xff24272a), a.getRight(), 0, false));
            g.fillRect (a);
            g.setColour (juce::Colours::black.withAlpha (0.5f)); g.drawRect (a, 1.0f);
            for (float y = a.getY() + 40; y < a.getBottom() - 40; y += 14.0f)
            {
                g.setColour (juce::Colour (0xff0e0f11));
                g.fillRoundedRectangle (juce::Rectangle<float> (a.getWidth() * 0.45f, 5).withCentre ({ a.getCentreX(), y }), 2.5f);
            }
            for (float y : { a.getY() + 16, a.getBottom() - 16 }) screw (g, { a.getCentreX(), y }, 8.0f);
        };
        side (r.removeFromLeft ((float) kSide));
        side (r.removeFromRight ((float) kSide));
        for (auto trim : { r.removeFromTop ((float) (kTrim + kBadge)), r.removeFromBottom ((float) kTrim) })
        {
            g.setGradientFill (juce::ColourGradient (juce::Colour (0xff35383c), 0, trim.getY(), juce::Colour (0xff1f2124), 0, trim.getBottom(), false));
            g.fillRect (trim);
        }
        badge (g, juce::Rectangle<int> (area.getX() + kSide, area.getY() + kTrim / 2, area.getWidth() - 2 * kSide, kBadge), juce::Colour (0xff9aa0a7), title);
    }
};
