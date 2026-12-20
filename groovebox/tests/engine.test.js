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
const { DRUM, FM, BREAK, CHORD, NPARAMS, PARAMS, PUNCH, lfoIdx, LFO_DESTS, LFO_MODES, LFO_WAVES, LFO_RATES, enumValue, enumIndex,
  BRK_REV, BRK_PITCH, BRK_COMB, BRK_BEND, P_DLY, CH_FEEL, FEELS, strumMs } = await import('../web/js/params.js');
const B = await import('../web/js/breaks.js');
const BG = await import('../web/js/breakgen.js');
const CH = await import('../web/js/chords.js');
const { genChordSteps } = await import('../web/js/gen.js');
const PR = await import('../web/js/params.js');
const { STRETCH, BASS } = PR;
const SX = await import('../web/js/stretch.js');
const BGN = await import('../web/js/bassgen.js');

const brkCache = new Map();
// TAFFY samples, prepared like the app does it: built-in vocal or break, plus its pitch curve
const stCache = new Map();
for (const id of [...SX.VOX.map((v, k) => `v:${k}`), ...B.BUILTIN.map((b, k) => `b:${k}`)]) {
  let s;
  if (id[0] === 'v') { const v = SX.synthVox(+id.slice(2)); s = { L: v.L, R: v.R, sr: v.sr }; }
  else s = breakSample(+id.slice(2));
  const a = await SX.analysePitch(s, 0);
  stCache.set(id, { ...s, f0: a.f0, hop: a.hop });
}

// built-in break k, prepared like the app does it (cached)
function breakSample(k) {
  if (!brkCache.has(k)) { const b = B.synthBreak(k); brkCache.set(k, B.prepare([b.L, b.R], b.sr)); }
  return brkCache.get(k);
}
function prepBreak(t, k = 0) {
  t.smp = { id: `b:${k}`, name: B.BUILTIN[k].name };
  t.chop = B.defaultChop();
  t.slices = B.chop(breakSample(k), t.chop);
  return t;
}
function make(project) {
  const p = new Proc();
  p.port.onmessage({ data: { t: 'project', bpm: project.bpm, swing: project.swing, master: project.master,
    tracks: project.tracks.map((t) => trackMsg(t, !t.used || t.mute)) } });
  project.tracks.forEach((t, i) => {
    if (t.type === BREAK && t.smp) {
      const s = breakSample(+t.smp.id.slice(2));
      p.port.onmessage({ data: { t: 'sample', i, L: s.L, R: s.R === s.L ? null : s.R, sr: s.sr } });
    }
    if (t.type === STRETCH && t.smp) {
      const s = stCache.get(t.smp.id);
      p.port.onmessage({ data: { t: 'sample', i, L: s.L, R: s.R === s.L ? null : s.R, sr: s.sr, f0: s.f0, hop: s.hop } });
    }
  });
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
  if (pr.type === BREAK) prepBreak(t, pr.brk);
  if (pr.type === STRETCH) { t.smp = { id: pr.smp, name: 'x' }; t.params[PR.ST_START] = 0.1; }
  else {
    t.steps.forEach((s, k) => { s.len = 1; s.sl = k; s.ch = k % 12; });
    t.length = 16;
    for (let i = 0; i < 16; i += 4) { t.steps[i].on = 1; t.steps[i].vel = 1; }
  }
  const p = make(proj);
  p.port.onmessage({ data: { t: 'play' } });
  const r = render(p, 1.2);
  assert.equal(r.bad, 0, pr.name);
  assert.ok(r.rms > 0.003, `${pr.name} audible rms=${r.rms}`);
}
console.log('presets ok', FACTORY.length);

// 3. extreme parameters (all 0 / all 1 / random) never NaN
for (const fill of [0, 1, 'rand']) {
  for (const type of [DRUM, FM, BREAK, CHORD, STRETCH, BASS]) {
    const proj = newProject(false);
    proj.tracks.forEach((t, i) => {
      const nt = newTrack(type, null, i);
      if (type === BREAK) prepBreak(nt, i % B.BUILTIN.length);
      if (type === STRETCH) nt.smp = { id: i % 2 ? `b:${i % B.BUILTIN.length}` : `v:${i % SX.VOX.length}`, name: 'x' };
      nt.params = nt.params.map(() => (fill === 'rand' ? Math.random() : fill));
      nt.params[20] = fill === 0 ? 0.7 : nt.params[20];
      nt.steps.forEach((s, k) => { s.on = 1; s.rat = (k % 4) + 1; s.note = 24 + (k * 7) % 80; s.slide = k % 3 === 0 ? 1 : 0; s.len = 1.2; s.sl = k % 40; s.ch = k % 12; });
      if (type === CHORD) nt.pads.forEach((pd) => { pd.add = 3; });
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

// 4b. CPU: 4 drum + 4 FM + 4 RAZOR + 4 CANOPY, all busy
{
  const proj = newProject(false);
  proj.tracks.forEach((t, i) => {
    const type = [DRUM, FM, BREAK, CHORD][i >> 2];
    const nt = proj.tracks[i] = newTrack(type, null, i);
    nt.used = true;
    if (type === BREAK) { prepBreak(nt, i % 6); nt.gen.bfx = 1; nt.gen.ratchet = 1; BG.genBreak(nt, 'all'); nt.params[14] = 0.5; nt.params[19] = 0.5; }
    else if (type === CHORD) { nt.pads.forEach((pd) => { pd.add = 3; }); nt.gen.cstyle = 1.5 / 6; nt.gen.density = 1; genChordSteps(nt); nt.params[CH_FEEL] = enumValue(i % 4, 4); nt.params[19] = 0.7; }
    else if (type === DRUM) { nt.gen.density = 1; genDrumRhythm(nt); }
    else { nt.gen.density = 1; genFM(nt, 'all'); }
    nt.params[22] = 0.5; nt.params[23] = 0.5;
  });
  const p = make(proj);
  p.port.onmessage({ data: { t: 'play' } });
  render(p, 1);
  const r = render(p, 10);
  console.log('cpu stress, all 16 tracks busy incl. 4 thick chord machines (fraction of realtime):', r.rt.toFixed(4));
  assert.equal(r.bad, 0);
  assert.ok(r.rt < 0.35);
}
// 4c. CPU: a realistic jungle project: 6 drums, 2 FM, 2 RAZOR, 1 CANOPY
{
  const proj = newProject(false);
  const plan = [DRUM, DRUM, DRUM, DRUM, DRUM, DRUM, FM, FM, BREAK, BREAK, CHORD];
  plan.forEach((type, i) => {
    const nt = proj.tracks[i] = newTrack(type, null, i);
    nt.used = true;
    if (type === BREAK) { prepBreak(nt, i % 6); nt.gen.bfx = 0.6; BG.genBreak(nt, 'all'); nt.params[19] = 0.3; }
    else if (type === CHORD) { nt.gen.cstyle = 1.5 / 6; genChordSteps(nt); }
    else if (type === DRUM) genDrumRhythm(nt);
    else genFM(nt, 'all');
    nt.params[22] = 0.3; nt.params[23] = 0.3;
  });
  proj.bpm = 172;
  const p = make(proj);
  p.port.onmessage({ data: { t: 'play' } });
  render(p, 1);
  const r = render(p, 10);
  console.log('cpu realistic jungle project (fraction of realtime):', r.rt.toFixed(4));
  assert.ok(r.rt < 0.12);
}

// 4. CPU: 16 busy tracks (8 drum + 8 FM) vs realtime
{
  const proj = newProject(false);
  proj.tracks.forEach((t, i) => { if (i >= 8) proj.tracks[i] = newTrack(FM, ['Reese Grind', 'Rust Lead', 'Grit Pad', 'Dirt Bass'][i % 4], i); });
  proj.tracks.forEach((t, i) => {
    t.used = true;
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
  for (let i = 0; i < 16; i++) {
    const type = [DRUM, FM, BREAK, CHORD, BASS][i % 5];
    proj.tracks[i] = newTrack(type, null, i);
    if (type === BREAK) prepBreak(proj.tracks[i], i % 6);
  }
  for (const t of proj.tracks) {
    t.length = 64;
    t.steps[5].frz = 1; t.steps[5].on = 1; t.steps[5].deg = 3; t.steps[5].vel = 0.123;
    for (let k = 0; k < 20; k++) {
      t.gen.spice = Math.random(); t.gen.mutate = 1; t.gen.density = Math.random();
      t.gen.bstyle = Math.random(); t.gen.bfx = Math.random(); t.gen.edits = Math.random(); t.gen.cstyle = Math.random(); t.gen.changes = Math.random();
      if (t.type === DRUM) { genDrumRhythm(t); euclid(t); }
      else if (t.type === BREAK) BG.genBreak(t, ['all', 'shuffle', 'fx', 'clean'][k % 4]);
      else if (t.type === CHORD) genChordSteps(t);
      else if (t.type === BASS) { t.gen.bsty = Math.random(); t.gen.passing = Math.random(); BGN.genBass(proj, t, ['all', 'notes', 'rhythm'][k % 3]); }
      else { genFM(t, ['all', 'notes', 'rhythm'][k % 3]); }
      mutate(t, proj);
    }
    assert.equal(t.steps[5].vel, 0.123, 'frozen untouched');
    assert.equal(t.steps[5].deg, 3);
    for (const s of t.steps) {
      assert.ok(s.vel >= 0 && s.vel <= 1 && s.prob > 0 && s.prob <= 1 && s.rat >= 1 && s.rat <= 4);
      if (s.locks) for (const k in s.locks) assert.ok(s.locks[k] >= 0 && s.locks[k] <= 1 && +k < NPARAMS[t.type]);
      if (t.type === FM) assert.equal(s.note, degToNote(t.gen, s.deg));
      if (t.type === BREAK && s.on) assert.ok(Number.isInteger(s.sl) && s.sl >= 0 && s.sl < t.slices.length, 'valid slice');
      if (t.type === CHORD && s.on) assert.ok(s.ch >= 0 && s.ch < 12 && s.len >= 0.25 && s.len <= 16, 'valid chord step');
      if (t.type === BASS && s.on) assert.ok(s.note >= 12 && s.note <= 96 && s.bt >= -1 && s.bt <= 24 && s.len > 0, 'valid bass step');
    }
    const d = diceSound(t, []);
    assert.ok(d && d.p.length === NPARAMS[t.type] && d.p.every((v) => v >= 0 && v <= 1));
  }
  // Euclid 5/16
  const t = proj.tracks[0] = newTrack(DRUM, null, 0); t.length = 16; t.steps.forEach((s) => (s.frz = 0));
  t.gen.hits = 5.5 / 17; t.gen.rotate = 0.5 / 16; euclid(t);
  assert.equal(t.steps.slice(0, 16).filter((s) => s.on).length, 5);
}
console.log('generators ok');

// 6. round-trip + garbage input
{
  const proj = newProject(true);
  const back = cleanProject(JSON.parse(JSON.stringify(proj)));
  assert.deepEqual(JSON.parse(JSON.stringify(back.tracks[7].steps)), JSON.parse(JSON.stringify(proj.tracks[7].steps)));
  assert.equal(back.tracks[7].used, true); assert.equal(back.tracks[12].used, false);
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
  p.port.onmessage({ data: { t: 'preview', i: 7, note: 60, vel: 1 } });
  const r = render(p, 0.2);
  assert.ok(r.rms > 0.005, 'preview audible');
  render(p, 5);
  assert.equal(p.tracks[7].fm.active, false, 'preview released');
  assert.ok(render(p, 0.3).rms < 1e-4);
}
console.log('transport ok');

// 8. old v0.1 project (24-param FM tracks) migrates
{
  const old = JSON.parse(JSON.stringify(newProject(true)));
  old.tracks[7].params = old.tracks[7].params.slice(0, 24);
  delete old.tracks[7].used;
  const m = cleanProject(old);
  assert.equal(m.tracks[7].params.length, NPARAMS[FM]);
  assert.equal(m.tracks[7].used, true);
}
console.log('migration ok');

// 9. LFO in STEP mode only changes the sound on step boundaries
{
  const proj = newProject(false);
  const t = proj.tracks[0] = newTrack(FM, 'Dirt Bass', 0);
  t.length = 16;
  t.steps.forEach((s) => { s.on = 1; s.len = 1.2; s.slide = 1; s.note = 40; });
  const dest = LFO_DESTS.findIndex((d) => d.label === 'CUTOFF');
  t.params[lfoIdx(0, 0)] = enumValue(LFO_WAVES.indexOf('SINE'), LFO_WAVES.length);
  t.params[lfoIdx(0, 1)] = enumValue(LFO_RATES.indexOf(8), LFO_RATES.length);
  t.params[lfoIdx(0, 2)] = 1;
  t.params[lfoIdx(0, 3)] = enumValue(dest, LFO_DESTS.length);
  t.params[lfoIdx(0, 4)] = enumValue(LFO_MODES.indexOf('STEP'), LFO_MODES.length);
  const p = make(proj);
  p.port.onmessage({ data: { t: 'play' } });
  const L = new Float32Array(128), R = new Float32Array(128);
  const cuts = [];
  for (let b = 0; b < 600; b++) { p.process([], [[L, R]]); cuts.push(p.tracks[0].fm.cut); }
  const changes = cuts.filter((c, i) => i && c !== cuts[i - 1]).length;
  const stepsPlayed = Math.floor((600 * 128) / ((48000 * 60) / 122 / 4));
  assert.ok(changes > 3 && changes <= stepsPlayed + 1, `step lfo changes ${changes} vs steps ${stepsPlayed}`);
  // FREE mode changes smoothly (many more updates)
  t.params[lfoIdx(0, 4)] = enumValue(LFO_MODES.indexOf('FREE'), LFO_MODES.length);
  const p2 = make(proj);
  p2.port.onmessage({ data: { t: 'play' } });
  const c2 = [];
  for (let b = 0; b < 600; b++) { p2.process([], [[L, R]]); c2.push(p2.tracks[0].fm.cut); }
  assert.ok(c2.filter((c, i) => i && c !== c2[i - 1]).length > stepsPlayed * 3, 'free lfo is smooth');
}
console.log('lfo ok');

// 10. every punch-in FX: finite, audible, releases cleanly, tails end
{
  const proj = newProject(true);
  for (let f = 0; f < PUNCH.length; f++) {
    for (const xy of [PUNCH[f].init, [0, 0], [1, 1], [0, 1], [1, 0]]) {
      const p = make(proj);
      p.port.onmessage({ data: { t: 'play' } });
      render(p, 1);
      p.port.onmessage({ data: { t: 'fx', i: f, on: true, x: xy[0], y: xy[1] } });
      const r = render(p, 1.5);
      assert.equal(r.bad, 0, `${PUNCH[f].name} ${xy}`);
      assert.ok(r.peak <= 1.0001);
      if (xy === PUNCH[f].init) assert.ok(r.rms > 0.01, `${PUNCH[f].name} audible ${r.rms}`);
      p.port.onmessage({ data: { t: 'fx', i: f, on: false, x: xy[0], y: xy[1] } });
      const r2 = render(p, 0.5);
      assert.equal(r2.bad, 0);
      p.port.onmessage({ data: { t: 'stop' } });
      render(p, 16);
      { const q = render(p, 0.3).rms; assert.ok(q < 1e-4, `${PUNCH[f].name} ${xy} silent after tail ${q} thr=${p.punch.thrOn} wash=${p.punch.washOn} t=${p.punch.tfx}`); }
      assert.equal(p.punch.thrOn || p.punch.washOn || p.punch.tfx >= 0, false, `${PUNCH[f].name} fx idle`);
    }
  }
  // FILL adds drum hits
  const count = (fill) => {
    const p = make(proj);
    p.port.onmessage({ data: { t: 'play' } });
    if (fill) p.port.onmessage({ data: { t: 'fx', i: 15, on: true, x: 0.5, y: 1 } });
    render(p, 3);
    return p._msgs.filter((m) => m.t === 'ev').reduce((a, m) => a + m.st.filter((s, k) => s >= 0 && m.tr[k] < 6).length, 0);
  };
  assert.ok(count(true) > count(false) * 1.5, 'fill adds hits');
}
console.log('punch fx ok');

// 11. RAZOR analysis: tempo, bars and slice roles on the built-in breaks
{
  let ok = 0, tot = 0;
  B.BUILTIN.forEach((b, k) => {
    const smp = breakSample(k);
    const c = B.defaultChop();
    const sl = B.chop(smp, c);
    assert.equal(c.bars, b.bars.length, `${b.name} bars`);
    assert.ok(Math.abs(c.bpm - b.bpm) < 0.5, `${b.name} bpm ${c.bpm}`);
    assert.equal(sl.length, 32, `${b.name} 16ths`);
    const truth = b.bars.join('');
    for (const x of sl) {
      if (!x.on) continue;
      const want = { K: 'K', k: 'K', S: 'S', g: 'G' }[truth[x.pos]] || (b.hats[x.pos % 16] !== '.' ? 'H' : null);
      if (!want) continue;
      tot++;
      if (want === x.role || (want === 'G' && x.role === 'S')) ok++;
    }
    for (let i = 1; i < sl.length; i++) assert.ok(sl[i].s >= sl[i - 1].e - 1 && sl[i].e > sl[i].s, 'slices in order');
  });
  console.log(`slice roles ${ok}/${tot}`);
  assert.ok(ok / tot > 0.78, 'roles mostly right');
  // transient mode and odd input
  const c = B.defaultChop(); c.mode = 1;
  const sl = B.chop(breakSample(0), c);
  assert.ok(sl.length >= 16 && sl.length <= 64, `hits ${sl.length}`);
  assert.equal(B.prepare([new Float32Array(1000)], 44100), null, 'silence rejected');
  const noise = new Float32Array(44100 * 3).map(() => Math.random() * 2 - 1);
  const ns = B.prepare([noise], 44100);
  const nc = B.defaultChop();
  assert.ok(B.chop(ns, nc).length > 0 && nc.bpm >= 60 && nc.bpm <= 210, 'noise still chops');
}
console.log('break analysis ok');

// 12. RAZOR generator: musical structure and effects here and there
{
  for (const [style, bb] of [['JUNGLE', [4, 12]], ['DNB', [4, 12]], ['HALFTIME', [8]]]) {
    let hits = 0, total = 0, fxSteps = 0, kick1 = 0;
    for (let rep = 0; rep < 20; rep++) {
      const t = prepBreak(newTrack(BREAK, null, 0), rep % 6);
      t.length = 64;
      t.gen.bstyle = enumValue(BG.BSTYLES.indexOf(style), BG.BSTYLES.length);
      t.gen.bfx = 0.5;
      BG.genBreak(t, 'all');
      for (let b = 0; b < 4; b++) {
        for (const x of bb) {
          if (b % 4 === 3 && x >= 12) continue; // fills may replace the last backbeat
          total++;
          const s = t.steps[b * 16 + x];
          if (s.on && ['S', 'G'].includes(t.slices[s.sl].role)) hits++;
        }
        const s0 = t.steps[b * 16];
        if (s0.on && t.slices[s0.sl].role === 'K') kick1++;
      }
      fxSteps += t.steps.slice(0, 64).filter((s) => s.locks && BG.BREAK_FX_KEYS.some((k) => s.locks[k] !== undefined)).length;
    }
    console.log(style, `backbeats ${hits}/${total}`, `kick on 1: ${kick1}/80`, `fx steps per 4 bars ${(fxSteps / 20).toFixed(1)}`);
    assert.ok(hits / total > 0.9, `${style} backbeat`);
    assert.ok(kick1 / 80 > 0.6, `${style} downbeats`);
    assert.ok(fxSteps / 20 >= 1 && fxSteps / 20 < 24, `${style} fx here and there`);
  }
  // FX off -> no effect locks; clean removes them
  const t = prepBreak(newTrack(BREAK, null, 0), 0);
  t.gen.bfx = 0; BG.genBreak(t, 'all');
  t.gen.bfx = 1; BG.genBreak(t, 'fx');
  assert.ok(t.steps.some((s) => s.locks), 'fx pass adds locks');
  BG.genBreak(t, 'clean');
  assert.ok(t.steps.every((s) => !s.locks || !BG.BREAK_FX_KEYS.some((k) => s.locks[k] !== undefined)), 'clean');
  // no slices -> generator refuses, nothing breaks
  const e = newTrack(BREAK, null, 0);
  assert.equal(BG.genBreak(e, 'all'), false);
}
console.log('break generator ok');

// 13. RAZOR playback: slice pitch / reverse / fit, comb ring-out, silence afterwards
{
  const proj = newProject(false);
  const t = proj.tracks[0] = prepBreak(newTrack(BREAK, 'Straight', 0), 1);
  t.length = 16;
  t.steps.forEach((s, k) => { s.on = k % 2 === 0 ? 1 : 0; s.sl = k; s.vel = 1; s.len = 1; });
  t.steps[2].locks = { [BRK_REV]: 0.75 };
  t.steps[4].locks = { [BRK_PITCH]: enumValue(24 - 12, 49), [BRK_BEND]: enumValue(0, 49) };
  t.steps[6].locks = { [BRK_COMB]: 0.9, 16: 1, [P_DLY]: 0.8 };
  t.steps[8].rat = 4;
  proj.bpm = 170;
  const p = make(proj);
  p.port.onmessage({ data: { t: 'play' } });
  const r = render(p, 3);
  assert.equal(r.bad, 0);
  assert.ok(r.rms > 0.02 && r.peak <= 1.0001, `break audible ${r.rms}`);
  // the voice follows FIT: rate = bpm / original bpm
  const v = p.tracks[0].bv.find((x) => x.rate0);
  assert.ok(v, 'a slice played');
  p.port.onmessage({ data: { t: 'stop' } });
  render(p, 5);
  assert.ok(render(p, 0.3).rms < 1e-4, 'break silent after stop');
  assert.equal(p.tracks[0].bv.some((x) => x.active), false);
  // reverse really reads backwards
  const q = new Proc();
  const tr = prepBreak(newTrack(BREAK, null, 0), 0);
  q.port.onmessage({ data: { t: 'project', bpm: 120, swing: 0, master: {}, tracks: [trackMsg(tr, false), ...proj.tracks.slice(1).map((x) => trackMsg(x, true))] } });
  const sm = breakSample(0);
  q.port.onmessage({ data: { t: 'sample', i: 0, L: sm.L, R: sm.R, sr: sm.sr } });
  q.port.onmessage({ data: { t: 'preview', i: 0, sl: 0, vel: 1, locks: { [BRK_REV]: 0.75, 1: 0.25 } } });
  const bv = q.tracks[0].bv.find((x) => x.active);
  assert.equal(bv.dir, -1);
  const pos0 = bv.pos;
  render(q, 0.05);
  assert.ok(bv.pos < pos0, 'reverse moves backwards');
  // whole-loop audition
  q.port.onmessage({ data: { t: 'preview', i: 0, sl: -1, vel: 1 } });
  const whole = q.tracks[0].bv.find((x) => x.active && x.total > sm.L.length * 0.9);
  assert.ok(whole, 'loop audition plays the whole break');
}
console.log('break playback ok');

// 14. CANOPY: chords have >= 4 voices, J-6 parity, feels, live play, silence after release
{
  for (let set = 0; set < CH.J6_COUNT; set++) {
    for (const [slot, pad] of CH.listPads(CH.PROGRESSIONS.length + set, (set * 5) % 12)) {
      const n = CH.padNotes(pad);
      assert.ok(n.length >= 4 && n.length <= 8, `J-6 ${set + 1}/${slot} voices ${n.length}`);
      for (let a = 0; a <= 3; a++) assert.ok(CH.padNotes({ ...pad, add: a }).length >= Math.min(8, 4 + (a ? 1 : 0)), 'thicken adds voices');
    }
  }
  for (let ty = 0; ty < CH.POOL.length; ty++) for (let inv = 0; inv < 4; inv++) for (let voi = 0; voi < 4; voi++) {
    const n = CH.padNotes({ ...CH.newPad(48, ty), inv, voi });
    assert.ok(n.length >= 4, `pool ${ty} ${inv} ${voi}`);
    assert.equal(new Set(n).size, n.length, 'no doubled pitches');
  }
  // feels
  const counts = {};
  for (let f = 0; f < 4; f++) {
    const proj = newProject(false);
    const t = proj.tracks[0] = newTrack(CHORD, 'Canopy Pad', 0);
    t.params[CH_FEEL] = enumValue(f, 4);
    t.params[16] = 0; // fast attack
    t.length = 16;
    t.steps[0].on = 1; t.steps[0].ch = 0; t.steps[0].len = 8; t.steps[0].vel = 1;
    const p = make(proj);
    const ons = [];
    const syn = p.tracks[0].cs;
    const orig = syn.noteOn.bind(syn);
    syn.noteOn = (...a) => { ons.push({ f: p.frame, n: a[0] }); orig(...a); };
    p.port.onmessage({ data: { t: 'play' } });
    const r = render(p, 1);
    assert.equal(r.bad, 0); assert.ok(r.rms > 0.005, `${FEELS[f]} audible`);
    counts[FEELS[f]] = ons.length;
    const notes = CH.padNotes(t.pads[0]);
    if (f === 0) assert.ok(ons.length === notes.length && ons.every((o) => o.f === ons[0].f), 'chord: all at once');
    if (f === 1) {
      assert.equal(ons.length, notes.length);
      const gap = ons[1].f - ons[0].f;
      assert.ok(gap > 0 && Math.abs(gap - strumMs(PARAMS[CHORD][25].map(t.params[25])) * 48) < 140, `strum gap ${gap}`);
      assert.deepEqual(ons.map((o) => o.n), notes, 'strum up');
    }
    if (f === 2) assert.ok(ons.length >= 6, `arp plays notes over time ${ons.length}`);
    if (f === 3) assert.equal(ons.length, notes.length);
    p.port.onmessage({ data: { t: 'stop' } });
    render(p, 10);
    assert.ok(render(p, 0.3).rms < 1e-4, `${FEELS[f]} silent after release`);
  }
  console.log('feel note-ons', counts);
  // live pads while stopped
  const proj = newProject(false);
  proj.tracks[0] = newTrack(CHORD, 'Rave Stab', 0);
  const p = make(proj);
  p.port.onmessage({ data: { t: 'chordOn', i: 0, notes: [45, 52, 57, 60, 64], order: [45, 57, 60, 64, 52], vel: 0.9 } });
  assert.ok(render(p, 0.3).rms > 0.01, 'live chord sounds');
  assert.equal(p.tracks[0].cs.v.filter((v) => v.active).length, 5);
  p.port.onmessage({ data: { t: 'chordOn', i: 0, notes: [47, 50, 54, 57], order: [47, 50, 54, 57], vel: 0.9 } });
  render(p, 0.05);
  p.port.onmessage({ data: { t: 'chordOff', i: 0 } });
  render(p, 6);
  assert.ok(render(p, 0.3).rms < 1e-4, 'released');
  // morph sweeps smoothly: no clicks while MORPH moves through every frame
  const proj2 = newProject(false);
  proj2.tracks[0] = newTrack(CHORD, 'Canopy Pad', 0);
  const q = make(proj2);
  q.port.onmessage({ data: { t: 'chordOn', i: 0, notes: [48], order: [48], vel: 1 } });
  render(q, 0.8);
  const L = new Float32Array(128), R = new Float32Array(128);
  let maxJump = 0, prev = 0;
  for (let b = 0; b < 400; b++) {
    q.port.onmessage({ data: { t: 'param', i: 0, p: 1, v: b / 399 } });
    q.process([], [[L, R]]);
    for (let i = 0; i < 128; i++) { maxJump = Math.max(maxJump, Math.abs(L[i] - prev)); prev = L[i]; }
  }
  assert.ok(maxJump < 0.12, `smooth morph (max step ${maxJump.toFixed(3)})`);
}
console.log('chords ok');

// 15. TAFFY: whole sample over 8 bars, all four algorithms, region, per-step pitch, autotune
{
  const pitchOf = async (p, seconds) => {
    const out = new Float32Array(Math.ceil(seconds * FS / 128) * 128);
    const L = new Float32Array(128), R = new Float32Array(128);
    for (let k = 0; k < out.length; k += 128) { p.process([], [[L, R]]); out.set(L, k); }
    return { out, a: await SX.analysePitch({ L: out, R: out, sr: FS }, 0) };
  };
  const medMidi = (f0) => { const m = f0.filter((f) => f > 0).map((f) => 69 + 12 * Math.log2(f / 440)).sort((a, b) => a - b); return m[m.length >> 1]; };
  const t0 = newTrack(STRETCH, null, 0);
  assert.equal(t0.length, 128, 'stretch pattern is 8 bars');
  assert.ok(t0.steps[0].on && t0.steps[0].len === 128, 'one note over the whole pattern');
  assert.equal(PR.ST_BARS[enumIndex(t0.params[PR.ST_BARS_P], PR.ST_BARS.length)], 8, 'baseline 8 bars');
  // the timeline follows the song: one pass of the region in exactly BARS bars
  {
    const proj = newProject(false);
    const t = proj.tracks[0] = newTrack(STRETCH, null, 0);
    t.smp = { id: 'v:0', name: 'x' };
    t.params[PR.ST_BARS_P] = enumValue(PR.ST_BARS.indexOf(1), PR.ST_BARS.length); t.length = 16;
    t.steps[0].len = 16;
    proj.bpm = 120;
    const p = make(proj);
    p.port.onmessage({ data: { t: 'play' } });
    render(p, 1.0); // half a bar at 120
    const u = p.tracks[0].sv[0].active ? p.tracks[0].sv[0].u : p.tracks[0].sv[1].u;
    assert.ok(Math.abs(u - 0.5) < 0.02, `timeline half way after half a bar (u=${u})`);
  }
  for (let algo = 0; algo < 4; algo++) {
    const proj = newProject(false);
    const t = proj.tracks[0] = newTrack(STRETCH, null, 0);
    t.smp = { id: 'v:0', name: 'x' };
    t.params[PR.ST_ALGO] = enumValue(algo, 4);
    t.params[P_DLY] = 0; t.params[PR.P_REV] = 0;
    proj.bpm = 92;
    const p = make(proj);
    p.port.onmessage({ data: { t: 'play' } });
    const r = render(p, 3);
    assert.equal(r.bad, 0);
    assert.ok(r.rms > 0.02 && r.peak <= 1.0001, `${PR.ST_ALGOS[algo]} renders (rms ${r.rms.toFixed(3)})`);
    assert.ok(r.rt < 0.06, `${PR.ST_ALGOS[algo]} cheap (${r.rt.toFixed(3)})`);
  }
  // PITCH moves the voice by the right interval (SMOOTH, +7 semitones), the timeline doesn't care
  {
    const run = async (semi) => {
      const proj = newProject(false);
      const t = proj.tracks[0] = newTrack(STRETCH, null, 0);
      t.smp = { id: 'v:3', name: 'x' }; // Low Hum: steady notes
      t.params[PR.ST_PITCH] = enumValue(semi + 24, 49);
      t.params[P_DLY] = 0; t.params[PR.P_REV] = 0;
      const p = make(proj);
      p.port.onmessage({ data: { t: 'play' } });
      return medMidi((await pitchOf(p, 3)).a.f0);
    };
    const d = (await run(7)) - (await run(0));
    assert.ok(Math.abs(d - 7) < 0.35, `pitch shift +7 measured ${d.toFixed(2)}`);
  }
  // a pitch lock on a step without a note bends the held note (the pitch lane)
  {
    const proj = newProject(false);
    const t = proj.tracks[0] = newTrack(STRETCH, null, 0);
    t.smp = { id: 'v:3', name: 'x' };
    t.steps[1].locks = { [PR.ST_PITCH]: enumValue(24 + 5, 49) };
    const p = make(proj);
    p.port.onmessage({ data: { t: 'play' } });
    render(p, 0.05);
    assert.equal(p.tracks[0].sv.find((x) => x.active).semisT, 0);
    render(p, 0.6);
    const v = p.tracks[0].sv.find((x) => x.active);
    assert.ok(v && Math.abs(v.semisT - 5) < 0.01, 'lane lock reaches the held note and holds');
  }
  // autotune pulls a sloppy singer onto the scale
  {
    const dev = async (tune) => {
      const proj = newProject(false);
      const t = proj.tracks[0] = newTrack(STRETCH, null, 0);
      t.smp = { id: 'v:0', name: 'x' };
      t.params[PR.ST_TUNE] = tune; t.params[PR.ST_SPEED] = 0;
      t.params[PR.ST_KEY] = enumValue(9, 12); t.params[PR.ST_SCALE] = enumValue(1, 13);
      t.params[P_DLY] = 0; t.params[PR.P_REV] = 0;
      t.params[PR.ST_BARS_P] = enumValue(3, 7);
      proj.bpm = 92;
      const p = make(proj);
      p.port.onmessage({ data: { t: 'play' } });
      const { a } = await pitchOf(p, 5);
      let c = 0, n = 0;
      for (const f of a.f0) if (f > 0) { const m = 69 + 12 * Math.log2(f / 440); c += Math.abs(m - Math.round(m)); n++; }
      return (c / n) * 100;
    };
    const off = await dev(0), on = await dev(1);
    console.log(`autotune: ${off.toFixed(1)} cents off untuned → ${on.toFixed(1)} tuned`);
    assert.ok(on < off * 0.65 && on < 16, 'autotune tightens pitch');
  }
  // stop: silence
  {
    const proj = newProject(false);
    const t = proj.tracks[0] = newTrack(STRETCH, null, 0);
    t.smp = { id: 'b:0', name: 'x' };
    const p = make(proj);
    p.port.onmessage({ data: { t: 'play' } });
    render(p, 1);
    p.port.onmessage({ data: { t: 'stop' } });
    render(p, 4);
    assert.ok(render(p, 0.3).rms < 1e-4, 'stretch silent after stop');
  }
}
console.log('stretch ok');

// 16. UNDERTOW: every chord change lands on a chord tone, no note rings over a change, no semitone rubs with the chord root
{
  for (let trial = 0; trial < 12; trial++) {
    const proj = newProject(false);
    const c = proj.tracks[0] = newTrack(CHORD, null, 0);
    c.used = true;
    c.gen.cstyle = Math.random(); c.gen.changes = Math.random();
    genChordSteps(c);
    for (const st of BGN.BASS_STYLES) {
      const b = proj.tracks[1] = newTrack(BASS, null, 1);
      b.used = true;
      b.gen.bsty = (BGN.BASS_STYLES.indexOf(st) + 0.5) / BGN.BASS_STYLES.length;
      b.gen.passing = Math.random(); b.gen.density = Math.random();
      b.length = [16, 32, 64][trial % 3];
      BGN.genBass(proj, b, 'all');
      const hm = BGN.harmonyFor(proj, b);
      assert.equal(hm.src, 0, 'bass follows the chord track');
      const chg = BGN.changes(hm.list);
      for (let i = 0; i < b.length; i++) {
        const s = b.steps[i];
        if (chg[i]) assert.ok(s.on && BGN.inChord(proj, b, i, s.note, hm), `${st}: chord change at ${i} lands on a chord tone`);
        if (!s.on) continue;
        const h = hm.list[i];
        const pc = (((s.note - h.root) % 12) + 12) % 12;
        assert.ok(pc !== 1 && pc !== 11 && (pc !== 6 || h.tones.includes(6)), `${st}: no rub against the root (${pc})`);
        if (!h.tones.includes(pc)) assert.ok(h.tones.every((x) => { const d = Math.abs(x - pc); return d !== 1 && d !== 11 && d !== 6; }), `${st}: passing note rubs the chord`);
        for (let d = 1; d < s.len - 0.01; d++) assert.ok(!chg[(i + d) % b.length] || i + d >= b.length, `${st}: note at ${i} rings over a change`);
      }
    }
    // change the chords: re-resolve keeps every change on a chord tone
    c.pads.forEach((pd) => { pd.root = (pd.root + 5) % 12; });
    const b = proj.tracks[1];
    BGN.resolveBass(proj, b);
    const hm = BGN.harmonyFor(proj, b);
    const chg = BGN.changes(hm.list);
    for (let i = 0; i < b.length; i++) if (chg[i] && b.steps[i].bt >= 0) assert.ok(BGN.inChord(proj, b, i, b.steps[i].note, hm), 'refit after chord edit');
  }
  // plays with the chords, sounds, silences
  const proj = newProject(false);
  const c = proj.tracks[0] = newTrack(CHORD, null, 0); c.used = true; genChordSteps(c);
  const b = proj.tracks[1] = newTrack(BASS, 'Squelch 303', 1); b.used = true; BGN.genBass(proj, b, 'all');
  const p = make(proj);
  p.port.onmessage({ data: { t: 'play' } });
  const r = render(p, 3);
  assert.equal(r.bad, 0);
  assert.ok(r.rms > 0.02, 'bass + chords audible');
  p.port.onmessage({ data: { t: 'stop' } });
  render(p, 4);
  assert.ok(render(p, 0.3).rms < 1e-4, 'silent after stop');
}
console.log('bass ok');
console.log('ALL ENGINE TESTS PASSED');
