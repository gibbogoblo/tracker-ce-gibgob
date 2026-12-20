// UNDERTOW bass lines. The bass reads the harmony from the first CANOPY chord track: at every bass step it knows
// which chord sounds there, every chord change gets a chord tone, notes never hang over into the next chord, and
// passing notes are only allowed where they cannot rub against the chord (no semitone clashes).
// Notes are stored as chord roles (step.bt), so when the chords change the bass line follows them by itself.
import { CHORD, SPEEDS, SCALE_IVS, enumIndex } from './params.js';
import { padNotes } from './chords.js';

export const BASS_STYLES = ['SUB', 'ACID', 'BOUNCE', 'GARAGE', 'ROLLER'];
export const BASS_OCT_LBL = ['LOW', 'MID', 'HIGH'];
const REG = [28, 36, 43]; // lowest root per register: E1, C2, G2
export const ROLE_NAMES = ['ROOT', '3RD', '5TH', '7TH', 'PASS'];
const ROOT = 0, THIRD = 1, FIFTH = 2, SEVENTH = 3, PASS = 4;
export const tok = (role, oct) => role + 5 * (oct + 1);
export const tokRole = (t) => t % 5;
export const tokOct = (t) => Math.floor(t / 5) - 1;

const R = Math.random;
const chance = (p) => R() < p;
const pick = (a) => a[Math.floor(R() * a.length)];
const wpick = (pairs) => { let s = 0; for (const [, w] of pairs) s += w; let r = R() * s; for (const [v, w] of pairs) { r -= w; if (r <= 0) return v; } return pairs[0][0]; };

export function chordSource(P) { return P.tracks.findIndex((t) => t.used && t.type === CHORD); }

function keyMask(gen) {
  const root = enumIndex(gen.root, 12), iv = SCALE_IVS[enumIndex(gen.scale, SCALE_IVS.length)];
  let m = 0;
  for (const x of iv) m |= 1 << ((root + x) % 12);
  return m;
}
function chordOf(notes, root) {
  const tones = [...new Set(notes.map((n) => (((n - root) % 12) + 12) % 12))].sort((a, b) => a - b);
  if (tones[0] !== 0) tones.unshift(0);
  return { root: ((root % 12) + 12) % 12, tones, id: `${((root % 12) + 12) % 12}:${tones.join('.')}` };
}

// The harmony under every bass step: [{ root, tones, id }], plus the key's pitch-class mask.
export function harmonyFor(P, t) {
  const len = t.length;
  const ci = chordSource(P);
  const key = keyMask(t.gen);
  const out = new Array(len);
  const keyChord = () => {
    const root = enumIndex(t.gen.root, 12), iv = SCALE_IVS[enumIndex(t.gen.scale, SCALE_IVS.length)];
    const n = iv.length;
    return chordOf([0, iv[2 % n], iv[4 % n], iv[6 % n]].map((x) => root + x), root);
  };
  if (ci < 0) { const c = keyChord(); out.fill(c); return { list: out, src: -1, key }; }
  const ct = P.tracks[ci];
  const clen = Math.max(1, ct.length);
  let lastOn = -1;
  for (let j = 0; j < clen; j++) if (ct.steps[j].on) lastOn = j;
  if (lastOn < 0) { const c = keyChord(); out.fill(c); return { list: out, src: ci, key }; }
  // the chord that sounds at each chord-track step: the last one struck (it rings on harmonically)
  const at = new Array(clen);
  let curK = lastOn;
  for (let j = 0; j < clen; j++) { if (ct.steps[j].on) curK = j; at[j] = curK; }
  const cache = new Map();
  const bs = SPEEDS[t.speed], cs = SPEEDS[ct.speed];
  for (let i = 0; i < len; i++) {
    const j = Math.floor((i / bs) * cs + 1e-6) % clen;
    const k = at[j];
    const pi = ct.steps[k].ch;
    if (!cache.has(pi)) { const pad = ct.pads[pi] || ct.pads[0]; cache.set(pi, chordOf(padNotes(pad), pad.root)); }
    out[i] = cache.get(pi);
  }
  return { list: out, src: ci, key };
}

// a note for a role inside chord h, in register lo
function toneIv(h, role) {
  const T = h.tones;
  switch (role) {
    case THIRD: return T.find((x) => x === 3 || x === 4) ?? T.find((x) => x === 2 || x === 5) ?? 7;
    case FIFTH: return T.includes(7) ? 7 : T.find((x) => x === 6 || x === 8) ?? 0;
    // a major 7th in the bass rubs a semitone under the chord's root: use the b7 or 6th, else the octave
    case SEVENTH: return T.includes(10) ? 10 : T.includes(9) ? 9 : 12;
    default: return 0;
  }
}
function rootMidi(h, lo) { return lo + (((h.root - lo) % 12) + 12) % 12; }

// passing note into `next` (midi) that fits the key and does not rub against chord h
function passNote(h, keyM, prev, next) {
  const chordPcs = h.tones.map((x) => (h.root + x) % 12);
  const ok = (m) => {
    const pc = ((m % 12) + 12) % 12;
    if (!(keyM >> pc & 1)) return false;
    return chordPcs.every((c) => { const d = Math.abs(c - pc) % 12; return d !== 1 && d !== 11 && d !== 6 || d === 0; });
  };
  const cands = [];
  for (let d = -4; d <= 4; d++) {
    if (d === 0) continue;
    const m = next + d;
    if (m === prev || !ok(m)) continue;
    cands.push([m, Math.abs(d) <= 2 ? 3 : 1]);
  }
  return cands.length ? wpick(cands) : null;
}

// turn every step's role token into a note under the current harmony; returns the number of notes that moved
export function resolveBass(P, t) {
  const { list, key } = harmonyFor(P, t);
  const lo = REG[enumIndex(t.gen.boct, 3)];
  let moved = 0;
  const len = t.length;
  const noteOf = (i) => {
    const s = t.steps[i];
    if (s.bt < 0) return s.note;
    const h = list[i];
    const role = tokRole(s.bt), oct = tokOct(s.bt);
    return rootMidi(h, lo) + toneIv(h, role === PASS ? FIFTH : role) + 12 * oct;
  };
  // chord tones first, then passing notes between them
  const nn = new Array(len);
  for (let i = 0; i < len; i++) nn[i] = noteOf(i);
  for (let i = 0; i < len; i++) {
    const s = t.steps[i];
    if (s.bt < 0 || tokRole(s.bt) !== PASS) continue;
    let j = i + 1;
    while (j < i + len && !t.steps[j % len].on) j++;
    const next = nn[j % len];
    const prev = nn[(i - 1 + len) % len];
    const h = list[i];
    // the pick must be stable for the same harmony: seed from the position
    const m = stablePass(h, key, prev, next, i);
    nn[i] = m ?? rootMidi(h, lo) + toneIv(h, FIFTH) + 12 * tokOct(s.bt);
  }
  for (let i = 0; i < len; i++) {
    const s = t.steps[i];
    if (s.bt < 0) continue;
    const m = Math.max(12, Math.min(96, nn[i]));
    if (m !== s.note) { s.note = m; moved++; }
  }
  return moved;
}
function stablePass(h, key, prev, next, i) {
  const save = Math.random;
  let x = (i * 2654435761 + h.root * 97 + next * 13) >>> 0;
  Math.random = () => { x = (x * 1664525 + 1013904223) >>> 0; return x / 4294967296; };
  try { return passNote(h, key, prev, next); } finally { Math.random = save; }
}

// is this step a chord change (or the start of the loop)?
export function changes(list) {
  return list.map((h, i) => i === 0 || h.id !== list[i - 1].id);
}

// ---------- style vocabulary: per 16th, weight of a hit and the roles it likes ----------
const STYLE = {
  SUB: { w: [1, 0, 0, 0.05, 0, 0, 0.1, 0, 0.45, 0, 0.25, 0.05, 0, 0, 0.15, 0], len: 'fill', roles: [[ROOT, 9], [FIFTH, 1.5]], oct: [[0, 1]] },
  ACID: { w: [1, 0.55, 0.75, 0.6, 0.9, 0.5, 0.8, 0.6, 0.95, 0.55, 0.75, 0.6, 0.9, 0.5, 0.8, 0.7], len: 0.5,
    roles: [[ROOT, 5], [FIFTH, 1.6], [SEVENTH, 0.9], [THIRD, 0.6], [PASS, 0.9]], oct: [[0, 5], [1, 2.2]] },
  BOUNCE: { w: [0.35, 0, 1, 0.3, 0.1, 0, 1, 0.3, 0.3, 0, 1, 0.3, 0.1, 0, 1, 0.45], len: 0.8,
    roles: [[ROOT, 6], [FIFTH, 1.2], [THIRD, 0.4]], oct: [[0, 3], [1, 2.4]] },
  GARAGE: { w: [1, 0, 0.1, 0.55, 0.05, 0.15, 0.7, 0.35, 0.15, 0.1, 0.8, 0.35, 0.05, 0.4, 0.5, 0.2], len: 'mid',
    roles: [[ROOT, 5], [FIFTH, 1.8], [SEVENTH, 0.7], [PASS, 1.1], [THIRD, 0.5]], oct: [[0, 4], [1, 1.2]] },
  ROLLER: { w: [1, 0, 0, 0.25, 0, 0, 0.35, 0.2, 0, 0, 0.9, 0, 0, 0.2, 0.3, 0.1], len: 'fill',
    roles: [[ROOT, 6], [FIFTH, 2], [SEVENTH, 0.6]], oct: [[0, 5], [-1, 0.8], [1, 0.8]] },
};

// one bar of rhythm + roles from the style
function makeBar(st, g, strongOnly) {
  const bar = [];
  const dens = 0.25 + g.density * 1.1;
  for (let j = 0; j < 16; j++) {
    const w = st.w[j] * (j === 0 ? 1 : dens);
    if (strongOnly && st.w[j] < 0.7) { bar.push(null); continue; }
    if (!(j === 0 || chance(Math.min(1, w)))) { bar.push(null); continue; }
    bar.push(hit(st, g, j));
  }
  return bar;
}
function hit(st, g, j) {
  let role = wpick(st.roles);
  if (role === PASS && (j % 4 === 0 || !chance(0.3 + g.passing))) role = ROOT;
  let oct = wpick(st.oct.map(([o, w]) => [o, o === 0 ? w : w * (0.3 + g.jumps * 1.4)]));
  if (j === 0 && oct > 0 && chance(0.7)) oct = 0;
  const accent = chance(g.accent * (j % 4 === 0 ? 0.55 : 0.35));
  return { role, oct, vel: accent ? 0.95 : (j % 4 === 0 ? 0.78 : 0.6) + R() * 0.08, slide: chance(g.slide * 0.6) ? 1 : 0 };
}

// mode: 'all' | 'notes' (new roles, same rhythm) | 'rhythm'
export function genBass(P, t, mode = 'all') {
  const g = t.gen;
  const style = BASS_STYLES[enumIndex(g.bsty, BASS_STYLES.length)];
  const st = STYLE[style];
  const len = t.length, steps = t.steps;
  const { list } = harmonyFor(P, t);
  const chg = changes(list);
  if (mode !== 'notes') {
    const A = makeBar(st, g), B = makeBar(st, g);
    for (let i = 0; i < len; i++) {
      const s = steps[i];
      if (s.frz) continue;
      const j = i % 16, b = Math.floor(i / 16);
      let src = (b % 4 === 3 && chance(0.6)) ? B : A;
      let x = src[j];
      if (b > 0 && chance(0.12)) x = chance(Math.min(1, st.w[j] * (0.25 + g.density))) ? hit(st, g, j) : null;
      // every chord change is played, on a chord tone
      if (chg[i] && !x) x = hit(st, g, j);
      if (x) {
        if (chg[i] && (x.role === PASS || x.role === SEVENTH)) x = { ...x, role: chance(0.85) ? ROOT : FIFTH };
        s.on = 1; s.vel = x.vel; s.slide = x.slide; s.prob = 1; s.rat = 1;
        if (mode === 'all' || s.bt < 0) s.bt = tok(x.role, x.oct);
        s.len = st.len === 'fill' || st.len === 'mid' ? 1 : st.len;
      } else { s.on = 0; s.slide = 0; s.rat = 1; s.prob = 1; }
    }
  } else {
    for (let i = 0; i < len; i++) {
      const s = steps[i];
      if (s.frz || !s.on) continue;
      let x = hit(st, g, i % 16);
      if (chg[i] && (x.role === PASS || x.role === SEVENTH)) x = { ...x, role: ROOT };
      s.bt = tok(x.role, x.oct);
    }
  }
  if (!steps[0].frz) steps[0].slide = 0;
  shapeLengths(t, st, chg);
  if (style === 'ACID' || style === 'GARAGE') for (let i = 0; i < len; i++) if (steps[i].on && steps[i].len > 0 && chance(0.02)) steps[i].rat = 2;
  resolveBass(P, t);
  return true;
}

// gate lengths: styles that hold notes fill up to the next note; nothing hangs over a chord change
function shapeLengths(t, st, chg) {
  const len = t.length, steps = t.steps;
  for (let i = 0; i < len; i++) {
    const s = steps[i];
    if (!s.on || s.frz) continue;
    let gap = 1;
    while (gap < len && !steps[(i + gap) % len].on) gap++;
    let toChange = 1;
    while (toChange < len && !chg[(i + toChange) % len]) toChange++;
    let l = s.len;
    if (st.len === 'fill') l = gap - 0.15;
    else if (st.len === 'mid') l = Math.min(gap - 0.1, pick([0.75, 1, 1.5, 2, 3]));
    else l = Math.min(l, gap > 1 ? gap - 0.15 : 0.6);
    if (l > toChange - 0.08) l = toChange - 0.08;
    s.len = Math.max(0.15, Math.min(16, l));
  }
}

// a little change every loop, always back through the harmony
export function mutateBass(P, t) {
  const amt = t.gen.mutate;
  if (amt < 0.01) return false;
  const st = STYLE[BASS_STYLES[enumIndex(t.gen.bsty, BASS_STYLES.length)]];
  const { list } = harmonyFor(P, t);
  const chg = changes(list);
  const p = amt * 0.12;
  let changed = false;
  for (let i = 0; i < t.length; i++) {
    const s = t.steps[i];
    if (s.frz || chg[i] || !chance(p)) continue;
    const r = R();
    if (s.on && s.bt >= 0 && r < 0.45) { const x = hit(st, t.gen, i % 16); s.bt = tok(x.role, x.oct); }
    else if (r < 0.75) {
      s.on = s.on ? 0 : 1;
      if (s.on) { const x = hit(st, t.gen, i % 16); s.bt = tok(x.role, x.oct); s.vel = x.vel; s.slide = x.slide; s.prob = 1; s.rat = 1; s.len = 0.5; }
    } else if (s.on) s.slide = s.slide ? 0 : 1;
    else continue;
    changed = true;
  }
  if (changed) { shapeLengths(t, st, chg); resolveBass(P, t); }
  return changed;
}

// a manually chosen note: keep it as a chord role when it is one, so it follows chord edits; else pin it
export function setBassNote(P, t, i, midi) {
  const s = t.steps[i];
  const { list } = harmonyFor(P, t);
  const h = list[i];
  const lo = REG[enumIndex(t.gen.boct, 3)];
  const base = rootMidi(h, lo);
  s.note = midi;
  s.bt = -1;
  for (const role of [ROOT, THIRD, FIFTH, SEVENTH]) {
    const iv = toneIv(h, role);
    const d = midi - (base + iv);
    if (d % 12 === 0 && d / 12 >= -1 && d / 12 <= 2) { s.bt = tok(role, d / 12); break; }
  }
  return s.bt >= 0;
}

// for the UI: is midi a tone of the chord at step i?
export function inChord(P, t, i, midi, hm) {
  const h = (hm || harmonyFor(P, t)).list[i];
  if (!h) return true;
  const pc = (((midi - h.root) % 12) + 12) % 12;
  return h.tones.includes(pc);
}
export const bassRegister = (t) => REG[enumIndex(t.gen.boct, 3)];
