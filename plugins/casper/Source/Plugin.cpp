// Ca$per Logic: AU / VST3 instrument. Processor and host glue.
#include <juce_audio_processors/juce_audio_processors.h>
#include <array>
#include <atomic>
#include "CasperParameters.h"
#include "CasperDSP.h"
#include "CasperPresets.h"
#include "CasperEditor.h"

class CasperProcessor : public juce::AudioProcessor,
                        private juce::AudioProcessorValueTreeState::Listener
{
public:
    CasperProcessor()
        : AudioProcessor (BusesProperties()
                              .withOutput ("Out", juce::AudioChannelSet::stereo(), true)
                              .withInput  ("Sidechain", juce::AudioChannelSet::stereo(), false)),
          apvts (*this, nullptr, "CASPER", casper::createParameterLayout())
    {
        apvts.addParameterListener (casper::ids::preset, this);
    }

    ~CasperProcessor() override { apvts.removeParameterListener (casper::ids::preset, this); }

    const juce::String getName() const override { return "Ca$per Logic"; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 2.0; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void prepareToPlay (double sampleRate, int) override
    {
        engine.prepare (sampleRate);
        sr = sampleRate;
        // apply the current Vibe once so a fresh instance sounds like its preset
        applyVibe (juce::roundToInt (apvts.getRawParameterValue (casper::ids::preset)->load()));
    }

    void releaseResources() override {}

    bool isBusesLayoutSupported (const BusesLayout& layouts) const override
    {
        return layouts.getMainOutputChannelSet() == juce::AudioChannelSet::stereo()
            && (layouts.getMainInputChannelSet().isDisabled()
                || layouts.getMainInputChannelSet() == juce::AudioChannelSet::stereo());
    }

    void processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi) override
    {
        juce::ScopedNoDenormals noDenormals;
        const int n = buffer.getNumSamples();
        buffer.clear();

        // on-screen keyboard notes join the MIDI stream
        keyboardState.processNextMidiBuffer (midi, 0, n, true);

        // Sidechain: the second input bus, mixed to mono. Nullptr when nothing is connected.
        std::vector<float> sc;
        const float* scPtr = nullptr;
        if (sidechainBusActive())
        {
            auto scBus = getBusBuffer (buffer, true, 1);
            if (scBus.getNumChannels() >= 2)
            {
                sc.resize ((size_t) n);
                const float* l = scBus.getReadPointer (0);
                const float* r = scBus.getReadPointer (1);
                for (int i = 0; i < n; ++i) sc[(size_t) i] = 0.5f * (l[i] + r[i]);
                scPtr = sc.data();
            }
        }

        // Tempo: the host's while it plays, otherwise the BPM box. Standalone has no host, so it always uses the box.
        // WRAITH, POSSESS and the sequencer all follow this clock.
        double bpm = apvts.getRawParameterValue (casper::ids::fallbackBpm)->load();
        double hostPpq = 0.0;
        bool hostPlaying = false;
        if (auto* ph = getPlayHead())
            if (auto pos = ph->getPosition())
                if (pos->getIsPlaying())
                    if (auto q = pos->getPpqPosition())
                    {
                        hostPlaying = true;
                        hostPpq = *q;
                        if (auto b = pos->getBpm(); b && *b > 0.0) bpm = *b;
                    }
        casper::Params p = casper::readParams (apvts, bpm);
        engine.setParams (p);

        // sequencer notes go into the same MIDI buffer, so the split below places them
        sequence (midi, n, bpm, hostPlaying, hostPpq);

        // Split the block at each MIDI event so notes land on the right sample.
        int start = 0;
        auto renderTo = [&] (int end)
        {
            if (end <= start) return;
            engine.render (buffer.getWritePointer (0) + start, buffer.getWritePointer (1) + start,
                           end - start, scPtr ? scPtr + start : nullptr);
            start = end;
        };

        for (const auto meta : midi)
        {
            const auto msg = meta.getMessage();
            const int at = juce::jlimit (0, n, meta.samplePosition);
            renderTo (at);
            if (msg.isNoteOn())       engine.noteOn (msg.getNoteNumber(), msg.getFloatVelocity());
            else if (msg.isNoteOff()) engine.noteOff (msg.getNoteNumber());
            else if (msg.isAllNotesOff() || msg.isAllSoundOff()) engine.allNotesOff();
        }
        renderTo (n);

        // feed the scope: left channel, ring buffer, read by the editor on its timer
        int w = scopeWrite.load (std::memory_order_relaxed);
        const float* l = buffer.getReadPointer (0);
        for (int i = 0; i < n; ++i) { scopeRing[(size_t) w] = l[i]; w = (w + 1) % (int) scopeRing.size(); }
        scopeWrite.store (w, std::memory_order_release);
    }

    juce::AudioProcessorEditor* createEditor() override
    {
        return new CasperEditor (*this, apvts, keyboardState, scopeRing, scopeWrite);
    }
    bool hasEditor() const override { return true; }

    void getStateInformation (juce::MemoryBlock& dest) override
    {
        if (auto xml = apvts.copyState().createXml()) copyXmlToBinary (*xml, dest);
    }

    void setStateInformation (const void* data, int size) override
    {
        if (auto xml = getXmlFromBinary (data, size); xml && xml->hasTagName (apvts.state.getType()))
        {
            // restoring a session must not let the Vibe listener overwrite the saved sound
            restoring = true;
            apvts.replaceState (juce::ValueTree::fromXml (*xml));
            restoring = false;
            lastVibe = juce::roundToInt (apvts.getRawParameterValue (casper::ids::preset)->load());
        }
    }

    juce::AudioProcessorValueTreeState apvts;
    juce::MidiKeyboardState keyboardState;
    std::array<float, 2048> scopeRing {};
    std::atomic<int> scopeWrite { 0 };

private:
    casper::Engine engine;
    double sr = 44100.0;
    int lastVibe = -1;
    bool restoring = false;
    double seqPos = 0.0;          // sequencer's own clock, in quarter notes
    int seqHeld = -1;             // note the sequencer is currently holding
    bool seqSlidePrev = false;    // previous step slides into this one

    bool sidechainBusActive() const { return getBus (true, 1) != nullptr && getBus (true, 1)->isEnabled(); }

    // 16-step sequencer. Follows the host transport while it plays, otherwise runs on its own clock.
    void sequence (juce::MidiBuffer& midi, int n, double bpm, bool hostPlaying, double hostPpq)
    {
        const double ppqPerSample = bpm / 60.0 / sr;
        const double blockStart = hostPlaying ? hostPpq : seqPos;
        if (! hostPlaying) seqPos += n * ppqPerSample;

        if (apvts.getRawParameterValue (casper::ids::seqRun)->load() < 0.5f)
        {
            if (seqHeld >= 0) midi.addEvent (juce::MidiMessage::noteOff (1, seqHeld), 0);
            seqHeld = -1;
            seqSlidePrev = false;
            return;
        }

        const int rate = juce::roundToInt (apvts.getRawParameterValue (casper::ids::seqRate)->load());
        const double stepsPerBeat = rate == 0 ? 2.0 : (rate == 1 ? 4.0 : 8.0);
        const int base = 36 + juce::roundToInt (apvts.getRawParameterValue (casper::ids::key)->load());

        // every step boundary that falls inside this block
        for (double k = std::ceil (blockStart * stepsPerBeat - 1e-9); ; k += 1.0)
        {
            const int off = (int) std::ceil ((k / stepsPerBeat - blockStart) / ppqPerSample);
            if (off >= n) break;
            const int step = (int) (((long long) k % 16 + 16) % 16);
            triggerStep (step, juce::jmax (0, off), midi, base);
        }
    }

    void triggerStep (int step, int off, juce::MidiBuffer& midi, int base)
    {
        auto raw = [this] (const juce::String& id) { return apvts.getRawParameterValue (id)->load(); };
        const bool gate  = raw (casper::ids::seqGateId (step)) > 0.5f;
        const bool slide = raw (casper::ids::seqSlideId (step)) > 0.5f;
        const int note   = base + juce::roundToInt (raw (casper::ids::seqPitchId (step)));
        const int old    = seqHeld;

        if (! gate)
        {
            if (old >= 0) midi.addEvent (juce::MidiMessage::noteOff (1, old), off);
            seqHeld = -1;
        }
        else if (seqSlidePrev && old >= 0)
        {
            // slide: the new note starts before the old one is released, so the engine's held list stays right
            if (note != old)
            {
                midi.addEvent (juce::MidiMessage::noteOn (1, note, 0.8f), off);
                midi.addEvent (juce::MidiMessage::noteOff (1, old), off);
            }
            seqHeld = note;
        }
        else
        {
            if (old >= 0) midi.addEvent (juce::MidiMessage::noteOff (1, old), off);
            midi.addEvent (juce::MidiMessage::noteOn (1, note, 0.8f), off);
            seqHeld = note;
        }
        seqSlidePrev = gate && slide;
    }

    void applyVibe (int index)
    {
        if (index == lastVibe) return;
        lastVibe = index;
        casper::Params p = casper::readParams (apvts, 120.0);
        casper::applyPreset (p, index);
        casper::writeSoundParams (apvts, p);
    }

    void parameterChanged (const juce::String& id, float value) override
    {
        if (restoring) return;
        if (id == casper::ids::preset)
            applyVibe (juce::roundToInt (value));
    }

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (CasperProcessor)
};

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new CasperProcessor(); }
