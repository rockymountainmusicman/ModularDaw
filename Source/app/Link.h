#pragma once

// Linked desks: several consoles on one transport, each feeding this desk's mix bus for the final mix.
//
// Two ways to link, to compare:
//   A  Desk windows in this app. Each desk is a whole console (its own model, channels, reel and session) in a window
//      of its own. This app's audio callback runs every desk first, on the same samples, then its own console, so the
//      desks are locked to the sample and add no delay. They share one process: a plugin that crashes on any desk
//      takes the app down with it.
//   B  Linked apps. Each desk is a separate copy of the Modular DAW started with --link-desk. This app (the host)
//      keeps the audio interface and passes the input and the transport to each desk through shared memory; the desk
//      renders on a thread of its own and hands its mix back. That costs one audio buffer of delay (the host plays a
//      desk's block one callback later, and the desk renders one block ahead so playback still lines up), but a desk
//      that crashes or hangs only goes quiet: the host never waits for it.
//
// Safety switch, both ways: every desk has a return on the host (level, Cut) and can be minimised, shown or closed
// while the transport and the other desks carry on. Cut stops rendering it altogether. A desk that keeps running late
// is cut by itself (A: it took most of the buffer 8 times in a row; B: its blocks stopped coming back), and says so.
#include "engine/Graph.h"
#include <juce_core/juce_core.h>

#include <array>
#include <atomic>
#include <cstring>
#include <thread>
#include <vector>

namespace desklink
{
    constexpr int kMaxDesks = 6;       // per host, A and B together
    constexpr int kAppSlots = 4;       // B: linked apps
    constexpr int kMaxFrames = 4096;   // the largest device buffer a link carries
    constexpr int kInputs = 16;        // B: device inputs passed to a linked app
    constexpr int kMidi = 256;         // B: MIDI messages queued for a linked app

    // the host's transport, given to a desk for every block
    struct Clock
    {
        int state = 0;            // Transport::State
        int64_t position = 0;
        bool loopOn = false, punchOn = false, counting = false;   // counting: the host's click is counting in
        int64_t loopStart = 0, loopEnd = 0, punchIn = 0, punchOut = 0;
        int latency = 0;          // what the desk adds to its recordings: the host's round trip (+ a block for B)
        double sampleRate = 48000.0;
    };

    // why a desk is quiet
    enum Status { live = 0, cutByUser = 1, overloaded = 2, notResponding = 3, gone = 4 };
    inline const char* statusText (int s)
    {
        switch (s)
        {
            case cutByUser:     return "Cut";
            case overloaded:    return "Cut: it kept running late";
            case notResponding: return "Not responding";
            case gone:          return "Closed or crashed";
            default:            return "Live";
        }
    }

    // A desk's return on the host: a node feeding the mix bus. The host fills it before its engine runs; the engine
    // reads it in pieces of up to kMaxBlock, in order.
    class Return final : public mdaw::Processor
    {
    public:
        int numInputs() const override { return 0; }
        int latencySamples() const override { return latency.load(); }
        void process (const mdaw::StereoBuf*, mdaw::StereoBuf* out, int n) override
        {
            const float g = cut.load() || status.load() != live ? 0.0f : juce::Decibels::decibelsToGain (levelDb.load(), -90.0f);
            const int have = std::max (0, std::min (n, filled - cursor));
            for (int i = 0; i < have; ++i) { out[0].l[i] = l[(size_t) (cursor + i)] * g; out[0].r[i] = r[(size_t) (cursor + i)] * g; }
            for (int i = have; i < n; ++i) { out[0].l[i] = 0.0f; out[0].r[i] = 0.0f; }
            cursor += n;
            float pk = 0.0f;
            for (int i = 0; i < n; ++i) pk = std::max (pk, std::max (std::abs (out[0].l[i]), std::abs (out[0].r[i])));
            meter = std::max (pk, meter.load() * 0.9f);
        }

        // audio thread, before the host's engine runs: this block's audio from the desk
        float* left() { return l.data(); }
        float* right() { return r.data(); }
        void begin (int n) { filled = n; cursor = 0; }
        void silence (int n) { std::memset (l.data(), 0, sizeof (float) * (size_t) n); std::memset (r.data(), 0, sizeof (float) * (size_t) n); begin (n); }

        std::atomic<float> levelDb { 0.0f };
        std::atomic<bool> cut { false };          // the safety switch
        std::atomic<int> status { live };
        std::atomic<int> latency { 0 };           // the desk's own plugin delay, so the host lines the paths up
        std::atomic<float> meter { 0.0f };
        std::atomic<int> late { 0 };              // A: blocks in a row that took most of the buffer

    private:
        std::array<float, kMaxFrames> l {}, r {};
        int filled = 0, cursor = 0;
    };

    // ---- B: linked apps, through a shared memory file ----
    struct Shared
    {
        static constexpr uint32_t kMagic = 0x75467831;   // "uFx1"
        static constexpr uint32_t kVersion = 3;            // the layout below: a host and a desk join only on the same one
        uint32_t magic = 0, version = kVersion;
        std::atomic<uint64_t> hostBeat { 0 };            // counts host callbacks; a desk whose host stops counting stops
        std::atomic<uint32_t> hostPid { 0 };
        std::atomic<float> hostCpu { 0 };                // host -> desks: the shared interface's CPU load, 0 to 1

        struct Slot
        {
            std::atomic<int> state { 0 };                // 0 free, 1 asked for (the host started the app), 2 joined
            std::atomic<uint64_t> deskBeat { 0 };        // counts the desk's loop turns, while it waits too
            std::atomic<uint64_t> jobSeq { 0 }, doneSeq { 0 };
            std::atomic<int> frames { 0 }, numIn { 0 };
            Clock clock;                                 // written with the job, before jobSeq
            float in[2][kInputs][kMaxFrames];            // by jobSeq & 1
            float out[2][2][kMaxFrames];                 // by jobSeq & 1: left, right
            std::atomic<int> command { 0 };              // desk -> host: transport keys (Command)
            std::atomic<uint64_t> prepareSeq { 0 }, preparedSeq { 0 };   // host -> desk: get the armed tracks ready to record
            std::atomic<bool> armed { false };           // desk -> host: it has armed tracks
            std::atomic<int> latency { 0 };              // desk -> host: its own plugin delay
            std::atomic<bool> quit { false };            // host -> desk: close
            std::atomic<uint32_t> midiWrite { 0 }, midiRead { 0 };
            uint8_t midi[kMidi][4];
            std::atomic<bool> front { false };           // desk -> host: its app is the one in front
            std::atomic<bool> inUse { false };           // host -> desk: it is the desk in use (it gets the keyboard)
            char name[64];
            // a linked project: host -> desk "save your session (to saveTo if it has none yet)"; desk -> host where it is
            std::atomic<uint64_t> saveSeq { 0 }, savedSeq { 0 };
            char saveTo[1024];
            char savedAt[1024];
        };
        Slot slots[kAppSlots];
    };
    enum Command { none = 0, play = 1, stop = 2, record = 3, toZero = 4 };

    inline juce::File sharedFile() { return juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("uFxAudio-ModularDAW-link.bin"); }

    // opens (host: creates) the shared file and maps it
    inline std::unique_ptr<juce::MemoryMappedFile> mapShared (bool create)
    {
        const auto f = sharedFile();
        if (create)
        {
            f.deleteFile();
            juce::FileOutputStream os (f);
            if (! os.openedOk()) return {};
            juce::MemoryBlock zero (sizeof (Shared), true);
            os.write (zero.getData(), zero.getSize());
            os.flush();
        }
        if (f.getSize() < (int64_t) sizeof (Shared)) return {};
        auto m = std::make_unique<juce::MemoryMappedFile> (f, juce::MemoryMappedFile::readWrite);
        if (m->getData() == nullptr || m->getSize() < sizeof (Shared)) return {};
        if (create)
        {
            auto* s = new (m->getData()) Shared();
            s->magic = Shared::kMagic;
        }
        return m;
    }
    inline Shared* shared (juce::MemoryMappedFile* m)
    {
        if (m == nullptr || m->getData() == nullptr) return nullptr;
        auto* s = static_cast<Shared*> (m->getData());
        return s->magic == Shared::kMagic && s->version == Shared::kVersion ? s : nullptr;
    }

    // host, audio thread: collect slot k's block from the last callback into ret, then hand it this block
    inline bool exchange (Shared::Slot& s, Return& ret, const float* const* in, int numIn, int n, const Clock& c)
    {
        const uint64_t job = s.jobSeq.load (std::memory_order_acquire);
        const bool back = s.doneSeq.load (std::memory_order_acquire) == job;
        const int was = s.frames.load();
        if (back && job > 0 && was == n)
        {
            std::memcpy (ret.left(), s.out[job & 1][0], sizeof (float) * (size_t) n);
            std::memcpy (ret.right(), s.out[job & 1][1], sizeof (float) * (size_t) n);
            ret.begin (n);
        }
        else ret.silence (n);
        if (! back && job > 0) return false;   // still on the last one: skip this block, never wait
        const uint64_t next = job + 1;
        const int m = std::min (numIn, kInputs);
        for (int k = 0; k < m; ++k)
            if (in[k] != nullptr) std::memcpy (s.in[next & 1][k], in[k], sizeof (float) * (size_t) n);
            else std::memset (s.in[next & 1][k], 0, sizeof (float) * (size_t) n);
        s.numIn = m;
        s.frames = n;
        s.clock = c;
        s.jobSeq.store (next, std::memory_order_release);
        return true;
    }
}
