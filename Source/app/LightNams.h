#pragma once
// The NAM captures that are playing a light or coded version (LightNam.h), so that a bounce can say so first and offer the
// full ones: NAM units in every insert rack, and the NAM Inputs inside each Workshop. A bypassed one isn't heard, so it
// isn't counted. Message thread.
#include "Console.h"
#include "WorkshopUnit.h"

namespace lightnams
{
    struct Found
    {
        juce::String where;                // the track, bus or rack
        InsertRack* rack = nullptr;
        bool frozen = false;               // its track plays a frozen file, which keeps the version it was made with
        std::function<void()> useFull;
    };

    inline void inRack (std::vector<Found>& found, const juce::String& where, const std::shared_ptr<InsertRack>& rack, bool frozen)
    {
        if (rack == nullptr) return;
        for (auto& u : rack->units())
        {
            if (u == nullptr || u->bypassed.load()) continue;
            if (auto n = std::dynamic_pointer_cast<NamUnit> (u))
            {
                if ((int) n->version.load() != lightnam::full) found.push_back ({ where, rack.get(), frozen, [n] { n->version = (float) lightnam::full; } });
            }
           #if ! MDAW_NO_WORKSHOP
            else if (auto w = std::dynamic_pointer_cast<WorkshopUnit> (u); w != nullptr && w->used())
            {
                auto& p = w->workshop();
                for (int c = 0; c < WorkshopProcessor::kNumChains; ++c)
                    for (int s = 0; s < p.getNumSlots (c); ++s)
                    {
                        auto* slot = p.getSlot (c, s);
                        if (slot == nullptr || slot->isVst3 || slot->bypass.load() || slot->proc == nullptr || slot->proc->getName() != "NAM Input") continue;
                        for (auto* q : slot->proc->getParameters())
                            if (auto* v = dynamic_cast<juce::AudioParameterChoice*> (q); v != nullptr && v->paramID == "version" && v->getIndex() != lightnam::full)
                                found.push_back ({ where, rack.get(), frozen, [w, v, c, s, proc = slot->proc.get()]
                                {
                                    if (w->workshop().getSlotProcessor (c, s) == proc) v->setValueNotifyingHost (v->convertTo0to1 ((float) lightnam::full));   // still there
                                } });
                    }
            }
           #endif
        }
    }

    inline std::vector<Found> find (Console& c)
    {
        std::vector<Found> v;
        auto frozen = [] (const std::shared_ptr<FreezePlayer>& f) { return f != nullptr && f->frozen(); };
        for (auto& sec : c.sections)
            for (size_t k = 0; k < sec.channels.size(); ++k)
            {
                auto& ch = sec.channels[k];
                inRack (v, ch.label.empty() ? juce::String (sec.name) + " " + juce::String ((int) k + 1) : juce::String (ch.label), ch.rack, frozen (ch.freeze));
            }
        for (size_t k = 0; k < c.instruments.size(); ++k)
        {
            auto& t = c.instruments[k];
            inRack (v, t.name.empty() ? "Instrument " + juce::String ((int) k + 1) : juce::String (t.name), t.rack, frozen (t.freeze));
        }
        for (size_t k = 0; k < c.buses.size(); ++k)
        {
            auto& b = c.buses[k];
            inRack (v, b.name.empty() ? "Aux " + juce::String ((int) k + 1) : juce::String (b.name), b.rack, frozen (b.freeze));
        }
        for (auto& u : c.outboard) inRack (v, "the outboard rack", u.rack, false);
        for (auto& u : c.lunchbox) inRack (v, "the lunchbox", u.rack, false);
        inRack (v, "the master", c.masterRack, false);
        return v;
    }

    inline void useFull (const std::vector<Found>& found) { for (auto& f : found) f.useFull(); }

    // what the warning says; empty when every NAM is on Full
    inline juce::String warning (const std::vector<Found>& found)
    {
        if (found.empty()) return {};
        juce::StringArray places, frozen;
        for (auto& f : found) { places.addIfNotAlreadyThere (f.where); if (f.frozen) frozen.addIfNotAlreadyThere (f.where); }
        auto list = [] (juce::StringArray s)
        {
            constexpr int kMost = 4;
            const int more = s.size() - kMost;
            if (more > 0) { s.removeRange (kMost, more); return s.joinIntoString (", ") + " and " + juce::String (more) + " more"; }
            return s.joinIntoString (", ");
        };
        juce::String t = found.size() == 1 ? juce::String ("You are using the light version of a NAM") : "You are using the light version of " + juce::String ((int) found.size()) + " NAMs";
        t << ", on " << list (places) << ".";
        if (! frozen.isEmpty()) t << " Frozen, so freeze again to hear the full one: " << list (frozen) << ".";
        return t;
    }
}
