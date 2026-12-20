// Browser test: loads the app in a portrait phone viewport (Galaxy S23 size) and drives the main gestures.
import { createRequire } from 'node:module';
import http from 'node:http';
import fs from 'node:fs';
import path from 'node:path';
import assert from 'node:assert/strict';
const require = createRequire(import.meta.url);
const { chromium } = require('playwright');

const root = path.resolve(path.dirname(new URL(import.meta.url).pathname), '../web');
const MIME = { '.html': 'text/html', '.js': 'text/javascript', '.css': 'text/css', '.svg': 'image/svg+xml', '.webmanifest': 'application/manifest+json' };
const server = http.createServer((req, res) => {
  const u = decodeURIComponent(new URL(req.url, 'http://x').pathname);
  const f = path.join(root, u === '/' ? 'index.html' : u);
  if (!f.startsWith(root) || !fs.existsSync(f)) { res.writeHead(404); res.end(); return; }
  res.writeHead(200, { 'Content-Type': MIME[path.extname(f)] || 'application/octet-stream' });
  res.end(fs.readFileSync(f));
}).listen(0);
const port = server.address().port;
const shots = process.env.SHOTS || '';
const W = 360, H = 780;

const browser = await chromium.launch({ args: ['--autoplay-policy=no-user-gesture-required'] });
const ctx = await browser.newContext({ viewport: { width: W, height: H }, deviceScaleFactor: shots ? 2 : 1, hasTouch: true, isMobile: true });
const page = await ctx.newPage();
const errors = [];
page.on('pageerror', (e) => errors.push(String(e)));
page.on('console', (m) => { if (m.type() === 'error') errors.push(m.text()); });
await page.goto(`http://localhost:${port}/index.html`);
await page.waitForFunction(() => window.__fizz && window.__fizz.eng.ready, null, { timeout: 10000 });
// record everything the UI sends to the engine
await page.evaluate(() => {
  window.__sent = [];
  const port = window.__fizz.eng.node.port;
  const orig = port.postMessage.bind(port);
  port.postMessage = (m) => { window.__sent.push(m); orig(m); };
});
const F = (expr) => page.evaluate(expr);
const shot = async (name) => { if (shots) await page.screenshot({ path: `${shots}/${name}.png` }); };
const box = async (sel) => { const b = await (await page.$(sel)).boundingBox(); return { x: b.x + b.width / 2, y: b.y + b.height / 2, w: b.width, h: b.height }; };
async function hold(sel, ms) {
  const b = await box(sel);
  await page.mouse.move(b.x, b.y); await page.mouse.down(); await page.waitForTimeout(ms); await page.mouse.up();
}
async function drag(sel, dy) {
  const b = await box(sel);
  await page.mouse.move(b.x, b.y); await page.mouse.down();
  await page.mouse.move(b.x, b.y - Math.sign(dy) * 10, { steps: 2 });
  await page.mouse.move(b.x, b.y - dy, { steps: 6 });
  await page.mouse.up();
}
async function layoutOK(where) {
  const over = await F(() => [...document.querySelectorAll('.view:not([hidden]) *, #sheet *')].filter((e) => {
    const r = e.getBoundingClientRect();
    if (!r.width || e.closest('#tabs') || e.closest('.chips') || e.closest('.picker')) return false;
    return r.right > innerWidth + 1 || r.bottom > innerHeight + 1 || r.left < -1 || r.top < -1;
  }).map((e) => e.id || e.className).slice(0, 5));
  assert.deepEqual(over, [], `no overflow (${where})`);
  const small = await F(() => [...document.querySelectorAll('.view:not([hidden]) :is(.btn, .clip, .fxpad, .cell, .tile, .tab, .sbtn), #sheet .btn')].filter((e) => {
    const r = e.getBoundingClientRect(); return r.width && (r.height < 26 || r.width < 26);
  }).map((e) => `${e.className}:${e.textContent.slice(0, 10)}`));
  assert.deepEqual(small, [], `touch targets >= 26px (${where})`);
}

// ---------- first run: help, then an empty project of 16 squares
await page.waitForSelector('#overlay .help', { timeout: 3000 });
await shot('help');
await page.tap('#sheet h2 .btn.x');
assert.ok(await page.isHidden('#overlay'));
assert.equal(await page.locator('.clip.empty').count(), 16, '16 empty squares');
assert.equal(await page.locator('.fxpad').count(), 16, '16 punch pads');
await layoutOK('home');
await shot('home-empty');

// ---------- empty square -> machine picker -> drum machine
await page.tap('.clip:nth-child(1)');
await page.waitForSelector('.mcard');
assert.equal(await page.locator('.mcard').count(), 6);
await shot('picker');
await layoutOK('picker');
await shot('picker');
await layoutOK('picker');
await page.tap('.mcard.th-drum .mcat:has-text("Kicks")');
assert.ok(await page.isVisible('#machine'), 'machine opens');
assert.ok(await F(() => document.querySelector('#machine').classList.contains('th-drum')));
let t0 = await F(() => { const t = window.__fizz.P.tracks[0]; return { used: t.used, type: t.type, cat: t.cat, on: t.steps.filter((s) => s.on).length }; });
assert.deepEqual([t0.used, t0.type, t0.cat], [true, 0, 'KICK']);
assert.ok(t0.on > 0, 'new track comes with a pattern');
await layoutOK('drum machine');

// play: playhead runs
await page.tap('#machine .playbtn');
await page.waitForTimeout(1300);
assert.equal(await F(() => document.querySelectorAll('#grid .cell.ph').length), 1, 'playhead visible');
await shot('drum');

// tap toggles a step
const s2 = await F(() => window.__fizz.P.tracks[0].steps[2].on);
await page.tap('#grid .cell:nth-child(3)');
assert.equal(await F(() => window.__fizz.P.tracks[0].steps[2].on), s2 ? 0 : 1);

// long-press a step, drag a control -> p-lock
await hold('#grid .cell:nth-child(6)', 520);
assert.ok(await F(() => document.querySelector('.tab.step') !== null && window.__fizz.P && document.querySelector('.cell.sel') !== null), 'step selected');
await layoutOK('step tab');
await shot('drum-step');
await page.tap('.tab:has-text("OSC")');
await drag('#panel .tile:nth-child(1)', 60);
const lock = await F(() => window.__fizz.P.tracks[0].steps[5].locks);
assert.ok(lock && typeof lock[0] === 'number', 'p-lock written');
assert.ok(await F(() => document.querySelector('#scrRead').textContent.includes('TUNE')), 'screen shows the control');
await page.evaluate(() => window.fizzBack()); // leaves step mode
assert.equal(await F(() => document.querySelector('.tab.step')), null);

// preset stepping on the screen
const p0 = await F(() => window.__fizz.P.tracks[0].preset);
await page.tap('#nextPr');
assert.notEqual(await F(() => window.__fizz.P.tracks[0].preset), p0, '› changes sound');
assert.equal(await F(() => window.__fizz.P.tracks[0].cat), 'KICK', 'stays in its category');

// browser sheet
await page.tap('#scrTxt');
await page.waitForSelector('.plist .btn');
await layoutOK('browser');
await shot('browser');
await page.tap('.chips .btn:has-text("Snares")');
await page.tap('.plist .btn:first-child');
await page.tap('#sheet h2 .btn.x');
assert.equal(await F(() => window.__fizz.P.tracks[0].cat), 'SNARE');

// GEN and TRACK tabs
await page.tap('.tab.gen');
await layoutOK('gen');
await shot('drum-gen');
const st0 = await F(() => JSON.stringify(window.__fizz.P.tracks[0].steps));
await page.tap('#mRoll');
assert.notEqual(await F(() => JSON.stringify(window.__fizz.P.tracks[0].steps)), st0, 'roll');
await page.tap('#machine .undo');
assert.equal(await F(() => JSON.stringify(window.__fizz.P.tracks[0].steps)), st0, 'undo');
await page.tap('.tab:has-text("TRACK")');
await layoutOK('track');
await shot('drum-track');
for (let i = 0; i < 3; i++) await page.tap('#panel .btn:has-text("×2")');
assert.equal(await F(() => window.__fizz.P.tracks[0].length), 128);

// back home: square shows the machine
await page.tap('#mBack');
assert.ok(await page.isVisible('#home'));
assert.ok(await F(() => document.querySelector('.clip:nth-child(1)').classList.contains('drum')));

// ---------- FM machine with LFO page
await page.tap('.clip:nth-child(2)');
await page.tap('.mcard.th-fm .mcat:has-text("Bass")');
assert.ok(await F(() => document.querySelector('#machine').classList.contains('th-fm')));
assert.equal(await F(() => window.__fizz.P.tracks[1].type), 1);
await layoutOK('fm machine');
await shot('fm');
await page.tap('.tab:has-text("LFO")');
assert.equal(await page.locator('#panel .tile').count(), 15, '3 LFOs x 5 controls');
await layoutOK('lfo');
const d0 = await F(() => window.__fizz.P.tracks[1].params[36]);
await drag('#panel .tile:nth-child(3)', 50); // L1 DEPTH
assert.notEqual(await F(() => window.__fizz.P.tracks[1].params[36]), d0, 'LFO depth changes');
assert.ok(await F(() => window.__sent.some((m) => m.t === 'param' && m.i === 1 && m.p === 36)), 'param sent');
await shot('fm-lfo');
for (const name of ['OPS', 'GRIT', 'ENV', 'FILTER']) {
  await page.tap(`.tab:has-text("${name}")`);
  assert.equal(await page.locator('#panel .tile').count(), 8, `${name} page`);
}
await shot('fm-filter');
await page.evaluate(() => window.fizzBack());
assert.ok(await page.isVisible('#home'), 'back goes home');

// ---------- punch FX: hold, slide, release
await page.waitForTimeout(300);
await page.evaluate(() => { window.__sent.length = 0; });
const pad = await box('.fxpad:nth-child(1)');
await page.mouse.move(pad.x, pad.y);
await page.mouse.down();
assert.ok(await page.isVisible('#xy'), 'XY overlay');
await page.mouse.move(pad.x + 60, pad.y - 80, { steps: 6 });
await shot('punch');
let fx = await F(() => window.__sent.filter((m) => m.t === 'fx'));
assert.ok(fx.length >= 3 && fx.every((m) => m.i === 0 && m.on), 'fx on + moves');
const last = fx[fx.length - 1];
assert.ok(last.x > 0.3 && last.y > 0.8, `xy follows the finger (${last.x.toFixed(2)}, ${last.y.toFixed(2)})`);
await page.mouse.up();
fx = await F(() => window.__sent.filter((m) => m.t === 'fx'));
assert.equal(fx[fx.length - 1].on, false, 'release');
assert.ok(await page.isHidden('#xy'));

// two fingers on two pads at once (raw touch events)
const cdp = await ctx.newCDPSession(page);
const pa = await box('.fxpad:nth-child(5)'), pb = await box('.fxpad:nth-child(16)');
await page.evaluate(() => { window.__sent.length = 0; });
await cdp.send('Input.dispatchTouchEvent', { type: 'touchStart', touchPoints: [{ x: pa.x, y: pa.y, id: 1 }, { x: pb.x, y: pb.y, id: 2 }] });
await cdp.send('Input.dispatchTouchEvent', { type: 'touchMove', touchPoints: [{ x: pa.x + 30, y: pa.y, id: 1 }, { x: pb.x, y: pb.y - 40, id: 2 }] });
assert.equal(await page.locator('.fxpad.on').count(), 2, 'two pads held');
await shot('punch2');
await cdp.send('Input.dispatchTouchEvent', { type: 'touchEnd', touchPoints: [] });
await page.waitForTimeout(50);
fx = await F(() => window.__sent.filter((m) => m.t === 'fx'));
const ons = new Set(fx.filter((m) => m.on).map((m) => m.i));
const offs = new Set(fx.filter((m) => !m.on).map((m) => m.i));
assert.deepEqual([...ons].sort((a, b) => a - b), [4, 15]);
assert.deepEqual([...offs].sort((a, b) => a - b), [4, 15], 'both released');
assert.equal(await page.locator('.fxpad.on').count(), 0);

// ---------- hold a square to mute
await hold('.clip:nth-child(1)', 600);
assert.equal(await F(() => window.__fizz.P.tracks[0].mute), true, 'hold mutes');
assert.ok(await page.isVisible('#home'), 'hold does not open the machine');
await hold('.clip:nth-child(1)', 600);
assert.equal(await F(() => window.__fizz.P.tracks[0].mute), false);

// ---------- mixer
await page.tap('#mixBtn');
await page.waitForTimeout(300);
assert.equal(await page.locator('.strip').count(), 16);
await layoutOK('mixer');
await shot('mix');
await page.tap('.strip:nth-child(2) .btn:has-text("S")');
assert.equal(await F(() => window.__fizz.P.tracks[1].solo), true);
assert.ok(await F(() => window.__sent.some((m) => m.t === 'mutes' && m.mutes[0] === true && m.mutes[1] === false)), 'solo mutes others');
await page.tap('.strip:nth-child(2) .btn:has-text("S")');
await page.tap('#mixBack');

// ---------- RAZOR break chopper
await page.tap('.clip:nth-child(3)');
await page.tap('.mcard.th-razor .mcat:has-text("Jungle")');
assert.ok(await F(() => document.querySelector('#machine').classList.contains('th-razor')), 'razor theme');
await page.waitForFunction(() => window.__fizz.P.tracks[2].slices.length >= 16, null, { timeout: 8000 });
let rz = await F(() => { const t = window.__fizz.P.tracks[2]; return { type: t.type, smp: t.smp, n: t.slices.length, on: t.steps.filter((s) => s.on).length, len: t.length, bars: t.chop.bars }; });
assert.equal(rz.type, 2);
assert.ok(rz.on > 16 && rz.len === 64, 'programmed 4 bars');
await page.waitForFunction(() => window.__sent.some((m) => m.t === 'sample' && m.i === 2 && m.L && m.L.length > 1000));
assert.ok(await F(() => document.querySelector('.tab.chops.on') !== null), 'opens on CHOPS');
await page.waitForTimeout(100);
await layoutOK('razor chops');
await shot('razor-chops');
await page.evaluate(() => { window.__sent.length = 0; });
const wv = await box('#panel .wave canvas');
await page.mouse.click(wv.x + wv.w * 0.3, wv.y);
assert.ok(await F(() => window.__sent.some((m) => m.t === 'preview' && m.i === 2 && m.sl > 0)), 'tap waveform auditions a slice');
const n0 = rz.n;
await drag('#panel .tile:nth-child(3)', -120); // SLICES down
await page.waitForTimeout(100);
assert.ok(await F(() => window.__fizz.P.tracks[2].slices.length) < n0, 're-chop with fewer slices');
assert.ok(await F(() => window.__sent.some((m) => m.t === 'slices' && m.i === 2)), 'slices sent');
await page.tap('#panel .btn:has-text("ROLE")');
await page.tap('.tab.gen');
await layoutOK('razor gen');
for (const b of ['SHUFFLE', 'FX', 'CLEAN', 'BREAK']) await page.tap(`#panel .btn:has-text("${b}")`);
await shot('razor-gen');
// a step: SLICE + PITCH / REVERSE / DELAY locks
const firstOn = await F(() => window.__fizz.P.tracks[2].steps.findIndex((s) => s.on));
await hold(`#grid .cell:nth-child(${(firstOn % 16) + 1})`, 600);
assert.ok(await page.isVisible('#panel .tile:has-text("SLICE")'), 'slice tile on the step');
await layoutOK('razor step');
await shot('razor-step');
await page.evaluate(() => window.fizzBack());
// load a break from the phone (generated WAV: 2 bars of clicks at 100 BPM)
{
  const sr = 22050, secs = 4.8, n = Math.round(sr * secs);
  const pcm = new Int16Array(n);
  for (let k = 0; k < 32; k++) {
    const at = Math.round((k * n) / 32), kick = k % 8 === 0, snare = k % 8 === 4;
    for (let i = 0; i < 4000 && at + i < n; i++) {
      const e = Math.exp(-i / (kick ? 1500 : 500));
      pcm[at + i] += Math.round((kick ? Math.sin(i * 0.02) : (Math.random() * 2 - 1) * (snare ? 1 : 0.25)) * e * 12000);
    }
  }
  const buf = Buffer.alloc(44 + n * 2);
  buf.write('RIFF', 0); buf.writeUInt32LE(36 + n * 2, 4); buf.write('WAVE', 8); buf.write('fmt ', 12);
  buf.writeUInt32LE(16, 16); buf.writeUInt16LE(1, 20); buf.writeUInt16LE(1, 22); buf.writeUInt32LE(sr, 24); buf.writeUInt32LE(sr * 2, 28);
  buf.writeUInt16LE(2, 32); buf.writeUInt16LE(16, 34); buf.write('data', 36); buf.writeUInt32LE(n * 2, 40);
  for (let i = 0; i < n; i++) buf.writeInt16LE(pcm[i], 44 + i * 2);
  const f = path.join(process.env.TMPDIR || '/tmp', 'fizz-test-break.wav');
  fs.writeFileSync(f, buf);
  await page.tap('.tab:has-text("CHOPS")');
  const [chooser] = await Promise.all([page.waitForEvent('filechooser'), page.tap('#panel .btn:has-text("LOAD")')]);
  await chooser.setFiles(f);
  await page.waitForFunction(() => { const t = window.__fizz.P.tracks[2]; return t.smp && t.smp.id.startsWith('u:'); }, null, { timeout: 8000 }).catch(async (e) => { console.log('TOAST', await F(() => document.querySelector('#toast').textContent), errors); throw e; });
  rz = await F(() => { const t = window.__fizz.P.tracks[2]; return { name: t.smp.name, bars: t.chop.bars, bpm: t.chop.bpm, n: t.slices.length }; });
  assert.equal(rz.name, 'fizz-test-break');
  assert.ok(rz.bars === 2 && Math.abs(rz.bpm - 100) < 1, `loaded break analysed ${JSON.stringify(rz)}`);
  await shot('razor-loaded');
}
await page.evaluate(() => window.fizzBack());

// ---------- CANOPY chord machine
await page.tap('.clip:nth-child(4)');
await page.waitForTimeout(300);
assert.ok(await page.isVisible('.mcard'), 'the tap that opens the picker does not also close it (square under the × button)');
await page.tap('.mcard.th-canopy .mcat:has-text("Pads")');
assert.ok(await F(() => document.querySelector('#machine').classList.contains('th-canopy')), 'canopy theme');
assert.ok(await page.isVisible('#pads'), 'pads view');
assert.equal(await page.locator('#pads .pad').count(), 12);
assert.ok(await F(() => document.querySelector('.tab.chops.on').textContent === 'CHORD'), 'opens on CHORD');
await layoutOK('canopy pads');
await shot('canopy');
await page.evaluate(() => { window.__sent.length = 0; });
await hold('#pads .pad:nth-child(3)', 300);
let sent = await F(() => window.__sent.filter((m) => m.t === 'chordOn' || m.t === 'chordOff'));
assert.equal(sent[0].t, 'chordOn'); assert.ok(sent[0].notes.length >= 4, 'at least 4 voices');
assert.equal(sent[sent.length - 1].t, 'chordOff');
assert.equal(await F(() => window.__fizz.P.tracks[3].pad), 2, 'pressed pad is the one edited');
const v0 = sent[0].notes.length;
await drag('#panel .tile:nth-child(5)', 120); // THICKEN up
const v1 = await F(() => window.__sent.filter((m) => m.t === 'chords').pop().chords[2].n.length);
assert.ok(v1 > v0, `thicken adds voices ${v0} -> ${v1}`);
await page.tap('#panel .btn:has-text("LIST")');
assert.ok(await page.locator('.clist .btn').count() >= 3, 'chord list');
await layoutOK('chord list');
await shot('canopy-list');
await page.tap('#sheet .chips .btn:has-text("J-6")');
await page.tap('.clist .btn:nth-child(5)');
assert.ok(await page.isHidden('#overlay'));
assert.equal(await F(() => window.__fizz.P.tracks[3].pads[0].j6), 4, 'J-6 set 5 on the pads');
// record while playing
await page.tap('#machine .playbtn');
await page.tap('#recBtn');
await page.waitForTimeout(400);
await hold('#pads .pad:nth-child(7)', 500);
await page.waitForTimeout(300);
assert.ok(await F(() => window.__fizz.P.tracks[3].steps.some((s) => s.on && s.ch === 6 && s.len >= 1)), 'recorded a held chord');
await page.tap('#recBtn');
await page.tap('#machine .playbtn');
await page.tap('#padsBtn');
assert.ok(await page.isVisible('#grid') && await page.isHidden('#pads'), 'steps view');
await layoutOK('canopy steps');
await shot('canopy-steps');
await page.tap('.tab:has-text("FEEL")');
assert.equal(await page.locator('#panel .tile').count(), 9);
await layoutOK('canopy feel');
await page.tap('.tab:has-text("WAVE")');
await shot('canopy-wave');
await page.tap('#padsBtn');
await page.evaluate(() => window.fizzBack());

// ---------- UNDERTOW bass follows CANOPY
await page.tap('.clip:nth-child(5)');
await page.tap('.mcard.th-undertow .mcat:has-text("Acid")');
assert.ok(await F(() => document.querySelector('#machine').classList.contains('th-undertow')), 'undertow theme');
const bassCheck = () => F(async () => {
  const BG = await import('./js/bassgen.js');
  const P = window.__fizz.P, b = P.tracks[4];
  const hm = BG.harmonyFor(P, b), chg = BG.changes(hm.list);
  let bad = 0, n = 0;
  for (let i = 0; i < b.length; i++) if (chg[i]) { n++; if (!(b.steps[i].on && BG.inChord(P, b, i, b.steps[i].note, hm))) bad++; }
  return { type: b.type, src: hm.src, len: b.length, chLen: P.tracks[3].length, on: b.steps.filter((s) => s.on).length, n, bad };
});
let bs = await bassCheck();
assert.equal(bs.type, 5);
assert.equal(bs.src, 3, 'bass reads the CANOPY track');
assert.equal(bs.len, bs.chLen, 'bass loop matches the chord loop');
assert.ok(bs.on > 4 && bs.n > 0 && bs.bad === 0, `every chord change lands on a chord tone ${JSON.stringify(bs)}`);
await layoutOK('undertow');
await shot('undertow');
await page.tap('.tab.gen');
await page.tap('#panel .btn:has-text("BASSLINE")');
await layoutOK('undertow gen');
await shot('undertow-gen');
const bFirst = await F(() => window.__fizz.P.tracks[4].steps.findIndex((s) => s.on));
await hold(`#grid .cell:nth-child(${(bFirst % 16) + 1})`, 600);
assert.ok(await page.isVisible('#panel .tile:has-text("NOTE")'), 'note tile on the step');
await layoutOK('undertow step');
await page.evaluate(() => { window.fizzBack(); window.fizzBack(); });
// change the chords: the bass refits
await page.tap('.clip:nth-child(4)');
await page.tap('.tab:has-text("CHORD")');
await page.tap('#panel .btn:has-text("LIST")');
await page.tap('#sheet .chips .btn:has-text("J-6")');
await page.tap('.clist .btn:nth-child(9)');
await page.waitForTimeout(100);
bs = await bassCheck();
assert.ok(bs.bad === 0, `bass refits after chord change ${JSON.stringify(bs)}`);
await page.evaluate(() => window.fizzBack());

// ---------- TAFFY vocal stretch
await page.tap('.clip:nth-child(6)');
await page.tap('.mcard.th-taffy .mcat:has-text("Clean vocal")');
assert.ok(await F(() => document.querySelector('#machine').classList.contains('th-taffy')), 'taffy theme');
await page.waitForFunction(() => window.__sent.some((m) => m.t === 'sample' && m.i === 5 && m.f0 && m.f0.length > 10), null, { timeout: 8000 });
let tf = await F(() => { const t = window.__fizz.P.tracks[5]; return { type: t.type, len: t.length, s0: t.steps[0].len, on: t.steps.filter((s) => s.on).length, smp: t.smp && t.smp.id }; });
assert.deepEqual(tf, { type: 4, len: 128, s0: 128, on: 1, smp: tf.smp }, 'one note over 8 bars');
assert.ok(tf.smp && tf.smp.startsWith('v:'));
assert.ok(await F(() => document.querySelector('.tab.on').textContent === 'SAMPLE'), 'opens on SAMPLE');
await page.waitForTimeout(150);
await layoutOK('taffy');
await shot('taffy');
// drag the start handle to a quarter of the way in
{
  const b = await box('#panel .wave canvas');
  const x0 = b.x - b.w / 2 + 2;
  await page.mouse.move(x0, b.y); await page.mouse.down();
  await page.mouse.move(x0 + b.w * 0.25, b.y, { steps: 6 }); await page.mouse.up();
  const st = await F(() => window.__fizz.P.tracks[5].params[2]);
  assert.ok(st > 0.2 && st < 0.3, `start handle moved (${st})`);
}
// fewer bars: pattern and the note follow
await drag('#panel .tile:nth-child(3)', -60); // BARS down
tf = await F(() => { const t = window.__fizz.P.tracks[5]; return { len: t.length, s0: t.steps[0].len }; });
assert.ok(tf.len < 128 && tf.s0 === tf.len, `bars change the pattern ${JSON.stringify(tf)}`);
// pitch lane
await page.tap('#laneBtn');
assert.ok(await page.isVisible('#lane') && await page.isHidden('#grid'), 'lane view');
{
  const b = await box('#lane');
  await page.mouse.click(b.x - b.w / 2 + b.w * (4.5 / 16), b.y - b.h * 0.3);
  const lk = await F(() => { const l = window.__fizz.P.tracks[5].steps[4].locks; return l && l[5]; });
  assert.ok(lk > 0.5, 'lane sets a pitch above zero');
}
await layoutOK('taffy lane');
await shot('taffy-lane');
await page.tap('#laneBtn');
await page.tap('.tab:has-text("PITCH")');
await layoutOK('taffy pitch');
await shot('taffy-pitch');
await page.evaluate(() => window.fizzBack());
await shot('home-6machines');

// ---------- new empty project + ✨ sets up a starter kit
await page.tap('#menu');
await page.tap('#sheet .btn:has-text("New empty")');
assert.equal(await page.locator('.clip.empty').count(), 16);
await page.tap('#groove');
assert.ok(await F(() => window.__fizz.P.tracks.filter((t) => t.used).length) >= 8, 'starter kit');
await page.waitForTimeout(1200);
await shot('home-groove');
await page.tap('#home .undo');
assert.equal(await page.locator('.clip.empty').count(), 16, 'undo groove');
await page.tap('#home .undo');
assert.equal(await F(() => window.__fizz.P.tracks.filter((t) => t.used).length), 6, 'undo new project');

// evolve at loop ends runs without errors
await page.evaluate(() => { window.__fizz.P.tracks.forEach((t) => (t.gen.mutate = 1)); });
await page.waitForTimeout(2500);

// ---------- autosave survives reload
await page.waitForTimeout(900);
const saved = await F(() => JSON.stringify(window.__fizz.P.tracks.map((t) => [t.used, t.type, t.preset])));
await page.reload();
await page.waitForFunction(() => window.__fizz && window.__fizz.eng.ready);
assert.equal(await F(() => JSON.stringify(window.__fizz.P.tracks.map((t) => [t.used, t.type, t.preset]))), saved, 'autosave');
assert.ok(await page.isHidden('#overlay'), 'help only once');

assert.deepEqual(errors, [], 'no console errors');
console.log('ALL UI TESTS PASSED');
await browser.close();
server.close();
