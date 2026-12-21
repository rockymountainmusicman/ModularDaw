#pragma once

// The click track: a metronome that follows the session tempo and time signature, heard only on the monitors (it is
// added to the interface outputs after the console, so bounces, freezes and renders never have it in them).
//
//   when       off, while recording (and its count-in), or while playing and recording
//   sound      wood block, beep, cowbell, stick, hi-hat, or kick & hat (the accent is the kick); every sound has its
//              own accent (higher and brighter), beat and subdivision voices, made here at the interface's rate
//   pattern    per beat of the bar: off, beat or accent (beat 1 accented to start with), up to 16 beats
//   subdivide  none, 8ths, triplets or 16ths, at their own (softer) level
//   level      -40 to +6 dB; accent adds 0 to +12 dB more; subdivisions sit 0 to -24 dB under the beat
//   count-in   0 to 16 bars of click before recording starts (Rec from a stop), time to get from the console to
//              the kit; with countOnly the click goes quiet the moment the take starts (a drum plugin's own click
//              can take over then, since it only runs once the tape rolls)
//   output     the main outputs, outputs 3-4 only (a headphone feed), or both
//
// Audio thread: process() adds the clicks for a block of tape; countIn() runs the count before a take.
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <vector>

namespace mdaw
{
class Metronome
{
public:
    static constexpr int kMaxBeats = 16, kSounds = 6;
    enum When { off = 0, recordOnly = 1, always = 2 };
    enum Hit { none = 0, beat = 1, accent = 2 };
    enum Output { mainOuts = 0, cueOuts = 1, bothOuts = 2 };

    std::atomic<int> when { recordOnly }, sound { 0 }, subdivide { 1 }, countInBars { 1 }, output { mainOuts };
    std::atomic<float> levelDb { -6.0f }, accentDb { 4.0f }, subDb { -9.0f };
    std::atomic<bool> countOnly { false };   // the click only during the count-in, quiet once recording starts
    // the count-off: the last two bars of the count-in become accent beeps, half notes then quarter notes
    // ("1 ... 2 ... 1 2 3 4"), so you know the take is coming whatever the click's own sound is
    std::atomic<bool> countOff { false };
    std::array<std::atomic<int>, kMaxBeats> pattern {};

    // for the UI: the beat that sounded last (0-based, -1 = none yet) and a counter that moves on every beat
    std::atomic<int> lastBeat { -1 };
    std::atomic<uint32_t> beatCount { 0 };

    Metronome() { resetPattern(); }

    void resetPattern() { for (size_t i = 0; i < pattern.size(); ++i) pattern[i] = i == 0 ? accent : beat; }

    template <typename V> void visit (V&& v)
    {
        static const char* names[kMaxBeats] = { "b1", "b2", "b3", "b4", "b5", "b6", "b7", "b8", "b9", "b10", "b11", "b12", "b13", "b14", "b15", "b16" };
        v ("when", when); v ("sound", sound); v ("subdivide", subdivide); v ("countIn", countInBars); v ("output", output);
        v ("level", levelDb); v ("accent", accentDb); v ("sub", subDb); v ("countOnly", countOnly); v ("countOff", countOff);
        for (int i = 0; i < kMaxBeats; ++i) v (names[i], pattern[(size_t) i]);
    }

    static const char* soundName (int s)
    {
        static const char* n[kSounds] = { "Wood block", "Beep", "Cowbell", "Stick", "Hi-hat", "Kick & hat" };
        return n[std::clamp (s, 0, kSounds - 1)];
    }

    // message thread (or audio start): makes every voice at this rate
    void prepare (double sampleRate)
    {
        sr = sampleRate > 0 ? sampleRate : 48000.0;
        for (int s = 0; s < kSounds; ++s)
            for (int v = 0; v < 3; ++v) voices[(size_t) s][(size_t) v] = make (s, v);
        playing = nullptr; playPos = 0;
    }

    // audio thread: adds the clicks for the tape from position for n samples, if the click is wanted now.
    // rolling: 0 stopped, 1 playing, 2 recording (Transport::State)
    void process (float* const* out, int numOut, int n, int64_t position, int rolling, double bpm, int num, int den)
    {
        const int w = when.load();
        const bool on = countOnly.load() ? false : w == always ? rolling != 0 : w == recordOnly ? rolling == 2 : false;
        if (on) ticks (out, numOut, n, (double) position, bpm, num, den);
        else if (playing != nullptr) tail (out, numOut, n);   // let a hit ring out
    }

    // ---- count-in: the message thread starts it, the audio thread counts it down ----
    // samples of count for bars bars at this tempo (0 = no count-in)
    int64_t countInLength (double bpm, int num, int den) const
    {
        return (int64_t) std::llround (std::clamp (countInBars.load(), 0, 16) * std::max (1, num) * beatLength (bpm, den));
    }
    void startCountIn (int64_t samples) { countTotal = samples; countLeft = samples; }
    void cancelCountIn() { countLeft = 0; countTotal = 0; }
    bool counting() const { return countLeft.load() > 0; }
    int64_t countRemaining() const { return countLeft.load(); }
    // audio thread: the count for n samples (n no more than countRemaining()); true when the count is over
    bool countIn (float* const* out, int numOut, int n, double bpm, int num, int den)
    {
        const int64_t left = countLeft.load();
        if (left <= 0) return true;
        ticks (out, numOut, n, (double) (countTotal - left), bpm, num, den, true);
        countLeft = std::max<int64_t> (0, left - n);
        return countLeft.load() == 0;
    }

    // the length of one beat (the time signature's lower note) in samples
    double beatLength (double bpm, int den) const { return sr * 60.0 / std::clamp (bpm, 20.0, 400.0) * 4.0 / std::max (1, den); }

private:
    double sr = 48000.0;
    std::array<std::array<std::vector<float>, 3>, kSounds> voices;   // [sound][0 accent, 1 beat, 2 subdivision]
    const std::vector<float>* playing = nullptr;
    size_t playPos = 0;
    float playGain = 0;
    std::atomic<int64_t> countLeft { 0 };
    int64_t countTotal = 0;

    static float dbToGain (float db) { return std::pow (10.0f, db / 20.0f); }

    void ticks (float* const* out, int numOut, int n, double from, double bpm, int num, int den, bool counting = false)
    {
        num = std::clamp (num, 1, kMaxBeats);
        const int sub = std::clamp (subdivide.load(), 1, 4);
        const double tick = beatLength (bpm, den) / sub;
        int64_t k = (int64_t) std::ceil (from / tick - 1.0e-9);
        int at = 0;
        for (;;)
        {
            const double t = (double) k * tick;
            const int start = (int) std::llround (t - from);
            if (start >= n) break;
            if (start >= at) { mix (out, numOut, at, start - at); at = start; }
            const int64_t beatIndex = k / sub;
            const bool onBeat = k % sub == 0;
            const int inBar = (int) (beatIndex % num);
            if (counting && countOff.load())
            {
                const int64_t bars = std::max<int64_t> (1, (int64_t) std::llround ((double) countTotal / (tick * sub * num)));
                const int64_t bar = beatIndex / num;
                if (bar >= bars - 2)   // the count-off bars: beeps only, no subdivisions
                {
                    const bool beep = onBeat && (bar == bars - 1 || inBar % 2 == 0);
                    if (beep)
                    {
                        playing = &voices[1][0];   // the accent beep
                        playPos = 0; playGain = dbToGain (levelDb.load() + accentDb.load());
                        lastBeat = inBar; beatCount.fetch_add (1);
                    }
                    ++k;
                    continue;
                }
            }
            const int p = pattern[(size_t) inBar].load();
            if (p != none || ! onBeat)
            {
                int voice = 2;
                float db = levelDb.load() + subDb.load();
                if (onBeat)
                {
                    voice = p == accent || (counting && inBar == 0 && p != none) ? 0 : 1;
                    db = levelDb.load() + (voice == 0 ? accentDb.load() : 0.0f);
                    lastBeat = inBar; beatCount.fetch_add (1);
                }
                if (! onBeat && p == none) { ++k; continue; }   // a silent beat keeps its subdivisions quiet too
                playing = &voices[(size_t) std::clamp (sound.load(), 0, kSounds - 1)][(size_t) voice];
                playPos = 0; playGain = dbToGain (db);
            }
            ++k;
        }
        mix (out, numOut, at, n - at);
    }

    void tail (float* const* out, int numOut, int n) { mix (out, numOut, 0, n); }

    void mix (float* const* out, int numOut, int from, int len)
    {
        if (playing == nullptr || len <= 0) return;
        const int o = output.load();
        const size_t left = playing->size() - playPos;
        const int count = (int) std::min<size_t> ((size_t) len, left);
        for (int c = 0; c < numOut; ++c)
        {
            const bool wanted = (c < 2 && o != cueOuts) || ((c == 2 || c == 3) && o != mainOuts);
            if (! wanted || out[c] == nullptr) continue;
            float* d = out[c] + from;
            for (int i = 0; i < count; ++i) d[i] += (*playing)[playPos + (size_t) i] * playGain;
        }
        playPos += (size_t) count;
        if (playPos >= playing->size()) playing = nullptr;
    }

    // one voice: v 0 accent, 1 beat, 2 subdivision
    std::vector<float> make (int s, int v) const
    {
        constexpr double pi = 3.14159265358979323846;
        const double len = s == 2 ? 0.16 : s == 5 && v == 0 ? 0.22 : s == 4 ? (v == 0 ? 0.09 : 0.05) : 0.06;
        std::vector<float> b ((size_t) (len * sr));
        uint32_t seed = 22222u + (uint32_t) (s * 7 + v);
        auto noise = [&seed] { seed = seed * 1664525u + 1013904223u; return (float) ((double) (seed >> 8) / 8388608.0 - 1.0); };
        float hp = 0, prev = 0, bp1 = 0, bp2 = 0;
        double ph = 0, ph2 = 0;
        const double pitch = v == 0 ? 1.33 : v == 2 ? 0.92 : 1.0;
        for (size_t i = 0; i < b.size(); ++i)
        {
            const double t = (double) i / sr;
            double x = 0;
            switch (s)
            {
                case 0:   // wood block: a knock with a hollow ring
                {
                    const double f = 1150.0 * pitch;
                    ph += 2 * pi * f / sr; ph2 += 2 * pi * f * 2.73 / sr;
                    x = std::exp (-t * 95) * (std::sin (ph) + 0.35 * std::sin (ph2) * std::exp (-t * 180));
                    break;
                }
                case 1:   // beep: a clean tone with a soft start
                {
                    const double f = (v == 0 ? 1500.0 : v == 2 ? 880.0 : 1000.0);
                    ph += 2 * pi * f / sr;
                    x = std::sin (ph) * std::min (1.0, t / 0.002) * (t < 0.035 ? 1.0 : std::exp (-(t - 0.035) * 400));
                    break;
                }
                case 2:   // cowbell: two clanging partials, a short body and a ring
                {
                    const double f = 560.0 * pitch;
                    ph += 2 * pi * f / sr; ph2 += 2 * pi * f * 1.48 / sr;
                    auto sq = [] (double p) { return std::tanh (3.0 * std::sin (p)); };
                    x = 0.5 * (sq (ph) + sq (ph2)) * (0.65 * std::exp (-t * 60) + 0.35 * std::exp (-t * 14));
                    break;
                }
                case 3:   // stick: a sharp rim click
                {
                    const float nz = noise();
                    hp = 0.6f * (hp + nz - prev); prev = nz;
                    ph += 2 * pi * 2400.0 * pitch / sr;
                    x = std::exp (-t * 260) * (0.8 * hp + 0.5 * std::sin (ph));
                    break;
                }
                case 4:   // hi-hat: bright noise
                {
                    const float nz = noise();
                    hp = 0.92f * (hp + nz - prev); prev = nz;
                    bp1 += 0.5f * (hp - bp1); bp2 = hp - bp1;   // a little more top
                    x = std::exp (-t * (v == 0 ? 38 : 70)) * (0.6 * hp + 0.4 * bp2);
                    break;
                }
                default:  // kick & hat: the accent is a kick (a falling sine), the rest a hat
                {
                    if (v == 0)
                    {
                        const double f = 48.0 + 110.0 * std::exp (-t * 30);
                        ph += 2 * pi * f / sr;
                        x = 1.3 * std::sin (ph) * std::exp (-t * 14) + (t < 0.003 ? 0.3 * noise() : 0.0);
                    }
                    else
                    {
                        const float nz = noise();
                        hp = 0.92f * (hp + nz - prev); prev = nz;
                        x = std::exp (-t * (v == 2 ? 90 : 60)) * hp;
                    }
                    break;
                }
            }
            const double fadeOut = std::min (1.0, (double) (b.size() - i) / (0.004 * sr));   // no click at the end
            b[i] = (float) (0.5 * x * fadeOut);
        }
        return b;
    }
};
}
