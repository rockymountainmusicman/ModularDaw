// A tiny VST3 instrument for the tests: no audio input, stereo out, and it plays a 0.1 DC level while any note is held
// (so a test can tell notes reached it), and while the host plays it puts the host's tempo / 1000 on the right side.
// A second output, "Kick" (off until the host turns it on), plays 0.2 while a note is held, like a drum sampler's
// separate outs.
#include <juce_audio_utils/juce_audio_utils.h>
struct P : juce::AudioProcessor
{
    P() : AudioProcessor (BusesProperties().withOutput ("Output", juce::AudioChannelSet::stereo(), true)
                                           .withOutput ("Kick", juce::AudioChannelSet::stereo(), false)) {}
    const juce::String getName() const override { return "TestSynth"; }
    void prepareToPlay (double, int) override {}
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout& l) const override
    {
        if (l.getMainOutputChannelSet() != juce::AudioChannelSet::stereo()) return false;
        for (int b = 1; b < l.outputBuses.size(); ++b)
            if (! l.outputBuses[b].isDisabled() && l.outputBuses[b] != juce::AudioChannelSet::stereo()) return false;
        return true;
    }
    void processBlock (juce::AudioBuffer<float>& b, juce::MidiBuffer& midi) override
    {
        for (const auto m : midi)
        {
            const auto msg = m.getMessage();
            if (msg.isNoteOn()) ++held;
            else if (msg.isNoteOff()) held = std::max (0, held - 1);
        }
        // with the host's transport running it reports the tempo it sees on the right channel (bpm / 1000)
        float right = -1.0f;
        if (auto* ph = getPlayHead())
            if (auto pos = ph->getPosition())
                if (pos->getIsPlaying() && pos->getBpm().hasValue()) right = (float) (*pos->getBpm() / 1000.0);
        const float v = held > 0 ? 0.1f : 0.0f;
        for (int c = 2; c < b.getNumChannels(); ++c) for (int i = 0; i < b.getNumSamples(); ++i) b.setSample (c, i, held > 0 ? 0.2f : 0.0f);
        if (right >= 0.0f)
        {
            for (int i = 0; i < b.getNumSamples(); ++i) { b.setSample (0, i, v); if (b.getNumChannels() > 1) b.setSample (1, i, right); }
            return;
        }
        for (int c = 0; c < std::min (2, b.getNumChannels()); ++c) for (int i = 0; i < b.getNumSamples(); ++i) b.setSample (c, i, v);
    }
    int held = 0;
    double getTailLengthSeconds() const override { return 0; }
    bool acceptsMidi() const override { return true; }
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
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new P(); }
