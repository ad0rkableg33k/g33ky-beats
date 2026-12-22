#pragma once
#include <juce_core/juce_core.h>
#include <algorithm>
#include <cmath>
#include <vector>

// Lookahead peak limiter, stereo-linked, no makeup gain.
// Guarantee: the output never exceeds the ceiling at the rate it runs at.
//   gain needed per sample -> sliding minimum over the lookahead window
//   -> release smoothing -> moving average over the lookahead window.
// The moving average is what makes the gain ramp down smoothly *before* the peak arrives.
class LookaheadLimiter
{
public:
    // lookahead in samples (>= 1). Latency in samples == lookahead.
    void prepare (double sampleRate, int lookaheadSamples, int channels = 2)
    {
        rate = sampleRate;
        look = std::max (1, lookaheadSamples);
        numCh = std::min (2, std::max (1, channels));
        for (auto& d : delayBuf) d.assign ((size_t) look, 0.0f);
        avgBuf.assign ((size_t) look + 1, 1.0f);
        minVal.assign ((size_t) look + 2, 1.0f);
        minIdx.assign ((size_t) look + 2, 0);
        reset();
        setRelease (100.0f);
    }

    void reset()
    {
        for (auto& d : delayBuf) std::fill (d.begin(), d.end(), 0.0f);
        std::fill (avgBuf.begin(), avgBuf.end(), 1.0f);
        avgSum = (double) avgBuf.size();
        avgPos = dPos = 0;
        qHead = qSize = 0; counter = 0;
        rState = 1.0f;
        minGain = 1.0f;
    }

    int latency() const { return look; }

    void setRelease (float ms)
    {
        const double samples = std::max (1.0, 0.001 * (double) ms * rate);
        relCoef = (float) (1.0 - std::exp (-1.0 / samples));
    }

    // Lowest gain applied during the last process() call, as a linear factor.
    float lastMinGain() const { return minGain; }

    // In place. active=false still delays the audio so latency never changes.
    void process (float* const* data, int channels, int n, float ceilingLin, bool active)
    {
        minGain = 1.0f;
        const int cap = (int) minVal.size();
        for (int i = 0; i < n; ++i)
        {
            float peak = 0.0f;
            for (int c = 0; c < channels; ++c) peak = std::max (peak, std::abs (data[c][i]));
            const float need = (active && peak > ceilingLin) ? ceilingLin / peak : 1.0f;

            // sliding minimum over the last look+1 values (monotonic queue)
            while (qSize > 0)
            {
                const int back = (qHead + qSize - 1) % cap;
                if (minVal[(size_t) back] >= need) --qSize; else break;
            }
            const int slot = (qHead + qSize) % cap;
            minVal[(size_t) slot] = need; minIdx[(size_t) slot] = counter; ++qSize;
            while (minIdx[(size_t) qHead] <= counter - (look + 1)) { qHead = (qHead + 1) % cap; --qSize; }
            const float m = minVal[(size_t) qHead];
            ++counter;

            // release: fall instantly, recover slowly. Stays <= m, so the guarantee holds.
            rState = m < rState ? m : rState + (m - rState) * relCoef;

            // moving average over look+1 values
            avgSum += (double) rState - (double) avgBuf[(size_t) avgPos];
            avgBuf[(size_t) avgPos] = rState;
            avgPos = (avgPos + 1) % (int) avgBuf.size();
            const float g = (float) (avgSum / (double) avgBuf.size());
            minGain = std::min (minGain, g);

            for (int c = 0; c < channels; ++c)
            {
                auto& d = delayBuf[(size_t) c];
                const float delayed = d[(size_t) dPos];
                d[(size_t) dPos] = data[c][i];
                data[c][i] = delayed * g;
            }
            dPos = (dPos + 1) % look;
        }
    }

private:
    double rate = 48000.0, avgSum = 1.0;
    int look = 48, numCh = 2, avgPos = 0, dPos = 0, qHead = 0, qSize = 0;
    juce::int64 counter = 0;
    float relCoef = 0.001f, rState = 1.0f, minGain = 1.0f;
    std::vector<float> delayBuf[2], avgBuf, minVal;
    std::vector<juce::int64> minIdx;
};
