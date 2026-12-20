#pragma once

// Freezing an aux bus (see Freeze.h). The render plays the whole tape through the console faster than real time with
// the audio device's callback taken off, so it must not run while the device can call the engine.
//   message thread: start()   then   render thread (or the same thread): run()   then   message thread: finish()
#include "Console.h"

class BusRender
{
public:
    BusRender (Console& c, int bus, double tailSeconds = 8.0) : console (c), index (bus), tail (tailSeconds) {}

    // message thread, with the device callback removed: sets the console up for the pass
    bool start (juce::String& err)
    {
        if (index < 0 || index >= (int) console.buses.size()) { err = "No such bus."; return false; }
        if (console.deck.isRolling()) { err = "Stop the tape first."; return false; }
        const int64_t last = console.deck.lastSample();
        if (last <= 0) { err = "There is nothing on tape to render."; return false; }

        auto& b = console.buses[(size_t) index];
        unfreeze (console, index);
        console.deck.ensureFolder();
        const auto folder = console.deck.reelFolder();
        const auto base = juce::File::createLegalFileName (juce::String (b.name)) + " freeze ";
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
        setTimeouts (5000);
        b.freeze->capturing = true;
        console.commit();
        console.deck.transport.position = 0;
        console.deck.transport.state = Transport::playing;
        return true;
    }

    // the pass itself; progress (0..1) returns false to cancel. Touches only the engine and the tape.
    bool run (const std::function<bool (double)>& progress = {})
    {
        auto& b = console.buses[(size_t) index];
        std::vector<float> zeros ((size_t) block, 0.0f), outL ((size_t) block), outR ((size_t) block);
        std::vector<const float*> ins ((size_t) Console::kDeviceInputs, zeros.data());
        float* outs[] = { outL.data(), outR.data() };
        for (int64_t pos = 0; pos < end; pos += block)
        {
            const int n = (int) std::min<int64_t> (block, end - pos);
            console.engine.process (ins.data(), (int) ins.size(), outs, 2, n);
            console.deck.transport.advance (n);
            const float* cap[] = { b.freeze->capL.data(), b.freeze->capR.data() };
            writer->writeFromFloatArrays (cap, 2, n);
            if (progress && (pos / block) % 64 == 0 && ! progress ((double) pos / (double) end)) { cancelled = true; return false; }
        }
        return true;
    }

    // message thread: closes the file and, unless the pass was cancelled, plays it in place of the bus
    bool finish (juce::String& err)
    {
        auto& b = console.buses[(size_t) index];
        b.freeze->capturing = false;
        console.deck.transport.state = Transport::stopped;
        console.deck.transport.position = savedPosition;
        setTimeouts (0);
        writer.reset();
        if (cancelled) { file.deleteFile(); console.commit(); return false; }
        if (! freeze (console, index, file)) { err = "Could not read back " + file.getFullPathName(); return false; }
        return true;
    }

    juce::File output() const { return file; }

    // plays f in place of bus i's strip and inserts (which are bypassed, keeping their latency so the timing holds)
    static bool freeze (Console& c, int i, const juce::File& f)
    {
        auto& b = c.buses[(size_t) i];
        auto r = c.deck.openReader (f);
        if (r == nullptr) return false;
        b.freeze->setFrozen (f, std::move (r));
        b.strip->bypassed = true;
        b.rack->bypassed = true;
        c.commit();
        return true;
    }

    static void unfreeze (Console& c, int i)
    {
        auto& b = c.buses[(size_t) i];
        if (! b.freeze->frozen()) return;
        b.freeze->setFrozen ({}, nullptr);
        b.strip->bypassed = false;
        b.rack->bypassed = false;
        c.commit();
    }

private:
    // tape takes and other frozen buses wait for the disk during the pass
    void setTimeouts (int ms)
    {
        console.deck.setReadTimeouts (ms);
        for (auto& other : console.buses)
            if (auto* r = dynamic_cast<juce::BufferingAudioReader*> (other.freeze->currentReader())) r->setReadTimeout (ms);
    }

    Console& console;
    int index;
    double tail, sr = 48000.0;
    int block = 512;
    int64_t end = 0, savedPosition = 0;
    juce::File file;
    std::unique_ptr<juce::AudioFormatWriter> writer;
    bool cancelled = false;
};
