#pragma once
#include <juce_audio_basics/juce_audio_basics.h>
#include <cmath>

// Synthesised drum voices. Everything is generated from scratch: oscillators, noise and envelopes.
namespace drumkit
{
constexpr int numPads = 16;
inline const char* padNames[numPads] = { "Kick", "Punch", "Snare", "Rim", "Clap", "Hat", "Open Hat", "Crash",
                                         "Tom Lo", "Tom Mid", "Tom Hi", "Cowbell", "Shaker", "Blip", "Clave", "Snap" };

struct Sample
{
    juce::AudioBuffer<float> data;
    double rate = 44100.0;
    juce::String name;
};

struct PadParams { float vol = 0.8f, tune = 0.f, decay = 0.5f, pan = 0.f; };

struct Voice
{
    bool active = false;
    int pad = 0;
    float vel = 1.f;
    double t = 0.0;               // seconds since trigger
    double ph = 0.0;              // main phase (cycles)
    double mph[6] = { 0, 0, 0, 0, 0, 0 };
    float hp1 = 0, hp1x = 0, hp2 = 0, hp2x = 0, lp = 0;
    uint32_t rng = 22222u;
    bool releasing = false;
    float relGain = 1.f;
    double samplePos = 0.0;
    std::shared_ptr<Sample> sample;
    PadParams pp;
    uint64_t age = 0;
};

inline float noise (Voice& v)
{
    v.rng ^= v.rng << 13; v.rng ^= v.rng >> 17; v.rng ^= v.rng << 5;
    return (float) ((double) v.rng / 2147483648.0 - 1.0);
}
inline float env (double t, double d) { return (float) std::exp (-6.9 * t / std::max (1.0e-4, d)); }

inline float onePoleHP (float x, float& y, float& xPrev, float a) { y = a * (y + x - xPrev); xPrev = x; return y; }

inline double decayMul (float d) { return std::pow (2.0, ((double) d - 0.5) * 3.0); }   // 0.35x .. 2.8x

// Max audible length in seconds for each pad (before the decay multiplier).
inline double maxLen (int pad)
{
    static const double len[numPads] = { 0.6, 0.4, 0.4, 0.2, 0.5, 0.12, 0.7, 2.0, 0.6, 0.5, 0.45, 0.55, 0.2, 0.25, 0.1, 0.15 };
    return len[pad];
}

// Renders one mono sample (before pan/volume) for a synth pad. Sets v.active=false when finished.
inline float renderSynth (Voice& v, double sr)
{
    const double t = v.t;
    const double m = std::pow (2.0, (double) v.pp.tune / 12.0);
    const double dm = decayMul (v.pp.decay);
    if (t > maxLen (v.pad) * dm) { v.active = false; return 0.f; }
    const double dt = 1.0 / sr;
    const double twoPi = juce::MathConstants<double>::twoPi;
    float s = 0.f;

    auto metal = [&] (double base) {
        static const double f[6] = { 205.3, 304.4, 369.6, 522.7, 540.0, 800.0 };
        float acc = 0.f;
        for (int i = 0; i < 6; ++i)
        {
            v.mph[i] += f[i] * base * m * dt; v.mph[i] -= std::floor (v.mph[i]);
            acc += v.mph[i] < 0.5 ? 1.f : -1.f;
        }
        return acc * (1.f / 6.f);
    };
    auto hpCut = [&] (float x, double fc) {
        const float a = (float) std::exp (-twoPi * fc / sr);
        float y = onePoleHP (x, v.hp1, v.hp1x, a);
        return onePoleHP (y, v.hp2, v.hp2x, a);
    };

    switch (v.pad)
    {
        case 0: // Kick
        {
            const double f = 45.0 * m + 105.0 * m * std::exp (-t / 0.03);
            v.ph += f * dt; v.ph -= std::floor (v.ph);
            s = (float) std::sin (twoPi * v.ph) * env (t, 0.35 * dm) + noise (v) * 0.25f * (float) std::exp (-t / 0.002);
            s = std::tanh (s * 1.4f);
            break;
        }
        case 1: // Punch kick
        {
            const double f = 55.0 * m + 190.0 * m * std::exp (-t / 0.014);
            v.ph += f * dt; v.ph -= std::floor (v.ph);
            s = (float) std::sin (twoPi * v.ph) * env (t, 0.22 * dm) + noise (v) * 0.5f * (float) std::exp (-t / 0.003);
            s = std::tanh (s * 1.8f);
            break;
        }
        case 2: // Snare
        {
            const double f = 185.0 * m * (1.0 + 0.5 * std::exp (-t / 0.01));
            v.ph += f * dt; v.ph -= std::floor (v.ph);
            const float tone = (float) std::sin (twoPi * v.ph) * env (t, 0.12 * dm) * 0.6f;
            s = tone + hpCut (noise (v), 1500.0) * env (t, 0.22 * dm) * 0.8f;
            break;
        }
        case 3: // Rim
        {
            v.ph += 330.0 * m * dt; v.ph -= std::floor (v.ph);
            const float tone = (float) std::sin (twoPi * v.ph) * env (t, 0.06 * dm) * 0.7f;
            s = tone + hpCut (noise (v), 2500.0) * env (t, 0.09 * dm) * 0.5f;
            break;
        }
        case 4: // Clap
        {
            float e = 0.f;
            for (int k = 0; k < 3; ++k)
                if (t >= k * 0.011) e = std::max (e, (float) std::exp (-(t - k * 0.011) / 0.004));
            if (t >= 0.033) e = std::max (e, env (t - 0.033, 0.16 * dm));
            float x = hpCut (noise (v), 900.0);
            v.lp += 0.45f * (x - v.lp);
            s = v.lp * e * 1.3f;
            break;
        }
        case 5: s = hpCut (metal (1.0), 7000.0) * env (t, 0.05 * dm) * 3.0f; break;     // Hat
        case 6: s = hpCut (metal (1.0), 7000.0) * env (t, 0.35 * dm) * 2.6f; break;     // Open hat
        case 7: s = (hpCut (metal (0.9), 5000.0) * 0.7f + hpCut (noise (v), 6000.0) * 0.3f) * env (t, 1.4 * dm) * 1.8f; break; // Crash
        case 8: case 9: case 10: // Toms
        {
            static const double base[3] = { 100.0, 150.0, 210.0 };
            static const double dec[3] = { 0.35, 0.3, 0.25 };
            const int k = v.pad - 8;
            const double f = base[k] * m * (1.0 + 0.6 * std::exp (-t / 0.04));
            v.ph += f * dt; v.ph -= std::floor (v.ph);
            s = (float) std::sin (twoPi * v.ph) * env (t, dec[k] * dm) + noise (v) * 0.12f * (float) std::exp (-t / 0.004);
            break;
        }
        case 11: // Cowbell
        {
            v.mph[0] += 540.0 * m * dt; v.mph[0] -= std::floor (v.mph[0]);
            v.mph[1] += 800.0 * m * dt; v.mph[1] -= std::floor (v.mph[1]);
            float x = (v.mph[0] < 0.5 ? 1.f : -1.f) + (v.mph[1] < 0.5 ? 1.f : -1.f);
            v.lp += 0.4f * (x - v.lp);
            const float hp = onePoleHP (v.lp, v.hp1, v.hp1x, (float) std::exp (-twoPi * 600.0 / sr));
            s = hp * (0.5f * (float) std::exp (-t / 0.002) + 0.5f * env (t, 0.35 * dm)) * 0.6f;
            break;
        }
        case 12: // Shaker
        {
            const float a = (float) std::min (1.0, t / 0.008);
            s = hpCut (noise (v), 5000.0) * a * env (t, 0.09 * dm) * 2.4f;
            break;
        }
        case 13: // Blip
        {
            const double f = 300.0 * m + 500.0 * m * std::exp (-t / 0.02);
            v.ph += f * dt; v.ph -= std::floor (v.ph);
            s = (float) std::sin (twoPi * v.ph) * env (t, 0.15 * dm);
            break;
        }
        case 14: // Clave
        {
            v.ph += 2500.0 * m * dt; v.ph -= std::floor (v.ph);
            s = (float) std::sin (twoPi * v.ph) * env (t, 0.05 * dm) * 0.9f;
            break;
        }
        default: // Snap
        {
            v.ph += 1800.0 * m * dt; v.ph -= std::floor (v.ph);
            float x = hpCut (noise (v), 1500.0);
            v.lp += 0.6f * (x - v.lp);
            s = v.lp * env (t, 0.07 * dm) * 1.1f + (float) std::sin (twoPi * v.ph) * env (t, 0.03 * dm) * 0.3f;
            break;
        }
    }
    return s;
}

// Renders one stereo sample (L,R) of a user-loaded sample; sets v.active=false at the end.
inline void renderSample (Voice& v, double sr, float& l, float& r)
{
    auto& smp = *v.sample;
    const int n = smp.data.getNumSamples();
    const double ratio = std::pow (2.0, (double) v.pp.tune / 12.0) * smp.rate / sr;
    const int i0 = (int) v.samplePos;
    if (i0 >= n - 1) { v.active = false; l = r = 0.f; return; }
    const float fr = (float) (v.samplePos - i0);
    const int chs = smp.data.getNumChannels();
    const float* a = smp.data.getReadPointer (0);
    const float* b = smp.data.getReadPointer (chs > 1 ? 1 : 0);
    l = a[i0] + fr * (a[i0 + 1] - a[i0]);
    r = b[i0] + fr * (b[i0 + 1] - b[i0]);
    if (v.pp.decay < 0.499f)
    {
        const double len = std::max (0.02, 2.0 * (double) v.pp.decay);
        const float e = env (v.t, len);
        l *= e; r *= e;
        if (e < 0.0005f) v.active = false;
    }
    v.samplePos += ratio;
}
} // namespace drumkit
