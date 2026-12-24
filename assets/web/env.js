// ORIGENESIS Web Editor — ENV Tab module (v0.99.3)
// Full breakpoint editor for AMP A..C, Master ADSR, and Free Envelopes 1..16.
// Curve geometry mirrors C++ ui/env_graph.cpp & engine/mod/envelope.cpp 1:1.
(() => {
  'use strict';

  const themePal = () => (window.OGTheme ? window.OGTheme.current() : {
    ch: ['#FF4D5E', '#3DDC84', '#5B8CFF'], mod: '#C084FC', perf: '#FFB547',
    vizBg: '#080B13', vizBg2: '#0B0F1A', surface: '#0E1320', surface2: '#121826',
    line: '#1A1F2A', line2: '#283042', text: '#E9ECF2', text2: '#CBD5E1', text3: '#64708A',
    accent: '#FF4D5E', highlight: '#FFFFFF', isLight: false, glowMult: 1,
  });
  let CH_COLORS = themePal().ch;
  let ACCENT_FREE = themePal().mod;
  let ACCENT_LOOP = themePal().perf;
  let ACCENT_SUS = CH_COLORS[2];
  function syncTheme() {
    const p = themePal();
    CH_COLORS = p.ch;
    ACCENT_FREE = p.mod;
    ACCENT_LOOP = p.perf;
    ACCENT_SUS = p.ch[2];
  }
  const SLOPE_K = 6.0;
  const MAX_TIME_MS = 30000;
  const MAX_TIME_BEATS = 64;
  const MAX_UNDO = 30;

  const ENV_FIELD = {
    Time: 0,
    Level: 1,
    Slope: 2,
    Curve: 3,
    Group: 4,
    VelTime: 5,
    VelLevel: 6,
  };

  const FALLBACK = {
    'web.env_hint': 'Drag point · Drag curve midpoint · Double-tap add · Long-press / Right-click delete',
    'web.env_hint_mobile': 'Drag point · Drag curve midpoint · Double-tap add · Long-press delete',
    'web.env_hold_c4': 'HOLD C4',
    'web.env_undo': 'Undo',
    'web.env_add_pt': '+ Point',
    'web.env_del_pt': '− Delete',
    'web.env_sus_btn': 'SUS',
    'web.env_loop_s': 'LOOP S',
    'web.env_loop_e': 'LOOP E',
    'web.env_templates': 'TEMPLATES',
    'web.env_master_adsr': 'MASTER ADSR (PATCH-WIDE)',
    'web.env_sel_point': 'SELECTED POINT',
    'web.env_settings': 'ENVELOPE & LOOP',
    'web.env_uses': 'ROUTING / USES',
    'web.env_time': 'TIME',
    'web.env_level': 'LEVEL',
    'web.env_curve': 'CURVE',
    'web.env_slope': 'SLOPE',
    'web.env_group': 'GROUP',
    'web.env_vel_time': 'VEL TIME',
    'web.env_vel_level': 'VEL LVL',
    'web.env_unit': 'UNIT',
    'web.env_range': 'RANGE',
    'web.env_sustain': 'SUSTAIN',
    'web.env_loop': 'LOOP',
    'web.env_loop_start': 'START',
    'web.env_loop_end': 'END',
    'web.env_loop_off': 'OFF',
    'web.env_loop_held': 'HELD',
    'web.env_loop_always': 'ALWAYS',
    'web.env_sus_off': 'OFF',
    'web.env_unused': 'Not routed in MOD Matrix or channel ENV parameters.',
    'web.env_amp_locked_uni': 'AMP envelopes are always unipolar (0..100%).',
    'web.env_pt_added': 'Added PT {0}',
    'web.env_pt_deleted': 'Deleted PT {0}',
    'web.env_undone': 'Undone',
    'web.env_tmpl_applied': 'Applied template: {0}',
    'web.env_tmpl_adsr': 'ADSR',
    'web.env_tmpl_perc': 'PERC',
    'web.env_tmpl_swell': 'SWELL',
    'web.env_tmpl_gate': 'GATE',
    'web.env_tmpl_random': 'RANDOM',
    'web.env_tmpl_constant': 'CONST',
    'web.env_open_in_env': 'Edit in ENV',
    'web.env_click_edit': 'Click to edit in ENV tab',
    'web.env_synced': 'Synced',
    'web.env_syncing': 'Syncing…',
    'web.env_disabled_ch': 'CH OFF',
  };

  const TEMPLATES = [
    { id: 'adsr', key: 'web.env_tmpl_adsr' },
    { id: 'perc', key: 'web.env_tmpl_perc' },
    { id: 'swell', key: 'web.env_tmpl_swell' },
    { id: 'gate', key: 'web.env_tmpl_gate' },
    { id: 'random', key: 'web.env_tmpl_random' },
    { id: 'constant', key: 'web.env_tmpl_constant' },
  ];

  const E = {
    deps: null,
    active: false,
    clientId: 'env_' + Math.random().toString(36).slice(2, 10),
    seq: 0,
    lastSentSeq: 0,
    selectedId: 16, // Default: AMP A
    selectedPt: 1,
    data: null,     // Last /api/env/state payload
    env: null,      // Mutable local copy of selected envelope
    masterAdsr: { attack: 1, decay: 1, sustain: 1, release: 1 },
    tempo: 120,
    live: null,     // Latest SSE event: live payload
    undoStacks: new Map(), // envId -> Array<envSnapshot>

    // 30 Hz latest-wins batch queue (shares POST /api/panel/batch)
    pending: new Map(), // key -> editObj
    pendingCommit: false,
    inFlight: false,
    sendTimer: null,
    lastSendMs: 0,
    refreshTimer: null,
    dragging: false,

    // Canvas interaction state
    drag: null, // { kind: 'pt' | 'slope', ptIdx, pointerId, pointerType, startX, startY, moved, viewTotalMs, startTimeMs, startLevel, startSlope, preSnap, longTimer, longFired, longStartMs }
    hover: null, // { kind: 'pt' | 'slope', ptIdx }
    lastTap: { ms: 0, x: 0, y: 0 },
    longRingRaf: 0,
    noteHeld: false,
    noteSafetyTimer: null,
    sliderUndoSaved: false,
  };

  const $ = (id) => document.getElementById(id);

  function tr(key, args = []) {
    if (E.deps && E.deps.t) {
      const s = E.deps.t(key, args);
      if (s && s !== key) return s;
    }
    let s = FALLBACK[key] || key;
    args.forEach((a, i) => { s = s.replaceAll(`{${i}}`, String(a)); });
    return s;
  }

  function envColor(id) {
    if (id >= 16 && id <= 18) return CH_COLORS[id - 16];
    return ACCENT_FREE;
  }

  function hexAlpha(hex, a) {
    const h = hex.replace('#', '');
    const r = parseInt(h.slice(0, 2), 16);
    const g = parseInt(h.slice(2, 4), 16);
    const b = parseInt(h.slice(4, 6), 16);
    return `rgba(${r},${g},${b},${a})`;
  }

  function clamp(v, lo, hi) {
    return Math.max(lo, Math.min(hi, v));
  }

  function cloneEnv(e) {
    if (!e) return null;
    return {
      id: e.id,
      name: e.name,
      isAmp: !!e.isAmp,
      enabled: e.enabled !== false,
      numPoints: e.points.length,
      sustainPoint: e.sustainPoint,
      loopMode: e.loopMode,
      loopStart: e.loopStart,
      loopEnd: e.loopEnd,
      unit: e.unit,
      bipolar: !!e.bipolar,
      uses: Array.isArray(e.uses) ? [...e.uses] : [],
      used: !!e.used,
      points: e.points.map((pt) => ({ ...pt })),
    };
  }

  function formatMs(ms) {
    if (!Number.isFinite(ms) || ms < 0) return '0 ms';
    if (ms >= 10000) return `${(ms / 1000).toFixed(1)} s`;
    if (ms >= 1000) return `${(ms / 1000).toFixed(2)} s`;
    if (ms < 10 && ms > 0) return `${ms.toFixed(1)} ms`;
    return `${Math.round(ms)} ms`;
  }

  function formatTimeVal(val, unit) {
    if (unit === 'beats') {
      return `${val >= 10 ? val.toFixed(1) : val.toFixed(2)} B`;
    }
    return formatMs(val);
  }

  // --- Exact Device Envelope Curve Math (mirrors engine/mod/envelope.cpp & ui/env_graph.cpp) ---

  function masterTimeScale(group, adsr) {
    if (group === 1) return adsr.attack;
    if (group === 2 || group === 3) return adsr.decay;
    if (group === 4) return adsr.release;
    return 1.0;
  }

  function envPointTimeMs(pt, unit, tempo, adsr, velocity = 1.0) {
    const bpm = tempo > 1 ? tempo : 120;
    let ms = unit === 'beats' ? (pt.time * 60000 / bpm) : pt.time;
    if (pt.velTime !== 0) {
      ms *= Math.pow(2.0, -pt.velTime * 4.0 * (velocity - 0.5));
    }
    ms *= masterTimeScale(pt.group || 0, adsr);
    return Math.max(0, ms);
  }

  function msToRawTime(deltaMs, pt, unit, tempo, adsr, velocity = 1.0) {
    const bpm = tempo > 1 ? tempo : 120;
    let scale = Math.max(0.001, masterTimeScale(pt.group || 0, adsr));
    if (pt.velTime !== 0) {
      scale *= Math.pow(2.0, -pt.velTime * 4.0 * (velocity - 0.5));
    }
    const rawMs = Math.max(0, deltaMs) / Math.max(0.001, scale);
    if (unit === 'beats') return clamp(rawMs * bpm / 60000, 0, MAX_TIME_BEATS);
    return clamp(rawMs, 0, MAX_TIME_MS);
  }

  function envPointLevel(pt, bipolar, adsr, velocity = 1.0) {
    let lv = pt.level;
    if (pt.velLevel > 0) {
      lv *= (1.0 - pt.velLevel) + pt.velLevel * velocity;
    } else if (pt.velLevel < 0) {
      lv *= 1.0 + pt.velLevel * velocity;
    }
    if (pt.group === 3) lv *= adsr.sustain;
    return clamp(lv, bipolar ? -1.0 : 0.0, 1.0);
  }

  function rawLevelFromDisplay(dispLv, pt, bipolar, adsr, velocity = 1.0) {
    let scale = 1.0;
    if (pt.velLevel > 0) scale *= (1.0 - pt.velLevel) + pt.velLevel * velocity;
    else if (pt.velLevel < 0) scale *= 1.0 + pt.velLevel * velocity;
    if (pt.group === 3) scale *= Math.max(0.01, adsr.sustain);
    const raw = dispLv / Math.max(0.01, scale);
    return clamp(raw, bipolar ? -1.0 : 0.0, 1.0);
  }

  function evalSlope(x, slope) {
    if (x <= 0) return 0;
    if (x >= 1) return 1;
    if (Math.abs(slope) < 1e-4) return x;
    const k = slope * SLOPE_K;
    return (1.0 - Math.exp(-k * x)) / (1.0 - Math.exp(-k));
  }

  function evalSegmentY(y0, y1, u, curve, slope) {
    if (curve === 1) return y1; // Step: matches ui/env_graph.cpp (jumps to y1 at x0, holds to x1)
    if (curve === 2) {
      const q = 1.0 - (1.0 - u) * (1.0 - u);
      return y0 + (y1 - y0) * q;
    }
    return y0 + (y1 - y0) * evalSlope(u, slope);
  }

  function computeLayout(env, adsr, tempo) {
    if (!env || !env.points || env.points.length === 0) {
      return { tMs: [], lv: [], totalMs: 1, susX: -1, loopStartX: -1, loopEndX: -1 };
    }
    const n = env.points.length;
    const tMs = new Array(n);
    const lv = new Array(n);
    let acc = 0;
    for (let i = 0; i < n; ++i) {
      if (i > 0) acc += envPointTimeMs(env.points[i], env.unit, tempo, adsr, 1.0);
      tMs[i] = acc;
      lv[i] = envPointLevel(env.points[i], env.bipolar, adsr, 1.0);
    }
    const totalMs = Math.max(1e-3, acc);
    const susX = (env.sustainPoint >= 0 && env.sustainPoint < n) ? (tMs[env.sustainPoint] / totalMs) : -1;
    let loopStartX = -1, loopEndX = -1;
    if (env.loopMode > 0 && env.loopEnd > env.loopStart && env.loopEnd < n) {
      loopStartX = tMs[env.loopStart] / totalMs;
      loopEndX = tMs[env.loopEnd] / totalMs;
    }
    return { tMs, lv, totalMs, susX, loopStartX, loopEndX };
  }

  // --- Undo Stack -----------------------------------------------------------

  function getUndoStack(id) {
    if (!E.undoStacks.has(id)) E.undoStacks.set(id, []);
    return E.undoStacks.get(id);
  }

  function pushUndo(snap) {
    if (!snap) return;
    const st = getUndoStack(snap.id);
    st.push(cloneEnv(snap));
    if (st.length > MAX_UNDO) st.shift();
    updateUndoBtn();
  }

  function updateUndoBtn() {
    const btn = $('envUndoBtn');
    if (!btn) return;
    const st = getUndoStack(E.selectedId);
    btn.disabled = st.length === 0;
  }

  async function doUndo() {
    const st = getUndoStack(E.selectedId);
    if (st.length === 0) return;
    const prev = st.pop();
    updateUndoBtn();
    const ok = await sendEnvEdit({
      action: 'set',
      id: prev.id,
      envelope: {
        sustainPoint: prev.sustainPoint,
        loopMode: prev.loopMode,
        loopStart: prev.loopStart,
        loopEnd: prev.loopEnd,
        unit: prev.unit,
        bipolar: prev.bipolar,
        points: prev.points,
      },
    });
    if (ok && E.deps && E.deps.showToast) E.deps.showToast(tr('web.env_undone'));
  }

  // --- 30 Hz Latest-Wins Batch Sender (POST /api/panel/batch) ---------------

  function setSyncState(syncing) {
    const el = $('envSyncStatus');
    if (!el) return;
    el.textContent = '● ' + tr(syncing ? 'web.env_syncing' : 'web.env_synced');
    el.classList.toggle('syncing', !!syncing);
  }

  function queueBatchEdit(key, edit, commit = false) {
    E.pending.set(key, { ...edit });
    if (commit) E.pendingCommit = true;
    setSyncState(true);
    scheduleFlush(commit);
  }

  function queueEnvField(id, pt, field, val, commit = false) {
    queueBatchEdit(`ef:${id}:${pt}:${field}`, { t: 'ef', id, pt, f: field, v: val }, commit);
  }

  function queueMasterAdsr(idx, val, commit = false) {
    queueBatchEdit(`a:0:${6 + idx}`, { t: 'a', ch: 0, i: 6 + idx, v: val }, commit);
  }

  function scheduleFlush(immediate = false) {
    if (E.inFlight) return;
    const now = performance.now();
    const wait = immediate ? 0 : Math.max(0, 33 - (now - E.lastSendMs));
    if (wait <= 1) {
      clearTimeout(E.sendTimer);
      E.sendTimer = null;
      flushBatch();
    } else if (!E.sendTimer) {
      E.sendTimer = setTimeout(() => {
        E.sendTimer = null;
        flushBatch();
      }, wait);
    }
  }

  async function flushBatch() {
    if (E.inFlight || (E.pending.size === 0 && !E.pendingCommit)) return;
    E.inFlight = true;
    E.lastSendMs = performance.now();
    const edits = [];
    E.pending.forEach((ed) => edits.push(ed));
    E.pending.clear();
    const commit = E.pendingCommit;
    E.pendingCommit = false;
    const seq = ++E.seq;
    E.lastSentSeq = seq;
    try {
      await E.deps.api('POST', '/api/panel/batch', {
        clientId: E.clientId,
        seq,
        commit,
        edits,
      }, 0);
    } finally {
      E.inFlight = false;
      if (E.pending.size > 0 || E.pendingCommit) {
        scheduleFlush(E.pendingCommit);
      } else {
        setSyncState(false);
        updateStripPreview(E.selectedId);
      }
    }
  }

  async function sendEnvEdit(payload) {
    setSyncState(true);
    const { status, data } = await E.deps.api('POST', '/api/env/edit', payload);
    setSyncState(false);
    if (status === 200 && data && data.ok) {
      if (data.selected) {
        E.env = cloneEnv(data.selected);
        if (typeof data.selectedPoint === 'number') {
          E.selectedPt = clamp(data.selectedPoint, 0, Math.max(0, E.env.points.length - 1));
        } else {
          E.selectedPt = clamp(E.selectedPt, 0, Math.max(0, E.env.points.length - 1));
        }
        syncSelectedIntoList();
        renderAll();
      }
      return data;
    }
    if (data && data.error && E.deps && E.deps.showToast) {
      E.deps.showToast(data.error);
    }
    return null;
  }

  function syncSelectedIntoList() {
    if (!E.data || !Array.isArray(E.data.envelopes) || !E.env) return;
    const entry = E.data.envelopes.find((x) => x.id === E.env.id);
    if (!entry) return;
    entry.numPoints = E.env.points.length;
    entry.bipolar = E.env.bipolar;
    entry.unit = E.env.unit;
    entry.loopMode = E.env.loopMode;
    entry.sustainPoint = E.env.sustainPoint;
    const lay = computeLayout(E.env, E.masterAdsr, E.tempo);
    entry.totalMs = lay.totalMs;
  }

  // --- Floating Drag HUD (reuses shared #knobDragHud) -----------------------

  function showHud(clientX, clientY, label, valueText, color, isTouch) {
    const hud = $('knobDragHud');
    if (!hud) return;
    const cx = clamp(clientX, 74, window.innerWidth - 74);
    const cy = Math.max(60, clientY - (isTouch ? 58 : 22));
    hud.style.left = `${cx}px`;
    hud.style.top = `${cy}px`;
    hud.style.setProperty('--hud-col', color || ACCENT_FREE);
    hud.innerHTML = `<div class="hud-lbl">${escHtml(label)}</div><div class="hud-val">${escHtml(valueText)}</div>`;
    hud.classList.remove('hidden');
  }

  function hideHud() {
    const hud = $('knobDragHud');
    if (hud) hud.classList.add('hidden');
  }

  function escHtml(s) {
    return String(s).replace(/&/g, '&amp;').replace(/</g, '&lt;').replace(/>/g, '&gt;');
  }

  // --- Canvas Geometry & Rendering ------------------------------------------

  function getGraphMetrics(cv) {
    const rect = cv.getBoundingClientRect();
    const w = Math.max(120, rect.width || 320);
    const h = Math.max(120, rect.height || 240);
    const padL = w < 480 ? 34 : 44;
    const padR = w < 480 ? 14 : 20;
    const padT = 22;
    const padB = 26;
    const gw = Math.max(40, w - padL - padR);
    const gh = Math.max(40, h - padT - padB);
    return { rect, w, h, padL, padR, padT, padB, gw, gh };
  }

  function prepCanvas(cv) {
    const rect = cv.getBoundingClientRect();
    const w = Math.max(10, rect.width || cv.clientWidth || 320);
    const h = Math.max(10, rect.height || cv.clientHeight || 240);
    const dpr = Math.min(window.devicePixelRatio || 1, 2);
    const bw = Math.round(w * dpr);
    const bh = Math.round(h * dpr);
    if (cv.width !== bw || cv.height !== bh) {
      cv.width = bw;
      cv.height = bh;
    }
    const ctx = cv.getContext('2d');
    ctx.setTransform(dpr, 0, 0, dpr, 0, 0);
    return { ctx, w, h };
  }

  function activeViewTotalMs(lay) {
    if (E.drag && E.drag.viewTotalMs > 0) return E.drag.viewTotalMs;
    return Math.max(10, lay.totalMs);
  }

  function drawMiniPreviewCanvas(cv, envObj, isSelected) {
    const { ctx, w, h } = prepCanvas(cv);
    ctx.clearRect(0, 0, w, h);
    const col = envColor(envObj.id);
    const padX = 4, padY = 4;
    const gw = Math.max(6, w - padX * 2);
    const gh = Math.max(6, h - padY * 2);
    const bp = !!envObj.bipolar;
    const lo = bp ? -1 : 0;
    const yOf = (lv) => padY + gh - ((clamp(lv, lo, 1) - lo) / (1 - lo)) * gh;

    ctx.strokeStyle = hexAlpha(col, 0.25);
    ctx.lineWidth = 0.8;
    ctx.beginPath();
    ctx.moveTo(padX, yOf(0));
    ctx.lineTo(padX + gw, yOf(0));
    ctx.stroke();

    // If this is the selected envelope, sample directly from mutable E.env so strip updates live!
    let pts = [];
    if (E.env && envObj.id === E.env.id && E.env.points.length >= 2) {
      const lay = computeLayout(E.env, E.masterAdsr, E.tempo);
      const tot = Math.max(1e-3, lay.totalMs);
      const n = E.env.points.length;
      pts.push([padX, yOf(lay.lv[0])]);
      for (let i = 1; i < n; ++i) {
        const x0 = padX + (lay.tMs[i - 1] / tot) * gw;
        const x1 = padX + (lay.tMs[i] / tot) * gw;
        const y0 = lay.lv[i - 1], y1 = lay.lv[i];
        const pt = E.env.points[i];
        const steps = pt.curve === 1 ? 2 : 10;
        if (pt.curve === 1) {
          pts.push([x0, yOf(y1)]);
          pts.push([x1, yOf(y1)]);
        } else {
          for (let s = 1; s <= steps; ++s) {
            const u = s / steps;
            pts.push([x0 + (x1 - x0) * u, yOf(evalSegmentY(y0, y1, u, pt.curve, pt.slope))]);
          }
        }
      }
    } else if (Array.isArray(envObj.cx) && envObj.cx.length >= 2) {
      for (let i = 0; i < envObj.cx.length; ++i) {
        pts.push([padX + envObj.cx[i] * gw, yOf(envObj.cy[i])]);
      }
    }

    if (pts.length >= 2) {
      ctx.beginPath();
      pts.forEach(([x, y], i) => (i === 0 ? ctx.moveTo(x, y) : ctx.lineTo(x, y)));
      ctx.strokeStyle = isSelected ? '#FFFFFF' : col;
      ctx.lineWidth = isSelected ? 1.7 : 1.3;
      ctx.stroke();
    }
  }

  function updateStripPreview(id) {
    const cv = document.querySelector(`.env-chip[data-env-id="${id}"] .env-chip-cv`);
    if (!cv || !E.data) return;
    const entry = E.data.envelopes.find((x) => x.id === id);
    if (entry) drawMiniPreviewCanvas(cv, entry, id === E.selectedId);
  }

  function getLiveTuple(id) {
    if (!E.live) return null;
    if (id >= 16 && id <= 18) {
      const ch = E.live.ch && E.live.ch[id - 16];
      return ch && Array.isArray(ch.e) && ch.e.length >= 4 && ch.e[0] >= 0 ? ch.e : null;
    }
    const fe = E.live.fe && E.live.fe[String(id)];
    return Array.isArray(fe) && fe.length >= 4 && fe[0] >= 0 ? fe : null;
  }

  function drawGraph() {
    const cv = $('envGraphCanvas');
    if (!cv || !E.env) return;
    const { ctx, w, h } = prepCanvas(cv);
    const m = getGraphMetrics(cv);
    const col = envColor(E.env.id);
    const lay = computeLayout(E.env, E.masterAdsr, E.tempo);
    const viewMs = activeViewTotalMs(lay);
    const bp = !!E.env.bipolar;
    const lo = bp ? -1 : 0;

    const xOfMs = (ms) => m.padL + (ms / viewMs) * m.gw;
    const yOfLv = (lv) => m.padT + m.gh - ((clamp(lv, lo, 1) - lo) / (1 - lo)) * m.gh;

    const pal = themePal();
    syncTheme();
    // Background & subtle glow
    ctx.clearRect(0, 0, w, h);
    const bgGrad = ctx.createLinearGradient(0, 0, 0, h);
    bgGrad.addColorStop(0, pal.vizBg2);
    bgGrad.addColorStop(1, pal.vizBg);
    ctx.fillStyle = bgGrad;
    ctx.fillRect(0, 0, w, h);

    // Horizontal grid lines + Y axis labels
    const yTicks = bp ? [-1, -0.5, 0, 0.5, 1] : [0, 0.25, 0.5, 0.75, 1];
    ctx.font = '600 10px JetBrains Mono, monospace';
    ctx.textAlign = 'right';
    ctx.textBaseline = 'middle';
    yTicks.forEach((yv) => {
      const py = yOfLv(yv);
      ctx.strokeStyle = (yv === 0) ? hexAlpha(col, 0.35) : hexAlpha(pal.text3, 0.22);
      ctx.lineWidth = (yv === 0) ? 1.1 : 0.8;
      ctx.beginPath();
      ctx.moveTo(m.padL, py);
      ctx.lineTo(m.padL + m.gw, py);
      ctx.stroke();

      ctx.fillStyle = (yv === 0 && bp) ? pal.text : pal.text3;
      const txt = bp ? (yv > 0 ? `+${Math.round(yv * 100)}` : `${Math.round(yv * 100)}`) : `${Math.round(yv * 100)}%`;
      ctx.fillText(txt, m.padL - 6, py);
    });

    // Vertical time grid lines + X axis labels (4 subdivisions)
    ctx.textAlign = 'center';
    ctx.textBaseline = 'top';
    const bpm = E.tempo > 1 ? E.tempo : 120;
    for (let k = 0; k <= 4; ++k) {
      const u = k / 4;
      const px = m.padL + u * m.gw;
      const ms = u * viewMs;
      ctx.strokeStyle = hexAlpha(pal.text3, 0.18);
      ctx.lineWidth = 0.8;
      ctx.beginPath();
      ctx.moveTo(px, m.padT);
      ctx.lineTo(px, m.padT + m.gh);
      ctx.stroke();

      ctx.fillStyle = pal.text3;
      const lbl = E.env.unit === 'beats'
        ? `${(ms * bpm / 60000).toFixed(ms * bpm / 60000 >= 10 ? 1 : 2)}B`
        : (ms >= 1000 ? `${(ms / 1000).toFixed(2)}s` : `${Math.round(ms)}ms`);
      ctx.fillText(lbl, px, m.padT + m.gh + 6);
    }

    const n = E.env.points.length;

    // LOOP region (shaded amber + vertical dashed brackets)
    if (E.env.loopMode > 0 && E.env.loopEnd > E.env.loopStart && E.env.loopEnd < n) {
      const lx0 = xOfMs(lay.tMs[E.env.loopStart]);
      const lx1 = xOfMs(lay.tMs[E.env.loopEnd]);
      ctx.fillStyle = hexAlpha(ACCENT_LOOP, 0.11);
      ctx.fillRect(lx0, m.padT, Math.max(1, lx1 - lx0), m.gh);

      ctx.strokeStyle = ACCENT_LOOP;
      ctx.lineWidth = 1.25;
      ctx.setLineDash([4, 3]);
      ctx.beginPath();
      ctx.moveTo(lx0, m.padT); ctx.lineTo(lx0, m.padT + m.gh);
      ctx.moveTo(lx1, m.padT); ctx.lineTo(lx1, m.padT + m.gh);
      ctx.stroke();
      ctx.setLineDash([]);

      ctx.fillStyle = ACCENT_LOOP;
      ctx.font = '700 10px JetBrains Mono, monospace';
      ctx.textAlign = 'left';
      ctx.textBaseline = 'bottom';
      const lTag = E.env.loopMode === 2 ? 'LOOP · ALWAYS' : 'LOOP · HELD';
      const lTagW = ctx.measureText(lTag).width;
      const lTagX = Math.min(lx0 + 2, m.padL + m.gw - lTagW - 2);
      ctx.fillText(lTag, Math.max(m.padL, lTagX), m.padT - 4);
    }

    // SUSTAIN vertical dashed line (blue)
    if (E.env.sustainPoint >= 0 && E.env.sustainPoint < n) {
      const sx = xOfMs(lay.tMs[E.env.sustainPoint]);
      ctx.strokeStyle = ACCENT_SUS;
      ctx.lineWidth = 1.25;
      ctx.setLineDash([4, 3]);
      ctx.beginPath();
      ctx.moveTo(sx, m.padT);
      ctx.lineTo(sx, m.padT + m.gh);
      ctx.stroke();
      ctx.setLineDash([]);

      ctx.fillStyle = '#93C5FD';
      ctx.font = '700 10px JetBrains Mono, monospace';
      ctx.textAlign = 'left';
      ctx.textBaseline = 'bottom';
      ctx.fillText(`SUS PT${E.env.sustainPoint + 1}`, Math.min(sx + 5, m.padL + m.gw - 52), m.padT + m.gh - 4);
    }

    // Sample curve segments identically to ui/env_graph.cpp & ui/viz_data.cpp
    const curvePts = [];
    const midHandles = []; // { ptIdx, x, y }
    if (n >= 1) {
      curvePts.push([xOfMs(lay.tMs[0]), yOfLv(lay.lv[0])]);
      for (let i = 1; i < n; ++i) {
        const pt = E.env.points[i];
        const x0 = xOfMs(lay.tMs[i - 1]);
        const x1 = xOfMs(lay.tMs[i]);
        const y0 = lay.lv[i - 1];
        const y1 = lay.lv[i];
        if (pt.curve === 1) {
          curvePts.push([x0, yOfLv(y1)]);
          curvePts.push([x1, yOfLv(y1)]);
        } else {
          const steps = Math.max(12, Math.min(48, Math.ceil(Math.abs(x1 - x0) / 5)));
          for (let s = 1; s <= steps; ++s) {
            const u = s / steps;
            const py = evalSegmentY(y0, y1, u, pt.curve, pt.slope);
            curvePts.push([x0 + (x1 - x0) * u, yOfLv(py)]);
          }
          if (pt.curve === 0 && Math.abs(x1 - x0) >= 16) {
            const midY = evalSegmentY(y0, y1, 0.5, pt.curve, pt.slope);
            midHandles.push({ ptIdx: i, x: (x0 + x1) * 0.5, y: yOfLv(midY) });
          }
        }
      }
    }

    // Area fill to zero line
    if (curvePts.length >= 2) {
      const yZero = yOfLv(0);
      ctx.beginPath();
      ctx.moveTo(curvePts[0][0], yZero);
      curvePts.forEach(([px, py]) => ctx.lineTo(px, py));
      ctx.lineTo(curvePts[curvePts.length - 1][0], yZero);
      ctx.closePath();
      const fillGrad = ctx.createLinearGradient(0, m.padT, 0, m.padT + m.gh);
      fillGrad.addColorStop(0, hexAlpha(col, 0.28));
      fillGrad.addColorStop(1, hexAlpha(col, 0.03));
      ctx.fillStyle = fillGrad;
      ctx.fill();

      // Main glowing polyline
      ctx.save();
      ctx.beginPath();
      curvePts.forEach(([px, py], i) => (i === 0 ? ctx.moveTo(px, py) : ctx.lineTo(px, py)));
      ctx.strokeStyle = hexAlpha(col, 0.34);
      ctx.lineWidth = 5.5;
      ctx.lineJoin = 'round';
      ctx.stroke();

      ctx.strokeStyle = col;
      ctx.lineWidth = 2.2;
      ctx.stroke();
      ctx.restore();
    }

    // Slope midpoint diamonds (for SLOPE segments)
    midHandles.forEach((mh) => {
      const isHot = (E.drag && E.drag.kind === 'slope' && E.drag.ptIdx === mh.ptIdx)
        || (E.hover && E.hover.kind === 'slope' && E.hover.ptIdx === mh.ptIdx);
      const r = isHot ? 5.5 : 4;
      ctx.save();
      ctx.translate(mh.x, mh.y);
      ctx.rotate(Math.PI / 4);
      ctx.fillStyle = isHot ? pal.highlight : pal.surface2;
      ctx.strokeStyle = isHot ? pal.highlight : hexAlpha(col, 0.85);
      ctx.lineWidth = 1.5;
      ctx.fillRect(-r, -r, r * 2, r * 2);
      ctx.strokeRect(-r, -r, r * 2, r * 2);
      ctx.restore();
    });

    // Breakpoint nodes
    for (let i = 0; i < n; ++i) {
      const px = xOfMs(lay.tMs[i]);
      const py = yOfLv(lay.lv[i]);
      const isSel = i === E.selectedPt;
      const isDrag = E.drag && E.drag.kind === 'pt' && E.drag.ptIdx === i;
      const isHover = E.hover && E.hover.kind === 'pt' && E.hover.ptIdx === i;
      const r = (isSel || isDrag) ? 7.5 : (isHover ? 6.5 : 5.5);

      if (isSel || isDrag) {
        ctx.beginPath();
        ctx.arc(px, py, r + 5, 0, Math.PI * 2);
        ctx.fillStyle = hexAlpha(col, 0.24);
        ctx.fill();
      }

      // Long-press delete progress ring
      if (isDrag && E.drag.longStartMs > 0 && !E.drag.moved && i > 0 && n > 2) {
        const prog = clamp((performance.now() - E.drag.longStartMs) / 550, 0, 1);
        if (prog > 0.12) {
          ctx.beginPath();
          ctx.arc(px, py, r + 9, -Math.PI / 2, -Math.PI / 2 + prog * Math.PI * 2);
          ctx.strokeStyle = pal.accent;
          ctx.lineWidth = 2.5;
          ctx.stroke();
        }
      }

      ctx.beginPath();
      ctx.arc(px, py, r, 0, Math.PI * 2);
      ctx.fillStyle = isSel ? pal.highlight : pal.surface;
      ctx.strokeStyle = isSel ? col : pal.text2;
      ctx.lineWidth = isSel ? 2.6 : 1.8;
      ctx.fill();
      ctx.stroke();

      // Point number tag
      ctx.font = '700 9.5px JetBrains Mono, monospace';
      ctx.textAlign = 'center';
      ctx.textBaseline = py < m.padT + 20 ? 'top' : 'bottom';
      ctx.fillStyle = isSel ? pal.highlight : pal.text2;
      ctx.fillText(String(i + 1), px, py < m.padT + 20 ? py + r + 3 : py - r - 3);
    }

    // Live sounding playhead dot + vertical hairline (from SSE event: live)
    const liveE = getLiveTuple(E.env.id);
    if (liveE && n > 0) {
      const seg = clamp(liveE[0], 0, n - 1);
      const frac = clamp(liveE[1] / 1000, 0, 1);
      const lvl = liveE[2] / 1000;
      const isSus = liveE[3] > 0;
      const ms = (isSus || seg === 0)
        ? lay.tMs[seg]
        : lay.tMs[seg - 1] + (lay.tMs[seg] - lay.tMs[seg - 1]) * frac;
      const lx = xOfMs(ms);
      const ly = yOfLv(lvl);

      ctx.save();
      ctx.strokeStyle = hexAlpha(pal.highlight, 0.34);
      ctx.lineWidth = 1.2;
      ctx.beginPath();
      ctx.moveTo(lx, m.padT);
      ctx.lineTo(lx, m.padT + m.gh);
      ctx.stroke();

      ctx.shadowColor = pal.highlight;
      ctx.shadowBlur = 12 * pal.glowMult;
      ctx.fillStyle = pal.highlight;
      ctx.beginPath();
      ctx.arc(lx, ly, 5.5, 0, Math.PI * 2);
      ctx.fill();
      ctx.restore();

      // Top-right LIVE badge on canvas
      const badgeCol = isSus ? ACCENT_SUS : pal.ch[1];
      ctx.fillStyle = hexAlpha(badgeCol, pal.isLight ? 0.16 : 0.22);
      ctx.strokeStyle = badgeCol;
      ctx.lineWidth = 1;
      const badgeTxt = isSus ? '● HOLD / SUS' : `● LIVE PT${seg + 1}`;
      ctx.font = '700 10px JetBrains Mono, monospace';
      const bw = ctx.measureText(badgeTxt).width + 14;
      const bx = m.padL + m.gw - bw - 4;
      const by = m.padT + 4;
      ctx.beginPath();
      ctx.roundRect(bx, by, bw, 18, 5);
      ctx.fill();
      ctx.stroke();
      ctx.fillStyle = pal.isLight ? badgeCol : pal.text;
      ctx.textAlign = 'left';
      ctx.textBaseline = 'middle';
      ctx.fillText(badgeTxt, bx + 7, by + 9.5);
    }

    // Store computed handles for pointer hit-testing
    cv._envHitData = { lay, viewMs, m, midHandles };
  }

  // --- Pointer / Touch Interaction on Breakpoint Graph ----------------------

  function hitTestGraph(cv, clientX, clientY, isTouch) {
    const hd = cv._envHitData;
    if (!hd || !E.env) return null;
    const { lay, viewMs, m, midHandles } = hd;
    const lx = clientX - m.rect.left;
    const ly = clientY - m.rect.top;
    const bp = !!E.env.bipolar;
    const lo = bp ? -1 : 0;
    const xOfMs = (ms) => m.padL + (ms / viewMs) * m.gw;
    const yOfLv = (lv) => m.padT + m.gh - ((clamp(lv, lo, 1) - lo) / (1 - lo)) * m.gh;

    const ptRad = isTouch ? 28 : 17;
    let bestPt = -1, bestD = ptRad;
    for (let i = 0; i < E.env.points.length; ++i) {
      const px = xOfMs(lay.tMs[i]);
      const py = yOfLv(lay.lv[i]);
      const d = Math.hypot(lx - px, ly - py);
      if (d < bestD) { bestD = d; bestPt = i; }
    }
    if (bestPt >= 0) return { kind: 'pt', ptIdx: bestPt };

    const midRad = isTouch ? 24 : 15;
    let bestMid = -1, bestMd = midRad;
    for (const mh of midHandles) {
      const d = Math.hypot(lx - mh.x, ly - mh.y);
      if (d < bestMd) { bestMd = d; bestMid = mh.ptIdx; }
    }
    if (bestMid >= 0) return { kind: 'slope', ptIdx: bestMid };

    return null;
  }

  function clearLongPress() {
    if (E.drag && E.drag.longTimer) {
      clearTimeout(E.drag.longTimer);
      E.drag.longTimer = null;
    }
    if (E.longRingRaf) {
      cancelAnimationFrame(E.longRingRaf);
      E.longRingRaf = 0;
    }
  }

  function tickLongRing() {
    if (!E.drag || !E.drag.longTimer || E.drag.moved) {
      E.longRingRaf = 0;
      return;
    }
    drawGraph();
    E.longRingRaf = requestAnimationFrame(tickLongRing);
  }

  function wireGraphCanvas() {
    const cv = $('envGraphCanvas');
    if (!cv) return;

    cv.addEventListener('contextmenu', (ev) => {
      ev.preventDefault();
      if (!E.env || E.env.points.length <= 2) return;
      const hit = hitTestGraph(cv, ev.clientX, ev.clientY, false);
      if (hit && hit.kind === 'pt' && hit.ptIdx > 0) {
        deletePointWithUndo(hit.ptIdx);
      }
    });

    cv.addEventListener('pointerdown', (ev) => {
      if (!E.env || (ev.pointerType === 'mouse' && ev.button !== 0)) return;
      ev.preventDefault();
      const isTouch = ev.pointerType !== 'mouse';
      const hit = hitTestGraph(cv, ev.clientX, ev.clientY, isTouch);
      const lay = computeLayout(E.env, E.masterAdsr, E.tempo);
      const hd = cv._envHitData || { m: getGraphMetrics(cv), viewMs: Math.max(10, lay.totalMs) };

      if (!hit) {
        // Check for double-tap / double-click on empty canvas to insert point
        const now = performance.now();
        const dt = now - E.lastTap.ms;
        const dist = Math.hypot(ev.clientX - E.lastTap.x, ev.clientY - E.lastTap.y);
        if (dt < 380 && dist < 34) {
          E.lastTap.ms = 0;
          const lx = ev.clientX - hd.m.rect.left;
          const ly = ev.clientY - hd.m.rect.top;
          const u = clamp((lx - hd.m.padL) / hd.m.gw, 0.01, 1.0);
          const v = clamp(1 - (ly - hd.m.padT) / hd.m.gh, 0, 1);
          const lo = E.env.bipolar ? -1 : 0;
          const targetMs = u * hd.viewMs;
          const targetLv = lo + v * (1 - lo);
          addPointAtCanvas(targetMs, targetLv);
        } else {
          E.lastTap = { ms: now, x: ev.clientX, y: ev.clientY };
        }
        return;
      }

      E.lastTap.ms = 0;
      try { cv.setPointerCapture(ev.pointerId); } catch (_) {}

      const ptIdx = hit.ptIdx;
      E.selectedPt = ptIdx;
      renderPointInspector();
      renderActionButtons();

      const viewTotalMs = Math.max(lay.totalMs * (ptIdx === E.env.points.length - 1 ? 1.18 : 1.0), 100);
      const preSnap = cloneEnv(E.env);
      const pt = E.env.points[ptIdx];
      E.dragging = true;
      E.drag = {
        kind: hit.kind,
        ptIdx,
        pointerId: ev.pointerId,
        pointerType: ev.pointerType,
        startX: ev.clientX,
        startY: ev.clientY,
        moved: false,
        changed: false,
        viewTotalMs,
        startTimeMs: lay.tMs[ptIdx],
        startLevel: lay.lv[ptIdx],
        startSlope: pt.slope,
        preSnap,
        longTimer: null,
        longFired: false,
        longStartMs: 0,
      };

      // Arm long-press delete for touch / mouse hold on deletable points
      if (hit.kind === 'pt' && ptIdx > 0 && E.env.points.length > 2) {
        E.drag.longStartMs = performance.now();
        E.drag.longTimer = setTimeout(() => {
          if (!E.drag || E.drag.moved) return;
          E.drag.longFired = true;
          const idxToDel = E.drag.ptIdx;
          clearLongPress();
          E.drag = null;
          E.dragging = false;
          hideHud();
          deletePointWithUndo(idxToDel);
        }, 550);
        if (!E.longRingRaf) E.longRingRaf = requestAnimationFrame(tickLongRing);
      }

      drawGraph();
    });

    cv.addEventListener('pointermove', (ev) => {
      if (!E.env) return;
      if (!E.drag) {
        if (ev.pointerType === 'mouse') {
          const hit = hitTestGraph(cv, ev.clientX, ev.clientY, false);
          const same = (!hit && !E.hover) || (hit && E.hover && hit.kind === E.hover.kind && hit.ptIdx === E.hover.ptIdx);
          if (!same) {
            E.hover = hit;
            cv.style.cursor = hit ? (hit.kind === 'pt' ? 'grab' : 'ns-resize') : 'crosshair';
            drawGraph();
          }
        }
        return;
      }
      if (ev.pointerId !== E.drag.pointerId) return;
      ev.preventDefault();

      const dist = Math.hypot(ev.clientX - E.drag.startX, ev.clientY - E.drag.startY);
      if (!E.drag.moved && dist >= 5) {
        E.drag.moved = true;
        clearLongPress();
      }
      if (!E.drag.moved) return;

      const m = getGraphMetrics(cv);
      const col = envColor(E.env.id);
      const isTouch = E.drag.pointerType !== 'mouse';
      const idx = E.drag.ptIdx;
      const pt = E.env.points[idx];
      const n = E.env.points.length;

      if (E.drag.kind === 'pt') {
        const lay = computeLayout(E.env, E.masterAdsr, E.tempo);
        const lx = ev.clientX - m.rect.left;
        const ly = ev.clientY - m.rect.top;
        const lo = E.env.bipolar ? -1 : 0;
        const vNorm = clamp(1 - (ly - m.padT) / m.gh, 0, 1);
        const dispLv = lo + vNorm * (1 - lo);
        const newRawLv = Math.round(rawLevelFromDisplay(dispLv, pt, E.env.bipolar, E.masterAdsr, 1.0) * 1000) / 1000;

        pt.level = newRawLv;
        queueEnvField(E.env.id, idx, ENV_FIELD.Level, newRawLv, false);

        if (idx > 0) {
          const prevMs = lay.tMs[idx - 1];
          const uX = (lx - m.padL) / m.gw;
          let targetMs = Math.max(prevMs, uX * E.drag.viewTotalMs);

          if (idx < n - 1) {
            const nextMs = lay.tMs[idx + 1];
            targetMs = clamp(targetMs, prevMs, nextMs);
            const dtLeft = targetMs - prevMs;
            const dtRight = nextMs - targetMs;
            const rawLeft = Math.round(msToRawTime(dtLeft, pt, E.env.unit, E.tempo, E.masterAdsr, 1.0) * 1000) / 1000;
            const nextPt = E.env.points[idx + 1];
            const rawRight = Math.round(msToRawTime(dtRight, nextPt, E.env.unit, E.tempo, E.masterAdsr, 1.0) * 1000) / 1000;
            pt.time = rawLeft;
            nextPt.time = rawRight;
            queueEnvField(E.env.id, idx, ENV_FIELD.Time, rawLeft, false);
            queueEnvField(E.env.id, idx + 1, ENV_FIELD.Time, rawRight, false);
          } else {
            // Last point can extend freely; smoothly expand view window if dragged past 94%
            if (uX > 0.94 && E.drag.viewTotalMs < MAX_TIME_MS) {
              E.drag.viewTotalMs = Math.min(MAX_TIME_MS, E.drag.viewTotalMs * 1.03);
            }
            const dt = Math.max(0, targetMs - prevMs);
            const rawT = Math.round(msToRawTime(dt, pt, E.env.unit, E.tempo, E.masterAdsr, 1.0) * 1000) / 1000;
            pt.time = rawT;
            queueEnvField(E.env.id, idx, ENV_FIELD.Time, rawT, false);
          }
        }

        E.drag.changed = true;
        const timeTxt = idx === 0 ? '0 ms' : formatTimeVal(pt.time, E.env.unit);
        const lvTxt = `${Math.round(pt.level * 100)}%`;
        showHud(ev.clientX, ev.clientY, `PT ${idx + 1}`, `${timeTxt} · ${lvTxt}`, col, isTouch);
        updateHeaderMeta();
        renderPointInspector();
        drawGraph();
      } else if (E.drag.kind === 'slope') {
        const dy = E.drag.startY - ev.clientY; // positive when dragging UP
        const lay = computeLayout(E.env, E.masterAdsr, E.tempo);
        const rising = (lay.lv[idx] - lay.lv[idx - 1]) >= 0;
        const dir = rising ? 1 : -1;
        const newSlope = clamp(Math.round((E.drag.startSlope + (dy / 80) * dir) * 100) / 100, -1, 1);
        pt.slope = newSlope;
        E.drag.changed = true;
        queueEnvField(E.env.id, idx, ENV_FIELD.Slope, newSlope, false);
        showHud(ev.clientX, ev.clientY, `SEG ${idx}→${idx + 1} SLOPE`, (newSlope >= 0 ? '+' : '') + newSlope.toFixed(2), col, isTouch);
        renderPointInspector();
        drawGraph();
      }
    });

    const endDrag = (ev) => {
      if (!E.drag || ev.pointerId !== E.drag.pointerId) return;
      clearLongPress();
      const d = E.drag;
      E.drag = null;
      E.dragging = false;
      hideHud();
      if (d.changed) {
        pushUndo(d.preSnap);
        const pt = E.env.points[d.ptIdx];
        if (d.kind === 'pt') {
          queueEnvField(E.env.id, d.ptIdx, ENV_FIELD.Level, pt.level, true);
          if (d.ptIdx > 0) queueEnvField(E.env.id, d.ptIdx, ENV_FIELD.Time, pt.time, true);
          if (d.ptIdx > 0 && d.ptIdx + 1 < E.env.points.length) {
            queueEnvField(E.env.id, d.ptIdx + 1, ENV_FIELD.Time, E.env.points[d.ptIdx + 1].time, true);
          }
        } else if (d.kind === 'slope') {
          queueEnvField(E.env.id, d.ptIdx, ENV_FIELD.Slope, pt.slope, true);
        }
        syncSelectedIntoList();
      }
      drawGraph();
    };
    cv.addEventListener('pointerup', endDrag);
    cv.addEventListener('pointercancel', endDrag);
  }

  // --- Structural Helpers (with Undo) ---------------------------------------

  async function addPointAfterSelected() {
    if (!E.env) return;
    pushUndo(E.env);
    const res = await sendEnvEdit({ action: 'add_point', id: E.env.id, after: E.selectedPt });
    if (res && E.deps && E.deps.showToast) {
      E.deps.showToast(tr('web.env_pt_added', [(res.selectedPoint ?? E.selectedPt) + 1]));
    }
  }

  async function addPointAtCanvas(timeMs, level) {
    if (!E.env) return;
    pushUndo(E.env);
    const res = await sendEnvEdit({
      action: 'add_point',
      id: E.env.id,
      timeMs: Math.round(timeMs * 10) / 10,
      level: Math.round(level * 1000) / 1000,
    });
    if (res && E.deps && E.deps.showToast) {
      E.deps.showToast(tr('web.env_pt_added', [(res.selectedPoint ?? E.selectedPt) + 1]));
    }
  }

  async function deletePointWithUndo(ptIdx) {
    if (!E.env || ptIdx <= 0 || E.env.points.length <= 2) return;
    pushUndo(E.env);
    const res = await sendEnvEdit({ action: 'delete_point', id: E.env.id, point: ptIdx });
    if (res && E.deps && E.deps.showToast) {
      E.deps.showToast(tr('web.env_pt_deleted', [ptIdx + 1]));
    }
  }

  async function applyTemplate(tmplId, label) {
    if (!E.env) return;
    pushUndo(E.env);
    const res = await sendEnvEdit({ action: 'template', id: E.env.id, template: tmplId });
    if (res && E.deps && E.deps.showToast) {
      E.deps.showToast(tr('web.env_tmpl_applied', [label]));
    }
  }

  async function setUnit(unit) {
    if (!E.env || E.env.unit === unit) return;
    pushUndo(E.env);
    await sendEnvEdit({ action: 'unit', id: E.env.id, unit });
  }

  async function setBipolar(bp) {
    if (!E.env || E.env.isAmp) {
      if (E.env && E.env.isAmp && E.deps && E.deps.showToast) {
        E.deps.showToast(tr('web.env_amp_locked_uni'));
      }
      return;
    }
    if (E.env.bipolar === bp) return;
    pushUndo(E.env);
    await sendEnvEdit({ action: 'bipolar', id: E.env.id, bipolar: bp });
  }

  async function setSustain(susPt) {
    if (!E.env) return;
    pushUndo(E.env);
    await sendEnvEdit({ action: 'sustain', id: E.env.id, sustainPoint: susPt });
  }

  async function setLoop(mode, start, end) {
    if (!E.env) return;
    pushUndo(E.env);
    await sendEnvEdit({ action: 'loop', id: E.env.id, loopMode: mode, loopStart: start, loopEnd: end });
  }

  // --- Hold-to-Play Test Note (C4) ------------------------------------------

  function sendTestNote(on) {
    if (!E.deps) return;
    if (on === E.noteHeld) return;
    E.noteHeld = on;
    const btn = $('envPlayBtn');
    if (btn) btn.classList.toggle('playing', on);
    clearTimeout(E.noteSafetyTimer);
    if (on) {
      E.noteSafetyTimer = setTimeout(() => sendTestNote(false), 12000);
    }
    E.deps.api('POST', '/api/env/edit', { action: 'note', id: E.selectedId, on, note: 60, vel: 0.85 }, 0).catch(() => {});
  }

  // --- UI Rendering ---------------------------------------------------------

  function renderStrip() {
    const strip = $('envStrip');
    if (!strip || !E.data || !Array.isArray(E.data.envelopes)) return;
    strip.innerHTML = '';

    E.data.envelopes.forEach((item, idx) => {
      if (idx === 3) {
        const sep = document.createElement('div');
        sep.className = 'env-strip-sep';
        strip.appendChild(sep);
      }
      const isSel = item.id === E.selectedId;
      const col = envColor(item.id);
      const btn = document.createElement('button');
      btn.type = 'button';
      btn.className = 'env-chip'
        + (isSel ? ' active' : '')
        + (item.used ? ' used' : '')
        + (item.isAmp && !item.enabled ? ' ch-off' : '');
      btn.dataset.envId = String(item.id);
      btn.style.setProperty('--env-col', col);

      const top = document.createElement('div');
      top.className = 'env-chip-top';
      const dot = document.createElement('span');
      dot.className = 'env-chip-dot';
      const nm = document.createElement('span');
      nm.className = 'env-chip-name';
      nm.textContent = item.name;
      top.append(dot, nm);

      if (item.loopMode > 0) {
        const lp = document.createElement('span');
        lp.className = 'env-chip-badge loop';
        lp.textContent = '↻';
        top.appendChild(lp);
      } else if (!item.isAmp && item.used) {
        const ub = document.createElement('span');
        ub.className = 'env-chip-badge used';
        ub.textContent = '●';
        top.appendChild(ub);
      } else if (item.isAmp && !item.enabled) {
        const off = document.createElement('span');
        off.className = 'env-chip-badge off';
        off.textContent = 'OFF';
        top.appendChild(off);
      }

      const cv = document.createElement('canvas');
      cv.className = 'env-chip-cv';
      btn.append(top, cv);
      btn.onclick = () => selectEnvelope(item.id);
      strip.appendChild(btn);

      requestAnimationFrame(() => drawMiniPreviewCanvas(cv, item, isSel));
    });

    if (E.deps && E.deps.updateScrollHint) {
      requestAnimationFrame(() => E.deps.updateScrollHint('envStripWrap', 'envStrip'));
    }
  }

  function updateHeaderMeta() {
    if (!E.env) return;
    const col = envColor(E.env.id);
    const badge = $('envCurBadge');
    if (badge) {
      badge.textContent = E.env.name + (E.env.isAmp && !E.env.enabled ? ` (${tr('web.env_disabled_ch')})` : '');
      badge.style.setProperty('--env-col', col);
    }
    const meta = $('envCurMeta');
    if (meta) {
      const lay = computeLayout(E.env, E.masterAdsr, E.tempo);
      const parts = [
        `${E.env.points.length} PTS`,
        formatMs(lay.totalMs),
        E.env.unit === 'beats' ? 'BEATS' : 'MS',
      ];
      if (E.env.loopMode > 0) parts.push(`LOOP ${E.env.loopStart + 1}–${E.env.loopEnd + 1}`);
      if (E.env.sustainPoint >= 0) parts.push(`SUS ${E.env.sustainPoint + 1}`);
      meta.textContent = parts.join(' · ');
    }
  }

  function renderActionButtons() {
    if (!E.env) return;
    updateUndoBtn();
    const n = E.env.points.length;
    const pt = clamp(E.selectedPt, 0, Math.max(0, n - 1));
    const addBtn = $('envAddPtBtn');
    if (addBtn) addBtn.disabled = n >= 64;
    const delBtn = $('envDelPtBtn');
    if (delBtn) delBtn.disabled = (pt <= 0 || n <= 2);

    const susBtn = $('envSusToggleBtn');
    if (susBtn) {
      susBtn.classList.toggle('active', E.env.sustainPoint === pt);
    }
    const lsBtn = $('envLoopStartBtn');
    if (lsBtn) {
      lsBtn.classList.toggle('active', E.env.loopMode > 0 && E.env.loopStart === pt);
      lsBtn.disabled = pt >= n - 1;
    }
    const leBtn = $('envLoopEndBtn');
    if (leBtn) {
      leBtn.classList.toggle('active', E.env.loopMode > 0 && E.env.loopEnd === pt);
      leBtn.disabled = pt <= 0;
    }
  }

  // Non-linear time slider mapping so 0..500ms has fine resolution and up to 10s/30s is reachable!
  function timeToSlider(val, unit) {
    if (unit === 'beats') {
      return Math.round(clamp(Math.sqrt(clamp(val, 0, MAX_TIME_BEATS) / MAX_TIME_BEATS) * 1000, 0, 1000));
    }
    return Math.round(clamp(Math.pow(clamp(val, 0, MAX_TIME_MS) / MAX_TIME_MS, 1 / 3) * 1000, 0, 1000));
  }
  function sliderToTime(s, unit) {
    const u = clamp(Number(s) / 1000, 0, 1);
    if (unit === 'beats') {
      const b = u * u * MAX_TIME_BEATS;
      return Math.round(b * 100) / 100;
    }
    const ms = u * u * u * MAX_TIME_MS;
    if (ms < 10) return Math.round(ms * 10) / 10;
    return Math.round(ms);
  }

  function renderPointInspector() {
    if (!E.env || !E.env.points.length) return;
    const n = E.env.points.length;
    E.selectedPt = clamp(E.selectedPt, 0, n - 1);
    const idx = E.selectedPt;
    const pt = E.env.points[idx];
    const isFirst = idx === 0;
    const isBeats = E.env.unit === 'beats';

    $('envPtBadge').textContent = `PT ${idx + 1} / ${n}`;
    $('envPrevPtBtn').disabled = idx <= 0;
    $('envNextPtBtn').disabled = idx >= n - 1;

    // Time
    const tRange = $('envPtTimeRange');
    const tNum = $('envPtTimeNum');
    const tUnit = $('envPtTimeUnit');
    tRange.disabled = isFirst;
    tNum.disabled = isFirst;
    tUnit.textContent = isBeats ? 'B' : 'ms';
    tRange.value = String(isFirst ? 0 : timeToSlider(pt.time, E.env.unit));
    if (document.activeElement !== tNum) {
      tNum.min = '0';
      tNum.max = isBeats ? String(MAX_TIME_BEATS) : String(MAX_TIME_MS);
      tNum.step = isBeats ? '0.05' : '1';
      tNum.value = isFirst ? '0' : String(isBeats ? Number(pt.time.toFixed(2)) : Math.round(pt.time));
    }

    // Level
    const lRange = $('envPtLvlRange');
    const lNum = $('envPtLvlNum');
    const loPct = E.env.bipolar ? -100 : 0;
    lRange.min = String(loPct);
    lRange.max = '100';
    lNum.min = String(loPct);
    lNum.max = '100';
    const pct = Math.round(pt.level * 1000) / 10;
    lRange.value = String(pct);
    if (document.activeElement !== lNum) lNum.value = String(Math.round(pct));

    // Curve
    document.querySelectorAll('#envCurvePills .env-seg-btn').forEach((b) => {
      b.classList.toggle('active', Number(b.dataset.curve) === pt.curve);
      b.disabled = isFirst;
    });

    // Slope
    const slopeRow = $('envSlopeRow');
    const sRange = $('envPtSlopeRange');
    const sVal = $('envPtSlopeVal');
    const slopeDisabled = isFirst || pt.curve !== 0;
    slopeRow.classList.toggle('dim', slopeDisabled);
    sRange.disabled = slopeDisabled;
    sRange.value = String(pt.slope);
    sVal.textContent = (pt.slope >= 0 ? '+' : '') + pt.slope.toFixed(2);

    // Group
    const gSel = $('envPtGroupSel');
    gSel.value = String(pt.group || 0);

    // Velocity Time & Level
    const vtRange = $('envPtVelTRange');
    const vtVal = $('envPtVelTVal');
    vtRange.disabled = isFirst;
    vtRange.value = String(pt.velTime || 0);
    vtVal.textContent = `${pt.velTime > 0 ? '+' : ''}${Math.round((pt.velTime || 0) * 100)}%`;

    const vlRange = $('envPtVelLRange');
    const vlVal = $('envPtVelLVal');
    vlRange.value = String(pt.velLevel || 0);
    vlVal.textContent = `${pt.velLevel > 0 ? '+' : ''}${Math.round((pt.velLevel || 0) * 100)}%`;
  }

  function renderSettingsCard() {
    if (!E.env) return;
    const n = E.env.points.length;

    $('envUnitMsBtn').classList.toggle('active', E.env.unit !== 'beats');
    $('envUnitBeatsBtn').classList.toggle('active', E.env.unit === 'beats');

    $('envRangeUniBtn').classList.toggle('active', !E.env.bipolar);
    $('envRangeBiBtn').classList.toggle('active', !!E.env.bipolar);
    $('envRangeBiBtn').disabled = !!E.env.isAmp;
    $('envRangeBiBtn').title = E.env.isAmp ? tr('web.env_amp_locked_uni') : '';

    // Sustain select
    const susSel = $('envSusSel');
    susSel.innerHTML = '';
    const offO = document.createElement('option');
    offO.value = '-1';
    offO.textContent = tr('web.env_sus_off');
    susSel.appendChild(offO);
    for (let i = 0; i < n; ++i) {
      const o = document.createElement('option');
      o.value = String(i);
      o.textContent = `PT ${i + 1}`;
      susSel.appendChild(o);
    }
    susSel.value = String(E.env.sustainPoint);

    // Loop mode pills
    document.querySelectorAll('#envLoopPills .env-seg-btn').forEach((b) => {
      b.classList.toggle('active', Number(b.dataset.loop) === E.env.loopMode);
    });

    // Loop start / end selects
    const lsSel = $('envLoopStartSel');
    const leSel = $('envLoopEndSel');
    lsSel.innerHTML = '';
    leSel.innerHTML = '';
    for (let i = 0; i < n - 1; ++i) {
      const o = document.createElement('option');
      o.value = String(i);
      o.textContent = `PT ${i + 1}`;
      lsSel.appendChild(o);
    }
    for (let i = 1; i < n; ++i) {
      const o = document.createElement('option');
      o.value = String(i);
      o.textContent = `PT ${i + 1}`;
      leSel.appendChild(o);
    }
    lsSel.value = String(clamp(E.env.loopStart, 0, Math.max(0, n - 2)));
    leSel.value = String(clamp(E.env.loopEnd, 1, Math.max(1, n - 1)));
    const lpOff = E.env.loopMode === 0;
    $('envLoopPtsRow').classList.toggle('dim', lpOff);
    lsSel.disabled = lpOff;
    leSel.disabled = lpOff;
  }

  function renderTemplates() {
    const grid = $('envTmplGrid');
    if (!grid) return;
    grid.innerHTML = '';
    TEMPLATES.forEach((tm) => {
      const b = document.createElement('button');
      b.type = 'button';
      b.className = 'env-tmpl-btn';
      b.textContent = tr(tm.key);
      b.onclick = () => applyTemplate(tm.id, tr(tm.key));
      grid.appendChild(b);
    });
  }

  // Master ADSR slider mapping: A/D/R 0..16x (log-like with 1.00 near center), S 0..4x
  function masterToSlider(val, isSus) {
    const maxV = isSus ? 4 : 16;
    return Math.round(clamp(Math.sqrt(clamp(val, 0, maxV) / maxV) * 1000, 0, 1000));
  }
  function sliderToMaster(s, isSus) {
    const maxV = isSus ? 4 : 16;
    const u = clamp(Number(s) / 1000, 0, 1);
    const v = u * u * maxV;
    return Math.round(v * 100) / 100;
  }

  function renderMasterAdsr() {
    const grid = $('envMasterGrid');
    if (!grid) return;
    grid.innerHTML = '';
    const defs = [
      { idx: 0, key: 'attack', label: 'A', isSus: false },
      { idx: 1, key: 'decay', label: 'D', isSus: false },
      { idx: 2, key: 'sustain', label: 'S', isSus: true },
      { idx: 3, key: 'release', label: 'R', isSus: false },
    ];
    defs.forEach((d) => {
      const row = document.createElement('div');
      row.className = 'env-master-row';
      const lbl = document.createElement('span');
      lbl.className = 'env-master-lbl';
      lbl.textContent = d.label;

      const rng = document.createElement('input');
      rng.type = 'range';
      rng.className = 'env-slider';
      rng.min = '0';
      rng.max = '1000';
      rng.step = '1';
      rng.dataset.mKey = d.key;
      rng.value = String(masterToSlider(E.masterAdsr[d.key], d.isSus));

      const readout = document.createElement('span');
      readout.className = 'env-readout';
      readout.textContent = `x${Number(E.masterAdsr[d.key]).toFixed(2)}`;

      rng.oninput = () => {
        const v = sliderToMaster(rng.value, d.isSus);
        E.masterAdsr[d.key] = v;
        readout.textContent = `x${v.toFixed(2)}`;
        queueMasterAdsr(d.idx, v, false);
        updateHeaderMeta();
        drawGraph();
      };
      rng.onchange = () => {
        const v = sliderToMaster(rng.value, d.isSus);
        E.masterAdsr[d.key] = v;
        queueMasterAdsr(d.idx, v, true);
      };
      rng.ondblclick = () => {
        E.masterAdsr[d.key] = 1.0;
        rng.value = String(masterToSlider(1.0, d.isSus));
        readout.textContent = 'x1.00';
        queueMasterAdsr(d.idx, 1.0, true);
        updateHeaderMeta();
        drawGraph();
      };

      row.append(lbl, rng, readout);
      grid.appendChild(row);
    });
  }

  function renderUsesCard() {
    const list = $('envUsesList');
    if (!list || !E.env) return;
    list.innerHTML = '';
    const uses = E.env.uses || [];
    if (uses.length === 0) {
      const em = document.createElement('span');
      em.className = 'env-uses-empty';
      em.textContent = tr('web.env_unused');
      list.appendChild(em);
      return;
    }
    const col = envColor(E.env.id);
    uses.forEach((u) => {
      const chip = document.createElement('span');
      chip.className = 'env-use-chip';
      chip.style.setProperty('--env-col', col);
      chip.textContent = u;
      list.appendChild(chip);
    });
  }

  function renderAll() {
    if (!E.env) return;
    const view = $('viewEnv');
    if (view) view.style.setProperty('--env-col', envColor(E.env.id));
    renderStrip();
    updateHeaderMeta();
    renderActionButtons();
    renderPointInspector();
    renderSettingsCard();
    renderMasterAdsr();
    renderUsesCard();
    requestAnimationFrame(drawGraph);
  }

  function updateGestureHint() {
    const el = $('envGestureHint');
    if (!el) return;
    const isMob = window.innerWidth < 1024;
    el.textContent = tr(isMob ? 'web.env_hint_mobile' : 'web.env_hint');
  }

  function applyLabels() {
    const setTxt = (id, key) => { const el = $(id); if (el) el.textContent = tr(key); };
    updateGestureHint();
    const playBtn = $('envPlayBtn');
    if (playBtn) playBtn.textContent = '▶ ' + tr('web.env_hold_c4');
    const undoBtn = $('envUndoBtn');
    if (undoBtn) undoBtn.textContent = '↶ ' + tr('web.env_undo');
    setTxt('envAddPtBtn', 'web.env_add_pt');
    setTxt('envDelPtBtn', 'web.env_del_pt');
    setTxt('envSusToggleBtn', 'web.env_sus_btn');
    setTxt('envLoopStartBtn', 'web.env_loop_s');
    setTxt('envLoopEndBtn', 'web.env_loop_e');
    setTxt('envTmplTitle', 'web.env_templates');
    setTxt('envMasterTitle', 'web.env_master_adsr');
    setTxt('envPtTitle', 'web.env_sel_point');
    setTxt('envSetTitle', 'web.env_settings');
    setTxt('envUsesTitle', 'web.env_uses');
    setTxt('envLblTime', 'web.env_time');
    setTxt('envLblLevel', 'web.env_level');
    setTxt('envLblCurve', 'web.env_curve');
    setTxt('envLblSlope', 'web.env_slope');
    setTxt('envLblGroup', 'web.env_group');
    setTxt('envLblVelT', 'web.env_vel_time');
    setTxt('envLblVelL', 'web.env_vel_level');
    setTxt('envLblUnit', 'web.env_unit');
    setTxt('envLblBipolar', 'web.env_range');
    setTxt('envLblSustain', 'web.env_sustain');
    setTxt('envLblLoopMode', 'web.env_loop');
    setTxt('envLblLoopS', 'web.env_loop_start');
    setTxt('envLblLoopE', 'web.env_loop_end');

    const loopBtns = document.querySelectorAll('#envLoopPills .env-seg-btn');
    if (loopBtns.length >= 3) {
      loopBtns[0].textContent = tr('web.env_loop_off');
      loopBtns[1].textContent = tr('web.env_loop_held');
      loopBtns[2].textContent = tr('web.env_loop_always');
    }
    setSyncState(E.inFlight || E.pending.size > 0);
    renderTemplates();
    if (E.env) renderAll();
  }

  // --- Data Fetching & SSE Sync ---------------------------------------------

  async function refresh(idOverride = null) {
    if (!E.deps) return;
    if (typeof idOverride === 'number' && idOverride >= 0 && idOverride < 19) {
      E.selectedId = idOverride;
    }
    const { status, data } = await E.deps.api('GET', `/api/env/state?id=${E.selectedId}`);
    if (status !== 200 || !data || !data.ok) return;
    E.data = data;
    E.tempo = data.tempo || 120;
    if (data.masterAdsr) E.masterAdsr = { ...data.masterAdsr };
    if (data.selected) {
      E.env = cloneEnv(data.selected);
      E.selectedId = E.env.id;
      E.selectedPt = clamp(E.selectedPt, 0, Math.max(0, E.env.points.length - 1));
    }
    renderAll();
  }

  function selectEnvelope(id) {
    if (id === E.selectedId && E.env) return;
    E.selectedId = clamp(id, 0, 18);
    E.selectedPt = 1;
    refresh(E.selectedId);
  }

  function openEnvelope(id) {
    E.selectedId = clamp(typeof id === 'number' ? id : 16, 0, 18);
    E.selectedPt = 1;
    if (window.OGApp && window.OGApp.switchTab) {
      window.OGApp.switchTab('env');
    }
    refresh(E.selectedId);
  }

  function setTabActive(active) {
    const was = E.active;
    E.active = !!active;
    if (!E.active && was) {
      sendTestNote(false);
    }
    if (E.active) {
      requestAnimationFrame(() => {
        drawGraph();
        if (E.deps && E.deps.updateScrollHint) E.deps.updateScrollHint('envStripWrap', 'envStrip');
      });
    }
  }

  function onStateEvent() {
    if (!E.active || E.dragging) return;
    clearTimeout(E.refreshTimer);
    E.refreshTimer = setTimeout(() => refresh(E.selectedId), 80);
  }

  function onParamEvent(payload) {
    if (!E.env || !payload || !Array.isArray(payload.d)) return;
    let touched = false;
    let masterTouched = false;
    for (const item of payload.d) {
      if (item.src === E.clientId && typeof item.seq === 'number' && item.seq <= E.lastSentSeq) {
        continue;
      }
      if (item.t === 'ef' && item.id === E.env.id && item.pt >= 0 && item.pt < E.env.points.length) {
        const pt = E.env.points[item.pt];
        if (item.f === ENV_FIELD.Time) pt.time = item.v;
        else if (item.f === ENV_FIELD.Level) pt.level = item.v;
        else if (item.f === ENV_FIELD.Slope) pt.slope = item.v;
        else if (item.f === ENV_FIELD.Curve) pt.curve = Math.round(item.v);
        else if (item.f === ENV_FIELD.Group) pt.group = Math.round(item.v);
        else if (item.f === ENV_FIELD.VelTime) pt.velTime = item.v;
        else if (item.f === ENV_FIELD.VelLevel) pt.velLevel = item.v;
        touched = true;
      } else if (item.t === 'a' && item.i >= 6 && item.i <= 9) {
        const keys = ['attack', 'decay', 'sustain', 'release'];
        E.masterAdsr[keys[item.i - 6]] = item.v;
        masterTouched = true;
        touched = true;
      } else if (item.t === 'bpm') {
        E.tempo = item.v;
        touched = true;
      }
    }
    if (touched && E.active) {
      updateHeaderMeta();
      renderPointInspector();
      if (masterTouched) renderMasterAdsr();
      drawGraph();
      updateStripPreview(E.env.id);
    }
  }

  function onLiveEvent(payload) {
    E.live = payload || null;
    if (E.active && E.env) {
      requestAnimationFrame(drawGraph);
    }
  }

  // --- Wire Controls --------------------------------------------------------

  function wireControls() {
    wireGraphCanvas();

    $('envStrip').addEventListener('scroll', () => {
      if (E.deps && E.deps.updateScrollHint) E.deps.updateScrollHint('envStripWrap', 'envStrip');
    }, { passive: true });

    // Hold-to-play C4 button (works with mouse, touch, and keyboard)
    const playBtn = $('envPlayBtn');
    if (playBtn) {
      playBtn.addEventListener('pointerdown', (e) => {
        e.preventDefault();
        try { playBtn.setPointerCapture(e.pointerId); } catch (_) {}
        sendTestNote(true);
      });
      const releaseNote = () => sendTestNote(false);
      playBtn.addEventListener('pointerup', releaseNote);
      playBtn.addEventListener('pointercancel', releaseNote);
      playBtn.addEventListener('lostpointercapture', releaseNote);
    }
    window.addEventListener('blur', () => sendTestNote(false));

    // Action bar
    $('envUndoBtn').onclick = doUndo;
    $('envAddPtBtn').onclick = addPointAfterSelected;
    $('envDelPtBtn').onclick = () => deletePointWithUndo(E.selectedPt);
    $('envSusToggleBtn').onclick = () => {
      if (!E.env) return;
      setSustain(E.env.sustainPoint === E.selectedPt ? -1 : E.selectedPt);
    };
    $('envLoopStartBtn').onclick = () => {
      if (!E.env || E.selectedPt >= E.env.points.length - 1) return;
      const mode = E.env.loopMode > 0 ? E.env.loopMode : 1;
      const start = E.selectedPt;
      const end = Math.max(start + 1, E.env.loopEnd);
      setLoop(mode, start, Math.min(end, E.env.points.length - 1));
    };
    $('envLoopEndBtn').onclick = () => {
      if (!E.env || E.selectedPt <= 0) return;
      const mode = E.env.loopMode > 0 ? E.env.loopMode : 1;
      const end = E.selectedPt;
      const start = Math.min(end - 1, E.env.loopStart);
      setLoop(mode, Math.max(0, start), end);
    };

    // Point selector prev/next
    $('envPrevPtBtn').onclick = () => {
      if (!E.env) return;
      E.selectedPt = Math.max(0, E.selectedPt - 1);
      renderActionButtons();
      renderPointInspector();
      drawGraph();
    };
    $('envNextPtBtn').onclick = () => {
      if (!E.env) return;
      E.selectedPt = Math.min(E.env.points.length - 1, E.selectedPt + 1);
      renderActionButtons();
      renderPointInspector();
      drawGraph();
    };

    // Helper for slider undo snapshot on pointerdown
    const saveSliderUndoOnce = () => {
      if (!E.sliderUndoSaved && E.env) {
        pushUndo(E.env);
        E.sliderUndoSaved = true;
      }
    };
    const clearSliderUndo = () => { E.sliderUndoSaved = false; };

    // Time slider & number
    const tRange = $('envPtTimeRange');
    const tNum = $('envPtTimeNum');
    tRange.addEventListener('pointerdown', saveSliderUndoOnce);
    tRange.oninput = () => {
      if (!E.env || E.selectedPt <= 0) return;
      const v = sliderToTime(tRange.value, E.env.unit);
      E.env.points[E.selectedPt].time = v;
      tNum.value = E.env.unit === 'beats' ? String(Number(v.toFixed(2))) : String(Math.round(v));
      queueEnvField(E.env.id, E.selectedPt, ENV_FIELD.Time, v, false);
      updateHeaderMeta();
      drawGraph();
    };
    tRange.onchange = () => {
      clearSliderUndo();
      if (!E.env || E.selectedPt <= 0) return;
      queueEnvField(E.env.id, E.selectedPt, ENV_FIELD.Time, E.env.points[E.selectedPt].time, true);
    };
    tNum.onchange = () => {
      if (!E.env || E.selectedPt <= 0) return;
      pushUndo(E.env);
      const maxV = E.env.unit === 'beats' ? MAX_TIME_BEATS : MAX_TIME_MS;
      const v = clamp(Number(tNum.value) || 0, 0, maxV);
      E.env.points[E.selectedPt].time = v;
      tRange.value = String(timeToSlider(v, E.env.unit));
      queueEnvField(E.env.id, E.selectedPt, ENV_FIELD.Time, v, true);
      updateHeaderMeta();
      drawGraph();
    };

    // Level slider & number
    const lRange = $('envPtLvlRange');
    const lNum = $('envPtLvlNum');
    lRange.addEventListener('pointerdown', saveSliderUndoOnce);
    lRange.oninput = () => {
      if (!E.env) return;
      const v = clamp(Number(lRange.value) / 100, E.env.bipolar ? -1 : 0, 1);
      E.env.points[E.selectedPt].level = v;
      lNum.value = String(Math.round(v * 100));
      queueEnvField(E.env.id, E.selectedPt, ENV_FIELD.Level, v, false);
      drawGraph();
    };
    lRange.onchange = () => {
      clearSliderUndo();
      if (!E.env) return;
      queueEnvField(E.env.id, E.selectedPt, ENV_FIELD.Level, E.env.points[E.selectedPt].level, true);
    };
    lNum.onchange = () => {
      if (!E.env) return;
      pushUndo(E.env);
      const lo = E.env.bipolar ? -100 : 0;
      const pct = clamp(Number(lNum.value) || 0, lo, 100);
      const v = pct / 100;
      E.env.points[E.selectedPt].level = v;
      lRange.value = String(pct);
      queueEnvField(E.env.id, E.selectedPt, ENV_FIELD.Level, v, true);
      drawGraph();
    };

    // Curve pills
    document.querySelectorAll('#envCurvePills .env-seg-btn').forEach((b) => {
      b.onclick = () => {
        if (!E.env || E.selectedPt <= 0) return;
        const c = Number(b.dataset.curve);
        if (E.env.points[E.selectedPt].curve === c) return;
        pushUndo(E.env);
        E.env.points[E.selectedPt].curve = c;
        queueEnvField(E.env.id, E.selectedPt, ENV_FIELD.Curve, c, true);
        renderPointInspector();
        drawGraph();
      };
    });

    // Slope slider
    const sRange = $('envPtSlopeRange');
    sRange.addEventListener('pointerdown', saveSliderUndoOnce);
    sRange.oninput = () => {
      if (!E.env || E.selectedPt <= 0) return;
      const v = clamp(Number(sRange.value), -1, 1);
      E.env.points[E.selectedPt].slope = v;
      $('envPtSlopeVal').textContent = (v >= 0 ? '+' : '') + v.toFixed(2);
      queueEnvField(E.env.id, E.selectedPt, ENV_FIELD.Slope, v, false);
      drawGraph();
    };
    sRange.onchange = () => {
      clearSliderUndo();
      if (!E.env || E.selectedPt <= 0) return;
      queueEnvField(E.env.id, E.selectedPt, ENV_FIELD.Slope, E.env.points[E.selectedPt].slope, true);
    };
    sRange.ondblclick = () => {
      if (!E.env || E.selectedPt <= 0) return;
      pushUndo(E.env);
      E.env.points[E.selectedPt].slope = 0;
      sRange.value = '0';
      $('envPtSlopeVal').textContent = '+0.00';
      queueEnvField(E.env.id, E.selectedPt, ENV_FIELD.Slope, 0, true);
      drawGraph();
    };

    // Group select
    $('envPtGroupSel').onchange = (e) => {
      if (!E.env) return;
      pushUndo(E.env);
      const g = Number(e.target.value);
      E.env.points[E.selectedPt].group = g;
      queueEnvField(E.env.id, E.selectedPt, ENV_FIELD.Group, g, true);
      updateHeaderMeta();
      drawGraph();
    };

    // Velocity Time & Level sliders
    const vtRange = $('envPtVelTRange');
    vtRange.addEventListener('pointerdown', saveSliderUndoOnce);
    vtRange.oninput = () => {
      if (!E.env || E.selectedPt <= 0) return;
      const v = clamp(Number(vtRange.value), -1, 1);
      E.env.points[E.selectedPt].velTime = v;
      $('envPtVelTVal').textContent = `${v > 0 ? '+' : ''}${Math.round(v * 100)}%`;
      queueEnvField(E.env.id, E.selectedPt, ENV_FIELD.VelTime, v, false);
      updateHeaderMeta();
      drawGraph();
    };
    vtRange.onchange = () => {
      clearSliderUndo();
      if (!E.env || E.selectedPt <= 0) return;
      queueEnvField(E.env.id, E.selectedPt, ENV_FIELD.VelTime, E.env.points[E.selectedPt].velTime, true);
    };

    const vlRange = $('envPtVelLRange');
    vlRange.addEventListener('pointerdown', saveSliderUndoOnce);
    vlRange.oninput = () => {
      if (!E.env) return;
      const v = clamp(Number(vlRange.value), -1, 1);
      E.env.points[E.selectedPt].velLevel = v;
      $('envPtVelLVal').textContent = `${v > 0 ? '+' : ''}${Math.round(v * 100)}%`;
      queueEnvField(E.env.id, E.selectedPt, ENV_FIELD.VelLevel, v, false);
      drawGraph();
    };
    vlRange.onchange = () => {
      clearSliderUndo();
      if (!E.env) return;
      queueEnvField(E.env.id, E.selectedPt, ENV_FIELD.VelLevel, E.env.points[E.selectedPt].velLevel, true);
    };

    // Settings card controls
    $('envUnitMsBtn').onclick = () => setUnit('ms');
    $('envUnitBeatsBtn').onclick = () => setUnit('beats');
    $('envRangeUniBtn').onclick = () => setBipolar(false);
    $('envRangeBiBtn').onclick = () => setBipolar(true);
    $('envSusSel').onchange = (e) => setSustain(Number(e.target.value));
    document.querySelectorAll('#envLoopPills .env-seg-btn').forEach((b) => {
      b.onclick = () => {
        if (!E.env) return;
        const mode = Number(b.dataset.loop);
        let ls = E.env.loopStart;
        let le = E.env.loopEnd;
        if (mode > 0 && le <= ls) {
          ls = 0;
          le = Math.min(E.env.points.length - 1, Math.max(1, E.env.sustainPoint > 0 ? E.env.sustainPoint : 1));
        }
        setLoop(mode, ls, le);
      };
    });
    $('envLoopStartSel').onchange = (e) => {
      if (!E.env) return;
      const ls = Number(e.target.value);
      const le = Math.max(ls + 1, E.env.loopEnd);
      setLoop(E.env.loopMode || 1, ls, Math.min(le, E.env.points.length - 1));
    };
    $('envLoopEndSel').onchange = (e) => {
      if (!E.env) return;
      const le = Number(e.target.value);
      const ls = Math.min(le - 1, E.env.loopStart);
      setLoop(E.env.loopMode || 1, Math.max(0, ls), le);
    };

    // Master ADSR reset button
    $('envMasterResetBtn').onclick = () => {
      E.masterAdsr = { attack: 1, decay: 1, sustain: 1, release: 1 };
      for (let i = 0; i < 4; ++i) queueMasterAdsr(i, 1.0, i === 3);
      renderMasterAdsr();
      updateHeaderMeta();
      drawGraph();
    };

    window.addEventListener('resize', () => {
      updateGestureHint();
      if (E.active) {
        drawGraph();
        if (E.deps && E.deps.updateScrollHint) E.deps.updateScrollHint('envStripWrap', 'envStrip');
      }
    });
  }

  function init(deps) {
    E.deps = deps;
    wireControls();
    applyLabels();
    if (window.OGTheme) {
      window.OGTheme.onChange(() => {
        syncTheme();
        if (E.active) drawGraph();
      });
    }
  }

  window.OGEnv = {
    init,
    refresh,
    applyLabels,
    setTabActive,
    openEnvelope,
    onStateEvent,
    onParamEvent,
    onLiveEvent,
    selectPoint: (idx) => {
      if (!E.env) return;
      E.selectedPt = clamp(idx, 0, E.env.points.length - 1);
      renderActionButtons();
      renderPointInspector();
      drawGraph();
    },
    getState: () => ({ id: E.selectedId, pt: E.selectedPt, env: E.env, masterAdsr: E.masterAdsr }),
  };
})();
