#pragma once
#include "InsertHost.h"
#include "Utilities.h"

// Plugins a session uses that are not on this computer (Umberto, December 26): when it opens, a window lists them and
// the tracks they are on, with three ways on.
//   Get it: our own plugins point to where our installers are; another maker's opens a web search for it, since
//           those are bought or signed in for on the maker's own site.
//   Swap in ours: our closest plugin (TheDynamo for compressors, limiters and gates, RaQ for EQs and filters,
//           UltimateFX for reverbs, delays and modulation), set from the missing one's knobs as they read when the
//           session was saved: a starting point to adjust by ear. The original is kept with it, so once the plugin is
//           installed, opening the session offers to put it back.
//   Open without them: a missing effect passes the sound through, and a track whose instrument is missing is muted.
// Whichever way, the missing plugin's own settings stay in the session.
namespace missing
{
    inline bool ours (const juce::String& maker)
    {
        return maker.containsIgnoreCase ("uFx") || maker.containsIgnoreCase ("Umberfield");
    }

    // which of ours stands in for a plugin, by its name and category ("" if none is a real match)
    inline juce::String standInKind (const juce::String& name, const juce::String& category)
    {
        const auto s = (name + " " + category).toLowerCase();
        auto any = [&s] (std::initializer_list<const char*> w) { for (auto* k : w) if (s.contains (k)) return true; return false; };
        if (any ({ "comp", "limit", "dynamic", "gate", "leveler", "leveller", "expander", "1176", "la-2", "la2a", "vari-mu", "varimu", "fairchild" })) return "Dynamo";
        if (any ({ "eq", "equal", "filter", "pultec", "tone shap" })) return "RaQ";
        if (any ({ "reverb", "verb", "delay", "echo", "chorus", "flang", "phaser", "pitch", "modulation", "plate", "spring", "room", "hall" })) return "UltimateFX";
        return {};
    }

    // the first number in a control's shown value ("-18.0 dB" -18, "4:1" 4, "35 %" 35)
    inline bool numberIn (const juce::String& t, double& v)
    {
        for (int i = 0; i < t.length(); ++i)
        {
            const auto c = t[i];
            if (juce::CharacterFunctions::isDigit (c) || ((c == '-' || c == '.') && i + 1 < t.length() && juce::CharacterFunctions::isDigit (t[i + 1])))
            {
                v = t.substring (i).getDoubleValue();
                return true;
            }
        }
        return false;
    }

    // sets the stand-in's controls from the missing plugin's, where both have one of the common ones; returns how many
    inline int carryOver (InsertUnit& to, const juce::XmlElement& saved)
    {
        auto* kx = saved.getChildByName ("Knobs");
        if (kx == nullptr) return 0;
        static const std::vector<std::vector<const char*>> groups {
            { "threshold", "thresh", "peak reduction" }, { "ratio" }, { "attack" }, { "release", "recovery" },
            { "makeup", "make-up" }, { "output", "out gain" }, { "input", "in gain", "drive" },
            { "mix", "dry/wet", "wet/dry", "blend" }, { "pre-delay", "predelay" }, { "decay", "reverb time", "rt60" },
            { "feedback" }, { "low cut", "high pass", "hpf" }, { "high cut", "low pass", "lpf" } };
        int set = 0;
        for (auto& p : to.params())
        {
            const auto ourName = (p.label + " " + p.key).toLowerCase();
            for (auto& g : groups)
            {
                bool mine = false;
                for (auto* w : g) mine = mine || ourName.contains (w);
                if (! mine) continue;
                for (auto* k : kx->getChildWithTagNameIterator ("K"))
                {
                    const auto theirName = k->getStringAttribute ("n").toLowerCase();
                    bool theirs = false;
                    for (auto* w : g) theirs = theirs || theirName.contains (w);
                    if (! theirs) continue;
                    const auto text = k->getStringAttribute ("t");
                    double v = 0;
                    if (! numberIn (text, v)) break;
                    if (text.contains ("%") && p.hi <= 1.0f + 1.0e-6f) v /= 100.0;
                    if (text.containsIgnoreCase ("ms") && p.hi <= 10.0f && ! p.label.containsIgnoreCase ("ms")) v /= 1000.0;
                    *p.value = (float) juce::jlimit ((double) p.lo, (double) p.hi, v);
                    ++set;
                    break;
                }
                break;
            }
        }
        return set;
    }

    // the stand-in for a missing unit, set like it (null if we have no real match)
    inline std::shared_ptr<InsertUnit> standIn (const MissingUnit& m, int& carried)
    {
        carried = 0;
        const auto kind = standInKind (m.plugName, m.category);
        if (kind.isEmpty()) return nullptr;
        auto u = makeUtility (kind);
        if (u == nullptr) return nullptr;
        carried = carryOver (*u, *m.saved);
        u->bypassed = m.bypassed.load();
        u->standInFor = std::make_shared<juce::XmlElement> (*m.saved);
        return u;
    }

    struct Entry { juce::String name, maker, category; juce::StringArray where; bool instrument = false; };

    inline std::vector<Entry> group (const std::vector<InsertHost::Missing>& list)
    {
        std::vector<Entry> out;
        for (auto& m : list)
        {
            auto it = std::find_if (out.begin(), out.end(), [&m] (const Entry& e) { return e.name == m.name && e.maker == m.maker; });
            if (it == out.end()) { out.push_back ({ m.name, m.maker, m.category, {}, m.instrument }); it = out.end() - 1; }
            it->where.addIfNotAlreadyThere (m.where);
        }
        return out;
    }

    // where "Get it" goes for each
    inline void getIt (const Entry& e)
    {
        if (ours (e.maker))
        {
            const auto here = juce::File::getSpecialLocation (juce::File::userDesktopDirectory).getChildFile ("Umberfield New");
            if (here.isDirectory()) { here.startAsProcess(); return; }
            juce::URL ("https://github.com/rockymountainmusicman/ModularDaw/actions").launchInDefaultBrowser();
            return;
        }
        juce::URL ("https://duckduckgo.com/").withParameter ("q", e.maker + " " + e.name + " VST3").launchInDefaultBrowser();
    }

    class Window final : public juce::Component
    {
    public:
        // swap: puts our stand-ins in, returns how many
        Window (std::vector<Entry> list, std::function<int()> swapFn, int swappable)
            : entries (std::move (list)), swap (std::move (swapFn))
        {
            head.setText ("This session uses plugins that are not on this computer:", juce::dontSendNotification);
            head.setFont (juce::FontOptions (17.0f, juce::Font::bold));
            head.setColour (juce::Label::textColourId, ink);
            addAndMakeVisible (head);
            for (auto& e : entries)
            {
                auto* l = rows.add (new juce::Label());
                l->setText (e.name + (e.maker.isNotEmpty() ? "  by " + e.maker : juce::String()) + (e.instrument ? "  (instrument)" : juce::String())
                            + "\n    on " + e.where.joinIntoString (", "), juce::dontSendNotification);
                l->setColour (juce::Label::textColourId, ink);
                l->setFont (juce::FontOptions (14.0f));
                addAndMakeVisible (l);
                auto* b = gets.add (new juce::TextButton (ours (e.maker) ? "Get it (ours)" : "Find it online"));
                b->setTooltip (ours (e.maker) ? "Opens where our installers are" : "Opens a web search for it: other makers' plugins are bought or signed in for on their own sites");
                b->onClick = [e] { getIt (e); };
                addAndMakeVisible (b);
            }
            note.setText ("Open without them: a missing effect passes the sound through, and a track whose instrument is missing is muted. "
                          "Their settings stay in the session, so installing a plugin and opening the session again brings it back."
                          + juce::String (swappable > 0 ? "\n\nSwap in ours puts our closest plugin in " + juce::String (swappable)
                                                          + (swappable == 1 ? " slot" : " slots") + ", set as near as the missing one's knobs allow: "
                                                          "a starting point to adjust by ear. Ctrl Z takes it out again."
                                                        : juce::String()),
                          juce::dontSendNotification);
            note.setColour (juce::Label::textColourId, ink.withAlpha (0.8f));
            note.setFont (juce::FontOptions (13.0f));
            note.setJustificationType (juce::Justification::topLeft);
            addAndMakeVisible (note);
            swapB.setEnabled (swappable > 0);
            swapB.onClick = [this]
            {
                const int n = swap ? swap() : 0;
                swapB.setEnabled (false);
                swapB.setButtonText (juce::String (n) + " swapped in");
            };
            addAndMakeVisible (swapB);
            closeB.onClick = [this] { if (auto* dw = findParentComponentOfClass<juce::DialogWindow>()) dw->exitModalState (0); };
            addAndMakeVisible (closeB);
            setSize (640, 190 + 48 * (int) entries.size() + (swappable > 0 ? 40 : 0));
        }

        void paint (juce::Graphics& g) override
        {
            g.fillAll (juce::Colour (0xfff1e6cc));   // the cream of a 1940s spec sheet
            g.setColour (ink.withAlpha (0.5f));
            g.drawRect (getLocalBounds().reduced (6), 2);
        }

        void resized() override
        {
            auto r = getLocalBounds().reduced (18);
            head.setBounds (r.removeFromTop (28));
            r.removeFromTop (6);
            for (int i = 0; i < rows.size(); ++i)
            {
                auto row = r.removeFromTop (48);
                gets[i]->setBounds (row.removeFromRight (130).withSizeKeepingCentre (130, 28));
                rows[i]->setBounds (row);
            }
            auto bottom = r.removeFromBottom (34);
            closeB.setBounds (bottom.removeFromRight (170));
            bottom.removeFromRight (10);
            swapB.setBounds (bottom.removeFromRight (150));
            r.removeFromBottom (8);
            note.setBounds (r);
        }

    private:
        const juce::Colour ink { 0xff3a2a18 };
        std::vector<Entry> entries;
        std::function<int()> swap;
        juce::Label head, note;
        juce::OwnedArray<juce::Label> rows;
        juce::OwnedArray<juce::TextButton> gets;
        juce::TextButton swapB { "Swap in ours" }, closeB { "Open without them" };
    };
}
