// ORIGENESIS Web Editor — WAVES Tab (v0.99.2, SPEC 6.3, 7.4, 8.2, 13)
// 1) User Waves 1..8: 2048-sample drawing canvas (Pen / Line / Smooth / Flip / Normalize / DC / Undo),
//    1..64 harmonic bar graph (bidirectional), PLAY C4 device audition, Built-in / Image Row / WAV import
// 2) Table / 1-Wave Maker (SMP > TABLE): draggable S/E range, pitch track, cut markers, 3D frame preview
// 3) Sample Edit (SMP > EDIT): non-destructive Trim / Normalize / Fade / Reverse / Gain / Pitch / Stretch / Crush
(() => {
  'use strict';

  const $ = (id) => document.getElementById(id);
  const WAVE_N = 2048;
  const HARM_N = 64;
  const NOTE_NAMES = ['C', 'C#', 'D', 'D#', 'E', 'F', 'F#', 'G', 'G#', 'A', 'A#', 'B'];
  const EDIT_KINDS = [
    { id: 'trim', label: 'TRIM' },
    { id: 'normalize', label: 'NORMALIZE' },
    { id: 'fade', label: 'FADE' },
    { id: 'reverse', label: 'REVERSE' },
    { id: 'gain', label: 'GAIN' },
    { id: 'pitch', label: 'PITCH' },
    { id: 'stretch', label: 'STRETCH' },
    { id: 'crush', label: 'CRUSH' },
  ];

  const W = {
    deps: null,
    active: false,
    mode: 'draw',       // 'draw' | 'table' | 'sample'
    slot: 0,            // 0..7
    tool: 'pen',        // 'pen' | 'line'
    harmCount: 24,      // 24 | 64
    mobHarmOpen: false,
    slots: [],
    samples: new Float32Array(WAVE_N),
    hasWave: false,
    harmonics: new Float32Array(HARM_N),
    phases: new Float32Array(HARM_N).fill(-Math.PI / 2),
    builtins: [],
    images: [],
    auditionSlot: -1,
    undoStack: [],      // per-session undo for current slot
    drawing: false,
    drawPt: null,       // { x, y } for glowing cursor ring
    lastIdx: -1,
    lastVal: 0,
    lineStart: null,    // { idx, val }
    lineBase: null,     // Float32Array copy before line preview
    harmDragging: false,
    syncTimer: null,
    liveTimer: null,
    lastLiveSendMs: 0,
    idleCommitTimer: null,
    pendingSharedPayload: null,
    syncState: 'idle',  // 'idle' | 'syncing' | 'synced'
    // Table / Wave Maker state
    tbl: {
      path: '',
      data: null,
      startFrac: 0.0,
      endFrac: 1.0,
      frames: 16,
      cycles: 2,
      align: true,
      pitchNote: -1,
      dragHandle: null,
      timer: null,
    },
    // Sample Edit state
    smp: {
      path: '',
      data: null,
      startFrac: 0.0,
      endFrac: 1.0,
      kind: 'trim',
      params: { peakDb: -1.0, fadeInMs: 10, fadeOutMs: 50, gainDb: 0.0, semitones: 0.0, factor: 1.0, bits: 8, down: 1 },
      dragHandle: null,
    },
  };

  function tr(key, args) {
    return (W.deps && W.deps.t) ? W.deps.t(key, args) : key;
  }

  function midiName(n) {
    return NOTE_NAMES[((n % 12) + 12) % 12] + (Math.floor(n / 12) - 1);
  }

  function setSyncUi(stateStr) {
    W.syncState = stateStr;
    const el = $('waveSyncStatus');
    if (!el) return;
    if (stateStr === 'syncing') {
      el.className = 'wave-sync-status syncing';
      el.textContent = `● ${tr('web.waves_syncing')}`;
    } else if (stateStr === 'failed') {  // v0.99.29: until the next drawing is sent
      el.className = 'wave-sync-status failed';
      el.textContent = `● ${tr('save.failed_short')}`;
    } else {
      el.className = 'wave-sync-status';
      el.textContent = `● ${tr('web.waves_synced')}`;
    }
  }

  function applyLabels() {
    const modeBtns = document.querySelectorAll('#wavesModePills .waves-mode-btn');
    modeBtns.forEach((b) => {
      const m = b.dataset.wmode;
      if (m === 'draw') b.textContent = tr('web.waves_mode_draw');
      else if (m === 'table') b.textContent = tr('web.waves_mode_table');
      else if (m === 'sample') b.textContent = tr('web.waves_mode_sample');
    });
    const setT = (id, txt) => { const e = $(id); if (e) e.textContent = txt; };
    setT('wToolPen', `✎ ${tr('web.waves_tool_pen')}`);
    setT('wToolLine', `╱ ${tr('web.waves_tool_line')}`);
    setT('wOpSmooth', `〜 ${tr('web.waves_tool_smooth')}`);
    setT('wOpSeamless', `∞ ${tr('web.waves_tool_seamless')}`);
    setT('wOpFlipX', `⇄ ${tr('web.waves_tool_flip_x')}`);
    setT('wOpFlipY', `⇅ ${tr('web.waves_tool_flip_y')}`);
    setT('wOpNorm', `↕ ${tr('web.waves_tool_norm')}`);
    setT('wOpDc', tr('web.waves_tool_dc'));
    setT('wOpUndo', `↶ ${tr('web.waves_tool_undo')}`);
    setT('wOpSaveWav', tr('web.waves_tool_save_wav'));
    setT('wOpClear', tr('web.waves_tool_clear'));
    setT('waveHarmTitle', tr('web.waves_harm_title'));
    setT('waveLblBuiltin', tr('web.waves_assign_builtin'));
    setT('waveLblImage', tr('web.waves_assign_image'));
    setT('waveBuiltinApply', tr('web.waves_apply'));
    setT('waveImgApply', tr('web.waves_apply'));
    setT('waveImportWavBtn', tr('web.waves_import_wav'));
    setT('tblPickWavBtn', tr('web.waves_pick_wav'));
    setT('tblEmptyMsg', tr('web.waves_tbl_none'));
    setT('tblLblFrames', tr('web.waves_tbl_frames'));
    setT('tblLblPitch', tr('web.waves_tbl_pitch'));
    setT('tblLblCycles', tr('web.waves_tbl_cycles'));
    setT('tblLblAlign', tr('web.waves_tbl_align'));
    setT('tblSaveBtn', tr('web.waves_tbl_save'));
    setT('tblSaveWaveBtn', tr('web.waves_tbl_1wave'));
    setT('smpPickWavBtn', tr('web.waves_pick_wav'));
    setT('smpEmptyMsg', tr('web.waves_smp_none'));
    setT('smpLblOutName', tr('web.waves_smp_outname'));
    setT('smpSaveBtn', tr('web.waves_smp_save'));
    setT('waveSeamWarnText', tr('web.waves_seam_warn'));
    setT('waveSeamFixBtn', tr('web.waves_tool_seamless'));
    setT('waveSharedTitle', tr('web.waves_shared_title'));
    setT('waveSharedNameLbl', tr('web.waves_shared_new_name'));
    setT('waveSharedSaveAsBtn', tr('web.waves_shared_save_as'));
    setT('waveSharedOverBtn', tr('web.waves_shared_overwrite'));
    setT('waveSharedCancelBtn', tr('web.waves_shared_cancel'));
    updatePlayBtnUi();
    updateMobHarmUi();
    setSyncUi(W.syncState);
    renderSlotMeta();
  }

  function updatePlayBtnUi() {
    const btn = $('wavePlayBtn');
    if (!btn) return;
    const playing = W.auditionSlot === W.slot;
    btn.classList.toggle('playing', playing);
    btn.textContent = playing ? `■ ${tr('web.waves_stop_c4')}` : `▶ ${tr('web.waves_play_c4')}`;
  }

  // v0.99.6: a phone held upright stacks the waveform over the harmonics; the
  // one not being edited is small and only shows (tap it to swap). Sideways,
  // and on a PC, the two sit side by side and both edit.
  function phoneStack() {
    return window.matchMedia('(max-width: 1023px) and (orientation: portrait)').matches;
  }

  function isMini(el) { return Boolean(el && el.classList.contains('mob-mini')); }

  function updateMobHarmUi() {
    const btn = $('waveMobHarmToggle');
    const card = $('waveHarmCard');
    const wrap = $('waveDrawWrap');
    const tb = $('waveToolBar');
    const stack = phoneStack();
    if (btn) btn.textContent = W.mobHarmOpen ? tr('web.waves_draw_toggle') : tr('web.waves_harm_toggle');
    if (card) card.classList.toggle('mob-mini', stack && !W.mobHarmOpen);
    if (wrap) wrap.classList.toggle('mob-mini', stack && W.mobHarmOpen);
    if (tb) tb.classList.toggle('mob-dim', stack && W.mobHarmOpen);
    const ws = $('waveMiniSwap');
    const hs = $('harmMiniSwap');
    if (ws) ws.textContent = '⇅ ' + tr('web.waves_mini_to_wave');
    if (hs) hs.textContent = '⇅ ' + tr('web.waves_mini_to_harm');
  }

  function swapMobHarm(open) {
    W.mobHarmOpen = open;
    updateMobHarmUi();
    requestAnimationFrame(() => { drawWaveCanvas(); drawHarmCanvas(); });
  }

  // --- Fetch & Render User Waves 1..8 ---------------------------------------

  async function refresh(slotOverride = null) {
    if (!W.deps || !W.deps.api) return;
    if (typeof slotOverride === 'number' && slotOverride >= 0 && slotOverride < 8) {
      if (slotOverride !== W.slot) W.undoStack = [];
      W.slot = slotOverride;
    }
    const slot = W.slot;
    const edits = W.edits;
    const { status, data } = await W.deps.api('GET', `/api/waves/state?slot=${slot}`);
    if (status !== 200 || !data || !data.ok) return;
    W.slots = data.slots || [];
    W.builtins = data.builtins || [];
    W.images = data.images || [];
    W.auditionSlot = typeof data.auditionSlot === 'number' ? data.auditionSlot : -1;

    // v0.99.29 (S1): drawn on since it was asked for, or a drawing still waits to
    // be saved: the answer is older than the page, whose wave stays.
    if (W.slot !== slot) return;
    if (W.drawing || W.harmDragging || W.edits !== edits || W.committing || (W.commits && W.commits.length)) {
      renderSlotsStrip();
      return;
    }

    if (Array.isArray(data.samples) && data.samples.length === WAVE_N) {
      W.hasWave = true;
      for (let i = 0; i < WAVE_N; ++i) W.samples[i] = data.samples[i];
    } else {
      W.hasWave = false;
      W.samples.fill(0);
    }
    if (Array.isArray(data.harmonics) && data.harmonics.length === HARM_N) {
      for (let i = 0; i < HARM_N; ++i) W.harmonics[i] = data.harmonics[i];
    } else {
      W.harmonics.fill(0);
    }
    if (Array.isArray(data.phases) && data.phases.length === HARM_N) {
      for (let i = 0; i < HARM_N; ++i) W.phases[i] = data.phases[i];
    } else {
      W.phases.fill(-Math.PI / 2);
    }

    populateAssignControls();
    renderSlotsStrip();
    renderSlotMeta();
    updatePlayBtnUi();
    drawWaveCanvas();
    drawHarmCanvas();
    updateSeamWarning();
    if (W.syncState !== 'failed') setSyncUi('synced');
  }

  function populateAssignControls() {
    const bSel = $('waveBuiltinSel');
    if (bSel && bSel.options.length !== W.builtins.length) {
      bSel.innerHTML = '';
      W.builtins.forEach((nm) => {
        const o = document.createElement('option');
        o.value = nm;
        o.textContent = nm.toUpperCase().replace(/_/g, ' ');
        bSel.appendChild(o);
      });
    }
    const iSel = $('waveImgSlotSel');
    if (iSel) {
      const cur = iSel.value;
      iSel.innerHTML = '';
      (W.images || []).forEach((im) => {
        const o = document.createElement('option');
        o.value = String(im.slot);
        o.textContent = `IMG ${im.slot}` + (im.loaded ? ' ●' : '');
        iSel.appendChild(o);
      });
      if (cur) iSel.value = cur;
    }
    const curSlot = W.slots[W.slot];
    if (curSlot && curSlot.kind === 'builtin' && bSel) {
      bSel.value = curSlot.source.slice(8);
    } else if (curSlot && curSlot.kind === 'image' && iSel) {
      const m = curSlot.source.match(/^image:(\d+)(?:\?row=(\d+))?/);
      if (m) {
        iSel.value = m[1];
        const row = m[2] ? Math.min(128, Math.max(1, Number(m[2]) + 1)) : 64;
        $('waveImgRowIn').value = String(row);
        $('waveImgRowVal').textContent = `R${row}`;
      }
    }
  }

  function renderSlotsStrip() {
    const row = $('waveSlotsRow');
    if (!row) return;
    row.innerHTML = '';
    for (let i = 0; i < 8; ++i) {
      const s = W.slots[i] || { slot: i, kind: 'empty', label: '', loaded: false, thumb: [] };
      const btn = document.createElement('button');
      btn.type = 'button';
      btn.className = 'wslot-card' + (i === W.slot ? ' active' : '') + (s.kind === 'empty' ? ' empty' : '');
      btn.dataset.slot = String(i);

      const num = document.createElement('span');
      num.className = 'wslot-num';
      num.textContent = String(i + 1);
      btn.appendChild(num);

      if (s.kind === 'empty' || !s.thumb || s.thumb.length < 2) {
        const em = document.createElement('span');
        em.className = 'wslot-empty-lbl';
        em.textContent = tr('web.waves_empty_slot');
        btn.appendChild(em);
      } else {
        const cv = document.createElement('canvas');
        cv.className = 'wslot-thumb';
        cv.width = 160;
        cv.height = 56;
        drawThumbWave(cv, s.thumb, i === W.slot);
        btn.appendChild(cv);
        const cap = document.createElement('span');
        cap.className = 'wslot-cap';
        cap.textContent = s.label || s.kind;
        btn.appendChild(cap);
      }

      btn.onclick = () => refresh(i);
      row.appendChild(btn);
    }
  }

  function drawThumbWave(cv, pts, active) {
    const pal = window.OGTheme ? window.OGTheme.current() : { accent: '#FF4D5E', accentLight: '#FF7683', highlight: '#FFFFFF', text3: '#6B7488', glowMult: 1 };
    const ha = window.OGTheme ? window.OGTheme.hexAlpha : (h, a) => `rgba(255,255,255,${a})`;
    const ctx = cv.getContext('2d');
    const w = cv.width, h = cv.height;
    ctx.clearRect(0, 0, w, h);
    ctx.strokeStyle = ha(pal.text3, 0.20);
    ctx.lineWidth = 1;
    ctx.beginPath();
    ctx.moveTo(0, h * 0.5); ctx.lineTo(w, h * 0.5);
    ctx.stroke();

    ctx.save();
    ctx.strokeStyle = active ? pal.highlight : pal.accentLight;
    ctx.lineWidth = active ? 2.4 : 1.9;
    if (active && pal.glowMult > 0) { ctx.shadowColor = pal.accent; ctx.shadowBlur = 8 * pal.glowMult; }
    ctx.beginPath();
    const pad = 6;
    for (let i = 0; i < pts.length; ++i) {
      const x = (i / (pts.length - 1)) * w;
      const y = h * 0.5 - pts[i] * (h * 0.5 - pad);
      if (i === 0) ctx.moveTo(x, y); else ctx.lineTo(x, y);
    }
    ctx.stroke();
    ctx.restore();
  }

  function renderSlotMeta() {
    const s = W.slots[W.slot];
    const meta = $('waveMetaLeft');
    const used = $('waveUsedBy');
    if (meta) {
      const srcTag = s && s.label ? ` · ${s.label}` : '';
      meta.textContent = tr('web.waves_meta', [W.slot + 1]) + srcTag;
    }
    if (used) {
      const list = (s && Array.isArray(s.uses) && s.uses.length > 0) ? s.uses.join(' · ') : '';
      used.textContent = list ? tr('web.waves_used_by', [list]) : tr('web.waves_unused');
      used.classList.toggle('used', !!list);
    }
  }

  // --- High-DPI Main 2048-Sample Waveform Canvas ----------------------------

  function sizeCanvas(cv) {
    if (!cv) return null;
    const rect = cv.getBoundingClientRect();
    if (rect.width < 10 || rect.height < 10) return null;
    const dpr = Math.min(window.devicePixelRatio || 1, 2);
    const pw = Math.round(rect.width * dpr);
    const ph = Math.round(rect.height * dpr);
    if (cv.width !== pw || cv.height !== ph) { cv.width = pw; cv.height = ph; }
    const ctx = cv.getContext('2d');
    ctx.setTransform(dpr, 0, 0, dpr, 0, 0);
    return { ctx, w: rect.width, h: rect.height };
  }

  function drawWaveCanvas() {
    const cv = $('waveDrawCanvas');
    const m = sizeCanvas(cv);
    if (!m) return;
    const { ctx, w, h } = m;

    const pal = window.OGTheme ? window.OGTheme.current() : {
      vizBg: '#090B12', accent: '#FF4D5E', accentLight: '#FF8A94', highlight: '#FFFFFF', text2: '#A6B0C4', line2: '#2B2330', isLight: false, isHc: false, glowMult: 1,
    };
    const ha = window.OGTheme ? window.OGTheme.hexAlpha : (h, a) => `rgba(255,77,94,${a})`;
    // Preset-aware tinted background
    ctx.fillStyle = pal.vizBg;
    ctx.fillRect(0, 0, w, h);
    if (!pal.isHc) {
      const bg = ctx.createRadialGradient(w * 0.5, h * 0.5, 10, w * 0.5, h * 0.5, Math.max(w, h) * 0.72);
      bg.addColorStop(0, ha(pal.accent, pal.isLight ? 0.06 : 0.11));
      bg.addColorStop(1, ha(pal.accent, 0));
      ctx.fillStyle = bg;
      ctx.fillRect(0, 0, w, h);
    }

    // Subtle 8x4 grid + center zero line
    ctx.strokeStyle = ha(pal.accent, pal.isLight ? 0.16 : 0.12);
    ctx.lineWidth = 1;
    for (let i = 1; i < 8; ++i) {
      const gx = Math.round((w * i) / 8) + 0.5;
      ctx.beginPath(); ctx.moveTo(gx, 0); ctx.lineTo(gx, h); ctx.stroke();
    }
    for (let j = 1; j < 4; ++j) {
      const gy = Math.round((h * j) / 4) + 0.5;
      ctx.strokeStyle = j === 2 ? ha(pal.accent, pal.isLight ? 0.34 : 0.28) : ha(pal.accent, pal.isLight ? 0.14 : 0.10);
      ctx.beginPath(); ctx.moveTo(0, gy); ctx.lineTo(w, gy); ctx.stroke();
    }

    const padY = Math.max(14, h * 0.08);
    const ampH = h * 0.5 - padY;

    // Subtle accent area fill under waveform
    ctx.save();
    ctx.beginPath();
    ctx.moveTo(0, h * 0.5);
    const step = Math.max(1, Math.floor(WAVE_N / Math.max(256, Math.round(w * 1.5))));
    for (let i = 0; i < WAVE_N; i += step) {
      const x = (i / (WAVE_N - 1)) * w;
      const y = h * 0.5 - W.samples[i] * ampH;
      ctx.lineTo(x, y);
    }
    ctx.lineTo(w, h * 0.5 - W.samples[WAVE_N - 1] * ampH);
    ctx.lineTo(w, h * 0.5);
    ctx.closePath();
    const fillG = ctx.createLinearGradient(0, padY, 0, h - padY);
    fillG.addColorStop(0, ha(pal.accent, pal.isLight ? 0.16 : 0.18));
    fillG.addColorStop(0.5, ha(pal.accent, 0.03));
    fillG.addColorStop(1, ha(pal.accent, pal.isLight ? 0.16 : 0.18));
    ctx.fillStyle = fillG;
    ctx.fill();
    ctx.restore();

    // Glowing accent outer stroke + crisp inner core
    const tracePath = () => {
      ctx.beginPath();
      for (let i = 0; i < WAVE_N; i += step) {
        const x = (i / (WAVE_N - 1)) * w;
        const y = h * 0.5 - W.samples[i] * ampH;
        if (i === 0) ctx.moveTo(x, y); else ctx.lineTo(x, y);
      }
      ctx.lineTo(w, h * 0.5 - W.samples[WAVE_N - 1] * ampH);
    };
    ctx.save();
    ctx.lineJoin = 'round';
    ctx.lineCap = 'round';
    ctx.shadowColor = pal.accent;
    ctx.shadowBlur = 14 * pal.glowMult;
    ctx.strokeStyle = ha(pal.accent, pal.isLight ? 0.90 : 0.82);
    ctx.lineWidth = pal.isLight ? 3.2 : 4.2;
    tracePath();
    ctx.stroke();

    ctx.shadowBlur = 6 * pal.glowMult;
    ctx.shadowColor = pal.highlight;
    ctx.strokeStyle = pal.isLight ? pal.accentLight : pal.highlight;
    ctx.lineWidth = pal.isLight ? 1.5 : 2.0;
    tracePath();
    ctx.stroke();
    ctx.restore();

    if (!W.hasWave && !W.drawing && !isMini($('waveDrawWrap'))) {
      ctx.fillStyle = ha(pal.text2, 0.72);
      ctx.font = '600 13px "Space Grotesk", "Noto Sans JP", sans-serif';
      ctx.textAlign = 'center';
      ctx.textBaseline = 'middle';
      ctx.fillText(tr('web.waves_draw_hint'), w * 0.5, h * 0.5 - 22);
    }

    // Brush ring while actively drawing
    if (W.drawing && W.drawPt) {
      ctx.save();
      ctx.shadowColor = pal.accent;
      ctx.shadowBlur = 12 * pal.glowMult;
      ctx.fillStyle = ha(pal.accent, 0.18);
      ctx.strokeStyle = pal.accent;
      ctx.lineWidth = 2.2;
      ctx.beginPath();
      ctx.arc(W.drawPt.x, W.drawPt.y, 11, 0, Math.PI * 2);
      ctx.fill();
      ctx.stroke();
      ctx.restore();
    }
  }

  // --- Harmonics Bar Graph Canvas (1..24 / 1..64) ---------------------------

  function drawHarmCanvas() {
    const cv = $('waveHarmCanvas');
    const m = sizeCanvas(cv);
    if (!m) return;
    const { ctx, w, h } = m;
    const pal = window.OGTheme ? window.OGTheme.current() : {
      vizBg: '#0A0D16', accent: '#FF4D5E', accentLight: '#D95A69', highlight: '#FFFFFF', text3: '#7C87A0', line: '#1A1F2A', line2: '#2B2330', glowMult: 1,
    };
    ctx.fillStyle = pal.vizBg;
    ctx.fillRect(0, 0, w, h);

    const n = W.harmCount;
    const mini = isMini($('waveHarmCard'));  // v0.99.6: the thin strip under the waveform
    const padL = mini ? 4 : 8, padR = mini ? 4 : 8, padT = mini ? 3 : 10, padB = mini ? 3 : 22;
    const plotW = Math.max(10, w - padL - padR);
    const plotH = Math.max(10, h - padT - padB);
    const slotW = plotW / n;
    const barW = Math.max(2, slotW - (n > 32 ? 1.5 : 3.5));

    // Baseline
    ctx.strokeStyle = pal.line2;
    ctx.beginPath();
    ctx.moveTo(padL, padT + plotH + 0.5);
    ctx.lineTo(w - padR, padT + plotH + 0.5);
    ctx.stroke();

    for (let i = 0; i < n; ++i) {
      const mag = Math.max(0, Math.min(1, W.harmonics[i] || 0));
      const bh = Math.max(2, mag * plotH);
      const bx = padL + i * slotW + (slotW - barW) * 0.5;
      const by = padT + plotH - bh;
      const isPeak = mag > 0.72;
      ctx.save();
      if (isPeak) {
        ctx.shadowColor = pal.accent;
        ctx.shadowBlur = 8 * pal.glowMult;
        ctx.fillStyle = pal.highlight;
      } else if (mag > 0.04) {
        ctx.fillStyle = pal.accent;
      } else {
        ctx.fillStyle = pal.line2;
      }
      ctx.beginPath();
      ctx.roundRect(bx, by, barW, bh, 1.5);
      ctx.fill();
      ctx.restore();
    }

    // Footer axis labels (1 .. 24/64)
    if (mini) return;
    ctx.fillStyle = pal.text3;
    ctx.font = '700 10px "JetBrains Mono", monospace';
    ctx.textBaseline = 'bottom';
    ctx.textAlign = 'left';
    ctx.fillText('1', padL, h - 4);
    ctx.textAlign = 'center';
    ctx.fillText(String(Math.round(n / 2)), padL + plotW * 0.5, h - 4);
    ctx.textAlign = 'right';
    ctx.fillText(String(n), w - padR, h - 4);
  }

  // Fast client-side preview while dragging harmonic bars (server computes exact FFT on release)
  function previewFromHarmonicsLocal() {
    let peak = 0;
    for (let i = 0; i < WAVE_N; ++i) {
      const x = (2 * Math.PI * i) / WAVE_N;
      let s = 0;
      for (let h = 1; h <= W.harmCount; ++h) {
        const m = W.harmonics[h - 1];
        if (m > 0.001) s += m * Math.cos(h * x + W.phases[h - 1]);
      }
      W.samples[i] = s;
      const a = Math.abs(s);
      if (a > peak) peak = a;
    }
    if (peak > 1e-6) {
      const inv = 1 / peak;
      for (let i = 0; i < WAVE_N; ++i) W.samples[i] *= inv;
    }
    W.hasWave = peak > 1e-6;
    drawWaveCanvas();
  }

  // v0.99.6: the harmonics of the waveform being drawn, worked out here so the
  // harmonics view follows the pen (the device sends the exact ones on release;
  // same analysis: the mean taken out, magnitudes scaled to the largest).
  function analyzeHarmonicsLocal() {
    const mags = new Float64Array(HARM_N);
    let mean = 0;
    for (let i = 0; i < WAVE_N; ++i) mean += W.samples[i];
    mean /= WAVE_N;
    let maxMag = 0;
    for (let h = 1; h <= HARM_N; ++h) {
      let re = 0, im = 0;
      const k = (2 * Math.PI * h) / WAVE_N;
      for (let i = 0; i < WAVE_N; i += 2) {  // every other sample: plenty for 64 harmonics
        const v = W.samples[i] - mean;
        re += v * Math.cos(k * i);
        im -= v * Math.sin(k * i);
      }
      const m = Math.hypot(re, im);
      mags[h - 1] = m;
      if (m > maxMag) maxMag = m;
      W.phases[h - 1] = m > 1e-9 ? Math.atan2(im, re) : -Math.PI / 2;
    }
    for (let i = 0; i < HARM_N; ++i) W.harmonics[i] = maxMag > 1e-12 ? mags[i] / maxMag : 0;
  }

  let harmFollowRaf = 0;
  function scheduleHarmFollow() {
    if (harmFollowRaf) return;
    harmFollowRaf = requestAnimationFrame(() => {
      harmFollowRaf = 0;
      analyzeHarmonicsLocal();
      drawHarmCanvas();
    });
  }

  function pushUndo() {
    W.undoStack.push(new Float32Array(W.samples));
    if (W.undoStack.length > 20) W.undoStack.shift();
  }

  function updateSeamWarning() {
    const box = $('waveSeamWarn');
    if (!box) return;
    const gap = W.hasWave ? Math.abs(W.samples[WAVE_N - 1] - W.samples[0]) : 0;
    box.classList.toggle('hidden', gap <= 0.25);
  }

  function closeSharedWaveModal() {
    W.pendingSharedPayload = null;
    const m = $('waveSharedModal');
    if (m) m.classList.add('hidden');
  }

  function openSharedWaveModal(data, origPayload) {
    W.drawing = false;
    W.harmDragging = false;
    W.drawPt = null;
    W.pendingSharedPayload = origPayload;
    const names = Array.isArray(data.usedByPatches) && data.usedByPatches.length > 0
      ? data.usedByPatches.slice(0, 4).join(', ') + (data.usedByPatches.length > 4 ? ` (+${data.usedByPatches.length - 4})` : '')
      : (data.path || '');
    $('waveSharedBody').textContent = tr('web.waves_shared_body', [names]);
    $('waveSharedNameIn').value = data.suggestedName || `wave_${W.slot + 1}_2`;
    $('waveSharedOverBtn').disabled = !!data.factory;
    $('waveSharedModal').classList.remove('hidden');
    $('waveSharedNameIn').focus();
  }

  function sendLiveMemoryUpdate(payload) {
    W.edits = (W.edits || 0) + 1;
    const now = performance.now();
    const doSend = async () => {
      W.lastLiveSendMs = performance.now();
      setSyncUi('syncing');
      const { status, data } = await W.deps.api('POST', '/api/waves/slot', { ...payload, commit: false });
      if (status === 200 && data && data.ok) setSyncUi('synced');
    };
    if (now - W.lastLiveSendMs >= 110) {
      clearTimeout(W.liveTimer);
      doSend();
    } else {
      clearTimeout(W.liveTimer);
      W.liveTimer = setTimeout(doSend, 110 - (now - W.lastLiveSendMs));
    }
    // 400 ms idle fallback commit (same persistence policy as PERF edits)
    clearTimeout(W.idleCommitTimer);
    W.idleCommitTimer = setTimeout(() => {
      if (!W.drawing && !W.harmDragging) return;
      commitSamplesToDevice({ ...payload, commit: true });
    }, 400);
  }

  // v0.99.29 (S1): one after the other: on a slow disk the next wave drawn waits
  // here for the one being written (only the last drawing of a slot is kept).
  function commitSamplesToDevice(payload) {
    clearTimeout(W.liveTimer);
    clearTimeout(W.idleCommitTimer);
    clearTimeout(W.syncTimer);
    setSyncUi('syncing');
    W.edits = (W.edits || 0) + 1;
    const req = { commit: true, ...payload };
    W.commits = W.commits || [];
    const last = W.commits[W.commits.length - 1];
    if (last && last.action === req.action && last.slot === req.slot && !last.op && !last.name && !req.name && !!last.forceOverwrite === !!req.forceOverwrite) {
      W.commits[W.commits.length - 1] = req;
    } else {
      W.commits.push(req);
    }
    W.syncTimer = setTimeout(sendCommits, 60);
  }

  async function sendCommits() {
    if (W.committing) return;
    W.committing = true;
    try {
      while (W.commits && W.commits.length) await sendCommit(W.commits.shift());
    } finally {
      W.committing = false;
    }
  }

  async function sendCommit(reqPayload) {
    const edits = W.edits;
    const { status, data } = await W.deps.api('POST', '/api/waves/slot', reqPayload);
    if (status === 200 && data && data.ok && (W.edits !== edits || W.drawing || W.harmDragging || W.slot !== reqPayload.slot)) {
      // Drawn on (or another slot chosen) meanwhile: what is on the page stays.
      if (!W.commits.length) setSyncUi('synced');
      return;
    }
    if (status === 409 && data && data.shared) {
      setSyncUi('synced');
      updateSeamWarning();
      openSharedWaveModal(data, reqPayload);
      return;
    }
    if (status === 200 && data && data.ok) {
      if (Array.isArray(data.samples) && data.samples.length === WAVE_N) {
        W.hasWave = true;
        for (let i = 0; i < WAVE_N; ++i) W.samples[i] = data.samples[i];
      }
      if (Array.isArray(data.harmonics) && data.harmonics.length === HARM_N) {
        for (let i = 0; i < HARM_N; ++i) W.harmonics[i] = data.harmonics[i];
      }
      if (Array.isArray(data.phases) && data.phases.length === HARM_N) {
        for (let i = 0; i < HARM_N; ++i) W.phases[i] = data.phases[i];
      }
      // Update slot thumbnail immediately
      const thumb = [];
      for (let i = 0; i < 128; ++i) thumb.push(W.samples[Math.floor((i * WAVE_N) / 128)]);
      if (W.slots[W.slot]) {
        W.slots[W.slot].source = data.source || W.slots[W.slot].source;
        W.slots[W.slot].kind = data.kind || 'wav';
        W.slots[W.slot].label = data.label || W.slots[W.slot].label;
        W.slots[W.slot].uses = data.uses || W.slots[W.slot].uses;
        W.slots[W.slot].loaded = true;
        W.slots[W.slot].thumb = thumb;
      }
      renderSlotsStrip();
      renderSlotMeta();
      drawWaveCanvas();
      drawHarmCanvas();
      updateSeamWarning();
      setSyncUi('synced');
    } else {
      setSyncUi('failed');
      if (data && data.error && W.deps.showToast) W.deps.showToast(data.error);
    }
  }

  function wireDrawCanvas() {
    const cv = $('waveDrawCanvas');
    if (!cv) return;
    const evToSample = (ev) => {
      const r = cv.getBoundingClientRect();
      const padY = Math.max(14, r.height * 0.08);
      const ampH = Math.max(1, r.height * 0.5 - padY);
      const lx = Math.max(0, Math.min(r.width, ev.clientX - r.left));
      const ly = Math.max(padY, Math.min(r.height - padY, ev.clientY - r.top));
      let idx = Math.max(0, Math.min(WAVE_N - 1, Math.round((lx / Math.max(1, r.width)) * (WAVE_N - 1))));
      if (lx <= 6) idx = 0;
      else if (lx >= r.width - 6) idx = WAVE_N - 1;
      const val = Math.max(-1, Math.min(1, (r.height * 0.5 - ly) / ampH));
      return { lx, ly, idx, val };
    };

    cv.addEventListener('pointerdown', (ev) => {
      ev.preventDefault();
      try { cv.setPointerCapture(ev.pointerId); } catch (_) {}
      pushUndo();
      const p = evToSample(ev);
      W.drawing = true;
      W.hasWave = true;
      W.drawPt = { x: p.lx, y: p.ly };
      W.lastIdx = p.idx;
      W.lastVal = p.val;
      if (W.tool === 'line') {
        W.lineStart = { idx: p.idx, val: p.val };
        W.lineBase = new Float32Array(W.samples);
      } else {
        W.samples[p.idx] = p.val;
      }
      drawWaveCanvas();
    });

    cv.addEventListener('pointermove', (ev) => {
      if (!W.drawing) return;
      ev.preventDefault();
      const p = evToSample(ev);
      W.drawPt = { x: p.lx, y: p.ly };
      if (W.tool === 'line' && W.lineStart && W.lineBase) {
        W.samples.set(W.lineBase);
        const i0 = Math.min(W.lineStart.idx, p.idx);
        const i1 = Math.max(W.lineStart.idx, p.idx);
        const v0 = W.lineStart.idx <= p.idx ? W.lineStart.val : p.val;
        const v1 = W.lineStart.idx <= p.idx ? p.val : W.lineStart.val;
        const span = Math.max(1, i1 - i0);
        for (let i = i0; i <= i1; ++i) {
          W.samples[i] = v0 + ((i - i0) / span) * (v1 - v0);
        }
      } else {
        const i0 = Math.min(W.lastIdx, p.idx);
        const i1 = Math.max(W.lastIdx, p.idx);
        const v0 = W.lastIdx <= p.idx ? W.lastVal : p.val;
        const v1 = W.lastIdx <= p.idx ? p.val : W.lastVal;
        const span = Math.max(1, i1 - i0);
        for (let i = i0; i <= i1; ++i) {
          W.samples[i] = v0 + ((i - i0) / span) * (v1 - v0);
        }
        W.lastIdx = p.idx;
        W.lastVal = p.val;
      }
      drawWaveCanvas();
      updateSeamWarning();
      scheduleHarmFollow();
      sendLiveMemoryUpdate({ action: 'set_samples', slot: W.slot, samples: Array.from(W.samples) });
    });

    const finishDraw = () => {
      if (!W.drawing) return;
      W.drawing = false;
      W.drawPt = null;
      W.lineStart = null;
      W.lineBase = null;
      drawWaveCanvas();
      updateSeamWarning();
      commitSamplesToDevice({ action: 'set_samples', slot: W.slot, samples: Array.from(W.samples), commit: true });
    };
    cv.addEventListener('pointerup', finishDraw);
    cv.addEventListener('pointercancel', finishDraw);
  }

  function wireHarmCanvas() {
    const cv = $('waveHarmCanvas');
    if (!cv) return;
    let lastBar = -1;
    let lastMag = 0;
    const applyEv = (ev) => {
      const r = cv.getBoundingClientRect();
      const padL = 8, padR = 8, padT = 10, padB = 22;
      const plotW = Math.max(10, r.width - padL - padR);
      const plotH = Math.max(10, r.height - padT - padB);
      const lx = ev.clientX - r.left;
      const ly = ev.clientY - r.top;
      const idx = Math.max(0, Math.min(W.harmCount - 1, Math.floor(((lx - padL) / plotW) * W.harmCount)));
      const mag = Math.max(0, Math.min(1, 1 - (ly - padT) / plotH));
      if (lastBar >= 0) {
        const a = Math.min(lastBar, idx), b = Math.max(lastBar, idx);
        const va = lastBar <= idx ? lastMag : mag;
        const vb = lastBar <= idx ? mag : lastMag;
        const span = Math.max(1, b - a);
        for (let i = a; i <= b; ++i) W.harmonics[i] = va + ((i - a) / span) * (vb - va);
      } else {
        W.harmonics[idx] = mag;
      }
      lastBar = idx;
      lastMag = mag;
      drawHarmCanvas();
      previewFromHarmonicsLocal();
      updateSeamWarning();
      sendLiveMemoryUpdate({
        action: 'set_samples',
        slot: W.slot,
        harmonics: Array.from(W.harmonics),
        phases: Array.from(W.phases),
      });
    };

    cv.addEventListener('pointerdown', (ev) => {
      ev.preventDefault();
      try { cv.setPointerCapture(ev.pointerId); } catch (_) {}
      pushUndo();
      W.harmDragging = true;
      lastBar = -1;
      applyEv(ev);
    });
    cv.addEventListener('pointermove', (ev) => {
      if (!W.harmDragging) return;
      ev.preventDefault();
      applyEv(ev);
    });
    const finishHarm = () => {
      if (!W.harmDragging) return;
      W.harmDragging = false;
      lastBar = -1;
      commitSamplesToDevice({
        action: 'set_samples',
        slot: W.slot,
        harmonics: Array.from(W.harmonics),
        phases: Array.from(W.phases),
      });
    };
    cv.addEventListener('pointerup', finishHarm);
    cv.addEventListener('pointercancel', finishHarm);
  }

  // --- Sub-Mode 2: TABLE / 1-WAVE MAKER (SMP > TABLE) -----------------------

  function populateTablePitchSel() {
    const sel = $('tblPitchSel');
    if (!sel || sel.options.length > 0) return;
    const autoO = document.createElement('option');
    autoO.value = '-1';
    autoO.textContent = tr('web.waves_tbl_auto');
    sel.appendChild(autoO);
    for (let n = 24; n <= 96; ++n) {
      const o = document.createElement('option');
      o.value = String(n);
      o.textContent = `${midiName(n)} (${Math.round(440 * Math.pow(2, (n - 69) / 12))} Hz)`;
      sel.appendChild(o);
    }
  }

  async function refreshTablePreview() {
    if (!W.tbl.path || !W.deps) return;
    const { status, data } = await W.deps.api('POST', '/api/waves/table_maker', {
      action: 'preview',
      path: W.tbl.path,
      startFrac: W.tbl.startFrac,
      endFrac: W.tbl.endFrac,
      frames: W.tbl.frames,
      cycles: W.tbl.cycles,
      align: W.tbl.align,
      pitchNote: W.tbl.pitchNote,
    });
    if (status !== 200 || !data || !data.ok) {
      if (data && data.error && W.deps.showToast) W.deps.showToast(data.error);
      return;
    }
    W.tbl.data = data;
    $('tblEmptyMsg').classList.add('hidden');
    $('tblWork').classList.remove('hidden');
    $('tblAudBtn').classList.remove('hidden');
    $('tblSrcPath').textContent = data.path;
    const badge = $('tblPitchBadge');
    badge.classList.remove('hidden');
    badge.textContent = data.tableOk && data.hz > 0
      ? `PITCH: ${data.detectedNote >= 0 ? midiName(data.detectedNote) + ' ' : ''}(${data.hz.toFixed(1)} Hz) · ${data.frames}F`
      : `PITCH: ${data.tableError || '—'}`;
    if (!$('tblOutName').value) $('tblOutName').value = data.suggestedTableName || 'table_wt';
    updateTableRangeLabel();
    drawTableCanvases();
    updateAudioBtns();
  }

  function scheduleTablePreview() {
    clearTimeout(W.tbl.timer);
    W.tbl.timer = setTimeout(refreshTablePreview, 200);
  }

  function updateTableRangeLabel() {
    const d = W.tbl.data;
    if (!d) return;
    const dur = d.durationSec || 0;
    $('tblRangeLbl').textContent = `S ${(W.tbl.startFrac * dur).toFixed(2)}s – E ${(W.tbl.endFrac * dur).toFixed(2)}s`;
    $('tblFramesLbl').textContent = `${d.tableOk ? d.frames : 0} frames`;
  }

  function drawRangeWaveform(cv, overview, startFrac, endFrac, extraCb) {
    const m = sizeCanvas(cv);
    if (!m) return;
    const { ctx, w, h } = m;
    ctx.fillStyle = '#0A0D16';
    ctx.fillRect(0, 0, w, h);

    ctx.strokeStyle = 'rgba(255,255,255,0.08)';
    ctx.beginPath(); ctx.moveTo(0, h * 0.5); ctx.lineTo(w, h * 0.5); ctx.stroke();

    const sX = startFrac * w;
    const eX = endFrac * w;

    // Dim outside S..E
    ctx.fillStyle = 'rgba(0,0,0,0.52)';
    ctx.fillRect(0, 0, sX, h);
    ctx.fillRect(eX, 0, w - eX, h);

    // Highlight S..E band
    ctx.fillStyle = 'rgba(255, 77, 94, 0.08)';
    ctx.fillRect(sX, 0, Math.max(1, eX - sX), h);

    // Waveform bars
    if (Array.isArray(overview) && overview.length > 0) {
      const bw = w / overview.length;
      for (let i = 0; i < overview.length; ++i) {
        const x = i * bw;
        const inside = (x >= sX && x <= eX);
        ctx.fillStyle = inside ? '#FF6676' : '#3A4358';
        const lo = overview[i][0], hi = overview[i][1];
        const y0 = h * 0.5 - hi * (h * 0.44);
        const y1 = h * 0.5 - lo * (h * 0.44);
        ctx.fillRect(x, y0, Math.max(1, bw - 0.5), Math.max(1.5, y1 - y0));
      }
    }

    if (extraCb) extraCb(ctx, w, h);

    // S & E draggable handles
    const drawHandle = (x, col, lbl) => {
      ctx.strokeStyle = col;
      ctx.lineWidth = 2;
      ctx.beginPath(); ctx.moveTo(x, 0); ctx.lineTo(x, h); ctx.stroke();
      ctx.fillStyle = col;
      ctx.beginPath(); ctx.roundRect(Math.max(2, Math.min(w - 18, x - 8)), 3, 16, 15, 3); ctx.fill();
      ctx.fillStyle = '#07090E';
      ctx.font = '800 10px "JetBrains Mono", monospace';
      ctx.textAlign = 'center'; ctx.textBaseline = 'middle';
      ctx.fillText(lbl, Math.max(10, Math.min(w - 10, x)), 10.5);
    };
    drawHandle(sX, '#4DE3A1', 'S');
    drawHandle(eX, '#FFB547', 'E');
  }

  function drawTableCanvases() {
    const d = W.tbl.data;
    if (!d) return;
    drawRangeWaveform($('tblWaveCanvas'), d.overview, W.tbl.startFrac, W.tbl.endFrac, (ctx, w, h) => {
      // Pitch track overlay (cyan)
      if (Array.isArray(d.pitchTrack) && d.pitchTrack.length >= 2) {
        ctx.strokeStyle = '#38BDF8';
        ctx.lineWidth = 1.6;
        ctx.beginPath();
        d.pitchTrack.forEach((pt, idx) => {
          const x = pt[0] * w;
          const midi = 69 + 12 * Math.log2(Math.max(20, pt[1]) / 440);
          const y = h - ((Math.max(24, Math.min(96, midi)) - 24) / 72) * (h - 24) - 8;
          if (idx === 0) ctx.moveTo(x, y); else ctx.lineTo(x, y);
        });
        ctx.stroke();
      }
      // Cut places (amber vertical markers)
      if (Array.isArray(d.places)) {
        ctx.strokeStyle = 'rgba(255, 181, 71, 0.72)';
        ctx.lineWidth = 1;
        d.places.forEach((f) => {
          const x = Math.round(f * w) + 0.5;
          ctx.beginPath(); ctx.moveTo(x, 18); ctx.lineTo(x, h - 4); ctx.stroke();
        });
      }
    });

    // Stacked 3D wavetable frame preview
    const fCv = $('tblFramesCanvas');
    const fm = sizeCanvas(fCv);
    if (!fm) return;
    const { ctx, w, h } = fm;
    ctx.fillStyle = '#0A0D16';
    ctx.fillRect(0, 0, w, h);
    const frames = d.framePreviews || [];
    if (frames.length === 0) {
      ctx.fillStyle = '#7C87A0';
      ctx.font = '600 12px "Space Grotesk", "Noto Sans JP", sans-serif';
      ctx.textAlign = 'center'; ctx.textBaseline = 'middle';
      ctx.fillText(d.tableError || 'No pitched frames', w * 0.5, h * 0.5);
      return;
    }
    const n = frames.length;
    const padX = 14, padTop = 22, padBot = 18;
    const availH = Math.max(20, h - padTop - padBot);
    const amp = Math.min(18, availH / Math.max(3, n * 0.55));
    for (let k = n - 1; k >= 0; --k) {
      const t = n > 1 ? k / (n - 1) : 0;
      const baseY = padTop + (1 - t) * (availH - amp) + amp * 0.5;
      const xOff = t * 18;
      const spanW = w - padX * 2 - 18;
      const pts = frames[k];
      ctx.save();
      ctx.strokeStyle = k === 0 ? '#FFFFFF' : `rgba(255, ${Math.round(90 + t * 90)}, ${Math.round(105 + t * 70)}, ${0.42 + (1 - t) * 0.55})`;
      ctx.lineWidth = k === 0 ? 1.9 : 1.2;
      if (k === 0) { ctx.shadowColor = '#FF4D5E'; ctx.shadowBlur = 7; }
      ctx.beginPath();
      for (let i = 0; i < pts.length; ++i) {
        const x = padX + xOff + (i / (pts.length - 1)) * spanW;
        const y = baseY - pts[i] * amp;
        if (i === 0) ctx.moveTo(x, y); else ctx.lineTo(x, y);
      }
      ctx.stroke();
      ctx.restore();
    }
  }

  function wireRangeDrag(cv, stateObj, onUpdate, onCommit) {
    if (!cv) return;
    cv.addEventListener('pointerdown', (ev) => {
      if (!stateObj.data) return;
      const r = cv.getBoundingClientRect();
      const frac = Math.max(0, Math.min(1, (ev.clientX - r.left) / Math.max(1, r.width)));
      const dS = Math.abs(frac - stateObj.startFrac);
      const dE = Math.abs(frac - stateObj.endFrac);
      stateObj.dragHandle = dS <= dE ? 's' : 'e';
      ev.preventDefault();
      try { cv.setPointerCapture(ev.pointerId); } catch (_) {}
      if (stateObj.dragHandle === 's') stateObj.startFrac = Math.min(stateObj.endFrac - 0.02, frac);
      else stateObj.endFrac = Math.max(stateObj.startFrac + 0.02, frac);
      onUpdate();
    });
    cv.addEventListener('pointermove', (ev) => {
      if (!stateObj.dragHandle) return;
      ev.preventDefault();
      const r = cv.getBoundingClientRect();
      const frac = Math.max(0, Math.min(1, (ev.clientX - r.left) / Math.max(1, r.width)));
      if (stateObj.dragHandle === 's') stateObj.startFrac = Math.max(0, Math.min(stateObj.endFrac - 0.02, frac));
      else stateObj.endFrac = Math.min(1, Math.max(stateObj.startFrac + 0.02, frac));
      onUpdate();
    });
    const end = () => {
      if (!stateObj.dragHandle) return;
      stateObj.dragHandle = null;
      if (onCommit) onCommit();
    };
    cv.addEventListener('pointerup', end);
    cv.addEventListener('pointercancel', end);
  }

  // --- Sub-Mode 3: SAMPLE EDIT (SMP > EDIT) ---------------------------------

  async function inspectSample(rel) {
    if (!rel || !W.deps) return;
    const { status, data } = await W.deps.api('POST', '/api/waves/sample_edit', { action: 'inspect', path: rel });
    if (status !== 200 || !data || !data.ok) {
      if (data && data.error && W.deps.showToast) W.deps.showToast(data.error);
      return;
    }
    W.smp.path = data.path;
    W.smp.data = data;
    W.smp.startFrac = 0.0;
    W.smp.endFrac = 1.0;
    $('smpEmptyMsg').classList.add('hidden');
    $('smpWork').classList.remove('hidden');
    $('smpAudBtn').classList.remove('hidden');
    $('smpSrcPath').textContent = data.path;
    const info = $('smpInfoBadge');
    info.classList.remove('hidden');
    info.textContent = `${(data.sampleRate / 1000).toFixed(1)}k · ${data.channels}ch · ${data.durationSec.toFixed(2)}s`;
    $('smpOutName').value = data.suggestedName || 'sample_e1';
    renderSmpParams();
    updateSmpRangeLabel();
    drawSmpCanvas();
    updateAudioBtns();
  }

  function updateSmpRangeLabel() {
    const d = W.smp.data;
    if (!d) return;
    const dur = d.durationSec || 0;
    $('smpRangeLbl').textContent = `S ${(W.smp.startFrac * dur).toFixed(2)}s – E ${(W.smp.endFrac * dur).toFixed(2)}s`;
  }

  function drawSmpCanvas() {
    if (!W.smp.data) return;
    drawRangeWaveform($('smpEditCanvas'), W.smp.data.overview, W.smp.startFrac, W.smp.endFrac);
  }

  function renderSmpKinds() {
    const wrap = $('smpKindPills');
    if (!wrap) return;
    wrap.innerHTML = '';
    EDIT_KINDS.forEach((k) => {
      const b = document.createElement('button');
      b.type = 'button';
      b.className = 'pb-cat-pill' + (W.smp.kind === k.id ? ' active' : '');
      b.textContent = k.label;
      b.onclick = () => {
        W.smp.kind = k.id;
        renderSmpKinds();
        renderSmpParams();
      };
      wrap.appendChild(b);
    });
  }

  function renderSmpParams() {
    const grid = $('smpParamGrid');
    if (!grid) return;
    grid.innerHTML = '';
    const addNum = (lbl, key, min, max, step, unit) => {
      const f = document.createElement('div'); f.className = 'pfield';
      const l = document.createElement('span'); l.className = 'pfield-lbl'; l.textContent = unit ? `${lbl} (${unit})` : lbl;
      const inp = document.createElement('input');
      inp.type = 'number'; inp.className = 'pfield-num';
      inp.min = String(min); inp.max = String(max); inp.step = String(step);
      inp.value = String(W.smp.params[key]);
      inp.onchange = () => {
        const v = Math.max(min, Math.min(max, Number(inp.value) || 0));
        W.smp.params[key] = step >= 1 ? Math.round(v) : Math.round(v * 100) / 100;
        inp.value = String(W.smp.params[key]);
      };
      f.append(l, inp);
      grid.appendChild(f);
    };
    switch (W.smp.kind) {
      case 'normalize': addNum('PEAK', 'peakDb', -24, 0, 0.5, 'dBFS'); break;
      case 'fade':
        addNum('FADE IN', 'fadeInMs', 0, 5000, 10, 'ms');
        addNum('FADE OUT', 'fadeOutMs', 0, 5000, 10, 'ms');
        break;
      case 'gain': addNum('GAIN', 'gainDb', -24, 24, 0.5, 'dB'); break;
      case 'pitch': addNum('PITCH', 'semitones', -24, 24, 0.5, 'st'); break;
      case 'stretch': addNum('STRETCH', 'factor', 0.25, 4.0, 0.05, 'x'); break;
      case 'crush':
        addNum('BITS', 'bits', 2, 16, 1, 'bit');
        addNum('DOWNSAMPLE', 'down', 1, 32, 1, 'x');
        break;
      default: {
        const note = document.createElement('div');
        note.className = 'wave-param-note';
        note.textContent = W.smp.kind === 'trim' ? 'S – E の範囲を切り出して別名保存します' : 'S – E の範囲を逆再生して別名保存します';
        grid.appendChild(note);
        break;
      }
    }
  }

  function updateAudioBtns() {
    const playing = (W.deps && W.deps.getPlayingRel) ? W.deps.getPlayingRel() : '';
    const tb = $('tblAudBtn');
    if (tb && W.tbl.path) {
      const on = playing === W.tbl.path;
      tb.classList.toggle('playing', on);
      tb.textContent = on ? '■' : '▶';
    }
    const sb = $('smpAudBtn');
    if (sb && W.smp.path) {
      const on = playing === W.smp.path;
      sb.classList.toggle('playing', on);
      sb.textContent = on ? '■' : '▶';
    }
  }

  function switchSubMode(m) {
    W.mode = m;
    document.querySelectorAll('#wavesModePills .waves-mode-btn').forEach((b) => {
      b.classList.toggle('active', b.dataset.wmode === m);
    });
    $('wavesPanelDraw').classList.toggle('hidden', m !== 'draw');
    $('wavesPanelTable').classList.toggle('hidden', m !== 'table');
    $('wavesPanelSample').classList.toggle('hidden', m !== 'sample');
    if (m === 'draw') {
      requestAnimationFrame(() => { drawWaveCanvas(); drawHarmCanvas(); });
    } else if (m === 'table') {
      populateTablePitchSel();
      requestAnimationFrame(drawTableCanvases);
    } else if (m === 'sample') {
      renderSmpKinds();
      renderSmpParams();
      requestAnimationFrame(drawSmpCanvas);
    }
  }

  function init(deps) {
    W.deps = deps;

    document.querySelectorAll('#wavesModePills .waves-mode-btn').forEach((b) => {
      b.onclick = () => switchSubMode(b.dataset.wmode);
    });

    // Drawing tools (Pen / Line)
    document.querySelectorAll('#waveToolBar [data-wtool]').forEach((b) => {
      b.onclick = () => {
        W.tool = b.dataset.wtool;
        document.querySelectorAll('#waveToolBar [data-wtool]').forEach((x) => x.classList.toggle('active', x.dataset.wtool === W.tool));
      };
    });

    // Single-cycle transforms (shared C++ viz_data::waveTransformCycle)
    document.querySelectorAll('#waveToolBar [data-wop]').forEach((b) => {
      b.onclick = () => {
        pushUndo();
        commitSamplesToDevice({ action: 'set_samples', slot: W.slot, samples: Array.from(W.samples), op: b.dataset.wop });
      };
    });

    $('wOpUndo').onclick = () => {
      if (W.undoStack.length === 0) return;
      W.samples.set(W.undoStack.pop());
      drawWaveCanvas();
      commitSamplesToDevice({ action: 'set_samples', slot: W.slot, samples: Array.from(W.samples) });
    };

    // Quick fix button in seam warning banner
    $('waveSeamFixBtn').onclick = () => {
      pushUndo();
      commitSamplesToDevice({ action: 'set_samples', slot: W.slot, samples: Array.from(W.samples), op: 'seamless', commit: true });
    };

    // Shared WAV overwrite vs Save As modal actions
    $('waveSharedSaveAsBtn').onclick = async () => {
      const p = W.pendingSharedPayload;
      const newName = $('waveSharedNameIn').value.trim();
      if (!p || !newName) return;
      closeSharedWaveModal();
      const saveReq = { ...p, action: 'save_as', name: newName, commit: true, forceOverwrite: false };
      delete saveReq.op;
      saveReq.samples = Array.from(W.samples);
      delete saveReq.harmonics;
      delete saveReq.phases;
      commitSamplesToDevice(saveReq);
    };
    $('waveSharedOverBtn').onclick = () => {
      const p = W.pendingSharedPayload;
      if (!p) return;
      closeSharedWaveModal();
      commitSamplesToDevice({ ...p, commit: true, forceOverwrite: true });
    };
    $('waveSharedCancelBtn').onclick = closeSharedWaveModal;
    $('waveSharedModal').addEventListener('click', (e) => { if (e.target === $('waveSharedModal')) closeSharedWaveModal(); });

    $('wOpSaveWav').onclick = async () => {
      const name = window.prompt(tr('web.waves_save_prompt'), `wave_${W.slot + 1}`);
      if (!name || !name.trim()) return;
      const req = { action: 'save_as', slot: W.slot, name: name.trim(), samples: Array.from(W.samples), commit: true };
      const { status, data } = await W.deps.api('POST', '/api/waves/slot', req);
      if (status === 409 && data && data.shared) {
        openSharedWaveModal(data, req);
        return;
      }
      if (status === 200 && data && data.ok) {
        if (W.deps.showToast) W.deps.showToast(tr('web.waves_wave_saved', [data.source || name]));
        refresh(W.slot);
      } else if (data && data.error && W.deps.showToast) {
        W.deps.showToast(data.error);
      }
    };

    $('wOpClear').onclick = async () => {
      pushUndo();
      const { status, data } = await W.deps.api('POST', '/api/waves/slot', { action: 'assign', slot: W.slot, source: '' });
      if (status === 200 && data && data.ok) refresh(W.slot);
    };

    // Harmonics range toggle (1..24 / 1..64)
    document.querySelectorAll('#waveHarmCard [data-hcount]').forEach((b) => {
      b.onclick = () => {
        W.harmCount = Number(b.dataset.hcount) || 24;
        document.querySelectorAll('#waveHarmCard [data-hcount]').forEach((x) => x.classList.toggle('active', Number(x.dataset.hcount) === W.harmCount));
        drawHarmCanvas();
      };
    });

    $('waveMobHarmToggle').onclick = () => swapMobHarm(!W.mobHarmOpen);
    // v0.99.6: tapping the small view swaps it with the big one.
    $('waveMiniSwap').onclick = () => swapMobHarm(false);
    $('harmMiniSwap').onclick = () => swapMobHarm(true);
    let lastStack = phoneStack();
    const onOrient = () => {
      const st = phoneStack();
      if (st === lastStack) return;
      lastStack = st;
      updateMobHarmUi();
      if (W.active && W.mode === 'draw') requestAnimationFrame(() => { drawWaveCanvas(); drawHarmCanvas(); });
    };
    window.addEventListener('resize', onOrient);
    window.addEventListener('orientationchange', onOrient);

    // PLAY C4 on device
    $('wavePlayBtn').onclick = async () => {
      if (W.auditionSlot === W.slot) {
        await W.deps.api('POST', '/api/waves/slot', { action: 'stop_audition' });
        W.auditionSlot = -1;
        updatePlayBtnUi();
        return;
      }
      const { status, data } = await W.deps.api('POST', '/api/waves/slot', { action: 'audition', slot: W.slot });
      if (status === 200 && data && data.ok) {
        W.auditionSlot = W.slot;
        updatePlayBtnUi();
        setTimeout(() => { if (W.auditionSlot === W.slot) { W.auditionSlot = -1; updatePlayBtnUi(); } }, 2100);
      } else if (data && data.error && W.deps.showToast) {
        W.deps.showToast(data.error);
      }
    };

    // Built-in / Image Row / WAV Import
    $('waveBuiltinApply').onclick = async () => {
      const nm = $('waveBuiltinSel').value;
      if (!nm) return;
      const { status, data } = await W.deps.api('POST', '/api/waves/slot', { action: 'assign', slot: W.slot, source: `builtin:${nm}` });
      if (status === 200 && data && data.ok) refresh(W.slot);
    };
    $('waveImgRowIn').oninput = () => { $('waveImgRowVal').textContent = `R${$('waveImgRowIn').value}`; };
    $('waveImgApply').onclick = async () => {
      const imgSlot = Number($('waveImgSlotSel').value) || 1;
      const row = Math.max(0, Math.min(127, (Number($('waveImgRowIn').value) || 64) - 1));
      const { status, data } = await W.deps.api('POST', '/api/waves/slot', { action: 'assign', slot: W.slot, source: `image:${imgSlot}?row=${row}` });
      if (status === 200 && data && data.ok) refresh(W.slot);
    };
    $('waveImportWavBtn').onclick = () => {
      if (!window.OGPanel || !window.OGPanel.openMaterialPicker) return;
      window.OGPanel.openMaterialPicker({
        kind: 'sample',
        folders: ['Tables', 'Samples', 'Tapes'],
        noBuiltins: true,
        title: `WAVE ${W.slot + 1} · ${tr('web.waves_import_wav')}`,
        onPick: async (rel) => {
          const { status, data } = await W.deps.api('POST', '/api/waves/slot', { action: 'assign', slot: W.slot, source: rel });
          if (status === 200 && data && data.ok) {
            if (W.deps.showToast) W.deps.showToast(tr('web.mat_assigned', [rel]));
            refresh(W.slot);
          }
        },
      });
    };

    // Table / Wave Maker controls
    $('tblPickWavBtn').onclick = () => {
      if (!window.OGPanel || !window.OGPanel.openMaterialPicker) return;
      window.OGPanel.openMaterialPicker({
        kind: 'sample',
        folders: ['Samples', 'Tapes', 'Tables'],
        noBuiltins: true,
        minFrames: 4096,
        title: tr('web.waves_mode_table'),
        onPick: (rel) => {
          W.tbl.path = rel;
          W.tbl.startFrac = 0.0;
          W.tbl.endFrac = 1.0;
          W.tbl.pitchNote = -1;
          $('tblOutName').value = '';
          populateTablePitchSel();
          $('tblPitchSel').value = '-1';
          refreshTablePreview();
        },
      });
    };
    $('tblAudBtn').onclick = () => { if (W.tbl.path && W.deps.toggleAudioPreview) W.deps.toggleAudioPreview(W.tbl.path); };
    $('tblFramesIn').onchange = () => {
      W.tbl.frames = Math.max(1, Math.min(64, Math.round(Number($('tblFramesIn').value) || 16)));
      $('tblFramesIn').value = String(W.tbl.frames);
      document.querySelectorAll('.tbl-fp').forEach((b) => b.classList.toggle('active', Number(b.dataset.f) === W.tbl.frames));
      scheduleTablePreview();
    };
    document.querySelectorAll('.tbl-fp').forEach((b) => {
      b.onclick = () => {
        W.tbl.frames = Number(b.dataset.f);
        $('tblFramesIn').value = String(W.tbl.frames);
        document.querySelectorAll('.tbl-fp').forEach((x) => x.classList.toggle('active', x === b));
        scheduleTablePreview();
      };
    });
    $('tblPitchSel').onchange = () => { W.tbl.pitchNote = Number($('tblPitchSel').value); scheduleTablePreview(); };
    $('tblCyclesSel').onchange = () => { W.tbl.cycles = Number($('tblCyclesSel').value) || 2; scheduleTablePreview(); };
    $('tblAlignBtn').onclick = () => {
      W.tbl.align = !W.tbl.align;
      $('tblAlignBtn').textContent = W.tbl.align ? 'ON' : 'OFF';
      $('tblAlignBtn').classList.toggle('pri', W.tbl.align);
      scheduleTablePreview();
    };
    $('tblSaveBtn').onclick = async () => {
      if (!W.tbl.path) return;
      const { status, data } = await W.deps.api('POST', '/api/waves/table_maker', {
        action: 'save_table',
        path: W.tbl.path,
        startFrac: W.tbl.startFrac,
        endFrac: W.tbl.endFrac,
        frames: W.tbl.frames,
        cycles: W.tbl.cycles,
        align: W.tbl.align,
        pitchNote: W.tbl.pitchNote,
        name: $('tblOutName').value.trim(),
        assignTableSlot: Number($('tblAssignSlot').value),
      });
      if (status === 200 && data && data.ok) {
        if (W.deps.showToast) W.deps.showToast(tr('web.waves_tbl_saved', [data.path, data.frames]));
      } else if (data && data.error && W.deps.showToast) {
        W.deps.showToast(data.error);
      }
    };
    $('tblSaveWaveBtn').onclick = async () => {
      if (!W.tbl.path) return;
      const suggested = (W.tbl.data && W.tbl.data.suggestedWaveName) || `wave_${W.slot + 1}`;
      const { status, data } = await W.deps.api('POST', '/api/waves/table_maker', {
        action: 'save_wave',
        path: W.tbl.path,
        startFrac: W.tbl.startFrac,
        endFrac: W.tbl.endFrac,
        cycles: W.tbl.cycles,
        pitchNote: W.tbl.pitchNote,
        name: suggested,
        assignWaveSlot: W.slot,
      });
      if (status === 200 && data && data.ok) {
        if (W.deps.showToast) W.deps.showToast(tr('web.waves_wave_saved', [data.path]));
        refresh(W.slot);
      } else if (data && data.error && W.deps.showToast) {
        W.deps.showToast(data.error);
      }
    };

    // Sample Edit controls
    $('smpPickWavBtn').onclick = () => {
      if (!window.OGPanel || !window.OGPanel.openMaterialPicker) return;
      window.OGPanel.openMaterialPicker({
        kind: 'sample',
        folders: ['Samples', 'Tapes', 'Tables'],
        noBuiltins: true,
        title: tr('web.waves_mode_sample'),
        onPick: (rel) => inspectSample(rel),
      });
    };
    $('smpAudBtn').onclick = () => { if (W.smp.path && W.deps.toggleAudioPreview) W.deps.toggleAudioPreview(W.smp.path); };
    $('smpSaveBtn').onclick = async () => {
      if (!W.smp.path) return;
      const { status, data } = await W.deps.api('POST', '/api/waves/sample_edit', {
        action: 'process',
        path: W.smp.path,
        kind: W.smp.kind,
        startFrac: W.smp.startFrac,
        endFrac: W.smp.endFrac,
        name: $('smpOutName').value.trim(),
        ...W.smp.params,
      });
      if (status === 200 && data && data.ok) {
        if (W.deps.showToast) W.deps.showToast(tr('web.waves_smp_saved', [data.path]));
        inspectSample(data.path);
      } else if (data && data.error && W.deps.showToast) {
        W.deps.showToast(data.error);
      }
    };

    wireDrawCanvas();
    wireHarmCanvas();
    wireRangeDrag($('tblWaveCanvas'), W.tbl, () => { updateTableRangeLabel(); drawTableCanvases(); }, scheduleTablePreview);
    wireRangeDrag($('smpEditCanvas'), W.smp, () => { updateSmpRangeLabel(); drawSmpCanvas(); }, null);

    window.addEventListener('keydown', (ev) => {
      if (ev.key === 'Escape' && $('waveSharedModal') && !$('waveSharedModal').classList.contains('hidden')) {
        closeSharedWaveModal();
      }
    });
    window.addEventListener('resize', () => {
      if (!W.active) return;
      if (W.mode === 'draw') { drawWaveCanvas(); drawHarmCanvas(); }
      else if (W.mode === 'table') drawTableCanvases();
      else if (W.mode === 'sample') drawSmpCanvas();
    });
    renderSmpKinds();
    if (window.OGTheme) {
      window.OGTheme.onChange(() => {
        if (!W.active) return;
        renderSlotStrip();
        if (W.mode === 'draw') { drawWaveCanvas(); drawHarmCanvas(); }
        else if (W.mode === 'table') drawTableCanvases();
        else if (W.mode === 'sample') drawSmpCanvas();
      });
    }
  }

  window.OGWaves = {
    init,
    refresh,
    applyLabels,
    setTabActive: (on) => {
      W.active = on;
      if (on) {
        applyLabels();
        requestAnimationFrame(() => {
          if (W.mode === 'draw') { drawWaveCanvas(); drawHarmCanvas(); }
          else if (W.mode === 'table') drawTableCanvases();
          else if (W.mode === 'sample') drawSmpCanvas();
        });
      }
    },
    openSlot: (slot) => { switchSubMode('draw'); refresh(slot); },
    setSubMode: (m) => switchSubMode(m),
    loadTableSource: (rel) => { W.tbl.path = rel; W.tbl.startFrac = 0; W.tbl.endFrac = 1; switchSubMode('table'); return refreshTablePreview(); },
    loadSampleSource: (rel) => { switchSubMode('sample'); return inspectSample(rel); },
    onStateEvent: () => { if (W.active && !W.drawing && !W.harmDragging) refresh(W.slot); },
    onAudioPreviewChange: updateAudioBtns,
  };
})();
