#pragma once

// TheDynamo inside the DAW: the same engine and faceplate as the TheDynamo VST3 plugin and The Workshop's effect
// (dynamo/), as a unit for any insert slot, the rack and the master insert. Its controls are kept as floats so the
// session saves them like any utility's (p_<id>), and they go onto the engine at the top of each block.
#include "InsertRack.h"
#include "dynamo/DynamoFace.h"

struct DynamoUnit final : InsertUnit
{
    DynamoUnit()
    {
        engine.loadStyleDefaults (engine.style.load());
        for (int i = 0; i < dynamo::kParams; ++i) values[(size_t) i] = dynamo::getParam (engine, i);
    }

    juce::String kind() const override { return "Dynamo"; }
    juce::String name() const override { return juce::String ("TheDynamo: ") + engine.voice().name; }
    bool hasOwnEditor() const override { return true; }

    std::vector<UnitParam> params() override
    {
        std::vector<UnitParam> v;
        for (int i = 0; i < dynamo::kParams; ++i)
        {
            const auto& p = dynamo::paramInfo()[(size_t) i];
            v.push_back ({ p.id, p.name, &values[(size_t) i], p.lo, p.hi, p.def, 0.0f, {}, false });
        }
        return v;
    }
    // the rack's faceplate: the four that matter most at a glance; the rest are on its window
    std::vector<UnitParam> panelParams() override
    {
        auto all = params();
        std::vector<UnitParam> v;
        for (int i : { dynamo::pInput, dynamo::pThreshold, dynamo::pOutput, dynamo::pMix })
        {
            auto p = all[(size_t) i];
            p.label = i == dynamo::pInput ? "In" : i == dynamo::pThreshold ? "Thr" : i == dynamo::pOutput ? "Out" : "Mix";
            p.text = i == dynamo::pMix ? std::function<juce::String (double)> (unittext::pct) : std::function<juce::String (double)> (unittext::db);
            v.push_back (p);
        }
        return v;
    }

    std::unique_ptr<juce::Component> createEditor() override
    {
        struct Face final : juce::Component
        {
            Face (DynamoUnit& u) : controls (u), face (u.engine, controls) { addAndMakeVisible (face); setSize (face.getWidth(), face.getHeight()); }
            void resized() override { face.setBounds (getLocalBounds()); }
            Controls controls;
            dynamo::DynamoFace face;
        };
        return std::make_unique<Face> (*this);
    }

    void prepare (double sampleRate, int) override { push(); engine.prepare (sampleRate); }
    void process (float* l, float* r, int n) override { push(); engine.setKey (keyL, keyR); engine.process (l, r, n); }
    bool takesKey() const override { return true; }

    // a style's own settings onto every control (the style combo on its face)
    void pickStyle (int style)
    {
        dynamo::Processor scratch; scratch.loadStyleDefaults (style);
        for (int i = 0; i < dynamo::kParams; ++i) { values[(size_t) i] = dynamo::getParam (scratch, i); dynamo::setParam (engine, i, values[(size_t) i].load()); }
    }

    // for meters and tests
    dynamo::Processor engine;
    std::array<std::atomic<float>, dynamo::kParams> values {};

private:
    void push() { for (int i = 0; i < dynamo::kParams; ++i) dynamo::setParam (engine, i, values[(size_t) i].load()); }

    // the faceplate writes the saved values (the engine follows on the next block, and at once for the face)
    struct Controls final : dynamo::DynamoControls
    {
        explicit Controls (DynamoUnit& u) : unit (u) {}
        float get (int id) override { return unit.values[(size_t) id].load(); }
        void set (int id, float v) override { unit.values[(size_t) id] = v; dynamo::setParam (unit.engine, id, v); }
        void pickStyle (int s) override { unit.pickStyle (s); }
        DynamoUnit& unit;
    };
};
