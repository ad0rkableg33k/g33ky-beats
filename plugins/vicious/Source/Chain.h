#pragma once
#include <array>

// Eight effects, two knobs each. All knobs run 0..1.
namespace chain
{
constexpr int numFx = 8, numSources = 5;
enum Fx { eq, comp, sat, chorus, phaser, delay, reverb, limiter };

inline const char* const ids[numFx]   = { "eq", "comp", "sat", "chorus", "phaser", "delay", "reverb", "limiter" };
inline const char* const names[numFx] = { "EQ", "Compressor", "Saturation", "Chorus", "Phaser", "Delay", "Reverb", "Limiter" };
inline const char* const knobA[numFx] = { "Low", "Squeeze", "Drive", "Rate", "Rate", "Time", "Size", "Push" };
inline const char* const knobB[numFx] = { "High", "Attack", "Mix", "Mix", "Mix", "Mix", "Mix", "Release" };
inline const char* const sources[numSources] = { "Vocals", "Drums", "Bass", "Keys", "Whole mix" };

struct Rule { float chance, aMin, aMax, bMin, bMax; };

// The taste lives here. Tune by ear.
inline const Rule rules[numSources][numFx] = {
  // Vocals
  { {1.f,.30f,.50f,.55f,.75f}, {1.f,.35f,.65f,.20f,.50f}, {.5f,.10f,.35f,.20f,.50f}, {.3f,.10f,.35f,.10f,.30f},
    {.05f,.05f,.20f,.10f,.20f}, {.6f,.20f,.55f,.08f,.22f}, {.8f,.20f,.55f,.08f,.25f}, {.6f,.05f,.30f,.30f,.60f} },
  // Drums
  { {1.f,.55f,.75f,.50f,.70f}, {1.f,.40f,.75f,.45f,.80f}, {.8f,.20f,.55f,.30f,.70f}, {0.f,0,0,0,0},
    {.08f,.05f,.25f,.10f,.25f}, {.05f,.10f,.30f,.05f,.12f}, {.5f,.10f,.35f,.05f,.18f}, {1.f,.15f,.45f,.15f,.40f} },
  // Bass
  { {1.f,.55f,.70f,.35f,.55f}, {1.f,.45f,.75f,.30f,.60f}, {.8f,.20f,.55f,.20f,.55f}, {.15f,.05f,.25f,.08f,.20f},
    {.05f,.05f,.20f,.08f,.18f}, {0.f,0,0,0,0}, {0.f,0,0,0,0}, {.7f,.10f,.30f,.35f,.65f} },
  // Keys
  { {1.f,.40f,.55f,.45f,.70f}, {.6f,.20f,.45f,.30f,.60f}, {.3f,.05f,.30f,.20f,.40f}, {.7f,.10f,.50f,.20f,.50f},
    {.3f,.10f,.45f,.15f,.45f}, {.5f,.25f,.65f,.10f,.30f}, {.8f,.35f,.75f,.12f,.35f}, {.4f,.05f,.20f,.30f,.60f} },
  // Whole mix
  { {1.f,.45f,.60f,.50f,.65f}, {1.f,.15f,.35f,.50f,.80f}, {.4f,.05f,.20f,.15f,.35f}, {0.f,0,0,0,0},
    {0.f,0,0,0,0}, {0.f,0,0,0,0}, {.1f,.10f,.25f,.02f,.06f}, {1.f,.10f,.35f,.30f,.60f} },
};
}
