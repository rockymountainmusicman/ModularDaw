#pragma once

// Freezing an aux bus: render what the bus's strip and inserts put out to a stereo WAV once, faster than real time,
// then play that file in their place while the strip and inserts are bypassed, so a heavy reverb costs no CPU.
// The FreezePlayer sits between the bus inserts and the bus fader, so the fader, pan and mute still work.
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
    }

    void collect() { delete retired.exchange (nullptr); }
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
        float* dest[2] = { out[0].l, out[0].r };
        r.read (dest, r.numChannels >= 2 ? 2 : 1, pos, (int) (b - pos));
        if (r.numChannels < 2) std::memcpy (out[0].r, out[0].l, sizeof (float) * (size_t) n);
    }

private:
    struct Snapshot { std::shared_ptr<juce::AudioFormatReader> reader; };
    Transport& transport;
    std::shared_ptr<juce::AudioFormatReader> reader;   // message thread's reference
    Snapshot* active = nullptr;                        // audio thread
    std::atomic<Snapshot*> pending { nullptr }, retired { nullptr };
};
