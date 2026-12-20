// Project model, defaults, validation and persistence.
import { DRUM, FM, BREAK, CHORD, STRETCH, BASS, NTYPES, NTRACKS, MAXSTEPS, NPARAMS, defaultParams, MASTER_DEFAULTS, SPEEDS, DELAY_TIMES, clamp01 } from './params.js';
import { NPADS, POOL, J6_COUNT, newPad, padNotes, defaultPads } from './chords.js';
import { defaultChop, SLICE_COUNTS, BARS_OPTS, BUILTIN } from './breaks.js';
import { VOX } from './stretch.js';
import { BSTYLES } from './breakgen.js';
import { BASS_STYLES } from './bassgen.js';
import { FACTORY, findPreset, presetsFor } from './presets.js';
import { defaultGen, defaultMask, genDrumRhythm, genFM, refreshNotes, degToNote } from './gen.js';

export const COLORS = [
  '#ff4d6d', '#ff8a3d', '#ffc83d', '#c6f432', '#4ef08a', '#2ee6c9', '#36c5ff', '#4d8bff',
  '#8f6bff', '#c86bff', '#ff6bd6', '#ff6b8f', '#ffa96b', '#e7ff6b', '#6bffb4', '#6be4ff',
];

export const newStep = () => ({ on: 0, vel: 0.8, prob: 1, rat: 1, deg: 0, note: 48, len: 0.5, slide: 0, sl: 0, ch: 0, bt: -1, frz: 0, locks: null });

export function newTrack(type, presetName, i, used = true) {
  const pr = findPreset(presetName, type) || FACTORY.find((p) => p.type === type);
  const t = {
    used,
    type,
    cat: pr.cat,
    preset: pr.name,
    params: pr.p.slice(),
    length: 16,
    speed: 3,
    mute: false,
    solo: false,
    choke: 0,
    steps: Array.from({ length: MAXSTEPS }, newStep),
    gen: defaultGen(),
    mask: defaultMask(type),
    color: COLORS[i % 16],
  };
  if (type === BREAK) {
    t.smp = null; // { id, name }: 'b:<n>' built-in, 'u:<n>' loaded into the sample store
    t.chop = defaultChop();
    t.slices = [];
    t.length = 64;
  }
  if (type === CHORD) {
    t.pads = defaultPads();
    t.pad = 0; // the pad being edited
    t.length = 32;
  }
  if (type === STRETCH) {
    t.smp = null;
    t.length = 128; // 8 bars: the whole sample, one note
    t.steps[0].on = 1; t.steps[0].len = 128; t.steps[0].vel = 0.9;
  }
  if (type === BASS) t.length = 32;
  if (type === FM || type === BREAK || type === CHORD || type === BASS) applyCatGen(t);
  refreshNotes(t);
  return t;
}

// sensible generator defaults per FM category
export function applyCatGen(t) {
  const g = t.gen;
  const set = (oct, density, slide, range) => {
    g.oct = (oct - 1 + 0.5) / 6; g.density = density; g.slide = slide; g.range = (range - 1 + 0.5) / 3; g.spice = 0.25;
  };
  if (t.type === BREAK) {
    const st = { JUNGLE: 0, DNB: 1, BREAKCORE: 2, HALFTIME: 3, RAW: 4 }[t.cat] ?? 0;
    g.bstyle = (st + 0.5) / BSTYLES.length;
    g.bfx = st === 2 ? 0.6 : st === 4 ? 0.2 : 0.4;
    g.ratchet = st === 2 ? 0.45 : 0.15;
    g.edits = st === 4 ? 0.2 : st === 2 ? 0.75 : 0.5;
    g.ghosts = st === 1 || st === 3 ? 0.2 : 0.35;
    return;
  }
  if (t.type === BASS) {
    const st = Math.max(0, BASS_STYLES.indexOf(t.cat));
    g.bsty = (st + 0.5) / BASS_STYLES.length;
    g.boct = ({ SUB: 0, ACID: 1, BOUNCE: 1, GARAGE: 0, ROLLER: 0 }[t.cat] ?? 0) / 3 + 0.5 / 3;
    g.density = { SUB: 0.35, ACID: 0.6, BOUNCE: 0.5, GARAGE: 0.5, ROLLER: 0.4 }[t.cat] ?? 0.5;
    g.slide = { SUB: 0.05, ACID: 0.35, BOUNCE: 0.1, GARAGE: 0.3, ROLLER: 0.25 }[t.cat] ?? 0.15;
    g.accent = t.cat === 'ACID' ? 0.45 : 0.25;
    g.jumps = { SUB: 0, ACID: 0.4, BOUNCE: 0.6, GARAGE: 0.25, ROLLER: 0.2 }[t.cat] ?? 0.3;
    return;
  }
  if (t.type === CHORD) {
    const cs = { PAD: 0, KEYS: 1, STAB: 2, PLUCK: 1, DREAM: 0 }[t.cat] ?? 0;
    g.cstyle = (cs + 0.5) / 6;
    g.changes = (t.cat === 'STAB' ? 1.5 : 2.5) / 4;
    return;
  }
  switch (t.cat) {
    case 'BASS': set(2, 0.6, 0.25, 1); break;
    case 'LEAD': set(4, 0.5, 0.2, 2); break;
    case 'BELL': set(4, 0.35, 0, 2); break;
    case 'PLUCK': set(4, 0.6, 0.05, 2); break;
    case 'PAD': set(3, 0.25, 0.1, 1); break;
    default: set(3, 0.4, 0.1, 3);
  }
}

// What ✨ GROOVE sets up when the project is still empty.
export const STARTER = [
  [DRUM, '909 Punch'], [DRUM, '909 Snare'], [DRUM, '808 Closed'], [DRUM, '808 Open'],
  [DRUM, '909 Clap'], [DRUM, 'Rim'], [FM, 'Dirt Bass'], [FM, 'Rust Lead'],
];

export function newProject(demo) {
  const p = {
    v: 2,
    name: demo ? 'Demo' : 'Untitled',
    bpm: 122,
    swing: 0.12,
    master: { ...MASTER_DEFAULTS },
    tracks: Array.from({ length: NTRACKS }, (_, i) => newTrack(DRUM, null, i, false)),
  };
  if (demo) {
    STARTER.forEach(([type, name], i) => { p.tracks[i] = newTrack(type, name, i); });
    p.tracks[2].choke = 1; p.tracks[3].choke = 1; // hats choke each other
    const on = (t, idx, vel = 0.9) => idx.forEach((i) => { const s = p.tracks[t].steps[i]; s.on = 1; s.vel = vel; });
    on(0, [0, 4, 8, 12], 1);
    on(1, [4, 12], 0.9);
    on(2, [0, 2, 4, 6, 8, 10, 12, 14, 1, 9], 0.7);
    p.tracks[2].steps[1].vel = 0.35; p.tracks[2].steps[9].vel = 0.35;
    on(3, [6, 14], 0.6);
    on(5, [3, 11], 0.5);
    p.tracks[5].steps[11].prob = 0.5;
    const b = p.tracks[6];
    b.gen.root = 9.5 / 12; b.gen.scale = 1.5 / 13; // A minor
    genFM(b, 'all');
    const l = p.tracks[7];
    l.gen.root = 9.5 / 12; l.gen.scale = 7.5 / 13; // A minor pentatonic
    l.length = 32;
    genFM(l, 'all');
    l.steps.forEach((s, i) => { if (i % 3 === 1) s.on = 0; });
  }
  return p;
}

// ---------- validation (never trust stored data) ----------
const num = (v, d, lo, hi) => (typeof v === 'number' && Number.isFinite(v) ? Math.max(lo, Math.min(hi, v)) : d);

function cleanStep(s, gen, type) {
  const np = NPARAMS[type];
  const o = newStep();
  if (!s || typeof s !== 'object') return o;
  o.on = s.on ? 1 : 0;
  o.vel = num(s.vel, 0.8, 0, 1);
  o.prob = num(s.prob, 1, 0, 1);
  o.rat = Math.round(num(s.rat, 1, 1, 4));
  o.deg = Math.round(num(s.deg, 0, -48, 96));
  o.len = num(s.len, 0.5, 0.05, MAXSTEPS);
  o.slide = s.slide ? 1 : 0;
  o.sl = Math.round(num(s.sl, 0, 0, 63));
  o.ch = Math.round(num(s.ch, 0, 0, NPADS - 1));
  o.bt = Math.round(num(s.bt, -1, -1, 24));
  o.frz = s.frz ? 1 : 0;
  if (s.locks && typeof s.locks === 'object') {
    const l = {};
    let n = 0;
    for (const k in s.locks) {
      const ki = +k;
      if (Number.isInteger(ki) && ki >= 0 && ki < np && typeof s.locks[k] === 'number' && Number.isFinite(s.locks[k])) {
        l[ki] = clamp01(s.locks[k]); n++;
      }
    }
    o.locks = n ? l : null;
  }
  o.note = type === FM ? degToNote(gen, o.deg) : type === BASS ? Math.round(num(s.note, 36, 12, 96)) : 48;
  return o;
}

function cleanPad(p) {
  const o = newPad();
  if (!p || typeof p !== 'object') return o;
  o.root = Math.round(num(p.root, 48, 24, 84));
  o.type = Math.round(num(p.type, 0, 0, POOL.length - 1));
  o.inv = Math.round(num(p.inv, 0, 0, 7));
  o.voi = Math.round(num(p.voi, 0, 0, 3));
  o.add = Math.round(num(p.add, 0, 0, 3));
  o.j6 = Math.round(num(p.j6, -1, -1, J6_COUNT - 1));
  o.key = Math.round(num(p.key, 0, 0, 11));
  return o;
}
function cleanSlices(a) {
  if (!Array.isArray(a)) return [];
  const out = [];
  for (const x of a.slice(0, 64)) {
    if (!x || typeof x !== 'object') continue;
    const s = Math.round(num(x.s, -1, 0, 1e8)), e = Math.round(num(x.e, -1, 0, 1e8));
    if (s < 0 || e <= s) continue;
    out.push({ s, e, pos: Math.round(num(x.pos, 0, 0, 512)), role: 'KSGHO'.includes(x.role) && typeof x.role === 'string' && x.role.length === 1 ? x.role : 'O', on: !!x.on, lv: num(x.lv, 0.5, 0, 1) });
  }
  return out;
}

export function cleanTrack(t, i) {
  const rawType = t && Number.isInteger(t.type) && t.type >= 0 && t.type < NTYPES ? t.type : DRUM;
  const type = rawType;
  const base = newTrack(type, null, i, false);
  if (!t || typeof t !== 'object') return base;
  if (typeof t.cat === 'string') base.cat = t.cat;
  if (typeof t.preset === 'string') base.preset = t.preset.slice(0, 40);
  if (Array.isArray(t.params) && t.params.length === NPARAMS[type]) base.params = t.params.map((v, k) => num(v, base.params[k], 0, 1));
  else if (type === FM) {
    // project from v0.1 (old FM engine): give it a current sound of the same kind
    const pr = presetsFor(FM, base.cat)[0] || FACTORY.find((x) => x.type === FM);
    base.cat = pr.cat; base.preset = pr.name; base.params = pr.p.slice();
  }
  base.length = Math.round(num(t.length, 16, 1, MAXSTEPS));
  base.speed = Math.round(num(t.speed, 3, 0, SPEEDS.length - 1));
  base.mute = !!t.mute;
  base.solo = !!t.solo;
  base.choke = Math.round(num(t.choke, 0, 0, 4));
  if (t.gen && typeof t.gen === 'object') for (const k in base.gen) base.gen[k] = num(t.gen[k], base.gen[k], 0, 1);
  if (Array.isArray(t.mask)) base.mask = t.mask.filter((k) => Number.isInteger(k) && k >= 0 && k < NPARAMS[type]);
  if (typeof t.color === 'string' && /^#[0-9a-f]{6}$/i.test(t.color)) base.color = t.color;
  if (Array.isArray(t.steps)) base.steps = Array.from({ length: MAXSTEPS }, (_, k) => cleanStep(t.steps[k], base.gen, type));
  base.used = typeof t.used === 'boolean' ? t.used : base.steps.some((s) => s.on);
  if (type === BREAK || type === STRETCH) {
    const sm = t.smp;
    base.smp = sm && typeof sm === 'object' && typeof sm.id === 'string' && /^(b:\d+|v:\d+|u:[\w-]+)$/.test(sm.id)
      ? { id: sm.id, name: typeof sm.name === 'string' ? sm.name.slice(0, 40) : 'Sample' } : null;
    if (base.smp && base.smp.id.startsWith('b:') && !BUILTIN[+base.smp.id.slice(2)]) base.smp = null;
    if (base.smp && base.smp.id.startsWith('v:') && !VOX[+base.smp.id.slice(2)]) base.smp = null;
  }
  if (type === BREAK) {
    const c = t.chop && typeof t.chop === 'object' ? t.chop : {};
    base.chop = {
      mode: Math.round(num(c.mode, 0, 0, 1)), n: Math.round(num(c.n, 2, 0, SLICE_COUNTS.length - 1)),
      sens: num(c.sens, 0.5, 0, 1), bars: BARS_OPTS.includes(c.bars) ? c.bars : 1, bpm: num(c.bpm, 120, 20, 400), auto: c.auto ? 1 : 0,
    };
    base.slices = cleanSlices(t.slices);
  }
  if (type === CHORD) {
    base.pads = Array.from({ length: NPADS }, (_, k) => (Array.isArray(t.pads) ? cleanPad(t.pads[k]) : base.pads[k]));
    base.pad = Math.round(num(t.pad, 0, 0, NPADS - 1));
  }
  return base;
}

export function cleanProject(p) {
  if (!p || typeof p !== 'object' || !Array.isArray(p.tracks)) return null;
  const o = newProject(false);
  o.name = typeof p.name === 'string' ? p.name.slice(0, 40) : 'Untitled';
  o.bpm = num(p.bpm, 120, 40, 300);
  o.swing = num(p.swing, 0, 0, 1);
  if (p.master && typeof p.master === 'object') {
    for (const k in o.master) o.master[k] = num(p.master[k], o.master[k], 0, k === 'dTime' ? DELAY_TIMES.length - 1 : 1);
  }
  o.tracks = Array.from({ length: NTRACKS }, (_, i) => cleanTrack(p.tracks[i], i));
  return o;
}

// ---------- persistence ----------
const KEY_AUTO = 'fizzbox.autosave.v1'; // format version lives in the project (v)
const KEY_PROJ = 'fizzbox.projects.v1';
const KEY_USER = 'fizzbox.userpresets.v1';

const readJSON = (k, d) => {
  try { const s = localStorage.getItem(k); return s ? JSON.parse(s) : d; } catch { return d; }
};
const writeJSON = (k, v) => {
  try { localStorage.setItem(k, JSON.stringify(v)); return true; } catch { return false; }
};

export const loadAutosave = () => cleanProject(readJSON(KEY_AUTO, null));
export const saveAutosave = (p) => writeJSON(KEY_AUTO, p);
export const listProjects = () => {
  const m = readJSON(KEY_PROJ, {});
  return m && typeof m === 'object' ? Object.keys(m).sort() : [];
};
export const saveProjectAs = (name, p) => {
  const m = readJSON(KEY_PROJ, {}) || {};
  m[name] = { ...p, name };
  return writeJSON(KEY_PROJ, m);
};
export const loadProject = (name) => {
  const m = readJSON(KEY_PROJ, {}) || {};
  return cleanProject(m[name]);
};
export const deleteProject = (name) => {
  const m = readJSON(KEY_PROJ, {}) || {};
  delete m[name];
  writeJSON(KEY_PROJ, m);
};
export const loadUserPresets = () => {
  const a = readJSON(KEY_USER, []);
  if (!Array.isArray(a)) return [];
  return a.filter((x) => x && Number.isInteger(x.type) && x.type >= 0 && x.type < NTYPES && typeof x.cat === 'string' && typeof x.name === 'string'
    && Array.isArray(x.p) && x.p.length === NPARAMS[x.type]).map((x) => ({ type: x.type, cat: x.cat, name: x.name.slice(0, 24), p: x.p.map((v) => num(v, 0.5, 0, 1)), user: true }));
};
export const saveUserPresets = (a) => writeJSON(KEY_USER, a.map(({ type, cat, name, p }) => ({ type, cat, name, p })));

// Data the audio thread needs for one track.
// a chord pad as the audio thread plays it: n = notes ascending, o = chord tones in stacked order (PLACED arps)
export function padMsg(pad) {
  const n = padNotes(pad);
  const r = n[0];
  const o = n.slice().sort((a, b) => ((a - r) % 12) - ((b - r) % 12) || a - b);
  return { n, o };
}
export const chordsMsg = (t) => (t.pads || []).map(padMsg);
export const slicesMsg = (t) => (t.slices || []).map((x) => [x.s, x.e]);

export function trackMsg(t, effMute) {
  const m = {
    type: t.type,
    params: t.params,
    steps: t.steps.map(stepMsg),
    length: t.length,
    speed: t.speed,
    mute: effMute,
    choke: t.choke,
  };
  if (t.type === BREAK) { m.slices = slicesMsg(t); m.obpm = t.chop.bpm; }
  if (t.type === CHORD) m.chords = chordsMsg(t);
  return m;
}
export const stepMsg = (s) => ({ on: s.on, vel: s.vel, prob: s.prob, rat: s.rat, note: s.note, len: s.len, slide: s.slide, sl: s.sl, ch: s.ch, locks: s.locks });

export { genDrumRhythm };
