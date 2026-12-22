#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_dsp/juce_dsp.h>
#include "Chain.h"
#include "Listen.h"
#include "Master.h"
#include <BinaryData.h>

using APVTS = juce::AudioProcessorValueTreeState;
using namespace chain;

static juce::String pid (int fx, const char* what) { return juce::String (ids[fx]) + "_" + what; }

static APVTS::ParameterLayout layout()
{
    APVTS::ParameterLayout l;
    juce::StringArray src;
    for (auto* s : sources) src.add (s);
    l.add (std::make_unique<juce::AudioParameterChoice> (juce::ParameterID { "source", 1 }, "Source", src, 0));

    for (int i = 0; i < numFx; ++i)
    {
        const juce::String n (names[i]);
        l.add (std::make_unique<juce::AudioParameterBool>  (juce::ParameterID { pid (i, "on"), 1 }, n + " On", false));
        l.add (std::make_unique<juce::AudioParameterFloat> (juce::ParameterID { pid (i, "a"), 1 }, n + " " + knobA[i], 0.0f, 1.0f, i == eq ? 0.5f : 0.25f));
        l.add (std::make_unique<juce::AudioParameterFloat> (juce::ParameterID { pid (i, "b"), 1 }, n + " " + knobB[i], 0.0f, 1.0f, i == eq ? 0.5f : 0.25f));
    }

    // Mastering section
    auto flt = [&l] (const char* id, const char* name, float def)
    {
        l.add (std::make_unique<juce::AudioParameterFloat> (juce::ParameterID { id, 1 }, name, 0.0f, 1.0f, def));
    };
    l.add (std::make_unique<juce::AudioParameterBool> (juce::ParameterID { "master_on", 1 }, "Master On", false));
    l.add (std::make_unique<juce::AudioParameterBool> (juce::ParameterID { "master_auto", 1 }, "Master Auto Loudness", true));
    flt ("mb_low", "Master Squeeze Low", 0.25f);
    flt ("mb_mid", "Master Squeeze Mid", 0.25f);
    flt ("mb_high", "Master Squeeze High", 0.25f);
    flt ("tone_low", "Master Tone Low", 0.5f);
    flt ("tone_high", "Master Tone High", 0.5f);
    flt ("width", "Master Width", 0.5f);
    flt ("loud", "Master Loudness Target", 0.2f);
    return l;
}

class ViciousProcessor : public juce::AudioProcessor
{
public:
    ViciousProcessor()
        : AudioProcessor (BusesProperties().withInput ("In", juce::AudioChannelSet::stereo())
                                           .withOutput ("Out", juce::AudioChannelSet::stereo())),
          state (*this, nullptr, "ViciousLogic", layout())
    {
        for (int i = 0; i < numFx; ++i)
        {
            on[i] = state.getRawParameterValue (pid (i, "on"));
            a[i]  = state.getRawParameterValue (pid (i, "a"));
            b[i]  = state.getRawParameterValue (pid (i, "b"));
        }
        pMasterOn = state.getRawParameterValue ("master_on");
        pAuto     = state.getRawParameterValue ("master_auto");
        pMb[0] = state.getRawParameterValue ("mb_low");
        pMb[1] = state.getRawParameterValue ("mb_mid");
        pMb[2] = state.getRawParameterValue ("mb_high");
        pToneLow  = state.getRawParameterValue ("tone_low");
        pToneHigh = state.getRawParameterValue ("tone_high");
        pWidth    = state.getRawParameterValue ("width");
        pLoud     = state.getRawParameterValue ("loud");
    }

    bool isBusesLayoutSupported (const BusesLayout& l) const override
    {
        const auto out = l.getMainOutputChannelSet();
        return out == l.getMainInputChannelSet()
            && (out == juce::AudioChannelSet::mono() || out == juce::AudioChannelSet::stereo());
    }

    void prepareToPlay (double sr, int block) override
    {
        rate = sr;
        const juce::dsp::ProcessSpec spec { sr, (juce::uint32) block, (juce::uint32) getTotalNumOutputChannels() };
        low.prepare (spec);  high.prepare (spec);
        compressor.prepare (spec); chorusFx.prepare (spec); phaserFx.prepare (spec);
        line.setMaximumDelayInSamples ((int) (sr * 1.0));
        line.prepare (spec);
        verb.setSampleRate (sr);
        fxLimiter.prepare (sr, std::max (1, (int) std::lround (0.001 * sr)), 2);   // 1 ms lookahead, always in the path
        delaySamples.reset (sr, 0.1);
        delaySamples.setCurrentAndTargetValue (timeFor (a[delay]->load()));
        verb.reset();
        analyzer.prepare (sr);
        listenArmed = false;
        master.prepare (sr, block);
        setLatencySamples (fxLimiter.latency() + master.latencySamples());
    }
    void releaseResources() override {}

    void processBlock (juce::AudioBuffer<float>& buf, juce::MidiBuffer&) override
    {
        juce::ScopedNoDenormals noDenormals;
        juce::dsp::AudioBlock<float> block (buf);
        juce::dsp::ProcessContextReplacing<float> ctx (block);
        const int channels = buf.getNumChannels(), samples = buf.getNumSamples();
        auto isOn = [this] (int i) { return on[i]->load() > 0.5f; };
        auto A    = [this] (int i) { return a[i]->load(); };
        auto B    = [this] (int i) { return b[i]->load(); };
        auto db   = [] (float v) { return juce::Decibels::decibelsToGain (v); };

        // listening always hears the dry input
        analyzer.push (buf.getReadPointer (0), channels > 1 ? buf.getReadPointer (1) : nullptr, samples);

        if (isOn (eq))
        {
            // ArrayCoefficients: no heap allocation on the audio thread
            using C = juce::dsp::IIR::ArrayCoefficients<float>;
            *low.state  = C::makeLowShelf  (rate, 150.0f,  0.7f, db ((A (eq) - 0.5f) * 16.0f));
            *high.state = C::makeHighShelf (rate, 6000.0f, 0.7f, db ((B (eq) - 0.5f) * 16.0f));
            low.process (ctx); high.process (ctx);
        }
        if (isOn (comp))
        {
            compressor.setThreshold (-6.0f - A (comp) * 30.0f);
            compressor.setRatio (1.5f + A (comp) * 4.5f);
            compressor.setAttack (1.0f + B (comp) * 49.0f);
            compressor.setRelease (120.0f);
            compressor.process (ctx);
            buf.applyGain (db (A (comp) * 8.0f));
        }
        if (isOn (sat))
        {
            const float drive = 1.0f + A (sat) * 8.0f, mix = B (sat), norm = 1.0f / std::tanh (drive);
            for (int c = 0; c < channels; ++c)
            {
                auto* d = buf.getWritePointer (c);
                for (int n = 0; n < samples; ++n)
                    d[n] += mix * (std::tanh (d[n] * drive) * norm - d[n]);
            }
        }
        if (isOn (chorus))
        {
            chorusFx.setRate (0.1f + A (chorus) * 3.0f);
            chorusFx.setDepth (0.25f);
            chorusFx.setCentreDelay (8.0f);
            chorusFx.setFeedback (0.0f);
            chorusFx.setMix (B (chorus));
            chorusFx.process (ctx);
        }
        if (isOn (phaser))
        {
            phaserFx.setRate (0.05f + A (phaser) * 2.0f);
            phaserFx.setDepth (0.6f);
            phaserFx.setCentreFrequency (900.0f);
            phaserFx.setFeedback (0.3f);
            phaserFx.setMix (B (phaser));
            phaserFx.process (ctx);
        }
        if (isOn (delay))
        {
            delaySamples.setTargetValue (timeFor (A (delay)));
            const float mix = B (delay);
            for (int n = 0; n < samples; ++n)
            {
                const float t = delaySamples.getNextValue();
                for (int c = 0; c < channels; ++c)
                {
                    auto* d = buf.getWritePointer (c);
                    const float wet = line.popSample (c, t);
                    line.pushSample (c, d[n] + wet * 0.35f);
                    d[n] += wet * mix;
                }
            }
        }
        if (isOn (reverb))
        {
            juce::Reverb::Parameters p;
            p.roomSize = A (reverb); p.damping = 0.5f; p.width = 1.0f;
            p.wetLevel = B (reverb) * 0.5f; p.dryLevel = (1.0f - B (reverb) * 0.5f) * 0.5f;
            verb.setParameters (p);
            if (channels > 1) verb.processStereo (buf.getWritePointer (0), buf.getWritePointer (1), samples);
            else              verb.processMono (buf.getWritePointer (0), samples);
        }
        {
            // Limiter slot: push up, then hold a -1 dB ceiling. Always delays, so latency never changes.
            const bool limOn = isOn (limiter);
            if (limOn) buf.applyGain (db (A (limiter) * 12.0f));
            float* lp[2] = { buf.getWritePointer (0), channels > 1 ? buf.getWritePointer (1) : nullptr };
            fxLimiter.setRelease (20.0f + B (limiter) * 280.0f);
            fxLimiter.process (lp, channels, samples, db (-1.0f), limOn);
        }

        mastering::Params mp;
        mp.toneLowDb  = (pToneLow->load() - 0.5f) * 12.0f;
        mp.toneHighDb = (pToneHigh->load() - 0.5f) * 12.0f;
        for (int k = 0; k < 3; ++k) mp.mb[k] = pMb[k]->load();
        mp.width      = pWidth->load() * 2.0f;
        mp.targetLufs = -16.0f + pLoud->load() * 10.0f;
        mp.autoLoud   = pAuto->load() > 0.5f;
        master.process (buf, mp, pMasterOn->load() > 0.5f);
    }

    // ---- Message thread -------------------------------------------------
    void roll (int i)
    {
        const auto& r = rules[(int) state.getRawParameterValue ("source")->load()][i];
        const bool use = rng.nextFloat() < r.chance;
        set (pid (i, "on"), use ? 1.0f : 0.0f);
        if (use)
        {
            set (pid (i, "a"), juce::jmap (rng.nextFloat(), r.aMin, r.aMax));
            set (pid (i, "b"), juce::jmap (rng.nextFloat(), r.bMin, r.bMax));
        }
    }
    void generate() { for (int i = 0; i < numFx; ++i) if (! locked (i)) roll (i); }
    bool locked (int i) const       { return (bool) state.state.getProperty (pid (i, "lock"), false); }
    void setLocked (int i, bool v)  { state.state.setProperty (pid (i, "lock"), v, nullptr); }

    // mode 0 = tailor the FX chain, mode 1 = set up the master section
    void startListening (int mode)
    {
        listenMode = mode;
        listenArmed = true;
        analyzer.start (mode == 0 ? 6.0f : 9.0f);
    }
    void stopListening()            { listenArmed = false; analyzer.cancel(); }
    bool listening() const          { return listenArmed.load(); }
    float listenProgress() const    { return analyzer.progress(); }

    // Call from a timer. True when a listen just finished and was applied.
    bool pollListen (juce::String& message)
    {
        if (analyzer.state() != 2) return false;
        const auto r = analyzer.take();
        listenArmed = false;
        if (! r.valid) return false;
        const int src = (int) state.getRawParameterValue ("source")->load();
        if (listenMode == 0)
        {
            const auto plan = listen::planFx (r, src);
            for (int i = 0; i < numFx; ++i)
            {
                if (locked (i)) continue;
                set (pid (i, "on"), plan.on[i] ? 1.0f : 0.0f);
                if (plan.on[i]) { set (pid (i, "a"), plan.a[i]); set (pid (i, "b"), plan.b[i]); }
            }
        }
        else
        {
            const auto mp = listen::planMaster (r);
            set ("master_on", 1.0f); set ("master_auto", 1.0f);
            set ("mb_low", mp.mb[0]); set ("mb_mid", mp.mb[1]); set ("mb_high", mp.mb[2]);
            set ("tone_low", mp.toneLow); set ("tone_high", mp.toneHigh);
            set ("width", mp.width); set ("loud", mp.loud);
        }
        message = listen::describe (r, src, listenMode == 1);
        return true;
    }

    float masterLufs() const        { return master.lufsOut.load(); }
    float masterGain() const        { return master.gainOut.load(); }
    float masterLimiter() const     { return master.grOut.load(); }

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return "Vicious Logic"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 6.0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& out) override
    {
        if (auto xml = state.copyState().createXml()) copyXmlToBinary (*xml, out);
    }
    void setStateInformation (const void* data, int size) override
    {
        if (auto xml = getXmlFromBinary (data, size)) load (*xml);
    }
    void load (const juce::XmlElement& xml)
    {
        if (xml.hasTagName (state.state.getType())) state.replaceState (juce::ValueTree::fromXml (xml));
    }

    APVTS state;

private:
    float timeFor (float v) const { return (float) (rate * (0.06 + v * 0.69)); }
    void set (const juce::String& id, float v)
    {
        auto* p = state.getParameter (id);
        p->beginChangeGesture(); p->setValueNotifyingHost (v); p->endChangeGesture();
    }

    std::atomic<float>* on[numFx]; std::atomic<float>* a[numFx]; std::atomic<float>* b[numFx];
    std::atomic<float> *pMasterOn, *pAuto, *pMb[3], *pToneLow, *pToneHigh, *pWidth, *pLoud;
    double rate = 44100.0;
    juce::Random rng;
    using Shelf = juce::dsp::ProcessorDuplicator<juce::dsp::IIR::Filter<float>, juce::dsp::IIR::Coefficients<float>>;
    Shelf low, high;
    juce::dsp::Compressor<float> compressor;
    juce::dsp::Chorus<float> chorusFx;
    juce::dsp::Phaser<float> phaserFx;
    juce::dsp::DelayLine<float> line;
    juce::SmoothedValue<float> delaySamples;
    juce::Reverb verb;
    LookaheadLimiter fxLimiter;
    listen::Analyzer analyzer;
    mastering::Section master;
    std::atomic<bool> listenArmed { false };
    int listenMode = 0;
};

class ViciousEditor : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit ViciousEditor (ViciousProcessor& p) : AudioProcessorEditor (p), proc (p)
    {
        logo = juce::ImageCache::getFromMemory (BinaryData::logo_plugin_png, BinaryData::logo_plugin_pngSize);
        look.setColourScheme (juce::LookAndFeel_V4::getMidnightColourScheme());
        look.setColour (juce::Slider::rotarySliderFillColourId, red);
        look.setColour (juce::Slider::rotarySliderOutlineColourId, juce::Colour (0xff2a1418));
        look.setColour (juce::Slider::thumbColourId, silver);
        look.setColour (juce::ToggleButton::tickColourId, red);
        look.setColour (juce::ToggleButton::tickDisabledColourId, silver);
        look.setColour (juce::ToggleButton::textColourId, silver);
        look.setColour (juce::Label::textColourId, silver);
        look.setColour (juce::TextButton::buttonColourId, juce::Colour (0xff1c0e12));
        look.setColour (juce::TextButton::buttonOnColourId, red);
        look.setColour (juce::TextButton::textColourOffId, silver);
        look.setColour (juce::TextButton::textColourOnId, juce::Colours::white);
        look.setColour (juce::ComboBox::backgroundColourId, juce::Colour (0xff1c0e12));
        look.setColour (juce::ComboBox::outlineColourId, juce::Colour (0xff4a121a));
        look.setColour (juce::ComboBox::textColourId, silver);
        look.setColour (juce::ComboBox::arrowColourId, red);
        setLookAndFeel (&look);
        generate.setColour (juce::TextButton::buttonColourId, red);
        generate.setColour (juce::TextButton::textColourOffId, juce::Colours::white);

        for (int i = 0; i < numSources; ++i) source.addItem (sources[i], i + 1);
        sourceLink = std::make_unique<APVTS::ComboBoxAttachment> (proc.state, "source", source);
        generate.onClick = [this] { proc.generate(); };
        save.onClick = [this] { choose (true); };
        open.onClick = [this] { choose (false); };
        listenBtn.onClick = [this]
        {
            if (proc.listening()) { proc.stopListening(); setStatus ("Okay, ears closed."); }
            else { proc.startListening (tab); setStatus ("Play your audio. I'm listening."); }
        };
        for (auto* c : std::initializer_list<juce::Component*> { &source, &generate, &save, &open, &listenBtn }) addAndMakeVisible (c);

        for (auto* t : { &tabFx, &tabMaster })
        {
            t->setClickingTogglesState (true);
            t->setRadioGroupId (101);
            addAndMakeVisible (t);
        }
        tabFx.setToggleState (true, juce::dontSendNotification);
        tabFx.onClick     = [this] { setTab (0); };
        tabMaster.onClick = [this] { setTab (1); };
        status.setJustificationType (juce::Justification::centredLeft);
        status.setFont (juce::FontOptions (14.0f));
        setStatus ("Hit LISTEN, then play your audio.");
        addAndMakeVisible (status);

        for (int i = 0; i < numFx; ++i)
        {
            auto& s = strips[i];
            s.on.setButtonText (names[i]);
            s.onLink = std::make_unique<APVTS::ButtonAttachment> (proc.state, pid (i, "on"), s.on);
            const char* labels[2] = { knobA[i], knobB[i] };
            for (int k = 0; k < 2; ++k)
            {
                s.knob[k].setSliderStyle (juce::Slider::RotaryVerticalDrag);
                s.knob[k].setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
                s.link[k] = std::make_unique<APVTS::SliderAttachment> (proc.state, pid (i, k == 0 ? "a" : "b"), s.knob[k]);
                s.label[k].setText (labels[k], juce::dontSendNotification);
                s.label[k].setJustificationType (juce::Justification::centred);
                addAndMakeVisible (s.knob[k]); addAndMakeVisible (s.label[k]);
            }
            s.lock.setButtonText ("Lock");
            s.lock.setToggleState (proc.locked (i), juce::dontSendNotification);
            s.lock.onClick = [this, i] { proc.setLocked (i, strips[i].lock.getToggleState()); };
            s.reroll.setButtonText ("Reroll");
            s.reroll.onClick = [this, i] { if (! proc.locked (i)) proc.roll (i); };
            addAndMakeVisible (s.on); addAndMakeVisible (s.lock); addAndMakeVisible (s.reroll);
        }

        // Master page
        setupKnob (mbK[0], "mb_low", "Low");   setupKnob (mbK[1], "mb_mid", "Mid");   setupKnob (mbK[2], "mb_high", "High");
        setupKnob (toneK[0], "tone_low", "Low"); setupKnob (toneK[1], "tone_high", "High");
        setupKnob (widthK, "width", "Width");  setupKnob (loudK, "loud", "Target");
        widthK.s.onValueChange = [this] { widthK.l.setText (juce::String (widthK.s.getValue() * 2.0, 2) + "x", juce::dontSendNotification); };
        loudK.s.onValueChange  = [this] { loudK.l.setText (juce::String (-16.0 + loudK.s.getValue() * 10.0, 1) + " LUFS", juce::dontSendNotification); };
        widthK.s.onValueChange(); loudK.s.onValueChange();
        masterOn.setButtonText ("Master On");
        autoLoud.setButtonText ("Auto loudness");
        masterOnLink = std::make_unique<APVTS::ButtonAttachment> (proc.state, "master_on", masterOn);
        autoLink     = std::make_unique<APVTS::ButtonAttachment> (proc.state, "master_auto", autoLoud);
        bigLufs.setFont (juce::FontOptions (40.0f, juce::Font::bold));
        bigLufs.setJustificationType (juce::Justification::centredLeft);
        note.setFont (juce::FontOptions (13.0f));
        note.setJustificationType (juce::Justification::topLeft);
        note.setColour (juce::Label::textColourId, silver.withAlpha (0.65f));
        note.setText ("Limiter ceiling -1.0 dB at 4x oversampling. Loudness is an estimate (K-weighted, about 1.2 s window), not a certified meter. "
                      "Bass below 150 Hz is kept mono.", juce::dontSendNotification);
        for (auto* c : std::initializer_list<juce::Component*> { &masterOn, &autoLoud, &bigLufs, &gainLabel, &limLabel, &note }) addAndMakeVisible (c);

        setSize (760, 628);
        updateVisibility();
        startTimerHz (30);
    }
    ~ViciousEditor() override { stopTimer(); setLookAndFeel (nullptr); }

    void paint (juce::Graphics& g) override
    {
        g.setGradientFill (juce::ColourGradient (juce::Colour (0xff1a0a0f), 0.0f, 0.0f, juce::Colour (0xff070405), 0.0f, (float) getHeight(), false));
        g.fillAll();
        if (logo.isValid())
            g.drawImage (logo, juce::Rectangle<float> (10.0f, 6.0f, 306.0f, 112.0f), juce::RectanglePlacement::centred);
        g.setColour (red.withAlpha (0.6f));
        g.fillRect (12.0f, 122.0f, (float) getWidth() - 24.0f, 1.5f);

        const auto border = juce::Colour (0xff4a121a);
        if (tab == 0)
        {
            g.setColour (border);
            for (int i = 0; i < numFx; ++i) g.drawRoundedRectangle (cell (i).toFloat(), 8.0f, 1.0f);
        }
        else
        {
            const char* titles[5] = { "MULTIBAND SQUEEZE", "TONE", "STEREO", "LOUDNESS", "MASTER" };
            g.setFont (juce::FontOptions (13.0f, juce::Font::bold));
            for (int i = 0; i < 5; ++i)
            {
                const auto r = masterCell (i);
                g.setColour (border);
                g.drawRoundedRectangle (r.toFloat(), 8.0f, 1.0f);
                g.setColour (silver.withAlpha (0.8f));
                g.drawText (titles[i], r.withHeight (28).reduced (12, 0), juce::Justification::centredLeft);
            }
        }
    }

    void resized() override
    {
        const bool fx = tab == 0;
        if (fx)
        {
            source.setBounds (330, 20, 170, 34);
            generate.setBounds (510, 20, 234, 34);
            listenBtn.setBounds (535, 68, 209, 34);
        }
        else
            listenBtn.setBounds (330, 20, 414, 34);
        save.setBounds (330, 68, 95, 34);
        open.setBounds (430, 68, 95, 34);
        if (! fx) { save.setBounds (330, 68, 200, 34); open.setBounds (544, 68, 200, 34); }

        tabFx.setBounds (12, 132, 130, 26);
        tabMaster.setBounds (146, 132, 130, 26);
        status.setBounds (290, 132, 458, 26);

        for (int i = 0; i < numFx; ++i)
        {
            auto r = cell (i).reduced (8);
            auto& s = strips[i];
            s.on.setBounds (r.removeFromTop (26));
            auto bottom = r.removeFromBottom (28);
            s.lock.setBounds (bottom.removeFromLeft (70));
            s.reroll.setBounds (bottom);
            const int half = r.getWidth() / 2;
            for (int k = 0; k < 2; ++k)
            {
                auto col = r.removeFromLeft (half);
                s.label[k].setBounds (col.removeFromBottom (22));
                s.knob[k].setBounds (col);
            }
        }

        // master page
        place (mbK, 3, masterCell (0));
        place (toneK, 2, masterCell (1));
        place (&widthK, 1, masterCell (2));
        place (&loudK, 1, masterCell (3));
        const auto m = masterCell (4);
        masterOn.setBounds (m.getX() + 12, m.getY() + 32, 140, 26);
        autoLoud.setBounds (m.getX() + 170, m.getY() + 32, 180, 26);
        bigLufs.setBounds (m.getX() + 12, m.getY() + 76, 300, 56);
        gainLabel.setBounds (m.getX() + 12, m.getY() + 138, 300, 26);
        limLabel.setBounds (m.getX() + 12, m.getY() + 166, 300, 26);
        note.setBounds (m.getX() + 320, m.getY() + 76, m.getWidth() - 336, 130);
    }

private:
    struct Knob
    {
        juce::Slider s; juce::Label l;
        std::unique_ptr<APVTS::SliderAttachment> link;
    };

    void setupKnob (Knob& k, const char* id, const char* text)
    {
        k.s.setSliderStyle (juce::Slider::RotaryVerticalDrag);
        k.s.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
        k.link = std::make_unique<APVTS::SliderAttachment> (proc.state, id, k.s);
        k.l.setText (text, juce::dontSendNotification);
        k.l.setJustificationType (juce::Justification::centred);
        addAndMakeVisible (k.s); addAndMakeVisible (k.l);
    }
    static void place (Knob* k, int count, juce::Rectangle<int> cellRect)
    {
        auto r = cellRect.reduced (8);
        r.removeFromTop (26);
        const int w = r.getWidth() / count;
        for (int i = 0; i < count; ++i)
        {
            auto col = r.removeFromLeft (w);
            k[i].l.setBounds (col.removeFromBottom (24));
            k[i].s.setBounds (col.reduced (4));
        }
    }

    juce::Rectangle<int> cell (int i) const { return { 12 + (i % 4) * 186, 164 + (i / 4) * 228, 178, 220 }; }
    juce::Rectangle<int> masterCell (int i) const
    {
        switch (i)
        {
            case 0:  return { 12, 164, 364, 220 };
            case 1:  return { 384, 164, 178, 220 };
            case 2:  return { 570, 164, 178, 220 };
            case 3:  return { 12, 392, 178, 220 };
            default: return { 198, 392, 550, 220 };
        }
    }

    void setTab (int t)
    {
        tab = t;
        tabFx.setToggleState (t == 0, juce::dontSendNotification);
        tabMaster.setToggleState (t == 1, juce::dontSendNotification);
        updateVisibility();
        resized();
        repaint();
        if (! proc.listening()) setStatus ("Hit LISTEN, then play your audio.");
    }

    void updateVisibility()
    {
        const bool fx = tab == 0;
        source.setVisible (fx); generate.setVisible (fx);
        for (auto& s : strips)
            for (auto* c : std::initializer_list<juce::Component*> { &s.on, &s.lock, &s.reroll, &s.knob[0], &s.knob[1], &s.label[0], &s.label[1] })
                c->setVisible (fx);
        for (auto* k : { &mbK[0], &mbK[1], &mbK[2], &toneK[0], &toneK[1], &widthK, &loudK })
        { k->s.setVisible (! fx); k->l.setVisible (! fx); }
        for (auto* c : std::initializer_list<juce::Component*> { &masterOn, &autoLoud, &bigLufs, &gainLabel, &limLabel, &note })
            c->setVisible (! fx);
    }

    void setStatus (const juce::String& s) { status.setText (s, juce::dontSendNotification); }

    void timerCallback() override
    {
        juce::String msg;
        if (proc.pollListen (msg)) setStatus (msg);
        if (proc.listening())
        {
            const float p = proc.listenProgress();
            listenBtn.setButtonText ("LISTENING " + juce::String (juce::roundToInt (p * 100.0f)) + "%  (click to stop)");
            listenBtn.setToggleState (true, juce::dontSendNotification);
            if (p <= 0.0f) setStatus ("Waiting for sound. Press play.");
            else           setStatus ("Play your audio. I'm listening.");
        }
        else
        {
            listenBtn.setButtonText ("LISTEN");
            listenBtn.setToggleState (false, juce::dontSendNotification);
        }
        if (tab == 1)
        {
            const bool live = masterOn.getToggleState();
            const float l = proc.masterLufs();
            bigLufs.setText (live && l > -69.0f ? juce::String (l, 1) + " LUFS" : juce::String ("-- LUFS"), juce::dontSendNotification);
            gainLabel.setText (live ? "Gain " + juce::String (proc.masterGain(), 1) + " dB" : juce::String ("Master is off"), juce::dontSendNotification);
            limLabel.setText (live ? "Limiter " + juce::String (-proc.masterLimiter(), 1) + " dB" : juce::String(), juce::dontSendNotification);
        }
    }

    void choose (bool saving)
    {
        chooser = std::make_unique<juce::FileChooser> (saving ? "Save preset" : "Load preset",
            juce::File::getSpecialLocation (juce::File::userDocumentsDirectory), "*.vicious");
        const int chooserFlags = juce::FileBrowserComponent::canSelectFiles
            | (saving ? juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting
                      : juce::FileBrowserComponent::openMode);
        juce::Component::SafePointer<ViciousEditor> safe (this);
        chooser->launchAsync (chooserFlags, [safe, saving] (const juce::FileChooser& fc)
        {
            auto f = fc.getResult();
            if (safe == nullptr || f == juce::File()) return;
            if (saving)
            {
                if (auto xml = safe->proc.state.copyState().createXml()) xml->writeTo (f.withFileExtension ("vicious"));
            }
            else if (auto xml = juce::parseXML (f))
            {
                safe->proc.load (*xml);
                for (int i = 0; i < numFx; ++i)
                    safe->strips[i].lock.setToggleState (safe->proc.locked (i), juce::dontSendNotification);
            }
        });
    }

    struct Strip
    {
        juce::ToggleButton on, lock;
        juce::TextButton reroll;
        juce::Slider knob[2];
        juce::Label label[2];
        std::unique_ptr<APVTS::ButtonAttachment> onLink;
        std::unique_ptr<APVTS::SliderAttachment> link[2];
    };

    ViciousProcessor& proc;
    const juce::Colour red { 0xffc3101e }, silver { 0xffd8dade };
    juce::Image logo;
    juce::LookAndFeel_V4 look;
    juce::ComboBox source;
    juce::TextButton generate { "GENERATE" }, listenBtn { "LISTEN" }, save { "Save" }, open { "Load" };
    juce::TextButton tabFx { "FX CHAIN" }, tabMaster { "MASTER" };
    juce::Label status;
    Strip strips[numFx];
    Knob mbK[3], toneK[2], widthK, loudK;
    juce::ToggleButton masterOn, autoLoud;
    juce::Label bigLufs, gainLabel, limLabel, note;
    std::unique_ptr<APVTS::ButtonAttachment> masterOnLink, autoLink;
    std::unique_ptr<APVTS::ComboBoxAttachment> sourceLink;
    std::unique_ptr<juce::FileChooser> chooser;
    int tab = 0;
};

juce::AudioProcessorEditor* ViciousProcessor::createEditor() { return new ViciousEditor (*this); }
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new ViciousProcessor(); }
