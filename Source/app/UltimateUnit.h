#pragma once

// UltimateFX inside the DAW: the 13-machine effects unit, with the same engine and faceplate as the UltimateFX VST3
// plugin and The Workshop's effect (ultimatefx/). Its controls are kept as floats so the session saves them like any
// utility's (p_<id>); they go onto the engine at the top of each block.
#include "InsertRack.h"
#include "ultimatefx/UltimateFace.h"

struct UltimateUnit final : InsertUnit
{
    UltimateUnit()
    {
        for (int i = 0; i < ufx::kParams; ++i) values[(size_t) i] = engine.get (i);
    }

    juce::String kind() const override { return "UltimateFX"; }
    juce::String name() const override { return juce::String ("UltimateFX: ") + engine.voice().name; }
    bool hasOwnEditor() const override { return true; }

    std::vector<UnitParam> params() override
    {
        std::vector<UnitParam> v;
        for (int i = 0; i < ufx::kParams; ++i)
        {
            const auto& p = ufx::paramInfo()[(size_t) i];
            v.push_back ({ p.id, p.name, &values[(size_t) i], p.lo, p.hi, p.def, 0.0f, {}, i == ufx::pFreeze });
        }
        return v;
    }
    // the rack's faceplate: the machine, its program, and the mix
    std::vector<UnitParam> panelParams() override
    {
        auto all = params();
        std::vector<UnitParam> v;
        auto machine = all[ufx::pStyle];
        machine.label = "Machine";
        machine.text = [] (double x) { return juce::String (ufx::machines()[(size_t) std::clamp ((int) std::lround (x), 0, ufx::kMachines - 1)].name); };
        auto program = all[ufx::pProgram];
        program.label = "Program";
        program.text = [this] (double x)
        {
            const auto& m = ufx::machines()[(size_t) std::clamp ((int) std::lround (values[ufx::pStyle].load()), 0, ufx::kMachines - 1)];
            return juce::String (m.prog[(size_t) std::clamp ((int) std::lround (x), 0, m.programs - 1)].name);
        };
        auto mix = all[ufx::pMix]; mix.label = "Mix"; mix.text = unittext::pct;
        return { machine, program, mix };
    }

    std::unique_ptr<juce::Component> createEditor() override
    {
        struct Face final : juce::Component
        {
            Face (UltimateUnit& u) : controls (u), face (u.engine, controls) { addAndMakeVisible (face); setSize (face.getWidth(), face.getHeight()); }
            void resized() override { face.setBounds (getLocalBounds()); }
            Controls controls;
            ufx::UltimateFace face;
        };
        return std::make_unique<Face> (*this);
    }

    void prepare (double sampleRate, int) override { push(); engine.prepare (sampleRate); }
    void process (float* l, float* r, int n) override { push(); engine.process (l, r, n); }

    // a machine's own settings onto every control (the machine list on its face)
    void pickStyle (int s)
    {
        ufx::Processor scratch; scratch.loadStyleDefaults (s);
        for (int i = 0; i < ufx::kParams; ++i) { values[(size_t) i] = scratch.get (i); engine.set (i, values[(size_t) i].load()); }
    }

    ufx::Processor engine;
    std::array<std::atomic<float>, ufx::kParams> values {};

private:
    void push()
    {
        // the machine first, so the program is checked against the right one
        for (int i = 0; i < ufx::kParams; ++i)
        {
            const float v = values[(size_t) i].load (std::memory_order_relaxed);
            if (v != engine.get (i)) engine.set (i, v);
        }
    }

    // the faceplate writes the saved values and the engine together
    struct Controls final : ufx::UltimateControls
    {
        explicit Controls (UltimateUnit& u) : unit (u) {}
        float get (int id) override { return unit.engine.get (id); }
        void set (int id, float v) override { unit.engine.set (id, v); unit.values[(size_t) id] = unit.engine.get (id); }
        void pickStyle (int s) override { unit.pickStyle (s); }
        UltimateUnit& unit;
    };
};
