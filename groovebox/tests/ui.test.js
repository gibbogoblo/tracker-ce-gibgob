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
    if (!r.width || e.closest('#tabs') || e.closest('.chips')) return false;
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
assert.equal(await page.locator('.mcard').count(), 2);
await layoutOK('picker');
await shot('picker');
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
assert.equal(await F(() => window.__fizz.P.tracks.filter((t) => t.used).length), 2, 'undo new project');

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
