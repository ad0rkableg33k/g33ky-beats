#pragma once
// Factory presets. Each one overrides only the sound. Key, scale, scale lock, HAUNT and legato
// belong to the player, so presets never touch them.
#include "CasperDSP.h"
#include <vector>

namespace casper
{

struct PresetInfo { const char* name; };

inline const std::vector<PresetInfo>& presetNames()
{
    static const std::vector<PresetInfo> names {
        { "Clean Spinz 808" }, { "UK Drill Slide" }, { "Blown Trunk Trap" }, { "Zaytoven Thump" },
        { "Classic Dubstep Wobble" }, { "Metallic Riddim Growl" }, { "Dark Reese Glide" }, { "Sub-Zero Pluck" },
    };
    return names;
}

// Apply preset i to a Params, leaving the player's header settings alone.
inline void applyPreset (Params& p, int i)
{
    // start from a clean, neutral sound each time
    const Params base {};
    p.morph = base.morph; p.ecto = base.ecto; p.ectoRatio = base.ectoRatio; p.punch = base.punch;
    p.punchDecayMs = base.punchDecayMs; p.click = base.click; p.wideGhost = base.wideGhost;
    p.polMode = base.polMode; p.polDrive = base.polDrive; p.cutoffHz = base.cutoffHz; p.res = base.res;
    p.wobbleDiv = base.wobbleDiv; p.wobbleShape = base.wobbleShape; p.wobbleToCutoff = base.wobbleToCutoff;
    p.wobbleToDrive = base.wobbleToDrive;
    p.attackMs = base.attackMs; p.holdMs = base.holdMs; p.decayMs = base.decayMs; p.sustain = base.sustain;
    p.releaseMs = base.releaseMs; p.sidechain = base.sidechain; p.possessDepth = base.possessDepth;
    p.possessReleaseMs = base.possessReleaseMs; p.drive = base.drive; p.outGainDb = base.outGainDb;

    switch (i)
    {
        case 0: // Clean Spinz 808: pure sine, big pitch drop, a little click
            p.punch = 12.f; p.punchDecayMs = 60.f; p.click = 0.2f;
            p.decayMs = 600.f; p.sustain = 0.8f; p.releaseMs = 300.f;
            break;
        case 1: // UK Drill Slide: a touch of triangle, slidey glide (see header HAUNT), light grit
            p.morph = 0.3f; p.punch = 6.f; p.punchDecayMs = 40.f;
            p.polMode = 0; p.polDrive = 0.1f; p.releaseMs = 200.f;
            break;
        case 2: // Blown Trunk Trap: hard clip, big click, fat output
            p.morph = 0.1f; p.punch = 18.f; p.punchDecayMs = 90.f; p.click = 0.3f;
            p.polMode = 1; p.polDrive = 0.5f; p.drive = 0.4f;
            break;
        case 3: // Zaytoven Thump: sine thump with warm tube bite
            p.punch = 10.f; p.punchDecayMs = 50.f;
            p.polMode = 0; p.polDrive = 0.2f; p.drive = 0.2f;
            break;
        case 4: // Classic Dubstep Wobble: saw-ish body, quarter-note wobble on the cutoff
            p.morph = 0.6f; p.wideGhost = 0.5f; p.cutoffHz = 1200.f; p.res = 0.5f;
            p.wobbleDiv = 2; p.wobbleShape = 0; p.wobbleToCutoff = 0.8f; p.polDrive = 0.3f;
            break;
        case 5: // Metallic Riddim Growl: FM growl, wavefold, eighth-note drive wobble
            p.morph = 0.8f; p.ecto = 0.6f; p.ectoRatio = 3.5f; p.polMode = 2; p.polDrive = 0.5f;
            p.wobbleDiv = 3; p.wobbleShape = 2; p.wobbleToDrive = 0.6f; p.wideGhost = 0.3f; p.res = 0.4f;
            break;
        case 6: // Dark Reese Glide: wide detuned saw, dark filter, long glide on the header
            p.morph = 0.7f; p.wideGhost = 0.9f; p.polMode = 0; p.polDrive = 0.3f;
            p.cutoffHz = 900.f; p.res = 0.3f; p.wobbleDiv = 2; p.wobbleToCutoff = 0.2f;
            break;
        case 7: // Sub-Zero Pluck: short, hard pitch-dropped pluck with a sharp click
            p.punch = 24.f; p.punchDecayMs = 25.f; p.click = 0.5f; p.attackMs = 0.5f;
            p.decayMs = 150.f; p.sustain = 0.f; p.releaseMs = 80.f;
            break;
        default: break;
    }
}

} // namespace casper
