#pragma once

// The lunchbox on screen: a frame of ten 500-series slots. Each module shows its faceplate with its knobs and
// switches; an empty slot shows a blank panel. Click a module's name (or an empty slot) to load, swap or remove a
// module; IN switches it in or out. Patch a slot through its "500 n" jacks on the patchbay.
#include "Console.h"
#include "InsertHost.h"
#include "StripView.h"

class LunchboxView final : public juce::Component, private juce::Timer
{
public:
    LunchboxView (Console& c, InsertHost& h) : console (c), host (h)
    {
        setLookAndFeel (&graphite::look());   // the console's knobs and buttons
        for (int i = 0; i < Console::kLunchSlots; ++i)
        {
            slots.push_back (std::make_unique<Slot> (*this, i));
            addAndMakeVisible (*slots.back());
        }
        startTimerHz (10);
    }
    ~LunchboxView() override { setLookAndFeel (nullptr); }

    static constexpr int kSlotWidth = 84, kHeader = 22;

    void resized() override
    {
        auto r = getLocalBounds().reduced (6, 4);
        const int w = std::max (60, std::min (kSlotWidth, (r.getWidth() - 4 * (Console::kLunchSlots - 1)) / Console::kLunchSlots));
        for (auto& s : slots) { s->setBounds (r.removeFromLeft (w)); r.removeFromLeft (4); }
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (juce::Colour (0xff15171a));
        // the rails the modules screw into
        g.setColour (juce::Colour (0xff3a3f45));
        g.fillRect (0, 0, getWidth(), 4);
        g.fillRect (0, getHeight() - 4, getWidth(), 4);
    }

    int wantedWidth() const { return Console::kLunchSlots * (kSlotWidth + 4) + 12; }

private:
    Console& console;
    InsertHost& host;

    struct Slot final : juce::Component
    {
        Slot (LunchboxView& o, int i) : owner (o), index (i)
        {
            title.onClick = [this] { menu(); };
            addAndMakeVisible (title);
            inB.setClickingTogglesState (true);
            inB.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xffb87333));
            inB.setTooltip ("Switch the module in or out");
            inB.onClick = [this] { if (auto u = unit()) u->bypassed = ! inB.getToggleState(); };
            addChildComponent (inB);
            rebuild();
        }

        std::shared_ptr<InsertUnit> unit() const { return rack().units()[0]; }
        InsertRack& rack() const { return *owner.console.lunchbox[(size_t) index].rack; }

        void rebuild()
        {
            shown = unit();
            knobs.clear(); switches.clear();
            title.setButtonText (shown == nullptr ? "500 " + juce::String (index + 1) : shown->name());
            title.setTooltip (shown == nullptr ? "Empty slot: click to load a 500 module" : "Click to swap or remove the module");
            inB.setVisible (shown != nullptr);
            if (shown == nullptr) { repaint(); return; }
            inB.setToggleState (! shown->bypassed.load(), juce::dontSendNotification);
            for (auto& p : shown->params())
            {
                if (p.isSwitch)
                {
                    auto b = std::make_unique<juce::TextButton> (p.label);
                    b->setClickingTogglesState (true);
                    b->setToggleState (p.value->load() > 0.5f, juce::dontSendNotification);
                    b->setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xffc9a27a));
                    b->setColour (juce::TextButton::textColourOnId, juce::Colours::black);
                    b->onClick = [v = p.value, bp = b.get()] { *v = bp->getToggleState() ? 1.0f : 0.0f; };
                    addAndMakeVisible (*b);
                    switches.push_back (std::move (b));
                }
                else
                {
                    auto k = std::make_unique<graphite::Knob> (*p.value, accent(), p.lo, p.hi, p.def, p.label, juce::String(), p.mid);
                    if (p.text) k->textFn = p.text;
                    addAndMakeVisible (*k);
                    knobs.push_back ({ std::move (k), p.label });
                }
            }
            resized();
            repaint();
        }

        juce::Colour plate() const
        {
            if (shown == nullptr) return juce::Colour (0xff23262a);
            const auto k = shown->kind();
            if (k == "IronlinePre") return juce::Colour (0xff2c3f5a);   // deep blue
            if (k == "QuadEQ") return juce::Colour (0xff1c1d20);        // black
            if (k == "CascadeComp") return juce::Colour (0xff34453c);   // slate green
            return juce::Colour (0xff3a3f45);
        }
        juce::Colour accent() const { return shown != nullptr && shown->kind() == "QuadEQ" ? juce::Colour (0xffd8d8d8) : juce::Colour (0xffb87333); }

        void paint (juce::Graphics& g) override
        {
            auto b = getLocalBounds().toFloat();
            g.setGradientFill (juce::ColourGradient (plate().brighter (0.15f), 0, 0, plate().darker (0.3f), 0, b.getBottom(), false));
            g.fillRoundedRectangle (b, 3.0f);
            g.setColour (juce::Colours::black.withAlpha (0.6f)); g.drawRoundedRectangle (b.reduced (0.5f), 3.0f, 1.0f);
            for (float y : { 6.0f, b.getBottom() - 6.0f })   // the screws
            {
                g.setColour (juce::Colour (0xffb87333)); g.fillEllipse (b.getCentreX() - 3.5f, y - 3.5f, 7, 7);
                g.setColour (juce::Colour (0xff3a2414)); g.drawLine (b.getCentreX() - 2.5f, y, b.getCentreX() + 2.5f, y, 1.0f);
            }
            g.setFont (juce::FontOptions (9.0f, juce::Font::bold));
            g.setColour (juce::Colour (0xffc9a27a));
            g.setFont (juce::FontOptions (labels.size() > 6 && getHeight() < 200 ? 8.0f : 9.0f, juce::Font::bold));
            for (auto& [r, t] : labels) g.drawFittedText (t.toUpperCase(), r, juce::Justification::centred, 1, 0.6f);
            if (shown == nullptr)
            {
                g.setColour (juce::Colour (0xff6a7078));
                g.drawText ("EMPTY", getLocalBounds().withSizeKeepingCentre (getWidth(), 20), juce::Justification::centred);
            }
        }

        void resized() override
        {
            labels.clear();
            auto r = getLocalBounds().reduced (3, 12);
            title.setBounds (r.removeFromTop (kHeader));
            r.removeFromTop (2);
            inB.setBounds (r.removeFromBottom (18).reduced (10, 0));
            r.removeFromBottom (2);
            for (auto& sw : switches) { sw->setBounds (r.removeFromBottom (18).reduced (6, 0)); r.removeFromBottom (2); }
            // knobs two by two, each with its label underneath; when the lunchbox is short, three across so the
            // knobs stay big enough to see and grab
            if (knobs.empty()) return;
            int cols = 2;
            auto rowsFor = [&] (int c) { return ((int) knobs.size() + c - 1) / c; };
            if (r.getHeight() / rowsFor (2) - 10 < 22 && r.getWidth() >= 72) cols = 3;
            const int rowsN = rowsFor (cols);
            const int rowH = std::max (20, r.getHeight() / rowsN);
            const int cellW = r.getWidth() / cols;
            for (size_t i = 0; i < knobs.size(); i += (size_t) cols)
            {
                auto row = r.removeFromTop (rowH);
                for (size_t k = i; k < std::min (i + (size_t) cols, knobs.size()); ++k)
                {
                    auto cell = row.removeFromLeft (cellW);
                    const int labH = rowH < 30 ? 8 : 10;   // a tight label when the lunchbox is short
                    const int d = std::max (14, std::min (cell.getWidth() - 2, cell.getHeight() - labH + (rowH < 30 ? 1 : 0)));
                    // the knob with its label right under it, the pair centred in the row
                    auto block = cell.withSizeKeepingCentre (cell.getWidth(), std::min (cell.getHeight(), d + labH));
                    knobs[k].first->setBounds (block.removeFromTop (d).withSizeKeepingCentre (d, d));
                    auto lab = block;
                    labels.push_back ({ lab, knobs[k].second });
                }
            }
        }

        void menu()
        {
            juce::PopupMenu m;
            auto& r = rack();
            for (auto* k : { "IronlinePre", "QuadEQ", "CascadeComp" })
                m.addItem (makeUtility (k)->name(), [this, &r, k = juce::String (k)] { owner.host.setUnit (r, 0, makeUtility (k)); rebuild(); });
            if (shown != nullptr)
            {
                m.addSeparator();
                m.addItem ("Remove the module", [this, &r] { owner.host.setUnit (r, 0, nullptr); rebuild(); });
            }
            m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&title));
        }

        LunchboxView& owner;
        const int index;
        std::shared_ptr<InsertUnit> shown;
        juce::TextButton title, inB { "IN" };
        std::vector<std::pair<std::unique_ptr<graphite::Knob>, juce::String>> knobs;
        std::vector<std::unique_ptr<juce::TextButton>> switches;
        std::vector<std::pair<juce::Rectangle<int>, juce::String>> labels;
    };
    std::vector<std::unique_ptr<Slot>> slots;

    // modules loaded or removed elsewhere (a session, Ctrl Z) show up here
    void timerCallback() override
    {
        for (auto& s : slots)
        {
            if (s->unit() != s->shown) s->rebuild();
            else if (s->shown != nullptr)
            {
                s->inB.setToggleState (! s->shown->bypassed.load(), juce::dontSendNotification);
                for (auto& [k, lab] : s->knobs) if (! k->isMouseButtonDown()) k->setValue (k->value.load(), juce::dontSendNotification);
            }
        }
    }
};
