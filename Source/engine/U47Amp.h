#pragma once
// The U47 microphone amplifier as an output stage (Umberto, December 26: "What would happen if we created the power section
// for a U-47 and made that just a circuit? ... the entire board going into the circuit would be like the capsule", and
// "stage it with the right power going into it so it doesn't fry"). The mix is turned down to the voltage a capsule gives,
// goes through the tube and the output transformer, and comes back as loud as it went in.
//
// PUBLISHED (what people who measured or service these microphones give):
//   - tube VF14, a pentode wired as a triode, plate at about 35 V, grid 1.1 V below the cathode, about 0.55 mA
//   - 105 V supply, about 90 V at the top of the 100k plate resistor, which agrees with 0.55 mA
//   - 29 ohm in the heater circuit: 39.5 mA through it makes the 1.1 V. The heater sets the bias, not the tube's own
//     current, so the bias does not sag with the music
//   - 100M grid resistor; capsule 70 pF (cardioid) or 140 pF (omni); 1 uF into the transformer
//   - transformer BV8: 2600 to 400 turns (6.5:1), 40 Hz to 20 kHz within 0.5 dB at 0.775 V into 2k
//   - microphone: 25 mV per pascal, under 0.8% distortion at 110 dB
// ESTIMATED (no published figure found):
//   - the triode's amplification factor and how softly it cuts off, and where its grid starts to draw current
//   - the transformer's inductance (chosen to meet its 40 Hz figure) and where its core saturates
//   - a 2k load behind the microphone
// The omni capsule is used, because its low end reaches an octave lower: a whole mix needs it.
//
// The tube is alias-suppressed without oversampling (second-order ADAA, Adaa.h), about 0.6 samples of delay.
// Off, it is a plain wire. mix blends it with the dry sound: 1 is the amplifier alone, 0 the dry sound, both in step with each other.
// drive is in dB: 0 puts a mix at -18 dBFS RMS where a 110 dB sound puts the microphone.
#include "Adaa.h"
#include <algorithm>
#include <cmath>

namespace mdaw::u47
{
    constexpr double kTwoPi = 6.283185307179586;

    constexpr double supply = 90.0, plateR = 100.0e3, plateV = 35.0, bias = -1.1;
    constexpr double idleI = (supply - plateV) / plateR;                // 0.55 mA
    constexpr double gridR = 100.0e6, capsuleC = 140.0e-12, couplingC = 1.0e-6;
    constexpr double turns = 6.5, loadR = 2000.0 * turns * turns;       // the 2k load as the primary sees it
    constexpr double micSensitivity = 0.025, pascalsAt110 = 6.3246;     // V/Pa at the output, RMS

    constexpr double mu = 20.0, cutoffSoft = 0.2, muSlope = 0.14;       // estimated; muSlope: its gain eases off as the grid goes down, per volt
    // these three were set so the second harmonic at 110 dB comes to the 0.5% measured on a replacement VF14 in this circuit
    constexpr double gridI0 = 3.0e-6, gridSoft = 0.1;                   // estimated: 3 uA at 0 V, e-fold every 0.1 V
    constexpr double primaryL = 135.0, fluxKnee = 0.05;                 // estimated: henries, volt-seconds

    // plate current, amps: the three-halves law, with a soft cutoff
    inline double space (double vg, double va)
    {
        const double e = (bias + (std::exp (muSlope * (vg - bias)) - 1.0) / muSlope + std::max (va, 0.0) / mu) / cutoffSoft;
        const double s = cutoffSoft * (e > 30.0 ? e : std::log1p (std::exp (e)));
        return s * std::sqrt (s);
    }
    inline double perveance() { static const double k = idleI / space (bias, plateV); return k; }

    // the plate's movement in volts, upside down (the transformer is wired so the mix comes out upright), for a grid
    // movement x: where the tube's curve meets the load it drives (100k beside the transformer's load)
    inline double plateSwing (double x)
    {
        const double load = plateR * loadR / (plateR + loadR), k = perveance();
        double lo = 0.0, hi = plateV + idleI * load;                    // current rises with voltage, the load line falls
        for (int i = 0; i < 60; ++i)
        {
            const double va = 0.5 * (lo + hi);
            if (k * space (bias + x, va) > idleI + (plateV - va) / load) hi = va; else lo = va;
        }
        return plateV - 0.5 * (lo + hi);
    }

    inline const ufx::adaa::TableCurve& table()
    {
        static const ufx::adaa::TableCurve t = [] { ufx::adaa::TableCurve c; c.build ([] (double x) { return plateSwing (x); }, 8.0, 0.3, 2048); return c; }();
        return t;
    }

    inline double stageGain()   { static const double g = (plateSwing (1.0e-3) - plateSwing (-1.0e-3)) / 2.0e-3; return g; }
    // grid volts for a full scale sample at drive 0: -18 dBFS RMS lands where a 110 dB sound puts the tube
    inline double capsuleVolts() { static const double v = pascalsAt110 * micSensitivity * turns / stageGain() * std::pow (10.0, 18.0 / 20.0); return v; }

    class Amp
    {
    public:
        void prepare (double rate)
        {
            sr = rate; dt = 1.0 / rate; fadeStep = 1.0 / (0.03 * rate); glide = 1.0 - std::exp (-1.0 / (0.02 * rate));
            table();
            const double ra = 1.0 / ((idle (0.01) - idle (-0.01)) / 0.02);
            sourceR = ra * plateR / (ra + plateR);
            driveDb = 1.0e9; w = 0.0;
            reset();
        }

        void reset()
        {
            for (auto& s : side) { s = Side(); s.tube.reset (ref()); }
            fresh = true;
        }

        // true while there is something to hear, so the caller may skip it otherwise
        bool active (bool on) const { return on || w > 0.0; }

        void run (float* l, float* r, int n, bool on, double drive, double mix = 1.0)
        {
            if (! active (on)) return;                                  // off: a plain wire
            if (w <= 0.0)
            {
                reset();
                if (n > 0) { side[0].dry.reset (clean (l[0])); side[1].dry.reset (clean (r[0])); }   // the dry path picks the mix up where it is, not at zero
            }
            drive = std::isfinite (drive) ? std::clamp (drive, -24.0, 24.0) : 0.0;
            if (drive != driveDb)
            {
                driveDb = drive;
                inTarget = capsuleVolts() * std::pow (10.0, drive / 20.0);
                lossTarget = makeup (inTarget) * inTarget;
            }
            mix = std::isfinite (mix) ? std::clamp (mix, 0.0, 1.0) : 1.0;
            if (fresh) { mixNow = mix; inGain = inTarget; loss = lossTarget; fresh = false; }
            float* ch[2] = { l, r };
            for (int i = 0; i < n; ++i)
            {
                w = on ? std::min (1.0, w + fadeStep) : std::max (0.0, w - fadeStep);
                mixNow += (mix - mixNow) * glide;
                inGain += (inTarget - inGain) * glide; loss += (lossTarget - loss) * glide;
                const double outGain = loss / inGain;               // always what the way in took off, also while the drive is moving
                for (int c = 0; c < 2; ++c)
                {
                    const double x = clean (ch[c][i]);
                    Side& s = side[c];
                    const double plate = s.comp.process (s.tube.process (grid (s, x * inGain), ref()));
                    const double wet = transformer (s, plate) * outGain;
                    const double dry = s.dry.process (x);
                    ch[c][i] = (float) (dry + (wet - dry) * w * mixNow);
                }
            }
        }

    private:
        struct Side
        {
            double charge = 0.0;                    // on the capsule, volts
            double vc = 0.0, flux = 0.0, v = 0.0;   // coupling capacitor, core, primary volts
            ufx::adaa::Adaa2 tube;
            ufx::adaa::Compensator comp;
            ufx::adaa::LinearMatch dry;
        };

        static double clean (float x) { return std::isfinite (x) ? std::clamp ((double) x, -16.0, 16.0) : 0.0; }
        static ufx::adaa::TableRef ref() { return { &table() }; }
        static double idle (double dv) { return perveance() * space (bias, plateV + dv); }

        // The capsule is a tiny capacitor into 100M, so the bottom octave eases off. If the grid is driven up to where it
        // draws current, that current charges the capsule and pushes the tube towards cutoff until the 100M lets it go.
        double grid (Side& s, double x) const
        {
            const double a = dt / (capsuleC * gridR), b = dt / capsuleC * gridI0, u = x - s.charge;
            double v = u / (1.0 + a);
            if (v > 0.3)
            {
                v = std::min (v, -bias + gridSoft * std::log (1.0 + u / b));       // above the answer, so Newton walks down to it
                for (int k = 0; k < 12; ++k)
                {
                    const double e = b * std::exp ((v + bias) / gridSoft);
                    const double step = (v * (1.0 + a) + e - u) / (1.0 + a + e / gridSoft);
                    v -= step;
                    if (std::abs (step) < 1.0e-9) break;
                }
            }
            s.charge = x - v;
            return v;
        }

        // 1 uF into the primary, whose core saturates when low notes push it hard. e: the plate's swing with the load already on it
        double transformer (Side& s, double e) const
        {
            const double k = (sourceR + loadR) / loadR, half = 0.5 * dt;
            const double open = e * k;                                   // the same source without the load
            // v = open - vc - sourceR (v / loadR + iL (flux)),  flux += half (v + vOld),  vc += dt i / C
            double v = s.v;
            for (int it = 0; it < 4; ++it)
            {
                const double f = s.flux + half * (v + s.v), q = f / fluxKnee, q4 = q * q * q * q;
                const double iL = f / primaryL * (1.0 + q4), slope = half / primaryL * (1.0 + 5.0 * q4);
                const double err = v * k + s.vc + sourceR * iL - open, step = err / (k + sourceR * slope);
                v -= step;
                if (std::abs (step) < 1.0e-9) break;
            }
            s.flux += half * (v + s.v);
            s.vc += dt / couplingC * (open - s.vc - v) / sourceR;
            s.v = v;
            return v;
        }

        // back to the loudness that went in: the tube squeezes a little when pushed, so measure it at the usual mix level
        static double makeup (double volts)
        {
            double in = 0.0, out = 0.0, mean = 0.0, y[64];
            const double peak = std::sqrt (2.0) * std::pow (10.0, -18.0 / 20.0);
            for (int i = 0; i < 64; ++i)
            {
                const double x = peak * std::sin (kTwoPi * (i + 0.5) / 64.0);
                y[i] = table().f (std::min (x * volts, -bias)); mean += y[i] / 64.0; in += x * x;
            }
            for (double v : y) out += (v - mean) * (v - mean);
            return std::sqrt (in / out);
        }

        double sr = 48000.0, dt = 1.0 / 48000.0, fadeStep = 1.0, glide = 1.0, sourceR = 13.0e3;
        double w = 0.0, driveDb = 1.0e9, inTarget = 0.0, lossTarget = 1.0, inGain = 1.0, loss = 1.0;
        double mixNow = 1.0;
        bool fresh = true;
        Side side[2];
    };
}
