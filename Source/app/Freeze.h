#pragma once

// Freezing an aux bus, a channel or an instrument track: render what its strip and inserts (and instrument) put out
// to a stereo WAV once, faster than real time, then play that file in their place while they are bypassed, so a heavy
// reverb or synth costs no CPU. The FreezePlayer sits between the inserts and the fader, so the fader, pan, sends and
// mute still work.
#include "TapeDeck.h"

class FreezePlayer final : public mdaw::Processor
{
public:
    explicit FreezePlayer (Transport& t) : transport (t) {}
    ~FreezePlayer() override { delete pending.exchange (nullptr); delete retired.exchange (nullptr); delete active; }

    // render pass: copies of the last block that went through (the render thread reads them after each block)
    std::atomic<bool> capturing { false };
    std::array<float, mdaw::kMaxBlock> capL {}, capR {};

    // message thread
    juce::File file;   // empty when not frozen
    bool frozen() const { return file != juce::File(); }

    void setFrozen (const juce::File& f, std::shared_ptr<juce::AudioFormatReader> r)
    {
        file = r != nullptr ? f : juce::File();
        reader = r;
        delete retired.exchange (nullptr);
        delete pending.exchange (new Snapshot { std::move (r) });
        loop.publish (std::make_shared<LoopCache>());   // read again for the new file by updateLoop()
        loopFile = juce::File(); loopFrom = loopTo = -2;
    }

    void collect() { delete retired.exchange (nullptr); loop.collect(); }

    // message thread: the start of the loop area read into memory (the disk reader buffers forward, so it would come up
    // empty after the jump back)
    void updateLoop()
    {
        const bool on = frozen() && transport.loopOn.load() && transport.hasArea();
        const int64_t from = on ? transport.loopStart.load() : -1;
        const int64_t to = on ? std::min (transport.loopEnd.load(), from + (int64_t) (3.0 * transport.sampleRate.load())) : -1;
        if (from == loopFrom && to == loopTo && file == loopFile) return;
        loopFrom = from; loopTo = to; loopFile = file;
        auto c = std::make_shared<LoopCache>();
        c->file = file; c->from = from;
        if (on && to > from)
        {
            juce::WavAudioFormat wav;
            std::unique_ptr<juce::AudioFormatReader> rd (wav.createReaderFor (file.createInputStream().release(), true));
            if (rd != nullptr)
            {
                const int64_t b = std::min<int64_t> (to, rd->lengthInSamples);
                if (b > from)
                {
                    c->buf.setSize (2, (int) (b - from));
                    rd->read (&c->buf, 0, (int) (b - from), from, true, true);
                }
            }
        }
        loop.publish (c);
    }
    juce::AudioFormatReader* currentReader() const { return reader.get(); }

    void process (const mdaw::StereoBuf* in, mdaw::StereoBuf* out, int n) override
    {
        if (retired.load() == nullptr)
            if (auto* p = pending.exchange (nullptr)) { retired.store (active); active = p; }

        if (active == nullptr || active->reader == nullptr)
        {
            std::memcpy (out[0].l, in[0].l, sizeof (float) * (size_t) n);
            std::memcpy (out[0].r, in[0].r, sizeof (float) * (size_t) n);
            if (capturing.load())
            {
                std::memcpy (capL.data(), in[0].l, sizeof (float) * (size_t) n);
                std::memcpy (capR.data(), in[0].r, sizeof (float) * (size_t) n);
            }
            return;
        }

        // frozen: the file plays while the tape rolls, and the bus is silent when it is stopped
        std::memset (out[0].l, 0, sizeof (float) * (size_t) n);
        std::memset (out[0].r, 0, sizeof (float) * (size_t) n);
        if (transport.state.load() == Transport::stopped) return;
        auto& r = *active->reader;
        const int64_t pos = transport.position.load();
        const int64_t b = std::min<int64_t> (pos + n, r.lengthInSamples);
        if (b <= pos) return;
        if (auto* lc = loop.current(); lc != nullptr && lc->buf.getNumSamples() > 0 && pos >= lc->from && b <= lc->from + lc->buf.getNumSamples())
        {
            std::memcpy (out[0].l, lc->buf.getReadPointer (0, (int) (pos - lc->from)), sizeof (float) * (size_t) (b - pos));
            std::memcpy (out[0].r, lc->buf.getReadPointer (r.numChannels >= 2 ? 1 : 0, (int) (pos - lc->from)), sizeof (float) * (size_t) (b - pos));
            const int64_t resume = lc->from + lc->buf.getNumSamples();   // keep the disk reader buffering from there
            if (resume < r.lengthInSamples) { float one[2]; float* o[2] = { one, one + 1 }; r.read (o, 1, resume, 1); }
            return;
        }
        float* dest[2] = { out[0].l, out[0].r };
        r.read (dest, r.numChannels >= 2 ? 2 : 1, pos, (int) (b - pos));
        if (r.numChannels < 2) std::memcpy (out[0].r, out[0].l, sizeof (float) * (size_t) n);
    }

private:
    struct Snapshot { std::shared_ptr<juce::AudioFormatReader> reader; };
    struct LoopCache { juce::File file; int64_t from = 0; juce::AudioBuffer<float> buf; };
    mdaw::Handoff<LoopCache> loop;
    int64_t loopFrom = -2, loopTo = -2;
    juce::File loopFile;
    Transport& transport;
    std::shared_ptr<juce::AudioFormatReader> reader;   // message thread's reference
    Snapshot* active = nullptr;                        // audio thread
    std::atomic<Snapshot*> pending { nullptr }, retired { nullptr };
};
