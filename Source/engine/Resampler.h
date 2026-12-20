#pragma once

// Streaming windowed-sinc resampler (JUCE-free), used to run NAM captures at the rate they were trained at.
//
//   StreamResampler   one direction, any ratio. Output sample k is the input signal at time k * (inRate / outRate)
//                     exactly, so the signal itself is not delayed; output is only produced once the kernel's right
//                     half (16 input samples) has arrived.
//   RateBridge        session rate > model rate > process > session rate, with a fixed latency the graph compensates.
#include <vector>
#include <cmath>
#include <algorithm>
#include <functional>

namespace mdaw
{
    class StreamResampler
    {
    public:
        static constexpr int kHalf = 16, kTaps = 2 * kHalf, kPhases = 512;

        void init (double inRate, double outRate, int maxIn)
        {
            step = inRate / outRate;
            const double fc = std::min (1.0, outRate / inRate) * 0.92;   // cutoff, as a fraction of the input Nyquist
            table.assign ((size_t) (kPhases + 1) * kTaps, 0.0f);
            for (int p = 0; p <= kPhases; ++p)
            {
                const double frac = (double) p / kPhases;
                double sum = 0;
                for (int k = 0; k < kTaps; ++k)
                {
                    const int j = k - kHalf + 1;                         // taps j = -15 .. 16 around floor(t)
                    const double x = frac - j;                           // distance from the tap to t
                    const double s = std::abs (x) < 1e-9 ? 1.0 : std::sin (3.14159265358979 * fc * x) / (3.14159265358979 * fc * x);
                    const double w = std::abs (x) >= kHalf ? 0.0 : 0.42 + 0.5 * std::cos (3.14159265358979 * x / kHalf)
                                                                     + 0.08 * std::cos (2 * 3.14159265358979 * x / kHalf);   // Blackman
                    const double v = s * w;
                    table[(size_t) p * kTaps + (size_t) k] = (float) v;
                    sum += v;
                }
                for (int k = 0; k < kTaps; ++k) table[(size_t) p * kTaps + (size_t) k] = (float) (table[(size_t) p * kTaps + (size_t) k] / sum);
            }
            hist.assign ((size_t) (maxIn + kTaps + 8), 0.0f);
            reset();
        }

        void reset()
        {
            std::fill (hist.begin(), hist.end(), 0.0f);
            len = kHalf;          // kHalf zeros of history before the first input sample
            t = kHalf;            // output 0 = input sample 0
        }

        // most outputs a call can make from n inputs
        int maxOut (int n) const { return (int) std::ceil (n / step) + 2; }

        int process (const float* in, int n, float* out, int outCapacity)
        {
            std::copy (in, in + n, hist.begin() + len);
            len += n;
            int count = 0;
            while (count < outCapacity)
            {
                const int i = (int) t;
                if (i + kHalf >= len) break;
                const double ph = (t - i) * kPhases;
                const int p = (int) ph;
                const float a = (float) (ph - p);
                const float* k0 = &table[(size_t) p * kTaps];
                const float* k1 = k0 + kTaps;
                const float* h = &hist[(size_t) (i - kHalf + 1)];
                float acc = 0;
                for (int k = 0; k < kTaps; ++k) acc += h[k] * (k0[k] + a * (k1[k] - k0[k]));
                out[count++] = acc;
                t += step;
            }
            // keep only the history the next output needs
            const int drop = (int) t - kHalf;
            if (drop > 0)
            {
                std::copy (hist.begin() + drop, hist.begin() + len, hist.begin());
                len -= drop;
                t -= drop;
            }
            return count;
        }

    private:
        double step = 1.0, t = kHalf;
        int len = kHalf;
        std::vector<float> table, hist;
    };

    // Runs a mono process at another sample rate: up, process, down, through a FIFO pre-filled with `latency()` zeros.
    class RateBridge
    {
    public:
        using Process = std::function<void (float* in, float* out, int n)>;   // runs at the inner rate

        void init (double outerRate, double innerRate, int maxBlock)
        {
            up.init (outerRate, innerRate, maxBlock);
            innerMax = up.maxOut (maxBlock);
            down.init (innerRate, outerRate, innerMax);
            a.assign ((size_t) innerMax, 0.0f);
            b.assign ((size_t) innerMax, 0.0f);
            tmp.assign ((size_t) down.maxOut (innerMax), 0.0f);
            // the most the two kernels hold back, in outer samples, plus a little for block rounding
            lat = StreamResampler::kHalf + (int) std::ceil (StreamResampler::kHalf * outerRate / innerRate) + 4;
            fifo.assign ((size_t) (lat + 4 * maxBlock + 64), 0.0f);
            reset();
        }

        void reset()
        {
            up.reset(); down.reset();
            std::fill (fifo.begin(), fifo.end(), 0.0f);
            readPos = 0; count = lat;   // pre-filled with silence
        }

        int innerMaxBlock() const { return innerMax; }
        int latency() const { return lat; }

        void process (float* io, int n, const Process& fn)
        {
            const int m = up.process (io, n, a.data(), innerMax);
            if (m > 0) fn (a.data(), b.data(), m);
            const int k = down.process (b.data(), m, tmp.data(), (int) tmp.size());
            const size_t cap = fifo.size();
            for (int i = 0; i < k && count < (int) cap; ++i) { fifo[(readPos + (size_t) count) % cap] = tmp[(size_t) i]; ++count; }
            for (int i = 0; i < n; ++i)
            {
                if (count > 0) { io[i] = fifo[readPos]; readPos = (readPos + 1) % cap; --count; }
                else io[i] = 0.0f;    // cannot happen with the latency above; silence rather than garbage
            }
        }

    private:
        StreamResampler up, down;
        std::vector<float> a, b, tmp, fifo;
        size_t readPos = 0;
        int count = 0, lat = 0, innerMax = 0;
    };
}
