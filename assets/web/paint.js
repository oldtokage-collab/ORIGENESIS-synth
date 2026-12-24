// ORIGENESIS Web Editor — PAINT tab module (v0.99.4, SPEC 11.1, 13.1)
// Paints the picture Image Synth / Image Filter play, at the resolution they
// play it (cols x 128, 8-bit RGB), and develops it (BASIC / CURVE / DETAIL /
// FX / CROP, presets). Pitch / time guides, tone curve, histogram and the
// develop rows all come from the device (C++ ui/viz_data, ui/img); this file
// only rasterizes brushes and draws.
// - Strokes: the changed rectangle (newest union) is sent at most ~30 times a
//   second, one request in flight; the device swaps the grid lock-free.
// - Files: written on release, after 400 ms without change, or SAVE.
(() => {
  'use strict';

  const ROWS = 128;
  const SEND_MS = 33;       // ~30 sends per second at most
  const IDLE_COMMIT_MS = 400;
  const SLOW_MS = 150;      // a send taking longer shows "Developing…"
  const MAX_UNDO = 50;
  const TOOLS = ['pen', 'line', 'grad', 'noise', 'blur', 'eraser', 'dot'];
  const TOOL_ICONS = { pen: '✎', line: '／', grad: '▥', noise: '░', blur: '◌', eraser: '⌫', dot: '▦' };
  const PANELS = ['BASIC', 'CURVE', 'DETAIL', 'FX', 'CROP'];
  const SYNC_DIVS = [4, 8, 16, 32];        // 1/4 .. 1/32 notes
  const COL_DIVS = [2, 4, 8, 16, 32, 64];  // cells of N painted columns (free time)

  const FALLBACK = {
    'web.paint_open': 'PAINT',
    'web.paint_mode_paint': 'PAINT',
    'web.paint_mode_develop': 'DEVELOP',
    'web.paint_tool_pen': 'Pen',
    'web.paint_tool_line': 'Line',
    'web.paint_tool_grad': 'Gradient',
    'web.paint_tool_noise': 'Noise',
    'web.paint_tool_blur': 'Blur',
    'web.paint_tool_eraser': 'Eraser',
    'web.paint_tool_dot': 'Dot',
    'web.paint_undo': 'Undo',
    'web.paint_redo': 'Redo',
    'web.paint_size': 'Size',
    'web.paint_bright': 'Brightness (level)',
    'web.paint_opacity': 'Strength',
    'web.paint_soft': 'Softness',
    'web.paint_color': 'Colour (left / right)',
    'web.paint_color_l': 'R left',
    'web.paint_color_c': 'Centre',
    'web.paint_color_r': 'G right',
    'web.paint_color_future': 'B / Y: later',
    'web.paint_snap': 'Snap to pitch',
    'web.paint_cells': 'Dot cells',
    'web.paint_cells_cols': '{0} cols',
    'web.paint_grid_square': 'Square',
    'web.paint_grid_beat': 'Fit to beats',
    'web.paint_cell_size': 'Size',
    'web.paint_size_fine': 'Fine',
    'web.paint_size_normal': 'Normal',
    'web.paint_size_coarse': 'Coarse',
    'web.paint_cell_div': 'Division',
    'web.paint_view_stretch': 'Stretched view: height ×{0}',
    'web.paint_grad_dir': 'Gradient',
    'web.paint_grad_out': 'Fade out',
    'web.paint_grad_in': 'Fade in',
    'web.paint_target': 'Image slot',
    'web.paint_over_photo': 'Paint over picture',
    'web.paint_new': 'New picture',
    'web.paint_new_cols': 'Columns',
    'web.paint_used_by': 'USED BY',
    'web.paint_unused': 'Not used by this patch',
    'web.paint_save': 'SAVE',
    'web.paint_save_as': 'SAVE AS',
    'web.paint_live_note': 'Sounds on the device as you paint',
    'web.paint_caption': 'Vertical = pitch ({0}) · horizontal = time · brightness = level · R/G = left/right · white line = playing on the device',
    'web.paint_caption_lines_scale': '{0} lines',
    'web.paint_caption_lines_semi': 'semitone lines',
    'web.paint_caption_lines_oct': 'octave lines',
    'web.paint_guides': 'Lines',
    'web.paint_guides_none': 'Not used (Image Synth defaults)',
    'web.paint_developing': 'Developing…',
    'web.paint_saved': 'Saved',
    'web.paint_unsaved': 'Not saved yet',
    'web.paint_saving': 'Saving…',
    'web.paint_saved_as': 'Saved {0}',
    'web.paint_stale': 'The image slot changed on the device: picture reloaded',
    'web.paint_new_confirm': 'Make image:{0} a new picture ({1} columns)? The current file stays as it is.',
    'web.paint_shared_title': 'Picture used by other patches',
    'web.paint_shared_body': 'This picture is also used by: {0}. Overwrite it, or save under a new name?',
    'web.paint_factory_body': 'A factory patch uses this picture. Save it under a new name.',
    'web.paint_exists_body': 'A picture with this name exists. Overwrite it?',
    'web.paint_new_name': 'New name (Images/Paint/)',
    'web.paint_overwrite': 'Overwrite',
    'web.paint_cancel': 'Cancel',
    'web.paint_ok': 'OK',
    'web.paint_preset': 'PRESET',
    'web.paint_preset_save': '+ Save current settings',
    'web.paint_preset_name': 'Preset name',
    'web.paint_preset_saved': 'Saved preset {0}',
    'web.paint_preset_applied': 'Preset {0}',
    'web.paint_before': 'BEFORE',
    'web.paint_reset': 'RESET',
    'web.paint_reset_armed': 'Press RESET again',
    'web.paint_point': 'POINT {0}',
    'web.paint_curve_hint': 'Drag a point · click the curve to add · double-click / right-click removes',
    'web.paint_crop_hint': 'Drag the frame edges or move it',
    'web.paint_empty': 'Empty slot: paint a new picture',
    'web.paint_zoom': 'Zoom',
    'web.paint_zoom_out': 'Zoom out',
    'web.paint_fit': 'Whole',
  };

  const P = {
    deps: null,
    active: false,
    slot: 1,
    pendingOpenSlot: 0,
    user: 0,
    data: null,
    mode: 'paint',
    panel: 0,
    tool: 'pen',
    size: 14,
    bright: 0.85,
    opacity: 1.0,
    soft: 0.3,
    color: { x: 0, y: 0 },  // x: R (-1) .. G (+1); y: the B / Y axis kept for later (0 today)
    snap: false,
    syncDiv: 16,
    colDiv: 16,
    dotGrid: 'square',      // 'square': the picture's own aspect, square cells | 'beat': beat divisions, the view stretched
    dotSize: 4,             // square cells: painted rows per cell (2 fine, 4 normal, 8 coarse)
    gradOut: true,
    newCols: 1024,
    zoom: 1,
    session: null,          // { id, slot, cols, colRepeat, rowRepeat, fileW, fileH, rgb, base, target }
    bases: [],              // [{ target, rgb }]: the picture under the dots of files saved from this page (newest last)
    off: null,              // offscreen canvas (cols x 128)
    offCtx: null,
    offImg: null,
    stroke: null,
    dirty: null,            // { x0, y0, x1, y1 } (exclusive) not yet sent
    inflight: false,
    sendStart: 0,
    lastSend: 0,
    sendTimer: null,
    idleTimer: null,
    commitWanted: false,
    committing: false,
    saved: true,
    undo: [],
    redo: [],
    pointers: new Map(),
    pan: null,
    live: null,
    pending: false,
    slow: false,
    devImg: null,
    devSerial: -1,
    devQueue: new Map(),
    devSent: new Map(),
    devCurve: null,
    curveSent: null,
    devInflight: false,
    devTimer: null,
    curveSel: 1,
    curveDrag: -1,
    cropDrag: null,
    before: false,
    resetArmed: false,
    refreshTimer: null,
    gridSerial: [],
    pixelsRev: [],
    beginning: false,
    sharedAsk: 'none',      // none | asking | held (declined: SAVE only) | force (overwrite chosen)
  };

  const $ = (id) => document.getElementById(id);
  const clamp = (v, lo, hi) => Math.max(lo, Math.min(hi, v));

  function tr(key, args) {
    let s = P.deps && P.deps.t ? P.deps.t(key, args) : key;
    if (!s || s === key) {
      s = FALLBACK[key] || key;
      (args || []).forEach((a, i) => { s = s.replace(`{${i}}`, a); });
    }
    return s;
  }

  // --- colour (a 2-D picker: x = R left .. G right; y = the future B / Y axis) ---

  function colorRgb(c, level) {
    const x = clamp(c.x, -1, 1);
    // Today only the R / G axis sounds (R = left, G = right); y is kept, unused.
    const r = x <= 0 ? 1 : 1 - x;
    const g = x >= 0 ? 1 : 1 + x;
    const b = 1 - Math.abs(x);
    return [r * level * 255, g * level * 255, b * level * 255];
  }

  function cssColor(c, level = 1) {
    const [r, g, b] = colorRgb(c, level);
    return `rgb(${Math.round(r)},${Math.round(g)},${Math.round(b)})`;
  }

  // --- canvas geometry ---------------------------------------------------------

  function sess() { return P.session; }

  function viewAspect() {
    const s = sess();
    if (P.mode === 'develop' && P.panel !== 4 && !P.before && P.data && P.data.sel && P.data.sel.devAspect > 0) {
      return P.data.sel.devAspect;
    }
    if (s && s.fileW > 0 && s.fileH > 0) return s.fileW / s.fileH;
    return 2;
  }

  // The view: the whole picture fits (zoom 1); zoom only when wanted (the
  // buttons, or two fingers pinching). The dot tool's cells are square in one
  // of two ways: "square" keeps the picture's aspect and makes the cells
  // square (rows chosen fine / normal / coarse, columns to match); "beat" uses
  // one pitch band by one beat division and stretches the view (never the
  // sound) to make those square, said by a tag on the picture. Zoomed in, a
  // note-name column stays at the left edge and the roll scrolls.
  const DOT_GUTTER = 34;        // px: the note-name column (dot view, zoomed in)
  const ZOOM_STEPS = [1, 1.5, 2, 3, 4, 6, 8];
  const ZOOM_MAX = 8;
  const PHONE_VIEW_H = 0.32;    // share of the screen height the picture takes on a phone
  const MAX_CANVAS_PX = 12e6;   // backing pixels (iOS refuses very large canvases)

  function dotView() { return P.mode === 'paint' && P.tool === 'dot' && !!sess(); }
  function beatGrid() { return P.dotGrid === 'beat'; }

  function viewMaxH(isPhone, wrap) {
    if (isPhone) return Math.max(150, Math.round(window.innerHeight * PHONE_VIEW_H));
    if (P.zoom <= 1) P.pcWrapH = wrap.clientHeight;
    return Math.max(260, (P.pcWrapH || wrap.clientHeight) - 18);
  }

  function layoutCanvas() {
    const wrap = $('paintCanvasWrap');
    const cv = $('paintCanvas');
    if (!wrap || !cv) return;
    const isPhone = window.innerWidth < 1024;
    const availW = Math.max(120, wrap.clientWidth - 18);
    const maxH = viewMaxH(isPhone, wrap);
    const z = clamp(P.zoom || 1, 1, ZOOM_MAX);
    const dot = dotView();
    let fitH, w, h;
    let stretch = 1;
    if (dot && beatGrid()) {
      // Beat cells made square: the whole grid in view at zoom 1, the view stretched.
      const nR = Math.max(1, cellRows().length), nC = Math.max(1, cellCols().length);
      const cell = Math.max(1, Math.min(availW / nC, maxH / nR));
      fitH = Math.round(cell * nR);
      P.gx = z > 1 ? DOT_GUTTER : 0;
      w = P.gx + Math.round(cell * z * nC);
      h = Math.round(cell * z * nR);
      stretch = viewAspect() * nR / nC;
    } else {
      // The picture's own aspect (square dot cells are made to fit it).
      P.gx = dot && z > 1 ? DOT_GUTTER : 0;
      const a = viewAspect();
      let fw = availW, fh = Math.round(availW / a);
      if (fh > maxH) { fh = maxH; fw = Math.round(maxH * a); }
      fitH = fh;
      w = P.gx + Math.round(fw * z);
      h = Math.round(fh * z);
    }
    renderStretchTag(dot && Math.abs(stretch - 1) > 0.04 ? stretch : 0);
    // Zoomed in, the picture scrolls inside a frame of the whole picture's
    // height (a phone keeps the frame; a PC the column's height).
    wrap.classList.toggle('paint-zoomed', z > 1);
    wrap.style.height = isPhone ? `${fitH + 18}px` : '';
    let dpr = window.devicePixelRatio || 1;
    if (w * h * dpr * dpr > MAX_CANVAS_PX) dpr = Math.max(1, Math.sqrt(MAX_CANVAS_PX / (w * h)));
    P.dpr = dpr;
    cv.style.width = `${w}px`;
    cv.style.height = `${h}px`;
    if (cv.width !== Math.round(w * dpr) || cv.height !== Math.round(h * dpr)) {
      cv.width = Math.round(w * dpr);
      cv.height = Math.round(h * dpr);
    }
    P.dispW = w;
    P.dispH = h;
  }

  // A tag on the picture while the view is stretched (beat cells), with how much.
  function renderStretchTag(stretch) {
    const t = $('paintStretchTag');
    if (!t) return;
    t.hidden = !stretch;
    if (stretch) t.textContent = `↕ ${tr('web.paint_view_stretch', [Math.round(stretch * 10) / 10])}`;
  }

  // Zoom to `z`, keeping the picture point under (ax, ay) (client px; default:
  // the frame's middle) where it is.
  function setZoom(z, ax, ay) {
    const wrap = $('paintCanvasWrap');
    const cv = $('paintCanvas');
    z = clamp(Math.round(z * 100) / 100, 1, ZOOM_MAX);
    if (!wrap || !cv || z === P.zoom) return;
    const wr = wrap.getBoundingClientRect();
    if (ax === undefined) { ax = wr.left + wr.width / 2; ay = wr.top + wr.height / 2; }
    const r0 = cv.getBoundingClientRect();
    const gx0 = P.gx || 0;
    const fx = clamp((ax - r0.left - gx0) / Math.max(1, r0.width - gx0), 0, 1);
    const fy = clamp((ay - r0.top) / Math.max(1, r0.height), 0, 1);
    P.zoom = z;
    layoutCanvas();
    const r1 = cv.getBoundingClientRect();
    const gx1 = P.gx || 0;
    wrap.scrollLeft += (r1.left + gx1 + fx * (r1.width - gx1)) - ax;
    wrap.scrollTop += (r1.top + fy * r1.height) - ay;
    renderZoom();
    requestDraw();
  }

  function zoomStep(dir) {
    const z = P.zoom || 1;
    const next = dir > 0 ? ZOOM_STEPS.find((s) => s > z + 0.01) : [...ZOOM_STEPS].reverse().find((s) => s < z - 0.01);
    setZoom(next === undefined ? (dir > 0 ? ZOOM_MAX : 1) : next);
  }

  function renderZoom() {
    const z = P.zoom || 1;
    const label = $('paintZoomLabel');
    if (label) label.textContent = `×${Math.round(z * 10) / 10}`;
    const out = $('paintZoomOut'), fit = $('paintZoomFit'), inn = $('paintZoomIn');
    // The whole picture: only "+ Zoom" (it hides little of the picture);
    // zoomed in: out, the zoom, in, whole.
    const whole = z <= 1;
    [out, fit, label].forEach((e) => { if (e) e.style.display = whole ? 'none' : ''; });
    if (inn) {
      inn.disabled = z >= ZOOM_MAX;
      inn.textContent = whole ? `+ ${tr('web.paint_zoom')}` : '+';
    }
  }

  function eventToCanvas(ev) {
    const cv = $('paintCanvas');
    const r = cv.getBoundingClientRect();
    const s = sess();
    const cols = s ? s.cols : 1;
    const gx = P.gx || 0;
    const pw = Math.max(1, r.width - gx);
    const fx = (ev.clientX - r.left - gx) / pw;
    const fy = (ev.clientY - r.top) / Math.max(1, r.height);
    return { x: fx * cols, y: fy * ROWS, fx, fy };
  }

  // The canvas's left edge that is in view (x in canvas px): the note names
  // stay there when the roll is scrolled sideways.
  function visibleLeft() {
    const wrap = $('paintCanvasWrap');
    const cv = $('paintCanvas');
    if (!wrap || !cv) return 0;
    const wr = wrap.getBoundingClientRect(), cr = cv.getBoundingClientRect();
    return Math.max(0, wr.left + wrap.clientLeft - cr.left);
  }

  // --- offscreen picture --------------------------------------------------------

  function rebuildOffscreen() {
    const s = sess();
    if (!s) return;
    P.off = document.createElement('canvas');
    P.off.width = s.cols;
    P.off.height = ROWS;
    P.offCtx = P.off.getContext('2d');
    P.offImg = P.offCtx.createImageData(s.cols, ROWS);
    updateOffscreen(0, 0, s.cols, ROWS);
  }

  function updateOffscreen(x0, y0, x1, y1) {
    const s = sess();
    if (!s || !P.offImg) return;
    const d = P.offImg.data;
    const rgb = s.rgb;
    for (let y = y0; y < y1; y++) {
      for (let x = x0; x < x1; x++) {
        const i = (y * s.cols + x) * 3;
        const o = (y * s.cols + x) * 4;
        d[o] = rgb[i]; d[o + 1] = rgb[i + 1]; d[o + 2] = rgb[i + 2]; d[o + 3] = 255;
      }
    }
    P.offCtx.putImageData(P.offImg, 0, 0, x0, y0, Math.max(1, x1 - x0), Math.max(1, y1 - y0));
  }

  // --- drawing the view ---------------------------------------------------------

  let drawQueued = false;
  function requestDraw() {
    if (drawQueued) return;
    drawQueued = true;
    requestAnimationFrame(() => { drawQueued = false; draw(); });
  }

  function guides() { return P.data && P.data.sel && P.data.sel.guides; }

  function draw() {
    const cv = $('paintCanvas');
    if (!cv || !P.active) return;
    const ctx = cv.getContext('2d');
    const dpr = P.dpr || window.devicePixelRatio || 1;
    const gx = P.gx || 0;
    const W = Math.max(1, (P.dispW || 1) - gx), H = P.dispH || 1;
    ctx.setTransform(dpr, 0, 0, dpr, 0, 0);
    ctx.fillStyle = '#000';
    ctx.fillRect(0, 0, W + gx, H);
    // The picture right of the note-name column (dot view), else at 0.
    ctx.setTransform(dpr, 0, 0, dpr, gx * dpr, 0);
    ctx.imageSmoothingEnabled = false;
    const s = sess();
    const showDev = P.mode === 'develop' && P.panel !== 4 && !P.before && P.devImg;
    if (showDev) {
      ctx.drawImage(P.devImg, 0, 0, W, H);
    } else if (P.off) {
      ctx.drawImage(P.off, 0, 0, W, H);
    }
    if (!s) return;
    const g = guides();
    // Pitch lines (on the painted picture's rows; the develop view shows the sound's own).
    if (g && g.valid && !showDev && !gx) drawGuides(ctx, g, W, H);
    if (showDev && P.data && P.data.sel && P.mode === 'develop') {
      // The sounding picture: plain octave lines are not mapped (crop / flip are in it).
    }
    if (P.tool === 'dot' && P.mode === 'paint') drawCells(ctx, W, H);
    else if (g && g.valid && !showDev) drawBeatLines(ctx, g, W, H);
    if (P.mode === 'develop' && P.panel === 4) drawCropFrame(ctx, W, H);
    if (P.before && P.mode === 'develop') {
      ctx.fillStyle = 'rgba(0,0,0,0.6)';
      ctx.fillRect(6, 6, 64, 18);
      ctx.fillStyle = '#fff';
      ctx.font = '700 11px JetBrains Mono, monospace';
      ctx.fillText('BEFORE', 12, 19);
    }
    // Stroke preview of a line / gradient / brush cursor.
    if (P.hover && P.mode === 'paint' && P.tool !== 'dot') {
      ctx.strokeStyle = 'rgba(255,255,255,0.55)';
      ctx.lineWidth = 1;
      ctx.beginPath();
      ctx.arc(P.hover.fx * W, P.hover.fy * H, Math.max(1.5, P.size / 2), 0, Math.PI * 2);
      ctx.stroke();
    }
    drawPlayhead(ctx, W, H, showDev);
    if (gx) {
      ctx.setTransform(dpr, 0, 0, dpr, 0, 0);
      drawNoteColumn(ctx, H);
    }
  }

  // The dot view's note names: one per band (semitones / a scale), else the
  // C of each octave, in a column kept at the visible left edge.
  function drawNoteColumn(ctx, H) {
    const g = guides();
    const x0 = Math.round(visibleLeft());
    const gw = DOT_GUTTER;
    ctx.save();
    ctx.fillStyle = 'rgba(11,14,22,0.94)';
    ctx.fillRect(x0, 0, gw, H);
    ctx.strokeStyle = 'rgba(255,255,255,0.16)';
    ctx.beginPath(); ctx.moveTo(x0 + gw - 0.5, 0); ctx.lineTo(x0 + gw - 0.5, H); ctx.stroke();
    ctx.textBaseline = 'middle';
    if (g && g.valid && g.notes && g.bands && g.bands.length) {
      const rows = g.bands.map((b) => ({ y0: b.y0 * H, y1: b.y1 * H, name: b.name || '' }));
      const px = rows.length ? H / rows.length : 0;
      const size = clamp(Math.floor(px * 0.42), 8, 11);
      ctx.font = `600 ${size}px JetBrains Mono, monospace`;
      rows.forEach((b) => {
        const isC = /^C-?\d/.test(b.name);
        ctx.strokeStyle = 'rgba(255,255,255,0.07)';
        ctx.beginPath(); ctx.moveTo(x0, Math.round(b.y0) + 0.5); ctx.lineTo(x0 + gw, Math.round(b.y0) + 0.5); ctx.stroke();
        if (px < 9 && !isC) return;
        ctx.fillStyle = isC ? '#FFFFFF' : 'rgba(233,236,242,0.55)';
        ctx.fillText(b.name, x0 + 4, (b.y0 + b.y1) / 2);
      });
    } else if (g && g.valid) {
      ctx.font = '600 10px JetBrains Mono, monospace';
      ctx.fillStyle = '#FFFFFF';
      (g.octaves || []).forEach((o) => {
        const y = o.y * H;
        ctx.strokeStyle = 'rgba(255,255,255,0.28)';
        ctx.beginPath(); ctx.moveTo(x0, Math.round(y) + 0.5); ctx.lineTo(x0 + gw, Math.round(y) + 0.5); ctx.stroke();
        ctx.fillText(`C${o.oct}`, x0 + 4, Math.max(7, y - 7));
      });
    }
    ctx.restore();
  }

  function drawGuides(ctx, g, W, H) {
    ctx.save();
    ctx.font = '600 10px JetBrains Mono, monospace';
    const bands = g.bands || [];
    const bandPx = bands.length ? (H / bands.length) : 0;
    if (g.notes && bandPx >= 5) {
      ctx.strokeStyle = 'rgba(255,255,255,0.07)';
      ctx.lineWidth = 1;
      bands.forEach((b) => {
        const y = Math.round(b.y0 * H) + 0.5;
        ctx.beginPath(); ctx.moveTo(0, y); ctx.lineTo(W, y); ctx.stroke();
      });
    }
    ctx.strokeStyle = 'rgba(255,255,255,0.28)';
    ctx.fillStyle = 'rgba(233,236,242,0.72)';
    (g.octaves || []).forEach((o) => {
      const y = Math.round(o.y * H) + 0.5;
      ctx.beginPath(); ctx.moveTo(0, y); ctx.lineTo(W, y); ctx.stroke();
      ctx.fillText(`C${o.oct}`, 6, Math.max(11, y - 3));
    });
    ctx.restore();
  }

  // Beat positions (fractions of the painted picture's width).
  function beatFractions(g, div) {
    const out = [];
    if (!g || !g.synced || !(g.beats > 0)) return out;
    const span = g.u1 - g.u0;
    if (Math.abs(span) < 1e-6) return out;
    const per = (div / 4);
    const n = g.beats * per;
    const step = span / n;
    if (Math.abs(step) < 1e-6) return out;
    const a = Math.abs(step);
    let k0 = Math.floor((0 - g.u0) / step), k1 = Math.ceil((1 - g.u0) / step);
    if (k0 > k1) { const t = k0; k0 = k1; k1 = t; }
    for (let k = k0; k <= k1 && out.length < 4096; k++) {
      const u = g.u0 + k * step;
      if (u >= -1e-6 && u <= 1 + 1e-6) out.push({ u, beat: (k % per) === 0, bar: (k % (per * 4)) === 0 });
    }
    void a;
    return out;
  }

  function drawBeatLines(ctx, g, W, H) {
    const lines = beatFractions(g, 4);
    ctx.save();
    lines.forEach((l) => {
      const x = Math.round(l.u * W) + 0.5;
      ctx.strokeStyle = l.bar ? 'rgba(255,181,71,0.30)' : 'rgba(255,255,255,0.10)';
      ctx.beginPath(); ctx.moveTo(x, 0); ctx.lineTo(x, H); ctx.stroke();
    });
    ctx.restore();
  }

  // --- dot cells -----------------------------------------------------------------

  // Square cells: rows of P.dotSize painted rows; as many columns as make the
  // cells square in the picture's own aspect (never more than painted columns).
  function squareCounts() {
    const s = sess();
    const nR = Math.max(1, Math.round(ROWS / Math.max(1, P.dotSize)));
    const nC = clamp(Math.round(viewAspect() * nR), 1, s ? s.cols : 1);
    return { nR, nC };
  }

  // Row cells: the pitch bands (as Snap uses them) in painted rows; column
  // cells: beat divisions (synced) or groups of painted columns. Square grid:
  // even rows and columns.
  function cellRows() {
    const out = [];
    if (!beatGrid()) {
      const { nR } = squareCounts();
      for (let k = 0; k < nR; k++) {
        const y0 = Math.round(k * ROWS / nR), y1 = Math.round((k + 1) * ROWS / nR);
        if (y1 > y0) out.push([y0, y1]);
      }
      return out;
    }
    const g = guides();
    if (g && g.bands && g.bands.length) {
      g.bands.forEach((b) => {
        const y0 = Math.round(b.y0 * ROWS), y1 = Math.round(b.y1 * ROWS);
        if (y1 > y0) out.push([y0, y1]);
      });
      out.sort((a, b) => a[0] - b[0]);
    }
    if (!out.length) for (let y = 0; y < ROWS; y += 2) out.push([y, y + 2]);
    return out;
  }

  function cellCols() {
    const s = sess();
    if (!s) return [];
    const out = [];
    if (!beatGrid()) {
      const { nC } = squareCounts();
      for (let k = 0; k < nC; k++) {
        const x0 = Math.round(k * s.cols / nC), x1 = Math.round((k + 1) * s.cols / nC);
        if (x1 > x0) out.push([x0, x1]);
      }
      return out;
    }
    const g = guides();
    if (g && g.synced) {
      const f = beatFractions(g, P.syncDiv).map((l) => l.u).sort((a, b) => a - b);
      const xs = [0];
      f.forEach((u) => { const x = Math.round(u * s.cols); if (x > xs[xs.length - 1] && x < s.cols) xs.push(x); });
      xs.push(s.cols);
      for (let i = 0; i + 1 < xs.length; i++) if (xs[i + 1] > xs[i]) out.push([xs[i], xs[i + 1]]);
    }
    if (!out.length) {
      const n = Math.max(1, P.colDiv);
      for (let x = 0; x < s.cols; x += n) out.push([x, Math.min(s.cols, x + n)]);
    }
    return out;
  }

  function drawCells(ctx, W, H) {
    const s = sess();
    if (!s) return;
    const rows = cellRows(), cols = cellCols();
    ctx.save();
    ctx.strokeStyle = 'rgba(255,255,255,0.09)';
    ctx.lineWidth = 1;
    rows.forEach(([y0]) => { const y = Math.round(y0 / ROWS * H) + 0.5; ctx.beginPath(); ctx.moveTo(0, y); ctx.lineTo(W, y); ctx.stroke(); });
    cols.forEach(([x0]) => { const x = Math.round(x0 / s.cols * W) + 0.5; ctx.beginPath(); ctx.moveTo(x, 0); ctx.lineTo(x, H); ctx.stroke(); });
    ctx.restore();
    const g = guides();
    if (g && g.valid) {
      ctx.save();
      ctx.strokeStyle = 'rgba(255,255,255,0.28)';
      ctx.fillStyle = 'rgba(233,236,242,0.72)';
      // The names are in the note column (drawNoteColumn).
      (g.octaves || []).forEach((o) => {
        const y = Math.round(o.y * H) + 0.5;
        ctx.beginPath(); ctx.moveTo(0, y); ctx.lineTo(W, y); ctx.stroke();
      });
      ctx.restore();
    }
  }

  function findCell(x, y) {
    const rows = cellRows(), cols = cellCols();
    const r = rows.find(([a, b]) => y >= a && y < b);
    const c = cols.find(([a, b]) => x >= a && x < b);
    return r && c ? { y0: r[0], y1: r[1], x0: c[0], x1: c[1] } : null;
  }

  // Every pixel of the cell is `rgb` (a dot of that colour; never judged by brightness,
  // so a bright part of a photo is not a dot).
  function cellIs(px, cols, c, rgb) {
    for (let y = c.y0; y < c.y1; y++)
      for (let x = c.x0; x < c.x1; x++) {
        const i = (y * cols + x) * 3;
        if (px[i] !== rgb[0] || px[i + 1] !== rgb[1] || px[i + 2] !== rgb[2]) return false;
      }
    return true;
  }

  // The chosen colour as the 8-bit values a dot is written with.
  function dotRgb() {
    return colorRgb(P.color, P.bright).map((v) => clamp(Math.round(v), 0, 255));
  }

  // A dot of the chosen colour: pressing it clears it.
  function cellFilled(c) {
    const s = sess();
    return cellIs(s.rgb, s.cols, c, dotRgb());
  }

  // Fills a cell with the chosen colour, or clears it back to the picture under
  // the dots (a photo painted over; black for a new picture). Clearing touches only
  // dots of the chosen colour; where the picture under is that very dot (a file
  // painted in another page), it clears to black.
  function paintCell(c, fill) {
    const s = sess();
    const dot = dotRgb();
    if (!fill && !cellIs(s.rgb, s.cols, c, dot)) return false;
    const base = s.base && s.base.length === s.rgb.length && !cellIs(s.base, s.cols, c, dot) ? s.base : null;
    for (let y = c.y0; y < c.y1; y++)
      for (let x = c.x0; x < c.x1; x++) {
        const i = (y * s.cols + x) * 3;
        if (fill) { s.rgb[i] = dot[0]; s.rgb[i + 1] = dot[1]; s.rgb[i + 2] = dot[2]; }
        else if (base) { s.rgb[i] = base[i]; s.rgb[i + 1] = base[i + 1]; s.rgb[i + 2] = base[i + 2]; }
        else { s.rgb[i] = 0; s.rgb[i + 1] = 0; s.rgb[i + 2] = 0; }
      }
    markChanged(c.x0, c.y0, c.x1, c.y1);
    return true;
  }

  // The picture under the dots of a session: what it began with, or, for a file
  // saved from this page, the picture that session began with (a photo).
  function sessionBase(s) {
    const kept = s.target ? P.bases.find((e) => e.target === s.target) : null;
    if (kept && kept.rgb.length === s.rgb.length) return kept.rgb;
    return s.rgb.slice();
  }

  function keepBase(target, base) {
    if (!target || !base) return;
    P.bases = P.bases.filter((e) => e.target !== target);
    P.bases.push({ target, rgb: base });
    if (P.bases.length > 8) P.bases.shift();
  }

  // --- playhead ------------------------------------------------------------------

  function livePos() {
    const d = P.live;
    const sel = P.data && P.data.sel;
    if (!d || !sel || !sel.users || !sel.users.length) return -1;
    const u = sel.users[clamp(P.user, 0, sel.users.length - 1)];
    const ch = d.ch && d.ch[u.ch];
    if (!ch) return -1;
    if (u.procSlot < 0) return typeof ch.p === 'number' ? ch.p / 1000 : -1;
    const sl = ch.sl && ch.sl[u.procSlot];
    return sl && typeof sl.p === 'number' ? sl.p / 1000 : -1;
  }

  function drawPlayhead(ctx, W, H, soundView) {
    const p = livePos();
    if (p < 0) return;
    let u = p;
    const g = guides();
    if (!soundView && g && g.frame) {
      const f = g.frame;
      u = f.x0 + (f.flipH ? 1 - p : p) * (f.x1 - f.x0);
    }
    const x = Math.round(u * W) + 0.5;
    ctx.save();
    ctx.shadowColor = 'rgba(255,255,255,0.7)';
    ctx.shadowBlur = 8;
    ctx.strokeStyle = '#fff';
    ctx.lineWidth = 2;
    ctx.beginPath(); ctx.moveTo(x, 0); ctx.lineTo(x, H); ctx.stroke();
    ctx.restore();
  }

  // --- crop frame (develop, CROP) -------------------------------------------------

  function rowVal(panel, row) {
    const sel = P.data && P.data.sel;
    const r = sel && sel.rows && sel.rows[panel] && sel.rows[panel].rows[row];
    if (!r) return 0;
    const k = `${panel},${row}`;
    if (P.devQueue.has(k)) return P.devQueue.get(k);
    return P.devSent.has(k) ? P.devSent.get(k) : r.v;
  }

  function cropRect(W, H) {
    const l = rowVal(4, 0) / 100, r = rowVal(4, 1) / 100, t = rowVal(4, 2) / 100, b = rowVal(4, 3) / 100;
    return { x0: l * W, x1: (1 - r) * W, y0: t * H, y1: (1 - b) * H };
  }

  function drawCropFrame(ctx, W, H) {
    const c = cropRect(W, H);
    ctx.save();
    ctx.fillStyle = 'rgba(0,0,0,0.58)';
    ctx.fillRect(0, 0, W, c.y0);
    ctx.fillRect(0, c.y1, W, H - c.y1);
    ctx.fillRect(0, c.y0, c.x0, c.y1 - c.y0);
    ctx.fillRect(c.x1, c.y0, W - c.x1, c.y1 - c.y0);
    ctx.strokeStyle = '#fff';
    ctx.lineWidth = 1.5;
    ctx.strokeRect(c.x0 + 0.5, c.y0 + 0.5, c.x1 - c.x0 - 1, c.y1 - c.y0 - 1);
    ctx.strokeStyle = 'rgba(255,255,255,0.35)';
    ctx.lineWidth = 1;
    for (let k = 1; k < 3; k++) {
      const x = c.x0 + (c.x1 - c.x0) * k / 3, y = c.y0 + (c.y1 - c.y0) * k / 3;
      ctx.beginPath(); ctx.moveTo(x, c.y0); ctx.lineTo(x, c.y1); ctx.stroke();
      ctx.beginPath(); ctx.moveTo(c.x0, y); ctx.lineTo(c.x1, y); ctx.stroke();
    }
    ctx.fillStyle = '#fff';
    [[c.x0, c.y0], [c.x1, c.y0], [c.x0, c.y1], [c.x1, c.y1]].forEach(([x, y]) => ctx.fillRect(x - 4, y - 4, 8, 8));
    ctx.restore();
  }

  // --- brushes -------------------------------------------------------------------

  function brushRadii() {
    const s = sess();
    const r = Math.max(0.5, P.size / 2);
    return { rx: r / Math.max(0.01, P.dispW / s.cols), ry: r / Math.max(0.01, P.dispH / ROWS) };
  }

  function snapY(y) {
    if (!P.snap) return y;
    const rows = cellRows();
    const hit = rows.find(([a, b]) => y >= a && y < b);
    return hit ? (hit[0] + hit[1]) / 2 : y;
  }

  function beginStroke(pt) {
    const s = sess();
    const n = s.cols * ROWS;
    P.stroke = {
      tool: P.tool,
      base: s.rgb.slice(),
      mask: new Float32Array(n),
      noise: P.tool === 'noise' ? new Float32Array(n).fill(-1) : null,
      start: { x: pt.x, y: snapY(pt.y) },
      last: { x: pt.x, y: snapY(pt.y) },
      bbox: null,
      prevBox: null,
    };
  }

  function growBox(box, x0, y0, x1, y1) {
    if (!box) return { x0, y0, x1, y1 };
    return { x0: Math.min(box.x0, x0), y0: Math.min(box.y0, y0), x1: Math.max(box.x1, x1), y1: Math.max(box.y1, y1) };
  }

  // Adds one dab to the stroke mask; returns the touched box.
  function dab(cx, cy) {
    const s = sess();
    const st = P.stroke;
    const { rx, ry } = brushRadii();
    const x0 = clamp(Math.floor(cx - rx), 0, s.cols), x1 = clamp(Math.ceil(cx + rx) + 1, 0, s.cols);
    const y0 = clamp(Math.floor(cy - ry), 0, ROWS), y1 = clamp(Math.ceil(cy + ry) + 1, 0, ROWS);
    const hard = clamp(1 - P.soft, 0, 1);
    const ix = Math.floor(cx), iy = Math.floor(cy);
    for (let y = y0; y < y1; y++) {
      for (let x = x0; x < x1; x++) {
        const dx = (x + 0.5 - cx) / rx, dy = (y + 0.5 - cy) / ry;
        const d = Math.sqrt(dx * dx + dy * dy);
        let cov = d >= 1 ? 0 : (d <= hard ? 1 : (1 - d) / Math.max(1e-6, 1 - hard));
        if (x === ix && y === iy) cov = 1;  // a brush thinner than a pixel still paints it
        if (cov <= 0) continue;
        cov = cov * cov * (3 - 2 * cov);
        const i = y * s.cols + x;
        if (cov > st.mask[i]) st.mask[i] = cov;
      }
    }
    return { x0, y0, x1, y1 };
  }

  function segment(ax, ay, bx, by) {
    const { rx, ry } = brushRadii();
    const dist = Math.hypot((bx - ax) / rx, (by - ay) / ry);
    const steps = Math.max(1, Math.ceil(dist / 0.25));
    let box = null;
    for (let k = 0; k <= steps; k++) {
      const t = k / steps;
      const b = dab(ax + (bx - ax) * t, ay + (by - ay) * t);
      box = growBox(box, b.x0, b.y0, b.x1, b.y1);
    }
    return box;
  }

  function composite(box) {
    const s = sess();
    const st = P.stroke;
    const op = clamp(P.opacity, 0, 1);
    const col = colorRgb(P.color, P.bright);
    const tool = st.tool;
    const len2 = (st.last.x - st.start.x) ** 2 + (st.last.y - st.start.y) ** 2;
    for (let y = box.y0; y < box.y1; y++) {
      for (let x = box.x0; x < box.x1; x++) {
        const i = y * s.cols + x;
        const m = st.mask[i];
        const j = i * 3;
        if (m <= 0) {
          s.rgb[j] = st.base[j]; s.rgb[j + 1] = st.base[j + 1]; s.rgb[j + 2] = st.base[j + 2];
          continue;
        }
        let tr0 = col[0], tg = col[1], tb = col[2];
        if (tool === 'eraser') {
          tr0 = 0; tg = 0; tb = 0;
        } else if (tool === 'grad') {
          let t = 0;
          if (len2 > 1e-9) {
            t = ((x + 0.5 - st.start.x) * (st.last.x - st.start.x) + (y + 0.5 - st.start.y) * (st.last.y - st.start.y)) / len2;
            t = clamp(t, 0, 1);
          }
          const k = P.gradOut ? 1 - t : t;
          tr0 *= k; tg *= k; tb *= k;
        } else if (tool === 'noise') {
          if (st.noise[i] < 0) st.noise[i] = Math.random() < 0.55 ? Math.random() ** 1.5 : -2;
          if (st.noise[i] === -2) {
            s.rgb[j] = st.base[j]; s.rgb[j + 1] = st.base[j + 1]; s.rgb[j + 2] = st.base[j + 2];
            continue;
          }
          const k = st.noise[i];
          tr0 *= k; tg *= k; tb *= k;
        }
        const a = m * op;
        s.rgb[j] = st.base[j] + (tr0 - st.base[j]) * a;
        s.rgb[j + 1] = st.base[j + 1] + (tg - st.base[j + 1]) * a;
        s.rgb[j + 2] = st.base[j + 2] + (tb - st.base[j + 2]) * a;
      }
    }
  }

  function blurDab(cx, cy) {
    const s = sess();
    const { rx, ry } = brushRadii();
    const x0 = clamp(Math.floor(cx - rx), 0, s.cols), x1 = clamp(Math.ceil(cx + rx) + 1, 0, s.cols);
    const y0 = clamp(Math.floor(cy - ry), 0, ROWS), y1 = clamp(Math.ceil(cy + ry) + 1, 0, ROWS);
    const src = s.rgb.slice();
    const a0 = clamp(P.opacity, 0, 1) * 0.5;
    for (let y = y0; y < y1; y++) {
      for (let x = x0; x < x1; x++) {
        const dx = (x + 0.5 - cx) / rx, dy = (y + 0.5 - cy) / ry;
        const d = Math.sqrt(dx * dx + dy * dy);
        if (d >= 1) continue;
        const a = a0 * (1 - d * d);
        for (let c = 0; c < 3; c++) {
          let sum = 0, n = 0;
          for (let yy = Math.max(0, y - 1); yy <= Math.min(ROWS - 1, y + 1); yy++)
            for (let xx = Math.max(0, x - 1); xx <= Math.min(s.cols - 1, x + 1); xx++) { sum += src[(yy * s.cols + xx) * 3 + c]; n++; }
          const j = (y * s.cols + x) * 3 + c;
          s.rgb[j] = src[j] + (sum / n - src[j]) * a;
        }
      }
    }
    return { x0, y0, x1, y1 };
  }

  function strokeMove(pt) {
    const st = P.stroke;
    if (!st) return;
    const s = sess();
    const x = clamp(pt.x, 0, s.cols - 0.001), y = clamp(snapY(pt.y), 0, ROWS - 0.001);
    let box;
    if (st.tool === 'line' || st.tool === 'grad') {
      // Redrawn from the start point each move.
      if (st.prevBox) {
        for (let yy = st.prevBox.y0; yy < st.prevBox.y1; yy++) st.mask.fill(0, yy * s.cols + st.prevBox.x0, yy * s.cols + st.prevBox.x1);
      }
      st.last = { x, y };
      box = segment(st.start.x, st.start.y, x, y);
      const restore = st.prevBox ? growBox(st.prevBox, box.x0, box.y0, box.x1, box.y1) : box;
      composite(restore);
      st.prevBox = box;
      box = restore;
    } else if (st.tool === 'blur') {
      box = blurDab(x, y);
      st.last = { x, y };
    } else {
      box = segment(st.last.x, st.last.y, x, y);
      st.last = { x, y };
      composite(box);
    }
    st.bbox = growBox(st.bbox, box.x0, box.y0, box.x1, box.y1);
    markChanged(box.x0, box.y0, box.x1, box.y1);
  }

  function endStroke() {
    const st = P.stroke;
    P.stroke = null;
    if (!st || !st.bbox) return;
    pushUndo(st.bbox, st.base);
    P.commitWanted = true;
    scheduleFlush();
  }

  function cancelStroke() {
    const st = P.stroke;
    P.stroke = null;
    if (!st) return;
    const s = sess();
    if (st.bbox) {
      const b = st.bbox;
      for (let y = b.y0; y < b.y1; y++) {
        const a = (y * s.cols + b.x0) * 3;
        s.rgb.set(st.base.subarray(a, (y * s.cols + b.x1) * 3), a);
      }
      markChanged(b.x0, b.y0, b.x1, b.y1);
    }
  }

  // --- undo ----------------------------------------------------------------------

  function copyRect(src, cols, b) {
    const w = b.x1 - b.x0, out = new Uint8ClampedArray(w * (b.y1 - b.y0) * 3);
    for (let y = b.y0; y < b.y1; y++) out.set(src.subarray((y * cols + b.x0) * 3, (y * cols + b.x1) * 3), (y - b.y0) * w * 3);
    return out;
  }

  function pasteRect(dst, cols, b, data) {
    const w = b.x1 - b.x0;
    for (let y = b.y0; y < b.y1; y++) dst.set(data.subarray((y - b.y0) * w * 3, (y - b.y0 + 1) * w * 3), (y * cols + b.x0) * 3);
  }

  function pushUndo(box, base) {
    const s = sess();
    P.undo.push({ box, before: copyRect(base, s.cols, box), after: copyRect(s.rgb, s.cols, box) });
    if (P.undo.length > MAX_UNDO) P.undo.shift();
    P.redo = [];
    renderUndo();
  }

  function undoStep(dir) {
    const s = sess();
    if (!s) return;
    const from = dir < 0 ? P.undo : P.redo, to = dir < 0 ? P.redo : P.undo;
    const e = from.pop();
    if (!e) return;
    pasteRect(s.rgb, s.cols, e.box, dir < 0 ? e.before : e.after);
    to.push(e);
    markChanged(e.box.x0, e.box.y0, e.box.x1, e.box.y1);
    P.commitWanted = true;
    scheduleFlush();
    renderUndo();
  }

  function renderUndo() {
    if ($('paintUndoBtn')) $('paintUndoBtn').disabled = !P.undo.length;
    if ($('paintRedoBtn')) $('paintRedoBtn').disabled = !P.redo.length;
  }

  // --- sending -------------------------------------------------------------------

  function markChanged(x0, y0, x1, y1) {
    x0 = Math.max(0, Math.floor(x0)); y0 = Math.max(0, Math.floor(y0));
    const s = sess();
    x1 = Math.min(s.cols, Math.ceil(x1)); y1 = Math.min(ROWS, Math.ceil(y1));
    if (x1 <= x0 || y1 <= y0) return;
    updateOffscreen(x0, y0, x1, y1);
    P.dirty = growBox(P.dirty, x0, y0, x1, y1);
    P.changes = (P.changes || 0) + 1;
    P.saved = false;
    renderStatus();
    requestDraw();
    scheduleFlush();
    clearTimeout(P.idleTimer);
    P.idleTimer = setTimeout(() => { P.commitWanted = true; scheduleFlush(); }, IDLE_COMMIT_MS);
  }

  function b64(bytes) {
    let s = '';
    const CH = 0x8000;
    for (let i = 0; i < bytes.length; i += CH) s += String.fromCharCode.apply(null, bytes.subarray(i, i + CH));
    return btoa(s);
  }

  function b64ToBytes(str) {
    const bin = atob(str);
    const out = new Uint8ClampedArray(bin.length);
    for (let i = 0; i < bin.length; i++) out[i] = bin.charCodeAt(i);
    return out;
  }

  function scheduleFlush() {
    if (P.inflight || P.sendTimer) return;
    const wait = Math.max(0, SEND_MS - (performance.now() - P.lastSend));
    P.sendTimer = setTimeout(() => { P.sendTimer = null; flush(); }, wait);
  }

  async function flush() {
    const s = sess();
    if (!s || P.inflight) return;
    if (P.dirty) {
      const b = P.dirty;
      P.dirty = null;
      const rect = copyRect(s.rgb, s.cols, b);
      P.inflight = true;
      P.sendStart = performance.now();
      P.lastSend = P.sendStart;
      const slowTimer = setTimeout(() => { P.slow = true; renderStatus(); }, SLOW_MS);
      const { status, data } = await P.deps.api('POST', '/api/paint/stroke', {
        session: s.id, x: b.x0, y: b.y0, w: b.x1 - b.x0, h: b.y1 - b.y0, rgb: b64(rect),
      }, 0);
      clearTimeout(slowTimer);
      P.inflight = false;
      P.slow = false;
      renderStatus();
      if (status === 409 && data && data.stale) { await handleStale(data); return; }
      if (status !== 200) P.dirty = growBox(P.dirty, b.x0, b.y0, b.x1, b.y1);  // try again
      if (P.dirty) { scheduleFlush(); return; }
    }
    // While the "used by other patches" question is open or was declined,
    // the picture still sounds but is written only by SAVE.
    if (P.commitWanted && !P.stroke && !P.committing && P.sharedAsk !== 'asking' && P.sharedAsk !== 'held') {
      P.commitWanted = false;
      await commit(P.sharedAsk === 'force' ? { forceOverwrite: true } : {});
    }
  }

  async function commit(opts) {
    const s = sess();
    if (!s) return;
    if (P.inflight || P.dirty) { P.commitWanted = true; scheduleFlush(); return; }
    P.committing = true;
    renderStatus();
    // v0.99.29 (S1): painting goes on while the device writes the picture: what
    // was painted meanwhile is not in the file yet.
    const changes = P.changes;
    const { status, data } = await P.deps.api('POST', '/api/paint/commit', { session: s.id, ...opts }, 0);
    P.committing = false;
    if (P.commitWanted) scheduleFlush();
    if (status === 200 && data && data.ok) {
      s.target = data.path;
      keepBase(data.path, s.base);
      if (sess() === s) P.saved = !P.dirty && P.changes === changes;
      renderStatus();
      if (opts.saveAs) P.deps.showToast(tr('web.paint_saved_as', [data.name]));
      scheduleRefresh(80);
      return;
    }
    renderStatus();
    if (status === 409 && data && data.stale) {
      const quiet = await handleStale(data);
      if (quiet && opts.saveAs && !P.dirty) await commit(opts);
      return;
    }
    if (status === 409 && data && (data.shared || data.exists)) {
      if (P.sharedAsk === 'asking') return;
      P.sharedAsk = 'asking';
      openSharedModal(data, opts);
      return;
    }
    P.deps.showToast((data && data.error) || tr('save.failed', ['']));
  }

  // The device ended the session. Ended because this page left PAINT or nobody
  // painted for a while ("left" / "idle"): begun again quietly, the canvas here
  // (and its undo) kept and sent again when it had unsaved paint. Ended because
  // the slot now names another picture: begun again on that picture.
  async function handleStale(data) {
    const quiet = !!(data && (data.ended === 'idle' || data.ended === 'left'));
    const old = P.session;
    const keep = quiet && old ? { rgb: old.rgb, base: old.base, cols: old.cols, undo: P.undo, redo: P.redo, saved: P.saved } : null;
    if (!quiet) P.deps.showToast(tr('web.paint_stale'));
    P.dirty = null;
    P.commitWanted = false;
    P.session = null;
    await begin('slot');
    const s = sess();
    if (!keep || !s || s.cols !== keep.cols || s.rgb.length !== keep.rgb.length) return quiet;
    s.rgb = keep.rgb;
    if (keep.base && keep.base.length === s.rgb.length) s.base = keep.base;
    P.undo = keep.undo;
    P.redo = keep.redo;
    rebuildOffscreen();
    renderUndo();
    requestDraw();
    if (!keep.saved) {
      P.saved = false;
      P.dirty = { x0: 0, y0: 0, x1: s.cols, y1: ROWS };
      P.commitWanted = true;
      renderStatus();
      scheduleFlush();
    }
    return quiet;
  }

  // Tells the device this page is done painting: the session's copies and work
  // buffers are released there. Unsaved paint is written first (the page left
  // PAINT); a page being closed cannot wait, so then only a saved session ends
  // (an unsaved one is written and ended by the device's idle timer).
  async function endSession() {
    const s = sess();
    if (!s || P.ending) return;
    P.ending = true;
    try {
      if (!P.saved) {
        P.commitWanted = true;
        await flush();
        for (let k = 0; k < 40 && (P.inflight || P.committing || P.dirty) && !P.active; k++)
          await new Promise((r) => setTimeout(r, 50));
      }
      // Coming back to PAINT meanwhile, or a "used by other patches" question
      // still open: the session stays.
      if (P.active || sess() !== s || !P.saved || P.sharedAsk === 'asking' || P.sharedAsk === 'held') return;
      P.session = null;
      P.devImg = null;
      await P.deps.api('POST', '/api/paint/end', { session: s.id }, 0);
    } finally {
      P.ending = false;
    }
  }

  function endOnPageHide() {
    const s = sess();
    if (!s) return;
    const unsaved = !P.saved || P.dirty;
    const body = unsaved ? null : JSON.stringify({ session: s.id });
    if (unsaved) {
      // Written now if it can be (the stroke in flight is not waited for).
      if (P.dirty || P.inflight) return;
      try {
        fetch('/api/paint/commit', {
          method: 'POST', credentials: 'same-origin', keepalive: true,
          headers: { 'X-OG-Web': '1', 'Content-Type': 'application/json' },
          body: JSON.stringify({ session: s.id, wait: true }),  // v0.99.29: after a file being saved
        }).catch(() => {});
      } catch (_) {}
      return;
    }
    try {
      fetch('/api/paint/end', {
        method: 'POST', credentials: 'same-origin', keepalive: true,
        headers: { 'X-OG-Web': '1', 'Content-Type': 'application/json' },
        body,
      }).catch(() => {});
    } catch (_) {}
    P.session = null;
  }

  // --- session ---------------------------------------------------------------------

  async function begin(mode, cols) {
    if (!P.deps || P.beginning) return;
    P.beginning = true;
    const { status, data } = await P.deps.api('POST', '/api/paint/begin', { slot: P.slot, mode, cols: cols || P.newCols }, 0);
    P.beginning = false;
    if (status !== 200 || !data || !data.ok) {
      P.deps.showToast((data && data.error) || 'begin failed');
      return;
    }
    P.session = {
      id: data.session, slot: data.slot, cols: data.cols, colRepeat: data.colRepeat, rowRepeat: data.rowRepeat,
      fileW: data.fileW, fileH: data.fileH, rgb: b64ToBytes(data.rgb), target: data.target || '',
    };
    P.session.base = sessionBase(P.session);
    P.undo = []; P.redo = [];
    P.dirty = null;
    P.sharedAsk = 'none';
    P.saved = mode !== 'blank';
    if (mode === 'blank') P.commitWanted = true;
    renderUndo();
    rebuildOffscreen();
    layoutCanvas();
    requestDraw();
    renderStatus();
    if (mode === 'blank') scheduleFlush();
  }

  async function refresh() {
    if (!P.deps) return;
    if (P.pendingOpenSlot) { P.slot = P.pendingOpenSlot; P.pendingOpenSlot = 0; P.session = null; }
    const { status, data } = await P.deps.api('GET', `/api/paint/state?slot=${P.slot}&user=${P.user}`);
    if (status !== 200 || !data || !data.ok) return;
    P.data = data;
    P.pending = !!data.pending;
    if (!P.session || P.session.slot !== P.slot) await begin('slot');
    renderAll();
    if (P.mode === 'develop') fetchDeveloped(true);
  }

  function scheduleRefresh(ms = 250) {
    clearTimeout(P.refreshTimer);
    P.refreshTimer = setTimeout(async () => {
      if (!P.active || !P.deps) return;
      const { status, data } = await P.deps.api('GET', `/api/paint/state?slot=${P.slot}&user=${P.user}`);
      if (status !== 200 || !data || !data.ok) return;
      P.data = data;
      P.pending = !!data.pending;
      renderSide();
      renderHeader();
      layoutCanvas();
      requestDraw();
    }, ms);
  }

  async function fetchDeveloped(force) {
    const sel = P.data && P.data.sel;
    if (!sel || !sel.devCols) { P.devImg = null; requestDraw(); return; }
    const serial = P.gridSerial[P.slot - 1] || 0;
    if (!force && serial === P.devSerial) return;
    P.devSerial = serial;
    const img = new Image();
    img.onload = () => { P.devImg = img; layoutCanvas(); requestDraw(); };
    img.src = `/api/paint/developed?slot=${P.slot}&s=${serial}&t=${Date.now()}`;
  }

  // --- develop edits ------------------------------------------------------------------

  function queueDev(panel, row, v) {
    P.devQueue.set(`${panel},${row}`, v);
    scheduleDevFlush();
    requestDraw();
  }

  function scheduleDevFlush() {
    if (P.devInflight || P.devTimer) return;
    P.devTimer = setTimeout(() => { P.devTimer = null; flushDev(); }, SEND_MS);
  }

  async function flushDev(extra) {
    if (P.devInflight) { scheduleDevFlush(); return; }
    const edits = [];
    P.devQueue.forEach((v, k) => { const [p, r] = k.split(',').map(Number); edits.push([p, r, v]); });
    const body = { slot: P.slot, edits, ...(extra || {}) };
    if (P.devCurve) { body.curve = P.devCurve; }
    if (!edits.length && !body.curve && body.resetPanel === undefined) return;
    // What is on its way stays what the page shows until the answer comes.
    P.devSent = new Map(P.devQueue);
    P.curveSent = body.curve || null;
    P.devQueue.clear();
    P.devCurve = null;
    P.devInflight = true;
    const { status, data } = await P.deps.api('POST', '/api/paint/develop', body, 0);
    P.devInflight = false;
    P.devSent = new Map();
    P.curveSent = null;
    if (status === 200 && data && data.ok && P.data && P.data.sel) {
      P.data.sel.rows = data.rows;
      if (P.curveDrag < 0) P.data.sel.curve = data.curve;
      else P.data.sel.curve.lut = data.curve.lut;
      P.data.sel.identity = data.identity;
      P.pending = !!data.pending;
      renderRows();
      renderStatus();
      drawCurve();
      requestDraw();
    }
    if (P.devQueue.size || P.devCurve) scheduleDevFlush();
    else scheduleRefresh(400);
  }

  // --- rendering: header, side panel ----------------------------------------------------

  function renderAll() {
    renderHeader();
    renderTools();
    renderSide();
    renderStatus();
    renderUndo();
    layoutCanvas();
    requestDraw();
  }

  function renderHeader() {
    const sel = P.data && P.data.sel;
    const s = sess();
    if ($('paintSlotBadge')) $('paintSlotBadge').textContent = `image:${P.slot}`;
    let meta = sel && sel.name ? sel.name : tr('web.paint_empty');
    if (s) meta += ` · ${s.cols} × ${ROWS}`;
    if ($('paintMeta')) { $('paintMeta').textContent = meta; $('paintMeta').title = meta; }
    document.querySelectorAll('#paintModeSeg .env-seg-btn').forEach((b) => b.classList.toggle('active', b.dataset.mode === P.mode));
    // Caption: what the lines mean.
    const g = sel && sel.guides;
    let lines = tr('web.paint_caption_lines_oct');
    if (g && g.scale) lines = tr('web.paint_caption_lines_scale', [g.scale]);
    else if (g && g.notes) lines = tr('web.paint_caption_lines_semi');
    if ($('paintCaption')) $('paintCaption').textContent = tr('web.paint_caption', [lines]);
  }

  function renderStatus() {
    const el = $('paintStatus');
    if (!el) return;
    if (P.pending || P.slow) {
      el.textContent = `● ${tr('web.paint_developing')}`;
      el.className = 'paint-status busy';
    } else if (P.committing) {
      el.textContent = `● ${tr('web.paint_saving')}`;
      el.className = 'paint-status busy';
    } else if (P.saved) {
      el.textContent = `● ${tr('web.paint_saved')}`;
      el.className = 'paint-status ok';
    } else {
      el.textContent = `● ${tr('web.paint_unsaved')}`;
      el.className = 'paint-status warn';
    }
    el.title = el.textContent.replace(/^● /, '');
  }

  function renderTools() {
    const bar = $('paintToolBar');
    if (!bar) return;
    bar.innerHTML = '';
    TOOLS.forEach((t) => {
      const b = document.createElement('button');
      b.type = 'button';
      b.className = 'wtool-btn' + (P.tool === t ? ' active' : '');
      b.textContent = `${TOOL_ICONS[t]} ${tr(`web.paint_tool_${t}`)}`;
      b.onclick = () => { P.tool = t; renderTools(); renderSide(); layoutCanvas(); requestDraw(); };
      bar.appendChild(b);
    });
    const sep = document.createElement('span');
    sep.className = 'paint-tool-sep';
    bar.appendChild(sep);
    const u = document.createElement('button');
    u.type = 'button'; u.id = 'paintUndoBtn'; u.className = 'wtool-btn'; u.textContent = `↶ ${tr('web.paint_undo')}`;
    u.onclick = () => undoStep(-1);
    const r = document.createElement('button');
    r.type = 'button'; r.id = 'paintRedoBtn'; r.className = 'wtool-btn'; r.textContent = `↷ ${tr('web.paint_redo')}`;
    r.onclick = () => undoStep(1);
    bar.append(u, r);
    bar.classList.toggle('hidden', P.mode !== 'paint');
    renderUndo();
    renderZoomCtl();
  }

  // Zoom buttons over the picture's corner (always in reach, also on a phone
  // where the tool bar scrolls): out, the zoom, in, whole picture. Two
  // fingers pinch as well.
  function renderZoomCtl() {
    const box = $('paintZoomCtl');
    if (!box) return;
    box.innerHTML = '';
    const mk = (id, text, title, fn) => {
      const b = document.createElement('button');
      b.type = 'button'; b.id = id; b.className = 'paint-zoom-btn';
      b.textContent = text; b.title = title; b.setAttribute('aria-label', title);
      b.onclick = fn;
      return b;
    };
    const zl = document.createElement('span');
    zl.id = 'paintZoomLabel'; zl.className = 'paint-zoom-label';
    box.append(mk('paintZoomOut', '−', tr('web.paint_zoom_out'), () => zoomStep(-1)), zl,
      mk('paintZoomIn', '+', tr('web.paint_zoom'), () => zoomStep(1)),
      mk('paintZoomFit', `⤢ ${tr('web.paint_fit')}`, tr('web.paint_fit'), () => setZoom(1)));
    renderZoom();
  }

  function sliderRow(label, min, max, step, value, fmt, onInput) {
    const row = document.createElement('div');
    row.className = 'env-ctrl-row';
    const l = document.createElement('span');
    l.className = 'env-lbl paint-lbl';
    l.textContent = label;
    const inp = document.createElement('input');
    inp.type = 'range'; inp.className = 'env-slider'; inp.min = min; inp.max = max; inp.step = step; inp.value = value;
    const v = document.createElement('span');
    v.className = 'env-readout';
    v.textContent = fmt(value);
    inp.oninput = () => { const x = Number(inp.value); v.textContent = fmt(x); onInput(x); };
    row.append(l, inp, v);
    return row;
  }

  function card(title) {
    const c = document.createElement('section');
    c.className = 'env-card';
    const h = document.createElement('div');
    h.className = 'env-card-head';
    const t = document.createElement('span');
    t.className = 'env-card-title';
    t.textContent = title;
    h.appendChild(t);
    c.appendChild(h);
    return c;
  }

  function segButtons(items, current, onPick) {
    const w = document.createElement('div');
    w.className = 'env-seg-pills';
    items.forEach(([val, label]) => {
      const b = document.createElement('button');
      b.type = 'button';
      b.className = 'env-seg-btn' + (val === current ? ' active' : '');
      b.textContent = label;
      b.onclick = () => onPick(val);
      w.appendChild(b);
    });
    return w;
  }

  function renderSide() {
    const side = $('paintSide');
    if (!side) return;
    side.innerHTML = '';
    // A phone shows the image slots above the picture (the picture then stays
    // at the top while the settings scroll under it); a PC at the side.
    const top = $('paintSlotTop');
    P.slotTopPhone = window.innerWidth < 1024;
    if (top) top.innerHTML = '';
    (P.slotTopPhone && top ? top : side).appendChild(slotCard());
    // The caption leaves the pinned part on a phone (it goes under it).
    const cap = $('paintCaption'), main = document.querySelector('#viewPaint .paint-main-col');
    if (cap && main) {
      if (P.slotTopPhone) { if (cap.parentNode === main) main.after(cap); }
      else if (cap.parentNode !== main) main.appendChild(cap);
    }
    if (P.mode === 'paint') {
      side.appendChild(brushCard());
      side.appendChild(colorCard());
      side.appendChild(guideCard());
      side.appendChild(canvasCard());
    } else {
      side.appendChild(developCard());
    }
    side.appendChild(usedCard());
  }

  function slotCard() {
    const c = card(tr('web.paint_target'));
    const grid = document.createElement('div');
    grid.className = 'paint-slot-grid';
    const slots = (P.data && P.data.slots) || [];
    for (let i = 1; i <= 4; i++) {
      const info = slots[i - 1] || {};
      const b = document.createElement('button');
      b.type = 'button';
      b.className = 'paint-slot-btn' + (i === P.slot ? ' active' : '') + (info.source ? '' : ' empty');
      const top = document.createElement('span');
      top.className = 'paint-slot-num';
      top.textContent = `img:${i}${info.version ? ` ${info.version}` : ''}`;
      const name = document.createElement('span');
      name.className = 'paint-slot-name';
      name.textContent = info.name || '—';
      b.append(top, name);
      b.title = info.source || '';
      b.onclick = () => selectSlot(i);
      grid.appendChild(b);
    }
    c.appendChild(grid);
    const row = document.createElement('div');
    row.className = 'paint-save-row';
    const save = document.createElement('button');
    save.type = 'button'; save.className = 'btn pri btn-sm'; save.textContent = tr('web.paint_save');
    save.onclick = () => {
      P.commitWanted = false;
      if (P.sharedAsk === 'held') P.sharedAsk = 'none';
      commit(P.sharedAsk === 'force' ? { forceOverwrite: true } : {});
    };
    const saveAs = document.createElement('button');
    saveAs.type = 'button'; saveAs.className = 'btn btn-sm'; saveAs.textContent = tr('web.paint_save_as');
    saveAs.onclick = () => openNameModal(tr('web.paint_new_name'), suggestName(), (name) => commit({ saveAs: name }));
    row.append(save, saveAs);
    c.appendChild(row);
    const note = document.createElement('div');
    note.className = 'paint-live-note';
    note.textContent = `● ${tr('web.paint_live_note')}`;
    c.appendChild(note);
    return c;
  }

  function suggestName() {
    const s = sess();
    const base = s && s.target ? s.target.split('/').pop().replace(/\.png$/i, '') : 'paint';
    return `${base}_2`;
  }

  function brushCard() {
    const c = card(tr(`web.paint_tool_${P.tool}`).toUpperCase());
    if (P.tool !== 'dot') {
      c.appendChild(sliderRow(tr('web.paint_size'), 1, 80, 1, P.size, (v) => `${v}px`, (v) => { P.size = v; requestDraw(); }));
    }
    if (P.tool !== 'eraser' && P.tool !== 'blur') {
      c.appendChild(sliderRow(tr('web.paint_bright'), 0, 100, 1, Math.round(P.bright * 100), (v) => `${v}%`, (v) => { P.bright = v / 100; drawWheel(); }));
    }
    if (P.tool !== 'dot') {
      c.appendChild(sliderRow(tr('web.paint_opacity'), 5, 100, 1, Math.round(P.opacity * 100), (v) => `${v}%`, (v) => { P.opacity = v / 100; }));
      c.appendChild(sliderRow(tr('web.paint_soft'), 0, 100, 1, Math.round(P.soft * 100), (v) => `${v}%`, (v) => { P.soft = v / 100; }));
    }
    if (P.tool === 'grad') {
      const row = document.createElement('div');
      row.className = 'env-ctrl-row';
      const l = document.createElement('span'); l.className = 'env-lbl paint-lbl'; l.textContent = tr('web.paint_grad_dir');
      row.append(l, segButtons([[true, tr('web.paint_grad_out')], [false, tr('web.paint_grad_in')]], P.gradOut, (v) => { P.gradOut = v; renderSide(); }));
      c.appendChild(row);
    }
    if (P.tool !== 'dot' && P.tool !== 'blur' && P.tool !== 'eraser') {
      const row = document.createElement('label');
      row.className = 'paint-check';
      const cb = document.createElement('input');
      cb.type = 'checkbox'; cb.checked = P.snap;
      cb.onchange = () => { P.snap = cb.checked; };
      row.append(cb, document.createTextNode(` ${tr('web.paint_snap')}`));
      c.appendChild(row);
    }
    if (P.tool === 'dot') {
      const relayout = () => { layoutCanvas(); requestDraw(); renderSide(); };
      const kind = document.createElement('div');
      kind.className = 'env-ctrl-row';
      const kl = document.createElement('span'); kl.className = 'env-lbl paint-lbl'; kl.textContent = tr('web.paint_cells');
      kind.append(kl, segButtons([['square', tr('web.paint_grid_square')], ['beat', tr('web.paint_grid_beat')]], P.dotGrid,
        (v) => { P.dotGrid = v; relayout(); }));
      kind.id = 'paintDotGridRow';
      c.appendChild(kind);
      if (!beatGrid()) {
        const row = document.createElement('div');
        row.className = 'env-ctrl-row';
        const l = document.createElement('span'); l.className = 'env-lbl paint-lbl'; l.textContent = tr('web.paint_cell_size');
        row.append(l, segButtons([[2, tr('web.paint_size_fine')], [4, tr('web.paint_size_normal')], [8, tr('web.paint_size_coarse')]],
          P.dotSize, (v) => { P.dotSize = v; relayout(); }));
        row.id = 'paintDotSizeRow';
        c.appendChild(row);
        return c;
      }
      const g = guides();
      const row = document.createElement('div');
      row.className = 'env-ctrl-row';
      const l = document.createElement('span'); l.className = 'env-lbl paint-lbl'; l.textContent = tr('web.paint_cell_div');
      const sel = document.createElement('select');
      sel.id = 'paintDotDivSel';
      sel.className = 'pfield-sel env-sel';
      if (g && g.synced) {
        SYNC_DIVS.forEach((d) => { const o = document.createElement('option'); o.value = d; o.textContent = `1/${d}`; o.selected = d === P.syncDiv; sel.appendChild(o); });
        sel.onchange = () => { P.syncDiv = Number(sel.value); layoutCanvas(); requestDraw(); };
      } else {
        COL_DIVS.forEach((d) => { const o = document.createElement('option'); o.value = d; o.textContent = tr('web.paint_cells_cols', [d]); o.selected = d === P.colDiv; sel.appendChild(o); });
        sel.onchange = () => { P.colDiv = Number(sel.value); layoutCanvas(); requestDraw(); };
      }
      row.append(l, sel);
      c.appendChild(row);
    }
    return c;
  }

  function colorCard() {
    const c = card(tr('web.paint_color'));
    const wrap = document.createElement('div');
    wrap.className = 'paint-color-wrap';
    const wheel = document.createElement('canvas');
    wheel.id = 'paintWheel';
    wheel.className = 'paint-wheel';
    wheel.width = 240; wheel.height = 240;
    const side = document.createElement('div');
    side.className = 'paint-color-side';
    const chips = document.createElement('div');
    chips.className = 'paint-color-chips';
    [[-1, tr('web.paint_color_l'), 'l'], [0, tr('web.paint_color_c'), 'c'], [1, tr('web.paint_color_r'), 'r']].forEach(([x, label, k]) => {
      const b = document.createElement('button');
      b.type = 'button';
      b.className = `paint-chip paint-chip-${k}` + (Math.abs(P.color.x - x) < 0.02 ? ' active' : '');
      b.textContent = label;
      b.onclick = () => { P.color = { x, y: 0 }; renderSide(); };
      chips.appendChild(b);
    });
    const sw = document.createElement('div');
    sw.className = 'paint-swatch';
    sw.id = 'paintSwatch';
    sw.style.background = cssColor(P.color, P.bright);
    const fut = document.createElement('div');
    fut.className = 'paint-color-future';
    fut.textContent = tr('web.paint_color_future');
    side.append(chips, sw, fut);
    wrap.append(wheel, side);
    c.appendChild(wrap);
    const pick = (ev) => {
      const r = wheel.getBoundingClientRect();
      const x = ((ev.clientX - r.left) / r.width) * 2 - 1;
      // Only the R / G axis is used today: the B / Y direction stays at 0.
      P.color = { x: clamp(x / 0.9, -1, 1), y: 0 };
      drawWheel();
      chips.querySelectorAll('.paint-chip').forEach((b) => b.classList.remove('active'));
    };
    wheel.addEventListener('pointerdown', (ev) => { wheel.setPointerCapture(ev.pointerId); pick(ev); });
    wheel.addEventListener('pointermove', (ev) => { if (wheel.hasPointerCapture(ev.pointerId)) pick(ev); });
    requestAnimationFrame(drawWheel);
    return c;
  }

  function drawWheel() {
    const wheel = $('paintWheel');
    if (!wheel) return;
    const ctx = wheel.getContext('2d');
    const W = wheel.width, R = W / 2 * 0.9, cx = W / 2, cy = W / 2;
    const img = ctx.createImageData(W, W);
    for (let y = 0; y < W; y++) {
      for (let x = 0; x < W; x++) {
        const dx = (x - cx) / R, dy = (y - cy) / R;
        const d = Math.hypot(dx, dy);
        const o = (y * W + x) * 4;
        if (d > 1) { img.data[o + 3] = 0; continue; }
        const [r, g, b] = colorRgb({ x: dx, y: 0 }, 1);
        // The B / Y direction is shown faded (kept for a later axis).
        const fade = 1 - Math.min(1, Math.abs(dy)) * 0.72;
        img.data[o] = r * fade; img.data[o + 1] = g * fade; img.data[o + 2] = b * fade; img.data[o + 3] = 255;
      }
    }
    ctx.putImageData(img, 0, 0);
    ctx.strokeStyle = 'rgba(255,255,255,0.25)';
    ctx.setLineDash([4, 4]);
    ctx.beginPath(); ctx.moveTo(cx, cy - R); ctx.lineTo(cx, cy + R); ctx.stroke();
    ctx.setLineDash([]);
    ctx.fillStyle = 'rgba(233,236,242,0.6)';
    ctx.font = '700 15px JetBrains Mono, monospace';
    ctx.fillText('R', cx - R + 10, cy + 5);
    ctx.fillText('G', cx + R - 22, cy + 5);
    ctx.fillStyle = 'rgba(166,176,196,0.45)';
    ctx.fillText('B', cx - 5, cy - R + 20);
    ctx.fillText('Y', cx - 5, cy + R - 8);
    const mx = cx + P.color.x * R, my = cy + P.color.y * R;
    ctx.lineWidth = 3;
    ctx.strokeStyle = '#07090D';
    ctx.beginPath(); ctx.arc(mx, my, 9, 0, Math.PI * 2); ctx.stroke();
    ctx.lineWidth = 2;
    ctx.strokeStyle = '#fff';
    ctx.beginPath(); ctx.arc(mx, my, 9, 0, Math.PI * 2); ctx.stroke();
    const sw = $('paintSwatch');
    if (sw) sw.style.background = cssColor(P.color, P.bright);
  }

  function guideCard() {
    const sel = P.data && P.data.sel;
    const c = card(tr('web.paint_guides'));
    const s = document.createElement('select');
    s.className = 'pfield-sel env-sel';
    const users = (sel && sel.users) || [];
    if (!users.length) {
      const o = document.createElement('option'); o.textContent = tr('web.paint_guides_none'); s.appendChild(o); s.disabled = true;
    } else {
      users.forEach((u, i) => { const o = document.createElement('option'); o.value = i; o.textContent = u.label; o.selected = i === P.user; s.appendChild(o); });
      s.onchange = () => { P.user = Number(s.value); scheduleRefresh(0); };
    }
    c.appendChild(s);
    return c;
  }

  function canvasCard() {
    const c = card(tr('web.paint_new'));
    const row = document.createElement('div');
    row.className = 'paint-save-row';
    const over = document.createElement('button');
    over.type = 'button'; over.className = 'btn btn-sm'; over.textContent = tr('web.paint_over_photo');
    over.onclick = () => begin('slot');
    const colsSel = document.createElement('select');
    colsSel.className = 'pfield-sel env-sel paint-cols-sel';
    ((P.data && P.data.columns) || [64, 128, 256, 512, 1024]).forEach((n) => {
      const o = document.createElement('option'); o.value = n; o.textContent = `${n} ${tr('web.paint_new_cols')}`; o.selected = n === P.newCols; colsSel.appendChild(o);
    });
    colsSel.onchange = () => { P.newCols = Number(colsSel.value); };
    const nb = document.createElement('button');
    nb.type = 'button'; nb.className = 'btn btn-sm pri'; nb.textContent = tr('web.paint_new');
    nb.onclick = () => openConfirm(tr('web.paint_new_confirm', [P.slot, P.newCols]), () => begin('blank', P.newCols));
    row.append(over, colsSel, nb);
    c.appendChild(row);
    return c;
  }

  function usedCard() {
    const sel = P.data && P.data.sel;
    const c = card(tr('web.paint_used_by'));
    const list = document.createElement('div');
    list.className = 'env-uses-list';
    const used = (sel && sel.usedBy) || [];
    if (!used.length) {
      const d = document.createElement('div'); d.className = 'paint-muted'; d.textContent = tr('web.paint_unused'); list.appendChild(d);
    }
    used.forEach((u) => { const d = document.createElement('div'); d.className = 'paint-use'; d.textContent = u; list.appendChild(d); });
    c.appendChild(list);
    return c;
  }

  // --- develop panel ----------------------------------------------------------------

  function developCard() {
    const c = card('DEVELOP');
    const tabs = document.createElement('div');
    tabs.className = 'paint-dev-tabs';
    PANELS.forEach((name, i) => {
      const b = document.createElement('button');
      b.type = 'button';
      b.className = 'env-seg-btn' + (i === P.panel ? ' active' : '');
      b.textContent = name;
      b.onclick = () => { P.panel = i; P.resetArmed = false; renderSide(); layoutCanvas(); requestDraw(); };
      tabs.appendChild(b);
    });
    c.appendChild(tabs);
    const body = document.createElement('div');
    body.id = 'paintDevBody';
    body.className = 'paint-dev-body';
    c.appendChild(body);
    const acts = document.createElement('div');
    acts.className = 'paint-save-row';
    const pre = document.createElement('button');
    pre.type = 'button'; pre.className = 'btn btn-sm'; pre.textContent = tr('web.paint_preset');
    pre.onclick = openPresetModal;
    const bef = document.createElement('button');
    bef.type = 'button'; bef.className = 'btn btn-sm paint-before-btn'; bef.textContent = tr('web.paint_before');
    const hold = (on) => (ev) => { ev.preventDefault(); P.before = on; layoutCanvas(); requestDraw(); };
    bef.addEventListener('pointerdown', hold(true));
    ['pointerup', 'pointerleave', 'pointercancel'].forEach((e) => bef.addEventListener(e, hold(false)));
    const rst = document.createElement('button');
    rst.type = 'button'; rst.className = 'btn btn-sm warn'; rst.id = 'paintResetBtn';
    rst.textContent = P.resetArmed ? tr('web.paint_reset_armed') : tr('web.paint_reset');
    rst.onclick = () => {
      if (!P.resetArmed) { P.resetArmed = true; rst.textContent = tr('web.paint_reset_armed'); return; }
      P.resetArmed = false;
      rst.textContent = tr('web.paint_reset');
      P.devQueue.clear();
      flushDev({ resetPanel: P.panel });
    };
    acts.append(pre, bef, rst);
    c.appendChild(acts);
    requestAnimationFrame(renderRows);
    return c;
  }

  function renderRows() {
    const body = $('paintDevBody');
    const sel = P.data && P.data.sel;
    if (!body || !sel || !sel.rows) return;
    if (P.panel === 1) { renderCurvePanel(body); return; }
    const panel = sel.rows[P.panel];
    // Keep the slider being dragged (no rebuild under the finger).
    if (body.dataset.panel === String(P.panel) && body.contains(document.activeElement) && document.activeElement.type === 'range') {
      panel.rows.forEach((r, i) => {
        const t = body.querySelector(`[data-row-text="${i}"]`);
        if (t) t.textContent = r.text;
      });
      return;
    }
    body.dataset.panel = String(P.panel);
    body.innerHTML = '';
    panel.rows.forEach((r, i) => {
      const row = document.createElement('div');
      row.className = 'env-ctrl-row paint-dev-row';
      const l = document.createElement('span');
      l.className = 'env-lbl paint-dev-lbl';
      l.textContent = r.label;
      l.title = 'double-click: default';
      l.ondblclick = () => { queueDev(P.panel, i, r.def); };
      row.appendChild(l);
      if (r.kind === 2 || r.kind === 3) {
        const items = r.kind === 2 ? [[0, 'BOTH'], [1, 'HORIZ'], [2, 'VERT']] : [[0, 'OFF'], [1, 'ON']];
        row.appendChild(segButtons(items, Math.round(r.v), (v) => { queueDev(P.panel, i, v); }));
      } else {
        const inp = document.createElement('input');
        inp.type = 'range'; inp.className = 'env-slider' + (r.kind === 0 ? ' bipolar' : '');
        inp.min = r.lo; inp.max = r.hi; inp.step = r.step; inp.value = r.v;
        inp.oninput = () => queueDev(P.panel, i, Number(inp.value));
        inp.ondblclick = () => { inp.value = r.def; queueDev(P.panel, i, r.def); };
        row.appendChild(inp);
      }
      const v = document.createElement('span');
      v.className = 'env-readout paint-dev-val';
      v.dataset.rowText = String(i);
      v.textContent = r.text;
      row.appendChild(v);
      body.appendChild(row);
    });
    const hint = document.createElement('div');
    hint.className = 'paint-muted';
    if (P.panel === 4) { hint.textContent = tr('web.paint_crop_hint'); body.appendChild(hint); }
  }

  // CURVE: the histogram, quarter lines, diagonal, the curve the device computes, the points.
  function renderCurvePanel(body) {
    if (body.dataset.panel !== '1') {
      body.dataset.panel = '1';
      body.innerHTML = '';
      const cv = document.createElement('canvas');
      cv.id = 'paintCurveCanvas';
      cv.className = 'paint-curve';
      cv.width = 512; cv.height = 512;
      const info = document.createElement('div');
      info.id = 'paintCurveInfo';
      info.className = 'paint-curve-info';
      const hint = document.createElement('div');
      hint.className = 'paint-muted';
      hint.textContent = tr('web.paint_curve_hint');
      body.append(cv, info, hint);
      wireCurve(cv);
    }
    drawCurve();
  }

  function curvePoints() {
    const sel = P.data && P.data.sel;
    return (P.devCurve || P.curveSent || (sel && sel.curve && sel.curve.points) || [[0, 0], [255, 255]]).map((p) => [p[0], p[1]]);
  }

  function drawCurve() {
    const cv = $('paintCurveCanvas');
    const sel = P.data && P.data.sel;
    if (!cv || !sel) return;
    const ctx = cv.getContext('2d');
    const W = cv.width, H = cv.height;
    ctx.fillStyle = '#05070B';
    ctx.fillRect(0, 0, W, H);
    const hist = sel.hist || [];
    ctx.fillStyle = 'rgba(166,176,196,0.18)';
    hist.forEach((h, i) => { const bw = W / hist.length; ctx.fillRect(i * bw, H - h * H, bw - 1, h * H); });
    ctx.strokeStyle = 'rgba(255,255,255,0.10)';
    for (let k = 1; k < 4; k++) {
      ctx.beginPath(); ctx.moveTo(W * k / 4, 0); ctx.lineTo(W * k / 4, H); ctx.stroke();
      ctx.beginPath(); ctx.moveTo(0, H * k / 4); ctx.lineTo(W, H * k / 4); ctx.stroke();
    }
    ctx.setLineDash([6, 6]);
    ctx.beginPath(); ctx.moveTo(0, H); ctx.lineTo(W, 0); ctx.stroke();
    ctx.setLineDash([]);
    const lut = (sel.curve && sel.curve.lut) || [];
    ctx.strokeStyle = '#E9ECF2';
    ctx.lineWidth = 3;
    ctx.beginPath();
    lut.forEach((v, i) => { const x = (i / (lut.length - 1)) * W, y = H - v * H; if (i) ctx.lineTo(x, y); else ctx.moveTo(x, y); });
    ctx.stroke();
    ctx.lineWidth = 1;
    const pts = curvePoints();
    pts.forEach((p, i) => {
      const x = p[0] / 255 * W, y = H - p[1] / 255 * H;
      ctx.fillStyle = i === P.curveSel ? '#fff' : '#FF4D5E';
      ctx.beginPath(); ctx.arc(x, y, i === P.curveSel ? 11 : 8, 0, Math.PI * 2); ctx.fill();
    });
    const info = $('paintCurveInfo');
    const sp = pts[clamp(P.curveSel, 0, pts.length - 1)];
    if (info && sp) info.textContent = `${tr('web.paint_point', [clamp(P.curveSel, 0, pts.length - 1) + 1])} · IN ${Math.round(sp[0])} · OUT ${Math.round(sp[1])}`;
  }

  function wireCurve(cv) {
    const toPt = (ev) => {
      const r = cv.getBoundingClientRect();
      return [clamp((ev.clientX - r.left) / r.width * 255, 0, 255), clamp((1 - (ev.clientY - r.top) / r.height) * 255, 0, 255)];
    };
    const near = (pts, q) => {
      const r = cv.getBoundingClientRect();
      const tol = 18 * 255 / r.width;
      let best = -1, bd = 1e9;
      pts.forEach((p, i) => { const d = Math.hypot(p[0] - q[0], p[1] - q[1]); if (d < bd) { bd = d; best = i; } });
      return bd <= tol ? best : -1;
    };
    const lutAt = (x) => {
      const lut = (P.data.sel.curve && P.data.sel.curve.lut) || [];
      if (!lut.length) return x;
      const f = x / 255 * (lut.length - 1), i = Math.floor(f), t = f - i;
      const a = lut[clamp(i, 0, lut.length - 1)], b = lut[clamp(i + 1, 0, lut.length - 1)];
      return (a + (b - a) * t) * 255;
    };
    cv.addEventListener('contextmenu', (ev) => ev.preventDefault());
    cv.addEventListener('pointerdown', (ev) => {
      const pts = curvePoints();
      const q = toPt(ev);
      let i = near(pts, q);
      if (ev.button === 2) {
        if (i > 0 && i < pts.length - 1) { pts.splice(i, 1); P.curveSel = Math.max(1, i - 1); P.devCurve = pts; scheduleDevFlush(); drawCurve(); }
        return;
      }
      if (i < 0) {
        if (pts.length >= 16) return;
        // A new point on the curve as it is (as + PT on the device).
        let at = pts.findIndex((p) => p[0] > q[0]);
        if (at <= 0) return;
        if (q[0] <= pts[at - 1][0] + 1 || q[0] >= pts[at][0] - 1) return;
        pts.splice(at, 0, [Math.round(q[0]), Math.round(lutAt(q[0]))]);
        i = at;
        P.devCurve = pts;
        scheduleDevFlush();
      }
      P.curveSel = i;
      P.curveDrag = i;
      cv.setPointerCapture(ev.pointerId);
      drawCurve();
    });
    cv.addEventListener('pointermove', (ev) => {
      if (P.curveDrag < 0 || !cv.hasPointerCapture(ev.pointerId)) return;
      const pts = curvePoints();
      const i = P.curveDrag;
      const q = toPt(ev);
      const lo = i === 0 ? 0 : pts[i - 1][0] + 1, hi = i === pts.length - 1 ? 255 : pts[i + 1][0] - 1;
      pts[i] = [i === 0 ? 0 : i === pts.length - 1 ? 255 : Math.round(clamp(q[0], lo, hi)), Math.round(q[1])];
      if (i === 0 || i === pts.length - 1) pts[i][0] = i === 0 ? pts[i][0] : 255;
      P.devCurve = pts;
      scheduleDevFlush();
      drawCurve();
    });
    const end = () => { P.curveDrag = -1; };
    cv.addEventListener('pointerup', end);
    cv.addEventListener('pointercancel', end);
    cv.addEventListener('dblclick', (ev) => {
      const pts = curvePoints();
      const i = near(pts, toPt(ev));
      if (i > 0 && i < pts.length - 1) { pts.splice(i, 1); P.curveSel = Math.max(1, i - 1); P.devCurve = pts; scheduleDevFlush(); drawCurve(); }
    });
  }

  // --- crop dragging on the picture ------------------------------------------------

  function cropPointerDown(pt) {
    const W = P.dispW, H = P.dispH;
    const c = cropRect(W, H);
    const x = pt.fx * W, y = pt.fy * H;
    const tol = 14;
    const near = (a, b) => Math.abs(a - b) <= tol;
    const edge = {
      l: near(x, c.x0) && y >= c.y0 - tol && y <= c.y1 + tol,
      r: near(x, c.x1) && y >= c.y0 - tol && y <= c.y1 + tol,
      t: near(y, c.y0) && x >= c.x0 - tol && x <= c.x1 + tol,
      b: near(y, c.y1) && x >= c.x0 - tol && x <= c.x1 + tol,
    };
    const any = edge.l || edge.r || edge.t || edge.b;
    const inside = x > c.x0 && x < c.x1 && y > c.y0 && y < c.y1;
    if (!any && !inside) return false;
    P.cropDrag = { edge, move: !any, fx: pt.fx, fy: pt.fy, start: [rowVal(4, 0), rowVal(4, 1), rowVal(4, 2), rowVal(4, 3)] };
    return true;
  }

  function cropPointerMove(pt) {
    const d = P.cropDrag;
    if (!d) return;
    const dx = (pt.fx - d.fx) * 100, dy = (pt.fy - d.fy) * 100;
    let [l, r, t, b] = d.start;
    if (d.move) {
      const mx = clamp(dx, -l, r), my = clamp(dy, -t, b);
      l += mx; r -= mx; t += my; b -= my;
    } else {
      if (d.edge.l) l = clamp(d.start[0] + dx, 0, 99 - r);
      if (d.edge.r) r = clamp(d.start[1] - dx, 0, 99 - l);
      if (d.edge.t) t = clamp(d.start[2] + dy, 0, 99 - b);
      if (d.edge.b) b = clamp(d.start[3] - dy, 0, 99 - t);
    }
    [l, r, t, b].forEach((v, i) => queueDev(4, i, Math.round(v)));
  }

  // --- pointer handling on the picture ------------------------------------------------

  function wireCanvas() {
    const cv = $('paintCanvas');
    const wrap = $('paintCanvasWrap');
    cv.addEventListener('contextmenu', (ev) => ev.preventDefault());
    cv.addEventListener('pointerdown', (ev) => {
      if (!sess()) return;
      P.pointers.set(ev.pointerId, { x: ev.clientX, y: ev.clientY });
      try { cv.setPointerCapture(ev.pointerId); } catch (e) { /* a pointer the browser no longer has */ }
      if (P.pointers.size >= 2) {
        // Two fingers: pinch to zoom, move to pan (the stroke begun is undone).
        cancelStroke();
        if (P.dotAction) {
          // The cell the first finger pressed is put back.
          const b = P.dotBox;
          if (b && P.dotBase) { sess().rgb.set(P.dotBase); markChanged(b.x0, b.y0, b.x1, b.y1); }
          P.dotAction = null;
          P.dotBase = null;
        }
        P.pan = { x: avgX(), y: avgY(), dist: spread(), zoom: P.zoom || 1 };
        P.rollDrag = null;
        return;
      }
      if (P.gx && ev.clientX - cv.getBoundingClientRect().left < visibleLeft() + P.gx) {
        // The note column: one finger scrolls the roll up and down.
        P.rollDrag = { y: ev.clientY, top: wrap.scrollTop };
        return;
      }
      const pt = eventToCanvas(ev);
      if (P.mode === 'develop') {
        if (P.panel === 4) cropPointerDown(pt);
        return;
      }
      if (P.tool === 'dot') {
        const c = findCell(pt.x, pt.y);
        if (!c) return;
        const s = sess();
        P.dotBase = s.rgb.slice();
        P.dotBox = null;
        P.dotAction = cellFilled(c) ? 'erase' : 'fill';
        P.dotLast = `${c.x0},${c.y0}`;
        P.dotPt = { x: pt.x, y: pt.y };
        if (paintCell(c, P.dotAction === 'fill')) P.dotBox = growBox(P.dotBox, c.x0, c.y0, c.x1, c.y1);
        return;
      }
      beginStroke(pt);
      strokeMove(pt);
    });
    cv.addEventListener('pointermove', (ev) => {
      const pt = eventToCanvas(ev);
      P.hover = pt;
      if (P.pointers.has(ev.pointerId)) P.pointers.set(ev.pointerId, { x: ev.clientX, y: ev.clientY });
      if (P.pan && P.pointers.size >= 2) {
        // Once per frame: zoom about the fingers' middle, then follow its move.
        if (!P.pan.queued) {
          P.pan.queued = true;
          requestAnimationFrame(() => {
            if (!P.pan) return;
            P.pan.queued = false;
            const mx = avgX(), my = avgY();
            wrap.scrollLeft -= mx - P.pan.x;
            wrap.scrollTop -= my - P.pan.y;
            P.pan.x = mx; P.pan.y = my;
            const d = spread();
            if (P.pan.dist > 20 && d > 20) setZoom(P.pan.zoom * d / P.pan.dist, mx, my);
          });
        }
        return;
      }
      if (P.rollDrag) {
        if (cv.hasPointerCapture(ev.pointerId)) wrap.scrollTop = P.rollDrag.top - (ev.clientY - P.rollDrag.y);
        return;
      }
      if (!cv.hasPointerCapture(ev.pointerId)) { if (P.mode === 'paint') requestDraw(); return; }
      if (P.mode === 'develop') { if (P.cropDrag) cropPointerMove(pt); return; }
      if (P.tool === 'dot' && P.dotAction) {
        // Every cell along the way (a quick drag skips over cells between events).
        const from = P.dotPt || pt;
        const steps = Math.max(1, Math.ceil(Math.max(Math.abs(pt.x - from.x), Math.abs(pt.y - from.y))));
        for (let k = 1; k <= steps; k++) {
          const t = k / steps;
          const c = findCell(from.x + (pt.x - from.x) * t, from.y + (pt.y - from.y) * t);
          if (c && `${c.x0},${c.y0}` !== P.dotLast) {
            P.dotLast = `${c.x0},${c.y0}`;
            if (paintCell(c, P.dotAction === 'fill')) P.dotBox = growBox(P.dotBox, c.x0, c.y0, c.x1, c.y1);
          }
        }
        P.dotPt = { x: pt.x, y: pt.y };
        return;
      }
      strokeMove(pt);
    });
    const up = (ev) => {
      P.pointers.delete(ev.pointerId);
      if (P.rollDrag) { P.rollDrag = null; return; }
      if (P.pan) { if (P.pointers.size < 2) P.pan = null; return; }
      if (P.cropDrag) { P.cropDrag = null; return; }
      if (P.dotAction) {
        if (P.dotBox) pushUndo(P.dotBox, P.dotBase);
        P.dotAction = null;
        P.dotBase = null;
        P.commitWanted = true;
        scheduleFlush();
        return;
      }
      endStroke();
    };
    cv.addEventListener('pointerup', up);
    cv.addEventListener('pointercancel', up);
    cv.addEventListener('pointerleave', () => { P.hover = null; requestDraw(); });
    // The note column follows a sideways scroll.
    wrap.addEventListener('scroll', () => { if (P.gx) requestDraw(); }, { passive: true });
    cv.addEventListener('wheel', (ev) => {
      if (P.mode !== 'paint' || P.tool === 'dot' || !(ev.ctrlKey || ev.altKey)) return;
      ev.preventDefault();
      P.size = clamp(P.size + (ev.deltaY < 0 ? 1 : -1), 1, 80);
      renderSide();
      requestDraw();
    }, { passive: false });
  }

  function avgX() {
    let s = 0;
    P.pointers.forEach((p) => { s += p.x; });
    return s / Math.max(1, P.pointers.size);
  }

  function avgY() {
    let s = 0;
    P.pointers.forEach((p) => { s += p.y; });
    return s / Math.max(1, P.pointers.size);
  }

  // The distance between the first two fingers (pinch).
  function spread() {
    const pts = [...P.pointers.values()];
    if (pts.length < 2) return 0;
    return Math.hypot(pts[0].x - pts[1].x, pts[0].y - pts[1].y);
  }

  // --- modals ----------------------------------------------------------------------

  function modal(title, bodyText, buttons, input) {
    closeModal();
    const bg = document.createElement('div');
    bg.id = 'paintModal';
    bg.className = 'modal-bg';
    const cardEl = document.createElement('div');
    cardEl.className = 'modal-card modal-sm';
    const h = document.createElement('h3');
    h.textContent = title;
    cardEl.appendChild(h);
    if (bodyText) { const p = document.createElement('p'); p.className = 'confirm-body'; p.textContent = bodyText; cardEl.appendChild(p); }
    let inp = null;
    if (input) {
      const f = document.createElement('div');
      f.className = 'field';
      const l = document.createElement('div'); l.className = 'field-lbl'; l.textContent = input.label;
      inp = document.createElement('input');
      inp.className = 'text-in'; inp.type = 'text'; inp.maxLength = 24; inp.value = input.value || '';
      inp.autocomplete = 'off'; inp.spellcheck = false;
      f.append(l, inp);
      cardEl.appendChild(f);
    }
    const acts = document.createElement('div');
    acts.className = 'unsaved-actions';
    buttons.forEach((b) => {
      const el = document.createElement('button');
      el.type = 'button'; el.className = `btn ${b.cls || ''}`; el.textContent = b.label; el.disabled = !!b.disabled;
      el.onclick = () => { const v = inp ? inp.value.trim() : ''; closeModal(); if (b.run) b.run(v); };
      acts.appendChild(el);
    });
    cardEl.appendChild(acts);
    bg.appendChild(cardEl);
    bg.addEventListener('click', (e) => { if (e.target === bg) closeModal(); });
    document.body.appendChild(bg);
    if (inp) inp.focus();
  }

  function closeModal() {
    const m = $('paintModal');
    if (m) m.remove();
    if (P.sharedAsk === 'asking') P.sharedAsk = 'held';
  }

  function openConfirm(text, run) {
    modal(tr('web.paint_new'), text, [{ label: tr('web.paint_ok'), cls: 'pri', run }, { label: tr('web.paint_cancel') }]);
  }

  function openNameModal(label, value, run) {
    modal(tr('web.paint_save_as'), '', [{ label: tr('web.paint_save'), cls: 'pri', run: (v) => { if (v) run(v); } }, { label: tr('web.paint_cancel') }], { label, value });
  }

  function openSharedModal(data, opts) {
    if (data.exists) {
      modal(tr('web.paint_save_as'), tr('web.paint_exists_body'), [
        { label: tr('web.paint_overwrite'), cls: 'warn', run: () => { P.sharedAsk = 'none'; commit({ ...opts, forceOverwrite: true }); } },
        { label: tr('web.paint_cancel'), run: () => { P.sharedAsk = 'none'; } },
      ]);
      return;
    }
    const body = data.factory ? tr('web.paint_factory_body') : tr('web.paint_shared_body', [(data.usedByPatches || []).join(', ')]);
    modal(tr('web.paint_shared_title'), body, [
      { label: tr('web.paint_save_as'), cls: 'pri', run: (v) => { P.sharedAsk = 'none'; commit({ saveAs: v || data.suggestedName }); } },
      { label: tr('web.paint_overwrite'), cls: 'warn', disabled: !!data.factory, run: () => { P.sharedAsk = 'force'; commit({ forceOverwrite: true }); } },
      { label: tr('web.paint_cancel'), run: () => { P.sharedAsk = 'held'; } },
    ], { label: tr('web.paint_new_name'), value: data.suggestedName || suggestName() });
  }

  function openPresetModal() {
    const list = (P.data && P.data.presets) || [];
    closeModal();
    const bg = document.createElement('div');
    bg.id = 'paintModal';
    bg.className = 'modal-bg';
    const cardEl = document.createElement('div');
    cardEl.className = 'modal-card modal-sm';
    const h = document.createElement('h3');
    h.textContent = tr('web.paint_preset');
    cardEl.appendChild(h);
    const ul = document.createElement('div');
    ul.className = 'paint-preset-list';
    const addBtn = document.createElement('button');
    addBtn.type = 'button'; addBtn.className = 'paint-preset-item add'; addBtn.textContent = tr('web.paint_preset_save');
    addBtn.onclick = () => {
      closeModal();
      modal(tr('web.paint_preset_save'), '', [{
        label: tr('web.paint_save'), cls: 'pri', run: (name) => savePreset(name, false),
      }, { label: tr('web.paint_cancel') }], { label: tr('web.paint_preset_name'), value: '' });
    };
    ul.appendChild(addBtn);
    list.forEach((p) => {
      const b = document.createElement('button');
      b.type = 'button'; b.className = 'paint-preset-item';
      b.textContent = p.user ? `${p.name}  (USER)` : p.name;
      b.onclick = async () => {
        const { status, data } = await P.deps.api('POST', '/api/paint/preset', { action: 'apply', slot: P.slot, name: p.name }, 0);
        if (status === 200 && data.ok && P.data && P.data.sel) {
          P.data.sel.rows = data.rows; P.data.sel.curve = data.curve; P.pending = !!data.pending;
          renderRows(); drawCurve(); renderStatus(); requestDraw();
          P.deps.showToast(tr('web.paint_preset_applied', [p.name]));
          scheduleRefresh(400);
        }
      };
      ul.appendChild(b);
    });
    cardEl.appendChild(ul);
    const acts = document.createElement('div');
    acts.className = 'unsaved-actions';
    const close = document.createElement('button');
    close.type = 'button'; close.className = 'btn'; close.textContent = tr('web.paint_cancel'); close.onclick = closeModal;
    acts.appendChild(close);
    cardEl.appendChild(acts);
    bg.appendChild(cardEl);
    bg.addEventListener('click', (e) => { if (e.target === bg) closeModal(); });
    document.body.appendChild(bg);
  }

  async function savePreset(name, force) {
    if (!name) return;
    const { status, data } = await P.deps.api('POST', '/api/paint/preset', { action: 'save', slot: P.slot, name, forceOverwrite: force }, 0);
    if (status === 200 && data.ok) { P.deps.showToast(tr('web.paint_preset_saved', [name])); scheduleRefresh(0); return; }
    if (status === 409 && data.exists) {
      modal(tr('web.paint_preset_save'), tr('web.paint_exists_body'), [
        { label: tr('web.paint_overwrite'), cls: 'warn', run: () => savePreset(name, true) }, { label: tr('web.paint_cancel') },
      ]);
      return;
    }
    P.deps.showToast((data && data.error) || tr('save.failed', ['']));
  }

  // --- slot / mode ---------------------------------------------------------------------

  async function selectSlot(i) {
    if (i === P.slot && sess()) return;
    // What was painted on the slot left is written first.
    P.slotWanted = i;
    const left = sess();
    for (let k = 0; k < 400 && left && sess() === left && !P.saved && P.sharedAsk !== 'asking' && P.sharedAsk !== 'held'; k++) {
      if (P.committing || P.inflight) {  // v0.99.29 (S1): a slow disk
        await new Promise((r) => setTimeout(r, 50));
        continue;
      }
      P.commitWanted = true;
      await flush();
      if (!P.committing && !P.inflight && !P.dirty) break;
    }
    if (P.slotWanted !== i) return;  // another slot was chosen meanwhile
    P.slot = i;
    P.user = 0;
    P.session = null;
    P.devImg = null;
    await refresh();
  }

  function setMode(m) {
    P.mode = m;
    P.before = false;
    P.zoom = 1;  // develop (and its crop frame) opens on the whole picture
    renderAll();
    if (m === 'develop') fetchDeveloped(true);
  }

  function applyLabels() {
    document.querySelectorAll('#paintModeSeg .env-seg-btn').forEach((b) => {
      b.textContent = tr(b.dataset.mode === 'paint' ? 'web.paint_mode_paint' : 'web.paint_mode_develop');
    });
    if (P.data) renderAll();
  }

  function setTabActive(a) {
    P.active = !!a;
    if (P.active) requestAnimationFrame(() => { layoutCanvas(); requestDraw(); });
    else if (sess()) endSession();
  }

  function onStateEvent() {
    if (P.active) scheduleRefresh(300);
  }

  function onPaintEvent(d) {
    if (!d) return;
    const was = P.pending;
    P.pending = !!d.pending;
    if (Array.isArray(d.grid)) P.gridSerial = d.grid;
    if (Array.isArray(d.pixels)) P.pixelsRev = d.pixels;
    if (!P.active) return;
    if (was !== P.pending) renderStatus();
    if (P.mode === 'develop') fetchDeveloped(false);
    if (was && !P.pending) scheduleRefresh(100);
  }

  function onLiveEvent(d) {
    P.live = d;
    if (P.active) requestDraw();
  }

  function selectSlotOnOpen(slot) {
    if (slot >= 1 && slot <= 4 && slot !== P.slot) P.pendingOpenSlot = slot;
  }

  function init(deps) {
    P.deps = deps;
    document.querySelectorAll('#paintModeSeg .env-seg-btn').forEach((b) => { b.onclick = () => setMode(b.dataset.mode); });
    wireCanvas();
    window.addEventListener('resize', () => {
      if (!P.active) return;
      if (P.slotTopPhone !== (window.innerWidth < 1024)) renderSide();
      layoutCanvas();
      requestDraw();
    });
    window.addEventListener('keydown', (ev) => {
      if (!P.active || ev.target.tagName === 'INPUT') return;
      if ((ev.ctrlKey || ev.metaKey) && ev.key.toLowerCase() === 'z') { ev.preventDefault(); undoStep(ev.shiftKey ? 1 : -1); }
      if ((ev.ctrlKey || ev.metaKey) && ev.key.toLowerCase() === 'y') { ev.preventDefault(); undoStep(1); }
      if (ev.key === 'Escape') closeModal();
    });
    window.addEventListener('pagehide', endOnPageHide);
    applyLabels();
  }

  window.OGPaint = {
    init,
    refresh,
    applyLabels,
    setTabActive,
    onStateEvent,
    onPaintEvent,
    onLiveEvent,
    openSlot: (slot) => { selectSlotOnOpen(slot); },
    selectSlotOnOpen,
    // For tests and screenshots.
    _state: P,
  };
})();
