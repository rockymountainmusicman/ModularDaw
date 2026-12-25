#pragma once
// The Workshop inside Modular DAW: the whole Workshop (its lanes, TheVirtualPatchbay and every effect) built into the
// app from the TheWorkshop repository (cmake/WorkshopChain.cmake), so it runs as part of the DAW with no VST3 hosting in
// between. It is the default in every channel's insert slot one and in the Master insert.
//
// Every channel has one, so it must cost nothing until it is used: the unit starts as a placeholder with no Workshop
// made, passing the sound straight through. The Workshop itself is made the first time its window opens (or when a
// session brings back a Workshop that has settings), and an empty or idle Workshop returns at once (the Workshop side).
// Its settings are the Workshop plugin's own state, so a rig moves between the plugin and the DAW unchanged.
#include "InsertRack.h"
#if MDAW_NO_WORKSHOP   // the tests that don't need it: a stand-in that passes the sound through
struct WorkshopProcessor : juce::AudioProcessor
{
    const juce::String getName() const override { return "The Workshop (not built in)"; }
    void prepareToPlay (double, int) override {}
    void releaseResources() override {}
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override {}
    double getTailLengthSeconds() const override { return 0; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    juce::AudioProcessorEditor* createEditor() override { return nullptr; }
    bool hasEditor() const override { return false; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}
    void getStateInformation (juce::MemoryBlock&) override {}
    void setStateInformation (const void*, int) override {}
};
#else
#include <TheWorkshop.h>
#endif   // TheWorkshop's WorkshopProcessor

struct WorkshopUnit final : InsertUnit
{
    juce::String kind() const override { return "Workshop"; }
    juce::String name() const override { return "The Workshop"; }
    bool hasOwnEditor() const override { return true; }
    bool used() const { return proc != nullptr; }

    // message thread: makes the Workshop now (opening its window, or a session's settings)
    WorkshopProcessor& workshop()
    {
        if (proc == nullptr)
        {
            auto p = std::make_unique<WorkshopProcessor>();
            p->setPlayHead (&HostPlayHead::get());
            p->setPlayConfigDetails (2, 2, sr, block);
            p->prepareToPlay (sr, block);
            if (pendingState.getSize() > 0) p->setStateInformation (pendingState.getData(), (int) pendingState.getSize());
            pendingState.reset();
            std::atomic_store (&live, std::shared_ptr<WorkshopProcessor> (std::move (p)));
            proc = std::atomic_load (&live).get();
        }
        return *proc;
    }

    std::unique_ptr<juce::Component> createEditor() override
    {
        auto& w = workshop();
        if (auto* ed = w.createEditorIfNeeded())
        {
            // the processor owns the editor's lifetime through editorBeingDeleted; the window deletes the editor
            struct Holder final : juce::Component
            {
                explicit Holder (juce::AudioProcessorEditor* e) : editor (e) { addAndMakeVisible (*editor); setSize (e->getWidth(), e->getHeight()); }
                ~Holder() override { if (editor != nullptr) editor->processor.editorBeingDeleted (editor.get()); editor.reset(); }   // else createEditorIfNeeded gives nullptr next time
                void resized() override { editor->setBounds (getLocalBounds()); }
                void childBoundsChanged (juce::Component*) override { setSize (editor->getWidth(), editor->getHeight()); }
                std::unique_ptr<juce::AudioProcessorEditor> editor;
            };
            return std::make_unique<Holder> (ed);
        }
        return nullptr;
    }

    void prepare (double sampleRate, int maxBlock) override
    {
        sr = sampleRate; block = maxBlock;
        scratch.setSize (2, maxBlock, false, true, false);
        if (proc != nullptr) { proc->setPlayConfigDetails (2, 2, sr, block); proc->prepareToPlay (sr, block); }
    }

    void process (float* l, float* r, int n) override
    {
        auto p = std::atomic_load (&live);
        if (p == nullptr || n > scratch.getNumSamples()) return;   // a placeholder: the sound goes straight through
        float* ch[2] = { l, r };
        juce::AudioBuffer<float> view (ch, 2, n);
        midi.clear();
        p->processBlock (view, midi);
    }

    int latency() const override { auto p = std::atomic_load (&live); return p != nullptr ? p->getLatencySamples() : 0; }

    // sessions: the Workshop plugin's own state (empty while it is a placeholder)
    juce::MemoryBlock state() const
    {
        juce::MemoryBlock m;
        if (proc != nullptr) proc->getStateInformation (m);
        else m = pendingState;
        return m;
    }
    void setState (const juce::MemoryBlock& m)
    {
        if (m.getSize() == 0) return;
        if (proc != nullptr) proc->setStateInformation (m.getData(), (int) m.getSize());
        else { pendingState = m; workshop(); }   // settings to play: make it now
    }

private:
    std::shared_ptr<WorkshopProcessor> live;   // what the audio thread plays (atomic_load / atomic_store)
    WorkshopProcessor* proc = nullptr;          // message thread
    juce::MemoryBlock pendingState;
    juce::AudioBuffer<float> scratch;
    juce::MidiBuffer midi;
    double sr = 48000.0;
    int block = 512;
};
