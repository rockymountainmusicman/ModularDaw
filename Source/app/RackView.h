#pragma once

// The 19-inch outboard rack, in its own window. Each unit is a faceplate: 1U for NAM, IR and the utilities, 2U for a
// VST3 plugin. A unit's jacks are on the patchbay as "Rack n" (top = its output, bottom = its input), open until
// patched. "+ Unit" adds an empty 1U space; Load puts a unit in it.
#include "Console.h"
#include "InsertHost.h"
#include "StripView.h"

namespace rackui
{
    constexpr int kU = 56;            // one rack unit, in pixels at 100%
    constexpr int kEar = 34;          // the rack ears with their screws
    constexpr int kWidth = 760;

    inline int heightOf (const InsertUnit* u) { return u != nullptr && u->kind() == "VST3" ? 2 : 1; }

    // faceplate finishes by unit kind (none of them copies a real product)
    inline juce::Colour plate (const InsertUnit* u)
    {
        if (u == nullptr) return juce::Colour (0xff2b2d30);
        const auto k = u->kind();
        if (k == "VST3")  return juce::Colour (0xff1e2024);
        if (k == "NAM")   return juce::Colour (0xffcfc6b0);
        if (k == "IR")    return juce::Colour (0xff3e4c5c);
        if (k == "Tone")  return juce::Colour (0xff4a5a48);
        if (k == "Dynamo") return juce::Colour (0xff24272c);   // dark steel, like its own face
        if (k == "RaQ")    return juce::Colour (0xff2e3035);
        if (k == "UltimateFX") return juce::Colour (0xff1d1f24);
        return juce::Colour (0xff6b6e73);
    }
    inline juce::Colour ink (const InsertUnit* u) { return u != nullptr && u->kind() == "NAM" ? juce::Colour (0xff23211c) : juce::Colour (0xffe6e8eb); }
}

class RackUnitView final : public juce::Component, private juce::Timer
{
public:
    std::function<void (int index, int dir)> onMove;
    std::function<void (int index)> onRemove;
    std::function<void (std::shared_ptr<InsertUnit>)> onEdit;   // show the unit's editor (in the rack window)

    RackUnitView (Console::Outboard& o, InsertHost& h, int idx) : out (o), host (h), index (idx)
    {
        setLookAndFeel (&graphite::look());
        unit = out.rack->units()[0];
        const auto inkC = rackui::ink (unit.get());
        number.setText (juce::String (index + 1), juce::dontSendNotification);
        number.setFont (juce::FontOptions (14.0f, juce::Font::bold));
        number.setColour (juce::Label::textColourId, inkC);
        number.setJustificationType (juce::Justification::centred);
        number.setTooltip ("Rack " + juce::String (index + 1) + " on the patchbay: top is this unit's output, bottom its input");
        addAndMakeVisible (number);

        title.setText (unit != nullptr ? unit->name() : juce::String ("Empty"), juce::dontSendNotification);
        title.setFont (juce::FontOptions (unit != nullptr && unit->kind() == "VST3" ? 17.0f : 14.0f, juce::Font::bold));
        title.setColour (juce::Label::textColourId, unit != nullptr ? inkC : inkC.withAlpha (0.45f));
        addAndMakeVisible (title);
        auto kindText = [] (const InsertUnit* u) -> juce::String
        {
            if (u == nullptr) return "click here or Load to fill this space";
            const auto k = u->kind();
            return k == "VST3" ? "VST3 plugin" : k == "NAM" ? "NAM capture" : k == "IR" ? "Impulse response" : "Utility";
        };
        kind.setText (kindText (unit.get()), juce::dontSendNotification);
        kind.setFont (juce::FontOptions (11.0f));
        kind.setColour (juce::Label::textColourId, inkC.withAlpha (0.7f));
        addAndMakeVisible (kind);

        load.setTooltip ("Put a VST3 plugin, NAM capture, IR or utility in this space");
        load.onClick = [this] { host.showMenu (*out.rack, 0, load); };
        up.setTooltip ("Move up the rack"); up.onClick = [this] { if (onMove) onMove (index, -1); };
        down.setTooltip ("Move down the rack"); down.onClick = [this] { if (onMove) onMove (index, +1); };
        remove.setTooltip ("Take this unit out of the rack (its cords come out too)");
        remove.onClick = [this] { if (onRemove) onRemove (index); };
        for (auto* b : { &load, &up, &down, &remove }) addAndMakeVisible (*b);
        for (auto* l : { &number, &title, &kind }) l->setInterceptsMouseClicks (false, false);   // a click on the plate opens the unit

        if (unit != nullptr)
        {
            bypass.setClickingTogglesState (true);
            bypass.setToggleState (unit->bypassed.load(), juce::dontSendNotification);
            bypass.setTooltip ("Bypass: the input passes straight through");
            bypass.onClick = [this] { unit->bypassed = bypass.getToggleState(); repaint(); };
            addAndMakeVisible (bypass);
            startTimerHz (5);   // the Byp key follows a Bypass pressed in the unit's window
            if (unit->kind() == "VST3" || unit->hasOwnEditor())
            {
                edit.setTooltip ("Open the plugin's own window (or click anywhere on its faceplate)");
                edit.onClick = [this] { if (onEdit) onEdit (unit); else host.openWindow (unit); };
                addAndMakeVisible (edit);
            }
            const juce::Colour caps[] = { graphite::red, graphite::grey, graphite::blue, graphite::green };
            int ci = 0;
            for (auto& p : unit->panelParams())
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
                auto k = std::make_unique<graphite::Knob> (*p.value, caps[ci++ % 4], p.lo, p.hi, p.def, p.label, juce::String(), p.mid);
                if (p.text) k->textFn = p.text;
                addAndMakeVisible (*k);
                knobs.push_back (std::move (k));
                knobNames.add (p.label.toUpperCase());
            }
        }
    }
    ~RackUnitView() override { setLookAndFeel (nullptr); }

    int units() const { return rackui::heightOf (unit.get()); }
    void refreshBypass()
    {
        if (unit != nullptr && bypass.getToggleState() != unit->bypassed.load()) { bypass.setToggleState (unit->bypassed.load(), juce::dontSendNotification); repaint(); }
    }
    void timerCallback() override { refreshBypass(); }

    // a click anywhere on the faceplate (not on a knob or button) opens a plugin's own window, or the Load menu in an
    // empty space
    bool opensOnClick() const { return unit == nullptr || unit->kind() == "VST3" || unit->hasOwnEditor(); }
    void mouseMove (const juce::MouseEvent&) override { setMouseCursor (opensOnClick() ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor); }
    void mouseUp (const juce::MouseEvent& e) override
    {
        if (e.mods.isPopupMenu() || e.mouseWasDraggedSinceMouseDown() || ! opensOnClick()) return;
        if (unit == nullptr) { host.showMenu (*out.rack, 0, load); return; }
        if (onEdit) onEdit (unit); else host.openWindow (unit);
    }

    void paint (juce::Graphics& g) override
    {
        auto r = getLocalBounds().toFloat().reduced (0.5f, 1.0f);
        const auto c = rackui::plate (unit.get());
        g.setGradientFill (juce::ColourGradient (c.brighter (0.08f), 0, r.getY(), c.darker (0.12f), 0, r.getBottom(), false));
        g.fillRect (r);
        g.setColour (juce::Colours::black.withAlpha (0.5f));
        g.drawRect (r, 1.0f);
        // ears with their screw slots, one pair per U
        for (int side = 0; side < 2; ++side)
        {
            const float x = side == 0 ? r.getX() + rackui::kEar / 2.0f : r.getRight() - rackui::kEar / 2.0f;
            for (int u = 0; u < units(); ++u)
            {
                const float y = r.getY() + rackui::kU * (float) u + rackui::kU / 2.0f;
                auto hole = juce::Rectangle<float> (13, 8).withCentre ({ x, y });
                g.setColour (juce::Colour (0xff101113)); g.fillRoundedRectangle (hole, 4);
                auto screw = juce::Rectangle<float> (9, 9).withCentre ({ x, y });
                g.setColour (juce::Colour (0xffb9bcc0)); g.fillEllipse (screw);
                g.setColour (juce::Colour (0xff55585c)); g.drawLine (x - 3, y, x + 3, y, 1.4f);
            }
        }
        if (unit != nullptr && unit->bypassed.load())
        {
            g.setColour (juce::Colours::black.withAlpha (0.25f));
            g.fillRect (r);
        }
        g.setColour (rackui::ink (unit.get()).withAlpha (0.75f));
        g.setFont (juce::FontOptions (9.5f, juce::Font::bold));
        for (int i = 0; i < (int) knobs.size(); ++i)
            g.drawText (knobNames[i], knobs[(size_t) i]->getBounds().translated (0, knobs[(size_t) i]->getHeight()).withHeight (11),
                        juce::Justification::centred);
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (rackui::kEar, 4);
        number.setBounds (r.removeFromLeft (26));
        auto buttons = r.removeFromRight (128);
        {
            auto top = buttons.removeFromTop (rackui::kU / 2 - 4).reduced (1, 2);
            const int w = top.getWidth() / 4;
            load.setBounds (top.removeFromLeft (w + 14).reduced (1, 0));
            up.setBounds (top.removeFromLeft (w - 5).reduced (1, 0));
            down.setBounds (top.removeFromLeft (w - 5).reduced (1, 0));
            remove.setBounds (top.reduced (1, 0));
            auto low = buttons.removeFromTop (rackui::kU / 2 - 4).reduced (1, 2);
            bypass.setBounds (low.removeFromLeft (low.getWidth() / 2).reduced (1, 0));
            edit.setBounds (low.reduced (1, 0));
        }
        auto name = r.removeFromLeft (210);
        title.setBounds (name.removeFromTop (units() > 1 ? 34 : 24));
        kind.setBounds (name.removeFromTop (16));
        r.removeFromLeft (8);
        if (! switches.empty())
        {
            auto sw = r.removeFromRight (70 * (int) switches.size());
            for (auto& b : switches) b->setBounds (sw.removeFromLeft (70).withSizeKeepingCentre (62, 22));
        }
        for (auto& k : knobs) k->setBounds (r.removeFromLeft (64).withTrimmedBottom (12).withSizeKeepingCentre (36, 36));
    }

private:
    Console::Outboard& out;
    InsertHost& host;
    int index;
    std::shared_ptr<InsertUnit> unit;
    juce::Label number, title, kind;
    juce::TextButton load { "Load" }, up { "^" }, down { "v" }, remove { "x" }, bypass { "Byp" }, edit { "Edit" };
    std::vector<std::unique_ptr<graphite::Knob>> knobs;
    std::vector<std::unique_ptr<juce::TextButton>> switches;
    juce::StringArray knobNames;
};

class RackView final : public juce::Component
{
public:
    std::function<void()> onChange;   // units added, removed or moved: the console and patchbay rebuild
    std::function<void (std::shared_ptr<InsertUnit>)> onEdit;

    RackView (Console& c, InsertHost& h) : console (c), host (h)
    {
        addUnit.setTooltip ("Add a 1U space to the rack");
        addUnit.onClick = [this]
        {
            if (! console.addOutboard())
                juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Rack", "The rack is full.");
            changed();
        };
        addAndMakeVisible (addUnit);
        rebuild();
    }

    void rebuild()
    {
        units.clear();
        for (int i = 0; i < (int) console.outboard.size(); ++i)
        {
            auto v = std::make_unique<RackUnitView> (console.outboard[(size_t) i], host, i);
            v->onMove = [this] (int idx, int dir) { console.moveOutboard (idx, dir); changed(); };
            v->onEdit = [this] (std::shared_ptr<InsertUnit> u) { if (onEdit) onEdit (std::move (u)); else host.openWindow (u); };
            v->onRemove = [this] (int idx)
            {
                host.forget (*console.outboard[(size_t) idx].rack);
                console.removeOutboard (idx);
                changed();
            };
            addAndMakeVisible (*v);
            units.push_back (std::move (v));
        }
        int u = 0;
        for (auto& v : units) u += v->units();
        setSize (rackui::kWidth + 2 * kRail, kHead + rackui::kU * std::max (8, u + 1) + 16);
        resized();
        repaint();
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (juce::Colour (0xff131416));
        auto frame = getLocalBounds().withTrimmedTop (kHead).reduced (4, 0).withTrimmedBottom (8);
        g.setColour (juce::Colour (0xff1b1c1f)); g.fillRect (frame);
        // rails with a hole per third of a U, as on real rails
        for (int side = 0; side < 2; ++side)
        {
            auto rail = side == 0 ? frame.removeFromLeft (kRail) : frame.withLeft (frame.getRight() - kRail);
            g.setGradientFill (juce::ColourGradient (juce::Colour (0xff8d9196), (float) rail.getX(), 0, juce::Colour (0xff5d6166), (float) rail.getRight(), 0, false));
            g.fillRect (rail);
            g.setColour (juce::Colour (0xff2a2c2f));
            for (int y = rail.getY() + rackui::kU / 6; y < rail.getBottom(); y += rackui::kU / 3)
                g.fillRoundedRectangle (juce::Rectangle<float> (7, 5).withCentre ({ (float) rail.getCentreX(), (float) y }), 2);
        }
        g.setColour (juce::Colour (0xffe8ebef)); g.setFont (juce::FontOptions (15.0f, juce::Font::bold));
        g.drawText ("Outboard rack", 12, 0, 300, kHead, juce::Justification::centredLeft);
        g.setColour (juce::Colour (0xff8e959c)); g.setFont (juce::FontOptions (12.0f));
        g.drawText (console.outboard.empty() ? juce::String ("Add a unit, load it, then right-click its Rack jacks on the patchbay to put it in a channel.")
                                              : "On the patchbay: Rack n top is its OUT, bottom its IN. Right-click a jack to put it in a channel insert and back.",
                    256, 0, 620, kHead, juce::Justification::centredLeft);
    }

    void resized() override
    {
        addUnit.setBounds (160, 8, 84, kHead - 16);   // by the title, where a narrow rack still shows it
        int y = kHead;
        for (auto& v : units)
        {
            const int h = rackui::kU * v->units();
            v->setBounds (kRail + 4 - rackui::kEar + 18, y, rackui::kWidth + 2 * rackui::kEar - 36, h);
            y += h;
        }
    }

private:
    static constexpr int kHead = 44, kRail = 22;
    Console& console;
    InsertHost& host;
    juce::TextButton addUnit { "+ Unit" };
    std::vector<std::unique_ptr<RackUnitView>> units;

    void changed() { if (onChange) juce::MessageManager::callAsync ([cb = onChange] { cb(); }); }
};

// The rack as a module (docked in the main window or in its own): the rack itself, or one unit's editor at its full
// size in the rack's place, with "Back to the rack" (the editor closes; the plugin stays in its slot). An editor bigger
// than the room it gets scrolls.
class RackModule final : public juce::Component
{
public:
    std::function<void()> onSizeWanted;   // an editor opened, closed or resized itself

    RackModule (Console& c, InsertHost& h) : host (h)
    {
        view = std::make_unique<RackView> (c, h);
        viewport.setViewedComponent (view.get(), false);
        viewport.setScrollBarsShown (true, false);
        view->onEdit = [this] (std::shared_ptr<InsertUnit> u) { showEditor (std::move (u)); };
        addAndMakeVisible (viewport);
        editorView.setScrollBarsShown (true, true);
        addChildComponent (editorView);
    }
    ~RackModule() override { closeEditor(); }

    RackView& rack() { return *view; }
    bool editing() const { return panel != nullptr; }

    // the size it would like: the rack (its height up to a screen's worth), or the editor's full size
    juce::Point<int> wanted() const
    {
        if (panel != nullptr) return { panel->getWidth() + editorView.getScrollBarThickness(), panel->getHeight() + editorView.getScrollBarThickness() };
        return { view->getWidth() + viewport.getScrollBarThickness(), std::min (view->getHeight(), 760) };
    }

    void resized() override
    {
        viewport.setBounds (getLocalBounds());
        editorView.setBounds (getLocalBounds());
    }

    void paint (juce::Graphics& g) override { g.fillAll (juce::Colour (0xff131416)); }

    void showEditor (std::shared_ptr<InsertUnit> u)
    {
        if (u == nullptr) return;
        closeEditor();
        unit = u.get();
        host.embed (unit, [this] { closeEditor (false); });   // the host closes it first if the unit goes
        panel = std::make_unique<Panel> (u->kind() + ": " + u->name(), host.makeEditor (*u), [this] { if (onSizeWanted) onSizeWanted(); },
                                         std::weak_ptr<InsertUnit> (u), [] {});
        panel->back.onClick = [this] { juce::MessageManager::callAsync ([sp = juce::Component::SafePointer<RackModule> (this)] { if (sp != nullptr) sp->closeEditor(); }); };
        editorView.setViewedComponent (panel.get(), false);
        viewport.setVisible (false);
        editorView.setVisible (true);
        if (onSizeWanted) onSizeWanted();
    }

    void closeEditor (bool tellHost = true)
    {
        if (panel == nullptr) return;
        if (tellHost && unit != nullptr) host.release (unit);
        unit = nullptr;
        editorView.setViewedComponent (nullptr, false);
        editorView.setVisible (false);
        viewport.setVisible (true);
        panel.reset();   // the plugin's editor goes; the plugin stays in its slot
        if (onSizeWanted) onSizeWanted();
    }

private:
    // the editor with a bar above it: the unit's name and the way back to the rack
    struct Panel final : juce::Component
    {
        static constexpr int kBar = 30;
        juce::Label name;
        juce::TextButton back { "Back to the rack" };
        std::unique_ptr<juce::Component> editor;
        std::function<void()> resizedSelf;
        InsertHost::BypassButton bypass;
        InsertHost::AutoGainButton autoGain;
        Panel (const juce::String& title, std::unique_ptr<juce::Component> ed, std::function<void()> onResize, std::weak_ptr<InsertUnit> u, std::function<void()> toggled)
            : editor (std::move (ed)), resizedSelf (std::move (onResize)), bypass (u, std::move (toggled)), autoGain ([u] { return u.lock(); })
        {
            addAndMakeVisible (bypass); addAndMakeVisible (autoGain);
            name.setText (title, juce::dontSendNotification);
            name.setColour (juce::Label::textColourId, juce::Colour (0xffe8ebef));
            name.setFont (juce::FontOptions (13.0f, juce::Font::bold));
            addAndMakeVisible (name); addAndMakeVisible (back); addAndMakeVisible (*editor);
            fit();
        }
        void fit() { setSize (std::max (560, editor->getWidth()), editor->getHeight() + kBar); }
        void resized() override
        {
            auto r = getLocalBounds();
            auto bar = r.removeFromTop (kBar).reduced (6, 3);
            back.setBounds (bar.removeFromRight (140));
            bar.removeFromRight (6);
            bypass.setBounds (bar.removeFromRight (80));
            bar.removeFromRight (6);
            autoGain.setBounds (bar.removeFromRight (140));
            name.setBounds (bar);
            editor->setTopLeftPosition (r.getX() + (r.getWidth() - editor->getWidth()) / 2, r.getY());
        }
        void childBoundsChanged (juce::Component* c) override { if (c == editor.get()) { fit(); if (resizedSelf) resizedSelf(); } }   // a plugin that resizes itself
        void paint (juce::Graphics& g) override { g.fillAll (juce::Colour (0xff1b1d20)); }
    };

    InsertHost& host;
    std::unique_ptr<RackView> view;
    juce::Viewport viewport, editorView;
    std::unique_ptr<Panel> panel;
    InsertUnit* unit = nullptr;
};
