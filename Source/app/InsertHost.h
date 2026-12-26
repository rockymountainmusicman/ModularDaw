#pragma once

#include "DarkTitle.h"
#include "Edition.h"
#include "PortablePath.h"
#include "Vst3Find.h"
#include "Vst3Picker.h"

// Loads VST3 plugins, NAM captures and IRs into insert slots, and shows their editors and settings.
// Plugins you have loaded once are remembered (AppData/uFx Audio/Modular DAW/plugins.xml) and listed in the slot menu.
#include <juce_audio_processors/juce_audio_processors.h>
#include "InsertRack.h"
#include "Utilities.h"
#include "Instrument.h"
#include "StripView.h"

#include <map>

// the menu item that opens a plugin, in type a little larger than the rest of its menu
struct BigMenuItem final : juce::PopupMenu::CustomComponent
{
    explicit BigMenuItem (juce::String t) : text (std::move (t)) {}
    void getIdealSize (int& w, int& h) override
    {
        const auto f = font();
        w = (int) std::ceil (juce::GlyphArrangement::getStringWidth (f, text)) + 40;
        h = (int) std::ceil (f.getHeight() * 1.6f);
    }
    void paint (juce::Graphics& g) override
    {
        auto& lf = getLookAndFeel();
        if (isItemHighlighted()) { g.setColour (lf.findColour (juce::PopupMenu::highlightedBackgroundColourId)); g.fillRect (getLocalBounds().reduced (1)); }
        g.setColour (lf.findColour (isItemHighlighted() ? juce::PopupMenu::highlightedTextColourId : juce::PopupMenu::textColourId));
        g.setFont (font());
        g.drawText (text, getLocalBounds().withTrimmedLeft (20).withTrimmedRight (8), juce::Justification::centredLeft, true);
    }
    juce::Font font() const { auto f = getLookAndFeel().getPopupMenuFont(); return f.withHeight (f.getHeight() * 1.3f).boldened(); }
    juce::String text;
};

class InsertHost
{
public:
    std::function<void()> onChanged;   // a slot changed: recompile (latency) and refresh the strips
    std::function<InstrumentNode* (const InsertRack&)> instrumentFor;   // the instrument track this insert rack belongs to, if any
    // keys (sidechains): the aux buses by name, wiring a rack's key (false: it would loop), and the rack a unit is in
    std::function<juce::StringArray()> keyBusNames;
    std::function<bool (InsertRack&, int bus)> setKey;
    std::function<InsertRack* (const InsertUnit*)> rackOf;

    juce::String keyText (const InsertRack& rack) const
    {
        const int k = rack.keyBus.load();
        const auto names = keyBusNames ? keyBusNames() : juce::StringArray();
        return k < 0 ? juce::String ("Key: off") : "Key: " + (k < names.size() ? names[k] : "Bus " + juce::String (k + 1));
    }

    // the Key menu: Off, each aux bus, and Key listen
    juce::PopupMenu keyMenu (InsertRack& rack)
    {
        juce::PopupMenu k;
        const int now = rack.keyBus.load();
        k.addItem ("Off (the plugin hears its own track)", true, now < 0, [this, &rack] { chooseKey (rack, -1); });
        const auto names = keyBusNames ? keyBusNames() : juce::StringArray();
        if (names.isEmpty()) k.addItem ("(add an aux bus to key from)", false, false, [] {});
        for (int b = 0; b < names.size(); ++b)
            k.addItem (names[b], true, now == b, [this, &rack, b] { chooseKey (rack, b); });
        k.addSeparator();
        k.addItem ("Key listen (hear the key instead of the track)", now >= 0, rack.keyListen.load(), [&rack] { rack.keyListen = ! rack.keyListen.load(); });
        return k;
    }

    void chooseKey (InsertRack& rack, int bus)
    {
        if (setKey && ! setKey (rack, bus))
        {
            const auto names = keyBusNames ? keyBusNames() : juce::StringArray();
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Key",
                (bus < names.size() ? names[bus] : juce::String ("That bus")) + " can't key this track: the track already feeds it "
                "(a send or a cord), so the signal would go round in a loop. Send a copy to another bus to key from.");
            return;
        }
        changed();
    }

    InsertHost()
    {
        formats.addFormat (new juce::VST3PluginFormat());
        if (auto xml = juce::XmlDocument::parse (knownFile())) known.recreateFromXml (*xml);
    }

    ~InsertHost() { checker.removeAllJobs (true, 4000); windows.clear(); }

    // ---- the plugin list kept fresh, never at startup and never as a full scan: every so often at a quiet moment (the app
    // calls checkKnownSoon when the tape is stopped and nothing renders), in the background at low priority, the plugins whose file has
    // gone are looked for by file name in the VST3 folders (an installer moved them, say into a uFx Audio folder);
    // the few found are then read again here and the list is saved. New plugins need nothing: the VST3 picker lists
    // the folders themselves.
    juce::ThreadPool checker { juce::ThreadPoolOptions{}.withNumberOfThreads (1).withDesiredThreadPriority (juce::Thread::Priority::background) };
    std::function<bool()> isQuiet;   // the app: stopped, not recording, not rendering
    void checkKnownSoon()
    {
        auto types = known.getTypes();
        if (types.isEmpty() || checker.getNumJobs() > 0) return;
        checker.addJob ([this, types, alive = std::weak_ptr<int> (aliveFlag)]
        {
            std::vector<std::pair<juce::PluginDescription, juce::String>> moved;   // the old entry, the file of the same name
            juce::StringArray installed;
            bool listed = false;
            for (auto& d : types)
            {
                if (alive.expired()) return;
                if (vst3find::isThere (d)) continue;
                if (! listed) { juce::VST3PluginFormat vst3; installed = vst3.searchPathsForPlugins (vst3.getDefaultLocationsToSearch(), true, false); listed = true; }
                const auto wanted = vst3find::fileNameOf (d.fileOrIdentifier);
                for (auto& path : installed) if (vst3find::fileNameOf (path).equalsIgnoreCase (wanted)) { moved.push_back ({ d, path }); break; }
            }
            if (moved.empty()) return;
            juce::MessageManager::callAsync ([this, moved, alive]
            {
                if (alive.expired() || (isQuiet && ! isQuiet())) return;   // not now: the next quiet check finds them again
                for (auto& [old, path] : moved) relocate (old, path);
            });
        });
    }
    std::shared_ptr<int> aliveFlag = std::make_shared<int> (0);

    // Rescan plugins, from any slot's menu: the moved and missing ones are looked for now (new ones the picker lists by
    // itself, from the VST3 folders), then the slot's picker opens with the fresh list
    void rescanThen (std::function<void()> then)
    {
        auto types = known.getTypes();
        checker.addJob ([this, types, then, alive = std::weak_ptr<int> (aliveFlag)]
        {
            std::vector<std::pair<juce::PluginDescription, juce::String>> moved;
            juce::VST3PluginFormat vst3;
            const auto installed = vst3.searchPathsForPlugins (vst3.getDefaultLocationsToSearch(), true, false);
            int missing = 0;
            for (auto& d : types)
            {
                if (vst3find::isThere (d)) continue;
                ++missing;
                const auto wanted = vst3find::fileNameOf (d.fileOrIdentifier);
                for (auto& path : installed) if (vst3find::fileNameOf (path).equalsIgnoreCase (wanted)) { moved.push_back ({ d, path }); break; }
            }
            juce::MessageManager::callAsync ([this, moved, missing, then, n = installed.size(), alive]
            {
                if (alive.expired()) return;
                for (auto& [old, path] : moved) relocate (old, path);
                for (auto& t : known.getTypes())   // gone for good: off the list, so the picker doesn't offer them
                    if (! vst3find::isThere (t) && ! isWorkshopVst3 (t)) known.removeType (t);
                if (auto xml = known.createXml()) { dataFolder().createDirectory(); xml->writeTo (knownFile()); }
                rescanNote = juce::String (n) + " VST3 plugins in the folders"
                           + (missing > 0 ? ", " + juce::String ((int) moved.size()) + " of " + juce::String (missing) + " moved ones found again" : juce::String());
                if (then) then();
            });
        });
    }
    juce::String rescanNote;   // what the last rescan found (the picker's caller can show it)

    void relocate (const juce::PluginDescription& old, const juce::String& path)
    {
        juce::OwnedArray<juce::PluginDescription> found;
        juce::VST3PluginFormat().findAllTypesForFile (found, path);
        for (auto* f : found)
            if (vst3find::samePlugin (old, *f))
            {
                known.removeType (old);
                known.addType (*f);
                dataFolder().createDirectory();
                if (auto xml = known.createXml()) xml->writeTo (knownFile());
                return;
            }
    }

    // the plugin's file as it is on this computer now (moved, or picked from an old list), and why not if it isn't
    juce::PluginDescription findHere (const juce::PluginDescription& d)
    {
        if (vst3find::isThere (d)) return d;
        juce::VST3PluginFormat vst3;
        auto r = vst3find::resolve (d, known.getTypes(), vst3, [&] { return vst3.searchPathsForPlugins (vst3.getDefaultLocationsToSearch(), true, false); });
        if (vst3find::isThere (r) && r.fileOrIdentifier != d.fileOrIdentifier)
        {
            known.removeType (d); known.addType (r);
            dataFolder().createDirectory();
            if (auto xml = known.createXml()) xml->writeTo (knownFile());
        }
        return r;
    }
    static juce::String missingText (const juce::PluginDescription& d)
    {
        return d.name + " is no longer at " + d.fileOrIdentifier + ", and no file of that name is in the VST3 folders. "
               "Reinstall it, or pick its .vst3 file again with VST3 plugin... (Browse).";
    }
    // why a plugin didn't load, in words (Umberto, December 25: Quiet on the Set wouldn't load and nothing said why).
    // The reason from the plugin's file, if it gave one, then what the file is and what usually causes it.
    juce::String whyNot (const juce::PluginDescription& d, const juce::String& err)
    {
        juce::String t = "Could not load " + d.name + ".\n\n";
        t << (err.trim().isNotEmpty() ? "The reason given: " + err.trim() : juce::String ("The plugin gave no reason.")) << "\n\n";
        t << "Its file: " << d.fileOrIdentifier << "\n";
        juce::OwnedArray<juce::PluginDescription> found;
        for (auto* fmt : formats.getFormats()) fmt->findAllTypesForFile (found, d.fileOrIdentifier);
        if (found.isEmpty())
            t << "\nThe file is there, but it would not open at all. That usually means it is for another kind of computer "
                 "(32-bit, or a Mac or Linux build), a part it needs is missing (reinstalling it often brings that back), "
                 "or the install did not finish.";
        else
            t << "\nThe file opens and holds " << found[0]->name << ", but the plugin stopped while starting. That usually "
                 "means it is waiting for its licence or activation, it refuses a second copy, or it needs reinstalling.";
        t << "\n\nAfter reinstalling it, pick it again with VST3 plugin... in an insert's menu.";
        return t;
    }

    // The Workshop as a VST3 (from an old list or session): the built-in one is the same thing, so that is used instead
    static bool isWorkshopVst3 (const juce::PluginDescription& d) { return d.name.equalsIgnoreCase ("The Workshop"); }

    // puts a unit in a slot (or empties it), closing the old one's editor first
    void setUnit (InsertRack& rack, int slot, std::shared_ptr<InsertUnit> u) { replace (rack, slot, std::move (u)); }

    void showMenu (InsertRack& rack, int slot, juce::Component& anchor)
    {
        auto unit = rack.units()[(size_t) slot];
        juce::PopupMenu m, recent;
        auto types = known.getTypes();
        if (auto* node = instrumentFor ? instrumentFor (rack) : nullptr)
        {
            // on an instrument track the instrument itself lives on the track name, not in a slot; offer it here too
            juce::PopupMenu insts;
            for (int i = 0; i < types.size(); ++i)
                if (types[i].isInstrument)
                    insts.addItem (types[i].name + "  (" + types[i].manufacturerName + ")", [this, node, d = types[i]] { loadInstrument (*node, d); });
            m.addSectionHeader ("This track's instrument");
            m.addItem ("Load VST3 instrument...", [this, node] { chooseVst3File ([this, node] (const juce::PluginDescription& d) { loadInstrument (*node, d); }); });
            if (insts.getNumItems() > 0) m.addSubMenu ("Recent instruments", insts);
            m.addSeparator();
            m.addSectionHeader ("Insert " + juce::String (slot + 1) + " (effects)");
        }
        for (int i = 0; i < types.size(); ++i)
            if (! types[i].isInstrument)
                recent.addItem (types[i].name + "  (" + types[i].manufacturerName + ")", [this, &rack, slot, d = types[i]] { loadPlugin (rack, slot, d); });

        if (unit != nullptr)
        {
            // Open comes first: one click opens it, and turns it on if it was bypassed (Umberto, December 23)
            const bool off = unit->bypassed.load();
            const juce::String open = unit->kind() == "Workshop" ? juce::String ("Open The Workshop") : "Open " + unit->name();
            // a little larger than the rest, with no heading above or below it: it says what it is (Umberto, December 25)
            juce::PopupMenu::Item item (off ? open + "  (turns it on)" : open);
            item.customComponent = new BigMenuItem (item.text);
            item.action = [this, unit, off] { if (off) { unit->bypassed = false; changed(); } openWindow (unit); };
            m.addItem (std::move (item));
            m.addSeparator();
            m.addItem ("Bypass", true, unit->bypassed.load(), [this, unit] { unit->bypassed = ! unit->bypassed.load(); changed(); });
            m.addItem ("Remove", [this, &rack, slot] { replace (rack, slot, nullptr); });
            if (rack.takesKey() || rack.keyBus.load() >= 0)
                m.addSubMenu (keyText (rack) + " (sidechain)", keyMenu (rack));
            m.addSeparator();
            m.addSectionHeader ("Replace with");
        }
        if (unit == nullptr || unit->kind() != "Workshop")
            m.addItem ("The Workshop (built in: all its effects, in lanes)", [this, &rack, slot]
            {
                auto u = makeUtility ("Workshop");
                replace (rack, slot, u);
                openWindow (u);
            });
        m.addSubMenu ("By signal flow  (preamps first, master last)", flowMenu (rack, slot, types));
        m.addItem ("VST3 plugin...", [this, &rack, slot] { chooseVst3 (rack, slot); });
        m.addItem ("Rescan plugins (new, moved, missing), then pick one", [this, &rack, slot] { rescanThen ([this, &rack, slot] { chooseVst3 (rack, slot); }); });
        if (recent.getNumItems() > 0) m.addSubMenu ("Recent VST3 plugins", recent);
        m.addItem ("NAM capture...", [this, &rack, slot] { chooseFile (rack, slot, "nam"); });
        m.addItem ("Impulse response (IR)...", [this, &rack, slot] { chooseFile (rack, slot, "ir"); });
        m.addItem ("TheDynamo (23 compressors, limiters, a gate and a shaper)", [this, &rack, slot]
        {
            auto u = makeUtility ("Dynamo");
            replace (rack, slot, u);
            openWindow (u);
        });
        m.addItem ("RaQ (outboard EQ rack: 12 EQs in 4 slots)", [this, &rack, slot]
        {
            auto u = makeUtility ("RaQ");
            replace (rack, slot, u);
            openWindow (u);
        });
        m.addItem ("UltimateFX (13 reverbs, delays, pitch, chorus and an enhancer)", [this, &rack, slot]
        {
            auto u = makeUtility ("UltimateFX");
            replace (rack, slot, u);
            openWindow (u);
        });
        juce::PopupMenu util;
        util.addItem ("Tone generator", [this, &rack, slot] { replace (rack, slot, makeUtility ("Tone")); });
        util.addItem ("Phase / align", [this, &rack, slot] { replace (rack, slot, makeUtility ("Align")); });
        m.addSubMenu ("Utilities", util);
        if (kWith500)
        {
            juce::PopupMenu five;
            for (auto* k : { "IronlinePre", "QuadEQ", "CascadeComp" })
                five.addItem (makeUtility (k)->name(), [this, &rack, slot, k = juce::String (k)] { replace (rack, slot, makeUtility (k)); });
            m.addSubMenu ("500 modules", five);
        }
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&anchor));
    }

    // The plugins by where they sit in a signal chain (Umberto, December 23), the order agreed on the call: preamps
    // first, then noise cleanup and gate, drive pedals, amp preamps, power tubes, cabs, EQ, compression, modulation,
    // delay and reverb, tape, master. Our own come first in each stage, other makers' VST3s under them. A VST3 is placed
    // by the category it reports, or its name.
    static constexpr int kStages = 14;
    static const char* stageName (int i)
    {
        static const char* n[kStages] = { "DI and mic preamps", "Noise cleanup and gate", "Drive pedals", "Amp preamps and NAM captures",
                                          "Power tubes", "Cabs and impulse responses", "EQ", "Compression", "Modulation",
                                          "Delay and reverb", "Tape", "Master", "Utilities", "Others" };
        return n[std::clamp (i, 0, kStages - 1)];
    }
    static bool ours (const juce::PluginDescription& d)
    {
        return d.manufacturerName.containsIgnoreCase ("Umberfield") || d.manufacturerName.containsIgnoreCase ("uFx");
    }
    static int stageOf (const juce::PluginDescription& d)
    {
        const auto n = d.name.toLowerCase(), c = d.category.toLowerCase();
        auto has = [] (const juce::String& s, std::initializer_list<const char*> ws) { for (auto* w : ws) if (s.contains (w)) return true; return false; };
        if (has (n, { "quiet on the set", "denois", "noise", "gate" }) || has (c, { "restoration" })) return 1;
        if (has (n, { "preamp", "pre amp", "mic pre", " di", "preamble", "channel strip" })) return 0;
        if (has (n, { "bulbs", "power amp", "power tube" })) return 4;
        if (has (n, { "cabby", "cab", "impulse", "ir loader" })) return 5;
        if (has (n, { "amp", "nam" })) return 3;
        if (has (n, { "drive", "fuzz", "distortion", "overdrive", "boost" }) || has (c, { "distortion" })) return 2;
        if (has (n, { "tape", "reel" })) return 10;
        if (has (c, { "mastering" }) || has (n, { "master", "maximiz", "loudness" })) return 11;
        if (has (c, { "eq" }) || has (c, { "filter" }) || has (n, { "eq" })) return 6;
        if (has (c, { "dynamics" }) || has (n, { "comp", "limit", "dynamo" })) return 7;
        if (has (c, { "modulation" }) || has (n, { "chorus", "flang", "phase", "trem", "vibrato", "rotary" })) return 8;
        if (has (c, { "delay", "reverb", "spatial" }) || has (n, { "delay", "echo", "verb", "room", "hall", "plate", "spring" })) return 9;
        if (has (c, { "analyzer", "tools", "utility" })) return 12;
        return 13;
    }
    juce::PopupMenu flowMenu (InsertRack& rack, int slot, const juce::Array<juce::PluginDescription>& types)
    {
        std::array<juce::PopupMenu, kStages> stage;
        auto built = [this, &rack, slot] (juce::PopupMenu& to, const juce::String& label, const char* kind, bool open)
        {
            to.addItem (label, [this, &rack, slot, k = juce::String (kind), open]
            {
                auto u = makeUtility (k);
                replace (rack, slot, u);
                if (open) openWindow (u);
            });
        };
        if (kWith500) built (stage[0], "Ironline Pre (500 module)", "IronlinePre", false);
        built (stage[1], "TheDynamo (its gate and expanders)", "Dynamo", true);
        stage[3].addItem ("NAM capture...", [this, &rack, slot] { chooseFile (rack, slot, "nam"); });
        stage[5].addItem ("Impulse response (IR)...", [this, &rack, slot] { chooseFile (rack, slot, "ir"); });
        built (stage[6], "RaQ (12 outboard EQs)", "RaQ", true);
        if (kWith500) built (stage[6], "Quad EQ (500 module)", "QuadEQ", false);
        built (stage[7], "TheDynamo (23 compressors and limiters)", "Dynamo", true);
        if (kWith500) built (stage[7], "Cascade Comp (500 module)", "CascadeComp", false);
        built (stage[8], "UltimateFX (chorus, pitch, enhancer)", "UltimateFX", true);
        built (stage[9], "UltimateFX (reverbs and delays)", "UltimateFX", true);
        built (stage[12], "Tone generator", "Tone", false);
        built (stage[12], "Phase / align", "Align", false);
        // our VST3s, then a line, then everyone else's
        for (int pass = 0; pass < 2; ++pass)
        {
            std::array<bool, kStages> lined {};
            for (int i = 0; i < types.size(); ++i)
            {
                const auto& d = types.getReference (i);
                if (d.isInstrument || ours (d) != (pass == 0)) continue;
                const int k = stageOf (d);
                if (pass == 1 && ! lined[(size_t) k] && stage[(size_t) k].getNumItems() > 0) { stage[(size_t) k].addSeparator(); lined[(size_t) k] = true; }
                stage[(size_t) k].addItem (d.name + "  (" + d.manufacturerName + ")", [this, &rack, slot, d] { loadPlugin (rack, slot, d); });
            }
        }
        juce::PopupMenu m;
        int n = 0;
        for (int k = 0; k < kStages; ++k)
            if (stage[(size_t) k].getNumItems() > 0) m.addSubMenu (juce::String (++n) + ".  " + stageName (k), stage[(size_t) k]);
        if (types.isEmpty()) { m.addSeparator(); m.addItem ("(your VST3 plugins join these once they are scanned)", false, false, [] {}); }
        return m;
    }

    // ---- instrument tracks ----
    // extra: more items at the end (the track's freeze)
    void showInstrumentMenu (InstrumentNode& node, juce::Component& anchor, const std::function<void (juce::PopupMenu&)>& extra = {})
    {
        auto unit = node.unit();
        juce::PopupMenu m, recent;
        auto types = known.getTypes();
        for (int i = 0; i < types.size(); ++i)
            if (types[i].isInstrument)
                recent.addItem (types[i].name + "  (" + types[i].manufacturerName + ")", [this, &node, d = types[i]] { loadInstrument (node, d); });
        if (unit != nullptr)
        {
            juce::PopupMenu::Item item ("Open " + unit->name());
            item.customComponent = new BigMenuItem (item.text);
            item.action = [this, unit] { openWindow (unit); };
            m.addItem (std::move (item));
            m.addSeparator();
            m.addItem ("Take notes from the keyboard", true, node.listening.load(), [this, &node] { node.listening = ! node.listening.load(); changed(); });
            m.addItem ("Remove instrument", [this, &node] { setInstrument (node, nullptr); });
            m.addSeparator();
            m.addSectionHeader ("Replace with");
        }
        m.addItem ("VST3 instrument...", [this, &node] { chooseVst3File ([this, &node] (const juce::PluginDescription& d) { loadInstrument (node, d); }); });
        m.addItem ("Rescan plugins (new, moved, missing), then pick one", [this, &node]
                   { rescanThen ([this, &node] { chooseVst3File ([this, &node] (const juce::PluginDescription& d) { loadInstrument (node, d); }); }); });
        if (recent.getNumItems() > 0) m.addSubMenu ("Recent instruments", recent);
        if (extra) extra (m);
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&anchor));
    }

    void loadInstrument (InstrumentNode& node, const juce::PluginDescription& picked)
    {
        auto d = findHere (picked);
        if (! vst3find::isThere (d)) { fail ("VST3", missingText (d)); return; }
        juce::String err;
        crashlog::step (d.name + ": creating the instrument (" + d.fileOrIdentifier + ")");
        auto inst = createInstance (d, node.sampleRate(), node.blockSize(), err);
        if (inst == nullptr) { fail ("VST3", whyNot (d, err)); return; }
        auto unit = std::make_shared<Vst3Unit> (std::move (inst), &d);
        setInstrument (node, unit);
        openWindow (unit);
    }

    void setInstrument (InstrumentNode& node, std::shared_ptr<Vst3Unit> u)
    {
        node.missingPlugin.reset();   // a new instrument in its place
        if (auto old = node.unit()) dropEditors (old.get());   // the editor goes before its plugin
        node.setUnit (std::move (u));
        changed();
    }

    void forget (const InstrumentNode& node) { if (auto u = node.unit()) dropEditors (u.get()); }

    // Makes the plugin. A plugin renamed since it was saved (The King became The Unicycle) has the same file and the same
    // unique id, but JUCE refuses a description whose name differs: then the file is read again, the plugin is found in
    // it by its id, the remembered list is brought up to date, and d becomes the new description.
    std::unique_ptr<juce::AudioPluginInstance> createInstance (juce::PluginDescription& d, double sr, int block, juce::String& err)
    {
        auto inst = formats.createPluginInstance (d, sr, block, err);
        if (inst != nullptr || ! vst3find::isThere (d)) return inst;
        juce::OwnedArray<juce::PluginDescription> found;
        for (auto* fmt : formats.getFormats()) fmt->findAllTypesForFile (found, d.fileOrIdentifier);
        for (auto* f : found)
        {
            const bool same = d.uniqueId != 0 ? (f->uniqueId == d.uniqueId || f->deprecatedUid == d.deprecatedUid) : f->name.equalsIgnoreCase (d.name);
            if (! same || (f->name == d.name && f->manufacturerName == d.manufacturerName)) continue;
            juce::String err2;
            if (auto again = formats.createPluginInstance (*f, sr, block, err2))
            {
                known.removeType (d); known.addType (*f);
                dataFolder().createDirectory();
                if (auto xml = known.createXml()) xml->writeTo (knownFile());
                d = *f;
                err.clear();
                return again;
            }
        }
        return inst;
    }

    // a VST3 plugin from a session's <Insert kind="VST3"> element
    std::shared_ptr<Vst3Unit> makeVst3 (const juce::XmlElement& x, double sr, int block, juce::String& err)
    {
        juce::PluginDescription d;
        if (auto* dx = x.getChildByName ("PLUGIN")) d.loadFromXml (*dx);
        // moved since (for example into the uFx Audio folder), or the session comes from another computer: find it here
        juce::VST3PluginFormat vst3;
        d = vst3find::resolve (d, known.getTypes(), vst3, [&] { return vst3.searchPathsForPlugins (vst3.getDefaultLocationsToSearch(), true, false); });
        auto inst = createInstance (d, sr, block, err);
        if (inst == nullptr) { err = d.name + " (VST3): " + (err.trim().isNotEmpty() ? err.trim() : juce::String ("it would not start and gave no reason (try reinstalling it)")); return nullptr; }
        juce::MemoryBlock state;
        if (state.fromBase64Encoding (x.getStringAttribute ("state"))) inst->setStateInformation (state.getData(), (int) state.getSize());
        auto u = std::make_shared<Vst3Unit> (std::move (inst), &d);
        u->latencyFix = x.getIntAttribute ("latencyFix", -1);
        return u;
    }

    // ---- plugins a session uses that are not on this computer (the window that opens with the session) ----
    struct Missing { juce::String name, maker, category, where; bool instrument = false; };
    std::vector<Missing> missing;   // filled while a session loads; the caller clears it first
    juce::String loadingWhere;      // the track or rack being loaded, for that list
    void noteMissing (const juce::String& name, const juce::String& maker, const juce::String& category, bool instrument)
    {
        missing.push_back ({ name, maker, category, loadingWhere.isNotEmpty() ? loadingWhere : juce::String ("the session"), instrument });
    }

    // every control of a plugin as it reads now (name and shown value): kept with the session, so if the plugin is
    // missing on another computer, a stand-in of ours can start from the same settings
    static void saveKnobs (juce::AudioPluginInstance& p, juce::XmlElement& x)
    {
        auto* kx = x.createNewChildElement ("Knobs");
        int n = 0;
        for (auto* prm : p.getParameters())
        {
            if (prm == nullptr || ++n > 256) break;
            auto* k = kx->createNewChildElement ("K");
            k->setAttribute ("n", prm->getName (64));
            k->setAttribute ("t", prm->getCurrentValueAsText());
            k->setAttribute ("v", (double) prm->getValue());
        }
    }

    // ---- sessions ----
    // NAM and IR files are copied into the session's Assets folder, so a session folder can move to another PC.
    // sessionDir empty: keep the file where it is (track copy / paste) instead of copying it into the session's Assets
    std::unique_ptr<juce::XmlElement> saveUnit (const InsertUnit& u, const juce::File& sessionDir)
    {
        if (auto* m = dynamic_cast<const MissingUnit*> (&u))   // not on this computer: saved as it came
        {
            auto x = std::make_unique<juce::XmlElement> (*m->saved);
            x->setAttribute ("bypassed", u.bypassed.load());
            return x;
        }
        auto x = std::make_unique<juce::XmlElement> ("Insert");
        x->setAttribute ("kind", u.kind());
        x->setAttribute ("bypassed", u.bypassed.load());
        x->setAttribute ("autoGain", u.autoGain.load());
        x->setAttribute ("inDb", u.inDb.load()); x->setAttribute ("outDb", u.outDb.load()); x->setAttribute ("mix", u.mix.load());
        if (auto* ws = dynamic_cast<const WorkshopUnit*> (&u))
        {
            const auto st = ws->state();
            if (st.getSize() > 0) x->setAttribute ("state", st.toBase64Encoding());   // nothing while it is a placeholder
        }
        else if (auto* v = dynamic_cast<const Vst3Unit*> (&u))
        {
            x->addChildElement (v->desc.createXml().release());
            juce::MemoryBlock state;
            v->plugin->getStateInformation (state);
            x->setAttribute ("state", state.toBase64Encoding());
            if (v->latencyFix.load() >= 0) x->setAttribute ("latencyFix", v->latencyFix.load());
            saveKnobs (*v->plugin, *x);
        }
        else if (u.file() == juce::File())
        {
            for (auto& p : const_cast<InsertUnit&> (u).params()) x->setAttribute ("p_" + p.key, p.value->load());   // utilities
        }
        else if (sessionDir == juce::File())
        {
            x->setAttribute ("file", u.file().getFullPathName());   // copy / paste between tracks: point at the file itself
        }
        else
        {
            const auto assets = sessionDir.getChildFile ("Assets");
            assets.createDirectory();
            auto copy = assets.getChildFile (u.file().getFileName());
            if (u.file() != copy && ! copy.existsAsFile()) u.file().copyFileTo (copy);
            x->setAttribute ("file", portable::stored (copy.existsAsFile() ? copy : u.file(), sessionDir));
        }
        if (auto* nam = dynamic_cast<const NamUnit*> (&u))
        {
            for (auto& p : const_cast<NamUnit*> (nam)->params()) x->setAttribute ("p_" + p.key, p.value->load());
            x->setAttribute ("levelsFolded", nam->levelsFolded.load());
            x->setAttribute ("eqFolded", nam->eqFolded.load());
        }
        if (u.standInFor != nullptr)   // a stand-in: the plugin it stands in for goes with it
        {
            auto* o = new juce::XmlElement (*u.standInFor);
            o->setTagName ("Original");
            x->addChildElement (o);
        }
        return x;
    }

    // returns an empty string, or what could not be restored
    juce::String restoreUnit (InsertRack& rack, int slot, const juce::XmlElement& x, const juce::File& sessionDir)
    {
        const auto kind = x.getStringAttribute ("kind");
        std::shared_ptr<InsertUnit> unit;
        const auto* plug = x.getChildByName ("PLUGIN");
        if (kind == "VST3" && plug != nullptr && plug->getStringAttribute ("name").equalsIgnoreCase ("The Workshop"))
        {
            // a session from before The Workshop was built in: the same Workshop, with its settings, without the VST3
            auto ws = std::make_shared<WorkshopUnit>();
            ws->prepare (rack.sampleRate(), rack.blockSize());
            juce::MemoryBlock st;
            if (st.fromBase64Encoding (x.getStringAttribute ("state"))) ws->setState (st);
            unit = ws;
        }
        else if (kind == "VST3")
        {
            juce::String err;
            unit = makeVst3 (x, rack.sampleRate(), rack.blockSize(), err);
            if (unit == nullptr)
            {
                auto m = std::make_shared<MissingUnit> (x);
                m->bypassed = x.getBoolAttribute ("bypassed");
                noteMissing (m->plugName, m->maker, m->category, false);
                rack.set (slot, m);
                return err;
            }
        }
        else if (kind == "Workshop")
        {
            auto ws = std::make_shared<WorkshopUnit>();
            ws->prepare (rack.sampleRate(), rack.blockSize());
            juce::MemoryBlock st;
            if (st.fromBase64Encoding (x.getStringAttribute ("state"))) ws->setState (st);
            unit = ws;
        }
        else if ((unit = makeUtility (kind)) != nullptr)
        {
            for (auto& p : unit->params())
                if (x.hasAttribute ("p_" + p.key)) *p.value = (float) x.getDoubleAttribute ("p_" + p.key);
        }
        else
        {
            const auto f = portable::find (sessionDir, x.getStringAttribute ("file"));
            if (! f.existsAsFile()) return f.getFileName() + " (" + kind + "): file not found";
            if (kind == "IR") unit = std::make_shared<IrUnit> (f);
            else
            {
                juce::String err;
                auto m = NamUnit::open (f, err);
                if (m == nullptr) return f.getFileName() + " (NAM): " + err;
                auto nam = std::make_shared<NamUnit> (std::move (m), f);
                for (auto& p : nam->params())
                    if (x.hasAttribute ("p_" + p.key)) *p.value = (float) x.getDoubleAttribute ("p_" + p.key);
                nam->levelsFolded = x.getBoolAttribute ("levelsFolded");
                nam->eqFolded = x.getBoolAttribute ("eqFolded");
                unit = nam;
            }
        }
        unit->bypassed = x.getBoolAttribute ("bypassed");
        unit->autoGain = x.getBoolAttribute ("autoGain");
        unit->inDb = (float) x.getDoubleAttribute ("inDb"); unit->outDb = (float) x.getDoubleAttribute ("outDb");
        unit->mix = (float) x.getDoubleAttribute ("mix", 1.0);
        if (auto* o = x.getChildByName ("Original"))
        {
            auto c = std::make_shared<juce::XmlElement> (*o);
            c->setTagName ("Insert");
            unit->standInFor = c;
        }
        rack.set (slot, unit);
        return {};
    }

    void closeAll()
    {
        windows.clear();
        auto closers = std::move (embedded);
        embedded.clear();
        for (auto& [u, f] : closers) f();
    }

    // a unit's editor shown inside another window (the rack): close() is called before the unit can go, and the
    // caller must call release() when it closes the editor itself
    std::unique_ptr<juce::Component> makeEditor (InsertUnit& unit)
    {
        if (auto* m = dynamic_cast<MissingUnit*> (&unit))
        {
            auto l = std::make_unique<juce::Label> (juce::String(), m->plugName + (m->maker.isNotEmpty() ? " by " + m->maker : juce::String())
                + " is not installed on this computer, so this slot passes the sound through untouched.\n\n"
                  "Its settings are kept with the session. Install the plugin and open the session again to have it back, "
                  "or pick another plugin for this slot.");
            l->setJustificationType (juce::Justification::centredLeft);
            l->setColour (juce::Label::textColourId, juce::Colour (0xffe8dcc0));
            l->setSize (420, 130);
            return l;
        }
        if (auto* v = dynamic_cast<Vst3Unit*> (&unit))
        {
            crashlog::step (v->name() + ": opening its window");
            juce::AudioProcessorEditor* ed = v->plugin->hasEditor() ? v->plugin->createEditorIfNeeded() : nullptr;
            if (ed == nullptr) ed = new juce::GenericAudioProcessorEditor (*v->plugin);
            // an editor that comes up with no size would open as a window too small to see: it looked as if nothing loaded
            if (ed->getWidth() < 60 || ed->getHeight() < 40) ed->setSize (std::max (ed->getWidth(), 480), std::max (ed->getHeight(), 320));
            return std::unique_ptr<juce::Component> (ed);
        }
        if (auto* nam = dynamic_cast<NamUnit*> (&unit))
            nam->onLoaded = [this, nam]   // another capture from its panel: the strips and the window show its name
            {
                if (auto it = windows.find (nam); it != windows.end()) it->second->setName (nam->kind() + ": " + nam->name());
                changed();
            };
        if (unit.hasOwnEditor()) if (auto e = unit.createEditor()) return e;
        return std::make_unique<Settings> (unit);
    }
    void embed (InsertUnit* unit, std::function<void()> close) { dropEditors (unit); embedded[unit] = std::move (close); }
    void release (InsertUnit* unit) { embedded.erase (unit); }

    // closes windows of units that are no longer in any slot (called when channels are removed)
    void forget (const InsertRack& rack)
    {
        for (auto& u : rack.units()) if (u != nullptr) dropEditors (u.get());
    }

private:
    juce::AudioPluginFormatManager formats;
    juce::KnownPluginList known;
    std::unique_ptr<juce::DialogWindow> pickerWindow;
    std::unique_ptr<juce::FileChooser> chooser;
    std::map<InsertUnit*, std::unique_ptr<juce::DocumentWindow>> windows;
    std::map<InsertUnit*, std::function<void()>> embedded;

    // every editor of a unit goes, its own window and one shown in the rack (before the unit itself can go)
    void dropEditors (InsertUnit* u)
    {
        windows.erase (u);
        if (auto it = embedded.find (u); it != embedded.end()) { auto f = std::move (it->second); embedded.erase (it); f(); }
    }
    std::map<juce::String, juce::File> lastFolder;

    static juce::File dataFolder()
    {
        return edition::dataFolder();
    }
    static juce::File knownFile() { return dataFolder().getChildFile ("plugins.xml"); }

    void changed() { if (onChanged) onChanged(); }

    static void fail (const juce::String& title, const juce::String& msg)
    {
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, title, msg);
    }

    void replace (InsertRack& rack, int slot, std::shared_ptr<InsertUnit> u)
    {
        if (auto old = rack.units()[(size_t) slot]) dropEditors (old.get());   // an editor must go before its plugin
        rack.set (slot, std::move (u));
        changed();
    }

    void chooseVst3 (InsertRack& rack, int slot) { chooseVst3File ([this, &rack, slot] (const juce::PluginDescription& d) { loadPlugin (rack, slot, d); }); }

    // the plugin list with a search (Vst3Picker.h); Browse... there opens the system's file chooser
    void chooseVst3File (std::function<void (const juce::PluginDescription&)> then)
    {
        auto* p = new Vst3Picker (Vst3Picker::list (known.getTypes()));
        p->onClose = [this] { juce::MessageManager::callAsync ([this] { pickerWindow.reset(); }); };
        p->onBrowse = [this, then] { juce::MessageManager::callAsync ([this, then] { pickerWindow.reset(); browseVst3File (then); }); };
        p->onPick = [this, then] (const juce::String& path)
        {
            juce::MessageManager::callAsync ([this, then, path] { pickerWindow.reset(); useVst3File (juce::File (path), then); });
        };
        juce::DialogWindow::LaunchOptions o;
        o.content.setOwned (p);
        o.dialogTitle = "Choose a VST3 plugin";
        o.dialogBackgroundColour = juce::Colour (0xff1b1d20);
        o.useNativeTitleBar = true;
        o.resizable = true;
        pickerWindow.reset (o.create());
        pickerWindow->setAlwaysOnTop (floatOnTop);
        pickerWindow->setVisible (true);
        darkTitleBar (*pickerWindow);
    }

    void useVst3File (const juce::File& f, const std::function<void (const juce::PluginDescription&)>& then)
    {
        lastFolder["vst3"] = f.getParentDirectory();
        juce::OwnedArray<juce::PluginDescription> found;
        for (auto* fmt : formats.getFormats()) fmt->findAllTypesForFile (found, f.getFullPathName());
        if (found.isEmpty()) { fail ("VST3", "No VST3 plugin was found in " + f.getFileName() + "."); return; }
        const juce::PluginDescription d = *found[0];
        known.addType (d);
        dataFolder().createDirectory();
        if (auto xml = known.createXml()) xml->writeTo (knownFile());
        then (d);
    }

    void browseVst3File (std::function<void (const juce::PluginDescription&)> then)
    {
        auto start = lastFolder.count ("vst3") ? lastFolder["vst3"]
                                               : vst3find::usualFolder();
        chooser = std::make_unique<juce::FileChooser> ("Choose a VST3 plugin", start, "*.vst3");
        const int flags = juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles
                        | juce::FileBrowserComponent::canSelectDirectories;
        chooser->launchAsync (flags, [this, then] (const juce::FileChooser& fc)
        {
            const auto f = fc.getResult();
            if (f == juce::File()) return;
            useVst3File (f, then);
        });
    }

    void loadPlugin (InsertRack& rack, int slot, const juce::PluginDescription& picked)
    {
        auto d = isWorkshopVst3 (picked) ? picked : findHere (picked);
        if (auto* node = instrumentFor ? instrumentFor (rack) : nullptr; node != nullptr && d.isInstrument)
        {
            loadInstrument (*node, d);   // picked in an instrument track's insert slot: it is meant as the track's instrument
            return;
        }
        if (d.isInstrument)
        {
            fail ("VST3", d.name + " is an instrument. Add an instrument track (+ on the Instruments header), then click the track's name (Inst 1, Inst 2...) to load it.");
            return;
        }
        if (isWorkshopVst3 (d))
        {
            auto u = makeUtility ("Workshop");
            replace (rack, slot, u);
            openWindow (u);
            return;
        }
        if (! vst3find::isThere (d)) { fail ("VST3", missingText (d)); return; }
        juce::String err;
        crashlog::step (d.name + ": creating the plugin (" + d.fileOrIdentifier + ")");
        auto inst = createInstance (d, rack.sampleRate(), rack.blockSize(), err);
        if (inst == nullptr) { fail ("VST3", whyNot (d, err)); return; }
        auto unit = std::make_shared<Vst3Unit> (std::move (inst), &d);
        if (unit->isInstrument())
        {
            if (auto* node = instrumentFor ? instrumentFor (rack) : nullptr) { unit.reset(); loadInstrument (*node, d); return; }
            fail ("VST3", d.name + " is an instrument. Add an instrument track (+ on the Instruments header), then click the track's name (Inst 1, Inst 2...) to load it.");
            return;
        }
        replace (rack, slot, unit);
        openWindow (unit);
    }

    void chooseFile (InsertRack& rack, int slot, const juce::String& kind)
    {
        const bool nam = kind == "nam";
        auto start = lastFolder.count (kind) ? lastFolder[kind] : juce::File::getSpecialLocation (juce::File::userDocumentsDirectory);
        chooser = std::make_unique<juce::FileChooser> (nam ? "Choose a NAM capture" : "Choose an impulse response", start,
                                                       nam ? "*.nam" : "*.wav;*.aif;*.aiff;*.flac");
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                              [this, &rack, slot, kind, nam] (const juce::FileChooser& fc)
        {
            const auto f = fc.getResult();
            if (! f.existsAsFile()) return;
            lastFolder[kind] = f.getParentDirectory();
            if (! nam) { replace (rack, slot, std::make_shared<IrUnit> (f)); return; }

            juce::String err;
            auto model = NamUnit::open (f, err);
            if (model == nullptr) { fail ("NAM", "Could not load " + f.getFileName() + ": " + err); return; }
            auto unit = std::make_shared<NamUnit> (std::move (model), f);
            replace (rack, slot, unit);
            openWindow (unit);
        });
    }

    struct Window final : juce::DocumentWindow
    {
        Window (const juce::String& title, std::function<void()> close)
            : juce::DocumentWindow (title, juce::Colour (0xff24272b), juce::DocumentWindow::closeButton), onClose (std::move (close))
        {
            setUsingNativeTitleBar (true);
        }
        void closeButtonPressed() override { juce::MessageManager::callAsync (onClose); }
        void visibilityChanged() override { juce::DocumentWindow::visibilityChanged(); darkTitleBar (*this); }
        std::function<void()> onClose;
    };

public:
    // a Bypass key for a unit's window: lit amber while the unit is bypassed, so you can hear the track with and
    // without it while the window is open. It follows the rack's Byp key and the slot menu too.
    struct BypassButton final : juce::TextButton, private juce::Timer
    {
        BypassButton (std::weak_ptr<InsertUnit> u, std::function<void()> toggled) : juce::TextButton ("Bypass"), unit (std::move (u)), onToggled (std::move (toggled))
        {
            setClickingTogglesState (true);
            setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xffd18a2c));
            setColour (juce::TextButton::textColourOnId, juce::Colour (0xff1b1d20));
            setTooltip ("Bypass this plugin: the signal passes straight through, so you can compare with and without it");
            onClick = [this] { if (auto p = unit.lock()) { p->bypassed = getToggleState(); if (auto* parent = getParentComponent()) parent->repaint(); if (onToggled) onToggled(); } };
            sync();
            startTimerHz (10);
        }
        void sync()
        {
            if (auto p = unit.lock())
                if (p->bypassed.load() != getToggleState())
                {
                    setToggleState (p->bypassed.load(), juce::dontSendNotification);
                    if (auto* parent = getParentComponent()) parent->repaint();
                }
        }
        void timerCallback() override { sync(); }
        std::weak_ptr<InsertUnit> unit;
        std::function<void()> onToggled;
    };

    // the Auto gain key for a unit's window: on, the unit's output is held at the loudness of its input (InsertUnit::run);
    // its caption shows the correction being applied
    struct AutoGainButton final : juce::TextButton, private juce::Timer
    {
        explicit AutoGainButton (std::function<std::shared_ptr<InsertUnit>()> u) : juce::TextButton ("Auto gain"), unit (std::move (u))
        {
            setClickingTogglesState (true);
            setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xff3d8fd1));
            setColour (juce::TextButton::textColourOnId, juce::Colour (0xff0f1012));
            setTooltip ("Auto gain: matches the plugin's output level to its input, so it keeps your gain staging where it was "
                        "and Bypass compares at the same loudness");
            onClick = [this] { if (auto p = unit()) p->autoGain = getToggleState(); sync(); };
            sync();
            startTimerHz (8);
        }
        void sync()
        {
            auto p = unit();
            const bool on = p != nullptr && p->autoGain.load();
            if (on != getToggleState()) setToggleState (on, juce::dontSendNotification);
            juce::String t ("Auto gain");
            if (on && ! p->bypassed.load())
            {
                const float db = p->autoGainDb.load();
                t << "  " << (db >= 0 ? "+" : "") << juce::String (db, 1) << " dB";
            }
            if (t != getButtonText()) setButtonText (t);
        }
        void timerCallback() override { sync(); }
        std::function<std::shared_ptr<InsertUnit>()> unit;
    };

    // a floating unit window's content: a bar with the Bypass and Auto gain keys above the unit's own editor
    // the Key key for a unit's window, when the unit listens to a key: it names the bus keying it and opens the menu
    struct KeyButton final : juce::TextButton, private juce::Timer
    {
        KeyButton (InsertHost& h, std::weak_ptr<InsertUnit> u) : host (h), unit (std::move (u))
        {
            setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xff7fd1a8));
            setColour (juce::TextButton::textColourOnId, juce::Colour (0xff0f1012));
            setTooltip ("Key (sidechain): pick an aux bus for this plugin to listen to instead of its own track. Send the "
                        "drums to that bus and the bass ducks under them. Pull the bus fader down to keep the key out of the mix.");
            onClick = [this]
            {
                if (auto* r = rack()) host.keyMenu (*r).showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this));
            };
            sync();
            startTimerHz (4);
        }
        InsertRack* rack() const { auto p = unit.lock(); return p != nullptr && host.rackOf ? host.rackOf (p.get()) : nullptr; }
        void sync()
        {
            auto* r = rack();
            const auto t = r != nullptr ? host.keyText (*r) + (r->keyListen.load() ? "  (listen)" : "") : juce::String ("Key: off");
            if (t != getButtonText()) setButtonText (t);
            const bool on = r != nullptr && r->keyBus.load() >= 0;
            if (on != getToggleState()) setToggleState (on, juce::dontSendNotification);
        }
        void timerCallback() override { sync(); }
        InsertHost& host;
        std::weak_ptr<InsertUnit> unit;
    };

    struct WithBypass final : juce::Component
    {
        static constexpr int kBar = 28;
        WithBypass (std::unique_ptr<juce::Component> ed, std::weak_ptr<InsertUnit> u, std::function<void()> toggled, InsertHost* keys = nullptr)
            : editor (std::move (ed)), bypass (u, std::move (toggled)), autoGain ([u] { return u.lock(); })
        {
            addAndMakeVisible (bypass); addAndMakeVisible (autoGain); addAndMakeVisible (*editor);
            if (auto p = u.lock(); p != nullptr && keys != nullptr && p->takesKey())
            {
                key = std::make_unique<KeyButton> (*keys, u);
                addAndMakeVisible (*key);
            }
            fit();
        }
        void fit() { setSize (std::max (420, editor->getWidth()), editor->getHeight() + kBar); }
        void resized() override
        {
            auto r = getLocalBounds();
            auto bar = r.removeFromTop (kBar).reduced (5, 3);
            bypass.setBounds (bar.removeFromLeft (90));
            autoGain.setBounds (bar.removeFromRight (150));
            if (key != nullptr) key->setBounds (bar.removeFromRight (150).withTrimmedRight (6));
            editor->setTopLeftPosition (r.getX() + (r.getWidth() - editor->getWidth()) / 2, r.getY());
        }
        void childBoundsChanged (juce::Component* c) override { if (c == editor.get()) fit(); }   // a plugin that resizes itself
        void paint (juce::Graphics& g) override
        {
            g.fillAll (juce::Colour (0xff1b1d20));
            if (bypass.getToggleState())
            {
                g.setColour (juce::Colour (0xffd18a2c));
                g.setFont (juce::FontOptions (12.0f, juce::Font::bold));
                g.drawText ("BYPASSED", getLocalBounds().removeFromTop (kBar).withTrimmedLeft (104).withTrimmedRight (key != nullptr ? 310 : 160), juce::Justification::centredLeft);
            }
        }
        std::unique_ptr<juce::Component> editor;
        BypassButton bypass;
        AutoGainButton autoGain;
        std::unique_ptr<KeyButton> key;
    };

private:
    // the settings of a unit with no editor of its own (IR, utilities): its params() as knobs and switches
    struct Settings final : juce::Component
    {
        explicit Settings (InsertUnit& u)
        {
            setLookAndFeel (&graphite::look());
            const juce::Colour caps[] = { graphite::red, graphite::grey, graphite::blue, graphite::green };
            int i = 0;
            for (auto& p : u.params())
            {
                if (p.isSwitch)
                {
                    auto b = std::make_unique<juce::TextButton> (p.label);
                    b->setClickingTogglesState (true);
                    b->setToggleState (p.value->load() > 0.5f, juce::dontSendNotification);
                    b->onClick = [v = p.value, bp = b.get()] { *v = bp->getToggleState() ? 1.0f : 0.0f; };
                    addAndMakeVisible (*b);
                    switches.push_back (std::move (b));
                    continue;
                }
                auto k = std::make_unique<graphite::Knob> (*p.value, caps[i++ % 4], p.lo, p.hi, p.def, p.label, juce::String(), p.mid);
                if (p.text) k->textFn = p.text;
                addAndMakeVisible (*k);
                knobs.push_back (std::move (k));
                names.add (p.label);
            }
            setSize (std::max (200, 80 * (int) knobs.size() + 20), switches.empty() ? 110 : 140);
        }
        ~Settings() override { setLookAndFeel (nullptr); }

        void paint (juce::Graphics& g) override
        {
            g.fillAll (graphite::panel);
            g.setColour (graphite::text); g.setFont (juce::FontOptions (12.0f, juce::Font::bold));
            for (int i = 0; i < (int) knobs.size(); ++i)
                g.drawText (names[i], knobs[(size_t) i]->getBounds().translated (0, 52).withHeight (16), juce::Justification::centred);
        }
        void resized() override
        {
            auto r = getLocalBounds().reduced (10);
            if (! switches.empty())
            {
                auto row = r.removeFromBottom (24);
                const int sw = row.getWidth() / (int) switches.size();
                for (auto& b : switches) b->setBounds (row.removeFromLeft (sw).reduced (4, 0));
            }
            const int w = r.getWidth() / std::max (1, (int) knobs.size());
            for (auto& k : knobs) k->setBounds (r.removeFromLeft (w).removeFromTop (56).withSizeKeepingCentre (52, 52));
        }
        std::vector<std::unique_ptr<graphite::Knob>> knobs;
        std::vector<std::unique_ptr<juce::TextButton>> switches;
        juce::StringArray names;
    };

public:
    // plugin windows float above the console while the app is in front (and drop back when another app is)
    bool floatOnTop = true;
    void setFloatOnTop (bool b)
    {
        floatOnTop = b;
        for (auto& [k, w] : windows) { w->setAlwaysOnTop (b); if (! b) sinkWindow (*w); }
    }

    // When the app goes to the background, a window that stops floating would otherwise land on top of the window
    // the user just switched to (Windows puts a window that leaves "always on top" at the top of the rest), which
    // is how opening Explorer used to bring the plugin windows up over it. On Windows this puts it at the back.
    static void sinkWindow (juce::Component& w)
    {
       #if JUCE_WINDOWS
        using SetPos = int (__stdcall*) (void*, void*, int, int, int, int, unsigned int);
        static juce::DynamicLibrary user32 ("user32.dll");
        static auto setPos = (SetPos) user32.getFunction ("SetWindowPos");
        if (auto* peer = w.getPeer(); peer != nullptr && setPos != nullptr)
            setPos (peer->getNativeHandle(), (void*) 1 /* HWND_BOTTOM */, 0, 0, 0, 0, 0x0001 | 0x0002 | 0x0010 /* NOSIZE NOMOVE NOACTIVATE */);
       #else
        (void) w;
       #endif
    }

    void openWindow (const std::shared_ptr<InsertUnit>& unit)
    {
        auto* key = unit.get();
        if (auto it = windows.find (key); it != windows.end()) { it->second->toFront (true); return; }
        if (auto it = embedded.find (key); it != embedded.end()) dropEditors (key);   // one editor at a time

        auto content = std::make_unique<WithBypass> (makeEditor (*key), std::weak_ptr<InsertUnit> (unit), [this]
        {
            changed();   // the latency and the strips' plugin names follow
            for (auto& [k, win] : windows) if (win != nullptr) win->repaint();
        }, this);

        auto w = std::make_unique<Window> (unit->kind() + ": " + unit->name(), [this, key] { dropEditors (key); });
        w->setContentOwned (content.release(), true);
        w->setResizable (false, false);
        w->centreWithSize (w->getWidth(), w->getHeight());
        w->setAlwaysOnTop (floatOnTop);
        w->setVisible (true);
        w->toFront (true);   // never behind the console, where it looks as if nothing happened
        windows[key] = std::move (w);
        if (dynamic_cast<Vst3Unit*> (key) != nullptr) crashlog::step (unit->name() + ": window open");
    }
};
