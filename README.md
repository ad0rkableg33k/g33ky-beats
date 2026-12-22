<p align="center"><img src="assets/g33ky.png" width="220" alt="G33KY Dragon"></p>

# Beats by G33KY Dragon

Free audio plugins for Logic Pro and other DAWs. Mac builds come out of GitHub Actions. Site: https://ad0rkableg33k.github.io/g33ky-beats/

| Plugin | What it is | Type | Plugin code |
|---|---|---|---|
| Vicious Logic | FX chain generator, Listen mode, Master section | Audio FX (AU + VST3) | `aufx Vlgc Ad0k` |
| Drumpster Logic | Drum machine: 16 pads, step sequencer, synth kit, load your own samples | Instrument (AU + VST3) | `aumu Vdrm Ad0k` |
| G33KY Logic | Chords, progressions, arp and melody. Vibes, chord pads with locks, step grids, drag-out MIDI | MIDI FX (AU + VST3) | `aumi Gkyl Ad0k` |
| G33KY Logic Synth | Same engine with a built-in preview sound | Instrument (AU + VST3) | `aumu Gkys Ad0k` |
| Faded Logic | Vocal tuning, 3rd/5th harmony, doubler. Latency about 46 ms at 44.1 kHz | Audio FX (AU + VST3) | `aufx Fdlg Ad0k` |

Company name in every plugin: **G33KY Dragon**.

## Install on a Mac
1. Download `ViciousLogic-mac.zip` from the latest release.
2. Unzip it, open Terminal, type `bash ` (with a space), drag `install.command` into the window, press Return.
3. Restart Logic.

Where to find each plugin in Logic:
- Vicious Logic and Faded Logic: an audio track, **Audio FX > Audio Units > G33KY Dragon**.
- Drumpster Logic: a Software Instrument track, **AU Instruments > G33KY Dragon**.
- G33KY Logic: a Software Instrument track with any synth, in the **MIDI FX** slot.
- G33KY Logic Synth: a Software Instrument track, **AU Instruments > G33KY Dragon**.

The installer copies the plugins into `~/Library/Audio/Plug-Ins` and removes the macOS quarantine flag. Only run it on files you trust. The plugins are not notarized by Apple.

Manual quarantine removal, if you copied a plugin by hand:

    xattr -dr com.apple.quarantine ~/Library/Audio/Plug-Ins/Components/"Vicious Logic.component"

## Build and release
- Pushes that touch `CMakeLists.txt`, `plugins/**`, `shared/**`, `install.command`, the workflow, or the plugin art run `.github/workflows/mac.yml`.
- The workflow builds every target as a universal binary, code-signs it ad hoc, runs `auval` on each AU, zips everything with the installer, and publishes a `build-N` release marked latest.
- The download link on the site always points at `releases/latest/download/ViciousLogic-mac.zip`, so a new release updates the site without edits.
- Local build: JUCE 8 with CMake. Each plugin is a `juce_add_plugin` target. Art goes through `juce_add_binary_data`.

## Site
- `index.html`: the hub. Plugin cards, download button, install steps.
- `vicious.html` (`style.css`, `fx.css`, `fx.js`), `drumpster.html` (`drumpster.css`), `geeky.html` (`geeky.css`), `faded.html`: one page per plugin.
- `hub.css`: hub styles. Animated art is WebP, with a still poster for users who have reduced motion turned on.

## Known limits
- Nothing has been run inside Logic Pro by a human yet. Drag-out MIDI from G33KY Logic is untested on a real Mac. Save MIDI is the fallback.
- Faded Logic has only been tested on synthetic voices. Expect the first real vocal to show what needs tuning.
- Vicious Logic loudness is an estimate, not a certified meter. Listen ignores audio quieter than -55 dBFS.

## Tune the taste
`plugins/vicious/Source/Chain.h` holds the chance and range of every Vicious Logic effect per source. `plugins/geeky/Source/Geeky.cpp` holds the G33KY vibes. `plugins/faded/Source/FadedDSP.h` holds the pitch-correction engine.

## Licence
Built on JUCE, which is AGPLv3 or commercial/free-tier licensed. Check juce.com before any release.
