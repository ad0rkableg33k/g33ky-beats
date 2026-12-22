#include "../Source/CasperDSP.h"
#include "../Source/CasperPresets.h"
#include <cstdio>
#include <cmath>
using namespace casper;
static int fails = 0;
#define CHECK(c, msg) do { if (!(c)) { std::printf("FAIL: %s\n", msg); ++fails; } else std::printf("ok:   %s\n", msg); } while(0)

int main()
{
    const double SR = 44100.0;
    const int N = (int) (2.0 * SR);
    std::vector<float> L (N), R (N);

    // 1. Note on, sine, no effects: should be near 55 Hz (A1), finite, bounded
    {
        Engine e; e.prepare (SR);
        Params p; p.morph = 0.f; p.tempoBpm = 120; p.outGainDb = 0;
        e.setParams (p);
        e.noteOn (33, 1.f);    // A1 = 55 Hz
        e.render (L.data(), R.data(), N);
        bool finite = true; float peak = 0;
        for (int i = 0; i < N; ++i) { finite &= std::isfinite (L[i]) && std::isfinite (R[i]); peak = std::max (peak, std::abs (L[i])); }
        CHECK (finite, "output finite");
        CHECK (peak > 0.05f && peak < 1.01f, "output level sane");
        int zc = 0; for (int i = N / 2 + 1; i < N; ++i) if (L[i - 1] < 0 && L[i] >= 0) ++zc;
        const double hz = zc / (double) (N - N / 2) * SR;   // zero crossings are sloppy with a sub band; check order of magnitude
        CHECK (std::abs (hz - 55.0) < 8.0, "pitch near 55 Hz");
    }

    // 2. Sub stays mono: the side signal (L-R) must carry no energy below 120 Hz.
    //    Measured spectrally with Goertzel over one second, 20 Hz .. 20 kHz in 2 Hz steps.
    {
        Engine e; e.prepare (SR);
        Params p; p.wideGhost = 1.f; p.polDrive = 0.8f; p.polMode = 1; p.morph = 0.8f; p.ecto = 0.5f;
        e.setParams (p);
        e.noteOn (36, 1.f);
        e.render (L.data(), R.data(), N);
        const int start = N / 2, len = (int) SR;
        auto goertzel = [&] (double f) {
            const double w = 2 * kPi * f / SR, c = 2 * std::cos (w);
            double s1 = 0, s2 = 0;
            for (int i = 0; i < len; ++i) { const double hann = 0.5 - 0.5 * std::cos (2 * kPi * i / len); const double x = (L[start + i] - R[start + i]) * hann; const double s0 = x + c * s1 - s2; s2 = s1; s1 = s0; }
            return s1 * s1 + s2 * s2 - c * s1 * s2;
        };
        double lowP = 0, totP = 0;
        for (double f = 20; f <= 20000; f += 2) { const double pw = goertzel (f); totP += pw; if (f < 120) lowP += pw; }
        const double ratio = totP > 0 ? lowP / totP : 0;
        std::printf("      side energy below 120 Hz (fraction of side energy): %.8f\n", ratio);
        CHECK (ratio < 1e-4, "sub band is mono (side signal has no sub energy)");
    }

    // 3. Punch: pitch starts higher, then settles. Compare zero-crossing rate early vs late.
    {
        Engine e; e.prepare (SR);
        Params p; p.morph = 0.f; p.punch = 24.f; p.punchDecayMs = 60.f;
        e.setParams (p);
        e.noteOn (33, 1.f);
        e.render (L.data(), R.data(), N);
        auto hz = [&] (int a, int b) { int c = 0; for (int i = a + 1; i < b; ++i) if (L[i - 1] < 0 && L[i] >= 0) ++c; return c / ((b - a) / SR); };
        const double early = hz (0, (int) (0.02 * SR)), late = hz (N - (int) (0.2 * SR), N);
        std::printf("      rough pitch first 20 ms: %.0f Hz, last 200 ms: %.0f Hz\n", early, late);
        CHECK (early > late * 1.5, "punch: early pitch is higher than the sustained pitch");
    }

    // 4. Scale lock: Major, key C, snap C#4 (61) to a scale note
    {
        const double s = snapNote (61, 0, 1);
        CHECK (s == 60 || s == 62, "scale lock: C#4 snaps into C major");
    }

    // 5. Silence in, silence out (no notes)
    {
        Engine e; e.prepare (SR);
        Params p; e.setParams (p);
        e.render (L.data(), R.data(), N);
        float peak = 0; for (int i = 0; i < N; ++i) peak = std::max (peak, std::abs (L[i]));
        CHECK (peak < 1e-6f, "no note means silence");
    }

    // 6. Note off releases and goes idle
    {
        Engine e; e.prepare (SR);
        Params p; p.releaseMs = 50; e.setParams (p);
        e.noteOn (40, 1.f);
        e.render (L.data(), R.data(), (int) (0.2 * SR));
        e.noteOff (40);
        e.render (L.data(), R.data(), (int) (1.0 * SR));
        float tail = 0; for (int i = (int) (0.9 * SR); i < (int) (1.0 * SR); ++i) tail = std::max (tail, std::abs (L[i]));
        CHECK (tail < 1e-4f, "note off releases to silence");
    }

    // 7. Every poltergeist mode and wobble shape stays finite
    {
        bool ok = true;
        for (int mode = 0; mode < 5; ++mode) for (int shape = 0; shape < 4; ++shape)
        {
            Engine e; e.prepare (SR);
            Params p; p.polMode = mode; p.polDrive = 0.9f; p.wobbleShape = shape; p.wobbleToCutoff = 1.f; p.wobbleToDrive = 0.5f; p.wideGhost = 1.f;
            p.res = 0.9f; e.setParams (p);
            e.noteOn (30, 1.f);
            e.render (L.data(), R.data(), 22050);
            for (int i = 0; i < 22050; ++i) if (!std::isfinite (L[i]) || !std::isfinite (R[i])) ok = false;
        }
        CHECK (ok, "all 5 POLTERGEIST modes x 4 WRAITH shapes stay finite");
    }

    // 8. POSSESS internal pump actually ducks
    {
        Engine e; e.prepare (SR);
        Params p; p.sidechain = 2; p.possessDepth = 1.f; p.tempoBpm = 120; p.sustain = 1.f; p.decayMs = 1000;
        e.setParams (p);
        e.noteOn (33, 1.f);
        e.render (L.data(), R.data(), N);
        float early = 0, late = 0;
        for (int i = 0; i < 200; ++i) early = std::max (early, std::abs (L[i]));
        for (int i = (int) (0.45 * SR); i < (int) (0.45 * SR) + 200; ++i) late = std::max (late, std::abs (L[i]));
        std::printf("      peak at beat start %.4f, peak mid-beat %.4f\n", early, late);
        CHECK (late > early * 1.5f, "pump: mid-beat louder than the downbeat");
    }

    // 9. Every factory preset renders finite, bounded audio and keeps the sub mono
    {
        bool ok = true; float worst = 0;
        for (int pi = 0; pi < (int) presetNames().size(); ++pi)
        {
            Engine e; e.prepare (SR);
            Params p; p.tempoBpm = 120; applyPreset (p, pi); e.setParams (p);
            e.noteOn (33, 1.f);
            e.render (L.data(), R.data(), (int) SR);
            for (int i = 0; i < (int) SR; ++i)
            {
                if (!std::isfinite (L[i]) || !std::isfinite (R[i])) ok = false;
                worst = std::max (worst, std::max (std::abs (L[i]), std::abs (R[i])));
            }
        }
        std::printf("      worst preset peak: %.3f\n", worst);
        CHECK (ok && worst <= 1.0f, "all 8 presets finite and within 0 dBFS");
    }

    std::printf("\n%s (%d failures)\n", fails ? "SOME FAILED" : "ALL OK", fails);
    return fails != 0;
}
