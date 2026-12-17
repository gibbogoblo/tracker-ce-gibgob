// Pattern generators for RAZOR (break chops) and CANOPY (chord rhythms). Pure functions on the track model.
//
// The break generator follows how jungle / drum & bass / breakcore beats are usually programmed from a
// chopped break:
//   * the beat is built one beat (four 16ths) at a time, from either a NATURAL chunk (the break's own slices
//     in their own order, starting on a beat whose first hit has the right role) or a re-programmed CELL
//     of kick / snare / ghost / hat roles taken from the style's vocabulary;
//   * the snare backbeat (2 and 4; beat 3 for halftime) and the kick on the one are kept, so it always grooves;
//   * phrases are 2-bar call / answer motifs (A B A B'), with a fill at the end of every 4th bar
//     (snare rolls climbing in pitch, ratchets, a reversed hit into the downbeat);
//   * effects are dropped in "here and there" as per-step locks: reversed hits, pitched-down beats,
//     tape stops, stutters, comb tuned to the key, delay throws, bitcrush, tape wobble.
import {
  BREAK, CHORD, PARAMS, BRK_PITCH, BRK_REV, BRK_BEND, BRK_COMB, BRK_CTUNE, BRK_BITS, P_DLY,
  enumIndex, enumValue, clamp01,
} from './params.js';

const R = Math.random;
const pick = (a) => a[Math.floor(R() * a.length)];
const chance = (p) => R() < p;
const wpick = (items, w) => {
  let s = 0; for (const x of w) s += x;
  let r = R() * s;
  for (let i = 0; i < items.length; i++) { r -= w[i]; if (r <= 0) return items[i]; }
  return items[items.length - 1];
};

export const BSTYLES = ['JUNGLE', 'DNB', 'BREAKCORE', 'HALFTIME', 'ORIGINAL'];
export const ROLES = ['K', 'S', 'G', 'H', 'O'];
export const ROLE_NAMES = { K: 'KICK', S: 'SNARE', G: 'GHOST', H: 'HAT', O: 'OTHER' };

// one bar = four cells (one per beat); K kick, S snare, G ghost snare, H hat / ride, O anything, . rest
const VOCAB = {
  JUNGLE: [
    ['K.K.', 'K...', 'K..K', 'K.H.', 'K.KH'],
    ['S..G', 'S.G.', 'S...', 'S..S', 'S.GH'],
    ['.GK.', '..K.', 'K.K.', '.HKK', '..KG', 'GHK.'],
    ['S..G', 'S.G.', '.GS.', 'S.GS', 'S..K'],
  ],
  DNB: [
    ['K...', 'K..H', 'K.H.'],
    ['S...', 'S..H', 'S.H.'],
    ['..K.', '..KH', 'H.K.', '..K.'],
    ['S...', 'S..H', 'S..K', 'S.H.'],
  ],
  BREAKCORE: [
    ['K.K.', 'KK.K', 'K.SK', 'KKKK', 'K.KS'],
    ['S.SS', 'S..S', 'SGSG', 'S.GS'],
    ['K.KS', '.SKK', 'KSKS', 'K.K.'],
    ['SSSS', 'S.SS', 'SGSS', 'S.KS'],
  ],
  HALFTIME: [
    ['K...', 'K..H', 'K.H.'],
    ['..H.', 'H.H.', '..K.', '...K', 'H...'],
    ['S...', 'S..H', 'S.G.'],
    ['..K.', '.GH.', 'H.K.', 'K..G'],
  ],
};
VOCAB.ORIGINAL = VOCAB.JUNGLE;
const FILLS = {
  JUNGLE: ['SSSS', 'SGSS', 'S.SS', 'GSSS', 'KSSS'],
  DNB: ['S.SS', 'SSSS', 'S.S.', 'SS.S'],
  BREAKCORE: ['SSSS', 'KSKS', 'SSSS', 'GSSS'],
  HALFTIME: ['S.SS', '..SS', 'S..S'],
  ORIGINAL: ['S.SS', 'SSSS'],
};
// effect weights per style: rev, down, stop, comb, dly, stut, crush, tape
const FX_KINDS = ['rev', 'down', 'stop', 'comb', 'dly', 'stut', 'crush', 'tape'];
const FX_W = {
  JUNGLE: [3, 3, 1.2, 1.2, 2, 2.5, 0.3, 0.8],
  DNB: [3, 1.5, 1.5, 1.5, 2.5, 1.2, 0.2, 0.6],
  BREAKCORE: [2.5, 2, 1, 1.5, 1, 4, 3, 1],
  HALFTIME: [2.5, 3, 1.5, 1.5, 2.5, 1, 0.5, 2],
  ORIGINAL: [2, 1, 0.8, 1, 2, 1, 0.2, 1],
};
const FX_RATE = { JUNGLE: 1, DNB: 0.8, BREAKCORE: 1.8, HALFTIME: 0.9, ORIGINAL: 0.6 };
const backbeat = (style) => (style === 'HALFTIME' ? [8] : style === 'BREAKCORE' ? [4, 12] : [4, 12]);

// the param slots the generator writes as locks (everything else in a step's locks is the player's)
export const BREAK_FX_KEYS = [BRK_PITCH, BRK_REV, BRK_BEND, 4, 17, BRK_COMB, BRK_CTUNE, BRK_BITS, 13, 19, P_DLY];

const PITCH_N = PARAMS[BREAK][BRK_PITCH].options.length; // 49: -24 .. +24
const pitchV = (st) => enumValue(Math.max(-24, Math.min(24, st)) + 24, PITCH_N);

// ---------- slice lookup ----------
function sliceCtx(track) {
  const sl = track.slices || [];
  const n = sl.length;
  const byRole = { K: [], S: [], G: [], H: [], O: [] };
  const natAt = new Map();
  sl.forEach((s, i) => {
    if (s.on) byRole[s.role] && byRole[s.role].push(i);
    if (s.on && !natAt.has(s.pos)) natAt.set(s.pos, i);
  });
  // fallbacks so every role resolves to something that sounds like it
  const loud = (a) => a.slice().sort((x, y) => sl[y].lv - sl[x].lv);
  const all = sl.map((_, i) => i);
  const onAll = all.filter((i) => sl[i].on);
  const any = onAll.length ? onAll : all;
  if (!byRole.K.length) byRole.K = loud(any).slice(0, 2);
  if (!byRole.S.length) byRole.S = byRole.G.length ? loud(byRole.G).slice(0, 2) : loud(any.filter((i) => !byRole.K.includes(i))).slice(0, 2);
  if (!byRole.S.length) byRole.S = byRole.K.slice();
  if (!byRole.G.length) byRole.G = byRole.S.slice();
  if (!byRole.H.length) byRole.H = byRole.O.length ? byRole.O.slice() : loud(any).slice(-3);
  if (!byRole.O.length) byRole.O = any.slice();
  // a favourite slice per role, so the beat keeps a consistent kit (the loudest takes)
  const pref = {};
  for (const r of ROLES) {
    const c = loud(byRole[r]);
    pref[r] = c.length ? c[chance(0.75) ? 0 : Math.min(c.length - 1, 1)] : 0;
  }
  const loop16 = Math.max(1, track.chop ? Math.round(track.chop.bars * 16) : 16);
  return { sl, n, byRole, natAt, pref, loop16 };
}

function pickSlice(ctx, role, i16) {
  const c = ctx.byRole[role] || ctx.byRole.O;
  if (!c.length) return 0;
  if (chance(0.62) && c.includes(ctx.pref[role])) return ctx.pref[role];
  // prefer takes that sat at the same place in the original break
  const w = c.map((k) => {
    const p = ctx.sl[k].pos % 16;
    return p === i16 ? 4 : p % 4 === i16 % 4 ? 1.8 : 1;
  });
  return wpick(c, w);
}

function velFor(role, lv) {
  switch (role) {
    case 'K': return 0.9 + R() * 0.1;
    case 'S': return 0.88 + R() * 0.12;
    case 'G': return 0.34 + R() * 0.2;
    case 'H': return 0.5 + R() * 0.25;
    default: return 0.55 + (lv ?? 0.5) * 0.35;
  }
}

// ---------- beats ----------
// returns 4 hits (null = rest): { sl, vel, rat, role }
function natBeat(ctx, q, wantRole) {
  // a beat-long chunk of the break in its own order, from a source beat whose first hit plays wantRole
  const beats = Math.max(1, Math.floor(ctx.loop16 / 4));
  const cands = [];
  for (let b = 0; b < beats; b++) {
    const k = ctx.natAt.get(b * 4);
    if (k === undefined) continue;
    const r = ctx.sl[k].role;
    const ok = !wantRole || r === wantRole || (wantRole === 'S' && r === 'G' && ctx.sl[k].lv > 0.5);
    if (ok) cands.push(b);
  }
  if (!cands.length) return null;
  // the same beat of the original bar is the most natural choice
  const b = wpick(cands, cands.map((x) => (x % 4 === q ? 3 : 1)));
  const out = [];
  for (let j = 0; j < 4; j++) {
    const k = ctx.natAt.get(b * 4 + j);
    if (k === undefined) { out.push(null); continue; }
    const s = ctx.sl[k];
    out.push({ sl: k, vel: Math.min(1, 0.55 + s.lv * 0.45), rat: 1, role: s.role });
  }
  return out;
}

function cellBeat(ctx, cell, q, gen) {
  const out = [];
  for (let j = 0; j < 4; j++) {
    const r = cell[j];
    if (r === '.') { out.push(null); continue; }
    const i16 = q * 4 + j;
    const k = pickSlice(ctx, r, i16);
    out.push({ sl: k, vel: velFor(r, ctx.sl[k] && ctx.sl[k].lv), rat: 1, role: r });
  }
  return out;
}

function makeBar(ctx, style, gen, fill) {
  const voc = VOCAB[style];
  const edits = style === 'ORIGINAL' ? gen.edits * 0.35 : gen.edits;
  const bar = [];
  for (let q = 0; q < 4; q++) {
    let beat = null;
    const fillBeat = fill && (q === 3 || (fill > 1 && q === 2));
    if (fillBeat) {
      beat = cellBeat(ctx, pick(FILLS[style]), q, gen);
      // rolls climbing in pitch, louder toward the downbeat
      let up = 0;
      beat.forEach((h, j) => {
        if (!h) return;
        h.vel = Math.min(1, 0.6 + j * 0.12 + R() * 0.1);
        if (chance(0.35 + gen.ratchet * 0.6)) h.rat = j >= 2 ? pick([2, 3, 4]) : pick([2, 2, 3]);
        if (chance(0.4)) { up += pick([1, 2, 2, 3]); h.pitch = up; }
      });
    } else {
      const cell = pick(voc[q]);
      const want = cell[0] === '.' ? null : cell[0] === 'G' || cell[0] === 'H' ? null : cell[0];
      if (!chance(edits)) beat = natBeat(ctx, q, want);
      if (!beat) beat = cellBeat(ctx, cell, q, gen);
    }
    bar.push(...beat);
  }
  // structure: kick on the one, the backbeat snare
  if (style !== 'BREAKCORE' || chance(0.8)) {
    if (!bar[0] || bar[0].role !== 'K') { const k = pickSlice(ctx, 'K', 0); bar[0] = { sl: k, vel: velFor('K'), rat: 1, role: 'K' }; }
  }
  for (const b of backbeat(style)) {
    if (fill && b >= 12) continue;
    if (!bar[b] || (bar[b].role !== 'S')) { const k = pickSlice(ctx, 'S', b); bar[b] = { sl: k, vel: velFor('S'), rat: 1, role: 'S' }; }
  }
  // density: thin out or fill in the off-16ths with ghosts / hats
  for (let i = 0; i < 16; i++) {
    const strong = i === 0 || backbeat(style).includes(i);
    const h = bar[i];
    if (h && !strong && (h.role === 'G' || h.role === 'H' || h.role === 'O') && chance((1 - gen.density) * 0.55)) bar[i] = null;
    else if (!h && chance(gen.density * gen.ghosts * (i & 1 ? 0.9 : 0.5))) {
      const r = chance(0.6) ? 'G' : 'H';
      const k = pickSlice(ctx, r, i);
      bar[i] = { sl: k, vel: velFor(r), rat: 1, role: r };
    }
    // rolls on ghosts and hats
    const x = bar[i];
    if (x && x.rat === 1 && (x.role === 'G' || x.role === 'H') && chance(gen.ratchet * (style === 'BREAKCORE' ? 0.7 : 0.35))) x.rat = pick([2, 2, 3, 4]);
  }
  return bar;
}

// vary a few beats of a bar (the "answer" or a repeat with a twist)
function varyBar(ctx, style, gen, bar, amount) {
  const out = bar.map((h) => (h ? { ...h } : null));
  for (let q = 0; q < 4; q++) {
    if (!chance(amount)) continue;
    const nb = makeBar(ctx, style, gen, 0).slice(q * 4, q * 4 + 4);
    for (let j = 0; j < 4; j++) {
      const i = q * 4 + j;
      if (i === 0 || backbeat(style).includes(i)) continue;
      out[i] = nb[j];
    }
  }
  return out;
}

// ---------- effects ----------
function hitsIn(steps, a, b, len) {
  const r = [];
  for (let i = a; i < b && i < len; i++) if (steps[i].on && !steps[i].frz) r.push(i);
  return r;
}
function lock(s, k, v) { if (!s.locks) s.locks = {}; s.locks[k] = clamp01(v); }

function applyFx(track, ctx, style) {
  const gen = track.gen, steps = track.steps, len = track.length;
  const bars = Math.max(1, Math.ceil(len / 16));
  const amt = gen.bfx;
  if (amt < 0.01) return;
  let events = Math.round(bars * amt * 2.4 * FX_RATE[style] + (R() - 0.5));
  const root = enumIndex(gen.root ?? 0, 12);
  const combNote = (oct) => 36 + 12 * oct + root; // C.TUNE spans C2..B5
  const cv = (midi) => enumValue(Math.max(0, Math.min(47, midi - 36)), 48);
  const w = FX_W[style];
  while (events-- > 0) {
    const kind = wpick(FX_KINDS, w);
    const bar = Math.floor(R() * bars);
    const b0 = bar * 16;
    const lastBar = bar === bars - 1 || bar % 4 === 3;
    switch (kind) {
      case 'rev': { // a reversed hit, usually pulling into the next downbeat
        const h = hitsIn(steps, b0 + (chance(0.7) ? 12 : 0), b0 + 16, len);
        if (!h.length) break;
        const i = chance(0.6) ? h[h.length - 1] : pick(h);
        lock(steps[i], BRK_REV, 0.75);
        break;
      }
      case 'down': { // a whole beat pitched down
        const q = Math.floor(R() * 4);
        const d = pick([-12, -7, -5, -5, -3, -12]);
        for (const i of hitsIn(steps, b0 + q * 4, b0 + q * 4 + 4, len)) lock(steps[i], BRK_PITCH, pitchV(d));
        break;
      }
      case 'stop': { // tape stop on the last hit of a phrase
        if (!lastBar && chance(0.6)) break;
        const h = hitsIn(steps, b0 + 8, b0 + 16, len);
        if (!h.length) break;
        const i = h[h.length - 1];
        lock(steps[i], BRK_BEND, enumValue(chance(0.7) ? 0 : 12, PITCH_N));
        lock(steps[i], 17, 0.75); // let it ring
        steps[i].rat = 1;
        break;
      }
      case 'comb': { // a metallic, tuned ring on a snare or hat
        const h = hitsIn(steps, b0, b0 + 16, len).filter((i) => ['S', 'H', 'G'].includes(roleOf(track, steps[i])));
        if (!h.length) break;
        const n = 1 + (chance(0.4) ? 1 : 0);
        const tune = cv(combNote(pick([1, 1, 2])));
        for (let j = 0; j < n; j++) {
          const i = pick(h);
          lock(steps[i], BRK_COMB, 0.5 + R() * 0.35);
          lock(steps[i], BRK_CTUNE, tune);
        }
        break;
      }
      case 'dly': { // delay throw on a snare
        const h = hitsIn(steps, b0, b0 + 16, len).filter((i) => roleOf(track, steps[i]) === 'S');
        if (!h.length) break;
        const i = chance(0.6) ? h[h.length - 1] : pick(h);
        lock(steps[i], P_DLY, 0.6 + R() * 0.25);
        break;
      }
      case 'stut': { // the same slice repeated on 2-4 sixteenths
        const h = hitsIn(steps, b0, b0 + 13, len);
        if (!h.length) break;
        const i = pick(h);
        const n = pick([2, 3, 3, 4]);
        const up = chance(0.4);
        for (let j = 1; j < n && i + j < Math.min(b0 + 16, len); j++) {
          const s = steps[i + j];
          if (s.frz) break;
          s.on = 1; s.sl = steps[i].sl; s.vel = Math.max(0.35, steps[i].vel * (1 - j * 0.12)); s.rat = 1; s.prob = 1;
          s.locks = steps[i].locks ? { ...steps[i].locks } : null;
          if (up) lock(s, BRK_PITCH, pitchV(j * 2));
        }
        break;
      }
      case 'crush': {
        const q = Math.floor(R() * 4);
        for (const i of hitsIn(steps, b0 + q * 4, b0 + q * 4 + 4, len)) {
          lock(steps[i], BRK_BITS, 0.55 + R() * 0.3);
          if (chance(0.5)) lock(steps[i], 13, 0.35 + R() * 0.3);
        }
        break;
      }
      case 'tape': {
        const q = Math.floor(R() * 4);
        for (const i of hitsIn(steps, b0 + q * 4, b0 + q * 4 + 4, len)) lock(steps[i], 19, 0.6 + R() * 0.4);
        break;
      }
    }
  }
}
const roleOf = (track, s) => (track.slices && track.slices[s.sl] ? track.slices[s.sl].role : 'O');

function clearFx(s) {
  if (!s.locks) return;
  for (const k of BREAK_FX_KEYS) delete s.locks[k];
  if (!Object.keys(s.locks).length) s.locks = null;
}

// mode: 'all' (new beat + effects) | 'shuffle' (the break's own beats re-ordered) | 'fx' (new effects) | 'clean'
export function genBreak(track, mode = 'all') {
  const gen = track.gen, steps = track.steps, len = track.length;
  const style = BSTYLES[enumIndex(gen.bstyle, BSTYLES.length)];
  const ctx = sliceCtx(track);
  if (!ctx.n) return false;
  if (mode === 'clean') {
    for (let i = 0; i < len; i++) { const s = steps[i]; if (s.frz) continue; clearFx(s); s.rat = 1; }
    return true;
  }
  if (mode === 'fx') {
    for (let i = 0; i < len; i++) if (!steps[i].frz) clearFx(steps[i]);
    applyFx(track, ctx, style);
    return true;
  }
  const bars = Math.max(1, Math.ceil(len / 16));
  let A, B;
  if (mode === 'shuffle') {
    // beat-level shuffle of the original: every beat is a natural chunk, kick beats stay on the one
    const sb = () => {
      const bar = [];
      for (let q = 0; q < 4; q++) bar.push(...(natBeat(ctx, q, q === 0 ? 'K' : (q === 1 || q === 3) && chance(0.7) ? 'S' : null) || [null, null, null, null]));
      return bar;
    };
    A = sb(); B = sb();
  } else {
    A = makeBar(ctx, style, gen, 0);
    B = varyBar(ctx, style, gen, A, 0.35 + gen.edits * 0.3);
  }
  const fills = gen.fills;
  for (let b = 0; b < bars; b++) {
    let bar;
    const phrase = b % 4;
    const fill = mode !== 'shuffle' && ((phrase === 3 && chance(0.2 + fills * 0.8)) || (phrase === 1 && chance(fills * 0.3)))
      ? (b % 8 === 7 && fills > 0.5 ? 2 : 1) : 0;
    if (fill) bar = makeBar(ctx, style, gen, fill);
    else if (b === 0) bar = A;
    else if (phrase % 2 === 1) bar = b % 8 === 7 || chance(0.35) ? varyBar(ctx, style, gen, B, 0.3) : B;
    else bar = chance(0.7) ? A : varyBar(ctx, style, gen, A, 0.25);
    if (fill) { // keep the first half of the bar from its motif so the fill answers it
      const src = phrase % 2 === 1 ? B : A;
      for (let i = 0; i < (fill > 1 ? 8 : 12); i++) bar[i] = src[i];
    }
    for (let j = 0; j < 16; j++) {
      const i = b * 16 + j;
      if (i >= len) break;
      const s = steps[i];
      if (s.frz) continue;
      const h = bar[j];
      s.locks = null; s.prob = 1;
      if (!h) { s.on = 0; s.rat = 1; continue; }
      s.on = 1; s.sl = h.sl; s.vel = h.vel; s.rat = h.rat;
      if (h.pitch) lock(s, BRK_PITCH, pitchV(h.pitch));
      // ghosts come and go a little
      if ((h.role === 'G' || h.role === 'H') && chance(0.12 * (0.5 + gen.edits))) s.prob = pick([0.5, 0.75]);
    }
  }
  if (mode !== 'shuffle' || gen.bfx > 0.5) applyFx(track, ctx, style);
  return true;
}

// a little change each loop
export function mutateBreak(track) {
  const amt = track.gen.mutate;
  if (amt < 0.01) return false;
  const ctx = sliceCtx(track);
  if (!ctx.n) return false;
  const style = BSTYLES[enumIndex(track.gen.bstyle, BSTYLES.length)];
  let changed = false;
  const p = amt * 0.12;
  for (let i = 0; i < track.length; i++) {
    const s = track.steps[i];
    if (s.frz || !chance(p)) continue;
    const i16 = i % 16;
    const strong = i16 === 0 || backbeat(style).includes(i16);
    const r = R();
    if (s.on) {
      const role = roleOf(track, s);
      if (r < 0.4) s.sl = pickSlice(ctx, strong ? role : pick(['G', 'H', role]), i16);
      else if (r < 0.6 && !strong) s.on = 0;
      else if (r < 0.8) s.rat = s.rat > 1 ? 1 : pick([2, 3]);
      else { clearFx(s); if (chance(0.6)) lock(s, pick([BRK_REV, BRK_PITCH]), chance(0.5) ? 0.75 : pitchV(pick([-12, -7, -5]))); }
    } else if (r < 0.5) {
      const role = chance(0.6) ? 'G' : 'H';
      s.on = 1; s.sl = pickSlice(ctx, role, i16); s.vel = velFor(role); s.rat = 1; s.prob = 1; s.locks = null;
    } else continue;
    changed = true;
  }
  return changed;
}

// ---------- CANOPY chord rhythms ----------
export const CSTYLES = ['HOLD', 'PULSE', 'STABS', 'OFFBEAT', 'SYNCO', 'JUNGLE'];
export const CHANGES = [4, 8, 16, 32];
export const CHANGE_LBL = ['1/4', '1/2', '1 BAR', '2 BAR'];
export const CORDERS = ['PROG', 'BOUNCE', 'WALK', 'RANDOM'];

function padOrder(count, mode, n) {
  const out = [];
  let cur = 0, dir = 1;
  for (let i = 0; i < n; i++) {
    if (mode === 0) cur = i % count;
    else if (mode === 1) { // 1 2 3 4 3 2 ..
      if (i) { if (cur + dir >= count || cur + dir < 0) dir = -dir; cur += dir; }
      if (count < 2) cur = 0;
    } else if (mode === 2) { if (i) cur = Math.max(0, Math.min(count - 1, cur + pick([-1, 1, 1, -2, 2]))); }
    else cur = i === 0 ? 0 : (cur + 1 + Math.floor(R() * Math.max(1, count - 1))) % count;
    out.push(cur);
  }
  return out;
}

// hits within one chord span of `span` steps: [offset, length]
function spanHits(style, span, density) {
  const h = [];
  switch (style) {
    case 'HOLD': h.push([0, span - 0.15]); if (span >= 16 && chance(density * 0.5)) { h[0][1] = span * 0.5 - 0.15; h.push([span * 0.5, span * 0.5 - 0.15]); } break;
    case 'PULSE': {
      const e = density > 0.6 ? 2 : 4;
      for (let i = 0; i < span; i += e) h.push([i, e * 0.75]);
      break;
    }
    case 'STABS': {
      const cand = [0, 3, 6, 10, 12, 14];
      for (let i = 0; i < span; i += 16) for (const c of cand) {
        if (i + c >= span) continue;
        if (c === 0 || chance(0.25 + density * 0.6)) h.push([i + c, pick([0.5, 0.75, 1])]);
      }
      break;
    }
    case 'OFFBEAT':
      for (let i = 2; i < span; i += 4) h.push([i, density > 0.65 ? 1.5 : 1]);
      if (chance(0.3)) h.unshift([0, 1]);
      break;
    case 'SYNCO': { // 3 + 3 + 2 groupings
      const g = [0, 3, 6];
      for (let i = 0; i < span; i += 8) for (const c of g) if (i + c < span) h.push([i + c, c === 6 ? 1.5 : 2.5]);
      break;
    }
    default: // JUNGLE: long pads with a re-strike late in the bar
      h.push([0, Math.min(span, 10) - 0.15]);
      if (span >= 12) h.push([chance(0.5) ? 10 : 14, span - (chance(0.5) ? 10 : 14) - 0.15]);
  }
  return h.filter(([o]) => o < span);
}

export function genChords(track) {
  const gen = track.gen, steps = track.steps, len = track.length;
  const style = CSTYLES[enumIndex(gen.cstyle, CSTYLES.length)];
  const span = CHANGES[enumIndex(gen.changes, CHANGES.length)];
  const used = (track.pads || []).map((p, i) => (p ? i : -1)).filter((i) => i >= 0);
  const count = Math.max(1, Math.min(used.length || 1, enumIndex(gen.pads, 11) + 2));
  const order = padOrder(count, enumIndex(gen.order, CORDERS.length), Math.ceil(len / span));
  const anticip = style === 'SYNCO' || (style === 'JUNGLE' && chance(0.3));
  for (let i = 0; i < len; i++) if (!steps[i].frz) { steps[i].on = 0; steps[i].rat = 1; steps[i].prob = 1; }
  order.forEach((pad, c) => {
    const base = c * span;
    for (const [o, l] of spanHits(style, span, gen.density)) {
      let i = base + o;
      if (anticip && o === 0 && c > 0 && chance(0.5)) i -= 1; // push the change a 16th early
      if (i < 0 || i >= len) continue;
      const s = steps[i];
      if (s.frz) continue;
      s.on = 1; s.ch = used[pad] ?? pad;
      s.len = Math.max(0.25, Math.min(16, l + (i < base + o ? 1 : 0)));
      s.vel = o === 0 ? 0.85 + R() * 0.15 : 0.6 + R() * 0.3;
      s.prob = o !== 0 && chance(gen.variation * 0.5) ? pick([0.5, 0.75]) : 1;
      s.rat = style === 'STABS' && chance(gen.variation * 0.15) ? 2 : 1;
    }
  });
  return true;
}

export function mutateChords(track) {
  const amt = track.gen.mutate;
  if (amt < 0.01) return false;
  let changed = false;
  const p = amt * 0.1;
  const used = (track.pads || []).map((x, i) => i);
  for (let i = 0; i < track.length; i++) {
    const s = track.steps[i];
    if (s.frz || !s.on || !chance(p)) continue;
    const r = R();
    if (r < 0.45) s.ch = pick(used.slice(0, Math.max(2, enumIndex(track.gen.pads, 11) + 2)));
    else if (r < 0.75) s.len = Math.max(0.25, Math.min(16, s.len * pick([0.5, 2, 0.75, 1.5])));
    else s.vel = Math.max(0.3, Math.min(1, s.vel + (R() - 0.5) * 0.4));
    changed = true;
  }
  return changed;
}

export { CHORD };
