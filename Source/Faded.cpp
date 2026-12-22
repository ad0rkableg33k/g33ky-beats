#include <juce_audio_utils/juce_audio_utils.h>
#include <BinaryData.h>
#include "FadedDSP.h"
#include <array>
#include <atomic>
#include <cmath>
#include <limits>
#include <map>

namespace
{
const juce::Colour fBg (0xff060a16),fPanel (0xff0c1424), fEdge (0xff1c3a6a), fAccent (0xff2f7bff), fAccent2 (0xff9fd0ff), fText (0xffeaf2ff);
const juce::StringArray fKeys { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
juce::StringArray fScales() { juce::StringArray s; for (int i = 0; i < gl::numScales; ++i) s.add (gl::scales[i].name); return s; }
const juce::StringArray fHarm { "Off", "3rd", "5th", "3rd + 5th" };
}

class FadedProcessor : public juce::AudioProcessor
{
public:
    using APVTS = juce::AudioProcessorValueTreeState;
    using juce::AudioProcessor::processBlock;

    FadedProcessor()
        : AudioProcessor (BusesProperties().withInput ("Input", juce::AudioChannelSet::stereo(), true)
                                           .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
          state (*this, nullptr, "FADEDLOGIC", layout())
    {
        pKey = state.getRawParameterValue ("key"); pScale = state.getRawParameterValue ("scale");
        pSpeed = state.getRawParameterValue ("speed"); pTune = state.getRawParameterValue ("tune_mix");
        pHarm = state.getRawParameterValue ("harmony"); pHarmLvl = state.getRawParameterValue ("harmony_level");
        pDbl = state.getRawParameterValue ("doubler"); pWidth = state.getRawParameterValue ("width"); pMix = state.getRawParameterValue ("mix");
    }

    static APVTS::ParameterLayout layout()
    {
        APVTS::ParameterLayout l;
        auto flt = [&] (const char* id, const char* name, float def) {
            l.add (std::make_unique<juce::AudioParameterFloat> (juce::ParameterID { id, 1 }, name, juce::NormalisableRange<float> (0.f, 1.f), def,
                   juce::AudioParameterFloatAttributes().withStringFromValueFunction ([] (float v, int) { return juce::String (juce::roundToInt (v * 100)) + "%"; }))); };
        l.add (std::make_unique<juce::AudioParameterChoice> (juce::ParameterID { "key", 1 }, "Key", fKeys, 0));
        l.add (std::make_unique<juce::AudioParameterChoice> (juce::ParameterID { "scale", 1 }, "Scale", fScales(), 0));
        flt ("speed", "Speed", 0.1f);
        flt ("tune_mix", "Tune amount", 1.f);
        l.add (std::make_unique<juce::AudioParameterChoice> (juce::ParameterID { "harmony", 1 }, "Harmony", fHarm, 0));
        flt ("harmony_level", "Harmony level", 0.5f);
        flt ("doubler", "Doubler", 0.f);
        flt ("width", "Width", 0.5f);
        flt ("mix", "Mix", 1.f);
        return l;
    }

    fl::Params readParams() const
    {
        fl::Params p;
        p.key = (int) pKey->load(); p.scale = (int) pScale->load();
        p.speed = pSpeed->load(); p.tuneMix = pTune->load();
        const int h = (int) pHarm->load();                 // 0 off, 1 = 3rd, 2 = 5th, 3 = both
        p.harmony = h;
        p.harmonyLevel = pHarmLvl->load(); p.doubler = pDbl->load(); p.width = pWidth->load(); p.mix = pMix->load();
        return p;
    }

    void prepareToPlay (double sr, int) override
    {
        engL.setSampleRate (sr); engR.setSampleRate (sr);
        setLatencySamples (fl::Engine::latency);
    }
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout& l) const override
    {
        return l.getMainOutputChannelSet() == juce::AudioChannelSet::stereo()
            && (l.getMainInputChannelSet() == juce::AudioChannelSet::stereo() || l.getMainInputChannelSet() == juce::AudioChannelSet::mono());
    }

    void processBlock (juce::AudioBuffer<float>& buf, juce::MidiBuffer&) override
    {
        juce::ScopedNoDenormals nd;
        const int n = buf.getNumSamples();
        const int nin = getTotalNumInputChannels();
        if (nin == 0) { buf.clear(); return; }
        const auto p = readParams();
        float* L = buf.getWritePointer (0);
        float* R = buf.getNumChannels() > 1 ? buf.getWritePointer (1) : nullptr;
        const float* inR = nin > 1 ? buf.getReadPointer (1) : nullptr;
        for (int i = 0; i < n; ++i)
        {
            const float xl = L[i];
            const float xr = inR ? inR[i] : xl;
            float al, ar, bl, br;
            engL.process (xl, p, al, ar);
            engR.process (xr, p, bl, br);
            L[i] = al;
            if (R) R[i] = br;
        }
        detHz.store ((float) engL.detectedHz());
    }

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return "Faded Logic"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.05; }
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
        if (auto xml = getXmlFromBinary (data, size))
            if (xml->hasTagName (state.state.getType())) state.replaceState (juce::ValueTree::fromXml (*xml));
    }

    APVTS state;
    std::atomic<float> detHz { 0.f };

private:
    fl::Engine engL, engR;
    std::atomic<float> *pKey, *pScale, *pSpeed, *pTune, *pHarm, *pHarmLvl, *pDbl, *pWidth, *pMix;
};

class FadedEditor : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    using APVTS = juce::AudioProcessorValueTreeState;
    explicit FadedEditor (FadedProcessor& p) : AudioProcessorEditor (p), proc (p)
    {
        art = juce::ImageCache::getFromMemory (BinaryData::faded_logic_png, BinaryData::faded_logic_pngSize);
        look.setColour (juce::Slider::rotarySliderFillColourId, fAccent);
        look.setColour (juce::Slider::rotarySliderOutlineColourId, juce::Colour (0xff162a4a));
        look.setColour (juce::Slider::thumbColourId, fText);
        look.setColour (juce::Slider::textBoxTextColourId, fText);
        look.setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
        look.setColour (juce::ComboBox::backgroundColourId, juce::Colour (0xff121e36));
        look.setColour (juce::ComboBox::outlineColourId, fEdge);
        look.setColour (juce::ComboBox::textColourId, fText);
        look.setColour (juce::ComboBox::arrowColourId, fAccent2);
        look.setColour (juce::PopupMenu::backgroundColourId, juce::Colour (0xff121e36));
        look.setColour (juce::PopupMenu::highlightedBackgroundColourId, fAccent);
        look.setColour (juce::PopupMenu::highlightedTextColourId, juce::Colours::black);
        setLookAndFeel (&look);

        combo ("key", "KEY", fKeys); combo ("scale", "SCALE", fScales()); combo ("harmony", "HARMONY", fHarm);
        knob ("speed", "SPEED"); knob ("tune_mix", "TUNE"); knob ("harmony_level", "HARM LVL");
        knob ("doubler", "DOUBLER"); knob ("width", "WIDTH"); knob ("mix", "MIX");

        detLabel.setFont (juce::FontOptions (20.f, juce::Font::bold)); detLabel.setColour (juce::Label::textColourId, fAccent2);
        addAndMakeVisible (detLabel);
        titleLabel.setText ("FADED LOGIC", juce::dontSendNotification);
        titleLabel.setFont (juce::FontOptions (22.f, juce::Font::bold)); titleLabel.setColour (juce::Label::textColourId, fText);
        addAndMakeVisible (titleLabel);
        tagLabel.setText ("Snap it to key. Stack a harmony. Thicken it up.", juce::dontSendNotification);
        tagLabel.setFont (juce::FontOptions (12.f, juce::Font::italic)); tagLabel.setColour (juce::Label::textColourId, fAccent2);
        tagLabel.setJustificationType (juce::Justification::centredRight);
        addAndMakeVisible (tagLabel);

        setSize (560, 480);
        startTimerHz (15);
    }
    ~FadedEditor() override { stopTimer(); setLookAndFeel (nullptr); }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (fBg);
        // soft blue halo behind the cover art: two offset passes at low opacity
        g.setOpacity (0.22f);
        g.drawImage (art, juce::Rectangle<float> (6.f, 4.f, 126.f, 126.f), juce::RectanglePlacement::centred);
        g.drawImage (art, juce::Rectangle<float> (10.f, 8.f, 118.f, 118.f), juce::RectanglePlacement::centred);
        g.setOpacity (1.f);
        g.drawImage (art, juce::Rectangle<float> (14.f, 12.f, 110.f, 110.f), juce::RectanglePlacement::centred);
        g.setColour (fAccent); g.fillRect (12, 124, getWidth() - 24, 2);
        g.setColour (fPanel); g.fillRoundedRectangle (juce::Rectangle<float> (12.f, 132.f, 536.f, 336.f), 8.f);
        g.setColour (fEdge); g.drawRoundedRectangle (juce::Rectangle<float> (12.f, 132.f, 536.f, 336.f), 8.f, 1.f);
        g.setColour (fAccent); g.fillRect (13, 133, 534, 3);
        paintPitchGraph (g, graphArea());
    }

    void resized() override
    {
        titleLabel.setBounds (138, 26, 400, 30);
        tagLabel.setBounds (300, 36, 246, 20);
        detLabel.setBounds (138, 60, 400, 30);
        placeCombo ("key", 26, 150, 80); placeCombo ("scale", 116, 150, 170); placeCombo ("harmony", 296, 150, 120);
        detLabel.setBounds (138, 62, 400, 22);
        const char* row1[4] = { "speed", "tune_mix", "harmony_level", "doubler" };
        const char* row2[2] = { "width", "mix" };
        for (int i = 0; i < 4; ++i) placeKnob (row1[i], 26 + i * 130, 198);
        for (int i = 0; i < 2; ++i) placeKnob (row2[i], 26 + i * 130, 330);
    }

private:
    void timerCallback() override
    {
        const float hz = proc.detHz.load();
        hist[(size_t) histPos] = (hz > 60.f && hz < 1200.f) ? (float) fl::hzToMidi (hz) : std::numeric_limits<float>::quiet_NaN();
        histPos = (histPos + 1) % histLen;
        repaint (graphArea());

        if (hz > 60.f && hz < 1200.f)
        {
            const double m = fl::hzToMidi (hz); const int nn = (int) std::round (m);
            detLabel.setText ("In: " + juce::String (gl::noteNames[((nn % 12) + 12) % 12]) + juce::String (nn / 12 - 1) + "  " + juce::String (hz, 1) + " Hz",
                              juce::dontSendNotification);
        }
        else detLabel.setText ("In: no pitch", juce::dontSendNotification);
    }
    void combo (const char* id, const char* name, const juce::StringArray& items)
    {
        auto c = std::make_unique<Combo>();
        c->c.addItemList (items, 1); addAndMakeVisible (c->c);
        c->l.setText (name, juce::dontSendNotification); c->l.setFont (juce::FontOptions (11.f, juce::Font::bold)); addAndMakeVisible (c->l);
        c->a = std::make_unique<APVTS::ComboBoxAttachment> (proc.state, id, c->c);
        combos[id] = std::move (c);
    }
    void knob (const char* id, const char* name)
    {
        auto k = std::make_unique<Knob>();
        k->s.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
        k->s.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 62, 16);
        k->l.setText (name, juce::dontSendNotification); k->l.setJustificationType (juce::Justification::centred);
        k->l.setFont (juce::FontOptions (11.f, juce::Font::bold));
        addAndMakeVisible (k->s); addAndMakeVisible (k->l);
        k->a = std::make_unique<APVTS::SliderAttachment> (proc.state, id, k->s);
        knobs[id] = std::move (k);
    }
    void placeCombo (const char* id, int x, int y, int w)
    {
        auto& c = *combos[id];
        c.l.setBounds (x, y, w, 13); c.c.setBounds (x, y + 15, w, 26);
    }
    void placeKnob (const char* id, int x, int y)
    {
        auto& k = *knobs[id];
        k.l.setBounds (x, y, 110, 13); k.s.setBounds (x + 14, y + 14, 110, 96);
    }

    struct Combo { juce::ComboBox c; juce::Label l; std::unique_ptr<APVTS::ComboBoxAttachment> a; };
    struct Knob { juce::Slider s; juce::Label l; std::unique_ptr<APVTS::SliderAttachment> a; };

    FadedProcessor& proc;
    juce::Image art;
    juce::LookAndFeel_V4 look;
    std::map<juce::String, std::unique_ptr<Combo>> combos;
    std::map<juce::String, std::unique_ptr<Knob>> knobs;
    juce::Label detLabel, titleLabel, tagLabel;
    static constexpr int histLen = 120;             // 8 s at 15 Hz
    std::array<float, histLen> hist = [] { std::array<float, histLen> h {}; h.fill (std::numeric_limits<float>::quiet_NaN()); return h; }();  // MIDI note in, NaN when unvoiced
    int histPos = 0;
    static constexpr float gLo = 48.f, gHi = 84.f;  // graph range in MIDI notes

    juce::Rectangle<int> graphArea() const { return { 296, 344, 244, 108 }; }

    float yFor (float midi, juce::Rectangle<int> r) const
    {
        const float t = juce::jlimit (0.f, 1.f, (midi - gLo) / (gHi - gLo));
        return r.getBottom() - 4.f - t * (r.getHeight() - 8.f);
    }

    void paintPitchGraph (juce::Graphics& g, juce::Rectangle<int> r)
    {
        g.setColour (fBg); g.fillRoundedRectangle (r.toFloat(), 6.f);
        g.setColour (fEdge); g.drawRoundedRectangle (r.toFloat(), 6.f, 1.f);

        // faint grid every octave (C notes)
        g.setColour (fEdge.withAlpha (0.6f));
        for (int n = 48; n <= 84; n += 12) g.drawHorizontalLine ((int) yFor ((float) n, r), (float) r.getX(), (float) r.getRight());

        const int key = combos["key"]->c.getSelectedItemIndex();
        const int sc  = combos["scale"]->c.getSelectedItemIndex();
        juce::Path input, target;
        bool inInput = false, inTarget = false;
        const float dx = (float) r.getWidth() / (float) (histLen - 1);

        for (int i = 0; i < histLen; ++i)
        {
            const float m = hist[(size_t) ((histPos + i) % histLen)];
            const float x = r.getX() + i * dx;
            if (std::isnan (m)) { inInput = inTarget = false; continue; }

            const float y  = yFor (m, r);
            const float yT = yFor ((float) fl::snapToScale (m, key, sc), r);
            if (! inInput) { input.startNewSubPath (x, y); inInput = true; } else input.lineTo (x, y);
            if (! inTarget) { target.startNewSubPath (x, yT); inTarget = true; } else target.lineTo (x, yT);
        }

        g.setColour (fText.withAlpha (0.45f)); g.strokePath (input, juce::PathStrokeType (1.5f));
        g.setColour (fAccent);                 g.strokePath (target, juce::PathStrokeType (2.5f));
    }

};

juce::AudioProcessorEditor* FadedProcessor::createEditor() { return new FadedEditor (*this); }

#ifndef FL_TEST
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new FadedProcessor(); }
#endif
