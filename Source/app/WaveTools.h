#pragma once
// Sample-level tools for the waveform editor: find pops and clicks, repair them, reverse. They work on a buffer the
// editor has read from a take; the editor writes the result to a new WAV beside the take's own (which is never
// changed) and swaps it in on the reel, so Ctrl Z takes it back.
#include <juce_audio_basics/juce_audio_basics.h>
#include <vector>
#include <cmath>
#include <algorithm>

namespace wavetools
{
    // Clicks: samples where the signal jumps far more sharply than the music around it. The measure is the second
    // difference (how suddenly the slope changes), compared with its own average over the surrounding ~20 ms, so a
    // loud snare is not a click but a one-sample spike in a quiet passage is. sensitivity 1 = normal, 2 = finds
    // softer ones. Returns the sample positions (in the buffer), at most one per 2 ms.
    inline std::vector<int> findClicks (const juce::AudioBuffer<float>& b, double sampleRate, float sensitivity = 1.0f)
    {
        const int n = b.getNumSamples(), chans = b.getNumChannels();
        std::vector<int> found;
        if (n < 8 || chans == 0) return found;
        std::vector<float> d ((size_t) n, 0.0f);
        for (int c = 0; c < chans; ++c)
        {
            const float* x = b.getReadPointer (c);
            for (int i = 2; i < n; ++i) d[(size_t) i] = std::max (d[(size_t) i], std::abs (x[i] - 2.0f * x[i - 1] + x[i - 2]));
        }
        // running average of d over a window, from prefix sums
        std::vector<double> sum ((size_t) n + 1, 0.0);
        for (int i = 0; i < n; ++i) sum[(size_t) i + 1] = sum[(size_t) i] + d[(size_t) i];
        const int half = std::max (64, (int) (sampleRate * 0.01));
        const float ratio = 14.0f / std::max (0.25f, sensitivity);
        const float floor = 0.02f / std::max (0.25f, sensitivity);   // ignore tiny wiggles in near-silence
        const int gap = std::max (16, (int) (sampleRate * 0.002));
        for (int i = 2; i < n; ++i)
        {
            const float v = d[(size_t) i];
            if (v < floor) continue;
            const int a = std::max (0, i - half), z = std::min (n, i + half);
            const double avg = (sum[(size_t) z] - sum[(size_t) a] - v) / std::max (1, z - a - 1);
            if (v > ratio * (float) avg)
            {
                if (! found.empty() && i - found.back() < gap)
                {
                    if (v > d[(size_t) found.back()]) found.back() = i;   // keep the sharpest of a cluster
                    continue;
                }
                found.push_back (i);
            }
        }
        return found;
    }

    // Repair: each click's few samples are redrawn as a smooth curve (cubic Hermite) joining the sound on either side,
    // with the slopes it had there, so nothing audible is left of the jump.
    inline void repairClicks (juce::AudioBuffer<float>& b, const std::vector<int>& clicks, double sampleRate)
    {
        const int n = b.getNumSamples();
        const int w = std::max (3, (int) (sampleRate * 0.00025));   // about 12 samples at 48 kHz either side
        for (int c = 0; c < b.getNumChannels(); ++c)
        {
            float* x = b.getWritePointer (c);
            for (int at : clicks)
            {
                const int a = at - w - 1, z = at + w;   // x[a] and x[z] are kept, everything between is redrawn
                if (a < 1 || z >= n - 1) continue;
                const float p0 = x[a], p1 = x[z];
                const float m0 = (x[a] - x[a - 1]) * (float) (z - a), m1 = (x[z + 1] - x[z]) * (float) (z - a);
                for (int i = a + 1; i < z; ++i)
                {
                    const float t = (float) (i - a) / (float) (z - a), t2 = t * t, t3 = t2 * t;
                    x[i] = (2 * t3 - 3 * t2 + 1) * p0 + (t3 - 2 * t2 + t) * m0 + (-2 * t3 + 3 * t2) * p1 + (t3 - t2) * m1;
                }
            }
        }
    }

    inline void reverse (juce::AudioBuffer<float>& b)
    {
        for (int c = 0; c < b.getNumChannels(); ++c)
        {
            float* x = b.getWritePointer (c);
            std::reverse (x, x + b.getNumSamples());
        }
    }

    // a few milliseconds of fade at both ends, so a processed piece meets its neighbours on the reel without a step
    inline void edgeFades (juce::AudioBuffer<float>& b, int len)
    {
        const int n = b.getNumSamples();
        len = std::min (len, n / 2);
        for (int c = 0; c < b.getNumChannels(); ++c)
            for (int i = 0; i < len; ++i)
            {
                const float g = (float) i / (float) len;
                b.getWritePointer (c)[i] *= g;
                b.getWritePointer (c)[n - 1 - i] *= g;
            }
    }
}
