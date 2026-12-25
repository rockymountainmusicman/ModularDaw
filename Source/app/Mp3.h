#pragma once
// MP3 for bounces, with the Shine encoder (fixed-point MPEG-1 layer III, LGPL; fetched by CMake, see README).
// The mix is bounced to a WAV first; this turns it into a constant-bitrate MP3 beside it. Shine takes 32, 44.1 or
// 48 kHz: a session at another rate is resampled to 48 kHz (or 44.1 kHz from 88.2) on the way. 16-bit with TPDF dither.
#include <juce_audio_formats/juce_audio_formats.h>
#include <random>
extern "C"
{
   #include <layer3.h>
}

namespace mp3
{
    // the details box (Umberto, December 23): what music players show for the song
    struct Tags
    {
        juce::String artist, title, genre, year, style;
        bool empty() const { return artist.isEmpty() && title.isEmpty() && genre.isEmpty() && year.isEmpty() && style.isEmpty(); }
    };

    // an ID3v2.3 tag for the front of the file: artist (TPE1), title (TIT2), genre (TCON), year (TYER) and the style
    // as the comment (COMM), the text in UTF-16 so any name comes through
    inline juce::MemoryBlock id3 (const Tags& t)
    {
        juce::MemoryOutputStream frames;
        auto utf16 = [] (juce::MemoryOutputStream& o, const juce::String& s)
        {
            o.writeByte ((char) 0xff); o.writeByte ((char) 0xfe);   // little-endian BOM
            for (auto p = s.toUTF16(); *p != 0; ++p) o.writeShort ((short) *p);
        };
        auto frame = [&] (const char* id, const juce::MemoryBlock& body)
        {
            frames.write (id, 4);
            frames.writeIntBigEndian ((int) body.getSize());
            frames.writeShort (0);
            frames.write (body.getData(), body.getSize());
        };
        auto text = [&] (const char* id, const juce::String& v)
        {
            if (v.trim().isEmpty()) return;
            juce::MemoryOutputStream b; b.writeByte (1); utf16 (b, v.trim());
            frame (id, b.getMemoryBlock());
        };
        text ("TPE1", t.artist); text ("TIT2", t.title); text ("TCON", t.genre); text ("TYER", t.year);
        if (t.style.trim().isNotEmpty())
        {
            juce::MemoryOutputStream b; b.writeByte (1); b.write ("eng", 3);
            utf16 (b, {}); b.writeShort (0);                  // an empty description, ended
            utf16 (b, "Style: " + t.style.trim());
            frame ("COMM", b.getMemoryBlock());
        }
        juce::MemoryOutputStream tag;
        if (frames.getDataSize() == 0) return {};
        tag.write ("ID3", 3); tag.writeByte (3); tag.writeByte (0); tag.writeByte (0);
        const auto n = (uint32_t) frames.getDataSize();
        for (int sh : { 21, 14, 7, 0 }) tag.writeByte ((char) ((n >> sh) & 0x7f));   // size, 7 bits a byte
        tag.write (frames.getData(), frames.getDataSize());
        return tag.getMemoryBlock();
    }

    inline bool encode (const juce::File& wavIn, const juce::File& mp3Out, int kbps, juce::String& err, const Tags& tags = {})
    {
        juce::AudioFormatManager fm; fm.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> rd (fm.createReaderFor (wavIn));
        if (rd == nullptr) { err = "Could not read the bounce back for MP3."; return false; }
        const double inRate = rd->sampleRate;
        const int outRate = (inRate == 32000.0 || inRate == 44100.0 || inRate == 48000.0) ? (int) inRate
                          : std::fmod (inRate, 44100.0) == 0.0 ? 44100 : 48000;
        const int chans = rd->numChannels >= 2 ? 2 : 1;
        shine_config_t cfg;
        shine_set_config_mpeg_defaults (&cfg.mpeg);
        cfg.wave.channels = chans == 2 ? PCM_STEREO : PCM_MONO;
        cfg.wave.samplerate = outRate;
        cfg.mpeg.bitr = kbps;
        cfg.mpeg.mode = chans == 2 ? JOINT_STEREO : MONO;
        if (shine_check_config (outRate, kbps) < 0) { err = "MP3 can't be made at " + juce::String (kbps) + " kbps and " + juce::String (outRate) + " Hz."; return false; }
        shine_t enc = shine_initialise (&cfg);
        if (enc == nullptr) { err = "The MP3 encoder would not start."; return false; }
        juce::FileOutputStream out (mp3Out);
        if (! out.openedOk()) { shine_close (enc); err = "Could not write " + mp3Out.getFullPathName(); return false; }
        out.setPosition (0); out.truncate();
        if (! tags.empty()) { const auto t = id3 (tags); out.write (t.getData(), t.getSize()); }

        const int frame = shine_samples_per_pass (enc);
        const double ratio = inRate / (double) outRate;
        std::vector<juce::LagrangeInterpolator> interp ((size_t) chans);
        juce::AudioBuffer<float> in (chans, 8192);
        std::vector<std::vector<float>> pending ((size_t) chans);   // resampled, waiting to fill a frame
        std::vector<std::vector<float>> carry ((size_t) chans);     // read, waiting to be resampled
        std::vector<std::vector<int16_t>> pcm ((size_t) chans, std::vector<int16_t> ((size_t) frame));
        std::mt19937 rng (1234);
        std::uniform_real_distribution<float> u (-0.5f, 0.5f);
        bool ok = true;
        auto writeFrames = [&] (bool flushAll)
        {
            while ((int) pending[0].size() >= frame || (flushAll && ! pending[0].empty()))
            {
                const int n = std::min (frame, (int) pending[0].size());
                int16_t* ptrs[2] = { nullptr, nullptr };
                for (int c = 0; c < chans; ++c)
                {
                    for (int i = 0; i < frame; ++i)
                    {
                        const float v = i < n ? pending[(size_t) c][(size_t) i] : 0.0f;
                        const float d = v * 32767.0f + u (rng) + u (rng);   // TPDF dither
                        pcm[(size_t) c][(size_t) i] = (int16_t) juce::jlimit (-32768.0f, 32767.0f, std::round (d));
                    }
                    pending[(size_t) c].erase (pending[(size_t) c].begin(), pending[(size_t) c].begin() + n);
                    ptrs[c] = pcm[(size_t) c].data();
                }
                int written = 0;
                if (auto* data = shine_encode_buffer (enc, ptrs, &written); data != nullptr && written > 0)
                    ok = ok && out.write (data, (size_t) written);
            }
        };
        for (juce::int64 pos = 0; pos < rd->lengthInSamples && ok; pos += in.getNumSamples())
        {
            const int n = (int) std::min<juce::int64> (in.getNumSamples(), rd->lengthInSamples - pos);
            rd->read (&in, 0, n, pos, true, chans == 2);
            for (int c = 0; c < chans; ++c)
            {
                auto& p = pending[(size_t) c];
                if (outRate == (int) inRate) p.insert (p.end(), in.getReadPointer (c), in.getReadPointer (c) + n);
                else
                {
                    // the input waiting to be resampled carries over between chunks, so nothing is lost at the joins
                    auto& q = carry[(size_t) c];
                    q.insert (q.end(), in.getReadPointer (c), in.getReadPointer (c) + n);
                    const int outN = (int) std::floor ((double) ((int) q.size() - 8) / ratio);
                    if (outN <= 0) continue;
                    const size_t at = p.size();
                    p.resize (at + (size_t) outN);
                    const int used = interp[(size_t) c].process (ratio, q.data(), p.data() + at, outN);
                    q.erase (q.begin(), q.begin() + std::min ((int) q.size(), used));
                }
            }
            writeFrames (false);
        }
        writeFrames (true);
        int written = 0;
        if (auto* data = shine_flush (enc, &written); data != nullptr && written > 0) ok = ok && out.write (data, (size_t) written);
        shine_close (enc);
        out.flush();
        if (! ok) err = "Could not write " + mp3Out.getFullPathName() + " (is the disk full?)";
        return ok;
    }
}
