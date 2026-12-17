# FizzBox: generative groovebox for Android

A 16-track groovebox for your phone, built for portrait:

* **Home screen**: the top half shows 16 track squares, which start empty. The bottom half has 16 punch-in FX pads that you hold and slide like an XY pad.
* **Machines**: tap an empty square to pick a machine and a sound type. Each machine is its own unit with its own look.
  * **PULSE DR-8** is an analog-style drum voice with a brushed-metal panel and orange LEDs. It has an oscillator (sine/tri/saw/square/noise/metal) with a pitch envelope, FM, a click transient, a noise layer with clap bursts, an amp envelope with curve, an LP/BP/HP filter, drive and bitcrush.
  * **GRIT FM-3** is a 3-operator FM synth with a black panel and a green CRT. It has 6 algorithms, modulator waves, feedback, detune, sub, noise, wavefolder, 4 dirt types, and a nonlinear ladder filter (LP24/LP12/BP/HP) with its own envelope. It also has drift, stereo width and **3 LFOs** that can modulate almost every control, including the amp envelope, the FX sends, FM depth and the other LFOs. LFOs have a FREE, TRIG, ONE or **STEP** mode. STEP holds a new value on every step.
  * **RAZOR BR-1** is a breakbeat chopper with a hazard-yellow panel. Load any loop (LOAD opens the phone's file picker) or pick one of 6 built-in breaks. It finds the hits, guesses bars and tempo, chops into 4–64 slices (GRID snaps to the beat, HITS cuts at every hit) and tags each slice as kick, snare, ghost, hat or other. The generator writes jungle, DnB, breakcore, halftime or "original order" patterns from those tags, keeping the backbeat, with rolls, ghost notes and fills. It also adds FX here and there as step locks: reverse, pitch drop, tape stop, comb, delay, stutter, crush and tape wobble. Per slice or per step you get pitch, FIT to tempo, reverse, bend, start, length, envelope, filter, comb, bits/sample rate, drive and tape.
  * **CANOPY CH-12** is a chord machine with a night-canopy look and 12 chord pads. Play them live, record them with REC (quantized while playing; step by step when stopped) or switch to STEPS to edit. Chords come from the 100 J-6 chord sets, or are built from root, type, inversion and voicing. Every chord has at least 4 voices, and THICKEN adds up to 8. The sound is a 12-voice wavetable synth: 8 waves per table that MORPH smoothly, with a morph envelope and LFO, detune, sub, a filter with its own envelope, and chorus. FEEL plays chords, strums or arpeggios, with an optional human timing feel.
* **16 punch-in FX**, all tempo-synced: lowpass, highpass, wobble, gate, stutter, roll, reverse, tape stop, delay throw, wash, flanger, comb, crush, distort, pump and fill. You can hold several at once.
* **Tracks and steps**: 16 tracks of up to 128 steps, each with its own length and speed (polymeters and triplets). There is swing, plus velocity, chance, ratchets, choke groups and parameter locks on every step.
* **Presets by category**: kicks, snares, claps, closed and open hats, toms, percussion and cymbals, plus FM bass, leads, bells, plucks, pads and FX, break kits (jungle, DnB, breakcore, halftime, raw) and chord sounds (pads, keys, stabs, plucks, dream). You can also save your own.
* **Generative tools**:
  * 🎲 rolls a new pattern for one track.
  * ✨ rolls a whole groove in one key, and on an empty project it sets up a kit first.
  * Euclid spreads hits evenly.
  * SPICE varies controls per step.
  * EVOLVE changes the pattern a little every loop.
  * ❄ FREEZE protects steps from the dice.
  * ↶ undoes, several steps back.

## Install on your phone

1. Download `dist/FizzBox-0.3.0.apk` to the phone.
2. Open it. Android asks to allow installs from that app (browser/Files): allow it and tap **Install**.
3. Launch **FizzBox**. It shows a short "How to play" sheet the first time.

All builds are signed with the same sideload key (`android/app/fizzbox-sideload.jks`), so a new version installs over the old one and keeps your projects. Don't uninstall first: that deletes your projects and loaded breaks.

Breaks you load are copied into the app's own storage (IndexedDB), so projects keep working if the original file is moved. The built-in breaks are original, synthesized loops. FIT stretches a break to the tempo by resampling, so its pitch moves with the tempo, as on classic samplers.

## Quick controls

| Do this | To |
|---|---|
| Tap an empty square | pick a machine and a sound type (comes with a pattern) |
| Tap / **hold** a track square | open its machine / mute it |
| **Hold** an FX pad and slide | engage the effect and play it with X/Y |
| Tap a step / swipe across steps | toggle / paint steps |
| **Hold** a step, then turn any control | lock that value to the step |
| Drag a control up/right or down/left | change it (double-tap resets or removes the lock) |
| ‹ › on the machine screen, tap the name | next/previous sound, full sound list |
| 🎲 on a control (bottom left) | let SPICE vary that control per step |

## How it's built

```
web/                 the app (no dependencies, no build step)
  js/dsp-worklet.js  audio thread: sample-accurate sequencer, drum, FM, break and wavetable chord voices, LFOs, punch FX, delay, reverb, limiter
  js/params.js       parameter definitions shared by UI and audio thread
  js/presets.js      factory sounds
  js/gen.js          rhythm/melody generators, euclid, evolve, sound dice
  js/state.js        project model, validation, storage, migration of v0.1 projects
  js/punch.js        punch-in FX pads
  js/breaks.js       break analysis: onsets, tempo/bars guess, chopping, slice roles, built-in breaks, sample storage
  js/breakgen.js     break and chord pattern generators
  js/chords.js       chord pads, J-6 chord sets (j6.js), voicings
  js/wavetables.js   band-limited morphing wavetables for CANOPY
  js/main.js         views: home, machines, mixer
android/             tiny Java WebView shell; serves web/ from assets over https (needed for AudioWorklet)
tests/               engine tests (Node) and UI tests (Playwright, 360×780 portrait phone viewport)
```

The sequencer runs inside the AudioWorklet, so timing is sample-accurate and does not depend on the UI thread. The UI only sends edits and displays playhead events. It delays them by the output latency so the lights match the sound.

### Develop

```sh
cd groovebox
npm test                                   # engine + UI tests
python3 -m http.server -d web 8000         # then open http://localhost:8000 in Chrome (phone-sized window)
cd android && ./gradlew assembleRelease    # needs the Android SDK (platform 35)
```
