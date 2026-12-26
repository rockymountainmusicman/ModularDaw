#pragma once

// TheUmbrella: the panel. How it looks is in UmbrellaLook.h; this is what it does, step by step.
//   Source   real gear on a cable or in front of up to four mics (outboard), a ring of eight spots around an amp, or a
//            plugin chain
//   Check    twelve seconds of the signal: level, delay, noise, and how far apart the mics are
//   Capture  the whole 3:10, checked again
//   X-ray    several mics, or several captures, lined up and laid over each other, and mixed into one recording
//   Edit     if you want to: EQ, a compressor and a normalizer, into a second capture, from the Train and Listen steps
//   Train    in Google Colab, with the notebook that is saved beside the recording
//   Listen   the trained .nam against the original, on playing it never heard
// A cabinet or a reverb becomes an IR instead: a sweep, no training, and the last two steps are Save and Listen.
// Templates set all of this up for a kind of gear; your own setups can be kept as templates too.
// One recording by itself goes from Capture straight to Train.
// The ring takes as many passes as there are mics to go round it: one mic moved through eight spots, or eight at once.
// It can be saved as a left and a right capture that belong together: two trainings, heard as one stereo pair.
#include "UmbrellaDetails.h"
#include "UmbrellaEditPanel.h"
#include "DarkTitle.h"

namespace umbrella
{
    class View final : public juce::Component, private juce::Timer, private juce::ChangeListener
    {
    public:
        static constexpr int kMics = 4;   // inputs in one pass

        // tracks: the console's tracks with something in their inserts, to copy a chain from
        struct Track { juce::String name; InsertRack* rack; };
        std::function<std::vector<Track>()> tracks;
        std::function<void()> stopTape;

        View (InsertHost& h, juce::AudioDeviceManager& d, DevicePass& p) : host (h), devices (d), io (p)
        {
            setLookAndFeel (&style);
            page = look::newsprint (look::kWidth, look::kHeight);

            for (size_t i = 0; i < makeB.size(); ++i)
            {
                makeB[i].setClickingTogglesState (true); makeB[i].setRadioGroupId (4); addAndMakeVisible (makeB[i]);
                makeB[i].onClick = [this, i] { if (makeB[i].getToggleState()) setMake ((Make) i); };   // the one being switched off is told too
            }
            makeB[0].setTooltip ("A NAM: amps, pedals and anything that distorts");
            makeB[1].setTooltip ("An impulse response of a speaker cabinet: 13 seconds, and no training");
            makeB[2].setTooltip ("An impulse response of a room, plate, spring or reverb unit, up to 7 seconds long");
            makeB[0].setToggleState (true, juce::dontSendNotification);
            templatesB.setTooltip ("Sets everything up for a kind of gear, or keeps your own setup");
            templatesB.onClick = [this] { templateMenu(); };
            addAndMakeVisible (templatesB);

            for (auto* b : { &outboardB, &pluginsB, &dawB }) { b->setClickingTogglesState (true); b->setRadioGroupId (1); addAndMakeVisible (*b); }
            outboardB.setTooltip (edition::plugin ? "Out of this track, through another channel or your real gear, and back into this track" : "Real gear: out of the interface, through your amp or pedal, and back in");
            if (edition::plugin) { outboardB.setButtonText ("This DAW"); dawB.setButtonText ("From files"); }
            pluginsB.setTooltip ("Plugins, NAMs and IRs, played through inside the app");
            outboardB.onClick = [this] { if (outboardB.getToggleState()) setFrom (From::outboard); };
            pluginsB.onClick = [this] { if (pluginsB.getToggleState()) setFrom (From::plugins); };
            dawB.setTooltip ("Play the signal through anything in any DAW, record it there, and bring the recording in here");
            dawB.onClick = [this] { if (dawB.getToggleState()) setFrom (From::daw); };
            signalB.setTooltip ("A 48 kHz, 24-bit mono WAV to put on a track in your DAW");
            signalB.onClick = [this] { chooseSignalCopy(); };
            addChildComponent (signalB);
            blendB.setTooltip ("Several .nam files, or several IRs, lined up and blended into one. Use your own, or ones whose license allows it.");
            blendB.onClick = [this] { chooseBlend(); };
            addChildComponent (blendB);

            sendC.onChange = [this] { if (edition::plugin) levelForSource(); changed(); };
            addChildComponent (sendC);
            sendC.setTooltip (edition::plugin ? "Where the test signal comes out: this track, or a second TheUmbrella in front of the amp, for a DAW that doesn't allow a loop" : "The output your gear is plugged into");
            for (size_t i = 0; i < (size_t) kMics; ++i)
            {
                auto& m = mics[i];
                m.name.setEditableText (true);
                m.name.addItemList ({ "Line", "SM57", "Vin Vet", "TLM102", "Tube condenser", "Ribbon", "Room" }, 1);
                m.name.setText (i == 0 ? juce::String ("Line") : "Mic " + juce::String (i + 1), juce::dontSendNotification);
                m.name.setTooltip ("What is on this input. Pick one, or type your own.");
                m.input.setTooltip (i == 0 ? "The input that brings your gear's sound back. The others are lined up with this one." : "Another mic on the same gear, recorded in the same pass");
                m.input.onChange = [this] { changed(); };
                addChildComponent (m.name); addChildComponent (m.input);
            }
            ringB.setClickingTogglesState (true);
            ringB.setTooltip ("Eight spots around the amp with the same kind of mic: all at once, or one mic moved from spot to spot");
            ringB.onClick = [this] { setRing (ringB.getToggleState(), ringMics); };
            addChildComponent (ringB);
            ringC.addItem ("One, moved to each spot", 1); ringC.addItem ("Two, moved 3 times", 2); ringC.addItem ("Four, moved once", 4); ringC.addItem ("Eight, all at once", 8);
            ringC.setSelectedId (1, juce::dontSendNotification);
            ringC.setTooltip ("How many of that same mic you have. They go into inputs next to each other, from the one above.");
            ringC.onChange = [this] { setRing (ringOn, ringC.getSelectedId()); };
            addChildComponent (ringC);
            look::onPaper (depth);
            depth.setRange (0.0, 100.0, 1.0); depth.setDoubleClickReturnValue (true, 0.0); depth.setTextValueSuffix ("%");
            depth.setTextBoxStyle (juce::Slider::TextBoxRight, false, 52, 20);
            depth.setTooltip ("Puts back the real distances between the mics. 0 is lined up and solid, 100 is as far apart as they stood.");
            depth.onValueChange = [this] { for (auto& s : settings) s.apart = depth.getValue() / 100.0; fillRows(); drawPlate(); tellFinding(); remix = io.active() ? 5 : 0; };
            addChildComponent (depth);
            for (auto* b : { &pairB, &monoB }) { b->setClickingTogglesState (true); b->setRadioGroupId (5); b->onClick = [this, b] { if (b->getToggleState()) { refresh(); remix = io.active() ? 1 : 0; } }; addChildComponent (*b); }
            pairB.setToggleState (true, juce::dontSendNotification);
            pairB.setTooltip ("Two captures that belong together, for the left and the right. The front and back mics are in both.");
            monoB.setTooltip ("All the mics in one mono capture, for one player or a pedal");
            look::onPaper (sendDb);
            sendDb.setRange (-40.0, 0.0, 0.5);
            sendDb.setValue (-20.0, juce::dontSendNotification);
            sendDb.setDoubleClickReturnValue (true, -20.0);
            sendDb.setTextValueSuffix (" dB");
            sendDb.setTextBoxStyle (juce::Slider::TextBoxRight, false, 62, 22);
            sendDb.setTooltip (edition::plugin ? "How loud the test signal is. For real gear start low and come up. For plugins on another channel, 0 dB is right." : "How loud the test signal leaves the interface. Start low and come up.");
            sendDb.onValueChange = [this] { changed(); };
            addChildComponent (sendDb);

            for (int s = 0; s < Chain::kSlots; ++s)
            {
                auto& b = slots[(size_t) s];
                b.getProperties().set ("left", true);
                b.setTooltip ("Load a VST3 plugin, NAM, IR or one of our own units. They run from top to bottom.");
                b.onClick = [this, s] { host.showMenu (chain.rackOf (s), Chain::within (s), slots[(size_t) s]); };
                addChildComponent (b);
            }
            copyB.setTooltip ("Copies a track's inserts with their settings. The track itself isn't touched.");
            copyB.onClick = [this] { copyMenu(); };
            addChildComponent (copyB);
            rights.setTooltip ("Some amp plugins don't allow captures of them to be made or shared. Check their license.");
            rights.onClick = [this] { refresh(); };
            addChildComponent (rights);

            nameE.setColour (juce::TextEditor::textColourId, look::ink);
            nameE.setFont (look::text (15.0f));
            nameE.setText ("My amp", juce::dontSendNotification);
            nameE.setIndents (8, 6);
            addAndMakeVisible (nameE);

            mainB.getProperties().set ("main", true);
            mainB.setColour (juce::TextButton::buttonColourId, look::yellow);
            mainB.onClick = [this] { mainAction(); };
            addAndMakeVisible (mainB);
            otherB.onClick = [this] { otherAction(); };
            addAndMakeVisible (otherB);

            colabB.onClick = [] { juce::URL ("https://colab.research.google.com/").launchInDefaultBrowser(); };
            filesB.onClick = [this] { if (isIr()) irFile.revealToUser(); else if (partner.folder != juce::File()) leftOf().forColab().revealToUser(); else if (package.folder.exists()) package.recording().revealToUser(); };
            for (auto* b : { &originalB, &capturedB }) { b->setClickingTogglesState (true); b->setRadioGroupId (2); }
            originalB.setToggleState (true, juce::dontSendNotification);
            originalB.onClick = [this] { io.choose (false); };
            capturedB.onClick = [this] { io.choose (true); };
            trainB.onClick = [this] { trainHere(); };
            trainB.setTooltip ("No internet and no Google account. It tells you first how long it will take.");
            for (auto* b : { &trainB, &colabB, &filesB, &originalB, &capturedB, &editB }) addChildComponent (*b);
            editB.setTooltip ("EQ, a compressor and a normalizer, into a new capture. This one stays as it is.");
            editB.onClick = [this] { openEdit(); };
            detailsB.setTooltip ("The name, maker, make and model that players and libraries show. The sound isn't touched.");
            detailsB.onClick = [this] { openDetails(); };
            addChildComponent (detailsB); addChildComponent (sheet);
            addChildComponent (editPlate); addChildComponent (editControls);
            editPlate.changed = [this] { setEdit (editPlate.settings()); };
            editControls.changed = [this] { setEdit (editControls.settings()); };
            editPlate.original.onClick = editPlate.changedB.onClick = [this] { io.choose (editPlate.hearsEdit()); };
            editPlate.listen.onClick = [this] { if (io.active()) { io.stop(); refresh(); } else playEdit (0.0); };

            addChildComponent (plate);
            plate.before.onClick = plate.after.onClick = [this] { io.choose (plate.lined()); drawPlate(); };
            plate.trim.onClick = [this] { drawPlate(); tellFinding(); remix = io.active() ? 1 : 0; };
            plate.listen.setTooltip ("Plays ten seconds of the mix. Switch between the two while it plays.");
            plate.listen.onClick = [this] { if (io.active()) { io.stop(); refresh(); } else playMix (0.0); };
            for (size_t i = 0; i < rows.size(); ++i)
            {
                rows[i].changed = [this, i]
                {
                    if (i >= settings.size()) return;
                    settings[i] = rows[i].setting();
                    fillRows(); drawPlate(); tellFinding();
                    remix = io.active() ? 5 : 0;   // a third of a second after the last touch
                };
                addChildComponent (rows[i]);
            }

            guitarC.addItem ("Test passage", kPassage);
            const char* group = guitar::pickups().front().group;
            guitarC.addSeparator();
            for (size_t i = 0; i < guitar::pickups().size(); ++i)
            {
                const auto& p = guitar::pickups()[i];
                if (juce::String (p.group) != group) { guitarC.addSeparator(); group = p.group; }
                guitarC.addItem (guitarName (i), kPickup + (int) i);
            }
            guitarC.addSeparator();
            guitarC.addItem ("Your own recording...", kOwn);
            guitarC.setSelectedId (kPassage, juce::dontSendNotification);
            guitarC.setTooltip ("What plays: a guitar with these pickups, or a dry recording of yours");
            guitarC.onChange = [this] { pickGuitar(); };
            addChildComponent (guitarC);

            setFrom (From::outboard);
            setSize (look::kWidth, look::kHeight);
            startTimerHz (15);
            devices.addChangeListener (this);
            if (TestSignal::file().existsAsFile()) loadSignal();
            refresh();
        }

        ~View() override
        {
            stopTimer();
            devices.removeChangeListener (this);
            cancel = true; ++mixing;
            if (trainer != nullptr) trainer->stop();
            io.stop();
            worker.removeAllJobs (true, 60000);
            for (int s = 0; s < Chain::kSlots; s += InsertRack::kSlots) host.forget (chain.rackOf (s));   // their windows go before the plugins do
            setLookAndFeel (nullptr);
        }

        // the window was closed: nothing may go on sounding
        void leave() { ++mixing; if (busy != Busy::no && busy != Busy::training) stopEverything(); io.stop(); refresh(); }

        // ---- for the app's own checks (and a session of the panel without a mouse) ----
        Chain& pluginChain() { return chain; }
        void setFrom (From f)
        {
            from = f;
            if (f == From::daw && kept.empty()) { ringMics = 1; ringC.setSelectedId (1, juce::dontSendNotification); }   // one recording for each spot
            (f == From::outboard ? outboardB : f == From::daw ? dawB : pluginsB).setToggleState (true, juce::dontSendNotification);
            changed();
            resized();
            repaint();
        }

        // puts something on input `mic` (0 to 3), as the combo boxes do; input -1 is off
        void setMic (int mic, const juce::String& name, int input)
        {
            auto& m = mics[(size_t) mic];
            m.name.setText (name, juce::dontSendNotification);
            m.input.setSelectedId (input < 0 ? kOff : input + 1, juce::sendNotificationSync);
        }
        const XRay* xray() const { return ray.get(); }
        const juce::String& words() const { return message; }
        const juce::File& irSaved() const { return irFile; }
        const Mono* sweepNow() const { return sweep.get(); }

        // eight spots around the amp, with `count` (1, 2, 4 or 8) of the same mic going round them
        void setRing (bool on, int count)
        {
            if (busy != Busy::no || step > Step::capture || ! kept.empty()) { ringB.setToggleState (ringOn, juce::dontSendNotification); ringC.setSelectedId (ringMics, juce::dontSendNotification); return; }
            if (on && ! ringOn && mics[0].name.getText() == "Line") mics[0].name.setText ("SM57", juce::dontSendNotification);
            ringOn = on; ringMics = count;
            ringB.setToggleState (on, juce::dontSendNotification); ringC.setSelectedId (count, juce::dontSendNotification);
            hint.clear();
            changed(); resized(); repaint();
        }
        const Edited* editedNow() const { return edited.get(); }
        void setEdit (const EditSettings& s)
        {
            if (step != Step::edit || busy != Busy::no) return;
            edits = s;
            editPlate.set (s); editControls.set (s);
            redo = 3;
            refresh();
        }
        void setDepth (double percent) { depth.setValue (percent, juce::sendNotificationSync); }

        // the guitar to listen with: kPassage, kPickup + an index of guitar::pickups(), or kOwn, which asks for a file
        static constexpr int kPassage = 1, kOwn = 2, kPickup = 100;
        void setGuitar (int id) { guitarC.setSelectedId (id, juce::sendNotificationSync); }
        void useOwnGuitar (const juce::File& f)
        {
            later (Busy::scoring, "Reading " + f.getFileName() + "...", [this, f]
            {
                juce::String problem;
                auto v = std::make_shared<const Mono> (guitar::own (f, problem));
                return [this, f, v, problem]
                {
                    busy = Busy::no;
                    if (problem.isNotEmpty()) { guitarC.setSelectedId (guitarNow, juce::dontSendNotification); fail (problem); return; }
                    dry = v; guitarNow = kOwn; ownName = f.getFileNameWithoutExtension();
                    listenAgain();
                };
            });
        }

        enum class Make { nam, cabinet, space };
        void setMake (Make m)
        {
            if (busy != Busy::no || step > Step::capture) { makeB[(size_t) make].setToggleState (true, juce::dontSendNotification); return; }
            if (m != make)
            {
                clearLayers(); hint.clear();   // what was captured with another signal can't lie over this
                make = m;
                sweep = isIr() ? std::make_shared<const Mono> (ir::sweep (m == Make::space)) : nullptr;
                sweepWhole = isIr() ? std::make_shared<const Mono> (ir::whole (*sweep)) : nullptr;
            }
            makeB[(size_t) m].setToggleState (true, juce::dontSendNotification);
            step = Step::source;
            changed(); repaint();
        }

        // ---- templates ----
        static juce::File templatesFolder() { return edition::documentsFor ("TheUmbrella templates"); }

        // the ones that come with it
        static std::vector<std::unique_ptr<juce::XmlElement>> templates()
        {
            struct T { const char* name; int make; bool outboard; double send; std::vector<const char*> mics; const char* hint; bool ring = false, daw = false; };
            const std::vector<const char*> four { "SM57", "Vin Vet", "TLM102", "Tube condenser" };
            const std::vector<T> all {
                { "Amp into a load box", 0, true, -20, { "Line" }, "Output to the amp's input, amp to the load box, its line out to your input. A tube amp must always have a load or a speaker." },
                { "Amp and cabinet, one mic", 0, true, -20, { "SM57" }, "Output to the amp's input, a mic on its speaker. The NAM will be the amp and the cabinet together." },
                { "Amp and cabinet, four mics", 0, true, -20, four, "Output to the amp's input, four mics on its speaker. They are lined up for you after the check." },
                { "Amp in a ring of eight mics", 0, true, -20, { "SM57" }, "Output to the amp's input. Keep the mic at the same height and distance at every spot, pointing at the amp.", true },
                { "Pedal or preamp", 0, true, -20, { "Line" }, "Output to the pedal's input, and its output to your input. A reamp box helps if it sounds thin or too bright." },
                { "Plugin chain", 0, false, 0, {}, edition::umbrella ? "Load the plugins above. Turn off reverb, delay and modulation." : "Load the plugins above, or copy them from a track. Turn off reverb, delay and modulation." },
                { "A rig in any DAW", 0, false, 0, {}, "Leave reverb, delay and modulation off on the track.", false, true },
                { "Cabinet, one mic", 1, true, -20, { "SM57" }, "Output to a clean power amp, that to the cabinet, a mic on the speaker. Keep it clean and not too loud." },
                { "Cabinet, four mics", 1, true, -20, four, "Output to a clean power amp, that to the cabinet, four mics on the speaker. Each gets its own IR, and so does the mix." },
                { "Cabinet in a ring of eight mics", 1, true, -20, { "SM57" }, "Output to a clean power amp, that to the cabinet. Keep the mic at the same height and distance at every spot.", true },
                { "Cabinet or EQ plugin", 1, false, 0, {}, "Load a cabinet or an EQ. Leave out amps and drives: an IR can't hold distortion." },
                { "Cabinet or EQ in any DAW", 1, false, 0, {}, "Only the cabinet or EQ on the track, no amp or drive.", false, true },
                { "Reverb unit, plate or spring", 2, true, -20, { "Line" }, "Output to the unit's input, its output to your input. Set the unit fully wet." },
                { "Room", 2, true, -20, { "TLM102" }, "Output to a speaker in the room, a mic where you would listen. Keep still and quiet while it plays." },
                { "Reverb plugin", 2, false, 0, {}, "Load a reverb, fully wet, with its modulation off." },
                { "Reverb in any DAW", 2, false, 0, {}, "Only the reverb on the track, fully wet, modulation off.", false, true } };
            std::vector<std::unique_ptr<juce::XmlElement>> v;
            for (auto t : all)
            {
                if (edition::plugin && t.daw)   // here it is a loop between two channels, not files
                {
                    t.outboard = true; t.daw = false; t.send = 0; t.mics = { "Line" };
                    t.hint = t.make == 0 ? "This track's output to a bus, that bus into the amp's channel, and that channel's output to this track's input."
                                         : "This track's output to a bus, that bus into the other channel, and that channel's output to this track's input.";
                }
                auto x = std::make_unique<juce::XmlElement> ("UmbrellaTemplate");
                x->setAttribute ("name", edition::plugin ? juce::String (t.name).replace ("in any DAW", "on another channel") : juce::String (t.name)); x->setAttribute ("make", t.make); x->setAttribute ("outboard", t.outboard);
                x->setAttribute ("sendDb", t.send); x->setAttribute ("hint", t.hint); if (t.ring) x->setAttribute ("ring", 1); if (t.daw) x->setAttribute ("daw", 1);
                for (size_t i = 0; i < t.mics.size(); ++i) { auto* m = x->createNewChildElement ("Mic"); m->setAttribute ("name", t.mics[i]); m->setAttribute ("index", (int) i); }
                v.push_back (std::move (x));
            }
            return v;
        }

        void applyTemplate (const juce::XmlElement& x)
        {
            if (busy != Busy::no || step > Step::capture || (ringOn && ! kept.empty())) return;
            setMake ((Make) juce::jlimit (0, 2, x.getIntAttribute ("make")));
            const bool out = x.getBoolAttribute ("outboard", true);
            juce::StringArray problems;
            const int around = out || x.getBoolAttribute ("daw") ? x.getIntAttribute ("ring") : 0;   // how many mics go round it; 0 is no ring
            if (around > 0) clearLayers();
            if (kept.empty()) setRing (around > 0, around == 2 || around == 4 || around == 8 ? around : 1);
            if (out)
            {
                sendDb.setValue (x.getDoubleAttribute ("sendDb", -20.0), juce::dontSendNotification);
                for (int i = 0; i < sendC.getNumItems(); ++i) if (sendC.getItemText (i) == x.getStringAttribute ("send")) sendC.setSelectedItemIndex (i, juce::dontSendNotification);
                const int inputs = mics[0].input.getNumItems() - 1;   // one is "Off"
                for (auto& m : mics) m.input.setSelectedId (kOff, juce::dontSendNotification);
                size_t i = 0; int missing = 0;
                for (auto* m : x.getChildWithTagNameIterator ("Mic"))
                {
                    if (i == mics.size()) break;
                    auto& to = mics[i++];
                    to.name.setText (m->getStringAttribute ("name"), juce::dontSendNotification);
                    int id = m->getIntAttribute ("index") + 1;
                    for (int k = 0; k < to.input.getNumItems(); ++k) if (to.input.getItemText (k) == m->getStringAttribute ("input")) id = to.input.getItemId (k);
                    if (id <= inputs) to.input.setSelectedId (id, juce::dontSendNotification); else ++missing;
                }
                if (missing > 0 && inputs > 0) problems.add ("There aren't enough inputs for " + juce::String (missing) + " of the mics. Capture these first, then use Add a layer for the others.");
            }
            else if (auto* c = x.getChildByName ("Chain"))
            {
                for (int s = 0; s < Chain::kSlots; ++s)
                {
                    if (chain.unit (s) != nullptr) host.setUnit (chain.rackOf (s), Chain::within (s), nullptr);
                    for (auto* u : c->getChildIterator()) if (u->getIntAttribute ("slot", -1) == s)
                        if (const auto e = host.restoreUnit (chain.rackOf (s), Chain::within (s), *u, {}); e.isNotEmpty()) problems.add (e);
                }
                chain.collect();
            }
            hint = x.getStringAttribute ("hint");
            setFrom (out ? From::outboard : x.getBoolAttribute ("daw") ? From::daw : From::plugins);
            if (! problems.isEmpty()) fail (problems.joinIntoString (" "));
        }

        // the setup as it stands, under the capture's name
        std::unique_ptr<juce::XmlElement> currentSetup() const
        {
            auto x = std::make_unique<juce::XmlElement> ("UmbrellaTemplate");
            x->setAttribute ("name", nameE.getText()); x->setAttribute ("make", (int) make); x->setAttribute ("outboard", from == From::outboard);
            x->setAttribute ("sendDb", sendDb.getValue()); x->setAttribute ("send", sendC.getText()); x->setAttribute ("hint", hint); if (ringOn) x->setAttribute ("ring", ringMics); if (from == From::daw) x->setAttribute ("daw", 1);
            for (auto i : micsOn())
            {
                auto* m = x->createNewChildElement ("Mic");
                m->setAttribute ("name", mics[i].name.getText()); m->setAttribute ("input", mics[i].input.getText()); m->setAttribute ("index", inputOf (i));
            }
            if (from == From::plugins)
            {
                auto* c = x->createNewChildElement ("Chain");
                for (int s = 0; s < Chain::kSlots; ++s) if (auto u = chain.unit (s)) { auto e = host.saveUnit (*u, {}); e->setAttribute ("slot", s); c->addChildElement (e.release()); }
            }
            return x;
        }
        bool saveTemplate()
        {
            auto name = juce::File::createLegalFileName (nameE.getText()).trim();
            if (name.isEmpty()) name = "My setup";
            return templatesFolder().createDirectory() && currentSetup()->writeTo (templatesFolder().getNonexistentChildFile (name, ".xml", true));
        }

        // an earlier capture, on Train, or on Listen once its .nam is there
        void openPackage (const Package& p)
        {
            later (Busy::loading, "Opening " + p.name() + "...", [this, p]
            {
                double rate = 0;
                auto r = std::make_shared<const Mono> (readWav (p.recording(), rate));
                const auto bands = bandsOf (*r, at (12), at (50));
                return [this, p, r, rate, bands, other = p.partner()]
                {
                    if (std::abs (rate - kRate) > 0.01 || r->size() != (size_t) kSignalLength) { fail ("That capture's recording is damaged."); return; }
                    busy = Busy::no; package = p; partner = other; recording = r; result = side = {}; makeB[0].setToggleState (true, juce::dontSendNotification); make = Make::nam; nameE.setText (other.folder == juce::File() ? p.name() : p.name().dropLastCharacters (2), juce::dontSendNotification); report = {}; clearLayers(); report.bands = bands; step = Step::train;
                    if (p.model().existsAsFile()) loadModel (p.model()); else refresh();
                };
            });
        }

        // an earlier capture (or one of its mics), or a trained .nam, laid over what is on the X-ray already
        void addRecording (const juce::String& name, const juce::File& wav)
        {
            later (Busy::loading, "Putting " + name + " on the X-ray...", [this, name, wav]
            {
                double rate = 0;
                auto l = std::make_shared<Layer>();
                l->name = name; l->audio = readWav (wav, rate);
                if (std::abs (rate - kRate) > 0.01 || l->audio.size() != (size_t) kSignalLength) l = nullptr;
                return addLater (l, "That recording is damaged.");
            });
        }
        void addNam (const juce::File& f)
        {
            later (Busy::downloading, "Playing the test signal through " + f.getFileNameWithoutExtension() + "...", [this, f]
            {
                juce::String problem;
                std::shared_ptr<Layer> l;
                if (auto m = openNam (f, problem))
                {
                    auto y = through (*m, *signal, [this] (double p) { progress = p; return ! cancel.load(); });
                    if (y.empty()) problem = "Stopped.";
                    else
                    {
                        y.resize (y.size() + at (1.5), 0.0f);
                        auto r = analyse (*signal, y, From::plugins);
                        if (r.aligned.empty()) problem = "That .nam changes the test signal too much to line it up.";
                        else { l = std::make_shared<Layer>(); l->name = f.getFileNameWithoutExtension(); l->audio = std::move (r.aligned); }
                    }
                }
                return addLater (l, problem);
            });
        }

        void paint (juce::Graphics& g) override
        {
            g.drawImageAt (page, 0, 0);
            paintHead (g);
            // the page's columns
            g.setColour (look::rule);
            const auto b = body();
            for (int x : { left().getRight() + 13, right().getX() - 14 }) g.fillRect (x, b.getY(), 1, b.getHeight());
            paintLeft (g);
            if (! plate.isVisible() && ! editPlate.isVisible())
            {
                auto m = middle();
                const auto caption = m.removeFromBottom (24);
                const bool rug = onRing() && step <= Step::capture;
                if (rug) look::rug (g, m.toFloat(), spots()); else look::engraving (g, m.toFloat(), report.bands);
                g.setColour (look::ink); g.setFont (look::text (14.0f));
                g.drawText (rug ? juce::String (ringPass() * ringMics >= ring::kSpots ? "All eight spots are in." : from == From::daw ? juce::String ("Seen from above. Your recordings fill the spots in order, from 1.") : "Seen from above. Yellow: where " + juce::String (ringMics == 1 ? "the mic goes" : "the mics go") + " now.") : report.bands != Bands {} ? "What comes back, by frequency (Hz). Yellower is stronger." : "The canopy lights up with what comes back.", caption, juce::Justification::centred);
            }
            paintRight (g);
            paintFoot (g);
        }

        void resized() override
        {
            auto l = left();
            templatesB.setBounds (l.removeFromTop (28).removeFromRight (104).withHeight (26));
            l.removeFromTop (6);
            {
                auto row = l.removeFromTop (28);
                makeB[0].setBounds (row.removeFromLeft (64)); row.removeFromLeft (6);
                makeB[1].setBounds (row.removeFromLeft (row.getWidth() / 2 - 3)); row.removeFromLeft (6); makeB[2].setBounds (row);
                l.removeFromTop (6);
            }
            const bool out = from == From::outboard, daw = from == From::daw, plug = from == From::plugins;
            auto pick = l.removeFromTop (28);
            outboardB.setBounds (pick.removeFromLeft (pick.getWidth() / 3 - 6)); pick.removeFromLeft (6);
            pluginsB.setBounds (pick.removeFromLeft (pick.getWidth() / 2 - 3)); pick.removeFromLeft (6);
            dawB.setBounds (pick);
            l.removeFromTop (8);
            for (auto* x : std::initializer_list<juce::Component*> { &sendC, &sendDb }) x->setVisible (out);
            for (auto& m : mics) { m.name.setVisible (out); m.input.setVisible (out); }
            signalB.setVisible (daw); blendB.setVisible (daw && ! ringOn); ringB.setVisible (out || daw); ringC.setVisible (out && ringOn);
            for (auto& b : slots) b.setVisible (plug);
            copyB.setVisible (plug && ! edition::umbrella); rights.setVisible (plug);
            if (out)
            {
                l.removeFromTop (18); sendC.setBounds (l.removeFromTop (28)); l.removeFromTop (6);
                l.removeFromTop (18); sendDb.setBounds (l.removeFromTop (24)); l.removeFromTop (6);
                l.removeFromTop (18);
                ringB.setBounds (l.withHeight (21).removeFromRight (108).translated (0, -22));
                for (size_t i = 0; i < mics.size(); ++i)
                {
                    auto& m = mics[i];
                    if (ringOn && i > 0) { m.name.setVisible (false); m.input.setVisible (false); continue; }
                    auto r = l.removeFromTop (27); l.removeFromTop (4);
                    m.disc = r.removeFromLeft (26).withSizeKeepingCentre (19, 19).translated (-3, 0);
                    m.input.setBounds (r.removeFromRight (108)); m.name.setBounds (ringOn ? r.withTrimmedRight (5).withLeft (left().getX()) : r.withTrimmedRight (5));
                }
                if (ringOn) { l.removeFromTop (20); ringC.setBounds (l.removeFromTop (28)); l.removeFromTop (6); }
            }
            else if (daw)
            {
                l.removeFromTop (4);
                signalB.setBounds (l.removeFromTop (30)); l.removeFromTop (12);
                dawSteps = l.removeFromTop (178); l.removeFromTop (4);
                ringB.setBounds (l.removeFromTop (26).removeFromLeft (108)); l.removeFromTop (4);
                blendB.setBounds (l.removeFromTop (30));
            }
            else
            {
                for (auto& b : slots) { b.setBounds (l.removeFromTop (27)); l.removeFromTop (4); }
                l.removeFromTop (4);
                if (! edition::umbrella) { copyB.setBounds (l.removeFromTop (28)); l.removeFromTop (6); }
                rights.setBounds (l.removeFromTop (24).translated (-3, 0));
            }
            l.removeFromTop (6);
            nameLabel = l.removeFromTop (19);
            nameE.setBounds (l.removeFromTop (32));
            l.removeFromTop (8);
            hintArea = l;

            plate.setBounds (middle());
            editPlate.setBounds (middle());
            editControls.setBounds (right().withTrimmedTop (34));
            auto rr = right(); rr.removeFromTop (32);
            placeGuitar();
            const bool tight = ringOn || kept.size() > 6;
            for (auto& row : rows) { row.setCompact (tight); row.setBounds (rr.removeFromTop (tight ? 46 : 71)); }
            {
                auto b = right().removeFromBottom (72);
                depth.setBounds (b.removeFromTop (24).withTrimmedLeft (46)); b.removeFromTop (10);
                auto two = b.removeFromTop (30); pairB.setBounds (two.removeFromLeft (two.getWidth() / 2).withTrimmedRight (4)); monoB.setBounds (two.withTrimmedLeft (4));
            }

            auto r = right();
            auto buttons = r.removeFromBottom (80);
            trainB.setBounds (buttons.withY (buttons.getY() - 44).withHeight (36));
            colabB.setBounds (buttons.removeFromTop (36)); buttons.removeFromTop (8); filesB.setBounds (buttons.removeFromTop (36));
            {
                auto b = filesB.getBounds();
                editB.setBounds (b.removeFromLeft (72)); b.removeFromLeft (6); detailsB.setBounds (b.removeFromLeft (86)); b.removeFromLeft (6);
                if (! isIr()) filesB.setBounds (b);
            }
            sheet.setBounds (getLocalBounds());
            auto ab = colabB.getBounds();
            originalB.setBounds (ab.removeFromLeft (ab.getWidth() / 2).withTrimmedRight (4)); capturedB.setBounds (ab.withTrimmedLeft (4));

            auto f = foot().reduced (18, 0);
            mainB.setBounds (f.removeFromLeft (190).withSizeKeepingCentre (190, 48));
            markArea = f.removeFromRight (112);
            f.removeFromRight (18);
            otherB.setBounds (f.removeFromRight (172).withSizeKeepingCentre (172, 36));
            footText = f.reduced (18, 14);
        }

    private:
        enum class Step { source, check, capture, xray, edit, train, listen };
        enum class Busy { no, loading, downloading, checking, capturing, analysing, scoring, training };

        InsertHost& host;
        juce::AudioDeviceManager& devices;
        DevicePass& io;
        look::Style style;
        juce::Image page;
        Chain chain;
        juce::TooltipWindow tips { this, 600 };

        From from = From::outboard;
        Make make = Make::nam;
        std::shared_ptr<const Mono> sweep, sweepWhole;   // what an IR is captured with, and the same as the X-ray counts time
        juce::File irFile;                     // the one just saved
        std::shared_ptr<const Mono> dry;       // the guitar that plays; null: the test signal's own last passage
        int guitarNow = kPassage;
        juce::String ownName;
        Score passage, passageSide;            // the trained .nam on that passage, to go back to
        juce::String hint;                     // what the template says about the cables
        Step step = Step::source;
        Busy busy = Busy::no;
        std::shared_ptr<const Mono> signal;    // NAM's test signal, once it is here
        Report report;                         // of the last check or capture
        Package package, partner;              // partner: the other side of a pair
        const Package& leftOf() const { return package.isRight() ? partner : package; }
        const Package& rightOf() const { return package.isRight() ? package : partner; }
        std::shared_ptr<const Mono> recording; // the capture's, for scoring the .nam
        Score result, side;                    // the capture against the original, and the right side of it for a pair
        juce::String message;                  // the line at the bottom, and whether it is bad news
        bool bad = false;

        // the layers: `kept` from finished passes and earlier captures, then the ones of the pass that was just checked
        Layers kept;
        std::shared_ptr<const XRay> ray, keptRay;
        std::vector<LayerSetting> settings;
        std::vector<std::pair<juce::String, Report>> takes;   // each mic's own checks, when there is more than one
        int remix = 0;                         // timer ticks until the playing mix follows the sliders
        std::atomic<int> mixing { 0 };         // the newest mix asked for

        juce::ThreadPool worker { 1 };
        std::atomic<bool> cancel { false };
        std::atomic<double> progress { 0.0 };
        size_t lastPosition = 0;
        int stalled = 0, dropouts = 0;
        juce::String deviceNow, chainNow;
        float returnDb = -100.0f;

        std::array<juce::TextButton, 3> makeB { juce::TextButton ("NAM"), juce::TextButton ("Cabinet IR"), juce::TextButton ("Reverb IR") };
        juce::TextButton templatesB { "Templates..." };
        juce::TextButton outboardB { "Outboard" }, pluginsB { "Plugin chain" }, dawB { "From a DAW" }, signalB { "Save the signal..." }, blendB { "Blend NAMs or IRs..." }, copyB { "Copy from a track..." }, mainB, otherB,
                         trainB { "Train on this computer..." }, colabB { "Open Google Colab" }, filesB { "Show the files" }, editB { "Edit..." }, detailsB { "Details..." }, originalB { "Original" }, capturedB { "Capture" };
        std::array<juce::TextButton, Chain::kSlots> slots;
        struct Mic { juce::ComboBox name, input; juce::Rectangle<int> disc; };
        static constexpr int kOff = 1000;      // the "Off" item's id
        std::array<Mic, kMics> mics;
        juce::ComboBox sendC;

        // the ring: how many mics go round it, and whether the interface has run on since the first of them
        bool ringOn = false;
        int ringMics = 1, ringDelay = 0, ringDropouts = 0;
        bool sameStream = false;
        juce::TextButton ringB { "Ring of eight" }, pairB { "Left and right" }, monoB { "One, in mono" };
        juce::ComboBox ringC;
        juce::Slider depth { juce::Slider::LinearHorizontal, juce::Slider::TextBoxRight };
        bool onRing() const { return ringOn && from != From::plugins; }
        int ringPass() const { return (int) kept.size() / ringMics; }
        bool wantsPair() const { return ringOn && pairB.getToggleState(); }
        std::array<look::Spot, ring::kSpots> spots() const
        {
            std::array<look::Spot, ring::kSpots> v; v.fill (look::Spot::later);
            if (from == From::daw) v.fill (look::Spot::now);
            else if (ringPass() * ringMics < ring::kSpots) for (int m = 0; m < ringMics; ++m) v[(size_t) ring::spotOf (m, ringPass(), ringMics)] = look::Spot::now;
            for (auto& l : kept) if (l->spot >= 0) v[(size_t) l->spot] = look::Spot::done;
            return v;
        }
        // "1 and 5" of the pass that is next, or was last
        juce::String spotNumbers (int pass) const
        {
            juce::StringArray v; for (int m = 0; m < ringMics; ++m) v.add (juce::String (ring::spotOf (m, pass, ringMics) + 1));
            const auto last = v[v.size() - 1]; v.remove (v.size() - 1);
            return v.isEmpty() ? last : v.joinIntoString (", ") + " and " + last;
        }
        // the interface was opened again or set differently: its delay may not be what it was, so distances can't be read across it
        void changeListenerCallback (juce::ChangeBroadcaster*) override { sameStream = false; }

        // what the next pass records: a name, an input, and a place on the ring
        struct In { juce::String name; int input = 0, spot = -1; };
        std::vector<In> wanted() const
        {
            std::vector<In> v;
            if (onRing())
            {
                if (inputOf (0) >= 0 && ringPass() * ringMics < ring::kSpots)
                    for (int m = 0; m < ringMics; ++m) { const int s = ring::spotOf (m, ringPass(), ringMics); v.push_back ({ ring::names[(size_t) s], inputOf (0) + m, s }); }
                return v;
            }
            for (auto i : micsOn()) if (kept.size() + v.size() < (size_t) kMaxLayers)
            { const auto n = mics[i].name.getText().trim(); v.push_back ({ n.isEmpty() ? "Mic " + juce::String (i + 1) : n, inputOf (i), -1 }); }
            return v;
        }
        int inputsOn() const { return std::max (0, mics[0].input.getNumItems() - 1); }   // one is "Off"
        bool enoughInputs() const { return ! onRing() || inputOf (0) + ringMics <= inputsOn(); }
        look::Plate plate;
        juce::ComboBox guitarC;

        // the Edit step: the capture as it was made (both sides of a pair), the settings, and what comes out of them
        look::DetailsSheet sheet;
        look::EditPlate editPlate;
        look::EditControls editControls;
        EditSettings edits;
        std::shared_ptr<const std::vector<Mono>> unedited;
        std::shared_ptr<const Edited> edited;
        int redo = 0;                          // timer ticks until it is worked out again
        std::array<look::LayerRow, kMaxLayers> rows;
        juce::Slider sendDb { juce::Slider::LinearHorizontal, juce::Slider::TextBoxRight };
        juce::ToggleButton rights { "Its license lets me capture it" };
        juce::TextEditor nameE;
        std::unique_ptr<juce::FileChooser> chooser;
        juce::Rectangle<int> dawSteps, nameLabel, hintArea, footText, markArea;

        // ---- layout ----
        juce::Rectangle<int> body() const { return getLocalBounds().withTrimmedTop (look::kHead + 18).withTrimmedBottom (look::kFoot + 32).reduced (look::kMargin, 0); }
        juce::Rectangle<int> left() const { return body().withWidth (look::kLeft); }
        juce::Rectangle<int> right() const { return body().withLeft (body().getRight() - look::kRight); }
        juce::Rectangle<int> middle() const { return body().withTrimmedLeft (look::kLeft + 26).withTrimmedRight (look::kRight + 27); }
        juce::Rectangle<int> foot() const { return getLocalBounds().removeFromBottom (look::kFoot + 18).withTrimmedBottom (18).reduced (look::kMargin, 0); }

        // ---- drawing ----
        void paintHead (juce::Graphics& g)
        {
            auto r = getLocalBounds().removeFromTop (look::kHead).reduced (look::kMargin, 0);
            look::doubleRule (g, (float) r.getX(), (float) r.getBottom() - 8, (float) r.getWidth());
            r.removeFromBottom (8);
            g.setColour (look::ink); g.setFont (look::title (46.0f));
            g.drawText ("TheUmbrella", r.translated (-2, 2), juce::Justification::centredLeft);
            const char* names[] { "Source", "Check", "Capture", "X-ray", "Edit", isIr() ? "Save" : "Train", "Listen" };
            constexpr int n = 7, w = 106;
            auto s = r.removeFromRight (n * w).withSizeKeepingCentre (n * w, 34).translated (0, 3);
            for (int i = 0; i < n; ++i)
            {
                auto b = s.removeFromLeft (w);
                const bool on = i == (int) step, passed = i < (int) step;
                if (on) { g.setColour (look::green); g.fillRect (b); g.setColour (look::sheet); g.drawRect (b.reduced (3), 1); }
                else if (i > 0 && i != (int) step + 1) { g.setColour (look::rule); g.fillRect (b.getX(), b.getY() + 8, 1, b.getHeight() - 16); }
                g.setColour (on ? look::sheet : passed ? look::ink : look::soft); g.setFont (look::text (15.5f, on || passed));
                auto mark = b.removeFromLeft (32).withTrimmedLeft (10);
                if (passed)
                {
                    juce::Path tick; const auto m = mark.toFloat().getCentre();
                    tick.startNewSubPath (m.x - 5, m.y); tick.lineTo (m.x - 1.5f, m.y + 4); tick.lineTo (m.x + 5, m.y - 4);
                    g.strokePath (tick, juce::PathStrokeType (2.2f));
                }
                else g.drawText (juce::String (i + 1), mark, juce::Justification::centred);
                g.drawText (names[i], b.withTrimmedLeft (5), juce::Justification::centredLeft);
            }
        }

        static void heading (juce::Graphics& g, juce::Rectangle<int> r, const juce::String& s)
        {
            g.setColour (look::ink); g.setFont (look::title (25.0f));
            g.drawText (s, r.removeFromTop (26), juce::Justification::centredLeft);
        }

        static void paragraph (juce::Graphics& g, juce::Rectangle<int> r, const juce::String& s, juce::Colour c = look::soft, float size = 14.0f)
        {
            juce::AttributedString a; a.append (s, look::text (size), c); a.setLineSpacing (2.0f);
            a.draw (g, r.toFloat());
        }

        void paintLeft (juce::Graphics& g)
        {
            heading (g, left(), "Source");
            auto label = [&] (juce::Rectangle<int> under, const juce::String& t) { g.setColour (look::soft); g.setFont (look::text (13.5f)); g.drawText (t, under.translated (0, -18).withHeight (17), juce::Justification::centredLeft); };
            if (from == From::outboard)
            {
                label (sendC.getBounds(), edition::plugin ? "Send the signal from" : "Send to your gear"); label (sendDb.getBounds(), "Send level");
                label (left().withY (mics[0].name.getY()), ringOn ? "The mic, and its first input" : "What comes back");
                if (ringOn) label (ringC.getBounds(), "How many of it do you have?");
                else for (size_t i = 0; i < mics.size(); ++i) { const bool open = step <= Step::capture && kept.size() + i < (size_t) kMaxLayers; look::disc (g, mics[i].disc.toFloat(), open ? kept.size() + i : i, open && inputOf (i) >= 0); }
            }
            if (from == From::daw)
                paragraph (g, dawSteps, juce::String ("1. Put the signal on a track in a 48 kHz session, at 0 dB, with no fades.\n"
                                                      "2. Run it through your plugins, or out to your amp and back.\n"
                                                      "3. Bounce or record all of it, plus a second, with no limiter, normalizing or fades.\n")
                                                      + (ringOn ? "4. One recording for each spot, all from the same start. Name them 1 to 8, then bring them in together." : "4. Bring it in here. Several mics can come in together, if they all start at the same point."), look::soft, 13.5f);
            g.setColour (look::soft); g.setFont (look::text (13.5f));
            g.drawText ("Capture name", nameLabel, juce::Justification::centredLeft);
            if (offRate()) paragraph (g, hintArea, rateWords(), look::red, 13.5f);
            else if (! edition::plugin && from == From::outboard && sendC.getSelectedItemIndex() >= 0 && sendC.getSelectedItemIndex() < 2)
                paragraph (g, hintArea, "This output is usually your speakers. Turn them down, or pick another output.", look::red, 13.5f);
            else paragraph (g, hintArea, hint.isNotEmpty() ? hint : make == Make::nam ? juce::String ("Turn off reverb, delay and modulation before you capture.")
                                       : make == Make::cabinet ? juce::String ("Keep it clean: an IR holds the tone of a speaker, not distortion.") : juce::String ("Set the reverb fully wet, with its modulation off."), look::soft, 13.5f);
        }

        // "SM57  -6.9 dB" and what there is to say about it
        void entry (juce::Graphics& g, juce::Rectangle<int>& r, const juce::String& name, const juce::String& value, const juce::String& words, bool problem, int disc = -1)
        {
            g.setColour (look::rule); g.fillRect (r.removeFromTop (1)); r.removeFromTop (8);
            auto top = r.removeFromTop (20);
            if (disc >= 0) { look::disc (g, top.removeFromLeft (19).toFloat().withSizeKeepingCentre (19, 19), (size_t) disc, true); top.removeFromLeft (7); }
            g.setFont (look::text (15.0f, true));
            g.setColour (look::ink); g.drawText (name, top, juce::Justification::centredLeft);
            g.setColour (problem ? look::red : look::green); g.drawText (value, top, juce::Justification::centredRight);
            juce::AttributedString a; a.append (words, look::text (13.5f), problem ? look::red : look::soft);
            juce::TextLayout t; t.createLayout (a, (float) r.getWidth());
            if (words.isNotEmpty()) t.draw (g, r.removeFromTop ((int) std::ceil (t.getHeight()) + 4).toFloat()); r.removeFromTop (8);
        }

        void paintRight (juce::Graphics& g)
        {
            auto r = right();
            if (step == Step::xray)
            {
                heading (g, r, kept.size() == 1 ? "One layer" : "The layers");
                if (ringOn) { g.setColour (look::soft); g.setFont (look::text (13.5f)); g.drawText ("Depth", depth.getBounds().withX (right().getX()).withWidth (46), juce::Justification::centredLeft); }
                return;
            }
            if (step == Step::edit) { heading (g, r, "Edit"); return; }
            if (step == Step::train)
            {
                heading (g, r, "Train it"); r.removeFromTop (34);
                if (partner.folder != juce::File())
                {
                    paragraph (g, r.withTrimmedBottom (132), "The left and the right are saved. This computer can train them, or Google's free ones, both in one go:\n\n"
                                  "1. Open Google Colab, choose Upload, and pick TheUmbrella.ipynb. Everything is in the \"For Colab\" folder, which Show the files opens.\n\n"
                                  "2. Press play there, and give it both recordings: \"" + leftOf().name() + ".wav\" and \"" + rightOf().name() + ".wav\".\n\n"
                                  "3. Load the two .nam files it gives you here, first the left (L), then the right (R).");
                    return;
                }
                paragraph (g, r.withTrimmedBottom (132), "Your recording is saved. This computer can train it, or Google's free ones can:\n\n"
                              "1. Open Google Colab, choose Upload, and pick TheUmbrella.ipynb from this capture's folder.\n\n"
                              "2. Press play there, and give it recording.wav from the same folder. The rest happens by itself: keep the page open until the .nam arrives.\n\n"
                              "3. Load the .nam here.\n\n"
                              "You can close this and come back later: Earlier captures keeps your place.");
                return;
            }
            if (step == Step::listen && isIr())
            {
                heading (g, r, "Saved"); r.removeFromTop (34);
                paragraph (g, r.withTrimmedBottom (88), irFile.getFileName() + (edition::umbrella ? "\n\nLoad it in anything that takes an IR: 48 kHz, 24-bit, mono." : "\n\nLoad it in any insert slot with Impulse response (IR), or in anything else that takes an IR: 48 kHz, 24-bit, mono.")
                              + (! side.original.empty() ? "\n\nFor the ring's depth, load \"" + ir::sideOf (irFile, "stereo").getFileName() + "\" on a stereo track. L and R beside it are its two sides." : kept.size() > 1 ? juce::String ("\n\nEach mic has its own IR beside it, in step with the others.") : juce::String())
                              + "\n\nPress Play to hear a dry guitar, and the same through the IR.");
                guitarLabel (g);
                return;
            }
            if (step == Step::listen)
            {
                heading (g, r, "Match"); r.removeFromTop (36);
                g.setColour (look::green); g.setFont (look::title (52.0f));
                const Score& s = result.error < side.error && ! side.original.empty() ? side : result;   // the worse side of a pair
                g.drawText (juce::String (s.error * 100.0, s.error < 0.1 ? 2 : 1) + "%", r.removeFromTop (56), juce::Justification::centredLeft);
                if (! side.original.empty())
                {
                    paragraph (g, r, juce::String (s.words()) + ". That is the " + (&s == &side ? "right" : "left") + " side, the less exact of the two. Lower is better.\n\n"
                                     "To play the pair, put the L capture on the left and the R on the right, with the same guitar into both. If your player matches loudness by itself, turn that off, so the sides keep their balance.");
                    guitarLabel (g);
                    return;
                }
                paragraph (g, r, juce::String (s.words()) + ". This is how much of the original the capture misses, on playing it never heard in training. Lower is better.\n\n"
                                 "Press Play, then switch between the two while it plays." + (edition::umbrella ? "" : " The console is silent meanwhile."));
                guitarLabel (g);
                return;
            }
            heading (g, r, "Checks"); r.removeFromTop (32);
            if (! takes.empty())   // a mic each: how loud, where it stands, and only what needs saying
            {
                for (size_t i = 0; i < takes.size(); ++i)
                {
                    const auto& [name, rep] = takes[i];
                    const Check* worst = nullptr;
                    for (auto& c : rep.checks) if (c.state != Check::good && (worst == nullptr || (worst->state == Check::note && c.state == Check::problem))) worst = &c;
                    const size_t at = layerNamed (name, kept.size() + i);
                    juce::StringArray words;
                    if (ray != nullptr && at < ray->size()) words.add (whereText (at) + ".");
                    if (worst != nullptr) words.add (worst->name + ": " + worst->text); else words.add ("Clean and loud enough.");
                    if (takes.size() > 5 && worst == nullptr) words.clear();   // eight have to fit
                    const auto spot = onRing() ? (int) std::distance (ring::names.begin(), std::find_if (ring::names.begin(), ring::names.end(), [&name = name] (const char* n) { return name == n; })) : (int) at;
                    entry (g, r, name, juce::String (rep.peakDb, 1) + " dB", words.joinIntoString (" "), worst != nullptr && worst->state == Check::problem, spot);
                }
                return;
            }
            if (report.checks.empty())
            {
                paragraph (g, r, busy == Busy::no || busy == Busy::loading || busy == Busy::downloading
                                     ? (from == From::daw ? "Bring a recording in, and its level, where it starts and its noise show up here." : isIr() ? "Press Check to play a sweep. Level, delay, noise and distortion show up here." : "Press Check to play twelve seconds of the test signal. Level, delay and noise show up here.")
                                     : "The results show up here as soon as the signal has played.");
                return;
            }
            for (auto& c : report.checks) entry (g, r, c.name, c.value, c.text, c.state == Check::problem);
        }

        void paintFoot (juce::Graphics& g)
        {
            g.setColour (look::ink); g.fillRect (foot().translated (4, 4));
            g.setColour (look::green); g.fillRect (foot());
            g.setColour (look::ink); g.drawRect (foot(), 2);
            g.setColour (look::sheet.withAlpha (0.55f)); g.drawRect (foot().reduced (5), 1);
            {
                auto m = markArea.withSizeKeepingCentre (markArea.getWidth(), 40);
                look::emblem (g, m.removeFromLeft (34).toFloat().withSizeKeepingCentre (34, 34), look::sheet);
                m.removeFromLeft (8);
                g.setColour (look::sheet); g.setFont (look::text (15.0f, true)); g.drawText ("Umberfield", m.removeFromTop (21), juce::Justification::bottomLeft);
                g.setFont (look::text (12.5f)); g.drawText ("Audio", m, juce::Justification::topLeft);
            }
            auto r = footText;
            const bool bar = busy != Busy::no;
            auto words = bar ? r.removeFromTop (r.getHeight() - 18) : r;
            juce::String side;
            if (busy == Busy::capturing || busy == Busy::checking)
            {
                const double total = playing == nullptr ? 1.0 : (double) playing->size() / kRate, now = std::min (total, progress.load() * (total + 1.5));
                auto clock = [] (double s) { return juce::String ((int) s / 60) + ":" + juce::String ((int) s % 60).paddedLeft ('0', 2); };
                if (from == From::outboard) side = (returnDb > -99.0f ? "Return " + juce::String (juce::roundToInt (returnDb)) + " dB    " : juce::String()) + clock (now) + " of " + clock (total);
            }
            if (side.isNotEmpty()) { g.setColour (look::paper); g.setFont (look::text (14.0f)); g.drawText (side, words.removeFromRight (190), juce::Justification::centredRight); }
            if (bad) { g.setColour (look::yellow); g.fillRect (words.removeFromLeft (4).reduced (0, 4)); words.removeFromLeft (10); }
            g.setColour (look::sheet); g.setFont (look::text (15.0f, true));
            g.drawFittedText (message, words, juce::Justification::centredLeft, 3, 1.0f);
            if (bar)
            {
                auto b = r.withSizeKeepingCentre (r.getWidth(), 9).toFloat();
                g.setColour (look::deep); g.fillRect (b);
                g.setColour (look::yellow); g.fillRect (b.withWidth (std::max (4.0f, b.getWidth() * (float) juce::jlimit (0.0, 1.0, progress.load()))));
                g.setColour (look::ink); g.drawRect (b, 1.4f);
            }
        }

        // ---- the layers ----
        // where a mic stands against the first one: "0.49 ms later (17 cm), upside down"
        juce::String whereText (size_t i) const
        {
            if (i == 0) return "Sets the time";
            const auto& f = ray->fitOf (i);
            if (! f.found) return "Too different to line up";
            juce::String s;
            if (ray->all()[i]->timed)
            {
                const double late = ray->lateness (i), ms = std::abs (late) * 1000.0 / kRate, cm = std::abs (late) / kRate * 34300.0;
                s = ms < 0.01 ? juce::String ("Same distance") : juce::String (ms, 2) + " ms " + (late > 0 ? "later" : "sooner") + " (" + (cm < 10 ? juce::String (cm, 1) : juce::String (juce::roundToInt (cm))) + " cm)";
            }
            else s = "Lined up";
            return f.inverted ? s + ", upside down" : s;
        }

        bool isIr() const { return make != Make::nam; }
        bool ready() const { return isIr() || signal != nullptr; }
        std::shared_ptr<const Mono> timeline() const { return isIr() ? sweepWhole : signal; }
        Report examine (const Mono& sent, const Mono& rec, From f, double start) const { return isIr() ? ir::analyseSweep (sent, rec, f) : analyse (sent, rec, f, start); }

        // a layer of the pass that was just checked: the ring keeps its layers in the order of its spots
        size_t layerNamed (const juce::String& name, size_t otherwise) const
        {
            if (onRing() && ray != nullptr) for (size_t i = 0; i < ray->size(); ++i) if (ray->all()[i]->name == name) return i;
            return otherwise;
        }

        void clearLayers() { depth.setValue (0.0, juce::dontSendNotification); kept.clear(); ray = keptRay = nullptr; settings.clear(); takes.clear(); }

        void drawPlate() { plate.show (ray, settings, wantsPair()); }

        void fillRows()
        {
            for (size_t i = 0; i < rows.size(); ++i)
            {
                const bool on = step == Step::xray && ray != nullptr && i < ray->size();
                rows[i].setVisible (on);
                if (! on) continue;
                const auto& f = ray->fitOf (i); const auto& l = *ray->all()[i];
                juce::String w = i == 0 ? "sets the time" : ! f.found ? "doesn't line up" : l.timed ? juce::String (std::abs (ray->lateness (i)) * 1000.0 / kRate, 2) + (ray->lateness (i) < 0 ? " ms sooner" : " ms later") : "lined up";
                if (f.inverted) w << ", flipped";
                rows[i].show (i, l.name, w, settings[i]);
            }
        }

        static juce::String hertz (double f) { return f >= 1000 ? juce::String (f / 1000, 1) + " kHz" : juce::String (juce::roundToInt (f / 10) * 10) + " Hz"; }

        // the X-ray in a sentence or two
        void tellFinding()
        {
            if (step != Step::xray || ray == nullptr || busy != Busy::no) return;
            bad = false;
            int on = 0; for (auto& s : settings) on += s.on ? 1 : 0;
            if (ray->size() < 2) { message = ray->all()[0]->name + " is on the X-ray. Add another capture to lay over it."; repaint (foot()); return; }
            if (on == 0) { message = "Every layer is off. Turn one on."; repaint (foot()); return; }
            juce::StringArray v;
            const auto t = ray->twins (settings);
            if (on > 1) v.add (ray->all()[t.a]->name + " and " + ray->all()[t.b]->name + " are " + juce::String (juce::roundToInt (t.alike * 100)) + "% alike"
                               + (t.alike > 0.9 && ! ringOn ? ", so one of them could go." : "."));
            if (on > 1 && plate.trims())
            {
                const auto& c = plate.trimmed();
                const auto low = std::min_element (c.begin(), c.end());
                if (*low > -1.0f) v.insert (0, "They don't pile up in one place, so there is next to nothing to trim.");
                else
                {
                    int a = (int) std::distance (c.begin(), low), b = a;   // around the deepest point, down to half of it
                    while (a > 0 && c[(size_t) a - 1] < *low / 2) --a;
                    while (b < XRay::kPoints - 1 && c[(size_t) b + 1] < *low / 2) ++b;
                    const double f = XRay::hz (a), t = XRay::hz (b);
                    v.insert (0, "The mics pile up most " + (f < 45 ? "below " + hertz (t) : t > 15500 ? "above " + hertz (f) : "from " + hertz (f) + " to " + hertz (t)) + ", so up to " + juce::String (-*low, 1) + " dB is trimmed there.");
                }
            }
            juce::StringArray adds;
            for (size_t i = 0; i < ray->size() && on > 1; ++i) if (settings[i].on)
                if (const auto a = ray->adds (i, settings); a.first > 0) adds.add (ray->all()[i]->name + " is strongest " + (a.first < 45 ? "below " + hertz (a.second) : a.second > 15500 ? "above " + hertz (a.first) : "from " + hertz (a.first) + " to " + hertz (a.second)));
            if (! adds.isEmpty()) { while (adds.size() > (plate.trims() ? 2 : 3)) adds.remove (adds.size() - 1); v.add (adds.joinIntoString ("; ") + "."); }
            message = v.isEmpty() ? juce::String ("Only one layer is on.") : v.joinIntoString (" ");
            repaint (foot());
        }

        // on the background thread: works out the X-ray with one more layer; the returned part runs here
        std::function<void()> addLater (std::shared_ptr<const Layer> l, const juce::String& problem)
        {
            if (l == nullptr) return [this, problem] { fail (problem); };
            auto all = kept; all.push_back (l);
            auto x = std::make_shared<const XRay> (*timeline(), all);
            return [this, all, x] { busy = Busy::no; setLayers (all, x); step = Step::xray; report = {}; takes.clear(); refresh(); };
        }

        void setLayers (const Layers& all, std::shared_ptr<const XRay> x)
        {
            std::vector<LayerSetting> s (all.size());
            for (size_t i = 0; i < all.size(); ++i) { s[i].apart = depth.getValue() / 100.0; for (size_t j = 0; j < kept.size() && j < settings.size(); ++j) if (all[i] == kept[j]) s[i] = settings[j]; }
            kept = all; ray = keptRay = std::move (x); settings = std::move (s);
            resized();
        }

        // ---- the guitar ----
        static juce::String guitarName (size_t i) { const auto& p = guitar::pickups()[i]; return juce::String (p.group).upToFirstOccurrenceOf (",", false, false) + ", " + juce::String (p.name).toLowerCase(); }

        void placeGuitar()
        {
            if (step == Step::xray) guitarC.setBounds (plate.getRight() - 16 - 146, plate.getY() + 14, 146, 26);
            else guitarC.setBounds (right().withTrimmedBottom (88).removeFromBottom (30));
        }
        void guitarLabel (juce::Graphics& g)
        {
            g.setColour (look::soft); g.setFont (look::text (13.5f));
            g.drawText (guitarNow == kOwn ? "Your own: " + ownName : "Guitar", guitarC.getBounds().translated (0, -19).withHeight (17), juce::Justification::centredLeft, true);
        }

        // what plays
        static Mono dryGuitar (const std::shared_ptr<const Mono>& dry, const std::shared_ptr<const Mono>& signal)
        {
            if (dry != nullptr) return *dry;
            if (signal != nullptr) return Mono (signal->begin() + (long) at (181), signal->begin() + (long) at (189));
            return guitar::play (guitar::pickups().front());
        }

        void pickGuitar()
        {
            const int id = guitarC.getSelectedId();
            if (busy != Busy::no) { guitarC.setSelectedId (guitarNow, juce::dontSendNotification); return; }
            if (id == kOwn)
            {
                guitarC.setSelectedId (guitarNow, juce::dontSendNotification);   // until there is a file
                chooser = std::make_unique<juce::FileChooser> ("A dry guitar recording", juce::File::getSpecialLocation (juce::File::userMusicDirectory), "*.wav");
                chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [this] (const juce::FileChooser& fc)
                { if (fc.getResult() != juce::File()) useOwnGuitar (fc.getResult()); });
                return;
            }
            if (id == kPassage) { dry = nullptr; guitarNow = kPassage; listenAgain(); return; }
            later (Busy::scoring, "Stringing the guitar...", [this, i = (size_t) (id - kPickup)]
            {
                auto v = std::make_shared<const Mono> (guitar::play (guitar::pickups()[i]));
                return [this, v, i] { busy = Busy::no; dry = v; guitarNow = kPickup + (int) i; listenAgain(); };
            });
        }

        // the guitar has changed: through the capture with it, and on playing if it was
        void listenAgain()
        {
            guitarC.setSelectedId (guitarNow, juce::dontSendNotification);
            if (step == Step::xray) { refresh(); if (io.active()) playMix (0.0); return; }
            if (step != Step::listen) { refresh(); return; }
            if (! isIr() && dry == nullptr) { result = passage; side = passageSide; refresh(); playOn(); return; }
            later (Busy::scoring, "Playing the guitar through it...", [this, two = ! side.original.empty(), f = isIr() ? irFile : side.original.empty() ? package.model() : leftOf().model(), r = isIr() ? juce::File() : rightOf().model()]
            {
                auto s = std::make_shared<Score> (result), t = std::make_shared<Score> (side);
                s->original = dryGuitar (dry, signal);
                juce::String problem;
                if (two) throughPair (*s, *t, isIr() ? ir::sideOf (f, "L") : f, isIr() ? ir::sideOf (f, "R") : r, problem); else throughCapture (*s, f, problem);
                return [this, s, t, problem] { busy = Busy::no; if (problem.isNotEmpty()) { fail (problem); return; } result = *s; side = *t; refresh(); playOn(); };
            });
        }
        void playOn() { if (io.active()) { const double t = io.seconds(); io.stop(); play (t); } }

        // s.original through an IR or a .nam, equally loud, so it is the tone that is compared
        void throughCapture (Score& s, const juce::File& f, juce::String& problem) const
        {
            pass (s, f, problem);
            const float g = (float) (rmsOf (s.original) / std::max (1e-9, rmsOf (s.captured)));
            for (auto& v : s.captured) v *= g;
        }
        // l.original through both sides of a pair, which keep their balance
        void throughPair (Score& l, Score& r, const juce::File& left, const juce::File& right, juce::String& problem) const
        {
            r.original = l.original;
            pass (l, left, problem); pass (r, right, problem);
            const double a = rmsOf (l.captured), b = rmsOf (r.captured);
            const float g = (float) (rmsOf (l.original) / std::max (1e-9, std::sqrt ((a * a + b * b) / 2)));
            for (auto* s : { &l, &r }) for (auto& v : s->captured) v *= g;
        }
        void pass (Score& s, const juce::File& f, juce::String& problem) const
        {
            if (isIr()) { double rate = 0; s.captured = ir::convolve (s.original, readWav (f, rate)); }
            else if (auto m = openNam (f, problem))
            {
                Mono x (at (0.5), 0.0f);   // a little quiet first, for the model to settle
                x.insert (x.end(), s.original.begin(), s.original.end());
                const auto y = through (*m, x);
                s.captured.assign (y.begin() + (long) at (0.5), y.end());
            }
        }

        void playMix (double from)
        {
            auto* d = devices.getCurrentAudioDevice();
            if (d == nullptr) { fail (noAudio()); return; }
            if (stopTape) stopTape();
            const int turn = ++mixing;
            worker.addJob ([this, turn, from, x = ray, set = settings, picked = dry, guitar = signal, swept = sweep, space = make == Make::space, two = wantsPair(), trim = plate.trims(), rate = d->getCurrentSampleRate(), safe = juce::Component::SafePointer<View> (this)]
            {
                if (turn != mixing.load()) return;
                // the last passage, which every whole capture has; both ways equally loud, so it is the tone that is compared
                auto heard = [&] (bool lined)
                {
                    if (swept == nullptr) return std::make_shared<Pair> (sum (*x, set, lined, 181, 189, two, trim && lined));
                    const Mono plain = dryGuitar (picked, guitar);
                    const auto recs = sum (*x, set, lined, 0, 1e9, two, trim && lined);
                    if (! two) return std::make_shared<Pair> (Pair { ir::convolve (plain, ir::impulse (recs.left, *swept, space).sound), {} });
                    const auto h = ir::impulses (recs, *swept, space);
                    return std::make_shared<Pair> (Pair { ir::convolve (plain, h.left), ir::convolve (plain, h.right) });
                };
                const auto a = heard (false), b = heard (true);
                for (auto* v : { a.get(), b.get() })
                {
                    const double l = rmsOf (v->left), r = two ? rmsOf (v->right) : l;
                    const float g = (float) std::pow (10.0, std::min (-1.0 - toDb (std::max (peakOf (v->left), peakOf (v->right))), -20.0 - toDb (std::sqrt ((l * l + r * r) / 2))) / 20.0);
                    for (auto* s : { &v->left, &v->right }) for (auto& one : *s) one *= g;
                }
                juce::MessageManager::callAsync ([this, safe, turn, a, b, rate, from]
                {
                    if (safe == nullptr || turn != mixing.load() || step != Step::xray || a->left.empty()) return;
                    const double now = io.active() ? io.seconds() : from;
                    io.choose (plate.lined());
                    const DevicePass::Right other { a->right, b->right };
                    io.audition (a->left, b->left, rate, 0, 1, 0.0f, now, a->right.empty() ? nullptr : &other);
                    refresh();
                });
            });
        }

        void addMenu()
        {
            juce::PopupMenu m; m.setLookAndFeel (&style);
            if (ringOn)
            {
                m.addItem (ringPass() * ringMics < ring::kSpots ? "Go on with the ring" : "All eight spots are in", ringPass() * ringMics < ring::kSpots, false, [this] { goOn(); });
                m.addItem ("Start the ring again", [this] { io.stop(); clearLayers(); step = Step::source; refresh(); });
                m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (otherB));
                return;
            }
            const bool room = kept.size() < (size_t) kMaxLayers;
            m.addItem ("Record more mics on the same gear", room, false, [this] { io.stop(); setFrom (From::outboard); step = Step::source; report = {}; refresh(); });
            m.addItem ("Recordings from a DAW...", room, false, [this] { io.stop(); setFrom (From::daw); chooseRecordings(); });
            m.addItem ("NAMs or IRs to blend in...", room, false, [this] { io.stop(); setFrom (From::daw); chooseBlend(); });
            juce::PopupMenu saved;
            if (! isIr()) for (auto& p : Package::all())
            {
                const auto parts = p.mics();
                if (parts.isEmpty()) { saved.addItem (p.name(), [this, p] { addRecording (p.name(), p.recording()); }); continue; }
                juce::PopupMenu one;
                one.addItem ("The mix", [this, p] { addRecording (p.name(), p.recording()); });
                for (auto& f : parts) one.addItem (f.getFileNameWithoutExtension(), [this, p, f] { addRecording (f.getFileNameWithoutExtension().fromFirstOccurrenceOf (" ", false, false), f); });
                saved.addSubMenu (p.name(), one);
            }
            m.addSubMenu ("An earlier capture", saved, room && saved.getNumItems() > 0);
            m.addItem ("A .nam file...", room && ! isIr(), false, [this] { chooseNam(); });
            m.addSeparator();
            m.addItem ("Clear the X-ray", [this] { io.stop(); clearLayers(); step = Step::source; refresh(); });
            m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (otherB));
        }

        void chooseNam()
        {
            chooser = std::make_unique<juce::FileChooser> ("A NAM to X-ray", juce::File::getSpecialLocation (juce::File::userHomeDirectory), "*.nam");
            chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [this] (const juce::FileChooser& fc)
            { if (fc.getResult() != juce::File()) addNam (fc.getResult()); });
        }

        void goOn() { io.stop(); if (from == From::plugins) setFrom (From::outboard); step = Step::source; report = {}; refresh(); }

        void saveMix()
        {
            io.stop(); ++mixing;
            juce::StringArray names;
            for (size_t i = 0; i < kept.size(); ++i) if (settings[i].on) names.add (kept[i]->name);
            if (isIr()) { saveIr (nullptr); return; }
            if (wantsPair()) { savePair (names.joinIntoString (" + ")); return; }
            later (Busy::analysing, "Mixing " + names.joinIntoString (", ") + "...", [this, x = ray, set = settings, name = nameE.getText(), what = juce::String (blended ? kBlendOf : "") + names.joinIntoString (" + "), f = from, trim = plate.trims()]
            {
                auto r = std::make_shared<Report> (analyse (*signal, mix (*x, set, true, 0, 1e9, trim), From::outboard));
                juce::String err;
                Package p;
                if (! r->usable)
                {
                    juce::StringArray why; for (auto& c : r->checks) if (c.state == Check::problem) why.add (c.text);
                    err = why.joinIntoString (" ");
                }
                else
                {
                    p = Package::save (Package::home(), name, *r, f, what, err);
                    if (err.isEmpty() && ! p.saveMics (*x, set, trim ? x->pileUp (set, false) : XRay::Curve {})) err = "The mix is saved, but its separate mics couldn't be. Is the disk full?";
                }
                return [this, r, p, err]
                {
                    if (err.isNotEmpty()) { fail (err); return; }
                    busy = Busy::no; package = p; partner = {}; report = *r;
                    putNotebook (package);
                    recording = std::make_shared<const Mono> (std::move (r->aligned));
                    step = Step::train;
                    refresh();
                };
            });
        }

        // the training notebook, with the capture's name filled in
        static void putNotebook (const Package& p)
        {
            p.notebook().replaceWithText (notebookFor (p), false, false, nullptr);
        }
        static juce::String notebookFor (const Package& p)
        {
            auto text = juce::String::fromUTF8 (MdawAssets::TheUmbrella_ipynb, MdawAssets::TheUmbrella_ipynbSize);
            const auto d = detailsOf (p);
            // each field of its form, as `field = \"what it says there\"`
            const std::array<const char*, 6> form { "capture_name", "modeled_by", "gear_make", "gear_model", "gear_type", "tone_type" };
            for (size_t i = 0; i < form.size(); ++i)
            {
                const auto start = juce::String (form[i]) + " = \\\"";
                const int at = text.indexOf (start), from = at + start.length(), to = at < 0 ? -1 : text.indexOf (from, "\\\"");
                if (to >= 0 && d.values[i].isNotEmpty()) text = text.replaceSection (from, to - from, d.values[i].removeCharacters ("\"\\\n\r"));
            }
            return text;
        }

        // a pair's two recordings side by side under their own names, to be picked together in Colab; the problem, if there is one
        static juce::String packForColab (const Package& p)
        {
            const auto to = p.forColab(), other = p.partner().folder;
            to.getChildFile ("TheUmbrella.ipynb").deleteFile();
            if (! to.createDirectory() || ! p.recording().copyFileTo (to.getChildFile (p.name() + ".wav")) || ! p.partner().recording().copyFileTo (to.getChildFile (other.getFileName() + ".wav"))
                || ! to.getChildFile ("TheUmbrella.ipynb").replaceWithText (notebookFor (p), false, false, nullptr))
                return "Couldn't save to " + to.getFullPathName();
            return {};
        }

        // ---- what a .nam says about itself ----
    public:
        // this capture's, kept for its training and written into its .nam if that is here
        void openDetails()
        {
            const bool two = partner.folder != juce::File();
            const Package a = two ? leftOf() : package;
            auto d = detailsOf (a);
            juce::String score;
            NamDetails there;
            if (a.model().existsAsFile() && NamDetails::read (a.model(), there, score)) { there.fillFrom (d); d = there; }
            if (two && d.name().endsWith (" L")) d.name() = d.name().dropLastCharacters (2);
            sheet.saved = [this] (const NamDetails& n) { saveDetails (n); };
            sheet.open (d, "Save", score.isNotEmpty() ? score : a.model().existsAsFile() ? juce::String ("The sound stays exactly as it is.") : juce::String ("Kept with this capture. Training writes them into the .nam."));
        }
        // any other .nam: the changes go into a copy
        void openDetails (const juce::File& f)
        {
            NamDetails d; juce::String score;
            if (! NamDetails::read (f, d, score)) { fail ("That isn't a .nam file, or it is damaged."); return; }
            sheet.saved = [this, f] (const NamDetails& n)
            {
                const auto name = juce::File::createLegalFileName (n.values[0]).trim();
                chooser = std::make_unique<juce::FileChooser> ("Save the copy", f.getParentDirectory().getNonexistentChildFile (name.isEmpty() ? f.getFileNameWithoutExtension() : name, ".nam", true), "*.nam");
                chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles | juce::FileBrowserComponent::warnAboutOverwriting, [this, f, n] (const juce::FileChooser& fc)
                {
                    if (fc.getResult() == juce::File()) return;
                    const auto to = fc.getResult().withFileExtension ("nam");
                    if (const auto problem = n.write (f, to); problem.isNotEmpty()) { fail (problem); return; }
                    bad = false; message = to.getFileName() + " is saved. It sounds exactly the same."; repaint (foot());
                });
            };
            sheet.open (d, "Save a copy...", score.isNotEmpty() ? score : juce::String ("The sound stays exactly as it is, and so does the file you opened."));
        }
    private:
        void saveDetails (const NamDetails& d)
        {
            const bool two = partner.folder != juce::File();
            juce::String problem;
            for (auto& p : two ? std::vector<Package> { leftOf(), rightOf() } : std::vector<Package> { package })
            {
                auto n = d;
                if (two && n.name().isNotEmpty()) n.name() += p.isRight() ? " R" : " L";
                if (! keepDetails (p, n)) problem = "Couldn't save to " + p.folder.getFullPathName();
                putNotebook (p);
                if (p.model().existsAsFile()) if (const auto e = n.write (p.model(), p.model()); e.isNotEmpty()) problem = e;
            }
            if (two && problem.isEmpty()) problem = packForColab (leftOf());
            if (problem.isNotEmpty()) { fail (problem); return; }
            bad = false; refresh();
            message = package.model().existsAsFile() ? "The details are in the .nam. It sounds exactly the same." : "The details are kept. Training writes them into the .nam."; repaint (foot());
        }
        // what was filled in for a capture, into a .nam that has come back from its training
        static void fillModel (const Package& p, bool trainedHere)
        {
            const auto kept = juce::JSON::parse (p.notes())["details"];
            NamDetails there; juce::String score;
            if (! p.model().existsAsFile() || ! NamDetails::read (p.model(), there, score)) return;
            auto d = NamDetails::from (kept);
            if (trainedHere) { if (d.name().isEmpty()) d.name() = p.name(); there = d; }   // the trainer's own words for the gear are only guesses
            else there.fillFrom (d);
            there.write (p.model(), p.model());
        }

        // ---- the Edit step ----
        void openEdit()
        {
            io.stop();
            later (Busy::loading, "Opening " + package.name() + " to edit...", [this, l = leftOf(), r = partner.folder == juce::File() ? Package {} : rightOf()]
            {
                auto v = std::make_shared<std::vector<Mono>>();
                bool ok = true;
                for (auto* p : { &l, &r })
                {
                    if (p->folder == juce::File()) continue;
                    double rate = 0;
                    v->push_back (readWav (p->original().existsAsFile() ? p->original() : p->recording(), rate));   // always from the capture as it was made
                    ok = ok && std::abs (rate - kRate) < 0.01 && v->back().size() == (size_t) kSignalLength;
                }
                const auto tone = ok ? edit::toneOf (*v) : XRay::Curve {};
                const auto was = l.edit();
                return [this, v, ok, tone, was, name = r.folder == juce::File() ? l.name() : l.name().dropLastCharacters (2)]
                {
                    if (! ok) { fail ("That capture's recording is damaged."); return; }
                    busy = Busy::no; step = Step::edit; unedited = v; edited = nullptr;
                    nameE.setText (was.isObject() ? name : name + " edited", juce::dontSendNotification);
                    editPlate.show (tone);
                    setEdit (was.isObject() ? EditSettings::from (was) : EditSettings {});
                    redo = 1;
                };
            });
        }

        void workOutEdit()
        {
            const int turn = ++mixing;
            worker.addJob ([turn, from = unedited, set = edits, now = &mixing, safe = juce::Component::SafePointer<View> (this)]
            {
                if (turn != now->load()) return;
                auto e = std::make_shared<Edited> (applyEdits (*from, set, [&] { return turn == now->load(); }));
                if (e->sides.empty()) return;
                juce::MessageManager::callAsync ([safe, turn, e]
                {
                    if (safe == nullptr || turn != safe->mixing.load() || safe->step != Step::edit) return;
                    safe->edited = e;
                    safe->editPlate.show (*e);
                    if (safe->io.active()) safe->playEdit (safe->io.seconds());
                    safe->refresh();
                });
            });
        }

        // the last passage before and after, equally loud, so it is the tone that is compared
        void playEdit (double from)
        {
            auto* d = devices.getCurrentAudioDevice();
            if (d == nullptr) { fail (noAudio()); return; }
            if (edited == nullptr || unedited == nullptr) return;
            if (stopTape) stopTape();
            const auto a = at (Edited::kFrom), b = at (Edited::kTo);
            auto cut = [&] (const std::vector<Mono>& v)
            {
                std::vector<Mono> s; double e = 0; float top = 0;
                for (auto& one : v) { s.emplace_back (one.begin() + (long) a, one.begin() + (long) b); const double r = rmsOf (s.back()); e += r * r; top = std::max (top, peakOf (s.back())); }
                return std::tuple { std::move (s), toDb (std::sqrt (e / (double) v.size())), toDb (top) };
            };
            auto [was, wasLoud, wasTop] = cut (*unedited); auto [is, isLoud, isTop] = cut (edited->sides);
            const float loud = std::min ({ -20.0f, -1.0f - wasTop + wasLoud, -1.0f - isTop + isLoud });
            for (auto& s : was) for (auto& x : s) x *= std::pow (10.0f, (loud - wasLoud) / 20.0f);
            for (auto& s : is) for (auto& x : s) x *= std::pow (10.0f, (loud - isLoud) / 20.0f);
            const bool two = was.size() > 1;
            const DevicePass::Right other { two ? was[1] : Mono(), two ? is[1] : Mono() };
            io.choose (editPlate.hearsEdit());
            io.audition (was[0], is[0], d->getCurrentSampleRate(), 0, 1, 0.0f, from, two ? &other : nullptr);
            refresh();
        }

        juce::String editWords() const
        {
            if (! edits.any()) return "Shape it before you train it. The edit is saved as a new capture, and " + package.name() + " stays as it is.";
            if (edited == nullptr || redo > 0) return "Working it out...";
            juce::StringArray v;
            if (edits.squeeze) v.add ("The compressor takes off up to " + juce::String (edited->most, 1) + " dB.");
            v.add ("It peaks at " + juce::String (edited->after, 1) + " dB, and was at " + juce::String (edited->before, 1) + " dB.");
            if (edited->heldBack) v.add ("It was turned down so that it doesn't clip.");
            if (package.model().existsAsFile()) v.add ("The new capture has to be trained again.");
            return v.joinIntoString (" ");
        }

        void saveEdit()
        {
            io.stop(); ++mixing; redo = 0;
            later (Busy::analysing, "Saving the edit...", [this, l = leftOf(), r = partner.folder == juce::File() ? Package {} : rightOf(), from = unedited, set = edits, name = nameE.getText()]
            {
                const auto e = applyEdits (*from, set);
                const bool two = r.folder != juce::File();
                const auto home = Package::home();
                juce::String err;
                const auto base = two ? Package::freePair (home, name) : name;
                const auto p = l.saveEdited (home, two ? base + " L" : base, (*from)[0], e.sides[0], set.toVar(), err);
                if (two && err.isEmpty())
                {
                    const auto q = r.saveEdited (home, base + " R", (*from)[1], e.sides[1], set.toVar(), err);
                    if (err.isEmpty() && ! p.pairWith (q)) err = "Couldn't save to " + p.folder.getFullPathName();
                    if (err.isEmpty()) err = packForColab (p);
                }
                auto rec = std::make_shared<const Mono> (e.sides[0]);
                const auto bands = bandsOf (*rec, at (12), at (50));
                return [this, p, rec, bands, err]
                {
                    if (err.isNotEmpty()) { fail (err); return; }
                    busy = Busy::no; package = p; partner = p.partner(); recording = rec; result = side = {};
                    for (auto* q : { &package, &partner }) if (q->folder != juce::File()) putNotebook (*q);
                    clearLayers(); report = {}; report.bands = bands;
                    unedited = nullptr; edited = nullptr; step = Step::train;
                    refresh();
                };
            });
        }

        // the ring as a left and a right capture
        void savePair (const juce::String& what)
        {
            later (Busy::analysing, "Mixing the left and the right...", [this, x = ray, set = settings, name = nameE.getText(), what, f = from, trim = plate.trims()]
            {
                auto two = mixPair (*x, set, true, 0, 1e9, trim);
                auto l = std::make_shared<Report> (analyse (*signal, two.left, From::outboard)), r = std::make_shared<Report> (analyse (*signal, two.right, From::outboard));
                juce::String err;
                Package p;
                for (auto& [side, rep] : { std::pair { "Left", l }, std::pair { "Right", r } }) for (auto& c : rep->checks) if (c.state == Check::problem && err.isEmpty()) err = juce::String (side) + ": " + c.text;
                if (err.isEmpty())
                {
                    // both moved by the same: what the right was moved by itself would shift the two against each other
                    const auto n = r->aligned.size();
                    for (size_t i = 0; i < n; ++i) r->aligned[i] = i + (size_t) l->delay < two.right.size() ? two.right[i + (size_t) l->delay] : 0.0f;
                    r->delay = l->delay;
                    p = Package::savePair (Package::home(), name, *l, *r, f, what, err);
                }
                if (err.isEmpty() && ! p.saveMics (*x, set, trim ? x->pileUp (set, true) : XRay::Curve {})) err = "The pair is saved, but its separate mics couldn't be. Is the disk full?";
                if (err.isEmpty()) err = packForColab (p);
                return [this, l, p, err]
                {
                    if (err.isNotEmpty()) { fail (err); return; }
                    busy = Busy::no; package = p; partner = p.partner(); report = *l; result = side = {};
                    for (auto* q : { &package, &partner }) putNotebook (*q);
                    recording = std::make_shared<const Mono> (std::move (l->aligned));
                    step = Step::train;
                    refresh();
                };
            });
        }

        // an IR of one take, or of the mix on the X-ray
        void saveIr (std::shared_ptr<const Mono> take)
        {
            later (Busy::analysing, "Working out the IR...", [this, take, x = take == nullptr ? ray : nullptr, set = settings, name = nameE.getText(), two = take == nullptr && wantsPair(), trim = plate.trims()]
            {
                const Mono rec = take != nullptr ? *take : mix (*x, set, true, 0, 1e9, trim);
                juce::String err;
                const auto f = ir::save (ir::home(), name, rec, *sweep, make == Make::space, x.get(), set, err, two ? std::make_unique<Pair> (mixPair (*x, set, true, 0, 1e9, trim)).get() : nullptr);
                auto s = std::make_shared<Score>(), t = std::make_shared<Score>();
                const auto bands = bandsOf (rec, at (ir::kFrom - ir::kStart), rec.size());
                if (err.isEmpty()) 
                {
                    s->original = dryGuitar (dry, signal);
                    if (two) throughPair (*s, *t, ir::sideOf (f, "L"), ir::sideOf (f, "R"), err); else throughCapture (*s, f, err);
                }
                return [this, f, s, t, err, bands]
                {
                    if (err.isNotEmpty()) { fail (err); return; }
                    busy = Busy::no; irFile = f; result = *s; side = *t; report.bands = bands; step = Step::listen;
                    refresh();
                };
            });
        }

        void templateMenu()
        {
            juce::PopupMenu m; m.setLookAndFeel (&style);
            const char* kinds[] { "To capture as a NAM", "To capture as a cabinet IR", "To capture as a reverb IR" };
            int kind = -1;
            for (auto& t : templates())
            {
                if (const int k = t->getIntAttribute ("make"); k != kind) { kind = k; m.addSectionHeader (kinds[k]); }
                m.addItem (t->getStringAttribute ("name"), [this, x = std::make_shared<juce::XmlElement> (*t)] { applyTemplate (*x); });
            }
            m.addSectionHeader ("Yours");
            auto own = templatesFolder().findChildFiles (juce::File::findFiles, false, "*.xml"); own.sort();
            for (auto& f : own) m.addItem (f.getFileNameWithoutExtension(), [this, f] { if (auto x = juce::parseXML (f); x != nullptr && x->hasTagName ("UmbrellaTemplate")) applyTemplate (*x); else fail ("That template can't be read."); });
            m.addItem ("Keep this setup as \"" + nameE.getText() + "\"", [this] { if (saveTemplate()) { message = "Kept as a template."; bad = false; repaint (foot()); } else fail ("Couldn't save the template."); });
            if (! own.isEmpty()) m.addItem ("Show your templates", [] { templatesFolder().revealToUser(); });
            m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (templatesB));
        }

        // ---- what the two buttons at the bottom do now ----
        int inputOf (size_t mic) const { const int id = mics[mic].input.getSelectedId(); return id > 0 && id != kOff ? id - 1 : -1; }
        std::vector<size_t> micsOn() const { std::vector<size_t> v; for (size_t i = 0; i < mics.size(); ++i) if (inputOf (i) >= 0) v.push_back (i); return v; }
        bool deviceReady() const { return devices.getCurrentAudioDevice() != nullptr && sendC.getSelectedItemIndex() >= 0 && ! wanted().empty() && enoughInputs(); }
        bool sourceReady() const { return from == From::daw || (from == From::outboard ? deviceReady() : ! chain.empty() && rights.getToggleState()); }

        void refresh()
        {
            const bool free = busy == Busy::no, setup = free && step <= Step::capture;
            for (auto* c : std::initializer_list<juce::Component*> { &signalB, &blendB, &sendC, &sendDb, &copyB, &rights, &nameE, &templatesB }) c->setEnabled (setup);
            const bool fresh = setup && ! (ringOn && ! kept.empty());   // a ring that has begun keeps its setup
            for (auto* c : std::initializer_list<juce::Component*> { &outboardB, &pluginsB, &dawB, &templatesB }) c->setEnabled (fresh);
            for (auto* c : std::initializer_list<juce::Component*> { &ringB, &ringC }) c->setEnabled (setup && kept.empty());
            for (auto& b : makeB) b.setEnabled (fresh);
            for (auto& b : slots) b.setEnabled (setup);
            for (size_t i = 0; i < mics.size(); ++i) { const bool room = kept.size() + i < (size_t) kMaxLayers; mics[i].name.setEnabled (setup && room); mics[i].input.setEnabled (setup && room); }
            if (ringOn) mics[0].input.setEnabled (setup && ringPass() * ringMics < ring::kSpots);
            for (auto* c : std::initializer_list<juce::Component*> { &depth, &pairB, &monoB }) { c->setVisible (ringOn && step == Step::xray); c->setEnabled (free); }
            nameE.setEnabled (setup || (free && (step == Step::xray || step == Step::edit)));
            const bool seen = ray != nullptr && ray->size() > 0 && ! (onRing() && step != Step::xray) && step <= Step::xray && (ray->size() > 1 || step == Step::xray);
            plate.setVisible (seen);
            plate.listen.setVisible (step == Step::xray); plate.trim.setVisible (step == Step::xray); plate.trim.setEnabled (free); plate.listen.setEnabled (free); plate.listen.setButtonText (io.active() && step == Step::xray ? "Stop" : "Listen");
            if (seen) drawPlate();
            for (auto& w : rows) w.setEnabled (true);
            fillRows();
            for (auto& w : rows) w.setEnabled (free);
            trainB.setVisible (step == Step::train); trainB.setEnabled (free && signal != nullptr);
            colabB.setVisible (step == Step::train); colabB.setEnabled (free);
            filesB.setVisible (step >= Step::train);
            for (auto* b : { &editB, &detailsB }) { b->setVisible (step >= Step::train && ! isIr()); b->setEnabled (free); }
            for (auto* c : std::initializer_list<juce::Component*> { &editPlate, &editControls }) { c->setVisible (step == Step::edit); c->setEnabled (free); }
            editPlate.listen.setButtonText (io.active() && step == Step::edit ? "Stop" : "Listen");
            const bool heard = step == Step::listen && ! result.original.empty();
            originalB.setVisible (heard); capturedB.setVisible (heard);
            const bool plain = isIr() || dry != nullptr;
            originalB.setButtonText (plain ? "Dry" : "Original"); capturedB.setButtonText (isIr() ? "Through the IR" : plain ? "Through it" : "Capture");
            guitarC.setItemEnabled (kPassage, signal != nullptr);
            if (free && dry == nullptr) guitarNow = signal != nullptr ? kPassage : kPickup;   // as dryGuitar() has it
            guitarC.setSelectedId (guitarNow, juce::dontSendNotification);
            guitarC.setVisible (heard || (step == Step::xray && isIr())); guitarC.setEnabled (free); placeGuitar();
            mainB.setEnabled (true); otherB.setEnabled (free); otherB.setVisible (true);

            if (! free) { mainB.setButtonText ("Stop"); mainB.setEnabled (busy != Busy::loading && busy != Busy::scoring && busy != Busy::analysing); otherB.setVisible (false); }
            else if (step == Step::xray)
            {
                bool any = false; for (auto& q : settings) any = any || q.on;
                mainB.setButtonText (kept.size() > 1 ? (wantsPair() ? "Save the pair" : "Save the mix") : "Save"); mainB.setEnabled (any && kept.size() > 1); otherB.setButtonText (ringOn ? "The ring..." : "Add a layer...");
            }
            else if (asking()) { mainB.setButtonText (canSetRate() ? "Set to 48 kHz" : step == Step::source ? startWord() : "Capture"); mainB.setEnabled (sourceReady()); otherB.setButtonText ("Go on anyway"); }
            else if (step == Step::source && onRing() && ! kept.empty()) { mainB.setButtonText (startWord()); mainB.setEnabled (sourceReady() && kept.size() < (size_t) ring::kSpots); otherB.setButtonText (kept.size() > 1 ? "To the X-ray" : "Start again"); }
            else if (step == Step::edit) { mainB.setButtonText (package.partner().folder == juce::File() ? "Save the edit" : "Save the pair"); mainB.setEnabled (edits.any() && signal != nullptr); otherB.setButtonText ("Back"); }
            else if (step == Step::train) { mainB.setButtonText ("Load the .nam"); otherB.setButtonText ("New capture"); }
            else if (step == Step::listen) { mainB.setButtonText (io.active() ? "Stop" : "Play"); mainB.setEnabled (heard); otherB.setButtonText ("New capture"); }
            else if (! ready()) { mainB.setButtonText ("Get the signal"); otherB.setButtonText ("Choose the file..."); }
            else if (step == Step::source) { mainB.setButtonText (startWord()); mainB.setEnabled (sourceReady()); otherB.setButtonText (isIr() ? "Show the IRs" : "Earlier captures..."); }
            else { mainB.setButtonText ("Capture"); mainB.setEnabled (sourceReady()); otherB.setButtonText ("Check again"); }

            if (free && ! bad)
            {
                if (step == Step::xray) tellFinding();
                else if (step == Step::edit) message = editWords();
                else if (step == Step::train) message = partner.folder == juce::File() ? package.name() + " is captured and saved. Train it, then load the .nam here."
                                                    : package.isRight() ? "The left side is in. Now load " + package.name() + ".nam, the right one." : leftOf().name() + " and " + rightOf().name() + " are saved. Train them, then load " + package.name() + ".nam here.";
                else if (step == Step::listen && isIr()) message = irFile.getFileName() + " is saved in Documents, " + edition::name() + ", TheUmbrella IRs.";
                else if (step == Step::listen) message = (side.original.empty() ? package.name() : leftOf().name() + " and " + rightOf().name()) + (dry == nullptr ? ": the capture against the original." : ": the guitar dry, and through the capture.");
                else if (! ready()) message = "First, NAM's test signal: a 27 MB download, once. After that, capturing needs no internet.";
                else if (step == Step::source)
                    message = from == From::daw ? (! kept.empty() ? juce::String ((int) kept.size()) + (onRing() ? " of 8 are in. The next ones go on from there." : " on the X-ray. The next ones join them.")
                                                     : onRing() ? "Save the signal, record it at each spot in your DAW, then bring the recordings in."
                                                                : "Save the signal, play it through your rig in any DAW, then bring the recording in.")
                            : from == From::outboard ? (devices.getCurrentAudioDevice() == nullptr ? noAudio()
                                                       : onRing() && inputOf (0) >= 0 && ! enoughInputs() ? juce::String (ringMics) + " mics need " + juce::String (ringMics) + " inputs in a row, and there are " + juce::String (inputsOn() - inputOf (0)) + " from " + mics[0].input.getText() + " on. Fewer mics can go round in more passes."
                                                       : onRing() && deviceReady() ? ringWords()
                                                       : deviceReady() ? (edition::plugin && kept.empty() ? pluginWords() : kept.empty() ? "Plug the output into your gear and your gear, or a mic on it, into an input. Then Check." : "Move the mics, leave the gear as it was, and Check. These join the " + juce::String (kept.size()) + " on the X-ray.")
                                                                       : edition::plugin ? "Choose the input that brings the sound back." : "Turn on an input and an output in Audio settings first.")
                                                     : chain.empty() ? (edition::umbrella ? "Load the plugins to capture." : "Load the plugins to capture, or copy them from a track.")
                                                     : rights.getToggleState() ? "Ready to check the chain." : "Tick the license box when you know you may capture these plugins.";
                else message = onRing() ? "All good at " + juce::String (ringMics == 1 ? "spot " : "spots ") + spotNumbers (ringPass()) + ". Capture it: " + playTime() + ", and the amp must stay as it is."
                       : ray != nullptr && ray->size() > 1 ? "All good. Move a mic and check again, or capture: it plays for " + playTime() + ", and the gear must stay as it is."
                       : from == From::outboard ? "All good. The capture plays for " + playTime() + ". Leave the gear alone while it runs." : juce::String ("All good. Ready to capture.");
            }
            repaint();
        }

        juce::String pluginWords() const
        {
            return sendC.getSelectedItemIndex() >= kFirstPartner ? "The signal comes out of the other TheUmbrella, in front of the amp. This one goes after the amp, or on the bus it feeds. Then Check."
                                                                 : "Send this track to the amp's channel or out to your gear, and bring it back into this track's input, with input monitoring on. Then Check.";
        }
        juce::String startWord() const { return from == From::daw ? "Bring it in..." : "Check"; }
        juce::String ringWords() const
        {
            const int p = ringPass(); const auto next = juce::String (ringMics == 1 ? "spot " : "spots ") + spotNumbers (p);
            if (p == 0) return juce::String (ringMics == 1 ? "Put the mic at " : "Put the mics at ") + next + ", pointing at the amp. Then Check.";
            return juce::String ((int) kept.size()) + " of 8 are in. Move the " + (ringMics == 1 ? "mic" : "mics") + " to " + next + ", leave the amp's knobs alone, and Check.";
        }
        juce::String playTime() const { return make == Make::nam ? "3:10" : juce::String (juce::roundToInt ((double) sweep->size() / kRate)) + " seconds"; }

        void changed()   // the source isn't what was checked any more
        {
            if (busy != Busy::no || step > Step::capture) return;
            step = Step::source; bad = false; report = {}; takes.clear(); ray = keptRay; settings.resize (kept.size());
            refresh();
        }

        void mainAction()
        {
            if (busy != Busy::no) { stopEverything(); return; }
            bad = false;
            if (step == Step::xray) saveMix();
            else if (step == Step::edit) saveEdit();
            else if (step == Step::train) chooseModel();
            else if (step == Step::listen) togglePlay();
            else if (! ready()) download();
            else if (from == From::daw) chooseRecordings();
            else if (asking() && canSetRate()) setRate();
            else if (offRate() && std::abs (rateOf() - rateTaken) > 0.5) askRate();
            else run (step != Step::source);
        }

        // ---- a NAM is made at 48 kHz ----
        double rateOf() const { auto* d = devices.getCurrentAudioDevice(); return d != nullptr ? d->getCurrentSampleRate() : kRate; }
        bool offRate() const { return make == Make::nam && from == From::outboard && std::abs (rateOf() - kRate) > 0.5; }
        static juce::String kilo (double hz) { return juce::String (hz / 1000.0, 3).trimCharactersAtEnd ("0").trimCharactersAtEnd (".") + " kHz"; }
        juce::String rateWords() const
        {
            return edition::plugin ? "Your DAW's project runs at " + kilo (rateOf()) + ". A NAM capture should be made at 48 kHz: set the project to 48 kHz first."
                                   : "Your interface runs at " + kilo (rateOf()) + ". A NAM capture should be made at 48 kHz: set it" + (edition::umbrella ? " in Audio settings" : " in Settings") + " first.";
        }
        bool asking() const { return askedRate && offRate() && step <= Step::capture; }   // the two buttons are the answers then
        void askRate() { askedRate = true; fail (canSetRate() ? "Your interface runs at " + kilo (rateOf()) + ", and a NAM capture should be made at 48 kHz. TheUmbrella can switch it for you." : rateWords()); }
        // only where the interface is ours: a DAW's project has its own rate
        bool canSetRate() const
        {
            auto* d = devices.getCurrentAudioDevice();
            return edition::umbrella && ! edition::plugin && d != nullptr && d->getAvailableSampleRates().contains (kRate);
        }
    public:
        void setRate()
        {
            askedRate = false;
            auto set = devices.getAudioDeviceSetup();
            set.sampleRate = kRate;
            const auto problem = devices.setAudioDeviceSetup (set, true);
            followDevice();
            if (problem.isNotEmpty() || offRate()) { fail ("The interface stayed at " + kilo (rateOf()) + ". Set it to 48 kHz in its own control panel."); return; }
            changed();   // the check waits for a press: the hint may have more to say, such as that this output goes to the speakers
            message = "Your interface is at 48 kHz now. Then Check."; repaint (foot());
        }
        void takeRate() { askedRate = false; rateTaken = rateOf(); mainAction(); }   // until the rate changes again
    private:
        double rateTaken = 0.0;
        bool askedRate = false;

        void otherAction()
        {
            bad = false;
            if (asking()) takeRate();
            else if (step == Step::edit) { io.stop(); ++mixing; redo = 0; unedited = nullptr; edited = nullptr; openPackage (package); }
            else if (step >= Step::train) { io.stop(); package = partner = {}; recording = nullptr; clearLayers(); result = side = {}; report = {}; step = Step::source; refresh(); }
            else if (! ready()) chooseSignal();
            else if (step == Step::source && onRing() && ! kept.empty()) { if (kept.size() > 1) step = Step::xray; else clearLayers(); refresh(); }
            else if (step == Step::source && isIr()) { ir::home().createDirectory(); ir::home().revealToUser(); }
            else if (step == Step::xray) addMenu();
            else if (step == Step::source) earlierMenu();
            else run (false);
        }

        void fail (const juce::String& why) { busy = Busy::no; message = why; bad = true; refresh(); }

        void stopEverything()
        {
            cancel = true;
            if (trainer != nullptr) trainer->stop();
            const bool wasDevice = io.isRecording();
            io.stop();
            if (wasDevice) { busy = Busy::no; message = "Stopped. Nothing was saved."; bad = true; }
            refresh();
        }

        // work on the background thread, then `then` here
        void later (Busy b, const juce::String& say, std::function<std::function<void()>()> work)
        {
            busy = b; bad = false; message = say; progress = 0.0; cancel = false;
            worker.addJob ([work = std::move (work), safe = juce::Component::SafePointer<View> (this)]
            {
                auto then = work();
                juce::MessageManager::callAsync ([then = std::move (then), safe] { if (safe != nullptr && then) then(); });
            });
            refresh();
        }

        // ---- the test signal ----
        void loadSignal()
        {
            later (Busy::loading, "Getting the test signal ready...", [this]
            {
                auto s = std::make_shared<const Mono> (TestSignal::load (TestSignal::file()));
                return [this, s] { busy = Busy::no; if (! s->empty()) signal = s; refresh(); };
            });
        }

        void download()
        {
            later (Busy::downloading, "Downloading NAM's test signal...", [this]
            {
                juce::String err;
                const bool ok = TestSignal::download ([this] (double p) { progress = p; return ! cancel.load(); }, err);
                return [this, ok, err] { busy = Busy::no; if (ok) loadSignal(); else fail (err.isEmpty() ? juce::String ("Stopped.") : err); };
            });
        }

        void chooseSignal()
        {
            chooser = std::make_unique<juce::FileChooser> ("NAM's test signal (input.wav, v3_0_0)", juce::File::getSpecialLocation (juce::File::userHomeDirectory), "*.wav");
            chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [this] (const juce::FileChooser& fc)
            {
                const auto f = fc.getResult();
                if (f == juce::File()) return;
                later (Busy::loading, "Checking the file...", [this, f]
                {
                    const bool ok = TestSignal::adopt (f);
                    return [this, ok] { busy = Busy::no; if (ok) loadSignal(); else fail ("That isn't NAM's test signal (input.wav, version 3_0_0). The trainer only works with that one."); };
                });
            });
        }

        // ---- by way of another DAW ----
        void chooseSignalCopy()
        {
            if (! ready()) { fail ("Get NAM's test signal first, with the button on the left below."); return; }
            const char* names[] { "TheUmbrella NAM signal.wav", "TheUmbrella cabinet sweep.wav", "TheUmbrella reverb sweep.wav" };
            chooser = std::make_unique<juce::FileChooser> ("Save the signal for your DAW", juce::File::getSpecialLocation (juce::File::userDesktopDirectory).getChildFile (names[(int) make]), "*.wav");
            chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles | juce::FileBrowserComponent::warnAboutOverwriting, [this] (const juce::FileChooser& fc)
            { if (fc.getResult() != juce::File()) saveSignalTo (fc.getResult().withFileExtension ("wav")); });
        }
        void chooseRecordings()
        {
            chooser = std::make_unique<juce::FileChooser> (ringOn ? "The recordings, one for each spot" : "The recording, or several mics of it", juce::File::getSpecialLocation (juce::File::userHomeDirectory), "*.wav;*.aif;*.aiff;*.flac");
            chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles | juce::FileBrowserComponent::canSelectMultipleItems, [this] (const juce::FileChooser& fc)
            { if (! fc.getResults().isEmpty()) bringIn (fc.getResults()); });
        }

    public:
        void saveSignalTo (const juce::File& f)
        {
            later (Busy::loading, "Saving the signal...", [this, f, s = isIr() ? sweep : signal]
            {
                // NAM's own file as it is: the trainer knows it by its samples
                const bool ok = isIr() ? writeWav (f, *s) : f == TestSignal::file() || ((! f.existsAsFile() || f.deleteFile()) && TestSignal::file().copyFileTo (f));
                return [this, f, ok] { if (! ok) { fail ("Couldn't save to " + f.getFullPathName()); return; } busy = Busy::no; refresh(); message = f.getFileName() + " is saved. Put it on a track in your DAW, in a 48 kHz session."; repaint(); };
            });
        }

        // ---- finished NAMs and IRs, blended into one ----
        void chooseBlend()
        {
            chooser = std::make_unique<juce::FileChooser> ("Two or more .nam files, or two or more IRs", juce::File::getSpecialLocation (juce::File::userHomeDirectory), "*.nam;*.wav;*.aif;*.aiff;*.flac");
            chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles | juce::FileBrowserComponent::canSelectMultipleItems, [this] (const juce::FileChooser& fc)
            { if (! fc.getResults().isEmpty()) blend (fc.getResults()); });
        }

        void blend (const juce::Array<juce::File>& files)
        {
            int nams = 0, irs = 0;
            for (auto& f : files) { nams += isNam (f) ? 1 : 0; irs += isImpulse (f) ? 1 : 0; }
            if (nams + irs < files.size()) { fail (files.size() == 1 ? files[0].getFileName() + " isn't a .nam or an IR." : juce::String ("Not all of these are .nam files or IRs. An IR is a sound file of a few seconds at most.")); return; }
            if (kept.empty())
            {
                if (files.size() < 2) { fail ("Pick two or more to blend: hold Ctrl or Shift, or Command on a Mac."); return; }
                if (irs == 0 && isIr()) setMake (Make::nam);
                if (nams == 0 && ! isIr()) setMake (Make::cabinet);
            }
            bringIn (files);
        }

        // recordings of the signal that another program made: one is a capture, several are layers, and in a ring they are its spots
        void bringIn (juce::Array<juce::File> files)
        {
            struct ByName { static int compareElements (const juce::File& a, const juce::File& b) { return a.getFileName().compareNatural (b.getFileName()); } } byName;   // 2 before 10
            files.sort (byName);
            const int room = kMaxLayers - (int) kept.size();
            if (files.size() > room) { fail (room == 0 ? "All eight places are taken." : "There is room for " + juce::String (room) + (room == 1 ? " more recording, and " : " more recordings, and ") + juce::String (files.size()) + " were picked."); return; }
            io.stop(); step = Step::source; report = {}; takes.clear();
            juce::StringArray names; for (auto& f : files) names.add (f.getFileName());
            broughtIn = names.joinIntoString (", ");
            if (kept.empty()) blended = false;
            for (auto& f : files) blended = blended || isNam (f) || isImpulse (f);
            later (Busy::analysing, files.size() == 1 ? "Looking at " + names[0] + "..." : "Looking at the " + juce::String (files.size()) + " recordings...",
                   [this, files, first = kept.empty(), zero = ringDelay, around = ringOn, start = isIr() ? ir::kStart : 0.0]() -> std::function<void()>
            {
                auto h = std::make_shared<Heard>();
                h->all = kept;
                std::vector<int> open;
                for (int s = 0; s < ring::kSpots; ++s) if (std::none_of (kept.begin(), kept.end(), [s] (auto& l) { return l->spot == s; })) open.push_back (s);
                const auto& sent = isIr() ? *sweep : *signal;
                bool usable = true;
                for (int i = 0; i < files.size(); ++i)
                {
                    progress = (double) i / files.size();
                    double rate = 0;
                    const bool made = isNam (files[i]) || isImpulse (files[i]);   // not a recording: the signal is played through it here
                    juce::String problem;
                    auto rec = made ? playedThrough (files[i], sent, rate, problem) : readWav (files[i], rate);
                    if (problem.isNotEmpty()) return [this, f = files[i], problem] { fail (f.getFileName() + ": " + problem); };
                    if (rec.empty()) return [this, f = files[i]] { fail (f.getFileName() + " can't be read. Bounce it as a WAV, AIFF or FLAC."); };
                    const bool other = std::abs (rate - kRate) > 0.01;
                    if (other && ! made) rec = resample (rec, rate, kRate);
                    long begin = 0;
                    if (! made) rec = fromItsStart (rec, sent, isIr() ? 0.0 : 10.0, isIr() ? 20.0 : 37.0, begin);
                    auto r = examine (sent, rec, From::daw, start);
                    r.delay += (int) begin;
                    for (auto& c : r.checks) if (c.name == "Delay" && c.state == Check::good) if (made) { c.value = "Lined up"; c.text = "Its own delay is taken out."; } else { c.value = juce::String (r.delay / kRate, 3) + " s in"; c.text = "Where the signal starts in the file. It is lined up for you."; }
                    if (other) r.add (Check::note, "Sample rate", juce::String (rate / 1000.0, 1) + " kHz", made ? "Converted to 48 kHz." : "Converted to 48 kHz. A 48 kHz session is best.");
                    usable = usable && r.usable;
                    auto l = std::make_shared<Layer>();
                    l->spot = around ? open[(size_t) i] : -1;
                    l->name = around ? juce::String (ring::names[(size_t) l->spot]) : files[i].getFileNameWithoutExtension();
                    l->start = start;
                    if (i == 0) h->delay = r.delay;
                    l->late = r.delay - (first ? h->delay : zero);
                    l->timed = ! made && std::abs (l->late) < (double) at (0.1);   // from the same point in the session, so the distances are real
                    l->audio = files.size() + (int) kept.size() > 1 || around ? r.aligned : Mono();
                    h->all.push_back (l);
                    h->takes.emplace_back (l->name, std::move (r));
                }
                layOver (*h, usable);
                return [this, h, usable, first] { heard (*h, true, usable, first); };
            });
        }

    private:
        juce::String broughtIn;   // the files' names
        bool blended = false;     // some of the layers are finished NAMs or IRs

        static bool isNam (const juce::File& f) { return f.hasFileExtension ("nam"); }
        // a recording of the signal is never this short, and an IR never this long
        static bool isImpulse (const juce::File& f)
        {
            if (isNam (f)) return false;
            juce::AudioFormatManager formats; formats.registerBasicFormats();
            const std::unique_ptr<juce::AudioFormatReader> r (formats.createReaderFor (f));
            return r != nullptr && r->sampleRate > 0 && (double) r->lengthInSamples / r->sampleRate < 8.0;
        }
        // the signal through a .nam or an IR, with room around it for one that is early or late
        static Mono playedThrough (const juce::File& f, const Mono& sent, double& rate, juce::String& problem)
        {
            Mono x (at (0.1), 0.0f);
            x.insert (x.end(), sent.begin(), sent.end());
            x.resize (x.size() + at (1.0), 0.0f);
            Mono y;
            rate = kRate;
            if (isNam (f))
            {
                const auto m = openNam (f, problem);
                if (m == nullptr) return {};
                y = through (*m, x);
            }
            else
            {
                auto h = readWav (f, rate);
                if (h.empty()) return {};
                if (std::abs (rate - kRate) > 0.01) h = resample (h, rate, kRate);
                y = ir::convolve (x, h);
            }
            const float top = peakOf (y);
            if (! std::isfinite (top) || top < 1.0e-6f) { problem = "nothing comes out of it."; return {}; }
            for (auto& v : y) v *= 0.5f / top;   // a blend matches their loudness, so their own levels don't matter
            return y;
        }

        static juce::String noAudio() { return edition::plugin ? "Your DAW isn't running its audio." : "Turn on your interface in Audio settings first."; }
        // straight into another plugin 0 dB is right; this track may lead to real gear, so back to it is back to low
        void levelForSource()
        {
            const bool partner = sendC.getSelectedItemIndex() >= kFirstPartner;
            if (partner != toPartner) sendDb.setValue (partner ? 0.0 : -20.0, juce::dontSendNotification);
            toPartner = partner;
        }
        bool toPartner = false;
        static constexpr int kFirstPartner = 2;   // in a plugin: the outputs from here on are other TheUmbrellas

        // ---- checking and capturing ----
        juce::String sourceText() const
        {
            if (from == From::plugins) return chain.names().joinIntoString (" > ");
            if (from == From::daw) return broughtIn;
            if (ringOn) return sendC.getText() + " at " + juce::String (sendDb.getValue(), 1) + " dB, a ring of eight with " + mics[0].name.getText();
            juce::StringArray v; for (auto i : micsOn()) v.add (mics[i].name.getText() + " on " + mics[i].input.getText());
            return sendC.getText() + " at " + juce::String (sendDb.getValue(), 1) + " dB, back: " + v.joinIntoString (", ");
        }

        void run (bool whole)
        {
            const double start = isIr() ? ir::kStart : whole ? 0.0 : kQuickFrom;
            auto play = isIr() ? sweep : whole ? signal : std::make_shared<const Mono> (signal->begin() + (long) at (kQuickFrom), signal->begin() + (long) at (kQuickTo));
            step = whole ? Step::capture : Step::check;
            report = {}; takes.clear();
            const auto what = whole ? Busy::capturing : Busy::checking;
            if (from == From::plugins)
            {
                chain.begin();
                later (what, whole ? "Capturing the chain..." : "Checking the chain...", [this, play, start, whole]
                {
                    auto y = std::make_shared<Mono>(); bool stereo = false;
                    const bool ok = chain.render (*play, *y, stereo, [this] (double p) { progress = p; return ! cancel.load(); });
                    auto r = std::make_shared<Report>();
                    if (ok) *r = examine (*play, *y, From::plugins, start);
                    if (ok && stereo) r->add (Check::note, "Stereo", "One side", "The chain is stereo and a capture is mono, so the louder side is captured.");
                    return [this, ok, r, whole] { chain.end(); if (ok) { ray = keptRay; settings.resize (kept.size()); done (*r, whole); } else { step = Step::source; fail ("Stopped. Nothing was saved."); } };
                });
                return;
            }
            auto* d = devices.getCurrentAudioDevice();
            if (d == nullptr) { step = Step::source; fail (noAudio()); return; }
            if (stopTape) stopTape();
            const double rate = d->getCurrentSampleRate();
            const int out = sendC.getSelectedItemIndex();
            std::vector<int> in; playingIns = wanted();
            for (auto& w : playingIns) in.push_back (w.input);
            if (kept.empty()) { sameStream = true; ringDropouts = std::max (0, d->getXRunCount()); }
            const float db = (float) sendDb.getValue();
            dropouts = std::max (0, d->getXRunCount());
            lastPosition = 0; stalled = 0; returnDb = -100.0f;
            started = false;
            later (what, whole ? edition::plugin ? "Capturing. Leave the DAW's play and stop buttons alone." : "Capturing. Please don't touch the gear." : edition::plugin ? "Checking..." : "Checking. You should hear it in your gear.", [this, play, rate, out, in, db]
            {
                io.record (*play, rate, out, in, db);
                return [this] { started = true; if (cancel.load()) stopEverything(); };
            });
            playing = play; playingStart = start; playingWhole = whole;
        }
        std::shared_ptr<const Mono> playing;
        std::vector<In> playingIns;
        double playingStart = 0;
        bool playingWhole = false, started = false;

        struct Heard { std::vector<std::pair<juce::String, Report>> takes; Layers all; std::shared_ptr<const XRay> ray; int delay = 0; };
        void layOver (Heard& h, bool usable) const
        {
            std::stable_sort (h.all.begin(), h.all.end(), [] (auto& a, auto& b) { return a->spot < b->spot; });   // the front one, from the first pass, sets the time
            if (usable && h.all.size() > 1) h.ray = std::make_shared<const XRay> (*timeline(), h.all);
        }
        // what a pass, or a DAW, brought back, once it was looked at
        void heard (Heard& h, bool whole, bool usable, bool first)
        {
            if (h.all.size() == 1 && h.all[0]->spot < 0) { done (h.takes[0].second, whole); return; }
            // more than one: all of them have to be right, and then they meet on the X-ray
            takes = std::move (h.takes);
            for (auto& t : takes) t.second.aligned = {};
            if (! usable) { done (takes, whole); return; }
            ray = h.ray; if (! onRing()) settings.resize (h.all.size());
            busy = Busy::no;
            if (whole)
            {
                if (first) ringDelay = h.delay;
                setLayers (h.all, h.ray); takes.clear();
                step = onRing() && ringPass() * ringMics < ring::kSpots ? Step::source : Step::xray;   // on to the next spots
            }
            else step = Step::capture;
            refresh();
        }

        void deviceFinished()
        {
            started = false;
            auto* d = devices.getCurrentAudioDevice();
            const int lost = d != nullptr ? std::max (0, d->getXRunCount()) - dropouts : 0;
            later (Busy::analysing, "Looking at what came back...", [this, play = playing, start = playingStart, whole = playingWhole, ins = playingIns, lost, first = kept.empty(), zero = ringDelay,
                                                                              steady = onRing() && sameStream && (d == nullptr || std::max (0, d->getXRunCount()) == ringDropouts)]
            {
                auto h = std::make_shared<Heard>();
                h->all = kept;
                const auto got = io.results();
                bool usable = true;
                for (size_t i = 0; i < got.size(); ++i)
                {
                    auto r = examine (*play, got[i], From::outboard, start);
                    if (lost > 0)
                    {
                        r.add (Check::problem, "Dropouts", juce::String (lost), edition::plugin ? "The computer couldn't keep up. Choose a bigger buffer in your DAW." : "The computer couldn't keep up. Choose a bigger buffer in Audio settings.");
                        r.usable = false;
                    }
                    usable = usable && r.usable;
                    auto l = std::make_shared<Layer>();
                    if (i == 0) h->delay = r.delay;
                    l->name = ins[i].name; l->spot = ins[i].spot; l->start = start;
                    // while the interface runs on without a break its own delay stays the same, so a later pass of the ring still tells real distances
                    l->timed = first || steady;
                    l->late = r.delay - (first || ! steady ? h->delay : zero);
                    l->audio = got.size() + kept.size() > 1 || l->spot >= 0 ? r.aligned : Mono();
                    h->all.push_back (l);
                    h->takes.emplace_back (ins[i].name, std::move (r));
                }
                layOver (*h, usable);
                return [this, h, whole, usable, first] { heard (*h, whole, usable, first); };
            });
        }

        void done (const std::vector<std::pair<juce::String, Report>>& all, bool whole)   // one of several mics isn't right
        {
            Report r; r.usable = false;
            for (auto& [name, one] : all) for (auto& c : one.checks) if (c.state == Check::problem) r.checks.push_back ({ c.state, name + "'s " + c.name.toLowerCase(), c.value, c.text });
            done (r, whole);
        }

        void done (const Report& r, bool whole)
        {
            busy = Busy::no;
            report = r;
            if (! r.usable)
            {
                juce::StringArray names;
                for (auto& c : r.checks) if (c.state == Check::problem) names.addIfNotAlreadyThere (takes.empty() ? c.name.toLowerCase() : c.name);
                step = Step::source;
                const auto last = names[names.size() - 1]; names.remove (names.size() - 1);
                fail ("Not yet: look at " + (names.isEmpty() ? last : names.joinIntoString (", ") + " and " + last) + " on the right, fix it, and " + (from == From::daw ? "bring it in" : "check") + " again.");
                return;
            }
            if (! whole) { step = Step::capture; refresh(); return; }
            if (! kept.empty())   // a plugin chain captured to lie over what is on the X-ray
            {
                auto l = std::make_shared<Layer>(); l->name = nameE.getText(); l->audio = r.aligned; l->start = isIr() ? ir::kStart : 0.0;
                later (Busy::analysing, "Laying it over the others...", [this, l] { return addLater (l, {}); });
                return;
            }
            if (isIr()) { saveIr (std::make_shared<const Mono> (r.aligned)); return; }
            juce::String err;
            partner = {};
            package = Package::save (Package::home(), nameE.getText(), r, from, sourceText(), err);
            if (err.isNotEmpty()) { fail (err); return; }
            putNotebook (package);
            recording = std::make_shared<const Mono> (r.aligned);
            step = Step::train;
            refresh();
        }

        // ---- the .nam back, and listening ----
        void earlierMenu()
        {
            juce::PopupMenu m; m.setLookAndFeel (&style);
            const auto all = Package::all();
            if (all.empty()) m.addItem ("No captures yet", false, false, [] {});
            for (size_t i = 0; i < std::min<size_t> (all.size(), 30); ++i)
                m.addItem (all[i].name() + (all[i].model().existsAsFile() ? "   (trained)" : ""), [this, p = all[i]] { openPackage (p); });
            m.addSeparator();
            juce::PopupMenu x;
            for (size_t i = 0; i < std::min<size_t> (all.size(), 30); ++i) x.addItem (all[i].name(), [this, p = all[i]] { addRecording (p.name(), p.recording()); });
            m.addSubMenu ("Lay on the X-ray", x, ! all.empty() && ! ringOn);
            m.addItem ("X-ray a .nam file...", ! ringOn, false, [this] { chooseNam(); });
            m.addSeparator();
            m.addItem ("Edit a .nam's details...", [this]
            {
                chooser = std::make_unique<juce::FileChooser> ("The .nam", juce::File::getSpecialLocation (juce::File::userHomeDirectory).getChildFile ("Downloads"), "*.nam");
                chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [this] (const juce::FileChooser& fc) { if (fc.getResult() != juce::File()) openDetails (fc.getResult()); });
            });
            m.addItem ("Open a capture from another folder...", [this] { chooseCapture(); });   // brought here to be trained, on a USB stick say
            m.addItem ("Open the captures folder", [] { Package::home().createDirectory(); Package::home().revealToUser(); });
            m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (otherB));
        }

        void chooseCapture()
        {
            chooser = std::make_unique<juce::FileChooser> ("The capture's folder", juce::File::getSpecialLocation (juce::File::userDesktopDirectory));
            chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories, [this] (const juce::FileChooser& fc)
            {
                const Package p { fc.getResult() };
                if (p.folder == juce::File()) return;
                if (p.recording().existsAsFile()) openPackage (p); else fail ("That folder isn't a capture: there is no recording.wav in it.");
            });
        }

        // ---- training on this computer ----
        void trainHere()
        {
            if (! Trainer::installed())
            {
                if (isShowing()) juce::URL ("https://github.com/rockymountainmusicman/TheUmbrella/releases").launchInDefaultBrowser();
                fail ("The trainer isn't installed on this computer yet. Its download page is open in your browser. Install it, then press this again.");
                return;
            }
            trainer = std::make_shared<Trainer>();
            later (Busy::training, "Timing the real training on this computer, about a minute...", [this, t = trainer]
            {
                double round = 0;
                const auto problem = t->run ({ "speed", TestSignal::file().getFullPathName() }, [&round] (const juce::var& v) { if (v["at"] == "speed") round = v["round"]; });
                return [this, round, problem]
                {
                    trainer = nullptr;
                    if (problem.isNotEmpty()) { fail (problem); return; }
                    busy = Busy::no; roundSeconds = round * (partner.folder == juce::File() ? 1 : 2);
                    refresh();
                    message = "On this computer, Standard takes " + Trainer::words (roundSeconds * 100) + ". Choose how long to train."; repaint (foot());
                    askRounds();
                };
            });
        }
        void askRounds()
        {
            if (! isShowing()) return;
            juce::PopupMenu m; m.setLookAndFeel (&style);
            m.addSectionHeader ("On this computer");
            for (auto& [name, rounds] : { std::pair { "Quick test", 10 }, { "Standard", 100 }, { "Extra", 300 } })
                m.addItem (juce::String (name) + ", " + juce::String (rounds) + " rounds: " + Trainer::words (roundSeconds * rounds), [this, n = rounds] { trainFor (n); });
            m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (trainB));
        }
    public:
        void trainFor (int rounds)
        {
            const bool two = partner.folder != juce::File();
            const Package a = two ? leftOf() : package, b = two ? rightOf() : Package {};
            juce::StringArray what { "train", TestSignal::file().getFullPathName(), a.recording().getFullPathName(), a.model().getFullPathName() };
            if (two) what.addArray ({ b.recording().getFullPathName(), b.model().getFullPathName() });
            what.addArray ({ "--rounds", juce::String (rounds), "--name", a.name() });
            trainer = std::make_shared<Trainer>();
            later (Busy::training, "Training. It takes " + (roundSeconds > 0 ? Trainer::words (roundSeconds * rounds) : juce::String ("a while")) + ". Leave TheUmbrella open.",
                   [this, what, t = trainer, safe = juce::Component::SafePointer<View> (this)]
            {
                const auto problem = t->run (what, [this, safe] (const juce::var& v)
                {
                    if (v["at"] != "round") return;
                    const int done = v["done"], of = v["of"];
                    progress = (double) done / juce::jmax (1, of);
                    juce::MessageManager::callAsync ([safe, done, of, left = (double) v["left"]]
                    {
                        if (safe == nullptr || safe->busy != Busy::training) return;
                        safe->message = "Training: round " + juce::String (done) + " of " + juce::String (of) + (done < of ? ", " + Trainer::words (left) + " to go. Leave TheUmbrella open." : juce::String (". Nearly there."));
                        safe->repaint (safe->foot());
                    });
                });
                return [this, problem]
                {
                    trainer = nullptr;
                    if (problem == "Stopped.") { fail ("Training stopped. The recording is still here, so you can start it again."); return; }
                    if (problem.isNotEmpty()) { fail ("The training didn't work: " + problem); return; }
                    for (auto* p : { &package, &partner }) if (p->folder != juce::File()) fillModel (*p, true);
                    loadModel (package.model());
                };
            });
        }
    private:
        std::shared_ptr<Trainer> trainer;
        double roundSeconds = 0;   // how long one round takes here, both sides of a pair together

        void chooseModel()
        {
            chooser = std::make_unique<juce::FileChooser> ("The trained capture", juce::File::getSpecialLocation (juce::File::userHomeDirectory).getChildFile ("Downloads"), "*.nam");
            chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [this] (const juce::FileChooser& fc)
            { if (fc.getResult() != juce::File()) loadModel (fc.getResult()); });
        }

        void loadModel (const juce::File& f)
        {
            later (Busy::scoring, "Playing the capture against the original...", [this, f, s = signal, r = recording, right = package.isRight(), other = partner]
            {
                auto sc = std::make_shared<Score>(), sd = std::make_shared<Score>();
                if (other.folder == juce::File() || ! other.model().existsAsFile()) *sc = score (f, *s, *r);
                else   // both sides are here now
                {
                    double rate = 0;
                    const auto rec = readWav (other.recording(), rate);
                    *sc = score (right ? other.model() : f, *s, right ? rec : *r);
                    if (sc->problem.isEmpty()) *sd = score (right ? f : other.model(), *s, right ? *r : rec, &sc->lag);
                    if (sd->problem.isNotEmpty()) sc->problem = sd->problem;
                }
                return [this, f, sc, sd]
                {
                    if (sc->problem.isNotEmpty()) { fail (sc->problem); return; }
                    busy = Busy::no; result = passage = *sc; side = passageSide = *sd; step = Step::listen;
                    if (f != package.model() && ! f.copyFileTo (package.model())) { fail ("Couldn't copy the .nam into the capture's folder."); return; }
                    if (f != package.model()) fillModel (package, false);
                    if (partner.folder != juce::File() && sd->original.empty()) { openPackage (partner); return; }   // the other side's turn
                    refresh();
                    if (dry != nullptr) listenAgain();
                };
            });
        }

        void togglePlay()
        {
            if (io.active()) { io.stop(); refresh(); return; }
            play (0.0);
        }
        void play (double from)
        {
            auto* d = devices.getCurrentAudioDevice();
            if (d == nullptr) { fail (noAudio()); return; }
            if (stopTape) stopTape();
            io.choose (capturedB.getToggleState());
            const DevicePass::Right other { side.original, side.captured };
            // all at the same gain, brought to a comfortable level
            const float db = std::min (-1.0f - toDb (std::max ({ peakOf (result.original), peakOf (result.captured), peakOf (side.original), peakOf (side.captured) })), -20.0f - toDb (std::max (rmsOf (result.original), rmsOf (side.original))));
            io.audition (result.original, result.captured, d->getCurrentSampleRate(), 0, 1, db, from, side.original.empty() ? nullptr : &other);
            refresh();
        }

        void copyMenu()
        {
            juce::PopupMenu m; m.setLookAndFeel (&style);
            const auto all = tracks ? tracks() : std::vector<Track>();
            if (all.empty()) m.addItem ("No track has anything in its inserts", false, false, [] {});
            for (auto& t : all) m.addItem (t.name, [this, name = t.name]
            {
                for (auto& now : tracks()) if (now.name == name)   // looked up again: the console may have changed while the menu was open
                {
                    const auto err = chain.copyFrom (host, *now.rack);
                    changed();
                    if (err.isNotEmpty()) fail (err);
                    return;
                }
            });
            m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (copyB));
        }

        // ---- the clock ----
    public:
        void followDevice()   // a plugin calls it too, before it puts a session's setup in
        {
            // the interface's channels, when it changes
            juce::String now;
            auto* d = devices.getCurrentAudioDevice();
            auto names = [] (const juce::StringArray& all, const juce::BigInteger& on) { juce::StringArray v; for (int i = 0; i < all.size(); ++i) if (on[i]) v.add (all[i]); return v; };
            juce::StringArray outs, ins;
            if (d != nullptr)
            {
                outs = names (d->getOutputChannelNames(), d->getActiveOutputChannels());
                ins = names (d->getInputChannelNames(), d->getActiveInputChannels());
                now = d->getName() + "|" + juce::String (d->getCurrentSampleRate()) + "|" + outs.joinIntoString ("|") + "||" + ins.joinIntoString ("|");
            }
            if (now != deviceNow)
            {
                deviceNow = now;
                const auto sentTo = sendC.getText();
                sendC.clear (juce::dontSendNotification);
                for (int i = 0; i < outs.size(); ++i) sendC.addItem (outs[i], i + 1);
                for (size_t m = 0; m < mics.size(); ++m)   // each keeps its input if it is still there; to begin with, the first one is on
                {
                    auto& c = mics[m].input;
                    const auto was = c.getText();
                    c.clear (juce::dontSendNotification);
                    c.addItem ("Off", kOff);
                    for (int i = 0; i < ins.size(); ++i) c.addItem (ins[i], i + 1);
                    c.setSelectedId (ins.contains (was) ? ins.indexOf (was) + 1 : m == 0 && ! ins.isEmpty() ? 1 : kOff, juce::dontSendNotification);
                }
                sendC.setSelectedItemIndex (outs.size() > 2 ? 2 : outs.size() - 1, juce::dontSendNotification);   // not the speakers, if there is another
                if (edition::plugin)   // this track, until there is a second TheUmbrella to send from; then as it was chosen
                {
                    const int was = outs.indexOf (sentTo);
                    sendC.setSelectedItemIndex (was >= kFirstPartner ? was : outs.size() > kFirstPartner ? kFirstPartner : 0, juce::dontSendNotification);
                    levelForSource();
                }
                if (io.active() && step >= Step::xray) io.stop();
                askedRate = false; if (std::abs (rateOf() - rateTaken) > 0.5) rateTaken = 0.0;
                changed(); refresh();
            }
        }
    private:
        void timerCallback() override
        {
            chain.collect();
            followDevice();
            // the chain as loaded
            juce::StringArray c;
            for (int s = 0; s < Chain::kSlots; ++s)
            {
                const auto u = chain.unit (s);
                const auto t = juce::String (s + 1) + "   " + (u == nullptr ? juce::String ("Empty") : u->name() + (u->bypassed.load() ? " (off)" : ""));
                slots[(size_t) s].setButtonText (t);
                slots[(size_t) s].setColour (juce::TextButton::textColourOffId, u == nullptr ? look::soft : look::ink);
                c.add (t);
            }
            if (const auto t = c.joinIntoString ("|"); t != chainNow) { chainNow = t; if (from == From::plugins) changed(); }

            if (started && (busy == Busy::checking || busy == Busy::capturing))
            {
                progress = io.progress();
                if (io.finished()) { deviceFinished(); return; }
                if (const float p = io.takePeak(); p > 0) returnDb = std::max (toDb (p), returnDb - 2.0f);
                stalled = io.position() == lastPosition ? stalled + 1 : 0;
                lastPosition = io.position();
                if (io.lostTheSong())
                {
                    io.stop(); started = false; step = Step::source;
                    fail ("The song stopped, started or jumped in the middle, so the take was thrown away. Turn its loop off, and leave play and stop alone.");
                    return;
                }
                if (edition::plugin && stalled > 45)
                {
                    io.stop(); started = false; step = Step::source;
                    fail (sendC.getSelectedItemIndex() >= kFirstPartner ? "No audio is arriving. Both tracks have to be running: turn on input monitoring, or press play in your DAW first."
                                                                        : "No audio is arriving: your DAW isn't running this track. Turn on its input monitoring, or press play first.");
                    return;
                }
                if (stalled > 45) { io.stop(); started = false; step = Step::source; fail ("The interface stopped answering, so the take was thrown away. Check its cable and Audio settings."); return; }
            }
            if (redo > 0 && --redo == 0 && step == Step::edit) workOutEdit();
            if (remix > 0 && --remix == 0 && io.active() && step == Step::xray) playMix (0.0);
            if (busy != Busy::no) repaint (foot());
        }
    };

    class Window final : public juce::DocumentWindow
    {
    public:
        Window (InsertHost& h, juce::AudioDeviceManager& d, DevicePass& p) : DocumentWindow ("TheUmbrella", look::paper, closeButton | minimiseButton), view (h, d, p)
        {
            setUsingNativeTitleBar (true);
            setContentNonOwned (&view, true);
            setResizable (false, false);
            centreWithSize (getWidth(), getHeight());
        }
        void closeButtonPressed() override { view.leave(); setVisible (false); }
        View view;
    };
}
