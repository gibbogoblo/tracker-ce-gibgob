// Generative helpers: rhythm/melody dice, euclid, per-loop mutation, sound dice.
import { DRUM, FM, BREAK, CHORD, STRETCH, BASS, NPARAMS, PARAMS, P_VOL, P_PAN, LFO_BASE, clamp01, enumIndex, BRK_FIT, SCALE_NAMES, SCALE_IVS } from './params.js';
import { BASS_STYLES, BASS_OCT_LBL, genBass, mutateBass } from './bassgen.js';
import { BSTYLES, CSTYLES, CHANGE_LBL, CORDERS, genBreak, mutateBreak, genChords, mutateChords } from './breakgen.js';
import { presetsFor } from './presets.js';

export const SCALES = SCALE_NAMES.map((name, i) => ({ name, iv: SCALE_IVS[i] }));
export const NOTE_NAMES = ['C', 'C#', 'D', 'D#', 'E', 'F', 'F#', 'G', 'G#', 'A', 'A#', 'B'];
export const noteName = (m) => `${NOTE_NAMES[((m % 12) + 12) % 12]}${Math.floor(m / 12) - 1}`;

// Generator settings (normalized 0..1, like params) shown in the GEN tab.
const pct = (v) => `${Math.round(v * 100)}`;
const g = (key, label, def, fmt, n) => ({ key, label, def, fmt, n: n || 0 });
export const GEN_DRUM = [
  g('density', 'DENSITY', 0.5, pct),
  g('variation', 'CHANCE', 0.2, pct),
  g('ghosts', 'GHOSTS', 0.25, pct),
  g('ratchet', 'RATCHET', 0.1, pct),
  g('spice', 'SPICE', 0, pct),
  g('mutate', 'EVOLVE', 0, (v) => (v < 0.01 ? 'OFF' : pct(v))),
  g('hits', 'E.HITS', (4 + 0.5) / 17, (v) => String(enumIndex(v, 17)), 17),
  g('rotate', 'E.ROT', 0.5 / 16, (v) => String(enumIndex(v, 16)), 16),
];
export const GEN_FM = [
  g('root', 'ROOT', 0.5 / 12, (v) => NOTE_NAMES[enumIndex(v, 12)], 12),
  g('scale', 'SCALE', 1.5 / SCALES.length, (v) => SCALES[enumIndex(v, SCALES.length)].name, SCALES.length),
  g('oct', 'OCTAVE', 2.5 / 6, (v) => String(enumIndex(v, 6) + 1), 6),
  g('range', 'RANGE', 1.5 / 3, (v) => `${enumIndex(v, 3) + 1}oct`, 3),
  g('density', 'DENSITY', 0.55, pct),
  g('slide', 'SLIDE', 0.15, pct),
  g('spice', 'SPICE', 0.25, pct),
  g('mutate', 'EVOLVE', 0, (v) => (v < 0.01 ? 'OFF' : pct(v))),
];
export const GEN_BREAK = [
  g('bstyle', 'STYLE', 0.5 / BSTYLES.length, (v) => BSTYLES[enumIndex(v, BSTYLES.length)], BSTYLES.length),
  g('edits', 'EDITS', 0.5, pct),
  g('density', 'DENSITY', 0.5, pct),
  g('ghosts', 'GHOSTS', 0.25, pct),
  g('ratchet', 'ROLLS', 0.1, pct),
  g('bfx', 'FX', 0.4, (v) => (v < 0.01 ? 'OFF' : pct(v))),
  g('fills', 'FILLS', 0.6, pct),
  g('mutate', 'EVOLVE', 0, (v) => (v < 0.01 ? 'OFF' : pct(v))),
];
export const GEN_CHORD = [
  g('cstyle', 'RHYTHM', 0.5 / CSTYLES.length, (v) => CSTYLES[enumIndex(v, CSTYLES.length)], CSTYLES.length),
  g('changes', 'CHANGE', 2.5 / 4, (v) => CHANGE_LBL[enumIndex(v, 4)], 4),
  g('pads', 'PADS', 2.5 / 11, (v) => String(enumIndex(v, 11) + 2), 11),
  g('order', 'ORDER', 0.5 / CORDERS.length, (v) => CORDERS[enumIndex(v, CORDERS.length)], CORDERS.length),
  g('density', 'DENSITY', 0.5, pct),
  g('variation', 'CHANCE', 0.2, pct),
  g('spice', 'SPICE', 0, pct),
  g('mutate', 'EVOLVE', 0, (v) => (v < 0.01 ? 'OFF' : pct(v))),
];
export const GEN_BASS = [
  g('bsty', 'STYLE', 0.5 / BASS_STYLES.length, (v) => BASS_STYLES[enumIndex(v, BASS_STYLES.length)], BASS_STYLES.length),
  g('boct', 'REGISTER', 0.5 / 3, (v) => BASS_OCT_LBL[enumIndex(v, 3)], 3),
  g('density', 'DENSITY', 0.5, pct),
  g('slide', 'SLIDE', 0.15, pct),
  g('accent', 'ACCENT', 0.3, pct),
  g('jumps', 'OCT JUMPS', 0.3, pct),
  g('passing', 'PASSING', 0.3, pct),
  g('mutate', 'EVOLVE', 0, (v) => (v < 0.01 ? 'OFF' : pct(v))),
];
// root / scale live in every track's gen (the key it plays in); TAFFY has no generator
const GEN_KEY = [GEN_FM[0], GEN_FM[1]];
export const GEN_DEFS = [GEN_DRUM, GEN_FM, GEN_BREAK, GEN_CHORD, [], GEN_BASS];
export const defaultGen = () => {
  const o = {};
  for (const d of GEN_DRUM.concat(GEN_FM, GEN_BREAK, GEN_CHORD, GEN_BASS, GEN_KEY)) if (!(d.key in o)) o[d.key] = d.def;
  return o;
};

// Default per-step dice targets (param indices that SPICE randomizes per step).
export const defaultMask = (type) => (type === FM ? [3, 24, 29] : type === DRUM ? [0, 13] : type === CHORD ? [1, 9] : type === BASS ? [9] : []);

const R = Math.random;
const pick = (a) => a[Math.floor(R() * a.length)];
const chance = (p) => R() < p;

// ---------- scale / pitch ----------
export function scaleOf(gen) { return SCALES[enumIndex(gen.scale, SCALES.length)].iv; }
export function degToNote(gen, deg) {
  const iv = scaleOf(gen);
  const n = iv.length;
  const oct = Math.floor(deg / n);
  const k = deg - oct * n;
  const base = 12 * (enumIndex(gen.oct, 6) + 2) + enumIndex(gen.root, 12);
  return Math.max(12, Math.min(108, base + 12 * oct + iv[k]));
}
export function refreshNotes(track) {
  for (const s of track.steps) s.note = degToNote(track.gen, s.deg);
}

// ---------- spice: per-step random p-locks on masked params ----------
function spiceStep(track, s) {
  const amt = track.gen.spice;
  if (!track.mask.length) return;
  for (const k of track.mask) {
    if (s.locks && k in s.locks) delete s.locks[k];
    if (amt > 0.01 && s.on && chance(0.35 + amt * 0.6)) {
      const def = PARAMS[track.type][k];
      let v;
      if (def.options) v = (enumIndex(R(), def.options.length) + 0.5) / def.options.length;
      else v = clamp01(track.params[k] + (R() * 2 - 1) * amt * 0.6);
      if (!s.locks) s.locks = {};
      s.locks[k] = v;
    }
  }
  if (s.locks && Object.keys(s.locks).length === 0) s.locks = null;
}

// ---------- drums ----------
const W = {
  KICK: [1, 0, 0.15, 0.1, 0.55, 0, 0.2, 0.15, 0.85, 0, 0.25, 0.2, 0.5, 0.1, 0.35, 0.15],
  SNARE: [0, 0, 0, 0, 1, 0, 0, 0.1, 0, 0.1, 0, 0, 1, 0, 0.15, 0.25],
  CLAP: [0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0.1, 1, 0, 0, 0.2],
  HAT: [0.9, 0.3, 0.75, 0.35, 0.9, 0.3, 0.75, 0.35, 0.9, 0.3, 0.75, 0.35, 0.9, 0.3, 0.75, 0.45],
  OHAT: [0, 0, 0.9, 0, 0, 0, 0.9, 0, 0, 0, 0.9, 0, 0, 0, 0.9, 0.15],
  TOM: [0.1, 0, 0.15, 0.2, 0, 0.2, 0.1, 0, 0.1, 0, 0.25, 0.2, 0, 0.3, 0.2, 0.35],
  PERC: [0.2, 0.3, 0.25, 0.4, 0.15, 0.4, 0.3, 0.2, 0.2, 0.35, 0.25, 0.4, 0.15, 0.3, 0.4, 0.3],
  CYMBAL: [0.9, 0, 0.1, 0, 0.35, 0, 0.1, 0, 0.35, 0, 0.1, 0, 0.35, 0, 0.1, 0],
};
const GHOSTY = { SNARE: 1, HAT: 1, PERC: 1, TOM: 0.6, KICK: 0.3, CLAP: 0.4, OHAT: 0.2, CYMBAL: 0 };
const RATCHETY = { HAT: 1, PERC: 0.8, SNARE: 0.6, TOM: 0.5, CLAP: 0.4, KICK: 0.25, OHAT: 0.2, CYMBAL: 0 };
const weight = (cat, i) => (W[cat] || W.PERC)[i % 16];

function drumHit(track, s, i, ghost) {
  const gen = track.gen;
  const w = weight(track.cat, i);
  s.on = 1;
  s.vel = ghost ? 0.22 + R() * 0.18 : w > 0.8 ? 0.85 + R() * 0.15 : 0.55 + R() * 0.3;
  s.prob = !ghost && w > 0.8 && i % 16 === 0 ? 1 : chance(gen.variation * 0.6) ? pick([0.5, 0.75, 0.75]) : 1;
  s.rat = chance(gen.ratchet * 0.45 * (RATCHETY[track.cat] ?? 0.5)) ? pick([2, 2, 2, 3, 4]) : 1;
  spiceStep(track, s);
}
function drumOff(s) { s.on = 0; s.rat = 1; s.prob = 1; }

export function genDrumRhythm(track) {
  const gen = track.gen;
  const len = track.length;
  const k = 0.15 + gen.density * 1.7;
  const bar = [];
  // first bar is generated, later bars repeat it with variations and a fill at the end
  for (let i = 0; i < len; i++) {
    const s = track.steps[i];
    if (s.frz) continue;
    const w = weight(track.cat, i);
    let on;
    let ghost = false;
    if (i < 16) {
      on = chance(Math.min(1, w * k));
      if (!on && w < 0.45 && chance(gen.ghosts * 0.35 * (GHOSTY[track.cat] ?? 0.5))) { on = true; ghost = true; }
      bar[i] = on ? (ghost ? 2 : 1) : 0;
    } else {
      const fill = i >= len - 4 && len >= 32 ? 0.45 : 0.15;
      const src = bar[i % 16];
      if (src !== undefined && !chance(fill)) { on = src > 0; ghost = src === 2; }
      else { on = chance(Math.min(1, w * k)); }
    }
    if (on) drumHit(track, s, i, ghost); else drumOff(s);
  }
  // a kick needs its downbeat
  if (track.cat === 'KICK' && gen.density > 0.15 && !track.steps[0].frz) {
    drumHit(track, track.steps[0], 0, false);
    track.steps[0].prob = 1;
  }
}

export function euclid(track) {
  const hits = enumIndex(track.gen.hits, 17);
  const rot = enumIndex(track.gen.rotate, 16);
  const n = Math.min(16, track.length);
  for (let i = 0; i < track.length; i++) {
    const s = track.steps[i];
    if (s.frz) continue;
    const j = (((i % n) - rot) % n + n) % n;
    const on = hits > 0 && (j * hits) % n < hits;
    if (on) { drumHit(track, s, i, false); s.prob = 1; s.rat = 1; } else drumOff(s);
  }
}

// ---------- FM melodies ----------
function walk(prev, top) {
  const r = R();
  let d;
  if (r < 0.2) d = 0;
  else if (r < 0.55) d = chance(0.5) ? 1 : -1;
  else if (r < 0.75) d = chance(0.5) ? 2 : -2;
  else if (r < 0.87) d = chance(0.5) ? 3 : -3;
  else if (r < 0.95) d = Math.round((R() * 2 - 1) * top * 0.6);
  else d = 0; // octave-ish leap resolved below
  let n = prev + d;
  if (r >= 0.95) n = prev + (chance(0.5) ? 1 : -1) * Math.max(1, Math.round(top / 2));
  if (n < 0) n = -n;
  if (n > top) n = top - (n - top);
  return Math.max(0, Math.min(top, n));
}

const LENS = [0.25, 0.4, 0.5, 0.5, 0.75, 1, 1.5, 2];

export function genFM(track, mode) {
  // mode: 'all' | 'notes' | 'rhythm'
  const gen = track.gen;
  const sc = scaleOf(gen).length;
  const top = sc * (enumIndex(gen.range, 3) + 1);
  const len = track.length;
  const phrase = len >= 16 ? 8 : len;
  const motif = [];
  let deg = chance(0.6) ? 0 : pick([0, Math.min(top, 4), Math.min(top, 2)]);
  let prevOn = false;
  for (let i = 0; i < len; i++) {
    const s = track.steps[i];
    if (s.frz) { prevOn = !!s.on; deg = s.deg; continue; }
    // pitch
    if (mode !== 'rhythm' || !s.on) {
      if (i >= phrase && motif[i % phrase] !== undefined && !chance(0.3)) deg = motif[i % phrase];
      else if (i % 8 === 0 && chance(0.4)) deg = chance(0.6) ? 0 : Math.min(top, sc >= 7 ? 4 : 3);
      else deg = walk(deg, top);
      if (i < phrase) motif[i] = deg;
      if (mode !== 'rhythm') s.deg = deg;
      else if (!s.on) s.deg = deg;
    }
    // gate
    if (mode !== 'notes') {
      let p = 0.12 + gen.density * 0.8;
      if (i % 4 === 0) p += 0.15;
      else if (i % 2 === 1) p -= 0.1;
      const on = chance(p);
      s.on = on ? 1 : 0;
      if (on) {
        s.vel = i % 4 === 0 ? 0.8 + R() * 0.2 : 0.5 + R() * 0.4;
        s.len = pick(LENS) * (0.6 + gen.density * 0.6);
        s.slide = prevOn && chance(gen.slide * 0.7) ? 1 : 0;
        s.prob = chance(0.08) ? 0.75 : 1;
        s.rat = chance(0.04) ? 2 : 1;
      } else {
        s.slide = 0; s.rat = 1; s.prob = 1;
      }
      prevOn = on;
    }
    spiceStep(track, s);
  }
  refreshNotes(track);
}

// ---------- per-loop evolution ----------
export function mutate(track, P) {
  if (track.type === BREAK) return mutateBreak(track);
  if (track.type === STRETCH) return false;
  if (track.type === BASS) return P ? mutateBass(P, track) : false;
  if (track.type === CHORD) { const c = mutateChords(track); if (c && track.gen.spice > 0.01) for (const s of track.steps) if (s.on && chance(0.2)) spiceStep(track, s); return c; }
  const amt = track.gen.mutate;
  if (amt < 0.01) return false;
  const len = track.length;
  let changed = false;
  const p = amt * 0.14;
  if (track.type === DRUM) {
    for (let i = 0; i < len; i++) {
      const s = track.steps[i];
      if (s.frz || !chance(p)) continue;
      const w = weight(track.cat, i);
      if (s.on) { if (chance(1 - w * 0.8)) { drumOff(s); changed = true; } else { s.vel = Math.min(1, Math.max(0.2, s.vel + (R() - 0.5) * 0.3)); changed = true; } }
      else if (chance(0.25 + w * 0.7)) { drumHit(track, s, i, w < 0.4 && chance(0.5)); changed = true; }
    }
  } else {
    const top = scaleOf(track.gen).length * (enumIndex(track.gen.range, 3) + 1);
    for (let i = 0; i < len; i++) {
      const s = track.steps[i];
      if (s.frz || !chance(p)) continue;
      const r = R();
      if (r < 0.6) s.deg = Math.max(0, Math.min(top, s.deg + pick([-2, -1, 1, 2])));
      else if (r < 0.85) {
        s.on = s.on ? 0 : 1;
        if (s.on) { s.vel = 0.5 + R() * 0.5; s.len = pick(LENS); s.prob = 1; s.rat = 1; }
      } else s.slide = s.slide ? 0 : 1;
      if (track.gen.spice > 0.01 && chance(0.5)) spiceStep(track, s);
      s.note = degToNote(track.gen, s.deg);
      changed = true;
    }
  }
  return changed;
}

// ---------- sound dice: blend two presets of the category, plus jitter ----------
export function diceSound(track, userPresets) {
  const list = presetsFor(track.type, track.cat, userPresets);
  if (!list.length) return null;
  const a = pick(list), b = pick(list);
  const t = R();
  const defs = PARAMS[track.type];
  const np = NPARAMS[track.type];
  const p = new Array(np);
  for (let i = 0; i < np; i++) {
    // keep the level and (on FM) the LFO setup the player dialled in
    // keep the level, the FM LFO setup, the break's tempo fit and the chord FEEL page
    if (i === P_VOL || (track.type === FM && i >= LFO_BASE) || (track.type === BREAK && i === BRK_FIT)
      || (track.type === CHORD && i >= 24)
      || (track.type === STRETCH && [1, 2, 3, 4, 14, 25, 26].includes(i))) { p[i] = track.params[i]; continue; }
    if (defs[i].options) p[i] = chance(0.5) ? a.p[i] : b.p[i];
    else {
      const jitter = i === P_PAN ? 0.15 : 0.12;
      p[i] = clamp01(a.p[i] + (b.p[i] - a.p[i]) * t + (R() * 2 - 1) * jitter);
    }
  }
  return { p, name: `${a.name.split(' ')[0]}×${b.name.split(' ').pop()}` };
}

export { pick, chance };

// chord rhythm + spice on the masked params
export function genChordSteps(track) {
  genChords(track);
  for (let i = 0; i < track.length; i++) spiceStep(track, track.steps[i]);
}
export { genBreak, BSTYLES, CSTYLES, genBass, BASS_STYLES };
