// ORIGENESIS Web Editor — Centralized Colour Presets (v0.99.25)
// Single source of truth for CSS theme switching and Canvas 2D palettes across
// PANEL, WAVES, ENV, CURVE, FILES, and PAINT chrome.
(() => {
  'use strict';

  const STORAGE_KEY = 'og_web_theme';
  const VALID = ['glow', 'offwhite', 'cud', 'high_contrast'];

  const PALETTES = {
    glow: {
      id: 'glow',
      isLight: false,
      isHc: false,
      bg: '#07090D',
      surface: '#0C0F15',
      surface2: '#111620',
      vizBg: '#070A10',
      vizBg2: '#0B0F1A',
      line: '#1A1F2A',
      line2: '#283042',
      text: '#E9ECF2',
      text2: '#A6B0C4',
      text3: '#6B7488',
      accent: '#FF4D5E',
      accentLight: '#FF8A94',
      ch: ['#FF4D5E', '#3DDC84', '#5B8CFF'],
      chLight: ['#FF8F9A', '#7DF0B0', '#96B5FF'],
      mod: '#C084FC',
      patch: '#38BDF8',
      perf: '#FFB547',
      fx: '#2DD4BF',
      glitch: '#F05FD0',
      highlight: '#FFFFFF',
      knobBody: '#0E121B',
      knobEdge: '#232B3D',
      knobTrack: '#222938',
      knobPtr: '#E9ECF2',
      glowMult: 1.0,
    },
    offwhite: {
      id: 'offwhite',
      isLight: true,
      isHc: false,
      bg: '#F2EFE9',
      surface: '#FAF8F4',
      surface2: '#E6E1D8',
      vizBg: '#FAF8F4',
      vizBg2: '#F2EFE9',
      line: '#D5CFC4',
      line2: '#B8B0A2',
      text: '#191C24',
      text2: '#424959',
      text3: '#61697A',
      accent: '#CE2233',
      accentLight: '#A81827',
      ch: ['#CE2233', '#0F7B4E', '#1D54D4'],
      chLight: ['#A81827', '#0B633F', '#1644B0'],
      mod: '#7C3AED',
      patch: '#0284C7',
      perf: '#A35400',
      fx: '#0F766E',
      glitch: '#AD2294',
      highlight: '#14171F',
      knobBody: '#FAF8F4',
      knobEdge: '#B8B0A2',
      knobTrack: '#D5CFC4',
      knobPtr: '#191C24',
      glowMult: 0.25,
    },
    cud: {
      id: 'cud',
      isLight: false,
      isHc: false,
      bg: '#090B10',
      surface: '#10141D',
      surface2: '#171D2A',
      vizBg: '#080A10',
      vizBg2: '#0E121C',
      line: '#212838',
      line2: '#2E374C',
      text: '#F0F3F8',
      text2: '#CDD5E3',
      text3: '#939FB5',
      accent: '#FF4B00',
      accentLight: '#FF8852',
      ch: ['#FF4B00', '#38E5A2', '#588CFF'],
      chLight: ['#FF8852', '#7CF0C4', '#94B8FF'],
      mod: '#D69EFF',
      patch: '#56B4E9',
      perf: '#FFE042',
      fx: '#56D4E8',
      glitch: '#EC82D8',
      highlight: '#FFFFFF',
      knobBody: '#111621',
      knobEdge: '#364159',
      knobTrack: '#2E374C',
      knobPtr: '#FFFFFF',
      glowMult: 0.85,
    },
    high_contrast: {
      id: 'high_contrast',
      isLight: false,
      isHc: true,
      bg: '#000000',
      surface: '#000000',
      surface2: '#161A22',
      vizBg: '#000000',
      vizBg2: '#000000',
      line: '#7C869B',
      line2: '#B4BFD4',
      text: '#FFFFFF',
      text2: '#F5F7FC',
      text3: '#E4EAF4',
      accent: '#FF5555',
      accentLight: '#FF9494',
      ch: ['#FF5555', '#38FF8C', '#66A8FF'],
      chLight: ['#FF9494', '#85FFB8', '#9CC8FF'],
      mod: '#E3A8FF',
      patch: '#66D0FF',
      perf: '#FFD43B',
      fx: '#45F5E2',
      glitch: '#FF70EB',
      highlight: '#FFFFFF',
      knobBody: '#000000',
      knobEdge: '#B4BFD4',
      knobTrack: '#5C667A',
      knobPtr: '#FFFFFF',
      glowMult: 0.0,
    },
  };

  function normalize(code) {
    if (!code) return 'glow';
    const s = String(code).trim().toLowerCase();
    if (s === 'hc' || s === 'high-contrast' || s === 'high_contrast') return 'high_contrast';
    if (s === 'offwhite' || s === 'off-white' || s === 'light') return 'offwhite';
    if (s === 'cud') return 'cud';
    return 'glow';
  }

  function hexAlpha(hex, a) {
    const h = String(hex || '#FFFFFF').replace('#', '');
    if (h.length !== 6) return `rgba(255,255,255,${a})`;
    const n = parseInt(h, 16);
    return `rgba(${(n >> 16) & 255},${(n >> 8) & 255},${n & 255},${a})`;
  }

  let pref = 'auto';        // 'auto' (follow device) or one of VALID
  let deviceTheme = 'glow'; // latest theme reported by the device
  let activeId = 'glow';
  const listeners = [];

  function readPref() {
    try {
      const saved = localStorage.getItem(STORAGE_KEY);
      if (saved && VALID.includes(saved)) return saved;
    } catch (_) {}
    return 'auto';
  }

  function applyDom(id) {
    activeId = normalize(id);
    if (activeId === 'glow') {
      document.documentElement.removeAttribute('data-theme');
    } else {
      document.documentElement.setAttribute('data-theme', activeId);
    }
  }

  function notify() {
    const pal = PALETTES[activeId] || PALETTES.glow;
    for (const fn of listeners) {
      try { fn(pal); } catch (_) {}
    }
  }

  function setPreference(nextPref, opts) {
    const p = (nextPref && VALID.includes(nextPref)) ? nextPref : 'auto';
    pref = p;
    try {
      if (p === 'auto') localStorage.removeItem(STORAGE_KEY);
      else localStorage.setItem(STORAGE_KEY, p);
    } catch (_) {}
    const target = (pref === 'auto') ? deviceTheme : pref;
    const changed = target !== activeId;
    applyDom(target);
    if (changed || (opts && opts.force)) notify();
    return activeId;
  }

  function setDeviceTheme(code) {
    deviceTheme = normalize(code);
    if (pref === 'auto') {
      const changed = deviceTheme !== activeId;
      applyDom(deviceTheme);
      if (changed) notify();
    }
    return activeId;
  }

  function palette(code) {
    return PALETTES[code ? normalize(code) : activeId] || PALETTES.glow;
  }

  function onChange(fn) {
    if (typeof fn === 'function') listeners.push(fn);
  }

  // Apply stored browser preference immediately before first paint.
  pref = readPref();
  applyDom(pref === 'auto' ? deviceTheme : pref);

  window.OGTheme = {
    VALID,
    normalize,
    hexAlpha,
    palette,
    current: () => PALETTES[activeId] || PALETTES.glow,
    id: () => activeId,
    preference: () => pref,
    deviceTheme: () => deviceTheme,
    setPreference,
    setDeviceTheme,
    onChange,
  };
})();
