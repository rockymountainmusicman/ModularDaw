#pragma once

// The piano roll: edits the notes of one MIDI clip.
//
//   click an empty spot     add a note there (drag right to set its length); you hear it
//   drag a note             move it (time and pitch); drag its right end to change its length. Selected notes move together
//   Ctrl + click            add a note to the selection, or take it out;  Shift + drag on an empty spot: select a box
//                           (Ctrl + drag: add a box to the selection)
//   Ctrl A / Esc            select every note / none;  Delete removes the selected notes
//   double-click a note     remove it;  right-click for more
//   Alt + wheel on a note   its velocity (all the selected ones, if it is selected)
//   Snap                    the grid notes land on; Alt while dragging for none
// Under the notes, a lane shows velocity (or volume, expression, mod wheel, sustain): drag across it to draw,
// Alt + drag for a straight line. The tools (MidiTools.h) work on the selected notes, or on all when none are.
// The clip's window on the reel is the lit part; notes outside it are kept but do not play. Each edit swaps in a new
// copy of the clip (MidiTrack.h), so the reel and the sound follow at once.
#include "MiniTransport.h"
#include <juce_gui_basics/juce_gui_basics.h>
#include "MidiTrack.h"
#include "MidiTools.h"
#include "InsertRack.h"

class PianoRoll final : public juce::Component
{
public:
    static constexpr int kKeys = 46, kRuler = 20, kRow = 11;
    std::function<void (const juce::MidiMessage&)> onAudition;
    std::function<void()> onSelectionChanged;

    // resolve: the clip's track, or nullptr once the track has gone (its instrument track removed)
    PianoRoll (std::function<MidiTrack*()> resolve, uint64_t id) : track (std::move (resolve)), clipId (id) { setWantsKeyboardFocus (true); refreshSize(); }

    double ppb = 48.0;      // pixels per beat
    double snap = 0.25;     // beats; 0: off
    double newLength = 0.25;

    std::shared_ptr<MidiClip> clip() const { auto* t = track(); return t != nullptr ? t->find (clipId) : nullptr; }

    void refreshSize()
    {
        auto c = clip();
        double last = 16;
        if (c != nullptr)
        {
            last = std::max (last, c->offset + c->length);
            for (auto& n : c->notes) last = std::max (last, n.beat + n.length);
        }
        setSize (kKeys + (int) ((last + 8) * ppb), kRuler + 128 * kRow);
    }

    // ---- the selection: one flag per note of the clip, in its order ----
    const miditools::Selection& selection() { syncSelection(); return sel; }
    int selectedCount() { syncSelection(); return miditools::count (sel); }
    void setSelection (miditools::Selection s) { sel = std::move (s); syncSelection(); changed(); }
    void selectAll() { if (auto c = clip()) { sel.assign (c->notes.size(), 1); changed(); } }
    void selectNone() { sel.assign (sel.size(), 0); changed(); }
    void invertSelection() { syncSelection(); for (auto& f : sel) f = f ? 0 : 1; changed(); }

    // reel beat of the clip's beat 0 (for grids that line up with the reel's bars)
    double shift() const { auto c = clip(); return c != nullptr ? c->start - c->offset : 0.0; }

    // runs a tool on a copy of the notes and the selection, then puts the result in the clip
    void edit (const std::function<void (std::vector<MidiNote>&, miditools::Selection&)>& fn)
    {
        auto c = clip();
        if (c == nullptr) return;
        syncSelection();
        auto m = c->copy();
        auto s = sel;
        fn (m->notes, s);
        miditools::sortWith (m->notes, s);
        growToHold (*m);
        commit (*c, m);
        sel = std::move (s);
        changed();
    }

    // changes the clip's events (the controller lanes)
    void editEvents (const std::function<void (std::vector<MidiEvent>&)>& fn)
    {
        auto c = clip();
        if (c == nullptr) return;
        auto m = c->copy();
        fn (m->events);
        commit (*c, m);
        repaint();
    }

    void removeSelected() { edit ([] (auto& n, auto& s) { miditools::removeSelected (n, s); }); }

    void quantize()   // plain, to the snap grid
    {
        if (snap <= 0) return;
        const double sh = shift();
        edit ([this, sh] (auto& n, auto& s) { miditools::quantize (n, s, snap, sh); });
    }

    float xOf (double beat) const { return (float) kKeys + (float) (beat * ppb); }
    double beatAt (float x) const { return std::max (0.0, (double) (x - (float) kKeys) / ppb); }
    double snapNear (double b, bool free) const { return free || snap <= 0 ? b : std::round (b / snap) * snap; }

    void paint (juce::Graphics& g) override
    {
        auto c = clip();
        g.fillAll (juce::Colour (0xff17191c));
        if (c == nullptr) return;
        syncSelection();
        const auto vis = visibleArea();

        // rows: black keys darker, a line at each C
        for (int nn = 0; nn < 128; ++nn)
        {
            const int y = yOf (nn);
            const bool black = juce::MidiMessage::isMidiNoteBlack (nn);
            g.setColour (black ? juce::Colour (0xff1b1e21) : juce::Colour (0xff22262a));
            g.fillRect (kKeys, y, getWidth() - kKeys, kRow);
            if (nn % 12 == 0) { g.setColour (juce::Colour (0xff343a40)); g.drawHorizontalLine (y + kRow - 1, (float) kKeys, (float) getWidth()); }
        }

        // the clip's window lit, the rest dimmed
        const float w0 = xOf (c->offset), w1 = xOf (c->offset + c->length);
        g.setColour (juce::Colour (0x10ffffff));
        g.fillRect (w0, (float) kRuler, w1 - w0, (float) getHeight());
        g.setColour (juce::Colour (0xff4f9a6a));
        g.drawVerticalLine ((int) w0, (float) kRuler, (float) getHeight());
        g.drawVerticalLine ((int) w1, (float) kRuler, (float) getHeight());

        // grid: bars, beats and the snap
        const double bpb = beatsPerBar();
        const double sh = c->start - c->offset;   // reel beat = clip beat + shift
        const double step = snap > 0 ? snap : 0.25;
        const double b0 = std::floor (beatAt ((float) vis.getX()) / step) * step;
        for (double b = b0; xOf (b) < (float) vis.getRight(); b += step)
        {
            const double reel = b + sh;
            const bool bar = std::abs (reel / bpb - std::round (reel / bpb)) < 1e-6;
            const bool beat = std::abs (reel - std::round (reel)) < 1e-6;
            g.setColour (bar ? juce::Colour (0xff4a525a) : beat ? juce::Colour (0xff30363c) : juce::Colour (0xff262a2f));
            g.drawVerticalLine ((int) xOf (b), (float) kRuler, (float) getHeight());
        }

        // notes (the ones being dragged drawn where they are going)
        for (size_t i = 0; i < c->notes.size(); ++i)
        {
            const bool isSel = sel[i] != 0;
            if (drag.active && moving (i)) continue;
            const auto& n = c->notes[i];
            drawNote (g, n, isSel, n.beat >= c->offset && n.beat < c->offset + c->length);
        }
        if (drag.active)
            for (size_t i = 0; i < c->notes.size(); ++i)
                if (moving (i)) drawNote (g, dragged (c->notes[i]), true, true);

        if (box.active)
        {
            g.setColour (juce::Colour (0x223a7bd5)); g.fillRect (box.rect());
            g.setColour (juce::Colour (0xff3a7bd5)); g.drawRect (box.rect(), 1.0f);
        }

        // ruler with the reel's bar numbers
        g.setColour (juce::Colour (0xff2a2d31));
        g.fillRect (vis.getX(), vis.getY(), vis.getWidth(), kRuler);
        g.setColour (juce::Colour (0xff8e959d));
        g.setFont (juce::FontOptions (11.0f));
        const double firstBar = std::floor ((beatAt ((float) vis.getX()) + sh) / bpb) * bpb;
        for (double reel = firstBar; xOf (reel - sh) < (float) vis.getRight(); reel += bpb)
        {
            const float x = xOf (reel - sh);
            if (x < (float) (vis.getX() + kKeys)) continue;
            g.drawVerticalLine ((int) x, (float) (vis.getY() + kRuler - 6), (float) (vis.getY() + kRuler));
            g.drawText (juce::String ((int) std::llround (reel / bpb) + 1), (int) x + 3, vis.getY() + 2, 40, 14, juce::Justification::left);
        }

        // keyboard stays at the left edge
        for (int nn = 0; nn < 128; ++nn)
        {
            const int y = yOf (nn);
            const bool black = juce::MidiMessage::isMidiNoteBlack (nn);
            g.setColour (black ? juce::Colour (0xff2b2e33) : juce::Colour (0xffd9dde2));
            g.fillRect (vis.getX(), y, kKeys, kRow - 1);
            if (nn % 12 == 0)
            {
                g.setColour (juce::Colour (0xff3a3f45));
                g.setFont (juce::FontOptions (9.0f));
                g.drawText (juce::MidiMessage::getMidiNoteName (nn, true, true, 3), vis.getX() + 2, y, kKeys - 4, kRow, juce::Justification::centredRight);
            }
        }
        g.setColour (juce::Colour (0xff2a2d31));
        g.fillRect (vis.getX(), vis.getY(), kKeys, kRuler);
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        grabKeyboardFocus();
        auto c = clip();
        if (c == nullptr || e.y < visibleArea().getY() + kRuler) return;
        syncSelection();
        if (e.x < visibleArea().getX() + kKeys) { audition (noteAt ((float) e.y), 0.8f); auditioned = noteAt ((float) e.y); return; }
        const int i = findNote (*c, e.position);
        drag = {};
        box = {};
        drag.downX = e.position.x; drag.downY = e.position.y;

        if (e.mods.isPopupMenu())
        {
            if (i >= 0 && ! sel[(size_t) i]) { selectOnly (i); }
            if (i >= 0) noteMenu (i);
            repaint();
            return;
        }
        if (i < 0 && (e.mods.isShiftDown() || e.mods.isCommandDown()))   // a box around notes
        {
            box.active = true; box.add = e.mods.isCommandDown(); box.a = box.b = e.position;   // Ctrl adds to what is selected
            box.before = box.add ? sel : miditools::Selection (sel.size(), 0);
            return;
        }
        if (i >= 0 && e.mods.isCommandDown())   // in or out of the selection
        {
            sel[(size_t) i] = sel[(size_t) i] ? 0 : 1;
            changed();
            if (! sel[(size_t) i]) return;
        }
        else if (i >= 0 && ! sel[(size_t) i]) selectOnly (i);

        if (i < 0)
        {
            // a new note, then the drag sets its length
            MidiNote n;
            n.beat = std::max (0.0, snapDown (beatAt (e.position.x), e.mods.isAltDown()));
            n.note = noteAt (e.position.y);
            n.length = newLength;
            n.velocity = lastVelocity;
            auto m = c->copy();
            m->notes.push_back (n);
            auto s = miditools::Selection (sel.size(), 0);
            s.push_back (1);
            miditools::sortWith (m->notes, s);
            growToHold (*m);
            commit (*c, m);
            sel = s;
            drag.index = indexOfNote (*m, n); drag.mode = Mode::resize; drag.original = n;
            audition (n.note, n.velocity);
            auditioned = n.note;
            changed();
            return;
        }
        drag.index = i; drag.original = c->notes[(size_t) i];
        drag.mode = xOf (drag.original.beat + drag.original.length) - e.position.x < 6 ? Mode::resize : Mode::move;
        audition (drag.original.note, drag.original.velocity);
        auditioned = drag.original.note;
        repaint();
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (box.active)
        {
            box.b = e.position;
            if (auto c = clip())
            {
                sel = box.before;
                sel.resize (c->notes.size(), 0);
                const auto r = box.rect();
                for (size_t i = 0; i < c->notes.size(); ++i)
                {
                    auto& n = c->notes[i];
                    auto nr = juce::Rectangle<float>::leftTopRightBottom (xOf (n.beat), (float) yOf (n.note), std::max (xOf (n.beat) + 4, xOf (n.beat + n.length)), (float) (yOf (n.note) + kRow));
                    if (nr.intersects (r)) sel[i] = 1;
                }
                changed();
            }
            return;
        }
        if (drag.index < 0) return;
        if (! drag.active && e.getDistanceFromDragStart() < 2 && drag.mode == Mode::move) return;
        drag.active = true;
        drag.dx = e.position.x - drag.downX; drag.dy = e.position.y - drag.downY;
        drag.free = e.mods.isAltDown();
        const auto n = dragged (drag.original);
        if (n.note != auditioned && drag.mode == Mode::move) { stopAudition(); audition (n.note, n.velocity); auditioned = n.note; }
        repaint();
    }

    void mouseUp (const juce::MouseEvent&) override
    {
        stopAudition();
        if (box.active) { box = {}; repaint(); return; }
        auto c = clip();
        if (c != nullptr && drag.active && drag.index >= 0 && drag.index < (int) c->notes.size())
        {
            syncSelection();
            const auto lead = dragged (drag.original);
            edit ([this] (auto& notes, auto& s)
            {
                for (size_t i = 0; i < notes.size(); ++i) if (i < s.size() && s[i]) notes[i] = dragged (notes[i]);
            });
            newLength = lead.length;
        }
        drag = {};
        repaint();
    }

    void mouseDoubleClick (const juce::MouseEvent& e) override
    {
        auto c = clip();
        if (c == nullptr) return;
        const int i = findNote (*c, e.position);
        if (i >= 0) { selectOnly (i); removeSelected(); }
    }

    void mouseMove (const juce::MouseEvent& e) override
    {
        auto c = clip();
        const int i = c != nullptr ? findNote (*c, e.position) : -1;
        if (i < 0) { setMouseCursor (e.mods.isShiftDown() ? juce::MouseCursor::CrosshairCursor : juce::MouseCursor::NormalCursor); return; }
        const auto& n = c->notes[(size_t) i];
        setMouseCursor (xOf (n.beat + n.length) - e.position.x < 6 ? juce::MouseCursor::LeftRightResizeCursor : juce::MouseCursor::DraggingHandCursor);
    }

    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override
    {
        auto c = clip();
        if (e.mods.isAltDown() && c != nullptr)
        {
            const int i = findNote (*c, e.position);
            if (i >= 0)
            {
                syncSelection();
                if (! sel[(size_t) i]) selectOnly (i);
                const float d = w.deltaY > 0 ? 0.05f : -0.05f;
                edit ([d] (auto& n, auto& s) { for (size_t k = 0; k < n.size(); ++k) if (s[k]) n[k].velocity = miditools::clampVel (n[k].velocity + d); });
                if (auto now = clip(); now != nullptr && i < (int) now->notes.size()) lastVelocity = now->notes[(size_t) i].velocity;
                return;
            }
        }
        if (e.mods.isCommandDown())
        {
            ppb = std::clamp (ppb * (w.deltaY > 0 ? 1.2 : 1.0 / 1.2), 8.0, 400.0);
            refreshSize();
            repaint();
            changed();
            return;
        }
        juce::Component::mouseWheelMove (e, w);
    }

    bool keyPressed (const juce::KeyPress& k) override
    {
        if (k == juce::KeyPress::deleteKey || k == juce::KeyPress::backspaceKey) { if (selectedCount() > 0) removeSelected(); return true; }
        if (k.getModifiers().isCommandDown() && (k.getKeyCode() == 'A' || k.getKeyCode() == 'a')) { selectAll(); return true; }
        if (k == juce::KeyPress::escapeKey) { selectNone(); return true; }
        return false;
    }

    float lastVelocity = 0.8f;

private:
    enum class Mode { move, resize };
    struct Drag
    {
        int index = -1; Mode mode = Mode::move; MidiNote original;
        float downX = 0, downY = 0, dx = 0, dy = 0; bool active = false, free = false;
    };
    struct Box
    {
        bool active = false, add = false;
        juce::Point<float> a, b;
        miditools::Selection before;
        juce::Rectangle<float> rect() const { return { a, b }; }
    };

    std::function<MidiTrack*()> track;
    uint64_t clipId;
    miditools::Selection sel;
    Drag drag;
    Box box;
    int auditioned = -1;

    void changed() { repaint(); if (onSelectionChanged) onSelectionChanged(); }

    // the clip can change under us (an edit on the reel): keep one flag per note
    void syncSelection()
    {
        auto c = clip();
        const size_t n = c != nullptr ? c->notes.size() : 0;
        if (sel.size() != n) sel.assign (n, 0);
    }

    void selectOnly (int i) { syncSelection(); sel.assign (sel.size(), 0); if (i >= 0 && i < (int) sel.size()) sel[(size_t) i] = 1; changed(); }

    bool moving (size_t i) const { return i < sel.size() && sel[i] != 0; }

    juce::Rectangle<int> visibleArea() const
    {
        if (auto* vp = findParentComponentOfClass<juce::Viewport>()) return vp->getViewArea();
        return getLocalBounds();
    }

    int yOf (int note) const { return kRuler + (127 - note) * kRow; }
    int noteAt (float y) const { return juce::jlimit (0, 127, 127 - (int) std::floor ((y - (float) kRuler) / (float) kRow)); }
    static double beatsPerBar() { auto& ph = HostPlayHead::get(); return std::max (1, ph.numerator.load()) * 4.0 / std::max (1, ph.denominator.load()); }
    double snapDown (double b, bool free) const { return free || snap <= 0 ? b : std::floor (b / snap) * snap; }

    // where the drag puts a note: the lead note snaps, the others keep their distance from it
    MidiNote dragged (const MidiNote& from) const
    {
        auto n = from;
        const double db = (double) drag.dx / ppb;
        const auto& o = drag.original;
        if (drag.mode == Mode::move)
        {
            const double moved = snapNear (o.beat + db, drag.free) - o.beat;
            const int dn = -(int) std::round (drag.dy / (float) kRow);
            n.beat = std::max (0.0, from.beat + moved);
            n.note = juce::jlimit (0, 127, from.note + dn);
        }
        else
        {
            const double minLen = snap > 0 && ! drag.free ? snap : 1.0 / 64;
            const double end = snapNear (o.beat + o.length + db, drag.free);
            const double dl = std::max (minLen, end - o.beat) - o.length;
            n.length = std::max (minLen, from.length + dl);
        }
        return n;
    }

    int findNote (const MidiClip& c, juce::Point<float> p) const
    {
        for (int i = (int) c.notes.size() - 1; i >= 0; --i)
        {
            auto& n = c.notes[(size_t) i];
            const float x0 = xOf (n.beat), x1 = std::max (x0 + 4, xOf (n.beat + n.length));
            const int y = yOf (n.note);
            if (p.x >= x0 && p.x <= x1 && p.y >= (float) y && p.y < (float) (y + kRow)) return i;
        }
        return -1;
    }

    static int indexOfNote (const MidiClip& c, const MidiNote& n)
    {
        for (size_t i = 0; i < c.notes.size(); ++i)
        {
            auto& x = c.notes[i];
            if (x.note == n.note && std::abs (x.beat - n.beat) < 1e-9 && std::abs (x.length - n.length) < 1e-9) return (int) i;
        }
        return -1;
    }

    static void growToHold (MidiClip& m)   // the clip grows to hold a note past its end
    {
        for (auto& n : m.notes) if (n.beat + n.length > m.offset + m.length && n.beat < m.offset + m.length + 64) m.length = n.beat + n.length - m.offset;
    }

    void drawNote (juce::Graphics& g, const MidiNote& n, bool isSelected, bool inside)
    {
        const float x0 = xOf (n.beat), x1 = std::max (x0 + 3, xOf (n.beat + n.length));
        auto r = juce::Rectangle<float> (x0, (float) yOf (n.note) + 1, x1 - x0 - 1, (float) kRow - 2);
        auto col = juce::Colour (0xff3d8c5a).interpolatedWith (juce::Colour (0xffb4f5c8), n.velocity);
        if (! inside) col = col.withAlpha (0.35f);
        g.setColour (col);
        g.fillRoundedRectangle (r, 2);
        g.setColour (isSelected ? juce::Colour (0xffd8b23f) : juce::Colour (0xff1c3a27));
        g.drawRoundedRectangle (r, 2, isSelected ? 1.5f : 1.0f);
    }

    void commit (const MidiClip& old, std::shared_ptr<MidiClip> with)
    {
        if (auto* t = track()) t->replace (&old, { std::move (with) });
        refreshSize();
    }

    void noteMenu (int)
    {
        const int n = selectedCount();
        juce::PopupMenu m;
        m.addItem (n > 1 ? "Remove the " + juce::String (n) + " selected notes  (Delete)" : juce::String ("Remove  (double-click, Delete)"), [this] { removeSelected(); });
        juce::PopupMenu vel;
        for (int v : { 127, 110, 96, 80, 64, 48, 32 })
            vel.addItem (juce::String (v), [this, v]
            {
                lastVelocity = (float) v / 127.0f;
                edit ([v] (auto& notes, auto& s) { miditools::setVelocity (notes, s, (float) v / 127.0f); });
            });
        m.addSubMenu ("Velocity", vel);
        m.addItem ("Select every note of this pitch", [this]
        {
            auto c = clip();
            if (c == nullptr) return;
            syncSelection();
            std::set<int> pitches;
            for (size_t i = 0; i < c->notes.size(); ++i) if (sel[i]) pitches.insert (c->notes[i].note);
            for (size_t i = 0; i < c->notes.size(); ++i) if (pitches.count (c->notes[i].note)) sel[i] = 1;
            changed();
        });
        m.showMenuAsync (juce::PopupMenu::Options());
    }

    void audition (int note, float velocity) { if (onAudition) onAudition (juce::MidiMessage::noteOn (1, note, juce::jlimit (0.05f, 1.0f, velocity))); }
    void stopAudition()
    {
        if (auditioned >= 0 && onAudition) onAudition (juce::MidiMessage::noteOff (1, auditioned));
        auditioned = -1;
    }
};

// Under the piano roll: one bar per note for its velocity, or a controller drawn as steps (volume CC 7, expression
// CC 11, mod wheel CC 1, sustain CC 64). Drag across to draw; Alt + drag draws a straight line from where you
// pressed. With notes selected, velocity drawing touches only those. Right-click: clear the controller from the clip.
class ControllerLane final : public juce::Component, public juce::SettableTooltipClient
{
public:
    static constexpr int kHeight = 96;
    int cc = -1;   // -1: velocity

    ControllerLane (PianoRoll& r, juce::Viewport& v) : roll (r), viewport (v) {}

    void paint (juce::Graphics& g) override
    {
        g.fillAll (juce::Colour (0xff131517));
        auto area = plot();
        g.setColour (juce::Colour (0xff2a2d31));
        g.fillRect (0, 0, PianoRoll::kKeys, getHeight());
        for (float f : { 0.25f, 0.5f, 0.75f }) { g.setColour (juce::Colour (0xff22262a)); g.drawHorizontalLine ((int) yOf (f), (float) area.getX(), (float) getWidth()); }
        g.setColour (juce::Colour (0xff8e959d)); g.setFont (juce::FontOptions (10.0f));
        g.drawFittedText (laneName(), 2, 2, PianoRoll::kKeys - 4, getHeight() - 4, juce::Justification::centredTop, 4);

        auto c = roll.clip();
        if (c == nullptr) return;
        g.reduceClipRegion (area);
        if (cc < 0)
        {
            const auto& sel = roll.selection();
            const auto& notes = working.empty() ? c->notes : working;
            for (size_t i = 0; i < notes.size(); ++i)
            {
                const float x = xOf (notes[i].beat), y = yOf (notes[i].velocity);
                const bool s = i < sel.size() && sel[i];
                g.setColour (s ? juce::Colour (0xffd8b23f) : juce::Colour (0xff6fcf8f));
                g.fillRect (juce::Rectangle<float>::leftTopRightBottom (x, y, x + 3, (float) area.getBottom()));
                g.fillEllipse (x - 1.5f, y - 3, 6, 6);
            }
        }
        else
        {
            const auto& events = workingEvents.empty() && ! drawing ? c->events : workingEvents;
            juce::Path p;
            bool started = false;
            float lastY = 0;
            for (auto& e : events)
            {
                if (! miditools::isCC (e, cc)) continue;
                const float x = xOf (e.beat), y = yOf ((float) e.bytes[2] / 127.0f);
                if (! started) { p.startNewSubPath ((float) area.getX(), y); started = true; }
                else p.lineTo (x, lastY);
                p.lineTo (x, y);
                lastY = y;
                g.setColour (juce::Colour (0xff3a7bd5)); g.fillEllipse (x - 2, y - 2, 4, 4);
            }
            if (started) { p.lineTo ((float) getWidth(), lastY); g.setColour (juce::Colour (0xff6aa5f0)); g.strokePath (p, juce::PathStrokeType (1.5f)); }
            else { g.setColour (juce::Colour (0xff5a6168)); g.drawText ("no " + laneName() + " in this clip: drag to draw it", area.reduced (8), juce::Justification::centredLeft); }
        }
        if (hoverValue >= 0) { g.setColour (juce::Colour (0xffe8ebef)); g.drawText (juce::String (hoverValue), hoverX + 6, 2, 40, 14, juce::Justification::left); }
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        auto c = roll.clip();
        if (c == nullptr || e.x < PianoRoll::kKeys) return;
        if (e.mods.isPopupMenu())
        {
            juce::PopupMenu m;
            if (cc >= 0) m.addItem ("Clear " + laneName() + " from this clip", [this] { const int k = cc; roll.editEvents ([k] (auto& ev) { miditools::clearCC (ev, k); }); });
            else m.addItem ("Velocity: use the Velocity menu above for set, scale, compress, ramp, humanize", false, false, [] {});
            m.showMenuAsync (juce::PopupMenu::Options());
            return;
        }
        drawing = true;
        line = e.mods.isAltDown();
        downAt = last = e.position;
        working = c->notes;
        workingEvents = c->events;
        strokeLo = 1e18; strokeHi = -1e18;
        points.clear();
        apply (e.position, e.position);
        repaint();
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (! drawing) return;
        if (line) { auto c = roll.clip(); if (c != nullptr) { working = c->notes; workingEvents = c->events; points.clear(); strokeLo = 1e18; strokeHi = -1e18; } apply (downAt, e.position); }
        else apply (last, e.position);
        last = e.position;
        hover (e.position);
        repaint();
    }

    void mouseUp (const juce::MouseEvent&) override
    {
        if (! drawing) return;
        drawing = false;
        if (cc < 0)
        {
            auto w = working;
            if (! w.empty())
            {
                roll.edit ([w] (auto& notes, auto&) { if (notes.size() == w.size()) notes = w; });
                roll.lastVelocity = w.back().velocity;
            }
        }
        else if (! points.empty())
        {
            const int k = cc;
            auto pts = points;
            std::sort (pts.begin(), pts.end());
            std::vector<std::pair<double, int>> clean;   // one value per step, the last drawn wins
            for (auto& p : pts) { if (! clean.empty() && std::abs (clean.back().first - p.first) < 1e-9) clean.back().second = p.second; else clean.push_back (p); }
            const double lo = strokeLo, hi = strokeHi;
            roll.editEvents ([k, clean, lo, hi] (auto& ev) { miditools::writeCC (ev, k, lo, hi, clean); });
        }
        working.clear(); workingEvents.clear(); points.clear();
        repaint();
        roll.repaint();
    }

    void mouseMove (const juce::MouseEvent& e) override { hover (e.position); repaint(); }
    void mouseExit (const juce::MouseEvent&) override { hoverValue = -1; repaint(); }

    juce::String laneName() const
    {
        switch (cc)
        {
            case 7:  return "Volume (CC 7)";
            case 11: return "Expression (CC 11)";
            case 1:  return "Mod wheel (CC 1)";
            case 64: return "Sustain (CC 64)";
            default: return "Velocity";
        }
    }

private:
    PianoRoll& roll;
    juce::Viewport& viewport;
    bool drawing = false, line = false;
    juce::Point<float> downAt, last;
    std::vector<MidiNote> working;
    std::vector<MidiEvent> workingEvents;
    std::vector<std::pair<double, int>> points;
    double strokeLo = 0, strokeHi = 0;
    int hoverValue = -1, hoverX = 0;

    juce::Rectangle<int> plot() const { return getLocalBounds().withTrimmedLeft (PianoRoll::kKeys).reduced (0, 6); }
    float xOf (double beat) const { return roll.xOf (beat) - (float) viewport.getViewPositionX(); }
    double beatAt (float x) const { return roll.beatAt (x + (float) viewport.getViewPositionX()); }
    float yOf (float v) const { auto a = plot().toFloat(); return a.getBottom() - v * a.getHeight(); }
    float valueAt (float y) const { auto a = plot().toFloat(); return std::clamp ((a.getBottom() - y) / std::max (1.0f, a.getHeight()), 0.0f, 1.0f); }

    void hover (juce::Point<float> p) { hoverValue = p.x >= PianoRoll::kKeys ? (int) std::lround (valueAt (p.y) * 127) : -1; hoverX = (int) p.x; }

    // the stroke from a to b: notes under it take the line's height; controllers get a point per snap step
    void apply (juce::Point<float> a, juce::Point<float> b)
    {
        if (b.x < a.x) std::swap (a, b);
        const double b0 = beatAt (a.x), b1 = beatAt (b.x);
        auto valueOn = [&] (double beat)
        {
            if (b1 - b0 < 1e-9) return valueAt (b.y);
            const float t = (float) ((beat - b0) / (b1 - b0));
            return valueAt (a.y + (b.y - a.y) * t);
        };
        if (cc < 0)
        {
            const auto& sel = roll.selection();
            const bool only = miditools::any (sel);
            const double slop = 3.0 / roll.ppb;   // a click lands on a note within 3 pixels
            for (size_t i = 0; i < working.size(); ++i)
            {
                if (only && ! (i < sel.size() && sel[i])) continue;
                const double nb = working[i].beat;
                if (nb >= b0 - slop && nb <= b1 + slop) working[i].velocity = miditools::clampVel (valueOn (std::clamp (nb, b0, b1)));
            }
        }
        else
        {
            const double step = roll.snap > 0 ? std::min (roll.snap, 0.25) : 0.0625;
            const double s0 = std::floor (b0 / step) * step;
            for (double s = s0; s <= b1 + 1e-9; s += step)
            {
                points.push_back ({ s, (int) std::lround (valueOn (std::clamp (s, b0, b1)) * 127) });
                strokeLo = std::min (strokeLo, s); strokeHi = std::max (strokeHi, s);
            }
            // the preview: the clip's events with this stroke in them
            if (auto c = roll.clip())
            {
                workingEvents = c->events;
                auto pts = points;
                std::stable_sort (pts.begin(), pts.end(), [] (auto& x, auto& y) { return x.first < y.first; });
                miditools::writeCC (workingEvents, cc, strokeLo, strokeHi, pts);
            }
        }
    }
};

// the piano roll with its tools, in its own window
class MidiEditor final : public juce::Component, private juce::Timer
{
public:
    std::function<void()> onGone;   // the clip was removed from the reel
    MiniTransport mini;             // play, stop, loop and play from the clip's start, filled in by the app

    MidiEditor (std::function<MidiTrack*()> resolve, uint64_t id) : roll (std::move (resolve), id), lane (roll, viewport)
    {
        viewport.setViewedComponent (&roll, false);
        viewport.setScrollBarsShown (true, true);
        addAndMakeVisible (viewport);
        addAndMakeVisible (lane);
        addAndMakeVisible (mini);
        snapLabel.setText ("Snap", juce::dontSendNotification);
        snapLabel.setColour (juce::Label::textColourId, juce::Colour (0xffc9ced4));
        addAndMakeVisible (snapLabel);
        const char* names[] = { "1/4", "1/8", "1/16", "1/32", "1/8 triplet", "1/16 triplet", "Off" };
        for (int i = 0; i < 7; ++i) snapBox.addItem (names[i], i + 1);
        snapBox.setSelectedId (3, juce::dontSendNotification);
        snapBox.onChange = [this]
        {
            const double v[] = { 1.0, 0.5, 0.25, 0.125, 1.0 / 3, 1.0 / 6, 0.0 };
            roll.snap = v[snapBox.getSelectedId() - 1];
            if (roll.snap > 0) roll.newLength = roll.snap;
            roll.repaint();
        };
        addAndMakeVisible (snapBox);

        auto menuButton = [this] (juce::TextButton& b, const char* text, const char* tip, std::function<void()> fn)
        {
            b.setButtonText (text); b.setTooltip (tip); b.onClick = std::move (fn); addAndMakeVisible (b);
        };
        menuButton (quantizeB, "Quantize", "Plain to the snap grid, or Smart: finds the groove the notes were played on and keeps their feel", [this] { quantizeMenu(); });
        menuButton (velocityB, "Velocity", "Set, scale, compress, ramp or humanize the velocity of the selected notes (all, if none are selected)", [this] { velocityMenu(); });
        menuButton (selectB, "Select", "Find doubled notes, notes to thin out, or quiet ones: they are selected for you to check, then Delete", [this] { selectMenu(); });

        laneBox.addItem ("Lane: Velocity", 1);
        laneBox.addItem ("Lane: Volume (CC 7)", 2);
        laneBox.addItem ("Lane: Expression (CC 11)", 3);
        laneBox.addItem ("Lane: Mod wheel (CC 1)", 4);
        laneBox.addItem ("Lane: Sustain (CC 64)", 5);
        laneBox.setSelectedId (1, juce::dontSendNotification);
        laneBox.onChange = [this] { const int ccs[] = { -1, 7, 11, 1, 64 }; lane.cc = ccs[laneBox.getSelectedId() - 1]; lane.repaint(); };
        addAndMakeVisible (laneBox);

        status.setColour (juce::Label::textColourId, juce::Colour (0xffd8b23f));
        status.setFont (juce::FontOptions (12.0f));
        addAndMakeVisible (status);
        roll.onSelectionChanged = [this] { lane.repaint(); showSelection(); };

        hint.setText ("Click to add a note, drag to move, drag its end for length, double-click to remove.  Ctrl click / Shift drag: select.  "
                      "Ctrl A all, Delete removes.  Alt + wheel: velocity.  Ctrl + wheel: zoom.  Lane: drag to draw, Alt drag for a line.", juce::dontSendNotification);
        hint.setColour (juce::Label::textColourId, juce::Colour (0xff8e959d));
        hint.setFont (juce::FontOptions (12.0f));
        addAndMakeVisible (hint);
        setSize (1100, 620);
        startTimerHz (15);
    }

    PianoRoll& pianoRoll() { return roll; }

    // the middle C octave in view
    void scrollToNotes()
    {
        int top = 72;
        if (auto c = roll.clip()) { int hi = 0; for (auto& n : c->notes) hi = std::max (hi, n.note); if (hi > 0) top = hi + 4; }
        viewport.setViewPosition (0, std::max (0, PianoRoll::kRuler + (127 - top) * PianoRoll::kRow));
    }

    void resized() override
    {
        auto r = getLocalBounds();
        auto bar = r.removeFromTop (32).reduced (6, 4);
        snapLabel.setBounds (bar.removeFromLeft (40));
        snapBox.setBounds (bar.removeFromLeft (110));
        bar.removeFromLeft (8);
        for (auto* b : { &quantizeB, &velocityB, &selectB }) { b->setBounds (bar.removeFromLeft (80)); bar.removeFromLeft (4); }
        bar.removeFromLeft (8);
        laneBox.setBounds (bar.removeFromLeft (180));
        bar.removeFromLeft (8);
        mini.setBounds (bar.removeFromRight (MiniTransport::kWidth));
        bar.removeFromRight (8);
        status.setBounds (bar);
        hint.setBounds (r.removeFromBottom (22).reduced (8, 0));
        lane.setBounds (r.removeFromBottom (ControllerLane::kHeight).withTrimmedRight (viewport.getScrollBarThickness()));
        r.removeFromBottom (2);
        viewport.setBounds (r);
    }

    void paint (juce::Graphics& g) override { g.fillAll (juce::Colour (0xff17191c)); }

    void say (const juce::String& s) { status.setText (s, juce::dontSendNotification); statusUntil = juce::Time::getMillisecondCounter() + 8000; roll.grabKeyboardFocus(); }

    // keys pressed while a tool button has focus still reach the notes (Delete after Select, Ctrl A, Esc)
    bool keyPressed (const juce::KeyPress& k) override { return roll.keyPressed (k); }

private:
    PianoRoll roll;
    juce::Viewport viewport;
    ControllerLane lane;
    juce::Label snapLabel, hint, status;
    juce::ComboBox snapBox, laneBox;
    juce::TextButton quantizeB, velocityB, selectB;
    juce::uint32 statusUntil = 0;
    unsigned seed = 1;

    juce::String scope() { const int n = roll.selectedCount(); return n > 0 ? juce::String (n) + " selected notes" : "all notes"; }

    void showSelection()
    {
        const int n = roll.selectedCount();
        if (juce::Time::getMillisecondCounter() < statusUntil) return;
        status.setText (n > 0 ? juce::String (n) + (n == 1 ? " note selected" : " notes selected") : juce::String(), juce::dontSendNotification);
    }

    void quantizeMenu()
    {
        juce::PopupMenu m;
        m.addSectionHeader ("Quantize " + scope());
        m.addItem ("To the snap grid", roll.snap > 0, false, [this] { roll.quantize(); say ("Quantized to the snap grid"); });
        for (double s : { 0.5, 0.75 })
            m.addItem ("To the snap grid, " + juce::String ((int) (s * 100)) + "% of the way", roll.snap > 0, false, [this, s]
            {
                const double grid = roll.snap, sh = roll.shift();
                roll.edit ([grid, sh, s] (auto& n, auto& sel) { miditools::quantize (n, sel, grid, sh, s); });
                say ("Quantized " + juce::String ((int) (s * 100)) + "% to the snap grid");
            });
        m.addSeparator();
        m.addSectionHeader ("Smart: finds the grid and swing the notes were played on");
        for (double s : { 1.0, 0.8, 0.6, 0.4 })
            m.addItem ("Smart quantize, " + juce::String ((int) (s * 100)) + "%" + (s == 0.8 ? "  (tight but human)" : ""), [this, s] { smart (s, true); });
        m.addItem ("Smart quantize, straighten the swing", [this] { smart (1.0, false); });
        m.addItem ("Smart: only tell me the groove", [this]
        {
            auto c = roll.clip();
            if (c == nullptr) return;
            const auto g = miditools::detect (c->notes, roll.selection(), roll.shift());
            say (describe (g));
        });
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (quantizeB));
    }

    static juce::String describe (const miditools::Groove& g)
    {
        if (g.notes < 2) return "Not enough notes to find a groove";
        juce::String s = "Played on " + g.name();
        if (g.swing > 0) s << " with " << juce::String ((int) std::lround (50 + g.swing * 50)) << "% swing";
        const double bpm = std::max (20.0, HostPlayHead::get().bpm.load());
        s << ", off by " << juce::String (g.spread * 60000.0 / bpm, 1) << " ms on average";
        return s;
    }

    void smart (double strength, bool keepSwing)
    {
        miditools::Groove g;
        const double sh = roll.shift();
        roll.edit ([&] (auto& n, auto& sel) { g = miditools::smartQuantize (n, sel, sh, strength, keepSwing); });
        say (describe (g) + " - moved " + juce::String ((int) (strength * 100)) + "% onto it" + (keepSwing || g.swing == 0 ? "" : ", swing straightened"));
    }

    void velocityMenu()
    {
        juce::PopupMenu m;
        m.addSectionHeader ("Velocity of " + scope());
        juce::PopupMenu set;
        for (int v : { 127, 110, 96, 80, 64, 48, 32 })
            set.addItem (juce::String (v), [this, v] { roll.edit ([v] (auto& n, auto& s) { miditools::setVelocity (n, s, (float) v / 127.0f); }); say ("Velocity set to " + juce::String (v)); });
        m.addSubMenu ("Set to", set);
        juce::PopupMenu scale;
        for (int p : { 50, 75, 90, 110, 125, 150 })
            scale.addItem (juce::String (p) + "%", [this, p] { roll.edit ([p] (auto& n, auto& s) { miditools::scaleVelocity (n, s, (float) p / 100.0f); }); say ("Velocity scaled " + juce::String (p) + "%"); });
        m.addSubMenu ("Scale", scale);
        juce::PopupMenu comp;
        for (int p : { 25, 50, 75, 100 })
            comp.addItem ("Even out " + juce::String (p) + "%" + (p == 100 ? " (all the same)" : ""), [this, p] { roll.edit ([p] (auto& n, auto& s) { miditools::compressVelocity (n, s, (float) p / 100.0f); }); say ("Velocities evened out " + juce::String (p) + "%"); });
        comp.addItem ("Widen 25%", [this] { roll.edit ([] (auto& n, auto& s) { miditools::compressVelocity (n, s, -0.25f); }); say ("Velocities widened 25%"); });
        m.addSubMenu ("Compress / expand", comp);
        juce::PopupMenu ramp;
        ramp.addItem ("Crescendo 40 to 120", [this] { roll.edit ([] (auto& n, auto& s) { miditools::rampVelocity (n, s, 40 / 127.0f, 120 / 127.0f); }); say ("Crescendo across " + scope()); });
        ramp.addItem ("Decrescendo 120 to 40", [this] { roll.edit ([] (auto& n, auto& s) { miditools::rampVelocity (n, s, 120 / 127.0f, 40 / 127.0f); }); say ("Decrescendo across " + scope()); });
        ramp.addItem ("Fade in from 1", [this] { roll.edit ([] (auto& n, auto& s) { miditools::rampVelocity (n, s, 1 / 127.0f, 1.0f); }); say ("Faded in"); });
        m.addSubMenu ("Ramp (or Alt + drag in the lane)", ramp);
        juce::PopupMenu hum;
        for (int v : { 4, 8, 16 })
            hum.addItem ("Velocity +-" + juce::String (v), [this, v] { roll.edit ([this, v] (auto& n, auto& s) { miditools::humanize (n, s, (float) v / 127.0f, 0.0, seed++); }); say ("Humanized velocity"); });
        hum.addItem ("Velocity +-8 and timing +-1/128", [this] { roll.edit ([this] (auto& n, auto& s) { miditools::humanize (n, s, 8 / 127.0f, 1.0 / 32, seed++); }); say ("Humanized velocity and timing"); });
        m.addSubMenu ("Humanize", hum);
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (velocityB));
    }

    void selectMenu()
    {
        auto c = roll.clip();
        if (c == nullptr) return;
        juce::PopupMenu m;
        m.addItem ("All  (Ctrl A)", [this] { roll.selectAll(); });
        m.addItem ("None  (Esc)", [this] { roll.selectNone(); });
        m.addItem ("Invert", [this] { roll.invertSelection(); });
        m.addSeparator();
        m.addSectionHeader ("Find, within " + scope() + ": what is found is selected");
        auto find = [this] (const juce::String& what, std::function<miditools::Selection (const std::vector<MidiNote>&, const miditools::Selection&)> fn)
        {
            auto c = roll.clip();
            if (c == nullptr) return;
            auto found = fn (c->notes, roll.selection());
            const int n = miditools::count (found);
            roll.setSelection (std::move (found));
            roll.grabKeyboardFocus();
            say (n == 0 ? "No " + what + " found" : juce::String (n) + " " + what + " selected: Delete removes them");
        };
        juce::PopupMenu doubles;
        for (auto [label, w] : { std::pair<const char*, double> { "Same start only", 1.0 / 480 }, { "Within 1/128 (flams, double triggers)", 1.0 / 32 }, { "Within 1/64", 1.0 / 16 }, { "Within 1/32", 1.0 / 8 } })
            doubles.addItem (label, [find, w] { find ("doubled notes", [w] (auto& n, auto& s) { return miditools::findDoubles (n, s, w); }); });
        m.addSubMenu ("Doubled notes (keeps the loudest of each)", doubles);
        juce::PopupMenu thin;
        for (auto [label, w] : { std::pair<const char*, double> { "Closer than 1/32", 0.125 }, { "Closer than 1/16", 0.25 }, { "Closer than 1/8", 0.5 }, { "Closer than 1/4", 1.0 } })
            thin.addItem (label, [find, w] { find ("notes to thin", [w] (auto& n, auto& s) { return miditools::findThinning (n, s, w); }); });
        m.addSubMenu ("Thin dense notes (keeps the loudest, evenly spaced)", thin);
        juce::PopupMenu quiet;
        for (int v : { 10, 20, 30, 40, 60 })
            quiet.addItem ("Below " + juce::String (v), [find, v] { find ("quiet notes", [v] (auto& n, auto& s) { return miditools::findQuiet (n, s, (float) v / 127.0f); }); });
        m.addSubMenu ("Quiet notes (ghosts, stray hits)", quiet);
        m.addSeparator();
        const int n = roll.selectedCount();
        m.addItem ("Remove the selected notes  (Delete)", n > 0, false, [this] { roll.removeSelected(); });
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (selectB));
    }

    void timerCallback() override
    {
        if (roll.clip() == nullptr) { stopTimer(); if (onGone) onGone(); return; }
        roll.repaint();   // follows edits made on the reel (trims, moves)
        lane.repaint();
        if (statusUntil != 0 && juce::Time::getMillisecondCounter() >= statusUntil) { statusUntil = 0; showSelection(); }
    }
};
