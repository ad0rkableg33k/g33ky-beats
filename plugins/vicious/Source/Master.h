#pragma once
#include <juce_dsp/juce_dsp.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <memory>
#include "Limiter.h"

// Mastering section: tone, 3-band linked compressor, stereo width,
// auto loudness toward a target, and a 4x oversampled lookahead limiter.
namespace mastering
{
struct Params
{
    float toneLowDb = 0.0f, toneHighDb = 0.0f;
    float mb[3] = { 0.0f, 0.0f, 0.0f };
    float width = 1.0f, targetLufs = -14.0f, ceilingDb = -1.0f;
    bool  autoLoud = true;
};

// Peak-sensing compressor that reacts to the louder channel, so the stereo image doesn't swim.
class LinkedComp
{
public:
    void prepare (double sr) { rate = sr; reduction = 0.0f; }

    void process (juce::AudioBuffer<float>& b, int n, float thresholdDb, float ratio, float attackMs, float releaseMs)
    {
        const float aA = std::exp (-1.0f / (0.001f * attackMs * (float) rate));
        const float aR = std::exp (-1.0f / (0.001f * releaseMs * (float) rate));
        const float slope = 1.0f - 1.0f / ratio;
        const int ch = b.getNumChannels();
        for (int i = 0; i < n; ++i)
        {
            float peak = 0.0f;
            for (int c = 0; c < ch; ++c) peak = std::max (peak, std::abs (b.getReadPointer (c)[i]));
            const float levelDb = 20.0f * std::log10 (peak + 1.0e-9f);
            const float wanted  = std::max (0.0f, levelDb - thresholdDb) * slope;
            const float coef    = wanted > reduction ? aA : aR;
            reduction = coef * reduction + (1.0f - coef) * wanted;
            const float g = juce::Decibels::decibelsToGain (-reduction);
            for (int c = 0; c < ch; ++c) b.getWritePointer (c)[i] *= g;
        }
    }

    float reduction = 0.0f;
private:
    double rate = 44100.0;
};

class Section
{
public:
    void prepare (double sr, int maxBlockSize)
    {
        rate = sr; maxBlock = std::max (1, maxBlockSize);
        const juce::dsp::ProcessSpec spec { sr, (juce::uint32) maxBlock, 2 };

        toneLow.prepare (spec); toneHigh.prepare (spec);
        xo1.prepare (spec); xo2.prepare (spec); ap2.prepare (spec);
        xo1.setCutoffFrequency (150.0f);
        xo2.setCutoffFrequency (3500.0f);
        ap2.setType (juce::dsp::LinkwitzRileyFilterType::allpass);
        ap2.setCutoffFrequency (3500.0f);
        xo1.reset(); xo2.reset(); ap2.reset();

        for (auto& b : bands) b.setSize (2, maxBlock, false, true, true);
        dry.setSize (2, maxBlock, false, true, true);
        for (auto& c : comps) c.prepare (sr);

        os = std::make_unique<juce::dsp::Oversampling<float>> (2, 2, juce::dsp::Oversampling<float>::filterHalfBandFIREquiripple, true, true);
        os->initProcessing ((size_t) maxBlock);
        os->reset();
        lookBase = std::max (1, (int) std::lround (0.0015 * sr));          // 1.5 ms lookahead
        limiter.prepare (sr * 4.0, lookBase * 4, 2);
        limiter.setRelease (120.0f);
        latency = (int) std::ceil (os->getLatencyInSamples()) + lookBase;

        bypassDelay.setMaximumDelayInSamples (latency + 8);
        bypassDelay.prepare (spec);
        bypassDelay.setDelay ((float) latency);
        bypassDelay.reset();

        kPreCoeffs = makePre (sr); kHpCoeffs = makeHp (sr);
        for (int c = 0; c < 2; ++c)
        {
            kPre[c].coefficients = kPreCoeffs; kHp[c].coefficients = kHpCoeffs;
            kPre[c].reset(); kHp[c].reset();
        }
        mix.reset (sr, 0.015);
        mix.setCurrentAndTargetValue (0.0f);
        ms = 0.0; first = true; elapsed = 0.0; gainDb = 0.0f; appliedGainDb = 0.0f;
        lufsOut.store (-70.0f); gainOut.store (0.0f); grOut.store (0.0f);
    }

    int latencySamples() const { return latency; }

    void process (juce::AudioBuffer<float>& buf, const Params& p, bool enabled)
    {
        mix.setTargetValue (enabled ? 1.0f : 0.0f);
        const int total = buf.getNumSamples(), ch = std::min (2, buf.getNumChannels());
        for (int start = 0; start < total; start += maxBlock)
        {
            const int n = std::min (maxBlock, total - start);
            float* ptrs[2] = { buf.getWritePointer (0) + start, ch > 1 ? buf.getWritePointer (1) + start : nullptr };
            juce::AudioBuffer<float> sub (ptrs, ch, n);
            chunk (sub, p);
        }
    }

    std::atomic<float> lufsOut { -70.0f }, gainOut { 0.0f }, grOut { 0.0f };

private:
    void chunk (juce::AudioBuffer<float>& sub, const Params& p)
    {
        const int ch = sub.getNumChannels(), n = sub.getNumSamples();
        for (int c = 0; c < ch; ++c) dry.copyFrom (c, 0, sub, c, 0, n);
        {
            float* d[2] = { dry.getWritePointer (0), ch > 1 ? dry.getWritePointer (1) : nullptr };
            juce::dsp::AudioBlock<float> blk (d, (size_t) ch, (size_t) n);
            bypassDelay.process (juce::dsp::ProcessContextReplacing<float> (blk));
        }
        if (! (mix.isSmoothing() || mix.getTargetValue() > 0.0f))
        {
            for (int c = 0; c < ch; ++c) sub.copyFrom (c, 0, dry, c, 0, n);
            return;
        }
        render (sub, p);
        for (int i = 0; i < n; ++i)
        {
            const float m = mix.getNextValue();
            for (int c = 0; c < ch; ++c)
            {
                auto* s = sub.getWritePointer (c);
                s[i] = dry.getSample (c, i) * (1.0f - m) + s[i] * m;
            }
        }
    }

    void render (juce::AudioBuffer<float>& buf, const Params& p)
    {
        const int ch = buf.getNumChannels(), n = buf.getNumSamples();
        juce::dsp::AudioBlock<float> blk (buf.getArrayOfWritePointers(), (size_t) ch, (size_t) n);

        // 1. tone
        using C = juce::dsp::IIR::ArrayCoefficients<float>;
        *toneLow.state  = C::makeLowShelf  (rate, 120.0f,  0.7f, juce::Decibels::decibelsToGain (p.toneLowDb));
        *toneHigh.state = C::makeHighShelf (rate, 8000.0f, 0.7f, juce::Decibels::decibelsToGain (p.toneHighDb));
        juce::dsp::ProcessContextReplacing<float> ctx (blk);
        toneLow.process (ctx); toneHigh.process (ctx);

        // 2. split into low / mid / high (the low band gets an allpass so the sum stays flat)
        for (int c = 0; c < ch; ++c)
        {
            const float* in = buf.getReadPointer (c);
            float* lo = bands[0].getWritePointer (c); float* mi = bands[1].getWritePointer (c); float* hi = bands[2].getWritePointer (c);
            for (int i = 0; i < n; ++i)
            {
                float l, rest, m, h;
                xo1.processSample (c, in[i], l, rest);
                xo2.processSample (c, rest, m, h);
                lo[i] = ap2.processSample (c, l);
                mi[i] = m; hi[i] = h;
            }
        }

        // 3. compress each band
        static const float atk[3] = { 30.0f, 15.0f, 6.0f }, rel[3] = { 200.0f, 150.0f, 100.0f };
        for (int k = 0; k < 3; ++k)
        {
            juce::AudioBuffer<float> view (bands[k].getArrayOfWritePointers(), ch, n);
            if (p.mb[k] > 0.01f)
                comps[k].process (view, n, -3.0f - p.mb[k] * 22.0f, 1.4f + p.mb[k] * 2.6f, atk[k], rel[k]);
        }

        // 4. sum back with stereo width (bass stays mono)
        for (int i = 0; i < n; ++i)
        {
            if (ch > 1)
            {
                const float loM = 0.5f * (bands[0].getSample (0, i) + bands[0].getSample (1, i));
                const float l = bands[1].getSample (0, i) + bands[2].getSample (0, i);
                const float r = bands[1].getSample (1, i) + bands[2].getSample (1, i);
                const float mid = 0.5f * (l + r), side = 0.5f * (l - r) * p.width;
                buf.setSample (0, i, loM + mid + side);
                buf.setSample (1, i, loM + mid - side);
            }
            else
                buf.setSample (0, i, bands[0].getSample (0, i) + bands[1].getSample (0, i) + bands[2].getSample (0, i));
        }

        // 5. loudness gain, ramped across the block
        const float newGainDb = p.autoLoud ? gainDb : 0.0f;
        buf.applyGainRamp (0, n, juce::Decibels::decibelsToGain (appliedGainDb), juce::Decibels::decibelsToGain (newGainDb));
        appliedGainDb = newGainDb;

        // 6. limiter at 4x, then a hard clip at the ceiling as a safety net
        auto up = os->processSamplesUp (blk);
        const float ceilLin = juce::Decibels::decibelsToGain (p.ceilingDb);
        float* upPtrs[2] = { up.getChannelPointer (0), up.getNumChannels() > 1 ? up.getChannelPointer (1) : nullptr };
        limiter.process (upPtrs, (int) up.getNumChannels(), (int) up.getNumSamples(), ceilLin * juce::Decibels::decibelsToGain (-limiterMarginDb), true);
        os->processSamplesDown (blk);
        for (int c = 0; c < ch; ++c)          // safety net, should almost never touch anything
        {
            auto* d = buf.getWritePointer (c);
            for (int i = 0; i < n; ++i) d[i] = juce::jlimit (-ceilLin, ceilLin, d[i]);
        }
        const float grDb = -20.0f * std::log10 (std::max (1.0e-6f, limiter.lastMinGain()));

        // 7. measure loudness (K-weighted, ~1.2 s window) and steer the gain
        double sum = 0.0;
        for (int c = 0; c < ch; ++c)
        {
            const float* d = buf.getReadPointer (c);
            for (int i = 0; i < n; ++i)
            {
                const float y = kHp[c].processSample (kPre[c].processSample (d[i]));
                sum += (double) y * y;
            }
        }
        const double msBlock = sum / (double) n;
        elapsed += (double) n / rate;
        const double tau = juce::jlimit (0.3, 1.2, elapsed);
        const double alpha = std::exp (-(double) n / (tau * rate));
        ms = first ? msBlock : alpha * ms + (1.0 - alpha) * msBlock;
        first = false;
        const float lufsNow = (float) (-0.691 + 10.0 * std::log10 (ms + 1.0e-12));

        if (p.autoLoud && lufsNow > -60.0f)
        {
            float step = juce::jlimit (-8.0f, 8.0f, (p.targetLufs - lufsNow) * 0.7f) * (float) ((double) n / rate);
            if (step > 0.0f && grDb > 6.0f) step = 0.0f;     // limiter is working hard, don't push more
            gainDb = juce::jlimit (-12.0f, 24.0f, gainDb + step);
        }
        lufsOut.store (lufsNow); gainOut.store (appliedGainDb); grOut.store (grDb);
    }

    static juce::dsp::IIR::Coefficients<float>::Ptr makePre (double fs)
    {
        const double G = 3.999843853973347, Q = 0.7071752369554196, fc = 1681.9744509555319;
        const double K = std::tan (juce::MathConstants<double>::pi * fc / fs);
        const double Vh = std::pow (10.0, G / 20.0), Vb = std::pow (Vh, 0.4996667741545416);
        const double a0 = 1.0 + K / Q + K * K;
        return new juce::dsp::IIR::Coefficients<float> ((float) ((Vh + Vb * K / Q + K * K) / a0), (float) (2.0 * (K * K - Vh) / a0),
                                                        (float) ((Vh - Vb * K / Q + K * K) / a0), 1.0f,
                                                        (float) (2.0 * (K * K - 1.0) / a0), (float) ((1.0 - K / Q + K * K) / a0));
    }
    static juce::dsp::IIR::Coefficients<float>::Ptr makeHp (double fs)
    {
        const double Q = 0.5003270373253953, fc = 38.13547087613982;
        const double K = std::tan (juce::MathConstants<double>::pi * fc / fs);
        const double a0 = 1.0 + K / Q + K * K;
        return new juce::dsp::IIR::Coefficients<float> (1.0f, -2.0f, 1.0f, 1.0f, (float) (2.0 * (K * K - 1.0) / a0), (float) ((1.0 - K / Q + K * K) / a0));
    }

    using Shelf = juce::dsp::ProcessorDuplicator<juce::dsp::IIR::Filter<float>, juce::dsp::IIR::Coefficients<float>>;
    Shelf toneLow, toneHigh;
    juce::dsp::LinkwitzRileyFilter<float> xo1, xo2, ap2;
    juce::AudioBuffer<float> bands[3], dry;
    LinkedComp comps[3];
    std::unique_ptr<juce::dsp::Oversampling<float>> os;
    LookaheadLimiter limiter;
    float limiterMarginDb = 0.9f;
    int lookBase = 72;
    juce::dsp::DelayLine<float> bypassDelay { 64 };
    juce::dsp::IIR::Filter<float> kPre[2], kHp[2];
    juce::dsp::IIR::Coefficients<float>::Ptr kPreCoeffs, kHpCoeffs;
    juce::SmoothedValue<float> mix;
    double rate = 44100.0, ms = 0.0, elapsed = 0.0;
    int maxBlock = 512, latency = 0;
    bool first = true;
    float gainDb = 0.0f, appliedGainDb = 0.0f;
};
}
