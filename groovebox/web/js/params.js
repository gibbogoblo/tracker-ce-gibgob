// Shared parameter definitions. Imported by both the UI and the audio worklet.
// Every parameter is stored normalized (0..1). Enum params use options[floor(v*n)].

export const DRUM = 0;
export const FM = 1;
export const BREAK = 2; // RAZOR: breakbeat chopper
export const CHORD = 3; // CANOPY: wavetable chord machine
export const NTYPES = 4;
export const NTRACKS = 16;
export const MAXSTEPS = 128;
export const NP_MAX = 64; // size of param buffers in the audio thread

// Mixer params share the same slots for both machines.
export const P_VOL = 20, P_PAN = 21, P_DLY = 22, P_REV = 23;

export const expMap = (v, lo, hi) => lo * Math.pow(hi / lo, v);
export const clamp01 = (v) => (v < 0 ? 0 : v > 1 ? 1 : v);
export const enumIndex = (v, n) => Math.min(n - 1, Math.floor(clamp01(v) * n));
export const enumValue = (i, n) => (i + 0.5) / n; // normalized centre of option i

const fmtTime = (s) => (s < 1 ? `${(s * 1000).toFixed(s < 0.01 ? 1 : 0)}ms` : `${s.toFixed(2)}s`);
const fmtHz = (h) => (h >= 1000 ? `${(h / 1000).toFixed(h >= 10000 ? 1 : 2)}k` : `${Math.round(h)}Hz`);
const fmtPct = (v) => `${Math.round(v * 100)}`;
const fmtBi = (v) => { const x = Math.round((v - 0.5) * 200); return x > 0 ? `+${x}` : `${x}`; };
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
export const FM_ALGOS = ['STACK', 'FORK', 'PAIR', 'BLEND', 'RING', 'CHAOS'];
export const FM_RATIOS = [0.25, 0.5, 1, 1.5, 2, 2.5, 3, 3.14, 3.5, 4, 5, 5.4, 6, 7, 8, 9, 11, 14];
export const FM_MODWAVES = ['SINE', 'TRI', 'SAW', 'SQR'];
export const FM_DIRT = ['TAPE', 'CLIP', 'FUZZ', 'RECT'];
export const FM_FILTERS = ['LP24', 'LP12', 'BP', 'HP'];
export const LFO_WAVES = ['SINE', 'TRI', 'RAMP+', 'RAMP-', 'SQR', 'S&H', 'SMOOTH'];
export const LFO_RATES = [0.25, 0.5, 1, 2, 3, 4, 6, 8, 12, 16, 24, 32, 64, 128]; // steps per cycle
export const LFO_MODES = ['FREE', 'TRIG', 'STEP', 'ONE'];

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

const ratio = (label, def) => mk(label, enumValue(def, 18), (v) => FM_RATIOS[enumIndex(v, 18)], (v) => `x${FM_RATIOS[enumIndex(v, 18)]}`, FM_RATIOS);
const time = (label, def, lo, hi) => mk(label, def, (v) => expMap(v, lo, hi), (v) => fmtTime(expMap(v, lo, hi)));

export const FM_PARAMS = [
  /* 0 */ opt('ALGO', enumValue(0, 6), FM_ALGOS),
  /* 1 */ ratio('RATIO 2', 2),
  /* 2 */ ratio('RATIO 3', 4),
  /* 3 */ mk('INDEX 2', 0.4, (v) => v * v * 12, fmtPct),
  /* 4 */ mk('INDEX 3', 0.2, (v) => v * v * 12, fmtPct),
  /* 5 */ mk('FEEDBK', 0, (v) => v * v * 0.35, fmtPct),
  /* 6 */ opt('MOD WAVE', enumValue(0, 4), FM_MODWAVES),
  /* 7 */ mk('DETUNE', 0, (v) => v * v * 50, (v) => `${(v * v * 50).toFixed(1)}c`),
  /* 8 */ mk('SUB', 0, (v) => v, fmtPct),
  /* 9 */ mk('NOISE', 0, (v) => v, fmtPct),
  /* 10 */ mk('FOLD', 0, (v) => v, fmtPct),
  /* 11 */ mk('DRIVE', 0.1, (v) => 1 + v * v * 30, fmtPct),
  /* 12 */ opt('DIRT', enumValue(0, 4), FM_DIRT),
  /* 13 */ mk('CRUSH', 0, (v) => v, (v) => (v < 0.01 ? 'OFF' : fmtPct(v))),
  /* 14 */ mk('WIDTH', 0.2, (v) => v, fmtPct),
  /* 15 */ mk('DRIFT', 0.15, (v) => v, fmtPct),
  /* 16 */ time('ATTACK', 0.05, 0.001, 2),
  /* 17 */ time('DECAY', 0.45, 0.005, 6),
  /* 18 */ mk('SUSTAIN', 0.6, (v) => v, fmtPct),
  /* 19 */ time('RELEASE', 0.3, 0.005, 6),
  ...MIX,
  /* 24 */ time('M.DECAY', 0.35, 0.005, 4),
  /* 25 */ mk('M.ENV', 0.5, (v) => v, fmtPct),
  /* 26 */ time('GLIDE', 0.35, 0.005, 1),
  /* 27 */ mk('VEL SENS', 0.5, (v) => v, fmtPct),
  /* 28 */ opt('FILTER', enumValue(0, 4), FM_FILTERS),
  /* 29 */ mk('CUTOFF', 0.7, (v) => expMap(v, 30, 18000), (v) => fmtHz(expMap(v, 30, 18000))),
  /* 30 */ mk('RESO', 0.15, (v) => v, fmtPct),
  /* 31 */ mk('F.ENV', 0.65, (v) => (v - 0.5) * 12, (v) => `${(v - 0.5) * 12 >= 0 ? '+' : ''}${((v - 0.5) * 12).toFixed(1)}oct`),
  /* 32 */ time('F.DECAY', 0.35, 0.005, 4),
  /* 33 */ mk('KEYTRK', 0.5, (v) => v, fmtPct),
];

// LFO destinations: -1 = pitch, otherwise an FM param index.
const LFO_DEST_IDX = [-1, 3, 4, 5, 1, 2, 7, 8, 9, 10, 11, 13, 14, 29, 30, 31, 32, 16, 17, 18, 19, 24, 25, 20, 21, 22, 23, 36, 41, 46];
export const LFO_BASE = 34;
export const LFO_N = 3;
export const lfoIdx = (j, k) => LFO_BASE + j * 5 + k; // k: 0 wave 1 rate 2 depth 3 dest 4 mode
export const LFO_DESTS = LFO_DEST_IDX.map((p) => ({
  p,
  label: p === -1 ? 'PITCH' : p === 36 ? 'L1 DEPTH' : p === 41 ? 'L2 DEPTH' : p === 46 ? 'L3 DEPTH' : FM_PARAMS[p].label,
}));
const LFO_DEFAULT_DEST = [13, 1, 0]; // cutoff, index 2, pitch
for (let j = 0; j < LFO_N; j++) {
  FM_PARAMS.push(
    opt(`L${j + 1} WAVE`, enumValue(j === 1 ? 5 : 0, LFO_WAVES.length), LFO_WAVES),
    mk(`L${j + 1} RATE`, enumValue([9, 5, 2][j], LFO_RATES.length), (v) => LFO_RATES[enumIndex(v, LFO_RATES.length)],
      (v) => `${['1/4', '1/2'][enumIndex(v, LFO_RATES.length)] || LFO_RATES[enumIndex(v, LFO_RATES.length)]} st`, LFO_RATES),
    mk(`L${j + 1} DEPTH`, 0.5, (v) => (v - 0.5) * 2, fmtBi),
    mk(`L${j + 1} DEST`, enumValue(LFO_DEFAULT_DEST[j], LFO_DESTS.length), (v) => LFO_DESTS[enumIndex(v, LFO_DESTS.length)].p,
      (v) => LFO_DESTS[enumIndex(v, LFO_DESTS.length)].label, LFO_DESTS),
    opt(`L${j + 1} MODE`, enumValue(j === 0 ? 0 : 2, LFO_MODES.length), LFO_MODES),
  );
}

// ---------- RAZOR (breaks) ----------
const NOTE_N = ['C', 'C#', 'D', 'D#', 'E', 'F', 'F#', 'G', 'G#', 'A', 'A#', 'B'];
const semis = (n) => Array.from({ length: 2 * n + 1 }, (_, i) => i - n);
const fmtSt = (x) => (x > 0 ? `+${x}st` : x < 0 ? `${x}st` : '0');
const semiOpt = (label, n) => {
  const o = semis(n);
  return mk(label, enumValue(n, o.length), (v) => o[enumIndex(v, o.length)], (v) => fmtSt(o[enumIndex(v, o.length)]), o);
};
export const BRK_PITCH = 0, BRK_FIT = 1, BRK_REV = 2, BRK_BEND = 3, BRK_COMB = 14, BRK_CTUNE = 15, BRK_BITS = 12;
export const COMB_NOTES = 48; // C2 .. B5
export const BREAK_PARAMS = [
  /* 0 */ semiOpt('PITCH', 24),
  /* 1 */ opt('FIT', enumValue(1, 2), ['OFF', 'TEMPO']),
  /* 2 */ opt('REVERSE', enumValue(0, 2), ['OFF', 'ON']),
  /* 3 */ semiOpt('BEND', 24),
  /* 4 */ mk('LENGTH', 1, (v) => 0.05 + v * 0.95, (v) => `${Math.round((0.05 + v * 0.95) * 100)}%`),
  /* 5 */ time('ATTACK', 0, 0.0005, 0.08),
  /* 6 */ time('RELEASE', 0.3, 0.002, 0.4),
  /* 7 */ mk('START', 0, (v) => v * 0.5, (v) => `${Math.round(v * 50)}%`),
  /* 8 */ opt('FILTER', enumValue(0, 3), FILTER_TYPES),
  /* 9 */ mk('CUTOFF', 1, (v) => expMap(v, 40, 20000), (v) => (v > 0.995 ? 'OPEN' : fmtHz(expMap(v, 40, 20000)))),
  /* 10 */ mk('RESO', 0.1, (v) => v * 0.95, fmtPct),
  /* 11 */ mk('DRIVE', 0, (v) => v, fmtPct),
  /* 12 */ mk('BITS', 0, (v) => v, (v) => (v < 0.01 ? 'OFF' : `${Math.round(16 - v * 12)}bit`)),
  /* 13 */ mk('DOWNSMP', 0, (v) => 1 + Math.round(v * v * 31), (v) => (v < 0.01 ? 'OFF' : `/${1 + Math.round(v * v * 31)}`)),
  /* 14 */ mk('COMB', 0, (v) => v, (v) => (v < 0.01 ? 'OFF' : fmtPct(v))),
  /* 15 */ mk('C.TUNE', enumValue(21, COMB_NOTES), (v) => 36 + enumIndex(v, COMB_NOTES),
    (v) => { const m = 36 + enumIndex(v, COMB_NOTES); return `${NOTE_N[m % 12]}${Math.floor(m / 12) - 1}`; }, Array.from({ length: COMB_NOTES }, (_, i) => i)),
  /* 16 */ mk('C.FDBK', 0.65, (v) => v * 0.96, fmtPct),
  /* 17 */ opt('TAIL', enumValue(0, 2), ['CUT', 'RING']),
  /* 18 */ mk('BASS', 0.5, (v) => (v - 0.5) * 24, (v) => { const d = Math.round((v - 0.5) * 24); return d > 0 ? `+${d}dB` : `${d}dB`; }),
  /* 19 */ mk('TAPE', 0, (v) => v, (v) => (v < 0.01 ? 'OFF' : fmtPct(v))),
  ...MIX,
];

// ---------- CANOPY (wavetable chord synth) ----------
export const WT_NAMES = ['ANALOG', 'PWM', 'VOCAL', 'GLASS', 'ORGAN', 'STRINGS', 'SYNC', 'FOLD'];
export const FEELS = ['CHORD', 'STRUM', 'ARP', 'HUMAN'];
export const STRUM_DIRS = ['UP', 'DOWN', 'ALT'];
export const ARP_MODES = ['UP', 'DOWN', 'UP-DN', 'RANDOM', 'PLACED'];
export const ARP_RATES = [0.5, 2 / 3, 1, 4 / 3, 2, 4]; // steps per arp note
export const ARP_RATE_LBL = ['1/32', '1/16T', '1/16', '1/8T', '1/8', '1/4'];
export const CH_FEEL = 24;
export const CHORD_PARAMS = [
  /* 0 */ opt('TABLE', enumValue(0, 8), WT_NAMES),
  /* 1 */ mk('MORPH', 0.3, (v) => v, fmtPct),
  /* 2 */ mk('M.ENV', 0.5, (v) => (v - 0.5) * 2, fmtBi),
  /* 3 */ time('M.DECAY', 0.45, 0.01, 6),
  /* 4 */ mk('M.LFO', 0, (v) => v, fmtPct),
  /* 5 */ mk('M.RATE', enumValue(9, LFO_RATES.length), (v) => LFO_RATES[enumIndex(v, LFO_RATES.length)],
    (v) => `${['1/4', '1/2'][enumIndex(v, LFO_RATES.length)] || LFO_RATES[enumIndex(v, LFO_RATES.length)]} st`, LFO_RATES),
  /* 6 */ mk('DETUNE', 0.25, (v) => v * v * 40, (v) => `${(v * v * 40).toFixed(1)}c`),
  /* 7 */ mk('SPREAD', 0.5, (v) => v, fmtPct),
  /* 8 */ opt('FILTER', enumValue(0, 4), FM_FILTERS),
  /* 9 */ mk('CUTOFF', 0.62, (v) => expMap(v, 40, 18000), (v) => fmtHz(expMap(v, 40, 18000))),
  /* 10 */ mk('RESO', 0.15, (v) => v, fmtPct),
  /* 11 */ mk('F.ENV', 0.65, (v) => (v - 0.5) * 12, (v) => `${(v - 0.5) * 12 >= 0 ? '+' : ''}${((v - 0.5) * 12).toFixed(1)}oct`),
  /* 12 */ time('F.DECAY', 0.4, 0.01, 6),
  /* 13 */ mk('DRIVE', 0.1, (v) => v, fmtPct),
  /* 14 */ mk('CHORUS', 0.35, (v) => v, fmtPct),
  /* 15 */ mk('SUB', 0, (v) => v, fmtPct),
  /* 16 */ time('ATTACK', 0.12, 0.001, 4),
  /* 17 */ time('DECAY', 0.5, 0.01, 8),
  /* 18 */ mk('SUSTAIN', 0.7, (v) => v, fmtPct),
  /* 19 */ time('RELEASE', 0.42, 0.005, 8),
  ...MIX,
  /* 24 */ opt('FEEL', enumValue(0, 4), FEELS),
  /* 25 */ mk('STRUM', enumValue(4, 10), (v) => enumIndex(v, 10) + 1, (v) => String(enumIndex(v, 10) + 1), Array.from({ length: 10 }, (_, i) => i + 1)),
  /* 26 */ opt('DIRECTION', enumValue(0, 3), STRUM_DIRS),
  /* 27 */ opt('ARP', enumValue(0, 5), ARP_MODES),
  /* 28 */ mk('ARP RATE', enumValue(2, 6), (v) => ARP_RATES[enumIndex(v, 6)], (v) => ARP_RATE_LBL[enumIndex(v, 6)], ARP_RATES),
  /* 29 */ opt('ARP OCT', enumValue(0, 4), [1, 2, 3, 4]),
  /* 30 */ mk('ARP GATE', 0.6, (v) => 0.1 + v * 0.9, (v) => `${Math.round((0.1 + v * 0.9) * 100)}%`),
  /* 31 */ opt('H.TIME', enumValue(2, 6), [0, 1, 2, 3, 4, 5]),
  /* 32 */ opt('H.VEL', enumValue(2, 6), [0, 1, 2, 3, 4, 5]),
];
// the strum spacing of setting 1 (slow, harp) .. 10 (tight)
export const strumMs = (s) => 4 + 116 * Math.pow((10 - s) / 9, 1.6);

export const PARAMS = [DRUM_PARAMS, FM_PARAMS, BREAK_PARAMS, CHORD_PARAMS];
export const NPARAMS = PARAMS.map((p) => p.length);

export const PAGES = [
  [
    { name: 'OSC', idx: [0, 1, 2, 3, 4, 5, 6, 7] },
    { name: 'BODY', idx: [8, 9, 10, 11, 12, 13, 14, 15] },
    { name: 'FX', idx: [16, 17, 18, 19, 20, 21, 22, 23] },
  ],
  [
    { name: 'OPS', idx: [0, 1, 2, 7, 3, 4, 5, 6] },
    { name: 'GRIT', idx: [8, 9, 10, 15, 11, 12, 13, 14] },
    { name: 'ENV', idx: [16, 17, 18, 19, 24, 25, 26, 27] },
    { name: 'FILTER', idx: [28, 29, 30, 33, 31, 32, 22, 23] },
    { name: 'LFO', idx: Array.from({ length: 15 }, (_, i) => LFO_BASE + i), cols: 5 },
  ],
  [
    { name: 'SLICE', idx: [0, 1, 2, 3, 4, 5, 6, 7] },
    { name: 'COLOR', idx: [8, 9, 10, 11, 12, 13, 19, 18] },
    { name: 'FX', idx: [14, 15, 16, 17, 20, 21, 22, 23] },
  ],
  [
    { name: 'WAVE', idx: [0, 1, 2, 3, 4, 5, 6, 7] },
    { name: 'FILTER', idx: [8, 9, 10, 11, 12, 13, 14, 15] },
    { name: 'AMP', idx: [16, 17, 18, 19, 20, 21, 22, 23] },
    { name: 'FEEL', idx: [24, 25, 26, 27, 28, 29, 30, 31, 32], cols: 3 },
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

// ---------- punch-in performance FX (master bus) ----------
// x/y are 0..1; init = where the finger "starts" when a pad is pressed.
export const STUTTER_LEN = [2, 1, 0.5, 0.25, 0.125];         // beats
export const STUTTER_LBL = ['1/2', '1/4', '1/8', '1/16', '1/32'];
export const ROLL_LEN = [0.25, 1 / 6, 0.125, 1 / 12, 0.0625];
export const ROLL_LBL = ['1/16', '1/16T', '1/32', '1/32T', '1/64'];
export const SYNC_RATE = [2, 1, 0.5, 1 / 3, 0.25, 1 / 6, 0.125];  // beats per cycle
export const SYNC_LBL = ['1/2', '1/4', '1/8', '1/8T', '1/16', '1/16T', '1/32'];
export const REV_LEN = [0.5, 1, 2, 4];
export const REV_LBL = ['1/8', '1/4', '1/2', '1 bar'];
export const SLOW_RATE = [8, 4, 2, 1, 0.5];
export const SLOW_LBL = ['2 bar', '1 bar', '1/2', '1/4', '1/8'];
export const PUMP_RATE = [4, 2, 1, 0.5];
export const PUMP_LBL = ['1 bar', '1/2', '1/4', '1/8'];
export const BRAKE_LEN = [0.25, 0.5, 1, 2, 4];
export const BRAKE_LBL = ['1/16', '1/8', '1/4', '1/2', '1 bar'];
const pick = (arr, lbl) => (v) => lbl[enumIndex(v, arr.length)];
const pc = (v) => `${Math.round(v * 100)}%`;

export const PUNCH = [
  { name: 'LOWPASS', x: 'RESO', y: 'CUTOFF', init: [0.3, 0.8], fx: pc, fy: (v) => fmtHz(expMap(v, 60, 20000)) },
  { name: 'HIGHPASS', x: 'RESO', y: 'CUTOFF', init: [0.3, 0.2], fx: pc, fy: (v) => fmtHz(expMap(v, 20, 12000)) },
  { name: 'WOBBLE', x: 'RATE', y: 'DEPTH', init: [0.55, 0.6], fx: pick(SYNC_RATE, SYNC_LBL), fy: pc },
  { name: 'GATE', x: 'RATE', y: 'CHOP', init: [0.55, 0.5], fx: pick(SYNC_RATE, SYNC_LBL), fy: pc },
  { name: 'STUTTER', x: 'LENGTH', y: 'PITCH', init: [0.5, 0.5], fx: pick(STUTTER_LEN, STUTTER_LBL), fy: (v) => `${Math.round((v - 0.5) * 24)}st` },
  { name: 'ROLL', x: 'RATE', y: 'SUSTAIN', init: [0.3, 0.75], fx: pick(ROLL_LEN, ROLL_LBL), fy: pc },
  { name: 'REVERSE', x: 'LENGTH', y: 'MIX', init: [0.4, 0.85], fx: pick(REV_LEN, REV_LBL), fy: pc },
  { name: 'TAPE STOP', x: 'TIME', y: 'HOLD SPD', init: [0.5, 0.1], fx: pick(BRAKE_LEN, BRAKE_LBL), fy: pc },
  { name: 'DLY THROW', x: 'TIME', y: 'FEEDBACK', init: [0.55, 0.6], fx: pick(DELAY_TIMES, DELAY_LABELS), fy: pc },
  { name: 'WASH', x: 'TONE', y: 'SIZE', init: [0.5, 0.6], fx: pc, fy: pc },
  { name: 'FLANGER', x: 'RATE', y: 'DEPTH', init: [0.4, 0.6], fx: pick(SLOW_RATE, SLOW_LBL), fy: pc },
  { name: 'COMB', x: 'PITCH', y: 'RESONANCE', init: [0.5, 0.6], fx: (v) => ['C', 'C#', 'D', 'D#', 'E', 'F', 'F#', 'G', 'G#', 'A', 'A#', 'B'][Math.min(35, Math.floor(v * 36)) % 12] + (2 + Math.floor(Math.min(35, Math.floor(v * 36)) / 12)), fy: pc },
  { name: 'CRUSH', x: 'RATE', y: 'BITS', init: [0.4, 0.4], fx: pc, fy: (v) => `${Math.round(12 - v * 9)}bit` },
  { name: 'DISTORT', x: 'TONE', y: 'DRIVE', init: [0.6, 0.5], fx: pc, fy: pc },
  { name: 'PUMP', x: 'RATE', y: 'DEPTH', init: [0.6, 0.7], fx: pick(PUMP_RATE, PUMP_LBL), fy: pc },
  { name: 'FILL', x: 'ROLLS', y: 'DENSITY', init: [0.4, 0.55], fx: pc, fy: pc },
];
