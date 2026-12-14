// Headless test of the audio worklet + generators (no browser needed).
import assert from 'node:assert/strict';

const FS = 48000;
globalThis.sampleRate = FS;
let Proc = null;
globalThis.AudioWorkletProcessor = class { constructor() { this.port = { postMessage: (m) => this._msgs.push(m), onmessage: null }; this._msgs = []; } };
globalThis.registerProcessor = (n, c) => { Proc = c; };
await import('../web/js/dsp-worklet.js');
const { newProject, trackMsg, cleanProject, newTrack } = await import('../web/js/state.js');
const { genDrumRhythm, genFM, mutate, euclid, diceSound, degToNote } = await import('../web/js/gen.js');
const { FACTORY } = await import('../web/js/presets.js');
const { DRUM, FM, NP } = await import('../web/js/params.js');

function make(project) {
  const p = new Proc();
  p.port.onmessage({ data: { t: 'project', bpm: project.bpm, swing: project.swing, master: project.master,
    tracks: project.tracks.map((t) => trackMsg(t, t.mute)) } });
  return p;
}
function render(p, seconds) {
  const L = new Float32Array(128), R = new Float32Array(128);
  const n = Math.ceil((seconds * FS) / 128);
  let sum = 0, peak = 0, bad = 0;
  const t0 = performance.now();
  for (let b = 0; b < n; b++) {
    p.process([], [[L, R]]);
    for (let i = 0; i < 128; i++) {
      const v = L[i], w = R[i];
      if (!Number.isFinite(v) || !Number.isFinite(w)) bad++;
      sum += v * v + w * w; peak = Math.max(peak, Math.abs(v), Math.abs(w));
    }
  }
  const ms = performance.now() - t0;
  return { rms: Math.sqrt(sum / (2 * n * 128)), peak, bad, rt: ms / (seconds * 1000) };
}

// 1. demo project plays, produces sane audio
{
  const proj = newProject(true);
  const p = make(proj);
  p.port.onmessage({ data: { t: 'play' } });
  const r = render(p, 4);
  console.log('demo', r);
  assert.equal(r.bad, 0);
  assert.ok(r.rms > 0.02, 'audible');
  assert.ok(r.peak <= 1.0001, 'limited');
  const ev = p._msgs.filter((m) => m.t === 'ev');
  assert.ok(ev.length > 10, 'events reported');
  // step timing: kick steps 0,4,8,12 at 122bpm => 16th = 60/122/4 s
  const kt = []; ev.forEach((m) => m.tr.forEach((t, k) => { if (t === 0 && m.st[k] >= 0) kt.push(m.tm[k]); }));
  const d = 60 / 122 / 4;
  for (let i = 1; i < 4; i++) assert.ok(Math.abs(kt[i] - kt[i - 1] - 4 * d) < 1.5 / FS, 'sample-accurate timing');
}

// 2. every preset renders finite & audible; stress worst case
for (const pr of FACTORY) {
  const proj = newProject(false);
  const t = proj.tracks[0] = newTrack(pr.type, pr.name, 0);
  t.length = 16;
  for (let i = 0; i < 16; i += 4) { t.steps[i].on = 1; t.steps[i].vel = 1; }
  const p = make(proj);
  p.port.onmessage({ data: { t: 'play' } });
  const r = render(p, 1.2);
  assert.equal(r.bad, 0, pr.name);
  assert.ok(r.rms > 0.003, `${pr.name} audible rms=${r.rms}`);
}
console.log('presets ok', FACTORY.length);

// 3. extreme parameters (all 0 / all 1 / random) never NaN
for (const fill of [0, 1, 'rand']) {
  for (const type of [DRUM, FM]) {
    const proj = newProject(false);
    proj.tracks.forEach((t, i) => {
      const nt = newTrack(type, null, i);
      nt.params = nt.params.map(() => (fill === 'rand' ? Math.random() : fill));
      nt.params[20] = fill === 0 ? 0.7 : nt.params[20];
      nt.steps.forEach((s, k) => { s.on = 1; s.rat = (k % 4) + 1; s.note = 24 + (k * 7) % 80; s.slide = k % 3 === 0 ? 1 : 0; s.len = 1.2; });
      nt.speed = 7;
      proj.tracks[i] = nt;
    });
    proj.bpm = 300;
    const p = make(proj);
    p.port.onmessage({ data: { t: 'play' } });
    const r = render(p, 2);
    assert.equal(r.bad, 0, `extreme ${fill} ${type}`);
    assert.ok(r.peak <= 1.0001);
  }
}
console.log('extremes ok');

// 4. CPU: 16 busy tracks (8 drum + 8 FM) vs realtime
{
  const proj = newProject(false);
  proj.tracks.forEach((t, i) => {
    if (t.type === DRUM) genDrumRhythm(Object.assign(t, { gen: { ...t.gen, density: 1 } }));
    else { t.gen.density = 1; genFM(t, 'all'); }
    t.params[22] = 0.5; t.params[23] = 0.5;
  });
  const p = make(proj);
  p.port.onmessage({ data: { t: 'play' } });
  render(p, 1);
  const r = render(p, 10);
  console.log('cpu (fraction of realtime, desktop node):', r.rt.toFixed(4), r);
  assert.ok(r.rt < 0.15);
}

// 5. generators keep invariants and respect frozen steps
{
  const proj = newProject(false);
  for (const t of proj.tracks) {
    t.length = 64;
    t.steps[5].frz = 1; t.steps[5].on = 1; t.steps[5].deg = 3; t.steps[5].vel = 0.123;
    for (let k = 0; k < 20; k++) {
      t.gen.spice = Math.random(); t.gen.mutate = 1; t.gen.density = Math.random();
      if (t.type === DRUM) { genDrumRhythm(t); euclid(t); } else { genFM(t, ['all', 'notes', 'rhythm'][k % 3]); }
      mutate(t);
    }
    assert.equal(t.steps[5].vel, 0.123, 'frozen untouched');
    assert.equal(t.steps[5].deg, 3);
    for (const s of t.steps) {
      assert.ok(s.vel >= 0 && s.vel <= 1 && s.prob > 0 && s.prob <= 1 && s.rat >= 1 && s.rat <= 4);
      if (s.locks) for (const k in s.locks) assert.ok(s.locks[k] >= 0 && s.locks[k] <= 1 && +k < NP);
      if (t.type === FM) assert.equal(s.note, degToNote(t.gen, s.deg));
    }
    const d = diceSound(t, []);
    assert.ok(d && d.p.length === NP && d.p.every((v) => v >= 0 && v <= 1));
  }
  // Euclid 5/16
  const t = proj.tracks[0]; t.length = 16; t.steps.forEach((s) => (s.frz = 0));
  t.gen.hits = 5.5 / 17; t.gen.rotate = 0.5 / 16; euclid(t);
  assert.equal(t.steps.slice(0, 16).filter((s) => s.on).length, 5);
}
console.log('generators ok');

// 6. round-trip + garbage input
{
  const proj = newProject(true);
  const back = cleanProject(JSON.parse(JSON.stringify(proj)));
  assert.deepEqual(JSON.parse(JSON.stringify(back.tracks[9].steps)), JSON.parse(JSON.stringify(proj.tracks[9].steps)));
  assert.equal(back.bpm, proj.bpm);
  assert.equal(cleanProject(null), null);
  const junk = cleanProject({ tracks: [{ type: 7, params: [1, 2], steps: [{ vel: 'x', locks: { 99: 1, 2: NaN, 3: 0.5 } }] }], bpm: 1e9 });
  assert.equal(junk.bpm, 300);
  assert.deepEqual(junk.tracks[0].steps[0].locks, { 3: 0.5 });
  assert.equal(junk.tracks.length, 16);
}
console.log('state ok');

// 7. stop silences, preview works while stopped, FM preview releases
{
  const proj = newProject(true);
  const p = make(proj);
  p.port.onmessage({ data: { t: 'play' } });
  render(p, 1);
  p.port.onmessage({ data: { t: 'stop' } });
  render(p, 6);
  const quiet = render(p, 0.5);
  assert.ok(quiet.rms < 1e-4, `silent after stop ${quiet.rms}`);
  p.port.onmessage({ data: { t: 'preview', i: 9, note: 60, vel: 1 } });
  const r = render(p, 0.2);
  assert.ok(r.rms > 0.005, 'preview audible');
  render(p, 5);
  assert.equal(p.tracks[9].fm.active, false, 'preview released');
  assert.ok(render(p, 0.3).rms < 1e-4);
}
console.log('transport ok');
console.log('ALL ENGINE TESTS PASSED');
