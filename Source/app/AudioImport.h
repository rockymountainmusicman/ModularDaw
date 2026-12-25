#pragma once
// Bringing audio files onto the reel (a drop from the desktop, Import audio..., or a bounce brought back in).
// Any file the computer can decode works: WAV, AIFF, FLAC, OGG and MP3 everywhere, and also M4A / AAC, WMA and the
// sound of a video through the system's own decoder (Windows Media Foundation on Windows, Core Audio on a Mac).
// Each file is converted to the session's own settings: its sample rate (a high-quality windowed-sinc resampler, so
// pitch and length stay right) and its recording format (16, 24 or 32-bit float WAV), stereo stays stereo and mono
// stays mono. The copy goes in the session's reel folder (Imported), so the session has everything it needs; the
// original file is never touched.
#include <juce_audio_formats/juce_audio_formats.h>
#include "TapeDeck.h"

namespace audioimport
{
    inline juce::AudioFormatManager& formats()
    {
        static juce::AudioFormatManager fm;
        static const bool ready = [] { fm.registerBasicFormats(); return true; }();
        juce::ignoreUnused (ready);
        return fm;
    }

    // could this be audio we can read? (by its name: a drop is accepted, then each file is really tried)
    inline bool looksLikeAudio (const juce::String& path)
    {
        static const juce::StringArray ext { "wav", "wave", "bwf", "aif", "aiff", "aifc", "flac", "ogg", "oga", "mp3", "m4a", "aac",
                                             "mp4", "m4v", "mov", "wma", "wmv", "caf", "opus", "3gp", "amr", "rf64", "w64", "au", "snd", "alac", "wv" };
        return ext.contains (juce::File (path).getFileExtension().trimCharactersAtStart ("."), true);
    }

    struct Result { juce::File file; int64_t length = 0; juce::String problem; };

    // An MP3 starts with the encoder's lead-in (its delay, plus the decoder's own 529 samples) and ends with padding:
    // silence that was never in the song, which put a gap ahead of every imported MP3. Most encoders (LAME and the
    // ones built on it) write how much in a tag in the first frame; this reads it. Returns {lead-in, padding} in
    // samples at the file's rate, or {0, 0} when the file is not an MP3 or has no such tag.
    inline std::pair<int64_t, int64_t> mp3Gap (const juce::File& f)
    {
        if (! f.hasFileExtension ("mp3")) return { 0, 0 };
        juce::MemoryBlock mb;
        {
            juce::FileInputStream in (f);
            if (! in.openedOk()) return { 0, 0 };
            in.readIntoMemoryBlock (mb, 1 << 20);
        }
        const auto* d = static_cast<const uint8_t*> (mb.getData());
        const size_t n = mb.getSize();
        size_t at = 0;
        while (at + 10 <= n && d[at] == 'I' && d[at + 1] == 'D' && d[at + 2] == '3')   // ID3v2 tags first
        {
            const size_t size = ((size_t) (d[at + 6] & 0x7f) << 21) | ((size_t) (d[at + 7] & 0x7f) << 14)
                              | ((size_t) (d[at + 8] & 0x7f) << 7) | (size_t) (d[at + 9] & 0x7f);
            at += 10 + size + ((d[at + 5] & 0x10) ? 10 : 0);
        }
        while (at + 4 <= n && ! (d[at] == 0xff && (d[at + 1] & 0xe0) == 0xe0)) ++at;   // the first frame
        if (at + 4 > n) return { 0, 0 };
        const int version = (d[at + 1] >> 3) & 3;   // 3 = MPEG 1
        const int layer = (d[at + 1] >> 1) & 3;     // 1 = Layer III
        if (layer != 1 || version == 1) return { 0, 0 };
        const bool mono = ((d[at + 3] >> 6) & 3) == 3;
        const size_t side = version == 3 ? (mono ? 17 : 32) : (mono ? 9 : 17);
        size_t x = at + 4 + side;
        if (x + 8 > n) return { 0, 0 };
        const bool xing = (d[x] == 'X' && d[x + 1] == 'i' && d[x + 2] == 'n' && d[x + 3] == 'g') || (d[x] == 'I' && d[x + 1] == 'n' && d[x + 2] == 'f' && d[x + 3] == 'o');
        if (! xing) return { 0, 0 };
        const uint32_t flags = ((uint32_t) d[x + 4] << 24) | ((uint32_t) d[x + 5] << 16) | ((uint32_t) d[x + 6] << 8) | d[x + 7];
        x += 8 + ((flags & 1) ? 4 : 0) + ((flags & 2) ? 4 : 0) + ((flags & 4) ? 100 : 0) + ((flags & 8) ? 4 : 0);
        if (x + 24 > n) return { 0, 0 };
        // the encoder's tag: a 9-character name, then at 21 the delay and padding, 12 bits each
        const auto* t = d + x;
        const bool named = std::isalpha (t[0]) && std::isalpha (t[1]) && std::isalpha (t[2]);
        if (! named) return { 0, 0 };
        const int64_t delay = ((int64_t) t[21] << 4) | (t[22] >> 4), pad = ((int64_t) (t[22] & 0x0f) << 8) | t[23];
        if (delay <= 0 || delay > 4000 || pad > 4000) return { 0, 0 };
        return { delay + 529, std::max<int64_t> (0, pad - 529) };
    }

    // converts src for a session at rate (samples per second) and bits (16, 24 or 32 float). progress: 0 to 1, and
    // returns false to cancel. Message or background thread.
    inline Result convert (const juce::File& src, const juce::File& folder, double rate, int bits,
                           const std::function<bool (double)>& progress = {})
    {
        Result r;
        std::unique_ptr<juce::AudioFormatReader> in (formats().createReaderFor (src));
        if (in == nullptr)
        {
            r.problem = src.getFileName() + ": not a sound file this computer can read (or it has no audio in it)";
            return r;
        }
        if (in->lengthInSamples <= 0 || in->numChannels == 0) { r.problem = src.getFileName() + ": there is no audio in it"; return r; }
        const int chans = (int) std::min (2u, in->numChannels);   // the reel's tracks are mono or stereo
        const double ratio = in->sampleRate / rate;               // input samples per output sample
        folder.createDirectory();
        r.file = folder.getNonexistentChildFile (juce::File::createLegalFileName (src.getFileNameWithoutExtension()), ".wav", true);
        juce::WavAudioFormat wav;
        auto os = std::make_unique<juce::FileOutputStream> (r.file);
        if (! os->openedOk()) { r.problem = "Could not write " + r.file.getFullPathName(); return r; }
        std::unique_ptr<juce::AudioFormatWriter> out (wav.createWriterFor (os.get(), rate, (unsigned int) chans, bits == 16 ? 16 : bits == 32 ? 32 : 24, {}, 0));
        if (out == nullptr) { r.problem = "Could not write " + r.file.getFileName(); r.file.deleteFile(); r.file = juce::File(); return r; }
        os.release();

        constexpr int kChunk = 32768;
        juce::AudioBuffer<float> inBuf (chans, kChunk), outBuf (chans, (int) std::ceil (kChunk / ratio) + 64);
        std::vector<juce::WindowedSincInterpolator> interp ((size_t) chans);
        const bool same = std::abs (ratio - 1.0) < 1.0e-9;
        int64_t pos = 0, written = 0;
        // an MP3's lead-in and padding are left out, so the song starts on the first sample (mp3Gap)
        const auto [lead, tail] = mp3Gap (src);
        const int64_t skip = lead < in->lengthInSamples / 2 ? lead : 0;
        const int64_t total = std::max<int64_t> (1, in->lengthInSamples - skip - (skip > 0 ? tail : 0)),
                      wanted = (int64_t) std::llround ((double) total / ratio);
        // the resampler needs a little input ahead: the file runs on into silence so its last samples come out too
        std::vector<float> carry;
        while (written < wanted)
        {
            const int n = (int) std::min<int64_t> (kChunk, std::max<int64_t> (0, total - pos));
            inBuf.clear();
            if (n > 0)
            {
                in->read (&inBuf, 0, n, pos + skip, true, chans > 1);
                if (in->numChannels == 1 && chans > 1) inBuf.copyFrom (1, 0, inBuf, 0, 0, n);
            }
            pos += kChunk;
            int made = 0;
            if (same) { made = kChunk; for (int c = 0; c < chans; ++c) outBuf.copyFrom (c, 0, inBuf, c, 0, std::min (kChunk, outBuf.getNumSamples())); }
            else
            {
                const int want = (int) std::floor ((double) kChunk / ratio);
                for (int c = 0; c < chans; ++c)
                    interp[(size_t) c].process (ratio, inBuf.getReadPointer (c), outBuf.getWritePointer (c), want, kChunk, 0);
                made = want;
            }
            const int keep = (int) std::min<int64_t> (made, wanted - written);
            if (keep <= 0) break;
            out->writeFromAudioSampleBuffer (outBuf, 0, keep);
            written += keep;
            if (progress && ! progress ((double) written / (double) std::max<int64_t> (1, wanted)))
            {
                out.reset();
                r.file.deleteFile();
                r = {};
                r.problem = "cancelled";
                return r;
            }
            if (pos > total + kChunk * 2) break;   // never runs away
        }
        out.reset();
        r.length = written;
        return r;
    }
}
