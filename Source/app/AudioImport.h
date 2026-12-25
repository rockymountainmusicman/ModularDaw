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
        const int64_t total = in->lengthInSamples, wanted = (int64_t) std::llround ((double) total / ratio);
        // the resampler needs a little input ahead: the file runs on into silence so its last samples come out too
        std::vector<float> carry;
        while (written < wanted)
        {
            const int n = (int) std::min<int64_t> (kChunk, std::max<int64_t> (0, total - pos));
            inBuf.clear();
            if (n > 0)
            {
                in->read (&inBuf, 0, n, pos, true, chans > 1);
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
