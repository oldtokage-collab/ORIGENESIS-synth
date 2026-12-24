// ORIGENESIS Web Editor — Image Filter CURVE editor (v0.99.7, devdocs/v0.99.7/CURVE_PLAN.md 6).
// A hand-drawn frequency curve: 20 Hz .. 20 kHz across (log), +12 .. -24 dB up,
// 2..16 points joined by a monotone cubic (the same function as the device's
// engine/proc/curve_shape.h curveDb(), mirrored 1:1 below).
// Drag a point (Shift: fine), double-tap / double-click empty space to add,
// long-press / right-click a point to delete; + Point, − Delete, FLAT, Undo (30),
// HOLD C4. Edits go to POST /api/curve/edit ("set"): the device changes the
// playing patch in place (CurveSet events), the sounding notes go on.
(() => {
  'use strict';

  const MIN_DB = -24, MAX_DB = 12, MAX_POINTS = 16, MIN_GAP = 1 / 256;
  const LOW_HZ = 20, HIGH_HZ = 20000, SHIFT_OCT = 4;
  const MAX_UNDO = 30;
  const themePal = () => (window.OGTheme ? window.OGTheme.current() : {
    ch: ['#FF4D5E', '#3DDC84', '#5B8CFF'], vizBg: '#0B0E15', text3: '#6B7488',
    line: '#1A1F2B', line2: '#2A3142', text2: '#8B95AC', highlight: '#FFFFFF', glowMult: 1,
  });
  let CH_COLORS = themePal().ch;
  const CH_NAMES = ['A', 'B', 'C'];

  const FALLBACK = {
    'web.curve_title': 'IMG FLT CURVE',
    'web.curve_hint': 'Drag a point (Shift: fine) · Double-click to add · Right-click / long-press to delete',
    'web.curve_hint_mobile': 'Drag a point · Double-tap to add · Long-press to delete',
    'web.curve_add_pt': '+ Point',
    'web.curve_del_pt': '− Delete',
    'web.curve_flat': 'FLAT',
    'web.curve_flat_ask': 'FLAT again: every point to 0 dB',
    'web.curve_undo': 'Undo',
    'web.curve_hold_c4': 'HOLD C4',
    'web.curve_close': 'Close',
    'web.curve_point': 'POINT',
    'web.curve_freq': 'FREQ (Hz)',
    'web.curve_level': 'LEVEL (dB)',
    'web.curve_full': 'The curve has 16 points (the most)',
    'web.curve_ends': 'The two end points stay (20 Hz and 20 kHz)',
    'web.curve_not_curve': 'This slot is not an Image Filter with SOURCE CURVE',
    'web.curve_acts': 'SHIFT {0} · DEPTH {1}',
  };

  const C = {
    deps: null,
    open: false,
    ch: 0,
    slot: 0,
    st: null,          // the last /api/curve/state
    pts: [],           // [{x, db}]
    sel: 0,
    undo: [],
    drag: null,        // {idx, startX, startY, x0, db0, moved, fine}
    longTimer: null,
    lastTap: { t: 0, x: 0, y: 0 },
    sending: false,
    pending: null,
    flatAsk: false,
    noteHeld: false,
    root: null,
  };

  function tr(key, args = []) {
    if (C.deps && C.deps.t) {
      const s = C.deps.t(key, args);
      if (s && s !== key) return s;
    }
    let s = FALLBACK[key] || key;
    args.forEach((a, i) => { s = s.replaceAll(`{${i}}`, String(a)); });
    return s;
  }

  const clamp = (v, lo, hi) => Math.max(lo, Math.min(hi, v));
  const roundDb = (db) => clamp(Math.round(db * 10) / 10, MIN_DB, MAX_DB);
  const xToHz = (x) => LOW_HZ * Math.pow(HIGH_HZ / LOW_HZ, x);
  const hzToX = (hz) => Math.log(Math.max(hz, 1e-6) / LOW_HZ) / Math.log(HIGH_HZ / LOW_HZ);
  const shiftX = (s) => s * SHIFT_OCT / Math.log2(HIGH_HZ / LOW_HZ);

  function hexAlpha(hex, a) {
    const h = hex.replace('#', '');
    return `rgba(${parseInt(h.slice(0, 2), 16)},${parseInt(h.slice(2, 4), 16)},${parseInt(h.slice(4, 6), 16)},${a})`;
  }

  function fmtHz(hz) {
    if (hz >= 10000) return `${(hz / 1000).toFixed(1)} kHz`;
    if (hz >= 1000) return `${(hz / 1000).toFixed(2)} kHz`;
    return `${Math.round(hz)} Hz`;
  }

  // --- curveDb(): engine/proc/curve_shape.h, 1:1 ---------------------------------
  function curveDb(pts, x) {
    const n = pts.length;
    if (n <= 0) return 0;
    if (n === 1 || x <= pts[0].x) return pts[0].db;
    if (x >= pts[n - 1].x) return pts[n - 1].db;
    let k = 0;
    while (k < n - 2 && x > pts[k + 1].x) ++k;
    const secant = (i) => {
      const h = pts[i + 1].x - pts[i].x;
      return h > 0 ? (pts[i + 1].db - pts[i].db) / h : 0;
    };
    const tangent = (i) => {
      if (i === 0) return secant(0);
      if (i === n - 1) return secant(n - 2);
      const d0 = secant(i - 1), d1 = secant(i);
      if (d0 * d1 <= 0) return 0;
      const h0 = pts[i].x - pts[i - 1].x, h1 = pts[i + 1].x - pts[i].x;
      const w1 = 2 * h1 + h0, w2 = h1 + 2 * h0;
      return (w1 + w2) / (w1 / d0 + w2 / d1);
    };
    const x0 = pts[k].x, x1 = pts[k + 1].x, h = x1 - x0;
    if (h <= 0) return pts[k + 1].db;
    const t = (x - x0) / h, t2 = t * t, t3 = t2 * t;
    const y0 = pts[k].db, y1 = pts[k + 1].db, m0 = tangent(k), m1 = tangent(k + 1);
    const v = (2 * t3 - 3 * t2 + 1) * y0 + (t3 - 2 * t2 + t) * h * m0 + (-2 * t3 + 3 * t2) * y1 + (t3 - t2) * h * m1;
    return clamp(v, Math.min(y0, y1), Math.max(y0, y1));
  }
  function bandDb(pts, hz, shift, depth) {
    return clamp(depth * curveDb(pts, hzToX(hz) - shiftX(shift)), MIN_DB, MAX_DB);
  }

  // --- DOM ---------------------------------------------------------------------
  function el(tag, cls, text) {
    const e = document.createElement(tag);
    if (cls) e.className = cls;
    if (text !== undefined) e.textContent = text;
    return e;
  }

  function build() {
    if (C.root) return;
    const bg = el('div', 'modal-bg hidden curve-modal');
    bg.id = 'curveModal';
    const card = el('div', 'modal-card curve-card');
    const head = el('div', 'modal-head');
    const title = el('div', 'curve-title');
    title.id = 'curveTitle';
    const closeB = el('button', 'btn btn-sm');
    closeB.type = 'button';
    closeB.id = 'curveClose';
    closeB.onclick = close;
    head.append(title, closeB);
    const wrap = el('div', 'curve-canvas-wrap');
    const cv = el('canvas', 'curve-canvas');
    cv.id = 'curveCanvas';
    wrap.appendChild(cv);
    const hint = el('div', 'curve-hint');
    hint.id = 'curveHint';
    const bar = el('div', 'curve-bar');
    const mk = (id, cls) => { const b = el('button', cls || 'btn btn-sm'); b.type = 'button'; b.id = id; bar.appendChild(b); return b; };
    mk('curveAdd').onclick = addAfterSelected;
    mk('curveDel').onclick = () => deletePoint(C.sel);
    mk('curveFlat').onclick = flat;
    mk('curveUndo').onclick = doUndo;
    mk('curveHold', 'btn btn-sm pri').onclick = toggleHold;
    const insp = el('div', 'curve-insp');
    const ptLab = el('span', 'curve-insp-pt');
    ptLab.id = 'curvePtLab';
    const fLab = el('label', 'curve-insp-field');
    const fT = el('span');
    fT.id = 'curveFreqLab';
    const fIn = el('input');
    fIn.id = 'curveFreq';
    fIn.type = 'number'; fIn.min = String(LOW_HZ); fIn.max = String(HIGH_HZ); fIn.step = '1';
    fLab.append(fT, fIn);
    const dLab = el('label', 'curve-insp-field');
    const dT = el('span');
    dT.id = 'curveDbLab';
    const dIn = el('input');
    dIn.id = 'curveDb';
    dIn.type = 'number'; dIn.min = String(MIN_DB); dIn.max = String(MAX_DB); dIn.step = '0.1';
    dLab.append(dT, dIn);
    const acts = el('span', 'curve-insp-acts');
    acts.id = 'curveActs';
    insp.append(ptLab, fLab, dLab, acts);
    card.append(head, wrap, hint, bar, insp);
    bg.appendChild(card);
    document.body.appendChild(bg);
    C.root = bg;

    fIn.addEventListener('change', () => {
      const hz = Number(fIn.value);
      if (!Number.isFinite(hz) || C.sel <= 0 || C.sel >= C.pts.length - 1) { renderInspector(); return; }
      pushUndo();
      C.pts[C.sel].x = clampX(C.sel, hzToX(hz));
      commit(true);
    });
    dIn.addEventListener('change', () => {
      const db = Number(dIn.value);
      if (!Number.isFinite(db)) { renderInspector(); return; }
      pushUndo();
      C.pts[C.sel].db = roundDb(db);
      commit(true);
    });
    cv.addEventListener('pointerdown', onDown);
    cv.addEventListener('pointermove', onMove);
    cv.addEventListener('pointerup', onUp);
    cv.addEventListener('pointercancel', onUp);
    cv.addEventListener('contextmenu', onContext);
    cv.addEventListener('dblclick', onDblClick);
    bg.addEventListener('click', (e) => { if (e.target === bg) close(); });
    document.addEventListener('keydown', onKey);
    window.addEventListener('resize', () => { if (C.open) draw(); });
    applyLabels();
  }

  function applyLabels() {
    if (!C.root) return;
    const set = (id, k) => { const e = document.getElementById(id); if (e) e.textContent = tr(k); };
    set('curveClose', 'web.curve_close');
    set('curveAdd', 'web.curve_add_pt');
    set('curveDel', 'web.curve_del_pt');
    set('curveFlat', 'web.curve_flat');
    set('curveUndo', 'web.curve_undo');
    set('curveHold', 'web.curve_hold_c4');
    set('curveFreqLab', 'web.curve_freq');
    set('curveDbLab', 'web.curve_level');
    const coarse = window.matchMedia && window.matchMedia('(pointer: coarse)').matches;
    set('curveHint', coarse ? 'web.curve_hint_mobile' : 'web.curve_hint');
    renderTitle();
  }

  function renderTitle() {
    const t = document.getElementById('curveTitle');
    if (t) t.textContent = `CH ${CH_NAMES[C.ch]} · SLOT ${C.slot + 1} · ${tr('web.curve_title')}`;
  }

  // --- State and sending ---------------------------------------------------------
  function takeState(st) {
    C.st = st;
    C.pts = (st.curve || [[0, 0], [1, 0]]).map((q) => ({ x: q[0], db: q[1] }));
    C.sel = clamp(C.sel, 0, C.pts.length - 1);
  }

  async function open(ch, slot) {
    build();
    C.ch = clamp(ch | 0, 0, 2);
    C.slot = clamp(slot | 0, 0, 1);
    C.undo = [];
    C.sel = 0;
    C.flatAsk = false;
    const { status, data } = await C.deps.api('GET', `/api/curve/state?ch=${C.ch}&slot=${C.slot}`);
    if (status !== 200 || !data || !data.ok || data.source !== 'curve') {
      if (C.deps.showToast) C.deps.showToast(tr('web.curve_not_curve'));
      return;
    }
    takeState(data);
    C.open = true;
    C.root.classList.remove('hidden');
    C.root.style.setProperty('--curve-col', CH_COLORS[C.ch]);
    renderTitle();
    renderAll();
  }

  function close() {
    if (!C.open) return;
    if (C.noteHeld) toggleHold();
    C.open = false;
    C.root.classList.add('hidden');
  }

  // Sends the points; while one is on its way only the newest waits.
  function commit(now) {
    renderAll();
    C.pending = C.pts.map((p) => [Math.round(p.x * 1e6) / 1e6, roundDb(p.db)]);
    if (!C.sending) flush();
    else if (now) { /* the newest goes when the current one returns */ }
  }

  async function flush() {
    if (!C.pending) return;
    const curve = C.pending;
    C.pending = null;
    C.sending = true;
    const { status, data } = await C.deps.api('POST', '/api/curve/edit', { action: 'set', ch: C.ch, slot: C.slot, curve });
    C.sending = false;
    if (status === 200 && data && data.ok && !C.drag && !C.pending) {
      takeState(data);  // the device's valid form (gaps, 0.1 dB)
      renderAll();
    } else if (status !== 200 && data && data.error && C.deps.showToast) {
      C.deps.showToast(data.error);
    }
    if (C.pending) flush();
  }

  function pushUndo() {
    C.undo.push(C.pts.map((p) => ({ ...p })));
    if (C.undo.length > MAX_UNDO) C.undo.shift();
  }

  function doUndo() {
    const prev = C.undo.pop();
    if (!prev) return;
    C.pts = prev;
    C.sel = clamp(C.sel, 0, C.pts.length - 1);
    commit(true);
  }

  // x for point i: the ends stay, inner points keep their neighbours' order.
  function clampX(i, x) {
    const n = C.pts.length;
    if (i === 0) return 0;
    if (i === n - 1) return 1;
    return clamp(x, C.pts[i - 1].x + MIN_GAP, C.pts[i + 1].x - MIN_GAP);
  }

  function addAt(x, db) {
    if (C.pts.length >= MAX_POINTS) { if (C.deps.showToast) C.deps.showToast(tr('web.curve_full')); return; }
    let k = 0;
    while (k < C.pts.length - 2 && x > C.pts[k + 1].x) ++k;
    const lo = C.pts[k].x + MIN_GAP, hi = C.pts[k + 1].x - MIN_GAP;
    if (hi <= lo) return;
    pushUndo();
    C.pts.splice(k + 1, 0, { x: clamp(x, lo, hi), db: roundDb(db) });
    C.sel = k + 1;
    commit(true);
  }

  function addAfterSelected() {
    const a = C.sel < C.pts.length - 1 ? C.sel : C.pts.length - 2;
    const x = (C.pts[a].x + C.pts[a + 1].x) / 2;
    addAt(x, curveDb(C.pts, x));
  }

  function deletePoint(i) {
    if (i <= 0 || i >= C.pts.length - 1) { if (C.deps.showToast) C.deps.showToast(tr('web.curve_ends')); return; }
    pushUndo();
    C.pts.splice(i, 1);
    C.sel = clamp(i - 1, 0, C.pts.length - 1);
    commit(true);
  }

  function flat() {
    if (!C.flatAsk) {
      C.flatAsk = true;
      if (C.deps.showToast) C.deps.showToast(tr('web.curve_flat_ask'));
      renderButtons();
      return;
    }
    C.flatAsk = false;
    pushUndo();
    C.pts.forEach((p) => { p.db = 0; });
    commit(true);
  }

  async function toggleHold() {
    C.noteHeld = !C.noteHeld;
    renderButtons();
    await C.deps.api('POST', '/api/curve/edit', { action: 'note', note: 60, on: C.noteHeld, vel: 0.85 });
  }

  // --- Drawing ---------------------------------------------------------------------
  function geom() {
    const cv = document.getElementById('curveCanvas');
    const r = cv.getBoundingClientRect();
    const dpr = window.devicePixelRatio || 1;
    const w = Math.max(100, r.width), h = Math.max(80, r.height);
    if (cv.width !== Math.round(w * dpr) || cv.height !== Math.round(h * dpr)) {
      cv.width = Math.round(w * dpr);
      cv.height = Math.round(h * dpr);
    }
    const pad = { l: 34, r: 8, t: 10, b: 18 };
    return {
      cv, dpr, w, h,
      x0: pad.l, y0: pad.t, ww: w - pad.l - pad.r, wh: h - pad.t - pad.b,
      xOf(x) { return this.x0 + x * this.ww; },
      yOf(db) { return this.y0 + (MAX_DB - clamp(db, MIN_DB, MAX_DB)) / (MAX_DB - MIN_DB) * this.wh; },
      xAt(px) { return (px - this.x0) / this.ww; },
      dbAt(py) { return MAX_DB - (py - this.y0) / this.wh * (MAX_DB - MIN_DB); },
    };
  }

  function draw() {
    if (!C.open) return;
    const g = geom();
    const ctx = g.cv.getContext('2d');
    ctx.setTransform(g.dpr, 0, 0, g.dpr, 0, 0);
    ctx.clearRect(0, 0, g.w, g.h);
    const pal = themePal();
    CH_COLORS = pal.ch;
    const col = CH_COLORS[C.ch];
    ctx.fillStyle = pal.vizBg;
    ctx.fillRect(g.x0, g.y0, g.ww, g.wh);
    // Grid.
    ctx.lineWidth = 1;
    ctx.font = '600 10px JetBrains Mono, monospace';
    ctx.fillStyle = pal.text3;
    ctx.textBaseline = 'top';
    ctx.textAlign = 'center';
    for (const hz of [50, 100, 200, 500, 1000, 2000, 5000, 10000]) {
      const x = g.xOf(hzToX(hz));
      ctx.strokeStyle = (hz === 100 || hz === 1000 || hz === 10000) ? pal.line2 : pal.line;
      ctx.beginPath(); ctx.moveTo(x, g.y0); ctx.lineTo(x, g.y0 + g.wh); ctx.stroke();
      ctx.fillText(hz >= 1000 ? `${hz / 1000}k` : String(hz), x, g.y0 + g.wh + 3);
    }
    ctx.textAlign = 'right';
    ctx.textBaseline = 'middle';
    for (let db = MAX_DB; db >= MIN_DB; db -= 6) {
      const y = g.yOf(db);
      ctx.strokeStyle = db === 0 ? hexAlpha(col, 0.55) : pal.line;
      ctx.beginPath(); ctx.moveTo(g.x0, y); ctx.lineTo(g.x0 + g.ww, y); ctx.stroke();
      ctx.fillText(db > 0 ? `+${db}` : String(db), g.x0 - 4, y);
    }
    const st = C.st || {};
    const shift = Number(st.shift) || 0, depth = Number.isFinite(Number(st.depth)) ? Number(st.depth) : 1;
    // The bands: centres and gains (as the device places them).
    const bands = clamp(st.bands | 0 || 48, 16, 64);
    const low = Number(st.lowHz) || 80, high = Math.max(Number(st.highHz) || 12000, low * 2);
    const spacing = Math.log2(high / low) / (bands - 1);
    const y0 = g.yOf(0);
    ctx.strokeStyle = hexAlpha(col, 0.35);
    for (let b = 0; b < bands; ++b) {
      const fc = Math.min(low * Math.pow(2, spacing * b), 48000 * 0.45);
      const x = g.xOf(hzToX(fc));
      const y = g.yOf(bandDb(C.pts, fc, shift, depth));
      ctx.beginPath(); ctx.moveTo(x, y0); ctx.lineTo(x, y); ctx.stroke();
    }
    // The drawn line (dim), the line that acts (bright).
    const N = Math.max(64, Math.round(g.ww));
    ctx.lineWidth = 1.2;
    ctx.strokeStyle = hexAlpha(pal.text2, 0.7);
    ctx.beginPath();
    for (let i = 0; i <= N; ++i) {
      const x = i / N;
      const px = g.xOf(x), py = g.yOf(curveDb(C.pts, x));
      if (i === 0) ctx.moveTo(px, py); else ctx.lineTo(px, py);
    }
    ctx.stroke();
    ctx.lineWidth = 2;
    ctx.strokeStyle = col;
    ctx.shadowColor = hexAlpha(col, 0.6 * pal.glowMult);
    ctx.shadowBlur = 6 * pal.glowMult;
    ctx.beginPath();
    for (let i = 0; i <= N; ++i) {
      const x = i / N;
      const px = g.xOf(x), py = g.yOf(bandDb(C.pts, xToHz(x), shift, depth));
      if (i === 0) ctx.moveTo(px, py); else ctx.lineTo(px, py);
    }
    ctx.stroke();
    ctx.shadowBlur = 0;
    // Points.
    C.pts.forEach((p, i) => {
      const px = g.xOf(p.x), py = g.yOf(p.db);
      ctx.beginPath();
      ctx.arc(px, py, i === C.sel ? 6 : 4.5, 0, Math.PI * 2);
      ctx.fillStyle = i === C.sel ? pal.highlight : col;
      ctx.fill();
      ctx.strokeStyle = pal.vizBg;
      ctx.lineWidth = 1.5;
      ctx.stroke();
    });
  }

  function renderInspector() {
    const p = C.pts[C.sel];
    if (!p) return;
    const lab = document.getElementById('curvePtLab');
    if (lab) lab.textContent = `${tr('web.curve_point')} ${C.sel + 1}/${C.pts.length} · ${fmtHz(xToHz(p.x))} · ${p.db >= 0 ? '+' : ''}${p.db.toFixed(1)} dB`;
    const fIn = document.getElementById('curveFreq');
    if (fIn && document.activeElement !== fIn) {
      fIn.value = String(Math.round(xToHz(p.x)));
      fIn.disabled = C.sel === 0 || C.sel === C.pts.length - 1;
    }
    const dIn = document.getElementById('curveDb');
    if (dIn && document.activeElement !== dIn) dIn.value = p.db.toFixed(1);
    const acts = document.getElementById('curveActs');
    const st = C.st || {};
    if (acts) acts.textContent = tr('web.curve_acts', [(Number(st.shift) || 0).toFixed(2), (Number(st.depth) || 0).toFixed(2)]);
  }

  function renderButtons() {
    const del = document.getElementById('curveDel');
    if (del) del.disabled = C.sel <= 0 || C.sel >= C.pts.length - 1;
    const add = document.getElementById('curveAdd');
    if (add) add.disabled = C.pts.length >= MAX_POINTS;
    const und = document.getElementById('curveUndo');
    if (und) und.disabled = C.undo.length === 0;
    const fl = document.getElementById('curveFlat');
    if (fl) fl.classList.toggle('on', C.flatAsk);
    const hold = document.getElementById('curveHold');
    if (hold) hold.classList.toggle('on', C.noteHeld);
  }

  function renderAll() {
    draw();
    renderInspector();
    renderButtons();
  }

  // --- Pointer ---------------------------------------------------------------------
  function hit(g, px, py) {
    let best = -1, bestD = 14 * 14;
    C.pts.forEach((p, i) => {
      const dx = g.xOf(p.x) - px, dy = g.yOf(p.db) - py, d = dx * dx + dy * dy;
      if (d < bestD) { bestD = d; best = i; }
    });
    return best;
  }

  function local(e) {
    const r = e.currentTarget.getBoundingClientRect();
    return { px: e.clientX - r.left, py: e.clientY - r.top };
  }

  function onDown(e) {
    if (e.button === 2) return;
    const g = geom();
    const { px, py } = local(e);
    const i = hit(g, px, py);
    C.flatAsk = false;
    if (i < 0) {
      // A second tap close in time and place adds a point (touch has no dblclick).
      const now = performance.now();
      if (e.pointerType !== 'mouse' && now - C.lastTap.t < 350 && Math.hypot(px - C.lastTap.x, py - C.lastTap.y) < 24) {
        addAt(clamp(g.xAt(px), 0, 1), g.dbAt(py));
        C.lastTap.t = 0;
      } else {
        C.lastTap = { t: now, x: px, y: py };
      }
      return;
    }
    C.sel = i;
    e.currentTarget.setPointerCapture(e.pointerId);
    C.drag = { idx: i, sx: px, sy: py, x0: C.pts[i].x, db0: C.pts[i].db, moved: false, undo: false };
    clearTimeout(C.longTimer);
    C.longTimer = setTimeout(() => {  // long press: delete
      if (C.drag && !C.drag.moved) {
        const idx = C.drag.idx;
        C.drag = null;
        deletePoint(idx);
      }
    }, 650);
    renderAll();
  }

  function onMove(e) {
    if (!C.drag) return;
    const g = geom();
    const { px, py } = local(e);
    const dx = px - C.drag.sx, dy = py - C.drag.sy;
    if (!C.drag.moved && Math.hypot(dx, dy) < 3) return;
    if (!C.drag.moved) {
      C.drag.moved = true;
      clearTimeout(C.longTimer);
      pushUndo();
    }
    const k = e.shiftKey ? 0.2 : 1;  // Shift: fine
    const i = C.drag.idx;
    C.pts[i].x = clampX(i, C.drag.x0 + (dx * k) / g.ww);
    C.pts[i].db = roundDb(C.drag.db0 - (dy * k) / g.wh * (MAX_DB - MIN_DB));
    commit(false);
  }

  function onUp() {
    clearTimeout(C.longTimer);
    const d = C.drag;
    C.drag = null;
    if (d && d.moved) commit(true);
  }

  function onContext(e) {
    e.preventDefault();
    const g = geom();
    const { px, py } = local(e);
    const i = hit(g, px, py);
    if (i >= 0) deletePoint(i);
  }

  function onDblClick(e) {
    const g = geom();
    const { px, py } = local(e);
    if (hit(g, px, py) >= 0) return;
    addAt(clamp(g.xAt(px), 0, 1), g.dbAt(py));
  }

  function onKey(e) {
    if (!C.open) return;
    const tag = (document.activeElement && document.activeElement.tagName) || '';
    if (tag === 'INPUT') return;
    if (e.key === 'Escape') { close(); e.preventDefault(); return; }
    if ((e.ctrlKey || e.metaKey) && e.key.toLowerCase() === 'z') { doUndo(); e.preventDefault(); return; }
    if (e.key === 'Delete' || e.key === 'Backspace') { deletePoint(C.sel); e.preventDefault(); }
  }

  // A newer panel state (another editor, the device) while open.
  function onPanelState(ps) {
    if (!C.open || C.drag || C.sending || C.pending || !ps || !ps.channels) return;
    const sp = ps.channels[C.ch] && ps.channels[C.ch].slots && ps.channels[C.ch].slots[C.slot];
    if (!sp || !Array.isArray(sp.curve)) return;
    const same = sp.curve.length === C.pts.length &&
      sp.curve.every((q, i) => Math.abs(q[0] - C.pts[i].x) < 1e-6 && Math.abs(q[1] - C.pts[i].db) < 1e-6);
    if (same) return;
    C.pts = sp.curve.map((q) => ({ x: q[0], db: q[1] }));
    C.sel = clamp(C.sel, 0, C.pts.length - 1);
    renderAll();
  }

  function init(deps) {
    C.deps = deps;
    if (window.OGTheme) {
      window.OGTheme.onChange(() => {
        CH_COLORS = themePal().ch;
        if (C.open) draw();
      });
    }
  }

  window.OGCurve = { init, open, close, applyLabels, onPanelState, curveDb, isOpen: () => C.open };
})();
