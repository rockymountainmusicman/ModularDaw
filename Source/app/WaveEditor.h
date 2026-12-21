#pragma once

// The waveform editor: one take of the reel, large, down to single samples. Click to put the playhead (the cursor)
// somewhere, drag to select. Split, Trim, Cut and Silence work on the cursor or the selection; Fade in and Fade out
// run from the take's ends to the cursor; Gain and Normalize set the take's own level. Every edit is made on the reel
// the usual way (the WAV file is never changed), so Ctrl Z takes it back, and the reel shows it at once.
// Reverse, Repair clicks and Smooth change the sound itself: the selection (or the whole take) is written to a new WAV
// beside the take's own and swapped in on the reel, so the original recording stays as it was and Ctrl Z still works.
// Find clicks marks the pops it hears, in red, before you repair them. Ctrl A selects the whole take.
// It follows the take you click on the reel while it is open.
#include <juce_audio_utils/juce_audio_utils.h>
#include "TapeDeck.h"
#include "StripView.h"
#include "WaveTools.h"
#include <map>

class WaveEditor final : public juce::Component, private juce::Timer
{
public:
    explicit WaveEditor (TapeDeck& d) : deck (d)
    {
        formats.registerBasicFormats();
        setLookAndFeel (&graphite::look());
        auto button = [this] (juce::TextButton& b, const juce::String& tip, std::function<void()> f)
        {
            b.setTooltip (tip);
            b.onClick = std::move (f);
            addAndMakeVisible (b);
        };
        button (splitB, "Split the take at the cursor (S). With a selection: at both of its ends", [this] { split(); });
        button (trimB, "Keep only the selection of this take", [this] { trimToSelection(); });
        button (cutB, "Take the selection out of the take (the rest stays where it is)  (Delete)", [this] { cutSelection (false); });
        button (silenceB, "Mute the selection (it is split off and muted, so it can be unmuted later)", [this] { cutSelection (true); });
        button (fadeInB, "Fade in from the start of the take to the cursor (or to the end of the selection)", [this] { fade (true); });
        button (fadeOutB, "Fade out from the cursor (or the start of the selection) to the end of the take", [this] { fade (false); });
        fadeInB.setTooltip ("Fade in from the start of the take to the cursor (or to the end of the selection). Right-click or Ctrl F for curves and crossfades");
        fadeOutB.setTooltip ("Fade out from the cursor (or the start of the selection) to the end of the take. Right-click or Ctrl F for curves and crossfades");
        fadeInB.addMouseListener (this, false);
        fadeOutB.addMouseListener (this, false);
        button (normB, "Set the take's gain (or the selection's) so its loudest peak is just under full scale, -0.3 dB  (Ctrl N)", [this] { normalize(); });
        button (reverseB, "Play the selection (or the whole take) backwards", [this] { reverseSelection(); });
        button (findB, "Look for pops and clicks in the selection (or the whole take) and mark them in red", [this] { findClicks(); });
        button (repairB, "Smooth out the pops and clicks in the selection (or the whole take)", [this] { repairClicks (1.0f); });
        button (smoothB, "A more sensitive pass: also smooths softer ticks and crackle in the selection (or the whole take)", [this] { repairClicks (2.5f); });
        button (rangeB, "Make the selection the render range (for loop and bounce)", [this] { selectionToRange(); });
        button (playB, "Play from the start of the selection (or the cursor)", [this] { playSelection(); });
        button (fitB, "See the whole take", [this] { zoomToTake(); });
        button (loopB, "Loop the selection (or the render range): it plays over and over until you press Loop again", [this] { toggleLoop(); });
        button (soloB, "Hear only this track (the console's SOLO for it)", [this] { if (track != nullptr && onSolo) onSolo (track); repaint(); });
        button (zoomOutB, "Zoom out  (-)", [this] { zoomBy (1.6); });
        button (zoomInB, "Zoom in  (+), all the way down to single samples", [this] { zoomBy (1.0 / 1.6); });
        button (samplesB, "Zoom right in on the cursor: every sample a dot", [this] { zoomToSamples(); });
        loopB.setClickingTogglesState (false);
        soloB.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xfff2cf4a));
        soloB.setColour (juce::TextButton::textColourOnId, juce::Colours::black);
        loopB.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xff3fb8d9));
        loopB.setColour (juce::TextButton::textColourOnId, juce::Colours::black);
        button (zoomSelB, "Zoom in on the selection", [this] { zoomToSelection(); });
        gain.setSliderStyle (juce::Slider::LinearHorizontal);
        gain.setTextBoxStyle (juce::Slider::TextBoxRight, false, 62, 20);
        gain.setRange (-24.0, 12.0, 0.1);
        gain.setTextValueSuffix (" dB");
        gain.setDoubleClickReturnValue (true, 0.0);
        gain.setTooltip ("The take's own gain (double-click for 0 dB)");
        gain.onDragEnd = [this] { applyGain ((float) gain.getValue()); };
        gain.onValueChange = [this] { if (! gain.isMouseButtonDown()) applyGain ((float) gain.getValue()); };
        addAndMakeVisible (gain);
        gainLabel.setText ("GAIN", juce::dontSendNotification);
        gainLabel.setFont (juce::FontOptions (11.0f, juce::Font::bold));
        gainLabel.setColour (juce::Label::textColourId, juce::Colour (0xffa9b0b8));
        addAndMakeVisible (gainLabel);
        setWantsKeyboardFocus (true);
        startTimerHz (30);
    }
    ~WaveEditor() override { setLookAndFeel (nullptr); }

    // shows a take (the view fits it, the selection goes)
    void show (TapeTrack* tr, const Take* t)
    {
        if (tr == nullptr || t == nullptr || TapeDeck::indexOf (*tr, t) < 0) return;
        const bool sameTake = tr == track && t == take;
        track = tr; take = t;
        remember();
        if (! sameTake) { selA = selB = -1; clicks.clear(); note.clear(); zoomToTake(); }
        openFile();
        syncGain();
        dirty = true; repaint();
    }

    std::function<void (const juce::String&)> onTitle;   // the window shows the take's name

    void paint (juce::Graphics& g) override
    {
        g.fillAll (juce::Colour (0xff15171a));
        g.setColour (juce::Colour (0xff23262a)); g.fillRect (getLocalBounds().removeFromTop (kBar));
        auto w = waveArea();
        if (take == nullptr || ! valid())
        {
            g.setColour (juce::Colour (0xff8e959d)); g.setFont (14.0f);
            g.drawText ("Double-click a take on the reel (or select it and press E) to edit its waveform", w, juce::Justification::centred);
            return;
        }
        if (dirty || cache.getWidth() != w.getWidth() || cache.getHeight() != w.getHeight()) drawWave();
        g.drawImageAt (cache, w.getX(), w.getY());
        // the selection
        if (selA >= 0 && selB > selA)
        {
            const float x0 = xOf (selA), x1 = xOf (selB);
            g.setColour (juce::Colour (0x38b8dcff)); g.fillRect (x0, (float) w.getY(), x1 - x0, (float) w.getHeight());
            g.setColour (juce::Colour (0xff3a7bd5)); g.drawVerticalLine ((int) x0, (float) w.getY(), (float) w.getBottom()); g.drawVerticalLine ((int) x1, (float) w.getY(), (float) w.getBottom());
        }
        // the clicks Find clicks marked
        if (! clicks.empty())
        {
            g.setColour (juce::Colour (0xffe0473a));
            for (auto c : clicks)
            {
                const float x = xOf (c);
                if (x < (float) w.getX() || x > (float) w.getRight()) continue;
                g.drawVerticalLine ((int) x, (float) w.getY(), (float) w.getBottom());
                juce::Path tri; tri.addTriangle (x - 4, (float) w.getY(), x + 4, (float) w.getY(), x, (float) w.getY() + 7);
                g.fillPath (tri);
            }
        }
        if (note.isNotEmpty())
        {
            g.setColour (juce::Colour (0xffe8c547)); g.setFont (juce::FontOptions (11.0f, juce::Font::bold));
            g.drawText (note, w.withHeight (16).withTrimmedRight (8).translated (0, 2), juce::Justification::centredRight, true);
        }
        // the render range, as on the reel
        auto& tp = deck.transport;
        if (tp.hasArea())
        {
            g.setColour (juce::Colour (0xc0e8c547));
            const float dash[] = { 4.0f, 3.0f };
            for (auto s : { tp.loopStart.load(), tp.loopEnd.load() })
            {
                const float x = xOf (s);
                if (x >= (float) w.getX() && x <= (float) w.getRight()) g.drawDashedLine ({ x, (float) w.getY(), x, (float) w.getBottom() }, dash, 2, 1.0f);
            }
        }
        // ruler
        auto ruler = juce::Rectangle<int> (w.getX(), kBar, w.getWidth(), kRuler);
        g.setColour (juce::Colour (0xff2a2d31)); g.fillRect (ruler);
        g.setColour (juce::Colour (0xff8e959d)); g.setFont (juce::FontOptions (10.5f));
        const double sr = rate(), secs = (double) (v1 - v0) / sr;
        const double steps[] = { 0.001, 0.002, 0.005, 0.01, 0.02, 0.05, 0.1, 0.2, 0.5, 1, 2, 5, 10, 30, 60 };
        double step = 60;
        for (double st : steps) if (secs / st <= (double) w.getWidth() / 70.0) { step = st; break; }
        for (double s = std::ceil ((double) v0 / sr / step) * step; s * sr < (double) v1; s += step)
        {
            const float x = xOf ((int64_t) std::llround (s * sr));
            g.drawVerticalLine ((int) x, (float) (kBar + kRuler - 6), (float) (kBar + kRuler));
            const int m = (int) (s / 60.0);
            if (x + 70.0f > (float) (w.getRight() - 160)) continue;   // leave room for the zoom readout
            g.drawText (juce::String (m) + ":" + juce::String (s - m * 60.0, step < 0.01 ? 3 : step < 1 ? 2 : 0).paddedLeft ('0', step < 1 ? (step < 0.01 ? 6 : 5) : 2),
                        (int) x + 3, kBar + 2, 80, 14, juce::Justification::left);
        }
        // playhead / cursor
        const float ph = xOf (deck.transport.position.load());
        if (ph >= (float) w.getX() && ph <= (float) w.getRight())
        {
            g.setColour (juce::Colour (0xffe8ebef)); g.drawLine (ph, (float) kBar, ph, (float) w.getBottom(), 1.4f);
        }
        // the zoom
        g.setColour (juce::Colour (0xff6f767e)); g.setFont (juce::FontOptions (10.0f));
        const double spp = (double) (v1 - v0) / std::max (1, w.getWidth());
        g.drawText (spp < 1 ? juce::String (1.0 / spp, 1) + " px per sample" : juce::String (spp, spp < 10 ? 1 : 0) + " samples per px",
                    ruler.removeFromRight (160).reduced (4, 0), juce::Justification::centredRight);
    }

    void resized() override
    {
        auto bar = getLocalBounds().removeFromTop (kBar / 2 + 2).reduced (6, 3);
        auto put = [&bar] (juce::Component& c, int wd) { c.setBounds (bar.removeFromLeft (wd)); bar.removeFromLeft (4); };
        put (splitB, 56); put (trimB, 60); put (cutB, 48); put (silenceB, 64);
        bar.removeFromLeft (8);
        put (fadeInB, 64); put (fadeOutB, 70);
        bar.removeFromLeft (8);
        put (gainLabel, 40); put (gain, 150); put (normB, 80);
        bar.removeFromLeft (8);
        put (reverseB, 66); put (findB, 80); put (repairB, 96); put (smoothB, 62);
        bar.removeFromLeft (8);
        // second row: listening and the view
        bar = getLocalBounds().removeFromTop (kBar).withTrimmedTop (kBar / 2 - 2).reduced (6, 3);
        put (playB, 56); put (loopB, 56); put (soloB, 56);
        bar.removeFromLeft (8);
        put (rangeB, 108);
        bar.removeFromLeft (8);
        put (fitB, 90); put (zoomSelB, 110);
        put (zoomOutB, 30); put (zoomInB, 30); put (samplesB, 76);
        dirty = true;
    }

    // ---- mouse: click puts the cursor, drag selects, wheel zooms (Shift wheel scrolls), double-click selects the take
    void mouseDown (const juce::MouseEvent& e) override
    {
        if (e.eventComponent == &fadeInB || e.eventComponent == &fadeOutB)   // right-click on a fade button: the fade menu
        {
            if (e.mods.isPopupMenu()) showFadeMenu (*e.eventComponent);
            return;
        }
        grabKeyboardFocus();
        if (take == nullptr || ! valid() || e.y < kBar) return;
        const int64_t p = sampleAt ((float) e.x);
        if (p < take->start || p >= take->end())   // a click on another piece of the track: edit that one
            for (auto& o : track->takes->takes)
                if (o.get() != take && p >= o->start && p < o->end())
                {
                    take = o.get(); remember(); openFile(); syncGain();
                    selA = selB = -1; dirty = true;
                    break;
                }
        if (e.mods.isShiftDown() && selA >= 0) { extend = true; anchor = std::abs (p - selA) < std::abs (p - selB) ? selB : selA; }
        else { extend = false; anchor = p; selA = selB = -1; }
        deck.locate (std::clamp (p, (int64_t) 0, std::numeric_limits<int64_t>::max()));
        repaint();
    }
    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (e.eventComponent != this) return;
        if (take == nullptr || ! valid() || e.mouseDownPosition.y < (float) kBar) return;
        const int64_t p = sampleAt ((float) e.x);
        selA = std::max<int64_t> (take->start, std::min (anchor, p));
        selB = std::min<int64_t> (take->end(), std::max (anchor, p));
        if (selB - selA < 2) selA = selB = -1;
        // past the edges: scroll along
        const auto w = waveArea();
        if (e.x > w.getRight()) scrollBy ((double) (v1 - v0) * 0.04);
        if (e.x < w.getX()) scrollBy (-(double) (v1 - v0) * 0.04);
        repaint();
    }
    void mouseDoubleClick (const juce::MouseEvent& e) override
    {
        if (e.eventComponent != this) return;
        if (take == nullptr || ! valid() || e.y < kBar) return;
        selA = take->start; selB = take->end();
        repaint();
    }
    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override
    {
        if (take == nullptr || ! valid()) return;
        if (e.mods.isShiftDown() || std::abs (w.deltaX) > std::abs (w.deltaY))
        {
            scrollBy (-(double) (v1 - v0) * (double) (std::abs (w.deltaX) > 0 ? w.deltaX : w.deltaY) * 0.5);
            return;
        }
        const double f = w.deltaY > 0 ? 0.8 : 1.25;
        const int64_t at = sampleAt ((float) e.x);
        const double span = std::clamp ((double) (v1 - v0) * f, 8.0, rate() * 3600.0);
        const double k = (double) (at - v0) / (double) std::max<int64_t> (1, v1 - v0);
        setView ((int64_t) std::llround ((double) at - span * k), (int64_t) std::llround ((double) at + span * (1.0 - k)));
    }

    bool keyPressed (const juce::KeyPress& k) override
    {
        if (k == juce::KeyPress::deleteKey || k == juce::KeyPress::backspaceKey) { cutSelection (false); return true; }
        if (k == juce::KeyPress ('a', juce::ModifierKeys::commandModifier, 0)) { selectAll(); return true; }
        if (k == juce::KeyPress ('n', juce::ModifierKeys::commandModifier, 0)) { normalize(); return true; }
        if (k == juce::KeyPress ('f', juce::ModifierKeys::commandModifier, 0)) { showFadeMenu (fadeInB); return true; }
        const auto c = k.getTextCharacter();
        if (! k.getModifiers().isAnyModifierKeyDown())
        {
            if (c == 's' || c == 'S') { split(); return true; }
            if (c == 'f' || c == 'F') { zoomToTake(); return true; }
            if (c == 'z' || c == 'Z') { zoomToSelection(); return true; }
            if (c == '+' || c == '=') { zoomBy (1.0 / 1.6); return true; }
            if (c == '-' || c == '_') { zoomBy (1.6); return true; }
            if (c == 'l' || c == 'L') { toggleLoop(); return true; }
        }
        if (k == juce::KeyPress::spaceKey) { if (deck.isRolling()) deck.stop(); else deck.play(); return true; }
        return onKey != nullptr && onKey (k);
    }
    std::function<bool (const juce::KeyPress&)> onKey;   // undo and the app's keys
    std::function<void (TapeTrack*)> onSolo;             // the console solos the take's track
    std::function<bool (TapeTrack*)> isSoloed;

    // tests and the window
    const Take* current() const { return valid() ? take : nullptr; }
    void select (int64_t a, int64_t b) { selA = a; selB = b; repaint(); }
    void split() { edit ([this] { doSplit(); }); }
    void trimToSelection() { edit ([this] { if (hasSel()) deck.trim (*track, take, selA, selB); }); }
    void cutSelection (bool silence) { edit ([this, silence] { doCut (silence); }); }
    void fade (bool in) { edit ([this, in] { doFade (in, -1); }); }
    void normalize() { edit ([this] { doNormalize(); }); }
    void selectAll() { if (valid()) { selA = take->start; selB = take->end(); repaint(); } }
    void reverseSelection()
    {
        processAudio ("reversed", [] (juce::AudioBuffer<float>& b, double sr)
        {
            wavetools::reverse (b);
            wavetools::edgeFades (b, std::max (8, (int) (sr * 0.002)));   // no step where it meets the rest
            return true;
        });
    }
    void findClicks()
    {
        clicks.clear();
        if (! valid()) return;
        const auto [a, b] = range();
        juce::AudioBuffer<float> buf;
        double sr = 0;
        if (! readRange (a, b, buf, sr)) return;
        for (int i : wavetools::findClicks (buf, sr, 1.0f)) clicks.push_back (a + i);
        note = clicks.empty() ? juce::String ("No clicks found") : juce::String ((int) clicks.size()) + (clicks.size() == 1 ? " click found" : " clicks found") + " - Repair clicks smooths them";
        repaint();
    }
    void repairClicks (float sensitivity)
    {
        int fixed = 0;
        const bool done = processAudio (sensitivity > 1.5f ? "smoothed" : "declicked", [&fixed, sensitivity] (juce::AudioBuffer<float>& b, double sr)
        {
            auto found = wavetools::findClicks (b, sr, sensitivity);
            if (found.empty()) return false;
            wavetools::repairClicks (b, found, sr);
            fixed = (int) found.size();
            return true;
        });
        clicks.clear();
        note = done ? juce::String (fixed) + (fixed == 1 ? " click smoothed" : " clicks smoothed") : juce::String ("Nothing to smooth");
        repaint();
    }
    const std::vector<int64_t>& foundClicks() const { return clicks; }

    // Ctrl F: fades with a choice of curve, the curve of a fade already there, and crossfades where pieces meet
    void showFadeMenu (juce::Component& at)
    {
        if (! valid()) return;
        juce::PopupMenu in, out, inCurve, outCurve, cross;
        for (int c = 0; c < Take::kCurves; ++c)
        {
            in.addItem (Take::curveName (c), [this, c] { edit ([this, c] { doFade (true, c); }); });
            out.addItem (Take::curveName (c), [this, c] { edit ([this, c] { doFade (false, c); }); });
            inCurve.addItem (Take::curveName (c), take->fadeIn > 0, take->fadeInCurve == c,
                             [this, c] { edit ([this, c] { deck.setFades (*track, take, take->fadeIn, take->fadeOut, c, -1); }); });
            outCurve.addItem (Take::curveName (c), take->fadeOut > 0, take->fadeOutCurve == c,
                              [this, c] { edit ([this, c] { deck.setFades (*track, take, take->fadeIn, take->fadeOut, -1, c); }); });
        }
        const auto [left, right] = joinNear (hasSel() ? (selA + selB) / 2 : deck.transport.position.load());
        const juce::String len = hasSel() ? juce::String ((double) (selB - selA) / rate() * 1000.0, 0) + " ms (the selection)" : juce::String ("20 ms");
        for (int c : { 0, 1, 2, 3, 4 })
            cross.addItem (Take::curveName (c), left != nullptr, false, [this, c] { crossfadeAtJoin (c); });
        juce::PopupMenu m;
        m.addSectionHeader ("Fades");
        m.addSubMenu ("Fade in to the cursor", in);
        m.addSubMenu ("Fade out from the cursor", out);
        m.addSubMenu ("Curve of the fade in", inCurve, take->fadeIn > 0);
        m.addSubMenu ("Curve of the fade out", outCurve, take->fadeOut > 0);
        m.addItem ("Remove both fades", take->fadeIn > 0 || take->fadeOut > 0, false, [this] { edit ([this] { deck.setFades (*track, take, 0, 0); }); });
        m.addSeparator();
        m.addSubMenu ("Crossfade where two pieces meet, " + len, cross, left != nullptr);
        if (left == nullptr) m.addItem ("(put the cursor or a selection on a join between two pieces to crossfade it)", false, false, [] {});
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&at));
    }

    // two pieces of the track that meet (end to start, within 2 ms) nearest to `at`, within 250 ms of it
    std::pair<const Take*, const Take*> joinNear (int64_t at) const
    {
        if (track == nullptr) return { nullptr, nullptr };
        const Take* l = nullptr; const Take* r = nullptr;
        int64_t best = (int64_t) (rate() * 0.25);
        const int64_t tol = (int64_t) (rate() * 0.002);
        for (auto& a : track->takes->takes)
            for (auto& b : track->takes->takes)
                if (a != b && std::abs (a->end() - b->start) <= tol && b->start > a->start)
                    if (const int64_t d = std::abs (b->start - at); d < best) { best = d; l = a.get(); r = b.get(); }
        return { l, r };
    }
    void crossfadeAtJoin (int curve)
    {
        if (! valid()) return;
        const auto [l, r] = joinNear (hasSel() ? (selA + selB) / 2 : deck.transport.position.load());
        if (l == nullptr) return;
        const int64_t len = hasSel() ? selB - selA : (int64_t) (rate() * 0.02);
        const int64_t at = r->start;
        const auto f = r->file;
        const int64_t made = deck.crossfade (*track, l, r, len, curve);
        file = f; refind (at); selA = selB = -1;
        note = made > 0 ? "Crossfade of " + juce::String ((double) made / rate() * 1000.0, 1) + " ms" : juce::String ("No recording to spare at that join for a crossfade");
        repaint();
    }

private:
    static constexpr int kBar = 62, kRuler = 18;   // two rows of buttons: editing on top, listening and view below
    TapeDeck& deck;
    TapeTrack* track = nullptr;
    const Take* take = nullptr;
    juce::File file;
    int64_t lastStart = 0, lastEnd = 0;   // where the take was, to find it again after an edit or an undo replaced it
    int64_t v0 = 0, v1 = 48000;           // the view, in tape samples
    int64_t selA = -1, selB = -1, anchor = 0;
    bool extend = false, dirty = true;
    juce::AudioFormatManager formats;
    juce::AudioThumbnailCache thumbCache { 4 };
    // every recording on the track, opened once: its overview and a reader for close-ups
    struct Source { std::unique_ptr<juce::AudioThumbnail> thumb; std::unique_ptr<juce::AudioFormatReader> reader; };
    std::map<juce::String, Source> sources;
    juce::AudioThumbnail* thumb = nullptr;      // the take being edited's
    juce::AudioFormatReader* reader = nullptr;
    Source& sourceFor (const juce::File& f)
    {
        auto& src = sources[f.getFullPathName()];
        if (src.thumb == nullptr)
        {
            src.thumb = std::make_unique<juce::AudioThumbnail> (128, formats, thumbCache);
            src.thumb->setSource (new juce::FileInputSource (f));
            src.reader.reset (formats.createReaderFor (f));
        }
        return src;
    }
    juce::Image cache;
    juce::TextButton splitB { "Split" }, trimB { "Trim" }, cutB { "Cut" }, silenceB { "Silence" }, fadeInB { "Fade in" },
                     fadeOutB { "Fade out" }, normB { "Normalize" }, rangeB { "Set render range" }, playB { "Play" },
                     fitB { "Whole take" }, zoomSelB { "Zoom selection" }, reverseB { "Reverse" }, findB { "Find clicks" },
                     repairB { "Repair clicks" }, smoothB { "Smooth" }, loopB { "Loop" }, soloB { "Solo" }, zoomOutB { "-" },
                     zoomInB { "+" }, samplesB { "Samples" };
    std::vector<int64_t> clicks;   // found by Find clicks, on the tape's timeline
    juce::String note;             // what the last tool did
    juce::Slider gain;
    juce::Label gainLabel;

    double rate() const { return std::max (8000.0, deck.transport.sampleRate.load()); }
    juce::Rectangle<int> waveArea() const { return getLocalBounds().withTrimmedTop (kBar + kRuler).reduced (0, 2); }
    float xOf (int64_t s) const { const auto w = waveArea(); return (float) w.getX() + (float) ((double) (s - v0) / (double) std::max<int64_t> (1, v1 - v0) * w.getWidth()); }
    int64_t sampleAt (float x) const { const auto w = waveArea(); return v0 + (int64_t) std::llround ((double) (x - (float) w.getX()) / std::max (1, w.getWidth()) * (double) (v1 - v0)); }
    bool hasSel() const { return selA >= 0 && selB > selA + 1; }

    // the track and the take are still there (an undo, a removed track or an edit elsewhere can take them away)
    bool valid() const
    {
        if (track == nullptr || take == nullptr) return false;
        bool found = false;
        for (auto& r : deck.trackList()) found |= r.track == track;
        return found && TapeDeck::indexOf (*track, take) >= 0;
    }
    void remember() { if (take != nullptr) { lastStart = take->start; lastEnd = take->end(); file = take->file; } }

    // after an edit: the piece of the same recording at `at` (or the nearest one) is the take now
    void refind (int64_t at)
    {
        bool trackThere = false;
        for (auto& r : deck.trackList()) trackThere |= r.track == track;
        if (! trackThere) { track = nullptr; take = nullptr; return; }
        const Take* best = nullptr; int64_t bestD = std::numeric_limits<int64_t>::max();
        for (auto& t : track->takes->takes)
        {
            if (t->file != file) continue;
            const int64_t d = at < t->start ? t->start - at : at >= t->end() ? at - t->end() + 1 : 0;
            if (d < bestD) { bestD = d; best = t.get(); }
        }
        take = best;
        if (take != nullptr) { remember(); syncGain(); }
        dirty = true;
    }

    template <class F> void edit (F&& f)
    {
        if (! valid() || deck.isRecording()) return;
        const int64_t at = hasSel() ? selA : deck.transport.position.load();
        f();
        refind (at);
        repaint();
    }

    void doSplit()
    {
        if (hasSel())
        {
            deck.split (*track, take, selB);
            refind (selA);
            if (take != nullptr) deck.split (*track, take, selA);
            return;
        }
        deck.split (*track, take, deck.transport.position.load());
    }

    void doCut (bool silence)
    {
        if (! hasSel()) return;
        const int64_t a = selA, b = selB;
        deck.split (*track, take, b);
        refind (a);
        if (take == nullptr) return;
        deck.split (*track, take, a);
        refind (a);
        if (take == nullptr || take->start < a - 64 || take->end() > b + 64) return;   // nothing left between the cuts
        if (silence) { if (! take->muted.load()) deck.toggleMute (*const_cast<Take*> (take)); }
        else deck.removeTake (*track, take);
        selA = selB = -1;
    }

    void doFade (bool in, int curve)
    {
        const int64_t cur = deck.transport.position.load();
        if (in)
        {
            const int64_t to = hasSel() ? selB : cur;
            deck.setFades (*track, take, std::max<int64_t> (0, to - take->start), take->fadeOut, curve, -1);
        }
        else
        {
            const int64_t from = hasSel() ? selA : cur;
            deck.setFades (*track, take, take->fadeIn, std::max<int64_t> (0, take->end() - from), -1, curve);
        }
    }

    // the loudest sample of the take's part of its file, every channel
    float peakOfTake()
    {
        std::unique_ptr<juce::AudioFormatReader> rd (formats.createReaderFor (take->file));
        if (rd == nullptr) return 0;
        const int ch = (int) std::max (1u, rd->numChannels), block = 1 << 16;
        juce::AudioBuffer<float> b (ch, block);
        float peak = 0;
        for (int64_t at = 0; at < take->length; at += block)
        {
            const int n = (int) std::min<int64_t> (block, take->length - at);
            rd->read (&b, 0, n, take->offset + at, true, true);
            for (int c = 0; c < ch; ++c) peak = std::max (peak, b.getMagnitude (c, 0, n));
        }
        return peak;
    }
    void doNormalize()
    {
        if (hasSel())   // just the selection: it becomes its own piece, with its own gain
        {
            const int64_t a = std::max (selA, take->start), b = std::min (selB, take->end());
            deck.split (*track, take, b);
            refind (a);
            if (take == nullptr) return;
            deck.split (*track, take, a);
            refind (a);
            if (take == nullptr) return;
        }
        const float peak = peakOfTake();
        if (peak <= 1e-6f) return;
        deck.setGain (*track, take, juce::Decibels::decibelsToGain (-0.3f) / peak);
    }
    void applyGain (float db)
    {
        if (! valid()) return;
        const float g = juce::Decibels::decibelsToGain (db, -100.0f);
        if (std::abs (g - take->gain) < 1e-5f) return;
        edit ([this, g] { deck.setGain (*track, take, g); });
    }
    void syncGain()
    {
        if (take != nullptr && ! gain.isMouseButtonDown())
            gain.setValue (juce::Decibels::gainToDecibels (take->gain, -24.0f), juce::dontSendNotification);
    }

    // the part the tools work on: the selection, or the whole take
    std::pair<int64_t, int64_t> range() const
    {
        if (hasSel()) return { std::max (selA, take->start), std::min (selB, take->end()) };
        return { take->start, take->end() };
    }
    bool readRange (int64_t a, int64_t b, juce::AudioBuffer<float>& buf, double& sr)
    {
        std::unique_ptr<juce::AudioFormatReader> rd (formats.createReaderFor (take->file));
        if (rd == nullptr || b - a < 4) return false;
        const int n = (int) std::min<int64_t> (b - a, 1 << 28);
        buf.setSize ((int) std::max (1u, rd->numChannels), n);
        rd->read (&buf, 0, n, take->offset + (a - take->start), true, true);
        sr = rd->sampleRate > 0 ? rd->sampleRate : rate();
        return true;
    }

    // the range through fn, written to a new WAV beside the take's and put on the reel in its place (one undo step)
    template <class F> bool processAudio (const juce::String& what, F&& fn)
    {
        if (! valid() || deck.isRecording()) return false;
        const auto [a, b] = range();
        juce::AudioBuffer<float> buf;
        double sr = 0;
        if (! readRange (a, b, buf, sr)) return false;
        if (! fn (buf, sr)) return false;
        int bits = 24;
        if (std::unique_ptr<juce::AudioFormatReader> rd { formats.createReaderFor (take->file) }; rd != nullptr && (rd->bitsPerSample == 16 || rd->bitsPerSample == 32))
            bits = (int) rd->bitsPerSample;
        const auto out = take->file.getParentDirectory().getNonexistentChildFile (take->file.getFileNameWithoutExtension() + " " + what, ".wav", true);
        {
            juce::WavAudioFormat wav;
            auto os = std::make_unique<juce::FileOutputStream> (out);
            if (! os->openedOk()) return false;
            std::unique_ptr<juce::AudioFormatWriter> w (wav.createWriterFor (os.get(), sr, (unsigned int) buf.getNumChannels(), bits, {}, 0));
            if (w == nullptr) return false;
            os.release();
            w->writeFromAudioSampleBuffer (buf, 0, buf.getNumSamples());
        }
        auto fresh = deck.restoreTake (out, a, 0, buf.getNumSamples(), 0, 0, false);
        if (fresh == nullptr) return false;
        fresh->gain = take->gain;
        fresh->muted = take->muted.load();
        if (a == take->start && b == take->end()) { fresh->fadeIn = take->fadeIn; fresh->fadeOut = take->fadeOut; }
        else
        {
            deck.split (*track, take, b);
            refind (a);
            if (take == nullptr) return false;
            deck.split (*track, take, a);
            refind (a);
            if (take == nullptr) return false;
        }
        deck.replaceTake (*track, take, { fresh });
        file = out;
        refind (a);
        if (take != nullptr) openFile();
        dirty = true;
        repaint();
        return true;
    }

    void selectionToRange()
    {
        if (! hasSel()) return;
        auto& t = deck.transport;
        t.loopEnd = selB; t.loopStart = selA;
        repaint();
    }
    void playSelection()
    {
        deck.locate (hasSel() ? selA : deck.transport.position.load());
        deck.play();
    }

    void toggleLoop()
    {
        auto& t = deck.transport;
        if (t.loopOn.load() && deck.isRolling()) { t.loopOn = false; deck.stop(); repaint(); return; }
        if (hasSel()) { t.loopStart = selA; t.loopEnd = selB; }
        if (! t.hasArea()) return;
        t.loopOn = true;
        deck.locate (t.loopStart.load());
        deck.play();
        repaint();
    }
    void zoomBy (double f)
    {
        const int64_t at = deck.transport.position.load();
        const bool cursorInView = at >= v0 && at <= v1;
        const double span = std::clamp ((double) (v1 - v0) * f, 8.0, rate() * 3600.0);
        const double centre = cursorInView ? (double) at : (double) (v0 + v1) * 0.5;
        const double k = cursorInView ? (double) (at - v0) / (double) std::max<int64_t> (1, v1 - v0) : 0.5;
        setView ((int64_t) std::llround (centre - span * k), (int64_t) std::llround (centre + span * (1.0 - k)));
    }
    void zoomToSamples()
    {
        const int64_t at = hasSel() ? selA : deck.transport.position.load();
        const int64_t span = std::max<int64_t> (8, waveArea().getWidth() / 14);   // about 14 pixels per sample
        setView (at - span / 2, at + span / 2);
    }

    void zoomToTake()
    {
        if (take == nullptr) return;
        const int64_t pad = std::max<int64_t> (32, take->length / 40);
        setView (take->start - pad, take->end() + pad);
    }
    void zoomToSelection() { if (hasSel()) { const int64_t pad = std::max<int64_t> (8, (selB - selA) / 20); setView (selA - pad, selB + pad); } }
    void scrollBy (double samples) { setView (v0 + (int64_t) samples, v1 + (int64_t) samples); }
    void setView (int64_t a, int64_t b)
    {
        if (b - a < 8) b = a + 8;
        if (a < 0) { b -= a; a = 0; }
        v0 = a; v1 = b;
        dirty = true;
        repaint();
    }

    void openFile()
    {
        if (take == nullptr) return;
        auto& src = sourceFor (take->file);
        thumbFile = take->file; thumb = src.thumb.get(); reader = src.reader.get();
        if (onTitle) onTitle (take->file.getFileNameWithoutExtension());
    }
    juce::File thumbFile;

    // one piece of a recording: its block and its waveform (the take being edited bright, the others dim)
    void drawPiece (juce::Graphics& g, const Take& t, bool focus)
    {
        const auto w = waveArea();
        auto& src = sourceFor (t.file);
        auto* th = src.thumb.get();
        auto* rd = src.reader.get();
        const int chans = std::max (1, rd != nullptr ? (int) rd->numChannels : th->getNumChannels());
        const double sr = rate();
        auto local = [&] (int64_t s) { return (float) ((double) (s - v0) / (double) std::max<int64_t> (1, v1 - v0) * w.getWidth()); };
        const float tx0 = std::max (0.0f, local (t.start)), tx1 = std::min ((float) w.getWidth(), local (t.end()));
        if (tx1 <= tx0) return;
        const bool muted = t.muted.load();
        g.setColour (muted ? juce::Colour (0xff2a2c30) : focus ? juce::Colour (0xff1f3550) : juce::Colour (0xff23303d));
        g.fillRect (tx0, 0.0f, tx1 - tx0, (float) w.getHeight());
        if (! focus) { g.setColour (juce::Colour (0xff3a4552)); g.drawRect (tx0, 0.0f, tx1 - tx0, (float) w.getHeight(), 1.0f); }
        const float laneH = (float) w.getHeight() / (float) chans;
        const juce::Colour wave = muted ? juce::Colour (0xff6f767e) : focus ? juce::Colour (0xff7fb6ff) : juce::Colour (0xff56708e);
        const double spp = (double) (v1 - v0) / std::max (1, w.getWidth());
        const int64_t s0 = std::max (t.start, v0), s1 = std::min (t.end(), v1);
        const int64_t f0 = t.offset + (s0 - t.start), f1 = t.offset + (s1 - t.start);
        const float k = t.gain;
        for (int c = 0; c < chans; ++c)
        {
            auto lane = juce::Rectangle<float> (tx0, laneH * (float) c, tx1 - tx0, laneH).reduced (0, 3);
            g.setColour (juce::Colour (0x30ffffff)); g.drawHorizontalLine ((int) lane.getCentreY(), tx0, tx1);
            g.setColour (wave);
            if (spp >= 128.0 || rd == nullptr)
                th->drawChannel (g, lane.toNearestInt(), (double) f0 / sr, (double) f1 / sr, c, k);
            else
            {
                // close up: the samples themselves
                const int n = (int) std::min<int64_t> (f1 - f0, 1 << 22);
                if (n <= 0) continue;
                juce::AudioBuffer<float> b ((int) rd->numChannels, n);
                rd->read (&b, 0, n, f0, true, true);
                const float* x = b.getReadPointer (std::min (c, b.getNumChannels() - 1));
                const float mid = lane.getCentreY(), half = lane.getHeight() * 0.5f;
                if (spp < 1.5)
                {
                    juce::Path p;
                    for (int i = 0; i < n; ++i)
                    {
                        const float px = local (s0 + i), py = mid - juce::jlimit (-1.0f, 1.0f, x[i] * k) * half;
                        if (i == 0) p.startNewSubPath (px, py); else p.lineTo (px, py);
                        if (spp < 0.12) g.fillEllipse (px - 2, py - 2, 4, 4);   // single samples as dots
                    }
                    g.strokePath (p, juce::PathStrokeType (1.2f));
                }
                else
                    for (int px = (int) tx0; px < (int) tx1; ++px)
                    {
                        const int i0 = (int) std::clamp<int64_t> (sampleAtLocal (px) - s0, 0, n - 1), i1 = (int) std::clamp<int64_t> (sampleAtLocal (px + 1) - s0, i0 + 1, n);
                        float lo = 1, hi = -1;
                        for (int i = i0; i < i1; ++i) { lo = std::min (lo, x[i]); hi = std::max (hi, x[i]); }
                        g.drawVerticalLine (px, mid - juce::jlimit (-1.0f, 1.0f, hi * k) * half, mid - juce::jlimit (-1.0f, 1.0f, lo * k) * half + 1);
                    }
            }
        }
    }

    // the waveform of the take (and the rest of the view dark), drawn into a picture once per view and edit
    void drawWave()
    {
        dirty = false;
        const auto w = waveArea();
        cache = juce::Image (juce::Image::ARGB, std::max (1, w.getWidth()), std::max (1, w.getHeight()), true);
        juce::Graphics g (cache);
        g.fillAll (juce::Colour (0xff1a1c1f));
        if (take == nullptr || thumb == nullptr) return;
        auto local = [&] (int64_t s) { return (float) ((double) (s - v0) / (double) std::max<int64_t> (1, v1 - v0) * w.getWidth()); };
        const float tx0 = std::max (0.0f, local (take->start)), tx1 = std::min ((float) w.getWidth(), local (take->end()));
        // the other pieces on the track, dimmer (a click on one edits it), then this take on top
        for (auto& o : track->takes->takes)
            if (o.get() != take) drawPiece (g, *o, false);
        if (tx1 <= tx0) return;
        drawPiece (g, *take, true);
        // the fades: shade what they take away, and draw their curves
        auto shadeFade = [&] (int64_t from, int64_t to, bool in)
        {
            if (to <= from) return;
            juce::Path p;
            const int steps = 48;
            for (int i = 0; i <= steps; ++i)
            {
                const int64_t s = from + (to - from) * i / steps;
                const float gg = take->gainAt (s);
                const float px = local (s), py = (1.0f - gg) * (float) w.getHeight();
                if (i == 0) p.startNewSubPath (px, py); else p.lineTo (px, py);
            }
            juce::Path shade (p);
            shade.lineTo (local (to), 0); shade.lineTo (local (from), 0); shade.closeSubPath();
            g.setColour (juce::Colour (0x70000000)); g.fillPath (shade);
            g.setColour (juce::Colour (0xffe8c547)); g.strokePath (p, juce::PathStrokeType (1.5f));
            juce::ignoreUnused (in);
        };
        shadeFade (take->start, take->start + take->fadeIn, true);
        shadeFade (take->end() - take->fadeOut, take->end(), false);
        // the take's edges and name
        g.setColour (juce::Colour (0xff9fc6ff));
        g.drawVerticalLine ((int) tx0, 0, (float) w.getHeight()); g.drawVerticalLine ((int) tx1 - 1, 0, (float) w.getHeight());
        g.setFont (juce::FontOptions (11.0f, juce::Font::bold));
        juce::String label = take->file.getFileNameWithoutExtension();
        if (take->gain != 1.0f) label << "   gain " << juce::String (juce::Decibels::gainToDecibels (take->gain), 1) << " dB";
        if (take->muted.load()) label << "   (muted)";
        g.drawText (label, juce::Rectangle<float> (tx0 + 6, 2, std::max (0.0f, tx1 - tx0 - 12), 14), juce::Justification::left, true);
    }
    int64_t sampleAtLocal (int px) const { return v0 + (int64_t) std::llround ((double) px / std::max (1, waveArea().getWidth()) * (double) (v1 - v0)); }

    void timerCallback() override
    {
        // an undo or an edit on the reel replaced the take: find it again
        if (track != nullptr && ! valid()) { refind (lastStart); repaint(); }
        else if (take != nullptr && (take->start != lastStart || take->end() != lastEnd)) { remember(); dirty = true; repaint(); }
        for (auto& [path, src] : sources)
            if (src.thumb != nullptr && ! src.thumb->isFullyLoaded()) { dirty = true; repaint(); break; }
        if (deck.isRolling()) repaint();
        const bool looping = deck.transport.loopOn.load() && deck.isRolling();
        if (loopB.getToggleState() != looping) loopB.setToggleState (looping, juce::dontSendNotification);
        const bool soloed = track != nullptr && isSoloed && isSoloed (track);
        if (soloB.getToggleState() != soloed) soloB.setToggleState (soloed, juce::dontSendNotification);
    }
};
