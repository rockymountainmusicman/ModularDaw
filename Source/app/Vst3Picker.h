#pragma once
// The "Choose a VST3 plugin" window: every VST3 on this computer in one list, narrowed as you type. A search matches
// the plugin's name, its maker and its type (EQ, Reverb, Dynamics...), in any order: "fab eq", "reverb", "valhalla".
// What a plugin is called and who made it come from what the host already knows about it (plugins.xml), else from
// the bundle's own moduleinfo.json, else from its file and folder names, so the list opens at once without loading
// any plugin. Browse... is still there for a VST3 in an unusual place.
#include <juce_audio_processors/juce_audio_processors.h>
#include "Vst3Find.h"

class Vst3Picker final : public juce::Component, private juce::ListBoxModel, private juce::TextEditor::Listener
{
public:
    struct Entry { juce::String path, name, maker, type; juce::String haystack; };

    std::function<void (const juce::String& path)> onPick;   // the plugin file chosen
    std::function<void()> onBrowse;                           // the system's file chooser instead
    std::function<void()> onClose;

    // entries: from list() below (kept apart so tests can feed their own)
    explicit Vst3Picker (std::vector<Entry> entries) : all (std::move (entries))
    {
        std::sort (all.begin(), all.end(), [] (const Entry& a, const Entry& b) { return a.name.compareIgnoreCase (b.name) < 0; });
        search.setTextToShowWhenEmpty ("Search by name, type or maker (for example: reverb, fab eq, compressor)", juce::Colour (0xff6d747c));
        search.addListener (this);
        search.setColour (juce::TextEditor::backgroundColourId, juce::Colour (0xff111214));
        search.setColour (juce::TextEditor::outlineColourId, juce::Colour (0xff3a3f45));
        search.setFont (juce::FontOptions (15.0f));
        addAndMakeVisible (search);
        box.setModel (this);
        box.setRowHeight (34);
        box.setColour (juce::ListBox::backgroundColourId, juce::Colour (0xff17191c));
        addAndMakeVisible (box);
        load.onClick = [this] { pickRow (box.getSelectedRow()); };
        browse.onClick = [this] { if (onBrowse) onBrowse(); };
        cancel.onClick = [this] { if (onClose) onClose(); };
        for (auto* b : { &load, &browse, &cancel }) addAndMakeVisible (*b);
        addAndMakeVisible (count);
        count.setColour (juce::Label::textColourId, juce::Colour (0xff8e959d));
        filter();
        setSize (620, 520);
    }

    // every VST3 installed in the usual places, described as well as can be without loading it
    static std::vector<Entry> list (const juce::Array<juce::PluginDescription>& known)
    {
        juce::VST3PluginFormat vst3;
        std::vector<Entry> v;
        const auto roots = vst3.getDefaultLocationsToSearch();
        for (auto& path : vst3.searchPathsForPlugins (roots, true, false))
        {
            Entry e;
            e.path = path;
            const juce::File f (path);
            e.name = f.getFileNameWithoutExtension();
            // a plugin in its maker's folder (VST3/FabFilter/Pro-Q 3.vst3): the folder names the maker
            const auto parent = f.getParentDirectory();
            bool inRoot = false;
            for (int i = 0; i < roots.getNumPaths(); ++i) if (parent == roots[i]) inRoot = true;
            if (! inRoot && ! parent.getFileName().equalsIgnoreCase ("VST3")) e.maker = parent.getFileName();
            readModuleInfo (f, e);
            for (auto& d : known)
                if (d.fileOrIdentifier == path || vst3find::fileNameOf (d.fileOrIdentifier).equalsIgnoreCase (f.getFileName()))
                {
                    if (d.isInstrument) e.type = "Instrument";
                    if (d.name.isNotEmpty()) e.name = d.name;
                    if (d.manufacturerName.isNotEmpty()) e.maker = d.manufacturerName;
                    if (d.category.isNotEmpty() && e.type.isEmpty()) e.type = d.category;
                }
            finish (e);
            v.push_back (e);
        }
        return v;
    }

    static void finish (Entry& e)
    {
        e.type = e.type.replace ("|", ", ").replace ("Fx, ", "").replace ("Fx", "").trim();
        if (e.type.endsWith (",")) e.type = e.type.dropLastCharacters (1);
        e.haystack = (e.name + " " + e.maker + " " + e.type + " " + juce::File (e.path).getFileNameWithoutExtension()).toLowerCase();
    }

    // every word typed is somewhere in the name, maker or type
    static bool matches (const Entry& e, const juce::String& query)
    {
        juce::StringArray words;
        words.addTokens (query.toLowerCase(), " ", "\"");
        words.removeEmptyStrings();
        for (auto& w : words) if (! e.haystack.contains (w)) return false;
        return true;
    }

    const std::vector<const Entry*>& shown() const { return rows; }
    void setQuery (const juce::String& q) { search.setText (q, false); filter(); }

    void resized() override
    {
        auto r = getLocalBounds().reduced (12);
        search.setBounds (r.removeFromTop (32));
        r.removeFromTop (8);
        auto bar = r.removeFromBottom (32);
        r.removeFromBottom (8);
        box.setBounds (r);
        cancel.setBounds (bar.removeFromRight (90));
        bar.removeFromRight (8);
        load.setBounds (bar.removeFromRight (90));
        bar.removeFromRight (8);
        browse.setBounds (bar.removeFromRight (150));
        count.setBounds (bar);
    }
    void paint (juce::Graphics& g) override { g.fillAll (juce::Colour (0xff1b1d20)); }
    void visibilityChanged() override { if (isShowing()) search.grabKeyboardFocus(); }

private:
    std::vector<Entry> all;
    std::vector<const Entry*> rows;
    juce::TextEditor search;
    juce::ListBox box;
    juce::TextButton load { "Load" }, browse { "Browse for a file..." }, cancel { "Cancel" };
    juce::Label count;

    // VST3 SDK 3.7.5 and later write Contents/Resources/moduleinfo.json: the maker and each class's name and type
    static void readModuleInfo (const juce::File& bundle, Entry& e)
    {
        const auto json = bundle.getChildFile ("Contents").getChildFile ("Resources").getChildFile ("moduleinfo.json");
        if (! json.existsAsFile()) return;
        const auto v = juce::JSON::parse (json);   // moduleinfo.json is JSON5-ish; plain parse covers what plugins ship
        if (! v.isObject()) return;
        const auto vendor = v["Factory Info"]["Vendor"].toString();
        if (vendor.isNotEmpty()) e.maker = vendor;
        if (auto* classes = v["Classes"].getArray())
            for (auto& c : *classes)
                if (c["Category"].toString() == "Audio Module Class")
                {
                    if (c["Name"].toString().isNotEmpty()) e.name = c["Name"].toString();
                    juce::StringArray subs;
                    if (auto* s = c["Sub Categories"].getArray()) for (auto& x : *s) subs.add (x.toString());
                    e.type = subs.joinIntoString ("|");
                    break;
                }
    }

    void filter()
    {
        rows.clear();
        for (auto& e : all) if (matches (e, search.getText())) rows.push_back (&e);
        box.updateContent();
        box.selectRow (rows.empty() ? -1 : 0);
        box.repaint();
        count.setText (juce::String ((int) rows.size()) + " of " + juce::String ((int) all.size()) + " plugins", juce::dontSendNotification);
    }
    void pickRow (int row) { if (row >= 0 && row < (int) rows.size() && onPick) onPick (rows[(size_t) row]->path); }

    int getNumRows() override { return (int) rows.size(); }
    void paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool selected) override
    {
        if (row < 0 || row >= (int) rows.size()) return;
        const auto& e = *rows[(size_t) row];
        if (selected) { g.setColour (juce::Colour (0xff2e5f8a)); g.fillRect (0, 0, w, h); }
        g.setColour (juce::Colours::white);
        g.setFont (juce::FontOptions (15.0f, juce::Font::bold));
        g.drawText (e.name, 10, 0, w / 2, h, juce::Justification::centredLeft);
        g.setColour (juce::Colour (0xffb7bec6));
        g.setFont (juce::FontOptions (13.0f));
        juce::String right = e.maker;
        if (e.type.isNotEmpty()) right << (right.isEmpty() ? "" : "  |  ") << e.type;
        g.drawText (right, w / 2, 0, w / 2 - 10, h, juce::Justification::centredRight);
    }
    void listBoxItemDoubleClicked (int row, const juce::MouseEvent&) override { pickRow (row); }
    void returnKeyPressed (int row) override { pickRow (row); }
    void textEditorTextChanged (juce::TextEditor&) override { filter(); }
    void textEditorReturnKeyPressed (juce::TextEditor&) override { pickRow (box.getSelectedRow()); }
    void textEditorEscapeKeyPressed (juce::TextEditor&) override { if (onClose) onClose(); }
};
