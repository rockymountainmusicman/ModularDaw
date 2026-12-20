// Phase 1 gate: 48 input channels and 16 buses into a stereo mix at 96 kHz, 128-sample blocks.
// The strip DSP is a stand-in for a theme channel (preamp saturation, 4-band EQ + HPF, compressor, fader / pan) of about
// the cost the theme models will have; the point is the engine's overhead and a first CPU figure, not the sound.
#include "engine/Engine.h"
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <thread>

using namespace mdaw;

struct Biquad
{
    float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1l = 0, z2l = 0, z1r = 0, z2r = 0;
    void peak (double sr, double f, double q, double db)
    {
        const double A = std::pow (10.0, db / 40.0), w = 2 * M_PI * f / sr, al = std::sin (w) / (2 * q), a0 = 1 + al / A;
        b0 = (float) ((1 + al * A) / a0); b1 = (float) (-2 * std::cos (w) / a0); b2 = (float) ((1 - al * A) / a0);
        a1 = b1; a2 = (float) ((1 - al / A) / a0);
    }
    void hpf (double sr, double f)
    {
        const double w = 2 * M_PI * f / sr, al = std::sin (w) / (2 * 0.707), a0 = 1 + al, c = std::cos (w);
        b0 = (float) ((1 + c) / 2 / a0); b1 = (float) (-(1 + c) / a0); b2 = b0; a1 = (float) (-2 * c / a0); a2 = (float) ((1 - al) / a0);
    }
    inline void run (float* L, float* R, int n)
    {
        for (int i = 0; i < n; ++i)
        {
            const float yl = b0 * L[i] + z1l; z1l = b1 * L[i] - a1 * yl + z2l; z2l = b2 * L[i] - a2 * yl; L[i] = yl;
            const float yr = b0 * R[i] + z1r; z1r = b1 * R[i] - a1 * yr + z2r; z2r = b2 * R[i] - a2 * yr; R[i] = yr;
        }
    }
};

// one node per strip section, as the console will have them
struct Pre final : Processor
{
    void process (const StereoBuf* in, StereoBuf* out, int n) override
    {
        for (int i = 0; i < n; ++i) { out[0].l[i] = std::tanh (1.5f * in[0].l[i]) * 0.7f; out[0].r[i] = std::tanh (1.5f * in[0].r[i]) * 0.7f; }
    }
};

struct Eq final : Processor
{
    Biquad b[5];
    void prepare (double sr, int) override
    {
        b[0].hpf (sr, 60); b[1].peak (sr, 100, 0.7, 2); b[2].peak (sr, 600, 1.0, -3); b[3].peak (sr, 3000, 1.2, 2); b[4].peak (sr, 10000, 0.7, 1.5);
    }
    void process (const StereoBuf* in, StereoBuf* out, int n) override
    {
        std::memcpy (out[0].l, in[0].l, sizeof (float) * (size_t) n); std::memcpy (out[0].r, in[0].r, sizeof (float) * (size_t) n);
        for (auto& f : b) f.run (out[0].l, out[0].r, n);
    }
};

struct Comp final : Processor
{
    float env = 0, att = 0, rel = 0;
    void prepare (double sr, int) override { att = (float) std::exp (-1.0 / (0.003 * sr)); rel = (float) std::exp (-1.0 / (0.15 * sr)); }
    void process (const StereoBuf* in, StereoBuf* out, int n) override
    {
        for (int i = 0; i < n; ++i)
        {
            const float x = std::max (std::abs (in[0].l[i]), std::abs (in[0].r[i]));
            env = x > env ? att * env + (1 - att) * x : rel * env + (1 - rel) * x;
            const float db = 20.0f * std::log10 (env + 1e-9f), over = std::max (0.0f, db + 18.0f);
            const float g = std::pow (10.0f, -over * 0.75f / 20.0f);
            out[0].l[i] = g * in[0].l[i]; out[0].r[i] = g * in[0].r[i];
        }
    }
};

struct Fader final : Processor
{
    float gl, gr;
    explicit Fader (float pan) { gl = std::cos ((pan + 1) * (float) M_PI / 4); gr = std::sin ((pan + 1) * (float) M_PI / 4); }
    void process (const StereoBuf* in, StereoBuf* out, int n) override
    {
        for (int i = 0; i < n; ++i) { out[0].l[i] = gl * in[0].l[i]; out[0].r[i] = gr * in[0].r[i]; }
    }
};

struct Result { double avg, worst; int nodes, cables; };

static Result runBench (int threads, double seconds)
{
    const double sr = 96000; const int block = 128, channels = 48, buses = 16;
    Engine e (channels, 1);
    e.setThreads (threads);
    e.prepare (sr, block);
    auto& g = e.graph();

    std::vector<int> bus, busEq, busComp;
    const int mixEq = e.add (std::make_shared<Eq>(), "mix eq"), mixComp = e.add (std::make_shared<Comp>(), "mix comp");
    for (int b = 0; b < buses; ++b)
    {
        bus.push_back (e.add (std::make_shared<Fader> (0.0f), "bus")); busEq.push_back (e.add (std::make_shared<Eq>(), "bus eq")); busComp.push_back (e.add (std::make_shared<Comp>(), "bus comp"));
        g.connect ({ { bus.back(), 0 }, { busEq.back(), 0 } }); g.connect ({ { busEq.back(), 0 }, { busComp.back(), 0 } });
        g.connect ({ { busComp.back(), 0 }, { mixEq, 0 } });
    }
    for (int c = 0; c < channels; ++c)
    {
        const int pre = e.add (std::make_shared<Pre>(), "pre"), eq = e.add (std::make_shared<Eq>(), "eq"), comp = e.add (std::make_shared<Comp>(), "comp");
        const int fad = e.add (std::make_shared<Fader> (-1.0f + 2.0f * (float) c / (channels - 1)), "fader");
        g.connect ({ { e.inputNode(), c }, { pre, 0 } }); g.connect ({ { pre, 0 }, { eq, 0 } }); g.connect ({ { eq, 0 }, { comp, 0 } });
        g.connect ({ { comp, 0 }, { fad, 0 } });
        g.connect ({ { fad, 0 }, { mixEq, 0 } });
        g.connect ({ { fad, 0 }, { bus[(size_t) (c % buses)], 0 }, 0.3f });
    }
    g.connect ({ { mixEq, 0 }, { mixComp, 0 } }); g.connect ({ { mixComp, 0 }, { e.outputNode(), 0 } });
    e.commit();

    std::vector<std::vector<float>> in ((size_t) channels, std::vector<float> (block)), out (2, std::vector<float> (block));
    std::vector<const float*> ip; for (auto& v : in) ip.push_back (v.data());
    std::vector<float*> op; for (auto& v : out) op.push_back (v.data());

    long t = 0;
    auto fill = [&] { for (int c = 0; c < channels; ++c) for (int i = 0; i < block; ++i) in[(size_t) c][(size_t) i] = 0.3f * std::sin (0.001f * (float) (c + 1) * (float) (t + i)); t += block; };
    for (int i = 0; i < 200; ++i) { fill(); e.process (ip.data(), channels, op.data(), 2, block); }   // warm up

    const long blocks = (long) (seconds * sr / block);
    double worst = 0, used = 0;
    for (long b = 0; b < blocks; ++b)
    {
        fill();   // the test signal is made outside the timing
        const auto s = std::chrono::steady_clock::now();
        e.process (ip.data(), channels, op.data(), 2, block);
        const double d = std::chrono::duration<double> (std::chrono::steady_clock::now() - s).count();
        used += d; worst = std::max (worst, d);
    }
    const double budget = (double) block / sr;
    return { 100 * used / seconds, 100 * worst / budget, g.size(), (int) g.allCables().size() };
}

int main (int argc, char** argv)
{
    const double seconds = argc > 1 ? std::atof (argv[1]) : 10.0;
    const int many = argc > 2 ? std::atoi (argv[2]) : Engine::suggestedThreads();

    std::printf ("Modular DAW bench: 48 channels x 4 sections, 16 buses x 3, mix x 2\n");
    std::printf ("96 kHz, 128-sample blocks (1.33 ms each), %.0f seconds of audio per run\n\n", seconds);
    std::fflush (stdout);
    const auto one = runBench (1, seconds);
    std::printf ("1 core:   average %5.1f%% of real time, worst block %5.1f%%\n", one.avg, one.worst);
    std::fflush (stdout);
    if (many > 1)
    {
        const auto m = runBench (many, seconds);
        std::printf ("%d cores:  average %5.1f%% of real time, worst block %5.1f%%\n", many, m.avg, m.worst);
    }
    std::printf ("\nUnder 100%% worst block = no dropouts at this setting. This PC has %u logical cores.\n", std::thread::hardware_concurrency());

    // double-clicked: keep the window open so the result can be read (on a build server stdin is empty, so this returns at once)
    if (argc < 2)
    {
        std::printf ("\nPress Enter to close.");
        std::fflush (stdout);
        std::getchar();
    }
    return 0;
}
