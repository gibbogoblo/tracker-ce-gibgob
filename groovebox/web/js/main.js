// FizzBox: views (home clips + punch FX, machine pages, mixer), state handling and engine bridge.
import {
  DRUM, FM, NTRACKS, MAXSTEPS, PARAMS, PAGES, SPEEDS, SPEED_LABELS, DELAY_LABELS, MASTER_DEFAULTS,
  P_VOL, P_PAN, enumIndex, enumValue,
} from './params.js';
import { FACTORY, DRUM_CATS, FM_CATS, DRUM_CAT_LABEL, FM_CAT_LABEL, presetsFor } from './presets.js';
import {
  GEN_DEFS, SCALES, NOTE_NAMES, genDrumRhythm, genFM, euclid, mutate, diceSound, refreshNotes, degToNote, noteName,
  scaleOf, defaultMask, pick,
} from './gen.js';
import {
  newProject, newStep, newTrack, applyCatGen, cleanTrack, trackMsg, stepMsg, STARTER,
  loadAutosave, saveAutosave, listProjects, saveProjectAs, loadProject, deleteProject, loadUserPresets, saveUserPresets,
} from './state.js';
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
];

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
const syncTrack = (i) => post({ t: 'track', i, track: trackMsg(P.tracks[i], effMute(i)) });
const syncStep = (i, s) => post({ t: 'step', i, s, step: stepMsg(P.tracks[i].steps[s]) });
const syncParam = (i, p) => post({ t: 'param', i, p, v: P.tracks[i].params[p] });
const syncMeta = (i) => {
  const t = P.tracks[i];
  post({ t: 'meta', i, length: t.length, speed: t.speed, mute: effMute(i), choke: t.choke });
};
const syncMutes = () => post({ t: 'mutes', mutes: P.tracks.map((_, i) => effMute(i)) });
const syncTransport = () => post({ t: 'transport', bpm: P.bpm, swing: P.swing, master: P.master });
function sendProject() {
  post({ t: 'project', bpm: P.bpm, swing: P.swing, master: P.master, tracks: P.tracks.map((t, i) => trackMsg(t, effMute(i))) });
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
  if (mutate(t)) {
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
  const note = st ? st.note : degToNote(t.gen, 0);
  post({ t: 'preview', i, note, vel: st ? Math.max(0.5, st.vel) : 0.9, locks: st ? st.locks : null });
  flashAt[i] = performance.now();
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
    sheet.append(wrap, h('div', 'hint', 'Pick a sound type: you get a random sound of that kind and a fresh pattern. Browse more sounds with ‹ › on the machine.'));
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
  if (type === FM) {
    applyCatGen(t);
    // play in the same key as the other synths
    const other = P.tracks.find((x, k) => k !== i && x.used && x.type === FM);
    if (other) { t.gen.root = other.gen.root; t.gen.scale = other.gen.scale; }
  }
  if (keepPattern && old.used) {
    t.steps = old.steps; t.length = old.length; t.speed = old.speed;
    t.mute = old.mute; t.solo = old.solo;
    if (type === DRUM) t.choke = old.choke;
    refreshNotes(t);
  } else if (type === DRUM) genDrumRhythm(t);
  else genFM(t, 'all');
  if (type === DRUM && (cat === 'HAT' || cat === 'OHAT')) {
    // open and closed hats cut each other off
    const partner = P.tracks.find((x, k) => k !== i && x.used && x.type === DRUM && (x.cat === 'HAT' || x.cat === 'OHAT') && x.cat !== cat);
    if (partner) { if (!partner.choke) { partner.choke = 1; syncMeta(P.tracks.indexOf(partner)); } t.choke = partner.choke; }
  }
  P.tracks[i] = t;
  syncTrack(i);
  syncMutes();
  dirty();
  tab = 0;
  page = 0;
  openMachine(i);
  if (!playing) preview(i);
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
  root.classList.remove('th-drum', 'th-fm');
  root.classList.add(m.theme);
  root.style.setProperty('--tc', t.color);
  $('#mBrand').textContent = m.brand;
  $('#mModel').textContent = m.model;
  $('#mTrack').textContent = String(cur + 1);
  $('#scrCat').textContent = `${m.label[t.cat] || t.cat} · ${t.type === FM ? keyName(t) : `${t.length} STEPS`}`;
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
  const isFM = t.type === FM;
  const top = scaleOf(t.gen).length * (enumIndex(t.gen.range, 3) + 1);
  grid.classList.toggle('fm', isFM);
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
    cl.toggle('slide', isFM && s.on && !!s.slide);
    cl.toggle('sel', idx === selStep);
    ce.el.style.setProperty('--v', String(0.3 + 0.7 * s.vel));
    ce.nt.textContent = isFM && s.on ? noteName(s.note) : '';
    ce.rt.textContent = s.on ? (s.rat > 1 ? `×${s.rat}` : '') + (s.prob < 1 ? ` ${Math.round(s.prob * 100)}%` : '') : '';
    ce.ix.textContent = String(idx + 1);
    if (isFM && s.on) {
      const y = 1 - Math.max(0, Math.min(1, s.deg / Math.max(1, top)));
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
    if (on && t.type === FM) s.note = degToNote(t.gen, s.deg);
    syncStep(cur, idx);
  }
  renderGrid();
  dirty();
}
function tapStep(idx) {
  const t = T();
  const s = t.steps[idx];
  if (freezeMode) s.frz = s.frz ? 0 : 1;
  else {
    s.on = s.on ? 0 : 1;
    if (s.on) {
      if (t.type === FM) s.note = degToNote(t.gen, s.deg);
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
  if (!s.on && !freezeMode) { s.on = 1; if (t.type === FM) s.note = degToNote(t.gen, s.deg); syncStep(cur, idx); }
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
  PAGES[t.type].forEach((pg, i) => add(pg.name, i));
  add('GEN', 'gen', 'gen');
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
    end: () => { if (!playing && selStep < 0 && t.type === DRUM) preview(cur); },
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
      dirty();
    },
    begin: () => { if (live) pushUndo('Euclid'); },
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
    panel.className = pg.cols === 5 ? 'p-lfo' : 'p-sound';
    for (const k of pg.idx) add(paramTile(k, pg.cols !== 5));
  } else if (tab === 'gen') {
    panel.className = 'p-gen';
    if (t.type === DRUM) {
      ab('<b>🎲</b>BEAT', () => rollTrack(cur), 'hot');
      ab('<b>🔊</b>SOUND', () => rollSound(cur));
      ab('<b>◎</b>EUCLID', () => { pushUndo('Euclid'); euclid(t); afterGen(); toast('Euclid: drag E.HITS / E.ROT'); });
      ab('<b>🧬</b>MUTATE', () => { pushUndo('Mutate'); const m = t.gen.mutate; t.gen.mutate = Math.max(m, 0.6); mutate(t); t.gen.mutate = m; afterGen(); });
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
  pushUndo(t.type === DRUM ? 'Roll beat' : 'Roll melody');
  cur = prev;
  if (t.type === DRUM) genDrumRhythm(t); else genFM(t, 'all');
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
    } else {
      t.gen.root = root;
      t.gen.scale = scale;
      genFM(t, 'all');
    }
  });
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
}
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
<p><b>MIX:</b> levels, pans, mute/solo, swing and the master delay, reverb and drive.</p>`;
    sheet.append(d);
  });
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
      if (st >= 0) flashAt[ti] = now;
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
    drawScope();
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
