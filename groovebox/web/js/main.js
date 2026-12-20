// FizzBox: views (home clips + punch FX, machine pages, mixer), state handling and engine bridge.
import {
  DRUM, FM, BREAK, CHORD, STRETCH, BASS, NTRACKS, MAXSTEPS, PARAMS, PAGES, SPEEDS, SPEED_LABELS, DELAY_LABELS, MASTER_DEFAULTS,
  P_VOL, P_PAN, P_DLY, enumIndex, enumValue, BRK_PITCH, BRK_REV, BRK_COMB,
  ST_BARS, ST_BARS_LBL, ST_BARS_P, ST_START, ST_END, ST_FROM, ST_PITCH, ST_SKEW, ST_REV, ST_TUNE, ST_ALGO,
} from './params.js';
import {
  FACTORY, DRUM_CATS, FM_CATS, DRUM_CAT_LABEL, FM_CAT_LABEL, BREAK_CATS, BREAK_CAT_LABEL, CHORD_CATS, CHORD_CAT_LABEL, presetsFor,
  STRETCH_CATS, STRETCH_CAT_LABEL, BASS_CATS, BASS_CAT_LABEL,
} from './presets.js';
import { VOX, synthVox, analysePitch, MAX_VOX_SECONDS } from './stretch.js';
import {
  genBass, resolveBass, harmonyFor, chordSource, setBassNote, inChord, bassRegister, tok,
} from './bassgen.js';
import {
  GEN_DEFS, SCALES, NOTE_NAMES, genDrumRhythm, genFM, euclid, mutate, diceSound, refreshNotes, degToNote, noteName,
  scaleOf, defaultMask, pick, genBreak, genChordSteps,
} from './gen.js';
import { CHANGES } from './breakgen.js';
import {
  newProject, newStep, newTrack, applyCatGen, cleanTrack, trackMsg, stepMsg, STARTER, chordsMsg, slicesMsg, padMsg,
  loadAutosave, saveAutosave, listProjects, saveProjectAs, loadProject, deleteProject, loadUserPresets, saveUserPresets,
} from './state.js';
import {
  BUILTIN, SLICE_COUNTS, BARS_OPTS, CHOP_MODES, defaultChop, prepare, chop, peaks, synthBreak, storeSample, loadSample,
} from './breaks.js';
import {
  POOL, VOICINGS, THICKEN, NPADS, PC, noteLabel, padNotes, padName, typeLabel, LIST_STYLES, LIST_TOTAL, PROGRESSIONS,
  listRow, listPads,
} from './chords.js';
import { Tile } from './tile.js';
import { PunchPads } from './punch.js';

const $ = (s) => document.querySelector(s);
const $$ = (s) => document.querySelectorAll(s);
const h = (tag, cls, text) => {
  const e = document.createElement(tag);
  if (cls) e.className = cls;
  if (text !== undefined) e.textContent = text;
  return e;
};
const btn = (label, fn, cls = '') => {
  const b = h('button', `btn ${cls}`);
  b.innerHTML = label;
  b.addEventListener('click', fn);
  return b;
};
const escapeHTML = (s) => s.replace(/[&<>"']/g, (c) => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;' }[c]));

// The two machines. Each one is its own "unit" with its own look (see .th-drum / .th-fm in the CSS).
const MACHINES = [
  { type: DRUM, brand: 'PULSE', model: 'DR-8', blurb: 'Analog-style drum voice', cats: DRUM_CATS, label: DRUM_CAT_LABEL, theme: 'th-drum' },
  { type: FM, brand: 'GRIT', model: 'FM-3', blurb: '3-op FM · fold · dirt · 3 LFOs', cats: FM_CATS, label: FM_CAT_LABEL, theme: 'th-fm' },
  { type: BREAK, brand: 'RAZOR', model: 'BR-1', blurb: 'Break chopper · auto-slice · jungle brain', cats: BREAK_CATS, label: BREAK_CAT_LABEL, theme: 'th-razor' },
  { type: CHORD, brand: 'CANOPY', model: 'CH-12', blurb: 'Wavetable chords · 12 pads · J-6 sets', cats: CHORD_CATS, label: CHORD_CAT_LABEL, theme: 'th-canopy' },
  { type: STRETCH, brand: 'TAFFY', model: 'TS-4', blurb: 'Vocal stretch · 4 algorithms · autotune', cats: STRETCH_CATS, label: STRETCH_CAT_LABEL, theme: 'th-taffy' },
  { type: BASS, brand: 'UNDERTOW', model: 'BS-1', blurb: 'Mono bass · follows the chords', cats: BASS_CATS, label: BASS_CAT_LABEL, theme: 'th-undertow' },
];
const THEMES = MACHINES.map((m) => m.theme);

// ---------------------------------------------------------------- state
let P = loadAutosave() || newProject(false);
let userPresets = loadUserPresets();
let cur = 0;
let page = 0;
let tab = 0; // 0.. sound pages | 'gen' | 'track' | 'step'
let selStep = -1;
let freezeMode = false;
let follow = true;
let view = 'home'; // 'home' | 'machine' | 'mix'
let playing = false;
let clip = null;
let stepClip = null;
const undoStack = [];
const playPos = new Int16Array(NTRACKS).fill(-1);
const posTime = new Float64Array(NTRACKS); // audio time of each track's last step
const flashAt = new Float64Array(NTRACKS);
const T = () => P.tracks[cur];

// ---------------------------------------------------------------- engine
const eng = { ctx: null, node: null, an: null, ready: false };
const events = [];

async function initAudio() {
  try {
    const ctx = new AudioContext({ latencyHint: 'interactive' });
    eng.ctx = ctx;
    await ctx.audioWorklet.addModule('js/dsp-worklet.js');
    const node = new AudioWorkletNode(ctx, 'groove', { numberOfInputs: 0, numberOfOutputs: 1, outputChannelCount: [2] });
    node.connect(ctx.destination);
    const an = ctx.createAnalyser();
    an.fftSize = 1024;
    node.connect(an);
    node.port.onmessage = (e) => onEngine(e.data);
    eng.node = node;
    eng.an = an;
    eng.ready = true;
    sentSmp.fill(null);
    sendProject();
    if (playing) post({ t: 'play' });
  } catch (err) {
    console.error(err);
    toast(`Audio failed to start: ${err.message}`, 5000);
  }
}
function post(m) { if (eng.ready) eng.node.port.postMessage(m); }
function resumeAudio() {
  if (eng.ctx && eng.ctx.state !== 'running') eng.ctx.resume().catch(() => {});
}
document.addEventListener('pointerdown', resumeAudio, true);

const anySolo = () => P.tracks.some((t) => t.used && t.solo);
const effMute = (i) => { const t = P.tracks[i]; return !t.used || t.mute || (anySolo() && !t.solo); };
const isChd = (i) => P.tracks[i].type === CHORD;
const syncTrack = (i) => { post({ t: 'track', i, track: trackMsg(P.tracks[i], effMute(i)) }); syncSample(i); if (isChd(i)) harmonyDirty(); };
const syncChords = (i) => { post({ t: 'chords', i, chords: chordsMsg(P.tracks[i]) }); harmonyDirty(); };
const syncSlices = (i) => { const t = P.tracks[i]; post({ t: 'slices', i, slices: slicesMsg(t), obpm: t.chop.bpm }); };
const syncStep = (i, s) => { post({ t: 'step', i, s, step: stepMsg(P.tracks[i].steps[s]) }); if (isChd(i)) harmonyDirty(); };
const syncParam = (i, p) => post({ t: 'param', i, p, v: P.tracks[i].params[p] });
const syncMeta = (i) => {
  const t = P.tracks[i];
  post({ t: 'meta', i, length: t.length, speed: t.speed, mute: effMute(i), choke: t.choke });
  if (t.type === CHORD || t.type === BASS) harmonyDirty();
};
// UNDERTOW follows CANOPY: whenever the chords change, every bass line re-reads its notes from the harmony
let harmQ = false;
function harmonyDirty() {
  if (harmQ) return;
  harmQ = true;
  queueMicrotask(() => {
    harmQ = false;
    P.tracks.forEach((t, i) => {
      if (!t.used || t.type !== BASS || !resolveBass(P, t)) return;
      post({ t: 'track', i, track: trackMsg(t, effMute(i)) });
      clipDirty[i] = 1;
      if (i === cur && view === 'machine') renderGrid();
      dirty();
    });
  });
}
const syncMutes = () => post({ t: 'mutes', mutes: P.tracks.map((_, i) => effMute(i)) });
const syncTransport = () => post({ t: 'transport', bpm: P.bpm, swing: P.swing, master: P.master });
function sendProject() {
  post({ t: 'project', bpm: P.bpm, swing: P.swing, master: P.master, tracks: P.tracks.map((t, i) => trackMsg(t, effMute(i))) });
  for (let i = 0; i < NTRACKS; i++) syncSample(i);
  harmonyDirty();
}

// ---------------------------------------------------------------- RAZOR samples
// Built-in breaks are synthesised on demand; loaded ones live in IndexedDB. The engine gets each track's
// sample once (sentSmp remembers which one it holds).
const smpCache = new Map();
const sentSmp = new Array(NTRACKS).fill(null);
async function getSample(id) {
  if (smpCache.has(id)) return smpCache.get(id);
  let s = null;
  if (id.startsWith('b:')) {
    const k = +id.slice(2);
    if (BUILTIN[k]) { const b = synthBreak(k); s = { L: b.L, R: b.R, sr: b.sr, name: BUILTIN[k].name }; }
  } else if (id.startsWith('v:')) {
    const k = +id.slice(2);
    if (VOX[k]) { const v = synthVox(k); s = { L: v.L, R: v.R, sr: v.sr, name: VOX[k].name }; }
  } else {
    try { s = await loadSample(id); } catch { s = null; }
  }
  if (s) smpCache.set(id, s);
  return s;
}
// TAFFY needs the sample's pitch curve (autotune, pitch-synchronous stretching): worked out once per sample
function samplePitch(s) {
  if (!s.pitch) s.pitch = analysePitch(s);
  return s.pitch;
}
async function syncSample(i) {
  const t = P.tracks[i];
  const want = (t.type === BREAK || t.type === STRETCH) && t.smp ? `${t.type}|${t.smp.id}` : null;
  if (sentSmp[i] === want || !eng.ready) return;
  sentSmp[i] = want;
  if (!want) { post({ t: 'sample', i, L: null }); return; }
  const s = await getSample(t.smp.id);
  if (sentSmp[i] !== want) return;
  if (!s) { sentSmp[i] = null; toast(`Sample “${t.smp.name}” is not on this phone any more`, 2600); return; }
  let f0 = null, hop = 0;
  if (t.type === STRETCH) {
    const pr = await samplePitch(s);
    if (sentSmp[i] !== want) return;
    f0 = pr.f0; hop = pr.hop;
  }
  post({ t: 'sample', i, L: s.L, R: s.R === s.L ? null : s.R, sr: s.sr, f0, hop });
  if (view === 'machine' && i === cur) { if (tab === 'chops') drawWave(); else if (tab === 'smp') drawStretch(); }
}

let meterPeak = 0;
function onEngine(m) {
  if (m.t === 'ev') {
    for (let k = 0; k < m.tr.length; k++) events.push(m.tr[k], m.st[k], m.tm[k]);
    for (const ti of m.wr) evolve(ti);
  } else if (m.t === 'peak') {
    meterPeak = Math.max(meterPeak * 0.6, m.v);
  }
}

function evolve(ti) {
  const t = P.tracks[ti];
  if (!t.used || t.gen.mutate < 0.01) return;
  if (mutate(t, P)) {
    syncTrack(ti);
    clipDirty[ti] = 1;
    if (ti === cur && view === 'machine') { renderGrid(); renderMinimap(); }
    dirty();
  }
}

function setPlaying(on) {
  playing = on;
  $$('.playbtn').forEach((b) => { b.classList.toggle('on', on); b.textContent = on ? '■' : '▶'; });
  if (on) { resumeAudio(); post({ t: 'play' }); } else {
    post({ t: 'stop' });
    events.length = 0;
    playPos.fill(-1);
    clipDirty.fill(1);
    if (view === 'machine') { updatePlayhead(true); renderMinimap(); }
  }
}

function preview(i = cur, s = -1) {
  const t = P.tracks[i];
  const st = s >= 0 ? t.steps[s] : null;
  const note = st ? st.note : t.type === BASS ? (t.steps.find((x, k) => x.on && k < t.length) || { note: bassRegister(t) }).note : degToNote(t.gen, 0);
  const sl = st ? st.sl : t.type === BREAK ? auditSlice : 0;
  const ch = st ? st.ch : t.pad || 0;
  post({ t: 'preview', i, note, vel: st ? Math.max(0.5, st.vel) : 0.9, locks: st ? st.locks : null, sl, ch });
  flashAt[i] = performance.now();
  if (t.type === CHORD && i === cur) lightPad(ch);
}

// ---------------------------------------------------------------- persistence / undo
let saveTimer = 0;
function dirty() {
  clearTimeout(saveTimer);
  saveTimer = setTimeout(() => saveAutosave(P), 700);
}
document.addEventListener('visibilitychange', () => {
  if (document.hidden) {
    punch.releaseAll();
    saveAutosave(P);
    if (!playing && eng.ctx) eng.ctx.suspend().catch(() => {});
  } else resumeAudio();
});
window.addEventListener('pagehide', () => saveAutosave(P));
// called by the Android shell
window.fizzPause = () => {
  punch.releaseAll();
  saveAutosave(P);
  if (!playing && eng.ctx) eng.ctx.suspend().catch(() => {});
  return playing;
};
window.fizzResume = () => resumeAudio();

function pushUndo(label, all = false) {
  undoStack.push({
    label,
    cur,
    proj: all ? JSON.stringify({ name: P.name, bpm: P.bpm, swing: P.swing, master: P.master }) : null,
    tracks: all ? P.tracks.map((t) => JSON.stringify(t)) : null,
    one: all ? null : JSON.stringify(T()),
  });
  if (undoStack.length > 40) undoStack.shift();
  $$('.undo').forEach((b) => { b.disabled = false; });
}
function undo() {
  const u = undoStack.pop();
  if (!u) { toast('Nothing to undo'); return; }
  if (u.tracks) {
    P.tracks = u.tracks.map((s, i) => cleanTrack(JSON.parse(s), i));
    Object.assign(P, JSON.parse(u.proj));
    sendProject();
  } else {
    P.tracks[u.cur] = cleanTrack(JSON.parse(u.one), u.cur);
    syncTrack(u.cur);
    syncMutes(); // solo state may have changed
  }
  cur = u.cur;
  selStep = -1;
  if (tab === 'step') tab = 0;
  if (view === 'machine' && !T().used) showView('home'); else renderAll();
  $$('.undo').forEach((b) => { b.disabled = undoStack.length === 0; });
  toast(`Undid: ${u.label}`);
  dirty();
}

// ---------------------------------------------------------------- toast
let toastTimer = 0;
function toast(msg, ms = 1600) {
  const el = $('#toast');
  el.textContent = msg;
  el.classList.add('show');
  clearTimeout(toastTimer);
  toastTimer = setTimeout(() => el.classList.remove('show'), ms);
}

// ---------------------------------------------------------------- views
function showView(v) {
  view = v;
  $('#home').hidden = v !== 'home';
  $('#machine').hidden = v !== 'machine';
  $('#mix').hidden = v !== 'mix';
  if (v !== 'home') punch.releaseAll();
  if (v !== 'machine') { selStep = -1; if (tab === 'step') tab = 0; }
  renderAll();
}

$$('.playbtn').forEach((b) => b.addEventListener('pointerdown', (e) => { e.preventDefault(); setPlaying(!playing); }));
$$('.undo').forEach((b) => { b.addEventListener('click', undo); b.disabled = true; });
$('#groove').addEventListener('click', newGroove);
$('#menu').addEventListener('click', openMenu);
$('#mixBtn').addEventListener('click', () => showView('mix'));

const bpmTile = new Tile({
  label: 'BPM',
  get: () => (P.bpm - 40) / 260,
  set: (v) => { P.bpm = Math.round(40 + v * 260); syncTransport(); dirty(); },
  fmt: () => String(P.bpm),
  range: 1040,
  reset: () => { P.bpm = 120; syncTransport(); dirty(); },
}, $('#bpm'));

// ================================================================ HOME: 16 clip squares
const clipEls = [];
const clipDirty = new Uint8Array(NTRACKS).fill(1);
for (let i = 0; i < NTRACKS; i++) {
  const e = h('div', 'clip');
  e.innerHTML = `<div class="fl"></div><span class="num">${i + 1}</span><span class="mk"></span><span class="st"></span>`
    + '<span class="nm"></span><canvas class="pat"></canvas><span class="plus">+</span>';
  const c = { el: e, fl: e.children[0], mk: e.children[2], st: e.children[3], nm: e.children[4], cv: e.children[5], ph: -2 };
  let timer = 0, long = false, x0 = 0, y0 = 0, down = false;
  e.addEventListener('pointerdown', (ev) => {
    down = true; long = false; x0 = ev.clientX; y0 = ev.clientY;
    clearTimeout(timer);
    if (!P.tracks[i].used) return;
    timer = setTimeout(() => { long = true; toggleMute(i); if (navigator.vibrate) navigator.vibrate(15); }, 420);
  });
  e.addEventListener('pointermove', (ev) => { if (down && Math.hypot(ev.clientX - x0, ev.clientY - y0) > 12) clearTimeout(timer); });
  e.addEventListener('pointerup', () => {
    clearTimeout(timer);
    if (!down) return;
    down = false;
    if (long) return;
    if (P.tracks[i].used) openMachine(i); else openPicker(i);
  });
  const cancel = () => { clearTimeout(timer); down = false; };
  e.addEventListener('pointercancel', cancel);
  e.addEventListener('pointerleave', cancel);
  clipEls.push(c);
  $('#clips').appendChild(e);
}

function renderClips() {
  P.tracks.forEach((t, i) => {
    const c = clipEls[i];
    const cl = c.el.classList;
    c.el.style.setProperty('--c', t.color);
    cl.toggle('used', t.used);
    cl.toggle('empty', !t.used);
    cl.toggle('drum', t.used && t.type === DRUM);
    cl.toggle('fm', t.used && t.type === FM);
    cl.toggle('brk', t.used && t.type === BREAK);
    cl.toggle('chd', t.used && t.type === CHORD);
    cl.toggle('tfy', t.used && t.type === STRETCH);
    cl.toggle('utw', t.used && t.type === BASS);
    cl.toggle('muted', t.used && effMute(i));
    cl.toggle('solo', t.used && t.solo);
    c.mk.textContent = t.used ? MACHINES[t.type].brand : '';
    c.st.textContent = !t.used ? '' : t.solo ? 'S' : t.mute ? 'M' : '';
    c.nm.textContent = t.used ? t.preset : '';
    clipDirty[i] = 1;
  });
  $('#home').classList.toggle('fresh', !P.tracks.some((t) => t.used));
}

// small pattern display: the 16-step page under the playhead (page 1 when stopped)
function drawClip(i) {
  const c = clipEls[i];
  const t = P.tracks[i];
  const cv = c.cv;
  const dpr = window.devicePixelRatio || 1;
  const w = cv.clientWidth, hh = cv.clientHeight;
  if (!w || !hh) return;
  if (cv.width !== Math.round(w * dpr) || cv.height !== Math.round(hh * dpr)) { cv.width = Math.round(w * dpr); cv.height = Math.round(hh * dpr); }
  const g = cv.getContext('2d');
  g.setTransform(dpr, 0, 0, dpr, 0, 0);
  g.clearRect(0, 0, w, hh);
  if (!t.used) return;
  const pos = playPos[i];
  const pg = pos >= 0 ? Math.floor(pos / 16) : 0;
  const pages = Math.ceil(t.length / 16);
  const cw = w / 16;
  for (let k = 0; k < 16; k++) {
    const idx = pg * 16 + k;
    const s = t.steps[idx];
    const x = k * cw;
    if (idx >= t.length) { g.fillStyle = 'rgba(255,255,255,.04)'; g.fillRect(x + 0.5, hh - 3, cw - 1, 2); continue; }
    if (idx === pos) { g.fillStyle = '#fff'; g.fillRect(x + 0.5, 0, cw - 1, hh); continue; }
    if (s.on) {
      g.fillStyle = t.color;
      const bh = Math.max(3, hh * (0.3 + 0.7 * s.vel));
      g.fillRect(x + 0.5, hh - bh, cw - 1, bh);
    } else {
      g.fillStyle = k % 4 === 0 ? 'rgba(255,255,255,.16)' : 'rgba(255,255,255,.07)';
      g.fillRect(x + 0.5, hh - 3, cw - 1, 3);
    }
  }
  if (pages > 1) {
    g.fillStyle = 'rgba(255,255,255,.7)';
    g.font = '700 8px system-ui';
    g.fillText(`${pg + 1}/${pages}`, 1, 8);
  }
  c.ph = pos;
}

function toggleMute(i) {
  const t = P.tracks[i];
  if (!t.used) return;
  t.mute = !t.mute;
  syncMutes();
  renderClips();
  if (view === 'mix') renderMix();
  dirty();
  toast(`${i + 1} ${t.preset}: ${t.mute ? 'muted' : 'on'}`, 900);
}

// ================================================================ HOME: punch FX
const punch = new PunchPads($('#fxwrap'), post);

// ================================================================ machine picker
function openPicker(i, change = false) {
  openSheet((sheet) => {
    header(sheet, change ? `CHANGE MACHINE · TRACK ${i + 1}` : `TRACK ${i + 1} · PICK A MACHINE`);
    const wrap = h('div', 'picker');
    for (const m of MACHINES) {
      const card = h('div', `mcard ${m.theme}`);
      const top = h('div', 'mtop');
      top.innerHTML = `<b>${m.brand}</b><span>${m.model}</span><small>${m.blurb}</small>`;
      const cats = h('div', `mcats n${m.cats.length}`);
      for (const c of m.cats) cats.append(btn(m.label[c], () => { closeSheet(); createTrack(i, m.type, c, change); }, 'mcat'));
      card.append(top, cats);
      wrap.append(card);
    }
    sheet.append(wrap, h('div', 'hint', 'Pick a sound type: you get a sound of that kind and a fresh pattern.'));
  });
}

function createTrack(i, type, cat, keepPattern) {
  cur = i;
  pushUndo(keepPattern ? 'Change machine' : 'Add machine');
  const old = P.tracks[i];
  const pr = pick(presetsFor(type, cat, userPresets)) || FACTORY.find((p) => p.type === type);
  const t = newTrack(type, null, i, true);
  t.cat = pr.cat; t.preset = pr.name; t.params = pr.p.slice();
  t.mask = defaultMask(type);
  t.color = old.color;
  if (type !== DRUM) {
    applyCatGen(t);
    // play in the same key as the other melodic tracks
    const other = P.tracks.find((x, k) => k !== i && x.used && (x.type === FM || x.type === CHORD || x.type === BREAK));
    if (other) { t.gen.root = other.gen.root; t.gen.scale = other.gen.scale; }
  }
  if (type === BASS) {
    // one bass loop per chord loop, so the line meets the same chord every time round
    const ci = chordSource(P);
    if (ci >= 0 && ci !== i) {
      const ct = P.tracks[ci];
      const want = Math.round((ct.length / SPEEDS[ct.speed]) * SPEEDS[t.speed]);
      if (want >= 8 && want <= MAXSTEPS) t.length = want;
    }
  }
  if (type === CHORD) {
    // pads in the project's key: a J-6 set or a voice-led progression
    const key = enumIndex(t.gen.root, 12);
    const minorish = [1, 2, 3, 7, 9, 10].includes(enumIndex(t.gen.scale, SCALES.length));
    applyList(t, minorish ? PROGRESSIONS.length + 12 : 0, key);
  }
  const simple = (x) => x === DRUM || x === FM;
  if (keepPattern && old.used && (old.type === type || (simple(old.type) && simple(type)))) {
    // same pattern, new machine
    t.steps = old.steps; t.length = old.length; t.speed = old.speed;
    t.mute = old.mute; t.solo = old.solo;
    if (type === DRUM) t.choke = old.choke;
    if (type === BREAK && old.type === BREAK) { t.smp = old.smp; t.chop = old.chop; t.slices = old.slices; t.gen = old.gen; }
    if (type === CHORD && old.type === CHORD) { t.pads = old.pads; t.pad = old.pad; t.gen = old.gen; }
    refreshNotes(t);
  } else {
    if (keepPattern && old.used) { t.mute = old.mute; t.solo = old.solo; }
    if (type === DRUM) genDrumRhythm(t);
    else if (type === FM) genFM(t, 'all');
    else if (type === CHORD) genChordSteps(t);
    else if (type === BASS) genBass(P, t, 'all');
    // BREAK: programmed once its break is loaded and chopped; TAFFY: one long note once its sample is in (below)
  }
  if (type === DRUM && (cat === 'HAT' || cat === 'OHAT')) {
    // open and closed hats cut each other off
    const partner = P.tracks.find((x, k) => k !== i && x.used && x.type === DRUM && (x.cat === 'HAT' || x.cat === 'OHAT') && x.cat !== cat);
    if (partner) { if (!partner.choke) { partner.choke = 1; syncMeta(P.tracks.indexOf(partner)); } t.choke = partner.choke; }
  }
  P.tracks[i] = t;
  tab = type === BREAK ? 'chops' : type === CHORD ? 'chord' : type === STRETCH ? 'smp' : 0;
  page = 0;
  if (type === BREAK && !t.smp) {
    // start with the built-in break that suits the sound, chopped and programmed
    useBreak(i, `b:${pr.brk ?? 0}`, BUILTIN[pr.brk ?? 0].name, false).then(() => { if (!playing) preview(i, -1); });
    syncTrack(i);
  } else if (type === STRETCH && !t.smp) {
    if (keepPattern && old.used && old.smp) useStretch(i, old.smp.id, old.smp.name, false);
    else { const id = pr.smp || 'v:0'; useStretch(i, id, smpName(id), false); }
    syncTrack(i);
  } else syncTrack(i);
  syncMutes();
  dirty();
  openMachine(i);
  if (!playing && type !== BREAK && type !== STRETCH) preview(i);
}

function ejectTrack() {
  const i = cur;
  pushUndo('Remove machine');
  const color = T().color;
  P.tracks[i] = newTrack(DRUM, null, i, false);
  P.tracks[i].color = color;
  syncTrack(i);
  syncMutes();
  dirty();
  showView('home');
  toast(`Track ${i + 1} cleared: ↶ brings it back`);
}

// ================================================================ MACHINE page
function openMachine(i) {
  cur = i;
  selStep = -1;
  if (tab === 'step') tab = 0;
  const t = T();
  page = playing && follow && playPos[i] >= 0 ? Math.floor(playPos[i] / 16) : 0;
  if (typeof tab === 'number' && tab >= PAGES[t.type].length) tab = 0;
  if ((tab === 'chops' && t.type !== BREAK) || (tab === 'chord' && t.type !== CHORD) || (tab === 'smp' && t.type !== STRETCH)) tab = 0;
  if (tab === 'gen' && t.type === STRETCH) tab = 0;
  showView('machine');
}
$('#mBack').addEventListener('click', () => showView('home'));
$('#mRoll').addEventListener('click', () => rollTrack(cur));
$('#prevPr').addEventListener('click', () => stepPreset(-1));
$('#nextPr').addEventListener('click', () => stepPreset(1));
$('#scrTxt').addEventListener('click', openBrowser);

function stepPreset(d) {
  const t = T();
  const list = presetsFor(t.type, t.cat, userPresets);
  if (!list.length) return;
  const k = list.findIndex((p) => p.name === t.preset);
  loadPreset(list[(k + d + list.length) % list.length]);
  renderMachineHead(); refreshTiles();
}

function renderMachineHead() {
  const t = T();
  const m = MACHINES[t.type];
  const root = $('#machine');
  root.classList.remove(...THEMES);
  root.classList.add(m.theme);
  root.classList.toggle('padsview', t.type === CHORD && padsView);
  root.style.setProperty('--tc', t.color);
  $('#mBrand').textContent = m.brand;
  $('#mModel').textContent = m.model;
  $('#mTrack').textContent = String(cur + 1);
  $('#scrCat').textContent = `${m.label[t.cat] || t.cat} · ${t.type === FM ? keyName(t)
    : t.type === BREAK ? (t.smp ? `${t.smp.name} · ${Math.round(t.chop.bpm)} BPM` : 'NO BREAK')
      : t.type === CHORD ? `PAD ${t.pad + 1} ${padName(t.pads[t.pad])}`
        : t.type === STRETCH ? (t.smp ? `${t.smp.name} · ${ST_BARS_LBL[enumIndex(t.params[ST_BARS_P], ST_BARS.length)]} BAR` : 'NO SAMPLE')
          : t.type === BASS ? (chordSource(P) >= 0 ? `FOLLOWS CANOPY ${chordSource(P) + 1}` : keyName(t)) : `${t.length} STEPS`}`;
  $('#freeze').hidden = t.type === CHORD && padsView;
  $('#follow').hidden = t.type === CHORD;
  $('#padsBtn').hidden = t.type !== CHORD;
  $('#recBtn').hidden = t.type !== CHORD;
  $('#padsBtn').textContent = padsView ? '▦ STEPS' : '◉ PADS';
  $('#recBtn').classList.toggle('rec', rec);
  $('#laneBtn').hidden = t.type !== STRETCH;
  $('#laneBtn').textContent = laneView ? '▦ STEPS' : '♪ PITCH';
  $('#mRoll').style.visibility = t.type === STRETCH ? 'hidden' : '';
  const lane = t.type === STRETCH && laneView;
  $('#lane').hidden = !lane;
  $('#grid').hidden = (t.type === CHORD && padsView) || lane;
  if (lane) requestAnimationFrame(drawLane);
  $('#pads').hidden = !(t.type === CHORD && padsView);
  if (t.type === CHORD) renderPads();
  $('#scrName').textContent = t.preset;
  scrIdle();
}
const keyName = (t) => `${NOTE_NAMES[enumIndex(t.gen.root, 12)]} ${SCALES[enumIndex(t.gen.scale, SCALES.length)].name.toLowerCase()}`;

// the screen shows the control being touched
let scrTimer = 0;
function scrIdle() {
  const t = T();
  const el = $('#scrRead');
  el.classList.remove('live');
  el.textContent = selStep >= 0 ? `STEP ${selStep + 1} · LOCK MODE` : `${SPEED_LABELS[t.speed]} · ${t.length} st${t.mute ? ' · MUTED' : ''}`;
}
Tile.hook = (label, value) => {
  if (view !== 'machine') return;
  const el = $('#scrRead');
  el.classList.add('live');
  el.textContent = `${label}  ${value}`;
  clearTimeout(scrTimer);
  scrTimer = setTimeout(scrIdle, 1400);
};

// ---------------------------------------------------------------- step grid (4 x 4 = one 16-step page)
const grid = $('#grid');
const cells = [];
for (let c = 0; c < 16; c++) {
  const e = h('div', 'cell');
  e.innerHTML = '<div class="fill"></div><div class="pb"></div><span class="nt"></span><i class="lk"></i><span class="rt"></span><span class="sl">⌒</span><span class="ix"></span>';
  cells.push({ el: e, pb: e.children[1], nt: e.children[2], rt: e.children[4], ix: e.children[6] });
  grid.appendChild(e);
}

function renderGrid() {
  const t = T();
  const isFM = t.type === FM, isBrk = t.type === BREAK, isChd = t.type === CHORD, isSt = t.type === STRETCH, isBs = t.type === BASS;
  const top = scaleOf(t.gen).length * (enumIndex(t.gen.range, 3) + 1);
  grid.classList.toggle('fm', isFM || isBs);
  // TAFFY: which steps a held note covers
  const held = new Uint8Array(MAXSTEPS);
  if (isSt) {
    for (let i = 0; i < t.length; i++) {
      const x = t.steps[i];
      if (!x.on) continue;
      for (let k = 1; k < Math.ceil(x.len - 0.01) && i + k < t.length && !t.steps[i + k].on; k++) held[i + k] = 1;
    }
  }
  const bLo = isBs ? bassRegister(t) - 12 : 0;
  const hm = isBs ? harmonyFor(P, t) : null;
  for (let c = 0; c < 16; c++) {
    const idx = page * 16 + c;
    const s = t.steps[idx];
    const ce = cells[c];
    const cl = ce.el.classList;
    cl.toggle('on', !!s.on);
    cl.toggle('beat', c % 4 === 0);
    cl.toggle('off-range', idx >= t.length);
    cl.toggle('locked', !!s.locks);
    cl.toggle('frz', !!s.frz);
    cl.toggle('chance', s.on && s.prob < 1);
    cl.toggle('slide', (isFM || isBs) && s.on && !!s.slide);
    cl.toggle('held', isSt && !!held[idx]);
    cl.toggle('pin', isBs && s.on && s.bt < 0);
    cl.toggle('acc', isBs && s.on && s.vel >= 0.9);
    cl.toggle('sel', idx === selStep);
    ce.el.style.setProperty('--v', String(0.3 + 0.7 * s.vel));
    ce.nt.textContent = isSt ? stCellText(s) : !s.on ? '' : isFM ? noteName(s.note) : isBs ? noteName(s.note) + (inChord(P, t, idx, s.note, hm) ? '' : '·')
      : isBrk ? sliceTag(t, s) : isChd ? `${s.ch + 1} ${padName(t.pads[s.ch])}` : '';
    if (isBrk) ce.el.style.setProperty('--rc', s.on ? ROLE_COLOR[sliceRole(t, s)] : 'transparent');
    else ce.el.style.removeProperty('--rc');
    cl.toggle('fxl', isBrk && s.on && !!s.locks && (s.locks[BRK_REV] >= 0.5 || s.locks[BRK_PITCH] !== undefined || s.locks[BRK_COMB] > 0.01));
    ce.rt.textContent = s.on ? (s.rat > 1 ? `×${s.rat}` : '') + (s.prob < 1 ? ` ${Math.round(s.prob * 100)}%` : '')
      + (isBrk && s.locks ? fxTag(s.locks) : '') + ((isChd || isSt) && s.len >= 1 ? ` ${+s.len.toFixed(2)}st` : '') : '';
    ce.ix.textContent = String(idx + 1);
    if (isFM && s.on) {
      const y = 1 - Math.max(0, Math.min(1, s.deg / Math.max(1, top)));
      ce.pb.style.top = `${14 + y * 66}%`;
    } else if (isBs && s.on) {
      const y = 1 - Math.max(0, Math.min(1, (s.note - bLo) / 36));
      ce.pb.style.top = `${14 + y * 66}%`;
    }
  }
  updatePlayhead(true);
}

let phCell = -1;
function updatePlayhead(force) {
  const pos = playPos[cur];
  let c = -1;
  if (pos >= 0 && Math.floor(pos / 16) === page) c = pos % 16;
  if (c === phCell && !force) return;
  if (phCell >= 0) cells[phCell].el.classList.remove('ph');
  if (c >= 0) cells[c].el.classList.add('ph');
  phCell = c;
}

// gestures: tap toggles, drag paints, long-press selects a step for p-locks
let gp = null;
function cellAt(x, y) {
  const r = grid.getBoundingClientRect();
  const col = Math.floor(((x - r.left) / r.width) * 4);
  const row = Math.floor(((y - r.top) / r.height) * 4);
  return col < 0 || col > 3 || row < 0 || row > 3 ? -1 : row * 4 + col;
}
grid.addEventListener('pointerdown', (e) => {
  if (gp) return;
  const c = cellAt(e.clientX, e.clientY);
  if (c < 0) return;
  const idx = page * 16 + c;
  if (idx >= T().length) { toast('Beyond the track length: change LENGTH in TRACK'); return; }
  try { grid.setPointerCapture(e.pointerId); } catch { /* ignore */ }
  gp = { id: e.pointerId, c, idx, paint: null, long: false, timer: 0, visited: new Set([c]) };
  gp.timer = setTimeout(() => {
    if (!gp || gp.paint !== null) return;
    gp.long = true;
    longPressStep(gp.idx);
  }, 380);
});
grid.addEventListener('pointermove', (e) => {
  if (!gp || e.pointerId !== gp.id || gp.long) return;
  const c = cellAt(e.clientX, e.clientY);
  if (c < 0 || (c === gp.c && gp.paint === null)) return;
  if (gp.paint === null) {
    clearTimeout(gp.timer);
    const s0 = T().steps[gp.idx];
    gp.paint = freezeMode ? !s0.frz : !s0.on;
    applyPaint(gp.idx, gp.paint);
  }
  if (!gp.visited.has(c)) {
    gp.visited.add(c);
    const idx = page * 16 + c;
    if (idx < T().length) applyPaint(idx, gp.paint);
  }
});
function endGrid(e) {
  if (!gp || e.pointerId !== gp.id) return;
  clearTimeout(gp.timer);
  if (!gp.long && gp.paint === null && e.type === 'pointerup') tapStep(gp.idx);
  gp = null;
  renderMinimap();
  clipDirty[cur] = 1;
}
grid.addEventListener('pointerup', endGrid);
grid.addEventListener('pointercancel', endGrid);

function applyPaint(idx, on) {
  const t = T();
  const s = t.steps[idx];
  if (freezeMode) s.frz = on ? 1 : 0;
  else {
    s.on = on ? 1 : 0;
    if (on) newHitDefaults(t, s, idx);
    syncStep(cur, idx);
  }
  renderGrid();
  dirty();
}
// a freshly switched-on step on RAZOR plays the slice that sat there in the break; on CANOPY the current pad
function newHitDefaults(t, s, idx) {
  if (t.type === FM) s.note = degToNote(t.gen, s.deg);
  else if (t.type === BREAK && t.slices.length) {
    const loop = Math.max(1, Math.round(t.chop.bars * 16));
    const want = idx % loop;
    let best = 0, bd = 1e9;
    t.slices.forEach((x, k) => { const d = Math.abs(x.pos - want); if (d < bd) { bd = d; best = k; } });
    s.sl = best;
  } else if (t.type === CHORD) { s.ch = t.pad || 0; if (s.len < 0.5) s.len = 2; }
  else if (t.type === BASS) {
    if (s.bt < 0 && s.note === 48) s.bt = tok(0, 0); // a fresh step: the root of the chord there
    s.len = Math.min(s.len, 1);
    resolveBass(P, t);
  } else if (t.type === STRETCH) {
    // a new note holds until the next note or the end of the pattern
    let k = idx + 1;
    while (k < t.length && !t.steps[k].on) k++;
    s.len = k - idx;
    for (let j = idx - 1; j >= 0; j--) if (t.steps[j].on) { if (t.steps[j].len > idx - j) { t.steps[j].len = idx - j; syncStep(cur, j); } break; }
  }
}
function tapStep(idx) {
  const t = T();
  const s = t.steps[idx];
  if (freezeMode) s.frz = s.frz ? 0 : 1;
  else {
    s.on = s.on ? 0 : 1;
    if (s.on) {
      newHitDefaults(t, s, idx);
      if (!playing) preview(cur, idx);
    }
    syncStep(cur, idx);
  }
  renderGrid();
  if (tab === 'step') renderPanel();
  dirty();
}
function longPressStep(idx) {
  const t = T();
  if (selStep === idx) { selStep = -1; if (tab === 'step') tab = 0; renderMachine(); return; }
  const s = t.steps[idx];
  if (!s.on && !freezeMode) { s.on = 1; newHitDefaults(t, s, idx); syncStep(cur, idx); }
  selStep = idx;
  if (typeof tab !== 'number') tab = 'step';
  if (navigator.vibrate) navigator.vibrate(12);
  renderMachine();
  toast(`Step ${idx + 1}: turn any control to lock it to this step`);
}

$('#freeze').addEventListener('click', () => {
  freezeMode = !freezeMode;
  $('#freeze').classList.toggle('on', freezeMode);
  $('#machine').classList.toggle('freezemode', freezeMode);
  toast(freezeMode ? 'Tap steps to freeze them: dice and evolve leave frozen steps alone' : 'Freeze mode off');
});
$('#follow').addEventListener('click', () => {
  follow = !follow;
  $('#follow').classList.toggle('on', follow);
});

// ---------------------------------------------------------------- page strip
const mm = $('#minimap');
function renderMinimap() {
  const dpr = window.devicePixelRatio || 1;
  const w = mm.clientWidth, hh = mm.clientHeight;
  if (!w || !hh) return;
  if (mm.width !== Math.round(w * dpr) || mm.height !== Math.round(hh * dpr)) { mm.width = Math.round(w * dpr); mm.height = Math.round(hh * dpr); }
  const g = mm.getContext('2d');
  g.setTransform(dpr, 0, 0, dpr, 0, 0);
  g.clearRect(0, 0, w, hh);
  const t = T();
  const pages = Math.ceil(t.length / 16);
  const sw = w / 8;
  const cs = getComputedStyle($('#machine'));
  const bgOn = cs.getPropertyValue('--mm-on').trim() || '#3a3f4d';
  const bgAct = cs.getPropertyValue('--mm-act').trim() || '#1f222b';
  const bgOff = cs.getPropertyValue('--mm-off').trim() || '#121318';
  const ink = cs.getPropertyValue('--mm-ink').trim() || '#8a90a0';
  const hot = cs.getPropertyValue('--mm-hot').trim() || '#fff';
  for (let pg = 0; pg < 8; pg++) {
    const x0 = pg * sw;
    const active = pg < pages;
    g.fillStyle = pg === page ? bgOn : active ? bgAct : bgOff;
    g.fillRect(x0 + 1, 0, sw - 2, hh);
    if (!active) continue;
    const cw = (sw - 6) / 16;
    for (let c = 0; c < 16; c++) {
      const i = pg * 16 + c;
      if (i >= t.length) break;
      const s = t.steps[i];
      const ph = playPos[cur] === i;
      if (s.on || ph) {
        g.fillStyle = ph ? hot : t.color;
        const bh = ph ? hh - 6 : (hh - 10) * (0.35 + 0.65 * s.vel);
        g.fillRect(x0 + 3 + c * cw, hh - 3 - bh, Math.max(1, cw - 1), bh);
      }
    }
    g.fillStyle = pg === page ? hot : ink;
    g.font = '700 9px system-ui';
    g.fillText(String(pg + 1), x0 + 4, 10);
  }
}
mm.addEventListener('pointerdown', (e) => {
  const r = mm.getBoundingClientRect();
  const pg = Math.floor(((e.clientX - r.left) / r.width) * 8);
  const pages = Math.ceil(T().length / 16);
  if (pg >= pages) { toast(`Track is ${T().length} steps: raise LENGTH in TRACK`); return; }
  page = Math.max(0, pg);
  if (playing && follow) { follow = false; $('#follow').classList.remove('on'); }
  renderGrid(); renderMinimap();
});

// ---------------------------------------------------------------- tabs
function renderTabs() {
  const t = T();
  const tabs = $('#tabs');
  tabs.innerHTML = '';
  const add = (label, id, cls = '') => {
    const b = h('button', `tab ${cls}${tab === id ? ' on' : ''}`, label);
    b.addEventListener('click', () => { tab = id; renderTabs(); renderPanel(); });
    tabs.appendChild(b);
  };
  if (selStep >= 0) add(`STEP ${selStep + 1}`, 'step', 'step');
  if (t.type === BREAK) add('CHOPS', 'chops', 'chops');
  if (t.type === CHORD) add('CHORD', 'chord', 'chops');
  if (t.type === STRETCH) add('SAMPLE', 'smp', 'chops');
  PAGES[t.type].forEach((pg, i) => add(pg.name, i));
  if (t.type !== STRETCH) add('GEN', 'gen', 'gen');
  add('TRACK', 'track');
}

// ---------------------------------------------------------------- panel
let tiles = [];
function refreshTiles() { tiles.forEach((x) => x.refresh()); }

function paramTile(k, spice = true) {
  const t = T();
  const def = PARAMS[t.type][k];
  return new Tile({
    label: def.label,
    n: def.options ? def.options.length : 0,
    noCycle: def.options && def.options.length > 8,
    def: def.def,
    fmt: (v) => def.fmt(v),
    get: () => {
      if (selStep >= 0) {
        const l = t.steps[selStep].locks;
        if (l && l[k] !== undefined) return l[k];
      }
      return t.params[k];
    },
    set: (v) => {
      if (selStep >= 0) {
        const s = t.steps[selStep];
        if (!s.locks) s.locks = {};
        s.locks[k] = v;
        syncStep(cur, selStep);
        renderGrid();
      } else {
        t.params[k] = v;
        syncParam(cur, k);
        if (t.type === STRETCH) stretchParamChanged(k);
      }
      dirty();
    },
    reset: () => {
      if (selStep >= 0) {
        const s = t.steps[selStep];
        if (s.locks) { delete s.locks[k]; if (!Object.keys(s.locks).length) s.locks = null; }
        syncStep(cur, selStep);
        renderGrid();
        toast('Lock removed');
      } else { t.params[k] = def.def; syncParam(cur, k); }
      dirty();
    },
    end: () => { if (!playing && selStep < 0 && (t.type === DRUM || t.type === BREAK || t.type === CHORD || t.type === BASS)) preview(cur); },
    state: () => {
      if (selStep < 0) return '';
      const l = t.steps[selStep].locks;
      return l && l[k] !== undefined ? 'lock' : 'ghost';
    },
    die: spice && {
      get: () => t.mask.includes(k),
      toggle: () => {
        const i = t.mask.indexOf(k);
        if (i >= 0) t.mask.splice(i, 1); else t.mask.push(k);
        toast(i >= 0 ? `${def.label}: not spiced` : `${def.label}: SPICE varies it per step`);
        dirty();
      },
    },
  });
}

function genTile(d) {
  const t = T();
  const live = t.type === DRUM && (d.key === 'hits' || d.key === 'rotate');
  const notes = t.type === FM && (d.key === 'root' || d.key === 'scale' || d.key === 'oct');
  const reg = t.type === BASS && d.key === 'boct';
  return new Tile({
    label: d.label,
    n: d.n,
    noCycle: d.n > 8,
    def: d.def,
    fmt: d.fmt,
    get: () => t.gen[d.key],
    set: (v) => {
      t.gen[d.key] = v;
      if (live) { euclid(t); syncTrack(cur); renderGrid(); renderMinimap(); clipDirty[cur] = 1; }
      if (notes) { refreshNotes(t); syncTrack(cur); renderGrid(); renderMachineHead(); }
      if (reg) { resolveBass(P, t); syncTrack(cur); renderGrid(); }
      dirty();
    },
    begin: () => { if (live) pushUndo('Euclid'); if (reg) pushUndo('Register'); },
    end: () => { if (reg && !playing) preview(cur); },
  });
}

function stepTile(label, get, set, fmt, n, def) {
  return new Tile({
    label, n, noCycle: n > 8, def, fmt, get,
    set: (v) => { set(v); syncStep(cur, selStep); renderGrid(); dirty(); },
  });
}

const STEP_LENS = [0.1, 0.25, 0.5, 0.75, 1, 1.5, 2, 3, 4, 6, 8, 12, 16];
const nearestIdx = (a, x) => a.reduce((bi, v, i) => (Math.abs(v - x) < Math.abs(a[bi] - x) ? i : bi), 0);

function renderPanel() {
  const panel = $('#panel');
  panel.innerHTML = '';
  tiles = [];
  const t = T();
  const add = (tl) => { tiles.push(tl); panel.appendChild(tl.el); return tl; };
  const ab = (label, fn, cls = '') => { const b = btn(label, fn, `act ${cls}`); panel.appendChild(b); return b; };
  if (typeof tab === 'number') {
    const pg = PAGES[t.type][tab];
    panel.className = pg.cols === 5 ? 'p-lfo' : pg.cols === 3 ? 'p-feel' : 'p-sound';
    for (const k of pg.idx) add(paramTile(k, pg.cols !== 5 && pg.cols !== 3 && !(t.type === BREAK && k === 1)));
  } else if (tab === 'chops') {
    renderChops(panel, add, ab);
  } else if (tab === 'chord') {
    renderChordTab(panel, add, ab);
  } else if (tab === 'smp') {
    renderSampleTab(panel, add, ab);
  } else if (tab === 'gen') {
    panel.className = 'p-gen';
    if (t.type === DRUM) {
      ab('<b>🎲</b>BEAT', () => rollTrack(cur), 'hot');
      ab('<b>🔊</b>SOUND', () => rollSound(cur));
      ab('<b>◎</b>EUCLID', () => { pushUndo('Euclid'); euclid(t); afterGen(); toast('Euclid: drag E.HITS / E.ROT'); });
      ab('<b>🧬</b>MUTATE', () => { pushUndo('Mutate'); const m = t.gen.mutate; t.gen.mutate = Math.max(m, 0.6); mutate(t); t.gen.mutate = m; afterGen(); });
    } else if (t.type === BREAK) {
      ab('<b>🎲</b>BREAK', () => rollTrack(cur), 'hot');
      ab('<b>🔀</b>SHUFFLE', () => { pushUndo('Shuffle'); genBreak(t, 'shuffle'); afterGen(); toast('The break’s own beats, re-ordered'); });
      ab('<b>✨</b>FX', () => { pushUndo('Roll FX'); genBreak(t, 'fx'); afterGen(); toast('New reverse / pitch / comb / delay / stutter spots'); });
      ab('<b>🧽</b>CLEAN', () => { pushUndo('Clean'); genBreak(t, 'clean'); afterGen(); toast('Effects and rolls removed'); });
    } else if (t.type === CHORD) {
      ab('<b>🎲</b>RHYTHM', () => rollTrack(cur), 'hot');
      ab('<b>📜</b>CHORDS', openChordList);
      ab('<b>🔊</b>SOUND', () => rollSound(cur));
      ab('<b>🧬</b>MUTATE', () => { pushUndo('Mutate'); const m = t.gen.mutate; t.gen.mutate = Math.max(m, 0.6); mutate(t); t.gen.mutate = m; afterGen(); });
    } else if (t.type === BASS) {
      ab('<b>🎲</b>BASSLINE', () => rollTrack(cur), 'hot');
      ab('<b>🎵</b>NOTES', () => { pushUndo('Roll notes'); genBass(P, t, 'notes'); afterGen(); toast('New notes, same rhythm: still on the chords'); });
      ab('<b>🥁</b>RHYTHM', () => { pushUndo('Roll rhythm'); genBass(P, t, 'rhythm'); afterGen(); });
      ab('<b>🔊</b>SOUND', () => rollSound(cur));
    } else {
      ab('<b>🎲</b>ALL', () => rollTrack(cur), 'hot');
      ab('<b>🎵</b>NOTES', () => { pushUndo('Roll notes'); genFM(t, 'notes'); afterGen(); });
      ab('<b>🥁</b>RHYTHM', () => { pushUndo('Roll rhythm'); genFM(t, 'rhythm'); afterGen(); });
      ab('<b>🔊</b>SOUND', () => rollSound(cur));
    }
    for (const d of GEN_DEFS[t.type]) add(genTile(d));
  } else if (tab === 'track') {
    panel.className = 'p-track';
    add(new Tile({
      label: 'LENGTH', n: MAXSTEPS, noCycle: true,
      get: () => enumValue(t.length - 1, MAXSTEPS),
      set: (v) => { t.length = enumIndex(v, MAXSTEPS) + 1; afterMeta(); },
      fmt: () => `${t.length}`,
    }));
    add(new Tile({
      label: 'SPEED', n: SPEEDS.length,
      get: () => enumValue(t.speed, SPEEDS.length),
      set: (v) => { t.speed = enumIndex(v, SPEEDS.length); afterMeta(); },
      fmt: (v) => SPEED_LABELS[enumIndex(v, SPEEDS.length)],
    }));
    add(new Tile({
      label: 'CHOKE', n: 5,
      get: () => enumValue(t.choke, 5),
      set: (v) => { t.choke = enumIndex(v, 5); afterMeta(); },
      fmt: (v) => ['OFF', 'A', 'B', 'C', 'D'][enumIndex(v, 5)],
    }));
    add(paramTile(P_VOL, false));
    ab('◀ SHIFT', () => shiftSteps(-1));
    ab('SHIFT ▶', () => shiftSteps(1));
    ab('×2 LENGTH', doubleTrack);
    ab('✕ CLEAR', clearTrack, 'warn');
    ab('COPY', () => { clip = JSON.stringify(t); toast('Track copied'); });
    ab('PASTE', pasteTrack);
    ab('💾 SAVE SOUND', saveSound);
    ab(t.mute ? 'UNMUTE' : 'MUTE', () => { toggleMute(cur); renderPanel(); scrIdle(); }, t.mute ? 'on' : '');
    ab(t.solo ? 'UNSOLO' : 'SOLO', () => { t.solo = !t.solo; syncMutes(); renderPanel(); dirty(); }, t.solo ? 'on' : '');
    ab('⇄ MACHINE', () => openPicker(cur, true));
    ab('⏏ REMOVE', ejectTrack, 'warn');
    ab('▶ HEAR', () => preview(cur));
  } else if (tab === 'step') {
    if (selStep < 0) { tab = 0; renderPanel(); return; }
    panel.className = 'p-step';
    const s = t.steps[selStep];
    add(stepTile('VELOCITY', () => s.vel, (v) => { s.vel = Math.max(0.02, v); }, (v) => `${Math.round(v * 100)}`, 0, 0.8));
    add(stepTile('CHANCE', () => s.prob, (v) => { s.prob = Math.max(0.05, v); }, (v) => `${Math.round(Math.max(0.05, v) * 100)}%`, 0, 1));
    add(stepTile('RATCHET', () => enumValue(s.rat - 1, 4), (v) => { s.rat = enumIndex(v, 4) + 1; }, (v) => `×${enumIndex(v, 4) + 1}`, 4));
    if (t.type === FM) {
      const sc = scaleOf(t.gen).length;
      const lo = -sc, n = sc * 6;
      add(stepTile('NOTE', () => enumValue(Math.max(0, Math.min(n - 1, s.deg - lo)), n),
        (v) => { s.deg = lo + enumIndex(v, n); s.note = degToNote(t.gen, s.deg); },
        (v) => noteName(degToNote(t.gen, lo + enumIndex(v, n))), n));
      add(stepTile('GATE', () => enumValue(nearestIdx(STEP_LENS, s.len), STEP_LENS.length),
        (v) => { s.len = STEP_LENS[enumIndex(v, STEP_LENS.length)]; },
        (v) => `${STEP_LENS[enumIndex(v, STEP_LENS.length)]} st`, STEP_LENS.length));
      add(stepTile('SLIDE', () => enumValue(s.slide, 2), (v) => { s.slide = enumIndex(v, 2); }, (v) => (enumIndex(v, 2) ? 'ON ⌒' : 'OFF'), 2));
    } else if (t.type === BREAK) {
      const n = Math.max(1, t.slices.length);
      add(stepTile('SLICE', () => enumValue(Math.min(n - 1, s.sl), n), (v) => { s.sl = enumIndex(v, n); auditSlice = s.sl; if (tab === 'step') drawWave(); },
        (v) => { const k = enumIndex(v, n); const x = t.slices[k]; return x ? `${k + 1} ${ROLE_NAME[x.role] || ''}` : '–'; }, n));
      add(paramTile(BRK_PITCH, false));
      add(paramTile(BRK_REV, false));
      add(paramTile(P_DLY, false));
    } else if (t.type === STRETCH) {
      add(stepTile('LENGTH', () => enumValue(Math.max(0, Math.min(MAXSTEPS - 1, Math.round(s.len) - 1)), MAXSTEPS),
        (v) => { s.len = enumIndex(v, MAXSTEPS) + 1; }, (v) => `${enumIndex(v, MAXSTEPS) + 1} st`, MAXSTEPS));
      add(paramTile(ST_PITCH, false));
      add(paramTile(ST_FROM, false));
      add(paramTile(ST_REV, false));
      add(paramTile(ST_TUNE, false));
    } else if (t.type === BASS) {
      const lo = bassRegister(t) - 12, n = 49;
      add(stepTile('NOTE', () => enumValue(Math.max(0, Math.min(n - 1, s.note - lo)), n),
        (v) => { setBassNote(P, t, selStep, lo + enumIndex(v, n)); },
        (v) => { const m = lo + enumIndex(v, n); return `${noteName(m)}${inChord(P, t, selStep, m) ? ' ✓' : ''}`; }, n));
      add(stepTile('GATE', () => enumValue(nearestIdx(STEP_LENS, s.len), STEP_LENS.length),
        (v) => { s.len = STEP_LENS[enumIndex(v, STEP_LENS.length)]; },
        (v) => `${STEP_LENS[enumIndex(v, STEP_LENS.length)]} st`, STEP_LENS.length));
      add(stepTile('SLIDE', () => enumValue(s.slide, 2), (v) => { s.slide = enumIndex(v, 2); }, (v) => (enumIndex(v, 2) ? 'ON ⌒' : 'OFF'), 2));
      add(stepTile('ACCENT', () => enumValue(s.vel >= 0.9 ? 1 : 0, 2), (v) => { s.vel = enumIndex(v, 2) ? 0.95 : Math.min(s.vel, 0.75); },
        (v) => (enumIndex(v, 2) ? 'ON' : 'OFF'), 2));
      add(paramTile(9, false));
    } else if (t.type === CHORD) {
      add(stepTile('CHORD', () => enumValue(s.ch, NPADS), (v) => { s.ch = enumIndex(v, NPADS); },
        (v) => { const k = enumIndex(v, NPADS); return `${k + 1} ${padName(t.pads[k])}`; }, NPADS));
      add(stepTile('GATE', () => enumValue(nearestIdx(STEP_LENS, s.len), STEP_LENS.length),
        (v) => { s.len = STEP_LENS[enumIndex(v, STEP_LENS.length)]; },
        (v) => `${STEP_LENS[enumIndex(v, STEP_LENS.length)]} st`, STEP_LENS.length));
      add(paramTile(1, false));
      add(paramTile(9, false));
    } else {
      const tl = add(paramTile(0));
      tl.lb.textContent = 'PITCH';
      add(paramTile(13)).lb.textContent = 'DECAY';
      add(paramTile(8)).lb.textContent = 'NOISE';
    }
    ab('▶ HEAR', () => preview(cur, selStep));
    ab('COPY', () => { stepClip = JSON.stringify(s); toast('Step copied'); });
    ab('PASTE', pasteStep);
    ab(s.frz ? '❄ FROZEN' : '❄ FREEZE', () => { s.frz = s.frz ? 0 : 1; renderGrid(); renderPanel(); dirty(); }, s.frz ? 'on' : '');
    ab('◀', () => moveSel(-1));
    ab('▶', () => moveSel(1));
    ab('⌫ LOCKS', () => { s.locks = null; syncStep(cur, selStep); renderGrid(); refreshTiles(); dirty(); toast('Locks cleared'); });
    ab('✓ DONE', () => { selStep = -1; tab = 0; renderMachine(); }, 'on');
  }
}
function pasteStep() {
  if (!stepClip || selStep < 0) { toast('Copy a step first'); return; }
  const t = T();
  const src = JSON.parse(stepClip);
  const s = t.steps[selStep];
  Object.assign(s, src, { frz: s.frz });
  if (s.locks) for (const k in s.locks) if (+k >= PARAMS[t.type].length) delete s.locks[k];
  s.note = t.type === FM ? degToNote(t.gen, s.deg) : s.note;
  if (t.type === BASS) resolveBass(P, t);
  if (t.type === BREAK && t.slices.length) s.sl = Math.min(s.sl, t.slices.length - 1);
  syncStep(cur, selStep); renderGrid(); renderPanel(); dirty();
}
function moveSel(d) {
  const t = T();
  selStep = (selStep + d + t.length) % t.length;
  page = Math.floor(selStep / 16);
  renderMachine();
}

function afterGen() {
  syncTrack(cur);
  clipDirty[cur] = 1;
  if (view === 'machine') { renderGrid(); renderMinimap(); refreshTiles(); }
  dirty();
}
function afterMeta() {
  const t = T();
  syncMeta(cur);
  if (selStep >= t.length) { selStep = -1; renderTabs(); }
  const pages = Math.ceil(t.length / 16);
  if (page >= pages) page = pages - 1;
  renderGrid(); renderMinimap(); scrIdle();
  clipDirty[cur] = 1;
  dirty();
}

// ---------------------------------------------------------------- track operations
function rollTrack(i) {
  const t = P.tracks[i];
  const prev = cur;
  cur = i;
  if (t.type === STRETCH) return;
  pushUndo(t.type === DRUM || t.type === BREAK ? 'Roll beat' : t.type === CHORD ? 'Roll chords' : t.type === BASS ? 'Roll bass' : 'Roll melody');
  cur = prev;
  if (t.type === DRUM) genDrumRhythm(t);
  else if (t.type === BASS) genBass(P, t, 'all');
  else if (t.type === BREAK) { if (!genBreak(t, 'all')) { toast('Load a break first (CHOPS)'); return; } }
  else if (t.type === CHORD) genChordSteps(t);
  else genFM(t, 'all');
  syncTrack(i);
  clipDirty[i] = 1;
  if (i === cur && view === 'machine') { renderGrid(); renderMinimap(); refreshTiles(); }
  flashAt[i] = performance.now();
  dirty();
}
function rollSound(i) {
  const t = P.tracks[i];
  const r = diceSound(t, userPresets);
  if (!r) return;
  pushUndo('Roll sound');
  t.params = r.p;
  t.preset = r.name;
  syncTrack(i);
  if (!playing) preview(i);
  renderMachineHead(); refreshTiles(); renderClips();
  dirty();
  toast(`New ${t.cat.toLowerCase()} sound: ${r.name}`);
}
function loadPreset(pr) {
  const t = T();
  pushUndo('Load sound');
  const catChanged = t.cat !== pr.cat;
  t.cat = pr.cat;
  t.preset = pr.name;
  t.params = pr.p.slice();
  if (t.type === FM && catChanged) { applyCatGen(t); refreshNotes(t); }
  if (t.type === BREAK && catChanged) { const k = t.gen.root; applyCatGen(t); t.gen.root = k; }
  syncTrack(cur);
  if (!playing) preview(cur);
  renderClips();
  dirty();
}
function shiftSteps(d) {
  const t = T();
  pushUndo('Shift');
  const len = t.length;
  const a = t.steps.slice(0, len);
  for (let i = 0; i < len; i++) t.steps[(i + d + len) % len] = a[i];
  if (selStep >= 0) selStep = (selStep + d + len) % len;
  afterGen();
}
function doubleTrack() {
  const t = T();
  if (t.length * 2 > MAXSTEPS) { toast('Max length is 128'); return; }
  pushUndo('Double');
  for (let i = 0; i < t.length; i++) t.steps[i + t.length] = JSON.parse(JSON.stringify(t.steps[i]));
  t.length *= 2;
  syncTrack(cur);
  renderGrid(); renderMinimap(); refreshTiles(); scrIdle();
  clipDirty[cur] = 1;
  dirty();
  toast(`Length ${t.length}: tweak the copy for variation`);
}
function clearTrack() {
  const t = T();
  pushUndo('Clear');
  t.steps.forEach((s, i) => { if (!s.frz) t.steps[i] = Object.assign(newStep(), { deg: s.deg, note: s.note }); });
  selStep = -1;
  if (tab === 'step') tab = 0;
  syncTrack(cur);
  renderMachine();
  dirty();
}
function pasteTrack() {
  if (!clip) { toast('Copy a track first'); return; }
  pushUndo('Paste');
  const color = T().color;
  P.tracks[cur] = cleanTrack(JSON.parse(clip), cur);
  Object.assign(P.tracks[cur], { color, solo: false, used: true });
  syncTrack(cur);
  syncMutes();
  selStep = -1;
  tab = 0;
  renderMachine();
  dirty();
  toast('Track pasted');
}
function saveSound() {
  const t = T();
  askName('Save sound as', t.preset.slice(0, 20), (name) => {
    const existing = userPresets.findIndex((p) => p.name === name && p.type === t.type && p.cat === t.cat);
    const pr = { type: t.type, cat: t.cat, name, p: t.params.slice(), user: true };
    if (existing >= 0) userPresets[existing] = pr; else userPresets.push(pr);
    saveUserPresets(userPresets);
    t.preset = name;
    renderMachineHead();
    dirty();
    toast(`Saved to ${t.cat} ★`);
  });
}

// ✨ a brand new coherent groove. On an empty project it first sets up a starter kit.
const GROOVE_SCALES = [1, 2, 7, 3, 0, 6, 9, 5, 10];
function newGroove() {
  pushUndo('New groove', true);
  const root = (Math.floor(Math.random() * 12) + 0.5) / 12;
  const scale = (pick(GROOVE_SCALES) + 0.5) / SCALES.length;
  if (!P.tracks.some((t) => t.used)) {
    STARTER.forEach(([type, name], i) => { const c = P.tracks[i].color; P.tracks[i] = newTrack(type, name, i); P.tracks[i].color = c; });
    P.tracks[2].choke = 1; P.tracks[3].choke = 1;
  }
  P.tracks.forEach((t) => {
    if (!t.used) return;
    if (t.type === DRUM) {
      t.gen.density = Math.min(1, Math.max(0.15, 0.35 + (Math.random() - 0.4) * 0.6));
      if (Math.random() < 0.3) {
        const pr = pick(presetsFor(DRUM, t.cat, userPresets));
        if (pr) { t.params = pr.p.slice(); t.preset = pr.name; }
      }
      genDrumRhythm(t);
    } else if (t.type === STRETCH) {
      // TAFFY is not generative: it keeps its sample and notes
    } else if (t.type === BASS) {
      t.gen.root = root;
      t.gen.scale = scale;
    } else if (t.type === BREAK) {
      t.gen.root = root;
      genBreak(t, 'all');
    } else if (t.type === CHORD) {
      t.gen.root = root;
      t.gen.scale = scale;
      const minorish = [1, 2, 3, 7, 9, 10].includes(enumIndex(scale, SCALES.length));
      // a fresh harmony in the new key: a progression or a J-6 set of the right colour
      const sets = minorish ? [PROGRESSIONS.length + 12, 3, 5, PROGRESSIONS.length + Math.floor(Math.random() * 100)] : [0, 1, 2, 9, 10, 11, 13, 14, 15];
      applyList(t, pick(sets), enumIndex(root, 12));
      genChordSteps(t);
    } else {
      t.gen.root = root;
      t.gen.scale = scale;
      genFM(t, 'all');
    }
  });
  // bass lines last: they follow the chords that were just made
  P.tracks.forEach((t) => { if (t.used && t.type === BASS) genBass(P, t, 'all'); });
  sendProject();
  selStep = -1;
  renderAll();
  dirty();
  toast(`✨ New groove in ${NOTE_NAMES[enumIndex(root, 12)]} ${SCALES[enumIndex(scale, SCALES.length)].name.toLowerCase()}: ↶ to undo`, 2600);
  if (!playing) setPlaying(true);
}

// ---------------------------------------------------------------- overlays
function openSheet(build) {
  const sheet = $('#sheet');
  sheet.innerHTML = '';
  sheet.className = '';
  build(sheet);
  $('#overlay').hidden = false;
  sheetArmed = false;
}
// A sheet opened by a finger lifting (a square, a button) must not take the click that follows that same touch:
// the click would land on whatever button of the sheet is under the finger. Clicks count once a new touch starts.
let sheetArmed = true;
$('#overlay').addEventListener('pointerdown', () => { sheetArmed = true; }, true);
$('#overlay').addEventListener('click', (e) => { if (!sheetArmed) { e.stopPropagation(); e.preventDefault(); } }, true);
function closeSheet() { $('#overlay').hidden = true; $('#sheet').innerHTML = ''; }
$('#overlay').addEventListener('pointerdown', (e) => { if (e.target.id === 'overlay') closeSheet(); });
window.fizzBack = () => {
  if (!$('#overlay').hidden) { closeSheet(); return true; }
  if (selStep >= 0) { selStep = -1; if (tab === 'step') tab = 0; renderMachine(); return true; }
  if (view !== 'home') { showView('home'); return true; }
  return false;
};

function header(sheet, title, extra = []) {
  const hd = h('h2');
  hd.append(h('span', '', title));
  const r = h('div', 'row2');
  r.append(...extra, btn('✕', closeSheet, 'x'));
  hd.append(r);
  sheet.appendChild(hd);
}

function openBrowser() {
  const t = T();
  const m = MACHINES[t.type];
  let bCat = t.cat;
  openSheet((sheet) => {
    sheet.className = m.theme;
    header(sheet, `${m.brand} SOUNDS · TRACK ${cur + 1}`, [btn('🎲', () => { rollSound(cur); closeSheet(); }, 'accent')]);
    const cats = h('div', 'chips');
    const list = h('div', 'plist');
    const draw = () => {
      cats.innerHTML = '';
      m.cats.forEach((c) => cats.append(btn(m.label[c], () => { bCat = c; draw(); }, c === bCat ? 'on' : '')));
      list.innerHTML = '';
      for (const pr of presetsFor(t.type, bCat, userPresets)) {
        list.append(btn(`${pr.user ? '★ ' : ''}${escapeHTML(pr.name)}`, () => {
          loadPreset(pr);
          renderMachine();
          draw();
        }, pr.name === T().preset && pr.cat === T().cat ? 'cur' : ''));
      }
    };
    draw();
    sheet.append(cats, list);
  });
}

function askName(title, initial, done) {
  openSheet((sheet) => {
    header(sheet, title);
    const inp = h('input', 'name');
    inp.value = initial;
    inp.maxLength = 24;
    const ok = () => {
      const v = inp.value.trim().replace(/\s+/g, ' ');
      if (!v) { toast('Enter a name'); return; }
      closeSheet();
      done(v);
    };
    inp.addEventListener('keydown', (e) => { if (e.key === 'Enter') ok(); });
    const r = h('div', 'row2');
    r.append(btn('Cancel', closeSheet), btn('Save', ok, 'on'));
    sheet.append(inp, r);
    setTimeout(() => { inp.focus(); inp.select(); }, 50);
  });
}

function openMenu() {
  openSheet((sheet) => {
    header(sheet, `FIZZBOX · ${escapeHTML(P.name)}`);
    const m = h('div', 'menu');
    m.append(
      btn('💾 Save', () => {
        if (P.name === 'Untitled' || P.name === 'Demo') saveAs(); else { saveProjectAs(P.name, P); closeSheet(); toast(`Saved “${P.name}”`); }
      }),
      btn('💾 Save as…', saveAs),
      btn('📂 Open…', openProjects),
      btn('🌱 New empty', () => {
        pushUndo('New project', true);
        const bpm = P.bpm;
        P = newProject(false);
        P.bpm = bpm;
        afterProjectLoad('New project: ↶ undo brings the old one back');
      }),
      btn('🎛 Load demo', () => { pushUndo('Load demo', true); P = newProject(true); afterProjectLoad('Demo loaded'); }),
      btn('❓ How to play', openHelp),
    );
    sheet.append(m);
  });
}
function saveAs() {
  askName('Save project as', P.name === 'Untitled' ? 'My groove' : P.name, (name) => {
    P.name = name;
    if (saveProjectAs(name, P)) toast(`Saved “${name}”`); else toast('Storage full: could not save', 3000);
    renderClips();
    dirty();
  });
}
function openProjects() {
  openSheet((sheet) => {
    header(sheet, 'OPEN PROJECT');
    const l = h('div', 'list');
    const names = listProjects();
    if (!names.length) l.append(h('div', 'hint', 'No saved projects yet. Use 💾 Save as… first.'));
    for (const n of names) {
      const r = h('div', 'row');
      r.append(
        btn(escapeHTML(n), () => {
          const p = loadProject(n);
          if (!p) { toast('Could not read that project'); return; }
          pushUndo('Open project', true);
          P = p;
          P.name = n;
          afterProjectLoad(`Opened “${n}”`);
        }),
        btn('🗑', () => { deleteProject(n); openProjects(); toast(`Deleted “${n}”`); }, 'warn'),
      );
      l.append(r);
    }
    sheet.append(l);
  });
}
function afterProjectLoad(msg) {
  closeSheet();
  cur = 0; page = 0; selStep = -1; tab = 0;
  sendProject();
  showView('home');
  dirty();
  toast(msg, 2200);
}
function openHelp() {
  openSheet((sheet) => {
    header(sheet, 'HOW TO PLAY');
    const d = h('div', 'help');
    d.innerHTML = `
<p><b>Top half: 16 tracks.</b> Tap an empty square to pick a machine and a sound type: you get a sound and a fresh pattern right away. Tap a track to open its machine. <b>Hold</b> a track to mute it.</p>
<p><b>Bottom half: punch-in FX.</b> Hold a pad to engage it and slide your finger: left/right and up/down shape the effect (the screen shows what each axis does). Let go and it's gone. Hold two at once to stack them.</p>
<p><b>✨</b> rolls a whole new groove in one key (on an empty project it sets up a kit first). <b>↶</b> undoes. Drag <b>BPM</b> up or down.</p>
<p><b>On a machine:</b> tap steps to toggle, swipe to paint. <b>Hold a step</b> to select it, then turn any control to <b>lock</b> it to that step (the dot shows locks; double-tap a control to remove its lock).</p>
<p><b>Controls:</b> drag up or right to raise, down or left to lower. Tap a control with a few options to cycle them. Double-tap resets.</p>
<p><b>‹ ›</b> on the screen step through sounds; tap the name for the full list. <b>🎲</b> rolls a new pattern.</p>
<p><b>GRIT FM LFO page:</b> three LFOs, each with WAVE, RATE (in steps), DEPTH (+/-), DEST and MODE. <b>STEP</b> mode holds a new value on every step, <b>TRIG</b> restarts on each note, <b>ONE</b> runs once per note, <b>FREE</b> just runs.</p>
<p><b>GEN tab:</b> DENSITY, CHANCE, key and SCALE shape what the dice make. <b>SPICE</b> varies controls marked with the small 🎲 on every step. <b>EVOLVE</b> mutates the pattern a little every loop.</p>
<p><b>❄ FREEZE:</b> tap steps in freeze mode to protect them from dice and evolve.</p>
<p><b>TRACK tab:</b> LENGTH up to 128 steps (pages in the strip above the steps), SPEED for polyrhythms, CHOKE groups, shift, double, copy/paste, change or remove the machine.</p>
<p><b>RAZOR break chopper:</b> CHOPS shows the break, its slices coloured by what they are (red kick, yellow snare, dark yellow ghost, blue hat). <b>📂 LOAD</b> any loop from the phone or pick a <b>🥁</b> built-in one: RAZOR finds the hits, guesses bars and tempo and programs a beat. Tap the waveform to hear a slice; with a step held, the tapped slice goes on that step. <b>⟳ ROLE</b> fixes a slice the analysis got wrong. MODE GRID cuts even slices, HITS cuts at every hit.</p>
<p><b>RAZOR GEN:</b> STYLE (jungle, drum &amp; bass, breakcore, halftime, original) decides the groove; EDITS how far it strays from the original break; FX how often reversed, pitched-down, comb, delay, stutter and tape-stop hits appear. <b>🔀</b> re-orders the break's own beats, <b>✨</b> re-rolls just the effects, <b>🧽</b> removes them. Lock PITCH, REVERSE, COMB etc. on any step like any other control.</p>
<p><b>CANOPY chord machine:</b> 12 pads, each a chord of at least four voices (THICKEN adds more). Play them live; <b>● REC</b> while playing drops what you play on the nearest step (hold = longer chord); when stopped it writes step by step. The CHORD tab edits the last pad you touched; <b>📜 LIST</b> loads the 100 J-6 sets or voice-led progressions in any key. <b>▦ STEPS</b> shows the sequence.</p>
<p><b>TAFFY vocal stretch:</b> load a vocal (🎤 SAMPLES or 📂 LOAD). It is spread over <b>BARS</b> (8 by default) and one note covering the whole pattern is put on step 1. On the SAMPLE tab drag the pink handles to choose which part is stretched; with a step held, tap the wave to say where that step's note starts reading. <b>ALGO</b>: SMOOTH keeps the voice natural (FORMANT works here), JUNGLE is the gritty old sampler time-stretch (GRAIN size, TEXTURE crossfade), WERP locks grains to the beat, CLOUD smears it into a pad. <b>♪ PITCH</b> opens a lane: drag a step up or down and the voice moves there and stays until the next change; <b>TUNE</b> autotunes to the KEY, to CANOPY's chords, or chromatically, with SPEED from robotic to gentle.</p>
<p><b>UNDERTOW bass:</b> sub, acid, bounce, garage and roller basslines. With a CANOPY track in the project it reads the chords and lands a chord tone on every chord change, using passing notes only where they don't clash; change the chords and the bassline follows. A note that isn't in the chord shows a dot; notes you pick by hand are kept (●). Velocity 90%+ is an accent.</p>
<p><b>CANOPY sound:</b> a wavetable synth: MORPH sweeps smoothly through 8 waves of the TABLE, with its own envelope and LFO. FEEL plays chords at once, strummed, arpeggiated or humanised.</p>
<p><b>MIX:</b> levels, pans, mute/solo, swing and the master delay, reverb and drive.</p>`;
    sheet.append(d);
  });
}

// ================================================================ RAZOR: chops, break loading
const ROLE_COLOR = { K: '#ff5a36', S: '#ffd400', G: '#b89a2a', H: '#36d6ff', O: '#9aa0a6' };
const ROLE_NAME = { K: 'KICK', S: 'SNARE', G: 'GHOST', H: 'HAT', O: 'OTHER' };
const ROLE_CYCLE = ['K', 'S', 'G', 'H', 'O'];
let auditSlice = 0;
const sliceRole = (t, s) => (t.slices[s.sl] ? t.slices[s.sl].role : 'O');
const sliceTag = (t, s) => `${s.sl + 1}${t.slices[s.sl] ? t.slices[s.sl].role : ''}`;
function fxTag(l) {
  let o = '';
  if (l[BRK_REV] >= 0.5) o += ' ◀';
  if (l[BRK_PITCH] !== undefined) { const st = PARAMS[BREAK][BRK_PITCH].map(l[BRK_PITCH]); if (st) o += ` ${st > 0 ? '+' : ''}${st}`; }
  if (l[3] !== undefined && PARAMS[BREAK][3].map(l[3]) < 0) o += ' ↘';
  if (l[BRK_COMB] > 0.01) o += ' ≋';
  if (l[P_DLY] > 0.3) o += ' ∞';
  return o;
}

// load a break into track i, chop it and program a beat
async function useBreak(i, id, name, undoable = true) {
  const t = P.tracks[i];
  if (t.type !== BREAK) return false;
  const s = await getSample(id);
  if (!s) { toast('Could not load that break'); return false; }
  if (P.tracks[i] !== t) return false; // the track changed meanwhile
  if (undoable) { const c = cur; cur = i; pushUndo('Load break'); cur = c; }
  t.smp = { id, name };
  t.chop = defaultChop();
  t.slices = chop(s, t.chop);
  auditSlice = 0;
  genBreak(t, 'all');
  syncTrack(i);
  clipDirty[i] = 1;
  if (view === 'machine' && i === cur) renderMachine();
  dirty();
  toast(`${name}: ${t.chop.bars} bar${t.chop.bars === 1 ? '' : 's'} · ${Math.round(t.chop.bpm)} BPM · ${t.slices.length} slices`, 2200);
  return true;
}
async function rechop() {
  const t = T();
  if (!t.smp) return;
  const s = await getSample(t.smp.id);
  if (!s) return;
  t.slices = chop(s, t.chop);
  for (const st of t.steps) if (st.sl >= t.slices.length) st.sl %= Math.max(1, t.slices.length);
  syncSlices(cur);
  syncTrack(cur);
  drawWave(); renderGrid(); renderMachineHead();
  dirty();
}
let rechopQ = false;
const rechopSoon = () => { if (rechopQ) return; rechopQ = true; requestAnimationFrame(() => { rechopQ = false; rechop(); }); };

let loadTarget = 0;
function pickFile(i) { loadTarget = i; $('#fileIn').click(); }
$('#fileIn').addEventListener('change', async (e) => {
  const f = e.target.files && e.target.files[0];
  e.target.value = '';
  if (!f) return;
  toast('Reading the sample…', 4000);
  try {
    const buf = await f.arrayBuffer();
    const ctx = eng.ctx || new OfflineAudioContext(2, 1, 44100);
    const ab = await ctx.decodeAudioData(buf);
    const ch = [ab.getChannelData(0)];
    if (ab.numberOfChannels > 1) ch.push(ab.getChannelData(1));
    const toSt = P.tracks[loadTarget].type === STRETCH;
    const s = prepare(ch, ab.sampleRate, toSt ? MAX_VOX_SECONDS : undefined);
    if (!s) { toast('That file is silent'); return; }
    s.name = f.name.replace(/\.[^.]+$/, '').slice(0, 40) || (toSt ? 'Vocal' : 'Break');
    const id = `u:${Date.now().toString(36)}`;
    try { await storeSample(id, s); } catch { toast('Phone storage refused the sample: it plays until the app closes', 3000); }
    smpCache.set(id, s);
    if (toSt) await useStretch(loadTarget, id, s.name);
    else await useBreak(loadTarget, id, s.name);
  } catch (err) {
    console.error(err);
    toast('Could not read that file: try WAV, MP3, OGG or FLAC', 3000);
  }
});

function openBreaks() {
  openSheet((sheet) => {
    sheet.className = 'th-razor';
    header(sheet, `RAZOR BREAKS · TRACK ${cur + 1}`);
    const l = h('div', 'plist');
    BUILTIN.forEach((b, k) => {
      const id = `b:${k}`;
      l.append(btn(`${escapeHTML(b.name)}<small>${b.bpm} BPM</small>`, () => { closeSheet(); useBreak(cur, id, b.name); },
        T().smp && T().smp.id === id ? 'cur' : ''));
    });
    sheet.append(
      btn('📂 Load a break from the phone…', () => { closeSheet(); pickFile(cur); }, 'on wide'),
      h('div', 'hint', 'Built-in breaks are made right here, not sampled. Load any loop (WAV, MP3, OGG, FLAC): RAZOR finds the hits, guesses bars and tempo, and programs a beat. Loaded breaks stay on the phone.'),
      l,
    );
  });
}

function renderChops(panel, add, ab) {
  const t = T();
  panel.className = 'p-chops';
  const wrap = h('div', 'wave');
  const cv = h('canvas');
  wrap.append(cv);
  panel.append(wrap);
  cv.addEventListener('pointerdown', (e) => {
    if (!t.slices.length) { openBreaks(); return; }
    const r = cv.getBoundingClientRect();
    const x = (e.clientX - r.left) / r.width;
    const s = smpCache.get(t.smp && t.smp.id);
    const n = s ? s.L.length : 1;
    let k = 0;
    t.slices.forEach((sl, j) => { if (sl.s / n <= x) k = j; });
    auditSlice = k;
    if (selStep >= 0) { // a selected step takes the tapped slice
      const st = t.steps[selStep];
      st.sl = k; syncStep(cur, selStep); renderGrid(); dirty();
    }
    post({ t: 'preview', i: cur, sl: k, vel: 0.95, locks: selStep >= 0 ? t.steps[selStep].locks : null });
    drawWave();
    const sl = t.slices[k];
    Tile.hook(`SLICE ${k + 1}`, `${ROLE_NAME[sl.role]}${selStep >= 0 ? ` → STEP ${selStep + 1}` : ''}`);
  });
  const ch = t.chop;
  add(new Tile({
    label: 'MODE', n: 2, get: () => enumValue(ch.mode, 2), def: enumValue(0, 2),
    set: (v) => { ch.mode = enumIndex(v, 2); rechopSoon(); }, fmt: (v) => CHOP_MODES[enumIndex(v, 2)],
  }));
  add(new Tile({
    label: 'SLICES', n: SLICE_COUNTS.length, get: () => enumValue(ch.n, SLICE_COUNTS.length),
    set: (v) => { ch.n = enumIndex(v, SLICE_COUNTS.length); rechopSoon(); },
    fmt: (v) => (ch.mode ? `${t.slices.length} hits` : String(SLICE_COUNTS[enumIndex(v, SLICE_COUNTS.length)])),
  }));
  add(new Tile({
    label: 'SENS', get: () => ch.sens, def: 0.5, set: (v) => { ch.sens = v; }, end: () => rechop(),
    fmt: (v) => `${Math.round(v * 100)}`,
  }));
  add(new Tile({
    label: 'BARS', n: BARS_OPTS.length, get: () => enumValue(Math.max(0, BARS_OPTS.indexOf(ch.bars)), BARS_OPTS.length),
    set: (v) => { ch.bars = BARS_OPTS[enumIndex(v, BARS_OPTS.length)]; rechopSoon(); },
    fmt: (v) => { const b = BARS_OPTS[enumIndex(v, BARS_OPTS.length)]; return `${b} · ${Math.round(t.smp ? ch.bpm * (b / ch.bars) : 0)}`; },
  }));
  ab('<b>📂</b>LOAD', () => pickFile(cur), 'hot');
  ab('<b>🥁</b>BREAKS', openBreaks);
  ab('<b>▶</b>LOOP', () => { post({ t: 'preview', i: cur, sl: -1, vel: 0.95 }); });
  ab('<b>⟳</b>ROLE', () => {
    const sl = t.slices[auditSlice];
    if (!sl) return;
    pushUndo('Slice role');
    sl.role = ROLE_CYCLE[(ROLE_CYCLE.indexOf(sl.role) + 1) % ROLE_CYCLE.length];
    sl.on = true;
    drawWave(); renderGrid(); dirty();
    toast(`Slice ${auditSlice + 1} is a ${ROLE_NAME[sl.role].toLowerCase()} now: 🎲 uses it that way`);
  });
  requestAnimationFrame(drawWave);
}

const peakCache = new Map();
function drawWave() {
  const cv = $('#panel .wave canvas');
  if (!cv) return;
  const t = T();
  const dpr = window.devicePixelRatio || 1;
  const w = cv.clientWidth, hh = cv.clientHeight;
  if (!w || !hh) return;
  if (cv.width !== Math.round(w * dpr) || cv.height !== Math.round(hh * dpr)) { cv.width = Math.round(w * dpr); cv.height = Math.round(hh * dpr); }
  const g = cv.getContext('2d');
  g.setTransform(dpr, 0, 0, dpr, 0, 0);
  g.clearRect(0, 0, w, hh);
  const s = t.smp && smpCache.get(t.smp.id);
  if (!s) {
    g.fillStyle = '#ffd400'; g.font = '800 12px system-ui'; g.textAlign = 'center';
    g.fillText(t.smp ? 'loading…' : 'NO BREAK · tap to pick one', w / 2, hh / 2 + 4);
    return;
  }
  const key = `${t.smp.id}:${Math.round(w)}`;
  let pk = peakCache.get(key);
  if (!pk) { pk = peaks(s.L, Math.round(w)); peakCache.set(key, pk); }
  const n = s.L.length;
  // selected slice band
  const sel = t.slices[auditSlice];
  if (sel) { g.fillStyle = 'rgba(255, 212, 0, .16)'; g.fillRect((sel.s / n) * w, 0, ((sel.e - sel.s) / n) * w, hh); }
  g.fillStyle = '#d8d2b8';
  const mid = hh / 2;
  for (let x = 0; x < pk.length / 2; x++) {
    const a = pk[x * 2], b = pk[x * 2 + 1];
    g.fillRect(x, mid - b * mid * 0.95, 1, Math.max(1, (b - a) * mid * 0.95));
  }
  // slice markers, coloured by role
  t.slices.forEach((sl, k) => {
    const x = Math.round((sl.s / n) * w) + 0.5;
    g.fillStyle = ROLE_COLOR[sl.role];
    g.globalAlpha = sl.on ? 1 : 0.4;
    g.fillRect(x, 0, k === auditSlice ? 2 : 1, hh);
    g.fillRect(x, 0, 7, 7);
    g.globalAlpha = 1;
  });
  // bar lines
  g.fillStyle = 'rgba(255,255,255,.25)';
  const bars = t.chop.bars;
  for (let b = 1; b < bars; b++) g.fillRect(Math.round((b / bars) * w), hh - 6, 1, 6);
}

// ================================================================ TAFFY: vocal stretch
let laneView = false;
const SPS = PARAMS[STRETCH];
const stBars = (t) => ST_BARS[enumIndex(t.params[ST_BARS_P], ST_BARS.length)];
const smpName = (id) => (id.startsWith('v:') ? (VOX[+id.slice(2)] || VOX[0]).name : id.startsWith('b:') ? (BUILTIN[+id.slice(2)] || BUILTIN[0]).name : 'Sample');

// Lay the pattern over BARS bars. A simple pattern (one note, or none) becomes one note over the whole pattern.
function fitStretch(t, fresh) {
  const bars = stBars(t);
  const oldLen = t.length;
  if (bars * 16 <= MAXSTEPS) { t.speed = SPEEDS.indexOf(1); t.length = Math.max(1, Math.round(bars * 16)); }
  else { t.speed = SPEEDS.indexOf(0.5); t.length = Math.min(MAXSTEPS, Math.round(bars * 8)); }
  let ons = 0;
  for (let i = 0; i < oldLen; i++) if (t.steps[i].on) ons++;
  const s0 = t.steps[0];
  if (fresh) t.steps.forEach((x, i) => { if (!x.frz) t.steps[i] = newStep(); });
  if (fresh || ons === 0 || (ons === 1 && s0.on)) {
    Object.assign(t.steps[0], { on: 1, len: t.length, vel: 0.9, prob: 1, rat: 1 });
  } else if (s0.on && Math.abs(s0.len - oldLen) < 0.01) s0.len = t.length;
}

async function useStretch(i, id, name, undoable = true) {
  const t = P.tracks[i];
  if (t.type !== STRETCH) return false;
  const s = await getSample(id);
  if (!s) { toast('Could not load that sample'); return false; }
  if (P.tracks[i] !== t) return false;
  if (undoable) { const c = cur; cur = i; pushUndo('Load sample'); cur = c; }
  t.smp = { id, name };
  t.params[ST_START] = 0; t.params[ST_END] = 1;
  fitStretch(t, true);
  syncTrack(i);
  clipDirty[i] = 1;
  if (view === 'machine' && i === cur) renderMachine();
  dirty();
  const sec = s.L.length / s.sr, song = stBars(t) * 4 * 60 / P.bpm;
  toast(`${name}: ${sec.toFixed(1)} s over ${ST_BARS_LBL[ST_BARS.indexOf(stBars(t))]} bars · ${(song / sec).toFixed(2)}× time`, 2400);
  samplePitch(s).then(() => { if (view === 'machine' && P.tracks[cur] === t && tab === 'smp') drawStretch(); });
  return true;
}

function stretchParamChanged(k) {
  const t = T();
  if (k === ST_BARS_P) {
    fitStretch(t, false);
    syncTrack(cur);
    renderGrid(); renderMinimap(); renderMachineHead();
    clipDirty[cur] = 1;
  }
  if (tab === 'smp') drawStretch();
}

function stCellText(s) {
  if (s.on) return `▶${s.locks && s.locks[ST_PITCH] !== undefined ? ` ${fmtSemi(s.locks[ST_PITCH])}` : ''}`;
  return s.locks && s.locks[ST_PITCH] !== undefined ? fmtSemi(s.locks[ST_PITCH]) : '';
}
const fmtSemi = (v) => { const x = SPS[ST_PITCH].map(v); return x > 0 ? `+${x}` : `${x}`; };

function openSamples() {
  openSheet((sheet) => {
    sheet.className = 'th-taffy';
    header(sheet, `TAFFY SAMPLES · TRACK ${cur + 1}`);
    const l = h('div', 'plist');
    const cur0 = T().smp && T().smp.id;
    VOX.forEach((v, k) => {
      const id = `v:${k}`;
      l.append(btn(`🎤 ${escapeHTML(v.name)}<small>sung here · ${v.bpm} BPM</small>`, () => { closeSheet(); useStretch(cur, id, v.name); }, cur0 === id ? 'cur' : ''));
    });
    BUILTIN.forEach((b, k) => {
      const id = `b:${k}`;
      l.append(btn(`🥁 ${escapeHTML(b.name)}<small>break · ${b.bpm} BPM</small>`, () => { closeSheet(); useStretch(cur, id, b.name); }, cur0 === id ? 'cur' : ''));
    });
    sheet.append(
      btn('📂 Load a vocal or loop from the phone…', () => { closeSheet(); pickFile(cur); }, 'on wide'),
      h('div', 'hint', 'Load any vocal, acapella or loop (WAV, MP3, OGG, FLAC, up to a minute). TAFFY spreads it over BARS bars and puts down one note for the whole pattern. The built-in vocals are sung by a little synth in the app.'),
      l,
    );
  });
}

function renderSampleTab(panel, add, ab) {
  const t = T();
  panel.className = 'p-chops';
  const wrap = h('div', 'wave');
  const cv = h('canvas');
  wrap.append(cv);
  panel.append(wrap);
  let drag = null;
  const xOf = (e) => { const r = cv.getBoundingClientRect(); return Math.max(0, Math.min(1, (e.clientX - r.left) / r.width)); };
  const showRegion = () => Tile.hook('REGION', `${(t.params[ST_START] * 100).toFixed(1)}% – ${(t.params[ST_END] * 100).toFixed(1)}%`);
  const apply = (x) => {
    let a = t.params[ST_START], b = t.params[ST_END];
    if (drag.mode === 'a') a = Math.min(x, b - 0.004);
    else if (drag.mode === 'b') b = Math.max(x, a + 0.004);
    else {
      const w = drag.b0 - drag.a0;
      a = Math.max(0, Math.min(1 - w, drag.a0 + (x - drag.x0)));
      b = a + w;
    }
    t.params[ST_START] = Math.max(0, a); t.params[ST_END] = Math.min(1, b);
    syncParam(cur, ST_START); syncParam(cur, ST_END);
    refreshTiles(); drawStretch(); showRegion();
  };
  cv.addEventListener('pointerdown', (e) => {
    if (!t.smp) { openSamples(); return; }
    const x = xOf(e);
    const rw = cv.getBoundingClientRect().width;
    const a = t.params[ST_START], b = t.params[ST_END];
    if (selStep >= 0) { // a held step: tapping the region says where that step's note reads from
      const u = (x - a) / Math.max(1e-6, b - a);
      if (u >= 0 && u <= 1) {
        const st = t.steps[selStep];
        if (!st.locks) st.locks = {};
        st.locks[ST_FROM] = 0.01 + 0.99 * u;
        syncStep(cur, selStep); renderGrid(); refreshTiles(); dirty(); drawStretch();
        if (!playing) preview(cur, selStep);
        Tile.hook(`STEP ${selStep + 1} FROM`, `${Math.round(u * 100)}%`);
        return;
      }
    }
    pushUndo('Region');
    const near = 24 / Math.max(1, rw);
    const mode = Math.abs(x - a) < near ? 'a' : Math.abs(x - b) < near ? 'b' : x > a && x < b ? 'move' : x < a ? 'a' : 'b';
    drag = { id: e.pointerId, mode, x0: x, a0: a, b0: b };
    try { cv.setPointerCapture(e.pointerId); } catch { /* ignore */ }
    if (mode !== 'move') apply(x);
  });
  cv.addEventListener('pointermove', (e) => { if (drag && e.pointerId === drag.id) apply(xOf(e)); });
  const up = (e) => { if (!drag || e.pointerId !== drag.id) return; drag = null; dirty(); if (!playing) preview(cur); };
  cv.addEventListener('pointerup', up);
  cv.addEventListener('pointercancel', up);
  add(paramTile(ST_ALGO, false));
  add(paramTile(ST_BARS_P, false));
  add(paramTile(ST_START, false));
  add(paramTile(ST_END, false));
  ab('<b>📂</b>LOAD', () => pickFile(cur), 'hot');
  ab('<b>🎤</b>SAMPLES', openSamples);
  ab('<b>▶</b>HEAR', () => preview(cur));
  ab('<b>⟲</b>RESET', () => {
    pushUndo('Reset stretch');
    t.params[ST_START] = 0; t.params[ST_END] = 1;
    fitStretch(t, true);
    syncTrack(cur); renderMachine(); clipDirty[cur] = 1; dirty();
    toast('Whole sample, one note over the whole pattern');
  });
  requestAnimationFrame(drawStretch);
}

function drawStretch() {
  const cv = $('#panel .wave canvas');
  const t = T();
  if (!cv || t.type !== STRETCH) return;
  const dpr = window.devicePixelRatio || 1;
  const w = cv.clientWidth, hh = cv.clientHeight;
  if (!w || !hh) return;
  if (cv.width !== Math.round(w * dpr) || cv.height !== Math.round(hh * dpr)) { cv.width = Math.round(w * dpr); cv.height = Math.round(hh * dpr); }
  const g = cv.getContext('2d');
  g.setTransform(dpr, 0, 0, dpr, 0, 0);
  g.clearRect(0, 0, w, hh);
  const cs = getComputedStyle($('#machine'));
  const ink = cs.getPropertyValue('--wave').trim() || '#ff7ab8';
  const hot = cs.getPropertyValue('--led').trim() || '#ff4fa0';
  const s = t.smp && smpCache.get(t.smp.id);
  if (!s) {
    g.fillStyle = hot; g.font = '800 12px system-ui'; g.textAlign = 'center';
    g.fillText(t.smp ? 'loading…' : 'NO SAMPLE · tap to pick one', w / 2, hh / 2 + 4);
    return;
  }
  const key = `${t.smp.id}:${Math.round(w)}`;
  let pk = peakCache.get(key);
  if (!pk) { pk = peaks(s.L, Math.round(w)); peakCache.set(key, pk); }
  const a = t.params[ST_START] * w, b = t.params[ST_END] * w;
  // region
  g.fillStyle = 'rgba(255,255,255,.07)';
  g.fillRect(a, 0, b - a, hh);
  const mid = hh / 2;
  for (let x = 0; x < pk.length / 2; x++) {
    const lo = pk[x * 2], hi = pk[x * 2 + 1];
    g.globalAlpha = x >= a && x <= b ? 1 : 0.28;
    g.fillStyle = ink;
    g.fillRect(x, mid - hi * mid * 0.9, 1, Math.max(1, (hi - lo) * mid * 0.9));
  }
  g.globalAlpha = 1;
  // the sung pitch, as a thin line (MIDI 36..84)
  if (s.f0) {
    g.strokeStyle = 'rgba(255,255,255,.75)'; g.lineWidth = 1.2;
    g.beginPath();
    let pen = false;
    const n = s.L.length;
    for (let k = 0; k < s.f0.length; k++) {
      const f = s.f0[k];
      if (!f) { pen = false; continue; }
      const x = ((k * s.hop) / n) * w;
      const m = 69 + 12 * Math.log2(f / 440);
      const y = hh - 4 - ((m - 36) / 48) * (hh - 8);
      if (pen) g.lineTo(x, y); else g.moveTo(x, y);
      pen = true;
    }
    g.stroke();
  } else if (!s.pwait) { s.pwait = 1; samplePitch(s).then((r) => { s.f0 = r.f0; s.hop = r.hop; drawStretch(); }); }
  // bar lines through the region: where each bar of the song lands in the sample
  const bars = stBars(t);
  const skew = Math.pow(2, -SPS[ST_SKEW].map(t.params[ST_SKEW]) * 1.6);
  const rev = enumIndex(t.params[ST_REV], 2) === 1;
  const at = (u) => { let x = Math.pow(u, skew); if (rev) x = 1 - x; return a + (b - a) * x; };
  g.fillStyle = 'rgba(255,255,255,.35)';
  const nb = bars >= 1 ? bars : 1;
  for (let k = 1; k < nb; k++) g.fillRect(Math.round(at(k / nb)), hh - 7, 1, 7);
  // handles
  g.fillStyle = hot;
  for (const x of [a, b]) { g.fillRect(Math.round(x) - 1, 0, 2, hh); g.fillRect(Math.round(x) - 5, 0, 10, 8); }
  // where the song is now
  const pos = playPos[cur];
  if (playing && pos >= 0) {
    const span = 16 * bars * SPEEDS[t.speed];
    const x = at((pos % span) / span);
    g.fillStyle = '#fff';
    g.fillRect(Math.round(x), 0, 2, hh);
  }
  // with a step held: where its note reads from
  if (selStep >= 0) {
    const l = t.steps[selStep].locks;
    if (l && l[ST_FROM] !== undefined && l[ST_FROM] >= 0.01) {
      const x = a + (b - a) * ((l[ST_FROM] - 0.01) / 0.99);
      g.fillStyle = cs.getPropertyValue('--lock').trim() || '#3cf';
      g.fillRect(Math.round(x) - 1, 0, 3, hh);
    }
  }
}

// ---- the pitch lane: one bar per step, the held note bends to it (locks on steps without notes)
const laneEl = $('#lane');
function drawLane() {
  const t = T();
  if (t.type !== STRETCH || laneEl.hidden) return;
  const dpr = window.devicePixelRatio || 1;
  const w = laneEl.clientWidth, hh = laneEl.clientHeight;
  if (!w || !hh) return;
  if (laneEl.width !== Math.round(w * dpr) || laneEl.height !== Math.round(hh * dpr)) { laneEl.width = Math.round(w * dpr); laneEl.height = Math.round(hh * dpr); }
  const g = laneEl.getContext('2d');
  g.setTransform(dpr, 0, 0, dpr, 0, 0);
  g.clearRect(0, 0, w, hh);
  const cs = getComputedStyle($('#machine'));
  const led = cs.getPropertyValue('--led').trim() || '#ff4fa0';
  const cell = cs.getPropertyValue('--lane-cell').trim() || 'rgba(255,255,255,.06)';
  const cw = w / 16, mid = hh / 2, rng = mid - 16;
  g.font = '800 10px system-ui'; g.textAlign = 'center';
  // what each step plays: a lane value holds until the next one, a new note starts from its own pitch
  const held = new Float32Array(16).fill(NaN);
  {
    let v = NaN;
    const base = SPS[ST_PITCH].map(t.params[ST_PITCH]);
    for (let k = 0; k < Math.min(t.length, (page + 1) * 16); k++) {
      const s = t.steps[k];
      const l = s.locks && s.locks[ST_PITCH];
      if (l !== undefined && l !== null) v = SPS[ST_PITCH].map(l);
      else if (s.on) v = base;
      if (k >= page * 16) held[k - page * 16] = v;
    }
  }
  for (let c = 0; c < 16; c++) {
    const idx = page * 16 + c;
    const x = c * cw;
    const s = t.steps[idx];
    const out = idx >= t.length;
    g.globalAlpha = out ? 0.2 : 1;
    g.fillStyle = cell;
    g.fillRect(x + 1.5, 0, cw - 3, hh);
    if (c % 4 === 0) { g.fillStyle = 'rgba(255,255,255,.08)'; g.fillRect(x + 1.5, 0, cw - 3, 3); }
    if (playPos[cur] === idx) { g.fillStyle = 'rgba(255,255,255,.22)'; g.fillRect(x + 1.5, 0, cw - 3, hh); }
    // zero line
    g.fillStyle = 'rgba(255,255,255,.25)';
    g.fillRect(x + 3, mid, cw - 6, 1);
    const l = s.locks && s.locks[ST_PITCH];
    if (l !== undefined && l !== null) {
      const st = SPS[ST_PITCH].map(l);
      const y = mid - Math.max(-1, Math.min(1, st / 12)) * rng;
      g.fillStyle = led;
      g.fillRect(x + 5, Math.min(y, mid), cw - 10, Math.max(2, Math.abs(mid - y)));
      g.fillRect(x + 3, y - 2, cw - 6, 4);
      g.fillStyle = '#fff';
      g.fillText(st > 0 ? `+${st}` : String(st), x + cw / 2, st >= 0 ? hh - 6 : 12);
    } else if (!out && !Number.isNaN(held[c])) { // carried over from an earlier step
      const y = mid - Math.max(-1, Math.min(1, held[c] / 12)) * rng;
      g.fillStyle = led; g.globalAlpha = 0.35;
      g.fillRect(x + 3, y - 1.5, cw - 6, 3);
      g.globalAlpha = 1;
    }
    if (s.on) { // a note starts here
      g.fillStyle = '#fff';
      g.beginPath(); g.moveTo(x + 4, 4); g.lineTo(x + 12, 9); g.lineTo(x + 4, 14); g.fill();
    }
    g.fillStyle = 'rgba(255,255,255,.35)';
    g.fillText(String(idx + 1), x + cw / 2, mid - 4);
  }
  g.globalAlpha = 1;
}
let lp = null;
let laneTap = { c: -1, t: 0 };
function laneSet(e, first) {
  const t = T();
  const r = laneEl.getBoundingClientRect();
  const c = Math.floor(((e.clientX - r.left) / r.width) * 16);
  if (c < 0 || c > 15) return;
  const idx = page * 16 + c;
  if (idx >= t.length) return;
  const mid = r.height / 2, rng = mid - 16;
  const st = Math.max(-12, Math.min(12, Math.round(((mid - (e.clientY - r.top)) / rng) * 12)));
  const s = t.steps[idx];
  if (first) {
    const now = performance.now();
    if (laneTap.c === idx && now - laneTap.t < 330) { // double tap clears
      if (s.locks) { delete s.locks[ST_PITCH]; if (!Object.keys(s.locks).length) s.locks = null; }
      syncStep(cur, idx); drawLane(); renderMinimap(); dirty();
      laneTap = { c: -1, t: 0 };
      Tile.hook(`STEP ${idx + 1}`, 'PITCH CLEARED');
      return 'clear';
    }
    laneTap = { c: idx, t: now };
  }
  if (!s.locks) s.locks = {};
  const v = enumValue(st + 24, 49);
  if (s.locks[ST_PITCH] === v) return;
  s.locks[ST_PITCH] = v;
  syncStep(cur, idx);
  drawLane();
  Tile.hook(`STEP ${idx + 1} PITCH`, st > 0 ? `+${st} st` : `${st} st`);
  dirty();
}
laneEl.addEventListener('pointerdown', (e) => {
  if (lp) return;
  pushUndo('Pitch lane');
  try { laneEl.setPointerCapture(e.pointerId); } catch { /* ignore */ }
  lp = { id: e.pointerId };
  if (laneSet(e, true) === 'clear') lp.clear = true;
});
laneEl.addEventListener('pointermove', (e) => { if (lp && e.pointerId === lp.id && !lp.clear) laneSet(e, false); });
const laneUp = (e) => { if (lp && e.pointerId === lp.id) { lp = null; renderGrid(); clipDirty[cur] = 1; } };
laneEl.addEventListener('pointerup', laneUp);
laneEl.addEventListener('pointercancel', laneUp);
$('#laneBtn').addEventListener('click', () => {
  laneView = !laneView;
  renderMachine();
  if (laneView) toast('Pitch lane: drag a step up or down: the voice moves there and stays until the next change. Double-tap clears.', 2800);
});

// ================================================================ CANOPY: pads, chord editing, recording
let padsView = true;
let rec = false;
let recCursor = 0;
const padEls = [];
const padsEl = $('#pads');
for (let k = 0; k < NPADS; k++) {
  const e = h('div', 'pad');
  e.innerHTML = `<span class="pn">${k + 1}</span><b></b><small></small><i></i>`;
  e.dataset.k = String(k);
  padEls.push(e);
  padsEl.append(e);
}
function renderPads() {
  const t = T();
  if (t.type !== CHORD) return;
  padEls.forEach((e, k) => {
    const pd = t.pads[k];
    e.children[1].textContent = padName(pd);
    const n = padNotes(pd);
    e.children[2].textContent = `${n.length} voices · ${noteLabel(n[0])}`;
    e.classList.toggle('sel', k === t.pad);
    e.classList.toggle('j6', pd.j6 >= 0);
  });
}
const padLit = new Float64Array(NPADS);
function lightPad(k) {
  if (k < 0 || k >= NPADS) return;
  padLit[k] = performance.now();
  const e = padEls[k];
  e.classList.remove('hit'); void e.offsetWidth; e.classList.add('hit');
  keyLit = padNotes(T().pads[k]);
  keyLitAt = performance.now();
}
const held = new Map(); // pointerId -> { k, rec }
let livePtr = -1;
function audioNow() { const c = eng.ctx; return c ? c.currentTime - (c.outputLatency || 0) - (c.baseLatency || 0) : 0; }
const stepSec = (t) => 60 / P.bpm / 4 / SPEEDS[t.speed];
padsEl.addEventListener('pointerdown', (e) => {
  const el = e.target.closest('.pad');
  if (!el) return;
  e.preventDefault();
  try { padsEl.setPointerCapture(e.pointerId); } catch { /* ignore */ }
  const t = T();
  const k = +el.dataset.k;
  const prevPad = t.pad;
  t.pad = k;
  const pm = padMsg(t.pads[k]);
  resumeAudio();
  post({ t: 'chordOn', i: cur, notes: pm.n, order: pm.o, vel: 0.88 });
  livePtr = e.pointerId;
  el.classList.add('down');
  lightPad(k);
  held.set(e.pointerId, { k, el, rec: rec ? recDown(k) : null });
  if (navigator.vibrate) navigator.vibrate(8);
  if (prevPad !== k) {
    if (tab === 'chord') refreshTiles();
    renderPads(); renderMachineHead();
  }
});
function padUp(e) {
  const hd = held.get(e.pointerId);
  if (!hd) return;
  held.delete(e.pointerId);
  hd.el.classList.remove('down');
  if (e.pointerId === livePtr) { post({ t: 'chordOff', i: cur }); livePtr = -1; }
  if (hd.rec) recUp(hd.rec);
}
padsEl.addEventListener('pointerup', padUp);
padsEl.addEventListener('pointercancel', padUp);

$('#padsBtn').addEventListener('click', () => { padsView = !padsView; renderMachine(); });
$('#recBtn').addEventListener('click', () => {
  rec = !rec;
  if (rec) {
    pushUndo('Record');
    recCursor = selStep >= 0 ? selStep : 0;
    toast(playing ? '● REC: play pads, they land on the nearest step' : `● REC: step mode, each pad goes on step ${recCursor + 1} and moves on`, 2400);
  }
  renderMachineHead();
});

// recording: live while playing (quantised to the nearest step, held length = gate), step-by-step when stopped
function recDown(k) {
  const t = T();
  if (!playing) {
    const span = CHANGES[enumIndex(t.gen.changes, CHANGES.length)];
    const idx = recCursor % t.length;
    const s = t.steps[idx];
    Object.assign(s, { on: 1, ch: k, vel: 0.85, prob: 1, rat: 1, len: Math.max(0.5, span - 0.15) });
    syncStep(cur, idx);
    recCursor = (idx + span) % t.length;
    page = Math.floor(idx / 16);
    renderGrid(); renderMinimap(); dirty();
    toast(`Step ${idx + 1} ← ${padName(t.pads[k])} · next: ${recCursor + 1}`, 1200);
    return null;
  }
  const pos = playPos[cur];
  if (pos < 0) return null;
  const D = stepSec(t);
  const frac = (audioNow() - posTime[cur]) / D;
  const ahead = Math.round(frac);
  const idx = (((pos + ahead) % t.length) + t.length) % t.length;
  const s = t.steps[idx];
  if (s.frz) return null;
  Object.assign(s, { on: 1, ch: k, vel: 0.85, prob: 1, rat: 1, len: 1, locks: null });
  // a step still to come would re-trigger the chord we are already holding: hand it over after it passed
  const wait = ahead > frac ? (ahead - frac) * D + 0.03 : 0;
  const r = { idx, t0: posTime[cur] + ahead * D, timer: 0, D };
  if (wait > 0) r.timer = setTimeout(() => { r.timer = 0; syncStep(cur, idx); }, wait * 1000);
  else syncStep(cur, idx);
  renderGrid(); renderMinimap(); clipDirty[cur] = 1; dirty();
  return r;
}
function recUp(r) {
  const t = T();
  const s = t.steps[r.idx];
  s.len = Math.max(0.25, Math.min(16, Math.round(((audioNow() - r.t0) / r.D) * 4) / 4));
  if (!r.timer) syncStep(cur, r.idx);
  renderGrid(); dirty();
}

// the CHORD tab: edits the selected pad
function editPad(fn) {
  const t = T();
  fn(t.pads[t.pad]);
  syncChords(cur);
  renderPads(); renderMachineHead(); updateChordInfo();
  if (!padsView) renderGrid();
  dirty();
}
function hearPad() { if (!playing) preview(cur); }
function renderChordTab(panel, add) {
  const t = T();
  panel.className = 'p-chord';
  const pad = () => T().pads[T().pad];
  add(new Tile({
    label: 'ROOT', n: 61, noCycle: true, get: () => enumValue(pad().root - 24, 61),
    set: (v) => editPad((p) => { p.root = 24 + enumIndex(v, 61); }), end: hearPad,
    fmt: (v) => noteLabel(24 + enumIndex(v, 61)),
  }));
  add(new Tile({
    label: 'TYPE', n: POOL.length, noCycle: true,
    get: () => (pad().j6 >= 0 ? 0 : enumValue(pad().type, POOL.length)),
    set: (v) => editPad((p) => { if (p.j6 >= 0) { p.j6 = -1; p.voi = 0; } p.type = enumIndex(v, POOL.length); }), end: hearPad,
    fmt: (v) => (pad().j6 >= 0 ? typeLabel(pad()) : POOL[enumIndex(v, POOL.length)][0]),
  }));
  add(new Tile({
    label: 'INVERSION', n: 4, get: () => enumValue(pad().inv % 4, 4),
    set: (v) => editPad((p) => { p.inv = enumIndex(v, 4); }), end: hearPad,
    fmt: (v) => ['ROOT', '1ST', '2ND', '3RD'][enumIndex(v, 4)],
  }));
  add(new Tile({
    label: 'VOICING', n: VOICINGS.length, get: () => enumValue(pad().voi, VOICINGS.length),
    set: (v) => editPad((p) => { p.voi = enumIndex(v, VOICINGS.length); }), end: hearPad,
    fmt: (v) => (pad().j6 >= 0 ? 'J-6' : VOICINGS[enumIndex(v, VOICINGS.length)].toUpperCase()),
  }));
  add(new Tile({
    label: 'THICKEN', n: THICKEN.length, get: () => enumValue(pad().add, THICKEN.length),
    set: (v) => editPad((p) => { p.add = enumIndex(v, THICKEN.length); }), end: hearPad,
    fmt: (v) => `${THICKEN[enumIndex(v, THICKEN.length)]} · ${padNotes({ ...pad(), add: enumIndex(v, THICKEN.length) }).length}v`,
  }));
  const tb = (label, fn) => { const b = btn(label, fn, 'act'); panel.appendChild(b); return b; };
  tb('<b>📜</b>LIST', openChordList);
  tb('<b>♭</b>KEY −', () => transposePads(-1));
  tb('<b>♯</b>KEY +', () => transposePads(1));
  panel.append(h('div', 'chordinfo', ''));
  updateChordInfo();
  void t;
}
function updateChordInfo() {
  const el = $('#panel .chordinfo');
  if (!el) return;
  const t = T();
  const n = padNotes(t.pads[t.pad]);
  el.textContent = `PAD ${t.pad + 1} · ${padName(t.pads[t.pad])} · ${n.map(noteLabel).join(' ')}`;
}
function transposePads(d) {
  const t = T();
  pushUndo('Transpose');
  for (const p of t.pads) p.root = Math.max(24, Math.min(84, p.root + d));
  t.gen.root = enumValue(((enumIndex(t.gen.root, 12) + d) % 12 + 12) % 12, 12);
  syncChords(cur); renderPads(); renderMachineHead(); refreshTiles(); updateChordInfo(); dirty();
  hearPad();
}
// put a list row's chords on the pads (a progression fills 1-8 and plays in order)
function applyList(t, idx, key) {
  for (const [slot, p] of listPads(idx, key)) t.pads[slot] = p;
  t.pad = 0;
  if (idx < PROGRESSIONS.length) { t.gen.pads = enumValue(6, 11); t.gen.order = enumValue(0, 4); } else { t.gen.pads = enumValue(2, 11); }
}
function openChordList() {
  const t = T();
  let key = enumIndex(t.gen.root, 12);
  let style = 0;
  openSheet((sheet) => {
    sheet.className = 'th-canopy';
    header(sheet, 'CHORD LIST · J-6 SETS & PROGRESSIONS');
    const keys = h('div', 'chips');
    const styles = h('div', 'chips');
    const list = h('div', 'clist');
    const draw = () => {
      keys.innerHTML = '';
      PC.forEach((n, k) => keys.append(btn(n, () => { key = k; draw(); }, k === key ? 'on' : '')));
      styles.innerHTML = '';
      LIST_STYLES.forEach((n, k) => styles.append(btn(n, () => { style = k; draw(); list.scrollTop = 0; }, k === style ? 'on' : '')));
      list.innerHTML = '';
      for (let i = 0; i < LIST_TOTAL; i++) {
        const r = listRow(i, key);
        if (r.style !== style) continue;
        const b = btn(`<b>${escapeHTML(r.name)}</b><small>${escapeHTML(r.chords)}</small>`, () => {
          pushUndo('Load chords');
          applyList(T(), i, key);
          T().gen.root = enumValue(key, 12);
          genChordSteps(T());
          syncTrack(cur);
          closeSheet();
          renderMachine();
          clipDirty[cur] = 1;
          dirty();
          toast(`${r.name}: on the pads${i < PROGRESSIONS.length ? ' 1-8, programmed in order' : ''}`, 2000);
          hearPad();
        }, 'crow');
        list.append(b);
      }
    };
    draw();
    sheet.append(keys, styles, list);
  });
}

// the CANOPY screen: a keyboard whose keys light up with the chord being played
let keyLit = [];
let keyLitAt = 0;
function drawKeys(now) {
  const cv = $('#scope');
  const dpr = window.devicePixelRatio || 1;
  const w = cv.clientWidth, hh = cv.clientHeight;
  if (!w || !hh) return;
  if (cv.width !== Math.round(w * dpr) || cv.height !== Math.round(hh * dpr)) { cv.width = Math.round(w * dpr); cv.height = Math.round(hh * dpr); }
  const g = cv.getContext('2d');
  g.setTransform(dpr, 0, 0, dpr, 0, 0);
  g.clearRect(0, 0, w, hh);
  const t = T();
  const notes = now - keyLitAt < 900 && keyLit.length ? keyLit : padNotes(t.pads[t.pad]);
  const glow = Math.max(0.35, 1 - (now - keyLitAt) / 900);
  let lo = Math.floor(Math.min(...notes) / 12) * 12, hi = lo + 36;
  if (Math.max(...notes) >= hi) hi = Math.ceil((Math.max(...notes) + 1) / 12) * 12;
  const whites = [];
  for (let m = lo; m < hi; m++) if (![1, 3, 6, 8, 10].includes(m % 12)) whites.push(m);
  const kw = w / whites.length;
  whites.forEach((m, i) => {
    const on = notes.includes(m);
    g.fillStyle = on ? `rgba(255, 196, 60, ${glow})` : 'rgba(190, 255, 230, .13)';
    g.fillRect(i * kw + 0.5, 2, kw - 1, hh - 4);
  });
  for (let m = lo; m < hi; m++) {
    if (![1, 3, 6, 8, 10].includes(m % 12)) continue;
    const i = whites.filter((x) => x < m).length;
    const on = notes.includes(m);
    g.fillStyle = on ? `rgba(255, 150, 40, ${glow})` : '#08221f';
    g.fillRect(i * kw - kw * 0.3, 2, kw * 0.6, hh * 0.58);
  }
}

// ================================================================ MIXER
function renderMix() {
  const root = $('#mixBody');
  root.innerHTML = '';
  const strips = h('div', 'strips');
  P.tracks.forEach((t, i) => {
    const s = h('div', `strip${t.used ? '' : ' unused'}`);
    s.style.setProperty('--c', t.color);
    const nm = h('div', 'nm', t.used ? `${i + 1}` : '–');
    const sub = h('div', 'sub', t.used ? t.cat : '');
    if (!t.used) { s.append(nm, sub); strips.append(s); return; }
    nm.addEventListener('click', () => openMachine(i));
    const pan = new Tile({
      label: 'PAN', get: () => t.params[P_PAN], def: 0.5,
      set: (v) => { t.params[P_PAN] = v; syncParam(i, P_PAN); dirty(); },
      fmt: (v) => PARAMS[t.type][P_PAN].fmt(v), range: 200,
    });
    const vol = new Tile({
      label: 'VOL', get: () => t.params[P_VOL], def: PARAMS[t.type][P_VOL].def,
      set: (v) => { t.params[P_VOL] = v; syncParam(i, P_VOL); dirty(); },
      fmt: (v) => { const g = v * v * 2; return g < 0.0001 ? '-∞' : (20 * Math.log10(g)).toFixed(0); }, range: 220,
      cls: 'vfader',
    });
    const mb = btn('M', () => { t.mute = !t.mute; syncMutes(); renderMix(); dirty(); }, t.mute ? 'mon' : '');
    const sb = btn('S', () => { t.solo = !t.solo; syncMutes(); renderMix(); dirty(); }, t.solo ? 'son' : '');
    if (effMute(i)) s.classList.add('off');
    s.append(nm, sub, pan.el, vol.el, mb, sb);
    strips.append(s);
  });
  const m = h('div', 'master');
  const M = P.master;
  const mt = (label, key, fmt, n) => {
    const tl = new Tile({
      label, n, get: () => (n ? enumValue(M[key], n) : M[key]), def: n ? enumValue(MASTER_DEFAULTS[key], n) : MASTER_DEFAULTS[key],
      set: (v) => { M[key] = n ? enumIndex(v, n) : v; syncTransport(); dirty(); }, fmt,
    });
    m.append(tl.el);
  };
  const pc = (v) => `${Math.round(v * 100)}`;
  mt('VOLUME', 'vol', pc);
  mt('DRIVE', 'drive', pc);
  m.append(new Tile({
    label: 'SWING', get: () => P.swing, def: 0,
    set: (v) => { P.swing = v; syncTransport(); dirty(); },
    fmt: (v) => `${Math.round(50 + v * 25)}%`, range: 400,
  }).el);
  mt('DLY TIME', 'dTime', (v) => DELAY_LABELS[enumIndex(v, DELAY_LABELS.length)], DELAY_LABELS.length);
  mt('DLY FDBK', 'dFb', pc);
  mt('DLY TONE', 'dTone', pc);
  mt('REV SIZE', 'rSize', pc);
  mt('REV TONE', 'rTone', pc);
  root.append(strips, h('div', 'mlabel', 'MASTER · per-track DELAY / REVERB sends are on each machine'), m);
}
$('#mixBack').addEventListener('click', () => showView('home'));

// ================================================================ render
function renderMachine() {
  const t = T();
  if (typeof tab === 'number' && tab >= PAGES[t.type].length) tab = 0;
  if ((tab === 'chops' && t.type !== BREAK) || (tab === 'chord' && t.type !== CHORD) || (tab === 'smp' && t.type !== STRETCH)) tab = 0;
  if (tab === 'gen' && t.type === STRETCH) tab = 0;
  if (selStep >= t.length) selStep = -1;
  if (tab === 'step' && selStep < 0) tab = 0;
  const pages = Math.ceil(t.length / 16);
  if (page >= pages) page = pages - 1;
  renderMachineHead();
  renderGrid();
  renderTabs();
  renderPanel();
  renderMinimap();
}
function renderAll() {
  bpmTile.refresh();
  renderClips();
  if (view === 'machine') renderMachine();
  else if (view === 'mix') renderMix();
}

// ---------------------------------------------------------------- frame loop
let lastMini = 0;
let lastWave = 0;
let scopeBuf = null;
function drawScope() {
  const cv = $('#scope');
  const dpr = window.devicePixelRatio || 1;
  const w = cv.clientWidth, hh = cv.clientHeight;
  if (!w || !hh) return;
  if (cv.width !== Math.round(w * dpr) || cv.height !== Math.round(hh * dpr)) { cv.width = Math.round(w * dpr); cv.height = Math.round(hh * dpr); }
  const g = cv.getContext('2d');
  g.setTransform(dpr, 0, 0, dpr, 0, 0);
  g.clearRect(0, 0, w, hh);
  const ink = getComputedStyle(cv).color;
  g.strokeStyle = ink;
  g.globalAlpha = 0.25;
  g.lineWidth = 1;
  g.beginPath(); g.moveTo(0, hh / 2); g.lineTo(w, hh / 2); g.stroke();
  g.globalAlpha = 1;
  if (!eng.an) return;
  if (!scopeBuf) scopeBuf = new Float32Array(eng.an.fftSize);
  eng.an.getFloatTimeDomainData(scopeBuf);
  // trigger on a rising zero crossing so the trace stands still
  let s0 = 0;
  for (let i = 1; i < scopeBuf.length / 2; i++) if (scopeBuf[i - 1] < 0 && scopeBuf[i] >= 0) { s0 = i; break; }
  const n = scopeBuf.length / 2;
  g.lineWidth = 1.5;
  g.beginPath();
  for (let i = 0; i < n; i++) {
    const x = (i / (n - 1)) * w;
    const y = hh / 2 - Math.max(-1, Math.min(1, scopeBuf[s0 + i] * 1.6)) * (hh / 2 - 2);
    if (i) g.lineTo(x, y); else g.moveTo(x, y);
  }
  g.stroke();
}

function frame(now) {
  if (events.length && eng.ctx) {
    const at = eng.ctx.currentTime - (eng.ctx.outputLatency || 0) - (eng.ctx.baseLatency || 0);
    let k = 0;
    let curChanged = false;
    while (k < events.length && events[k + 2] <= at) {
      const ti = events[k], st = events[k + 1];
      const pos = st >= 0 ? st : -1 - st;
      playPos[ti] = pos;
      posTime[ti] = events[k + 2];
      if (st >= 0) {
        flashAt[ti] = now;
        if (ti === cur && view === 'machine' && P.tracks[ti].type === CHORD) lightPad(P.tracks[ti].steps[pos].ch);
      }
      if (ti === cur) curChanged = true;
      k += 3;
    }
    if (k) events.splice(0, k);
    if (events.length > 3000) events.splice(0, events.length - 300);
    if (curChanged && view === 'machine') {
      const pos = playPos[cur];
      if (follow && playing && pos >= 0 && Math.floor(pos / 16) !== page && !gp && selStep < 0) {
        page = Math.floor(pos / 16);
        renderGrid();
      }
      updatePlayhead(false);
      if (now - lastMini > 60) { renderMinimap(); lastMini = now; }
    }
  }
  if (view === 'home') {
    for (let i = 0; i < NTRACKS; i++) {
      const c = clipEls[i];
      if (clipDirty[i] || c.ph !== playPos[i]) { clipDirty[i] = 0; drawClip(i); }
      const a = flashAt[i] ? Math.max(0, 1 - (now - flashAt[i]) / 180) : 0;
      const o = a > 0 && P.tracks[i].used && !effMute(i) ? (a * 0.5).toFixed(2) : '0';
      if (c.fl._o !== o) { c.fl.style.opacity = o; c.fl._o = o; }
      if (a === 0) flashAt[i] = 0;
    }
  } else if (view === 'machine') {
    if (T().type === CHORD) drawKeys(now); else drawScope();
    if (T().type === STRETCH && playing && now - lastWave > 40) {
      lastWave = now;
      if (tab === 'smp') drawStretch();
      if (laneView) drawLane();
    }
  } else if (view === 'mix') {
    const bar = $('#meter i');
    if (bar) bar.style.width = `${Math.min(100, meterPeak * 100)}%`;
    meterPeak *= 0.96;
  }
  requestAnimationFrame(frame);
}

// keyboard (desktop testing)
window.addEventListener('keydown', (e) => {
  if (e.target.tagName === 'INPUT') return;
  if (e.code === 'Space') { e.preventDefault(); setPlaying(!playing); }
});
window.addEventListener('resize', () => { clipDirty.fill(1); if (view === 'machine') renderMinimap(); });

// ---------------------------------------------------------------- boot
showView('home');
requestAnimationFrame(frame);
initAudio();
if (!localStorage.getItem('fizzbox.seenhelp.v2')) {
  try { localStorage.setItem('fizzbox.seenhelp.v2', '1'); } catch { /* ignore */ }
  setTimeout(openHelp, 300);
}
window.__fizz = { get P() { return P; }, get cur() { return cur; }, get view() { return view; }, eng, renderAll };
