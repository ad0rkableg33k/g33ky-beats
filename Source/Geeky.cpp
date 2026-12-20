#include <juce_audio_utils/juce_audio_utils.h>
#include <BinaryData.h>
#include "MidiEngine.h"
#include <atomic>
#include <deque>

namespace
{
// ---- theme (change these when the real logo/colors arrive) ----
const juce::Colour cBg (0xff08030a), cPanel (0xff160a1f), cEdge (0xff4a1a60), cAccent (0xffff2fa8), cAccent2 (0xffff7ad1), cText (0xffeadff2);

const juce::StringArray keyNames { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
juce::StringArray scaleNames() { juce::StringArray s; for (int i = 0; i < gl::numScales; ++i) s.add (gl::scales[i].name); return s; }
juce::StringArray chordTypeNames() { juce::StringArray s; for (int i = 0; i < gl::numChordDefs; ++i) s.add (gl::chordDefs[i].name); return s; }
juce::StringArray progNames() { juce::StringArray s; for (int i = 0; i < gl::numProgs; ++i) s.add (gl::progs[i].name); s.add ("Random (roll new)"); return s; }
const double arpRates[] = { 1.0, 0.5, 1.0 / 3.0, 0.25, 1.0 / 6.0, 0.125 };
const double melRates[] = { 0.5, 0.25, 1.0 / 6.0 };
const int melBarsOpt[] = { 1, 2, 4 };
}

class GeekyProcessor : public juce::AudioProcessor
{
public:
    using APVTS = juce::AudioProcessorValueTreeState;

    GeekyProcessor()
        : AudioProcessor (BusesProperties()),
          state (*this, nullptr, "G33KYLOGIC", layout())
    {
        auto g = [this] (const char* id) { return state.getRawParameterValue (id); };
        pKey = g ("key"); pScale = g ("scale"); pChordMode = g ("chord_mode"); pChordType = g ("chord_type"); pExt = g ("ext");
        pInv = g ("inversion"); pSpread = g ("spread"); pOct = g ("octave"); pBass = g ("bass"); pStrum = g ("strum");
        pStrumDir = g ("strum_dir"); pHum = g ("humanize"); pVelHum = g ("vel_hum");
        pProgOn = g ("prog_on"); pProgPre = g ("prog_pre"); pProgBars = g ("prog_bars"); pProgThru = g ("prog_thru");
        pProgOct = g ("prog_oct"); pProgSeed = g ("prog_seed");
        pArpOn = g ("arp_on"); pArpPat = g ("arp_pat"); pArpRate = g ("arp_rate"); pArpOct = g ("arp_oct");
        pGate = g ("arp_gate"); pSwing = g ("arp_swing"); pLatch = g ("arp_latch");
        pMelOn = g ("mel_on"); pMelSeed = g ("mel_seed"); pMelDens = g ("mel_dens"); pMelRange = g ("mel_range");
        pMelBase = g ("mel_base"); pMelBars = g ("mel_bars"); pMelRate = g ("mel_rate"); pMelGate = g ("mel_gate");
        pRun = g ("run"); pBpm = g ("bpm");
        for (auto& c : cnt) c = 0;
        for (auto& c : genOn) c = 0;
    }

    static APVTS::ParameterLayout layout()
    {
        APVTS::ParameterLayout l;
        auto choice = [&] (const char* id, const char* name, const juce::StringArray& items, int def) {
            l.add (std::make_unique<juce::AudioParameterChoice> (juce::ParameterID { id, 1 }, name, items, def)); };
        auto integer = [&] (const char* id, const char* name, int lo, int hi, int def) {
            l.add (std::make_unique<juce::AudioParameterInt> (juce::ParameterID { id, 1 }, name, lo, hi, def)); };
        auto flt = [&] (const char* id, const char* name, float lo, float hi, float def, int dec) {
            l.add (std::make_unique<juce::AudioParameterFloat> (juce::ParameterID { id, 1 }, name, juce::NormalisableRange<float> (lo, hi), def,
                   juce::AudioParameterFloatAttributes().withStringFromValueFunction ([dec] (float v, int) { return juce::String (v, dec); }))); };
        auto flag = [&] (const char* id, const char* name, bool def) {
            l.add (std::make_unique<juce::AudioParameterBool> (juce::ParameterID { id, 1 }, name, def)); };

        choice ("key", "Key", keyNames, 0);
        choice ("scale", "Scale", scaleNames(), 0);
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
        choice ("prog_pre", "Progression preset", progNames(), 0);
        choice ("prog_bars", "Bars per chord", { "1", "2" }, 0);
        flag ("prog_thru", "Keys pass through", false);
        integer ("prog_oct", "Progression octave", -1, 2, 0);
        integer ("prog_seed", "Progression seed", 1, 99999, 1);

        flag ("arp_on", "Arp", false);
        choice ("arp_pat", "Arp pattern", { "Up", "Down", "Up/Down", "Down/Up", "Random", "As played", "Chord" }, 0);
        choice ("arp_rate", "Arp rate", { "1/4", "1/8", "1/8T", "1/16", "1/16T", "1/32" }, 3);
        integer ("arp_oct", "Arp octaves", 1, 4, 1);
        flt ("arp_gate", "Arp gate", 0.1f, 1.f, 0.7f, 2);
        flt ("arp_swing", "Arp swing", 0.f, 1.f, 0.f, 2);
        flag ("arp_latch", "Arp latch", false);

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
        return l;
    }

    // ------------------------------------------------------------ state
    struct P
    {
        int key, scale, chordMode, chordType, ext, inv, spread, oct, strumDir, progPre, progBars, progOct, progSeed;
        int arpPat, arpRate, arpOct, melSeed, melRange, melBase, melBars, melRate;
        bool bass, progOn, progThru, arpOn, latch, melOn, run;
        float strum, hum, velHum, gate, swing, melDens, melGate, bpm;
        bool structEq (const P& o) const
        {
            return key == o.key && scale == o.scale && chordMode == o.chordMode && chordType == o.chordType && ext == o.ext && inv == o.inv
                && spread == o.spread && oct == o.oct && bass == o.bass && progOn == o.progOn && progPre == o.progPre && progBars == o.progBars
                && progOct == o.progOct && progSeed == o.progSeed && arpOn == o.arpOn && latch == o.latch;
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
        p.progOn = pProgOn->load() > 0.5f; p.progPre = gi (pProgPre); p.progBars = gi (pProgBars) == 0 ? 1 : 2; p.progThru = pProgThru->load() > 0.5f;
        p.progOct = gi (pProgOct); p.progSeed = gi (pProgSeed);
        p.arpOn = pArpOn->load() > 0.5f; p.arpPat = gi (pArpPat); p.arpRate = gi (pArpRate); p.arpOct = gi (pArpOct);
        p.gate = pGate->load(); p.swing = pSwing->load(); p.latch = pLatch->load() > 0.5f;
        p.melOn = pMelOn->load() > 0.5f; p.melSeed = gi (pMelSeed); p.melDens = pMelDens->load(); p.melRange = gi (pMelRange);
        p.melBase = gi (pMelBase); p.melBars = melBarsOpt[juce::jlimit (0, 2, gi (pMelBars))]; p.melRate = gi (pMelRate); p.melGate = pMelGate->load();
        p.run = pRun->load() > 0.5f; p.bpm = pBpm->load();
        return p;
    }

    struct Out { int note; bool emitted = false; };
    struct Entry { int id = 0; bool prog = false; bool down = true; int src = 0; int degree = 1; int vel = 100; int ch = 1; std::vector<Out> outs; };
    struct Pending { int64_t t; int note, vel, ch; bool on; int entry, outIdx; };

    // ------------------------------------------------------------ audio / midi
    void prepareToPlay (double sr, int) override { rate = sr; hardReset(); }
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout&) const override { return true; }

    void hardReset()
    {
        entries.clear(); q.clear(); heldOrder.clear();
        for (auto& c : cnt) c = 0;
        for (auto& c : genOn) c = 0;
        now = 0; ownPos = 0; wasHostPlaying = false; progK = -1; haveLast = false; shownLo = shownHi = 0;
        melDirty = true; arpDirty = true;
    }

    int64_t nowAbs (int pos) const { return now + pos; }

    void schedule (int64_t t, int note, int vel, int ch, bool on, int entry, int outIdx)
    {
        q.push_back ({ t, note, vel, ch, on, entry, outIdx });
    }

    // Immediately (block position pos) switch off everything that is sounding, drop everything queued.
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

    // Stop arp/melody notes only (transport stop, melody off, rebuild).
    void flushGenerated (int pos)
    {
        q.erase (std::remove_if (q.begin(), q.end(), [] (const Pending& p) { return p.entry < 0; }), q.end());
        for (int n = 0; n < 128; ++n)
            for (int k = 0; k < genOn[n]; ++k) schedule (nowAbs (pos), n, 0, 1, false, -1, 0);
    }

    std::vector<int> buildOuts (const Entry& e, const P& p)
    {
        std::vector<int> v;
        const int n = gl::scales[p.scale].n;
        int root = e.src;
        gl::Voicing vo { p.inv, p.spread, p.oct, p.bass };
        if (e.prog)
        {
            const int idx = (e.degree - 1) + p.progOct * n;
            v = gl::diatonicChord (p.key, p.scale, idx, p.ext);
            root = v.front();
        }
        else if (p.chordMode == 0) v = { e.src };
        else if (p.chordMode == 1) v = gl::typedChord (e.src, p.chordType);
        else
        {
            const int idx = gl::scaleIndexOf (p.key, p.scale, e.src);
            const int shift = 12 * (int) std::lround ((e.src - gl::scaleNote (p.key, p.scale, idx)) / 12.0);
            v = gl::diatonicChord (p.key, p.scale, idx, p.ext);
            for (auto& x : v) x += shift;
            root = v.front();
        }
        if (v.size() > 1 || p.bass) gl::applyVoicing (v, vo, root);
        else if (v.size() == 1 && p.oct != 0 && (e.prog || p.chordMode != 0)) { v[0] += 12 * p.oct; }
        return v;
    }

    void emitEntry (Entry& e, int64_t t0, const P& p)
    {
        const int cntN = (int) e.outs.size();
        static int altFlip = 0;
        bool up = p.strumDir == 0 || (p.strumDir == 2 && (altFlip++ % 2 == 0));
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

    Entry* addEntry (bool prog, int src, int degree, int vel, int ch, int pos, const P& p)
    {
        Entry e; e.id = ++nextId; e.prog = prog; e.src = src; e.degree = degree; e.vel = vel; e.ch = ch;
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
            if (! e.prog && ! e.down && ! p.arpOn) { heldOrder.erase (std::remove (heldOrder.begin(), heldOrder.end(), e.id), heldOrder.end()); entries.erase (entries.begin() + (long) i); continue; }
            e.outs.clear();
            for (int n : buildOuts (e, p)) e.outs.push_back ({ n, false });
            if (! p.arpOn) emitEntry (e, t, p);
            ++i;
        }
        if (! p.progOn) { for (size_t i = 0; i < entries.size();) if (entries[i].prog) { removeEntry (entries[i].id, t, true); } else ++i; progK = -1; }
        arpDirty = true; melDirty = true;
    }

    void handleInput (const juce::MidiMessage& m, int pos, const P& p, juce::MidiBuffer& out, bool playing)
    {
        if (m.isNoteOn())
        {
            if (p.progOn && ! p.progThru) return;   // keys are ignored while a progression plays (unless pass-through is on)
            if (p.arpOn && p.latch)
            {
                bool anyDown = false;
                for (auto& e : entries) if (! e.prog && e.down) anyDown = true;
                if (! anyDown)
                {
                    for (size_t i = 0; i < entries.size();)
                    {
                        if (! entries[i].prog) removeEntry (entries[i].id, nowAbs (pos), true);
                        else ++i;
                    }
                }
            }
            const bool wasEmpty = liveHeldCount() == 0;
            // pass-through keys while progression plays: play the note as-is
            if (p.progOn && p.progThru)
            {
                Entry e; e.id = ++nextId; e.src = m.getNoteNumber(); e.vel = m.getVelocity(); e.ch = m.getChannel();
                e.outs.push_back ({ e.src, false });
                entries.push_back (e); heldOrder.push_back (e.id); arpDirty = true;
                if (! p.arpOn) schedule (nowAbs (pos), e.src, e.vel, e.ch, true, e.id, 0);
                return;
            }
            addEntry (false, m.getNoteNumber(), 1, m.getVelocity(), m.getChannel(), pos, p);
            if (p.arpOn && wasEmpty && ! playing && ! p.run) { ownPos = -(double) pos / spq; ownReset = true; }
        }
        else if (m.isNoteOff())
        {
            for (auto& e : entries)
                if (! e.prog && e.src == m.getNoteNumber() && e.down)
                {
                    e.down = false;
                    if (p.arpOn && p.latch) { /* stays in the arp until the next press */ }
                    else removeEntry (e.id, nowAbs (pos), true);
                    break;
                }
        }
        else if (m.isAllNotesOff() || m.isAllSoundOff())
        {
            flushAll (out, pos);
            out.addEvent (m, pos);
        }
        else out.addEvent (m, pos);   // CC, pitch bend, aftertouch... pass through untouched
    }

    int liveHeldCount() const { int c = 0; for (auto& e : entries) if (! e.prog && e.down) ++c; return c; }

    double posAt (int s) const { return (hostPlaying ? hostPpq : ownPos) + (double) s / spq; }

    // ------------------------------------------------------------ grid generators
    void genProg (int a, int b, const P& p)
    {
        if (! p.progOn || ! clockOn) return;
        const auto degs = gl::progressionDegrees (p.progPre >= gl::numProgs ? -1 : p.progPre, (uint32_t) p.progSeed, p.scale);
        const double lenQ = 4.0 * p.progBars;
        const double p0 = posAt (a), p1 = posAt (b);
        auto change = [&] (long long k, int sample)
        {
            const auto t = nowAbs (sample);
            for (size_t i = 0; i < entries.size();) if (entries[i].prog) removeEntry (entries[i].id, t, true); else ++i;
            const int deg = degs[(size_t) (((k % (long long) degs.size()) + (long long) degs.size()) % (long long) degs.size())];
            addEntry (true, 0, deg, 100, 1, sample, p);
            progK = k;
        };
        const long long kStart = (long long) std::floor (p0 / lenQ + 1e-9);
        if (kStart != progK) change (kStart, a);
        const long long kNext = kStart + 1;
        const double tB = (double) kNext * lenQ;
        if (tB < p1 - 1e-9) change (kNext, a + (int) std::lround ((tB - p0) * spq));
    }

    void genArp (int a, int b, const P& p)
    {
        if (entries.empty()) arpStart = -1;
        if (! p.arpOn) return;
        if (arpDirty) rebuildArpSeq (p);
        if (arpSeq.empty() && p.arpPat != 6) return;
        if (p.arpPat == 6 && arpNotes.empty()) return;
        if (! hostPlaying && liveAndProgCount() == 0) return;
        const double L = arpRates[juce::jlimit (0, 5, p.arpRate)];
        const double p0 = posAt (a), p1 = posAt (b);
        const long long kLo = (long long) std::ceil (p0 / L - 1e-9), kHi = (long long) std::ceil (p1 / L - 1e-9);
        if (arpStart < 0) arpStart = kLo;
        for (long long k = kLo; k < kHi; ++k)
        {
            double t = (double) nowAbs (a) + ((double) k * L - p0) * spq;
            if (k & 1) t += (double) p.swing * 0.33 * L * spq;
            const int64_t ti = (int64_t) std::llround (t);
            const int64_t to = ti + (int64_t) std::llround (std::max (0.05, (double) p.gate) * L * spq);
            std::vector<int> notes;
            if (p.arpPat == 6) notes = arpNotes;
            else if (p.arpPat == 4) notes.push_back (arpSeq[(size_t) (rng.nextInt() & 0x7fffffff) % arpSeq.size()]);
            else { const long long m = (long long) arpSeq.size(), j = k - arpStart; notes.push_back (arpSeq[(size_t) (((j % m) + m) % m)]); }
            for (int n : notes)
            {
                schedule (ti, n, arpVel, 1, true, -1, 0);
                schedule (std::max (ti + 1, to), n, 0, 1, false, -1, 0);
            }
        }
    }

    int liveAndProgCount() const { return (int) entries.size(); }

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

    void genMelody (int a, int b, const P& p)
    {
        if (! p.melOn || ! clockOn) return;
        const double L = melRates[juce::jlimit (0, 2, p.melRate)];
        const int total = (int) std::lround (p.melBars * 4.0 / L);
        if (melDirty || (int) melPat.size() != total)
        {
            melPat = gl::generateMelody ((uint32_t) p.melSeed, total, (int) std::lround (1.0 / L), p.melDens, p.melRange, p.melBase, p.scale);
            melDirty = false;
        }
        const double p0 = posAt (a), p1 = posAt (b);
        const long long kLo = (long long) std::ceil (p0 / L - 1e-9), kHi = (long long) std::ceil (p1 / L - 1e-9);
        for (long long k = kLo; k < kHi; ++k)
        {
            const int si = (int) (((k % total) + total) % total);
            const auto& st = melPat[(size_t) si];
            if (st.idx == -9999) continue;
            const int note = gl::scaleNote (p.key, p.scale, st.idx);
            if (note < 0 || note > 127) continue;
            const int64_t ti = (int64_t) std::llround ((double) nowAbs (a) + ((double) k * L - p0) * spq);
            const int64_t to = ti + (int64_t) std::llround (st.len * L * p.melGate * spq);
            const int vel = (si % (int) std::lround (1.0 / L)) == 0 ? 105 : 85;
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

        const bool transportJump = hostPlaying && (! wasHostPlaying || std::abs (hostPpq - expectedPpq) > 0.1);
        if (wasHostPlaying && ! hostPlaying) { flushGenerated (0); for (size_t i = 0; i < entries.size();) if (entries[i].prog) removeEntry (entries[i].id, now, true); else ++i; progK = -1; }
        if (transportJump) { flushGenerated (0); progK = -1; arpStart = -1; }
        wasHostPlaying = hostPlaying;
        ownReset = false;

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

        // emit what is due in this block
        std::stable_sort (q.begin(), q.end(), [] (const Pending& x, const Pending& y) { return x.t != y.t ? x.t < y.t : (! x.on && y.on); });
        size_t used = 0;
        for (; used < q.size() && q[used].t < now + n; ++used)
        {
            const auto& e = q[used];
            const int pos = (int) juce::jlimit<int64_t> (0, n - 1, e.t - now);
            if (e.on)
            {
                ++cnt[e.note]; if (e.entry < 0) ++genOn[e.note];
                for (auto& en : entries) if (en.id == e.entry && e.outIdx < (int) en.outs.size()) en.outs[(size_t) e.outIdx].emitted = true;
                midi.addEvent (juce::MidiMessage::noteOn (juce::jlimit (1, 16, e.ch), e.note, (juce::uint8) juce::jlimit (1, 127, e.vel)), pos);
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
    }

    // ------------------------------------------------------------ plugin plumbing
    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return "G33KY Logic"; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return true; }
    bool isMidiEffect() const override { return true; }
    double getTailLengthSeconds() const override { return 0.0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}
    void getStateInformation (juce::MemoryBlock& out) override { if (auto xml = state.copyState().createXml()) copyXmlToBinary (*xml, out); }
    void setStateInformation (const void* d, int s) override
    {
        if (auto xml = getXmlFromBinary (d, s)) if (xml->hasTagName (state.state.getType())) state.replaceState (juce::ValueTree::fromXml (*xml));
    }

    std::vector<int> soundingNotes() const
    {
        std::vector<int> v; const auto lo = shownLo.load(), hi = shownHi.load();
        for (int i = 0; i < 64; ++i) { if (lo & (1ull << i)) v.push_back (i); if (hi & (1ull << i)) v.push_back (i + 64); }
        return v;
    }

    APVTS state;
    std::atomic<uint64_t> shownLo { 0 }, shownHi { 0 };

private:
    double rate = 44100.0, spq = 22050.0, ownPos = 0.0, hostPpq = 0.0, expectedPpq = 0.0;
    bool hostPlaying = false, wasHostPlaying = false, clockOn = false, ownReset = false, haveLast = false, arpDirty = true, melDirty = true;
    int64_t now = 0; int nextId = 0; long long progK = -1; int arpVel = 100; long long arpStart = -1;
    int cnt[128], genOn[128];
    P lastP {};
    std::vector<Entry> entries; std::vector<int> heldOrder; std::vector<Pending> q;
    std::vector<int> arpSeq, arpNotes; std::vector<gl::MelStep> melPat;
    juce::Random rng { 1234 };
    std::atomic<float> *pKey, *pScale, *pChordMode, *pChordType, *pExt, *pInv, *pSpread, *pOct, *pBass, *pStrum, *pStrumDir, *pHum, *pVelHum,
        *pProgOn, *pProgPre, *pProgBars, *pProgThru, *pProgOct, *pProgSeed, *pArpOn, *pArpPat, *pArpRate, *pArpOct, *pGate, *pSwing, *pLatch,
        *pMelOn, *pMelSeed, *pMelDens, *pMelRange, *pMelBase, *pMelBars, *pMelRate, *pMelGate, *pRun, *pBpm;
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
        const int lo = 36, hi = 96;   // C2..C7
        int whites = 0; for (int n = lo; n <= hi; ++n) if (! juce::MidiMessage::isMidiNoteBlack (n)) ++whites;
        const float ww = (float) getWidth() / (float) whites, h = (float) getHeight();
        float x = 0;
        for (int n = lo; n <= hi; ++n)
            if (! juce::MidiMessage::isMidiNoteBlack (n))
            {
                g.setColour (isOn (n) ? cAccent : juce::Colour (0xffe6dff0)); g.fillRect (x + 0.5f, 0.f, ww - 1.f, h);
                x += ww;
            }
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

class GeekyEditor : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    using APVTS = juce::AudioProcessorValueTreeState;
    struct Knob { juce::Slider s; juce::Label l; std::unique_ptr<APVTS::SliderAttachment> a; };
    struct Combo { juce::ComboBox c; juce::Label l; std::unique_ptr<APVTS::ComboBoxAttachment> a; };
    struct Tog { juce::ToggleButton b; std::unique_ptr<APVTS::ButtonAttachment> a; };

    explicit GeekyEditor (GeekyProcessor& p) : AudioProcessorEditor (p), proc (p), piano (p)
    {
        logo = juce::ImageCache::getFromMemory (BinaryData::geeky_plugin_png, BinaryData::geeky_plugin_pngSize);
        look.setColourScheme (juce::LookAndFeel_V4::getMidnightColourScheme());
        look.setColour (juce::Slider::rotarySliderFillColourId, cAccent);
        look.setColour (juce::Slider::rotarySliderOutlineColourId, juce::Colour (0xff2a1238));
        look.setColour (juce::Slider::thumbColourId, cText);
        look.setColour (juce::Slider::textBoxTextColourId, cText);
        look.setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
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

        addAndMakeVisible (piano);

        // header
        combo ("key", "KEY", keyNames); combo ("scale", "SCALE", scaleNames());
        tog ("run", "RUN (own clock)");
        knob ("bpm", "BPM", true, 60);
        // chord
        combo ("chord_mode", "CHORD MODE", { "Off", "Chord type", "In key (diatonic)" });
        combo ("chord_type", "TYPE", chordTypeNames());
        combo ("ext", "RICHNESS", { "Triad", "7th", "9th" });
        combo ("spread", "VOICING", { "Close", "Open", "Drop 2", "Wide" });
        knob ("inversion", "INVERSION"); knob ("octave", "OCTAVE"); knob ("strum", "STRUM ms"); knob ("humanize", "HUMANIZE");
        tog ("bass", "Add bass note");
        // progression
        tog ("prog_on", "PROGRESSION ON"); tog ("prog_thru", "Let keys through");
        combo ("prog_pre", "PRESET", progNames()); combo ("prog_bars", "BARS PER CHORD", { "1", "2" });
        knob ("prog_oct", "OCTAVE");
        // arp
        tog ("arp_on", "ARP ON"); tog ("arp_latch", "Latch");
        combo ("arp_pat", "PATTERN", { "Up", "Down", "Up/Down", "Down/Up", "Random", "As played", "Chord" });
        combo ("arp_rate", "RATE", { "1/4", "1/8", "1/8T", "1/16", "1/16T", "1/32" });
        knob ("arp_oct", "OCTAVES"); knob ("arp_gate", "GATE"); knob ("arp_swing", "SWING");
        // melody
        tog ("mel_on", "MELODY ON");
        combo ("mel_bars", "LENGTH", { "1 bar", "2 bars", "4 bars" }); combo ("mel_rate", "RATE", { "1/8", "1/16", "1/16T" });
        knob ("mel_dens", "DENSITY"); knob ("mel_range", "RANGE"); knob ("mel_base", "OCTAVE"); knob ("mel_gate", "GATE");

        for (auto* b : { &rollProg, &rollMel })
        { addAndMakeVisible (*b); }
        rollProg.onClick = [this] { rollSeed ("prog_seed"); if (auto* pp = proc.state.getParameter ("prog_pre")) pp->setValueNotifyingHost (1.0f); };
        rollMel.onClick = [this] { rollSeed ("mel_seed"); };

        chordLabel.setFont (juce::FontOptions (22.f, juce::Font::bold)); chordLabel.setColour (juce::Label::textColourId, cAccent2);
        chordLabel.setJustificationType (juce::Justification::centredLeft);
        addAndMakeVisible (chordLabel);

        setSize (760, 700);
        startTimerHz (20);
    }
    ~GeekyEditor() override { stopTimer(); setLookAndFeel (nullptr); }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (cBg);
        g.drawImage (logo, juce::Rectangle<float> (10.f, 6.f, 96.f, 102.f), juce::RectanglePlacement::centred);
        g.setColour (cAccent2); g.setFont (juce::FontOptions (34.f, juce::Font::bold));
        g.drawText ("G33KY LOGIC", 116, 14, 260, 40, juce::Justification::centredLeft);
        g.setColour (cText.withAlpha (0.6f)); g.setFont (juce::FontOptions (13.f));
        g.drawText ("chords  /  melody  /  arp", 118, 54, 260, 20, juce::Justification::centredLeft);
        g.setColour (cAccent); g.fillRect (12, 118, getWidth() - 24, 2);
        panel (g, chordR, "CHORD"); panel (g, progR, "PROGRESSION"); panel (g, arpR, "ARP"); panel (g, melR, "MELODY");
    }

    void resized() override
    {
        // header
        place (*combos["key"], 380, 12, 70); place (*combos["scale"], 460, 12, 150);
        togs["run"]->b.setBounds (620, 12, 130, 24);
        knobs["bpm"]->l.setBounds (380, 62, 40, 14); knobs["bpm"]->s.setSliderStyle (juce::Slider::LinearHorizontal);
        knobs["bpm"]->s.setTextBoxStyle (juce::Slider::TextBoxRight, false, 44, 20); knobs["bpm"]->s.setBounds (420, 56, 330, 26);

        chordR = { 12, 128, 365, 250 }; progR = { 383, 128, 365, 250 }; arpR = { 12, 386, 365, 210 }; melR = { 383, 386, 365, 210 };
        // chord
        auto c = chordR.reduced (10, 0); const int x0 = c.getX(), y0 = c.getY() + 30;
        place (*combos["chord_mode"], x0, y0, 168); place (*combos["chord_type"], x0 + 177, y0, 168);
        place (*combos["ext"], x0, y0 + 46, 168); place (*combos["spread"], x0 + 177, y0 + 46, 168);
        const char* ck[4] = { "inversion", "octave", "strum", "humanize" };
        for (int i = 0; i < 4; ++i) placeKnob (*knobs[ck[i]], x0 + i * 87, y0 + 96);
        togs["bass"]->b.setBounds (x0, y0 + 192, 200, 24);
        // progression
        c = progR.reduced (10, 0); const int px = c.getX(), py = c.getY() + 30;
        togs["prog_on"]->b.setBounds (px, py, 160, 24); togs["prog_thru"]->b.setBounds (px + 175, py, 170, 24);
        place (*combos["prog_pre"], px, py + 32, 250); rollProg.setBounds (px + 258, py + 50, 88, 24);
        place (*combos["prog_bars"], px, py + 80, 168); placeKnob (*knobs["prog_oct"], px + 177, py + 80);
        chordLabel.setBounds (px, py + 170, 340, 30);
        // arp
        c = arpR.reduced (10, 0); const int ax = c.getX(), ay = c.getY() + 30;
        togs["arp_on"]->b.setBounds (ax, ay, 110, 24); togs["arp_latch"]->b.setBounds (ax + 120, ay, 100, 24);
        place (*combos["arp_pat"], ax, ay + 28, 168); place (*combos["arp_rate"], ax + 177, ay + 28, 168);
        const char* ak[3] = { "arp_oct", "arp_gate", "arp_swing" };
        for (int i = 0; i < 3; ++i) placeKnob (*knobs[ak[i]], ax + i * 87, ay + 76);
        // melody
        c = melR.reduced (10, 0); const int mx = c.getX(), my = c.getY() + 30;
        togs["mel_on"]->b.setBounds (mx, my, 120, 24); rollMel.setBounds (mx + 130, my, 110, 24);
        place (*combos["mel_bars"], mx, my + 28, 168); place (*combos["mel_rate"], mx + 177, my + 28, 168);
        const char* mk[4] = { "mel_dens", "mel_range", "mel_base", "mel_gate" };
        for (int i = 0; i < 4; ++i) placeKnob (*knobs[mk[i]], mx + i * 87, my + 76);

        piano.setBounds (12, 606, getWidth() - 24, 82);
    }

private:
    void panel (juce::Graphics& g, juce::Rectangle<int> r, const juce::String& title)
    {
        g.setColour (cPanel); g.fillRoundedRectangle (r.toFloat(), 8.f);
        g.setColour (cEdge); g.drawRoundedRectangle (r.toFloat(), 8.f, 1.f);
        g.setColour (cAccent); g.fillRect (r.getX() + 1, r.getY(), r.getWidth() - 2, 3);
        g.setColour (cAccent2); g.setFont (juce::FontOptions (16.f, juce::Font::bold));
        g.drawText (title, r.getX() + 12, r.getY() + 6, 200, 22, juce::Justification::centredLeft);
    }
    void combo (const char* id, const char* name, const juce::StringArray& items)
    {
        auto c = std::make_unique<Combo>();
        c->c.addItemList (items, 1); addAndMakeVisible (c->c);
        c->l.setText (name, juce::dontSendNotification); c->l.setFont (juce::FontOptions (11.f, juce::Font::bold)); addAndMakeVisible (c->l);
        c->a = std::make_unique<APVTS::ComboBoxAttachment> (proc.state, id, c->c);
        combos[id] = std::move (c);
    }
    void knob (const char* id, const char* name, bool linear = false, int tb = 60)
    {
        auto k = std::make_unique<Knob>();
        k->s.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
        k->s.setTextBoxStyle (juce::Slider::TextBoxBelow, false, tb, 16);
        k->l.setText (name, juce::dontSendNotification); k->l.setJustificationType (juce::Justification::centred);
        k->l.setFont (juce::FontOptions (11.f, juce::Font::bold));
        addAndMakeVisible (k->s); addAndMakeVisible (k->l);
        k->a = std::make_unique<APVTS::SliderAttachment> (proc.state, id, k->s);
        (void) linear;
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

    void rollSeed (const char* id)
    {
        if (auto* pp = proc.state.getParameter (id))
            pp->setValueNotifyingHost (pp->convertTo0to1 ((float) (1 + juce::Random::getSystemRandom().nextInt (99999))));
    }

    void timerCallback() override
    {
        piano.repaint();
        std::vector<int> notes = proc.soundingNotes();
        const auto nm = gl::chordName (notes);
        chordLabel.setText (nm.empty() ? (notes.empty() ? juce::String() : juce::String ("(" + juce::String ((int) notes.size()) + " notes)")) : "Now: " + juce::String (nm), juce::dontSendNotification);
    }

    GeekyProcessor& proc;
    juce::Image logo;
    juce::LookAndFeel_V4 look;
    PianoStrip piano;
    std::map<juce::String, std::unique_ptr<Combo>> combos;
    std::map<juce::String, std::unique_ptr<Knob>> knobs;
    std::map<juce::String, std::unique_ptr<Tog>> togs;
    juce::TextButton rollProg { "Roll new" }, rollMel { "Generate" };
    juce::Label chordLabel;
    juce::Rectangle<int> chordR, progR, arpR, melR;
};

juce::AudioProcessorEditor* GeekyProcessor::createEditor() { return new GeekyEditor (*this); }

#ifndef GL_TEST
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new GeekyProcessor(); }
#endif
