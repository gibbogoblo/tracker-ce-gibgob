// RAZOR sample side: decoding, onset analysis, tempo / bar guess, slicing, slice roles, the built-in breaks
// (synthesised here, original patterns) and the sample store (IndexedDB).
export const MAX_SECONDS = 32;
export const SLICE_COUNTS = [4, 8, 16, 32, 48, 64];
export const BARS_OPTS = [0.5, 1, 2, 4, 8];
export const CHOP_MODES = ['GRID', 'HITS'];
export const defaultChop = () => ({ mode: 0, n: 2, sens: 0.5, bars: 1, bpm: 120, auto: 1 });

// ---------- analysis ----------
const HOP = 128;

// one-pole lowpass coefficient
const lpA = (hz, sr) => 1 - Math.exp((-2 * Math.PI * hz) / sr);

// Trim silence, cap the length, normalise. Returns { L, R, sr } (R === L for mono).
export function prepare(chans, sr, maxSec = MAX_SECONDS) {
  const L0 = chans[0], R0 = chans[1] || chans[0];
  const n0 = L0.length;
  let pk = 0;
  for (let i = 0; i < n0; i++) { const a = Math.max(Math.abs(L0[i]), Math.abs(R0[i])); if (a > pk) pk = a; }
  if (pk < 1e-5) return null;
  const thrS = pk * 0.003, thrE = pk * 0.001; // -50 dB / -60 dB
  let a = 0; while (a < n0 && Math.abs(L0[a]) < thrS && Math.abs(R0[a]) < thrS) a++;
  let b = n0; while (b > a && Math.abs(L0[b - 1]) < thrE && Math.abs(R0[b - 1]) < thrE) b--;
  // a loop's length is its tempo: only cut silence that is clearly not part of it
  a = a > sr * 0.25 ? Math.max(0, a - Math.round(sr * 0.002)) : 0;
  if (n0 - b < sr) b = n0;
  b = Math.min(n0, b, a + Math.round(maxSec * sr));
  const g = 0.9 / pk;
  const L = new Float32Array(b - a);
  for (let i = 0; i < L.length; i++) L[i] = L0[a + i] * g;
  let R = L;
  if (chans[1] && chans[1] !== chans[0]) {
    let same = true;
    R = new Float32Array(b - a);
    for (let i = 0; i < R.length; i++) { R[i] = R0[a + i] * g; if (same && Math.abs(R[i] - L[i]) > 1e-4) same = false; }
    if (same) R = L;
  }
  return { L, R, sr };
}

// Per-hop band energies: low (< 150 Hz), high (> 4 kHz), all.
function bands(L, R, sr) {
  const nh = Math.floor(L.length / HOP);
  const lo = new Float32Array(nh), hi = new Float32Array(nh), all = new Float32Array(nh);
  const al = lpA(150, sr), ah = lpA(4000, sr);
  let yl = 0, yh = 0;
  for (let h = 0; h < nh; h++) {
    let el = 0, eh = 0, ea = 0;
    for (let i = h * HOP, e = i + HOP; i < e; i++) {
      const x = (L[i] + R[i]) * 0.5;
      yl += (x - yl) * al; yh += (x - yh) * ah;
      const xh = x - yh;
      el += yl * yl; eh += xh * xh; ea += x * x;
    }
    lo[h] = el / HOP; hi[h] = eh / HOP; all[h] = ea / HOP;
  }
  return { lo, hi, all, nh };
}

// Onsets as sample positions, with a strength each. sens 0..1 (higher = more hits).
export function onsets(L, R, sr, sens = 0.5) {
  const { lo, hi, all, nh } = bands(L, R, sr);
  const db = (e) => 10 * Math.log10(e + 1e-10);
  const flux = new Float32Array(nh);
  for (let h = 1; h < nh; h++) {
    const d = (a) => Math.max(0, db(a[h]) - db(a[Math.max(0, h - 2)]));
    // weight by loudness so noise-floor wiggles do not count
    const loud = Math.min(1, Math.max(0, (db(all[h]) + 60) / 50));
    flux[h] = (d(lo) * 0.8 + d(hi) * 1.0 + d(all) * 1.2) * loud;
  }
  const minGap = Math.max(1, Math.round((0.045 * sr) / HOP));
  const win = Math.round((0.25 * sr) / HOP);
  const thrK = 2.6 - sens * 1.9;
  const out = [];
  let last = -1e9;
  for (let h = 2; h < nh - 1; h++) {
    if (flux[h] < flux[h - 1] || flux[h] < flux[h + 1]) continue;
    let m = 0, c = 0;
    for (let k = Math.max(0, h - win); k < Math.min(nh, h + win); k++) { m += flux[k]; c++; }
    m /= c;
    const thr = Math.max(3 + (1 - sens) * 6, m * thrK);
    if (flux[h] < thr) continue;
    if (h - last < minGap) { if (out.length && flux[h] > out[out.length - 1].f) { out[out.length - 1] = { h, f: flux[h] }; last = h; } continue; }
    out.push({ h, f: flux[h] }); last = h;
  }
  // back up to where the hit starts rising
  return out.map(({ h, f }) => {
    let k = h;
    while (k > 0 && all[k - 1] < all[k] * 0.92 && h - k < 8) k--;
    return { s: Math.max(0, k * HOP - Math.round(sr * 0.0015)), f };
  });
}

// Guess bars and tempo from the length and how well the hits sit on a 16th grid.
export function guessTempo(n, sr, ons) {
  const T = n / sr;
  let best = { bars: 1, bpm: 120, score: -1e9 };
  const fmax = ons.reduce((m, o) => Math.max(m, o.f), 1);
  for (const bars of BARS_OPTS) {
    const bpm = (bars * 4 * 60) / T;
    if (bpm < 60 || bpm > 210) continue;
    const g = T / (bars * 16);
    let s = 0, w = 0;
    for (const o of ons) {
      const x = o.s / sr / g;
      const dev = Math.abs(x - Math.round(x));
      const k = o.f / fmax;
      s += Math.exp(-((dev / 0.12) ** 2)) * k; w += k;
    }
    const fit = w ? s / w : 0;
    const prior = Math.exp(-((Math.log2(bpm / 135)) ** 2) / (2 * 0.45 * 0.45));
    const score = fit * 1.0 + prior * 0.55;
    if (score > best.score) best = { bars, bpm, score };
  }
  return best;
}

// Classify each slice by what is NEW at its start: band energies of the attack minus what was already
// ringing just before it (a kick's tail under a hat must not make the hat a kick), plus where it sits.
function classify(L, R, sr, slices) {
  const al = lpA(300, sr), ah = lpA(5000, sr), am = lpA(1000, sr);
  const pre = Math.round(0.012 * sr), atk = Math.round(0.03 * sr);
  const band = (a, e) => {
    let yl = 0, yh = 0, ym = 0, el = 0, eh = 0, em = 0, ea = 0;
    const warm = Math.max(0, a - Math.round(0.01 * sr));
    for (let i = warm; i < e; i++) {
      const x = (L[i] + R[i]) * 0.5;
      yl += (x - yl) * al; yh += (x - yh) * ah; ym += (x - ym) * am;
      if (i < a) continue;
      const xh = x - yh, xm = yh - ym; // high > 5 kHz, mid 1-5 kHz (snare noise)
      el += yl * yl; eh += xh * xh; em += xm * xm; ea += x * x;
    }
    const n = Math.max(1, e - a);
    return [el / n, em / n, eh / n, ea / n];
  };
  const feats = slices.map((sl) => {
    const A = band(sl.s, Math.min(L.length, sl.s + atk));
    const P = sl.s >= pre ? band(sl.s - pre, sl.s) : [0, 0, 0, 0];
    const d = A.map((v, k) => Math.max(0, v - P[k] * 0.95)); // minus what was already ringing
    const tot = d[0] + d[1] + d[2] + 1e-12;
    return { low: d[0] / tot, mid: d[1] / tot, high: d[2] / tot, e: Math.sqrt(d[3]), rms: Math.sqrt(A[3]) };
  });
  const maxE = feats.reduce((m, f) => Math.max(m, f.e), 1e-9);
  const maxR = feats.reduce((m, f) => Math.max(m, f.rms), 1e-9);
  slices.forEach((sl, i) => {
    const f = feats[i];
    const lv = f.e / maxE;
    sl.lv = Math.round((f.rms / maxR) * 1000) / 1000;
    const p16 = sl.pos % 16;
    const k = f.low * 2.5 - (f.mid + f.high) * 1.0 + lv * 0.3 + (p16 === 0 ? 0.2 : 0);
    const s = f.mid * 2.0 + f.low * 0.3 + lv * 0.8 + (p16 === 4 || p16 === 12 ? 0.25 : 0);
    const h = f.high * 2.5 - f.mid * 0.6 - lv * 1.0;
    let role = k >= s && k >= h ? 'K' : s >= h ? 'S' : 'H';
    if (role === 'H' && lv > 0.5) role = 'S'; // too loud for a hat: a bright snare
    if (role === 'S' && lv < (p16 === 4 || p16 === 12 ? 0.2 : 0.38)) role = 'G';
    if (lv < 0.06) role = sl.on ? 'H' : 'O';
    sl.role = role;
  });
}

// Chop. mode 0: n equal slices snapped to nearby hits; mode 1: a slice at every hit.
// Returns slices [{ s, e, pos, role, on, lv }] in sample frames; pos in 16ths of the loop.
export function chop(smp, chopSet) {
  const { L, R, sr } = smp;
  const n = L.length;
  const ons = onsets(L, R, sr, chopSet.sens);
  if (chopSet.auto) {
    const g = guessTempo(n, sr, ons);
    chopSet.bars = g.bars;
    chopSet.auto = 0;
    // a slice per 16th where that fits (8ths on long breaks)
    const want = Math.min(64, g.bars * 16);
    chopSet.n = SLICE_COUNTS.reduce((bi, v, i) => (Math.abs(v - want) < Math.abs(SLICE_COUNTS[bi] - want) ? i : bi), 0);
  }
  chopSet.bpm = Math.round(((chopSet.bars * 4 * 60) / (n / sr)) * 100) / 100;
  const g16 = n / (chopSet.bars * 16);
  const snapWin = Math.min(0.03 * sr, g16 * 0.3);
  const near = (x) => {
    let best = -1, bd = snapWin;
    for (const o of ons) { const d = Math.abs(o.s - x); if (d < bd) { bd = d; best = o.s; } }
    return best;
  };
  let starts = [];
  if (chopSet.mode === 0) {
    const k = SLICE_COUNTS[chopSet.n] || 16;
    for (let i = 0; i < k; i++) {
      const x = Math.round((i * n) / k);
      const o = i === 0 ? -1 : near(x);
      starts.push({ s: o >= 0 ? o : x, on: i === 0 || o >= 0 || ons.some((q) => Math.abs(q.s - x) < g16 * 0.5 && q.s >= x - 64) });
    }
  } else {
    starts = ons.slice(0, 64).map((o) => ({ s: o.s, on: true }));
    if (!starts.length || starts[0].s > sr * 0.01) starts.unshift({ s: 0, on: true });
  }
  starts.sort((a, b) => a.s - b.s);
  starts = starts.filter((x, i) => i === 0 || x.s - starts[i - 1].s > 64);
  const slices = starts.map((x, i) => ({
    s: x.s, e: i + 1 < starts.length ? starts[i + 1].s : n,
    pos: Math.round(x.s / g16), role: 'O', on: x.on, lv: 1,
  }));
  classify(L, R, sr, slices);
  return slices;
}

// waveform overview: min/max per column
export function peaks(L, cols) {
  const out = new Float32Array(cols * 2);
  const step = L.length / cols;
  for (let c = 0; c < cols; c++) {
    let mn = 0, mx = 0;
    const a = Math.floor(c * step), b = Math.min(L.length, Math.floor((c + 1) * step));
    for (let i = a; i < b; i += 2) { const v = L[i]; if (v < mn) mn = v; if (v > mx) mx = v; }
    out[c * 2] = mn; out[c * 2 + 1] = mx;
  }
  return out;
}

// ---------- built-in breaks (synthesised: original kit and original patterns) ----------
function rng(seed) {
  let s = seed >>> 0;
  return () => { s = (s + 0x6d2b79f5) >>> 0; let t = s; t = Math.imul(t ^ (t >>> 15), t | 1); t ^= t + Math.imul(t ^ (t >>> 7), t | 61); return ((t ^ (t >>> 14)) >>> 0) / 4294967296; };
}
// patterns: one char per 16th. K kick, k soft kick, S snare, g ghost, h hat, o open hat, r ride, c crash
export const BUILTIN = [
  { name: 'Brickwork', bpm: 168, swing: 0.04, kit: 0, bars: [
    'K.K.S..g.gK.S..g', 'K.K.S..g.gKgS.gS'], hats: 'h.h.h.h.h.h.h.h.' },
  { name: 'Lazy Sunday', bpm: 98, swing: 0.16, kit: 1, bars: [
    'K..gS.g.KK.gS..g', 'K..gS.g..gK.S.gS'], hats: 'hhohhhhhhhohhhhh' },
  { name: 'Steam Press', bpm: 132, swing: 0.06, kit: 2, bars: [
    'K.KgS.gKg.KKS.g.', 'K.KgS.gKg.K.SgSS'], hats: 'r.r.r.r.r.r.r.r.' },
  { name: 'Halfstep Dust', bpm: 86, swing: 0.1, kit: 1, bars: [
    'K.g...K.S..g..g.', 'K.g..gK.S..g.KgS'], hats: 'h.hhh.h.h.hhh.ho' },
  { name: 'Rattle Can', bpm: 112, swing: 0.08, kit: 0, bars: [
    'K.gKS.gg.KK.Sg.g', 'K.gKSg.gK.KgS.SS'], hats: 'hhhhhhhhhhhhhhhh' },
  { name: 'Ninefold', bpm: 174, swing: 0, kit: 2, bars: [
    'K.....K.S.....g.', '..K...K.S..g..K.'], hats: 'h.h.h.h.h.h.h.hh' },
];
const KITS = [ // kick pitch, snare tone, snare noise colour, room size, drive
  { kick: 58, kd: 0.28, sn: 196, sc: 0.55, room: 0.22, drive: 1.6, hat: 9000 },
  { kick: 52, kd: 0.36, sn: 176, sc: 0.4, room: 0.32, drive: 1.3, hat: 7000 },
  { kick: 62, kd: 0.22, sn: 220, sc: 0.7, room: 0.15, drive: 2.2, hat: 10500 },
];
export function synthBreak(idx, sr = 44100) {
  const b = BUILTIN[idx] || BUILTIN[0];
  const kit = KITS[b.kit];
  const rnd = rng(1000 + idx * 77);
  const step = (60 / b.bpm / 4) * sr;
  const nb = b.bars.length;
  const n = Math.round(step * 16 * nb);
  const L = new Float32Array(n), R = new Float32Array(n);
  const add = (buf, at, fn, len) => { for (let i = 0; i < len && at + i < n; i++) buf[at + i] += fn(i / sr, i); };
  const kick = (at, v) => {
    let ph = 0;
    add(L, at, (t, i) => {
      const f = kit.kick + 110 * Math.exp(-t * 38) + 30 * Math.exp(-t * 9);
      ph += f / sr;
      const body = Math.sin(2 * Math.PI * ph) * Math.exp(-t / kit.kd) * 1.1;
      const click = i < 90 ? (rnd() * 2 - 1) * 0.5 * (1 - i / 90) : 0;
      return (body + click) * v;
    }, Math.round(sr * 0.6));
  };
  const snare = (at, v) => {
    let ph = 0, y = 0, z = 0;
    const a = lpA(5000 + kit.sc * 5000, sr), hp = lpA(600, sr);
    add(L, at, (t) => {
      ph += (kit.sn * (1 + 0.5 * Math.exp(-t * 60))) / sr;
      const tone = (Math.sin(2 * Math.PI * ph) + 0.4 * Math.sin(2 * Math.PI * ph * 1.53)) * Math.exp(-t * 28) * 0.7;
      const w = rnd() * 2 - 1;
      y += (w - y) * a; z += (y - z) * hp;
      const nz = (y - z) * Math.exp(-t * (14 - kit.sc * 5)) * 1.4;
      return (tone + nz) * v;
    }, Math.round(sr * 0.45));
  };
  const hat = (at, v, open) => {
    let y = 0;
    const a = lpA(kit.hat, sr);
    const ph = [0, 0, 0, 0, 0, 0], fr = [317, 421, 563, 719, 877, 1033].map((f) => f * 3.1);
    add(L, at, (t) => {
      let m = 0;
      for (let k = 0; k < 6; k++) { ph[k] += fr[k] / sr; m += (ph[k] % 1) < 0.5 ? 1 : -1; }
      const x = m / 6 * 0.5 + (rnd() * 2 - 1) * 0.6;
      y += (x - y) * a;
      return (x - y) * Math.exp(-t * (open ? 7 : 42)) * v * 0.7;
    }, Math.round(sr * (open ? 0.5 : 0.12)));
  };
  const ride = (at, v) => {
    const ph = new Float64Array(8), fr = [523, 811, 1157, 1513, 2311, 2793, 3301, 4127];
    add(L, at, (t) => {
      let m = 0;
      for (let k = 0; k < 8; k++) { ph[k] += fr[k] / sr; m += Math.sin(2 * Math.PI * ph[k]) * (1 - k * 0.08); }
      return m * 0.09 * (Math.exp(-t * 3) + 0.6 * Math.exp(-t * 30)) * v + (rnd() * 2 - 1) * 0.08 * Math.exp(-t * 60) * v;
    }, Math.round(sr * 0.9));
  };
  for (let bar = 0; bar < nb; bar++) {
    const pat = b.bars[bar];
    for (let j = 0; j < 16; j++) {
      const sw = j & 1 ? b.swing * step : 0;
      const at = Math.round((bar * 16 + j) * step + sw + (rnd() - 0.5) * sr * 0.003);
      const hv = 0.85 + rnd() * 0.15;
      switch (pat[j]) {
        case 'K': kick(at, hv); break;
        case 'k': kick(at, 0.6 * hv); break;
        case 'S': snare(at, hv); break;
        case 'g': snare(at, 0.32 + rnd() * 0.12); break;
      }
      const hc = b.hats[j];
      if (hc === 'h') hat(at, (j % 4 === 0 ? 0.55 : j % 2 === 0 ? 0.42 : 0.3) * hv, false);
      else if (hc === 'o') hat(at, 0.45 * hv, true);
      else if (hc === 'r') ride(at, (j % 4 === 0 ? 0.8 : 0.55) * hv);
    }
  }
  // room: short stereo early reflections + soft saturation
  const taps = [[0.011, 0.5, 0.42], [0.017, 0.36, 0.5], [0.023, 0.45, 0.3], [0.031, 0.25, 0.33], [0.043, 0.2, 0.18]];
  const dry = L.slice();
  for (const [d, gl, gr] of taps) {
    const k = Math.round(d * sr * (0.7 + kit.room * 1.5));
    for (let i = k; i < n; i++) { const w = dry[i - k] * kit.room; L[i] += w * gl; R[i] += w * gr; }
  }
  let pk = 0;
  for (let i = 0; i < n; i++) {
    R[i] += dry[i];
    L[i] = Math.tanh(L[i] * kit.drive) / Math.tanh(kit.drive);
    R[i] = Math.tanh(R[i] * kit.drive) / Math.tanh(kit.drive);
    pk = Math.max(pk, Math.abs(L[i]), Math.abs(R[i]));
  }
  const g = 0.9 / pk;
  for (let i = 0; i < n; i++) { L[i] *= g; R[i] *= g; }
  return { L, R, sr, bars: nb, bpm: b.bpm };
}

// ---------- sample store ----------
const DB = 'fizzbox-samples', STORE = 's';
let dbp = null;
function db() {
  if (!dbp) {
    dbp = new Promise((res, rej) => {
      const r = indexedDB.open(DB, 1);
      r.onupgradeneeded = () => r.result.createObjectStore(STORE);
      r.onsuccess = () => res(r.result);
      r.onerror = () => rej(r.error);
    });
  }
  return dbp;
}
export async function storeSample(id, smp) {
  const d = await db();
  return new Promise((res, rej) => {
    const tx = d.transaction(STORE, 'readwrite');
    tx.objectStore(STORE).put({ L: smp.L, R: smp.R === smp.L ? null : smp.R, sr: smp.sr, name: smp.name }, id);
    tx.oncomplete = () => res(true);
    tx.onerror = () => rej(tx.error);
  });
}
export async function loadSample(id) {
  const d = await db();
  return new Promise((res) => {
    const tx = d.transaction(STORE, 'readonly');
    const r = tx.objectStore(STORE).get(id);
    r.onsuccess = () => { const v = r.result; res(v ? { L: v.L, R: v.R || v.L, sr: v.sr, name: v.name } : null); };
    r.onerror = () => res(null);
  });
}
