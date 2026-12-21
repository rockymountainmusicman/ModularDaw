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

    // audio thread, after the engine has run the block
    void advance (int n)
    {
        if (state.load() != stopped) position.fetch_add (n);
        blocks.fetch_add (1);
    }
};
