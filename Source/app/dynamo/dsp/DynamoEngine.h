#pragma once

// TheDynamo by uFx Audio: one dynamics processor with 23 styles, each an original design in the spirit of a family of
// classic studio compressors, limiters, gates and shapers. The names are uFx Audio's own and none of them copies a
// real product's circuit, name or look.
//
// The engine is plain C++ with no framework, shared by the Modular DAW editions (an insert / rack unit) and the
// TheDynamo VST3 plugin. Message thread: set the parameters (atomics) and call prepare(). Audio thread: process().
//
// Every style runs the same chain, voiced by its Voice:
//   input drive > sidechain high-pass > detector (peak, RMS or the output: feedback) > gain computer (ratio, knee;
//   vari-mu styles grow their ratio with level) > ballistics (fixed, program-dependent or two-stage optical
//   release) > gain > colour (tube, FET, diode-bridge, transformer or tape saturation, a little tone) > output > mix.
// The gate and the transient shaper have their own gain computers in the same frame.
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>

namespace dynamo
{
inline float dbToGain (float db) { return db <= -120.0f ? 0.0f : std::pow (10.0f, db * 0.05f); }
inline float gainToDb (float g)  { return g <= 1.0e-7f ? -140.0f : 20.0f * std::log10 (g); }

enum class Engine { variMu, opto, fet, vca, diode, modern, multiband, gate, transient };
enum class Colour { clean, tube, fet, diode, iron, tape };
enum class Release { fixed, program, opto };

// how one style behaves: the controls it has and the character under them
struct Voice
{
    const char* name;
    const char* family;          // shown under the name
    const char* tribute;         // the kind of classic it is in the spirit of (generic words, no brand)
    Engine engine;
    Colour colour;
    Release release;
    float knee;                  // dB
    bool feedback;               // the detector hears the output
    bool rms;                    // RMS detector (else peak)
    float drive;                 // the colour's base amount (0 .. 1)
    float lowTilt, highTilt;     // output tone: dB at 80 Hz and at 10 kHz
    float scHpfDefault;          // Hz (0 = off)
    const char* modeNames[4];    // the MODE switch (nullptr = fewer modes)
    float ratios[4];             // per mode: a fixed ratio (0 = the RATIO knob)
    float attackScale;           // the ATTACK knob's ms are multiplied by this (a slow or fast design)
    float releaseScale;
};

constexpr int kStyles = 23;
// styles with a switch of their own
enum StyleIndex { kMarlowBridge = 2, kMarlowA = 3, kSnapline = 12, kRidgelineBus = 14, kDistortionist = 15, kGlowTube = 19, kCrushBus = 20 };

// The 23 styles. Opto styles use THRESHOLD as Peak Reduction; FET and vari-mu styles are driven by INPUT into a fixed
// threshold as their originals' families are, but THRESHOLD still works so they can be set either way.
inline const std::array<Voice, kStyles>& voices()
{
    static const std::array<Voice, kStyles> v { {
        { "Sovereign",         "Twin tube vari-mu",           "a 60s twin-channel variable-mu limiter",       Engine::variMu, Colour::tube,  Release::program, 14, false, true,  0.45f,  0.6f, -0.4f,  0,
          { "TC 1", "TC 3", "TC 5", "TC 6" }, { 0, 0, 0, 0 }, 1.0f, 1.0f },
        { "Northgate Limiter", "Desk limiter",                "a late-60s British desk compressor/limiter",   Engine::fet,    Colour::iron,  Release::program, 4,  false, false, 0.35f,  0.4f,  0.6f,  0,
          { "Compress", "Limit", nullptr, nullptr }, { 3.5f, 12, 0, 0 }, 1.2f, 1.0f },
        { "Marlow Bridge",     "Diode-bridge, recovery",      "a 70s British diode-bridge limiter/compressor",Engine::diode,  Colour::diode, Release::fixed,   6,  false, false, 0.55f,  0.8f, -0.3f,  0,
          { "Recovery 100", "Recovery 400", "Recovery 800", "Auto" }, { 0, 0, 0, 0 }, 1.0f, 1.0f },
        { "Marlow Bridge A",   "Diode-bridge, console",       "a later diode-bridge console compressor",      Engine::diode,  Colour::diode, Release::fixed,   5,  false, false, 0.35f,  0.5f,  0.0f,  0,
          { "Fast", "Medium", "Slow", "Auto" }, { 0, 0, 0, 0 }, 0.8f, 1.0f },
        { "Marlow Stereo",     "Diode-bridge, bus",           "a stereo diode-bridge bus compressor/limiter", Engine::diode,  Colour::diode, Release::program, 6,  false, false, 0.30f,  0.4f,  0.2f,  0,
          { "Compress", "Comp + limit", nullptr, nullptr }, { 0, 0, 0, 0 }, 1.0f, 1.0f },
        { "Studio Broadcaster","Tube broadcast vari-mu",      "a 40s broadcast tube limiter",                 Engine::variMu, Colour::tube,  Release::program, 18, true,  true,  0.60f,  0.9f, -1.5f,  60,
          { "Slow", "Medium", nullptr, nullptr }, { 0, 0, 0, 0 }, 2.5f, 1.6f },
        { "Station Limiter",   "Tube broadcast, hard",        "a 50s broadcast tube limiter, pushed",         Engine::variMu, Colour::tube,  Release::program, 8,  true,  false, 0.75f,  0.7f, -1.0f,  80,
          { "Normal", "Hard", nullptr, nullptr }, { 0, 0, 0, 0 }, 1.5f, 1.2f },
        { "Glow Leveler",      "Optical tube leveler",        "a 60s optical tube leveling amplifier",        Engine::opto,   Colour::tube,  Release::opto,    10, false, true,  0.30f,  0.5f, -0.3f,  0,
          { "Compress", "Limit", nullptr, nullptr }, { 3, 10, 0, 0 }, 1.0f, 1.0f },
        { "Glow Leveler Solid","Optical solid-state",         "a 70s solid-state optical leveler",            Engine::opto,   Colour::iron,  Release::opto,    8,  false, true,  0.25f,  0.2f,  0.5f,  0,
          { "Compress", "Limit", nullptr, nullptr }, { 3, 10, 0, 0 }, 0.6f, 0.8f },
        { "Bolt FET Black",    "FET limiter, black face",     "a 70s FET limiting amplifier, later revision", Engine::fet,    Colour::fet,   Release::fixed,   2,  false, false, 0.35f,  0.2f,  0.5f,  0,
          { "4:1", "8:1", "12:1", "20:1" }, { 4, 8, 12, 20 }, 0.02f, 1.0f },
        { "Bolt FET Blue",     "FET limiter, early",          "an early-60s-style FET limiter, more bite",    Engine::fet,    Colour::fet,   Release::fixed,   2,  false, false, 0.60f,  0.4f,  0.9f,  0,
          { "4:1", "8:1", "20:1", "All buttons" }, { 4, 8, 20, -1 }, 0.02f, 1.0f },
        { "Bolt FET Twin",     "FET limiter, stereo",         "a stereo FET limiter, cleaner",                Engine::fet,    Colour::fet,   Release::fixed,   3,  false, false, 0.20f,  0.0f,  0.2f,  0,
          { "4:1", "8:1", "12:1", "20:1" }, { 4, 8, 12, 20 }, 0.03f, 1.0f },
        { "Snapline VCA",      "VCA with VU, soft knee",      "a late-70s VCA compressor with a VU",          Engine::vca,    Colour::clean, Release::program, 10, false, true,  0.10f,  0.2f,  0.0f,  0,
          { "Hard knee", "Soft knee", nullptr, nullptr }, { 0, 0, 0, 0 }, 1.5f, 1.0f },
        { "Northgate Reissue", "Desk limiter, modern",        "a modern take on the British desk limiter",    Engine::fet,    Colour::iron,  Release::program, 4,  false, false, 0.50f,  0.6f,  1.0f,  0,
          { "Compress", "Limit", "Compress hot", nullptr }, { 3.5f, 12, 5, 0 }, 1.0f, 1.0f },
        { "Ridgeline Bus",     "Discrete VCA bus",            "a US discrete stereo bus compressor",          Engine::vca,    Colour::iron,  Release::fixed,   6,  false, false, 0.20f,  0.3f,  0.3f,  0,
          { "New", "Old", "Thrust", "Old + thrust" }, { 0, 0, 0, 0 }, 1.0f, 1.0f },
        { "Distortionist",     "Modern digital-analog",       "a modern do-everything studio compressor",     Engine::modern, Colour::tube,  Release::program, 3,  false, false, 0.30f,  0.0f,  0.0f,  0,
          { "Clean", "Dist 2", "Dist 3", "Nuke" }, { 0, 0, 0, 30 }, 1.0f, 1.0f },
        { "Fat Tape",          "Tape and tubes",              "a modern tape-warmth processor",               Engine::modern, Colour::tape,  Release::program, 8,  false, true,  0.55f,  0.8f, -1.2f,  0,
          { "Tracking", "Buss", "Spank", "Platform" }, { 2.5f, 3, 8, 4 }, 1.5f, 1.0f },
        { "Quicksilver",       "Modern tube vari-mu",         "a modern twin-channel variable-mu limiter",    Engine::variMu, Colour::tube,  Release::program, 12, false, true,  0.35f,  0.5f, -0.2f,  0,
          { "TC 1", "TC 2", "TC 4", "TC 6" }, { 0, 0, 0, 0 }, 0.8f, 1.0f },
        { "Tri-Band Opto",     "Three-band optical",          "a multiband optical mastering compressor",     Engine::multiband, Colour::tube, Release::opto, 8, false, true,  0.20f,  0.2f,  0.2f,  0,
          { "Split 200 / 2k", "Split 300 / 3k", "Split 500 / 5k", nullptr }, { 0, 0, 0, 0 }, 1.0f, 1.0f },
        { "Glow Tube Opto",    "Tube optical, auto release",  "a modern tube optical compressor",             Engine::opto,   Colour::tube,  Release::opto,    9,  false, true,  0.40f,  0.6f,  0.0f,  0,
          { "Fixed", "Manual", "Auto", nullptr }, { 0, 0, 0, 0 }, 1.0f, 1.0f },
        { "Crush Bus",         "VCA, crush",                  "a VCA bus compressor with a crush mode",       Engine::vca,    Colour::clean, Release::program, 4,  false, false, 0.15f,  0.0f,  0.4f,  0,
          { "Normal", "Crush", nullptr, nullptr }, { 0, 0, 0, 0 }, 1.0f, 1.0f },
        { "Twin Gate",         "Noise gate with key filters", "a dual noise gate with key filters",           Engine::gate,   Colour::clean, Release::fixed,   0,  false, false, 0.0f,   0.0f,  0.0f,  0,
          { "Gate", "Duck", nullptr, nullptr }, { 0, 0, 0, 0 }, 1.0f, 1.0f },
        { "Snap Shaper",       "Transient designer",          "a level-independent transient designer",       Engine::transient, Colour::clean, Release::fixed, 0, false, false, 0.0f, 0.0f, 0.0f,  0,
          { "Normal", "Tight", nullptr, nullptr }, { 0, 0, 0, 0 }, 1.0f, 1.0f },
    } };
    return v;
}

// a biquad, for the tone and the splits
struct Bq
{
    float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
    std::array<float, 2> z1 {}, z2 {};
    float run (int c, float x)
    {
        const float y = b0 * x + z1[(size_t) c];
        z1[(size_t) c] = b1 * x - a1 * y + z2[(size_t) c];
        z2[(size_t) c] = b2 * x - a2 * y;
        return y;
    }
    void reset() { z1 = {}; z2 = {}; }
    void set (double sr, double f, double q, double db, int type)   // 0 low shelf, 1 high shelf, 2 low-pass, 3 high-pass
    {
        constexpr double pi = 3.14159265358979323846;
        const double A = std::pow (10.0, db / 40.0), w = 2 * pi * std::min (f, sr * 0.45) / sr, cw = std::cos (w), sw = std::sin (w);
        double B0, B1, B2, A0, A1, A2;
        if (type <= 1)
        {
            const double al = sw / 2 * std::sqrt ((A + 1 / A) * (1 / 0.75 - 1) + 2), sa = 2 * std::sqrt (A) * al, s = type == 0 ? -1 : 1;
            B0 = A * ((A + 1) - s * (A - 1) * cw + sa);
            B1 = s * 2 * A * ((A - 1) - s * (A + 1) * cw);
            B2 = A * ((A + 1) - s * (A - 1) * cw - sa);
            A0 = (A + 1) + s * (A - 1) * cw + sa;
            A1 = -s * 2 * ((A - 1) + s * (A + 1) * cw);
            A2 = (A + 1) + s * (A - 1) * cw - sa;
        }
        else
        {
            const double al = sw / (2 * q);
            if (type == 2) { B0 = (1 - cw) / 2; B1 = 1 - cw; B2 = (1 - cw) / 2; }
            else           { B0 = (1 + cw) / 2; B1 = -(1 + cw); B2 = (1 + cw) / 2; }
            A0 = 1 + al; A1 = -2 * cw; A2 = 1 - al;
        }
        b0 = (float) (B0 / A0); b1 = (float) (B1 / A0); b2 = (float) (B2 / A0); a1 = (float) (A1 / A0); a2 = (float) (A2 / A0);
    }
};

class Processor
{
public:
    // ---- the controls (any thread) ----
    std::atomic<int> style { 9 }, mode { 0 };
    std::atomic<float> inputDb { 0 }, thresholdDb { -18 }, ratio { 4 }, attackMs { 10 }, releaseMs { 250 }, outputDb { 0 },
                       mix { 1 }, character { 0.5f }, scHpfHz { 0 }, link { 1 },
                       rangeDb { 40 }, holdMs { 50 },              // the gate
                       attackAmt { 0 }, sustainAmt { 0 },          // the transient shaper, -1 .. 1
                       makeupDb { 0 };                             // gain after the compression, before the colour (0 .. +30 dB)
    std::atomic<bool> autoRelease { false };

    // ---- meters (audio thread writes) ----
    std::atomic<float> grDb { 0 }, inPeak { 0 }, outPeak { 0 };

    const Voice& voice() const { return voices()[(size_t) std::clamp (style.load(), 0, kStyles - 1)]; }

    // sets the controls a style starts from (message thread)
    void loadStyleDefaults (int s)
    {
        style = std::clamp (s, 0, kStyles - 1);
        const auto& v = voice();
        mode = 0;
        scHpfHz = v.scHpfDefault;
        character = 0.5f;
        switch (v.engine)
        {
            case Engine::fet:       inputDb = 0;  thresholdDb = -12; ratio = 4;   attackMs = 20;  releaseMs = 200; break;
            case Engine::opto:      inputDb = 0;  thresholdDb = -20; ratio = 3;   attackMs = 10;  releaseMs = 500; break;
            case Engine::variMu:    inputDb = 0;  thresholdDb = -16; ratio = 3;   attackMs = 20;  releaseMs = 600; break;
            case Engine::diode:     inputDb = 0;  thresholdDb = -14; ratio = 3;   attackMs = 5;   releaseMs = 400; break;
            case Engine::vca:       inputDb = 0;  thresholdDb = -16; ratio = 4;   attackMs = 3;   releaseMs = 300; break;
            case Engine::modern:    inputDb = 0;  thresholdDb = -18; ratio = 4;   attackMs = 8;   releaseMs = 250; break;
            case Engine::multiband: inputDb = 0;  thresholdDb = -18; ratio = 2.5f;attackMs = 15;  releaseMs = 400; break;
            case Engine::gate:      thresholdDb = -40; rangeDb = 40; attackMs = 0.5f; holdMs = 50; releaseMs = 150; break;
            case Engine::transient: attackAmt = 0; sustainAmt = 0; break;
        }
        outputDb = 0; makeupDb = 0; mix = 1; autoRelease = false;
    }

    void prepare (double sampleRate)
    {
        sr = sampleRate > 0 ? sampleRate : 48000.0;
        for (auto& e : env) e = 0;
        for (auto& e : slow) e = 0;
        for (auto& e : rms) e = 0;
        fb = {}; hp = {}; dc = {}; dcx = {};
        for (auto& b : bandEnv) b = {};
        gateGain = { 0, 0 }; holdLeft = { 0, 0 }; gateLevel = 0; optoMemory = 0;
        trFast = {}; trSlow = {};
        lastStyle = -1; lastMode = -1;
        preparedSplit = -1;
    }

    // audio thread: an outside key (sidechain) for the next process() call, or nullptr for the processor's own signal.
    // The compressor and gate styles listen to it (through the sidechain high-pass); multiband and transient styles
    // always hear themselves.
    void setKey (const float* l, const float* r) { keyL = l; keyR = r; }

    // audio thread: stereo in place
    void process (float* l, float* r, int n)
    {
        const auto& v = voice();
        if (style.load() != lastStyle || mode.load() != lastMode) voiceChanged (v);
        const float inG = dbToGain (inputDb.load()), outG = dbToGain (outputDb.load()), makeG = dbToGain (makeupDb.load()), wet = std::clamp (mix.load(), 0.0f, 1.0f);
        const float hpf = scHpfHz.load();
        const float hpA = hpf > 10 ? (float) std::exp (-2.0 * kPi * hpf / sr) : 0.0f;
        float grMax = 0, ip = 0, op = 0;
        for (int i = 0; i < n; ++i)
        {
            float x[2] = { l[i] * inG, r[i] * inG };
            const float dry[2] = { l[i], r[i] };
            ip = std::max (ip, std::max (std::abs (x[0]), std::abs (x[1])));
            float gr = 0;
            const float key[2] = { keyL != nullptr ? keyL[i] : 0.0f, keyR != nullptr ? keyR[i] : 0.0f };
            const float* k = keyL != nullptr && keyR != nullptr ? key : nullptr;
            switch (v.engine)
            {
                case Engine::gate:      gr = gateSample (x, hpA, k); break;
                case Engine::transient: gr = transientSample (x); break;
                case Engine::multiband: gr = multibandSample (x, v); break;
                default:                gr = compSample (x, v, hpA, k); break;
            }
            grMax = std::max (grMax, gr);
            for (int c = 0; c < 2; ++c)
            {
                float y = colour (c, x[c], v) * makeG * outG;   // makeup: back up after the gain reduction
                y = lowTone.run (c, y); y = highTone.run (c, y);
                y = dry[c] + (y - dry[c]) * wet;
                (c == 0 ? l : r)[i] = y;
                op = std::max (op, std::abs (y));
            }
        }
        grDb = grMax; inPeak = ip; outPeak = op;
    }

private:
    static constexpr double kPi = 3.14159265358979323846;
    double sr = 48000.0;
    const float* keyL = nullptr;
    const float* keyR = nullptr;
    std::array<float, 2> env {}, slow {}, rms {}, fb {}, hp {}, dc {}, dcx {};
    std::array<std::array<float, 2>, 3> bandEnv {};
    std::array<float, 2> gateGain {}, holdLeft {}, trFast {}, trSlow {};
    float optoMemory = 0, gateLevel = 0;
    Bq lowTone, highTone;
    std::array<Bq, 4> split;     // two low-passes per crossover (24 dB/oct Linkwitz-Riley built from two Butterworths)
    std::array<Bq, 4> splitHi;
    int lastStyle = -1, lastMode = -1, preparedSplit = -1;

    void voiceChanged (const Voice& v)
    {
        lastStyle = style.load(); lastMode = mode.load();
        lowTone.set (sr, 80, 0.7, v.lowTilt, 0);
        highTone.set (sr, 10000, 0.7, v.highTilt, 1);
        lowTone.reset(); highTone.reset();
        if (v.engine == Engine::multiband)
        {
            static const float lo[3] = { 200, 300, 500 }, hi[3] = { 2000, 3000, 5000 };
            const int m = std::clamp (mode.load(), 0, 2);
            for (int k = 0; k < 2; ++k)
            {
                split[(size_t) k].set (sr, lo[m], 0.7071, 0, 2);   split[(size_t) k + 2].set (sr, hi[m], 0.7071, 0, 2);
                splitHi[(size_t) k].set (sr, lo[m], 0.7071, 0, 3); splitHi[(size_t) k + 2].set (sr, hi[m], 0.7071, 0, 3);
            }
            for (auto& b : split) b.reset();
            for (auto& b : splitHi) b.reset();
        }
    }

    float coef (float ms) const { return (float) std::exp (-1.0 / (std::max (0.005f, ms) * 0.001 * sr)); }

    // the ratio this style uses now
    float ratioNow (const Voice& v) const
    {
        const int m = std::clamp (mode.load(), 0, 3);
        const float fixed = v.ratios[(size_t) m];
        if (fixed > 0) return fixed;
        if (fixed < 0) return 30.0f;   // all buttons in: everything, hard
        return std::max (1.0f, ratio.load());
    }

    // dB of gain reduction for a detector level, with a soft knee; vari-mu styles grow their ratio with level
    static float computer (float levelDb, float t, float r, float knee, bool variMu)
    {
        float over = levelDb - t;
        if (variMu) r = 1.0f + (r - 1.0f) * std::clamp ((over + knee * 0.5f) / (knee + 12.0f), 0.0f, 1.5f);
        const float s = 1.0f - 1.0f / std::max (1.0f, r);
        if (knee > 0 && over > -knee * 0.5f && over < knee * 0.5f) { const float k = over + knee * 0.5f; return s * k * k / (2 * knee); }
        return over > 0 ? s * over : 0.0f;
    }

    float compSample (float* x, const Voice& v, float hpA, const float* key)
    {
        const int m = std::clamp (mode.load(), 0, 3);
        const int st = style.load();
        const bool variMu = v.engine == Engine::variMu;
        bool feedback = v.feedback, thrust = false;
        float knee = v.knee;
        if (st == kRidgelineBus) { feedback = m == 1 || m == 3; thrust = m >= 2; }   // New / Old, Thrust
        if (st == kSnapline && m == 0) knee = 1;                                     // hard knee
        const float t = thresholdDb.load();
        float r = ratioNow (v);
        if (st == kCrushBus && m == 1) r = std::max (r, 10.0f);                       // crush
        const float att = coef (attackMs.load() * v.attackScale);
        float relMs = releaseMs.load() * v.releaseScale;
        if (st == kMarlowBridge && m < 3) { static const float rec[3] = { 100, 400, 800 }; relMs = rec[m]; }      // the recovery switch
        if (st == kMarlowA && m < 3) { static const float rec[3] = { 100, 300, 1200 }; relMs = rec[m]; }
        const bool autoRel = autoRelease.load() || ((st == kMarlowBridge || st == kMarlowA) && m == 3) || (st == kGlowTube && m == 2);
        const float rel = coef (relMs);
        const float lk = std::clamp (link.load(), 0.0f, 1.0f);

        float lev[2];
        for (int c = 0; c < 2; ++c)
        {
            float d = key != nullptr ? key[c] : feedback ? fb[(size_t) c] : x[c];   // a key: the detector hears it instead
            if (hpA > 0) { const float h = d - hp[(size_t) c]; hp[(size_t) c] = d + hpA * (hp[(size_t) c] - d); d = h; }   // the sidechain high-pass
            if (thrust) d = d * 1.6f - hp[(size_t) c] * 0.6f;                                                            // listens less to the lows
            if (v.rms) { rms[(size_t) c] = rms[(size_t) c] * 0.999f + d * d * 0.001f; lev[c] = std::sqrt (rms[(size_t) c] * 2.0f); }
            else lev[c] = std::abs (d);
        }
        const float both = std::max (lev[0], lev[1]);
        float gr[2];
        for (int c = 0; c < 2; ++c)
        {
            const float d = lev[c] + (both - lev[c]) * lk;
            const float target = computer (gainToDb (d), t, r, knee, variMu);
            auto& e = env[(size_t) c];
            auto& s = slow[(size_t) c];
            if (target > e) e = att * e + (1 - att) * target;
            else if (v.release == Release::opto)
            {
                // the light cell: a quick first half, then a long tail that is longer the harder it has worked
                const float fast = coef (60.0f), tail = coef (500.0f + 2500.0f * optoMemory);
                e = e > s * 0.5f ? fast * e + (1 - fast) * target : tail * e + (1 - tail) * target;
            }
            else if (v.release == Release::program || autoRel)
            {
                // two time constants: short peaks recover fast, sustained squeeze recovers slowly
                const float f = coef (std::max (30.0f, relMs * 0.25f)), sl = coef (relMs * 2.5f);
                const float a = std::min (e, s);
                e = std::max (f * e + (1 - f) * target, std::min (a, sl * s + (1 - sl) * target));
            }
            else e = rel * e + (1 - rel) * target;
            s = s < e ? e : s * coef (relMs * 3.0f) + e * (1 - coef (relMs * 3.0f));
            gr[c] = e;
        }
        if (v.release == Release::opto) optoMemory = std::clamp (optoMemory + (std::max (gr[0], gr[1]) > 3 ? 1.0e-5f : -2.0e-6f), 0.0f, 1.0f);
        for (int c = 0; c < 2; ++c)
        {
            x[c] *= dbToGain (-gr[c]);
            fb[(size_t) c] = x[c];
        }
        return std::max (gr[0], gr[1]);
    }

    float multibandSample (float* x, const Voice& v)
    {
        float out[2] = { 0, 0 }, grMax = 0;
        const float t = thresholdDb.load(), r = std::max (1.0f, ratio.load());
        const float att = coef (attackMs.load()), fast = coef (60.0f), tail = coef (std::max (100.0f, releaseMs.load()) * 2.0f);
        for (int c = 0; c < 2; ++c)
        {
            const float low = split[1].run (c, split[0].run (c, x[c]));
            const float rest = splitHi[1].run (c, splitHi[0].run (c, x[c]));
            const float mid = split[3].run (c, split[2].run (c, rest));
            const float high = splitHi[3].run (c, splitHi[2].run (c, rest));
            const float band[3] = { low, mid, high };
            for (int b = 0; b < 3; ++b)
            {
                const float target = computer (gainToDb (std::abs (band[b]) * 1.41f), t + (b == 1 ? 0.0f : 3.0f), r, v.knee, false);
                auto& e = bandEnv[(size_t) b][(size_t) c];
                e = target > e ? att * e + (1 - att) * target : (e > 2 ? fast : tail) * e + (1 - (e > 2 ? fast : tail)) * target;
                out[c] += band[b] * dbToGain (-e);
                grMax = std::max (grMax, e);
            }
        }
        x[0] = out[0]; x[1] = out[1];
        return grMax;
    }

    float gateSample (float* x, float hpA, const float* key)
    {
        const bool duck = mode.load() == 1;
        const float t = thresholdDb.load(), range = std::max (0.0f, rangeDb.load());
        const float att = coef (std::max (0.02f, attackMs.load())), rel = coef (std::max (5.0f, releaseMs.load()));
        const int holdSamples = (int) (std::max (0.0f, holdMs.load()) * 0.001 * sr);
        float lev = 0;
        for (int c = 0; c < 2; ++c)
        {
            float d = key != nullptr ? key[c] : x[c];
            if (hpA > 0) { const float h = d - hp[(size_t) c]; hp[(size_t) c] = d + hpA * (hp[(size_t) c] - d); d = h; }   // the key filter
            lev = std::max (lev, std::abs (d));
        }
        // a peak follower (instant up, 10 ms down) so the zero crossings of a note don't read as silence
        const float fall = coef (10.0f);
        gateLevel = lev > gateLevel ? lev : fall * gateLevel + (1 - fall) * lev;
        const bool open = gainToDb (gateLevel) > t;
        float gr = 0;
        for (int c = 0; c < 2; ++c)
        {
            auto& g = gateGain[(size_t) c];   // 0 = open (no reduction), 1 = fully closed
            auto& h = holdLeft[(size_t) c];
            const bool want = duck ? open : ! open;   // true = close
            if (! want) { h = (float) holdSamples; g = att * g; }
            else if (h > 0) h -= 1;
            else g = rel * g + (1 - rel);
            x[c] *= dbToGain (-range * g);
            gr = std::max (gr, range * g);
        }
        return gr;
    }

    float transientSample (float* x)
    {
        const bool tight = mode.load() == 1;
        const float fA = coef (0.5f), fR = coef (tight ? 15.0f : 30.0f), sA = coef (tight ? 10.0f : 25.0f), sR = coef (tight ? 150.0f : 300.0f);
        const float lev = std::max (std::abs (x[0]), std::abs (x[1]));
        auto& f = trFast[0]; auto& s = trSlow[0];
        f = lev > f ? fA * f + (1 - fA) * lev : fR * f + (1 - fR) * lev;
        s = lev > s ? sA * s + (1 - sA) * lev : sR * s + (1 - sR) * lev;
        const float diff = gainToDb (std::max (f, 1e-6f)) - gainToDb (std::max (s, 1e-6f));   // > 0 on attacks, < 0 in tails
        const float gDb = std::clamp ((diff > 0 ? attackAmt.load() * diff * 1.5f : -sustainAmt.load() * diff * 1.2f), -15.0f, 15.0f);
        const float g = dbToGain (gDb);
        x[0] *= g; x[1] *= g;
        return std::max (0.0f, -gDb);
    }

    // the colour of the style's circuit, CHARACTER scaling it from none (0) to twice the style's own (1)
    float colour (int c, float y, const Voice& v)
    {
        const int m = std::clamp (mode.load(), 0, 3);
        float amt = v.drive * character.load() * 2.0f;
        if (style.load() == kDistortionist) amt = m == 1 ? 0.5f * character.load() * 2 : m == 2 ? 0.9f * character.load() * 2 : amt * 0.3f;
        if (amt <= 0.001f) return y;
        float out = y;
        switch (v.colour)
        {
            case Colour::tube:   out = y + amt * 0.25f * y * y - amt * 0.05f * y * y * y; break;          // even, gentle
            case Colour::fet:    { const float k = 1 + amt * 1.5f; out = std::tanh (y * k) / k * (1 + amt * 0.15f * std::min (1.0f, std::abs (y) * 4)); break; }   // odd, bitey
            case Colour::diode:  out = y > 0 ? std::tanh (y * (1 + amt)) / (1 + amt) : y * (1 - amt * 0.08f * y); break;   // asymmetric
            case Colour::iron:   out = y - amt * 0.12f * y * y * y + amt * 0.04f * y * y; break;          // transformer
            case Colour::tape:   { const float k = 1 + amt * 2.0f; out = std::tanh (y * k) / k; break; }   // soft tape compression
            case Colour::clean:  break;
        }
        // the even terms add DC: a slow blocker takes it out
        dc[(size_t) c] = 0.9995f * dc[(size_t) c] + out - dcx[(size_t) c];
        dcx[(size_t) c] = out;
        return dc[(size_t) c];
    }
};
}
