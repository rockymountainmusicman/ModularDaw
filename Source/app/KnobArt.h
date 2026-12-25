#pragma once

// The console's knobs, drawn as solid objects. Each desk's knob is a small height map (how tall the knob stands at each
// point, and what it is made of there). It is looked at from slightly in front of the desk, so the near side of the
// knob shows below its top, and lit by one lamp up and to the left. The lamp stays put while the knob turns, so the
// highlights slide over the flutes the way they do on a real one.
//
// A picture is rendered once for each design, colour, size and position (to 1 degree) at the screen's real pixel size,
// and shared by every strip. Turning a knob renders one small picture; repainting a console only copies pictures.
// Message thread only.
#include <juce_gui_basics/juce_gui_basics.h>
#include <array>
#include <cmath>
#include <list>
#include <map>
#include <tuple>
#include <vector>

namespace knobart
{
    // the "knob" property of a slider: 0 (modules and racks) and 3 (bus compressor) are drawn in StripView.h, these are the solid ones
    enum Style { eSeries = 10, albion = 11, northgate = 12, marlow = 13, ridgeline = 14, cumberland = 15, evenlode = 16 };
    inline bool isSolid (int style) { return style >= eSeries && style <= evenlode; }

    // where the knob meets the panel inside its square: its centre sits a little low, because the top leans up
    constexpr float kBaseY = 0.09f, kBaseR = 0.90f;   // in halves of the square's side
    constexpr float kLean = 0.27f;                    // how far one unit of height moves up the picture

    struct V3
    {
        float x = 0, y = 0, z = 0;
        V3 operator+ (V3 o) const { return { x + o.x, y + o.y, z + o.z }; }
        V3 operator* (float k) const { return { x * k, y * k, z * k }; }
        float dot (V3 o) const { return x * o.x + y * o.y + z * o.z; }
        V3 unit() const { const float l = 1.0f / std::sqrt (std::max (1.0e-9f, dot (*this))); return *this * l; }
    };
    struct Material { V3 colour; float shine = 0.3f, tight = 24.0f, metal = 0.0f; };

    // colours are lit in (roughly) linear light: squared on the way in, a square root on the way out
    inline V3 linear (juce::Colour c) { const float r = c.getFloatRed(), g = c.getFloatGreen(), b = c.getFloatBlue(); return { r * r, g * g, b * b }; }
    // 1 inside r0, 0 outside r1, smooth between
    inline float inside (float r, float r0, float r1) { const float t = juce::jlimit (0.0f, 1.0f, (r1 - r) / (r1 - r0)); return t * t * (3.0f - 2.0f * t); }
    // a straight, slightly drafted wall: r0 at the top, r1 at the foot
    inline float wall (float r, float r0, float r1) { return juce::jlimit (0.0f, 1.0f, (r1 - r) / (r1 - r0)); }
    inline float flutes (float x, float y, float count) { return 0.5f + 0.5f * std::cos (std::atan2 (x, -y) * count); }

    // One knob: x across, y down the panel, with the pointer at (0, -1), before turning.
    struct Shape
    {
        int style;
        V3 cap;
        bool light = false;                             // a pale cap: its line is black, so it can be read

        static constexpr float kTop = 1.0f;

        float height (float x, float y) const
        {
            const float r = std::sqrt (x * x + y * y);
            if (r >= kBaseR) return 0.0f;
            switch (style)
            {
                case albion:      // a domed bakelite knob with broad scallops, and a brass disc let into its top
                {
                    float h = 0.10f * wall (r, 0.85f, 0.90f);
                    if (r < 0.88f)
                    {
                        const float f = r > 0.5f ? 0.085f * flutes (x, y, 8.0f) : 0.0f;
                        const float body = 0.74f - 0.16f * r * r;
                        h = std::max (h, body * wall (r, 0.76f - f, 0.86f - f));
                    }
                    if (r < 0.46f) h = r > 0.41f ? h - 0.05f : h + 0.02f;
                    return h;
                }
                case northgate:   // a pointer knob: a tapering bar with a nose, standing on a round foot
                {
                    float h = 0.20f * wall (r, 0.60f, 0.68f);
                    const float t = (y + 0.88f) / 1.50f;                        // 0 at the nose, 1 at the tail
                    if (t > 0.0f && t < 1.0f)
                    {
                        const float half = 0.10f + 0.25f * std::sin (juce::jmin (1.0f, t * 1.25f) * 1.5708f);
                        const float tail = t > 0.78f ? std::sqrt (std::max (0.0f, 1.0f - juce::square ((t - 0.78f) / 0.22f))) : 1.0f;
                        const float side = wall (std::abs (x), half * tail * 0.52f, half * tail);
                        const float nose = juce::jlimit (0.0f, 1.0f, t / 0.07f);
                        h = std::max (h, (0.52f + 0.36f * juce::jmin (1.0f, t * 1.7f)) * side * nose);
                    }
                    return h;
                }
                case marlow:      // a wide dial with a round cap, and a tall finger bar across it
                {
                    float h = 0.13f * wall (r, 0.84f, 0.90f) + 0.05f * inside (r, 0.55f, 0.85f);
                    if (r < 0.66f) h = std::max (h, 0.50f * wall (r, 0.57f, 0.64f));
                    if (r < 0.62f)
                    {
                        const float bar = wall (std::abs (x), 0.13f, 0.21f) * wall (std::abs (y), 0.52f, 0.59f);
                        h = std::max (h, 0.50f + 0.46f * bar);
                    }
                    return h;
                }
                case ridgeline:   // a tall, slim, finely ribbed knob in the band's colour, on a machined collar
                {
                    float h = 0.12f * wall (r, 0.86f, 0.90f);
                    if (r < 0.78f)
                    {
                        const float f = r > 0.5f ? 0.035f * flutes (x, y, 20.0f) : 0.0f;
                        h = std::max (h, (0.98f - 0.05f * inside (r, 0.10f, 0.50f)) * wall (r, 0.62f - f, 0.74f - f));
                    }
                    return h;
                }
                case cumberland:  // stepped back like a 1930s skyscraper: a wide foot, two ribbed tiers, and a disc on top
                {
                    float h = 0.10f * wall (r, 0.86f, 0.90f);
                    if (r < 0.82f)
                    {
                        const float f = r > 0.60f ? 0.030f * flutes (x, y, 28.0f) : 0.0f;
                        h = std::max (h, 0.42f * wall (r, 0.73f - f, 0.80f - f));
                    }
                    if (r < 0.62f) h = std::max (h, 0.72f * wall (r, 0.53f, 0.59f));
                    if (r < 0.44f) h = r > 0.395f ? 0.68f : 0.92f - 0.30f * r * r;
                    return h;
                }
                case evenlode:    // streamlined: a polished nickel dish, a slim black waist with broad flutes, a banded edge and a low dome
                {
                    float h = 0.07f * wall (r, 0.87f, 0.90f) + 0.15f * inside (r, 0.62f, 0.88f);
                    if (r < 0.76f)
                    {
                        const float f = r > 0.52f ? 0.045f * flutes (x, y, 16.0f) : 0.0f;
                        h = std::max (h, 0.80f * wall (r, 0.66f - f, 0.74f - f));
                    }
                    if (r < 0.58f) h = r > 0.50f ? 0.88f - 0.03f * std::cos ((r - 0.50f) * 157.0f) : 0.98f - 0.42f * r * r;
                    return h;
                }
                case eSeries:     // a flared skirt, a fluted grip and a domed cap in the section's colour
                default:
                {
                    float h = 0.09f * wall (r, 0.86f, 0.90f) + 0.11f * inside (r, 0.60f, 0.92f);
                    if (r < 0.80f)
                    {
                        const float f = r > 0.55f ? 0.060f * flutes (x, y, 12.0f) : 0.0f;
                        h = std::max (h, 0.94f * wall (r, 0.685f - f, 0.78f - f));
                    }
                    if (r < 0.57f) h = r > 0.525f ? 0.86f : 1.0f - 0.36f * r * r;
                    return h;
                }
            }
        }

        Material material (float x, float y, float h) const
        {
            const float r = std::sqrt (x * x + y * y);
            const V3 white { 0.92f, 0.91f, 0.87f }, black { 0.012f, 0.012f, 0.014f };
            const V3 ink = light ? black : white;      // on the cap's own colour
            auto line = [&] (float w, float from, float to) { return std::abs (x) < w && y < -from && y > -to; };
            switch (style)
            {
                case albion:
                    if (line (0.055f, 0.08f, 0.38f)) return { black, 0.2f, 20.0f };          // engraved in the brass
                    if (h > 0.3f && line (0.080f, 0.46f, 0.90f)) return { ink, 0.25f, 20.0f };
                    if (r < 0.41f) return { { 0.70f, 0.47f, 0.17f }, 0.9f, 16.0f, 1.0f };
                    if (h < 0.11f) return { { 0.03f, 0.022f, 0.015f }, 0.35f, 24.0f };
                    return { cap, 0.65f, 48.0f };
                case northgate:
                    if (h > 0.22f && line (0.055f, 0.10f, 0.90f)) return { cap, 0.2f, 20.0f };
                    return { { 0.016f, 0.015f, 0.016f }, 0.75f, 36.0f };
                case marlow:
                    if (h > 0.6f && line (0.068f, 0.10f, 0.90f)) return { ink, 0.2f, 20.0f };
                    if (h < 0.24f && line (0.068f, 0.10f, 0.90f)) return { black, 0.2f, 20.0f };
                    if (h < 0.24f) return { { 0.33f, 0.35f, 0.37f }, 0.7f, 14.0f, 0.8f };
                    return { cap, 0.55f, 40.0f };
                case ridgeline:
                    if (h > 0.3f && line (0.075f, 0.12f, 0.78f)) return { ink, 0.2f, 20.0f };
                    if (h < 0.13f) return { { 0.42f, 0.44f, 0.46f }, 0.9f, 16.0f, 1.0f };
                    return { cap, 0.35f, 18.0f };
                case cumberland:
                {
                    const V3 ivory { 0.86f, 0.77f, 0.56f }, brass { 0.66f, 0.46f, 0.18f };
                    if (line (0.062f, 0.80f, 0.90f)) return { ivory, 0.25f, 20.0f };
                    if (r > 0.395f && r < 0.45f) return { brass, 0.9f, 16.0f, 1.0f };      // a brass ring round the disc
                    if (r < 0.40f) return line (0.055f, 0.06f, 0.36f) ? Material { ink, 0.25f, 20.0f } : Material { cap, 0.7f, 46.0f };
                    return { { 0.026f, 0.018f, 0.014f }, 0.65f, 34.0f };                    // brown-black bakelite
                }
                case evenlode:
                {
                    const V3 nickel { 0.60f, 0.62f, 0.60f };
                    if (line (0.055f, 0.70f, 0.90f)) return { ink, 0.2f, 20.0f };
                    if (r < 0.50f) return line (0.060f, 0.05f, 0.47f) ? Material { light ? ink : white, 0.2f, 20.0f } : Material { cap, 0.8f, 52.0f };
                    if (r < 0.58f) return { nickel, 1.0f, 22.0f, 1.0f };
                    if (h > 0.24f) return { { 0.016f, 0.017f, 0.018f }, 0.7f, 36.0f };
                    return { nickel, 0.9f, 14.0f, 1.0f };
                }
                case eSeries:
                default:
                    if (h > 0.45f && line (0.078f, 0.12f, 0.90f)) return { r < 0.54f ? ink : white, 0.2f, 20.0f };
                    if (r < 0.525f) return { cap, 0.6f, 42.0f };
                    if (h < 0.22f) return { { 0.020f, 0.021f, 0.024f }, 0.45f, 18.0f };
                    return { { 0.034f, 0.036f, 0.041f }, 0.5f, 20.0f };
            }
        }
    };

    // A design's heights, worked out once on a fine grid and read back from it: many times quicker than the formulas
    class Relief
    {
    public:
        explicit Relief (int style)
        {
            const Shape s { style, {} };
            for (int j = 0; j < kN; ++j)
                for (int i = 0; i < kN; ++i)
                    grid[(size_t) (j * kN + i)] = s.height ((float) i / kPer - 1.0f, (float) j / kPer - 1.0f);
        }
        float at (float x, float y) const
        {
            const float u = (x + 1.0f) * kPer, v = (y + 1.0f) * kPer;
            if (! (u >= 0.0f && v >= 0.0f && u < (float) (kN - 1) && v < (float) (kN - 1))) return 0.0f;
            const int i = (int) u, j = (int) v;
            const float fu = u - (float) i, fv = v - (float) j;
            const float* p = grid.data() + j * kN + i;
            const float a = p[0] + fu * (p[1] - p[0]), b = p[kN] + fu * (p[kN + 1] - p[kN]);
            return a + fv * (b - a);
        }
        static const Relief& of (int style)
        {
            static std::map<int, Relief> all;
            auto it = all.find (style);
            if (it == all.end()) it = all.emplace (style, Relief (style)).first;
            return it->second;
        }
    private:
        static constexpr int kN = 257;
        static constexpr float kPer = (float) (kN - 1) * 0.5f;
        std::vector<float> grid = std::vector<float> ((size_t) (kN * kN));
    };

    // One picture, px pixels square, turned to `angle` (radians clockwise from straight up)
    inline juce::Image render (int style, juce::Colour capColour, int px, float angle)
    {
        const Shape s { style, linear (capColour), capColour.getPerceivedBrightness() > 0.6f };
        juce::Image im (juce::Image::ARGB, px, px, true, juce::SoftwareImageType());
        juce::Image::BitmapData out (im, juce::Image::BitmapData::writeOnly);
        const auto& relief = Relief::of (style);
        const float ca = std::cos (angle), sa = std::sin (angle);
        auto heightAt = [&relief, ca, sa] (float x, float y) { return relief.at (x * ca + y * sa, y * ca - x * sa); };
        const V3 lamp = V3 { -0.42f, -0.62f, 0.66f }.unit(), eye = V3 { 0.0f, kLean, 1.0f }.unit();
        const V3 half = (lamp + eye).unit();
        const int ss = px < 30 ? 3 : 2;                 // samples across a pixel
        const float step = 2.0f / (float) (px * ss);
        constexpr int kSteps = 8;                        // enough: a step moves less across the panel than any wall is thick

        for (int py = 0; py < px; ++py)
            for (int pxl = 0; pxl < px; ++pxl)
            {
                V3 sum; float cover = 0;
                for (int k = 0; k < ss * ss; ++k)
                {
                    const float x = ((float) (pxl * ss + k % ss) + 0.5f) * step - 1.0f;
                    const float y0 = ((float) (py * ss + k / ss) + 0.5f) * step - 1.0f - kBaseY;
                    if (std::abs (x) > kBaseR || y0 > kBaseR) continue;
                    // down the line of sight until it meets the knob
                    float hi = Shape::kTop, lo = -1.0f;
                    for (int i = 1; i <= kSteps; ++i)
                    {
                        const float z = Shape::kTop * (1.0f - (float) i / (float) kSteps);
                        if (heightAt (x, y0 + kLean * z) > z) { lo = z; break; }
                        hi = z;
                    }
                    if (lo < 0.0f) continue;            // the panel
                    for (int i = 0; i < 4; ++i)
                    {
                        const float mid = 0.5f * (lo + hi);
                        (heightAt (x, y0 + kLean * mid) > mid ? lo : hi) = mid;
                    }
                    const float z = lo, y = y0 + kLean * z;
                    constexpr float e = 0.022f;
                    const V3 n = V3 { heightAt (x - e, y) - heightAt (x + e, y), heightAt (x, y - e) - heightAt (x, y + e), 2.0f * e }.unit();
                    // the knob's own shadow, and the darkness in its corners
                    float light = 1.0f, open = 1.0f;
                    const float facing = std::max (0.0f, n.dot (lamp));
                    for (int i = 1; i <= 4 && facing > 0.0f; ++i)
                    {
                        const float t = 0.11f * (float) i;
                        const float over = heightAt (x + lamp.x * t, y + lamp.y * t) - (z + lamp.z * t);
                        light = std::min (light, 1.0f - juce::jlimit (0.0f, 1.0f, over * 9.0f) * 0.8f);
                    }
                    for (const auto& d : { V3 { 0.12f, 0, 0 }, V3 { -0.12f, 0, 0 }, V3 { 0, 0.12f, 0 }, V3 { 0, -0.12f, 0 } })
                        open -= 0.13f * juce::jlimit (0.0f, 1.0f, (heightAt (x + d.x, y + d.y) - z) * 3.0f);

                    const auto m = s.material (x * ca + y * sa, y * ca - x * sa, z);
                    const float diffuse = facing * light;
                    const float mirror = n.dot (half);
                    const float spec = mirror > 0.6f ? std::pow (mirror, m.tight) * m.shine * light : 0.0f;
                    // a soft room: brighter overhead and toward the lamp, with a faint cool edge from the far side
                    const float room = 0.26f + 0.16f * n.z - 0.12f * n.y;
                    const float edge = juce::square (1.0f - std::max (0.0f, n.dot (eye))) * 0.10f * open;
                    V3 c = m.colour * ((room * open + 1.05f * diffuse) * (1.0f - 0.35f * m.metal));
                    const V3 glint = m.metal > 0.5f ? m.colour * 1.6f : V3 { 1.0f, 0.98f, 0.94f };
                    c = c + glint * spec + V3 { 0.8f, 0.9f, 1.0f } * edge;
                    if (m.metal > 0.5f)                 // turned metal: two bright fans that stay still as it turns
                        c = c + m.colour * (0.55f * light * juce::square (std::cos (std::atan2 (y, x) - 0.95f)) * n.z);
                    sum = sum + c;
                    cover += 1.0f;
                }
                if (cover <= 0.0f) continue;
                const float a = cover / (float) (ss * ss);
                auto channel = [&] (float v) { return (juce::uint8) juce::roundToInt (255.0f * std::sqrt (juce::jlimit (0.0f, 1.0f, 1.1f * v / (cover + 0.3f * v)))); };   // bright parts ease off instead of burning out
                out.setPixelColour (pxl, py, juce::Colour (channel (sum.x), channel (sum.y), channel (sum.z), a));
            }
        return im;
    }

    // the pictures in use, the least recently drawn dropped first
    class Shelf
    {
    public:
        static constexpr size_t kMaxBytes = 64u * 1024u * 1024u;
        size_t rendered = 0;                            // how many were made since the start (for the tests)

        const juce::Image& get (int style, juce::Colour cap, int px, float angle)
        {
            const int deg = juce::roundToInt (juce::radiansToDegrees (angle));
            const Key key { style, cap.getARGB(), px, deg };
            if (auto it = index.find (key); it != index.end())
            {
                order.splice (order.begin(), order, it->second);
                return it->second->second;
            }
            order.emplace_front (key, render (style, cap, px, juce::degreesToRadians ((float) deg)));
            index[key] = order.begin();
            bytes += size (px); ++rendered;
            while (bytes > kMaxBytes && order.size() > 1)
            {
                bytes -= size (std::get<2> (order.back().first));
                index.erase (order.back().first);
                order.pop_back();
            }
            return order.front().second;
        }
        size_t bytesHeld() const { return bytes; }

    private:
        using Key = std::tuple<int, juce::uint32, int, int>;
        std::list<std::pair<Key, juce::Image>> order;
        std::map<Key, std::list<std::pair<Key, juce::Image>>::iterator> index;
        size_t bytes = 0;
        static size_t size (int px) { return (size_t) px * (size_t) px * 4u; }
    };
    inline Shelf& shelf() { static Shelf s; return s; }

    // draw a knob in a square of the panel, one picture pixel to one screen pixel (up to 220 across, plenty under the Loupe)
    inline void draw (juce::Graphics& g, juce::Rectangle<float> square, int style, juce::Colour cap, float angle)
    {
        const float scale = std::max (0.5f, g.getInternalContext().getPhysicalPixelScaleFactor());
        const int px = juce::jlimit (8, 220, juce::roundToInt (square.getWidth() * scale));
        juce::Graphics::ScopedSaveState keep (g);
        g.setOpacity (1.0f);
        g.setImageResamplingQuality (juce::Graphics::highResamplingQuality);
        g.drawImage (shelf().get (style, cap, px, angle), square);
    }

    // the shadow a knob throws on the panel, down and to the right. It reaches past the knob, so the panel draws it.
    inline void dropShadow (juce::Graphics& g, juce::Rectangle<float> square)
    {
        const float half = square.getWidth() * 0.5f, r = half * kBaseR;
        const auto c = square.getCentre().translated (0, half * kBaseY);
        auto blob = [&] (float dx, float dy, float size, float dark)
        {
            const auto at = c.translated (dx * half, dy * half);
            juce::ColourGradient fade (juce::Colours::black.withAlpha (dark), at.x, at.y, juce::Colours::transparentBlack, at.x + size, at.y, true);
            fade.addColour (0.62, juce::Colours::black.withAlpha (dark * 0.85f));
            g.setGradientFill (fade);
            g.fillEllipse (at.x - size, at.y - size, size * 2, size * 2);
        };
        blob (0.26f, 0.36f, r * 1.22f, 0.42f);   // the long soft one
        blob (0.05f, 0.09f, r * 1.12f, 0.55f);   // and the tight dark one where it meets the panel
    }

    // the printed scale round a knob: eleven marks, longer at the two ends and the middle (only those three if not full)
    inline void scaleMarks (juce::Graphics& g, juce::Rectangle<float> square, juce::Colour ink, float a0, float a1, bool full)
    {
        const float half = square.getWidth() * 0.5f, r = half * kBaseR + 1.0f;
        const auto c = square.getCentre().translated (0, half * kBaseY);
        for (int k = 0; k <= 10; k += full ? 1 : 5)
        {
            const bool main = k % 5 == 0;
            const float a = a0 + (float) k * 0.1f * (a1 - a0);
            const juce::Point<float> d { std::sin (a), -std::cos (a) };
            g.setColour (ink.withMultipliedAlpha (main ? 0.95f : 0.55f));
            g.drawLine ({ c + d * r, c + d * (r + (main ? 2.6f : 1.6f)) }, main ? 1.1f : 0.8f);
        }
    }
}
