#pragma once

// Main window: header (audio settings, latency, CPU), transport, the sections of Graphite E strips, the bus compressor and
// master, and the patchbay.
#include <juce_audio_utils/juce_audio_utils.h>
#include "Console.h"
#include "PatchbayView.h"
#include "StripView.h"
#include "RidgeCompView.h"
#include "PeriodCompViews.h"
#include "SessionSettings.h"
#include "ClickPanel.h"
#include "InsertHost.h"
#include "ReelView.h"
#include "MissingPlugins.h"
#include "MidiEditor.h"
#include "RackView.h"
#include "Session.h"
#include "Render.h"
#include "AudioImport.h"
#include "TrackClipboard.h"
#include "LevelMeter.h"
#include "ModuleFrame.h"
#include "MasterInsert.h"
#include "History.h"
#include "Automation.h"
#include "ConvertRate.h"
#include "Latency.h"
#include "UmbrellaView.h"
#include "Groove.h"
#include "Loupe.h"
#include "DarkTitle.h"
#include "WaveEditor.h"
#include "RenderTracksDialog.h"
#include "LunchboxView.h"
#include "PerfMonitor.h"
#include "BounceDialog.h"
#include "Link.h"
#include "SongClock.h"
#include "Welcome.h"
#include <thread>

// One section: its name (double-click to rename), + / - channel, remove, and its strips.
// the freeze items on a track's menu (channels, instrument tracks and aux buses)
namespace freezeui
{
    using Ref = Console::FreezeRef;
    inline void addItems (juce::PopupMenu& m, Console& c, Ref r, std::function<void (Ref)> freeze, std::function<void()> changed)
    {
        const bool frozen = FreezeRender::frozen (c, r);
        auto t = c.target (r);
        m.addSeparator();
        m.addItem (frozen ? "Freeze again (render it anew)" : "Freeze (render it to a file, its plugins stop using CPU)", [freeze, r] { if (freeze) freeze (r); });
        m.addItem ("Unfreeze (play it live)", frozen, false, [&c, r, changed] { FreezeRender::unfreeze (c, r); if (changed) changed(); });
        if (frozen) m.addItem ("Show the frozen file", [f = t.player->file] { f.revealToUser(); });
    }
    inline void markStrip (StripView& v, Console& c, Ref r)
    {
        if (! FreezeRender::frozen (c, r)) return;
        v.setTitleColour (juce::Colour (0xff7fd4ff));
        v.setTitleTooltip ("Frozen: plays " + c.target (r).player->file.getFileName() + " in place of its plugins. Click for its menu.");
    }
}

// the interface's inputs, for every track's input menu: names, which are turned on, and turning one on. Set by the app
// that has the interface; a linked app desk gets 16 from its host, named by number.
namespace deviceinputs
{
    inline std::function<juce::StringArray()>& names() { static std::function<juce::StringArray()> f; return f; }
    inline std::function<juce::BigInteger()>& active() { static std::function<juce::BigInteger()> f; return f; }
    inline std::function<void (int)>& enable() { static std::function<void (int)> f; return f; }
    inline juce::StringArray list()
    {
        auto n = names() ? names()() : juce::StringArray();
        if (n.isEmpty()) for (int i = 0; i < 16; ++i) n.add ("Input " + juce::String (i + 1));
        while (n.size() > Console::kDeviceInputs) n.remove (n.size() - 1);
        return n;
    }
    inline bool isOn (int i) { return ! active() || ! names() || names()().isEmpty() || active()()[i]; }   // no interface: nothing to turn on
    // "In 3" or "In 1+2", short enough for the strip
    inline juce::String shortText (std::pair<int, int> in)
    {
        if (in.first < 0) return "No in";
        return "In " + juce::String (in.first + 1) + (in.second >= 0 ? "+" + juce::String (in.second + 1) : juce::String());
    }
}

// for a strip's SENDS panel: the name of aux bus k (empty if there is none yet), and making the next bus
inline void wireSendsPanel (StripView& st, Console& c, juce::Component* owner, std::function<void()>* onChange,
                            std::function<juce::uint32*()> routeOf = {})
{
    if (routeOf)   // the assign keys: looked up each time, as tracks come and go
    {
        st.getRoute = [routeOf] { auto* r = routeOf(); return r != nullptr ? *r : 0u; };
        st.setRoute = [&c, routeOf] (juce::uint32 v)
        {
            auto* r = routeOf();
            if (r == nullptr) return;
            *r = v;
            c.rewireRoutes();
            c.commit();
        };
    }
    st.busName = [&c] (int k) -> juce::String
    {
        if (k < 0 || k >= (int) c.buses.size()) return {};
        return c.buses[(size_t) k].name.empty() ? "Aux " + juce::String (k + 1) : juce::String (c.buses[(size_t) k].name);
    };
    st.onAddBus = [&c, safe = juce::Component::SafePointer<juce::Component> (owner), onChange]
    {
        if (c.deck.isRolling()) return;
        if (c.addBus() && safe != nullptr && onChange != nullptr && *onChange) juce::MessageManager::callAsync (*onChange);
    };
}

class SectionView final : public juce::Component
{
public:
    static constexpr int kStripWidth = StripView::kWidth;
    std::function<void()> onChange;   // structure changed

    std::function<void (Console::FreezeRef)> onFreeze;

    SectionView (Console& c, InsertHost& h, int index) : console (c), host (h), section (index)
    {
        auto& s = console.sections[(size_t) section];
        name.setText (s.name, juce::dontSendNotification);
        name.setEditable (false, true);
        name.setColour (juce::Label::textColourId, juce::Colour (0xffe8ebef));
        name.setFont (juce::FontOptions (13.0f, juce::Font::bold));
        name.setTooltip ("Double-click to rename");
        name.onTextChange = [this] { console.renameSection (section, name.getText().toStdString()); if (onChange) onChange(); };
        addAndMakeVisible (name);

        add.setTooltip ("Add a channel to this section");
        add.onClick = [this] { if (! busy() && console.addChannels (section, 1)) changed(); };
        less.setTooltip ("Remove this section's last channel");
        less.onClick = [this] { if (busy()) return; forgetFrom ((int) strips.size() - 1); console.removeChannel (section); changed(); };
        close.setTooltip ("Remove this section and its channels");
        close.onClick = [this] { if (busy()) return; forgetFrom (0); console.removeSection (section); changed(); };
        for (auto* b : { &add, &less, &close }) addAndMakeVisible (*b);

        for (size_t k = 0; k < s.channels.size(); ++k)
        {
            auto& ch = s.channels[k];
            strips.push_back (std::make_unique<StripView> (juce::String ((int) k + 1), *ch.strip, *ch.rack, *ch.dsp, ch.tape.get(), ch.sends.get()));
            strips.back()->onInsert = [this] (InsertRack& r, int slot, juce::Component& anchor) { host.showMenu (r, slot, anchor); };
            strips.back()->onTrackMenu = [this, k] (juce::Component& anchor) { trackMenu ((int) k, anchor); };
            wireSendsPanel (*strips.back(), console, this, &onChange, [this, k]() -> juce::uint32*
            {
                if ((size_t) section >= console.sections.size() || k >= console.sections[(size_t) section].channels.size()) return nullptr;
                return &console.sections[(size_t) section].channels[k].route;
            });
            strips.back()->trackColour = [this, k]() -> juce::uint32
            {
                if ((size_t) section >= console.sections.size() || k >= console.sections[(size_t) section].channels.size()) return 0;
                return console.sections[(size_t) section].channels[k].tape->laneColour;
            };
            strips.back()->setTitleTooltip ("Click to copy this track's settings, paste them here, or freeze the track");
            strips.back()->setInput ([this, k] { return deviceinputs::shortText (console.inputsOf (firstChannel() + (int) k)); },
                                     [this, k] (juce::Component& anchor) { inputMenu ((int) k, anchor); });
            strips.back()->setScribble ([this, k]
            {
                if ((size_t) section >= console.sections.size() || k >= console.sections[(size_t) section].channels.size()) return juce::String();
                return juce::String (console.sections[(size_t) section].channels[k].label);
            },
            [this, k] (const juce::String& t) { console.deck.rename (false, firstChannel() + (int) k, t.toStdString()); });
            freezeui::markStrip (*strips.back(), console, { Console::FreezeRef::channel, firstChannel() + (int) k });
            strips.back()->setTitleTooltip ("Click here, or right-click anywhere on the strip, for this track's menu (duplicate, delete, copy, paste, freeze). Drag the number to move the strip along the console");
            strips.back()->onMove = [this, k] (int x, bool done) { moveStrip ((int) k, x, done); };
            addAndMakeVisible (*strips.back());
        }
    }

    int idealWidth() const { return std::max (150, kStripWidth * (int) strips.size()); }
    void tick() { for (auto& st : strips) st->tick(); }
    void refreshInserts() { for (auto& st : strips) st->refreshInserts(); }

    void paint (juce::Graphics& g) override
    {
        g.setColour (juce::Colour (0xff2e3238));
        g.fillRoundedRectangle (getLocalBounds().removeFromTop (26).toFloat(), 4);
    }

    void resized() override
    {
        auto r = getLocalBounds();
        auto head = r.removeFromTop (26).reduced (4, 3);
        close.setBounds (head.removeFromRight (22));
        less.setBounds (head.removeFromRight (22));
        add.setBounds (head.removeFromRight (22));
        name.setBounds (head);
        r.removeFromTop (4);
        stripTop = r.getY(); stripsLeft = r.getX();
        if ((size_t) section >= console.sections.size()) return;
        for (int k : console.sections[(size_t) section].shown())
            if (k < (int) strips.size() && k != dragging) strips[(size_t) k]->setBounds (r.getX(), r.getY(), kStripWidth, r.getHeight()), r.removeFromLeft (kStripWidth);
            else if (k == dragging) r.removeFromLeft (kStripWidth);
    }

private:
    Console& console;
    InsertHost& host;
    int section;
    int dragging = -1, stripTop = 0, stripsLeft = 0;

    // a strip dragged by its number: it follows the mouse, and the others make room where it would land
    void moveStrip (int k, int x, bool done)
    {
        if ((size_t) section >= console.sections.size() || k >= (int) strips.size()) return;
        auto& sec = console.sections[(size_t) section];
        const int n = (int) strips.size();
        const int to = std::clamp ((x - stripsLeft + kStripWidth / 2) / kStripWidth, 0, n - 1);
        if (! done)
        {
            dragging = k;
            sec.moveStrip (k, to);
            resized();
            strips[(size_t) k]->setTopLeftPosition (std::clamp (x, stripsLeft, stripsLeft + (n - 1) * kStripWidth), stripTop);
            return;
        }
        dragging = -1;
        sec.moveStrip (k, to);
        resized();
        if (onChange) onChange();
    }
    int firstChannel() const { int n = 0; for (int i = 0; i < section; ++i) n += (int) console.sections[(size_t) i].channels.size(); return n; }
    juce::Label name;
    juce::TextButton add { "+" }, less { "-" }, close { "x" };
    std::vector<std::unique_ptr<StripView>> strips;

    // the copied track settings, shared by every section
    static std::unique_ptr<juce::XmlElement>& clipboard() { static std::unique_ptr<juce::XmlElement> c; return c; }

    // every input of the interface for track k: one on its own, or two summed into the track
    void inputMenu (int k, juce::Component& anchor)
    {
        const int index = firstChannel() + k;
        const auto now = console.inputsOf (index);
        const auto names = deviceinputs::list();
        auto label = [&names] (int i)
        {
            return juce::String (i + 1) + "   " + names[i] + (deviceinputs::isOn (i) ? juce::String() : juce::String ("   (off: picking it turns it on)"));
        };
        juce::PopupMenu m, pairs, plus;
        m.addSectionHeader ("Track " + juce::String (index + 1) + " input");
        for (int i = 0; i < names.size(); ++i)
            m.addItem (label (i), true, now.first == i && now.second < 0, [this, index, i] { pickInput (index, i, -1); });
        for (int i = 0; i + 1 < names.size(); i += 2)
            pairs.addItem (juce::String (i + 1) + " + " + juce::String (i + 2) + "   " + names[i] + " + " + names[i + 1], true,
                           now.first == i && now.second == i + 1, [this, index, i] { pickInput (index, i, i + 1); });
        if (now.first >= 0)
            for (int i = 0; i < names.size(); ++i)
                if (i != now.first)
                    plus.addItem (label (i), true, now.second == i, [this, index, a = now.first, i] { pickInput (index, a, i); });
        m.addSeparator();
        m.addSubMenu ("A pair, summed into this track (stereo to mono)", pairs);
        m.addSubMenu ("Add a second input to In " + juce::String (now.first + 1), plus, now.first >= 0);
        m.addSeparator();
        m.addItem ("Its own number (In " + juce::String (index + 1) + ")", true, console.sections[(size_t) section].channels[(size_t) k].inA == -1 && console.sections[(size_t) section].channels[(size_t) k].inB < 0,
                   [this, index] { pickInput (index, -1, -1); });
        m.addItem ("No input", true, now.first < 0, [this, index] { pickInput (index, -2, -1); });
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&anchor));
    }

    void pickInput (int index, int a, int b)
    {
        for (int i : { a, b })
            if (i >= 0 && ! deviceinputs::isOn (i) && deviceinputs::enable()) deviceinputs::enable() (i);
        console.setInput (index, a, b);
        for (auto& st : strips) st->refreshInput();
        perf::monitor().event (0, "track " + juce::String (index + 1) + " input: " + deviceinputs::shortText (console.inputsOf (index)));
    }

    void trackMenu (int k, juce::Component& anchor)
    {
        using namespace trackcopy;
        const bool have = clipboard() != nullptr;
        juce::PopupMenu m;
        m.addSectionHeader ("Track " + juce::String (k + 1));
        m.addItem (1, "Copy settings");
        m.addSeparator();
        m.addItem (2, "Paste all", have);
        m.addItem (3, "Paste filters and input", have);
        m.addItem (4, "Paste dynamics", have);
        m.addItem (5, "Paste EQ and pan", have);
        m.addItem (6, "Paste inserts", have);
        m.addItem (7, "Paste sends", have);
        m.addItem (8, "Paste routing (cords from Track out)", have);
        m.addSeparator();
        m.addItem (9, "Paste all to every track in " + juce::String (console.sections[(size_t) section].name), have);
        m.addItem (10, "Paste all to every track", have);
        m.addSeparator();
        // Umberto, December 23: duplicate and add from the track's own menu, and one reset for the whole strip
        const juce::String where = console.sections[(size_t) section].name;
        // Umberto, December 26: right-click anywhere on a strip to duplicate it (its whole setup, next to it) or delete it
        m.addItem (11, "Duplicate track, with its recordings  (placed next to it)", console.room() > 0);
        m.addItem (12, "Duplicate track, settings only  (placed next to it)", console.room() > 0);
        m.addItem (15, "Delete this track  (Ctrl Z brings it back)");
        m.addSeparator();
        m.addItem (13, "Add a track  (at the end of " + where + ")", console.room() > 0);
        m.addItem (14, "Reset this strip to its defaults  (plugins and cords stay; Ctrl Z brings it back)");
        freezeui::addItems (m, console, { Console::FreezeRef::channel, firstChannel() + k }, onFreeze, [this] { changed(); });
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (anchor), [this, k] (int r)
        {
            if (r <= 0) return;
            auto& chans = console.sections[(size_t) section].channels;
            if (k >= (int) chans.size()) return;
            if (r == 1) { clipboard() = copy (console, chans[(size_t) k], host); return; }
            if (r == 11 || r == 12) { duplicate (k, r == 11); return; }
            if (r == 13) { if (! busy() && console.addChannels (section, 1)) changed(); return; }
            if (r == 14) { resetStrip (chans[(size_t) k]); changed(); return; }
            if (r == 15) { remove (k); return; }
            if (clipboard() == nullptr) return;
            const auto src = std::make_unique<juce::XmlElement> (*clipboard());   // the paste may rebuild this view
            static constexpr int parts[] = { 0, 0, all, filters, dynamics, eq, inserts, sends, routing, all, all };
            std::vector<Console::Channel*> targets;
            if (r == 9) for (auto& c : chans) targets.push_back (&c);
            else if (r == 10) targets = console.allChannels();
            else targets.push_back (&chans[(size_t) k]);
            juce::StringArray problems;
            for (auto* t : targets) problems.addArray (paste (console, *t, host, *src, parts[r]));
            problems.removeDuplicates (false);
            if (! problems.isEmpty())
                juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Paste", problems.joinIntoString ("\n"));
            changed();
        });
    }

    // a copy of track k at the end of its section: the strip, pan, fader, plugins, sends and cords, and if asked the
    // takes too (the same recordings, each with its own reader; the files are shared, never copied)
    void duplicate (int k, bool recordings)
    {
        if (busy()) return;
        auto& before = console.sections[(size_t) section].channels;
        if (k >= (int) before.size()) return;
        auto settings = trackcopy::copy (console, before[(size_t) k], host);
        const float fader = before[(size_t) k].dsp->faderDb.load(), trim = before[(size_t) k].dsp->trimDb.load();
        const bool mute = before[(size_t) k].dsp->mute.load();
        const auto label = before[(size_t) k].label;
        const int laneHeight = before[(size_t) k].tape->laneHeight;
        const auto laneColour = before[(size_t) k].tape->laneColour;
        std::vector<TapeDeck::TakePtr> takes;
        if (recordings) for (auto& t : before[(size_t) k].tape->takes->takes) if (auto c = console.deck.copyOf (*t, true); c->reader != nullptr) takes.push_back (c);
        if (! console.addChannels (section, 1)) return;
        auto& chans = console.sections[(size_t) section].channels;   // the list may have moved
        auto& ch = chans.back();
        auto problems = trackcopy::paste (console, ch, host, *settings, trackcopy::all);
        ch.dsp->faderDb = fader; ch.dsp->trimDb = trim; ch.dsp->mute = mute;
        ch.tape->laneHeight = laneHeight; ch.tape->laneColour = laneColour;
        if (! takes.empty())
        {
            auto list = std::make_shared<TakeList>();
            list->takes = std::move (takes);
            ch.tape->publish (list);
        }
        const int at = firstChannel() + (int) chans.size() - 1;
        {
            auto& sec = console.sections[(size_t) section];   // the copy stands just right of the track it came from
            const auto v = sec.shown();
            const auto it = std::find (v.begin(), v.end(), k);
            if (it != v.end()) sec.moveStrip ((int) chans.size() - 1, (int) (it - v.begin()) + 1);
        }
        console.deck.rename (false, at, (label.empty() ? console.sections[(size_t) section].name + " " + std::to_string (k + 1) : label) + " copy");
        if (! problems.isEmpty())
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Duplicate track", problems.joinIntoString ("\n"));
        changed();
    }

    // deletes track k: its strip, plugins, cords and takes (an undo brings them all back)
    void remove (int k)
    {
        if (busy()) return;
        auto& chans = console.sections[(size_t) section].channels;
        if (k < 0 || k >= (int) chans.size()) return;
        host.forget (*chans[(size_t) k].rack);
        console.removeChannelAt (section, k);
        changed();
    }

    // every control of the strip as a new one of the same desk has it, pan in the middle, the fader and trim at 0 dB,
    // mute off and the sends down; the plugins and the cords stay
    void resetStrip (Console::Channel& ch)
    {
        mdaw::GraphiteStrip fresh;
        fresh.model = ch.strip->model.load();
        juce::XmlElement x ("TrackSettings");
        fresh.visit (session::Writer { *x.createNewChildElement ("Strip") });
        x.setAttribute ("pan", 0.0);
        auto* sx = x.createNewChildElement ("Sends");
        for (int i = 0; i < mdaw::SendNode::kSends; ++i) { sx->setAttribute ("level" + juce::String (i + 1), -90.0); sx->setAttribute ("pre" + juce::String (i + 1), false); }
        trackcopy::paste (console, ch, host, x, trackcopy::filters | trackcopy::dynamics | trackcopy::eq | trackcopy::sends);
        ch.dsp->faderDb = 0.0f; ch.dsp->trimDb = 0.0f; ch.dsp->mute = false; ch.dsp->solo = false;
        console.recountSolos();
    }

    void forgetFrom (int first)
    {
        auto& chans = console.sections[(size_t) section].channels;
        for (int k = std::max (0, first); k < (int) chans.size(); ++k) host.forget (*chans[(size_t) k].rack);
    }

    void changed() { if (onChange) juce::MessageManager::callAsync ([cb = onChange] { cb(); }); }

    // channels are not added or removed while the tape rolls
    bool busy() const
    {
        if (! console.deck.isRolling()) return false;
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Sections", "Stop the tape before adding or removing channels.");
        return true;
    }
};

// Instrument tracks: each strip's source is a VST3 instrument played from MIDI. Click the name at the top of a strip to
// load an instrument, open its window, or stop it taking notes from the keyboard.
class InstrumentSectionView final : public juce::Component
{
public:
    std::function<void()> onChange;

    std::function<void (Console::FreezeRef)> onFreeze;
    std::function<void (int)> onRenderTracks;   // "Render to new tracks..." for instrument k

    InstrumentSectionView (Console& c, InsertHost& h) : console (c), host (h)
    {
        title.setText ("Instruments", juce::dontSendNotification);
        title.setColour (juce::Label::textColourId, juce::Colour (0xff8fd6a0));
        title.setFont (juce::FontOptions (13.0f, juce::Font::bold));
        addAndMakeVisible (title);
        add.setTooltip ("Add an instrument track");
        add.onClick = [this] { if (console.addInstrument()) changed(); };
        less.setTooltip ("Remove the last instrument track");
        less.onClick = [this]
        {
            if (console.instruments.empty()) return;
            auto& t = console.instruments.back();
            host.forget (*t.src); host.forget (*t.rack);
            console.removeInstrument ((int) console.instruments.size() - 1);
            changed();
        };
        for (auto* b : { &add, &less }) addAndMakeVisible (*b);
        for (size_t k = 0; k < console.instruments.size(); ++k)
        {
            auto& t = console.instruments[k];
            auto unit = t.src->unit();
            const auto label = unit != nullptr ? unit->name().substring (0, 9) : "Inst " + juce::String ((int) k + 1);
            strips.push_back (std::make_unique<StripView> (label, *t.strip, *t.rack, *t.dsp, nullptr, t.sends.get()));
            strips.back()->onInsert = [this] (InsertRack& r, int slot, juce::Component& anchor) { host.showMenu (r, slot, anchor); };
            wireSendsPanel (*strips.back(), console, this, &onChange, [this, k]() -> juce::uint32*
            {
                return k < console.instruments.size() ? &console.instruments[k].route : nullptr;
            });
            strips.back()->trackColour = [this, k]() -> juce::uint32
            {
                return k < console.instruments.size() ? console.instruments[k].src->midi.laneColour : 0;
            };
            strips.back()->onTrackMenu = [this, k] (juce::Component& anchor)
            {
                host.showInstrumentMenu (*console.instruments[k].src, anchor, [this, k] (juce::PopupMenu& m)
                {
                    freezeui::addItems (m, console, { Console::FreezeRef::instrument, (int) k }, onFreeze, [this] { changed(); });
                    m.addItem ("Render to new tracks (stereo or mono, one per output)...", console.instruments[k].src->unit() != nullptr, false,
                               [this, k] { if (onRenderTracks) onRenderTracks ((int) k); });
                    m.addSeparator();
                    const bool room = (int) console.instruments.size() < Console::kMaxInstruments;
                    m.addItem ("Duplicate track, with its MIDI", room, false, [this, k] { duplicate ((int) k, true); });
                    m.addItem ("Duplicate track, settings only", room, false, [this, k] { duplicate ((int) k, false); });
                    m.addItem ("Delete this track  (Ctrl Z brings it back)", [this, k] { remove ((int) k); });
                });
            };
            strips.back()->setArm (t.src->midi.armed, "Record-arm: Rec records what you play onto this track's lane in the reel");
            strips.back()->setTitleColour (unit == nullptr ? juce::Colour (0xff8e959c) : t.src->listening.load() ? juce::Colour (0xff8fd6a0) : juce::Colour (0xffe8ebef));
            strips.back()->setTitleTooltip (unit == nullptr ? juce::String ("Click to load a VST3 instrument")
                                                            : unit->name() + (t.src->listening.load() ? " (playing from the keyboard)" : " (not taking notes)") + ". Click for its menu.");
            strips.back()->setScribble ([this, k] { return k < console.instruments.size() ? juce::String (console.instruments[k].name) : juce::String(); },
                                        [this, k] (const juce::String& t) { console.deck.rename (true, (int) k, t.toStdString()); });
            freezeui::markStrip (*strips.back(), console, { Console::FreezeRef::instrument, (int) k });
            addAndMakeVisible (*strips.back());
        }
    }

    int idealWidth() const { return std::max (130, StripView::kWidth * (int) strips.size()); }
    void tick() { for (auto& st : strips) st->tick(); }
    void refreshInserts() { for (auto& st : strips) st->refreshInserts(); }

    void paint (juce::Graphics& g) override
    {
        g.setColour (juce::Colour (0xff27362b));
        g.fillRoundedRectangle (getLocalBounds().removeFromTop (26).toFloat(), 4);
    }

    void resized() override
    {
        auto r = getLocalBounds();
        auto head = r.removeFromTop (26).reduced (4, 3);
        less.setBounds (head.removeFromRight (22));
        add.setBounds (head.removeFromRight (22));
        title.setBounds (head);
        r.removeFromTop (4);
        for (auto& st : strips) st->setBounds (r.removeFromLeft (StripView::kWidth));
    }

private:
    Console& console;
    InsertHost& host;
    juce::Label title;
    juce::TextButton add { "+" }, less { "-" };
    std::vector<std::unique_ptr<StripView>> strips;

    void changed() { if (onChange) juce::MessageManager::callAsync ([cb = onChange] { cb(); }); }

    // a copy of instrument track k at the end: the same instrument with its sound, the strip, fader, inserts and
    // sends, and if asked its MIDI clips
    void duplicate (int k, bool midi)
    {
        if (k < 0 || k >= (int) console.instruments.size()) return;
        using namespace session;
        juce::XmlElement x ("Instrument");
        std::shared_ptr<juce::XmlElement> plugin;
        {
            auto& t = console.instruments[(size_t) k];
            if (auto u = t.src->unit()) plugin = host.saveUnit (*u, juce::File());
            t.strip->visit (Writer { *x.createNewChildElement ("Strip") });
            writeFader (t, x);
            saveInserts (*t.rack, host, juce::File(), x);
            writeSends (t, x);
            if (midi) for (auto& clip : t.src->midi.list().clips) midixml::save (*clip, x);
            x.setAttribute ("name", juce::String (t.name) + " copy");
            x.setAttribute ("listening", t.src->listening.load());
            x.setAttribute ("laneHeight", t.src->midi.laneHeight);
            x.setAttribute ("laneColour", (int) t.src->midi.laneColour);
        }
        if (! console.addInstrument (x.getStringAttribute ("name").toStdString())) return;
        auto& t = console.instruments.back();
        juce::StringArray problems;
        if (plugin != nullptr)
        {
            juce::String e;
            if (auto u = host.makeVst3 (*plugin, t.src->sampleRate(), t.src->blockSize(), e)) t.src->setUnit (u);
            else problems.add (e);
        }
        t.src->listening = x.getBoolAttribute ("listening", true);
        t.src->midi.laneHeight = x.getIntAttribute ("laneHeight");
        t.src->midi.laneColour = (juce::uint32) x.getIntAttribute ("laneColour");
        readStrip (t, x);
        readFader (t, x);
        restoreInserts (*t.rack, host, juce::File(), x, problems);
        readSends (t, x);
        if (midi)
        {
            auto clips = std::make_shared<ClipList>();
            for (auto* cx : x.getChildWithTagNameIterator ("Clip")) clips->clips.push_back (midixml::load (*cx));
            t.src->midi.publish (clips);
        }
        if (! problems.isEmpty())
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Duplicate track", problems.joinIntoString ("\n"));
        changed();
    }

    void remove (int k)
    {
        if (k < 0 || k >= (int) console.instruments.size()) return;
        auto& t = console.instruments[(size_t) k];
        host.forget (*t.src); host.forget (*t.rack);
        console.removeInstrument (k);
        changed();
    }
};

// The aux buses: each sums the matching AUX send of every channel, runs it through a Graphite E strip with inserts,
// and feeds the mix. + adds a bus, - removes the last one.
class BusSectionView final : public juce::Component
{
public:
    std::function<void()> onChange;

    BusSectionView (Console& c, InsertHost& h) : console (c), host (h)
    {
        title.setText ("Aux buses", juce::dontSendNotification);
        title.setColour (juce::Label::textColourId, juce::Colour (0xffe8d27a));
        title.setFont (juce::FontOptions (13.0f, juce::Font::bold));
        addAndMakeVisible (title);
        add.setTooltip ("Add an aux bus (fed by the matching AUX send on every channel)");
        add.onClick = [this] { if (! busy() && console.addBus()) changed(); };
        less.setTooltip ("Remove the last aux bus");
        less.onClick = [this]
        {
            if (busy() || console.buses.empty()) return;
            host.forget (*console.buses.back().rack);
            console.removeBus ((int) console.buses.size() - 1);
            changed();
        };
        for (auto* b : { &add, &less }) addAndMakeVisible (*b);
        for (size_t k = 0; k < console.buses.size(); ++k)
        {
            auto& b = console.buses[k];
            strips.push_back (std::make_unique<StripView> ("Aux " + juce::String ((int) k + 1), *b.strip, *b.rack, *b.dsp, nullptr, nullptr));
            strips.back()->onInsert = [this] (InsertRack& r, int slot, juce::Component& anchor) { host.showMenu (r, slot, anchor); };
            strips.back()->onTrackMenu = [this, k] (juce::Component& anchor) { busMenu ((int) k, anchor); };
            if (b.freeze->frozen())
            {
                strips.back()->setTitleColour (juce::Colour (0xff7fd4ff));
                strips.back()->setTitleTooltip ("Frozen: plays " + b.freeze->file.getFileName() + ". Click to unfreeze.");
            }
            else strips.back()->setTitleTooltip ("Click to freeze (render) this bus");
            // the masking tape: the bus's name (blank tape while it has its plain "Aux n"); saved with the session
            strips.back()->setScribble ([this, k]
            {
                if (k >= console.buses.size()) return juce::String();
                const juce::String n (console.buses[k].name);
                return n == "Aux " + juce::String ((int) k + 1) ? juce::String() : n;
            },
            [this, k] (const juce::String& t)
            {
                if (k >= console.buses.size()) return;
                const auto name = t.trim();
                console.buses[k].name = (name.isEmpty() ? "Aux " + juce::String ((int) k + 1) : name).toStdString();
            });
            addAndMakeVisible (*strips.back());
        }
    }

    int idealWidth() const { return std::max (130, StripView::kWidth * (int) strips.size()); }
    void tick() { for (auto& st : strips) st->tick(); }
    void refreshInserts() { for (auto& st : strips) st->refreshInserts(); }

    void paint (juce::Graphics& g) override
    {
        g.setColour (juce::Colour (0xff3a3628));
        g.fillRoundedRectangle (getLocalBounds().removeFromTop (26).toFloat(), 4);
    }

    void resized() override
    {
        auto r = getLocalBounds();
        auto head = r.removeFromTop (26).reduced (4, 3);
        less.setBounds (head.removeFromRight (22));
        add.setBounds (head.removeFromRight (22));
        title.setBounds (head);
        r.removeFromTop (4);
        for (auto& st : strips) st->setBounds (r.removeFromLeft (StripView::kWidth));
    }

private:
    Console& console;
    InsertHost& host;
    juce::Label title;
    juce::TextButton add { "+" }, less { "-" };
    std::vector<std::unique_ptr<StripView>> strips;

    void busMenu (int k, juce::Component& anchor)
    {
        auto& b = console.buses[(size_t) k];
        const bool frozen = b.freeze->frozen();
        juce::PopupMenu m;
        m.addSectionHeader ("Aux " + juce::String (k + 1) + (frozen ? " (frozen)" : ""));
        m.addItem (1, frozen ? "Freeze again (render the bus anew)" : "Freeze (render the bus to a file)");
        m.addItem (2, "Unfreeze (play the bus live)", frozen);
        m.addItem (3, "Show the frozen file", frozen);
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (anchor), [this, k] (int r)
        {
            if (r == 1 && ! busy() && onFreeze) onFreeze ({ Console::FreezeRef::bus, k });
            if (r == 2) { BusRender::unfreeze (console, k); changed(); }
            if (r == 3) console.buses[(size_t) k].freeze->file.revealToUser();
        });
    }

public:
    std::function<void (Console::FreezeRef)> onFreeze;

private:
    void changed() { if (onChange) juce::MessageManager::callAsync ([cb = onChange] { cb(); }); }
    bool busy() const
    {
        if (! console.deck.isRolling()) return false;
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Aux buses", "Stop the tape before adding or removing buses.");
        return true;
    }
};

// All sections side by side (scrolls sideways when the console is wider than the window).
class FrameView final : public juce::Component
{
public:
    std::function<void()> onChange;
    std::function<void (Console::FreezeRef)> onFreeze;
    std::function<void (int)> onRenderTracks;
    FrameView (Console& c, InsertHost& h) : console (c), host (h) { rebuild(); }

    void rebuild()
    {
        sections.clear();
        for (int i = 0; i < (int) console.sections.size(); ++i)
        {
            sections.push_back (std::make_unique<SectionView> (console, host, i));
            sections.back()->onChange = [this] { if (onChange) onChange(); };
            sections.back()->onFreeze = [this] (Console::FreezeRef r) { if (onFreeze) onFreeze (r); };
            addAndMakeVisible (*sections.back());
        }
        instrumentsView = std::make_unique<InstrumentSectionView> (console, host);
        instrumentsView->onChange = [this] { if (onChange) onChange(); };
        instrumentsView->onFreeze = [this] (Console::FreezeRef r) { if (onFreeze) onFreeze (r); };
        instrumentsView->onRenderTracks = [this] (int k) { if (onRenderTracks) onRenderTracks (k); };
        addAndMakeVisible (*instrumentsView);
        auxes = std::make_unique<BusSectionView> (console, host);
        auxes->onChange = [this] { if (onChange) onChange(); };
        auxes->onFreeze = [this] (Console::FreezeRef r) { if (onFreeze) onFreeze (r); };
        addAndMakeVisible (*auxes);
        int w = 8;
        for (auto& s : sections) w += s->idealWidth() + 12;
        w += instrumentsView->idealWidth() + 12;
        w += auxes->idealWidth() + 12;
        setSize (std::max (w, 200), std::max (getHeight(), StripView::kIdealHeight));
        resized();
    }

    void tick() { for (auto& s : sections) s->tick(); if (instrumentsView) instrumentsView->tick(); if (auxes) auxes->tick(); }
    void refreshInserts() { for (auto& s : sections) s->refreshInserts(); if (instrumentsView) instrumentsView->refreshInserts(); if (auxes) auxes->refreshInserts(); }

    void resized() override
    {
        auto r = getLocalBounds().reduced (8, 4);
        for (auto& s : sections) { s->setBounds (r.removeFromLeft (s->idealWidth())); r.removeFromLeft (12); }
        if (instrumentsView) { instrumentsView->setBounds (r.removeFromLeft (instrumentsView->idealWidth())); r.removeFromLeft (12); }
        if (auxes) auxes->setBounds (r.removeFromLeft (auxes->idealWidth()));
    }

private:
    Console& console;
    InsertHost& host;
    std::vector<std::unique_ptr<SectionView>> sections;
    std::unique_ptr<InstrumentSectionView> instrumentsView;
    std::unique_ptr<BusSectionView> auxes;
};

class MainComponent final : public juce::Component, private juce::AudioIODeviceCallback, private juce::Timer,
                            private juce::MidiInputCallback, private juce::MidiKeyboardState::Listener
{
public:
    // hostApp: this is a desk window of that app (A); appSlot: this copy of the app is linked desk n (B)
    explicit MainComponent (MainComponent* hostApp = nullptr, int appSlot = -1) : linkHost (hostApp), linkSlot (appSlot)
    {
        auto& deck = console.deck;
        initDeskSlots();
        rtz.setTooltip ("Return to zero. Lit: the tape also returns to zero by itself on Stop (Transport menu turns it on or off)");
        rtz.setClickingTogglesState (false);
        rtz.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xff5a6b7d));
        rtz.setToggleState (autoReturn, juce::dontSendNotification);            rtz.onClick = [this] { tapeCommand (desklink::toZero); };
        rew.setTooltip ("Back 5 seconds");            rew.onClick = [&deck] { deck.nudge (-5.0); };
        ffw.setTooltip ("Forward 5 seconds");         ffw.onClick = [&deck] { deck.nudge (5.0); };
        stopB.setTooltip ("Stop (Space)");            stopB.onClick = [this] { tapeCommand (desklink::stop); };
        playB.setTooltip ("Play (Space)");            playB.onClick = [this] { tapeCommand (desklink::play); };
        recB.setTooltip ("Record the armed tracks. Press while playing to punch in.");
        recB.onClick = [this] { tapeCommand (desklink::record); };
        loopB.setClickingTogglesState (true);
        loopB.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xff9a7f22));
        loopB.setTooltip ("Loop: play the loop / render area over and over (set it in the reel's top bar; L)");
        loopB.onClick = [this] { setLoop (loopB.getToggleState()); };
        addAndMakeVisible (loopB);

        // punch in / out: the points are set on the reel's punch bar; a punch waits for Keep or Discard
        punchB.setClickingTogglesState (true);
        punchB.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xffb0392f));
        punchB.setTooltip ("Punch in / out: Rec records only between the punch points on the reel's punch bar (right-click for pre-roll, post-roll and crossfades)");
        punchB.onClick = [this] { setPunch (punchB.getToggleState()); };
        punchB.onMenu = [this] { punchMenu(); };
        addAndMakeVisible (punchB);
        // console automation
        automB.setClickingTogglesState (true);
        automB.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xffc8902a));
        automB.setColour (juce::TextButton::textColourOnId, juce::Colours::black);
        automB.setTooltip ("Automation: on, every control you move while the song plays is recorded and played back. Rest here (or right-click) for its setup");
        autoB.onClick = [this]
        {
            automator.armed = automB.getToggleState();
            if (automator.armed && ! autoInfoSeen) showAutoSetup();   // the first time, what it does
            saveAutoPrefs();
        };
        automB.onSetup = [this] { showAutoSetup(); };
        addAndMakeVisible (automB);
        loadAutoPrefs();
        automator.onPassEnd = [this] (bool wrote)
        {
            if (wrote) history.flush();   // the pass is one undo step
            else history.adopt();          // only played back: nothing to undo
        };
        // where the input is monitored: through the DAW (the REC and DIR keys on each strip) or on the interface
        monB.setClickingTogglesState (true);
        monB.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xff2f6fb0));
        monB.setTooltip ("HW Mon: you monitor on the audio interface (its own direct monitor or monitor mix knob, under 1 ms). "
                         "The DAW then passes no input at all, so you don't hear yourself twice; armed tracks still record. "
                         "Off: you hear an input through the DAW when its track is armed (REC) or on DIR.");
        monB.setToggleState (loadInterfaceMonitor(), juce::dontSendNotification);
        console.deck.transport.interfaceMonitor = monB.getToggleState();
        monB.onClick = [this]
        {
            const bool on = monB.getToggleState();
            console.deck.transport.interfaceMonitor = on;
            monitorFile().getParentDirectory().createDirectory();
            monitorFile().replaceWithText (on ? "interface" : "daw");
            flash (on ? "Monitoring on the interface: the DAW passes no input (armed tracks still record)"
                      : "Monitoring through the DAW: armed (REC) and DIR inputs are heard");
        };
        addAndMakeVisible (monB);
        keepB.setColour (juce::TextButton::buttonColourId, juce::Colour (0xff3f8f5a));
        keepB.setTooltip ("Keep the punch: it becomes part of the track (Ctrl Z still takes it back)");
        keepB.onClick = [this] { console.deck.keepPunch(); flash ("Punch kept"); updateTransport(); resized(); };
        discardB.setColour (juce::TextButton::buttonColourId, juce::Colour (0xff7a2a24));
        discardB.setTooltip ("Discard the punch: the track is exactly as it was before it");
        discardB.onClick = [this] { console.deck.discardPunch(); flash ("Punch discarded: the track is as it was"); updateTransport(); resized(); };
        compareB.setClickingTogglesState (true);
        compareB.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xff9a7f22));
        compareB.setTooltip ("Compare: hear the old part in place of the punch (press again for the punch)");
        compareB.onClick = [this] { console.deck.comparePunch (compareB.getToggleState()); updateTransport(); };
        for (auto* b : { &keepB, &discardB, &compareB }) addChildComponent (*b);
        bounceB.setTooltip ("Bounce the mix to WAV, AIFF, FLAC or MP3: the loop / render area or the whole song");
        bounceB.onClick = [this] { bounceMenu(); };
        addAndMakeVisible (bounceB);
        folderB.setTooltip ("Open the session's folders: the recorded takes, the bounced mixes, or the whole session");
        folderB.onClick = [this] { folderMenu(); };
        bayB.setClickingTogglesState (true);
        bayB.setToggleState (true, juce::dontSendNotification);
        bayB.setTooltip ("Show or hide the patchbay (hiding it gives the strips more room)");
        bayB.onClick = [this] { bayViewport.setVisible (bayB.getToggleState()); resized(); };
        saveB.setTooltip ("Save the session (Ctrl S): strips, inserts, patchbay and every take");
        saveB.onClick = [this] { saveSession(); };
        saveAsB.setTooltip ("Save the session as a new one (Ctrl Shift S): a new folder with copies of its takes, renders and assets; you carry on in the new one");
        saveAsB.onClick = [this] { saveSessionAs(); };
        addAndMakeVisible (saveAsB);
        autoB.setTooltip ("Auto save: saves the session on its own every few minutes (never while recording; it saves right after you stop)");
        autoB.onClick = [this] { autoSaveMenu(); };
        addAndMakeVisible (autoB);
        setAutoSave (loadAutoSave());
        fileB.setTooltip ("File: new project, open, open recent, save, save as, session settings, bounce, exit");
        fileB.onClick = [this] { fileMenu(); };
        menuB.setTooltip ("The main menu: everything in one place, in branches (File, Edit, Transport, Tracks, Mix, Windows, Setup, Help)");
        menuB.onClick = [this] { mainMenu(); };
        addAndMakeVisible (menuB);
        addAndMakeVisible (fileB);
        openB.setTooltip ("Open a saved session (Ctrl O)");
        openB.onClick = [this] { openSession(); };
        for (auto* b : { &saveB, &openB }) addAndMakeVisible (*b);
        reelB.setTooltip ("The reel: every take on a timeline, to move, trim, split and fade. Docked under the console; Detach on its frame for a window of its own");
        reelB.onClick = [this] { toggleModule (reelModule); };
        keysB.setTooltip ("On-screen keys: play the instrument tracks without a MIDI keyboard (the computer keys A to K work too)");
        keysB.onClick = [this] { showKeys(); };
        addAndMakeVisible (keysB);
        clickB.setTooltip ("The click track, lit while it is on. Click: on lit, it turns off; off, it turns on and opens its settings "
                           "(when it plays, its sound, accents, subdivisions and count-in). Right-click: the settings, without switching it. "
                           "It is only on the monitors, never in a bounce.");
        // Umberto, December 26: one press turns the click off, no window; the next turns it on and opens the window
        clickB.onClick = [this]
        {
            if (juce::ModifierKeys::currentModifiers.isPopupMenu()) { showClick(); return; }
            auto& when = console.click.when;
            if (when.load() != mdaw::Metronome::off) { clickWas = when.load(); when = mdaw::Metronome::off; clickWindow.deleteAndZero(); }
            else { when = clickWas; showClick(); }
            updateTransport();
        };
        addAndMakeVisible (clickB);
        floatB.setTooltip ("Float the transport: it moves to a small window that stays on top, for working in the reel, the rack or a plugin");
        floatB.onClick = [this] { if (transportFloating()) dockTransport(); else showFloatingTransport(); };
        addAndMakeVisible (floatB);
        rackB.setTooltip ("The outboard rack. Docked beside the console; Detach on its frame for a window of its own");
        rackB.onClick = [this] { toggleModule (rackModule); };
        consoleB.setTooltip ("The console. Docked in its place; Detach on its desk for a window of its own (a second screen), Hide to give the other modules its room");
        consoleB.onClick = [this] { toggleModule (consoleModule); };
        fiveB.setClickingTogglesState (true);
        fiveB.setToggleState (true, juce::dontSendNotification);
        fiveB.setTooltip ("Show or hide the 500-series lunchbox");
        fiveB.onClick = [this] { lunchbox->setVisible (fiveB.getToggleState()); resized(); saveLayout(); };
        if (kWith500) addAndMakeVisible (fiveB);
        lunchbox = std::make_unique<LunchboxView> (console, inserts);
        addAndMakeVisible (*lunchbox);
        for (auto* b : { &rtz, &rew, &ffw, &stopB, &playB, &recB, &folderB, &bayB, &reelB, &rackB, &consoleB }) addAndMakeVisible (*b);
        for (auto* l : { static_cast<juce::Label*> (&tempo), &meter })
        {
            l->setEditable (false, true);
            l->setJustificationType (juce::Justification::centred);
            l->setFont (juce::FontOptions (15.0f, juce::Font::bold));
            l->setColour (juce::Label::textColourId, juce::Colour (0xffe8ebef));
            l->setColour (juce::Label::outlineColourId, juce::Colour (0xff3a3f45));
            addAndMakeVisible (*l);
        }
        tempo.setTooltip ("Tempo for plugins that follow the host (drum machines, synced delays). Drag up or down to change it (Shift for fine steps), or double-click to type it.");
        tempo.setMouseCursor (juce::MouseCursor::UpDownResizeCursor);
        tempo.onDrag = [this] (double v) { HostPlayHead::get().bpm = v; showTempo(); };
        tapB.setTooltip ("Tap tempo: click in time with the music, four or more taps, and the tempo follows");
        tapB.onClick = [this] { tapTempo(); };
        tapB.setTriggeredOnMouseDown (true);   // the tap counts when the button goes down, not when it comes up
        addAndMakeVisible (tapB);
        meter.setTooltip ("Time signature. Double-click to type it, for example 3/4 or 6/8.");
        tempo.onTextChange = [this]
        {
            const double v = tempo.getText().retainCharacters ("0123456789.").getDoubleValue();
            if (v >= 20.0 && v <= 400.0) HostPlayHead::get().bpm = v;
            showTempo();
        };
        meter.onTextChange = [this]
        {
            const auto t = meter.getText();
            const int n = t.upToFirstOccurrenceOf ("/", false, false).getIntValue(), d = t.fromFirstOccurrenceOf ("/", false, false).getIntValue();
            if (n >= 1 && n <= 32 && (d == 1 || d == 2 || d == 4 || d == 8 || d == 16 || d == 32))
            {
                HostPlayHead::get().numerator = n;
                HostPlayHead::get().denominator = d;
            }
            showTempo();
        };
        showTempo();
        clock.setFont (juce::FontOptions (20.0f, juce::Font::bold));
        clock.setColour (juce::Label::textColourId, juce::Colour (0xffe8ebef));
        clock.setJustificationType (juce::Justification::centred);
        addChildComponent (clock);   // the floating transport copies its text; the song clock shows it here
        songClock.setTooltip ("Song clock: bar, beat and tick, the time and the song's length. Click the small reading on the right to swap which one is large; click the rest for the big clock.");
        songClock.onClick = [this] { showBigClock(); };
        songClock.onSwap = [this] (bool t) { setClockTimeLarge (t); };
        songClock.setTimeLarge (loadClockTimeLarge());
        addAndMakeVisible (songClock);
        setWantsKeyboardFocus (true);

        inserts.instrumentFor = [this] (const InsertRack& r) -> InstrumentNode*
        {
            for (auto& t : console.instruments) if (t.rack.get() == &r) return t.src.get();
            return nullptr;
        };
        inserts.keyBusNames = [this]
        {
            juce::StringArray v;
            for (size_t b = 0; b < console.buses.size(); ++b)
            {
                const juce::String n (console.buses[b].name);
                const juce::String plain ("Aux " + juce::String ((int) b + 1));
                v.add (n.isEmpty() || n == plain ? plain : plain + " (" + n + ")");
            }
            return v;
        };
        inserts.setKey = [this] (InsertRack& r, int bus) { return console.setKey (r, bus); };
        inserts.rackOf = [this] (const InsertUnit* u) -> InsertRack*
        {
            for (auto& k : console.keyableRacks())
                for (auto& slot : k.rack->units()) if (slot.get() == u) return k.rack;
            return nullptr;
        };
        inserts.onChanged = [this] { juce::MessageManager::callAsync ([sp = juce::Component::SafePointer<MainComponent> (this)] { if (sp) sp->structureChanged(); }); };
        frame = std::make_unique<FrameView> (console, inserts);
        frame->onChange = [this] { structureChanged(); };
        frame->onFreeze = [this] (Console::FreezeRef r) { freezeTrack (r); };
        frame->onRenderTracks = [this] (int k) { askRenderTracks (k); };
        frameViewport.setViewedComponent (frame.get(), false);
        frameViewport.setScrollBarsShown (true, true);
        deskHolder.addAndMakeVisible (frameViewport);
        deskHolder.onResize = [this] { frameViewport.setBounds (deskHolder.getLocalBounds().reduced (0, 4)); sizeFrame(); };

        masterFader.setLookAndFeel (&graphite::look());   // the console's white ridged fader cap and scale
        masterFader.setSliderStyle (juce::Slider::LinearVertical);
        masterFader.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 50, 16);
        masterFader.setRange (-90.0, 10.0, 0.1); masterFader.setSkewFactorFromMidPoint (-12.0);
        masterFader.setValue (0.0); masterFader.setDoubleClickReturnValue (true, 0.0);
        masterFader.onValueChange = [this] { console.master->faderDb = (float) masterFader.getValue(); };
        mainPanel.addAndMakeVisible (masterFader);
        monoB.setClickingTogglesState (true);
        monoB.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xfff2cf4a));
        monoB.setColour (juce::TextButton::textColourOnId, juce::Colours::black);
        monoB.setTooltip ("Mono check: hear the mix summed to mono (L + R) / 2. For listening only, bounces stay stereo. The bar beside it: how alike L and R are (+1 the same, 0 unrelated, below 0 cancelling in mono)");
        monoB.onClick = [this] { monoOn = monoB.getToggleState(); };
        corrMeter.setTooltip ("Correlation: +1 the same in both sides (mono), 0 unrelated, below 0 parts cancel when summed to mono");
        mainPanel.addAndMakeVisible (monoB);
        mainPanel.addAndMakeVisible (corrMeter);
        mainMeter = std::make_unique<MainOutMeter> (*console.master);
        mainPanel.addAndMakeVisible (*mainMeter);
        safetyLamp = std::make_unique<SafetyLamp> (*console.safety);
        mainPanel.addAndMakeVisible (*safetyLamp);
        mixTapeB.setTooltip ("Mixdown tape: print the whole mix to a two-track (or any machine) after the master fader, the second tape stage. Bounces go through it");
        mixTapeB.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xff8a5a2b));
        mixTapeB.onClick = [this] { mixTapeMenu(); };
        mainPanel.addAndMakeVisible (mixTapeB);
        refreshMixTape();
        busComp = std::make_unique<MainComp> (mainCompEngine());
        busComp->onPopOut = [this] { showBusCompWindow(); };
        busComp->onSwap = [this] { layoutMainPanel(); };
        busComp->setPopOutTip ("Open the bus compressor enlarged, in a window of its own (or double-click its name)");
        mainPanel.addAndMakeVisible (*busComp);

        settings.setTooltip ("Session settings: sample rate, buffer size, recording format and MIDI inputs (Audio device... inside for the interface itself)");
        settings.onClick = [this] { showSessionSettings(); };
        latencyB.setTooltip ("Latency correction: measure the interface's round trip, check the plugins' latency");
        latencyB.onClick = [this] { latencyMenu(); };
        addAndMakeVisible (latencyB);
        desktopB.setTooltip (juce::String ("Show the desktop: hides ") + edition::name() + " and its backdrop until you click it on the taskbar");
        desktopB.onClick = [this] { if (onShowDesktop) onShowDesktop(); };
        addAndMakeVisible (desktopB);
        backdropB.setClickingTogglesState (true);
        backdropB.setTooltip (juce::String ("The ") + edition::name() + " backdrop: covers the desktop behind the app's windows");
        backdropB.onClick = [this] { if (onBackdrop) onBackdrop (backdropB.getToggleState()); };
        juce::MessageManager::callAsync ([sp = juce::Component::SafePointer<MainComponent> (this)]
        {
            if (sp != nullptr) sp->backdropB.setToggleState (sp->backdropOn && sp->backdropOn(), juce::dontSendNotification);
        });
        addAndMakeVisible (backdropB);
        addSection.onClick = [this] { askNewSection(); };
        addSection.setTooltip ("Add a section with as many channels as you need");
        zoomOut.setTooltip ("Smaller (Ctrl -)");  zoomOut.onClick = [this] { setZoom (zoom - 0.1f); };
        zoomIn.setTooltip ("Larger (Ctrl +)");    zoomIn.onClick  = [this] { setZoom (zoom + 0.1f); };
        zoomLabel.setTooltip ("Zoom (Ctrl 0 resets)");
        loupeB.setTooltip ("Magnifying glass: a round lens that follows the mouse and shows what is under it larger and sharper. Click for 2x, again for 3x, again for off");
        loupeB.onClick = [this]
        {
            const int next = loupe.getPower() == 0 ? 2 : loupe.getPower() == 2 ? 3 : 0;
            loupe.setPower (next);
            loupeB.setButtonText (next == 0 ? "Loupe" : "Loupe " + juce::String (next) + "x");
            loupeB.setToggleState (next > 0, juce::dontSendNotification);
        };
        loupeB.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xff8a5a2c));
        addAndMakeVisible (loupeB);
        // the helpful notes (Umberto, December 23): every control's note pops up when you point at it; on until turned off
        notesB.setClickingTogglesState (true);
        notesB.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xff8a5a2c));
        notesB.setTooltip ("Helpful notes: point at any control and a short note says what it does. Click to turn them off once you know your way around");
        notesB.onClick = [this] { setNotes (notesB.getToggleState()); };
        addAndMakeVisible (notesB);
        bookendsB.setClickingTogglesState (true);
        bookendsB.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xffb87333));
        bookendsB.setTooltip ("Bookends: the full pedal's booster (5k) at the input of every track, and its Fetzer Valve after the master fader, "
                              "which works as its volume. Off, the mix is exactly as before. Saved with the song");
        bookendsB.onClick = [this] { setBookends (bookendsB.getToggleState()); };
        if (MDAW_EDITION == 1) mainPanel.addAndMakeVisible (bookendsB);
        pushB.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xffb87333));
        pushB.setTooltip ("Push: drives Bookends harder, on every track and after the master fader at once, and holds the loudness even, "
                          "so only the colour grows. Click for the next step: 0, +6, +12, +18 dB, then back to 0. Saved with the song");
        pushB.onClick = [this] { stepPush (1); };
        if (MDAW_EDITION == 1) mainPanel.addAndMakeVisible (pushB);
        auto setupStage = [this] (juce::TextButton& b, juce::Slider& k, bool radio)
        {
            b.setClickingTogglesState (true);
            b.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xff8a5a2b));
            b.setTooltip (radio ? "Radio: the mix through a Telefunken radio's push-pull output stage, after the U47 (odd harmonics, a little sputter). "
                                  "As loud out as in. Saved with the song"
                                : "U47: the mix through a U47 microphone's amplifier, the VF14 tube and the BV8 transformer, after the Fetzer "
                                  "(even harmonics). As loud out as in. Saved with the song");
            b.onClick = [this, &b, radio] { setOutputStage (radio, b.getToggleState()); };
            k.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
            k.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
            k.setLookAndFeel (&graphite::look());
            k.getProperties().set ("knob", (int) knobart::eSeries);
            const double top = radio ? Console::kRadioDriveMax : Console::kOutputDriveMax;
            k.setRange (0.0, top, 0.1);
            k.setDoubleClickReturnValue (true, radio ? Console::kRadioDriveStart : Console::kU47DriveStart);
            k.setTooltip (radio ? "Radio drive: 0 normal, 12, 18 hot. The loudness stays even. Double-click for 0.6"
                                : "U47 drive: 0 normal, 6, 12 hot. The loudness stays even. Double-click for 6.3");
            k.onValueChange = [this, &k, radio] { (radio ? console.radioDrive : console.outputDrive) = (float) k.getValue(); };
            k.textFromValueFunction = [top] (double v) { return v < 0.05 ? juce::String ("normal") : v > top - 0.05 ? juce::String ("hot") : "+" + juce::String (v, 1) + " dB"; };
            k.setPopupDisplayEnabled (true, true, this);
            if (MDAW_EDITION == 1) { mainPanel.addAndMakeVisible (b); mainPanel.addAndMakeVisible (k); }
        };
        setupStage (u47B, u47K, false);
        setupStage (radioB, radioK, true);
        radioAmtK.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
        radioAmtK.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
        radioAmtK.setLookAndFeel (&graphite::look());
        radioAmtK.getProperties().set ("knob", (int) knobart::eSeries);
        radioAmtK.setRange (0.0, 100.0, 1.0);
        radioAmtK.setDoubleClickReturnValue (true, 100.0 * Console::kRadioAmountStart);
        radioAmtK.setTooltip ("Radio amount: how much of the radio sits under the U47, from none to all of it. Double-click for 33%");
        radioAmtK.onValueChange = [this] { console.radioAmount = (float) (radioAmtK.getValue() / 100.0); };
        radioAmtK.textFromValueFunction = [] (double v) { return juce::String (juce::roundToInt (v)) + "%"; };
        radioAmtK.setPopupDisplayEnabled (true, true, this);
        if (MDAW_EDITION == 1) mainPanel.addAndMakeVisible (radioAmtK);
        showOutputStage();
        showPush();
        setNotes (! notesOffFile().existsAsFile());
        layoutB.setTooltip ("Put the modules back in the default layout, or save the way they are now as your own and go back to it");
        layoutB.onClick = [this] { layoutMenu(); };
        addAndMakeVisible (layoutB);
        zoomLabel.setJustificationType (juce::Justification::centred);
        zoomLabel.setColour (juce::Label::textColourId, juce::Colour (0xffe8ebef));
        for (auto* c : { (juce::Component*) &zoomOut, (juce::Component*) &zoomLabel, (juce::Component*) &zoomIn }) addAndMakeVisible (*c);
        juce::MessageManager::callAsync ([this]
        {   // the zoom is the whole app's: a desk shows it and leaves it alone
            if (deskMode())
            {
                zoom = juce::Desktop::getInstance().getGlobalScaleFactor();
                zoomLabel.setText (juce::String (juce::roundToInt (zoom * 100.0f)) + "%", juce::dontSendNotification);
                for (auto* b : { &zoomOut, &zoomIn }) b->setTooltip ("The size of every window is set on the main desk (Ctrl + and Ctrl - there)");
            }
            else setZoom (loadZoom());
        });
        for (auto* b : { &settings, &addSection }) addAndMakeVisible (*b);
        for (auto* l : { &status, &brand }) { l->setColour (juce::Label::textColourId, juce::Colour (0xffb8bec6)); addAndMakeVisible (*l); }
        brand.setText (juce::String (edition::name()) + "  " MDAW_VERSION "  by Umberfield Audio", juce::dontSendNotification);   // name and version (Umberto, December 26)
        brand.setFont (juce::FontOptions (16.0f, juce::Font::bold));

        patchbay = std::make_unique<PatchbayView> (console);
        patchbay->onChange = [this] { console.commit(); updateStatus(); };
        bayViewport.setViewedComponent (patchbay.get(), false);
        bayViewport.setScrollBarsShown (false, true);
        addAndMakeVisible (bayViewport);

        console.engine.prepare (48000.0, 512);
        console.commit();

        if (! deskMode())
        {
            auto saved = loadDeviceState();
            deviceManager.initialise (Console::kDeviceInputs, 2, saved.get(), true);
            deviceManager.addAudioCallback (this);
            enableMidiInputs();
            deviceManager.addMidiInputDeviceCallback ({}, this);   // every enabled MIDI input plays the instrument tracks
            deviceinputs::names() = [this] { auto* d = deviceManager.getCurrentAudioDevice(); return d != nullptr ? d->getInputChannelNames() : juce::StringArray(); };
            deviceinputs::active() = [this] { auto* d = deviceManager.getCurrentAudioDevice(); return d != nullptr ? d->getActiveInputChannels() : juce::BigInteger(); };
            deviceinputs::enable() = [this] (int i)
            {
                auto setup = deviceManager.getAudioDeviceSetup();
                setup.useDefaultInputChannels = false;
                setup.inputChannels.setBit (i);
                const auto err = deviceManager.setAudioDeviceSetup (setup, true);
                if (err.isNotEmpty()) info ("Input", "Could not turn on input " + juce::String (i + 1) + ": " + err);
                else saveDeviceState();
            };
        }
        // linked desks: a desk plays through its host's interface and transport (Link.h)
        desksB.setTooltip (deskMode() ? "This is a linked desk: it plays on its host's transport, into the host's mix"
                                      : "Desks: more consoles on this transport, each feeding this desk's mix (A: windows in this app, B: linked apps)");
        desksB.onClick = [this] { if (deskMode()) info ("Desks", "This is a linked desk. Open and close desks, and use the safety switches, on the host desk."); else desksMenu(); };
        addAndMakeVisible (desksB);
        addChildComponent (inUseMark);
        if (linkHost == nullptr)   // once in each app: the main desk, or a linked app desk
        {
            perf::monitor().named (0, linkSlot >= 0 ? "linked app desk " + juce::String (linkSlot + 2) : "this app's own desk");
            perf::monitor().frozenFolder = perfFolder();
            juce::Desktop::getInstance().addGlobalMouseListener (&clickLog);
            juce::Desktop::getInstance().addFocusChangeListener (&focusGuard);
        }
        keyState.addListener (this);
        startTimerHz (30);
        masterInsert = std::make_unique<MasterInsert> (*console.masterRack, inserts);
        masterInsert->onLayout = [this] { resized(); };
        mainPanel.addAndMakeVisible (masterInsert->plateView());
        addChildComponent (masterInsert->panelView());
        setupModules();
        console.ensureWorkshops();   // a new session: The Workshop waits in every slot one and the Master insert
        console.commit();
        blankSession = session::toXml (console, inserts, juce::File::getSpecialLocation (juce::File::tempDirectory));
        history.onRestored = [this] (bool rebuilt)
        {
            if (rebuilt) editors.clear();   // the piano rolls belonged to the tracks that were rebuilt
            structureChanged();
            masterFader.setValue (console.master->faderDb.load(), juce::dontSendNotification);
            busComp->refresh(); refreshMixTape();
            if (reelView != nullptr) reelView->refreshMachine();
            if (reelView != nullptr) reelView->repaint();
        };
        setSize (1500, 980);
        if (linkSlot >= 0) joinAppDesk();
        if (! deskMode() && linkHost == nullptr && Welcome::showAtStartup())
            juce::MessageManager::callAsync ([sp = juce::Component::SafePointer<MainComponent> (this)] { if (sp != nullptr) sp->showWelcome(); });
    }

    // ---- the welcome card (Welcome.h) ----
    std::unique_ptr<Welcome> welcome;
    void showWelcome()
    {
        welcome = std::make_unique<Welcome> (recentList());
        welcome->onClose = [this] { if (welcome != nullptr) { welcome->setVisible (false); juce::MessageManager::callAsync ([sp = juce::Component::SafePointer<MainComponent> (this)] { if (sp != nullptr) sp->welcome.reset(); }); } };
        welcome->onNew = [this] { if (sessionNamed) askNewProject(); else saveSessionAs(); };   // a fresh start is named (and given its folder) right away
        welcome->onOpen = [this] { openSession(); };
        welcome->onOpenRecent = [this] (const juce::File& f) { openSessionFile (f); };
        welcome->onSessionSettings = [this] { showSessionSettings(); };
        welcome->onAudioSettings = [this] { showAudioSettings(); };
        addAndMakeVisible (*welcome);
        welcome->setBounds (getLocalBounds());
        welcome->grabKeyboardFocus();
    }

    ~MainComponent() override
    {
        if (linkHost == nullptr)   // while every desk is still open, so the report lists them
            writePerfReport (perfFolder().getChildFile (linkSlot >= 0 ? "Last run, linked app desk.txt" : "Last run.txt"));
        if (! deskMode()) closeAllDesks();
        if (linkSlot >= 0)
        {
            deskQuit = true;
            if (deskThread.joinable()) deskThread.join();
            if (auto* s = mySlot()) s->state = 0;
        }
        if (! deskMode())
        {
            saveDeviceState();
            saveLayout();
            deviceinputs::names() = nullptr; deviceinputs::active() = nullptr; deviceinputs::enable() = nullptr;
        }
        if (linkHost == nullptr)
        {
            juce::Desktop::getInstance().removeGlobalMouseListener (&clickLog);
            juce::Desktop::getInstance().removeFocusChangeListener (&focusGuard);
        }
        if (inUsePtr() == this) inUsePtr() = nullptr;
        masterFader.setLookAndFeel (nullptr);
        u47K.setLookAndFeel (nullptr); radioK.setLookAndFeel (nullptr); radioAmtK.setLookAndFeel (nullptr);
        history.onRestored = nullptr;
        loupe.setPower (0);
        masterInsert.reset();   // its editor goes before the plugins do
        editors.clear();
        umbrellaWindow.reset();   // its chain and their windows too
        inserts.closeAll();   // plugin windows close before their plugins
        keyState.removeListener (this);
        deviceManager.removeMidiInputDeviceCallback ({}, this);
        deviceManager.removeAudioCallback (this);
        deviceManager.closeAudioDevice();
        console.deck.stop();   // closes any take still being recorded
    }

    bool keyPressed (const juce::KeyPress& k) override
    {
        perf::monitor().event (perfSlot, "key " + k.getTextDescription() + (isInUse() ? "" : "   (this desk was not the one in use)"));
        if (k.getModifiers().isCommandDown())
        {
            if (undoKey (k)) return true;
            if (k.getKeyCode() == 'S' && k.getModifiers().isShiftDown()) { saveSessionAs(); return true; }
            if (k.getKeyCode() == 'S') { saveSession(); return true; }
            if (k.getKeyCode() == 'O') { openSession(); return true; }
            const auto c = k.getTextCharacter();
            if (c == '+' || c == '=' || k.getKeyCode() == juce::KeyPress::numberPadAdd)      { setZoom (zoom + 0.1f); return true; }
            if (c == '-' || c == '_' || k.getKeyCode() == juce::KeyPress::numberPadSubtract) { setZoom (zoom - 0.1f); return true; }
            if (c == '0' || k.getKeyCode() == juce::KeyPress::numberPad0)                     { setZoom (1.0f); return true; }
        }
        if (k == juce::KeyPress::spaceKey)
        {
            if (deskMode()) tapeCommand (hostState.load() != Transport::stopped || hostCounting.load() ? desklink::stop : desklink::play);
            else if (rollingOrCounting()) stopTape(); else playTape();
            return true;
        }
        if ((k.getTextCharacter() == 'l' || k.getTextCharacter() == 'L') && ! k.getModifiers().isAnyModifierKeyDown())
        {
            setLoop (! console.deck.transport.loopOn.load());
            return true;
        }
        return false;
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (juce::Colour (0xff1b1d20));
        if (! lunchArea.isEmpty() && shownMod (Mod::lunchbox)) ModuleFrame::housing (g, ModuleFrame::Style::chassis, lunchArea, {});
        if (! transportArea.isEmpty())   // the transport's band: gunmetal with copper edges
        {
            auto b = transportArea.toFloat();
            g.setGradientFill (juce::ColourGradient (juce::Colour (0xff4a5058), 0, b.getY(), juce::Colour (0xff23272c), 0, b.getBottom(), false));
            g.fillRoundedRectangle (b, 6.0f);
            g.setColour (juce::Colour (0xffb87333)); g.drawRoundedRectangle (b.reduced (1.5f), 6.0f, 1.2f);
        }
    }

    void resized() override
    {
        if (welcome != nullptr) { welcome->setBounds (getLocalBounds()); welcome->toFront (false); }   // over every grip tab
        auto r = getLocalBounds();
        auto head = r.removeFromTop (40).reduced (8, 6);
        menuB.setBounds (head.removeFromLeft (60));
        head.removeFromLeft (6);
        brand.setBounds (head.removeFromLeft (280));
        settings.setBounds (head.removeFromLeft (120));
        head.removeFromLeft (4);
        latencyB.setBounds (head.removeFromLeft (76));
        head.removeFromLeft (8);
        fileB.setBounds (head.removeFromLeft (52));
        head.removeFromLeft (4);
        openB.setBounds (head.removeFromLeft (60));
        head.removeFromLeft (4);
        saveB.setBounds (head.removeFromLeft (60));
        head.removeFromLeft (4);
        saveAsB.setBounds (head.removeFromLeft (76));
        head.removeFromLeft (4);
        autoB.setBounds (head.removeFromLeft (124));
        head.removeFromLeft (8);
        addSection.setBounds (head.removeFromLeft (110));
        head.removeFromLeft (4);
        desksB.setBounds (head.removeFromLeft (64));
        if (inUseMark.isVisible()) { head.removeFromLeft (4); inUseMark.setBounds (head.removeFromLeft (64)); }
        head.removeFromLeft (12);
        zoomOut.setBounds (head.removeFromLeft (38));
        zoomLabel.setBounds (head.removeFromLeft (52));
        zoomIn.setBounds (head.removeFromLeft (38));
        head.removeFromLeft (4);
        loupeB.setBounds (head.removeFromLeft (72));
        head.removeFromLeft (4);
        layoutB.setBounds (head.removeFromLeft (64));
        head.removeFromLeft (4);
        notesB.setBounds (head.removeFromLeft (60));
        head.removeFromLeft (12);
        desktopB.setBounds (head.removeFromRight (110));
        head.removeFromRight (4);
        backdropB.setBounds (head.removeFromRight (84));
        head.removeFromRight (8);
        status.setBounds (head);

        layoutModules (r);
    }

    // the transport's buttons, clock and switches, along its band
    void layoutTransport (juce::Rectangle<int> tbar)
    {
        const bool floated = transportFloating();
        for (auto* c : std::initializer_list<juce::Component*> { &rtz, &rew, &ffw, &stopB, &playB, &recB, &loopB, &punchB, &automB, &monB, &songClock }) c->setVisible (! floated);
        if (floated) { floatB.setBounds (tbar.removeFromLeft (140)); tbar.removeFromLeft (12); }
        else
        {
            for (juce::TextButton* b : std::initializer_list<juce::TextButton*> { &rtz, &rew, &ffw, &stopB, &playB, &recB, &loopB, &punchB, &automB, &monB }) { b->setBounds (tbar.removeFromLeft (52)); tbar.removeFromLeft (4); }
            floatB.setBounds (tbar.removeFromLeft (56));
            tbar.removeFromLeft (4);
            songClock.setBounds (tbar.removeFromLeft (232).reduced (0, 1));
        }
        tempo.setBounds (tbar.removeFromLeft (92).reduced (2, 3));
        tapB.setBounds (tbar.removeFromLeft (40).reduced (1, 3));
        meter.setBounds (tbar.removeFromLeft (46).reduced (2, 3));
        tbar.removeFromLeft (4);
        clickB.setBounds (tbar.removeFromLeft (56));
        tbar.removeFromLeft (8);
        const bool waiting = console.deck.punchWaiting();
        for (auto* b : { &keepB, &discardB, &compareB }) b->setVisible (waiting);
        if (waiting)
        {
            keepB.setBounds (tbar.removeFromLeft (86)); tbar.removeFromLeft (4);
            discardB.setBounds (tbar.removeFromLeft (66)); tbar.removeFromLeft (4);
            compareB.setBounds (tbar.removeFromLeft (70)); tbar.removeFromLeft (8);
        }
        tbar.removeFromLeft (6);
        folderB.setBounds (tbar.removeFromLeft (96));
        tbar.removeFromLeft (4);
        bounceB.setBounds (tbar.removeFromLeft (70));
        tbar.removeFromLeft (4);
        consoleB.setBounds (tbar.removeFromLeft (74));
        tbar.removeFromLeft (4);
        bayB.setBounds (tbar.removeFromLeft (80));
        tbar.removeFromLeft (4);
        reelB.setBounds (tbar.removeFromLeft (60));
        tbar.removeFromLeft (4);
        rackB.setBounds (tbar.removeFromLeft (60));
        tbar.removeFromLeft (4);
        if (kWith500) { fiveB.setBounds (tbar.removeFromLeft (52)); tbar.removeFromLeft (4); }
        keysB.setBounds (tbar.removeFromLeft (70));
    }


private:
    InsertHost inserts;   // before the console: plugin instances must go before the plugin formats that made them
    Console console;
    ConsoleHistory history { console, inserts };   // Ctrl Z for every move on the console (History.h)
    Automator automator { console };               // console automation, the AUTO key (Automation.h)
    // the main output's bus compressor: each edition has its own (Ridgeline 16's sits right after the Graphite one)
    // the other editions show the one the desk in use carries: the stereo bus compressor, the diode-bridge one on
    // Marlow 73 and Hartwell 80, the FET one on Albion A (PeriodCompViews.h)
    using MainComp = std::conditional_t<edition::ridgeline, RidgeCompView, MasterCompPanel>;
    using MainCompSource = std::conditional_t<edition::ridgeline, mdaw::RidgeBusComp, Console>;
    static mdaw::RidgeBusComp& compSource (Console& c, std::true_type) { return *c.ridgeComp; }
    static Console& compSource (Console& c, std::false_type) { return c; }
    MainCompSource& mainCompEngine() { return compSource (console, std::bool_constant<edition::ridgeline> {}); }
    std::unique_ptr<MainComp> busComp;
    std::unique_ptr<MainOutMeter> mainMeter;
    std::unique_ptr<SafetyLamp> safetyLamp;
    juce::TextButton mixTapeB { "MIX TAPE" };
    void refreshMixTape()
    {
        const int m = console.mixdown->machine.load();
        const bool on = m > 0 && m < (int) tape::models().size();
        mixTapeB.setToggleState (on, juce::dontSendNotification);
        mixTapeB.setButtonText (on ? juce::String (tape::models()[(size_t) m].name).upToFirstOccurrenceOf (" ", false, false) : juce::String ("MIX TAPE"));
    }
    void mixTapeMenu()
    {
        auto& md = *console.mixdown;
        juce::PopupMenu m, others, drive;
        const int now = md.machine.load();
        auto pick = [this] (int k) { return [this, k] { console.mixdown->machine = k; console.commit(); refreshMixTape(); }; };
        m.addSectionHeader ("Mixdown tape: the whole mix printed to tape");
        m.addItem ("Off (straight out)", true, now <= 0, pick (0));
        m.addSeparator();
        m.addSectionHeader ("Two-tracks, as a mix was printed");
        for (int k : mdaw::MixdownTape::kSuggested)
            m.addItem (juce::String (tape::models()[(size_t) k].name) + "  (" + tape::models()[(size_t) k].about + ")", true, now == k, pick (k));
        for (int k = 1; k < (int) tape::models().size(); ++k)
            if (std::find (std::begin (mdaw::MixdownTape::kSuggested), std::end (mdaw::MixdownTape::kSuggested), k) == std::end (mdaw::MixdownTape::kSuggested))
                others.addItem (tape::models()[(size_t) k].name, true, now == k, pick (k));
        m.addSubMenu ("Any other machine", others);
        for (float d : { -6.0f, -3.0f, 0.0f, 3.0f, 6.0f })
            drive.addItem ((d > 0 ? "+" : "") + juce::String (d, 0) + " dB", true, std::abs (md.driveDb.load() - d) < 0.01f, [this, d] { console.mixdown->driveDb = d; });
        m.addSubMenu ("How hard it is printed (drive)", drive, now > 0);
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (mixTapeB));
    }
    std::unique_ptr<MasterInsert> masterInsert;
    std::unique_ptr<LunchboxView> lunchbox;
    juce::Rectangle<int> lunchArea;
    juce::AudioDeviceManager deviceManager;
    std::unique_ptr<FrameView> frame;
    juce::Viewport frameViewport, bayViewport;
    juce::Rectangle<int> deskArea, mainArea;
    juce::Slider masterFader;
    juce::TextButton settings { "Settings" }, latencyB { "Latency" }, addSection { "+ Section" }, desksB { "Desks" };
    // a button with a right-click menu (the click itself doesn't toggle it)
    struct MenuButton final : juce::TextButton
    {
        using juce::TextButton::TextButton;
        std::function<void()> onMenu;
        void mouseDown (const juce::MouseEvent& e) override { if (e.mods.isPopupMenu()) { if (onMenu) onMenu(); return; } juce::TextButton::mouseDown (e); }
        void mouseUp (const juce::MouseEvent& e) override { if (e.mods.isPopupMenu()) return; juce::TextButton::mouseUp (e); }
        void mouseDrag (const juce::MouseEvent& e) override { if (e.mods.isPopupMenu()) return; juce::TextButton::mouseDrag (e); }
    };
    MenuButton punchB { "Punch" };
    // AUTO: a click turns automation recording on or off with the last settings; resting on it (or a right-click)
    // opens its setup and what it does
    struct AutoButton final : juce::TextButton, private juce::Timer
    {
        AutoButton() : juce::TextButton ("Auto") {}
        std::function<void()> onSetup;
        void mouseEnter (const juce::MouseEvent& e) override { juce::TextButton::mouseEnter (e); startTimer (900); }
        void mouseExit (const juce::MouseEvent& e) override { juce::TextButton::mouseExit (e); stopTimer(); }
        void mouseDown (const juce::MouseEvent& e) override
        {
            stopTimer();
            if (e.mods.isPopupMenu()) { if (onSetup) onSetup(); return; }
            juce::TextButton::mouseDown (e);
        }
        void mouseUp (const juce::MouseEvent& e) override { if (e.mods.isPopupMenu()) return; juce::TextButton::mouseUp (e); }
        void timerCallback() override
        {
            stopTimer();
            if (isMouseOver (true) && ! isMouseButtonDown() && onSetup) onSetup();
        }
    };
    AutoButton automB;
    juce::Component::SafePointer<juce::CallOutBox> autoSetupBox;
    bool autoInfoSeen = false;
    juce::TextButton monB { "HW Mon" };
    juce::TextButton rtz { "|<<" }, rew { "<<" }, ffw { ">>" }, stopB { "Stop" }, playB { "Play" }, recB { "Rec" }, folderB { "Takes folder" }, bayB { "Patchbay" }, reelB { "Reel" }, rackB { "Rack" }, consoleB { "Console" }, keysB { "Keys" }, clickB { "Click" }, fiveB { "500" }, floatB { "Float" }, desktopB { "Show desktop" }, backdropB { "Backdrop" }, loopB { "Loop" }, keepB { "Keep punch" }, discardB { "Discard" }, compareB { "Compare" }, bounceB { "Bounce" }, saveB { "Save" }, saveAsB { "Save as" }, openB { "Open" }, fileB { "File" };
    juce::File sessionFile;
    bool sessionNamed = false;   // opened, or saved under a name (until then, auto save keeps it in a dated folder)
    std::unique_ptr<juce::FileChooser> sessionChooser;

    void saveSession()
    {
        if (console.deck.isRecording()) { info ("Save", "Stop recording before saving."); return; }
        if (! sessionNamed) { saveSessionAs(); return; }   // the first save names the session
        if (sessionFile == juce::File()) sessionFile = session::folderFor (console).getChildFile (session::kFileName);
        juce::String err;
        if (! session::save (console, inserts, sessionFile, err)) { info ("Save", err); return; }
        saveDeskList (sessionFile);   // a linked project: the desks open with it, each with its session
        lastSave = juce::Time::getMillisecondCounter();
        addRecent (sessionFile);
        flash ("Saved " + sessionFile.getParentDirectory().getFileName());
        if (auto* w = getTopLevelComponent()) w->setName (edition::title() + " - " + sessionFile.getParentDirectory().getFileName());
    }

    // ---- the File menu ----
    static juce::File recentFile() { return stateFile().getSiblingFile ("recent.txt"); }
    static juce::StringArray recentList()
    {
        juce::StringArray a;
        for (auto& l : juce::StringArray::fromLines (recentFile().loadFileAsString()))
            if (l.trim().isNotEmpty() && juce::File (l.trim()).existsAsFile()) a.addIfNotAlreadyThere (l.trim());
        return a;
    }
    static void addRecent (const juce::File& f)
    {
        auto a = recentList();
        a.removeString (f.getFullPathName());
        a.insert (0, f.getFullPathName());
        while (a.size() > 10) a.remove (a.size() - 1);
        recentFile().getParentDirectory().createDirectory();
        recentFile().replaceWithText (a.joinIntoString ("\n"));
    }

    void fileMenu()
    {
        juce::PopupMenu m;
        fillFileMenu (m);
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&fileB));
    }

    // One main menu that reaches everything (Umberto, December 23), with branches to the side. Each line does what
    // the button of the same name does, so the two never disagree.
    void mainMenu()
    {
        juce::PopupMenu file, edit, transport, windows, tracks, mix, setup, help;
        fillFileMenu (file);
        edit.addItem ("Undo    Ctrl Z", [this] { undoEdit (false); });
        edit.addItem ("Redo    Ctrl Y", [this] { undoEdit (true); });
        auto press = [] (juce::Button& b) { return [&b] { b.triggerClick(); }; };
        transport.addItem ("Play", press (playB));
        transport.addItem ("Stop", press (stopB));
        transport.addItem ("Record", press (recB));
        transport.addItem ("Back to the start  |<<", press (rtz));
        if (MDAW_EDITION == 1)
            transport.addItem ("Bookends  (the booster on every track, the Fetzer after the master fader)", true, console.bookends.load(),
                               [this] { setBookends (! console.bookends.load()); });
        if (MDAW_EDITION == 1)
            transport.addItem ("Bookends together on the main output  (the booster with the Fetzer, after the master fader, instead of on every track)",
                               true, console.bookendsWhere.load() == 1, [this] { setBookendsTogether (console.bookendsWhere.load() != 1); });
        transport.addItem ("Return on Stop  (to zero; when punching in, to where the tape started rolling)", true, autoReturn, [this] { setAutoReturn (! autoReturn); });
        transport.addItem ("Loop on or off", press (loopB));
        transport.addItem ("Click on or off", press (clickB));
        transport.addItem ("Click settings...", [this] { showClick(); });
        transport.addItem ("Float the transport", press (floatB));
        windows.addItem ("Console", true, consoleB.getToggleState(), press (consoleB));
        windows.addItem ("Reel", true, reelB.getToggleState(), press (reelB));
        windows.addItem ("Patchbay", true, bayB.getToggleState(), press (bayB));
        if (rackB.isVisible()) windows.addItem ("Rack", true, rackB.getToggleState(), press (rackB));
        if (fiveB.isVisible()) windows.addItem ("500 lunchbox", true, fiveB.getToggleState(), press (fiveB));
        windows.addItem ("Keys (on-screen keyboard)", press (keysB));
        windows.addSeparator();
        windows.addItem ("Layout...", press (layoutB));
        windows.addItem ("Loupe (magnifier)", press (loupeB));
        windows.addItem ("Backdrop", true, backdropB.getToggleState(), press (backdropB));
        windows.addItem ("Show desktop", press (desktopB));
        tracks.addItem ("Add a section of tracks...", press (addSection));
        tracks.addItem ("Import audio onto new tracks...", [this] { chooseAudioToImport (-1, 0); });
        tracks.addItem ("Takes folder...", press (folderB));
        tracks.addItem ("To duplicate, add or reset a track: click its number on the strip", false, false, [] {});
        mix.addItem ("Bounce...", [this] { bounceMenu(); });
        mix.addItem ("Bounce stems...", [this] { bounceStems (false); });
        mix.addItem ("Export the song's MIDI...", [this] { exportSongMidi(); });
        mix.addItem ("Automation (AUTO) on", true, automB.getToggleState(), press (automB));
        mix.addItem ("Automation setup...", [this] { showAutoSetup(); });
        mix.addItem ("Safety limiter on the main out", true, console.safety->on.load(), [this] { console.safety->on = ! console.safety->on.load(); if (safetyLamp) safetyLamp->repaint(); });
        if (desksB.isVisible()) mix.addItem ("Desks (open another console)...", press (desksB));
        setup.addItem ("Session settings (sample rate, buffer, recording format, MIDI)...", press (settings));
        setup.addItem ("Latency correction...", press (latencyB));
        help.addItem ("Helpful notes (point at a control)", true, notesB.getToggleState(), [this] { setNotes (! notesB.getToggleState()); });
        help.addItem ("Opening screen", [this] { showWelcome(); });
        help.addItem ("Save performance report (for lag or freezing)...", [this] { savePerfReport(); });
        juce::PopupMenu m;
        m.addSubMenu ("File", file);
        m.addSubMenu ("Edit", edit);
        m.addSubMenu ("Transport", transport);
        m.addSubMenu ("Tracks", tracks);
        m.addSubMenu ("Mix and bounce", mix);
        m.addSubMenu ("Windows and layout", windows);
        m.addSubMenu ("Setup", setup);
        m.addSubMenu ("Help", help);
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&menuB));
    }

    void fillFileMenu (juce::PopupMenu& m)
    {
        juce::PopupMenu recent;
        for (auto& path : recentList())
        {
            const juce::File f (path);
            recent.addItem (f.getParentDirectory().getFileName() + "   (" + f.getParentDirectory().getParentDirectory().getFullPathName() + ")",
                            [this, f] { if (! console.deck.isRecording()) openSessionFile (f); });
        }
        if (recent.getNumItems() > 0) { recent.addSeparator(); recent.addItem ("Clear the list", [] { recentFile().deleteFile(); }); }
        m.addItem ("Opening screen (new or open a project)", [this] { showWelcome(); });
        m.addItem ("Save performance report (for lag or freezing)...", [this] { savePerfReport(); });
        m.addItem ("Start the performance figures over", [this] { perf::monitor().reset(); flash ("Performance figures start over from now"); });
        m.addItem ("New project", [this] { askNewProject(); });
        m.addItem ("New project: 24-track tape, mixed down to a half-inch two-track", [this] { askNewProject (1); });
        {
            juce::PopupMenu rates;
            const double now = console.deck.transport.sampleRate.load();
            for (double r : { 44100.0, 48000.0, 88200.0, 96000.0 })
                rates.addItem (convertrate::rateName (r) + (std::abs (r - now) < 1.0 ? "  (it is at this now)" : juce::String()), std::abs (r - now) >= 1.0, std::abs (r - now) < 1.0,
                               [this, r] { convertSession (r); });
            m.addSubMenu ("Convert session (sample rate: a copy at 44.1, 48, 88.2 or 96 kHz)", rates, ! deskMode());
        }
        m.addItem ("Open...    Ctrl O", [this] { openSession(); });
        m.addSubMenu ("Open recent", recent, recent.getNumItems() > 0);
        m.addSeparator();
        m.addItem ("Save    Ctrl S", [this] { saveSession(); });
        m.addItem ("Save as...    Ctrl Shift S", [this] { saveSessionAs(); });
        m.addItem ("Show the session folder", sessionFile.existsAsFile(), false, [this] { sessionFile.revealToUser(); });
        m.addItem ("Session settings (sample rate, recording format, MIDI)...", [this] { showSessionSettings(); });
        m.addItem ("Import audio...  (onto new tracks, at the head of the song)", [this] { chooseAudioToImport (-1, 0); });
        m.addItem ("Export the song's MIDI...  (every instrument track, one file)", [this] { exportSongMidi(); });
        m.addSeparator();
        m.addItem ("Clean up unused recordings...", [this] { cleanUpRecordings(); });
        m.addItem ("Export the project to a new folder...", [this] { exportProjectFolder(); });
        m.addItem ("Export the session as one file (to carry to another computer)...", [this] { exportProjectPack(); });
        m.addSeparator();
        m.addItem ("Bounce...", [this] { bounceMenu(); });
        m.addItem ("Bounce stems...  (each track on its own, the whole song)", [this] { bounceStems (false); });
        m.addItem ("Bounce stems of the render range...", console.deck.transport.hasArea(), false, [this] { bounceStems (true); });
        m.addItem ("TheUmbrella (capture gear or plugins as a NAM)...", [this] { showUmbrella(); });
        m.addSeparator();
        m.addItem ("Exit", [] { juce::JUCEApplication::getInstance()->systemRequestedQuit(); });
    }

    // the whole song's MIDI as one file, a track for each instrument track, at the song's tempo
    std::unique_ptr<juce::FileChooser> midiChooser;
    void exportSongMidi()
    {
        std::vector<midifile::SongTrack> tracks;
        int notes = 0;
        for (auto& t : console.instruments)
        {
            auto list = t.src->midi.listPtr();
            for (auto& c : list->clips) if (! c->muted.load()) notes += (int) c->notes.size();
            tracks.push_back ({ t.src->unit() != nullptr ? juce::String (t.src->unit()->name()) : juce::String (t.name), list });
        }
        if (notes == 0) { info ("Export the song's MIDI", "No instrument track has any notes yet."); return; }
        const auto folder = bounceFolder();
        folder.createDirectory();
        const auto song = juce::File::createLegalFileName (folder.getParentDirectory().getFileName());
        midiChooser = std::make_unique<juce::FileChooser> ("Export the song's MIDI", folder.getChildFile (song + ".mid"), "*.mid");
        midiChooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles | juce::FileBrowserComponent::warnAboutOverwriting,
            [this, tracks] (const juce::FileChooser& fc)
            {
                auto f = fc.getResult();
                juce::MessageManager::callAsync ([this] { midiChooser.reset(); });
                if (f == juce::File()) return;
                if (! f.hasFileExtension (".mid")) f = f.withFileExtension (".mid");
                auto& ph = HostPlayHead::get();
                if (midifile::writeSong (tracks, f, ph.bpm.load(), ph.numerator.load(), ph.denominator.load()))
                    flash ("Exported the song's MIDI to " + f.getFileName() + " (" + juce::String ((int) tracks.size()) + " tracks)");
                else info ("Export the song's MIDI", "Could not write " + f.getFullPathName());
            });
    }

    void askNewProject (int templ = 0)
    {
        if (console.deck.isRecording()) { info ("New project", "Stop recording first."); return; }
        juce::AlertWindow::showYesNoCancelBox (juce::MessageBoxIconType::QuestionIcon, "New project",
            "Start a new, empty project? Save the current one first?", "Save, then new", "New without saving", "Cancel", this,
            juce::ModalCallbackFunction::create ([this, templ] (int r)
            {
                if (r == 0) return;   // cancel
                if (r == 1)
                {
                    if (sessionFile == juce::File()) sessionFile = session::folderFor (console).getChildFile (session::kFileName);
                    juce::String err;
                    if (! session::save (console, inserts, sessionFile, err)) { info ("New project", "Couldn't save first: " + err); return; }
                    addRecent (sessionFile);
                }
                newProject();
                if (templ == 1) tapeTemplate();
            }));
    }

    // Convert session: a copy of the project at another sample rate, in a new folder (ConvertRate.h), then opened
    struct ConvertWindow final : juce::ThreadWithProgressWindow
    {
        ConvertWindow (std::unique_ptr<convertrate::Job> j, std::function<void (convertrate::Job&, bool)> then)
            : juce::ThreadWithProgressWindow ("Converting the session to " + convertrate::rateName (j->newRate), true, true), job (std::move (j)), done (std::move (then)) {}
        void run() override
        {
            ok = convertrate::run (*job, [this] (double p) { setProgress (p); return ! threadShouldExit(); });
        }
        void threadComplete (bool cancelled) override
        {
            if (done) done (*job, ok && ! cancelled);
            delete this;
        }
        std::unique_ptr<convertrate::Job> job;
        std::function<void (convertrate::Job&, bool)> done;
        bool ok = false;
    };
    void convertSession (double rate)
    {
        if (console.deck.isRecording() || console.deck.isRolling()) { info ("Convert session", "Stop the tape first."); return; }
        const auto name = sessionFile != juce::File() ? sessionFile.getParentDirectory().getFileName() : juce::String ("Session");
        const auto start = (sessionFile != juce::File() ? sessionFile.getParentDirectory().getParentDirectory() : edition::documents().getChildFile ("Sessions"))
                               .getChildFile (name + " " + convertrate::rateName (rate).removeCharacters (" "));
        sessionChooser = std::make_unique<juce::FileChooser> ("Convert to " + convertrate::rateName (rate) + ": the copy's new folder (the original stays as it is)", start, "*");
        sessionChooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles, [this, rate] (const juce::FileChooser& fc)
        {
            const auto picked = fc.getResult();
            if (picked == juce::File()) return;
            const auto dir = picked.hasFileExtension ("mdaw") ? picked.getParentDirectory() : picked.withFileExtension ({});
            juce::String err;
            auto job = convertrate::prepare (console, inserts, dir.getChildFile (session::kFileName), rate, err);
            if (job == nullptr) { info ("Convert session", err); return; }
            auto* w = new ConvertWindow (std::move (job), [safe = juce::Component::SafePointer<MainComponent> (this)] (convertrate::Job& j, bool ok)
            {
                if (safe == nullptr) return;
                if (! ok)
                {
                    if (j.problem != "cancelled") info ("Convert session", j.problem.isNotEmpty() ? j.problem : juce::String ("It stopped before the end."));
                    return;
                }
                const auto file = j.newFile; const auto notes = j.notes; const auto rateText = convertrate::rateName (j.newRate);
                safe->openSessionOn (file, -1);   // and the interface follows the session's rate
                safe->flash ("Converted to " + rateText + ": you are working in the copy, " + file.getParentDirectory().getFileName());
                if (! notes.isEmpty()) info ("Converted, with problems", notes.joinIntoString ("\n"));
            });
            w->launchThread();
        });
    }

    // the 24-track template: 24 tape tracks on a 2-inch 24-track machine, and the mix printed to a half-inch
    // two-track, the two tape stages of a studio of the time
    void tapeTemplate()
    {
        if (! console.sections.empty())
        {
            const int have = (int) console.sections[0].channels.size();
            if (have < 24) console.addChannels (0, 24 - have);
        }
        console.ensureWorkshops();
        console.deck.transport.machine = 1;    // Broadway 24
        console.mixdown->machine = 2;          // Meridian Half
        console.commit();
        history.reset();
        structureChanged();
        if (reelView != nullptr) reelView->refreshMachine();
        refreshMixTape();
        flash ("New project: 24 tracks on the Broadway 24, mixed down to the Meridian Half (change either on the Reel or MIX TAPE)");
    }

    // the console as it was when the app opened: eight tracks, nothing loaded; takes go in a new dated folder
    std::unique_ptr<juce::XmlElement> blankSession;
    void newProject()
    {
        if (blankSession == nullptr) return;
        const int keepModel = console.model;
        console.deck.stop();
        inserts.closeAll();
        juce::StringArray warnings;
        session::fromXml (console, inserts, *blankSession, juce::File::getSpecialLocation (juce::File::tempDirectory), warnings);
        console.deck.setFolder (juce::File());
        console.deck.transport.loopOn = false;
        console.deck.transport.loopStart = 0; console.deck.transport.loopEnd = 0;
        console.deck.locate (0);
        console.deck.clearHistory();
        console.setModel (keepModel);
        updateTransport();
        history.reset();
        sessionFile = juce::File();
        sessionNamed = false;
        lastSave = juce::Time::getMillisecondCounter();
        structureChanged();
        masterFader.setValue (console.master->faderDb.load(), juce::dontSendNotification);
        busComp->refresh(); refreshMixTape();
        if (auto* w = getTopLevelComponent()) w->setName (edition::title());
        flash ("New project");
    }

    void saveSessionAs()
    {
        if (console.deck.isRecording()) { info ("Save as", "Stop recording before saving."); return; }
        const auto start = edition::documents().getChildFile ("Sessions");
        start.createDirectory();
        sessionChooser = std::make_unique<juce::FileChooser> ("Save the session as (type a name for its new folder)", start.getChildFile ("New session"), "*");
        sessionChooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles, [this] (const juce::FileChooser& fc)
        {
            const auto picked = fc.getResult();
            if (picked == juce::File()) return;
            const auto dir = picked.hasFileExtension ("mdaw") ? picked.getParentDirectory() : picked.withFileExtension ({});
            const auto file = dir.getChildFile (session::kFileName);
            flash ("Saving as " + dir.getFileName() + "...");
            juce::String err;
            if (! session::saveAs (console, inserts, file, err)) { info ("Save as", err); return; }
            juce::StringArray warnings;
            if (! session::load (console, inserts, file, err, warnings)) { info ("Save as", "Saved, but could not open the copy: " + err); return; }
            history.reset();
            sessionFile = file;
            sessionNamed = true;
            saveDeskList (file);
            addRecent (file);
            lastSave = juce::Time::getMillisecondCounter();
            structureChanged();
            flash ("Saved as " + dir.getFileName() + " (you are working in the new session now)");
            if (auto* w = getTopLevelComponent()) w->setName (edition::title() + " - " + dir.getFileName());
            if (! warnings.isEmpty()) info ("Saved as, with problems", warnings.joinIntoString ("\n"));
        });
    }

    // Clean up: recordings in the reel folder that no take uses (now, or after an undo or redo) go to the Recycle Bin,
    // after a yes. They can be brought back from there.
    void cleanUpRecordings()
    {
        if (console.deck.isRecording()) { info ("Clean up", "Stop recording first."); return; }
        const auto unused = session::unusedRecordings (console);
        const auto undoOnly = session::undoOnlyRecordings (console);
        if (unused.isEmpty() && undoOnly.isEmpty()) { info ("Clean up", "Every recording in the reel folder is in use. Nothing to clean up."); return; }
        auto sizeOf = [] (const juce::Array<juce::File>& a) { juce::int64 b = 0; for (auto& f : a) b += f.getSize(); return juce::File::descriptionOfSizeInBytes (b); };
        auto listOf = [] (const juce::Array<juce::File>& a)
        {
            juce::String list;
            for (int i = 0; i < std::min (8, a.size()); ++i) list << "\n  " << a[i].getFileName();
            if (a.size() > 8) list << "\n  ... and " << (a.size() - 8) << " more";
            return list;
        };
        auto count = [] (int n) { return juce::String (n) + (n == 1 ? " recording" : " recordings"); };
        auto trash = [this] (juce::Array<juce::File> files, bool endUndo)
        {
            if (endUndo) console.deck.clearHistory(), history.reset();
            const auto keep = console.deck.filesOnTape();
            const auto stillUsed = endUndo ? std::set<juce::String>() : console.deck.filesInUse();
            int moved = 0;
            for (auto& f : files)
            {
                if (keep.count (f.getFullPathName()) != 0 || stillUsed.count (f.getFullPathName()) != 0) continue;   // used again since the question
                if (f.moveToTrash()) ++moved;
            }
            flash (juce::String (moved) + (moved == 1 ? " recording" : " recordings") + " moved to the Recycle Bin");
        };
        juce::String text;
        if (! unused.isEmpty())
            text << count (unused.size()) << " (" << sizeOf (unused) << ") in " << console.deck.reelFolder().getFileName()
                 << " are not used by any take, by any step you could undo, or by a saved version of the session:" << listOf (unused) << "\n\n";
        if (undoOnly.isEmpty())
        {
            juce::AlertWindow::showOkCancelBox (juce::MessageBoxIconType::QuestionIcon, "Clean up unused recordings",
                text + "Move them to the Recycle Bin? You can restore them from there.", "Move to the Recycle Bin", "Cancel", this,
                juce::ModalCallbackFunction::create ([unused, trash] (int r) { if (r != 0) trash (unused, false); }));
            return;
        }
        text << count (undoOnly.size()) << " (" << sizeOf (undoOnly) << ") are off the tracks but kept for undo: the separate takes from before a join, "
                "a punch you threw away, takes you deleted." << listOf (undoOnly)
             << "\n\nTaking those too ends undo and redo for the tape: once they are gone, Ctrl Z cannot bring those takes back. "
                "Everything goes to the Recycle Bin, so files can still be restored from there by hand.";
        juce::AlertWindow::showYesNoCancelBox (juce::MessageBoxIconType::QuestionIcon, "Clean up the session", text,
            unused.isEmpty() ? juce::String ("Clean up all of it") : juce::String ("All of it"),
            unused.isEmpty() ? juce::String ("Keep them for now") : juce::String ("Only the unused ones"), "Cancel", this,
            juce::ModalCallbackFunction::create ([unused, undoOnly, trash] (int r)
            {
                if (r == 1) { auto all = unused; all.addArray (undoOnly); trash (all, true); }
                else if (r == 2 && ! unused.isEmpty()) trash (unused, false);
            }));
    }

    // Export: the project with only what it uses, in a new folder of its own (to move to another computer or archive)
    void exportProjectFolder()
    {
        if (console.deck.isRecording()) { info ("Export", "Stop recording first."); return; }
        const auto start = edition::documents().getChildFile ("Exports");
        start.createDirectory();
        const auto suggested = start.getChildFile ((sessionNamed ? sessionFile.getParentDirectory().getFileName() : juce::String ("Project")) + " export");
        sessionChooser = std::make_unique<juce::FileChooser> ("Export the project to a new folder (type a name for it)", suggested, "*");
        sessionChooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles, [this] (const juce::FileChooser& fc)
        {
            const auto picked = fc.getResult();
            if (picked == juce::File()) return;
            const auto dir = picked.hasFileExtension ("mdaw") ? picked.getParentDirectory() : picked.withFileExtension ({});
            juce::AlertWindow::showYesNoCancelBox (juce::MessageBoxIconType::QuestionIcon, "Export",
                "Include the bounces (your mixdowns) in the export?", "With bounces", "Without", "Cancel", this,
                juce::ModalCallbackFunction::create ([this, dir] (int r)
                {
                    if (r == 0) return;
                    flash ("Exporting to " + dir.getFileName() + "...");
                    juce::String err; int copied = 0;
                    if (! session::exportProject (console, inserts, dir, r == 1, err, copied)) { info ("Export", err); return; }
                    flash ("Exported " + juce::String (copied) + " files to " + dir.getFullPathName() + " (you are still working in this session)");
                    dir.revealToUser();
                }));
        });
    }

    // Export as one file: the export above, packed into a .mdawpack that opens on any computer with the DAW installed
    // (Open, or a double-click). The session keeps saving in its own folder as always; this is a copy to carry.
    void exportProjectPack()
    {
        if (console.deck.isRecording()) { info ("Export", "Stop recording first."); return; }
        const auto start = edition::documents().getChildFile ("Exports");
        start.createDirectory();
        const auto name = sessionNamed ? sessionFile.getParentDirectory().getFileName() : juce::String ("Project");
        sessionChooser = std::make_unique<juce::FileChooser> ("Export the session as one file", start.getChildFile (name + session::kPackExtension), juce::String ("*") + session::kPackExtension);
        sessionChooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles | juce::FileBrowserComponent::warnAboutOverwriting,
                                     [this] (const juce::FileChooser& fc)
        {
            auto out = fc.getResult();
            if (out == juce::File()) return;
            out = out.withFileExtension (session::kPackExtension);
            const auto unused = session::unusedRecordings (console).size() + session::undoOnlyRecordings (console).size();
            auto go = [safe = juce::Component::SafePointer<MainComponent> (this), out]
            {
                if (safe == nullptr) return;
                safe->flash ("Packing the session into " + out.getFileName() + "...");
                juce::MessageManager::callAsync ([safe, out]
                {
                    if (safe == nullptr) return;
                    const auto tmp = juce::File::getSpecialLocation (juce::File::tempDirectory).getNonexistentChildFile ("mdaw-pack", {}, false)
                                         .getChildFile (out.getFileNameWithoutExtension());
                    juce::String err; int copied = 0;
                    const bool ok = session::exportProject (safe->console, safe->inserts, tmp, false, err, copied) && session::pack (tmp, out, err);
                    tmp.getParentDirectory().deleteRecursively();
                    if (! ok) { info ("Export", err); return; }
                    safe->flash ("Exported the session to " + out.getFullPathName() + " (" + juce::File::descriptionOfSizeInBytes (out.getSize())
                                 + "; you are still working in this session)");
                    out.revealToUser();
                });
            };
            if (unused == 0) { go(); return; }
            juce::AlertWindow::showYesNoCancelBox (juce::MessageBoxIconType::QuestionIcon, "Export",
                "Only what the session uses goes into the file, so unused recordings are left out either way.\n\n"
                "Clean up the session folder first as well? (You can do that any time from the menu.)",
                "Export", "Clean up first", "Cancel", this,
                juce::ModalCallbackFunction::create ([safe = juce::Component::SafePointer<MainComponent> (this), go] (int r)
                {
                    if (safe == nullptr || r == 0) return;
                    if (r == 2) safe->cleanUpRecordings();
                    else go();
                }));
        });
    }

    // ---- auto save: every autoMinutes (0 = off), remembered between runs ----
    juce::TextButton autoB { "Auto save" };
    int autoMinutes = 5;
    juce::uint32 lastSave = juce::Time::getMillisecondCounter();
    bool autoWaiting = false;   // the interval passed while recording: save as soon as the tape stops

    static juce::File autoFile() { return stateFile().getSiblingFile ("autosave.txt"); }
    static int loadAutoSave() { const auto t = autoFile().loadFileAsString().trim(); return t.isEmpty() ? 5 : juce::jlimit (0, 60, t.getIntValue()); }

    void setAutoSave (int minutes)
    {
        autoMinutes = minutes;
        autoB.setButtonText (minutes == 0 ? juce::String ("Auto save off") : "Auto save " + juce::String (minutes) + " min");
        autoFile().getParentDirectory().createDirectory();
        autoFile().replaceWithText (juce::String (minutes));
        lastSave = juce::Time::getMillisecondCounter();
    }

    void autoSaveMenu()
    {
        juce::PopupMenu m;
        m.addSectionHeader ("Save the session automatically");
        m.addItem (1000, "Off", true, autoMinutes == 0);
        for (int v : { 1, 2, 5, 10, 15, 30 }) m.addItem (v, "Every " + juce::String (v) + (v == 1 ? " minute" : " minutes"), true, autoMinutes == v);
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&autoB), [this] (int r)
        {
            if (r == 1000) setAutoSave (0);
            else if (r > 0) setAutoSave (r);
        });
    }

    // from the timer
    void autoSaveTick()
    {
        if (autoMinutes <= 0) return;
        const auto now = juce::Time::getMillisecondCounter();
        if (! autoWaiting && now - lastSave < (juce::uint32) autoMinutes * 60000u) return;
        if (console.deck.isRecording()) { autoWaiting = true; return; }
        autoWaiting = false;
        lastSave = now;
        // a new session with nothing in it yet is not worth a folder of its own
        if (sessionFile == juce::File() && console.deck.lastSample() == 0) return;
        if (juce::ModalComponentManager::getInstance()->getNumModalComponents() > 0) { lastSave = now - (juce::uint32) autoMinutes * 60000u + 5000u; return; }
        if (sessionFile == juce::File()) sessionFile = session::folderFor (console).getChildFile (session::kFileName);
        juce::String err;
        if (session::save (console, inserts, sessionFile, err))
        {
            saveDeskList (sessionFile, false);
            flash ("Auto saved at " + juce::Time::getCurrentTime().toString (false, true, false));
            if (auto* w = getTopLevelComponent()) w->setName (edition::title() + " - " + sessionFile.getParentDirectory().getFileName());
        }
        else flash ("Auto save failed: " + err);
    }

    void openSession()
    {
        if (console.deck.isRecording()) { info ("Open", "Stop recording before opening a session."); return; }
        const auto start = edition::documents().getChildFile ("Sessions");
        sessionChooser = std::make_unique<juce::FileChooser> ("Open a session", start, juce::String ("*.mdaw;*") + session::kPackExtension);
        sessionChooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [this] (const juce::FileChooser& fc)
        {
            openSessionFile (fc.getResult());
        });
    }

public:
    // opens a session file: from Open, or a .mdaw file double-clicked in Explorer (the installer links them to the app)
    // Any project opens on any desk: one mixed on another desk asks whether to open it on this one (the strips read
    // their settings this desk's way, and the project keeps the desk it is saved with) or on the desk it was mixed on.
    void openSessionFile (const juce::File& f)
    {
        if (! f.existsAsFile()) return;
        if (console.deck.isRecording()) { info ("Open", "Stop recording before opening a session."); return; }
        if (f.hasFileExtension (session::kPackExtension))   // a session in one file: unpacked into Sessions, then opened there
        {
            juce::String err;
            const auto inner = session::unpack (f, edition::documents().getChildFile ("Sessions"), err);
            if (inner == juce::File()) { info ("Open", err); return; }
            flash ("Unpacked " + f.getFileName() + " into " + inner.getParentDirectory().getFullPathName());
            openSessionFile (inner);
            return;
        }
        int mixedOn = -1;
        {
            juce::XmlDocument doc (f);
            if (auto top = doc.getDocumentElement (true); top != nullptr && top->hasTagName ("ModularDawSession"))
                mixedOn = juce::jlimit (0, mdaw::GraphiteStrip::kModels - 1, top->getIntAttribute ("console", Console::kDefaultModel));
        }
        const int here = console.model;
        if (mixedOn < 0 || mixedOn == here) { openSessionOn (f, -1); return; }
        if (edition::singleDesk) { openSessionOn (f, edition::deskModel); return; }   // a desk's own program opens everything on itself
        const auto hereName = graphite::theme (here).name, thereName = graphite::theme (mixedOn).name;
        juce::AlertWindow::showYesNoCancelBox (juce::MessageBoxIconType::QuestionIcon, "Open " + f.getFileNameWithoutExtension(),
            f.getFileNameWithoutExtension() + " was mixed on the " + thereName + ".\n\n"
            "Open it on this desk, the " + hereName + "? Every strip keeps its settings and reads them the " + hereName
            + "'s way, and the fader levels, sends, plugins and takes stay as they are. It is saved on the " + hereName + " from then on.\n\n"
            "Or open it on the " + thereName + ", the way it was mixed.",
            "Open on the " + hereName, "Open on the " + thereName, "Cancel", this,
            juce::ModalCallbackFunction::create ([safe = juce::Component::SafePointer<MainComponent> (this), f, here] (int r)
            {
                if (safe == nullptr || r == 0) return;
                safe->openSessionOn (f, r == 1 ? here : -1);
            }));
    }
private:
    void openSessionOn (const juce::File& f, int onModel)
    {
        if (console.deck.isRecording()) { info ("Open", "Stop recording before opening a session."); return; }
        juce::String err; juce::StringArray warnings;
        if (! session::load (console, inserts, f, err, warnings)) { info ("Open", err); return; }
        if (onModel >= 0 && onModel != console.model)
        {
            const auto was = graphite::theme (console.model).name;
            console.setModel (onModel);
            flash ("Opened on the " + graphite::theme (onModel).name + " (it was mixed on the " + was + ")");
        }
        if (! kWith500)
        {
            bool used = false;
            for (auto& u : console.lunchbox) used = used || (u.rack != nullptr && ! u.rack->empty());
            if (used) warnings.add ("It has modules in the 500 lunchbox from Ridgeline 16. They are kept and still play where they are patched, but you can only change them in Ridgeline 16.");
        }
        if (welcome != nullptr && welcome->isVisible() && welcome->onClose) welcome->onClose();   // a double-clicked session: the opening card goes
        matchSessionRate();
        history.reset();
        sessionFile = f;
        sessionNamed = true;
        addRecent (f);
        structureChanged();
        if (auto* w = getTopLevelComponent()) w->setName (edition::title() + " - " + f.getParentDirectory().getFileName());
        if (! inserts.missing.empty()) showMissing();   // its own window says what is missing and the ways on
        if (warnings.size() > (int) inserts.missing.size()) info ("Opened with problems", warnings.joinIntoString ("\n"));
        offerOriginalsBack();
        if (! deskMode()) juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<MainComponent> (this), f]
        {
            if (safe != nullptr) safe->reopenDesks (f);   // a linked project: its other desks open again
        });
    }
private:

    static void info (const juce::String& title, const juce::String& msg)
    {
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, title, msg);
    }
    juce::Label clock;
    // the song clock (SongClock.h), the big one in its own window, and where the copies of duplicated sections end
    SongClock songClock;
    std::vector<SongClock::Mark> clockMarks;
    juce::uint32 clockFlashUntil = 0;
    struct BigClockWindow final : juce::DocumentWindow
    {
        BigClockWindow() : DocumentWindow ("Song clock", juce::Colour (0xff0b0e10), closeButton | minimiseButton)
        {
            setUsingNativeTitleBar (true);
            setContentNonOwned (&face, false);
            setResizable (true, true);
            setResizeLimits (520, 200, 3000, 1400);
            centreWithSize (980, 340);
            setAlwaysOnTop (true);
            darkTitleBar (*this);
        }
        void closeButtonPressed() override { setVisible (false); }
        SongClock face { true };
    };
    std::unique_ptr<BigClockWindow> bigClock;

    // which reading the clocks show large: bars (the default) or time; remembered on this computer
    static juce::File clockFile() { return edition::dataFolder().getChildFile ("clock.txt"); }
    static bool loadClockTimeLarge() { return clockFile().loadFileAsString().trim() == "time"; }
    void setClockTimeLarge (bool t)
    {
        songClock.setTimeLarge (t);
        if (bigClock != nullptr) bigClock->face.setTimeLarge (t);
        clockFile().getParentDirectory().createDirectory();
        clockFile().replaceWithText (t ? "time" : "bars");
    }

    void showBigClock()
    {
        if (bigClock == nullptr)
        {
            bigClock = std::make_unique<BigClockWindow>();
            bigClock->face.onLocate = [this] (int64_t at) { tapeLocate (at); };
            bigClock->face.onClear = [this] { clockMarks.clear(); pushClockMarks(); };
            bigClock->face.onSwap = [this] (bool t) { setClockTimeLarge (t); };
            bigClock->face.setTimeLarge (songClock.isTimeLarge());
            pushClockMarks();
        }
        bigClock->setVisible (true);
        bigClock->toFront (true);
    }

    // ---- TheUmbrella, the NAM capture tool (UmbrellaView.h) ----
    umbrella::DevicePass umbrellaIo;   // the audio callback hands it every block while it is working
    std::unique_ptr<umbrella::Window> umbrellaWindow;
    void showUmbrella()
    {
        if (umbrellaWindow == nullptr)
        {
            umbrellaWindow = std::make_unique<umbrella::Window> (inserts, deviceManager, umbrellaIo);
            umbrellaWindow->view.stopTape = [this] { console.deck.stop(); };
            umbrellaWindow->view.tracks = [this]
            {
                std::vector<umbrella::View::Track> v;
                for (auto& sec : console.sections)
                    for (size_t k = 0; k < sec.channels.size(); ++k)
                        if (auto& ch = sec.channels[k]; ! ch.rack->empty())
                            v.push_back ({ juce::String (sec.name) + " " + juce::String ((int) k + 1) + (ch.label.empty() ? "" : "   " + juce::String (ch.label)), ch.rack.get() });
                for (auto& t : console.instruments) if (! t.rack->empty()) v.push_back ({ juce::String (t.name), t.rack.get() });
                for (auto& b : console.buses) if (! b.rack->empty()) v.push_back ({ juce::String (b.name), b.rack.get() });
                if (! console.masterRack->empty()) v.push_back ({ "Master", console.masterRack.get() });
                return v;
            };
        }
        umbrellaWindow->setVisible (true);
        darkTitleBar (*umbrellaWindow);
        umbrellaWindow->toFront (true);
    }

    void pushClockMarks()
    {
        songClock.setMarks (clockMarks, clockFlashUntil);
        if (bigClock != nullptr) bigClock->face.setMarks (clockMarks, clockFlashUntil);
    }

    // a section was duplicated on the reel: the clock marks where the new copy ends (quarter notes)
    void markCopyEnd (double endQuarters)
    {
        const int n = clockMarks.empty() ? 1 : clockMarks.back().number + 1;
        clockMarks.push_back ({ endQuarters, n });
        if (clockMarks.size() > 64) clockMarks.erase (clockMarks.begin());
        clockFlashUntil = juce::Time::getMillisecondCounter() + 8000;
        pushClockMarks();
    }

    void tapeLocate (int64_t at)
    {
        if (deskMode()) return;   // a linked desk follows its host's tape
        console.deck.locate (at);
        updateTransport();
    }
    int blink = 0;

    // ---- the modules: the reel and the outboard rack, each in its housing, docked in this window or detached into
    // its own (Detach / Dock on the frame). Which are out, where, and how big are remembered between runs. ----
    struct ModuleWindow final : juce::DocumentWindow
    {
        explicit ModuleWindow (const juce::String& name) : juce::DocumentWindow (name, juce::Colour (0xff0d0e10), juce::DocumentWindow::allButtons)
        {
            setUsingNativeTitleBar (true);
            setResizable (true, false);
            setResizeLimits (360, 200, 8000, 6000);
        }
        std::function<void()> onClose;
        std::function<bool (const juce::KeyPress&)> onKey;
        void closeButtonPressed() override { if (onClose) onClose(); }
        bool keyPressed (const juce::KeyPress& k) override { return onKey != nullptr && onKey (k); }
        void visibilityChanged() override { juce::DocumentWindow::visibilityChanged(); darkTitleBar (*this); }
    };

    // a window with the system's title bar: its bounds are the inside, and the title bar and borders sit outside them.
    // Keep the whole thing, title bar included, inside the screen's work area so it can always be grabbed and moved.
    static void keepOnScreen (juce::DocumentWindow& w)
    {
        auto b = w.getBounds();
        auto* d = juce::Desktop::getInstance().getDisplays().getDisplayForRect (b);
        if (d == nullptr) d = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay();
        if (d == nullptr) return;
        juce::BorderSize<int> frame;
        if (w.isUsingNativeTitleBar())
        {
            frame = juce::BorderSize<int> (32, 8, 8, 8);   // a fair guess until the system tells us
            if (auto* peer = w.getPeer())
                if (auto f = peer->getFrameSizeIfPresent()) frame = *f;
        }
        const auto room = frame.subtractedFrom (d->userArea);
        if (room.isEmpty()) return;
        b.setSize (std::min (b.getWidth(), room.getWidth()), std::min (b.getHeight(), room.getHeight()));
        b = b.constrainedWithin (room);
        if (b != w.getBounds()) w.setBounds (b);
    }
    static void keepOnScreenSoon (juce::DocumentWindow& w)
    {
        keepOnScreen (w);
        juce::Component::SafePointer<juce::DocumentWindow> sp (&w);
        juce::MessageManager::callAsync ([sp] { if (sp != nullptr && sp->isVisible()) keepOnScreen (*sp); });   // once the frame is known
    }

    struct Module
    {
        std::unique_ptr<ModuleFrame> frame;
        std::unique_ptr<ModuleWindow> window;
        bool shown = false, docked = true;
        juce::Rectangle<int> windowBounds, beforeEdit;
        juce::String name;
    };
    // a bar between two docked modules: drag it to share the room between them; let go and it snaps to the nearest
    // set place (a quarter, a third, half...), so the modules always sit square
    struct Divider final : juce::Component, juce::SettableTooltipClient
    {
        const bool vertical;   // a standing bar, dragged left and right
        std::function<void (juce::Point<int> inParent)> onDrag;
        std::function<void()> onRelease;
        bool dragging = false;
        Divider (bool isVertical, const juce::String& tip) : vertical (isVertical)
        {
            setMouseCursor (vertical ? juce::MouseCursor::LeftRightResizeCursor : juce::MouseCursor::UpDownResizeCursor);
            setTooltip (tip + " (it snaps into place when you let go)");
        }
        void paint (juce::Graphics& g) override
        {
            g.setColour (juce::Colour (dragging ? 0xff3a3f45 : 0xff2a2d31));
            g.fillRect (getLocalBounds().reduced (vertical ? 2 : 0, vertical ? 0 : 2));
            g.setColour (juce::Colour (dragging ? 0xffe0a070 : 0xffb87333));
            const auto c = getLocalBounds().getCentre().toFloat();
            for (int i = -1; i <= 1; ++i)
                g.fillEllipse (c.x + (vertical ? 0.0f : (float) i * 10) - 1.5f, c.y + (vertical ? (float) i * 10 : 0.0f) - 1.5f, 3, 3);
        }
        void mouseDown (const juce::MouseEvent&) override { dragging = true; repaint(); }
        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (onDrag && getParentComponent() != nullptr) onDrag (e.getEventRelativeTo (getParentComponent()).getPosition());
        }
        void mouseUp (const juce::MouseEvent&) override { dragging = false; repaint(); if (onRelease) onRelease(); }
    };

    static float snapTo (float v, std::initializer_list<float> stops)
    {
        float best = v, dist = 10.0f;
        for (float s : stops) if (std::abs (s - v) < dist) { dist = std::abs (s - v); best = s; }
        return best;
    }
    // the console's strips (the scrolling frame) inside its desk; the desk docks here or goes to a window of its own
    struct Holder final : juce::Component
    {
        std::function<void()> onResize;
        void resized() override { if (onResize) onResize(); }
    } deskHolder;
    Module reelModule, rackModule, mainModule, consoleModule;
    std::unique_ptr<juce::DocumentWindow> busCompWindow;
    // the main output's controls, in its frame (docked in the row, or in a window of its own at the right of the screen)
    struct MainPanel final : juce::Component
    {
        std::function<void()> onResize;
        juce::Rectangle<int> label;
        void resized() override { if (onResize) onResize(); }
        void paint (juce::Graphics& g) override
        {
            g.setColour (juce::Colour (0xff8a9099));
            g.setFont (12.0f);
            g.drawText ("Master", label, juce::Justification::centred);
        }
    } mainPanel;
    std::unique_ptr<ReelView> reelView;
    std::unique_ptr<RackModule> rack;
    // ---- the module layout: two rows of modules, each module in any place ----
    // The top row starts Console, Main output, Reel; the bottom row Patchbay, Rack. Grab a module by its grip (the
    // tab at its top left corner) and drop it on another: in the middle of it they swap places, near its left or
    // right edge it goes in beside it (into that row). The bars between modules drag to share the room, and snap to
    // a quarter, a third, a half... when let go. A module that is hidden or detached leaves its place empty.
    // kWith500 (Edition.h): when false the 500 lunchbox isn't shown or offered; its code and engine slots stay
    enum class Mod { console, mainOut, reel, bay, rack, lunchbox };
    static constexpr std::array<Mod, 6> allMods { Mod::console, Mod::mainOut, Mod::reel, Mod::bay, Mod::rack, Mod::lunchbox };
    static juce::String modName (Mod m)
    {
        switch (m) { case Mod::console: return "Console"; case Mod::mainOut: return "Main output"; case Mod::reel: return "Reel";
                     case Mod::bay: return "Patchbay"; case Mod::rack: return "Rack"; case Mod::lunchbox: return "500 lunchbox"; }
        return {};
    }
    static juce::String modKey (Mod m)
    {
        switch (m) { case Mod::console: return "console"; case Mod::mainOut: return "main"; case Mod::reel: return "reel";
                     case Mod::bay: return "bay"; case Mod::rack: return "rack"; case Mod::lunchbox: return "five"; }
        return {};
    }
    std::array<std::vector<Mod>, 2> rows { std::vector<Mod> { Mod::console, Mod::reel, Mod::mainOut }, std::vector<Mod> { Mod::bay, Mod::lunchbox, Mod::rack } };
    std::map<Mod, float> weight { { Mod::console, 1.0f }, { Mod::reel, 1.0f }, { Mod::bay, 2.0f }, { Mod::rack, 1.0f }, { Mod::lunchbox, 1.0f } };
    std::map<Mod, juce::Rectangle<int>> placed;   // where each module sits now (the shown ones)
    float bottomShare = 0.32f;                    // of the modules' height, for the bottom row
    int transportSlot = 0;                        // the transport's band: 0 above the rows, 1 between, 2 below
    static constexpr int kBand = 58;
    juce::Rectangle<int> transportArea;
    static constexpr int kMainWidth = 230, kGap = 8;

    bool shownMod (Mod m) const
    {
        switch (m)
        {
            case Mod::console: return consoleModule.frame == nullptr || (consoleModule.shown && consoleModule.docked);
            case Mod::mainOut: return mainModule.frame == nullptr || mainModule.docked;
            case Mod::reel: return reelModule.frame != nullptr && reelModule.shown && reelModule.docked;
            case Mod::rack: return rackModule.frame != nullptr && rackModule.shown && rackModule.docked;
            case Mod::bay:  return bayB.getToggleState();
            case Mod::lunchbox: return kWith500 && fiveB.getToggleState();
        }
        return false;
    }
    static int minWidth (Mod m) { return m == Mod::console ? 260 : m == Mod::reel ? 280 : 200; }

    // a bar between two modules in a row, or between the rows
    struct Bar { std::unique_ptr<Divider> divider; int row = 0, boundary = 0; };
    std::vector<Bar> bars;
    std::unique_ptr<Divider> rowBar;
    juce::Rectangle<int> modulesArea, rowArea[2];

    std::vector<Mod> shownRow (int row) const
    {
        std::vector<Mod> v;
        for (auto m : rows[(size_t) row]) if (shownMod (m)) v.push_back (m);
        return v;
    }

    void layoutModules (juce::Rectangle<int> r)
    {
        // the transport's band: above the rows, between them or below them
        r.removeFromTop (2);
        transportArea = {};
        if (transportSlot == 0) { transportArea = r.removeFromTop (kBand); r.removeFromTop (4); }
        if (transportSlot == 2) { transportArea = r.removeFromBottom (kBand); r.removeFromBottom (4); }
        modulesArea = r;
        placed.clear();
        for (auto& b : bars) b.divider->setVisible (false);
        const auto top = shownRow (0), bottom = shownRow (1);
        rowArea[0] = rowArea[1] = {};
        rowBar->setVisible (! top.empty() && ! bottom.empty());
        if (! top.empty() && ! bottom.empty())
        {
            const int h = std::clamp (juce::roundToInt (bottomShare * (float) r.getHeight()), 110, std::max (110, r.getHeight() - 260));
            rowArea[1] = r.removeFromBottom (h);
            if (transportSlot == 1) { r.removeFromBottom (4); transportArea = r.removeFromBottom (kBand); }
            rowBar->setBounds (r.removeFromBottom (kGap));
            rowArea[0] = r;
        }
        else
        {
            if (transportSlot == 1) { transportArea = r.removeFromBottom (kBand); r.removeFromBottom (4); }
            rowArea[top.empty() ? 1 : 0] = r;
        }
        transportGrip->setBounds (transportArea.getX() + 6, transportArea.getY() + 2, 100, 16);
        transportGrip->setVisible (true);
        layoutTransport (transportArea.withTrimmedLeft (8).withTrimmedTop (18).reduced (4, 2));
        size_t used = 0;
        for (int row = 0; row < 2; ++row)
        {
            const auto mods = row == 0 ? top : bottom;
            if (mods.empty()) continue;
            auto area = rowArea[row];
            // the main output keeps its width; the others share the rest by their weights, none narrower than it
            // can work at (so a module can't end up a sliver), and the last of them takes what rounding leaves
            const int n = (int) mods.size();
            std::vector<int> widths ((size_t) n, 0);
            std::vector<char> pinned ((size_t) n, 0);
            int fixed = 0, lastFlex = -1;
            for (int k = 0; k < n; ++k) { if (mods[(size_t) k] == Mod::mainOut) { widths[(size_t) k] = kMainWidth; fixed += kMainWidth; pinned[(size_t) k] = 1; } else lastFlex = k; }
            const int flexRoom = std::max (0, area.getWidth() - fixed - kGap * (n - 1));
            for (int pass = 0; pass < n; ++pass)
            {
                int room = flexRoom; float total = 0;
                for (int k = 0; k < n; ++k)
                {
                    if (mods[(size_t) k] == Mod::mainOut) continue;
                    if (pinned[(size_t) k]) room -= widths[(size_t) k]; else total += weight[mods[(size_t) k]];
                }
                bool again = false;
                for (int k = 0; k < n; ++k)
                {
                    if (pinned[(size_t) k]) continue;
                    const auto m = mods[(size_t) k];
                    widths[(size_t) k] = juce::roundToInt ((float) std::max (0, room) * weight[m] / std::max (0.001f, total));
                    if (widths[(size_t) k] < minWidth (m)) { widths[(size_t) k] = minWidth (m); pinned[(size_t) k] = 1; again = true; }
                }
                if (! again) break;
            }
            if (lastFlex >= 0)
            {
                int sum = 0; for (int k = 0; k < n; ++k) if (k != lastFlex) sum += widths[(size_t) k];
                widths[(size_t) lastFlex] = std::max (0, area.getWidth() - kGap * (n - 1) - sum);
            }
            else area.removeFromLeft (std::max (0, area.getWidth() - fixed - kGap * (n - 1)));   // only the main output: at the right
            for (size_t k = 0; k < mods.size(); ++k)
            {
                const auto m = mods[k];
                const int w = widths[k];
                placed[m] = area.removeFromLeft (std::min (w, area.getWidth()));
                if (k + 1 < mods.size())
                {
                    if (used == bars.size())
                    {
                        bars.push_back ({ std::make_unique<Divider> (true, "Drag to share the room between the modules either side"), 0, 0 });
                        auto* bar = &bars.back();
                        bar->divider->onDrag = [this, idx = used] (juce::Point<int> p) { dragBar (idx, p.x, false); };
                        bar->divider->onRelease = [this, idx = used] { dragBar (idx, bars[idx].divider->getBounds().getCentreX(), true); };
                        addChildComponent (*bar->divider);
                    }
                    auto& bar = bars[used++];
                    bar.row = row; bar.boundary = (int) k;
                    bar.divider->setBounds (area.removeFromLeft (kGap));
                    bar.divider->setVisible (true);
                }
            }
        }
        placeModules();
    }

    // moves the boundary after module `boundary` of a row to x; on release it snaps to a set place
    void dragBar (size_t idx, int x, bool release)
    {
        if (idx >= bars.size()) return;
        const auto& bar = bars[idx];
        const auto mods = shownRow (bar.row);
        const auto area = rowArea[bar.row];
        if (area.getWidth() <= 0 || bar.boundary + 1 >= (int) mods.size()) return;
        if (release)
        {
            float f = (float) (x - area.getX()) / (float) area.getWidth();
            f = snapTo (f, { 0.25f, 1.0f / 3, 0.5f, 2.0f / 3, 0.75f });
            x = area.getX() + juce::roundToInt (f * (float) area.getWidth());
        }
        // the nearest resizable module on each side gives or takes the room
        int left = bar.boundary, right = bar.boundary + 1;
        while (left >= 0 && mods[(size_t) left] == Mod::mainOut) --left;
        while (right < (int) mods.size() && mods[(size_t) right] == Mod::mainOut) ++right;
        if (left < 0 || right >= (int) mods.size()) return;
        const auto L = mods[(size_t) left], R = mods[(size_t) right];
        const int now = bars[idx].divider->getBounds().getCentreX();
        const int wl = placed[L].getWidth(), wr = placed[R].getWidth();
        const int delta = std::clamp (x - now, minWidth (L) - wl, wr - minWidth (R));
        if (wl + wr <= 0) return;
        const float sum = weight[L] + weight[R];
        weight[L] = sum * (float) (wl + delta) / (float) (wl + wr);
        weight[R] = sum - weight[L];
        resized();
        if (release) saveLayout();
    }

    // inside the main output's chassis: bus comp, the master insert, the master fader and meter
    void layoutMainPanel()
    {
        auto masterArea = mainPanel.getLocalBounds().reduced (2, 4);
        if (masterArea.isEmpty()) return;
        {
            // the bus compressor as tall as it likes, but the master fader keeps at least 180 pixels
            const int want = busComp->idealHeight (masterArea.getWidth());
            const int h = std::max (190, std::min (want, masterArea.getHeight() - 76 - 180));
            busComp->setBounds (masterArea.removeFromTop (h));
        }
        masterArea.removeFromTop (6);
        if (masterInsert != nullptr)
        {
            masterInsert->plateView().setBounds (masterArea.removeFromTop (70).reduced (2, 0));
            masterArea.removeFromTop (6);
            if (masterInsert->expanded())   // the plugin full size over the modules
            {
                const auto want = masterInsert->wanted();
                auto room = modulesArea.reduced (16);
                masterInsert->panelView().setBounds (juce::Rectangle<int> (std::min (want.x, room.getWidth()), std::min (want.y, room.getHeight())).withCentre (room.getCentre()));
                masterInsert->panelView().toFront (false);
            }
        }
        mainMeter->setBounds (masterArea.removeFromRight (std::min (76, masterArea.getWidth() / 2)));
        masterArea.removeFromRight (4);
        mainPanel.label = masterArea.removeFromTop (22);
        {
            auto row = masterArea.removeFromBottom (22);
            monoB.setBounds (row.removeFromLeft (std::min (52, row.getWidth() / 2)));
            row.removeFromLeft (3);
            corrMeter.setBounds (row);
            masterArea.removeFromBottom (4);
        }
        safetyLamp->setBounds (masterArea.removeFromBottom (20));
        masterArea.removeFromBottom (3);
        mixTapeB.setBounds (masterArea.removeFromBottom (20));
        if (u47B.isVisible())   // the output stages, after the Fetzer, in signal order top to bottom (U47, then radio)
            for (auto p : { std::pair<juce::TextButton*, juce::Slider*> { &radioB, &radioK }, std::pair<juce::TextButton*, juce::Slider*> { &u47B, &u47K } })
            {
                masterArea.removeFromBottom (2);
                auto row = masterArea.removeFromBottom (26);
                p.second->setBounds (row.removeFromRight (26));
                row.removeFromRight (2);
                if (p.second == &radioK) { radioAmtK.setBounds (row.removeFromRight (26)); row.removeFromRight (2); }
                p.first->setBounds (row.withSizeKeepingCentre (row.getWidth(), 20));
            }
        if (bookendsB.isVisible())   // just after the fader, like the Fetzer, with its Push beside it
        {
            masterArea.removeFromBottom (3);
            auto row = masterArea.removeFromBottom (20);
            pushB.setBounds (row.removeFromRight (row.getWidth() * 2 / 5));
            row.removeFromRight (2);
            bookendsB.setBounds (row);
        }
        masterArea.removeFromBottom (4);
        masterFader.setBounds (masterArea);
        mainPanel.repaint();
    }

    void placeModules()
    {
        auto at = [this] (Mod m) { auto it = placed.find (m); return it == placed.end() ? juce::Rectangle<int>() : it->second; };
        // the console's strips in their desk
        deskArea = at (Mod::console);
        if (shownMod (Mod::console)) consoleModule.frame->setBounds (deskArea);   // the strips in their desk
        sizeFrame();
        // the main output: in its chassis here, or out in its own window
        mainArea = at (Mod::mainOut);
        if (shownMod (Mod::mainOut)) mainModule.frame->setBounds (mainArea);
        layoutMainPanel();
        if (shownMod (Mod::reel)) reelModule.frame->setBounds (at (Mod::reel));
        if (shownMod (Mod::rack)) rackModule.frame->setBounds (at (Mod::rack));
        if (shownMod (Mod::bay)) bayViewport.setBounds (at (Mod::bay));
        lunchArea = at (Mod::lunchbox);
        lunchbox->setVisible (shownMod (Mod::lunchbox));
        lunchbox->setBounds (ModuleFrame::inner (ModuleFrame::Style::chassis, lunchArea));
        layoutBay();
        for (auto& [m, grip] : grips)
        {
            grip->setVisible (shownMod (m));
            if (shownMod (m))
            {
                // the tab at the left, and the rest of the module's top rail (up to its Detach / Hide buttons) grabs it too
                const auto b = at (m);
                grip->tabWidth = std::min (m == Mod::mainOut ? 100 : 110, b.getWidth() - 8);
                const int reserve = m == Mod::reel || m == Mod::rack ? 130 : m == Mod::mainOut ? 80 : 0;
                grip->setBounds (b.getX() + 4, b.getY() + 2, std::max (grip->tabWidth, b.getWidth() - 8 - reserve), 16);
                grip->toFront (false);
            }
        }
        dropMark.toFront (false);
        if (welcome != nullptr) welcome->toFront (false);   // the opening prompt stays over the grip tabs
        repaint();
    }

    // the tab a module is moved by
    struct Grip final : juce::Component, juce::SettableTooltipClient
    {
        juce::String text;
        std::function<void (juce::Point<int> inParent)> onDrag;
        std::function<void (juce::Point<int> inParent)> onDrop;
        Grip (const juce::String& t) : text (t)
        {
            setMouseCursor (juce::MouseCursor::DraggingHandCursor);
            setTooltip ("Click the tab to pick which module goes here. Drag the tab or the top rail to another place: drop it on a "
                        "module to swap them, or near its left or right edge to go beside it. Right-click for the layouts");
        }
        int tabWidth = 0;   // the painted tab; the rest of the grip is the module's top rail, still grabbable
        juce::Rectangle<int> tab() const { return tabWidth > 0 ? getLocalBounds().withWidth (std::min (tabWidth, getWidth())) : getLocalBounds(); }
        void paint (juce::Graphics& g) override
        {
            if (hover && getWidth() > tab().getWidth())   // the rail lights up a little: it can be grabbed
            {
                g.setColour (juce::Colour (0x18e0a070));
                g.fillRoundedRectangle (getLocalBounds().toFloat(), 4.0f);
            }
            auto b = tab().toFloat();
            g.setColour (juce::Colour (0xe023272c)); g.fillRoundedRectangle (b, 4.0f);
            g.setColour (juce::Colour (0xffb87333)); g.drawRoundedRectangle (b.reduced (0.5f), 4.0f, 1.0f);
            for (int i = 0; i < 3; ++i) for (int k = 0; k < 2; ++k)
                g.fillEllipse (6.0f + (float) k * 4, 3.5f + (float) i * 3.5f, 2, 2);
            g.setColour (juce::Colour (0xffc9a27a)); g.setFont (juce::FontOptions (10.0f, juce::Font::bold));
            g.drawText (text.toUpperCase(), tab().withTrimmedLeft (18).withTrimmedRight (onPick ? 14 : 0), juce::Justification::centredLeft);
            if (onPick)   // the drop-down mark
            {
                const float x = b.getRight() - 11, y = b.getCentreY() - 1.5f;
                juce::Path p; p.addTriangle (x, y, x + 6, y, x + 3, y + 4);
                g.fillPath (p);
            }
        }
        std::function<void()> onMenu, onPick;   // right-click; a click without a drag
        bool hover = false;
        void mouseEnter (const juce::MouseEvent&) override { hover = true; repaint(); }
        void mouseExit (const juce::MouseEvent&) override { hover = false; repaint(); }
        void mouseDown (const juce::MouseEvent& e) override { if (e.mods.isPopupMenu() && onMenu) onMenu(); }
        void mouseDrag (const juce::MouseEvent& e) override { if (! e.mods.isPopupMenu() && onDrag && getParentComponent()) onDrag (e.getEventRelativeTo (getParentComponent()).getPosition()); }
        void mouseUp (const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu()) return;
            if (! e.mouseWasDraggedSinceMouseDown()) { if (onPick && tab().contains (e.getPosition())) onPick(); return; }
            if (onDrop && getParentComponent()) onDrop (e.getEventRelativeTo (getParentComponent()).getPosition());
        }
    };
    std::map<Mod, std::unique_ptr<Grip>> grips;
    std::unique_ptr<Grip> transportGrip;

    // which band place is nearest: the top of the modules, between the rows, or the bottom
    int bandSlotAt (juce::Point<int> p) const
    {
        const auto all = modulesArea.getUnion (transportArea);
        const int mid = rowArea[0].isEmpty() || rowArea[1].isEmpty() ? all.getCentreY() : rowArea[1].getY();
        const int d0 = std::abs (p.y - all.getY()), d1 = std::abs (p.y - mid), d2 = std::abs (p.y - all.getBottom());
        return d0 <= d1 && d0 <= d2 ? 0 : d1 <= d2 ? 1 : 2;
    }
    juce::Rectangle<int> bandPlace (int slot) const
    {
        const auto all = modulesArea.getUnion (transportArea);
        const int y = slot == 0 ? all.getY() : slot == 2 ? all.getBottom() - kBand
                    : (rowArea[0].isEmpty() || rowArea[1].isEmpty() ? all.getCentreY() : rowArea[1].getY()) - kBand / 2;
        return { all.getX(), y, all.getWidth(), kBand };
    }

    // where a dragged module would go
    struct DropMark final : juce::Component
    {
        juce::Rectangle<int> area;
        DropMark() { setInterceptsMouseClicks (false, false); }
        void paint (juce::Graphics& g) override
        {
            if (area.isEmpty()) return;
            g.setColour (juce::Colour (0x40b87333)); g.fillRoundedRectangle (area.toFloat(), 6.0f);
            g.setColour (juce::Colour (0xffe0a070)); g.drawRoundedRectangle (area.toFloat().reduced (1.5f), 6.0f, 3.0f);
        }
    } dropMark;

    enum class Drop { none, swap, before, after };
    std::pair<Mod, Drop> dropTarget (Mod moving, juce::Point<int> p)
    {
        for (auto& [m, b] : placed)
        {
            if (! b.contains (p)) continue;
            if (m == moving) return { m, Drop::none };
            const int edge = std::max (40, b.getWidth() / 4);
            if (p.x < b.getX() + edge) return { m, Drop::before };
            if (p.x > b.getRight() - edge) return { m, Drop::after };
            return { m, Drop::swap };
        }
        return { moving, Drop::none };
    }

    void showDrop (Mod moving, juce::Point<int> p)
    {
        const auto [m, d] = dropTarget (moving, p);
        auto b = d == Drop::none ? juce::Rectangle<int>() : placed[m];
        if (d == Drop::before) b = b.withWidth (b.getWidth() / 4);
        if (d == Drop::after) b = b.withTrimmedLeft (b.getWidth() * 3 / 4);
        dropMark.setBounds (getLocalBounds());
        dropMark.area = b;
        dropMark.setVisible (true);
        dropMark.toFront (false);
        dropMark.repaint();
    }

    void dropModule (Mod moving, juce::Point<int> p)
    {
        dropMark.setVisible (false);
        const auto [target, d] = dropTarget (moving, p);
        if (d == Drop::none) return;
        auto find = [this] (Mod m) -> std::pair<int, int>
        {
            for (int r = 0; r < 2; ++r) for (size_t i = 0; i < rows[(size_t) r].size(); ++i) if (rows[(size_t) r][i] == m) return { r, (int) i };
            return { -1, -1 };
        };
        const auto [ra, ia] = find (moving);
        if (ra < 0) return;
        if (d == Drop::swap)
        {
            const auto [rb, ib] = find (target);
            if (rb < 0) return;
            std::swap (rows[(size_t) ra][(size_t) ia], rows[(size_t) rb][(size_t) ib]);
            std::swap (weight[moving], weight[target]);   // each takes over the other's room
        }
        else
        {
            rows[(size_t) ra].erase (rows[(size_t) ra].begin() + ia);
            const auto [rb, ib] = find (target);
            if (rb < 0) return;
            rows[(size_t) rb].insert (rows[(size_t) rb].begin() + ib + (d == Drop::after ? 1 : 0), moving);
        }
        resized();
        saveLayout();
        flash (modName (moving) + (d == Drop::swap ? " and " + modName (target) + " swapped places" : " moved beside " + modName (target)));
    }

    // the drop-down on a module's tab: put another module in this place (they swap places; one that was put away
    // or in its own window comes back into the row)
    void pickModule (Mod here)
    {
        juce::PopupMenu menu;
        if (here == Mod::console)   // the console itself: which desk it is
        {
            menu.addSectionHeader ("Console");
            for (int m = 0; m < mdaw::GraphiteStrip::kModels; ++m)
                if (! edition::singleDesk || m == edition::deskModel)   // a desk's own program is that desk
                    menu.addItem (graphite::theme (m).name, true, console.model == m, [this, m] { setConsoleModel (m); });
            juce::PopupMenu laws;
            for (int l = 0; l < mdaw::PlainChannel::kPanLaws; ++l)
                laws.addItem (mdaw::PlainChannel::panLawName (l), true, console.panLaw.load() == l,
                              [this, l] { console.panLaw = l; flash (juce::String ("Pan law: ") + mdaw::PlainChannel::panLawName (l)); });
            menu.addSubMenu (juce::String ("Pan law: ") + mdaw::PlainChannel::panLawName (console.panLaw.load()), laws);
            menu.addSeparator();
        }
        menu.addSectionHeader ("Put in this place");
        for (auto m : allMods)
        {
            if (m == Mod::lunchbox && ! kWith500) continue;
            juce::String name = modName (m);
            if (m == Mod::console) name = "Console: " + graphite::theme (console.model).name;
            if (m == Mod::lunchbox) name = "500 Lunchbox";
            if (! shownMod (m)) name << (m == Mod::reel && reelModule.shown ? "  (in its own window)" : m == Mod::rack && rackModule.shown ? "  (in its own window)"
                                       : m == Mod::console && consoleModule.shown ? "  (in its own window)"
                                       : m == Mod::mainOut ? "  (in its own window)" : "  (put away)");
            menu.addItem (name, m != here, m == here, [this, here, m] { swapInto (here, m); });
        }
        if (auto it = grips.find (here); it != grips.end())
            menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (it->second.get()));
    }

    // every strip takes on another console's sound and look; the settings stay, read the new console's way
    void setConsoleModel (int m)
    {
        if (m == console.model) return;
        console.setModel (m);
        // the diode bus compressor opens as each desk's own: '69 on Marlow 73, '78 on Hartwell 80 (unless it is working)
        if (! console.diodeComp->in.load())
        {
            if (m == mdaw::GraphiteStrip::marlow73) console.diodeComp->type = 0;
            if (m == mdaw::GraphiteStrip::hartwell80) console.diodeComp->type = 1;
        }
        busComp->refresh(); refreshMixTape();
        structureChanged();
        flash ("The console is now the " + graphite::theme (m).name);
    }

    void swapInto (Mod here, Mod chosen)
    {
        auto find = [this] (Mod m) -> std::pair<int, int>
        {
            for (int r = 0; r < 2; ++r) for (size_t i = 0; i < rows[(size_t) r].size(); ++i) if (rows[(size_t) r][i] == m) return { r, (int) i };
            return { -1, -1 };
        };
        const auto [ra, ia] = find (here);
        const auto [rb, ib] = find (chosen);
        if (ra < 0 || rb < 0) return;
        std::swap (rows[(size_t) ra][(size_t) ia], rows[(size_t) rb][(size_t) ib]);
        std::swap (weight[here], weight[chosen]);
        // bring the chosen one into the row
        auto dock = [this] (Module& md) { md.shown = true; md.docked = true; place (md); };
        switch (chosen)
        {
            case Mod::reel: dock (reelModule); break;
            case Mod::rack: dock (rackModule); break;
            case Mod::mainOut: dock (mainModule); break;
            case Mod::bay: if (! bayB.getToggleState()) bayB.triggerClick(); break;
            case Mod::lunchbox: if (! fiveB.getToggleState()) fiveB.triggerClick(); break;
            case Mod::console: dock (consoleModule); break;
        }
        resized();
        saveLayout();
        flash (modName (chosen) + " is in place of " + modName (here));
    }

    void setupGrips()
    {
        for (auto m : allMods)
        {
            auto g = std::make_unique<Grip> (modName (m));
            g->onDrag = [this, m] (juce::Point<int> p) { showDrop (m, p); };
            g->onDrop = [this, m] (juce::Point<int> p) { dropModule (m, p); };
            g->onPick = [this, m] { pickModule (m); };
            g->onMenu = [this] { layoutMenu(); };
            addChildComponent (*g);
            grips[m] = std::move (g);
        }
        transportGrip = std::make_unique<Grip> ("Transport");
        transportGrip->setTooltip ("Drag the transport above the modules, between the two rows or below them");
        transportGrip->onDrag = [this] (juce::Point<int> p)
        {
            dropMark.setBounds (getLocalBounds());
            dropMark.area = bandPlace (bandSlotAt (p));
            dropMark.setVisible (true); dropMark.toFront (false); dropMark.repaint();
        };
        transportGrip->onDrop = [this] (juce::Point<int> p)
        {
            dropMark.setVisible (false);
            transportSlot = bandSlotAt (p);
            resized(); saveLayout();
        };
        transportGrip->onMenu = [this] { layoutMenu(); };
        addChildComponent (*transportGrip);
        addChildComponent (dropMark);
        rowBar = std::make_unique<Divider> (false, "Drag to share the height between the top and bottom rows");
        rowBar->onDrag = [this] (juce::Point<int> p)
        {
            if (modulesArea.getHeight() > 0) bottomShare = juce::jlimit (0.1f, 0.7f, (float) (modulesArea.getBottom() - p.y) / (float) modulesArea.getHeight());
            resized();
        };
        rowBar->onRelease = [this] { bottomShare = snapTo (bottomShare, { 0.15f, 0.24f, 1.0f / 3, 0.4f, 0.5f, 2.0f / 3 }); resized(); saveLayout(); };
        addChildComponent (*rowBar);
    }

    void setupModules()
    {
        reelView = std::make_unique<ReelView> (console.deck);
        reelView->reel().onTogglePlay = [this] { if (rollingOrCounting()) stopTape(); else playTape(); };
        reelView->reel().onEditClip = [this] (MidiTrack& t, uint64_t id) { editClip (t, id); };
        reelView->reel().onBounceArea = [this] { bounce (true); };
        reelView->reel().onImportAudio = [this] (const juce::StringArray& f, int lane, int64_t at) { importAudio (f, lane, at); };
        reelView->reel().onImportMidi = [this] (const juce::StringArray& f, double beat) { importMidi (f, beat); };
        reelView->reel().onImportAudioAt = [this] (int lane, int64_t at) { chooseAudioToImport (lane, at); };
        reelView->reel().onNote = [this] (const juce::String& n) { flash (n); };
        // a track dragged by its name in the reel: the track and its channel move together (Ctrl Z puts it back)
        reelView->reel().onMoveLane = [this] (bool midi, int from, int to)
        {
            if (console.deck.isRolling()) { flash ("Stop the tape before moving tracks"); return; }
            if (! (midi ? console.moveInstrument (from, to) : console.moveChannel (from, to))) return;
            structureChanged();
            if (reelView != nullptr) reelView->repaint();
        };
        reelView->reel().onLoopChanged = [this] { updateTransport(); };
        reelView->reel().onPunchMenu = [this] { punchMenu(); };
        reelView->reel().onDuplicated = [this] (double endQuarters) { markCopyEnd (endQuarters); };
        reelView->onMachineChanged = [this] { console.commit(); };
        reelView->reel().onAlignTakes = [this] (std::vector<std::pair<TapeTrack*, Take*>> g) { alignTakes (std::move (g)); };
        reelView->reel().onQuantizeTogether = [this] (std::vector<std::pair<TapeTrack*, Take*>> g, double d, double k) { quantizeTogether (std::move (g), d, k); };
        reelView->reel().onDetectTempo = [this] (TapeTrack* tr, Take* t) { detectTempo (tr, t); };
        reelView->reel().onEditTake = [this] (TapeTrack* tr, Take* t) { openWaveEditor (tr, t); };
        reelView->reel().onSelectTake = [this] (TapeTrack* tr, Take* t)
        {
            if (waveWindow != nullptr && waveWindow->isVisible()) waveWindow->editor.show (tr, t);   // it follows the selection
        };
        reelView->reel().onQuantize = [this] (TapeTrack* tr, Take* t, double d, double k) { quantizeTake (tr, t, d, k); };
        reelModule.name = "Reel";
        reelModule.frame = std::make_unique<ModuleFrame> (ModuleFrame::Style::cabinet, "Tape reel");
        reelModule.frame->setContent (reelView.get());

        rack = std::make_unique<RackModule> (console, inserts);
        rack->rack().onChange = [this] { structureChanged(); };
        rack->onSizeWanted = [this] { rackSizeChanged(); };
        rackModule.name = "Outboard rack";
        rackModule.frame = std::make_unique<ModuleFrame> (ModuleFrame::Style::chassis, "");
        rackModule.frame->setContent (rack.get());

        mainModule.name = "Main output";
        mainModule.shown = true;
        mainModule.frame = std::make_unique<ModuleFrame> (ModuleFrame::Style::chassis, "");
        mainModule.frame->setHideable (false);
        mainModule.frame->setContent (&mainPanel);
        mainPanel.onResize = [this] { layoutMainPanel(); };

        consoleModule.name = "Console";
        consoleModule.shown = true;
        consoleModule.frame = std::make_unique<ModuleFrame> (ModuleFrame::Style::desk, "");
        consoleModule.frame->setContent (&deskHolder);

        for (auto* m : allModules())
        {
            m->frame->onDetach = [this, m] { m->docked = ! m->docked; place (*m); saveLayout(); };
            m->frame->onHide = [this, m] { m->shown = false; place (*m); saveLayout(); };
        }
        setupGrips();

        loadLayout();
        openClean();
        place (reelModule);
        place (rackModule);
        place (mainModule);
        place (consoleModule);
    }
    std::array<Module*, 4> allModules() { return { &reelModule, &rackModule, &mainModule, &consoleModule }; }
    static const char* moduleTag (int i) { static const char* t[] { "Reel", "Rack", "Main", "Console" }; return t[i]; }

    // Reel / Rack in the transport row: put it away, or bring it out (to the front, if it is in its own window)
    void toggleModule (Module& m)
    {
        if (m.shown && ! m.docked && m.window != nullptr && ! m.window->isActiveWindow()) { m.window->toFront (true); return; }
        m.shown = ! m.shown;
        place (m);
        saveLayout();
    }

    void showModule (Module& m)
    {
        if (! m.shown) { m.shown = true; place (m); saveLayout(); }
        else if (! m.docked && m.window != nullptr) m.window->toFront (true);
    }

    // the frame goes where it belongs: in this window, in its own, or out of sight
    void place (Module& m)
    {
        auto& f = *m.frame;
        f.setDocked (m.docked);
        if (m.shown && ! m.docked)
        {
            if (m.window == nullptr)
            {
                m.window = std::make_unique<ModuleWindow> (m.name);
                m.window->onClose = [this, mp = &m]
                {
                    if (mp == &mainModule) mp->docked = true;   // closing the main output's window puts it back
                    else mp->shown = false;
                    place (*mp); saveLayout();
                };
                if (&m == &mainModule) m.window->setResizeLimits (200, 420, 800, 6000);
                m.window->onKey = [this] (const juce::KeyPress& k) { return undoKey (k) || keyPressed (k); };
            }
            if (f.getParentComponent() == this) removeChildComponent (&f);
            m.window->setContentNonOwned (&f, false);
            f.setVisible (true);
            auto b = m.windowBounds;
            if (b.isEmpty() && &m == &mainModule)   // first time out: standing at the right edge of the screen, full height
            {
                if (auto* d = juce::Desktop::getInstance().getDisplays().getDisplayForRect (getScreenBounds()))
                    b = d->userArea.withLeft (d->userArea.getRight() - kMainWidth - 16);
            }
            if (b.isEmpty())
            {
                const auto want = &m == &rackModule ? ModuleFrame::outerSize (ModuleFrame::Style::chassis, rack->wanted().x, rack->wanted().y)
                                : &m == &consoleModule ? juce::Point<int> (std::min (1500, frame->getWidth() + 80), 760)
                                                    : juce::Point<int> (1200, 560);
                b = juce::Rectangle<int> (want.x, want.y + 30).withCentre (getScreenBounds().getCentre());
            }
            m.window->setBounds (b);
            m.window->setAlwaysOnTop (floating);
            m.window->setVisible (true);
            keepOnScreenSoon (*m.window);
            m.window->toFront (true);
        }
        else
        {
            if (m.window != nullptr && m.window->isVisible())
            {
                m.windowBounds = m.beforeEdit.isEmpty() ? m.window->getBounds() : m.beforeEdit;
                m.beforeEdit = {};
                m.window->setVisible (false);
            }
            if (m.window != nullptr && m.window->getContentComponent() == &f) m.window->clearContentComponent();
            if (m.shown) addAndMakeVisible (f);
            else if (f.getParentComponent() == this) removeChildComponent (&f);
        }
        reelB.setToggleState (reelModule.shown, juce::dontSendNotification);
        rackB.setToggleState (rackModule.shown, juce::dontSendNotification);
        // the outboard rack is retired (The Workshop in slot one does its job): it only shows for a session that has units in it
        rackB.setVisible (! console.outboard.empty() || rackModule.shown);
        consoleB.setToggleState (consoleModule.shown, juce::dontSendNotification);
        resized();
    }

    // a unit's editor opened or closed in the rack: docked, the bay follows its width; in a window, the window takes the
    // editor's full size and goes back to the rack's size after
    void rackSizeChanged()
    {
        auto& m = rackModule;
        if (! m.shown) return;
        if (m.docked || m.window == nullptr) { resized(); return; }
        if (rack->editing())
        {
            if (m.beforeEdit.isEmpty()) m.beforeEdit = m.window->getBounds();
            const auto o = ModuleFrame::outerSize (ModuleFrame::Style::chassis, rack->wanted().x, rack->wanted().y);
            m.window->setContentComponentSize (o.x, o.y);
            keepOnScreen (*m.window);
        }
        else if (! m.beforeEdit.isEmpty()) { m.window->setBounds (m.beforeEdit); m.beforeEdit = {}; keepOnScreen (*m.window); }
    }

    static juce::File layoutFile()
    {
        return edition::dataFolder().getChildFile ("layout.xml");
    }
    static juce::File myLayoutFile() { return layoutFile().getSiblingFile ("layout-mine.xml"); }

    std::unique_ptr<juce::XmlElement> layoutXml()
    {
        auto x = std::make_unique<juce::XmlElement> ("Layout");
        x->setAttribute ("version", kLayoutVersion);
        x->setAttribute ("bottomShare", (double) bottomShare);
        x->setAttribute ("transportSlot", transportSlot);
        x->setAttribute ("lunchbox", fiveB.getToggleState());
        x->setAttribute ("bay", bayB.getToggleState());
        for (int r = 0; r < 2; ++r)
        {
            juce::StringArray names;
            for (auto m : rows[(size_t) r]) names.add (modKey (m));
            x->setAttribute (r == 0 ? "topRow" : "bottomRow", names.joinIntoString (","));
        }
        for (auto& [m, w] : weight) x->setAttribute ("weight_" + modKey (m), (double) w);
        for (int i = 0; i < 4; ++i)
        {
            auto* m = allModules()[(size_t) i];
            if (m->frame == nullptr) continue;
            auto* e = x->createNewChildElement (moduleTag (i));
            e->setAttribute ("shown", m->shown);
            e->setAttribute ("docked", m->docked);
            auto b = m->window != nullptr && m->window->isVisible() ? (m->beforeEdit.isEmpty() ? m->window->getBounds() : m->beforeEdit) : m->windowBounds;
            if (! b.isEmpty()) e->setAttribute ("window", b.toString());
        }
        return x;
    }
    // a desk keeps its own layout, so arranging a desk never moves the main desk's windows next time
    juce::File ownLayoutFile() const { return deskMode() ? layoutFile().getSiblingFile ("layout-desk.xml") : layoutFile(); }
    void saveLayout()
    {
        if (reelModule.frame == nullptr) return;
        ownLayoutFile().getParentDirectory().createDirectory();
        layoutXml()->writeTo (ownLayoutFile());
    }
    // layouts saved before version 2 could leave a module a sliver or the main output across a whole row: they start
    // over from the default layout once
    static constexpr int kLayoutVersion = 2;
    // every desk opens on just the console, the Reel and the main output (Umberto, December 25): the patchbay, the
    // rack and the lunchbox stay put away until called (their keys on the transport bar, or the Layout menu). The
    // layout keeps where each one goes when it is called.
    void openClean()
    {
        rackModule.shown = false;
        bayB.setToggleState (false, juce::dontSendNotification); bayViewport.setVisible (false);
        fiveB.setToggleState (false, juce::dontSendNotification); if (lunchbox != nullptr) lunchbox->setVisible (false);
    }
    void loadLayout()
    {
        auto x = juce::XmlDocument::parse (ownLayoutFile());
        if (x != nullptr && x->getIntAttribute ("version") >= kLayoutVersion) { readLayout (*x); return; }
        for (auto* m : allModules()) { m->shown = true; m->docked = true; }
    }
    // a module that is almost nothing wide (an old layout, or a bar dragged right over it) gets room again
    void sanitiseWeights()
    {
        float top = 0;
        for (auto& [m, w] : weight) top = std::max (top, w);
        for (auto& [m, w] : weight) w = std::max (w, top * 0.25f);
    }
    void readLayout (const juce::XmlElement& xml)
    {
        auto* x = &xml;
        bottomShare = juce::jlimit (0.15f, 0.6f, (float) x->getDoubleAttribute ("bottomShare", bottomShare));
        transportSlot = juce::jlimit (0, 2, x->getIntAttribute ("transportSlot", 0));
        fiveB.setToggleState (x->getBoolAttribute ("lunchbox", true), juce::dontSendNotification);
        bayB.setToggleState (x->getBoolAttribute ("bay", true), juce::dontSendNotification);
        bayViewport.setVisible (bayB.getToggleState());
        if (lunchbox != nullptr) lunchbox->setVisible (kWith500 && fiveB.getToggleState());
        if (x->hasAttribute ("topRow"))
        {
            std::array<std::vector<Mod>, 2> got;
            std::set<Mod> seen;
            for (int r = 0; r < 2; ++r)
                for (auto& n : juce::StringArray::fromTokens (x->getStringAttribute (r == 0 ? "topRow" : "bottomRow"), ",", {}))
                    for (auto m : allMods)
                        if (modKey (m) == n && seen.insert (m).second) got[(size_t) r].push_back (m);
            // a layout saved before the lunchbox existed: it goes in the bottom row, before the rack
            if (seen.size() == 5 && seen.count (Mod::lunchbox) == 0)
            {
                auto& b = got[1];
                auto it = std::find (b.begin(), b.end(), Mod::rack);
                b.insert (it, Mod::lunchbox);
                seen.insert (Mod::lunchbox);
            }
            // the old standard top row had the main output in the middle: it now stands at the right, by the Reel
            if (got[0] == std::vector<Mod> { Mod::console, Mod::mainOut, Mod::reel }) got[0] = { Mod::console, Mod::reel, Mod::mainOut };
            if (seen.size() == allMods.size()) rows = got;   // all of them, each once: otherwise keep the standard layout
        }
        for (auto& [m, w] : weight) w = juce::jlimit (0.05f, 20.0f, (float) x->getDoubleAttribute ("weight_" + modKey (m), w));
        sanitiseWeights();
        for (int i = 0; i < 4; ++i)
            if (auto* e = x->getChildByName (moduleTag (i)))
            {
                auto* m = allModules()[(size_t) i];
                m->shown = m == &mainModule || e->getBoolAttribute ("shown");
                m->docked = e->getBoolAttribute ("docked", true);
                m->windowBounds = juce::Rectangle<int>::fromString (e->getStringAttribute ("window"));
            }
    }

    // ---- layouts: the default one, and one of your own ----
    // Default: Console and Reel share the top row half and half, with the main output standing at the right; the
    // Patchbay takes half of the bottom row, the 500 lunchbox and the rack a quarter each, all three put away until
    // called; transport on top. Every module comes back into the window.
    void defaultLayout()
    {
        rows = { std::vector<Mod> { Mod::console, Mod::reel, Mod::mainOut }, std::vector<Mod> { Mod::bay, Mod::lunchbox, Mod::rack } };
        weight = { { Mod::console, 1.0f }, { Mod::reel, 1.0f }, { Mod::bay, 2.0f }, { Mod::lunchbox, 1.0f }, { Mod::rack, 1.0f } };
        bottomShare = 0.32f;
        transportSlot = 0;
        for (auto* m : allModules()) { m->shown = true; m->docked = true; }
        openClean();   // the patchbay, rack and lunchbox keep their places in the bottom row, put away until called
        if (transportFloating()) dockTransport();
        placeAll();
        flash ("The default layout");
    }
    void placeAll()
    {
        place (reelModule); place (rackModule); place (mainModule); place (consoleModule);
        resized();
        saveLayout();
    }
    void layoutMenu()
    {
        juce::PopupMenu menu;
        menu.addSectionHeader ("Layout");
        menu.addItem ("Default layout", [this] { defaultLayout(); });
        const bool haveMine = myLayoutFile().existsAsFile();
        menu.addItem ("My layout", haveMine, false, [this]
        {
            if (auto x = juce::XmlDocument::parse (myLayoutFile())) { readLayout (*x); placeAll(); flash ("Your layout"); }
        });
        menu.addSeparator();
        menu.addItem ("Save this layout as mine", [this]
        {
            myLayoutFile().getParentDirectory().createDirectory();
            layoutXml()->writeTo (myLayoutFile());
            flash ("Saved as your layout: Layout > My layout brings it back");
        });
        if (haveMine) menu.addItem ("Forget my layout", [this] { myLayoutFile().deleteFile(); flash ("Your saved layout is gone; the default stays"); });
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&layoutB));
    }

    // the bus compressor enlarged in a window of its own: the same compressor, drawn as shapes at any size (it keeps its
    // proportions and grows with the window); its controls and the main output's follow each other
    struct BusCompHolder final : juce::Component
    {
        template <typename E> explicit BusCompHolder (E& c) : view (c) { view.setPopOutShown (false); addAndMakeVisible (view); }
        MainComp view;
        static constexpr int kW = 230, kH = 327;   // the size it is laid out at, then scaled up
        void resized() override
        {
            const float k = std::max (0.5f, std::min ((float) getWidth() / kW, (float) getHeight() / kH));
            view.setBounds (0, 0, kW, kH);
            view.setTransform (juce::AffineTransform::scale (k).translated (((float) getWidth() - kW * k) * 0.5f, ((float) getHeight() - kH * k) * 0.5f));
        }
        void paint (juce::Graphics& g) override { g.fillAll (juce::Colour (0xff0d0e10)); }
    };
    void showBusCompWindow()
    {
        if (busCompWindow == nullptr)
        {
            auto w = std::make_unique<ModuleWindow> ("Bus compressor");
            w->setResizeLimits (230, 327, 2000, 2840);
            auto* holder = new BusCompHolder (mainCompEngine());
            holder->setSize (BusCompHolder::kW * 2, BusCompHolder::kH * 2);
            w->setContentOwned (holder, true);
            w->onClose = [this] { busCompWindow->setVisible (false); };
            w->onKey = [this] (const juce::KeyPress& k) { return undoKey (k) || keyPressed (k); };
            w->centreWithSize (w->getWidth(), w->getHeight());
            busCompWindow = std::move (w);
        }
        busCompWindow->setAlwaysOnTop (floating);
        busCompWindow->setVisible (true);
        keepOnScreenSoon (*busCompWindow);
        busCompWindow->toFront (true);
    }

    void showRack() { showModule (rackModule); }
    void refreshRack() { if (rack != nullptr) rack->rack().rebuild(); }

    // the rack, reel, keys and plugin windows stay above the console while Modular DAW is the app in front; when
    // another app comes to the front they stop floating, so they don't cover it
    bool floating = false;
    void floatWindows (bool force = false)
    {
        // with more desks open only the desk in use floats its windows: the others' never cover it
        const bool appFront = juce::Process::isForegroundProcess();
        const bool front = appFront && isInUse();
        if (front == floating && ! force) return;
        floating = front;
        const bool sink = ! appFront;
        for (juce::DocumentWindow* w : { (juce::DocumentWindow*) rackModule.window.get(), (juce::DocumentWindow*) reelModule.window.get(), (juce::DocumentWindow*) mainModule.window.get(), (juce::DocumentWindow*) consoleModule.window.get(), busCompWindow.get(), (juce::DocumentWindow*) keysWindow.get(), (juce::DocumentWindow*) waveWindow.get() })
            if (w != nullptr) { w->setAlwaysOnTop (front); if (sink) InsertHost::sinkWindow (*w); }
        for (auto& [id, w] : editors) { w->setAlwaysOnTop (front); if (sink) InsertHost::sinkWindow (*w); }
        if (transportWindow != nullptr) transportWindow->setAlwaysOnTop (appFront ? isInUse() : true);   // asked for: it floats (over the other desks, the one in use's)
        inserts.setFloatOnTop (front);
    }

    // ---- the floating transport: the same buttons and clock in a small window that stays on top ----
    struct TransportPanel final : juce::Component
    {
        juce::TextButton rtz { "|<<" }, rew { "<<" }, ffw { ">>" }, stopB { "Stop" }, playB { "Play" }, recB { "Rec" }, loopB { "Loop" }, dockB { "Dock" };
        juce::Label clock, tempo;
        TransportPanel()
        {
            dockB.setTooltip ("Put the transport back in the console window");
            for (auto* b : { &rtz, &rew, &ffw, &stopB, &playB, &recB, &loopB, &dockB }) addAndMakeVisible (*b);
            loopB.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xff9a7f22));
            clock.setFont (juce::FontOptions (22.0f, juce::Font::bold));
            clock.setJustificationType (juce::Justification::centred);
            tempo.setFont (juce::FontOptions (13.0f));
            tempo.setJustificationType (juce::Justification::centred);
            tempo.setColour (juce::Label::textColourId, juce::Colour (0xffc9ced4));
            addAndMakeVisible (clock); addAndMakeVisible (tempo);
            setSize (640, 46);
        }
        void paint (juce::Graphics& g) override { g.fillAll (juce::Colour (0xff1b1d20)); }
        void resized() override
        {
            auto r = getLocalBounds().reduced (6);
            for (auto* b : { &rtz, &rew, &ffw }) { b->setBounds (r.removeFromLeft (44)); r.removeFromLeft (4); }
            for (auto* b : { &stopB, &playB, &recB, &loopB }) { b->setBounds (r.removeFromLeft (52)); r.removeFromLeft (4); }
            dockB.setBounds (r.removeFromRight (56));
            r.removeFromRight (4);
            tempo.setBounds (r.removeFromRight (90));
            clock.setBounds (r);
        }
    };
    struct TransportWindow final : juce::DocumentWindow
    {
        void visibilityChanged() override { juce::DocumentWindow::visibilityChanged(); darkTitleBar (*this); }
        TransportWindow() : juce::DocumentWindow ("Transport", juce::Colour (0xff1b1d20), juce::DocumentWindow::closeButton)
        {
            setUsingNativeTitleBar (true);
            setContentNonOwned (&panel, true);
            setResizable (false, false);
            centreWithSize (panel.getWidth(), panel.getHeight());
        }
        void closeButtonPressed() override { if (onDock) onDock(); }
        std::function<void()> onDock;
        TransportPanel panel;
    };
    std::unique_ptr<TransportWindow> transportWindow;

    // ---- the waveform editor, in its own window ----
    struct WaveWindow final : juce::DocumentWindow
    {
        explicit WaveWindow (TapeDeck& d) : juce::DocumentWindow ("Waveform editor", juce::Colour (0xff15171a), juce::DocumentWindow::allButtons), editor (d)
        {
            setUsingNativeTitleBar (true);
            setContentNonOwned (&editor, false);
            setResizable (true, false);
            setResizeLimits (640, 240, 8000, 3000);
            editor.onTitle = [this] (const juce::String& n) { setName ("Waveform editor - " + n); };
        }
        void closeButtonPressed() override { setVisible (false); }
        void visibilityChanged() override { juce::DocumentWindow::visibilityChanged(); darkTitleBar (*this); }
        WaveEditor editor;
    };
    std::unique_ptr<WaveWindow> waveWindow;
    void openWaveEditor (TapeTrack* tr, Take* t)
    {
        if (waveWindow == nullptr)
        {
            waveWindow = std::make_unique<WaveWindow> (console.deck);
            wireMini (waveWindow->editor.mini, nullptr);   // the editor plays its own way; the clock is the song clock
            waveWindow->editor.onKey = [this] (const juce::KeyPress& k) { return undoKey (k) || keyPressed (k); };
            auto channelOf = [this] (TapeTrack* tr) -> decltype (console.sections[0].channels[0].dsp.get())
            {
                for (auto& sec : console.sections) for (auto& ch : sec.channels) if (ch.tape.get() == tr) return ch.dsp.get();
                return nullptr;
            };
            waveWindow->editor.onSolo = [channelOf] (TapeTrack* tr) { if (auto* d = channelOf (tr)) d->setSolo (! d->solo.load()); };
            waveWindow->editor.isSoloed = [channelOf] (TapeTrack* tr) { auto* d = channelOf (tr); return d != nullptr && d->solo.load(); };
            auto area = getScreenBounds();
            waveWindow->setBounds (juce::Rectangle<int> (std::min (1400, area.getWidth() - 80), 420).withCentre (area.getCentre()));
        }
        waveWindow->setAlwaysOnTop (floating);
        waveWindow->setVisible (true);
        keepOnScreenSoon (*waveWindow);
        waveWindow->toFront (true);
        waveWindow->editor.show (tr, t);
        waveWindow->editor.grabKeyboardFocus();
    }

    // an editor's mini transport (MiniTransport.h): top = the start of what it edits, or the loop's when Loop is on
    void wireMini (MiniTransport& m, std::function<int64_t()> topOf)
    {
        m.clockText = [this] { return songClock.text(); };
        if (topOf == nullptr) return;
        m.onTop = [this, topOf]
        {
            auto& t = console.deck.transport;
            if (console.deck.isRolling()) tapeCommand (desklink::stop);
            if (! (t.loopOn.load() && t.hasArea())) console.deck.locate (topOf());
            tapeCommand (desklink::play);   // with Loop on, play starts at the loop's top
        };
        m.onPlay = [this] { tapeCommand (console.deck.isRolling() ? desklink::stop : desklink::play); };
        m.onStop = [this] { tapeCommand (desklink::stop); };
        m.onLoop = [this] { setLoop (! console.deck.transport.loopOn.load()); };
        m.isRolling = [this] { return console.deck.isRolling(); };
        m.isLooping = [this] { return console.deck.transport.loopOn.load(); };
    }

    void showFloatingTransport()
    {
        if (transportWindow == nullptr)
        {
            transportWindow = std::make_unique<TransportWindow>();
            auto& p = transportWindow->panel;
            p.loopB.setTooltip (loopB.getTooltip());
            p.loopB.onClick = [this] { setLoop (! console.deck.transport.loopOn.load()); };
            for (auto [mine, main] : { std::pair { &p.rtz, &rtz }, { &p.rew, &rew }, { &p.ffw, &ffw }, { &p.stopB, &stopB }, { &p.playB, &playB }, { &p.recB, &recB } })
            {
                mine->setTooltip (main->getTooltip());
                mine->onClick = [main] { main->triggerClick(); };
            }
            transportWindow->onDock = [this] { dockTransport(); };
            p.dockB.onClick = [this] { dockTransport(); };
            // top right of the screen the console is on
            const auto area = juce::Desktop::getInstance().getDisplays().getDisplayForRect (getScreenBounds())->userArea;
            transportWindow->setTopLeftPosition (area.getRight() - transportWindow->getWidth() - 40, area.getY() + 80);
        }
        transportWindow->setAlwaysOnTop (true);
        transportWindow->setVisible (true);
        keepOnScreenSoon (*transportWindow);
        transportWindow->toFront (false);
        floatB.setButtonText ("Dock transport");
        floatB.setTooltip ("Put the transport back here from its floating window");
        resized();
    }

    bool transportFloating() const { return transportWindow != nullptr && transportWindow->isVisible(); }

    void dockTransport()
    {
        if (transportWindow != nullptr) transportWindow->setVisible (false);
        floatB.setButtonText ("Float");
        floatB.setTooltip ("Float the transport: it moves to a small window that stays on top, for working in the reel, the rack or a plugin");
        resized();
    }

    // ---- piano roll windows, one per clip ----
    struct EditorWindow final : juce::DocumentWindow
    {
        EditorWindow (const juce::String& title, std::function<void()> close)
            : juce::DocumentWindow (title, juce::Colour (0xff17191c), juce::DocumentWindow::allButtons), onClose (std::move (close))
        {
            setUsingNativeTitleBar (true);
            setResizable (true, false);
            setResizeLimits (500, 240, 6000, 4000);
        }
        void closeButtonPressed() override { juce::MessageManager::callAsync (onClose); }
        bool keyPressed (const juce::KeyPress& k) override { return onKey != nullptr && onKey (k); }
        std::function<void()> onClose;
        std::function<bool (const juce::KeyPress&)> onKey;   // Ctrl Z / Ctrl Y reach the app's undo from here too
    };
    std::map<uint64_t, std::unique_ptr<EditorWindow>> editors;

    // Ctrl Z undo, Ctrl Y or Ctrl Shift Z redo: every move on the reel, the piano roll and the console, 100 steps (History.h)
    bool undoKey (const juce::KeyPress& k)
    {
        if (! k.getModifiers().isCommandDown()) return false;
        const int key = k.getKeyCode();
        const bool z = key == 'Z' || key == 'z', y = key == 'Y' || key == 'y';
        if (z && ! k.getModifiers().isShiftDown()) { undoEdit (false); return true; }
        if (y || (z && k.getModifiers().isShiftDown())) { undoEdit (true); return true; }
        return false;
    }

    void undoEdit (bool redo)
    {
        auto& d = console.deck;
        if (d.isRecording()) { flash ("Stop recording first"); return; }
        auto takes = [&d] { size_t n = 0; for (auto& t : d.trackList()) n += t.track->takes->takes.size(); return n; };
        const size_t before = takes();
        if (! (redo ? history.redo() : history.undo())) { flash (redo ? "Nothing to redo" : "Nothing to undo"); return; }
        // undoing a recording (a take gone) puts the playhead back at the start, ready for another go (Umberto, December 26)
        if (! redo && takes() < before && ! d.isRolling()) d.locate (returnPoint());
        flash (juce::String (redo ? "Redo" : "Undo") + "  (" + juce::String (d.undoSteps()) + " more to undo)");
        if (reelView != nullptr) reelView->repaint();
        for (auto& [id, w] : editors) w->repaint();
    }

    void editClip (MidiTrack& track, uint64_t id)
    {
        if (auto it = editors.find (id); it != editors.end()) { it->second->toFront (true); return; }
        auto clip = track.find (id);
        if (clip == nullptr) return;
        // the track is looked up each time: an instrument track can be removed while its clip is open
        auto resolve = [this, t = &track]() -> MidiTrack* { for (auto& m : console.deck.midiList()) if (m.track == t) return t; return nullptr; };
        InstrumentNode* node = nullptr;
        juce::String trackName;
        for (auto& t : console.instruments) if (&t.src->midi == &track) { node = t.src.get(); trackName = juce::String (t.name); }
        auto* ed = new MidiEditor (resolve, id);
        wireMini (ed->mini, [this, resolve, id]() -> int64_t
        {
            auto* tr = resolve();
            auto c = tr != nullptr ? tr->find (id) : nullptr;
            if (c == nullptr) return 0;
            const double bpm = std::max (20.0, HostPlayHead::get().bpm.load());
            return (int64_t) std::llround (c->start * 60.0 / bpm * console.deck.transport.sampleRate.load());
        });
        ed->pianoRoll().onAudition = [this, resolve, node] (const juce::MidiMessage& m) { if (resolve() != nullptr && node != nullptr) node->audition (m); };
        auto close = [this, id] { editors.erase (id); };
        ed->onGone = [close] { juce::MessageManager::callAsync (close); };
        auto w = std::make_unique<EditorWindow> (trackName + ": " + clip->name, close);
        w->onKey = [this] (const juce::KeyPress& k) { return undoKey (k); };
        w->setContentOwned (ed, true);
        w->centreWithSize (1000, 560);
        w->setAlwaysOnTop (floating);
        w->setVisible (true);
        ed->scrollToNotes();
        editors[id] = std::move (w);
    }

    // ---- MIDI ----
    juce::MidiKeyboardState keyState;
    int midiScan = 0;

    struct KeysWindow final : juce::DocumentWindow
    {
        explicit KeysWindow (juce::MidiKeyboardState& st)
            : juce::DocumentWindow ("Keys", juce::Colour (0xff17191c), juce::DocumentWindow::closeButton), keys (st, juce::MidiKeyboardComponent::horizontalKeyboard)
        {
            setUsingNativeTitleBar (true);
            keys.setAvailableRange (24, 108);
            keys.setLowestVisibleKey (48);
            keys.setKeyWidth (22.0f);
            keys.setWantsKeyboardFocus (true);
            setContentNonOwned (&keys, false);
            setResizable (true, false);
            centreWithSize (900, 110);
        }
        void closeButtonPressed() override { setVisible (false); }
        juce::MidiKeyboardComponent keys;
    };
    std::unique_ptr<KeysWindow> keysWindow;

    void showKeys()
    {
        if (keysWindow == nullptr) keysWindow = std::make_unique<KeysWindow> (keyState);
        keysWindow->setAlwaysOnTop (floating);
        keysWindow->setVisible (true);
        keysWindow->toFront (true);
        keysWindow->keys.grabKeyboardFocus();
    }

    void handleNoteOn (juce::MidiKeyboardState*, int ch, int note, float vel) override { console.midiIn (juce::MidiMessage::noteOn (ch, note, vel)); }
    void handleNoteOff (juce::MidiKeyboardState*, int ch, int note, float vel) override { console.midiIn (juce::MidiMessage::noteOff (ch, note, vel)); }
    void handleIncomingMidiMessage (juce::MidiInput*, const juce::MidiMessage& m) override { forwardMidi (m); }   // the desk in use plays

    // turns on every MIDI input (a keyboard plugged in later is picked up by the timer)
    // the ones turned off in Session settings stay off; a device never seen before turns on unless that is switched off
    int midiDevices = -1;
    MidiPrefs midiPrefs;
    juce::StringArray midiSeen;
    void enableMidiInputs (bool force = false)
    {
        const auto devices = juce::MidiInput::getAvailableDevices();
        if (devices.size() == midiDevices && ! force) return;
        if (midiDevices < 0) midiPrefs.load();
        const bool first = midiSeen.isEmpty();
        midiDevices = devices.size();
        for (auto& d : devices)
        {
            const bool isNew = ! midiSeen.contains (d.identifier);
            midiSeen.addIfNotAlreadyThere (d.identifier);
            if (isNew && ! first && ! midiPrefs.autoNew && ! force) { midiPrefs.off.addIfNotAlreadyThere (d.identifier); midiPrefs.save(); }
            const bool on = ! midiPrefs.off.contains (d.identifier);
            if (deviceManager.isMidiInputDeviceEnabled (d.identifier) != on) deviceManager.setMidiInputDeviceEnabled (d.identifier, on);
        }
    }

    juce::Component::SafePointer<juce::DialogWindow> clickWindow;
    int clickWas = mdaw::Metronome::recordOnly;   // what the click button turns back on
    void showClick()
    {
        if (clickWindow != nullptr) { clickWindow->toFront (true); return; }
        auto* p = new ClickPanel (console.click);
        p->onChange = [this] { updateTransport(); };
        juce::DialogWindow::LaunchOptions o;
        o.content.setOwned (p);
        o.dialogTitle = "Click track";
        o.dialogBackgroundColour = juce::Colour (0xff24272b);
        o.useNativeTitleBar = true;
        o.resizable = false;
        clickWindow = o.launchAsync();
    }

    void showSessionSettings()
    {
        auto* s = new SessionSettings (deviceManager, console.deck, midiPrefs);
        s->onAudioDevice = [this] { showAudioSettings(); };
        s->onMidiChanged = [this] { enableMidiInputs (true); };
        juce::DialogWindow::LaunchOptions o;
        o.content.setOwned (s);
        o.dialogTitle = "Session settings";
        o.dialogBackgroundColour = juce::Colour (0xff24272b);
        o.useNativeTitleBar = true;
        o.resizable = false;
        o.launchAsync();
    }

    // a session made at another rate: ask the interface for that rate, or say the takes will play at the device's
    void matchSessionRate()
    {
        const double want = console.deck.sessionSampleRate;
        auto* dev = deviceManager.getCurrentAudioDevice();
        if (want <= 0 || dev == nullptr || std::abs (dev->getCurrentSampleRate() - want) < 1.0) return;
        auto setup = deviceManager.getAudioDeviceSetup();
        setup.sampleRate = want;
        const auto err = deviceManager.setAudioDeviceSetup (setup, true);
        auto* now = deviceManager.getCurrentAudioDevice();
        if (err.isEmpty() && now != nullptr && std::abs (now->getCurrentSampleRate() - want) < 1.0)
            flash ("The interface is now at " + juce::String (want / 1000.0, 1) + " kHz, the session's rate");
        else
            info ("Sample rate", "This session was made at " + juce::String (want / 1000.0, 1) + " kHz, but the interface could not switch to it"
                  + (now != nullptr ? " (it runs at " + juce::String (now->getCurrentSampleRate() / 1000.0, 1) + " kHz)" : juce::String())
                  + ". Pick the rate in File > Session settings, or in the interface's own control panel.");
    }

    void showReel() { showModule (reelModule); }

    // ---- the backdrop and the desktop (the app's window owns the backdrop) ----
public:
    std::function<void()> onShowDesktop;
    std::function<void (bool)> onBackdrop;
    std::function<bool()> backdropOn;
private:

    // the loop needs an area: without one it opens the reel to set it
    void setLoop (bool on)
    {
        auto& t = console.deck.transport;
        if (on && ! t.hasArea())
        {
            t.loopOn = false;
            loopB.setToggleState (false, juce::dontSendNotification);
            flash ("Drag along the reel's top bar to set the loop area");
            showReel();
            return;
        }
        t.loopOn = on;
        updateTransport();
    }

    // punch needs its points: without them it opens the reel to set them
    std::pair<int64_t, int64_t> areaAtPunch { -1, -1 };
    void setPunch (bool on)
    {
        auto& t = console.deck.transport;
        // the yellow render bar sets the punch area too (Umberto, December 26): drag it over the bad spot, park the
        // cursor before it and roll. It is taken when Punch goes on, if there are no punch points yet or the render
        // bar has moved since the last time (so points fine-tuned on the red punch bar stay)
        if (on && t.hasArea() && (! t.hasPunch() || std::pair { t.loopStart.load(), t.loopEnd.load() } != areaAtPunch))
        {
            t.punchIn = t.loopStart.load(); t.punchOut = t.loopEnd.load();
            t.loopOn = false;   // the bar marks the punch: playback runs straight through it
            flash ("Punch in and out over the render bar");
        }
        if (on && t.hasArea()) areaAtPunch = { t.loopStart.load(), t.loopEnd.load() };
        if (on && ! t.hasPunch())
        {
            t.punchOn = false;
            punchB.setToggleState (false, juce::dontSendNotification);
            flash ("Drag along the reel's punch bar (under the render bar) to set the punch-in and punch-out points");
            showReel();
            return;
        }
        t.punchOn = on;
        updateTransport();
        if (reelView != nullptr) reelView->repaint();
    }

    void punchMenu()
    {
        auto& d = console.deck;
        auto& t = d.transport;
        juce::PopupMenu m;
        m.addItem ("Punch on", t.hasPunch(), t.punchOn.load(), [this] { setPunch (! console.deck.transport.punchOn.load()); });
        m.addItem ("Punch points from the render range", t.hasArea() && ! d.isRecording(), false, [this]
        {
            auto& tt = console.deck.transport;
            tt.punchOut = tt.loopEnd.load(); tt.punchIn = tt.loopStart.load(); tt.punchOn = true;
            updateTransport(); if (reelView != nullptr) reelView->repaint();
        });
        m.addItem ("Clear the punch points", t.hasPunch() && ! d.isRecording(), false, [this]
        {
            auto& tt = console.deck.transport;
            tt.punchOn = false; tt.punchIn = 0; tt.punchOut = 0;
            updateTransport(); if (reelView != nullptr) reelView->repaint();
        });
        m.addSeparator();
        juce::PopupMenu pre, post, fade;
        for (int b : { 0, 1, 2, 4, 8 })
            pre.addItem (b == 0 ? juce::String ("None: start at the punch-in point") : juce::String (b) + (b == 1 ? " bar" : " bars"), true, d.preRollBars.load() == b, [this, b] { console.deck.preRollBars = b; });
        for (int b : { -1, 0, 1, 2, 4 })
            post.addItem (b < 0 ? juce::String ("Keep rolling until I stop") : b == 0 ? juce::String ("Stop at the punch-out point") : juce::String (b) + (b == 1 ? " bar, then stop" : " bars, then stop"),
                          true, d.postRollBars.load() == b, [this, b] { console.deck.postRollBars = b; });
        for (double ms : { 5.0, 10.0, 20.0, 40.0 })
            fade.addItem (juce::String ((int) ms) + " ms (alike) / " + juce::String ((int) (ms * 2.5)) + " ms (unlike)", true, std::abs (d.punchFadeMs.load() - ms) < 0.1, [this, ms] { console.deck.punchFadeMs = ms; });
        m.addSubMenu ("Pre-roll", pre);
        m.addSubMenu ("Post-roll", post);
        m.addSubMenu ("Crossfades at the punch edges", fade);
        m.addSeparator();
        m.addItem ("Keep the punch", d.punchWaiting(), false, [this] { keepB.onClick(); });
        m.addItem ("Discard the punch", d.punchWaiting(), false, [this] { discardB.onClick(); });
        m.showMenuAsync (juce::PopupMenu::Options());
    }

    void stopTape()
    {
        if (console.click.counting()) { console.click.cancelCountIn(); console.deck.abandonRecording(); updateStatus(); return; }
        console.deck.stop();
        if (autoReturn && ! deskMode()) console.deck.locate (returnPoint());   // Umberto, December 26: automatic return to zero
        updateStatus();
    }

    // where Stop (with return on) and undoing a take put the playhead: the start of the song, or when punching in, the
    // spot the cursor was set to before the tape rolled (ahead of the punch-in marker, for the run-up), take after take
    int64_t rollFrom = 0;
    void noteCursor() { if (! rollingOrCounting()) rollFrom = console.deck.transport.position.load(); }
    int64_t returnPoint() const { return console.deck.transport.punching() ? rollFrom : 0; }
    void playTape() { noteCursor(); console.deck.play(); }

    // return to zero on Stop: remembered on this computer, on unless turned off (Transport menu)
    static juce::File autoReturnFile() { return edition::dataFolder().getChildFile ("return-to-zero.txt"); }
    bool autoReturn = autoReturnFile().loadFileAsString().trim() != "off";
    void setAutoReturn (bool on)
    {
        autoReturn = on;
        autoReturnFile().getParentDirectory().createDirectory();
        autoReturnFile().replaceWithText (on ? "on" : "off");
        rtz.setToggleState (on, juce::dontSendNotification);
    }

    bool rollingOrCounting() const { return console.deck.isRolling() || console.click.counting(); }

    // Rec: from a stop, with the click on and a count-in set, the click counts the bars in first and the take starts
    // on the downbeat after them
    void startRecording()
    {
        auto& click = console.click;
        if (click.counting()) return;
        noteCursor();
        auto& ph = HostPlayHead::get();
        // punch from a stop: back up to the pre-roll before the punch-in point, so you hear the old part going in
        if (console.deck.transport.punching() && ! console.deck.isRolling())
        {
            auto& t = console.deck.transport;
            const double bar = t.sampleRate.load() * 60.0 / std::clamp (ph.bpm.load(), 20.0, 400.0) * ph.numerator.load() * 4.0 / std::max (1, ph.denominator.load());
            console.deck.locate (std::max<int64_t> (0, t.punchIn.load() - (int64_t) (console.deck.preRollBars.load() * bar)));
        }
        const auto count = click.when.load() != mdaw::Metronome::off && ! console.deck.isRolling()
                         ? click.countInLength (ph.bpm.load(), ph.numerator.load(), ph.denominator.load()) : 0;
        const bool desksArmed = ! deskMode() && desksOn.load() && prepareDesks();   // linked desks get their armed tracks ready
        if (! console.deck.record (count == 0))
        {
            if (desksArmed)   // only desks have armed tracks: this tape rolls (and counts in) for them
            {
                if (count > 0) click.startCountIn (count); else console.deck.transport.state = Transport::recording;
                return;
            }
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Record",
                                                    "Arm at least one track first: press R on its channel strip.");
            return;
        }
        if (count > 0) click.startCountIn (count);
    }

    // the tempo box: drag up or down on it to change the tempo (0.5 BPM a pixel, Shift for fine steps of 0.05),
    // double-click to type it
    struct TempoLabel final : juce::Label
    {
        std::function<void (double)> onDrag;
        double startBpm = 120.0;
        bool dragged = false;
        void mouseDown (const juce::MouseEvent& e) override
        {
            startBpm = HostPlayHead::get().bpm.load(); dragged = false;
            juce::Label::mouseDown (e);
        }
        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (isBeingEdited()) return;
            const int dy = -e.getDistanceFromDragStartY();
            if (! dragged && std::abs (dy) < 2) return;
            dragged = true;
            const double step = e.mods.isShiftDown() ? 0.05 : 0.5;
            const double v = std::clamp (std::round ((startBpm + dy * step) * 10.0) / 10.0, 20.0, 400.0);
            if (onDrag) onDrag (v);
        }
        void mouseUp (const juce::MouseEvent& e) override { if (! dragged) juce::Label::mouseUp (e); }
    };
    TempoLabel tempo;
    juce::Label meter;
    // tap tempo: the gaps between the last few taps set the tempo (a pause of 2 seconds starts over)
    juce::TextButton tapB { "TAP" };
    std::vector<double> taps;
    void tapTempo()
    {
        const double now = juce::Time::getMillisecondCounterHiRes() * 0.001;
        if (! taps.empty() && now - taps.back() > 2.0) taps.clear();
        taps.push_back (now);
        if (taps.size() > 5) taps.erase (taps.begin());
        if (taps.size() < 2) return;
        const double gap = (taps.back() - taps.front()) / (double) (taps.size() - 1);
        const double v = std::clamp (std::round (600.0 / gap) / 10.0, 20.0, 400.0);
        HostPlayHead::get().bpm = v;
        showTempo();
    }
    void showTempo()
    {
        auto& ph = HostPlayHead::get();
        if (! tempo.isBeingEdited()) tempo.setText (juce::String (ph.bpm.load(), 1) + " BPM", juce::dontSendNotification);
        if (! meter.isBeingEdited()) meter.setText (juce::String (ph.numerator.load()) + "/" + juce::String (ph.denominator.load()), juce::dontSendNotification);
    }

    void updateTransport()
    {
        showTempo();
        auto& d = console.deck;
        const double t = d.seconds();
        const int mins = (int) (t / 60.0);
        clock.setText (juce::String (mins).paddedLeft ('0', 2) + ":" + juce::String (t - 60.0 * mins, 2).paddedLeft ('0', 5), juce::dontSendNotification);
        if (console.click.counting())   // the count-in: the beats still to go
        {
            auto& ph = HostPlayHead::get();
            const double beat = console.click.beatLength (ph.bpm.load(), ph.denominator.load());
            clock.setText ("Count " + juce::String ((int) std::ceil ((double) console.click.countRemaining() / std::max (1.0, beat))), juce::dontSendNotification);
        }
        clickB.setColour (juce::TextButton::buttonColourId, console.click.when.load() != mdaw::Metronome::off ? juce::Colour (0xff3d8fd1) : juce::Colour (0xff2e3238));
        clickB.setButtonText (console.click.when.load() != mdaw::Metronome::off ? "Click" : "Click off");
        const bool rec = d.isRecording();
        loopB.setToggleState (d.transport.loopOn.load(), juce::dontSendNotification);
        punchB.setToggleState (d.transport.punchOn.load(), juce::dontSendNotification);
        d.prunePunch();   // an undo may have taken a waiting punch away
        if (d.punchWaiting() != keepB.isVisible()) resized();
        compareB.setToggleState (d.comparingPunch(), juce::dontSendNotification);
        if (d.punchPassRecording() && d.postRollBars.load() >= 0)   // the post-roll is over: stop by itself
        {
            auto& ph = HostPlayHead::get();
            const double bar = d.transport.sampleRate.load() * 60.0 / std::clamp (ph.bpm.load(), 20.0, 400.0) * ph.numerator.load() * 4.0 / std::max (1, ph.denominator.load());
            if (d.transport.position.load() >= d.punchPassEnd() + (int64_t) (d.postRollBars.load() * bar))
            {
                stopTape();
                flash ("Punch recorded: play it back, then Keep punch or Discard (Compare plays the old part)");
            }
        }
        blink = (blink + 1) % 30;
        recB.setColour (juce::TextButton::buttonColourId, rec ? (blink < 15 ? juce::Colour (0xffd0453a) : juce::Colour (0xff7a2a24)) : juce::Colour (0xff2e3238));
        playB.setColour (juce::TextButton::buttonColourId, d.isRolling() && ! rec ? juce::Colour (0xff3f8f5a) : juce::Colour (0xff2e3238));
        clock.setColour (juce::Label::textColourId, rec ? juce::Colour (0xffff6b5e) : juce::Colour (0xffe8ebef));
        {
            auto& ph = HostPlayHead::get();
            const auto countText = console.click.counting() ? clock.getText() : juce::String();
            const auto songEnd = d.lastSample();
            songClock.update (d.transport.position.load(), d.transport.sampleRate.load(), ph.bpm.load(), ph.numerator.load(), ph.denominator.load(), songEnd, rec, countText);
            if (bigClock != nullptr && bigClock->isVisible())
                bigClock->face.update (d.transport.position.load(), d.transport.sampleRate.load(), ph.bpm.load(), ph.numerator.load(), ph.denominator.load(), songEnd, rec, countText);
            if (countText.isEmpty()) clock.setText (songClock.text(), juce::dontSendNotification);
        }
        if (transportWindow != nullptr && transportWindow->isVisible())
        {
            auto& p = transportWindow->panel;
            p.clock.setText (clock.getText(), juce::dontSendNotification);
            p.clock.setColour (juce::Label::textColourId, clock.findColour (juce::Label::textColourId));
            p.tempo.setText (tempo.getText() + "  " + meter.getText(), juce::dontSendNotification);
            p.recB.setColour (juce::TextButton::buttonColourId, recB.findColour (juce::TextButton::buttonColourId));
            p.playB.setColour (juce::TextButton::buttonColourId, playB.findColour (juce::TextButton::buttonColourId));
            p.loopB.setToggleState (console.deck.transport.loopOn.load(), juce::dontSendNotification);
        }
    }
    juce::Label status, brand;
    std::unique_ptr<PatchbayView> patchbay;

    void layoutBay()
    {
        patchbay->setSize (std::max (patchbay->idealWidth(), bayViewport.getWidth()), bayViewport.getHeight() - bayViewport.getScrollBarThickness());
    }

    // renders an aux bus faster than real time, with a progress bar, then plays the render in its place
    class RenderWindow final : public juce::ThreadWithProgressWindow
    {
    public:
        RenderWindow (const juce::String& title, RenderPass& r, std::function<void()> done)
            : juce::ThreadWithProgressWindow (title, true, true), render (r), onDone (std::move (done)) {}
        void run() override { render.run ([this] (double p) { setProgress (p); return ! threadShouldExit(); }); }
        void threadComplete (bool) override { if (onDone) onDone(); }
    private:
        RenderPass& render;
        std::function<void()> onDone;
    };
    std::unique_ptr<RenderPass> render;
    std::unique_ptr<RenderWindow> renderWindow;

    // renders a bus, a channel or an instrument track and plays the file in place of its plugins
    void freezeTrack (Console::FreezeRef ref)
    {
        if (render != nullptr) return;
        deviceManager.removeAudioCallback (this);   // the render drives the engine itself
        auto pass = std::make_unique<FreezeRender> (console, ref);
        auto* fr = pass.get();
        juce::String err;
        if (! fr->start (err))
        {
            deviceManager.addAudioCallback (this);
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Freeze", err);
            return;
        }
        render = std::move (pass);
        renderWindow = std::make_unique<RenderWindow> ("Freezing " + juce::String (console.target (ref).name) + "...", *render, [this, fr]
        {
            juce::String e;
            const bool ok = fr->finish (e);
            deviceManager.addAudioCallback (this);
            if (! ok && e.isNotEmpty()) juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Freeze", e);
            juce::MessageManager::callAsync ([this] { renderWindow.reset(); render.reset(); structureChanged(); });
        });
        renderWindow->launchThread();
    }

    // ---- an instrument rendered to new audio tracks (RenderTracksDialog) ----
    std::unique_ptr<juce::DialogWindow> renderTracksWindow;
    void askRenderTracks (int k)
    {
        if (render != nullptr || k < 0 || k >= (int) console.instruments.size()) return;
        auto unit = console.instruments[(size_t) k].src->unit();
        if (unit == nullptr) return;
        auto* d = new RenderTracksDialog (*unit, console.deck.transport.hasArea(), console.deck.lastSample() > 0);
        d->onClose = [this] { juce::MessageManager::callAsync ([this] { renderTracksWindow.reset(); }); };
        d->onRender = [this, k] (std::vector<InstrumentRender::Out> outs, bool all, bool area)
        {
            juce::MessageManager::callAsync ([this, k, outs, all, area] { renderTracksWindow.reset(); renderTracks (k, outs, all, area); });
        };
        juce::DialogWindow::LaunchOptions o;
        o.content.setOwned (d);
        o.dialogTitle = "Render to new tracks";
        o.dialogBackgroundColour = juce::Colour (0xff1b1d20);
        o.useNativeTitleBar = true;
        o.resizable = false;
        o.componentToCentreAround = this;
        renderTracksWindow.reset (o.create());
        renderTracksWindow->setVisible (true);
        darkTitleBar (*renderTracksWindow);
    }

    void renderTracks (int k, std::vector<InstrumentRender::Out> outs, bool all, bool area)
    {
        if (render != nullptr) return;
        if ((int) outs.size() > console.room())
        {
            info ("Render to new tracks", "There is room for " + juce::String (console.room()) + " more tracks on the console; pick fewer outputs.");
            return;
        }
        auto& t = console.deck.transport;
        const int64_t from = area ? t.loopStart.load() : 0, to = area ? t.loopEnd.load() : console.deck.lastSample();
        deviceManager.removeAudioCallback (this);
        auto pass = std::make_unique<InstrumentRender> (console, k, from, to, bounceTail ? 3.0 : 0.0, outs, all);
        auto* ir = pass.get();
        juce::String err;
        if (! ir->start (err))
        {
            deviceManager.addAudioCallback (this);
            info ("Render to new tracks", err);
            return;
        }
        render = std::move (pass);
        const auto instName = console.instruments[(size_t) k].src->unit()->name();
        renderWindow = std::make_unique<RenderWindow> ("Rendering " + instName + "...", *render, [this, ir, instName]
        {
            juce::String e;
            const bool ok = ir->finish (e);
            deviceManager.addAudioCallback (this);
            const auto files = ir->outputFiles();
            const auto o = ir->outputs();
            const int64_t at = ir->startSample();
            juce::MessageManager::callAsync ([this, ok, e, files, o, at, instName]
            {
                renderWindow.reset(); render.reset();
                if (! ok) { if (e.isNotEmpty()) info ("Render to new tracks", e); structureChanged(); return; }
                const int made = putOnNewTracks (instName.substring (0, 14) + " render", files, o, at);
                structureChanged();
                flash ("Rendered " + juce::String (made) + (made == 1 ? " track" : " tracks") + " from " + instName + " (a new section on the console)");
            });
        });
        renderWindow->launchThread();
    }

    // ---- importing audio (AudioImport.h): drops on the reel, Import audio..., and bounces brought back in ----
    std::unique_ptr<juce::FileChooser> importChooser;
    std::unique_ptr<juce::ThreadWithProgressWindow> importJob;
    void chooseAudioToImport (int lane, int64_t at)
    {
        importChooser = std::make_unique<juce::FileChooser> ("Import audio (WAV, AIFF, FLAC, OGG, MP3, M4A, WMA, or the sound of a video)",
                                                             juce::File::getSpecialLocation (juce::File::userMusicDirectory),
                                                             "*.wav;*.wave;*.bwf;*.aif;*.aiff;*.aifc;*.flac;*.ogg;*.oga;*.mp3;*.m4a;*.aac;*.mp4;*.m4v;*.mov;*.wma;*.wmv;*.caf;*.opus;*.rf64;*.w64;*.au");
        importChooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles | juce::FileBrowserComponent::canSelectMultipleItems,
            [this, lane, at] (const juce::FileChooser& fc)
            {
                juce::StringArray paths;
                for (auto& f : fc.getResults()) paths.add (f.getFullPathName());
                if (! paths.isEmpty()) importAudio (paths, lane, at);
            });
    }

    // converts every file to the session's sample rate and recording format (in the background, with progress and
    // Cancel), then puts them on lane and the tracks below it, or on a new section of tracks when lane is -1 or the
    // files run past the last track. Files that can't be used are listed afterwards.
    // .mid files dropped on the Reel away from an instrument lane: the first instrument track takes them (one after
    // another, from the drop's beat), or a new one is made for them
    void importMidi (const juce::StringArray& paths, double beat)
    {
        if (console.deck.isRecording()) return;
        bool made = false;
        if (console.deck.midiList().empty()) { if (! console.addInstrument()) return; made = true; }
        if (console.deck.midiList().empty()) return;
        auto& track = *console.deck.midiList().front().track;
        double at = beat; int n = 0;
        for (auto& p : paths)
            if (auto c = midifile::read (juce::File (p)))
            {
                c->start = at;
                at += std::max (1.0, c->length);
                track.add (c); ++n;
            }
        if (made) structureChanged();
        if (reelView != nullptr) reelView->reel().repaint();
        if (n > 0) flash ("MIDI onto " + juce::String (console.deck.midiList().front().name) + (made ? " (a new instrument track: load an instrument on it)" : juce::String()));
    }

    void importAudio (const juce::StringArray& paths, int lane, int64_t at)
    {
        if (console.deck.isRecording()) return;
        struct Job final : juce::ThreadWithProgressWindow
        {
            Job (juce::StringArray p, juce::File d, double r, int b) : juce::ThreadWithProgressWindow ("Importing audio...", true, true), paths (std::move (p)), dir (d), rate (r), bits (b) {}
            void run() override
            {
                for (int i = 0; i < paths.size() && ! threadShouldExit(); ++i)
                {
                    setStatusMessage ("Converting " + juce::File (paths[i]).getFileName() + " to the session's settings...");
                    auto r = audioimport::convert (juce::File (paths[i]), dir, rate, bits, [this, i] (double f)
                    {
                        setProgress (((double) i + f) / (double) paths.size());
                        return ! threadShouldExit();
                    });
                    results.push_back (r);
                }
            }
            void threadComplete (bool) override { if (done) done(); }
            juce::StringArray paths; juce::File dir; double rate; int bits;
            std::vector<audioimport::Result> results;
            std::function<void()> done;
        };
        console.deck.ensureFolder();
        const double rate = console.deck.transport.sampleRate.load() > 0 ? console.deck.transport.sampleRate.load() : 48000.0;
        if (importJob != nullptr) return;   // one import at a time
        auto* job = new Job (paths, console.deck.reelFolder().getChildFile ("Imported"), rate, console.deck.recordBits.load());
        importJob.reset (job);
        juce::Component::SafePointer<MainComponent> sp (this);
        job->done = [sp, job, lane, at]
        {
            auto results = job->results;
            juce::MessageManager::callAsync ([sp, results, lane, at]
            {
                if (sp == nullptr) return;
                sp->importJob.reset();
                sp->placeImported (results, lane, at);
            });
        };
        job->launchThread();
    }

    void placeImported (const std::vector<audioimport::Result>& results, int lane, int64_t at)
    {
        juce::StringArray problems;
        std::vector<juce::File> fresh;
        for (auto& r : results)
            if (r.problem == "cancelled") continue;
            else if (r.problem.isNotEmpty()) problems.add (r.problem);
            else fresh.push_back (r.file);
        auto& tracks = console.deck.trackList();
        size_t k = 0;
        int placed = 0;
        if (lane >= 0)
            for (; k < fresh.size() && lane + (int) k < (int) tracks.size(); ++k)
            {
                auto t = console.deck.restoreTake (fresh[k], at, 0, std::numeric_limits<int64_t>::max() / 4, 0, 0, false);
                if (t == nullptr) { problems.add (fresh[k].getFileName() + ": could not be read back"); continue; }
                auto& tr = *tracks[(size_t) lane + k].track;
                auto list = std::make_shared<TakeList> (*tr.takes);
                list->takes.push_back (t);
                tr.publish (list);
                ++placed;
            }
        if (k < fresh.size())
        {
            std::vector<juce::File> rest (fresh.begin() + (long) k, fresh.end());
            std::vector<InstrumentRender::Out> names;
            for (auto& f : rest) names.push_back ({ f.getFileNameWithoutExtension().substring (0, 14) });
            if ((int) rest.size() > console.room()) problems.add ("No room on the console for " + juce::String ((int) rest.size()) + " more tracks");
            else if (console.deck.isRolling()) problems.add ("Stop the tape to add new tracks for the imported files");
            else placed += putOnNewTracks ("Imported", rest, names, at);
        }
        structureChanged();
        if (placed > 0) flash ("Imported " + juce::String (placed) + (placed == 1 ? " file" : " files") + ", converted to the session's settings");
        if (! problems.isEmpty()) info ("Import audio", problems.joinIntoString ("\n"));
    }

    // after a bounce: import it onto a new track (where it was bounced from), show the file, or neither
    void offerImport (const juce::File& file, int64_t at)
    {
        const bool canImport = console.deck.openReader (file) != nullptr;   // MP3 bounces are for sharing, not the reel
        if (! canImport) { file.revealToUser(); return; }
        juce::AlertWindow::showYesNoCancelBox (juce::MessageBoxIconType::QuestionIcon, "Bounce",
            "Bounced to " + file.getFileName() + ".\n\nImport it as a new track? It goes on a new section, lined up where it was bounced from.",
            "Import as a new track", "Show the file", "Close", this,
            juce::ModalCallbackFunction::create ([this, file, at] (int r)
            {
                if (r == 2) { file.revealToUser(); return; }
                if (r != 1) return;
                if (console.deck.isRolling()) { info ("Bounce", "Stop the tape first."); return; }
                if (console.room() < 1) { info ("Bounce", "There is no room for another track on the console."); return; }
                importAudio ({ file.getFullPathName() }, -1, at);   // the same import as a drop: a copy at the session's settings
            }));
    }

    // the rendered files on the tape tracks of a new section, one each, named after the outputs
    int putOnNewTracks (const juce::String& sectionName, const std::vector<juce::File>& files, const std::vector<InstrumentRender::Out>& outs, int64_t at)
    {
        if (files.empty() || ! console.addSection (sectionName.toStdString(), (int) files.size())) return 0;
        auto& sec = console.sections.back();
        int made = 0;
        for (size_t i = 0; i < files.size() && i < sec.channels.size(); ++i)
        {
            auto& ch = sec.channels[i];
            ch.label = outs[i].name.toStdString();
            auto r = console.deck.openReader (files[i]);
            if (r == nullptr) continue;
            const int64_t len = r->lengthInSamples;
            r.reset();
            auto take = console.deck.restoreTake (files[i], at, 0, len, 0, 0, false);
            if (take == nullptr) continue;
            auto list = std::make_shared<TakeList>();
            list->takes.push_back (take);
            ch.tape->publish (list);
            ++made;
        }
        console.refreshNames();   // the reel shows the outputs' names
        console.commit();
        return made;
    }

    // ---- bouncing the mix ----
    bool bounceTail = true;
    // the bounce format, remembered between runs
    BounceFormat bounceFormat { loadBounceFormat() };
    static juce::File bounceFormatFile() { return stateFile().getSiblingFile ("bounce-format.txt"); }
    static BounceFormat loadBounceFormat() { return BounceFormat::fromString (bounceFormatFile().loadFileAsString()); }
    void saveBounceFormat() { bounceFormatFile().getParentDirectory().createDirectory(); bounceFormatFile().replaceWithText (bounceFormat.toString()); }

    // the bounce prompt (BounceDialog.h): range, file type, bit depth, sample rate, channels, tail, and what would
    // make it silent
    std::unique_ptr<juce::DialogWindow> bounceWindow;
    bool lastBounceArea = false;
    void bounceMenu()
    {
        if (render != nullptr || bounceChooser != nullptr) return;
        if (console.deck.isRolling()) { juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Bounce", "Stop the tape first."); return; }
        if (bounceWindow != nullptr) { bounceWindow->toFront (true); return; }
        BounceDialog::Choice c; c.area = lastBounceArea; c.tail = bounceTail; c.format = bounceFormat;
        if (c.format.tags.title.isEmpty()) c.format.tags.title = bounceFolder().getParentDirectory().getFileName();   // the song's name
        if (c.format.tags.year.isEmpty()) c.format.tags.year = juce::String (juce::Time::getCurrentTime().getYear());
        auto* d = new BounceDialog (c, console.deck.transport.hasArea(), console.deck.transport.sampleRate.load(), [this] (bool area) { return bounceCheck (area); });
        d->onBounce = [this] (const BounceDialog::Choice& ch)
        {
            bounceFormat = ch.format; bounceTail = ch.tail; lastBounceArea = ch.area;
            saveBounceFormat();
            juce::MessageManager::callAsync ([this, area = ch.area] { bounceWindow.reset(); bounce (area); });
        };
        d->onCancel = [this] { juce::MessageManager::callAsync ([this] { bounceWindow.reset(); }); };
        struct Win final : juce::DialogWindow
        {
            std::function<void()> closed;
            Win() : DialogWindow ("Bounce the mix", juce::Colour (0xff24272b), true, true) {}
            void closeButtonPressed() override { if (closed) closed(); }
        };
        auto w = std::make_unique<Win>();
        w->closed = [this] { juce::MessageManager::callAsync ([this] { bounceWindow.reset(); }); };
        w->setUsingNativeTitleBar (true);
        w->setContentOwned (d, true);
        w->centreAroundComponent (this, d->getWidth(), d->getHeight());
        w->setVisible (true);
        bounceWindow = std::move (w);
    }

    // what would make a bounce silent, or not what plays: one line each
    juce::StringArray bounceCheck (bool area)
    {
        juce::StringArray w, muted;
        auto& t = console.deck.transport;
        const int64_t from = area ? t.loopStart.load() : 0, to = area ? t.loopEnd.load() : console.deck.lastSample();
        int withTakes = 0, heard = 0, inRange = 0;
        bool anySolo = false;
        for (auto& sec : console.sections) for (auto& ch : sec.channels) anySolo = anySolo || ch.dsp->solo.load();
        int n = 0;
        for (auto& sec : console.sections)
            for (auto& ch : sec.channels)
            {
                ++n;
                if (ch.tape->takes->takes.empty()) continue;
                ++withTakes;
                bool covers = false;
                for (auto& tk : ch.tape->takes->takes) covers = covers || (tk->start < to && tk->end() > from);
                if (covers) ++inRange;
                const juce::String name = ch.label.empty() ? juce::String (sec.name) + " " + juce::String ((int) (&ch - sec.channels.data()) + 1) : juce::String (ch.label);
                if (ch.dsp->mute.load()) muted.add (name);
                else if (! anySolo || ch.dsp->solo.load()) ++heard;
            }
        if (console.deck.lastSample() == 0) w.add ("Nothing is recorded yet: the bounce would be silent.");
        else if (inRange == 0 && console.instruments.empty()) w.add ("No take is inside " + juce::String (area ? "the loop / render area" : "the song") + ": the bounce would be silent.");
        if (muted.size() > 0) w.add ("Muted: " + muted.joinIntoString (", ") + (heard == 0 && console.instruments.empty() ? ". Every track with takes is muted, so the bounce would be silent." : "."));
        else if (withTakes > 0 && heard == 0 && anySolo) w.add ("A solo is on, on a track with nothing recorded: the tracks with takes are silenced.");
        if (console.master->faderDb.load() <= -89.0f) w.add ("The master fader is all the way down.");
        return w;
    }

    // ---- latency correction (Latency.h) ----
    latency::LoopbackProbe probe;
    bool probing = false;
    int probeOut = 0, probeIn = 0;

    static juce::File latencyFile() { return stateFile().getSiblingFile ("latency.xml"); }

    // the interface as it is set up now: a measurement belongs to one device, rate and buffer size
    juce::String deviceKey()
    {
        auto* d = deviceManager.getCurrentAudioDevice();
        if (d == nullptr) return {};
        return d->getTypeName() + "|" + d->getName() + "|" + juce::String (d->getCurrentSampleRate()) + "|" + juce::String (d->getCurrentBufferSizeSamples());
    }

    // the measured round trip for this setup, or -1
    int measuredRoundTrip()
    {
        const auto key = deviceKey();
        if (key.isEmpty()) return -1;
        if (key != cachedKey)
        {
            cachedKey = key; cachedTrip = -1;
            if (auto x = juce::XmlDocument::parse (latencyFile()))
                for (auto* e : x->getChildWithTagNameIterator ("Device"))
                    if (e->getStringAttribute ("key") == key) cachedTrip = e->getIntAttribute ("roundTrip", -1);
        }
        return cachedTrip;
    }
    juce::String cachedKey;
    int cachedTrip = -1;

    void storeRoundTrip (int samples)   // -1 forgets it
    {
        const auto key = deviceKey();
        auto x = juce::XmlDocument::parse (latencyFile());
        if (x == nullptr) x = std::make_unique<juce::XmlElement> ("Latency");
        for (auto* e : x->getChildWithTagNameIterator ("Device")) if (e->getStringAttribute ("key") == key) { x->removeChildElement (e, true); break; }
        if (samples >= 0) { auto* e = x->createNewChildElement ("Device"); e->setAttribute ("key", key); e->setAttribute ("roundTrip", samples); }
        latencyFile().getParentDirectory().createDirectory();
        x->writeTo (latencyFile());
        cachedKey = {};
    }

    // the interface's round trip: measured if it has been, else what the driver says
    int roundTrip()
    {
        if (const int m = measuredRoundTrip(); m >= 0) return m;
        if (auto* d = deviceManager.getCurrentAudioDevice()) return d->getInputLatencyInSamples() + d->getOutputLatencyInSamples();
        return 0;
    }

    juce::String ms (int samples) const
    {
        const double sr = std::max (1.0, console.deck.transport.sampleRate.load());
        return juce::String (1000.0 * samples / sr, 2) + " ms (" + juce::String (samples) + " samples)";
    }

    void latencyMenu()
    {
        juce::PopupMenu m;
        const int measured = measuredRoundTrip();
        m.addSectionHeader ("New takes move earlier by " + ms (roundTrip() + console.engine.latency()));
        m.addItem ("Interface round trip: " + ms (roundTrip()) + (measured >= 0 ? ", measured" : ", as the driver reports it"), false, false, [] {});
        m.addItem ("Console plugin delay: " + ms (console.engine.latency()), false, false, [] {});
        m.addSeparator();
        m.addItem ("Measure the round trip (loopback)...", deviceManager.getCurrentAudioDevice() != nullptr && ! console.deck.isRolling(), false, [this] { askLoopback(); });
        m.addItem ("Forget the measurement (use what the driver reports)", measured >= 0, false, [this] { storeRoundTrip (-1); flash ("Using the driver's figure: " + ms (roundTrip())); });
        m.addSeparator();
        m.addItem ("Check the plugins' latency", [this] { checkPlugins(); });
        bool anyFix = false;
        forEachVst3 ([&] (Vst3Unit& u) { anyFix |= u.latencyFix.load() >= 0; });
        m.addItem ("Trust every plugin's own figure again", anyFix, false, [this]
        {
            forEachVst3 ([] (Vst3Unit& u) { u.latencyFix = -1; });
            structureChanged();
            flash ("Plugin latency corrections cleared");
        });
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (latencyB));
    }

    void askLoopback()
    {
        auto* d = deviceManager.getCurrentAudioDevice();
        if (d == nullptr) return;
        auto names = [] (const juce::StringArray& all, const juce::BigInteger& on)
        {
            juce::StringArray v;
            for (int i = 0; i < all.size(); ++i) if (on[i]) v.add (all[i]);
            return v;
        };
        const auto outs = names (d->getOutputChannelNames(), d->getActiveOutputChannels());
        const auto ins = names (d->getInputChannelNames(), d->getActiveInputChannels());
        if (outs.isEmpty() || ins.isEmpty()) { info ("Latency", "Turn on at least one input and one output in Audio settings first."); return; }
        auto* w = new juce::AlertWindow ("Measure the round trip",
            "Connect the output to the input with a cable (turn speakers and headphones down: it plays a few clicks), or hold a "
            "mic close to a speaker. The app plays five short bursts out and listens for them coming back.", juce::MessageBoxIconType::NoIcon);
        w->addComboBox ("out", outs, "Play out of");
        w->addComboBox ("in", ins, "Listen on");
        if (auto* c = w->getComboBoxComponent ("out")) c->setSelectedItemIndex (0);
        if (auto* c = w->getComboBoxComponent ("in")) c->setSelectedItemIndex (0);
        w->addButton ("Measure", 1, juce::KeyPress (juce::KeyPress::returnKey));
        w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
        w->enterModalState (true, juce::ModalCallbackFunction::create ([this, w] (int result)
        {
            if (result != 1) return;
            probeOut = w->getComboBoxComponent ("out")->getSelectedItemIndex();
            probeIn = w->getComboBoxComponent ("in")->getSelectedItemIndex();
            console.deck.stop();
            probe.start (probeOut, probeIn, console.deck.transport.sampleRate.load());
            probing = true;
            flash ("Measuring the round trip...");
        }), true);
    }

    void loopbackDone()
    {
        probing = false;
        const auto r = probe.result();
        const float peak = probe.inputPeak();
        if (! r.found())
        {
            info ("Latency", peak < 0.005f ? juce::String ("Nothing came back on that input. Check the cable (or the mic) and the channels, and try again.")
                                           : "The bursts came back too unclear to measure (match " + juce::String (juce::roundToInt (r.score * 100)) + "%). "
                                             "Try a cable instead of a mic, or a little more level.");
            return;
        }
        auto* d = deviceManager.getCurrentAudioDevice();
        const int reported = d != nullptr ? d->getInputLatencyInSamples() + d->getOutputLatencyInSamples() : 0;
        storeRoundTrip (r.lag);
        console.deck.recordLatency = r.lag + console.engine.latency();
        info ("Latency", "Round trip measured: " + ms (r.lag) + ", match " + juce::String (juce::roundToInt (r.score * 100)) + "%"
                         + (r.inverted ? " (it came back upside down: one of the cables or the interface flips polarity)" : "") + ".\n"
                         "The driver reports " + ms (reported) + ".\n\nNew takes now move earlier by " + ms (r.lag + console.engine.latency())
                         + " (round trip plus the console's plugin delay). This is kept for this interface at this rate and buffer size.");
    }

    // ---- plugins a session uses that are not on this computer (MissingPlugins.h) ----
    void showMissing()
    {
        int swappable = 0;
        forEachRack ([&] (InsertRack& r)
        {
            for (auto& u : r.units())
                if (auto* m = dynamic_cast<MissingUnit*> (u.get()); m != nullptr && missing::standInKind (m->plugName, m->category).isNotEmpty()) ++swappable;
        });
        auto w = std::make_unique<missing::Window> (missing::group (inserts.missing),
            [safe = juce::Component::SafePointer<MainComponent> (this)] { return safe != nullptr ? safe->swapInOurs() : 0; }, swappable);
        juce::DialogWindow::LaunchOptions o;
        o.content.setOwned (w.release());
        o.dialogTitle = "Plugins not on this computer";
        o.componentToCentreAround = this;
        o.useNativeTitleBar = true;
        o.resizable = false;
        o.escapeKeyTriggersCloseButton = true;
        o.launchAsync();
    }

    // our closest plugin in every slot whose plugin is missing and has a real match; returns how many
    int swapInOurs()
    {
        int n = 0, carried = 0;
        forEachRack ([&] (InsertRack& r)
        {
            for (int s = 0; s < InsertRack::kSlots; ++s)
                if (auto* m = dynamic_cast<MissingUnit*> (r.units()[(size_t) s].get()))
                {
                    int c = 0;
                    if (auto u = missing::standIn (*m, c)) { r.set (s, u); ++n; carried += c; }
                }
        });
        if (n > 0)
        {
            if (inserts.onChanged) inserts.onChanged();
            flash (juce::String (n) + (n == 1 ? " stand-in" : " stand-ins") + " of ours put in, " + juce::String (carried)
                   + " settings carried over (adjust by ear; Ctrl Z takes them out)");
        }
        return n;
    }

    // a stand-in of ours whose original plugin is on this computer now: offer to put the original back
    void offerOriginalsBack()
    {
        auto find = [this]
        {
            std::vector<std::pair<InsertRack*, int>> back;
            forEachRack ([&] (InsertRack& r)
            {
                for (int s = 0; s < InsertRack::kSlots; ++s)
                    if (auto& u = r.units()[(size_t) s]; u != nullptr && u->standInFor != nullptr)
                        if (auto* p = u->standInFor->getChildByName ("PLUGIN"))
                        {
                            juce::PluginDescription d;
                            if (d.loadFromXml (*p) && vst3find::isThere (d)) back.push_back ({ &r, s });
                        }
            });
            return back;
        };
        const auto back = find();
        if (back.empty()) return;
        juce::StringArray names;
        for (auto& [r, s] : back)
            if (auto* p = r->units()[(size_t) s]->standInFor->getChildByName ("PLUGIN")) names.addIfNotAlreadyThere (p->getStringAttribute ("name"));
        juce::AlertWindow::showOkCancelBox (juce::MessageBoxIconType::QuestionIcon, "Put the originals back",
            names.joinIntoString (", ") + (names.size() == 1 ? " is" : " are") + " installed on this computer now. This session has our stand-in"
            + (back.size() == 1 ? "" : "s") + " in " + (back.size() == 1 ? "its place" : "their places") + ".\n\nPut the original back, with the settings it was saved with? Ctrl Z brings ours back.",
            "Put back", "Keep ours", this,
            juce::ModalCallbackFunction::create ([safe = juce::Component::SafePointer<MainComponent> (this), find] (int r)
            {
                if (safe == nullptr || r == 0) return;
                int n = 0;
                for (auto& [rack, s] : find())
                {
                    const auto x = *rack->units()[(size_t) s]->standInFor;
                    if (safe->inserts.restoreUnit (*rack, s, x, safe->sessionFile.getParentDirectory()).isEmpty()) ++n;
                }
                if (safe->inserts.onChanged) safe->inserts.onChanged();
                safe->flash (juce::String (n) + (n == 1 ? " original plugin" : " original plugins") + " back in place");
            }));
    }

    template <class F> void forEachRack (F&& f)
    {
        for (auto* ch : console.allChannels()) f (*ch->rack);
        for (auto& b : console.buses) f (*b.rack);
        for (auto& t : console.instruments) f (*t.rack);
        for (auto& u : console.outboard) f (*u.rack);
        for (auto& u : console.lunchbox) f (*u.rack);
        f (*console.masterRack);
    }
    template <class F> void forEachVst3 (F&& f)
    {
        forEachRack ([&] (InsertRack& r) { for (auto& u : r.units()) if (auto* v = dynamic_cast<Vst3Unit*> (u.get())) f (*v); });
    }

    void checkPlugins()
    {
        std::vector<std::shared_ptr<InsertUnit>> units;
        forEachRack ([&] (InsertRack& r) { for (auto& u : r.units()) if (dynamic_cast<Vst3Unit*> (u.get()) != nullptr) units.push_back (u); });
        if (units.empty()) { info ("Plugin latency", "There are no VST3 plugins in the inserts, the rack or the master to check."); return; }
        flash ("Checking " + juce::String ((int) units.size()) + " plugins...");
        const double sr = std::max (8000.0, console.deck.transport.sampleRate.load());
        juce::StringArray lines;
        std::vector<std::pair<std::shared_ptr<InsertUnit>, int>> fixes;
        for (auto& u : units)
        {
            auto& v = static_cast<Vst3Unit&> (*u);
            const auto c = latency::measure (inserts, v, sr, 512);
            if (c.note.isNotEmpty()) { lines.add (c.name + ": " + c.note); continue; }
            if (c.ok) lines.add (c.name + ": reports " + juce::String (c.reported) + " samples, measured " + juce::String (c.measured) + ": correct");
            else
            {
                lines.add (c.name + ": reports " + juce::String (c.reported) + " samples but its sound comes out " + juce::String (c.measured) + " samples late");
                fixes.push_back ({ u, c.measured });
            }
        }
        if (fixes.empty()) { info ("Plugin latency", lines.joinIntoString ("\n")); return; }
        auto* w = new juce::AlertWindow ("Plugin latency", lines.joinIntoString ("\n") + "\n\nUse the measured figures for "
                                         + juce::String ((int) fixes.size()) + (fixes.size() == 1 ? " plugin" : " plugins") + "? The console then keeps the other tracks in time with them.",
                                         juce::MessageBoxIconType::QuestionIcon);
        w->addButton ("Correct", 1, juce::KeyPress (juce::KeyPress::returnKey));
        w->addButton ("Leave as they are", 0, juce::KeyPress (juce::KeyPress::escapeKey));
        w->enterModalState (true, juce::ModalCallbackFunction::create ([this, fixes] (int result)
        {
            if (result != 1) return;
            for (auto& [u, lag] : fixes) static_cast<Vst3Unit&> (*u).latencyFix = lag;
            structureChanged();
            flash ("Plugin latency corrected: the console now compensates " + ms (console.engine.latency()));
        }), true);
    }

    // the reel's selected takes, lined up with the top one by their waveforms
    // ---- tempo and time signature from a recording, and audio quantize (Groove.h) ----
    void detectTempo (TapeTrack* tr, Take* t)
    {
        if (tr == nullptr || t == nullptr) return;
        const double sr = std::max (8000.0, console.deck.transport.sampleRate.load());
        juce::MouseCursor::showWaitCursor();
        const auto found = groove::detectTempo (groove::takeAudio (*t, sr, 120.0), sr);
        juce::MouseCursor::hideWaitCursor();
        const auto name = t->file.getFileNameWithoutExtension();
        if (found.bpm <= 0)
        {
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Detect tempo",
                name + " is too short or has no clear beat to go by (it needs at least four seconds with hits in it).");
            return;
        }
        const double bpm = groove::tidyBpm (found.bpm);
        const int beats = found.beatsPerBar;
        const auto bpmText = juce::String (bpm, bpm == std::round (bpm) ? 0 : 1);
        const auto sig = juce::String (beats) + "/4";
        juce::String msg;
        msg << name << " sounds like " << bpmText << " BPM in " << sig << " (" << juce::roundToInt (found.confidence * 100) << "% sure).\n\n"
            << "If it feels twice as fast or half as fast, type " << juce::String (groove::tidyBpm (found.alt), 1)
            << " into the tempo box instead. Lining up moves the take so its first downbeat sits on a bar line, "
            << "so the grid, the click and quantize all agree with it.";
        juce::AlertWindow::showAsync (juce::MessageBoxOptions().withIconType (juce::MessageBoxIconType::QuestionIcon)
                                          .withTitle ("Detect tempo").withMessage (msg)
                                          .withButton ("Use " + bpmText + " BPM, " + sig).withButton ("Use it and line the take up")
                                          .withButton ("Cancel").withAssociatedComponent (this),
            [this, tr, t, bpm, beats, downbeat = found.downbeat, sr] (int r)
            {
                if (r != 1 && r != 2) return;
                auto& ph = HostPlayHead::get();
                ph.bpm = bpm; ph.numerator = beats; ph.denominator = 4;
                showTempo();
                juce::String note = "Tempo set to " + juce::String (bpm, bpm == std::round (bpm) ? 0 : 1) + " BPM in " + juce::String (beats) + "/4";
                if (r == 2 && downbeat >= 0 && TapeDeck::indexOf (*tr, t) >= 0)
                {
                    const double bar = sr * 60.0 / bpm * beats;
                    const int64_t at = t->start + downbeat;
                    int64_t target = (int64_t) std::llround (std::round ((double) at / bar) * bar);
                    if (target - downbeat < 0) target += (int64_t) std::llround (bar);
                    if (target != at)
                    {
                        console.deck.remember();
                        console.deck.move (*tr, t, target - downbeat, *tr);
                        note << ", and the take moved " << ms ((int) std::abs (target - at)) << (target > at ? " later" : " earlier") << " onto bar "
                             << juce::String ((int) std::llround ((double) target / bar) + 1);
                    }
                }
                flash (note + ". Ctrl Z puts it back.");
                if (reelView != nullptr) reelView->repaint();
            });
    }

    void quantizeTake (TapeTrack* tr, Take* t, double division, double strength)
    {
        if (tr == nullptr || t == nullptr) return;
        if (console.deck.isRecording()) return;
        const double sr = std::max (8000.0, console.deck.transport.sampleRate.load());
        const double bpm = std::clamp (HostPlayHead::get().bpm.load(), 20.0, 400.0);
        juce::MouseCursor::showWaitCursor();
        const int moved = groove::quantize (console.deck, *tr, t, sr, bpm, division, strength);
        juce::MouseCursor::hideWaitCursor();
        if (reelView != nullptr) reelView->reel().clearSelection();
        flash (moved == 0 ? juce::String ("Quantize: every hit was already on the grid (or no clear hits were found)")
                          : "Quantized " + juce::String (moved) + " hits at " + juce::String (bpm, 1) + " BPM" + (strength < 1.0 ? " (gently)" : "")
                                + ". Ctrl Z puts it back.");
        if (reelView != nullptr) reelView->repaint();
    }

    // a drum kit on several mics: one set of cuts and moves for all of them (Groove.h)
    void quantizeTogether (std::vector<std::pair<TapeTrack*, Take*>> group, double division, double strength)
    {
        if (group.size() < 2 || console.deck.isRecording()) return;
        const double sr = std::max (8000.0, console.deck.transport.sampleRate.load());
        const double bpm = std::clamp (HostPlayHead::get().bpm.load(), 20.0, 400.0);
        std::vector<std::pair<TapeTrack*, const Take*>> g;
        for (auto& [tr, t] : group) g.push_back ({ tr, t });
        juce::MouseCursor::showWaitCursor();
        const int moved = groove::quantizeTogether (console.deck, g, sr, bpm, division, strength);
        juce::MouseCursor::hideWaitCursor();
        if (reelView != nullptr) { reelView->reel().clearSelection(); reelView->reel().deselectAll(); }
        flash (moved == 0 ? juce::String ("Quantize together: every hit was already on the grid (or no clear hits were found)")
                          : "Quantized " + juce::String ((int) group.size()) + " takes together, " + juce::String (moved) + " hits at " + juce::String (bpm, 1)
                                + " BPM. The mics stay in step. Ctrl Z puts it back.");
        if (reelView != nullptr) reelView->repaint();
    }

    void alignTakes (std::vector<std::pair<TapeTrack*, Take*>> group)
    {
        if (group.size() < 2) return;
        auto& tracks = console.deck.trackList();
        auto laneOf = [&] (TapeTrack* tr) { for (size_t i = 0; i < tracks.size(); ++i) if (tracks[i].track == tr) return (int) i; return 1 << 20; };
        std::stable_sort (group.begin(), group.end(), [&] (auto& a, auto& b) { return laneOf (a.first) != laneOf (b.first) ? laneOf (a.first) < laneOf (b.first) : a.second->start < b.second->start; });
        const auto ref = group.front();
        const double sr = std::max (8000.0, console.deck.transport.sampleRate.load());
        juce::StringArray lines;
        std::vector<int> flips;
        // keep copies: moving a take replaces it in its list
        std::vector<std::tuple<TapeTrack*, std::shared_ptr<Take>, latency::Match>> moves;
        for (size_t i = 1; i < group.size(); ++i)
        {
            auto [tr, t] = group[i];
            const auto name = t->file.getFileNameWithoutExtension();
            const auto m = latency::alignment (*ref.second, *t, sr);
            if (! m.found()) { lines.add (name + ": no clear match with " + ref.second->file.getFileNameWithoutExtension() + ", left where it is"); continue; }
            for (auto& tk : tr->takes->takes) if (tk.get() == t) moves.push_back ({ tr, tk, m });
        }
        for (auto& [tr, t, m] : moves)
        {
            const auto name = t->file.getFileNameWithoutExtension();
            juce::String line = name + ": ";
            if (m.lag == 0) line << "already lined up";
            else
            {
                console.deck.move (*tr, t.get(), t->start - m.lag, *tr);
                line << "moved " << (m.lag > 0 ? "earlier" : "later") << " by " << ms (std::abs (m.lag));
            }
            line << ", match " << juce::roundToInt (m.score * 100) << "%";
            if (m.inverted)
            {
                const int lane = laneOf (tr);
                if (tr != ref.first && lane < (int) tracks.size())
                {
                    if (auto* ch = console.channelAt (lane)) { ch->strip->phase = ! ch->strip->phase.load(); line << ", and its track's phase flipped (it matched upside down)"; }
                }
                else line << " (it matches best upside down, but it shares a track with the reference: flip it by hand if it sounds thin)";
            }
            lines.add (line);
        }
        frame->rebuild();
        if (reelView != nullptr) { reelView->reel().deselectAll(); reelView->repaint(); }
        info ("Line up takes", "Lined up with " + ref.second->file.getFileNameWithoutExtension() + ":\n" + lines.joinIntoString ("\n") + "\n\nCtrl Z puts them back.");
    }

    // Takes folder: opens one of the session's folders in Explorer (or Finder), made first if it is not there yet
    void folderMenu()
    {
        auto& deck = console.deck;
        deck.ensureFolder();
        auto open = [] (juce::File f) { f.createDirectory(); f.startAsProcess(); };
        juce::PopupMenu m;
        m.addItem ("Open the takes folder (" + deck.reelFolder().getFileName() + ")", [this, open] { open (console.deck.reelFolder()); });
        m.addItem ("Open the mixes folder (bounces)", [this, open] { open (bounceFolder()); });
        m.addItem ("Open the session folder", [this, open] { open (console.deck.reelFolder().getParentDirectory()); });
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (folderB));
    }

    juce::File bounceFolder()
    {
        console.deck.ensureFolder();
        return console.deck.reelFolder().getParentDirectory().getChildFile ("Bounces");
    }

    // asks where and under what name first: a Save dialog that opens where the last bounce went (the session's Bounces
    // folder the first time), with the next free "<session> mix n" filled in. A name already there gets a number added
    // unless you agree to replace it in the dialog.
    std::unique_ptr<juce::FileChooser> bounceChooser;
    static juce::File lastBounceDirFile() { return stateFile().getSiblingFile ("bounce-folder.txt"); }
    void bounce (bool area)
    {
        if (render != nullptr || bounceChooser != nullptr) return;
        if (console.deck.isRolling()) { juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Bounce", "Stop the tape first."); return; }
        const auto folder = bounceFolder();
        folder.createDirectory();
        const juce::File remembered (lastBounceDirFile().loadFileAsString().trim());
        const auto dir = remembered.isDirectory() ? remembered : folder;
        const auto ext = juce::String (BounceFormat::extension (bounceFormat.kind));   // for left and right files: "name L", "name R"
        const auto base = juce::File::createLegalFileName (folder.getParentDirectory().getFileName()) + (area ? " area " : " mix ");
        juce::String suggested;
        for (int k = 1;; ++k) { suggested = base + juce::String (k); if (! dir.getChildFile (suggested + ext).exists()) break; }
        bounceChooser = std::make_unique<juce::FileChooser> ("Bounce: name it and choose where it goes (" + bounceFormat.describe (console.deck.transport.sampleRate.load()) + ")",
                                                             dir.getChildFile (suggested + ext), "*" + ext);
        bounceChooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles | juce::FileBrowserComponent::warnAboutOverwriting,
            [this, area, ext] (const juce::FileChooser& fc)
            {
                auto f = fc.getResult();
                juce::MessageManager::callAsync ([this] { bounceChooser.reset(); });
                if (f == juce::File()) return;
                if (! f.hasFileExtension (ext)) f = f.withFileExtension (ext);
                lastBounceDirFile().getParentDirectory().createDirectory();
                lastBounceDirFile().replaceWithText (f.getParentDirectory().getFullPathName());
                bounceTo (area, f);
            });
    }

    // ---- stems: every track that plays, bounced on its own (soloed, through the whole chain, as the bounce settings
    // say), one file each in a folder of their own; the solos and mutes are as they were afterwards ----
    struct StemJob
    {
        struct Track { mdaw::PlainChannel* dsp; juce::String name; };
        std::vector<Track> tracks;
        std::vector<std::pair<mdaw::PlainChannel*, bool>> solos;   // every strip's solo before
        juce::File dir;
        bool area = false;
        size_t next = 0;
        int written = 0;
        juce::StringArray silent, failed;
    };
    std::unique_ptr<StemJob> stems;

    void bounceStems (bool area)
    {
        if (render != nullptr || bounceChooser != nullptr || stems != nullptr) return;
        if (console.deck.isRolling()) { info ("Bounce stems", "Stop the tape first."); return; }
        auto job = std::make_unique<StemJob>();
        job->area = area;
        int n = 0;
        for (auto& sec : console.sections)
            for (auto& ch : sec.channels)
            {
                ++n;
                job->solos.push_back ({ ch.dsp.get(), ch.dsp->solo.load() });
                if (ch.tape->takes->takes.empty() || ch.dsp->mute.load()) continue;
                job->tracks.push_back ({ ch.dsp.get(), ch.label.empty() ? juce::String (sec.name) + " " + juce::String ((int) (&ch - sec.channels.data()) + 1) : juce::String (ch.label) });
            }
        for (auto& t : console.instruments)
        {
            job->solos.push_back ({ t.dsp.get(), t.dsp->solo.load() });
            if (! t.dsp->mute.load() && t.src->unit() != nullptr) job->tracks.push_back ({ t.dsp.get(), juce::String (t.src->unit()->name()) });
        }
        if (job->tracks.empty()) { info ("Bounce stems", "No track has anything to bounce (muted tracks are left out)."); return; }
        const auto folder = bounceFolder();
        folder.createDirectory();
        const auto song = juce::File::createLegalFileName (folder.getParentDirectory().getFileName());
        juce::File suggested;
        for (int k = 1;; ++k) { suggested = folder.getChildFile (song + " stems " + juce::String (k)); if (! suggested.exists()) break; }
        stems = std::move (job);
        bounceChooser = std::make_unique<juce::FileChooser> ("Bounce stems: name the folder they go in (" + juce::String ((int) stems->tracks.size()) + " tracks, "
                                                             + bounceFormat.describe (console.deck.transport.sampleRate.load()) + ")", suggested);
        bounceChooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles,
            [this] (const juce::FileChooser& fc)
            {
                auto f = fc.getResult();
                juce::MessageManager::callAsync ([this] { bounceChooser.reset(); });
                if (f == juce::File() || stems == nullptr) { stems.reset(); return; }
                if (f.existsAsFile()) f = f.getSiblingFile (f.getFileNameWithoutExtension());
                if (! f.createDirectory()) { info ("Bounce stems", "Could not make the folder " + f.getFullPathName()); stems.reset(); return; }
                stems->dir = f;
                juce::MessageManager::callAsync ([this] { nextStem(); });
            });
    }

    void nextStem()
    {
        if (stems == nullptr) return;
        auto& job = *stems;
        if (job.next >= job.tracks.size())
        {
            for (auto& [dsp, was] : job.solos) dsp->solo = was;
            console.recountSolos();
            juce::String msg = "Bounced " + juce::String (job.written) + " stems to " + job.dir.getFileName();
            if (! job.silent.isEmpty()) msg << "  (silent, so left out: " << job.silent.joinIntoString (", ") << ")";
            if (! job.failed.isEmpty()) msg << "  (could not bounce: " << job.failed.joinIntoString (", ") << ")";
            flash (msg);
            job.dir.revealToUser();
            stems.reset();
            return;
        }
        const auto& t = job.tracks[job.next];
        for (auto& [dsp, was] : job.solos) dsp->solo = dsp == t.dsp;
        console.recountSolos();
        const auto f = job.dir.getChildFile (juce::String (job.next + 1).paddedLeft ('0', 2) + " " + juce::File::createLegalFileName (t.name)
                                             + BounceFormat::extension (bounceFormat.kind));
        bounceTo (job.area, f, [this, name = t.name, files = bounceFormat.filesFor (f)] (bool ok, float peak)
        {
            if (stems == nullptr) return;
            if (! ok) stems->failed.add (name);
            else if (peak <= 0.0f) { stems->silent.add (name); for (auto& x : files) x.deleteFile(); }
            else ++stems->written;
            ++stems->next;
            juce::MessageManager::callAsync ([this] { nextStem(); });
        });
        if (render == nullptr && stems != nullptr && stems->next < stems->tracks.size() && &stems->tracks[stems->next] == &t)
        {   // it could not start: stop here, with the solos put back
            stems->failed.add (t.name);
            stems->next = stems->tracks.size();
            juce::MessageManager::callAsync ([this] { nextStem(); });
        }
    }

    void bounceTo (bool area, const juce::File& f, std::function<void (bool ok, float peak)> after = {})
    {
        if (render != nullptr) return;
        auto& t = console.deck.transport;
        if (console.deck.isRolling()) return;
        const int64_t from = area ? t.loopStart.load() : 0, to = area ? t.loopEnd.load() : console.deck.lastSample();
        f.getParentDirectory().createDirectory();
        deviceManager.removeAudioCallback (this);
        auto pass = std::make_unique<MixBounce> (console, from, to, bounceTail ? 3.0 : 0.0, f, bounceFormat);
        auto* mb = pass.get();
        juce::String err;
        if (! mb->start (err))
        {
            deviceManager.addAudioCallback (this);
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Bounce", err);
            return;
        }
        render = std::move (pass);
        renderWindow = std::make_unique<RenderWindow> (after ? "Bouncing the stems..." : "Bouncing the mix...", *render, [this, mb, from, after]
        {
            juce::String e;
            const bool ok = mb->finish (e);
            deviceManager.addAudioCallback (this);
            const auto file = mb->output();
            const auto files = mb->outputs();
            const float peak = mb->peakLevel();
            juce::MessageManager::callAsync ([this, ok, e, file, files, peak, from, after]
            {
                renderWindow.reset(); render.reset();
                if (after) { after (ok, peak); return; }
                if (! ok) { if (e.isNotEmpty()) juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Bounce", e); return; }
                if (peak <= 0.0f)
                {   // never a silent file without saying so
                    auto why = bounceCheck (lastBounceArea);
                    juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "The bounce is silent",
                        file.getFileName() + " was written, but it is completely silent.\n\n"
                        + (why.isEmpty() ? juce::String ("Check that the tracks are not muted, that the master fader is up, and that the area covers the takes.")
                                         : why.joinIntoString ("\n")));
                    file.revealToUser();
                    return;
                }
                flash ("Bounced to " + file.getFileName() + (files.size() > 1 ? " and " + files.back().getFileName() : juce::String())
                       + (peak > 1.0f ? "  (it clipped: peak " + juce::String (juce::Decibels::gainToDecibels (peak), 1) + " dB)" : ""));
                if (files.size() > 1) { file.revealToUser(); return; }
                offerImport (file, from);
            });
        });
        renderWindow->launchThread();
    }

    void structureChanged()
    {
        bookendsB.setToggleState (console.bookends.load(), juce::dontSendNotification);   // a session opened with them on, or a new one
        showPush(); showBookendsTip(); showOutputStage();
        console.ensureWorkshops();   // The Workshop waits in every empty slot one
        rackB.setVisible (! console.outboard.empty() || rackModule.shown);   // the retired rack, for sessions that use it
        console.applyKeys();   // keys (sidechains) a paste or a new bus brought in
        console.commit();
        frame->rebuild();
        refreshRack();
        sizeFrame();
        layoutBay();
        patchbay->repaint();
        if (reelView != nullptr) reelView->refreshMachine();
        updateStatus();
    }

    // the strips fill the height, and scroll up and down on screens too short for them
    void sizeFrame()
    {
        const int h = frameViewport.getHeight() - frameViewport.getScrollBarThickness();
        frame->setSize (frame->getWidth(), std::max (h, StripView::kMinHeight + 40));   // scrolls up and down below this
    }

    void askNewSection()
    {
        if (console.deck.isRolling())
        {
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Sections", "Stop the tape before adding a section.");
            return;
        }
        if (console.room() < 1)
        {
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Sections", "The console is full (" + juce::String (Console::kMaxChannels) + " channels).");
            return;
        }
        auto* w = new juce::AlertWindow ("New section", "Name the section and choose how many channels it needs (1 to "
                                                        + juce::String (console.room()) + ").", juce::MessageBoxIconType::NoIcon);
        w->addTextEditor ("name", "Section " + juce::String ((int) console.sections.size() + 1), "Name");
        w->addTextEditor ("count", "8", "Channels");
        w->addButton ("Add", 1, juce::KeyPress (juce::KeyPress::returnKey));
        w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
        w->enterModalState (true, juce::ModalCallbackFunction::create ([this, w] (int result)
        {
            if (result == 1)
            {
                const int count = juce::jlimit (1, std::max (1, console.room()), w->getTextEditorContents ("count").getIntValue());
                if (console.addSection (w->getTextEditorContents ("name").trim().toStdString(), count)) structureChanged();
            }
        }), true);
        if (auto* ed = w->getTextEditor ("name")) { ed->grabKeyboardFocus(); ed->selectAll(); }
    }

    // audio thread
    void audioDeviceIOCallbackWithContext (const float* const* in, int numIn, float* const* out, int numOut, int n,
                                           const juce::AudioIODeviceCallbackContext&) override
    {
        // a block that crosses the loop end runs in two parts, so the jump back is on the exact sample
        if (probe.active()) { probe.process (in, numIn, out, numOut, n); return; }   // loopback calibration has the interface
        if (umbrellaIo.process (in, numIn, out, numOut, n))   // TheUmbrella is capturing or playing
        {
            callbacks.fetch_add (1);   // the interface is alive, whatever the console is doing (deviceWatch, linked desks)
            if (auto* sh = linkShared.load()) sh->hostBeat.fetch_add (1);
            return;
        }
        // the performance report: the whole block, and this desk's own share after the other desks rendered
        struct BlockTimed
        {
            bool on; double sr; int n; juce::int64 t0 = juce::Time::getHighResolutionTicks(), own = 0;
            ~BlockTimed()
            {
                if (! on) return;
                const auto t1 = juce::Time::getHighResolutionTicks();
                const double budget = 800.0 * n / std::max (1.0, sr);
                perf::monitor().block.add (juce::Time::highResolutionTicksToSeconds (t1 - t0) * 1000.0, budget);
                perf::monitor().desk (0).audio.add (juce::Time::highResolutionTicksToSeconds (t1 - own) * 1000.0, budget);
            }
        } blockTimed { ! deskMode(), console.deck.transport.sampleRate.load(), n };
        if (! deskMode()) runDesks (in, numIn, n);   // linked desks first, into their returns on this mix
        blockTimed.own = juce::Time::getHighResolutionTicks();
        auto& t = console.deck.transport;
        std::array<const float*, 64> ins {};
        std::array<float*, 64> outs {};
        numIn = std::min (numIn, 64); numOut = std::min (numOut, 64);
        for (int done = 0; done < n;)
        {
            const int part = t.untilLoopEnd (n - done);
            for (int c = 0; c < numIn; ++c) ins[(size_t) c] = in[c] != nullptr ? in[c] + done : nullptr;
            for (int c = 0; c < numOut; ++c) outs[(size_t) c] = out[c] != nullptr ? out[c] + done : nullptr;
            auto& click = console.click;
            auto& ph = HostPlayHead::get();
            const double bpm = ph.bpm.load(); const int num = ph.numerator.load(), den = ph.denominator.load();
            if (click.counting())   // the count-in before a take: the tape waits, and starts recording on the exact sample
            {
                const int c = (int) std::min<int64_t> (n - done, click.countRemaining());
                for (int k = 0; k < numIn; ++k) ins[(size_t) k] = in[k] != nullptr ? in[k] + done : nullptr;
                for (int k = 0; k < numOut; ++k) outs[(size_t) k] = out[k] != nullptr ? out[k] + done : nullptr;
                console.engine.process (ins.data(), numIn, outs.data(), numOut, c);
                console.directMonitor (ins.data(), numIn, outs.data(), numOut, c, t.sampleRate.load());
                if (click.countIn (outs.data(), numOut, c, bpm, num, den)) t.state = Transport::recording;
                t.advance (c);
                done += c;
                continue;
            }
            const int64_t at = t.position.load();
            console.engine.process (ins.data(), numIn, outs.data(), numOut, part);
            console.directMonitor (ins.data(), numIn, outs.data(), numOut, part, t.sampleRate.load());
            if (! deskMode()) click.process (outs.data(), numOut, part, at, t.state.load(), bpm, num, den);   // the host's click is the one heard
            t.advance (part);
            t.wrapLoop (at);
            done += part;
        }
        monoCheck (out, numOut, n);
    }

    // ---- the mono check (Main Output): what you hear summed to mono, (L + R) / 2, and how well L and R agree.
    // Listening only: a bounce renders straight from the engine and never comes through here.
    std::atomic<bool> monoOn { false };
    std::atomic<float> correlation { 1.0f };
    double corrLR = 0, corrLL = 0, corrRR = 0;   // audio thread: smoothed sums
    void monoCheck (float* const* out, int numOut, int n)
    {
        if (numOut < 2 || out[0] == nullptr || out[1] == nullptr) return;
        double lr = 0, ll = 0, rr = 0;
        for (int i = 0; i < n; ++i) { const double l = out[0][i], r = out[1][i]; lr += l * r; ll += l * l; rr += r * r; }
        const double k = 0.85;   // about a third of a second at 1024 samples
        corrLR = corrLR * k + lr; corrLL = corrLL * k + ll; corrRR = corrRR * k + rr;
        const double d = std::sqrt (corrLL * corrRR);
        correlation.store (d > 1.0e-9 ? (float) (corrLR / d) : 1.0f);
        if (monoOn.load())
            for (int i = 0; i < n; ++i) { const float m = 0.5f * (out[0][i] + out[1][i]); out[0][i] = m; out[1][i] = m; }
    }

    struct CorrelationMeter final : juce::Component, juce::SettableTooltipClient
    {
        float value = 1.0f;
        void paint (juce::Graphics& g) override
        {
            auto r = getLocalBounds().toFloat().reduced (1.0f);
            g.setColour (juce::Colour (0xff0d0f11)); g.fillRoundedRectangle (r, 3.0f);
            const float mid = r.getCentreX(), x = mid + std::clamp (value, -1.0f, 1.0f) * (r.getWidth() * 0.5f - 3.0f);
            g.setColour (juce::Colour (0xff3a3f45)); g.drawVerticalLine ((int) mid, r.getY() + 2, r.getBottom() - 2);
            g.setColour (value < 0.0f ? juce::Colour (0xffe0503c) : value < 0.3f ? juce::Colour (0xfff2cf4a) : juce::Colour (0xff6fd08a));
            g.fillRoundedRectangle (juce::Rectangle<float> (std::min (mid, x), r.getY() + 3, std::abs (x - mid) + 2.0f, r.getHeight() - 6), 2.0f);
            g.setColour (juce::Colour (0xff9aa1a8)); g.setFont (juce::FontOptions (9.0f, juce::Font::bold));
            g.drawText ("-1", r.reduced (3, 0), juce::Justification::centredLeft); g.drawText ("+1", r.reduced (3, 0), juce::Justification::centredRight);
        }
    };
    juce::TextButton monoB { "MONO" };
    CorrelationMeter corrMeter;

    void audioDeviceAboutToStart (juce::AudioIODevice* d) override
    {
        console.deck.transport.sampleRate = d->getCurrentSampleRate();
        console.click.prepare (d->getCurrentSampleRate());
        console.engine.prepare (d->getCurrentSampleRate(), d->getCurrentBufferSizeSamples());
        console.commit();
        for (auto& dp : deskList) if (dp != nullptr && dp->main != nullptr) dp->main->linkPrepare (d->getCurrentSampleRate(), d->getCurrentBufferSizeSamples());
    }

    void audioDeviceStopped() override {}
    void audioDeviceError (const juce::String& message) override
    {
        const juce::SpinLock::ScopedLockType sl (deviceErrorLock);
        deviceError = message;
    }

    // ---- the interface going away (unplugged, powered off, its driver reset) ----
    // The timer watches that the interface keeps calling. When it stops, the tape stops where it was and the take so far
    // is kept, the screen says which interface was lost, and it offers to reconnect; it reconnects by itself once the
    // interface is back in the driver's list.
    juce::SpinLock deviceErrorLock;
    juce::String deviceError;
    juce::String goodName, goodType;
    juce::AudioDeviceManager::AudioDeviceSetup goodSetup;
    uint64_t lastCallbacks = 0;
    juce::uint32 callbacksAt = 0, lastRetry = 0;
    bool deviceLost = false;

    void deviceWatch()
    {
        const auto now = juce::Time::getMillisecondCounter();
        if (render != nullptr || probing || juce::ModalComponentManager::getInstance()->getNumModalComponents() > 0) { callbacksAt = now; return; }
        auto* dev = deviceManager.getCurrentAudioDevice();
        const auto cb = callbacks.load();
        if (cb != lastCallbacks)
        {
            lastCallbacks = cb; callbacksAt = now;
            if (dev != nullptr && (dev->getName() != goodName || midiScan % 60 == 0))
            {
                goodName = dev->getName(); goodType = dev->getTypeName(); goodSetup = deviceManager.getAudioDeviceSetup();
            }
            if (deviceLost)
            {
                deviceLost = false;
                perf::monitor().event (0, "interface back: " + goodName);
                flash ("The interface is back: " + goodName);
            }
            return;
        }
        if (deviceLost) { if (now - lastRetry > 3000) { lastRetry = now; reconnectDevice (false); } return; }
        if (goodName.isEmpty()) return;
        if (dev == nullptr || ! dev->isPlaying() || now - callbacksAt > 1500) deviceGone();
    }

    void deviceGone()
    {
        deviceLost = true;
        lastRetry = juce::Time::getMillisecondCounter();
        juce::String why;
        { const juce::SpinLock::ScopedLockType sl (deviceErrorLock); why = std::exchange (deviceError, {}); }
        const bool wasRecording = console.deck.isRecording();
        int armed = 0;
        for (auto& sec : console.sections) for (auto& ch : sec.channels) if (ch.tape->armed.load()) ++armed;
        console.click.cancelCountIn();
        if (console.deck.isRolling() || wasRecording) console.deck.stop();   // closes the take: what reached the disk stays
        for (auto& d : deskList)
            if (d != nullptr && d->main != nullptr) { d->main->hostState = Transport::stopped; d->main->hostCounting = false; }
        updateTransport();
        // the session is saved straight away, so the take is safe whatever the driver does next
        bool saved = false;
        if (wasRecording || sessionFile != juce::File() || console.deck.lastSample() > 0)
        {
            saveQuietly();
            saved = sessionFile.existsAsFile();
        }
        perf::monitor().event (0, "INTERFACE LOST: " + goodName + (why.isNotEmpty() ? " (" + why + ")" : juce::String()) + (wasRecording ? ", while recording" : ""));
        statusNote = "Interface lost: " + goodName + ". Reconnect it: it comes back by itself, or use Settings.";
        noteUntil = juce::Time::getMillisecondCounter() + 3600000u;
        juce::String msg;
        msg << "The audio interface \"" << goodName << "\" stopped answering. It was unplugged, lost power, or its driver reset"
            << (why.isNotEmpty() ? " (the driver said: " + why + ")" : juce::String()) << ".\n\n";
        if (wasRecording)
            msg << "Recording stopped there. The take up to that moment is kept on the reel" << (armed > 0 ? " (" + juce::String (armed) + (armed == 1 ? " track)" : " tracks)") : juce::String())
                << ".\n\n";
        if (saved) msg << "The session was saved: " << sessionFile.getFullPathName() << "\n\n";
        msg << "Plug it back in (a StudioLive may need to be switched off and on). It reconnects by itself as soon as the driver sees it again, or press Reconnect.";
        juce::AlertWindow::showYesNoCancelBox (juce::MessageBoxIconType::WarningIcon, "Audio interface disconnected: " + goodName, msg,
            "Save session", "Reconnect", "Later", nullptr,
            juce::ModalCallbackFunction::create ([safe = juce::Component::SafePointer<MainComponent> (this)] (int r)
            {
                if (safe == nullptr) return;
                if (r == 1) safe->saveSession();
                else if (r == 2) safe->reconnectDevice (true);
            }));
    }

    // opens the lost interface again with its last settings; loud: say so when it is not there yet
    void reconnectDevice (bool loud)
    {
        juce::AudioIODeviceType* type = nullptr;
        for (auto* t : deviceManager.getAvailableDeviceTypes()) if (t->getTypeName() == goodType) type = t;
        bool listed = false;
        if (type != nullptr)
        {
            type->scanForDevices();
            listed = type->getDeviceNames (false).contains (goodName) || type->getDeviceNames (true).contains (goodName);
        }
        juce::String err = "the driver does not list it yet";
        if (listed)
        {
            if (deviceManager.getCurrentAudioDeviceType() != goodType) deviceManager.setCurrentAudioDeviceType (goodType, false);
            err = deviceManager.setAudioDeviceSetup (goodSetup, true);
            perf::monitor().event (0, "reconnecting " + goodName + (err.isEmpty() ? ": opened" : ": " + err));
            if (err.isEmpty()) { callbacksAt = juce::Time::getMillisecondCounter(); return; }   // the watch says it is back once it calls
        }
        if (loud)
            info ("Interface lost", "Could not open \"" + goodName + "\" yet: " + err + ".\n\nCheck its cable and power, then press Reconnect again from "
                  "the message, or pick it in Settings. This keeps trying by itself every few seconds.");
    }

    // when the last tick ran, to see the gaps a busy message thread leaves
    double lastTickAt = 0;
    juce::uint32 lastFreezeReport = 0; uint64_t freezesSeen = 0;
    void timerCallback() override
    {
        auto& pd = perf::monitor().desk (perfSlot);
        const double now = juce::Time::getMillisecondCounterHiRes();
        if (lastTickAt > 0) pd.gap.add (now - lastTickAt, 100.0);
        lastTickAt = now;
        perf::Monitor::Timed timed (pd.timer, 10.0);
        if (++midiScan % 60 == 0)
        {
            if (! deskMode())
            {
                const double t0 = juce::Time::getMillisecondCounterHiRes();
                enableMidiInputs();
                if (const double ms = juce::Time::getMillisecondCounterHiRes() - t0; ms > 5.0) perf::monitor().event (perfSlot, "looking for MIDI devices took " + juce::String (ms, 1) + " ms");
                autoPerfReport();
            }
            const double t0 = juce::Time::getMillisecondCounterHiRes();
            const auto savedBefore = lastSave;
            autoSaveTick();
            if (lastSave != savedBefore) perf::monitor().event (perfSlot, "auto save took " + juce::String (juce::Time::getMillisecondCounterHiRes() - t0, 1) + " ms");
        }
        floatWindows();
        console.engine.collectGarbage();
        console.deck.collect();
        console.collect();
        updateTransport();
        frame->tick();
        // moved plugins found again in the background: first after two minutes, then every ten, only while all is quiet
        if (midiScan % (30 * 600) == 30 * 120 && ! deskMode())
        {
            inserts.isQuiet = [this] { return ! console.deck.isRolling() && ! console.deck.isRecording() && render == nullptr; };
            if (inserts.isQuiet()) inserts.checkKnownSoon();
        }
        if (std::abs (corrMeter.value - correlation.load()) > 0.01f) { corrMeter.value = correlation.load(); corrMeter.repaint(); }
        automator.tick();
        if (automator.busy() && ! masterFader.isMouseButtonDown() && std::abs (masterFader.getValue() - console.master->faderDb.load()) > 1.0e-4)
            masterFader.setValue (console.master->faderDb.load(), juce::dontSendNotification);
        if (midiScan % 3 == 0) { if (! automator.busy()) history.tick(); console.recountSolos(); console.updateMonitoring(); }   // sends and cords decide which buses a solo keeps
        if (midiScan % 3 == 0) safetyWarning();
        if (deskMode()) linkDeskTick();
        else
        {
            deviceWatch();
            if (midiScan % 15 == 0) console.deck.recordLatency = roundTrip() + console.engine.latency();
            if (desksOn.load()) linkHostTick();
        }
        if (probing && probe.finished()) loopbackDone();
        updateStatus();
    }

    void updateStatus()
    {
        juce::String s;
        if (linkHost != nullptr) s << "Desk in this app: plays through the host desk's interface   ";
        else if (linkSlot >= 0) s << (hostGone ? "Linked desk: the host stopped answering   " : "Linked desk " + juce::String (linkSlot + 1) + ": plays through the host desk's interface   ");
        else if (auto* d = deviceManager.getCurrentAudioDevice())
            s << d->getTypeName() << ": " << d->getName() << "   " << juce::String (d->getCurrentSampleRate() / 1000.0, 1) << " kHz, "
              << d->getCurrentBufferSizeSamples() << " samples   ";
        else
            s << "No audio device   ";
        s << console.totalChannels() << " channels in " << (int) console.sections.size() << ((int) console.sections.size() == 1 ? " section" : " sections") << "   latency "
          << console.engine.latency() << " samples   CPU " << juce::String (100.0 * interfaceCpu(), 1) << "%" << (deskMode() ? " (the shared interface)" : "");
        if (const double c = interfaceCpu(); c > 0.8) s << "  - near the limit";
        if (statusNote.isNotEmpty() && juce::Time::getMillisecondCounter() < noteUntil) s << "      " << statusNote;
        status.setText (s, juce::dontSendNotification);
    }

    // a short message after the status line, for a few seconds
    juce::String statusNote;
    juce::uint32 noteUntil = 0;
    // the safety limiter working hard for more than a second: say how much to come down, and where (Umberto,
    // December 23: warn before it works so hard that everything goes flat). At most every 15 seconds.
    juce::uint32 safetyWarnedAt = 0;
    void safetyWarning()
    {
        auto& lim = *console.safety;
        if (! lim.on.load() || lim.hotMs.load() < 1000.0f) return;
        const auto now = juce::Time::getMillisecondCounter();
        if (safetyWarnedAt != 0 && now - safetyWarnedAt < 15000) return;
        safetyWarnedAt = now;
        const int db = std::max (1, (int) std::ceil (lim.grDb.load()));
        juce::String loudest;
        float top = 0.0f; int n = 0;
        for (auto& sec : console.sections)
            for (auto& ch : sec.channels)
            {
                ++n;
                const float m = ch.dsp->meter.load();
                if (m > top) { top = m; loudest = ch.label.empty() ? "track " + juce::String (n) : juce::String (ch.label); }
            }
        flash ("The safety limiter is taking about " + juce::String (db) + " dB off the mix. Bring the master down about "
               + juce::String (db) + " dB" + (loudest.isNotEmpty() ? ", or start with the loudest, " + loudest : juce::String()) + ".");
    }

    void flash (const juce::String& text) { statusNote = text; noteUntil = juce::Time::getMillisecondCounter() + 6000; updateStatus(); }

    void showAudioSettings()
    {
        auto* sel = new juce::AudioDeviceSelectorComponent (deviceManager, 0, Console::kDeviceInputs, 2, 2, false, false, false, false);
        sel->setSize (520, 440);
        juce::DialogWindow::LaunchOptions o;
        o.content.setOwned (sel);
        o.dialogTitle = "Audio settings";
        o.dialogBackgroundColour = juce::Colour (0xff24272b);
        o.useNativeTitleBar = true;
        o.resizable = false;
        o.launchAsync();
    }

    // whole-window zoom, 70% to 200%, remembered between runs
    float zoom = 1.0f;
    juce::TextButton zoomOut { "A-" }, zoomIn { "A+" }, loupeB { "Loupe" }, layoutB { "Layout" };
    juce::TextButton notesB { "Notes" }, menuB { "Menu" }, bookendsB { "BOOKENDS" }, pushB { "PUSH" }, u47B { "U47" }, radioB { "RADIO" };
    juce::Slider u47K, radioK, radioAmtK;

    // Bookends Push: the next step of how much harder both stages are driven
    void stepPush (int dir)
    {
        if (MDAW_EDITION != 1) return;
        const auto& st = mdaw::bookends::kPushSteps;
        const int count = (int) std::size (st);
        int at = 0;
        for (int i = 0; i < count; ++i) if (std::abs (st[i] - console.bookendsPush.load()) < 0.5f) at = i;
        at = (at + dir + count) % count;
        console.bookendsPush = st[at];
        if (at > 0 && ! console.bookends.load()) setBookends (true);   // pushing them means hearing them
        showPush();
        flash (at == 0 ? juce::String ("Push 0: Bookends as they were")
                       : "Push +" + juce::String ((int) st[at]) + " dB: Bookends driven harder on every track and after the master fader, the loudness held even");
    }
    void setBookendsTogether (bool together)
    {
        if (MDAW_EDITION != 1) return;
        console.bookendsWhere = together ? 1 : 0;
        if (together && ! console.bookends.load()) setBookends (true);
        showBookendsTip();
        flash (together ? juce::String ("Bookends together: the booster and the Fetzer both after the master fader, none on the tracks")
                        : juce::String ("Bookends split: the booster at every track's input, the Fetzer after the master fader"));
    }
    void showBookendsTip()
    {
        bookendsB.setButtonText (console.bookendsWhere.load() == 1 ? "BOOKENDS (OUT)" : "BOOKENDS");
    }
    void setOutputStage (bool radio, bool on)
    {
        if (MDAW_EDITION != 1) return;
        (radio ? console.radioOn : console.u47On) = on;
        showOutputStage();
        flash (radio ? (on ? juce::String ("Radio on: the mix through a Telefunken radio's amplifier, after the U47 stage, as loud out as in")
                           : juce::String ("Radio off"))
                     : (on ? juce::String ("U47 on: the mix through a U47's tube and transformer, after the Fetzer, as loud out as in")
                           : juce::String ("U47 off")));
    }
    void showOutputStage()
    {
        u47B.setToggleState (console.u47On.load(), juce::dontSendNotification);
        radioB.setToggleState (console.radioOn.load(), juce::dontSendNotification);
        u47K.setValue (console.outputDrive.load(), juce::dontSendNotification);
        radioK.setValue (console.radioDrive.load(), juce::dontSendNotification);
        radioAmtK.setValue (100.0 * console.radioAmount.load(), juce::dontSendNotification);
    }
    void showPush()
    {
        const float p = console.bookendsPush.load();
        pushB.setButtonText (p > 0.0f ? "+" + juce::String ((int) p) : juce::String ("PUSH"));
        pushB.setToggleState (p > 0.0f, juce::dontSendNotification);
    }

    // Bookends on or off (Bookends.h): the booster at every track's input and the Fetzer after the master fader
    void setBookends (bool on)
    {
        console.bookends = MDAW_EDITION == 1 && on;
        bookendsB.setToggleState (console.bookends.load(), juce::dontSendNotification);
        flash (console.bookends.load() ? juce::String ("Bookends on: the booster at every track's input, the Fetzer after the master fader (the master fader is its volume)")
                                       : juce::String ("Bookends off: the mix is exactly as without them"));
    }
    std::unique_ptr<juce::TooltipWindow> notes;
    static juce::File notesOffFile() { return stateFile().getSiblingFile ("notes-off"); }

    // ---- console automation (Automation.h) ----
    static juce::File autoPrefsFile() { return stateFile().getSiblingFile ("automation.txt"); }
    void loadAutoPrefs()
    {
        juce::StringPairArray kv;
        for (auto& line : juce::StringArray::fromLines (autoPrefsFile().loadFileAsString()))
            if (line.containsChar ('=')) kv.set (line.upToFirstOccurrenceOf ("=", false, false), line.fromFirstOccurrenceOf ("=", false, false));
        if (kv.containsKey ("mode")) automator.mode = std::clamp (kv["mode"].getIntValue(), 0, 1);
        if (kv.containsKey ("what")) automator.what = kv["what"].getIntValue() & Automator::everything;
        if (kv.containsKey ("play")) automator.play = kv["play"].getIntValue() != 0;
        autoInfoSeen = kv["info"].getIntValue() != 0;
        if (automator.what == 0) automator.what = Automator::faders;
    }
    void saveAutoPrefs()
    {
        autoPrefsFile().replaceWithText ("mode=" + juce::String (automator.mode) + "\nwhat=" + juce::String (automator.what)
                                         + "\nplay=" + juce::String (automator.play ? 1 : 0) + "\ninfo=" + juce::String (autoInfoSeen ? 1 : 0) + "\n");
    }

    struct AutoSetup final : juce::Component
    {
        AutoSetup (MainComponent& o) : owner (o)
        {
            auto& a = owner.automator;
            title.setText ("AUTOMATION", juce::dontSendNotification);
            title.setFont (juce::FontOptions (15.0f, juce::Font::bold));
            title.setColour (juce::Label::textColourId, juce::Colour (0xffe9b44c));
            addAndMakeVisible (title);
            info.setMultiLine (true); info.setReadOnly (true); info.setCaretVisible (false);
            info.setColour (juce::TextEditor::backgroundColourId, juce::Colour (0xff1d2024));
            info.setColour (juce::TextEditor::textColourId, juce::Colour (0xffd8dde3));
            info.setColour (juce::TextEditor::outlineColourId, juce::Colours::transparentBlack);
            info.setFont (juce::FontOptions (13.0f));
            info.setText ("Turn AUTO on and play the song. Every control you move is recorded as it moves, and it plays back by itself on "
                          "the next pass: you will see the faders and knobs move.\n\n"
                          "Touch: while you hold a control it records; let go and it glides back to the moves already there.\n"
                          "Latch: it stays where you leave it and keeps recording until you stop.\n"
                          "Keys like CUT and SOLO, and the mouse wheel, hold until you stop.\n\n"
                          "Ctrl Z takes back a whole pass. Turn AUTO off to only play the moves back.", false);
            addAndMakeVisible (info);
            for (auto* b : { &touchB, &latchB }) { b->setRadioGroupId (7301); b->setColour (juce::ToggleButton::textColourId, juce::Colour (0xffe8ebef)); addAndMakeVisible (*b); }
            (a.mode == Automator::latch ? latchB : touchB).setToggleState (true, juce::dontSendNotification);
            touchB.onClick = [this] { owner.automator.mode = Automator::touch; owner.saveAutoPrefs(); };
            latchB.onClick = [this] { owner.automator.mode = Automator::latch; owner.saveAutoPrefs(); };
            recLabel.setText ("It records:", juce::dontSendNotification);
            recLabel.setColour (juce::Label::textColourId, juce::Colour (0xffaab2bb));
            addAndMakeVisible (recLabel);
            for (int i = 0; i < 7; ++i)
            {
                const int bit = 1 << i;
                auto& b = kinds[(size_t) i];
                b.setButtonText (Automator::whatName (bit));
                b.setColour (juce::ToggleButton::textColourId, juce::Colour (0xffe8ebef));
                b.onClick = [this, bit, &b] { auto& w = owner.automator.what; w = b.getToggleState() ? (w | bit) : (w & ~bit); owner.saveAutoPrefs(); };
                addAndMakeVisible (b);
            }
            struct P { const char* name; int what; };
            static const P presets[] = { { "Only faders", Automator::faders }, { "Faders, CUT, SOLO", Automator::faders | Automator::cutSolo },
                                         { "Only EQ and filters", Automator::eqFilters }, { "Everything", Automator::everything } };
            for (int i = 0; i < 4; ++i)
            {
                auto& b = presetB[(size_t) i];
                b.setButtonText (presets[i].name);
                const int w = presets[i].what;
                b.onClick = [this, w] { owner.automator.what = w; owner.saveAutoPrefs(); refresh(); };
                addAndMakeVisible (b);
            }
            playB.setButtonText ("Play back the recorded moves");
            playB.setColour (juce::ToggleButton::textColourId, juce::Colour (0xffe8ebef));
            playB.setToggleState (a.play, juce::dontSendNotification);
            playB.onClick = [this] { owner.automator.play = playB.getToggleState(); owner.saveAutoPrefs(); };
            addAndMakeVisible (playB);
            clearB.onClick = [this]
            {
                if (owner.console.deck.isRolling()) return;
                owner.history.flush();
                owner.automator.clearAll();
                owner.history.flush();   // one Ctrl Z brings it back
                refresh();
            };
            addAndMakeVisible (clearB);
            quietB.setButtonText ("Don't open this by itself again (rest on AUTO or right-click it to see it)");
            quietB.setColour (juce::ToggleButton::textColourId, juce::Colour (0xffaab2bb));
            quietB.setToggleState (owner.autoInfoSeen, juce::dontSendNotification);
            quietB.onClick = [this] { owner.autoInfoSeen = quietB.getToggleState(); owner.saveAutoPrefs(); };
            addAndMakeVisible (quietB);
            refresh();
            setSize (470, 470);
        }
        void refresh()
        {
            for (int i = 0; i < 7; ++i) kinds[(size_t) i].setToggleState ((owner.automator.what & (1 << i)) != 0, juce::dontSendNotification);
            clearB.setEnabled (owner.automator.anyLanes());
        }
        void resized() override
        {
            auto r = getLocalBounds().reduced (12, 10);
            title.setBounds (r.removeFromTop (22));
            info.setBounds (r.removeFromTop (150)); r.removeFromTop (6);
            auto m = r.removeFromTop (24);
            touchB.setBounds (m.removeFromLeft (r.getWidth() / 2)); latchB.setBounds (m);
            r.removeFromTop (6);
            recLabel.setBounds (r.removeFromTop (20));
            for (int i = 0; i < 7; i += 2)
            {
                auto line = r.removeFromTop (22);
                kinds[(size_t) i].setBounds (line.removeFromLeft (r.getWidth() / 2));
                if (i + 1 < 7) kinds[(size_t) i + 1].setBounds (line);
            }
            r.removeFromTop (4);
            auto p = r.removeFromTop (24);
            const int w = p.getWidth() / 4;
            for (auto& b : presetB) b.setBounds (p.removeFromLeft (w).reduced (2, 0));
            r.removeFromTop (8);
            playB.setBounds (r.removeFromTop (22));
            r.removeFromTop (4);
            clearB.setBounds (r.removeFromTop (26).removeFromLeft (200));
            r.removeFromTop (6);
            quietB.setBounds (r.removeFromTop (22));
        }
        MainComponent& owner;
        juce::Label title, recLabel;
        juce::TextEditor info;
        juce::ToggleButton touchB { "Touch (goes back when let go)" }, latchB { "Latch (stays where left)" }, playB, quietB;
        std::array<juce::ToggleButton, 7> kinds;
        std::array<juce::TextButton, 4> presetB;
        juce::TextButton clearB { "Clear all automation" };
    };
    void showAutoSetup()
    {
        if (autoSetupBox != nullptr) return;
        autoSetupBox = &juce::CallOutBox::launchAsynchronously (std::make_unique<AutoSetup> (*this), automB.getScreenBounds(), nullptr);
    }
    void setNotes (bool on)
    {
        notesB.setToggleState (on, juce::dontSendNotification);
        if (on && notes == nullptr) notes = std::make_unique<juce::TooltipWindow> (nullptr, 700);
        if (! on) notes.reset();
        if (on) notesOffFile().deleteFile();
        else { notesOffFile().getParentDirectory().createDirectory(); notesOffFile().replaceWithText ("off"); }
    }
    Loupe loupe;
    juce::Label zoomLabel;

    static juce::File monitorFile() { return stateFile().getSiblingFile ("monitoring.txt"); }
    static bool loadInterfaceMonitor() { return monitorFile().loadFileAsString().trim() == "interface"; }

    static juce::File zoomFile() { return stateFile().getSiblingFile ("zoom.txt"); }
    static float loadZoom() { const auto t = zoomFile().loadFileAsString().trim(); return t.isEmpty() ? 1.0f : t.getFloatValue(); }

    void setZoom (float z)
    {
        if (deskMode()) { flash ("The size of every window is set on the main desk, so this desk does not change the others"); return; }
        perf::monitor().event (perfSlot, "zoom " + juce::String (juce::roundToInt (z * 100.0f)) + "%");
        zoom = juce::jlimit (0.7f, 2.0f, std::round (z * 10.0f) / 10.0f);
        juce::Desktop::getInstance().setGlobalScaleFactor (zoom);
        zoomLabel.setText (juce::String (juce::roundToInt (zoom * 100.0f)) + "%", juce::dontSendNotification);
        zoomFile().getParentDirectory().createDirectory();
        zoomFile().replaceWithText (juce::String (zoom, 1));
    }

    static juce::File stateFile()
    {
        return edition::dataFolder().getChildFile ("audio-device.xml");
    }

    std::unique_ptr<juce::XmlElement> loadDeviceState() { return juce::XmlDocument::parse (stateFile()); }

    void saveDeviceState()
    {
        if (auto xml = deviceManager.createStateXml())
        {
            stateFile().getParentDirectory().createDirectory();
            xml->writeTo (stateFile());
        }
    }

    // ---- the desk in use, and the performance report ----
    bool isInUse() { auto* p = inUsePtr(); return p == nullptr ? linkHost == nullptr : p == this; }

    // a small lit lamp by Desks on every desk, while there is more than one: lit on the desk the keyboard goes to
    struct InUseMark final : juce::Component
    {
        bool lit = false;
        InUseMark() { setInterceptsMouseClicks (false, false); }
        void paint (juce::Graphics& g) override
        {
            auto r = getLocalBounds().toFloat().reduced (1.0f, 5.0f);
            g.setColour (juce::Colour (lit ? 0xff3a2a10 : 0xff222427));
            g.fillRoundedRectangle (r, 4.0f);
            auto lamp = r.removeFromLeft (r.getHeight()).reduced (r.getHeight() * 0.28f);
            if (lit) { g.setColour (juce::Colour (0x66ffb040)); g.fillEllipse (lamp.expanded (2.5f)); }
            g.setColour (juce::Colour (lit ? 0xffffb040 : 0xff4a4d52));
            g.fillEllipse (lamp);
            g.setColour (juce::Colour (lit ? 0xffffd9a0 : 0xff7d828a));
            g.setFont (juce::FontOptions (11.0f, juce::Font::bold));
            g.drawText ("IN USE", r, juce::Justification::centred);
        }
    } inUseMark;

    // the host notes every click, with the window it landed in and the desk that window belongs to
    struct ClickLog final : juce::MouseListener
    {
        MainComponent& main;
        explicit ClickLog (MainComponent& m) : main (m) {}
        void mouseDown (const juce::MouseEvent& e) override
        {
            auto* top = e.eventComponent != nullptr ? e.eventComponent->getTopLevelComponent() : nullptr;
            int slot = -1;
            if (main.ownsWindow (top)) slot = 0;
            for (int k = 0; k < desklink::kMaxDesks && slot < 0; ++k)
                if (auto& d = main.deskList[(size_t) k]; d != nullptr && d->main != nullptr && d->main->ownsWindow (top)) slot = k + 1;
            juce::String what = "click";
            if (auto* c = e.eventComponent)
            {
                if (auto* b = dynamic_cast<juce::Button*> (c)) what << " on button \"" << b->getButtonText() << "\"";
                else if (dynamic_cast<juce::Slider*> (c) != nullptr) what << " on a knob or fader";
                else if (c->getName().isNotEmpty()) what << " on " << c->getName();
            }
            if (top != nullptr) what << " in window \"" << top->getName() << "\"";
            if (slot < 0) what << " (a dialog or plugin window)";
            perf::monitor().event (std::max (0, slot), what);
        }
    } clickLog { *this };

    // a clicked button keeps no keyboard focus: otherwise the space bar presses that button again (Rec, Mute, a
    // Desks item) instead of Play and Stop, the "sticky command" - the keys go back to the desk the button is on
    struct FocusGuard final : juce::FocusChangeListener
    {
        void globalFocusChanged (juce::Component* c) override
        {
            auto* b = dynamic_cast<juce::Button*> (c);
            if (b == nullptr) return;
            b->setWantsKeyboardFocus (false);
            juce::Component::SafePointer<juce::Component> safe (b);
            juce::MessageManager::callAsync ([safe]
            {
                if (safe == nullptr || ! safe->hasKeyboardFocus (false)) return;
                if (auto* m = safe->findParentComponentOfClass<MainComponent>()) m->grabKeyboardFocus();
                else safe->giveAwayKeyboardFocus();
            });
        }
    } focusGuard;

    static juce::File perfFolder() { return edition::documents().getChildFile ("Performance reports"); }

    juce::String perfExtra()
    {
        juce::String s;
        if (auto* d = deviceManager.getCurrentAudioDevice())
            s << "Interface: " << d->getTypeName() << ", " << d->getName() << ", " << juce::String (d->getCurrentSampleRate() / 1000.0, 1) << " kHz, "
              << d->getCurrentBufferSizeSamples() << " samples (" << juce::String (1000.0 * d->getCurrentBufferSizeSamples() / std::max (1.0, d->getCurrentSampleRate()), 2)
              << " ms a block), " << d->getActiveInputChannels().countNumberOfSetBits() << " inputs on\n";
        else s << "Interface: none\n";
        s << "Audio load now: " << juce::String (100.0 * deviceManager.getCpuUsage(), 1) << "%\n";
        s << "App: " << edition::title() << " " << juce::JUCEApplication::getInstance()->getApplicationVersion() << "\n";
        s << "This desk: " << console.totalChannels() << " channels, " << (int) console.instruments.size() << " instrument tracks\n";
        int open = 0;
        for (int k = 0; k < desklink::kMaxDesks; ++k)
            if (auto& d = deskList[(size_t) k])
            {
                ++open;
                s << "Desk " << (k + 2) << ": " << d->name << (d->inApp ? " (window in this app" : " (linked app") ;
                if (d->main != nullptr) s << ", " << d->main->console.totalChannels() << " channels";
                s << ", return " << (d->ret->cut.load() ? "cut" : "on") << ")\n";
            }
        s << open << " more desks open. Keyboard and MIDI go to: " << (inUseDesk.load() < 0 ? juce::String ("the main desk") : "desk " + juce::String (inUseDesk.load() + 2)) << "\n";
        return s;
    }

    bool writePerfReport (const juce::File& f)
    {
        f.getParentDirectory().createDirectory();
        return f.replaceWithText (perf::monitor().report (perfExtra()));
    }

    void savePerfReport()
    {
        if (deskMode() && linkHost != nullptr) { linkHost->savePerfReport(); return; }   // one report covers every desk in this app
        const auto f = perfFolder().getChildFile ("Performance " + juce::Time::getCurrentTime().formatted ("%Y-%m-%d %H-%M-%S") + ".txt");
        if (! writePerfReport (f)) { info ("Performance report", "Could not write " + f.getFullPathName()); return; }
        f.revealToUser();
        info ("Performance report", "Saved as\n" + f.getFullPathName() + "\n\nIt is a short text file: send it over and it shows where the time went, "
              "desk by desk, and every click, key and transport command with the desk that took it.");
    }

    // a freeze over a second writes a report by itself (at most one a minute), so nothing has to be remembered
    void autoPerfReport()
    {
        const auto n = perf::monitor().freeze1000.load();
        if (n == freezesSeen) return;
        freezesSeen = n;
        const auto now = juce::Time::getMillisecondCounter();
        if (lastFreezeReport != 0 && now - lastFreezeReport < 60000u) return;
        lastFreezeReport = now;
        writePerfReport (perfFolder().getChildFile ("After a freeze " + juce::Time::getCurrentTime().formatted ("%Y-%m-%d %H-%M-%S") + ".txt"));
        flash ("The screen froze for over a second: a performance report was saved in Documents > " + juce::String (edition::name()) + " > Performance reports");
    }

#include "LinkDesks.inc"

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MainComponent)
};
