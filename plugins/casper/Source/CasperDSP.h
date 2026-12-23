#pragma once
// Ca$per Logic DSP core. Plain C++ (no JUCE) so it can be tested standalone.
// Signal flow (per voice, stereo until the crossover):
//   unison osc (morph + ECTOPLASM FM, PUNCH pitch drop) + CLICK
//   -> 120 Hz LR4 crossover
//      low  (< 120 Hz): mono sum, untouched by everything below except the amp/possess/clip stage
//      high (> 120 Hz): POLTERGEIST (distortion/comb) -> resonant LP (+WRAITH wobble) -> amp
//   -> POSSESS ducker -> soft clipper

#include <cmath>
#include <cstdint>
#include <algorithm>
#include <vector>

namespace casper
{

constexpr double kPi = 3.14159265358979323846;
constexpr float  kCrossoverHz = 120.f;

// Scale tables (semitones from key). Index matches the "Scale" choice parameter.
struct ScaleDef { const char* name; std::vector<int> steps; };
inline const std::vector<ScaleDef>& scaleTable()
{
    static const std::vector<ScaleDef> t {
        { "Chromatic",      { 0,1,2,3,4,5,6,7,8,9,10,11 } },
        { "Major",          { 0,2,4,5,7,9,11 } },
        { "Minor",          { 0,2,3,5,7,8,10 } },
        { "Dorian",         { 0,2,3,5,7,9,10 } },
        { "Phrygian",       { 0,1,3,5,7,8,10 } },
        { "Harmonic Minor", { 0,2,3,5,7,8,11 } },
    };
    return t;
}

// The full parameter set the DSP reads. The JUCE layer fills this from the APVTS.
struct Params
{
    // Header / voice
    int   key = 9;             // 0 = C ... 11 = B
    int   scale = 0;           // index into scaleTable()
    bool  scaleLock = false;
    float glideMs = 0.f;       // HAUNT, 0..500
    bool  legato = false;      // HAUNT legato: glide without retrigger

    // Module 1: oscillator and punch
    float morph = 0.f;         // 0 sine, 1/3 triangle, 2/3 rounded saw, 1 square
    float ecto = 0.f;          // ECTOPLASM FM amount 0..1
    float ectoRatio = 2.f;     // secondary oscillator ratio
    float punch = 0.f;         // PUNCH semitones 0..24
    float punchDecayMs = 40.f; // 5..150
    float click = 0.f;         // CLICK level 0..1

    // Module 2: crossover + POLTERGEIST + WIDE GHOST + filter
    float wideGhost = 0.f;     // detune of the unison voices 0..1 (0..15 cents)
    int   polMode = 0;         // 0 Tube, 1 Hard Clip, 2 Wavefold, 3 Bitcrush, 4 Formant/Comb
    float polDrive = 0.f;      // 0..1
    float cutoffHz = 18000.f;  // resonant LP on the high band
    float res = 0.f;           // 0..1

    // Module 3: WRAITH wobble LFO (high band only)
    int   wobbleDiv = 2;       // 0 1/1, 1 1/2, 2 1/4, 3 1/8, 4 1/16, 5 1/8T, 6 1/16T
    int   wobbleShape = 0;     // 0 sine, 1 saw down, 2 triangle, 3 random step
    float wobbleToCutoff = 0.f;// depth, +-4 octaves at 1.0
    float wobbleToDrive = 0.f; // depth added to POLTERGEIST drive

    // Module 4: AMP and POSSESS
    float attackMs = 2.f, holdMs = 0.f, decayMs = 300.f, sustain = 0.8f, releaseMs = 120.f;
    int   sidechain = 0;       // 0 off, 1 external, 2 internal 1/4 pump
    float possessDepth = 0.f;  // 0..1
    float possessReleaseMs = 150.f;
    float drive = 0.f;         // output soft clipper 0..1
    float outGainDb = 0.f;

    float tempoBpm = 120.f;    // supplied by the host
};

// ---------- small helpers ----------
inline double midiToHz (double m) { return 440.0 * std::pow (2.0, (m - 69.0) / 12.0); }

// Snap a MIDI note to the nearest scale degree of the key. Chromatic = no snap.
inline double snapNote (double midi, int key, int scale)
{
    const auto& steps = scaleTable()[(size_t) std::clamp (scale, 0, (int) scaleTable().size() - 1)].steps;
    if (steps.size() == 12) return midi;
    int best = 0; double bestD = 1e9;
    const int base = (int) std::floor (midi);
    for (int n = base - 12; n <= base + 12; ++n)
    {
        const int pc = ((n - key) % 12 + 12) % 12;
        if (std::find (steps.begin(), steps.end(), pc) == steps.end()) continue;
        const double d = std::abs (n - midi);
        if (d < bestD) { bestD = d; best = n; }
    }
    return best;
}

// Shape evaluated at phase p in [0,1). morph 0..1 walks sine -> triangle -> rounded saw -> square.
inline float shapeAt (float p, float morph)
{
    const float s   = std::sin ((float) (2.0 * kPi) * p);
    const float t   = p < 0.5f ? 4.f * p - 1.f : 3.f - 4.f * p;
    const float sw  = std::tanh (2.f * (2.f * p - 1.f)) / std::tanh (2.f);
    const float sq  = std::tanh (6.f * s) / std::tanh (6.f);
    const float x = std::clamp (morph, 0.f, 1.f) * 3.f;
    const int   i = std::min (2, (int) x);
    const float f = x - (float) i;
    const float a[4] = { s, t, sw, sq };
    return a[i] * (1.f - f) + a[i + 1] * f;
}

// RBJ biquad, used for the LR4 crossover (two cascaded Butterworth stages per side).
struct Biquad
{
    float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
    void setLowpass (double fc, double sr, double q)
    {
        const double w = 2 * kPi * fc / sr, c = std::cos (w), al = std::sin (w) / (2 * q);
        const double a0 = 1 + al;
        b0 = (float) ((1 - c) / 2 / a0); b1 = (float) ((1 - c) / a0); b2 = b0;
        a1 = (float) (-2 * c / a0); a2 = (float) ((1 - al) / a0);
    }
    void setHighpass (double fc, double sr, double q)
    {
        const double w = 2 * kPi * fc / sr, c = std::cos (w), al = std::sin (w) / (2 * q);
        const double a0 = 1 + al;
        b0 = (float) ((1 + c) / 2 / a0); b1 = (float) (-(1 + c) / a0); b2 = b0;
        a1 = (float) (-2 * c / a0); a2 = (float) ((1 - al) / a0);
    }
    float process (float x)
    {
        const float y = b0 * x + z1;
        z1 = b1 * x - a1 * y + z2;
        z2 = b2 * x - a2 * y;
        return y;
    }
    void reset() { z1 = z2 = 0; }
};

// Linkwitz-Riley 8th order = (Butterworth 4th order)^2. Four biquads, Q 0.5412 and 1.3066 twice.
// Steep enough that the stereo image leaks under 120 Hz at roughly -48 dB, not -24 dB.
struct LR8
{
    Biquad st[4];
    void setLow  (double fc, double sr)
    {
        const double q[4] { 0.54119610, 1.30656296, 0.54119610, 1.30656296 };
        for (int i = 0; i < 4; ++i) st[i].setLowpass (fc, sr, q[i]);
    }
    void setHigh (double fc, double sr)
    {
        const double q[4] { 0.54119610, 1.30656296, 0.54119610, 1.30656296 };
        for (int i = 0; i < 4; ++i) st[i].setHighpass (fc, sr, q[i]);
    }
    float process (float x) { for (auto& b : st) x = b.process (x); return x; }
    void reset() { for (auto& b : st) b.reset(); }
};

// Two LR8 in series. A single LR8 lets wide side energy from 120-200 Hz leak under 120 Hz at about -48 dB;
// the cascade pushes that leak to about -96 dB, so the sub stays mono even with WIDE GHOST up.
struct HP16
{
    LR8 a, b;
    void setHigh (double fc, double sr) { a.setHigh (fc, sr); b.setHigh (fc, sr); }
    float process (float x) { return b.process (a.process (x)); }
    void reset() { a.reset(); b.reset(); }
};

// TPT state-variable low-pass with resonance (Zavalishin).
struct SvfLP
{
    float ic1 = 0, ic2 = 0, a1 = 0, a2 = 0, a3 = 0;
    void set (double fc, double sr, float res)
    {
        fc = std::clamp (fc, 20.0, sr * 0.45);
        const double g = std::tan (kPi * fc / sr);
        const double k = 2.0 - 1.9 * std::clamp (res, 0.f, 1.f);
        a1 = (float) (1.0 / (1.0 + g * (g + k)));
        a2 = (float) (g * a1);
        a3 = (float) (g * a2);
    }
    float process (float x)
    {
        const float v3 = x - ic2;
        const float v1 = a1 * ic1 + a2 * v3;
        const float v2 = ic2 + a2 * ic1 + a3 * v3;
        ic1 = 2 * v1 - ic1;
        ic2 = 2 * v2 - ic2;
        return v2;
    }
    void reset() { ic1 = ic2 = 0; }
};

// AHDSR amplitude envelope.
struct AHDSR
{
    enum Stage { Idle, Attack, Hold, Decay, Sustain, Release };
    Stage stage = Idle;
    float level = 0, sr = 44100;
    float aInc = 0, hCount = 0, dCoef = 0, rCoef = 0, sus = 0.8f;
    void prepare (double rate) { sr = (float) rate; }
    void noteOn (const Params& p)
    {
        sus = p.sustain;
        aInc = 1.f / std::max (1.f, p.attackMs * 0.001f * sr);
        hCount = std::max (0.f, p.holdMs * 0.001f * sr);
        dCoef = std::exp (-1.f / std::max (1.f, p.decayMs * 0.001f * sr));
        rCoef = std::exp (-1.f / std::max (1.f, p.releaseMs * 0.001f * sr));
        stage = Attack;
    }
    void noteOff() { if (stage != Idle) stage = Release; }
    float next()
    {
        switch (stage)
        {
            case Attack:  level += aInc; if (level >= 1.f) { level = 1.f; stage = Hold; } break;
            case Hold:    if (--hCount <= 0) stage = Decay; break;
            case Decay:   level = sus + (level - sus) * dCoef; if (level - sus < 1e-4f) { level = sus; stage = Sustain; } break;
            case Sustain: level = sus; break;
            case Release: level *= rCoef; if (level < 1e-5f) { level = 0; stage = Idle; } break;
            case Idle:    level = 0; break;
        }
        return level;
    }
    bool active() const { return stage != Idle; }
};

// Simple RNG for CLICK and the random wobble step.
struct Rng
{
    uint32_t s = 0x9E3779B9u;
    float next() { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return (s & 0xFFFFFF) / 8388608.f - 1.f; }
};

// ---------- the engine ----------
class Engine
{
public:
    void prepare (double sampleRate)
    {
        sr = sampleRate;
        lowMono.setLow  (kCrossoverHz, sr);
        hiMid.setHigh   (kCrossoverHz, sr);
        hiSide.setHigh  (kCrossoverHz, sr);
        postMid.setHigh (kCrossoverHz, sr);
        postSide.setHigh(kCrossoverHz, sr);
        sideFinal.setHigh(kCrossoverHz, sr);
        outSide.setHigh (kCrossoverHz, sr);
        env.prepare (sr);
        const size_t cap = (size_t) (0.01 * sr) + 8;   // up to 10 ms for COMB
        combL.assign (cap, 0.f); combR.assign (cap, 0.f);
        reset();
    }

    void reset()
    {
        env.stage = AHDSR::Idle; env.level = 0;
        osc[0] = osc[1] = osc[2] = 0.0;
        ectoPhase = 0; punchEnv = 0; clickEnv = 0; clickHp = 0; clickPrev = 0;
        lowMono.reset(); hiMid.reset(); hiSide.reset(); postMid.reset(); postSide.reset(); sideFinal.reset(); outSide.reset();
        svfL = {}; svfR = {};
        lfoPhase = 0; lfoSample = 0.5f;
        duckEnv = 0; duckPhase = 0;
        bitHoldL = bitHoldR = 0; bitCntL = bitCntR = 0;
        std::fill (combL.begin(), combL.end(), 0.f);
        std::fill (combR.begin(), combR.end(), 0.f);
        combPosL = combPosR = 0;
        pitchLog = -1; targetLog = 0;
        held.clear();
    }

    void setParams (const Params& p) { P = p; }

    // Monophonic, last-note priority. HAUNT legato glides without retriggering the envelope.
    void noteOn (int midi, float velocity)
    {
        held.erase (std::remove (held.begin(), held.end(), midi), held.end());
        held.push_back (midi);
        startNote (midi, velocity, !(P.legato && env.active()));
    }

    void allNotesOff()
    {
        held.clear();
        env.noteOff();
    }

    void noteOff (int midi)
    {
        held.erase (std::remove (held.begin(), held.end(), midi), held.end());
        if (held.empty()) { env.noteOff(); return; }
        // fall back to the last note still held
        startNote (held.back(), vel, !P.legato);
    }

    // Render n stereo frames. sc is an optional mono sidechain input (may be nullptr).
    void render (float* outL, float* outR, int n, const float* sc = nullptr)
    {
        const double glideCoef = P.glideMs <= 0.f ? 1.0 : 1.0 - std::exp (-1.0 / (P.glideMs * 0.001 * sr));
        const double tauPunch  = std::max (0.001, P.punchDecayMs * 0.001 / 3.0);
        const double punchCoef = std::exp (-1.0 / (tauPunch * sr));
        const double clickCoef = std::exp (-1.0 / (0.004 * sr));
        const double dGhost    = P.wideGhost * (15.0 / 1200.0);   // octave fraction for the detune
        const float  ectoIdx   = P.ecto * 6.f;
        const double relPossess = std::exp (-1.0 / (std::max (1.f, P.possessReleaseMs) * 0.001 * sr));
        // 0.89 = -1 dB of headroom: the soft clip tops out at 1.0, so presets never ride the final clamp
        const float  outG      = 0.89f * std::pow (10.f, P.outGainDb / 20.f);
        const float  g         = 1.f + 6.f * P.drive;

        for (int i = 0; i < n; ++i)
        {
            // ----- pitch: glide, then PUNCH drop -----
            pitchLog += (targetLog - pitchLog) * glideCoef;
            const double pitchHz = std::exp2 (pitchLog) * std::exp2 (P.punch * punchEnv / 12.0);
            punchEnv *= (float) punchCoef;

            // ----- oscillator: centre + two detuned unison voices, ECTOPLASM FM from a second osc -----
            const float fm = ectoIdx * (float) std::sin (2.0 * kPi * ectoPhase) / (float) (2.0 * kPi);
            ectoPhase += pitchHz * P.ectoRatio / sr;
            ectoPhase -= std::floor (ectoPhase);

            const float c = shapeAt ((float) frac (osc[0] + fm), P.morph);
            const float l = shapeAt ((float) frac (osc[1] + fm), P.morph);
            const float r = shapeAt ((float) frac (osc[2] + fm), P.morph);
            osc[0] += pitchHz / sr;
            osc[1] += pitchHz * std::exp2 (-dGhost) / sr;
            osc[2] += pitchHz * std::exp2 ( dGhost) / sr;
            osc[0] = frac (osc[0]); osc[1] = frac (osc[1]); osc[2] = frac (osc[2]);

            const float sL = 0.5f * (c + l);
            const float sR = 0.5f * (c + r);

            // ----- CLICK: high-passed noise burst, joins the high band -----
            const float noise = rng.next();
            clickHp = 0.98f * (clickHp + noise - clickPrev);
            clickPrev = noise;
            const float clickSig = clickHp * clickEnv * P.click;
            clickEnv *= (float) clickCoef;

            // ----- 120 Hz LR8 crossover in mid/side: the low band is mono by construction -----
            const float mid  = 0.5f * (sL + sR);
            const float side = 0.5f * (sL - sR);
            const float low  = lowMono.process (mid);
            const float hm   = hiMid.process (mid);
            const float hs   = hiSide.process (side);
            float hL = hm + hs + clickSig;
            float hR = hm - hs + clickSig;

            // ----- WRAITH LFO (high band only) -----
            const float lfo = lfoValue ((P.tempoBpm / 60.0) / cycleBeats());

            // ----- POLTERGEIST -----
            const float drive = std::clamp (P.polDrive + P.wobbleToDrive * lfo, 0.f, 1.f);
            hL = poltergeist (hL, drive, combL, combPosL, bitHoldL, bitCntL);
            hR = poltergeist (hR, drive, combR, combPosR, bitHoldR, bitCntR);

            // ----- clean the high band again: distortion makes products below 120 Hz -----
            {
                const float pm = postMid.process (0.5f * (hL + hR));
                const float ps = postSide.process (0.5f * (hL - hR));
                hL = pm + ps;
                hR = pm - ps;
            }

            // ----- resonant LP, cutoff wobbled by WRAITH -----
            if ((i & 15) == 0)
            {
                const double cut = P.cutoffHz * std::exp2 (P.wobbleToCutoff * (2.f * lfo - 1.f) * 4.f);
                svfL.set (cut, sr, P.res);
                svfR.set (cut, sr, P.res);
            }
            hL = svfL.process (hL);
            hR = svfR.process (hR);
            // the wobbling filter can spread side energy downward through modulation, so re-clean the side
            {
                const float m = 0.5f * (hL + hR);
                const float sd = sideFinal.process (0.5f * (hL - hR));
                hL = m + sd;
                hR = m - sd;
            }

            // ----- amp -----
            const float amp = env.next() * vel;
            float oL = (low + hL) * amp;
            float oR = (low + hR) * amp;

            // ----- POSSESS ducker: external sidechain or internal 1/4-note pump -----
            float duck = 1.f;
            if (P.sidechain == 1 && sc != nullptr)
            {
                const float a = std::abs (sc[i]);
                const double coef = a > duckEnv ? 0.99 : relPossess;
                duckEnv = (float) (coef * duckEnv + (1.0 - coef) * a);
                duck = 1.f - P.possessDepth * std::clamp (duckEnv * 4.f, 0.f, 1.f);
            }
            else if (P.sidechain == 2)
            {
                const double q = duckPhase - std::floor (duckPhase);       // position in the quarter note
                duck = 1.f - P.possessDepth * (float) std::exp (-q * 6.0);
                duckPhase += (P.tempoBpm / 60.0) / sr;
            }
            oL *= duck; oR *= duck;

            // ----- output soft clipper, per channel so nothing goes past 0 dBFS -----
            const float cL = std::tanh (g * oL) / g;
            const float cR = std::tanh (g * oR) / g;
            // clipping makes products on the side below 120 Hz: clean them back out so the sub stays mono
            const float cM = 0.5f * (cL + cR);
            const float cS = outSide.process (0.5f * (cL - cR));
            // the side cleanup can overshoot on fast transients; the final clamp guarantees 0 dBFS
            // Ceiling limiter on the MID only. The side is never gained, because gaining the side smears
            // its 120 Hz+ energy below 120 Hz and breaks the mono sub. The mid backs off until mid + side fits.
            const float mm = cM * outG, ss = cS * outG;
            const float room = std::max (0.f, kCeiling - std::abs (ss));
            const float want = std::abs (mm) > room ? room / std::max (std::abs (mm), 1e-9f) : 1.f;
            limGain = want < limGain ? want : limGain + 0.002f * (want - limGain);   // instant attack, slow release
            outL[i] = std::clamp (limGain * mm + ss, -1.f, 1.f);
            outR[i] = std::clamp (limGain * mm - ss, -1.f, 1.f);
        }
    }

    static constexpr float kCeiling = 0.95f;   // about -0.45 dBFS, so the limiter does the work before the clamp

private:
    double sr = 44100.0;
    float  limGain = 1.f;
    Params P;
    AHDSR  env;
    Rng    rng;
    std::vector<int> held;

    double osc[3] {};
    double ectoPhase = 0;
    double pitchLog = -1, targetLog = 0;
    float  vel = 1.f;
    float  punchEnv = 0, clickEnv = 0, clickHp = 0, clickPrev = 0;

    LR8    lowMono, hiMid, postMid;
    HP16   hiSide, postSide, sideFinal, outSide;
    SvfLP  svfL, svfR;

    double lfoPhase = 0;
    float  lfoSample = 0.5f;
    float  duckEnv = 0;
    double duckPhase = 0;

    std::vector<float> combL, combR;
    int    combPosL = 0, combPosR = 0;
    float  bitHoldL = 0, bitHoldR = 0;
    int    bitCntL = 0, bitCntR = 0;

    void startNote (int midi, float velocity, bool retrigger)
    {
        const double m = P.scaleLock ? snapNote (midi, P.key, P.scale) : (double) midi;
        targetLog = std::log2 (midiToHz (m));
        if (pitchLog < 0) pitchLog = targetLog;
        vel = velocity;
        if (retrigger)
        {
            // A voice that is still sounding keeps its phase and does not re-fire the click. Resetting the
            // phase or re-firing the click mid-note makes a waveform jump on every sequencer step.
            const bool silent = env.level < 1e-4f;
            env.noteOn (P);
            punchEnv = 1.f;
            if (silent)
            {
                clickEnv = 1.f;
                osc[0] = osc[1] = osc[2] = 0.0;
                ectoPhase = 0;
            }
        }
    }

    static double frac (double x) { return x - std::floor (x); }

    double cycleBeats() const
    {
        switch (P.wobbleDiv)
        {
            case 0:  return 4.0;
            case 1:  return 2.0;
            case 2:  return 1.0;
            case 3:  return 0.5;
            case 4:  return 0.25;
            case 5:  return 1.0 / 3.0;
            default: return 1.0 / 6.0;
        }
    }

    // Returns 0..1. rate is cycles per second.
    float lfoValue (double rate)
    {
        lfoPhase += rate / sr;
        if (lfoPhase >= 1.0)
        {
            lfoPhase -= std::floor (lfoPhase);
            lfoSample = 0.5f * (rng.next() + 1.f);       // new random step each cycle
        }
        const float p = (float) lfoPhase;
        switch (P.wobbleShape)
        {
            case 0:  return 0.5f + 0.5f * (float) std::sin (2.0 * kPi * lfoPhase);   // sine
            case 1:  return 1.f - p;                                                 // saw down
            case 2:  return p < 0.5f ? 2.f * p : 2.f - 2.f * p;                      // triangle
            default: return lfoSample;                                               // random step
        }
    }

    float poltergeist (float x, float d, std::vector<float>& comb, int& combPos, float& bitHold, int& bitCnt)
    {
        switch (P.polMode)
        {
            case 0: { // Tube: asymmetric soft clip
                const float gain = 1.f + 8.f * d, bias = 0.2f * d;
                return (std::tanh (gain * x + bias) - std::tanh (bias)) / (1.f + 0.5f * d);
            }
            case 1: { // Hard Clip
                const float gain = 1.f + 8.f * d;
                return std::clamp (gain * x, -0.8f, 0.8f);
            }
            case 2: { // Wavefold
                const float gain = 1.f + 3.f * d;
                return (float) std::sin (gain * x * (float) (kPi * 0.5));
            }
            case 3: { // Bitcrush with sample-and-hold
                const float bits = 16.f - 12.f * d;
                const float step = std::pow (2.f, 1.f - bits);
                const int hold = 1 + (int) (d * 15.f);
                if (bitCnt++ % hold == 0) bitHold = std::round (x / step) * step;
                if (bitCnt >= 1000000) bitCnt = 0;
                return bitHold;
            }
            default: { // Formant / Comb: feedback delay around 1.5 ms
                const int len = std::max (2, (int) (0.0015 * sr));
                const size_t N = comb.size();
                const size_t readIdx = (size_t) (combPos + (int) N - len) % N;
                const float y = x + 0.85f * d * comb[readIdx];
                comb[(size_t) combPos] = y;
                combPos = (combPos + 1) % (int) N;
                return y;
            }
        }
    }
};

} // namespace casper
