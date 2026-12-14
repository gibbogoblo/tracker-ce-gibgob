// Shared parameter definitions. Imported by both the UI and the audio worklet.
// Every parameter is stored normalized (0..1). Enum params use options[floor(v*n)].

export const DRUM = 0;
export const FM = 1;
export const NTRACKS = 16;
export const MAXSTEPS = 128;
export const NP = 24; // params per track (both machines)

// Mixer params share the same slots for both machines.
export const P_VOL = 20, P_PAN = 21, P_DLY = 22, P_REV = 23;

export const expMap = (v, lo, hi) => lo * Math.pow(hi / lo, v);
export const clamp01 = (v) => (v < 0 ? 0 : v > 1 ? 1 : v);
export const enumIndex = (v, n) => Math.min(n - 1, Math.floor(clamp01(v) * n));
export const enumValue = (i, n) => (i + 0.5) / n; // normalized centre of option i

const fmtTime = (s) => (s < 1 ? `${(s * 1000).toFixed(s < 0.01 ? 1 : 0)}ms` : `${s.toFixed(2)}s`);
const fmtHz = (h) => (h >= 1000 ? `${(h / 1000).toFixed(h >= 10000 ? 1 : 2)}k` : `${Math.round(h)}Hz`);
const fmtPct = (v) => `${Math.round(v * 100)}`;
const fmtPan = (v) => {
  const p = Math.round((v - 0.5) * 200);
  return p === 0 ? 'C' : p < 0 ? `L${-p}` : `R${p}`;
};
const fmtVol = (v) => {
  const g = v * v * 2;
  return g <= 0.0001 ? '-inf' : `${(20 * Math.log10(g)).toFixed(1)}dB`;
};

export const DRUM_WAVES = ['SINE', 'TRI', 'SAW', 'SQR', 'NOISE', 'METAL'];
export const DRUM_RATIOS = [0.25, 0.5, 0.71, 1, 1.41, 1.5, 2, 2.33, 2.76, 3, 3.5, 4, 5.19, 6.3, 7.1, 8.7];
export const FILTER_TYPES = ['LP', 'BP', 'HP'];
export const FM_ALGOS = ['STACK', 'FORK', 'PAIR', 'BLEND'];
export const FM_RATIOS = [0.25, 0.5, 1, 1.5, 2, 2.5, 3, 3.14, 3.5, 4, 5, 5.4, 6, 7, 8, 9, 11, 14];

// map: normalized -> physical. fmt: normalized -> label.
const mk = (label, def, map, fmt, options) => ({ label, def, map, fmt, options: options || null });
const opt = (label, def, options) =>
  mk(label, def, (v) => enumIndex(v, options.length), (v) => String(options[enumIndex(v, options.length)]), options);

const MIX = [
  mk('VOL', 0.72, (v) => v * v * 2, fmtVol),
  mk('PAN', 0.5, (v) => v * 2 - 1, fmtPan),
  mk('DELAY', 0, (v) => v * v, fmtPct),
  mk('REVERB', 0, (v) => v * v, fmtPct),
];

export const DRUM_PARAMS = [
  /* 0 */ mk('TUNE', 0.153, (v) => expMap(v, 20, 8000), (v) => fmtHz(expMap(v, 20, 8000))),
  /* 1 */ opt('WAVE', enumValue(0, 6), DRUM_WAVES),
  /* 2 */ mk('P.AMT', 0.35, (v) => v * 6, (v) => `+${Math.round(v * 72)}st`),
  /* 3 */ mk('P.DEC', 0.3, (v) => expMap(v, 0.001, 1), (v) => fmtTime(expMap(v, 0.001, 1))),
  /* 4 */ mk('FM AMT', 0, (v) => v * v * 12, fmtPct),
  /* 5 */ mk('FM RAT', enumValue(3, 16), (v) => DRUM_RATIOS[enumIndex(v, 16)], (v) => `x${DRUM_RATIOS[enumIndex(v, 16)]}`, DRUM_RATIOS),
  /* 6 */ mk('FM DEC', 0.4, (v) => expMap(v, 0.002, 2), (v) => fmtTime(expMap(v, 0.002, 2))),
  /* 7 */ mk('CLICK', 0.2, (v) => v, fmtPct),
  /* 8 */ mk('NOISE', 0, (v) => v, fmtPct),
  /* 9 */ mk('N.TONE', 0.6, (v) => expMap(v, 200, 16000), (v) => fmtHz(expMap(v, 200, 16000))),
  /* 10 */ mk('N.DEC', 0.35, (v) => expMap(v, 0.005, 2), (v) => fmtTime(expMap(v, 0.005, 2))),
  /* 11 */ mk('CLAP', 0, (v) => v, (v) => (v < 0.02 ? 'OFF' : `x${1 + Math.ceil(v * 3)}`)),
  /* 12 */ mk('ATTACK', 0, (v) => expMap(v, 0.0005, 0.5), (v) => fmtTime(expMap(v, 0.0005, 0.5))),
  /* 13 */ mk('DECAY', 0.5, (v) => expMap(v, 0.01, 4), (v) => fmtTime(expMap(v, 0.01, 4))),
  /* 14 */ mk('CURVE', 0.7, (v) => v, (v) => (v < 0.34 ? `LIN ${fmtPct(v)}` : v < 0.67 ? `MIX ${fmtPct(v)}` : `EXP ${fmtPct(v)}`)),
  /* 15 */ mk('DRIVE', 0, (v) => v, fmtPct),
  /* 16 */ opt('FILTER', enumValue(0, 3), FILTER_TYPES),
  /* 17 */ mk('CUTOFF', 1, (v) => expMap(v, 30, 20000), (v) => fmtHz(expMap(v, 30, 20000))),
  /* 18 */ mk('RESO', 0, (v) => v * 0.97, fmtPct),
  /* 19 */ mk('CRUSH', 0, (v) => v, (v) => (v < 0.01 ? 'OFF' : fmtPct(v))),
  ...MIX,
];

export const FM_PARAMS = [
  /* 0 */ opt('ALGO', enumValue(0, 4), FM_ALGOS),
  /* 1 */ mk('RATIO 2', enumValue(2, 18), (v) => FM_RATIOS[enumIndex(v, 18)], (v) => `x${FM_RATIOS[enumIndex(v, 18)]}`, FM_RATIOS),
  /* 2 */ mk('RATIO 3', enumValue(4, 18), (v) => FM_RATIOS[enumIndex(v, 18)], (v) => `x${FM_RATIOS[enumIndex(v, 18)]}`, FM_RATIOS),
  /* 3 */ mk('INDEX 2', 0.4, (v) => v * v * 10, fmtPct),
  /* 4 */ mk('INDEX 3', 0.2, (v) => v * v * 10, fmtPct),
  /* 5 */ mk('FEEDBK', 0, (v) => v * v * 0.25, fmtPct),
  /* 6 */ mk('DETUNE', 0, (v) => v * v * 60, (v) => `${(v * v * 60).toFixed(1)}c`),
  /* 7 */ mk('FOLD', 0, (v) => v, fmtPct),
  /* 8 */ mk('ATTACK', 0.05, (v) => expMap(v, 0.001, 2), (v) => fmtTime(expMap(v, 0.001, 2))),
  /* 9 */ mk('DECAY', 0.4, (v) => expMap(v, 0.005, 4), (v) => fmtTime(expMap(v, 0.005, 4))),
  /* 10 */ mk('SUSTAIN', 0.5, (v) => v, fmtPct),
  /* 11 */ mk('RELEASE', 0.3, (v) => expMap(v, 0.005, 4), (v) => fmtTime(expMap(v, 0.005, 4))),
  /* 12 */ mk('M.DEC', 0.35, (v) => expMap(v, 0.005, 3), (v) => fmtTime(expMap(v, 0.005, 3))),
  /* 13 */ mk('M.ENV', 0.6, (v) => v, fmtPct),
  /* 14 */ mk('GLIDE', 0.35, (v) => expMap(v, 0.005, 1), (v) => fmtTime(expMap(v, 0.005, 1))),
  /* 15 */ mk('SUB', 0, (v) => v, fmtPct),
  /* 16 */ mk('CUTOFF', 0.75, (v) => expMap(v, 40, 20000), (v) => fmtHz(expMap(v, 40, 20000))),
  /* 17 */ mk('RESO', 0.1, (v) => v * 0.95, fmtPct),
  /* 18 */ mk('F.ENV', 0.3, (v) => v * 6, (v) => `+${(v * 6).toFixed(1)}oct`),
  /* 19 */ mk('DRIVE', 0, (v) => v, fmtPct),
  ...MIX,
];

export const PARAMS = [DRUM_PARAMS, FM_PARAMS];

export const PAGES = [
  [
    { name: 'OSC', idx: [0, 1, 2, 3, 4, 5, 6, 7] },
    { name: 'BODY', idx: [8, 9, 10, 11, 12, 13, 14, 15] },
    { name: 'FX', idx: [16, 17, 18, 19, 20, 21, 22, 23] },
  ],
  [
    { name: 'OPS', idx: [0, 1, 2, 3, 4, 5, 6, 7] },
    { name: 'ENV', idx: [8, 9, 10, 11, 12, 13, 14, 15] },
    { name: 'FILTER', idx: [16, 17, 18, 19, 20, 21, 22, 23] },
  ],
];

export const defaultParams = (type) => PARAMS[type].map((p) => p.def);

// Track speed multipliers (1.5 = 16th triplets, 0.75 = 8th triplets).
export const SPEEDS = [0.25, 0.5, 0.75, 1, 1.5, 2, 3, 4];
export const SPEED_LABELS = ['1/4x', '1/2x', '3/4x', '1x', '3/2x', '2x', '3x', '4x'];

// Master delay time in beats.
export const DELAY_TIMES = [0.25, 0.5, 0.75, 1, 1.5, 2];
export const DELAY_LABELS = ['1/16', '1/8', '3/16', '1/4', '3/8', '1/2'];

export const MASTER_DEFAULTS = { vol: 0.8, dTime: 2, dFb: 0.45, dTone: 0.55, rSize: 0.6, rTone: 0.55, drive: 0.15 };
