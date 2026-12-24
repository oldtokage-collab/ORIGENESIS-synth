// ORIGENESIS Web Editor: play the device from the PC keyboard, mouse, or touch (v0.99.6 / v0.99.27).
// - Wide screens (>= 1024 px): 3 octaves centered around the device's octave (OCT-1 .. OCT+1).
// - Narrow / mobile screens (< 1024 px): 2 octaves (OCT .. OCT+1), toggleable from the strip.
// - Key labels (A..L, W..P) appear only on the keys mapped to the PC keyboard;
//   note labels appear only on each octave's C key so the board stays clean.
// - Mouse click/drag and multi-touch play any key (direct MIDI note events via POST /api/keys)
//   with glissando when sliding across keys and strict touch scroll-lock.
// - All requests go through the device's UI thread -> lock-free audio event queue.
(() => {
  'use strict';

  const PLAY_KEYS = ['q', 'w', 'e', 'r', 't', 'y', 'u', 'i', 'o', 'p', 'a', 's', 'd', 'f', 'g', 'h', 'j', 'k', 'l'];
  const PITCH_KEYS = ['n', 'm', 'v', 'b'];
  const HOLD_KEYS = ['z', 'x', 'space'];
  const SOFT_KEYS = ['5', '6', '7', '8'];
  const SOFT_OF = { 5: 'arp', 6: 'latch', 7: 'hold', 8: 'glitch' };
  const PIANO_OFFSET = { a: 0, w: 1, s: 2, e: 3, d: 4, f: 5, t: 6, g: 7, y: 8, h: 9, u: 10, j: 11, k: 12, o: 13, l: 14, p: 15 };
  const WHITE_SEMITONES = [0, 2, 4, 5, 7, 9, 11];
  const BLACK_SEMITONES = [[1, 1], [3, 2], [6, 4], [8, 5], [10, 6]];
  const STORE_KEY_PC = 'og.pcKeys.visible';
  const STORE_KEY_MOB = 'og.mobKeys.visible';

  const K = {
    deps: null,
    held: new Set(),          // PC keys down now (lowercase letters / 'space' / '5'..'8')
    pointerNotes: new Map(),  // pointerId -> MIDI note currently pressed by mouse/touch
    directCounts: new Map(),  // MIDI note -> active pointer count
    mobSustain: false,        // mobile SUS toggle state
    queue: [],                // events not sent yet, in order ({k,d} or {n,d})
    inFlight: false,
    pendingAllOff: false,
    pendingPing: false,
    octave: 4,
    transpose: 0,
    map: null,                // { letter: note } from the device (-1: no note)
    perf: { arp: false, latch: false, hold: false, glitch: false, glitchToggle: false },
    sounding: new Set(),      // notes the device holds on now (SSE "keys")
    splitChannels: null,
    visible: true,
    lastNarrow: null,
    boardSig: '',
    beatTimer: null,
  };

  function channelKeyGain(sp, note) {
    if (!sp || note < 0 || note > 127) return 0;
    const lo = sp[2] ?? 0, hi = sp[3] ?? 127, fl = sp[4] ?? 0, fh = sp[5] ?? 0;
    if (lo > hi || note < lo || note > hi) return 0;
    let g = 1;
    if (fl > 0 && lo > 0) {
      const d = note - lo + 1;
      if (d <= fl) g *= Math.sin((d / (fl + 1)) * (Math.PI * 0.5));
    }
    if (fh > 0 && hi < 127) {
      const d = hi - note + 1;
      if (d <= fh) g *= Math.sin((d / (fh + 1)) * (Math.PI * 0.5));
    }
    return g;
  }

  const $ = (id) => document.getElementById(id);
  const tr = (key, args) => (K.deps && K.deps.t ? K.deps.t(key, args) : key);

  function isNarrow() {
    return window.innerWidth < 1024;
  }

  function isPcHardware() {
    return window.matchMedia('(min-width: 1024px) and (hover: hover) and (pointer: fine)').matches;
  }

  function appShown() {
    const shell = $('appShell');
    return Boolean(shell && !shell.classList.contains('hidden'));
  }

  function octavesCount() { return isNarrow() ? 2 : 3; }

  function startOctave() {
    const octs = octavesCount();
    if (octs === 3) return Math.max(0, Math.min(6, K.octave - 1));
    return Math.max(0, Math.min(7, K.octave));
  }

  function isTypingTarget(el) {
    if (!el || el === document.body) return false;
    if (el.isContentEditable) return true;
    const tag = el.tagName;
    if (tag === 'TEXTAREA' || tag === 'SELECT') return true;
    if (tag !== 'INPUT') return false;
    const ty = (el.type || 'text').toLowerCase();
    return !['button', 'checkbox', 'radio', 'range', 'color', 'file', 'submit', 'reset', 'image'].includes(ty);
  }

  function letterOf(code) {
    if (code === 'Space') return 'space';
    const d = /^Digit([5-8])$/.exec(code || '');
    if (d) return d[1];
    const m = /^Key([A-Z])$/.exec(code || '');
    return m ? m[1].toLowerCase() : '';
  }

  function handled(k) {
    return PLAY_KEYS.includes(k) || PITCH_KEYS.includes(k) || HOLD_KEYS.includes(k) || SOFT_KEYS.includes(k);
  }

  function noteOf(k) {
    if (K.map && typeof K.map[k] === 'number') return K.map[k];
    if (!(k in PIANO_OFFSET)) return -1;
    const n = 12 * (K.octave + 1) + PIANO_OFFSET[k] + K.transpose;
    return n >= 0 && n <= 127 ? n : -1;
  }

  function pcKeyLabelMap() {
    const m = new Map();
    for (const k of Object.keys(PIANO_OFFSET)) {
      const n = noteOf(k);
      if (n >= 0 && n <= 127 && !m.has(n)) m.set(n, k);
    }
    return m;
  }

  function hasAnyHeld() {
    return K.held.size > 0 || K.directCounts.size > 0 || K.mobSustain;
  }

  // --- Sending ---------------------------------------------------------------

  async function post(body, keepalive = false) {
    const res = await fetch('/api/keys', {
      method: 'POST',
      credentials: 'same-origin',
      cache: 'no-store',
      keepalive,
      headers: { 'X-OG-Web': '1', 'Content-Type': 'application/json' },
      body: JSON.stringify(body),
    });
    if (!res.ok) return null;
    return res.json().catch(() => null);
  }

  async function flush() {
    if (K.inFlight) return;
    if (K.queue.length === 0 && !K.pendingAllOff && !K.pendingPing) return;
    const body = { events: K.queue.splice(0, 64) };
    if (K.pendingAllOff) body.allOff = true;
    K.pendingAllOff = false;
    K.pendingPing = false;
    K.inFlight = true;
    try {
      const data = await post(body);
      if (data && data.ok) applyReply(data);
    } catch (_) {
      // Lost connection: the device ends held notes itself after 3 s.
    } finally {
      K.inFlight = false;
    }
    if (K.queue.length > 0 || K.pendingAllOff || K.pendingPing) flush();
  }

  function sendKey(k, down) {
    K.queue.push({ k, d: down });
    flush();
  }

  function sendNote(n, down) {
    if (n < 0 || n > 127) return;
    K.queue.push({ n, d: down });
    flush();
  }

  function ping() {
    K.pendingPing = true;
    flush();
  }

  function allOff(viaKeepalive = false) {
    if (!hasAnyHeld() && K.queue.length === 0) return;
    K.held.clear();
    K.pointerNotes.clear();
    K.directCounts.clear();
    K.mobSustain = false;
    K.queue = [];
    renderLit();
    renderPerf();
    if (viaKeepalive) {
      post({ events: [], allOff: true }, true).catch(() => {});
      return;
    }
    K.pendingAllOff = true;
    flush();
  }

  function applyReply(data) {
    if (!data || typeof data !== 'object') return;
    if (typeof data.octave === 'number') K.octave = data.octave;
    if (typeof data.transpose === 'number') K.transpose = data.transpose;
    if (data.map && typeof data.map === 'object') K.map = data.map;
    Object.keys(K.perf).forEach((f) => { if (typeof data[f] === 'boolean') K.perf[f] = data[f]; });
    if (Array.isArray(data.sounding)) K.sounding = new Set(data.sounding);
    buildBoard();
    renderLabels();
    renderLit();
    renderPerf();
  }

  // --- PC Keyboard -----------------------------------------------------------

  function onKeyDown(e) {
    if (!appShown() || !isPcHardware()) return;
    if (e.ctrlKey || e.metaKey || e.altKey || e.shiftKey) return;
    if (e.isComposing || e.keyCode === 229) return;
    if (isTypingTarget(e.target) || isTypingTarget(document.activeElement)) return;
    const k = letterOf(e.code);
    if (!k || !handled(k)) return;
    e.preventDefault();
    if (e.repeat || K.held.has(k)) return;
    pressKey(k);
  }

  function onKeyUp(e) {
    const k = letterOf(e.code);
    if (!k || !K.held.has(k)) return;
    e.preventDefault();
    releaseKey(k);
  }

  function pressKey(k) {
    K.held.add(k);
    renderLit();
    sendKey(k, true);
  }

  function releaseKey(k) {
    if (!K.held.has(k)) return;
    K.held.delete(k);
    renderLit();
    sendKey(k, false);
  }

  // --- Mouse & Multi-Touch + Glissando on the Piano Board --------------------

  function noteAtPoint(x, y) {
    const el = document.elementFromPoint(x, y);
    if (!el) return -1;
    const key = el.closest('#pckBoard [data-note]');
    if (!key) return -1;
    const n = Number(key.dataset.note);
    return Number.isInteger(n) && n >= 0 && n <= 127 ? n : -1;
  }

  function pressPointerNote(pid, n) {
    if (n < 0 || n > 127) return;
    const prev = K.pointerNotes.has(pid) ? K.pointerNotes.get(pid) : -1;
    if (prev === n) return;
    if (prev >= 0) {
      K.pointerNotes.delete(pid);
      const c = (K.directCounts.get(prev) || 1) - 1;
      if (c <= 0) {
        K.directCounts.delete(prev);
        sendNote(prev, false);
      } else {
        K.directCounts.set(prev, c);
      }
    }
    K.pointerNotes.set(pid, n);
    const prevCount = K.directCounts.get(n) || 0;
    K.directCounts.set(n, prevCount + 1);
    if (prevCount === 0) sendNote(n, true);
    renderLit();
  }

  function releasePointer(pid) {
    if (!K.pointerNotes.has(pid)) return;
    const prev = K.pointerNotes.get(pid);
    K.pointerNotes.delete(pid);
    const c = (K.directCounts.get(prev) || 1) - 1;
    if (c <= 0) {
      K.directCounts.delete(prev);
      sendNote(prev, false);
    } else {
      K.directCounts.set(prev, c);
    }
    renderLit();
  }

  function wireBoardPointers() {
    const board = $('pckBoard');
    if (!board) return;
    board.addEventListener('pointerdown', (e) => {
      if (!appShown()) return;
      if (e.pointerType === 'mouse' && e.button !== 0) return;
      e.preventDefault();
      try { board.setPointerCapture(e.pointerId); } catch (_) {}
      pressPointerNote(e.pointerId, noteAtPoint(e.clientX, e.clientY));
    });
    board.addEventListener('pointermove', (e) => {
      if (!K.pointerNotes.has(e.pointerId)) return;
      e.preventDefault();
      const n = noteAtPoint(e.clientX, e.clientY);
      if (n >= 0) pressPointerNote(e.pointerId, n);
      else releasePointer(e.pointerId);
    });
    const onUp = (e) => { releasePointer(e.pointerId); };
    board.addEventListener('pointerup', onUp);
    board.addEventListener('pointercancel', onUp);
    board.addEventListener('lostpointercapture', onUp);
    // Belt-and-suspenders for iOS Safari / WebKit: prevent scrolling or bounce while touching keys.
    board.addEventListener('touchstart', (e) => { e.preventDefault(); }, { passive: false });
    board.addEventListener('touchmove', (e) => { e.preventDefault(); }, { passive: false });
  }

  // --- Side / Mobile Control Buttons & Soft Keys -----------------------------

  function wireControls() {
    // PC soft keys (ARP / LATCH / HOLD / GLITCH)
    document.querySelectorAll('#pckPerf [data-k]').forEach((btn) => {
      const k = btn.dataset.k;
      const momentary = () => k === '8' && !K.perf.glitchToggle;
      btn.addEventListener('pointerdown', (e) => {
        if (!momentary() || (e.pointerType === 'mouse' && e.button !== 0)) return;
        e.preventDefault();
        try { btn.setPointerCapture(e.pointerId); } catch (_) {}
        if (!K.held.has(k)) pressKey(k);
      });
      const up = () => { if (momentary()) releaseKey(k); };
      btn.addEventListener('pointerup', up);
      btn.addEventListener('pointercancel', up);
      btn.addEventListener('lostpointercapture', up);
      btn.addEventListener('click', () => {
        if (momentary() || K.held.has(k)) return;
        sendKey(k, true);
        sendKey(k, false);
      });
    });

    // PC left mini buttons (N/M octave, V/B transpose, Z/X bend, SPACE sustain)
    document.querySelectorAll('.pck-side .pck-mini[data-k]').forEach((btn) => {
      const k = btn.dataset.k;
      const isHold = HOLD_KEYS.includes(k);
      if (isHold) {
        btn.addEventListener('pointerdown', (e) => {
          if (e.pointerType === 'mouse' && e.button !== 0) return;
          e.preventDefault();
          try { btn.setPointerCapture(e.pointerId); } catch (_) {}
          if (!K.held.has(k)) pressKey(k);
        });
        const up = () => releaseKey(k);
        btn.addEventListener('pointerup', up);
        btn.addEventListener('pointercancel', up);
        btn.addEventListener('lostpointercapture', up);
      } else {
        btn.addEventListener('click', () => {
          sendKey(k, true);
          sendKey(k, false);
        });
      }
    });

    // Mobile bar buttons (OCT -/+, TR -/+, SUS toggle, ARP, HOLD)
    ['mobOctDn', 'mobOctUp', 'mobTrDn', 'mobTrUp', 'mobArpBtn', 'mobHoldBtn'].forEach((id) => {
      const btn = $(id);
      if (!btn) return;
      const k = btn.dataset.k;
      btn.addEventListener('click', () => {
        sendKey(k, true);
        sendKey(k, false);
      });
    });
    const mobSus = $('mobSusBtn');
    if (mobSus) {
      mobSus.addEventListener('click', () => {
        K.mobSustain = !K.mobSustain;
        sendKey('space', K.mobSustain);
        renderPerf();
      });
    }
  }

  function renderPerf() {
    document.querySelectorAll('#pckPerf [data-k]').forEach((btn) => {
      const on = Boolean(K.perf[SOFT_OF[btn.dataset.k]]);
      btn.classList.toggle('act', on);
      btn.setAttribute('aria-pressed', on ? 'true' : 'false');
    });
    const mobArp = $('mobArpBtn');
    if (mobArp) {
      mobArp.classList.toggle('act', Boolean(K.perf.arp));
      mobArp.setAttribute('aria-pressed', K.perf.arp ? 'true' : 'false');
    }
    const mobHold = $('mobHoldBtn');
    if (mobHold) {
      mobHold.classList.toggle('act', Boolean(K.perf.hold));
      mobHold.setAttribute('aria-pressed', K.perf.hold ? 'true' : 'false');
    }
    const mobSus = $('mobSusBtn');
    if (mobSus) {
      const on = K.mobSustain || K.held.has('space');
      mobSus.classList.toggle('act', on);
      mobSus.setAttribute('aria-pressed', on ? 'true' : 'false');
    }
  }

  // --- The Piano Board (3 octaves on PC, 2 octaves on narrow screens) --------

  function buildBoard() {
    const board = $('pckBoard');
    if (!board) return;
    const octs = octavesCount();
    const sOct = startOctave();
    const keyMap = pcKeyLabelMap();
    const mapSig = Array.from(keyMap.entries()).map(([n, k]) => `${n}:${k}`).join(',');
    const sig = `${octs}|${sOct}|${K.octave}|${K.transpose}|${mapSig}`;
    if (sig === K.boardSig && board.childElementCount > 0) return;
    K.boardSig = sig;
    board.innerHTML = '';

    const whiteCount = octs * 7;
    const blackW = (100 / whiteCount) * 0.64;
    const pcLo = 12 * (K.octave + 1) + K.transpose;
    const pcHi = pcLo + 15;

    for (let o = 0; o < octs; ++o) {
      const octNum = sOct + o;
      for (let wi = 0; wi < 7; ++wi) {
        const semi = WHITE_SEMITONES[wi];
        const midi = 12 * (octNum + 1) + semi + K.transpose;
        const w = document.createElement('div');
        const kLetter = keyMap.get(midi) || '';
        const inRange = midi >= 0 && midi <= 127;
        w.className = 'pck-white' + (inRange && midi >= pcLo && midi <= pcHi ? ' is-pc-range' : '');
        if (inRange) w.dataset.note = String(midi);
        if (kLetter) w.dataset.k = kLetter;
        const cLabel = (semi === 0 && K.transpose === 0 && inRange) ? ('C' + octNum) : '';
        w.innerHTML =
          '<div class="pck-split"><i></i><i></i><i></i></div>' +
          (cLabel ? `<span class="pck-note">${cLabel}</span>` : '') +
          (kLetter ? `<span class="pck-cap">${kLetter.toUpperCase()}</span>` : '');
        board.appendChild(w);
      }
    }

    for (let o = 0; o < octs; ++o) {
      const octNum = sOct + o;
      for (const [semi, afterW] of BLACK_SEMITONES) {
        const midi = 12 * (octNum + 1) + semi + K.transpose;
        const b = document.createElement('div');
        const kLetter = keyMap.get(midi) || '';
        const inRange = midi >= 0 && midi <= 127;
        b.className = 'pck-black';
        if (inRange) b.dataset.note = String(midi);
        if (kLetter) b.dataset.k = kLetter;
        const boundary = o * 7 + afterW;
        b.style.width = blackW.toFixed(3) + '%';
        b.style.left = ((boundary * 100) / whiteCount - blackW / 2).toFixed(3) + '%';
        b.innerHTML =
          '<div class="pck-split"><i></i><i></i><i></i></div>' +
          (kLetter ? `<span class="pck-cap">${kLetter.toUpperCase()}</span>` : '');
        board.appendChild(b);
      }
    }
    renderSplitStripes();
  }

  function renderSplitStripes() {
    const chs = K.splitChannels;
    const anySplit = Array.isArray(chs) && chs.some((c) => c && c.enabled && c.split && (c.split[2] > 0 || c.split[3] < 127));
    document.querySelectorAll('#pckBoard [data-note]').forEach((el) => {
      const box = el.querySelector('.pck-split');
      if (!box) return;
      box.classList.toggle('show', Boolean(anySplit));
      if (!anySplit) return;
      const n = Number(el.dataset.note);
      const bars = box.children;
      for (let i = 0; i < 3 && i < bars.length; ++i) {
        const c = chs[i];
        const g = (c && c.enabled && c.split) ? channelKeyGain(c.split, n) : 0;
        bars[i].style.opacity = g > 0 ? String(Math.max(0.18, g).toFixed(2)) : '0';
      }
    });
  }

  function renderLabels() {
    const octTxt = `OCT ${K.octave}`;
    const trTxt = `TR ${K.transpose > 0 ? '+' : ''}${K.transpose}`;
    const oct = $('pckOctVal'); if (oct) oct.textContent = octTxt;
    const moct = $('mobOctVal'); if (moct) moct.textContent = octTxt;
    const trv = $('pckTrVal'); if (trv) trv.textContent = trTxt;
    const mtrv = $('mobTrVal'); if (mtrv) mtrv.textContent = trTxt;
    renderSplitStripes();
  }

  function renderLit() {
    const heldByPc = new Set();
    for (const k of K.held) {
      if (PLAY_KEYS.includes(k)) {
        const n = noteOf(k);
        if (n >= 0) heldByPc.add(n);
      }
    }
    document.querySelectorAll('#pckBoard [data-note]').forEach((el) => {
      const n = Number(el.dataset.note);
      const on = heldByPc.has(n) || K.directCounts.has(n);
      el.classList.toggle('on', on);
      el.classList.toggle('sus', !on && K.sounding.has(n));
    });
    document.querySelectorAll('.pck-side [data-k], #pckPerf [data-k]').forEach((el) => {
      el.classList.toggle('on', K.held.has(el.dataset.k));
    });
    renderPerf();
  }

  function applyLabels() {
    const set = (id, key) => { const el = $(id); if (el) el.textContent = tr(key); };
    set('pckOctLbl', 'web.keys_octave');
    set('pckTrLbl', 'web.keys_transpose');
    set('pckLatency', 'web.keys_latency');
    set('pckBendLbl', 'web.keys_bend');
    set('pckSusLbl', 'web.keys_sustain');
    set('pckLegendOn', 'web.keys_legend_pressed');
    set('pckLegendSus', 'web.keys_legend_sounding');
    const hide = $('pckHideBtn');
    if (hide) hide.title = tr('web.keys_hide');
    const mhide = $('mobHideBtn');
    if (mhide) mhide.title = tr('web.keys_hide');
    const btn = $('pcKeysBtn');
    if (btn) {
      btn.title = tr(K.visible ? 'web.keys_hide' : 'web.keys_show');
      const lbl = btn.querySelector('span');
      if (lbl) lbl.textContent = tr('web.keys_btn');
    }
    const pbtn = $('phoneKeysBtn');
    if (pbtn) pbtn.title = tr(K.visible ? 'web.keys_hide' : 'web.keys_show');
  }

  function readStoredVisible(narrow) {
    try {
      const raw = localStorage.getItem(narrow ? STORE_KEY_MOB : STORE_KEY_PC);
      if (raw === '0') return false;
      if (raw === '1') return true;
    } catch (_) {}
    // Default: open on PC, closed on mobile so editing space stays uncluttered until tapped.
    return !narrow;
  }

  function setVisible(on, persist = true) {
    K.visible = Boolean(on);
    if (persist) {
      try { localStorage.setItem(isNarrow() ? STORE_KEY_MOB : STORE_KEY_PC, K.visible ? '1' : '0'); } catch (_) {}
    }
    const box = $('pcKeys');
    if (box) box.classList.toggle('hidden', !K.visible);
    ['pcKeysBtn', 'phoneKeysBtn'].forEach((id) => {
      const btn = $(id);
      if (!btn) return;
      btn.classList.toggle('on', K.visible);
      btn.setAttribute('aria-pressed', K.visible ? 'true' : 'false');
    });
    applyLabels();
    window.dispatchEvent(new Event('resize'));
    if (K.visible && appShown()) ping();
  }

  function onResize() {
    const narrow = isNarrow();
    if (K.lastNarrow !== null && narrow !== K.lastNarrow) {
      K.lastNarrow = narrow;
      buildBoard();
      setVisible(readStoredVisible(narrow), false);
    } else {
      buildBoard();
    }
  }

  function init(deps) {
    K.deps = deps;
    K.lastNarrow = isNarrow();
    K.visible = readStoredVisible(K.lastNarrow);
    buildBoard();
    wireBoardPointers();
    wireControls();
    renderLabels();
    renderPerf();
    const btn = $('pcKeysBtn');
    if (btn) btn.onclick = () => setVisible(!K.visible);
    const pbtn = $('phoneKeysBtn');
    if (pbtn) pbtn.onclick = () => setVisible(!K.visible);
    const hide = $('pckHideBtn');
    if (hide) hide.onclick = () => setVisible(false);
    const mhide = $('mobHideBtn');
    if (mhide) mhide.onclick = () => setVisible(false);
    setVisible(K.visible, false);

    window.addEventListener('resize', onResize);
    window.addEventListener('keydown', onKeyDown);
    window.addEventListener('keyup', onKeyUp);
    window.addEventListener('blur', () => allOff());
    document.addEventListener('visibilitychange', () => {
      if (document.visibilityState !== 'visible') allOff();
      else if (appShown() && K.visible) ping();
    });
    window.addEventListener('pagehide', () => allOff(true));
    window.addEventListener('focus', () => { if (appShown() && K.visible) ping(); });
    K.beatTimer = setInterval(() => { if (hasAnyHeld()) ping(); }, 1000);
  }

  window.OGKeys = {
    init,
    applyLabels,
    onKeysEvent: applyReply,
    setSplitInfo: (channels) => { K.splitChannels = channels; renderSplitStripes(); },
    onShown: () => { if (appShown()) ping(); },
    allOff,
    _state: K,
  };
})();
