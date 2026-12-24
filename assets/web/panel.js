// ORIGENESIS Web Editor — PANEL (PC 1-screen) & KNOBS (Smartphone) module (v0.99.1)
// All parameter metadata (names, ranges, units, defaults, groups, visibility) is
// loaded dynamically from /api/panel/schema (generated from engine ParamLayout).
(() => {
  'use strict';

  const themePal = () => (window.OGTheme ? window.OGTheme.current() : {
    isLight: false, isHc: false,
    ch: ['#FF4D5E', '#3DDC84', '#5B8CFF'],
    chLight: ['#FF8F9A', '#7DF0B0', '#96B5FF'],
    mod: '#C084FC', patch: '#38BDF8', perf: '#FFB547', fx: '#2DD4BF', glitch: '#F05FD0',
    accent: '#FF4D5E', vizBg: '#070A10', surface2: '#131722',
    line: '#1A1F2A', line2: '#242C3D', text: '#E9ECF2', text2: '#8B95AC', text3: '#626D85',
    highlight: '#FFFFFF', glowMult: 1.0,
  });
  let CH_COLORS = themePal().ch;
  let CH_LIGHT = themePal().chLight;
  const CH_NAMES = ['A', 'B', 'C'];
  let ACCENT_MOD = themePal().mod;
  let ACCENT_PATCH = themePal().patch;
  let ACCENT_PERF = themePal().perf;
  let ACCENT_FX = themePal().fx;
  function syncThemeTokens() {
    const pal = themePal();
    CH_COLORS = pal.ch;
    CH_LIGHT = pal.chLight;
    ACCENT_MOD = pal.mod;
    ACCENT_PATCH = pal.patch;
    ACCENT_PERF = pal.perf;
    ACCENT_FX = pal.fx;
  }

  // Extensible expand-target hooks for future v0.99.2 (WAVES), v0.99.3 (ENV), v0.99.4 (PAINT).
  const expandOverrides = {};

  const P = {
    deps: null, // { api, t, showToast, updateScrollHint }
    schema: null,
    ps: null, // current /api/panel/state payload
    viz: null, // current /api/panel/viz payload (computed by shared C++ ui/viz_data)
    live: null, // current 15 Hz SSE event: live payload
    liveTabActive: false,
    liveTimer: null,
    liveSubscribed: false,
    reelAngles: [0, 0, 0],
    frameRaf: 0,         // the one animation frame of the pictures (runFrame)
    redrawAsked: false,  // every picture in the next frame
    behindNew: false,    // the pictures behind an open large one were made again
    reelOn: false,
    reelLastMs: 0,
    // v0.99.1.2: 70 ms smooth VOICE articulatory pose animation per channel (interpolates between 15 Hz live packets)
    mouthAnim: [null, null, null],
    grandAnim: [[], [], []],  // GRAND: the sounding strings, smoothed between the ~15 Hz live events
    grandOn: false,
    grandLastMs: 0,
    grandKnob: ['', '', ''],  // the knob touched last, for the line under the picture
    mouthOn: false,
    mouthLastMs: 0,
    clientId: 'w_' + Math.random().toString(36).slice(2, 10),
    seq: 0,
    lastSentSeq: 0,
    pending: new Map(), // editKey -> { edit, isPerf }
    pendingCommit: false,
    inFlight: false,
    sendTimer: null,
    lastSendMs: 0,
    activeDragKey: null,
    convergeTimer: null,
    lastStepPos: -1,

    // UI selection state
    pcLfo: 0,
    pcEnv: 0,
    pcFxUnit: 0,
    pcPerfTab: 'arp', // 'arp' | 'step' | 'glitch' | 'key' | 'tape' | 'loop'
    splitOpen: true,  // v0.99.13: PC KEY/VEL SPLIT card collapsed state
    splitTab: 'key',  // 'key' | 'vel'
    soundingNotes: [], // live MIDI notes from SSE "keys"
    selStep: 0,
    tapTimes: [],
    lyricsErrors: '',
    mobSec: 'ch0', // 'ch0' | 'ch1' | 'ch2' | 'patch' | 'mod' | 'perf' | 'fx'
    mobSub: { ch0: 'src', ch1: 'src', ch2: 'src', mod: 'matrix', perf: 'arp', fx: 'fx0' },
    mobSrcGroup: [0, 0, 0],
    mobFine: false,
    expand: null, // { kind, ch, slot, groupIdx, fxUnit, lfoIdx, envIdx, stepIdx }

    // Live DOM registries: editKey -> Set of { update(val) }
    bindings: new Map(),
    // Live canvas redraw callbacks
    vizUpdaters: [],
    expandVizUpdaters: [],
    // Cached developed ImageGrid PNG previews ("slot:rev" -> { status, img })
    panelImgCache: new Map(),
  };

  const $ = (id) => document.getElementById(id);
  const tr = (k, args) => (P.deps ? P.deps.t(k, args) : k);
  const isJa = () => !!(P.deps && P.deps.getLang && P.deps.getLang() === 'ja');
  const isMobile = () => window.innerWidth < 1024;

  // --- Key & Value Helpers (exact ParamLayout mirror) -----------------------

  function makeEditKey(edit) {
    const t = edit.t;
    if (t === 'm' || t === 'a') return `${t}:${edit.t === 'a' && edit.i >= 6 ? 0 : edit.ch}:${edit.i}`;
    if (t === 'sp') return `sp:${edit.ch}:${edit.i}`;
    if (t === 's') return `s:${edit.ch}:${edit.sl}:${edit.i}`;
    if (t === 'f' || t === 'l' || t === 'st') return `${t}:${edit.u}:${edit.i}`;
    if (t === 'x' || t === 'fb') return `${t}:${edit.u}`;
    if (t === 'mu') return `mu:${edit.ch}`;
    if (t === 'arp' || t === 'gl' || t === 'key' || t === 'tape' || t === 'loop' || t === 'pc') return `${t}:${edit.i}`;
    return t; // 'dry', 'bpm'
  }

  function isPerfEdit(t) {
    return t === 'arp' || t === 'gl' || t === 'st' || t === 'bpm' || t === 'tape' || t === 'loop';
  }

  function clampDesc(desc, v) {
    if (!Number.isFinite(v)) return desc.def;
    let lo = desc.min, hi = desc.max;
    if (desc.kind === 'bool') { lo = 0; hi = 1; }
    else if (desc.kind === 'enum') { lo = 0; hi = Math.max(0, (desc.names ? desc.names.length : 1) - 1); }
    else if (desc.kind === 'env') { lo = 0; hi = 16; }
    else if (desc.kind === 'wave') { lo = 0; hi = 8; }
    let out = Math.max(lo, Math.min(hi, v));
    if (desc.kind !== 'float') out = Math.round(out);
    if (desc.zeroName && out < desc.zeroGap * 0.5) out = desc.min;
    return out;
  }

  function valToNorm(desc, v) {
    const lo = desc.min, hi = desc.max;
    if (hi <= lo) return 0;
    const c = Math.max(lo, Math.min(hi, v));
    if (desc.scale === 'log' && lo > 0) {
      return Math.max(0, Math.min(1, Math.log(Math.max(c, lo) / lo) / Math.log(hi / lo)));
    }
    return (c - lo) / (hi - lo);
  }

  function normToVal(desc, n) {
    const c = Math.max(0, Math.min(1, n));
    let v;
    if (desc.scale === 'log' && desc.min > 0 && desc.max > desc.min) {
      v = desc.min * Math.pow(desc.max / desc.min, c);
    } else {
      v = desc.min + (desc.max - desc.min) * c;
    }
    if (desc.kind !== 'float') return Math.round(v);
    if (desc.step && desc.step > 0) {
      v = Math.round(v / desc.step) * desc.step;
      if (Math.abs(v) < 1e-6) v = 0;
    }
    return clampDesc(desc, v);
  }

  function stepDesc(desc, v, dir, fine) {
    dir = dir < 0 ? -1 : 1;
    if (desc.zeroName) {
      if (v < desc.zeroGap * 0.5) return dir > 0 ? Math.min(desc.zeroGap, desc.max) : desc.min;
      if (dir < 0 && v <= desc.zeroGap + 1e-4) return desc.min;
    }
    if (desc.kind !== 'float') {
      const range = desc.max - desc.min;
      let s = 1;
      if (!fine && desc.kind === 'int') {
        if (desc.bigStep > 0) s = Math.round(desc.bigStep);
        else if (desc.unit === 'note') s = 12;
        else if (range >= 16) s = Math.max(1, Math.round(range / 16));
      }
      return clampDesc(desc, Math.round(v) + dir * s);
    }
    if (desc.step && desc.step > 0) {
      const s = fine ? desc.step : (desc.bigStep > 0 ? desc.bigStep : desc.step * 2);
      let out = Math.round((v + dir * s) / desc.step) * desc.step;
      if (Math.abs(out) < 1e-6) out = 0;
      return clampDesc(desc, out);
    }
    if (desc.unit === 'semi' || desc.unit === 'cent') {
      return clampDesc(desc, Math.round(v) + dir * (fine ? 1 : 5));
    }
    if ((desc.unit === 'hz' || desc.unit === 'ms' || desc.unit === 'ratio') && desc.min > 0) {
      return clampDesc(desc, v * Math.pow(2, dir * (fine ? 1 / 24 : 1 / 6)));
    }
    return clampDesc(desc, v + dir * (desc.max - desc.min) * (fine ? 0.005 : 0.025));
  }

  function formatDelayBeats(beats) {
    if (P.schema && P.schema.delayNotes) {
      for (const [b, name] of P.schema.delayNotes) {
        if (Math.abs(b - beats) < 1e-3) return name;
      }
    }
    return beats.toFixed(2) + ' B';
  }

  function formatVal(desc, v, extraCtx) {
    if (extraCtx && extraCtx.delaySyncTime) {
      return formatDelayBeats(extraCtx.beatsVal);
    }
    if (desc.kind === 'enum') {
      const idx = Math.round(v);
      return (desc.names && idx >= 0 && idx < desc.names.length) ? desc.names[idx] : '?';
    }
    if (desc.kind === 'bool') return v >= 0.5 ? 'ON' : 'OFF';
    if (desc.kind === 'env') return v < 0.5 ? '--' : `ENV ${Math.round(v)}`;
    if (desc.kind === 'wave') return v < 0.5 ? '--' : `WAVE ${Math.round(v)}`;
    if (desc.kind === 'int') {
      const iv = Math.round(v) + (desc.offset || 0);
      if (desc.unit === 'note') return midiNoteName(iv);
      if (desc.offset) return iv === 0 ? '0' : (iv > 0 ? `+${iv}` : `${iv}`);
      if (desc.unit === 'semi') return (desc.min < 0 && iv >= 0 ? '+' : '') + `${iv} st`;
      if (desc.unit === 'number1') return `${iv + 1}`;
      if (desc.unit === 'percent_int') return `${iv}%`;
      return `${iv}`;
    }
    if (desc.zeroName) {
      if (v < desc.zeroGap * 0.5) return desc.zeroName;
      v = Math.max(v, desc.zeroGap);
    }
    const range = desc.max - desc.min;
    switch (desc.unit) {
      case 'hz':
        if (v >= 1000) return `${(v / 1000).toFixed(2)}k`;
        return v < 100 ? `${v.toFixed(1)}Hz` : `${Math.round(v)}Hz`;
      case 'ms':
        if (v >= 1000) return `${(v / 1000).toFixed(2)}s`;
        return v < 10 ? `${v.toFixed(1)}ms` : `${Math.round(v)}ms`;
      case 'semi': return `${v >= 0 ? '+' : ''}${Math.round(v)}st`;
      case 'cent': return `${v >= 0 ? '+' : ''}${Math.round(v)}ct`;
      case 'db': return `${v >= 0 ? '+' : ''}${v.toFixed(1)}dB`;
      case 'percent': return `${Math.round(v * 100)}%`;
      case 'percent_int': return `${Math.round(v)}%`;
      case 'ratio':
        if (desc.min < 0) {
          const rv = Math.abs(v) < 0.005 ? 0 : v;
          return `${rv.toFixed(2)}x`;
        }
        return `x${v.toFixed(2)}`;
      case 'number1': return `${Math.round(v) + 1}`;
      default:
        if (desc.k === 'f1_trim' || desc.k === 'f2_trim' || desc.k === 'f3_trim') {
          const iv = Math.round(v);
          return iv === 0 ? '0%' : (iv > 0 ? `+${iv}%` : `${iv}%`);
        }
        if (desc.bipolar && Math.abs(v) < 0.005) return desc.k === 'pan' || desc.k === 'amp_pan' ? 'C' : (range <= 4 ? '0.00' : '0');
        if (desc.k === 'pan' || desc.k === 'amp_pan') {
          const p = Math.round(v * 100);
          return p < 0 ? `L${-p}` : `R${p}`;
        }
        return range <= 4 ? `${desc.bipolar && v > 0 ? '+' : ''}${v.toFixed(2)}`
          : range <= 40 ? `${v.toFixed(1)}` : `${Math.round(v)}`;
    }
  }

  // v0.99.7: an Image Filter with SOURCE CURVE reads POSITION as SHIFT (the
  // line moved along the frequency axis), as the device's SLOT page.
  function isCurveSlot(sSchema, sp) {
    if (!sSchema || sSchema.key !== 'imagefilter' || !sp) return false;
    const d = sSchema.params.find((p) => p.k === 'source');
    return !!d && Math.round(sp.params[d.i]) === 1;
  }
  function slotParamDesc(sSchema, d, sp) {
    if (d.k === 'position' && isCurveSlot(sSchema, sp)) return Object.assign({}, d, { l: 'SHIFT' });
    return d;
  }

  function ruleVisible(rules, paramIdx, vals) {
    if (!rules || !rules.length) return true;
    for (const r of rules) {
      if (r.p !== paramIdx) continue;
      const dv = Math.round(vals[r.dep] ?? 0);
      if (r.op === 'eq' && dv !== r.val) return false;
      if (r.op === 'neq' && dv === r.val) return false;
      if (r.op === 'gte' && dv < r.val) return false;
      if (r.op === 'lt' && dv >= r.val) return false;
    }
    return true;
  }

  // --- Throttled Latest-Wins Batch Sender (<= 30 req/s, max 1 in-flight) ----

  function applyLocalState(edit) {
    if (!P.ps) return;
    const t = edit.t;
    const v = edit.v;
    if (t === 'm') {
      const ch = P.ps.channels[edit.ch];
      if (ch && ch.params) ch.params[edit.i] = v;
    } else if (t === 's') {
      const sl = P.ps.channels[edit.ch]?.slots[edit.sl];
      if (sl && sl.params) sl.params[edit.i] = v;
    } else if (t === 'a') {
      if (edit.i >= 6) P.ps.masterAdsr[edit.i - 6] = v;
      else if (P.ps.channels[edit.ch]) P.ps.channels[edit.ch].amp[edit.i] = v;
    } else if (t === 'sp') {
      const ch = P.ps.channels[edit.ch];
      if (ch && ch.split) {
        const iv = Math.round(v);
        ch.split[edit.i] = iv;
        if (edit.i === 2 && ch.split[2] > ch.split[3]) ch.split[3] = ch.split[2];
        if (edit.i === 3 && ch.split[3] < ch.split[2]) ch.split[2] = ch.split[3];
        if (edit.i === 6 && ch.split[6] > ch.split[7]) ch.split[7] = ch.split[6];
        if (edit.i === 7 && ch.split[7] < ch.split[6]) ch.split[6] = ch.split[7];
        syncKeysSplit();
      }
    } else if (t === 'f') {
      const u = P.ps.fx.units[edit.u];
      if (u && u.params) u.params[edit.i] = v;
    } else if (t === 'l') {
      if (P.ps.lfos[edit.u]) P.ps.lfos[edit.u][edit.i] = v;
    } else if (t === 'x') {
      if (P.ps.matrix[edit.u]) P.ps.matrix[edit.u].amt = v;
    } else if (t === 'mu') {
      if (P.ps.channels[edit.ch]) P.ps.channels[edit.ch].mute = v >= 0.5;
    } else if (t === 'fb') {
      if (P.ps.fx.units[edit.u]) P.ps.fx.units[edit.u].bypass = v >= 0.5;
    } else if (t === 'dry') {
      P.ps.fx.dry = v >= 0.5;
    } else if (t === 'arp') {
      P.ps.perf.arp[edit.i] = v;
    } else if (t === 'gl') {
      P.ps.perf.glitch[edit.i] = v;
    } else if (t === 'st') {
      if (P.ps.perf.steps[edit.u]) P.ps.perf.steps[edit.u][edit.i] = Math.round(v);
    } else if (t === 'bpm') {
      P.ps.tempo = v;
      const stEl = $('statTempo');
      if (stEl) stEl.textContent = `♩${Number(v).toFixed(1)}`;
      const ptEl = $('phoneTempoBtn');
      if (ptEl) ptEl.textContent = `♩${Math.round(Number(v))}`;
    } else if (t === 'key' && P.ps.perf.key) {
      const kFields = ['lock', 'rows', 'root', 'scale', 'chord', 'notes', 'type', 'voicing', 'voiceLeading', 'strumMs', 'strumDir'];
      const kf = kFields[edit.i];
      if (kf) P.ps.perf.key[kf] = Math.round(v);
    } else if (t === 'tape' && P.ps.perf.tape) {
      const tFields = ['mode', 'stopMs', 'startMs', 'curve'];
      const tf = tFields[edit.i];
      if (tf) P.ps.perf.tape[tf] = Math.round(v);
    } else if (t === 'loop' && P.ps.perf.loop) {
      const lFields = ['source', 'length', 'quantize', 'feedback', 'level', 'mute', 'click', 'clickLevel', 'countIn'];
      const lf = lFields[edit.i];
      if (lf) P.ps.perf.loop[lf] = Math.round(v);
    } else if (t === 'pc' && P.ps.patchCommon) {
      if (edit.i === 0) P.ps.patchCommon.voices = Math.round(v);
      else if (edit.i === 1) P.ps.patchCommon.monoMode = Math.round(v);
      else if (edit.i === 2) P.ps.patchCommon.gainDb = v;
      else if (edit.i === 3) P.ps.patchCommon.maxVoices = Math.round(v);
      else if (edit.i === 4) P.ps.patchCommon.effectiveVoices = Math.round(v);
    }
  }

  function readLocalState(edit) {
    if (!P.ps) return 0;
    const t = edit.t;
    if (t === 'm') return P.ps.channels[edit.ch]?.params[edit.i] ?? 0;
    if (t === 's') return P.ps.channels[edit.ch]?.slots[edit.sl]?.params[edit.i] ?? 0;
    if (t === 'a') return edit.i >= 6 ? (P.ps.masterAdsr[edit.i - 6] ?? 1) : (P.ps.channels[edit.ch]?.amp[edit.i] ?? 0);
    if (t === 'sp') return P.ps.channels[edit.ch]?.split?.[edit.i] ?? 0;
    if (t === 'f') return P.ps.fx.units[edit.u]?.params[edit.i] ?? 0;
    if (t === 'l') return P.ps.lfos[edit.u]?.[edit.i] ?? 0;
    if (t === 'x') return P.ps.matrix[edit.u]?.amt ?? 0;
    if (t === 'mu') return P.ps.channels[edit.ch]?.mute ? 1 : 0;
    if (t === 'fb') return P.ps.fx.units[edit.u]?.bypass ? 1 : 0;
    if (t === 'dry') return P.ps.fx.dry ? 1 : 0;
    if (t === 'arp') return P.ps.perf.arp[edit.i] ?? 0;
    if (t === 'gl') return P.ps.perf.glitch[edit.i] ?? 0;
    if (t === 'st') return P.ps.perf.steps[edit.u]?.[edit.i] ?? 0;
    if (t === 'bpm') return P.ps.tempo ?? 120;
    if (t === 'key' && P.ps.perf.key) {
      const kFields = ['lock', 'rows', 'root', 'scale', 'chord', 'notes', 'type', 'voicing', 'voiceLeading', 'strumMs', 'strumDir'];
      return P.ps.perf.key[kFields[edit.i]] ?? 0;
    }
    if (t === 'tape' && P.ps.perf.tape) {
      const tFields = ['mode', 'stopMs', 'startMs', 'curve'];
      return P.ps.perf.tape[tFields[edit.i]] ?? 0;
    }
    if (t === 'loop' && P.ps.perf.loop) {
      const lFields = ['source', 'length', 'quantize', 'feedback', 'level', 'mute', 'click', 'clickLevel', 'countIn'];
      return P.ps.perf.loop[lFields[edit.i]] ?? 0;
    }
    if (t === 'pc' && P.ps.patchCommon) {
      if (edit.i === 0) return P.ps.patchCommon.voices ?? 8;
      if (edit.i === 1) return P.ps.patchCommon.monoMode ?? 0;
      if (edit.i === 2) return P.ps.patchCommon.gainDb ?? 0;
    }
    return 0;
  }

  function notifyBindings(key, val) {
    const set = P.bindings.get(key);
    if (set) set.forEach((b) => b.update(val));
    askRedraw();
  }

  function queueEdit(edit, commit = false) {
    const key = makeEditKey(edit);
    applyLocalState(edit);
    notifyBindings(key, edit.v);

    P.pending.set(key, { edit: { ...edit }, isPerf: isPerfEdit(edit.t) });
    if (commit) P.pendingCommit = true;
    scheduleFlush(commit);
  }

  function scheduleFlush(immediate = false) {
    if (P.inFlight) return;
    const now = performance.now();
    const wait = immediate ? 0 : Math.max(0, 33 - (now - P.lastSendMs));
    if (wait <= 1) {
      clearTimeout(P.sendTimer);
      P.sendTimer = null;
      flushBatch();
    } else if (!P.sendTimer) {
      P.sendTimer = setTimeout(() => {
        P.sendTimer = null;
        flushBatch();
      }, wait);
    }
  }

  async function flushBatch() {
    if (P.inFlight || (P.pending.size === 0 && !P.pendingCommit)) return;
    P.inFlight = true;
    P.lastSendMs = performance.now();
    const edits = [];
    P.pending.forEach((entry) => edits.push(entry.edit));
    P.pending.clear();
    const commit = P.pendingCommit;
    P.pendingCommit = false;
    const seq = ++P.seq;
    P.lastSentSeq = seq;

    try {
      await P.deps.api('POST', '/api/panel/batch', {
        clientId: P.clientId,
        seq,
        commit,
        edits,
      }, 0);
    } finally {
      P.inFlight = false;
      if (P.pending.size > 0 || P.pendingCommit) {
        scheduleFlush(P.pendingCommit);
      }
    }
  }

  async function sendStructure(payload, skipRefresh = false) {
    const { status, data } = await P.deps.api('POST', '/api/panel/structure', payload);
    if (status === 200 && data && data.ok) {
      if (!skipRefresh) await refreshState();
      return data;
    } else if (data && data.error) {
      P.deps.showToast(data.error);
    }
    return null;
  }

  // v0.99.30: a STEP preset or RAND. The device answers 409 ("own") when the
  // slot holds a pattern of one's own: ask, then send it again with "force".
  async function replaceStep(payload, done) {
    const { status, data } = await P.deps.api('POST', '/api/panel/structure', payload);
    if (status === 200 && data && data.ok) {
      await refreshState();
      if (done) done(data);
    } else if (status === 409 && data && data.own && !payload.force) {
      P.deps.openConfirm(tr('web.step_own_title'), tr('web.step_own_body'), tr('web.step_own_ok'),
        () => replaceStep({ ...payload, force: true }, done));
    } else if (data && data.error) {
      P.deps.showToast(data.error);
    }
  }

  // --- SVG Knob Geometry & Unified Control Factory --------------------------

  const ARC_R = 16;
  const ARC_CX = 20;
  const ARC_CY = 19;
  const START_DEG = 135; // 7:30 clock
  const SWEEP_DEG = 270;

  function polar(cx, cy, r, deg) {
    const rad = (deg * Math.PI) / 180;
    return [cx + r * Math.cos(rad), cy + r * Math.sin(rad)];
  }

  function arcPath(deg0, deg1) {
    if (Math.abs(deg1 - deg0) < 0.3) return '';
    const a = Math.min(deg0, deg1);
    const b = Math.max(deg0, deg1);
    const [x0, y0] = polar(ARC_CX, ARC_CY, ARC_R, a);
    const [x1, y1] = polar(ARC_CX, ARC_CY, ARC_R, b);
    const large = (b - a) > 180 ? 1 : 0;
    return `M ${x0.toFixed(2)} ${y0.toFixed(2)} A ${ARC_R} ${ARC_R} 0 ${large} 1 ${x1.toFixed(2)} ${y1.toFixed(2)}`;
  }

  const BG_ARC_D = arcPath(START_DEG, START_DEG + SWEEP_DEG);

  function showDragHud(el, label, text, fine) {
    const hud = $('knobDragHud');
    if (!hud) return;
    const rect = el.getBoundingClientRect();
    const cx = Math.max(66, Math.min(window.innerWidth - 66, rect.left + rect.width / 2));
    const cy = Math.max(58, rect.top - 10);
    hud.style.left = `${cx}px`;
    hud.style.top = `${cy}px`;
    hud.style.setProperty('--hud-col', el.style.getPropertyValue('--ctrl-col') || themePal().accent);
    hud.innerHTML = `<div class="hud-lbl">${escHtml(label)}${fine ? '<span class="hud-fine">FINE</span>' : ''}</div>` +
                    `<div class="hud-val">${escHtml(text)}</div>`;
    hud.classList.remove('hidden');
  }

  function hideDragHud() {
    const hud = $('knobDragHud');
    if (hud) hud.classList.add('hidden');
  }

  function escHtml(s) {
    return String(s).replace(/&/g, '&amp;').replace(/</g, '&lt;').replace(/>/g, '&gt;');
  }

  function registerBinding(key, updater) {
    if (!P.bindings.has(key)) P.bindings.set(key, new Set());
    P.bindings.get(key).add(updater);
  }

  // Creates a rotary knob, toggle, or select bound directly to ParamDesc + edit descriptor.
  // The modes in the order they are shown. (schema.modes itself is by number: a
  // channel's mode is the index there.)
  function modesAsShown() {
    return P.schema.modeOrder.map((id) => P.schema.modes[id]);
  }

  // The names of an enum parameter of the channel's mode, as the schema has them.
  function modeEnumNames(ch, key) {
    const cp = P.ps && P.ps.channels && P.ps.channels[ch];
    const m = cp && P.schema && P.schema.modes[cp.mode];
    const d = m && m.params.find((x) => x.k === key);
    return d && d.names && d.names.length ? d.names : ['?'];
  }

  function isGrandChannel(ch) {
    const cp = P.ps && P.ps.channels && P.ps.channels[ch];
    return !!cp && !!P.schema && cp.enabled && P.schema.modes[cp.mode] && P.schema.modes[cp.mode].key === 'grand';
  }

  function createParamControl(desc, editTemplate, color, opts = {}) {
    const key = makeEditKey(editTemplate);
    const label = opts.labelOverride || desc.l;
    const wrap = document.createElement('div');
    wrap.className = opts.cardClass ? `${opts.cardClass} pctrl` : 'pctrl';
    wrap.style.setProperty('--ctrl-col', color);
    if (editTemplate.t === 'm' && isGrandChannel(editTemplate.ch)) {
      // GRAND: what the knob does, as a tooltip and (touched) under the picture.
      wrap.title = tr(`ch.grand_${desc.k}`);
      const show = () => {
        if (P.grandKnob[editTemplate.ch] === desc.k) return;
        P.grandKnob[editTemplate.ch] = desc.k;
        askRedraw();
      };
      wrap.addEventListener('pointerdown', show);
      wrap.addEventListener('focusin', show);
    }

    const curVal = () => readLocalState(editTemplate);

    // 1) Bool -> Glow Toggle Pill
    if (desc.kind === 'bool') {
      const btn = document.createElement('button');
      btn.type = 'button';
      btn.className = 'pctrl-toggle';
      const lbl = document.createElement('div');
      lbl.className = 'pctrl-lbl';
      lbl.textContent = label;
      const update = (v) => {
        const on = v >= 0.5;
        btn.classList.toggle('on', on);
        btn.textContent = on ? 'ON' : 'OFF';
      };
      btn.onclick = () => {
        const next = curVal() >= 0.5 ? 0 : 1;
        queueEdit({ ...editTemplate, v: next }, true);
        if (opts.onChange) opts.onChange(next);
      };
      update(curVal());
      registerBinding(key, { update });
      wrap.append(btn, lbl);
      return wrap;
    }

    // 2) Enum / WaveRef / EnvRef -> Compact Select (when opts.asSelect !== false)
    if ((desc.kind === 'enum' || desc.kind === 'wave' || desc.kind === 'env') && opts.asSelect !== false) {
      const sel = document.createElement('select');
      sel.className = 'pctrl-sel';
      if (desc.kind === 'enum' && desc.names) {
        desc.names.forEach((nm, idx) => {
          const o = document.createElement('option');
          o.value = String(idx);
          o.textContent = nm;
          sel.appendChild(o);
        });
      } else {
        const max = desc.kind === 'env' ? 16 : 8;
        const pfx = desc.kind === 'env' ? 'ENV ' : 'WAVE ';
        const o0 = document.createElement('option');
        o0.value = '0';
        o0.textContent = '--';
        sel.appendChild(o0);
        for (let k = 1; k <= max; ++k) {
          const o = document.createElement('option');
          o.value = String(k);
          o.textContent = pfx + k;
          sel.appendChild(o);
        }
      }
      const lbl = document.createElement('div');
      lbl.className = 'pctrl-lbl';
      lbl.textContent = label;
      const update = (v) => { sel.value = String(Math.round(v)); };
      sel.onchange = () => {
        const next = Number(sel.value);
        queueEdit({ ...editTemplate, v: next }, true);
        if (opts.onChange) opts.onChange(next);
      };
      update(curVal());
      registerBinding(key, { update });
      wrap.append(sel, lbl);
      return wrap;
    }

    // 3) Float / Int -> Rotary SVG Knob
    const dial = document.createElement('div');
    dial.className = 'pctrl-dial';
    dial.setAttribute('role', 'slider');
    dial.setAttribute('aria-label', label);
    dial.setAttribute('aria-valuemin', String(desc.min));
    dial.setAttribute('aria-valuemax', String(desc.max));
    dial.innerHTML =
      `<svg viewBox="0 0 40 36">` +
      `<circle class="knob-body" cx="${ARC_CX}" cy="${ARC_CY}" r="11.5" stroke-width="1.2"/>` +
      `<path class="knob-ring-bg" d="${BG_ARC_D}" fill="none" stroke-width="3.1" stroke-linecap="round"/>` +
      `<path class="knob-ring-val" d="" fill="none" stroke-width="3.2" stroke-linecap="round"/>` +
      `<line class="knob-ptr" x1="${ARC_CX}" y1="${ARC_CY}" x2="${ARC_CX}" y2="${ARC_CY - 8.5}" stroke-width="1.9" stroke-linecap="round"/>` +
      `</svg>`;
    const valArc = dial.querySelector('.knob-ring-val');
    const ptr = dial.querySelector('.knob-ptr');

    const lbl = document.createElement('div');
    lbl.className = 'pctrl-lbl';
    lbl.textContent = label;

    const valEl = document.createElement('div');
    valEl.className = 'pctrl-val';
    valEl.title = tr('web.panel_click_input');

    const update = (v) => {
      const n = valToNorm(desc, v);
      const deg = START_DEG + n * SWEEP_DEG;
      let dStr;
      if (desc.bipolar) {
        const zeroN = valToNorm(desc, desc.offset ? -desc.offset : 0);
        const zeroDeg = START_DEG + zeroN * SWEEP_DEG;
        dStr = arcPath(zeroDeg, deg);
      } else {
        dStr = arcPath(START_DEG, deg);
      }
      valArc.setAttribute('d', dStr);
      const [px0, py0] = polar(ARC_CX, ARC_CY, 3.2, deg);
      const [px1, py1] = polar(ARC_CX, ARC_CY, 10.2, deg);
      ptr.setAttribute('x1', px0.toFixed(2));
      ptr.setAttribute('y1', py0.toFixed(2));
      ptr.setAttribute('x2', px1.toFixed(2));
      ptr.setAttribute('y2', py1.toFixed(2));
      const fmt = formatVal(desc, v);
      valEl.textContent = fmt;
      dial.setAttribute('aria-valuenow', String(v));
      dial.setAttribute('aria-valuetext', fmt);
    };

    // Drag + Double-Tap Reset + Shift/FINE/Horizontal-Fine
    let dragging = false;
    let pointerId = null;
    let startX = 0, startY = 0;
    let lastY = 0;
    let curNorm = 0;
    let moved = false;
    let lastTapMs = 0;

    dial.addEventListener('pointerdown', (e) => {
      if (e.button !== 0 && e.pointerType === 'mouse') return;
      e.preventDefault();
      dial.setPointerCapture(e.pointerId);
      dragging = true;
      pointerId = e.pointerId;
      startX = e.clientX;
      startY = lastY = e.clientY;
      curNorm = valToNorm(desc, curVal());
      moved = false;
      P.activeDragKey = key;
      wrap.classList.add('is-dragging');
      showDragHud(wrap, label, formatVal(desc, curVal()), e.shiftKey || P.mobFine);
    });

    dial.addEventListener('pointermove', (e) => {
      if (!dragging || e.pointerId !== pointerId) return;
      e.preventDefault();
      const dy = lastY - e.clientY;
      lastY = e.clientY;
      const totalDist = Math.hypot(e.clientX - startX, e.clientY - startY);
      if (totalDist > 4) moved = true;
      if (!moved) return;

      // Fine control: Shift (PC), FINE toggle (mobile), or horizontal drag distance (touch)
      const horizPx = Math.abs(e.clientX - startX);
      let fineFactor = (e.shiftKey || P.mobFine) ? 6.0 : 1.0;
      if (e.pointerType !== 'mouse' && fineFactor === 1.0 && horizPx > 45) {
        fineFactor = Math.min(6.0, 1.0 + (horizPx - 45) / 28);
      }
      const strokePx = 150 * fineFactor;
      curNorm = Math.max(0, Math.min(1, curNorm + dy / strokePx));
      let nextVal = normToVal(desc, curNorm);
      // Tactile magnetic detents at -1x, 0x, +1x for bipolar speed knobs (disabled in FINE mode)
      if (desc.unit === 'ratio' && desc.bipolar && fineFactor < 1.5) {
        const raw = desc.min + (desc.max - desc.min) * curNorm;
        for (const snap of [-1, 0, 1]) {
          if (Math.abs(raw - snap) <= 0.08) { nextVal = snap; break; }
        }
      }
      if (Math.abs(nextVal - curVal()) > 1e-6) {
        queueEdit({ ...editTemplate, v: nextVal }, false);
        if (opts.onChange) opts.onChange(nextVal);
      }
      showDragHud(wrap, label, formatVal(desc, curVal()), fineFactor > 1.8);
    });

    const endDrag = (e) => {
      if (!dragging || e.pointerId !== pointerId) return;
      dragging = false;
      pointerId = null;
      wrap.classList.remove('is-dragging');
      hideDragHud();
      if (moved) {
        queueEdit({ ...editTemplate, v: curVal() }, true);
      } else {
        // Double-tap / double-click resets to default
        const now = performance.now();
        if (now - lastTapMs < 320) {
          lastTapMs = 0;
          queueEdit({ ...editTemplate, v: desc.def }, true);
          if (opts.onChange) opts.onChange(desc.def);
        } else {
          lastTapMs = now;
        }
      }
      clearTimeout(P.convergeTimer);
      P.convergeTimer = setTimeout(() => { P.activeDragKey = null; }, 160);
    };
    dial.addEventListener('pointerup', endDrag);
    dial.addEventListener('pointercancel', endDrag);
    // Prevent iOS Safari scroll / rubber-band bounce while dragging a knob
    // (especially on short panels like WT where the container has no overflow).
    let touchActive = false;
    dial.addEventListener('touchstart', () => { touchActive = true; }, { passive: true });
    dial.addEventListener('touchmove', (e) => {
      if (dragging || touchActive) e.preventDefault();
    }, { passive: false });
    const endTouch = () => { touchActive = false; };
    dial.addEventListener('touchend', endTouch, { passive: true });
    dial.addEventListener('touchcancel', endTouch, { passive: true });

    // Mouse wheel (PC)
    dial.addEventListener('wheel', (e) => {
      e.preventDefault();
      const dir = e.deltaY < 0 ? 1 : -1;
      const nextVal = stepDesc(desc, curVal(), dir, e.shiftKey);
      queueEdit({ ...editTemplate, v: nextVal }, true);
      if (opts.onChange) opts.onChange(nextVal);
    }, { passive: false });

    // Direct numeric entry on clicking the value label
    valEl.onclick = (e) => {
      e.stopPropagation();
      if (wrap.querySelector('.pctrl-inline-in')) return;
      const inp = document.createElement('input');
      inp.type = 'text';
      inp.inputMode = 'decimal';
      inp.className = 'pctrl-inline-in';
      const raw = curVal();
      if (desc.unit === 'percent') inp.value = String(Math.round(raw * 100));
      else if (desc.offset) inp.value = String(Math.round(raw) + desc.offset);
      else inp.value = desc.kind === 'int' ? String(Math.round(raw)) : Number(raw.toFixed(3)).toString();
      valEl.classList.add('hidden');
      wrap.appendChild(inp);
      inp.focus();
      inp.select();

      let done = false;
      const finish = (apply) => {
        if (done) return;
        done = true;
        if (apply) {
          const parsed = parseFloat(inp.value.trim());
          if (Number.isFinite(parsed)) {
            let v = parsed;
            if (desc.unit === 'percent') v = parsed / 100;
            else if (desc.offset) v = parsed - desc.offset;
            v = clampDesc(desc, v);
            queueEdit({ ...editTemplate, v }, true);
            if (opts.onChange) opts.onChange(v);
          }
        }
        inp.remove();
        valEl.classList.remove('hidden');
      };
      inp.onkeydown = (ke) => {
        if (ke.key === 'Enter') { ke.preventDefault(); finish(true); }
        if (ke.key === 'Escape') { ke.preventDefault(); finish(false); }
      };
      inp.onblur = () => finish(true);
    };

    update(curVal());
    registerBinding(key, { update });
    wrap.append(dial, lbl, valEl);
    return wrap;
  }

  // --- Miniature & Expanded Canvas Visualizers ------------------------------

  function prepCanvas(cv) {
    const dpr = Math.min(2, window.devicePixelRatio || 1);
    const rect = cv.getBoundingClientRect();
    const w = Math.max(60, Math.round(rect.width * dpr));
    const h = Math.max(36, Math.round(rect.height * dpr));
    if (cv.width !== w || cv.height !== h) { cv.width = w; cv.height = h; }
    const ctx = cv.getContext('2d');
    ctx.setTransform(dpr, 0, 0, dpr, 0, 0);
    return { ctx, w: rect.width || w / dpr, h: rect.height || h / dpr };
  }

  // --- Shared-Calculation Device-Matched Canvas Visualizers (v0.99.1.1) -----
  // Every curve/spectrum/waveform comes directly from /api/panel/viz (C++ ui/viz_data)
  // and developed ImageGrid previews come from /api/panel/image. Zero duplicated DSP.

  function hexAlpha(hex, a) {
    const h = hex.replace('#', '');
    const n = parseInt(h.length === 3 ? h.split('').map((c) => c + c).join('') : h, 16);
    return `rgba(${(n >> 16) & 255},${(n >> 8) & 255},${n & 255},${a})`;
  }

  function vizAspectClass(mode) {
    if (mode === 1) return 'viz-fm';
    if (mode === 9 || mode === 10 || mode === 11 || mode === 12 || mode === 13) return 'ratio-130';
    return '';
  }

  // Fit a sub-rectangle of exact target aspect ratio centered inside (w, h).
  function fitRect(w, h, ratio) {
    if (w / h > ratio) {
      const rw = h * ratio;
      return { x: (w - rw) / 2, y: 0, w: rw, h };
    }
    const rh = w / ratio;
    return { x: 0, y: (h - rh) / 2, w, h: rh };
  }

  function requestDevelopedImage(slot, rev) {
    if (!slot || slot < 1) return null;
    const key = `${slot}:${rev || 0}`;
    const hit = P.panelImgCache.get(key);
    if (hit) return hit;
    const entry = { status: 'loading', img: null };
    P.panelImgCache.set(key, entry);
    // Keep cache small (max 16 revisions)
    if (P.panelImgCache.size > 16) {
      const firstKey = P.panelImgCache.keys().next().value;
      if (firstKey && firstKey !== key) P.panelImgCache.delete(firstKey);
    }
    const img = new Image();
    img.decoding = 'async';
    img.onload = () => {
      entry.status = 'ok';
      entry.img = img;
      askRedraw();
    };
    img.onerror = () => {
      entry.status = 'err';
      askRedraw();
    };
    img.src = `/api/panel/image?slot=${slot}&rev=${rev || 0}`;
    return entry;
  }

  function drawPanelBg(ctx, x, y, w, h, col) {
    const pal = themePal();
    ctx.fillStyle = pal.vizBg;
    ctx.fillRect(x, y, w, h);
    ctx.fillStyle = hexAlpha(col, pal.isHc ? 0.0 : (pal.isLight ? 0.045 : 0.055));
    ctx.fillRect(x, y, w, h);
  }

  function strokeGlowPoly(ctx, pts, col, lw, glowAlpha) {
    if (!pts || pts.length < 2) return;
    ctx.save();
    ctx.lineJoin = 'round';
    ctx.lineCap = 'round';
    const gm = themePal().glowMult;
    if (glowAlpha * gm > 0.01) {
      ctx.strokeStyle = col;
      ctx.globalAlpha = glowAlpha * gm;
      ctx.lineWidth = lw + 2.2;
      ctx.beginPath();
      pts.forEach(([x, y], i) => { if (i === 0) ctx.moveTo(x, y); else ctx.lineTo(x, y); });
      ctx.stroke();
    }
    ctx.globalAlpha = 1;
    ctx.strokeStyle = col;
    ctx.lineWidth = lw;
    ctx.beginPath();
    pts.forEach(([x, y], i) => { if (i === 0) ctx.moveTo(x, y); else ctx.lineTo(x, y); });
    ctx.stroke();
    ctx.restore();
  }

  function drawSliderBar(ctx, x, y, w, value, col, leftLbl, rightLbl, fontPx) {
    const fs = Math.max(7.5, fontPx || 8.5);
    ctx.font = `700 ${fs}px JetBrains Mono, monospace`;
    ctx.textBaseline = 'middle';
    let x0 = x, x1 = x + w;
    if (leftLbl) {
      ctx.fillStyle = col;
      ctx.textAlign = 'left';
      ctx.fillText(leftLbl, x0, y);
      x0 += ctx.measureText(leftLbl).width + 5;
    }
    if (rightLbl) {
      ctx.fillStyle = themePal().text2;
      ctx.textAlign = 'right';
      ctx.fillText(rightLbl, x1, y);
      x1 -= ctx.measureText(rightLbl).width + 5;
    }
    if (x1 <= x0 + 6) return;
    const u = Math.max(0, Math.min(1, value || 0));
    const kx = x0 + u * (x1 - x0);
    ctx.fillStyle = themePal().line2;
    ctx.fillRect(x0, y - 1, x1 - x0, 2);
    ctx.fillStyle = col;
    ctx.fillRect(x0, y - 1, kx - x0, 2);
    ctx.fillStyle = themePal().highlight;
    ctx.beginPath();
    ctx.roundRect(kx - 2.2, y - 3.2, 4.4, 6.4, 1.2);
    ctx.fill();
  }

  function drawDevelopedImageInBox(ctx, box, v, col, showOverlay, livePos) {
    if (!v || !v.hasImg) {
      ctx.fillStyle = themePal().text3;
      ctx.font = `700 ${Math.max(9, Math.round(box.h * 0.1))}px JetBrains Mono, monospace`;
      ctx.textAlign = 'center';
      ctx.textBaseline = 'middle';
      ctx.fillText('NO IMAGE', box.x + box.w / 2, box.y + box.h / 2);
      return;
    }
    const entry = requestDevelopedImage(v.slot, v.imgRev);
    if (!entry || entry.status !== 'ok' || !entry.img || !entry.img.naturalWidth) {
      ctx.fillStyle = themePal().text3;
      ctx.font = `700 ${Math.max(9, Math.round(box.h * 0.095))}px JetBrains Mono, monospace`;
      ctx.textAlign = 'center';
      ctx.textBaseline = 'middle';
      ctx.fillText(entry && entry.status === 'err' ? 'NO IMAGE' : 'LOADING…', box.x + box.w / 2, box.y + box.h / 2);
      return;
    }
    let dw = box.w, dh = box.h;
    if (showOverlay) {
      const a = (v.aspect && v.aspect > 0) ? v.aspect : (entry.img.naturalWidth / Math.max(1, entry.img.naturalHeight));
      if (box.w / box.h > a) {
        dw = Math.max(4, box.h * a);
      } else {
        dh = Math.max(4, box.w / a);
      }
    }
    const dx = box.x + (box.w - dw) / 2;
    const dy = box.y + (box.h - dh) / 2;
    ctx.save();
    ctx.imageSmoothingEnabled = true;
    ctx.drawImage(entry.img, dx, dy, dw, dh);
    if (showOverlay) {
      // 5 horizontal octave lines matching ChannelScreen::drawImageGraph
      ctx.strokeStyle = hexAlpha(themePal().text, 0.22);
      ctx.lineWidth = 0.8;
      for (let k = 1; k < 6; ++k) {
        const yy = dy + (dh * k) / 6;
        ctx.beginPath(); ctx.moveTo(dx, yy); ctx.lineTo(dx + dw, yy); ctx.stroke();
      }
      // Amber start/end loop markers
      const sx = dx + Math.max(0, Math.min(1, v.start ?? 0)) * dw;
      const ex = dx + Math.max(0, Math.min(1, v.end ?? 1)) * dw;
      ctx.strokeStyle = ACCENT_PERF;
      ctx.lineWidth = 1.2;
      ctx.beginPath();
      ctx.moveTo(sx, dy); ctx.lineTo(sx, dy + dh);
      ctx.moveTo(ex, dy); ctx.lineTo(ex, dy + dh);
      ctx.stroke();
      const fs = Math.max(7.5, Math.min(10, box.h * 0.085));
      ctx.fillStyle = ACCENT_PERF;
      ctx.font = `700 ${fs}px JetBrains Mono, monospace`;
      ctx.textAlign = 'left';
      ctx.textBaseline = 'bottom';
      ctx.fillText('LOOP', sx + 2, dy + dh - 2);
      // image:N badge top-right
      const tag = `image:${v.slot}`;
      ctx.font = `700 ${fs}px JetBrains Mono, monospace`;
      const tw = ctx.measureText(tag).width + 6;
      ctx.fillStyle = hexAlpha(themePal().vizBg, 0.82);
      ctx.fillRect(box.x + box.w - tw - 2, box.y + 2, tw, fs + 3);
      ctx.fillStyle = themePal().text2;
      ctx.textAlign = 'right';
      ctx.textBaseline = 'top';
      ctx.fillText(tag, box.x + box.w - 5, box.y + 3.5);
    }
    if (typeof livePos === 'number' && livePos >= 0) {
      const lx = dx + Math.max(0, Math.min(1, livePos)) * dw;
      ctx.shadowColor = themePal().highlight; ctx.shadowBlur = 5;
      ctx.strokeStyle = themePal().highlight;
      ctx.lineWidth = 1.5;
      ctx.beginPath(); ctx.moveTo(lx, dy); ctx.lineTo(lx, dy + dh); ctx.stroke();
      ctx.shadowBlur = 0;
    }
    ctx.restore();
  }

  const KEY_WHITE = '#E9ECF2', KEY_BLACK = '#12171F';  // a piano's keys do not follow the theme

  // Words that fit `maxW`: at spaces, or anywhere in a language without them.
  function wrapCanvasText(ctx, text, maxW, maxLines) {
    const parts = text.match(/[\x21-\x7e]+|\s+|[^\x21-\x7e\s]/g) || [];
    const lines = [''];
    for (const p of parts) {
      const cur = lines[lines.length - 1];
      if (cur && ctx.measureText(cur + p).width > maxW && !/^[\s、。，．]$/.test(p)) {
        if (lines.length === maxLines) { lines[maxLines - 1] = `${cur.trimEnd()}…`; break; }
        lines.push(p.trimStart());
      } else {
        lines[lines.length - 1] = cur + p;
      }
    }
    return lines;
  }

  // GRAND: what stays the same between two frames, per canvas (v0.99.33): the panel under the
  // dots, everything that hides them (the space around the case, the strings at rest, the bridge,
  // the case), the keyboard's lines with the words, the dots that touch the case's inside and their
  // way to each string. Made again when the size, the colours, the words or the plan change.
  const grandStill = new WeakMap();
  const GRAND_DOT_MAX = 1.65;  // the largest radius of a dot, in units of the picture

  function grandParts(ctx, id, v, geo) {
    let g = grandStill.get(ctx.canvas);
    if (g && g.rim !== v.rim && g.id === id && g.plan === JSON.stringify([v.rim, v.x, v.end])) g.rim = v.rim;
    if (g && g.id === id && g.rim === v.rim) return g;
    const { ox, oy, fr, sx, sy, pX, pW, pY, pH, kY, kH, X, Y, kx, ke, rim, isBlack, col, pal, word } = geo;
    const m = ctx.getTransform();
    const layer = (draw) => {
      const cv = document.createElement('canvas');
      cv.width = ctx.canvas.width;
      cv.height = ctx.canvas.height;
      const c = cv.getContext('2d');
      c.setTransform(m);
      draw(c);
      return cv;
    };
    const tracePlan = (c) => rim.forEach(([a, b], i) => { if (i === 0) c.moveTo(X(a), Y(b)); else c.lineTo(X(a), Y(b)); });
    g = { id, rim: v.rim, plan: JSON.stringify([v.rim, v.x, v.end]), dots: [], dist: [] };

    // The panel and the case, filled a little: the soundboard.
    g.under = layer((c) => {
      drawPanelBg(c, ox, oy, fr.w, fr.h, col);
      c.strokeStyle = hexAlpha(col, 0.35);
      c.lineWidth = 1;
      c.strokeRect(ox + 0.5, oy + 0.5, fr.w - 1, fr.h - 1);
      c.beginPath();
      tracePlan(c);
      c.closePath();
      c.fillStyle = hexAlpha(col, 0.05);
      c.fill();
    });

    g.over = layer((c) => {
      // The panel around the case: it cuts the dots on the case's edge, so that they are drawn
      // without a clip (a clip to this shape for some 300 dots took the GPU 50 ms a frame).
      if (rim.length) {
        c.save();
        c.beginPath();
        c.rect(ox + 1, oy + 1, fr.w - 2, fr.h - 2);
        tracePlan(c);
        c.closePath();
        c.clip('evenodd');
        drawPanelBg(c, ox, oy, fr.w, fr.h, col);
        c.restore();
      }
      // The strings at rest (every fourth), the bridge and the case.
      c.lineWidth = Math.max(0.6, 0.5 * sx);
      c.strokeStyle = hexAlpha(pal.text3, 0.32);
      c.beginPath();
      for (let k = 0; k < kx.length; k += 4) { c.moveTo(X(kx[k]), Y(ke[k])); c.lineTo(X(kx[k]), kY - 1); }
      c.stroke();
      c.lineWidth = Math.max(1, 0.9 * sx);
      c.strokeStyle = hexAlpha(col, 0.5);
      c.beginPath();
      for (let k = 0; k < kx.length; k += 3) { if (k === 0) c.moveTo(X(kx[k]), Y(ke[k])); else c.lineTo(X(kx[k]), Y(ke[k])); }
      c.stroke();
      c.lineWidth = Math.max(1, sx);
      c.strokeStyle = hexAlpha(pal.text2, 0.85);
      c.beginPath();
      tracePlan(c);
      c.stroke();
    });

    // The keyboard over the lit white keys, and the line of words.
    g.keys = layer((c) => {
      const whiteW = pW / 52;
      c.fillStyle = hexAlpha(KEY_BLACK, whiteW > 3.2 ? 0.4 : 0.22);
      for (let i = 1; i < 52; ++i) c.fillRect(pX + i * whiteW - 0.25, kY, 0.5, kH);
      c.fillStyle = KEY_BLACK;
      for (let k = 0; k < kx.length; ++k) if (isBlack(k)) c.fillRect(X(kx[k]) - 0.3 * whiteW, kY, 0.6 * whiteW, 0.6 * kH);
      c.strokeStyle = hexAlpha(col, 0.5);
      c.lineWidth = 1;
      c.strokeRect(pX - 0.5, kY - 0.5, pW + 1, kH + 1);
      if (word) {
        c.font = `600 ${Math.max(7.5, 6.6 * sy)}px "Noto Sans JP", "Noto Sans SC", "Noto Sans TC", system-ui, sans-serif`;
        c.fillStyle = pal.text2;
        c.textAlign = 'left';
        c.textBaseline = 'top';
        wrapCanvasText(c, word, fr.w - 8 * sx, 2).forEach((ln, i) => c.fillText(ln, ox + 4 * sx, kY + kH + (3 + i * 8.6) * sy));
      }
    });

    // The dots that touch the inside of the case, even at their largest.
    const plan = new Path2D();
    tracePlan(plan);
    plan.closePath();
    const r = GRAND_DOT_MAX * sx + 0.5, q = 0.7 * r;
    const around = [[0, 0], [r, 0], [-r, 0], [0, r], [0, -r], [q, q], [-q, q], [q, -q], [-q, -q]];
    const step = 5 * sx;
    for (let gy = pY + 3 * sy; gy < pY + pH - 1; gy += step) {
      for (let gx = pX + 3 * sx; gx < pX + pW - 1; gx += step) {
        // isPointInPath: the path goes through the transform, the point does not.
        if (around.some(([dx, dy]) => ctx.isPointInPath(plan, (gx + dx) * m.a, (gy + dy) * m.d))) g.dots.push([gx, gy]);
      }
    }
    g.distTo = (key) => g.dist[key] || (g.dist[key] = Float32Array.from(g.dots, ([gx, gy]) => Math.hypot(gx - X(kx[key]), gy - Y(ke[key])) / sx));
    grandStill.set(ctx.canvas, g);
    return g;
  }

  function drawGrandViz(ctx, w, h, v, chIdx, col, light) {
    const pal = themePal();
    const fr = fitRect(w, h, 130 / 110);
    const sx = fr.w / 130, sy = fr.h / 110;
    const ox = fr.x, oy = fr.y;
    // Small pictures (the strip) have no room for the line of words: the piano takes it.
    const words = fr.h >= 120;
    const pX = ox + 4 * sx, pW = 122 * sx, pY = oy + 13 * sy, pH = (words ? 61 : 77) * sy;
    const kY = pY + pH, kH = (words ? 11 : 15) * sy;
    const X = (q) => pX + (q / 1000) * pW, Y = (q) => pY + (q / 1000) * pH;
    const kx = v.x || [], ke = v.end || [], rim = v.rim || [];
    const isBlack = (k) => [1, 3, 6, 8, 10].includes((k + 21) % 12);
    const on = P.grandAnim[chIdx] || [];
    const t = performance.now() / 1000;
    const word = words ? tr(`ch.grand_${P.grandKnob[chIdx] || 'play'}`) : '';
    const theme = document.documentElement.dataset.theme || '';
    const id = [w, h, ctx.canvas.width, ctx.canvas.height, col, theme, document.fonts ? document.fonts.status : '', word].join('|');
    const g = grandParts(ctx, id, v, { ox, oy, fr, sx, sy, pX, pW, pY, pH, kY, kH, X, Y, kx, ke, rim, isBlack, col, pal, word });
    const paste = (layer) => {  // pixel for pixel
      ctx.save();
      ctx.setTransform(1, 0, 0, 1, 0, 0);
      ctx.drawImage(layer, 0, 0);
      ctx.restore();
    };
    paste(g.under);

    // The soundboard's dots: rings from every sounding string's bridge.
    const body = 0.6 + 0.8 * (v.body ?? 0.5);
    const rings = on.filter((s) => s.lvl > 0.02).map((s) => {
      const high = s.key / 87;
      return { lvl: s.lvl, dist: g.distTo(s.key), k: 2 * Math.PI / (34 - 24 * high), at: 2 * Math.PI * (1 + 1.4 * high) * t };
    });
    const rest = hexAlpha(col, 0.32);
    g.dots.forEach(([gx, gy], n) => {
      let m = 0;
      for (const q of rings) m += q.lvl * Math.exp(-q.dist[n] / 26) * Math.cos(q.dist[n] * q.k - q.at);
      m *= body;
      const a = Math.min(1, Math.abs(m) * 1.5);
      const r = Math.max(0.5, (0.55 + (m > 0 ? GRAND_DOT_MAX - 0.55 : 0.4) * a) * sx);
      ctx.fillStyle = a > 0.06 ? hexAlpha(light, 0.25 + 0.75 * a) : rest;
      ctx.beginPath(); ctx.arc(gx, gy, r, 0, 2 * Math.PI); ctx.fill();
    });
    paste(g.over);

    // Heading: the notes, and how many of the voices (not the strings that only die away in the picture).
    const now = on.filter((s) => s.told);
    ctx.font = `700 ${Math.max(6.5, 6.2 * sy)}px JetBrains Mono, monospace`;
    ctx.textBaseline = 'top';
    ctx.textAlign = 'right';
    ctx.fillStyle = now.length ? light : pal.text3;
    const count = `${now.length}/${v.voices || 8}`;
    ctx.fillText(count, ox + fr.w - 4 * sx, oy + 2.5 * sy);
    ctx.textAlign = 'left';
    const room = fr.w - 14 * sx - ctx.measureText(count).width;
    let names = [...new Set(now.map((s) => s.key))].sort((a, b) => a - b).map((k) => midiNoteName(k + 21)).join(' ');
    ctx.fillStyle = names ? light : pal.text2;
    if (!names) names = 'GRAND PIANO';
    while (names.length > 1 && ctx.measureText(names).width > room) names = `${names.replace(/…$/, '').slice(0, -1)}…`;
    ctx.fillText(names, ox + 4 * sx, oy + 2.5 * sy);

    // The struck strings: how far they swing, the string itself, its hammer.
    for (const s of on) {
      const high = s.key / 87;
      const x0 = X(kx[s.key]), y0 = Y(ke[s.key]), len = kY - 1 - y0;
      const amp = s.lvl * (4.6 - 2.6 * high) * sx;
      const om = 2 * Math.PI * (5 + 3 * high) * t;
      const third = 0.3 * (v.bright ?? 0.5) * amp;
      const seg = 24;
      if (amp > 0.4) {
        ctx.fillStyle = hexAlpha(col, 0.22);
        ctx.strokeStyle = hexAlpha(col, 0.45);
        ctx.lineWidth = 0.7;
        ctx.beginPath();
        for (let q = 0; q <= seg; ++q) ctx.lineTo(x0 - amp * Math.sin(Math.PI * q / seg), y0 + (q / seg) * len);
        for (let q = seg; q >= 0; --q) ctx.lineTo(x0 + amp * Math.sin(Math.PI * q / seg), y0 + (q / seg) * len);
        ctx.fill();
        ctx.stroke();
      }
      ctx.strokeStyle = s.lvl > 0.55 ? pal.highlight : light;
      ctx.globalAlpha = 0.45 + 0.55 * s.lvl;
      ctx.lineWidth = Math.max(1, (1.3 - 0.5 * high) * sx);
      ctx.beginPath();
      for (let q = 0; q <= seg; ++q) {
        const f = q / seg;
        ctx.lineTo(x0 + amp * Math.sin(Math.PI * f) * Math.cos(om) + third * Math.sin(3 * Math.PI * f) * Math.cos(2.7 * om), y0 + f * len);
      }
      ctx.stroke();
      ctx.fillStyle = light;
      ctx.fillRect(x0 - 1.4 * sx, y0 - sy, 2.8 * sx, 2 * sy);
      ctx.globalAlpha = 1;
      const gone = (performance.now() - s.struckMs) / 200;
      if (gone >= 0 && gone < 1) {
        const hw = (7 - 4 * (v.hammer ?? 0.5)) * sx;
        ctx.fillStyle = pal.highlight;
        ctx.globalAlpha = (1 - gone) * (0.4 + 0.6 * s.vel);
        ctx.beginPath(); ctx.roundRect(x0 - hw / 2, kY - 1 - 0.12 * len - 1.5 * sy, hw, 3 * sy, 1.2 * sx); ctx.fill();
        ctx.globalAlpha = 1;
      }
    }

    // The keyboard: white, the lit white keys, the lines and the black keys, the lit black keys.
    const whiteW = pW / 52;
    ctx.fillStyle = KEY_WHITE;
    ctx.fillRect(pX, kY, pW, kH);
    const keyLit = (s) => {
      if (!s.held) return;
      ctx.fillStyle = hexAlpha(col, 0.55 + 0.45 * s.vel);
      if (isBlack(s.key)) ctx.fillRect(X(kx[s.key]) - 0.42 * whiteW, kY, 0.84 * whiteW, 0.62 * kH);
      else ctx.fillRect(X(kx[s.key]) - whiteW / 2, kY, whiteW, kH);
    };
    on.filter((s) => !isBlack(s.key)).forEach(keyLit);
    paste(g.keys);
    on.filter((s) => isBlack(s.key)).forEach(keyLit);
  }

  function drawSourceViz(cv, chIdx) {
    if (!P.ps || !P.schema) return;
    const cp = P.ps.channels[chIdx];
    const col = CH_COLORS[chIdx];
    const light = CH_LIGHT[chIdx];
    const { ctx, w, h } = prepCanvas(cv);
    ctx.clearRect(0, 0, w, h);
    ctx.fillStyle = themePal().vizBg;
    ctx.fillRect(0, 0, w, h);

    if (!cp.enabled) {
      ctx.fillStyle = themePal().text3;
      ctx.font = '700 11px JetBrains Mono, monospace';
      ctx.textAlign = 'center';
      ctx.textBaseline = 'middle';
      ctx.fillText('OFF', w / 2, h / 2);
      return;
    }

    const vch = P.viz && P.viz.channels && P.viz.channels[chIdx];
    const v = vch && vch.src;
    const lv = P.live && P.live.ch && P.live.ch[chIdx];
    if (!v || !v.kind) {
      ctx.fillStyle = themePal().text3;
      ctx.font = '700 10px JetBrains Mono, monospace';
      ctx.textAlign = 'center';
      ctx.textBaseline = 'middle';
      ctx.fillText(P.schema.modes[cp.mode].name, w / 2, h / 2);
      return;
    }

    const fs = Math.max(7.5, Math.min(11, h * 0.082));

    // --- 0) VA: MAIN + MOD stacked, 3 full periods matching drawVaPage ---
    if (v.kind === 'va') {
      const pad = 4, gap = 4;
      const boxH = (h - pad * 2 - gap) / 2;
      const cfg = v.cfg || 0;
      const sides = [
        { name: 'MAIN', lbl: v.mainLabel || '', data: v.main || [], active: true, y: pad },
        { name: 'MOD', lbl: v.modLabel || '', data: v.mod || [], active: cfg > 0, y: pad + boxH + gap },
      ];
      sides.forEach((sd) => {
        ctx.save();
        ctx.globalAlpha = sd.active ? 1 : 0.42;
        ctx.fillStyle = hexAlpha(col, 0.06);
        ctx.strokeStyle = hexAlpha(col, 0.32);
        ctx.lineWidth = 1;
        ctx.beginPath();
        ctx.roundRect(pad, sd.y, w - pad * 2, boxH, 4);
        ctx.fill();
        ctx.stroke();

        ctx.font = `700 ${fs}px JetBrains Mono, monospace`;
        ctx.textBaseline = 'top';
        ctx.fillStyle = light;
        ctx.textAlign = 'left';
        ctx.fillText(sd.name, pad + 5, sd.y + 3);
        ctx.fillStyle = themePal().text2;
        ctx.textAlign = 'right';
        ctx.fillText(sd.lbl, w - pad - 5, sd.y + 3);

        const wy0 = sd.y + fs + 6;
        const wh = Math.max(10, sd.y + boxH - wy0 - 4);
        const cy = wy0 + wh * 0.5;
        const half = wh * 0.44;
        ctx.strokeStyle = hexAlpha(col, 0.16);
        ctx.beginPath(); ctx.moveTo(pad + 5, cy); ctx.lineTo(w - pad - 5, cy); ctx.stroke();

        const arr = sd.data;
        if (arr.length >= 2) {
          const pts = arr.map((q, i) => [
            pad + 5 + (i / (arr.length - 1)) * (w - pad * 2 - 10),
            cy - (q / 1000) * half,
          ]);
          strokeGlowPoly(ctx, pts, light, h > 140 ? 1.8 : 1.35, 0.25);
        }
        ctx.restore();
      });
      return;
    }

    // --- 1) FM: exact og::fmAlgo graph matching drawFmPage ---
    if (v.kind === 'fm') {
      drawPanelBg(ctx, 0, 0, w, h, col);
      const activeOps = v.ops || [0, 1, 2, 3];
      const cars = new Set(v.carriers || [0]);
      const fbs = new Set(v.fb || []);
      const mods = v.mods || [];
      const depth = {};
      activeOps.forEach((op) => { depth[op] = 0; });
      let maxD = 0;
      for (let pass = 0; pass < 6; ++pass) {
        activeOps.forEach((k) => {
          if (cars.has(k)) return;
          activeOps.forEach((t) => {
            if ((mods[t] || []).includes(k)) {
              depth[k] = Math.max(depth[k], depth[t] + 1);
              maxD = Math.max(maxD, depth[k]);
            }
          });
        });
      }

      ctx.font = `700 ${fs}px JetBrains Mono, monospace`;
      ctx.fillStyle = light;
      ctx.textAlign = 'left';
      ctx.textBaseline = 'top';
      ctx.fillText(`ALGO ${String((v.algo || 0) + 1).padStart(2, '0')}`, 6, 4);
      const fbPct = Math.round((v.fbAmt || 0) * 100);
      ctx.fillStyle = fbPct > 0 ? ACCENT_PERF : themePal().text3;
      ctx.textAlign = 'right';
      ctx.fillText(`FB ${fbPct}%`, w - 6, 4);

      const topY = fs + 10;
      const botY = h - 10;
      const rows = Array.from({ length: maxD + 1 }, () => []);
      for (let i = activeOps.length - 1; i >= 0; --i) rows[depth[activeOps[i]]].push(activeOps[i]);
      const maxCols = Math.max(1, ...rows.map((r) => r.length));
      const bw = Math.min(28, Math.max(15, Math.floor((w - 16 - (maxCols - 1) * 6) / maxCols)));
      const bh = Math.min(20, Math.max(12, Math.floor((botY - topY) / Math.max(2.6, (maxD + 1) * 1.45))));
      const pos = {};
      rows.forEach((ops, d) => {
        const y = maxD === 0 ? (topY + botY) / 2 : (botY - bh / 2) - (d / maxD) * (botY - topY - bh);
        const span = ops.length * bw + (ops.length - 1) * 6;
        const x0 = (w - span) / 2;
        ops.forEach((op, idx) => {
          pos[op] = [x0 + idx * (bw + 6) + bw / 2, y];
        });
      });

      // Connections (modulator -> carrier)
      ctx.strokeStyle = hexAlpha(themePal().text, 0.45);
      ctx.lineWidth = 1.2;
      activeOps.forEach((dst) => {
        (mods[dst] || []).forEach((src) => {
          if (!pos[src] || !pos[dst]) return;
          ctx.beginPath();
          ctx.moveTo(pos[src][0], pos[src][1] + bh / 2);
          ctx.lineTo(pos[dst][0], pos[dst][1] - bh / 2);
          ctx.stroke();
        });
      });
      // Carriers down to OUT line
      const outY = h - 4;
      ctx.strokeStyle = hexAlpha(col, 0.55);
      activeOps.forEach((op) => {
        if (!cars.has(op) || !pos[op]) return;
        ctx.beginPath();
        ctx.moveTo(pos[op][0], pos[op][1] + bh / 2);
        ctx.lineTo(pos[op][0], outY);
        ctx.stroke();
      });

      activeOps.forEach((op) => {
        const [cx, cy] = pos[op];
        const isCar = cars.has(op);
        const isFb = fbs.has(op);
        if (isFb) {
          ctx.strokeStyle = ACCENT_PERF;
          ctx.lineWidth = 1.1;
          ctx.beginPath();
          ctx.roundRect(cx + bw / 2 - 2, cy - bh / 2 - 3, 6, bh + 1, 2);
          ctx.stroke();
        }
        ctx.fillStyle = isCar ? col : themePal().surface2;
        ctx.strokeStyle = isCar ? light : themePal().text3;
        ctx.lineWidth = 1.1;
        ctx.beginPath();
        ctx.roundRect(cx - bw / 2, cy - bh / 2, bw, bh, 3);
        ctx.fill();
        ctx.stroke();
        ctx.fillStyle = isCar ? themePal().vizBg : themePal().text;
        ctx.font = `700 ${Math.max(8.5, Math.floor(bh * 0.62))}px JetBrains Mono, monospace`;
        ctx.textAlign = 'center';
        ctx.textBaseline = 'middle';
        ctx.fillText(String(op + 1), cx, cy + 0.5);
      });
      return;
    }

    // --- 2) WT: 3D slanted waterfall stack matching drawWtGraph ---
    if (v.kind === 'wt') {
      drawPanelBg(ctx, 0, 0, w, h, col);
      const frames = v.frames || [];
      const barY = h - 7;
      const livePos = (lv && typeof lv.v === 'number') ? Math.max(0, Math.min(1, lv.v / 1000)) : (v.pos || 0);
      drawSliderBar(ctx, 5, barY, w - 10, livePos, col, '', '', fs);
      if (!frames.length) {
        ctx.fillStyle = themePal().text3;
        ctx.font = `700 ${fs + 1}px JetBrains Mono, monospace`;
        ctx.textAlign = 'center';
        ctx.textBaseline = 'middle';
        ctx.fillText('NO TABLE', w / 2, (h - 14) / 2);
        return;
      }
      const totalFrames = v.count || frames.length;
      const curIdx = Math.round(livePos * Math.max(0, totalFrames - 1));
      ctx.fillStyle = light;
      ctx.font = `700 ${fs}px JetBrains Mono, monospace`;
      ctx.textAlign = 'left';
      ctx.textBaseline = 'top';
      ctx.fillText(`FRAME ${curIdx + 1} / ${totalFrames}`, 6, 4);

      const m = frames.length;
      const sx = w / 157, sy = (h - 12) / 100;
      const ww = 96 * sx, amp = 11 * sy;
      const bx = 8 * sx, by = (h - 12) - 16 * sy;
      const plotFrame = (arr, ox, oy, strokeCol, alpha, glow) => {
        if (!arr || arr.length < 2) return;
        const pts = arr.map((q, i) => [ox + (i / (arr.length - 1)) * ww, oy - (q / 1000) * amp]);
        ctx.save();
        ctx.globalAlpha = alpha;
        strokeGlowPoly(ctx, pts, strokeCol, glow ? (h > 140 ? 1.8 : 1.35) : 1.0, glow ? 0.3 : 0);
        ctx.restore();
      };
      for (let k = m - 1; k >= 0; --k) {
        plotFrame(frames[k], bx + 3.6 * sx * k, by - 4.2 * sy * k, col, 0.55, false);
      }
      const kc = m > 1 ? livePos * (m - 1) : 0;
      const activeArr = (lv && typeof lv.v === 'number')
        ? frames[Math.max(0, Math.min(m - 1, Math.round(kc)))]
        : (v.curWave || frames[0]);
      plotFrame(activeArr, bx + 3.6 * sx * kc, by - 4.2 * sy * kc, themePal().highlight, 1.0, true);
      return;
    }

    // --- 3) ADD: additive partials + A/B dashes + morph slider matching drawAddGraph ---
    if (v.kind === 'add') {
      drawPanelBg(ctx, 0, 0, w, h, col);
      const barY = h - 7;
      const liveMorph = (lv && typeof lv.v === 'number') ? Math.max(0, Math.min(1, lv.v / 1000)) : (v.morph || 0);
      drawSliderBar(ctx, 5, barY, w - 10, liveMorph, col, `A ${v.shapeA || ''}`, `B ${v.shapeB || ''}`, fs);
      const panelH = h - 15;
      ctx.font = `700 ${fs}px JetBrains Mono, monospace`;
      ctx.textBaseline = 'top';
      ctx.fillStyle = light;
      ctx.textAlign = 'left';
      ctx.fillText(`PARTIALS ${v.n || 0}`, 6, 4);
      ctx.fillStyle = themePal().highlight;
      ctx.textAlign = 'right';
      ctx.fillText('A', w - 22, 4);
      ctx.fillStyle = col;
      ctx.fillText('B', w - 7, 4);

      const now = (lv && Array.isArray(lv.now) && lv.now.length) ? lv.now : (v.now || []);
      const aArr = v.a || [], bArr = v.b || [];
      const shownN = Math.max(1, now.length);
      const x0 = 5, bw = (w - 10) / shownN;
      const base = panelH - 2, hMax = Math.max(10, panelH - fs - 10);
      const barH = (q) => Math.sqrt(Math.max(0, q / 1000)) * hMax;
      for (let k = 0; k < shownN; ++k) {
        const bx = x0 + k * bw;
        const wv = Math.max(1.2, bw - 1.2);
        const bh = barH(now[k] || 0);
        if (bh > 0.4) {
          ctx.fillStyle = col;
          ctx.fillRect(bx, base - bh, wv, bh);
        }
        const ha = barH(aArr[k] || 0);
        ctx.fillStyle = themePal().highlight;
        ctx.fillRect(bx, base - ha - 1.5, wv, 1.2);
        const hb = barH(bArr[k] || 0);
        ctx.fillStyle = hexAlpha(col, 0.65);
        ctx.fillRect(bx, base - hb - 1.5, wv, 1.2);
      }
      return;
    }

    // --- 4) GRAN: peak-normalized 1.91:1 wave + pos±jitter + chips matching drawGranGraph ---
    if (v.kind === 'gran') {
      drawPanelBg(ctx, 0, 0, w, h, col);
      const botH = fs + 6;
      const panelH = h - botH;
      const wy = fs + 7;
      const wh = Math.max(16, panelH - wy - 10);
      const wx = 5, ww = w - 10;
      const cy = wy + wh / 2, half = wh / 2;

      ctx.font = `700 ${fs}px JetBrains Mono, monospace`;
      ctx.textBaseline = 'top';
      ctx.fillStyle = light;
      ctx.textAlign = 'left';
      const title = v.live ? 'LIVE INPUT' : (v.name ? `${v.name} · ${Number(v.durSec || 0).toFixed(1)} s` : '--');
      ctx.fillText(title, 5, 3);

      const peaks = v.peaks || [];
      if (!v.live && peaks.length > 0) {
        ctx.fillStyle = hexAlpha(col, 0.7);
        const step = ww / peaks.length;
        const bw = Math.max(1, step * 0.68);
        for (let i = 0; i < peaks.length; ++i) {
          const a = (peaks[i] / 1000) * half * 0.95;
          ctx.fillRect(wx + i * step, cy - a, bw, Math.max(1, a * 2));
        }
      } else if (!v.live) {
        ctx.fillStyle = themePal().text3;
        ctx.textAlign = 'center';
        ctx.textBaseline = 'middle';
        ctx.fillText('NO MATERIAL', w / 2, cy);
      }

      const pos = Math.max(0, Math.min(1, (lv && typeof lv.p === 'number') ? lv.p / 1000 : (v.pos ?? 0.5)));
      const jit = Math.max(0, Math.min(1, v.jitter ?? 0.1));
      const xOf = (u) => wx + Math.max(0, Math.min(1, u)) * ww;
      const xa = xOf(pos - jit), xb = xOf(pos + jit), xp = xOf(pos);
      ctx.fillStyle = hexAlpha(col, 0.14);
      ctx.fillRect(xa, wy, Math.max(1, xb - xa), wh);
      ctx.strokeStyle = light;
      ctx.lineWidth = 1;
      ctx.setLineDash([2, 2]);
      ctx.beginPath();
      ctx.moveTo(xa, wy); ctx.lineTo(xa, wy + wh);
      ctx.moveTo(xb, wy); ctx.lineTo(xb, wy + wh);
      ctx.stroke();
      ctx.setLineDash([]);
      // Live glowing white grain dots matching ChannelScreen::drawGranGraph
      const grains = (lv && Array.isArray(lv.g)) ? lv.g : [];
      if (grains.length > 0) {
        ctx.save();
        ctx.shadowColor = themePal().highlight; ctx.shadowBlur = 5;
        ctx.fillStyle = hexAlpha(themePal().text, 0.88);
        for (let i = 0; i < grains.length; ++i) {
          const gx = xOf(grains[i] / 1000);
          const gy = wy + 3 + ((i * 37) % Math.max(1, Math.floor(wh - 8)));
          ctx.beginPath(); ctx.roundRect(gx - 2, gy, 4, 5, 2); ctx.fill();
        }
        ctx.restore();
      }
      ctx.strokeStyle = themePal().highlight;
      ctx.lineWidth = 1.4;
      ctx.beginPath(); ctx.moveTo(xp, wy); ctx.lineTo(xp, wy + wh); ctx.stroke();

      // Bottom SAMPLE / LIVE chips + POS text
      const chipY = panelH + 2;
      const chipH = botH - 4;
      const drawChip = (cx, text, sel) => {
        ctx.font = `700 ${Math.max(7, fs - 0.5)}px JetBrains Mono, monospace`;
        const cw = ctx.measureText(text).width + 7;
        ctx.fillStyle = sel ? themePal().text : 'transparent';
        ctx.strokeStyle = themePal().line2;
        ctx.lineWidth = 1;
        ctx.beginPath(); ctx.roundRect(cx, chipY, cw, chipH, 2);
        if (sel) ctx.fill(); else ctx.stroke();
        ctx.fillStyle = sel ? themePal().vizBg : themePal().text2;
        ctx.textAlign = 'left';
        ctx.textBaseline = 'middle';
        ctx.fillText(text, cx + 3.5, chipY + chipH / 2 + 0.5);
        return cw;
      };
      const cw = drawChip(4, 'SAMPLE', !v.live);
      drawChip(4 + cw + 3, 'LIVE', !!v.live);
      ctx.fillStyle = themePal().text2;
      ctx.textAlign = 'right';
      ctx.textBaseline = 'middle';
      ctx.fillText(grains.length > 0 ? `GRAINS ${grains.length} / 16` : `POS ${pos.toFixed(2)} ± JITTER`, w - 5, chipY + chipH / 2 + 0.5);
      return;
    }

    // --- 5) SAMP: zones + mini keyboard top, peak-normalized wave + S/E/LOOP bottom ---
    if (v.kind === 'samp') {
      const topH = Math.round(h * 0.36);
      const gap = 3;
      const botY = topH + gap;
      const botH = h - botY;

      // Top: Zones + mini keyboard
      drawPanelBg(ctx, 0, 0, w, topH, col);
      const zones = v.zones || [];
      ctx.font = `700 ${Math.max(7, fs - 0.5)}px JetBrains Mono, monospace`;
      ctx.fillStyle = themePal().text2;
      ctx.textAlign = 'left';
      ctx.textBaseline = 'top';
      ctx.fillText(`ZONES ${zones.length}`, 5, 2.5);

      const lo = v.loKey ?? 48, hi = v.hiKey ?? 83;
      let whites = 0;
      for (let n = lo; n <= hi; ++n) if (!((0x54A >> (n % 12)) & 1)) whites++;
      const kbX = 4, kbW = w - 8, kbH = Math.max(8, Math.round(topH * 0.33)), kbY = topH - kbH - 2;
      const kw = kbW / Math.max(1, whites);
      const keyX = (note) => {
        let wi = 0;
        for (let n = lo; n < note; ++n) if (!((0x54A >> (n % 12)) & 1)) wi++;
        return kbX + kw * wi;
      };
      for (let n = lo, wi = 0; n <= hi; ++n) {
        if ((0x54A >> (n % 12)) & 1) continue;
        ctx.fillStyle = themePal().text2;
        ctx.fillRect(kbX + kw * wi, kbY, Math.max(1, kw - 0.8), kbH);
        wi++;
      }
      for (let n = lo; n <= hi; ++n) {
        if (!((0x54A >> (n % 12)) & 1)) continue;
        ctx.fillStyle = themePal().vizBg;
        ctx.fillRect(keyX(n) - kw * 0.3, kbY, Math.max(1, kw * 0.6), kbH * 0.62);
      }
      const zbY = kbY - Math.max(8, Math.round(topH * 0.25)) - 1;
      const zbH = kbY - zbY - 1;
      zones.forEach((z) => {
        const x0 = keyX(Math.max(z.lo, lo));
        const x1 = keyX(Math.min(hi + 1, z.hi + 1));
        ctx.fillStyle = z.sel ? col : hexAlpha(col, 0.28);
        ctx.beginPath(); ctx.roundRect(x0, zbY, Math.max(3, x1 - x0 - 1), zbH, 2); ctx.fill();
        ctx.fillStyle = z.sel ? themePal().highlight : light;
        ctx.font = `700 ${Math.max(6.5, fs - 1)}px JetBrains Mono, monospace`;
        ctx.textAlign = 'left';
        ctx.textBaseline = 'middle';
        ctx.fillText(z.name || '', x0 + 2, zbY + zbH / 2 + 0.5);
      });

      // Bottom: waveform + S/E + LOOP
      drawPanelBg(ctx, 0, botY, w, botH, col);
      ctx.font = `700 ${Math.max(7, fs - 0.5)}px JetBrains Mono, monospace`;
      ctx.fillStyle = light;
      ctx.textAlign = 'left';
      ctx.textBaseline = 'top';
      ctx.fillText((v.name || '--') + (v.loop ? ' · LOOP' : ''), 5, botY + 2.5);

      const wx = 4, wy = botY + fs + 4, ww = w - 8, wh = Math.max(14, botH - (fs + 7));
      const cy = wy + wh / 2, half = wh / 2;
      const xOf = (u) => wx + Math.max(0, Math.min(1, u)) * ww;
      if (v.loop) {
        const a = xOf(v.ls ?? 0), b = xOf(v.le ?? 1);
        ctx.fillStyle = hexAlpha(ACCENT_PERF, 0.14);
        ctx.fillRect(Math.min(a, b), wy, Math.abs(b - a), wh);
        ctx.strokeStyle = ACCENT_PERF;
        ctx.lineWidth = 1;
        ctx.setLineDash([2, 2]);
        ctx.beginPath();
        ctx.moveTo(a, wy); ctx.lineTo(a, wy + wh);
        ctx.moveTo(b, wy); ctx.lineTo(b, wy + wh);
        ctx.stroke();
        ctx.setLineDash([]);
      }
      const peaks = v.peaks || [];
      if (peaks.length > 0) {
        ctx.fillStyle = hexAlpha(col, 0.72);
        const step = ww / peaks.length;
        const bw = Math.max(1, step * 0.68);
        for (let i = 0; i < peaks.length; ++i) {
          const a = (peaks[i] / 1000) * half * 0.95;
          ctx.fillRect(wx + i * step, cy - a, bw, Math.max(1, a * 2));
        }
      } else {
        ctx.fillStyle = themePal().text3;
        ctx.textAlign = 'center';
        ctx.textBaseline = 'middle';
        ctx.fillText('NO MATERIAL', w / 2, cy);
      }
      const xs = xOf(v.start ?? 0), xe = xOf(v.end ?? 1);
      ctx.strokeStyle = themePal().ch[1];
      ctx.lineWidth = 1.2;
      ctx.beginPath(); ctx.moveTo(xs, wy); ctx.lineTo(xs, wy + wh); ctx.stroke();
      ctx.fillStyle = themePal().ch[1];
      ctx.textAlign = 'left'; ctx.textBaseline = 'top';
      ctx.fillText('S', xs + 2, wy + 1);
      ctx.strokeStyle = themePal().text;
      ctx.beginPath(); ctx.moveTo(xe, wy); ctx.lineTo(xe, wy + wh); ctx.stroke();
      ctx.fillStyle = themePal().text;
      ctx.textAlign = 'right';
      ctx.fillText('E', xe - 2, wy + 1);
      // Live glowing white playheads matching drawSampGraph
      const heads = (lv && Array.isArray(lv.h)) ? lv.h : [];
      if (heads.length > 0) {
        ctx.save();
        ctx.shadowColor = themePal().highlight; ctx.shadowBlur = 5;
        ctx.strokeStyle = themePal().highlight;
        ctx.lineWidth = 1.4;
        heads.forEach((hp) => {
          const hx = xOf(hp / 1000);
          ctx.beginPath(); ctx.moveTo(hx, wy); ctx.lineTo(hx, wy + wh); ctx.stroke();
        });
        ctx.restore();
      }
      return;
    }

    // --- 6) TAPE: two rotating reels + HEAD top, tape bar bottom matching drawTapeGraph ---
    if (v.kind === 'tape') {
      const topH = Math.round(h * 0.63);
      const gap = 3;
      const botY = topH + gap;
      const botH = h - botY;

      drawPanelBg(ctx, 0, 0, w, topH, col);
      const title = v.groupName
        ? `TAPE SET ${(v.group || 0) + 1} · ${v.groupName} · ${v.count || 0}`
        : `TAPE SET ${(v.group || 0) + 1} · ${v.count || 0}`;
      ctx.font = `700 ${Math.max(7, fs - 0.5)}px JetBrains Mono, monospace`;
      ctx.fillStyle = light;
      ctx.textAlign = 'left';
      ctx.textBaseline = 'top';
      ctx.fillText(title, 5, 3);

      const ly = topH * 0.55;
      const rL = topH * 0.31, rR = topH * 0.25;
      const drawReel = (cx, cy, rad, angleDeg) => {
        ctx.save();
        ctx.fillStyle = hexAlpha(col, 0.14);
        ctx.beginPath(); ctx.arc(cx, cy, rad * 0.72, 0, Math.PI * 2); ctx.fill();
        ctx.strokeStyle = col;
        ctx.lineWidth = 1.6;
        ctx.shadowColor = col; ctx.shadowBlur = 5;
        ctx.beginPath(); ctx.arc(cx, cy, rad, 0, Math.PI * 2); ctx.stroke();
        ctx.shadowBlur = 0;
        ctx.strokeStyle = light;
        ctx.lineWidth = 1.5;
        for (let k = 0; k < 3; ++k) {
          const radA = ((angleDeg + k * 120) * Math.PI) / 180;
          ctx.beginPath();
          ctx.moveTo(cx, cy);
          ctx.lineTo(cx + rad * 0.62 * Math.sin(radA), cy - rad * 0.62 * Math.cos(radA));
          ctx.stroke();
        }
        ctx.fillStyle = light;
        ctx.beginPath(); ctx.arc(cx, cy, Math.max(2.5, rad * 0.18), 0, Math.PI * 2); ctx.fill();
        ctx.restore();
      };
      const ang = P.reelAngles[chIdx] || 0;
      drawReel(w * 0.24, ly, rL, ang);
      drawReel(w * 0.76, ly, rR, ang * 1.25 + 15);
      // Tape line + HEAD block
      const tapeY = topH - 7;
      ctx.strokeStyle = '#8A5A3A';
      ctx.lineWidth = 1.4;
      ctx.beginPath(); ctx.moveTo(w * 0.24, tapeY); ctx.lineTo(w * 0.76, tapeY); ctx.stroke();
      const headW = Math.max(20, w * 0.13);
      ctx.fillStyle = themePal().surface2;
      ctx.strokeStyle = themePal().line2;
      ctx.lineWidth = 1;
      ctx.beginPath(); ctx.roundRect(w / 2 - headW / 2, tapeY - 4, headW, 7, 1.5); ctx.fill(); ctx.stroke();
      ctx.fillStyle = themePal().text2;
      ctx.font = `700 ${Math.max(6.5, fs - 1.5)}px JetBrains Mono, monospace`;
      ctx.textAlign = 'center';
      ctx.textBaseline = 'bottom';
      ctx.fillText('HEAD', w / 2, tapeY - 5);

      // Bottom tape strip with Keys held count & per-held-key heads matching drawTapeGraph
      ctx.fillStyle = themePal().vizBg;
      ctx.strokeStyle = themePal().line2;
      ctx.fillRect(0, botY, w, botH);
      ctx.strokeRect(0.5, botY + 0.5, w - 1, botH - 1);
      const tapeHeads = (lv && Array.isArray(lv.h)) ? lv.h : [];
      const len = Number(v.lenSec || 8).toFixed(1);
      ctx.font = `700 ${Math.max(7, fs - 0.5)}px JetBrains Mono, monospace`;
      ctx.fillStyle = themePal().text2;
      ctx.textAlign = 'left';
      ctx.textBaseline = 'top';
      ctx.fillText(`TAPE ${len} s · Keys held ${tapeHeads.length}`, 5, botY + 3);
      const trX = 5, trW = w - 10, trY = botY + Math.round(botH * 0.44);
      ctx.fillStyle = themePal().line2;
      ctx.beginPath(); ctx.roundRect(trX, trY, trW, 4, 2); ctx.fill();
      tapeHeads.forEach(([hp, noteLbl]) => {
        const u = Math.max(0, Math.min(1, hp / 1000));
        const hx = trX + u * trW;
        ctx.fillStyle = hexAlpha(col, 0.45);
        ctx.beginPath(); ctx.roundRect(trX, trY, Math.max(2, hx - trX), 4, 2); ctx.fill();
        ctx.fillStyle = themePal().highlight;
        ctx.fillRect(hx - 1, trY - 1, 2, 6);
        if (noteLbl) {
          ctx.fillStyle = light;
          ctx.font = `700 ${Math.max(6.5, fs - 1)}px JetBrains Mono, monospace`;
          ctx.textAlign = 'center';
          ctx.textBaseline = 'top';
          ctx.fillText(noteLbl, Math.max(trX + 10, Math.min(trX + trW - 10, hx)), trY + 5);
        }
      });
      ctx.fillStyle = themePal().text3;
      ctx.font = `700 ${Math.max(7, fs - 0.5)}px JetBrains Mono, monospace`;
      ctx.textAlign = 'left';
      ctx.textBaseline = 'bottom';
      ctx.fillText('0 s', 5, botY + botH - 2);
      ctx.textAlign = 'right';
      ctx.fillText(`${Math.round(v.lenSec || 8)} s`, w - 5, botY + botH - 2);
      return;
    }

    // --- 7) IMG: developed ImageGrid PNG + octave lines + LOOP + live scanline ---
    if (v.kind === 'img') {
      ctx.fillStyle = themePal().vizBg;
      ctx.fillRect(0, 0, w, h);
      const liveScan = (lv && typeof lv.p === 'number') ? lv.p / 1000 : -1;
      drawDevelopedImageInBox(ctx, { x: 2, y: 2, w: w - 4, h: h - 4 }, v, col, true, liveScan);
      return;
    }

    // --- 8) VOICE: language-matched syllable chips + side-by-side vowel plane & smooth Bezier mouth ---
    if (v.kind === 'voice') {
      const lyrH = Math.round(h * 0.31);
      const gap = 3;
      drawPanelBg(ctx, 0, 0, w, lyrH, col);
      ctx.font = `700 ${Math.max(7, fs - 0.5)}px JetBrains Mono, monospace`;
      ctx.fillStyle = themePal().text3;
      ctx.textAlign = 'left';
      ctx.textBaseline = 'top';
      ctx.fillText(`LYRICS ${v.count || 0} · ${v.end ? 'STOP' : 'LOOP'}`, 4, 2);
      if (v.text) {
        ctx.textAlign = 'right';
        ctx.fillStyle = themePal().text3;
        const maxR = Math.max(8, Math.floor(w / 11));
        const rt = v.text.length > maxR ? v.text.slice(0, maxR - 1) + '…' : v.text;
        ctx.fillText(rt, w - 4, 2);
      }
      // Language-matched syllable chips (hiragana in Japanese, romaji in other languages)
      const ja = isJa();
      const syls = (ja && Array.isArray(v.kana) && v.kana.length) ? v.kana : (v.romaji || []);
      const curSyl = (lv && typeof lv.syl === 'number') ? lv.syl : -1;
      const chipY = fs + 4, chipH = Math.max(10, lyrH - chipY - 3);
      ctx.save();
      ctx.beginPath(); ctx.rect(3, chipY - 1, w - 6, chipH + 2); ctx.clip();
      ctx.font = `700 ${Math.max(7.5, chipH * 0.62)}px 'Noto Sans JP', JetBrains Mono, sans-serif`;
      const xs = [], ws = [];
      let totalX = 0;
      for (let i = 0; i < syls.length; ++i) {
        const cw = ctx.measureText(syls[i]).width + 6;
        xs.push(totalX); ws.push(cw);
        totalX += cw + 2.5;
      }
      let scroll = 0;
      if (curSyl >= 0 && curSyl < syls.length) {
        scroll = Math.max(0, xs[curSyl] + ws[curSyl] - (w - 8));
      }
      for (let i = 0; i < syls.length; ++i) {
        const x = 4 + xs[i] - scroll, cw = ws[i];
        if (x + cw < 3 || x > w - 3) continue;
        if (i === curSyl) {
          ctx.save();
          ctx.shadowColor = col; ctx.shadowBlur = 6;
          ctx.fillStyle = col;
          ctx.beginPath(); ctx.roundRect(x, chipY, cw, chipH, 2.5); ctx.fill();
          ctx.restore();
          ctx.fillStyle = themePal().vizBg;
        } else if (curSyl >= 0 && i < curSyl) {
          ctx.fillStyle = themePal().text3;
        } else {
          ctx.strokeStyle = hexAlpha(col, 0.45);
          ctx.lineWidth = 1;
          ctx.beginPath(); ctx.roundRect(x, chipY, cw, chipH, 2.5); ctx.stroke();
          ctx.fillStyle = light;
        }
        ctx.textAlign = 'left';
        ctx.textBaseline = 'middle';
        ctx.fillText(syls[i], x + 3, chipY + chipH / 2 + 0.5);
      }
      ctx.restore();

      // Bottom area: side-by-side (left: vowel plane, right: smooth Bezier side-profile mouth)
      const vy = lyrH + gap, vh = h - vy;
      const halfW = Math.floor((w - gap) / 2);
      const rawMouth = (lv && lv.mouth) ? lv.mouth : v.mouth;
      const anim = P.mouthAnim[chIdx];
      const mouth = (anim && anim.cur) ? buildVoiceMouthFromPose(anim.cur, anim.dotX, anim.dotY) : rawMouth;

      // Left box: Vowel plane (a i u e o + smoothed TRIM-adjusted white dot + 4-lang axis label)
      const bx = 0, by = vy, bw = halfW, bh = vh;
      drawPanelBg(ctx, bx, by, bw, bh, col);
      ctx.strokeStyle = hexAlpha(col, 0.35);
      ctx.strokeRect(bx + 0.5, by + 0.5, bw - 1, bh - 1);

      const f1 = [800, 300, 330, 500, 500];
      const f2 = [1200, 2300, 1400, 1900, 850];
      const vLbl = ja ? ['あ', 'い', 'う', 'え', 'お'] : ['a', 'i', 'u', 'e', 'o'];
      const padX = Math.max(7, bw * 0.09);
      const padT = Math.max(7, bh * 0.11);
      const padB = Math.max(12, fs + 5);
      const px = (x2) => bx + padX + ((2500 - x2) / 1750) * (bw - padX * 2);
      const py = (y1) => by + padT + ((y1 - 250) / 600) * (bh - padT - padB);

      ctx.strokeStyle = hexAlpha(col, 0.45);
      ctx.lineWidth = 1;
      ctx.setLineDash([2.5, 2.5]);
      ctx.beginPath();
      for (let i = 0; i < 5; ++i) {
        const x = px(f2[i]), y = py(f1[i]);
        if (i === 0) ctx.moveTo(x, y); else ctx.lineTo(x, y);
      }
      ctx.stroke();
      ctx.setLineDash([]);

      ctx.font = `700 ${Math.max(7.5, fs - 0.5)}px 'Noto Sans JP', JetBrains Mono, sans-serif`;
      for (let i = 0; i < 5; ++i) {
        const x = px(f2[i]), y = py(f1[i]);
        ctx.fillStyle = col;
        ctx.fillRect(x - 1.5, y - 1.5, 3, 3);
        ctx.fillStyle = themePal().text2;
        ctx.textAlign = 'left';
        ctx.textBaseline = 'middle';
        ctx.fillText(vLbl[i], x + 3, y);
      }
      ctx.fillStyle = themePal().text3;
      let axFs = Math.max(6.2, Math.min(9.5, fs - 1.2));
      ctx.font = `700 ${axFs}px 'Noto Sans JP', JetBrains Mono, sans-serif`;
      const axTxt = bw >= 120 ? `${tr('ch.voice_axis_tongue')} · ${tr('ch.voice_axis_open')}` : tr('ch.voice_axis_short');
      while (axFs > 5.5 && ctx.measureText(axTxt).width > bw - 6) {
        axFs -= 0.5;
        ctx.font = `700 ${axFs}px 'Noto Sans JP', JetBrains Mono, sans-serif`;
      }
      ctx.textAlign = 'left';
      ctx.textBaseline = 'bottom';
      ctx.fillText(axTxt, bx + 3, by + bh - 2);

      // Glowing white dot reflecting VOWEL + OPEN TRIM + TONGUE TRIM (hidden during syllabic ん)
      const nasW = mouth && Array.isArray(mouth.pose) ? (mouth.pose[4] / 1000) : (mouth && mouth.nas ? 1 : 0);
      if (nasW <= 0.5) {
        let vx, vyPt;
        if (mouth && typeof mouth.dx === 'number' && typeof mouth.dy === 'number') {
          vx = bx + padX + (mouth.dx / 1000) * (bw - padX * 2);
          vyPt = by + padT + (mouth.dy / 1000) * (bh - padT - padB);
        } else {
          const vw = Math.max(0, Math.min(4, v.vowel ?? 0));
          const a = Math.min(3, Math.floor(vw)), f = vw - a;
          vx = px(f2[a] + (f2[a + 1] - f2[a]) * f);
          vyPt = py(f1[a] + (f1[a + 1] - f1[a]) * f);
        }
        ctx.save();
        ctx.shadowColor = themePal().highlight; ctx.shadowBlur = 7;
        ctx.fillStyle = themePal().highlight;
        ctx.beginPath(); ctx.arc(vx, vyPt, Math.max(2.6, Math.min(4, bh * 0.045)), 0, Math.PI * 2); ctx.fill();
        ctx.restore();
      }

      // Right box: Smooth Bezier human side-profile mouth cross-section (1:1 aspect ratio, zero distortion!)
      const mx0 = halfW + gap, my0 = vy, mw = w - mx0, mh = vh;
      drawPanelBg(ctx, mx0, my0, mw, mh, col);
      ctx.strokeStyle = hexAlpha(col, 0.35);
      ctx.strokeRect(mx0 + 0.5, my0 + 0.5, mw - 1, mh - 1);

      if (mouth) {
        const inX = mx0 + 1, inY = my0 + 1, inW = Math.max(4, mw - 2), inH = Math.max(4, mh - 2);
        const wideCrop = (inW / inH) > 1.85;
        const vX0 = wideCrop ? 0.12 : 0.05;
        const vX1 = wideCrop ? 0.88 : 0.90;
        const vY0 = wideCrop ? 0.235 : 0.025;
        const vY1 = wideCrop ? 0.885 : 0.985;
        const pad = wideCrop ? 0 : Math.max(3, Math.min(inW, inH) * 0.04);
        const scale = Math.min((inW - pad * 2) / (vX1 - vX0), (inH - pad * 2) / (vY1 - vY0));
        const cxBox = inX + inW * 0.5;
        const cyBox = inY + inH * 0.5;
        const vCx = (vX0 + vX1) * 0.5;
        const vCy = (vY0 + vY1) * 0.5;
        const mapMx = (q) => cxBox + (q / 1000 - vCx) * scale;
        const mapMy = (q) => cyBox + (q / 1000 - vCy) * scale;

        ctx.save();
        ctx.beginPath();
        ctx.rect(inX, inY, inW, inH);
        ctx.clip();

        const strokePts = (pts, stroke, lw, glow) => {
          if (!Array.isArray(pts) || pts.length < 2) return;
          ctx.save();
          if (glow) { ctx.shadowColor = stroke; ctx.shadowBlur = glow; }
          ctx.strokeStyle = stroke;
          ctx.lineWidth = lw;
          ctx.lineCap = 'round';
          ctx.lineJoin = 'round';
          ctx.beginPath();
          pts.forEach((pt, idx) => {
            const x = mapMx(pt[0]), y = mapMy(pt[1]);
            if (idx === 0) ctx.moveTo(x, y); else ctx.lineTo(x, y);
          });
          ctx.stroke();
          ctx.restore();
        };

        // Nasal cavity passage (fades in smoothly by nasW during syllabic ん / m / n)
        strokePts(mouth.np, nasW > 0.08 ? hexAlpha(col, 0.25 + 0.75 * nasW) : hexAlpha(col, 0.22),
          1.0 + nasW * Math.max(1.2, scale * 0.017), nasW > 0.3 ? 7 * nasW : 0);
        if (nasW > 0.35) {
          ctx.save();
          ctx.globalAlpha = Math.min(1, (nasW - 0.35) / 0.45);
          ctx.shadowColor = col; ctx.shadowBlur = 7;
          ctx.fillStyle = col;
          ctx.beginPath(); ctx.arc(mapMx(450), mapMy(275), Math.max(2.2, scale * 0.028), 0, Math.PI * 2); ctx.fill();
          ctx.fillStyle = light;
          ctx.beginPath(); ctx.arc(mapMx(610), mapMy(275), Math.max(1.7, scale * 0.022), 0, Math.PI * 2); ctx.fill();
          ctx.restore();
          ctx.fillStyle = col;
          ctx.font = `700 ${Math.max(8, fs)}px 'Noto Sans JP', JetBrains Mono, sans-serif`;
          ctx.textAlign = 'right'; ctx.textBaseline = 'top';
          ctx.fillText(ja ? 'ん' : 'N', mx0 + mw - 4, my0 + 3);
        }

        // Tongue mass: closed polygon strictly between tongue dorsal curve and inner oral floor (ZERO bleed outside jaw!)
        if (Array.isArray(mouth.tng) && mouth.tng.length >= 2) {
          const flr = Array.isArray(mouth.flr) && mouth.flr.length >= 2 ? mouth.flr : null;
          ctx.save();
          ctx.fillStyle = hexAlpha(col, 0.42);
          ctx.beginPath();
          mouth.tng.forEach((pt, idx) => {
            const x = mapMx(pt[0]), y = mapMy(pt[1]);
            if (idx === 0) ctx.moveTo(x, y); else ctx.lineTo(x, y);
          });
          if (flr) {
            for (let i = flr.length - 1; i >= 0; --i) {
              ctx.lineTo(mapMx(flr[i][0]), mapMy(flr[i][1]));
            }
          }
          ctx.closePath();
          ctx.fill();
          ctx.restore();
          strokePts(mouth.tng, col, Math.max(1.9, scale * 0.026), 5);
        }

        // Internal oral roof (hard palate -> soft palate/velum -> rear pharynx wall)
        strokePts(mouth.roof, light, Math.max(1.3, scale * 0.018), 0);

        // Smooth exterior human side-profile silhouette (strictly 1:1 uniform scale!)
        const faceStroke = themePal().text;
        const faceLw = Math.max(1.65, scale * 0.024);
        strokePts(mouth.nose, faceStroke, faceLw, 0);
        strokePts(mouth.jawP, faceStroke, faceLw, 0);

        // Small white upper-teeth landmark strictly behind upper lip inside the mouth
        if (typeof mouth.tx === 'number') {
          const tx = mapMx(mouth.tx);
          const ty0 = mapMy(mouth.ty0 ?? 390);
          const ty1 = mapMy(mouth.ty1 ?? 460);
          const tw = Math.max(2.2, scale * 0.032);
          ctx.fillStyle = themePal().highlight;
          ctx.beginPath();
          ctx.roundRect(tx - tw * 0.5, ty0, tw, Math.max(3, ty1 - ty0), 1);
          ctx.fill();
        }

        // Closed-lip contact glow strictly along the sealed lips during syllabic ん / bilabial m
        const poseOpen = Array.isArray(mouth.pose) ? mouth.pose[0] : 0;
        if (nasW > 0.45 && poseOpen < 60) {
          const seamY = ((mouth.uly ?? 455) + (mouth.lly ?? 468)) * 0.5;
          ctx.save();
          ctx.shadowColor = col; ctx.shadowBlur = 5;
          ctx.strokeStyle = col;
          ctx.lineWidth = Math.max(1.7, scale * 0.024);
          ctx.beginPath();
          ctx.moveTo(mapMx(mouth.lx), mapMy(seamY));
          ctx.lineTo(mapMx(mouth.lx + 58), mapMy(seamY));
          ctx.stroke();
          ctx.restore();
        }
        ctx.restore();
      }
      return;
    }

    // --- 9) VECTOR: exact 130:110 panel with 4 corner cards + waves + path + XY ---
    if (v.kind === 'vector') {
      const fr = fitRect(w, h, 130 / 110);
      const sx = fr.w / 130, sy = fr.h / 110;
      const ox = fr.x, oy = fr.y;
      drawPanelBg(ctx, ox, oy, fr.w, fr.h, col);
      ctx.strokeStyle = hexAlpha(col, 0.35);
      ctx.strokeRect(ox + 0.5, oy + 0.5, fr.w - 1, fr.h - 1);

      // Field grid (24..106 x 15..79 in 130x110 coords)
      const fX = ox + 24 * sx, fY = oy + 15 * sy, fW = 82 * sx, fH = 64 * sy;
      for (let k = 0; k <= 4; ++k) {
        ctx.strokeStyle = hexAlpha(col, k === 0 || k === 4 ? 0.55 : 0.22);
        ctx.lineWidth = 0.8;
        ctx.beginPath();
        ctx.moveTo(fX + (fW * k) / 4, fY); ctx.lineTo(fX + (fW * k) / 4, fY + fH);
        ctx.moveTo(fX, fY + (fH * k) / 4); ctx.lineTo(fX + fW, fY + (fH * k) / 4);
        ctx.stroke();
      }
      const mapX = (val) => fX + ((val + 1) * 0.5) * fW;
      const mapY = (val) => fY + ((1 - val) * 0.5) * fH;

      const x = Math.max(-1, Math.min(1, (lv && typeof lv.x === 'number') ? lv.x / 1000 : (v.x ?? 0)));
      const y = Math.max(-1, Math.min(1, (lv && typeof lv.y === 'number') ? lv.y / 1000 : (v.y ?? 0)));
      const u = (x + 1) * 0.5, vv = (y + 1) * 0.5;
      const shares = [(1 - u) * vv, u * vv, (1 - u) * (1 - vv), u * (1 - vv)];
      const corners = v.corners || [];
      const cfs = Math.max(6.5, 6.2 * sy);
      for (let k = 0; k < 4; ++k) {
        const bx = k % 2 === 0 ? ox + 2 * sx : ox + (130 - 33) * sx;
        const by = k < 2 ? oy + 2 * sy : oy + (110 - 40) * sy;
        const bw = 31 * sx, bh = 28 * sy;
        const sh = shares[k];
        ctx.fillStyle = themePal().vizBg;
        ctx.beginPath(); ctx.roundRect(bx, by, bw, bh, 3); ctx.fill();
        ctx.fillStyle = hexAlpha(col, 0.06 + 0.30 * sh);
        ctx.fill();
        ctx.strokeStyle = hexAlpha(col, 0.45);
        ctx.lineWidth = 0.9;
        ctx.stroke();

        ctx.font = `700 ${cfs}px JetBrains Mono, monospace`;
        ctx.textBaseline = 'top';
        ctx.fillStyle = themePal().text;
        ctx.textAlign = 'left';
        ctx.fillText(String.fromCharCode(65 + k), bx + 2.5 * sx, by + 2 * sy);
        ctx.fillStyle = sh > 0.25 ? themePal().text : themePal().text3;
        ctx.textAlign = 'right';
        ctx.fillText(`${Math.round(sh * 100)}%`, bx + bw - 2.5 * sx, by + 2 * sy);

        const cw = corners[k] && corners[k].wave;
        if (cw && cw.length >= 2) {
          const cy = by + 14.5 * sy, half = 3.8 * sy;
          ctx.save();
          ctx.globalAlpha = 0.35 + 0.65 * Math.min(1, sh * 2);
          ctx.strokeStyle = light;
          ctx.lineWidth = 1;
          ctx.beginPath();
          cw.forEach((q, i) => {
            const px = bx + 3 * sx + (i / (cw.length - 1)) * (bw - 6 * sx);
            const py = cy - (q / 1000) * half;
            if (i === 0) ctx.moveTo(px, py); else ctx.lineTo(px, py);
          });
          ctx.stroke();
          ctx.restore();
        }
        ctx.fillStyle = themePal().text2;
        ctx.textAlign = 'left';
        ctx.textBaseline = 'bottom';
        ctx.fillText((corners[k] && corners[k].name) || '', bx + 2.5 * sx, by + bh - 1.5 * sy);
      }

      // Dashed numbered path when enabled
      if (v.pathOn && Array.isArray(v.path) && v.path.length >= 2) {
        const pts = v.path;
        ctx.strokeStyle = ACCENT_PERF;
        ctx.lineWidth = 1;
        ctx.setLineDash([3, 2]);
        ctx.beginPath();
        const segs = v.pathLoop ? pts.length : pts.length - 1;
        for (let i = 0; i < segs; ++i) {
          const a = pts[i], b = pts[(i + 1) % pts.length];
          ctx.moveTo(mapX(a[0]), mapY(a[1]));
          ctx.lineTo(mapX(b[0]), mapY(b[1]));
        }
        ctx.stroke();
        ctx.setLineDash([]);
        pts.forEach((pt, idx) => {
          const px = mapX(pt[0]), py = mapY(pt[1]);
          const draggingThis = P.vecDrag && P.vecDrag.ch === chIdx && P.vecDrag.pt === idx;
          if (draggingThis) {
            ctx.save();
            ctx.shadowColor = themePal().highlight; ctx.shadowBlur = 10;
            ctx.fillStyle = ACCENT_PERF;
            ctx.strokeStyle = themePal().highlight;
            ctx.lineWidth = 1.6;
            ctx.beginPath(); ctx.arc(px, py, 5.4 * sy, 0, Math.PI * 2); ctx.fill(); ctx.stroke();
            ctx.restore();
            ctx.fillStyle = themePal().vizBg;
          } else {
            ctx.fillStyle = themePal().vizBg;
            ctx.strokeStyle = ACCENT_PERF;
            ctx.lineWidth = 1.1;
            ctx.beginPath(); ctx.arc(px, py, 4.4 * sy, 0, Math.PI * 2); ctx.fill(); ctx.stroke();
            ctx.fillStyle = ACCENT_PERF;
          }
          ctx.font = `700 ${Math.max(6, 5.8 * sy)}px JetBrains Mono, monospace`;
          ctx.textAlign = 'center'; ctx.textBaseline = 'middle';
          ctx.fillText(String(idx + 1), px, py + 0.5);
        });
      }

      // Glowing XY dot
      const dotX = mapX(x), dotY = mapY(y);
      ctx.save();
      ctx.shadowColor = themePal().highlight; ctx.shadowBlur = 8;
      ctx.fillStyle = themePal().highlight;
      ctx.beginPath(); ctx.arc(dotX, dotY, Math.max(2.6, 2.6 * sy), 0, Math.PI * 2); ctx.fill();
      ctx.restore();

      ctx.fillStyle = themePal().text2;
      ctx.font = `700 ${cfs}px JetBrains Mono, monospace`;
      ctx.textAlign = 'left';
      ctx.textBaseline = 'bottom';
      ctx.fillText(`X ${x >= 0 ? '+' : ''}${x.toFixed(2)}  Y ${y >= 0 ? '+' : ''}${y.toFixed(2)}`, ox + 5 * sx, oy + fr.h - 2 * sy);
      return;
    }

    // --- 10) WEST: exact 130:110 panel matching drawWest (curve + raw/folded + MOD + LPG + meter) ---
    if (v.kind === 'west') {
      const fr = fitRect(w, h, 130 / 110);
      const sx = fr.w / 130, sy = fr.h / 110;
      const ox = fr.x, oy = fr.y;
      drawPanelBg(ctx, ox, oy, fr.w, fr.h, col);
      ctx.strokeStyle = hexAlpha(col, 0.35);
      ctx.strokeRect(ox + 0.5, oy + 0.5, fr.w - 1, fr.h - 1);

      const wfs = Math.max(6.5, 6.2 * sy);
      ctx.font = `700 ${wfs}px JetBrains Mono, monospace`;
      ctx.fillStyle = light;
      ctx.textAlign = 'left';
      ctx.textBaseline = 'top';
      const symStr = (v.sym >= 0 ? '+' : '') + Number(v.sym || 0).toFixed(2);
      ctx.fillText(`FOLD ${Number(v.fold || 0).toFixed(2)} · SYM ${symStr} · ST ${v.stages || 1}`, ox + 4 * sx, oy + 2.5 * sy);

      const drawBox = (rx, ry, rw, rh) => {
        ctx.fillStyle = hexAlpha(themePal().vizBg, 0.65);
        ctx.strokeStyle = hexAlpha(col, 0.38);
        ctx.lineWidth = 0.9;
        ctx.beginPath(); ctx.roundRect(rx, ry, rw, rh, 3); ctx.fill(); ctx.stroke();
      };

      // Transfer curve box (4..54, 14..64)
      const cX = ox + 4 * sx, cY = oy + 14 * sy, cW = 50 * sx, cH = 50 * sy;
      drawBox(cX, cY, cW, cH);
      ctx.strokeStyle = hexAlpha(col, 0.28);
      ctx.beginPath();
      ctx.moveTo(cX + 1, cY + cH / 2); ctx.lineTo(cX + cW - 1, cY + cH / 2);
      ctx.moveTo(cX + cW / 2, cY + 1); ctx.lineTo(cX + cW / 2, cY + cH - 1);
      ctx.stroke();
      if (v.curve && v.curve.length >= 2) {
        const pts = v.curve.map((q, i) => [
          cX + 2 + (i / (v.curve.length - 1)) * (cW - 4),
          cY + cH / 2 - (q / 1000) * (cH * 0.44),
        ]);
        strokeGlowPoly(ctx, pts, col, 1.3, 0);
      }

      // One-cycle wave box (58..126, 14..64): raw grey + folded glowing white
      const wX = ox + 58 * sx, wY = oy + 14 * sy, wW = 68 * sx, wH = 50 * sy;
      drawBox(wX, wY, wW, wH);
      if (v.raw && v.raw.length >= 2) {
        const pts = v.raw.map((q, i) => [
          wX + 2 + (i / (v.raw.length - 1)) * (wW - 4),
          wY + wH / 2 - (q / 1000) * (wH * 0.42),
        ]);
        strokeGlowPoly(ctx, pts, hexAlpha(themePal().text2, 0.7), 1.0, 0);
      }
      if (v.folded && v.folded.length >= 2) {
        const pts = v.folded.map((q, i) => [
          wX + 2 + (i / (v.folded.length - 1)) * (wW - 4),
          wY + wH / 2 - (q / 1000) * (wH * 0.42),
        ]);
        strokeGlowPoly(ctx, pts, themePal().highlight, 1.35, 0.22);
      }

      // Captions under curve & wave
      ctx.fillStyle = themePal().text3;
      ctx.font = `700 ${Math.max(6, 5.6 * sy)}px JetBrains Mono, monospace`;
      ctx.textAlign = 'left'; ctx.textBaseline = 'top';
      ctx.fillText('IN→OUT', cX + 1, cY + cH + 2 * sy);
      ctx.fillText('RAW / FOLD', wX + 1, wY + wH + 2 * sy);

      // MOD OSC (4..42, 88..102)
      const mX = ox + 4 * sx, mY = oy + 88 * sy, mW = 38 * sx, mH = 14 * sy;
      ctx.fillStyle = themePal().text2;
      ctx.fillText(v.modLabel || 'MOD', mX, mY - 8.5 * sy);
      if (v.mod && v.mod.length >= 2) {
        const pts = v.mod.map((q, i) => [
          mX + (i / (v.mod.length - 1)) * mW,
          mY + mH / 2 - (q / 1000) * (mH * 0.44),
        ]);
        ctx.save();
        ctx.globalAlpha = v.modOn ? 1.0 : 0.35;
        strokeGlowPoly(ctx, pts, ACCENT_PERF, 1.15, 0);
        ctx.restore();
      }
      ctx.fillStyle = v.modOn ? ACCENT_PERF : themePal().text3;
      ctx.textBaseline = 'middle';
      ctx.fillText(v.modDir || 'FM→', mX + mW + 2 * sx, mY + mH / 2);

      // LPG Gate decay curve (61..105, 85..105)
      const gX = ox + 61 * sx, gY = oy + 85 * sy, gW = 44 * sx, gH = 20 * sy;
      ctx.fillStyle = themePal().text2;
      ctx.textBaseline = 'bottom';
      ctx.fillText(v.lpgLabel || 'LPG', gX, gY - 2 * sy);
      if (v.gate && v.gate.length >= 2) {
        const pts = v.gate.map((q, i) => [
          gX + (i / (v.gate.length - 1)) * gW,
          gY + gH - 1 - (q / 1000) * (gH - 3),
        ]);
        ctx.fillStyle = hexAlpha(col, 0.22);
        ctx.beginPath();
        ctx.moveTo(gX, gY + gH - 1);
        pts.forEach(([px, py]) => ctx.lineTo(px, py));
        ctx.lineTo(gX + gW, gY + gH - 1);
        ctx.closePath();
        ctx.fill();
        strokeGlowPoly(ctx, pts, col, 1.2, 0);
      }
      ctx.strokeStyle = hexAlpha(col, 0.45);
      ctx.beginPath(); ctx.moveTo(gX, gY + gH - 1); ctx.lineTo(gX + gW, gY + gH - 1); ctx.stroke();
      if (lv && typeof lv.t === 'number' && (v.strike || 0) > 0) {
        const lx = gX + Math.max(0, Math.min(1, lv.t / 1000)) * gW;
        ctx.strokeStyle = themePal().highlight;
        ctx.lineWidth = 1.2;
        ctx.beginPath(); ctx.moveTo(lx, gY + 1); ctx.lineTo(lx, gY + gH - 1); ctx.stroke();
      }

      // OPEN vertical meter (111..124, 76..100)
      const mtX = ox + 111 * sx, mtY = oy + 76 * sy, mtW = 13 * sx, mtH = 24 * sy;
      drawBox(mtX, mtY, mtW, mtH);
      const isLiveGate = lv && typeof lv.v === 'number';
      const openVal = isLiveGate ? (lv.v / 1000) : (v.open ?? 0);
      const fillH = Math.max(0, Math.min(1, openVal)) * (mtH - 2);
      if (fillH > 0.5) {
        ctx.fillStyle = hexAlpha(col, isLiveGate ? 0.95 : 0.6);
        ctx.fillRect(mtX + 1, mtY + mtH - 1 - fillH, mtW - 2, fillH);
      }
      ctx.fillStyle = themePal().text3;
      ctx.textAlign = 'center';
      ctx.textBaseline = 'top';
      ctx.fillText('OPEN', mtX + mtW / 2, mtY + mtH + 2 * sy);
      return;
    }

    // --- 11) MODAL: exact 130:110 panel matching drawModal (chips + log bars + POSITION) ---
    if (v.kind === 'modal') {
      const fr = fitRect(w, h, 130 / 110);
      const sx = fr.w / 130, sy = fr.h / 110;
      const ox = fr.x, oy = fr.y;
      drawPanelBg(ctx, ox, oy, fr.w, fr.h, col);
      ctx.strokeStyle = hexAlpha(col, 0.35);
      ctx.strokeRect(ox + 0.5, oy + 0.5, fr.w - 1, fr.h - 1);

      // The names are the parameter's own (the schema); a chip not known here is its first three letters.
      const mats = modeEnumNames(chIdx, 'material');
      const short = { PLATE: 'PLT', GLASS: 'GLS', DRUM: 'DRM', PIANO: 'PNO' };
      const chips = mats.map((n) => short[n] || n.slice(0, 3));
      const excs = modeEnumNames(chIdx, 'exciter');
      const mat = Math.max(0, Math.min(mats.length - 1, v.material || 0));
      const exc = Math.max(0, Math.min(excs.length - 1, v.exciter || 0));
      const mfs = Math.max(6.5, 6.2 * sy);
      ctx.font = `700 ${mfs}px JetBrains Mono, monospace`;
      ctx.fillStyle = light;
      ctx.textAlign = 'left';
      ctx.textBaseline = 'top';
      ctx.fillText(`${mats[mat]} · ${excs[exc]} · ${v.modes || 16} MODES`, ox + 4 * sx, oy + 2.5 * sy);

      // The material chips
      const chipW = (fr.w - 8 * sx) / mats.length;
      const chipY = oy + 13 * sy, chipH = 9.5 * sy;
      ctx.font = `700 ${Math.max(5.5, 5.4 * sy)}px JetBrains Mono, monospace`;
      for (let i = 0; i < mats.length; ++i) {
        const cx = ox + 4 * sx + i * chipW;
        ctx.fillStyle = i === mat ? col : 'transparent';
        ctx.strokeStyle = hexAlpha(col, 0.45);
        ctx.lineWidth = 0.8;
        ctx.beginPath(); ctx.roundRect(cx + 0.6, chipY, chipW - 1.2, chipH, 2);
        if (i === mat) ctx.fill(); else ctx.stroke();
        ctx.fillStyle = i === mat ? themePal().vizBg : themePal().text2;
        ctx.textAlign = 'center';
        ctx.textBaseline = 'middle';
        ctx.fillText(chips[i], cx + chipW / 2, chipY + chipH / 2 + 0.5);
      }

      // Log-frequency resonance bars (6..124, 26..76)
      const bX = ox + 6 * sx, bY = oy + 26 * sy, bW = 118 * sx, bH = 50 * sy;
      const base = bY + bH - 1;
      ctx.strokeStyle = hexAlpha(col, 0.45);
      ctx.beginPath(); ctx.moveTo(bX, base); ctx.lineTo(bX + bW, base); ctx.stroke();
      const ratios = v.ratios || [], gains = v.gains || [];
      const liveModes = (lv && Array.isArray(lv.m)) ? lv.m : null;
      if (ratios.length > 0) {
        const lo = Math.log(Math.max(0.1, ratios[0]));
        const span = Math.max(Math.log(Math.max(0.1, ratios[ratios.length - 1])) - lo, 0.7);
        const hMax = bH - 3;
        for (let k = 0; k < ratios.length; ++k) {
          const rx = bX + 1 + ((Math.log(Math.max(0.1, ratios[k])) - lo) / span) * (bW - 3);
          const hd = ((gains[k] || 0) / 1000) * hMax;
          if (hd > 0.5) {
            ctx.fillStyle = liveModes ? hexAlpha(col, 0.3) : (k === 0 ? hexAlpha(themePal().text, 0.75) : hexAlpha(col, 0.78));
            ctx.fillRect(rx - 0.8, base - hd, k === 0 ? 2.2 : 1.6, hd);
          }
          if (liveModes && k < liveModes.length) {
            const hn = Math.min(1, liveModes[k] / 1000) * hd;
            if (hn > 0.5) {
              ctx.fillStyle = k === 0 ? themePal().highlight : light;
              ctx.fillRect(rx - 0.8, base - hn, k === 0 ? 2.4 : 1.6, hn);
            }
          }
        }
        ctx.fillStyle = themePal().text3;
        ctx.font = `700 ${Math.max(6, 5.6 * sy)}px JetBrains Mono, monospace`;
        ctx.textBaseline = 'top';
        ctx.textAlign = 'left';
        ctx.fillText(`×${Number(ratios[0]).toPrecision(2)}`, bX, base + 2 * sy);
        ctx.textAlign = 'right';
        ctx.fillText(`×${Number(ratios[ratios.length - 1]).toFixed(1)}`, bX + bW, base + 2 * sy);
      }

      // POSITION bar (42..122, 91..96)
      const pX = ox + 42 * sx, pY = oy + 91 * sy, pW = 80 * sx, pH = 5 * sy;
      ctx.fillStyle = themePal().text2;
      ctx.textAlign = 'left'; ctx.textBaseline = 'middle';
      ctx.fillText('POSITION', ox + 4 * sx, pY + pH / 2);
      ctx.fillStyle = hexAlpha(themePal().vizBg, 0.7);
      ctx.strokeStyle = hexAlpha(col, 0.45);
      ctx.beginPath(); ctx.roundRect(pX, pY, pW, pH, 2); ctx.fill(); ctx.stroke();
      const modalPos = (lv && typeof lv.v === 'number') ? (lv.v / 1000) : (v.pos ?? 0);
      const thumbX = pX + 2 + Math.max(0, Math.min(1, modalPos)) * (pW - 4);
      ctx.fillStyle = themePal().highlight;
      ctx.beginPath(); ctx.roundRect(thumbX - 2, pY - 2, 4, pH + 4, 1.5); ctx.fill();
      ctx.fillStyle = themePal().text3;
      ctx.textBaseline = 'top';
      ctx.textAlign = 'left'; ctx.fillText('EDGE', pX, pY + pH + 2.5 * sy);
      ctx.textAlign = 'right'; ctx.fillText('CTR', pX + pW, pY + pH + 2.5 * sy);
      return;
    }

    // --- 13) GRAND: the piano from above, matching drawGrand (ui/channel_grand.cpp) ---
    if (v.kind === 'grand') {
      drawGrandViz(ctx, w, h, v, chIdx, col, light);
      return;
    }

    // --- 12) VOCODER: exact 130:110 center-split band display matching drawVocoder ---
    if (v.kind === 'vocoder') {
      const fr = fitRect(w, h, 130 / 110);
      const sx = fr.w / 130, sy = fr.h / 110;
      const ox = fr.x, oy = fr.y;
      drawPanelBg(ctx, ox, oy, fr.w, fr.h, col);
      ctx.strokeStyle = hexAlpha(col, 0.35);
      ctx.strokeRect(ox + 0.5, oy + 0.5, fr.w - 1, fr.h - 1);

      const vfs = Math.max(6.5, 6.2 * sy);
      const bands = v.bands || 16;
      const liveVoc = lv && Array.isArray(lv.bi) && lv.bi.length === bands;
      const fmtRaw = (liveVoc && typeof lv.v === 'number') ? (lv.v / 10) : (v.formant || 0);
      const fmt = Math.round(fmtRaw);
      const fmtTxt = fmt < 0 ? `−${-fmt}` : (fmt > 0 ? `+${fmt}` : '0');
      ctx.font = `700 ${vfs}px JetBrains Mono, monospace`;
      ctx.fillStyle = light;
      ctx.textAlign = 'left'; ctx.textBaseline = 'top';
      ctx.fillText(`${bands} BANDS · FMT ${fmtTxt}`, ox + 4 * sx, oy + 2.5 * sy);

      // Source chip top-right (lit with ● when gate open)
      const srcs = ['MIC', 'SAMPLE', 'CH A', 'CH B', 'CH C'];
      const srcIdx = Math.max(0, Math.min(4, v.src || 0));
      const srcCol = srcIdx >= 2 ? CH_COLORS[srcIdx - 2] : themePal().ch[1];
      const lit = !!(liveVoc && lv.gt);
      const srcTxt = (lit ? '● ' : '') + srcs[srcIdx];
      const sw = ctx.measureText(srcTxt).width + 7;
      ctx.fillStyle = hexAlpha(srcCol, lit ? 1.0 : 0.58);
      ctx.beginPath(); ctx.roundRect(ox + fr.w - sw - 3 * sx, oy + 2 * sy, sw, 9.5 * sy, 2); ctx.fill();
      ctx.fillStyle = themePal().vizBg;
      ctx.textAlign = 'center'; ctx.textBaseline = 'middle';
      ctx.fillText(srcTxt, ox + fr.w - 3 * sx - sw / 2, oy + 6.8 * sy);

      ctx.fillStyle = srcCol;
      ctx.textAlign = 'left'; ctx.textBaseline = 'top';
      ctx.fillText('IN', ox + 4 * sx, oy + 14 * sy);
      if (v.freeze) {
        ctx.fillStyle = ACCENT_PERF;
        ctx.textAlign = 'right';
        ctx.fillText('FREEZE', ox + fr.w - 4 * sx, oy + 14 * sy);
      }

      // Center line + live analysis (top) & synthesis (bottom, shifted by formant) bars
      const bX = ox + 6 * sx, bW = 118 * sx, midY = oy + 60 * sy;
      const upH = 32 * sy, dnH = 25 * sy;
      const pitch = bW / bands;
      const bw = Math.max(2, pitch - 1.2);
      const octs = Math.max(0.5, Math.log2(Math.max(1.5, (v.hiHz || 6000) / Math.max(20, v.loHz || 120))));
      const shift = (fmtRaw / 12) * pitch * (bands - 1) / octs;
      ctx.strokeStyle = hexAlpha(col, 0.45);
      ctx.beginPath(); ctx.moveTo(bX - 2, midY); ctx.lineTo(bX + bW, midY); ctx.stroke();
      ctx.save();
      ctx.beginPath(); ctx.rect(ox + 2, oy + 2, fr.w - 4, fr.h - 4); ctx.clip();
      for (let k = 0; k < bands; ++k) {
        const bx = bX + k * pitch;
        const inLv = liveVoc ? (lv.bi[k] / 1000) : 0;
        const hu = Math.max(2, inLv * upH);
        ctx.fillStyle = hexAlpha(srcCol, v.freeze ? 0.9 : (0.35 + 0.65 * inLv));
        ctx.fillRect(bx, midY - 1 - hu, bw, hu);
        const outLv = (liveVoc && lv.bo) ? (lv.bo[k] / 1000) : 0;
        const hd = Math.max(2, outLv * dnH);
        ctx.fillStyle = hexAlpha(hd > 3 ? light : col, 0.4 + 0.6 * outLv);
        ctx.fillRect(bx + shift, midY + 2, bw, hd);
      }
      ctx.restore();

      const hzTxt = (hz) => (hz >= 1000 ? `${(hz / 1000).toFixed(hz >= 10000 ? 0 : 1)}k` : `${Math.round(hz)} Hz`);
      ctx.fillStyle = light;
      ctx.textAlign = 'left'; ctx.textBaseline = 'bottom';
      ctx.fillText('OUT', ox + 4 * sx, oy + fr.h - 11 * sy);
      ctx.fillStyle = themePal().text3;
      ctx.fillText(hzTxt(v.loHz || 120), ox + 4 * sx, oy + fr.h - 2 * sy);
      ctx.textAlign = 'right';
      ctx.fillText(hzTxt(v.hiHz || 6000), ox + fr.w - 4 * sx, oy + fr.h - 2 * sy);
    }
  }

  function drawSlotViz(cv, chIdx, slotIdx) {
    if (!P.ps || !P.schema) return;
    const sp = P.ps.channels[chIdx].slots[slotIdx];
    const col = CH_COLORS[chIdx];
    const light = CH_LIGHT[chIdx];
    const { ctx, w, h } = prepCanvas(cv);
    ctx.clearRect(0, 0, w, h);
    drawPanelBg(ctx, 0, 0, w, h, col);
    if (sp.type === 0) return;

    const vch = P.viz && P.viz.channels && P.viz.channels[chIdx];
    const v = vch && vch.slots && vch.slots[slotIdx];
    const slv = P.live && P.live.ch && P.live.ch[chIdx] && P.live.ch[chIdx].sl && P.live.ch[chIdx].sl[slotIdx];
    if (!v || v.kind === 'off') return;

    const fs = Math.max(7.5, Math.min(10.5, h * 0.1));

    // --- Filter / Comb / Formant: log 100 Hz..10 kHz, +24..-36 dB matching drawResponse ---
    if (v.kind === 'resp') {
      const wx = 3, wy = 3, ww = w - 6, wh = h - 6;
      const yOf = (db) => wy + ((24 - Math.max(-36, Math.min(24, db))) / 60) * wh;
      const x1k = wx + 0.5 * ww;
      ctx.strokeStyle = hexAlpha(col, 0.32);
      ctx.lineWidth = 0.9;
      ctx.beginPath(); ctx.moveTo(wx, yOf(0)); ctx.lineTo(wx + ww, yOf(0)); ctx.stroke();
      ctx.strokeStyle = hexAlpha(themePal().text2, 0.28);
      ctx.beginPath(); ctx.moveTo(x1k, wy); ctx.lineTo(x1k, wy + wh); ctx.stroke();

      const arr = v.db || [];
      const liveDb = slv && Array.isArray(slv.db) && slv.db.length >= 2 ? slv.db : null;
      if (arr.length >= 2) {
        const stillPts = arr.map((q, i) => [wx + (i / (arr.length - 1)) * ww, yOf(q / 10)]);
        if (liveDb) {
          const livePts = liveDb.map((q, i) => [wx + (i / (liveDb.length - 1)) * ww, yOf(q / 10)]);
          // Shaded delta between static and live modulated curves matching drawResponse
          ctx.fillStyle = hexAlpha(col, 0.22);
          ctx.beginPath();
          stillPts.forEach(([x, y], i) => { if (i === 0) ctx.moveTo(x, y); else ctx.lineTo(x, y); });
          for (let i = livePts.length - 1; i >= 0; --i) ctx.lineTo(livePts[i][0], livePts[i][1]);
          ctx.closePath();
          ctx.fill();
          strokeGlowPoly(ctx, stillPts, hexAlpha(themePal().text2, 0.58), 1.0, 0);
          strokeGlowPoly(ctx, livePts, light, h > 130 ? 1.8 : 1.4, 0.28);
        } else {
          strokeGlowPoly(ctx, stillPts, light, h > 130 ? 1.8 : 1.4, 0.25);
        }
      }
      ctx.font = `700 ${fs}px JetBrains Mono, monospace`;
      ctx.fillStyle = themePal().text2;
      ctx.textAlign = 'left'; ctx.textBaseline = 'top';
      ctx.fillText(v.label || '', wx + 2, wy + 1);
      ctx.textBaseline = 'bottom';
      ctx.fillText('1k', x1k + 2.5, wy + wh - 1);
      return;
    }

    // --- Ring: 2 periods of modulator gain matching drawRingGraph ---
    if (v.kind === 'ring') {
      const wx = 3, wy = 3, ww = w - 6, wh = h - 6;
      const cy = wy + wh / 2, half = wh / 2 - 2;
      ctx.strokeStyle = hexAlpha(col, 0.32);
      ctx.beginPath(); ctx.moveTo(wx, cy); ctx.lineTo(wx + ww, cy); ctx.stroke();
      const arr = (slv && Array.isArray(slv.w) && slv.w.length >= 2) ? slv.w : (v.wave || []);
      if (arr.length >= 2) {
        const pts = arr.map((q, i) => [wx + (i / (arr.length - 1)) * ww, cy - (q / 1000) * half]);
        strokeGlowPoly(ctx, pts, light, h > 130 ? 1.8 : 1.4, 0.25);
      }
      ctx.font = `700 ${fs}px JetBrains Mono, monospace`;
      ctx.fillStyle = themePal().text2;
      ctx.textAlign = 'left'; ctx.textBaseline = 'top';
      ctx.fillText(v.label || '', wx + 2, wy + 1);
      return;
    }

    // --- Shaper: left square transfer curve + right raw/shaped sine matching drawShaperGraph ---
    if (v.kind === 'shaper') {
      const side = Math.min(h - 14, Math.floor(w * 0.4));
      const bx = 4, by = (h - side) / 2;
      ctx.strokeStyle = themePal().line2;
      ctx.lineWidth = 1;
      ctx.beginPath(); ctx.roundRect(bx, by, side, side, 2); ctx.stroke();
      ctx.strokeStyle = hexAlpha(themePal().text2, 0.45);
      ctx.beginPath(); ctx.moveTo(bx, by + side); ctx.lineTo(bx + side, by); ctx.stroke();
      const curve = (slv && Array.isArray(slv.c) && slv.c.length >= 2) ? slv.c : (v.curve || []);
      if (curve.length >= 2) {
        const pts = curve.map((q, i) => [
          bx + (i / (curve.length - 1)) * side,
          by + side / 2 - (q / 1000) * (side / 2 - 1),
        ]);
        strokeGlowPoly(ctx, pts, light, 1.35, 0.2);
      }

      const wx = bx + side + 7, wy = 4, ww = Math.max(20, w - wx - 4), wh = h - 8;
      const cy = wy + wh / 2, half = wh / 2 - 2;
      ctx.strokeStyle = hexAlpha(col, 0.3);
      ctx.beginPath(); ctx.moveTo(wx, cy); ctx.lineTo(wx + ww, cy); ctx.stroke();
      const inW = v.in || [];
      const outW = (slv && Array.isArray(slv.o) && slv.o.length >= 2) ? slv.o : (v.out || []);
      if (inW.length >= 2) {
        const pts = inW.map((q, i) => [wx + (i / (inW.length - 1)) * ww, cy - (q / 1000) * half]);
        strokeGlowPoly(ctx, pts, hexAlpha(themePal().text2, 0.65), 1.0, 0);
      }
      if (outW.length >= 2) {
        const pts = outW.map((q, i) => [wx + (i / (outW.length - 1)) * ww, cy - (q / 1000) * half]);
        strokeGlowPoly(ctx, pts, light, h > 130 ? 1.8 : 1.4, 0.25);
      }
      return;
    }

    // --- v0.99.7 ImgFlt CURVE: the drawn line dim, the line that acts bright ---
    if (v.kind === 'imgcurve') {
      const wx = 3, wy = 3, ww = w - 6, wh = h - 6;
      const yOf = (tenths) => wy + ((12 - Math.max(-24, Math.min(12, tenths / 10))) / 36) * wh;
      ctx.strokeStyle = hexAlpha(col, 0.35);
      ctx.lineWidth = 1;
      ctx.beginPath(); ctx.moveTo(wx, yOf(0)); ctx.lineTo(wx + ww, yOf(0)); ctx.stroke();
      const line = (arr) => arr.map((q, i) => [wx + (i / (arr.length - 1)) * ww, yOf(q)]);
      if (Array.isArray(v.drawn) && v.drawn.length >= 2) strokeGlowPoly(ctx, line(v.drawn), hexAlpha(themePal().text2, 0.65), 1.0, 0);
      if (Array.isArray(v.acts) && v.acts.length >= 2) strokeGlowPoly(ctx, line(v.acts), light, h > 130 ? 1.8 : 1.4, 0.25);
      ctx.font = `700 ${fs}px JetBrains Mono, monospace`;
      ctx.fillStyle = themePal().text2;
      ctx.textAlign = 'left'; ctx.textBaseline = 'top';
      ctx.fillText('CURVE', wx + 2, wy + 1);
      return;
    }

    // --- ImgFlt: developed ImageGrid PNG + live scanline matching drawImgFltGraph ---
    if (v.kind === 'imgflt') {
      const liveScan = (slv && typeof slv.p === 'number') ? slv.p / 1000 : -1;
      drawDevelopedImageInBox(ctx, { x: 2, y: 2, w: w - 4, h: h - 4 }, v, col, false, liveScan);
    }
  }

  function drawEnvViz(cv, envViz, col, title, liveEnv) {
    const { ctx, w, h } = prepCanvas(cv);
    ctx.clearRect(0, 0, w, h);
    drawPanelBg(ctx, 0, 0, w, h, col);

    if (!envViz || !envViz.cx || envViz.cx.length < 2) {
      ctx.strokeStyle = hexAlpha(themePal().text, 0.12);
      ctx.setLineDash([3, 3]);
      ctx.beginPath(); ctx.moveTo(8, h - 10); ctx.lineTo(w - 8, h - 10); ctx.stroke();
      ctx.setLineDash([]);
      ctx.fillStyle = themePal().text3;
      ctx.font = '700 9px JetBrains Mono, monospace';
      ctx.textAlign = 'center';
      ctx.textBaseline = 'middle';
      ctx.fillText('— EMPTY —', w / 2, h / 2 - 2);
      return;
    }

    const showHead = h >= 85;
    const fs = Math.max(7.5, Math.min(10.5, h * 0.085));
    const wx = 5, wy = showHead ? (fs + 6) : 5;
    const ww = w - 10, wh = Math.max(14, h - wy - 5);
    const lo = envViz.bp ? -1 : 0;
    const xOf = (q) => wx + (q / 1000) * ww;
    const yOf = (q) => wy + wh - ((Math.max(lo, Math.min(1, q / 1000)) - lo) / (1 - lo)) * wh;

    // Zero line
    ctx.strokeStyle = hexAlpha(col, 0.35);
    ctx.lineWidth = 0.9;
    ctx.beginPath(); ctx.moveTo(wx, yOf(0)); ctx.lineTo(wx + ww, yOf(0)); ctx.stroke();

    // LOOP region (amber dashed + shade)
    if (envViz.ls >= 0 && envViz.le > envViz.ls) {
      const lx0 = xOf(envViz.ls), lx1 = xOf(envViz.le);
      ctx.fillStyle = hexAlpha(ACCENT_PERF, 0.10);
      ctx.fillRect(lx0, wy, Math.max(1, lx1 - lx0), wh);
      ctx.strokeStyle = ACCENT_PERF;
      ctx.lineWidth = 1;
      ctx.setLineDash([2, 2]);
      ctx.beginPath();
      ctx.moveTo(lx0, wy); ctx.lineTo(lx0, wy + wh);
      ctx.moveTo(lx1, wy); ctx.lineTo(lx1, wy + wh);
      ctx.stroke();
      ctx.setLineDash([]);
      if (showHead) {
        ctx.fillStyle = ACCENT_PERF;
        ctx.font = `700 ${fs}px JetBrains Mono, monospace`;
        ctx.textAlign = 'left'; ctx.textBaseline = 'top';
        ctx.fillText('LOOP', lx0 + 2, wy + 1);
      }
    }

    // SUS line (blue dashed)
    if (envViz.sus >= 0) {
      const sx = xOf(envViz.sus);
      ctx.strokeStyle = CH_COLORS[2];
      ctx.lineWidth = 1;
      ctx.setLineDash([2, 2]);
      ctx.beginPath(); ctx.moveTo(sx, wy); ctx.lineTo(sx, wy + wh); ctx.stroke();
      ctx.setLineDash([]);
      if (showHead) {
        ctx.fillStyle = CH_COLORS[2];
        ctx.font = `700 ${fs}px JetBrains Mono, monospace`;
        ctx.textAlign = 'left'; ctx.textBaseline = 'bottom';
        ctx.fillText('SUS', sx + 2, wy + wh - 1);
      }
    }

    // Exact curved envelope segments from ui/viz_data
    const pts = envViz.cx.map((qx, i) => [xOf(qx), yOf(envViz.cy[i])]);
    strokeGlowPoly(ctx, pts, col, h > 110 ? 1.8 : 1.5, 0.25);

    // Point square markers
    const ms = h > 110 ? 4 : 3;
    ctx.fillStyle = col;
    (envViz.pts || []).forEach(([qx, qy]) => {
      ctx.fillRect(xOf(qx) - ms / 2, yOf(qy) - ms / 2, ms, ms);
    });

    // Live sounding envelope playhead dot matching drawEnvelopeGraph
    if (Array.isArray(liveEnv) && liveEnv.length >= 4 && liveEnv[0] >= 0 && envViz.pts && envViz.pts.length > 0) {
      const seg = Math.max(0, Math.min(envViz.pts.length - 1, liveEnv[0]));
      const frac = Math.max(0, Math.min(1, liveEnv[1] / 1000));
      const lvlQ = liveEnv[2];
      const sus = liveEnv[3] > 0;
      const qx = (sus || seg === 0)
        ? envViz.pts[seg][0]
        : envViz.pts[seg - 1][0] + (envViz.pts[seg][0] - envViz.pts[seg - 1][0]) * frac;
      ctx.save();
      ctx.shadowColor = themePal().highlight; ctx.shadowBlur = 7;
      ctx.fillStyle = themePal().highlight;
      ctx.beginPath(); ctx.arc(xOf(qx), yOf(lvlQ), h > 110 ? 3.2 : 2.6, 0, Math.PI * 2); ctx.fill();
      ctx.restore();
    }

    if (showHead) {
      const msVal = envViz.ms || 0;
      const dur = msVal >= 1000 ? `${(msVal / 1000).toFixed(2)} s` : `${Math.round(msVal)} ms`;
      ctx.fillStyle = themePal().text2;
      ctx.font = `700 ${fs}px JetBrains Mono, monospace`;
      ctx.textAlign = 'left'; ctx.textBaseline = 'top';
      ctx.fillText(`${title || 'ENV'}  ${envViz.n || 0} PTS  ${dur}`, wx, 3);
    }
  }

  function drawLfoViz(cv, lfoIdx) {
    if (!P.ps) return;
    const { ctx, w, h } = prepCanvas(cv);
    ctx.clearRect(0, 0, w, h);
    drawPanelBg(ctx, 0, 0, w, h, ACCENT_MOD);

    const showHead = h >= 85;
    const fs = Math.max(7.5, Math.min(10.5, h * 0.085));
    const wx = 5, wy = showHead ? (fs + 7) : 5;
    const ww = w - 10, wh = Math.max(14, h - wy - 5);
    const cy = wy + wh / 2, half = wh / 2 - 2;

    ctx.strokeStyle = hexAlpha(ACCENT_MOD, 0.32);
    ctx.beginPath(); ctx.moveTo(wx, cy); ctx.lineTo(wx + ww, cy); ctx.stroke();

    const arr = P.viz && P.viz.lfos && P.viz.lfos[lfoIdx];
    if (arr && arr.length >= 2) {
      const pts = arr.map((q, i) => [wx + (i / (arr.length - 1)) * ww, cy - (q / 1000) * half]);
      strokeGlowPoly(ctx, pts, ACCENT_MOD, h > 110 ? 1.8 : 1.5, 0.25);
      // Live moving LFO phase dot & vertical hairline matching drawLfoPage
      const phQ = P.live && Array.isArray(P.live.lfo) ? P.live.lfo[lfoIdx] : -1;
      if (typeof phQ === 'number' && phQ >= 0) {
        const u = Math.max(0, Math.min(1, phQ / 1000));
        const px = wx + u * ww;
        const idx = Math.max(0, Math.min(arr.length - 1, Math.round(u * (arr.length - 1))));
        const py = cy - (arr[idx] / 1000) * half;
        ctx.strokeStyle = hexAlpha(themePal().text, 0.28);
        ctx.lineWidth = 1;
        ctx.beginPath(); ctx.moveTo(px, wy); ctx.lineTo(px, wy + wh); ctx.stroke();
        ctx.save();
        ctx.shadowColor = themePal().highlight; ctx.shadowBlur = 7;
        ctx.fillStyle = themePal().highlight;
        ctx.beginPath(); ctx.arc(px, py, h > 110 ? 3.2 : 2.6, 0, Math.PI * 2); ctx.fill();
        ctx.restore();
      }
    }
    if (showHead && P.schema && P.ps.lfos[lfoIdx]) {
      const lv = P.ps.lfos[lfoIdx];
      const syncOn = lv[3] >= 0.5;
      const rateTxt = syncOn ? `${formatVal(P.schema.lfo[4], lv[4])} BEATS` : formatVal(P.schema.lfo[2], lv[2]);
      const polyTxt = lv[8] >= 0.5 ? 'POLY' : 'MONO';
      ctx.fillStyle = themePal().mod;
      ctx.font = `700 ${fs}px JetBrains Mono, monospace`;
      ctx.textAlign = 'left'; ctx.textBaseline = 'top';
      ctx.fillText(`LFO ${lfoIdx + 1} · ${rateTxt} · ${polyTxt}`, wx, 3);
    }
  }

  // A channel's source picture; it carries its channel, so a moving one is drawn without the rest.
  function sourceViz(cv, ch) {
    const fn = () => drawSourceViz(cv, ch);
    fn.srcCh = ch;
    return fn;
  }

  // While a picture is open large, the ones behind it rest (v0.99.33): drawn once when they are
  // new (P.behindNew), and again when it closes.
  function redrawAllViz() {
    if (!P.expand || P.behindNew) {
      P.behindNew = false;
      P.vizUpdaters.forEach((fn) => fn());
    }
    P.expandVizUpdaters.forEach((fn) => fn());
  }

  // Every picture is drawn at most once a frame (v0.99.33): whoever wants them drawn asks here,
  // and the moving ones (mouth, reels, strings) take their step in the same frame.
  function askFrame() {
    if (!P.frameRaf) P.frameRaf = requestAnimationFrame(runFrame);
  }

  function askRedraw() {
    P.redrawAsked = true;
    askFrame();
  }

  function runFrame(nowMs) {
    P.frameRaf = 0;
    const all = P.redrawAsked || P.mouthOn || P.reelOn;
    const strings = P.grandOn;
    P.redrawAsked = false;
    if (P.mouthOn) tickMouthAnim(nowMs);
    if (P.reelOn) tickReels(nowMs);
    if (P.grandOn) tickGrand(nowMs);
    if (P.mouthOn || P.reelOn || P.grandOn) askFrame();
    if (all) redrawAllViz();
    else if (strings) (P.expand ? P.expandVizUpdaters : P.vizUpdaters).forEach((fn) => { if (isGrandChannel(fn.srcCh)) fn(); });
  }

  // --- Matrix Amount Bar Control (existing slots amount drag only) ----------

  function createMatrixRow(slotObj) {
    const row = document.createElement('div');
    row.className = 'mrow';
    const lbl = document.createElement('div');
    lbl.className = 'mrow-lbl';
    lbl.textContent = `${slotObj.src} → ${slotObj.dst}`;
    lbl.title = slotObj.via && slotObj.via !== '--' ? `${slotObj.src} → ${slotObj.dst} (via ${slotObj.via})` : lbl.textContent;

    const bar = document.createElement('div');
    bar.className = 'mrow-bar';
    const center = document.createElement('div');
    center.className = 'mrow-center';
    const fill = document.createElement('div');
    fill.className = 'mrow-fill';
    const liveInd = document.createElement('div');
    liveInd.className = 'mrow-live';
    liveInd.dataset.mxSlot = String(slotObj.slot);
    bar.append(center, fill, liveInd);

    const valEl = document.createElement('div');
    valEl.className = 'mrow-val';

    const editTmpl = { t: 'x', u: slotObj.slot };
    const key = makeEditKey(editTmpl);

    const update = (amt) => {
      const a = Math.max(-1, Math.min(1, amt));
      const pct = Math.abs(a) * 50;
      fill.classList.toggle('neg', a < 0);
      if (a >= 0) {
        fill.style.left = '50%';
        fill.style.width = `${pct}%`;
      } else {
        fill.style.left = `${50 - pct}%`;
        fill.style.width = `${pct}%`;
      }
      valEl.textContent = (a >= 0 ? '+' : '') + a.toFixed(2);
    };

    let dragging = false, pid = null, lastTap = 0, moved = false;
    const setFromClientX = (cx, commit) => {
      const rect = bar.getBoundingClientRect();
      const norm = Math.max(0, Math.min(1, (cx - rect.left) / Math.max(1, rect.width)));
      let amt = Math.round(((norm * 2) - 1) * 100) / 100;
      if (Math.abs(amt) < 0.03) amt = 0;
      queueEdit({ ...editTmpl, v: amt }, commit);
    };
    bar.addEventListener('pointerdown', (e) => {
      e.preventDefault();
      bar.setPointerCapture(e.pointerId);
      dragging = true; pid = e.pointerId; moved = false;
      P.activeDragKey = key;
      setFromClientX(e.clientX, false);
    });
    bar.addEventListener('pointermove', (e) => {
      if (!dragging || e.pointerId !== pid) return;
      e.preventDefault();
      moved = true;
      setFromClientX(e.clientX, false);
    });
    const end = (e) => {
      if (!dragging || e.pointerId !== pid) return;
      dragging = false; pid = null;
      if (!moved) {
        const now = performance.now();
        if (now - lastTap < 320) {
          lastTap = 0;
          queueEdit({ ...editTmpl, v: 0 }, true);
        } else {
          lastTap = now;
          queueEdit({ ...editTmpl, v: readLocalState(editTmpl) }, true);
        }
      } else {
        queueEdit({ ...editTmpl, v: readLocalState(editTmpl) }, true);
      }
      clearTimeout(P.convergeTimer);
      P.convergeTimer = setTimeout(() => { P.activeDragKey = null; }, 160);
    };
    bar.addEventListener('pointerup', end);
    bar.addEventListener('pointercancel', end);
    let touchActive = false;
    bar.addEventListener('touchstart', () => { touchActive = true; }, { passive: true });
    bar.addEventListener('touchmove', (e) => {
      if (dragging || touchActive) e.preventDefault();
    }, { passive: false });
    const endTouch = () => { touchActive = false; };
    bar.addEventListener('touchend', endTouch, { passive: true });
    bar.addEventListener('touchcancel', endTouch, { passive: true });

    update(slotObj.amt);
    registerBinding(key, { update });
    row.append(lbl, bar, valEl);
    return row;
  }

  // --- v0.99.1.2: Full Interactive Editors (Matrix, Patch Common, Lyrics, TEMPO, STEP, KEY, TAPE, LOOP) ---

  function setTempo(bpm) {
    const v = Math.max(40, Math.min(300, Math.round(Number(bpm) * 10) / 10));
    if (!Number.isFinite(v)) return;
    queueEdit({ t: 'bpm', v }, true);
  }

  function handleTapTempo() {
    const now = performance.now();
    if (P.tapTimes.length && now - P.tapTimes[P.tapTimes.length - 1] > 2000) P.tapTimes = [];
    P.tapTimes.push(now);
    if (P.tapTimes.length > 4) P.tapTimes.shift();
    if (P.tapTimes.length >= 2) {
      const avg = (P.tapTimes[P.tapTimes.length - 1] - P.tapTimes[0]) / (P.tapTimes.length - 1);
      if (avg > 0) setTempo(60000 / avg);
    }
  }

  function buildTempoStrip() {
    const row = document.createElement('div');
    row.className = 'perf-inline-row';
    const lbl = document.createElement('span');
    lbl.className = 'pfield-lbl';
    lbl.textContent = 'TEMPO';
    const minus = document.createElement('button');
    minus.type = 'button'; minus.className = 'mini-pill'; minus.textContent = '−';
    const inp = document.createElement('input');
    inp.type = 'number'; inp.className = 'perf-bpm-in';
    inp.min = '40'; inp.max = '300'; inp.step = '0.5';
    inp.value = Number(P.ps.tempo || 120).toFixed(1);
    const plus = document.createElement('button');
    plus.type = 'button'; plus.className = 'mini-pill'; plus.textContent = '+';
    const tap = document.createElement('button');
    tap.type = 'button'; tap.className = 'mini-pill active'; tap.textContent = tr('web.panel_tap');

    minus.onclick = () => setTempo((P.ps.tempo || 120) - 1);
    plus.onclick = () => setTempo((P.ps.tempo || 120) + 1);
    tap.onclick = handleTapTempo;
    inp.onchange = () => setTempo(Number(inp.value));
    inp.onkeydown = (e) => { if (e.key === 'Enter') { setTempo(Number(inp.value)); inp.blur(); } };
    registerBinding('bpm', {
      update: (v) => { if (document.activeElement !== inp) inp.value = Number(v).toFixed(1); },
    });
    row.append(lbl, minus, inp, plus, tap);
    return row;
  }

  // v0.99.24: English word examples (30 entries, all verified error-free by parseLyrics;
  // long vowels are omitted so the player sustains them on the keyboard).
  const LYRICS_EN_EXAMPLES = [
    ['hello world', 'ha ro wa ru do'],
    ['robot', 'ro bo tto'],
    ['music', 'myu ji kku'],
    ['synthesizer', 'shi n se sa i za'],
    ['computer', 'ko n pyu ta'],
    ['cyber', 'sa i ba'],
    ['digital', 'de ji ta ru'],
    ['electric', 'e re ku to ri kku'],
    ['dream', 'do ri mu'],
    ['star', 'su ta'],
    ['night', 'na i to'],
    ['light', 'ra i to'],
    ['love', 'ra bu'],
    ['heart', 'ha to'],
    ['voice', 'bo i su'],
    ['sound', 'sa u n do'],
    ['rhythm', 'ri zu mu'],
    ['melody', 'me ro dhi'],
    ['harmony', 'ha mo ni'],
    ['groove', 'gu ru bu'],
    ['space', 'su pe su'],
    ['sky', 'su ka i'],
    ['world', 'wa ru do'],
    ['time', 'ta i mu'],
    ['party', 'pa thi'],
    ['thank you', 'sa n kyu'],
    ['good night', 'gu ddo na i to'],
    ['welcome', 'we ru ka mu'],
    ['origin', 'o ri ji n'],
    ['genesis', 'je ne shi su'],
  ];

  // v0.99.24: render input text with UTF-8 byte spans from C++ parseLyricsDetailed highlighted.
  function renderLyricsHighlight(el, text, skipped) {
    el.innerHTML = '';
    if (!text || !Array.isArray(skipped) || skipped.length === 0) {
      el.classList.add('hidden');
      return;
    }
    const enc = new TextEncoder();
    const dec = new TextDecoder();
    const bytes = enc.encode(text);
    const spans = skipped
      .map((s) => ({ start: Math.max(0, Math.min(bytes.length, s.start | 0)), len: Math.max(0, s.len | 0) }))
      .filter((s) => s.len > 0 && s.start < bytes.length)
      .sort((a, b) => a.start - b.start);
    if (spans.length === 0) {
      el.classList.add('hidden');
      return;
    }
    let pos = 0;
    spans.forEach((sp) => {
      const s = Math.max(pos, sp.start);
      const e = Math.min(bytes.length, sp.start + sp.len);
      if (s > pos) el.appendChild(document.createTextNode(dec.decode(bytes.subarray(pos, s))));
      if (e > s) {
        const mk = document.createElement('mark');
        mk.className = 'lyrics-bad';
        mk.textContent = dec.decode(bytes.subarray(s, e));
        el.appendChild(mk);
        pos = e;
      }
    });
    if (pos < bytes.length) el.appendChild(document.createTextNode(dec.decode(bytes.subarray(pos))));
    el.classList.remove('hidden');
  }

  function buildLyricsEditor(ch, col) {
    const ly = (P.ps.resources && P.ps.resources.lyrics) || { text: '', romaji: [], count: 0, end: 0 };
    // ROMAJI / ENGLISH: what is typed and not in the patch yet, and the lyrics
    // before the last APPLY. Kept outside the editor, which is built anew after
    // every change of the patch.
    const st = P.lyEd || (P.lyEd = {
      base: ly.text || '', english: false, en: '', fromEn: false, rom: '',
      before: '', after: '', canUndo: false, applied: false, okEn: '', okRom: '',
    });
    if (st.base !== (ly.text || '')) {  // another patch, or changed on the device
      st.base = ly.text || '';
      st.english = st.fromEn = st.applied = false;
      st.en = st.okEn && st.okRom === st.base ? st.okEn : '';
    }
    const box = document.createElement('div');
    box.className = 'lyrics-editor';
    box.style.setProperty('--exp-col', col);

    const row = document.createElement('div');
    row.className = 'lyrics-row';
    const inp = document.createElement('input');
    inp.type = 'text';
    inp.className = 'lyrics-input';
    inp.placeholder = tr('web.panel_lyrics_ph');
    inp.value = st.fromEn ? st.rom : (ly.text || '');
    inp.autocapitalize = 'off';
    inp.autocomplete = 'off';
    inp.spellcheck = false;

    const seg = document.createElement('div');
    seg.className = 'lyrics-seg';
    seg.setAttribute('role', 'group');
    const segBtns = ['ROMAJI', 'ENGLISH'].map((name, i) => {
      const b = document.createElement('button');
      b.type = 'button';
      b.textContent = name;
      b.onclick = () => setEnglish(i === 1);
      seg.appendChild(b);
      return b;
    });
    const convBtn = document.createElement('button');
    convBtn.type = 'button';
    convBtn.className = 'btn pri btn-sm lyrics-conv-btn';
    const undoBtn = document.createElement('button');
    undoBtn.type = 'button';
    undoBtn.className = 'btn btn-sm lyrics-undo-btn';

    let isLoop = (ly.end === 0);
    const endBtn = document.createElement('button');
    endBtn.type = 'button';
    endBtn.className = 'btn btn-sm' + (isLoop ? ' pri' : '');
    endBtn.textContent = isLoop ? 'LOOP' : 'STOP';

    const applyBtn = document.createElement('button');
    applyBtn.type = 'button';
    applyBtn.className = 'btn pri btn-sm';
    applyBtn.textContent = tr('web.panel_lyrics_apply');

    const resetBtn = document.createElement('button');
    resetBtn.type = 'button';
    resetBtn.className = 'btn btn-sm';
    resetBtn.textContent = tr('web.panel_lyrics_reset');

    const helpBtn = document.createElement('button');
    helpBtn.type = 'button';
    helpBtn.className = 'btn btn-sm lyrics-help-btn';
    helpBtn.textContent = '?';
    helpBtn.title = tr('web.panel_lyrics_guide_title');
    helpBtn.setAttribute('aria-expanded', 'false');

    const countEl = document.createElement('span');
    countEl.className = 'lyrics-count';
    countEl.textContent = `${ly.count || 0}/64`;

    const hlRow = document.createElement('div');
    hlRow.className = 'lyrics-hl hidden';

    const chips = document.createElement('div');
    chips.className = 'lyrics-chips';
    const warn = document.createElement('div');
    warn.className = 'lyrics-warn' + (P.lyricsErrors ? '' : ' hidden');
    warn.textContent = P.lyricsErrors;
    const okEl = document.createElement('div');
    okEl.className = 'lyrics-ok hidden';
    okEl.textContent = tr('web.panel_lyrics_applied');

    // Collapsible writing guide (A: available sounds, long-vowel tip, 30 English examples).
    const guide = document.createElement('div');
    guide.className = 'lyrics-guide hidden';
    const gTitle = document.createElement('div');
    gTitle.className = 'lyrics-guide-title';
    gTitle.textContent = tr('web.panel_lyrics_guide_title');
    const gTip = document.createElement('div');
    gTip.className = 'lyrics-guide-tip';
    gTip.textContent = tr('web.panel_lyrics_guide_tip');
    const gSounds = document.createElement('div');
    gSounds.className = 'lyrics-guide-sounds';
    gSounds.textContent = tr('web.panel_lyrics_guide_sounds');
    const gEn = document.createElement('div');
    gEn.className = 'lyrics-guide-sounds';
    gEn.textContent = tr('web.panel_lyrics_guide_english');
    const gExTitle = document.createElement('div');
    gExTitle.className = 'lyrics-guide-sub';
    gExTitle.textContent = tr('web.panel_lyrics_guide_examples');
    const gExGrid = document.createElement('div');
    gExGrid.className = 'lyrics-guide-grid';
    LYRICS_EN_EXAMPLES.forEach(([word, rom]) => {
      const b = document.createElement('button');
      b.type = 'button';
      b.className = 'lyrics-ex-btn';
      b.innerHTML = `<span class="ex-w">${word}</span><span class="ex-r">${rom}</span>`;
      b.onclick = () => {
        inp.value = st.english ? word : rom;
        if (st.english) st.en = word;
        else if (st.fromEn) st.rom = rom;
        inp.focus();
        schedulePreview(true);
      };
      gExGrid.appendChild(b);
    });
    guide.append(gTitle, gTip, gEn, gSounds, gExTitle, gExGrid);
    helpBtn.onclick = () => {
      const open = guide.classList.toggle('hidden') === false;
      helpBtn.classList.toggle('pri', open);
      helpBtn.setAttribute('aria-expanded', open ? 'true' : 'false');
    };

    const renderChips = (kanaArr, romajiArr) => {
      const useKana = isJa() && Array.isArray(kanaArr) && kanaArr.length > 0;
      const arr = useKana ? kanaArr : (Array.isArray(romajiArr) ? romajiArr : []);
      const sep = useKana ? '・' : '-';
      chips.innerHTML = '';
      arr.forEach((s, idx) => {
        if (idx > 0) {
          const sp = document.createElement('span');
          sp.className = 'lyrics-sep';
          sp.textContent = sep;
          chips.appendChild(sp);
        }
        const c = document.createElement('span');
        c.className = 'lyrics-chip';
        c.textContent = s;
        chips.appendChild(c);
      });
    };
    renderChips(ly.kanaList, ly.romaji);

    // Live debounced syllable preview via the device's own C++ parseLyrics (B).
    let pvTimer = null;
    let pvSeq = 0;
    const runPreview = async () => {
      if (st.english) { await runEnglish(); return; }
      const seq = ++pvSeq;
      const raw = inp.value || '';
      try {
        const resp = await fetch('/api/panel/structure', {
          method: 'POST',
          credentials: 'same-origin',
          headers: { 'Content-Type': 'application/json', 'X-OG-Web': '1' },
          body: JSON.stringify({ action: 'lyrics_preview', text: raw }),
        });
        if (!resp.ok || seq !== pvSeq) return;
        const data = await resp.json();
        if (!data || !data.ok || seq !== pvSeq || st.english) return;
        countEl.classList.remove('over');
        countEl.textContent = `${data.count || 0}/${data.max || 64}`;
        renderChips(data.kana, data.romaji);
        renderLyricsHighlight(hlRow, data.text || raw, data.skipped);
        const notes = [];
        if (Array.isArray(data.skipped) && data.skipped.length > 0) {
          notes.push(tr('web.panel_lyrics_unreadable', [String(data.skipped.length)]));
        }
        if (data.truncated) notes.push(tr('web.panel_lyrics_max', [String(data.max || 64)]));
        warn.textContent = notes.join(' · ');
        warn.classList.toggle('hidden', notes.length === 0);
      } catch (_) {}
    };
    const schedulePreview = (immediate = false) => {
      if (pvTimer) clearTimeout(pvTimer);
      pvTimer = setTimeout(runPreview, immediate ? 0 : 150);
    };
    inp.addEventListener('input', () => {
      if (st.english) st.en = inp.value;
      else if (st.fromEn) st.rom = inp.value;
      if (st.applied) { st.applied = false; showButtons(); }
      schedulePreview(false);
    });

    // ENGLISH: each word with its reading under it. Nothing changes in the
    // patch; the reading goes into the ROMAJI field with the button.
    let reading = null;
    const runEnglish = async () => {
      const seq = ++pvSeq;
      let data = null;
      try {
        const resp = await fetch('/api/panel/structure', {
          method: 'POST',
          credentials: 'same-origin',
          headers: { 'Content-Type': 'application/json', 'X-OG-Web': '1' },
          body: JSON.stringify({ action: 'lyrics_english', text: st.en }),
        });
        if (resp.ok) data = await resp.json();
      } catch (_) {}
      if (seq !== pvSeq || !st.english || !data || !data.ok) return;
      reading = data;
      const over = data.overSyllables || data.overBytes;
      const words = Array.isArray(data.words) ? data.words : [];
      countEl.textContent = `${data.count || 0} / ${data.max || 64}`;
      countEl.classList.toggle('over', over);
      hlRow.classList.add('hidden');
      chips.innerHTML = '';
      words.forEach((w, i) => {
        const c = document.createElement('span');
        c.className = 'lyrics-word' + (over && i >= data.fittingWords ? ' out' : '') + (w.romaji ? '' : ' bad');
        const a = document.createElement('span');
        a.className = 'lw-en';
        a.textContent = w.text;
        const b = document.createElement('span');
        b.className = 'lw-ro';
        b.textContent = w.romaji || '–';
        c.append(a, b);
        chips.appendChild(c);
      });
      const first = over && words[data.fittingWords] ? words[data.fittingWords].text : '';
      const notes = [];
      if (over) notes.push(tr(data.overSyllables ? 'web.panel_lyrics_over' : 'web.panel_lyrics_over_bytes', [first]));
      if (words.some((w) => !w.romaji)) notes.push(tr('web.panel_lyrics_en_skip'));
      warn.textContent = notes.join(' · ');
      warn.classList.toggle('hidden', notes.length === 0);
      showButtons();
    };

    const undoText = () => {  // what the undo button would put back; null: nothing
      const now = (P.ps.resources && P.ps.resources.lyrics && P.ps.resources.lyrics.text) || '';
      if (!st.canUndo || (now !== st.after && now !== st.before)) return null;
      return now === st.after ? st.before : st.after;
    };
    const showButtons = () => {
      segBtns.forEach((b, i) => {
        b.classList.toggle('on', (i === 1) === st.english);
        b.setAttribute('aria-pressed', (i === 1) === st.english ? 'true' : 'false');
      });
      const over = !!reading && (reading.overSyllables || reading.overBytes);
      convBtn.textContent = tr(over ? 'web.panel_lyrics_to_romaji_fit' : 'web.panel_lyrics_to_romaji');
      convBtn.disabled = !reading || !reading.fitting;
      convBtn.classList.toggle('hidden', !st.english);
      applyBtn.classList.toggle('hidden', st.english);
      const u = undoText();
      undoBtn.classList.toggle('hidden', st.english || (!st.fromEn && u === null));
      undoBtn.textContent = st.fromEn ? tr('web.panel_lyrics_back_english')
        : tr(u === st.after ? 'web.panel_lyrics_redo' : 'web.panel_lyrics_undo');
      okEl.classList.toggle('hidden', !st.applied);
    };
    const setEnglish = (on) => {
      if (on === st.english) return;
      st.english = on;
      if (on) st.fromEn = false;
      st.applied = false;
      reading = null;
      pvSeq += 1;  // an answer still on its way is for the other field
      showField();
      inp.focus();
      schedulePreview(true);
    };
    const showField = () => {
      inp.value = st.english ? st.en : (st.fromEn ? st.rom : (ly.text || ''));
      inp.placeholder = tr(st.english ? 'web.panel_lyrics_ph_en' : 'web.panel_lyrics_ph');
      inp.maxLength = 383;
      chips.innerHTML = '';
      hlRow.classList.add('hidden');
      warn.classList.add('hidden');
      countEl.classList.remove('over');
      showButtons();
    };
    const convert = async () => {
      if (pvTimer) clearTimeout(pvTimer);
      await runEnglish();  // of what is in the field now
      if (!st.english || !reading || !reading.fitting) return;
      st.rom = reading.fitting;
      st.fromEn = true;
      st.english = false;
      reading = null;
      showField();
      inp.focus();
      schedulePreview(true);
    };
    convBtn.onclick = convert;
    undoBtn.onclick = async () => {
      if (st.fromEn) { setEnglish(true); return; }
      const t = undoText();
      if (t === null) return;
      inp.value = t;
      await submit(true);
    };

    const submit = async (undoing = false) => {
      const raw = inp.value || '';
      if (/[^\x20-\x7E\t]/.test(raw)) {
        P.lyricsErrors = tr('web.panel_lyrics_ascii_only');
        warn.textContent = P.lyricsErrors;
        warn.classList.remove('hidden');
        return;
      }
      const old = (P.ps.resources && P.ps.resources.lyrics && P.ps.resources.lyrics.text) || '';
      const was = { ...st };
      // Before the answer: the editor is built anew while it is awaited.
      if (undoing !== true && raw !== old) Object.assign(st, { before: old, after: raw, canUndo: true });
      if (st.fromEn) Object.assign(st, { okEn: st.en, okRom: raw });
      Object.assign(st, { base: raw, fromEn: false, applied: true });
      const res = await sendStructure({ action: 'lyrics', text: raw, loop: isLoop, reset: false });
      if (!res) Object.assign(st, was);
      showButtons();
      if (res) {
        if (Array.isArray(res.errors) && res.errors.length > 0) {
          P.lyricsErrors = tr('web.panel_lyrics_skip', [res.errors.join(', ')]);
        } else {
          P.lyricsErrors = '';
        }
        warn.textContent = P.lyricsErrors;
        warn.classList.toggle('hidden', !P.lyricsErrors);
        countEl.textContent = `${res.count || 0}/64`;
        renderChips(res.kana, res.romaji);
      }
    };

    endBtn.onclick = async () => {
      isLoop = !isLoop;
      endBtn.textContent = isLoop ? 'LOOP' : 'STOP';
      endBtn.classList.toggle('pri', isLoop);
      if (st.english || st.fromEn) {  // only LOOP / STOP: the lyrics of the patch stay
        await sendStructure({ action: 'lyrics', text: ly.text || '', loop: isLoop, reset: false });
        return;
      }
      await submit();
    };
    applyBtn.onclick = () => submit();
    inp.addEventListener('keydown', (e) => {
      if (e.key !== 'Enter' || e.isComposing) return;
      if (st.english) convert();
      else submit();
    });
    resetBtn.onclick = () => sendStructure({ action: 'lyrics', reset: true }, true);

    row.append(seg, inp, countEl, convBtn, undoBtn, applyBtn, endBtn, resetBtn, helpBtn);
    box.append(row, hlRow, chips, warn, okEl, guide);
    showButtons();
    if (st.english || st.fromEn) {
      if (st.english) showField();
      schedulePreview(true);
    }
    return box;
  }

  // v0.99.28: "Rand" dropdown button in each channel header (desktop & mobile).
  function buildRandChannelControl(ch, cp, cls) {
    const sel = document.createElement('select');
    sel.className = cls || 'ch-rand-sel';
    sel.title = tr('web.panel_rand_short');
    const ph = document.createElement('option');
    ph.value = '';
    ph.textContent = tr('web.panel_rand_short');
    sel.appendChild(ph);
    const sameEligible = cp.enabled && [0, 1, 2, 3, 8, 9, 10, 11].includes(cp.mode);
    const oSame = document.createElement('option');
    oSame.value = 'same';
    oSame.textContent = tr('web.panel_rand_same');
    oSame.disabled = !sameEligible;
    sel.appendChild(oSame);
    const oAny = document.createElement('option');
    oAny.value = 'any';
    oAny.textContent = tr('web.panel_rand_any');
    sel.appendChild(oAny);
    sel.value = '';
    sel.onchange = async () => {
      const v = sel.value;
      sel.value = '';
      if (!v) return;
      const keepMode = (v === 'same');
      const res = await sendStructure({ action: 'rand_channel', ch, keepMode });
      if (res && res.ok && P.deps && P.deps.showToast) {
        P.deps.showToast(tr('ch.randomized', [CH_NAMES[ch], res.modeName || '']));
      }
    };
    return sel;
  }

  // v0.99.24: "Copy to" dropdown button in each channel header (desktop & mobile).
  function buildCopyToControl(ch, cp, cls) {
    const sel = document.createElement('select');
    sel.className = cls || 'ch-copy-sel';
    sel.title = tr('web.panel_copy_to');
    sel.disabled = !cp.enabled;
    const ph = document.createElement('option');
    ph.value = '';
    ph.textContent = tr('web.panel_copy_short');
    sel.appendChild(ph);
    for (let dst = 0; dst < 3; ++dst) {
      if (dst === ch) continue;
      const o = document.createElement('option');
      o.value = String(dst);
      o.textContent = `→ CH ${CH_NAMES[dst]}`;
      sel.appendChild(o);
    }
    sel.onchange = async () => {
      const v = sel.value;
      sel.value = '';
      if (v === '') return;
      const dst = Number(v);
      const dstCh = P.ps && P.ps.channels && P.ps.channels[dst];
      if (dstCh && dstCh.enabled) {
        if (!window.confirm(tr('web.panel_copy_confirm', [CH_NAMES[ch], CH_NAMES[dst]]))) return;
      }
      const res = await sendStructure({ action: 'copy_channel', ch, dst });
      if (res && res.ok && P.deps && P.deps.showToast) {
        if (res.modSkipped > 0) {
          P.deps.showToast(tr('ch.copied_mod_full', [CH_NAMES[ch], CH_NAMES[dst], String(res.modSkipped)]));
        } else if (res.modCopied > 0) {
          P.deps.showToast(tr('ch.copied_mod', [CH_NAMES[ch], CH_NAMES[dst], String(res.modCopied)]));
        } else {
          P.deps.showToast(tr('ch.copied', [CH_NAMES[ch], CH_NAMES[dst]]));
        }
      }
    };
    return sel;
  }

  function addMatrixRoute() {
    if (!P.ps || !P.ps.matrix) return;
    const free = P.ps.matrix.find((m) => !m.assigned);
    if (!free) {
      P.deps.showToast(tr('web.panel_matrix_full'));
      return;
    }
    // Default useful route: LFO 1 (id 17) -> CH A LEVEL (id 1) or first non-None dest
    const lfo1 = (P.schema.modSources || []).find((s) => s.name === 'LFO 1');
    const dst1 = (P.ps.modDests || []).find((d) => d.id > 0);
    sendStructure({
      action: 'matrix_slot',
      slot: free.slot,
      source: lfo1 ? lfo1.id : 1,
      dest: dst1 ? dst1.id : 1,
      via: 0,
      sourceCc: 1,
      viaCc: 1,
      amount: 0.25,
      clear: false,
    });
  }

  function createMatrixEditorRow(slotObj) {
    const row = document.createElement('div');
    row.className = 'mrow-edit';

    const sources = P.schema.modSources || [];
    const dests = P.ps.modDests || [];
    const midiCcSrc = sources.find((s) => s.hasCc);
    const midiCcId = midiCcSrc ? midiCcSrc.id : -1;

    let srcId = slotObj.srcId || 0;
    let dstId = slotObj.dstId || 0;
    let viaId = slotObj.viaId || 0;
    let srcCc = slotObj.srcCc ?? 1;
    let viaCc = slotObj.viaCc ?? 1;

    const commitRoute = () => {
      sendStructure({
        action: 'matrix_slot',
        slot: slotObj.slot,
        source: srcId,
        dest: dstId,
        via: viaId,
        sourceCc: srcCc,
        viaCc: viaCc,
        amount: P.ps.matrix[slotObj.slot]?.amt ?? slotObj.amt ?? 0,
        clear: false,
      });
    };

    const makeSrcCell = (curId, curCc, onChangeId, onChangeCc) => {
      const cell = document.createElement('div');
      cell.className = 'mrow-cell';
      const sel = document.createElement('select');
      sel.className = 'mrow-sel';
      sources.forEach((s) => {
        const o = document.createElement('option');
        o.value = String(s.id);
        o.textContent = s.name;
        sel.appendChild(o);
      });
      sel.value = String(curId);
      const ccIn = document.createElement('input');
      ccIn.type = 'number'; ccIn.className = 'mrow-cc';
      ccIn.min = '0'; ccIn.max = '127';
      ccIn.value = String(curCc);
      ccIn.title = 'MIDI CC (0-127)';
      ccIn.classList.toggle('hidden', curId !== midiCcId);

      sel.onchange = () => {
        const nv = Number(sel.value);
        ccIn.classList.toggle('hidden', nv !== midiCcId);
        onChangeId(nv);
        commitRoute();
      };
      ccIn.onchange = () => {
        const c = Math.max(0, Math.min(127, Math.round(Number(ccIn.value) || 0)));
        ccIn.value = String(c);
        onChangeCc(c);
        commitRoute();
      };
      cell.append(sel, ccIn);
      return cell;
    };

    const srcCell = makeSrcCell(srcId, srcCc, (v) => { srcId = v; }, (c) => { srcCc = c; });

    const dstCell = document.createElement('div');
    dstCell.className = 'mrow-cell';
    const dstSel = document.createElement('select');
    dstSel.className = 'mrow-sel';
    let hasDst = false;
    dests.forEach((d) => {
      if (d.id === dstId) hasDst = true;
      const o = document.createElement('option');
      o.value = String(d.id);
      o.textContent = d.label;
      dstSel.appendChild(o);
    });
    if (!hasDst) {
      const o = document.createElement('option');
      o.value = String(dstId);
      o.textContent = slotObj.dst || `DEST ${dstId}`;
      dstSel.appendChild(o);
    }
    dstSel.value = String(dstId);
    dstSel.onchange = () => { dstId = Number(dstSel.value); commitRoute(); };
    dstCell.appendChild(dstSel);

    const viaCell = makeSrcCell(viaId, viaCc, (v) => { viaId = v; }, (c) => { viaCc = c; });

    // Reuse amount drag bar & live value readout
    const amtRow = createMatrixRow(slotObj);
    const bar = amtRow.querySelector('.mrow-bar');
    const valEl = amtRow.querySelector('.mrow-val');

    const delBtn = document.createElement('button');
    delBtn.type = 'button';
    delBtn.className = 'mrow-del';
    delBtn.textContent = '×';
    delBtn.title = tr('web.panel_matrix_del');
    delBtn.onclick = () => sendStructure({ action: 'matrix_slot', slot: slotObj.slot, clear: true });

    row.append(srcCell, dstCell, viaCell, bar, valEl, delBtn);
    return row;
  }

  function buildPatchCommonBar(compact) {
    const pc = P.ps.patchCommon || { voices: 8, maxVoices: 16, effectiveVoices: 8, monoMode: 1, gainDb: 0 };
    if (!compact) {
      // Spacious 3-card layout for Mobile KNOBS -> PATCH or Expand
      const grid = document.createElement('div');
      grid.className = 'pc-card-grid';

      const vDesc = { i: 0, k: 'voices', l: 'VOICES', kind: 'int', min: 1, max: 16, def: 8, scale: 'linear', unit: 'none' };
      const mDesc = { i: 1, k: 'mono_mode', l: 'MONO MODE', kind: 'enum', min: 0, max: 1, def: 0, scale: 'linear', unit: 'none', names: ['LEGATO', 'RETRIGGER'] };
      const gDesc = { i: 2, k: 'gain_db', l: 'PATCH GAIN', kind: 'float', min: -60, max: 12, def: 0, scale: 'linear', unit: 'db', step: 0.5, bigStep: 3 };

      const vCard = createParamControl(vDesc, { t: 'pc', i: 0 }, ACCENT_PATCH, { cardClass: 'kcard' });
      const capEl = document.createElement('div');
      capEl.className = 'pc-cap';
      const syncCap = () => {
        const cur = P.ps.patchCommon || pc;
        capEl.textContent = tr('web.panel_voices_cap', [cur.effectiveVoices, cur.maxVoices]);
        capEl.classList.toggle('warn', cur.voices > cur.maxVoices);
      };
      syncCap();
      registerBinding('pc:0', { update: syncCap });
      registerBinding('pc:3', { update: syncCap });
      registerBinding('pc:4', { update: syncCap });
      vCard.appendChild(capEl);

      grid.append(
        vCard,
        createParamControl(mDesc, { t: 'pc', i: 1 }, ACCENT_PATCH, { cardClass: 'kcard' }),
        createParamControl(gDesc, { t: 'pc', i: 2 }, ACCENT_PATCH, { cardClass: 'kcard' }),
      );
      return grid;
    }

    // Compact single-row bar for PC MOD card
    const bar = document.createElement('div');
    bar.className = 'patch-common-bar';

    const vWrap = document.createElement('span');
    vWrap.className = 'pc-field';
    const vLbl = document.createElement('span'); vLbl.className = 'pc-field-lbl'; vLbl.textContent = 'VOICES';
    const vSel = document.createElement('select'); vSel.className = 'pc-sel';
    for (let i = 1; i <= 16; ++i) {
      const o = document.createElement('option'); o.value = String(i); o.textContent = String(i);
      vSel.appendChild(o);
    }
    vSel.value = String(pc.voices);
    vSel.onchange = () => queueEdit({ t: 'pc', i: 0, v: Number(vSel.value) }, true);
    const cap = document.createElement('span'); cap.className = 'pc-cap';
    const syncCap = () => {
      const cur = P.ps.patchCommon || pc;
      vSel.value = String(cur.voices);
      cap.textContent = `(${cur.effectiveVoices}/${cur.maxVoices})`;
      cap.classList.toggle('warn', cur.voices > cur.maxVoices);
    };
    syncCap();
    registerBinding('pc:0', { update: syncCap });
    registerBinding('pc:3', { update: syncCap });
    registerBinding('pc:4', { update: syncCap });
    vWrap.append(vLbl, vSel, cap);

    const mWrap = document.createElement('span');
    mWrap.className = 'pc-field';
    const mLbl = document.createElement('span'); mLbl.className = 'pc-field-lbl'; mLbl.textContent = 'MONO';
    const mSel = document.createElement('select'); mSel.className = 'pc-sel';
    [['0', 'LEGATO'], ['1', 'RETRIG']].forEach(([val, txt]) => {
      const o = document.createElement('option'); o.value = val; o.textContent = txt; mSel.appendChild(o);
    });
    mSel.value = String(pc.monoMode);
    mSel.onchange = () => queueEdit({ t: 'pc', i: 1, v: Number(mSel.value) }, true);
    registerBinding('pc:1', { update: (v) => { mSel.value = String(Math.round(v)); } });
    mWrap.append(mLbl, mSel);

    const gWrap = document.createElement('span');
    gWrap.className = 'pc-field';
    const gLbl = document.createElement('span'); gLbl.className = 'pc-field-lbl'; gLbl.textContent = 'GAIN';
    const gIn = document.createElement('input');
    gIn.type = 'number'; gIn.className = 'pc-num';
    gIn.min = '-60'; gIn.max = '12'; gIn.step = '0.5';
    gIn.value = Number(pc.gainDb || 0).toFixed(1);
    gIn.onchange = () => {
      const gv = Math.max(-60, Math.min(12, Number(gIn.value) || 0));
      gIn.value = gv.toFixed(1);
      queueEdit({ t: 'pc', i: 2, v: gv }, true);
    };
    registerBinding('pc:2', { update: (v) => { if (document.activeElement !== gIn) gIn.value = Number(v).toFixed(1); } });
    const gUnit = document.createElement('span'); gUnit.className = 'pc-cap'; gUnit.textContent = 'dB';
    gWrap.append(gLbl, gIn, gUnit);

    bar.append(vWrap, mWrap, gWrap);
    return bar;
  }

  function buildStepPanel(compact) {
    const wrap = document.createElement('div');
    wrap.style.display = 'flex';
    wrap.style.flexDirection = 'column';
    wrap.style.gap = compact ? '5px' : '9px';

    // Top bar: SLOT 1..8, LEN, WRAP, RAND, CLEAR
    const top = document.createElement('div');
    top.className = 'perf-inline-row';

    const slotSel = document.createElement('select');
    slotSel.className = 'pc-sel';
    for (let i = 0; i < 8; ++i) {
      const o = document.createElement('option');
      o.value = String(i); o.textContent = `${tr('web.panel_step_slot')} ${i + 1}`;
      slotSel.appendChild(o);
    }
    slotSel.value = String(P.ps.perf.stepSlot ?? 0);
    slotSel.onchange = () => sendStructure({ action: 'step_slot', slot: Number(slotSel.value) });

    const lenLbl = document.createElement('span'); lenLbl.className = 'pfield-lbl'; lenLbl.textContent = 'LEN';
    const lenSel = document.createElement('select'); lenSel.className = 'pc-sel';
    for (let i = 1; i <= 16; ++i) {
      const o = document.createElement('option'); o.value = String(i); o.textContent = String(i);
      lenSel.appendChild(o);
    }
    lenSel.value = String(Math.round(P.ps.perf.arp[11] || 16));
    lenSel.onchange = () => queueEdit({ t: 'arp', i: 11, v: Number(lenSel.value) }, true);
    registerBinding('arp:11', {
      update: (v) => {
        const ln = Math.round(v);
        lenSel.value = String(ln);
        wrap.querySelectorAll('.step-cell').forEach((el) => el.classList.toggle('out', Number(el.dataset.step) >= ln));
      },
    });

    const wrapSel = document.createElement('select'); wrapSel.className = 'pc-sel';
    (P.schema.stepMeta?.wraps || ['REST', 'WRAP', 'OCTAVE']).forEach((wName, wi) => {
      const o = document.createElement('option'); o.value = String(wi); o.textContent = wName;
      wrapSel.appendChild(o);
    });
    wrapSel.value = String(Math.round(P.ps.perf.arp[12] || 0));
    wrapSel.onchange = () => queueEdit({ t: 'arp', i: 12, v: Number(wrapSel.value) }, true);
    registerBinding('arp:12', { update: (v) => { wrapSel.value = String(Math.round(v)); } });

    const presetSel = document.createElement('select');
    presetSel.className = 'pc-sel step-preset-sel';
    const pPh = document.createElement('option');
    pPh.value = '';
    pPh.textContent = tr('web.panel_step_preset');
    presetSel.appendChild(pPh);
    (P.schema.stepMeta?.presets || []).forEach((pName, pi) => {
      const o = document.createElement('option');
      o.value = String(pi);
      o.textContent = `${String(pi + 1).padStart(2, '0')} ${pName}`;
      presetSel.appendChild(o);
    });
    presetSel.onchange = () => {
      const v = presetSel.value;
      presetSel.value = '';
      if (v === '') return;
      replaceStep({ action: 'step_preset', index: Number(v) },
        (res) => P.deps.showToast(tr(res.to_step ? 'perf.preset_to_step' : 'perf.preset_loaded', [res.name || ''])));
    };

    const randBtn = document.createElement('button');
    randBtn.type = 'button'; randBtn.className = 'mini-pill'; randBtn.textContent = tr('web.panel_step_rand');
    randBtn.onclick = () => replaceStep({ action: 'step_rand' });

    const clrBtn = document.createElement('button');
    clrBtn.type = 'button'; clrBtn.className = 'mini-pill'; clrBtn.textContent = tr('web.panel_step_clear');
    clrBtn.onclick = () => sendStructure({ action: 'step_clear' });

    top.append(slotSel, presetSel, lenLbl, lenSel, wrapSel, randBtn, clrBtn);
    wrap.appendChild(top);

    // 16-step clickable grid (click selects step for NOTE/OCT/VEL/GATE; double-click toggles ON/REST)
    const grid = document.createElement('div');
    grid.className = compact ? 'step-grid-16' : 'knobs-step-mobile';
    const detail = document.createElement('div');
    detail.className = 'step-detail-bar';

    const renderDetail = () => {
      const s = Math.max(0, Math.min(15, P.selStep));
      const st = P.ps.perf.steps[s] || [0, 0, 100, 80];
      detail.innerHTML = '';

      // NOTE (0=REST, 1..8)
      const nBox = document.createElement('div'); nBox.className = 'step-field';
      nBox.innerHTML = `<label>ST ${s + 1} · NOTE</label>`;
      const nSel = document.createElement('select');
      const rOpt = document.createElement('option'); rOpt.value = '0'; rOpt.textContent = tr('web.panel_step_rest');
      nSel.appendChild(rOpt);
      for (let n = 1; n <= 8; ++n) {
        const o = document.createElement('option'); o.value = String(n); o.textContent = `NOTE ${n}`;
        nSel.appendChild(o);
      }
      nSel.value = String(st[0]);
      nSel.onchange = () => queueEdit({ t: 'st', u: s, i: 0, v: Number(nSel.value) }, true);
      registerBinding(makeEditKey({ t: 'st', u: s, i: 0 }), { update: (v) => { nSel.value = String(Math.round(v)); } });
      nBox.appendChild(nSel);

      // OCT (-2..+2)
      const oBox = document.createElement('div'); oBox.className = 'step-field';
      oBox.innerHTML = `<label>OCT</label>`;
      const oSel = document.createElement('select');
      for (let oc = -2; oc <= 2; ++oc) {
        const o = document.createElement('option'); o.value = String(oc); o.textContent = oc > 0 ? `+${oc}` : String(oc);
        oSel.appendChild(o);
      }
      oSel.value = String(st[1]);
      oSel.onchange = () => queueEdit({ t: 'st', u: s, i: 1, v: Number(oSel.value) }, true);
      registerBinding(makeEditKey({ t: 'st', u: s, i: 1 }), { update: (v) => { oSel.value = String(Math.round(v)); } });
      oBox.appendChild(oSel);

      // VEL (1..127)
      const vBox = document.createElement('div'); vBox.className = 'step-field';
      vBox.innerHTML = `<label>VEL</label>`;
      const vIn = document.createElement('input');
      vIn.type = 'number'; vIn.min = '1'; vIn.max = '127'; vIn.value = String(st[2]);
      vIn.onchange = () => {
        const vv = Math.max(1, Math.min(127, Math.round(Number(vIn.value) || 100)));
        vIn.value = String(vv);
        queueEdit({ t: 'st', u: s, i: 2, v: vv }, true);
      };
      registerBinding(makeEditKey({ t: 'st', u: s, i: 2 }), { update: (v) => { if (document.activeElement !== vIn) vIn.value = String(Math.round(v)); } });
      vBox.appendChild(vIn);

      // GATE (10..200%)
      const gBox = document.createElement('div'); gBox.className = 'step-field';
      gBox.innerHTML = `<label>GATE %</label>`;
      const gIn = document.createElement('input');
      gIn.type = 'number'; gIn.min = '10'; gIn.max = '200'; gIn.step = '5'; gIn.value = String(st[3]);
      gIn.onchange = () => {
        const gv = Math.max(10, Math.min(200, Math.round(Number(gIn.value) || 80)));
        gIn.value = String(gv);
        queueEdit({ t: 'st', u: s, i: 3, v: gv }, true);
      };
      registerBinding(makeEditKey({ t: 'st', u: s, i: 3 }), { update: (v) => { if (document.activeElement !== gIn) gIn.value = String(Math.round(v)); } });
      gBox.appendChild(gIn);

      // TIE (v0.99.28)
      const tBox = document.createElement('div'); tBox.className = 'step-field';
      tBox.innerHTML = `<label>${tr('web.panel_step_tie')}</label>`;
      const tBtn = document.createElement('button');
      tBtn.type = 'button';
      const syncTieBtn = (tv) => {
        const on = tv >= 0.5;
        tBtn.className = 'step-tie-btn' + (on ? ' on' : '');
        tBtn.textContent = on ? 'ON' : 'OFF';
      };
      syncTieBtn(st[4] ?? 0);
      tBtn.onclick = () => {
        const cur = (P.ps.perf.steps[s]?.[4] ?? 0) >= 0.5 ? 1 : 0;
        queueEdit({ t: 'st', u: s, i: 4, v: cur ? 0 : 1 }, true);
      };
      registerBinding(makeEditKey({ t: 'st', u: s, i: 4 }), { update: syncTieBtn });
      tBox.appendChild(tBtn);

      // PROB (0..100%, v0.99.28)
      const pBox = document.createElement('div'); pBox.className = 'step-field';
      pBox.innerHTML = `<label>${tr('web.panel_step_prob')}</label>`;
      const pIn = document.createElement('input');
      pIn.type = 'number'; pIn.min = '0'; pIn.max = '100'; pIn.step = '5'; pIn.value = String(st[5] ?? 100);
      pIn.onchange = () => {
        const raw = Number(pIn.value);
        const pv = Math.max(0, Math.min(100, Number.isFinite(raw) ? Math.round(raw) : 100));
        pIn.value = String(pv);
        queueEdit({ t: 'st', u: s, i: 5, v: pv }, true);
      };
      registerBinding(makeEditKey({ t: 'st', u: s, i: 5 }), { update: (v) => { if (document.activeElement !== pIn) pIn.value = String(Math.round(v)); } });
      pBox.appendChild(pIn);

      detail.append(nBox, oBox, vBox, gBox, tBox, pBox);
    };

    for (let s = 0; s < 16; ++s) {
      const cell = document.createElement('button');
      cell.type = 'button';
      cell.className = 'step-cell' + (s === P.selStep ? ' sel' : '');
      cell.dataset.step = String(s);
      const updateCell = (nv) => {
        const stRow = P.ps.perf.steps[s] || [0, 0, 100, 80, 0, 100];
        const on = nv > 0;
        const tied = on && (stRow[4] ?? 0) >= 0.5;
        const prob = stRow[5] ?? 100;
        const ln = Math.round(P.ps.perf.arp[11] || 16);
        cell.classList.toggle('on', on);
        cell.classList.toggle('tied', tied);
        cell.classList.toggle('out', s >= ln);
        cell.classList.toggle('now', P.lastStepPos === s);
        if (on && s < ln) {
          cell.style.opacity = String((0.35 + 0.65 * Math.max(0, Math.min(100, prob)) / 100).toFixed(2));
        } else {
          cell.style.opacity = '';
        }
        if (compact) {
          cell.textContent = on ? (String(Math.round(nv)) + (tied ? '⁀' : '')) : '';
          cell.style.fontSize = '8.5px';
          cell.style.fontWeight = '700';
          cell.style.color = on ? themePal().vizBg : themePal().text3;
        } else {
          const oct = stRow[1];
          const octTxt = oct ? (oct > 0 ? `+${oct}` : String(oct)) : '';
          const pTxt = prob < 100 ? ` ${prob}%` : '';
          const tTxt = tied ? ' ~' : '';
          cell.textContent = on ? `${s + 1} · N${Math.round(nv)}${octTxt}${tTxt}${pTxt}` : `${s + 1} · —`;
        }
      };
      cell.onclick = () => {
        if (P.selStep === s) {
          // Second click on already-selected step toggles ON/REST quickly
          const cur = P.ps.perf.steps[s][0];
          queueEdit({ t: 'st', u: s, i: 0, v: cur > 0 ? 0 : 1 }, true);
        } else {
          P.selStep = s;
          grid.querySelectorAll('.step-cell').forEach((el) => el.classList.toggle('sel', Number(el.dataset.step) === s));
          renderDetail();
        }
      };
      updateCell(P.ps.perf.steps[s][0]);
      registerBinding(makeEditKey({ t: 'st', u: s, i: 0 }), { update: updateCell });
      registerBinding(makeEditKey({ t: 'st', u: s, i: 1 }), { update: () => updateCell(P.ps.perf.steps[s][0]) });
      registerBinding(makeEditKey({ t: 'st', u: s, i: 4 }), { update: () => updateCell(P.ps.perf.steps[s][0]) });
      registerBinding(makeEditKey({ t: 'st', u: s, i: 5 }), { update: () => updateCell(P.ps.perf.steps[s][0]) });
      grid.appendChild(cell);
    }

    renderDetail();
    wrap.append(grid, detail);
    return wrap;
  }

  function buildKeyPanel(compact) {
    const k = P.ps.perf.key || {};
    const km = P.schema.keyMeta || {};
    const wrap = document.createElement('div');
    wrap.style.display = 'flex';
    wrap.style.flexDirection = 'column';
    wrap.style.gap = compact ? '4px' : '8px';

    const grid = document.createElement('div');
    grid.className = compact ? 'perf-form-grid cols-4' : 'perf-form-grid';

    const fieldEls = {};
    const syncDim = () => {
      const ck = P.ps.perf.key || {};
      const chordOn = (ck.chord || 0) !== 0;
      if (fieldEls.rows) fieldEls.rows.classList.toggle('dim', ck.lock !== 2);
      if (fieldEls.notes) fieldEls.notes.classList.toggle('dim', ck.chord !== 1);
      if (fieldEls.type) fieldEls.type.classList.toggle('dim', ck.chord !== 2);
      if (fieldEls.voicing) fieldEls.voicing.classList.toggle('dim', !chordOn);
      if (fieldEls.voiceLeading) fieldEls.voiceLeading.classList.toggle('dim', !chordOn);
      if (fieldEls.strumMs) fieldEls.strumMs.classList.toggle('dim', !chordOn);
      if (fieldEls.strumDir) fieldEls.strumDir.classList.toggle('dim', !chordOn || !ck.strumMs);
    };

    const addSel = (name, label, fieldIdx, opts, curVal, valMap) => {
      const f = document.createElement('div');
      f.className = 'pfield';
      const l = document.createElement('span'); l.className = 'pfield-lbl'; l.textContent = label;
      const sel = document.createElement('select'); sel.className = 'pfield-sel';
      opts.forEach((txt, idx) => {
        const o = document.createElement('option');
        o.value = String(valMap ? valMap[idx] : idx);
        o.textContent = txt;
        sel.appendChild(o);
      });
      sel.value = String(curVal ?? (valMap ? valMap[0] : 0));
      sel.onchange = () => { queueEdit({ t: 'key', i: fieldIdx, v: Number(sel.value) }, true); syncDim(); };
      registerBinding(`key:${fieldIdx}`, { update: (v) => { sel.value = String(Math.round(v)); syncDim(); } });
      f.append(l, sel);
      fieldEls[name] = f;
      grid.appendChild(f);
    };

    addSel('lock', 'SCALE LOCK', 0, km.locks || ['OFF', 'SNAP', 'MAP'], k.lock);
    addSel('rows', 'ROWS', 1, km.rows || ['CONTINUE', 'OCTAVE'], k.rows);
    addSel('root', 'ROOT', 2, km.roots || ['C'], k.root);

    // SCALE grouped by category
    {
      const f = document.createElement('div'); f.className = 'pfield';
      const l = document.createElement('span'); l.className = 'pfield-lbl'; l.textContent = 'SCALE';
      const sel = document.createElement('select'); sel.className = 'pfield-sel';
      const cats = P.schema.scaleCategories || [];
      const scales = P.schema.scales || [];
      cats.forEach((catName, ci) => {
        const ogEl = document.createElement('optgroup');
        ogEl.label = catName;
        scales.filter((sc) => sc.cat === ci).forEach((sc) => {
          const o = document.createElement('option');
          o.value = String(sc.id);
          o.textContent = compact ? sc.abbr : `${sc.name}`;
          ogEl.appendChild(o);
        });
        sel.appendChild(ogEl);
      });
      sel.value = String(k.scale ?? 0);
      sel.onchange = () => queueEdit({ t: 'key', i: 3, v: Number(sel.value) }, true);
      registerBinding('key:3', { update: (v) => { sel.value = String(Math.round(v)); } });
      f.append(l, sel);
      fieldEls.scale = f;
      grid.appendChild(f);
    }

    addSel('chord', 'CHORD', 4, km.chords || ['OFF', 'DIATONIC', 'FIXED', 'MEMORY'], k.chord);
    addSel('notes', 'NOTES', 5, km.notes || ['3 TRIAD', '4 7TH', '5 9TH'], k.notes || 3, [3, 4, 5]);
    addSel('type', 'TYPE', 6, km.chordTypes || ['MAJ'], k.type);
    addSel('voicing', 'VOICING', 7, km.voicings || ['CLOSE'], k.voicing);
    addSel('voiceLeading', 'V.LEAD', 8, ['OFF', 'ON'], k.voiceLeading ? 1 : 0);

    // STRUM MS
    {
      const f = document.createElement('div'); f.className = 'pfield';
      const l = document.createElement('span'); l.className = 'pfield-lbl'; l.textContent = 'STRUM MS';
      const inp = document.createElement('input');
      inp.type = 'number'; inp.className = 'pfield-num';
      inp.min = '0'; inp.max = String(km.strumMaxMs || 100); inp.step = '5';
      inp.value = String(k.strumMs ?? 0);
      inp.onchange = () => {
        const sv = Math.max(0, Math.min(km.strumMaxMs || 100, Math.round(Number(inp.value) || 0)));
        inp.value = String(sv);
        queueEdit({ t: 'key', i: 9, v: sv }, true);
        syncDim();
      };
      registerBinding('key:9', { update: (v) => { if (document.activeElement !== inp) inp.value = String(Math.round(v)); syncDim(); } });
      f.append(l, inp);
      fieldEls.strumMs = f;
      grid.appendChild(f);
    }

    addSel('strumDir', 'STRUM DIR', 10, km.strumDirs || ['UP', 'DOWN'], k.strumDir);
    syncDim();
    wrap.appendChild(grid);
    return wrap;
  }

  function buildTapePanel(compact) {
    const t = P.ps.perf.tape || { mode: 0, stopMs: 500, startMs: 200, curve: 50, held: 0 };
    const tm = P.schema.tapeMeta || { modes: ['STOP', 'BRAKE', 'SPINBACK'], minMs: 50, maxMs: 4000 };
    const wrap = document.createElement('div');
    wrap.style.display = 'flex';
    wrap.style.flexDirection = 'column';
    wrap.style.gap = compact ? '6px' : '9px';

    const grid = document.createElement('div');
    grid.className = 'perf-form-grid cols-2';

    const addNum = (label, fieldIdx, min, max, step, val) => {
      const f = document.createElement('div'); f.className = 'pfield';
      const l = document.createElement('span'); l.className = 'pfield-lbl'; l.textContent = label;
      const inp = document.createElement('input');
      inp.type = 'number'; inp.className = 'pfield-num';
      inp.min = String(min); inp.max = String(max); inp.step = String(step);
      inp.value = String(val);
      inp.onchange = () => {
        const nv = Math.max(min, Math.min(max, Math.round(Number(inp.value) || 0)));
        inp.value = String(nv);
        queueEdit({ t: 'tape', i: fieldIdx, v: nv }, true);
      };
      registerBinding(`tape:${fieldIdx}`, { update: (v) => { if (document.activeElement !== inp) inp.value = String(Math.round(v)); } });
      f.append(l, inp);
      grid.appendChild(f);
    };

    // MODE
    {
      const f = document.createElement('div'); f.className = 'pfield';
      const l = document.createElement('span'); l.className = 'pfield-lbl'; l.textContent = 'MODE';
      const sel = document.createElement('select'); sel.className = 'pfield-sel';
      tm.modes.forEach((nm, idx) => { const o = document.createElement('option'); o.value = String(idx); o.textContent = nm; sel.appendChild(o); });
      sel.value = String(t.mode ?? 0);
      sel.onchange = () => queueEdit({ t: 'tape', i: 0, v: Number(sel.value) }, true);
      registerBinding('tape:0', { update: (v) => { sel.value = String(Math.round(v)); } });
      f.append(l, sel);
      grid.appendChild(f);
    }
    addNum('STOP MS', 1, tm.minMs || 50, tm.maxMs || 4000, 10, t.stopMs ?? 500);
    addNum('START MS', 2, 0, tm.maxMs || 4000, 10, t.startMs ?? 200);
    addNum('CURVE %', 3, 0, 100, 1, t.curve ?? 50);
    wrap.appendChild(grid);

    // Interactive TAPE STOP Hold button + live speed meter
    const actRow = document.createElement('div');
    actRow.className = 'tape-btn-row';
    const holdBtn = document.createElement('button');
    holdBtn.type = 'button';
    holdBtn.className = 'tape-hold-btn' + (t.held ? ' held' : '');
    holdBtn.textContent = tr('web.panel_tape_hold');
    const setHeld = (on) => {
      holdBtn.classList.toggle('held', on);
      sendStructure({ action: 'tape_hold', held: on }, true);
    };
    holdBtn.addEventListener('pointerdown', (e) => { e.preventDefault(); holdBtn.setPointerCapture(e.pointerId); setHeld(true); });
    holdBtn.addEventListener('pointerup', () => setHeld(false));
    holdBtn.addEventListener('pointercancel', () => setHeld(false));

    const spdTrack = document.createElement('div');
    spdTrack.className = 'tape-speed-bar';
    const spdFill = document.createElement('div');
    spdFill.className = 'tape-speed-fill';
    spdTrack.appendChild(spdFill);
    actRow.append(holdBtn, spdTrack);
    wrap.appendChild(actRow);
    return wrap;
  }

  function buildLoopPanel(compact) {
    const l = P.ps.perf.loop || { source: 0, length: 1, quantize: 1, feedback: 100, level: 100, mute: 0, click: 0, clickLevel: 50, countIn: 0 };
    const lm = P.schema.loopMeta || {};
    const wrap = document.createElement('div');
    wrap.style.display = 'flex';
    wrap.style.flexDirection = 'column';
    wrap.style.gap = compact ? '5px' : '9px';

    // Transport buttons
    const cmdRow = document.createElement('div');
    cmdRow.className = 'loop-cmd-row';
    const mkCmd = (label, cmd, cls) => {
      const b = document.createElement('button');
      b.type = 'button';
      b.className = 'loop-cmd-btn' + (cls ? ` ${cls}` : '');
      b.textContent = label;
      b.onclick = async () => {
        const res = await sendStructure({ action: 'loop_cmd', cmd }, true);
        if (res && res.notice) P.deps.showToast(res.notice);
      };
      return b;
    };
    cmdRow.append(
      mkCmd(tr('web.panel_loop_rec'), 'trigger', 'rec'),
      mkCmd(tr('web.panel_loop_play'), 'play_stop', 'play'),
      mkCmd(tr('web.panel_loop_undo'), 'undo', ''),
      mkCmd(tr('web.panel_loop_clear'), 'clear', ''),
    );
    wrap.appendChild(cmdRow);

    // Status badge + progress bar
    const stRow = document.createElement('div');
    stRow.className = 'tape-btn-row';
    const badge = document.createElement('span');
    badge.className = 'loop-status-badge';
    badge.textContent = 'EMPTY';
    const pTrack = document.createElement('div'); pTrack.className = 'loop-prog-bar';
    const pFill = document.createElement('div'); pFill.className = 'loop-prog-fill';
    pTrack.appendChild(pFill);
    stRow.append(badge, pTrack);
    wrap.appendChild(stRow);

    // Settings grid
    const grid = document.createElement('div');
    grid.className = compact ? 'perf-form-grid cols-4' : 'perf-form-grid';
    const addSel = (label, fieldIdx, opts, cur) => {
      const f = document.createElement('div'); f.className = 'pfield';
      const ll = document.createElement('span'); ll.className = 'pfield-lbl'; ll.textContent = label;
      const sel = document.createElement('select'); sel.className = 'pfield-sel';
      (opts || []).forEach((nm, idx) => { const o = document.createElement('option'); o.value = String(idx); o.textContent = nm; sel.appendChild(o); });
      sel.value = String(cur ?? 0);
      sel.onchange = () => queueEdit({ t: 'loop', i: fieldIdx, v: Number(sel.value) }, true);
      registerBinding(`loop:${fieldIdx}`, { update: (v) => { sel.value = String(Math.round(v)); } });
      f.append(ll, sel);
      grid.appendChild(f);
    };
    const addNum = (label, fieldIdx, cur) => {
      const f = document.createElement('div'); f.className = 'pfield';
      const ll = document.createElement('span'); ll.className = 'pfield-lbl'; ll.textContent = label;
      const inp = document.createElement('input');
      inp.type = 'number'; inp.className = 'pfield-num'; inp.min = '0'; inp.max = '100'; inp.step = '5';
      inp.value = String(cur ?? 100);
      inp.onchange = () => {
        const nv = Math.max(0, Math.min(100, Math.round(Number(inp.value) || 0)));
        inp.value = String(nv);
        queueEdit({ t: 'loop', i: fieldIdx, v: nv }, true);
      };
      registerBinding(`loop:${fieldIdx}`, { update: (v) => { if (document.activeElement !== inp) inp.value = String(Math.round(v)); } });
      f.append(ll, inp);
      grid.appendChild(f);
    };

    addSel('SOURCE', 0, lm.sources || ['SYNTH', 'MIC', 'SYNTH+MIC'], l.source);
    addSel('LENGTH', 1, lm.lengths || ['1 BAR', '2 BARS', '4 BARS', '8 BARS', 'FREE'], l.length);
    addSel('QUANTIZE', 2, lm.quantizes || ['OFF', 'BEAT', 'BAR'], l.quantize);
    addNum('FEEDBACK %', 3, l.feedback);
    addNum('LEVEL %', 4, l.level);
    addSel('MUTE', 5, ['OFF', 'ON'], l.mute ? 1 : 0);
    addSel('CLICK', 6, lm.clicks || ['OFF', 'REC', 'ON'], l.click);
    addSel('COUNT-IN', 8, lm.countIns || ['OFF', '1 BAR'], l.countIn);
    if (!compact) addNum('CLICK LVL %', 7, l.clickLevel);
    wrap.appendChild(grid);
    return wrap;
  }

  // --- PC 1-Screen PANEL Rendering ------------------------------------------

  function renderPcPanel() {
    const chWrap = $('panelChannels');
    const modCard = $('panelModCard');
    const perfCard = $('panelPerfCard');
    const fxCard = $('panelFxCard');
    if (!chWrap || !P.schema || !P.ps) return;

    chWrap.innerHTML = '';
    modCard.innerHTML = '';
    perfCard.innerHTML = '';
    fxCard.innerHTML = '';

    // 1) Channels A / B / C
    for (let ch = 0; ch < 3; ++ch) {
      const cp = P.ps.channels[ch];
      const col = CH_COLORS[ch];
      const strip = document.createElement('div');
      strip.className = `ch-strip ch-${ch}` + (cp.enabled ? '' : ' is-off') + (cp.mute ? ' is-muted' : '');

      // Left column: Channel badge (enable toggle) + MUTE
      const idCol = document.createElement('div');
      idCol.className = 'ch-id-col';
      const badge = document.createElement('button');
      badge.type = 'button';
      badge.className = 'ch-badge' + (cp.enabled ? '' : ' off');
      badge.textContent = CH_NAMES[ch];
      badge.title = cp.enabled ? tr('web.panel_ch_disable', [CH_NAMES[ch]]) : tr('web.panel_ch_enable', [CH_NAMES[ch]]);
      badge.onclick = () => sendStructure({ action: 'channel_mode', ch, enabled: !cp.enabled, mode: cp.mode });

      const muteBtn = document.createElement('button');
      muteBtn.type = 'button';
      muteBtn.className = 'ch-mute-btn' + (cp.mute ? ' on' : '');
      muteBtn.innerHTML = `MUTE<span class="mdot"></span>`;
      const muteKey = makeEditKey({ t: 'mu', ch });
      muteBtn.onclick = () => queueEdit({ t: 'mu', ch, v: P.ps.channels[ch].mute ? 0 : 1 }, true);
      registerBinding(muteKey, {
        update: (v) => {
          const on = v >= 0.5;
          muteBtn.classList.toggle('on', on);
          strip.classList.toggle('is-muted', on);
        },
      });
      const copySel = buildCopyToControl(ch, cp, 'ch-copy-sel');
      const randSel = buildRandChannelControl(ch, cp, 'ch-rand-sel');
      idCol.append(badge, muteBtn, randSel, copySel);
      strip.appendChild(idCol);

      // SOURCE Block
      const srcBlk = document.createElement('div');
      srcBlk.className = 'pblock';
      const srcHead = document.createElement('div');
      srcHead.className = 'pblock-head';
      const srcKicker = document.createElement('span');
      srcKicker.className = 'pblock-kicker';
      srcKicker.textContent = 'SOURCE';
      const srcSel = document.createElement('select');
      srcSel.className = 'pblock-sel';
      const offOpt = document.createElement('option');
      offOpt.value = '-1'; offOpt.textContent = 'OFF';
      srcSel.appendChild(offOpt);
      modesAsShown().forEach((m) => {
        const o = document.createElement('option');
        o.value = String(m.id); o.textContent = m.name;
        srcSel.appendChild(o);
      });
      srcSel.value = cp.enabled ? String(cp.mode) : '-1';
      srcSel.onchange = () => {
        const v = Number(srcSel.value);
        if (v < 0) sendStructure({ action: 'channel_mode', ch, enabled: false, mode: cp.mode });
        else sendStructure({ action: 'channel_mode', ch, enabled: true, mode: v });
      };
      const srcMore = document.createElement('button');
      srcMore.type = 'button';
      srcMore.className = 'pblock-more';
      srcMore.textContent = '…';
      srcMore.title = tr('web.panel_expand_all');
      srcMore.onclick = () => openExpand('source', { ch, groupIdx: 0 });
      srcHead.append(srcKicker, srcSel, srcMore);
      srcBlk.appendChild(srcHead);

      if (!cp.enabled) {
        const offMsg = document.createElement('div');
        offMsg.className = 'pblock-off-msg';
        offMsg.textContent = 'OFF';
        srcBlk.appendChild(offMsg);
      } else {
        const body = document.createElement('div');
        body.className = 'pblock-body';
        const vizWrap = document.createElement('div');
        vizWrap.className = 'mini-viz-wrap viz-source';
        vizWrap.title = tr('web.panel_click_expand');
        const cv = document.createElement('canvas');
        const hint = document.createElement('span');
        hint.className = 'mini-viz-hint';
        hint.textContent = '⤢';
        vizWrap.append(cv, hint);
        linkVizEditor(vizWrap, ch, -1, () => openExpand('source', { ch, groupIdx: 0 }));
        P.vizUpdaters.push(sourceViz(cv, ch));

        const mSchema = P.schema.modes[cp.mode];
        const kgrid = document.createElement('div');
        kgrid.className = 'knob-row-pc cols-4';
        const pLabels = mSchema.primaryLabels || {};
        mSchema.primary.slice(0, 8).forEach((pIdx) => {
          const d = mSchema.params[pIdx];
          if (!d) return;
          kgrid.appendChild(createParamControl(d, { t: 'm', ch, i: pIdx }, col, {
            labelOverride: pLabels[String(pIdx)] || null,
          }));
        });
        body.append(vizWrap, kgrid);
        srcBlk.appendChild(body);
        const matBar = buildMaterialAssignBar(ch, col, -1, { compact: true });
        if (matBar) srcBlk.appendChild(matBar);
      }
      strip.appendChild(srcBlk);

      // SLOT 1 & SLOT 2 Blocks
      for (let sl = 0; sl < 2; ++sl) {
        const sp = cp.slots[sl];
        const slBlk = document.createElement('div');
        slBlk.className = 'pblock';
        const slHead = document.createElement('div');
        slHead.className = 'pblock-head';
        const slKicker = document.createElement('span');
        slKicker.className = 'pblock-kicker';
        slKicker.textContent = `SLOT ${sl + 1}`;
        const slSel = document.createElement('select');
        slSel.className = 'pblock-sel';
        P.schema.slots.forEach((s) => {
          const o = document.createElement('option');
          o.value = String(s.id); o.textContent = s.name;
          slSel.appendChild(o);
        });
        slSel.value = String(sp.type);
        slSel.onchange = () => sendStructure({ action: 'slot_type', ch, slot: sl, type: Number(slSel.value) });
        slHead.append(slKicker, slSel);
        if (sl === 0) {
          const swapBtn = document.createElement('button');
          swapBtn.type = 'button';
          swapBtn.className = 'pblock-swap';
          swapBtn.textContent = '⇄';
          swapBtn.title = tr('web.panel_slot_swap');
          swapBtn.onclick = () => sendStructure({ action: 'slot_swap', ch });
          slHead.appendChild(swapBtn);
        }
        if (sp.type > 0) {
          const slMore = document.createElement('button');
          slMore.type = 'button';
          slMore.className = 'pblock-more';
          slMore.textContent = '…';
          slMore.onclick = () => openExpand('slot', { ch, slot: sl });
          slHead.appendChild(slMore);
        }
        slBlk.appendChild(slHead);

        if (sp.type === 0) {
          const offMsg = document.createElement('div');
          offMsg.className = 'pblock-off-msg';
          offMsg.textContent = 'OFF';
          slBlk.appendChild(offMsg);
        } else {
          const body = document.createElement('div');
          body.className = 'pblock-body';
          if (sl === 0) {
            const vizWrap = document.createElement('div');
            vizWrap.className = 'mini-viz-wrap viz-slot';
            vizWrap.title = tr('web.panel_click_expand');
            const cv = document.createElement('canvas');
            const hint = document.createElement('span');
            hint.className = 'mini-viz-hint';
            hint.textContent = '⤢';
            vizWrap.append(cv, hint);
            linkVizEditor(vizWrap, ch, sl, () => openExpand('slot', { ch, slot: sl }));
            P.vizUpdaters.push(() => drawSlotViz(cv, ch, sl));
            body.appendChild(vizWrap);
          }
          const sSchema = P.schema.slots[sp.type];
          const kgrid = document.createElement('div');
          kgrid.className = 'knob-row-pc cols-2';
          sSchema.primary.slice(0, 4).forEach((pIdx) => {
            const d = sSchema.params[pIdx];
            if (!d || !ruleVisible(sSchema.rules, pIdx, sp.params)) return;  // v0.99.7
            kgrid.appendChild(createParamControl(slotParamDesc(sSchema, d, sp), { t: 's', ch, sl, i: pIdx }, col, {
              onChange: () => { if (sSchema.rules && sSchema.rules.some((r) => r.dep === pIdx)) renderPanelViews(); },
            }));
          });
          body.appendChild(kgrid);
          slBlk.appendChild(body);
          const smBar = buildMaterialAssignBar(ch, col, sl, { compact: true, narrow: sl === 1 });
          if (smBar) slBlk.appendChild(smBar);
        }
        strip.appendChild(slBlk);
      }

      // AMP Block
      const ampBlk = document.createElement('div');
      ampBlk.className = 'pblock';
      const ampHead = document.createElement('div');
      ampHead.className = 'pblock-head';
      const ampKicker = document.createElement('span');
      ampKicker.className = 'pblock-kicker';
      ampKicker.textContent = 'AMP';
      const spChip = document.createElement('button');
      spChip.type = 'button';
      const spTxt = splitSummaryText(cp.split);
      spChip.className = 'split-chip' + (spTxt === 'ALL' ? '' : ' active');
      spChip.style.setProperty('--chip-col', col);
      spChip.textContent = spTxt;
      spChip.title = tr('web.panel_split_title');
      spChip.onclick = () => {
        P.splitOpen = true;
        renderPcSplitCard();
        const sc = $('panelSplitCard');
        if (sc) sc.scrollIntoView({ behavior: 'smooth', block: 'nearest' });
      };
      const updateChip = () => {
        const txt = splitSummaryText(P.ps.channels[ch]?.split);
        spChip.textContent = txt;
        spChip.classList.toggle('active', txt !== 'ALL');
      };
      for (let si = 0; si < 10; ++si) registerBinding(`sp:${ch}:${si}`, { update: updateChip });
      const ampMore = document.createElement('button');
      ampMore.type = 'button';
      ampMore.className = 'pblock-more';
      ampMore.textContent = '…';
      ampMore.onclick = () => openExpand('amp', { ch });
      ampHead.append(ampKicker, spChip, ampMore);
      ampBlk.appendChild(ampHead);

      const ampBody = document.createElement('div');
      ampBody.className = 'amp-col-body';
      const ampKnobs = document.createElement('div');
      ampKnobs.className = 'knob-row-pc cols-2';
      ampKnobs.appendChild(createParamControl(P.schema.amp[0], { t: 'a', ch, i: 0 }, col));
      ampKnobs.appendChild(createParamControl(P.schema.amp[1], { t: 'a', ch, i: 1 }, col));
      const ampViz = document.createElement('div');
      ampViz.className = 'mini-viz-wrap viz-amp viz-env-link';
      ampViz.title = tr('web.env_click_edit');
      const ampCv = document.createElement('canvas');
      const ampHint = document.createElement('span');
      ampHint.className = 'mini-viz-hint';
      ampHint.textContent = 'ENV ↗';
      ampViz.append(ampCv, ampHint);
      ampViz.onclick = () => {
        if (window.OGApp && window.OGApp.openEnv) window.OGApp.openEnv(16 + ch);
        else openExpand('amp', { ch });
      };
      P.vizUpdaters.push(() => drawEnvViz(
        ampCv,
        P.viz && P.viz.channels[ch] && P.viz.channels[ch].ampEnv,
        col,
        'AMP ENV',
        P.live && P.live.ch && P.live.ch[ch] && P.live.ch[ch].e,
      ));
      ampBody.append(ampKnobs, ampViz);
      ampBlk.appendChild(ampBody);
      strip.appendChild(ampBlk);

      chWrap.appendChild(strip);
    }

    // 1.5) v0.99.13: 3-channel KEY / VEL SPLIT & FIXED PITCH strip
    renderPcSplitCard();
    syncKeysSplit();

    // 2) Bottom Left: MOD (Matrix + Patch Common + LFO + ENV preview)
    {
      const head = document.createElement('div');
      head.className = 'pcard-head';
      head.innerHTML = `<span class="pcard-title">MOD · MATRIX / LFO</span>`;
      const addRouteBtn = document.createElement('button');
      addRouteBtn.type = 'button';
      addRouteBtn.className = 'mini-pill active';
      addRouteBtn.textContent = tr('web.panel_matrix_add');
      addRouteBtn.onclick = () => { addMatrixRoute(); };
      const more = document.createElement('button');
      more.type = 'button'; more.className = 'pblock-more'; more.textContent = '…';
      more.onclick = () => openExpand('mod', { lfoIdx: P.pcLfo, envIdx: P.pcEnv });
      head.append(addRouteBtn, more);
      modCard.appendChild(head);

      // Compact Patch Common bar (VOICES / MONO / GAIN) right inside MOD card
      modCard.appendChild(buildPatchCommonBar(true));

      const grid = document.createElement('div');
      grid.className = 'mod-grid';

      // Matrix list (assigned slots; click route label to edit SOURCE/DEST/VIA/CC in expand modal)
      const matList = document.createElement('div');
      matList.className = 'matrix-list';
      const assigned = P.ps.matrix.filter((m) => m.assigned);
      if (assigned.length === 0) {
        const em = document.createElement('div');
        em.className = 'matrix-empty';
        em.textContent = tr('web.panel_matrix_empty');
        matList.appendChild(em);
      } else {
        assigned.forEach((m) => {
          const row = createMatrixRow(m);
          const lbl = row.querySelector('.mrow-lbl');
          if (lbl) {
            lbl.style.cursor = 'pointer';
            lbl.onclick = () => openExpand('mod', { lfoIdx: P.pcLfo, envIdx: P.pcEnv });
          }
          matList.appendChild(row);
        });
      }
      grid.appendChild(matList);

      // Right: LFO tabs + LFO/ENV mini graphs + LFO rate/wave
      const mRight = document.createElement('div');
      mRight.className = 'mod-right';
      const lfoTabs = document.createElement('div');
      lfoTabs.className = 'mod-lfo-tabs';
      for (let l = 0; l < 4; ++l) {
        const b = document.createElement('button');
        b.type = 'button';
        b.className = 'mini-pill' + (P.pcLfo === l ? ' active' : '');
        b.textContent = `LFO${l + 1}`;
        b.onclick = () => { P.pcLfo = l; renderPanelViews(); };
        lfoTabs.appendChild(b);
      }
      mRight.appendChild(lfoTabs);

      const vizRow = document.createElement('div');
      vizRow.className = 'mod-viz-row';
      // LFO graph
      const lfoBox = document.createElement('div');
      const lfoWrap = document.createElement('div');
      lfoWrap.className = 'mini-viz-wrap viz-mod';
      const lfoCv = document.createElement('canvas');
      lfoWrap.appendChild(lfoCv);
      linkVizTarget(lfoWrap, () => lfoEditTarget(P.pcLfo), () => openExpand('mod', { lfoIdx: P.pcLfo, envIdx: P.pcEnv }));
      P.vizUpdaters.push(() => drawLfoViz(lfoCv, P.pcLfo));
      const lfoCap = document.createElement('div');
      lfoCap.className = 'mod-viz-cap';
      lfoCap.textContent = `LFO ${P.pcLfo + 1} · ${formatVal(P.schema.lfo[2], P.ps.lfos[P.pcLfo][2])}`;
      registerBinding(makeEditKey({ t: 'l', u: P.pcLfo, i: 2 }), {
        update: (v) => { lfoCap.textContent = `LFO ${P.pcLfo + 1} · ${formatVal(P.schema.lfo[2], v)}`; },
      });
      lfoBox.append(lfoWrap, lfoCap);

      // ENV graph (pick first used free env, else first multi-point free env, else pcEnv)
      const firstUsed = P.ps.envs.find((e) => e.used && e.points && e.points.length >= 2)
        || P.ps.envs.find((e) => e.points && e.points.length >= 2);
      const showEnvIdx = firstUsed ? firstUsed.id : P.pcEnv;
      const envBox = document.createElement('div');
      const envWrap = document.createElement('div');
      envWrap.className = 'mini-viz-wrap viz-mod viz-env-link';
      envWrap.title = tr('web.env_click_edit');
      const envCv = document.createElement('canvas');
      const envHint = document.createElement('span');
      envHint.className = 'mini-viz-hint';
      envHint.textContent = 'ENV ↗';
      envWrap.append(envCv, envHint);
      envWrap.onclick = () => {
        if (window.OGApp && window.OGApp.openEnv) window.OGApp.openEnv(showEnvIdx);
        else openExpand('env', { envIdx: showEnvIdx });
      };
      P.vizUpdaters.push(() => drawEnvViz(
        envCv,
        P.viz && P.viz.envs && P.viz.envs[showEnvIdx],
        ACCENT_MOD,
        `ENV ${showEnvIdx + 1}`,
        P.live && P.live.fe && P.live.fe[String(showEnvIdx)],
      ));
      const envCap = document.createElement('div');
      envCap.className = 'mod-viz-cap';
      envCap.textContent = `ENV ${showEnvIdx + 1} · ${tr('web.env_open_in_env')}`;
      envBox.append(envWrap, envCap);

      vizRow.append(lfoBox, envBox);
      mRight.appendChild(vizRow);

      // LFO quick knobs: WAVE, RATE, SYNC
      const lfoKnobs = document.createElement('div');
      lfoKnobs.className = 'knob-row-pc cols-3';
      lfoKnobs.appendChild(createParamControl(P.schema.lfo[0], { t: 'l', u: P.pcLfo, i: 0 }, ACCENT_MOD));
      lfoKnobs.appendChild(createParamControl(P.schema.lfo[2], { t: 'l', u: P.pcLfo, i: 2 }, ACCENT_MOD));
      lfoKnobs.appendChild(createParamControl(P.schema.lfo[3], { t: 'l', u: P.pcLfo, i: 3 }, ACCENT_MOD));
      mRight.appendChild(lfoKnobs);

      grid.appendChild(mRight);
      modCard.appendChild(grid);
    }

    // 3) Bottom Center: PERF (ARP | STEP | GLITCH | KEY | TAPE | LOOP)
    {
      const head = document.createElement('div');
      head.className = 'pcard-head';
      head.innerHTML = `<span class="pcard-title">PERF</span>`;
      const tabs = document.createElement('div');
      tabs.className = 'perf-tabs';
      [['arp', 'ARP'], ['step', 'STEP'], ['glitch', 'GLITCH'], ['key', 'KEY'], ['tape', 'TAPE'], ['loop', 'LOOP']].forEach(([id, lbl]) => {
        const b = document.createElement('button');
        b.type = 'button';
        b.className = 'mini-pill' + (P.pcPerfTab === id ? ' active' : '');
        b.textContent = lbl;
        b.onclick = () => { P.pcPerfTab = id; renderPanelViews(); };
        tabs.appendChild(b);
      });
      const more = document.createElement('button');
      more.type = 'button'; more.className = 'pblock-more'; more.textContent = '…';
      more.onclick = () => openExpand('perf', { sub: P.pcPerfTab, stepIdx: P.selStep });
      head.append(tabs, more);
      perfCard.appendChild(head);

      if (P.pcPerfTab === 'arp') {
        perfCard.appendChild(buildTempoStrip());
        const arpRow = document.createElement('div');
        arpRow.className = 'perf-top-knobs';
        [1, 2, 5, 4].forEach((idx) => {
          arpRow.appendChild(createParamControl(P.schema.arp[idx], { t: 'arp', i: idx }, ACCENT_PERF));
        });
        perfCard.appendChild(arpRow);
        const botRow = document.createElement('div');
        botRow.className = 'perf-bottom-row';
        botRow.appendChild(createParamControl(P.schema.arp[0], { t: 'arp', i: 0 }, ACCENT_PERF));
        botRow.appendChild(createParamControl(P.schema.arp[6], { t: 'arp', i: 6 }, ACCENT_PERF));
        botRow.appendChild(createParamControl(P.schema.arp[3], { t: 'arp', i: 3 }, ACCENT_PERF));
        botRow.appendChild(createParamControl(P.schema.glitch[0], { t: 'gl', i: 0 }, themePal().glitch));
        perfCard.appendChild(botRow);
      } else if (P.pcPerfTab === 'step') {
        perfCard.appendChild(buildStepPanel(true));
      } else if (P.pcPerfTab === 'glitch') {
        const r1 = document.createElement('div'); r1.className = 'perf-top-knobs';
        [0, 1, 2, 3].forEach((i) => r1.appendChild(createParamControl(P.schema.glitch[i], { t: 'gl', i }, themePal().glitch)));
        const r2 = document.createElement('div'); r2.className = 'perf-bottom-row';
        [4, 5, 7, 8].forEach((i) => r2.appendChild(createParamControl(P.schema.glitch[i], { t: 'gl', i }, themePal().glitch)));
        perfCard.append(r1, r2);
      } else if (P.pcPerfTab === 'key') {
        perfCard.appendChild(buildKeyPanel(true));
      } else if (P.pcPerfTab === 'tape') {
        perfCard.appendChild(buildTapePanel(true));
      } else {
        perfCard.appendChild(buildLoopPanel(true));
      }
    }

    // 4) Bottom Right: FX (8 Pads: 7 units + Limiter, DRY toggle)
    {
      const head = document.createElement('div');
      head.className = 'pcard-head';
      head.innerHTML = `<span class="pcard-title">FX</span>`;
      const dryBtn = document.createElement('button');
      dryBtn.type = 'button';
      dryBtn.className = 'mini-pill' + (P.ps.fx.dry ? ' active' : '');
      dryBtn.textContent = 'DRY';
      dryBtn.onclick = () => queueEdit({ t: 'dry', v: P.ps.fx.dry ? 0 : 1 }, true);
      registerBinding('dry', { update: (v) => dryBtn.classList.toggle('active', v >= 0.5) });
      const more = document.createElement('button');
      more.type = 'button'; more.className = 'pblock-more'; more.textContent = '…';
      more.onclick = () => openExpand('fx', { fxUnit: P.pcFxUnit });
      head.append(dryBtn, more);
      fxCard.appendChild(head);

      const grid = document.createElement('div');
      grid.className = 'fx-pads-grid';
      for (let u = 0; u < 7; ++u) {
        const fxS = P.schema.fx[u];
        const fxV = P.ps.fx.units[u];
        const pad = document.createElement('div');
        pad.className = 'fx-pad' + (fxV.bypass ? ' bypassed' : '') + (fxV.params[fxS.mixIndex] > 0.005 && !fxV.bypass ? ' active' : '');

        const pHead = document.createElement('div');
        pHead.className = 'fx-pad-head';
        const nm = document.createElement('span');
        nm.className = 'fx-pad-name';
        nm.textContent = fxS.name;
        const byp = document.createElement('button');
        byp.type = 'button';
        byp.className = 'fx-byp-dot' + (fxV.bypass ? ' byp' : '');
        byp.title = tr('web.panel_fx_bypass');
        byp.onclick = (e) => {
          e.stopPropagation();
          queueEdit({ t: 'fb', u, v: P.ps.fx.units[u].bypass ? 0 : 1 }, true);
        };
        registerBinding(makeEditKey({ t: 'fb', u }), {
          update: (v) => {
            const b = v >= 0.5;
            byp.classList.toggle('byp', b);
            pad.classList.toggle('bypassed', b);
            pad.classList.toggle('active', !b && P.ps.fx.units[u].params[fxS.mixIndex] > 0.005);
          },
        });
        pHead.append(nm, byp);
        pad.appendChild(pHead);

        const mixDesc = fxS.params[fxS.mixIndex];
        pad.appendChild(createParamControl(mixDesc, { t: 'f', u, i: fxS.mixIndex }, ACCENT_FX, {
          onChange: (v) => pad.classList.toggle('active', !P.ps.fx.units[u].bypass && v > 0.005),
        }));
        pad.onclick = (e) => {
          if (e.target.closest('.pctrl-dial, .pctrl-val, .pctrl-inline-in, .fx-byp-dot')) return;
          P.pcFxUnit = u;
          openExpand('fx', { fxUnit: u });
        };
        grid.appendChild(pad);
      }

      // 8th Pad: LIMITER (fixed info per SPEC 19 #78)
      const limPad = document.createElement('div');
      limPad.className = 'fx-pad';
      limPad.innerHTML =
        `<div class="fx-pad-head"><span class="fx-pad-name">LIMIT</span><span class="fx-byp-dot"></span></div>` +
        `<div class="fx-lim-info">${P.schema.limiter.ceilingDb.toFixed(1)} dB<br>${Math.round(P.schema.limiter.releaseMs)} ms</div>`;
      limPad.onclick = () => openExpand('fx', { fxUnit: 7 });
      grid.appendChild(limPad);

      fxCard.appendChild(grid);
    }

    askRedraw();
  }

  // --- Smartphone KNOBS Rendering (< 1024px) --------------------------------

  function renderMobileKnobs() {
    const secPills = $('knobsSecPills');
    const subPills = $('knobsSubPills');
    const headBar = $('knobsHeaderBar');
    const body = $('knobsBody');
    const fineBtn = $('knobsFineBtn');
    if (!secPills || !P.schema || !P.ps) return;

    fineBtn.classList.toggle('on', P.mobFine);
    fineBtn.setAttribute('aria-pressed', P.mobFine ? 'true' : 'false');

    // Row 1: Major section pills
    const sections = [
      { id: 'ch0', label: 'CH A', col: CH_COLORS[0], dot: P.ps.channels[0].enabled },
      { id: 'ch1', label: 'CH B', col: CH_COLORS[1], dot: P.ps.channels[1].enabled },
      { id: 'ch2', label: 'CH C', col: CH_COLORS[2], dot: P.ps.channels[2].enabled },
      { id: 'patch', label: tr('web.panel_patch_common'), col: ACCENT_PATCH, dot: true },
      { id: 'mod', label: 'MOD', col: ACCENT_MOD, dot: true },
      { id: 'perf', label: 'PERF', col: ACCENT_PERF, dot: true },
      { id: 'fx', label: 'FX', col: ACCENT_FX, dot: true },
    ];
    secPills.innerHTML = '';
    sections.forEach((s) => {
      const b = document.createElement('button');
      b.type = 'button';
      b.className = 'kpill' + (P.mobSec === s.id ? ' active' : '');
      b.style.setProperty('--pill-col', s.col);
      b.innerHTML = `<span class="kdot" style="opacity:${s.dot ? 1 : 0.25}"></span>${s.label}`;
      b.onclick = () => { P.mobSec = s.id; renderPanelViews(); };
      secPills.appendChild(b);
    });

    // Row 2: Sub-group pills + Header controls + Knob Grid
    subPills.innerHTML = '';
    headBar.innerHTML = '';
    body.innerHTML = '';
    headBar.classList.remove('hidden');

    if (P.mobSec.startsWith('ch')) {
      const ch = Number(P.mobSec.slice(2));
      const cp = P.ps.channels[ch];
      const col = CH_COLORS[ch];
      const mKeyMob = cp.enabled ? P.schema.modes[cp.mode]?.key : '';
      const hasZones = mKeyMob === 'sampler' || mKeyMob === 'tape';
      const subs = [
        { id: 'src', label: 'SOURCE' },
        ...(hasZones ? [{ id: 'zones', label: tr('web.zones_title') }] : []),
        { id: 's0', label: 'SLOT 1' },
        { id: 's1', label: 'SLOT 2' },
        { id: 'amp', label: 'AMP' },
        { id: 'split', label: 'SPLIT' },
        { id: 'adsr', label: 'ALL ADSR' },
      ];
      let curSub = P.mobSub[P.mobSec] || 'src';
      if (curSub === 'zones' && !hasZones) curSub = 'src';
      subs.forEach((sb) => {
        const b = document.createElement('button');
        b.type = 'button';
        b.className = 'kpill sub' + (curSub === sb.id ? ' active' : '');
        b.style.setProperty('--pill-col', col);
        b.textContent = sb.label;
        b.onclick = () => { P.mobSub[P.mobSec] = sb.id; renderPanelViews(); };
        subPills.appendChild(b);
      });

      if (curSub === 'src') {
        const mSel = document.createElement('select');
        const offO = document.createElement('option');
        offO.value = '-1'; offO.textContent = 'OFF';
        mSel.appendChild(offO);
        modesAsShown().forEach((m) => {
          const o = document.createElement('option');
          o.value = String(m.id); o.textContent = m.name;
          mSel.appendChild(o);
        });
        mSel.value = cp.enabled ? String(cp.mode) : '-1';
        mSel.onchange = () => {
          const v = Number(mSel.value);
          sendStructure({ action: 'channel_mode', ch, enabled: v >= 0, mode: v >= 0 ? v : cp.mode });
        };
        const muteB = document.createElement('button');
        muteB.type = 'button';
        muteB.className = 'kbar-btn' + (cp.mute ? ' on' : '');
        muteB.textContent = 'MUTE';
        muteB.onclick = () => queueEdit({ t: 'mu', ch, v: P.ps.channels[ch].mute ? 0 : 1 }, true);
        registerBinding(makeEditKey({ t: 'mu', ch }), { update: (v) => muteB.classList.toggle('on', v >= 0.5) });
        const copySel = buildCopyToControl(ch, cp, 'ch-copy-sel kbar-copy-sel');
        const randSel = buildRandChannelControl(ch, cp, 'ch-rand-sel kbar-rand-sel');
        headBar.append(mSel, muteB, randSel, copySel);

        if (!cp.enabled) {
          body.innerHTML = `<div class="pblock-off-msg" style="padding:40px 0">CH ${CH_NAMES[ch]} OFF</div>`;
        } else {
          const mStage = document.createElement('div');
          mStage.className = 'knobs-viz-stage';
          const mBox = document.createElement('div');
          const rCls = vizAspectClass(cp.mode);
          mBox.className = 'knobs-viz-box' + (rCls ? ` ${rCls}` : '');
          const mCv = document.createElement('canvas');
          mBox.appendChild(mCv);
          mStage.appendChild(mBox);
          body.appendChild(mStage);
          P.vizUpdaters.push(sourceViz(mCv, ch));
          if (vizEditTarget(ch, -1)) linkVizEditor(mBox, ch, -1, null);

          const mSchema = P.schema.modes[cp.mode];
          if (mSchema.key === 'vector') attachVectorDrag(mCv, ch);
          const matBar = buildMaterialAssignBar(ch, col, -1);
          if (matBar) body.appendChild(matBar);
          // VOICE mode: inline romaji lyrics editor right below visualizer
          if (mSchema.key === 'voice') {
            body.appendChild(buildLyricsEditor(ch, col));
          }
          // Group pills when mode has > 1 group
          if (mSchema.groups.length > 1) {
            const gIdx = Math.min(P.mobSrcGroup[ch] || 0, mSchema.groups.length - 1);
            P.mobSrcGroup[ch] = gIdx;
            const gBar = document.createElement('div');
            gBar.className = 'knobs-pills';
            mSchema.groups.forEach((g, idx) => {
              const gb = document.createElement('button');
              gb.type = 'button';
              gb.className = 'kpill sub' + (idx === gIdx ? ' active' : '');
              gb.style.setProperty('--pill-col', col);
              gb.textContent = g.label;
              gb.onclick = () => { P.mobSrcGroup[ch] = idx; renderPanelViews(); };
              gBar.appendChild(gb);
            });
            body.appendChild(gBar);
          }
          const grp = mSchema.groups[Math.min(P.mobSrcGroup[ch] || 0, mSchema.groups.length - 1)];
          const grid = document.createElement('div');
          grid.className = 'knobs-grid-mobile';
          grp.params.forEach((pIdx) => {
            if (!ruleVisible(mSchema.rules, pIdx, cp.params)) return;
            const d = mSchema.params[pIdx];
            grid.appendChild(createParamControl(d, { t: 'm', ch, i: pIdx }, col, {
              cardClass: 'kcard',
              onChange: () => { if (mSchema.rules && mSchema.rules.some((r) => r.dep === pIdx)) renderPanelViews(); },
            }));
          });
          body.appendChild(grid);
        }
      } else if (curSub === 'zones') {
        headBar.classList.add('hidden');
        body.appendChild(buildZoneEditor(ch, col, false));
      } else if (curSub === 's0' || curSub === 's1') {
        const sl = curSub === 's0' ? 0 : 1;
        const sp = cp.slots[sl];
        const sSel = document.createElement('select');
        P.schema.slots.forEach((s) => {
          const o = document.createElement('option');
          o.value = String(s.id); o.textContent = s.name;
          sSel.appendChild(o);
        });
        sSel.value = String(sp.type);
        sSel.onchange = () => sendStructure({ action: 'slot_type', ch, slot: sl, type: Number(sSel.value) });
        const swapB = document.createElement('button');
        swapB.type = 'button'; swapB.className = 'kbar-btn'; swapB.textContent = '⇄ SWAP';
        swapB.onclick = () => sendStructure({ action: 'slot_swap', ch });
        headBar.append(sSel, swapB);

        if (sp.type === 0) {
          body.innerHTML = `<div class="pblock-off-msg" style="padding:40px 0">SLOT ${sl + 1} OFF</div>`;
        } else {
          const sStage = document.createElement('div');
          sStage.className = 'knobs-viz-stage';
          const sBox = document.createElement('div');
          sBox.className = 'knobs-viz-box ratio-slot';
          const sCv = document.createElement('canvas');
          sBox.appendChild(sCv);
          sStage.appendChild(sBox);
          body.appendChild(sStage);
          P.vizUpdaters.push(() => drawSlotViz(sCv, ch, sl));
          if (vizEditTarget(ch, sl)) linkVizEditor(sBox, ch, sl, null);

          const sSchema = P.schema.slots[sp.type];
          const smBar = buildMaterialAssignBar(ch, col, sl);
          if (smBar) body.appendChild(smBar);
          const grid = document.createElement('div');
          grid.className = 'knobs-grid-mobile';
          sSchema.params.forEach((d) => {
            if (!ruleVisible(sSchema.rules, d.i, sp.params)) return;
            grid.appendChild(createParamControl(slotParamDesc(sSchema, d, sp), { t: 's', ch, sl, i: d.i }, col, {
              cardClass: 'kcard',
              onChange: () => { if (sSchema.rules && sSchema.rules.some((r) => r.dep === d.i)) renderPanelViews(); },
            }));
          });
          body.appendChild(grid);
        }
      } else if (curSub === 'amp') {
        headBar.classList.add('hidden');
        const aStage = document.createElement('div');
        aStage.className = 'knobs-viz-stage';
        const aBox = document.createElement('div');
        aBox.className = 'knobs-viz-box ratio-env viz-env-link';
        aBox.title = tr('web.env_click_edit');
        const aCv = document.createElement('canvas');
        const aHint = document.createElement('span');
        aHint.className = 'mini-viz-hint always';
        aHint.textContent = `${tr('web.env_open_in_env')} ↗`;
        aBox.append(aCv, aHint);
        aBox.onclick = () => {
          if (window.OGApp && window.OGApp.openEnv) window.OGApp.openEnv(16 + ch);
        };
        aStage.appendChild(aBox);
        body.appendChild(aStage);
        P.vizUpdaters.push(() => drawEnvViz(
          aCv,
          P.viz && P.viz.channels[ch] && P.viz.channels[ch].ampEnv,
          col,
          'AMP ENV',
          P.live && P.live.ch && P.live.ch[ch] && P.live.ch[ch].e,
        ));
        const grid = document.createElement('div');
        grid.className = 'knobs-grid-mobile';
        for (let i = 0; i < 6; ++i) {
          grid.appendChild(createParamControl(P.schema.amp[i], { t: 'a', ch, i }, col, { cardClass: 'kcard' }));
        }
        body.appendChild(grid);
      } else if (curSub === 'split') {
        headBar.classList.add('hidden');
        body.appendChild(buildMobileSplitView(ch, col));
      } else {
        headBar.classList.add('hidden');
        const grid = document.createElement('div');
        grid.className = 'knobs-grid-mobile';
        for (let i = 6; i < P.schema.amp.length; ++i) {
          grid.appendChild(createParamControl(P.schema.amp[i], { t: 'a', ch: 0, i }, col, { cardClass: 'kcard' }));
        }
        body.appendChild(grid);
      }
    } else if (P.mobSec === 'patch') {
      headBar.innerHTML = `<span class="kbar-note">${escHtml(tr('web.panel_patch_setting_long'))}</span>`;
      body.appendChild(buildPatchCommonBar(false));
    } else if (P.mobSec === 'mod') {
      const subs = [
        { id: 'matrix', label: 'MATRIX' },
        { id: 'lfo0', label: 'LFO 1' },
        { id: 'lfo1', label: 'LFO 2' },
        { id: 'lfo2', label: 'LFO 3' },
        { id: 'lfo3', label: 'LFO 4' },
      ];
      const curSub = P.mobSub.mod || 'matrix';
      subs.forEach((sb) => {
        const b = document.createElement('button');
        b.type = 'button';
        b.className = 'kpill sub' + (curSub === sb.id ? ' active' : '');
        b.style.setProperty('--pill-col', ACCENT_MOD);
        b.textContent = sb.label;
        b.onclick = () => { P.mobSub.mod = sb.id; renderPanelViews(); };
        subPills.appendChild(b);
      });

      if (curSub === 'matrix') {
        const addBtn = document.createElement('button');
        addBtn.type = 'button'; addBtn.className = 'kbar-btn active-ok';
        addBtn.textContent = tr('web.panel_matrix_add');
        addBtn.onclick = addMatrixRoute;
        headBar.appendChild(addBtn);

        const list = document.createElement('div');
        list.className = 'knobs-matrix-mobile';
        const assigned = P.ps.matrix.filter((m) => m.assigned);
        if (!assigned.length) {
          list.innerHTML = `<div class="matrix-empty">${escHtml(tr('web.panel_matrix_empty'))}</div>`;
        } else {
          assigned.forEach((m) => list.appendChild(createMatrixEditorRow(m)));
        }
        body.appendChild(list);
      } else {
        headBar.classList.add('hidden');
        const u = Number(curSub.slice(3));
        const lStage = document.createElement('div');
        lStage.className = 'knobs-viz-stage';
        const lBox = document.createElement('div');
        lBox.className = 'knobs-viz-box ratio-env';
        const lCv = document.createElement('canvas');
        lBox.appendChild(lCv);
        lStage.appendChild(lBox);
        body.appendChild(lStage);
        P.vizUpdaters.push(() => drawLfoViz(lCv, u));
        if (lfoEditTarget(u)) linkVizTarget(lBox, () => lfoEditTarget(u), null);
        const grid = document.createElement('div');
        grid.className = 'knobs-grid-mobile';
        P.schema.lfo.forEach((d) => {
          grid.appendChild(createParamControl(d, { t: 'l', u, i: d.i }, ACCENT_MOD, { cardClass: 'kcard' }));
        });
        body.appendChild(grid);
      }
    } else if (P.mobSec === 'perf') {
      const subs = [
        { id: 'arp', label: 'ARP' },
        { id: 'step', label: 'STEP' },
        { id: 'glitch', label: 'GLITCH' },
        { id: 'key', label: 'KEY' },
        { id: 'tape', label: 'TAPE' },
        { id: 'loop', label: 'LOOP' },
      ];
      const curSub = P.mobSub.perf || 'arp';
      subs.forEach((sb) => {
        const b = document.createElement('button');
        b.type = 'button';
        b.className = 'kpill sub' + (curSub === sb.id ? ' active' : '');
        b.style.setProperty('--pill-col', ACCENT_PERF);
        b.textContent = sb.label;
        b.onclick = () => { P.mobSub.perf = sb.id; renderPanelViews(); };
        subPills.appendChild(b);
      });
      headBar.innerHTML = `<span class="kbar-note">${escHtml(curSub === 'key' ? tr('web.panel_patch_setting_long') : tr('web.panel_device_setting_long'))}</span>`;

      if (curSub === 'arp') {
        body.appendChild(buildTempoStrip());
        const grid = document.createElement('div');
        grid.className = 'knobs-grid-mobile';
        P.schema.arp.forEach((d) => {
          grid.appendChild(createParamControl(d, { t: 'arp', i: d.i }, ACCENT_PERF, { cardClass: 'kcard' }));
        });
        body.appendChild(grid);
      } else if (curSub === 'step') {
        body.appendChild(buildStepPanel(false));
      } else if (curSub === 'glitch') {
        const grid = document.createElement('div');
        grid.className = 'knobs-grid-mobile';
        P.schema.glitch.forEach((d) => {
          grid.appendChild(createParamControl(d, { t: 'gl', i: d.i }, themePal().glitch, { cardClass: 'kcard' }));
        });
        body.appendChild(grid);
      } else if (curSub === 'key') {
        body.appendChild(buildKeyPanel(false));
      } else if (curSub === 'tape') {
        body.appendChild(buildTapePanel(false));
      } else {
        body.appendChild(buildLoopPanel(false));
      }
    } else if (P.mobSec === 'fx') {
      const curSub = P.mobSub.fx || 'fx0';
      P.schema.fx.forEach((fxS) => {
        const b = document.createElement('button');
        b.type = 'button';
        b.className = 'kpill sub' + (curSub === `fx${fxS.id}` ? ' active' : '');
        b.style.setProperty('--pill-col', ACCENT_FX);
        b.textContent = fxS.name;
        b.onclick = () => { P.mobSub.fx = `fx${fxS.id}`; renderPanelViews(); };
        subPills.appendChild(b);
      });
      const u = Number(curSub.slice(2)) || 0;
      const fxS = P.schema.fx[u];
      const bypBtn = document.createElement('button');
      bypBtn.type = 'button';
      const syncBypBtn = (b) => {
        bypBtn.classList.toggle('on', b);
        bypBtn.classList.toggle('active-ok', !b);
        bypBtn.textContent = b ? 'BYPASS' : 'ACTIVE';
      };
      bypBtn.className = 'kbar-btn';
      syncBypBtn(!!P.ps.fx.units[u].bypass);
      bypBtn.onclick = () => queueEdit({ t: 'fb', u, v: P.ps.fx.units[u].bypass ? 0 : 1 }, true);
      registerBinding(makeEditKey({ t: 'fb', u }), {
        update: (v) => syncBypBtn(v >= 0.5),
      });
      const dryBtn = document.createElement('button');
      dryBtn.type = 'button';
      dryBtn.className = 'kbar-btn' + (P.ps.fx.dry ? ' on' : '');
      dryBtn.textContent = 'DRY';
      dryBtn.onclick = () => queueEdit({ t: 'dry', v: P.ps.fx.dry ? 0 : 1 }, true);
      registerBinding('dry', { update: (v) => dryBtn.classList.toggle('on', v >= 0.5) });
      headBar.append(bypBtn, dryBtn);

      const grid = document.createElement('div');
      grid.className = 'knobs-grid-mobile';
      fxS.params.forEach((d) => {
        grid.appendChild(createParamControl(d, { t: 'f', u, i: d.i }, ACCENT_FX, { cardClass: 'kcard' }));
      });
      body.appendChild(grid);
    }

    [secPills, subPills].forEach((row) => {
      const act = row.querySelector('.kpill.active');
      if (act && act.scrollIntoView) act.scrollIntoView({ inline: 'nearest', block: 'nearest' });
    });
    updateKnobScrollHints();
    requestAnimationFrame(updateKnobScrollHints);
    askRedraw();
  }

  function updateKnobScrollHints() {
    if (!P.deps || !P.deps.updateScrollHint) return;
    P.deps.updateScrollHint('knobsSecWrap', 'knobsSecPills');
    P.deps.updateScrollHint('knobsSubWrap', 'knobsSubPills');
  }

  // --- Expand Overlay Modal (v0.99.1; hookable for v0.99.2..4) --------------

  function openExpand(kind, ctx = {}) {
    if (expandOverrides[kind]) {
      expandOverrides[kind](ctx);
      return;
    }
    P.expand = { kind, ...ctx };
    renderExpandModal();
    $('panelExpandModal').classList.remove('hidden');
  }

  function closeExpand() {
    P.expand = null;
    P.expandVizUpdaters = [];
    $('panelExpandModal').classList.add('hidden');
    if (P.ps && P.schema) redrawAllViz();  // the pictures behind rested: at once as they are now
  }

  function renderExpandModal() {
    const ex = P.expand;
    if (!ex || !P.schema || !P.ps) return;
    P.expandVizUpdaters = [];
    const card = document.querySelector('.expand-card');
    const titleEl = $('expandTitle');
    const toolsEl = $('expandHeadTools');
    const bodyEl = $('expandBody');
    const footEl = $('expandFoot');
    toolsEl.innerHTML = '';
    bodyEl.innerHTML = '';

    let col = ACCENT_FX;
    if (typeof ex.ch === 'number') col = CH_COLORS[ex.ch];
    else if (ex.kind === 'mod' || ex.kind === 'env') col = ACCENT_MOD;
    else if (ex.kind === 'perf') col = ACCENT_PERF;
    else if (ex.kind === 'fx') col = ACCENT_FX;
    card.style.setProperty('--exp-col', col);

    if (ex.kind === 'source') {
      const ch = ex.ch;
      const cp = P.ps.channels[ch];
      const mSchema = P.schema.modes[cp.mode];
      titleEl.textContent = `CH ${CH_NAMES[ch]} · SOURCE · ${cp.enabled ? mSchema.name : 'OFF'}`;

      const stage = document.createElement('div');
      stage.className = 'expand-viz-stage';
      const vizBox = document.createElement('div');
      const rCls = vizAspectClass(cp.mode);
      vizBox.className = 'expand-viz-box' + (rCls ? ` ${rCls}` : '');
      const cv = document.createElement('canvas');
      vizBox.appendChild(cv);
      stage.appendChild(vizBox);
      bodyEl.appendChild(stage);
      P.expandVizUpdaters.push(sourceViz(cv, ch));
      if (vizEditTarget(ch, -1)) linkVizEditor(vizBox, ch, -1, null);

      if (cp.enabled) {
        if (mSchema.key === 'vector') {
          attachVectorDrag(cv, ch);
          const hint = document.createElement('span');
          hint.className = 'vec-hint-pill';
          hint.textContent = tr('web.vec_drag_hint');
          toolsEl.appendChild(hint);
        }
        const isZoneMode = mSchema.key === 'sampler' || mSchema.key === 'tape';
        if (isZoneMode) {
          const zBtn = document.createElement('button');
          zBtn.type = 'button';
          zBtn.className = 'btn btn-sm' + (ex.zonesView ? ' pri' : '');
          const g = Math.max(0, Math.min(3, Math.round(cp.params[findModeParamIdx(mSchema, 'group')] || 0)));
          const zCnt = (P.ps.resources?.samples || []).filter((s) => s.g === g).length;
          zBtn.textContent = `${tr('web.zones_title')} (${zCnt})`;
          zBtn.onclick = () => { ex.zonesView = !ex.zonesView; renderExpandModal(); };
          toolsEl.appendChild(zBtn);
        }
        if (isZoneMode && ex.zonesView) {
          bodyEl.appendChild(buildZoneEditor(ch, col, true));
        } else {
          const matBar = buildMaterialAssignBar(ch, col, -1);
          if (matBar) bodyEl.appendChild(matBar);
          if (mSchema.key === 'voice') {
            bodyEl.appendChild(buildLyricsEditor(ch, col));
          }
          if (mSchema.groups.length > 1) {
            const tabs = document.createElement('div');
            tabs.className = 'expand-group-tabs';
            const gIdx = Math.min(ex.groupIdx || 0, mSchema.groups.length - 1);
            ex.groupIdx = gIdx;
            mSchema.groups.forEach((g, idx) => {
              const b = document.createElement('button');
              b.type = 'button';
              b.className = 'expand-tab' + (idx === gIdx ? ' active' : '');
              b.textContent = g.label;
              b.onclick = () => { ex.groupIdx = idx; renderExpandModal(); };
              tabs.appendChild(b);
            });
            bodyEl.appendChild(tabs);
          }
          const grp = mSchema.groups[Math.min(ex.groupIdx || 0, mSchema.groups.length - 1)];
          const grid = document.createElement('div');
          grid.className = 'expand-knobs-grid';
          grp.params.forEach((pIdx) => {
            if (!ruleVisible(mSchema.rules, pIdx, cp.params)) return;
            grid.appendChild(createParamControl(mSchema.params[pIdx], { t: 'm', ch, i: pIdx }, col, {
              onChange: () => { if (mSchema.rules && mSchema.rules.some((r) => r.dep === pIdx)) renderExpandModal(); },
            }));
          });
          bodyEl.appendChild(grid);
        }
      }
      footEl.innerHTML = `<span class="expand-live-dot">● ${escHtml(tr('web.panel_live_hint'))}</span><span>${escHtml(mSchema.key === 'vector' ? tr('web.vec_drag_hint') : tr('web.panel_knob_help'))}</span>`;
    } else if (ex.kind === 'slot') {
      const ch = ex.ch, sl = ex.slot;
      const sp = P.ps.channels[ch].slots[sl];
      const sSchema = P.schema.slots[sp.type];
      titleEl.textContent = `CH ${CH_NAMES[ch]} · SLOT ${sl + 1} · ${sSchema.name}`;

      const stage = document.createElement('div');
      stage.className = 'expand-viz-stage';
      const vizBox = document.createElement('div');
      vizBox.className = 'expand-viz-box ratio-slot';
      const cv = document.createElement('canvas');
      vizBox.appendChild(cv);
      stage.appendChild(vizBox);
      bodyEl.appendChild(stage);
      P.expandVizUpdaters.push(() => drawSlotViz(cv, ch, sl));
      if (vizEditTarget(ch, sl)) linkVizEditor(vizBox, ch, sl, null);

      const smBar = buildMaterialAssignBar(ch, col, sl);
      if (smBar) bodyEl.appendChild(smBar);
      const grid = document.createElement('div');
      grid.className = 'expand-knobs-grid';
      sSchema.params.forEach((d) => {
        if (!ruleVisible(sSchema.rules, d.i, sp.params)) return;
        grid.appendChild(createParamControl(slotParamDesc(sSchema, d, sp), { t: 's', ch, sl, i: d.i }, col, {
          onChange: () => { if (sSchema.rules && sSchema.rules.some((r) => r.dep === d.i)) renderExpandModal(); },
        }));
      });
      bodyEl.appendChild(grid);
      footEl.innerHTML = `<span class="expand-live-dot">● ${escHtml(tr('web.panel_live_hint'))}</span><span>${escHtml(tr('web.panel_knob_help'))}</span>`;
    } else if (ex.kind === 'amp' || ex.kind === 'env') {
      const isAmp = ex.kind === 'amp';
      const ch = isAmp ? ex.ch : 0;
      const envIdx = ex.envIdx || 0;
      const targetEnvId = isAmp ? (16 + ch) : envIdx;
      titleEl.textContent = isAmp ? `CH ${CH_NAMES[ch]} · AMP & MASTER ADSR` : `ENV ${envIdx + 1}`;
      const editEnvBtn = document.createElement('button');
      editEnvBtn.type = 'button';
      editEnvBtn.className = 'btn pri btn-sm';
      editEnvBtn.textContent = `${tr('web.env_open_in_env')} ↗`;
      editEnvBtn.onclick = () => {
        closeExpand();
        if (window.OGApp && window.OGApp.openEnv) window.OGApp.openEnv(targetEnvId);
      };
      toolsEl.appendChild(editEnvBtn);
      const stage = document.createElement('div');
      stage.className = 'expand-viz-stage';
      const vizBox = document.createElement('div');
      vizBox.className = 'expand-viz-box ratio-env viz-env-link';
      const cv = document.createElement('canvas');
      vizBox.appendChild(cv);
      vizBox.onclick = editEnvBtn.onclick;
      stage.appendChild(vizBox);
      bodyEl.appendChild(stage);
      P.expandVizUpdaters.push(() => drawEnvViz(
        cv,
        isAmp ? (P.viz && P.viz.channels[ch] && P.viz.channels[ch].ampEnv) : (P.viz && P.viz.envs && P.viz.envs[envIdx]),
        col,
        isAmp ? 'AMP ENV' : `ENV ${envIdx + 1}`,
        isAmp ? (P.live && P.live.ch && P.live.ch[ch] && P.live.ch[ch].e) : (P.live && P.live.fe && P.live.fe[String(envIdx)]),
      ));

      if (isAmp) {
        const grid = document.createElement('div');
        grid.className = 'expand-knobs-grid';
        P.schema.amp.forEach((d) => {
          grid.appendChild(createParamControl(d, { t: 'a', ch: d.i >= 6 ? 0 : ch, i: d.i }, col));
        });
        bodyEl.appendChild(grid);
        if (P.schema.split && P.schema.split.length) {
          const spHdr = document.createElement('div');
          spHdr.className = 'expand-sub-hdr';
          spHdr.textContent = tr('web.panel_split_title');
          bodyEl.appendChild(spHdr);
          const spGrid = document.createElement('div');
          spGrid.className = 'expand-knobs-grid';
          P.schema.split.forEach((d) => {
            spGrid.appendChild(createParamControl(d, { t: 'sp', ch, i: d.i }, col));
          });
          bodyEl.appendChild(spGrid);
        }
      } else {
        const note = document.createElement('div');
        note.className = 'lock-note';
        note.textContent = tr('web.panel_env_on_tab');
        bodyEl.appendChild(note);
      }
      footEl.innerHTML = `<span class="expand-live-dot">● ${escHtml(tr('web.panel_live_hint'))}</span><span>${escHtml(tr('web.panel_knob_help'))}</span>`;
    } else if (ex.kind === 'mod') {
      const lIdx = ex.lfoIdx || 0;
      titleEl.textContent = `MOD · MATRIX, LFO ${lIdx + 1} & PATCH`;

      const addBtn = document.createElement('button');
      addBtn.type = 'button'; addBtn.className = 'btn pri btn-sm';
      addBtn.textContent = tr('web.panel_matrix_add');
      addBtn.onclick = addMatrixRoute;
      toolsEl.appendChild(addBtn);

      bodyEl.appendChild(buildPatchCommonBar(false));

      // Matrix routing editor (SOURCE / DEST / VIA / CC / AMOUNT / DELETE)
      const mHead = document.createElement('div');
      mHead.className = 'mrow-head-row';
      mHead.innerHTML = '<span>SOURCE</span><span>DEST</span><span>VIA</span><span>AMOUNT</span><span></span><span></span>';
      const mList = document.createElement('div');
      mList.className = 'matrix-list';
      mList.style.maxHeight = '240px';
      const assigned = P.ps.matrix.filter((m) => m.assigned);
      if (!assigned.length) {
        mList.innerHTML = `<div class="matrix-empty">${escHtml(tr('web.panel_matrix_empty'))}</div>`;
      } else {
        mList.appendChild(mHead);
        assigned.forEach((m) => mList.appendChild(createMatrixEditorRow(m)));
      }
      bodyEl.appendChild(mList);

      const tabs = document.createElement('div');
      tabs.className = 'expand-group-tabs';
      for (let l = 0; l < 4; ++l) {
        const b = document.createElement('button');
        b.type = 'button';
        b.className = 'expand-tab' + (l === lIdx ? ' active' : '');
        b.textContent = `LFO ${l + 1}`;
        b.onclick = () => { ex.lfoIdx = l; renderExpandModal(); };
        tabs.appendChild(b);
      }
      bodyEl.appendChild(tabs);

      const lStage = document.createElement('div');
      lStage.className = 'expand-viz-stage';
      const lBox = document.createElement('div');
      lBox.className = 'expand-viz-box ratio-env';
      const lCv = document.createElement('canvas');
      lBox.appendChild(lCv);
      lStage.appendChild(lBox);
      bodyEl.appendChild(lStage);
      P.expandVizUpdaters.push(() => drawLfoViz(lCv, lIdx));
      if (lfoEditTarget(lIdx)) linkVizTarget(lBox, () => lfoEditTarget(lIdx), null);

      const grid = document.createElement('div');
      grid.className = 'expand-knobs-grid';
      P.schema.lfo.forEach((d) => {
        grid.appendChild(createParamControl(d, { t: 'l', u: lIdx, i: d.i }, ACCENT_MOD));
      });
      bodyEl.appendChild(grid);
      footEl.innerHTML = `<span class="expand-live-dot">● ${escHtml(tr('web.panel_live_hint'))}</span><span>${escHtml(tr('web.panel_matrix_note'))}</span>`;
    } else if (ex.kind === 'perf') {
      titleEl.textContent = 'PERF · ARP / STEP / GLITCH / KEY / TAPE / LOOP';
      const sec = ex.sub || 'arp';
      const tabs = document.createElement('div');
      tabs.className = 'expand-group-tabs';
      [['arp', 'ARP'], ['step', 'STEP'], ['glitch', 'GLITCH'], ['key', 'KEY'], ['tape', 'TAPE'], ['loop', 'LOOP']].forEach(([id, lbl]) => {
        const b = document.createElement('button');
        b.type = 'button';
        b.className = 'expand-tab' + (sec === id ? ' active' : '');
        b.textContent = lbl;
        b.onclick = () => { ex.sub = id; renderExpandModal(); };
        tabs.appendChild(b);
      });
      bodyEl.appendChild(tabs);
      if (sec === 'arp') {
        bodyEl.appendChild(buildTempoStrip());
        const grid = document.createElement('div');
        grid.className = 'expand-knobs-grid';
        P.schema.arp.forEach((d) => grid.appendChild(createParamControl(d, { t: 'arp', i: d.i }, ACCENT_PERF)));
        bodyEl.appendChild(grid);
      } else if (sec === 'step') {
        bodyEl.appendChild(buildStepPanel(false));
      } else if (sec === 'glitch') {
        const grid = document.createElement('div');
        grid.className = 'expand-knobs-grid';
        P.schema.glitch.forEach((d) => grid.appendChild(createParamControl(d, { t: 'gl', i: d.i }, themePal().glitch)));
        bodyEl.appendChild(grid);
      } else if (sec === 'key') {
        bodyEl.appendChild(buildKeyPanel(false));
      } else if (sec === 'tape') {
        bodyEl.appendChild(buildTapePanel(false));
      } else {
        bodyEl.appendChild(buildLoopPanel(false));
      }
      footEl.innerHTML = `<span class="expand-live-dot">● ${escHtml(sec === 'key' ? tr('web.panel_patch_setting_long') : tr('web.panel_device_setting_long'))}</span><span>${escHtml(tr('web.panel_knob_help'))}</span>`;
    } else if (ex.kind === 'fx') {
      const u = ex.fxUnit ?? 0;
      titleEl.textContent = u < 7 ? `MASTER FX · ${P.schema.fx[u].name}` : 'MASTER FX · LIMITER';
      const tabs = document.createElement('div');
      tabs.className = 'expand-group-tabs';
      P.schema.fx.forEach((fxS) => {
        const b = document.createElement('button');
        b.type = 'button';
        b.className = 'expand-tab' + (u === fxS.id ? ' active' : '');
        b.textContent = fxS.name;
        b.onclick = () => { ex.fxUnit = fxS.id; renderExpandModal(); };
        tabs.appendChild(b);
      });
      const lb = document.createElement('button');
      lb.type = 'button'; lb.className = 'expand-tab' + (u === 7 ? ' active' : ''); lb.textContent = 'LIMIT';
      lb.onclick = () => { ex.fxUnit = 7; renderExpandModal(); };
      tabs.appendChild(lb);
      bodyEl.appendChild(tabs);

      if (u < 7) {
        const fxS = P.schema.fx[u];
        const bypBtn = document.createElement('button');
        bypBtn.type = 'button';
        bypBtn.className = 'btn btn-sm' + (P.ps.fx.units[u].bypass ? ' warn' : ' ok-btn');
        bypBtn.textContent = P.ps.fx.units[u].bypass ? 'BYPASSED' : 'ACTIVE';
        bypBtn.onclick = () => {
          queueEdit({ t: 'fb', u, v: P.ps.fx.units[u].bypass ? 0 : 1 }, true);
          renderExpandModal();
        };
        toolsEl.appendChild(bypBtn);

        const grid = document.createElement('div');
        grid.className = 'expand-knobs-grid';
        fxS.params.forEach((d) => grid.appendChild(createParamControl(d, { t: 'f', u, i: d.i }, ACCENT_FX)));
        bodyEl.appendChild(grid);
      } else {
        const box = document.createElement('div');
        box.className = 'facts-box';
        box.textContent = `CEILING: ${P.schema.limiter.ceilingDb.toFixed(1)} dB\nRELEASE: ${Math.round(P.schema.limiter.releaseMs)} ms\nHOLD: ${Math.round(P.schema.limiter.holdMs)} ms`;
        bodyEl.appendChild(box);
      }
      footEl.innerHTML = `<span class="expand-live-dot">● ${escHtml(tr('web.panel_live_hint'))}</span><span>${escHtml(tr('web.panel_knob_help'))}</span>`;
    }

    askRedraw();
  }

  // --- Full Render & SSE Handlers -------------------------------------------

  function renderPanelViews() {
    if (!P.schema || !P.ps) return;
    P.bindings.clear();
    P.vizUpdaters = [];
    P.behindNew = true;
    if (isMobile()) {
      renderMobileKnobs();
    } else {
      renderPcPanel();
    }
    if (P.expand) renderExpandModal();
  }

  async function ensureSchema() {
    if (P.schema) return true;
    const { status, data } = await P.deps.api('GET', '/api/panel/schema');
    if (status === 200 && data && data.ok) {
      P.schema = data;
      return true;
    }
    return false;
  }

  async function refreshState() {
    if (!await ensureSchema()) return;
    const [stRes, vizRes] = await Promise.all([
      P.deps.api('GET', '/api/panel/state'),
      P.deps.api('GET', '/api/panel/viz'),
    ]);
    if (vizRes.status === 200 && vizRes.data && Array.isArray(vizRes.data.channels)) {
      P.viz = vizRes.data;
      syncMouthTargets(false);
    }
    if (stRes.status === 200 && stRes.data && stRes.data.ok) {
      P.ps = stRes.data;
      renderPanelViews();
      if (window.OGCurve && window.OGCurve.onPanelState) window.OGCurve.onPanelState(P.ps);  // v0.99.7
    }
  }

  // --- v0.99.1.2: 1:1 Bezier Mouth Builder & 70 ms Smooth Interpolator (matches ui/viz_data.cpp) ---

  function appendCubicQ(dst, p0, p1, p2, p3, steps, includeStart) {
    const s0 = includeStart ? 0 : 1;
    for (let i = s0; i <= steps; ++i) {
      const t = i / steps, u = 1 - t;
      const a = u * u * u, b = 3 * u * u * t, c = 3 * u * t * t, d = t * t * t;
      dst.push([
        Math.round(Math.max(0, Math.min(1, a * p0[0] + b * p1[0] + c * p2[0] + d * p3[0])) * 1000),
        Math.round(Math.max(0, Math.min(1, a * p0[1] + b * p1[1] + c * p2[1] + d * p3[1])) * 1000),
      ]);
    }
  }

  // Exact 1:1 mirror of applyVoiceMouthDynamics in ui/viz_data.cpp:
  // voice envelope level (0 = lightly closed rest) + initial consonant articulation.
  function applyVoiceMouthDynamics(base, level, consonant, ageMs) {
    const clamp = (x, lo, hi) => Math.max(lo, Math.min(hi, x));
    const lerp5 = (a, b, t) => [
      a[0] + (b[0] - a[0]) * t,
      a[1] + (b[1] - a[1]) * t,
      a[2] + (b[2] - a[2]) * t,
      a[3] + (b[3] - a[3]) * t,
      a[4] + (b[4] - a[4]) * t,
    ];
    const lvl = clamp(Number.isFinite(level) ? level : 0, 0, 1);
    const age = Math.max(0, Number.isFinite(ageMs) ? ageMs : 1000);
    let active = [...base];
    if (consonant > 0 && consonant < 20) {
      let cPose = base, holdMs = 55, fadeMs = 45;
      // Consonant enum order from engine/core/lyrics.h:
      // 1:K, 2:G, 3:S, 4:Sh, 5:Z, 6:J, 7:T, 8:Ts, 9:Ch, 10:D, 11:N, 12:H, 13:F, 14:B, 15:P, 16:M, 17:Y, 18:R, 19:W
      if (consonant === 1 || consonant === 2) {
        cPose = [0.26, 0.08, 0.96, base[3] * 0.35, 0]; holdMs = 55; fadeMs = 45;
      } else if (consonant === 3 || consonant === 5 || consonant === 7 || consonant === 8 || consonant === 10) {
        cPose = [0.11, 0.96, 0.94, 0, 0]; holdMs = 60; fadeMs = 45;
      } else if (consonant === 4 || consonant === 6 || consonant === 9) {
        cPose = [0.14, 0.88, 0.94, 0.30, 0]; holdMs = 65; fadeMs = 45;
      } else if (consonant === 11) {
        cPose = [0.13, 0.95, 0.94, 0, 0.65]; holdMs = 60; fadeMs = 40;
      } else if (consonant === 12) {
        cPose = [Math.max(base[0], 0.48), base[1], base[2] * 0.82, base[3] * 0.65, 0]; holdMs = 45; fadeMs = 35;
      } else if (consonant === 13) {
        cPose = [0.12, 0.35, 0.46, 0.70, 0]; holdMs = 50; fadeMs = 40;
      } else if (consonant === 14 || consonant === 15) {
        cPose = [0, base[1] * 0.6 + 0.2, base[2] * 0.6 + 0.15, 0.10, 0]; holdMs = 55; fadeMs = 40;
      } else if (consonant === 16) {
        cPose = [0, 0.45, 0.38, 0.08, 0.75]; holdMs = 60; fadeMs = 40;
      } else if (consonant === 17) {
        cPose = [0.18, 0.95, 0.92, 0, 0]; holdMs = 30; fadeMs = 60;
      } else if (consonant === 18) {
        cPose = [0.30, 0.92, 0.90, 0, 0]; holdMs = 30; fadeMs = 35;
      } else if (consonant === 19) {
        cPose = [0.18, 0.25, 0.76, 0.80, 0]; holdMs = 30; fadeMs = 60;
      } else {
        holdMs = 0; fadeMs = 0;
      }
      if (holdMs + fadeMs > 0 && age < holdMs + fadeMs) {
        let w = 1;
        if (age > holdMs && fadeMs > 0) {
          const u = clamp((age - holdMs) / fadeMs, 0, 1);
          w = 1 - u * u * (3 - 2 * u);
        }
        active = lerp5(base, cPose, w);
      }
    } else if (age < 35 && base[4] < 0.5) {
      const u = clamp(age / 35, 0, 1);
      active[0] *= (0.72 + 0.28 * u);
    }
    const act = lvl > 1e-4 ? Math.pow(lvl, 0.65) : 0;
    const rest = [0.035, 0.45 + (base[1] - 0.45) * 0.25, 0.28 + (base[2] - 0.28) * 0.20, base[3] * 0.15, 0];
    return lerp5(rest, active, act);
  }

  function buildVoiceMouthFromPose(pose, dotX, dotY) {
    const clamp = (x, lo, hi) => Math.max(lo, Math.min(hi, x));
    const open = clamp(pose[0], 0, 1);
    const tFront = clamp(pose[1], 0, 1);
    const tHigh = clamp(pose[2], 0, 1);
    const round = clamp(pose[3], 0, 1);
    const nas = clamp(pose[4], 0, 1);

    const pout = round * 0.042;
    const ulX = 0.202 - pout + nas * 0.004;
    const ulY = 0.432 - open * 0.042 + nas * 0.024;
    const llX = 0.206 - pout + open * 0.018;
    const llY = ulY + 0.012 + open * 0.285;

    const nose = [];
    appendCubicQ(nose, [0.365, 0.035], [0.305, 0.095], [0.245, 0.155], [0.118, 0.260], 10, true);
    appendCubicQ(nose, [0.118, 0.260], [0.082, 0.298], [0.145, 0.340], [0.222, 0.338], 8, false);
    appendCubicQ(nose, [0.222, 0.338], [0.220 - pout * 0.30, 0.382 - open * 0.012],
      [ulX - 0.015 - pout * 0.15, ulY - 0.012], [ulX, ulY], 8, false);
    appendCubicQ(nose, [ulX, ulY], [ulX + 0.018, ulY + 0.014], [ulX + 0.040, ulY + 0.018],
      [ulX + 0.058 + pout * 0.18, ulY + 0.016], 4, false);

    const dipX = 0.232 + open * 0.022 - pout * 0.18;
    const dipY = Math.min(0.835, llY + 0.056);
    const chX = 0.198 + open * 0.024;
    const chY = Math.min(0.895, llY + 0.125);
    const jwX = 0.370;
    const jwY = Math.min(0.955, chY + 0.056);

    const jawP = [];
    const llIn = [llX + 0.058 + pout * 0.18, Math.max(ulY + 0.008, llY - 0.016)];
    appendCubicQ(jawP, llIn, [llX + 0.036, llY - 0.018], [llX + 0.016, llY - 0.010], [llX, llY], 4, true);
    appendCubicQ(jawP, [llX, llY], [llX - 0.016 - pout * 0.15, llY + 0.016],
      [dipX - 0.018, dipY - 0.012], [dipX, dipY], 8, false);
    appendCubicQ(jawP, [dipX, dipY], [chX - 0.020, chY - 0.024], [chX - 0.016, chY + 0.030],
      [chX + 0.058, chY + 0.042], 8, false);
    appendCubicQ(jawP, [chX + 0.058, chY + 0.042], [jwX - 0.030, jwY], [0.460, jwY + 0.012],
      [0.505, 0.985], 8, false);

    const np = [];
    appendCubicQ(np, [0.225, 0.308], [0.380, 0.220], [0.660, 0.220], [0.825, 0.440], 12, true);

    const velumY = 0.345 + nas * 0.080;
    const roof = [];
    appendCubicQ(roof, [0.288, ulY + 0.008], [0.355, 0.295], [0.585, 0.275], [0.755, velumY], 12, true);
    appendCubicQ(roof, [0.755, velumY], [0.835, velumY + 0.070], [0.865, 0.650], [0.845, 0.955], 12, false);

    const f0 = [0.298 + open * 0.014, Math.min(0.810, llY + 0.026)];
    const f1 = [0.440, Math.min(0.855, chY - 0.024)];
    const f2 = [0.610, Math.min(0.875, jwY - 0.032)];
    const f3 = [0.745, 0.875];
    const flr = [];
    appendCubicQ(flr, f0, f1, f2, f3, 16, true);

    const humpX = 0.700 - tFront * 0.385;
    const ceilY = 0.320;
    const midFloorY = f0[1] * 0.45 + f3[1] * 0.55;
    const peakY = clamp(midFloorY - tHigh * (midFloorY - ceilY), ceilY, midFloorY - 0.022);

    const tng = [];
    const nPts = flr.length;
    for (let i = 0; i < nPts; ++i) {
      const u = i / (nPts - 1);
      const fx = flr[i][0] / 1000;
      const fy = flr[i][1] / 1000;
      const d = (fx - humpX) / 0.160;
      const hump = Math.exp(-d * d);
      const endTaper = Math.sin(clamp(u, 0, 1) * Math.PI);
      const liftEnv = Math.pow(Math.max(0, endTaper), 0.55);
      const bodyLift = (0.042 + tHigh * 0.075) * liftEnv;
      const humpLift = Math.max(0, fy - peakY) * hump * liftEnv;
      const ty = clamp(fy - Math.max(bodyLift, humpLift), ceilY, fy);
      tng.push([Math.round(fx * 1000), Math.round(ty * 1000)]);
    }

    return {
      dx: Math.round(clamp(dotX, 0.03, 0.97) * 1000),
      dy: Math.round(clamp(dotY, 0.04, 0.96) * 1000),
      pose: [Math.round(open * 1000), Math.round(tFront * 1000), Math.round(tHigh * 1000), Math.round(round * 1000), Math.round(nas * 1000)],
      nas: nas >= 0.45 ? 1 : 0,
      lx: Math.round(ulX * 1000),
      uly: Math.round(ulY * 1000),
      lly: Math.round(llY * 1000),
      tx: 272,
      ty0: Math.round((ulY - 0.008) * 1000),
      ty1: Math.round(Math.min(0.540, ulY + 0.068) * 1000),
      nose, np, roof, jawP, tng, flr,
    };
  }

  function stopMouthLoop() {
    P.mouthOn = false;
    P.mouthLastMs = 0;
  }

  function syncMouthTargets(snapImmediate = false) {
    if (!P.viz || !Array.isArray(P.viz.channels)) return;
    const now = performance.now();
    let needAnim = false;
    for (let ch = 0; ch < 3; ++ch) {
      const chV = P.viz.channels[ch];
      const src = chV && chV.src;
      if (!chV || !chV.enabled || !src || src.kind !== 'voice') {
        P.mouthAnim[ch] = null;
        continue;
      }
      const lv = P.live && Array.isArray(P.live.ch) ? P.live.ch[ch] : null;
      const sounding = !!(lv && Array.isArray(lv.vp) && lv.vp.length >= 5);
      const rawBase = sounding ? lv.vp : (src.mouth && Array.isArray(src.mouth.pose) ? src.mouth.pose : null);
      if (!rawBase || rawBase.length < 5) continue;
      const basePose = rawBase.map((q) => q / 1000);
      const lvl = sounding ? Math.max(0, Math.min(1, (lv.lvl ?? 1000) / 1000)) : 0;
      const con = sounding ? (lv.con || 0) : 0;
      const age = sounding ? Math.max(0, lv.age ?? 250) : 1000;
      const syl = sounding ? (lv.syl ?? -1) : -1;
      const tdx = sounding ? ((lv.dx ?? 500) / 1000) : ((src.mouth && typeof src.mouth.dx === 'number' ? src.mouth.dx : 500) / 1000);
      const tdy = sounding ? ((lv.dy ?? 500) / 1000) : ((src.mouth && typeof src.mouth.dy === 'number' ? src.mouth.dy : 500) / 1000);
      const target = applyVoiceMouthDynamics(basePose, lvl, con, age);

      let st = P.mouthAnim[ch];
      if (!st || snapImmediate) {
        const initAge = (sounding && con > 0) ? Math.min(age, 15) : age;
        P.mouthAnim[ch] = {
          cur: [...target], basePose, lvl, con, sounding,
          syl, lastAge: age, onsetPerfMs: now - initAge,
          dotX: tdx, dotY: tdy, tDotX: tdx, tDotY: tdy,
        };
      } else {
        const newOnset = sounding && (!st.sounding || syl !== st.syl || age < st.lastAge - 5);
        st.basePose = basePose;
        st.lvl = lvl;
        st.con = con;
        st.sounding = sounding;
        st.syl = syl;
        st.lastAge = age;
        if (newOnset) {
          // Cap initial consonant visual age so 15 Hz SSE quantization never skips short consonants.
          st.onsetPerfMs = now - (con > 0 ? Math.min(age, 15) : age);
        } else if (sounding && con === 0 && age < 250 && Math.abs((now - st.onsetPerfMs) - age) > 50) {
          st.onsetPerfMs = now - age;
        }
        st.tDotX = tdx;
        st.tDotY = tdy;
        const liveAgeNow = sounding ? Math.min(250, Math.max(0, now - st.onsetPerfMs)) : 1000;
        const dynTarget = applyVoiceMouthDynamics(basePose, lvl, con, liveAgeNow);
        for (let k = 0; k < 5; ++k) {
          if (Math.abs(dynTarget[k] - st.cur[k]) > 0.002) needAnim = true;
        }
        if (Math.abs(st.tDotX - st.dotX) > 0.002 || Math.abs(st.tDotY - st.dotY) > 0.002) needAnim = true;
        if (sounding && liveAgeNow < 160) needAnim = true;
      }
    }
    if (needAnim && !P.mouthOn) {
      P.mouthLastMs = now;
      P.mouthOn = true;
      askFrame();
    }
  }

  function tickMouthAnim(nowMs) {
    const dt = P.mouthLastMs > 0 ? Math.min(120, Math.max(0, nowMs - P.mouthLastMs)) : 16;
    P.mouthLastMs = nowMs;
    let stillMoving = false;
    for (let ch = 0; ch < 3; ++ch) {
      const st = P.mouthAnim[ch];
      if (!st) continue;
      const liveAge = st.sounding ? Math.min(250, Math.max(0, nowMs - st.onsetPerfMs)) : 1000;
      const target = applyVoiceMouthDynamics(st.basePose, st.lvl, st.con, liveAge);
      const tau = (st.sounding && st.con > 0 && liveAge < 130) ? 26 : 60;
      const alpha = 1 - Math.exp(-dt / tau);
      const dotAlpha = 1 - Math.exp(-dt / 60);
      for (let k = 0; k < 5; ++k) {
        const d = target[k] - st.cur[k];
        if (Math.abs(d) < 0.002) { st.cur[k] = target[k]; }
        else { st.cur[k] += d * alpha; stillMoving = true; }
      }
      const dx = st.tDotX - st.dotX, dy = st.tDotY - st.dotY;
      if (Math.abs(dx) < 0.002) st.dotX = st.tDotX; else { st.dotX += dx * dotAlpha; stillMoving = true; }
      if (Math.abs(dy) < 0.002) st.dotY = st.tDotY; else { st.dotY += dy * dotAlpha; stillMoving = true; }
      if (st.sounding && liveAge < 160 && (st.con > 0 || liveAge < 40)) stillMoving = true;
    }
    if (!stillMoving) stopMouthLoop();
  }

  function onVizEvent(payload) {
    if (!payload || !Array.isArray(payload.channels)) return;
    P.viz = payload;
    syncMouthTargets(false);
    askRedraw();
  }

  function sendLiveState(active, useKeepalive = false) {
    if (!P.deps) return;
    const body = JSON.stringify({ clientId: P.clientId, active: !!active });
    if (useKeepalive) {
      try {
        fetch('/api/panel/live', {
          method: 'POST', credentials: 'same-origin', keepalive: true,
          headers: { 'X-OG-Web': '1', 'Content-Type': 'application/json' },
          body,
        }).catch(() => {});
      } catch (_) {}
      return;
    }
    P.deps.api('POST', '/api/panel/live', { clientId: P.clientId, active: !!active }, 0).catch(() => {});
  }

  function syncLiveSubscription() {
    const want = P.liveTabActive && !document.hidden;
    if (want) {
      if (!P.liveSubscribed) {
        P.liveSubscribed = true;
        sendLiveState(true);
      }
      if (!P.liveTimer) {
        // Keepalive every 2 s (server auto-expires after 5 s if phone screen turns off).
        P.liveTimer = setInterval(() => {
          if (P.liveTabActive && !document.hidden) sendLiveState(true);
        }, 2000);
      }
    } else {
      if (P.liveTimer) {
        clearInterval(P.liveTimer);
        P.liveTimer = null;
      }
      if (P.liveSubscribed) {
        P.liveSubscribed = false;
        sendLiveState(false);
      }
      if (P.live) {
        P.live = null;
        stopReelLoop();
        P.grandAnim = [[], [], []];
        syncMouthTargets(false);
        updateMatrixLiveDots(null);
        askRedraw();
      }
    }
  }

  function setTabActive(active) {
    P.liveTabActive = !!active;
    syncLiveSubscription();
  }

  // GRAND: the live strings ([key, level %, velocity %, ms since the strike, held]) into what is
  // drawn. The level glides to the last one told; a string that is no longer told dies away.
  function syncGrandStrings() {
    const now = performance.now();
    let any = false;
    for (let ch = 0; ch < 3; ++ch) {
      const src = P.viz && P.viz.channels && P.viz.channels[ch] && P.viz.channels[ch].src;
      const lv = P.live && Array.isArray(P.live.ch) ? P.live.ch[ch] : null;
      const told = src && src.kind === 'grand' && lv && Array.isArray(lv.k) ? lv.k : [];
      const old = src && src.kind === 'grand' ? P.grandAnim[ch] : [];
      const next = [];
      for (const [key, lvl, vel, age, held] of told) {
        let s = old.find((o) => o.key === key && !next.includes(o));
        const isNew = !s || (age < 300 && now - age > s.struckMs + 60);
        if (!s) s = { key, lvl: 0 };
        s.target = lvl / 100;
        s.vel = vel / 100;
        s.held = !!held;
        s.told = true;
        if (isNew) { s.struckMs = age < 300 ? now - age : now - 1000; s.lvl = Math.max(s.lvl, s.target); }
        next.push(s);
      }
      for (const o of old) if (!next.includes(o) && o.lvl > 0.02) { o.target = 0; o.held = false; o.told = false; next.push(o); }
      P.grandAnim[ch] = next;
      if (next.length) any = true;
    }
    if (any && !P.grandOn) {
      P.grandLastMs = now;
      P.grandOn = true;
      askFrame();
    }
    return any;
  }

  function tickGrand(nowMs) {
    const dt = Math.min(200, Math.max(0, nowMs - P.grandLastMs));
    P.grandLastMs = nowMs;
    const k = 1 - Math.exp(-dt / 70);
    let any = false;
    for (let ch = 0; ch < 3; ++ch) {
      for (const s of P.grandAnim[ch]) s.lvl += (s.target - s.lvl) * k;
      P.grandAnim[ch] = P.grandAnim[ch].filter((s) => s.target > 0 || s.held || s.lvl > 0.02);
      if (P.grandAnim[ch].length) any = true;
    }
    P.grandOn = any && !!P.live;
  }

  function stopReelLoop() {
    P.reelOn = false;
    P.reelLastMs = 0;
  }

  function anyTapeSpinning() {
    if (!P.viz || !P.live || !Array.isArray(P.live.ch)) return false;
    for (let ch = 0; ch < 3; ++ch) {
      const src = P.viz.channels && P.viz.channels[ch] && P.viz.channels[ch].src;
      const lv = P.live.ch[ch];
      if (src && src.kind === 'tape' && lv && Array.isArray(lv.h) && lv.h.length > 0) return true;
    }
    return false;
  }

  function tickReels(nowMs) {
    if (!anyTapeSpinning()) {
      stopReelLoop();
      return;
    }
    const dt = P.reelLastMs > 0 ? Math.min(200, Math.max(0, nowMs - P.reelLastMs)) : 0;
    P.reelLastMs = nowMs;
    const t = nowMs / 1000;
    for (let ch = 0; ch < 3; ++ch) {
      const src = P.viz.channels && P.viz.channels[ch] && P.viz.channels[ch].src;
      const lv = P.live.ch[ch];
      if (src && src.kind === 'tape' && lv && Array.isArray(lv.h) && lv.h.length > 0) {
        const wob = 1.0 + (src.wow || 0) * 0.35 * Math.sin(t * 2 * Math.PI * 0.6)
          + (src.flutter || 0) * 0.12 * Math.sin(t * 2 * Math.PI * 7.0);
        P.reelAngles[ch] = (P.reelAngles[ch] + (dt / 1000) * 120 * Math.max(0.05, src.speed || 1) * wob) % 36000;
      }
    }
  }

  function updateMatrixLiveDots(mxArr) {
    document.querySelectorAll('.mrow-live').forEach((el) => {
      const s = Number(el.dataset.mxSlot);
      const q = (Array.isArray(mxArr) && s >= 0 && s < mxArr.length) ? mxArr[s] : 0;
      if (Math.abs(q) < 15) {
        el.style.opacity = '0';
      } else {
        const pct = 50 + Math.max(-1, Math.min(1, q / 1000)) * 48;
        el.style.left = `calc(${pct}% - 1.5px)`;
        el.style.opacity = '0.9';
      }
    });
  }

  function updatePerfLiveUi(payload) {
    const tLive = payload && payload.tape;
    document.querySelectorAll('.tape-speed-fill').forEach((el) => {
      const sp = tLive ? Math.max(0, Math.min(100, Math.round(Math.abs(tLive.sp) / 10))) : 100;
      el.style.width = `${sp}%`;
    });
    const lLive = payload && payload.loop;
    const stNames = ['EMPTY', 'WAIT', 'REC', 'PLAY', 'OVERDUB', 'STOP', 'COUNT'];
    document.querySelectorAll('.loop-status-badge').forEach((el) => {
      if (!lLive) { el.textContent = 'EMPTY'; return; }
      const nm = stNames[lLive.st] || 'EMPTY';
      el.textContent = lLive.ci > 0 ? `${nm} ${lLive.ci}` : (lLive.sec > 0 ? `${nm} ${lLive.sec.toFixed(1)}s` : nm);
    });
    document.querySelectorAll('.loop-prog-fill').forEach((el) => {
      const pct = lLive ? Math.max(0, Math.min(100, Math.round(lLive.pos / 10))) : 0;
      el.style.width = `${pct}%`;
      el.classList.toggle('rec', !!lLive && lLive.st === 2);
      el.classList.toggle('dub', !!lLive && lLive.st === 4);
    });
  }

  function onLiveEvent(payload) {
    if (!payload || !P.liveTabActive) return;
    P.live = payload;
    const panelEl = $('viewPanel');
    if (panelEl && panelEl.classList.contains('hidden')) return;
    syncMouthTargets(false);
    updateMatrixLiveDots(payload.mx || null);
    updatePerfLiveUi(payload);
    syncGrandStrings();
    if (anyTapeSpinning()) {
      if (!P.reelOn) {
        P.reelLastMs = performance.now();
        P.reelOn = true;
        askFrame();
      }
    } else {
      stopReelLoop();
      askRedraw();
    }
  }

  function onParamEvent(payload) {
    if (!P.ps || !payload || !Array.isArray(payload.d)) return;
    let splitDirty = false;
    for (const item of payload.d) {
      const key = makeEditKey(item);
      // Skip our own echo if we already have a newer local sequence.
      if (item.src === P.clientId && typeof item.seq === 'number' && item.seq <= P.lastSentSeq) {
        continue;
      }
      applyLocalState(item);
      notifyBindings(key, item.v);
      if (item.t === 'sp') splitDirty = true;
    }
    if (splitDirty) askRedraw();
  }

  function onKeysEvent(data) {
    if (!data || !Array.isArray(data.sounding)) return;
    P.soundingNotes = data.sounding;
    askRedraw();
  }

  function onPanelEvent() {
    refreshState();
  }

  function onStepPos(stepPos) {
    if (stepPos === P.lastStepPos) return;
    P.lastStepPos = stepPos;
    document.querySelectorAll('.step-cell').forEach((el) => {
      el.classList.toggle('now', Number(el.dataset.step) === stepPos);
    });
  }

  // --- v0.99.13: Channel Key / Velocity Split & Fixed Pitch UI ---------------

  function zoneGainJs(v, lo, hi, fl, fh, domMin, domMax) {
    if (lo > hi || v < lo || v > hi) return 0;
    let g = 1;
    if (fl > 0 && lo > domMin) {
      const d = v - lo + 1;
      if (d <= fl) g *= Math.sin((d / (fl + 1)) * (Math.PI * 0.5));
    }
    if (fh > 0 && hi < domMax) {
      const d = hi - v + 1;
      if (d <= fh) g *= Math.sin((d / (fh + 1)) * (Math.PI * 0.5));
    }
    return g;
  }

  function channelKeyGainJs(sp, note) {
    if (!sp) return 1;
    return zoneGainJs(note, sp[2] ?? 0, sp[3] ?? 127, sp[4] ?? 0, sp[5] ?? 0, 0, 127);
  }

  function channelVelGainJs(sp, vel) {
    if (!sp) return 1;
    return zoneGainJs(vel, sp[6] ?? 1, sp[7] ?? 127, sp[8] ?? 0, sp[9] ?? 0, 1, 127);
  }

  function splitSummaryText(sp) {
    if (!sp) return 'ALL';
    const hasKey = (sp[2] ?? 0) > 0 || (sp[3] ?? 127) < 127;
    const hasVel = (sp[6] ?? 1) > 1 || (sp[7] ?? 127) < 127;
    const fixed = (sp[0] ?? 1) < 0.5;
    if (hasKey) return `${midiNoteName(sp[2])}–${midiNoteName(sp[3])}`;
    if (fixed) return `FIX ${midiNoteName(sp[1])}`;
    if (hasVel) return `V${sp[6]}–${sp[7]}`;
    return 'ALL';
  }

  function syncKeysSplit() {
    if (window.OGKeys && window.OGKeys.setSplitInfo && P.ps) {
      window.OGKeys.setSplitInfo(P.ps.channels);
    }
  }

  function applySplitBatch(edits) {
    edits.forEach((e) => {
      applyLocalState(e);
      notifyBindings(makeEditKey(e), e.v);
      queueEdit(e, true);
    });
    askRedraw();
    if (isMobile()) renderPanelViews();
    else renderPcSplitCard();
  }

  function drawSplitCanvas(cv, mode, focusCh = -1) {
    if (!cv || !P.ps) return;
    const dpr = Math.min(window.devicePixelRatio || 1, 2);
    const w = Math.max(200, Math.round(cv.clientWidth || 600));
    const h = Math.max(96, Math.round(cv.clientHeight || 112));
    if (cv.width !== Math.round(w * dpr) || cv.height !== Math.round(h * dpr)) {
      cv.width = Math.round(w * dpr);
      cv.height = Math.round(h * dpr);
    }
    const ctx = cv.getContext('2d');
    if (!ctx) return;
    ctx.setTransform(dpr, 0, 0, dpr, 0, 0);
    ctx.clearRect(0, 0, w, h);

    const isKey = mode === 'key';
    const padL = 26, padR = 8, padT = 6, rulerH = 22;
    const bw = Math.max(40, w - padL - padR);
    const lanesH = h - padT - rulerH - 4;
    const laneH = Math.floor((lanesH - 6) / 3);
    const laneStep = laneH + 3;
    const domMin = isKey ? 0 : 1;
    const domMax = 127;
    const domCount = domMax - domMin + 1;
    const xOf = (v) => padL + ((v - domMin) / domCount) * bw;
    const xEnd = (v) => padL + ((v - domMin + 1) / domCount) * bw;

    // Background grid (octave lines or velocity quarters)
    ctx.fillStyle = themePal().vizBg;
    ctx.fillRect(padL, padT, bw, lanesH);
    if (isKey) {
      for (let o = 0; o <= 10; ++o) {
        const n = o * 12;
        if (n > 127) break;
        const gx = xOf(n);
        ctx.strokeStyle = n === 60 ? hexAlpha(themePal().text, 0.22) : hexAlpha(themePal().text, 0.06);
        ctx.lineWidth = 1;
        ctx.beginPath(); ctx.moveTo(gx, padT); ctx.lineTo(gx, padT + lanesH); ctx.stroke();
      }
    } else {
      [1, 32, 64, 96, 127].forEach((v) => {
        const gx = xOf(v);
        ctx.strokeStyle = v === 64 ? hexAlpha(themePal().text, 0.18) : hexAlpha(themePal().text, 0.06);
        ctx.lineWidth = 1;
        ctx.beginPath(); ctx.moveTo(gx, padT); ctx.lineTo(gx, padT + lanesH); ctx.stroke();
      });
    }

    // 3 Channel Lanes
    for (let ch = 0; ch < 3; ++ch) {
      const cp = P.ps.channels[ch];
      const sp = cp.split || [1, 60, 0, 127, 0, 0, 1, 127, 0, 0];
      const col = CH_COLORS[ch];
      const ly = padT + ch * laneStep;
      const isFocus = focusCh < 0 || focusCh === ch;

      // Lane track frame
      ctx.fillStyle = isFocus ? hexAlpha(themePal().text, 0.025) : hexAlpha(themePal().text, 0.01);
      ctx.fillRect(padL, ly, bw, laneH);
      ctx.strokeStyle = focusCh === ch ? col : hexAlpha(themePal().text, 0.08);
      ctx.lineWidth = 1;
      ctx.strokeRect(padL + 0.5, ly + 0.5, bw - 1, laneH - 1);

      // Channel label A / B / C
      ctx.font = '700 11px JetBrains Mono, monospace';
      ctx.fillStyle = cp.enabled ? col : themePal().text3;
      ctx.textAlign = 'center';
      ctx.textBaseline = 'middle';
      ctx.fillText(CH_NAMES[ch], padL * 0.5, ly + laneH * 0.5);

      if (!cp.enabled) continue;

      const lo = isKey ? sp[2] : sp[6];
      const hi = isKey ? sp[3] : sp[7];
      const fl = isKey ? sp[4] : sp[8];
      const fh = isKey ? sp[5] : sp[9];

      // Draw exact equal-power trapezoid curve
      const x0 = xOf(lo);
      const x1 = xEnd(hi);
      const topY = ly + 2;
      const botY = ly + laneH - 2;
      const effH = Math.max(4, botY - topY);

      ctx.save();
      ctx.beginPath();
      ctx.moveTo(x0, botY);
      const steps = Math.max(2, Math.min(256, hi - lo + 1));
      for (let s = 0; s <= steps; ++s) {
        const v = lo + Math.round((s / steps) * (hi - lo));
        const g = isKey ? channelKeyGainJs(sp, v) : channelVelGainJs(sp, v);
        const px = s === 0 ? x0 : (s === steps ? x1 : xOf(v + 0.5));
        ctx.lineTo(px, botY - g * effH);
      }
      ctx.lineTo(x1, botY);
      ctx.closePath();
      ctx.fillStyle = col;
      ctx.globalAlpha = isFocus ? 0.34 : 0.16;
      ctx.fill();
      ctx.globalAlpha = isFocus ? 0.95 : 0.45;
      ctx.strokeStyle = col;
      ctx.lineWidth = 1.5;
      ctx.stroke();

      // Edge drag handles (left/right vertical grips + fade markers)
      ctx.fillStyle = CH_LIGHT[ch];
      ctx.fillRect(x0 - 1.5, topY, 3, effH);
      ctx.fillRect(x1 - 1.5, topY, 3, effH);
      if (lo > domMin) {
        const fxL = xOf(Math.min(hi, lo + fl));
        ctx.beginPath(); ctx.arc(fxL, topY + 2, 3, 0, Math.PI * 2); ctx.fill();
      }
      if (hi < domMax) {
        const fxR = xEnd(Math.max(lo, hi - fh));
        ctx.beginPath(); ctx.arc(fxR, topY + 2, 3, 0, Math.PI * 2); ctx.fill();
      }

      // Fixed-pitch marker in KEY mode
      if (isKey && sp[0] < 0.5) {
        const fpx = xOf(sp[1] + 0.5);
        ctx.strokeStyle = themePal().highlight;
        ctx.lineWidth = 1.5;
        ctx.beginPath(); ctx.moveTo(fpx, ly + 1); ctx.lineTo(fpx, ly + laneH - 1); ctx.stroke();
        ctx.fillStyle = themePal().highlight;
        ctx.font = '700 9px JetBrains Mono, monospace';
        ctx.textAlign = 'left';
        ctx.textBaseline = 'top';
        ctx.fillText(`FIX ${midiNoteName(sp[1])}`, Math.min(padL + bw - 46, fpx + 3), ly + 2);
      }
      ctx.restore();
    }

    // Bottom Piano Keyboard / Velocity Ruler
    const ry = padT + lanesH + 3;
    if (isKey) {
      const BLACK_MASK = 0x54A; // C#, D#, F#, G#, A#
      for (let n = 0; n < 128; ++n) {
        const kx = xOf(n);
        const kw = Math.max(1, xEnd(n) - kx);
        const black = Boolean((BLACK_MASK >> (n % 12)) & 1);
        const sounding = P.soundingNotes.includes(n);
        ctx.fillStyle = sounding ? themePal().highlight : (black ? themePal().surface2 : themePal().line2);
        ctx.fillRect(kx, ry, Math.max(1, kw - 0.3), black ? rulerH * 0.62 : rulerH - 2);
        if (n % 12 === 0) {
          ctx.fillStyle = n === 60 ? themePal().highlight : themePal().text3;
          ctx.font = '700 8.5px JetBrains Mono, monospace';
          ctx.textAlign = 'left';
          ctx.textBaseline = 'bottom';
          ctx.fillText(`C${Math.floor(n / 12) - 1}`, kx + 1, ry + rulerH - 1);
        }
      }
      // Live sounding note vertical lines across all 3 lanes
      P.soundingNotes.forEach((n) => {
        if (n < 0 || n > 127) return;
        const sx = xOf(n + 0.5);
        ctx.strokeStyle = hexAlpha(themePal().text, 0.9);
        ctx.lineWidth = 1.5;
        ctx.beginPath(); ctx.moveTo(sx, padT); ctx.lineTo(sx, ry + rulerH - 2); ctx.stroke();
      });
    } else {
      ctx.fillStyle = themePal().surface2;
      ctx.fillRect(padL, ry, bw, rulerH - 4);
      ctx.fillStyle = themePal().text2;
      ctx.font = '700 9.5px JetBrains Mono, monospace';
      ctx.textBaseline = 'middle';
      [1, 32, 64, 96, 127].forEach((v) => {
        ctx.textAlign = v === 1 ? 'left' : (v === 127 ? 'right' : 'center');
        ctx.fillText(String(v), v === 127 ? xEnd(127) : xOf(v), ry + (rulerH - 4) * 0.5);
      });
    }
  }

  function attachSplitCanvasDrag(cv, getMode, focusCh = -1) {
    let drag = null;
    const geom = () => {
      const rect = cv.getBoundingClientRect();
      const padL = 26, padR = 8, padT = 6, rulerH = 22;
      const bw = Math.max(40, rect.width - padL - padR);
      const lanesH = rect.height - padT - rulerH - 4;
      const laneH = Math.floor((lanesH - 6) / 3);
      const laneStep = laneH + 3;
      return { rect, padL, padT, bw, laneH, laneStep };
    };
    const valAtX = (x, g, isKey) => {
      const domMin = isKey ? 0 : 1, domCount = isKey ? 128 : 127;
      const norm = Math.max(0, Math.min(0.9999, (x - g.padL) / g.bw));
      return Math.max(domMin, Math.min(127, domMin + Math.floor(norm * domCount)));
    };
    cv.addEventListener('pointerdown', (e) => {
      if (!P.ps) return;
      const isKey = getMode() === 'key';
      const g = geom();
      const x = e.clientX - g.rect.left;
      const y = e.clientY - g.rect.top;
      const ch = Math.floor((y - g.padT) / g.laneStep);
      if (ch < 0 || ch > 2 || !P.ps.channels[ch].enabled) return;
      const sp = P.ps.channels[ch].split;
      if (!sp) return;
      const domMin = isKey ? 0 : 1, domCount = isKey ? 128 : 127;
      const xOf = (v) => g.padL + ((v - domMin) / domCount) * g.bw;
      const xEnd = (v) => g.padL + ((v - domMin + 1) / domCount) * g.bw;
      const loIdx = isKey ? 2 : 6, hiIdx = isKey ? 3 : 7, flIdx = isKey ? 4 : 8, fhIdx = isKey ? 5 : 9;
      const lo = sp[loIdx], hi = sp[hiIdx], fl = sp[flIdx], fh = sp[fhIdx];
      const x0 = xOf(lo), x1 = xEnd(hi);
      const fxL = xOf(Math.min(hi, lo + fl));
      const fxR = xEnd(Math.max(lo, hi - fh));
      const localY = y - (g.padT + ch * g.laneStep);

      let kind = 'move';
      if (localY < g.laneH * 0.45 && lo > domMin && Math.abs(x - fxL) <= 10 && Math.abs(x - x0) > 6) kind = 'fl';
      else if (localY < g.laneH * 0.45 && hi < 127 && Math.abs(x - fxR) <= 10 && Math.abs(x - x1) > 6) kind = 'fh';
      else if (Math.abs(x - x0) <= 10) kind = 'lo';
      else if (Math.abs(x - x1) <= 10) kind = 'hi';
      else if (x < x0) kind = 'lo';
      else if (x > x1) kind = 'hi';

      e.preventDefault();
      try { cv.setPointerCapture(e.pointerId); } catch (_) {}
      drag = { ch, kind, isKey, startV: valAtX(x, g, isKey), origLo: lo, origHi: hi, loIdx, hiIdx, flIdx, fhIdx };
      cv.style.setProperty('--ctrl-col', CH_COLORS[ch]);
    });

    const onMove = (e, commit) => {
      if (!drag || !P.ps) return;
      const g = geom();
      const v = valAtX(e.clientX - g.rect.left, g, drag.isKey);
      const sp = P.ps.channels[drag.ch].split;
      const domMin = drag.isKey ? 0 : 1;
      const maxFade = drag.isKey ? 24 : 64;
      const fmt = (n) => drag.isKey ? midiNoteName(n) : String(n);
      const edits = [];
      let hudText = '';
      if (drag.kind === 'lo') {
        const nl = Math.max(domMin, Math.min(sp[drag.hiIdx], v));
        edits.push({ t: 'sp', ch: drag.ch, i: drag.loIdx, v: nl });
        hudText = `LO ${fmt(nl)} – ${fmt(sp[drag.hiIdx])}`;
      } else if (drag.kind === 'hi') {
        const nh = Math.max(sp[drag.loIdx], Math.min(127, v));
        edits.push({ t: 'sp', ch: drag.ch, i: drag.hiIdx, v: nh });
        hudText = `${fmt(sp[drag.loIdx])} – HI ${fmt(nh)}`;
      } else if (drag.kind === 'fl') {
        const nfl = Math.max(0, Math.min(maxFade, v - sp[drag.loIdx]));
        edits.push({ t: 'sp', ch: drag.ch, i: drag.flIdx, v: nfl });
        hudText = `FADE LO ${nfl}${drag.isKey ? ' st' : ''}`;
      } else if (drag.kind === 'fh') {
        const nfh = Math.max(0, Math.min(maxFade, sp[drag.hiIdx] - v));
        edits.push({ t: 'sp', ch: drag.ch, i: drag.fhIdx, v: nfh });
        hudText = `FADE HI ${nfh}${drag.isKey ? ' st' : ''}`;
      } else {
        const span = drag.origHi - drag.origLo;
        const nl = Math.max(domMin, Math.min(127 - span, drag.origLo + (v - drag.startV)));
        const nh = nl + span;
        edits.push({ t: 'sp', ch: drag.ch, i: drag.loIdx, v: nl });
        edits.push({ t: 'sp', ch: drag.ch, i: drag.hiIdx, v: nh });
        hudText = `${fmt(nl)} – ${fmt(nh)}`;
      }
      edits.forEach((ed) => {
        applyLocalState(ed);
        notifyBindings(makeEditKey(ed), ed.v);
        queueEdit(ed, commit);
      });
      drawSplitCanvas(cv, getMode(), focusCh);
      if (!commit) showDragHud(cv, `CH ${CH_NAMES[drag.ch]} · ${drag.isKey ? 'KEY' : 'VEL'}`, hudText, false);
    };

    cv.addEventListener('pointermove', (e) => { if (drag) onMove(e, false); });
    const endDrag = (e) => {
      if (!drag) return;
      onMove(e, true);
      drag = null;
      hideDragHud();
    };
    cv.addEventListener('pointerup', endDrag);
    cv.addEventListener('pointercancel', () => { drag = null; hideDragHud(); });
  }

  function makeNoteSelect(val, onChange) {
    const sel = document.createElement('select');
    sel.className = 'split-sel';
    for (let n = 0; n < 128; ++n) {
      const o = document.createElement('option');
      o.value = String(n);
      o.textContent = midiNoteName(n);
      sel.appendChild(o);
    }
    sel.value = String(val);
    sel.onchange = () => onChange(Number(sel.value));
    return sel;
  }

  function makeNumInput(val, min, max, onChange) {
    const inp = document.createElement('input');
    inp.type = 'number';
    inp.className = 'split-num';
    inp.min = String(min);
    inp.max = String(max);
    inp.value = String(Math.round(val));
    inp.onchange = () => {
      const nv = Math.max(min, Math.min(max, Math.round(Number(inp.value) || min)));
      inp.value = String(nv);
      onChange(nv);
    };
    return inp;
  }

  function renderPcSplitCard() {
    const card = $('panelSplitCard');
    if (!card || !P.ps) return;
    card.innerHTML = '';
    card.classList.toggle('collapsed', !P.splitOpen);

    const head = document.createElement('div');
    head.className = 'pcard-head split-head';
    const title = document.createElement('span');
    title.className = 'pcard-title';
    title.textContent = tr('web.panel_split_title');

    const tabs = document.createElement('div');
    tabs.className = 'split-tabs';
    [['key', 'KEY'], ['vel', 'VEL']].forEach(([id, lbl]) => {
      const b = document.createElement('button');
      b.type = 'button';
      b.className = 'mini-pill split-tab' + (P.splitTab === id ? ' active' : '');
      b.textContent = lbl;
      b.onclick = () => { P.splitTab = id; renderPcSplitCard(); };
      tabs.appendChild(b);
    });

    const presets = document.createElement('div');
    presets.className = 'split-presets';
    const addPreset = (lbl, fn) => {
      const b = document.createElement('button');
      b.type = 'button';
      b.className = 'split-preset-btn';
      b.textContent = lbl;
      b.onclick = fn;
      presets.appendChild(b);
    };
    if (P.splitTab === 'key') {
      addPreset('ALL', () => {
        const eds = [];
        for (let ch = 0; ch < 3; ++ch) {
          eds.push({ t: 'sp', ch, i: 2, v: 0 }, { t: 'sp', ch, i: 3, v: 127 }, { t: 'sp', ch, i: 4, v: 0 }, { t: 'sp', ch, i: 5, v: 0 });
        }
        applySplitBatch(eds);
      });
      addPreset('2-WAY C4', () => applySplitBatch([
        { t: 'sp', ch: 0, i: 2, v: 0 }, { t: 'sp', ch: 0, i: 3, v: 59 }, { t: 'sp', ch: 0, i: 4, v: 0 }, { t: 'sp', ch: 0, i: 5, v: 0 },
        { t: 'sp', ch: 1, i: 2, v: 60 }, { t: 'sp', ch: 1, i: 3, v: 127 }, { t: 'sp', ch: 1, i: 4, v: 0 }, { t: 'sp', ch: 1, i: 5, v: 0 },
      ]));
      addPreset('3-WAY XF', () => applySplitBatch([
        { t: 'sp', ch: 0, i: 2, v: 0 }, { t: 'sp', ch: 0, i: 3, v: 53 }, { t: 'sp', ch: 0, i: 4, v: 0 }, { t: 'sp', ch: 0, i: 5, v: 6 },
        { t: 'sp', ch: 1, i: 2, v: 48 }, { t: 'sp', ch: 1, i: 3, v: 71 }, { t: 'sp', ch: 1, i: 4, v: 6 }, { t: 'sp', ch: 1, i: 5, v: 6 },
        { t: 'sp', ch: 2, i: 2, v: 66 }, { t: 'sp', ch: 2, i: 3, v: 127 }, { t: 'sp', ch: 2, i: 4, v: 6 }, { t: 'sp', ch: 2, i: 5, v: 0 },
      ]));
    } else {
      addPreset('ALL', () => {
        const eds = [];
        for (let ch = 0; ch < 3; ++ch) {
          eds.push({ t: 'sp', ch, i: 6, v: 1 }, { t: 'sp', ch, i: 7, v: 127 }, { t: 'sp', ch, i: 8, v: 0 }, { t: 'sp', ch, i: 9, v: 0 });
        }
        applySplitBatch(eds);
      });
      addPreset('SOFT / HARD', () => applySplitBatch([
        { t: 'sp', ch: 0, i: 6, v: 1 }, { t: 'sp', ch: 0, i: 7, v: 80 }, { t: 'sp', ch: 0, i: 8, v: 0 }, { t: 'sp', ch: 0, i: 9, v: 20 },
        { t: 'sp', ch: 1, i: 6, v: 61 }, { t: 'sp', ch: 1, i: 7, v: 127 }, { t: 'sp', ch: 1, i: 8, v: 20 }, { t: 'sp', ch: 1, i: 9, v: 0 },
      ]));
    }

    const tog = document.createElement('button');
    tog.type = 'button';
    tog.className = 'pblock-more';
    tog.textContent = P.splitOpen ? '▾' : '▸';
    tog.onclick = () => { P.splitOpen = !P.splitOpen; renderPcSplitCard(); };

    head.append(title, tabs, presets, tog);
    card.appendChild(head);
    if (!P.splitOpen) return;

    const body = document.createElement('div');
    body.className = 'split-body';

    const cvWrap = document.createElement('div');
    cvWrap.className = 'split-canvas-wrap';
    const cv = document.createElement('canvas');
    cv.className = 'split-canvas';
    cvWrap.appendChild(cv);
    attachSplitCanvasDrag(cv, () => P.splitTab, -1);
    const redraw = () => drawSplitCanvas(cv, P.splitTab, -1);
    P.vizUpdaters.push(redraw);
    body.appendChild(cvWrap);

    const rows = document.createElement('div');
    rows.className = 'split-rows';
    for (let ch = 0; ch < 3; ++ch) {
      const cp = P.ps.channels[ch];
      const sp = cp.split || [1, 60, 0, 127, 0, 0, 1, 127, 0, 0];
      const row = document.createElement('div');
      row.className = 'split-row' + (cp.enabled ? '' : ' is-off');
      const badge = document.createElement('span');
      badge.className = 'split-ch-badge';
      badge.style.color = CH_COLORS[ch];
      badge.textContent = CH_NAMES[ch];
      row.appendChild(badge);

      const isKey = P.splitTab === 'key';
      const sendSp = (idx, v) => {
        const ed = { t: 'sp', ch, i: idx, v };
        applyLocalState(ed);
        notifyBindings(makeEditKey(ed), v);
        queueEdit(ed, true);
        redraw();
      };
      if (isKey) {
        const loSel = makeNoteSelect(sp[2], (v) => sendSp(2, v));
        const hiSel = makeNoteSelect(sp[3], (v) => sendSp(3, v));
        const flInp = makeNumInput(sp[4], 0, 24, (v) => sendSp(4, v));
        const fhInp = makeNumInput(sp[5], 0, 24, (v) => sendSp(5, v));
        const trkBtn = document.createElement('button');
        trkBtn.type = 'button';
        trkBtn.className = 'split-trk-btn' + (sp[0] >= 0.5 ? ' on' : '');
        trkBtn.textContent = sp[0] >= 0.5 ? 'TRK' : 'FIX';
        trkBtn.title = tr('web.panel_key_track');
        const fixSel = makeNoteSelect(sp[1], (v) => sendSp(1, v));
        fixSel.classList.toggle('hidden', sp[0] >= 0.5);
        trkBtn.onclick = () => {
          const nv = (P.ps.channels[ch].split[0] >= 0.5) ? 0 : 1;
          sendSp(0, nv);
          trkBtn.classList.toggle('on', nv >= 0.5);
          trkBtn.textContent = nv >= 0.5 ? 'TRK' : 'FIX';
          fixSel.classList.toggle('hidden', nv >= 0.5);
        };
        registerBinding(`sp:${ch}:0`, { update: (v) => { trkBtn.classList.toggle('on', v >= 0.5); trkBtn.textContent = v >= 0.5 ? 'TRK' : 'FIX'; fixSel.classList.toggle('hidden', v >= 0.5); redraw(); } });
        registerBinding(`sp:${ch}:1`, { update: (v) => { fixSel.value = String(Math.round(v)); redraw(); } });
        registerBinding(`sp:${ch}:2`, { update: (v) => { loSel.value = String(Math.round(v)); redraw(); } });
        registerBinding(`sp:${ch}:3`, { update: (v) => { hiSel.value = String(Math.round(v)); redraw(); } });
        registerBinding(`sp:${ch}:4`, { update: (v) => { if (document.activeElement !== flInp) flInp.value = String(Math.round(v)); redraw(); } });
        registerBinding(`sp:${ch}:5`, { update: (v) => { if (document.activeElement !== fhInp) fhInp.value = String(Math.round(v)); redraw(); } });
        const lbl = (t) => { const s = document.createElement('span'); s.className = 'split-lbl'; s.textContent = t; return s; };
        row.append(lbl('LO'), loSel, lbl('HI'), hiSel, lbl('FL'), flInp, lbl('FH'), fhInp, trkBtn, fixSel);
      } else {
        const loInp = makeNumInput(sp[6], 1, 127, (v) => sendSp(6, v));
        const hiInp = makeNumInput(sp[7], 1, 127, (v) => sendSp(7, v));
        const flInp = makeNumInput(sp[8], 0, 64, (v) => sendSp(8, v));
        const fhInp = makeNumInput(sp[9], 0, 64, (v) => sendSp(9, v));
        registerBinding(`sp:${ch}:6`, { update: (v) => { if (document.activeElement !== loInp) loInp.value = String(Math.round(v)); redraw(); } });
        registerBinding(`sp:${ch}:7`, { update: (v) => { if (document.activeElement !== hiInp) hiInp.value = String(Math.round(v)); redraw(); } });
        registerBinding(`sp:${ch}:8`, { update: (v) => { if (document.activeElement !== flInp) flInp.value = String(Math.round(v)); redraw(); } });
        registerBinding(`sp:${ch}:9`, { update: (v) => { if (document.activeElement !== fhInp) fhInp.value = String(Math.round(v)); redraw(); } });
        const lbl = (t) => { const s = document.createElement('span'); s.className = 'split-lbl'; s.textContent = t; return s; };
        row.append(lbl('LO'), loInp, lbl('HI'), hiInp, lbl('FL'), flInp, lbl('FH'), fhInp);
      }
      rows.appendChild(row);
    }
    body.appendChild(rows);
    card.appendChild(body);
    requestAnimationFrame(redraw);
  }

  function buildMobileSplitView(ch, col) {
    const wrap = document.createElement('div');
    wrap.className = 'mob-split-wrap';

    const bar = document.createElement('div');
    bar.className = 'mob-split-bar';
    const seg = document.createElement('div');
    seg.className = 'split-tabs mob';
    [['key', 'KEY'], ['vel', 'VEL']].forEach(([id, lbl]) => {
      const b = document.createElement('button');
      b.type = 'button';
      b.className = 'split-tab' + (P.splitTab === id ? ' active' : '');
      b.style.setProperty('--pill-col', col);
      b.textContent = lbl;
      b.onclick = () => { P.splitTab = id; renderPanelViews(); };
      seg.appendChild(b);
    });
    bar.appendChild(seg);
    const rst = document.createElement('button');
    rst.type = 'button';
    rst.className = 'kbar-btn';
    rst.textContent = 'FULL';
    rst.onclick = () => applySplitBatch([
      { t: 'sp', ch, i: 2, v: 0 }, { t: 'sp', ch, i: 3, v: 127 }, { t: 'sp', ch, i: 4, v: 0 }, { t: 'sp', ch, i: 5, v: 0 },
      { t: 'sp', ch, i: 6, v: 1 }, { t: 'sp', ch, i: 7, v: 127 }, { t: 'sp', ch, i: 8, v: 0 }, { t: 'sp', ch, i: 9, v: 0 },
    ]);
    bar.appendChild(rst);
    wrap.appendChild(bar);

    const cvWrap = document.createElement('div');
    cvWrap.className = 'split-canvas-wrap mob';
    const cv = document.createElement('canvas');
    cv.className = 'split-canvas';
    cvWrap.appendChild(cv);
    attachSplitCanvasDrag(cv, () => P.splitTab, ch);
    const redraw = () => drawSplitCanvas(cv, P.splitTab, ch);
    P.vizUpdaters.push(redraw);
    wrap.appendChild(cvWrap);

    if (P.schema.split && P.schema.split.length) {
      const sp = P.ps.channels[ch].split || [1, 60, 0, 127, 0, 0, 1, 127, 0, 0];
      const grid = document.createElement('div');
      grid.className = 'knobs-grid-mobile';
      const idxs = P.splitTab === 'key'
        ? (sp[0] < 0.5 ? [0, 1, 2, 3, 4, 5] : [0, 2, 3, 4, 5])
        : [6, 7, 8, 9];
      idxs.forEach((i) => {
        const d = P.schema.split[i];
        if (!d) return;
        grid.appendChild(createParamControl(d, { t: 'sp', ch, i }, col, {
          cardClass: 'kcard',
          onChange: () => { if (i === 0) renderPanelViews(); else redraw(); },
        }));
      });
      wrap.appendChild(grid);
    }
    requestAnimationFrame(redraw);
    return wrap;
  }

  // --- v0.99.1.3: Material Picker, SAMP/TAPE Zone Editor & VECTOR XY Path Drag ---

  const NOTE_NAMES_12 = ['C', 'C#', 'D', 'D#', 'E', 'F', 'F#', 'G', 'G#', 'A', 'A#', 'B'];
  function midiNoteName(n) {
    const v = Math.max(0, Math.min(127, Math.round(n || 0)));
    return `${NOTE_NAMES_12[v % 12]}${Math.floor(v / 12) - 1}`;
  }
  function findModeParamIdx(mSchema, key) {
    if (!mSchema || !Array.isArray(mSchema.params)) return -1;
    const found = mSchema.params.find((p) => p.k === key);
    return found ? found.i : -1;
  }
  function shortBaseName(p) {
    if (!p) return '—';
    if (p.startsWith('builtin:') || p.startsWith('image:')) return p;
    return p.split('/').pop() || p;
  }

  const MP = { open: false, opts: null, folder: 'Samples', sub: '', q: '', items: [], reqSeq: 0,
    dir: '', dirs: [], nav: false, navDirs: {} };  // v0.99.8: folders of Samples / Tapes / Tables
  const MP_NAV = ['Samples', 'Tapes', 'Tables'];
  const mpParent = (d) => { const i = d.lastIndexOf('/'); return i < 0 ? '' : d.slice(0, i); };
  function mpSetDir(dir) {
    MP.dir = dir;
    MP.navDirs[MP.folder] = dir;
    fetchMaterialPickerList();
  }

  function closeMaterialPicker() {
    MP.open = false;
    MP.opts = null;
    const el = $('matPickerModal');
    if (el) el.classList.add('hidden');
    if (P.deps && P.deps.stopAudioPreview) P.deps.stopAudioPreview();
  }

  function updatePickerAudioUi() {
    if (!MP.open) return;
    const playing = P.deps && P.deps.getPlayingRel ? P.deps.getPlayingRel() : '';
    document.querySelectorAll('#matPickerList .mat-play-btn').forEach((btn) => {
      const on = playing && btn.dataset.rel === playing;
      btn.classList.toggle('playing', !!on);
      btn.textContent = on ? '■' : '▶';
    });
    document.querySelectorAll('.zone-play-btn').forEach((btn) => {
      const on = playing && btn.dataset.rel === playing;
      btn.classList.toggle('playing', !!on);
      btn.textContent = on ? '■' : '▶';
    });
  }

  async function fetchMaterialPickerList() {
    if (!MP.open || !MP.opts || !P.deps) return;
    const seq = ++MP.reqSeq;
    // v0.99.8: one folder at a time (tape sets: Tapes/ itself, as before)
    const nav = MP_NAV.includes(MP.folder) && MP.opts.kind !== 'tapeset';
    const params = new URLSearchParams({
      folder: MP.folder,
      sub: nav ? '' : MP.sub,
      q: MP.q,
      sort: 'name',
      offset: '0',
      limit: nav ? '400' : '120',
    });
    if (nav) {
      params.set('nav', '1');
      params.set('dir', MP.dir);
    }
    const { status, data } = await P.deps.api('GET', `/api/files?${params.toString()}`);
    if (seq !== MP.reqSeq || !MP.open) return;
    if (nav && status === 404 && data && data.missingFolder && MP.dir) {
      mpSetDir('');
      return;
    }
    if (status !== 200 || !data || !data.ok) return;
    MP.nav = !!data.nav;
    MP.dirs = data.folders || [];

    const subSel = $('matPickerSub');
    const subs = data.subfolders || [];
    if (!MP.nav && subs.length > 0 && (MP.folder === 'Tapes' || MP.folder === 'Images')) {
      subSel.classList.remove('hidden');
      subSel.innerHTML = `<option value="">${escHtml(tr('web.pb_all'))}</option>`;
      subs.forEach((sf) => {
        const o = document.createElement('option');
        o.value = sf; o.textContent = sf;
        subSel.appendChild(o);
      });
      subSel.value = MP.sub;
    } else {
      subSel.classList.add('hidden');
    }

    let files = data.files || [];
    const k = MP.opts.kind;
    if (k === 'tapeset') files = files.filter((f) => f.kind === 'tapeset');
    else if (k === 'sample' || k === 'zone_add' || k === 'zone_file') files = files.filter((f) => f.kind === 'wav');
    else if (k === 'image') files = files.filter((f) => f.kind === 'image');
    else if (k === 'table' || k === 'wave') files = files.filter((f) => f.kind === 'wav');
    MP.items = files;
    renderMaterialPickerList();
  }

  function renderMaterialPickerList() {
    const listEl = $('matPickerList');
    const footEl = $('matPickerFoot');
    if (!listEl || !MP.opts) return;
    listEl.innerHTML = '';
    const curPath = MP.opts.current || '';
    const isImg = MP.opts.kind === 'image';
    listEl.className = 'mat-list' + (isImg ? ' img-grid' : '');

    // v0.99.8: where it is, then up and the folders in it
    if (MP.nav && !isImg) {
      const cr = document.createElement('div');
      cr.className = 'mat-crumbs';
      const segs = MP.dir ? MP.dir.split('/') : [];
      const seg = (label, dir, last) => {
        const b = document.createElement('button');
        b.type = 'button';
        b.className = 'mat-crumb' + (last ? ' cur' : '');
        b.textContent = label;
        if (!last) b.onclick = () => mpSetDir(dir);
        cr.appendChild(b);
      };
      seg(MP.folder, '', segs.length === 0);
      segs.forEach((sname, i) => {
        const sp = document.createElement('span');
        sp.className = 'mat-crumb-sep';
        sp.textContent = '/';
        cr.appendChild(sp);
        seg(sname, segs.slice(0, i + 1).join('/'), i === segs.length - 1);
      });
      listEl.appendChild(cr);
      const dirRow = (label, cls, fn) => {
        const r = document.createElement('div');
        r.className = 'mat-row mat-dir ' + cls;
        const ic = document.createElement('span');
        ic.className = 'mat-kind-tag';
        ic.textContent = cls === 'up' ? '↑' : 'DIR';
        const nm = document.createElement('div');
        nm.className = 'mat-row-info';
        nm.innerHTML = '<div class="mat-row-name"></div>';
        nm.firstChild.textContent = label;
        r.append(ic, nm);
        r.onclick = fn;
        listEl.appendChild(r);
      };
      if (MP.dir) dirRow(tr('web.files_up'), 'up', () => mpSetDir(mpParent(MP.dir)));
      const q = MP.q.toLowerCase();
      MP.dirs.filter((d) => !q || d.name.toLowerCase().includes(q))
        .forEach((d) => dirRow(d.name + '/', 'dir', () => mpSetDir(MP.dir ? `${MP.dir}/${d.name}` : d.name)));
    }

    if (MP.items.length === 0) {
      const e = document.createElement('div');
      e.className = 'pb-empty';
      e.textContent = tr('web.mat_none');
      listEl.appendChild(e);
      if (footEl) footEl.textContent = MP.nav ? `${MP.folder}/${MP.dir ? MP.dir + '/' : ''}` : '';
      return;
    }

    const playing = P.deps && P.deps.getPlayingRel ? P.deps.getPlayingRel() : '';
    MP.items.forEach((f) => {
      const isCur = curPath && curPath === f.rel;
      if (isImg) {
        const card = document.createElement('button');
        card.type = 'button';
        card.className = 'mat-img-card' + (isCur ? ' active' : '');
        const img = document.createElement('img');
        img.loading = 'lazy';
        img.src = `/api/files/download?path=${encodeURIComponent(f.rel)}&inline=1`;
        img.alt = f.name;
        const cap = document.createElement('div');
        cap.className = 'mat-img-cap';
        cap.textContent = f.name;
        card.append(img, cap);
        card.onclick = () => selectMaterialPath(f.rel);
        listEl.appendChild(card);
        return;
      }

      const minF = MP.opts.minFrames || 0;
      const tooLong = !!f.tooLong;  // v0.99.8: a patch cannot hold its path
      const unreadable = f.kind === 'wav' && f.readable === false;  // v0.99.9: a compressed AIFF-C, a broken file
      const tooShort = tooLong || unreadable || (minF > 0 && f.kind === 'wav' && typeof f.frames === 'number' && f.frames > 0 && f.frames < minF);

      const row = document.createElement('div');
      row.className = 'mat-row' + (isCur && !tooShort ? ' active' : '') + (tooShort ? ' disabled' : '');
      if (tooShort) row.setAttribute('aria-disabled', 'true');

      if (f.kind === 'wav') {
        const pBtn = document.createElement('button');
        pBtn.type = 'button';
        pBtn.className = 'mat-play-btn' + (playing === f.rel ? ' playing' : '');
        pBtn.dataset.rel = f.rel;
        pBtn.textContent = playing === f.rel ? '■' : '▶';
        pBtn.onclick = (ev) => {
          ev.stopPropagation();
          if (P.deps && P.deps.toggleAudioPreview) P.deps.toggleAudioPreview(f.rel);
        };
        row.appendChild(pBtn);
      } else {
        const badge = document.createElement('span');
        badge.className = 'mat-kind-tag';
        badge.textContent = f.kind === 'tapeset' ? 'SET' : 'FILE';
        row.appendChild(badge);
      }

      const info = document.createElement('div');
      info.className = 'mat-row-info';
      const nm = document.createElement('div');
      nm.className = 'mat-row-name';
      nm.textContent = f.name;
      const meta = document.createElement('div');
      meta.className = 'mat-row-meta';
      const parts = [];
      const dur = (typeof f.durationSec === 'number' && f.durationSec > 0)
        ? f.durationSec
        : (f.frames > 0 && f.sampleRate > 0 ? f.frames / f.sampleRate : 0);
      if (dur > 0) parts.push(dur < 0.1 ? `${f.frames} smp` : `${dur.toFixed(1)}s`);
      if (f.sampleRate > 0) parts.push(`${(f.sampleRate / 1000).toFixed(1)}k`);
      if (f.size > 0) parts.push(f.size >= 1048576 ? `${(f.size / 1048576).toFixed(1)} MB` : `${Math.max(1, Math.round(f.size / 1024))} KB`);
      meta.textContent = parts.join(' · ');
      info.append(nm, meta);
      if (tooShort) {
        const note = document.createElement('div');
        note.className = 'mat-row-note';
        note.textContent = tr(tooLong ? 'web.files_too_long_note' : unreadable ? 'web.mat_unreadable' : 'web.waves_tbl_too_short_note');
        info.appendChild(note);
      }

      const selBtn = document.createElement('button');
      selBtn.type = 'button';
      selBtn.className = 'btn btn-sm' + (isCur && !tooShort ? ' pri' : '');
      selBtn.textContent = tr('web.mat_select');
      if (tooShort) {
        selBtn.disabled = true;
      } else {
        selBtn.onclick = (ev) => {
          ev.stopPropagation();
          selectMaterialPath(f.rel);
        };
        row.onclick = () => selectMaterialPath(f.rel);
      }

      row.append(info, selBtn);
      listEl.appendChild(row);
    });
    if (footEl) footEl.textContent = `${MP.items.length} files · ${MP.folder}/${MP.nav && MP.dir ? MP.dir + '/' : ''}`;
  }

  async function selectMaterialPath(path) {
    const o = MP.opts;
    if (!o) return;
    if (typeof o.onPick === 'function') {
      closeMaterialPicker();
      o.onPick(path);
      return;
    }
    let payload = null;
    if (o.kind === 'zone_add') {
      payload = { action: 'zone_add', ch: o.ch, path };
    } else if (o.kind === 'zone_file') {
      payload = { action: 'assign_material', kind: 'sample', ch: -1, slot: o.slot, path };
    } else {
      payload = {
        action: 'assign_material',
        kind: o.kind,
        ch: typeof o.ch === 'number' ? o.ch : -1,
        slot: typeof o.slot === 'number' ? o.slot : -1,
        procSlot: typeof o.procSlot === 'number' ? o.procSlot : -1,
        path,
      };
    }
    const res = await sendStructure(payload, false);
    if (res && res.ok) {
      closeMaterialPicker();
      if (P.deps && P.deps.showToast) {
        // v0.99.9: an AIFF's own loop was taken by the Sampler
        P.deps.showToast(tr('web.mat_assigned', [path ? shortBaseName(path) : '—']) + (res.fileLoop ? ` · ${tr('ch.file_loop')}` : ''));
      }
      if (P.expand) renderExpandModal();
    }
  }

  function openMaterialPicker(opts) {
    MP.open = true;
    MP.opts = opts;
    MP.sub = '';
    MP.q = '';
    const k = opts.kind;
    let folders = Array.isArray(opts.folders) && opts.folders.length ? opts.folders : ['Samples', 'Tapes'];
    let builtins = [];
    if (opts.noBuiltins) {
      builtins = [];
    } else if (k === 'tapeset') folders = ['Tapes'];
    else if (k === 'image') folders = ['Images'];
    else if (k === 'table') {
      folders = ['Tables', 'Samples'];
      builtins = ['builtin:basic', 'builtin:pwm', 'builtin:formant', 'builtin:organ', 'builtin:bell', 'builtin:metallic', 'image:1', 'image:2', 'image:3', 'image:4'];
    } else if (k === 'wave') {
      folders = ['Samples', 'Tables'];
      builtins = ['builtin:sine', 'builtin:saw', 'builtin:square', 'builtin:triangle', 'image:1', 'image:2', 'image:3', 'image:4'];
    }
    MP.folder = folders[0];
    // v0.99.8: the folder of the file chosen now (else where the picker was last)
    const cur = typeof opts.current === 'string' ? opts.current : '';
    const curTop = cur.split('/')[0];
    if (cur.includes('/') && folders.includes(curTop)) {
      MP.folder = curTop;
      MP.navDirs[curTop] = mpParent(cur.slice(curTop.length + 1));
    }
    MP.dir = MP.navDirs[MP.folder] || '';

    $('matPickerTitle').textContent = opts.title || tr('web.mat_pick_title');
    $('matPickerSearch').value = '';
    $('matPickerSearch').placeholder = tr('web.files_search_ph');
    const clrBtn = $('matPickerClearBtn');
    const allowClear = (k === 'image' || k === 'table' || k === 'wave');
    clrBtn.classList.toggle('hidden', !allowClear);
    clrBtn.textContent = tr('web.mat_clear');
    clrBtn.onclick = () => selectMaterialPath('');

    const fWrap = $('matPickerFolders');
    fWrap.innerHTML = '';
    folders.forEach((fn) => {
      const b = document.createElement('button');
      b.type = 'button';
      b.className = 'pb-cat-pill' + (MP.folder === fn ? ' active' : '');
      b.textContent = fn;
      b.onclick = () => {
        MP.folder = fn;
        MP.sub = '';
        MP.dir = MP.navDirs[fn] || '';
        fWrap.querySelectorAll('.pb-cat-pill').forEach((el) => el.classList.toggle('active', el.textContent === fn));
        fetchMaterialPickerList();
      };
      fWrap.appendChild(b);
    });

    const bWrap = $('matPickerBuiltins');
    bWrap.innerHTML = '';
    if (builtins.length > 0) {
      bWrap.classList.remove('hidden');
      const lbl = document.createElement('span');
      lbl.className = 'mat-builtin-lbl';
      lbl.textContent = tr('web.mat_builtin');
      bWrap.appendChild(lbl);
      builtins.forEach((bp) => {
        const cb = document.createElement('button');
        cb.type = 'button';
        cb.className = 'mini-pill' + (opts.current === bp ? ' active' : '');
        cb.textContent = bp.startsWith('builtin:') ? bp.slice(8).toUpperCase() : bp.toUpperCase();
        cb.onclick = () => selectMaterialPath(bp);
        bWrap.appendChild(cb);
      });
    } else {
      bWrap.classList.add('hidden');
    }

    $('matPickerModal').classList.remove('hidden');
    fetchMaterialPickerList();
  }

  // v0.99.4: the editor a visualizer opens when pressed (as the ENV pictures
  // open the ENV tab): an Image Synth / Image Filter picture -> PAINT (its image
  // slot), a user wave -> WAVES (its number). The same choice as the material
  // bar below the visualizer. null: none (the visualizer expands instead).
  function vizEditTarget(ch, procSlot = -1) {
    if (!P.ps || !P.schema) return null;
    const cp = P.ps.channels[ch];
    if (!cp) return null;
    // The schema's keys ("imagesynth", "imagefilter"; a wave reference is
    // 0 = none, 1..8 = USER WAVE n); a USER choice of a wave enum is its last name.
    const paint = (v) => ({ kind: 'paint', slot: Math.max(1, Math.min(4, Math.round(v) || 1)) });
    const wave = (v) => (Math.round(v) >= 1 ? { kind: 'wave', slot: Math.min(7, Math.round(v) - 1) } : null);
    const isUser = (d, v) => !!d && Array.isArray(d.names) && Math.round(v) === d.names.length - 1 && d.names[d.names.length - 1] === 'USER';
    if (procSlot >= 0) {
      const sp = cp.slots[procSlot];
      const sSchema = sp && P.schema.slots[sp.type];
      if (!sSchema) return null;
      const sd = (k) => sSchema.params.find((p) => p.k === k);
      const sv = (k) => { const d = sd(k); return d ? sp.params[d.i] : 0; };
      if (sSchema.key === 'imagefilter' && isCurveSlot(sSchema, sp)) return { kind: 'curve', ch, slot: procSlot };  // v0.99.7
      if (sSchema.key === 'imagefilter') return paint(sv('image'));
      if (sSchema.key === 'ring') return isUser(sd('wave'), sv('wave')) ? wave(sv('user')) : null;
      if (sSchema.key === 'shaper') return wave(sv('wave'));
      return null;
    }
    if (!cp.enabled) return null;
    const mSchema = P.schema.modes[cp.mode];
    if (!mSchema) return null;
    const md = (k) => mSchema.params.find((p) => p.k === k);
    const mv = (k) => { const i = findModeParamIdx(mSchema, k); return i >= 0 ? cp.params[i] : 0; };
    if (mSchema.key === 'imagesynth') return paint(mv('image'));
    if (mSchema.key === 'va') return isUser(md('main_wave'), mv('main_wave')) ? wave(mv('main_user')) : null;
    if (mSchema.key === 'vocoder') return isUser(md('wave'), mv('wave')) ? wave(mv('user_wave')) : null;
    return null;
  }

  function openVizEditor(t) {
    if (!t || !window.OGApp) return false;
    if (t.kind === 'curve' && window.OGCurve) { closeExpand(); window.OGCurve.open(t.ch, t.slot); return true; }  // v0.99.7
    if (t.kind === 'paint' && window.OGApp.openPaint) { closeExpand(); window.OGApp.openPaint(t.slot); return true; }
    if (t.kind === 'wave' && window.OGApp.openWavesSlot) { closeExpand(); window.OGApp.openWavesSlot(t.slot); return true; }
    return false;
  }

  // Makes a visualizer box open its editor when pressed (only while it shows
  // an editable picture or wave; the choice is made again at the press).
  function linkVizEditor(box, ch, procSlot, fallback) {
    linkVizTarget(box, () => vizEditTarget(ch, procSlot), fallback);
  }

  // An LFO drawing its user wave (WAVE = user) opens that wave in WAVES.
  function lfoEditTarget(u) {
    const lv = P.ps && P.ps.lfos && P.ps.lfos[u];
    if (!lv || Math.round(lv[0]) !== 6 || !(Math.round(lv[1]) >= 1)) return null;
    return { kind: 'wave', slot: Math.max(0, Math.min(7, Math.round(lv[1]) - 1)) };
  }

  function linkVizTarget(box, targetOf, fallback) {
    const t = targetOf();
    if (t) {
      box.classList.add('viz-env-link');
      box.title = tr(t.kind === 'curve' ? 'web.viz_click_curve' : t.kind === 'paint' ? 'web.viz_click_paint' : 'web.viz_click_waves');
      const hint = box.querySelector('.mini-viz-hint') || document.createElement('span');
      hint.className = 'mini-viz-hint always';
      hint.textContent = t.kind === 'curve' ? 'CURVE ↗' : t.kind === 'paint' ? 'PAINT ↗' : 'WAVES ↗';
      if (!hint.parentNode) box.appendChild(hint);
    }
    box.onclick = () => {
      if (!openVizEditor(targetOf()) && fallback) fallback();
    };
  }

  function buildMaterialAssignBar(ch, col, procSlot = -1, opts = {}) {
    if (!P.ps || !P.schema) return null;
    const cp0 = P.ps.channels[ch];
    if (!cp0) return null;
    const compact = !!opts.compact;
    const narrow = !!opts.narrow;

    const emptyText = () => tr('web.mat_empty') || 'Empty';
    const setSlotInfo = (el, tag, path, countOpt = null) => {
      el.innerHTML = '';
      const t = document.createElement('span');
      t.className = 'mat-slot-tag';
      t.textContent = tag;
      const v = document.createElement('span');
      const isEmpty = countOpt !== null ? (countOpt === 0) : !path;
      v.className = 'mat-slot-val' + (isEmpty ? ' is-empty' : '');
      if (countOpt !== null) {
        v.textContent = countOpt > 0 ? `(${countOpt})` : `(${emptyText()})`;
        el.title = `${tag} ${v.textContent}`;
      } else {
        v.textContent = path ? shortBaseName(path) : emptyText();
        el.title = `${tag} ${path || emptyText()}`;
      }
      el.append(t, v);
    };

    const makeBtn = (label, cls, onClick, disabled = false) => {
      const b = document.createElement('button');
      b.type = 'button';
      b.className = cls;
      b.textContent = label;
      b.disabled = !!disabled;
      b.onclick = onClick;
      return b;
    };

    const bar = document.createElement('div');
    bar.className = 'mat-assign-bar' + (compact ? ' compact' : '') + (narrow ? ' narrow' : '');
    bar.style.setProperty('--mat-col', col);

    const watchKey = (editObj, fn) => {
      registerBinding(makeEditKey(editObj), {
        update: () => { if (bar.isConnected) fn(); },
      });
    };

    const makeWaveRow = (prefix, getWaveNum, compactChip = false) => {
      const res = P.ps?.resources || {};
      const raw = getWaveNum();
      const hasSlot = raw >= 1;
      const wSlot = hasSlot ? Math.max(0, Math.min(7, raw - 1)) : -1;
      const cur = (hasSlot && res.waves && res.waves[wSlot]) || '';
      const row = document.createElement('div');
      row.className = compactChip ? 'mat-assign-chip' : 'mat-assign-row';
      const info = document.createElement('span');
      info.className = 'mat-assign-cur';
      const tag = compactChip
        ? (hasSlot ? `${prefix}U${wSlot + 1}:` : `${prefix}U--:`)
        : (hasSlot ? `${prefix}USER ${wSlot + 1}:` : `${prefix}USER --:`);
      setSlotInfo(info, tag, hasSlot ? cur : '');
      const pickBtn = makeBtn(
        compactChip ? '…' : tr('web.mat_choose_wave'),
        'btn btn-sm',
        () => {
          const liveRaw = getWaveNum();
          if (liveRaw < 1) return;
          const liveSlot = Math.max(0, Math.min(7, liveRaw - 1));
          const liveCur = (P.ps?.resources?.waves && P.ps.resources.waves[liveSlot]) || '';
          openMaterialPicker({ kind: 'wave', ch: -1, slot: liveSlot, current: liveCur, title: `USER WAVE ${liveSlot + 1}` });
        },
        !hasSlot,
      );
      pickBtn.title = tr('web.mat_choose_wave');
      const drawBtn = makeBtn(
        compactChip ? '✎' : (compact ? 'WAVES' : tr('web.waves_open_editor')),
        'btn btn-sm pri',
        () => {
          const liveRaw = getWaveNum();
          if (liveRaw < 1) return;
          const liveSlot = Math.max(0, Math.min(7, liveRaw - 1));
          closeExpand();
          if (window.OGApp && window.OGApp.openWavesSlot) window.OGApp.openWavesSlot(liveSlot);
        },
        !hasSlot,
      );
      drawBtn.title = tr('web.waves_open_editor');
      row.append(info, pickBtn, drawBtn);
      return row;
    };

    // --- Proc slots (SLOT 1 / SLOT 2) ---
    if (procSlot >= 0) {
      const sp0 = cp0.slots[procSlot];
      const sSchema = sp0 && P.schema.slots[sp0.type];
      if (!sSchema) return null;
      const findSp = (k) => sSchema.params.find((p) => p.k === k);
      const getSpVal = (k, def = 0) => {
        const d = findSp(k);
        const sp = P.ps?.channels[ch]?.slots[procSlot];
        return d && sp ? sp.params[d.i] : def;
      };
      const watchSp = (k, fn) => {
        const d = findSp(k);
        if (d) watchKey({ t: 's', ch, sl: procSlot, i: d.i }, fn);
      };

      if (sSchema.key === 'imagefilter') {
        const sync = () => {
          const sp = P.ps?.channels[ch]?.slots[procSlot];
          if (!sp) return;
          bar.innerHTML = '';
          bar.classList.remove('hidden');
          const row = document.createElement('div');
          row.className = 'mat-assign-row';
          if (isCurveSlot(sSchema, sp)) {
            const info = document.createElement('span');
            info.className = 'mat-assign-cur';
            const n = Array.isArray(sp.curve) ? sp.curve.length : 2;
            setSlotInfo(info, 'CURVE', `${n} PT`);
            const editBtn = makeBtn(tr('web.curve_open'), 'btn btn-sm pri', () => {
              closeExpand();
              if (window.OGCurve) window.OGCurve.open(ch, procSlot);
            });
            row.append(info, editBtn);
          } else {
            const res = P.ps?.resources || {};
            const imgSlot = Math.max(0, Math.min(3, Math.round(getSpVal('image', 1)) - 1));
            const cur = (res.images && res.images[imgSlot]) || '';
            const info = document.createElement('span');
            info.className = 'mat-assign-cur';
            setSlotInfo(info, `IMG ${imgSlot + 1}:`, cur);
            const btn = makeBtn(tr('web.mat_choose_image'), 'btn btn-sm', () => {
              const liveSlot = Math.max(0, Math.min(3, Math.round(getSpVal('image', 1)) - 1));
              const liveCur = (P.ps?.resources?.images && P.ps.resources.images[liveSlot]) || '';
              openMaterialPicker({
                kind: 'image', ch, slot: liveSlot, procSlot, current: liveCur,
                title: `CH ${CH_NAMES[ch]} SLOT ${procSlot + 1} · IMG ${liveSlot + 1} · ${tr('web.mat_choose_image')}`,
              });
            });
            const paintBtn = makeBtn(tr('web.paint_open'), 'btn btn-sm pri', () => {
              const liveSlot = Math.max(0, Math.min(3, Math.round(getSpVal('image', 1)) - 1));
              closeExpand();
              if (window.OGApp && window.OGApp.openPaint) window.OGApp.openPaint(liveSlot + 1);
            });
            row.append(info, btn, paintBtn);
          }
          bar.appendChild(row);
        };
        watchSp('source', sync);
        watchSp('image', sync);
        sync();
        return bar;
      }

      if (sSchema.key === 'ring') {
        const sync = () => {
          bar.innerHTML = '';
          if (Math.round(getSpVal('wave', 0)) !== 4) {
            bar.classList.add('hidden');
            return;
          }
          bar.classList.remove('hidden');
          bar.appendChild(makeWaveRow('', () => Math.round(getSpVal('user', 0))));
        };
        watchSp('wave', sync);
        watchSp('user', sync);
        sync();
        return bar;
      }

      if (sSchema.key === 'shaper') {
        const sync = () => {
          bar.innerHTML = '';
          if (Math.round(getSpVal('wave', 0)) < 1) {
            bar.classList.add('hidden');
            return;
          }
          bar.classList.remove('hidden');
          bar.appendChild(makeWaveRow('', () => Math.round(getSpVal('wave', 0))));
        };
        watchSp('wave', sync);
        sync();
        return bar;
      }

      return null;
    }

    // --- Channel SOURCE modes ---
    if (!cp0.enabled) return null;
    const mSchema = P.schema.modes[cp0.mode];
    if (!mSchema) return null;
    const mk = mSchema.key;
    const getMpVal = (k, def = 0) => {
      const idx = findModeParamIdx(mSchema, k);
      const cp = P.ps?.channels[ch];
      return idx >= 0 && cp ? cp.params[idx] : def;
    };
    const watchMp = (k, fn) => {
      const idx = findModeParamIdx(mSchema, k);
      if (idx >= 0) watchKey({ t: 'm', ch, i: idx }, fn);
    };

    const makeSampleRow = () => {
      const res = P.ps?.resources || {};
      const maxS = res.maxSamples || 48;
      const sNum = Math.max(1, Math.min(maxS, Math.round(getMpVal('sample', 1) || 1)));
      const entry = (res.samples || []).find((x) => x.i === sNum - 1);
      const cur = entry ? entry.p : '';
      const row = document.createElement('div');
      row.className = 'mat-assign-row';
      const info = document.createElement('span');
      info.className = 'mat-assign-cur';
      setSlotInfo(info, `SAMPLE ${sNum}:`, cur);
      const btn = makeBtn(tr('web.mat_choose_sample'), 'btn btn-sm', () => {
        const liveRes = P.ps?.resources || {};
        const liveMax = liveRes.maxSamples || 48;
        const liveNum = Math.max(1, Math.min(liveMax, Math.round(getMpVal('sample', 1) || 1)));
        const liveEntry = (liveRes.samples || []).find((x) => x.i === liveNum - 1);
        const liveCur = liveEntry ? liveEntry.p : '';
        openMaterialPicker({
          kind: 'sample', ch, slot: liveNum - 1, current: liveCur,
          title: `CH ${CH_NAMES[ch]} ${mSchema.name} · SAMPLE ${liveNum} · ${tr('web.mat_choose_sample')}`,
        });
      });
      row.append(info, btn);
      return row;
    };

    if (mk === 'granular') {
      const sync = () => {
        bar.innerHTML = '';
        if (Math.round(getMpVal('source', 0)) !== 0) {
          bar.classList.add('hidden');
          return;
        }
        bar.classList.remove('hidden');
        bar.appendChild(makeSampleRow());
      };
      watchMp('source', sync);
      watchMp('sample', sync);
      sync();
      return bar;
    }

    if (mk === 'vocoder') {
      const sync = () => {
        bar.innerHTML = '';
        const hasSample = Math.round(getMpVal('source', 0)) === 1;
        const hasUserWave = Math.round(getMpVal('wave', 0)) === 4;
        if (!hasSample && !hasUserWave) {
          bar.classList.add('hidden');
          return;
        }
        bar.classList.remove('hidden');
        if (hasSample) bar.appendChild(makeSampleRow());
        if (hasUserWave) bar.appendChild(makeWaveRow('', () => Math.round(getMpVal('user_wave', 0))));
      };
      watchMp('source', sync);
      watchMp('sample', sync);
      watchMp('wave', sync);
      watchMp('user_wave', sync);
      sync();
      return bar;
    }

    if (mk === 'imagesynth') {
      const sync = () => {
        const res = P.ps?.resources || {};
        const imgSlot = Math.max(0, Math.min(3, Math.round(getMpVal('image', 1) || 1) - 1));
        const cur = (res.images && res.images[imgSlot]) || '';
        bar.innerHTML = '';
        bar.classList.remove('hidden');
        const row = document.createElement('div');
        row.className = 'mat-assign-row';
        const info = document.createElement('span');
        info.className = 'mat-assign-cur';
        setSlotInfo(info, `IMG ${imgSlot + 1}:`, cur);
        const btn = makeBtn(tr('web.mat_choose_image'), 'btn btn-sm', () => {
          const liveSlot = Math.max(0, Math.min(3, Math.round(getMpVal('image', 1) || 1) - 1));
          const liveCur = (P.ps?.resources?.images && P.ps.resources.images[liveSlot]) || '';
          openMaterialPicker({
            kind: 'image', ch, slot: liveSlot, current: liveCur,
            title: `CH ${CH_NAMES[ch]} IMG · IMG ${liveSlot + 1} · ${tr('web.mat_choose_image')}`,
          });
        });
        const paintBtn = makeBtn(tr('web.paint_open'), 'btn btn-sm pri', () => {
          const liveSlot = Math.max(0, Math.min(3, Math.round(getMpVal('image', 1) || 1) - 1));
          closeExpand();
          if (window.OGApp && window.OGApp.openPaint) window.OGApp.openPaint(liveSlot + 1);
        });
        row.append(info, btn, paintBtn);
        bar.appendChild(row);
      };
      watchMp('image', sync);
      sync();
      return bar;
    }

    if (mk === 'wavetable') {
      const sync = () => {
        const res = P.ps?.resources || {};
        const tSlot = Math.max(0, Math.min(3, Math.round(getMpVal('table', 1) || 1) - 1));
        const cur = (res.tables && res.tables[tSlot]) || '';
        bar.innerHTML = '';
        bar.classList.remove('hidden');
        const row = document.createElement('div');
        row.className = 'mat-assign-row';
        const info = document.createElement('span');
        info.className = 'mat-assign-cur';
        setSlotInfo(info, `TABLE ${tSlot + 1}:`, cur);
        const btn = makeBtn(tr('web.mat_choose_table'), 'btn btn-sm', () => {
          const liveSlot = Math.max(0, Math.min(3, Math.round(getMpVal('table', 1) || 1) - 1));
          const liveCur = (P.ps?.resources?.tables && P.ps.resources.tables[liveSlot]) || '';
          openMaterialPicker({
            kind: 'table', ch, slot: liveSlot, current: liveCur,
            title: `CH ${CH_NAMES[ch]} WT · TABLE ${liveSlot + 1} · ${tr('web.mat_choose_table')}`,
          });
        });
        row.append(info, btn);
        bar.appendChild(row);
      };
      watchMp('table', sync);
      sync();
      return bar;
    }

    if (mk === 'sampler' || mk === 'tape') {
      const sync = () => {
        const res = P.ps?.resources || {};
        const g = Math.max(0, Math.min(3, Math.round(getMpVal('group', 0) || 0)));
        const gName = (res.groupNames && res.groupNames[g]) || '';
        const zCnt = (res.samples || []).filter((s) => s.g === g).length;
        bar.innerHTML = '';
        bar.classList.remove('hidden');
        const row = document.createElement('div');
        row.className = 'mat-assign-row';
        const info = document.createElement('span');
        info.className = 'mat-assign-cur';
        const tag = `${mk === 'tape' ? 'TAPE SET' : 'GROUP'} ${g + 1}${gName ? ' · ' + gName : ''}`;
        setSlotInfo(info, tag, '', zCnt);
        const addBtn = makeBtn(tr('web.zones_add'), 'btn btn-sm', () => {
          openMaterialPicker({ kind: 'zone_add', ch, title: `CH ${CH_NAMES[ch]} · ${tr('web.zones_add')}` });
        });
        row.append(info, addBtn);
        if (mk === 'tape') {
          const tsBtn = makeBtn(tr('web.zones_load_set'), 'btn btn-sm pri', () => {
            openMaterialPicker({ kind: 'tapeset', ch, title: `CH ${CH_NAMES[ch]} · ${tr('web.mat_choose_tapeset')}` });
          });
          row.appendChild(tsBtn);
        }
        if (compact) {
          const zBtn = makeBtn(tr('web.zones_title'), 'btn btn-sm', () => {
            openExpand('source', { ch, zonesView: true });
          });
          row.appendChild(zBtn);
        }
        bar.appendChild(row);
      };
      watchMp('group', sync);
      sync();
      return bar;
    }

    if (mk === 'va') {
      const sync = () => {
        bar.innerHTML = '';
        const osc1 = Math.round(getMpVal('main_wave', 0)) === 6;
        const osc2 = Math.round(getMpVal('mod_wave', 0)) === 6;
        if (!osc1 && !osc2) {
          bar.classList.add('hidden');
          return;
        }
        bar.classList.remove('hidden');
        if (osc1 && osc2 && compact) {
          const chips = document.createElement('div');
          chips.className = 'mat-assign-chips';
          chips.append(
            makeWaveRow('1·', () => Math.round(getMpVal('main_user', 0)), true),
            makeWaveRow('2·', () => Math.round(getMpVal('mod_user', 0)), true),
          );
          bar.appendChild(chips);
        } else {
          if (osc1) bar.appendChild(makeWaveRow(osc2 ? 'OSC1 ' : '', () => Math.round(getMpVal('main_user', 0))));
          if (osc2) bar.appendChild(makeWaveRow(osc1 ? 'OSC2 ' : 'OSC2 ', () => Math.round(getMpVal('mod_user', 0))));
        }
      };
      watchMp('main_wave', sync);
      watchMp('main_user', sync);
      watchMp('mod_wave', sync);
      watchMp('mod_user', sync);
      sync();
      return bar;
    }

    if (mk === 'vector') {
      const corners = [
        { lbl: 'A', wk: 'a_wave', uk: 'a_user' },
        { lbl: 'B', wk: 'b_wave', uk: 'b_user' },
        { lbl: 'C', wk: 'c_wave', uk: 'c_user' },
        { lbl: 'D', wk: 'd_wave', uk: 'd_user' },
      ];
      const sync = () => {
        bar.innerHTML = '';
        const active = corners.filter((c) => Math.round(getMpVal(c.wk, 0)) === 6);
        if (active.length === 0) {
          bar.classList.add('hidden');
          return;
        }
        bar.classList.remove('hidden');
        if (compact || active.length > 1) {
          const chips = document.createElement('div');
          chips.className = 'mat-assign-chips';
          active.forEach((c) => {
            chips.appendChild(makeWaveRow(`${c.lbl}·`, () => Math.round(getMpVal(c.uk, 0)), true));
          });
          bar.appendChild(chips);
        } else {
          const c = active[0];
          bar.appendChild(makeWaveRow(`${c.lbl} · `, () => Math.round(getMpVal(c.uk, 0)), false));
        }
      };
      corners.forEach((c) => {
        watchMp(c.wk, sync);
        watchMp(c.uk, sync);
      });
      sync();
      return bar;
    }

    return null;
  }

  P.selZoneSlot = [0, 0, 0];

  function buildZoneEditor(ch, col, compact) {
    const cp = P.ps.channels[ch];
    const mSchema = P.schema.modes[cp.mode];
    const isTape = mSchema.key === 'tape';
    const gIdx = findModeParamIdx(mSchema, 'group');
    const g = gIdx >= 0 ? Math.max(0, Math.min(3, Math.round(cp.params[gIdx] || 0))) : 0;
    const allSamples = P.ps.resources?.samples || [];
    const maxSlots = P.ps.resources?.maxSamples || 64;
    const zones = allSamples.filter((s) => s.g === g).sort((a, b) => (a.r - b.r) || (a.lo - b.lo) || (a.i - b.i));

    if (!zones.some((z) => z.i === P.selZoneSlot[ch])) {
      P.selZoneSlot[ch] = zones.length > 0 ? zones[0].i : -1;
    }

    const wrap = document.createElement('div');
    wrap.className = 'zone-editor' + (compact ? ' compact' : '');
    wrap.style.setProperty('--z-col', col);

    // Toolbar: Group selector, slot usage, + ADD, TAPE SET, AUTO SPLIT, DEL
    const tb = document.createElement('div');
    tb.className = 'zone-toolbar';

    const gSel = document.createElement('select');
    gSel.className = 'pc-sel';
    for (let gi = 0; gi < 4; ++gi) {
      const gn = P.ps.resources?.groupNames?.[gi] || '';
      const o = document.createElement('option');
      o.value = String(gi);
      o.textContent = `${isTape ? 'SET' : 'GRP'} ${gi + 1}${gn ? ' · ' + gn : ''}`;
      gSel.appendChild(o);
    }
    gSel.value = String(g);
    gSel.onchange = () => {
      if (gIdx >= 0) {
        queueEdit({ t: 'm', ch, i: gIdx, v: Number(gSel.value) }, true);
        setTimeout(() => { if (P.expand) renderExpandModal(); else renderPanelViews(); }, 80);
      }
    };

    const slotsBadge = document.createElement('span');
    slotsBadge.className = 'zone-slots-badge';
    slotsBadge.textContent = `${allSamples.length}/${maxSlots}`;

    const addBtn = document.createElement('button');
    addBtn.type = 'button'; addBtn.className = 'btn btn-sm pri'; addBtn.textContent = tr('web.zones_add');
    addBtn.onclick = () => openMaterialPicker({ kind: 'zone_add', ch, title: `CH ${CH_NAMES[ch]} · ${tr('web.zones_add')}` });

    const splitBtn = document.createElement('button');
    splitBtn.type = 'button'; splitBtn.className = 'btn btn-sm'; splitBtn.textContent = tr('web.zones_split');
    splitBtn.disabled = zones.length < 2;
    splitBtn.onclick = async () => {
      const r = await sendStructure({ action: 'zone_split', ch });
      if (r && r.ok && P.deps && P.deps.showToast) P.deps.showToast(tr('web.zones_split_ok', [zones.length]));
      if (P.expand) renderExpandModal();
    };

    tb.append(gSel, slotsBadge, addBtn);
    if (isTape) {
      const tsBtn = document.createElement('button');
      tsBtn.type = 'button'; tsBtn.className = 'btn btn-sm'; tsBtn.textContent = tr('web.zones_load_set');
      tsBtn.onclick = () => openMaterialPicker({ kind: 'tapeset', ch, title: `CH ${CH_NAMES[ch]} · ${tr('web.mat_choose_tapeset')}` });
      tb.appendChild(tsBtn);
    }
    tb.appendChild(splitBtn);
    wrap.appendChild(tb);

    // Keyboard range bar (C-1..G9, 0..127 with octave lines & clickable zone spans)
    const kb = document.createElement('div');
    kb.className = 'zone-kb-bar';
    for (let oct = 0; oct <= 10; ++oct) {
      const tk = document.createElement('div');
      tk.className = 'zone-kb-oct';
      tk.style.left = `${(oct * 12 / 128) * 100}%`;
      if (oct % 2 === 0 && oct <= 8) {
        const lb = document.createElement('span');
        lb.textContent = `C${oct - 1}`;
        tk.appendChild(lb);
      }
      kb.appendChild(tk);
    }
    zones.forEach((z) => {
      const isSel = z.i === P.selZoneSlot[ch];
      const sp = document.createElement('div');
      sp.className = 'zone-kb-span' + (isSel ? ' sel' : '');
      const lo = Math.max(0, Math.min(127, z.lo ?? 0));
      const hi = Math.max(lo, Math.min(127, z.hi ?? 127));
      sp.style.left = `${(lo / 128) * 100}%`;
      sp.style.width = `${Math.max(1.2, ((hi - lo + 1) / 128) * 100)}%`;
      sp.title = `${shortBaseName(z.p)} (${midiNoteName(lo)}–${midiNoteName(hi)}, root ${midiNoteName(z.r)})`;
      sp.onclick = () => {
        P.selZoneSlot[ch] = z.i;
        if (P.expand) renderExpandModal(); else renderPanelViews();
      };
      const rt = document.createElement('span');
      rt.className = 'zone-kb-root';
      rt.style.left = `${(((z.r ?? 60) - lo + 0.5) / Math.max(1, hi - lo + 1)) * 100}%`;
      sp.appendChild(rt);
      kb.appendChild(sp);
    });
    wrap.appendChild(kb);

    if (zones.length === 0) {
      const empty = document.createElement('div');
      empty.className = 'pb-empty';
      empty.textContent = tr('web.zones_empty');
      wrap.appendChild(empty);
      return wrap;
    }

    // Zone list table
    const list = document.createElement('div');
    list.className = 'zone-list';
    const playing = P.deps && P.deps.getPlayingRel ? P.deps.getPlayingRel() : '';
    zones.forEach((z, idx) => {
      const isSel = z.i === P.selZoneSlot[ch];
      const row = document.createElement('div');
      row.className = 'zone-row' + (isSel ? ' sel' : '');

      const pBtn = document.createElement('button');
      pBtn.type = 'button';
      pBtn.className = 'zone-play-btn' + (playing === z.p ? ' playing' : '');
      pBtn.dataset.rel = z.p;
      pBtn.textContent = playing === z.p ? '■' : '▶';
      pBtn.onclick = (ev) => {
        ev.stopPropagation();
        if (P.deps && P.deps.toggleAudioPreview) P.deps.toggleAudioPreview(z.p);
      };

      const num = document.createElement('span');
      num.className = 'zone-num';
      num.textContent = String(idx + 1);

      const nm = document.createElement('span');
      nm.className = 'zone-name';
      nm.textContent = shortBaseName(z.p);

      const meta = document.createElement('span');
      meta.className = 'zone-meta';
      meta.textContent = `${midiNoteName(z.r)} · ${midiNoteName(z.lo)}-${midiNoteName(z.hi)}` +
        (isTape ? '' : ` · V${z.vLo ?? 1}-${z.vHi ?? 127}`);

      row.append(pBtn, num, nm, meta);
      row.onclick = () => {
        P.selZoneSlot[ch] = z.i;
        if (P.expand) renderExpandModal(); else renderPanelViews();
      };
      list.appendChild(row);
    });
    wrap.appendChild(list);

    // Selected zone detail editor (FILE, ROOT, FINE, KEY LO/HI, VEL LO/HI, GAIN, DELETE)
    const selZ = zones.find((z) => z.i === P.selZoneSlot[ch]) || zones[0];
    if (selZ) {
      const ed = document.createElement('div');
      ed.className = 'zone-edit-box';

      const edHead = document.createElement('div');
      edHead.className = 'zone-edit-head';
      const fnSpan = document.createElement('span');
      fnSpan.className = 'zone-edit-file';
      fnSpan.textContent = shortBaseName(selZ.p);
      const chgBtn = document.createElement('button');
      chgBtn.type = 'button'; chgBtn.className = 'btn btn-sm'; chgBtn.textContent = tr('web.zones_file');
      chgBtn.onclick = () => openMaterialPicker({ kind: 'zone_file', ch: -1, slot: selZ.i, current: selZ.p, title: `ZONE · ${tr('web.zones_file')}` });
      const delBtn = document.createElement('button');
      delBtn.type = 'button'; delBtn.className = 'btn btn-sm warn'; delBtn.textContent = tr('web.zones_del');
      delBtn.onclick = async () => {
        await sendStructure({ action: 'zone_delete', slot: selZ.i });
        if (P.expand) renderExpandModal();
      };
      edHead.append(fnSpan, chgBtn, delBtn);
      ed.appendChild(edHead);

      const draft = {
        slot: selZ.i,
        root: selZ.r ?? 60,
        fine: selZ.fine ?? 0,
        lowKey: selZ.lo ?? 0,
        highKey: selZ.hi ?? 127,
        lowVel: selZ.vLo ?? 1,
        highVel: selZ.vHi ?? 127,
        gainDb: selZ.gainDb ?? 0,
      };
      const commitZone = async () => {
        if (draft.lowKey > draft.highKey) draft.highKey = draft.lowKey;
        if (draft.lowVel > draft.highVel) draft.highVel = draft.lowVel;
        await sendStructure({ action: 'zone_edit', ...draft });
        if (P.expand) renderExpandModal();
      };

      const grid = document.createElement('div');
      grid.className = 'zone-edit-grid';

      const addNoteSel = (lbl, key) => {
        const f = document.createElement('div'); f.className = 'pfield';
        const l = document.createElement('span'); l.className = 'pfield-lbl'; l.textContent = lbl;
        const s = document.createElement('select'); s.className = 'pfield-sel';
        for (let n = 0; n <= 127; ++n) {
          const o = document.createElement('option');
          o.value = String(n); o.textContent = `${midiNoteName(n)} (${n})`;
          s.appendChild(o);
        }
        s.value = String(draft[key]);
        s.onchange = () => { draft[key] = Number(s.value); commitZone(); };
        f.append(l, s);
        grid.appendChild(f);
      };
      const addNumIn = (lbl, key, min, max, step) => {
        const f = document.createElement('div'); f.className = 'pfield';
        const l = document.createElement('span'); l.className = 'pfield-lbl'; l.textContent = lbl;
        const inp = document.createElement('input');
        inp.type = 'number'; inp.className = 'pfield-num';
        inp.min = String(min); inp.max = String(max); inp.step = String(step);
        inp.value = String(draft[key]);
        inp.onchange = () => {
          const v = Math.max(min, Math.min(max, Number(inp.value) || 0));
          draft[key] = step >= 1 ? Math.round(v) : Math.round(v * 10) / 10;
          inp.value = String(draft[key]);
          commitZone();
        };
        f.append(l, inp);
        grid.appendChild(f);
      };

      addNoteSel(tr('web.zones_root'), 'root');
      addNumIn(`${tr('web.zones_fine')} (ct)`, 'fine', -100, 100, 1);
      addNoteSel(`${tr('web.zones_keys')} LO`, 'lowKey');
      addNoteSel(`${tr('web.zones_keys')} HI`, 'highKey');
      addNumIn(`${tr('web.zones_vel')} LO`, 'lowVel', 1, 127, 1);
      addNumIn(`${tr('web.zones_vel')} HI`, 'highVel', 1, 127, 1);
      addNumIn(`${tr('web.zones_gain')} (dB)`, 'gainDb', -24, 24, 0.5);

      ed.appendChild(grid);
      wrap.appendChild(ed);
    }

    return wrap;
  }

  function attachVectorDrag(cv, ch) {
    cv.style.touchAction = 'none';
    cv.classList.add('vec-drag-canvas');
    const getMetrics = () => {
      const rect = cv.getBoundingClientRect();
      const fr = fitRect(rect.width, rect.height, 130 / 110);
      const sx = fr.w / 130, sy = fr.h / 110;
      const fX = fr.x + 24 * sx, fY = fr.y + 15 * sy, fW = 82 * sx, fH = 64 * sy;
      return { rect, fX, fY, fW, fH };
    };
    const toNorm = (ev) => {
      const m = getMetrics();
      const lx = ev.clientX - m.rect.left;
      const ly = ev.clientY - m.rect.top;
      const nx = Math.max(-1, Math.min(1, ((lx - m.fX) / Math.max(1, m.fW)) * 2 - 1));
      const ny = Math.max(-1, Math.min(1, 1 - ((ly - m.fY) / Math.max(1, m.fH)) * 2));
      return { lx, ly, nx: Math.round(nx * 100) / 100, ny: Math.round(ny * 100) / 100, m };
    };
    const applyVecPos = (ptIdx, nx, ny, commit) => {
      const mSchema = P.schema.modes[P.ps.channels[ch].mode];
      const vch = P.viz && P.viz.channels && P.viz.channels[ch];
      const v = vch && vch.src;
      if (ptIdx >= 0) {
        const p0 = findModeParamIdx(mSchema, 'p1_x');
        if (p0 < 0) return;
        const ix = p0 + ptIdx * 4;
        const iy = ix + 1;
        if (v && Array.isArray(v.path) && v.path[ptIdx]) {
          v.path[ptIdx][0] = nx;
          v.path[ptIdx][1] = ny;
        }
        queueEdit({ t: 'm', ch, i: ix, v: nx }, commit);
        queueEdit({ t: 'm', ch, i: iy, v: ny }, commit);
        showDragHud(cv, `P${ptIdx + 1}`, `X ${nx >= 0 ? '+' : ''}${nx.toFixed(2)}  Y ${ny >= 0 ? '+' : ''}${ny.toFixed(2)}`, false);
      } else {
        const ix = findModeParamIdx(mSchema, 'x');
        const iy = findModeParamIdx(mSchema, 'y');
        if (ix < 0 || iy < 0) return;
        if (v) { v.x = nx; v.y = ny; }
        queueEdit({ t: 'm', ch, i: ix, v: nx }, commit);
        queueEdit({ t: 'm', ch, i: iy, v: ny }, commit);
        showDragHud(cv, 'VECTOR XY', `X ${nx >= 0 ? '+' : ''}${nx.toFixed(2)}  Y ${ny >= 0 ? '+' : ''}${ny.toFixed(2)}`, false);
      }
      askRedraw();
    };

    cv.addEventListener('pointerdown', (ev) => {
      const v = P.viz && P.viz.channels && P.viz.channels[ch] && P.viz.channels[ch].src;
      if (!v || v.kind !== 'vector') return;
      const { lx, ly, nx, ny, m } = toNorm(ev);
      let hit = -1;
      if (v.pathOn && Array.isArray(v.path) && v.path.length >= 2) {
        let bestD = 22;
        v.path.forEach((pt, idx) => {
          const px = m.fX + ((pt[0] + 1) * 0.5) * m.fW;
          const py = m.fY + ((1 - pt[1]) * 0.5) * m.fH;
          const dist = Math.hypot(lx - px, ly - py);
          if (dist < bestD) { bestD = dist; hit = idx; }
        });
      }
      if (hit < 0 && (lx < m.fX - 10 || lx > m.fX + m.fW + 10 || ly < m.fY - 10 || ly > m.fY + m.fH + 10)) return;
      ev.preventDefault();
      try { cv.setPointerCapture(ev.pointerId); } catch (_) {}
      P.vecDrag = { ch, pt: hit, pointerId: ev.pointerId };
      applyVecPos(hit, nx, ny, false);
    });
    cv.addEventListener('pointermove', (ev) => {
      if (!P.vecDrag || P.vecDrag.ch !== ch || P.vecDrag.pointerId !== ev.pointerId) return;
      ev.preventDefault();
      const { nx, ny } = toNorm(ev);
      applyVecPos(P.vecDrag.pt, nx, ny, false);
    });
    const endDrag = (ev) => {
      if (!P.vecDrag || P.vecDrag.ch !== ch || P.vecDrag.pointerId !== ev.pointerId) return;
      const pt = P.vecDrag.pt;
      P.vecDrag = null;
      const { nx, ny } = toNorm(ev);
      applyVecPos(pt, nx, ny, true);
      hideDragHud();
      askRedraw();
    };
    cv.addEventListener('pointerup', endDrag);
    cv.addEventListener('pointercancel', () => { P.vecDrag = null; hideDragHud(); askRedraw(); });
  }

  // --- Wiring & Public API --------------------------------------------------

  function init(deps) {
    P.deps = deps;
    const mpClose = $('matPickerClose');
    if (mpClose) mpClose.onclick = closeMaterialPicker;
    const mpBg = $('matPickerModal');
    if (mpBg) mpBg.addEventListener('click', (e) => { if (e.target === mpBg) closeMaterialPicker(); });
    const mpSub = $('matPickerSub');
    if (mpSub) mpSub.onchange = () => { MP.sub = mpSub.value; fetchMaterialPickerList(); };
    const mpSearch = $('matPickerSearch');
    if (mpSearch) {
      let mpTimer = null;
      mpSearch.oninput = () => {
        MP.q = mpSearch.value.trim();
        clearTimeout(mpTimer);
        mpTimer = setTimeout(fetchMaterialPickerList, 160);
      };
    }
    const closeBtn = $('expandCloseBtn');
    if (closeBtn) closeBtn.onclick = closeExpand;
    const modalBg = $('panelExpandModal');
    if (modalBg) {
      modalBg.addEventListener('click', (e) => { if (e.target === modalBg) closeExpand(); });
    }
    window.addEventListener('keydown', (e) => {
      if (e.key === 'Escape') {
        if (MP.open) closeMaterialPicker();
        else if (P.expand) closeExpand();
      }
    });
    const fineBtn = $('knobsFineBtn');
    if (fineBtn) {
      fineBtn.onclick = () => {
        P.mobFine = !P.mobFine;
        fineBtn.classList.toggle('on', P.mobFine);
        fineBtn.setAttribute('aria-pressed', P.mobFine ? 'true' : 'false');
      };
    }
    const sp = $('knobsSecPills');
    const sb = $('knobsSubPills');
    if (sp) sp.addEventListener('scroll', updateKnobScrollHints, { passive: true });
    if (sb) sb.addEventListener('scroll', updateKnobScrollHints, { passive: true });

    let lastMob = isMobile();
    window.addEventListener('resize', () => {
      const nowMob = isMobile();
      if (nowMob !== lastMob) {
        lastMob = nowMob;
        if (P.ps) renderPanelViews();
      } else {
        P.behindNew = true;
        redrawAllViz();
        updateKnobScrollHints();
      }
    });
    document.addEventListener('visibilitychange', () => syncLiveSubscription());
    if (window.OGTheme) {
      window.OGTheme.onChange(() => {
        syncThemeTokens();
        if (P.ps) renderPanelViews();
        redrawAllViz();
      });
    }
    window.addEventListener('pagehide', () => {
      if (P.liveSubscribed) {
        P.liveSubscribed = false;
        sendLiveState(false, true);
      }
    });
  }

  window.OGPanel = {
    init,
    refresh: refreshState,
    render: renderPanelViews,
    setTabActive,
    onPanelEvent,
    onParamEvent,
    onKeysEvent,
    onVizEvent,
    onLiveEvent,
    onStepPos,
    setTempo,
    openExpand,
    closeExpand,
    openMaterialPicker,
    closeMaterialPicker,
    onAudioPreviewChange: () => updatePickerAudioUi(),
    setMobView: (sec, sub) => { P.mobSec = sec; if (sub) P.mobSub[sec] = sub; renderPanelViews(); },
    snapMouthPose: () => { syncMouthTargets(true); redrawAllViz(); },
    getViz: () => P.viz,
    registerExpandHandler: (kind, fn) => { expandOverrides[kind] = fn; },
  };
})();
