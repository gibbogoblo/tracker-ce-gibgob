// TAFFY sample side: pitch analysis (for autotune and pitch-synchronous stretching) and the built-in vocals.
// The built-in vocals are sung right here by a small formant synthesiser: original phrases, not recordings.
export const MAX_VOX_SECONDS = 60;

// ---------- pitch analysis (YIN on a ~11 kHz copy) ----------
// Returns { f0: Float32Array (Hz, 0 = unvoiced) per hop, hop (source frames) }. Works in slices so the UI stays live.
export async function analysePitch(smp, yieldEvery = 300) {
  const { L, R, sr } = smp;
  const D = Math.max(1, Math.round(sr / 11025));
  const srd = sr / D;
  const n = Math.floor(L.length / D);
  const x = new Float32Array(n);
  // decimate with a little lowpass (box filter of D, then a one-pole)
  let y = 0;
  const a = 1 - Math.exp((-2 * Math.PI * 1800) / srd);
  for (let i = 0; i < n; i++) {
    let s = 0;
    for (let k = 0; k < D; k++) { const j = i * D + k; s += R === L ? L[j] : (L[j] + R[j]) * 0.5; }
    y += (s / D - y) * a;
    x[i] = y;
  }
  const HOP = 128, W = 384;
  const tMin = Math.max(2, Math.floor(srd / 1100)), tMax = Math.min(W - 1, Math.ceil(srd / 65));
  const frames = Math.max(0, Math.floor((n - W - tMax) / HOP) + 1);
  const f0 = new Float32Array(Math.ceil(L.length / (HOP * D)) + 1);
  const d = new Float32Array(tMax + 2);
  // loudness gate: relative to the loudest frame
  let pk = 0;
  for (let i = 0; i < n; i++) { const v = Math.abs(x[i]); if (v > pk) pk = v; }
  const gate = pk * pk * 0.0006;
  for (let fr = 0; fr < frames; fr++) {
    const o = fr * HOP;
    let en = 0;
    for (let j = 0; j < W; j += 2) en += x[o + j] * x[o + j];
    en /= W / 2;
    if (en < gate) { f0[fr] = 0; continue; }
    d[0] = 1;
    let run = 0, best = -1;
    for (let t = 1; t <= tMax; t++) {
      let s = 0;
      for (let j = 0; j < W; j++) { const e = x[o + j] - x[o + j + t]; s += e * e; }
      run += s;
      d[t] = run > 0 ? (s * t) / run : 1;
      if (t > tMin && best < 0 && d[t - 1] < 0.15 && d[t] >= d[t - 1]) best = t - 1;
    }
    if (best < 0) { // no dip under the threshold: take the global minimum if it is clear enough
      let mv = 1;
      for (let t = tMin; t <= tMax; t++) if (d[t] < mv) { mv = d[t]; best = t; }
      if (mv > 0.3) { f0[fr] = 0; continue; }
    }
    // parabolic refinement
    const a0 = d[best - 1], a1 = d[best], a2 = d[best + 1];
    const den = a0 - 2 * a1 + a2;
    const tau = best + (den !== 0 ? (0.5 * (a0 - a2)) / den : 0);
    f0[fr] = srd / tau;
    if (yieldEvery && fr % yieldEvery === yieldEvery - 1) await new Promise((r) => setTimeout(r, 0));
  }
  // median of 3 against single-frame octave slips
  const out = new Float32Array(f0.length);
  for (let i = 0; i < f0.length; i++) {
    const p = f0[Math.max(0, i - 1)], c = f0[i], q = f0[Math.min(f0.length - 1, i + 1)];
    out[i] = c && p && q ? Math.max(Math.min(p, c), Math.min(Math.max(p, c), q)) : c;
  }
  // a voiced frame alone in silence is noise
  for (let i = 1; i < out.length - 1; i++) if (out[i] && !out[i - 1] && !out[i + 1]) out[i] = 0;
  return { f0: out, hop: HOP * D };
}

// ---------- built-in vocals ----------
const VOWELS = { // formants (Hz) and their levels
  a: [[800, 1150, 2900, 3900], [1, 0.5, 0.25, 0.1]],
  e: [[400, 2000, 2700, 3700], [1, 0.32, 0.2, 0.08]],
  i: [[300, 2350, 3000, 3900], [1, 0.18, 0.18, 0.08]],
  o: [[450, 800, 2830, 3800], [1, 0.45, 0.08, 0.05]],
  u: [[325, 700, 2530, 3500], [1, 0.25, 0.05, 0.03]],
  m: [[250, 1100, 2400, 3500], [1, 0.05, 0.02, 0.01]],
};
const BW = [80, 90, 120, 160];
function rng(seed) { let s = seed >>> 0; return () => { s = (s * 1664525 + 1013904223) >>> 0; return s / 4294967296; }; }

// notes: [startBeat, beats, midi, vowels, consonant, cents off]
export const VOX = [
  { name: 'Soul Phrase', bpm: 92, beats: 16, base: 0, notes: [
    [0, 1.5, 69, 'oa', 'h', 18], [1.5, 0.5, 72, 'a', '', -30], [2, 1, 71, 'ae', '', 25], [3, 1, 69, 'e', '', -15],
    [4, 2.5, 67, 'oo', '', 35], [6.5, 1.5, 64, 'ou', 'n', -20],
    [8, 1, 69, 'ai', 'h', 28], [9, 1, 72, 'i', '', -22], [10, 2, 74, 'ia', '', 30], [12, 3.5, 72, 'aoo', 'l', -25] ] },
  { name: 'Choir Aah', bpm: 80, beats: 16, base: 0, notes: [
    [0, 4, 57, 'a', '', 8], [4, 4, 60, 'ao', '', -10], [8, 4, 64, 'oa', '', 12], [12, 4, 62, 'au', 'm', -8] ] },
  { name: 'Hey Chant', bpm: 128, beats: 8, base: 0, notes: [
    [0, 0.5, 62, 'e', 'h', 0], [1, 0.5, 62, 'e', 'h', 10], [1.75, 0.25, 65, 'a', 'y', -10], [2, 1, 64, 'ea', 'y', 15],
    [4, 0.5, 62, 'e', 'h', -5], [5, 0.5, 67, 'o', 'h', 12], [6, 0.75, 65, 'ai', 't', -12], [7, 0.75, 62, 'u', 'h', 0] ] },
  { name: 'Low Hum', bpm: 70, beats: 8, base: 0, notes: [
    [0, 2, 45, 'm', '', 5], [2, 2, 48, 'mu', '', -12], [4, 3, 43, 'mo', '', 10], [7, 1, 45, 'm', '', 0] ] },
];

function bp(f, bw, sr) { // RBJ band-pass, 0 dB peak
  const w = (2 * Math.PI * f) / sr, q = f / bw, al = Math.sin(w) / (2 * q), a0 = 1 + al;
  return [al / a0, 0, -al / a0, (-2 * Math.cos(w)) / a0, (1 - al) / a0];
}

export function synthVox(idx, sr = 44100) {
  const v = VOX[idx] || VOX[0];
  const rnd = rng(77 + idx * 131);
  const spb = 60 / v.bpm;
  const n = Math.round(v.beats * spb * sr) + Math.round(sr * 0.3);
  const L = new Float32Array(n);
  const st = [new Float64Array(4), new Float64Array(4)];
  const z = Array.from({ length: 4 }, () => [0, 0, 0, 0]);
  let ph = 0, tilt = 0, curM = v.notes[0][2], cf = [...VOWELS.a[0]], cl = [...VOWELS.a[1]], coef = [];
  for (const [b0, beats, midi, vow, cons, cents] of v.notes) {
    const a = Math.round(b0 * spb * sr), len = Math.round(beats * spb * sr * 0.94);
    const target = midi + cents / 100;
    const conLen = cons ? Math.round(sr * (cons === 'h' ? 0.06 : cons === 's' || cons === 't' ? 0.05 : 0.04)) : 0;
    for (let i = 0; i < len + Math.round(sr * 0.08) && a + i < n; i++) {
      const t = i / sr;
      const rel = i >= len ? Math.max(0, 1 - (i - len) / (sr * 0.08)) : 1;
      const atk = Math.min(1, i / (sr * 0.035));
      // pitch: glide in, then vibrato that grows
      curM += (target - curM) * 0.0025;
      const vib = Math.min(1, Math.max(0, (t - 0.18) / 0.4)) * 0.32 * Math.sin(2 * Math.PI * 5.4 * t);
      const f = 440 * Math.pow(2, (curM + vib + (rnd() - 0.5) * 0.02 - 69) / 12);
      // vowel path through the note
      const k = Math.min(vow.length - 1, Math.floor((i / Math.max(1, len)) * vow.length));
      const kk = Math.min(vow.length - 1, k + 1), fr = ((i / Math.max(1, len)) * vow.length) % 1;
      const A = VOWELS[vow[k]], B = VOWELS[vow[kk]];
      const mixv = kk === k ? 0 : Math.max(0, fr - 0.5) * 2;
      if ((i & 31) === 0) {
        coef = [];
        for (let q = 0; q < 4; q++) {
          cf[q] += (A[0][q] + (B[0][q] - A[0][q]) * mixv - cf[q]) * 0.35;
          cl[q] += (A[1][q] + (B[1][q] - A[1][q]) * mixv - cl[q]) * 0.35;
          coef.push(bp(cf[q], BW[q] * (1 + q * 0.15), sr));
        }
      }
      // glottal pulse: a falling ramp, softened (spectral tilt), plus breath
      ph += f / sr;
      if (ph >= 1) ph -= 1;
      const g = ph < 0.6 ? Math.sin((Math.PI * ph) / 0.6) ** 2 : 0;
      tilt += (g - tilt) * 0.35;
      let src = (tilt - 0.3) * 1.6 + (rnd() * 2 - 1) * 0.03;
      let amp = atk * rel;
      // consonant at the start: noise through a fixed colour
      if (i < conLen) {
        const c = 1 - i / conLen;
        const nz = (rnd() * 2 - 1);
        if (cons === 'h') { src = src * (1 - c) + nz * 0.6 * c; }
        else if (cons === 's' || cons === 't') { src = src * (1 - c) + nz * 1.2 * c * (cons === 't' && i > conLen * 0.3 ? 0.3 : 1); }
        else src *= 0.4 + 0.6 * (1 - c); // y, n, l, m: a softer onset
      }
      let out = 0;
      for (let q = 0; q < 4; q++) {
        const [b0c, , b2c, a1c, a2c] = coef[q], s = z[q];
        const y = b0c * src + b2c * s[1] - a1c * s[2] - a2c * s[3];
        s[1] = s[0]; s[0] = src; s[3] = s[2]; s[2] = y;
        out += y * cl[q];
      }
      L[a + i] += out * amp * 2.2;
    }
  }
  void st;
  // a touch of room so it is not bone dry
  const R = new Float32Array(n);
  const taps = [[0.013, 0.22], [0.021, 0.16], [0.034, 0.12], [0.047, 0.08]];
  for (let i = 0; i < n; i++) R[i] = L[i];
  for (const [d, gn] of taps) {
    const k = Math.round(d * sr);
    for (let i = n - 1; i >= k; i--) { L[i] += R[i - k] * gn; }
    for (let i = n - 1; i >= k + 7; i--) { R[i] += L[i - k - 7] * gn * 0.8; }
  }
  let pk = 0;
  for (let i = 0; i < n; i++) pk = Math.max(pk, Math.abs(L[i]), Math.abs(R[i]));
  const gn = 0.89 / (pk || 1);
  for (let i = 0; i < n; i++) { L[i] *= gn; R[i] *= gn; }
  return { L, R, sr, bpm: v.bpm, beats: v.beats };
}
