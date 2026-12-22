#pragma once
// Faded Logic DSP core: pitch detection (YIN), a fixed-latency two-head pitch shifter,
// scale snapping, harmony voices and a doubler. No UI code in here.
#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif
#include <cmath>
#include <vector>
#include <algorithm>
#include <complex>
#include "MidiEngine.h"

namespace fl
{
inline double midiToHz (double m) { return 440.0 * std::pow (2.0, (m - 69.0) / 12.0); }
inline double hzToMidi (double f) { return 69.0 + 12.0 * std::log2 (f / 440.0); }

// ------------------------------------------------------------------ YIN pitch detector
class Yin
{
public:
    static constexpr int win = 1024;          // analysis window
    static constexpr int tauMax = 600;        // ~80 Hz at 48 kHz
    static constexpr int tauMin = 40;         // ~1200 Hz
    static constexpr int hop = 512;

    void setSampleRate (double sr) { rate = sr; reset(); }
    void reset()
    {
        std::fill (ring.begin(), ring.end(), 0.f); w = 0; since = 0; freq = 0.0; conf = 1.0;
    }
    Yin() { ring.assign (win * 2, 0.f); }

    // feed one sample; returns true when a new estimate was produced
    bool push (float x)
    {
        ring[(size_t) w] = x; ring[(size_t) (w + win)] = x;
        w = (w + 1) % win;
        if (++since < hop) return false;
        since = 0;
        estimate();
        return true;
    }

    double frequency() const { return freq; }     // 0 when unvoiced
    double confidence() const { return conf; }    // YIN aperiodicity, lower is better

private:
    void estimate()
    {
        // ring holds the last `win` samples starting at w (oldest)
        const float* x = ring.data() + w;
        static thread_local std::vector<double> d, cmnd;
        d.assign (tauMax + 1, 0.0); cmnd.assign (tauMax + 1, 0.0);
        for (int tau = 1; tau <= tauMax; ++tau)
        {
            double s = 0.0;
            for (int i = 0; i < win - tauMax; ++i) { const double df = x[i] - x[i + tau]; s += df * df; }
            d[(size_t) tau] = s;
        }
        double run = 0.0;
        cmnd[0] = 1.0;
        for (int tau = 1; tau <= tauMax; ++tau)
        {
            run += d[(size_t) tau];
            cmnd[(size_t) tau] = run > 0.0 ? d[(size_t) tau] * tau / run : 1.0;
        }
        const double thr = 0.15;
        int pick = -1;
        for (int tau = tauMin; tau < tauMax; ++tau)
            if (cmnd[(size_t) tau] < thr)
            {
                while (tau + 1 < tauMax && cmnd[(size_t) (tau + 1)] < cmnd[(size_t) tau]) ++tau;
                pick = tau; break;
            }
        if (pick < 0)
        {
            // no clear period: take the global minimum if it is still fairly periodic
            double best = 1e9; int bt = -1;
            for (int tau = tauMin; tau < tauMax; ++tau) if (cmnd[(size_t) tau] < best) { best = cmnd[(size_t) tau]; bt = tau; }
            if (bt < 0 || best > 0.35) { freq = 0.0; conf = 1.0; return; }
            pick = bt;
        }
        // parabolic refinement
        double t = pick;
        if (pick > 1 && pick < tauMax - 1)
        {
            const double a = cmnd[(size_t) pick - 1], b = cmnd[(size_t) pick], c = cmnd[(size_t) pick + 1];
            const double den = a - 2 * b + c;
            if (std::abs (den) > 1e-12) t += 0.5 * (a - c) / den;
        }
        conf = cmnd[(size_t) pick];
        freq = rate / t;
    }

    double rate = 48000.0, freq = 0.0, conf = 1.0;
    std::vector<float> ring;
    int w = 0, since = 0;
};

// ------------------------------------------------------------------ phase vocoder pitch shifter
// STFT (2048 window, hop 512). Each bin's true frequency comes from the phase advance; bins are
// remapped by the ratio and the phase is re-accumulated. Latency is one window (N samples).
inline void fft (std::vector<std::complex<double>>& a, bool inverse)
{
    const int n = (int) a.size();
    for (int i = 1, j = 0; i < n; ++i)
    {
        int bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) std::swap (a[(size_t) i], a[(size_t) j]);
    }
    for (int len = 2; len <= n; len <<= 1)
    {
        const double ang = 2 * M_PI / len * (inverse ? 1 : -1);
        const std::complex<double> wl (std::cos (ang), std::sin (ang));
        for (int i = 0; i < n; i += len)
        {
            std::complex<double> w (1.0);
            for (int j = 0; j < len / 2; ++j)
            {
                const auto u = a[(size_t) (i + j)], v = a[(size_t) (i + j + len / 2)] * w;
                a[(size_t) (i + j)] = u + v; a[(size_t) (i + j + len / 2)] = u - v;
                w *= wl;
            }
        }
    }
}

class Shifter
{
public:
    static constexpr int N = 2048, H = N / 4, B = N / 2 + 1, mask = 4 * N - 1;
    static constexpr int latency() { return N; }

    Shifter() : hann (N), inRing (2 * N, 0.0), outAcc (4 * N, 0.0), lastPhase (B, 0.0), sumPhase (B, 0.0), sumMag (B), sumFreq (B)
    {
        for (int k = 0; k < N; ++k) hann[(size_t) k] = 0.5 - 0.5 * std::cos (2 * M_PI * k / N);
        reset();
    }
    void reset()
    {
        std::fill (inRing.begin(), inRing.end(), 0.0); std::fill (outAcc.begin(), outAcc.end(), 0.0);
        std::fill (lastPhase.begin(), lastPhase.end(), 0.0); std::fill (sumPhase.begin(), sumPhase.end(), 0.0);
        n = 0; cnt = 0;
    }

    float process (float x, double ratio)
    {
        inRing[(size_t) (n & (2 * N - 1))] = x;
        if (++cnt == H) { cnt = 0; frame (ratio); }
        const float y = (float) (outAcc[(size_t) (n & mask)] / 1.5);   // Hann^2 with hop N/4 sums to 1.5
        outAcc[(size_t) (n & mask)] = 0.0;
        ++n;
        return y;
    }

private:
    void frame (double ratio)
    {
        std::vector<std::complex<double>> a (N);
        for (int k = 0; k < N; ++k)
            a[(size_t) k] = inRing[(size_t) ((n - N + 1 + k) & (2 * N - 1))] * hann[(size_t) k];
        fft (a, false);

        const double omega = 2 * M_PI / N;
        std::fill (sumMag.begin(), sumMag.end(), 0.0);
        for (int k = 0; k < B; ++k) sumFreq[(size_t) k] = omega * k;

        for (int k = 0; k < B; ++k)
        {
            const double mag = std::abs (a[(size_t) k]), ph = std::arg (a[(size_t) k]);
            double dphi = ph - lastPhase[(size_t) k] - omega * k * H;
            dphi -= 2 * M_PI * std::round (dphi / (2 * M_PI));
            const double trueFreq = omega * k + dphi / H;          // rad per sample
            lastPhase[(size_t) k] = ph;
            const int kk = (int) std::lround (k * ratio);
            if (kk < B) { sumMag[(size_t) kk] += mag; sumFreq[(size_t) kk] = trueFreq * ratio; }
        }

        std::vector<std::complex<double>> y (N, 0.0);
        for (int k = 0; k < B; ++k)
        {
            sumPhase[(size_t) k] += sumFreq[(size_t) k] * H;
            y[(size_t) k] = std::polar (sumMag[(size_t) k], sumPhase[(size_t) k]);
            if (k > 0 && k < N / 2) y[(size_t) (N - k)] = std::conj (y[(size_t) k]);
        }
        fft (y, true);
        for (int k = 0; k < N; ++k)
            outAcc[(size_t) ((n + k) & mask)] += y[(size_t) k].real() / N * hann[(size_t) k];
    }

    std::vector<double> hann, inRing, outAcc, lastPhase, sumPhase, sumMag, sumFreq;
    int n = 0, cnt = 0;
};

// ------------------------------------------------------------------ scale snapping
// Nearest in-scale MIDI note to `midi`.
inline int snapToScale (double midi, int key, int sc)
{
    const int base = (int) std::floor (midi);
    int best = base;
    double bestD = 1e9;
    for (int n = base - 1; n <= base + 2; ++n)
    {
        const int idx = gl::scaleIndexOf (key, sc, n);
        const int m = gl::scaleNote (key, sc, idx);
        const double d = std::abs (m - midi);
        if (d < bestD) { bestD = d; best = m; }
    }
    return best;
}

// The note `steps` scale degrees above `midi` (in the scale).
inline int scaleStepsFrom (double midi, int key, int sc, int steps)
{
    const int idx = gl::scaleIndexOf (key, sc, snapToScale (midi, key, sc));
    return gl::scaleNote (key, sc, idx + steps);
}

// ------------------------------------------------------------------ one voice: tune + harmony + doubler
struct Params
{
    int key = 0, scale = 0;
    float speed = 0.1f;        // 0 = hard snap, 1 = slow glide. Default is near-hard so vibrato does not smear the grid
    float tuneMix = 1.f;       // how much corrected pitch vs original
    int harmony = 0;           // 0 off, 1 = 3rd, 2 = 5th, 3 = both
    float harmonyLevel = 0.5f;
    float doubler = 0.f;       // 0..1
    float width = 0.5f;        // doubler stereo spread
    float mix = 1.f;
};

class Engine
{
public:
    static constexpr int latency = Shifter::latency();

    void setSampleRate (double sr) { rate = sr; yin.setSampleRate (sr); reset(); }
    void reset()
    {
        yin.reset(); sh[0].reset(); sh[1].reset(); sh[2].reset(); dryDelay.clear(); std::fill (dbl.begin(), dbl.end(), 0.f);
        dpos = 0; logRatio = 0.0; targetLog = 0.0; voiced = false; note = 0.0; hLog[0] = hLog[1] = 0.0;
    }

    // one sample in, stereo out. Latency is `latency` samples (dry is delayed to match).
    void process (float in, const Params& p, float& outL, float& outR)
    {
        if (yin.push (in))
        {
            const double f = yin.frequency();
            voiced = f > 60.0 && f < 1200.0 && yin.confidence() < 0.2;
            if (voiced)
            {
                note = hzToMidi (f);
                const int tgt = snapToScale (note, p.key, p.scale);
                targetLog = (tgt - note) / 12.0 * std::log (2.0);
                const int h3 = scaleStepsFrom (note, p.key, p.scale, 2);
                const int h5 = scaleStepsFrom (note, p.key, p.scale, 4);
                hLog[0] = (h3 - note) / 12.0 * std::log (2.0);
                hLog[1] = (h5 - note) / 12.0 * std::log (2.0);
            }
            else targetLog = 0.0;
        }
        // glide: speed 0 -> ~3 ms, speed 1 -> ~120 ms
        const double tau = 0.003 + 0.117 * p.speed * p.speed;
        logRatio += (1.0 - std::exp (-1.0 / (tau * rate))) * (targetLog - logRatio);
        const double ratio = std::exp (logRatio);

        // corrected voice
        const float tuned = sh[0].process (in, ratio);
        float harm = 0.f; int nh = 0;
        if (p.harmony & 1) { harm += sh[1].process (in, ratio * (voiced ? std::exp (hLog[0]) : 1.0)); ++nh; }
        if (p.harmony & 2) { harm += sh[2].process (in, ratio * (voiced ? std::exp (hLog[1]) : 1.0)); ++nh; }
        if (nh == 2) harm *= 0.5f;
        const float body = tuned + harm * p.harmonyLevel;
        const float wetCorrected = dryDelay.read (latency) * (1.f - p.tuneMix) + body * p.tuneMix;

        // doubler: 18 ms and 24 ms taps from the dry input, panned apart for width
        dbl[(size_t) dpos] = in;
        const int n = (int) dbl.size();
        const float tapL = dbl[(size_t) ((dpos - (int) (0.018 * rate) + n) % n)];
        const float tapR = dbl[(size_t) ((dpos - (int) (0.024 * rate) + n) % n)];
        dpos = (dpos + 1) % n;
        const float w = p.width;
        const float dubL = tapL * p.doubler * (1.f - 0.5f * w);
        const float dubR = tapR * p.doubler * (0.5f + 0.5f * w);

        const float dryD = dryDelay.read (latency);
        dryDelay.write (in);
        const float mixL = wetCorrected + dubL;
        const float mixR = wetCorrected + dubR;
        outL = dryD * (1.f - p.mix) + mixL * p.mix;
        outR = dryD * (1.f - p.mix) + mixR * p.mix;
    }

    double detectedHz() const { return voiced ? midiToHz (note) : 0.0; }
    bool isVoiced() const { return voiced; }

private:
    double rate = 48000.0;
    Yin yin;
    Shifter sh[3];
    struct Delay
    {
        std::vector<float> b = std::vector<float> (4096, 0.f); int w = 0;
        void write (float x) { b[(size_t) w] = x; w = (w + 1) & 4095; }
        float read (int d) const { return b[(size_t) ((w - d + 4096) & 4095)]; }
        void clear() { std::fill (b.begin(), b.end(), 0.f); }
    } dryDelay;
    std::vector<float> dbl = std::vector<float> (4096, 0.f);
    int dpos = 0;
    double logRatio = 0.0, targetLog = 0.0, note = 0.0, hLog[2] = { 0, 0 };
    bool voiced = false;
};
} // namespace fl
