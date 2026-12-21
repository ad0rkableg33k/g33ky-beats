#include <juce_audio_utils/juce_audio_utils.h>
#include <BinaryData.h>
#include "MidiEngine.h"
#include <atomic>
#include <map>

#ifndef GL_SYNTH
 #define GL_SYNTH 0
#endif

namespace
{
// ---- theme (one place to recolor) ----
const juce::Colour cBg (0xff08030a), cPanel (0xff160a1f), cEdge (0xff4a1a60), cAccent (0xfff722b0), cAccent2 (0xffff7ad1), cText (0xffeadff2), cDim (0xff241230);

const juce::StringArray keyNames { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
juce::StringArray scaleNames() { juce::StringArray s; for (int i = 0; i < gl::numScales; ++i) s.add (gl::scales[i].name); return s; }
juce::StringArray chordTypeNames() { juce::StringArray s; for (int i = 0; i < gl::numChordDefs; ++i) s.add (gl::chordDefs[i].name); return s; }
const juce::StringArray vibeNames { "Trap", "Boom Bap", "Dark", "Lo-Fi", "Sunny Pop" };
const double arpRates[] = { 1.0, 0.5, 1.0 / 3.0, 0.25, 1.0 / 6.0, 0.125 };
const double melRates[] = { 0.5, 0.25, 1.0 / 6.0 };
const int melBarsOpt[] = { 1, 2, 4 };
constexpr int maxMel = 128, numSlots = 8;

struct Vibe
{
    int scale; int pool[3][4]; int ext, spread; float strum, hum, velHum; bool bass; int progBars;
    bool arpOn; int arpPat, arpRate, arpOct; float arpGate, arpSwing;
    bool melOn; float melDens; int melRange, melBase, melRate, melBars; float melGate;
    int wave; float cutoff;
};
// scale indexes: 0 major, 1 natural minor, 2 dorian, 3 phrygian
const Vibe vibes[] = {
    /* Trap      */ { 1, { { 1, 6, 3, 7 }, { 1, 4, 7, 6 }, { 1, 7, 6, 5 } }, 1, 1, 0.f, 4.f, 8.f, true, 1, false, 0, 3, 1, 0.7f, 0.f, true, 0.45f, 1, 1, 1, 1, 0.5f, 2, 3500.f },
    /* Boom Bap  */ { 2, { { 2, 5, 1, 1 }, { 1, 4, 3, 6 }, { 1, 4, 1, 5 } }, 1, 0, 18.f, 10.f, 12.f, true, 1, false, 0, 3, 1, 0.7f, 0.f, true, 0.40f, 1, 1, 0, 1, 0.8f, 0, 4500.f },
    /* Dark      */ { 3, { { 1, 2, 7, 1 }, { 1, 6, 7, 1 }, { 1, 4, 7, 6 } }, 1, 3, 40.f, 6.f, 8.f, true, 2, false, 0, 3, 1, 0.7f, 0.f, true, 0.30f, 2, 0, 0, 2, 0.95f, 0, 1800.f },
    /* Lo-Fi     */ { 0, { { 2, 5, 1, 6 }, { 1, 6, 2, 5 }, { 4, 3, 2, 1 } }, 2, 1, 28.f, 14.f, 18.f, false, 1, true, 2, 1, 2, 0.6f, 0.5f, false, 0.40f, 1, 1, 1, 1, 0.8f, 2, 2500.f },
    /* Sunny Pop */ { 0, { { 1, 5, 6, 4 }, { 1, 4, 5, 4 }, { 6, 4, 1, 5 } }, 0, 0, 0.f, 0.f, 0.f, false, 1, true, 0, 3, 1, 0.7f, 0.f, true, 0.65f, 2, 1, 1, 1, 0.85f, 0, 7000.f },
};

// ---- tiny preview synth (only audible in the Synth build) ----
struct PreviewSynth
{
    struct V { bool on = false, rel = false; int note = 0; float vel = 0.f, ph = 0.f, sub = 0.f, env = 0.f, lp = 0.f, age = 0.f; int64_t order = 0; };
    V v[12]; int64_t counter = 0; double sr = 44100.0;
    void noteOn (int n, int vel) { V* s = &v[0]; for (auto& x : v) { if (! x.on) { s = &x; break; } if (x.order < s->order) s = &x; } *s = V(); s->on = true; s->note = n; s->vel = vel / 127.f; s->order = ++counter; }
    void noteOff (int n) { for (auto& x : v) if (x.on && ! x.rel && x.note == n) { x.rel = true; return; } }
    void allOff() { for (auto& x : v) x.on = false; }
    void render (float* L, float* R, int a, int b, int wave, float cutoff, float relSec, float vol)
    {
        const float lpA = 1.f - std::exp (-juce::MathConstants<float>::twoPi * cutoff / (float) sr);
        const float relStep = 1.f / (float) std::max (1.0, relSec * sr);
        for (int i = a; i < b; ++i)
        {
            float acc = 0.f;
            for (auto& x : v)
            {
                if (! x.on) continue;
                const float f = 440.f * std::pow (2.f, (x.note - 69) / 12.f), dt = f / (float) sr;
                x.ph += dt; x.ph -= std::floor (x.ph); x.sub += dt * 0.5f; x.sub -= std::floor (x.sub);
                float o;
                if (wave == 1) o = (x.ph < 0.5f ? 1.f : -1.f) * 0.6f + (x.sub < 0.5f ? 1.f : -1.f) * 0.3f;
                else o = (2.f * x.ph - 1.f) * 0.7f + (x.sub < 0.5f ? 1.f : -1.f) * 0.25f;
                float e;
                if (x.rel) { x.env -= relStep; if (x.env <= 0.f) { x.on = false; continue; } e = x.env; }
                else
                {
                    x.age += 1.f / (float) sr;
                    const float att = std::min (1.f, x.age / 0.004f);
                    e = wave == 2 ? att * std::exp (-x.age / 0.16f) : att * (0.55f + 0.45f * std::exp (-x.age / 0.25f));
                    x.env = e;
                    if (wave == 2 && e < 0.002f) { x.on = false; continue; }
                }
                x.lp += lpA * (o - x.lp);
                acc += x.lp * e * x.vel;
            }
            const float y = std::tanh (acc * vol * 0.5f);
            L[i] += y; if (R) R[i] += y;
        }
    }
};
}

class GeekyProcessor : public juce::AudioProcessor
{
public:
    using APVTS = juce::AudioProcessorValueTreeState;

    GeekyProcessor()
        : AudioProcessor (
#if GL_SYNTH
              BusesProperties().withOutput ("Output", juce::AudioChannelSet::stereo(), true)
#else
              BusesProperties()
#endif
          ),
          state (*this, nullptr, "G33KYLOGIC", layout())
    {
        auto g = [this] (const juce::String& id) { return state.getRawParameterValue (id); };
        pKey = g ("key"); pScale = g ("scale"); pChordMode = g ("chord_mode"); pChordType = g ("chord_type"); pExt = g ("ext");
        pInv = g ("inversion"); pSpread = g ("spread"); pOct = g ("octave"); pBass = g ("bass"); pStrum = g ("strum");
        pStrumDir = g ("strum_dir"); pHum = g ("humanize"); pVelHum = g ("vel_hum");
        pProgOn = g ("prog_on"); pProgLen = g ("prog_len"); pProgBars = g ("prog_bars"); pProgThru = g ("prog_thru"); pProgOct = g ("prog_oct");
        for (int i = 0; i < numSlots; ++i) pSlot[i] = g ("slot" + juce::String (i));
        pArpOn = g ("arp_on"); pArpPat = g ("arp_pat"); pArpRate = g ("arp_rate"); pArpOct = g ("arp_oct");
        pGate = g ("arp_gate"); pSwing = g ("arp_swing"); pLatch = g ("arp_latch");
        for (int i = 0; i < 16; ++i) pGrid[i] = g ("agrid" + juce::String (i));
        pMelOn = g ("mel_on"); pMelSeed = g ("mel_seed"); pMelDens = g ("mel_dens"); pMelRange = g ("mel_range");
        pMelBase = g ("mel_base"); pMelBars = g ("mel_bars"); pMelRate = g ("mel_rate"); pMelGate = g ("mel_gate");
        pRun = g ("run"); pBpm = g ("bpm");
        pWave = g ("synth_wave"); pCut = g ("synth_cutoff"); pRel = g ("synth_rel"); pVol = g ("synth_vol");
        for (auto& c : cnt) c = 0;
        for (auto& c : genOn) c = 0;
        for (int i = 0; i < maxMel; ++i) { melIdx[i].store (-9999); melLen[i].store (1); melAcc[i].store (0); }
        regenMelody (readParams());
    }

    static APVTS::ParameterLayout layout()
    {
        APVTS::ParameterLayout l;
        auto choice = [&] (const juce::String& id, const char* name, const juce::StringArray& items, int def) {
            l.add (std::make_unique<juce::AudioParameterChoice> (juce::ParameterID { id, 1 }, name, items, def)); };
        auto integer = [&] (const juce::String& id, const juce::String& name, int lo, int hi, int def) {
            l.add (std::make_unique<juce::AudioParameterInt> (juce::ParameterID { id, 1 }, name, lo, hi, def)); };
        auto flt = [&] (const juce::String& id, const char* name, float lo, float hi, float def, int dec, float skew = 1.f) {
            juce::NormalisableRange<float> r (lo, hi); r.setSkewForCentre (skew > 1.f ? std::sqrt (lo * hi) : (lo + hi) * 0.5f);
            l.add (std::make_unique<juce::AudioParameterFloat> (juce::ParameterID { id, 1 }, name, r, def,
                   juce::AudioParameterFloatAttributes().withStringFromValueFunction ([dec] (float v, int) { return juce::String (v, dec); }))); };
        auto flag = [&] (const juce::String& id, const juce::String& name, bool def) {
            l.add (std::make_unique<juce::AudioParameterBool> (juce::ParameterID { id, 1 }, name, def)); };

        choice ("key", "Key", keyNames, 0);
        choice ("scale", "Scale", scaleNames(), 0);
        choice ("vibe", "Vibe", vibeNames, 0);
        flag ("lock_chords", "Lock chords", false);
        flag ("lock_mel", "Lock melody and arp", false);
        choice ("chord_mode", "Chord mode", { "Off", "Chord type", "In key (diatonic)" }, 2);
        choice ("chord_type", "Chord type", chordTypeNames(), 0);
        choice ("ext", "Richness", { "Triad", "7th", "9th" }, 0);
        integer ("inversion", "Inversion", -2, 3, 0);
        choice ("spread", "Voicing", { "Close", "Open", "Drop 2", "Wide" }, 0);
        integer ("octave", "Octave", -2, 2, 0);
        flag ("bass", "Add bass", false);
        flt ("strum", "Strum ms", 0.f, 120.f, 0.f, 0);
        choice ("strum_dir", "Strum direction", { "Up", "Down", "Alternate" }, 0);
        flt ("humanize", "Humanize ms", 0.f, 30.f, 0.f, 0);
        flt ("vel_hum", "Velocity humanize %", 0.f, 30.f, 0.f, 0);

        flag ("prog_on", "Progression", false);
        choice ("prog_len", "Chords in progression", { "1", "2", "3", "4", "5", "6", "7", "8" }, 3);
        choice ("prog_bars", "Bars per chord", { "1", "2" }, 0);
        choice ("prog_oct", "Progression octave", { "-1", "0", "+1", "+2" }, 1);
        flag ("prog_thru", "Keys pass through", false);
        static const int defSlot[numSlots] = { 1, 5, 6, 4, 1, 5, 6, 4 };
        for (int i = 0; i < numSlots; ++i)
        {
            integer ("slot" + juce::String (i), "Chord " + juce::String (i + 1), 0, 7, defSlot[i]);
            flag ("lock" + juce::String (i), "Lock chord " + juce::String (i + 1), false);
        }

        flag ("arp_on", "Arp", false);
        choice ("arp_pat", "Arp pattern", { "Up", "Down", "Up/Down", "Down/Up", "Random", "As played", "Chord" }, 0);
        choice ("arp_rate", "Arp rate", { "1/4", "1/8", "1/8T", "1/16", "1/16T", "1/32" }, 3);
        integer ("arp_oct", "Arp octaves", 1, 4, 1);
        flt ("arp_gate", "Arp gate", 0.1f, 1.f, 0.7f, 2);
        flt ("arp_swing", "Arp swing", 0.f, 1.f, 0.f, 2);
        flag ("arp_latch", "Arp latch", false);
        for (int i = 0; i < 16; ++i) integer ("agrid" + juce::String (i), "Arp step " + juce::String (i + 1), 0, 3, 1);

        flag ("mel_on", "Melody", false);
        integer ("mel_seed", "Melody seed", 1, 99999, 1);
        flt ("mel_dens", "Melody density", 0.f, 1.f, 0.55f, 2);
        integer ("mel_range", "Melody range (octaves)", 1, 3, 1);
        integer ("mel_base", "Melody octave", -1, 2, 1);
        choice ("mel_bars", "Melody length", { "1 bar", "2 bars", "4 bars" }, 1);
        choice ("mel_rate", "Melody rate", { "1/8", "1/16", "1/16T" }, 1);
        flt ("mel_gate", "Melody gate", 0.1f, 1.f, 0.85f, 2);

        flag ("run", "Run (own clock)", false);
        flt ("bpm", "BPM (when host stopped)", 40.f, 240.f, 120.f, 0);

        choice ("synth_wave", "Preview sound", { "Saw", "Square", "Pluck" }, 0);
        flt ("synth_cutoff", "Preview cutoff", 300.f, 12000.f, 5000.f, 0, 2.f);
        flt ("synth_rel", "Preview release", 0.02f, 2.f, 0.25f, 2);
        flt ("synth_vol", "Preview volume", 0.f, 1.f, 0.7f, 2);
        return l;
    }

    // ------------------------------------------------------------ params snapshot
    struct P
    {
        int key, scale, chordMode, chordType, ext, inv, spread, oct, strumDir, progLen, progBars, progOct;
        int slots[numSlots], grid[16];
        int arpPat, arpRate, arpOct, melSeed, melRange, melBase, melBars, melRate;
        bool bass, progOn, progThru, arpOn, latch, melOn, run;
        float strum, hum, velHum, gate, swing, melDens, melGate, bpm;
        bool structEq (const P& o) const
        {
            return key == o.key && scale == o.scale && chordMode == o.chordMode && chordType == o.chordType && ext == o.ext && inv == o.inv
                && spread == o.spread && oct == o.oct && bass == o.bass && progOn == o.progOn && progBars == o.progBars
                && progOct == o.progOct && arpOn == o.arpOn && latch == o.latch;
        }
        bool melEq (const P& o) const
        {
            return melSeed == o.melSeed && melRange == o.melRange && melBase == o.melBase && melBars == o.melBars && melRate == o.melRate
                && scale == o.scale && melDens == o.melDens;
        }
    };
    static int gi (std::atomic<float>* a) { return (int) std::lround (a->load()); }
    P readParams() const
    {
        P p;
        p.key = gi (pKey); p.scale = gi (pScale); p.chordMode = gi (pChordMode); p.chordType = gi (pChordType); p.ext = gi (pExt);
        p.inv = gi (pInv); p.spread = gi (pSpread); p.oct = gi (pOct); p.bass = pBass->load() > 0.5f; p.strum = pStrum->load();
        p.strumDir = gi (pStrumDir); p.hum = pHum->load(); p.velHum = pVelHum->load();
        p.progOn = pProgOn->load() > 0.5f; p.progLen = juce::jlimit (1, numSlots, gi (pProgLen) + 1); p.progBars = gi (pProgBars) == 0 ? 1 : 2;
        p.progThru = pProgThru->load() > 0.5f; p.progOct = gi (pProgOct) - 1;
        for (int i = 0; i < numSlots; ++i) p.slots[i] = juce::jlimit (0, 7, gi (pSlot[i]));
        for (int i = 0; i < 16; ++i) p.grid[i] = juce::jlimit (0, 3, gi (pGrid[i]));
        p.arpOn = pArpOn->load() > 0.5f; p.arpPat = gi (pArpPat); p.arpRate = gi (pArpRate); p.arpOct = gi (pArpOct);
        p.gate = pGate->load(); p.swing = pSwing->load(); p.latch = pLatch->load() > 0.5f;
        p.melOn = pMelOn->load() > 0.5f; p.melSeed = gi (pMelSeed); p.melDens = pMelDens->load(); p.melRange = gi (pMelRange);
        p.melBase = gi (pMelBase); p.melBars = melBarsOpt[juce::jlimit (0, 2, gi (pMelBars))]; p.melRate = gi (pMelRate); p.melGate = pMelGate->load();
        p.run = pRun->load() > 0.5f; p.bpm = pBpm->load();
        return p;
    }

    struct Out { int note; bool emitted = false; };
    struct Entry { int id = 0; bool prog = false, pv = false, down = true; int src = 0, degree = 1, vel = 100, ch = 1; int64_t until = 0; std::vector<Out> outs; };
    struct Pending { int64_t t; int note, vel, ch; bool on; int entry, outIdx; };

    // ------------------------------------------------------------ audio / midi
    void prepareToPlay (double sr, int) override { rate = sr; synth.sr = sr; hardReset(); }
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout& l) const override
    {
#if GL_SYNTH
        return l.getMainOutputChannelSet() == juce::AudioChannelSet::stereo();
#else
        juce::ignoreUnused (l); return true;
#endif
    }

    void hardReset()
    {
        entries.clear(); q.clear(); heldOrder.clear(); synth.allOff();
        for (auto& c : cnt) c = 0;
        for (auto& c : genOn) c = 0;
        now = 0; ownPos = 0; wasHostPlaying = false; progK = -1; haveLast = false; shownLo = shownHi = 0; arpStart = -1; arpPlayed = 0;
        arpDirty = true;
    }

    int64_t nowAbs (int pos) const { return now + pos; }
    void schedule (int64_t t, int note, int vel, int ch, bool on, int entry, int outIdx) { q.push_back ({ t, note, vel, ch, on, entry, outIdx }); }

    void flushAll (juce::MidiBuffer& out, int pos)
    {
        q.clear(); entries.clear(); heldOrder.clear();
        for (int n = 0; n < 128; ++n)
        {
            if (cnt[n] > 0) out.addEvent (juce::MidiMessage::noteOff (1, n), pos);
            cnt[n] = 0; genOn[n] = 0;
        }
        progK = -1;
    }

    void flushGenerated (int pos)
    {
        q.erase (std::remove_if (q.begin(), q.end(), [] (const Pending& p) { return p.entry < 0; }), q.end());
        for (int n = 0; n < 128; ++n)
            for (int k = 0; k < genOn[n]; ++k) schedule (nowAbs (pos), n, 0, 1, false, -1, 0);
    }

    // notes for a chord entry (live key, progression slot, or pad preview)
    std::vector<int> buildOuts (const Entry& e, const P& p) const { return buildChord (e.prog || e.pv, e.src, e.degree, p); }
    std::vector<int> buildChord (bool degreeBased, int src, int degree, const P& p) const
    {
        std::vector<int> v;
        const int n = gl::scales[p.scale].n;
        int root = src;
        gl::Voicing vo { p.inv, p.spread, p.oct, p.bass };
        if (degreeBased)
        {
            v = gl::diatonicChord (p.key, p.scale, (degree - 1) + p.progOct * n, p.ext);
            root = v.front();
        }
        else if (p.chordMode == 0) v = { src };
        else if (p.chordMode == 1) v = gl::typedChord (src, p.chordType);
        else
        {
            const int idx = gl::scaleIndexOf (p.key, p.scale, src);
            const int shift = 12 * (int) std::lround ((src - gl::scaleNote (p.key, p.scale, idx)) / 12.0);
            v = gl::diatonicChord (p.key, p.scale, idx, p.ext);
            for (auto& x : v) x += shift;
            root = v.front();
        }
        if (v.size() > 1 || p.bass) gl::applyVoicing (v, vo, root);
        else if (v.size() == 1 && p.oct != 0 && (degreeBased || p.chordMode != 0)) v[0] += 12 * p.oct;
        return v;
    }

    void emitEntry (Entry& e, int64_t t0, const P& p)
    {
        const int cntN = (int) e.outs.size();
        const bool up = p.strumDir == 0 || (p.strumDir == 2 && (altFlip++ % 2 == 0));
        const double msToSamp = rate * 0.001;
        for (int i = 0; i < cntN; ++i)
        {
            int64_t t = t0;
            if (p.strum > 0.f && cntN > 1) t += (int64_t) ((up ? i : (cntN - 1 - i)) * p.strum * msToSamp);
            if (p.hum > 0.f) t += (int64_t) (rng.nextFloat() * p.hum * msToSamp);
            int v = e.vel;
            if (p.velHum > 0.f) v = juce::jlimit (1, 127, (int) std::lround (v * (1.f + (rng.nextFloat() * 2.f - 1.f) * p.velHum * 0.01f)));
            schedule (t, e.outs[(size_t) i].note, v, e.ch, true, e.id, i);
        }
    }

    void releaseDirect (Entry& e, int64_t t)
    {
        q.erase (std::remove_if (q.begin(), q.end(), [&] (const Pending& x) { return x.entry == e.id && x.on; }), q.end());
        for (auto& o : e.outs) if (o.emitted) schedule (t, o.note, 0, e.ch, false, e.id, 0);
    }

    void removeEntry (int id, int64_t t, bool direct)
    {
        for (size_t i = 0; i < entries.size(); ++i)
            if (entries[i].id == id)
            {
                if (direct) releaseDirect (entries[i], t);
                entries.erase (entries.begin() + (long) i);
                break;
            }
        heldOrder.erase (std::remove (heldOrder.begin(), heldOrder.end(), id), heldOrder.end());
        arpDirty = true;
    }

    void removeProgEntries (int64_t t)
    {
        for (size_t i = 0; i < entries.size();)
        {
            if (entries[i].prog) removeEntry (entries[i].id, t, true);
            else ++i;
        }
    }

    Entry* addEntry (bool prog, int src, int degree, int vel, int ch, int pos, const P& p, bool pv = false)
    {
        Entry e; e.id = ++nextId; e.prog = prog; e.pv = pv; e.src = src; e.degree = degree; e.vel = vel; e.ch = ch;
        for (int n : buildOuts (e, p)) e.outs.push_back ({ n, false });
        entries.push_back (e);
        heldOrder.push_back (e.id);
        arpDirty = true;
        if (! p.arpOn) emitEntry (entries.back(), nowAbs (pos), p);
        return &entries.back();
    }

    void rebuildAll (int pos, const P& p)
    {
        const auto t = nowAbs (pos);
        flushGenerated (pos);
        for (size_t i = 0; i < entries.size();)
        {
            auto& e = entries[i];
            releaseDirect (e, t);
            if (! e.prog && ! e.pv && ! e.down && ! p.arpOn) { heldOrder.erase (std::remove (heldOrder.begin(), heldOrder.end(), e.id), heldOrder.end()); entries.erase (entries.begin() + (long) i); continue; }
            e.outs.clear();
            for (int n : buildOuts (e, p)) e.outs.push_back ({ n, false });
            if (! p.arpOn) emitEntry (e, t, p);
            ++i;
        }
        if (! p.progOn) { removeProgEntries (t); progK = -1; }
        arpDirty = true; melDirty = true;
    }

    int liveHeldCount() const { int c = 0; for (auto& e : entries) if (! e.prog && ! e.pv && e.down) ++c; return c; }

    void handleInput (const juce::MidiMessage& m, int pos, const P& p, juce::MidiBuffer& out, bool playing)
    {
        if (m.isNoteOn())
        {
            if (p.progOn && ! p.progThru) return;
            if (p.arpOn && p.latch)
            {
                bool anyDown = false;
                for (auto& e : entries) if (! e.prog && ! e.pv && e.down) anyDown = true;
                if (! anyDown)
                {
                    for (size_t i = 0; i < entries.size();)
                    {
                        if (! entries[i].prog && ! entries[i].pv) removeEntry (entries[i].id, nowAbs (pos), true);
                        else ++i;
                    }
                }
            }
            const bool wasEmpty = liveHeldCount() == 0;
            if (p.progOn && p.progThru)
            {
                Entry e; e.id = ++nextId; e.src = m.getNoteNumber(); e.vel = m.getVelocity(); e.ch = m.getChannel();
                e.outs.push_back ({ e.src, false });
                entries.push_back (e); heldOrder.push_back (e.id); arpDirty = true;
                if (! p.arpOn) schedule (nowAbs (pos), e.src, e.vel, e.ch, true, e.id, 0);
                return;
            }
            addEntry (false, m.getNoteNumber(), 1, m.getVelocity(), m.getChannel(), pos, p);
            if (p.arpOn && wasEmpty && ! playing && ! p.run) { ownPos = -(double) pos / spq; arpStart = -1; arpPlayed = 0; }
        }
        else if (m.isNoteOff())
        {
            for (auto& e : entries)
                if (! e.prog && ! e.pv && e.src == m.getNoteNumber() && e.down)
                {
                    e.down = false;
                    if (! (p.arpOn && p.latch)) removeEntry (e.id, nowAbs (pos), true);
                    break;
                }
        }
        else if (m.isAllNotesOff() || m.isAllSoundOff()) { flushAll (out, pos); out.addEvent (m, pos); }
        else out.addEvent (m, pos);
    }

    double posAt (int s) const { return (hostPlaying ? hostPpq : ownPos) + (double) s / spq; }

    // ------------------------------------------------------------ grid generators
    void genProg (int a, int b, const P& p)
    {
        if (! p.progOn || ! clockOn) return;
        const double lenQ = 4.0 * p.progBars;
        const double p0 = posAt (a), p1 = posAt (b);
        auto change = [&] (long long k, int sample)
        {
            removeProgEntries (nowAbs (sample));
            const int idx = (int) (((k % p.progLen) + p.progLen) % p.progLen);
            const int deg = p.slots[idx];
            currentSlot.store (idx);
            if (deg > 0) addEntry (true, 0, deg, 100, 1, sample, p);
            progK = k;
        };
        const long long kStart = (long long) std::floor (p0 / lenQ + 1e-9);
        if (kStart != progK) change (kStart, a);
        const long long kNext = kStart + 1;
        const double tB = (double) kNext * lenQ;
        if (tB < p1 - 1e-9) change (kNext, a + (int) std::lround ((tB - p0) * spq));
    }

    void rebuildArpSeq (const P& p)
    {
        arpDirty = false;
        std::vector<int> asPlayed; int vsum = 0, vn = 0;
        for (int id : heldOrder)
            for (auto& e : entries)
                if (e.id == id) { for (auto& o : e.outs) asPlayed.push_back (o.note); vsum += e.vel; ++vn; }
        std::vector<int> uniq;
        for (int n : asPlayed) if (std::find (uniq.begin(), uniq.end(), n) == uniq.end()) uniq.push_back (n);
        arpNotes = uniq; std::sort (arpNotes.begin(), arpNotes.end());
        arpVel = vn ? juce::jlimit (1, 127, vsum / vn) : 100;
        arpSeq = p.arpPat == 6 ? std::vector<int>() : gl::arpSequence (uniq, p.arpPat, p.arpOct);
        if (p.arpPat == 6 && p.arpOct > 1)
        {
            auto base = arpNotes; arpNotes.clear();
            for (int o = 0; o < p.arpOct; ++o) for (int n : base) if (n + 12 * o <= 127) arpNotes.push_back (n + 12 * o);
        }
    }

    void genArp (int a, int b, const P& p)
    {
        if (entries.empty()) { arpStart = -1; arpPlayed = 0; }
        if (! p.arpOn) return;
        if (arpDirty) rebuildArpSeq (p);
        if (arpSeq.empty() && p.arpPat != 6) return;
        if (p.arpPat == 6 && arpNotes.empty()) return;
        if (! hostPlaying && entries.empty()) return;
        const double L = arpRates[juce::jlimit (0, 5, p.arpRate)];
        const double p0 = posAt (a), p1 = posAt (b);
        const long long kLo = (long long) std::ceil (p0 / L - 1e-9), kHi = (long long) std::ceil (p1 / L - 1e-9);
        if (arpStart < 0) { arpStart = kLo; arpPlayed = 0; }
        for (long long k = kLo; k < kHi; ++k)
        {
            const int gv = p.grid[(int) (((k % 16) + 16) % 16)];
            if (gv == 0) continue;                                   // rest: sequence does not advance
            double t = (double) nowAbs (a) + ((double) k * L - p0) * spq;
            if (k & 1) t += (double) p.swing * 0.33 * L * spq;
            const int64_t ti = (int64_t) std::llround (t);
            const int64_t to = ti + (int64_t) std::llround (std::max (0.05, (double) p.gate) * L * spq);
            std::vector<int> notes;
            if (p.arpPat == 6) notes = arpNotes;
            else if (p.arpPat == 4) notes.push_back (arpSeq[(size_t) (rng.nextInt() & 0x7fffffff) % arpSeq.size()]);
            else { const long long m = (long long) arpSeq.size(); notes.push_back (arpSeq[(size_t) (arpPlayed % m)]); }
            ++arpPlayed;
            const int vel = gv == 2 ? 127 : juce::jlimit (1, 127, arpVel);
            for (int n : notes)
            {
                const int nn = juce::jlimit (0, 127, n + (gv == 3 ? 12 : 0));
                schedule (ti, nn, vel, 1, true, -1, 0);
                schedule (std::max (ti + 1, to), nn, 0, 1, false, -1, 0);
            }
        }
    }

    // ---- melody pattern storage (shared with the UI through atomics)
    void regenMelody (const P& p)
    {
        const double L = melRates[juce::jlimit (0, 2, p.melRate)];
        const int total = std::min (maxMel, (int) std::lround (p.melBars * 4.0 / L));
        auto pat = gl::generateMelody ((uint32_t) p.melSeed, total, (int) std::lround (1.0 / L), p.melDens, p.melRange, p.melBase, p.scale);
        for (int i = 0; i < maxMel; ++i) { melIdx[i].store (i < total ? pat[(size_t) i].idx : -9999); melLen[i].store (i < total ? pat[(size_t) i].len : 1); melAcc[i].store (0); }
        melTotal.store (total); melDirty = false;
    }

    void genMelody (int a, int b, const P& p)
    {
        if (! p.melOn || ! clockOn) return;
        const double L = melRates[juce::jlimit (0, 2, p.melRate)];
        const int total = std::min (maxMel, (int) std::lround (p.melBars * 4.0 / L));
        if (melDirty || melTotal.load() != total) regenMelody (p);
        const double p0 = posAt (a), p1 = posAt (b);
        const long long kLo = (long long) std::ceil (p0 / L - 1e-9), kHi = (long long) std::ceil (p1 / L - 1e-9);
        for (long long k = kLo; k < kHi; ++k)
        {
            const int si = (int) (((k % total) + total) % total);
            const int idx = melIdx[si].load();
            if (idx == -9999) continue;
            const int note = gl::scaleNote (p.key, p.scale, idx);
            if (note < 0 || note > 127) continue;
            const int64_t ti = (int64_t) std::llround ((double) nowAbs (a) + ((double) k * L - p0) * spq);
            const int64_t to = ti + (int64_t) std::llround (melLen[si].load() * L * p.melGate * spq);
            const int vel = melAcc[si].load() ? 120 : ((si % (int) std::lround (1.0 / L)) == 0 ? 100 : 82);
            schedule (ti, note, vel, 1, true, -2, 0);
            schedule (std::max (ti + 1, to), note, 0, 1, false, -2, 0);
        }
    }

    // ------------------------------------------------------------ process
    void processBlock (juce::AudioBuffer<float>& audio, juce::MidiBuffer& midi) override
    {
        audio.clear();
        const int n = audio.getNumSamples();
        juce::MidiBuffer in; in.swapWith (midi);
        const P p = readParams();

        hostPlaying = false; hostPpq = 0.0; double bpm = std::max (20.0, (double) p.bpm);
        if (auto* ph = getPlayHead())
            if (auto pi = ph->getPosition())
            {
                if (auto b = pi->getBpm()) bpm = std::max (20.0, *b);
                if (pi->getIsPlaying()) if (auto qn = pi->getPpqPosition()) { hostPlaying = true; hostPpq = *qn; }
            }
        spq = rate * 60.0 / bpm;
        clockOn = hostPlaying || p.run;

        if (haveLast && ! lastP.structEq (p)) rebuildAll (0, p);
        if (haveLast && ! lastP.melEq (p)) melDirty = true;
        if (haveLast && (lastP.arpPat != p.arpPat || lastP.arpOct != p.arpOct)) arpDirty = true;
        if (haveLast && lastP.melOn && ! p.melOn) flushGenerated (0);
        if (haveLast && lastP.arpOn && ! p.arpOn) flushGenerated (0);
        if (haveLast && ! lastP.run && p.run && ! hostPlaying) ownPos = 0;
        if (haveLast && lastP.run && ! p.run && ! hostPlaying) { flushGenerated (0); progK = -1; }
        lastP = p; haveLast = true;
        if (melDirty) regenMelody (p);

        const bool transportJump = hostPlaying && (! wasHostPlaying || std::abs (hostPpq - expectedPpq) > 0.1);
        if (wasHostPlaying && ! hostPlaying) { flushGenerated (0); removeProgEntries (now); progK = -1; }
        if (transportJump) { flushGenerated (0); progK = -1; arpStart = -1; arpPlayed = 0; }
        wasHostPlaying = hostPlaying;

        // chord pad preview from the UI
        if (const int pr = previewReq.exchange (0))
        {
            auto* e = addEntry (false, 0, pr, 100, 1, 0, p, true);
            e->until = now + (int64_t) (0.6 * rate);
        }
        for (size_t i = 0; i < entries.size();)
        {
            if (entries[i].pv && now >= entries[i].until) removeEntry (entries[i].id, now, true);
            else ++i;
        }

        int segStart = 0;
        auto runGrid = [&] (int a, int b) { if (b > a) { genProg (a, b, p); genArp (a, b, p); genMelody (a, b, p); } };
        for (const auto meta : in)
        {
            const int pos = juce::jlimit (0, n - 1, meta.samplePosition);
            runGrid (segStart, pos);
            segStart = pos;
            handleInput (meta.getMessage(), pos, p, midi, hostPlaying);
        }
        runGrid (segStart, n);

        std::stable_sort (q.begin(), q.end(), [] (const Pending& x, const Pending& y) { return x.t != y.t ? x.t < y.t : (! x.on && y.on); });
        size_t used = 0;
        for (; used < q.size() && q[used].t < now + n; ++used)
        {
            const auto& e = q[used];
            const int pos = (int) juce::jlimit<int64_t> (0, n - 1, e.t - now);
            if (e.on)
            {
                const bool first = cnt[e.note]++ == 0; if (e.entry < 0) ++genOn[e.note];
                for (auto& en : entries) if (en.id == e.entry && e.outIdx < (int) en.outs.size()) en.outs[(size_t) e.outIdx].emitted = true;
                if (first) midi.addEvent (juce::MidiMessage::noteOn (juce::jlimit (1, 16, e.ch), e.note, (juce::uint8) juce::jlimit (1, 127, e.vel)), pos);
            }
            else if (cnt[e.note] > 0)
            {
                --cnt[e.note]; if (e.entry < 0 && genOn[e.note] > 0) --genOn[e.note];
                if (cnt[e.note] == 0) midi.addEvent (juce::MidiMessage::noteOff (juce::jlimit (1, 16, e.ch), e.note), pos);
            }
        }
        q.erase (q.begin(), q.begin() + (long) used);

        now += n;
        if (! hostPlaying) ownPos += (double) n / spq;
        expectedPpq = hostPpq + (double) n / spq;

        uint64_t lo = 0, hi = 0;
        for (int i = 0; i < 64; ++i) { if (cnt[i] > 0) lo |= 1ull << i; if (cnt[i + 64] > 0) hi |= 1ull << i; }
        shownLo.store (lo); shownHi.store (hi);

#if GL_SYNTH
        if (audio.getNumChannels() > 0)
        {
            float* L = audio.getWritePointer (0); float* R = audio.getNumChannels() > 1 ? audio.getWritePointer (1) : nullptr;
            const int wave = gi (pWave); const float cut = pCut->load(), rel = pRel->load(), vol = pVol->load();
            int pos = 0;
            for (const auto meta : midi)
            {
                const int sp = juce::jlimit (0, n, meta.samplePosition);
                synth.render (L, R, pos, sp, wave, cut, rel, vol); pos = sp;
                const auto m = meta.getMessage();
                if (m.isNoteOn()) synth.noteOn (m.getNoteNumber(), m.getVelocity());
                else if (m.isNoteOff()) synth.noteOff (m.getNoteNumber());
                else if (m.isAllNotesOff() || m.isAllSoundOff()) synth.allOff();
            }
            synth.render (L, R, pos, n, wave, cut, rel, vol);
        }
        midi.clear();
#endif
    }

    // ------------------------------------------------------------ UI-facing actions (message thread)
    void setParam (const juce::String& id, float plain)
    {
        if (auto* q2 = state.getParameter (id)) q2->setValueNotifyingHost (q2->convertTo0to1 (plain));
    }
    float getParamPlain (const juce::String& id) const { return state.getRawParameterValue (id)->load(); }
    bool slotLocked (int i) const { return getParamPlain ("lock" + juce::String (i)) > 0.5f; }

    void previewDegree (int degree) { if (degree > 0) previewReq.store (degree); }

    void rerollMelody() { setParam ("mel_seed", (float) (1 + juce::Random::getSystemRandom().nextInt (99999))); }

    void rollChords()
    {
        auto& r = juce::Random::getSystemRandom();
        const int len = juce::jlimit (1, numSlots, (int) getParamPlain ("prog_len") + 1);
        const int top = std::min (7, gl::scales[(int) getParamPlain ("scale")].n);
        int prev = 0;
        for (int i = 0; i < len; ++i)
        {
            const int cur = (int) getParamPlain ("slot" + juce::String (i));
            if (slotLocked (i)) { prev = cur; continue; }
            int d;
            if (i == 0) d = r.nextFloat() < 0.7f ? 1 : 1 + r.nextInt (top);
            else if (i == len - 1 && len > 2) { static const int e[] = { 5, 4, 5, 1, 7 }; d = std::min (top, e[r.nextInt (5)]); }
            else { do { d = 1 + r.nextInt (top); } while (d == prev); }
            setParam ("slot" + juce::String (i), (float) d); prev = d;
        }
        setParam ("prog_on", 1.f);
    }

    void applyProgPreset (int preset)
    {
        if (preset < 0 || preset >= gl::numProgs) return;
        const auto& pr = gl::progs[preset];
        for (int i = 0; i < pr.n && i < numSlots; ++i) if (! slotLocked (i)) setParam ("slot" + juce::String (i), (float) pr.deg[i]);
        setParam ("prog_len", (float) (pr.n - 1)); setParam ("prog_on", 1.f);
    }

    void generateVibe()
    {
        const int vi = juce::jlimit (0, (int) vibeNames.size() - 1, (int) getParamPlain ("vibe"));
        const auto& V = vibes[vi];
        auto& r = juce::Random::getSystemRandom();
        if (getParamPlain ("lock_chords") < 0.5f)
        {
            setParam ("scale", (float) V.scale); setParam ("chord_mode", 2.f); setParam ("ext", (float) V.ext); setParam ("spread", (float) V.spread);
            setParam ("strum", V.strum); setParam ("humanize", V.hum); setParam ("vel_hum", V.velHum); setParam ("bass", V.bass ? 1.f : 0.f);
            setParam ("prog_bars", (float) (V.progBars - 1)); setParam ("prog_on", 1.f); setParam ("prog_len", 3.f);
            const auto& pool = V.pool[r.nextInt (3)];
            for (int i = 0; i < 4; ++i) if (! slotLocked (i)) setParam ("slot" + juce::String (i), (float) pool[i]);
        }
        if (getParamPlain ("lock_mel") < 0.5f)
        {
            setParam ("arp_on", V.arpOn ? 1.f : 0.f); setParam ("arp_pat", (float) V.arpPat); setParam ("arp_rate", (float) V.arpRate);
            setParam ("arp_oct", (float) V.arpOct); setParam ("arp_gate", V.arpGate); setParam ("arp_swing", V.arpSwing);
            setParam ("mel_on", V.melOn ? 1.f : 0.f); setParam ("mel_dens", V.melDens); setParam ("mel_range", (float) V.melRange);
            setParam ("mel_base", (float) V.melBase); setParam ("mel_rate", (float) V.melRate); setParam ("mel_bars", (float) V.melBars);
            setParam ("mel_gate", V.melGate); setParam ("synth_wave", (float) V.wave); setParam ("synth_cutoff", V.cutoff);
            rerollMelody();
        }
    }

    // melody grid editing
    int melTotalSteps() const { return melTotal.load(); }
    int melStepIdx (int i) const { return melIdx[juce::jlimit (0, maxMel - 1, i)].load(); }
    int melStepAcc (int i) const { return melAcc[juce::jlimit (0, maxMel - 1, i)].load(); }
    void melSet (int i, int idx, int acc, int len = 1)
    {
        i = juce::jlimit (0, maxMel - 1, i);
        melLen[i].store (std::max (1, len)); melAcc[i].store (acc); melIdx[i].store (idx);
    }

    // ------------------------------------------------------------ MIDI export (a loop of the current pattern)
    struct ExpNote { double start, len; int note, vel, track; };
    std::vector<ExpNote> renderExport (double& totalQuarters) const
    {
        const P p = readParams();
        std::vector<ExpNote> out;
        const int chordBars = p.progLen * p.progBars;
        const int melBarsN = p.melBars;
        int bars = chordBars;
        { int a = chordBars, b = melBarsN; while (b) { int t = a % b; a = b; b = t; } bars = chordBars / a * melBarsN; }
        bars = std::min (bars, 8);
        totalQuarters = bars * 4.0;
        // chords + arp
        const double chordLen = 4.0 * p.progBars;
        long long played = 0;
        for (int c = 0; (c + 1) * chordLen <= totalQuarters + 1e-9; ++c)
        {
            const int deg = p.slots[c % p.progLen];
            if (deg <= 0) continue;
            const auto notes = buildChord (true, 0, deg, p);
            const double s0 = c * chordLen;
            if (! p.arpOn) { for (int n : notes) out.push_back ({ s0, chordLen * 0.98, n, 100, 0 }); }
            else
            {
                for (int n : notes) out.push_back ({ s0, chordLen * 0.98, n, 60, 0 });
                const double L = arpRates[juce::jlimit (0, 5, p.arpRate)];
                const auto seq = gl::arpSequence (notes, p.arpPat, p.arpOct);
                if (! seq.empty() || p.arpPat == 6)
                    for (long long k = (long long) std::ceil (s0 / L - 1e-9); (double) k * L < s0 + chordLen - 1e-9; ++k)
                    {
                        const int gv = p.grid[((k % 16) + 16) % 16]; if (gv == 0) continue;
                        double st = (double) k * L + ((k & 1) ? p.swing * 0.33 * L : 0.0);
                        if (p.arpPat == 6) { for (int n : notes) out.push_back ({ st, L * p.gate, n, gv == 2 ? 127 : 100, 1 }); }
                        else { const int n = seq[(size_t) (played % (long long) seq.size())]; out.push_back ({ st, L * p.gate, juce::jlimit (0, 127, n + (gv == 3 ? 12 : 0)), gv == 2 ? 127 : 100, 1 }); }
                        ++played;
                    }
            }
        }
        // melody
        const double L = melRates[juce::jlimit (0, 2, p.melRate)];
        const int total = melTotal.load() > 0 ? melTotal.load() : (int) std::lround (p.melBars * 4.0 / L);
        if (p.melOn || true)
            for (long long k = 0; (double) k * L < totalQuarters - 1e-9; ++k)
            {
                const int si = (int) (k % total); const int idx = melIdx[si].load();
                if (idx == -9999) continue;
                const int note = gl::scaleNote (p.key, p.scale, idx); if (note < 0 || note > 127) continue;
                out.push_back ({ (double) k * L, melLen[si].load() * L * p.melGate, note, melAcc[si].load() ? 120 : 95, 2 });
            }
        return out;
    }

    juce::MidiFile buildMidiFile() const
    {
        double total = 0; const auto notes = renderExport (total);
        const int ppq = 480; const P p = readParams();
        juce::MidiFile mf; mf.setTicksPerQuarterNote (ppq);
        juce::MidiMessageSequence tempo;
        tempo.addEvent (juce::MidiMessage::tempoMetaEvent ((int) (60000000.0 / std::max (20.0, (double) p.bpm))), 0);
        tempo.addEvent (juce::MidiMessage::timeSignatureMetaEvent (4, 4), 0);
        tempo.addEvent (juce::MidiMessage::textMetaEvent (3, "G33KY Logic"), 0);
        mf.addTrack (tempo);
        const char* names[3] = { "Chords", "Arp", "Melody" };
        for (int t = 0; t < 3; ++t)
        {
            juce::MidiMessageSequence s; bool any = false;
            s.addEvent (juce::MidiMessage::textMetaEvent (3, names[t]), 0);
            for (auto& n : notes)
                if (n.track == t)
                {
                    any = true;
                    s.addEvent (juce::MidiMessage::noteOn (1, n.note, (juce::uint8) n.vel), n.start * ppq);
                    s.addEvent (juce::MidiMessage::noteOff (1, n.note), (n.start + std::max (0.02, n.len)) * ppq);
                }
            s.addEvent (juce::MidiMessage::endOfTrack(), total * ppq);
            s.updateMatchedPairs();
            if (any) mf.addTrack (s);
        }
        return mf;
    }

    bool writeMidiFile (const juce::File& f) const
    {
        f.deleteFile();
        juce::FileOutputStream os (f);
        if (! os.openedOk()) return false;
        buildMidiFile().writeTo (os);
        return true;
    }

    // ------------------------------------------------------------ plugin plumbing
    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
#if GL_SYNTH
    const juce::String getName() const override { return "G33KY Logic Synth"; }
    bool isMidiEffect() const override { return false; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 2.0; }
#else
    const juce::String getName() const override { return "G33KY Logic"; }
    bool isMidiEffect() const override { return true; }
    bool producesMidi() const override { return true; }
    double getTailLengthSeconds() const override { return 0.0; }
#endif
    bool acceptsMidi() const override { return true; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& out) override
    {
        auto vt = state.copyState();
        juce::String d; const int total = melTotal.load();
        for (int i = 0; i < total; ++i) d << melIdx[i].load() << ":" << melLen[i].load() << ":" << melAcc[i].load() << (i + 1 < total ? "," : "");
        juce::ValueTree mt ("MELODY"); mt.setProperty ("data", d, nullptr); vt.addChild (mt, -1, nullptr);
        if (auto xml = vt.createXml()) copyXmlToBinary (*xml, out);
    }
    void setStateInformation (const void* data, int size) override
    {
        auto xml = getXmlFromBinary (data, size);
        if (xml == nullptr || ! xml->hasTagName (state.state.getType())) return;
        auto vt = juce::ValueTree::fromXml (*xml);
        state.replaceState (vt);
        auto mt = vt.getChildWithName ("MELODY");
        if (mt.isValid())
        {
            auto parts = juce::StringArray::fromTokens (mt.getProperty ("data").toString(), ",", "");
            const int total = std::min (maxMel, parts.size());
            if (total > 0)
            {
                for (int i = 0; i < total; ++i)
                {
                    auto f = juce::StringArray::fromTokens (parts[i], ":", "");
                    if (f.size() == 3) { melIdx[i].store (f[0].getIntValue()); melLen[i].store (std::max (1, f[1].getIntValue())); melAcc[i].store (f[2].getIntValue()); }
                }
                melTotal.store (total); melDirty = false; haveLast = false;
            }
        }
    }

    std::vector<int> soundingNotes() const
    {
        std::vector<int> v; const auto lo = shownLo.load(), hi = shownHi.load();
        for (int i = 0; i < 64; ++i) { if (lo & (1ull << i)) v.push_back (i); if (hi & (1ull << i)) v.push_back (i + 64); }
        return v;
    }

    APVTS state;
    std::atomic<uint64_t> shownLo { 0 }, shownHi { 0 };
    std::atomic<int> currentSlot { 0 }, melTotal { 32 }, previewReq { 0 };

private:
    double rate = 44100.0, spq = 22050.0, ownPos = 0.0, hostPpq = 0.0, expectedPpq = 0.0;
    bool hostPlaying = false, wasHostPlaying = false, clockOn = false, haveLast = false, arpDirty = true, melDirty = true;
    int64_t now = 0; int nextId = 0; long long progK = -1; int arpVel = 100; long long arpStart = -1, arpPlayed = 0; int altFlip = 0;
    int cnt[128], genOn[128];
    P lastP {};
    std::atomic<int> melIdx[maxMel], melLen[maxMel], melAcc[maxMel];
    std::vector<Entry> entries; std::vector<int> heldOrder; std::vector<Pending> q;
    std::vector<int> arpSeq, arpNotes;
    juce::Random rng { 1234 };
    PreviewSynth synth;
    std::atomic<float> *pKey, *pScale, *pChordMode, *pChordType, *pExt, *pInv, *pSpread, *pOct, *pBass, *pStrum, *pStrumDir, *pHum, *pVelHum,
        *pProgOn, *pProgLen, *pProgBars, *pProgThru, *pProgOct, *pArpOn, *pArpPat, *pArpRate, *pArpOct, *pGate, *pSwing, *pLatch,
        *pMelOn, *pMelSeed, *pMelDens, *pMelRange, *pMelBase, *pMelBars, *pMelRate, *pMelGate, *pRun, *pBpm, *pWave, *pCut, *pRel, *pVol;
    std::atomic<float>* pSlot[numSlots]; std::atomic<float>* pGrid[16];
};

// ------------------------------------------------------------------ UI
class PianoStrip : public juce::Component
{
public:
    explicit PianoStrip (GeekyProcessor& p) : proc (p) {}
    void paint (juce::Graphics& g) override
    {
        const auto on = proc.soundingNotes();
        auto isOn = [&] (int n) { return std::find (on.begin(), on.end(), n) != on.end(); };
        const int lo = 36, hi = 96;
        int whites = 0; for (int n = lo; n <= hi; ++n) if (! juce::MidiMessage::isMidiNoteBlack (n)) ++whites;
        const float ww = (float) getWidth() / (float) whites, h = (float) getHeight();
        float x = 0;
        for (int n = lo; n <= hi; ++n)
            if (! juce::MidiMessage::isMidiNoteBlack (n)) { g.setColour (isOn (n) ? cAccent : juce::Colour (0xffe6dff0)); g.fillRect (x + 0.5f, 0.f, ww - 1.f, h); x += ww; }
        x = 0;
        for (int n = lo; n <= hi; ++n)
        {
            if (! juce::MidiMessage::isMidiNoteBlack (n)) { x += ww; continue; }
            g.setColour (isOn (n) ? cAccent2 : juce::Colour (0xff120818)); g.fillRect (x - ww * 0.3f, 0.f, ww * 0.6f, h * 0.6f);
        }
    }
private:
    GeekyProcessor& proc;
};

// one of the 8 chord slots
class SlotPad : public juce::Component
{
public:
    SlotPad (GeekyProcessor& p, int i) : proc (p), slot (i) {}
    int degree() const { return (int) proc.getParamPlain ("slot" + juce::String (slot)); }
    bool locked() const { return proc.slotLocked (slot); }
    void paint (juce::Graphics& g) override
    {
        auto b = getLocalBounds().toFloat().reduced (1.f);
        const int len = (int) proc.getParamPlain ("prog_len") + 1;
        const bool inUse = slot < len, playing = inUse && proc.currentSlot.load() == slot && proc.getParamPlain ("prog_on") > 0.5f;
        const int deg = degree();
        g.setColour (playing ? cAccent.withAlpha (0.85f) : inUse ? cDim.brighter (0.15f) : cDim.darker (0.5f));
        g.fillRoundedRectangle (b, 7.f);
        g.setColour (playing ? juce::Colours::white : locked() ? cAccent2 : cEdge); g.drawRoundedRectangle (b, 7.f, playing || locked() ? 2.f : 1.f);
        juce::String name = "rest";
        if (deg > 0)
        {
            const int key = (int) proc.getParamPlain ("key"), sc = (int) proc.getParamPlain ("scale"), ext = (int) proc.getParamPlain ("ext");
            const auto nm = gl::chordName (gl::diatonicChord (key, sc, deg - 1, ext));
            name = nm.empty() ? juce::String (gl::noteNames[((gl::scaleNote (key, sc, deg - 1)) % 12 + 12) % 12]) : juce::String (nm);
        }
        g.setColour (inUse ? (playing ? juce::Colours::black : cText) : cText.withAlpha (0.35f));
        g.setFont (juce::FontOptions (16.f, juce::Font::bold));
        g.drawText (name, b.reduced (4.f, 6.f), juce::Justification::centred);
        g.setFont (juce::FontOptions (10.f));
        g.setColour ((playing ? juce::Colours::black : cText).withAlpha (0.6f));
        g.drawText (juce::String (slot + 1) + (deg > 0 ? "  deg " + juce::String (deg) : ""), b.reduced (6.f, 3.f), juce::Justification::bottomLeft);
        // lock icon
        auto lk = lockRect();
        g.setColour (locked() ? cAccent2 : cText.withAlpha (0.35f));
        g.fillRoundedRectangle (lk.getX() + 2, lk.getY() + 6, 10.f, 7.f, 1.5f);
        g.drawRoundedRectangle (lk.getX() + 4, lk.getY() + 1.f, 6.f, 8.f, 3.f, 1.4f);
    }
    juce::Rectangle<float> lockRect() const { return { (float) getWidth() - 18.f, 3.f, 14.f, 16.f }; }
    void mouseDown (const juce::MouseEvent& e) override
    {
        if (lockRect().expanded (3.f).contains (e.position)) { proc.setParam ("lock" + juce::String (slot), locked() ? 0.f : 1.f); repaint(); return; }
        dragStart = degree(); lockClick = false;
        if (degree() > 0) proc.previewDegree (degree());
    }
    void mouseDrag (const juce::MouseEvent& e) override
    {
        const int d = juce::jlimit (0, 7, dragStart - e.getDistanceFromDragStartY() / 14);
        if (d != degree()) { proc.setParam ("slot" + juce::String (slot), (float) d); repaint(); }
    }
    void mouseUp (const juce::MouseEvent& e) override { if (e.getDistanceFromDragStart() > 6 && degree() > 0) proc.previewDegree (degree()); }
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails& w) override
    {
        const int d = juce::jlimit (0, 7, degree() + (w.deltaY > 0 ? 1 : -1)); proc.setParam ("slot" + juce::String (slot), (float) d); repaint();
    }
private:
    GeekyProcessor& proc; int slot, dragStart = 0; bool lockClick = false;
};

class ArpGrid : public juce::Component
{
public:
    explicit ArpGrid (GeekyProcessor& p) : proc (p) {}
    void paint (juce::Graphics& g) override
    {
        for (int i = 0; i < 16; ++i)
        {
            auto b = cell (i).reduced (1.5f);
            const int v = (int) proc.getParamPlain ("agrid" + juce::String (i));
            g.setColour (v == 0 ? cDim : v == 1 ? cAccent.darker (0.2f) : v == 2 ? cAccent2.brighter (0.4f) : juce::Colour (0xffb78cff));
            g.fillRoundedRectangle (b, 4.f);
            g.setColour ((i / 4) % 2 == 0 ? cEdge : cEdge.darker (0.4f)); g.drawRoundedRectangle (b, 4.f, 1.f);
            g.setColour (juce::Colours::black.withAlpha (0.7f)); g.setFont (juce::FontOptions (11.f, juce::Font::bold));
            if (v == 2) g.drawText (">", b, juce::Justification::centred);
            if (v == 3) g.drawText ("^", b, juce::Justification::centred);
        }
    }
    juce::Rectangle<float> cell (int i) const { const float w = (float) getWidth() / 16.f; return { w * (float) i, 0.f, w, (float) getHeight() }; }
    void mouseDown (const juce::MouseEvent& e)
    {
        const int i = juce::jlimit (0, 15, (int) (e.position.x / ((float) getWidth() / 16.f)));
        const int v = ((int) proc.getParamPlain ("agrid" + juce::String (i)) + 1) % 4;
        proc.setParam ("agrid" + juce::String (i), (float) v); repaint();
    }
private:
    GeekyProcessor& proc;
};

class MelGrid : public juce::Component
{
public:
    explicit MelGrid (GeekyProcessor& p) : proc (p) {}
    int page = 0;
    int pages() const { return std::max (1, (proc.melTotalSteps() + 15) / 16); }
    void paint (juce::Graphics& g) override
    {
        const int total = proc.melTotalSteps();
        const int key = (int) proc.getParamPlain ("key"), sc = (int) proc.getParamPlain ("scale");
        for (int i = 0; i < 16; ++i)
        {
            const int s = page * 16 + i; auto b = cell (i).reduced (1.5f);
            const bool valid = s < total; const int idx = valid ? proc.melStepIdx (s) : -9999;
            g.setColour (! valid ? cDim.darker (0.6f) : idx == -9999 ? cDim : proc.melStepAcc (s) ? cAccent2.brighter (0.3f) : cAccent.darker (0.25f));
            g.fillRoundedRectangle (b, 4.f);
            g.setColour (cEdge); g.drawRoundedRectangle (b, 4.f, 1.f);
            if (idx != -9999)
            {
                const int n = gl::scaleNote (key, sc, idx);
                g.setColour (juce::Colours::black); g.setFont (juce::FontOptions (10.f, juce::Font::bold));
                g.drawText (juce::String (gl::noteNames[n % 12]) + juce::String (n / 12 - 1), b, juce::Justification::centred);
            }
        }
    }
    juce::Rectangle<float> cell (int i) const { const float w = (float) getWidth() / 16.f; return { w * (float) i, 0.f, w, (float) getHeight() }; }
    void mouseDown (const juce::MouseEvent& e)
    {
        step = page * 16 + juce::jlimit (0, 15, (int) (e.position.x / ((float) getWidth() / 16.f)));
        if (step >= proc.melTotalSteps()) { step = -1; return; }
        const int idx = proc.melStepIdx (step), acc = proc.melStepAcc (step);
        startIdx = idx;
        if (idx == -9999)
        {
            int guess = -9999;
            for (int s = step - 1; s >= 0 && guess == -9999; --s) guess = proc.melStepIdx (s);
            for (int s = proc.melTotalSteps() - 1; s > step && guess == -9999; --s) guess = proc.melStepIdx (s);
            if (guess == -9999) guess = gl::scales[(int) proc.getParamPlain ("scale")].n * 2;
            startIdx = guess; proc.melSet (step, guess, 0);
        }
        else if (acc == 0) proc.melSet (step, idx, 1);
        else proc.melSet (step, -9999, 0);
        repaint();
    }
    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (step < 0 || proc.melStepIdx (step) == -9999 || e.getDistanceFromDragStartY() == 0) return;
        const int d = -e.getDistanceFromDragStartY() / 9;
        proc.melSet (step, startIdx + d, proc.melStepAcc (step)); repaint();
    }
private:
    GeekyProcessor& proc; int step = -1, startIdx = 0;
};

class DragMidi : public juce::Component
{
public:
    explicit DragMidi (GeekyProcessor& p) : proc (p) {}
    void paint (juce::Graphics& g) override
    {
        auto b = getLocalBounds().toFloat().reduced (1.f);
        g.setColour (cAccent.darker (0.3f)); g.fillRoundedRectangle (b, 6.f);
        g.setColour (cAccent2); g.drawRoundedRectangle (b, 6.f, 1.5f);
        g.setColour (juce::Colours::black); g.setFont (juce::FontOptions (14.f, juce::Font::bold));
        g.drawText ("DRAG MIDI TO A TRACK", b, juce::Justification::centred);
    }
    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (e.getDistanceFromDragStart() < 6 || dragging) return;
        dragging = true;
        const auto f = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("G33KY Logic loop.mid");
        if (proc.writeMidiFile (f))
            juce::DragAndDropContainer::performExternalDragDropOfFiles ({ f.getFullPathName() }, false, this, [this] { dragging = false; });
        else dragging = false;
    }
    void mouseUp (const juce::MouseEvent&) override { dragging = false; }
private:
    GeekyProcessor& proc; bool dragging = false;
};

class GeekyEditor : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    using APVTS = juce::AudioProcessorValueTreeState;
    struct Knob { juce::Slider s; juce::Label l; std::unique_ptr<APVTS::SliderAttachment> a; };
    struct Combo { juce::ComboBox c; juce::Label l; std::unique_ptr<APVTS::ComboBoxAttachment> a; };
    struct Tog { juce::ToggleButton b; std::unique_ptr<APVTS::ButtonAttachment> a; };

    explicit GeekyEditor (GeekyProcessor& p) : AudioProcessorEditor (p), proc (p), piano (p), arpGrid (p), melGrid (p), dragMidi (p)
    {
        logo = juce::ImageCache::getFromMemory (BinaryData::geeky_plugin_png, BinaryData::geeky_plugin_pngSize);
        {   // soft pink halo behind the logo, built once from its silhouette
            const int w = 330, h = 150;
            juce::Image sil (juce::Image::ARGB, w, h, true);
            {
                juce::Graphics gg (sil);
                gg.drawImage (logo, juce::Rectangle<float> (19.f, 18.f, 292.f, 114.f), juce::RectanglePlacement::centred);
            }
            for (int y = 0; y < h; ++y)
                for (int x = 0; x < w; ++x)
                    sil.setPixelAt (x, y, cAccent2.withAlpha (sil.getPixelAt (x, y).getFloatAlpha()));
            juce::ImageConvolutionKernel k (25);
            k.createGaussianBlur (9.0f);
            k.applyToImage (sil, sil, sil.getBounds());
            glow = sil;
        }
        look.setColourScheme (juce::LookAndFeel_V4::getMidnightColourScheme());
        look.setColour (juce::Slider::rotarySliderFillColourId, cAccent);
        look.setColour (juce::Slider::rotarySliderOutlineColourId, juce::Colour (0xff2a1238));
        look.setColour (juce::Slider::thumbColourId, cText);
        look.setColour (juce::Slider::textBoxTextColourId, cText);
        look.setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
        look.setColour (juce::Slider::trackColourId, cAccent);
        look.setColour (juce::ToggleButton::tickColourId, cAccent);
        look.setColour (juce::ToggleButton::textColourId, cText);
        look.setColour (juce::Label::textColourId, cText);
        look.setColour (juce::ComboBox::backgroundColourId, juce::Colour (0xff1f0f2b));
        look.setColour (juce::ComboBox::outlineColourId, cEdge);
        look.setColour (juce::ComboBox::textColourId, cText);
        look.setColour (juce::ComboBox::arrowColourId, cAccent2);
        look.setColour (juce::TextButton::buttonColourId, juce::Colour (0xff2a1238));
        look.setColour (juce::TextButton::textColourOffId, cText);
        look.setColour (juce::PopupMenu::backgroundColourId, juce::Colour (0xff1f0f2b));
        look.setColour (juce::PopupMenu::highlightedBackgroundColourId, cAccent);
        look.setColour (juce::PopupMenu::highlightedTextColourId, juce::Colours::black);
        setLookAndFeel (&look);

        addAndMakeVisible (piano); addAndMakeVisible (arpGrid); addAndMakeVisible (melGrid); addAndMakeVisible (dragMidi);
        for (int i = 0; i < numSlots; ++i) { pads[i] = std::make_unique<SlotPad> (proc, i); addAndMakeVisible (*pads[i]); }

        combo ("key", "KEY", keyNames); combo ("scale", "SCALE", scaleNames()); combo ("vibe", "VIBE", vibeNames);
        tog ("run", "RUN"); knob ("bpm", "BPM"); tog ("lock_chords", "Lock chords"); tog ("lock_mel", "Lock melody/arp");
        combo ("chord_mode", "CHORD MODE", { "Off", "Chord type", "In key (diatonic)" });
        combo ("chord_type", "TYPE", chordTypeNames());
        combo ("ext", "RICHNESS", { "Triad", "7th", "9th" });
        combo ("spread", "VOICING", { "Close", "Open", "Drop 2", "Wide" });
        knob ("inversion", "INVERSION"); knob ("octave", "OCTAVE"); knob ("strum", "STRUM ms"); knob ("humanize", "HUMANIZE");
        tog ("bass", "Add bass note");
        tog ("prog_on", "PROGRESSION ON"); tog ("prog_thru", "Let keys through");
        combo ("prog_len", "CHORDS", { "1", "2", "3", "4", "5", "6", "7", "8" });
        combo ("prog_bars", "BARS EACH", { "1", "2" });
        combo ("prog_oct", "OCTAVE", { "-1", "0", "+1", "+2" });
        tog ("arp_on", "ARP ON"); tog ("arp_latch", "Latch");
        combo ("arp_pat", "PATTERN", { "Up", "Down", "Up/Down", "Down/Up", "Random", "As played", "Chord" });
        combo ("arp_rate", "RATE", { "1/4", "1/8", "1/8T", "1/16", "1/16T", "1/32" });
        knob ("arp_oct", "OCTAVES"); knob ("arp_gate", "GATE"); knob ("arp_swing", "SWING");
        tog ("mel_on", "MELODY ON");
        combo ("mel_bars", "LENGTH", { "1 bar", "2 bars", "4 bars" }); combo ("mel_rate", "RATE", { "1/8", "1/16", "1/16T" });
        knob ("mel_dens", "DENSITY"); knob ("mel_range", "RANGE"); knob ("mel_base", "OCTAVE"); knob ("mel_gate", "GATE");
#if GL_SYNTH
        combo ("synth_wave", "PREVIEW SOUND", { "Saw", "Square", "Pluck" });
        knob ("synth_cutoff", "CUTOFF"); knob ("synth_rel", "RELEASE"); knob ("synth_vol", "VOLUME");
#endif
        for (auto* b : { &genBtn, &rollProg, &presetBtn, &rollMel, &saveMidi }) addAndMakeVisible (*b);
        genBtn.onClick = [this] { proc.generateVibe(); };
        rollProg.onClick = [this] { proc.rollChords(); };
        rollMel.onClick = [this] { proc.rerollMelody(); melGrid.page = 0; };
        presetBtn.onClick = [this] {
            juce::PopupMenu m; for (int i = 0; i < gl::numProgs; ++i) m.addItem (i + 1, gl::progs[i].name);
            m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (presetBtn), [this] (int r) { if (r > 0) proc.applyProgPreset (r - 1); });
        };
        saveMidi.onClick = [this] {
            chooser = std::make_shared<juce::FileChooser> ("Save the loop as a MIDI file", juce::File::getSpecialLocation (juce::File::userDesktopDirectory).getChildFile ("G33KY Logic loop.mid"), "*.mid");
            chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles | juce::FileBrowserComponent::warnAboutOverwriting,
                                  [this] (const juce::FileChooser& fc) { auto f = fc.getResult(); if (f != juce::File()) proc.writeMidiFile (f.withFileExtension ("mid")); });
        };
        for (int i = 0; i < 4; ++i)
        {
            pageBtn[i].setButtonText (juce::String (i + 1)); pageBtn[i].setClickingTogglesState (false);
            pageBtn[i].onClick = [this, i] { melGrid.page = i; melGrid.repaint(); updatePageButtons(); };
            addAndMakeVisible (pageBtn[i]);
        }
        chordLabel.setFont (juce::FontOptions (20.f, juce::Font::bold)); chordLabel.setColour (juce::Label::textColourId, cAccent2);
        addAndMakeVisible (chordLabel);
        noteLabel.setFont (juce::FontOptions (11.f)); noteLabel.setColour (juce::Label::textColourId, cText.withAlpha (0.55f));
        noteLabel.setText (GL_SYNTH ? "Synth version: plays a built-in preview sound. In Logic use the plain G33KY Logic in the MIDI FX slot with your own synth."
                                    : "MIDI FX: put this in the MIDI FX slot of a software-instrument track. The Synth version has a built-in sound for testing.",
                           juce::dontSendNotification);
        addAndMakeVisible (noteLabel);

        setSize (760, 800);
        startTimerHz (20);
    }
    ~GeekyEditor() override { stopTimer(); setLookAndFeel (nullptr); }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (cBg);
        g.setOpacity (0.9f); g.drawImageAt (glow, -11, -12); g.drawImageAt (glow, -11, -12); g.setOpacity (1.f);
        g.drawImage (logo, juce::Rectangle<float> (8.f, 6.f, 292.f, 114.f), juce::RectanglePlacement::centred);
        g.setColour (cAccent); g.fillRect (12, 124, getWidth() - 24, 2);
        panel (g, chordR, "CHORD"); panel (g, progR, "PROGRESSION"); panel (g, arpR, "ARP  (step grid: click to cycle off / note / accent / octave up)");
        panel (g, melR, "MELODY  (click: note / accent / off, drag up-down: pitch)");
        g.setColour (cText.withAlpha (0.5f)); g.setFont (juce::FontOptions (10.f));
        g.drawText ("STEPS", arpGrid.getX(), arpGrid.getY() - 12, 60, 11, juce::Justification::centredLeft);
        g.drawText ("STEPS", melGrid.getX(), melGrid.getY() - 12, 60, 11, juce::Justification::centredLeft);
    }

    void resized() override
    {
        place (*combos["key"], 310, 8, 60); place (*combos["scale"], 378, 8, 140);
        togs["run"]->b.setBounds (526, 22, 60, 24);
        knobs["bpm"]->l.setBounds (590, 8, 40, 14); knobs["bpm"]->s.setSliderStyle (juce::Slider::LinearHorizontal);
        knobs["bpm"]->s.setTextBoxStyle (juce::Slider::TextBoxRight, false, 42, 20); knobs["bpm"]->s.setBounds (590, 22, 160, 26);
        place (*combos["vibe"], 310, 62, 150); genBtn.setBounds (468, 76, 100, 28);
        togs["lock_chords"]->b.setBounds (576, 64, 96, 24); togs["lock_mel"]->b.setBounds (576, 90, 150, 24);

        chordR = { 12, 132, 365, 250 }; progR = { 383, 132, 365, 250 }; arpR = { 12, 388, 365, 250 }; melR = { 383, 388, 365, 250 };
        auto c = chordR.reduced (10, 0); int x0 = c.getX(), y0 = c.getY() + 30;
        place (*combos["chord_mode"], x0, y0, 168); place (*combos["chord_type"], x0 + 177, y0, 168);
        place (*combos["ext"], x0, y0 + 46, 168); place (*combos["spread"], x0 + 177, y0 + 46, 168);
        const char* ck[4] = { "inversion", "octave", "strum", "humanize" };
        for (int i = 0; i < 4; ++i) placeKnob (*knobs[ck[i]], x0 + i * 87, y0 + 96);
        togs["bass"]->b.setBounds (x0, y0 + 192, 200, 24);

        c = progR.reduced (10, 0); x0 = c.getX(); y0 = c.getY() + 30;
        togs["prog_on"]->b.setBounds (x0, y0, 160, 24); togs["prog_thru"]->b.setBounds (x0 + 175, y0, 170, 24);
        for (int i = 0; i < numSlots; ++i) pads[i]->setBounds (x0 + (i % 4) * 87, y0 + 30 + (i / 4) * 58, 82, 54);
        place (*combos["prog_len"], x0, y0 + 150, 64); place (*combos["prog_bars"], x0 + 70, y0 + 150, 64); place (*combos["prog_oct"], x0 + 140, y0 + 150, 64);
        presetBtn.setBounds (x0 + 212, y0 + 164, 64, 26); rollProg.setBounds (x0 + 281, y0 + 164, 64, 26);
        chordLabel.setBounds (x0, y0 + 194, 340, 26);

        c = arpR.reduced (10, 0); x0 = c.getX(); y0 = c.getY() + 30;
        togs["arp_on"]->b.setBounds (x0, y0, 110, 24); togs["arp_latch"]->b.setBounds (x0 + 120, y0, 100, 24);
        place (*combos["arp_pat"], x0, y0 + 28, 168); place (*combos["arp_rate"], x0 + 177, y0 + 28, 168);
        const char* ak[3] = { "arp_oct", "arp_gate", "arp_swing" };
        for (int i = 0; i < 3; ++i) placeKnob (*knobs[ak[i]], x0 + i * 87, y0 + 72);
        arpGrid.setBounds (x0, y0 + 176, 345, 34);

        c = melR.reduced (10, 0); x0 = c.getX(); y0 = c.getY() + 30;
        togs["mel_on"]->b.setBounds (x0, y0, 120, 24); rollMel.setBounds (x0 + 130, y0, 100, 24);
        for (int i = 0; i < 4; ++i) pageBtn[i].setBounds (x0 + 240 + i * 26, y0, 24, 24);
        place (*combos["mel_bars"], x0, y0 + 28, 168); place (*combos["mel_rate"], x0 + 177, y0 + 28, 168);
        const char* mk[4] = { "mel_dens", "mel_range", "mel_base", "mel_gate" };
        for (int i = 0; i < 4; ++i) placeKnob (*knobs[mk[i]], x0 + i * 87, y0 + 72);
        melGrid.setBounds (x0, y0 + 176, 345, 34);

        dragMidi.setBounds (12, 646, 200, 34); saveMidi.setBounds (220, 646, 120, 34);
#if GL_SYNTH
        place (*combos["synth_wave"], 352, 640, 100);
        placeSmall (*knobs["synth_cutoff"], 462, 630); placeSmall (*knobs["synth_rel"], 546, 630); placeSmall (*knobs["synth_vol"], 630, 630);
#endif
        noteLabel.setBounds (12, 684, getWidth() - 24, 14);
#if GL_SYNTH
        noteLabel.setVisible (false);
#endif
        piano.setBounds (12, 702, getWidth() - 24, 86);
        updatePageButtons();
    }

private:
    void panel (juce::Graphics& g, juce::Rectangle<int> r, const juce::String& title)
    {
        g.setColour (cPanel); g.fillRoundedRectangle (r.toFloat(), 8.f);
        g.setColour (cEdge); g.drawRoundedRectangle (r.toFloat(), 8.f, 1.f);
        g.setColour (cAccent); g.fillRect (r.getX() + 1, r.getY(), r.getWidth() - 2, 3);
        g.setColour (cAccent2); g.setFont (juce::FontOptions (title.length() > 14 ? 11.f : 16.f, juce::Font::bold));
        g.drawText (title, r.getX() + 12, r.getY() + 6, r.getWidth() - 20, 22, juce::Justification::centredLeft);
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
        k->s.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 60, 16);
        k->l.setText (name, juce::dontSendNotification); k->l.setJustificationType (juce::Justification::centred);
        k->l.setFont (juce::FontOptions (11.f, juce::Font::bold));
        addAndMakeVisible (k->s); addAndMakeVisible (k->l);
        k->a = std::make_unique<APVTS::SliderAttachment> (proc.state, id, k->s);
        knobs[id] = std::move (k);
    }
    void tog (const char* id, const char* name)
    {
        auto t = std::make_unique<Tog>();
        t->b.setButtonText (name); addAndMakeVisible (t->b);
        t->a = std::make_unique<APVTS::ButtonAttachment> (proc.state, id, t->b);
        togs[id] = std::move (t);
    }
    static void place (Combo& c, int x, int y, int w) { c.l.setBounds (x, y, w, 13); c.c.setBounds (x, y + 14, w, 26); }
    static void placeKnob (Knob& k, int x, int y) { k.l.setBounds (x, y, 80, 13); k.s.setBounds (x, y + 14, 80, 74); }
    static void placeSmall (Knob& k, int x, int y) { k.l.setBounds (x, y, 80, 12); k.s.setBounds (x, y + 12, 80, 58); }

    void updatePageButtons()
    {
        const int pages = melGrid.pages();
        if (melGrid.page >= pages) melGrid.page = 0;
        for (int i = 0; i < 4; ++i)
        {
            pageBtn[i].setVisible (i < pages && pages > 1);
            pageBtn[i].setColour (juce::TextButton::buttonColourId, i == melGrid.page ? cAccent.darker (0.3f) : juce::Colour (0xff2a1238));
            pageBtn[i].setColour (juce::TextButton::textColourOffId, i == melGrid.page ? juce::Colours::black : cText);
        }
    }

    void timerCallback() override
    {
        piano.repaint(); melGrid.repaint(); arpGrid.repaint();
        for (auto& p : pads) p->repaint();
        updatePageButtons();
        const auto notes = proc.soundingNotes();
        const auto nm = gl::chordName (notes);
        chordLabel.setText (nm.empty() ? (notes.empty() ? juce::String() : "(" + juce::String ((int) notes.size()) + " notes)") : "Now: " + juce::String (nm), juce::dontSendNotification);
    }

    GeekyProcessor& proc;
    juce::Image logo, glow;
    juce::LookAndFeel_V4 look;
    PianoStrip piano; ArpGrid arpGrid; MelGrid melGrid; DragMidi dragMidi;
    std::unique_ptr<SlotPad> pads[numSlots];
    std::map<juce::String, std::unique_ptr<Combo>> combos;
    std::map<juce::String, std::unique_ptr<Knob>> knobs;
    std::map<juce::String, std::unique_ptr<Tog>> togs;
    juce::TextButton genBtn { "GENERATE" }, rollProg { "Roll new" }, presetBtn { "Presets" }, rollMel { "Generate" }, saveMidi { "Save MIDI..." }, pageBtn[4];
    juce::Label chordLabel, noteLabel;
    std::shared_ptr<juce::FileChooser> chooser;
    juce::Rectangle<int> chordR, progR, arpR, melR;
};

juce::AudioProcessorEditor* GeekyProcessor::createEditor() { return new GeekyEditor (*this); }

#ifndef GL_TEST
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new GeekyProcessor(); }
#endif
