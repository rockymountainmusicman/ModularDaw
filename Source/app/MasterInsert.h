#pragma once

// The master's plugin: one slot after the bus comp, before the master fader (meant for The Workshop, or any VST3,
// NAM or IR). Its editor lives in the console window, not in a window of its own:
//   minimised  a small plate in the master section: the plugin's name, Load, Bypass and Expand
//   expanded   the plugin's own editor at full size over the console's desk, with Minimise (scrolls if bigger)
#include "InsertHost.h"
#include "InsertRack.h"
#include "WorkshopUnit.h"

class MasterInsert final : private juce::Timer
{
public:
    std::function<void()> onLayout;   // expanded or minimised: the console lays itself out again

    MasterInsert (InsertRack& r, InsertHost& h) : rack (r), host (h), plate (*this), panel (*this)
    {
        startTimerHz (5);
    }
    ~MasterInsert() override { dropEditor(); }

    juce::Component& plateView() { return plate; }
    juce::Component& panelView() { return panel; }
    bool expanded() const { return isExpanded && unit() != nullptr; }

    // the panel's full size for the editor (it is placed over the desk, and scrolls if the desk is smaller)
    juce::Point<int> wanted() const
    {
        if (panel.editor == nullptr) return { 420, 120 };
        return { std::max (420, panel.editor->getWidth()) + 16, panel.editor->getHeight() + Panel::kBar + 16 };
    }

    void setExpanded (bool on)
    {
        isExpanded = on;
        if (on && unit() != nullptr) buildEditor();
        else dropEditor();
        panel.setVisible (expanded());
        plate.refresh();
        if (onLayout) onLayout();
    }

private:
    struct Plate final : juce::Component, juce::SettableTooltipClient
    {
        MasterInsert& owner;
        juce::TextButton load { "Load" }, bypass { "Byp" }, expand { "Expand" };
        explicit Plate (MasterInsert& o) : owner (o)
        {
            setTooltip ("The master's plugin, after the bus comp and before the master fader. Load The Workshop (or any VST3, NAM or IR) here");
            load.onClick = [this] { owner.host.showMenu (owner.rack, 0, load); };
            bypass.setClickingTogglesState (true);
            bypass.setTooltip ("Bypass the master plugin");
            bypass.onClick = [this] { if (auto u = owner.unit()) { u->bypassed = bypass.getToggleState(); repaint(); } };
            expand.setTooltip ("Show the plugin full size over the console (Minimise puts it back here)");
            expand.onClick = [this] { owner.setExpanded (! owner.expanded()); };
            for (auto* b : { &load, &bypass, &expand }) addAndMakeVisible (*b);
            refresh();
        }
        void refresh()
        {
            auto u = owner.unit();
            bypass.setEnabled (u != nullptr); expand.setEnabled (u != nullptr);
            bypass.setToggleState (u != nullptr && u->bypassed.load(), juce::dontSendNotification);
            expand.setButtonText (owner.expanded() ? "Minimise" : "Expand");
            load.setButtonText (u != nullptr ? "..." : "Load");
            repaint();
        }
        void paint (juce::Graphics& g) override
        {
            auto r = getLocalBounds().toFloat().reduced (1);
            g.setGradientFill (juce::ColourGradient (juce::Colour (0xff2a2d31), 0, r.getY(), juce::Colour (0xff1b1d20), 0, r.getBottom(), false));
            g.fillRoundedRectangle (r, 5);
            auto u = owner.unit();
            g.setColour (u != nullptr && ! u->bypassed.load() ? juce::Colour (0xff4fbf6a) : juce::Colour (0xff4a4f55));
            g.fillEllipse (r.getX() + 7, r.getY() + 8, 6, 6);   // lit while the plugin is in
            g.setColour (juce::Colour (0xff8e959d));
            g.setFont (juce::FontOptions (9.5f, juce::Font::bold));
            g.drawText ("MASTER INSERT", r.withHeight (20).withTrimmedLeft (18), juce::Justification::centredLeft);
            g.setColour (u != nullptr ? juce::Colour (0xffe8ebef) : juce::Colour (0xff6b7178));
            g.setFont (juce::FontOptions (12.0f, juce::Font::bold));
            g.drawFittedText (u != nullptr ? u->name() : juce::String ("empty: Load The Workshop"), r.toNearestInt().withTrimmedTop (18).withHeight (18).reduced (6, 0),
                              juce::Justification::centredLeft, 1);
        }
        void resized() override
        {
            auto r = getLocalBounds().reduced (4).withTrimmedTop (38);
            const int w = r.getWidth();
            load.setBounds (r.removeFromLeft (w * 3 / 10).reduced (1, 0));
            bypass.setBounds (r.removeFromLeft (w * 3 / 10).reduced (1, 0));
            expand.setBounds (r.reduced (1, 0));
        }
        void mouseUp (const juce::MouseEvent& e) override   // a click on the plate itself: load, or expand
        {
            if (e.mouseWasDraggedSinceMouseDown()) return;
            if (owner.unit() == nullptr) owner.host.showMenu (owner.rack, 0, load);
            else owner.setExpanded (! owner.expanded());
        }
    };

    struct Panel final : juce::Component
    {
        static constexpr int kBar = 30;
        MasterInsert& owner;
        juce::Label name;
        juce::TextButton bypass { "Bypass" }, minimise { "Minimise" };
        InsertHost::AutoGainButton autoGain { [this] { return owner.unit(); } };
        juce::Viewport view;
        std::unique_ptr<juce::Component> editor;
        struct Holder final : juce::Component   // the editor sits in this, so the viewport can scroll it
        {
            void childBoundsChanged (juce::Component*) override { if (onChild) onChild(); }
            std::function<void()> onChild;
        };
        Holder holder;

        explicit Panel (MasterInsert& o) : owner (o)
        {
            name.setColour (juce::Label::textColourId, juce::Colour (0xffe8ebef));
            name.setFont (juce::FontOptions (13.0f, juce::Font::bold));
            bypass.setClickingTogglesState (true);
            bypass.onClick = [this] { if (auto u = owner.unit()) u->bypassed = bypass.getToggleState(); owner.plate.refresh(); };
            minimise.setTooltip ("Put the plugin back in the master section");
            minimise.onClick = [this] { juce::MessageManager::callAsync ([&o = owner] { o.setExpanded (false); }); };
            view.setViewedComponent (&holder, false);
            holder.onChild = [this] { resized(); };   // an editor that changes its own size
            for (auto* c : std::initializer_list<juce::Component*> { &name, &bypass, &autoGain, &minimise, &view }) addAndMakeVisible (*c);
        }
        void paint (juce::Graphics& g) override
        {
            auto r = getLocalBounds().toFloat();
            g.setColour (juce::Colour (0xf0131416)); g.fillRoundedRectangle (r, 8);
            g.setColour (juce::Colour (0xff3a7bd5)); g.drawRoundedRectangle (r.reduced (0.5f), 8, 1.5f);
        }
        void resized() override
        {
            auto r = getLocalBounds().reduced (8);
            auto bar = r.removeFromTop (kBar - 4);
            minimise.setBounds (bar.removeFromRight (90).reduced (2));
            bypass.setBounds (bar.removeFromRight (80).reduced (2));
            autoGain.setBounds (bar.removeFromRight (140).reduced (2));
            name.setBounds (bar);
            r.removeFromTop (4);
            view.setBounds (r);
            if (editor != nullptr)
            {
                holder.setSize (std::max (editor->getWidth(), r.getWidth() - view.getScrollBarThickness()), editor->getHeight());
                editor->setTopLeftPosition ((holder.getWidth() - editor->getWidth()) / 2, 0);
            }
        }
        void take (std::unique_ptr<juce::Component> ed, const juce::String& title, bool bypassed)
        {
            editor = std::move (ed);
            name.setText ("Master: " + title, juce::dontSendNotification);
            bypass.setToggleState (bypassed, juce::dontSendNotification);
            holder.addAndMakeVisible (*editor);
            resized();
        }
    };

    InsertRack& rack;
    InsertHost& host;
    Plate plate;
    Panel panel;
    bool isExpanded = false;
    InsertUnit* shown = nullptr;    // the unit the editor belongs to
    InsertUnit* seen = nullptr;     // the unit in the slot at the last look

    std::shared_ptr<InsertUnit> unit() const { return rack.units()[0]; }

    void buildEditor()
    {
        auto u = unit();
        if (u == nullptr || (shown == u.get() && panel.editor != nullptr)) return;
        dropEditor();
        shown = u.get();
        host.embed (shown, [this] { dropEditor (false); isExpanded = false; panel.setVisible (false); plate.refresh(); if (onLayout) onLayout(); });
        panel.take (host.makeEditor (*u), u->name(), u->bypassed.load());
    }

    void dropEditor (bool tellHost = true)
    {
        if (shown != nullptr && tellHost) host.release (shown);
        shown = nullptr;
        if (panel.editor != nullptr) { panel.holder.removeChildComponent (panel.editor.get()); panel.editor.reset(); }
    }

    // a plugin loaded, replaced or removed from the slot (its menu): a new one opens expanded, a removed one closes
    void timerCallback() override
    {
        auto u = unit();
        if (u.get() == seen) return;
        seen = u.get();
        dropEditor (shown != nullptr && shown != u.get() ? true : false);
        // The Workshop waits in the slot minimised, even one a session brings back with settings: it opens when its
        // Expand is clicked (Umberto, December 24). Another plugin loaded into the slot opens expanded.
        const bool workshop = dynamic_cast<const WorkshopUnit*> (u.get()) != nullptr;
        setExpanded (u != nullptr && ! workshop);
    }
};
