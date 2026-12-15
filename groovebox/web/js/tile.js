// Touch "tile": a value control you drag up/right to raise and down/left to lower.
// Tap cycles enum options; double-tap resets a continuous value (or removes a p-lock).
import { clamp01, enumIndex } from './params.js';

const DOUBLE_MS = 330;
const MOVE_PX = 7;

export class Tile {
  // optional global listener (label, valueText) while a tile is being touched
  static hook = null;
  // o: { label, get, set(v), fmt(v), def, n, begin(), end(), reset(), state(), die:{get,toggle}, range(px), cls }
  constructor(o, el) {
    this.o = o;
    this.el = el || document.createElement('div');
    this.el.classList.add('tile');
    if (o.cls) this.el.classList.add(...o.cls.split(' '));
    if (o.n && o.n <= 8) this.el.classList.add('enum');
    this.el.innerHTML = '<div class="bar"></div><div class="lb"></div><div class="vl"></div>';
    this.bar = this.el.firstChild;
    this.lb = this.el.children[1];
    this.vl = this.el.children[2];
    this.lb.textContent = o.label;
    if (o.die) {
      this.dieEl = document.createElement('div');
      this.dieEl.className = 'die';
      this.dieEl.textContent = '🎲';
      this.el.appendChild(this.dieEl);
      this.dieEl.addEventListener('pointerdown', (e) => {
        e.stopPropagation();
        o.die.toggle();
        this.refresh();
      });
    }
    this.pid = null;
    this.lastTap = 0;
    this.el.addEventListener('pointerdown', (e) => this.down(e));
    this.el.addEventListener('pointermove', (e) => this.move(e));
    this.el.addEventListener('pointerup', (e) => this.up(e, false));
    this.el.addEventListener('pointercancel', (e) => this.up(e, true));
    this.refresh();
  }
  down(e) {
    if (this.pid !== null) return;
    this.pid = e.pointerId;
    try { this.el.setPointerCapture(e.pointerId); } catch { /* ignore */ }
    this.x0 = e.clientX; this.y0 = e.clientY;
    this.v0 = this.o.get();
    this.moved = false;
    this.began = false;
    this.el.classList.add('active');
    if (Tile.hook) Tile.hook(this.lb.textContent, this.vl.textContent);
  }
  move(e) {
    if (e.pointerId !== this.pid) return;
    const dx = e.clientX - this.x0, dy = e.clientY - this.y0;
    if (!this.moved) {
      if (Math.hypot(dx, dy) < MOVE_PX) return;
      this.moved = true;
      // start measuring from here so the value does not jump
      this.x0 = e.clientX; this.y0 = e.clientY;
      if (this.o.begin) this.o.begin();
      this.began = true;
      return;
    }
    const d = dx - dy;
    const o = this.o;
    let v;
    if (o.n) {
      const per = Math.max(4, Math.min(30, 420 / o.n));
      const i0 = enumIndex(this.v0, o.n);
      const i = Math.max(0, Math.min(o.n - 1, i0 + Math.round(d / per)));
      v = (i + 0.5) / o.n;
    } else {
      v = clamp01(this.v0 + d / (o.range || 260));
    }
    if (v !== o.get()) { o.set(v); this.refresh(); }
  }
  up(e, cancel) {
    if (e.pointerId !== this.pid) return;
    this.pid = null;
    this.el.classList.remove('active');
    const o = this.o;
    if (!this.moved && !cancel) {
      const now = performance.now();
      if (o.n && o.n <= 8 && !o.noCycle) {
        if (o.begin) o.begin();
        const i = (enumIndex(o.get(), o.n) + 1) % o.n;
        o.set((i + 0.5) / o.n);
        if (o.end) o.end();
      } else if (now - this.lastTap < DOUBLE_MS) {
        if (o.begin) o.begin();
        if (o.reset) o.reset(); else if (o.def !== undefined) o.set(o.def);
        if (o.end) o.end();
        this.lastTap = 0;
      } else {
        this.lastTap = now;
        if (o.tap) o.tap();
      }
      this.refresh();
      if (Tile.hook) Tile.hook(this.lb.textContent, this.vl.textContent);
      return;
    }
    if (this.began && o.end) o.end();
  }
  refresh() {
    const o = this.o;
    const v = o.get();
    const f = o.n ? (o.n === 1 ? 1 : enumIndex(v, o.n) / (o.n - 1)) : v;
    this.el.style.setProperty('--v', f.toFixed(4));
    const txt = o.fmt(v);
    this.vl.textContent = txt;
    if (this.pid !== null && Tile.hook) Tile.hook(this.lb.textContent, txt);
    const st = o.state ? o.state() : '';
    this.el.classList.toggle('lock', st === 'lock');
    this.el.classList.toggle('ghost', st === 'ghost');
    if (this.dieEl) this.dieEl.classList.toggle('on', o.die.get());
  }
}
