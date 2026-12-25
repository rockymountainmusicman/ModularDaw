#pragma once

// The tape transport: where the reel is and whether it rolls. Shared by the tape tracks and the MIDI tracks.
#include <atomic>
#include <cstdint>

struct Transport
{
    enum State { stopped = 0, playing = 1, recording = 2 };
    std::atomic<int> state { stopped };
    std::atomic<int64_t> position { 0 };     // samples from the start of the reel
    std::atomic<uint32_t> blocks { 0 };      // audio blocks processed, for hand-shakes with the message thread
    std::atomic<double> sampleRate { 48000.0 };

    // the tape machine the reel plays through (TapeMachine.h: 0 = direct, no tape) and how hard it is driven, dB
    std::atomic<int> machine { 0 };
    std::atomic<float> machineDrive { 0.0f };

    // the loop / render area on the reel, in samples; while loopOn and playing, the tape jumps from loopEnd back to
    // loopStart (not while recording)
    std::atomic<bool> loopOn { false };
    std::atomic<int64_t> loopStart { 0 }, loopEnd { 0 };
    bool hasArea() const { return loopEnd.load() > loopStart.load(); }
    bool looping() const { return loopOn.load() && state.load() == playing && hasArea(); }

    // punch in / punch out, in samples: while punchOn, a recording only goes onto tape between punchIn and punchOut.
    // Before and after it the armed tracks play what is already on tape, so you hear the old part up to the punch.
    std::atomic<bool> punchOn { false };

    std::atomic<int64_t> punchIn { 0 }, punchOut { 0 };
    bool hasPunch() const { return punchOut.load() > punchIn.load(); }
    bool punching() const { return punchOn.load() && hasPunch(); }

    // monitoring on the audio interface (its own direct monitor knob): the console passes no device input at all, so
    // nothing is heard twice; armed tracks still record (HW Mon key on the transport)
    std::atomic<bool> interfaceMonitor { false };

    // a bounce, freeze or render pass is running: armed tracks play their takes (there is no input to hear, and a track
    // left armed after a take would otherwise bounce as silence)
    std::atomic<bool> offline { false };

    // audio thread: how much of a block of n can run before the loop end (n if the block does not cross it)
    int untilLoopEnd (int n) const
    {
        if (! looping()) return n;
        const int64_t p = position.load(), e = loopEnd.load();
        return p < e && p + n > e ? (int) (e - p) : n;
    }
    // audio thread, after advance: the jump back
    void wrapLoop (int64_t blockStart)
    {
        if (looping() && blockStart < loopEnd.load() && position.load() >= loopEnd.load()) position = loopStart.load();
    }

    // audio thread, after the engine has run the block
    void advance (int n)
    {
        if (state.load() != stopped) position.fetch_add (n);
        blocks.fetch_add (1);
    }
};
