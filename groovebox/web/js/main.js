// FizzBox: UI, state handling and engine bridge.
import {
  DRUM, FM, NTRACKS, MAXSTEPS, PARAMS, PAGES, SPEEDS, SPEED_LABELS, DELAY_LABELS, MASTER_DEFAULTS,
  P_VOL, P_PAN, clamp01, enumIndex, enumValue,
} from './params.js';
import { FACTORY, DRUM_CATS, FM_CATS, DRUM_CAT_LABEL, FM_CAT_LABEL, presetsFor } from './presets.js';
import {
  GEN_DEFS, SCALES, genDrumRhythm, genFM, euclid, mutate, diceSound, refreshNotes, degToNote, noteName,
  scaleOf, defaultMask, pick, chance,
} from './gen.js';
import {
  newProject, newStep, newTrack, applyCatGen, cleanProject, cleanTrack, trackMsg, stepMsg,
  loadAutosave, saveAutosave, listProjects, saveProjectAs, loadProject, deleteProject, loadUserPresets, saveUserPresets,
} from './state.js';
import { Tile } from './tile.js';

const $ = (s) => document.querySelector(s);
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

// ---------------------------------------------------------------- state
let P = loadAutosave() || newProject(true);
let userPresets = loadUserPresets();
let cur = 0;
let page = 0;
let tab = 0; // 0..2 sound pages | 'gen' | 'track' | 'step'
let selStep = -1;
let freezeMode = false;
let follow = true;
let muteMode = false;
let view = 'seq';
let playing = false;
let clip = null;
const undoStack = [];
const playPos = new Int16Array(NTRACKS).fill(-1);
const flashAt = new Float64Array(NTRACKS);
const T = () => P.tracks[cur];
const params = () => PARAMS[T().type];

// ---------------------------------------------------------------- engine
const eng = { ctx: null, node: null, ready: false, latency: 0 };
const events = [];

async function initAudio() {
  try {
    const ctx = new AudioContext({ latencyHint: 'interactive' });
    eng.ctx = ctx;
    await ctx.audioWorklet.addModule('js/dsp-worklet.js');
    const node = new AudioWorkletNode(ctx, 'groove', { numberOfInputs: 0, numberOfOutputs: 1, outputChannelCount: [2] });
    node.connect(ctx.destination);
    node.port.onmessage = (e) => onEngine(e.data);
    eng.node = node;
    eng.ready = true;
    sendProject();
    if (playing) post({ t: 'play' });
  } catch (err) {
    console.error(err);
    toast('Audio failed to start: ' + err.message, 5000);
  }
}
function post(m) { if (eng.ready) eng.node.port.postMessage(m); }
function resumeAudio() {
  if (eng.ctx && eng.ctx.state !== 'running') eng.ctx.resume().catch(() => {});
}
document.addEventListener('pointerdown', resumeAudio, true);

const anySolo = () => P.tracks.some((t) => t.solo);
const effMute = (i) => P.tracks[i].mute || (anySolo() && !P.tracks[i].solo);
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

function onEngine(m) {
  if (m.t === 'ev') {
    for (let k = 0; k < m.tr.length; k++) events.push(m.tr[k], m.st[k], m.tm[k]);
    for (const ti of m.wr) evolve(ti);
  } else if (m.t === 'peak') {
    meterPeak = Math.max(meterPeak * 0.6, m.v);
  }
}
let meterPeak = 0;

function evolve(ti) {
  const t = P.tracks[ti];
  if (t.gen.mutate < 0.01) return;
  if (mutate(t)) {
    syncTrack(ti);
    if (ti === cur) { renderGrid(); renderMinimap(); }
    dirty();
  }
}

function setPlaying(on) {
  playing = on;
  $('#play').classList.toggle('on', on);
  $('#play').textContent = on ? '■' : '▶';
  if (on) { resumeAudio(); post({ t: 'play' }); }
  else { post({ t: 'stop' }); events.length = 0; playPos.fill(-1); updatePlayhead(); }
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
    saveAutosave(P);
    if (!playing && eng.ctx) eng.ctx.suspend().catch(() => {});
  } else resumeAudio();
});
window.addEventListener('pagehide', () => saveAutosave(P));
// called by the Android shell
window.fizzPause = () => {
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
  $('#undo').disabled = false;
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
  }
  if (u.cur !== cur) selectTrack(u.cur); else { selStep = -1; renderAll(); }
  $('#undo').disabled = undoStack.length === 0;
  toast(`Undid: ${u.label}`);
  dirty();
}

// ---------------------------------------------------------------- toast
let toastTimer = 0;
function toast(msg, ms = 1500) {
  const el = $('#toast');
  el.textContent = msg;
  el.classList.add('show');
  clearTimeout(toastTimer);
  toastTimer = setTimeout(() => el.classList.remove('show'), ms);
}

// ---------------------------------------------------------------- top bar
const bpmTile = new Tile({
  label: 'BPM',
  get: () => (P.bpm - 40) / 260,
  set: (v) => { P.bpm = Math.round(40 + v * 260); syncTransport(); dirty(); },
  fmt: () => String(P.bpm),
  range: 1040,
  reset: () => { P.bpm = 120; syncTransport(); dirty(); },
}, $('#bpm'));
const swingTile = new Tile({
  label: 'SWING',
  get: () => P.swing,
  set: (v) => { P.swing = v; syncTransport(); dirty(); },
  fmt: (v) => `${Math.round(50 + v * 25)}%`,
  range: 400,
  def: 0,
}, $('#swing'));

$('#play').addEventListener('pointerdown', (e) => { e.preventDefault(); setPlaying(!playing); });
$('#undo').addEventListener('click', undo);
$('#undo').disabled = true;
$('#dice').addEventListener('click', () => rollTrack(cur));
$('#groove').addEventListener('click', newGroove);
$('#menu').addEventListener('click', openMenu);
$('#muteMode').addEventListener('click', () => {
  muteMode = !muteMode;
  $('#muteMode').classList.toggle('on', muteMode);
  $('#pads').classList.toggle('mutemode', muteMode);
  if (muteMode) toast('Tap tracks to mute / unmute');
});
document.querySelectorAll('#views .btn').forEach((b) => b.addEventListener('click', () => setView(b.dataset.v)));
function setView(v) {
  view = v;
  document.querySelectorAll('#views .btn').forEach((b) => b.classList.toggle('on', b.dataset.v === v));
  $('#seq').hidden = v !== 'seq';
  $('#mix').hidden = v !== 'mix';
  if (v === 'mix') renderMix(); else renderAll();
}

// ---------------------------------------------------------------- track pads
const padEls = [];
const padFl = [];
for (let i = 0; i < NTRACKS; i++) {
  const p = h('div', 'pad');
  p.innerHTML = `<div class="fl"></div><span class="num">${i + 1}</span><span class="nm"></span><span class="ps"></span>`;
  padFl.push(p.firstChild);
  let timer = 0, long = false;
  p.addEventListener('pointerdown', () => {
    long = false;
    clearTimeout(timer);
    timer = setTimeout(() => {
      long = true;
      if (!muteMode) { selectTrack(i); tab = 'track'; renderAll(); toast(`Track ${i + 1} settings`); }
    }, 450);
  });
  p.addEventListener('pointerup', () => {
    clearTimeout(timer);
    if (long) return;
    if (muteMode) { toggleMute(i); return; }
    if (i === cur) preview(i); else selectTrack(i);
  });
  p.addEventListener('pointercancel', () => clearTimeout(timer));
  p.addEventListener('pointerleave', () => clearTimeout(timer));
  padEls.push(p);
  $('#pads').appendChild(p);
}
const shortName = (t) => (t.cat === 'CYMBAL' ? 'CYMB' : t.cat);
function renderPads() {
  P.tracks.forEach((t, i) => {
    const p = padEls[i];
    p.style.setProperty('--c', t.color);
    p.querySelector('.nm').textContent = shortName(t);
    p.querySelector('.ps').textContent = t.preset;
    p.classList.toggle('sel', i === cur);
    p.classList.toggle('muted', effMute(i));
    p.classList.toggle('solo', t.solo);
    p.classList.toggle('empty', !t.steps.some((s, k) => k < t.length && s.on));
  });
}
function toggleMute(i) {
  P.tracks[i].mute = !P.tracks[i].mute;
  syncMutes();
  renderPads();
  if (view === 'mix') renderMix();
  dirty();
}
function selectTrack(i) {
  cur = i;
  selStep = -1;
  if (tab === 'step') tab = 0;
  const t = T();
  page = playing && follow && playPos[i] >= 0 ? Math.floor(playPos[i] / 16) : Math.min(page, Math.ceil(t.length / 16) - 1);
  renderAll();
}

// ---------------------------------------------------------------- grid
const cells = [];
for (let c = 0; c < 16; c++) {
  const e = h('div', 'cell');
  e.innerHTML = '<div class="fill"></div><div class="pb"></div><span class="nt"></span><i class="lk"></i><span class="rt"></span><span class="sl">⌒</span><span class="ix"></span>';
  e.dataset.c = c;
  cells.push({
    el: e, fill: e.children[0], pb: e.children[1], nt: e.children[2], rt: e.children[4], ix: e.children[6],
  });
  $('#grid').appendChild(e);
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
    cl.toggle('q', c % 4 !== 0 && Math.floor(c / 4) % 2 === 1);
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
      ce.pb.style.top = `${12 + y * 70}%`;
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

// grid gestures: tap toggles, drag paints, long-press selects a step for p-locks
const grid = $('#grid');
let gp = null;
function cellAt(x) {
  const r = grid.getBoundingClientRect();
  const c = Math.floor(((x - r.left) / r.width) * 16);
  return c < 0 || c > 15 ? -1 : c;
}
grid.addEventListener('pointerdown', (e) => {
  if (gp) return;
  const c = cellAt(e.clientX);
  if (c < 0) return;
  const idx = page * 16 + c;
  if (idx >= T().length) { toast('Beyond track length — change LENGTH in TRACK'); return; }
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
  const c = cellAt(e.clientX);
  if (c < 0 || c === gp.c && gp.paint === null) return;
  if (gp.paint === null) {
    // start painting with the state opposite to the first cell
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
  renderPads();
  renderMinimap();
}
grid.addEventListener('pointerup', endGrid);
grid.addEventListener('pointercancel', endGrid);

function applyPaint(idx, on) {
  const s = T().steps[idx];
  if (freezeMode) s.frz = on ? 1 : 0;
  else {
    s.on = on ? 1 : 0;
    if (on && T().type === FM && !s.frz) s.note = degToNote(T().gen, s.deg);
    syncStep(cur, idx);
  }
  renderGrid();
  dirty();
}
function tapStep(idx) {
  const t = T();
  const s = t.steps[idx];
  if (freezeMode) {
    s.frz = s.frz ? 0 : 1;
  } else {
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
  if (selStep === idx) { selStep = -1; if (tab === 'step') tab = 0; renderAll(); return; }
  const s = t.steps[idx];
  if (!s.on && !freezeMode) { s.on = 1; syncStep(cur, idx); }
  selStep = idx;
  if (typeof tab !== 'number') tab = 'step';
  if (navigator.vibrate) navigator.vibrate(12);
  renderAll();
  toast(`Step ${idx + 1}: drag any sound control to lock it here`);
}

$('#freeze').addEventListener('click', () => {
  freezeMode = !freezeMode;
  $('#freeze').classList.toggle('on', freezeMode);
  $('#seq').classList.toggle('freezemode', freezeMode);
  toast(freezeMode ? 'Tap steps to freeze: dice & evolve leave frozen steps alone' : 'Freeze mode off');
});
$('#follow').addEventListener('click', () => {
  follow = !follow;
  $('#follow').classList.toggle('on', follow);
});

// ---------------------------------------------------------------- minimap (pages)
const mm = $('#minimap');
const mmx = mm.getContext('2d');
function renderMinimap() {
  const dpr = window.devicePixelRatio || 1;
  const w = mm.clientWidth, hh = mm.clientHeight;
  if (!w || !hh) return;
  if (mm.width !== Math.round(w * dpr) || mm.height !== Math.round(hh * dpr)) {
    mm.width = Math.round(w * dpr); mm.height = Math.round(hh * dpr);
  }
  const g = mmx;
  g.setTransform(dpr, 0, 0, dpr, 0, 0);
  g.clearRect(0, 0, w, hh);
  const t = T();
  const pages = Math.ceil(t.length / 16);
  const sw = w / 8;
  const color = t.color;
  for (let pg = 0; pg < 8; pg++) {
    const x0 = pg * sw;
    const active = pg < pages;
    g.fillStyle = pg === page ? '#3a3f4d' : active ? '#1f222b' : '#121318';
    g.fillRect(x0 + 1, 0, sw - 2, hh);
    if (!active) continue;
    const cw = (sw - 6) / 16;
    for (let c = 0; c < 16; c++) {
      const i = pg * 16 + c;
      if (i >= t.length) break;
      const s = t.steps[i];
      const ph = playPos[cur] === i;
      if (s.on || ph) {
        g.fillStyle = ph ? '#ffffff' : color;
        const bh = ph ? hh - 6 : (hh - 8) * (0.35 + 0.65 * s.vel);
        g.fillRect(x0 + 3 + c * cw, hh - 3 - bh, Math.max(1, cw - 1), bh);
      }
    }
    g.fillStyle = pg === page ? '#fff' : '#8a90a0';
    g.font = '700 9px system-ui';
    g.fillText(String(pg + 1), x0 + 4, 10);
  }
}
mm.addEventListener('pointerdown', (e) => {
  const r = mm.getBoundingClientRect();
  const pg = Math.floor(((e.clientX - r.left) / r.width) * 8);
  const pages = Math.ceil(T().length / 16);
  if (pg >= pages) { toast(`Track is ${T().length} steps — raise LENGTH in TRACK`); return; }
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
  add('🎲 GEN', 'gen', 'gen');
  add('TRACK', 'track');
  tabs.appendChild(h('div', 'spacer'));
  const pb = h('button', '');
  pb.id = 'presetBtn';
  pb.innerHTML = `<small>${t.type === FM ? 'FM' : 'DRUM'} · ${t.cat}</small> ${escapeHTML(t.preset)} ▾`;
  pb.addEventListener('click', openBrowser);
  tabs.appendChild(pb);
}
const escapeHTML = (s) => s.replace(/[&<>"']/g, (c) => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;' }[c]));

// ---------------------------------------------------------------- panel
let tiles = [];
function refreshTiles() { tiles.forEach((x) => x.refresh()); }

function paramTile(k) {
  const t = T();
  const def = params()[k];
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
        if (view === 'mix' && (k === P_VOL || k === P_PAN)) renderMix();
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
    die: {
      get: () => t.mask.includes(k),
      toggle: () => {
        const i = t.mask.indexOf(k);
        if (i >= 0) t.mask.splice(i, 1); else t.mask.push(k);
        toast(i >= 0 ? `${def.label}: not spiced` : `${def.label}: SPICE will randomize it per step`);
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
      if (live) { euclid(t); syncTrack(cur); renderGrid(); renderMinimap(); }
      if (notes) { refreshNotes(t); syncTrack(cur); renderGrid(); }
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

function renderPanel() {
  const panel = $('#panel');
  panel.innerHTML = '';
  panel.className = '';
  tiles = [];
  const t = T();
  document.documentElement.style.setProperty('--tc', t.color);
  if (typeof tab === 'number') {
    panel.className = 'tiles';
    for (const k of PAGES[t.type][tab].idx) {
      const tl = paramTile(k);
      tiles.push(tl);
      panel.appendChild(tl.el);
    }
  } else if (tab === 'gen') {
    panel.className = 'gen';
    const b = h('div', 'genbtns');
    const gb = (icon, label, fn) => {
      const x = btn(`<b>${icon}</b>${label}`, fn);
      b.appendChild(x);
    };
    if (t.type === DRUM) {
      gb('🎲', 'BEAT', () => rollTrack(cur));
      gb('🔊', 'SOUND', () => rollSound(cur));
      gb('◎', 'EUCLID', () => { pushUndo('Euclid'); euclid(t); afterGen(); toast('Euclid: drag E.HITS / E.ROT'); });
      gb('🧬', 'EVOLVE 1×', () => { pushUndo('Evolve'); const m = t.gen.mutate; t.gen.mutate = Math.max(m, 0.6); mutate(t); t.gen.mutate = m; afterGen(); });
    } else {
      gb('🎲', 'ALL', () => rollTrack(cur));
      gb('🎵', 'NOTES', () => { pushUndo('Roll notes'); genFM(t, 'notes'); afterGen(); });
      gb('🥁', 'RHYTHM', () => { pushUndo('Roll rhythm'); genFM(t, 'rhythm'); afterGen(); });
      gb('🔊', 'SOUND', () => rollSound(cur));
    }
    panel.appendChild(b);
    const g = h('div', 'gentiles');
    for (const d of GEN_DEFS[t.type]) {
      const tl = genTile(d);
      tiles.push(tl);
      g.appendChild(tl.el);
    }
    panel.appendChild(g);
  } else if (tab === 'track') {
    panel.className = 'tiles';
    const add = (tl) => { tiles.push(tl); panel.appendChild(tl.el); };
    add(new Tile({
      label: 'LENGTH', n: MAXSTEPS, noCycle: true,
      get: () => (t.length - 0.5) / MAXSTEPS,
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
      label: 'CHOKE GRP', n: 5,
      get: () => enumValue(t.choke, 5),
      set: (v) => { t.choke = enumIndex(v, 5); afterMeta(); },
      fmt: (v) => ['OFF', 'A', 'B', 'C', 'D'][enumIndex(v, 5)],
    }));
    add(new Tile({
      label: 'MACHINE', n: 2,
      get: () => enumValue(t.type, 2),
      set: (v) => switchMachine(enumIndex(v, 2)),
      fmt: (v) => (enumIndex(v, 2) === FM ? 'FM SYNTH' : 'DRUM'),
    }));
    const g1 = h('div', 'group g4');
    g1.append(
      btn('◀ SHIFT', () => shiftSteps(-1)),
      btn('SHIFT ▶', () => shiftSteps(1)),
      btn('×2 LEN', doubleTrack),
      btn('✕ CLEAR', clearTrack, 'warn'),
    );
    const g2 = h('div', 'group g4');
    g2.append(
      btn('COPY', () => { clip = JSON.stringify(t); toast('Track copied'); }),
      btn('PASTE', pasteTrack),
      btn('❄ ALL', () => { t.steps.forEach((s) => (s.frz = 1)); renderGrid(); dirty(); toast('All steps frozen'); }),
      btn('☀ THAW', () => { t.steps.forEach((s) => (s.frz = 0)); renderGrid(); dirty(); toast('All steps thawed'); }),
    );
    const g3 = h('div', 'group v2');
    g3.append(
      btn('💾 SAVE SOUND', saveSound),
      btn(t.solo ? 'UNSOLO' : 'SOLO', () => { t.solo = !t.solo; syncMutes(); renderPads(); renderPanel(); dirty(); }, t.solo ? 'on' : ''),
    );
    const g4 = h('div', 'group v2');
    g4.append(
      btn(t.mute ? 'UNMUTE' : 'MUTE', () => { toggleMute(cur); renderPanel(); }, t.mute ? 'on' : ''),
      btn('▶ PREVIEW', () => preview(cur)),
    );
    panel.append(g1, g2, g3, g4);
  } else if (tab === 'step') {
    if (selStep < 0) { tab = 0; renderPanel(); return; }
    panel.className = 'tiles';
    const s = t.steps[selStep];
    const add = (tl) => { tiles.push(tl); panel.appendChild(tl.el); };
    add(stepTile('VELOCITY', () => s.vel, (v) => { s.vel = Math.max(0.02, v); }, (v) => `${Math.round(v * 100)}`, 0, 0.8));
    add(stepTile('CHANCE', () => s.prob, (v) => { s.prob = Math.max(0.05, v); }, (v) => `${Math.round(Math.max(0.05, v) * 100)}%`, 0, 1));
    add(stepTile('RATCHET', () => enumValue(s.rat - 1, 4), (v) => { s.rat = enumIndex(v, 4) + 1; }, (v) => `×${enumIndex(v, 4) + 1}`, 4));
    if (t.type === FM) {
      const sc = scaleOf(t.gen).length;
      const lo = -sc, n = sc * 6;
      add(stepTile('NOTE', () => enumValue(Math.max(0, Math.min(n - 1, s.deg - lo)), n),
        (v) => { s.deg = lo + enumIndex(v, n); s.note = degToNote(t.gen, s.deg); },
        (v) => noteName(degToNote(t.gen, lo + enumIndex(v, n))), n));
      add(stepTile('GATE LEN', () => enumValue(nearestIdx(STEP_LENS, s.len), STEP_LENS.length),
        (v) => { s.len = STEP_LENS[enumIndex(v, STEP_LENS.length)]; },
        (v) => `${STEP_LENS[enumIndex(v, STEP_LENS.length)]} st`, STEP_LENS.length));
      add(stepTile('SLIDE', () => enumValue(s.slide, 2), (v) => { s.slide = enumIndex(v, 2); }, (v) => (enumIndex(v, 2) ? 'ON ⌒' : 'OFF'), 2));
    } else {
      const tl = paramTile(0);
      tl.lb.textContent = 'PITCH LOCK';
      add(tl);
    }
    const g1 = h('div', 'group v2');
    g1.append(
      btn(s.frz ? '❄ FROZEN' : '❄ FREEZE', () => { s.frz = s.frz ? 0 : 1; renderGrid(); renderPanel(); dirty(); }, s.frz ? 'on' : ''),
      btn('⌫ CLEAR LOCKS', () => { s.locks = null; syncStep(cur, selStep); renderGrid(); refreshTiles(); dirty(); toast('Locks cleared'); }),
    );
    const g2 = h('div', 'group v2');
    const g2a = h('div', 'group two');
    g2a.append(btn('◀', () => moveSel(-1)), btn('▶', () => moveSel(1)));
    g2.append(g2a, btn('✓ DONE', () => { selStep = -1; tab = 0; renderAll(); }, 'on'));
    if (t.type === DRUM) {
      const g0 = h('div', 'group v2');
      g0.append(btn('▶ HEAR STEP', () => preview(cur, selStep)), btn(s.on ? 'TRIG ON' : 'TRIG OFF', () => tapStep(selStep), s.on ? 'on' : ''));
      const gx = h('div', 'group v2');
      gx.append(btn('COPY STEP', () => { stepClip = JSON.stringify(s); toast('Step copied'); }), btn('PASTE STEP', pasteStep));
      panel.append(g0, gx);
    } else {
      panel.append(btn('▶ HEAR', () => preview(cur, selStep)));
    }
    panel.append(g1, g2);
  }
}
let stepClip = null;
function pasteStep() {
  if (!stepClip || selStep < 0) return;
  const src = JSON.parse(stepClip);
  const s = T().steps[selStep];
  Object.assign(s, src, { frz: s.frz });
  s.note = T().type === FM ? degToNote(T().gen, s.deg) : s.note;
  syncStep(cur, selStep); renderGrid(); renderPanel(); dirty();
}
const nearestIdx = (a, x) => a.reduce((bi, v, i) => (Math.abs(v - x) < Math.abs(a[bi] - x) ? i : bi), 0);
function moveSel(d) {
  const t = T();
  selStep = (selStep + d + t.length) % t.length;
  page = Math.floor(selStep / 16);
  renderAll();
}

function afterGen() {
  syncTrack(cur);
  renderGrid(); renderMinimap(); renderPads(); refreshTiles();
  dirty();
}
function afterMeta() {
  const t = T();
  syncMeta(cur);
  if (selStep >= t.length) { selStep = -1; renderTabs(); }
  const pages = Math.ceil(t.length / 16);
  if (page >= pages) page = pages - 1;
  renderGrid(); renderMinimap(); renderPads();
  dirty();
}

// ---------------------------------------------------------------- track operations
function rollTrack(i) {
  const t = P.tracks[i];
  pushUndo(t.type === DRUM ? 'Roll beat' : 'Roll melody');
  if (t.type === DRUM) genDrumRhythm(t); else genFM(t, 'all');
  syncTrack(i);
  if (i === cur) { renderGrid(); renderMinimap(); refreshTiles(); }
  renderPads();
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
  renderTabs(); refreshTiles();
  dirty();
  toast(`New ${t.cat.toLowerCase()} sound: ${r.name}`);
}
function loadPreset(pr) {
  const t = T();
  pushUndo('Load sound');
  const typeChanged = t.type !== pr.type;
  const catChanged = t.cat !== pr.cat;
  t.type = pr.type;
  t.cat = pr.cat;
  t.preset = pr.name;
  t.params = pr.p.slice();
  if (typeChanged) { t.mask = defaultMask(t.type); if (typeof tab === 'number') tab = 0; }
  if (t.type === FM && (typeChanged || catChanged)) applyCatGen(t);
  if (t.type === FM) refreshNotes(t);
  syncTrack(cur);
  if (!playing) preview(cur);
  dirty();
}
function switchMachine(type) {
  const t = T();
  if (t.type === type) return;
  const first = FACTORY.find((p) => p.type === type);
  loadPreset(first);
  renderAll();
  toast(type === FM ? 'Now an FM synth — open the 🎲 GEN tab' : 'Now a drum voice');
}
function shiftSteps(d) {
  const t = T();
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
  renderGrid(); renderMinimap(); refreshTiles();
  dirty();
  toast(`Length ${t.length}: tweak the copy for variation`);
}
function clearTrack() {
  const t = T();
  pushUndo('Clear');
  t.steps.forEach((s, i) => { if (!s.frz) t.steps[i] = Object.assign(newStep(), { deg: s.deg, note: s.note }); });
  selStep = -1;
  syncTrack(cur);
  renderAll();
  dirty();
}
function pasteTrack() {
  if (!clip) { toast('Copy a track first'); return; }
  pushUndo('Paste');
  const color = T().color;
  P.tracks[cur] = cleanTrack(JSON.parse(clip), cur);
  P.tracks[cur].color = color;
  P.tracks[cur].solo = false;
  syncTrack(cur);
  selStep = -1;
  renderAll();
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
    renderTabs();
    dirty();
    toast(`Saved to ${t.cat} ★`);
  });
}

// global generative fun: a brand new coherent groove
const ROLE_P = { KICK: 1, SNARE: 0.8, CLAP: 0.45, HAT: 0.9, OHAT: 0.5, TOM: 0.3, PERC: 0.5, CYMBAL: 0.2, BASS: 0.95, LEAD: 0.7, BELL: 0.35, PLUCK: 0.5, PAD: 0.3, FX: 0.2 };
const GROOVE_SCALES = [1, 2, 7, 3, 0, 6, 9, 5, 10];
function newGroove() {
  pushUndo('New groove', true);
  const root = (Math.floor(Math.random() * 12) + 0.5) / 12;
  const scale = (pick(GROOVE_SCALES) + 0.5) / SCALES.length;
  let any = false;
  P.tracks.forEach((t) => {
    const on = chance(ROLE_P[t.cat] ?? 0.4);
    if (t.type === DRUM) {
      t.gen.density = Math.min(1, Math.max(0.15, 0.35 + (Math.random() - 0.4) * 0.6));
      if (chance(0.3)) {
        const list = presetsFor(DRUM, t.cat, userPresets);
        const pr = pick(list);
        if (pr) { t.params = pr.p.slice(); t.preset = pr.name; }
      }
    } else {
      t.gen.root = root;
      t.gen.scale = scale;
    }
    if (on) {
      any = true;
      if (t.type === DRUM) genDrumRhythm(t); else genFM(t, 'all');
    } else {
      t.steps.forEach((s, i) => { if (!s.frz) t.steps[i] = Object.assign(newStep(), { deg: s.deg }); });
      if (t.type === FM) refreshNotes(t);
    }
  });
  if (!any) genDrumRhythm(P.tracks[0]);
  sendProject();
  selStep = -1;
  renderAll();
  dirty();
  toast(`✨ New groove in ${['C', 'C#', 'D', 'D#', 'E', 'F', 'F#', 'G', 'G#', 'A', 'A#', 'B'][enumIndex(root, 12)]} ${SCALES[enumIndex(scale, SCALES.length)].name.toLowerCase()} — ↶ to undo`, 2600);
  if (!playing) setPlaying(true);
}

// ---------------------------------------------------------------- overlays
function openSheet(build) {
  const sheet = $('#sheet');
  sheet.innerHTML = '';
  build(sheet);
  $('#overlay').hidden = false;
}
function closeSheet() { $('#overlay').hidden = true; $('#sheet').innerHTML = ''; }
$('#overlay').addEventListener('pointerdown', (e) => { if (e.target.id === 'overlay') closeSheet(); });
window.fizzBack = () => {
  if (!$('#overlay').hidden) { closeSheet(); return true; }
  if (selStep >= 0) { selStep = -1; if (tab === 'step') tab = 0; renderAll(); return true; }
  return false;
};

function header(sheet, title, extra = []) {
  const hd = h('h2');
  hd.append(h('span', '', title));
  const r = h('div', 'row2');
  r.append(...extra, btn('✕', closeSheet));
  hd.append(r);
  sheet.appendChild(hd);
}

function openBrowser() {
  const t = T();
  let bType = t.type, bCat = t.cat;
  openSheet((sheet) => {
    header(sheet, `SOUND · TRACK ${cur + 1}`, [btn('🎲 RANDOM ' + t.cat, () => { rollSound(cur); closeSheet(); }, 'accent')]);
    const br = h('div', 'browser');
    const cats = h('div', 'cats');
    const list = h('div', 'plist');
    const draw = () => {
      cats.innerHTML = '';
      cats.append(h('div', 'sep', 'DRUMS'));
      DRUM_CATS.forEach((c) => cats.append(catBtn(DRUM, c, DRUM_CAT_LABEL[c])));
      cats.append(h('div', 'sep', 'FM SYNTH'));
      FM_CATS.forEach((c) => cats.append(catBtn(FM, c, FM_CAT_LABEL[c])));
      list.innerHTML = '';
      for (const pr of presetsFor(bType, bCat, userPresets)) {
        const b = btn(`${pr.user ? '★ ' : ''}${escapeHTML(pr.name)}`, () => {
          loadPreset(pr);
          renderAll();
          draw();
        }, pr.name === T().preset && bType === T().type ? 'cur' : '');
        list.append(b);
      }
    };
    const catBtn = (type, c, label) => btn(label, () => { bType = type; bCat = c; draw(); }, type === bType && c === bCat ? 'on' : '');
    draw();
    br.append(cats, list);
    sheet.append(br);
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
        afterProjectLoad('New project — ↶ undo brings the old one back');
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
    if (saveProjectAs(name, P)) toast(`Saved “${name}”`); else toast('Storage full — could not save', 3000);
    dirty();
  });
}
function openProjects() {
  openSheet((sheet) => {
    header(sheet, 'OPEN PROJECT');
    const l = h('div', 'list');
    const names = listProjects();
    if (!names.length) l.append(h('div', '', 'No saved projects yet. Use 💾 Save as… first.'));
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
  renderAll();
  if (view === 'mix') renderMix();
  dirty();
  toast(msg, 2200);
}
function openHelp() {
  openSheet((sheet) => {
    header(sheet, 'HOW TO PLAY');
    const d = h('div', 'help');
    d.innerHTML = `
<p><b>▶</b> plays / stops. Drag <b>BPM</b> and <b>SWING</b> up/down or left/right.</p>
<p><b>Tracks</b> (top row): tap to select, tap the selected one again to hear it, hold for its settings. <b>MUTE</b> mode turns taps into mute toggles.</p>
<p><b>Steps</b>: tap to toggle, swipe across to paint. <b>Hold a step</b> to select it (orange), then drag any sound control to <b>lock</b> that value to the step. The orange dot means a step has locks. Double-tap a control to remove its lock.</p>
<p><b>Controls</b>: drag up/right to raise, down/left to lower. Tap a control with few options to cycle them. Double-tap resets.</p>
<p><b>🎲 ROLL</b> invents a new pattern for the selected track. Drums follow their role (kick, snare, hat…), synths make melodies in the chosen key. <b>✨ GROOVE</b> rolls every track together in one key. <b>↶</b> undoes.</p>
<p><b>❄ FREEZE</b>: in freeze mode, tapping steps freezes them. Dice and evolve never change frozen steps, so keep the bits you love and re-roll the rest.</p>
<p><b>🎲 GEN tab</b>: DENSITY, CHANCE, GHOSTS, RATCHET, root and SCALE shape what the dice make. <b>SPICE</b> randomizes controls marked with the small 🎲 per step. <b>EVOLVE</b> makes the pattern mutate a little every loop.</p>
<p><b>Sound button</b> (right of the tabs) opens presets by category: kicks, snares, hats… and FM bass, leads, bells. Any track can be a drum or an FM synth.</p>
<p><b>TRACK tab</b>: LENGTH up to 128 steps (pages appear in the strip under the steps), SPEED for polyrhythms, CHOKE groups (open/closed hats), shift, double, copy/paste.</p>
<p><b>MIX</b> view: levels, pans, mute/solo and the master delay, reverb and drive.</p>`;
    sheet.append(d);
  });
}

// ---------------------------------------------------------------- mixer view
let mixTiles = [];
function renderMix() {
  const root = $('#mix');
  root.innerHTML = '';
  mixTiles = [];
  const strips = h('div', 'strips');
  P.tracks.forEach((t, i) => {
    const s = h('div', 'strip');
    s.style.setProperty('--c', t.color);
    const nm = h('div', 'nm', `${i + 1} ${t.cat}`);
    nm.addEventListener('click', () => { selectTrack(i); setView('seq'); });
    const pan = new Tile({
      label: 'PAN', get: () => t.params[P_PAN], def: 0.5,
      set: (v) => { t.params[P_PAN] = v; syncParam(i, P_PAN); dirty(); },
      fmt: (v) => PARAMS[t.type][P_PAN].fmt(v), range: 200,
    });
    const vol = new Tile({
      label: 'VOL', get: () => t.params[P_VOL], def: PARAMS[t.type][P_VOL].def,
      set: (v) => { t.params[P_VOL] = v; syncParam(i, P_VOL); dirty(); },
      fmt: (v) => { const g = v * v * 2; return g < 0.0001 ? '-∞' : (20 * Math.log10(g)).toFixed(0); }, range: 200,
    });
    const mb = btn('M', () => { t.mute = !t.mute; syncMutes(); renderPads(); renderMix(); dirty(); }, t.mute ? 'mon' : '');
    const sb = btn('S', () => { t.solo = !t.solo; syncMutes(); renderPads(); renderMix(); dirty(); }, t.solo ? 'son' : '');
    if (effMute(i)) s.style.opacity = '0.55';
    s.append(nm, pan.el, vol.el, mb, sb);
    mixTiles.push(pan, vol);
    strips.append(s);
  });
  const m = h('div', 'master');
  const hd = h('h3');
  hd.append(h('span', '', 'MASTER'));
  const meter = h('div', 'meter');
  meter.append(h('i'));
  hd.append(meter);
  m.append(hd);
  const M = P.master;
  const mt = (label, key, fmt, n) => {
    const tl = new Tile({
      label, n, get: () => (n ? enumValue(M[key], n) : M[key]), def: n ? enumValue(MASTER_DEFAULTS[key], n) : MASTER_DEFAULTS[key],
      set: (v) => { M[key] = n ? enumIndex(v, n) : v; syncTransport(); dirty(); }, fmt,
    });
    mixTiles.push(tl);
    m.append(tl.el);
  };
  const pc = (v) => `${Math.round(v * 100)}`;
  mt('VOLUME', 'vol', pc);
  mt('DRIVE', 'drive', pc);
  mt('DLY TIME', 'dTime', (v) => DELAY_LABELS[enumIndex(v, DELAY_LABELS.length)], DELAY_LABELS.length);
  mt('DLY FDBK', 'dFb', pc);
  mt('DLY TONE', 'dTone', pc);
  mt('REV SIZE', 'rSize', pc);
  mt('REV TONE', 'rTone', pc);
  const hint = h('div', 'tile');
  hint.innerHTML = '<div class="lb">SENDS</div><div class="vl" style="font-size:10px;white-space:normal;padding:0 6px;line-height:1.2">per track: DELAY / REVERB in FX & FILTER tabs</div>';
  m.append(hint);
  root.append(strips, m);
}

// ---------------------------------------------------------------- render all
function renderAll() {
  const t = T();
  document.documentElement.style.setProperty('--tc', t.color);
  if (typeof tab === 'number' && tab >= PAGES[t.type].length) tab = 0;
  if (selStep >= t.length) selStep = -1;
  if (tab === 'step' && selStep < 0) tab = 0;
  const pages = Math.ceil(t.length / 16);
  if (page >= pages) page = pages - 1;
  renderPads();
  renderGrid();
  renderMinimap();
  renderTabs();
  renderPanel();
  bpmTile.refresh();
  swingTile.refresh();
}

// ---------------------------------------------------------------- frame loop
let lastMini = 0;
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
    if (curChanged && view === 'seq') {
      const pos = playPos[cur];
      if (follow && playing && pos >= 0 && Math.floor(pos / 16) !== page && !gp && selStep < 0) {
        page = Math.floor(pos / 16);
        renderGrid();
      }
      updatePlayhead(false);
      if (now - lastMini > 60) { renderMinimap(); lastMini = now; }
    }
  }
  for (let i = 0; i < NTRACKS; i++) {
    const a = flashAt[i] ? Math.max(0, 1 - (now - flashAt[i]) / 160) : 0;
    const el = padFl[i];
    const o = a > 0 ? (a * 0.55).toFixed(2) : '0';
    if (el._o !== o) { el.style.opacity = o; el._o = o; }
    if (a === 0) flashAt[i] = 0;
  }
  if (view === 'mix') {
    const bar = document.querySelector('.meter i');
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
window.addEventListener('resize', () => renderMinimap());

// ---------------------------------------------------------------- boot
setView('seq');
renderAll();
requestAnimationFrame(frame);
initAudio();
if (!localStorage.getItem('fizzbox.seenhelp')) {
  try { localStorage.setItem('fizzbox.seenhelp', '1'); } catch { /* ignore */ }
  setTimeout(openHelp, 300);
}
window.__fizz = { get P() { return P; }, get cur() { return cur; }, eng, renderAll };
