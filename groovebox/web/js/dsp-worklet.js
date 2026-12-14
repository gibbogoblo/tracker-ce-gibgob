// Audio thread: sample-accurate sequencer + synthesis + master FX.
// Runs as an AudioWorkletProcessor (ES module).
import {
  DRUM, FM, NTRACKS, NP, PARAMS, DRUM_RATIOS, FM_RATIOS, SPEEDS, DELAY_TIMES, MASTER_DEFAULTS,
  expMap, enumIndex, P_VOL, P_PAN, P_DLY, P_REV,
} from './params.js';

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

// Topology-preserving state-variable filter coefficients
class SVF {
  constructor() {
    this.ic1 = 0; this.ic2 = 0; this.a1 = 1; this.a2 = 0; this.a3 = 0; this.k = 2; this.mode = 0;
  }
  set(fc, res, fs, mode) {
    const f = Math.min(fc, fs * 0.45);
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
const FM_GAIN = 0.38;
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

// ---------- FM voice (mono, 3 operators) ----------
class FMVoice {
  constructor(fs) {
    this.fs = fs; this.inv = 1 / fs;
    this.active = false; this.gate = false;
    this.p1 = 0; this.p2 = 0; this.p3 = 0; this.ps = 0;
    this.fb1 = 0; this.fb2 = 0;
    this.freq = 220; this.target = 220; this.glideCoef = 0;
    this.stage = 0; // 0 idle 1 attack 2 decay/sustain 3 release
    this.level = 0; this.modEnv = 0;
    this.flt = new SVF();
    this.ctrl = 0;
    this.vel = 1;
    this.p = new Float32Array(NP);
  }
  apply(p) {
    const fs = this.fs;
    this.p.set(p);
    this.algo = enumIndex(p[0], 4);
    this.r2 = FM_RATIOS[enumIndex(p[1], 18)];
    this.r3 = FM_RATIOS[enumIndex(p[2], 18)] * Math.pow(2, F[6].map(p[6]) / 1200);
    this.i2 = F[3].map(p[3]) / (2 * Math.PI);
    this.i3 = F[4].map(p[4]) / (2 * Math.PI);
    this.i3lvl = Math.min(1, p[4] * 1.4);
    this.fb = F[5].map(p[5]);
    this.fold = p[7];
    this.foldG = 0.25 * (1 + p[7] * 5);
    this.aStep = 1 / (F[8].map(p[8]) * fs);
    this.dCoef = Math.exp(-6.9 / (F[9].map(p[9]) * fs));
    this.sus = p[10];
    this.rCoef = Math.exp(-6.9 / (F[11].map(p[11]) * fs));
    this.mCoef = Math.exp(-6.9 / (F[12].map(p[12]) * fs));
    this.mAmt = p[13];
    this.glideCoef = 1 - Math.exp(-4.6 / (F[14].map(p[14]) * fs));
    this.sub = p[15] * 0.8;
    this.cut = F[16].map(p[16]);
    this.res = F[17].map(p[17]);
    this.fenv = F[18].map(p[18]);
    this.drive = p[19];
    this.dg = 1 + p[19] * p[19] * 16;
    this.dnorm = 1 / tanh(this.dg);
    this.gain = F[P_VOL].map(p[P_VOL]) * FM_GAIN;
    const pan = F[P_PAN].map(p[P_PAN]);
    const a = ((pan + 1) * Math.PI) / 4;
    this.pl = Math.cos(a) * Math.SQRT2;
    this.pr = Math.sin(a) * Math.SQRT2;
    this.sd = F[P_DLY].map(p[P_DLY]);
    this.sr = F[P_REV].map(p[P_REV]);
    this.ctrl = 0;
  }
  noteOn(note, vel, p, slide) {
    const f = 440 * Math.pow(2, (note - 69) / 12);
    this.apply(p);
    this.vel = 0.25 + 0.75 * vel;
    this.velIdx = 0.55 + 0.45 * vel;
    this.target = f;
    if (slide && this.gate && this.active) {
      this.gliding = true;
      return;
    }
    this.gliding = false;
    if (!this.active) {
      this.flt.reset();
      this.level = 0;
    }
    this.freq = f;
    this.active = true;
    this.gate = true;
    this.stage = 1;
    this.modEnv = 1;
  }
  noteOff() {
    if (this.gate) {
      this.gate = false;
      if (this.stage !== 0) this.stage = 3;
    }
  }
  render(L, R, DS, RS, s, e) {
    const inv = this.inv, algo = this.algo, r2 = this.r2, r3 = this.r3;
    const i2 = this.i2 * this.velIdx, i3 = this.i3 * this.velIdx, fb = this.fb, i3lvl = this.i3lvl;
    const mAmt = this.mAmt, mCoef = this.mCoef, sub = this.sub;
    const foldOn = this.fold > 0.005, foldG = this.foldG;
    const driveOn = this.drive > 0.01, dg = this.dg, dnorm = this.dnorm;
    const g = this.gain * this.vel, pl = this.pl * g, pr = this.pr * g, sd = this.sd * g, sr = this.sr * g;
    const flt = this.flt, fs = this.fs;
    let p1 = this.p1, p2 = this.p2, p3 = this.p3, ps = this.ps, fb1 = this.fb1, fb2 = this.fb2;
    let freq = this.freq, level = this.level, modEnv = this.modEnv, stage = this.stage, ctrl = this.ctrl;
    const target = this.target, gc = this.gliding ? this.glideCoef : 1;
    for (let i = s; i < e; i++) {
      if (freq !== target) {
        freq += (target - freq) * gc;
        if (Math.abs(freq - target) < 0.001) freq = target;
      }
      // envelopes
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
      if (--ctrl <= 0) {
        ctrl = 16;
        const fc = this.cut * Math.pow(2, this.fenv * modEnv * this.velIdx);
        flt.set(fc, this.res, fs, 0);
      }
      const inc = freq * inv;
      p1 += inc; if (p1 >= 1) p1 -= 1;
      p2 += inc * r2; if (p2 >= 1) p2 -= Math.floor(p2);
      p3 += inc * r3; if (p3 >= 1) p3 -= Math.floor(p3);
      const ie = 1 - mAmt + mAmt * modEnv;
      const o3 = sinc(p3 + fb * (fb1 + fb2));
      fb2 = fb1; fb1 = o3;
      let out;
      switch (algo) {
        case 0: { const o2 = sinc(p2 + i3 * ie * o3); out = sinc(p1 + i2 * ie * o2); break; }
        case 1: { const o2 = sinc(p2); out = sinc(p1 + (i2 * o2 + i3 * o3) * ie); break; }
        case 2: { const o2 = sinc(p2); out = 0.75 * sinc(p1 + i2 * ie * o2) + 0.6 * i3lvl * o3; break; }
        default: { const o2 = sinc(p2 + i3 * ie * o3); out = 0.78 * sinc(p1 + i2 * ie * o2) + 0.32 * o2; }
      }
      if (sub > 0) {
        ps += inc * 0.5; if (ps >= 1) ps -= 1;
        out += sinc(ps) * sub;
      }
      if (foldOn) out = sinc(out * foldG);
      out = flt.run(out);
      if (driveOn) out = tanh(out * dg) * dnorm;
      out *= level;
      L[i] += out * pl;
      R[i] += out * pr;
      DS[i] += out * sd;
      RS[i] += out * sr;
    }
    this.p1 = p1; this.p2 = p2; this.p3 = p3; this.ps = ps; this.fb1 = fb1; this.fb2 = fb2;
    this.freq = freq; this.level = level; this.modEnv = modEnv; this.stage = stage; this.ctrl = ctrl;
  }
}

// ---------- master FX ----------
class Delay {
  constructor(fs) {
    this.fs = fs;
    this.size = Math.ceil(fs * 4) + 4;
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
  constructor(fs) {
    const sc = fs / 44100;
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

// ---------- processor ----------
const EMPTY_LOCKS = null;

class GrooveProcessor extends AudioWorkletProcessor {
  constructor() {
    super();
    const fs = sampleRate;
    this.fs = fs;
    this.frame = 0;
    this.playing = false;
    this.bpm = 120;
    this.swing = 0;
    this.master = { ...MASTER_DEFAULTS };
    this.tracks = [];
    for (let i = 0; i < NTRACKS; i++) {
      this.tracks.push({
        type: DRUM, params: new Float32Array(NP), merged: new Float32Array(NP),
        steps: [], length: 16, speed: 3, mute: false, choke: 0,
        idx: 0, next: 0, grid: 0, rLeft: 0, rNext: 0, rInt: 0, rStep: null, gateOff: Infinity,
        dv: [new DrumVoice(fs), new DrumVoice(fs)], dvi: 0, fm: new FMVoice(fs), loops: 0,
      });
    }
    this.mixL = new Float32Array(128); this.mixR = new Float32Array(128);
    this.ds = new Float32Array(128); this.rs = new Float32Array(128);
    this.delay = new Delay(fs);
    this.reverb = new Reverb(fs);
    this.dcL = 0; this.dcR = 0; this.dcxL = 0; this.dcxR = 0;
    this.env = 0;
    this.evTracks = []; this.evSteps = []; this.evTimes = []; this.wraps = [];
    this.peak = 0;
    this.applyMaster();
    this.port.onmessage = (e) => this.onMsg(e.data);
  }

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
        if (tr.type === FM && tr.fm.active) {
          tr.merged.set(tr.params);
          tr.fm.apply(tr.merged);
        }
        break;
      }
      case 'step': this.tracks[m.i].steps[m.s] = m.step; break;
      case 'meta': {
        const tr = this.tracks[m.i];
        tr.length = m.length; tr.speed = m.speed; tr.mute = m.mute; tr.choke = m.choke;
        if (tr.mute) this.silenceTrack(tr, 12);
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
      case 'preview': this.preview(m.i, m.note, m.vel, m.locks); break;
    }
  }

  setTrack(i, d) {
    const tr = this.tracks[i];
    if (tr.type !== d.type) this.silenceTrack(tr, 5);
    tr.type = d.type;
    tr.params.set(d.params);
    tr.steps = d.steps;
    tr.length = d.length; tr.speed = d.speed; tr.mute = d.mute; tr.choke = d.choke;
  }

  silenceTrack(tr, ms) {
    tr.dv[0].fadeOut(ms); tr.dv[1].fadeOut(ms);
    if (tr.fm.active) { tr.fm.noteOff(); }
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
    }
    this.playing = true;
  }

  stop() {
    this.playing = false;
    for (const tr of this.tracks) {
      tr.rLeft = 0;
      tr.fm.noteOff();
      tr.gateOff = Infinity;
    }
  }

  mergeLocks(tr, locks) {
    const m = tr.merged;
    m.set(tr.params);
    if (locks) for (const k in locks) m[k] = locks[k];
    return m;
  }

  fire(ti, tr, st, dur, isRatchet) {
    const p = this.mergeLocks(tr, st.locks || EMPTY_LOCKS);
    if (tr.type === DRUM) {
      if (tr.choke) {
        for (let j = 0; j < NTRACKS; j++) {
          const o = this.tracks[j];
          if (j !== ti && o.choke === tr.choke) { o.dv[0].fadeOut(6); o.dv[1].fadeOut(6); }
        }
      }
      const old = tr.dv[tr.dvi];
      old.fadeOut(3);
      tr.dvi ^= 1;
      tr.dv[tr.dvi].trigger(p, isRatchet ? st.vel * 0.82 : st.vel);
    } else {
      tr.fm.noteOn(st.note, st.vel, p, !isRatchet && !!st.slide);
      tr.gateOff = dur;
    }
  }

  advance(ti, tr) {
    // trigger the step at tr.idx (time tr.next), then schedule the following one
    const len = Math.max(1, Math.min(tr.length, tr.steps.length));
    if (tr.idx >= len) tr.idx = 0;
    const D = this.stepDur(tr);
    const st = tr.steps[tr.idx];
    const t0 = tr.next;
    if (st && st.on && !tr.mute && (st.prob >= 1 || Math.random() < st.prob)) {
      const rat = Math.max(1, st.rat | 0);
      let gate = st.len * D;
      if (tr.type === FM) {
        const nx = tr.steps[(tr.idx + 1) % len];
        if (nx && nx.on && nx.slide) gate = Math.max(gate, D * 1.08);
      }
      if (rat > 1) {
        const intv = D / rat;
        gate = Math.min(gate, intv * 0.85);
        tr.rLeft = rat - 1; tr.rInt = intv; tr.rNext = t0 + intv; tr.rStep = st; tr.rGate = gate;
      } else tr.rLeft = 0;
      this.fire(ti, tr, st, t0 + gate, false);
      this.evTracks.push(ti); this.evSteps.push(tr.idx); this.evTimes.push(t0 / this.fs);
    } else {
      this.evTracks.push(ti); this.evSteps.push(-1 - tr.idx); this.evTimes.push(t0 / this.fs);
    }
    // schedule next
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
    return t;
  }

  fireDue(abs) {
    const lim = abs + 1, play = this.playing;
    for (let ti = 0; ti < NTRACKS; ti++) {
      const tr = this.tracks[ti];
      let guard = 0;
      while (guard++ < 64) {
        const tn = play ? tr.next : Infinity;
        const tq = play && tr.rLeft > 0 ? tr.rNext : Infinity;
        if (tr.gateOff < lim && tr.gateOff <= tn && tr.gateOff <= tq) {
          tr.gateOff = Infinity;
          tr.fm.noteOff();
        } else if (tq < lim && tq <= tn) {
          tr.rLeft--;
          if (!tr.mute) this.fire(ti, tr, tr.rStep, tq + tr.rGate, true);
          tr.rNext += tr.rInt;
        } else if (tn < lim) {
          this.advance(ti, tr);
        } else break;
      }
    }
  }

  preview(i, note, vel, locks) {
    const tr = this.tracks[i];
    const st = { on: 1, vel: vel ?? 0.9, note: note ?? 60, len: 1, slide: 0, locks: locks || null };
    if (tr.type === DRUM) this.fire(i, tr, st, 0, false);
    else {
      tr.fm.noteOn(st.note, st.vel, this.mergeLocks(tr, st.locks), false);
      tr.gateOff = this.frame + this.fs * 0.3;
    }
  }

  process(inputs, outputs) {
    const out = outputs[0];
    const L = out[0], R = out[1] || out[0];
    const n = L.length;
    if (this.mixL.length !== n) {
      this.mixL = new Float32Array(n); this.mixR = new Float32Array(n);
      this.ds = new Float32Array(n); this.rs = new Float32Array(n);
    }
    // align with the context clock (the node may start after the context did)
    if (typeof currentFrame === 'number') this.frame = currentFrame;
    const mL = this.mixL, mR = this.mixR, ds = this.ds, rs = this.rs;
    mL.fill(0); mR.fill(0); ds.fill(0); rs.fill(0);
    const frame = this.frame;
    let pos = 0;
    let guard = 0;
    while (pos < n && guard++ < 256) {
      this.fireDue(frame + pos);
      let end = n;
      for (let ti = 0; ti < NTRACKS; ti++) {
        const tr = this.tracks[ti];
        const ne = this.nextEvent(tr);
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
        if (tr.fm.active) tr.fm.render(mL, mR, ds, rs, pos, end);
      }
      pos = end;
    }
    this.delay.process(ds, mL, mR, n);
    this.reverb.process(rs, mL, mR, n);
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
