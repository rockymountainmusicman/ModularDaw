#pragma once

// The reel: a timeline of every tape track, in its own window so it can sit on a second screen.
//
//   ruler          click or drag to move the tape
//   take           drag to move it (up or down to another track), drag an edge to trim, drag the small square at a
//                  top corner to set that fade, double-click to bring it to the top of its stack
//   right-click    split at the playhead, bring to top, mute, remove, show the file
//   keys           S split the selected take at the playhead, Delete remove it, M mute it, Space play / stop
//   Ctrl + wheel   zoom in time; wheel scrolls tracks, Shift + wheel scrolls time
//   drop WAVs      onto a track to add them as takes there (several files fill the tracks below)
// Edits never change the WAV files: each one swaps in a new list of takes (TapeDeck.h).
//
// Below the tape tracks, each instrument track has a MIDI lane (MidiTrack.h). Its clips move, trim, split, mute and
// delete like takes, snapping to the beat (hold Alt for no snap); double-click one to edit its notes. Right-click an
// empty spot for a new clip or to import a MIDI file; drop .mid files onto a lane.
#include <juce_audio_utils/juce_audio_utils.h>
#include "TapeDeck.h"
#include "InsertRack.h"   // HostPlayHead: the tempo and time signature
#include <limits>

#if defined (__GNUC__) && ! defined (__clang__)
 #pragma GCC diagnostic ignored "-Wdangling-pointer"   // false positive from GCC 13 on the inlined take edits
#endif

class ReelContent final : public juce::Component, public juce::FileDragAndDropTarget
{
public:
    static constexpr int kLoopBar = 14, kRuler = 40, kLane = 56, kNames = 92, kEdge = 6, kHandle = 9;
    std::function<void()> onTogglePlay;
    std::function<void (MidiTrack&, uint64_t clipId)> onEditClip;   // open the piano roll
    std::function<void()> onBounceArea, onLoopChanged;               // the loop bar's menu, and any change to the area

    explicit ReelContent (TapeDeck& d) : deck (d), cache (64)
    {
        formats.registerBasicFormats();
        setWantsKeyboardFocus (true);
    }

    double pps = 40.0;   // pixels per second

    double sr() const { return deck.transport.sampleRate.load(); }
    float xOf (int64_t s) const { return (float) kNames + (float) ((double) s / sr() * pps); }
    int64_t sampleAt (float x) const { return std::max<int64_t> (0, (int64_t) ((double) (x - (float) kNames) / pps * sr())); }

    // width to cover everything recorded plus room to the right
    void updateSize (int minW, int minH)
    {
        const double secs = std::max ({ 120.0, (double) deck.lastSample() / sr() + 30.0, deck.seconds() + 30.0 });
        const int w = std::max (minW, kNames + (int) (secs * pps));
        const int h = std::max (minH, kRuler + kLane * lanes() + 8);
        if (w != getWidth() || h != getHeight()) setSize (w, h);
    }

    void paint (juce::Graphics& g) override
    {
        const auto vis = visibleArea();
        g.fillAll (juce::Colour (0xff17191c));
        auto& tracks = deck.trackList();

        // lanes
        for (int i = 0; i < (int) tracks.size(); ++i)
        {
            auto lane = laneRect (i);
            g.setColour (i % 2 ? juce::Colour (0xff1c1f23) : juce::Colour (0xff202328));
            g.fillRect (lane);
            if (tracks[(size_t) i].track->armed.load()) { g.setColour (juce::Colour (0x22d0453a)); g.fillRect (lane); }
        }

        // MIDI lanes, with a line at each bar
        auto& midis = deck.midiList();
        const double bps = deck.beatsPerSample();
        for (int i = 0; i < (int) midis.size(); ++i)
        {
            auto lane = laneRect (tapeLanes() + i);
            g.setColour (i % 2 ? juce::Colour (0xff1c231e) : juce::Colour (0xff202822));
            g.fillRect (lane);
            if (midis[(size_t) i].track->armed.load()) { g.setColour (juce::Colour (0x22d0453a)); g.fillRect (lane); }
        }
        if (! midis.empty() && bps > 0)
        {
            const double bpb = beatsPerBar();
            const double first = std::floor (beatAt ((float) vis.getX()) / bpb) * bpb;
            const float pxPerBar = (float) (bpb / bps / sr() * pps);
            if (pxPerBar >= 6.0f)
                for (double b = first; xOfBeat (b) < (float) vis.getRight(); b += bpb)
                {
                    const float x = xOfBeat (b);
                    if (x < (float) kNames) continue;
                    g.setColour (juce::Colour (0xff2d3a31));
                    g.drawVerticalLine ((int) x, (float) laneRect (tapeLanes()).getY(), (float) laneRect (lanes() - 1).getBottom());
                }
            for (int i = 0; i < (int) midis.size(); ++i)
                for (auto& c : midis[(size_t) i].track->list().clips)
                {
                    if (clipDrag.active && clipDrag.clip == c.get()) continue;
                    drawClip (g, *c, tapeLanes() + i, c.get() == selectedClip, false, c->start, c->end(), c->offset);
                }
            if (clipDrag.active && clipDrag.clip != nullptr)
            {
                const auto p = clipPreview();
                drawClip (g, *clipDrag.clip, tapeLanes() + p.lane, true, true, p.start, p.end, p.offset);
            }
        }

        // takes, oldest first so the one that plays is drawn on top
        for (int i = 0; i < (int) tracks.size(); ++i)
        {
            auto& list = tracks[(size_t) i].track->takes->takes;
            for (size_t k = 0; k < list.size(); ++k)
            {
                auto& t = *list[k];
                if (drag.active && drag.take == &t) continue;
                drawTake (g, t, i, k + 1 == list.size(), &t == selected, false, t.start, t.end(), t.fadeIn, t.fadeOut, t.offset);
            }
        }
        if (drag.active && drag.take != nullptr)
        {
            const auto p = preview();
            const int64_t off = drag.mode == Zone::trimLeft ? drag.take->offset + (p.start - drag.take->start) : drag.take->offset;
            const int lane = std::clamp (p.lane, 0, std::max (0, (int) tracks.size() - 1));
            drawTake (g, *drag.take, lane, true, true, true, p.start, p.end, p.fadeIn, p.fadeOut, off);
        }

        // the loop / render area, lit across the lanes while the loop is on
        auto& tp = deck.transport;
        const bool area = tp.hasArea(), loopOn = tp.loopOn.load();
        const float ax0 = xOf (tp.loopStart.load()), ax1 = xOf (tp.loopEnd.load());
        if (area && loopOn) { g.setColour (juce::Colour (0x14e8c547)); g.fillRect (ax0, (float) vis.getY(), ax1 - ax0, (float) vis.getHeight()); }

        // ruler (it stays at the top while the tracks scroll), with the loop bar above the times
        const int top = vis.getY();
        auto ruler = juce::Rectangle<int> (vis.getX(), top, vis.getWidth(), kRuler);
        g.setColour (juce::Colour (0xff2a2d31)); g.fillRect (ruler);
        g.setColour (juce::Colour (0xff202326)); g.fillRect (vis.getX(), top, vis.getWidth(), kLoopBar);
        if (area)
        {
            auto band = juce::Rectangle<float> (ax0, (float) top + 1, std::max (2.0f, ax1 - ax0), (float) kLoopBar - 2);
            g.setColour (loopOn ? juce::Colour (0xffd8b23f) : juce::Colour (0xff6c6550));
            g.fillRoundedRectangle (band, 2);
            g.setColour (juce::Colour (0xff17191c));
            g.setFont (juce::FontOptions (10.0f, juce::Font::bold));
            g.drawText (loopOn ? "LOOP" : "AREA", band.reduced (4, 0).toNearestInt(), juce::Justification::centredLeft, false);
        }
        g.setColour (juce::Colour (0xff8e959d)); g.setFont (juce::FontOptions (11.0f));
        const double step = pps >= 80 ? 1 : pps >= 30 ? 5 : pps >= 10 ? 10 : 30;
        const double s0 = std::floor ((double) sampleAt ((float) vis.getX()) / sr() / step) * step;
        for (double s = s0; xOf ((int64_t) (s * sr())) < (float) vis.getRight(); s += step)
        {
            const float x = xOf ((int64_t) (s * sr()));
            if (x < (float) kNames) continue;
            g.drawVerticalLine ((int) x, (float) (top + kRuler - 8), (float) (top + kRuler));
            const int m = (int) (s / 60), sec = (int) s % 60;
            g.drawText (juce::String (m) + ":" + juce::String (sec).paddedLeft ('0', 2), (int) x + 3, top + kLoopBar + 2, 60, 14, juce::Justification::left);
        }

        // playhead
        const float ph = xOf (deck.transport.position.load());
        g.setColour (deck.isRecording() ? juce::Colour (0xffff5b4f) : juce::Colour (0xffe8ebef));
        g.drawLine (ph, 0, ph, (float) getHeight(), 1.5f);

        // track names stay at the left edge while the time scrolls
        auto names = juce::Rectangle<int> (vis.getX(), 0, kNames, getHeight());
        g.setColour (juce::Colour (0xff2a2d31)); g.fillRect (names);
        g.setColour (juce::Colour (0xff111214)); g.drawVerticalLine (names.getRight(), 0, (float) getHeight());
        g.setFont (juce::FontOptions (12.0f, juce::Font::bold));
        for (int i = 0; i < (int) tracks.size(); ++i)
        {
            auto r = juce::Rectangle<int> (vis.getX() + 6, laneRect (i).getY(), kNames - 10, kLane);
            g.setColour (tracks[(size_t) i].track->armed.load() ? juce::Colour (0xffff6b5e) : juce::Colour (0xffc9ced4));
            g.drawFittedText (juce::String (tracks[(size_t) i].name), r, juce::Justification::centredLeft, 2);
        }
        for (int i = 0; i < (int) midis.size(); ++i)
        {
            auto r = juce::Rectangle<int> (vis.getX() + 6, laneRect (tapeLanes() + i).getY(), kNames - 10, kLane);
            g.setColour (midis[(size_t) i].track->armed.load() ? juce::Colour (0xffff6b5e) : juce::Colour (0xff8fd6a0));
            g.drawFittedText (juce::String (midis[(size_t) i].name) + "\nMIDI", r, juce::Justification::centredLeft, 2);
        }
        g.setColour (juce::Colour (0xff2a2d31)); g.fillRect (vis.getX(), top, kNames, kRuler);
        g.setColour (juce::Colour (0xff8e959d)); g.setFont (juce::FontOptions (10.0f));
        g.drawText ("loop / render", vis.getX() + 4, top, kNames - 6, kLoopBar, juce::Justification::centredLeft);
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        grabKeyboardFocus();
        const int top = visibleArea().getY();
        if (e.y < top + kLoopBar && e.x >= visibleArea().getX() + kNames) { loopMouseDown (e); return; }
        if (e.y < top + kRuler) { scrubbing = true; deck.locate (sampleAt ((float) e.x)); repaint(); return; }

        if (laneAt (e.position.y) >= tapeLanes() && e.position.x >= (float) (visibleArea().getX() + kNames))
        {
            midiMouseDown (e);
            return;
        }
        selectedClip = nullptr; selectedMidi = nullptr;
        const auto hit = findTake (e.position);
        selected = hit.take;
        selectedTrack = hit.track;
        repaint();
        if (hit.take == nullptr) { if (! e.mods.isPopupMenu()) deck.locate (sampleAt ((float) e.x)); return; }
        if (e.mods.isPopupMenu()) { showMenu (hit); return; }
        if (deck.isRecording()) return;

        drag = {};
        drag.take = hit.take; drag.track = hit.track; drag.lane = hit.lane; drag.mode = hit.zone;
        drag.downX = e.position.x; drag.downY = e.position.y;
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (scrubbing) { deck.locate (sampleAt ((float) e.x)); repaint(); return; }
        if (loopDrag.active) { loopMouseDrag (e); return; }
        if (clipDrag.clip != nullptr)
        {
            if (! clipDrag.active && e.getDistanceFromDragStart() < 3) return;
            clipDrag.active = true;
            clipDrag.dx = e.position.x - clipDrag.downX;
            clipDrag.free = e.mods.isAltDown();
            clipDrag.dLane = clipDrag.mode == Zone::body ? laneAt (e.position.y) - tapeLanes() - clipDrag.lane : 0;
            repaint();
            return;
        }
        if (drag.take == nullptr) return;
        if (! drag.active && e.getDistanceFromDragStart() < 3) return;
        drag.active = true;
        drag.dx = e.position.x - drag.downX;
        drag.dLane = drag.mode == Zone::body ? (int) std::floor ((e.position.y - (float) kRuler) / (float) kLane) - drag.lane : 0;
        repaint();
    }

    void mouseUp (const juce::MouseEvent&) override
    {
        scrubbing = false;
        if (loopDrag.active) { loopDrag = {}; if (onLoopChanged) onLoopChanged(); repaint(); return; }
        if (clipDrag.clip != nullptr)
        {
            if (clipDrag.active)
            {
                const auto p = clipPreview();
                auto& midis = deck.midiList();
                auto* from = clipDrag.track;
                if (clipDrag.mode == Zone::body) from->move (clipDrag.clip, p.start, *midis[(size_t) p.lane].track);
                else from->trim (clipDrag.clip, p.start, p.end);
                selectedClip = nullptr;
            }
            clipDrag = {};
            repaint();
            return;
        }
        if (! drag.active || drag.take == nullptr) { drag = {}; return; }
        const auto p = preview();
        auto& tracks = deck.trackList();
        Take* t = drag.take;
        TapeTrack* tr = drag.track;
        switch (drag.mode)
        {
            case Zone::body:
            {
                int lane = p.lane;
                if (lane > (int) tracks.size() - 1) lane = (int) tracks.size() - 1;
                if (lane < 0) lane = 0;
                TapeTrack* dest = tracks[(size_t) lane].track;
                const int64_t newStart = p.start;
                deck.move (*tr, t, newStart, *dest);
                selected = nullptr;
                break;
            }
            case Zone::trimLeft: case Zone::trimRight: deck.trim (*tr, t, p.start, p.end); selected = nullptr; break;
            case Zone::fadeIn: case Zone::fadeOut:     deck.setFades (*tr, t, p.fadeIn, p.fadeOut); selected = nullptr; break;
            case Zone::none: break;
        }
        drag = {};
        repaint();
    }

    void mouseDoubleClick (const juce::MouseEvent& e) override
    {
        if (e.y < visibleArea().getY() + kLoopBar)
        {
            auto& t = deck.transport;
            if (t.hasArea()) { t.loopOn = ! t.loopOn.load(); if (onLoopChanged) onLoopChanged(); repaint(); }
            return;
        }
        if (const auto ch = findClip (e.position); ch.clip != nullptr)
        {
            clipDrag = {};
            if (onEditClip) onEditClip (*ch.track, ch.clip->id);
            return;
        }
        const auto hit = findTake (e.position);
        if (hit.take != nullptr) { deck.bringToTop (*hit.track, hit.take); repaint(); }
    }

    void mouseMove (const juce::MouseEvent& e) override
    {
        if (const auto ch = findClip (e.position); ch.clip != nullptr)
        {
            setMouseCursor (ch.zone == Zone::body ? juce::MouseCursor::DraggingHandCursor : juce::MouseCursor::LeftRightResizeCursor);
            return;
        }
        const auto hit = findTake (e.position);
        setMouseCursor (hit.zone == Zone::trimLeft || hit.zone == Zone::trimRight ? juce::MouseCursor::LeftRightResizeCursor
                        : hit.zone == Zone::fadeIn || hit.zone == Zone::fadeOut ? juce::MouseCursor::UpDownLeftRightResizeCursor
                        : hit.zone == Zone::body ? juce::MouseCursor::DraggingHandCursor : juce::MouseCursor::NormalCursor);
    }

    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override
    {
        if (e.mods.isCommandDown())
        {
            auto* vp = findParentComponentOfClass<juce::Viewport>();
            const int64_t at = sampleAt ((float) e.x);
            const float screenX = (float) e.x - (float) (vp != nullptr ? vp->getViewPositionX() : 0);
            pps = std::clamp (pps * (w.deltaY > 0 ? 1.25 : 0.8), 2.0, 2000.0);
            updateSize (getWidth(), getHeight());
            if (vp != nullptr) vp->setViewPosition ((int) (xOf (at) - screenX), vp->getViewPositionY());
            repaint();
            return;
        }
        juce::Component::mouseWheelMove (e, w);   // the viewport scrolls
    }

    bool keyPressed (const juce::KeyPress& k) override
    {
        if (k == juce::KeyPress::spaceKey) { if (onTogglePlay) onTogglePlay(); return true; }
        const bool dup = k.getModifiers().isCommandDown() && (k.getKeyCode() == 'D' || k.getKeyCode() == 'd');
        if (selectedClip != nullptr && selectedMidi != nullptr && ! deck.isRecording())
        {
            if (dup) { selectedClip = duplicateClip (*selectedMidi, *selectedClip); repaint(); return true; }
            const auto ch = k.getTextCharacter();
            if (ch == 's' || ch == 'S') { selectedMidi->split (selectedClip, (double) deck.transport.position.load() * deck.beatsPerSample()); selectedClip = nullptr; repaint(); return true; }
            if (ch == 'm' || ch == 'M') { selectedClip->muted = ! selectedClip->muted.load(); repaint(); return true; }
            if (k == juce::KeyPress::deleteKey || k == juce::KeyPress::backspaceKey) { selectedMidi->remove (selectedClip); selectedClip = nullptr; repaint(); return true; }
            if (k == juce::KeyPress::returnKey) { if (onEditClip) onEditClip (*selectedMidi, selectedClip->id); return true; }
            return false;
        }
        if (selected == nullptr || selectedTrack == nullptr || deck.isRecording()) return false;
        if (dup) { selected = deck.duplicate (*selectedTrack, selected); repaint(); return true; }
        if (k.getTextCharacter() == 's' || k.getTextCharacter() == 'S') { deck.split (*selectedTrack, selected, deck.transport.position.load()); selected = nullptr; repaint(); return true; }
        if (k.getTextCharacter() == 'm' || k.getTextCharacter() == 'M') { deck.toggleMute (*selected); repaint(); return true; }
        if (k == juce::KeyPress::deleteKey || k == juce::KeyPress::backspaceKey) { deck.removeTake (*selectedTrack, selected); selected = nullptr; repaint(); return true; }
        return false;
    }

    // drop WAV files (earlier takes, or any recording) onto a track: each lands at the drop point, on top of that track
    bool isInterestedInFileDrag (const juce::StringArray& files) override
    {
        for (auto& f : files) if (f.endsWithIgnoreCase (".wav") || isMidiFile (f)) return true;
        return false;
    }
    static bool isMidiFile (const juce::String& f) { return f.endsWithIgnoreCase (".mid") || f.endsWithIgnoreCase (".midi"); }

    void filesDropped (const juce::StringArray& files, int x, int y) override
    {
        if (deck.isRecording()) return;
        if (y >= kRuler && laneAt ((float) y) >= tapeLanes())
        {
            int m = laneAt ((float) y) - tapeLanes();
            double at = snapBeat (beatAt ((float) std::max (x, kNames)), false);
            for (auto& path : files)
            {
                if (! isMidiFile (path) || m >= (int) deck.midiList().size()) continue;
                if (auto c = midifile::read (juce::File (path))) { c->start = at; deck.midiList()[(size_t) m].track->add (c); ++m; }
            }
            repaint();
            return;
        }
        auto& tracks = deck.trackList();
        int lane = (y - kRuler) / kLane;
        if (tracks.empty() || y < kRuler) return;
        int64_t at = sampleAt ((float) std::max (x, kNames));
        for (auto& path : files)
        {
            if (! path.endsWithIgnoreCase (".wav") || lane >= (int) tracks.size()) continue;
            auto t = deck.restoreTake (juce::File (path), at, 0, std::numeric_limits<int64_t>::max() / 4, 0, 0, false);
            if (t == nullptr) continue;
            auto& tr = *tracks[(size_t) lane].track;
            auto list = std::make_shared<TakeList> (*tr.takes);
            list->takes.push_back (t);
            tr.publish (list);
            ++lane;                                    // several files go onto consecutive tracks
        }
        repaint();
    }

    // the selection must not outlive its take
    void validateSelection()
    {
        if (selectedClip != nullptr)
        {
            bool found = false;
            for (auto& m : deck.midiList()) if (m.track == selectedMidi && m.track->indexOf (selectedClip) >= 0) found = true;
            if (! found) { selectedClip = nullptr; selectedMidi = nullptr; }
        }
        if (selected == nullptr) return;
        for (auto& r : deck.trackList()) if (r.track == selectedTrack && TapeDeck::indexOf (*r.track, selected) >= 0) return;
        selected = nullptr; selectedTrack = nullptr;
    }

private:
    enum class Zone { none, body, trimLeft, trimRight, fadeIn, fadeOut };
    struct Hit { Take* take = nullptr; TapeTrack* track = nullptr; int lane = -1; Zone zone = Zone::none; };
    struct Drag
    {
        Take* take = nullptr; TapeTrack* track = nullptr; int lane = -1; Zone mode = Zone::none;
        float downX = 0, downY = 0, dx = 0; int dLane = 0; bool active = false;
    };
    struct Preview { int lane; int64_t start, end, fadeIn, fadeOut; };

    TapeDeck& deck;
    juce::AudioFormatManager formats;
    juce::AudioThumbnailCache cache;
    std::map<juce::String, std::unique_ptr<juce::AudioThumbnail>> thumbs;
    Take* selected = nullptr;
    TapeTrack* selectedTrack = nullptr;
    Drag drag;

    // ---- the loop / render bar ----
    struct LoopDrag { bool active = false; enum Mode { create, move, left, right } mode = create; int64_t down = 0, start = 0, end = 0; };
    LoopDrag loopDrag;

    int64_t beatSamples() const { return (int64_t) std::llround (60.0 / std::clamp (HostPlayHead::get().bpm.load(), 20.0, 400.0) * sr()); }
    int64_t snapSample (int64_t s, bool free) const
    {
        if (free) return std::max<int64_t> (0, s);
        const int64_t b = std::max<int64_t> (1, beatSamples());
        return std::max<int64_t> (0, (int64_t) std::llround ((double) s / (double) b) * b);
    }

    void loopMouseDown (const juce::MouseEvent& e)
    {
        auto& t = deck.transport;
        const float x0 = xOf (t.loopStart.load()), x1 = xOf (t.loopEnd.load());
        const bool area = t.hasArea();
        if (e.mods.isPopupMenu()) { loopMenu(); return; }
        loopDrag = {};
        loopDrag.active = true;
        loopDrag.down = sampleAt ((float) e.x);
        loopDrag.start = t.loopStart.load(); loopDrag.end = t.loopEnd.load();
        if (area && std::abs ((float) e.x - x0) < (float) kEdge) loopDrag.mode = LoopDrag::left;
        else if (area && std::abs ((float) e.x - x1) < (float) kEdge) loopDrag.mode = LoopDrag::right;
        else if (area && (float) e.x > x0 && (float) e.x < x1) loopDrag.mode = LoopDrag::move;
        else loopDrag.mode = LoopDrag::create;
    }

    void loopMouseDrag (const juce::MouseEvent& e)
    {
        auto& t = deck.transport;
        const bool free = e.mods.isAltDown();
        const int64_t at = sampleAt ((float) e.x);
        const int64_t minLen = std::max<int64_t> (64, free ? 64 : beatSamples());
        int64_t a = loopDrag.start, b = loopDrag.end;
        switch (loopDrag.mode)
        {
            case LoopDrag::create:
            {
                const int64_t p = snapSample (loopDrag.down, free), q = snapSample (at, free);
                a = std::min (p, q); b = std::max (p, q);
                if (b - a < minLen) return;
                break;
            }
            case LoopDrag::move:
            {
                const int64_t len = loopDrag.end - loopDrag.start;
                a = snapSample (std::max<int64_t> (0, loopDrag.start + (at - loopDrag.down)), free); b = a + len;
                break;
            }
            case LoopDrag::left:  a = std::min (snapSample (at, free), loopDrag.end - minLen); break;
            case LoopDrag::right: b = std::max (snapSample (at, free), loopDrag.start + minLen); break;
        }
        t.loopEnd = std::max<int64_t> (a, b);   // end first: the audio thread never sees an area that runs backwards
        t.loopStart = std::max<int64_t> (0, a);
        repaint();
    }

    void loopMenu()
    {
        auto& t = deck.transport;
        juce::PopupMenu m;
        m.addItem ("Loop on", t.hasArea(), t.loopOn.load(), [this] { deck.transport.loopOn = ! deck.transport.loopOn.load(); if (onLoopChanged) onLoopChanged(); repaint(); });
        m.addItem ("Bounce this area to a WAV...", t.hasArea() && ! deck.isRolling(), false, [this] { if (onBounceArea) onBounceArea(); });
        m.addSeparator();
        m.addItem ("Clear the area", t.hasArea(), false, [this]
        {
            deck.transport.loopOn = false; deck.transport.loopStart = 0; deck.transport.loopEnd = 0;
            if (onLoopChanged) onLoopChanged();
            repaint();
        });
        m.showMenuAsync (juce::PopupMenu::Options());
    }

    // ---- MIDI lanes ----
    struct ClipHit { MidiClip* clip = nullptr; MidiTrack* track = nullptr; int lane = -1; Zone zone = Zone::none; };
    struct ClipDrag
    {
        MidiClip* clip = nullptr; MidiTrack* track = nullptr; int lane = -1; Zone mode = Zone::none;
        float downX = 0, dx = 0; int dLane = 0; bool active = false, free = false;
    };
    struct ClipPreview { int lane; double start, end, offset; };
    MidiClip* selectedClip = nullptr;
    MidiTrack* selectedMidi = nullptr;
    ClipDrag clipDrag;
    std::unique_ptr<juce::FileChooser> chooser;

    int tapeLanes() const { return (int) deck.trackList().size(); }
    int lanes() const { return tapeLanes() + (int) deck.midiList().size(); }
    int laneAt (float y) const { return (int) std::floor ((y - (float) kRuler) / (float) kLane); }
    double bps() const { return std::clamp (HostPlayHead::get().bpm.load(), 20.0, 400.0) / 60.0 / std::max (1.0, sr()); }
    float xOfBeat (double b) const { return xOf ((int64_t) std::llround (b / bps())); }
    double beatAt (float x) const { return std::max (0.0, (double) (x - (float) kNames) / pps * sr() * bps()); }
    static double beatsPerBar() { auto& ph = HostPlayHead::get(); return std::max (1, ph.numerator.load()) * 4.0 / std::max (1, ph.denominator.load()); }
    static double snapBeat (double b, bool free) { return free ? b : std::round (b); }

    ClipHit findClip (juce::Point<float> p)
    {
        ClipHit h;
        if (p.y < (float) (visibleArea().getY() + kRuler) || p.x < (float) (visibleArea().getX() + kNames)) return h;
        const int m = laneAt (p.y) - tapeLanes();
        auto& midis = deck.midiList();
        if (m < 0 || m >= (int) midis.size()) return h;
        auto& clips = midis[(size_t) m].track->list().clips;
        for (int k = (int) clips.size() - 1; k >= 0; --k)
        {
            auto& c = *clips[(size_t) k];
            const float x0 = xOfBeat (c.start), x1 = xOfBeat (c.end());
            if (p.x < x0 || p.x > x1) continue;
            h.clip = &c; h.track = midis[(size_t) m].track; h.lane = m;
            h.zone = p.x - x0 < (float) kEdge ? Zone::trimLeft : x1 - p.x < (float) kEdge ? Zone::trimRight : Zone::body;
            return h;
        }
        return h;
    }

    ClipPreview clipPreview() const
    {
        auto& c = *clipDrag.clip;
        const double db = (double) clipDrag.dx / pps * sr() * bps();
        const int last = std::max (0, (int) deck.midiList().size() - 1);
        ClipPreview p { clipDrag.lane, c.start, c.end(), c.offset };
        const double zero = c.start - c.offset;
        switch (clipDrag.mode)
        {
            case Zone::body:
                p.start = std::max (0.0, snapBeat (c.start + db, clipDrag.free)); p.end = p.start + c.length;
                p.lane = std::clamp (clipDrag.lane + clipDrag.dLane, 0, last);
                break;
            case Zone::trimLeft:
                p.start = std::clamp (snapBeat (c.start + db, clipDrag.free), std::max (0.0, zero), c.end() - 1.0 / 16);
                p.offset = p.start - zero;
                break;
            case Zone::trimRight: p.end = std::max (p.start + 1.0 / 16, snapBeat (c.end() + db, clipDrag.free)); break;
            case Zone::none: case Zone::fadeIn: case Zone::fadeOut: break;
        }
        return p;
    }

    void midiMouseDown (const juce::MouseEvent& e)
    {
        selected = nullptr; selectedTrack = nullptr;
        const auto hit = findClip (e.position);
        selectedClip = hit.clip; selectedMidi = hit.track;
        repaint();
        const int m = laneAt (e.position.y) - tapeLanes();
        if (m < 0 || m >= (int) deck.midiList().size()) return;
        auto* track = deck.midiList()[(size_t) m].track;
        if (e.mods.isPopupMenu()) { clipMenu (hit, *track, beatAt (e.position.x)); return; }
        if (hit.clip == nullptr) { deck.locate ((int64_t) (beatAt (e.position.x) / bps())); return; }
        if (deck.isRecording()) return;
        clipDrag = {};
        clipDrag.clip = hit.clip; clipDrag.track = hit.track; clipDrag.lane = hit.lane; clipDrag.mode = hit.zone;
        clipDrag.downX = e.position.x;
    }

    void clipMenu (const ClipHit& h, MidiTrack& track, double beat)
    {
        juce::PopupMenu m;
        const bool rec = deck.isRecording();
        if (h.clip != nullptr)
        {
            auto* c = h.clip; auto* tr = h.track;
            m.addSectionHeader (c->name);
            m.addItem ("Edit notes  (double-click)", [this, tr, id = c->id] { if (onEditClip) onEditClip (*tr, id); });
            m.addItem ("Split at playhead  (S)", ! rec, false, [this, c, tr] { tr->split (c, (double) deck.transport.position.load() * deck.beatsPerSample()); selectedClip = nullptr; repaint(); });
            m.addItem ("Duplicate after it  (Ctrl D)", ! rec, false, [this, c, tr] { selectedClip = duplicateClip (*tr, *c); selectedMidi = tr; repaint(); });
            m.addItem (c->muted.load() ? "Unmute  (M)" : "Mute  (M)", [this, c] { c->muted = ! c->muted.load(); repaint(); });
            m.addItem ("Remove  (Delete)", ! rec, false, [this, c, tr] { tr->remove (c); selectedClip = nullptr; repaint(); });
            m.addSeparator();
            m.addItem ("Save as MIDI file...", [this, keep = tr->find (c->id)]
            {
                chooser = std::make_unique<juce::FileChooser> ("Save the clip as a MIDI file",
                    juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile (juce::File::createLegalFileName (keep->name) + ".mid"), "*.mid");
                chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting,
                                      [keep] (const juce::FileChooser& fc)
                {
                    auto f = fc.getResult();
                    if (f == juce::File()) return;
                    if (! f.hasFileExtension ("mid;midi")) f = f.withFileExtension ("mid");
                    midifile::write (*keep, f, HostPlayHead::get().bpm.load());
                });
            });
        }
        else
        {
            const double at = std::floor (beat);
            const double bar = beatsPerBar();
            m.addItem ("New empty clip here (1 bar)", ! rec, false, [this, &track, at, bar] { addEmpty (track, at, bar); });
            m.addItem ("New empty clip here (4 bars)", ! rec, false, [this, &track, at, bar] { addEmpty (track, at, 4 * bar); });
            m.addItem ("Import a MIDI file here...", ! rec, false, [this, &track, at]
            {
                chooser = std::make_unique<juce::FileChooser> ("Import a MIDI file", juce::File::getSpecialLocation (juce::File::userDocumentsDirectory), "*.mid;*.midi");
                chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                                      [this, &track, at] (const juce::FileChooser& fc)
                {
                    if (auto c = midifile::read (fc.getResult())) { c->start = at; track.add (c); repaint(); }
                    else if (fc.getResult() != juce::File())
                        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "MIDI", "No notes were found in " + fc.getResult().getFileName() + ".");
                });
            });
        }
        m.showMenuAsync (juce::PopupMenu::Options());
    }

    MidiClip* duplicateClip (MidiTrack& tr, const MidiClip& c)
    {
        auto d = c.copy(); d->id = MidiClip::nextId(); d->start = c.end();
        tr.add (d);
        return d.get();
    }

    void addEmpty (MidiTrack& track, double at, double len)
    {
        auto c = std::make_shared<MidiClip>();
        c->name = "Clip"; c->start = at; c->length = len;
        track.add (c);
        repaint();
        if (onEditClip) onEditClip (track, c->id);
    }

    void drawClip (juce::Graphics& g, const MidiClip& c, int lane, bool isSelected, bool ghost, double start, double end, double offset)
    {
        auto lr = laneRect (lane);
        const float x0 = xOfBeat (start), x1 = xOfBeat (end);
        auto r = juce::Rectangle<float> (x0, (float) lr.getY() + 3, std::max (2.0f, x1 - x0), (float) kLane - 8);
        const bool muted = c.muted.load();
        g.setColour ((muted ? juce::Colour (0xff3a3d42) : juce::Colour (0xff2e6b45)).withAlpha (ghost ? 0.7f : 1.0f));
        g.fillRoundedRectangle (r, 3);
        // the notes it plays, squeezed into the clip's height
        int lo = 127, hi = 0;
        for (auto& n : c.notes) { lo = std::min (lo, n.note); hi = std::max (hi, n.note); }
        if (lo <= hi)
        {
            const float top = r.getY() + 13, h = r.getHeight() - 16;
            const int span = std::max (12, hi - lo + 1);
            const float rowH = std::max (1.0f, h / (float) span);
            g.setColour (muted ? juce::Colour (0xff70757c) : juce::Colour (0xffc8f0d4));
            g.saveState();
            g.reduceClipRegion (r.toNearestInt());
            const double shift = start - offset;
            for (auto& n : c.notes)
            {
                if (n.beat < offset || n.beat >= offset + (end - start)) continue;
                const float nx0 = xOfBeat (n.beat + shift), nx1 = xOfBeat (std::min (n.beat + n.length + shift, end));
                const float y = top + h - (float) (n.note - lo + 1) * (h / (float) span);
                g.fillRect (nx0, y, std::max (1.5f, nx1 - nx0 - 1), rowH);
            }
            g.restoreState();
        }
        g.setColour (juce::Colours::white.withAlpha (0.85f));
        g.setFont (juce::FontOptions (10.0f));
        g.drawText (c.name + (muted ? "  (muted)" : ""), r.reduced (4, 1).toNearestInt(), juce::Justification::topLeft, true);
        g.setColour (isSelected ? juce::Colour (0xffd8b23f) : juce::Colour (0xff4f9a6a));
        g.drawRoundedRectangle (r, 3, isSelected ? 2.0f : 1.0f);
    }
    bool scrubbing = false;

    juce::Rectangle<int> visibleArea() const
    {
        if (auto* vp = findParentComponentOfClass<juce::Viewport>()) return vp->getViewArea();
        return getLocalBounds();
    }

    juce::Rectangle<int> laneRect (int i) const { return { 0, kRuler + i * kLane, getWidth(), kLane - 2 }; }

    juce::AudioThumbnail& thumbFor (const juce::File& f)
    {
        auto& t = thumbs[f.getFullPathName()];
        if (t == nullptr)
        {
            t = std::make_unique<juce::AudioThumbnail> (256, formats, cache);
            t->setSource (new juce::FileInputSource (f));
            t->addChangeListener (&repainter);
        }
        return *t;
    }

    struct Repainter final : juce::ChangeListener
    {
        juce::Component* c = nullptr;
        void changeListenerCallback (juce::ChangeBroadcaster*) override { if (c != nullptr) c->repaint(); }
    } repainter;

    void parentHierarchyChanged() override { repainter.c = this; }

    void drawTake (juce::Graphics& g, Take& t, int lane, bool onTop, bool isSelected, bool ghost,
                   int64_t start, int64_t end, int64_t fin, int64_t fout, int64_t fileOffset)
    {
        auto lr = laneRect (lane);
        const float x0 = xOf (start), x1 = xOf (end);
        auto r = juce::Rectangle<float> (x0, (float) lr.getY() + 3, std::max (2.0f, x1 - x0), (float) kLane - 8);
        const bool muted = t.muted.load();
        const auto body = muted ? juce::Colour (0xff3a3d42) : onTop ? juce::Colour (0xff2f5a8a) : juce::Colour (0xff27415f);
        g.setColour (body.withAlpha (ghost ? 0.7f : 1.0f));
        g.fillRoundedRectangle (r, 3);

        // waveform: the part of the file this take plays
        auto& th = thumbFor (t.file);
        const double a = (double) fileOffset / sr();
        const double b = a + (double) (end - start) / sr();
        g.setColour (muted ? juce::Colour (0xff70757c) : juce::Colour (0xffcfe2f5).withAlpha (onTop ? 0.95f : 0.6f));
        th.drawChannel (g, r.reduced (1, 6).toNearestInt(), a, b, 0, 1.0f);

        // fades
        const float fi = (float) ((double) fin / sr() * pps), fo = (float) ((double) fout / sr() * pps);
        g.setColour (juce::Colour (0x88000000));
        if (fi > 1) { juce::Path p; p.startNewSubPath (r.getX(), r.getY()); p.lineTo (r.getX() + fi, r.getY()); p.lineTo (r.getX(), r.getBottom()); p.closeSubPath(); g.fillPath (p); }
        if (fo > 1) { juce::Path p; p.startNewSubPath (r.getRight(), r.getY()); p.lineTo (r.getRight() - fo, r.getY()); p.lineTo (r.getRight(), r.getBottom()); p.closeSubPath(); g.fillPath (p); }
        g.setColour (juce::Colour (0xffe8ebef));
        g.fillRect (r.getX() + fi, r.getY(), (float) kHandle - 3, (float) kHandle - 3);
        g.fillRect (r.getRight() - fo - (float) kHandle + 3, r.getY(), (float) kHandle - 3, (float) kHandle - 3);

        // label and outline
        g.setColour (juce::Colours::white.withAlpha (0.85f));
        g.setFont (juce::FontOptions (10.0f));
        g.drawText (t.file.getFileNameWithoutExtension() + (muted ? "  (muted)" : ""), r.reduced (kHandle + 2, 1).toNearestInt(), juce::Justification::topLeft, true);
        g.setColour (isSelected ? juce::Colour (0xffd8b23f) : onTop ? juce::Colour (0xff5d8fc4) : juce::Colour (0xff3a5878));
        g.drawRoundedRectangle (r, 3, isSelected ? 2.0f : 1.0f);
    }

    Hit findTake (juce::Point<float> p)
    {
        Hit h;
        if (p.y < (float) (visibleArea().getY() + kRuler) || p.x < (float) (visibleArea().getX() + kNames)) return h;
        const int lane = (int) ((p.y - (float) kRuler) / (float) kLane);
        auto& tracks = deck.trackList();
        if (lane < 0 || lane >= (int) tracks.size()) return h;
        auto& list = tracks[(size_t) lane].track->takes->takes;
        for (int k = (int) list.size() - 1; k >= 0; --k)       // the top take first
        {
            auto& t = *list[(size_t) k];
            const float x0 = xOf (t.start), x1 = xOf (t.end());
            if (p.x < x0 || p.x > x1) continue;
            h.take = &t; h.track = tracks[(size_t) lane].track; h.lane = lane;
            const float top = (float) (kRuler + lane * kLane + 3);
            const float fi = x0 + (float) ((double) t.fadeIn / sr() * pps), fo = x1 - (float) ((double) t.fadeOut / sr() * pps);
            if (p.y < top + (float) kHandle && std::abs (p.x - fi) < (float) kHandle) h.zone = Zone::fadeIn;
            else if (p.y < top + (float) kHandle && std::abs (p.x - fo) < (float) kHandle) h.zone = Zone::fadeOut;
            else if (p.x - x0 < (float) kEdge) h.zone = Zone::trimLeft;
            else if (x1 - p.x < (float) kEdge) h.zone = Zone::trimRight;
            else h.zone = Zone::body;
            return h;
        }
        return h;
    }

    static int64_t clampS (int64_t v, int64_t lo, int64_t hi) { return v < lo ? lo : v > hi ? hi : v; }
    static int64_t maxS (int64_t a, int64_t b) { return a > b ? a : b; }
    static int64_t minS (int64_t a, int64_t b) { return a < b ? a : b; }

    Preview preview() const
    {
        auto& t = *drag.take;
        const int64_t ds = (int64_t) ((double) drag.dx / pps * sr());
        Preview p { drag.lane, t.start, t.end(), t.fadeIn, t.fadeOut };
        const int64_t fileStart = t.start - t.offset, fileEnd = fileStart + t.fileLength;
        switch (drag.mode)
        {
            case Zone::body:      p.start = maxS (0, t.start + ds); p.end = p.start + t.length; p.lane = drag.lane + drag.dLane; break;
            case Zone::trimLeft:  p.start = clampS (t.start + ds, maxS (0, fileStart), t.end() - 64); break;
            case Zone::trimRight: p.end = clampS (t.end() + ds, t.start + 64, fileEnd); break;
            case Zone::fadeIn:    p.fadeIn = clampS (t.fadeIn + ds, 0, t.length / 2); break;
            case Zone::fadeOut:   p.fadeOut = clampS (t.fadeOut - ds, 0, t.length / 2); break;
            case Zone::none: break;
        }
        p.fadeIn = minS (p.fadeIn, (p.end - p.start) / 2);
        p.fadeOut = minS (p.fadeOut, (p.end - p.start) / 2);
        return p;
    }

    void showMenu (const Hit& h)
    {
        juce::PopupMenu m;
        auto* t = h.take; auto* tr = h.track;
        const bool rec = deck.isRecording();
        m.addSectionHeader (t->file.getFileNameWithoutExtension());
        m.addItem ("Split at playhead  (S)", ! rec, false, [this, t, tr] { deck.split (*tr, t, deck.transport.position.load()); selected = nullptr; repaint(); });
        m.addItem ("Bring to top  (double-click)", ! rec, false, [this, t, tr] { deck.bringToTop (*tr, t); repaint(); });
        m.addItem ("Duplicate after it  (Ctrl D)", ! rec, false, [this, t, tr] { selected = deck.duplicate (*tr, t); selectedTrack = tr; repaint(); });
        m.addItem (t->muted.load() ? "Unmute  (M)" : "Mute  (M)", true, false, [this, t] { deck.toggleMute (*t); repaint(); });
        m.addItem ("Remove from the reel  (Delete)", ! rec, false, [this, t, tr] { deck.removeTake (*tr, t); selected = nullptr; repaint(); });
        m.addSeparator();
        m.addItem ("Show the file", [f = t->file] { f.revealToUser(); });
        m.showMenuAsync (juce::PopupMenu::Options());
    }
};

class ReelView final : public juce::Component, private juce::Timer
{
public:
    explicit ReelView (TapeDeck& d) : deck (d), content (d)
    {
        viewport.setViewedComponent (&content, false);
        viewport.setScrollBarsShown (true, true);
        addAndMakeVisible (viewport);
        hint.setText ("Drag takes to move them, edges to trim, top corners for fades.  Double-click: bring to top.  "
                      "S split, M mute, Delete remove, Ctrl D duplicate.  Ctrl + wheel zooms.  Drop WAV files onto a track, MIDI files onto an instrument lane.  "
                      "Double-click a MIDI clip to edit its notes; right-click a lane for a new clip.  "
                      "Top bar: drag to set the loop / render area, double-click it to loop, right-click to bounce.", juce::dontSendNotification);
        hint.setColour (juce::Label::textColourId, juce::Colour (0xff8e959d));
        hint.setFont (juce::FontOptions (12.0f));
        addAndMakeVisible (hint);
        startTimerHz (30);
        setSize (1200, 520);
    }

    ReelContent& reel() { return content; }

    void resized() override
    {
        auto r = getLocalBounds();
        hint.setBounds (r.removeFromBottom (22).reduced (8, 0));
        viewport.setBounds (r);
        content.updateSize (viewport.getMaximumVisibleWidth(), viewport.getMaximumVisibleHeight());
    }

    void paint (juce::Graphics& g) override { g.fillAll (juce::Colour (0xff17191c)); }

private:
    TapeDeck& deck;
    ReelContent content;
    juce::Viewport viewport;
    juce::Label hint;

    void timerCallback() override
    {
        content.validateSelection();
        content.updateSize (viewport.getMaximumVisibleWidth(), viewport.getMaximumVisibleHeight());
        // follow the tape while it rolls
        if (deck.isRolling())
        {
            const int x = (int) content.xOf (deck.transport.position.load());
            const auto view = viewport.getViewArea();
            if (x > view.getRight() - 40 || x < view.getX() + ReelContent::kNames)
                viewport.setViewPosition (std::max (0, x - ReelContent::kNames - 40), view.getY());
        }
        content.repaint();
    }
};
