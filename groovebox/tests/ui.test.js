// Browser test: loads the app in a landscape phone viewport, drives the main gestures.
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

const browser = await chromium.launch({ args: ['--autoplay-policy=no-user-gesture-required'] });
const ctx = await browser.newContext({ viewport: { width: 780, height: 360 }, deviceScaleFactor: shots ? 2 : 1, hasTouch: true, isMobile: true });
const page = await ctx.newPage();
const errors = [];
page.on('pageerror', (e) => errors.push(String(e)));
page.on('console', (m) => { if (m.type() === 'error') errors.push(m.text()); });
await page.goto(`http://localhost:${port}/index.html`);
await page.waitForFunction(() => window.__fizz && window.__fizz.eng.ready, null, { timeout: 10000 });

// first run shows help
await page.waitForSelector('#overlay .help', { timeout: 3000 });
if (shots) await page.screenshot({ path: `${shots}/help.png` });
await page.tap('#sheet .row2 .btn');
assert.ok(await page.isHidden('#overlay'));

// layout fits: nothing overflows the viewport
const over = await page.evaluate(() => [...document.querySelectorAll('#app *')].filter((e) => {
  const r = e.getBoundingClientRect(); return r.width && (r.right > innerWidth + 1 || r.bottom > innerHeight + 1);
}).map((e) => e.id || e.className).slice(0, 5));
assert.deepEqual(over, [], 'no overflow');
// touch targets
const small = await page.evaluate(() => [...document.querySelectorAll('.btn, .pad, .cell, .tile, .tab')].filter((e) => {
  const r = e.getBoundingClientRect(); return r.width && (r.height < 24 || r.width < 24);
}).map((e) => e.className));
assert.deepEqual(small, [], 'touch targets >= 24px');

// play -> engine reports step events
await page.tap('#play');
await page.waitForTimeout(1200);
const ph = await page.evaluate(() => document.querySelectorAll('#grid .cell.ph').length);
assert.equal(ph, 1, 'playhead visible');
if (shots) await page.screenshot({ path: `${shots}/seq.png` });

// tap a step toggles it
const before = await page.evaluate(() => window.__fizz.P.tracks[0].steps[2].on);
await page.tap('#grid .cell:nth-child(3)');
assert.equal(await page.evaluate(() => window.__fizz.P.tracks[0].steps[2].on), before ? 0 : 1);

// long press selects step, drag a tile locks it
const cell = await page.$('#grid .cell:nth-child(6)');
const b = await cell.boundingBox();
await page.mouse.move(b.x + b.width / 2, b.y + b.height / 2);
await page.mouse.down();
await page.waitForTimeout(500);
await page.mouse.up();
assert.equal(await page.evaluate(() => document.querySelector('.tab.step') !== null), true, 'step tab');
await page.tap('.tab:nth-child(2)'); // OSC page
const tile = await (await page.$('#panel .tile')).boundingBox();
await page.mouse.move(tile.x + tile.width / 2, tile.y + tile.height / 2);
await page.mouse.down();
await page.mouse.move(tile.x + tile.width / 2, tile.y + tile.height / 2 - 10, { steps: 2 });
await page.mouse.move(tile.x + tile.width / 2, tile.y + tile.height / 2 - 60, { steps: 5 });
await page.mouse.up();
const lock = await page.evaluate(() => window.__fizz.P.tracks[0].steps[5].locks);
assert.ok(lock && typeof lock[0] === 'number', 'p-lock written');
if (shots) await page.screenshot({ path: `${shots}/lock.png` });

// GEN tab on FM track; dice changes notes; undo restores
await page.tap('.pad:nth-child(9)');
await page.tap('.tab.gen');
if (shots) await page.screenshot({ path: `${shots}/gen.png` });
const snap = await page.evaluate(() => JSON.stringify(window.__fizz.P.tracks[8].steps));
await page.tap('#dice');
const after = await page.evaluate(() => JSON.stringify(window.__fizz.P.tracks[8].steps));
assert.notEqual(after, snap);
await page.tap('#undo');
assert.equal(await page.evaluate(() => JSON.stringify(window.__fizz.P.tracks[8].steps)), snap, 'undo');

// freeze protects steps from dice
await page.tap('#freeze');
await page.tap('#grid .cell:nth-child(1)');
await page.tap('#freeze');
const f0 = await page.evaluate(() => JSON.stringify(window.__fizz.P.tracks[8].steps[0]));
for (let i = 0; i < 5; i++) await page.tap('#dice');
assert.equal(await page.evaluate(() => JSON.stringify(window.__fizz.P.tracks[8].steps[0])), f0, 'frozen kept');

// preset browser
await page.tap('#presetBtn');
if (shots) await page.screenshot({ path: `${shots}/browser.png` });
await page.tap('.cats .btn:has-text("Leads")');
await page.tap('.plist .btn:has-text("Squelch")');
await page.tap('#sheet h2 .btn:has-text("✕")');
assert.equal(await page.evaluate(() => window.__fizz.P.tracks[8].preset), 'Squelch');

// switch a drum track to FM via browser and back
await page.tap('.pad:nth-child(16)');
await page.tap('#presetBtn');
await page.tap('.cats .btn:has-text("Bells")');
await page.tap('.plist .btn:first-child');
await page.tap('#sheet h2 .btn:has-text("✕")');
assert.equal(await page.evaluate(() => window.__fizz.P.tracks[15].type), 1);

// track tab: length 128 + minimap pages
await page.tap('.tab:has-text("TRACK")');
if (shots) await page.screenshot({ path: `${shots}/track.png` });
await page.tap('#panel .btn:has-text("×2 LEN")');
await page.tap('#panel .btn:has-text("×2 LEN")');
await page.tap('#panel .btn:has-text("×2 LEN")');
assert.equal(await page.evaluate(() => window.__fizz.P.tracks[15].length), 128);

// new groove + mixer
await page.tap('#groove');
await page.tap('#views .btn[data-v=mix]');
await page.waitForTimeout(400);
if (shots) await page.screenshot({ path: `${shots}/mix.png` });
await page.tap('.strip:nth-child(1) .btn:has-text("M")');
assert.equal(await page.evaluate(() => window.__fizz.P.tracks[0].mute), true);
await page.tap('#views .btn[data-v=seq]');

// evolve runs at loop ends without errors
await page.evaluate(() => { window.__fizz.P.tracks.forEach((t) => (t.gen.mutate = 1)); });
await page.waitForTimeout(2500);

// autosave survives reload
await page.waitForTimeout(800);
const saved = await page.evaluate(() => JSON.stringify(window.__fizz.P.tracks.map((t) => t.preset)));
await page.reload();
await page.waitForFunction(() => window.__fizz && window.__fizz.eng.ready);
assert.equal(await page.evaluate(() => JSON.stringify(window.__fizz.P.tracks.map((t) => t.preset))), saved, 'autosave');
assert.ok(await page.isHidden('#overlay'), 'help only once');

assert.deepEqual(errors, [], 'no console errors');
console.log('ALL UI TESTS PASSED');
await browser.close();
server.close();
