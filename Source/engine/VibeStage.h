#pragma once
// MagVibe's pitch vibrato, after the optical one-stage phase shifter in hand-built Magnavibe-type pedals. JUCE-free.
//
//   LFO -> LED -> LDR (lights up quickly, fades slowly) -> phase shift -> pitch bend
//
// Q1 is a phase splitter: its collector gives the signal upside down, its emitter the right way up. C2 (0.1 uF) from the
// collector and the LDR from the emitter meet at the output. With equal collector and emitter resistors the splitter drives
// that pair like two ideal sources, so the stage is a first-order all-pass, (1 - sRC) / (1 + sRC): the level stays put and
// only the phase turns, at a frequency set by the LDR. While the phase is moving, the pitch is bent (a small Doppler shift):
// sharp as the LDR lights up, flat as it fades. The uneven lag of the LDR therefore shapes the bend itself.
#include <algorithm>
#include <cmath>

namespace magvibe
{
// The light on the LDR, 0 .. 1. osc is the oscillator (-1 .. 1), depth 0 .. 1, lag 0 .. 1.
class BulbLag
{
public:
    void prepare (double sampleRate, double lag)
    {
        rise = 1.0 - std::exp (-1.0 / (sampleRate * (0.005 + 0.015 * lag)));
        fall = 1.0 - std::exp (-1.0 / (sampleRate * (0.020 + 0.120 * lag)));
    }
    void reset() { light = 0.5; }
    double process (double osc, double depth)
    {
        const double target = 0.5 + 0.5 * depth * osc;
        light += (target - light) * (target > light ? rise : fall);
        return light;
    }
    double value() const { return light; }

private:
    double rise = 1.0, fall = 1.0, light = 0.5;
};

// LDR conductance (siemens) for a given light: about 1.5 kohm fully lit, 2 Mohm in the dark
inline double ldrConductance (double light)
{
    return 1.0 / 2.0e6 + 1.0 / 1.5e3 * std::pow (std::max (light, 1.0e-6), 0.8);
}

// One channel of the C2 / LDR phase shifter, solved with the trapezoidal rule, including whatever loads its output: the network
// is passive, so the next stage's input resistance is part of the sound. The state is the voltage on C2, as in the circuit, so
// a moving LDR bends the pitch without clicks.
class PhaseStage
{
public:
    void reset() { state = 0.0; }
    // g = T / (2 C2) * LDR conductance, load = T / (2 C2) * conductance of the load
    double process (double x, double g, double load)
    {
        const double out = ((g - 1.0) * x + state) / (1.0 + g + load);
        state = 2.0 * (out + x) - state;
        return out;
    }

private:
    double state = 0.0;
};

// The Fetzer Valve: a common-source JFET whose source resistor is sized (Rs = 0.83 Vp / Idss) to bend it from its own square law
// to the 3/2-power law of a triode. Average J201, 9 V supply, parts from the published design notes: gain about 4.8 (13.6 dB).
namespace fetzer
{
    constexpr double Vcc = 9.0, Vp = 0.83, Idss = 0.64e-3, Rs = 1076.0, Rd = 10.3e3, gateOhms = 1.0e6;

    // drain voltage for a gate voltage, exact in cut-off, saturation and the triode region
    inline double drain (double vg)
    {
        const double K = 2.0 * Idss / (Vp * Vp), u = vg + Vp;
        if (u <= 0.0) return Vcc;
        const double Rt = Rd + Rs, ov = 2.0 * u / (1.0 + std::sqrt (1.0 + 2.0 * K * Rs * u));
        double I = 0.5 * K * ov * ov;
        if (Vcc - I * Rt < ov)
        {
            const double A = K * (0.5 * Rt * Rt - Rs * Rt), B = K * (u * Rt + Vcc * Rs - Vcc * Rt) + 1.0, C = K * (0.5 * Vcc * Vcc - Vcc * u);
            I = (-B + std::sqrt (std::max (0.0, B * B - 4.0 * A * C))) / (2.0 * A);
        }
        return Vcc - I * Rd;
    }
}
}
