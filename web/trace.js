// LeakD Env Logger - by Prostone - leakd.fr
'use strict';

const SIGNS = {
  START: 'start', END: 'end', GET: 'get', SET: 'set', CALL: 'call', RET: 'ret', HOOK: 'hook', CONNECT: 'connect', DISCONNECT: 'disconnect',
  ENTER: 'enter', LEAVE: 'leave', HTTP: 'http', ERROR: 'error', PRINT: 'print', WARN: 'warn', STR: 'str', LOAD: 'load', UNIMPL: 'unimpl',
  LIMIT: 'limit', OP: 'op', HINT: 'hint', USE: 'use', WINDOW: 'window', LIB: 'load', OTHER: 'other',
};
const NOTABLE = ['ERROR', 'LIMIT', 'HTTP', 'HOOK', 'LOAD', 'HINT', 'WARN', 'CONNECT'];
const STACK = ['ERROR', 'LIMIT', 'WARN', 'HTTP', 'HOOK', 'LOAD', 'LIB', 'HINT', 'USE', 'WINDOW', 'CONNECT', 'DISCONNECT', 'SET', 'PRINT', 'STR', 'CALL', 'RET', 'OP', 'ENTER', 'LEAVE', 'UNIMPL', 'OTHER', 'START', 'END', 'GET'];
const BAND = 32;

const parts = color => { const n = parseInt(color.slice(1), 16); return [n >> 16, n >> 8 & 255, n & 255]; };
const mixed = (color, other, share) => { const a = parts(color), b = parts(other); return '#' + a.map((v, i) => Math.round(v + (b[i] - v) * share).toString(16).padStart(2, '0')).join(''); };

function spanText(ms) {
  if (ms < 1000) return Math.round(ms) + ' ms';
  if (ms < 60000) return (ms / 1000).toFixed(ms < 10000 ? 2 : 1).replace(/\.?0+$/, '') + ' s';
  const s = Math.round(ms / 1000);
  return Math.floor(s / 60) + ' min' + (s % 60 ? ' ' + s % 60 + ' s' : '');
}

class RunBar {
  constructor(parts, hooks) {
    Object.assign(this, parts);
    this.hooks = hooks;
    this.data = null;
    this.names = [];
    this.hidden = new Set();
    this.lit = null;
    this.shade = new Map();
    this.span = null;
    this.at = 0;
    this.paths = new Map();
    this.colors = null;
    this.reveal = 1;
    this.stretch = 1;
    this.landing = 1;
    this.calm = matchMedia('(prefers-reduced-motion: reduce)');
    new ResizeObserver(() => { this.lay(); this.draw(); this.place(); }).observe(this.canvas);
    this.listen();
  }

  show(data, names) {
    const old = this.data, grown = old && data.live && old.live && data.lines >= old.lines && old.id === data.id;
    const settling = old && old.live && !data.live && old.id === data.id && data.lines >= old.lines;
    const before = this.scale, from = old ? old.lines : 0;
    this.data = data;
    this.names = names;
    this.canvas.setAttribute('aria-valuemax', String(Math.max(1, data.lines)));
    if (!grown && !settling) { this.at = 0; this.span = null; }
    this.lay();
    clearTimeout(this.repaint);
    if (this.still()) {
      this.reveal = this.stretch = this.landing = 1;
    } else if ((grown || settling) && from && before && this.scale) {
      const edge = this.xOf(from);
      this.stretch = data.lines > from ? Math.min(8, Math.max(1, (this.width - this.right - this.left) / Math.max(1, edge - this.left))) : 1;
      this.reveal = 1;
      this.landing = settling ? 0 : 1;
      this.animate();
    } else if (!data.live || data.lines) {
      this.reveal = this.landing = 0;
      this.stretch = 1;
      this.animate();
    }
    this.draw();
    this.place();
  }

// by LeakD
  clear() {
    this.data = null;
    this.span = null;
    this.scale = null;
    cancelAnimationFrame(this.frame);
    this.frame = 0;
    this.reveal = this.stretch = this.landing = 1;
    this.draw();
    this.place();
  }

  still() { return this.calm.matches; }

  animate() {
    if (this.frame) return;
    let last = performance.now();
    const step = now => {
      const passed = Math.min(50, now - last);
      last = now;
      const ease = (value, goal, ms) => {
        const next = goal + (value - goal) * Math.exp(-passed / (ms / 5));
        return Math.abs(next - goal) < .003 ? goal : next;
      };
      this.reveal = this.reveal < 1 ? Math.min(1, this.reveal + passed / 520) : 1;
      this.stretch = ease(this.stretch, 1, 420);
      if (this.reveal === 1 && this.landing < 1) this.landing = Math.min(1, this.landing + passed / 420);
      let busy = this.reveal < 1 || this.stretch !== 1 || this.landing < 1;
      for (const [kind, value] of this.shade) {
        const goal = this.goal(kind), next = ease(value, goal, 220);
        this.shade.set(kind, next);
        busy = busy || next !== goal;
      }
      this.draw();
      this.frame = busy ? requestAnimationFrame(step) : 0;
    };
    this.frame = requestAnimationFrame(step);
  }

  goal(kind) {
    if (this.hidden.has(kind)) return .1;
    return this.lit && this.lit !== kind && !this.hidden.has(this.lit) ? .22 : 1;
  }
  reshade() {
    if (!this.still() && document.documentElement.dataset.input !== 'keys') return this.animate();
    for (const kind of this.shade.keys()) this.shade.set(kind, this.goal(kind));
    this.draw();
  }
  setHidden(kinds) { this.hidden = new Set(kinds); this.reshade(); }
  point(kind) { if (this.lit !== kind) { this.lit = kind; this.reshade(); } }
  restyle() { this.colors = null; this.draw(); }

// Discord: prostone_hel - leakd.fr
  lay() {
    this.width = this.canvas.clientWidth;
    this.height = this.canvas.clientHeight;
    this.scale = null;
    const d = this.data;
    if (!d || !d.lines || !this.width) return;
    this.left = 0;
    this.right = d.live ? 3 : 0;
    const room = this.width - this.left - this.right;
    const wants = d.waits.map(([, , ms]) => Math.min(104, 12 + 13 * Math.log2(1 + ms / 1000 * 1.6)));
    const all = wants.reduce((a, b) => a + b, 0), fit = Math.min(1, room * .35 / (all || 1));
    this.starts = d.starts || d.trace.map((_, i) => Math.floor(i * d.lines / d.trace.length));
    this.folds = (d.folds || []).map(([slice, times]) => {
      const line = this.starts[slice], end = this.starts[slice + 1] ?? d.lines;
      return {slice, times, line, end, wide: Math.min(150, 36 + 9 * Math.log2(1 + times), room * (end - line) / d.lines)};
    });
    const pleats = this.folds.reduce((a, b) => a + b.wide, 0), press = Math.min(1, room * .45 / (pleats || 1));
    for (const fold of this.folds) fold.wide *= press;
    this.foldAt = new Map(this.folds.map(fold => [fold.slice, fold]));
    const gaps = d.waits.map(([line, from, ms], i) => ({line, end: line, from, ms, wide: wants[i] * fit, gap: true}));
    this.marks = [...gaps, ...this.folds].sort((a, b) => a.line - b.line || a.end - b.end);
    this.gaps = this.marks.filter(mark => mark.gap);
    const lines = d.lines - this.folds.reduce((n, fold) => n + fold.end - fold.line, 0);
    this.scale = (room - this.marks.reduce((n, mark) => n + mark.wide, 0)) / Math.max(1, lines);
    let x = this.left, line = 0;
    for (const mark of this.marks) {
      mark.x = x + (mark.line - line) * this.scale;
      x = mark.x + mark.wide;
      line = mark.end;
    }
    this.lines = lines;
    this.plan();
  }

  marksUpTo(line) {
    let low = 0, high = this.marks.length;
    while (low < high) {
      const middle = (low + high) >> 1;
      if (this.marks[middle].line <= line) low = middle + 1; else high = middle;
    }
    return low;
  }
  foldOf(line) {
    const mark = this.marks[this.marksUpTo(line) - 1];
    return mark && line < mark.end ? mark : null;
  }
  xOf(line) {
    const mark = this.marks[this.marksUpTo(line) - 1];
    if (!mark) return this.left + line * this.scale;
    if (line < mark.end) return mark.x + mark.wide * (line - mark.line) / (mark.end - mark.line);
    return mark.x + mark.wide + (line - mark.end) * this.scale;
  }
  endOf(line) {
    const fold = this.foldOf(line);
    return this.xOf(line) + (fold ? fold.wide / (fold.end - fold.line) : this.scale);
  }
  middleOf(line) { return (this.xOf(line) + this.endOf(line)) / 2; }
  under(x) {
    let from = this.left, line = 0;
    for (const mark of this.marks) {
      if (x < mark.x) break;
      if (x < mark.x + mark.wide)
        return mark.gap ? {line: Math.min(mark.line, this.data.lines - 1), gap: mark} : {line: Math.min(mark.end - 1, mark.line + Math.floor((x - mark.x) / mark.wide * (mark.end - mark.line)))};
      from = mark.x + mark.wide;
      line = mark.end;
    }
    return {line: Math.max(0, Math.min(this.data.lines - 1, line + Math.floor((x - from) / (this.scale || 1))))};
  }

// by LeakD - leakd.fr
  slices() { return this.data.trace.length; }
  sliceOf(line) {
    let low = 0, high = this.slices();
    while (low < high) {
      const middle = (low + high) >> 1;
      if (this.starts[middle] <= line) low = middle + 1; else high = middle;
    }
    return Math.max(0, low - 1);
  }
  firstOf(slice) { return this.starts[slice] ?? this.data.lines; }
  timeOf(line) {
    const d = this.data;
    if (line >= d.lines - 1) return d.duration;
    return d.times[this.sliceOf(line)];
  }

  plan() {
    const d = this.data, n = this.slices();
    this.blocks = [];
    const met = new Map();
    for (let i = 0; i < n; i++) {
      const from = this.firstOf(i), to = this.firstOf(i + 1), fold = this.foldAt.get(i), next = this.marks[this.marksUpTo(from)];
      const x = this.xOf(from), end = fold ? x + fold.wide : next && next.line <= to ? Math.min(next.x, x + (to - from) * this.scale) : x + (to - from) * this.scale;
      const slice = d.trace[i], layers = [];
      let total = 0;
      for (let k = 0; k < slice.length; k += 2) total += slice[k + 1];
      for (let k = 0; k < slice.length; k += 2) {
        const kind = this.names[slice[k]];
        layers.push({kind, share: slice[k + 1] / total});
        met.set(kind, (met.get(kind) || 0) + 1);
      }
      layers.sort((a, b) => STACK.indexOf(a.kind) - STACK.indexOf(b.kind));
      this.blocks.push({x, end: Math.max(end, x), from, layers, fold});
    }
    const wide = this.wide = this.scale * this.lines / Math.max(1, n - this.folds.length), leader = block => { if (block.fold) return null; const top = block.layers.reduce((a, b) => a && a.share >= b.share ? a : b, null); return top && top.share > (wide < 6 ? .7 : .99) ? top.kind : null; };
    this.cuts = [];
    for (let i = 0; i < n;) {
      const kind = leader(this.blocks[i]);
      let k = i + 1;
      while (wide < 15 && k < n && leader(this.blocks[k]) === kind && this.blocks[k].x - this.blocks[k - 1].end < .5) k++;
      const x = this.blocks[i].x, end = this.blocks[k - 1].end, room = end - x;
      if (kind && room >= 15) {
        const every = room > 420 ? Math.round(room / 260) : 1;
        for (let j = 0; j < every; j++) this.cuts.push({kind, x: x + room * (j + .5) / every, size: Math.max(11, Math.min(16, room - 5))});
      }
      i = k;
    }
    for (let i = 0; wide < 6 && i < n;) {
      let k = i + 1;
      if (this.blocks[i].fold) { i = k; continue; }
      while (k < n && !this.blocks[k].fold && this.blocks[k].x - this.blocks[k - 1].end < .5) k++;
      const x = this.blocks[i].x, room = this.blocks[k - 1].end - x, count = k - i, mean = new Map();
      for (let b = i; b < k; b++) for (const layer of this.blocks[b].layers) mean.set(layer.kind, (mean.get(layer.kind) || 0) + layer.share / count);
      let y = 0;
      for (const kind of STACK) {
        const share = mean.get(kind) || 0;
        let off = 0;
        for (let b = i; b < k; b++) off += Math.abs((this.blocks[b].layers.find(layer => layer.kind === kind)?.share || 0) - share) / count;
        if (room >= 70 && share * BAND >= 12 && share < .95 && off < .10)
          for (let j = 0, times = Math.ceil(room / 320); j < times; j++) this.cuts.push({kind, x: x + room * (j + .5) / times, y: (y + share / 2) * BAND, size: Math.min(14, Math.round(share * BAND) - 2)});
        y += share;
      }
      i = k;
    }
    if (wide < 15) for (const block of this.blocks) block.whole = this.cuts.some(cut => Math.abs(cut.x - block.end) < 11);
    this.studs = [];
    if (wide >= 15) return;
    const free = (x, room) => !this.studs.some(stud => Math.abs(stud.x - x) < room);
    const exact = d.firstError ?? -1;
    if (exact >= 0) this.studs.push({kind: 'ERROR', x: this.inside(this.middleOf(exact)), first: true});
    for (const kind of NOTABLE) {
      if (!met.has(kind) || (met.get(kind) > n * .4 && n > 40)) continue;
      for (const block of this.blocks) {
        if (block.fold?.wide > 40 || !block.layers.some(layer => layer.kind === kind)) continue;
        const x = this.inside((block.x + block.end) / 2);
        if (free(x, 40) && !this.cuts.some(cut => cut.kind === kind && Math.abs(cut.x - x) < 30)) this.studs.push({kind, x});
      }
    }
    this.cuts = this.cuts.filter(cut => free(cut.x, 22));
  }
  inside(x) { return Math.max(11, Math.min(this.width - 11, x)); }

// leakd.fr
  color(kind) {
    if (!this.colors) {
      this.colors = new Map();
      const style = getComputedStyle(this.canvas), read = name => style.getPropertyValue('--' + name).trim();
      for (const name of ['text', 'text-2', 'muted', 'ui']) this.colors.set(name, read(name));
      this.round = Number(read('bar-round'));
      this.gloss = Number(read('gloss'));
      for (const name of Object.keys(SIGNS)) {
        const key = {LIMIT: 'error', UNIMPL: 'warn', DISCONNECT: 'connect', RET: 'call', LIB: 'load'}[name] ?? name.toLowerCase();
        this.colors.set(name, read('k-' + key) || read('k-flow'));
      }
      this.lights = new Map();
    }
    return this.colors.get(kind);
  }

  enamel(ctx, kind) {
    const color = this.color(kind);
    if (!this.lights.has(kind)) {
      const fill = ctx.createLinearGradient(0, 0, 0, BAND);
      const g = this.gloss;
      fill.addColorStop(0, mixed(color, '#ffffff', .20 * g));
      fill.addColorStop(.16, mixed(color, '#ffffff', .05 * g));
      fill.addColorStop(.55, mixed(color, '#101216', .16 - .10 * g));
      fill.addColorStop(1, mixed(color, '#101216', .16 + .14 * g));
      this.lights.set(kind, {fill, ink: mixed(color, '#0c0d10', .80), rim: mixed(color, '#ffffff', .55 * g), deep: mixed(color, '#0c0d10', .52)});
    }
    return this.lights.get(kind);
  }

  sign(name) {
    if (!this.paths.has(name)) this.paths.set(name, new Path2D(document.querySelector('#g-' + name + ' path').getAttribute('d')));
    return this.paths.get(name);
  }
  put(ctx, name, x, y, size, color, weight = 1.5) {
    ctx.save();
    ctx.strokeStyle = color;
    ctx.lineCap = ctx.lineJoin = 'round';
    ctx.translate(this.snap(x - size / 2), this.snap(y - size / 2));
    ctx.scale(size / 16, size / 16);
    ctx.lineWidth = weight * 16 / size;
    ctx.stroke(this.sign(name));
    ctx.restore();
  }
  snap(x) { return Math.round(x * this.ratio) / this.ratio; }

// by Prostone
  strength(kind) {
    if (!this.shade.has(kind)) this.shade.set(kind, this.goal(kind));
    return this.shade.get(kind);
  }

  draw() {
    const {canvas, width, height} = this, ratio = this.ratio = devicePixelRatio || 1;
    if (!width || !height) return;
    const w = Math.round(width * ratio), h = Math.round(height * ratio);
    if (canvas.width !== w || canvas.height !== h) { canvas.width = w; canvas.height = h; }
    const ctx = canvas.getContext('2d');
    ctx.setTransform(ratio, 0, 0, ratio, 0, 0);
    ctx.clearRect(0, 0, width, height);
    this.color('text');
    const d = this.data, ready = d && d.lines && this.scale, edge = this.width - this.right;
    const move = x => this.left + (x - this.left) * this.stretch, front = this.left + (edge - this.left) * this.reveal;
    ctx.save();
    ctx.beginPath();
    ctx.roundRect(0, 0, width, BAND, this.round);
    ctx.clip();
    this.groove(ctx);
    if (ready) {
      this.band(ctx, move, front);
      this.pleats(ctx, move, front);
      this.waits(ctx, move, front);
      this.engrave(ctx, move, front);
    }
    ctx.restore();
    if (!ready) return;
    this.pins(ctx, move, front);
    this.clock(ctx, move, front);
    if (d.live) {
      ctx.fillStyle = this.color('text');
      ctx.beginPath();
      ctx.roundRect(width - 2, -1, 2, BAND + 2, 1);
      ctx.fill();
    }
  }

  groove(ctx) {
    ctx.fillStyle = 'rgb(8 9 11 / .55)';
    ctx.fillRect(0, 0, this.width, BAND);
    const shade = ctx.createLinearGradient(0, 0, 0, 7);
    shade.addColorStop(0, 'rgb(0 0 0 / .45)');
    shade.addColorStop(1, 'rgb(0 0 0 / 0)');
    ctx.fillStyle = shade;
    ctx.fillRect(0, 0, this.width, 7);
    ctx.fillStyle = 'rgb(255 255 255 / .06)';
    ctx.fillRect(0, BAND - 1 / this.ratio, this.width, 1 / this.ratio);
  }

// made by Prostone - leakd.fr
  band(ctx, move, front) {
    const hair = 1 / this.ratio, n = this.blocks.length;
    for (let i = 0; i < n; i++) {
      const block = this.blocks[i], x = this.snap(move(block.x));
      if (x >= front) break;
      const next = this.blocks[i + 1], joined = next && next.x - block.end < .5, room = move(block.end) - move(block.x), apart = room >= 6;
      let end = Math.min(this.snap(move(block.end)), front);
      if (apart && joined && !block.whole) end -= 1;
      if (end <= x) end = x + hair;
      let y = 0;
      for (const {kind, share} of block.layers) {
        const tall = BAND * share, {fill, rim, deep} = this.enamel(ctx, kind), top = this.snap(y), low = this.snap(y + tall);
        y += tall;
        ctx.globalAlpha = this.strength(kind);
        ctx.fillStyle = fill;
        ctx.fillRect(x, top, end - x, Math.max(low - top, hair));
        if (!apart || low - top < 5) continue;
        ctx.fillStyle = rim;
        ctx.fillRect(x, top, end - x, hair);
        ctx.globalAlpha *= .55;
        if (!i || !this.blocks[i - 1].whole) ctx.fillRect(x, top, hair, low - top);
        ctx.fillStyle = deep;
        if (!block.whole) ctx.fillRect(end - hair, top, hair, low - top);
        ctx.globalAlpha = this.strength(kind);
        ctx.fillRect(x, low - hair, end - x, hair);
      }
      if (apart) continue;
      if (!block.layers.length) continue;
      ctx.globalAlpha = this.strength(block.layers[0].kind);
      ctx.fillStyle = 'rgb(255 255 255 / .38)';
      ctx.fillRect(x, 0, end - x, hair);
      ctx.globalAlpha = this.strength(block.layers.at(-1).kind);
      ctx.fillStyle = 'rgb(8 9 12 / .45)';
      ctx.fillRect(x, BAND - hair, end - x, hair);
    }
    ctx.globalAlpha = 1;
  }

  pleats(ctx, move, front) {
    ctx.font = '600 11px ' + this.color('ui');
    ctx.textAlign = 'center';
    ctx.textBaseline = 'middle';
    for (const fold of this.folds) {
      const x = this.snap(move(fold.x)), end = this.snap(move(fold.x + fold.wide));
      if (end > front || end - x < 12) continue;
      const many = Math.max(2, Math.round((end - x) / 7)), each = (end - x) / many;
      for (let i = 0; i < many; i++) {
        const from = x + i * each, shade = ctx.createLinearGradient(from, 0, from + each, 0);
        shade.addColorStop(0, 'rgb(255 255 255 / .22)');
        shade.addColorStop(.18, 'rgb(255 255 255 / 0)');
        shade.addColorStop(.45, 'rgb(8 9 12 / 0)');
        shade.addColorStop(1, 'rgb(8 9 12 / .62)');
        ctx.fillStyle = shade;
        ctx.fillRect(from, 0, each, BAND);
      }
      const text = '×' + fold.times.toLocaleString('en-US'), wide = ctx.measureText(text).width + 14, middle = (x + end) / 2;
      if (wide > end - x - 4) continue;
      ctx.fillStyle = 'rgb(17 18 21 / .92)';
      ctx.beginPath();
      ctx.roundRect(middle - wide / 2, BAND / 2 - 9, wide, 18, 9);
      ctx.fill();
      ctx.fillStyle = this.color('text');
      ctx.fillText(text, middle, BAND / 2 + .5);
    }
  }

// LeakD Env Logger
  waits(ctx, move, front) {
    ctx.font = '11px ' + this.color('ui');
    ctx.textAlign = 'left';
    ctx.textBaseline = 'middle';
    for (const gap of this.gaps) {
      const x = move(gap.x), wide = gap.wide * this.stretch;
      if (x + wide / 2 > front) break;
      for (const [from, to] of [[x, x + 5], [x + wide, x + wide - 5]]) {
        const shade = ctx.createLinearGradient(from, 0, to, 0);
        shade.addColorStop(0, 'rgb(0 0 0 / .5)');
        shade.addColorStop(1, 'rgb(0 0 0 / 0)');
        ctx.fillStyle = shade;
        ctx.fillRect(Math.min(from, to), 0, 5, BAND);
      }
      const text = spanText(gap.ms), long = ctx.measureText(text).width, both = wide >= long + 28;
      const start = x + (wide - (both ? long + 18 : 14)) / 2;
      if (wide >= 18) this.put(ctx, 'wait', start + 7, BAND / 2, 14, this.color('muted'));
      if (both) {
        ctx.fillStyle = this.color('text-2');
        ctx.fillText(text, start + 18, BAND / 2 + .5);
      }
    }
  }

  engrave(ctx, move, front) {
    for (const cut of this.cuts) {
      const x = move(cut.x);
      if (x + 8 > front) continue;
      const {ink} = this.enamel(ctx, cut.kind);
      ctx.globalAlpha = this.strength(cut.kind) * .42;
      const weight = cut.size < 14 ? 1.25 : 1.5;
      const y = cut.y ?? BAND / 2;
      this.put(ctx, SIGNS[cut.kind], x, y + 1, cut.size, '#fff', weight);
      ctx.globalAlpha = this.strength(cut.kind) * .92;
      this.put(ctx, SIGNS[cut.kind], x, y, cut.size, ink, weight);
    }
    ctx.globalAlpha = 1;
  }

  pins(ctx, move, front) {
    const d = this.data, down = 1 - (1 - this.landing) ** 3;
    for (const stud of this.studs.slice().reverse()) {
      const x = this.snap(move(stud.x)), shown = Math.max(0, Math.min(1, (front - x) / 30)) * this.strength(stud.kind);
      if (shown <= 0) continue;
      const r = 9 * (.8 + .2 * down), y = BAND / 2, color = this.color(stud.kind);
      if (stud.first) {
        const at = this.snap(move(this.middleOf(d.firstError)) - 1);
        ctx.globalAlpha = shown;
        ctx.fillStyle = 'rgb(8 9 12 / .6)';
        ctx.fillRect(at - 1, 0, 4, BAND);
        ctx.fillStyle = color;
        ctx.fillRect(at, 0, 2, BAND);
      }
      ctx.globalAlpha = shown * down;
      ctx.save();
      ctx.shadowColor = 'rgb(0 0 0 / .55)';
      ctx.shadowBlur = 4 * this.ratio;
      ctx.shadowOffsetY = 1 * this.ratio;
      ctx.fillStyle = '#1a1b1f';
      ctx.beginPath();
      ctx.arc(x, y, r, 0, 7);
      ctx.fill();
      ctx.restore();
      const face = ctx.createLinearGradient(0, y - r, 0, y + r);
      face.addColorStop(0, '#2d2f35');
      face.addColorStop(1, '#17181b');
      ctx.fillStyle = face;
      ctx.beginPath();
      ctx.arc(x, y, r, 0, 7);
      ctx.fill();
      ctx.strokeStyle = color;
      ctx.lineWidth = 1;
      ctx.beginPath();
      ctx.arc(x, y, r - .5, 0, 7);
      ctx.stroke();
      this.put(ctx, SIGNS[stud.kind], x, y, 11, color, 1.25);
    }
    ctx.globalAlpha = 1;
    if (!d.supposed) return;
    ctx.fillStyle = this.color('HINT');
    let last = -9;
    for (let i = 0; i < this.slices(); i++) {
      if (!d.supposed[i]) continue;
      const block = this.blocks[i], x = move((block.x + block.end) / 2);
      if (x > front) break;
      if (x - last < 4) continue;
      last = x;
      ctx.beginPath();
      ctx.arc(x, BAND + 6, 1, 0, 7);
      ctx.fill();
    }
  }

// by LeakD
  clock(ctx, move, front) {
    const d = this.data, y = BAND + 18;
    ctx.font = '11px ' + this.color('ui');
    ctx.textBaseline = 'alphabetic';
    ctx.fillStyle = this.color('muted');
    ctx.textAlign = 'left';
    ctx.fillText('0 s', 0, y);
    const last = spanText(d.duration), wide = ctx.measureText(last).width;
    ctx.textAlign = 'right';
    if (front >= this.width - this.right) ctx.fillText(last, this.width, y);
    ctx.textAlign = 'center';
    let taken = 24, shown = '0 ms';
    const places = [1, 2, 3, 4, 5, 6, 7].map(k => this.width * k / 8).filter(x => !this.foldOf(this.under(x).line));
    for (const fold of this.folds) if (fold.wide > 40) places.push(fold.x + .5);
    for (const place of places.sort((a, b) => a - b)) {
      const {line, gap} = this.under(place);
      if (gap) continue;
      const x = move(this.xOf(line)), text = spanText(this.timeOf(line)), half = ctx.measureText(text).width / 2;
      if (x > front || text === shown || text === last || x - half < taken + 24 || x + half > this.width - wide - 24) continue;
      ctx.fillText(text, x, y);
      taken = x + half;
      shown = text;
    }
  }

  setView(view) { this.view = view; this.place(); }

  place() {
    const d = this.data, ready = d && this.scale && !d.live, {inView, before, after} = this;
    inView.hidden = !(ready && this.view && this.view[1] - this.view[0] < d.lines);
    if (!inView.hidden) {
      const from = this.xOf(this.view[0]), to = Math.max(from + 3, this.endOf(this.view[1] - 1));
      inView.style.width = to - from + 'px';
      inView.style.transform = 'translateX(' + from + 'px)';
    }
    before.hidden = after.hidden = !(ready && this.span);
    if (!before.hidden) {
      before.style.width = this.xOf(this.span[0]) + 'px';
      after.style.width = Math.max(0, this.width - this.endOf(this.span[1] - 1)) + 'px';
    }
    if (!ready) this.leave();
  }

  around(x) {
    const d = this.data, {line, gap} = this.under(x);
    if (gap) return {first: gap.line, end: Math.min(d.lines, gap.line + 1), gap, kinds: [], x: gap.x + gap.wide / 2};
    const reach = this.wide < 4 ? 3 : 0, here = this.sliceOf(line), fold = this.foldAt.get(here);
    let a = here, b = here;
    if (!fold) {
      const from = this.sliceOf(this.under(x - reach).line), to = this.sliceOf(this.under(x + reach).line);
      while (a > from && !this.foldAt.has(a - 1)) a--;
      while (b < to && !this.foldAt.has(b + 1)) b++;
    }
    const sums = new Map();
    for (let i = a; i <= b; i++)
      for (let k = 0; k < d.trace[i].length; k += 2) {
        const kind = this.names[d.trace[i][k]];
        sums.set(kind, (sums.get(kind) || 0) + d.trace[i][k + 1]);
      }
    const first = this.firstOf(a), end = b + 1 >= this.slices() ? d.lines : this.firstOf(b + 1);
    let supposed = 0;
    if (d.supposed) for (let i = a; i <= b; i++) supposed += d.supposed[i];
    return {first, end, supposed, line, fold, kinds: [...sums].sort((p, q) => q[1] - p[1]), x: (this.xOf(first) + this.endOf(end - 1)) / 2};
  }

// Discord: prostone_hel - leakd.fr
  describe(place) {
    const n = new Intl.NumberFormat('en-US');
    if (place.gap) return {head: 'Nothing for ' + spanText(place.gap.ms), rest: ', from ' + spanText(place.gap.from) + ', before line ' + n.format(place.gap.line + 1)};
    if (place.fold) return {head: 'The same ' + n.format(place.fold.times) + ' more time' + (place.fold.times === 1 ? '' : 's'),
      rest: ', from ' + spanText(this.timeOf(place.first)) + ' to ' + spanText(this.timeOf(place.end)) + ', lines ' + n.format(place.first + 1) + ' to ' + n.format(place.end)};
    const one = place.end - place.first <= 1;
    return {head: one ? 'Line ' + n.format(place.first + 1) : 'Lines ' + n.format(place.first + 1) + ' to ' + n.format(place.end), rest: ', at ' + spanText(this.timeOf(place.first))};
  }

  tell(place) {
    const {tip, cursor} = this, {head, rest} = this.describe(place);
    const hold = () => { tip.style.transform = 'translateX(' + Math.max(0, Math.min(place.x - tip.offsetWidth / 2, this.width - tip.offsetWidth)) + 'px)'; };
    const title = document.createElement('div'), bold = document.createElement('b');
    bold.textContent = head;
    title.append(bold, rest);
    const parts = [title], one = place.kinds.length && place.end - place.first === 1;
    if (one) {
      const line = document.createElement('code'), kind = place.kinds[0][0];
      line.append(this.hooks.sign(SIGNS[kind], 'k-' + kind), kind);
      parts.push(line);
      const ticket = this.ticket = {};
      this.hooks.lineText(place.first).then(text => {
        if (ticket !== this.ticket || !text || tip.hidden) return;
        line.lastChild.textContent = text;
        hold();
      });
    } else if (place.kinds.length) {
      const list = document.createElement('ul');
      for (const [kind, n] of place.kinds.slice(0, 8)) {
        const item = document.createElement('li');
        item.append(this.hooks.sign(SIGNS[kind], 'k-' + kind), n.toLocaleString('en-US') + ' ' + kind);
        list.append(item);
      }
      if (place.supposed) {
        const item = document.createElement('li');
        item.append(this.hooks.sign('supposed', 'k-HINT'), 'made up');
        list.append(item);
      }
      parts.push(list);
    }
    if (!one) this.ticket = null;
    tip.replaceChildren(...parts);
    tip.hidden = cursor.hidden = false;
    cursor.style.transform = 'translateX(' + place.x + 'px)';
    hold();
    this.canvas.setAttribute('aria-valuenow', String(place.first + 1));
    this.canvas.setAttribute('aria-valuetext', head + rest + (place.kinds.length ? ': ' + place.kinds.slice(0, 5).map(([kind, count]) => (place.end - place.first > 1 ? count + ' ' : '') + kind).join(', ') : ''));
  }

// by LeakD - leakd.fr
  leave() {
    this.ticket = null;
    this.tip.hidden = this.cursor.hidden = true;
  }

  whole(first, end) {
    return [this.foldOf(first)?.line ?? first, this.foldOf(end - 1)?.end ?? end];
  }
  setSpan(span) {
    this.span = span;
    this.place();
  }

  listen() {
    const {canvas} = this;
    const xOf = event => Math.max(0, Math.min(this.width, event.clientX - canvas.getBoundingClientRect().left));
    const ready = () => this.data && this.scale && !this.data.live;
    let down = null;
    canvas.addEventListener('pointermove', event => {
      if (!ready()) return;
      const x = xOf(event);
      this.at = this.under(x).line;
      if (down !== null && Math.abs(x - down.x) > 4) down.moved = true;
      if (down !== null && down.moved) {
        const a = this.under(Math.min(x, down.x)).line, b = this.under(Math.max(x, down.x)).line;
        this.setSpan(this.whole(a, b + 1));
      }
      this.tell(this.around(x));
    });
    canvas.addEventListener('pointerleave', () => { if (down === null) this.leave(); });
    canvas.addEventListener('pointerdown', event => {
      if (!ready() || event.button) return;
      down = {x: xOf(event), moved: false};
      canvas.setPointerCapture(event.pointerId);
    });
    canvas.addEventListener('pointercancel', () => { down = null; });
    canvas.addEventListener('pointerup', event => {
      if (down === null || !ready()) return;
      const {moved} = down;
      down = null;
      if (moved) this.hooks.select(this.span);
      else this.go(this.around(xOf(event)));
    });
    canvas.addEventListener('keydown', event => {
      if (!ready()) return;
      const d = this.data, big = Math.max(1, Math.round(d.lines / 10));
      const step = Math.max(1, Math.round(4 / this.scale));
      const move = {ArrowRight: step, ArrowUp: step, ArrowLeft: -step, ArrowDown: -step, PageUp: big, PageDown: -big}[event.key];
      if (event.key === 'Enter') { event.preventDefault(); return this.go(this.around(this.middleOf(this.at))); }
      if (event.key === 'Escape' && this.span) { event.stopPropagation(); this.anchor = undefined; return this.hooks.select(null); }
      let to = event.key === 'Home' ? 0 : event.key === 'End' ? d.lines - 1 : move === undefined ? null : this.at + move;
      if (to === null) return;
      event.preventDefault();
      to = Math.max(0, Math.min(d.lines - 1, to));
      const inside = this.foldOf(this.at);
      if (move > 0) {
        if (inside) to = Math.min(d.lines - 1, Math.max(to, inside.end));
        const next = this.folds.find(fold => fold.line > this.at && fold.line < to);
        if (next) to = next.line;
      } else if (move < 0) {
        if (inside) to = Math.max(0, Math.min(to, inside.line - 1));
        const next = this.folds.findLast(fold => fold.end <= this.at && fold.end > to + 1);
        if (next) to = next.line;
      }
      if (event.shiftKey) {
        if (this.anchor === undefined || !this.span) this.anchor = this.at;
        this.at = to;
        this.setSpan(this.whole(Math.min(this.anchor, to), Math.max(this.anchor, to) + 1));
        clearTimeout(this.selecting);
        this.selecting = setTimeout(() => this.hooks.select(this.span), 250);
      } else {
        this.anchor = undefined;
        this.at = to;
      }
      this.tell(this.around(this.middleOf(this.at)));
    });
    canvas.addEventListener('blur', () => this.leave());
  }

// leakd.fr
  go(place) {
    const kind = NOTABLE.find(name => !this.hidden.has(name) && place.kinds.some(([other]) => other === name));
    this.hooks.jump(place.first, place.end, kind);
  }
}
