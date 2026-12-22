#pragma once

// RaQ inside the DAW: the outboard EQ rack (four slots, twelve EQs), with the same engine and faceplate as the RaQ VST3
// plugin and The Workshop's effect (raq/). Its controls are kept as floats so the session saves them like any
// utility's (p_<id>); they go onto the engine at the top of each block.
#include "InsertRack.h"
#include "raq/RaqFace.h"

struct RaqUnit final : InsertUnit
{
    RaqUnit() : values ((size_t) raq::kParamsTotal())
    {
        for (int i = 0; i < raq::kParamsTotal(); ++i) values[(size_t) i] = raq::getParam (engine, i);
    }

    juce::String kind() const override { return "RaQ"; }
    juce::String name() const override { return "RaQ outboard EQ"; }
    bool hasOwnEditor() const override { return true; }

    std::vector<UnitParam> params() override
    {
        std::vector<UnitParam> v;
        for (int i = 0; i < raq::kParamsTotal(); ++i) v.push_back (param (i));
        return v;
    }
    // the rack's faceplate: the input and output, and which EQ is in each of the four slots
    std::vector<UnitParam> panelParams() override
    {
        std::vector<UnitParam> v;
        for (int i = 0; i < 6; ++i)
        {
            auto p = param (i);
            p.label = i < 4 ? "Slot " + juce::String (i + 1) : i == 4 ? "In" : "Out";
            v.push_back (p);
        }
        return v;
    }

    std::unique_ptr<juce::Component> createEditor() override
    {
        struct Face final : juce::Component
        {
            // the rack is tall, so on a smaller screen it is scaled down to leave room for the window's bars
            Face (RaqUnit& u) : controls (u), face (u.engine, controls)
            {
                addAndMakeVisible (face);
                face.setBounds (0, 0, raq::RaqFace::W, raq::RaqFace::H);
                float scale = 1.0f;
                if (auto* d = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay())
                    scale = juce::jlimit (0.5f, 1.0f, std::min ((float) (d->userArea.getHeight() - 120) / (float) raq::RaqFace::H,
                                                                (float) (d->userArea.getWidth() - 40) / (float) raq::RaqFace::W));
                face.setTransform (juce::AffineTransform::scale (scale));
                setSize (juce::roundToInt (raq::RaqFace::W * scale), juce::roundToInt (raq::RaqFace::H * scale));
            }
            Controls controls;
            raq::RaqFace face;
        };
        return std::make_unique<Face> (*this);
    }

    void prepare (double sampleRate, int) override { push(); engine.prepare (sampleRate); }
    void process (float* l, float* r, int n) override { push(); engine.process (l, r, n); }

    raq::Processor engine;
    std::vector<std::atomic<float>> values;

private:
    UnitParam param (int i)
    {
        const auto& c = raq::paramInfo()[(size_t) i];
        UnitParam p { juce::String (c.id), juce::String (c.name), &values[(size_t) i], c.lo, c.hi, c.def };
        if (c.kind == raq::Kind::step)
        {
            auto steps = c.steps;
            p.text = [steps] (double v) { const int k = (int) std::lround (v); return k >= 0 && k < (int) steps.size() ? juce::String (steps[(size_t) k]) : juce::String (k); };
        }
        else if (c.kind == raq::Kind::toggle) p.isSwitch = true;
        else if (c.unit == "dB") p.text = unittext::db;
        else if (c.unit == "Hz") p.text = unittext::hz;
        return p;
    }

    void push()
    {
        for (int i = 0; i < raq::kParamsTotal(); ++i)
        {
            const float v = values[(size_t) i].load (std::memory_order_relaxed);
            if (v != raq::getParam (engine, i)) raq::setParam (engine, i, v);
        }
    }

    // the faceplate writes the saved values and the engine together, so the next block's push agrees with it
    struct Controls final : raq::RaqControls
    {
        explicit Controls (RaqUnit& u) : unit (u) {}
        float get (int id) override { return raq::getParam (unit.engine, id); }
        void set (int id, float v) override
        {
            raq::setParam (unit.engine, id, v);
            unit.values[(size_t) id] = raq::getParam (unit.engine, id);   // rounded as the engine keeps it
        }
        RaqUnit& unit;
    };
};
