#pragma once

// TheUmbrella: the panel. How it looks is in UmbrellaLook.h; this is what it does, step by step.
//   Source   real gear on a cable or in front of up to four mics (outboard), or a plugin chain
//   Check    twelve seconds of the signal: level, delay, noise, and how far apart the mics are
//   Capture  the whole 3:10, checked again
//   X-ray    several mics, or several captures, lined up and laid over each other, and mixed into one recording
//   Train    in Google Colab, with the notebook that is saved beside the recording
//   Listen   the trained .nam against the original, on playing it never heard
// A cabinet or a reverb becomes an IR instead: a sweep, no training, and the last two steps are Save and Listen.
// Templates set all of this up for a kind of gear; your own setups can be kept as templates too.
// One recording by itself goes from Capture straight to Train.
#include "UmbrellaLook.h"
#include "DarkTitle.h"

namespace umbrella
{
    class View final : public juce::Component, private juce::Timer
    {
    public:
        static constexpr int kMics = 4;   // inputs in one pass

        // tracks: the console's tracks with something in their inserts, to copy a chain from
        struct Track { juce::String name; InsertRack* rack; };
        std::function<std::vector<Track>()> tracks;
        std::function<void()> stopTape;
        std::function<void()> audioSettings;   // TheUmbrella on its own opens them from its panel; in the DAW they are on the console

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

            for (auto* b : { &outboardB, &pluginsB }) { b->setClickingTogglesState (true); b->setRadioGroupId (1); addAndMakeVisible (*b); }
            outboardB.setTooltip ("Real gear: out of the interface, through your amp or pedal, and back in");
            pluginsB.setTooltip ("Plugins, NAMs and IRs, played through inside the app");
            outboardB.onClick = [this] { if (outboardB.getToggleState()) setFrom (From::outboard); };
            pluginsB.onClick = [this] { if (pluginsB.getToggleState()) setFrom (From::plugins); };

            sendC.onChange = [this] { changed(); };
            addChildComponent (sendC);
            sendC.setTooltip ("The output your gear is plugged into");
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
            look::onPaper (sendDb);
            sendDb.setRange (-40.0, 0.0, 0.5);
            sendDb.setValue (-20.0, juce::dontSendNotification);
            sendDb.setDoubleClickReturnValue (true, -20.0);
            sendDb.setTextValueSuffix (" dB");
            sendDb.setTextBoxStyle (juce::Slider::TextBoxRight, false, 62, 22);
            sendDb.setTooltip ("How loud the test signal leaves the interface. Start low and come up.");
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
            settingsB.setTooltip ("Your interface, its inputs and outputs, and the buffer size");
            settingsB.onClick = [this] { if (audioSettings) audioSettings(); };
            addChildComponent (settingsB);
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
            filesB.onClick = [this] { if (isIr()) irFile.revealToUser(); else if (package.folder.exists()) package.recording().revealToUser(); };
            for (auto* b : { &originalB, &capturedB }) { b->setClickingTogglesState (true); b->setRadioGroupId (2); }
            originalB.setToggleState (true, juce::dontSendNotification);
            originalB.onClick = [this] { io.choose (false); };
            capturedB.onClick = [this] { io.choose (true); };
            for (auto* b : { &colabB, &filesB, &originalB, &capturedB }) addChildComponent (*b);


            addChildComponent (plate);
            plate.before.onClick = plate.after.onClick = [this] { io.choose (plate.lined()); drawPlate(); };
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
            if (TestSignal::file().existsAsFile()) loadSignal();
            refresh();
        }

        ~View() override
        {
            stopTimer();
            cancel = true; ++mixing;
            io.stop();
            worker.removeAllJobs (true, 60000);
            for (int s = 0; s < Chain::kSlots; s += InsertRack::kSlots) host.forget (chain.rackOf (s));   // their windows go before the plugins do
            setLookAndFeel (nullptr);
        }

        // the window was closed: nothing may go on sounding
        void leave() { ++mixing; if (busy != Busy::no) stopEverything(); io.stop(); refresh(); }

        // ---- for the app's own checks (and a session of the panel without a mouse) ----
        Chain& pluginChain() { return chain; }
        void setFrom (From f)
        {
            from = f;
            (f == From::outboard ? outboardB : pluginsB).setToggleState (true, juce::dontSendNotification);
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
        static juce::File templatesFolder() { return edition::documents().getChildFile ("TheUmbrella templates"); }

        // the ones that come with it
        static std::vector<std::unique_ptr<juce::XmlElement>> templates()
        {
            struct T { const char* name; int make; bool outboard; double send; std::vector<const char*> mics; const char* hint; };
            const std::vector<const char*> four { "SM57", "Vin Vet", "TLM102", "Tube condenser" };
            const std::vector<T> all {
                { "Amp into a load box", 0, true, -20, { "Line" }, "Output to the amp's input, amp to the load box, its line out to your input. A tube amp must always have a load or a speaker." },
                { "Amp and cabinet, one mic", 0, true, -20, { "SM57" }, "Output to the amp's input, a mic on its speaker. The NAM will be the amp and the cabinet together." },
                { "Amp and cabinet, four mics", 0, true, -20, four, "Output to the amp's input, four mics on its speaker. They are lined up for you after the check." },
                { "Pedal or preamp", 0, true, -20, { "Line" }, "Output to the pedal's input, and its output to your input. A reamp box helps if it sounds thin or too bright." },
                { "Plugin chain", 0, false, 0, {}, edition::umbrella ? "Load the plugins above. Turn off reverb, delay and modulation." : "Load the plugins above, or copy them from a track. Turn off reverb, delay and modulation." },
                { "Cabinet, one mic", 1, true, -20, { "SM57" }, "Output to a clean power amp, that to the cabinet, a mic on the speaker. Keep it clean and not too loud." },
                { "Cabinet, four mics", 1, true, -20, four, "Output to a clean power amp, that to the cabinet, four mics on the speaker. Each gets its own IR, and so does the mix." },
                { "Cabinet or EQ plugin", 1, false, 0, {}, "Load a cabinet or an EQ. Leave out amps and drives: an IR can't hold distortion." },
                { "Reverb unit, plate or spring", 2, true, -20, { "Line" }, "Output to the unit's input, its output to your input. Set the unit fully wet." },
                { "Room", 2, true, -20, { "TLM102" }, "Output to a speaker in the room, a mic where you would listen. Keep still and quiet while it plays." },
                { "Reverb plugin", 2, false, 0, {}, "Load a reverb, fully wet, with its modulation off." } };
            std::vector<std::unique_ptr<juce::XmlElement>> v;
            for (auto& t : all)
            {
                auto x = std::make_unique<juce::XmlElement> ("UmbrellaTemplate");
                x->setAttribute ("name", t.name); x->setAttribute ("make", t.make); x->setAttribute ("outboard", t.outboard);
                x->setAttribute ("sendDb", t.send); x->setAttribute ("hint", t.hint);
                for (size_t i = 0; i < t.mics.size(); ++i) { auto* m = x->createNewChildElement ("Mic"); m->setAttribute ("name", t.mics[i]); m->setAttribute ("index", (int) i); }
                v.push_back (std::move (x));
            }
            return v;
        }

        void applyTemplate (const juce::XmlElement& x)
        {
            if (busy != Busy::no || step > Step::capture) return;
            setMake ((Make) juce::jlimit (0, 2, x.getIntAttribute ("make")));
            const bool out = x.getBoolAttribute ("outboard", true);
            juce::StringArray problems;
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
            setFrom (out ? From::outboard : From::plugins);
            if (! problems.isEmpty()) fail (problems.joinIntoString (" "));
        }

        // the setup as it stands, under the capture's name
        std::unique_ptr<juce::XmlElement> currentSetup() const
        {
            auto x = std::make_unique<juce::XmlElement> ("UmbrellaTemplate");
            x->setAttribute ("name", nameE.getText()); x->setAttribute ("make", (int) make); x->setAttribute ("outboard", from == From::outboard);
            x->setAttribute ("sendDb", sendDb.getValue()); x->setAttribute ("send", sendC.getText()); x->setAttribute ("hint", hint);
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
                return [this, p, r, rate, bands]
                {
                    if (std::abs (rate - kRate) > 0.01 || r->size() != (size_t) kSignalLength) { fail ("That capture's recording is damaged."); return; }
                    busy = Busy::no; package = p; recording = r; makeB[0].setToggleState (true, juce::dontSendNotification); make = Make::nam; nameE.setText (p.name(), juce::dontSendNotification); report = {}; clearLayers(); report.bands = bands; step = Step::train;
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
            if (! plate.isVisible())
            {
                auto m = middle();
                const auto caption = m.removeFromBottom (24);
                look::engraving (g, m.toFloat(), report.bands);
                g.setColour (look::ink); g.setFont (look::text (14.0f));
                g.drawText (report.bands != Bands {} ? "What comes back, by frequency (Hz). Yellower is stronger." : "The canopy lights up with what comes back.", caption, juce::Justification::centred);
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
            const bool out = from == From::outboard;
            auto pick = l.removeFromTop (28);
            outboardB.setBounds (pick.removeFromLeft (pick.getWidth() / 2).withTrimmedRight (4));
            pluginsB.setBounds (pick.withTrimmedLeft (4));
            l.removeFromTop (8);
            for (auto* x : std::initializer_list<juce::Component*> { &sendC, &sendDb }) x->setVisible (out);
            for (auto& m : mics) { m.name.setVisible (out); m.input.setVisible (out); }
            for (auto& b : slots) b.setVisible (! out);
            copyB.setVisible (! out && ! edition::umbrella); settingsB.setVisible (edition::umbrella); rights.setVisible (! out);
            if (out)
            {
                settingsB.setBounds (l.withHeight (22).removeFromRight (124).translated (0, -6));
                l.removeFromTop (18); sendC.setBounds (l.removeFromTop (28)); l.removeFromTop (6);
                l.removeFromTop (18); sendDb.setBounds (l.removeFromTop (24)); l.removeFromTop (6);
                l.removeFromTop (18);
                for (auto& m : mics)
                {
                    auto r = l.removeFromTop (27); l.removeFromTop (4);
                    m.disc = r.removeFromLeft (26).withSizeKeepingCentre (19, 19).translated (-3, 0);
                    m.input.setBounds (r.removeFromRight (108)); m.name.setBounds (r.withTrimmedRight (5));
                }
            }
            else
            {
                for (auto& b : slots) { b.setBounds (l.removeFromTop (27)); l.removeFromTop (4); }
                l.removeFromTop (4);
                (edition::umbrella ? settingsB : copyB).setBounds (l.removeFromTop (28)); l.removeFromTop (6);
                rights.setBounds (l.removeFromTop (24).translated (-3, 0));
            }
            l.removeFromTop (6);
            nameLabel = l.removeFromTop (19);
            nameE.setBounds (l.removeFromTop (32));
            l.removeFromTop (8);
            hintArea = l;

            plate.setBounds (middle());
            auto rr = right(); rr.removeFromTop (32);
            placeGuitar();
            for (auto& row : rows) row.setBounds (rr.removeFromTop (71));

            auto r = right();
            auto buttons = r.removeFromBottom (80);
            colabB.setBounds (buttons.removeFromTop (36)); buttons.removeFromTop (8); filesB.setBounds (buttons.removeFromTop (36));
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
        enum class Step { source, check, capture, xray, train, listen };
        enum class Busy { no, loading, downloading, checking, capturing, analysing, scoring };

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
        Score passage;                         // the trained .nam on that passage, to go back to
        juce::String hint;                     // what the template says about the cables
        Step step = Step::source;
        Busy busy = Busy::no;
        std::shared_ptr<const Mono> signal;    // NAM's test signal, once it is here
        Report report;                         // of the last check or capture
        Package package;
        std::shared_ptr<const Mono> recording; // the capture's, for scoring the .nam
        Score result;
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
        juce::TextButton outboardB { "Outboard" }, pluginsB { "Plugin chain" }, copyB { "Copy from a track..." }, settingsB { "Audio settings..." }, mainB, otherB,
                         colabB { "Open Google Colab" }, filesB { "Show the files" }, originalB { "Original" }, capturedB { "Capture" };
        std::array<juce::TextButton, Chain::kSlots> slots;
        struct Mic { juce::ComboBox name, input; juce::Rectangle<int> disc; };
        static constexpr int kOff = 1000;      // the "Off" item's id
        std::array<Mic, kMics> mics;
        juce::ComboBox sendC;
        look::Plate plate;
        juce::ComboBox guitarC;
        std::array<look::LayerRow, kMaxLayers> rows;
        juce::Slider sendDb { juce::Slider::LinearHorizontal, juce::Slider::TextBoxRight };
        juce::ToggleButton rights { "Its license lets me capture it" };
        juce::TextEditor nameE;
        std::unique_ptr<juce::FileChooser> chooser;
        juce::Rectangle<int> nameLabel, hintArea, footText, markArea;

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
            const char* names[] { "Source", "Check", "Capture", "X-ray", isIr() ? "Save" : "Train", "Listen" };
            constexpr int n = 6, w = 112;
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
                label (sendC.getBounds(), "Send to your gear"); label (sendDb.getBounds(), "Send level");
                label (left().withY (mics[0].name.getY()), "What comes back, and on which input");
                for (size_t i = 0; i < mics.size(); ++i) { const bool open = step <= Step::capture && kept.size() + i < (size_t) kMaxLayers; look::disc (g, mics[i].disc.toFloat(), open ? kept.size() + i : i, open && inputOf (i) >= 0); }
            }
            g.setColour (look::soft); g.setFont (look::text (13.5f));
            g.drawText ("Capture name", nameLabel, juce::Justification::centredLeft);
            if (from == From::outboard && sendC.getSelectedItemIndex() >= 0 && sendC.getSelectedItemIndex() < 2)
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
            t.draw (g, r.removeFromTop ((int) std::ceil (t.getHeight()) + 4).toFloat()); r.removeFromTop (8);
        }

        void paintRight (juce::Graphics& g)
        {
            auto r = right();
            if (step == Step::xray) { heading (g, r, kept.size() == 1 ? "One layer" : "The layers"); return; }
            if (step == Step::train)
            {
                heading (g, r, "Train it"); r.removeFromTop (34);
                paragraph (g, r.withTrimmedBottom (88), "Your recording is saved. Google's free computers can train it:\n\n"
                              "1. Open Google Colab, choose Upload, and pick TheUmbrella.ipynb from this capture's folder.\n\n"
                              "2. Run its steps from the top. When it asks for a recording, give it recording.wav from the same folder.\n\n"
                              "3. Come back here with the .nam it gives you.\n\n"
                              "You can close this and come back later: Earlier captures keeps your place.");
                return;
            }
            if (step == Step::listen && isIr())
            {
                heading (g, r, "Saved"); r.removeFromTop (34);
                paragraph (g, r.withTrimmedBottom (88), irFile.getFileName() + (edition::umbrella ? "\n\nLoad it in anything that takes an IR: 48 kHz, 24-bit, mono." : "\n\nLoad it in any insert slot with Impulse response (IR), or in anything else that takes an IR: 48 kHz, 24-bit, mono.")
                              + (kept.size() > 1 ? "\n\nEach mic has its own IR beside it, in step with the others." : "")
                              + "\n\nPress Play to hear a dry guitar, and the same through the IR.");
                guitarLabel (g);
                return;
            }
            if (step == Step::listen)
            {
                heading (g, r, "Match"); r.removeFromTop (36);
                g.setColour (look::green); g.setFont (look::title (52.0f));
                g.drawText (juce::String (result.error * 100.0, result.error < 0.1 ? 2 : 1) + "%", r.removeFromTop (56), juce::Justification::centredLeft);
                paragraph (g, r, juce::String (result.words()) + ". This is how much of the original the capture misses, on playing it never heard in training. Lower is better.\n\n"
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
                    const size_t at = kept.size() + i;
                    juce::StringArray words;
                    if (ray != nullptr && at < ray->size()) words.add (whereText (at) + ".");
                    if (worst != nullptr) words.add (worst->name + ": " + worst->text); else words.add ("Clean and loud enough.");
                    entry (g, r, name, juce::String (rep.peakDb, 1) + " dB", words.joinIntoString (" "), worst != nullptr && worst->state == Check::problem, (int) at);
                }
                return;
            }
            if (report.checks.empty())
            {
                paragraph (g, r, busy == Busy::no || busy == Busy::loading || busy == Busy::downloading
                                     ? (isIr() ? "Press Check to play a sweep. Level, delay, noise and distortion show up here." : "Press Check to play twelve seconds of the test signal. Level, delay and noise show up here.")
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

        void clearLayers() { kept.clear(); ray = keptRay = nullptr; settings.clear(); takes.clear(); }

        void drawPlate() { plate.show (ray, settings); }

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
                               + (t.alike > 0.9 ? ", so one of them could go." : "."));
            juce::StringArray adds;
            for (size_t i = 0; i < ray->size() && on > 1; ++i) if (settings[i].on)
                if (const auto a = ray->adds (i, settings); a.first > 0) adds.add (ray->all()[i]->name + " is strongest " + (a.first < 45 ? "below " + hertz (a.second) : a.second > 15500 ? "above " + hertz (a.first) : "from " + hertz (a.first) + " to " + hertz (a.second)));
            if (! adds.isEmpty()) { while (adds.size() > 3) adds.remove (adds.size() - 1); v.add (adds.joinIntoString ("; ") + "."); }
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
            kept = all; ray = keptRay = std::move (x);
            settings.resize (kept.size());
        }

        // ---- the guitar ----
        static juce::String guitarName (size_t i) { const auto& p = guitar::pickups()[i]; return juce::String (p.group).upToFirstOccurrenceOf (",", false, false) + ", " + juce::String (p.name).toLowerCase(); }

        void placeGuitar()
        {
            if (step == Step::xray) guitarC.setBounds (plate.getRight() - 16 - 212, plate.getY() + 14, 212, 26);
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
            if (! isIr() && dry == nullptr) { result = passage; refresh(); playOn(); return; }
            later (Busy::scoring, "Playing the guitar through it...", [this, f = isIr() ? irFile : package.model()]
            {
                auto s = std::make_shared<Score> (result);
                s->original = dryGuitar (dry, signal);
                juce::String problem;
                throughCapture (*s, f, problem);
                return [this, s, problem] { busy = Busy::no; if (problem.isNotEmpty()) { fail (problem); return; } result = *s; refresh(); playOn(); };
            });
        }
        void playOn() { if (io.active()) { const double t = io.seconds(); io.stop(); play (t); } }

        // s.original through an IR or a .nam, equally loud, so it is the tone that is compared
        void throughCapture (Score& s, const juce::File& f, juce::String& problem) const
        {
            if (isIr()) { double rate = 0; s.captured = ir::convolve (s.original, readWav (f, rate)); }
            else if (auto m = openNam (f, problem))
            {
                Mono x (at (0.5), 0.0f);   // a little quiet first, for the model to settle
                x.insert (x.end(), s.original.begin(), s.original.end());
                const auto y = through (*m, x);
                s.captured.assign (y.begin() + (long) at (0.5), y.end());
            }
            const float g = (float) (rmsOf (s.original) / std::max (1e-9, rmsOf (s.captured)));
            for (auto& v : s.captured) v *= g;
        }

        void playMix (double from)
        {
            auto* d = devices.getCurrentAudioDevice();
            if (d == nullptr) { fail ("The interface is off. Turn it on in Audio settings."); return; }
            if (stopTape) stopTape();
            const int turn = ++mixing;
            worker.addJob ([this, turn, from, x = ray, set = settings, picked = dry, guitar = signal, swept = sweep, space = make == Make::space, rate = d->getCurrentSampleRate(), safe = juce::Component::SafePointer<View> (this)]
            {
                if (turn != mixing.load()) return;
                // the last passage, which every whole capture has; both ways equally loud, so it is the tone that is compared
                std::shared_ptr<Mono> a, b;
                if (swept != nullptr)
                {
                    const Mono plain = dryGuitar (picked, guitar);
                    a = std::make_shared<Mono> (ir::convolve (plain, ir::impulse (mix (*x, set, false), *swept, space).sound));
                    b = std::make_shared<Mono> (ir::convolve (plain, ir::impulse (mix (*x, set, true), *swept, space).sound));
                }
                else { a = std::make_shared<Mono> (mix (*x, set, false, 181, 189)); b = std::make_shared<Mono> (mix (*x, set, true, 181, 189)); }
                for (auto* v : { a.get(), b.get() })
                {
                    const float g = (float) std::pow (10.0, std::min (-1.0 - toDb (peakOf (*v)), -20.0 - toDb (rmsOf (*v))) / 20.0);
                    for (auto& s : *v) s *= g;
                }
                juce::MessageManager::callAsync ([this, safe, turn, a, b, rate, from]
                {
                    if (safe == nullptr || turn != mixing.load() || step != Step::xray || a->empty()) return;
                    const double now = io.active() ? io.seconds() : from;
                    io.choose (plate.lined());
                    io.audition (*a, *b, rate, 0, 1, 0.0f, now);
                    refresh();
                });
            });
        }

        void addMenu()
        {
            juce::PopupMenu m;
            const bool room = kept.size() < (size_t) kMaxLayers;
            m.addItem ("Record more mics on the same gear", room, false, [this] { io.stop(); setFrom (From::outboard); step = Step::source; report = {}; refresh(); });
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

        void saveMix()
        {
            io.stop(); ++mixing;
            juce::StringArray names;
            for (size_t i = 0; i < kept.size(); ++i) if (settings[i].on) names.add (kept[i]->name);
            if (isIr()) { saveIr (nullptr); return; }
            later (Busy::analysing, "Mixing " + names.joinIntoString (", ") + "...", [this, x = ray, set = settings, name = nameE.getText(), what = names.joinIntoString (" + "), f = from]
            {
                auto r = std::make_shared<Report> (analyse (*signal, mix (*x, set, true), From::outboard));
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
                    if (err.isEmpty() && ! p.saveMics (*x, set)) err = "The mix is saved, but its separate mics couldn't be. Is the disk full?";
                }
                return [this, r, p, err]
                {
                    if (err.isNotEmpty()) { fail (err); return; }
                    busy = Busy::no; package = p; report = *r;
                    package.notebook().replaceWithData (MdawAssets::TheUmbrella_ipynb, (size_t) MdawAssets::TheUmbrella_ipynbSize);
                    recording = std::make_shared<const Mono> (std::move (r->aligned));
                    step = Step::train;
                    refresh();
                };
            });
        }

        // an IR of one take, or of the mix on the X-ray
        void saveIr (std::shared_ptr<const Mono> take)
        {
            later (Busy::analysing, "Working out the IR...", [this, take, x = take == nullptr ? ray : nullptr, set = settings, name = nameE.getText()]
            {
                const Mono rec = take != nullptr ? *take : mix (*x, set, true);
                juce::String err;
                const auto f = ir::save (ir::home(), name, rec, *sweep, make == Make::space, x.get(), set, err);
                auto s = std::make_shared<Score>();
                const auto bands = bandsOf (rec, at (ir::kFrom - ir::kStart), rec.size());
                if (err.isEmpty()) { s->original = dryGuitar (dry, signal); throughCapture (*s, f, err); }
                return [this, f, s, err, bands]
                {
                    if (err.isNotEmpty()) { fail (err); return; }
                    busy = Busy::no; irFile = f; result = *s; report.bands = bands; step = Step::listen;
                    refresh();
                };
            });
        }

        void templateMenu()
        {
            juce::PopupMenu m;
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
        bool deviceReady() const { return devices.getCurrentAudioDevice() != nullptr && sendC.getSelectedItemIndex() >= 0 && ! micsOn().empty(); }
        bool sourceReady() const { return from == From::outboard ? deviceReady() : ! chain.empty() && rights.getToggleState(); }

        void refresh()
        {
            const bool free = busy == Busy::no, setup = free && step <= Step::capture;
            for (auto* c : std::initializer_list<juce::Component*> { &outboardB, &pluginsB, &sendC, &sendDb, &copyB, &rights, &nameE, &templatesB }) c->setEnabled (setup);
            for (auto& b : makeB) b.setEnabled (setup);
            for (auto& b : slots) b.setEnabled (setup);
            for (size_t i = 0; i < mics.size(); ++i) { const bool room = kept.size() + i < (size_t) kMaxLayers; mics[i].name.setEnabled (setup && room); mics[i].input.setEnabled (setup && room); }
            nameE.setEnabled (setup || (free && step == Step::xray));
            const bool seen = ray != nullptr && ray->size() > 0 && step <= Step::xray && (ray->size() > 1 || step == Step::xray);
            plate.setVisible (seen);
            plate.listen.setVisible (step == Step::xray); plate.listen.setEnabled (free); plate.listen.setButtonText (io.active() && step == Step::xray ? "Stop" : "Listen");
            if (seen) drawPlate();
            for (auto& w : rows) w.setEnabled (true);
            fillRows();
            for (auto& w : rows) w.setEnabled (free);
            colabB.setVisible (step == Step::train);
            filesB.setVisible (step >= Step::train);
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
                mainB.setButtonText (kept.size() > 1 ? "Save the mix" : "Save"); mainB.setEnabled (any && kept.size() > 1); otherB.setButtonText ("Add a layer...");
            }
            else if (step == Step::train) { mainB.setButtonText ("Load the .nam"); otherB.setButtonText ("New capture"); }
            else if (step == Step::listen) { mainB.setButtonText (io.active() ? "Stop" : "Play"); mainB.setEnabled (heard); otherB.setButtonText ("New capture"); }
            else if (! ready()) { mainB.setButtonText ("Get the signal"); otherB.setButtonText ("Choose the file..."); }
            else if (step == Step::source) { mainB.setButtonText ("Check"); mainB.setEnabled (sourceReady()); otherB.setButtonText (isIr() ? "Show the IRs" : "Earlier captures..."); }
            else { mainB.setButtonText ("Capture"); mainB.setEnabled (sourceReady()); otherB.setButtonText ("Check again"); }

            if (free && ! bad)
            {
                if (step == Step::xray) tellFinding();
                else if (step == Step::train) message = package.name() + " is captured and saved. Train it, then load the .nam here.";
                else if (step == Step::listen && isIr()) message = irFile.getFileName() + " is saved in Documents, " + edition::name() + ", TheUmbrella IRs.";
                else if (step == Step::listen) message = package.name() + (dry == nullptr ? ": the capture against the original." : ": the guitar dry, and through the capture.");
                else if (! ready()) message = "First, NAM's test signal: a 27 MB download, once. After that, capturing needs no internet.";
                else if (step == Step::source)
                    message = from == From::outboard ? (devices.getCurrentAudioDevice() == nullptr ? "Turn on your interface in Audio settings first."
                                                       : deviceReady() ? (kept.empty() ? "Plug the output into your gear and your gear, or a mic on it, into an input. Then Check." : "Move the mics, leave the gear as it was, and Check. These join the " + juce::String (kept.size()) + " on the X-ray.")
                                                                       : "Turn on an input and an output in Audio settings first.")
                                                     : chain.empty() ? (edition::umbrella ? "Load the plugins to capture." : "Load the plugins to capture, or copy them from a track.")
                                                     : rights.getToggleState() ? "Ready to check the chain." : "Tick the license box when you know you may capture these plugins.";
                else message = ray != nullptr && ray->size() > 1 ? "All good. Move a mic and check again, or capture: it plays for " + playTime() + ", and the gear must stay as it is."
                       : from == From::outboard ? "All good. The capture plays for " + playTime() + ". Leave the gear alone while it runs." : juce::String ("All good. Ready to capture.");
            }
            repaint();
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
            else if (step == Step::train) chooseModel();
            else if (step == Step::listen) togglePlay();
            else if (! ready()) download();
            else run (step != Step::source);
        }

        void otherAction()
        {
            bad = false;
            if (step >= Step::train) { io.stop(); package = {}; recording = nullptr; clearLayers(); result = {}; report = {}; step = Step::source; refresh(); }
            else if (! ready()) chooseSignal();
            else if (step == Step::source && isIr()) { ir::home().createDirectory(); ir::home().revealToUser(); }
            else if (step == Step::xray) addMenu();
            else if (step == Step::source) earlierMenu();
            else run (false);
        }

        void fail (const juce::String& why) { busy = Busy::no; message = why; bad = true; refresh(); }

        void stopEverything()
        {
            cancel = true;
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

        // ---- checking and capturing ----
        juce::String sourceText() const
        {
            if (from == From::plugins) return chain.names().joinIntoString (" > ");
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
            if (d == nullptr) { step = Step::source; fail ("The interface is off. Turn it on in Audio settings."); return; }
            if (stopTape) stopTape();
            const double rate = d->getCurrentSampleRate();
            const int out = sendC.getSelectedItemIndex();
            std::vector<int> in; playingNames.clear();
            for (auto i : micsOn()) if (kept.size() + in.size() < (size_t) kMaxLayers) { in.push_back (inputOf (i)); playingNames.add (mics[i].name.getText().trim().isEmpty() ? "Mic " + juce::String (i + 1) : mics[i].name.getText().trim()); }
            const float db = (float) sendDb.getValue();
            dropouts = std::max (0, d->getXRunCount());
            lastPosition = 0; stalled = 0; returnDb = -100.0f;
            started = false;
            later (what, whole ? "Capturing. Please don't touch the gear." : "Checking. You should hear it in your gear.", [this, play, rate, out, in, db]
            {
                io.record (*play, rate, out, in, db);
                return [this] { started = true; if (cancel.load()) stopEverything(); };
            });
            playing = play; playingStart = start; playingWhole = whole;
        }
        std::shared_ptr<const Mono> playing;
        juce::StringArray playingNames;
        double playingStart = 0;
        bool playingWhole = false, started = false;

        void deviceFinished()
        {
            started = false;
            auto* d = devices.getCurrentAudioDevice();
            const int lost = d != nullptr ? std::max (0, d->getXRunCount()) - dropouts : 0;
            later (Busy::analysing, "Looking at what came back...", [this, play = playing, start = playingStart, whole = playingWhole, names = playingNames, lost]
            {
                struct Heard { std::vector<std::pair<juce::String, Report>> takes; Layers all; std::shared_ptr<const XRay> ray; };
                auto h = std::make_shared<Heard>();
                h->all = kept;
                const auto got = io.results();
                bool usable = true;
                for (size_t i = 0; i < got.size(); ++i)
                {
                    auto r = examine (*play, got[i], From::outboard, start);
                    if (lost > 0)
                    {
                        r.add (Check::problem, "Dropouts", juce::String (lost), "The computer couldn't keep up. Choose a bigger buffer in Audio settings.");
                        r.usable = false;
                    }
                    usable = usable && r.usable;
                    auto l = std::make_shared<Layer>();
                    l->name = names[(int) i]; l->start = start; l->timed = kept.empty();
                    l->late = i == 0 ? 0 : r.delay - h->takes.front().second.delay;
                    l->audio = got.size() + kept.size() > 1 ? r.aligned : Mono();
                    h->all.push_back (l);
                    h->takes.emplace_back (names[(int) i], std::move (r));
                }
                if (usable && h->all.size() > 1) h->ray = std::make_shared<const XRay> (*timeline(), h->all);
                return [this, h, whole, usable]
                {
                    if (h->all.size() == 1) { done (h->takes[0].second, whole); return; }
                    // more than one: all of them have to be right, and then they meet on the X-ray
                    takes = std::move (h->takes);
                    for (auto& t : takes) t.second.aligned = {};
                    if (! usable) { done (takes, whole); return; }
                    ray = h->ray; settings.resize (h->all.size());
                    busy = Busy::no;
                    if (whole) { setLayers (h->all, h->ray); takes.clear(); step = Step::xray; }
                    else step = Step::capture;
                    refresh();
                };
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
                fail ("Not yet: look at " + (names.isEmpty() ? last : names.joinIntoString (", ") + " and " + last) + " on the right, fix it, and check again.");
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
            package = Package::save (Package::home(), nameE.getText(), r, from, sourceText(), err);
            if (err.isNotEmpty()) { fail (err); return; }
            package.notebook().replaceWithData (MdawAssets::TheUmbrella_ipynb, (size_t) MdawAssets::TheUmbrella_ipynbSize);
            recording = std::make_shared<const Mono> (r.aligned);
            step = Step::train;
            refresh();
        }

        // ---- the .nam back, and listening ----
        void earlierMenu()
        {
            juce::PopupMenu m;
            const auto all = Package::all();
            if (all.empty()) m.addItem ("No captures yet", false, false, [] {});
            for (size_t i = 0; i < std::min<size_t> (all.size(), 30); ++i)
                m.addItem (all[i].name() + (all[i].model().existsAsFile() ? "   (trained)" : ""), [this, p = all[i]] { openPackage (p); });
            m.addSeparator();
            juce::PopupMenu x;
            for (size_t i = 0; i < std::min<size_t> (all.size(), 30); ++i) x.addItem (all[i].name(), [this, p = all[i]] { addRecording (p.name(), p.recording()); });
            m.addSubMenu ("Lay on the X-ray", x, ! all.empty());
            m.addItem ("X-ray a .nam file...", [this] { chooseNam(); });
            m.addSeparator();
            m.addItem ("Open the captures folder", [] { Package::home().createDirectory(); Package::home().revealToUser(); });
            m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (otherB));
        }

        void chooseModel()
        {
            chooser = std::make_unique<juce::FileChooser> ("The trained capture", juce::File::getSpecialLocation (juce::File::userHomeDirectory).getChildFile ("Downloads"), "*.nam");
            chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [this] (const juce::FileChooser& fc)
            { if (fc.getResult() != juce::File()) loadModel (fc.getResult()); });
        }

        void loadModel (const juce::File& f)
        {
            later (Busy::scoring, "Playing the capture against the original...", [this, f, s = signal, r = recording]
            {
                auto sc = std::make_shared<Score> (score (f, *s, *r));
                return [this, f, sc]
                {
                    if (sc->problem.isNotEmpty()) { fail (sc->problem); return; }
                    busy = Busy::no; result = passage = *sc; step = Step::listen;
                    if (f != package.model() && ! f.copyFileTo (package.model())) { fail ("Couldn't copy the .nam into the capture's folder."); return; }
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
            if (d == nullptr) { fail ("The interface is off. Turn it on in Audio settings."); return; }
            if (stopTape) stopTape();
            io.choose (capturedB.getToggleState());
            // both at the same gain, brought to a comfortable level
            const float db = std::min (-1.0f - toDb (std::max (peakOf (result.original), peakOf (result.captured))), -20.0f - toDb (rmsOf (result.original)));
            io.audition (result.original, result.captured, d->getCurrentSampleRate(), 0, 1, db, from);
            refresh();
        }

        void copyMenu()
        {
            juce::PopupMenu m;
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
        void timerCallback() override
        {
            chain.collect();
            // the interface's channels, when it changes
            juce::String now;
            auto* d = devices.getCurrentAudioDevice();
            auto names = [] (const juce::StringArray& all, const juce::BigInteger& on) { juce::StringArray v; for (int i = 0; i < all.size(); ++i) if (on[i]) v.add (all[i]); return v; };
            juce::StringArray outs, ins;
            if (d != nullptr)
            {
                outs = names (d->getOutputChannelNames(), d->getActiveOutputChannels());
                ins = names (d->getInputChannelNames(), d->getActiveInputChannels());
                now = d->getName() + "|" + outs.joinIntoString ("|") + "||" + ins.joinIntoString ("|");
            }
            if (now != deviceNow)
            {
                deviceNow = now;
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
                if (io.active() && step >= Step::xray) io.stop();
                changed(); refresh();
            }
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
                if (stalled > 45) { io.stop(); started = false; step = Step::source; fail ("The interface stopped answering, so the take was thrown away. Check its cable and Audio settings."); return; }
            }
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
