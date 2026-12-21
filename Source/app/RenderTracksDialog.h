#pragma once
// "Render to new tracks" for an instrument track: which of the instrument's outputs to render (a multi-out drum
// sampler lists its kick, snare, hats... outs), each as a stereo track or a mono one, over the render range or the
// whole song.
#include "Render.h"
#include "StripView.h"

class RenderTracksDialog final : public juce::Component
{
public:
    std::function<void (std::vector<InstrumentRender::Out>, bool allOutputs, bool area)> onRender;
    std::function<void()> onClose;

    RenderTracksDialog (Vst3Unit& unit, bool hasArea, bool hasSong)
    {
        setLookAndFeel (&graphite::look());
        const auto outs = unit.possibleOutputs();
        for (auto& o : outs)
        {
            auto row = std::make_unique<Row>();
            row->bus = o.bus; row->name = o.name; row->channels = o.channels;
            row->use.setButtonText (o.name + (o.channels == 1 ? "  (mono)" : o.channels == 2 ? "" : "  (" + juce::String (o.channels) + " ch)"));
            row->use.setToggleState (o.bus == 0, juce::dontSendNotification);
            row->use.onClick = [this] { refresh(); };
            row->as.addItemList ({ "Stereo track", "Mono track (both sides)", "Mono track (left)", "Mono track (right)" }, 1);
            row->as.setSelectedId (1, juce::dontSendNotification);
            row->as.setEnabled (o.channels > 1);
            if (o.channels == 1) { row->as.clear(); row->as.addItem ("Mono track", 1); row->as.setSelectedId (1); }
            addAndMakeVisible (row->use); addAndMakeVisible (row->as);
            rows.push_back (std::move (row));
        }
        title.setText ("Render " + unit.name() + " to new tracks", juce::dontSendNotification);
        title.setFont (juce::FontOptions (15.0f, juce::Font::bold));
        addAndMakeVisible (title);
        note.setText (rows.size() > 1 ? "Tick the outputs to render. Each becomes a track of its own in a new section. In the instrument, "
                                        "route its pieces (kick, snare, hats, toms, overheads...) to its separate outputs first."
                                      : "The instrument has one output. It becomes a track in a new section.",
                      juce::dontSendNotification);
        note.setFont (juce::FontOptions (12.0f));
        note.setColour (juce::Label::textColourId, juce::Colour (0xffa9b0b8));
        note.setJustificationType (juce::Justification::topLeft);
        addAndMakeVisible (note);
        range.addItem ("The render range", 1);
        range.addItem ("The whole song", 2);
        range.setItemEnabled (1, hasArea);
        range.setItemEnabled (2, hasSong);
        range.setSelectedId (hasArea ? 1 : 2, juce::dontSendNotification);
        addAndMakeVisible (range);
        all.setButtonText ("All on"); all.onClick = [this] { for (auto& r : rows) r->use.setToggleState (true, juce::dontSendNotification); refresh(); };
        none.setButtonText ("Main only"); none.onClick = [this] { for (auto& r : rows) r->use.setToggleState (r->bus == 0, juce::dontSendNotification); refresh(); };
        go.setButtonText ("Render");
        go.onClick = [this]
        {
            std::vector<InstrumentRender::Out> v;
            bool extra = false;
            for (auto& r : rows)
            {
                if (! r->use.getToggleState()) continue;
                InstrumentRender::Out o;
                o.name = r->name; o.bus = r->bus;
                const int as = r->as.getSelectedId();
                o.mono = r->channels == 1 || as > 1;
                o.channel = as == 3 ? 0 : as == 4 ? 1 : -1;
                extra = extra || r->bus > 0;
                v.push_back (o);
            }
            if (onRender) onRender (std::move (v), extra, range.getSelectedId() == 1);
        };
        cancel.setButtonText ("Cancel"); cancel.onClick = [this] { if (onClose) onClose(); };
        for (auto* b : { &all, &none, &go, &cancel }) addAndMakeVisible (*b);
        setSize (520, 170 + 30 * (int) std::min<size_t> (rows.size(), 16));
        refresh();
    }
    ~RenderTracksDialog() override { setLookAndFeel (nullptr); }

    void paint (juce::Graphics& g) override { g.fillAll (juce::Colour (0xff1b1d20)); }
    void resized() override
    {
        auto r = getLocalBounds().reduced (14);
        title.setBounds (r.removeFromTop (24));
        note.setBounds (r.removeFromTop (38));
        auto bottom = r.removeFromBottom (30);
        go.setBounds (bottom.removeFromRight (90)); bottom.removeFromRight (8);
        cancel.setBounds (bottom.removeFromRight (80));
        range.setBounds (bottom.removeFromLeft (170));
        r.removeFromBottom (8);
        auto top = r.removeFromTop (26);
        all.setBounds (top.removeFromRight (70)); top.removeFromRight (6); none.setBounds (top.removeFromRight (84));
        r.removeFromTop (4);
        for (auto& row : rows)
        {
            auto line = r.removeFromTop (28);
            row->as.setBounds (line.removeFromRight (200).reduced (0, 2));
            row->use.setBounds (line);
        }
    }

private:
    struct Row { juce::ToggleButton use; juce::ComboBox as; int bus = 0, channels = 2; juce::String name; };
    std::vector<std::unique_ptr<Row>> rows;
    juce::Label title, note;
    juce::ComboBox range;
    juce::TextButton all, none, go, cancel;
    void refresh()
    {
        int n = 0;
        for (auto& r : rows) { n += r->use.getToggleState() ? 1 : 0; r->as.setEnabled (r->use.getToggleState() && r->channels > 1); }
        go.setEnabled (n > 0);
        go.setButtonText (n > 1 ? "Render " + juce::String (n) + " tracks" : "Render");
    }
};
