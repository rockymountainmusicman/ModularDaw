#pragma once

// Undo for the whole console. The deck's history (TapeDeck.h) already keeps every edit to the takes and MIDI clips;
// this adds every other move to the same 100 steps: faders, pans, knobs and switches on the strips, sends, mute and
// solo, the inserts' own controls, the bus compressor and master, patch cords, track names, tempo, and tracks,
// sections, buses, instruments, rack units and plugins coming and going.
//
// The console is compared with how it was at the last quiet moment (no mouse button held, nothing moving for a
// quarter of a second); when it differs, the old state becomes a step. A fader ride is one step, a click is one step.
// A step that changes the tracks, buses or units rebuilds the console (the very same plugins go back, with no reload);
// any other step sets the controls in place.
#include "Session.h"

class ConsoleHistory
{
public:
    ConsoleHistory (Console& c, InsertHost& h) : console (c), host (h)
    {
        auto& d = console.deck;
        d.captureExtra = [this] { return std::static_pointer_cast<void> (state()); };
        d.restoreExtra = [this] (const std::shared_ptr<void>& p) { apply (*std::static_pointer_cast<State> (p)); };
        d.beforeRemember = [this] { flush(); };
        reset();
    }

    ~ConsoleHistory()
    {
        auto& d = console.deck;
        d.captureExtra = nullptr; d.restoreExtra = nullptr; d.beforeRemember = nullptr;
    }

    // called after the console was rebuilt by an undo step (the UI rebuilds its strips; plugin windows were closed)
    std::function<void (bool rebuilt)> onRestored;

    // the app's timer (a few times a second): notices moves and keeps them as steps once they settle
    void tick()
    {
        if (console.deck.isRestoring()) return;
        // Reading the whole state asks every Workshop and plugin for theirs, which costs the message thread and can
        // hold a plugin's lock against the audio thread. So it is read while the mouse or keys are in use (and while
        // a move settles), and otherwise only every couple of seconds.
        const auto t = juce::Time::getMillisecondCounter();
        {
            const auto mouse = juce::Desktop::getInstance().getMainMouseSource().getScreenPosition();
            const bool busy = mouse != lastMouse || juce::ModifierKeys::currentModifiers.isAnyMouseButtonDown()
                              || juce::ModifierKeys::currentModifiers.isAnyModifierKeyDown() || pendingSince != 0;
            lastMouse = mouse;
            if (busy) lastBusy = t;
            const bool recent = t - lastBusy < 1500;
            if (! recent && t - lastRead < 2000) return;
            // a read never takes more than about a tenth of the message thread: a heavy session (two desks, big
            // Workshop or plugin states) is read less often, so clicks and the meters stay quick (Umberto, December 25:
            // CUT slow with two desks playing)
            if (t - lastRead < (juce::uint32) (lastCostMs * 10.0)) return;
            lastRead = t;
        }
        refreshTakes();
        const double r0 = juce::Time::getMillisecondCounterHiRes();
        auto now = state();
        lastCostMs = juce::Time::getMillisecondCounterHiRes() - r0;
        if (same (*now, *known.extra)) { pendingSince = 0; return; }
        if (last == nullptr || ! same (*now, *last)) { last = now; pendingSince = t; return; }   // still moving
        if (juce::ModifierKeys::currentModifiers.isAnyMouseButtonDown() || t - pendingSince < kSettleMs) return;
        keep (std::move (now));
    }

    // a move that has not settled yet becomes a step now (before Ctrl Z, and before an edit on the reel)
    void flush()
    {
        if (console.deck.isRestoring()) return;
        refreshTakes();
        auto now = state();
        if (! same (*now, *known.extra)) keep (std::move (now));
    }

    // the console as it is now becomes the known state, with no step (automation played the moves, nobody made them)
    void adopt()
    {
        if (console.deck.isRestoring()) return;
        refreshTakes();
        known.extra = state();
        known.snap.extra = known.extra;
        last = nullptr;
        pendingSince = 0;
    }

    bool undo() { return step (false); }
    bool redo() { return step (true); }

    // after a session is opened or a new one started: the console as it is now is where history begins
    void reset()
    {
        console.deck.clearHistory();
        known.snap = console.deck.captureNow();
        known.extra = std::static_pointer_cast<State> (known.snap.extra);
        known.tracks = trackIds();
        last = nullptr;
    }

    static constexpr juce::uint32 kSettleMs = 250;

private:
    struct State
    {
        session::Live live;
        std::unique_ptr<juce::XmlElement> xml;
        juce::String text, shape;
    };

    Console& console;
    InsertHost& host;
    struct Known { TapeDeck::Snapshot snap; std::shared_ptr<State> extra; std::vector<const void*> tracks; } known;
    std::shared_ptr<State> last;   // the console at the last tick, while it is moving
    juce::uint32 pendingSince = 0;
    juce::uint32 lastRead = 0, lastBusy = 0;
    double lastCostMs = 0.0;   // how long the last read of the whole state took
    juce::Point<float> lastMouse;

    std::shared_ptr<State> state()
    {
        auto s = std::make_shared<State>();
        s->xml = session::toXml (console, host, {}, &s->live);
        s->text = s->xml->toString (juce::XmlElement::TextFormat().singleLine().withoutHeader());
        s->shape = session::shapeOf (*s->xml, s->live);
        return s;
    }

    static bool same (const State& a, const State& b) { return a.shape == b.shape && a.text == b.text; }

    std::vector<const void*> trackIds() const
    {
        std::vector<const void*> v;
        for (auto& r : console.deck.trackList()) v.push_back (r.track);
        for (auto& r : console.deck.midiList()) v.push_back (r.track);
        return v;
    }

    // edits to the takes are steps of their own (the deck keeps them), so the known state follows them; but when
    // tracks have come or gone the takes from before stay with the known state, for an undo that brings a track back
    void refreshTakes()
    {
        if (trackIds() != known.tracks) return;
        auto extra = known.snap.extra;
        known.snap = console.deck.captureNow (false);
        known.snap.extra = std::move (extra);
    }

    void keep (std::shared_ptr<State> now)
    {
        console.deck.push (known.snap);
        known.snap = console.deck.captureNow (false);
        known.snap.extra = now;
        known.extra = std::move (now);
        known.tracks = trackIds();
        last = nullptr;
        pendingSince = 0;
    }

    bool rebuilt = false;

    void apply (const State& s)
    {
        juce::StringArray warnings;
        const bool build = s.shape != state()->shape;
        if (build)
        {
            host.closeAll();
            if (console.deck.isRolling()) console.deck.stop();
        }
        session::fromXml (console, host, *s.xml, {}, warnings, &s.live, build);
        console.recountSolos();
        rebuilt = rebuilt || build;
    }

    bool step (bool forward)
    {
        flush();
        rebuilt = false;
        if (! (forward ? console.deck.redo() : console.deck.undo())) return false;
        known.snap = console.deck.captureNow();
        known.extra = std::static_pointer_cast<State> (known.snap.extra);
        known.tracks = trackIds();
        last = nullptr;
        if (onRestored) onRestored (rebuilt);
        return true;
    }
};
