#pragma once

// The moves that console automation keeps (Automation.h records and plays them): for each track, a lane per control,
// each lane a list of points (seconds from the top of the song, value). Floats glide from point to point; keys and
// stepped controls jump. Saved with the session, inside the track it belongs to, so it follows the track.
#include <juce_core/juce_core.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace autom
{
    struct Point { double t; float v; };

    struct Lane
    {
        std::vector<Point> pts;
        bool stepped = false;

        float at (double t) const
        {
            if (pts.empty()) return 0.0f;
            auto it = std::upper_bound (pts.begin(), pts.end(), t, [] (double x, const Point& p) { return x < p.t; });
            if (it == pts.begin()) return pts.front().v;
            if (it == pts.end()) return pts.back().v;
            const auto& b = *it; const auto& a = *(it - 1);
            if (stepped || b.t - a.t < 1.0e-9) return a.v;
            return a.v + (b.v - a.v) * (float) ((t - a.t) / (b.t - a.t));
        }

        // a point exactly at t (one already there is replaced)
        void mark (double t, float v)
        {
            auto it = std::lower_bound (pts.begin(), pts.end(), t - 1.0e-6, [] (const Point& p, double x) { return p.t < x; });
            if (it != pts.end() && std::abs (it->t - t) < 1.0e-6) { it->v = v; return; }
            pts.insert (it, { t, v });
        }

        // the control held at v from t0 to t1: the old moves after t0 up to t1 give way. A value that has not changed
        // since the last two points only stretches the last one, so a still fader costs no points.
        void write (double t0, double t1, float v)
        {
            if (t1 < t0) std::swap (t0, t1);
            auto from = std::upper_bound (pts.begin(), pts.end(), t0 + 1.0e-6, [] (double x, const Point& p) { return x < p.t; });
            auto to = std::upper_bound (pts.begin(), pts.end(), t1, [] (double x, const Point& p) { return x < p.t; });
            if (from < to) pts.erase (from, to);
            auto at = std::upper_bound (pts.begin(), pts.end(), t1, [] (double x, const Point& p) { return x < p.t; });
            const auto i = (size_t) (at - pts.begin());
            if (i >= 2 && pts[i - 1].v == v && pts[i - 2].v == v) { pts[i - 1].t = t1; return; }
            pts.insert (at, { t1, v });
        }
    };

    struct TrackAuto
    {
        std::map<std::string, Lane> lanes;
        bool empty() const
        {
            for (auto& [k, l] : lanes) if (! l.pts.empty()) return false;
            return true;
        }
        void clear() { lanes.clear(); }

        void save (juce::XmlElement& parent) const
        {
            if (empty()) return;
            auto* ax = parent.createNewChildElement ("Auto");
            for (auto& [key, lane] : lanes)
            {
                if (lane.pts.empty()) continue;
                auto* lx = ax->createNewChildElement ("Lane");
                lx->setAttribute ("key", juce::String (key));
                if (lane.stepped) lx->setAttribute ("stepped", true);
                juce::String s;
                s.preallocateBytes (lane.pts.size() * 14);
                for (auto& p : lane.pts)
                {
                    if (s.isNotEmpty()) s << " ";
                    s << juce::String (p.t, 3) << ":" << juce::String (p.v, 4);
                }
                lx->setAttribute ("pts", s);
            }
        }

        void load (const juce::XmlElement& parent)
        {
            lanes.clear();
            auto* ax = parent.getChildByName ("Auto");
            if (ax == nullptr) return;
            for (auto* lx : ax->getChildWithTagNameIterator ("Lane"))
            {
                auto& lane = lanes[lx->getStringAttribute ("key").toStdString()];
                lane.stepped = lx->getBoolAttribute ("stepped");
                juce::StringArray tok;
                tok.addTokens (lx->getStringAttribute ("pts"), " ", "");
                for (auto& t : tok)
                {
                    const int c = t.indexOfChar (':');
                    if (c <= 0) continue;
                    lane.pts.push_back ({ t.substring (0, c).getDoubleValue(), t.substring (c + 1).getFloatValue() });
                }
                std::stable_sort (lane.pts.begin(), lane.pts.end(), [] (const Point& a, const Point& b) { return a.t < b.t; });
            }
        }
    };
}
