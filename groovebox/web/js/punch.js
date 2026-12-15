// Punch-in FX pads: hold a pad to engage its effect, slide the finger to play it like an XY pad.
// Movement is relative to where the finger lands: the pad starts at its musical default (PUNCH[i].init)
// and the whole FX area maps to the full 0..1 range on each axis. Several pads can be held at once.
import { PUNCH, clamp01 } from './params.js';

// effect families -> colour
const FAMILY = ['#36c5ff', '#36c5ff', '#b26bff', '#b26bff',
  '#ff8a3d', '#ff8a3d', '#ff8a3d', '#ff8a3d',
  '#2ee6c9', '#2ee6c9', '#b26bff', '#2ee6c9',
  '#ff4d6d', '#ff4d6d', '#c6f432', '#ffc83d'];

export class PunchPads {
  // post(msg) sends to the engine
  constructor(wrap, post) {
    this.wrap = wrap;
    this.post = post;
    this.grid = wrap.querySelector('#fx');
    this.xy = wrap.querySelector('#xy');
    this.act = new Map(); // pointerId -> { i, x0, y0, sx, sy, x, y, dot }
    this.order = []; // most recent last
    this.pads = PUNCH.map((p, i) => {
      const e = document.createElement('div');
      e.className = 'fxpad';
      e.style.setProperty('--c', FAMILY[i]);
      e.innerHTML = `<span class="fxn">${p.name}</span><span class="fxa">${p.x} · ${p.y}</span>`;
      e.dataset.i = i;
      e.addEventListener('pointerdown', (ev) => this.down(ev, i));
      e.addEventListener('pointermove', (ev) => this.move(ev));
      e.addEventListener('pointerup', (ev) => this.up(ev));
      e.addEventListener('pointercancel', (ev) => this.up(ev));
      e.addEventListener('lostpointercapture', (ev) => this.up(ev));
      this.grid.appendChild(e);
      return e;
    });
    this.xy.innerHTML = '<div class="xyl"></div><div class="xyn"></div><div class="xyx"></div><div class="xyy"></div>';
    this.lbl = { name: this.xy.querySelector('.xyn'), x: this.xy.querySelector('.xyx'), y: this.xy.querySelector('.xyy') };
  }

  down(e, i) {
    e.preventDefault();
    if (this.act.has(e.pointerId)) return;
    // the same pad held by two fingers: the newer finger takes over
    for (const [pid, a] of this.act) if (a.i === i) this.release(pid);
    try { this.pads[i].setPointerCapture(e.pointerId); } catch { /* ignore */ }
    const [x, y] = PUNCH[i].init;
    const dot = document.createElement('i');
    dot.className = 'xyd';
    dot.style.setProperty('--c', FAMILY[i]);
    this.xy.appendChild(dot);
    const a = { i, sx: e.clientX, sy: e.clientY, x0: x, y0: y, x, y, dot };
    this.act.set(e.pointerId, a);
    this.order.push(e.pointerId);
    this.pads[i].classList.add('on');
    this.post({ t: 'fx', i, on: true, x, y });
    if (navigator.vibrate) navigator.vibrate(8);
    this.draw();
  }

  move(e) {
    const a = this.act.get(e.pointerId);
    if (!a) return;
    const r = this.wrap.getBoundingClientRect();
    const x = clamp01(a.x0 + (e.clientX - a.sx) / (r.width * 0.9));
    const y = clamp01(a.y0 - (e.clientY - a.sy) / (r.height * 0.9));
    if (x === a.x && y === a.y) return;
    a.x = x; a.y = y;
    this.post({ t: 'fx', i: a.i, on: true, x, y });
    this.draw();
  }

  up(e) {
    if (this.act.has(e.pointerId)) this.release(e.pointerId);
  }

  release(pid) {
    const a = this.act.get(pid);
    this.act.delete(pid);
    this.order = this.order.filter((p) => p !== pid);
    a.dot.remove();
    if (![...this.act.values()].some((b) => b.i === a.i)) {
      this.pads[a.i].classList.remove('on');
      this.post({ t: 'fx', i: a.i, on: false, x: a.x, y: a.y });
    }
    this.draw();
  }

  releaseAll() {
    for (const pid of [...this.act.keys()]) this.release(pid);
  }

  draw() {
    if (!this.act.size) { this.xy.hidden = true; return; }
    this.xy.hidden = false;
    for (const a of this.act.values()) {
      a.dot.style.left = `${a.x * 100}%`;
      a.dot.style.top = `${(1 - a.y) * 100}%`;
    }
    const a = this.act.get(this.order[this.order.length - 1]);
    const p = PUNCH[a.i];
    this.xy.style.setProperty('--c', FAMILY[a.i]);
    this.lbl.name.textContent = this.act.size > 1 ? [...this.act.values()].map((b) => PUNCH[b.i].name).join(' + ') : p.name;
    this.lbl.x.textContent = `${p.x} ${p.fx(a.x)} →`;
    this.lbl.y.textContent = `${p.y} ${p.fy(a.y)} ↑`;
  }
}
