#pragma once
#include <juce_dsp/juce_dsp.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include "Chain.h"

// Listening mode: measures what is playing, then turns the numbers into settings.
namespace listen
{
constexpr int fftOrder = 11, fftSize = 1 << fftOrder, numBands = 5;
constexpr float edges[numBands + 1] = { 20.0f, 200.0f, 800.0f, 3000.0f, 8000.0f, 16000.0f };

struct Result
{
    bool  valid = false;
    float rmsDb = -100.0f, peakDb = -100.0f, crestDb = 0.0f, sideDb = -100.0f;
    float bandDb[numBands] = {};   // share of total energy per band, in dB
};

class Analyzer
{
public:
    void prepare (double sr) { rate = sr; st.store (0); cmd.store (0); }

    // message thread
    void  start (float seconds) { wantSeconds.store (seconds); prog.store (0.0f); cmd.store (1, std::memory_order_release); }
    void  cancel()              { cmd.store (2, std::memory_order_release); }
    int   state() const         { return st.load (std::memory_order_acquire); }   // 0 idle, 1 listening, 2 ready
    float progress() const      { return prog.load(); }
    Result take()               { const Result r = result; st.store (0, std::memory_order_release); return r; }

    // audio thread, no allocation
    void push (const float* l, const float* r, int n)
    {
        if (const int c = cmd.exchange (0, std::memory_order_acquire))
        {
            if (c == 1) begin(); else st.store (0, std::memory_order_release);
        }
        if (st.load (std::memory_order_relaxed) != 1) return;

        for (int i = 0; i < n; ++i)
        {
            const float L = l[i], R = r != nullptr ? r[i] : L;
            fifoM[(size_t) idx] = 0.5f * (L + R);
            fifoS[(size_t) idx] = 0.5f * (L - R);
            framePeak = std::max (framePeak, std::max (std::abs (L), std::abs (R)));
            if (++idx == fftSize)
            {
                frame();
                idx = 0;
                framePeak = 0.0f;
                if (st.load (std::memory_order_relaxed) != 1) return;
            }
        }
    }

private:
    void begin()
    {
        bandE.fill (0.0);
        sumM2 = sumS2 = 0.0;
        peak = 0.0f; framePeak = 0.0f; idx = 0; active = 0;
        target = (double) wantSeconds.load() * rate;
        prog.store (0.0f);
        st.store (1, std::memory_order_release);
    }

    void frame()
    {
        double m2 = 0.0, s2 = 0.0;
        for (int i = 0; i < fftSize; ++i)
        {
            m2 += (double) fifoM[(size_t) i] * fifoM[(size_t) i];
            s2 += (double) fifoS[(size_t) i] * fifoS[(size_t) i];
        }
        if (10.0 * std::log10 (m2 / fftSize + 1.0e-12) < -55.0) return;   // silence doesn't count

        std::copy (fifoM.begin(), fifoM.end(), fft.begin());
        window.multiplyWithWindowingTable (fft.data(), (size_t) fftSize);
        std::fill (fft.begin() + fftSize, fft.end(), 0.0f);
        engine.performFrequencyOnlyForwardTransform (fft.data(), true);

        for (int k = 1; k <= fftSize / 2; ++k)
        {
            const float f = (float) k * (float) rate / (float) fftSize;
            if (f < edges[0] || f >= edges[numBands]) continue;
            int b = 0;
            while (f >= edges[b + 1]) ++b;
            bandE[(size_t) b] += (double) fft[(size_t) k] * fft[(size_t) k];
        }
        sumM2 += m2; sumS2 += s2;
        peak = std::max (peak, framePeak);
        active += fftSize;
        prog.store ((float) std::min (1.0, (double) active / std::max (1.0, target)));
        if ((double) active >= target) finish();
    }

    void finish()
    {
        Result r;
        const double n = (double) active;
        r.rmsDb   = (float) (10.0 * std::log10 (sumM2 / n + 1.0e-12));
        r.peakDb  = 20.0f * std::log10 (peak + 1.0e-9f);
        r.crestDb = r.peakDb - r.rmsDb;
        r.sideDb  = (float) (10.0 * std::log10 ((sumS2 + 1.0e-12) / (sumM2 + 1.0e-12)));
        double tot = 1.0e-12;
        for (double e : bandE) tot += e;
        for (int b = 0; b < numBands; ++b) r.bandDb[b] = (float) (10.0 * std::log10 (bandE[(size_t) b] / tot + 1.0e-12));
        r.valid = true;
        result = r;
        prog.store (1.0f);
        st.store (2, std::memory_order_release);
    }

    double rate = 44100.0, target = 0.0, sumM2 = 0.0, sumS2 = 0.0;
    int idx = 0;
    juce::int64 active = 0;
    float peak = 0.0f, framePeak = 0.0f;
    std::array<double, numBands> bandE {};
    std::array<float, fftSize> fifoM {}, fifoS {};
    std::array<float, 2 * fftSize> fft {};
    juce::dsp::FFT engine { fftOrder };
    juce::dsp::WindowingFunction<float> window { (size_t) fftSize, juce::dsp::WindowingFunction<float>::hann };
    Result result;
    std::atomic<int> st { 0 }, cmd { 0 };
    std::atomic<float> prog { 0.0f }, wantSeconds { 6.0f };
};

// What "good" looks like per source. Band numbers are dB relative to total energy.
struct Target { float band[numBands]; float crest, rms, hiWeight; };

inline const Target& target (int source)
{
    static const Target t[chain::numSources] = {
        { { -10.0f, -2.5f,  -7.0f, -17.0f, -28.0f }, 13.0f, -17.0f, 1.0f },   // vocals
        { {  -3.0f, -8.0f, -10.0f, -14.0f, -20.0f }, 15.0f, -16.0f, 1.0f },   // drums
        { {  -0.5f, -9.0f, -20.0f, -32.0f, -45.0f }, 10.0f, -17.0f, 0.3f },   // bass
        { {  -7.0f, -3.0f,  -6.0f, -13.0f, -24.0f }, 13.0f, -18.0f, 1.0f },   // keys
        { {  -3.0f, -6.0f, -11.0f, -18.0f, -25.0f }, 11.0f, -14.0f, 1.0f },   // whole mix
    };
    return t[juce::jlimit (0, chain::numSources - 1, source)];
}

inline float clampf (float v, float lo, float hi) { return std::min (hi, std::max (lo, v)); }

struct Dev { float low, hi, mud, excess, quiet; };

inline Dev deviations (const Result& r, int src)
{
    const auto& t = target (src);
    Dev d;
    d.low    = r.bandDb[0] - t.band[0];
    d.hi     = 0.5f * ((r.bandDb[3] - t.band[3]) + (r.bandDb[4] - t.band[4]));
    d.mud    = r.bandDb[1] - t.band[1];
    d.excess = r.crestDb - t.crest;
    d.quiet  = t.rms - r.rmsDb;          // positive = quieter than it should be
    return d;
}

struct FxPlan { bool on[chain::numFx] = {}; float a[chain::numFx] = {}, b[chain::numFx] = {}; };

inline FxPlan planFx (const Result& r, int src)
{
    using namespace chain;
    const auto& t = target (src);
    const Dev d = deviations (r, src);
    FxPlan p;

    // EQ: shelves pull the balance toward the target. Gentle on purpose.
    const float lowGain = clampf (-d.low * 0.45f, -7.0f, 5.0f);
    const float hiGain  = clampf (-d.hi * 0.45f * t.hiWeight, -6.0f, 7.0f);
    p.on[eq] = std::abs (lowGain) > 0.8f || std::abs (hiGain) > 0.8f;
    p.a[eq]  = 0.5f + lowGain / 16.0f;
    p.b[eq]  = 0.5f + hiGain / 16.0f;

    // Compressor: more squeeze the more peaky it is.
    const bool alwaysComp = src != 4;
    p.on[comp] = alwaysComp || d.excess > -2.0f;
    p.a[comp]  = clampf (0.35f + d.excess * 0.04f, alwaysComp ? 0.2f : 0.1f, 0.85f);
    static const float atk[numSources] = { 0.30f, 0.75f, 0.45f, 0.35f, 0.50f };
    p.b[comp]  = atk[src];

    // Saturation: warmth when the top is dull, and always a little on bass.
    p.on[sat] = d.hi < -2.0f || src == 2 || (src == 4 && d.hi < -5.0f);
    p.a[sat]  = clampf (0.15f + (-d.hi) * 0.03f, 0.10f, 0.55f);
    p.b[sat]  = 0.30f;

    // Space: by source, pulled back if the low mids are already muddy.
    const float muddy = d.mud > 4.0f ? 0.6f : 1.0f;
    switch (src)
    {
        case 0: p.on[reverb] = true; p.a[reverb] = 0.40f; p.b[reverb] = 0.14f * muddy;
                p.on[delay]  = true; p.a[delay]  = 0.30f; p.b[delay]  = 0.12f * muddy; break;
        case 1: p.on[reverb] = true; p.a[reverb] = 0.25f; p.b[reverb] = 0.08f * muddy; break;
        case 3: p.on[reverb] = true; p.a[reverb] = 0.55f; p.b[reverb] = 0.20f * muddy;
                p.on[delay]  = true; p.a[delay]  = 0.50f; p.b[delay]  = 0.15f * muddy;
                p.on[chorus] = true; p.a[chorus] = 0.25f; p.b[chorus] = 0.30f; break;
        default: break;
    }

    // Limiter: push toward the level this source should sit at.
    const float push = clampf (d.quiet, 0.0f, 10.0f);
    p.on[limiter] = push > 1.5f || src == 4;
    p.a[limiter]  = push / 12.0f;
    p.b[limiter]  = 0.35f;
    return p;
}

struct MasterPlan { float mb[3], toneLow, toneHigh, width, loud; };

inline MasterPlan planMaster (const Result& r)
{
    const Dev d = deviations (r, 4);
    MasterPlan p;
    p.mb[0]    = clampf (0.30f + (d.low > 3.0f ? 0.15f : 0.0f) + d.excess * 0.02f, 0.10f, 0.70f);
    p.mb[1]    = clampf (0.30f + d.excess * 0.03f, 0.10f, 0.70f);
    p.mb[2]    = clampf (0.25f + (d.hi > 3.0f ? 0.20f : 0.0f) + d.excess * 0.02f, 0.10f, 0.70f);
    p.toneLow  = 0.5f + clampf (-d.low * 0.3f, -3.0f, 3.0f) / 12.0f;
    p.toneHigh = 0.5f + clampf (-d.hi * 0.3f, -3.0f, 3.0f) / 12.0f;
    float w = 1.0f;
    if (r.sideDb < -14.0f) w = 1.25f; else if (r.sideDb < -11.0f) w = 1.1f; else if (r.sideDb > -4.0f) w = 0.85f;
    p.width = w * 0.5f;
    p.loud  = 0.2f;          // -14 LUFS
    return p;
}

inline juce::String describe (const Result& r, int src, bool master)
{
    const Dev d = deviations (r, master ? 4 : src);
    juce::StringArray bits;
    if (d.low > 3.5f) bits.add ("boomy lows"); else if (d.low < -4.0f) bits.add ("thin lows");
    if (d.hi < -3.5f) bits.add ("dull top"); else if (d.hi > 3.5f) bits.add ("harsh top");
    if (d.excess > 3.0f) bits.add ("jumpy dynamics"); else if (d.excess < -3.0f) bits.add ("already squashed");
    if (d.quiet > 5.0f) bits.add ("quiet");
    if (master && r.sideDb < -14.0f) bits.add ("narrow stereo");
    if (master && r.sideDb > -4.0f) bits.add ("very wide stereo");

    juce::String s = "Heard it. ";
    if (bits.isEmpty()) s += "Pretty balanced. ";
    else { bits.set (0, bits[0].substring (0, 1).toUpperCase() + bits[0].substring (1)); s += bits.joinIntoString (", ") + ". "; }
    return s + (master ? "Master set." : "Chain built.");
}
}
