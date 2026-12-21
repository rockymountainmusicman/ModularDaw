#pragma once

// The piano roll: edits the notes of one MIDI clip.
//
//   click an empty spot     add a note there (drag right to set its length); you hear it
//   drag a note             move it (time and pitch); drag its right end to change its length
//   double-click a note     remove it (or select it and press Delete); right-click for more
//   Alt + wheel on a note   its velocity (the note's colour shows it)
//   Snap                    the grid notes land on; Alt while dragging for none
//   Quantize                moves every note's start to the grid
// The clip's window on the reel is the lit part; notes outside it are kept but do not play. Each edit swaps in a new
// copy of the clip (MidiTrack.h), so the reel and the sound follow at once.
#include <juce_gui_basics/juce_gui_basics.h>
#include "MidiTrack.h"
#include "InsertRack.h"

class PianoRoll final : public juce::Component
{
public:
    static constexpr int kKeys = 46, kRuler = 20, kRow = 11;
    std::function<void (const juce::MidiMessage&)> onAudition;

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

    void quantize()
    {
        auto c = clip();
        if (c == nullptr || snap <= 0) return;
        auto m = c->copy();
        for (auto& n : m->notes) n.beat = std::max (0.0, std::round (n.beat / snap) * snap);
        m->sort();
        commit (*c, m);
    }

    void paint (juce::Graphics& g) override
    {
        auto c = clip();
        g.fillAll (juce::Colour (0xff17191c));
        if (c == nullptr) return;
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
        const double shift = c->start - c->offset;   // reel beat = clip beat + shift
        const double step = snap > 0 ? snap : 0.25;
        const double b0 = std::floor (beatAt ((float) vis.getX()) / step) * step;
        for (double b = b0; xOf (b) < (float) vis.getRight(); b += step)
        {
            const double reel = b + shift;
            const bool bar = std::abs (reel / bpb - std::round (reel / bpb)) < 1e-6;
            const bool beat = std::abs (reel - std::round (reel)) < 1e-6;
            g.setColour (bar ? juce::Colour (0xff4a525a) : beat ? juce::Colour (0xff30363c) : juce::Colour (0xff262a2f));
            g.drawVerticalLine ((int) xOf (b), (float) kRuler, (float) getHeight());
        }

        // notes
        for (size_t i = 0; i < c->notes.size(); ++i)
        {
            auto n = c->notes[i];
            if (drag.active && (int) i == drag.index) continue;
            drawNote (g, n, (int) i == selected, n.beat >= c->offset && n.beat < c->offset + c->length);
        }
        if (drag.active && drag.index >= 0) drawNote (g, dragged(), true, true);

        // ruler with the reel's bar numbers
        g.setColour (juce::Colour (0xff2a2d31));
        g.fillRect (vis.getX(), vis.getY(), vis.getWidth(), kRuler);
        g.setColour (juce::Colour (0xff8e959d));
        g.setFont (juce::FontOptions (11.0f));
        const double firstBar = std::floor ((beatAt ((float) vis.getX()) + shift) / bpb) * bpb;
        for (double reel = firstBar; xOf (reel - shift) < (float) vis.getRight(); reel += bpb)
        {
            const float x = xOf (reel - shift);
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
        if (e.x < visibleArea().getX() + kKeys) { audition (noteAt ((float) e.y), 0.8f); auditioned = noteAt ((float) e.y); return; }
        const int i = findNote (*c, e.position);
        selected = i;
        if (e.mods.isPopupMenu()) { if (i >= 0) noteMenu (i); repaint(); return; }

        drag = {};
        drag.downX = e.position.x; drag.downY = e.position.y;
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
            m->sort();
            if (n.beat + n.length > m->offset + m->length) m->length = n.beat + n.length - m->offset;   // the clip grows to hold it
            commit (*c, m);
            selected = indexOfNote (*m, n);
            drag.index = selected; drag.mode = Mode::resize; drag.original = n;
            audition (n.note, n.velocity);
            auditioned = n.note;
            repaint();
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
        if (drag.index < 0) return;
        if (! drag.active && e.getDistanceFromDragStart() < 2 && drag.mode == Mode::move) return;
        drag.active = true;
        drag.dx = e.position.x - drag.downX; drag.dy = e.position.y - drag.downY;
        drag.free = e.mods.isAltDown();
        const auto n = dragged();
        if (n.note != auditioned && drag.mode == Mode::move) { stopAudition(); audition (n.note, n.velocity); auditioned = n.note; }
        repaint();
    }

    void mouseUp (const juce::MouseEvent&) override
    {
        stopAudition();
        auto c = clip();
        if (c != nullptr && drag.active && drag.index >= 0 && drag.index < (int) c->notes.size())
        {
            const auto n = dragged();
            auto m = c->copy();
            m->notes[(size_t) drag.index] = n;
            m->sort();
            if (n.beat + n.length > m->offset + m->length) m->length = n.beat + n.length - m->offset;
            commit (*c, m);
            selected = indexOfNote (*m, n);
            newLength = n.length;
        }
        drag = {};
        repaint();
    }

    void mouseDoubleClick (const juce::MouseEvent& e) override
    {
        auto c = clip();
        if (c == nullptr) return;
        const int i = findNote (*c, e.position);
        if (i >= 0) removeNote (i);
    }

    void mouseMove (const juce::MouseEvent& e) override
    {
        auto c = clip();
        const int i = c != nullptr ? findNote (*c, e.position) : -1;
        if (i < 0) { setMouseCursor (juce::MouseCursor::NormalCursor); return; }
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
                auto m = c->copy();
                auto& n = m->notes[(size_t) i];
                n.velocity = juce::jlimit (0.02f, 1.0f, n.velocity + (w.deltaY > 0 ? 0.05f : -0.05f));
                lastVelocity = n.velocity;
                commit (*c, m);
                repaint();
                return;
            }
        }
        if (e.mods.isCommandDown())
        {
            ppb = std::clamp (ppb * (w.deltaY > 0 ? 1.2 : 1.0 / 1.2), 8.0, 400.0);
            refreshSize();
            repaint();
            return;
        }
        juce::Component::mouseWheelMove (e, w);
    }

    bool keyPressed (const juce::KeyPress& k) override
    {
        if ((k == juce::KeyPress::deleteKey || k == juce::KeyPress::backspaceKey) && selected >= 0) { removeNote (selected); return true; }
        return false;
    }

private:
    enum class Mode { move, resize };
    struct Drag
    {
        int index = -1; Mode mode = Mode::move; MidiNote original;
        float downX = 0, downY = 0, dx = 0, dy = 0; bool active = false, free = false;
    };

    std::function<MidiTrack*()> track;
    uint64_t clipId;
    int selected = -1;
    Drag drag;
    float lastVelocity = 0.8f;
    int auditioned = -1;

    juce::Rectangle<int> visibleArea() const
    {
        if (auto* vp = findParentComponentOfClass<juce::Viewport>()) return vp->getViewArea();
        return getLocalBounds();
    }

    float xOf (double beat) const { return (float) kKeys + (float) (beat * ppb); }
    double beatAt (float x) const { return std::max (0.0, (double) (x - (float) kKeys) / ppb); }
    int yOf (int note) const { return kRuler + (127 - note) * kRow; }
    int noteAt (float y) const { return juce::jlimit (0, 127, 127 - (int) std::floor ((y - (float) kRuler) / (float) kRow)); }
    static double beatsPerBar() { auto& ph = HostPlayHead::get(); return std::max (1, ph.numerator.load()) * 4.0 / std::max (1, ph.denominator.load()); }
    double snapDown (double b, bool free) const { return free || snap <= 0 ? b : std::floor (b / snap) * snap; }
    double snapNear (double b, bool free) const { return free || snap <= 0 ? b : std::round (b / snap) * snap; }

    MidiNote dragged() const
    {
        auto n = drag.original;
        const double db = (double) drag.dx / ppb;
        if (drag.mode == Mode::move)
        {
            n.beat = std::max (0.0, snapNear (drag.original.beat + db, drag.free));
            n.note = juce::jlimit (0, 127, drag.original.note - (int) std::round (drag.dy / (float) kRow));
        }
        else
        {
            const double minLen = snap > 0 && ! drag.free ? snap : 1.0 / 64;
            const double end = snapNear (drag.original.beat + drag.original.length + db, drag.free);
            n.length = std::max (minLen, end - n.beat);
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

    void removeNote (int i)
    {
        auto c = clip();
        if (c == nullptr || i < 0 || i >= (int) c->notes.size()) return;
        auto m = c->copy();
        m->notes.erase (m->notes.begin() + i);
        commit (*c, m);
        selected = -1;
        repaint();
    }

    void noteMenu (int i)
    {
        juce::PopupMenu m;
        m.addItem ("Remove  (double-click, Delete)", [this, i] { removeNote (i); });
        juce::PopupMenu vel;
        for (int v : { 127, 110, 96, 80, 64, 48, 32 })
            vel.addItem (juce::String (v), [this, i, v]
            {
                auto c = clip();
                if (c == nullptr || i >= (int) c->notes.size()) return;
                auto x = c->copy();
                x->notes[(size_t) i].velocity = (float) v / 127.0f;
                lastVelocity = x->notes[(size_t) i].velocity;
                commit (*c, x);
                repaint();
            });
        m.addSubMenu ("Velocity", vel);
        m.showMenuAsync (juce::PopupMenu::Options());
    }

    void audition (int note, float velocity) { if (onAudition) onAudition (juce::MidiMessage::noteOn (1, note, juce::jlimit (0.05f, 1.0f, velocity))); }
    void stopAudition()
    {
        if (auditioned >= 0 && onAudition) onAudition (juce::MidiMessage::noteOff (1, auditioned));
        auditioned = -1;
    }
};

// the piano roll with its tools, in its own window
class MidiEditor final : public juce::Component, private juce::Timer
{
public:
    std::function<void()> onGone;   // the clip was removed from the reel

    MidiEditor (std::function<MidiTrack*()> resolve, uint64_t id) : roll (std::move (resolve), id)
    {
        viewport.setViewedComponent (&roll, false);
        viewport.setScrollBarsShown (true, true);
        addAndMakeVisible (viewport);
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
        quantizeB.setButtonText ("Quantize");
        quantizeB.setTooltip ("Move every note's start to the snap grid");
        quantizeB.onClick = [this] { roll.quantize(); roll.repaint(); };
        addAndMakeVisible (quantizeB);
        hint.setText ("Click to add a note, drag to move, drag its end for length, double-click to remove.  Alt + wheel: velocity.  "
                      "Ctrl + wheel: zoom.  Alt while dragging: no snap.", juce::dontSendNotification);
        hint.setColour (juce::Label::textColourId, juce::Colour (0xff8e959d));
        hint.setFont (juce::FontOptions (12.0f));
        addAndMakeVisible (hint);
        setSize (1000, 560);
        startTimerHz (10);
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
        snapBox.setBounds (bar.removeFromLeft (120));
        bar.removeFromLeft (8);
        quantizeB.setBounds (bar.removeFromLeft (90));
        hint.setBounds (r.removeFromBottom (22).reduced (8, 0));
        viewport.setBounds (r);
    }

    void paint (juce::Graphics& g) override { g.fillAll (juce::Colour (0xff17191c)); }

private:
    PianoRoll roll;
    juce::Viewport viewport;
    juce::Label snapLabel, hint;
    juce::ComboBox snapBox;
    juce::TextButton quantizeB;

    void timerCallback() override
    {
        if (roll.clip() == nullptr) { stopTimer(); if (onGone) onGone(); return; }
        roll.repaint();   // follows edits made on the reel (trims, moves)
    }
};
