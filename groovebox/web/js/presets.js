// Factory presets. Written in physical units, converted to normalized params.
import {
  DRUM, FM, BREAK, CHORD, STRETCH, BASS, NPARAMS, ST_ALGOS, ST_BARS, ST_TUNE_SRC, BS_WAVES, BS_FILTERS, BS_DIRT, SCALE_NAMES, WT_NAMES, FEELS, STRUM_DIRS, ARP_MODES, defaultParams, DRUM_WAVES, DRUM_RATIOS, FILTER_TYPES, FM_ALGOS, FM_RATIOS, enumValue,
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

export const BREAK_CATS = ['JUNGLE', 'DNB', 'BREAKCORE', 'HALFTIME', 'RAW'];
export const BREAK_CAT_LABEL = { JUNGLE: 'Jungle', DNB: 'Drum & bass', BREAKCORE: 'Breakcore', HALFTIME: 'Halftime', RAW: 'Raw break' };
export const CHORD_CATS = ['PAD', 'KEYS', 'STAB', 'PLUCK', 'DREAM'];
export const CHORD_CAT_LABEL = { PAD: 'Pads', KEYS: 'Keys', STAB: 'Stabs', PLUCK: 'Plucks · strums', DREAM: 'Dream · arps' };
export const STRETCH_CATS = ['VOX', 'JUNGLE', 'WERP', 'CLOUD'];
export const STRETCH_CAT_LABEL = { VOX: 'Clean vocal', JUNGLE: 'Jungle stretch', WERP: 'Werp loop', CLOUD: 'Cloud' };
export const BASS_CATS = ['SUB', 'ACID', 'BOUNCE', 'GARAGE', 'ROLLER'];
export const BASS_CAT_LABEL = { SUB: 'Sub', ACID: 'Acid', BOUNCE: 'Bounce', GARAGE: 'Garage', ROLLER: 'Roller (DnB)' };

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

// ---- RAZOR (breaks): physical units ----
function brk(s) {
  const p = defaultParams(BREAK);
  const set = (i, v) => { if (v !== undefined) p[i] = Math.max(0, Math.min(1, v)); };
  set(0, s.pitch !== undefined ? enumValue(s.pitch + 24, 49) : undefined);
  set(1, s.fit !== undefined ? enumValue(s.fit ? 1 : 0, 2) : undefined);
  set(3, s.bend !== undefined ? enumValue(s.bend + 24, 49) : undefined);
  set(4, s.len !== undefined ? (s.len - 0.05) / 0.95 : undefined);
  set(5, s.atk !== undefined ? inv(s.atk, 0.0005, 0.08) : undefined);
  set(6, s.rel !== undefined ? inv(s.rel, 0.002, 0.4) : undefined);
  set(8, s.filter ? opt(FILTER_TYPES, s.filter) : undefined);
  set(9, s.cut !== undefined ? inv(s.cut, 40, 20000) : undefined);
  set(10, s.res !== undefined ? s.res / 0.95 : undefined);
  set(11, s.drive);
  set(12, s.bits !== undefined ? (16 - s.bits) / 12 : undefined);
  set(13, s.ds !== undefined ? Math.sqrt((s.ds - 1) / 31) : undefined);
  set(14, s.comb);
  set(16, s.cfb !== undefined ? s.cfb / 0.96 : undefined);
  set(17, s.ring !== undefined ? enumValue(s.ring ? 1 : 0, 2) : undefined);
  set(18, s.bass !== undefined ? s.bass / 24 + 0.5 : undefined);
  set(19, s.tape);
  set(20, s.vol);
  set(22, s.dly);
  set(23, s.rev);
  return p;
}
const B = (cat, name, s) => ({ type: BREAK, cat, name, p: brk(s), brk: s.brk ?? 0 });

// ---- CANOPY (chords) ----
function chd(s) {
  const p = defaultParams(CHORD);
  const set = (i, v) => { if (v !== undefined) p[i] = Math.max(0, Math.min(1, v)); };
  set(0, s.table ? opt(WT_NAMES, s.table) : undefined);
  set(1, s.morph);
  set(2, s.menv !== undefined ? s.menv / 2 + 0.5 : undefined);
  set(3, s.mdec !== undefined ? inv(s.mdec, 0.01, 6) : undefined);
  set(4, s.mlfo);
  set(5, s.mrate !== undefined ? nearest(LFO_RATES, s.mrate) : undefined);
  set(6, s.det !== undefined ? Math.sqrt(s.det / 40) : undefined);
  set(7, s.spread);
  set(8, s.filt ? opt(FM_FILTERS, s.filt) : undefined);
  set(9, s.cut !== undefined ? inv(s.cut, 40, 18000) : undefined);
  set(10, s.res);
  set(11, s.fenv !== undefined ? s.fenv / 12 + 0.5 : undefined);
  set(12, s.fdec !== undefined ? inv(s.fdec, 0.01, 6) : undefined);
  set(13, s.drive);
  set(14, s.chorus);
  set(15, s.sub);
  set(16, s.atk !== undefined ? inv(s.atk, 0.001, 4) : undefined);
  set(17, s.dec !== undefined ? inv(s.dec, 0.01, 8) : undefined);
  set(18, s.sus);
  set(19, s.rel !== undefined ? inv(s.rel, 0.005, 8) : undefined);
  set(20, s.vol);
  set(22, s.dly);
  set(23, s.rev);
  set(24, s.feel ? opt(FEELS, s.feel) : undefined);
  set(25, s.strum !== undefined ? enumValue(s.strum - 1, 10) : undefined);
  set(26, s.dir ? opt(STRUM_DIRS, s.dir) : undefined);
  set(27, s.arp ? opt(ARP_MODES, s.arp) : undefined);
  set(28, s.arate !== undefined ? enumValue(s.arate, 6) : undefined);
  set(29, s.aoct !== undefined ? enumValue(s.aoct - 1, 4) : undefined);
  set(30, s.agate !== undefined ? (s.agate - 0.1) / 0.9 : undefined);
  return p;
}
const C = (cat, name, s) => ({ type: CHORD, cat, name, p: chd(s) });

FACTORY.push(
  // ---- breaks (brk = which built-in break the category starts with)
  B('JUNGLE', 'Classic Chop', { brk: 0, rel: 0.012, cut: 20000, drive: 0.15, bass: 3, rev: 0.05 }),
  B('JUNGLE', 'Dusty Pitch', { brk: 1, pitch: -2, rel: 0.02, cut: 9000, drive: 0.25, tape: 0.35, bass: 4, bits: 12 }),
  B('JUNGLE', 'Ragga Room', { brk: 0, rel: 0.03, ring: 1, cut: 12000, drive: 0.2, rev: 0.18, dly: 0.12, bass: 2 }),
  B('JUNGLE', 'Hardstep', { brk: 4, rel: 0.008, drive: 0.4, bass: 5, cut: 16000, res: 0.15 }),
  B('DNB', 'Rolling', { brk: 5, rel: 0.012, cut: 20000, drive: 0.2, bass: 4, rev: 0.06 }),
  B('DNB', 'Liquid Air', { brk: 1, rel: 0.03, ring: 1, cut: 7000, res: 0.15, tape: 0.2, rev: 0.22, dly: 0.1 }),
  B('DNB', 'Neuro Tight', { brk: 2, rel: 0.006, drive: 0.55, bass: 6, filter: 'LP', cut: 11000, res: 0.3, bits: 13 }),
  B('BREAKCORE', 'Shredder', { brk: 4, rel: 0.004, drive: 0.7, bits: 9, ds: 3, bass: 4, cut: 20000 }),
  B('BREAKCORE', 'Storm Chop', { brk: 2, rel: 0.006, drive: 0.5, comb: 0.15, cfb: 0.7, bass: 3, dly: 0.08 }),
  B('BREAKCORE', 'Glitch Grind', { brk: 0, rel: 0.004, drive: 0.85, bits: 7, ds: 6, tape: 0.3, bass: 5 }),
  B('HALFTIME', 'Heavy Half', { brk: 3, rel: 0.02, pitch: -3, drive: 0.35, bass: 6, cut: 14000, rev: 0.1 }),
  B('HALFTIME', 'Murk', { brk: 3, rel: 0.03, pitch: -5, cut: 3500, res: 0.25, tape: 0.5, bass: 5, rev: 0.15 }),
  B('RAW', 'Straight', { brk: 1, rel: 0.012 }),
  B('RAW', 'Lo-Fi Sampler', { brk: 1, rel: 0.015, bits: 12, ds: 2, cut: 10000, tape: 0.25 }),
  B('RAW', 'Tape Warm', { brk: 3, rel: 0.02, tape: 0.6, drive: 0.2, bass: 2 }),
  // ---- chords
  C('PAD', 'Canopy Pad', { table: 'STRINGS', morph: 0.35, menv: 0.2, mdec: 2, mlfo: 0.25, mrate: 64, det: 9, spread: 0.7, cut: 2600, res: 0.15, fenv: 1, fdec: 1.5, chorus: 0.55, atk: 0.6, dec: 2, sus: 0.8, rel: 1.6, rev: 0.4, dly: 0.1 }),
  C('PAD', 'Glass Haze', { table: 'GLASS', morph: 0.2, menv: 0.4, mdec: 3, mlfo: 0.3, mrate: 32, det: 6, spread: 0.8, filt: 'LP12', cut: 6000, fenv: 0.5, chorus: 0.6, atk: 0.9, dec: 2.5, sus: 0.7, rel: 2.2, rev: 0.5 }),
  C('PAD', 'Choir Moss', { table: 'VOCAL', morph: 0.25, menv: 0.25, mdec: 2.5, mlfo: 0.35, mrate: 64, det: 11, spread: 0.75, cut: 3200, res: 0.1, chorus: 0.5, atk: 0.7, dec: 2, sus: 0.85, rel: 1.8, rev: 0.5, vol: 0.78 }),
  C('PAD', 'Dark Bloom', { table: 'ANALOG', morph: 0.55, menv: -0.3, mdec: 3, det: 14, spread: 0.6, cut: 900, res: 0.3, fenv: 2, fdec: 2.5, drive: 0.35, sub: 0.3, chorus: 0.4, atk: 0.5, dec: 3, sus: 0.7, rel: 1.5, rev: 0.35 }),
  C('KEYS', 'Velvet Keys', { table: 'ORGAN', morph: 0.3, menv: 0.15, mdec: 0.6, det: 4, spread: 0.5, filt: 'LP12', cut: 4200, fenv: 1.5, fdec: 0.5, chorus: 0.35, atk: 0.004, dec: 1.4, sus: 0.45, rel: 0.5, rev: 0.2, feel: 'HUMAN' }),
  C('KEYS', 'Tine Rhodes', { table: 'GLASS', morph: 0.15, menv: 0.35, mdec: 0.4, det: 3, spread: 0.55, filt: 'LP12', cut: 5000, fenv: 1, fdec: 0.6, drive: 0.2, chorus: 0.45, atk: 0.002, dec: 1.8, sus: 0.3, rel: 0.6, rev: 0.2, feel: 'HUMAN' }),
  C('KEYS', 'Organ Bar', { table: 'ORGAN', morph: 0.6, det: 2, spread: 0.4, filt: 'LP12', cut: 9000, drive: 0.25, chorus: 0.6, atk: 0.003, dec: 0.5, sus: 0.9, rel: 0.12, rev: 0.15 }),
  C('STAB', 'Rave Stab', { table: 'ANALOG', morph: 0.45, menv: 0.3, mdec: 0.15, det: 18, spread: 0.6, cut: 1800, res: 0.35, fenv: 3.5, fdec: 0.18, drive: 0.4, chorus: 0.3, atk: 0.001, dec: 0.35, sus: 0.2, rel: 0.15, dly: 0.25, rev: 0.15 }),
  C('STAB', 'Garage Organ', { table: 'ORGAN', morph: 0.7, det: 5, spread: 0.45, filt: 'BP', cut: 1600, res: 0.25, fenv: 1, fdec: 0.15, drive: 0.3, chorus: 0.25, atk: 0.001, dec: 0.25, sus: 0.3, rel: 0.1, dly: 0.2 }),
  C('STAB', 'Dub Chord', { table: 'PWM', morph: 0.3, menv: 0.2, mdec: 0.2, det: 8, spread: 0.5, cut: 1200, res: 0.45, fenv: 2.5, fdec: 0.2, drive: 0.3, atk: 0.002, dec: 0.3, sus: 0.15, rel: 0.25, dly: 0.45, rev: 0.25 }),
  C('STAB', 'Grit Stab', { table: 'FOLD', morph: 0.4, menv: 0.4, mdec: 0.12, det: 12, spread: 0.5, cut: 2200, res: 0.3, fenv: 2, fdec: 0.15, drive: 0.65, sub: 0.25, atk: 0.001, dec: 0.3, sus: 0.25, rel: 0.12, vol: 0.62 }),
  C('PLUCK', 'Harp Strum', { table: 'GLASS', morph: 0.3, menv: 0.3, mdec: 0.3, det: 4, spread: 0.85, filt: 'LP12', cut: 5000, fenv: 2, fdec: 0.35, chorus: 0.3, atk: 0.001, dec: 0.9, sus: 0, rel: 0.8, rev: 0.35, feel: 'STRUM', strum: 3, dir: 'UP' }),
  C('PLUCK', 'Arp Glass', { table: 'SYNC', morph: 0.2, menv: 0.4, mdec: 0.15, det: 6, spread: 0.7, cut: 3000, res: 0.3, fenv: 3, fdec: 0.15, atk: 0.001, dec: 0.35, sus: 0, rel: 0.3, dly: 0.35, rev: 0.2, feel: 'ARP', arp: 'UP', arate: 2, aoct: 2, agate: 0.5 }),
  C('PLUCK', 'Guitar Strum', { table: 'STRINGS', morph: 0.5, menv: 0.3, mdec: 0.25, det: 5, spread: 0.6, cut: 2800, res: 0.15, fenv: 2, fdec: 0.3, drive: 0.25, atk: 0.001, dec: 0.8, sus: 0.1, rel: 0.4, rev: 0.15, feel: 'STRUM', strum: 7, dir: 'ALT' }),
  C('DREAM', 'Morph Drift', { table: 'VOCAL', morph: 0.1, menv: 0.6, mdec: 4, mlfo: 0.5, mrate: 32, det: 10, spread: 0.85, cut: 4000, res: 0.15, chorus: 0.6, atk: 1.2, dec: 3, sus: 0.8, rel: 2.5, rev: 0.6, dly: 0.2 }),
  C('DREAM', 'Sync Sweep', { table: 'SYNC', morph: 0.0, menv: 0.8, mdec: 2.5, det: 9, spread: 0.7, cut: 3500, res: 0.25, fenv: 1, fdec: 2, drive: 0.2, chorus: 0.4, atk: 0.3, dec: 2.5, sus: 0.6, rel: 1.8, rev: 0.45, dly: 0.25 }),
  C('DREAM', 'Arp Rain', { table: 'GLASS', morph: 0.4, mlfo: 0.4, mrate: 16, det: 5, spread: 0.9, filt: 'LP12', cut: 6000, fenv: 1, fdec: 0.3, chorus: 0.45, atk: 0.002, dec: 0.6, sus: 0.2, rel: 0.7, rev: 0.5, dly: 0.35, feel: 'ARP', arp: 'UP-DN', arate: 0, aoct: 3, agate: 0.7 }),
);

// ---- TAFFY (stretch) ----
function taffy(s) {
  const p = defaultParams(STRETCH);
  const set = (i, v) => { if (v !== undefined) p[i] = Math.max(0, Math.min(1, v)); };
  set(0, s.algo ? opt(ST_ALGOS, s.algo) : undefined);
  set(1, s.bars !== undefined ? enumValue(ST_BARS.indexOf(s.bars), ST_BARS.length) : undefined);
  set(5, s.pitch !== undefined ? enumValue(s.pitch + 24, 49) : undefined);
  set(6, s.fine !== undefined ? s.fine / 200 + 0.5 : undefined);
  set(7, s.grain !== undefined ? inv(s.grain, 0.008, 0.25) : undefined);
  set(8, s.tex);
  set(9, s.skew !== undefined ? s.skew / 2 + 0.5 : undefined);
  set(10, s.beat !== undefined ? enumValue(s.beat, 4) : undefined);
  set(11, s.rev !== undefined ? enumValue(s.rev ? 1 : 0, 2) : undefined);
  set(12, s.tune);
  set(13, s.speed !== undefined ? inv(s.speed, 0.001, 0.4) : undefined);
  set(14, s.src ? opt(ST_TUNE_SRC, s.src) : undefined);
  set(15, s.atk !== undefined ? inv(s.atk, 0.001, 1) : undefined);
  set(16, s.rel !== undefined ? inv(s.rel, 0.005, 2) : undefined);
  set(17, s.tone !== undefined ? s.tone / 2 + 0.5 : undefined);
  set(18, s.drive);
  set(19, s.form !== undefined ? s.form / 2 + 0.5 : undefined);
  set(20, s.vol);
  set(22, s.dly);
  set(23, s.verb);
  set(24, s.glide !== undefined ? inv(s.glide, 0.001, 0.5) : undefined);
  return p;
}
const S = (cat, name, s) => ({ type: STRETCH, cat, name, p: taffy(s), smp: s.smp || 'v:0' });

// ---- UNDERTOW (bass) ----
function bass(s) {
  const p = defaultParams(BASS);
  const set = (i, v) => { if (v !== undefined) p[i] = Math.max(0, Math.min(1, v)); };
  set(0, s.wave ? opt(BS_WAVES, s.wave) : undefined);
  set(1, s.sub);
  set(2, s.subOct !== undefined ? enumValue(s.subOct - 1, 2) : undefined);
  set(3, s.det !== undefined ? Math.sqrt(s.det / 40) : undefined);
  set(4, s.penv !== undefined ? Math.sqrt(s.penv / 24) : undefined);
  set(5, s.pdec !== undefined ? inv(s.pdec, 0.005, 0.5) : undefined);
  set(6, s.glide !== undefined ? inv(s.glide, 0.005, 0.4) : undefined);
  set(7, s.accent);
  set(8, s.filter ? opt(BS_FILTERS, s.filter) : undefined);
  set(9, s.cut !== undefined ? inv(s.cut, 30, 12000) : undefined);
  set(10, s.res);
  set(11, s.env !== undefined ? s.env / 7 : undefined);
  set(12, s.fdec !== undefined ? inv(s.fdec, 0.01, 2) : undefined);
  set(13, s.ktrk);
  set(14, s.atk !== undefined ? inv(s.atk, 0.001, 0.5) : undefined);
  set(15, s.dec !== undefined ? inv(s.dec, 0.01, 4) : undefined);
  set(16, s.sus);
  set(17, s.rel !== undefined ? inv(s.rel, 0.005, 2) : undefined);
  set(18, s.drive);
  set(19, s.dirt ? opt(BS_DIRT, s.dirt) : undefined);
  set(20, s.vol);
  set(22, s.dly);
  set(23, s.verb);
  set(24, s.wob);
  set(25, s.wrate !== undefined ? nearest(LFO_RATES, s.wrate) : undefined);
  return p;
}
const U = (cat, name, s) => ({ type: BASS, cat, name, p: bass(s) });

FACTORY.push(
  // ---- TAFFY: smp = the sample the sound starts with (v: built-in vocal, b: built-in break)
  S('VOX', 'Clean Stretch', { smp: 'v:0', algo: 'SMOOTH', bars: 8, atk: 0.01, rel: 0.2, verb: 0.15 }),
  S('VOX', 'Tuned Soul', { smp: 'v:0', algo: 'SMOOTH', bars: 8, tune: 0.9, speed: 0.04, atk: 0.01, rel: 0.2, verb: 0.2, dly: 0.08 }),
  S('VOX', 'Robot Hook', { smp: 'v:2', algo: 'SMOOTH', bars: 8, tune: 1, speed: 0.001, drive: 0.2, atk: 0.005, rel: 0.1, dly: 0.15 }),
  S('VOX', 'Deep Down', { smp: 'v:0', algo: 'SMOOTH', bars: 8, pitch: -7, form: 0.35, tone: -0.35, atk: 0.01, rel: 0.25, verb: 0.2 }),
  S('VOX', 'Chipmunk', { smp: 'v:2', algo: 'SMOOTH', bars: 8, pitch: 7, form: 0.4, tone: 0.2, atk: 0.005, rel: 0.1 }),
  S('JUNGLE', 'Sampler Stretch', { smp: 'v:0', algo: 'JUNGLE', bars: 8, grain: 0.045, tex: 0.08, drive: 0.15, atk: 0.005, rel: 0.1, verb: 0.1 }),
  S('JUNGLE', 'Metal Vox', { smp: 'v:2', algo: 'JUNGLE', bars: 8, grain: 0.018, tex: 0.04, drive: 0.3, tone: 0.15, atk: 0.003, rel: 0.08, dly: 0.15 }),
  S('JUNGLE', 'Ragga Time', { smp: 'v:2', algo: 'JUNGLE', bars: 4, grain: 0.07, tex: 0.15, pitch: -3, drive: 0.25, atk: 0.003, rel: 0.1, verb: 0.15 }),
  S('JUNGLE', 'Stretched Break', { smp: 'b:0', algo: 'JUNGLE', bars: 4, grain: 0.06, tex: 0.1, drive: 0.2, atk: 0.002, rel: 0.05 }),
  S('WERP', 'Beat Lock', { smp: 'b:1', algo: 'WERP', bars: 2, beat: 1, tex: 0.2, atk: 0.002, rel: 0.05 }),
  S('WERP', 'Werp Vox', { smp: 'v:2', algo: 'WERP', bars: 4, beat: 2, tex: 0.35, atk: 0.003, rel: 0.1, dly: 0.12 }),
  S('WERP', 'Skew Squeeze', { smp: 'b:4', algo: 'WERP', bars: 2, beat: 1, tex: 0.15, skew: 0.6, drive: 0.25, atk: 0.002, rel: 0.05 }),
  S('WERP', 'Gate Chops', { smp: 'v:0', algo: 'WERP', bars: 8, beat: 0, tex: 0.02, atk: 0.002, rel: 0.05, dly: 0.2 }),
  S('CLOUD', 'Vapour', { smp: 'v:1', algo: 'CLOUD', bars: 16, grain: 0.14, tex: 0.5, atk: 0.4, rel: 1.2, verb: 0.45, dly: 0.15, tone: -0.2 }),
  S('CLOUD', 'Choir Smear', { smp: 'v:1', algo: 'CLOUD', bars: 8, grain: 0.09, tex: 0.3, tune: 0.6, speed: 0.1, src: 'CHORDS', atk: 0.2, rel: 0.8, verb: 0.4 }),
  S('CLOUD', 'Hum Drone', { smp: 'v:3', algo: 'CLOUD', bars: 16, grain: 0.2, tex: 0.6, pitch: -12, form: 0.3, atk: 0.6, rel: 1.5, verb: 0.5, tone: -0.4 }),
  // ---- UNDERTOW
  U('SUB', 'Pure Sub', { wave: 'SINE', sub: 0.2, cut: 600, res: 0, env: 0.2, ktrk: 0.6, atk: 0.003, dec: 1, sus: 0.9, rel: 0.08, drive: 0.12, glide: 0.06 }),
  U('SUB', 'Warm Sub', { wave: 'TRI', sub: 0.45, cut: 420, res: 0.05, env: 0.8, fdec: 0.2, ktrk: 0.5, atk: 0.004, dec: 1, sus: 0.85, rel: 0.1, drive: 0.3, glide: 0.06 }),
  U('SUB', '808 Glide', { wave: 'SINE', sub: 0.1, penv: 7, pdec: 0.04, cut: 2000, env: 0.5, atk: 0.001, dec: 1.4, sus: 0.6, rel: 0.4, drive: 0.45, dirt: 'SOFT', glide: 0.12 }),
  U('SUB', 'Dub Weight', { wave: 'SINE', sub: 0.35, subOct: 2, cut: 300, env: 0.5, atk: 0.006, dec: 1.2, sus: 0.85, rel: 0.2, drive: 0.25, verb: 0.05 }),
  U('ACID', 'Squelch 303', { wave: 'SAW', sub: 0, filter: 'ACID', cut: 300, res: 0.78, env: 3.8, fdec: 0.18, accent: 0.75, ktrk: 0.3, atk: 0.002, dec: 0.3, sus: 0.65, rel: 0.05, drive: 0.35, glide: 0.06, dly: 0.12 }),
  U('ACID', 'Square Acid', { wave: 'SQR', filter: 'ACID', cut: 260, res: 0.72, env: 3.2, fdec: 0.25, accent: 0.7, ktrk: 0.3, atk: 0.002, dec: 0.3, sus: 0.6, rel: 0.05, drive: 0.5, dirt: 'HARD', glide: 0.07 }),
  U('ACID', 'Rubber Acid', { wave: 'SAW', sub: 0.25, filter: 'LADDER', cut: 400, res: 0.6, env: 2.8, fdec: 0.12, accent: 0.6, ktrk: 0.3, atk: 0.002, dec: 0.25, sus: 0.5, rel: 0.04, drive: 0.3, glide: 0.05 }),
  U('BOUNCE', 'Bounce Donk', { wave: 'PULSE', sub: 0.4, penv: 9, pdec: 0.03, cut: 900, res: 0.35, env: 2, fdec: 0.12, atk: 0.001, dec: 0.25, sus: 0.35, rel: 0.06, drive: 0.35, ktrk: 0.4 }),
  U('BOUNCE', 'Organ Bounce', { wave: 'SQR', sub: 0.5, cut: 1400, res: 0.2, env: 1.5, fdec: 0.15, filter: 'LP12', atk: 0.002, dec: 0.3, sus: 0.45, rel: 0.06, drive: 0.25, ktrk: 0.5 }),
  U('BOUNCE', 'Pluck Hop', { wave: 'SAW', sub: 0.35, penv: 4, pdec: 0.02, cut: 500, res: 0.45, env: 3, fdec: 0.09, atk: 0.001, dec: 0.18, sus: 0.2, rel: 0.05, drive: 0.3 }),
  U('GARAGE', 'Reese 2-Step', { wave: 'SAW', det: 22, sub: 0.45, cut: 700, res: 0.15, env: 1, fdec: 0.3, ktrk: 0.4, atk: 0.004, dec: 0.8, sus: 0.8, rel: 0.12, drive: 0.35, glide: 0.08 }),
  U('GARAGE', 'Wobble Garage', { wave: 'SQR', det: 9, sub: 0.4, cut: 380, res: 0.45, env: 1.2, fdec: 0.2, atk: 0.003, dec: 0.6, sus: 0.8, rel: 0.1, drive: 0.4, wob: 0.55, wrate: 4, glide: 0.08 }),
  U('GARAGE', 'Speed Bass', { wave: 'PULSE', det: 6, sub: 0.5, cut: 1000, res: 0.3, env: 1.5, fdec: 0.15, filter: 'LP12', atk: 0.002, dec: 0.4, sus: 0.6, rel: 0.08, drive: 0.4, dirt: 'FOLD', glide: 0.06 }),
  U('ROLLER', 'Rolling Reese', { wave: 'SAW', det: 28, sub: 0.55, cut: 520, res: 0.2, env: 0.8, fdec: 0.5, ktrk: 0.3, atk: 0.004, dec: 1.5, sus: 0.85, rel: 0.15, drive: 0.5, glide: 0.1, wob: 0.15, wrate: 16 }),
  U('ROLLER', 'Jungle Sub', { wave: 'SINE', sub: 0.3, penv: 3, pdec: 0.05, cut: 800, env: 0.4, atk: 0.002, dec: 1.2, sus: 0.8, rel: 0.25, drive: 0.4, glide: 0.15 }),
  U('ROLLER', 'Neuro Growl', { wave: 'SAW', det: 15, sub: 0.35, filter: 'LADDER', cut: 260, res: 0.55, env: 2.2, fdec: 0.35, atk: 0.003, dec: 0.9, sus: 0.7, rel: 0.1, drive: 0.75, dirt: 'FOLD', wob: 0.4, wrate: 2, glide: 0.08 }),
);

for (const pr of FACTORY) if (pr.p.length !== NPARAMS[pr.type]) throw new Error(`bad preset ${pr.name}`);

export const presetsFor = (type, cat, user = []) =>
  FACTORY.filter((p) => p.type === type && p.cat === cat).concat(user.filter((p) => p.type === type && p.cat === cat));

export const findPreset = (name, type) => FACTORY.find((p) => p.name === name && p.type === type);
