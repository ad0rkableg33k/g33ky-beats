#pragma once
// JUCE parameter tree for Ca$per Logic. The DSP only ever sees casper::Params.
#include <juce_audio_processors/juce_audio_processors.h>
#include "CasperDSP.h"
#include "CasperPresets.h"

namespace casper::ids
{
    // header and voice
    inline constexpr const char* key          = "key";
    inline constexpr const char* scale        = "scale";
    inline constexpr const char* scaleLock    = "scalelock";
    inline constexpr const char* glide        = "haunt";
    inline constexpr const char* legato       = "legato";
    inline constexpr const char* preset       = "vibe";
    // module 1
    inline constexpr const char* morph        = "morph";
    inline constexpr const char* ecto         = "ecto";
    inline constexpr const char* ectoRatio    = "ectoratio";
    inline constexpr const char* punch        = "punch";
    inline constexpr const char* punchDecay   = "punchdecay";
    inline constexpr const char* click        = "click";
    // module 2
    inline constexpr const char* wideGhost    = "wideghost";
    inline constexpr const char* polMode      = "polmode";
    inline constexpr const char* polDrive     = "poldrive";
    inline constexpr const char* cutoff       = "cutoff";
    inline constexpr const char* res          = "res";
    // module 3
    inline constexpr const char* wobbleDiv    = "wobblediv";
    inline constexpr const char* wobbleShape  = "wobbleshape";
    inline constexpr const char* wobbleCutoff = "wobblecutoff";
    inline constexpr const char* wobbleDrive  = "wobbledrive";
    // module 4
    inline constexpr const char* attack       = "attack";
    inline constexpr const char* hold         = "hold";
    inline constexpr const char* decay        = "decay";
    inline constexpr const char* sustain      = "sustain";
    inline constexpr const char* release      = "release";
    inline constexpr const char* possessMode  = "possessmode";
    inline constexpr const char* possessDepth = "possessdepth";
    inline constexpr const char* possessRel   = "possessrelease";
    inline constexpr const char* drive        = "drive";
    inline constexpr const char* outGain      = "outgain";
    // sequencer
    inline constexpr const char* fallbackBpm  = "fallbackbpm";   // used when the host is not playing
    inline constexpr const char* seqRun       = "seqrun";
    inline constexpr const char* seqRate      = "seqrate";
    inline juce::String seqPitchId (int i) { return "seqpitch" + juce::String (i + 1); }
    inline juce::String seqGateId  (int i) { return "seqgate"  + juce::String (i + 1); }
    inline juce::String seqSlideId (int i) { return "seqslide" + juce::String (i + 1); }
}

namespace casper
{

inline juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout()
{
    using namespace ids;
    using Range = juce::NormalisableRange<float>;
    std::vector<std::unique_ptr<juce::RangedAudioParameter>> p;

    const juce::StringArray notes { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
    juce::StringArray scales; for (auto& s : scaleTable()) scales.add (s.name);
    juce::StringArray presets; for (auto& s : presetNames()) presets.add (s.name);

    p.push_back (std::make_unique<juce::AudioParameterChoice> (juce::ParameterID { key, 1 }, "Key", notes, 9));
    p.push_back (std::make_unique<juce::AudioParameterChoice> (juce::ParameterID { scale, 1 }, "Scale", scales, 0));
    p.push_back (std::make_unique<juce::AudioParameterBool>   (juce::ParameterID { scaleLock, 1 }, "Scale Lock", false));
    p.push_back (std::make_unique<juce::AudioParameterFloat>  (juce::ParameterID { glide, 1 }, "HAUNT", Range (0.f, 500.f, 1.f), 0.f));
    p.push_back (std::make_unique<juce::AudioParameterBool>   (juce::ParameterID { legato, 1 }, "Legato", false));
    // Vibe changes other parameters, so it must be a meta parameter (AU validation needs this)
    p.push_back (std::make_unique<juce::AudioParameterChoice> (juce::ParameterID { preset, 1 }, "Vibe", presets, 0,
                                                               juce::AudioParameterChoiceAttributes().withMeta (true)));

    p.push_back (std::make_unique<juce::AudioParameterFloat> (juce::ParameterID { morph, 1 }, "Wave Morph", Range (0.f, 1.f), 0.f));
    p.push_back (std::make_unique<juce::AudioParameterFloat> (juce::ParameterID { ecto, 1 }, "Ectoplasm", Range (0.f, 1.f), 0.f));
    p.push_back (std::make_unique<juce::AudioParameterFloat> (juce::ParameterID { ectoRatio, 1 }, "Ecto Ratio", Range (0.5f, 8.f), 2.f));
    p.push_back (std::make_unique<juce::AudioParameterFloat> (juce::ParameterID { punch, 1 }, "Punch", Range (0.f, 24.f), 0.f));
    p.push_back (std::make_unique<juce::AudioParameterFloat> (juce::ParameterID { punchDecay, 1 }, "Punch Decay", Range (5.f, 150.f, 0.f, 0.5f), 40.f));
    p.push_back (std::make_unique<juce::AudioParameterFloat> (juce::ParameterID { click, 1 }, "Click", Range (0.f, 1.f), 0.f));

    p.push_back (std::make_unique<juce::AudioParameterFloat>  (juce::ParameterID { wideGhost, 1 }, "Wide Ghost", Range (0.f, 1.f), 0.f));
    p.push_back (std::make_unique<juce::AudioParameterChoice> (juce::ParameterID { polMode, 1 }, "Poltergeist Mode",
                                                               juce::StringArray { "Tube", "Hard Clip", "Wavefold", "Bitcrush", "Formant/Comb" }, 0));
    p.push_back (std::make_unique<juce::AudioParameterFloat>  (juce::ParameterID { polDrive, 1 }, "Poltergeist Drive", Range (0.f, 1.f), 0.f));
    p.push_back (std::make_unique<juce::AudioParameterFloat>  (juce::ParameterID { cutoff, 1 }, "Cutoff", Range (20.f, 20000.f, 0.f, 0.25f), 18000.f));
    p.push_back (std::make_unique<juce::AudioParameterFloat>  (juce::ParameterID { res, 1 }, "Resonance", Range (0.f, 1.f), 0.f));

    p.push_back (std::make_unique<juce::AudioParameterChoice> (juce::ParameterID { wobbleDiv, 1 }, "Wraith Rate",
                                                               juce::StringArray { "1/1", "1/2", "1/4", "1/8", "1/16", "1/8T", "1/16T" }, 2));
    p.push_back (std::make_unique<juce::AudioParameterChoice> (juce::ParameterID { wobbleShape, 1 }, "Wraith Shape",
                                                               juce::StringArray { "Sine", "Saw Down", "Triangle", "Random Step" }, 0));
    p.push_back (std::make_unique<juce::AudioParameterFloat>  (juce::ParameterID { wobbleCutoff, 1 }, "Wraith to Cutoff", Range (0.f, 1.f), 0.f));
    p.push_back (std::make_unique<juce::AudioParameterFloat>  (juce::ParameterID { wobbleDrive, 1 }, "Wraith to Drive", Range (0.f, 1.f), 0.f));

    p.push_back (std::make_unique<juce::AudioParameterFloat>  (juce::ParameterID { attack, 1 }, "Attack", Range (0.f, 500.f, 0.f, 0.5f), 2.f));
    p.push_back (std::make_unique<juce::AudioParameterFloat>  (juce::ParameterID { hold, 1 }, "Hold", Range (0.f, 500.f), 0.f));
    p.push_back (std::make_unique<juce::AudioParameterFloat>  (juce::ParameterID { decay, 1 }, "Decay", Range (1.f, 2000.f, 0.f, 0.5f), 300.f));
    p.push_back (std::make_unique<juce::AudioParameterFloat>  (juce::ParameterID { sustain, 1 }, "Sustain", Range (0.f, 1.f), 0.8f));
    p.push_back (std::make_unique<juce::AudioParameterFloat>  (juce::ParameterID { release, 1 }, "Release", Range (1.f, 2000.f, 0.f, 0.5f), 120.f));
    p.push_back (std::make_unique<juce::AudioParameterChoice> (juce::ParameterID { possessMode, 1 }, "Possess Mode",
                                                               juce::StringArray { "Off", "External", "Internal 1/4" }, 0));
    p.push_back (std::make_unique<juce::AudioParameterFloat>  (juce::ParameterID { possessDepth, 1 }, "Possess Depth", Range (0.f, 1.f), 0.f));
    p.push_back (std::make_unique<juce::AudioParameterFloat>  (juce::ParameterID { possessRel, 1 }, "Possess Release", Range (10.f, 1000.f, 0.f, 0.5f), 150.f));
    p.push_back (std::make_unique<juce::AudioParameterFloat>  (juce::ParameterID { drive, 1 }, "Soft Clip", Range (0.f, 1.f), 0.f));
    p.push_back (std::make_unique<juce::AudioParameterFloat>  (juce::ParameterID { outGain, 1 }, "Output", Range (-24.f, 6.f), 0.f));

    p.push_back (std::make_unique<juce::AudioParameterFloat> (juce::ParameterID { fallbackBpm, 1 }, "Fallback BPM", Range (40.f, 240.f, 1.f), 140.f));

    // sequencer: 16 steps of pitch offset, gate and slide
    p.push_back (std::make_unique<juce::AudioParameterBool>   (juce::ParameterID { seqRun, 1 }, "Sequencer", false));
    p.push_back (std::make_unique<juce::AudioParameterChoice> (juce::ParameterID { seqRate, 1 }, "Seq Rate",
                                                               juce::StringArray { "1/8", "1/16", "1/32" }, 1));
    for (int i = 0; i < 16; ++i)
    {
        const auto n = juce::String (i + 1);
        p.push_back (std::make_unique<juce::AudioParameterInt>  (juce::ParameterID { seqPitchId (i), 1 }, "Step " + n + " Pitch", -12, 12, 0));
        p.push_back (std::make_unique<juce::AudioParameterBool> (juce::ParameterID { seqGateId (i), 1 }, "Step " + n + " Gate", true));
        p.push_back (std::make_unique<juce::AudioParameterBool> (juce::ParameterID { seqSlideId (i), 1 }, "Step " + n + " Slide", false));
    }

    return { p.begin(), p.end() };
}

// Read the whole tree into the DSP struct. Tempo is supplied separately by the host.
inline Params readParams (const juce::AudioProcessorValueTreeState& apvts, double bpm)
{
    using namespace ids;
    auto f = [&] (const char* id) { return apvts.getRawParameterValue (id)->load(); };
    auto i = [&] (const char* id) { return (int) std::lround (apvts.getRawParameterValue (id)->load()); };
    auto b = [&] (const char* id) { return apvts.getRawParameterValue (id)->load() > 0.5f; };

    Params p;
    p.key = i (key); p.scale = i (scale); p.scaleLock = b (scaleLock);
    p.glideMs = f (glide); p.legato = b (legato);
    p.morph = f (morph); p.ecto = f (ecto); p.ectoRatio = f (ectoRatio);
    p.punch = f (punch); p.punchDecayMs = f (punchDecay); p.click = f (click);
    p.wideGhost = f (wideGhost); p.polMode = i (polMode); p.polDrive = f (polDrive);
    p.cutoffHz = f (cutoff); p.res = f (res);
    p.wobbleDiv = i (wobbleDiv); p.wobbleShape = i (wobbleShape);
    p.wobbleToCutoff = f (wobbleCutoff); p.wobbleToDrive = f (wobbleDrive);
    p.attackMs = f (attack); p.holdMs = f (hold); p.decayMs = f (decay); p.sustain = f (sustain); p.releaseMs = f (release);
    p.sidechain = i (possessMode); p.possessDepth = f (possessDepth); p.possessReleaseMs = f (possessRel);
    p.drive = f (drive); p.outGainDb = f (outGain);
    p.tempoBpm = (float) bpm;
    return p;
}

// Write the sound settings from a Params (used when a Vibe preset is picked).
// Header settings (key, scale, scale lock, HAUNT, legato) are left alone.
inline void writeSoundParams (juce::AudioProcessorValueTreeState& apvts, const Params& p)
{
    using namespace ids;
    auto setF = [&] (const char* id, float v) { if (auto* r = dynamic_cast<juce::RangedAudioParameter*> (apvts.getParameter (id))) r->setValueNotifyingHost (r->convertTo0to1 (v)); };
    auto setC = [&] (const char* id, int v)   { if (auto* r = dynamic_cast<juce::RangedAudioParameter*> (apvts.getParameter (id))) r->setValueNotifyingHost (r->convertTo0to1 ((float) v)); };

    setF (morph, p.morph); setF (ecto, p.ecto); setF (ectoRatio, p.ectoRatio);
    setF (punch, p.punch); setF (punchDecay, p.punchDecayMs); setF (click, p.click);
    setF (wideGhost, p.wideGhost); setC (polMode, p.polMode); setF (polDrive, p.polDrive);
    setF (cutoff, p.cutoffHz); setF (res, p.res);
    setC (wobbleDiv, p.wobbleDiv); setC (wobbleShape, p.wobbleShape);
    setF (wobbleCutoff, p.wobbleToCutoff); setF (wobbleDrive, p.wobbleToDrive);
    setF (attack, p.attackMs); setF (hold, p.holdMs); setF (decay, p.decayMs); setF (sustain, p.sustain); setF (release, p.releaseMs);
    setC (possessMode, p.sidechain); setF (possessDepth, p.possessDepth); setF (possessRel, p.possessReleaseMs);
    setF (drive, p.drive); setF (outGain, p.outGainDb);
}

} // namespace casper
