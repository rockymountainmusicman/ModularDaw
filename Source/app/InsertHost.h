#pragma once

// Loads VST3 plugins, NAM captures and IRs into insert slots, and shows their editors and settings.
// Plugins you have loaded once are remembered (AppData/uFx Audio/Modular DAW/plugins.xml) and listed in the slot menu.
#include <juce_audio_processors/juce_audio_processors.h>
#include "InsertRack.h"
#include "StripView.h"

#include <map>

class InsertHost
{
public:
    std::function<void()> onChanged;   // a slot changed: recompile (latency) and refresh the strips

    InsertHost()
    {
        formats.addFormat (new juce::VST3PluginFormat());
        if (auto xml = juce::XmlDocument::parse (knownFile())) known.recreateFromXml (*xml);
    }

    ~InsertHost() { windows.clear(); }

    void showMenu (InsertRack& rack, int slot, juce::Component& anchor)
    {
        auto unit = rack.units()[(size_t) slot];
        juce::PopupMenu m, recent;
        auto types = known.getTypes();
        for (int i = 0; i < types.size(); ++i)
            recent.addItem (types[i].name + "  (" + types[i].manufacturerName + ")", [this, &rack, slot, d = types[i]] { loadPlugin (rack, slot, d); });

        if (unit != nullptr)
        {
            m.addSectionHeader (unit->kind() + ": " + unit->name());
            m.addItem (unit->kind() == "VST3" ? "Open editor" : "Settings", [this, unit] { openWindow (unit); });
            m.addItem ("Bypass", true, unit->bypassed.load(), [this, unit] { unit->bypassed = ! unit->bypassed.load(); changed(); });
            m.addItem ("Remove", [this, &rack, slot] { replace (rack, slot, nullptr); });
            m.addSeparator();
            m.addSectionHeader ("Replace with");
        }
        m.addItem ("VST3 plugin...", [this, &rack, slot] { chooseVst3 (rack, slot); });
        if (recent.getNumItems() > 0) m.addSubMenu ("Recent VST3 plugins", recent);
        m.addItem ("NAM capture...", [this, &rack, slot] { chooseFile (rack, slot, "nam"); });
        m.addItem ("Impulse response (IR)...", [this, &rack, slot] { chooseFile (rack, slot, "ir"); });
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&anchor));
    }

    // closes windows of units that are no longer in any slot (called when channels are removed)
    void forget (const InsertRack& rack)
    {
        for (auto& u : rack.units()) if (u != nullptr) windows.erase (u.get());
    }

private:
    juce::AudioPluginFormatManager formats;
    juce::KnownPluginList known;
    std::unique_ptr<juce::FileChooser> chooser;
    std::map<InsertUnit*, std::unique_ptr<juce::DocumentWindow>> windows;
    std::map<juce::String, juce::File> lastFolder;

    static juce::File dataFolder()
    {
        return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("uFx Audio/Modular DAW");
    }
    static juce::File knownFile() { return dataFolder().getChildFile ("plugins.xml"); }

    void changed() { if (onChanged) onChanged(); }

    static void fail (const juce::String& title, const juce::String& msg)
    {
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, title, msg);
    }

    void replace (InsertRack& rack, int slot, std::shared_ptr<InsertUnit> u)
    {
        if (auto old = rack.units()[(size_t) slot]) windows.erase (old.get());   // an editor must go before its plugin
        rack.set (slot, std::move (u));
        changed();
    }

    void chooseVst3 (InsertRack& rack, int slot)
    {
        auto start = lastFolder.count ("vst3") ? lastFolder["vst3"]
                                               : juce::File::getSpecialLocation (juce::File::globalApplicationsDirectory).getChildFile ("Common Files/VST3");
        chooser = std::make_unique<juce::FileChooser> ("Choose a VST3 plugin", start, "*.vst3");
        const int flags = juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles
                        | juce::FileBrowserComponent::canSelectDirectories;
        chooser->launchAsync (flags, [this, &rack, slot] (const juce::FileChooser& fc)
        {
            const auto f = fc.getResult();
            if (f == juce::File()) return;
            lastFolder["vst3"] = f.getParentDirectory();
            juce::OwnedArray<juce::PluginDescription> found;
            for (auto* fmt : formats.getFormats()) fmt->findAllTypesForFile (found, f.getFullPathName());
            if (found.isEmpty()) { fail ("VST3", "No VST3 plugin was found in " + f.getFileName() + "."); return; }
            const juce::PluginDescription d = *found[0];
            known.addType (d);
            dataFolder().createDirectory();
            if (auto xml = known.createXml()) xml->writeTo (knownFile());
            loadPlugin (rack, slot, d);
        });
    }

    void loadPlugin (InsertRack& rack, int slot, const juce::PluginDescription& d)
    {
        juce::String err;
        auto inst = formats.createPluginInstance (d, rack.sampleRate(), rack.blockSize(), err);
        if (inst == nullptr) { fail ("VST3", "Could not load " + d.name + ": " + err); return; }
        auto unit = std::make_shared<Vst3Unit> (std::move (inst));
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

            std::unique_ptr<nam::DSP> model;
            try
            {
               #if JUCE_WINDOWS
                model = nam::get_dsp (std::filesystem::path (f.getFullPathName().toWideCharPointer()));
               #else
                model = nam::get_dsp (std::filesystem::path (f.getFullPathName().toStdString()));
               #endif
            }
            catch (const std::exception& e) { fail ("NAM", "Could not load " + f.getFileName() + ": " + e.what()); return; }
            if (model == nullptr) { fail ("NAM", "Could not load " + f.getFileName() + "."); return; }
            auto unit = std::make_shared<NamUnit> (std::move (model), f);
            const double trained = unit->trainedRate();
            if (trained > 0 && std::abs (trained - rack.sampleRate()) > 1.0)
                fail ("NAM", f.getFileName() + " was captured at " + juce::String (trained / 1000.0, 1) + " kHz and the session runs at "
                      + juce::String (rack.sampleRate() / 1000.0, 1) + " kHz. It will play, but its tone shifts slightly until resampling arrives.");
            replace (rack, slot, unit);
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
        std::function<void()> onClose;
    };

    // NAM / IR settings
    struct Settings final : juce::Component
    {
        explicit Settings (InsertUnit& u)
        {
            using namespace graphite;
            setLookAndFeel (&look());
            const bool nam = u.kind() == "NAM";
            if (nam)
            {
                add (u.inDb, red, -24, 24, 0, "Input", db);
                add (u.outDb, grey, -24, 24, 0, "Output", db);
            }
            else
            {
                add (u.mix, blue, 0, 1, 1, "Mix", [] (double v) { return juce::String ((int) std::round (v * 100)) + "% wet"; });
                add (u.outDb, grey, -24, 24, 0, "Output", db);
            }
            setSize (200, 110);
        }
        ~Settings() override { setLookAndFeel (nullptr); }

        void add (std::atomic<float>& v, juce::Colour c, double lo, double hi, double def, const juce::String& name, std::function<juce::String (double)> fn)
        {
            knobs.push_back (std::make_unique<graphite::Knob> (v, c, lo, hi, def, name));
            knobs.back()->textFn = std::move (fn);
            addAndMakeVisible (*knobs.back());
            names.add (name);
        }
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
            const int w = r.getWidth() / std::max (1, (int) knobs.size());
            for (auto& k : knobs) k->setBounds (r.removeFromLeft (w).removeFromTop (56).withSizeKeepingCentre (52, 52));
        }
        std::vector<std::unique_ptr<graphite::Knob>> knobs;
        juce::StringArray names;
    };

    void openWindow (const std::shared_ptr<InsertUnit>& unit)
    {
        auto* key = unit.get();
        if (auto it = windows.find (key); it != windows.end()) { it->second->toFront (true); return; }

        std::unique_ptr<juce::Component> content;
        if (auto* v = dynamic_cast<Vst3Unit*> (key))
        {
            juce::AudioProcessorEditor* ed = v->plugin->hasEditor() ? v->plugin->createEditorIfNeeded() : nullptr;
            if (ed == nullptr) ed = new juce::GenericAudioProcessorEditor (*v->plugin);
            content.reset (ed);
        }
        else content = std::make_unique<Settings> (*key);

        auto w = std::make_unique<Window> (unit->kind() + ": " + unit->name(), [this, key] { windows.erase (key); });
        w->setContentOwned (content.release(), true);
        w->setResizable (false, false);
        w->centreWithSize (w->getWidth(), w->getHeight());
        w->setVisible (true);
        windows[key] = std::move (w);
    }
};
