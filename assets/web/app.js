// ORIGENESIS Web Editor frontend (v0.99.0 — Vanilla JS, offline-first, 4 languages)
(() => {
  'use strict';

  const FALLBACK_STRINGS = {
    'web.pin_prompt': 'Enter the 6-digit PIN shown on the device (SET > INFO > WEB)',
    'web.connect': 'Connect',
    'web.lan_hint': 'Same Wi-Fi only · This browser is remembered for 30 days (or until you sign it out on the device)',
    'web.connected': 'Connected',
    'web.reconnecting': 'Reconnecting…',
    'web.search_placeholder': 'Search by name, tag, or author…',
    'web.sort_name': 'Sort: Name',
    'web.sort_newest': 'Sort: Newest',
    'web.sort_category': 'Sort: Category',
    'web.load': 'Load on Device',
    'web.audition': 'Audition C4',
    'web.audition_loading': 'Preparing…',
    'web.audition_playing': 'Auditioning…',
    'web.audition_failed': 'Audition failed ({0})',
    'web.save_meta': 'Save Metadata',
    'web.duplicate': 'Duplicate',
    'web.download_json': 'Download JSON',
    'web.delete': 'Delete (Trash)',
    'web.factory_readonly': 'Factory patch cannot be edited or deleted. Use Duplicate or Save As.',
    'web.save_title': 'Save Current Patch',
    'web.overwrite': 'Overwrite',
    'web.save_as': 'Save As New',
    'web.cancel': 'Cancel',
    'web.confirm': 'Confirm',
    'web.save': 'Save',
    'web.unsaved_title': 'Unsaved Changes',
    'web.device_updated': 'The device was updated (v{0}). Reload this page.',
    'web.reload': 'Reload',
    'web.unsaved_load': 'The current patch has unsaved edits (*). Load another patch anyway?',
    'web.unsaved_new': 'The current patch has unsaved edits (*). Create a new INIT patch anyway?',
    'web.delete_title': 'Delete Patch',
    'web.delete_body': 'Move "{0}" to Trash/Patches/?\n(Materials are kept.)',
    'web.delete_body_playing': 'Move "{0}" to Trash/Patches/?\n(Currently playing sound stays active as unsaved *.)',
    'web.replace_title': 'Overwrite Existing File?',
    'web.replace_body': '{0} already exists. Overwrite it?',
    'web.pin_invalid': 'Invalid PIN. Check SET > INFO > WEB on the device.',
    'web.pin_locked': 'Too many failed attempts. Try again in {0} s.',
    'web.saved_ok': 'Saved "{0}"',
    'web.meta_ok': 'Updated metadata for "{0}"',
    'web.dup_ok': 'Duplicated as "{0}"',
    'web.del_ok': 'Moved "{0}" to Trash',
    'web.new_ok': 'Loaded new INIT patch',
    'web.rand_ok': 'Random patch: {0}',
    'web.rand_undo_ok': 'Restored: {0}',
    'web.rand_undo_empty': 'No previous random patch',
    'web.unsaved_rand': 'Current patch has unsaved edits. Generate a random patch anyway?',
    'web.unsaved_undo': 'Current patch has unsaved edits, they will be lost. Restore the previous patch?',
    'web.list_stale': 'The list had changed on the device; nothing was done. Please choose again.',
    'web.save_stale': 'The device has moved on to another patch. Close this and press SAVE again.',
    'web.still_saving': 'Still saving…',
    'web.save_unknown': 'The connection was lost. Check on the device whether it was saved.',
    'save.saving': 'Saving…',
    'save.busy': 'Still saving: try again when it is done',
    'web.rand_btn': 'RAND',
    'web.rand_undo_tip': 'Step back, also to the patch before RAND ({0} in history)',
    'web.panel_rand_short': 'RAND',
    'web.panel_rand_same': 'Same Mode',
    'web.panel_rand_any': 'Any Mode',
    'web.panel_step_preset': 'PRESET',
    'web.panel_step_tie': 'TIE',
    'web.panel_step_prob': 'PROB %',
    'web.step_own_title': 'Replace your pattern?',
    'web.step_own_body': 'This slot holds a pattern of your own. It will be replaced and cannot be brought back.',
    'web.step_own_ok': 'Replace',
    'web.loaded_ok': 'Loaded "{0}"',
    'web.factory_no_over': 'Factory patches cannot be overwritten (Save As only).',
    'web.unsaved_no_over': 'Unsaved patch — choose Save As New.',
    'web.all': 'ALL',
    'web.favorites': '★ FAVORITES',
    'web.mode_all': 'MODE: ALL',
    'web.poly_all': 'POLY / MONO',
    'web.mat_all': 'MATERIAL: ALL',
    'web.mat_yes': 'MATERIAL: YES',
    'web.mat_no': 'MATERIAL: NONE',
    'web.sensor_all': 'IMU / CAM: ALL',
    'web.tag_all': '#TAG: ALL',
    'web.empty_list': 'No patches match the current filter.',
    'web.files_free': 'Device free space: {0}',
    'web.files_limit': 'Max {0} / file',
    'web.files_readonly_badge': 'Download only',
    'web.files_drop_title': 'Drag & drop files into {0}/, or choose files to upload',
    'web.files_drop_sub_wav': 'WAV only (streamed via .part → atomic rename, max 64 MB)',
    'web.files_drop_sub_tapes': 'WAV (max 64 MB) or Tape Set JSON (max 1 MB) · Optional subfolder for tape packs',
    'web.files_drop_sub_img': 'PNG / JPEG / BMP (max 16 MB, streamed via .part)',
    'web.files_drop_sub_card': 'Patch card PNG / JPEG (max 16 MB) · Uploaded cards are saved and imported like device IMPORT',
    'web.files_pick_btn': '+ Choose Files',
    'web.files_pick_phone_wav': '+ Upload WAV',
    'web.files_pick_phone_tapes': '+ Upload WAV',
    'web.files_pick_phone_img': '+ Upload Image (PNG / JPG / BMP)',
    'web.files_pick_phone_card': '+ Upload Patch Card (PNG / JPG)',
    'web.files_sub_all': 'All folders',
    'web.files_sub_root': '(Top level)',
    'web.files_sub_dest': 'Upload to:',
    'web.files_sub_new_ph': 'New folder (optional)',
    'web.files_search_ph': 'Filter files or referencing patch…',
    'web.files_sort_size': 'Sort: Size',
    'web.files_sort_length': 'Sort: Length',
    'web.files_readonly_note': 'Download-only folder (upload, rename, and delete are disabled).',
    'web.files_trash_note': 'Deleted user patches are kept here. Restore them to PATCHES or delete permanently.',
    'web.files_col_name': 'FILE NAME',
    'web.files_col_len': 'LENGTH',
    'web.files_col_fmt': 'FORMAT',
    'web.files_col_size': 'SIZE',
    'web.files_col_used': 'USED BY',
    'web.files_unused': 'Unused',
    'web.files_used_n': '{0} patch(es)',
    'web.files_empty': 'No files in this folder.',
    'web.files_load_more': 'Load more ({0} remaining)',
    'web.files_inspector': 'FILE INSPECTOR',
    'web.files_download': 'Download',
    'web.files_preview_play': 'Play in Browser',
    'web.files_preview_stop': 'Stop',
    'web.files_import_card': 'Import to Device',
    'web.files_restore': 'Restore to PATCHES',
    'web.files_rename': 'Rename',
    'web.files_delete': 'Delete',
    'web.files_delete_perm': 'Delete Permanently',
    'web.files_save_short': 'Save',
    'web.files_play_short': 'Play',
    'web.files_rename_short': 'Name',
    'web.files_delete_short': 'Delete',
    'web.files_restore_short': 'Restore',
    'web.files_import_short': 'Import',
    'web.files_factory_note': 'Factory file cannot be renamed, overwritten, or deleted.',
    'web.files_used_header': 'USED BY ({0}):',
    'web.files_rename_note': 'Renaming automatically updates referencing user patches (same as device SMP > FILES).',
    'web.files_rename_title': 'Rename File',
    'web.files_rename_prompt': 'New file name:',
    'web.files_del_title': 'Delete File',
    'web.files_del_body': 'Delete "{0}"?\nThis cannot be undone.',
    'web.theme_auto': 'As device',
    'web.theme_label': 'Colour theme',
    'web.files_del_used_warn': 'Warning: used by {0}.\nDelete "{1}" anyway?',
    'web.files_uploading': 'Uploading {0} ({1}%)…',
    'web.files_upload_ok': 'Uploaded "{0}"',
    'web.files_upload_imported': 'Imported patch card "{0}"',
    'web.files_upload_exists': '"{0}" already exists. Overwrite it?',
    'web.files_upload_fail': 'Upload failed: {0}',
    'web.files_card_unsaved': 'Patch card saved to Cards/, but current patch has unsaved edits (*). Import it now?',
    'web.files_card_newer': 'This card requires a newer version of ORIGENESIS.',
    'web.files_restore_ok': 'Restored "{0}" to PATCHES',
    'web.files_rename_ok': 'Renamed to "{0}" ({1} patch(es) updated)',
    'web.files_delete_ok': 'Deleted "{0}"',
    'web.files_detail_len': 'Length',
    'web.files_detail_fmt': 'Format',
    'web.files_detail_size': 'Size',
    'web.files_detail_mtime': 'Modified',
    'web.files_detail_tapes': '{0} tapes',
    'web.panel_ch_enable': 'Enable Channel {0}',
    'web.panel_ch_disable': 'Disable Channel {0}',
    'web.panel_expand_all': 'Show all parameters',
    'web.panel_click_expand': 'Click to expand & edit all parameters',
    'web.panel_click_short': 'click to expand',
    'web.panel_click_input': 'Click to type a value',
    'web.panel_slot_swap': 'Swap SLOT 1 & SLOT 2',
    'web.panel_matrix_empty': 'No active matrix routes in this patch.',
    'web.panel_matrix_note': 'Edit SOURCE / DEST / VIA / CC directly · Drag bars for amount · Double-tap to reset to 0',
    'web.panel_device_setting': 'Device',
    'web.panel_device_setting_long': 'Device setting (saved automatically, does not mark patch *)',
    'web.panel_fx_bypass': 'Toggle Bypass',
    'web.panel_live_hint': 'Changes sound immediately on device (unsaved * until SAVE)',
    'web.panel_knob_help': 'Drag ↑↓ · Shift / FINE for precision · Double-tap to reset',
    'web.panel_env_on_tab': 'Edit the points, SUSTAIN and LOOP on ENV: click the picture to open it.',
  };

  const FILE_FOLDERS = [
    { id: 'Samples', label: 'SAMPLES', readOnly: false },
    { id: 'Tapes', label: 'TAPES', readOnly: false },
    { id: 'Tables', label: 'TABLES', readOnly: false },
    { id: 'Images', label: 'IMAGES', readOnly: false },
    { id: 'Cards', label: 'CARDS', readOnly: false },
    { id: 'Trash', label: 'TRASH', readOnly: false },
    { id: 'Screenshots', label: 'SCREENSHOTS', readOnly: true },
    { id: 'Backup', label: 'BACKUP', readOnly: true },
  ];

  const state = {
    lang: 'en',
    dict: {},
    hello: null,
    live: null,
    patches: [],
    categories: [],
    modeOrder: [], // the mode names in the order they are shown (from the server)
    selectedIdx: -1,
    activeTab: 'panel',
    catFilter: 'ALL',
    search: '',
    sort: 'name',
    fMode: '',
    fPoly: '',
    fMat: '',
    fSensor: '',
    fTag: '',
    editTags: [],
    saveOverwrite: false,
    sse: null,
    toastTimer: null,
    confirmCb: null,
    auditionState: 'idle',
    auditionIndex: -1,
    auditionErrorSeq: -1,
    auditionTimer: null,
    files: {
      folder: 'Samples',
      counts: {},
      items: [],
      total: 0,
      filtered: 0,
      offset: 0,
      limit: 100,
      subfolders: [],
      freeBytes: 0,
      maxBytes: 64 * 1024 * 1024,
      reserveBytes: 32 * 1024 * 1024,
      readOnly: false,
      uploadAllowed: true,
      sub: '',
      dir: '',          // v0.99.8: the folder shown in Samples / Tapes / Tables ('' the top)
      folders: [],
      nav: false,
      canNest: false,
      navDirs: {},
      renameMode: 'file',
      q: '',
      sort: 'name',
      selectedRel: '',
      peaksCache: new Map(),
      playingRel: '',
      uploading: false,
      searchTimer: null,
      loadedOnce: false,
      renameTarget: null,
      loadingMore: false,
      reqSeq: 0,
    },
  };

  const $ = (id) => document.getElementById(id);

  function t(key, args = []) {
    let s = state.dict[key] || FALLBACK_STRINGS[key] || key;
    args.forEach((a, i) => { s = s.replaceAll(`{${i}}`, String(a)); });
    return s;
  }

  function utf8Bytes(str) {
    return new TextEncoder().encode(str || '').length;
  }

  function showToast(msg) {
    const el = $('toast');
    el.textContent = msg;
    el.classList.remove('hidden');
    clearTimeout(state.toastTimer);
    state.toastTimer = setTimeout(() => el.classList.add('hidden'), 2600);
  }

  function hideToast() {
    clearTimeout(state.toastTimer);
    $('toast').classList.add('hidden');
  }

  // --- Saving (v0.99.29, S1) ------------------------------------------------
  // The device answers a save when the file is safely on its disk. That can
  // take seconds: the page says "saving", then "still saving", never "failed",
  // and never sends the save again on its own: every save has a name
  // (X-OG-Save), and when the connection is lost GET /api/save?id= tells what
  // became of it.

  const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
  let saveSeq = 0;
  const savePage = Array.from(crypto.getRandomValues(new Uint8Array(6)), (b) => b.toString(16).padStart(2, '0')).join('');

  // What a request saves: '' nothing; 'user' something the user asked for (refused
  // while another file is being saved); 'auto' what PAINT and WAVES write by
  // themselves after a stroke (waits for its turn).
  function saveKind(method, url, body) {
    if (method === 'DELETE') return url.startsWith('/api/files') || url.startsWith('/api/patches/') ? 'user' : '';
    if (method !== 'POST') return '';
    if (url === '/api/paint/commit') return 'auto';
    if (url === '/api/waves/slot') return body && body.commit ? 'auto' : '';
    if (url === '/api/waves/table_maker') return body && String(body.action).startsWith('save_') ? 'user' : '';
    if (url === '/api/waves/sample_edit') return body && body.action === 'process' ? 'user' : '';
    if (url === '/api/paint/preset') return body && body.action === 'save' ? 'user' : '';
    if (url === '/api/patches/save' || url === '/api/files/rename' || url === '/api/files/move') return 'user';
    return /^\/api\/patches\/\d+\/(duplicate|meta)$/.test(url) ? 'user' : '';
  }

  // "Saving ...": while this page saves, or the device does.
  let savingSince = 0;
  let savingTimer = null;
  function renderSaving() {
    clearTimeout(savingTimer);
    const el = $('savingNote');
    if (!el) return;
    if (!state.saves && !(state.live && state.live.saving)) {
      savingSince = 0;
      el.classList.add('hidden');
      return;
    }
    const now = performance.now();
    if (!savingSince) savingSince = now;
    const ms = now - savingSince;
    if (ms >= 300) {
      el.textContent = t(ms >= 3000 ? 'web.still_saving' : 'save.saving');
      el.classList.remove('hidden');
    }
    if (ms < 3000) savingTimer = setTimeout(renderSaving, (ms < 300 ? 300 : 3000) - ms + 5);
  }

  // The device could not write something: a sentence of this page, with the
  // reason when the device knows it (its own words are in its log), and what
  // an earlier save said ("saved") goes.
  const NOT_WRITTEN = {
    save: 'save.failed', copy: 'patch.dup_failed', delete: 'patch.delete_failed', rename: 'smp.rename_failed',
    move: 'web.move_failed', restore: 'web.restore_failed', mkdir: 'web.mkdir_failed',
  };
  const NOT_WRITTEN_WHY = { full: 'save.why_full', denied: 'save.why_denied', storage: 'save.why_storage' };
  function notWritten(what, reason = '') {
    const why = NOT_WRITTEN_WHY[reason];
    return t(NOT_WRITTEN[what] || 'save.failed', [why ? t(why) : '']);
  }
  function plainFailure(r) {
    if (r.data && r.data.saveFailed) {
      r.data.error = notWritten(r.data.what, r.data.reason);
      hideToast();
    }
    return r;
  }

  // The connection went while the device was saving: its answer to that save,
  // or null (it never came there, or the device cannot be reached).
  async function askSave(id) {
    for (let k = 0; k < 90; k++) {
      await sleep(k < 5 ? 600 : 2000);
      try {
        const res = await fetch(`/api/save?id=${id}`, { credentials: 'same-origin', cache: 'no-store' });
        if (res.status === 401) { showLogin(); return null; }
        if (res.status === 404) {  // not known there: it may still be on its way (a full Wi-Fi, a busy device)
          if (k < 5) continue;
          return null;
        }
        if (res.status !== 200) continue;
        const d = await res.json();
        if (!d.saving) return { status: d.status, data: d.result || {} };
      } catch (_) {}
    }
    return null;
  }

  async function api(method, url, body, retries = 1) {
    const kind = saveKind(method, url, body);
    if (!kind) return apiOnce(method, url, body, retries, '');
    state.saves = (state.saves || 0) + 1;
    renderSaving();
    try {
      for (let k = 0; ; k++) {
        const id = `${savePage}-${++saveSeq}`;
        let r = await apiOnce(method, url, body, 0, id, kind);
        if (r.status === 0) {
          r = (await askSave(id)) || { status: 0, data: { ok: false, error: t('web.save_unknown') } };
          if (r.status === 0) hideToast();
        }
        if (kind === 'auto' && r.status === 409 && r.data.saving && k < 300) {
          await sleep(300);
          continue;
        }
        return plainFailure(r);
      }
    } finally {
      state.saves--;
      renderSaving();
    }
  }

  async function apiOnce(method, url, body, retries, saveId, kind = '') {
    const opts = {
      method,
      credentials: 'same-origin',
      headers: { 'X-OG-Web': '1' },
    };
    if (saveId) opts.headers['X-OG-Save'] = saveId;
    if (body !== undefined) {
      opts.headers['Content-Type'] = 'application/json';
      opts.body = JSON.stringify(body);
    }
    try {
      const res = await fetch(url, opts);
      // v0.99.29 (R3): only what changes nothing is asked for again.
      if (res.status === 503 && retries > 0 && method === 'GET') {
        await new Promise((r) => setTimeout(r, 150));
        return apiOnce(method, url, body, retries - 1, saveId, kind);
      }
      const data = await res.json().catch(() => ({ ok: false, error: res.statusText }));
      if (res.status === 401 && url !== '/api/auth/login') {
        showLogin();
      }
      if (res.status === 409 && data.stale) {  // v0.99.29 (R4): the page's patch list was old
        data.error = t(url === '/api/patches/save' ? 'web.save_stale' : 'web.list_stale');
        showToast(data.error);
        refreshPatches();
      }
      if (res.status === 409 && data.saving) {  // v0.99.29 (S1): not done; the file being saved comes first
        data.error = t('save.busy');
        if (kind !== 'auto') showToast(data.error);
      }
      return plainFailure({ status: res.status, data });
    } catch (_) {
      return { status: 0, data: { ok: false, error: 'network error' } };
    }
  }

  // Use OS built-in CJK fonts across Windows, macOS, iOS, and Android (no 4-8 MB
  // CJK font transfer over Wi-Fi; Latin logo/mono TTFs are still served locally).
  function applyOsCjkFont(langCode) {
    const stacks = {
      'ja': "'Hiragino Sans', 'Hiragino Kaku Gothic ProN', 'Yu Gothic UI', 'Yu Gothic', 'Meiryo', 'Noto Sans CJK JP', 'Noto Sans JP', sans-serif",
      'zh-Hans': "'PingFang SC', 'Hiragino Sans GB', 'Microsoft YaHei UI', 'Microsoft YaHei', 'Noto Sans CJK SC', 'Noto Sans SC', sans-serif",
      'zh-Hant': "'PingFang TC', 'Hiragino Sans CNS', 'Microsoft JhengHei UI', 'Microsoft JhengHei', 'Noto Sans CJK TC', 'Noto Sans TC', sans-serif",
      'en': "'Hiragino Sans', 'Yu Gothic UI', 'PingFang SC', 'Microsoft YaHei UI', 'Noto Sans CJK JP', 'Noto Sans CJK SC', sans-serif",
    };
    document.documentElement.lang = langCode;
    document.documentElement.style.setProperty('--font-cjk', stacks[langCode] || stacks.en);
  }

  function attachThumbRetry(img, baseUrl, onFinalFail) {
    let tries = 0;
    const delays = [300, 800];
    img.dataset.thumbUrl = baseUrl;
    img.onerror = () => {
      if (img.dataset.thumbUrl !== baseUrl) return;
      if (tries < delays.length) {
        const wait = delays[tries++];
        setTimeout(() => {
          if (img.dataset.thumbUrl !== baseUrl) return;
          img.src = `${baseUrl}&r=${tries}`;
        }, wait);
      } else {
        img.onerror = null;
        if (onFinalFail) onFinalFail();
      }
    };
    img.src = baseUrl;
  }

  function renderAuditionButton() {
    const btn = $('auditionBtn');
    if (!btn) return;
    btn.disabled = false;
    const activeForSelected = state.auditionState !== 'idle' && state.auditionIndex === state.selectedIdx;
    if (activeForSelected && state.auditionState === 'loading') {
      btn.classList.add('audition-busy');
      btn.textContent = '… ' + t('web.audition_loading');
    } else if (activeForSelected && state.auditionState === 'playing') {
      btn.classList.add('audition-busy');
      btn.textContent = '♪ ' + t('web.audition_playing');
    } else {
      btn.classList.remove('audition-busy');
      btn.textContent = '♪ ' + t('web.audition');
    }
  }

  function setAuditionUi(mode, idx = state.auditionIndex) {
    state.auditionState = mode;
    state.auditionIndex = (mode === 'idle') ? -1 : idx;
    clearTimeout(state.auditionTimer);
    state.auditionTimer = null;
    if (mode === 'loading' || mode === 'playing') {
      // Safety fallback in case SSE notification is lost (~10 s).
      state.auditionTimer = setTimeout(() => {
        setAuditionUi('idle', -1);
      }, 10000);
    }
    renderAuditionButton();
    updatePlayingHighlight();
  }

  async function loadLanguage(code) {
    const allowed = ['en', 'ja', 'zh-Hans', 'zh-Hant'];
    const lang = allowed.includes(code) ? code : 'en';
    state.lang = lang;
    localStorage.setItem('og_web_lang', lang);
    $('langSel').value = lang;
    $('loginLangSel').value = lang;
    applyOsCjkFont(lang);
    try {
      const res = await fetch(`/lang/${lang}.json?v=${encodeURIComponent(PAGE_ASSETS)}`, { cache: 'no-cache' });
      if (res.ok) {
        const j = await res.json();
        state.dict = (j && j.strings) ? j.strings : {};
      }
    } catch (_) {
      state.dict = {};
    }
    applyStaticLabels();
    renderAll();
    if (window.OGPanel && window.OGPanel.render) window.OGPanel.render();
    if (window.OGWaves && window.OGWaves.applyLabels) window.OGWaves.applyLabels();
    if (window.OGEnv && window.OGEnv.applyLabels) window.OGEnv.applyLabels();
    if (window.OGPaint && window.OGPaint.applyLabels) window.OGPaint.applyLabels();
    if (window.OGKeys && window.OGKeys.applyLabels) window.OGKeys.applyLabels();
    if (window.OGCurve && window.OGCurve.applyLabels) window.OGCurve.applyLabels();
  }

  function detectInitialLang(deviceLang) {
    const saved = localStorage.getItem('og_web_lang');
    if (saved) return saved;
    const nav = (navigator.language || '').toLowerCase();
    if (nav.startsWith('ja')) return 'ja';
    if (nav.startsWith('zh-tw') || nav.startsWith('zh-hk') || nav.startsWith('zh-hant')) return 'zh-Hant';
    if (nav.startsWith('zh')) return 'zh-Hans';
    if (deviceLang && ['en', 'ja', 'zh-Hans', 'zh-Hant'].includes(deviceLang)) return deviceLang;
    return 'en';
  }

  function applyStaticLabels() {
    $('loginPrompt').textContent = t('web.pin_prompt');
    $('loginBtn').textContent = t('web.connect');
    $('loginHint').textContent = t('web.lan_hint');
    ['themeSel', 'loginThemeSel'].forEach((id) => {
      const el = $(id);
      if (el) {
        el.setAttribute('aria-label', t('web.theme_label'));
        el.title = t('web.theme_label');
        if (el.options[0]) el.options[0].text = t('web.theme_auto');
      }
    });
    $('searchInput').placeholder = t('web.search_placeholder');
    $('sortSel').options[0].text = t('web.sort_name');
    $('sortSel').options[1].text = t('web.sort_newest');
    $('sortSel').options[2].text = t('web.sort_category');
    $('loadBtn').textContent = '▶ ' + t('web.load');
    renderAuditionButton();
    $('saveMetaBtn').textContent = t('web.save_meta');
    $('dupBtn').textContent = t('web.duplicate');
    $('dlBtn').textContent = '⬇ ' + t('web.download_json');
    $('delBtn').textContent = t('web.delete');
    $('factoryLockNote').textContent = t('web.factory_readonly');
    $('saveModalTitle').textContent = t('web.save_title');
    $('saveModeOver').textContent = t('web.overwrite');
    $('saveModeAs').textContent = t('web.save_as');
    $('saveLblFav').textContent = t('web.save_fav');
    $('saveCancelBtn').textContent = t('web.cancel');
    $('saveConfirmBtn').textContent = t('web.save');
    $('unsavedTitle').textContent = t('web.unsaved_title');
    $('unsavedBody').textContent = t('web.unsaved_body_switch');
    $('unsavedSaveBtn').textContent = t('web.unsaved_save_switch');
    $('unsavedDiscardBtn').textContent = t('web.unsaved_discard_switch');
    $('unsavedCancelBtn').textContent = t('web.unsaved_stay');
    $('pbTitle').textContent = t('web.pb_title');
    $('pbSearchIn').placeholder = t('web.search_placeholder');
    $('confirmCancelBtn').textContent = t('web.cancel');
    // FILES static labels
    $('filePickBtn').textContent = t('web.files_pick_btn');
    $('uploadSubLbl').textContent = t('web.files_sub_dest');
    $('uploadSubNew').placeholder = t('web.files_sub_new_ph');
    $('fileSearchInput').placeholder = t('web.files_search_ph');
    $('fileSortSel').options[0].text = t('web.sort_name');
    $('fileSortSel').options[1].text = t('web.sort_newest');
    $('fileSortSel').options[2].text = t('web.files_sort_size');
    $('fileSortSel').options[3].text = t('web.files_sort_length');
    $('colName').textContent = t('web.files_col_name');
    $('colLen').textContent = t('web.files_col_len');
    $('colFmt').textContent = t('web.files_col_fmt');
    $('colSize').textContent = t('web.files_col_size');
    $('colUsed').textContent = t('web.files_col_used');
    $('fileInspKicker').textContent = t('web.files_inspector');
    $('renameModalTitle').textContent = t('web.files_rename_title');
    $('renamePromptLbl').textContent = t('web.files_rename_prompt');
    $('renameCancelBtn').textContent = t('web.cancel');
    $('renameOkBtn').textContent = t('web.files_rename');
    $('moveModalTitle').textContent = t('web.files_move_title');  // v0.99.8
    $('moveCancelBtn').textContent = t('web.cancel');
    $('moveOkBtn').textContent = t('web.files_move_here');
    $('missingTitle').textContent = t('web.missing_title');
    $('missingDoneBtn').textContent = t('web.missing_done');
    renderMissingChip();
    if (state.activeTab === 'files') renderFilesView();
    else if (state.activeTab === 'panel' && window.OGPanel) window.OGPanel.render();
  }

  // --- Login & Auth ---------------------------------------------------------

  function showLogin() {
    disconnectSse();
    if (window.OGPanel && window.OGPanel.setTabActive) window.OGPanel.setTabActive(false);
    if (window.OGEnv && window.OGEnv.setTabActive) window.OGEnv.setTabActive(false);
    if (window.OGPaint && window.OGPaint.setTabActive) window.OGPaint.setTabActive(false);
    if (window.OGKeys && window.OGKeys.allOff) window.OGKeys.allOff();
    $('appShell').classList.add('hidden');
    $('loginView').classList.remove('hidden');
    const digits = document.querySelectorAll('.pin-digit');
    digits.forEach((d) => { d.value = ''; });
    if (digits[0]) digits[0].focus();
  }

  function showApp() {
    $('loginView').classList.add('hidden');
    $('appShell').classList.remove('hidden');
    switchTab(state.activeTab || 'panel');
    connectSse();
    refreshPatches();
    if (window.OGPanel) window.OGPanel.refresh();
    if (window.OGKeys && window.OGKeys.onShown) window.OGKeys.onShown();
  }

  function readPin() {
    return Array.from(document.querySelectorAll('.pin-digit')).map((i) => i.value.trim()).join('');
  }

  async function submitPin() {
    const pin = readPin();
    const errEl = $('loginError');
    if (pin.length !== 6) {
      errEl.textContent = t('web.pin_invalid');
      errEl.classList.remove('hidden');
      return;
    }
    errEl.classList.add('hidden');
    $('loginBtn').disabled = true;
    try {
      const { status, data } = await api('POST', '/api/auth/login', { pin });
      if (status === 200 && data.ok) {
        showApp();
      } else if (status === 429) {
        errEl.textContent = t('web.pin_locked', [data.retryAfter || 60]);
        errEl.classList.remove('hidden');
      } else {
        errEl.textContent = t('web.pin_invalid');
        errEl.classList.remove('hidden');
        document.querySelectorAll('.pin-digit').forEach((d) => { d.value = ''; });
        document.querySelector('.pin-digit').focus();
      }
    } finally {
      $('loginBtn').disabled = false;
    }
  }

  // --- SSE Real-time Sync ---------------------------------------------------

  function setConnIndicator(ok) {
    const el = $('connStatus');
    el.textContent = '● ' + (ok ? t('web.connected') : t('web.reconnecting'));
    el.className = 'conn-dot ' + (ok ? 'ok' : 'lost');
  }

  function disconnectSse() {
    if (state.sse) {
      state.sse.close();
      state.sse = null;
    }
  }

  // v0.99.8.1: the stamp this page was served with (index.html's meta) against
  // the device's own: when they differ the device was updated while the page
  // was open (or the page came back from the browser's memory). The page is
  // reloaded at once when nothing is being edited in it, else a notice asks.
  const PAGE_ASSETS = (document.querySelector('meta[name="og-assets"]') || {}).content || '';
  let updateChecking = false;
  function pageBusy() {
    if (document.querySelector('.modal-bg:not(.hidden)')) return true;
    const a = document.activeElement;
    if (a && (a.tagName === 'INPUT' || a.tagName === 'TEXTAREA' || a.tagName === 'SELECT' || a.isContentEditable)) return true;
    // Editors that write after a short pause: never reloaded under the hand.
    return ['paint', 'waves', 'env', 'curve'].includes(state.activeTab);
  }
  function showDeviceUpdated(version) {
    $('updateText').textContent = t('web.device_updated', [version || '']);
    $('updateReloadBtn').textContent = t('web.reload');
    $('updateBanner').classList.remove('hidden');
  }
  async function checkDeviceUpdated() {
    if (!PAGE_ASSETS || PAGE_ASSETS.indexOf('__OG') === 0 || updateChecking) return;
    updateChecking = true;
    try {
      const res = await fetch('/api/hello', { credentials: 'same-origin', cache: 'no-store' });
      const j = await res.json();
      if (!j || !j.assets || j.assets === PAGE_ASSETS) return;
      // Reloaded once for this stamp already and still old: only the notice (no loop).
      let tried = '';
      try { tried = sessionStorage.getItem('og_reloaded_for') || ''; } catch (_) {}
      if (tried !== j.assets && !pageBusy()) {
        try { sessionStorage.setItem('og_reloaded_for', j.assets); } catch (_) {}
        location.reload();
        return;
      }
      showDeviceUpdated(j.version);
    } catch (_) {
      // not reachable now: the next connection asks again
    } finally {
      updateChecking = false;
    }
  }

  function connectSse() {
    disconnectSse();
    const es = new EventSource('/api/events');
    state.sse = es;
    es.onopen = () => {
      setConnIndicator(true);
      checkDeviceUpdated();  // v0.99.8.1: (re)connected to a device that may be newer
      // (Re)connected: the keyboard strip asks for the device's playing state now.
      if (window.OGKeys && window.OGKeys.onShown) window.OGKeys.onShown();
    };
    es.onerror = () => {
      setConnIndicator(false);
      if (state.live) state.live.saving = false;  // not known now; the next state tells
      renderSaving();
    };
    es.addEventListener('state', (ev) => {
      try {
        state.live = JSON.parse(ev.data);
        setConnIndicator(true);
        renderSaving();
        if (typeof state.live.theme === 'string' && window.OGTheme) {
          window.OGTheme.setDeviceTheme(state.live.theme);
        }
        if (typeof state.live.auditionErrorSeq === 'number') {
          if (state.auditionErrorSeq < 0) {
            state.auditionErrorSeq = state.live.auditionErrorSeq;
          } else if (state.live.auditionErrorSeq > state.auditionErrorSeq) {
            state.auditionErrorSeq = state.live.auditionErrorSeq;
            setAuditionUi('idle', -1);
            if (state.live.auditionError) {
              showToast(t('web.audition_failed', [state.live.auditionError]));
            }
          }
        }
        if (typeof state.live.auditionState === 'string') {
          const nextMode = state.live.auditionState;
          const nextIdx = (typeof state.live.auditionIndex === 'number') ? state.live.auditionIndex : -1;
          if (nextMode !== state.auditionState || nextIdx !== state.auditionIndex) {
            setAuditionUi(nextMode, nextIdx);
          }
        }
        renderTopBar();
        if (!$('missingModal').classList.contains('hidden') && state.live.missing !== state.lastMissing) loadMissing(false);  // v0.99.8
        state.lastMissing = state.live.missing;
        updatePlayingHighlight();
        if (window.OGPanel && typeof state.live.stepPos === 'number') {
          window.OGPanel.onStepPos(state.live.stepPos);
        }
      } catch (_) {}
    });
    es.addEventListener('panel', () => {
      if (window.OGPanel) window.OGPanel.onPanelEvent();
      if (window.OGWaves && window.OGWaves.onStateEvent) window.OGWaves.onStateEvent();
      if (window.OGEnv && window.OGEnv.onStateEvent) window.OGEnv.onStateEvent();
      if (window.OGPaint && window.OGPaint.onStateEvent) window.OGPaint.onStateEvent();
    });
    es.addEventListener('keys', (ev) => {
      try {
        const d = JSON.parse(ev.data);
        if (window.OGKeys && window.OGKeys.onKeysEvent) window.OGKeys.onKeysEvent(d);
        if (window.OGPanel && window.OGPanel.onKeysEvent) window.OGPanel.onKeysEvent(d);
      } catch (_) {}
    });
    es.addEventListener('paint', (ev) => {
      try {
        if (window.OGPaint && window.OGPaint.onPaintEvent) window.OGPaint.onPaintEvent(JSON.parse(ev.data));
      } catch (_) {}
    });
    es.addEventListener('param', (ev) => {
      try {
        const d = JSON.parse(ev.data);
        if (window.OGPanel) window.OGPanel.onParamEvent(d);
        if (window.OGEnv && window.OGEnv.onParamEvent) window.OGEnv.onParamEvent(d);
      } catch (_) {}
    });
    es.addEventListener('viz', (ev) => {
      try {
        if (window.OGPanel && window.OGPanel.onVizEvent) window.OGPanel.onVizEvent(JSON.parse(ev.data));
      } catch (_) {}
    });
    es.addEventListener('live', (ev) => {
      try {
        const d = JSON.parse(ev.data);
        if (window.OGPanel && window.OGPanel.onLiveEvent) window.OGPanel.onLiveEvent(d);
        if (window.OGEnv && window.OGEnv.onLiveEvent) window.OGEnv.onLiveEvent(d);
        if (window.OGPaint && window.OGPaint.onLiveEvent) window.OGPaint.onLiveEvent(d);
      } catch (_) {}
    });
    es.addEventListener('library', () => {
      refreshPatches();
    });
    es.addEventListener('files', () => {
      if (state.activeTab === 'files' && !state.files.uploading) {
        refreshFiles(false, false);
      }
    });
  }

  // v0.99.29 (R4): the patch chosen stays chosen by its file, not by its number.
  async function refreshPatches(selectFile = '') {
    const { status, data } = await api('GET', '/api/patches');
    if (status !== 200 || !data.ok) return;
    const was = state.patches.find((x) => x.index === state.selectedIdx);
    const keep = selectFile || (was && was.file) || '';
    state.patches = data.patches || [];
    state.categories = data.categories || [];
    state.modeOrder = data.modeOrder || [];
    if (keep) {
      const now = state.patches.find((x) => x.file === keep);
      state.selectedIdx = now ? now.index : -1;
    }
    if (state.selectedIdx < 0 || state.selectedIdx >= state.patches.length) {
      state.selectedIdx = (data.currentIndex >= 0 && data.currentIndex < state.patches.length)
        ? data.currentIndex : (state.patches.length > 0 ? 0 : -1);
    }
    populateFilterDropdowns();
    renderAll();
    if (pbState.open) renderPatchBrowser();
  }

  // --- Rendering ------------------------------------------------------------

  function renderTopBar() {
    const lv = state.live;
    if (!lv) return;
    const name = lv.patchName || 'INIT';
    $('curPatchText').textContent = name;
    $('phonePatchText').textContent = name;
    $('curPatchStar').classList.toggle('hidden', !lv.edited);
    $('phonePatchStar').classList.toggle('hidden', !lv.edited);
    $('statTempo').textContent = `♩${Number(lv.tempo || 120).toFixed(1)}`;
    const ptb = $('phoneTempoBtn');
    if (ptb) ptb.textContent = `♩${Math.round(Number(lv.tempo || 120))}`;
    $('statVoices').textContent = `VOICE ${lv.voices || 0}/${lv.maxVoices || 16}`;
    const cpuTxt = (lv.cpuPercent >= 0) ? `CPU ${lv.cpuPercent}%` : 'CPU --%';
    $('statCpu').textContent = cpuTxt;
    $('phoneCpu').textContent = cpuTxt;
    const peak = Math.max(lv.peakL || 0, lv.peakR || 0);
    const pct = Math.min(100, Math.max(0, Math.round(peak * 100)));
    $('meterFill').style.width = `${pct}%`;
    const histN = Number(lv.randomHistory || 0);
    const undoTip = histN > 0 ? t('web.rand_undo_tip', [String(histN)]) : t('web.rand_undo_empty');
    ['undoRandTopBtn', 'phoneUndoRandBtn'].forEach((id) => {
      const b = $(id);
      if (b) { b.disabled = histN <= 0; b.title = undoTip; }
    });
    renderMissingChip();  // v0.99.8
  }

  function updatePlayingHighlight() {
    const cur = state.live ? state.live.patchIndex : -1;
    const audIdx = state.auditionState !== 'idle' ? state.auditionIndex : -1;
    document.querySelectorAll('.prow').forEach((row) => {
      const idx = Number(row.dataset.idx);
      row.classList.toggle('playing', idx === cur);
      row.classList.toggle('audition-busy', idx === audIdx);
    });
    updatePatchBrowserAuditionUi();
  }

  function updateSelectedHighlight() {
    document.querySelectorAll('.prow').forEach((row) => {
      const idx = Number(row.dataset.idx);
      row.classList.toggle('sel', idx === state.selectedIdx);
    });
  }

  function filteredPatches() {
    const q = state.search.trim().toLowerCase();
    let list = state.patches.filter((p) => {
      if (state.catFilter === 'FAV' && !p.favorite) return false;
      if (state.catFilter !== 'ALL' && state.catFilter !== 'FAV' && p.category !== state.catFilter) return false;
      if (state.fMode && !p.modes.some((m, i) => p.enabled[i] && m === state.fMode)) return false;
      if (state.fPoly === 'MONO' && p.voices > 1) return false;
      if (state.fPoly === 'POLY' && p.voices <= 1) return false;
      if (state.fMat === 'YES' && !p.material) return false;
      if (state.fMat === 'NO' && p.material) return false;
      if (state.fSensor === 'IMU' && !p.imu) return false;
      if (state.fSensor === 'CAM' && !p.camera) return false;
      if (state.fTag && !(p.tags || []).includes(state.fTag)) return false;
      if (q) {
        const hay = `${p.name} ${(p.tags || []).join(' ')} ${p.author || ''} ${p.category || ''}`.toLowerCase();
        if (!hay.includes(q)) return false;
      }
      return true;
    });
    if (state.sort === 'newest') {
      list.sort((a, b) => (b.mtime - a.mtime) || a.name.localeCompare(b.name));
    } else if (state.sort === 'category') {
      list.sort((a, b) => (a.category || 'ZZZ').localeCompare(b.category || 'ZZZ') || a.name.localeCompare(b.name));
    } else {
      list.sort((a, b) => a.name.localeCompare(b.name));
    }
    return list;
  }

  function populateFilterDropdowns() {
    const modes = new Set();
    const tags = new Set();
    state.patches.forEach((p) => {
      p.modes.forEach((m, i) => { if (p.enabled[i]) modes.add(m); });
      (p.tags || []).forEach((tg) => tags.add(tg));
    });

    const fill = (el, firstLabel, items, cur) => {
      el.innerHTML = '';
      const o0 = document.createElement('option');
      o0.value = '';
      o0.textContent = firstLabel;
      el.appendChild(o0);
      items.forEach(([val, lbl]) => {
        const o = document.createElement('option');
        o.value = val;
        o.textContent = lbl;
        el.appendChild(o);
      });
      el.value = cur;
      el.classList.toggle('on', Boolean(cur));
    };

    fill($('filterMode'), t('web.mode_all'), state.modeOrder.filter((m) => modes.has(m)).map((m) => [m, m]), state.fMode);
    fill($('filterPoly'), t('web.poly_all'), [['POLY', 'POLY'], ['MONO', 'MONO']], state.fPoly);
    fill($('filterMat'), t('web.mat_all'), [['YES', t('web.mat_yes')], ['NO', t('web.mat_no')]], state.fMat);
    fill($('filterSensor'), t('web.sensor_all'), [['IMU', 'IMU'], ['CAM', 'CAMERA']], state.fSensor);
    fill($('filterTag'), t('web.tag_all'), Array.from(tags).sort().map((tg) => [tg, '#' + tg]), state.fTag);

    const anyFilter = Boolean(state.fMode || state.fPoly || state.fMat || state.fSensor || state.fTag);
    $('clearFiltersBtn').classList.toggle('hidden', !anyFilter);

    // Populate category dropdowns in inspector and save modal
    [$('editCategory'), $('saveCatSel')].forEach((sel) => {
      const prev = sel.value;
      sel.innerHTML = '<option value="">—</option>';
      state.categories.forEach((c) => {
        const o = document.createElement('option');
        o.value = c;
        o.textContent = c;
        sel.appendChild(o);
      });
      sel.value = prev;
    });
  }

  function renderCategories() {
    const counts = { ALL: state.patches.length, FAV: 0 };
    state.categories.forEach((c) => { counts[c] = 0; });
    state.patches.forEach((p) => {
      if (p.favorite) counts.FAV++;
      if (p.category && counts[p.category] !== undefined) counts[p.category]++;
    });

    const items = [
      ['ALL', t('web.all'), counts.ALL, false],
      ['FAV', t('web.favorites'), counts.FAV, true],
      ...state.categories.map((c) => [c, c, counts[c] || 0, false]),
    ];

    const rail = $('catRail');
    rail.innerHTML = '<div class="cat-kicker">CATEGORIES</div>';
    const mpills = $('catPillsMobile');
    mpills.innerHTML = '';

    items.forEach(([key, label, cnt, isFav]) => {
      const b = document.createElement('button');
      b.type = 'button';
      b.className = 'cat-pill' + (state.catFilter === key ? ' active' : '') + (isFav ? ' fav-cat' : '');
      b.innerHTML = `<span></span><span>${cnt}</span>`;
      b.firstChild.textContent = label;
      b.onclick = () => { state.catFilter = key; renderAll(); };
      rail.appendChild(b);

      const mb = document.createElement('button');
      mb.type = 'button';
      mb.className = 'mpill' + (state.catFilter === key ? ' active' : '') + (isFav ? ' fav-cat' : '');
      mb.textContent = isFav ? `★ ${cnt}` : (key === 'ALL' ? `${label} ${cnt}` : label);
      mb.onclick = () => { state.catFilter = key; renderAll(); };
      mpills.appendChild(mb);
    });
  }

  function renderPatchList() {
    const list = filteredPatches();
    $('countBadge').textContent = `${list.length} / ${state.patches.length}`;
    const wrap = $('patchList');
    wrap.innerHTML = '';

    if (list.length === 0) {
      const empty = document.createElement('div');
      empty.style.cssText = 'padding:32px;text-align:center;color:var(--text3);font-size:13px';
      empty.textContent = t('web.empty_list');
      wrap.appendChild(empty);
      return;
    }

    const curIdx = state.live ? state.live.patchIndex : -1;
    list.forEach((p) => {
      const row = document.createElement('div');
      row.className = 'prow' + (p.index === state.selectedIdx ? ' sel' : '') + (p.index === curIdx ? ' playing' : '');
      row.dataset.idx = String(p.index);

      const activeModes = p.modes.filter((_, i) => p.enabled[i]).join(' + ') || 'OFF';
      const subParts = [];
      if (p.category) subParts.push(p.category);
      subParts.push(p.voices > 1 ? `POLY ${p.voices}` : 'MONO');
      if (p.material) subParts.push('MAT');
      if (p.imu) subParts.push('IMU');
      if (p.camera) subParts.push('CAM');
      (p.tags || []).forEach((tg) => subParts.push('#' + tg));

      const thumb = document.createElement('div');
      thumb.className = 'pthumb';
      if (p.hasThumb) {
        const img = document.createElement('img');
        img.loading = 'lazy';
        img.alt = '';
        attachThumbRetry(img, `/api/patches/${p.index}/thumb.png?v=${p.mtime}`, () => img.remove());
        thumb.appendChild(img);
      }

      const main = document.createElement('div');
      main.style.minWidth = '0';
      const top = document.createElement('div');
      top.className = 'pmeta-top';
      const nm = document.createElement('span');
      nm.className = 'pname';
      nm.textContent = (p.index === curIdx ? '● ' : '') + p.name;
      top.appendChild(nm);
      const badge = document.createElement('span');
      badge.className = 'badge ' + (p.factory ? 'fac' : 'usr');
      badge.textContent = p.factory ? 'FACTORY 🔒' : 'USER';
      top.appendChild(badge);
      main.appendChild(top);
      const sub = document.createElement('div');
      sub.className = 'psub';
      sub.textContent = subParts.join(' · ');
      main.appendChild(sub);

      const mcol = document.createElement('div');
      mcol.className = 'pmodes';
      mcol.textContent = activeModes;

      const dots = document.createElement('div');
      dots.className = 'pdots';
      ['a', 'b', 'c'].forEach((cls, i) => {
        const d = document.createElement('span');
        d.className = 'dot' + (p.enabled[i] ? (' ' + cls) : '');
        dots.appendChild(d);
      });

      const fav = document.createElement('button');
      fav.type = 'button';
      fav.className = 'pfav' + (p.favorite ? ' on' : '');
      fav.textContent = p.favorite ? '★' : '☆';
      fav.onclick = async (ev) => {
        ev.stopPropagation();
        await api('POST', `/api/patches/${p.index}/favorite`, { favorite: !p.favorite, file: p.file });
        refreshPatches();
      };

      row.append(thumb, main, mcol, dots, fav);
      row.onclick = () => {
        state.selectedIdx = p.index;
        updateSelectedHighlight();
        renderInspector(true);
      };
      wrap.appendChild(row);
    });
  }

  // --- v0.99.6: tag suggestions ----------------------------------------------
  // The tags the device's patches use now, the most used first: [tag, count].
  function knownTags() {
    const count = new Map();
    (state.patches || []).forEach((p) => (p.tags || []).forEach((tg) => count.set(tg, (count.get(tg) || 0) + 1)));
    return Array.from(count.entries()).sort((a, b) => b[1] - a[1] || a[0].localeCompare(b[0]));
  }

  // What is being typed: `head` the text before the last word, `part` the
  // last word (without '#'), `have` the tags already given.
  // mode 'list': tags split by commas / spaces (SAVE); 'search': #tag words in
  // the patch search; 'single': one new tag (the patch inspector).
  // v0.99.6 review: the chips show only once a tag is being typed: in the
  // search, a word that starts with "#"; in a tag field, a first letter.
  function tagSuggestParts(mode, value) {
    if (mode === 'single') {
      const part = value.trim().toLowerCase().replace(/^#/, '');
      return { head: '', part, have: state.editTags, full: state.editTags.length >= 8, ready: part.length > 0 };
    }
    const m = /^([\s\S]*?)([^\s,]*)$/.exec(value);
    const head = m ? m[1] : '';
    const raw = m ? m[2] : '';
    const part = raw.toLowerCase().replace(/^#/, '');
    if (mode === 'list') {
      const have = head.split(/[,\s]+/).map((x) => x.toLowerCase().replace(/^#/, '')).filter(Boolean);
      return { head, part, have, full: have.length >= 8, ready: part.length > 0 };
    }
    const have = head.split(/\s+/).filter((w) => w.startsWith('#')).map((w) => w.slice(1).toLowerCase());
    return { head, part, have, full: false, ready: raw.startsWith('#') };
  }

  function renderTagSuggest(inp, box, mode, onPick) {
    if (document.activeElement !== inp || inp.disabled) {
      box.classList.add('hidden');
      return;
    }
    const { head, part, have, full, ready } = tagSuggestParts(mode, inp.value);
    const all = full || !ready ? [] : knownTags().filter(([tg]) => !have.includes(tg));
    const starts = all.filter(([tg]) => tg.startsWith(part));
    const inside = part ? all.filter(([tg]) => !tg.startsWith(part) && tg.includes(part)) : [];
    const list = starts.concat(inside).slice(0, 12);
    box.innerHTML = '';
    list.forEach(([tg, n]) => {
      const b = document.createElement('button');
      b.type = 'button';
      b.className = 'tag-sugg-chip';
      const at = part ? tg.indexOf(part) : -1;
      b.append('#');
      if (at >= 0) {
        b.append(tg.slice(0, at));
        const em = document.createElement('b');
        em.textContent = tg.slice(at, at + part.length);
        b.append(em, tg.slice(at + part.length));
      } else {
        b.append(tg);
      }
      const cnt = document.createElement('span');
      cnt.className = 'n';
      cnt.textContent = String(n);
      b.append(cnt);
      // Keep the focus (and the phone's keyboard) in the field.
      b.addEventListener('pointerdown', (e) => e.preventDefault());
      b.addEventListener('mousedown', (e) => e.preventDefault());
      b.onclick = () => {
        if (mode === 'single') {
          onPick(tg);
        } else {
          inp.value = mode === 'list' ? `${head}${tg}, ` : `${head}#${tg} `;
          onPick();
        }
        inp.focus();
        renderTagSuggest(inp, box, mode, onPick);
      };
      box.appendChild(b);
    });
    box.classList.toggle('hidden', list.length === 0);
  }

  function attachTagSuggest(inp, box, mode, onPick) {
    if (!inp || !box) return;
    const show = () => renderTagSuggest(inp, box, mode, onPick);
    inp.addEventListener('focus', show);
    inp.addEventListener('input', show);
    inp.addEventListener('blur', () => {
      setTimeout(() => { if (document.activeElement !== inp) box.classList.add('hidden'); }, 180);
    });
  }

  function renderEditTags(disabled) {
    const wrap = $('editTagsWrap');
    wrap.innerHTML = '';
    state.editTags.forEach((tg, i) => {
      const sp = document.createElement('span');
      sp.className = 'tag-chip';
      sp.textContent = '#' + tg + ' ';
      if (!disabled) {
        const rm = document.createElement('button');
        rm.type = 'button';
        rm.textContent = '×';
        rm.onclick = () => {
          state.editTags.splice(i, 1);
          renderEditTags(false);
        };
        sp.appendChild(rm);
      }
      wrap.appendChild(sp);
    });
  }

  function updateByteCount(inputEl, counterEl) {
    const b = utf8Bytes(inputEl.value);
    counterEl.textContent = `${b} / 31 B`;
    counterEl.classList.toggle('over', b > 31);
  }

  function renderInspector(openOnMobile = false) {
    const p = state.patches.find((x) => x.index === state.selectedIdx);
    const insp = $('patchInspector');
    if (!p) {
      insp.classList.add('hidden-mobile');
      return;
    }
    if (openOnMobile && window.innerWidth < 1024) {
      insp.classList.remove('hidden-mobile');
    }

    const favBtn = $('inspFavBtn');
    favBtn.textContent = p.favorite ? '★' : '☆';
    favBtn.classList.toggle('on', p.favorite);

    const img = $('inspThumbImg');
    const fb = $('inspThumbFallback');
    if (p.hasThumb) {
      img.classList.remove('hidden');
      fb.classList.add('hidden');
      attachThumbRetry(img, `/api/patches/${p.index}/thumb.png?v=${p.mtime}`, () => {
        img.classList.add('hidden');
        fb.classList.remove('hidden');
      });
    } else {
      img.onerror = null;
      img.classList.add('hidden');
      fb.classList.remove('hidden');
    }
    $('inspFileBadge').textContent = (p.appVersion ? `v${p.appVersion} · ` : '') + p.file;

    $('editName').value = p.name;
    $('editCategory').value = p.category || '';
    $('editAuthor').value = p.author || '';
    state.editTags = [...(p.tags || [])];
    updateByteCount($('editName'), $('nameBytes'));

    const locked = Boolean(p.factory);
    $('editName').disabled = locked;
    $('editCategory').disabled = locked;
    $('editAuthor').disabled = locked;
    $('newTagInput').disabled = locked;
    $('addTagBtn').disabled = locked;
    $('saveMetaBtn').disabled = locked;
    $('delBtn').disabled = locked;
    $('factoryLockNote').classList.toggle('hidden', !locked);
    renderEditTags(locked);

    const chStr = ['A', 'B', 'C']
      .filter((_, i) => p.enabled[i])
      .map((ch, _, __) => {
        const ci = ch === 'A' ? 0 : ch === 'B' ? 1 : 2;
        return `${ch}:${p.modes[ci]}`;
      }).join(' + ') || 'OFF';
    const extras = [];
    if (p.material) extras.push('MATERIAL');
    if (p.imu) extras.push('IMU');
    if (p.camera) extras.push('CAMERA');
    $('inspFacts').textContent = `${chStr} · ${p.voices > 1 ? 'POLY ' + p.voices : 'MONO'}` +
      (extras.length ? ` · ${extras.join(' · ')}` : '');
    renderAuditionButton();
  }

  function switchTab(tab) {
    if (state.activeTab === 'files' && tab !== 'files') stopAudioPreview();
    state.activeTab = tab;
    document.querySelectorAll('.nav-btn[data-tab], .pnav-btn').forEach((b) => {
      b.classList.toggle('active', b.dataset.tab === tab);
    });
    const isPanel = tab === 'panel';
    const isWaves = tab === 'waves';
    const isEnv = tab === 'env';
    const isPaint = tab === 'paint';
    const isPatches = tab === 'patches';
    const isFiles = tab === 'files';
    $('viewPanel').classList.toggle('hidden', !isPanel);
    $('viewWaves').classList.toggle('hidden', !isWaves);
    $('viewEnv').classList.toggle('hidden', !isEnv);
    $('viewPaint').classList.toggle('hidden', !isPaint);
    $('viewPatches').classList.toggle('hidden', !isPatches);
    $('viewFiles').classList.toggle('hidden', !isFiles);
    if (window.OGPanel && window.OGPanel.setTabActive) window.OGPanel.setTabActive(isPanel || isEnv || isPaint);
    if (window.OGPaint && window.OGPaint.setTabActive) window.OGPaint.setTabActive(isPaint);
    if (window.OGWaves && window.OGWaves.setTabActive) window.OGWaves.setTabActive(isWaves);
    if (window.OGEnv && window.OGEnv.setTabActive) window.OGEnv.setTabActive(isEnv);
    if (isPanel) {
      if (window.OGPanel) window.OGPanel.refresh();
    } else if (isWaves) {
      if (window.OGWaves) window.OGWaves.refresh();
    } else if (isEnv) {
      if (window.OGEnv) window.OGEnv.refresh();
    } else if (isPaint) {
      if (window.OGPaint) window.OGPaint.refresh();
    } else if (isFiles) {
      renderFilesChrome();
      refreshFiles(false, !state.files.loadedOnce);
    }
  }

  function renderAll() {
    renderTopBar();
    renderCategories();
    renderPatchList();
    renderInspector(false);
    if (state.activeTab === 'files') renderFilesView();
    if (state.activeTab === 'panel' && window.OGPanel) window.OGPanel.render();
  }

  // --- FILES Tab (v0.99.0.1) ------------------------------------------------

  function formatBytes(b) {
    const n = Number(b) || 0;
    if (n >= 1024 * 1024 * 1024) return (n / (1024 * 1024 * 1024)).toFixed(1) + ' GB';
    if (n >= 1024 * 1024) return (n / (1024 * 1024)).toFixed(n >= 10 * 1024 * 1024 ? 1 : 2) + ' MB';
    if (n >= 1024) return (n / 1024).toFixed(1) + ' KB';
    return `${n} B`;
  }

  function formatDuration(sec, decimals = 1) {
    if (!sec || sec <= 0) return '—';
    return sec.toFixed(decimals) + ' s';
  }

  function formatWavFormat(f) {
    if (f.kind !== 'wav') {
      if (f.kind === 'tapeset') return t('web.files_detail_tapes', [f.tapeCount || 0]);
      if (f.kind === 'trash_patch') return f.category || 'PATCH JSON';
      if (f.kind === 'card') return 'PATCH CARD';
      if (f.kind === 'image' || f.kind === 'screenshot') return (f.name.split('.').pop() || '').toUpperCase();
      return (f.name.split('.').pop() || 'FILE').toUpperCase();
    }
    if (!f.readable) return /\.aiff?$/i.test(f.name || '') ? 'AIFF · UNREADABLE' : 'UNREADABLE';
    const khz = f.sampleRate ? `${Math.round(f.sampleRate / 100) / 10}k` : '?';
    const ch = f.channels === 1 ? 'MONO' : f.channels === 2 ? 'STEREO' : `${f.channels}ch`;
    const bits = f.bits ? `${f.bits}b` : '';
    const aiff = /\.aiff?$/i.test(f.name || '') ? 'AIFF · ' : '';  // v0.99.9
    return `${aiff}${khz} · ${ch}${bits ? ' · ' + bits : ''}`;
  }

  function formatTimestamp(sec) {
    if (!sec) return '—';
    const d = new Date(sec * 1000);
    const p = (v) => String(v).padStart(2, '0');
    return `${d.getFullYear()}-${p(d.getMonth() + 1)}-${p(d.getDate())} ${p(d.getHours())}:${p(d.getMinutes())}`;
  }

  function fileTagBadge(f) {
    if (f.kind === 'wav' && state.files.folder === 'Samples') {
      const up = f.name.toUpperCase();
      if (up.startsWith('RES_')) return { text: 'RESAMPLE', cls: 'rec' };
      if (up.startsWith('LOOP_')) return { text: 'LOOPER', cls: 'rec' };
      if (up.startsWith('REC_')) return { text: 'MIC REC', cls: 'rec' };
    }
    if (f.kind === 'tapeset') return { text: 'TAPESET', cls: 'set' };
    if (f.factory) return { text: 'FACTORY 🔒', cls: 'fac' };
    if (f.readOnly) return { text: 'READ ONLY', cls: 'ro' };
    return null;
  }

  // --- v0.99.8: material folders, moving, missing material -----------------

  const NAV_FOLDERS = ['Samples', 'Tapes', 'Tables'];

  function fileFolderErr(err) {
    const map = {
      exists: 'web.files_err_exists',
      'too deep': 'web.files_err_too_deep',
      'too long': 'web.files_err_too_long',
      'relative path exceeds 127-byte engine limit': 'web.files_err_too_long',
      'new path is too long for referencing patch': 'web.files_err_too_long',
      'invalid name': 'web.files_err_bad_name',
      'invalid file name': 'web.files_err_bad_name',
      'not empty': 'web.files_err_not_empty',
      'no such folder': 'web.files_err_no_folder',
      'factory material': 'web.files_factory_note',
    };
    return map[err] ? t(map[err]) : (err || 'error');
  }

  // v0.99.8.1: an empty part adds nothing ("Samples" + "" -> "Samples", never "Samples/").
  function joinDir(dir, name) { return !name ? dir : dir ? `${dir}/${name}` : name; }
  function parentDir(dir) { const i = dir.lastIndexOf('/'); return i < 0 ? '' : dir.slice(0, i); }

  function setFileDir(dir, selectRel = '') {
    const fsState = state.files;
    stopAudioPreview();
    fsState.dir = dir;
    fsState.navDirs[fsState.folder] = dir;
    fsState.q = '';
    $('fileSearchInput').value = '';
    fsState.selectedRel = selectRel;
    refreshFiles(false, false);
  }

  function renderFileCrumbs() {
    const fsState = state.files;
    const crumbs = $('fileCrumbs');
    crumbs.classList.toggle('hidden', !fsState.nav);
    if (!fsState.nav) return;
    crumbs.innerHTML = '';
    const segs = fsState.dir ? fsState.dir.split('/') : [];
    const addSeg = (label, dir, last) => {
      const b = document.createElement('button');
      b.type = 'button';
      b.className = 'crumb' + (last ? ' cur' : '');
      b.textContent = label;
      if (!last) b.onclick = () => setFileDir(dir);
      crumbs.appendChild(b);
    };
    addSeg(fsState.folder, '', segs.length === 0);
    segs.forEach((s, i) => {
      const sep = document.createElement('span');
      sep.className = 'crumb-sep';
      sep.textContent = '/';
      crumbs.appendChild(sep);
      addSeg(s, segs.slice(0, i + 1).join('/'), i === segs.length - 1);
    });
    const gap = document.createElement('span');
    gap.className = 'crumb-gap';
    crumbs.appendChild(gap);
    if (fsState.dir && fsState.items.length === 0 && fsState.folders.length === 0 && !fsState.q) {
      const rm = document.createElement('button');
      rm.type = 'button';
      rm.className = 'btn warn';
      rm.textContent = t('web.files_remove_folder');
      rm.onclick = confirmRemoveFolder;
      crumbs.appendChild(rm);
    }
    const nb = document.createElement('button');
    nb.type = 'button';
    nb.className = 'btn';
    nb.textContent = '+ ' + t('web.files_new_folder');
    nb.disabled = !fsState.canNest;
    if (!fsState.canNest) nb.title = t('web.files_err_too_deep');
    nb.onclick = openFolderModal;
    crumbs.appendChild(nb);
  }

  // The up row and the folder rows above the files.
  function fileDirRows() {
    const fsState = state.files;
    if (!fsState.nav) return [];
    const rows = [];
    const mk = (label, cls, usedTxt, onOpen) => {
      const row = document.createElement('div');
      row.className = 'frow ' + cls;
      const nameCell = document.createElement('div');
      nameCell.className = 'fname-cell';
      nameCell.innerHTML = '<span class="fname-txt"></span>';
      nameCell.querySelector('.fname-txt').textContent = label;
      const col = (txt, cls2) => {
        const c = document.createElement('div');
        c.className = 'fcol ' + cls2;
        c.textContent = txt;
        return c;
      };
      row.append(nameCell, col('', 'dim'), col(cls === 'fdir' ? t('web.files_folder') : '', 'dim'), col('', 'dim'),
        col(usedTxt, usedTxt ? 'used' : 'dim'));
      row.onclick = onOpen;
      return row;
    };
    if (fsState.dir) rows.push(mk('↑ ' + t('web.files_up'), 'fup', '', () => setFileDir(parentDir(fsState.dir))));
    const q = fsState.q.toLowerCase();
    fsState.folders.filter((d) => !q || d.name.toLowerCase().includes(q)).forEach((d) => {
      rows.push(mk(d.name, 'fdir', d.used ? '● ' + t('web.files_folder_used') : '', () => setFileDir(joinDir(fsState.dir, d.name))));
    });
    return rows;
  }

  function openFolderModal() {
    const fsState = state.files;
    if (!fsState.nav || !fsState.canNest) return;
    fsState.renameMode = 'folder';
    $('renameModalTitle').textContent = t('web.files_new_folder_title', [joinDir(fsState.folder, fsState.dir) + '/']);
    $('renamePromptLbl').textContent = t('web.files_new_folder_prompt');
    $('renameOkBtn').textContent = t('web.files_new_folder');
    $('renameInput').maxLength = 127;
    $('renameInput').value = '';
    $('renameError').classList.add('hidden');
    $('renameModal').classList.remove('hidden');
    setTimeout(() => $('renameInput').focus(), 30);
  }

  async function submitFolder() {
    const fsState = state.files;
    const name = $('renameInput').value.trim();
    const { status, data } = await api('POST', '/api/files/mkdir', { folder: fsState.folder, dir: fsState.dir, name });
    if (status === 200 && data.ok) {
      closeRenameModal();
      showToast(t('web.files_folder_made', [`${data.folder}/${data.dir}/`]));
      setFileDir(data.dir);
    } else {
      $('renameError').textContent = fileFolderErr(data && data.error);
      $('renameError').classList.remove('hidden');
    }
  }

  function confirmRemoveFolder() {
    const fsState = state.files;
    const dir = fsState.dir;
    if (!dir) return;
    openConfirm(t('web.files_remove_folder'), t('web.files_remove_folder_body', [`${fsState.folder}/${dir}/`]), t('web.files_delete'),
      async () => {
        const { status, data } = await api('POST', '/api/files/rmdir', { folder: fsState.folder, dir });
        if (status === 200 && data.ok) {
          showToast(t('web.files_folder_removed', [`${fsState.folder}/${dir}/`]));
          setFileDir(parentDir(dir));
        } else {
          showToast(fileFolderErr(data && data.error));
        }
      });
  }

  // Moving a file: the dialog walks the folders of the same top folder.
  const moveState = { file: null, folder: '', dir: '', from: '', seq: 0 };

  function openMoveModal(f) {
    const fsState = state.files;
    if (!f || !fsState.nav || f.factory || f.readOnly || f.kind !== 'wav') return;
    moveState.file = f;
    moveState.folder = fsState.folder;
    moveState.from = parentDir(f.rel.slice(fsState.folder.length + 1));
    $('moveFileName').textContent = f.rel.split('/').pop();
    $('moveError').classList.add('hidden');
    $('moveModal').classList.remove('hidden');
    loadMoveDir(fsState.dir);
  }

  function closeMoveModal() {
    $('moveModal').classList.add('hidden');
    moveState.file = null;
  }

  async function loadMoveDir(dir) {
    const seq = ++moveState.seq;
    moveState.dir = dir;
    $('movePath').textContent = t('web.files_move_to', [`${joinDir(moveState.folder, dir)}/`]);
    $('moveOkBtn').disabled = dir === moveState.from;
    const params = new URLSearchParams({ folder: moveState.folder, nav: '1', dir, limit: '1' });
    const { status, data } = await api('GET', `/api/files?${params.toString()}`);
    if (seq !== moveState.seq) return;
    const list = $('moveList');
    list.innerHTML = '';
    const row = (label, fn) => {
      const b = document.createElement('button');
      b.type = 'button';
      b.className = 'move-row';
      b.textContent = label;
      b.onclick = fn;
      list.appendChild(b);
    };
    if (dir) row('↑ ' + t('web.files_up'), () => loadMoveDir(parentDir(dir)));
    const folders = (status === 200 && data.ok && data.folders) || [];
    folders.forEach((d) => row('📁 ' + d.name, () => loadMoveDir(joinDir(dir, d.name))));
    if (folders.length === 0) {
      const e = document.createElement('div');
      e.className = 'move-empty';
      e.textContent = t('web.files_move_no_sub');
      list.appendChild(e);
    }
  }

  async function submitMove() {
    const f = moveState.file;
    if (!f) return;
    const { status, data } = await api('POST', '/api/files/move', { path: f.rel, toDir: moveState.dir });
    if (status === 200 && data.ok) {
      closeMoveModal();
      if (state.files.playingRel === f.rel) stopAudioPreview();
      state.files.peaksCache.delete(f.rel);
      showToast(t('web.files_moved', [data.path.split('/').pop(), parentDir(data.path) + '/', data.rewritten || 0]));
      await refreshFiles(false, true);
    } else {
      $('moveError').textContent = fileFolderErr(data && data.error);
      $('moveError').classList.remove('hidden');
    }
  }

  // Missing material of the playing patch: listed, searched by name, fixed.
  const missingState = { list: [], found: {}, searching: '', fixed: [], seq: 0 };

  function renderMissingChip() {
    const n = (state.live && state.live.missing) || 0;
    ['missingBtn', 'phoneMissingBtn'].forEach((id) => {
      const b = $(id);
      if (!b) return;
      b.classList.toggle('hidden', n <= 0);
      b.textContent = '⚠ ' + t('web.missing_chip', [n]);
      b.title = t('web.missing_title');
    });
  }

  async function openMissingModal() {
    $('missingModal').classList.remove('hidden');
    missingState.found = {};
    missingState.fixed = [];
    await loadMissing(true);
  }

  function closeMissingModal() {
    $('missingModal').classList.add('hidden');
    ++missingState.seq;  // a search running stops listing its result
  }

  async function loadMissing(searchAll) {
    const seq = ++missingState.seq;
    const { status, data } = await api('GET', '/api/missing');
    if (seq !== missingState.seq) return;
    missingState.list = (status === 200 && data.ok && data.missing) || [];
    renderMissing();
    if (!searchAll) return;
    for (const rel of missingState.list.slice(0, 16)) {
      if (seq !== missingState.seq) return;
      if (missingState.found[rel]) continue;
      await findMissing(rel, seq);
    }
  }

  async function findMissing(rel, seq) {
    missingState.searching = rel;
    renderMissing();
    const { status, data } = await api('POST', '/api/missing/find', { path: rel });
    if (seq !== missingState.seq) return;
    missingState.searching = '';
    missingState.found[rel] = (status === 200 && data.ok) ? data : { candidates: [], partial: false, top: '' };
    renderMissing();
  }

  async function relinkMissing(pairs) {
    const { status, data } = await api('POST', '/api/missing/relink', { pairs });
    if (!(status === 200 && data.ok)) {
      showToast((data && data.error) || 'error');
      return;
    }
    pairs.forEach((p) => missingState.fixed.push(p));
    missingState.list = data.missing || [];
    renderMissing();
    if (pairs.length === 1) showToast(t('web.missing_fixed', [pairs[0][1].split('/').pop()]));
    else showToast(t('web.missing_fixed_n', [data.fixed || pairs.length]));
    const more = data.more || [];
    if (more.length > 0) {
      openConfirm(t('web.missing_more_title'), t('web.missing_more_body', [more.length, parentDir(pairs[0][0]) + '/', parentDir(pairs[0][1]) + '/']),
        t('web.missing_fix_all'), () => relinkMissing(more));
    }
  }

  function renderMissing() {
    const list = $('missingList');
    list.innerHTML = '';
    const n = missingState.list.length;
    $('missingNote').textContent = n === 0 ? t('web.missing_none') : t('web.missing_note', [n]);
    missingState.fixed.forEach(([from, to]) => {
      const it = document.createElement('div');
      it.className = 'missing-item fixed';
      it.innerHTML = '<div class="mi-path"></div><div class="mi-state"></div>';
      it.querySelector('.mi-path').textContent = from;
      it.querySelector('.mi-state').textContent = '→ ' + to;
      list.appendChild(it);
    });
    missingState.list.forEach((rel) => {
      const it = document.createElement('div');
      it.className = 'missing-item';
      it.innerHTML = '<div class="mi-path"></div><div class="mi-state"></div><div class="mi-cands"></div>';
      it.querySelector('.mi-path').textContent = rel;
      const st = it.querySelector('.mi-state');
      const fd = missingState.found[rel];
      if (missingState.searching === rel) {
        st.textContent = t('web.missing_searching');
      } else if (!fd) {
        st.textContent = '';
        const b = document.createElement('button');
        b.type = 'button';
        b.className = 'btn btn-sm';
        b.textContent = t('web.missing_find');
        b.onclick = () => findMissing(rel, missingState.seq);
        st.appendChild(b);
      } else if (!fd.candidates || fd.candidates.length === 0) {
        st.textContent = t(fd.partial ? 'web.missing_none_found_partial' : 'web.missing_none_found', [fd.top || 'Samples']);
      } else {
        st.textContent = t('web.missing_found', [fd.candidates.length]) + (fd.partial ? ' · ' + t('web.missing_partial') : '');
        const cands = it.querySelector('.mi-cands');
        fd.candidates.slice(0, 8).forEach((c) => {
          const row = document.createElement('div');
          row.className = 'mi-cand';
          const sp = document.createElement('span');
          sp.textContent = parentDir(c) + '/';
          const b = document.createElement('button');
          b.type = 'button';
          b.className = 'btn pri';
          b.textContent = t('web.missing_use');
          b.onclick = () => relinkMissing([[rel, c]]);
          row.append(sp, b);
          cands.appendChild(row);
        });
      }
      list.appendChild(it);
    });
  }

  function currentFileItem() {
    return state.files.items.find((x) => x.rel === state.files.selectedRel) || null;
  }

  function stopAudioPreview() {
    const audio = $('fileAudio');
    if (audio) {
      audio.pause();
      audio.removeAttribute('src');
      audio.load();
    }
    const wasPlaying = state.files.playingRel;
    state.files.playingRel = '';
    if (wasPlaying) {
      renderFileInspector();
      updateFileListSelectionUi();
      if (window.OGPanel && window.OGPanel.onAudioPreviewChange) window.OGPanel.onAudioPreviewChange('');
      if (window.OGWaves && window.OGWaves.onAudioPreviewChange) window.OGWaves.onAudioPreviewChange('');
    }
  }

  function toggleAudioPreview(rel) {
    const audio = $('fileAudio');
    if (!audio) return;
    if (state.files.playingRel === rel && !audio.paused) {
      stopAudioPreview();
      return;
    }
    stopAudioPreview();
    state.files.playingRel = rel;
    audio.src = `/api/files/download?path=${encodeURIComponent(rel)}&inline=1`;
    audio.play().catch(() => {
      state.files.playingRel = '';
      renderFileInspector();
      updateFileListSelectionUi();
      if (window.OGPanel && window.OGPanel.onAudioPreviewChange) window.OGPanel.onAudioPreviewChange('');
      if (window.OGWaves && window.OGWaves.onAudioPreviewChange) window.OGWaves.onAudioPreviewChange('');
    });
    renderFileInspector();
    updateFileListSelectionUi();
    if (window.OGPanel && window.OGPanel.onAudioPreviewChange) window.OGPanel.onAudioPreviewChange(rel);
    if (window.OGWaves && window.OGWaves.onAudioPreviewChange) window.OGWaves.onAudioPreviewChange(rel);
  }

  function drawWaveform(canvas, peaks, progress = -1) {
    if (!canvas) return;
    const ctx = canvas.getContext('2d');
    const w = canvas.width;
    const h = canvas.height;
    ctx.clearRect(0, 0, w, h);
    const pal = window.OGTheme ? window.OGTheme.current() : null;
    ctx.fillStyle = pal ? pal.vizBg : '#0B080C';
    ctx.fillRect(0, 0, w, h);
    ctx.strokeStyle = pal ? pal.line : '#251720';
    ctx.lineWidth = 1;
    ctx.beginPath();
    ctx.moveTo(0, h / 2);
    ctx.lineTo(w, h / 2);
    ctx.stroke();

    if (!peaks || peaks.length === 0) return;
    const mid = h / 2;
    const maxAmp = h * 0.42;
    ctx.strokeStyle = pal ? pal.accent : '#FF4D5E';
    ctx.lineWidth = 2;
    ctx.beginPath();
    for (let i = 0; i < peaks.length; ++i) {
      const x = (i / Math.max(1, peaks.length - 1)) * w;
      const amp = Math.max(0.02, peaks[i]) * maxAmp;
      ctx.moveTo(x, mid - amp);
      ctx.lineTo(x, mid + amp);
    }
    ctx.stroke();

    if (progress >= 0 && progress <= 1) {
      const px = progress * w;
      ctx.strokeStyle = pal ? pal.highlight : '#E9ECF2';
      ctx.lineWidth = 1.5;
      ctx.beginPath();
      ctx.moveTo(px, 0);
      ctx.lineTo(px, h);
      ctx.stroke();
    }
  }

  async function ensureWavPeaks(rel, canvas) {
    const cache = state.files.peaksCache;
    if (cache.has(rel)) {
      drawWaveform(canvas, cache.get(rel), getAudioProgress(rel));
      return;
    }
    drawWaveform(canvas, [], -1);
    const { status, data } = await api('GET', `/api/files/peaks?path=${encodeURIComponent(rel)}&cols=128`);
    if (status === 200 && data.ok && Array.isArray(data.peaks)) {
      if (cache.size >= 64) {
        const firstKey = cache.keys().next().value;
        cache.delete(firstKey);
      }
      cache.set(rel, data.peaks);
      if (state.files.selectedRel === rel) {
        drawWaveform(canvas, data.peaks, getAudioProgress(rel));
      }
    }
  }

  function getAudioProgress(rel) {
    const audio = $('fileAudio');
    if (!audio || state.files.playingRel !== rel || !audio.duration || !isFinite(audio.duration)) return -1;
    return Math.max(0, Math.min(1, audio.currentTime / audio.duration));
  }

  async function refreshFiles(append = false, forceDiskRefresh = false) {
    const fsState = state.files;
    const seq = ++fsState.reqSeq;
    const offset = append ? fsState.items.length : 0;
    const nav = NAV_FOLDERS.includes(fsState.folder);  // v0.99.8: one folder at a time
    const params = new URLSearchParams({
      folder: fsState.folder,
      sub: nav ? '' : fsState.sub,
      q: fsState.q,
      sort: fsState.sort,
      offset: String(offset),
      limit: String(fsState.limit),
    });
    if (nav) {
      params.set('nav', '1');
      params.set('dir', fsState.dir);
    }
    if (forceDiskRefresh) params.set('refresh', '1');
    const { status, data } = await api('GET', `/api/files?${params.toString()}`);
    if (seq !== fsState.reqSeq) return;
    if (nav && status === 404 && data && data.missingFolder && fsState.dir) {
      // The folder went (removed or renamed elsewhere): its top folder.
      fsState.dir = '';
      fsState.navDirs[fsState.folder] = '';
      refreshFiles(false, forceDiskRefresh);
      return;
    }
    if (status !== 200 || !data.ok) return;
    fsState.nav = !!data.nav;
    fsState.folders = data.folders || [];
    fsState.canNest = !!data.canNest;

    fsState.loadedOnce = true;
    fsState.freeBytes = data.freeBytes || 0;
    fsState.maxBytes = data.maxBytes || 0;
    fsState.reserveBytes = data.reserveBytes || (32 * 1024 * 1024);
    fsState.readOnly = !!data.readOnly;
    fsState.uploadAllowed = !!data.uploadAllowed;
    fsState.total = data.total || 0;
    fsState.filtered = data.filtered || 0;
    fsState.subfolders = data.subfolders || [];
    fsState.counts[fsState.folder] = fsState.total;

    const incoming = data.files || [];
    if (append) {
      fsState.items = fsState.items.concat(incoming);
    } else {
      fsState.items = incoming;
      if (!fsState.items.some((x) => x.rel === fsState.selectedRel)) {
        fsState.selectedRel = fsState.items.length > 0 ? fsState.items[0].rel : '';
      }
    }
    renderFilesView();
  }

  function renderFilesChrome() {
    const fsState = state.files;
    // Folder pills
    const pills = $('folderPills');
    pills.innerHTML = '';
    FILE_FOLDERS.forEach((f) => {
      const btn = document.createElement('button');
      btn.type = 'button';
      btn.className = 'fpill' + (f.id === fsState.folder ? ' active' : '') + (f.readOnly ? ' ro' : '');
      const cnt = fsState.counts[f.id];
      btn.innerHTML = `<span>${f.label}</span>${cnt !== undefined ? `<span class="fcnt">${cnt}</span>` : ''}`;
      btn.onclick = () => {
        if (fsState.folder === f.id) return;
        stopAudioPreview();
        fsState.folder = f.id;
        fsState.sub = '';
        fsState.dir = fsState.navDirs[f.id] || '';
        fsState.q = '';
        $('fileSearchInput').value = '';
        $('filesToolbar').scrollLeft = 0;
        fsState.selectedRel = '';
        renderFilesChrome();
        refreshFiles(false, false);
      };
      pills.appendChild(btn);
    });

    // Storage & limit badge
    const freeStr = formatBytes(fsState.freeBytes);
    const limitStr = fsState.readOnly
      ? t('web.files_readonly_badge')
      : (fsState.maxBytes > 0 ? t('web.files_limit', [formatBytes(fsState.maxBytes)]) : 'Trash/Patches');
    $('storageBadge').innerHTML = `${t('web.files_free', [`<b>${freeStr}</b>`])}<span class="sep">|</span>${limitStr}`;

    // Drop zone vs info banner
    const showDrop = fsState.uploadAllowed;
    $('fileDropZone').classList.toggle('hidden', !showDrop);
    const banner = $('fileInfoBanner');
    if (fsState.readOnly) {
      banner.textContent = t('web.files_readonly_note');
      banner.className = 'file-info-banner ro';
    } else if (fsState.folder === 'Trash') {
      banner.textContent = t('web.files_trash_note');
      banner.className = 'file-info-banner';
    } else {
      banner.className = 'file-info-banner hidden';
    }

    if (showDrop) {
      $('dropTitle').textContent = t('web.files_drop_title', [fsState.nav ? joinDir(fsState.folder, fsState.dir) : fsState.folder]);
      const subKey = fsState.folder === 'Tapes' ? 'web.files_drop_sub_tapes'
        : fsState.folder === 'Images' ? 'web.files_drop_sub_img'
        : fsState.folder === 'Cards' ? 'web.files_drop_sub_card'
        : fsState.folder === 'Samples' ? 'web.files_drop_sub_audio'  // v0.99.9: WAV and AIFF
        : 'web.files_drop_sub_wav';
      $('dropSub').textContent = t(subKey);
      const phonePickKey = fsState.folder === 'Tapes' ? 'web.files_pick_phone_tapes'
        : fsState.folder === 'Images' ? 'web.files_pick_phone_img'
        : fsState.folder === 'Cards' ? 'web.files_pick_phone_card'
        : fsState.folder === 'Samples' ? 'web.files_pick_phone_audio'
        : 'web.files_pick_phone_wav';
      $('filePickPhoneBtn').textContent = t(phonePickKey);
      const acceptMap = {
        Samples: '.wav,.aif,.aiff,audio/wav,audio/x-wav,audio/aiff,audio/x-aiff',
        Tapes: '.wav,.aif,.aiff,audio/wav,audio/x-wav,audio/aiff,audio/x-aiff,.json,application/json',
        Tables: '.wav,audio/wav,audio/x-wav',
        Images: '.png,.jpg,.jpeg,.bmp,image/png,image/jpeg,image/bmp',
        Cards: '.png,.jpg,.jpeg,image/png,image/jpeg',
      };
      $('fileUploadInput').accept = acceptMap[fsState.folder] || '*/*';
    }

    // Subfolder selector for Tapes / Images / Backup
    const subSel = $('fileSubFilter');
    const hasSubs = fsState.subfolders.length > 0 || fsState.folder === 'Tapes' || fsState.folder === 'Images';
    subSel.classList.toggle('hidden', fsState.nav || !hasSubs || fsState.subfolders.length === 0);
    if (fsState.subfolders.length > 0) {
      const prev = fsState.sub;
      subSel.innerHTML = `<option value="">${t('web.files_sub_all')} (${fsState.total})</option>` +
        `<option value=".">${t('web.files_sub_root')}</option>`;
      fsState.subfolders.forEach((s) => {
        const opt = document.createElement('option');
        opt.value = s.name;
        opt.textContent = `${s.name}/ (${s.count})`;
        subSel.appendChild(opt);
      });
      subSel.value = prev;
      subSel.classList.toggle('on', !!prev);
    }

    // Upload destination subfolder row (Tapes / Images)
    const showSubDest = showDrop && !fsState.nav && (fsState.folder === 'Tapes' || fsState.folder === 'Images');
    $('uploadSubRow').classList.toggle('hidden', !showSubDest);
    if (showSubDest) {
      const upSel = $('uploadSubSel');
      const curVal = upSel.value;
      upSel.innerHTML = `<option value="">${fsState.folder}/ ${t('web.files_sub_root')}</option>`;
      fsState.subfolders.forEach((s) => {
        const opt = document.createElement('option');
        opt.value = s.name;
        opt.textContent = `${fsState.folder}/${s.name}/`;
        upSel.appendChild(opt);
      });
      if (fsState.folder === 'Images' && !fsState.subfolders.some((s) => s.name === 'Camera')) {
        const opt = document.createElement('option');
        opt.value = 'Camera';
        opt.textContent = 'Images/Camera/';
        upSel.appendChild(opt);
      }
      if (curVal && Array.from(upSel.options).some((o) => o.value === curVal)) upSel.value = curVal;
      else if (fsState.sub && fsState.sub !== '.') upSel.value = fsState.sub;
    }

    renderFileCrumbs();  // v0.99.8
    $('fileCountBadge').textContent = fsState.filtered === fsState.total
      ? String(fsState.total) : `${fsState.filtered} / ${fsState.total}`;
    requestAnimationFrame(updateFileScrollHints);
  }

  function updateScrollHint(wrapId, scrollerId) {
    const wrap = $(wrapId);
    const sc = $(scrollerId);
    if (!wrap || !sc) return;
    const maxScroll = sc.scrollWidth - sc.clientWidth;
    wrap.classList.toggle('has-left', sc.scrollLeft > 4);
    wrap.classList.toggle('has-right', maxScroll > 4 && sc.scrollLeft < maxScroll - 4);
  }

  function updateFileScrollHints() {
    updateScrollHint('folderPillsWrap', 'folderPills');
    updateScrollHint('filesToolbarWrap', 'filesToolbar');
  }

  function renderFileList() {
    const fsState = state.files;
    const list = $('fileList');
    list.innerHTML = '';

    const dirRows = fileDirRows();  // v0.99.8
    if (fsState.items.length === 0 && dirRows.length === 0) {
      const empty = document.createElement('div');
      empty.className = 'facts-box';
      empty.textContent = t('web.files_empty');
      list.appendChild(empty);
      return;
    }

    const frag = document.createDocumentFragment();
    dirRows.forEach((r) => frag.appendChild(r));
    if (fsState.nav && fsState.dir && fsState.items.length === 0 && fsState.folders.length === 0) {
      const empty = document.createElement('div');
      empty.className = 'facts-box';
      empty.textContent = t('web.files_folder_empty');
      frag.appendChild(empty);
    }
    fsState.items.forEach((f) => {
      const isSel = f.rel === fsState.selectedRel;
      const row = document.createElement('div');
      row.className = 'frow' + (isSel ? ' sel' : '') + (f.tooLong ? ' too-long' : '');
      row.dataset.rel = f.rel;

      const badge = fileTagBadge(f);
      const badgeHtml = (badge ? `<span class="fbadge ${badge.cls}">${badge.text}</span>` : '') +
        (f.tooLong ? `<span class="fbadge long">${t('web.files_too_long_badge')}</span>` : '');
      const displayName = (f.kind === 'trash_patch' && f.title) ? `${f.title} (${f.name})` : f.name;
      const usedCount = (f.usedBy && f.usedBy.length) || 0;
      const usedHtml = f.readOnly ? '—'
        : usedCount > 0 ? `● ${usedCount === 1 ? f.usedBy[0] : t('web.files_used_n', [usedCount])}`
        : (f.kind === 'wav' || f.kind === 'image' ? t('web.files_unused') : '—');
      const usedCls = usedCount > 0 ? 'fcol used' : 'fcol dim';

      // PC row columns
      const nameCell = document.createElement('div');
      nameCell.className = 'fname-cell';
      nameCell.innerHTML = `<span class="fname-txt"></span>${badgeHtml}`;
      nameCell.querySelector('.fname-txt').textContent = displayName;

      const lenCol = document.createElement('div');
      lenCol.className = 'fcol' + (f.kind !== 'wav' ? ' dim' : '');
      lenCol.textContent = f.kind === 'wav' ? formatDuration(f.seconds, 1) : '—';

      const fmtCol = document.createElement('div');
      fmtCol.className = 'fcol';
      fmtCol.textContent = formatWavFormat(f);

      const sizeCol = document.createElement('div');
      sizeCol.className = 'fcol';
      sizeCol.textContent = formatBytes(f.bytes);

      const usedCol = document.createElement('div');
      usedCol.className = usedCls;
      usedCol.textContent = usedHtml;

      row.append(nameCell, lenCol, fmtCol, sizeCol, usedCol);

      // Mobile card (mockup 05_web_phone_files.png)
      const card = document.createElement('div');
      card.className = 'fcard-mobile';
      const head = document.createElement('div');
      head.className = 'fcard-head';
      const cname = document.createElement('span');
      cname.className = 'fcard-name';
      cname.textContent = displayName;
      const cright = document.createElement('span');
      cright.className = 'fcard-size';
      if (f.factory) {
        cright.innerHTML = '<span class="fbadge fac">FACTORY 🔒</span>';
      } else {
        cright.textContent = formatBytes(f.bytes);
      }
      head.append(cname, cright);

      const sub = document.createElement('div');
      sub.className = 'fcard-sub';
      const parts = [];
      if (f.kind === 'wav') parts.push(`${formatDuration(f.seconds, 1)} · ${formatWavFormat(f)}`);
      else parts.push(formatWavFormat(f));
      if (f.factory) parts.push(formatBytes(f.bytes));
      const subSpan = document.createElement('span');
      subSpan.textContent = parts.join(' · ');
      sub.appendChild(subSpan);
      if (usedCount > 0) {
        const us = document.createElement('span');
        us.className = 'used';
        us.textContent = '· ' + t('web.files_used_n', [usedCount]);
        sub.appendChild(us);
      }
      card.append(head, sub);

      if (isSel) {
        const exp = document.createElement('div');
        exp.className = 'fcard-expand';
        if (f.kind === 'wav') {
          const prev = document.createElement('div');
          prev.className = 'fcard-prev';
          const cv = document.createElement('canvas');
          cv.width = 320;
          cv.height = 70;
          cv.className = 'mobile-wave-canvas';
          prev.appendChild(cv);
          exp.appendChild(prev);
          ensureWavPeaks(f.rel, cv);
        } else if (f.kind === 'image' || f.kind === 'card' || f.kind === 'screenshot') {
          const prev = document.createElement('div');
          prev.className = 'fcard-prev';
          const im = document.createElement('img');
          im.src = `/api/files/download?path=${encodeURIComponent(f.rel)}&inline=1`;
          im.alt = f.name;
          prev.appendChild(im);
          exp.appendChild(prev);
        }

        const btns = document.createElement('div');
        const mkBtn = (label, cls, fn, disabled = false) => {
          const b = document.createElement('button');
          b.type = 'button';
          b.className = 'btn ' + cls;
          b.textContent = label;
          b.disabled = disabled;
          b.onclick = (ev) => { ev.stopPropagation(); fn(); };
          return b;
        };
        const btnList = [];
        btnList.push(mkBtn('⬇ ' + t('web.files_save_short'), 'pri', () => downloadFile(f.rel)));
        if (f.kind === 'wav') {
          const isPlay = state.files.playingRel === f.rel;
          btnList.push(mkBtn((isPlay ? '■ ' : '▶ ') + (isPlay ? t('web.files_preview_stop') : t('web.files_play_short')),
            '', () => toggleAudioPreview(f.rel), !f.readable));
        } else if (f.kind === 'card') {
          btnList.push(mkBtn('▶ ' + t('web.files_import_short'), 'ok-btn', () => importCardFile(f, false)));
        } else if (f.kind === 'trash_patch') {
          btnList.push(mkBtn('↩ ' + t('web.files_restore_short'), 'ok-btn', () => restoreTrashPatch(f)));
        }
        if (!f.readOnly && f.kind !== 'trash_patch') {
          btnList.push(mkBtn(t('web.files_rename_short'), '', () => openRenameModal(f), f.factory));
        }
        if (fsState.nav && f.kind === 'wav' && !f.readOnly) {  // v0.99.8
          btnList.push(mkBtn(t('web.files_move'), '', () => openMoveModal(f), f.factory));
        }
        if (!f.readOnly) {
          btnList.push(mkBtn(t('web.files_delete_short'), 'warn', () => confirmDeleteFile(f), f.factory));
        }
        btns.className = `fcard-btns cols-${Math.min(4, Math.max(1, btnList.length))}`;
        btnList.forEach((b) => btns.appendChild(b));
        exp.appendChild(btns);
        card.appendChild(exp);
      }

      row.appendChild(card);
      row.onclick = () => {
        if (state.files.selectedRel === f.rel) return;
        state.files.selectedRel = f.rel;
        if (window.innerWidth < 1024) {
          renderFileList();
        } else {
          updateFileListSelectionUi();
        }
        renderFileInspector();
      };
      frag.appendChild(row);
    });

    if (fsState.items.length < fsState.filtered) {
      const rem = fsState.filtered - fsState.items.length;
      const wrap = document.createElement('div');
      wrap.className = 'load-more-wrap';
      const btn = document.createElement('button');
      btn.type = 'button';
      btn.className = 'btn';
      btn.textContent = t('web.files_load_more', [rem]);
      btn.onclick = () => refreshFiles(true, false);
      wrap.appendChild(btn);
      frag.appendChild(wrap);
    }

    list.appendChild(frag);
  }

  function updateFileListSelectionUi() {
    document.querySelectorAll('#fileList .frow').forEach((r) => {
      r.classList.toggle('sel', r.dataset.rel === state.files.selectedRel);
    });
  }

  function renderFileInspector() {
    const f = currentFileItem();
    const pathEl = $('fileInspPath');
    const waveCv = $('fileWaveCanvas');
    const prevImg = $('filePreviewImg');
    const prevMeta = $('filePreviewMeta');
    const dlBtn = $('fileDlBtn');
    const actBtn = $('fileActionBtn');
    const detailsEl = $('fileDetailsBox');
    const usedBox = $('fileUsedBox');
    const lockNote = $('fileLockNote');
    const renBtn = $('fileRenameBtn');
    const delBtn = $('fileDelBtn');
    const moveBtn = $('fileMoveBtn');  // v0.99.8
    moveBtn.classList.toggle('hidden', !f || !state.files.nav || f.kind !== 'wav' || !!f.readOnly);
    if (f) {
      moveBtn.textContent = t('web.files_move');
      moveBtn.disabled = !!f.factory;
    }

    if (!f) {
      pathEl.textContent = '—';
      waveCv.classList.add('hidden');
      prevImg.classList.add('hidden');
      prevMeta.classList.remove('hidden');
      prevMeta.textContent = t('web.files_empty');
      dlBtn.textContent = '⬇ ' + t('web.files_download');
      dlBtn.disabled = true;
      actBtn.classList.add('hidden');
      detailsEl.textContent = '';
      usedBox.classList.add('hidden');
      lockNote.classList.add('hidden');
      renBtn.disabled = true;
      delBtn.disabled = true;
      return;
    }

    pathEl.textContent = f.rel;
    dlBtn.textContent = '⬇ ' + t('web.files_download');
    dlBtn.disabled = false;

    // Preview box
    waveCv.classList.add('hidden');
    prevImg.classList.add('hidden');
    prevMeta.classList.add('hidden');
    if (f.kind === 'wav') {
      waveCv.classList.remove('hidden');
      ensureWavPeaks(f.rel, waveCv);
    } else if (f.kind === 'image' || f.kind === 'card' || f.kind === 'screenshot') {
      prevImg.classList.remove('hidden');
      prevImg.src = `/api/files/download?path=${encodeURIComponent(f.rel)}&inline=1`;
    } else {
      prevMeta.classList.remove('hidden');
      prevMeta.textContent = f.title
        ? `${f.title}\n${formatWavFormat(f)}`
        : `${f.name}\n${formatWavFormat(f)}`;
    }

    // Secondary action button (Play / Import / Restore)
    actBtn.classList.remove('hidden', 'ok-btn');
    if (f.kind === 'wav') {
      const isPlay = state.files.playingRel === f.rel;
      actBtn.textContent = (isPlay ? '■ ' : '▶ ') + (isPlay ? t('web.files_preview_stop') : t('web.files_preview_play'));
      actBtn.disabled = !f.readable;
    } else if (f.kind === 'card') {
      actBtn.textContent = '▶ ' + t('web.files_import_card');
      actBtn.classList.add('ok-btn');
      actBtn.disabled = false;
    } else if (f.kind === 'trash_patch') {
      actBtn.textContent = '↩ ' + t('web.files_restore');
      actBtn.classList.add('ok-btn');
      actBtn.disabled = !f.readable;
    } else {
      actBtn.classList.add('hidden');
    }

    // Details box
    const lines = [];
    if (f.kind === 'wav') {
      lines.push(`${t('web.files_detail_len')}: ${formatDuration(f.seconds, 2)} (${(f.frames || 0).toLocaleString()} frames)`);
      lines.push(`${t('web.files_detail_fmt')}: ${f.sampleRate ? f.sampleRate.toLocaleString() + ' Hz' : '?'} · ${f.channels === 1 ? 'MONO' : f.channels === 2 ? 'STEREO' : f.channels + 'ch'} · ${f.bits || '?'}-bit ${/\.aiff?$/i.test(f.name || '') ? 'AIFF' : 'PCM'}`);  // v0.99.9
    } else if (f.kind === 'tapeset') {
      lines.push(`${t('web.files_detail_fmt')}: ${f.title || f.name} (${t('web.files_detail_tapes', [f.tapeCount || 0])})`);
    } else if (f.kind === 'trash_patch') {
      lines.push(`${t('web.files_detail_fmt')}: ${f.title || f.name}${f.category ? ' · ' + f.category : ''}`);
    }
    lines.push(`${t('web.files_detail_size')}: ${formatBytes(f.bytes)} · ${t('web.files_detail_mtime')}: ${formatTimestamp(f.mtime)}`);
    if (f.tooLong) lines.push(t('web.files_too_long_note'));  // v0.99.8
    detailsEl.textContent = lines.join('\n');

    // Used-by box
    const used = f.usedBy || [];
    if (used.length > 0) {
      usedBox.classList.remove('hidden');
      usedBox.innerHTML = `<div class="used-title"></div><div class="used-list"></div><div class="used-note"></div>`;
      usedBox.querySelector('.used-title').textContent = t('web.files_used_header', [used.length]);
      const ul = usedBox.querySelector('.used-list');
      used.forEach((u) => {
        const d = document.createElement('div');
        d.className = 'used-item';
        d.textContent = '• ' + u;
        ul.appendChild(d);
      });
      usedBox.querySelector('.used-note').textContent = t('web.files_rename_note');
    } else {
      usedBox.classList.add('hidden');
    }

    // Lock note & bottom buttons
    if (f.readOnly) {
      lockNote.classList.remove('hidden');
      lockNote.textContent = t('web.files_readonly_note');
      renBtn.classList.add('hidden');
      delBtn.classList.add('hidden');
    } else {
      lockNote.classList.toggle('hidden', !f.factory);
      if (f.factory) lockNote.textContent = t('web.files_factory_note');
      renBtn.classList.toggle('hidden', f.kind === 'trash_patch');
      delBtn.classList.remove('hidden');
      renBtn.textContent = t('web.files_rename');
      delBtn.textContent = f.kind === 'trash_patch' ? t('web.files_delete_perm') : t('web.files_delete');
      renBtn.disabled = f.factory;
      delBtn.disabled = f.factory;
    }
  }

  function renderFilesView() {
    renderFilesChrome();
    renderFileList();
    renderFileInspector();
  }

  function downloadFile(rel) {
    window.location.href = `/api/files/download?path=${encodeURIComponent(rel)}`;
  }

  function sendUploadXhr(url, file, onProgress) {
    return new Promise((resolve) => {
      const xhr = new XMLHttpRequest();
      xhr.open('POST', url, true);
      xhr.withCredentials = true;
      xhr.setRequestHeader('X-OG-Web', '1');
      xhr.setRequestHeader('Content-Type', 'application/octet-stream');
      xhr.upload.onprogress = (ev) => {
        if (ev.lengthComputable && onProgress) {
          onProgress(Math.round((ev.loaded / ev.total) * 100));
        }
      };
      xhr.onload = () => {
        let data = {};
        try { data = JSON.parse(xhr.responseText || '{}'); } catch (_) {}
        resolve(plainFailure({ status: xhr.status, data }));
      };
      xhr.onerror = () => resolve({ status: 0, data: { ok: false, error: 'network error' } });
      xhr.onabort = () => resolve({ status: 0, data: { ok: false, error: 'aborted' } });
      xhr.send(file);
    });
  }

  const CARD_UPLOAD_MAX_SIDE = 2560;
  const IMAGE_UPLOAD_MAX_SIDE = 1024;

  // v0.99.21 / v0.99.22: downscale oversized JPEG photos in the browser before
  // uploading to Cards/ (<= 2560 px) or Images/ (<= 1024 px), keeping device
  // RAM low and Wi-Fi transfer fast. PNG files stay untouched so ORIGENESIS
  // iTXt chunks (Cards/) and PAINT-tagged PNGs (Images/) are preserved.
  async function prepareImageUploadFile(file, maxSide) {
    const lower = (file && file.name ? file.name : '').toLowerCase();
    if (!lower.endsWith('.jpg') && !lower.endsWith('.jpeg')) return file;
    try {
      let src = null, w = 0, h = 0, cleanup = null;
      if (typeof createImageBitmap === 'function') {
        src = await createImageBitmap(file);
        w = src.width;
        h = src.height;
        cleanup = () => { if (src && src.close) src.close(); };
      } else {
        const url = URL.createObjectURL(file);
        cleanup = () => URL.revokeObjectURL(url);
        src = await new Promise((resolve, reject) => {
          const img = new Image();
          img.onload = () => resolve(img);
          img.onerror = reject;
          img.src = url;
        });
        w = src.naturalWidth || src.width;
        h = src.naturalHeight || src.height;
      }
      try {
        const big = Math.max(w, h);
        if (!w || !h || big <= maxSide) return file;
        const scale = maxSide / big;
        const nw = Math.max(1, Math.round(w * scale));
        const nh = Math.max(1, Math.round(h * scale));
        const canvas = document.createElement('canvas');
        canvas.width = nw;
        canvas.height = nh;
        const ctx = canvas.getContext('2d');
        if (!ctx) return file;
        ctx.imageSmoothingEnabled = true;
        ctx.imageSmoothingQuality = 'high';
        ctx.drawImage(src, 0, 0, nw, nh);
        const blob = await new Promise((resolve) => canvas.toBlob(resolve, 'image/jpeg', 0.90));
        if (!blob || blob.size === 0) return file;
        return new File([blob], file.name, { type: 'image/jpeg', lastModified: file.lastModified });
      } finally {
        if (cleanup) cleanup();
      }
    } catch (_) {
      return file;
    }
  }

  async function uploadSingleFile(file, targetFolder, targetSub, overwrite = false) {
    const progWrap = $('uploadProgressWrap');
    const progText = $('uploadProgText');
    const progPct = $('uploadProgPct');
    const progBar = $('uploadProgBar');
    progWrap.classList.remove('hidden');
    progText.textContent = t('web.files_uploading', [file.name, 0]);
    progPct.textContent = '0%';
    progBar.style.width = '0%';

    const payload = targetFolder === 'Cards' ? await prepareImageUploadFile(file, CARD_UPLOAD_MAX_SIDE)
      : targetFolder === 'Images' ? await prepareImageUploadFile(file, IMAGE_UPLOAD_MAX_SIDE)
      : file;

    const params = new URLSearchParams({ folder: targetFolder, name: payload.name });
    if (targetSub) params.set('sub', targetSub);
    if (overwrite) params.set('overwrite', '1');
    if (targetFolder === 'Cards') params.set('import', '1');

    const { status, data } = await sendUploadXhr(`/api/files/upload?${params.toString()}`, payload, (pct) => {
      progText.textContent = t('web.files_uploading', [payload.name, pct]);
      progPct.textContent = `${pct}%`;
      progBar.style.width = `${pct}%`;
    });

    if (status === 409 && data.exists) {
      return new Promise((resolve) => {
        openConfirm(t('web.replace_title'), t('web.files_upload_exists', [data.path || payload.name]), t('web.overwrite'),
          async () => {
            await uploadSingleFile(payload, targetFolder, targetSub, true);
            resolve();
          },
          () => resolve());
      });
    }
    if (status === 200 && data.ok) {
      state.files.selectedRel = data.path || '';
      if (targetFolder === 'Cards') {
        if (data.imported) {
          showToast(t('web.files_upload_imported', [data.patchName || file.name]));
          refreshPatches();
        } else if (data.unsaved) {
          openConfirm(t('web.unsaved_title'), t('web.files_card_unsaved'), t('web.files_import_card'),
            () => importCardFile({ rel: data.path, name: file.name }, true));
        } else {
          showToast(t('web.files_upload_ok', [file.name]));
        }
      } else {
        showToast(t('web.files_upload_ok', [file.name]));
      }
      return;
    }
    if (data && data.newer) {
      showToast(t('web.files_card_newer'));
    } else if (data && data.unsupported) {  // v0.99.9: a compressed AIFF-C, a broken file
      showToast(t('web.files_unsupported', [file.name, data.error || '']));
    } else {
      showToast(t('web.files_upload_fail', [(data && data.error ? fileFolderErr(data.error) : '') || `HTTP ${status}`]));
    }
  }

  async function uploadFiles(fileList) {
    const files = Array.from(fileList || []);
    if (files.length === 0 || state.files.uploading) return;
    if (!state.files.uploadAllowed) {
      // Even on read-only tabs, allow dropping a patch card (PNG / JPEG) to import.
      const cardsOnly = files.filter((f) => /\.(png|jpe?g)$/i.test(f.name));
      if (cardsOnly.length === 0) return;
      state.files.uploading = true;
      try {
        for (const f of cardsOnly) await uploadSingleFile(f, 'Cards', '', false);
      } finally {
        state.files.uploading = false;
        $('uploadProgressWrap').classList.add('hidden');
      }
      await refreshFiles(false, true);
      return;
    }

    state.files.uploading = true;
    try {
      const customSub = ($('uploadSubNew').value || '').trim();
      const chosenSub = customSub || ($('uploadSubSel').value || '');
      for (const file of files) {
        const lower = file.name.toLowerCase();
        // Dropping a patch card (PNG / JPEG) onto WAV folders routes it straight to Cards/ IMPORT.
        let targetFolder = state.files.folder;
        let targetSub = state.files.nav ? state.files.dir  // v0.99.8: the folder shown
          : ((targetFolder === 'Tapes' || targetFolder === 'Images') ? chosenSub : '');
        if (targetFolder === 'Tapes' && lower.endsWith('.json')) targetSub = '';  // tape sets: Tapes/
        if (/\.(png|jpe?g)$/i.test(lower) && targetFolder !== 'Images' && targetFolder !== 'Cards') {
          targetFolder = 'Cards';
          targetSub = '';
        }
        await uploadSingleFile(file, targetFolder, targetSub, false);
      }
      if (customSub) $('uploadSubNew').value = '';
    } finally {
      state.files.uploading = false;
      $('uploadProgressWrap').classList.add('hidden');
    }
    await refreshFiles(false, true);
  }

  function openRenameModal(f) {
    if (!f || f.factory || f.readOnly) return;
    state.files.renameTarget = f;
    state.files.renameMode = 'file';
    $('renameModalTitle').textContent = t('web.files_rename_title');
    $('renamePromptLbl').textContent = t('web.files_rename_prompt');
    $('renameOkBtn').textContent = t('web.files_rename');
    $('renameInput').maxLength = 127;
    const base = f.name.split('/').pop() || f.name;
    const dot = base.lastIndexOf('.');
    const stem = dot > 0 ? base.slice(0, dot) : base;
    $('renameInput').value = stem;
    $('renameError').classList.add('hidden');
    $('renameModal').classList.remove('hidden');
    setTimeout(() => { $('renameInput').focus(); $('renameInput').select(); }, 30);
  }

  function closeRenameModal() {
    $('renameModal').classList.add('hidden');
    state.files.renameTarget = null;
  }

  async function submitRename() {
    if (state.files.renameMode === 'folder') {
      await submitFolder();  // v0.99.8
      return;
    }
    const f = state.files.renameTarget;
    if (!f) return;
    const newName = $('renameInput').value.trim();
    const { status, data } = await api('POST', '/api/files/rename', { path: f.rel, newName });
    if (status === 200 && data.ok) {
      closeRenameModal();
      state.files.selectedRel = data.path;
      state.files.peaksCache.delete(f.rel);
      showToast(t('web.files_rename_ok', [data.path.split('/').pop(), data.rewritten || 0]));
      await refreshFiles(false, true);
    } else {
      $('renameError').textContent = (data && data.error ? fileFolderErr(data.error) : '') || notWritten('rename');
      $('renameError').classList.remove('hidden');
    }
  }

  function confirmDeleteFile(f) {
    if (!f || f.factory || f.readOnly) return;
    const used = f.usedBy || [];
    const body = used.length > 0
      ? t('web.files_del_used_warn', [used.slice(0, 3).join(', '), f.name])
      : t('web.files_del_body', [f.name]);
    openConfirm(t('web.files_del_title'), body,
      f.kind === 'trash_patch' ? t('web.files_delete_perm') : t('web.files_delete'),
      async () => {
        if (state.files.playingRel === f.rel) stopAudioPreview();
        const { status, data } = await api('DELETE', `/api/files?path=${encodeURIComponent(f.rel)}`);
        if (status === 200 && data.ok) {
          state.files.peaksCache.delete(f.rel);
          state.files.selectedRel = '';
          showToast(t('web.files_delete_ok', [f.name]));
          await refreshFiles(false, true);
        } else {
          showToast((data && data.error) || notWritten('delete'));
        }
      });
  }

  async function restoreTrashPatch(f) {
    const { status, data } = await api('POST', '/api/files/restore', { path: f.rel });
    if (status === 200 && data.ok) {
      showToast(t('web.files_restore_ok', [data.name || f.name]));
      state.files.selectedRel = '';
      await Promise.all([refreshFiles(false, true), refreshPatches()]);
    } else {
      showToast((data && data.error) || notWritten('restore'));
    }
  }

  async function importCardFile(f, force = false) {
    const { status, data } = await api('POST', '/api/cards/import', { path: f.rel, force });
    if (status === 409 && data.unsaved) {
      openConfirm(t('web.unsaved_title'), t('web.unsaved_load'), t('web.files_import_card'),
        () => importCardFile(f, true));
      return;
    }
    if (status === 200 && data.ok) {
      showToast(t('web.files_upload_imported', [data.patchName || f.name]));
      refreshPatches();
    } else if (data && data.newer) {
      showToast(t('web.files_card_newer'));
    } else {
      showToast((data && data.error) || 'Import failed');
    }
  }

  // --- Topbar Patch Browser Popover (PC) / Bottom Sheet (Mobile) (v0.99.1.3) ---

  const pbState = { open: false, cat: 'ALL', q: '' };

  async function auditionPatchIndex(targetIdx) {
    if (state.auditionState !== 'idle' && state.auditionIndex === targetIdx) {
      setAuditionUi('idle', -1);
      await api('POST', '/api/patches/audition/stop', undefined, 1);
      return;
    }
    setAuditionUi('loading', targetIdx);
    const entry = state.patches.find((x) => x.index === targetIdx);
    const { status, data } = await api('POST', `/api/patches/${targetIdx}/audition`, { file: (entry && entry.file) || '' }, 1);
    if (status === 200 && data && data.ok) {
      if (state.auditionIndex === targetIdx && data.status === 'playing') {
        setAuditionUi('playing', targetIdx);
      }
    } else {
      if (state.auditionIndex === targetIdx) setAuditionUi('idle', -1);
      showToast(t('web.audition_failed', [(data && data.error) || status || 'error']));
    }
  }

  function updatePatchBrowserAuditionUi() {
    if (!pbState.open) return;
    const cur = state.live ? state.live.patchIndex : -1;
    const audIdx = state.auditionState !== 'idle' ? state.auditionIndex : -1;
    document.querySelectorAll('#pbList .pb-row').forEach((row) => {
      const idx = Number(row.dataset.idx);
      row.classList.toggle('playing', idx === cur);
      const ab = row.querySelector('.pb-aud-btn');
      if (ab) {
        const isAud = idx === audIdx;
        ab.classList.toggle('loading', isAud && state.auditionState === 'loading');
        ab.classList.toggle('playing', isAud && state.auditionState === 'playing');
        ab.textContent = !isAud ? '▶' : (state.auditionState === 'loading' ? '…' : '■');
      }
    });
  }

  function renderPatchBrowser() {
    if (!pbState.open) return;
    const catsWrap = $('pbCats');
    const listWrap = $('pbList');
    catsWrap.innerHTML = '';
    listWrap.innerHTML = '';

    const favCount = state.patches.filter((p) => p.favorite).length;
    const catCounts = {};
    state.patches.forEach((p) => { const c = p.category || ''; if (c) catCounts[c] = (catCounts[c] || 0) + 1; });
    const cats = [['ALL', t('web.pb_all'), state.patches.length], ['FAV', t('web.pb_fav'), favCount]];
    (state.categories || []).forEach((c) => { if (catCounts[c]) cats.push([c, c, catCounts[c]]); });

    cats.forEach(([key, lbl, cnt]) => {
      const b = document.createElement('button');
      b.type = 'button';
      b.className = 'pb-cat-pill' + (pbState.cat === key ? ' active' : '') + (key === 'FAV' ? ' fav' : '');
      b.textContent = `${lbl} ${cnt}`;
      b.onclick = () => { pbState.cat = key; renderPatchBrowser(); };
      catsWrap.appendChild(b);
    });
    requestAnimationFrame(() => updateScrollHint('pbCatsWrap', 'pbCats'));

    // v0.99.6: every word must match; a #word matches the start of a tag.
    const words = pbState.q.trim().toLowerCase().split(/\s+/).filter((w) => w && w !== '#');
    let list = state.patches.filter((p) => {
      if (pbState.cat === 'FAV' && !p.favorite) return false;
      if (pbState.cat !== 'ALL' && pbState.cat !== 'FAV' && p.category !== pbState.cat) return false;
      if (words.length > 0) {
        const tags = (p.tags || []).map((tg) => tg.toLowerCase());
        const hay = `${p.name} ${p.category || ''} ${tags.join(' ')} ${p.author || ''}`.toLowerCase();
        for (const w of words) {
          if (w.startsWith('#') ? !tags.some((tg) => tg.startsWith(w.slice(1))) : !hay.includes(w)) return false;
        }
      }
      return true;
    });
    // Sort favorites ★ to the top, then by name!
    list.sort((a, b) => (Number(!!b.favorite) - Number(!!a.favorite)) || a.name.localeCompare(b.name));
    $('pbCount').textContent = `${list.length} / ${state.patches.length}`;

    if (list.length === 0) {
      const empty = document.createElement('div');
      empty.className = 'pb-empty';
      empty.textContent = t('web.pb_empty');
      listWrap.appendChild(empty);
      return;
    }

    const curIdx = state.live ? state.live.patchIndex : -1;
    const audIdx = state.auditionState !== 'idle' ? state.auditionIndex : -1;
    list.forEach((p) => {
      const row = document.createElement('div');
      row.className = 'pb-row' + (p.index === curIdx ? ' playing' : '');
      row.dataset.idx = String(p.index);

      const fav = document.createElement('span');
      fav.className = 'pb-star' + (p.favorite ? ' on' : '');
      fav.textContent = p.favorite ? '★' : '';

      const info = document.createElement('div');
      info.className = 'pb-row-info';
      const nm = document.createElement('div');
      nm.className = 'pb-row-name';
      nm.textContent = p.name;
      const meta = document.createElement('div');
      meta.className = 'pb-row-meta';
      const modesStr = (p.modes || []).filter((_, i) => p.enabled && p.enabled[i]).join(' + ');
      meta.textContent = [p.category, modesStr].filter(Boolean).join(' · ');
      info.append(nm, meta);

      const aud = document.createElement('button');
      aud.type = 'button';
      const isAud = p.index === audIdx;
      aud.className = 'pb-aud-btn' + (isAud ? (' ' + state.auditionState) : '');
      aud.textContent = !isAud ? '▶' : (state.auditionState === 'loading' ? '…' : '■');
      aud.title = t('web.audition');
      aud.onclick = (ev) => {
        ev.stopPropagation();
        auditionPatchIndex(p.index);
      };

      row.append(fav, info, aud);
      row.onclick = () => switchToPatchWithUnsavedCheck(p.index, p.name, p.file);
      listWrap.appendChild(row);
    });
  }

  function positionPatchBrowser() {
    const panel = $('patchBrowserPanel');
    const isMob = window.innerWidth < 1024;
    panel.classList.toggle('mobile-sheet', isMob);
    if (isMob) {
      panel.style.left = '';
      panel.style.top = '';
    } else {
      const btn = $('curPatchBtn');
      const r = btn ? btn.getBoundingClientRect() : { left: 260, bottom: 52, width: 220 };
      const w = 420;
      const left = Math.max(12, Math.min(window.innerWidth - w - 12, r.left + r.width / 2 - w / 2));
      panel.style.left = `${Math.round(left)}px`;
      panel.style.top = `${Math.round(r.bottom + 6)}px`;
    }
  }

  async function openPatchBrowser() {
    if (pbState.open) { closePatchBrowser(); return; }
    pbState.open = true;
    $('curPatchBtn').setAttribute('aria-expanded', 'true');
    $('phonePatchBtn').setAttribute('aria-expanded', 'true');
    $('pbSearchIn').value = pbState.q;
    $('patchBrowserBg').classList.remove('hidden');
    positionPatchBrowser();
    if (!state.patches || state.patches.length === 0) await refreshPatches();
    renderPatchBrowser();
    if (window.innerWidth >= 1024) setTimeout(() => $('pbSearchIn').focus(), 20);
  }

  function closePatchBrowser() {
    if (!pbState.open) return;
    pbState.open = false;
    $('patchBrowserBg').classList.add('hidden');
    $('curPatchBtn').setAttribute('aria-expanded', 'false');
    $('phonePatchBtn').setAttribute('aria-expanded', 'false');
    if (state.auditionState !== 'idle') {
      setAuditionUi('idle', -1);
      api('POST', '/api/patches/audition/stop', undefined, 1).catch(() => {});
    }
  }

  function openUnsavedChoice(onSwitchNow) {
    state.unsavedSwitchCb = onSwitchNow;
    $('unsavedModal').classList.remove('hidden');
  }

  function closeUnsavedChoice() {
    $('unsavedModal').classList.add('hidden');
    state.unsavedSwitchCb = null;
  }

  async function switchToPatchWithUnsavedCheck(idx, name, file = '') {
    const targetEntry = !file ? state.patches.find((x) => x.index === idx) : null;
    const targetFile = file || (targetEntry && targetEntry.file) || '';
    const doLoad = async (force) => {
      const resolved = targetFile ? state.patches.find((x) => x.file === targetFile) : null;
      const loadIdx = resolved ? resolved.index : idx;
      const loadName = (resolved && resolved.name) || name || '';
      const { status, data } = await api('POST', '/api/patches/load', { index: loadIdx, force, file: targetFile });
      if (status === 409 && data && data.unsaved) {
        openUnsavedChoice(() => doLoad(true));
        return;
      }
      if (data && data.ok) {
        closePatchBrowser();
        showToast(t('web.loaded_ok', [loadName]));
      } else {
        showToast((data && data.error) || 'Error');
      }
    };
    if (state.live && state.live.edited) {
      openUnsavedChoice(() => doLoad(true));
    } else {
      await doLoad(false);
    }
  }

  // --- Confirmation & Save Modals -------------------------------------------

  function openConfirm(title, body, okLabel, onOk, onCancel = null) {
    $('confirmTitle').textContent = title;
    $('confirmBody').textContent = body;
    $('confirmOkBtn').textContent = okLabel || t('web.confirm');
    state.confirmCb = onOk;
    state.confirmCancelCb = onCancel;
    $('confirmModal').classList.remove('hidden');
  }

  function closeConfirm(runCancel = false) {
    $('confirmModal').classList.add('hidden');
    const cancelFn = runCancel ? state.confirmCancelCb : null;
    state.confirmCb = null;
    state.confirmCancelCb = null;
    if (cancelFn) cancelFn();
  }

  function updateSaveFavUi() {
    const btn = $('saveFavBtn');
    if (!btn) return;
    const on = !!state.saveFav;
    btn.classList.toggle('on', on);
    btn.setAttribute('aria-pressed', on ? 'true' : 'false');
    btn.textContent = on ? t('web.save_fav_on') : t('web.save_fav_off');
  }

  function openSaveModal(onSavedCb = null) {
    const lv = state.live || {};
    const canOver = (lv.patchIndex >= 0) && !lv.factory;
    state.saveOverwrite = canOver;
    state.saveFile = lv.patchFile || '';  // v0.99.29 (R4): the patch this form is about
    state.onSaveDone = typeof onSavedCb === 'function' ? onSavedCb : null;
    const curEntry = (lv.patchIndex >= 0) ? state.patches.find((x) => x.index === lv.patchIndex) : null;
    state.saveFav = typeof lv.favorite === 'boolean' ? lv.favorite : !!(curEntry && curEntry.favorite);
    // v0.99.34: a patch without a file yet (RAND, a card) keeps its name; an empty one asks for one.
    $('saveNameIn').value = (lv.patchIndex >= 0 || lv.patchName !== 'INIT') ? (lv.patchName || '') : '';
    $('saveCatSel').value = lv.category || (curEntry && curEntry.category) || '';
    $('saveAuthorIn').value = lv.patchAuthor || (curEntry && curEntry.author) || lv.author || '';
    $('saveTagsIn').value = (lv.tags || (curEntry && curEntry.tags) || []).join(', ');
    $('saveError').classList.add('hidden');
    updateByteCount($('saveNameIn'), $('saveNameBytes'));
    updateSaveModeUi(canOver, lv.factory);
    updateSaveFavUi();
    $('saveModal').classList.remove('hidden');
    $('saveNameIn').focus();
  }

  function closeSaveModal() {
    $('saveModal').classList.add('hidden');
    state.onSaveDone = null;
  }

  function updateSaveModeUi(canOver, isFactory) {
    $('saveModeOver').disabled = !canOver;
    $('saveModeOver').classList.toggle('pri', state.saveOverwrite);
    $('saveModeAs').classList.toggle('pri', !state.saveOverwrite);
    if (!canOver) {
      $('saveModeNote').textContent = isFactory ? t('web.factory_no_over') : t('web.unsaved_no_over');
    } else {
      $('saveModeNote').textContent = '';
    }
  }

  async function doSave(replace = false) {
    const name = $('saveNameIn').value.trim();
    const category = $('saveCatSel').value;
    const author = $('saveAuthorIn').value.trim();
    const rawTags = $('saveTagsIn').value.split(/[,\s]+/).map((s) => s.trim().toLowerCase().replace(/^#/, '')).filter(Boolean);
    const { status, data } = await api('POST', '/api/patches/save', {
      name, category, author, tags: rawTags, overwrite: state.saveOverwrite, replace,
      favorite: state.saveFav ? 1 : 2, file: state.saveFile || '',
    });
    if (status === 409 && data.exists) {
      openConfirm(t('web.replace_title'), t('web.replace_body', [data.file || name]), t('web.overwrite'), () => doSave(true));
      return;
    }
    if (status !== 200 || !data.ok) {
      hideToast();
      $('saveError').textContent = data.error || notWritten('save');
      $('saveError').classList.remove('hidden');
      return;
    }
    $('saveModal').classList.add('hidden');
    showToast(t('web.saved_ok', [data.name || name]));
    const doneCb = state.onSaveDone;
    state.onSaveDone = null;
    await refreshPatches();
    if (doneCb) await doneCb();
  }

  // --- Wire Events ----------------------------------------------------------

  function wireEvents() {
    // PIN input keyboard ergonomics
    const digits = Array.from(document.querySelectorAll('.pin-digit'));
    digits.forEach((el, idx) => {
      el.addEventListener('input', () => {
        el.value = el.value.replace(/[^0-9]/g, '').slice(-1);
        if (el.value && idx < digits.length - 1) digits[idx + 1].focus();
        if (readPin().length === 6) submitPin();
      });
      el.addEventListener('keydown', (e) => {
        if (e.key === 'Backspace' && !el.value && idx > 0) digits[idx - 1].focus();
        if (e.key === 'Enter') submitPin();
      });
      el.addEventListener('paste', (e) => {
        e.preventDefault();
        const pasted = (e.clipboardData.getData('text') || '').replace(/[^0-9]/g, '').slice(0, 6);
        pasted.split('').forEach((ch, k) => { if (digits[k]) digits[k].value = ch; });
        if (pasted.length === 6) submitPin();
      });
    });
    $('loginBtn').onclick = submitPin;

    // Language & Theme switchers
    $('langSel').onchange = (e) => loadLanguage(e.target.value);
    $('loginLangSel').onchange = (e) => loadLanguage(e.target.value);
    const syncThemeSelects = () => {
      if (!window.OGTheme) return;
      const pref = window.OGTheme.preference();
      if ($('themeSel')) $('themeSel').value = pref;
      if ($('loginThemeSel')) $('loginThemeSel').value = pref;
    };
    const onThemePick = (e) => {
      if (!window.OGTheme) return;
      window.OGTheme.setPreference(e.target.value, { force: true });
      syncThemeSelects();
    };
    if ($('themeSel')) $('themeSel').onchange = onThemePick;
    if ($('loginThemeSel')) $('loginThemeSel').onchange = onThemePick;
    if (window.OGTheme) {
      syncThemeSelects();
      window.OGTheme.onChange(() => {
        syncThemeSelects();
        if (state.tab === 'files') renderFileInspector();
      });
    }

    // Logout
    $('logoutBtn').onclick = async () => {
      await api('POST', '/api/auth/logout');
      showLogin();
    };

    // Nav tabs
    document.querySelectorAll('.nav-btn[data-tab], .pnav-btn').forEach((b) => {
      b.onclick = () => switchTab(b.dataset.tab);
    });

    // Step prev / next patch
    const stepPatch = async (dir, force = false) => {
      const { status, data } = await api('POST', '/api/patches/step', { dir, force });
      if (status === 409 && data.unsaved) {
        openUnsavedChoice(() => stepPatch(dir, true));
      }
    };
    $('prevPatchBtn').onclick = () => stepPatch(-1);
    $('nextPatchBtn').onclick = () => stepPatch(1);
    $('phonePrevBtn').onclick = () => stepPatch(-1);
    $('phoneNextBtn').onclick = () => stepPatch(1);

    // Topbar Patch Browser trigger & controls (v0.99.1.3)
    $('curPatchBtn').onclick = (e) => { e.stopPropagation(); openPatchBrowser(); };
    $('phonePatchBtn').onclick = (e) => { e.stopPropagation(); openPatchBrowser(); };
    $('pbCloseBtn').onclick = closePatchBrowser;
    $('pbCats').addEventListener('scroll', () => updateScrollHint('pbCatsWrap', 'pbCats'), { passive: true });
    $('patchBrowserBg').addEventListener('click', (e) => { if (e.target === $('patchBrowserBg')) closePatchBrowser(); });
    $('pbSearchIn').oninput = (e) => { pbState.q = e.target.value; renderPatchBrowser(); };
    attachTagSuggest($('pbSearchIn'), $('pbTagSugg'), 'search', () => { pbState.q = $('pbSearchIn').value; renderPatchBrowser(); });
    attachTagSuggest($('saveTagsIn'), $('saveTagSugg'), 'list', () => {});
    window.addEventListener('resize', () => { if (pbState.open) positionPatchBrowser(); });
    window.addEventListener('keydown', (e) => {
      if (e.key === 'Escape') {
        if (!$('saveModal').classList.contains('hidden')) closeSaveModal();
        else if (!$('unsavedModal').classList.contains('hidden')) closeUnsavedChoice();
        else if (pbState.open) closePatchBrowser();
      }
    });

    // 3-Way Unsaved Changes Modal
    $('unsavedSaveBtn').onclick = () => {
      const cb = state.unsavedSwitchCb;
      closeUnsavedChoice();
      openSaveModal(cb);
    };
    $('unsavedDiscardBtn').onclick = async () => {
      const cb = state.unsavedSwitchCb;
      closeUnsavedChoice();
      if (cb) await cb();
    };
    $('unsavedCancelBtn').onclick = closeUnsavedChoice;
    $('unsavedModal').addEventListener('click', (e) => { if (e.target === $('unsavedModal')) closeUnsavedChoice(); });

    // SAVE Favorite ★ toggle
    $('saveFavBtn').onclick = () => {
      state.saveFav = !state.saveFav;
      updateSaveFavUi();
    };

    // New INIT patch
    const doNew = async (force = false) => {
      const { status, data } = await api('POST', '/api/patches/new', { force });
      if (status === 409 && data.unsaved) {
        openConfirm(t('web.unsaved_title'), t('web.unsaved_new'), '+ NEW', () => doNew(true));
      } else if (data.ok) {
        showToast(t('web.new_ok'));
      } else {
        showToast(data.error || 'Error');
      }
    };
    $('newTopBtn').onclick = () => doNew(false);
    $('phoneNewBtn').onclick = () => doNew(false);

    // v0.99.28: Random patch & 8-step undo history
    const doRandom = async (force = false) => {
      const { status, data } = await api('POST', '/api/patches/random', { force });
      if (status === 409 && data.unsaved) {
        openConfirm(t('web.unsaved_title'), t('web.unsaved_rand'), t('web.rand_btn'), () => doRandom(true));
      } else if (data.ok) {
        showToast(t('web.rand_ok', [data.name || 'Rand']));
      } else {
        showToast(data.error || 'Error');
      }
    };
    const doUndoRandom = async (force = false) => {
      const { status, data } = await api('POST', '/api/patches/random_undo', { force });
      if (status === 409 && data.unsaved) {  // v0.99.29 (R2)
        openConfirm(t('web.unsaved_title'), t('web.unsaved_undo'), 'UNDO', () => doUndoRandom(true));
      } else if (data.ok) {
        showToast(t('web.rand_undo_ok', [data.name || '']));
      } else {
        showToast(status === 400 ? t('web.rand_undo_empty') : (data.error || 'Error'));
      }
    };
    if ($('randTopBtn')) $('randTopBtn').onclick = () => doRandom(false);
    if ($('phoneRandBtn')) $('phoneRandBtn').onclick = () => doRandom(false);
    if ($('undoRandTopBtn')) $('undoRandTopBtn').onclick = () => doUndoRandom();
    if ($('phoneUndoRandBtn')) $('phoneUndoRandBtn').onclick = () => doUndoRandom();

    // Save modal
    $('saveTopBtn').onclick = () => openSaveModal(null);
    $('saveModalClose').onclick = closeSaveModal;
    $('saveCancelBtn').onclick = closeSaveModal;
    $('saveModal').addEventListener('click', (e) => { if (e.target === $('saveModal')) closeSaveModal(); });
    $('saveModeOver').onclick = () => { state.saveOverwrite = true; updateSaveModeUi(true, false); };
    $('saveModeAs').onclick = () => { state.saveOverwrite = false; updateSaveModeUi(!$('saveModeOver').disabled, state.live?.factory); };
    $('saveNameIn').oninput = () => updateByteCount($('saveNameIn'), $('saveNameBytes'));
    $('saveConfirmBtn').onclick = () => doSave(false);

    // Confirm modal
    $('confirmCancelBtn').onclick = () => closeConfirm(true);
    $('confirmOkBtn').onclick = () => { const fn = state.confirmCb; closeConfirm(false); if (fn) fn(); };

    // Search & filters
    $('searchInput').oninput = (e) => { state.search = e.target.value; renderPatchList(); };
    $('sortSel').onchange = (e) => { state.sort = e.target.value; renderPatchList(); };
    $('filterMode').onchange = (e) => { state.fMode = e.target.value; populateFilterDropdowns(); renderPatchList(); };
    $('filterPoly').onchange = (e) => { state.fPoly = e.target.value; populateFilterDropdowns(); renderPatchList(); };
    $('filterMat').onchange = (e) => { state.fMat = e.target.value; populateFilterDropdowns(); renderPatchList(); };
    $('filterSensor').onchange = (e) => { state.fSensor = e.target.value; populateFilterDropdowns(); renderPatchList(); };
    $('filterTag').onchange = (e) => { state.fTag = e.target.value; populateFilterDropdowns(); renderPatchList(); };
    $('clearFiltersBtn').onclick = () => {
      state.fMode = state.fPoly = state.fMat = state.fSensor = state.fTag = '';
      populateFilterDropdowns();
      renderPatchList();
    };

    // Inspector actions
    $('inspCloseMobile').onclick = () => $('patchInspector').classList.add('hidden-mobile');
    $('editName').oninput = () => updateByteCount($('editName'), $('nameBytes'));
    $('inspFavBtn').onclick = async () => {
      const p = state.patches.find((x) => x.index === state.selectedIdx);
      if (!p) return;
      await api('POST', `/api/patches/${p.index}/favorite`, { favorite: !p.favorite, file: p.file });
      refreshPatches();
    };

    const addTag = () => {
      const val = $('newTagInput').value.trim().toLowerCase().replace(/^#/, '');
      if (!val || state.editTags.length >= 8) return;
      if (!/^[a-z0-9-]{1,16}$/.test(val)) {
        showToast('Tag: a-z, 0-9, - (1..16)');
        return;
      }
      if (!state.editTags.includes(val)) state.editTags.push(val);
      $('newTagInput').value = '';
      renderEditTags(false);
    };
    $('addTagBtn').onclick = addTag;
    attachTagSuggest($('newTagInput'), $('newTagSugg'), 'single', (tg) => { $('newTagInput').value = tg; addTag(); });
    $('newTagInput').onkeydown = (e) => { if (e.key === 'Enter') { e.preventDefault(); addTag(); } };

    const doLoadSelected = async (force = false, targetFile = '') => {
      const p = targetFile ? state.patches.find((x) => x.file === targetFile) : state.patches.find((x) => x.index === state.selectedIdx);
      if (!p) return;
      const { status, data } = await api('POST', '/api/patches/load', { index: p.index, force, file: p.file });
      if (status === 409 && data.unsaved) {
        openUnsavedChoice(() => doLoadSelected(true, p.file));
      } else if (data.ok) {
        showToast(t('web.loaded_ok', [p.name]));
      } else {
        showToast(data.error || 'Error');
      }
    };
    $('loadBtn').onclick = () => doLoadSelected(false);

    $('auditionBtn').onclick = async () => {
      const p = state.patches.find((x) => x.index === state.selectedIdx);
      if (!p) return;
      await auditionPatchIndex(p.index);
    };

    $('saveMetaBtn').onclick = async () => {
      const p = state.patches.find((x) => x.index === state.selectedIdx);
      if (!p || p.factory) return;
      const { status, data } = await api('POST', `/api/patches/${p.index}/meta`, {
        name: $('editName').value.trim(),
        category: $('editCategory').value,
        author: $('editAuthor').value.trim(),
        tags: state.editTags,
        file: p.file,
      });
      if (status === 200 && data.ok) {
        showToast(t('web.meta_ok', [data.name]));
        await refreshPatches();
      } else {
        showToast(data.error || 'Error');
      }
    };

    $('dupBtn').onclick = async () => {
      const p = state.patches.find((x) => x.index === state.selectedIdx);
      if (!p) return;
      const { status, data } = await api('POST', `/api/patches/${p.index}/duplicate`, { file: p.file });
      if (status === 200 && data.ok) {
        showToast(t('web.dup_ok', [data.name]));
        await refreshPatches(data.file);
      } else {
        showToast(data.error || notWritten('copy'));
      }
    };

    $('dlBtn').onclick = () => {
      const p = state.patches.find((x) => x.index === state.selectedIdx);
      if (!p) return;
      window.location.href = `/api/patches/${p.index}/download?file=${encodeURIComponent(p.file)}`;
    };

    $('delBtn').onclick = () => {
      const p = state.patches.find((x) => x.index === state.selectedIdx);
      if (!p || p.factory) return;
      const isPlaying = state.live && state.live.patchIndex === p.index;
      const msg = isPlaying ? t('web.delete_body_playing', [p.name]) : t('web.delete_body', [p.name]);
      openConfirm(t('web.delete_title'), msg, t('web.delete'), async () => {
        const { status, data } = await api('DELETE', `/api/patches/${p.index}?file=${encodeURIComponent(p.file)}`);
        if (status === 200 && data.ok) {
          showToast(t('web.del_ok', [p.name]));
          $('patchInspector').classList.add('hidden-mobile');
          state.selectedIdx = -1;
          await refreshPatches();
        } else {
          showToast(data.error || notWritten('delete'));
        }
      });
    };

    // FILES tab events (v0.99.0.1)
    const pickInput = $('fileUploadInput');
    $('filePickBtn').onclick = () => pickInput.click();
    $('filePickPhoneBtn').onclick = () => pickInput.click();
    pickInput.onchange = () => {
      if (pickInput.files && pickInput.files.length > 0) {
        uploadFiles(pickInput.files);
      }
      pickInput.value = '';
    };

    const dropZone = $('fileDropZone');
    ['dragenter', 'dragover'].forEach((evName) => {
      dropZone.addEventListener(evName, (ev) => {
        ev.preventDefault();
        dropZone.classList.add('dragover');
      });
    });
    ['dragleave', 'drop'].forEach((evName) => {
      dropZone.addEventListener(evName, (ev) => {
        ev.preventDefault();
        dropZone.classList.remove('dragover');
      });
    });
    dropZone.addEventListener('drop', (ev) => {
      if (ev.dataTransfer && ev.dataTransfer.files && ev.dataTransfer.files.length > 0) {
        uploadFiles(ev.dataTransfer.files);
      }
    });

    $('fileSubFilter').onchange = (e) => {
      state.files.sub = e.target.value;
      refreshFiles(false, false);
    };
    $('fileSearchInput').oninput = (e) => {
      state.files.q = e.target.value.trim();
      clearTimeout(state.files.searchTimer);
      state.files.searchTimer = setTimeout(() => refreshFiles(false, false), 180);
    };
    $('fileSortSel').onchange = (e) => {
      state.files.sort = e.target.value;
      refreshFiles(false, false);
    };
    $('fileRefreshBtn').onclick = () => refreshFiles(false, true);
    $('folderPills').addEventListener('scroll', () => updateScrollHint('folderPillsWrap', 'folderPills'), { passive: true });
    $('filesToolbar').addEventListener('scroll', () => updateScrollHint('filesToolbarWrap', 'filesToolbar'), { passive: true });
    window.addEventListener('resize', updateFileScrollHints);

    $('fileDlBtn').onclick = () => {
      const f = currentFileItem();
      if (f) downloadFile(f.rel);
    };
    $('fileActionBtn').onclick = () => {
      const f = currentFileItem();
      if (!f) return;
      if (f.kind === 'wav') toggleAudioPreview(f.rel);
      else if (f.kind === 'card') importCardFile(f, false);
      else if (f.kind === 'trash_patch') restoreTrashPatch(f);
    };
    $('fileRenameBtn').onclick = () => openRenameModal(currentFileItem());
    $('fileDelBtn').onclick = () => confirmDeleteFile(currentFileItem());

    $('fileMoveBtn').onclick = () => openMoveModal(currentFileItem());  // v0.99.8
    $('moveModalClose').onclick = closeMoveModal;
    $('moveCancelBtn').onclick = closeMoveModal;
    $('moveOkBtn').onclick = submitMove;
    $('missingBtn').onclick = openMissingModal;
    $('phoneMissingBtn').onclick = openMissingModal;
    $('missingClose').onclick = closeMissingModal;
    $('missingDoneBtn').onclick = closeMissingModal;
    $('renameModalClose').onclick = closeRenameModal;
    $('renameCancelBtn').onclick = closeRenameModal;
    $('renameOkBtn').onclick = submitRename;
    $('renameInput').addEventListener('keydown', (e) => {
      if (e.key === 'Enter') submitRename();
      if (e.key === 'Escape') closeRenameModal();
    });

    const audio = $('fileAudio');
    audio.addEventListener('timeupdate', () => {
      const rel = state.files.playingRel;
      if (!rel) return;
      const peaks = state.files.peaksCache.get(rel);
      if (!peaks) return;
      const prog = getAudioProgress(rel);
      if (state.files.selectedRel === rel) {
        drawWaveform($('fileWaveCanvas'), peaks, prog);
        const mcv = document.querySelector('#fileList .frow.sel .mobile-wave-canvas');
        if (mcv) drawWaveform(mcv, peaks, prog);
      }
    });
    audio.addEventListener('ended', () => stopAudioPreview());
    audio.addEventListener('error', () => stopAudioPreview());

    // v0.99.1.2: Topbar & Mobile TEMPO popover + TAP tempo
    let tapTimes = [];
    const sendBpm = async (bpm) => {
      const v = Math.max(40, Math.min(300, Math.round(Number(bpm) * 10) / 10));
      if (!Number.isFinite(v)) return;
      $('statTempo').textContent = `♩${v.toFixed(1)}`;
      const ptb = $('phoneTempoBtn');
      if (ptb) ptb.textContent = `♩${Math.round(v)}`;
      const tin = $('tempoInput');
      if (tin && document.activeElement !== tin) tin.value = v.toFixed(1);
      if (state.live) state.live.tempo = v;
      if (window.OGPanel && window.OGPanel.setTempo) {
        window.OGPanel.setTempo(v);
      } else {
        await api('POST', '/api/panel/batch', { clientId: 'topbar', seq: 0, commit: true, edits: [{ t: 'bpm', v }] }, 0);
      }
    };
    const toggleTempoPop = (anchorEl) => {
      const pop = $('tempoPopover');
      if (!pop) return;
      const open = pop.classList.contains('hidden');
      if (open) {
        const cur = Number((state.live && state.live.tempo) || 120);
        $('tempoInput').value = cur.toFixed(1);
        $('tempoTapBtn').textContent = t('web.panel_tap');
        pop.classList.toggle('mobile-float', anchorEl === $('phoneTempoBtn'));
        pop.classList.remove('hidden');
        $('tempoInput').focus();
        $('tempoInput').select();
      } else {
        pop.classList.add('hidden');
      }
    };
    const statT = $('statTempo');
    if (statT) {
      statT.title = t('web.panel_tempo_edit');
      statT.onclick = (e) => { e.stopPropagation(); toggleTempoPop(statT); };
    }
    const phoneT = $('phoneTempoBtn');
    if (phoneT) {
      phoneT.onclick = (e) => { e.stopPropagation(); toggleTempoPop(phoneT); };
    }
    const tMinus = $('tempoMinusBtn'), tPlus = $('tempoPlusBtn'), tTap = $('tempoTapBtn'), tOk = $('tempoApplyBtn'), tIn = $('tempoInput');
    if (tMinus) tMinus.onclick = () => sendBpm((Number(tIn.value) || 120) - 1);
    if (tPlus) tPlus.onclick = () => sendBpm((Number(tIn.value) || 120) + 1);
    if (tOk) tOk.onclick = () => { sendBpm(Number(tIn.value)); $('tempoPopover').classList.add('hidden'); };
    if (tIn) {
      tIn.addEventListener('keydown', (e) => {
        if (e.key === 'Enter') { sendBpm(Number(tIn.value)); $('tempoPopover').classList.add('hidden'); }
        if (e.key === 'Escape') $('tempoPopover').classList.add('hidden');
      });
    }
    if (tTap) {
      tTap.onclick = () => {
        const now = performance.now();
        if (tapTimes.length && now - tapTimes[tapTimes.length - 1] > 2000) tapTimes = [];
        tapTimes.push(now);
        if (tapTimes.length > 4) tapTimes.shift();
        if (tapTimes.length >= 2) {
          const avg = (tapTimes[tapTimes.length - 1] - tapTimes[0]) / (tapTimes.length - 1);
          if (avg > 0) sendBpm(60000 / avg);
        }
      };
    }
    document.addEventListener('click', (e) => {
      const pop = $('tempoPopover');
      if (!pop || pop.classList.contains('hidden')) return;
      if (!pop.contains(e.target) && e.target !== $('statTempo') && e.target !== $('phoneTempoBtn')) {
        pop.classList.add('hidden');
      }
    });
  }

  // --- PC Mouse Horizontal Scroll (wheel + drag-to-scroll without click misfire) ---
  function initMouseHScroll() {
    const SEL = '.pb-cats, .cat-pills-mobile, .folder-pills, .files-toolbar, .knobs-pills, .perf-tabs, .expand-group-tabs, .mat-folders, .hscroll-x';
    const findScrollable = (target) => {
      if (!target || typeof target.closest !== 'function') return null;
      let el = target.closest(SEL);
      while (el) {
        if (el.scrollWidth > el.clientWidth + 1) return el;
        el = el.parentElement ? el.parentElement.closest(SEL) : null;
      }
      return null;
    };

    document.addEventListener('wheel', (e) => {
      const el = findScrollable(e.target);
      if (!el) return;
      if (Math.abs(e.deltaY) >= Math.abs(e.deltaX) && e.deltaY !== 0) {
        const step = e.deltaMode === 1 ? e.deltaY * 28 : e.deltaY;
        const prev = el.scrollLeft;
        el.scrollLeft += step;
        if (el.scrollLeft !== prev || e.deltaY !== 0) e.preventDefault();
      }
    }, { passive: false });

    let drag = null;
    let suppressClickUntil = 0;

    document.addEventListener('pointerdown', (e) => {
      suppressClickUntil = 0;
      if (e.pointerType !== 'mouse' || e.button !== 0) return;
      if (e.target && typeof e.target.closest === 'function' && e.target.closest('input, select, textarea')) return;
      const el = findScrollable(e.target);
      if (!el) return;
      drag = { el, startX: e.clientX, startScroll: el.scrollLeft, moved: false };
    });

    window.addEventListener('pointermove', (e) => {
      if (!drag) return;
      const dx = e.clientX - drag.startX;
      if (!drag.moved && Math.abs(dx) >= 5) {
        drag.moved = true;
        drag.el.classList.add('hscroll-dragging');
      }
      if (drag.moved) {
        e.preventDefault();
        drag.el.scrollLeft = drag.startScroll - dx;
      }
    });

    const endDrag = () => {
      if (!drag) return;
      const wasMoved = drag.moved;
      drag.el.classList.remove('hscroll-dragging');
      drag = null;
      if (wasMoved) suppressClickUntil = performance.now() + 260;
    };
    window.addEventListener('pointerup', endDrag);
    window.addEventListener('pointercancel', endDrag);

    window.addEventListener('click', (e) => {
      if (performance.now() < suppressClickUntil) {
        suppressClickUntil = 0;
        e.preventDefault();
        e.stopPropagation();
        e.stopImmediatePropagation();
      }
    }, true);
  }

  // --- Boot -----------------------------------------------------------------

  async function init() {
    window.OGApp = {
      openPatchBrowser,
      closePatchBrowser,
      openSaveModal,
      openUnsavedChoice,
      openWavesSlot: (slot) => {
        switchTab('waves');
        if (window.OGWaves && window.OGWaves.openSlot) window.OGWaves.openSlot(slot);
      },
      openEnv: (envId) => {
        if (window.OGEnv && window.OGEnv.openEnvelope) window.OGEnv.openEnvelope(envId);
        else switchTab('env');
      },
      openPaint: (slot) => {
        if (window.OGPaint && window.OGPaint.openSlot) window.OGPaint.selectSlotOnOpen(slot);
        switchTab('paint');
      },
      switchTab,
    };
    const sharedDeps = {
      api, t, showToast, updateScrollHint, openConfirm,
      getLang: () => state.lang,
      toggleAudioPreview,
      stopAudioPreview,
      getPlayingRel: () => state.files.playingRel,
    };
    if (window.OGPanel) window.OGPanel.init(sharedDeps);
    if (window.OGWaves) window.OGWaves.init(sharedDeps);
    if (window.OGEnv) window.OGEnv.init(sharedDeps);
    if (window.OGPaint) window.OGPaint.init(sharedDeps);
    if (window.OGKeys) window.OGKeys.init(sharedDeps);
    if (window.OGCurve) window.OGCurve.init(sharedDeps);
    wireEvents();
    $('updateReloadBtn').onclick = () => location.reload();
    window.addEventListener('pageshow', (e) => { if (e.persisted) checkDeviceUpdated(); });
    document.addEventListener('visibilitychange', () => { if (document.visibilityState === 'visible') checkDeviceUpdated(); });
    initMouseHScroll();
    try {
      const res = await fetch('/api/hello', { credentials: 'same-origin', cache: 'no-store' });
      state.hello = await res.json();
    } catch (_) {
      state.hello = { device: 'ORIGENESIS', authenticated: false, deviceLanguage: 'en' };
    }
    const dev = state.hello.device || 'Cardputer Zero';
    $('deviceName').textContent = dev;
    $('loginDevice').textContent = `${dev} · Web Editor v${state.hello.version || ''}`;
    if (state.hello.lanUrl) {
      const m = state.hello.lanUrl.match(/:(\d+)$/);
      if (m) $('navFoot').innerHTML = `LAN ONLY<br>:${m[1]}`;
    }

    if (window.OGTheme && state.hello.deviceTheme) {
      window.OGTheme.setDeviceTheme(state.hello.deviceTheme);
    }
    await loadLanguage(detectInitialLang(state.hello.deviceLanguage));
    if (state.hello.assets && PAGE_ASSETS && PAGE_ASSETS.indexOf('__OG') !== 0 && state.hello.assets !== PAGE_ASSETS) checkDeviceUpdated();
    if (state.hello.authenticated) {
      showApp();
    } else {
      showLogin();
    }
  }

  init();
})();
