// Factory presets. Written in physical units, converted to normalized params.
import {
  DRUM, FM, NPARAMS, defaultParams, DRUM_WAVES, DRUM_RATIOS, FILTER_TYPES, FM_ALGOS, FM_RATIOS, enumValue,
  FM_MODWAVES, FM_DIRT, FM_FILTERS, LFO_WAVES, LFO_RATES, LFO_MODES, LFO_DESTS, lfoIdx,
} from './params.js';

const inv = (x, lo, hi) => Math.max(0, Math.min(1, Math.log(x / lo) / Math.log(hi / lo)));
const nearest = (list, x) => {
  let bi = 0;
  for (let i = 1; i < list.length; i++) if (Math.abs(list[i] - x) < Math.abs(list[bi] - x)) bi = i;
  return enumValue(bi, list.length);
};
const opt = (list, name) => enumValue(Math.max(0, list.indexOf(name)), list.length);

function drum(s) {
  const p = defaultParams(DRUM);
  const set = (i, v) => { if (v !== undefined) p[i] = v; };
  set(0, s.tune !== undefined ? inv(s.tune, 20, 8000) : undefined);
  set(1, s.wave ? opt(DRUM_WAVES, s.wave) : undefined);
  set(2, s.pamt !== undefined ? s.pamt / 72 : undefined);
  set(3, s.pdec !== undefined ? inv(s.pdec, 0.001, 1) : undefined);
  set(4, s.fm !== undefined ? Math.sqrt(s.fm) : undefined);
  set(5, s.rat !== undefined ? nearest(DRUM_RATIOS, s.rat) : undefined);
  set(6, s.fmdec !== undefined ? inv(s.fmdec, 0.002, 2) : undefined);
  set(7, s.click);
  set(8, s.noise);
  set(9, s.ntone !== undefined ? inv(s.ntone, 200, 16000) : undefined);
  set(10, s.ndec !== undefined ? inv(s.ndec, 0.005, 2) : undefined);
  set(11, s.clap);
  set(12, s.atk !== undefined ? inv(s.atk, 0.0005, 0.5) : undefined);
  set(13, s.dec !== undefined ? inv(s.dec, 0.01, 4) : undefined);
  set(14, s.curve);
  set(15, s.drive);
  set(16, s.filter ? opt(FILTER_TYPES, s.filter) : undefined);
  set(17, s.cut !== undefined ? inv(s.cut, 30, 20000) : undefined);
  set(18, s.res);
  set(19, s.crush);
  set(20, s.vol);
  set(21, s.pan);
  set(22, s.dly);
  set(23, s.rev);
  return p;
}

function fm(s) {
  const p = defaultParams(FM);
  const set = (i, v) => { if (v !== undefined) p[i] = v; };
  set(0, s.algo ? opt(FM_ALGOS, s.algo) : undefined);
  set(1, s.r2 !== undefined ? nearest(FM_RATIOS, s.r2) : undefined);
  set(2, s.r3 !== undefined ? nearest(FM_RATIOS, s.r3) : undefined);
  set(3, s.i2); set(4, s.i3); set(5, s.fb);
  set(6, s.mw ? opt(FM_MODWAVES, s.mw) : undefined);
  set(7, s.det);
  set(8, s.sub); set(9, s.noise); set(10, s.fold); set(11, s.drive);
  set(12, s.dirt ? opt(FM_DIRT, s.dirt) : undefined);
  set(13, s.crush); set(14, s.width); set(15, s.drift);
  set(16, s.atk !== undefined ? inv(s.atk, 0.001, 2) : undefined);
  set(17, s.dec !== undefined ? inv(s.dec, 0.005, 6) : undefined);
  set(18, s.sus);
  set(19, s.rel !== undefined ? inv(s.rel, 0.005, 6) : undefined);
  set(20, s.vol); set(21, s.pan); set(22, s.dly); set(23, s.rev);
  set(24, s.mdec !== undefined ? inv(s.mdec, 0.005, 4) : undefined);
  set(25, s.menv);
  set(26, s.glide !== undefined ? inv(s.glide, 0.005, 1) : undefined);
  set(27, s.vel);
  set(28, s.filt ? opt(FM_FILTERS, s.filt) : undefined);
  set(29, s.cut !== undefined ? inv(s.cut, 30, 18000) : undefined);
  set(30, s.res);
  set(31, s.fenv !== undefined ? Math.max(0, Math.min(1, 0.5 + s.fenv / 12)) : undefined);
  set(32, s.fdec !== undefined ? inv(s.fdec, 0.005, 4) : undefined);
  set(33, s.ktrk);
  (s.lfo || []).forEach((l, j) => {
    if (!l) return;
    const d = LFO_DESTS.findIndex((x) => x.label === l.dest);
    if (d < 0) throw new Error(`bad lfo dest ${l.dest}`);
    p[lfoIdx(j, 0)] = opt(LFO_WAVES, l.wave);
    p[lfoIdx(j, 1)] = nearest(LFO_RATES, l.rate);
    p[lfoIdx(j, 2)] = 0.5 + l.depth / 2;
    p[lfoIdx(j, 3)] = enumValue(d, LFO_DESTS.length);
    p[lfoIdx(j, 4)] = opt(LFO_MODES, l.mode);
  });
  return p;
}

// Drum categories (the category also drives the rhythm generator).
export const DRUM_CATS = ['KICK', 'SNARE', 'CLAP', 'HAT', 'OHAT', 'TOM', 'PERC', 'CYMBAL'];
export const DRUM_CAT_LABEL = {
  KICK: 'Kicks', SNARE: 'Snares', CLAP: 'Claps', HAT: 'Closed hats', OHAT: 'Open hats', TOM: 'Toms', PERC: 'Percussion', CYMBAL: 'Cymbals',
};
export const FM_CATS = ['BASS', 'LEAD', 'BELL', 'PLUCK', 'PAD', 'FX'];
export const FM_CAT_LABEL = { BASS: 'Bass', LEAD: 'Leads', BELL: 'Bells', PLUCK: 'Plucks', PAD: 'Pads', FX: 'Weird FX' };

const D = (cat, name, s) => ({ type: DRUM, cat, name, p: drum(s) });
const M = (cat, name, s) => ({ type: FM, cat, name, p: fm(s) });

export const FACTORY = [
  // ---- kicks
  D('KICK', '808 Boom', { tune: 48, pamt: 24, pdec: 0.04, click: 0.15, dec: 1.2, curve: 0.85, drive: 0.12 }),
  D('KICK', '909 Punch', { tune: 55, pamt: 30, pdec: 0.025, click: 0.5, noise: 0.08, ntone: 4000, ndec: 0.02, dec: 0.45, curve: 0.6, drive: 0.3 }),
  D('KICK', 'Techno Thud', { tune: 50, pamt: 36, pdec: 0.015, click: 0.3, dec: 0.35, curve: 0.35, drive: 0.55, cut: 900, res: 0.2 }),
  D('KICK', 'Sub Drop', { tune: 38, pamt: 18, pdec: 0.12, click: 0.05, dec: 2.0, curve: 0.9 }),
  D('KICK', 'FM Knock', { tune: 70, pamt: 20, pdec: 0.03, fm: 0.45, rat: 1.41, fmdec: 0.03, click: 0.4, dec: 0.3, curve: 0.7 }),
  D('KICK', 'Gabber', { tune: 58, pamt: 40, pdec: 0.03, click: 0.6, dec: 0.5, curve: 0.2, drive: 0.95, cut: 3000, vol: 0.62 }),
  D('KICK', 'Lofi Kick', { tune: 52, wave: 'TRI', pamt: 24, pdec: 0.03, click: 0.3, dec: 0.4, crush: 0.45, cut: 2500 }),
  D('KICK', 'Tight Click', { tune: 65, pamt: 48, pdec: 0.008, click: 0.8, dec: 0.18, curve: 0.8 }),
  // ---- snares
  D('SNARE', '909 Snare', { tune: 190, wave: 'TRI', pamt: 7, pdec: 0.03, noise: 0.55, ntone: 5000, ndec: 0.22, click: 0.3, dec: 0.12, curve: 0.8 }),
  D('SNARE', '808 Snare', { tune: 170, pamt: 5, pdec: 0.02, noise: 0.45, ntone: 7000, ndec: 0.18, dec: 0.15, fm: 0.1, rat: 1.5 }),
  D('SNARE', 'Tight Snap', { tune: 260, wave: 'TRI', pamt: 12, pdec: 0.01, noise: 0.6, ntone: 8000, ndec: 0.08, click: 0.5, dec: 0.06, filter: 'HP', cut: 300 }),
  D('SNARE', 'Fat Rock', { tune: 150, pamt: 12, pdec: 0.04, noise: 0.5, ntone: 3000, ndec: 0.35, dec: 0.25, drive: 0.4, rev: 0.3 }),
  D('SNARE', 'Noise Snare', { tune: 200, pamt: 4, noise: 0.8, ntone: 6000, ndec: 0.25, dec: 0.08, crush: 0.2 }),
  D('SNARE', 'Brush', { tune: 220, pamt: 2, noise: 0.85, ntone: 9000, ndec: 0.3, dec: 0.05, click: 0, vol: 0.66 }),
  // ---- claps
  D('CLAP', '909 Clap', { tune: 900, pamt: 0, noise: 0.95, ntone: 1200, ndec: 0.18, clap: 0.66, dec: 0.01, click: 0, rev: 0.2 }),
  D('CLAP', 'Tight Clap', { tune: 900, pamt: 0, noise: 0.95, ntone: 1800, ndec: 0.09, clap: 0.45, dec: 0.01, click: 0 }),
  D('CLAP', 'Big Clap', { tune: 900, pamt: 0, noise: 0.95, ntone: 1000, ndec: 0.45, clap: 1.0, dec: 0.01, click: 0, rev: 0.4 }),
  D('CLAP', 'Snap', { tune: 1400, pamt: 0, noise: 0.9, ntone: 2500, ndec: 0.05, clap: 0.25, click: 0.4, dec: 0.01, filter: 'HP', cut: 600 }),
  // ---- closed hats
  D('HAT', '808 Closed', { tune: 410, wave: 'METAL', pamt: 0, noise: 0.3, ntone: 9000, ndec: 0.04, dec: 0.04, curve: 0.9, click: 0, filter: 'HP', cut: 7000, res: 0.2, vol: 0.6 }),
  D('HAT', '909 Closed', { tune: 520, wave: 'METAL', pamt: 0, noise: 0.8, ntone: 11000, ndec: 0.035, dec: 0.03, click: 0, filter: 'HP', cut: 8000, vol: 0.6 }),
  D('HAT', 'Tick', { tune: 600, wave: 'METAL', pamt: 0, noise: 0.9, ntone: 14000, ndec: 0.015, dec: 0.01, click: 0, filter: 'HP', cut: 9000, vol: 0.62 }),
  D('HAT', 'Dusty Hat', { tune: 480, wave: 'METAL', pamt: 0, noise: 0.7, ntone: 7000, ndec: 0.045, dec: 0.03, click: 0, crush: 0.2, filter: 'HP', cut: 5000, vol: 0.58 }),
  D('HAT', 'FM Hat', { tune: 3200, pamt: 0, fm: 0.85, rat: 3.5, fmdec: 0.05, dec: 0.05, click: 0, filter: 'HP', cut: 6000, vol: 0.58 }),
  // ---- open hats
  D('OHAT', '808 Open', { tune: 410, wave: 'METAL', pamt: 0, noise: 0.3, ntone: 9000, ndec: 0.4, dec: 0.45, click: 0, filter: 'HP', cut: 7000, vol: 0.56 }),
  D('OHAT', '909 Open', { tune: 520, wave: 'METAL', pamt: 0, noise: 0.75, ntone: 10000, ndec: 0.5, dec: 0.4, click: 0, filter: 'HP', cut: 7500, vol: 0.56 }),
  D('OHAT', 'Sizzle', { tune: 700, wave: 'METAL', pamt: 0, noise: 0.9, ntone: 12000, ndec: 0.8, dec: 0.3, click: 0, filter: 'HP', cut: 8000, dly: 0.2, vol: 0.54 }),
  // ---- toms
  D('TOM', '808 Tom', { tune: 110, pamt: 10, pdec: 0.08, dec: 0.5, click: 0.1 }),
  D('TOM', 'Floor Tom', { tune: 75, pamt: 12, pdec: 0.1, noise: 0.1, ntone: 800, ndec: 0.2, dec: 0.7, click: 0.15 }),
  D('TOM', 'Synth Tom', { tune: 140, wave: 'TRI', pamt: 24, pdec: 0.15, dec: 0.35, click: 0.1, rev: 0.2 }),
  D('TOM', 'Laser', { tune: 220, pamt: 48, pdec: 0.12, dec: 0.3, fm: 0.3, rat: 2, click: 0, dly: 0.3 }),
  // ---- percussion
  D('PERC', 'Rim', { tune: 480, wave: 'TRI', fm: 0.35, rat: 2.33, fmdec: 0.012, pamt: 3, pdec: 0.005, dec: 0.03, click: 0.5, filter: 'BP', cut: 2000, res: 0.3 }),
  D('PERC', 'Cowbell', { tune: 545, wave: 'SQR', pamt: 0, fm: 0.25, rat: 1.5, fmdec: 0.3, dec: 0.25, curve: 0.9, click: 0, filter: 'BP', cut: 900, res: 0.4, vol: 0.62 }),
  D('PERC', 'Clave', { tune: 2400, pamt: 1, dec: 0.04, click: 0.3, vol: 0.62 }),
  D('PERC', 'Woodblock', { tune: 900, wave: 'TRI', pamt: 6, pdec: 0.01, dec: 0.06, fm: 0.2, rat: 2.76, click: 0.2 }),
  D('PERC', 'Shaker', { tune: 900, pamt: 0, noise: 0.95, ntone: 9000, ndec: 0.06, dec: 0.01, click: 0, filter: 'HP', cut: 5000, vol: 0.6 }),
  D('PERC', 'Blip', { tune: 1200, pamt: 24, pdec: 0.02, fm: 0.5, rat: 3, dec: 0.08, click: 0, dly: 0.35, vol: 0.6 }),
  D('PERC', 'Conga', { tune: 220, pamt: 7, pdec: 0.02, dec: 0.25, click: 0.3 }),
  // ---- cymbals
  D('CYMBAL', 'Crash', { tune: 600, wave: 'METAL', pamt: 0, noise: 0.55, ntone: 9000, ndec: 1.5, dec: 1.4, curve: 0.95, click: 0, filter: 'HP', cut: 4000, rev: 0.25, vol: 0.55 }),
  D('CYMBAL', 'Ride', { tune: 800, wave: 'METAL', pamt: 0, noise: 0.2, ntone: 11000, ndec: 0.7, dec: 1.1, click: 0.1, filter: 'HP', cut: 5000, res: 0.3, vol: 0.55 }),
  D('CYMBAL', 'China', { tune: 470, wave: 'METAL', pamt: 0, noise: 0.6, ntone: 6000, ndec: 1.2, dec: 1.0, drive: 0.4, click: 0, filter: 'HP', cut: 3000, vol: 0.5 }),
  D('CYMBAL', 'Swell', { tune: 650, wave: 'METAL', pamt: 0, atk: 0.35, dec: 0.15, click: 0, filter: 'HP', cut: 3500, rev: 0.5, vol: 0.55 }),

  // ---- FM bass
  M('BASS', 'Dirt Bass', { algo: 'STACK', r2: 1, r3: 2, i2: 0.5, i3: 0.2, sub: 0.5, drive: 0.45, dirt: 'TAPE', cut: 700, res: 0.35, fenv: 3, fdec: 0.18, atk: 0.002, dec: 0.3, sus: 0.5, rel: 0.08, mdec: 0.15, menv: 0.7, ktrk: 0.3, drift: 0.2, width: 0.1, glide: 0.06 }),
  M('BASS', 'Reese Grind', { algo: 'FORK', r2: 1, r3: 1, det: 0.55, mw: 'SAW', i2: 0.35, i3: 0.45, fb: 0.3, sub: 0.3, drive: 0.55, dirt: 'FUZZ', cut: 900, res: 0.25, fenv: 1.5, fdec: 0.4, width: 0.6, dec: 1, sus: 0.9, rel: 0.15, menv: 0.2, lfo: [{ wave: 'SMOOTH', rate: 32, depth: 0.2, dest: 'CUTOFF', mode: 'FREE' }] }),
  M('BASS', 'Acid FM', { algo: 'STACK', r2: 2, r3: 1, i2: 0.55, i3: 0.3, fb: 0.25, cut: 380, res: 0.8, fenv: 4.5, fdec: 0.15, drive: 0.5, dirt: 'TAPE', atk: 0.001, dec: 0.2, sus: 0.2, rel: 0.05, mdec: 0.1, menv: 0.9, glide: 0.06, ktrk: 0.4, lfo: [{ wave: 'S&H', rate: 1, depth: 0.14, dest: 'CUTOFF', mode: 'STEP' }] }),
  M('BASS', 'Sub Thump', { algo: 'FORK', r2: 0.5, r3: 1, i2: 0.2, i3: 0.05, sub: 0.8, cut: 300, res: 0.1, fenv: 2, fdec: 0.08, dec: 0.4, sus: 0.5, rel: 0.1, drive: 0.25, width: 0 }),
  M('BASS', 'Rust Bass', { algo: 'RING', r2: 1.5, r3: 0.5, mw: 'SQR', i2: 0.45, i3: 0.6, vol: 1, drive: 0.8, dirt: 'RECT', cut: 2000, res: 0.3, fenv: 2, crush: 0.15, dec: 0.35, sus: 0.6, rel: 0.1, width: 0.15 }),
  // ---- FM lead
  M('LEAD', 'Rust Lead', { algo: 'STACK', r2: 2, r3: 3, mw: 'SAW', i2: 0.45, i3: 0.2, fb: 0.3, drive: 0.5, dirt: 'TAPE', cut: 2500, res: 0.4, fenv: 2, fdec: 0.3, width: 0.5, dec: 0.5, sus: 0.6, rel: 0.2, dly: 0.3, rev: 0.15, drift: 0.25 }),
  M('LEAD', 'Glass Lead', { algo: 'STACK', r2: 2, r3: 3, i2: 0.35, i3: 0.2, atk: 0.005, dec: 0.4, sus: 0.6, rel: 0.2, mdec: 0.3, menv: 0.5, cut: 7000, res: 0.1, fenv: 1, width: 0.4, drive: 0.15, dly: 0.3, rev: 0.2 }),
  M('LEAD', 'Screamer', { algo: 'CHAOS', r2: 1, r3: 2, i2: 0.5, i3: 0.4, fb: 0.4, drive: 0.7, dirt: 'FUZZ', cut: 3000, res: 0.5, fenv: 1.5, width: 0.3, dec: 0.4, sus: 0.7, rel: 0.15, dly: 0.2 }),
  M('LEAD', 'FB Saw', { algo: 'STACK', r2: 1, r3: 1, i2: 0.55, i3: 0.3, fb: 0.6, cut: 4000, res: 0.2, width: 0.5, drive: 0.3, dec: 0.4, sus: 0.7, rel: 0.15, dly: 0.2 }),
  // ---- FM bells
  M('BELL', 'Crystal Bell', { algo: 'FORK', r2: 3.5, r3: 14, i2: 0.45, i3: 0.15, atk: 0.001, dec: 1.8, sus: 0, rel: 1.5, mdec: 1.0, menv: 0.7, filt: 'LP12', cut: 12000, fenv: 0, width: 0.4, rev: 0.35, dly: 0.2, drive: 0 }),
  M('BELL', 'Tape Bell', { algo: 'FORK', r2: 3.5, r3: 7, i2: 0.4, i3: 0.2, dec: 1.4, sus: 0, rel: 1.2, mdec: 0.6, filt: 'LP12', cut: 6000, fenv: 0.5, crush: 0.12, drift: 0.5, width: 0.4, rev: 0.4, drive: 0.25 }),
  M('BELL', 'Tine', { algo: 'FORK', r2: 1, r3: 14, i2: 0.3, i3: 0.25, mdec: 0.25, menv: 0.8, dec: 1.2, sus: 0, rel: 0.8, filt: 'LP12', cut: 9000, fenv: 0, width: 0.3, rev: 0.2, drive: 0.1 }),
  M('BELL', 'Gamelan', { algo: 'STACK', r2: 5.4, r3: 3.14, i2: 0.5, i3: 0.3, det: 0.4, dec: 1.5, sus: 0, rel: 1.2, mdec: 0.8, filt: 'LP12', cut: 10000, fenv: 0, rev: 0.4, width: 0.3 }),
  // ---- FM plucks
  M('PLUCK', 'Kalimba', { algo: 'STACK', r2: 7, r3: 1, i2: 0.4, i3: 0.1, dec: 0.4, sus: 0, rel: 0.3, mdec: 0.05, menv: 1, filt: 'LP12', cut: 8000, fenv: 0, rev: 0.2, width: 0.2 }),
  M('PLUCK', 'Dark Pluck', { algo: 'STACK', r2: 1, r3: 2, mw: 'TRI', i2: 0.5, i3: 0.2, dec: 0.3, sus: 0, rel: 0.2, mdec: 0.08, menv: 1, cut: 450, res: 0.45, fenv: 5, fdec: 0.12, drive: 0.4, dly: 0.3, width: 0.3 }),
  M('PLUCK', 'Pluck', { algo: 'STACK', r2: 1, r3: 2, vol: 0.92, i2: 0.5, i3: 0.2, dec: 0.25, sus: 0, rel: 0.2, mdec: 0.08, menv: 1, cut: 2500, fenv: 3, fdec: 0.15, dly: 0.3, width: 0.3 }),
  M('PLUCK', 'Marimba', { algo: 'FORK', r2: 4, r3: 10, i2: 0.35, i3: 0.15, dec: 0.5, sus: 0, rel: 0.3, mdec: 0.03, menv: 1, filt: 'LP12', cut: 9000, fenv: 0 }),
  // ---- FM pads
  M('PAD', 'Soft Pad', { algo: 'PAIR', r2: 1, r3: 2, i2: 0.25, i3: 0.35, det: 0.6, atk: 0.6, dec: 1.5, sus: 0.7, rel: 1.5, mdec: 1.5, menv: 0.3, cut: 3000, fenv: 0.5, fdec: 1, width: 0.8, rev: 0.5 }),
  M('PAD', 'Grit Pad', { algo: 'PAIR', r2: 1, r3: 2, mw: 'TRI', i2: 0.3, i3: 0.4, det: 0.5, noise: 0.15, drive: 0.35, atk: 0.7, dec: 2, sus: 0.8, rel: 1.6, cut: 1400, res: 0.3, fenv: 0.5, width: 0.85, rev: 0.45, lfo: [{ wave: 'SINE', rate: 64, depth: 0.25, dest: 'CUTOFF', mode: 'FREE' }] }),
  M('PAD', 'Choir-ish', { algo: 'FORK', r2: 2, r3: 3, i2: 0.2, i3: 0.15, det: 0.7, atk: 0.4, dec: 2, sus: 0.8, rel: 1.2, cut: 2500, res: 0.2, fenv: 0.3, width: 0.9, rev: 0.6 }),
  // ---- FM fx
  M('FX', 'Zap', { algo: 'STACK', r2: 8, r3: 11, vol: 1, drive: 0.35, i2: 0.8, i3: 0.6, fb: 0.6, mdec: 0.05, menv: 1, dec: 0.15, sus: 0, rel: 0.1, fenv: 4, fdec: 0.06, cut: 1400, dly: 0.4 }),
  M('FX', 'Robot', { algo: 'PAIR', r2: 1.5, r3: 0.5, i2: 0.7, i3: 0.4, fold: 0.7, dec: 0.3, sus: 0.5, rel: 0.1, cut: 3000, drive: 0.3, dirt: 'CLIP' }),
  M('FX', 'Glitch', { algo: 'BLEND', r2: 11, vol: 1, drive: 0.3, r3: 0.25, i2: 0.9, i3: 0.7, fb: 0.8, mdec: 0.02, menv: 1, dec: 0.1, sus: 0, rel: 0.06, cut: 6000, crush: 0.3, dly: 0.35, lfo: [{ wave: 'S&H', rate: 1, depth: 0.4, dest: 'RATIO 2', mode: 'STEP' }] }),
  M('FX', 'Noise Sweep', { algo: 'FORK', r2: 0.5, r3: 14, i2: 0.3, i3: 0.3, noise: 0.7, atk: 0.3, dec: 1, sus: 0.6, rel: 0.6, filt: 'BP', cut: 600, res: 0.6, fenv: 0, dly: 0.3, rev: 0.4, lfo: [{ wave: 'TRI', rate: 32, depth: 0.45, dest: 'CUTOFF', mode: 'FREE' }] }),
];

for (const pr of FACTORY) if (pr.p.length !== NPARAMS[pr.type]) throw new Error(`bad preset ${pr.name}`);

export const presetsFor = (type, cat, user = []) =>
  FACTORY.filter((p) => p.type === type && p.cat === cat).concat(user.filter((p) => p.type === type && p.cat === cat));

export const findPreset = (name, type) => FACTORY.find((p) => p.name === name && p.type === type);
