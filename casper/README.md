# Ca$per Logic (in progress)

808 and heavy bass synth. AU and VST3 for Logic. Not in the CMake build yet.

## Done
- `Source/CasperDSP.h`: DSP core, plain C++. Morph oscillator, ECTOPLASM FM, PUNCH pitch drop, CLICK,
  LR8 120 Hz crossover in mid/side (sub is mono by construction), POLTERGEIST (Tube, Hard Clip,
  Wavefold, Bitcrush, Formant/Comb), WIDE GHOST unison, resonant SVF low-pass, WRAITH LFO (tempo-synced),
  AHDSR, POSSESS (external sidechain or internal 1/4 pump), per-channel soft clip with a 0 dBFS clamp.
  Monophonic last-note priority, HAUNT glide, legato, scale lock.
- `Source/CasperPresets.h`: the 8 factory presets. Presets set sound only, never key/scale/HAUNT/legato.
- `Source/CasperParameters.h`: JUCE parameter tree, `readParams()` and `writeSoundParams()`.
  Syntax-checked against JUCE headers, not yet built into a plugin.
- `test/dsp_test.cpp`: standalone DSP tests. Run with `g++ -O2 -std=c++17 dsp_test.cpp -o dsp_test && ./dsp_test`.
  12 checks, all passing.

## Not yet
- Processor and editor (APVTS hookup, bottom bar, scope, keyboard, 16-step sequencer, Drag MIDI).
- SUMMON randomiser (musically limited, keeps the sub clean).
- CMake target, Mac CI job, auval.

## Decisions to confirm
- WRAITH "Drive/FM": wobble routes to POLTERGEIST drive only. FM routing from the LFO is not built.
- POSSESS depth 1.0 with the internal pump mutes the downbeat completely. Intended, but check it.
- Sub mono is measured on the side signal (L-R) below 120 Hz, at about -50 dB or better.
