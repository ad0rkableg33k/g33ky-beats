#pragma once
// Ca$per Logic window: obsidian panels, ice-cyan arc knobs, header controls, scope / keys bottom bar.
#include <juce_audio_utils/juce_audio_utils.h>
#include <BinaryData.h>
#include <array>
#include <atomic>
#include <cmath>
#include <memory>
#include <vector>
#include "CasperParameters.h"
#include "CasperDSP.h"
#include "CasperPresets.h"

namespace casper::ui
{
    inline const juce::Colour obsidian  { 0xff0b0d10 };
    inline const juce::Colour panel     { 0xff14181e };
    inline const juce::Colour panelEdge { 0xff232a33 };
    inline const juce::Colour ice       { 0xff7df9ff };   // #7DF9FF
    inline const juce::Colour iceDim    { 0xff1d6670 };
    inline const juce::Colour text      { 0xffe8fbff };
    inline const juce::Colour textDim   { 0xff7d939a };
}

class CasperLookAndFeel : public juce::LookAndFeel_V4
{
public:
    CasperLookAndFeel()
    {
        using namespace casper::ui;
        setColour (juce::ComboBox::backgroundColourId, panel);
        setColour (juce::ComboBox::textColourId, text);
        setColour (juce::ComboBox::outlineColourId, iceDim);
        setColour (juce::ComboBox::arrowColourId, ice);
        setColour (juce::PopupMenu::backgroundColourId, panel);
        setColour (juce::PopupMenu::textColourId, text);
        setColour (juce::PopupMenu::highlightedBackgroundColourId, iceDim);
        setColour (juce::PopupMenu::highlightedTextColourId, text);
        setColour (juce::Slider::textBoxTextColourId, text);
        setColour (juce::Slider::textBoxBackgroundColourId, obsidian);
        setColour (juce::Slider::textBoxOutlineColourId, panelEdge);
        setColour (juce::Label::textColourId, text);
    }

    void drawRotarySlider (juce::Graphics& g, int x, int y, int w, int h, float pos,
                           float startAngle, float endAngle, juce::Slider&) override
    {
        using namespace casper::ui;
        const auto bounds = juce::Rectangle<float> ((float) x, (float) y, (float) w, (float) h).reduced (6.f);
        const float r = juce::jmin (bounds.getWidth(), bounds.getHeight()) * 0.5f;
        const auto c = bounds.getCentre();
        const float angle = startAngle + pos * (endAngle - startAngle);
        const auto stroke = juce::PathStrokeType (3.f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded);

        juce::Path track;
        track.addCentredArc (c.x, c.y, r, r, 0.f, startAngle, endAngle, true);
        g.setColour (panelEdge);
        g.strokePath (track, stroke);

        juce::Path value;
        value.addCentredArc (c.x, c.y, r, r, 0.f, startAngle, angle, true);
        g.setColour (ice.withAlpha (0.25f));
        g.strokePath (value, juce::PathStrokeType (8.f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        g.setColour (ice);
        g.strokePath (value, stroke);

        // JUCE angles: 0 = 12 o'clock, clockwise
        const juce::Point<float> tip (c.x + std::sin (angle) * r * 0.7f, c.y - std::cos (angle) * r * 0.7f);
        g.setColour (text);
        g.fillEllipse (juce::Rectangle<float> (4.f, 4.f).withCentre (tip));
    }

    void drawComboBox (juce::Graphics& g, int w, int h, bool, int, int, int, int, juce::ComboBox& box) override
    {
        using namespace casper::ui;
        auto b = juce::Rectangle<float> (0.f, 0.f, (float) w, (float) h).reduced (0.5f);
        g.setColour (panel);
        g.fillRoundedRectangle (b, 4.f);
        g.setColour (box.hasKeyboardFocus (false) ? ice : iceDim);
        g.drawRoundedRectangle (b, 4.f, 1.f);
        juce::Path arrow;
        arrow.addTriangle (w - 16.f, h * 0.42f, w - 6.f, h * 0.42f, w - 11.f, h * 0.62f);
        g.setColour (ice);
        g.fillPath (arrow);
    }

    void drawButtonBackground (juce::Graphics& g, juce::Button& b, const juce::Colour&, bool over, bool down) override
    {
        using namespace casper::ui;
        auto r = b.getLocalBounds().toFloat().reduced (0.5f);
        const bool on = b.getToggleState();
        g.setColour (down ? iceDim : (on ? iceDim.withAlpha (0.6f) : panel));
        g.fillRoundedRectangle (r, 5.f);
        g.setColour (over || on ? ice : iceDim);
        g.drawRoundedRectangle (r, 5.f, 1.f);
    }

    void drawButtonText (juce::Graphics& g, juce::TextButton& b, bool, bool) override
    {
        g.setColour (b.isEnabled() ? casper::ui::text : casper::ui::textDim);
        g.setFont (juce::FontOptions (13.f, juce::Font::bold));
        g.drawFittedText (b.getButtonText(), b.getLocalBounds(), juce::Justification::centred, 1);
    }

    void drawToggleButton (juce::Graphics& g, juce::ToggleButton& b, bool over, bool down) override
    {
        using namespace casper::ui;
        auto box = juce::Rectangle<float> (12.f, 12.f).withCentre ({ 8.f, b.getHeight() * 0.5f });
        g.setColour (panel);
        g.fillRoundedRectangle (box, 3.f);
        g.setColour (b.getToggleState() ? ice : iceDim);
        g.drawRoundedRectangle (box, 3.f, 1.5f);
        if (b.getToggleState())
        {
            g.setColour (ice);
            g.fillRoundedRectangle (box.reduced (3.f), 2.f);
        }
        g.setColour (over || down ? ice : text);
        g.setFont (juce::FontOptions (12.f));
        g.drawText (b.getButtonText(), juce::Rectangle<float> (20.f, 0.f, (float) b.getWidth() - 20.f, (float) b.getHeight()),
                    juce::Justification::centredLeft);
    }
};

// Scope: the last 512 samples of the left channel, drawn in ice cyan.
class CasperScope : public juce::Component
{
public:
    CasperScope (const std::array<float, 2048>& r, const std::atomic<int>& w) : ring (r), write (w) {}

    void paint (juce::Graphics& g) override
    {
        using namespace casper::ui;
        g.fillAll (obsidian);
        g.setColour (panelEdge);
        g.drawHorizontalLine (getHeight() / 2, 0.f, (float) getWidth());

        const int n = (int) ring.size();
        const int end = write.load (std::memory_order_acquire);
        const int show = 512;
        const int w = juce::jmax (1, getWidth());
        juce::Path p;
        for (int i = 0; i < w; ++i)
        {
            const int idx = (((end - show + (i * show) / w) % n) + n) % n;
            const float y = getHeight() * 0.5f - ring[(size_t) idx] * getHeight() * 0.45f;
            if (i == 0) p.startNewSubPath ((float) i, y); else p.lineTo ((float) i, y);
        }
        g.setColour (ice.withAlpha (0.25f));
        g.strokePath (p, juce::PathStrokeType (4.f));
        g.setColour (ice);
        g.strokePath (p, juce::PathStrokeType (1.5f));
    }

private:
    const std::array<float, 2048>& ring;
    const std::atomic<int>& write;
};

class CasperEditor : public juce::AudioProcessorEditor,
                     private juce::Timer
{
public:
    CasperEditor (juce::AudioProcessor& proc, juce::AudioProcessorValueTreeState& state,
                  juce::MidiKeyboardState& keys, const std::array<float, 2048>& ring,
                  const std::atomic<int>& writeIdx)
        : AudioProcessorEditor (proc),
          apvts (state),
          keyboard (keys, juce::MidiKeyboardComponent::horizontalKeyboard),
          scope (ring, writeIdx)
    {
        setLookAndFeel (&laf);
        setResizable (false, false);
        using namespace casper::ids;
        using namespace casper::ui;

        // --- header ---
        addCombo (presetBox, presetNameList(), preset);
        addCombo (keyBox, { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" }, key);
        addCombo (scaleBox, scaleNameList(), scale);
        addToggle (scaleLockBtn, "Scale Lock", scaleLock);
        addToggle (legatoBtn, "Legato", legato);
        haunt = &addKnob (glide, "HAUNT", "ms");
        bpmKnob = &addKnob (fallbackBpm, "BPM", "bpm");   // editable: double-click the box and type

        summon.setButtonText ("SUMMON");
        summon.onClick = [this] { summonRandomise(); };
        addAndMakeVisible (summon);

        dragMidi.setButtonText ("DRAG MIDI");
        dragMidi.setEnabled (false);   // placeholder until the drag export is built
        addAndMakeVisible (dragMidi);

        // --- module knobs, in panel order ---
        mod[0] = { &addKnob (morph, "Morph"), &addKnob (ecto, "Ecto"), &addKnob (ectoRatio, "Ecto Ratio"),
                   &addKnob (punch, "Punch", "st"), &addKnob (punchDecay, "Punch Decay", "ms"), &addKnob (click, "Click") };
        mod[1] = { &addKnob (wideGhost, "Wide Ghost"), &addKnob (polDrive, "Drive"),
                   &addKnob (cutoff, "Cutoff", "Hz"), &addKnob (res, "Resonance") };
        mod[2] = { &addKnob (wobbleCutoff, "To Cutoff"), &addKnob (wobbleDrive, "To Drive") };
        mod[3] = { &addKnob (attack, "Attack", "ms"), &addKnob (hold, "Hold", "ms"), &addKnob (decay, "Decay", "ms"),
                   &addKnob (sustain, "Sustain"), &addKnob (release, "Release", "ms") };
        mod[4] = { &addKnob (possessDepth, "Depth"), &addKnob (possessRel, "Release", "ms"),
                   &addKnob (drive, "Soft Clip"), &addKnob (outGain, "Output", "dB") };

        addCombo (polModeBox, { "Tube", "Hard Clip", "Wavefold", "Bitcrush", "Formant/Comb" }, polMode);
        addCombo (wobbleDivBox, { "1/1", "1/2", "1/4", "1/8", "1/16", "1/8T", "1/16T" }, wobbleDiv);
        addCombo (wobbleShapeBox, { "Sine", "Saw Down", "Triangle", "Random Step" }, wobbleShape);
        addCombo (possessBox, { "Off", "External", "Internal 1/4" }, possessMode);

        // --- bottom bar ---
        addAndMakeVisible (scope);
        addAndMakeVisible (keyboard);
        keyboard.setAvailableRange (36, 84);
        keyboard.setLowestVisibleKey (36);
        keyboard.setColour (juce::MidiKeyboardComponent::whiteNoteColourId, text);
        keyboard.setColour (juce::MidiKeyboardComponent::blackNoteColourId, obsidian);
        keyboard.setColour (juce::MidiKeyboardComponent::keySeparatorLineColourId, panelEdge);
        keyboard.setColour (juce::MidiKeyboardComponent::mouseOverKeyOverlayColourId, ice.withAlpha (0.3f));
        keyboard.setColour (juce::MidiKeyboardComponent::keyDownOverlayColourId, ice);

        for (auto* b : { &tabScope, &tabKeys, &tabSeq })
        {
            b->setClickingTogglesState (false);
            addAndMakeVisible (*b);
        }
        tabScope.setButtonText ("SCOPE");
        tabKeys.setButtonText ("KEYS");
        tabSeq.setButtonText ("SEQ");
        tabScope.onClick = [this] { showTab (0); };
        tabKeys.onClick  = [this] { showTab (1); };
        tabSeq.onClick   = [this] { showTab (2); };

        // --- sequencer: 16 steps of pitch, gate and slide, plus transport ---
        runBtn.setButtonText ("RUN");
        runBtn.setClickingTogglesState (true);
        addAndMakeVisible (runBtn);
        buttonAtt.push_back (std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (apvts, seqRun, runBtn));

        rateBox.addItem ("1/8", 1);
        rateBox.addItem ("1/16", 2);
        rateBox.addItem ("1/32", 3);
        addAndMakeVisible (rateBox);
        comboAtt.push_back (std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (apvts, seqRate, rateBox));

        for (int i = 0; i < 16; ++i)
        {
            auto s = std::make_unique<SeqStep>();
            s->num.setText (juce::String (i + 1), juce::dontSendNotification);
            s->num.setJustificationType (juce::Justification::centred);
            s->num.setFont (juce::FontOptions (10.f, juce::Font::bold));
            s->num.setColour (juce::Label::textColourId, textDim);
            s->note.setSliderStyle (juce::Slider::LinearVertical);
            s->note.setRange (-12.0, 12.0, 1.0);
            s->note.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 44, 14);
            s->gate.setButtonText ("G");
            s->gate.setClickingTogglesState (true);
            s->slide.setButtonText ("S");
            s->slide.setClickingTogglesState (true);
            addAndMakeVisible (s->num);
            addAndMakeVisible (s->note);
            addAndMakeVisible (s->gate);
            addAndMakeVisible (s->slide);
            s->pitchAtt = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (apvts, seqPitchId (i), s->note);
            s->gateAtt  = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (apvts, seqGateId (i), s->gate);
            s->slideAtt = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (apvts, seqSlideId (i), s->slide);
            steps.push_back (std::move (s));
        }
        showTab (0);

        // size last: setSize runs resized(), which needs every control above to exist
        setSize (820, 700);
        startTimerHz (30);
    }

    ~CasperEditor() override
    {
        stopTimer();
        setLookAndFeel (nullptr);
    }

    void paint (juce::Graphics& g) override
    {
        using namespace casper::ui;
        g.fillAll (obsidian);

        g.setColour (panel);
        g.fillRect (0, 0, getWidth(), headerH);
        g.setColour (panelEdge);
        g.drawHorizontalLine (headerH, 0.f, (float) getWidth());

        for (size_t i = 0; i < moduleRects.size(); ++i)
        {
            const auto r = moduleRects[i].toFloat();
            g.setColour (panel);
            g.fillRoundedRectangle (r, 8.f);
            g.setColour (panelEdge);
            g.drawRoundedRectangle (r, 8.f, 1.f);
            g.setColour (ice);
            g.setFont (juce::FontOptions (11.f, juce::Font::bold));
            g.drawText (moduleTitles[(int) i], moduleRects[i].withHeight (22).reduced (8, 0),
                        juce::Justification::centredLeft);
        }

        if (logo.isValid())
            g.drawImageWithin (logo, 10, 8, 150, 116, juce::RectanglePlacement::centred);

        g.setColour (panelEdge);
        g.drawHorizontalLine (bottomY - 1, 0.f, (float) getWidth());
    }

    void resized() override
    {
        // header
        presetBox.setBounds (176, 12, 180, 26);
        keyBox.setBounds (366, 12, 64, 26);
        scaleBox.setBounds (440, 12, 160, 26);
        scaleLockBtn.setBounds (176, 52, 120, 22);
        legatoBtn.setBounds (306, 52, 100, 22);
        summon.setBounds (176, 86, 110, 30);
        dragMidi.setBounds (296, 86, 110, 30);
        haunt->label.setBounds (620, 6, 80, 14);
        haunt->slider.setBounds (620, 20, 80, 100);
        bpmKnob->label.setBounds (720, 6, 80, 14);
        bpmKnob->slider.setBounds (720, 20, 80, 100);

        // module panels, five columns
        const int top = headerH + 10;
        const int colW = 156, gap = 6, left = 8;
        const int panelH = 330;
        for (int c = 0; c < 5; ++c)
            moduleRects[(size_t) c] = juce::Rectangle<int> (left + c * (colW + gap), top, colW, panelH);

        layoutGrid (moduleRects[0].withTrimmedTop (26), mod[0], 2);
        {
            auto r = moduleRects[2].withTrimmedTop (26);
            polModeBox.setBounds (juce::Rectangle<int> (r.getX() + 6, r.getY(), r.getWidth() - 12, 26));
            wobbleDivBox.setBounds (juce::Rectangle<int> (r.getX() + 6, r.getY() + 34, r.getWidth() - 12, 26));
            wobbleShapeBox.setBounds (juce::Rectangle<int> (r.getX() + 6, r.getY() + 68, r.getWidth() - 12, 26));
            layoutGrid (r.withTrimmedTop (104), mod[2], 2);
        }
        layoutGrid (moduleRects[3].withTrimmedTop (26), mod[3], 2);
        {
            auto r = moduleRects[4].withTrimmedTop (26);
            possessBox.setBounds (juce::Rectangle<int> (r.getX() + 6, r.getY(), r.getWidth() - 12, 26));
            layoutGrid (r.withTrimmedTop (34), mod[4], 2);
        }

        // module-two combo sits above its knobs
        polModeBox.setBounds (moduleRects[1].getX() + 6, moduleRects[1].getY() + 26, moduleRects[1].getWidth() - 12, 26);
        {
            auto r = moduleRects[1].withTrimmedTop (60);
            layoutGrid (r, mod[1], 2);
        }

        // bottom bar
        bottomY = top + panelH + 12;
        const int barH = getHeight() - bottomY - 10;
        tabScope.setBounds (8, bottomY, 70, 24);
        tabKeys.setBounds (84, bottomY, 70, 24);
        tabSeq.setBounds (160, bottomY, 70, 24);
        runBtn.setBounds (250, bottomY, 70, 24);
        rateBox.setBounds (328, bottomY, 110, 24);

        auto body = juce::Rectangle<int> (8, bottomY + 30, getWidth() - 16, barH - 30);
        scope.setBounds (body);
        keyboard.setBounds (body);

        // sequencer: one column per step, number on top, pitch slider, then G (gate) and S (slide)
        const int stepW = body.getWidth() / 16;
        for (int i = 0; i < (int) steps.size(); ++i)
        {
            auto c = juce::Rectangle<int> (body.getX() + i * stepW, body.getY(), stepW, body.getHeight());
            auto& s = *steps[(size_t) i];
            s.num.setBounds (c.removeFromTop (14));
            s.slide.setBounds (c.removeFromBottom (20).reduced (3, 0));
            s.gate.setBounds (c.removeFromBottom (20).reduced (3, 0));
            s.note.setBounds (c.reduced (4, 0));
        }
    }

private:
    // one knob = slider + caption; owned by the editor
    struct Knob
    {
        juce::Slider slider;
        juce::Label label;
        std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> att;
    };

    juce::AudioProcessorValueTreeState& apvts;
    CasperLookAndFeel laf;
    juce::MidiKeyboardComponent keyboard;
    CasperScope scope;

    static constexpr int headerH = 128;
    int bottomY = 0;
    std::array<juce::Rectangle<int>, 5> moduleRects {};
    const juce::StringArray moduleTitles { "OSCILLATOR & PUNCH", "POLTERGEIST", "WRAITH", "AMP", "POSSESS & OUT" };
    juce::Image logo = juce::ImageCache::getFromMemory (BinaryData::casper_logo_png, BinaryData::casper_logo_pngSize);

    juce::ComboBox presetBox, keyBox, scaleBox, polModeBox, wobbleDivBox, wobbleShapeBox, possessBox;
    juce::ToggleButton scaleLockBtn, legatoBtn;
    juce::TextButton summon, dragMidi, tabScope, tabKeys, tabSeq;

    struct SeqStep
    {
        juce::Label num;
        juce::Slider note;
        juce::TextButton gate, slide;
        std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> pitchAtt;
        std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> gateAtt, slideAtt;
    };
    std::vector<std::unique_ptr<SeqStep>> steps;
    juce::TextButton runBtn;
    juce::ComboBox rateBox;

    std::vector<std::unique_ptr<Knob>> knobs;
    std::array<std::vector<Knob*>, 5> mod;
    Knob* haunt = nullptr;
    Knob* bpmKnob = nullptr;
    std::vector<std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment>> comboAtt;
    std::vector<std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment>> buttonAtt;

    static juce::StringArray presetNameList()
    {
        juce::StringArray a;
        for (auto& p : casper::presetNames()) a.add (p.name);
        return a;
    }

    static juce::StringArray scaleNameList()
    {
        juce::StringArray a;
        for (auto& s : casper::scaleTable()) a.add (s.name);
        return a;
    }

    Knob& addKnob (const char* paramId, const juce::String& text, const juce::String& suffix = {})
    {
        auto k = std::make_unique<Knob>();
        k->slider.setSliderStyle (juce::Slider::RotaryVerticalDrag);
        k->slider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 60, 16);
        k->label.setText (text, juce::dontSendNotification);
        k->label.setFont (juce::FontOptions (10.f, juce::Font::bold));
        k->label.setColour (juce::Label::textColourId, casper::ui::textDim);
        k->label.setJustificationType (juce::Justification::centred);
        addAndMakeVisible (k->slider);
        addAndMakeVisible (k->label);
        k->att = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (apvts, paramId, k->slider);
        // set after the attachment: the attachment installs its own text function
        // Hz and ms read better as whole numbers; everything else gets two decimals
        const int decimals = (suffix == "Hz" || suffix == "ms" || suffix == "bpm") ? 0 : 2;
        k->slider.textFromValueFunction = [decimals, suffix] (double v)
        {
            return juce::String (v, decimals) + (suffix.isNotEmpty() ? " " + suffix : juce::String());
        };
        k->slider.updateText();   // redraw the readout with the new formatter
        knobs.push_back (std::move (k));
        return *knobs.back();
    }

    void addCombo (juce::ComboBox& box, const juce::StringArray& items, const char* id)
    {
        for (int i = 0; i < items.size(); ++i) box.addItem (items[i], i + 1);
        addAndMakeVisible (box);
        comboAtt.push_back (std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (apvts, id, box));
    }

    void addToggle (juce::ToggleButton& b, const juce::String& label, const char* id)
    {
        b.setButtonText (label);
        addAndMakeVisible (b);
        buttonAtt.push_back (std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (apvts, id, b));
    }

    // knobs in a grid, label on top, slider with value box below
    static void layoutGrid (juce::Rectangle<int> area, const std::vector<Knob*>& ks, int cols)
    {
        const int rows = ((int) ks.size() + cols - 1) / cols;
        const int cellW = area.getWidth() / cols;
        const int cellH = juce::jmin (112, area.getHeight() / juce::jmax (1, rows));
        for (size_t i = 0; i < ks.size(); ++i)
        {
            const int r = (int) i / cols, c = (int) i % cols;
            auto cell = juce::Rectangle<int> (area.getX() + c * cellW, area.getY() + r * cellH, cellW, cellH);
            ks[i]->label.setBounds (cell.removeFromTop (14));
            ks[i]->slider.setBounds (cell.reduced (2, 0));
        }
    }

    void showTab (int idx)
    {
        scope.setVisible (idx == 0);
        keyboard.setVisible (idx == 1);
        runBtn.setVisible (idx == 2);
        rateBox.setVisible (idx == 2);
        for (auto& s : steps)
        {
            s->num.setVisible (idx == 2);
            s->note.setVisible (idx == 2);
            s->gate.setVisible (idx == 2);
            s->slide.setVisible (idx == 2);
        }
        tabScope.setToggleState (idx == 0, juce::dontSendNotification);
        tabKeys.setToggleState (idx == 1, juce::dontSendNotification);
        tabSeq.setToggleState (idx == 2, juce::dontSendNotification);
    }

    // SUMMON: random sound inside musical limits. Sub is untouched (crossover is fixed at 120 Hz).
    void summonRandomise()
    {
        juce::Random rng;
        auto f = [&] (float lo, float hi) { return lo + rng.nextFloat() * (hi - lo); };
        casper::Params p = casper::readParams (apvts, 120.0);
        p.morph = f (0.f, 1.f);
        p.ecto = f (0.f, 0.5f);
        p.ectoRatio = f (1.5f, 4.f);
        p.click = f (0.f, 0.4f);
        p.polMode = rng.nextInt (5);
        p.polDrive = f (0.f, 0.6f);
        p.cutoffHz = (float) std::exp (f ((float) std::log (400.0), (float) std::log (8000.0)));
        p.res = f (0.f, 0.6f);
        p.wobbleDiv = rng.nextInt (5) + 1;          // 1/2 .. 1/16T
        p.wobbleShape = rng.nextInt (4);
        p.wobbleToCutoff = f (0.f, 0.8f);
        p.wobbleToDrive = f (0.f, 0.4f);
        p.drive = f (0.f, 0.4f);
        casper::writeSoundParams (apvts, p);
    }

    void timerCallback() override { scope.repaint(); }
};
