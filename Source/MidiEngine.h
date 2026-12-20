#pragma once
// Pure music-theory helpers for G33KY Logic. No JUCE types, so they are easy to test.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace gl
{
struct ScaleDef { const char* name; int n; int iv[8]; };
inline const ScaleDef scales[] = {
    { "Major",            7, { 0, 2, 4, 5, 7, 9, 11, 0 } },
    { "Natural Minor",    7, { 0, 2, 3, 5, 7, 8, 10, 0 } },
    { "Dorian",           7, { 0, 2, 3, 5, 7, 9, 10, 0 } },
    { "Phrygian",         7, { 0, 1, 3, 5, 7, 8, 10, 0 } },
    { "Lydian",           7, { 0, 2, 4, 6, 7, 9, 11, 0 } },
    { "Mixolydian",       7, { 0, 2, 4, 5, 7, 9, 10, 0 } },
    { "Harmonic Minor",   7, { 0, 2, 3, 5, 7, 8, 11, 0 } },
    { "Melodic Minor",    7, { 0, 2, 3, 5, 7, 9, 11, 0 } },
    { "Pentatonic Major", 5, { 0, 2, 4, 7, 9, 0, 0, 0 } },
    { "Pentatonic Minor", 5, { 0, 3, 5, 7, 10, 0, 0, 0 } },
    { "Blues",            6, { 0, 3, 5, 6, 7, 10, 0, 0 } },
};
constexpr int numScales = (int) (sizeof (scales) / sizeof (scales[0]));
inline const char* noteNames[12] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };

inline int floorDiv (int a, int b) { int q = a / b; if ((a % b != 0) && ((a < 0) != (b < 0))) --q; return q; }

// MIDI note of an absolute scale index (index 0 = root in octave 3, i.e. C3 = 48 for C).
inline int scaleNote (int root, int sc, int idx)
{
    const auto& s = scales[sc];
    const int oct = floorDiv (idx, s.n);
    return 48 + root + 12 * oct + s.iv[idx - oct * s.n];
}

// Nearest scale index to a MIDI note (ties go down).
inline int scaleIndexOf (int root, int sc, int note)
{
    int best = 0, bestD = 1000;
    for (int i = -30; i <= 70; ++i)
    {
        const int d = std::abs (scaleNote (root, sc, i) - note);
        if (d < bestD) { bestD = d; best = i; }
    }
    return best;
}

struct ChordDef { const char* name; const char* sym; int n; int iv[5]; };
inline const ChordDef chordDefs[] = {
    { "Major",         "",     3, { 0, 4, 7, 0, 0 } },
    { "Minor",         "m",    3, { 0, 3, 7, 0, 0 } },
    { "Diminished",    "dim",  3, { 0, 3, 6, 0, 0 } },
    { "Augmented",     "aug",  3, { 0, 4, 8, 0, 0 } },
    { "Sus2",          "sus2", 3, { 0, 2, 7, 0, 0 } },
    { "Sus4",          "sus4", 3, { 0, 5, 7, 0, 0 } },
    { "Major 7",       "maj7", 4, { 0, 4, 7, 11, 0 } },
    { "Minor 7",       "m7",   4, { 0, 3, 7, 10, 0 } },
    { "Dominant 7",    "7",    4, { 0, 4, 7, 10, 0 } },
    { "Half-dim 7",    "m7b5", 4, { 0, 3, 6, 10, 0 } },
    { "Major 9",       "maj9", 5, { 0, 4, 7, 11, 14 } },
    { "Minor 9",       "m9",   5, { 0, 3, 7, 10, 14 } },
    { "Add 9",         "add9", 4, { 0, 4, 7, 14, 0 } },
    { "Major 6",       "6",    4, { 0, 4, 7, 9, 0 } },
    { "Power (5th)",   "5",    2, { 0, 7, 0, 0, 0 } },
};
constexpr int numChordDefs = (int) (sizeof (chordDefs) / sizeof (chordDefs[0]));

inline std::vector<int> typedChord (int root, int type)
{
    std::vector<int> v;
    const auto& c = chordDefs[type];
    for (int i = 0; i < c.n; ++i) v.push_back (root + c.iv[i]);
    return v;
}

// Stack scale tones in thirds from a scale index. ext: 0 triad, 1 seventh, 2 ninth.
inline std::vector<int> diatonicChord (int root, int sc, int idx, int ext)
{
    std::vector<int> v;
    for (int i = 0; i < 3 + ext; ++i) v.push_back (scaleNote (root, sc, idx + 2 * i));
    return v;
}

struct Voicing { int inversion = 0; int spread = 0; int octave = 0; bool bass = false; };
// spread: 0 close, 1 open, 2 drop-2, 3 wide
inline void applyVoicing (std::vector<int>& v, const Voicing& vo, int rootNote)
{
    if (v.empty()) return;
    std::sort (v.begin(), v.end());
    for (int i = 0; i < vo.inversion; ++i) { v.front() += 12; std::sort (v.begin(), v.end()); }
    for (int i = 0; i > vo.inversion; --i) { v.back() -= 12; std::sort (v.begin(), v.end()); }
    if (v.size() >= 3)
    {
        if (vo.spread == 1) v[1] += 12;
        else if (vo.spread == 2) v[v.size() - 2] -= 12;
        else if (vo.spread == 3) { v[1] += 12; v[0] -= 12; }
    }
    std::sort (v.begin(), v.end());
    for (auto& n : v) n += 12 * vo.octave;
    if (vo.bass)
    {
        int b = rootNote + 12 * vo.octave;
        while (b >= v.front()) b -= 12;
        v.push_back (b);
    }
    std::sort (v.begin(), v.end());
    v.erase (std::unique (v.begin(), v.end()), v.end());
    v.erase (std::remove_if (v.begin(), v.end(), [] (int n) { return n < 0 || n > 127; }), v.end());
}

// "Cmaj7" style name for a set of sounding notes, or "" if nothing matches.
inline std::string chordName (const std::vector<int>& notes)
{
    if (notes.size() < 2) return {};
    unsigned mask = 0;
    for (int n : notes) mask |= 1u << (((n % 12) + 12) % 12);
    std::vector<int> order;
    order.push_back (((notes.front() % 12) + 12) % 12);
    for (int pc = 0; pc < 12; ++pc) if (pc != order[0]) order.push_back (pc);
    static const int pref[] = { 6, 7, 8, 9, 10, 11, 12, 13, 0, 1, 2, 3, 4, 5, 14 };
    for (int root : order)
    {
        if (! (mask & (1u << root))) continue;
        for (int ci : pref)
        {
            unsigned m = 0;
            for (int i = 0; i < chordDefs[ci].n; ++i) m |= 1u << ((root + chordDefs[ci].iv[i]) % 12);
            if (m == mask) return std::string (noteNames[root]) + chordDefs[ci].sym;
        }
    }
    return {};
}

// ---------------- arpeggiator ----------------
// pattern: 0 up, 1 down, 2 up/down, 3 down/up, 4 random, 5 as played, 6 chord
inline std::vector<int> arpSequence (const std::vector<int>& asPlayed, int pattern, int octaves)
{
    if (asPlayed.empty()) return {};
    std::vector<int> base = asPlayed;
    if (pattern != 5) std::sort (base.begin(), base.end());
    std::vector<int> ex;
    for (int o = 0; o < octaves; ++o) for (int n : base) if (n + 12 * o <= 127) ex.push_back (n + 12 * o);
    if (ex.empty()) return {};
    auto desc = ex; std::reverse (desc.begin(), desc.end());
    switch (pattern)
    {
        case 1: return desc;
        case 2: case 3:
        {
            if (ex.size() < 3) return pattern == 2 ? ex : desc;
            std::vector<int> r = pattern == 2 ? ex : desc;
            const auto& back = pattern == 2 ? desc : ex;
            for (size_t i = 1; i + 1 < back.size(); ++i) r.push_back (back[i]);
            return r;
        }
        default: return ex;
    }
}

// ---------------- melody generator ----------------
struct MelStep { int idx = -9999; int len = 1; };  // idx = absolute scale index, -9999 = rest

struct Rng
{
    uint32_t s;
    explicit Rng (uint32_t seed) : s (seed * 2654435761u + 0x9e3779b9u) { if (s == 0) s = 1; next(); next(); }
    uint32_t next() { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return s; }
    float f() { return (float) (next() & 0xffffff) / 16777216.f; }
    int range (int lo, int hi) { return lo + (int) (f() * (float) (hi - lo + 1)) % (hi - lo + 1); }
};

inline std::vector<MelStep> generateMelody (uint32_t seed, int steps, int stepsPerBeat, float density, int rangeOct, int baseOct, int sc)
{
    std::vector<MelStep> pat ((size_t) steps);
    const int n = scales[sc].n;
    Rng r (seed);
    const int lo = n * (1 + baseOct), hi = lo + n * std::max (1, rangeOct);
    int cur = lo + n / 2 + (int) (r.f() * (float) n);
    cur = std::min (cur, hi);
    auto isChordTone = [&] (int idx) { const int d = ((idx % n) + n) % n; return d == 0 || d == 2 || d == 4 % n; };
    int s = 0;
    const int beat = std::max (1, stepsPerBeat);
    while (s < steps)
    {
        const bool downbeat = (s % (beat * 4)) == 0, strong = (s % beat) == 0;
        float p = downbeat ? 0.55f + 0.45f * density : strong ? 0.25f + 0.65f * density : 0.1f + 0.6f * density * density;
        if (r.f() < p)
        {
            static const int moves[] = { -3, -2, -1, -1, 0, 1, 1, 2, 3 };
            int target = cur + moves[r.range (0, 8)];
            target = std::max (lo, std::min (hi, target));
            if (downbeat || (strong && r.f() < 0.5f))
            {
                for (int d = 0; d <= n; ++d)
                {
                    if (isChordTone (target + d) && target + d <= hi) { target += d; break; }
                    if (isChordTone (target - d) && target - d >= lo) { target -= d; break; }
                }
            }
            if (s == 0) { target = lo; while (target % n != 0 && target < hi) ++target; }
            cur = target;
            int len = 1 + (r.f() < 0.3f ? beat / 2 + 1 : 0) + (r.f() < 0.12f ? beat : 0);
            len = std::max (1, std::min (len, steps - s));
            pat[(size_t) s] = { cur, len };
            s += len;
        }
        else ++s;
    }
    // resolve: last sounding note lands on the root
    for (int i = steps - 1; i >= 0; --i)
        if (pat[(size_t) i].idx != -9999)
        {
            int t = pat[(size_t) i].idx;
            while (((t % n) + n) % n != 0 && t > lo) --t;
            pat[(size_t) i].idx = std::max (lo, t);
            break;
        }
    return pat;
}

// ---------------- progressions ----------------
struct ProgDef { const char* name; int n; int deg[8]; };
inline const ProgDef progs[] = {
    { "1-5-6-4  (pop)",        4, { 1, 5, 6, 4, 0, 0, 0, 0 } },
    { "6-4-1-5  (sad pop)",    4, { 6, 4, 1, 5, 0, 0, 0, 0 } },
    { "1-6-4-5  (50s)",        4, { 1, 6, 4, 5, 0, 0, 0, 0 } },
    { "2-5-1-1  (jazzy)",      4, { 2, 5, 1, 1, 0, 0, 0, 0 } },
    { "1-6-3-7  (dark minor)", 4, { 1, 6, 3, 7, 0, 0, 0, 0 } },
    { "1-4-7-6  (andalusian)", 4, { 1, 4, 7, 6, 0, 0, 0, 0 } },
    { "1-7-6-5  (descent)",    4, { 1, 7, 6, 5, 0, 0, 0, 0 } },
    { "1-4-5-4  (rock)",       4, { 1, 4, 5, 4, 0, 0, 0, 0 } },
};
constexpr int numProgs = (int) (sizeof (progs) / sizeof (progs[0]));   // index numProgs = "Random"

inline std::vector<int> progressionDegrees (int preset, uint32_t seed, int sc)
{
    std::vector<int> d;
    if (preset >= 0 && preset < numProgs) { for (int i = 0; i < progs[preset].n; ++i) d.push_back (progs[preset].deg[i]); return d; }
    Rng r (seed);
    const int top = std::min (scales[sc].n, 7);
    d.push_back (1);
    for (int i = 1; i < 3; ++i)
    {
        int x; do { x = r.range (2, top); } while (x == d.back());
        d.push_back (x);
    }
    static const int ends[] = { 5, 4, 5, 1 };
    int e = ends[r.range (0, 3)]; if (e > top) e = top;
    d.push_back (e);
    return d;
}
} // namespace gl
