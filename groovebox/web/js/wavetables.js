// Wavetables for the CANOPY chord synth. 8 tables x 8 frames; MORPH slides smoothly between neighbouring
// frames. Each frame is built from its harmonic spectrum and stored band-limited at 10 levels (512, 256 ..
// 1 harmonics) so a voice can pick the level that stays below Nyquist for its pitch.
export const WT_SIZE = 2048;
export const WT_FRAMES = 8;
export const WT_LEVELS = 10;
const MAXH = 512;
const N = WT_SIZE;

// in-place iterative radix-2 complex FFT (sign -1 forward, +1 inverse, unscaled)
function fft(re, im, sign) {
  const n = re.length;
  for (let i = 1, j = 0; i < n; i++) {
    let bit = n >> 1;
    for (; j & bit; bit >>= 1) j ^= bit;
    j ^= bit;
    if (i < j) { let t = re[i]; re[i] = re[j]; re[j] = t; t = im[i]; im[i] = im[j]; im[j] = t; }
  }
  for (let len = 2; len <= n; len <<= 1) {
    const ang = (sign * 2 * Math.PI) / len;
    const wr = Math.cos(ang), wi = Math.sin(ang);
    for (let i = 0; i < n; i += len) {
      let cr = 1, ci = 0;
      for (let k = 0; k < len / 2; k++) {
        const a = i + k, b = a + len / 2;
        const xr = re[b] * cr - im[b] * ci, xi = re[b] * ci + im[b] * cr;
        re[b] = re[a] - xr; im[b] = im[a] - xi;
        re[a] += xr; im[a] += xi;
        const t = cr * wr - ci * wi; ci = cr * wi + ci * wr; cr = t;
      }
    }
  }
}

// a frame as harmonic sine amplitudes (index = harmonic number)
const harm = (f) => { const a = new Float64Array(MAXH + 1); for (let h = 1; h <= MAXH; h++) a[h] = f(h); return a; };
const saw = (h) => 1 / h;
const odd = (h) => (h & 1 ? 1 : 0);
const tri = (h) => (h & 1 ? ((((h - 1) / 2) & 1) ? -1 : 1) / (h * h) : 0);
const pulse = (w) => (h) => ({ cos: (2 / (h * Math.PI)) * Math.sin(h * Math.PI * w) });

const VOWELS = [ // F1, F2, F3 (Hz): u o ah a ae e i er
  [325, 700, 2530], [450, 800, 2830], [600, 1000, 2400], [800, 1150, 2800],
  [660, 1700, 2400], [400, 2000, 2550], [300, 2300, 3000], [490, 1350, 1690],
];
const DRAWBARS = [ // levels 0..8 on harmonics 1 2 3 4 5 6 8
  [8, 0, 0, 0, 0, 0, 0], [8, 8, 0, 0, 0, 0, 0], [8, 8, 8, 0, 0, 0, 0], [8, 6, 8, 6, 0, 0, 0],
  [8, 8, 8, 8, 4, 0, 0], [8, 8, 8, 8, 8, 6, 4], [6, 8, 8, 8, 8, 8, 8], [8, 4, 8, 2, 6, 3, 8],
];
const DB_H = [1, 2, 3, 4, 5, 6, 8];
const GLASS_H = [1, 2, 4, 7, 11, 16, 22, 29, 37, 46];

// frame k of table t: { sin: Float64Array } or { wave: (phase 0..1) => sample }
function spec(t, k) {
  switch (t) {
    case 0: { // ANALOG: sine, triangle, tri/saw, saw, saw/square, square, pulse 25 %, pulse 12 %
      if (k === 0) return { sin: harm((h) => (h === 1 ? 1 : 0)) };
      if (k === 1) return { sin: harm(tri) };
      if (k === 2) return { sin: harm((h) => 0.5 * tri(h) * 8 / (Math.PI * Math.PI) + 0.5 * saw(h)) };
      if (k === 3) return { sin: harm(saw) };
      if (k === 4) return { sin: harm((h) => 0.5 * saw(h) + 0.5 * odd(h) / h) };
      if (k === 5) return { sin: harm((h) => odd(h) / h) };
      return { cos: harm((h) => pulse(k === 6 ? 0.25 : 0.125)(h).cos) };
    }
    case 1: // PWM: 50 % down to 6 %
      return { cos: harm((h) => pulse(0.5 - k * 0.0625)(h).cos) };
    case 2: { // VOCAL: a saw through three formants (as if sung around 130 Hz)
      const [f1, f2, f3] = VOWELS[k];
      const f0 = 130, bw = 0.75;
      return {
        sin: harm((h) => {
          const x = h * f0;
          const g = Math.exp(-(((x - f1) / (bw * 110)) ** 2)) + 0.7 * Math.exp(-(((x - f2) / (bw * 150)) ** 2)) + 0.35 * Math.exp(-(((x - f3) / (bw * 220)) ** 2));
          return (0.04 + g) / Math.sqrt(h);
        }),
      };
    }
    case 3: { // GLASS: sparse bell-like partials that brighten frame by frame
      const a = new Float64Array(MAXH + 1);
      GLASS_H.forEach((h, j) => { a[h] = Math.pow(0.75 - 0.05 * (7 - k), j) * (j & 1 ? -1 : 1); });
      a[1] = 1;
      return { sin: a };
    }
    case 4: { // ORGAN: drawbar registrations
      const a = new Float64Array(MAXH + 1);
      DB_H.forEach((h, j) => { a[h] += DRAWBARS[k][j] / 8; });
      return { sin: a };
    }
    case 5: { // STRINGS: a saw opening from dark to bright, evens a touch softer
      const c = [2, 3.5, 6, 10, 16, 28, 55, 140][k];
      return { sin: harm((h) => (saw(h) * Math.exp(-h / c)) * (h & 1 ? 1 : 0.8)) };
    }
    case 6: { // SYNC: a hard-synced saw, the slave climbing from 1x to 6x
      const r = 1 + k * (5 / 7);
      return { wave: (p) => 2 * ((p * r) % 1) - 1 };
    }
    default: { // FOLD: a sine folded harder and harder
      const g = 1 + k * 1.3;
      return { wave: (p) => Math.sin(g * Math.sin(2 * Math.PI * p) * Math.PI * 0.5) };
    }
  }
}

function frameSpectrum(s) {
  const re = new Float64Array(N), im = new Float64Array(N);
  if (s.wave) {
    for (let i = 0; i < N; i++) re[i] = s.wave(i / N);
    fft(re, im, -1);
    re[0] = 0; im[0] = 0; // no DC
    return { re, im };
  }
  // x[n] = sum a_h sin(2 pi h n / N) + c_h cos(...)  ->  X[h] = N/2 (c_h - i a_h)
  for (let h = 1; h <= MAXH; h++) {
    const a = s.sin ? s.sin[h] : 0, c = s.cos ? s.cos[h] : 0;
    re[h] = (N / 2) * c; im[h] = -(N / 2) * a;
    re[N - h] = re[h]; im[N - h] = -im[h];
  }
  return { re, im };
}

export function buildWavetables() {
  const tables = [];
  const re = new Float64Array(N), im = new Float64Array(N);
  for (let t = 0; t < 8; t++) {
    const lv = Array.from({ length: WT_LEVELS }, () => new Float32Array(WT_FRAMES * (N + 1)));
    for (let k = 0; k < WT_FRAMES; k++) {
      const S = frameSpectrum(spec(t, k));
      let gain = 0;
      for (let l = 0; l < WT_LEVELS; l++) {
        const hmax = MAXH >> l;
        re.fill(0); im.fill(0);
        for (let h = 1; h <= hmax; h++) {
          re[h] = S.re[h]; im[h] = S.im[h];
          re[N - h] = S.re[N - h]; im[N - h] = S.im[N - h];
        }
        fft(re, im, 1);
        if (l === 0) {
          // equal loudness across frames: RMS 0.35, peak at most 1
          let rms = 0, pk = 0;
          for (let i = 0; i < N; i++) { const x = re[i] / N; rms += x * x; pk = Math.max(pk, Math.abs(x)); }
          rms = Math.sqrt(rms / N);
          gain = rms > 0 ? 0.35 / rms : 0;
          if (pk * gain > 1) gain = 1 / pk;
          gain /= N;
        }
        const out = lv[l];
        const o = k * (N + 1);
        for (let i = 0; i < N; i++) out[o + i] = re[i] * gain;
        out[o + N] = out[o];
      }
    }
    tables.push(lv);
  }
  return tables;
}

// the level whose harmonics stay below Nyquist for a fundamental of `hz`
export function wtLevel(hz, fs) {
  const maxH = (0.5 * fs) / Math.max(hz, 1);
  if (maxH >= MAXH) return 0;
  const l = Math.ceil(Math.log2(MAXH / maxH));
  return l < 0 ? 0 : l >= WT_LEVELS ? WT_LEVELS - 1 : l;
}
