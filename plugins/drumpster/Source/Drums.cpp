#include <juce_audio_utils/juce_audio_utils.h>
#include "DrumKit.h"
#include <BinaryData.h>
#include <algorithm>
#include <atomic>

using namespace drumkit;

namespace
{
const juce::Colour red (0xff2fcf10), silver (0xffdde6dc), panel (0xff0d170d), edge (0xff1f5a12), hot (0xff9dff4a);

// '.' off, 'x' on, 'X' accent. One string of 16 steps per pad.
struct Preset { const char* name; const char* rows[numPads]; };
const Preset presets[] = {
    { "Four on the floor", { "X...X...X...X...", "................", "................", "................", "....X.......X...", "..x...x...x...x.",
                             "................", "................", "................", "................", "................", "................",
                             "................", "................", "................", "................" } },
    { "Boom bap",          { "X.....x..x......", "................", "....X.......X...", ".......x.......x", "................", "x.x.x.x.x.x.x.xx",
                             "..............x.", "................", "................", "................", "................", "................",
                             "................", "................", "................", "................" } },
    { "Trap",              { "X.....x...x.....", "................", "........X.......", "................", "........x.......", "x.x.x.x.x.x.xxxx",
                             ".......x........", "................", "................", "................", "................", "................",
                             "................", "................", "................", "................" } },
    { "Breakbeat",         { "X.......x.x.....", "................", "....X..x....X..x", ".....x..........", "................", "x.x.x.x.x.x.x.x.",
                             "................", "................", "................", "................", "................", "................",
                             "................", "................", "................", "................" } },
};
constexpr int numPresets = (int) (sizeof (presets) / sizeof (presets[0]));
}

class DrumProcessor : public juce::AudioProcessor
{
public:
    using APVTS = juce::AudioProcessorValueTreeState;

    DrumProcessor()
        : AudioProcessor (BusesProperties().withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
          state (*this, nullptr, "DRUMPSTERLOGIC", layout())
    {
        for (int p = 0; p < numPads; ++p)
        {
            for (int s = 0; s < 16; ++s) steps[p][s].store (0);
            flash[p].store (0.f);
            const auto id = "p" + juce::String (p) + "_";
            pVol[p] = state.getRawParameterValue (id + "vol");
            pTune[p] = state.getRawParameterValue (id + "tune");
            pDecay[p] = state.getRawParameterValue (id + "decay");
            pPan[p] = state.getRawParameterValue (id + "pan");
        }
        pMaster = state.getRawParameterValue ("master");
        pBpm = state.getRawParameterValue ("bpm");
        pSwing = state.getRawParameterValue ("swing");
        pSeq = state.getRawParameterValue ("seq_on");
        pRun = state.getRawParameterValue ("run");
        applyPattern (0);
    }

    static APVTS::ParameterLayout layout()
    {
        APVTS::ParameterLayout l;
        for (int p = 0; p < numPads; ++p)
        {
            const auto id = "p" + juce::String (p) + "_";
            const auto nm = juce::String (padNames[p]) + " ";
            l.add (std::make_unique<juce::AudioParameterFloat> (juce::ParameterID { id + "vol", 1 }, nm + "Volume", juce::NormalisableRange<float> (0.f, 1.5f), 0.8f, juce::AudioParameterFloatAttributes().withStringFromValueFunction ([] (float v, int) { return juce::String (v, 2); })));
            l.add (std::make_unique<juce::AudioParameterFloat> (juce::ParameterID { id + "tune", 1 }, nm + "Tune", juce::NormalisableRange<float> (-12.f, 12.f, 0.1f), 0.f, juce::AudioParameterFloatAttributes().withStringFromValueFunction ([] (float v, int) { return juce::String (v, 1); })));
            l.add (std::make_unique<juce::AudioParameterFloat> (juce::ParameterID { id + "decay", 1 }, nm + "Decay", juce::NormalisableRange<float> (0.f, 1.f), 0.5f, juce::AudioParameterFloatAttributes().withStringFromValueFunction ([] (float v, int) { return juce::String (v, 2); })));
            l.add (std::make_unique<juce::AudioParameterFloat> (juce::ParameterID { id + "pan", 1 }, nm + "Pan", juce::NormalisableRange<float> (-1.f, 1.f), 0.f, juce::AudioParameterFloatAttributes().withStringFromValueFunction ([] (float v, int) { return juce::String (v, 2); })));
        }
        l.add (std::make_unique<juce::AudioParameterFloat> (juce::ParameterID { "master", 1 }, "Volume", juce::NormalisableRange<float> (0.f, 1.f), 0.8f, juce::AudioParameterFloatAttributes().withStringFromValueFunction ([] (float v, int) { return juce::String (v, 2); })));
        l.add (std::make_unique<juce::AudioParameterFloat> (juce::ParameterID { "bpm", 1 }, "BPM (standalone)", juce::NormalisableRange<float> (40.f, 240.f, 1.f), 120.f));
        l.add (std::make_unique<juce::AudioParameterFloat> (juce::ParameterID { "swing", 1 }, "Swing", juce::NormalisableRange<float> (0.f, 1.f), 0.f, juce::AudioParameterFloatAttributes().withStringFromValueFunction ([] (float v, int) { return juce::String (v, 2); })));
        l.add (std::make_unique<juce::AudioParameterBool> (juce::ParameterID { "seq_on", 1 }, "Sequencer", true));
        l.add (std::make_unique<juce::AudioParameterBool> (juce::ParameterID { "run", 1 }, "Run (own clock)", false));
        return l;
    }

    // ---- patterns ----
    void applyPattern (int id)
    {
        for (int p = 0; p < numPads; ++p)
            for (int s = 0; s < 16; ++s) steps[p][s].store (0);
        if (id >= 0 && id < numPresets)
        {
            for (int p = 0; p < numPads; ++p)
                for (int s = 0; s < 16; ++s)
                {
                    const char c = presets[id].rows[p][s];
                    steps[p][s].store (c == 'X' ? 2 : c == 'x' ? 1 : 0);
                }
        }
        else if (id == 100) // random
        {
            static const float dens[numPads] = { 0.25f, 0.1f, 0.18f, 0.12f, 0.1f, 0.55f, 0.1f, 0.03f, 0.08f, 0.06f, 0.06f, 0.05f, 0.2f, 0.08f, 0.05f, 0.06f };
            for (int p = 0; p < numPads; ++p)
                for (int s = 0; s < 16; ++s)
                    if (rng.nextFloat() < dens[p]) steps[p][s].store (rng.nextFloat() < 0.25f ? 2 : 1);
            steps[0][0].store (2);
        }
    }

    // ---- samples ----
    bool loadSample (int pad, const juce::File& f)
    {
        juce::AudioFormatManager fm; fm.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> r (fm.createReaderFor (f));
        if (r == nullptr || r->lengthInSamples < 2) return false;
        const int n = (int) std::min<juce::int64> (r->lengthInSamples, (juce::int64) (r->sampleRate * 20.0));
        auto smp = std::make_shared<Sample>();
        smp->data.setSize ((int) std::min<unsigned> (2u, r->numChannels), n);
        if (! r->read (&smp->data, 0, n, 0, true, true)) return false;
        smp->rate = r->sampleRate;
        smp->name = f.getFileName();
        {
            juce::SpinLock::ScopedLockType sl (sampleLock);
            samples[pad] = smp;
        }
        samplePath[pad] = f.getFullPathName();
        return true;
    }
    void clearSample (int pad)
    {
        { juce::SpinLock::ScopedLockType sl (sampleLock); samples[pad].reset(); }
        samplePath[pad] = {};
    }
    juce::String sampleName (int pad) const
    {
        juce::SpinLock::ScopedLockType sl (sampleLock);
        return samples[pad] ? samples[pad]->name : juce::String();
    }
    bool hasSteps (int pad) const
    {
        for (int s = 0; s < 16; ++s) if (steps[pad][s].load() != 0) return true;
        return false;
    }

    void triggerFromUi (int pad) { pending.fetch_or (1u << pad); }

    // ---- audio ----
    void prepareToPlay (double sr, int) override
    {
        rate = sr;
        for (auto& v : voices) v.active = false;
        internalPos = 0.0;
    }
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout& l) const override
    {
        return l.getMainOutputChannelSet() == juce::AudioChannelSet::stereo() && l.getMainInputChannelSet().isDisabled();
    }

    void processBlock (juce::AudioBuffer<float>& buf, juce::MidiBuffer& midi) override
    {
        juce::ScopedNoDenormals nd;
        const int n = buf.getNumSamples();
        buf.clear();

        struct Ev { int pos, pad; float vel; };
        Ev evs[512]; int ne = 0;
        auto add = [&] (int pos, int pad, float vel) { if (ne < 512) evs[ne++] = { pos, pad, vel }; };

        for (const auto m : midi)
        {
            const auto msg = m.getMessage();
            if (msg.isNoteOn())
            {
                const int p = msg.getNoteNumber() - 36;
                if (p >= 0 && p < numPads) add (juce::jlimit (0, n - 1, m.samplePosition), p, msg.getFloatVelocity());
            }
        }
        const uint32_t pend = pending.exchange (0);
        for (int p = 0; p < numPads; ++p) if (pend & (1u << p)) add (0, p, 0.9f);

        // sequencer: follow the host when it is playing, otherwise use our own clock if RUN is on
        bool hostSync = false; double bpm = 120.0, pos16 = 0.0;
        if (pSeq->load() > 0.5f)
        {
            if (auto* ph = getPlayHead())
                if (auto pi = ph->getPosition())
                    if (pi->getIsPlaying())
                        if (auto ppq = pi->getPpqPosition())
                            if (auto b = pi->getBpm()) { hostSync = true; bpm = *b; pos16 = *ppq * 4.0; }
            const bool own = ! hostSync && pRun->load() > 0.5f;
            if (own) { bpm = pBpm->load(); pos16 = internalPos; }
            if (hostSync || own)
            {
                bpm = std::max (20.0, bpm);
                const double sps = rate * 60.0 / bpm / 4.0;
                const double end16 = pos16 + (double) n / sps;
                const float sw = pSwing->load();
                for (long long k = (long long) std::ceil (pos16 - 1.0e-9); (double) k < end16; ++k)
                {
                    double off = ((double) k - pos16) * sps;
                    if ((k & 1) && sw > 0.f) off += (double) sw * 0.3 * sps;
                    const int pos = juce::jlimit (0, n - 1, (int) off);
                    const int step = (int) (((k % 16) + 16) % 16);
                    currentStep.store (step);
                    for (int p = 0; p < numPads; ++p)
                    {
                        const int s = steps[p][step].load();
                        if (s != 0) add (pos, p, s == 2 ? 1.0f : 0.7f);
                    }
                }
                if (own) internalPos = end16;
            }
            else { internalPos = 0.0; currentStep.store (-1); }
        }
        else { internalPos = 0.0; currentStep.store (-1); }

        std::stable_sort (evs, evs + ne, [] (const Ev& a, const Ev& b) { return a.pos < b.pos; });

        const float master = pMaster->load();
        const float relStep = (float) (1.0 / (0.005 * rate));
        auto* L = buf.getWritePointer (0);
        auto* R = buf.getNumChannels() > 1 ? buf.getWritePointer (1) : nullptr;
        int ei = 0;
        for (int i = 0; i < n; ++i)
        {
            while (ei < ne && evs[ei].pos <= i) { trigger (evs[ei].pad, evs[ei].vel); ++ei; }
            float sl = 0.f, sr = 0.f;
            for (auto& v : voices)
            {
                if (! v.active) continue;
                float l, r;
                if (v.sample)
                {
                    renderSample (v, rate, l, r);
                    const float gl = std::sqrt (0.5f * (1.f - std::max (0.f, v.pp.pan)) ) * 1.4142f;
                    const float gr = std::sqrt (0.5f * (1.f + std::min (0.f, v.pp.pan))) * 1.4142f;
                    l *= gl; r *= gr;
                }
                else
                {
                    const float x = renderSynth (v, rate);
                    l = x * std::sqrt (0.5f * (1.f - v.pp.pan)) * 1.4142f;
                    r = x * std::sqrt (0.5f * (1.f + v.pp.pan)) * 1.4142f;
                }
                float g = v.vel * v.pp.vol;
                if (v.releasing) { v.relGain -= relStep; if (v.relGain <= 0.f) { v.active = false; continue; } g *= v.relGain; }
                sl += l * g; sr += r * g;
                v.t += 1.0 / rate;
            }
            sl = std::tanh (sl * master); sr = std::tanh (sr * master);
            L[i] = sl; if (R) R[i] = sr;
        }
        for (int p = 0; p < numPads; ++p) { /* flash decay is handled by the editor */ }
    }

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return "Drumpster Logic"; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 2.0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& out) override
    {
        auto vt = state.copyState();
        juce::String pat;
        for (int p = 0; p < numPads; ++p) for (int s = 0; s < 16; ++s) pat << (char) ('0' + steps[p][s].load());
        juce::ValueTree pt ("PATTERN"); pt.setProperty ("data", pat, nullptr); vt.addChild (pt, -1, nullptr);
        juce::ValueTree st ("SAMPLES");
        for (int p = 0; p < numPads; ++p) if (samplePath[p].isNotEmpty()) st.setProperty ("p" + juce::String (p), samplePath[p], nullptr);
        vt.addChild (st, -1, nullptr);
        if (auto xml = vt.createXml()) copyXmlToBinary (*xml, out);
    }
    void setStateInformation (const void* data, int size) override
    {
        auto xml = getXmlFromBinary (data, size);
        if (xml == nullptr || ! xml->hasTagName (state.state.getType())) return;
        auto vt = juce::ValueTree::fromXml (*xml);
        state.replaceState (vt);
        auto pt = vt.getChildWithName ("PATTERN");
        if (pt.isValid())
        {
            const auto d = pt.getProperty ("data").toString();
            if (d.length() == numPads * 16)
                for (int p = 0; p < numPads; ++p) for (int s = 0; s < 16; ++s)
                    steps[p][s].store (juce::jlimit (0, 2, (int) (d[p * 16 + s] - '0')));
        }
        auto st = vt.getChildWithName ("SAMPLES");
        for (int p = 0; p < numPads; ++p)
        {
            const auto path = st.getProperty ("p" + juce::String (p)).toString();
            if (path.isNotEmpty()) { if (! loadSample (p, juce::File (path))) clearSample (p); }
            else clearSample (p);
        }
    }

    APVTS state;
    std::atomic<uint8_t> steps[numPads][16];
    std::atomic<float> flash[numPads];
    std::atomic<int> currentStep { -1 };

private:
    void trigger (int pad, float vel)
    {
        if (pad == 5 || pad == 6)
            for (auto& v : voices) if (v.active && (v.pad == 5 || v.pad == 6)) v.releasing = true;
        Voice* slot = nullptr;
        for (auto& v : voices) if (! v.active) { slot = &v; break; }
        if (slot == nullptr)
        {
            slot = &voices[0];
            for (auto& v : voices) if (v.age < slot->age) slot = &v;
        }
        Voice nv;
        nv.active = true; nv.pad = pad; nv.vel = vel; nv.age = ++counter;
        nv.rng = 12345u + (uint32_t) counter * 2654435761u;
        nv.pp.vol = pVol[pad]->load(); nv.pp.tune = pTune[pad]->load(); nv.pp.decay = pDecay[pad]->load(); nv.pp.pan = pPan[pad]->load();
        {
            juce::SpinLock::ScopedTryLockType sl (sampleLock);
            if (sl.isLocked() && samples[pad]) nv.sample = samples[pad];
        }
        *slot = std::move (nv);
        flash[pad].store (1.f);
    }

    double rate = 44100.0, internalPos = 0.0;
    uint64_t counter = 0;
    std::atomic<uint32_t> pending { 0 };
    Voice voices[40];
    std::shared_ptr<Sample> samples[numPads];
    juce::String samplePath[numPads];
    mutable juce::SpinLock sampleLock;
    juce::Random rng;
    std::atomic<float> *pVol[numPads], *pTune[numPads], *pDecay[numPads], *pPan[numPads];
    std::atomic<float> *pMaster, *pBpm, *pSwing, *pSeq, *pRun;
};

// ------------------------------------------------------------------ UI
class PadButton : public juce::Component
{
public:
    PadButton (DrumProcessor& p, int i, std::function<void (int)> onPick) : proc (p), idx (i), pick (std::move (onPick)) {}
    bool selected = false;
    void paint (juce::Graphics& g) override
    {
        auto b = getLocalBounds().toFloat().reduced (1.f);
        const float f = proc.flash[idx].load();
        g.setColour (panel.interpolatedWith (red, f * 0.85f));
        g.fillRoundedRectangle (b, 8.f);
        g.setColour (selected ? red : edge);
        g.drawRoundedRectangle (b, 8.f, selected ? 2.5f : 1.f);
        g.setColour (silver);
        g.setFont (juce::FontOptions (15.f, juce::Font::bold));
        g.drawText (padNames[idx], b.reduced (4.f), juce::Justification::centred);
        g.setFont (juce::FontOptions (11.f));
        g.setColour (silver.withAlpha (0.55f));
        g.drawText (juce::String (idx + 1) + " / note " + juce::MidiMessage::getMidiNoteName (36 + idx, true, true, 3), b.reduced (6.f), juce::Justification::bottomLeft);
        if (proc.hasSteps (idx)) { g.setColour (red); g.fillEllipse (b.getRight() - 14.f, b.getY() + 6.f, 7.f, 7.f); }
        if (proc.sampleName (idx).isNotEmpty()) { g.setColour (hot); g.drawText ("WAV", b.reduced (6.f), juce::Justification::topLeft); }
    }
    void mouseDown (const juce::MouseEvent&) override { pick (idx); proc.triggerFromUi (idx); }
private:
    DrumProcessor& proc; int idx; std::function<void (int)> pick;
};

class StepButton : public juce::Component
{
public:
    StepButton (DrumProcessor& p, int i, const int& sel) : proc (p), step (i), selPad (sel) {}
    void paint (juce::Graphics& g) override
    {
        auto b = getLocalBounds().toFloat().reduced (2.f);
        const int s = proc.steps[selPad][step].load();
        const bool beat = (step / 4) % 2 == 0;
        g.setColour (s == 2 ? hot : s == 1 ? red : (beat ? juce::Colour (0xff122012) : panel));
        g.fillRoundedRectangle (b, 5.f);
        g.setColour (proc.currentStep.load() == step ? silver : edge);
        g.drawRoundedRectangle (b, 5.f, proc.currentStep.load() == step ? 2.f : 1.f);
    }
    void mouseDown (const juce::MouseEvent&) override
    {
        auto& a = proc.steps[selPad][step];
        a.store ((uint8_t) ((a.load() + 1) % 3));
        repaint();
    }
private:
    DrumProcessor& proc; int step; const int& selPad;
};

class DrumEditor : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit DrumEditor (DrumProcessor& p) : AudioProcessorEditor (p), proc (p)
    {
        logo = juce::ImageCache::getFromMemory (BinaryData::drumpster_plugin_png, BinaryData::drumpster_plugin_pngSize);
        look.setColourScheme (juce::LookAndFeel_V4::getMidnightColourScheme());
        look.setColour (juce::Slider::rotarySliderFillColourId, red);
        look.setColour (juce::Slider::rotarySliderOutlineColourId, juce::Colour (0xff12230f));
        look.setColour (juce::Slider::thumbColourId, silver);
        look.setColour (juce::Slider::textBoxTextColourId, silver);
        look.setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
        look.setColour (juce::ToggleButton::tickColourId, red);
        look.setColour (juce::ToggleButton::tickDisabledColourId, silver);
        look.setColour (juce::ToggleButton::textColourId, silver);
        look.setColour (juce::Label::textColourId, silver);
        look.setColour (juce::TextButton::buttonColourId, panel);
        look.setColour (juce::TextButton::buttonOnColourId, red);
        look.setColour (juce::TextButton::textColourOffId, silver);
        look.setColour (juce::TextButton::textColourOnId, juce::Colours::black);
        setLookAndFeel (&look);

        for (int i = 0; i < numPads; ++i)
        {
            pads[i] = std::make_unique<PadButton> (proc, i, [this] (int k) { select (k); });
            addAndMakeVisible (*pads[i]);
        }
        for (int i = 0; i < 16; ++i)
        {
            stepBtns[i] = std::make_unique<StepButton> (proc, i, selected);
            addAndMakeVisible (*stepBtns[i]);
        }

        auto knob = [this] (juce::Slider& s, juce::Label& l, const juce::String& name, int tb = 60) {
            s.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
            s.setTextBoxStyle (juce::Slider::TextBoxBelow, false, tb, 16);
            addAndMakeVisible (s);
            l.setText (name, juce::dontSendNotification); l.setJustificationType (juce::Justification::centred);
            l.setFont (juce::FontOptions (12.f, juce::Font::bold));
            addAndMakeVisible (l);
        };
        knob (bpm, bpmL, "BPM"); knob (swing, swingL, "SWING"); knob (vol, volL, "VOLUME");
        bpmA = std::make_unique<APVTS::SliderAttachment> (proc.state, "bpm", bpm);
        swingA = std::make_unique<APVTS::SliderAttachment> (proc.state, "swing", swing);
        volA = std::make_unique<APVTS::SliderAttachment> (proc.state, "master", vol);

        run.setClickingTogglesState (true); addAndMakeVisible (run);
        runA = std::make_unique<APVTS::ButtonAttachment> (proc.state, "run", run);
        seqOn.setClickingTogglesState (true); addAndMakeVisible (seqOn);
        seqA = std::make_unique<APVTS::ButtonAttachment> (proc.state, "seq_on", seqOn);
        addAndMakeVisible (patternBtn);
        patternBtn.onClick = [this] {
            juce::PopupMenu m;
            for (int i = 0; i < numPresets; ++i) m.addItem (i + 1, presets[i].name);
            m.addItem (100, "Random"); m.addItem (200, "Clear all");
            m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (patternBtn), [this] (int r) {
                if (r == 0) return;
                proc.applyPattern (r == 200 ? -1 : r == 100 ? 100 : r - 1);
                repaintAll();
            });
        };

        const char* names[4] = { "VOLUME", "TUNE", "DECAY", "PAN" };
        for (int i = 0; i < 4; ++i) knob (kn[i], knL[i], names[i], 56);
        kn[1].setTextValueSuffix (" st");

        padTitle.setFont (juce::FontOptions (24.f, juce::Font::bold)); padTitle.setColour (juce::Label::textColourId, red);
        addAndMakeVisible (padTitle);
        sampleLbl.setFont (juce::FontOptions (13.f)); addAndMakeVisible (sampleLbl);
        loadBtn.onClick = [this] { chooseSample(); }; addAndMakeVisible (loadBtn);
        clearBtn.onClick = [this] { proc.clearSample (selected); select (selected); repaintAll(); }; addAndMakeVisible (clearBtn);
        stepTitle.setFont (juce::FontOptions (13.f, juce::Font::bold)); addAndMakeVisible (stepTitle);
        note.setFont (juce::FontOptions (12.f)); note.setColour (juce::Label::textColourId, silver.withAlpha (0.6f));
        note.setText ("Steps: click to cycle off > on > accent. MIDI notes C1 to D#2 play the pads. Follows the host tempo when the host is playing; in standalone use RUN. Hats choke each other.", juce::dontSendNotification);
        note.setMinimumHorizontalScale (1.f);
        addAndMakeVisible (note);

        setSize (760, 610);
        select (0);
        startTimerHz (30);
    }
    ~DrumEditor() override { stopTimer(); setLookAndFeel (nullptr); }

    void select (int k)
    {
        selected = k;
        for (int i = 0; i < numPads; ++i) { pads[i]->selected = (i == k); }
        const char* ids[4] = { "vol", "tune", "decay", "pan" };
        for (int i = 0; i < 4; ++i)
        {
            att[i].reset();
            att[i] = std::make_unique<APVTS::SliderAttachment> (proc.state, "p" + juce::String (k) + "_" + ids[i], kn[i]);
        }
        padTitle.setText (padNames[k], juce::dontSendNotification);
        const auto nm = proc.sampleName (k);
        sampleLbl.setText (nm.isEmpty() ? "Sound: built-in synth" : "Sound: " + nm, juce::dontSendNotification);
        stepTitle.setText ("STEPS: " + juce::String (padNames[k]).toUpperCase(), juce::dontSendNotification);
        repaintAll();
    }
    void repaintAll() { for (auto& p : pads) p->repaint(); for (auto& s : stepBtns) s->repaint(); }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (juce::Colour (0xff040704));
        g.drawImage (logo, juce::Rectangle<float> (8.f, 14.f, 310.f, 96.f), juce::RectanglePlacement::centred);
        g.setColour (red); g.fillRect (12, 124, getWidth() - 24, 2);
        g.setColour (panel); g.fillRoundedRectangle (400.f, 136.f, 348.f, 282.f, 8.f);
        g.setColour (edge); g.drawRoundedRectangle (400.f, 136.f, 348.f, 282.f, 8.f, 1.f);
        g.setColour (silver.withAlpha (0.5f)); g.setFont (juce::FontOptions (11.f));
        for (int i = 0; i < 16; ++i) g.drawText (juce::String (i + 1), 12 + i * 46, 522, 46, 14, juce::Justification::centred);
    }
    void resized() override
    {
        auto place = [] (juce::Slider& s, juce::Label& l, int x, int y) { l.setBounds (x, y, 80, 14); s.setBounds (x, y + 14, 80, 62); };
        place (bpm, bpmL, 440, 44); place (swing, swingL, 530, 44); place (vol, volL, 620, 44);
        seqOn.setBounds (330, 46, 100, 30); run.setBounds (330, 82, 100, 32);
        patternBtn.setBounds (620, 10, 128, 28);

        for (int i = 0; i < numPads; ++i) pads[i]->setBounds (12 + (i % 4) * 96, 136 + (i / 4) * 72, 90, 66);
        padTitle.setBounds (412, 142, 200, 32);
        for (int i = 0; i < 4; ++i)
        {
            const int x = 408 + i * 85;
            knL[i].setBounds (x, 184, 80, 14); kn[i].setBounds (x, 198, 80, 86);
        }
        sampleLbl.setBounds (412, 300, 328, 20);
        loadBtn.setBounds (412, 326, 150, 30); clearBtn.setBounds (572, 326, 150, 30);
        stepTitle.setBounds (12, 430, 400, 20);
        for (int i = 0; i < 16; ++i) stepBtns[i]->setBounds (12 + i * 46, 454, 46, 64);
        note.setBounds (12, 546, 736, 60);
    }

private:
    using APVTS = juce::AudioProcessorValueTreeState;

    void timerCallback() override
    {
        for (int i = 0; i < numPads; ++i)
        {
            const float f = proc.flash[i].load();
            if (f > 0.f) { proc.flash[i].store (std::max (0.f, f - 0.12f)); pads[i]->repaint(); }
        }
        for (auto& s : stepBtns) s->repaint();
    }

    void chooseSample()
    {
        chooser = std::make_shared<juce::FileChooser> ("Pick a sound for " + juce::String (padNames[selected]), juce::File(), "*.wav;*.aif;*.aiff;*.flac;*.ogg;*.mp3");
        const int pad = selected;
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [this, pad] (const juce::FileChooser& fc) {
            const auto f = fc.getResult();
            if (f == juce::File()) return;
            if (! proc.loadSample (pad, f))
                juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Couldn't load that", "Try a WAV, AIFF, FLAC, OGG or MP3 file.");
            select (selected);
        });
    }

    DrumProcessor& proc;
    int selected = 0;
    juce::Image logo;
    juce::LookAndFeel_V4 look;
    std::unique_ptr<PadButton> pads[numPads];
    std::unique_ptr<StepButton> stepBtns[16];
    juce::Slider bpm, swing, vol, kn[4];
    juce::Label bpmL, swingL, volL, knL[4], padTitle, sampleLbl, stepTitle, note;
    juce::TextButton run { "RUN" }, seqOn { "SEQUENCER" }, patternBtn { "PATTERNS" }, loadBtn { "Load sound..." }, clearBtn { "Use synth" };
    std::unique_ptr<APVTS::SliderAttachment> bpmA, swingA, volA, att[4];
    std::unique_ptr<APVTS::ButtonAttachment> runA, seqA;
    std::shared_ptr<juce::FileChooser> chooser;
};

juce::AudioProcessorEditor* DrumProcessor::createEditor() { return new DrumEditor (*this); }

#ifndef VD_TEST
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new DrumProcessor(); }
#endif
