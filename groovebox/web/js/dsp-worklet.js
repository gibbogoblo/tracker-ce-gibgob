// Audio thread: sample-accurate sequencer, drum / FM / break / chord / stretch / bass voices, LFOs, master FX, punch-in FX.
// Runs as an AudioWorkletProcessor (ES module).
import {
  DRUM, FM, BREAK, CHORD, STRETCH, BASS, NTRACKS, SCALE_IVS, ST_BEATS,
  ST_ALGO, ST_BARS_P, ST_START, ST_END, ST_FROM, ST_PITCH, ST_FINE, ST_GRAIN, ST_TEXT, ST_SKEW, ST_BEAT, ST_REV, ST_TUNE, ST_SPEED,
  ST_SRC, ST_ATK, ST_REL, ST_TONE, ST_DRIVE, ST_FORM, ST_GLIDE, ST_KEY, ST_SCALE, NP_MAX, PARAMS, DRUM_RATIOS, FM_RATIOS, SPEEDS, DELAY_TIMES, MASTER_DEFAULTS,
  expMap, enumIndex, P_VOL, P_PAN, P_DLY, P_REV, LFO_RATES, LFO_DESTS, LFO_BASE,
  STUTTER_LEN, ROLL_LEN, SYNC_RATE, REV_LEN, SLOW_RATE, PUMP_RATE, BRAKE_LEN,
  BRK_PITCH, BRK_REV, BRK_BEND, BRK_COMB, BRK_CTUNE, BRK_BITS, BRK_FIT, CH_FEEL, strumMs,
} from './params.js';
import { buildWavetables, wtLevel, WT_SIZE, WT_FRAMES } from './wavetables.js';

// ---------- tables & helpers ----------
const TS = 4096;
const SIN = new Float32Array(TS + 1);
for (let i = 0; i <= TS; i++) SIN[i] = Math.sin((2 * Math.PI * i) / TS);

// sine of phase in cycles (any real value)
function sinc(p) {
  p -= Math.floor(p);
  const x = p * TS;
  const i = x | 0;
  const a = SIN[i];
  return a + (SIN[i + 1] - a) * (x - i);
}

function tanh(x) {
  if (x > 3) return 1;
  if (x < -3) return -1;
  const x2 = x * x;
  return (x * (27 + x2)) / (27 + 9 * x2);
}

let seed = 0x12345678;
function noise() {
  seed ^= seed << 13;
  seed ^= seed >>> 17;
  seed ^= seed << 5;
  return (seed | 0) * 4.656612873077393e-10; // -1..1
}

function polyblep(t, dt) {
  if (dt <= 0) return 0;
  if (t < dt) {
    t /= dt;
    return t + t - t * t - 1;
  }
  if (t > 1 - dt) {
    t = (t - 1) / dt;
    return t * t + t + t + 1;
  }
  return 0;
}

// Topology-preserving state-variable filter
class SVF {
  constructor() {
    this.ic1 = 0; this.ic2 = 0; this.a1 = 1; this.a2 = 0; this.a3 = 0; this.k = 2; this.mode = 0;
  }
  set(fc, res, fs, mode) {
    const f = Math.min(Math.max(fc, 10), fs * 0.45);
    const g = Math.tan((Math.PI * f) / fs);
    const k = 2 - 2 * Math.min(res, 0.985);
    this.k = k;
    this.a1 = 1 / (1 + g * (g + k));
    this.a2 = g * this.a1;
    this.a3 = g * this.a2;
    this.mode = mode;
  }
  reset() { this.ic1 = 0; this.ic2 = 0; }
  run(x) {
    const v3 = x - this.ic2;
    const v1 = this.a1 * this.ic1 + this.a2 * v3;
    const v2 = this.ic2 + this.a2 * this.ic1 + this.a3 * v3;
    this.ic1 = 2 * v1 - this.ic1;
    this.ic2 = 2 * v2 - this.ic2;
    if (this.mode === 0) return v2;
    if (this.mode === 1) return v1;
    return x - this.k * v1 - v2;
  }
}

const METAL_RATIOS = [1, 1.3317, 1.474, 1.6737, 1.9298, 2.5601];
const DRUM_GAIN = 0.62;
const FM_GAIN = 0.4;
const D = PARAMS[DRUM];
const F = PARAMS[FM];

// ---------- drum voice ----------
class DrumVoice {
  constructor(fs) {
    this.fs = fs; this.inv = 1 / fs;
    this.active = false;
    this.flt = new SVF(); this.nflt = new SVF();
    this.mph = new Float32Array(6);
    this.phase = 0; this.mphase = 0;
    this.fade = 1; this.fadeStep = 0;
    this.hold = 0; this.holdCnt = 0;
  }
  trigger(p, vel) {
    const fs = this.fs;
    this.active = true;
    this.fade = 1; this.fadeStep = 0;
    this.wave = enumIndex(p[1], 6);
    this.base = D[0].map(p[0]);
    this.pk = Math.LN2 * D[2].map(p[2]);
    this.pEnv = 1;
    this.pCoef = Math.exp(-5 / (D[3].map(p[3]) * fs));
    this.fmIdx = D[4].map(p[4]) / (2 * Math.PI);
    this.fmRat = DRUM_RATIOS[enumIndex(p[5], 16)];
    this.fmEnv = 1;
    this.fmCoef = Math.exp(-5 / (D[6].map(p[6]) * fs));
    this.click = p[7] * 1.2;
    this.clickEnv = this.click > 0 ? 1 : 0;
    this.clickCoef = Math.exp(-1 / (0.0012 * fs));
    const nz = p[8];
    this.oscG = 1 - nz * 0.85;
    this.noiseG = nz * 1.6;
    this.nflt.set(D[9].map(p[9]), 0.25, fs, 1);
    this.nflt.reset();
    const ndec = D[10].map(p[10]);
    this.nCoef = Math.exp(-6.9 / (ndec * fs));
    // clap: noise re-triggers several times before the main decay
    if (p[11] >= 0.02 && nz > 0) {
      this.clapLeft = Math.ceil(p[11] * 3);
      this.clapSpace = Math.max(1, Math.round((0.006 + p[11] * 0.012) * fs));
      this.clapCnt = this.clapSpace;
      this.burstCoef = Math.exp(-6.9 / (this.clapSpace * 1.1));
      this.nEnv = 1;
      this.curNCoef = this.burstCoef;
    } else {
      this.clapLeft = 0;
      this.nEnv = nz > 0 ? 1 : 0;
      this.curNCoef = this.nCoef;
    }
    this.atkN = Math.max(1, Math.round(D[12].map(p[12]) * fs));
    const dec = D[13].map(p[13]);
    this.linStep = 1 / (dec * fs);
    this.expCoef = Math.exp(-6.9 / (dec * fs));
    this.curve = p[14];
    this.t = 0;
    this.lin = 1; this.ex = 1;
    this.drive = p[15];
    this.dg = 1 + p[15] * p[15] * 24;
    this.dnorm = 1 / tanh(this.dg);
    this.flt.set(D[17].map(p[17]), D[18].map(p[18]), fs, enumIndex(p[16], 3));
    this.fltOn = !(this.flt.mode === 0 && p[17] > 0.985 && p[18] < 0.05);
    if (!this.fltOn) this.flt.reset();
    this.crush = p[19];
    this.crushStep = 1 + p[19] * p[19] * 40;
    this.crushQ = p[19] > 0.01 ? Math.pow(2, 15 - p[19] * 11) : 0;
    const g = D[P_VOL].map(p[P_VOL]) * DRUM_GAIN * (0.2 + 0.8 * vel);
    const pan = D[P_PAN].map(p[P_PAN]);
    const a = ((pan + 1) * Math.PI) / 4;
    this.gl = Math.cos(a) * g * Math.SQRT2;
    this.gr = Math.sin(a) * g * Math.SQRT2;
    this.sd = D[P_DLY].map(p[P_DLY]);
    this.sr = D[P_REV].map(p[P_REV]);
    this.phase = 0; this.mphase = 0;
    for (let i = 0; i < 6; i++) this.mph[i] = Math.random();
    this.hold = 0; this.holdCnt = 0;
  }
  fadeOut(ms) {
    if (!this.active) return;
    this.fadeStep = Math.max(this.fadeStep, 1 / Math.max(1, ms * 0.001 * this.fs));
  }
  render(L, R, DS, RS, s, e) {
    const inv = this.inv, wave = this.wave, base = this.base, pk = this.pk, pCoef = this.pCoef;
    const fmIdx = this.fmIdx, fmRat = this.fmRat, fmCoef = this.fmCoef;
    const atkN = this.atkN, curve = this.curve, linStep = this.linStep, expCoef = this.expCoef;
    const oscG = this.oscG, noiseG = this.noiseG, click = this.click, clickCoef = this.clickCoef;
    const fltOn = this.fltOn, flt = this.flt, nflt = this.nflt;
    const drive = this.drive > 0.01, dg = this.dg, dnorm = this.dnorm;
    const crushOn = this.crushQ > 0, crushQ = this.crushQ, crushStep = this.crushStep;
    const gl = this.gl, gr = this.gr, sd = this.sd, sr = this.sr;
    let phase = this.phase, mphase = this.mphase, pEnv = this.pEnv, fmEnv = this.fmEnv;
    let t = this.t, lin = this.lin, ex = this.ex, nEnv = this.nEnv, clickEnv = this.clickEnv;
    let fade = this.fade;
    const fadeStep = this.fadeStep;
    for (let i = s; i < e; i++) {
      // amplitude envelope
      let amp;
      if (t < atkN) {
        amp = t / atkN;
      } else {
        amp = (1 - curve) * lin + curve * ex;
        lin -= linStep; if (lin < 0) lin = 0;
        ex *= expCoef;
      }
      t++;
      // oscillator
      let osc = 0;
      if (oscG > 0 && amp > 0.00001) {
        const f = base * Math.exp(pk * pEnv);
        pEnv *= pCoef;
        const inc = f * inv;
        let pm = 0;
        if (fmIdx > 0) {
          mphase += inc * fmRat;
          if (mphase >= 1) mphase -= Math.floor(mphase);
          pm = sinc(mphase) * fmIdx * fmEnv;
          fmEnv *= fmCoef;
        }
        phase += inc;
        if (phase >= 1) phase -= Math.floor(phase);
        switch (wave) {
          case 0: osc = sinc(phase + pm); break;
          case 1: { let q = phase + pm; q -= Math.floor(q); osc = q < 0.5 ? 4 * q - 1 : 3 - 4 * q; break; }
          case 2: { let q = phase + pm; q -= Math.floor(q); osc = 2 * q - 1 - polyblep(q, inc); break; }
          case 3: {
            let q = phase + pm; q -= Math.floor(q);
            let q2 = q + 0.5; if (q2 >= 1) q2 -= 1;
            osc = (q < 0.5 ? 1 : -1) + polyblep(q, inc) - polyblep(q2, inc);
            osc *= 0.8;
            break;
          }
          case 4: osc = noise(); break;
          default: {
            const m = this.mph;
            let sum = 0;
            for (let k = 0; k < 6; k++) {
              let q = m[k] + inc * METAL_RATIOS[k];
              if (q >= 1) q -= 1;
              m[k] = q;
              sum += q < 0.5 ? 1 : -1;
            }
            osc = sum * 0.2 + pm * 0.5;
          }
        }
        osc *= amp * oscG;
      }
      // noise layer (with clap bursts)
      let nz = 0;
      if (noiseG > 0) {
        if (this.clapLeft > 0 && --this.clapCnt <= 0) {
          this.clapLeft--;
          this.clapCnt = this.clapSpace;
          nEnv = 1;
          if (this.clapLeft === 0) this.curNCoef = this.nCoef;
        }
        if (nEnv > 0.00001) {
          nz = nflt.run(noise()) * nEnv * noiseG;
          nEnv *= this.curNCoef;
        }
      }
      let x = osc + nz;
      if (clickEnv > 0.0001) {
        x += clickEnv * click * (0.75 + 0.5 * noise());
        clickEnv *= clickCoef;
      }
      if (fltOn) x = flt.run(x);
      if (drive) x = tanh(x * dg) * dnorm;
      if (crushOn) {
        if (--this.holdCnt <= 0) {
          this.holdCnt += crushStep;
          this.hold = Math.round(x * crushQ) / crushQ;
        }
        x = this.hold;
      }
      if (fadeStep > 0) {
        fade -= fadeStep;
        if (fade <= 0) { fade = 0; this.active = false; break; }
        x *= fade;
      }
      L[i] += x * gl;
      R[i] += x * gr;
      DS[i] += x * sd;
      RS[i] += x * sr;
    }
    this.phase = phase; this.mphase = mphase; this.pEnv = pEnv; this.fmEnv = fmEnv;
    this.t = t; this.lin = lin; this.ex = ex; this.nEnv = nEnv; this.clickEnv = clickEnv; this.fade = fade;
    if (this.active && t > atkN) {
      const amp = (1 - curve) * lin + curve * ex;
      if ((amp < 0.00005 || oscG <= 0) && nEnv < 0.00005 && clickEnv < 0.0001 && this.clapLeft === 0) {
        this.active = false;
      }
    }
  }
}

// ---------- 2x halfband decimator (31-tap windowed-sinc FIR) ----------
const HB_N = 31;
const HB = new Float64Array(HB_N);
{
  let sum = 0;
  for (let k = 0; k < HB_N; k++) {
    const m = k - 15;
    const h = m === 0 ? 0.5 : Math.sin((Math.PI * m) / 2) / (Math.PI * m);
    const w = 0.42 - 0.5 * Math.cos((2 * Math.PI * k) / (HB_N - 1)) + 0.08 * Math.cos((4 * Math.PI * k) / (HB_N - 1));
    HB[k] = h * w; sum += HB[k];
  }
  for (let k = 0; k < HB_N; k++) HB[k] /= sum;
}
const HB_TAPS = [];
for (let k = 0; k < HB_N; k++) if (Math.abs(HB[k]) > 1e-9) HB_TAPS.push(k);
const HB_K = Int32Array.from(HB_TAPS);
const HB_C = Float64Array.from(HB_TAPS.map((k) => HB[k]));

// ---------- FM voice: 3 operators, 2x oversampled core, drive, ladder filter ----------
const CTRL = 16; // control-rate block (base-rate samples)

function modWave(type, p) {
  if (type === 0) return sinc(p);
  p -= Math.floor(p);
  if (type === 1) return p < 0.5 ? 4 * p - 1 : 3 - 4 * p;
  if (type === 2) return 2 * p - 1;
  return p < 0.5 ? 1 : -1;
}

class FMVoice {
  constructor(fs) {
    this.fs = fs; this.fs2 = fs * 2; this.inv2 = 1 / (fs * 2);
    this.active = false; this.gate = false;
    this.p1 = 0; this.p2 = 0; this.p3 = 0; this.ps = 0;
    this.h1 = 0; this.h2 = 0; this.prevC = 0;
    this.note = 60; this.target = 60; this.cur = 60; this.gliding = false;
    this.stage = 0; this.level = 0; this.modEnv = 0; this.fEnv = 0;
    this.y1 = 0; this.y2 = 0; this.y3 = 0; this.y4 = 0; this.fb4 = 0;
    this.G = 0.5;
    this.hb = new Float64Array(64); this.hw = 0;
    this.dcx = 0; this.dcy = 0;
    this.hold = 0; this.holdCnt = 0;
    this.cb = new Float32Array(2048); this.cw = 0; this.cph = Math.random();
    this.drift = 0; this.driftT = 0; this.noteDetune = 0;
    this.ctrl = 0; this.inc = 0;
    this.lfoPitch = 0;
    this.vel = 1; this.velAmp = 1; this.velIdx = 1; this.velF = 1;
    this.p = new Float32Array(NP_MAX);
    this.applied = false;
  }
  apply(p) {
    const fs = this.fs;
    this.algo = enumIndex(p[0], 6);
    this.r2 = FM_RATIOS[enumIndex(p[1], 18)];
    this.r3 = FM_RATIOS[enumIndex(p[2], 18)] * Math.pow(2, F[7].map(p[7]) / 1200);
    this.i2 = F[3].map(p[3]) / (2 * Math.PI);
    this.i3 = F[4].map(p[4]) / (2 * Math.PI);
    this.l3 = Math.min(1, p[4] * 1.4);
    this.fb = F[5].map(p[5]);
    this.mw = enumIndex(p[6], 4);
    this.sub = p[8] * 0.9;
    this.nz = p[9];
    this.foldOn = p[10] > 0.005;
    this.foldG = 0.25 * (1 + p[10] * 6);
    this.dg = F[11].map(p[11]);
    this.dirt = enumIndex(p[12], 4);
    this.crushQ = p[13] > 0.01 ? Math.pow(2, 14 - p[13] * 11) : 0;
    this.crushStep = 1 + p[13] * p[13] * 30;
    this.width = p[14];
    this.driftAmt = p[15];
    this.aStep = 1 / (F[16].map(p[16]) * fs);
    this.dCoef = Math.exp(-6.9 / (F[17].map(p[17]) * fs));
    this.sus = p[18];
    this.rCoef = Math.exp(-6.9 / (F[19].map(p[19]) * fs));
    this.gain = F[P_VOL].map(p[P_VOL]) * FM_GAIN;
    const pan = F[P_PAN].map(p[P_PAN]);
    const a = ((pan + 1) * Math.PI) / 4;
    this.pl = Math.cos(a) * Math.SQRT2;
    this.pr = Math.sin(a) * Math.SQRT2;
    this.sd = F[P_DLY].map(p[P_DLY]);
    this.sr = F[P_REV].map(p[P_REV]);
    this.mCoef = Math.exp(-6.9 / (F[24].map(p[24]) * fs));
    this.mAmt = p[25];
    this.glideK = 1 - Math.exp((-4.6 * CTRL) / (F[26].map(p[26]) * fs));
    this.velSens = p[27];
    this.ftype = enumIndex(p[28], 4);
    this.cut = F[29].map(p[29]);
    this.k = p[30] * 4.1;
    this.fenv = F[31].map(p[31]);
    this.fCoef = Math.exp(-6.9 / (F[32].map(p[32]) * fs));
    this.ktrk = p[33];
    this.ctrl = 0; // refresh control-rate values now
    this.applied = true;
  }
  noteOn(note, vel, p, slide) {
    this.apply(p);
    const s = this.velSens;
    this.vel = vel;
    this.velAmp = 1 - s * (1 - vel);
    this.velIdx = 1 - 0.7 * s * (1 - vel);
    this.velF = 1 - s * (1 - vel);
    this.target = note;
    if (slide && this.gate && this.active) { this.gliding = true; return; }
    this.gliding = false;
    if (!this.active) {
      this.y1 = this.y2 = this.y3 = this.y4 = this.fb4 = 0;
      this.hb.fill(0); this.dcx = this.dcy = 0; this.level = 0;
      this.p1 = 0; this.p2 = 0; this.p3 = 0; this.ps = 0; this.h1 = this.h2 = 0; this.prevC = 0;
    }
    this.cur = note;
    this.noteDetune = (Math.random() * 2 - 1) * this.driftAmt * 0.06;
    this.active = true;
    this.gate = true;
    this.stage = 1;
    this.modEnv = 1;
    this.fEnv = 1;
    this.ctrl = 0;
  }
  noteOff() {
    if (this.gate) {
      this.gate = false;
      if (this.stage !== 0) this.stage = 3;
    }
  }
  control() {
    // pitch (glide in semitones), drift, filter
    if (this.cur !== this.target) {
      this.cur += (this.target - this.cur) * (this.gliding ? this.glideK : 1);
      if (Math.abs(this.cur - this.target) < 0.001) this.cur = this.target;
    }
    if (this.driftAmt > 0) {
      if (Math.random() < 0.004) this.driftT = (Math.random() * 2 - 1) * this.driftAmt * 0.18;
      this.drift += (this.driftT - this.drift) * 0.02;
    } else this.drift = 0;
    const n = this.cur + this.lfoPitch + this.drift + this.noteDetune;
    const f = 440 * Math.pow(2, (n - 69) / 12);
    this.inc = f * this.inv2;
    let fc = this.cut * Math.pow(2, this.fenv * this.fEnv * this.velF + (this.ktrk * (n - 60)) / 12);
    if (fc > this.fs2 * 0.42) fc = this.fs2 * 0.42;
    if (fc < 15) fc = 15;
    const g = Math.tan((Math.PI * fc) / this.fs2);
    this.G = g / (1 + g);
  }
  render(L, R, DS, RS, s, e) {
    const algo = this.algo, r2 = this.r2, r3 = this.r3, fb = this.fb, mw = this.mw, l3 = this.l3;
    const sub = this.sub, nz = this.nz, foldOn = this.foldOn, foldG = this.foldG, dg = this.dg, dirt = this.dirt;
    const k = this.k, ftype = this.ftype, comp = 1 + k * 0.45;
    const mAmt = this.mAmt, mCoef = this.mCoef, fCoef = this.fCoef;
    const i2b = this.i2 * this.velIdx, i3b = this.i3 * this.velIdx;
    const crushQ = this.crushQ, crushStep = this.crushStep;
    const width = this.width, fs = this.fs;
    const g = this.gain * this.velAmp;
    const gl = g * this.pl, gr = g * this.pr, gd = g * this.sd, grv = g * this.sr;
    const hb = this.hb, cb = this.cb;
    let p1 = this.p1, p2 = this.p2, p3 = this.p3, ps = this.ps, h1 = this.h1, h2 = this.h2, prevC = this.prevC;
    let y1 = this.y1, y2 = this.y2, y3 = this.y3, y4 = this.y4, fb4 = this.fb4;
    let level = this.level, modEnv = this.modEnv, fEnv = this.fEnv, stage = this.stage;
    let hw = this.hw, dcx = this.dcx, dcy = this.dcy, cw = this.cw, cph = this.cph;
    for (let i = s; i < e; i++) {
      if (--this.ctrl <= 0) {
        this.ctrl = CTRL;
        this.fEnv = fEnv;
        this.control();
      }
      const inc = this.inc, G = this.G;
      // envelopes (base rate)
      if (stage === 1) {
        level += this.aStep;
        if (level >= 1) { level = 1; stage = 2; }
      } else if (stage === 2) {
        level = this.sus + (level - this.sus) * this.dCoef;
      } else if (stage === 3) {
        level *= this.rCoef;
        if (level < 0.00002) { level = 0; stage = 0; this.active = false; break; }
      }
      modEnv *= mCoef;
      fEnv *= fCoef;
      const ie = 1 - mAmt + mAmt * modEnv;
      const I2 = i2b * ie, I3 = i3b * ie;
      // 2x oversampled core
      for (let o = 0; o < 2; o++) {
        p1 += inc; p1 -= Math.floor(p1);
        p2 += inc * r2; p2 -= Math.floor(p2);
        p3 += inc * r3; p3 -= Math.floor(p3);
        const wn = nz > 0 ? noise() * nz : 0;
        const o3 = modWave(mw, p3 + fb * (h1 + h2));
        h2 = h1; h1 = o3;
        let c, o2;
        switch (algo) {
          case 0: o2 = modWave(mw, p2 + I3 * o3); c = sinc(p1 + I2 * o2 + wn * 0.06); break;
          case 1: o2 = modWave(mw, p2); c = sinc(p1 + I2 * o2 + I3 * o3 + wn * 0.06); break;
          case 2: o2 = modWave(mw, p2); c = 0.72 * sinc(p1 + I2 * o2 + wn * 0.06) + 0.55 * l3 * o3; break;
          case 3: o2 = modWave(mw, p2 + I3 * o3); c = 0.75 * sinc(p1 + I2 * o2 + wn * 0.06) + 0.35 * o2; break;
          case 4: o2 = modWave(mw, p2); c = sinc(p1 + I2 * o2 + wn * 0.06) * (1 - l3 + l3 * o3); break;
          default: o2 = modWave(mw, p2 + I3 * (o3 + prevC)); c = sinc(p1 + I2 * o2 + wn * 0.06); prevC = c;
        }
        if (sub > 0) {
          ps += inc * 0.5; ps -= Math.floor(ps);
          c += sinc(ps) * sub;
        }
        c += wn * 0.35;
        if (foldOn) c = sinc(c * foldG);
        // drive / dirt
        let x = c * dg;
        switch (dirt) {
          case 0: x = tanh(x + 0.2) - 0.1974; break;
          case 1: x = x > 1 ? 1 : x < -1 ? -1 : x; break;
          case 2: x = x > 0 ? tanh(x) : tanh(x * 0.45) * 0.7; x = x * 0.8 + 0.25 * Math.abs(x); break;
          default: x = Math.abs(tanh(x)) * 1.6 - 0.8;
        }
        // nonlinear 4-pole ladder (unit-delay feedback, fine at 2x)
        const u = tanh(x * comp - k * fb4);
        let v = (u - y1) * G; const s1 = v + y1; y1 = s1 + v;
        v = (s1 - y2) * G; const s2 = v + y2; y2 = s2 + v;
        v = (s2 - y3) * G; const s3 = v + y3; y3 = s3 + v;
        v = (s3 - y4) * G; const s4 = v + y4; y4 = s4 + v;
        fb4 = s4;
        let f;
        if (ftype === 0) f = s4;
        else if (ftype === 1) f = s2;
        else if (ftype === 2) f = (s2 - s4) * 2;
        else f = u - 4 * s1 + 6 * s2 - 4 * s3 + s4;
        hw = (hw + 1) & 31;
        hb[hw] = f; hb[hw + 32] = f;
      }
      // decimate
      let y = 0;
      const base = hw + 2;
      for (let t = 0; t < HB_K.length; t++) y += HB_C[t] * hb[base + HB_K[t]];
      // DC blocker
      const dy = y - dcx + 0.995 * dcy; dcx = y; dcy = dy; y = dy;
      if (crushQ > 0) {
        if (--this.holdCnt <= 0) { this.holdCnt += crushStep; this.hold = Math.round(y * crushQ) / crushQ; }
        y = this.hold;
      }
      y *= level;
      let l = y, r = y;
      if (width > 0.01) {
        cb[cw] = y;
        cph += 0.31 / fs; if (cph >= 1) cph -= 1;
        const d = (0.0065 + 0.0025 * sinc(cph)) * fs;
        let rp = cw - d; if (rp < 0) rp += 2048;
        const ri = rp | 0, fr = rp - ri;
        const dl = cb[ri] + (cb[(ri + 1) & 2047] - cb[ri]) * fr;
        cw = (cw + 1) & 2047;
        const side = dl * width * 0.8;
        l = y + side; r = y - side;
      }
      L[i] += l * gl;
      R[i] += r * gr;
      DS[i] += y * gd;
      RS[i] += y * grv;
    }
    this.p1 = p1; this.p2 = p2; this.p3 = p3; this.ps = ps; this.h1 = h1; this.h2 = h2; this.prevC = prevC;
    this.y1 = y1; this.y2 = y2; this.y3 = y3; this.y4 = y4; this.fb4 = fb4;
    this.level = level; this.modEnv = modEnv; this.fEnv = fEnv; this.stage = stage;
    this.hw = hw; this.dcx = dcx; this.dcy = Math.abs(dcy) < 1e-20 ? 0 : dcy; this.cw = cw; this.cph = cph;
  }
}

// ---------- LFOs (per FM track, synced to the track's steps) ----------
function lfoWave(w, ph, lf, j) {
  switch (w) {
    case 0: return sinc(ph);
    case 1: return ph < 0.5 ? 4 * ph - 1 : 3 - 4 * ph;
    case 2: return 2 * ph - 1;
    case 3: return 1 - 2 * ph;
    case 4: return ph < 0.5 ? 1 : -1;
    case 5: return lf.rnd[j];
    default: { const t = ph * ph * (3 - 2 * ph); return lf.prev[j] + (lf.rnd[j] - lf.prev[j]) * t; }
  }
}
class LFOs {
  constructor() {
    this.ph = new Float64Array(3);
    this.held = new Float32Array(3);
    this.rnd = new Float32Array(3).map(() => Math.random() * 2 - 1);
    this.prev = new Float32Array(3);
    this.done = new Uint8Array(3);
    this.last = new Float32Array(4).fill(NaN);
    this.mod = new Float32Array(NP_MAX);
  }
  reset() { this.ph.fill(0); this.done.fill(0); }
  advance(p, steps) {
    for (let j = 0; j < 3; j++) {
      const b = LFO_BASE + j * 5;
      const mode = enumIndex(p[b + 4], 4);
      if (mode === 3 && this.done[j]) continue;
      this.ph[j] += steps / LFO_RATES[enumIndex(p[b + 1], LFO_RATES.length)];
      if (this.ph[j] >= 1) {
        if (mode === 3) { this.ph[j] = 0.99999; this.done[j] = 1; continue; }
        this.ph[j] -= Math.floor(this.ph[j]);
        this.prev[j] = this.rnd[j]; this.rnd[j] = Math.random() * 2 - 1;
      }
    }
  }
  onStep(p) {
    for (let j = 0; j < 3; j++) {
      const b = LFO_BASE + j * 5;
      if (enumIndex(p[b + 4], 4) === 2) this.held[j] = lfoWave(enumIndex(p[b], 7), this.ph[j], this, j);
    }
  }
  onNote(p) {
    for (let j = 0; j < 3; j++) {
      const b = LFO_BASE + j * 5;
      const mode = enumIndex(p[b + 4], 4);
      if (mode === 1 || mode === 3) {
        this.ph[j] = 0; this.done[j] = 0;
        this.prev[j] = this.rnd[j]; this.rnd[j] = Math.random() * 2 - 1;
      }
    }
  }
  // Returns true if the voice needs new coefficients; writes the modulated params into this.mod
  compute(p, voice) {
    const m = this.mod;
    m.set(p);
    let pitch = 0, changed = false;
    for (let j = 0; j < 3; j++) {
      const b = LFO_BASE + j * 5;
      const depth = (m[b + 2] - 0.5) * 2;
      let out = 0;
      if (depth > 0.002 || depth < -0.002) {
        const mode = enumIndex(m[b + 4], 4);
        const v = mode === 2 ? this.held[j] : lfoWave(enumIndex(m[b], 7), this.ph[j], this, j);
        out = v * depth;
        const dest = LFO_DESTS[enumIndex(m[b + 3], LFO_DESTS.length)].p;
        if (dest === -1) pitch += out * 12;
        else { const x = m[dest] + out; m[dest] = x < 0 ? 0 : x > 1 ? 1 : x; }
      }
      if (out !== this.last[j]) { this.last[j] = out; changed = true; }
    }
    voice.lfoPitch = pitch;
    return changed;
  }
}

class Delay {
  constructor(fs, seconds = 4) {
    this.fs = fs;
    this.size = Math.ceil(fs * seconds) + 4;
    this.bl = new Float32Array(this.size);
    this.br = new Float32Array(this.size);
    this.w = 0;
    this.cur = fs * 0.3; this.target = this.cur;
    this.fb = 0.4; this.lpL = 0; this.lpR = 0; this.tone = 0.5;
  }
  process(inp, L, R, n) {
    const bl = this.bl, br = this.br, size = this.size, fb = this.fb, tone = this.tone;
    let w = this.w, cur = this.cur, lpL = this.lpL, lpR = this.lpR;
    const tgt = this.target;
    for (let i = 0; i < n; i++) {
      cur += (tgt - cur) * 0.0004;
      let rp = w - cur; if (rp < 0) rp += size;
      const ri = rp | 0, fr = rp - ri; const ri2 = ri + 1 >= size ? 0 : ri + 1;
      const dl = bl[ri] + (bl[ri2] - bl[ri]) * fr;
      const dr = br[ri] + (br[ri2] - br[ri]) * fr;
      lpL += (dl - lpL) * tone; lpR += (dr - lpR) * tone;
      bl[w] = inp[i] + lpR * fb;  // ping-pong
      br[w] = lpL * fb;
      L[i] += dl; R[i] += dr;
      if (++w >= size) w = 0;
    }
    this.w = w; this.cur = cur; this.lpL = lpL; this.lpR = lpR;
  }
}

class Reverb {
  // 4-line feedback delay network with Householder mixing
  constructor(fs, scale = 1) {
    const sc = (fs / 44100) * scale;
    this.len = [1557, 1617, 1491, 1422].map((v) => Math.round(v * sc));
    this.lines = this.len.map((l) => new Float32Array(l));
    this.idx = [0, 0, 0, 0];
    this.lp = new Float32Array(4);
    this.ap = [Math.round(142 * sc), Math.round(379 * sc)].map((l) => ({ b: new Float32Array(l), i: 0 }));
    this.fb = 0.8; this.damp = 0.4;
  }
  process(inp, L, R, n) {
    const lines = this.lines, len = this.len, idx = this.idx, lp = this.lp, fb = this.fb, damp = this.damp;
    const a0 = this.ap[0], a1 = this.ap[1];
    for (let i = 0; i < n; i++) {
      // input diffusion
      let x = inp[i];
      let b = a0.b[a0.i]; let y = b - 0.6 * x; a0.b[a0.i] = x + 0.6 * y; if (++a0.i >= a0.b.length) a0.i = 0; x = y;
      b = a1.b[a1.i]; y = b - 0.6 * x; a1.b[a1.i] = x + 0.6 * y; if (++a1.i >= a1.b.length) a1.i = 0; x = y;
      const o0 = lines[0][idx[0]], o1 = lines[1][idx[1]], o2 = lines[2][idx[2]], o3 = lines[3][idx[3]];
      lp[0] += (o0 - lp[0]) * damp; lp[1] += (o1 - lp[1]) * damp;
      lp[2] += (o2 - lp[2]) * damp; lp[3] += (o3 - lp[3]) * damp;
      const h = (lp[0] + lp[1] + lp[2] + lp[3]) * 0.5;
      lines[0][idx[0]] = (lp[0] - h) * fb + x;
      lines[1][idx[1]] = (lp[1] - h) * fb - x;
      lines[2][idx[2]] = (lp[2] - h) * fb + x;
      lines[3][idx[3]] = (lp[3] - h) * fb - x;
      for (let k = 0; k < 4; k++) if (++idx[k] >= len[k]) idx[k] = 0;
      L[i] += (o0 + o2) * 0.35;
      R[i] += (o1 + o3) * 0.35;
    }
    for (let k = 0; k < 4; k++) if (Math.abs(lp[k]) < 1e-15) lp[k] = 0;
  }
}

// ---------- punch-in performance FX on the master bus ----------
const NFX = 16;
const T_STUTTER = 4, T_ROLL = 5, T_REVERSE = 6, T_TAPE = 7;
const BUF = 1 << 18, BMASK = BUF - 1;
const idx = (v, n) => enumIndex(v, n);
const frac = (x) => x - Math.floor(x);

class Punch {
  constructor(fs) {
    this.fs = fs;
    this.bl = new Float32Array(BUF); this.br = new Float32Array(BUF);
    this.abs = 0;
    this.on = new Uint8Array(NFX);
    this.mix = new Float32Array(NFX);
    this.x = new Float32Array(NFX); this.y = new Float32Array(NFX);
    this.tx = new Float32Array(NFX); this.ty = new Float32Array(NFX);
    this.ramp = 1 / (0.006 * fs);
    this.lpL = new SVF(); this.lpR = new SVF(); this.hpL = new SVF(); this.hpR = new SVF();
    this.wbL = new SVF(); this.wbR = new SVF();
    this.tfx = -1; this.stack = [];
    this.seg = 0; this.tt = 0; this.rpos = 0; this.speed = 1; this.rollBeat = 0;
    this.gEnv = 1; this.pEnv = 1;
    this.gk = 1 - Math.exp(-1 / (0.0015 * fs));
    this.flL = new Float32Array(4096); this.flR = new Float32Array(4096); this.fw = 0;
    this.cbL = new Float32Array(4096); this.cbR = new Float32Array(4096); this.cw = 0; this.cdL = 0; this.cdR = 0;
    this.hL = 0; this.hR = 0; this.hc = 0;
    this.dlL = 0; this.dlR = 0;
    this.thr = new Delay(fs, 3); this.thrOn = false; this.thrFb = 0;
    this.wash = new Reverb(fs, 1.8); this.washOn = false;
    this.tmpL = new Float32Array(128); this.tmpR = new Float32Array(128); this.tmpI = new Float32Array(128);
  }
  set(i, on, x, y, beat, spb) {
    const was = this.on[i];
    this.tx[i] = x; this.ty[i] = y;
    if (on && !was) {
      this.x[i] = x; this.y[i] = y;
      if (this.mix[i] === 0) this.resetFx(i);
      if (i >= T_STUTTER && i <= T_TAPE) {
        this.stack = this.stack.filter((k) => k !== i);
        this.stack.push(i);
        this.engageTime(i, beat, spb);
      }
    } else if (!on && was && i >= T_STUTTER && i <= T_TAPE) {
      this.stack = this.stack.filter((k) => k !== i);
      if (this.tfx === i && this.stack.length) this.engageTime(this.stack[this.stack.length - 1], beat, spb);
    }
    this.on[i] = on ? 1 : 0;
  }
  resetFx(i) {
    if (i === 0) { this.lpL.reset(); this.lpR.reset(); }
    else if (i === 1) { this.hpL.reset(); this.hpR.reset(); }
    else if (i === 2) { this.wbL.reset(); this.wbR.reset(); }
    else if (i === 3) this.gEnv = 1;
    else if (i === 10) { this.flL.fill(0); this.flR.fill(0); }
    else if (i === 11) { this.cbL.fill(0); this.cbR.fill(0); this.cdL = this.cdR = 0; }
    else if (i === 13) { this.dlL = this.dlR = 0; }
    else if (i === 14) this.pEnv = 1;
  }
  engageTime(i, beat, spb) {
    const q = spb / 4;
    const back = Math.round(frac(beat * 4) * q); // quantize to the last 16th
    this.tfx = i;
    this.tt = 0;
    this.seg = this.abs - back;
    this.rollBeat = Math.floor(beat);
    this.rpos = this.abs - 1;
    this.speed = 1;
  }
  read(b, pos) {
    const i = Math.floor(pos), f = pos - i;
    const a = b[i & BMASK];
    return a + (b[(i + 1) & BMASK] - a) * f;
  }
  // per-block linear ramp of the wet amount; returns [m0, m1]
  ramps(i, n) {
    const m0 = this.mix[i];
    const tgt = this.on[i] ? 1 : 0;
    let m1 = m0;
    if (m1 < tgt) m1 = Math.min(1, m1 + this.ramp * n);
    else if (m1 > tgt) m1 = Math.max(0, m1 - this.ramp * n);
    this.mix[i] = m1;
    this.m0 = m0; this.m1 = m1;
    return m0 > 0 || m1 > 0;
  }
  process(L, R, n, beat0, bInc, spb) {
    const fs = this.fs, start = this.abs;
    const bl = this.bl, br = this.br;
    for (let i = 0; i < n; i++) { bl[(start + i) & BMASK] = L[i]; br[(start + i) & BMASK] = R[i]; }
    this.abs = start + n;
    for (let k = 0; k < NFX; k++) { this.x[k] += (this.tx[k] - this.x[k]) * 0.35; this.y[k] += (this.ty[k] - this.y[k]) * 0.35; }
    const X = this.x, Y = this.y;
    const inv = 1 / n;

    // --- time FX (stutter / roll / reverse / tape stop): one at a time, newest wins
    if (this.tfx >= 0) {
      const t = this.tfx;
      if (this.ramps(t, n)) {
        const m0 = this.m0, dm = (this.m1 - this.m0) * inv;
        const x = X[t], y = Y[t];
        for (let i = 0; i < n; i++) {
          const now = start + i;
          const beat = beat0 + i * bInc;
          let ol, or;
          if (t === T_STUTTER) {
            const P = Math.max(64, Math.round(STUTTER_LEN[idx(x, 5)] * spb));
            const ph = this.tt % P;
            let r = ph * Math.pow(2, (y - 0.5) * 2);
            const avail = now - this.seg;
            if (r > avail) r = avail;
            const w = Math.min(1, ph / 48, (P - ph) / 48);
            ol = this.read(bl, this.seg + r) * w; or = this.read(br, this.seg + r) * w;
          } else if (t === T_ROLL) {
            const fb = Math.floor(beat);
            if (fb !== this.rollBeat) { this.rollBeat = fb; this.seg = now; this.tt = 0; }
            const P = Math.max(32, Math.round(ROLL_LEN[idx(x, 5)] * spb));
            const ph = this.tt % P;
            const env = Math.exp((-ph / P) * (1 - y) * 6) * Math.min(1, ph / 24, (P - ph) / 24);
            const pos = this.seg + Math.min(ph, now - this.seg);
            ol = bl[pos & BMASK] * env; or = br[pos & BMASK] * env;
          } else if (t === T_REVERSE) {
            const P = Math.min(BUF - fs, Math.max(64, Math.round(REV_LEN[idx(x, 4)] * spb)));
            const ph = this.tt % P;
            const w = Math.min(1, ph / 64, (P - ph) / 64);
            const pos = this.seg - 1 - ph;
            ol = L[i] * (1 - y) + bl[pos & BMASK] * w * y;
            or = R[i] * (1 - y) + br[pos & BMASK] * w * y;
          } else {
            const brake = BRAKE_LEN[idx(x, 5)] * spb;
            const hold = y * 0.75;
            if (this.on[t]) this.speed = Math.max(hold, this.speed - 1 / brake);
            this.rpos += this.speed;
            if (now - this.rpos > BUF - fs) { this.speed = 0; this.rpos = now - (BUF - fs); }
            if (this.rpos > now) this.rpos = now;
            ol = this.read(bl, this.rpos); or = this.read(br, this.rpos);
          }
          this.tt++;
          const m = m0 + dm * i;
          L[i] += (ol - L[i]) * m;
          R[i] += (or - R[i]) * m;
        }
      }
      if (this.mix[t] === 0 && !this.on[t]) this.tfx = -1;
    }

    // --- lowpass / highpass sweeps
    for (let f = 0; f < 2; f++) {
      if (!this.ramps(f, n)) continue;
      const m0 = this.m0, dm = (this.m1 - this.m0) * inv;
      const a = f === 0 ? this.lpL : this.hpL, b = f === 0 ? this.lpR : this.hpR;
      const fc = f === 0 ? expMap(Y[f], 60, 20000) : expMap(Y[f], 20, 12000);
      a.set(fc, X[f] * 0.92, fs, f === 0 ? 0 : 2); b.set(fc, X[f] * 0.92, fs, f === 0 ? 0 : 2);
      for (let i = 0; i < n; i++) {
        const m = m0 + dm * i;
        L[i] += (a.run(L[i]) - L[i]) * m;
        R[i] += (b.run(R[i]) - R[i]) * m;
      }
    }
    // --- wobble (tempo-synced filter LFO)
    if (this.ramps(2, n)) {
      const m0 = this.m0, dm = (this.m1 - this.m0) * inv;
      const rate = SYNC_RATE[idx(X[2], 7)], dep = Y[2];
      for (let i = 0; i < n; i++) {
        if ((i & 15) === 0) {
          const lfo = 0.5 - 0.5 * sinc(frac((beat0 + i * bInc) / rate) + 0.25);
          const fc = expMap(0.95 - dep * 0.85 * (1 - lfo), 50, 18000);
          this.wbL.set(fc, 0.6, fs, 0); this.wbR.set(fc, 0.6, fs, 0);
        }
        const m = m0 + dm * i;
        L[i] += (this.wbL.run(L[i]) - L[i]) * m;
        R[i] += (this.wbR.run(R[i]) - R[i]) * m;
      }
    }
    // --- comb resonator (tuned)
    if (this.ramps(11, n)) {
      const m0 = this.m0, dm = (this.m1 - this.m0) * inv;
      const note = 36 + Math.min(35, Math.floor(X[11] * 36));
      const dL = fs / (440 * Math.pow(2, (note - 69) / 12)), dR = dL * 1.0045;
      const fb = 0.6 + Y[11] * 0.385;
      const cL = this.cbL, cR = this.cbR;
      for (let i = 0; i < n; i++) {
        let rp = this.cw - dL; if (rp < 0) rp += 4096;
        let ri = rp | 0, fr = rp - ri;
        const a = cL[ri] + (cL[(ri + 1) & 4095] - cL[ri]) * fr;
        rp = this.cw - dR; if (rp < 0) rp += 4096;
        ri = rp | 0; fr = rp - ri;
        const b = cR[ri] + (cR[(ri + 1) & 4095] - cR[ri]) * fr;
        this.cdL += (a - this.cdL) * 0.55; this.cdR += (b - this.cdR) * 0.55;
        cL[this.cw] = L[i] * 0.35 + this.cdL * fb;
        cR[this.cw] = R[i] * 0.35 + this.cdR * fb;
        this.cw = (this.cw + 1) & 4095;
        const m = m0 + dm * i;
        L[i] = L[i] * (1 - 0.65 * m) + this.cdL * m * 1.1;
        R[i] = R[i] * (1 - 0.65 * m) + this.cdR * m * 1.1;
      }
    }
    // --- flanger (tempo-synced)
    if (this.ramps(10, n)) {
      const m0 = this.m0, dm = (this.m1 - this.m0) * inv;
      const rate = SLOW_RATE[idx(X[10], 5)], fb = Y[10] * 0.88;
      const fL = this.flL, fR = this.flR;
      for (let i = 0; i < n; i++) {
        const ph = frac((beat0 + i * bInc) / rate);
        const dl = (0.0007 + 0.0045 * (0.5 - 0.5 * sinc(ph + 0.25))) * fs;
        const dr = (0.0007 + 0.0045 * (0.5 - 0.5 * sinc(ph + 0.5))) * fs;
        let rp = this.fw - dl; if (rp < 0) rp += 4096;
        let ri = rp | 0, fr = rp - ri;
        const a = fL[ri] + (fL[(ri + 1) & 4095] - fL[ri]) * fr;
        rp = this.fw - dr; if (rp < 0) rp += 4096;
        ri = rp | 0; fr = rp - ri;
        const b = fR[ri] + (fR[(ri + 1) & 4095] - fR[ri]) * fr;
        fL[this.fw] = L[i] + a * fb; fR[this.fw] = R[i] + b * fb;
        this.fw = (this.fw + 1) & 4095;
        const m = m0 + dm * i;
        L[i] = L[i] + a * m * 0.8; R[i] = R[i] + b * m * 0.8;
        L[i] *= 1 - 0.25 * m; R[i] *= 1 - 0.25 * m;
      }
    }
    // --- bitcrush
    if (this.ramps(12, n)) {
      const m0 = this.m0, dm = (this.m1 - this.m0) * inv;
      const step = 1 + X[12] * X[12] * 40, q = Math.pow(2, 12 - Y[12] * 9);
      for (let i = 0; i < n; i++) {
        if (--this.hc <= 0) { this.hc += step; this.hL = Math.round(L[i] * q) / q; this.hR = Math.round(R[i] * q) / q; }
        const m = m0 + dm * i;
        L[i] += (this.hL - L[i]) * m; R[i] += (this.hR - R[i]) * m;
      }
    }
    // --- distortion
    if (this.ramps(13, n)) {
      const m0 = this.m0, dm = (this.m1 - this.m0) * inv;
      const dg = 1 + Y[13] * Y[13] * 40, comp = 1 / (1 + Y[13] * 0.8);
      const a = 1 - Math.exp((-2 * Math.PI * expMap(X[13], 600, 18000)) / fs);
      for (let i = 0; i < n; i++) {
        this.dlL += (tanh(L[i] * dg) * comp - this.dlL) * a;
        this.dlR += (tanh(R[i] * dg) * comp - this.dlR) * a;
        const m = m0 + dm * i;
        L[i] += (this.dlL - L[i]) * m; R[i] += (this.dlR - R[i]) * m;
      }
    }
    // --- trance gate
    if (this.ramps(3, n)) {
      const m0 = this.m0, dm = (this.m1 - this.m0) * inv;
      const rate = SYNC_RATE[idx(X[3], 7)], duty = 0.85 - Y[3] * 0.65;
      for (let i = 0; i < n; i++) {
        const tgt = frac((beat0 + i * bInc) / rate) < duty ? 1 : 0;
        this.gEnv += (tgt - this.gEnv) * this.gk;
        const g = 1 - (m0 + dm * i) * (1 - this.gEnv);
        L[i] *= g; R[i] *= g;
      }
    }
    // --- sidechain-style pump
    if (this.ramps(14, n)) {
      const m0 = this.m0, dm = (this.m1 - this.m0) * inv;
      const rate = PUMP_RATE[idx(X[14], 4)], dep = Y[14];
      for (let i = 0; i < n; i++) {
        const t = Math.max(0, 1 - frac((beat0 + i * bInc) / rate) * 2.4);
        this.pEnv += (1 - dep * t * t - this.pEnv) * this.gk;
        const g = 1 - (m0 + dm * i) * (1 - this.pEnv);
        L[i] *= g; R[i] *= g;
      }
    }
    // --- delay throw (tail keeps ringing after release)
    {
      const live = this.ramps(8, n);
      if (live || this.thrOn) {
        const m0 = this.m0, dm = (this.m1 - this.m0) * inv;
        const inp = this.tmpI, oL = this.tmpL, oR = this.tmpR;
        for (let i = 0; i < n; i++) inp[i] = (L[i] + R[i]) * 0.5 * (m0 + dm * i);
        oL.fill(0); oR.fill(0);
        this.thr.target = DELAY_TIMES[idx(X[8], DELAY_TIMES.length)] * spb;
        this.thrFb = this.on[8] ? Math.min(0.97, Y[8] * 1.02) : Math.min(this.thrFb, 0.5);
        this.thr.fb = this.thrFb; this.thr.tone = 0.45;
        if (!this.thrOn) { this.thr.cur = this.thr.target; this.thr.bl.fill(0); this.thr.br.fill(0); }
        this.thrOn = true;
        this.thr.process(inp, oL, oR, n);
        let pk = 0;
        for (let i = 0; i < n; i++) { L[i] += oL[i]; R[i] += oR[i]; pk = Math.max(pk, Math.abs(oL[i]), Math.abs(oR[i])); }
        if (!live && pk < 1e-5) this.thrOn = false;
      }
    }
    // --- reverb wash (tail keeps ringing after release)
    {
      const live = this.ramps(9, n);
      if (live || this.washOn) {
        const m0 = this.m0, dm = (this.m1 - this.m0) * inv;
        const inp = this.tmpI, oL = this.tmpL, oR = this.tmpR;
        const duck = 0.5 * Y[9];
        for (let i = 0; i < n; i++) {
          const m = m0 + dm * i;
          inp[i] = (L[i] + R[i]) * 0.5 * m;
          L[i] *= 1 - duck * m; R[i] *= 1 - duck * m;
        }
        oL.fill(0); oR.fill(0);
        if (!this.washOn) { for (const l of this.wash.lines) l.fill(0); this.wash.lp.fill(0); }
        this.wash.fb = this.on[9] ? 0.86 + Y[9] * 0.125 : Math.min(this.wash.fb, 0.93);
        this.wash.damp = 0.08 + X[9] * X[9] * 0.8;
        this.washOn = true;
        this.wash.process(inp, oL, oR, n);
        let pk = 0;
        for (let i = 0; i < n; i++) { L[i] += oL[i] * 1.2; R[i] += oR[i] * 1.2; pk = Math.max(pk, Math.abs(oL[i])); }
        if (!live && pk < 1e-5) this.washOn = false;
      }
    }
    this.ramps(15, n); // FILL is applied by the sequencer
  }
}

// ---------- processor ----------
function pcMask(notes) {
  let m = 0;
  for (const n of notes) m |= 1 << (((n % 12) + 12) % 12);
  return m;
}
// ---------- RAZOR: breakbeat slice player + per-track colour/FX bus ----------
const BP = PARAMS[BREAK];
const CP = PARAMS[CHORD];
const BREAK_GAIN = 0.95;

class BreakVoice {
  constructor(fs) {
    this.fs = fs; this.active = false;
    this.fade = 1; this.fadeStep = 0; this.ctl = 0;
  }
  // smp: { L, R, n, sr }; s0..s1 slice in sample frames; tempo: playback-rate factor from FIT
  trigger(smp, s0, s1, p, vel, tempo) {
    const n = s1 - s0;
    if (!smp || n < 16) { this.active = false; return; }
    const start = BP[7].map(p[7]) * n;
    this.total = Math.max(8, (n - start) * BP[4].map(p[4]));
    this.done = 0;
    this.dir = enumIndex(p[BRK_REV], 2) ? -1 : 1;
    this.pos = this.dir < 0 ? s1 - 1 - start : s0 + start;
    this.smp = smp;
    this.rate0 = Math.pow(2, BP[BRK_PITCH].map(p[BRK_PITCH]) / 12) * tempo * (smp.sr / this.fs);
    this.rate = this.rate0;
    this.bend = BP[BRK_BEND].map(p[BRK_BEND]);
    this.atk = 1 / Math.max(1, BP[5].map(p[5]) * this.fs);
    this.relN = Math.max(1, BP[6].map(p[6]) * this.fs);
    this.env = 0;
    this.g = BREAK_GAIN * (0.2 + 0.8 * vel);
    this.fade = 1; this.fadeStep = 0; this.ctl = 0;
    this.active = true;
  }
  fadeOut(ms) {
    if (!this.active) return;
    this.fadeStep = Math.max(this.fadeStep, 1 / Math.max(1, ms * 0.001 * this.fs));
  }
  render(L, R, s, e) {
    const sm = this.smp, dL = sm.L, dR = sm.R, last = sm.n - 1, stereo = dL !== dR;
    const dir = this.dir, total = this.total, atk = this.atk, relN = this.relN, g = this.g, fstep = this.fadeStep;
    let pos = this.pos, done = this.done, rate = this.rate, env = this.env, fade = this.fade, ctl = this.ctl;
    for (let i = s; i < e; i++) {
      if (--ctl <= 0) {
        ctl = 32;
        if (this.bend !== 0) rate = this.rate0 * Math.pow(2, (this.bend * done) / (total * 12));
      }
      const rem = (total - done) / rate;
      if (rem <= 0) { this.active = false; break; }
      if (fstep > 0) { fade -= fstep; if (fade <= 0) { this.active = false; break; } }
      env += atk; if (env > 1) env = 1;
      let a = env;
      const r = rem / relN; if (r < a) a = r;
      a *= fade * g;
      // 4-point Hermite interpolation
      const ip = Math.floor(pos), f = pos - ip;
      let i0 = ip - 1, i1 = ip, i2 = ip + 1, i3 = ip + 2;
      if (i0 < 0 || i3 > last) {
        i0 = i0 < 0 ? 0 : i0 > last ? last : i0; i1 = i1 < 0 ? 0 : i1 > last ? last : i1;
        i2 = i2 < 0 ? 0 : i2 > last ? last : i2; i3 = i3 < 0 ? 0 : i3 > last ? last : i3;
      }
      let x0 = dL[i0], x1 = dL[i1], x2 = dL[i2], x3 = dL[i3];
      let c1 = 0.5 * (x2 - x0), c2 = x0 - 2.5 * x1 + 2 * x2 - 0.5 * x3, c3 = 0.5 * (x3 - x0) + 1.5 * (x1 - x2);
      const yl = ((c3 * f + c2) * f + c1) * f + x1;
      let yr = yl;
      if (stereo) {
        x0 = dR[i0]; x1 = dR[i1]; x2 = dR[i2]; x3 = dR[i3];
        c1 = 0.5 * (x2 - x0); c2 = x0 - 2.5 * x1 + 2 * x2 - 0.5 * x3; c3 = 0.5 * (x3 - x0) + 1.5 * (x1 - x2);
        yr = ((c3 * f + c2) * f + c1) * f + x1;
      }
      L[i] += yl * a; R[i] += yr * a;
      pos += dir * rate; done += rate;
    }
    this.pos = pos; this.done = done; this.rate = rate; this.env = env; this.fade = fade; this.ctl = ctl;
  }
}

// Track bus after the slice voices: crush -> drive -> filter -> comb -> bass shelf -> tape -> vol/pan/sends.
// Runs on the track's merged params, so per-step locks colour everything from that step on.
const SM = (fs, ms) => 1 - Math.exp(-1 / (ms * 0.001 * fs));
class BreakBus {
  constructor(fs) {
    this.fs = fs;
    this.fL = new SVF(); this.fR = new SVF(); this.fOn = false; this.lc = -1; this.lres = -1; this.lmode = -1;
    this.cbL = new Float32Array(4096); this.cbR = new Float32Array(4096); this.cw = 0; this.clL = 0; this.clR = 0; this.cE = 0;
    this.tbL = new Float32Array(1024); this.tbR = new Float32Array(1024); this.tw = 0; this.wph = 0; this.fph = 0; this.tlL = 0; this.tlR = 0;
    this.hL = 0; this.hR = 0; this.hc = 0;
    this.bsL = 0; this.bsR = 0;
    this.k = SM(fs, 4);
    this.cIn = 0; this.tMix = 0; this.gL = 0; this.gR = 0; this.sD = 0; this.sR = 0; this.dg = 1; this.per = 400;
    this.idle = 0;
    this.bassA = 1 - Math.exp((-2 * Math.PI * 140) / fs);
  }
  reset() {
    this.fL.reset(); this.fR.reset(); this.cbL.fill(0); this.cbR.fill(0); this.clL = this.clR = this.cE = 0;
    this.tbL.fill(0); this.tbR.fill(0); this.bsL = this.bsR = 0; this.tlL = this.tlR = 0; this.hL = this.hR = 0;
  }
  // targets from params, once per render chunk
  target(p) {
    const fs = this.fs;
    const crush = p[BRK_BITS];
    this.q = crush > 0.01 ? Math.pow(2, 15 - crush * 12) : 0;
    this.hold = BP[13].map(p[13]);
    const dr = p[11];
    this.dgT = 1 + dr * dr * 24;
    this.dOn = dr > 0.005;
    this.mk = 1 / (1 + dr * 1.6);
    const mode = enumIndex(p[8], 3), cut = p[9], res = BP[10].map(p[10]);
    this.fOn = !(mode === 0 && cut > 0.995) || res > 0.12 && mode !== 0;
    if (this.fOn && (cut !== this.lc || res !== this.lres || mode !== this.lmode)) {
      const fc = BP[9].map(cut);
      this.fL.set(fc, res, fs, mode); this.fR.set(fc, res, fs, mode);
      this.lc = cut; this.lres = res; this.lmode = mode;
    }
    this.cInT = p[BRK_COMB];
    const hz = 440 * Math.pow(2, (BP[BRK_CTUNE].map(p[BRK_CTUNE]) - 69) / 12);
    this.perT = Math.min(4000, fs / hz);
    this.cFb = BP[16].map(p[16]);
    this.bassG = Math.pow(10, BP[18].map(p[18]) / 20) - 1;
    this.tT = p[19];
    const vol = BP[P_VOL].map(p[P_VOL]), pan = BP[P_PAN].map(p[P_PAN]);
    const a = ((pan + 1) * Math.PI) / 4;
    this.gLT = Math.cos(a) * vol * Math.SQRT2; this.gRT = Math.sin(a) * vol * Math.SQRT2;
    this.sDT = BP[P_DLY].map(p[P_DLY]) * vol; this.sRT = BP[P_REV].map(p[P_REV]) * vol;
  }
  // inL/inR hold the summed voices for [s, e); voicesOn: any slice still sounding
  process(inL, inR, L, R, DS, RS, s, e, p, voicesOn) {
    this.target(p);
    const fs = this.fs, k = this.k;
    if (voicesOn) this.idle = 0;
    else {
      this.idle += e - s;
      const tail = (this.cE > 1e-5 ? 2 : 0.12) * fs;
      if (this.idle > tail && this.tMix < 0.001) { this.cE = 0; return false; }
    }
    const q = this.q, hold = this.hold, dOn = this.dOn, mk = this.mk, fOn = this.fOn, fL = this.fL, fR = this.fR;
    const cbL = this.cbL, cbR = this.cbR, cFb = this.cFb, cInT = this.cInT, perT = this.perT;
    const tbL = this.tbL, tbR = this.tbR, tT = this.tT, bassA = this.bassA, bassG = this.bassG;
    const wInc = 0.55 / fs, fInc = 7.3 / fs;
    let cIn = this.cIn, tMix = this.tMix, gL = this.gL, gR = this.gR, sD = this.sD, sR = this.sR, dg = this.dg, per = this.per;
    let cw = this.cw, clL = this.clL, clR = this.clR, cE = this.cE, tw = this.tw, wph = this.wph, fph = this.fph;
    let tlL = this.tlL, tlR = this.tlR, hL = this.hL, hR = this.hR, hc = this.hc, bsL = this.bsL, bsR = this.bsR;
    const combOn = cInT > 0.001 || cIn > 0.0005 || cE > 1e-5;
    for (let i = s; i < e; i++) {
      let l = inL[i], r = inR[i];
      // sample-rate reduction and bit depth
      if (hold > 1) { if (hc <= 0) { hL = l; hR = r; hc = hold; } hc--; l = hL; r = hR; }
      if (q > 0) { l = Math.round(l * q) / q; r = Math.round(r * q) / q; }
      if (dOn) { dg += (this.dgT - dg) * k; l = tanh(l * dg) * mk; r = tanh(r * dg) * mk; }
      if (fOn) { l = fL.run(l); r = fR.run(r); }
      if (combOn) {
        cIn += (cInT - cIn) * k; per += (perT - per) * k;
        let rp = cw - per; if (rp < 0) rp += 4096;
        const ri = rp | 0, fr = rp - ri, rj = (ri + 1) & 4095;
        const dl = cbL[ri] + (cbL[rj] - cbL[ri]) * fr, dr = cbR[ri] + (cbR[rj] - cbR[ri]) * fr;
        clL += (dl - clL) * 0.55; clR += (dr - clR) * 0.55;
        cbL[cw] = tanh(l * cIn * 0.6 + clL * cFb); cbR[cw] = tanh(r * cIn * 0.6 + clR * cFb);
        cw = (cw + 1) & 4095;
        const dry = 1 - cIn * 0.55;
        l = l * dry + clL * 1.1; r = r * dry + clR * 1.1;
        const ae = Math.abs(clL) + Math.abs(clR);
        cE = ae > cE ? ae : cE * 0.9995;
      }
      if (bassG !== 0) { bsL += (l - bsL) * bassA; bsR += (r - bsR) * bassA; l += bsL * bassG; r += bsR * bassG; }
      // tape: wow + flutter through a short modulated delay, saturation, softer top
      tMix += (tT - tMix) * k;
      tbL[tw] = l; tbR[tw] = r;
      if (tMix > 0.0005) {
        wph += wInc; if (wph >= 1) wph -= 1;
        fph += fInc; if (fph >= 1) fph -= 1;
        const dly = 200 + tMix * (150 * sinc(wph) + 14 * sinc(fph));
        let rp = tw - dly; if (rp < 0) rp += 1024;
        const ri = rp | 0, fr = rp - ri, rj = (ri + 1) & 1023;
        let wl = tbL[ri] + (tbL[rj] - tbL[ri]) * fr, wr = tbR[ri] + (tbR[rj] - tbR[ri]) * fr;
        const sat = 1 + tMix * 2.5, inv = 1 / (1 + tMix * 1.2), lpk = 1 - tMix * 0.72;
        wl = tanh(wl * sat) * inv; wr = tanh(wr * sat) * inv;
        tlL += (wl - tlL) * lpk; tlR += (wr - tlR) * lpk;
        l += (tlL - l) * tMix; r += (tlR - r) * tMix;
      }
      tw = (tw + 1) & 1023;
      gL += (this.gLT - gL) * k; gR += (this.gRT - gR) * k; sD += (this.sDT - sD) * k; sR += (this.sRT - sR) * k;
      L[i] += l * gL; R[i] += r * gR;
      const m = (l + r) * 0.5;
      DS[i] += m * sD; RS[i] += m * sR;
    }
    this.cIn = cIn; this.tMix = tMix; this.gL = gL; this.gR = gR; this.sD = sD; this.sR = sR; this.dg = dg; this.per = per;
    this.cw = cw; this.clL = Math.abs(clL) < 1e-20 ? 0 : clL; this.clR = Math.abs(clR) < 1e-20 ? 0 : clR; this.cE = cE;
    this.tw = tw; this.wph = wph; this.fph = fph;
    this.tlL = tlL; this.tlR = tlR; this.hL = hL; this.hR = hR; this.hc = hc; this.bsL = bsL; this.bsR = bsR;
    return true;
  }
}

// ---------- CANOPY: wavetable chord synth ----------
const CHORD_VOICES = 12;
const CHORD_GAIN = 0.2;
const WTN = WT_SIZE, WTF = WT_SIZE + 1;
const CCTL = 32;

class WTVoice {
  constructor() {
    this.active = false; this.stage = 0; this.level = 0; this.gid = -1; this.note = 60; this.age = 0;
    this.pa = 0; this.pb = 0; this.ps = 0; this.ia = 0; this.ib = 0; this.is = 0; this.lvl = 0;
    this.menv = 0; this.fenv = 0; this.mpos = 0;
    this.a1 = 0; this.b1 = 0; this.a2 = 0; this.b2 = 0; // two SVF stages (ic1, ic2)
    this.vel = 1; this.pl = 1; this.pr = 1; this.bass = false; this.kill = 0;
  }
}

class ChordSynth {
  constructor(fs, tables) {
    this.fs = fs; this.tables = tables;
    this.v = Array.from({ length: CHORD_VOICES }, () => new WTVoice());
    this.clock = 0;
    this.lph = 0; this.lInc = 0;
    this.cbL = new Float32Array(2048); this.cbR = new Float32Array(2048); this.cw = 0; this.cph = 0;
    this.k = SM(fs, 5);
    this.gL = 0; this.gR = 0; this.sD = 0; this.sR = 0; this.ch = 0; this.dg = 1;
    this.idle = 0;
    this.apply(CP.map((x) => x.def));
  }
  apply(p) {
    const fs = this.fs;
    this.T = this.tables[enumIndex(p[0], 8)];
    this.morph = p[1];
    this.menvAmt = CP[2].map(p[2]);
    this.mCoef = Math.exp((-6.9 * CCTL) / (CP[3].map(p[3]) * fs));
    this.mlfo = p[4];
    this.mrate = CP[5].map(p[5]);
    this.det = CP[6].map(p[6]);
    this.spread = p[7];
    this.ftype = enumIndex(p[8], 4);
    this.cut = CP[9].map(p[9]);
    this.res = p[10];
    this.fenvAmt = CP[11].map(p[11]);
    this.fCoef = Math.exp((-6.9 * CCTL) / (CP[12].map(p[12]) * fs));
    const dr = p[13];
    this.dgT = 1 + dr * dr * 14; this.dOn = dr > 0.005; this.mk = 1 / (1 + dr * 1.2);
    this.chT = p[14];
    this.sub = p[15] * 0.9;
    this.aStep = 1 / (CP[16].map(p[16]) * fs);
    this.dCoef = Math.exp(-6.9 / (CP[17].map(p[17]) * fs));
    this.sus = p[18];
    this.rCoef = Math.exp(-6.9 / (CP[19].map(p[19]) * fs));
    const vol = CP[P_VOL].map(p[P_VOL]), pan = CP[P_PAN].map(p[P_PAN]);
    const a = ((pan + 1) * Math.PI) / 4;
    this.gLT = Math.cos(a) * vol * Math.SQRT2; this.gRT = Math.sin(a) * vol * Math.SQRT2;
    this.sDT = CP[P_DLY].map(p[P_DLY]) * vol; this.sRT = CP[P_REV].map(p[P_REV]) * vol;
  }
  // pos: -1..1 stereo position, bass: lowest note of the chord (gets the sub)
  noteOn(note, vel, gid, pos, bass) {
    let v = null, best = -1;
    for (const x of this.v) if (!x.active) { v = x; break; }
    if (!v) { // steal: the oldest releasing voice, else the oldest
      for (const x of this.v) { const sc = (x.stage === 3 ? 1e9 : 0) + (this.clock - x.age); if (sc > best) { best = sc; v = x; } }
    }
    const fs = this.fs;
    const hz = 440 * Math.pow(2, (note - 69) / 12);
    const dr = Math.pow(2, this.det / 2400);
    v.ia = (hz / dr) / fs; v.ib = (hz * dr) / fs; v.is = hz / (2 * fs);
    v.lvl = wtLevel(hz * dr * 1.02, fs);
    if (!v.active) {
      v.pa = Math.random(); v.pb = v.pa; v.ps = 0; v.level = 0;
      v.a1 = v.b1 = v.a2 = v.b2 = 0;
      v.mpos = -1;
    }
    v.note = note; v.gid = gid; v.vel = vel; v.age = this.clock++;
    const ang = ((1 + Math.max(-1, Math.min(1, pos * this.spread))) * Math.PI) / 4;
    v.pl = Math.cos(ang) * Math.SQRT2; v.pr = Math.sin(ang) * Math.SQRT2;
    v.bass = bass; v.kill = 0;
    v.menv = 1; v.fenv = 1;
    v.stage = 1; v.active = true;
    this.idle = 0;
  }
  release(gid) {
    for (const v of this.v) if (v.active && v.gid === gid && v.stage !== 3) v.stage = 3;
  }
  releaseAll() { for (const v of this.v) if (v.active) v.stage = 3; }
  kill(ms) {
    const st = 1 / Math.max(1, ms * 0.001 * this.fs);
    for (const v of this.v) if (v.active) v.kill = Math.max(v.kill, st);
  }
  anyActive() { for (const v of this.v) if (v.active) return true; return false; }
  // voices into tL/tR, then drive + chorus into the mix
  render(tL, tR, L, R, DS, RS, s, e, stepLen) {
    const fs = this.fs;
    const live = this.anyActive();
    if (!live) {
      this.idle += e - s;
      if (this.idle > fs * 0.1) { this.lph = (this.lph + (e - s) / (this.mrate * stepLen)) % 1; return; }
    } else this.idle = 0;
    const lInc = 1 / (this.mrate * stepLen);
    const T = this.T, ftype = this.ftype, sub = this.sub;
    const k1 = 2 - 2 * Math.min(0.985, this.res * (ftype === 0 ? 0.55 : 1));
    const k2 = 2 - 2 * Math.min(0.985, this.res);
    const aStep = this.aStep, dCoef = this.dCoef, sus = this.sus, rCoef = this.rCoef;
    for (let b = s; b < e; b += CCTL) {
      const be = Math.min(e, b + CCTL), n = be - b;
      this.lph += lInc * n; if (this.lph >= 1) this.lph -= Math.floor(this.lph);
      const lfo = (this.lph < 0.5 ? 4 * this.lph - 1 : 3 - 4 * this.lph) * this.mlfo * 0.5;
      for (const v of this.v) {
        if (!v.active) continue;
        // control rate: morph target, filter coefficients
        let m = this.morph + this.menvAmt * v.menv + lfo;
        m = m < 0 ? 0 : m > 1 ? 1 : m;
        const mt = m * (WT_FRAMES - 1.0001);
        if (v.mpos < 0) v.mpos = mt;
        const dm = (mt - v.mpos) / n;
        v.menv *= this.mCoef;
        let fc = this.cut * Math.pow(2, this.fenvAmt * v.fenv * (0.4 + 0.6 * v.vel) + 0.5 * (v.note - 60) / 12);
        v.fenv *= this.fCoef;
        if (fc > fs * 0.45) fc = fs * 0.45; else if (fc < 20) fc = 20;
        const g = Math.tan((Math.PI * fc) / fs);
        const A1 = 1 / (1 + g * (g + k1)), A2 = g * A1, A3 = g * A2;
        const B1 = 1 / (1 + g * (g + k2)), B2 = g * B1, B3 = g * B2;
        const tab = T[v.lvl];
        const ia = v.ia, ib = v.ib, is = v.is, subG = v.bass ? sub : 0;
        const amp = CHORD_GAIN * (0.25 + 0.75 * v.vel);
        const gl = amp * v.pl, gr = amp * v.pr, ks = v.kill;
        let pa = v.pa, pb = v.pb, ps = v.ps, mpos = v.mpos, level = v.level, stage = v.stage;
        let a1 = v.a1, b1 = v.b1, a2 = v.a2, b2 = v.b2;
        for (let i = b; i < be; i++) {
          if (stage === 1) { level += aStep; if (level >= 1) { level = 1; stage = 2; } }
          else if (stage === 2) level = sus + (level - sus) * dCoef;
          else { level *= rCoef; if (level < 0.0002) { stage = 0; v.active = false; break; } }
          if (ks > 0) { level -= ks; if (level <= 0) { stage = 0; v.active = false; break; } }
          mpos += dm;
          const f0 = mpos | 0, fr = mpos - f0, o0 = f0 * WTF, o1 = o0 + WTF;
          pa += ia; if (pa >= 1) pa -= 1;
          pb += ib; if (pb >= 1) pb -= 1;
          let x = pa * WTN, ii = x | 0, ff = x - ii;
          let u = tab[o0 + ii], w = tab[o1 + ii];
          const sa = u + (tab[o0 + ii + 1] - u) * ff, sa2 = w + (tab[o1 + ii + 1] - w) * ff;
          x = pb * WTN; ii = x | 0; ff = x - ii;
          u = tab[o0 + ii]; w = tab[o1 + ii];
          const sb = u + (tab[o0 + ii + 1] - u) * ff, sb2 = w + (tab[o1 + ii + 1] - w) * ff;
          let y = ((sa + (sa2 - sa) * fr) + (sb + (sb2 - sb) * fr)) * 0.7;
          if (subG > 0) { ps += is; if (ps >= 1) ps -= 1; y += sinc(ps) * subG * 0.5; }
          // filter: stage 1 (LP / BP / HP), stage 2 LP for LP24
          let v3 = y - b1;
          let v1 = A1 * a1 + A2 * v3, v2 = b1 + A2 * a1 + A3 * v3;
          a1 = 2 * v1 - a1; b1 = 2 * v2 - b1;
          let o = ftype === 1 ? v2 : ftype === 2 ? v1 : ftype === 3 ? y - k1 * v1 - v2 : v2;
          if (ftype === 0) {
            v3 = o - b2;
            v1 = B1 * a2 + B2 * v3; v2 = b2 + B2 * a2 + B3 * v3;
            a2 = 2 * v1 - a2; b2 = 2 * v2 - b2;
            o = v2;
          }
          o *= level;
          tL[i] += o * gl; tR[i] += o * gr;
        }
        v.pa = pa; v.pb = pb; v.ps = ps; v.mpos = mpos; v.level = level; v.stage = stage;
        v.a1 = Math.abs(a1) < 1e-20 ? 0 : a1; v.b1 = Math.abs(b1) < 1e-20 ? 0 : b1;
        v.a2 = Math.abs(a2) < 1e-20 ? 0 : a2; v.b2 = Math.abs(b2) < 1e-20 ? 0 : b2;
      }
    }
    // bus: drive, chorus, vol/pan/sends
    const k = this.k, cbL = this.cbL, cbR = this.cbR, dOn = this.dOn, mk = this.mk;
    const cInc = 0.43 / fs;
    let gL = this.gL, gR = this.gR, sD = this.sD, sR = this.sR, ch = this.ch, dg = this.dg, cw = this.cw, cph = this.cph;
    const base = 0.011 * fs, dep = 0.0035 * fs;
    for (let i = s; i < e; i++) {
      let l = tL[i], r = tR[i];
      if (dOn) { dg += (this.dgT - dg) * k; l = tanh(l * dg) * mk; r = tanh(r * dg) * mk; }
      ch += (this.chT - ch) * k;
      cbL[cw] = l; cbR[cw] = r;
      if (ch > 0.001) {
        cph += cInc; if (cph >= 1) cph -= 1;
        let rp = cw - (base + dep * sinc(cph)); if (rp < 0) rp += 2048;
        let ri = rp | 0, fr = rp - ri;
        const wl = cbL[ri] + (cbL[(ri + 1) & 2047] - cbL[ri]) * fr;
        rp = cw - (base + dep * sinc(cph + 0.25)); if (rp < 0) rp += 2048;
        ri = rp | 0; fr = rp - ri;
        const wr = cbR[ri] + (cbR[(ri + 1) & 2047] - cbR[ri]) * fr;
        const dry = 1 - ch * 0.35;
        l = l * dry + wr * ch * 0.6; r = r * dry + wl * ch * 0.6;
      }
      cw = (cw + 1) & 2047;
      gL += (this.gLT - gL) * k; gR += (this.gRT - gR) * k; sD += (this.sDT - sD) * k; sR += (this.sRT - sR) * k;
      L[i] += l * gL; R[i] += r * gR;
      const m = (l + r) * 0.5;
      DS[i] += m * sD; RS[i] += m * sR;
    }
    this.gL = gL; this.gR = gR; this.sD = sD; this.sR = sR; this.ch = ch; this.dg = dg; this.cw = cw; this.cph = cph;
  }
}

// Plays a chord with the track's FEEL: all at once, strummed, arpeggiated or humanised.
// Times are absolute sample frames; `next` is the time of the earliest pending event.
class ChordPlayer {
  constructor(fs) {
    this.fs = fs;
    this.ev = []; // pending note-ons: { t, n, v, pos, bass }
    this.gid = 0; this.cur = -1; this.live = -1; this.seq = -1;
    this.arp = null; this.arpT = Infinity; this.offT = Infinity; this.offG = -1;
    this.alt = 0;
    this.next = Infinity;
  }
  calc() {
    let t = this.ev.length ? this.ev[0].t : Infinity;
    if (this.arp && this.arpT < t) t = this.arpT;
    if (this.offT < t) t = this.offT;
    this.next = t;
  }
  stop(syn) {
    this.ev.length = 0; this.arp = null; this.arpT = Infinity;
    if (this.offG >= 0) syn.release(this.offG);
    this.offT = Infinity; this.offG = -1;
    if (this.cur >= 0) syn.release(this.cur);
    this.cur = -1; this.live = -1; this.seq = -1;
    this.calc();
  }
  // notes ascending; order: as placed on the pad (for PLACED arps)
  start(syn, p, notes, order, vel, t0, stepLen, live) {
    this.stop(syn);
    if (!notes || !notes.length) return -1;
    const gid = ++this.gid;
    this.cur = gid;
    if (live) this.live = gid; else this.seq = gid;
    const fs = this.fs, nn = notes.length;
    // bass in the centre, the rest alternating left/right and widening upwards
    const posOf = (k) => (nn < 2 || k === 0 ? 0 : (k & 1 ? -1 : 1) * (0.35 + (0.65 * k) / (nn - 1)));
    const feel = enumIndex(p[CH_FEEL], 4);
    if (feel === 2) {
      const mode = enumIndex(p[27], 5), octs = enumIndex(p[29], 4) + 1;
      const src = mode === 4 && order && order.length ? order : notes;
      let seq = [];
      for (let o = 0; o < octs; o++) for (const n of src) seq.push(n + 12 * o);
      if (mode === 1) seq.reverse();
      else if (mode === 2 && seq.length > 2) seq = seq.concat(seq.slice(1, -1).reverse());
      this.arp = { seq, i: 0, rnd: mode === 3, vel, gate: CP[30].map(p[30]), step: CP[28].map(p[28]) * stepLen, lo: notes[0] };
      this.arpT = t0;
    } else {
      const ord = notes.map((n, k) => k);
      let gap = 0;
      if (feel === 1) {
        const dir = enumIndex(p[26], 3);
        const down = dir === 1 || (dir === 2 && (this.alt++ & 1));
        if (down) ord.reverse();
        gap = (strumMs(CP[25].map(p[25])) * 0.001 * fs);
      }
      const ht = feel === 3 ? enumIndex(p[31], 6) * 0.016 * fs : 0;
      const hv = feel === 3 ? enumIndex(p[32], 6) * (12 / 127) : 0;
      ord.forEach((k, j) => {
        let v = vel;
        if (hv) v = Math.max(0.05, Math.min(1, v + (Math.random() * 2 - 1) * hv));
        this.ev.push({ t: t0 + j * gap + (ht ? Math.random() * ht : 0), n: notes[k], v, pos: posOf(k), bass: k === 0 });
      });
      if (ht) this.ev.sort((a, b) => a.t - b.t);
    }
    this.calc();
    return gid;
  }
  // the chord's gate ended (seq) or its pad was lifted (live)
  end(syn, gid) {
    if (gid < 0 || gid !== this.cur) return;
    this.ev.length = 0; this.arp = null; this.arpT = Infinity;
    syn.release(gid);
    this.cur = -1;
    this.calc();
  }
  // run the earliest pending event
  run(syn) {
    const t = this.next;
    if (this.offT <= t) {
      syn.release(this.offG);
      this.offT = Infinity; this.offG = -1;
    } else if (this.ev.length && this.ev[0].t <= t) {
      const e = this.ev.shift();
      syn.noteOn(e.n, e.v, this.cur, e.pos, e.bass);
    } else if (this.arp) {
      const a = this.arp;
      const n = a.rnd ? a.seq[(Math.random() * a.seq.length) | 0] : a.seq[a.i % a.seq.length];
      a.i++;
      const g = ++this.gid;
      syn.noteOn(n, a.vel, g, a.seq.length > 1 ? (((a.i * 0.618) % 1) * 2 - 1) * 0.6 : 0, n === a.lo);
      this.offG = g; this.offT = this.arpT + Math.max(64, a.step * a.gate);
      this.arpT += a.step;
    }
    this.calc();
  }
}


// ---------- TAFFY: time-stretch voice ----------
// The region START..END of the sample is spread over BARS bars of song time (the "timeline", u = 0..1).
// Output is built from overlapping grains read around the timeline's source position:
//   SMOOTH  pitch-synchronous grains (from the analysed pitch) aligned by correlation: clean, keeps formants
//   JUNGLE  fixed cycles with short crossfades, no alignment: the buzzy cyclic stretch of old samplers
//   WERP    grains locked to a beat grid: transients stay on the beat, slow-downs repeat, speed-ups skip
//   CLOUD   dense random grains around the position: smeared, airy
const SP = PARAMS[STRETCH];
const NG = 12; // grains per voice
const ST_GAIN = 0.85;
const STCTL = 64;
class StretchVoice {
  constructor(fs) {
    this.fs = fs; this.active = false;
    this.gPos = new Float64Array(NG); this.gStart = new Float64Array(NG); this.gRate = new Float64Array(NG); this.gAge = new Float64Array(NG);
    this.gLen = new Float64Array(NG); this.gFade = new Float64Array(NG); this.gWin = new Uint8Array(NG);
    this.gPanL = new Float32Array(NG); this.gPanR = new Float32Array(NG); this.gOn = new Uint8Array(NG);
    this.fL = new SVF(); this.fR = new SVF(); this.fOn = false; this.lt = -9;
    this.env = 0; this.gate = false; this.ctl = 0;
    this.semis = 0; this.corr = 0; this.glideK = 1; this.fadeStep = 0; this.fade = 1;
    this.gL = 0; this.gR = 0; this.sD = 0; this.sR = 0; this.dg = 1;
  }
  // smp: { L, R, n, sr, f0, hop }; u0: timeline start (0..1); p: merged params
  start(smp, p, vel, u0, harm) {
    this.smp = smp;
    this.u = u0 - Math.floor(u0);
    this.vel = 0.25 + 0.75 * vel;
    this.gOn.fill(0);
    this.next = 0; this.prev = -1; this.wBeat = -1;
    this.env = 0; this.gate = true; this.active = true; this.fade = 1; this.fadeStep = 0;
    this.fL.reset(); this.fR.reset();
    this.ctl = 0;
    this.update(p, harm, true);
    this.semis = this.semisT;
    this.corr = 0;
  }
  update(p, harm, first) {
    const fs = this.fs;
    this.algo = enumIndex(p[ST_ALGO], 4);
    this.bars = SP[ST_BARS_P].map(p[ST_BARS_P]);
    let a = p[ST_START], b = p[ST_END];
    if (b < a) { const t = a; a = b; b = t; }
    if (b - a < 0.002) b = Math.min(1, a + 0.002);
    this.ra = a; this.rb = b;
    this.from = SP[ST_FROM].map(p[ST_FROM]);
    this.semisT = SP[ST_PITCH].map(p[ST_PITCH]) + SP[ST_FINE].map(p[ST_FINE]) / 100;
    this.grain = SP[ST_GRAIN].map(p[ST_GRAIN]);
    this.tex = p[ST_TEXT];
    this.skew = Math.pow(2, -SP[ST_SKEW].map(p[ST_SKEW]) * 1.6);
    this.beat = ST_BEATS[enumIndex(p[ST_BEAT], 4)];
    this.rev = enumIndex(p[ST_REV], 2) === 1;
    this.tune = p[ST_TUNE];
    this.tuneK = 1 - Math.exp(-STCTL / (SP[ST_SPEED].map(p[ST_SPEED]) * fs));
    const src = enumIndex(p[ST_SRC], 3);
    if (src === 2) this.mask = 4095;
    else if (src === 1 && harm) this.mask = harm;
    else {
      const key = enumIndex(p[ST_KEY], 12), iv = SCALE_IVS[enumIndex(p[ST_SCALE], SCALE_IVS.length)];
      let m = 0;
      for (const x of iv) m |= 1 << ((key + x) % 12);
      this.mask = m;
    }
    this.atk = 1 / Math.max(1, SP[ST_ATK].map(p[ST_ATK]) * fs);
    this.relC = Math.exp(-6.9 / (SP[ST_REL].map(p[ST_REL]) * fs));
    this.glideK = 1 - Math.exp(-STCTL / (SP[ST_GLIDE].map(p[ST_GLIDE]) * fs));
    this.form = Math.pow(2, SP[ST_FORM].map(p[ST_FORM]) * 0.6);
    const tone = p[ST_TONE];
    const tv = Math.abs(tone - 0.5) < 0.02 ? 0 : tone < 0.5 ? -1 : 1;
    this.fOn = tv !== 0;
    if (this.fOn && tone !== this.lt) {
      if (tv < 0) { const fc = expMap(tone * 2, 150, 20000); this.fL.set(fc, 0.12, fs, 0); this.fR.set(fc, 0.12, fs, 0); }
      else { const fc = expMap((tone - 0.5) * 2, 20, 6000); this.fL.set(fc, 0.12, fs, 2); this.fR.set(fc, 0.12, fs, 2); }
      this.lt = tone;
    }
    const dr = p[ST_DRIVE];
    this.dOn = dr > 0.005; this.dgT = 1 + dr * dr * 16; this.mk = 1 / (1 + dr * 1.4);
    const vol = SP[P_VOL].map(p[P_VOL]) * ST_GAIN, pan = SP[P_PAN].map(p[P_PAN]);
    const an = ((pan + 1) * Math.PI) / 4;
    this.gLT = Math.cos(an) * vol * Math.SQRT2; this.gRT = Math.sin(an) * vol * Math.SQRT2;
    this.sDT = SP[P_DLY].map(p[P_DLY]) * vol; this.sRT = SP[P_REV].map(p[P_REV]) * vol;
    if (first) { this.gL = this.gLT; this.gR = this.gRT; this.sD = this.sDT; this.sR = this.sRT; this.dg = this.dgT; }
  }
  release() { this.gate = false; }
  fadeOut(ms) { if (this.active) this.fadeStep = Math.max(this.fadeStep, 1 / Math.max(1, ms * 0.001 * this.fs)); }
  // source frame of timeline position u
  srcAt(u) {
    let x = u <= 0 ? 0 : Math.pow(u, this.skew);
    if (this.rev) x = 1 - x;
    return (this.ra + (this.rb - this.ra) * x) * (this.smp.n - 1);
  }
  f0At(pos) {
    const f = this.smp.f0;
    if (!f) return 0;
    const k = Math.round(pos / this.smp.hop);
    return k >= 0 && k < f.length ? f[k] : 0;
  }
  // best start near `cand` to continue the waveform at `ref` (both source frames)
  align(ref, cand, range, win) {
    const d = this.smp.L, last = this.smp.n - 1;
    const N = Math.min(160, Math.max(16, win || range)) | 0;
    let best = cand, bs = -Infinity;
    const r0 = Math.round(ref), c0 = Math.round(cand);
    if (r0 < 0 || r0 + 2 * N > last) return cand;
    const st = range > 60 ? 2 : 1;
    for (let o = -range; o <= range; o += st) {
      const c = c0 + o;
      if (c < 0 || c + 2 * N > last) continue;
      let s = 0;
      for (let k = 0; k < 2 * N; k += 4) s += d[r0 + k] * d[c + k];
      if (s > bs) { bs = s; best = c; }
    }
    return best;
  }
  spawn(pos, rate, len, fade, win, panL, panR) {
    let k = -1;
    for (let i = 0; i < NG; i++) if (!this.gOn[i]) { k = i; break; }
    if (k < 0) { // steal the oldest relative to its length
      let mx = -1;
      for (let i = 0; i < NG; i++) { const a = this.gAge[i] / this.gLen[i]; if (a > mx) { mx = a; k = i; } }
    }
    this.gOn[k] = 1; this.gPos[k] = pos; this.gStart[k] = pos; this.gRate[k] = rate; this.gAge[k] = 0; this.gLen[k] = Math.max(8, len);
    this.gFade[k] = Math.max(1, fade); this.gWin[k] = win; this.gPanL[k] = panL; this.gPanR[k] = panR;
    this.prev = k;
    return k;
  }
  // a new grain is due: where and how, per algorithm
  emit(ratio, srcRate, spb) {
    const fs = this.fs, sr = this.smp.sr, dir = this.rev ? -1 : 1;
    const pos = this.srcAt(this.u);
    switch (this.algo) {
      case 0: { // SMOOTH
        const f0 = this.f0At(pos);
        const pk = this.prev, prevOn = pk >= 0 && this.gOn[pk];
        if (f0 > 0) {
          // pitch-synchronous: grains two periods long, one per output period, each starting a whole number of
          // source periods from the last one (same point in the wave), so the spacing sets the pitch
          const P = sr / f0; // source period
          const rg = this.form * srcRate * dir;
          const hop = (P / srcRate) / ratio; // output period
          let lenS = 2 * P;
          if (lenS / Math.abs(rg) < 2 * hop) lenS = 2 * hop * Math.abs(rg);
          const want = pos - (lenS / 2) * dir;
          let start = want;
          if (prevOn && this.gWin[pk] === 0) {
            const ref = this.gStart[pk];
            const kk = Math.round((want - ref) / P);
            start = this.align(ref, ref + kk * P, Math.max(2, Math.round(P * 0.12)), P * 0.6);
          }
          this.spawn(start, rg, lenS / Math.abs(rg), 0, 0, 1, 1);
          this.next = Math.max(1, hop);
        } else {
          const ref = prevOn ? this.gPos[pk] : pos;
          const len = this.grain * fs * 0.6;
          const rg = srcRate * ratio * dir;
          const start = prevOn ? this.align(ref, pos, Math.round(0.004 * sr)) : pos;
          this.spawn(start, rg, len, 0, 0, 1, 1);
          this.next = len / 2;
        }
        break;
      }
      case 1: { // JUNGLE: hard cycles
        const len = this.grain * fs;
        const fade = Math.max(24, len * (0.02 + this.tex * 0.48));
        this.spawn(pos, srcRate * ratio * dir, len, fade, 1, 1, 1);
        this.next = Math.max(8, len - fade);
        break;
      }
      case 2: { // WERP: beat-locked
        const T = this.bars * 4; // timeline length in beats
        const g = this.beat;
        const bt = this.u * T;
        const b0 = Math.floor(bt / g + 1e-6) * g;
        const segOut = Math.max(16, (b0 + g - bt) * spb);
        const fade = Math.max(32, (0.001 + this.tex * 0.02) * fs);
        const p0 = this.srcAt(b0 / T);
        // read from where the grid line sits in the sample, offset by how far into the cell we start
        const into = (bt - b0) * spb * srcRate * ratio * dir;
        this.spawn(p0 + into, srcRate * ratio * dir, segOut + fade, fade, 1, 1, 1);
        this.next = segOut;
        break;
      }
      default: { // CLOUD
        const len = this.grain * fs;
        const spread = this.tex * 0.25 * sr;
        const jitter = 1 + (noise() * this.tex * 0.012);
        const pan = noise() * this.tex * 0.8;
        this.spawn(pos + noise() * spread, srcRate * ratio * jitter * dir, len, 0, 0, Math.sqrt(1 - pan), Math.sqrt(1 + pan));
        this.next = len / 4;
      }
    }
  }
  control(spb) {
    // pitch glide, autotune
    this.semis += (this.semisT - this.semis) * this.glideK;
    let want = 0;
    if (this.tune > 0.005 && this.smp.f0) {
      const f0 = this.f0At(this.srcAt(this.u));
      if (f0 > 0) {
        const m = 69 + 12 * Math.log2(f0 / 440) + this.semis;
        const base = Math.floor(m);
        let best = 0, bd = 99;
        for (let o = -6; o <= 7; o++) {
          const n = base + o;
          if (!(this.mask >> (((n % 12) + 12) % 12) & 1)) continue;
          const d = Math.abs(n - m);
          if (d < bd) { bd = d; best = n - m; }
        }
        want = best * Math.min(1, this.tune * 1.05);
        this.corr += (want - this.corr) * this.tuneK;
      }
    } else this.corr *= 0.9;
    this.ratio = Math.pow(2, (this.semis + this.corr) / 12);
    this.du = 1 / Math.max(64, this.bars * 4 * spb);
  }
  render(L, R, DS, RS, s, e, spb) {
    const sm = this.smp, dL = sm.L, dR = sm.R, last = sm.n - 1, stereo = dL !== dR;
    const srcRate = sm.sr / this.fs;
    const k = 0.003;
    let env = this.env, fade = this.fade, u = this.u;
    for (let i = s; i < e; i++) {
      if (--this.ctl <= 0) { this.ctl = STCTL; this.u = u; this.control(spb); }
      if (--this.next <= 0) { this.u = u; this.emit(this.ratio, srcRate, spb); }
      // grains
      let al = 0, ar = 0, ws = 0;
      for (let g = 0; g < NG; g++) {
        if (!this.gOn[g]) continue;
        const age = this.gAge[g], len = this.gLen[g];
        if (age >= len) { this.gOn[g] = 0; continue; }
        let w;
        if (this.gWin[g] === 0) w = 0.5 - 0.5 * sinc(age / len + 0.25);
        else { const f = this.gFade[g]; w = age < f ? age / f : age > len - f ? (len - age) / f : 1; }
        const pos = this.gPos[g];
        let ip = Math.floor(pos);
        const fr = pos - ip;
        let jp = ip + 1;
        if (ip < 0) ip = 0; else if (ip > last) ip = last;
        if (jp < 0) jp = 0; else if (jp > last) jp = last;
        const xl = dL[ip] + (dL[jp] - dL[ip]) * fr;
        const xr = stereo ? dR[ip] + (dR[jp] - dR[ip]) * fr : xl;
        al += xl * w * this.gPanL[g]; ar += xr * w * this.gPanR[g]; ws += w;
        this.gPos[g] = pos + this.gRate[g];
        this.gAge[g] = age + 1;
      }
      const nrm = 1 / (ws > 0.5 ? ws : 0.5 + (0.5 - ws) * 0.5);
      let l = al * nrm, r = ar * nrm;
      // timeline
      u += this.du;
      if (u >= 1) u -= 1;
      // envelope
      if (this.gate) { env += this.atk; if (env > 1) env = 1; } else { env *= this.relC; if (env < 1e-4) { this.active = false; break; } }
      if (this.fadeStep > 0) { fade -= this.fadeStep; if (fade <= 0) { this.active = false; break; } }
      const a = env * fade * this.vel;
      if (this.fOn) { l = this.fL.run(l); r = this.fR.run(r); }
      if (this.dOn) { this.dg += (this.dgT - this.dg) * k; l = tanh(l * this.dg) * this.mk; r = tanh(r * this.dg) * this.mk; }
      this.gL += (this.gLT - this.gL) * k; this.gR += (this.gRT - this.gR) * k;
      this.sD += (this.sDT - this.sD) * k; this.sR += (this.sRT - this.sR) * k;
      l *= a; r *= a;
      L[i] += l * this.gL; R[i] += r * this.gR;
      const m = (l + r) * 0.5;
      DS[i] += m * this.sD; RS[i] += m * this.sR;
    }
    this.env = env; this.fade = fade; this.u = u;
  }
}

// ---------- UNDERTOW: mono bass voice ----------
const BSP = PARAMS[BASS];
const BASS_GAIN = 0.5;
const BCTL = 16;
class BassVoice {
  constructor(fs) {
    this.fs = fs; this.active = false; this.gate = false;
    this.pa = 0; this.pb = 0.37; this.ps = 0; this.cur = 36; this.target = 36; this.gliding = false;
    this.stage = 0; this.level = 0; this.fEnv = 0; this.pEnv = 0;
    this.y1 = 0; this.y2 = 0; this.y3 = 0; this.y4 = 0; this.G = 0.3; this.ctl = 0; this.inc = 0;
    this.dcx = 0; this.dcy = 0; this.wph = 0; this.acc = 0; this.vel = 1;
    this.gl = 0; this.gr = 0; this.sd = 0; this.sr = 0;
  }
  apply(p) {
    const fs = this.fs;
    this.wave = enumIndex(p[0], 5);
    this.sub = p[1];
    this.subDiv = enumIndex(p[2], 2) ? 0.25 : 0.5;
    this.det = Math.pow(2, BSP[3].map(p[3]) / 1200);
    this.detOn = p[3] > 0.01;
    this.pAmt = BSP[4].map(p[4]);
    this.pCoef = Math.exp(-6.9 / (BSP[5].map(p[5]) * fs / BCTL));
    this.glideK = 1 - Math.exp((-4.6 * BCTL) / (BSP[6].map(p[6]) * fs));
    this.accAmt = p[7];
    this.ftype = enumIndex(p[8], 3);
    this.cut = BSP[9].map(p[9]);
    this.res = p[10];
    this.envMod = BSP[11].map(p[11]);
    this.fDec = BSP[12].map(p[12]);
    this.ktrk = p[13];
    this.aStep = 1 / (BSP[14].map(p[14]) * fs);
    this.dCoef = Math.exp(-6.9 / (BSP[15].map(p[15]) * fs));
    this.sus = p[16];
    this.rCoef = Math.exp(-6.9 / (BSP[17].map(p[17]) * fs));
    const dr = p[18];
    this.dg = 1 + dr * dr * 14; this.dirt = enumIndex(p[19], 3); this.dmk = 1 / (1 + dr * 1.2);
    this.wob = p[24];
    this.wRate = LFO_RATES[enumIndex(p[25], LFO_RATES.length)];
    const vol = BSP[P_VOL].map(p[P_VOL]) * BASS_GAIN, pan = BSP[P_PAN].map(p[P_PAN]);
    const a = ((pan + 1) * Math.PI) / 4;
    this.gl = Math.cos(a) * vol * Math.SQRT2; this.gr = Math.sin(a) * vol * Math.SQRT2;
    this.sd = BSP[P_DLY].map(p[P_DLY]) * vol; this.sr = BSP[P_REV].map(p[P_REV]) * vol;
    this.ctl = 0;
  }
  noteOn(note, vel, p, slide) {
    this.apply(p);
    this.target = note;
    const accent = vel >= 0.9;
    this.vel = 0.55 + 0.45 * vel;
    if (slide && this.gate && this.active) { this.gliding = true; return; }
    this.gliding = false;
    if (!this.active) { this.y1 = this.y2 = this.y3 = this.y4 = 0; this.level = 0; this.dcx = this.dcy = 0; this.pa = 0; this.ps = 0; }
    this.cur = note;
    this.acc = accent ? this.accAmt : 0;
    // 303 habit: accented notes get a snappier, brighter filter sweep
    this.fCoef = Math.exp(-6.9 * BCTL / ((this.fDec * (accent ? 0.6 : 1)) * this.fs));
    this.fEnv = 1; this.pEnv = 1;
    this.active = true; this.gate = true; this.stage = 1;
    this.wph = 0;
    this.ctl = 0;
  }
  noteOff() { if (this.gate) { this.gate = false; if (this.stage) this.stage = 3; } }
  control(stepLen) {
    if (this.cur !== this.target) {
      this.cur += (this.target - this.cur) * (this.gliding ? this.glideK : 1);
      if (Math.abs(this.cur - this.target) < 0.001) this.cur = this.target;
    }
    this.pEnv *= this.pCoef;
    this.fEnv *= this.fCoef;
    const n = this.cur + this.pAmt * this.pEnv;
    this.inc = (440 * Math.pow(2, (n - 69) / 12)) / this.fs;
    let oct = (this.envMod + this.acc * 2.5) * this.fEnv + (this.ktrk * (n - 48)) / 12;
    if (this.wob > 0.005) {
      this.wph += BCTL / (stepLen * this.wRate);
      this.wph -= Math.floor(this.wph);
      oct += this.wob * 3.2 * (0.5 - 0.5 * sinc(this.wph + 0.25)) - this.wob * 1.6;
    }
    let fc = this.cut * Math.pow(2, oct);
    if (fc > this.fs * 0.42) fc = this.fs * 0.42;
    if (fc < 20) fc = 20;
    const g = Math.tan((Math.PI * fc) / this.fs);
    this.G = g / (1 + g);
  }
  render(L, R, DS, RS, s, e, stepLen) {
    const wave = this.wave, sub = this.sub, subDiv = this.subDiv, det = this.det, detOn = this.detOn;
    const ft = this.ftype, k = this.res * (ft === 2 ? 2.2 : 4.15), comp = 1 + k * 0.4;
    const dg = this.dg, dirt = this.dirt, dmk = this.dmk;
    let pa = this.pa, pb = this.pb, ps = this.ps, y1 = this.y1, y2 = this.y2, y3 = this.y3, y4 = this.y4;
    let level = this.level, stage = this.stage, dcx = this.dcx, dcy = this.dcy;
    for (let i = s; i < e; i++) {
      if (--this.ctl <= 0) { this.ctl = BCTL; this.control(stepLen); }
      const inc = this.inc, G = this.G;
      if (stage === 1) { level += this.aStep; if (level >= 1) { level = 1; stage = 2; } }
      else if (stage === 2) level = this.sus + (level - this.sus) * this.dCoef;
      else if (stage === 3) { level *= this.rCoef; if (level < 0.00002) { level = 0; stage = 0; this.active = false; break; } }
      pa += inc; if (pa >= 1) pa -= 1;
      let x;
      switch (wave) {
        case 0: x = sinc(pa); break;
        case 1: x = pa < 0.5 ? 4 * pa - 1 : 3 - 4 * pa; break;
        case 2: x = 2 * pa - 1 - polyblep(pa, inc); break;
        case 3: { x = (pa < 0.5 ? 1 : -1) + polyblep(pa, inc); let t2 = pa + 0.5; if (t2 >= 1) t2 -= 1; x -= polyblep(t2, inc); break; }
        default: { x = (pa < 0.25 ? 1 : -1) + polyblep(pa, inc); let t2 = pa + 0.75; if (t2 >= 1) t2 -= 1; x -= polyblep(t2, inc); x += 0.5; }
      }
      if (detOn) {
        const ib = inc * det;
        pb += ib; if (pb >= 1) pb -= 1;
        x = (x + (wave === 0 ? sinc(pb) : wave === 1 ? (pb < 0.5 ? 4 * pb - 1 : 3 - 4 * pb) : 2 * pb - 1 - polyblep(pb, ib))) * 0.6;
      }
      ps += inc * subDiv; if (ps >= 1) ps -= 1;
      const sx = sinc(ps) * sub * 1.1;
      // ladder (sub stays out of it, clean and centred)
      const fbs = ft === 1 ? y3 : y4;
      const u = tanh(x * comp - k * fbs);
      let v = (u - y1) * G; const s1 = v + y1; y1 = s1 + v;
      v = (s1 - y2) * G; const s2 = v + y2; y2 = s2 + v;
      v = (s2 - y3) * G; const s3 = v + y3; y3 = s3 + v;
      v = (s3 - y4) * G; const s4 = v + y4; y4 = s4 + v;
      let f = ft === 0 ? s4 : ft === 1 ? s3 : s2;
      f += sx;
      f *= dg;
      if (dirt === 0) f = tanh(f);
      else if (dirt === 1) f = f > 1 ? 1 : f < -1 ? -1 : f;
      else f = sinc(f * 0.25);
      f *= dmk;
      const dy = f - dcx + 0.997 * dcy; dcx = f; dcy = dy;
      const y = dy * level * this.vel * (1 + this.acc * 0.35);
      L[i] += y * this.gl; R[i] += y * this.gr; DS[i] += y * this.sd; RS[i] += y * this.sr;
    }
    this.pa = pa; this.pb = pb; this.ps = ps; this.y1 = y1; this.y2 = y2; this.y3 = y3; this.y4 = y4;
    this.level = level; this.stage = stage; this.dcx = dcx; this.dcy = Math.abs(dcy) < 1e-20 ? 0 : dcy;
  }
}

class GrooveProcessor extends AudioWorkletProcessor {
  constructor() {
    super();
    const fs = sampleRate;
    this.fs = fs;
    this.frame = 0;
    this.playing = false;
    this.bpm = 120;
    this.swing = 0;
    this.beat = 0;
    this.master = { ...MASTER_DEFAULTS };
    this.tracks = [];
    for (let i = 0; i < NTRACKS; i++) {
      this.tracks.push({
        type: DRUM, params: new Float32Array(NP_MAX), merged: new Float32Array(NP_MAX),
        steps: [], length: 16, speed: 3, mute: true, choke: 0,
        idx: 0, next: 0, grid: 0, rLeft: 0, rNext: 0, rInt: 0, rStep: null, gateOff: Infinity,
        dv: [new DrumVoice(fs), new DrumVoice(fs)], dvi: 0, fm: new FMVoice(fs), lfo: new LFOs(), loops: 0,
        // RAZOR / CANOPY parts are made on first use
        bv: null, bvi: 0, bus: null, smp: null, slices: [], obpm: 120,
        cs: null, cp: null, chords: [], seqGid: -1,
        sv: null, svi: 0, fidx: 0, bs: null,
      });
    }
    // CANOPY wavetables: built once here, before any audio runs, so no chord track ever causes a dropout
    this.wt = buildWavetables();
    this.tL = new Float32Array(128); this.tR = new Float32Array(128);
    this.mixL = new Float32Array(128); this.mixR = new Float32Array(128);
    this.ds = new Float32Array(128); this.rs = new Float32Array(128);
    this.delay = new Delay(fs);
    this.reverb = new Reverb(fs);
    this.punch = new Punch(fs);
    this.dcL = 0; this.dcR = 0; this.dcxL = 0; this.dcxR = 0;
    this.env = 0;
    this.evTracks = []; this.evSteps = []; this.evTimes = []; this.wraps = [];
    this.peak = 0;
    this.harm = 0; // pitch classes of the chord playing on CANOPY (TAFFY autotune can follow it)
    this.applyMaster();
    this.port.onmessage = (e) => this.onMsg(e.data);
  }

  spb() { return (this.fs * 60) / this.bpm; }

  onMsg(m) {
    switch (m.t) {
      case 'project':
        this.bpm = m.bpm; this.swing = m.swing;
        Object.assign(this.master, m.master);
        this.applyMaster();
        m.tracks.forEach((tr, i) => this.setTrack(i, tr));
        break;
      case 'track': this.setTrack(m.i, m.track); break;
      case 'param': {
        const tr = this.tracks[m.i];
        tr.params[m.p] = m.v;
        tr.merged.set(tr.params);
        if (tr.type === FM) {
          tr.lfo.last.fill(NaN);
          if (tr.fm.active) tr.fm.apply(tr.merged);
        } else if (tr.type === CHORD && tr.cs) tr.cs.apply(tr.merged);
        else if (tr.type === STRETCH && tr.sv) { for (const v of tr.sv) if (v.active) v.update(tr.merged, this.harm); }
        else if (tr.type === BASS && tr.bs && tr.bs.active) tr.bs.apply(tr.merged);
        break;
      }
      case 'step': this.tracks[m.i].steps[m.s] = m.step; break;
      case 'meta': {
        const tr = this.tracks[m.i];
        tr.length = m.length; tr.speed = m.speed; tr.choke = m.choke;
        if (m.mute && !tr.mute) this.silenceTrack(tr, 12);
        tr.mute = m.mute;
        break;
      }
      case 'mutes':
        m.mutes.forEach((mu, i) => {
          const tr = this.tracks[i];
          if (mu && !tr.mute) this.silenceTrack(tr, 12);
          tr.mute = mu;
        });
        break;
      case 'transport':
        this.bpm = m.bpm; this.swing = m.swing;
        Object.assign(this.master, m.master);
        this.applyMaster();
        break;
      case 'play': this.start(); break;
      case 'stop': this.stop(); break;
      case 'preview': this.preview(m.i, m.note, m.vel, m.locks, m.sl, m.ch); break;
      case 'sample': {
        const tr = this.tracks[m.i];
        if (tr.bv) for (const v of tr.bv) v.fadeOut(4);
        if (tr.sv) for (const v of tr.sv) v.fadeOut(6);
        tr.smp = m.L ? { L: m.L, R: m.R || m.L, n: m.L.length, sr: m.sr || this.fs, f0: m.f0 || null, hop: m.hop || 256 } : null;
        break;
      }
      case 'slices': this.tracks[m.i].slices = m.slices; this.tracks[m.i].obpm = m.obpm || 120; break;
      case 'chords': this.tracks[m.i].chords = m.chords; break;
      case 'chordOn': {
        const tr = this.tracks[m.i];
        if (tr.type !== CHORD) break;
        this.ensure(tr, CHORD);
        const p = this.mergeLocks(tr, null);
        tr.cs.apply(p);
        this.harm = pcMask(m.notes);
        tr.cp.start(tr.cs, p, m.notes, m.order, m.vel ?? 0.85, this.frame, this.stepDur(tr), true);
        break;
      }
      case 'chordOff': {
        const tr = this.tracks[m.i];
        if (tr.cp) tr.cp.end(tr.cs, tr.cp.live);
        break;
      }
      case 'fx': this.punch.set(m.i, m.on, m.x, m.y, this.beat, this.spb()); break;
    }
  }

  // allocate the voices a machine type needs
  ensure(tr, type) {
    if (type === BREAK && !tr.bv) {
      tr.bv = [new BreakVoice(this.fs), new BreakVoice(this.fs), new BreakVoice(this.fs)];
      tr.bus = new BreakBus(this.fs);
    } else if (type === CHORD && !tr.cs) {
      tr.cs = new ChordSynth(this.fs, this.wt);
      tr.cp = new ChordPlayer(this.fs);
    } else if (type === STRETCH && !tr.sv) {
      tr.sv = [new StretchVoice(this.fs), new StretchVoice(this.fs)];
    } else if (type === BASS && !tr.bs) tr.bs = new BassVoice(this.fs);
  }

  setTrack(i, d) {
    const tr = this.tracks[i];
    if (tr.type !== d.type) {
      this.silenceTrack(tr, 5);
      tr.fm.active = tr.fm.active && d.type === FM;
      if (tr.bs) tr.bs.active = tr.bs.active && d.type === BASS;
    }
    tr.type = d.type;
    this.ensure(tr, d.type);
    tr.params.set(d.params);
    tr.merged.set(tr.params);
    if (d.type === BREAK) { tr.slices = d.slices || []; tr.obpm = d.obpm || 120; }
    if (d.type === CHORD) { tr.chords = d.chords || []; tr.cs.apply(tr.merged); }
    tr.lfo.last.fill(NaN);
    tr.steps = d.steps;
    tr.length = d.length; tr.speed = d.speed; tr.choke = d.choke;
    if (d.mute && !tr.mute) this.silenceTrack(tr, 12);
    tr.mute = d.mute;
  }

  silenceTrack(tr, ms) {
    tr.dv[0].fadeOut(ms); tr.dv[1].fadeOut(ms);
    if (tr.fm.active) tr.fm.noteOff();
    if (tr.bv) for (const v of tr.bv) v.fadeOut(ms);
    if (tr.cs) { tr.cp.stop(tr.cs); tr.cs.kill(ms); }
    if (tr.sv) for (const v of tr.sv) v.fadeOut(ms);
    if (tr.bs) tr.bs.noteOff();
    tr.gateOff = Infinity;
  }

  applyMaster() {
    const m = this.master, fs = this.fs;
    const beats = DELAY_TIMES[Math.max(0, Math.min(DELAY_TIMES.length - 1, m.dTime | 0))];
    this.delay.target = Math.min(this.delay.size - 4, (beats * 60 * fs) / this.bpm);
    this.delay.fb = m.dFb * 0.92;
    this.delay.tone = 0.05 + m.dTone * m.dTone * 0.9;
    this.reverb.fb = 0.55 + m.rSize * 0.42;
    this.reverb.damp = 0.08 + m.rTone * m.rTone * 0.85;
    this.vol = m.vol * m.vol * 1.4;
    this.mdrive = 1 + m.drive * 3;
  }

  stepDur(tr) {
    return (this.fs * 60) / this.bpm / 4 / SPEEDS[tr.speed];
  }

  start() {
    const now = this.frame + 64;
    for (const tr of this.tracks) {
      tr.idx = 0; tr.grid = now; tr.next = now; tr.rLeft = 0; tr.loops = 0;
      tr.gateOff = Infinity;
      tr.lfo.reset();
    }
    this.beat = -64 / this.spb();
    this.playing = true;
  }

  stop() {
    this.playing = false;
    for (const tr of this.tracks) {
      tr.rLeft = 0;
      tr.fm.noteOff();
      if (tr.bs) tr.bs.noteOff();
      if (tr.sv) for (const v of tr.sv) v.release();
      tr.gateOff = Infinity;
      if (tr.cp && tr.cp.cur !== tr.cp.live) tr.cp.end(tr.cs, tr.cp.cur);
    }
  }

  mergeLocks(tr, locks) {
    const m = tr.merged;
    m.set(tr.params);
    if (locks) for (const k in locks) m[k] = locks[k];
    return m;
  }

  fire(ti, tr, st, dur, isRatchet, t0) {
    const p = this.mergeLocks(tr, st.locks || null);
    if (tr.type === BREAK) {
      const sl = tr.slices, n = sl.length;
      if (!tr.smp || !n) return;
      const k = st.sl < 0 ? -1 : ((st.sl | 0) % n + n) % n; // -1: the whole break (audition)
      const ring = enumIndex(p[17], 2) === 1;
      tr.bvi = (tr.bvi + 1) % 3;
      if (ring) tr.bv[tr.bvi].fadeOut(3);
      else for (const v of tr.bv) v.fadeOut(isRatchet ? 1.5 : 3);
      const tempo = enumIndex(p[BRK_FIT], 2) ? this.bpm / Math.max(30, tr.obpm) : 1;
      const s0 = k < 0 ? 0 : sl[k][0], s1 = k < 0 ? tr.smp.n : sl[k][1];
      tr.bv[tr.bvi].trigger(tr.smp, s0, s1, p, isRatchet ? st.vel * 0.85 : st.vel, tempo);
      return;
    }
    if (tr.type === CHORD) {
      const c = tr.chords[(st.ch | 0)] || tr.chords[0];
      tr.cs.apply(p);
      if (!c || !c.n || !c.n.length) return;
      this.harm = pcMask(c.n);
      tr.seqGid = tr.cp.start(tr.cs, p, c.n, c.o, isRatchet ? st.vel * 0.85 : st.vel, t0 ?? this.frame, this.stepDur(tr), false);
      tr.gateOff = dur;
      return;
    }
    if (tr.type === STRETCH) {
      if (!tr.smp) return;
      const old = tr.sv[tr.svi];
      old.fadeOut(isRatchet ? 3 : 10);
      tr.svi ^= 1;
      const v = tr.sv[tr.svi];
      v.fadeOut(3);
      const from = PARAMS[STRETCH][ST_FROM].map(p[ST_FROM]);
      // AUTO: read where the song is: step index over the timeline's length in steps
      const span = 16 * PARAMS[STRETCH][ST_BARS_P].map(p[ST_BARS_P]) * SPEEDS[tr.speed];
      const u0 = from >= 0 ? from : tr.fidx / span;
      v.start(tr.smp, p, isRatchet ? st.vel * 0.85 : st.vel, u0, this.harm);
      tr.gateOff = dur;
      return;
    }
    if (tr.type === BASS) {
      tr.bs.noteOn(st.note, isRatchet ? Math.min(st.vel, 0.85) : st.vel, p, !isRatchet && !!st.slide);
      tr.gateOff = dur;
      return;
    }
    if (tr.type === DRUM) {
      if (tr.choke) {
        for (let j = 0; j < NTRACKS; j++) {
          const o = this.tracks[j];
          if (j !== ti && o.choke === tr.choke) { o.dv[0].fadeOut(6); o.dv[1].fadeOut(6); }
        }
      }
      tr.dv[tr.dvi].fadeOut(3);
      tr.dvi ^= 1;
      tr.dv[tr.dvi].trigger(p, isRatchet ? st.vel * 0.82 : st.vel);
    } else {
      tr.lfo.onNote(p);
      tr.lfo.last.fill(NaN);
      tr.fm.noteOn(st.note, st.vel, p, !isRatchet && !!st.slide);
      tr.gateOff = dur;
    }
  }

  fillStep(tr, st) {
    // punch-in FILL: extra hits and rolls on drum tracks
    const pf = this.punch;
    if (!pf.on[15] || (tr.type !== DRUM && tr.type !== BREAK)) return st;
    const fx = pf.x[15], fy = pf.y[15];
    if (!st || !st.on) {
      if (Math.random() < fy * 0.55 * (tr.idx & 1 ? 0.65 : 1)) {
        return { on: 1, vel: 0.3 + Math.random() * 0.55, prob: 1, rat: Math.random() < fx * 0.6 ? 2 + ((Math.random() * 3 * fx) | 0) : 1, note: 60, len: 0.5, slide: 0, sl: (Math.random() * 64) | 0, ch: 0, locks: st ? st.locks : null };
      }
      return st;
    }
    if (Math.random() < fx * 0.6) return { ...st, prob: 1, rat: Math.min(4, 2 + ((Math.random() * 3 * fx) | 0)) };
    return st;
  }

  advance(ti, tr) {
    // trigger the step at tr.idx (time tr.next), then schedule the following one
    const len = Math.max(1, Math.min(tr.length, tr.steps.length));
    if (tr.idx >= len) tr.idx = 0;
    const D = this.stepDur(tr);
    let st = tr.steps[tr.idx];
    if (!tr.mute) st = this.fillStep(tr, st);
    const t0 = tr.next;
    if (st && st.on && !tr.mute && (st.prob >= 1 || Math.random() < st.prob)) {
      const rat = Math.max(1, st.rat | 0);
      let gate = st.len * D;
      tr.fidx = tr.idx;
      if (tr.type === FM || tr.type === BASS) {
        const nx = tr.steps[(tr.idx + 1) % len];
        if (nx && nx.on && nx.slide) gate = Math.max(gate, D * 1.08);
      }
      if (rat > 1) {
        const intv = D / rat;
        gate = Math.min(gate, intv * 0.85);
        tr.rLeft = rat - 1; tr.rInt = intv; tr.rNext = t0 + intv; tr.rStep = st; tr.rGate = gate;
      } else tr.rLeft = 0;
      this.fire(ti, tr, st, t0 + gate, false, t0);
      this.evTracks.push(ti); this.evSteps.push(tr.idx); this.evTimes.push(t0 / this.fs);
    } else {
      this.evTracks.push(ti); this.evSteps.push(-1 - tr.idx); this.evTimes.push(t0 / this.fs);
      // TAFFY: steps without a note still carry locks (the pitch lane): they change the held note from here on,
      // and the change holds until the next lock or the next note
      if (tr.type === STRETCH && st && st.locks && tr.sv && tr.sv[tr.svi].active && !tr.mute) {
        tr.sv[tr.svi].update(this.mergeLocks(tr, st && st.locks), this.harm);
      }
    }
    if (tr.type === FM) tr.lfo.onStep(tr.merged);
    tr.grid += D;
    tr.idx++;
    if (tr.idx >= len) {
      tr.idx = 0;
      tr.loops++;
      this.wraps.push(ti);
    }
    tr.next = tr.grid + ((tr.idx & 1) ? this.swing * 0.5 * D : 0);
  }

  nextEvent(tr) {
    let t = tr.gateOff;
    if (this.playing) {
      if (tr.next < t) t = tr.next;
      if (tr.rLeft > 0 && tr.rNext < t) t = tr.rNext;
    }
    if (tr.type === CHORD && tr.cp.next < t) t = tr.cp.next;
    return t;
  }

  fireDue(abs) {
    const lim = abs + 1, play = this.playing;
    for (let ti = 0; ti < NTRACKS; ti++) {
      const tr = this.tracks[ti];
      let guard = 0;
      const chord = tr.type === CHORD;
      while (guard++ < 64) {
        const tn = play ? tr.next : Infinity;
        const tq = play && tr.rLeft > 0 ? tr.rNext : Infinity;
        const tp = chord ? tr.cp.next : Infinity;
        if (tr.gateOff < lim && tr.gateOff <= tn && tr.gateOff <= tq && tr.gateOff <= tp) {
          tr.gateOff = Infinity;
          if (chord) tr.cp.end(tr.cs, tr.seqGid);
          else if (tr.type === STRETCH) { if (tr.sv) tr.sv[tr.svi].release(); }
          else if (tr.type === BASS) { if (tr.bs) tr.bs.noteOff(); }
          else tr.fm.noteOff();
        } else if (tp < lim && tp <= tn && tp <= tq) {
          tr.cp.run(tr.cs);
        } else if (tq < lim && tq <= tn) {
          tr.rLeft--;
          if (!tr.mute) this.fire(ti, tr, tr.rStep, tq + tr.rGate, true, tq);
          tr.rNext += tr.rInt;
        } else if (tn < lim) {
          this.advance(ti, tr);
        } else break;
      }
    }
  }

  preview(i, note, vel, locks, sl, ch) {
    const tr = this.tracks[i];
    const st = { on: 1, vel: vel ?? 0.9, note: note ?? 60, len: 1, slide: 0, sl: sl === -1 ? -1 : sl | 0, ch: ch | 0, locks: locks || null };
    if (tr.type === DRUM || tr.type === BREAK) this.fire(i, tr, st, 0, false);
    else {
      tr.fidx = 0;
      const len = tr.type === STRETCH ? 2.5 : tr.type === CHORD ? 0.6 : 0.35;
      this.fire(i, tr, st, this.frame + this.fs * len, false, this.frame);
    }
  }

  renderFM(tr, L, R, DS, RS, s, e) {
    const D = this.stepDur(tr);
    let i = s;
    while (i < e) {
      const j = Math.min(e, i + 32);
      tr.lfo.advance(tr.merged, (j - i) / D);
      if (tr.lfo.compute(tr.merged, tr.fm)) tr.fm.apply(tr.lfo.mod);
      tr.fm.render(L, R, DS, RS, i, j);
      i = j;
      if (!tr.fm.active) { if (i < e) tr.lfo.advance(tr.merged, (e - i) / D); break; }
    }
  }

  process(inputs, outputs) {
    const out = outputs[0];
    const L = out[0], R = out[1] || out[0];
    const n = L.length;
    if (this.mixL.length !== n) {
      this.mixL = new Float32Array(n); this.mixR = new Float32Array(n);
      this.ds = new Float32Array(n); this.rs = new Float32Array(n);
      this.tL = new Float32Array(n); this.tR = new Float32Array(n);
      this.punch.tmpL = new Float32Array(n); this.punch.tmpR = new Float32Array(n); this.punch.tmpI = new Float32Array(n);
    }
    // align with the context clock (the node may start after the context did)
    if (typeof currentFrame === 'number') this.frame = currentFrame;
    const mL = this.mixL, mR = this.mixR, ds = this.ds, rs = this.rs;
    mL.fill(0); mR.fill(0); ds.fill(0); rs.fill(0);
    const frame = this.frame;
    const spb0 = this.spb();
    let pos = 0;
    let guard = 0;
    while (pos < n && guard++ < 256) {
      this.fireDue(frame + pos);
      let end = n;
      for (let ti = 0; ti < NTRACKS; ti++) {
        const ne = this.nextEvent(this.tracks[ti]);
        if (ne < Infinity) {
          const rel = Math.floor(ne - frame);
          if (rel < end) end = rel;
        }
      }
      if (end <= pos) end = pos + 1;
      if (end > n) end = n;
      for (let ti = 0; ti < NTRACKS; ti++) {
        const tr = this.tracks[ti];
        if (tr.dv[0].active) tr.dv[0].render(mL, mR, ds, rs, pos, end);
        if (tr.dv[1].active) tr.dv[1].render(mL, mR, ds, rs, pos, end);
        if (tr.type === FM) {
          if (tr.fm.active) this.renderFM(tr, mL, mR, ds, rs, pos, end);
          else tr.lfo.advance(tr.merged, (end - pos) / this.stepDur(tr));
        } else if (tr.type === BREAK) {
          const tL = this.tL, tR = this.tR, bv = tr.bv;
          const on = bv[0].active || bv[1].active || bv[2].active;
          if (on || tr.bus.idle < this.fs * 3) {
            tL.fill(0, pos, end); tR.fill(0, pos, end);
            for (const v of bv) if (v.active) v.render(tL, tR, pos, end);
            tr.bus.process(tL, tR, mL, mR, ds, rs, pos, end, tr.merged, on);
          }
        } else if (tr.type === CHORD) {
          const tL = this.tL, tR = this.tR;
          tL.fill(0, pos, end); tR.fill(0, pos, end);
          tr.cs.render(tL, tR, mL, mR, ds, rs, pos, end, this.stepDur(tr));
        } else if (tr.type === STRETCH) {
          const sv = tr.sv;
          if (sv[0].active) sv[0].render(mL, mR, ds, rs, pos, end, spb0);
          if (sv[1].active) sv[1].render(mL, mR, ds, rs, pos, end, spb0);
        } else if (tr.type === BASS) {
          if (tr.bs.active) tr.bs.render(mL, mR, ds, rs, pos, end, this.stepDur(tr));
        }
      }
      pos = end;
    }
    this.delay.process(ds, mL, mR, n);
    this.reverb.process(rs, mL, mR, n);
    const spb = this.spb();
    this.punch.process(mL, mR, n, this.beat, 1 / spb, spb);
    this.beat += n / spb;
    // master: DC block, drive, limiter, soft clip
    const vol = this.vol, md = this.mdrive;
    let env = this.env, dcL = this.dcL, dcR = this.dcR, dxL = this.dcxL, dxR = this.dcxR, peak = this.peak;
    for (let i = 0; i < n; i++) {
      let l = mL[i] * vol, r = mR[i] * vol;
      const yl = l - dxL + 0.9995 * dcL; dxL = l; dcL = yl; l = yl;
      const yr = r - dxR + 0.9995 * dcR; dxR = r; dcR = yr; r = yr;
      const a = Math.max(Math.abs(l), Math.abs(r)) * md;
      env = a > env ? env + (a - env) * 0.3 : env * 0.99985;
      const gain = env > 0.85 ? 0.85 / env : 1;
      l = tanh(l * md * gain);
      r = tanh(r * md * gain);
      if (a > peak) peak = a;
      L[i] = l;
      if (R !== L) R[i] = r;
    }
    this.env = env; this.dcL = Math.abs(dcL) < 1e-20 ? 0 : dcL; this.dcR = Math.abs(dcR) < 1e-20 ? 0 : dcR;
    this.dcxL = dxL; this.dcxR = dxR; this.peak = peak;
    this.frame += n;
    if (this.evTracks.length || this.wraps.length) {
      this.port.postMessage({ t: 'ev', tr: this.evTracks, st: this.evSteps, tm: this.evTimes, wr: this.wraps });
      this.evTracks = []; this.evSteps = []; this.evTimes = []; this.wraps = [];
    }
    if ((this.frame & 8191) < n) {
      this.port.postMessage({ t: 'peak', v: this.peak });
      this.peak = 0;
    }
    return true;
  }
}

registerProcessor('groove', GrooveProcessor);
