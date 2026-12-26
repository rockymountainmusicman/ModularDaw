#pragma once

// The reel: a timeline of every tape track, in its own window so it can sit on a second screen.
//
//   ruler          click or drag to move the tape
//   take           drag to move it (up or down to another track), drag an edge to trim, drag the small square at a
//                  top corner to set that fade, double-click (or E) to edit its waveform in the waveform editor
//   right-click    split at the playhead, bring to top, mute, remove, show the file
//   keys           S split the selected take at the playhead, Delete remove it, M mute it, Space play / stop
//   selecting      drag over empty space for an area, Ctrl click to add or take out, Ctrl A every take on the track,
//                  Ctrl Shift A every track; the selected ones move, mute, split, duplicate and delete together
//   Ctrl + wheel   zoom in time; wheel scrolls tracks, Shift + wheel scrolls time
//   drop WAVs      onto a track to add them as takes there (several files fill the tracks below)
// Edits never change the WAV files: each one swaps in a new list of takes (TapeDeck.h).
//
// Below the tape tracks, each instrument track has a MIDI lane (MidiTrack.h). Its clips move, trim, split, mute and
// delete like takes, snapping to the beat (hold Alt for no snap); double-click one to edit its notes. Right-click an
// empty spot for a new clip or to import a MIDI file; drop .mid files onto a lane.
#include <juce_audio_utils/juce_audio_utils.h>
#include "TapeDeck.h"
#include "TapeFace.h"
#include "InsertRack.h"   // HostPlayHead: the tempo and time signature
#include "RingOut.h"
#include "AudioImport.h"     // Time stretch: a guitar rings on past its end
#include "CrossfadeEditor.h"
#include <limits>

#if defined (__GNUC__) && ! defined (__clang__)
 #pragma GCC diagnostic ignored "-Wdangling-pointer"   // false positive from GCC 13 on the inlined take edits
#endif

class ReelContent final : public juce::Component, public juce::FileDragAndDropTarget
{
public:
    static constexpr int kLoopBar = 22, kPunchBar = 14, kRuler = 62, kLane = 56, kNames = 92, kEdge = 10, kHandle = 9;
    std::function<void()> onTogglePlay;
    std::function<void (MidiTrack&, uint64_t clipId)> onEditClip;   // open the piano roll
    std::function<void()> onPunchMenu;   // the app's punch menu (pre-roll, post-roll, crossfades, keep / discard)
    std::function<void (double)> onDuplicated;   // a MIDI section was duplicated: where the new copy ends, in quarter notes
    std::function<void()> onBounceArea, onLoopChanged;               // the loop bar's menu, and any change to the area
    std::function<void (std::vector<std::pair<TapeTrack*, Take*>>)> onAlignTakes;   // line up the selected takes (Latency.h)
    std::function<void (std::vector<std::pair<TapeTrack*, Take*>>, double division, double strength)> onQuantizeTogether;   // a multi-mic kit (Groove.h)
    std::function<void (TapeTrack*, Take*)> onEditTake, onSelectTake;            // the waveform editor: open it; follow the selection
    std::function<void (TapeTrack*, Take*)> onDetectTempo;                           // tempo and time signature (Groove.h)
    std::function<void (TapeTrack*, Take*, double division, double strength)> onQuantize;   // audio quantize (Groove.h)
    void clearSelection() { selected = nullptr; selectedTrack = nullptr; groupTakes.clear(); }   // after an edit replaced the takes
    void deselectAll() { clearGroup(); repaint(); }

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
    double reach = 0;   // seconds the zoom bar has been pulled out to, past the end of what's recorded

    void updateSize (int minW, int minH)
    {
        const double secs = std::max ({ 120.0, (double) deck.lastSample() / sr() + 30.0, deck.seconds() + 30.0, reach });
        const int w = std::max (minW, kNames + (int) (secs * pps));
        const int h = std::max (minH, laneY (lanes()) + 8);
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
                    const bool inGroup = grouped (c.get());
                    drawClip (g, *c, tapeLanes() + i, c.get() == selectedClip || inGroup, false, c->start, c->end(), c->offset);
                    if (inGroup && group.active)
                    {
                        const double db = groupBeats();
                        drawClip (g, *c, tapeLanes() + i, true, true, c->start + db, c->end() + db, c->offset);
                    }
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
                const bool inGroup = grouped (&t);
                drawTake (g, t, i, k + 1 == list.size(), &t == selected || inGroup, false, t.start, t.end(), t.fadeIn, t.fadeOut, t.offset);
                if (inGroup && group.active)
                {
                    const int64_t ds = groupSamples (t.start);
                    drawTake (g, t, i, true, true, true, t.start + ds, t.end() + ds, t.fadeIn, t.fadeOut, t.offset);
                }
            }
        }
        if (drag.active && drag.take != nullptr)
        {
            const auto p = preview();
            const int64_t off = drag.mode == Zone::trimLeft ? drag.take->offset + (p.start - drag.take->start) : drag.take->offset;
            const int lane = std::clamp (p.lane, 0, std::max (0, (int) tracks.size() - 1));
            drawTake (g, *drag.take, lane, true, true, true, p.start, p.end, p.fadeIn, p.fadeOut, off);
            if (drag.handle == HandleMode::stretch && p.end > drag.take->end())
            {
                // the part that will ring on, shaded where it goes past the take's end
                const auto lr = laneRect (lane);
                const float sx0 = xOf (drag.take->end()), sx1 = xOf (p.end);
                juce::ColourGradient cg (juce::Colour (0x667fd1a8), sx0, 0, juce::Colour (0x007fd1a8), sx1, 0, false);
                g.setGradientFill (cg); g.fillRect (sx0, (float) lr.getY() + 3, sx1 - sx0, (float) laneH (lane) - 8);
            }
            if (drag.mode == Zone::trimLeft || drag.mode == Zone::trimRight)
            {
                // the length as it would be, in bars and beats at the song's tempo, by the edge being dragged
                const bool left = drag.mode == Zone::trimLeft;
                const auto txt = (drag.handle == HandleMode::fade ? "fade " + barsBeats (left ? p.fadeIn : p.fadeOut)
                                  : drag.handle == HandleMode::stretch ? "rings " + barsBeats (p.end - p.start)
                                  : barsBeats (p.end - p.start)) + (drag.free ? "  (free)" : "");
                const float x = xOf (left ? p.start : p.end), y = (float) (laneY (lane) + 4);
                juce::Rectangle<float> box (left ? x + 6 : x - 136, y, 130, 18);
                g.setColour (juce::Colour (0xe0111214)); g.fillRoundedRectangle (box, 3);
                g.setColour (juce::Colour (0xffffd36b)); g.setFont (juce::FontOptions (12.0f, juce::Font::bold));
                g.drawText ((left ? "[ " : "") + txt + (left ? "" : " ]"), box, juce::Justification::centred);
            }
        }

        // where dropped files would land
        if (dropping)
        {
            const auto vis = visibleArea();
            juce::Rectangle<float> r = dropLane >= 0 ? laneRect (dropLane).toFloat().withLeft ((float) dropX)
                                                    : juce::Rectangle<float> ((float) dropX, (float) laneY (tapeLanes()), (float) vis.getRight() - (float) dropX, (float) kLane);
            g.setColour (juce::Colour (0x3366b3ff)); g.fillRect (r);
            g.setColour (juce::Colour (0xff66b3ff)); g.drawRect (r, 2.0f);
            g.setFont (juce::FontOptions (13.0f, juce::Font::bold));
            g.drawText (dropLane >= 0 ? "Drop here: onto this track (several files: this one and the ones below)" : "Drop here: onto new tracks",
                        r.reduced (8, 0), juce::Justification::centredLeft);
        }

        // a highlighted part of a take (Shift drag), ready for Delete
        if (hlTake != nullptr && hlB > hlA && hlLane >= 0)
        {
            const auto lr = laneRect (hlLane);
            const float hx0 = xOf (hlA), hx1 = xOf (hlB);
            g.setColour (juce::Colour (0x55ffd36b)); g.fillRect (hx0, (float) lr.getY() + 3, hx1 - hx0, (float) laneH (hlLane) - 8);
            g.setColour (juce::Colour (0xffffd36b)); g.drawRect (hx0, (float) lr.getY() + 3, hx1 - hx0, (float) laneH (hlLane) - 8, 1.5f);
        }

        // the trim handle under the mouse: a [ at a take's start or a ] at its end; drag it to trim (the audio stays
        // where it is on the timeline, only the edge moves)
        bool hoverAlive = false;   // the take may have gone since (an undo, a delete)
        if (hoverTake != nullptr && hoverLane >= 0 && hoverLane < (int) tracks.size())
            for (auto& tk : tracks[(size_t) hoverLane].track->takes->takes) if (tk.get() == hoverTake) hoverAlive = true;
        if (! drag.active && hoverAlive && (hoverZone == Zone::trimLeft || hoverZone == Zone::trimRight))
        {
            const bool left = hoverZone == Zone::trimLeft;
            const float x = xOf (left ? hoverTake->start : hoverTake->end());
            const float y0 = (float) (laneY (hoverLane) + 3), y1 = y0 + (float) laneH (hoverLane) - 6;
            juce::Path br;
            const float w = 7.0f, d = left ? w : -w;
            br.startNewSubPath (x + d, y0); br.lineTo (x, y0); br.lineTo (x, y1); br.lineTo (x + d, y1);
            g.setColour (handleMode == HandleMode::crop ? juce::Colour (0xffffd36b) : juce::Colour (0xff7fd1a8));
            g.strokePath (br, juce::PathStrokeType (3.0f));
            if (handleMode != HandleMode::crop)
            {
                g.setFont (juce::FontOptions (11.0f, juce::Font::bold));
                g.drawText (handleName (handleMode) + (handleMode == HandleMode::stretch ? juce::String (": ") + ringout::kindName (stretchKind) : juce::String()),
                            juce::Rectangle<float> (left ? x + 10 : x - 190, y0 + 2, 180, 14), left ? juce::Justification::centredLeft : juce::Justification::centredRight);
            }
        }

        // the loop / render area, lit across the lanes while the loop is on
        auto& tp = deck.transport;
        const bool area = tp.hasArea(), loopOn = tp.loopOn.load();
        const float ax0 = xOf (tp.loopStart.load()), ax1 = xOf (tp.loopEnd.load());
        if (area)   // the render range, across every lane, with its start and end lines
        {
            g.setColour (loopOn ? juce::Colour (0x18e8c547) : juce::Colour (0x0ce8c547));
            g.fillRect (ax0, (float) vis.getY(), ax1 - ax0, (float) vis.getHeight());
            g.setColour (juce::Colour (loopOn ? 0xb0e8c547 : 0x80e8c547));
            const float dash[] = { 4.0f, 3.0f };
            for (float x : { ax0, ax1 }) g.drawDashedLine ({ x, (float) vis.getY(), x, (float) vis.getBottom() }, dash, 2, 1.0f);
        }

        if (tp.punching())   // the punch points, across every lane
        {
            g.setColour (juce::Colour (0x10ff5b4f));
            const float p0 = xOf (tp.punchIn.load()), p1 = xOf (tp.punchOut.load());
            g.fillRect (p0, (float) vis.getY(), p1 - p0, (float) vis.getHeight());
            g.setColour (juce::Colour (0xc0ff5b4f));
            for (float x : { p0, p1 }) g.drawVerticalLine ((int) x, (float) vis.getY(), (float) vis.getBottom());
        }
        // a punch waiting for approval: outlined in red
        for (auto& pp : deck.pendingPunches())
            for (int i = 0; i < (int) tracks.size(); ++i)
                if (tracks[(size_t) i].track == pp.track && TapeDeck::indexOf (*pp.track, pp.take) >= 0)
                {
                    auto lr = laneRect (i).toFloat();
                    auto r = juce::Rectangle<float> (xOf (pp.take->start), lr.getY() + 1, xOf (pp.take->end()) - xOf (pp.take->start), lr.getHeight() - 2);
                    const float dash[] = { 5.0f, 3.0f };
                    g.setColour (juce::Colour (pp.take->muted.load() ? 0x90ff8a7e : 0xffff5b4f));
                    for (auto ln : { juce::Line<float> (r.getTopLeft(), r.getTopRight()), juce::Line<float> (r.getBottomLeft(), r.getBottomRight()),
                                     juce::Line<float> (r.getTopLeft(), r.getBottomLeft()), juce::Line<float> (r.getTopRight(), r.getBottomRight()) })
                        g.drawDashedLine (ln, dash, 2, 1.5f);
                }

        // ruler (it stays at the top while the tracks scroll), with the loop bar above the times
        const int top = vis.getY();
        auto ruler = juce::Rectangle<int> (vis.getX(), top, vis.getWidth(), kRuler);
        g.setColour (juce::Colour (0xff2a2d31)); g.fillRect (ruler);
        g.setColour (juce::Colour (0xff202326)); g.fillRect (vis.getX(), top, vis.getWidth(), kLoopBar);
        if (area)
        {
            // the range itself, and a flag at each end to drag (with its time)
            auto band = juce::Rectangle<float> (ax0, (float) top + 3, std::max (2.0f, ax1 - ax0), (float) kLoopBar - 6);
            g.setColour (loopOn ? juce::Colour (0xffd8b23f) : juce::Colour (0xff8a7a45));
            g.fillRect (band);
            g.setColour (juce::Colour (0xff17191c));
            g.setFont (juce::FontOptions (10.0f, juce::Font::bold));
            g.drawText (loopOn ? "LOOP / RENDER" : "RENDER RANGE", band.reduced (14, 0).toNearestInt(), juce::Justification::centred, false);
            auto flag = [&] (float x, bool start)
            {
                juce::Path p;
                const float y0 = (float) top + 1, y1 = (float) (top + kLoopBar) - 1;
                if (start) { p.startNewSubPath (x, y0); p.lineTo (x + 11, y0); p.lineTo (x + 11, y1 - 6); p.lineTo (x, y1); }
                else       { p.startNewSubPath (x, y0); p.lineTo (x - 11, y0); p.lineTo (x - 11, y1 - 6); p.lineTo (x, y1); }
                p.closeSubPath();
                g.setColour (juce::Colour (0xfff0d878)); g.fillPath (p);
                g.setColour (juce::Colour (0xff17191c)); g.strokePath (p, juce::PathStrokeType (1.0f));
                const double secs = (double) (start ? tp.loopStart.load() : tp.loopEnd.load()) / sr();
                const int m = (int) (secs / 60.0);
                const auto text = juce::String (m) + ":" + juce::String (secs - m * 60.0, 2).paddedLeft ('0', 5);
                g.setColour (juce::Colour (0xfff0d878)); g.setFont (juce::FontOptions (9.5f, juce::Font::bold));
                const int ty = top + kLoopBar + kPunchBar + 1;
                if (start) g.drawText (text, (int) x + 2, ty, 54, 11, juce::Justification::left);
                else       g.drawText (text, (int) x - 56, ty, 54, 11, juce::Justification::right);
            };
            flag (ax0, true); flag (ax1, false);
        }
        else
        {
            g.setColour (juce::Colour (0xff6f767e)); g.setFont (juce::FontOptions (10.5f));
            g.drawText ("Drag here to set the render range (or press I and O at the playhead)",
                        juce::Rectangle<int> (vis.getX() + kNames + 6, top, vis.getWidth() - kNames - 12, kLoopBar), juce::Justification::centredLeft, true);
        }
        // the punch bar, under the render bar: the punch-in and punch-out points (red while punch is on)
        {
            const int py = top + kLoopBar;
            g.setColour (juce::Colour (0xff1c1e21)); g.fillRect (vis.getX(), py, vis.getWidth(), kPunchBar);
            if (tp.hasPunch())
            {
                const float p0 = xOf (tp.punchIn.load()), p1 = xOf (tp.punchOut.load());
                const bool on = tp.punchOn.load();
                auto band = juce::Rectangle<float> (p0, (float) py + 2, std::max (2.0f, p1 - p0), (float) kPunchBar - 4);
                g.setColour (on ? juce::Colour (0xffc8443a) : juce::Colour (0xff6e3a36));
                g.fillRect (band);
                g.setColour (juce::Colour (0xfff2ece8)); g.setFont (juce::FontOptions (9.5f, juce::Font::bold));
                g.drawText (deck.punchWaiting() ? "PUNCH: KEEP OR DISCARD?" : on ? "PUNCH IN / OUT" : "PUNCH (OFF)", band.reduced (4, 0).toNearestInt(), juce::Justification::centred, false);
                for (float x : { p0, p1 })
                {
                    g.setColour (juce::Colour (0xffff8a7e)); g.fillRect (x - 1.5f, (float) py, 3.0f, (float) kPunchBar);
                }
            }
            else
            {
                g.setColour (juce::Colour (0xff6f767e)); g.setFont (juce::FontOptions (9.5f));
                g.drawText ("Drag here to set the punch-in and punch-out points (or Shift I and Shift O at the playhead)",
                            juce::Rectangle<int> (vis.getX() + kNames + 6, py, vis.getWidth() - kNames - 12, kPunchBar), juce::Justification::centredLeft, true);
            }
        }
        g.setColour (juce::Colour (0xff8e959d)); g.setFont (juce::FontOptions (11.0f));
        const double step = pps >= 80 ? 1 : pps >= 30 ? 5 : pps >= 10 ? 10 : pps >= 4 ? 30 : pps >= 1.5 ? 60 : pps >= 0.6 ? 300 : pps >= 0.25 ? 600 : 1800;
        const double s0 = std::floor ((double) sampleAt ((float) vis.getX()) / sr() / step) * step;
        for (double s = s0; xOf ((int64_t) (s * sr())) < (float) vis.getRight(); s += step)
        {
            const float x = xOf ((int64_t) (s * sr()));
            if (x < (float) kNames) continue;
            g.drawVerticalLine ((int) x, (float) (top + kRuler - 8), (float) (top + kRuler));
            const int m = (int) (s / 60), sec = (int) s % 60;
            g.drawText (juce::String (m) + ":" + juce::String (sec).paddedLeft ('0', 2), (int) x + 3, top + kLoopBar + kPunchBar + 12, 60, 14, juce::Justification::left);
        }

        if (box.active)
        {
            g.setColour (juce::Colour (0x223a7bd5)); g.fillRect (box.rect());
            g.setColour (juce::Colour (0xff3a7bd5)); g.drawRect (box.rect(), 1.0f);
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
            auto r = juce::Rectangle<int> (vis.getX() + 6, laneRect (i).getY(), kNames - 10, laneH (i));
            if (auto c = laneColourOf (i)) { g.setColour (juce::Colour (c)); g.fillRect (vis.getX(), r.getY() + 2, 4, r.getHeight() - 6); }
            g.setColour (tracks[(size_t) i].track->armed.load() ? juce::Colour (0xffff6b5e) : juce::Colour (0xffc9ced4));
            g.drawFittedText (juce::String (tracks[(size_t) i].name), r, juce::Justification::centredLeft, 2);
        }
        for (int i = 0; i < (int) midis.size(); ++i)
        {
            auto r = juce::Rectangle<int> (vis.getX() + 6, laneRect (tapeLanes() + i).getY(), kNames - 10, laneH (tapeLanes() + i));
            if (auto c = laneColourOf (tapeLanes() + i)) { g.setColour (juce::Colour (c)); g.fillRect (vis.getX(), r.getY() + 2, 4, r.getHeight() - 6); }
            g.setColour (midis[(size_t) i].track->armed.load() ? juce::Colour (0xffff6b5e) : juce::Colour (0xff8fd6a0));
            g.drawFittedText (juce::String (midis[(size_t) i].name) + "\nMIDI", r, juce::Justification::centredLeft, 2);
        }
        g.setColour (juce::Colour (0xff2a2d31)); g.fillRect (vis.getX(), top, kNames, kRuler);
        g.setColour (juce::Colour (0xff8e959d)); g.setFont (juce::FontOptions (10.0f));
        g.setFont (juce::FontOptions (10.0f, juce::Font::bold));
        g.setColour (juce::Colour (0xffd8b23f));
        g.drawText ("RENDER", vis.getX() + 4, top, kNames - 6, kLoopBar, juce::Justification::centredLeft);
        g.setColour (juce::Colour (0xffe0584d));
        g.drawText ("PUNCH", vis.getX() + 4, top + kLoopBar, kNames - 6, kPunchBar, juce::Justification::centredLeft);
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        grabKeyboardFocus();
        const int top = visibleArea().getY();
        if (e.y < top + kLoopBar && e.x >= visibleArea().getX() + kNames) { loopMouseDown (e); return; }
        if (e.y < top + kLoopBar + kPunchBar && e.x >= visibleArea().getX() + kNames) { punchMouseDown (e); return; }
        if (e.y < top + kRuler) { scrubbing = true; deck.locate (sampleAt ((float) e.x)); repaint(); return; }
        if (e.x < visibleArea().getX() + kNames)
        {
            if (const int edge = laneEdgeAt (e.position.y); edge >= 0 && ! e.mods.isPopupMenu())
            {   // the bottom edge of a lane, in the names: drag it to make the track taller or shorter
                heightDrag = { edge, e.y, laneH (edge) };
                return;
            }
            const int lane = laneAt (e.position.y);
            if (lane >= 0 && lane < lanes() && e.mods.isPopupMenu()) { nameMenu (lane); return; }
            // Umberto, December 26: click a track's name and the whole track lights up; drag it up or down to move it
            if (lane >= 0 && lane < lanes() && ! deck.isRecording())
            {
                laneDrag = { lane, lane, e.y, false };
                repaint();
                return;
            }
        }

        lastLane = laneAt (e.position.y);
        box = {}; group.active = false;
        if (e.position.x >= (float) (visibleArea().getX() + kNames) && ! e.mods.isPopupMenu())
        {
            const auto th = findTake (e.position);
            const auto ch = laneAt (e.position.y) >= tapeLanes() ? findClip (e.position) : ClipHit {};
            const bool onItem = th.take != nullptr || ch.clip != nullptr;
            if (onItem && groupSize() > 1 && (grouped (th.take) || grouped (ch.clip)) && ! deck.isRecording()
                && (th.take == nullptr || th.zone == Zone::body) && (ch.clip == nullptr || ch.zone == Zone::body))
            {
                group.downX = e.position.x; group.dx = 0; group.free = e.mods.isAltDown();   // drag the selected ones together
                group.pressed = true;
                return;
            }
            if (e.mods.isCommandDown() && onItem)   // in or out of the selection
            {
                if (th.take != nullptr) toggleGroup (th.track, th.take); else toggleGroup (ch.track, ch.clip);
                repaint();
                return;
            }
            if (! onItem)   // hold and drag over empty space: select an area (a click alone moves the playhead)
            {
                if (! e.mods.isCommandDown()) clearGroup();
                box.pressed = true; box.a = box.b = e.position;
                selected = nullptr; selectedTrack = nullptr; selectedClip = nullptr; selectedMidi = nullptr;
                return;
            }
            clearGroup();
        }
        if (laneAt (e.position.y) >= tapeLanes() && e.position.x >= (float) (visibleArea().getX() + kNames))
        {
            midiMouseDown (e);
            return;
        }
        selectedClip = nullptr; selectedMidi = nullptr;
        const auto hit = findTake (e.position);
        selected = hit.take;
        selectedTrack = hit.track;
        if (hit.take != nullptr && onSelectTake) onSelectTake (hit.track, hit.take);
        repaint();
        if (hit.take == nullptr)
        {
            if (! e.mods.isPopupMenu()) { deck.locate (sampleAt ((float) e.x)); return; }
            const int lane = laneAt (e.position.y);
            const int64_t at = sampleAt (e.position.x);
            juce::PopupMenu m;
            juce::ignoreUnused (at);
            m.addItem ("Import audio...  (onto this track, at the head of the song)", ! deck.isRecording(), false,
                       [this, lane] { if (onImportAudioAt) onImportAudioAt (lane >= 0 && lane < tapeLanes() ? lane : -1, 0); });
            m.showMenuAsync (juce::PopupMenu::Options());
            return;
        }
        if (e.mods.isPopupMenu())
        {
            menuAt = sampleAt (e.position.x);
            if (hit.zone == Zone::trimLeft || hit.zone == Zone::trimRight) showHandleMenu(); else showMenu (hit);
            return;
        }
        if (deck.isRecording()) return;

        hlTake = nullptr; hlTrack = nullptr;
        if ((e.mods.isShiftDown() || inSelectBand (hit.lane, e.position.y)) && hit.zone == Zone::body)
        {
            // Shift drag, or a drag in the lower part of a take: highlight a stretch of the track, free to run across
            // where takes meet (a punch's edges). Delete takes the part out of this take; Ctrl F crossfades the joins
            // inside it (Umberto, December 26: highlight a little either side of a punch edge and crossfade it)
            hlTake = hit.take; hlTrack = hit.track; hlLane = hit.lane; hlFromBand = ! e.mods.isShiftDown();
            hlA = hlB = hlDown = sampleAt (e.position.x);
            hlDragging = true;
            repaint();
            return;
        }
        drag = {};
        drag.take = hit.take; drag.track = hit.track; drag.lane = hit.lane;
        drag.mode = handleMode != HandleMode::crop && (hit.zone == Zone::trimLeft || hit.zone == Zone::trimRight)
                      ? (handleMode == HandleMode::move ? Zone::body : hit.zone) : hit.zone;
        drag.handle = handleMode;
        drag.downX = e.position.x; drag.downY = e.position.y;
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (heightDrag.lane >= 0) { setLaneH (heightDrag.lane, heightDrag.startH + (e.y - heightDrag.downY)); return; }
        if (laneDrag.lane >= 0)
        {
            if (! laneDrag.moving && std::abs (e.y - laneDrag.downY) < 5) return;
            laneDrag.moving = true;
            // the place it would go: among the tape tracks for a tape track, among the instruments for an instrument
            const bool midi = laneDrag.lane >= tapeLanes();
            const int lo = midi ? tapeLanes() : 0, hi = midi ? lanes() - 1 : tapeLanes() - 1;
            laneDrag.to = std::clamp (laneAt (e.position.y), lo, hi);
            if (e.y < kRuler) laneDrag.to = lo;
            repaint();
            return;
        }
        if (scrubbing) { deck.locate (sampleAt ((float) e.x)); repaint(); return; }
        if (loopDrag.active) { loopMouseDrag (e); return; }
        if (hlDragging && hlTake != nullptr)
        {
            int64_t lo = hlTake->start, hi = hlTake->end();   // anywhere over the track's takes, to the sample
            for (auto& t : hlTrack->takes->takes) { lo = std::min (lo, t->start); hi = std::max (hi, t->end()); }
            const int64_t at = std::clamp (sampleAt (e.position.x), lo, hi);
            hlA = std::min (hlDown, at); hlB = std::max (hlDown, at);
            repaint();
            return;
        }
        if (box.pressed)
        {
            if (! box.active && e.getDistanceFromDragStart() < 4) return;
            box.active = true; box.b = e.position;
            selectInBox (e.mods.isCommandDown());
            repaint();
            return;
        }
        if (group.pressed)
        {
            if (! group.active && e.getDistanceFromDragStart() < 3) return;
            group.active = true; group.dx = e.position.x - group.downX; group.free = e.mods.isAltDown();
            repaint();
            return;
        }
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
        drag.free = e.mods.isAltDown();   // the [ and ] snap to the beat; Alt drags freely
        drag.dLane = drag.mode == Zone::body ? laneAt (e.position.y) - drag.lane : 0;
        repaint();
    }

    void mouseUp (const juce::MouseEvent& e) override
    {
        if (heightDrag.lane >= 0) { heightDrag = {}; return; }
        if (laneDrag.lane >= 0)
        {
            const auto d = laneDrag;
            laneDrag = {};
            highlightLane = d.lane;
            if (d.moving && d.to != d.lane && onMoveLane)
            {
                const bool midi = d.lane >= tapeLanes();
                const int base = midi ? tapeLanes() : 0;
                highlightLane = d.to;
                onMoveLane (midi, d.lane - base, d.to - base);
            }
            repaint();
            return;
        }
        highlightLane = -1;
        scrubbing = false;
        if (hlDragging)
        {
            hlDragging = false;
            if (hlB - hlA < 64)
            {   // a tap in the lower part, not a drag: as a tap on the take, the render range over it
                if (hlFromBand && hlTake != nullptr && deck.indexOf (*hlTrack, hlTake) >= 0) rangeOver (hlTake->start, hlTake->end());
                hlTake = nullptr;
            }
            repaint();
            return;
        }
        if (loopDrag.active) { loopDrag = {}; if (onLoopChanged) onLoopChanged(); repaint(); return; }
        if (box.pressed)
        {
            if (! box.active) deck.locate (sampleAt (e.position.x));   // just a click on empty tape: the playhead goes there
            box = {};
            repaint();
            return;
        }
        if (group.pressed)
        {
            if (group.active) moveGroup();
            group = {};
            repaint();
            return;
        }
        if (clipDrag.clip != nullptr)
        {
            if (! clipDrag.active && clipDrag.mode == Zone::body && ! e.mods.isPopupMenu())
                rangeOver ((int64_t) std::llround (clipDrag.clip->start * (double) beatSamples()),
                           (int64_t) std::llround ((clipDrag.clip->start + clipDrag.clip->length) * (double) beatSamples()));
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
        if (drag.take != nullptr && ! drag.active && drag.mode == Zone::body && ! e.mods.isPopupMenu())
        {
            rangeOver (drag.take->start, drag.take->end());   // a tap on a take: the render range is that take
            drag = {};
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
            case Zone::trimLeft: case Zone::trimRight:
                if (drag.handle == HandleMode::fade) deck.setFades (*tr, t, p.fadeIn, p.fadeOut);
                else if (drag.handle == HandleMode::stretch && drag.mode == Zone::trimRight)
                {
                    juce::String err;
                    if (! ringout::stretchTake (deck, *tr, t, p.end - p.start, stretchKind, err) && err.isNotEmpty())
                        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Time stretch", err);
                }
                else deck.trim (*tr, t, p.start, p.end);
                selected = nullptr;
                break;
            case Zone::fadeIn: case Zone::fadeOut:     deck.setFades (*tr, t, p.fadeIn, p.fadeOut); selected = nullptr; break;
            case Zone::none: break;
        }
        if (drag.handle != HandleMode::crop) handleMode = HandleMode::crop;   // back to Crop after one use
        drag = {};
        repaint();
    }

    void mouseDoubleClick (const juce::MouseEvent& e) override
    {
        if (e.y >= visibleArea().getY() + kLoopBar && e.y < visibleArea().getY() + kLoopBar + kPunchBar)
        {
            auto& t = deck.transport;
            if (t.hasPunch()) { t.punchOn = ! t.punchOn.load(); if (onLoopChanged) onLoopChanged(); repaint(); }
            return;
        }
        if (e.y < visibleArea().getY() + kLoopBar)
        {
            auto& t = deck.transport;
            if (t.hasArea()) { t.loopOn = ! t.loopOn.load(); if (onLoopChanged) onLoopChanged(); repaint(); }
            return;
        }
        if (e.x < visibleArea().getX() + kNames)
        {
            if (const int lane = laneAt (e.position.y); lane >= 0 && lane < lanes()) editName (lane);
            return;
        }
        if (const auto ch = findClip (e.position); ch.clip != nullptr)
        {
            clipDrag = {};
            if (onEditClip) onEditClip (*ch.track, ch.clip->id);
            return;
        }
        const auto hit = findTake (e.position);
        if (hit.take != nullptr && onEditTake) onEditTake (hit.track, hit.take);   // the waveform editor
    }

    void mouseExit (const juce::MouseEvent&) override
    {
        if (handleMode != HandleMode::crop && ! drag.active && ! menuOpen) handleMode = HandleMode::crop;   // the [ ] go back to trimming
        if (hoverTake != nullptr) { hoverTake = nullptr; hoverZone = Zone::none; repaint(); }
    }

    void mouseMove (const juce::MouseEvent& e) override
    {
        if (e.x < visibleArea().getX() + kNames && laneEdgeAt (e.position.y) >= 0) { setMouseCursor (juce::MouseCursor::UpDownResizeCursor); return; }
        if (const auto ch = findClip (e.position); ch.clip != nullptr)
        {
            setMouseCursor (ch.zone == Zone::body ? juce::MouseCursor::DraggingHandCursor : juce::MouseCursor::LeftRightResizeCursor);
            return;
        }
        const auto hit = findTake (e.position);
        // a Fade, Time stretch or Move wave picked for one take: the [ ] go back to Crop once the mouse leaves that take
        if (handleMode != HandleMode::crop && hit.take != armedTake) { handleMode = HandleMode::crop; repaint(); }
        if (hit.take != hoverTake || hit.zone != hoverZone) { hoverTake = hit.take; hoverZone = hit.zone; hoverLane = hit.lane; repaint(); }
        setMouseCursor (hit.zone == Zone::trimLeft || hit.zone == Zone::trimRight ? juce::MouseCursor::LeftRightResizeCursor
                        : hit.zone == Zone::fadeIn || hit.zone == Zone::fadeOut ? juce::MouseCursor::UpDownLeftRightResizeCursor
                        : hit.zone == Zone::body && inSelectBand (hit.lane, e.position.y) ? juce::MouseCursor::IBeamCursor
                        : hit.zone == Zone::body ? juce::MouseCursor::DraggingHandCursor : juce::MouseCursor::NormalCursor);
    }

    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override
    {
        if (e.mods.isCommandDown())
        {
            auto* vp = findParentComponentOfClass<juce::Viewport>();
            const int64_t at = sampleAt ((float) e.x);
            const float screenX = (float) e.x - (float) (vp != nullptr ? vp->getViewPositionX() : 0);
            pps = std::clamp (pps * (w.deltaY > 0 ? 1.25 : 0.8), 0.1, 2000.0);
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
        if (k.getModifiers().isShiftDown() && ! k.getModifiers().isCommandDown())
        {
            if (k.getKeyCode() == 'I' || k.getKeyCode() == 'i') { setPunchEdge (true); return true; }
            if (k.getKeyCode() == 'O' || k.getKeyCode() == 'o') { setPunchEdge (false); return true; }
        }
        if (! k.getModifiers().isAnyModifierKeyDown())
        {
            const auto c = k.getTextCharacter();
            if (c == 'i' || c == 'I') { setRangeEdge (true); return true; }
            if (c == 'o' || c == 'O') { setRangeEdge (false); return true; }
            if ((c == 'e' || c == 'E') && selected != nullptr) { if (onEditTake) onEditTake (selectedTrack, selected); return true; }
        }
        const bool dup = k.getModifiers().isCommandDown() && (k.getKeyCode() == 'D' || k.getKeyCode() == 'd');
        if (k.getModifiers().isCommandDown() && (k.getKeyCode() == 'A' || k.getKeyCode() == 'a'))
        {
            selectLane (k.getModifiers().isShiftDown());   // Ctrl A: everything on this track; Ctrl Shift A: every track
            return true;
        }
        if (k == juce::KeyPress::escapeKey && groupSize() > 0) { clearGroup(); repaint(); return true; }
        if (groupSize() > 1 && ! deck.isRecording())
        {
            const auto ch = k.getTextCharacter();
            if (dup) { duplicateGroup(); repaint(); return true; }
            if (k.getModifiers().isCommandDown() && (k.getKeyCode() == 'J' || k.getKeyCode() == 'j') && joinableClips() > 1) { joinGroup(); repaint(); return true; }
            if (ch == 'm' || ch == 'M') { muteGroup(); repaint(); return true; }
            if (ch == 's' || ch == 'S') { splitGroup(); repaint(); return true; }
            if (k == juce::KeyPress::deleteKey || k == juce::KeyPress::backspaceKey) { removeGroup(); repaint(); return true; }
        }
        if (selectedClip != nullptr && selectedMidi != nullptr && ! deck.isRecording())
        {
            if (dup) { selectedClip = duplicateClip (*selectedMidi, *selectedClip); repaint(); return true; }
            const auto ch = k.getTextCharacter();
            if (ch == 's' || ch == 'S') { selectedMidi->split (selectedClip, (double) deck.transport.position.load() * deck.beatsPerSample()); selectedClip = nullptr; repaint(); return true; }
            if (ch == 'm' || ch == 'M') { deck.toggleMute (*selectedClip); repaint(); return true; }
            if (k == juce::KeyPress::deleteKey || k == juce::KeyPress::backspaceKey) { selectedMidi->remove (selectedClip); selectedClip = nullptr; repaint(); return true; }
            if (k == juce::KeyPress::returnKey) { if (onEditClip) onEditClip (*selectedMidi, selectedClip->id); return true; }
            return false;
        }
        if (hlTake != nullptr && hlTrack != nullptr && hlB > hlA && ! deck.isRecording()
            && k.getModifiers().isCommandDown() && (k.getKeyCode() == 'F' || k.getKeyCode() == 'f'))
        {
            crossfadeMenu();
            return true;
        }
        if (hlTake != nullptr && hlTrack != nullptr && hlB > hlA && ! deck.isRecording()
            && (k == juce::KeyPress::deleteKey || k == juce::KeyPress::backspaceKey))
        {
            // a highlighted part (Shift drag on a take): only that part goes, the rest stays in time
            if (deck.indexOf (*hlTrack, hlTake) >= 0) deck.cutRange (*hlTrack, hlTake, hlA, hlB);
            hlTake = nullptr; hlTrack = nullptr; selected = nullptr;
            repaint();
            return true;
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
        for (auto& f : files) if (audioimport::looksLikeAudio (f) || isMidiFile (f) || ! juce::File (f).hasFileExtension ("")) return true;
        return false;
    }
    // where a drop would land, lit while files are dragged over the reel: a track, or "a new track" below the last
    void fileDragMove (const juce::StringArray&, int x, int y) override
    {
        const int lane = y >= kRuler ? laneAt ((float) y) : -1;
        dropLane = lane >= 0 && lane < tapeLanes() ? lane : -1;
        dropX = (int) std::lround (xOf (dropAt (x)));
        dropping = true;
        repaint();
    }
    void fileDragEnter (const juce::StringArray& f, int x, int y) override { fileDragMove (f, x, y); }
    void fileDragExit (const juce::StringArray&) override { dropping = false; repaint(); }
    // audio dropped or imported: the app converts it and puts it on lane (or on new tracks when lane is -1), at a sample
    std::function<void (const juce::StringArray& files, int lane, int64_t at)> onImportAudio;
    std::function<void (int lane, int64_t at)> onImportAudioAt;
    // a track dragged by its name to another place: midi says whether it is an instrument; from and to count among
    // the tape tracks (or among the instruments)
    std::function<void (bool midi, int from, int to)> onMoveLane;
    std::function<void (const juce::String&)> onNote;   // a line for the status bar   // Import audio here... (the app asks for the files)
    bool dropping = false; int dropLane = -1, dropX = 0;
    // where a dropped file starts: the head of the song, always (Umberto, December 25); Alt held: exactly where it
    // was let go
    int64_t dropAt (int x) const
    {
        if (! juce::ModifierKeys::currentModifiers.isAltDown()) return 0;
        return sampleAt ((float) std::max (x, visibleArea().getX() + kNames));
    }
    std::function<void (const juce::StringArray&, double beat)> onImportMidi;
    static bool isMidiFile (const juce::String& f) { return f.endsWithIgnoreCase (".mid") || f.endsWithIgnoreCase (".midi"); }

    void filesDropped (const juce::StringArray& files, int x, int y) override
    {
        dropping = false; repaint();
        if (deck.isRecording()) return;
        if (y >= kRuler && laneAt ((float) y) >= tapeLanes() && laneAt ((float) y) < lanes())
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
        // audio of any kind: converted to the session's settings by the app, then onto this track and the ones below
        // it (several files), or onto new tracks when dropped below the last one or on the ruler
        // MIDI dropped anywhere else (a keyboard plugin's "drag to DAW", or a file from the desktop): onto the first
        // instrument track, at the drop's beat (or bar 1 on the ruler); the app makes an instrument track if there is none
        {
            juce::StringArray midi;
            for (auto& path : files) if (isMidiFile (path)) midi.add (path);
            if (! midi.isEmpty() && onImportMidi) onImportMidi (midi, y >= kRuler ? snapBeat (beatAt ((float) std::max (x, kNames)), false) : 0.0);
        }
        juce::StringArray audio;
        for (auto& path : files) if (! isMidiFile (path)) audio.add (path);
        if (audio.isEmpty() || ! onImportAudio) return;
        const int lane = y >= kRuler ? laneAt ((float) y) : -1;
        const int64_t at = y >= kRuler ? dropAt (x) : 0;
        onImportAudio (audio, lane >= 0 && lane < tapeLanes() ? lane : -1, at);
        repaint();
    }

    // the selection must not outlive its take
    void validateSelection()
    {
        pruneGroup();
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
    // what a drag on a take's [ or ] does: Crop (always the first choice), Time stretch (the ] lets a guitar ring on,
    // RingOut.h), Fade (the [ draws a fade in, the ] a fade out) or Move wave (the whole take moves). After one
    // drag the handles go back to Crop.
    enum class HandleMode { crop, stretch, fade, move };
    HandleMode handleMode = HandleMode::crop;
    int stretchKind = ringout::electric;
    static juce::String handleName (HandleMode m)
    {
        return m == HandleMode::stretch ? "Time stretch" : m == HandleMode::fade ? "Fade" : m == HandleMode::move ? "Move wave" : "Crop";
    }
    Take* armedTake = nullptr;   // the take the handle mode was picked on
    bool menuOpen = false;
    void showHandleMenu()
    {
        armedTake = hoverTake;
        menuOpen = true;
        juce::PopupMenu m;
        m.addSectionHeader ("The [ and ] handles");
        m.addItem ("Crop  (drag an edge in or back out)", true, handleMode == HandleMode::crop, [this] { handleMode = HandleMode::crop; repaint(); });
        juce::PopupMenu st;
        for (int k : { ringout::electric, ringout::acoustic })
            st.addItem (ringout::kindName (k), true, handleMode == HandleMode::stretch && stretchKind == k, [this, k] { handleMode = HandleMode::stretch; stretchKind = k; repaint(); });
        m.addSubMenu ("Time stretch  (drag the ] to let it ring on)", st, true, nullptr, handleMode == HandleMode::stretch);
        m.addItem ("Fade  (drag the [ for a fade in, the ] for a fade out)", true, handleMode == HandleMode::fade, [this] { handleMode = HandleMode::fade; repaint(); });
        m.addItem ("Move wave  (drag an edge to move the whole take)", true, handleMode == HandleMode::move, [this] { handleMode = HandleMode::move; repaint(); });
        m.showMenuAsync (juce::PopupMenu::Options(), [this] (int) { menuOpen = false; });
    }
    struct Hit { Take* take = nullptr; TapeTrack* track = nullptr; int lane = -1; Zone zone = Zone::none; };
    struct Drag
    {
        Take* take = nullptr; TapeTrack* track = nullptr; int lane = -1; Zone mode = Zone::none;
        float downX = 0, downY = 0, dx = 0; int dLane = 0; bool active = false, free = false;
        HandleMode handle = HandleMode::crop;
    };
    struct Preview { int lane; int64_t start, end, fadeIn, fadeOut; };

    TapeDeck& deck;
    juce::AudioFormatManager formats;
    juce::AudioThumbnailCache cache;
    std::map<juce::String, std::unique_ptr<juce::AudioThumbnail>> thumbs;
    Take* selected = nullptr;
    TapeTrack* selectedTrack = nullptr;
    Drag drag;

    // ---- several takes and clips selected at once: a box dragged over empty space, Ctrl click, Ctrl A for a track.
    // They move (in time), mute, split, duplicate and delete together; each of those is one undo step. ----
    std::vector<std::pair<TapeTrack*, Take*>> groupTakes;
    std::vector<std::pair<MidiTrack*, MidiClip*>> groupClips;
    struct Box { bool pressed = false, active = false; juce::Point<float> a, b; juce::Rectangle<float> rect() const { return { a, b }; } };
    struct GroupDrag { bool pressed = false, active = false, free = false; float downX = 0, dx = 0; };
    Box box;
    GroupDrag group;
    int lastLane = -1;

    int groupSize() const { return (int) (groupTakes.size() + groupClips.size()); }
    bool grouped (const Take* t) const { if (t == nullptr) return false; for (auto& g : groupTakes) if (g.second == t) return true; return false; }
    bool grouped (const MidiClip* c) const { if (c == nullptr) return false; for (auto& g : groupClips) if (g.second == c) return true; return false; }
    void clearGroup() { groupTakes.clear(); groupClips.clear(); }

    void toggleGroup (TapeTrack* tr, Take* t)
    {
        // the single selection joins the group first, so Ctrl click builds on what was clicked
        if (selected != nullptr && ! grouped (selected)) groupTakes.push_back ({ selectedTrack, selected });
        if (selectedClip != nullptr && ! grouped (selectedClip)) groupClips.push_back ({ selectedMidi, selectedClip });
        selected = nullptr; selectedClip = nullptr;
        for (size_t i = 0; i < groupTakes.size(); ++i) if (groupTakes[i].second == t) { groupTakes.erase (groupTakes.begin() + (long) i); return; }
        groupTakes.push_back ({ tr, t });
    }
    void toggleGroup (MidiTrack* tr, MidiClip* c)
    {
        if (selected != nullptr && ! grouped (selected)) groupTakes.push_back ({ selectedTrack, selected });
        if (selectedClip != nullptr && ! grouped (selectedClip)) groupClips.push_back ({ selectedMidi, selectedClip });
        selected = nullptr; selectedClip = nullptr;
        for (size_t i = 0; i < groupClips.size(); ++i) if (groupClips[i].second == c) { groupClips.erase (groupClips.begin() + (long) i); return; }
        groupClips.push_back ({ tr, c });
    }

    void selectInBox (bool add)
    {
        if (! add) clearGroup();
        const auto r = box.rect();
        auto& tracks = deck.trackList();
        for (int i = 0; i < (int) tracks.size(); ++i)
        {
            const auto lane = laneRect (i).toFloat();
            for (auto& t : tracks[(size_t) i].track->takes->takes)
                if (juce::Rectangle<float>::leftTopRightBottom (xOf (t->start), lane.getY(), xOf (t->end()), lane.getBottom()).intersects (r) && ! grouped (t.get()))
                    groupTakes.push_back ({ tracks[(size_t) i].track, t.get() });
        }
        auto& midis = deck.midiList();
        for (int i = 0; i < (int) midis.size(); ++i)
        {
            const auto lane = laneRect (tapeLanes() + i).toFloat();
            for (auto& c : midis[(size_t) i].track->list().clips)
                if (juce::Rectangle<float>::leftTopRightBottom (xOfBeat (c->start), lane.getY(), xOfBeat (c->end()), lane.getBottom()).intersects (r) && ! grouped (c.get()))
                    groupClips.push_back ({ midis[(size_t) i].track, c.get() });
        }
    }

    // Ctrl A: every take or clip on the track you are on (the selected one's, or the one you last clicked)
    void selectLane (bool everyTrack)
    {
        int lane = lastLane;
        if (selected != nullptr) for (int i = 0; i < tapeLanes(); ++i) if (deck.trackList()[(size_t) i].track == selectedTrack) lane = i;
        if (selectedClip != nullptr) for (int i = 0; i < (int) deck.midiList().size(); ++i) if (deck.midiList()[(size_t) i].track == selectedMidi) lane = tapeLanes() + i;
        clearGroup();
        selected = nullptr; selectedClip = nullptr;
        for (int i = 0; i < lanes(); ++i)
        {
            if (! everyTrack && i != lane) continue;
            if (i < tapeLanes()) { auto* tr = deck.trackList()[(size_t) i].track; for (auto& t : tr->takes->takes) groupTakes.push_back ({ tr, t.get() }); }
            else { auto* mt = deck.midiList()[(size_t) (i - tapeLanes())].track; for (auto& c : mt->list().clips) groupClips.push_back ({ mt, c.get() }); }
        }
        repaint();
    }

    void pruneGroup()
    {
        auto& tracks = deck.trackList();
        groupTakes.erase (std::remove_if (groupTakes.begin(), groupTakes.end(), [&] (auto& g)
        {
            for (auto& r : tracks) if (r.track == g.first && TapeDeck::indexOf (*r.track, g.second) >= 0) return false;
            return true;
        }), groupTakes.end());
        auto& midis = deck.midiList();
        groupClips.erase (std::remove_if (groupClips.begin(), groupClips.end(), [&] (auto& g)
        {
            for (auto& m : midis) if (m.track == g.first && m.track->indexOf (g.second) >= 0) return false;
            return true;
        }), groupClips.end());
    }

    // how far a group drag moves things: takes by samples (never before 0), clips by whole beats (Alt: free)
    int64_t groupSamples (int64_t start) const
    {
        const auto ds = (int64_t) ((double) group.dx / pps * sr());
        int64_t lo = 0;
        for (auto& g : groupTakes) lo = std::min (lo, g.second->start + ds);
        (void) start;
        return ds - lo;   // the earliest one stops at the start of the tape
    }
    double groupBeats() const
    {
        double db = (double) group.dx / pps * sr() * bps();
        if (! group.free) db = std::round (db);
        double lo = 0;
        for (auto& g : groupClips) lo = std::min (lo, g.second->start + db);
        return db - lo;
    }

    void moveGroup()
    {
        const int64_t ds = groupSamples (0);
        const double db = groupBeats();
        std::vector<std::pair<TapeTrack*, Take*>> takes;
        std::vector<std::pair<MidiTrack*, MidiClip*>> clips;
        for (auto& [tr, t] : groupTakes)
        {
            const int idx = TapeDeck::indexOf (*tr, t);   // a move on the same track keeps its place in the stack
            deck.move (*tr, t, t->start + ds, *tr);
            if (idx >= 0 && idx < (int) tr->takes->takes.size()) takes.push_back ({ tr, tr->takes->takes[(size_t) idx].get() });
        }
        for (auto& [mt, c] : groupClips)
        {
            const auto id = c->id;
            mt->move (c, c->start + db, *mt);
            if (auto moved = mt->find (id)) clips.push_back ({ mt, moved.get() });
        }
        groupTakes = std::move (takes); groupClips = std::move (clips);   // the moved copies stay selected
    }

    void muteGroup()
    {
        bool anyOn = false;   // all go the same way: mute them all, unless they all are muted already
        for (auto& g : groupTakes) anyOn |= ! g.second->muted.load();
        for (auto& g : groupClips) anyOn |= ! g.second->muted.load();
        deck.remember();
        for (auto& g : groupTakes) g.second->muted = anyOn;
        for (auto& g : groupClips) g.second->muted = anyOn;
    }

    void removeGroup()
    {
        for (auto& [tr, t] : groupTakes) deck.removeTake (*tr, t);
        for (auto& [mt, c] : groupClips) mt->remove (c);
        clearGroup();
    }

    void splitGroup()
    {
        const auto at = deck.transport.position.load();
        const double beat = (double) at * deck.beatsPerSample();
        for (auto& [tr, t] : groupTakes) deck.split (*tr, t, at);
        for (auto& [mt, c] : groupClips) mt->split (c, beat);
        clearGroup();
    }

    // Join (Ctrl J): the selected MIDI clips become one clip, from the first one's start to the last one's end, on the
    // track of the earliest. Clips from other instrument tracks are merged into it, so this also joins tracks. Only
    // what each clip plays is kept (notes and controllers outside its window are left behind, notes are cut at its
    // end); a muted clip brings nothing unless every one is muted. One Ctrl Z.
    int joinableClips() const { return (int) groupClips.size(); }
    void joinGroup()
    {
        if (groupClips.size() < 2) return;
        auto first = groupClips.front();
        for (auto& g : groupClips) if (g.second->start < first.second->start) first = g;
        std::vector<const MidiClip*> parts;
        for (auto& g : groupClips) parts.push_back (g.second);
        auto j = MidiClip::join (parts);
        for (auto& [mt, c] : groupClips) mt->remove (c);
        first.first->add (j);
        clearGroup();
        selected = nullptr; selectedTrack = nullptr;
        selectedMidi = first.first; selectedClip = j.get();
    }

    // a copy of the whole selection right after it, keeping the spacing; the copies become the selection
    void duplicateGroup()
    {
        int64_t s0 = std::numeric_limits<int64_t>::max(), s1 = 0;
        for (auto& g : groupTakes) { s0 = std::min (s0, g.second->start); s1 = std::max (s1, g.second->end()); }
        double b0 = 1e18, b1 = 0;
        for (auto& g : groupClips) { b0 = std::min (b0, g.second->start); b1 = std::max (b1, g.second->end()); }
        std::vector<std::pair<TapeTrack*, Take*>> takes;
        std::vector<std::pair<MidiTrack*, MidiClip*>> clips;
        for (auto& [tr, t] : groupTakes)
        {
            auto* d = deck.duplicate (*tr, t);
            deck.move (*tr, d, t->start + (s1 - s0), *tr);
            takes.push_back ({ tr, tr->takes->takes.back().get() });
        }
        for (auto& [mt, c] : groupClips)
        {
            auto d = c->copy(); d->id = MidiClip::nextId(); d->start = c->start + (b1 - b0);
            mt->add (d);
            clips.push_back ({ mt, d.get() });
        }
        if (! clips.empty() && onDuplicated) onDuplicated (b1 + (b1 - b0));
        groupTakes = std::move (takes); groupClips = std::move (clips);
    }

    // ---- track names: double-click a name (or right-click > Rename) to type a new one ----
    std::unique_ptr<juce::TextEditor> nameBox;

    juce::String laneName (int lane) const
    {
        if (lane < tapeLanes()) return deck.trackList()[(size_t) lane].name;
        return deck.midiList()[(size_t) (lane - tapeLanes())].name;
    }

    void editName (int lane)
    {
        nameBox = std::make_unique<juce::TextEditor>();
        auto& b = *nameBox;
        b.setText (laneName (lane), false);
        b.selectAll();
        b.setFont (juce::FontOptions (12.0f, juce::Font::bold));
        b.setBounds (visibleArea().getX() + 3, laneRect (lane).getY() + laneH (lane) / 2 - 12, kNames - 6, 22);
        auto finish = [this, lane] (bool keep)
        {
            if (nameBox == nullptr) return;
            const auto text = nameBox->getText().trim().toStdString();
            juce::MessageManager::callAsync ([sp = juce::Component::SafePointer<ReelContent> (this)] { if (sp != nullptr) sp->nameBox.reset(); });
            nameBox->setVisible (false);
            if (keep && lane < lanes() && text != laneName (lane).toStdString()) rename (lane, text);
            grabKeyboardFocus();
        };
        b.onReturnKey = [finish] { finish (true); };
        b.onFocusLost = [finish] { finish (true); };
        b.onEscapeKey = [finish] { finish (false); };
        addAndMakeVisible (b);
        b.grabKeyboardFocus();
    }

    void rename (int lane, const std::string& name)
    {
        if (lane < tapeLanes()) deck.rename (false, lane, name);
        else deck.rename (true, lane - tapeLanes(), name);
        repaint();
    }

    // Umberto, December 23: expand or contract each track, and a colour for each (the drums blue, the guitar red)
    void nameMenu (int lane)
    {
        juce::PopupMenu m, height, colour;
        m.addItem ("Rename (double-click the name)", [this, lane] { editName (lane); });
        m.addItem (lane < tapeLanes() ? "Back to its console name" : "Back to its numbered name", [this, lane] { rename (lane, {}); });
        const int now = laneH (lane);
        const std::pair<const char*, int> sizes[] = { { "Short", 36 }, { "Normal", kLane }, { "Tall", 96 }, { "Taller", 150 }, { "Tallest", 220 } };
        for (auto& [name, h] : sizes) height.addItem (name, true, now == h, [this, lane, h = h] { setLaneH (lane, h); });
        height.addSeparator();
        for (auto& [name, h] : sizes)
            height.addItem (juce::String ("Every track: ") + name, [this, h = h] { for (int i = 0; i < lanes(); ++i) setLaneH (i, h); });
        m.addSeparator();
        m.addSubMenu ("Height  (or drag the bottom edge of the name)", height);
        const std::pair<const char*, juce::uint32> swatches[] = { { "Blue", 0xff3d7fd6 }, { "Red", 0xffd64a3d }, { "Orange", 0xffe08a2c }, { "Yellow", 0xffd8c23a },
                                                                   { "Green", 0xff4caf50 }, { "Teal", 0xff2fa8a0 }, { "Purple", 0xff8e5ad6 }, { "Pink", 0xffd65a9e },
                                                                   { "Brown", 0xff9a6a3c }, { "Grey", 0xff8a9098 } };
        const auto mine = laneColourOf (lane);
        for (auto& [name, c] : swatches)
        {
            juce::PopupMenu::Item it (name);
            it.colour = juce::Colour (c);
            it.isTicked = mine == c;
            it.action = [this, lane, c = c] { setLaneColour (lane, c); };
            colour.addItem (it);
        }
        colour.addSeparator();
        colour.addItem ("Colour wheel or HTML code...", [this, lane] { pickColour (lane); });
        colour.addItem ("No colour", mine != 0, false, [this, lane] { setLaneColour (lane, 0); });
        m.addSubMenu ("Colour", colour);
        m.showMenuAsync (juce::PopupMenu::Options());
    }

    // a colour wheel with an HTML code box (#RRGGBB), beside the track's name
    void pickColour (int lane)
    {
        struct Picker final : juce::Component, private juce::ChangeListener
        {
            std::function<void (juce::uint32)> onPick;
            juce::ColourSelector wheel { juce::ColourSelector::showColourspace | juce::ColourSelector::showSliders | juce::ColourSelector::showColourAtTop };
            juce::TextEditor code;
            juce::Label codeL;
            Picker (juce::Colour start)
            {
                wheel.setCurrentColour (start, juce::dontSendNotification);
                wheel.addChangeListener (this);
                addAndMakeVisible (wheel);
                codeL.setText ("HTML code", juce::dontSendNotification);
                addAndMakeVisible (codeL);
                code.setText ("#" + start.toDisplayString (false), false);
                code.setInputRestrictions (7, "#0123456789abcdefABCDEF");
                code.onReturnKey = code.onFocusLost = [this]
                {
                    auto t = code.getText().trim().removeCharacters ("#");
                    if (t.length() == 3) t = juce::String::charToString (t[0]) + t[0] + t[1] + t[1] + t[2] + t[2];
                    if (t.length() != 6) return;
                    const auto c = juce::Colour ((juce::uint32) (0xff000000u | (juce::uint32) t.getHexValue32()));
                    wheel.setCurrentColour (c, juce::dontSendNotification);
                    if (onPick) onPick (c.getARGB());
                };
                addAndMakeVisible (code);
                setSize (300, 330);
            }
            void resized() override
            {
                auto r = getLocalBounds().reduced (6);
                auto row = r.removeFromBottom (26);
                codeL.setBounds (row.removeFromLeft (80)); code.setBounds (row);
                r.removeFromBottom (6);
                wheel.setBounds (r);
            }
            void changeListenerCallback (juce::ChangeBroadcaster*) override
            {
                const auto c = wheel.getCurrentColour().withAlpha (1.0f);
                code.setText ("#" + c.toDisplayString (false), false);
                if (onPick) onPick (c.getARGB());
            }
        };
        const auto now = laneColourOf (lane);
        auto p = std::make_unique<Picker> (now != 0 ? juce::Colour (now) : juce::Colour (0xff3d7fd6));
        p->onPick = [safe = juce::Component::SafePointer<ReelContent> (this), lane] (juce::uint32 c) { if (safe != nullptr) safe->setLaneColour (lane, c); };
        const auto r = laneRect (lane).withX (visibleArea().getX()).withWidth (kNames);
        juce::CallOutBox::launchAsynchronously (std::move (p), localAreaToGlobal (r), nullptr);
    }

    // the lane whose bottom edge is within 3 pixels of y, or -1
    int laneEdgeAt (float y) const
    {
        int bottom = kRuler;
        for (int k = 0; k < lanes(); ++k) { bottom += laneH (k); if (std::abs (y - (float) (bottom - 1)) <= 3.0f) return k; }
        return -1;
    }
    struct HeightDrag { int lane = -1, downY = 0, startH = 0; };
    HeightDrag heightDrag;
    // a track picked up by its name: where it was, where it would go, and whether the mouse has moved yet
    struct LaneDrag { int lane = -1, to = -1, downY = 0; bool moving = false; };
    LaneDrag laneDrag;
    int highlightLane = -1;   // the track last clicked by its name: drawn lit across the whole reel

    void paintOverChildren (juce::Graphics& g) override
    {
        const int lit = laneDrag.lane >= 0 ? laneDrag.lane : highlightLane;
        if (lit < 0 || lit >= lanes()) return;
        const auto vis = visibleArea();
        auto r = juce::Rectangle<int> (vis.getX(), laneY (lit), vis.getWidth(), laneH (lit) - 2).toFloat();
        g.setColour (juce::Colour (0x2ee9c46a)); g.fillRect (r);
        g.setColour (juce::Colour (0xffe9c46a)); g.drawRect (r, 2.0f);
        if (laneDrag.moving && laneDrag.to >= 0 && laneDrag.to != laneDrag.lane)
        {   // where it goes: a bright line above (moving up) or below (moving down) the track it lands on
            const int y = laneDrag.to < laneDrag.lane ? laneY (laneDrag.to) : laneY (laneDrag.to) + laneH (laneDrag.to) - 2;
            g.setColour (juce::Colour (0xffffd36b));
            g.fillRect ((float) vis.getX(), (float) y - 2.0f, (float) vis.getWidth(), 4.0f);
        }
    }

    // ---- the loop / render bar ----
    struct LoopDrag { bool active = false, punch = false; enum Mode { create, move, left, right } mode = create; int64_t down = 0, start = 0, end = 0; };
    LoopDrag loopDrag;

    int64_t beatSamples() const { return (int64_t) std::llround (60.0 / std::clamp (HostPlayHead::get().bpm.load(), 20.0, 400.0) * sr()); }
    // "2 bars 1 beat" (or "1.5 beats" under a beat) at the song's tempo and time signature
    juce::String barsBeats (int64_t samples) const
    {
        const double beats = (double) samples / (double) std::max<int64_t> (1, beatSamples());
        const int num = std::max (1, HostPlayHead::get().numerator.load());
        const int whole = (int) std::floor (beats + 1e-6), bars = whole / num, rest = whole % num;
        const double frac = beats - whole;
        juce::String t;
        if (bars > 0) t << bars << (bars == 1 ? " bar" : " bars");
        if (rest > 0 || bars == 0) t << (t.isEmpty() ? "" : " ") << (bars == 0 && frac > 0.05 ? juce::String (beats, 1) : juce::String (rest)) << (rest == 1 && frac <= 0.05 ? " beat" : " beats");
        else if (frac > 0.05) t << " + " << juce::String (frac, 2) << " beat";
        return t;
    }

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
        if (area && (float) e.x >= x0 - 3 && (float) e.x <= x0 + 13) loopDrag.mode = LoopDrag::left;          // the start flag
        else if (area && (float) e.x >= x1 - 13 && (float) e.x <= x1 + 3) loopDrag.mode = LoopDrag::right;    // the end flag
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
        if (loopDrag.punch)
        {
            if (deck.isRecording()) return;   // the points stay put while a pass is recording
            t.punchOut = std::max<int64_t> (a, b);
            t.punchIn = std::max<int64_t> (0, a);
            if (loopDrag.mode == LoopDrag::create) t.punchOn = true;   // a new range is ready to use
            repaint();
            return;
        }
        t.loopEnd = std::max<int64_t> (a, b);   // end first: the audio thread never sees an area that runs backwards
        t.loopStart = std::max<int64_t> (0, a);
        repaint();
    }

    // the punch bar: drag to make the range, drag a flag to move one point, drag inside to move both
    void punchMouseDown (const juce::MouseEvent& e)
    {
        auto& t = deck.transport;
        if (e.mods.isPopupMenu()) { punchMenu(); return; }
        const float x0 = xOf (t.punchIn.load()), x1 = xOf (t.punchOut.load());
        const bool area = t.hasPunch();
        loopDrag = {};
        loopDrag.active = true; loopDrag.punch = true;
        loopDrag.down = sampleAt ((float) e.x);
        loopDrag.start = t.punchIn.load(); loopDrag.end = t.punchOut.load();
        if (area && std::abs ((float) e.x - x0) <= 6) loopDrag.mode = LoopDrag::left;
        else if (area && std::abs ((float) e.x - x1) <= 6) loopDrag.mode = LoopDrag::right;
        else if (area && (float) e.x > x0 && (float) e.x < x1) loopDrag.mode = LoopDrag::move;
        else loopDrag.mode = LoopDrag::create;
    }

    // Shift I / Shift O: the punch-in or punch-out point at the playhead
    void setPunchEdge (bool in)
    {
        auto& t = deck.transport;
        if (deck.isRecording()) return;
        const int64_t at = t.position.load(), bar = std::max<int64_t> (64, beatSamples() * 4);
        int64_t a = t.punchIn.load(), b = t.punchOut.load();
        if (! t.hasPunch()) { a = in ? at : std::max<int64_t> (0, at - bar); b = in ? at + bar : at; }
        else if (in) { a = at; if (b <= a + 64) b = a + bar; }
        else { b = at; if (b <= a + 64) a = std::max<int64_t> (0, b - bar); }
        t.punchOut = std::max (a, b); t.punchIn = std::max<int64_t> (0, std::min (a, b));
        t.punchOn = true;
        if (onLoopChanged) onLoopChanged();
        repaint();
    }

    void punchMenu() { if (onPunchMenu) onPunchMenu(); }

    // I / O: the render range starts or ends at the playhead (the other end stays, or a bar's room is made)
    void setRangeEdge (bool start)
    {
        auto& t = deck.transport;
        const int64_t at = t.position.load(), bar = std::max<int64_t> (64, beatSamples() * 4);
        int64_t a = t.loopStart.load(), b = t.loopEnd.load();
        if (! t.hasArea()) { a = start ? at : std::max<int64_t> (0, at - bar); b = start ? at + bar : at; }
        else if (start) { a = at; if (b <= a + 64) b = a + bar; }
        else { b = at; if (b <= a + 64) a = std::max<int64_t> (0, b - bar); }
        t.loopEnd = std::max (a, b); t.loopStart = std::max<int64_t> (0, std::min (a, b));
        if (onLoopChanged) onLoopChanged();
        repaint();
    }

    // the render (loop) range over a take or a clip: a tap on it. Not while a loop is playing (it would jump).
    void rangeOver (int64_t a, int64_t b)
    {
        auto& t = deck.transport;
        if (b <= a || deck.isRecording() || t.looping()) return;
        t.loopEnd = b; t.loopStart = std::max<int64_t> (0, a);
        if (onLoopChanged) onLoopChanged();
        repaint();
    }

    void loopMenu()
    {
        auto& t = deck.transport;
        juce::PopupMenu m;
        m.addItem ("Loop on", t.hasArea(), t.loopOn.load(), [this] { deck.transport.loopOn = ! deck.transport.loopOn.load(); if (onLoopChanged) onLoopChanged(); repaint(); });
        m.addItem ("Bounce the render range...", t.hasArea() && ! deck.isRolling(), false, [this] { if (onBounceArea) onBounceArea(); });
        m.addSeparator();
        m.addItem ("Start here, at the playhead  (I)", [this] { setRangeEdge (true); });
        m.addItem ("End here, at the playhead  (O)", [this] { setRangeEdge (false); });
        m.addItem ("Range over everything recorded", deck.lastSample() > 0, false, [this]
        {
            deck.transport.loopEnd = deck.lastSample(); deck.transport.loopStart = 0;
            if (onLoopChanged) onLoopChanged();
            repaint();
        });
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
    // lane heights: each track's own (dragged at its bottom edge, or from its name's menu), else the normal one
    static constexpr int kLaneMin = 34, kLaneMax = 240;
    int laneH (int i) const
    {
        int h = 0;
        if (i >= 0 && i < tapeLanes()) h = deck.trackList()[(size_t) i].track->laneHeight;
        else if (i >= tapeLanes() && i < lanes()) h = deck.midiList()[(size_t) (i - tapeLanes())].track->laneHeight;
        return h > 0 ? std::clamp (h, kLaneMin, kLaneMax) : kLane;
    }
    void setLaneH (int i, int h)
    {
        h = h == kLane ? 0 : std::clamp (h, kLaneMin, kLaneMax);
        if (i >= 0 && i < tapeLanes()) deck.trackList()[(size_t) i].track->laneHeight = h;
        else if (i >= tapeLanes() && i < lanes()) deck.midiList()[(size_t) (i - tapeLanes())].track->laneHeight = h;
        else return;
        updateSize (getWidth(), getParentHeight());
        repaint();
    }
    juce::uint32 laneColourOf (int i) const
    {
        if (i >= 0 && i < tapeLanes()) return deck.trackList()[(size_t) i].track->laneColour;
        if (i >= tapeLanes() && i < lanes()) return deck.midiList()[(size_t) (i - tapeLanes())].track->laneColour;
        return 0;
    }
    void setLaneColour (int i, juce::uint32 c)
    {
        if (i >= 0 && i < tapeLanes()) deck.trackList()[(size_t) i].track->laneColour = c;
        else if (i >= tapeLanes() && i < lanes()) deck.midiList()[(size_t) (i - tapeLanes())].track->laneColour = c;
        repaint();
    }
    // the top of lane i (lanes() gives the bottom of the last)
    int laneY (int i) const { int y = kRuler; for (int k = 0; k < i; ++k) y += laneH (k); return y; }
    int laneAt (float y) const
    {
        if (y < (float) kRuler) return -1;
        int top = kRuler;
        const int n = lanes();
        for (int k = 0; k < n; ++k) { const int h = laneH (k); if (y < (float) (top + h)) return k; top += h; }
        return n + (int) std::floor ((y - (float) top) / (float) kLane);   // past the last: as if more normal lanes followed
    }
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
            m.addItem (c->muted.load() ? "Unmute  (M)" : "Mute  (M)", [this, c] { deck.toggleMute (*c); repaint(); });
            m.addItem ("Remove  (Delete)", ! rec, false, [this, c, tr] { tr->remove (c); selectedClip = nullptr; repaint(); });
            if (joinableClips() > 1 && grouped (c))
                m.addItem ("Join the " + juce::String (joinableClips()) + " selected clips into one  (Ctrl J)", ! rec, false, [this] { joinGroup(); repaint(); });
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
        if (onDuplicated) onDuplicated (d->end());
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
        auto r = juce::Rectangle<float> (x0, (float) lr.getY() + 3, std::max (2.0f, x1 - x0), (float) laneH (lane) - 8);
        const bool muted = c.muted.load();
        const auto own = laneColourOf (lane);
        g.setColour ((muted ? juce::Colour (0xff3a3d42) : own != 0 ? juce::Colour (own).withAlpha (1.0f).withMultipliedBrightness (0.75f) : juce::Colour (0xff2e6b45)).withAlpha (ghost ? 0.7f : 1.0f));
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

    juce::Rectangle<int> laneRect (int i) const { return { 0, laneY (i), getWidth(), laneH (i) - 2 }; }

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
        auto r = juce::Rectangle<float> (x0, (float) lr.getY() + 3, std::max (2.0f, x1 - x0), (float) laneH (lane) - 8);
        const bool muted = t.muted.load();
        const auto own = laneColourOf (lane);
        const auto mine = juce::Colour (own).withAlpha (1.0f).withMultipliedBrightness (0.75f);
        const auto body = muted ? juce::Colour (0xff3a3d42) : own != 0 ? (onTop ? mine : mine.darker (0.35f)) : onTop ? juce::Colour (0xff2f5a8a) : juce::Colour (0xff27415f);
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
        const int lane = laneAt (p.y);
        auto& tracks = deck.trackList();
        if (lane < 0 || lane >= (int) tracks.size()) return h;
        auto& list = tracks[(size_t) lane].track->takes->takes;
        for (int k = (int) list.size() - 1; k >= 0; --k)       // the top take first
        {
            auto& t = *list[(size_t) k];
            const float x0 = xOf (t.start), x1 = xOf (t.end());
            if (p.x < x0 || p.x > x1) continue;
            h.take = &t; h.track = tracks[(size_t) lane].track; h.lane = lane;
            const float top = (float) (laneY (lane) + 3);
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
            case Zone::trimLeft:  p.start = clampS (snapSample (t.start + ds, drag.free), maxS (0, fileStart), t.end() - 64); break;
            case Zone::trimRight:
                if (drag.handle == HandleMode::stretch)   // past the recording's end too: up to four times as long
                    p.end = clampS (snapSample (t.end() + ds, drag.free), t.start + (int64_t) (sr() * 0.05), t.start + maxS (t.length * 4, (int64_t) (sr() * 8)));
                else p.end = clampS (snapSample (t.end() + ds, drag.free), t.start + 64, fileEnd);
                break;
            case Zone::fadeIn:    p.fadeIn = clampS (t.fadeIn + ds, 0, t.length / 2); break;
            case Zone::fadeOut:   p.fadeOut = clampS (t.fadeOut - ds, 0, t.length / 2); break;
            case Zone::none: break;
        }
        if (drag.handle == HandleMode::fade && (drag.mode == Zone::trimLeft || drag.mode == Zone::trimRight))
        {
            // the edge stays; the drag draws the fade from it
            p.start = t.start; p.end = t.end();
            if (drag.mode == Zone::trimLeft) p.fadeIn = clampS (snapSample (t.start + ds, drag.free) - t.start, 0, t.length / 2);
            else p.fadeOut = clampS (t.end() - snapSample (t.end() + ds, drag.free), 0, t.length / 2);
        }
        p.fadeIn = minS (p.fadeIn, (p.end - p.start) / 2);
        p.fadeOut = minS (p.fadeOut, (p.end - p.start) / 2);
        return p;
    }

    Take* hoverTake = nullptr;
    Zone hoverZone = Zone::none;
    int hoverLane = -1;
    const Take* hlTake = nullptr; TapeTrack* hlTrack = nullptr; int hlLane = -1;
    bool hlFromBand = false;
    int64_t menuAt = 0;   // where the take's menu was opened, on tape
    // the lower third of a take: drag there to highlight (the I-beam), above it to move the take (the hand)
    bool inSelectBand (int lane, float y) const
    {
        if (lane < 0 || lane >= tapeLanes()) return false;
        return y >= (float) laneY (lane) + (float) laneH (lane) * 0.66f;
    }

    // Ctrl F over a highlight: the crossfade editor, for every place inside it where one take gives way to another
    void crossfadeMenu()
    {
        if (hlTake == nullptr || hlTrack == nullptr || hlB <= hlA) return;
        openCrossfade (*hlTrack, hlA, hlB);
    }
    void openCrossfade (TapeTrack& tr, int64_t a, int64_t b)
    {
        auto* ed = new CrossfadeEditor (deck, tr, a, b);
        ed->onNote = [this] (const juce::String& n) { hlTake = nullptr; selected = nullptr; if (onNote) onNote (n); repaint(); };
        juce::DialogWindow::LaunchOptions o;
        o.content.setOwned (ed);
        o.dialogTitle = "Crossfade";
        o.dialogBackgroundColour = juce::Colour (0xfff1e7d0);
        o.useNativeTitleBar = true;
        o.resizable = false;
        o.launchAsync();
    }
    // the join of take t nearest to tape position p (either of its edges, or where it meets another), or -1
    int64_t joinNear (const TapeTrack& tr, const Take* t, int64_t p) const
    {
        int64_t best = -1;
        for (auto& j : deck.joinsIn (tr, t->start - 1, t->end() + 1))
            if ((j.over == t || j.under == t) && (best < 0 || std::abs (j.at - p) < std::abs (best - p))) best = j.at;
        return best;
    }
    int64_t hlA = 0, hlB = 0, hlDown = 0; bool hlDragging = false;

    void showMenu (const Hit& h)
    {
        juce::PopupMenu m;
        auto* t = h.take; auto* tr = h.track;
        const bool rec = deck.isRecording();
        m.addSectionHeader (t->file.getFileNameWithoutExtension());
        m.addItem ("Split at playhead  (S)", ! rec, false, [this, t, tr] { deck.split (*tr, t, deck.transport.position.load()); selected = nullptr; repaint(); });
        m.addItem ("Edit the waveform...  (double-click, E)", true, false, [this, t, tr] { if (onEditTake) onEditTake (tr, t); });
        m.addItem ("Bring to top", ! rec, false, [this, t, tr] { deck.bringToTop (*tr, t); repaint(); });
        m.addItem ("Duplicate after it  (Ctrl D)", ! rec, false, [this, t, tr] { selected = deck.duplicate (*tr, t); selectedTrack = tr; repaint(); });
        m.addItem (t->muted.load() ? "Unmute  (M)" : "Mute  (M)", true, false, [this, t] { deck.toggleMute (*t); repaint(); });
        m.addItem ("Remove from the reel  (Delete)", ! rec, false, [this, t, tr] { deck.removeTake (*tr, t); selected = nullptr; repaint(); });
        m.addItem ("Set the render range to this take", ! rec, false, [this, t] { rangeOver (t->start, t->end()); });
        m.addItem ("Join everything on this track into one take  (fades and crossfades included; Ctrl Z undoes it)",
                   ! rec && tr->takes->takes.size() > 1, false, [this, tr]
                   {
                       auto one = deck.consolidate (*tr);
                       if (onNote) onNote (one != nullptr ? juce::String ("The track is one take now: ") + one->file.getFileName()
                                                          : juce::String ("Nothing to join on this track"));
                       selected = nullptr; hlTake = nullptr;
                       repaint();
                   });
        m.addItem ("[ ] handles: " + handleName (handleMode) + "  (change...)", ! rec, false, [this] { showHandleMenu(); });
        {
            // fades right here, without opening the editor: a length for each end, and the curves
            const double rate = sr();
            const std::pair<const char*, double> lens[] = { { "10 ms", 0.01 }, { "50 ms", 0.05 }, { "200 ms", 0.2 }, { "1 second", 1.0 }, { "3 seconds", 3.0 } };
            juce::PopupMenu fin, fout, cin, cout, f;
            for (auto& [name, secs] : lens)
            {
                const int64_t n = std::min<int64_t> ((int64_t) (secs * rate), t->length);
                fin.addItem (name, ! rec, false, [this, t, tr, n] { deck.setFades (*tr, t, n, std::min (t->fadeOut, t->length - n)); repaint(); });
                fout.addItem (name, ! rec, false, [this, t, tr, n] { deck.setFades (*tr, t, std::min (t->fadeIn, t->length - n), n); repaint(); });
            }
            for (int c = 0; c < Take::kCurves; ++c)
            {
                cin.addItem (Take::curveName (c), ! rec && t->fadeIn > 0, t->fadeInCurve == c, [this, t, tr, c] { deck.setFades (*tr, t, t->fadeIn, t->fadeOut, c, -1); repaint(); });
                cout.addItem (Take::curveName (c), ! rec && t->fadeOut > 0, t->fadeOutCurve == c, [this, t, tr, c] { deck.setFades (*tr, t, t->fadeIn, t->fadeOut, -1, c); repaint(); });
            }
            f.addSubMenu ("Fade in", fin, ! rec);
            f.addSubMenu ("Fade out", fout, ! rec);
            f.addSubMenu ("Curve of the fade in", cin, t->fadeIn > 0);
            f.addSubMenu ("Curve of the fade out", cout, t->fadeOut > 0);
            f.addItem ("Remove both fades", ! rec && (t->fadeIn > 0 || t->fadeOut > 0), false, [this, t, tr] { deck.setFades (*tr, t, 0, 0); repaint(); });
            f.addSeparator();
            {   // Umberto, December 26: Crossfade on the right-click, as well as Ctrl F over a highlight
                const bool hl = hlTake != nullptr && hlTrack == tr && hlB > hlA && ! deck.joinsIn (*tr, hlA, hlB).empty();
                const int64_t near = joinNear (*tr, t, menuAt);
                const int64_t half = (int64_t) (sr() * 0.01);
                f.addItem (hl ? juce::String ("Crossfade across the highlight...  (Ctrl F)")
                              : near >= 0 ? juce::String ("Crossfade at the nearest join...  (or highlight one and press Ctrl F)")
                                          : juce::String ("Crossfade...  (no other take meets or lies under this one)"),
                           ! rec && (hl || near >= 0), false, [this, tr, hl, near, half]
                           {
                               if (hl) openCrossfade (*tr, hlA, hlB); else openCrossfade (*tr, near - half, near + half);
                           });
            }
            f.addItem ("(or drag the small squares at the take's top corners)", false, false, [] {});
            m.addSubMenu ("Fades", f, ! rec);
        }
        if (grouped (t) && groupTakes.size() > 1)
            m.addItem ("Line up the selected takes by waveform  (to the top one)", ! rec, false, [this] { if (onAlignTakes) onAlignTakes (groupTakes); });
        m.addSeparator();
        m.addItem ("Detect tempo and time signature...", ! rec, false, [this, t, tr] { if (onDetectTempo) onDetectTempo (tr, t); });
        {
            // divisions in beats (quarter notes)
            const std::pair<const char*, double> divs[] = { { "1/4 notes", 1.0 }, { "1/8 notes", 0.5 }, { "1/16 notes", 0.25 },
                                                            { "1/8 triplets", 1.0 / 3.0 }, { "1/16 triplets", 1.0 / 6.0 } };
            juce::PopupMenu q, gentle;
            for (auto& [name, d] : divs)
            {
                q.addItem (name, ! rec, false, [this, t, tr, d = d] { if (onQuantize) onQuantize (tr, t, d, 1.0); });
                gentle.addItem (name, ! rec, false, [this, t, tr, d = d] { if (onQuantize) onQuantize (tr, t, d, 0.6); });
            }
            q.addSeparator();
            q.addSubMenu ("Gently (60% of the way, keeps some feel)", gentle, ! rec);
            m.addSubMenu ("Quantize the hits to the grid", q, ! rec);
            if (grouped (t) && groupTakes.size() > 1)
            {
                juce::PopupMenu k, kg;
                for (auto& [name, d] : divs)
                {
                    k.addItem (name, ! rec, false, [this, d = d] { if (onQuantizeTogether) onQuantizeTogether (groupTakes, d, 1.0); });
                    kg.addItem (name, ! rec, false, [this, d = d] { if (onQuantizeTogether) onQuantizeTogether (groupTakes, d, 0.6); });
                }
                k.addSeparator();
                k.addSubMenu ("Gently (60% of the way, keeps some feel)", kg, ! rec);
                m.addSubMenu ("Quantize the selected takes together  (a drum kit on several mics)", k, ! rec);
            }
        }
        m.addSeparator();
        m.addItem ("Show the file", [f = t->file] { f.revealToUser(); });
        m.showMenuAsync (juce::PopupMenu::Options());
    }
};

// The bar under the reel: the whole tape from left to right, with the part on screen as a blue thumb. Drag the thumb to
// scroll, drag either end of it to zoom in or out (the other end stays put), double-click the bar to see the whole
// tape, click outside the thumb to jump there. The white line is the playhead and the green band the loop area.
class ReelZoomBar final : public juce::Component, public juce::SettableTooltipClient, private juce::Timer
{
public:
    static constexpr int kHeight = 25, kGrip = 9;   // a few pixels taller (Umberto, December 23)

    ReelZoomBar (ReelContent& c, juce::Viewport& v, TapeDeck& d) : content (c), viewport (v), deck (d) {}

    // seconds of tape the bar spans, and the part on screen
    double total() const { return std::max (1.0, (double) (content.getWidth() - ReelContent::kNames) / content.pps); }
    double viewW() const { return std::max (1.0, (double) (viewport.getMaximumVisibleWidth() - ReelContent::kNames)); }
    double leftSec() const { return (double) viewport.getViewPositionX() / content.pps; }
    double rightSec() const { return leftSec() + viewW() / content.pps; }

    void paint (juce::Graphics& g) override
    {
        auto r = getLocalBounds().toFloat();
        g.setColour (juce::Colour (0xff111214)); g.fillRect (r);
        const double T = dragging ? dragTotal : total();
        auto xOf = [&] (double s) { return (float) (s / T) * r.getWidth(); };
        auto& t = deck.transport;
        if (t.hasArea())
        {
            const double sr = std::max (1.0, t.sampleRate.load());
            g.setColour (juce::Colour (t.loopOn.load() ? 0x664fbf6a : 0x334fbf6a));
            g.fillRect (juce::Rectangle<float>::leftTopRightBottom (xOf ((double) t.loopStart.load() / sr), 0, xOf ((double) t.loopEnd.load() / sr), r.getHeight()));
        }
        auto thumb = thumbRect();
        g.setColour (juce::Colour (0xff3a7bd5).withAlpha (hover ? 0.95f : 0.8f));
        g.fillRoundedRectangle (thumb, 4.0f);
        g.setColour (juce::Colour (0xffcfe0f7));
        for (auto x : { thumb.getX() + 4.0f, thumb.getRight() - 6.0f })   // the zoom grips
            g.fillRect (juce::Rectangle<float> (x, thumb.getY() + 5, 2.0f, thumb.getHeight() - 10));
        const float ph = xOf ((double) t.position.load() / std::max (1.0, t.sampleRate.load()));
        g.setColour (deck.isRecording() ? juce::Colour (0xffff5b4f) : juce::Colour (0xffe8ebef));
        g.fillRect (ph - 0.75f, 0.0f, 1.5f, r.getHeight());
    }

    void mouseMove (const juce::MouseEvent& e) override
    {
        const auto z = zoneAt (e.position.x);
        setMouseCursor (z == Zone::left || z == Zone::right ? juce::MouseCursor::LeftRightResizeCursor
                        : z == Zone::thumb ? juce::MouseCursor::DraggingHandCursor : juce::MouseCursor::PointingHandCursor);
        const bool h = z != Zone::outside;
        if (h != hover) { hover = h; repaint(); }
    }
    void mouseExit (const juce::MouseEvent&) override { hover = false; repaint(); }

    void mouseDown (const juce::MouseEvent& e) override
    {
        zone = zoneAt (e.position.x);
        dragging = true; dragTotal = dragScale = total(); a0 = leftSec(); b0 = rightSec(); lastX = e.position.x; lastD = 0;
        if (zone == Zone::outside)   // centre the view on the click, then drag on from there
        {
            const double len = b0 - a0, at = secAt (e.position.x);
            show (at - len / 2, at + len / 2);
            a0 = leftSec(); b0 = rightSec(); zone = Zone::thumb;
        }
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        lastX = e.position.x;
        lastD = (double) e.getDistanceFromDragStartX() / std::max (1, getWidth()) * dragScale;
        apply();
        // held at (or past) the right end: keep the tape running out, faster the further past
        if ((zone == Zone::thumb || zone == Zone::right) && lastX >= (float) getWidth() - 8.0f) { if (! isTimerRunning()) startTimer (30); }
        else stopTimer();
    }

    void mouseUp (const juce::MouseEvent&) override
    {
        stopTimer(); dragging = false;
        content.reach = rightSec();   // zoomed back in: the extra tape folds away again
        content.updateSize (viewport.getMaximumVisibleWidth(), viewport.getMaximumVisibleHeight());
        repaint();
    }

    void mouseDoubleClick (const juce::MouseEvent&) override
    {
        // the whole tape: everything recorded plus a little room
        const double sr = std::max (1.0, deck.transport.sampleRate.load());
        const double end = std::max ({ 30.0, (double) deck.lastSample() / sr * 1.05, deck.seconds() * 1.05 });
        dragging = false;
        content.reach = 0;   // back to the tape that's actually used
        show (0.0, end);
    }

    // shows seconds a..b across the reel: the zoom follows from the length, the scroll from a
    void show (double a, double b)
    {
        a = std::max (0.0, a);
        if (b <= a) return;
        const double pps = std::clamp (viewW() / (b - a), 0.1, 2000.0);
        if (std::abs (pps - content.pps) > 1e-9) content.pps = pps;
        content.updateSize (viewport.getMaximumVisibleWidth(), viewport.getMaximumVisibleHeight());
        viewport.setViewPosition ((int) std::lround (a * content.pps), viewport.getViewPositionY());
        content.repaint();
        repaint();
    }

private:
    enum class Zone { outside, thumb, left, right };
    ReelContent& content;
    juce::Viewport& viewport;
    TapeDeck& deck;
    Zone zone = Zone::outside;
    bool hover = false, dragging = false;
    double dragTotal = 1, dragScale = 1, a0 = 0, b0 = 1, lastD = 0;
    float lastX = 0;
    static constexpr double kMaxReach = 6.0 * 3600.0;   // six hours of tape is as far as it goes

    void apply()
    {
        const double d = lastD, minLen = viewW() / 2000.0;   // the reel's closest zoom
        double a = a0, b = b0;
        switch (zone)
        {
            case Zone::thumb: a = a0 + d; b = b0 + d; break;
            case Zone::left:  a = std::min (a0 + d, b0 - minLen); break;
            case Zone::right: b = std::max (b0 + d, a0 + minLen); break;
            case Zone::outside: return;
        }
        if (b > kMaxReach) { if (zone == Zone::thumb) a -= b - kMaxReach; b = kMaxReach; }
        if (b > total()) content.reach = std::max (content.reach, b);
        show (a, b);
        dragTotal = std::max (dragTotal, b);   // the bar's own scale grows with the tape
    }

    void timerCallback() override
    {
        if (! dragging) { stopTimer(); return; }
        const double over = std::max (0.0f, lastX - ((float) getWidth() - 8.0f));
        const double step = (b0 - a0) * (0.02 + 0.004 * std::min (over, 200.0));   // 2% of the view per tick, up to ~80%
        if (zone == Zone::thumb) a0 += step;
        b0 += step;
        apply();
    }

    double secAt (float x) const { return (double) x / std::max (1, getWidth()) * (dragging ? dragTotal : total()); }

    juce::Rectangle<float> thumbRect() const
    {
        const double T = dragging ? dragTotal : total();
        const float w = (float) getWidth();
        float x0 = (float) (leftSec() / T) * w, x1 = (float) (rightSec() / T) * w;
        if (x1 - x0 < 18.0f) { const float c = (x0 + x1) / 2; x0 = c - 9; x1 = c + 9; }
        return juce::Rectangle<float>::leftTopRightBottom (std::max (0.0f, x0), 2.0f, std::min (w, x1), (float) getHeight() - 2.0f);
    }

    Zone zoneAt (float x) const
    {
        const auto t = thumbRect();
        if (x < t.getX() - 2 || x > t.getRight() + 2) return Zone::outside;
        if (x <= t.getX() + kGrip) return Zone::left;
        if (x >= t.getRight() - kGrip) return Zone::right;
        return Zone::thumb;
    }
};

class ReelView final : public juce::Component, private juce::Timer
{
public:
    explicit ReelView (TapeDeck& d) : deck (d), content (d), zoomBar (content, viewport, d)
    {
        setOpaque (true);
        viewport.setViewedComponent (&content, false);
        viewport.setScrollBarsShown (true, false, false, true);   // the zoom bar below does the horizontal scrolling
        addAndMakeVisible (viewport);
        zoomBar.setTooltip ("Drag the blue bar to scroll, drag its ends to zoom, double-click to see the whole tape, click elsewhere to jump");
        addAndMakeVisible (zoomBar);
        hint.setText ("Drag takes to move them, edges to trim, top corners for fades.  Double-click (or E): edit the waveform.  "
                      "S split, M mute, Delete remove, Ctrl D duplicate.  Ctrl + wheel or the blue bar's ends zoom.  Double-click a track name to rename it, click it and drag up or down to move the track.  Drag over empty space to select an area, Ctrl A for the whole track, Ctrl J joins the selected MIDI clips.  Drop WAV files onto a track, MIDI files onto an instrument lane.  "
                      "Double-click a MIDI clip to edit its notes; right-click a lane for a new clip.  "
                      "Top bar (RENDER): drag to set the render range, drag its flags to move its ends, I / O set them at the playhead, double-click to loop, right-click to bounce.", juce::dontSendNotification);
        hint.setColour (juce::Label::textColourId, juce::Colour (0xff8e959d));
        hint.setFont (juce::FontOptions (12.0f));
        addAndMakeVisible (hint);

        // the tape machine the reel plays through
        addChildComponent (face);
        machineLabel.setText ("MACHINE", juce::dontSendNotification);
        driveLabel.setText ("DRIVE", juce::dontSendNotification);
        for (auto* l : { &machineLabel, &driveLabel })
        {
            l->setFont (juce::FontOptions (10.0f, juce::Font::bold));
            l->setColour (juce::Label::textColourId, juce::Colour (0xffc9a27a));
            addAndMakeVisible (*l);
        }
        int id = 1;
        for (auto& m : tape::models()) machine.addItem (m.name, id++);
        machine.setSelectedId (deck.transport.machine.load() + 1, juce::dontSendNotification);
        machine.setWantsKeyboardFocus (false);   // so Ctrl+Z still reaches the undo after picking a machine
        machine.onChange = [this]
        {
            deck.transport.machine = machine.getSelectedId() - 1;
            showAbout();
            if (onMachineChanged) onMachineChanged();
        };
        addAndMakeVisible (machine);
        drive.setSliderStyle (juce::Slider::LinearHorizontal);
        drive.setTextBoxStyle (juce::Slider::TextBoxRight, false, 56, 18);
        drive.setRange (-12.0, 12.0, 0.1);
        drive.setTextValueSuffix (" dB");
        drive.setDoubleClickReturnValue (true, 0.0);
        drive.setValue (deck.transport.machineDrive.load(), juce::dontSendNotification);
        drive.setTooltip ("How hard the tape is driven: more saturation and rounder peaks (double-click for 0 dB)");
        drive.onValueChange = [this] { deck.transport.machineDrive = (float) drive.getValue(); };
        addAndMakeVisible (drive);
        about.setFont (juce::FontOptions (11.0f));
        about.setColour (juce::Label::textColourId, juce::Colour (0xff8e959d));
        addAndMakeVisible (about);
        showAbout();
        startTimerHz (30);
        setSize (1200, 520);
    }

    ReelContent& reel() { return content; }

    std::function<void()> onMachineChanged;   // the console recompiles (the tape's small delay is compensated)
    // after a session opens or an undo: show the machine the deck has
    void refreshMachine()
    {
        machine.setSelectedId (deck.transport.machine.load() + 1, juce::dontSendNotification);
        drive.setValue (deck.transport.machineDrive.load(), juce::dontSendNotification);
        showAbout();
    }

    void resized() override
    {
        auto r = getLocalBounds();
        const bool deco = face.isVisible();
        auto bar = r.removeFromTop (deco ? TapeFace::kHeight : 28);
        face.setBounds (bar);
        if (deco)
        {
            bar.removeFromLeft (TapeFace::kPlate);
            about.setBounds (bar.removeFromBottom (28).reduced (6, 3));
            bar = bar.withTrimmedTop (8).reduced (6, 2);
        }
        else bar = bar.reduced (6, 3);
        machineLabel.setBounds (bar.removeFromLeft (58));
        machine.setBounds (bar.removeFromLeft (170));
        bar.removeFromLeft (12);
        driveLabel.setBounds (bar.removeFromLeft (44));
        drive.setBounds (bar.removeFromLeft (190));
        bar.removeFromLeft (12);
        if (! deco) about.setBounds (bar);
        hint.setBounds (r.removeFromBottom (22).reduced (8, 0));
        zoomBar.setBounds (r.removeFromBottom (ReelZoomBar::kHeight).withTrimmedLeft (ReelContent::kNames).withTrimmedRight (viewport.getScrollBarThickness()));
        viewport.setBounds (r);
        content.updateSize (viewport.getMaximumVisibleWidth(), viewport.getMaximumVisibleHeight());
    }

    void paint (juce::Graphics& g) override { g.fillAll (juce::Colour (0xff17191c)); }

private:
    TapeDeck& deck;
    ReelContent content;
    juce::Viewport viewport;
    ReelZoomBar zoomBar;
    juce::Label hint, machineLabel, driveLabel, about;
    juce::ComboBox machine;
    juce::Slider drive;
    TapeFace face;

    void showAbout()
    {
        const int m = deck.transport.machine.load();
        const bool was = face.isVisible();
        face.show (m);
        const bool deco = face.isVisible();
        for (auto* l : { &machineLabel, &driveLabel }) l->setColour (juce::Label::textColourId, juce::Colour (deco ? TapeFace::kCream : 0xffc9a27a));
        about.setColour (juce::Label::textColourId, juce::Colour (deco ? TapeFace::kCream : 0xff8e959d));
        if (deco != was)
        {
            // cream, brass and ink on the enamel; the usual colours on the plain bar
            const std::initializer_list<std::pair<int, juce::uint32>> box { { juce::ComboBox::backgroundColourId, TapeFace::kCream }, { juce::ComboBox::textColourId, TapeFace::kInk },
                { juce::ComboBox::outlineColourId, TapeFace::kBrass }, { juce::ComboBox::arrowColourId, TapeFace::kInk } };
            const std::initializer_list<std::pair<int, juce::uint32>> fader { { juce::Slider::thumbColourId, TapeFace::kBrass }, { juce::Slider::trackColourId, TapeFace::kCream },
                { juce::Slider::backgroundColourId, TapeFace::kInk }, { juce::Slider::textBoxTextColourId, TapeFace::kInk },
                { juce::Slider::textBoxBackgroundColourId, TapeFace::kCream }, { juce::Slider::textBoxOutlineColourId, TapeFace::kBrass } };
            const auto dress = [deco] (juce::Component& c, const std::initializer_list<std::pair<int, juce::uint32>>& colours)
            {
                for (const auto& [id, colour] : colours)
                    if (deco) c.setColour (id, juce::Colour (colour)); else c.removeColour (id);
            };
            dress (machine, box);
            dress (drive, fader);
            drive.lookAndFeelChanged();      // the slider's number box takes its colours here
            resized();
        }
        about.setText (tape::models()[(size_t) std::clamp (m, 0, (int) tape::models().size() - 1)].about, juce::dontSendNotification);
        drive.setEnabled (m > 0);
    }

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
        zoomBar.repaint();
    }
};
