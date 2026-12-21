#pragma once

// The patchbay on screen. Jack pairs stand in labelled groups along the signal flow, left to right: tape inputs, tape
// out to the channels, the channel inserts (send and return), channel outs to the mix, aux, instruments, the outboard
// rack and the mix insert, then the mults.
//   Top row = OUT: what comes out of something (a source, an insert send, a rack unit's output).
//   Bottom row = IN: what goes into something (a destination, an insert return, a rack unit's input).
// A live normal is drawn as an arrow from the top jack down to the bottom one. Drag from an OUT jack (or a mult) to an
// IN jack (or a mult) to patch: while dragging, the jacks that can take the cord light up green. Point at a jack and the
// line at the bottom says exactly what is behind it. Right-click a jack for its menu: send that point through a rack
// unit and back in one go (the two cords an insert needs), or pull its cords. Right-click a rack unit's jacks to put
// the unit into a channel insert, before the tape, a channel out or the mix insert.
#include <juce_gui_basics/juce_gui_basics.h>
#include "Console.h"

class PatchbayView final : public juce::Component, public juce::TooltipClient
{
public:
    std::function<void()> onChange;

    explicit PatchbayView (Console& c) : console (c) {}

    // ---- the groups, in signal-flow order ----
    enum class Kind { tapeIn, tapeOut, insert, chanOut, auxIn, auxOut, instSrc, instOut, rack, mixInsert };
    struct Group { Kind kind; juce::String title; std::vector<int> pairs; };
    std::vector<Group> groups() const
    {
        std::vector<Group> g;
        auto add = [&g] (Kind k, const char* title, std::vector<int> v) { if (! v.empty()) g.push_back ({ k, title, std::move (v) }); };
        std::vector<int> a, b, c, d;
        for (auto& s : console.sections) for (auto& ch : s.channels) { a.push_back (ch.inPair); b.push_back (ch.tapePair); c.push_back (ch.insPair); d.push_back (ch.outPair); }
        add (Kind::tapeIn, "INTERFACE IN  >  TAPE", a);
        add (Kind::tapeOut, "TAPE  >  CHANNEL", b);
        add (Kind::insert, "CHANNEL INSERTS  (send / return)", c);
        add (Kind::chanOut, "CHANNEL OUT  >  MIX", d);
        a.clear(); b.clear();
        for (auto& x : console.buses) { a.push_back (x.inPair); b.push_back (x.outPair); }
        add (Kind::auxIn, "AUX INPUTS", a);
        add (Kind::auxOut, "AUX  >  MIX", b);
        a.clear(); b.clear();
        for (auto& x : console.instruments) { a.push_back (x.srcPair); b.push_back (x.outPair); }
        add (Kind::instSrc, "INSTRUMENT  >  STRIP", a);
        add (Kind::instOut, "INSTRUMENT  >  MIX", b);
        a.clear();
        for (auto& x : console.outboard) a.push_back (x.pair);
        add (Kind::rack, a.size() > 1 ? "OUTBOARD RACK" : "RACK", a);
        add (Kind::mixInsert, "MIX INSERT", { console.insertPair });
        return g;
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (juce::Colour (0xff15171a));
        auto& bay = console.bay;
        const auto gs = groups();

        // the row legend at the left: OUT above, IN below, and the way the signal goes between them
        {
            auto leg = juce::Rectangle<float> (4, kTopY - 16, kLegend - 10, kBottomY - kTopY + 32);
            g.setColour (juce::Colour (0xff1f2226)); g.fillRoundedRectangle (leg, 4.0f);
            g.setFont (juce::FontOptions (11.0f, juce::Font::bold));
            g.setColour (juce::Colour (0xffe8e6e0));
            g.drawText ("OUT", juce::Rectangle<float> (leg.getX(), kTopY - 14, leg.getWidth(), 14), juce::Justification::centred);
            g.drawText ("IN", juce::Rectangle<float> (leg.getX(), kBottomY + 1, leg.getWidth(), 14), juce::Justification::centred);
            g.setFont (juce::FontOptions (8.0f));
            g.setColour (juce::Colour (0xff8a9099));
            g.drawText ("from", juce::Rectangle<float> (leg.getX(), kTopY, leg.getWidth(), 10), juce::Justification::centred);
            g.drawText ("into", juce::Rectangle<float> (leg.getX(), kBottomY - 11, leg.getWidth(), 10), juce::Justification::centred);
            arrow (g, { leg.getCentreX(), kTopY + 14 }, { leg.getCentreX(), kBottomY - 14 }, juce::Colour (0xffb87333), 2.0f);
        }

        for (auto& grp : gs)
        {
            const auto span = groupSpan (grp);
            const auto tint = groupColour (grp.kind);
            // the group's plate and its name
            g.setColour (tint.withAlpha (0.08f)); g.fillRoundedRectangle (span.withY (kHeadY).withBottom (kBottomY + kR + 12), 4.0f);
            g.setColour (tint.withAlpha (0.9f)); g.fillRect (span.withY (kHeadY + 22).withHeight (2.0f).reduced (3, 0));
            g.setFont (juce::FontOptions (9.0f, juce::Font::bold));
            g.drawFittedText (grp.title, span.withY (kHeadY).withHeight (22).reduced (2, 0).toNearestInt(), juce::Justification::centred, 2, 0.8f);

            for (int i : grp.pairs)
            {
                const auto t = jackPos ({ mdaw::Jack::top, i }), b = jackPos ({ mdaw::Jack::bottom, i });
                const auto& p = bay.pair (i);
                if (bay.normalActive (i) && p.source.node >= 0 && p.dest.node >= 0) arrow (g, { t.x, t.y + kR + 2 }, { b.x, b.y - kR - 2 }, juce::Colour (0xff6a7280), 1.6f);
                drawJack (g, { mdaw::Jack::top, i }, t, tint);
                drawJack (g, { mdaw::Jack::bottom, i }, b, tint);
                g.setColour (juce::Colour (0xffb8bec6));
                g.setFont (juce::FontOptions (10.5f));
                g.drawFittedText (p.label, juce::Rectangle<int> ((int) t.x - 19, (int) kLabelY, 38, 24), juce::Justification::centred, 2);
                g.setColour (normalColour (p.normal));
                g.fillRect (juce::Rectangle<float> (t.x - 8, b.y + kR + 5, 16, 3));
            }
        }
        if (console.mults > 0)
        {
            const float x0 = multX (0) - 22, x1 = multX (console.mults - 1) + 22;
            const auto span = juce::Rectangle<float> (x0, kHeadY, x1 - x0, 24);
            g.setColour (juce::Colour (0xff8a9099)); g.fillRect (span.withY (kHeadY + 22).withHeight (2.0f).reduced (3, 0));
            g.setFont (juce::FontOptions (9.0f, juce::Font::bold));
            g.drawFittedText ("MULTS", span.withHeight (22).toNearestInt(), juce::Justification::centred, 1);
        }
        for (int m = 0; m < console.mults; ++m)
        {
            const auto p = jackPos ({ mdaw::Jack::mult, m });
            g.setColour (juce::Colour (0xff2a2e33));
            g.fillRoundedRectangle (p.x - 15, p.y - 40, 30, 80, 6);
            const bool lit = dragging && ! (dragFrom == mdaw::Jack { mdaw::Jack::mult, m });
            const bool over = hover && *hover == mdaw::Jack { mdaw::Jack::mult, m };
            for (float dy : { -20.0f, 20.0f })
                jackShape (g, { p.x, p.y + dy }, juce::Colour (0xff8a9099), lit, over, true);
            g.setColour (juce::Colour (0xffb8bec6));
            g.setFont (juce::FontOptions (10.5f));
            g.drawFittedText ("Mult " + juce::String (m + 1), juce::Rectangle<int> ((int) p.x - 20, (int) kLabelY, 40, 24), juce::Justification::centred, 2);
        }

        // the cords, each ending in an arrow at the jack it feeds; the ones at the jack under the mouse stand out
        const juce::Colour cordColours[] = { juce::Colour (0xffe0573f), juce::Colour (0xff3f8fe0), juce::Colour (0xffe0b13f), juce::Colour (0xff4fc27a), juce::Colour (0xffb06ad8) };
        int k = 0;
        for (auto& c : bay.cords())
        {
            const bool mine = hover && (c.from == *hover || c.to == *hover);
            drawCord (g, jackPos (c.from, true), jackPos (c.to, false), cordColours[(k++) % 5], hover ? (mine ? 1.0f : 0.35f) : 0.85f, mine);
        }
        if (dragging) drawCord (g, jackPos (dragFrom, true), dropTarget ? jackPos (*dropTarget, false) : dragPoint, juce::Colours::white, 0.75f, true);

        // the line at the bottom: what is under the mouse, or how the bay works
        g.setFont (juce::FontOptions (11.0f));
        auto line = getLocalBounds().removeFromBottom (20).reduced (8, 0).toFloat();
        if (hover)
        {
            g.setColour (juce::Colour (0xffe8e6e0));
            g.drawText (describe (*hover), line, juce::Justification::centredLeft);
        }
        else
        {
            g.setColour (juce::Colour (0xff8a9099));
            g.drawText ("Drag an OUT jack (top) to an IN jack (bottom) to patch.  Right-click a jack to send it through a rack unit and back, or to pull its cords.  "
                        "Arrow = normalled (signal flows top to bottom until patched).  Bar: grey normalled, amber half-normal, dark open.",
                        line, juce::Justification::centredLeft);
        }
    }

    juce::String getTooltip() override
    {
        if (auto j = hit (getMouseXYRelative().toFloat())) return describe (*j);
        return {};
    }

    void mouseMove (const juce::MouseEvent& e) override { setHover (hit (e.position)); }
    void mouseExit (const juce::MouseEvent&) override { setHover (std::nullopt); }

    void mouseDown (const juce::MouseEvent& e) override
    {
        auto j = hit (e.position);
        if (! j) return;
        if (e.mods.isPopupMenu()) { jackMenu (*j); return; }
        if (j->kind == mdaw::Jack::bottom) return;
        if (j->kind == mdaw::Jack::top && console.bay.pair (j->index).source.node < 0) return;   // nothing comes out of it
        dragFrom = *j; dragging = true; dragPoint = e.position; dropTarget.reset(); repaint();
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (! dragging) return;
        dragPoint = e.position;
        dropTarget.reset();
        if (auto j = hit (e.position); j && accepts (*j)) dropTarget = j;
        hover = dropTarget;
        repaint();
    }

    void mouseUp (const juce::MouseEvent& e) override
    {
        if (! dragging) return;
        dragging = false;
        dropTarget.reset();
        if (auto j = hit (e.position); j && accepts (*j))
            if (! console.bay.patch ({ dragFrom, *j }))
                juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Patchbay",
                                                        "That cord would feed a signal back into itself (or is already there), so it was not patched.");
        changed();
    }

    // one step: point -> rack unit -> back into the same point (Patchbay::loopThrough)
    bool loopThrough (int pairIndex, int rackPair) { return console.bay.loopThrough (pairIndex, rackPair); }

private:
    Console& console;
    static constexpr float kR = 7.0f;
    static constexpr float kHeadY = 18.0f, kLabelY = 44.0f, kTopY = 84.0f, kBottomY = 134.0f;
    bool dragging = false;
    mdaw::Jack dragFrom;
    std::optional<mdaw::Jack> hover, dropTarget;
    juce::Point<float> dragPoint;

    void changed() { repaint(); if (onChange) onChange(); }
    void setHover (std::optional<mdaw::Jack> j)
    {
        const bool same = (! j && ! hover) || (j && hover && *j == *hover);
        if (same) return;
        hover = j;
        repaint();
    }

public:
    static constexpr float kPitch = 40.0f, kLegend = 58.0f, kGroupGap = 12.0f;

    // the width the bay needs for the console as it stands
    int idealWidth() const { return (int) (multX (std::max (0, console.mults - 1)) + 40.0f); }

private:
    // where each pair stands: groups in order, a gap between groups
    float pairX (int pairIndex) const
    {
        float x = kLegend;
        for (auto& grp : groups())
        {
            for (int i : grp.pairs) { if (i == pairIndex) return x + kPitch * 0.5f; x += kPitch; }
            x += kGroupGap;
        }
        return -1000.0f;
    }
    float groupsEnd() const
    {
        float x = kLegend;
        for (auto& grp : groups()) x += kPitch * (float) grp.pairs.size() + kGroupGap;
        return x;
    }
    float multX (int m) const { return groupsEnd() + 20.0f + 50.0f * (float) m; }
    juce::Rectangle<float> groupSpan (const Group& grp) const
    {
        const float x0 = pairX (grp.pairs.front()) - kPitch * 0.5f;
        return { x0 + 1, kHeadY, kPitch * (float) grp.pairs.size() - 2, 24 };
    }

    juce::Point<float> jackPos (mdaw::Jack j, bool asSource = true) const
    {
        if (j.kind == mdaw::Jack::mult) return { multX (j.index), (kTopY + kBottomY) * 0.5f + (asSource ? 20.0f : -20.0f) };
        return { pairX (j.index), j.kind == mdaw::Jack::top ? kTopY : kBottomY };
    }

    std::optional<mdaw::Jack> hit (juce::Point<float> p) const
    {
        for (auto& grp : groups())
            for (int i : grp.pairs)
                for (auto kind : { mdaw::Jack::top, mdaw::Jack::bottom })
                    if (jackPos ({ kind, i }).getDistanceFrom (p) <= kR + 3) return mdaw::Jack { kind, i };
        for (int m = 0; m < console.mults; ++m)
        {
            const auto c = jackPos ({ mdaw::Jack::mult, m });
            if (std::abs (p.x - c.x) <= 15 && std::abs (p.y - (c.y - 20)) <= 40) return mdaw::Jack { mdaw::Jack::mult, m };
        }
        return std::nullopt;
    }

    // can the cord being dragged go into this jack?
    bool accepts (const mdaw::Jack& j) const
    {
        if (j == dragFrom || j.kind == mdaw::Jack::top) return false;
        if (j.kind == mdaw::Jack::bottom && console.bay.pair (j.index).dest.node < 0) return false;
        return true;
    }

    const Group* groupOf (int pairIndex, int* pos = nullptr) const
    {
        static thread_local std::vector<Group> cache;
        cache = groups();
        for (auto& grp : cache)
            for (size_t k = 0; k < grp.pairs.size(); ++k)
                if (grp.pairs[k] == pairIndex) { if (pos != nullptr) *pos = (int) k; return &grp; }
        return nullptr;
    }

    juce::String chanName (int k) const
    {
        int n = 0;
        for (auto& s : console.sections)
            for (size_t c = 0; c < s.channels.size(); ++c, ++n)
                if (n == k) return juce::String (s.name) + " " + juce::String ((int) c + 1);
        return "channel " + juce::String (k + 1);
    }
    juce::String rackUnitName (int u) const
    {
        juce::String n = "Rack " + juce::String (u + 1);
        if (u >= 0 && u < (int) console.outboard.size() && console.outboard[(size_t) u].rack != nullptr)
            if (auto& unit = console.outboard[(size_t) u].rack->units()[0]) n << " (" << unit->name() << ")";
        return n;
    }

    // what is behind a jack, in words
    juce::String describe (const mdaw::Jack& j) const
    {
        if (j.kind == mdaw::Jack::mult) return "Mult " + juce::String (j.index + 1) + ": everything patched into it is summed and comes out of every jack";
        int k = 0;
        const auto* grp = groupOf (j.index, &k);
        if (grp == nullptr) return {};
        const bool top = j.kind == mdaw::Jack::top;
        const juce::String jack = juce::String (console.bay.pair (j.index).label) + (top ? " OUT: " : " IN: ");
        auto busName = [this] (int b) { return "aux " + juce::String (b + 1) + (console.buses[(size_t) b].name.empty() ? juce::String() : " (" + juce::String (console.buses[(size_t) b].name) + ")"); };
        auto instName = [this] (int t) { return "instrument " + juce::String (t + 1) + (console.instruments[(size_t) t].name.empty() ? juce::String() : " (" + juce::String (console.instruments[(size_t) t].name) + ")"); };
        switch (grp->kind)
        {
            case Kind::tapeIn:   return jack + (top ? "interface input " + juce::String (k + 1) + " (send it through a rack unit to record it with the unit, an amp or a NAM)"
                                                    : "into tape track " + juce::String (k + 1) + "'s record input (patch an Inst, Aux or channel OUT here to record it)");
            case Kind::tapeOut:  return jack + (top ? "tape track " + juce::String (k + 1) + " playback" : "into " + chanName (k) + "'s strip");
            case Kind::insert:   return jack + (top ? "insert SEND: " + chanName (k) + " after its strip, before its inserts and fader. Patch it to a rack unit's IN"
                                                    : "insert RETURN: into " + chanName (k) + "'s inserts and fader. Patch a rack unit's OUT here");
            case Kind::chanOut:  return jack + (top ? chanName (k) + " after its fader" : "into the mix bus");
            case Kind::auxIn:    return jack + (top ? "spare, nothing comes out of it" : "into " + busName (k) + ", along with its sends");
            case Kind::auxOut:   return jack + (top ? busName (k) + " after its fader" : "into the mix bus");
            case Kind::instSrc:  return jack + (top ? instName (k) + ", straight from the plugin" : "into " + instName (k) + "'s strip");
            case Kind::instOut:  return jack + (top ? instName (k) + " after its fader" : "into the mix bus");
            case Kind::rack:     return jack + (top ? rackUnitName (k) + "'s output: patch it back into the console (an insert RETURN, a tape IN...)"
                                                    : rackUnitName (k) + "'s input: patch an insert SEND or any OUT here");
            case Kind::mixInsert:return jack + (top ? "the mix after the bus comp and master insert (a copy; the mix keeps going)"
                                                    : "RETURN into the master fader (patching here breaks the normal)");
        }
        return {};
    }

    void jackMenu (const mdaw::Jack& j)
    {
        auto& bay = console.bay;
        juce::PopupMenu menu;
        menu.addSectionHeader (describe (j).upToFirstOccurrenceOf (":", false, false));
        const auto* grp = j.kind == mdaw::Jack::mult ? nullptr : groupOf (j.index);
        const auto kind = grp != nullptr ? grp->kind : Kind::mixInsert;
        const int pairIndex = j.index;
        const bool insertable = grp != nullptr && kind != Kind::rack && kind != Kind::auxIn
                                && bay.pair (pairIndex).source.node >= 0 && bay.pair (pairIndex).dest.node >= 0;
        if (insertable)
        {
            juce::PopupMenu units;
            for (int u = 0; u < (int) console.outboard.size(); ++u)
                units.addItem (rackUnitName (u), [this, pairIndex, u, sp = juce::Component::SafePointer<PatchbayView> (this)]
                {
                    if (sp == nullptr) return;
                    if (! loopThrough (pairIndex, console.outboard[(size_t) u].pair))
                        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Patchbay", "That would feed a signal back into itself, so nothing was patched.");
                    changed();
                });
            if (console.outboard.empty()) menu.addItem ("Send through a rack unit and back (add a unit to the Rack first)", false, false, [] {});
            else menu.addSubMenu ("Send through a rack unit and back", units);
        }
        if (grp != nullptr && kind == Kind::rack)   // a rack unit: put it into a point of the console
        {
            const int rackPair = pairIndex;
            auto points = [this, rackPair] (juce::PopupMenu& sub, Kind want)
            {
                for (auto& gr : groups())
                    if (gr.kind == want)
                        for (int i : gr.pairs)
                            sub.addItem (juce::String (console.bay.pair (i).label), [this, i, rackPair]
                            {
                                if (! loopThrough (i, rackPair))
                                    juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Patchbay", "That would feed a signal back into itself, so nothing was patched.");
                                changed();
                            });
            };
            juce::PopupMenu ins, outs, auxes, inst, rec;
            points (rec, Kind::tapeIn);
            menu.addSubMenu ("Put it before the tape (record through it)", rec);
            points (ins, Kind::insert); points (outs, Kind::chanOut); points (auxes, Kind::auxOut); points (inst, Kind::instOut);
            menu.addSubMenu ("Put it in a channel insert", ins);
            menu.addSubMenu ("Put it after a channel's fader", outs);
            if (auxes.getNumItems() > 0) menu.addSubMenu ("Put it after an aux", auxes);
            if (inst.getNumItems() > 0) menu.addSubMenu ("Put it after an instrument", inst);
            menu.addItem ("Put it on the mix insert", [this, rackPair]
            {
                if (! loopThrough (console.insertPair, rackPair))
                    juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Patchbay", "That would feed a signal back into itself, so nothing was patched.");
                changed();
            });
        }
        const bool hasCords = std::any_of (bay.cords().begin(), bay.cords().end(), [&j] (const mdaw::Cord& c) { return c.from == j || c.to == j; });
        menu.addSeparator();
        menu.addItem ("Pull the cords from this jack", hasCords, false, [this, j] { console.bay.clearJack (j); changed(); });
        if (grp != nullptr && (kind == Kind::rack || insertable))
        {
            const bool pairCords = std::any_of (bay.cords().begin(), bay.cords().end(), [pairIndex] (const mdaw::Cord& c)
                { return (c.from.kind == mdaw::Jack::top && c.from.index == pairIndex) || (c.to.kind == mdaw::Jack::bottom && c.to.index == pairIndex); });
            menu.addItem ("Pull the cords from both jacks (back to normal)", pairCords, false, [this, pairIndex]
            {
                console.bay.clearJack ({ mdaw::Jack::top, pairIndex });
                console.bay.clearJack ({ mdaw::Jack::bottom, pairIndex });
                changed();
            });
        }
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetScreenArea (localAreaToGlobal (juce::Rectangle<int> (1, 1).withPosition (getMouseXYRelative()))));
    }

    static juce::Colour groupColour (Kind k)
    {
        switch (k)
        {
            case Kind::tapeIn: case Kind::tapeOut: return juce::Colour (0xffc9a24a);
            case Kind::insert:    return juce::Colour (0xff3fb8b0);
            case Kind::chanOut:   return juce::Colour (0xff8a9099);
            case Kind::auxIn: case Kind::auxOut: return juce::Colour (0xff6f8fe0);
            case Kind::instSrc: case Kind::instOut: return juce::Colour (0xffb06ad8);
            case Kind::rack:      return juce::Colour (0xffd07a3a);
            case Kind::mixInsert: return juce::Colour (0xffe0573f);
        }
        return juce::Colours::grey;
    }

    static juce::Colour normalColour (mdaw::Normal n)
    {
        return n == mdaw::Normal::normalled ? juce::Colour (0xff8a9099) : n == mdaw::Normal::halfNormal ? juce::Colour (0xffe0b13f) : juce::Colour (0xff34383e);
    }

    void drawJack (juce::Graphics& g, const mdaw::Jack& j, juce::Point<float> p, juce::Colour tint) const
    {
        const auto& pr = console.bay.pair (j.index);
        const bool live = j.kind == mdaw::Jack::top ? pr.source.node >= 0 : pr.dest.node >= 0;
        const bool lit = dragging && accepts (j);
        const bool over = hover && *hover == j;
        jackShape (g, p, tint, lit, over, live);
    }

    static void jackShape (juce::Graphics& g, juce::Point<float> p, juce::Colour tint, bool lit, bool over, bool live)
    {
        if (lit) { g.setColour (juce::Colour (0x554fc27a)); g.fillEllipse (p.x - kR - 4, p.y - kR - 4, 2 * kR + 8, 2 * kR + 8); }
        g.setColour (live ? juce::Colour (0xff3a3f46) : juce::Colour (0xff24272b)); g.fillEllipse (p.x - kR, p.y - kR, 2 * kR, 2 * kR);
        g.setColour (over ? juce::Colours::white : lit ? juce::Colour (0xff4fc27a) : tint.withAlpha (live ? 0.75f : 0.25f));
        g.drawEllipse (p.x - kR, p.y - kR, 2 * kR, 2 * kR, over || lit ? 2.0f : 1.2f);
        g.setColour (juce::Colour (0xff0b0c0d)); g.fillEllipse (p.x - 3, p.y - 3, 6, 6);
    }

    static void arrow (juce::Graphics& g, juce::Point<float> a, juce::Point<float> b, juce::Colour c, float w)
    {
        g.setColour (c);
        g.drawArrow ({ a, b }, w, w * 3.5f, w * 3.2f);
    }

    static void drawCord (juce::Graphics& g, juce::Point<float> a, juce::Point<float> b, juce::Colour c, float alpha, bool bold)
    {
        juce::Path p; p.startNewSubPath (a);
        const float sag = std::min (50.0f, 20.0f + 0.1f * a.getDistanceFrom (b));
        p.cubicTo (a.x, a.y + sag, b.x, b.y + sag, b.x, b.y);
        g.setColour (c.withAlpha (alpha)); g.strokePath (p, juce::PathStrokeType (bold ? 3.6f : 3.0f));
        // the plug at the far end: a small head pointing into the jack it feeds
        juce::Path head;
        head.addTriangle (b.x - 5, b.y + 9, b.x + 5, b.y + 9, b.x, b.y + 2);
        g.fillPath (head);
    }
};
