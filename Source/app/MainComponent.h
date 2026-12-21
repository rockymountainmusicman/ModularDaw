#pragma once

// Main window: header (audio settings, latency, CPU), transport, the sections of Graphite E strips, the bus compressor and
// master, and the patchbay.
#include <juce_audio_utils/juce_audio_utils.h>
#include "Console.h"
#include "PatchbayView.h"
#include "StripView.h"
#include "InsertHost.h"
#include "ReelView.h"
#include "MidiEditor.h"
#include "RackView.h"
#include "Session.h"
#include "Render.h"
#include "TrackClipboard.h"
#include "LevelMeter.h"
#include "ModuleFrame.h"
#include "MasterInsert.h"
#include "History.h"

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
            strips.back()->setTitleTooltip ("Click to copy this track's settings, paste them here, or freeze the track");
            freezeui::markStrip (*strips.back(), console, { Console::FreezeRef::channel, firstChannel() + (int) k });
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
        for (auto& st : strips) st->setBounds (r.removeFromLeft (kStripWidth));
    }

private:
    Console& console;
    InsertHost& host;
    int section;
    int firstChannel() const { int n = 0; for (int i = 0; i < section; ++i) n += (int) console.sections[(size_t) i].channels.size(); return n; }
    juce::Label name;
    juce::TextButton add { "+" }, less { "-" }, close { "x" };
    std::vector<std::unique_ptr<StripView>> strips;

    // the copied track settings, shared by every section
    static std::unique_ptr<juce::XmlElement>& clipboard() { static std::unique_ptr<juce::XmlElement> c; return c; }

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
        freezeui::addItems (m, console, { Console::FreezeRef::channel, firstChannel() + k }, onFreeze, [this] { changed(); });
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (anchor), [this, k] (int r)
        {
            if (r <= 0) return;
            auto& chans = console.sections[(size_t) section].channels;
            if (k >= (int) chans.size()) return;
            if (r == 1) { clipboard() = copy (console, chans[(size_t) k], host); return; }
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
            strips.back()->onTrackMenu = [this, k] (juce::Component& anchor)
            {
                host.showInstrumentMenu (*console.instruments[k].src, anchor, [this, k] (juce::PopupMenu& m)
                {
                    freezeui::addItems (m, console, { Console::FreezeRef::instrument, (int) k }, onFreeze, [this] { changed(); });
                });
            };
            strips.back()->setArm (t.src->midi.armed, "Record-arm: Rec records what you play onto this track's lane in the reel");
            strips.back()->setTitleColour (unit == nullptr ? juce::Colour (0xff8e959c) : t.src->listening.load() ? juce::Colour (0xff8fd6a0) : juce::Colour (0xffe8ebef));
            strips.back()->setTitleTooltip (unit == nullptr ? juce::String ("Click to load a VST3 instrument")
                                                            : unit->name() + (t.src->listening.load() ? " (playing from the keyboard)" : " (not taking notes)") + ". Click for its menu.");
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
    MainComponent()
    {
        auto& deck = console.deck;
        rtz.setTooltip ("Return to zero");            rtz.onClick = [&deck] { deck.returnToZero(); };
        rew.setTooltip ("Back 5 seconds");            rew.onClick = [&deck] { deck.nudge (-5.0); };
        ffw.setTooltip ("Forward 5 seconds");         ffw.onClick = [&deck] { deck.nudge (5.0); };
        stopB.setTooltip ("Stop (Space)");            stopB.onClick = [this] { stopTape(); };
        playB.setTooltip ("Play (Space)");            playB.onClick = [&deck] { deck.play(); };
        recB.setTooltip ("Record the armed tracks. Press while playing to punch in.");
        recB.onClick = [this] { startRecording(); };
        loopB.setClickingTogglesState (true);
        loopB.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xff9a7f22));
        loopB.setTooltip ("Loop: play the loop / render area over and over (set it in the reel's top bar; L)");
        loopB.onClick = [this] { setLoop (loopB.getToggleState()); };
        addAndMakeVisible (loopB);
        bounceB.setTooltip ("Bounce the mix to a WAV: the loop / render area or the whole song");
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
        openB.setTooltip ("Open a saved session (Ctrl O)");
        openB.onClick = [this] { openSession(); };
        for (auto* b : { &saveB, &openB }) addAndMakeVisible (*b);
        reelB.setTooltip ("The reel: every take on a timeline, to move, trim, split and fade. Docked under the console; Detach on its frame for a window of its own");
        reelB.onClick = [this] { toggleModule (reelModule); };
        keysB.setTooltip ("On-screen keys: play the instrument tracks without a MIDI keyboard (the computer keys A to K work too)");
        keysB.onClick = [this] { showKeys(); };
        addAndMakeVisible (keysB);
        floatB.setTooltip ("Float the transport: it moves to a small window that stays on top, for working in the reel, the rack or a plugin");
        floatB.onClick = [this] { if (transportFloating()) dockTransport(); else showFloatingTransport(); };
        addAndMakeVisible (floatB);
        rackB.setTooltip ("The outboard rack. Docked beside the console; Detach on its frame for a window of its own");
        rackB.onClick = [this] { toggleModule (rackModule); };
        for (auto* b : { &rtz, &rew, &ffw, &stopB, &playB, &recB, &folderB, &bayB, &reelB, &rackB }) addAndMakeVisible (*b);
        for (auto* l : { &tempo, &meter })
        {
            l->setEditable (false, true);
            l->setJustificationType (juce::Justification::centred);
            l->setFont (juce::FontOptions (15.0f, juce::Font::bold));
            l->setColour (juce::Label::textColourId, juce::Colour (0xffe8ebef));
            l->setColour (juce::Label::outlineColourId, juce::Colour (0xff3a3f45));
            addAndMakeVisible (*l);
        }
        tempo.setTooltip ("Tempo for plugins that follow the host (drum machines, synced delays). Double-click to type it.");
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
        addAndMakeVisible (clock);
        setWantsKeyboardFocus (true);

        inserts.instrumentFor = [this] (const InsertRack& r) -> InstrumentNode*
        {
            for (auto& t : console.instruments) if (t.rack.get() == &r) return t.src.get();
            return nullptr;
        };
        inserts.onChanged = [this] { juce::MessageManager::callAsync ([sp = juce::Component::SafePointer<MainComponent> (this)] { if (sp) sp->structureChanged(); }); };
        frame = std::make_unique<FrameView> (console, inserts);
        frame->onChange = [this] { structureChanged(); };
        frame->onFreeze = [this] (Console::FreezeRef r) { freezeTrack (r); };
        frameViewport.setViewedComponent (frame.get(), false);
        frameViewport.setScrollBarsShown (true, true);
        addAndMakeVisible (frameViewport);

        masterFader.setSliderStyle (juce::Slider::LinearVertical);
        masterFader.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 50, 16);
        masterFader.setRange (-90.0, 10.0, 0.1); masterFader.setSkewFactorFromMidPoint (-12.0);
        masterFader.setValue (0.0); masterFader.setDoubleClickReturnValue (true, 0.0);
        masterFader.onValueChange = [this] { console.master->faderDb = (float) masterFader.getValue(); };
        addAndMakeVisible (masterFader);
        mainMeter = std::make_unique<MainOutMeter> (*console.master);
        addAndMakeVisible (*mainMeter);
        busComp = std::make_unique<BusCompView> (*console.busComp);
        addAndMakeVisible (*busComp);

        settings.onClick = [this] { showAudioSettings(); };
        desktopB.setTooltip ("Show the desktop: hides Modular DAW and its backdrop until you click it on the taskbar");
        desktopB.onClick = [this] { if (onShowDesktop) onShowDesktop(); };
        addAndMakeVisible (desktopB);
        backdropB.setClickingTogglesState (true);
        backdropB.setTooltip ("The Modular DAW backdrop: covers the desktop behind the app's windows");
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
        zoomLabel.setJustificationType (juce::Justification::centred);
        zoomLabel.setColour (juce::Label::textColourId, juce::Colour (0xffe8ebef));
        for (auto* c : { (juce::Component*) &zoomOut, (juce::Component*) &zoomLabel, (juce::Component*) &zoomIn }) addAndMakeVisible (*c);
        juce::MessageManager::callAsync ([this] { setZoom (loadZoom()); });
        for (auto* b : { &settings, &addSection }) addAndMakeVisible (*b);
        for (auto* l : { &status, &brand }) { l->setColour (juce::Label::textColourId, juce::Colour (0xffb8bec6)); addAndMakeVisible (*l); }
        brand.setText ("Modular DAW  by uFx Audio", juce::dontSendNotification);
        brand.setFont (juce::FontOptions (16.0f, juce::Font::bold));

        patchbay = std::make_unique<PatchbayView> (console);
        patchbay->onChange = [this] { console.commit(); updateStatus(); };
        bayViewport.setViewedComponent (patchbay.get(), false);
        bayViewport.setScrollBarsShown (false, true);
        addAndMakeVisible (bayViewport);

        console.engine.prepare (48000.0, 512);
        console.commit();

        auto saved = loadDeviceState();
        deviceManager.initialise (Console::kDeviceInputs, 2, saved.get(), true);
        deviceManager.addAudioCallback (this);
        enableMidiInputs();
        deviceManager.addMidiInputDeviceCallback ({}, this);   // every enabled MIDI input plays the instrument tracks
        keyState.addListener (this);
        startTimerHz (30);
        masterInsert = std::make_unique<MasterInsert> (*console.masterRack, inserts);
        masterInsert->onLayout = [this] { resized(); };
        addAndMakeVisible (masterInsert->plateView());
        addChildComponent (masterInsert->panelView());
        setupModules();
        history.onRestored = [this] (bool rebuilt)
        {
            if (rebuilt) editors.clear();   // the piano rolls belonged to the tracks that were rebuilt
            structureChanged();
            masterFader.setValue (console.master->faderDb.load(), juce::dontSendNotification);
            busComp->refresh();
            if (reelView != nullptr) reelView->repaint();
        };
        setSize (1500, 980);
    }

    ~MainComponent() override
    {
        saveDeviceState();
        saveLayout();
        history.onRestored = nullptr;
        masterInsert.reset();   // its editor goes before the plugins do
        editors.clear();
        inserts.closeAll();   // plugin windows close before their plugins
        keyState.removeListener (this);
        deviceManager.removeMidiInputDeviceCallback ({}, this);
        deviceManager.removeAudioCallback (this);
        deviceManager.closeAudioDevice();
        console.deck.stop();   // closes any take still being recorded
    }

    bool keyPressed (const juce::KeyPress& k) override
    {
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
            if (console.deck.isRolling()) stopTape(); else console.deck.play();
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
        ModuleFrame::housing (g, ModuleFrame::Style::desk, deskArea, {});   // the console sits in its desk
        g.setColour (juce::Colour (0xff8a9099));
        g.setFont (12.0f);
        g.drawText ("Master", masterLabel, juce::Justification::centred);
    }

    void resized() override
    {
        auto r = getLocalBounds();
        auto head = r.removeFromTop (40).reduced (8, 6);
        auto tbar = r.removeFromTop (40).reduced (8, 4);
        const bool floated = transportFloating();
        for (auto* c : std::initializer_list<juce::Component*> { &rtz, &rew, &ffw, &stopB, &playB, &recB, &loopB, &clock }) c->setVisible (! floated);
        if (floated) { floatB.setBounds (tbar.removeFromLeft (140)); tbar.removeFromLeft (12); }
        else
        {
            for (auto* b : { &rtz, &rew, &ffw, &stopB, &playB, &recB, &loopB }) { b->setBounds (tbar.removeFromLeft (52)); tbar.removeFromLeft (4); }
            floatB.setBounds (tbar.removeFromLeft (56));
            tbar.removeFromLeft (4);
            clock.setBounds (tbar.removeFromLeft (150));
        }
        tempo.setBounds (tbar.removeFromLeft (92).reduced (2, 3));
        meter.setBounds (tbar.removeFromLeft (46).reduced (2, 3));
        tbar.removeFromLeft (8);
        tbar.removeFromLeft (8);
        folderB.setBounds (tbar.removeFromLeft (110));
        tbar.removeFromLeft (8);
        bounceB.setBounds (tbar.removeFromLeft (80));
        tbar.removeFromLeft (8);
        bayB.setBounds (tbar.removeFromLeft (90));
        tbar.removeFromLeft (8);
        reelB.setBounds (tbar.removeFromLeft (70));
        tbar.removeFromLeft (8);
        rackB.setBounds (tbar.removeFromLeft (70));
        tbar.removeFromLeft (8);
        keysB.setBounds (tbar.removeFromLeft (70));
        brand.setBounds (head.removeFromLeft (230));
        settings.setBounds (head.removeFromLeft (120));
        head.removeFromLeft (8);
        openB.setBounds (head.removeFromLeft (60));
        head.removeFromLeft (4);
        saveB.setBounds (head.removeFromLeft (60));
        head.removeFromLeft (4);
        saveAsB.setBounds (head.removeFromLeft (76));
        head.removeFromLeft (4);
        autoB.setBounds (head.removeFromLeft (124));
        head.removeFromLeft (8);
        addSection.setBounds (head.removeFromLeft (110));
        head.removeFromLeft (12);
        zoomOut.setBounds (head.removeFromLeft (38));
        zoomLabel.setBounds (head.removeFromLeft (52));
        zoomIn.setBounds (head.removeFromLeft (38));
        head.removeFromLeft (12);
        desktopB.setBounds (head.removeFromRight (110));
        head.removeFromRight (4);
        backdropB.setBounds (head.removeFromRight (84));
        head.removeFromRight (8);
        status.setBounds (head);

        // the docked modules: the console upper left, the reel upper right (drag the bar between them to share the
        // width, half each to start); along the bottom the patchbay zone, the patchbay in its left half and the
        // outboard rack in its right half
        const bool rackDocked = rackModule.frame != nullptr && rackModule.shown && rackModule.docked;
        const bool bayShown = bayB.getToggleState();
        if (bayShown || rackDocked)
        {
            auto zone = r.removeFromBottom (rackDocked ? 230 : 170);
            r.removeFromBottom (4);
            if (rackDocked)
            {
                auto right = bayShown ? zone.removeFromRight (zone.getWidth() / 2) : zone;
                rackModule.frame->setBounds (right);
                zone.removeFromRight (4);
            }
            if (bayShown) bayViewport.setBounds (zone);   // the whole zone when the rack is not docked
        }
        layoutBay();

        r.removeFromTop (2);
        const bool reelDocked = reelModule.frame != nullptr && reelModule.shown && reelModule.docked;
        reelDivider.setVisible (reelDocked);
        if (reelDocked)
        {
            const int w = std::clamp (juce::roundToInt (reelShare * (float) r.getWidth()), 300, std::max (300, r.getWidth() - 420));
            reelModule.frame->setBounds (r.removeFromRight (w));
            reelDivider.setBounds (r.removeFromRight (8));
        }
        deskArea = r;
        auto stripsArea = ModuleFrame::inner (ModuleFrame::Style::desk, r).reduced (0, 4);
        auto masterArea = stripsArea.removeFromRight (190).reduced (4, 4);
        busComp->setBounds (masterArea.removeFromTop (190).withSizeKeepingCentre (112, 190));
        masterArea.removeFromTop (6);
        if (masterInsert != nullptr)
        {
            masterInsert->plateView().setBounds (masterArea.removeFromTop (70).reduced (2, 0));
            masterArea.removeFromTop (6);
            if (masterInsert->expanded())   // the plugin full size over the desk
            {
                const auto want = masterInsert->wanted();
                auto room = ModuleFrame::inner (ModuleFrame::Style::desk, deskArea).reduced (8);
                masterInsert->panelView().setBounds (juce::Rectangle<int> (std::min (want.x, room.getWidth()), std::min (want.y, room.getHeight())).withCentre (room.getCentre()));
                masterInsert->panelView().toFront (false);
            }
        }
        mainMeter->setBounds (masterArea.removeFromRight (76));
        masterArea.removeFromRight (4);
        masterLabel = masterArea.removeFromTop (22);
        masterFader.setBounds (masterArea);
        frameViewport.setBounds (stripsArea);
        sizeFrame();
    }

private:
    InsertHost inserts;   // before the console: plugin instances must go before the plugin formats that made them
    Console console;
    ConsoleHistory history { console, inserts };   // Ctrl Z for every move on the console (History.h)
    std::unique_ptr<BusCompView> busComp;
    std::unique_ptr<MainOutMeter> mainMeter;
    std::unique_ptr<MasterInsert> masterInsert;
    juce::AudioDeviceManager deviceManager;
    std::unique_ptr<FrameView> frame;
    juce::Viewport frameViewport, bayViewport;
    juce::Rectangle<int> deskArea;
    juce::Slider masterFader;
    juce::TextButton settings { "Audio settings" }, addSection { "+ Section" };
    juce::TextButton rtz { "|<<" }, rew { "<<" }, ffw { ">>" }, stopB { "Stop" }, playB { "Play" }, recB { "Rec" }, folderB { "Takes folder" }, bayB { "Patchbay" }, reelB { "Reel" }, rackB { "Rack" }, keysB { "Keys" }, floatB { "Float" }, desktopB { "Show desktop" }, backdropB { "Backdrop" }, loopB { "Loop" }, bounceB { "Bounce" }, saveB { "Save" }, saveAsB { "Save as" }, openB { "Open" };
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
        lastSave = juce::Time::getMillisecondCounter();
        flash ("Saved " + sessionFile.getParentDirectory().getFileName());
        if (auto* w = getTopLevelComponent()) w->setName ("Modular DAW by uFx Audio - " + sessionFile.getParentDirectory().getFileName());
    }

    void saveSessionAs()
    {
        if (console.deck.isRecording()) { info ("Save as", "Stop recording before saving."); return; }
        const auto start = juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile ("Modular DAW/Sessions");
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
            lastSave = juce::Time::getMillisecondCounter();
            structureChanged();
            flash ("Saved as " + dir.getFileName() + " (you are working in the new session now)");
            if (auto* w = getTopLevelComponent()) w->setName ("Modular DAW by uFx Audio - " + dir.getFileName());
            if (! warnings.isEmpty()) info ("Saved as, with problems", warnings.joinIntoString ("\n"));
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
            flash ("Auto saved at " + juce::Time::getCurrentTime().toString (false, true, false));
            if (auto* w = getTopLevelComponent()) w->setName ("Modular DAW by uFx Audio - " + sessionFile.getParentDirectory().getFileName());
        }
        else flash ("Auto save failed: " + err);
    }

    void openSession()
    {
        if (console.deck.isRecording()) { info ("Open", "Stop recording before opening a session."); return; }
        const auto start = juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile ("Modular DAW/Sessions");
        sessionChooser = std::make_unique<juce::FileChooser> ("Open a session", start, "*.mdaw");
        sessionChooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [this] (const juce::FileChooser& fc)
        {
            const auto f = fc.getResult();
            if (! f.existsAsFile()) return;
            juce::String err; juce::StringArray warnings;
            if (! session::load (console, inserts, f, err, warnings)) { info ("Open", err); return; }
            history.reset();
            sessionFile = f;
            sessionNamed = true;
            structureChanged();
            if (auto* w = getTopLevelComponent()) w->setName ("Modular DAW by uFx Audio - " + f.getParentDirectory().getFileName());
            if (! warnings.isEmpty()) info ("Opened with problems", warnings.joinIntoString ("\n"));
        });
    }

    static void info (const juce::String& title, const juce::String& msg)
    {
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, title, msg);
    }
    juce::Label clock;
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
    };
    struct Module
    {
        std::unique_ptr<ModuleFrame> frame;
        std::unique_ptr<ModuleWindow> window;
        bool shown = false, docked = true;
        juce::Rectangle<int> windowBounds, beforeEdit;
        juce::String name;
    };
    // the bar between the console and the docked reel: drag it to share the width between them
    struct Divider final : juce::Component, juce::SettableTooltipClient
    {
        std::function<void (int dx)> onDrag;
        int last = 0;
        Divider() { setMouseCursor (juce::MouseCursor::LeftRightResizeCursor); setTooltip ("Drag to give the reel more or less room"); }
        void paint (juce::Graphics& g) override
        {
            g.setColour (juce::Colour (0xff2a2d31)); g.fillRect (getLocalBounds().reduced (2, 0));
            g.setColour (juce::Colour (0xffb87333));
            for (int i = -1; i <= 1; ++i) g.fillEllipse ((float) getWidth() / 2 - 1.5f, (float) getHeight() / 2 + (float) i * 10 - 1.5f, 3, 3);
        }
        void mouseDown (const juce::MouseEvent& e) override { last = e.getScreenX(); }
        void mouseDrag (const juce::MouseEvent& e) override { if (onDrag) onDrag (e.getScreenX() - last); last = e.getScreenX(); }
    };
    Module reelModule, rackModule;
    std::unique_ptr<ReelView> reelView;
    std::unique_ptr<RackModule> rack;
    Divider reelDivider;
    float reelShare = 0.5f;   // of the upper area's width, for the docked reel

    void setupModules()
    {
        reelView = std::make_unique<ReelView> (console.deck);
        reelView->reel().onTogglePlay = [this] { if (console.deck.isRolling()) stopTape(); else console.deck.play(); };
        reelView->reel().onEditClip = [this] (MidiTrack& t, uint64_t id) { editClip (t, id); };
        reelView->reel().onBounceArea = [this] { bounce (true); };
        reelView->reel().onLoopChanged = [this] { updateTransport(); };
        reelModule.name = "Reel";
        reelModule.frame = std::make_unique<ModuleFrame> (ModuleFrame::Style::cabinet, "Tape reel");
        reelModule.frame->setContent (reelView.get());

        rack = std::make_unique<RackModule> (console, inserts);
        rack->rack().onChange = [this] { structureChanged(); };
        rack->onSizeWanted = [this] { rackSizeChanged(); };
        rackModule.name = "Outboard rack";
        rackModule.frame = std::make_unique<ModuleFrame> (ModuleFrame::Style::chassis, "");
        rackModule.frame->setContent (rack.get());

        for (auto* m : { &reelModule, &rackModule })
        {
            m->frame->onDetach = [this, m] { m->docked = ! m->docked; place (*m); saveLayout(); };
            m->frame->onHide = [this, m] { m->shown = false; place (*m); saveLayout(); };
        }
        reelDivider.onDrag = [this] (int dx)
        {
            const int upper = reelModule.frame->getWidth() + reelDivider.getWidth() + deskArea.getWidth();
            if (upper > 0) reelShare = juce::jlimit (0.15f, 0.85f, (float) (reelModule.frame->getWidth() - dx) / (float) upper);
            resized();
        };
        addChildComponent (reelDivider);
        loadLayout();
        place (reelModule);
        place (rackModule);
    }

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
                m.window->onClose = [this, mp = &m] { mp->shown = false; place (*mp); saveLayout(); };
                m.window->onKey = [this] (const juce::KeyPress& k) { return undoKey (k) || keyPressed (k); };
            }
            if (f.getParentComponent() == this) removeChildComponent (&f);
            m.window->setContentNonOwned (&f, false);
            f.setVisible (true);
            auto b = m.windowBounds;
            if (b.isEmpty())
            {
                const auto want = &m == &rackModule ? ModuleFrame::outerSize (ModuleFrame::Style::chassis, rack->wanted().x, rack->wanted().y)
                                                    : juce::Point<int> (1200, 560);
                b = juce::Rectangle<int> (want.x, want.y + 30).withCentre (getScreenBounds().getCentre());
            }
            if (auto* d = juce::Desktop::getInstance().getDisplays().getDisplayForRect (b)) b = b.constrainedWithin (d->userArea);
            m.window->setBounds (b);
            m.window->setAlwaysOnTop (floating);
            m.window->setVisible (true);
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
            if (auto* d = juce::Desktop::getInstance().getDisplays().getDisplayForRect (m.window->getScreenBounds()))
                m.window->setBounds (m.window->getBounds().constrainedWithin (d->userArea));
        }
        else if (! m.beforeEdit.isEmpty()) { m.window->setBounds (m.beforeEdit); m.beforeEdit = {}; }
    }

    static juce::File layoutFile()
    {
        return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("uFx Audio/Modular DAW/layout.xml");
    }
    void saveLayout()
    {
        if (reelModule.frame == nullptr) return;
        juce::XmlElement x ("Layout");
        x.setAttribute ("reelShare", (double) reelShare);
        for (auto* m : { &reelModule, &rackModule })
        {
            auto* e = x.createNewChildElement (m == &reelModule ? "Reel" : "Rack");
            e->setAttribute ("shown", m->shown);
            e->setAttribute ("docked", m->docked);
            auto b = m->window != nullptr && m->window->isVisible() ? (m->beforeEdit.isEmpty() ? m->window->getBounds() : m->beforeEdit) : m->windowBounds;
            if (! b.isEmpty()) e->setAttribute ("window", b.toString());
        }
        layoutFile().getParentDirectory().createDirectory();
        x.writeTo (layoutFile());
    }
    void loadLayout()
    {
        auto x = juce::XmlDocument::parse (layoutFile());
        if (x == nullptr) return;
        reelShare = juce::jlimit (0.15f, 0.85f, (float) x->getDoubleAttribute ("reelShare", reelShare));
        for (auto* m : { &reelModule, &rackModule })
            if (auto* e = x->getChildByName (m == &reelModule ? "Reel" : "Rack"))
            {
                m->shown = e->getBoolAttribute ("shown");
                m->docked = e->getBoolAttribute ("docked", true);
                m->windowBounds = juce::Rectangle<int>::fromString (e->getStringAttribute ("window"));
            }
    }

    void showRack() { showModule (rackModule); }
    void refreshRack() { if (rack != nullptr) rack->rack().rebuild(); }

    // the rack, reel, keys and plugin windows stay above the console while Modular DAW is the app in front; when
    // another app comes to the front they stop floating, so they don't cover it
    bool floating = false;
    void floatWindows (bool force = false)
    {
        const bool front = juce::Process::isForegroundProcess();
        if (front == floating && ! force) return;
        floating = front;
        for (juce::DocumentWindow* w : { (juce::DocumentWindow*) rackModule.window.get(), (juce::DocumentWindow*) reelModule.window.get(), (juce::DocumentWindow*) keysWindow.get() })
            if (w != nullptr) { w->setAlwaysOnTop (front); if (! front) InsertHost::sinkWindow (*w); }
        for (auto& [id, w] : editors) { w->setAlwaysOnTop (front); if (! front) InsertHost::sinkWindow (*w); }
        if (transportWindow != nullptr) transportWindow->setAlwaysOnTop (true);   // asked for: it always floats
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
        if (! (redo ? history.redo() : history.undo())) { flash (redo ? "Nothing to redo" : "Nothing to undo"); return; }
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
    void handleIncomingMidiMessage (juce::MidiInput*, const juce::MidiMessage& m) override { console.midiIn (m); }

    // turns on every MIDI input (a keyboard plugged in later is picked up by the timer)
    int midiDevices = -1;
    void enableMidiInputs()
    {
        const auto devices = juce::MidiInput::getAvailableDevices();
        if (devices.size() == midiDevices) return;
        midiDevices = devices.size();
        for (auto& d : devices)
            if (! deviceManager.isMidiInputDeviceEnabled (d.identifier)) deviceManager.setMidiInputDeviceEnabled (d.identifier, true);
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

    void stopTape()
    {
        console.deck.stop();
        updateStatus();
    }

    void startRecording()
    {
        if (! console.deck.record())
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Record",
                                                    "Arm at least one track first: press R on its channel strip.");
    }

    juce::Label tempo, meter;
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
        const bool rec = d.isRecording();
        loopB.setToggleState (d.transport.loopOn.load(), juce::dontSendNotification);
        blink = (blink + 1) % 30;
        recB.setColour (juce::TextButton::buttonColourId, rec ? (blink < 15 ? juce::Colour (0xffd0453a) : juce::Colour (0xff7a2a24)) : juce::Colour (0xff2e3238));
        playB.setColour (juce::TextButton::buttonColourId, d.isRolling() && ! rec ? juce::Colour (0xff3f8f5a) : juce::Colour (0xff2e3238));
        clock.setColour (juce::Label::textColourId, rec ? juce::Colour (0xffff6b5e) : juce::Colour (0xffe8ebef));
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
    juce::Rectangle<int> masterLabel;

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

    // ---- bouncing the mix ----
    bool bounceTail = true;
    void bounceMenu()
    {
        auto& t = console.deck.transport;
        juce::PopupMenu m;
        m.addSectionHeader ("Bounce the mix to a WAV (24-bit stereo)");
        m.addItem ("The loop / render area", t.hasArea(), false, [this] { bounce (true); });
        m.addItem ("The whole song (from the start to the end of the last take or clip)", console.deck.lastSample() > 0, false, [this] { bounce (false); });
        m.addSeparator();
        m.addItem ("Add 3 seconds after the end (reverb and delay tails)", true, bounceTail, [this] { bounceTail = ! bounceTail; });
        m.addItem ("Open the bounces folder", [this] { auto f = bounceFolder(); f.createDirectory(); f.revealToUser(); });
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&bounceB));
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

    void bounce (bool area)
    {
        if (render != nullptr) return;
        auto& t = console.deck.transport;
        if (console.deck.isRolling()) { juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Bounce", "Stop the tape first."); return; }
        const int64_t from = area ? t.loopStart.load() : 0, to = area ? t.loopEnd.load() : console.deck.lastSample();
        const auto folder = bounceFolder();
        const auto base = juce::File::createLegalFileName (folder.getParentDirectory().getFileName()) + (area ? " area " : " mix ");
        juce::File f;
        for (int k = 1;; ++k) { f = folder.getChildFile (base + juce::String (k) + ".wav"); if (! f.exists()) break; }
        deviceManager.removeAudioCallback (this);
        auto pass = std::make_unique<MixBounce> (console, from, to, bounceTail ? 3.0 : 0.0, f);
        auto* mb = pass.get();
        juce::String err;
        if (! mb->start (err))
        {
            deviceManager.addAudioCallback (this);
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Bounce", err);
            return;
        }
        render = std::move (pass);
        renderWindow = std::make_unique<RenderWindow> ("Bouncing the mix...", *render, [this, mb]
        {
            juce::String e;
            const bool ok = mb->finish (e);
            deviceManager.addAudioCallback (this);
            const auto file = mb->output();
            const float peak = mb->peakLevel();
            juce::MessageManager::callAsync ([this, ok, e, file, peak]
            {
                renderWindow.reset(); render.reset();
                if (! ok) { if (e.isNotEmpty()) juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Bounce", e); return; }
                flash ("Bounced to " + file.getFileName() + (peak > 1.0f ? "  (it clipped: peak " + juce::String (juce::Decibels::gainToDecibels (peak), 1) + " dB)" : ""));
                file.revealToUser();
            });
        });
        renderWindow->launchThread();
    }

    void structureChanged()
    {
        console.commit();
        frame->rebuild();
        refreshRack();
        sizeFrame();
        layoutBay();
        patchbay->repaint();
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
        auto& t = console.deck.transport;
        std::array<const float*, 64> ins {};
        std::array<float*, 64> outs {};
        numIn = std::min (numIn, 64); numOut = std::min (numOut, 64);
        for (int done = 0; done < n;)
        {
            const int part = t.untilLoopEnd (n - done);
            for (int c = 0; c < numIn; ++c) ins[(size_t) c] = in[c] != nullptr ? in[c] + done : nullptr;
            for (int c = 0; c < numOut; ++c) outs[(size_t) c] = out[c] != nullptr ? out[c] + done : nullptr;
            const int64_t at = t.position.load();
            console.engine.process (ins.data(), numIn, outs.data(), numOut, part);
            t.advance (part);
            t.wrapLoop (at);
            done += part;
        }
    }

    void audioDeviceAboutToStart (juce::AudioIODevice* d) override
    {
        console.deck.transport.sampleRate = d->getCurrentSampleRate();
        console.engine.prepare (d->getCurrentSampleRate(), d->getCurrentBufferSizeSamples());
        console.commit();
    }

    void audioDeviceStopped() override {}

    void timerCallback() override
    {
        if (++midiScan % 60 == 0) { enableMidiInputs(); autoSaveTick(); }
        floatWindows();
        console.engine.collectGarbage();
        console.deck.collect();
        console.collect();
        updateTransport();
        frame->tick();
        if (midiScan % 3 == 0) history.tick();
        updateStatus();
    }

    void updateStatus()
    {
        juce::String s;
        if (auto* d = deviceManager.getCurrentAudioDevice())
            s << d->getTypeName() << ": " << d->getName() << "   " << juce::String (d->getCurrentSampleRate() / 1000.0, 1) << " kHz, "
              << d->getCurrentBufferSizeSamples() << " samples   ";
        else
            s << "No audio device   ";
        s << console.totalChannels() << " channels in " << (int) console.sections.size() << ((int) console.sections.size() == 1 ? " section" : " sections") << "   latency "
          << console.engine.latency() << " samples   CPU " << juce::String (100.0 * deviceManager.getCpuUsage(), 1) << "%";
        if (statusNote.isNotEmpty() && juce::Time::getMillisecondCounter() < noteUntil) s << "      " << statusNote;
        status.setText (s, juce::dontSendNotification);
    }

    // a short message after the status line, for a few seconds
    juce::String statusNote;
    juce::uint32 noteUntil = 0;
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
    juce::TextButton zoomOut { "A-" }, zoomIn { "A+" };
    juce::Label zoomLabel;

    static juce::File zoomFile() { return stateFile().getSiblingFile ("zoom.txt"); }
    static float loadZoom() { const auto t = zoomFile().loadFileAsString().trim(); return t.isEmpty() ? 1.0f : t.getFloatValue(); }

    void setZoom (float z)
    {
        zoom = juce::jlimit (0.7f, 2.0f, std::round (z * 10.0f) / 10.0f);
        juce::Desktop::getInstance().setGlobalScaleFactor (zoom);
        zoomLabel.setText (juce::String (juce::roundToInt (zoom * 100.0f)) + "%", juce::dontSendNotification);
        zoomFile().getParentDirectory().createDirectory();
        zoomFile().replaceWithText (juce::String (zoom, 1));
    }

    static juce::File stateFile()
    {
        return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("uFx Audio/Modular DAW/audio-device.xml");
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

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MainComponent)
};
