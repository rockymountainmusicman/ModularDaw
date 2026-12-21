#pragma once

// Offline passes through the console, faster than real time, with the audio device's callback taken off (so they must
// not run while the device can call the engine):
//   FreezeRender   renders an aux bus, a channel or an instrument track to a file that then plays in place of its
//                  plugins (see Freeze.h)
//   MixBounce      renders the mix (what the master puts out) over the loop / render area, or the whole song, to a WAV
//   message thread: start()   then   render thread (or the same thread): run()   then   message thread: finish()
#include "Console.h"

class RenderPass
{
public:
    virtual ~RenderPass() = default;
    // the pass itself; progress (0..1) returns false to cancel. Touches only the engine and the tape.
    virtual bool run (const std::function<bool (double)>& progress = {}) = 0;
};

namespace renderutil
{
    // tape takes and frozen tracks wait for the disk during a pass, and play without waiting otherwise
    inline void setTimeouts (Console& c, int ms)
    {
        c.deck.setReadTimeouts (ms);
        for (auto* f : c.freezes())
            if (auto* r = dynamic_cast<juce::BufferingAudioReader*> (f->currentReader())) r->setReadTimeout (ms);
    }
}

class FreezeRender : public RenderPass
{
public:
    using Ref = Console::FreezeRef;
    FreezeRender (Console& c, Ref r, double tailSeconds = 8.0) : console (c), ref (r), tail (tailSeconds) {}

    // message thread, with the device callback removed: sets the console up for the pass
    bool start (juce::String& err)
    {
        auto t = console.target (ref);
        if (t.player == nullptr) { err = "No such track."; return false; }
        if (console.deck.isRolling()) { err = "Stop the tape first."; return false; }
        const int64_t last = console.deck.lastSample();
        if (last <= 0) { err = "There is nothing on the reel to render."; return false; }

        unfreeze (console, ref);
        console.deck.ensureFolder();
        const auto folder = console.deck.reelFolder();
        const auto base = juce::File::createLegalFileName (juce::String (t.name)) + " freeze ";
        for (int k = 1;; ++k) { file = folder.getChildFile (base + juce::String (k) + ".wav"); if (! file.exists()) break; }

        sr = console.engine.sampleRate();
        block = std::min (console.engine.blockSize(), mdaw::kMaxBlock);
        auto stream = file.createOutputStream();
        juce::WavAudioFormat wav;
        if (stream != nullptr) writer.reset (wav.createWriterFor (stream.get(), sr, 2, 32, {}, 0));
        if (writer == nullptr) { err = "Could not write " + file.getFullPathName(); return false; }
        stream.release();   // the writer owns it

        end = last + (int64_t) (tail * sr);
        savedPosition = console.deck.transport.position.load();
        console.engine.prepare (sr, block);   // starts every reverb and delay from silence
        renderutil::setTimeouts (console, 5000);
        t.player->capturing = true;
        player = t.player;
        console.commit();
        console.deck.transport.position = 0;
        console.deck.transport.state = Transport::playing;
        return true;
    }

    bool run (const std::function<bool (double)>& progress = {}) override
    {
        std::vector<float> zeros ((size_t) block, 0.0f), outL ((size_t) block), outR ((size_t) block);
        std::vector<const float*> ins ((size_t) Console::kDeviceInputs, zeros.data());
        float* outs[] = { outL.data(), outR.data() };
        for (int64_t pos = 0; pos < end; pos += block)
        {
            const int n = (int) std::min<int64_t> (block, end - pos);
            console.engine.process (ins.data(), (int) ins.size(), outs, 2, n);
            console.deck.transport.advance (n);
            const float* cap[] = { player->capL.data(), player->capR.data() };
            writer->writeFromFloatArrays (cap, 2, n);
            if (progress && (pos / block) % 64 == 0 && ! progress ((double) pos / (double) end)) { cancelled = true; return false; }
        }
        return true;
    }

    // message thread: closes the file and, unless the pass was cancelled, plays it in place of the track
    bool finish (juce::String& err)
    {
        player->capturing = false;
        console.deck.transport.state = Transport::stopped;
        console.deck.transport.position = savedPosition;
        renderutil::setTimeouts (console, 0);
        writer.reset();
        if (cancelled) { file.deleteFile(); console.commit(); return false; }
        if (! freeze (console, ref, file)) { err = "Could not read back " + file.getFullPathName(); return false; }
        return true;
    }

    juce::File output() const { return file; }

    // plays f in place of the track's strip and inserts (and instrument), which are bypassed, keeping their latency
    // so the timing holds
    static bool freeze (Console& c, Ref r, const juce::File& f)
    {
        auto t = c.target (r);
        if (t.player == nullptr) return false;
        auto rd = c.deck.openReader (f);
        if (rd == nullptr) return false;
        t.player->setFrozen (f, std::move (rd));
        for (auto* p : t.bypass) p->bypassed = true;
        c.commit();
        return true;
    }

    static void unfreeze (Console& c, Ref r)
    {
        auto t = c.target (r);
        if (t.player == nullptr || ! t.player->frozen()) return;
        t.player->setFrozen ({}, nullptr);
        for (auto* p : t.bypass) p->bypassed = false;
        c.commit();
    }

    static bool frozen (Console& c, Ref r) { auto t = c.target (r); return t.player != nullptr && t.player->frozen(); }

private:
    Console& console;
    Ref ref;
    FreezePlayer* player = nullptr;
    double tail, sr = 48000.0;
    int block = 512;
    int64_t end = 0, savedPosition = 0;
    juce::File file;
    std::unique_ptr<juce::AudioFormatWriter> writer;
    bool cancelled = false;
};

// the aux bus freeze, by bus number
class BusRender final : public FreezeRender
{
public:
    BusRender (Console& c, int bus, double tailSeconds = 8.0) : FreezeRender (c, { Ref::bus, bus }, tailSeconds) {}
    static bool freeze (Console& c, int i, const juce::File& f) { return FreezeRender::freeze (c, { Ref::bus, i }, f); }
    static void unfreeze (Console& c, int i) { FreezeRender::unfreeze (c, { Ref::bus, i }); }
};

// the mix from `from` to `to` (samples on the reel) plus a tail, as a 24-bit stereo WAV. The output is taken after the
// engine's latency, so the file starts exactly at `from`.
class MixBounce final : public RenderPass
{
public:
    MixBounce (Console& c, int64_t from, int64_t to, double tailSeconds, juce::File f)
        : console (c), start0 (from), end0 (to), tail (tailSeconds), file (std::move (f)) {}

    bool start (juce::String& err)
    {
        if (console.deck.isRolling()) { err = "Stop the tape first."; return false; }
        if (end0 <= start0) { err = "The area to bounce is empty."; return false; }
        sr = console.engine.sampleRate();
        block = std::min (console.engine.blockSize(), mdaw::kMaxBlock);
        file.getParentDirectory().createDirectory();
        file.deleteFile();
        auto stream = file.createOutputStream();
        juce::WavAudioFormat wav;
        if (stream != nullptr) writer.reset (wav.createWriterFor (stream.get(), sr, 2, 24, {}, 0));
        if (writer == nullptr) { err = "Could not write " + file.getFullPathName(); return false; }
        stream.release();

        savedPosition = console.deck.transport.position.load();
        savedLoop = console.deck.transport.loopOn.load();
        console.deck.transport.loopOn = false;
        console.engine.prepare (sr, block);
        renderutil::setTimeouts (console, 5000);
        console.commit();
        latency = std::max (0, console.engine.latency());
        length = (end0 - start0) + (int64_t) (tail * sr);
        console.deck.transport.position = start0;
        console.deck.transport.state = Transport::playing;
        return true;
    }

    bool run (const std::function<bool (double)>& progress = {}) override
    {
        std::vector<float> zeros ((size_t) block, 0.0f), outL ((size_t) block), outR ((size_t) block);
        std::vector<const float*> ins ((size_t) Console::kDeviceInputs, zeros.data());
        float* outs[] = { outL.data(), outR.data() };
        const int64_t total = length + latency;
        int64_t skip = latency;   // the first samples out are from before the start
        for (int64_t pos = 0; pos < total; pos += block)
        {
            const int n = (int) std::min<int64_t> (block, total - pos);
            console.engine.process (ins.data(), (int) ins.size(), outs, 2, n);
            console.deck.transport.advance (n);
            const int s = (int) std::min<int64_t> (skip, n);
            skip -= s;
            if (n > s)
            {
                const float* w[] = { outL.data() + s, outR.data() + s };
                writer->writeFromFloatArrays (w, 2, n - s);
                for (int i = s; i < n; ++i) peak = std::max ({ peak, std::abs (outL[(size_t) i]), std::abs (outR[(size_t) i]) });
            }
            if (progress && (pos / block) % 64 == 0 && ! progress ((double) pos / (double) total)) { cancelled = true; return false; }
        }
        return true;
    }

    bool finish (juce::String& err)
    {
        console.deck.transport.state = Transport::stopped;
        console.deck.transport.position = savedPosition;
        console.deck.transport.loopOn = savedLoop;
        renderutil::setTimeouts (console, 0);
        writer.reset();
        console.commit();
        if (cancelled) { file.deleteFile(); return false; }
        if (! file.existsAsFile()) { err = "Could not write " + file.getFullPathName(); return false; }
        return true;
    }

    juce::File output() const { return file; }
    float peakLevel() const { return peak; }   // above 1.0: the bounce clipped

private:
    Console& console;
    int64_t start0, end0;
    double tail, sr = 48000.0;
    juce::File file;
    int block = 512, latency = 0;
    int64_t length = 0, savedPosition = 0;
    bool savedLoop = false, cancelled = false;
    float peak = 0.0f;
    std::unique_ptr<juce::AudioFormatWriter> writer;
};
