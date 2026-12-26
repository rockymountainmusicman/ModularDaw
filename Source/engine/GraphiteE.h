#pragma once

// Graphite E: the first console theme (JUCE-free DSP). Inspired by the classic large-format British in-line desk of the
// late 1970s and 80s, with original names only.
//
//   GraphiteStrip    one channel's processing up to the insert point:
//                    input gain and phase > high-pass (18 dB/oct) and low-pass (12 dB/oct) >
//                    dynamics (compressor / limiter and gate / expander) > 4-band EQ (or EQ before dynamics) >
//                    a light console drive
//                    The EQ has two voicings: Soft (broad, gentle, shelves only) and Hard (steeper, gain-dependent Q,
//                    bell switches on the outer bands, a little more drive).
//   GraphiteBusComp  the mix-bus compressor: stepped ratio, attack and release with an auto release, makeup, and a
//                    gain-reduction meter.
//
// Controls are atomics written by the UI and read once per block. Filter coefficients are only rebuilt when a control
// moved, and moving controls are smoothed per block so sweeps do not zip.
#include "Graph.h"
#include "ConsoleModules.h"
#include "Adaa.h"
#include "Bookends.h"
#include "WideDesk.h"

#include <cmath>
#include <algorithm>
#include <array>

namespace mdaw
{
    constexpr double kPi = 3.14159265358979323846;

    // The console drive's distortion part, drive (x) - x, with c = clamp (x, -1.5, 1.5):
    //     -0.9 (x - c) - k c^3 / 3
    // with its antiderivatives, for alias suppression without oversampling (second-order ADAA, see Adaa.h). Only this
    // small part goes through ADAA; the clean signal is added back untouched, so the console keeps its exact phase.
    struct DriveResidual
    {
        double k = 0.06;
        static constexpr double L = 1.5;
        double f (double x) const { const double c = std::clamp (x, -L, L); return -0.9 * (x - c) - k * c * c * c / 3.0; }
        double F1 (double x) const
        {
            const double a = std::abs (x);
            if (a <= L) return -k * x * x * x * x / 12.0;
            const double d = a - L;
            return -k * L * L * L * L / 12.0 - 0.45 * d * d - k * L * L * L / 3.0 * d;
        }
        double F2 (double x) const
        {
            const double a = std::abs (x);
            double v;
            if (a <= L) v = -k * a * a * a * a * a / 60.0;
            else
            {
                const double d = a - L;
                v = -k * L * L * L * L * L / 60.0 - k * L * L * L * L / 12.0 * d - 0.15 * d * d * d - k * L * L * L / 6.0 * d * d;
            }
            return x < 0.0 ? -v : v;
        }
    };

    // transposed direct form II biquad, one per channel
    struct Biquad
    {
        double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
        double zl1 = 0, zl2 = 0, zr1 = 0, zr2 = 0;

        void reset() { zl1 = zl2 = zr1 = zr2 = 0; }
        void setIdentity() { b0 = 1; b1 = b2 = a1 = a2 = 0; }

        inline float tickL (float x) { const double y = b0 * x + zl1; zl1 = b1 * x - a1 * y + zl2; zl2 = b2 * x - a2 * y; return (float) y; }
        inline float tickR (float x) { const double y = b0 * x + zr1; zr1 = b1 * x - a1 * y + zr2; zr2 = b2 * x - a2 * y; return (float) y; }

        void run (float* l, float* r, int n)
        {
            for (int i = 0; i < n; ++i) { l[i] = tickL (l[i]); r[i] = tickR (r[i]); }
        }

        void set (double nb0, double nb1, double nb2, double na0, double na1, double na2)
        {
            b0 = nb0 / na0; b1 = nb1 / na0; b2 = nb2 / na0; a1 = na1 / na0; a2 = na2 / na0;
        }

        void set (const wide::Coefs& c) { b0 = c[0]; b1 = c[1]; b2 = c[2]; a1 = c[3]; a2 = c[4]; }

        // RBJ cookbook shapes
        void lowPass (double sr, double f, double q)
        {
            const double w = 2 * kPi * f / sr, c = std::cos (w), al = std::sin (w) / (2 * q);
            set ((1 - c) / 2, 1 - c, (1 - c) / 2, 1 + al, -2 * c, 1 - al);
        }
        void highPass (double sr, double f, double q)
        {
            const double w = 2 * kPi * f / sr, c = std::cos (w), al = std::sin (w) / (2 * q);
            set ((1 + c) / 2, -(1 + c), (1 + c) / 2, 1 + al, -2 * c, 1 - al);
        }
        void highPass1 (double sr, double f)   // first order, as a biquad
        {
            const double k = std::tan (kPi * f / sr);
            set (1, -1, 0, 1 + k, k - 1, 0);
        }
        void bell (double sr, double f, double q, double db)
        {
            const double A = std::pow (10.0, db / 40.0), w = 2 * kPi * f / sr, c = std::cos (w), al = std::sin (w) / (2 * q);
            set (1 + al * A, -2 * c, 1 - al * A, 1 + al / A, -2 * c, 1 - al / A);
        }
        void lowShelf (double sr, double f, double s, double db)
        {
            const double A = std::pow (10.0, db / 40.0), w = 2 * kPi * f / sr, c = std::cos (w), sn = std::sin (w);
            const double al = sn / 2 * std::sqrt ((A + 1 / A) * (1 / s - 1) + 2), sq = 2 * std::sqrt (A) * al;
            set (A * ((A + 1) - (A - 1) * c + sq), 2 * A * ((A - 1) - (A + 1) * c), A * ((A + 1) - (A - 1) * c - sq),
                 (A + 1) + (A - 1) * c + sq, -2 * ((A - 1) + (A + 1) * c), (A + 1) + (A - 1) * c - sq);
        }
        void highShelf (double sr, double f, double s, double db)
        {
            const double A = std::pow (10.0, db / 40.0), w = 2 * kPi * f / sr, c = std::cos (w), sn = std::sin (w);
            const double al = sn / 2 * std::sqrt ((A + 1 / A) * (1 / s - 1) + 2), sq = 2 * std::sqrt (A) * al;
            set (A * ((A + 1) + (A - 1) * c + sq), -2 * A * ((A - 1) + (A + 1) * c), A * ((A + 1) + (A - 1) * c - sq),
                 (A + 1) - (A - 1) * c + sq, 2 * ((A - 1) - (A + 1) * c), (A + 1) - (A - 1) * c - sq);
        }
    };

    inline float gainToDb (float g) { return g > 1e-9f ? 20.0f * std::log10 (g) : -180.0f; }
    // per-sample versions for the dynamics loops (float natural log / exp are cheaper than log10 / pow)
    inline float fastToDb (float g) { return g > 1e-9f ? 8.68588964f * std::log (g) : -180.0f; }
    inline float fastFromDb (float d) { return std::exp (0.115129255f * d); }
    inline double coeffFor (double ms, double sr) { return ms <= 0 ? 0.0 : std::exp (-1.0 / (0.001 * ms * sr)); }

    // a control smoothed once per block, flagging when the value has changed enough to rebuild coefficients
    struct Smoothed
    {
        float value = 0, target = 0;
        bool step (float t, float amount = 0.35f)
        {
            target = t;
            if (std::abs (target - value) < 1e-4f) { const bool moved = std::abs (target - value) > 0.0f; value = target; return moved; }
            value += (target - value) * amount;
            return true;
        }
    };

    class GraphiteStrip final : public Processor
    {
    public:
        enum Voicing { soft = 0, hard = 1 };
        // The console the strip sounds like (picked for the whole console, not saved per strip):
        //   Graphite E   the in-line desk above
        //   Albion A     a 1970s British studio desk: no dynamics, broad sweepable mids, shelves with a
        //                musical overshoot, 12 dB/oct high-pass, a rich transformer preamp
        //   Northgate 12 a late-60s studio desk in the British large-studio style: Bass and Treble shelves, a
        //                stepped Presence boost or cut, a limiter-compressor on every channel, crisp solid-state drive
        //   Marlow 73    a classic class-A module style: stepped inductor EQ (LF shelf, one mid bell, a fixed 12 kHz
        //                shelf), stepped high-pass, heavy transformer colour with a low-end bump, no dynamics
        //   Ridgeline 16 a US discrete-op-amp desk style: a punchy preamp with a transformer Weight switch, a stepped
        //                3-band EQ whose Q tightens as you boost or cut (peak or shelf on the outer bands), a
        //                stepped 12 dB/oct high-pass, no channel dynamics (that is what its 500 slots are for)
        //   Hartwell 80  a late-70s British large-format desk in the style of its four-band class-A modules: stepped
        //                frequencies on every band, a high and a low Q on both mids, shelves that can switch to a peak,
        //                a stepped 18 dB/oct high-pass, transformer weight a touch lighter than the Marlow's, no dynamics
        //                (a working name; Umberto picks the real one)
        //   Cumberland 57  an American tube desk of the 1950s, in the style of the broadcast desks that studios recorded
        //                on: no filters and no mids, only a Low and a High shelf (8 dB either way, full at 50 Hz and
        //                12 kHz, in 2 dB steps), single-ended tube stages that add a round second harmonic, transformers
        //                that ease off at both ends, and a Push key that drives the tubes harder at the same loudness.
        //                Its bus limiter is TubeLimiter.h
        //   Evenlode 95  the wide-band British desk that followed the Graphite E's kind in the 1990s: a direct path with next
        //                to no colour of its own, an EQ that stays open to the top of the band (WideDesk.h) in two
        //                characters, Taper (the mids narrow as they go further, the shelves dip before they lift) and Even
        //                (constant width, plain shelves or bells), and gentle averaging dynamics with a peak switch. Its
        //                bus compressor is NineBusComp.h
        enum Model { graphiteE = 0, albionA = 1, northgate12 = 2, marlow73 = 3, ridgeline16 = 4, hartwell80 = 5, cumberland57 = 6, evenlode95 = 7 };
        static constexpr int kModels = 8;
        std::atomic<int> model { graphiteE };

        // the stepped switch positions of the models that have them
        static constexpr std::array<float, 8> kPresenceHz { 500, 800, 1200, 1800, 2800, 4200, 6500, 10000 };
        static constexpr std::array<float, 4> kMarlowLfHz { 35, 60, 110, 220 };
        static constexpr std::array<float, 6> kMarlowMidHz { 360, 700, 1600, 3200, 4800, 7200 };
        static constexpr std::array<float, 4> kMarlowHpfHz { 50, 80, 160, 300 };
        static constexpr std::array<float, 7> kRidgeLfHz { 30, 40, 50, 100, 200, 300, 400 };
        static constexpr std::array<float, 7> kRidgeMidHz { 200, 400, 600, 800, 1500, 3000, 5000 };
        static constexpr std::array<float, 7> kRidgeHfHz { 2500, 5000, 7500, 10000, 12500, 15000, 20000 };
        static constexpr std::array<float, 4> kRidgeHpfHz { 50, 80, 120, 200 };
        static constexpr std::array<float, 13> kRidgeGainDb { -12, -9, -6, -4, -3, -2, 0, 2, 3, 4, 6, 9, 12 };
        static constexpr std::array<float, 5> kHartLfHz { 35, 60, 100, 180, 330 };
        static constexpr std::array<float, 6> kHartLmfHz { 220, 360, 700, 1600, 3200, 4800 };
        static constexpr std::array<float, 6> kHartHmfHz { 1500, 2200, 3300, 4700, 6800, 10000 };
        static constexpr std::array<float, 3> kHartHfHz { 10000, 12000, 16000 };
        static constexpr std::array<float, 4> kHartHpfHz { 45, 70, 160, 360 };
        static float hartStep (float db) { return std::clamp (2.0f * std::round (db / 2.0f), -16.0f, 16.0f); }   // 2 dB detents
        static float cumbStep (float db) { return std::clamp (2.0f * std::round (db / 2.0f), -8.0f, 8.0f); }      // 2 dB detents, 8 dB at most
        template <size_t N> static float nearest (const std::array<float, N>& a, float v)
        {
            float best = a[0];
            for (auto x : a) if (std::abs (std::log (x / std::max (1.0f, v))) < std::abs (std::log (best / std::max (1.0f, v)))) best = x;
            return best;
        }
        // whether this model has the part at all (the panel hides what it doesn't have)
        static bool hasDynamics (int m) { return m == graphiteE || m == northgate12 || m == evenlode95; }
        static bool hasGate (int m) { return m == graphiteE || m == evenlode95; }
        static bool hasFilters (int m) { return m != cumberland57; }

        // input
        std::atomic<float> inputDb { 0.0f };            // -20 .. +20
        std::atomic<bool>  phase { false };
        // filters (0 = out)
        std::atomic<float> hpfHz { 0.0f };              // 16 .. 350
        std::atomic<float> lpfHz { 0.0f };              // 3k .. 22k
        // dynamics
        std::atomic<bool>  dynIn { false };
        std::atomic<float> compThreshDb { 0.0f };       // -30 .. +10 (0 dBFS-ish ref)
        std::atomic<float> compRatio { 1.0f };          // 1 (off) .. 20 (limit)
        std::atomic<float> compReleaseS { 0.3f };       // 0.1 .. 4
        std::atomic<bool>  compFast { false };          // fast attack
        std::atomic<float> gateThreshDb { -80.0f };     // -80 (off) .. 0
        std::atomic<float> gateRangeDb { 20.0f };       // 0 .. 40
        std::atomic<float> gateReleaseS { 0.2f };       // 0.05 .. 4
        std::atomic<bool>  expander { false };          // 2:1 downward expander instead of a gate
        std::atomic<bool>  compPeak { false };          // Evenlode: the compressor listens to peaks, with a hard knee
        std::atomic<float> gateHoldS { 0.02f };         // Evenlode: how long the gate stays open, 0 .. 4
        // EQ
        std::atomic<bool>  eqIn { true };
        std::atomic<int>   voicing { soft };
        std::atomic<bool>  dynPreEq { false };          // dynamics after the EQ by default; true puts them first
        std::atomic<float> lfDb { 0 }, lfHz { 100 };     // 30 .. 450
        std::atomic<bool>  lfBell { false };
        std::atomic<float> lmfDb { 0 }, lmfHz { 600 }, lmfQ { 1.0f };    // 200 .. 2.5k, Q 0.5 .. 2.5
        std::atomic<float> hmfDb { 0 }, hmfHz { 3000 }, hmfQ { 1.0f };   // 600 .. 7k
        std::atomic<float> hfDb { 0 }, hfHz { 10000 };   // 1.5k .. 16k
        std::atomic<bool>  hfBell { false };
        std::atomic<bool>  weight { false };            // Ridgeline: the input transformer's extra weight and push. Cumberland: its Push key. Marlow: DRIVE
        std::atomic<bool>  lineIn { false };            // Marlow 73: the LINE input (off: MIC, through the mic transformer, as before)
        // Northgate: the lustre box, an outboard presence box patched into the channel (in the manner of the British
        // studio presence boxes of the '60s): a broad lift or cut at one of four points, out by default
        static constexpr std::array<float, 4> kLustreHz { 2700, 3500, 8000, 10000 };
        std::atomic<float> lustre { 0.0f };            // 0 = out, 1..4 = kLustreHz
        std::atomic<float> lustreDb { 4.0f };          // -10 .. +10

        // meters
        std::atomic<float> compGrDb { 0.0f }, gateGrDb { 0.0f };

        // every control by name, for sessions: v (name, atomic) for float, bool and int controls
        template <typename V> void visit (V&& v)
        {
            v ("input", inputDb); v ("phase", phase); v ("hpf", hpfHz); v ("lpf", lpfHz);
            v ("dyn", dynIn); v ("compThresh", compThreshDb); v ("compRatio", compRatio); v ("compRelease", compReleaseS);
            v ("compFast", compFast); v ("gateThresh", gateThreshDb); v ("gateRange", gateRangeDb); v ("gateRelease", gateReleaseS);
            v ("expander", expander); v ("eq", eqIn); v ("voicing", voicing); v ("dynPreEq", dynPreEq);
            v ("lfDb", lfDb); v ("lfHz", lfHz); v ("lfBell", lfBell); v ("lmfDb", lmfDb); v ("lmfHz", lmfHz); v ("lmfQ", lmfQ);
            v ("hmfDb", hmfDb); v ("hmfHz", hmfHz); v ("hmfQ", hmfQ); v ("hfDb", hfDb); v ("hfHz", hfHz); v ("hfBell", hfBell);
            v ("weight", weight); v ("lineIn", lineIn); v ("compPeak", compPeak); v ("gateHold", gateHoldS); v ("lustre", lustre); v ("lustreDb", lustreDb);
        }

        void prepare (double sampleRate, int) override
        {
            sr = sampleRate;
            for (auto* b : allFilters()) b->reset();
            dirty = true;
            compEnv = gateEnv = 0; compGain = gateGain = 1; holdLeft = 0; wideDyn.reset();
            driveL.reset(); driveR.reset();
            lastModel = -1; dcL = dcR = 0; lastLustre = 0;
            boost.prepare (sampleRate);
        }

        // Bookends (Bookends.h): the console points a track's strip at the switch; buses leave it null
        const std::atomic<bool>* bookends = nullptr;
        const std::atomic<int>* bookendsWhere = nullptr;   // 1: both stages sit on the main output instead, none here
        bookends::TrackBoost boost;

        void process (const StereoBuf* in, StereoBuf* out, int n) override
        {
            float* l = out[0].l; float* r = out[0].r;

            // input gain (ramped) and phase
            const float tIn = dbToGain (inputDb.load()) * (phase.load() ? -1.0f : 1.0f);
            if (bookends != nullptr)   // the booster sits in front of the strip, like a pedal before the preamp
            {
                if (l != in[0].l) std::copy (in[0].l, in[0].l + n, l);
                if (r != in[0].r) std::copy (in[0].r, in[0].r + n, r);
                boost.run (l, r, n, bookends->load() && (bookendsWhere == nullptr || bookendsWhere->load() == 0));
                for (int i = 0; i < n; ++i)
                {
                    const float g = inGain + (tIn - inGain) * (float) (i + 1) / (float) n;
                    l[i] *= g; r[i] *= g;
                }
            }
            else
                for (int i = 0; i < n; ++i)
                {
                    const float g = inGain + (tIn - inGain) * (float) (i + 1) / (float) n;
                    l[i] = in[0].l[i] * g; r[i] = in[0].r[i] * g;
                }
            inGain = tIn;

            const int m = std::clamp (model.load(), 0, kModels - 1);
            if (m != lastModel) { lastModel = m; dirty = true; setTone (m); }
            updateFilters();

            if (hpfOn) { if (m != albionA && m != ridgeline16) hp1.run (l, r, n); hp2.run (l, r, n); }   // Albion, Ridgeline: 12 dB/oct
            if (lpfOn) lp.run (l, r, n);

            const bool eq = eqIn.load(), dyn = dynIn.load() && hasDynamics (m);
            if (dyn && dynPreEq.load()) runDynamics (m, l, r, n);
            if (eq) { lf.run (l, r, n); lmf.run (l, r, n); hmf.run (l, r, n); hf.run (l, r, n); }
            if (dyn && ! dynPreEq.load()) runDynamics (m, l, r, n);
            if (! dyn) { if (m == evenlode95) wideDyn.reset(); compGrDb.store (0); gateGrDb.store (0); }
            // Northgate's lustre box, after the channel's own tone and limiter (it is out unless a point is chosen)
            {
                const int pt = lustreIndex();
                if (m == northgate12 && pt > 0)
                {
                    const float db = std::clamp (lustreDb.load(), -10.0f, 10.0f);
                    if (pt != lastLustre || db != lastLustreDb)
                    {
                        if (lastLustre <= 0) lustreEq.reset();
                        lustreEq.bell (sr, kLustreHz[(size_t) pt - 1], pt >= 3 ? 0.8 : 1.0, db);
                        lastLustre = pt; lastLustreDb = db;
                    }
                    lustreEq.run (l, r, n);
                }
                else lastLustre = 0;
            }

            // console drive: a gentle curve that only shows near full scale (drive (x, k)), alias-suppressed
            const bool heavy = m == ridgeline16 && weight.load();
            const bool line = m == marlow73 && lineIn.load();
            const float k = m == albionA ? 0.12f : m == northgate12 ? 0.16f : m == marlow73 ? (line ? 0.10f : 0.14f) : m == hartwell80 ? 0.13f
                          : m == ridgeline16 ? (heavy ? 0.2f : 0.13f) : m == cumberland57 ? 0.15f : m == evenlode95 ? 0.01f
                          : voicing.load() == hard ? 0.10f : 0.06f;
            for (auto* d : { &driveL, &driveR })
                if (d->curve.k != (double) k) { d->curve.k = k; d->curveChanged(); }
            const bool tubes = m == cumberland57;
            const bool marlowDrive = m == marlow73;     // DRIVE: the same, more into the preamp and its transformer, taken off after
            const float push0 = push, push1 = weight.load() && (tubes || marlowDrive) ? kPush : 1.0f;
            if (tubes || marlowDrive)                   // Push: more level into the tubes, taken off again after them
            {
                push = push1;
                if (push0 != 1.0f || push1 != 1.0f)
                    for (int i = 0; i < n; ++i) { const float g = ramp (push0, push1, i, n); l[i] *= g; r[i] *= g; }
            }
            for (int i = 0; i < n; ++i)
            {
                l[i] += (float) driveL.process (l[i]);
                r[i] += (float) driveR.process (r[i]);
            }
            // the transformer models: a little even-harmonic lean (with its DC taken out) and their fixed tone
            if (m != graphiteE && m != evenlode95)      // Evenlode has no transformers: nothing is added, down to DC
            {
                const float a = m == marlow73 ? (line ? 0.035f : 0.07f) : m == hartwell80 ? 0.055f : m == albionA ? 0.045f : m == ridgeline16 ? (heavy ? 0.05f : 0.02f)
                              : tubes ? 0.085f : 0.015f;
                for (int i = 0; i < n; ++i)
                {
                    const float yl = l[i] + a * l[i] * l[i], yr = r[i] + a * r[i] * r[i];
                    dcL += (yl - dcL) * dcCoef; dcR += (yr - dcR) * dcCoef;
                    l[i] = yl - dcL; r[i] = yr - dcR;
                }
                if (marlowDrive && (push0 != 1.0f || push1 != 1.0f))
                    for (int i = 0; i < n; ++i) { const float g = 1.0f / ramp (push0, push1, i, n); l[i] *= g; r[i] *= g; }
                if (tubes)
                {
                    if (push0 != 1.0f || push1 != 1.0f)
                        for (int i = 0; i < n; ++i) { const float g = 1.0f / ramp (push0, push1, i, n); l[i] *= g; r[i] *= g; }
                    tubeTop.run (l, r, n);
                }
                tone.run (l, r, n);
                if (heavy) weightTone.run (l, r, n);
            }
        }

    private:
        double sr = 48000.0;
        float inGain = 1.0f;
        Biquad hp1, hp2, lp, lf, lmf, hmf, hf;
        bool hpfOn = false, lpfOn = false, dirty = true;
        Smoothed sHpf, sLpf, sLfDb, sLfHz, sLmfDb, sLmfHz, sLmfQ, sHmfDb, sHmfHz, sHmfQ, sHfDb, sHfHz;
        int lastVoicing = -1; bool lastLfBell = false, lastHfBell = false;
        int lastModel = -1;
        Biquad tone;                      // a model's fixed colour: Marlow's low bump, Albion's air, Northgate's softer top
        Biquad weightTone;                // Ridgeline's Weight: a firmer low end from the input transformer
        Biquad lustreEq;                  // Northgate's lustre box
        int lastLustre = 0; float lastLustreDb = 0;
        int lustreIndex() const { return std::clamp ((int) std::lround (lustre.load()), 0, (int) kLustreHz.size()); }
        Biquad tubeTop;                   // Cumberland's output transformer easing off at the top (tone is its bottom end)
        static constexpr float kPush = 2.0f;                 // Cumberland's Push: 6 dB more into the tubes
        float push = 1.0f;
        static float ramp (float a, float b, int i, int n) { return a + (b - a) * (float) (i + 1) / (float) n; }
        float dcL = 0, dcR = 0, dcCoef = 0.0007f;

        void setTone (int m)
        {
            tone.reset();
            dcCoef = (float) (1.0 - std::exp (-2.0 * kPi * 5.0 / sr));
            if (m == marlow73) tone.lowShelf (sr, 70.0, 0.9, 0.8);
            else if (m == albionA) tone.highShelf (sr, 12000.0, 0.7, 0.6);
            else if (m == northgate12) tone.lowPass (sr, std::min (19000.0, sr * 0.45), 0.6);
            else if (m == ridgeline16) tone.lowShelf (sr, 90.0, 0.8, 0.4);   // a touch of punch low down
            else if (m == hartwell80) tone.lowShelf (sr, 55.0, 0.8, 0.5);    // weight from its transformers, lighter than the Marlow's
            else if (m == cumberland57) tone.highPass (sr, 18.0, 0.8);
            else tone.setIdentity();
            tubeTop.reset();
            tubeTop.lowPass (sr, std::min (20500.0, sr * 0.45), 0.6);
            push = weight.load() && (model.load() == cumberland57 || model.load() == marlow73) ? kPush : 1.0f;
            weightTone.reset();
            weightTone.lowShelf (sr, 60.0, 0.9, 1.6);
        }

        double compEnv = 0, gateEnv = 0, compGain = 1, gateGain = 1;
        float lastRed = 0;
        int holdLeft = 0;
        ufx::adaa::Shaper<DriveResidual> driveL, driveR;

        std::array<Biquad*, 7> allFilters() { return { &hp1, &hp2, &lp, &lf, &lmf, &hmf, &hf }; }

        static float drive (float x, float k)
        {
            // x - k x^3 / 3: unity at low levels, a little odd-harmonic thickening near full scale, soft beyond 1.5
            const float c = std::clamp (x, -1.5f, 1.5f);
            return c - k * c * c * c / 3.0f + (x - c) * 0.1f;
        }

        void updateFilters()
        {
            bool moved = dirty;
            dirty = false;
            const int v = voicing.load();
            const bool bells = v == hard || model.load() == ridgeline16 || model.load() == evenlode95;   // Ridgeline's outer bands switch peak / shelf
            const bool lb = lfBell.load() && bells, hb = hfBell.load() && bells;
            if (v != lastVoicing || lb != lastLfBell || hb != lastHfBell) { moved = true; lastVoicing = v; lastLfBell = lb; lastHfBell = hb; }

            const int m = std::clamp (model.load(), 0, kModels - 1);
            float hpf = hasFilters (m) ? hpfHz.load() : 0.0f;   // a filter set on another desk is not heard on one without filters
            const float lpf = hasFilters (m) ? lpfHz.load() : 0.0f;
            if (m == marlow73 && hpf > 0) hpf = nearest (kMarlowHpfHz, hpf);
            if (m == ridgeline16 && hpf > 0) hpf = nearest (kRidgeHpfHz, hpf);
            if (m == hartwell80 && hpf > 0) hpf = nearest (kHartHpfHz, hpf);
            if (sHpf.step (hpf > 0 ? hpf : 16.0f) | sLpf.step (lpf > 0 ? lpf : 22000.0f) || (hpf > 0) != hpfOn || (lpf > 0) != lpfOn)
            {
                hpfOn = hpf > 0; lpfOn = lpf > 0;
                hp1.highPass1 (sr, clampF (sHpf.value));
                hp2.highPass (sr, clampF (sHpf.value), 1.0);           // 6 + 12 = 18 dB/oct, slightly underdamped
                lp.lowPass (sr, clampF (sLpf.value), 0.707);
            }

            // each model reads the same EQ controls its own way
            float lfF = lfHz.load(), lmfF = lmfHz.load(), hmfF = hmfHz.load(), hfF = hfHz.load();
            float lfG = lfDb.load(), lmfG = lmfDb.load(), hmfG = hmfDb.load(), hfG = hfDb.load();
            if (m == northgate12)
            {
                hmfF = nearest (kPresenceHz, hmfF); lmfG = 0;
                lfG = std::clamp (lfG, -10.0f, 10.0f); hfG = std::clamp (hfG, -10.0f, 10.0f); hmfG = std::clamp (hmfG, -10.0f, 10.0f);
            }
            else if (m == marlow73)
            {
                lfF = nearest (kMarlowLfHz, lfF); lmfF = nearest (kMarlowMidHz, lmfF); hfF = 12000; hmfG = 0;
            }
            else if (m == ridgeline16)   // stepped: frequencies and gains click to their positions
            {
                lfF = nearest (kRidgeLfHz, lfF); lmfF = nearest (kRidgeMidHz, lmfF); hfF = nearest (kRidgeHfHz, hfF); hmfG = 0;
                auto step = [] (float g) { float best = 0; for (auto x : kRidgeGainDb) if (std::abs (x - g) < std::abs (best - g)) best = x; return best; };
                lfG = step (lfG); lmfG = step (lmfG); hfG = step (hfG);
            }
            else if (m == hartwell80)   // every frequency stepped, the gains in 2 dB detents
            {
                lfF = nearest (kHartLfHz, lfF); lmfF = nearest (kHartLmfHz, lmfF); hmfF = nearest (kHartHmfHz, hmfF); hfF = nearest (kHartHfHz, hfF);
                lfG = hartStep (lfG); lmfG = hartStep (lmfG); hmfG = hartStep (hmfG); hfG = hartStep (hfG);
            }
            else if (m == cumberland57)
            {
                lfG = cumbStep (lfG); hfG = cumbStep (hfG); lmfG = hmfG = 0;
            }
            else if (m == evenlode95 && v == soft)      // Taper: the outer bands' keys move the mids' ranges instead
            {
                if (hfBell.load()) hmfF *= 3.0f;
                if (lfBell.load()) lmfF /= 3.0f;
            }
            else if (m == albionA)
            {
                lfG = std::clamp (lfG, -15.0f, 15.0f); lmfG = std::clamp (lmfG, -15.0f, 15.0f);
                hmfG = std::clamp (hmfG, -15.0f, 15.0f); hfG = std::clamp (hfG, -15.0f, 15.0f);
            }
            bool eqMoved = moved;
            eqMoved |= sLfDb.step (lfG); eqMoved |= sLfHz.step (lfF);
            eqMoved |= sLmfDb.step (lmfG); eqMoved |= sLmfHz.step (lmfF); eqMoved |= sLmfQ.step (lmfQ.load());
            eqMoved |= sHmfDb.step (hmfG); eqMoved |= sHmfHz.step (hmfF); eqMoved |= sHmfQ.step (hmfQ.load());
            eqMoved |= sHfDb.step (hfG); eqMoved |= sHfHz.step (hfF);
            if (! eqMoved) return;

            if (m == albionA)   // broad fixed-width mids, shelves that overshoot a little the way that desk's do
            {
                lf.lowShelf (sr, clampF (sLfHz.value), 1.4, sLfDb.value);
                lmf.bell (sr, clampF (sLmfHz.value), 0.75, sLmfDb.value);
                hmf.bell (sr, clampF (sHmfHz.value), 0.75, sHmfDb.value);
                hf.highShelf (sr, clampF (sHfHz.value), 1.4, sHfDb.value);
                return;
            }
            if (m == northgate12)   // gentle shelves and a broad presence lift
            {
                lf.lowShelf (sr, clampF (sLfHz.value), 0.6, sLfDb.value);
                lmf.setIdentity();
                hmf.bell (sr, clampF (sHmfHz.value), 0.9, sHmfDb.value);
                hf.highShelf (sr, clampF (sHfHz.value), 0.6, sHfDb.value);
                return;
            }
            if (m == ridgeline16)   // proportional Q: broad for small moves, tighter the further you go
            {
                auto pq = [] (float db) { return 0.45 + std::abs (db) * 0.11; };
                if (lfBell.load()) lf.bell (sr, clampF (sLfHz.value), pq (sLfDb.value), sLfDb.value);
                else               lf.lowShelf (sr, clampF (sLfHz.value), 0.9, sLfDb.value);
                lmf.bell (sr, clampF (sLmfHz.value), pq (sLmfDb.value), sLmfDb.value);
                hmf.setIdentity();
                if (hfBell.load()) hf.bell (sr, clampF (sHfHz.value), pq (sHfDb.value), sHfDb.value);
                else               hf.highShelf (sr, clampF (sHfHz.value), 0.9, sHfDb.value);
                return;
            }
            if (m == hartwell80)   // the mids' Q switch: the Q knob past its middle is the high Q; shelves or peaks
            {
                const bool lmHi = sLmfQ.value >= 1.2f, hmHi = sHmfQ.value >= 1.2f;   // the default Q (1) is the low one
                if (lfBell.load()) lf.bell (sr, clampF (sLfHz.value), 0.8, sLfDb.value);
                else               lf.lowShelf (sr, clampF (sLfHz.value), 1.3, sLfDb.value);   // a small dip before the lift
                lmf.bell (sr, clampF (sLmfHz.value), lmHi ? 1.8 : 0.7, sLmfDb.value);
                hmf.bell (sr, clampF (sHmfHz.value), hmHi ? 1.8 : 0.7, sHmfDb.value);
                if (hfBell.load()) hf.bell (sr, clampF (sHfHz.value), 0.8, sHfDb.value);
                else               hf.highShelf (sr, clampF (sHfHz.value), 1.0, sHfDb.value);
                return;
            }
            if (m == cumberland57)   // two broad shelves at fixed places, all of their lift or cut reached by 50 Hz and 12 kHz
            {
                lf.lowShelf (sr, 115.0, 0.9, sLfDb.value);
                lmf.setIdentity(); hmf.setIdentity();
                hf.highShelf (sr, 5000.0, 0.9, sHfDb.value);
                return;
            }
            if (m == evenlode95)   // curves that stay open at the top. Both characters agree at full lift or cut
            {
                const bool even = v == hard;
                auto q = [even] (float set, float db) { return even ? (double) set : set * (0.4 + 0.6 * std::min (1.0, std::abs (db) / 20.0)); };
                const double s = even ? 0.9 : 1.7;
                lf.set (lb && even ? wide::bell (sr, clampF (sLfHz.value), 2.5, sLfDb.value) : wide::lowShelf (sr, clampF (sLfHz.value), s, sLfDb.value));
                lmf.set (wide::bell (sr, clampF (sLmfHz.value), q (sLmfQ.value, sLmfDb.value), sLmfDb.value));
                hmf.set (wide::bell (sr, clampF (sHmfHz.value), q (sHmfQ.value, sHmfDb.value), sHmfDb.value));
                hf.set (hb && even ? wide::bell (sr, clampF (sHfHz.value), 2.5, sHfDb.value) : wide::highShelf (sr, clampF (sHfHz.value), s, sHfDb.value));
                return;
            }
            if (m == marlow73)   // inductor-style: the shelf dips just before it lifts, the mid widens as it boosts
            {
                lf.lowShelf (sr, clampF (sLfHz.value), 1.6, sLfDb.value);
                lmf.bell (sr, clampF (sLmfHz.value), 0.8 + std::abs (sLmfDb.value) / 30.0, sLmfDb.value);
                hmf.setIdentity();
                hf.highShelf (sr, 12000.0 > sr * 0.45 ? sr * 0.45 : 12000.0, 0.8, sHfDb.value);
                return;
            }

            // Soft: broad and gentle. Hard: Q narrows as you boost or cut further, shelves get a small overshoot.
            auto q = [v] (float baseQ, float db) { return v == hard ? baseQ * (1.0 + std::abs (db) / 10.0) : baseQ * 0.8; };
            const double shelfS = v == hard ? 1.25 : 0.8;
            if (lb) lf.bell (sr, clampF (sLfHz.value), q (0.9f, sLfDb.value), sLfDb.value);
            else    lf.lowShelf (sr, clampF (sLfHz.value), shelfS, sLfDb.value);
            lmf.bell (sr, clampF (sLmfHz.value), q (sLmfQ.value, sLmfDb.value), sLmfDb.value);
            hmf.bell (sr, clampF (sHmfHz.value), q (sHmfQ.value, sHmfDb.value), sHmfDb.value);
            if (hb) hf.bell (sr, clampF (sHfHz.value), q (0.9f, sHfDb.value), sHfDb.value);
            else    hf.highShelf (sr, clampF (sHfHz.value), shelfS, sHfDb.value);
        }

        float clampF (float f) const { return (float) std::clamp ((double) f, 10.0, sr * 0.45); }

        wide::Dynamics wideDyn;           // Evenlode's
        void runDynamics (int m, float* l, float* r, int n)
        {
            if (m != evenlode95) { dynamics (l, r, n); return; }
            wide::Dynamics::Settings s;
            s.ratio = compRatio.load(); s.threshDb = compThreshDb.load(); s.releaseS = compReleaseS.load(); s.peak = compPeak.load(); s.fast = compFast.load();
            s.gateDb = gateThreshDb.load(); s.rangeDb = gateRangeDb.load(); s.holdS = gateHoldS.load(); s.gateReleaseS = gateReleaseS.load(); s.expander = expander.load();
            wideDyn.process (l, r, n, sr, s);
            compGrDb.store (wideDyn.compDb); gateGrDb.store (wideDyn.gateDb);
        }

        void dynamics (float* l, float* r, int n)
        {
            // compressor: peak-sensing, soft knee, stereo-linked, automatic makeup
            const bool ng = model.load() == northgate12;   // Northgate: a wide-kneed limiter-compressor that lets go slowly after hard work
            const float ratio = std::max (1.0f, compRatio.load()), th = compThreshDb.load();
            const double att = coeffFor (compFast.load() ? (ng ? 0.4 : 1.0) : (ng ? 4.0 : 10.0), sr);
            const double relBase = 1000.0 * compReleaseS.load(), relFixed = coeffFor (relBase, sr);
            const float makeup = ratio > 1.0f ? std::max (0.0f, -th) * (1.0f - 1.0f / ratio) * 0.5f : 0.0f;
            const float makeupG = dbToGain (makeup);
            const float knee = ng ? 12.0f : 6.0f;

            // gate / expander
            const float gth = ng ? -80.0f : gateThreshDb.load(), range = gateRangeDb.load();
            const bool gateOn = gth > -79.5f, exp = expander.load();
            const double gAtt = coeffFor (0.1, sr), gRel = coeffFor (1000.0 * gateReleaseS.load(), sr);
            const double envRel = coeffFor (20.0, sr);
            const int hold = (int) (0.02 * sr);
            const double floorG = dbToGain (-range);

            float maxComp = 0, maxGate = 0;
            for (int i = 0; i < n; ++i)
            {
                const double x = std::max (std::abs (l[i]), std::abs (r[i]));

                // gate first, on the raw level
                double gg = 1.0;
                if (gateOn)
                {
                    gateEnv = x > gateEnv ? x : x + (gateEnv - x) * envRel;
                    const double envDb = fastToDb ((float) gateEnv);
                    double want;
                    if (envDb >= gth) { want = 1.0; holdLeft = hold; }
                    else if (holdLeft > 0) { --holdLeft; want = 1.0; }
                    else if (exp) want = std::max (floorG, (double) fastFromDb ((float) (envDb - gth)));   // 2:1 below threshold
                    else want = floorG;
                    gateGain = want > gateGain ? want + (gateGain - want) * gAtt : want + (gateGain - want) * gRel;
                    gg = gateGain;
                }

                double cg = 1.0;
                if (ratio > 1.0f)
                {
                    const double y = x * gg;
                    const double rel = ng ? coeffFor (relBase * (1.0 + (double) lastRed / 6.0), sr) : relFixed;
                    compEnv = y > compEnv ? y + (compEnv - y) * att : y + (compEnv - y) * rel;
                    const float e = fastToDb ((float) compEnv), over = e - th;
                    float red = 0;
                    if (over > knee * 0.5f) red = over * (1.0f - 1.0f / ratio);
                    else if (over > -knee * 0.5f) { const float t = over + knee * 0.5f; red = (1.0f - 1.0f / ratio) * t * t / (2.0f * knee); }
                    cg = fastFromDb (-red) * makeupG;
                    lastRed = red;
                    maxComp = std::max (maxComp, red);
                }
                if (gateOn) maxGate = std::max (maxGate, -fastToDb ((float) gg));
                const float g = (float) (gg * cg);
                l[i] *= g; r[i] *= g;
            }
            compGrDb.store (maxComp);
            gateGrDb.store (maxGate);
        }
    };

    class GraphiteBusComp final : public Processor
    {
    public:
        static constexpr float kAttackMs[]  = { 0.1f, 0.3f, 1.0f, 3.0f, 10.0f, 30.0f };
        static constexpr float kReleaseS[]  = { 0.1f, 0.3f, 0.6f, 1.2f, -1.0f };   // -1 = auto
        static constexpr float kRatios[]    = { 2.0f, 4.0f, 10.0f };

        std::atomic<bool>  in { false };
        std::atomic<float> threshDb { 0.0f };    // -20 .. +10
        std::atomic<int>   ratio { 1 };          // index into kRatios
        std::atomic<int>   attack { 3 };         // index into kAttackMs
        std::atomic<int>   release { 4 };        // index into kReleaseS
        std::atomic<float> makeupDb { 0.0f };    // 0 .. +15
        std::atomic<float> mix { 1.0f };         // 0 (dry) .. 1 (all compressed): parallel compression
        std::atomic<float> grDb { 0.0f };        // meter

        template <typename V> void visit (V&& v)
        {
            v ("in", in); v ("thresh", threshDb); v ("ratio", ratio); v ("attack", attack); v ("release", release); v ("makeup", makeupDb); v ("mix", mix);
        }

        void prepare (double sampleRate, int) override { sr = sampleRate; env = slow = 0; gain = 1; }

        void process (const StereoBuf* i, StereoBuf* o, int n) override
        {
            float* l = o[0].l; float* r = o[0].r;
            for (int k = 0; k < n; ++k) { l[k] = i[0].l[k]; r[k] = i[0].r[k]; }
            if (! in.load()) { grDb.store (0); return; }

            const float th = threshDb.load(), ra = kRatios[std::clamp (ratio.load(), 0, 2)];
            const double at = coeffFor (kAttackMs[std::clamp (attack.load(), 0, 5)], sr);
            const float relS = kReleaseS[std::clamp (release.load(), 0, 4)];
            const bool autoRel = relS < 0;
            const double rel = coeffFor (1000.0 * (autoRel ? 0.1 : relS), sr), relSlow = coeffFor (1200.0, sr);
            const float mk = dbToGain (makeupDb.load());
            const float wetMix = std::clamp (mix.load(), 0.0f, 1.0f);
            float peak = 0;
            for (int k = 0; k < n; ++k)
            {
                const double x = std::max (std::abs (l[k]), std::abs (r[k]));
                const double over = std::max (0.0, (double) fastToDb ((float) x) - th) * (1.0 - 1.0 / ra);   // wanted reduction, dB
                // attack towards more reduction, release towards less; auto release blends a fast and a slow release
                if (over > env) env = over + (env - over) * at;
                else env = over + (env - over) * rel;
                if (autoRel)
                {
                    slow = over > slow ? over + (slow - over) * at : over + (slow - over) * relSlow;
                    env = std::max (env, slow * 0.6);
                }
                gain = fastFromDb ((float) -env) * mk;
                const float g = 1.0f + ((float) gain - 1.0f) * wetMix;   // the dry signal blended with the compressed one
                l[k] *= g; r[k] *= g;
                peak = std::max (peak, (float) env);
            }
            grDb.store (peak);
        }

    private:
        double sr = 48000.0, env = 0, slow = 0, gain = 1;
    };
}
