# FizzBox: generative groovebox for Android

A 16-track groovebox for your phone, built for portrait:

* **Home screen**: the top half shows 16 track squares, which start empty. The bottom half has 16 punch-in FX pads that you hold and slide like an XY pad.
* **Machines**: tap an empty square to pick a machine and a sound type. Each machine is its own unit with its own look.
  * **PULSE DR-8** is an analog-style drum voice with a brushed-metal panel and orange LEDs. It has an oscillator (sine/tri/saw/square/noise/metal) with a pitch envelope, FM, a click transient, a noise layer with clap bursts, an amp envelope with curve, an LP/BP/HP filter, drive and bitcrush.
  * **GRIT FM-3** is a 3-operator FM synth with a black panel and a green CRT. It has 6 algorithms, modulator waves, feedback, detune, sub, noise, wavefolder, 4 dirt types, and a nonlinear ladder filter (LP24/LP12/BP/HP) with its own envelope. It also has drift, stereo width and **3 LFOs** that can modulate almost every control, including the amp envelope, the FX sends, FM depth and the other LFOs. LFOs have a FREE, TRIG, ONE or **STEP** mode. STEP holds a new value on every step.
* **16 punch-in FX**, all tempo-synced: lowpass, highpass, wobble, gate, stutter, roll, reverse, tape stop, delay throw, wash, flanger, comb, crush, distort, pump and fill. You can hold several at once.
* **Tracks and steps**: 16 tracks of up to 128 steps, each with its own length and speed (polymeters and triplets). There is swing, plus velocity, chance, ratchets, choke groups and parameter locks on every step.
* **Presets by category**: kicks, snares, claps, closed and open hats, toms, percussion and cymbals, plus FM bass, leads, bells, plucks, pads and FX. You can also save your own.
* **Generative tools**:
  * 🎲 rolls a new pattern for one track.
  * ✨ rolls a whole groove in one key, and on an empty project it sets up a kit first.
  * Euclid spreads hits evenly.
  * SPICE varies controls per step.
  * EVOLVE changes the pattern a little every loop.
  * ❄ FREEZE protects steps from the dice.
  * ↶ undoes, several steps back.

## Install on your phone

1. Download `dist/FizzBox-0.2.0.apk` to the phone.
2. Open it. Android asks to allow installs from that app (browser/Files): allow it and tap **Install**.
3. Launch **FizzBox**. It shows a short "How to play" sheet the first time.

All builds are signed with the same sideload key (`android/app/fizzbox-sideload.jks`), so a new version installs over the old one and keeps your projects.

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
  js/dsp-worklet.js  audio thread: sample-accurate sequencer, drum + FM voices, LFOs, punch FX, delay, reverb, limiter
  js/params.js       parameter definitions shared by UI and audio thread
  js/presets.js      factory sounds
  js/gen.js          rhythm/melody generators, euclid, evolve, sound dice
  js/state.js        project model, validation, storage, migration of v0.1 projects
  js/punch.js        punch-in FX pads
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
