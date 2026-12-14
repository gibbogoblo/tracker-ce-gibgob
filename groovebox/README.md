# FizzBox: generative groovebox for Android

A 16-track groovebox for your phone, built for landscape:

* **LXR-style drum voices**: oscillator (sine/tri/saw/square/noise/metal) with pitch envelope, FM, click transient, noise layer with clap bursts, amp envelope with curve, LP/BP/HP filter, drive, bitcrush.
* **FM synth tracks in the spirit of generative FM boxes**: 3 operators, 4 algorithms, feedback, wavefolder, sub, filter, glide. They are driven by a dice-based melody generator with root/scale/range, slides, per-step "spice" p-locks, and per-loop evolution.
* **16 tracks × up to 128 steps**, each with its own length and speed (polymeters and triplets), swing, velocity, chance, ratchets, choke groups and parameter locks on every step.
* **Presets by category**: kicks, snares, claps, closed and open hats, toms, percussion and cymbals, plus FM bass, leads, bells, plucks, pads and FX. You can also save your own.
* **Generative tools**: 🎲 ROLL per track, ✨ GROOVE for the whole kit in one key, Euclid, EVOLVE, ❄ FREEZE (protect steps from dice) and multi-level ↶ undo.
* Master delay (tempo-synced ping-pong), reverb, drive and a limiter. Autosaves, with named projects.

## Install on your phone

1. Download `dist/FizzBox-0.1.0.apk` to the phone.
2. Open it. Android asks to allow installs from that app (browser/Files): allow it and tap **Install**.
3. Launch **FizzBox**. It starts in landscape with a short "How to play" sheet.

Later builds are signed with the same sideload key (`android/app/fizzbox-sideload.jks`), so they install over the old version and keep your projects.

## Quick controls

| Do this | To |
|---|---|
| Tap a step / swipe across steps | toggle / paint steps |
| **Hold** a step, then drag any control | lock that value to the step (orange) |
| Drag a control up/right or down/left | change it (double-tap resets or removes the lock) |
| Tap a track | select it; tap again to hear it; hold for track settings |
| 🎲 ROLL / ✨ GROOVE / ↶ | new pattern for this track / for all tracks / undo |
| ❄ FREEZE mode, then tap steps | keep those steps when rolling or evolving |
| 🎲 on a control (top right) | let SPICE randomize that control per step |

## How it's built

```
web/                 the app (no dependencies, no build step)
  js/dsp-worklet.js  audio thread: sample-accurate sequencer, drum + FM voices, delay, reverb, limiter
  js/params.js       parameter definitions shared by UI and audio thread
  js/presets.js      factory sounds
  js/gen.js          rhythm/melody generators, euclid, evolve, sound dice
  js/state.js        project model, validation, storage
  js/main.js         UI
android/             tiny Java WebView shell; serves web/ from assets over https (needed for AudioWorklet)
tests/               engine tests (Node) and UI tests (Playwright, landscape phone viewport)
```

The sequencer runs inside the AudioWorklet, so timing is sample-accurate and does not depend on the UI thread. The UI only sends edits and displays playhead events, delayed by the output latency so the lights match the sound.

### Develop

```sh
cd groovebox
npm test                                   # engine + UI tests
python3 -m http.server -d web 8000         # then open http://localhost:8000 in Chrome
cd android && ./gradlew assembleRelease    # needs the Android SDK (platform 35)
```
