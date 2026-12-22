#pragma once

// UltimateFX by uFx Audio: one effects processor with 13 machines, each an original design in the spirit of a family
// of classic studio reverbs, delays, pitch shifters, a chorus and an enhancer. The names are uFx Audio's own and none of
// them copies a real product's algorithm, name or look.
//
// The engine is plain C++ with no framework, shared by the Modular DAW editions (an insert / rack unit), The Workshop
// and the UltimateFX VST3 plugin. Message thread: set the parameters (atomics) and call prepare(), which allocates
// every buffer. Audio thread: process(), which allocates nothing.
//
// Five cores, each voiced by the machine and its program:
//   reverb    predelay > input filters > diffusion > early reflections + an 8-line modulated feedback delay network
//             with damping in the loop > gate / reverse envelopes (the nonlinear programs) > width
//   delay     two modulated delay lines with filtered, optionally pitch-shifted feedback; flange, doubling and hold
//   pitch     two pitch-shifting voices (left and right) with fine detune, a delay and feedback
//   chorus    two bucket-brigade style lines swept in opposite directions, four depths
//   enhancer  three bands, the lows delayed behind the highs, with contour and process gains
// The vintage machines add their converters' colour: a narrower bandwidth and fewer bits on the wet signal.
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <vector>

namespace ufx
{
inline float dbToGain (float db) { return db <= -120.0f ? 0.0f : std::pow (10.0f, db * 0.05f); }
inline float gainToDb (float g)  { return g <= 1.0e-7f ? -140.0f : 20.0f * std::log10 (g); }
constexpr double kPi = 3.14159265358979323846;

enum class Core { reverb, delay, pitch, chorus, enhancer };

// ---------------------------------------------------------------- parameters
enum ParamId { pStyle, pProgram, pMix, pPredelay, pDecay, pSize, pHiCut, pLowCut, pDiffusion, pModRate, pModDepth,
               pTimeL, pTimeR, pFeedback, pPitchA, pPitchB, pFine, pCharacter, pWidth, pLoContour, pProcess, pOutput,
               pFreeze, kParams };   // new ones go at the end

struct ParamInfo { const char* id; const char* name; float lo, hi, def, centre; const char* unit; };

constexpr int kMachines = 13;
constexpr int kPrograms = 6;

// how one machine behaves: its programs and the character under them
struct Program
{
    const char* name;
    Core core;
    // reverb voicing
    float sizeScale = 1, damp = 1, erLevel = 0.3f, diffusion = 0.7f, mod = 0.3f;
    int envelope = 0;          // 0 none, 1 gate (nonlinear), 2 reverse
    float shimmer = 0;         // a pitched (+12) feed into the reverb
    // delay voicing
    int delayMode = 0;         // 0 delay, 1 pitch delay, 2 doubling / ADT, 3 flange, 4 hold
    // pitch voicing
    int pitchMode = 0;         // 0 dual, 1 micro, 2 shift + delay, 3 crystal
    int chorusMode = 0;        // 0 .. 3
};

struct Machine
{
    const char* name;
    const char* family;        // shown under the name
    const char* tribute;       // the kind of classic it is in the spirit of (generic words, no brand)
    int programs;
    Program prog[kPrograms];
    float vintage;             // the converters' colour at CHARACTER 1 (0 = a clean modern machine)
};

inline const std::array<Machine, kMachines>& machines()
{
    using C = Core;
    static const std::array<Machine, kMachines> m { {
        { "Ambit Echo 1580", "Digital delay and pitch", "an early-80s British studio digital delay", 4,
          { { "Delay", C::delay }, { "Pitch delay", C::delay, 1, 1, 0, 0, 0, 0, 0, 1 }, { "ADT", C::delay, 1, 1, 0, 0, 0, 0, 0, 2 },
            { "Loop", C::delay, 1, 1, 0, 0, 0, 0, 0, 4 } }, 0.8f },
        { "Ambit Room 16", "Digital reverb", "an early-80s British digital reverb, the nonlinear one", 4,
          { { "Ambience", C::reverb, 0.45f, 0.8f, 0.8f, 0.8f, 0.2f }, { "Room", C::reverb, 0.7f, 0.85f, 0.5f, 0.75f, 0.2f },
            { "Nonlin", C::reverb, 1.0f, 0.9f, 0.4f, 0.9f, 0.1f, 1 }, { "Reverse", C::reverb, 1.0f, 0.9f, 0.1f, 0.9f, 0.1f, 2 } }, 0.7f },
        { "Goldleaf Plate", "Plate reverb", "a 70s German gold-foil plate", 2,
          { { "Bright", C::reverb, 0.55f, 1.2f, 0.0f, 0.95f, 0.15f }, { "Dark", C::reverb, 0.55f, 0.55f, 0.0f, 0.95f, 0.15f } }, 0.0f },
        { "Starfield 250", "Digital reverb", "the first famous studio digital reverb of the mid-70s", 3,
          { { "Hall", C::reverb, 1.0f, 0.7f, 0.25f, 0.8f, 0.6f }, { "Chorus hall", C::reverb, 1.0f, 0.7f, 0.2f, 0.8f, 1.0f },
            { "Space", C::reverb, 1.4f, 0.6f, 0.15f, 0.85f, 0.7f } }, 0.6f },
        { "Polyshift H3", "Pitch shifter", "a late-80s American multi-voice harmonizer", 4,
          { { "Dual shift", C::pitch }, { "Micro shift", C::pitch, 1, 1, 0, 0, 0, 0, 0, 0, 1 }, { "Shift + delay", C::pitch, 1, 1, 0, 0, 0, 0, 0, 0, 2 },
            { "Crystal", C::pitch, 1, 1, 0, 0, 0, 0, 0, 0, 3 } }, 0.2f },
        { "Lumen 20", "Digital reverb", "an early-80s American studio reverb, the compact one", 4,
          { { "Hall", C::reverb, 1.0f, 0.75f, 0.3f, 0.75f, 0.35f }, { "Plate", C::reverb, 0.6f, 1.0f, 0.05f, 0.9f, 0.3f },
            { "Chamber", C::reverb, 0.75f, 0.8f, 0.35f, 0.7f, 0.3f }, { "Room", C::reverb, 0.45f, 0.85f, 0.5f, 0.7f, 0.25f } }, 0.5f },
        { "Lumen 48", "Digital reverb", "the 80s American flagship hall reverb", 4,
          { { "Large hall", C::reverb, 1.25f, 0.75f, 0.3f, 0.85f, 0.45f }, { "Random hall", C::reverb, 1.1f, 0.75f, 0.25f, 0.85f, 0.9f },
            { "Plate", C::reverb, 0.6f, 1.05f, 0.05f, 0.92f, 0.35f }, { "Ambience", C::reverb, 0.4f, 0.9f, 0.7f, 0.8f, 0.3f } }, 0.15f },
        { "Lumen 70", "Digital reverb and effects", "a late-80s American rack reverb", 4,
          { { "Concert hall", C::reverb, 1.15f, 0.7f, 0.3f, 0.8f, 0.4f }, { "Rich plate", C::reverb, 0.65f, 1.0f, 0.05f, 0.92f, 0.5f },
            { "Inverse room", C::reverb, 0.8f, 0.9f, 0.1f, 0.8f, 0.2f, 2 }, { "Bright room", C::reverb, 0.5f, 1.15f, 0.5f, 0.75f, 0.25f } }, 0.35f },
        { "Lumen 81", "Digital reverb and pitch", "a 90s American rack reverb with pitch", 4,
          { { "Hall", C::reverb, 1.1f, 0.8f, 0.3f, 0.85f, 0.4f }, { "Plate", C::reverb, 0.6f, 1.05f, 0.05f, 0.92f, 0.35f },
            { "Chamber", C::reverb, 0.75f, 0.85f, 0.35f, 0.75f, 0.3f }, { "Pitch hall", C::reverb, 1.2f, 0.85f, 0.2f, 0.85f, 0.4f, 0, 0.35f } }, 0.1f },
        { "Lumen 42", "Digital delay", "an early-80s American studio delay with a sweep", 4,
          { { "Delay", C::delay }, { "Flange", C::delay, 1, 1, 0, 0, 0, 0, 0, 3 }, { "Doubling", C::delay, 1, 1, 0, 0, 0, 0, 0, 2 },
            { "Hold", C::delay, 1, 1, 0, 0, 0, 0, 0, 4 } }, 0.7f },
        { "Spectra 90", "Multi-effect", "a mid-80s Japanese rack multi-effect", 6,
          { { "Hall", C::reverb, 1.0f, 0.8f, 0.3f, 0.75f, 0.3f }, { "Early refl.", C::reverb, 0.6f, 0.9f, 1.0f, 0.5f, 0.1f },
            { "Gate", C::reverb, 0.8f, 0.9f, 0.4f, 0.85f, 0.1f, 1 }, { "Reverse gate", C::reverb, 0.8f, 0.9f, 0.1f, 0.85f, 0.1f, 2 },
            { "Symphonic", C::chorus, 1, 1, 0, 0, 0, 0, 0, 0, 0, 3 }, { "Pitch", C::pitch } }, 0.6f },
        { "Quad Space", "Stereo chorus", "an early-80s Japanese four-button spatial chorus", 4,
          { { "1", C::chorus }, { "2", C::chorus, 1, 1, 0, 0, 0, 0, 0, 0, 0, 1 }, { "3", C::chorus, 1, 1, 0, 0, 0, 0, 0, 0, 0, 2 },
            { "4", C::chorus, 1, 1, 0, 0, 0, 0, 0, 0, 0, 3 } }, 0.3f },
        { "Clarity 882", "Sonic enhancer", "a 90s American rack sonic maximizer", 1,
          { { "Process", C::enhancer } }, 0.0f },
    } };
    return m;
}

// machines with a role of their own (tests and defaults)
enum MachineIndex { kAmbitEcho = 0, kAmbitRoom = 1, kGoldleaf = 2, kStarfield = 3, kPolyshift = 4, kLumen20 = 5, kLumen48 = 6,
                    kLumen70 = 7, kLumen81 = 8, kLumen42 = 9, kSpectra = 10, kQuadSpace = 11, kClarity = 12 };

inline const std::array<ParamInfo, kParams>& paramInfo()
{
    static const std::array<ParamInfo, kParams> p { {
        { "style", "Machine", 0, kMachines - 1, kLumen48, 0, "" },
        { "program", "Program", 0, kPrograms - 1, 0, 0, "" },
        { "mix", "Mix", 0, 1, 0.3f, 0.5f, "" },
        { "predelay", "Pre-delay", 0, 500, 20, 60, "ms" },
        { "decay", "Decay", 0.1f, 20, 2.2f, 2.5f, "s" },
        { "size", "Size", 0, 1, 0.6f, 0.5f, "" },
        { "hicut", "High cut", 1000, 20000, 9000, 6000, "Hz" },
        { "lowcut", "Low cut", 20, 1000, 80, 150, "Hz" },
        { "diffusion", "Diffusion", 0, 1, 0.75f, 0.5f, "" },
        { "modrate", "Mod rate", 0.05f, 8, 0.6f, 1, "Hz" },
        { "moddepth", "Mod depth", 0, 1, 0.3f, 0.5f, "" },
        { "timel", "Time L", 1, 3000, 375, 300, "ms" },
        { "timer", "Time R", 1, 3000, 500, 300, "ms" },
        { "feedback", "Feedback", 0, 1, 0.35f, 0.5f, "" },
        { "pitcha", "Pitch A", -24, 24, 0, 0, "st" },
        { "pitchb", "Pitch B", -24, 24, 0, 0, "st" },
        { "fine", "Fine", -50, 50, 0, 0, "ct" },
        { "character", "Character", 0, 1, 0.5f, 0.5f, "" },
        { "width", "Width", 0, 1, 1, 0.5f, "" },
        { "locontour", "Lo contour", 0, 10, 4, 5, "" },
        { "process", "Process", 0, 10, 4, 5, "" },
        { "output", "Output", -24, 12, 0, 0, "dB" },
        { "freeze", "Freeze", 0, 1, 0, 0, "" },
    } };
    return p;
}

// ---------------------------------------------------------------- building blocks
// a delay line with fractional (cubic) reads; size it in prepare
struct Line
{
    std::vector<float> b;
    int w = 0, mask = 0;
    void setMax (int samples) { int n = 1; while (n < samples + 4) n <<= 1; b.assign ((size_t) n, 0.0f); mask = n - 1; w = 0; }
    void clear() { std::fill (b.begin(), b.end(), 0.0f); }
    void push (float x) { b[(size_t) w] = x; w = (w + 1) & mask; }
    float tap (int d) const { return b[(size_t) ((w - 1 - d) & mask)]; }
    float read (float d) const   // d samples behind the newest (d >= 1)
    {
        d = std::clamp (d, 1.0f, (float) mask - 4.0f);
        const int i = (int) d; const float f = d - (float) i;
        const float y0 = tap (i - 1), y1 = tap (i), y2 = tap (i + 1), y3 = tap (i + 2);
        const float c0 = y1, c1 = 0.5f * (y2 - y0), c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3, c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
        return ((c3 * f + c2) * f + c1) * f + c0;
    }
};

struct OnePole   // low-pass; high-pass as x - lp
{
    float a = 0, z = 0;
    void set (double sr, double hz) { a = (float) std::exp (-2.0 * kPi * std::clamp (hz, 1.0, sr * 0.49) / sr); }
    float lp (float x) { z = x + (z - x) * a; return z; }
    float hp (float x) { return x - lp (x); }
};

struct Allpass
{
    Line l; int d = 1; float g = 0.6f;
    float run (float x) { const float v = l.tap (d - 1); const float u = x + g * v; l.push (u); return v - g * u; }
};

// a two-head pitch shifter: heads sweep through a short buffer at (1 - ratio), crossfading with a raised cosine
struct Shifter
{
    Line l; float phase = 0, window = 2048;
    void setMax (int samples) { l.setMax (samples); }
    void clear() { l.clear(); phase = 0; }
    float run (float x, float ratio)
    {
        l.push (x);
        phase += (1.0f - ratio) / window;
        phase -= std::floor (phase);
        float y = 0;
        for (int h = 0; h < 2; ++h)
        {
            float ph = phase + 0.5f * (float) h; ph -= std::floor (ph);
            const float g = 0.5f - 0.5f * std::cos (2.0f * (float) kPi * ph);
            y += g * l.read (2.0f + ph * window);
        }
        return y;
    }
};

// ---------------------------------------------------------------- the processor
class Processor
{
public:
    // ---- the controls (any thread) ----
    std::array<std::atomic<float>, kParams> value;
    // ---- meters (audio thread writes) ----
    std::atomic<float> inPeak { 0 }, outPeak { 0 };

    Processor()
    {
        for (int i = 0; i < kParams; ++i) value[(size_t) i] = paramInfo()[(size_t) i].def;
        loadStyleDefaults (kLumen48);
        prepare (48000.0);
    }

    float get (int i) const { return value[(size_t) i].load (std::memory_order_relaxed); }
    void set (int i, float v)
    {
        const auto& p = paramInfo()[(size_t) i];
        if (! std::isfinite (v)) v = p.def;
        v = std::clamp (v, p.lo, p.hi);
        if (i == pStyle || i == pProgram || i == pFreeze) v = std::round (v);
        if (i == pProgram) v = std::min (v, (float) (machines()[(size_t) machine()].programs - 1));
        value[(size_t) i].store (v, std::memory_order_relaxed);
    }
    int machine() const { return std::clamp ((int) get (pStyle), 0, kMachines - 1); }
    int program() const { return std::clamp ((int) get (pProgram), 0, machines()[(size_t) machine()].programs - 1); }
    const Machine& voice() const { return machines()[(size_t) machine()]; }
    const Program& currentProgram() const { return voice().prog[(size_t) program()]; }

    // a machine's starting settings (every control)
    void loadStyleDefaults (int s)
    {
        s = std::clamp (s, 0, kMachines - 1);
        for (int i = 1; i < kParams; ++i) value[(size_t) i] = paramInfo()[(size_t) i].def;
        value[pStyle] = (float) s;
        auto setv = [this] (int i, float v) { value[(size_t) i] = v; };
        switch (s)
        {
            case kAmbitEcho: setv (pMix, 0.3f); setv (pTimeL, 250); setv (pTimeR, 250); setv (pFeedback, 0.3f); setv (pHiCut, 9000); setv (pModDepth, 0.1f); setv (pCharacter, 0.6f); setv (pPitchA, 0); break;
            case kAmbitRoom: setv (pDecay, 1.0f); setv (pSize, 0.4f); setv (pPredelay, 5); setv (pHiCut, 9000); setv (pCharacter, 0.6f); break;
            case kGoldleaf:  setv (pDecay, 2.4f); setv (pSize, 0.5f); setv (pPredelay, 10); setv (pHiCut, 14000); setv (pLowCut, 60); setv (pDiffusion, 0.9f); setv (pCharacter, 0); break;
            case kStarfield: setv (pDecay, 2.8f); setv (pSize, 0.7f); setv (pPredelay, 25); setv (pHiCut, 8000); setv (pModDepth, 0.5f); setv (pCharacter, 0.5f); break;
            case kPolyshift: setv (pMix, 0.5f); setv (pPitchA, 0); setv (pPitchB, 0); setv (pFine, 9); setv (pTimeL, 20); setv (pFeedback, 0); setv (pHiCut, 16000); setv (pCharacter, 0.2f); break;
            case kLumen20:   setv (pDecay, 2.0f); setv (pSize, 0.6f); setv (pPredelay, 15); setv (pHiCut, 8500); setv (pCharacter, 0.5f); break;
            case kLumen48:   setv (pDecay, 2.6f); setv (pSize, 0.75f); setv (pPredelay, 24); setv (pHiCut, 10000); setv (pModDepth, 0.35f); setv (pCharacter, 0.2f); break;
            case kLumen70:   setv (pDecay, 2.3f); setv (pSize, 0.65f); setv (pPredelay, 18); setv (pHiCut, 9500); setv (pCharacter, 0.35f); break;
            case kLumen81:   setv (pDecay, 2.5f); setv (pSize, 0.7f); setv (pPredelay, 20); setv (pHiCut, 11000); setv (pCharacter, 0.1f); break;
            case kLumen42:   setv (pMix, 0.3f); setv (pTimeL, 320); setv (pTimeR, 320); setv (pFeedback, 0.4f); setv (pHiCut, 7000); setv (pModRate, 0.3f); setv (pModDepth, 0.15f); setv (pCharacter, 0.6f); break;
            case kSpectra:   setv (pDecay, 2.0f); setv (pSize, 0.6f); setv (pPredelay, 15); setv (pHiCut, 9000); setv (pCharacter, 0.6f); break;
            case kQuadSpace: setv (pMix, 1.0f); setv (pModRate, 0.5f); setv (pModDepth, 0.5f); setv (pHiCut, 12000); setv (pCharacter, 0.3f); break;
            case kClarity:   setv (pMix, 1.0f); setv (pLoContour, 4); setv (pProcess, 4); break;
            default: break;
        }
    }

    void prepare (double sampleRate)
    {
        sr = sampleRate > 0 ? sampleRate : 48000.0;
        const int s = (int) std::ceil (sr);
        pre.setMax ((int) (0.55 * s));
        for (int i = 0; i < 8; ++i) fdn[(size_t) i].setMax ((int) (0.35 * s));
        for (auto& a : diff) a.l.setMax ((int) (0.03 * s));
        for (auto& l : dl) l.setMax ((int) (3.2 * s));
        for (auto& sh : shift) sh.setMax ((int) (0.12 * s));
        shimmerShift.setMax ((int) (0.12 * s));
        for (auto& c : cho) c.setMax ((int) (0.05 * s));
        for (auto& e : enhLow) e.setMax ((int) (0.01 * s));
        for (auto& e : enhMid) e.setMax ((int) (0.01 * s));
        reset();
    }

    void reset()
    {
        pre.clear();
        for (auto& ln : fdn) ln.clear();
        for (auto& ap : diff) ap.l.clear();
        for (auto& ln : dl) ln.clear();
        for (auto& sh : shift) sh.clear();
        shimmerShift.clear();
        for (auto& c : cho) c.clear();
        for (auto& e : enhLow) e.clear();
        for (auto& e : enhMid) e.clear();
        for (auto& f : damp) f.z = 0;
        for (auto& f : fb) f = 0;
        for (auto& f : loopLp) f.z = 0;
        for (auto& f : loopHp) f.z = 0;
        inLp.z = inHp.z = wetLpL.z = wetLpR.z = 0; wetLp2L.z = wetLp2R.z = 0;
        lfo = 0; envFast = envSlow = 0; envTime = 1.0e9; holdL = holdR = 0; crushPhase = 0;
        for (auto* bs : { &bandLo, &bandHi }) for (auto& bd : *bs) { bd.a.z = 0; bd.b.z = 0; }
        for (auto& bd : bandLo) bd.a.set (sr, 150);
        for (auto& bd : bandHi) bd.a.set (sr, 2400);
        lastMachine = -1; lastProgram = -1;
    }

    // audio thread: stereo in place
    void process (float* l, float* r, int n)
    {
        const int m = machine(), pg = program();
        if (m != lastMachine || pg != lastProgram) { reset(); lastMachine = m; lastProgram = pg; }
        const auto& mc = voice();
        const auto& prg = mc.prog[(size_t) pg];
        const float mix = get (pMix), outG = dbToGain (get (pOutput));
        float ip = 0, op = 0;
        setupFilters (prg);
        for (int i = 0; i < n; ++i)
        {
            const float xl = l[i], xr = r[i];
            ip = std::max (ip, std::max (std::abs (xl), std::abs (xr)));
            float wl = 0, wr = 0;
            switch (prg.core)
            {
                case Core::reverb:   reverb (xl, xr, wl, wr, prg); break;
                case Core::delay:    delay (xl, xr, wl, wr, prg); break;
                case Core::pitch:    pitch (xl, xr, wl, wr, prg); break;
                case Core::chorus:   chorus (xl, xr, wl, wr, prg); break;
                case Core::enhancer: enhancer (xl, xr, wl, wr); break;
            }
            if (prg.core != Core::enhancer) colourWet (wl, wr, mc);
            // width (mid / side on the wet signal)
            const float w = get (pWidth);
            const float mid = 0.5f * (wl + wr), side = 0.5f * (wl - wr) * w;
            wl = mid + side; wr = mid - side;
            float yl = (xl + (wl - xl) * mix) * outG, yr = (xr + (wr - xr) * mix) * outG;
            if (! std::isfinite (yl) || ! std::isfinite (yr)) { reset(); yl = yr = 0; }
            l[i] = yl; r[i] = yr;
            op = std::max (op, std::max (std::abs (yl), std::abs (yr)));
        }
        inPeak = ip; outPeak = op;
    }

    // the reverb's gate / reverse envelope now (for the display and the tests)
    float envelopeGain = 1;

private:
    double sr = 48000.0;
    int lastMachine = -1, lastProgram = -1;
    // reverb
    Line pre; std::array<Line, 8> fdn; std::array<Allpass, 4> diff; std::array<OnePole, 8> damp; std::array<float, 8> fbState {};
    OnePole inLp, inHp, wetLpL, wetLpR, wetLp2L, wetLp2R;
    Shifter shimmerShift;
    float lfo = 0, envFast = 0, envSlow = 0; double envTime = 1.0e9;
    // delay and pitch
    std::array<Line, 2> dl; std::array<float, 2> fb {}; std::array<OnePole, 2> loopLp, loopHp; std::array<Shifter, 2> shift;
    // chorus
    std::array<Line, 2> cho;
    // enhancer
    std::array<Line, 2> enhLow, enhMid; struct Band { OnePole a, b; }; std::array<Band, 2> bandLo {}, bandHi {};
    // converters' colour
    float holdL = 0, holdR = 0, crushPhase = 0;

    void setupFilters (const Program& prg)
    {
        inLp.set (sr, get (pHiCut)); inHp.set (sr, get (pLowCut));
        const double hc = std::min ((double) get (pHiCut) * prg.damp, sr * 0.45);
        for (auto& d : damp) d.set (sr, hc);
        for (auto& f : loopLp) f.set (sr, get (pHiCut));
        for (auto& f : loopHp) f.set (sr, get (pLowCut));
        const float vint = voice().vintage * get (pCharacter);
        const double bw = 20000.0 - vint * 14000.0;   // a vintage machine's converters: about 8 kHz at full character
        for (auto* f : { &wetLpL, &wetLpR, &wetLp2L, &wetLp2R }) f->set (sr, bw);
    }

    float lfoStep (float rate)
    {
        lfo += (float) (rate / sr);
        lfo -= std::floor (lfo);
        return lfo;
    }

    // ---- reverb ----
    void reverb (float xl, float xr, float& yl, float& yr, const Program& prg)
    {
        const bool freeze = get (pFreeze) > 0.5f;
        float x = 0.5f * (xl + xr);
        x = inHp.hp (inLp.lp (x));
        // the gate / reverse programs follow the input's hits
        const float a = std::abs (0.5f * (xl + xr));
        envFast = std::max (a, envFast * (float) std::exp (-1.0 / (0.005 * sr)));
        envSlow += (a - envSlow) * (float) (1.0 - std::exp (-1.0 / (0.12 * sr)));
        if (prg.envelope != 0 && envFast > 0.01f && envFast > envSlow * 2.2f && envTime > 0.03 * sr) envTime = 0;
        envTime += 1;

        pre.push (freeze ? 0.0f : x);
        const float pd = std::max (1.0f, get (pPredelay) * 0.001f * (float) sr);
        float in = pre.read (pd);
        if (prg.shimmer > 0)   // the pitch hall: an octave up fed back into the tank
        {
            const float fbIn = 0.5f * (fbState[0] + fbState[1]);
            in += prg.shimmer * shimmerShift.run (fbIn, 2.0f);
        }
        // diffusion
        const float dif = std::clamp (get (pDiffusion) * prg.diffusion / 0.75f, 0.0f, 1.0f);
        static const float apMs[4] = { 4.77f, 3.59f, 12.73f, 9.31f };
        const float size = std::clamp (get (pSize), 0.0f, 1.0f) * prg.sizeScale;
        for (int k = 0; k < 4; ++k)
        {
            auto& ap = diff[(size_t) k];
            ap.d = std::max (1, (int) (apMs[k] * (0.5f + size) * 0.001 * sr));
            ap.g = 0.45f + 0.3f * dif;
            if (dif > 0.02f) in = ap.run (in);
        }
        // early reflections, from the predelayed input
        static const float erMs[8] = { 7.1f, 11.3f, 16.9f, 23.2f, 31.7f, 40.9f, 52.6f, 61.3f };
        float erl = 0, err = 0;
        for (int k = 0; k < 8; ++k)
        {
            const float g = (1.0f - (float) k / 9.0f) * (k % 3 == 0 ? -1.0f : 1.0f);
            const float t = pre.read (pd + erMs[k] * (0.4f + 1.6f * size) * 0.001f * (float) sr);
            (k % 2 == 0 ? erl : err) += g * t;
        }
        // the tank: 8 lines, Hadamard mixing, damping and modulation in the loop
        static const float lineMs[8] = { 29.7f, 37.1f, 41.1f, 43.7f, 53.3f, 59.9f, 67.7f, 73.1f };
        const float ph = lfoStep (get (pModRate));
        const float depth = get (pModDepth) * prg.mod * 0.0012f * (float) sr;
        const float t60 = std::max (0.05f, get (pDecay));
        std::array<float, 8> o {};
        for (int k = 0; k < 8; ++k)
        {
            const float len = lineMs[k] * (0.35f + 1.65f * size) * 0.001f * (float) sr;
            const float mod = depth * std::sin (2.0f * (float) kPi * (ph + 0.125f * (float) k));
            const float d = len + mod;
            float v = fdn[(size_t) k].read (d);
            const float g = freeze ? 1.0f : (float) std::pow (10.0, -3.0 * (double) d / ((double) t60 * sr));
            if (! freeze) v = damp[(size_t) k].lp (v);
            o[(size_t) k] = v * g;
        }
        // fast Walsh-Hadamard, scaled to keep the energy
        for (int h = 1; h < 8; h <<= 1)
            for (int i = 0; i < 8; i += 2 * h)
                for (int j = i; j < i + h; ++j) { const float u = o[(size_t) j], v = o[(size_t) (j + h)]; o[(size_t) j] = u + v; o[(size_t) (j + h)] = u - v; }
        const float norm = 1.0f / std::sqrt (8.0f);
        for (int k = 0; k < 8; ++k)
        {
            const float v = o[(size_t) k] * norm;
            fdn[(size_t) k].push (v + (freeze ? 0.0f : in * (k % 2 == 0 ? 0.6f : -0.6f)));
            fbState[(size_t) k] = v;
        }
        float tl = 0, tr = 0;
        for (int k = 0; k < 8; ++k) (k % 2 == 0 ? tl : tr) += fbState[(size_t) k] * (k % 4 < 2 ? 1.0f : -1.0f);
        tl *= 0.7f; tr *= 0.7f;
        const float er = prg.erLevel;
        yl = tl * (1.0f - 0.5f * er) + erl * er * 0.5f;
        yr = tr * (1.0f - 0.5f * er) + err * er * 0.5f;
        // nonlinear programs: gated, or rising and cut (reverse)
        float eg = 1;
        if (prg.envelope != 0)
        {
            const double hold = std::max (0.05, (double) get (pDecay) * 0.4) * sr;   // DECAY sets the gate time (0.4 s per s)
            const double t = envTime;
            if (prg.envelope == 1) eg = t < hold ? 1.0f : (float) std::exp (-(t - hold) / (0.015 * sr));
            else eg = t < hold ? (float) std::pow (t / hold, 2.0) : (float) std::exp (-(t - hold) / (0.008 * sr));
        }
        envelopeGain = eg;
        yl *= eg; yr *= eg;
    }

    // ---- delay ----
    void delay (float xl, float xr, float& yl, float& yr, const Program& prg)
    {
        const bool hold = prg.delayMode == 4 && get (pFreeze) > 0.5f;
        const bool holdProgram = prg.delayMode == 4;
        const float ph = lfoStep (get (pModRate));
        const float s = (float) sr * 0.001f;
        float tL = get (pTimeL), tR = get (pTimeR), fbk = get (pFeedback), depthMs = get (pModDepth) * 2.0f;
        if (prg.delayMode == 2) { tL = std::min (tL, 40.0f); tR = std::min (tR, 40.0f) * 1.13f; fbk = 0; depthMs = 0.5f + get (pModDepth) * 3.0f; }   // doubling
        if (prg.delayMode == 3) { tL = tR = 0.6f + 6.0f * (0.5f + 0.5f * std::sin (2.0f * (float) kPi * ph)) * (0.2f + 0.8f * get (pModDepth)); depthMs = 0; }      // flange sweep
        if (holdProgram && hold) fbk = 1.0f;
        const float ratio = std::pow (2.0f, (get (pPitchA) + get (pFine) * 0.01f) / 12.0f);
        for (int c = 0; c < 2; ++c)
        {
            const float x = c == 0 ? xl : xr;
            const float t = (c == 0 ? tL : tR) * s;
            const float mod = depthMs * s * std::sin (2.0f * (float) kPi * (ph + 0.25f * (float) c));
            float w = dl[(size_t) c].read (std::max (1.0f, t + mod));
            if (! hold) w = loopHp[(size_t) c].hp (loopLp[(size_t) c].lp (w));
            if (prg.delayMode == 1) w = shift[(size_t) c].run (w, ratio);   // each repeat a step further in pitch
            const float in = hold ? 0.0f : x;
            dl[(size_t) c].push (in + std::clamp (fbk, 0.0f, hold ? 1.0f : 0.98f) * w);
            (c == 0 ? yl : yr) = w;
        }
        if (prg.delayMode == 3) { yl = 0.5f * (xl + yl); yr = 0.5f * (xr + yr); }    // a flanger is the mix of the two
    }

    // ---- pitch ----
    void pitch (float xl, float xr, float& yl, float& yr, const Program& prg)
    {
        const float x = 0.5f * (xl + xr);
        float a = get (pPitchA), b = get (pPitchB);
        const float fine = get (pFine);
        if (prg.pitchMode == 1) { a = 0; b = 0; }   // micro shift: only the fine detune, one voice up, one down
        const float ra = std::pow (2.0f, (a + fine * 0.01f) / 12.0f), rb = std::pow (2.0f, (b - fine * 0.01f) / 12.0f);
        const float win = (float) sr * (prg.pitchMode == 1 ? 0.025f : 0.045f);
        shift[0].window = win; shift[1].window = win * 1.07f;
        float in0 = x, in1 = x;
        const float s = (float) sr * 0.001f;
        if (prg.pitchMode >= 2)   // shift + delay, crystal: the voices go through a delay that feeds back into them
        {
            const float t = std::max (1.0f, get (pTimeL) * s);
            const float fbk = std::clamp (get (pFeedback), 0.0f, 0.95f);
            in0 = x + fbk * loopLp[0].lp (dl[0].read (t));
            in1 = x + fbk * loopLp[1].lp (dl[1].read (t * (prg.pitchMode == 3 ? 1.5f : 1.0f)));
        }
        float va = shift[0].run (in0, prg.pitchMode == 3 ? std::max (ra, 2.0f) : ra);
        float vb = shift[1].run (in1, rb);
        if (prg.pitchMode >= 2) { dl[0].push (va); dl[1].push (vb); }
        va = loopHp[0].hp (va); vb = loopHp[1].hp (vb);
        yl = va; yr = vb;
        (void) xr;
    }

    // ---- chorus ----
    void chorus (float xl, float xr, float& yl, float& yr, const Program& prg)
    {
        static const float rates[4] = { 0.25f, 0.25f, 0.5f, 0.6f }, depths[4] = { 0.35f, 0.6f, 0.85f, 1.0f };
        const int mode = std::clamp (prg.chorusMode, 0, 3);
        const float rate = rates[mode] * (0.25f + 1.5f * get (pModRate) / 1.0f);
        const float ph = lfoStep (std::clamp (rate, 0.05f, 8.0f));
        const float tri = 2.0f * std::abs (2.0f * ph - 1.0f) - 1.0f;   // a triangle, as the bucket-brigade designs use
        const float s = (float) sr * 0.001f;
        const float depth = depths[mode] * (0.4f + 1.2f * get (pModDepth)) * 1.6f * s;
        const float base = 6.0f * s;
        const float x = 0.5f * (xl + xr);
        cho[0].push (x); cho[1].push (x);
        const float a = loopLp[0].lp (cho[0].read (base + depth * tri));
        const float b = loopLp[1].lp (cho[1].read (base - depth * tri));
        // the dry signal stays in the middle; the two sweeps spread out, each partly cancelled on the other side
        yl = xl + 0.7f * a - 0.3f * b;
        yr = xr + 0.7f * b - 0.3f * a;
    }

    // ---- enhancer ----
    void enhancer (float xl, float xr, float& yl, float& yr)
    {
        const float lo = dbToGain (get (pLoContour) * 1.2f), hi = dbToGain (get (pProcess) * 1.2f);
        const int dLo = std::max (1, (int) (0.0025 * sr)), dMid = std::max (1, (int) (0.0005 * sr));
        for (int c = 0; c < 2; ++c)
        {
            const float x = c == 0 ? xl : xr;
            auto& bl = bandLo[(size_t) c]; auto& bh = bandHi[(size_t) c];
            const float low = bl.a.lp (x);
            const float rest = x - low;
            const float high = bh.a.hp (rest);
            const float mid = rest - high;
            // the lows and mids are held back a little behind the highs, so the attacks come through first
            enhLow[(size_t) c].push (low); enhMid[(size_t) c].push (mid);
            (c == 0 ? yl : yr) = enhLow[(size_t) c].tap (dLo - 1) * lo + enhMid[(size_t) c].tap (dMid - 1) + high * hi;
        }
    }

    // ---- the converters' colour on the wet signal ----
    void colourWet (float& wl, float& wr, const Machine& mc)
    {
        const float v = mc.vintage * get (pCharacter);
        if (v <= 0.001f) return;
        wl = wetLp2L.lp (wetLpL.lp (wl)); wr = wetLp2R.lp (wetLpR.lp (wr));
        const float bits = 16.0f - 6.0f * v;   // down to 10 bits
        const float q = std::pow (2.0f, bits - 1.0f);
        wl = std::round (wl * q) / q; wr = std::round (wr * q) / q;
    }
};

// ---------------------------------------------------------------- by index, for hosts
inline float getParam (const Processor& p, int i) { return p.get (i); }
inline void setParam (Processor& p, int i, float v) { p.set (i, v); }
}
