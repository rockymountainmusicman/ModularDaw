#pragma once

// Offline passes through the console, faster than real time, with the audio device's callback taken off (so they must
// not run while the device can call the engine):
//   FreezeRender   renders an aux bus, a channel or an instrument track to a file that then plays in place of its
//                  plugins (see Freeze.h)
//   MixBounce      renders the mix (what the master puts out) over the loop / render area, or the whole song, to a WAV
//   message thread: start()   then   render thread (or the same thread): run()   then   message thread: finish()
#include "Console.h"
#include "Mp3.h"
#include "engine/Resampler.h"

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
        c.deck.transport.offline = ms > 0;   // set as a pass starts, cleared as it ends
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
// what a bounce is written as
struct BounceFormat
{
    // the file type (the numbers are kept from when each was one choice: 1 was WAV 16-bit, now WAV with bits 16)
    enum Kind { wav24, wav16, aiff24, flac24, mp3 };
    enum Channels { stereo, mono, split };   // stereo interleaved; both sides summed to one mono file; left and right files
    int kind = wav24;
    int bits = 24;           // 16 (dithered), 24, or 32 (float, WAV only)
    double rate = 0;         // 0: the session's rate; else 44100, 48000, 88200, 96000
    int channels = stereo;
    int mp3Kbps = 320;
    mp3::Tags tags;          // MP3 only: the details players show (not kept in toString: a new bounce asks again)

    bool isWav() const { return kind == wav24 || kind == wav16; }
    // what the file can hold: AIFF and FLAC have no float, MP3 has no bit depth and runs at 44.1 or 48 kHz
    int bitsFor() const { return kind == mp3 ? 32 : isWav() ? bits : std::min (bits, 24); }
    double rateFor (double sessionRate) const
    {
        const double r = rate > 0 ? rate : sessionRate;
        if (kind != mp3) return r;
        return std::fmod (r, 44100.0) == 0.0 ? 44100.0 : 48000.0;
    }
    static const char* name (int k)
    {
        switch (k) { case wav16: return "WAV 16-bit (dithered)"; case aiff24: return "AIFF 24-bit"; case flac24: return "FLAC 24-bit (lossless, smaller)";
                     case mp3: return "MP3 320 kbps"; default: return "WAV 24-bit"; }
    }
    static const char* typeName (int k) { return k == aiff24 ? "AIFF" : k == flac24 ? "FLAC" : k == mp3 ? "MP3" : "WAV"; }
    static const char* extension (int k) { return k == aiff24 ? ".aif" : k == flac24 ? ".flac" : k == mp3 ? ".mp3" : ".wav"; }
    // "WAV 24-bit, 48 kHz, stereo"
    juce::String describe (double sessionRate) const
    {
        juce::String s = typeName (kind);
        if (kind == mp3) s << " " << mp3Kbps << " kbps";
        else s << " " << (bitsFor() == 32 ? juce::String ("32-bit float") : juce::String (bitsFor()) + "-bit");
        s << ", " << juce::String (rateFor (sessionRate) / 1000.0, 1) << " kHz, "
          << (channels == mono ? "mono" : channels == split ? "left and right files" : "stereo");
        return s;
    }
    // the files a bounce to f makes: one, or "name L" and "name R"
    std::vector<juce::File> filesFor (const juce::File& f) const
    {
        if (channels != split) return { f };
        return { f.getSiblingFile (f.getFileNameWithoutExtension() + " L" + f.getFileExtension()),
                 f.getSiblingFile (f.getFileNameWithoutExtension() + " R" + f.getFileExtension()) };
    }

    juce::String toString() const
    {
        return juce::String (kind) + " " + juce::String (bits) + " " + juce::String ((int) rate) + " " + juce::String (channels) + " " + juce::String (mp3Kbps);
    }
    static BounceFormat fromString (const juce::String& text)
    {
        BounceFormat f;
        auto t = juce::StringArray::fromTokens (text.trim(), " ", "");
        f.kind = juce::jlimit (0, (int) mp3, t[0].getIntValue());
        f.bits = f.kind == wav16 ? 16 : 24;
        if (t.size() >= 5)
        {
            const int b = t[1].getIntValue(); f.bits = b == 16 || b == 32 ? b : 24;
            const int r = t[2].getIntValue(); f.rate = r == 44100 || r == 48000 || r == 88200 || r == 96000 ? (double) r : 0.0;
            f.channels = juce::jlimit (0, (int) split, t[3].getIntValue());
            f.mp3Kbps = juce::jlimit (64, 320, t[4].getIntValue());
        }
        if (f.kind == wav16) f.kind = wav24;   // the bits say it now
        return f;
    }
};

class MixBounce final : public RenderPass
{
public:
    MixBounce (Console& c, int64_t from, int64_t to, double tailSeconds, juce::File f, BounceFormat fmt = {})
        : console (c), start0 (from), end0 (to), tail (tailSeconds), file (std::move (f)), format (fmt)
    {
        if (format.kind == BounceFormat::wav16) { format.kind = BounceFormat::wav24; format.bits = 16; }
    }

    bool start (juce::String& err)
    {
        if (console.deck.isRolling()) { err = "Stop the tape first."; return false; }
        if (end0 <= start0) { err = "The area to bounce is empty."; return false; }
        sr = console.engine.sampleRate();
        block = std::min (console.engine.blockSize(), mdaw::kMaxBlock);
        file.getParentDirectory().createDirectory();
        for (auto& f : format.filesFor (file)) f.deleteFile();
        // the mix is rendered at full quality first (32-bit float, the session's rate), then written as asked in finish
        target = file.getSiblingFile (file.getFileNameWithoutExtension() + " (bouncing).wav");
        target.deleteFile();
        auto stream = target.createOutputStream();
        if (stream != nullptr)
        {
            juce::WavAudioFormat wav;
            writer.reset (wav.createWriterFor (stream.get(), sr, 2, 32, {}, 0));
        }
        if (writer == nullptr) { err = "Could not write " + target.getFullPathName(); return false; }
        stream.release();

        savedPosition = console.deck.transport.position.load();
        savedLoop = console.deck.transport.loopOn.load();
        console.deck.transport.loopOn = false;
        console.engine.prepare (sr, block);
        renderutil::setTimeouts (console, 5000);
        console.commit();
        latency = std::max (0, console.engine.latency());
        length = (end0 - start0) + (int64_t) (tail * sr);
        // pre-roll, so the bounce starts the way playback sounds instead of with a pop: prepare() has just put every
        // plugin, filter, smoothed gain, compressor and auto gain back to silence, and starting there right on the music
        // (a song that starts on a hit, or an area in the middle of a wave) is a jump. So first a second of silence with
        // the tape stopped, for plugins that settle after a reset, then the tape plays from up to 2 s before the start,
        // and nothing of either is written.
        warmup = (int64_t) sr;
        preroll = std::min<int64_t> (start0, (int64_t) (2.0 * sr));
        console.deck.transport.position = start0 - preroll;
        console.deck.transport.state = Transport::stopped;
        return true;
    }

    bool run (const std::function<bool (double)>& progress = {}) override
    {
        std::vector<float> zeros ((size_t) block, 0.0f), outL ((size_t) block), outR ((size_t) block);
        std::vector<const float*> ins ((size_t) Console::kDeviceInputs, zeros.data());
        float* outs[] = { outL.data(), outR.data() };
        for (int64_t pos = 0; pos < warmup; pos += block)
        {
            const int n = (int) std::min<int64_t> (block, warmup - pos);
            console.engine.process (ins.data(), (int) ins.size(), outs, 2, n);
            console.deck.transport.advance (n);
        }
        console.deck.transport.state = Transport::playing;
        const int64_t total = preroll + length + latency;
        int64_t skip = preroll + latency;   // the first samples out are from before the start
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
        if (cancelled) { target.deleteFile(); return false; }
        if (! target.existsAsFile()) { err = "Could not write " + target.getFullPathName(); return false; }
        const bool ok = deliver (err);
        target.deleteFile();
        if (! ok) for (auto& f : format.filesFor (file)) f.deleteFile();
        return ok;
    }

    juce::File output() const { return format.filesFor (file)[0]; }
    std::vector<juce::File> outputs() const { return format.filesFor (file); }
    float peakLevel() const { return peak; }   // above 1.0: the bounce clipped; exactly 0: it is silent

private:
    Console& console;
    int64_t start0, end0;
    double tail, sr = 48000.0;
    juce::File file, target;
    BounceFormat format;
    juce::Random rnd { 1234 };
    int block = 512, latency = 0;
    int64_t length = 0, savedPosition = 0, warmup = 0, preroll = 0;
    bool savedLoop = false, cancelled = false;
    float peak = 0.0f;
    std::unique_ptr<juce::AudioFormatWriter> writer;

    // the full-quality render, written as asked: the rate, the channels (stereo, mono, or left and right files) and
    // the bit depth (16-bit with TPDF dither)
    bool deliver (juce::String& err)
    {
        juce::WavAudioFormat wav;
        std::unique_ptr<juce::AudioFormatReader> rd (wav.createReaderFor (target.createInputStream().release(), true));
        if (rd == nullptr) { err = "Could not read the bounce back."; return false; }
        const double outRate = format.rateFor (sr);
        const bool mp3 = format.kind == BounceFormat::mp3;
        const int bits = format.bitsFor();
        const auto finals = format.filesFor (file);
        const int files = (int) finals.size(), chans = format.channels == BounceFormat::stereo ? 2 : 1;
        // MP3 is made from a WAV at its rate afterwards
        std::vector<juce::File> outs;
        for (auto& f : finals) outs.push_back (mp3 ? f.getSiblingFile (f.getFileNameWithoutExtension() + " (for mp3).wav") : f);
        std::vector<std::unique_ptr<juce::AudioFormatWriter>> writers;
        for (auto& f : outs)
        {
            f.deleteFile();
            auto stream = f.createOutputStream();
            if (stream == nullptr) { err = "Could not write " + f.getFullPathName(); return false; }
            juce::AiffAudioFormat aiff; juce::FlacAudioFormat flac;
            juce::AudioFormatWriter* w = nullptr;
            if (mp3 || format.isWav()) w = wav.createWriterFor (stream.get(), outRate, (unsigned) chans, bits, {}, 0);
            else if (format.kind == BounceFormat::aiff24) w = aiff.createWriterFor (stream.get(), outRate, (unsigned) chans, bits, {}, 0);
            else if (outRate <= 655350.0) w = flac.createWriterFor (stream.get(), outRate, (unsigned) chans, bits, {}, 5);
            if (w == nullptr) { err = "Could not write " + juce::String (BounceFormat::typeName (format.kind)) + " at " + juce::String (bits) + "-bit"; return false; }
            stream.release();
            writers.emplace_back (w);
        }
        const bool resample = std::abs (outRate - sr) > 0.5;
        constexpr int chunk = 32768;
        std::array<mdaw::StreamResampler, 2> rs;
        if (resample) for (auto& r : rs) r.init (sr, outRate, chunk);
        juce::AudioBuffer<float> in (2, chunk);
        std::array<std::vector<float>, 2> res;
        for (auto& v : res) v.resize ((size_t) rs[0].maxOut (chunk) + 64);
        const int64_t wantOut = (int64_t) std::llround ((double) rd->lengthInSamples * outRate / sr);
        int64_t written = 0;
        const bool dither = bits == 16 && ! mp3;
        auto emit = [&] (const float* l, const float* r, int n)
        {
            n = (int) std::min<int64_t> (n, wantOut - written);
            if (n <= 0) return;
            juce::AudioBuffer<float> o (2, n);
            for (int i = 0; i < n; ++i)
            {
                float a = l[i], b = r[i];
                if (format.channels == BounceFormat::mono) a = b = 0.5f * (a + b);   // both sides into one, at their average
                if (dither)
                {
                    const float lsb = 1.0f / 32768.0f;
                    a += (rnd.nextFloat() - rnd.nextFloat()) * lsb;
                    b += (rnd.nextFloat() - rnd.nextFloat()) * lsb;
                }
                o.setSample (0, i, a); o.setSample (1, i, b);
            }
            if (files == 2)
            {
                const float* lc[] = { o.getReadPointer (0) }; const float* rc[] = { o.getReadPointer (1) };
                writers[0]->writeFromFloatArrays (lc, 1, n);
                writers[1]->writeFromFloatArrays (rc, 1, n);
            }
            else
            {
                const float* both[] = { o.getReadPointer (0), o.getReadPointer (1) };
                writers[0]->writeFromFloatArrays (both, chans, n);
            }
            written += n;
        };
        for (int64_t pos = 0; pos < rd->lengthInSamples; pos += chunk)
        {
            const int n = (int) std::min<int64_t> (chunk, rd->lengthInSamples - pos);
            rd->read (&in, 0, n, pos, true, true);
            if (! resample) { emit (in.getReadPointer (0), in.getReadPointer (1), n); continue; }
            const int got = rs[0].process (in.getReadPointer (0), n, res[0].data(), (int) res[0].size());
            rs[1].process (in.getReadPointer (1), n, res[1].data(), (int) res[1].size());
            emit (res[0].data(), res[1].data(), got);
        }
        if (resample)
        {   // the resampler's last few samples
            std::vector<float> z (64, 0.0f);
            while (written < wantOut)
            {
                const int got = rs[0].process (z.data(), (int) z.size(), res[0].data(), (int) res[0].size());
                rs[1].process (z.data(), (int) z.size(), res[1].data(), (int) res[1].size());
                if (got <= 0) break;
                emit (res[0].data(), res[1].data(), got);
            }
        }
        writers.clear();
        if (mp3)
            for (size_t k = 0; k < outs.size(); ++k)
            {
                const bool ok = mp3::encode (outs[k], finals[k], format.mp3Kbps, err, format.tags);
                outs[k].deleteFile();
                if (! ok) return false;
            }
        return true;
    }
};

// An instrument rendered to audio tracks: its raw output (before its strip), one WAV per chosen output, faster than
// real time. A multi-out instrument (a drum sampler) can give each of its outputs, kick, snare, hats, toms,
// overheads..., a track of its own, stereo or mono. The files go in the reel folder; the caller puts them on new tracks.
class InstrumentRender final : public RenderPass
{
public:
    // one track to make: a bus of the instrument (0 = its main output), as stereo, or mono: both sides summed
    // (channel -1) or one side only (0 or 1)
    struct Out { juce::String name; int bus = 0; bool mono = false; int channel = -1; int left = 0, right = 1; };
    InstrumentRender (Console& c, int instrument, int64_t from, int64_t to, double tailSeconds, std::vector<Out> outs, bool allOutputs)
        : console (c), index (instrument), start0 (from), end0 (to), tail (tailSeconds), wanted (std::move (outs)), multi (allOutputs) {}

    bool start (juce::String& err)
    {
        if (console.deck.isRolling()) { err = "Stop the tape first."; return false; }
        if (index < 0 || index >= (int) console.instruments.size()) { err = "No such instrument track."; return false; }
        if (FreezeRender::frozen (console, { Console::FreezeRef::instrument, index })) { err = "Unfreeze the track first."; return false; }
        unit = console.instruments[(size_t) index].src->unit();
        if (unit == nullptr) { err = "The track has no instrument loaded."; return false; }
        if (end0 <= start0) { err = "There is nothing to render."; return false; }
        if (wanted.empty()) { err = "Choose at least one output."; return false; }
        sr = console.engine.sampleRate();
        block = std::min (console.engine.blockSize(), mdaw::kMaxBlock);
        if (multi) unit->setAllOutputs (true);
        console.engine.prepare (sr, block);   // the instrument starts from silence, with its outputs as asked
        const int chans = unit->plugin->getTotalNumOutputChannels();
        const auto have = unit->outputs();
        for (auto& o : wanted)
        {
            const auto it = std::find_if (have.begin(), have.end(), [&o] (const Vst3Unit::Output& h) { return h.bus == o.bus; });
            if (it == have.end()) { err = "The instrument did not turn on its output " + o.name + "."; restore(); return false; }
            if (it->channels == 1) { o.left = it->first; o.right = -1; }
            else if (o.mono && o.channel >= 0) { o.left = it->first + std::min (o.channel, it->channels - 1); o.right = -1; }
            else { o.left = it->first; o.right = it->first + 1; }
        }
        juce::ignoreUnused (chans);
        cap.setSize (std::max (2, chans), block);
        cap.clear();
        console.deck.ensureFolder();
        const auto folder = console.deck.reelFolder();
        folder.createDirectory();
        const auto stem = juce::File::createLegalFileName (unit->name());
        for (auto& o : wanted)
        {
            auto f = folder.getNonexistentChildFile (stem + " - " + juce::File::createLegalFileName (o.name), ".wav", false);
            auto stream = f.createOutputStream();
            juce::WavAudioFormat wav;
            std::unique_ptr<juce::AudioFormatWriter> w;
            const bool stereo = ! o.mono && o.right >= 0;
            if (stream != nullptr) w.reset (wav.createWriterFor (stream.get(), sr, stereo ? 2u : 1u, 32, {}, 0));
            if (w == nullptr) { err = "Could not write " + f.getFullPathName(); restore(); return false; }
            stream.release();
            files.push_back (f);
            writers.push_back (std::move (w));
        }
        savedPosition = console.deck.transport.position.load();
        savedLoop = console.deck.transport.loopOn.load();
        console.deck.transport.loopOn = false;
        renderutil::setTimeouts (console, 5000);
        unit->capture = &cap;
        console.commit();
        latency = std::max (0, unit->latency());
        length = (end0 - start0) + (int64_t) (tail * sr);
        console.deck.transport.position = start0;
        console.deck.transport.state = Transport::playing;
        return true;
    }

    bool run (const std::function<bool (double)>& progress = {}) override
    {
        std::vector<float> zeros ((size_t) block, 0.0f), outL ((size_t) block), outR ((size_t) block), mono ((size_t) block);
        std::vector<const float*> ins ((size_t) Console::kDeviceInputs, zeros.data());
        float* outs[] = { outL.data(), outR.data() };
        const int64_t total = length + latency;
        int64_t skip = latency;   // the instrument's own delay: its first samples are from before the start
        for (int64_t pos = 0; pos < total; pos += block)
        {
            const int n = (int) std::min<int64_t> (block, total - pos);
            cap.clear (0, n);
            console.engine.process (ins.data(), (int) ins.size(), outs, 2, n);
            console.deck.transport.advance (n);
            const int s = (int) std::min<int64_t> (skip, n);
            skip -= s;
            if (n > s)
                for (size_t k = 0; k < wanted.size(); ++k)
                {
                    const auto& o = wanted[k];
                    const float* l = cap.getReadPointer (o.left) + s;
                    if (o.right < 0) { const float* w[] = { l }; writers[k]->writeFromFloatArrays (w, 1, n - s); }
                    else
                    {
                        const float* r = cap.getReadPointer (o.right) + s;
                        if (o.mono)
                        {
                            for (int i = 0; i < n - s; ++i) mono[(size_t) i] = 0.5f * (l[i] + r[i]);
                            const float* w[] = { mono.data() };
                            writers[k]->writeFromFloatArrays (w, 1, n - s);
                        }
                        else { const float* w[] = { l, r }; writers[k]->writeFromFloatArrays (w, 2, n - s); }
                    }
                    for (int i = 0; i < n - s; ++i) peak = std::max (peak, std::abs (l[i]));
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
        writers.clear();
        restore();
        if (cancelled) { for (auto& f : files) f.deleteFile(); return false; }
        for (auto& f : files) if (! f.existsAsFile()) { err = "Could not write " + f.getFullPathName(); return false; }
        return true;
    }

    const std::vector<juce::File>& outputFiles() const { return files; }
    const std::vector<Out>& outputs() const { return wanted; }
    int64_t startSample() const { return start0; }
    float peakLevel() const { return peak; }

private:
    void restore()
    {
        if (unit == nullptr) return;
        unit->capture = nullptr;
        if (multi) { unit->setAllOutputs (false); console.engine.prepare (sr, block); }
        console.commit();
    }
    Console& console;
    int index;
    int64_t start0, end0;
    double tail, sr = 48000.0;
    std::vector<Out> wanted;
    bool multi;
    std::shared_ptr<Vst3Unit> unit;
    juce::AudioBuffer<float> cap;
    std::vector<juce::File> files;
    std::vector<std::unique_ptr<juce::AudioFormatWriter>> writers;
    int block = 512, latency = 0;
    int64_t length = 0, savedPosition = 0;
    bool savedLoop = false, cancelled = false;
    float peak = 0.0f;
};
