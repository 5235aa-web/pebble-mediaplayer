/* ==========================================================================
   Pebble Media Player — Production Frontend Controller
   Dual-mode: Transparent WebView2 Host Overlay + Standalone Browser Preview
   ========================================================================== */

(() => {
  'use strict';

  const { t, pick, getLang, setLang } = window.PebbleI18n;
  const bridge = window.PebbleBridge;
  const isWebViewHost = bridge.isWebViewHost;

  // ------------------------------------------------------------------------
  // Theme & Appearance Presets
  // ------------------------------------------------------------------------
  const ACCENT_META = {
    gold: { rgb: [243, 184, 104] },
    green: { rgb: [99, 163, 76] },
    rose: { rgb: [204, 92, 132] },
    cobalt: { rgb: [93, 142, 214] },
    slate: { rgb: [143, 160, 184] }
  };

  const savedMode = localStorage.getItem('pebble.mode');
  const savedAccent = localStorage.getItem('pebble.accent');

  // ------------------------------------------------------------------------
  // Demo Fallback Catalog (Standalone Browser Preview Only)
  // ------------------------------------------------------------------------
  const DEMO_PLAYLIST = [
    {
      id: 'br2049',
      title: 'Blade.Runner.2049.2160p.UHD.HDR10.mkv',
      duration: 9792,
      meta: '4K · HEVC 10-bit · HDR10',
      hdr: '4K · HDR10',
      scene: 0,
      chapters: [
        { time: 0, label: 'Ch.01 · Baseline Test' },
        { time: 1320, label: 'Ch.02 · Sapper’s Farm' },
        { time: 2538, label: 'Ch.03 · LAPD Memory Lab' },
        { time: 4910, label: 'Ch.04 · Tears in Rain' },
        { time: 7240, label: 'Ch.05 · Sea Wall' }
      ]
    },
    {
      id: 'solaris',
      title: 'Solaris.Remastered.4K.DolbyVision.P8.mp4',
      duration: 5940,
      meta: '4K · DoVi P8 · 24fps',
      hdr: '4K · DoVi',
      scene: 1,
      chapters: [
        { time: 0, label: 'Ch.01 · Earth Departure' },
        { time: 1620, label: 'Ch.02 · Station Orbit' },
        { time: 3780, label: 'Ch.03 · Ocean Echo' }
      ]
    },
    {
      id: 'hdr-cal',
      title: 'Optical.Lab.BT2020.PQ.1000nits.Test.mkv',
      duration: 640,
      meta: '4K · PQ G2084 · 60fps',
      hdr: 'HDR10 · 60fps',
      scene: 2,
      chapters: [
        { time: 0, label: 'Ch.01 · Specular Sweep' },
        { time: 220, label: 'Ch.02 · Luminance Ramp' },
        { time: 440, label: 'Ch.03 · Shadow Roll-off' }
      ]
    }
  ];

  const DEFAULT_SUBTITLES = [
    { id: 'bilingual', label: { 'zh-CN': '中英双语特效字幕 (ASS)', en: 'Bilingual Styled (ASS)' }, meta: { 'zh-CN': 'libass · 默认', en: 'libass · Default' } },
    { id: 'zh', label: { 'zh-CN': '简体中文', en: 'Simplified Chinese' }, meta: { 'zh-CN': 'UTF-8', en: 'UTF-8' } },
    { id: 'en', label: { 'zh-CN': 'English (SDH)', en: 'English (SDH)' }, meta: { 'zh-CN': 'PGS', en: 'PGS' } },
    { id: 'off', label: { 'zh-CN': '关闭字幕', en: 'Disable Subtitles' }, meta: { 'zh-CN': 'Off', en: 'Off' } }
  ];

  const DEFAULT_AUDIO = [
    { id: 'atmos', label: { 'zh-CN': 'English · TrueHD Atmos 7.1', en: 'English · TrueHD Atmos 7.1' }, meta: { 'zh-CN': '48kHz · 24bit', en: '48kHz · 24bit' } },
    { id: 'dts', label: { 'zh-CN': 'English · DTS-HD MA 5.1', en: 'English · DTS-HD MA 5.1' }, meta: { 'zh-CN': '48kHz', en: '48kHz' } },
    { id: 'commentary', label: { 'zh-CN': '导演评论音轨', en: 'Director Commentary' }, meta: { 'zh-CN': 'AAC 2.0', en: 'AAC 2.0' } }
  ];

  const TONE_MAPS = [
    { id: 'spline', label: { 'zh-CN': 'libplacebo · Spline', en: 'libplacebo · Spline' }, meta: { 'zh-CN': '推荐', en: 'Auto Peak' } },
    { id: 'bt.2390', label: { 'zh-CN': 'ITU-R BT.2390 EETF', en: 'ITU-R BT.2390 EETF' }, meta: { 'zh-CN': 'Broadcast', en: 'Broadcast' } },
    { id: 'st2094-40', label: { 'zh-CN': 'SMPTE ST 2094-40', en: 'SMPTE ST 2094-40' }, meta: { 'zh-CN': 'HDR10+ Sim', en: 'HDR10+ Sim' } },
    { id: 'passthrough', label: { 'zh-CN': 'DXGI HDR10 直出 (G2084)', en: 'DXGI HDR10 Passthrough' }, meta: { 'zh-CN': 'Target Hint', en: 'G2084' } }
  ];

  const SPEEDS = [0.5, 0.75, 1.0, 1.25, 1.5, 2.0];

  // ------------------------------------------------------------------------
  // State Store
  // ------------------------------------------------------------------------
  const state = {
    mode: savedMode === 'day' ? 'day' : 'night',
    accent: ACCENT_META[savedAccent] ? savedAccent : 'gold',
    hasMedia: !isWebViewHost,
    playlist: isWebViewHost ? [] : DEMO_PLAYLIST,
    trackIndex: 0,
    chapters: isWebViewHost ? [] : DEMO_PLAYLIST[0].chapters,
    subtitles: isWebViewHost ? [] : DEFAULT_SUBTITLES,
    audioTracks: isWebViewHost ? [] : DEFAULT_AUDIO,
    playing: !isWebViewHost,
    currentTime: isWebViewHost ? 0 : 2538,
    duration: isWebViewHost ? 0 : DEMO_PLAYLIST[0].duration,
    buffered: 68,
    volume: (() => {
      const saved = Number(localStorage.getItem('pebble.volume'));
      return Number.isFinite(saved) && saved >= 0 && saved <= 200 ? Math.round(saved) : 100;
    })(),
    audioBoost: localStorage.getItem('pebble.audioBoost') === '1',
    rememberPosition: localStorage.getItem('pebble.rememberPos') !== '0',
    seekStepValue: (() => {
      const saved = Number(localStorage.getItem('pebble.seekStepVal'));
      return Number.isFinite(saved) && saved >= 1 && saved <= 3600 ? Math.round(saved) : 10;
    })(),
    seekStepUnit: localStorage.getItem('pebble.seekStepUnit') === 'frame' ? 'frame' : 'sec',
    muted: false,
    speedIndex: 2,
    remainingMode: false,
    pinned: false,
    maximized: false,
    fullscreen: false,
    subTrack: 'bilingual',
    subDelay: 0.0,
    subScale: 1.0,
    audioTrack: 'atmos',
    audioDelay: 0.0,
    toneMap: 'spline',
    iccAuto: false,
    videoPreset: 'cinema',
    hwdecMode: 'd3d11va,d3d11va-copy',
    deinterlace: 'auto',
    aspectMode: 'auto',
    rotation: 0,
    eqBright: 0,
    eqContrast: 0,
    eqSat: 0,
    eqGamma: 0,
    abMode: 'none',
    abA: null,
    abB: null,
    fps: '23.976',
    droppedFrames: 0,
    sceneIndex: 0,
    usingLocalVideo: false,
    themeStudioOpen: false,
    telemetryOpen: false,
    popoverOpen: false,
    popoverTab: 'sub',
    playlistOpen: false,
    paletteOpen: false,
    mountModalOpen: false,
    mount: {
      mounts: [],
      selectedId: localStorage.getItem('pebble.lastMountId') || '',
      currentPath: '/',
      lastPaths: {},
      entries: [],
      subtitleCount: 0,
      loading: false,
      error: '',
      view: 'browser',
      editingId: '',
      formProtocol: 'webdav',
      queueFolder: localStorage.getItem('pebble.mountQueueFolder') !== '0',
      activeReqId: '',
      activeTestReqId: '',
      reqSeq: 0,
      entryIndex: 0
    },
    debugHitTest: false,
    scrubbing: false
  };

  // ------------------------------------------------------------------------
  // DOM Elements
  // ------------------------------------------------------------------------
  const el = {
    body: document.body,
    hudRoot: document.getElementById('hud-root'),
    cinemaCanvas: document.getElementById('cinema-canvas'),
    localVideo: document.getElementById('local-video'),
    scrubCanvas: document.getElementById('scrub-canvas'),
    scrubPreview: document.getElementById('scrub-preview'),
    scrubTime: document.getElementById('scrub-time'),
    scrubChapter: document.getElementById('scrub-chapter'),
    scrubChapterInline: document.getElementById('scrub-chapter-inline'),
    mediaPill: document.getElementById('media-pill'),
    mediaTitle: document.getElementById('media-title'),
    mediaChapter: document.getElementById('media-chapter'),
    hdrLabel: document.getElementById('hdr-label'),
    btnMode: document.getElementById('btn-mode'),
    btnTheme: document.getElementById('btn-theme'),
    btnLang: document.getElementById('btn-lang'),
    themeStudio: document.getElementById('theme-studio'),
    btnTelemetry: document.getElementById('btn-telemetry'),
    telemetryCard: document.getElementById('telemetry-card'),
    teleDecoder: document.getElementById('tele-decoder'),
    teleStream: document.getElementById('tele-stream'),
    teleColorSpace: document.getElementById('tele-colorspace'),
    teleToneMap: document.getElementById('tele-tonemap'),
    teleFps: document.getElementById('tele-fps'),
    teleAudio: document.getElementById('tele-audio'),
    timelineShell: document.getElementById('timeline-shell'),
    timelineBuffered: document.getElementById('timeline-buffered'),
    timelineProgress: document.getElementById('timeline-progress'),
    timelineHoverGhost: document.getElementById('timeline-hover-ghost'),
    timelineThumb: document.getElementById('timeline-thumb'),
    timelineChapters: document.getElementById('timeline-chapters'),
    timelineAbRange: document.getElementById('timeline-ab-range'),
    ambientEdgeFill: document.getElementById('ambient-edge-fill'),
    btnPlay: document.getElementById('btn-play'),
    btnStop: document.getElementById('btn-stop'),
    btnMount: document.getElementById('btn-mount'),
    btnPrev: document.getElementById('btn-prev'),
    btnNext: document.getElementById('btn-next'),
    btnMute: document.getElementById('btn-mute'),
    btnBoost: document.getElementById('btn-boost'),
    volumeCapsule: document.getElementById('volume-capsule'),
    volumeTrack: document.getElementById('volume-track'),
    volumeFill: document.getElementById('volume-fill'),
    volumeVal: document.getElementById('volume-val'),
    btnTimeMode: document.getElementById('btn-time-mode'),
    timeCurrent: document.getElementById('time-current'),
    timeTotal: document.getElementById('time-total'),
    btnSpeed: document.getElementById('btn-speed'),
    btnAb: document.getElementById('btn-ab'),
    abLabel: document.getElementById('ab-label'),
    btnTracks: document.getElementById('btn-tracks'),
    trackPopover: document.getElementById('track-popover'),
    popoverBody: document.getElementById('popover-body'),
    btnPlaylist: document.getElementById('btn-playlist'),
    playlistDrawer: document.getElementById('playlist-drawer'),
    btnRememberPos: document.getElementById('btn-remember-pos'),
    btnClearPlaylist: document.getElementById('btn-clear-playlist'),
    btnClosePlaylist: document.getElementById('btn-close-playlist'),
    playlistItems: document.getElementById('playlist-items'),
    btnFullscreen: document.getElementById('btn-fullscreen'),
    btnPin: document.getElementById('btn-pin'),
    btnMin: document.getElementById('btn-min'),
    btnMax: document.getElementById('btn-max'),
    btnClose: document.getElementById('btn-close'),
    btnScene: document.getElementById('btn-scene'),
    btnHittest: document.getElementById('btn-hittest'),
    filePicker: document.getElementById('file-picker'),
    playBurst: document.getElementById('play-burst'),
    osdPill: document.getElementById('osd-pill'),
    osdText: document.getElementById('osd-text'),
    btnPaletteOpen: document.getElementById('btn-palette-open'),
    paletteBackdrop: document.getElementById('palette-backdrop'),
    paletteInput: document.getElementById('palette-input'),
    paletteList: document.getElementById('palette-list'),
    idleStageCue: document.getElementById('idle-stage-cue'),
    dropOverlay: document.getElementById('drop-overlay'),
    pebbleTip: document.getElementById('pebble-tip'),
    pebbleTipLabel: document.getElementById('pebble-tip-label'),
    pebbleTipKbd: document.getElementById('pebble-tip-kbd'),
    mountBackdrop: document.getElementById('mount-backdrop'),
    mountModal: document.getElementById('mount-modal'),
    btnMountClose: document.getElementById('btn-mount-close'),
    btnMountAdd: document.getElementById('btn-mount-add'),
    mountList: document.getElementById('mount-list'),
    mountUrlInput: document.getElementById('mount-url-input'),
    btnMountUrlGo: document.getElementById('btn-mount-url-go'),
    mountBrowserView: document.getElementById('mount-browser-view'),
    btnMountUp: document.getElementById('btn-mount-up'),
    mountBreadcrumbs: document.getElementById('mount-breadcrumbs'),
    btnMountRefresh: document.getElementById('btn-mount-refresh'),
    mountFilterInput: document.getElementById('mount-filter-input'),
    btnMountQueueFolder: document.getElementById('btn-mount-queue-folder'),
    mountBrowserMeta: document.getElementById('mount-browser-meta'),
    mountBrowserState: document.getElementById('mount-browser-state'),
    mountEntryList: document.getElementById('mount-entry-list'),
    mountFormView: document.getElementById('mount-form-view'),
    mountFormTitle: document.getElementById('mount-form-title'),
    mountProtoTabs: document.getElementById('mount-proto-tabs'),
    mfName: document.getElementById('mf-name'),
    mfUrl: document.getElementById('mf-url'),
    mfUrlLabel: document.getElementById('mf-url-label'),
    mfBasepath: document.getElementById('mf-basepath'),
    mfUa: document.getElementById('mf-ua'),
    mfUser: document.getElementById('mf-user'),
    mfPass: document.getElementById('mf-pass'),
    mfTokenField: document.getElementById('mf-token-field'),
    mfToken: document.getElementById('mf-token'),
    mfTlsRow: document.getElementById('mf-tls-row'),
    mfIgnoreTls: document.getElementById('mf-ignore-tls'),
    mfTestStatus: document.getElementById('mf-test-status'),
    btnMfTest: document.getElementById('btn-mf-test'),
    btnMfCancel: document.getElementById('btn-mf-cancel'),
    btnMfSave: document.getElementById('btn-mf-save')
  };

  if (isWebViewHost) {
    el.body.classList.add('webview-host');
  }

  // ------------------------------------------------------------------------
  // Utilities
  // ------------------------------------------------------------------------
  function clamp(v, min, max) {
    return Math.min(max, Math.max(min, v));
  }

  function formatTime(sec) {
    if (!Number.isFinite(sec) || sec < 0) return '00:00';
    const s = Math.floor(sec);
    const h = Math.floor(s / 3600);
    const m = Math.floor((s % 3600) / 60);
    const r = s % 60;
    const pad = (n) => String(n).padStart(2, '0');
    return h > 0 ? `${pad(h)}:${pad(m)}:${pad(r)}` : `${pad(m)}:${pad(r)}`;
  }

  function trackShortName(title) {
    return String(title || '').replace(/\.[^.]+$/, '').split('.')[0] || title;
  }

  function currentTrack() {
    return state.playlist[state.trackIndex] || null;
  }

  function chapterAt(timeSec) {
    if (state.usingLocalVideo) return t('chapter.local');
    if (!state.hasMedia) return t('media.emptyChapter');
    const chaps = state.chapters;
    if (!chaps || chaps.length === 0) return t('chapter.none');
    let matched = chaps[0]?.label || '';
    for (const ch of chaps) {
      if (timeSec >= ch.time) matched = ch.label;
    }
    return matched;
  }

  let osdTimer = null;
  function showOsd(text) {
    el.osdText.textContent = text;
    el.osdPill.classList.add('visible');
    clearTimeout(osdTimer);
    osdTimer = setTimeout(() => {
      el.osdPill.classList.remove('visible');
    }, 1150);
  }

  function triggerPlayBurst(playing) {
    el.playBurst.classList.remove('animate-play', 'animate-pause');
    void el.playBurst.offsetWidth;
    el.playBurst.classList.add(playing ? 'animate-play' : 'animate-pause');
  }

  // ------------------------------------------------------------------------
  // Language Switching System
  // ------------------------------------------------------------------------
  function applyLanguage(announce = false) {
    const lang = getLang();
    document.documentElement.lang = lang;
    document.title = t('app.title');

    el.btnLang.textContent = t('lang.badge');
    el.hudRoot.setAttribute('data-hittest-label', t('hud.hittestBanner'));
    el.teleFps.textContent = t('telemetry.fpsValue', {
      fps: state.fps,
      dropped: state.droppedFrames
    });

    document.querySelectorAll('[data-i18n]').forEach((node) => {
      node.textContent = t(node.dataset.i18n);
    });
    document.querySelectorAll('[data-i18n-tip]').forEach((node) => {
      node.setAttribute('data-tips', t(node.dataset.i18nTip));
    });
    document.querySelectorAll('[data-i18n-placeholder]').forEach((node) => {
      node.setAttribute('placeholder', t(node.dataset.i18nPlaceholder));
    });
    document.querySelectorAll('[data-i18n-aria]').forEach((node) => {
      node.setAttribute('aria-label', t(node.dataset.i18nAria));
    });

    if (tipVisible && activeTipTarget) {
      positionTip(activeTipTarget);
    }

    renderPlaylist();
    if (state.popoverOpen) renderPopover();
    if (state.paletteOpen) renderPaletteList();
    if (state.mountModalOpen) {
      renderMountList();
      if (state.mount.view === 'form') {
        updateFormProtocolFields(state.mount.formProtocol);
      } else {
        renderMountBrowser();
      }
    }
    syncUi();

    if (announce) {
      showOsd(t('osd.lang'));
    }
    bridge.send('language_changed', { lang });
    bridge.syncHitRects();
  }

  function toggleLanguage() {
    setLang(getLang() === 'zh-CN' ? 'en' : 'zh-CN');
    applyLanguage(true);
    wakeUi();
  }

  el.btnLang.addEventListener('click', toggleLanguage);

  // ------------------------------------------------------------------------
  // Day/Night & Accent Theme System
  // ------------------------------------------------------------------------
  function applyAppearance(announce = false) {
    el.body.setAttribute('data-mode', state.mode);
    el.body.setAttribute('data-accent', state.accent);
    localStorage.setItem('pebble.mode', state.mode);
    localStorage.setItem('pebble.accent', state.accent);

    document.querySelectorAll('[data-mode-choice]').forEach((btn) => {
      btn.classList.toggle('active', btn.dataset.modeChoice === state.mode);
    });
    document.querySelectorAll('[data-accent-choice]').forEach((btn) => {
      btn.classList.toggle('active', btn.dataset.accentChoice === state.accent);
    });

    if (announce) {
      showOsd(t(state.mode === 'day' ? 'osd.modeDay' : 'osd.modeNight'));
    }
    bridge.send('appearance_changed', { mode: state.mode, accent: state.accent });
  }

  function setMode(mode, announce = true) {
    state.mode = mode === 'day' ? 'day' : 'night';
    applyAppearance(announce);
  }

  function setAccent(accent, announce = false) {
    if (!ACCENT_META[accent]) return;
    state.accent = accent;
    applyAppearance(announce);
  }

  function toggleThemeStudio(force) {
    state.themeStudioOpen = force ?? !state.themeStudioOpen;
    el.themeStudio.classList.toggle('open', state.themeStudioOpen);
    el.btnTheme.classList.toggle('active', state.themeStudioOpen);
    wakeUi();
    bridge.syncHitRects();
  }

  el.btnMode.addEventListener('click', () => {
    setMode(state.mode === 'night' ? 'day' : 'night', true);
  });

  el.btnTheme.addEventListener('click', () => toggleThemeStudio());

  document.querySelectorAll('[data-mode-choice]').forEach((btn) => {
    btn.addEventListener('click', () => setMode(btn.dataset.modeChoice, true));
  });

  document.querySelectorAll('[data-accent-choice]').forEach((btn) => {
    btn.addEventListener('click', () => setAccent(btn.dataset.accentChoice, false));
  });

  // ------------------------------------------------------------------------
  // Global Kinetic data-tips Tooltip Engine
  // ------------------------------------------------------------------------
  let activeTipTarget = null;
  let tipDelayTimer = null;
  let tipVisible = false;

  function getTipNode(target) {
    if (!target || !(target instanceof Element)) return null;
    return target.closest('[data-tips], [date-tips]');
  }

  function positionTip(target) {
    const text = target.getAttribute('data-tips') || target.getAttribute('date-tips');
    if (!text) return;

    const kbd = target.getAttribute('data-tip-kbd') || '';
    el.pebbleTipLabel.textContent = text;
    el.pebbleTipKbd.textContent = kbd;

    const rect = target.getBoundingClientRect();
    const tipWidth = el.pebbleTip.offsetWidth || 120;
    const tipHeight = el.pebbleTip.offsetHeight || 30;
    const margin = 12;

    const placeBottom = rect.top < tipHeight + 24;
    el.pebbleTip.setAttribute('data-placement', placeBottom ? 'bottom' : 'top');

    const rawCenterX = rect.left + rect.width / 2;
    const halfW = tipWidth / 2;
    const clampedX = clamp(rawCenterX, margin + halfW, window.innerWidth - margin - halfW);
    const arrowOffsetPx = clamp(rawCenterX - (clampedX - halfW), 12, tipWidth - 12);
    const posY = placeBottom ? rect.bottom + 10 : rect.top - 10;

    el.pebbleTip.style.setProperty('--tip-x', `${clampedX}px`);
    el.pebbleTip.style.setProperty('--tip-y', `${posY}px`);
    el.pebbleTip.style.setProperty('--tip-arrow-x', `${arrowOffsetPx}px`);
  }

  function showTip(target) {
    if (state.scrubbing || !el.body.classList.contains('ui-visible')) return;
    activeTipTarget = target;
    positionTip(target);
    el.pebbleTip.classList.add('visible');
    el.pebbleTip.setAttribute('aria-hidden', 'false');
    tipVisible = true;
  }

  function hideTip() {
    clearTimeout(tipDelayTimer);
    activeTipTarget = null;
    tipVisible = false;
    el.pebbleTip.classList.remove('visible');
    el.pebbleTip.setAttribute('aria-hidden', 'true');
  }

  document.addEventListener('pointerover', (e) => {
    const node = getTipNode(e.target);
    if (!node || node === activeTipTarget) return;

    clearTimeout(tipDelayTimer);
    if (tipVisible) {
      showTip(node);
    } else {
      tipDelayTimer = setTimeout(() => showTip(node), 95);
    }
  });

  document.addEventListener('pointerout', (e) => {
    if (!activeTipTarget) return;
    const relatedTip = getTipNode(e.relatedTarget);
    if (relatedTip === activeTipTarget) return;
    if (!relatedTip) hideTip();
  });

  document.addEventListener('pointerdown', hideTip);
  window.addEventListener('resize', () => {
    if (tipVisible && activeTipTarget) positionTip(activeTipTarget);
  });

  // ------------------------------------------------------------------------
  // Auto-hide UI & Cursor Timers
  // ------------------------------------------------------------------------
  let idleTimer = null;
  let cursorTimer = null;
  let pointerInInteractive = false;
  let cursorHidden = false;
  let lastPointerX = null;
  let lastPointerY = null;

  function setCursorHidden(hidden) {
    if (cursorHidden === hidden) return;
    cursorHidden = hidden;
    el.body.classList.toggle('cursor-hidden', hidden);
    if (hidden) hideTip();
    bridge.send('cursor_visible', { visible: !hidden });
  }

  function scheduleCursorHide() {
    clearTimeout(cursorTimer);
    if (
      state.hasMedia &&
      !pointerInInteractive &&
      !state.popoverOpen &&
      !state.playlistOpen &&
      !state.paletteOpen &&
      !state.mountModalOpen &&
      !state.telemetryOpen &&
      !state.themeStudioOpen &&
      !state.scrubbing
    ) {
      cursorTimer = setTimeout(() => {
        setCursorHidden(true);
      }, 2400);
    }
  }

  function wakeCursor() {
    setCursorHidden(false);
    scheduleCursorHide();
  }

  function wakeUi() {
    el.body.classList.add('ui-visible');
    clearTimeout(idleTimer);
    if (
      state.popoverOpen ||
      state.playlistOpen ||
      state.paletteOpen ||
      state.mountModalOpen ||
      state.telemetryOpen ||
      state.themeStudioOpen
    ) {
      setCursorHidden(false);
    }
    if (
      state.hasMedia &&
      state.playing &&
      !pointerInInteractive &&
      !state.popoverOpen &&
      !state.playlistOpen &&
      !state.paletteOpen &&
      !state.mountModalOpen &&
      !state.telemetryOpen &&
      !state.themeStudioOpen &&
      !state.scrubbing
    ) {
      idleTimer = setTimeout(() => {
        el.body.classList.remove('ui-visible');
        hideTip();
        bridge.syncHitRects();
      }, 2800);
    }
    scheduleCursorHide();
    bridge.syncHitRects();
  }

  document.querySelectorAll('.interactive').forEach((node) => {
    node.addEventListener('pointerenter', () => {
      pointerInInteractive = true;
      wakeCursor();
      wakeUi();
    });
    node.addEventListener('pointerleave', () => {
      pointerInInteractive = false;
      wakeUi();
    });
  });

  window.addEventListener('pointermove', (e) => {
    if (e.clientX === lastPointerX && e.clientY === lastPointerY) return;
    lastPointerX = e.clientX;
    lastPointerY = e.clientY;
    wakeCursor();
    wakeUi();
  });

  document.documentElement.addEventListener('pointerleave', () => setCursorHidden(false));
  window.addEventListener('blur', () => setCursorHidden(false));

  // Native window drag across top bar (and empty stage before media is loaded)
  window.addEventListener('pointerdown', (e) => {
    if (!isWebViewHost || e.button !== 0) return;
    if (e.target.closest('button, input, label, .hdr-badge, .pebble-dock, .popover-panel, .telemetry-card, .theme-studio, .playlist-drawer, .command-palette, .mount-modal')) {
      return;
    }
    if (e.clientY <= 72 || !state.hasMedia) {
      bridge.send('window_drag_start');
    }
  });

  // Suppress WebView browser context menu on player HUD
  window.addEventListener('contextmenu', (e) => {
    if (isWebViewHost) e.preventDefault();
  });

  // ------------------------------------------------------------------------
  // Cinema Stage Procedural Renderer (Standalone Browser Preview Only)
  // ------------------------------------------------------------------------
  const ctx = !isWebViewHost ? el.cinemaCanvas.getContext('2d') : null;
  const scrubCtx = el.scrubCanvas.getContext('2d');

  function resizeCanvas() {
    if (isWebViewHost) return;
    const dpr = Math.min(window.devicePixelRatio || 1, 2);
    el.cinemaCanvas.width = Math.floor(window.innerWidth * dpr);
    el.cinemaCanvas.height = Math.floor(window.innerHeight * dpr);
  }
  if (!isWebViewHost) {
    window.addEventListener('resize', resizeCanvas);
    resizeCanvas();
  }

  function drawCinemaFrame(targetCtx, w, h, tSec, sceneIdx) {
    const t = tSec * 0.65;
    const [ar, ag, ab] = ACCENT_META[state.accent].rgb;
    targetCtx.save();

    if (sceneIdx === 0) {
      const bg = targetCtx.createLinearGradient(0, 0, w, h);
      bg.addColorStop(0, '#07090f');
      bg.addColorStop(0.52, '#131622');
      bg.addColorStop(1, '#09070a');
      targetCtx.fillStyle = bg;
      targetCtx.fillRect(0, 0, w, h);

      const x1 = w * (0.34 + 0.12 * Math.sin(t * 0.28));
      const y1 = h * (0.42 + 0.08 * Math.cos(t * 0.21));
      const g1 = targetCtx.createRadialGradient(x1, y1, 10, x1, y1, w * 0.45);
      g1.addColorStop(0, `rgba(${ar}, ${ag}, ${ab}, 0.36)`);
      g1.addColorStop(0.45, `rgba(${ar}, ${Math.round(ag * 0.6)}, ${Math.round(ab * 0.55)}, 0.13)`);
      g1.addColorStop(1, 'rgba(0, 0, 0, 0)');
      targetCtx.fillStyle = g1;
      targetCtx.fillRect(0, 0, w, h);

      const x2 = w * (0.68 + 0.1 * Math.cos(t * 0.19));
      const y2 = h * (0.58 + 0.08 * Math.sin(t * 0.23));
      const g2 = targetCtx.createRadialGradient(x2, y2, 10, x2, y2, w * 0.42);
      g2.addColorStop(0, 'rgba(92, 146, 212, 0.24)');
      g2.addColorStop(0.5, 'rgba(34, 62, 108, 0.09)');
      g2.addColorStop(1, 'rgba(0, 0, 0, 0)');
      targetCtx.fillStyle = g2;
      targetCtx.fillRect(0, 0, w, h);

      const streakY = h * 0.44 + Math.sin(t * 0.3) * 14;
      const sg = targetCtx.createLinearGradient(0, streakY, w, streakY);
      sg.addColorStop(0, `rgba(${ar}, ${ag}, ${ab}, 0)`);
      sg.addColorStop(0.5, `rgba(${ar}, ${ag}, ${ab}, 0.20)`);
      sg.addColorStop(1, `rgba(${ar}, ${ag}, ${ab}, 0)`);
      targetCtx.fillStyle = sg;
      targetCtx.fillRect(0, streakY - 2, w, 4);
    } else if (sceneIdx === 1) {
      targetCtx.fillStyle = '#05070c';
      targetCtx.fillRect(0, 0, w, h);

      const cx = w * 0.52 + Math.sin(t * 0.14) * w * 0.04;
      const cy = h * 0.48;
      const r = Math.min(w, h) * 0.26;

      const corona = targetCtx.createRadialGradient(cx, cy, r * 0.75, cx, cy, r * 2.2);
      corona.addColorStop(0, `rgba(${ar}, ${ag}, ${ab}, 0.28)`);
      corona.addColorStop(0.35, 'rgba(116, 152, 224, 0.14)');
      corona.addColorStop(1, 'rgba(0, 0, 0, 0)');
      targetCtx.fillStyle = corona;
      targetCtx.fillRect(0, 0, w, h);

      const planet = targetCtx.createRadialGradient(cx - r * 0.35, cy - r * 0.35, r * 0.1, cx, cy, r);
      planet.addColorStop(0, '#2a3548');
      planet.addColorStop(0.65, '#0b0e15');
      planet.addColorStop(1, '#040508');
      targetCtx.beginPath();
      targetCtx.arc(cx, cy, r, 0, Math.PI * 2);
      targetCtx.fillStyle = planet;
      targetCtx.fill();
    } else {
      const bg = targetCtx.createLinearGradient(0, 0, w, h);
      bg.addColorStop(0, '#070a10');
      bg.addColorStop(1, '#10141f');
      targetCtx.fillStyle = bg;
      targetCtx.fillRect(0, 0, w, h);

      for (let i = 0; i < 4; i++) {
        const px = w * (0.2 + i * 0.2 + 0.05 * Math.sin(t * 0.4 + i));
        const py = h * (0.5 + 0.14 * Math.cos(t * 0.35 + i * 1.4));
        const hue = 32 + i * 48;
        const orb = targetCtx.createRadialGradient(px, py, 4, px, py, w * 0.26);
        orb.addColorStop(0, `hsla(${hue}, 85%, 68%, 0.32)`);
        orb.addColorStop(1, 'rgba(0, 0, 0, 0)');
        targetCtx.fillStyle = orb;
        targetCtx.fillRect(0, 0, w, h);
      }
    }

    targetCtx.restore();
  }

  // ------------------------------------------------------------------------
  // Playback & Render Sync
  // ------------------------------------------------------------------------
  function renderBufferedBar() {
    el.timelineBuffered.classList.remove('segmented');
    el.timelineBuffered.style.width = `${clamp(state.buffered, 0, 100)}%`;
  }

  function syncUi() {
    el.body.classList.toggle('is-playing', state.playing);
    el.body.classList.toggle('is-muted', state.muted || state.volume === 0);
    el.body.classList.toggle('has-media', state.hasMedia);
    el.body.classList.toggle('is-maximized', state.maximized);
    el.body.classList.toggle('is-fullscreen', state.fullscreen);

    if (!state.hasMedia) {
      el.mediaTitle.textContent = t('media.emptyTitle');
      el.mediaChapter.textContent = t('media.emptyChapter');
    } else {
      el.mediaChapter.textContent = chapterAt(state.currentTime);
    }

    const pct = state.duration > 0 ? clamp((state.currentTime / state.duration) * 100, 0, 100) : 0;
    el.timelineProgress.style.width = `${pct}%`;
    el.timelineThumb.style.left = `${pct}%`;
    el.ambientEdgeFill.style.width = `${pct}%`;
    renderBufferedBar();

    el.timeCurrent.textContent = formatTime(state.currentTime);
    el.timeTotal.textContent = state.remainingMode
      ? `-${formatTime(Math.max(0, state.duration - state.currentTime))}`
      : formatTime(state.duration);

    const volPct = state.muted ? 0 : Math.round(state.volume);
    el.volumeFill.style.width = `${clamp(volPct, 0, 100)}%`;
    el.volumeVal.textContent = String(volPct);
    el.volumeCapsule.classList.toggle('is-boosted', !state.muted && volPct > 100);
    el.btnBoost.classList.toggle('active', state.audioBoost);
    if (el.btnRememberPos) {
      el.btnRememberPos.classList.toggle('active', state.rememberPosition);
    }

    const seekUnitLabel = t(state.seekStepUnit === 'frame' ? 'unit.frame' : 'unit.sec');
    if (el.btnPrev) {
      el.btnPrev.setAttribute('data-tips', t('tip.seekBack', { val: state.seekStepValue, unit: seekUnitLabel }));
    }
    if (el.btnNext) {
      el.btnNext.setAttribute('data-tips', t('tip.seekFwd', { val: state.seekStepValue, unit: seekUnitLabel }));
    }

    el.btnSpeed.textContent = `${SPEEDS[state.speedIndex]}×`;

    if (state.abMode === 'ab' && state.abA !== null && state.abB !== null && state.duration > 0) {
      const aPct = (state.abA / state.duration) * 100;
      const bPct = (state.abB / state.duration) * 100;
      el.timelineAbRange.style.left = `${Math.min(aPct, bPct)}%`;
      el.timelineAbRange.style.width = `${Math.abs(bPct - aPct)}%`;
      el.timelineAbRange.classList.add('active');
      el.btnAb.classList.add('active');
      el.abLabel.textContent = 'A↔B';
    } else if (state.abMode === 'a') {
      el.timelineAbRange.classList.remove('active');
      el.btnAb.classList.add('active');
      el.abLabel.textContent = 'A·';
    } else {
      el.timelineAbRange.classList.remove('active');
      el.btnAb.classList.remove('active');
      el.abLabel.textContent = 'A-B';
    }
  }

  function renderChapters() {
    el.timelineChapters.innerHTML = '';
    if (state.usingLocalVideo || state.duration <= 0) return;
    for (const ch of state.chapters) {
      if (ch.time <= 0) continue;
      const pip = document.createElement('span');
      pip.className = 'chapter-pip';
      pip.style.left = `${(ch.time / state.duration) * 100}%`;
      el.timelineChapters.appendChild(pip);
    }
  }

  function loadPlaylistTrack(idx) {
    const track = state.playlist[idx];
    if (!track) return;
    state.trackIndex = idx;
    state.hasMedia = true;
    state.abMode = 'none';
    state.abA = null;
    state.abB = null;

    if (isWebViewHost) {
      bridge.send('playlist_select', { index: idx, id: track.id, path: track.path });
      return;
    }

    state.usingLocalVideo = false;
    el.body.classList.remove('has-local-video');
    el.localVideo.pause();
    el.localVideo.removeAttribute('src');

    state.duration = track.duration;
    state.chapters = track.chapters || [];
    state.currentTime = state.chapters[1] ? Math.min(state.chapters[1].time + 120, track.duration * 0.25) : 0;
    state.sceneIndex = track.scene ?? 0;
    state.playing = true;

    el.mediaTitle.textContent = track.title;
    el.hdrLabel.textContent = track.hdr;
    renderChapters();
    renderPlaylist();
    syncUi();
    wakeUi();
    showOsd(t('osd.load', { name: trackShortName(track.title) }));
  }

  function togglePlay(withBurst = false, shouldWake = true) {
    if (!state.hasMedia) return;
    state.playing = !state.playing;
    if (state.usingLocalVideo) {
      if (state.playing) el.localVideo.play().catch(() => {});
      else el.localVideo.pause();
    }
    if (withBurst) triggerPlayBurst(state.playing);
    syncUi();
    if (shouldWake) wakeUi();
    bridge.send('set_playing', { playing: state.playing });
  }

  function seekTo(sec) {
    if (state.duration <= 0) return;
    state.currentTime = clamp(sec, 0, state.duration);
    if (state.usingLocalVideo && Number.isFinite(el.localVideo.duration)) {
      el.localVideo.currentTime = state.currentTime;
    }
    syncUi();
    bridge.send('seek', { time: state.currentTime });
  }

  function setSeekStep(val, unit, announce = false) {
    const cleanVal = clamp(Math.round(Number(val) || 1), 1, 3600);
    const cleanUnit = unit === 'frame' ? 'frame' : 'sec';
    state.seekStepValue = cleanVal;
    state.seekStepUnit = cleanUnit;
    localStorage.setItem('pebble.seekStepVal', String(cleanVal));
    localStorage.setItem('pebble.seekStepUnit', cleanUnit);
    syncUi();
    if (announce) {
      showOsd(t('osd.seekStep', {
        val: cleanVal,
        unit: t(cleanUnit === 'frame' ? 'unit.frame' : 'unit.sec')
      }));
    }
  }

  function stepSeek(dir) {
    const val = state.seekStepValue;
    const isFrame = state.seekStepUnit === 'frame';
    const unit = t(isFrame ? 'unit.frame' : 'unit.sec');
    if (isFrame) {
      const frames = dir * val;
      if (isWebViewHost) {
        const fps = Number(state.fps) > 0 ? Number(state.fps) : 24;
        if (state.duration > 0) {
          state.currentTime = clamp(state.currentTime + frames / fps, 0, state.duration);
          syncUi();
        }
        bridge.send('seek_frames', { frames });
      } else {
        seekTo(state.currentTime + frames / 24);
      }
    } else {
      const delta = dir * val;
      if (state.duration > 0) {
        seekTo(state.currentTime + delta);
      } else if (isWebViewHost) {
        bridge.send('seek_relative', { delta });
      }
    }
    showOsd(t(dir < 0 ? 'osd.seekBack' : 'osd.seekFwd', { val, unit }));
  }

  function setVolume(vol) {
    state.volume = clamp(Math.round(vol), 0, 200);
    if (state.volume > 0) state.muted = false;
    localStorage.setItem('pebble.volume', String(state.volume));
    if (state.usingLocalVideo) {
      el.localVideo.volume = clamp(state.volume / 100, 0, 1);
      el.localVideo.muted = state.muted;
    }
    syncUi();
    bridge.send('set_volume', { volume: state.volume, muted: state.muted });
  }

  function toggleAudioBoost(force, announce = true) {
    state.audioBoost = force ?? !state.audioBoost;
    localStorage.setItem('pebble.audioBoost', state.audioBoost ? '1' : '0');
    syncUi();
    if (announce) {
      showOsd(t(state.audioBoost ? 'osd.boostOn' : 'osd.boostOff'));
    }
    bridge.send('set_audio_boost', { enabled: state.audioBoost });
  }

  function triggerOpenFile() {
    if (isWebViewHost) {
      bridge.send('open_file_dialog');
    } else {
      el.filePicker.click();
    }
  }

  // Standalone browser preview render loop (disabled inside real WebView2 host)
  if (!isWebViewHost) {
    let lastTs = performance.now();
    const tick = (now) => {
      const dt = Math.min((now - lastTs) / 1000, 0.1);
      lastTs = now;

      if (state.usingLocalVideo) {
        if (!state.scrubbing && Number.isFinite(el.localVideo.duration)) {
          state.duration = el.localVideo.duration || 1;
          state.currentTime = el.localVideo.currentTime;
        }
      } else {
        if (state.playing && !state.scrubbing) {
          state.currentTime += dt * SPEEDS[state.speedIndex];
          if (state.abMode === 'ab' && state.abA !== null && state.abB !== null) {
            const minT = Math.min(state.abA, state.abB);
            const maxT = Math.max(state.abA, state.abB);
            if (state.currentTime >= maxT) state.currentTime = minT;
          }
          if (state.currentTime >= state.duration) state.currentTime = 0;
        }
        drawCinemaFrame(ctx, el.cinemaCanvas.width, el.cinemaCanvas.height, state.currentTime + now * 0.00025, state.sceneIndex);
      }

      syncUi();
      requestAnimationFrame(tick);
    };
    requestAnimationFrame(tick);
  }

  // ------------------------------------------------------------------------
  // Timeline Scrubbing & Thumbnail Preview Physics
  // ------------------------------------------------------------------------
  let lastScrubX = null;
  let tilt = 0;

  function updateScrubPreview(clientX) {
    if (state.duration <= 0) return;
    const rect = el.timelineShell.getBoundingClientRect();
    const ratio = clamp((clientX - rect.left) / rect.width, 0, 1);
    const previewTime = ratio * state.duration;

    el.timelineHoverGhost.style.width = `${ratio * 100}%`;

    const halfCard = 109;
    const clampedPx = clamp(clientX - rect.left, halfCard - 12, rect.width - halfCard + 12);
    const dx = lastScrubX === null ? 0 : clientX - lastScrubX;
    lastScrubX = clientX;
    const targetTilt = clamp(dx * 0.25, -5.5, 5.5);
    tilt = tilt * 0.68 + targetTilt * 0.32;

    el.scrubPreview.style.setProperty('--scrub-x', `${clampedPx}px`);
    el.scrubPreview.style.setProperty('--scrub-tilt', `${tilt.toFixed(2)}deg`);
    const chap = chapterAt(previewTime);
    el.scrubTime.textContent = formatTime(previewTime);
    el.scrubChapter.textContent = chap;
    if (el.scrubChapterInline) {
      el.scrubChapterInline.textContent = chap && chap !== '—' ? chap : '';
    }

    if (state.usingLocalVideo && el.localVideo.readyState >= 2) {
      scrubCtx.drawImage(el.localVideo, 0, 0, el.scrubCanvas.width, el.scrubCanvas.height);
    } else if (!isWebViewHost) {
      drawCinemaFrame(scrubCtx, el.scrubCanvas.width, el.scrubCanvas.height, previewTime * 0.15, state.sceneIndex);
    }

    if (state.scrubbing) {
      seekTo(previewTime);
    }
  }

  el.timelineShell.addEventListener('pointerenter', (e) => {
    if (state.duration <= 0) return;
    el.scrubPreview.classList.add('visible');
    lastScrubX = e.clientX;
    updateScrubPreview(e.clientX);
  });

  el.timelineShell.addEventListener('pointermove', (e) => {
    if (state.duration <= 0) return;
    updateScrubPreview(e.clientX);
  });

  el.timelineShell.addEventListener('pointerleave', () => {
    if (!state.scrubbing) {
      el.scrubPreview.classList.remove('visible');
      lastScrubX = null;
      tilt = 0;
    }
  });

  el.timelineShell.addEventListener('pointerdown', (e) => {
    if (state.duration <= 0) return;
    e.preventDefault();
    hideTip();
    state.scrubbing = true;
    el.timelineShell.classList.add('scrubbing');
    el.timelineShell.setPointerCapture(e.pointerId);
    updateScrubPreview(e.clientX);
  });

  el.timelineShell.addEventListener('pointerup', (e) => {
    if (!state.scrubbing) return;
    state.scrubbing = false;
    el.timelineShell.classList.remove('scrubbing');
    if (el.timelineShell.hasPointerCapture(e.pointerId)) {
      el.timelineShell.releasePointerCapture(e.pointerId);
    }
    const rect = el.timelineShell.getBoundingClientRect();
    if (e.clientY < rect.top - 10 || e.clientY > rect.bottom + 10) {
      el.scrubPreview.classList.remove('visible');
    }
    wakeUi();
  });

  // ------------------------------------------------------------------------
  // Volume Slider Drag
  // ------------------------------------------------------------------------
  let volDragging = false;
  function updateVolFromPointer(clientX) {
    const rect = el.volumeTrack.getBoundingClientRect();
    const ratio = clamp((clientX - rect.left) / rect.width, 0, 1);
    setVolume(ratio * 100);
  }

  el.volumeTrack.addEventListener('pointerdown', (e) => {
    e.preventDefault();
    volDragging = true;
    el.volumeCapsule.classList.add('dragging');
    el.volumeTrack.setPointerCapture(e.pointerId);
    updateVolFromPointer(e.clientX);
  });

  el.volumeTrack.addEventListener('pointermove', (e) => {
    if (volDragging) updateVolFromPointer(e.clientX);
  });

  el.volumeTrack.addEventListener('pointerup', (e) => {
    if (!volDragging) return;
    volDragging = false;
    el.volumeCapsule.classList.remove('dragging');
    if (el.volumeTrack.hasPointerCapture(e.pointerId)) {
      el.volumeTrack.releasePointerCapture(e.pointerId);
    }
  });

  // ------------------------------------------------------------------------
  // Controls Wiring
  // ------------------------------------------------------------------------
  el.btnPlay.addEventListener('click', () => togglePlay(false));
  if (el.btnStop) {
    el.btnStop.addEventListener('click', () => stopPlayback());
  }
  if (el.btnMount) {
    el.btnMount.addEventListener('click', () => toggleMountModal(true));
  }
  el.btnPrev.addEventListener('click', () => stepSeek(-1));
  el.btnNext.addEventListener('click', () => stepSeek(1));
  const openSeekStepConfig = (e) => {
    e.preventDefault();
    state.popoverTab = 'video';
    document.querySelectorAll('.pop-tab').forEach((tab) => {
      tab.classList.toggle('active', tab.dataset.tab === 'video');
    });
    togglePopover(true);
  };
  el.btnPrev.addEventListener('contextmenu', openSeekStepConfig);
  el.btnNext.addEventListener('contextmenu', openSeekStepConfig);

  el.btnMute.addEventListener('click', () => {
    state.muted = !state.muted;
    if (state.usingLocalVideo) el.localVideo.muted = state.muted;
    syncUi();
    showOsd(state.muted ? t('osd.muted') : t('osd.volume', { vol: state.volume }));
    bridge.send('set_volume', { volume: state.volume, muted: state.muted });
  });

  el.btnBoost.addEventListener('click', () => {
    toggleAudioBoost();
  });

  el.btnTimeMode.addEventListener('click', () => {
    state.remainingMode = !state.remainingMode;
    syncUi();
  });

  function applySpeed(rate) {
    if (state.usingLocalVideo) el.localVideo.playbackRate = rate;
    syncUi();
    showOsd(t('osd.speed', { rate }));
    bridge.send('set_speed', { speed: rate });
  }

  el.btnSpeed.addEventListener('click', () => {
    state.speedIndex = (state.speedIndex + 1) % SPEEDS.length;
    applySpeed(SPEEDS[state.speedIndex]);
  });

  el.btnSpeed.addEventListener('wheel', (e) => {
    e.preventDefault();
    const dir = e.deltaY < 0 ? 1 : -1;
    state.speedIndex = clamp(state.speedIndex + dir, 0, SPEEDS.length - 1);
    applySpeed(SPEEDS[state.speedIndex]);
  }, { passive: false });

  function cycleAbLoop() {
    if (state.abMode === 'none') {
      state.abMode = 'a';
      state.abA = state.currentTime;
      showOsd(t('osd.abA', { time: formatTime(state.abA) }));
    } else if (state.abMode === 'a') {
      state.abMode = 'ab';
      state.abB = state.currentTime;
      showOsd(t('osd.abLoop', {
        a: formatTime(Math.min(state.abA, state.abB)),
        b: formatTime(Math.max(state.abA, state.abB))
      }));
    } else {
      state.abMode = 'none';
      state.abA = null;
      state.abB = null;
      showOsd(t('osd.abClear'));
    }
    syncUi();
    bridge.send('set_ab_loop', { mode: state.abMode, a: state.abA, b: state.abB });
  }
  el.btnAb.addEventListener('click', cycleAbLoop);

  function toggleTelemetry(force) {
    state.telemetryOpen = force ?? !state.telemetryOpen;
    el.telemetryCard.classList.toggle('open', state.telemetryOpen);
    el.btnTelemetry.classList.toggle('active', state.telemetryOpen);
    wakeUi();
    bridge.syncHitRects();
  }
  el.btnTelemetry.addEventListener('click', () => toggleTelemetry());

  function adjustSubDelay(delta) {
    state.subDelay = Math.round(clamp(state.subDelay + delta, -30, 30) * 10) / 10;
    bridge.send('set_sub_delay', { delay: state.subDelay });
    showOsd(t('osd.subDelay', { val: (state.subDelay >= 0 ? '+' : '') + state.subDelay.toFixed(1) }));
    if (state.popoverOpen && state.popoverTab === 'sub') renderPopover();
  }

  function adjustSubScale(delta) {
    state.subScale = Math.round(clamp(state.subScale + delta, 0.5, 2.5) * 10) / 10;
    bridge.send('set_sub_scale', { scale: state.subScale });
    if (state.popoverOpen && state.popoverTab === 'sub') renderPopover();
  }

  function adjustAudioDelay(delta) {
    state.audioDelay = Math.round(clamp(state.audioDelay + delta, -10, 10) * 10) / 10;
    bridge.send('set_audio_delay', { delay: state.audioDelay });
    showOsd(t('osd.audioDelay', { val: (state.audioDelay >= 0 ? '+' : '') + state.audioDelay.toFixed(1) }));
    if (state.popoverOpen && state.popoverTab === 'audio') renderPopover();
  }

  function rotateVideo() {
    state.rotation = (state.rotation + 90) % 360;
    bridge.send('set_rotation', { degrees: state.rotation });
    showOsd(t('osd.rotate', { deg: state.rotation }));
    if (state.popoverOpen && state.popoverTab === 'video') renderPopover();
  }

  function applyColorEq() {
    bridge.send('set_color_eq', {
      brightness: state.eqBright,
      contrast: state.eqContrast,
      saturation: state.eqSat,
      gamma: state.eqGamma
    });
  }

  function makeStepperRow(labelText, valText, onMinus, onPlus) {
    const row = document.createElement('div');
    row.className = 'pop-row';
    const lbl = document.createElement('span');
    lbl.textContent = labelText;
    const stepper = document.createElement('div');
    stepper.className = 'pop-stepper';
    const bMinus = document.createElement('button');
    bMinus.className = 'pop-step-btn';
    bMinus.textContent = '−';
    bMinus.addEventListener('click', onMinus);
    const val = document.createElement('span');
    val.className = 'pop-step-val mono';
    val.textContent = valText;
    const bPlus = document.createElement('button');
    bPlus.className = 'pop-step-btn';
    bPlus.textContent = '+';
    bPlus.addEventListener('click', onPlus);
    stepper.append(bMinus, val, bPlus);
    row.append(lbl, stepper);
    return row;
  }

  function makeChipGroup(title, choices, currentVal, onSelect) {
    const lbl = document.createElement('div');
    lbl.className = 'pop-section-label';
    lbl.textContent = title;
    const seg = document.createElement('div');
    seg.className = 'pop-seg';
    for (const c of choices) {
      const btn = document.createElement('button');
      btn.className = `pop-chip ${c.id === currentVal ? 'active' : ''}`;
      btn.textContent = c.label;
      btn.addEventListener('click', () => onSelect(c.id, c.label));
      seg.appendChild(btn);
    }
    const frag = document.createDocumentFragment();
    frag.append(lbl, seg);
    return frag;
  }

  function renderPopover() {
    el.popoverBody.innerHTML = '';

    if (state.popoverTab === 'sub' || state.popoverTab === 'audio' || state.popoverTab === 'hdr') {
      const items = state.popoverTab === 'sub'
        ? state.subtitles
        : state.popoverTab === 'audio'
          ? state.audioTracks
          : TONE_MAPS;
      const current = state.popoverTab === 'sub'
        ? state.subTrack
        : state.popoverTab === 'audio'
          ? state.audioTrack
          : state.toneMap;

      for (const item of items) {
        const labelText = pick(item.label);
        const metaText = pick(item.meta);
        const btn = document.createElement('button');
        btn.className = `pop-option ${item.id === current ? 'selected' : ''}`;
        btn.innerHTML = `<span>${labelText}</span><span class="pop-option-meta">${metaText}</span>`;
        btn.addEventListener('click', () => {
          if (state.popoverTab === 'sub') {
            state.subTrack = item.id;
            el.body.classList.toggle('subtitles-off', item.id === 'off');
            showOsd(t('osd.sub', { label: labelText }));
            bridge.send('select_subtitle', { id: item.id });
          } else if (state.popoverTab === 'audio') {
            state.audioTrack = item.id;
            showOsd(t('osd.audio', { label: labelText }));
            bridge.send('select_audio', { id: item.id });
          } else {
            state.toneMap = item.id;
            el.teleToneMap.textContent = item.id === 'passthrough' ? 'Passthrough (No Map)' : `libplacebo · ${item.id}`;
            el.teleColorSpace.textContent = item.id === 'passthrough' ? 'DXGI G2084 · Native HDR' : 'BT.2020 → sRGB ToneMap';
            showOsd(t('osd.toneMap', { label: labelText }));
            bridge.send('select_tone_map', { mode: item.id });
          }
          renderPopover();
        });
        el.popoverBody.appendChild(btn);
      }

      if (state.popoverTab === 'sub') {
        const div = document.createElement('div');
        div.className = 'pop-divider';
        const loadBtn = document.createElement('button');
        loadBtn.className = 'pop-option';
        loadBtn.innerHTML = `<span>${t('pop.addSub')}</span><span class="pop-option-meta">.ass/.srt</span>`;
        loadBtn.addEventListener('click', () => bridge.send('open_subtitle_dialog'));
        el.popoverBody.append(
          div,
          loadBtn,
          makeStepperRow(t('pop.subDelay'), `${state.subDelay >= 0 ? '+' : ''}${state.subDelay.toFixed(1)}s`,
            () => adjustSubDelay(-0.1), () => adjustSubDelay(0.1)),
          makeStepperRow(t('pop.subScale'), `${state.subScale.toFixed(1)}×`,
            () => adjustSubScale(-0.1), () => adjustSubScale(0.1))
        );
      } else if (state.popoverTab === 'audio') {
        const div = document.createElement('div');
        div.className = 'pop-divider';
        const boostRow = document.createElement('div');
        boostRow.className = 'pop-row';
        const boostLbl = document.createElement('span');
        boostLbl.textContent = t('pop.audioBoost');
        const boostBtn = document.createElement('button');
        boostBtn.className = `pop-chip ${state.audioBoost ? 'active' : ''}`;
        boostBtn.textContent = t(state.audioBoost ? 'pop.on' : 'pop.off');
        boostBtn.addEventListener('click', () => {
          toggleAudioBoost();
          renderPopover();
        });
        boostRow.append(boostLbl, boostBtn);
        el.popoverBody.append(
          div,
          makeStepperRow(t('pop.audioDelay'), `${state.audioDelay >= 0 ? '+' : ''}${state.audioDelay.toFixed(1)}s`,
            () => adjustAudioDelay(-0.1), () => adjustAudioDelay(0.1)),
          boostRow
        );
      } else {
        const div = document.createElement('div');
        div.className = 'pop-divider';
        const iccRow = document.createElement('div');
        iccRow.className = 'pop-row';
        const iccLbl = document.createElement('span');
        iccLbl.textContent = t('pop.icc');
        const iccBtn = document.createElement('button');
        iccBtn.className = `pop-chip ${state.iccAuto ? 'active' : ''}`;
        iccBtn.textContent = t(state.iccAuto ? 'pop.on' : 'pop.off');
        iccBtn.addEventListener('click', () => {
          state.iccAuto = !state.iccAuto;
          bridge.send('set_icc_auto', { enabled: state.iccAuto });
          renderPopover();
        });
        iccRow.append(iccLbl, iccBtn);
        el.popoverBody.append(div, iccRow);
      }
      return;
    }

    // Video Quality & Transform Tab
    el.popoverBody.appendChild(makeChipGroup(
      t('pop.preset'),
      [
        { id: 'standard', label: t('pop.presetStd') },
        { id: 'cinema', label: t('pop.presetCinema') },
        { id: 'anime', label: t('pop.presetAnime') }
      ],
      state.videoPreset,
      (id, label) => {
        state.videoPreset = id;
        bridge.send('set_video_preset', { preset: id });
        showOsd(t('osd.preset', { name: label }));
        renderPopover();
      }
    ));

    el.popoverBody.appendChild(makeChipGroup(
      t('pop.hwdec'),
      [
        { id: 'd3d11va,d3d11va-copy', label: t('pop.hwZero') },
        { id: 'd3d11va-copy', label: t('pop.hwCopy') },
        { id: 'no', label: t('pop.hwSw') }
      ],
      state.hwdecMode,
      (id) => {
        state.hwdecMode = id;
        bridge.send('set_hwdec', { mode: id });
        renderPopover();
      }
    ));

    el.popoverBody.appendChild(makeChipGroup(
      t('pop.aspect'),
      [
        { id: 'auto', label: t('pop.aspectAuto') },
        { id: '16:9', label: '16:9' },
        { id: '21:9', label: '21:9' },
        { id: '4:3', label: '4:3' },
        { id: 'fill', label: t('pop.aspectFill') }
      ],
      state.aspectMode,
      (id) => {
        state.aspectMode = id;
        bridge.send('set_aspect_mode', { mode: id });
        renderPopover();
      }
    ));

    const trLabel = document.createElement('div');
    trLabel.className = 'pop-section-label';
    trLabel.textContent = t('pop.transform');
    const trSeg = document.createElement('div');
    trSeg.className = 'pop-seg';
    const rotBtn = document.createElement('button');
    rotBtn.className = `pop-chip ${state.rotation !== 0 ? 'active' : ''}`;
    rotBtn.textContent = t('pop.rotate', { deg: state.rotation });
    rotBtn.addEventListener('click', rotateVideo);

    const deintBtn = document.createElement('button');
    deintBtn.className = `pop-chip ${state.deinterlace === 'yes' ? 'active' : ''}`;
    deintBtn.textContent = t('pop.deint', { mode: state.deinterlace.toUpperCase() });
    deintBtn.addEventListener('click', () => {
      const order = ['auto', 'yes', 'no'];
      state.deinterlace = order[(order.indexOf(state.deinterlace) + 1) % order.length];
      bridge.send('set_deinterlace', { mode: state.deinterlace });
      renderPopover();
    });
    trSeg.append(rotBtn, deintBtn);

    const eqHeader = document.createElement('div');
    eqHeader.className = 'pop-row';
    const eqLbl = document.createElement('span');
    eqLbl.textContent = t('pop.eq');
    const eqReset = document.createElement('button');
    eqReset.className = 'pop-chip';
    eqReset.textContent = t('pop.reset');
    eqReset.addEventListener('click', () => {
      state.eqBright = state.eqContrast = state.eqSat = state.eqGamma = 0;
      applyColorEq();
      renderPopover();
    });
    eqHeader.append(eqLbl, eqReset);

    el.popoverBody.append(trLabel, trSeg, eqHeader);

    const sliders = [
      { key: 'eqBright', label: t('pop.bright') },
      { key: 'eqContrast', label: t('pop.contrast') },
      { key: 'eqSat', label: t('pop.sat') },
      { key: 'eqGamma', label: t('pop.gamma') }
    ];
    for (const s of sliders) {
      const row = document.createElement('div');
      row.className = 'pop-slider-row';
      const lbl = document.createElement('span');
      lbl.textContent = s.label;
      const input = document.createElement('input');
      input.className = 'pop-range';
      input.type = 'range';
      input.min = '-30';
      input.max = '30';
      input.value = String(state[s.key]);
      const val = document.createElement('span');
      val.className = 'mono';
      val.textContent = String(state[s.key]);
      input.addEventListener('input', () => {
        state[s.key] = Number(input.value);
        val.textContent = String(state[s.key]);
        applyColorEq();
      });
      row.append(lbl, input, val);
      el.popoverBody.appendChild(row);
    }

    const seekDiv = document.createElement('div');
    seekDiv.className = 'pop-divider';
    const seekRow = document.createElement('div');
    seekRow.className = 'pop-row';
    const seekLbl = document.createElement('span');
    seekLbl.textContent = t('pop.seekStep');

    const seekCtrl = document.createElement('div');
    seekCtrl.className = 'pop-seek-controls';

    const seekInput = document.createElement('input');
    seekInput.className = 'pop-num-input';
    seekInput.id = 'seek-step-input';
    seekInput.type = 'number';
    seekInput.min = '1';
    seekInput.max = '3600';
    seekInput.step = '1';
    seekInput.value = String(state.seekStepValue);

    const commitSeekInput = (announce) => {
      const parsed = Math.round(Number(seekInput.value));
      if (!Number.isFinite(parsed) || parsed < 1) {
        seekInput.value = String(state.seekStepValue);
        return;
      }
      const clampedVal = clamp(parsed, 1, 3600);
      seekInput.value = String(clampedVal);
      setSeekStep(clampedVal, state.seekStepUnit, announce);
    };
    seekInput.addEventListener('change', () => commitSeekInput(true));
    seekInput.addEventListener('input', () => {
      const parsed = Math.round(Number(seekInput.value));
      if (Number.isFinite(parsed) && parsed >= 1 && parsed <= 3600) {
        setSeekStep(parsed, state.seekStepUnit, false);
      }
    });

    const unitSeg = document.createElement('div');
    unitSeg.className = 'pop-unit-seg';
    for (const unitOpt of [
      { id: 'sec', label: t('pop.unitSec') },
      { id: 'frame', label: t('pop.unitFrame') }
    ]) {
      const uBtn = document.createElement('button');
      uBtn.className = `pop-chip ${state.seekStepUnit === unitOpt.id ? 'active' : ''}`;
      uBtn.textContent = unitOpt.label;
      uBtn.addEventListener('click', () => {
        setSeekStep(state.seekStepValue, unitOpt.id, true);
        renderPopover();
      });
      unitSeg.appendChild(uBtn);
    }

    seekCtrl.append(seekInput, unitSeg);
    seekRow.append(seekLbl, seekCtrl);
    el.popoverBody.append(seekDiv, seekRow);
  }

  document.querySelectorAll('.pop-tab').forEach((tab) => {
    tab.addEventListener('click', () => {
      document.querySelectorAll('.pop-tab').forEach((tNode) => tNode.classList.remove('active'));
      tab.classList.add('active');
      state.popoverTab = tab.dataset.tab;
      renderPopover();
    });
  });

  function togglePopover(force) {
    state.popoverOpen = force ?? !state.popoverOpen;
    el.trackPopover.classList.toggle('open', state.popoverOpen);
    el.btnTracks.classList.toggle('active', state.popoverOpen);
    if (state.popoverOpen) renderPopover();
    wakeUi();
    bridge.syncHitRects();
  }
  el.btnTracks.addEventListener('click', () => togglePopover());

  function toggleRememberPosition(force, announce = true) {
    state.rememberPosition = force ?? !state.rememberPosition;
    localStorage.setItem('pebble.rememberPos', state.rememberPosition ? '1' : '0');
    syncUi();
    renderPlaylist();
    if (announce) {
      showOsd(t(state.rememberPosition ? 'osd.rememberOn' : 'osd.rememberOff'));
    }
    bridge.send('set_remember_position', { enabled: state.rememberPosition });
  }

  function removePlaylistItem(index) {
    if (index < 0 || index >= state.playlist.length) return;
    if (isWebViewHost) {
      bridge.send('remove_playlist_item', { index });
    } else {
      state.playlist.splice(index, 1);
      if (state.trackIndex === index) state.trackIndex = -1;
      else if (state.trackIndex > index) state.trackIndex--;
      renderPlaylist();
    }
  }

  function clearPlaylist() {
    if (isWebViewHost) {
      bridge.send('clear_playlist');
    } else {
      state.playlist = [];
      state.trackIndex = -1;
      renderPlaylist();
    }
    showOsd(t('osd.playlistCleared'));
  }

  function renderPlaylist() {
    el.playlistItems.innerHTML = '';
    if (state.playlist.length === 0) {
      const empty = document.createElement('li');
      empty.className = 'playlist-empty';
      empty.textContent = t('playlist.empty');
      el.playlistItems.appendChild(empty);
      return;
    }

    state.playlist.forEach((item, i) => {
      const li = document.createElement('li');
      li.className = `playlist-item ${!state.usingLocalVideo && state.hasMedia && i === state.trackIndex ? 'active' : ''}`;
      li.setAttribute('data-tips', t('tip.playItem', { name: trackShortName(item.title) }));

      const hasResume = state.rememberPosition &&
        Number.isFinite(item.lastPos) && item.lastPos > 3 &&
        (!item.duration || item.lastPos < item.duration - 10);

      const metaParts = [];
      if (item.meta) metaParts.push(item.meta);
      if (item.duration) metaParts.push(formatTime(item.duration));
      if (hasResume) metaParts.push(t('playlist.resumedAt', { time: formatTime(item.lastPos) }));

      li.innerHTML = `
        <div class="eq-bars"><span></span><span></span><span></span></div>
        <div class="pl-info">
          <span class="pl-name"></span>
          <span class="pl-meta"></span>
        </div>
        <button class="pl-remove" data-tips="${t('tip.removeItem')}" aria-label="${t('tip.removeItem')}">
          <svg viewBox="0 0 16 16" fill="none" stroke="currentColor" stroke-width="1.5" stroke-linecap="round">
            <path d="M4.2 4.2l7.6 7.6M11.8 4.2l-7.6 7.6"/>
          </svg>
        </button>
      `;
      li.querySelector('.pl-name').textContent = item.title;
      li.querySelector('.pl-meta').textContent = metaParts.join(' · ');
      li.querySelector('.pl-remove').addEventListener('click', (e) => {
        e.stopPropagation();
        hideTip();
        removePlaylistItem(i);
      });
      li.addEventListener('click', () => loadPlaylistTrack(i));
      el.playlistItems.appendChild(li);
    });
  }

  function togglePlaylist(force) {
    state.playlistOpen = force ?? !state.playlistOpen;
    el.playlistDrawer.classList.toggle('open', state.playlistOpen);
    el.btnPlaylist.classList.toggle('active', state.playlistOpen);
    wakeUi();
    bridge.syncHitRects();
  }
  el.btnPlaylist.addEventListener('click', () => togglePlaylist());
  el.btnClosePlaylist.addEventListener('click', () => togglePlaylist(false));
  if (el.btnRememberPos) {
    el.btnRememberPos.addEventListener('click', () => toggleRememberPosition());
  }
  if (el.btnClearPlaylist) {
    el.btnClearPlaylist.addEventListener('click', clearPlaylist);
  }

  el.btnPin.addEventListener('click', () => {
    state.pinned = !state.pinned;
    el.btnPin.classList.toggle('pinned', state.pinned);
    showOsd(t(state.pinned ? 'osd.pinned' : 'osd.unpinned'));
    bridge.send('window_pin', { pinned: state.pinned });
  });

  el.btnMin.addEventListener('click', () => bridge.send('window_minimize'));
  el.btnMax.addEventListener('click', () => bridge.send('window_maximize'));
  el.btnClose.addEventListener('click', () => bridge.send('window_close'));

  function toggleFullscreen() {
    if (isWebViewHost) {
      bridge.send('window_fullscreen');
    } else if (!document.fullscreenElement) {
      document.documentElement.requestFullscreen?.().catch(() => {});
    } else {
      document.exitFullscreen?.().catch(() => {});
    }
  }
  el.btnFullscreen.addEventListener('click', toggleFullscreen);

  if (el.btnScene) {
    el.btnScene.addEventListener('click', () => {
      state.sceneIndex = (state.sceneIndex + 1) % 3;
      showOsd(t('osd.scene', { name: t(`scene.${state.sceneIndex}`) }));
    });
  }

  if (el.btnHittest) {
    el.btnHittest.addEventListener('click', () => {
      state.debugHitTest = !state.debugHitTest;
      el.body.classList.toggle('debug-hittest', state.debugHitTest);
      el.btnHittest.classList.toggle('active', state.debugHitTest);
      showOsd(t(state.debugHitTest ? 'osd.hittestOn' : 'osd.hittestOff'));
    });
  }

  // ------------------------------------------------------------------------
  // Local Video Drop / Picker
  // ------------------------------------------------------------------------
  function loadLocalFile(file) {
    if (!file) return;
    if (isWebViewHost) {
      bridge.send('open_path', { path: file.name });
      return;
    }

    const url = URL.createObjectURL(file);
    state.usingLocalVideo = true;
    state.hasMedia = true;
    el.body.classList.add('has-local-video');
    el.localVideo.src = url;
    el.localVideo.volume = clamp(state.volume / 100, 0, 1);
    el.localVideo.muted = state.muted;
    el.localVideo.playbackRate = SPEEDS[state.speedIndex];
    el.localVideo.play().then(() => {
      state.playing = true;
      syncUi();
    }).catch(() => {});

    el.mediaTitle.textContent = file.name;
    el.hdrLabel.textContent = 'LOCAL PREVIEW';
    renderChapters();
    renderPlaylist();
    showOsd(t('osd.localLoaded', { name: file.name }));
  }

  if (el.filePicker) {
    el.filePicker.addEventListener('change', (e) => {
      loadLocalFile(e.target.files?.[0]);
    });
  }

  let dragDepth = 0;
  window.addEventListener('dragenter', (e) => {
    e.preventDefault();
    dragDepth++;
    el.dropOverlay.classList.add('visible');
  });
  window.addEventListener('dragover', (e) => e.preventDefault());
  window.addEventListener('dragleave', () => {
    dragDepth = Math.max(0, dragDepth - 1);
    if (dragDepth === 0) el.dropOverlay.classList.remove('visible');
  });
  window.addEventListener('drop', (e) => {
    e.preventDefault();
    dragDepth = 0;
    el.dropOverlay.classList.remove('visible');
    const file = e.dataTransfer?.files?.[0];
    if (file) loadLocalFile(file);
  });

  // ------------------------------------------------------------------------
  // Stage Click, Double-Click & Wheel Gestures
  // ------------------------------------------------------------------------
  let clickTimer = null;
  window.addEventListener('click', (e) => {
    if (e.target.closest('.interactive')) return;
    if (state.popoverOpen) togglePopover(false);
    if (state.telemetryOpen) toggleTelemetry(false);
    if (state.themeStudioOpen) toggleThemeStudio(false);

    if (!state.hasMedia || e.clientY <= 72) return;

    clearTimeout(clickTimer);
    clickTimer = setTimeout(() => {
      togglePlay(true);
    }, 180);
  });

  window.addEventListener('dblclick', (e) => {
    if (e.target.closest('button, input, label, .hdr-badge, .pebble-dock, .popover-panel, .telemetry-card, .theme-studio, .playlist-drawer, .command-palette, .mount-modal')) {
      return;
    }
    clearTimeout(clickTimer);
    if (e.clientY <= 72 && isWebViewHost) {
      bridge.send('window_maximize');
      return;
    }
    if (state.hasMedia) {
      toggleFullscreen();
    }
  });

  window.addEventListener('wheel', (e) => {
    if (e.target.closest('.interactive')) return;
    const delta = e.deltaY < 0 ? 5 : -5;
    setVolume(state.volume + delta);
    showOsd(t('osd.volume', { vol: state.volume }));
    wakeUi();
  }, { passive: true });

  // ------------------------------------------------------------------------
  // Command Palette (Ctrl+K)
  // ------------------------------------------------------------------------
  function buildCommands() {
    const cmds = [
      { label: t('cmd.openFile'), hint: 'Ctrl+O', run: triggerOpenFile },
      { label: t('cmd.openMount'), hint: 'Ctrl+U', run: () => toggleMountModal(true) },
      { label: t('cmd.openSub'), hint: 'Sub', run: () => bridge.send('open_subtitle_dialog') },
      { label: t('cmd.play'), hint: 'Space', run: () => togglePlay(true) },
      { label: t('cmd.screenshot'), hint: 'S', run: () => bridge.send('take_screenshot') },
      { label: t('cmd.stepFwd'), hint: '.', run: () => { bridge.send('step_frame', { forward: true }); showOsd(t('osd.frameFwd')); } },
      { label: t('cmd.stepBack'), hint: ',', run: () => { bridge.send('step_frame', { forward: false }); showOsd(t('osd.frameBack')); } },
      { label: t('cmd.rotate'), hint: 'R', run: rotateVideo },
      { label: t('cmd.nextChap'), hint: 'PgDn', run: () => bridge.send('jump_chapter', { delta: 1 }) },
      { label: t('cmd.prevChap'), hint: 'PgUp', run: () => bridge.send('jump_chapter', { delta: -1 }) },
      { label: t('cmd.mode'), hint: 'D', run: () => setMode(state.mode === 'night' ? 'day' : 'night', true) },
      { label: t('cmd.theme'), hint: 'G', run: () => toggleThemeStudio(true) },
      { label: t('cmd.lang'), hint: '中 / EN', run: toggleLanguage },
      { label: t('cmd.fullscreen'), hint: t('cmd.fullscreenHint'), run: toggleFullscreen },
      { label: t('cmd.telemetry'), hint: 'Tab', run: () => toggleTelemetry() },
      { label: t('cmd.playlist'), hint: 'P', run: () => togglePlaylist() },
      { label: t('cmd.rememberPos'), hint: state.rememberPosition ? t('pop.on') : t('pop.off'), run: () => toggleRememberPosition() },
      { label: t('cmd.ab'), hint: 'L', run: cycleAbLoop },
      { label: t('cmd.boost'), hint: 'B', run: () => toggleAudioBoost() },
      {
        label: t('cmd.sub'),
        hint: 'C',
        run: () => {
          const off = el.body.classList.toggle('subtitles-off');
          showOsd(t(off ? 'osd.subHidden' : 'osd.subShown'));
          bridge.send('toggle_subtitles', { visible: !off });
        }
      }
    ];

    if (isWebViewHost) {
      cmds.push(
        { label: t('cmd.registerShell'), hint: 'Shell', run: () => bridge.send('register_shell') },
        { label: t('cmd.unregisterShell'), hint: 'Shell', run: () => bridge.send('unregister_shell') }
      );
    }

    if (!state.usingLocalVideo && state.chapters.length > 0) {
      for (const ch of state.chapters) {
        cmds.push({
          label: t('cmd.chapter', { label: ch.label }),
          hint: formatTime(ch.time),
          run: () => {
            seekTo(ch.time);
            showOsd(ch.label);
          }
        });
      }
    }
    return cmds;
  }

  let paletteCommands = [];
  let paletteIndex = 0;

  function isMediaUrlOrPath(raw) {
    return (
      /^(https?|rtsp|rtmp|smb|file|pebble-mount):\/\//i.test(raw) ||
      /^[a-zA-Z]:[\\/]/.test(raw) ||
      raw.startsWith('\\\\')
    );
  }

  function renderPaletteList() {
    const raw = el.paletteInput.value.trim();
    const q = raw.toLowerCase();
    const all = buildCommands();
    paletteCommands = q
      ? all.filter((c) => c.label.toLowerCase().includes(q) || c.hint.toLowerCase().includes(q))
      : all;
    if (raw && isMediaUrlOrPath(raw)) {
      paletteCommands.unshift({
        label: t('cmd.openUrl', { url: raw }),
        hint: 'Enter',
        run: () => bridge.send('open_url', { url: raw })
      });
    }
    paletteIndex = clamp(paletteIndex, 0, Math.max(0, paletteCommands.length - 1));

    el.paletteList.innerHTML = '';
    paletteCommands.forEach((cmd, idx) => {
      const li = document.createElement('li');
      li.className = `palette-item ${idx === paletteIndex ? 'active' : ''}`;
      li.innerHTML = `
        <span class="palette-item-label">${cmd.label}</span>
        <span class="palette-item-hint">${cmd.hint}</span>
      `;
      li.addEventListener('click', () => {
        cmd.run();
        togglePalette(false);
      });
      el.paletteList.appendChild(li);
    });
  }

  function togglePalette(force) {
    state.paletteOpen = force ?? !state.paletteOpen;
    el.paletteBackdrop.classList.toggle('open', state.paletteOpen);
    if (state.paletteOpen) {
      el.paletteInput.value = '';
      paletteIndex = 0;
      renderPaletteList();
      requestAnimationFrame(() => el.paletteInput.focus());
    }
    wakeUi();
    bridge.syncHitRects();
  }

  el.btnPaletteOpen.addEventListener('click', () => togglePalette(true));
  el.paletteBackdrop.addEventListener('click', (e) => {
    if (e.target === el.paletteBackdrop) togglePalette(false);
  });
  el.paletteInput.addEventListener('input', () => {
    paletteIndex = 0;
    renderPaletteList();
  });

  window.addEventListener('paste', (e) => {
    if (!isWebViewHost || state.paletteOpen || state.mountModalOpen || e.target?.tagName === 'INPUT') return;
    const text = (e.clipboardData?.getData('text') || '').trim().replace(/^["']|["']$/g, '');
    if (text && isMediaUrlOrPath(text)) {
      bridge.send('open_url', { url: text });
    }
  });

  // ------------------------------------------------------------------------
  // Keyboard Shortcuts
  // ------------------------------------------------------------------------
  window.addEventListener('keydown', (e) => {
    if (state.mountModalOpen) {
      if (e.key === 'Escape') {
        e.preventDefault();
        if (state.mount.view === 'form') {
          showMountBrowserView();
        } else {
          toggleMountModal(false);
        }
        return;
      }
      if (e.target && e.target.tagName === 'INPUT') {
        if (e.key === 'Enter') {
          if (e.target === el.mountUrlInput) {
            e.preventDefault();
            submitDirectStreamUrl();
          } else if (e.target === el.mountFilterInput) {
            e.preventDefault();
            activateMountEntryAt(state.mount.entryIndex);
          } else if (state.mount.view === 'form') {
            e.preventDefault();
            saveMountForm();
          }
        }
        return;
      }
      if (state.mount.view === 'browser') {
        const list = getFilteredMountEntries();
        if (e.key === 'ArrowDown' && list.length > 0) {
          e.preventDefault();
          state.mount.entryIndex = (state.mount.entryIndex + 1) % list.length;
          renderMountEntries();
        } else if (e.key === 'ArrowUp' && list.length > 0) {
          e.preventDefault();
          state.mount.entryIndex = (state.mount.entryIndex - 1 + list.length) % list.length;
          renderMountEntries();
        } else if (e.key === 'Enter') {
          e.preventDefault();
          activateMountEntryAt(state.mount.entryIndex);
        } else if (e.key === 'Backspace') {
          e.preventDefault();
          navigateMountUp();
        }
      }
      return;
    }

    if (e.target && e.target.tagName === 'INPUT' && !state.paletteOpen) {
      if (e.key === 'Escape' || e.key === 'Enter') e.target.blur();
      return;
    }
    if ((e.ctrlKey || e.metaKey) && e.key.toLowerCase() === 'k') {
      e.preventDefault();
      togglePalette();
      return;
    }
    if ((e.ctrlKey || e.metaKey) && e.key.toLowerCase() === 'u') {
      e.preventDefault();
      toggleMountModal(true);
      return;
    }
    if ((e.ctrlKey || e.metaKey) && e.key.toLowerCase() === 'o') {
      e.preventDefault();
      triggerOpenFile();
      return;
    }

    if (state.paletteOpen) {
      if (e.key === 'Escape') {
        togglePalette(false);
      } else if (e.key === 'ArrowDown') {
        e.preventDefault();
        paletteIndex = (paletteIndex + 1) % Math.max(1, paletteCommands.length);
        renderPaletteList();
      } else if (e.key === 'ArrowUp') {
        e.preventDefault();
        paletteIndex = (paletteIndex - 1 + Math.max(1, paletteCommands.length)) % Math.max(1, paletteCommands.length);
        renderPaletteList();
      } else if (e.key === 'Enter' && paletteCommands[paletteIndex]) {
        e.preventDefault();
        paletteCommands[paletteIndex].run();
        togglePalette(false);
      }
      return;
    }

    const uiWasVisible = el.body.classList.contains('ui-visible');
    let skipWake = false;

    switch (e.key) {
      case ' ':
        e.preventDefault();
        togglePlay(true, uiWasVisible);
        if (!uiWasVisible) skipWake = true;
        break;
      case 'ArrowLeft':
        e.preventDefault();
        stepSeek(-1);
        if (!uiWasVisible) skipWake = true;
        break;
      case 'ArrowRight':
        e.preventDefault();
        stepSeek(1);
        if (!uiWasVisible) skipWake = true;
        break;
      case 'ArrowUp':
        e.preventDefault();
        setVolume(state.volume + 5);
        showOsd(t('osd.volume', { vol: state.volume }));
        break;
      case 'ArrowDown':
        e.preventDefault();
        setVolume(state.volume - 5);
        showOsd(t('osd.volume', { vol: state.volume }));
        break;
      case 'm':
      case 'M':
        state.muted = !state.muted;
        syncUi();
        showOsd(state.muted ? t('osd.muted') : t('osd.volume', { vol: state.volume }));
        bridge.send('set_volume', { volume: state.volume, muted: state.muted });
        break;
      case 'b':
      case 'B':
        toggleAudioBoost();
        break;
      case 'd':
      case 'D':
        setMode(state.mode === 'night' ? 'day' : 'night', true);
        break;
      case 'g':
      case 'G':
        toggleThemeStudio();
        break;
      case 'f':
      case 'F':
        toggleFullscreen();
        break;
      case 't':
      case 'T':
        el.btnPin.click();
        break;
      case 'p':
      case 'P':
        togglePlaylist();
        break;
      case 'l':
      case 'L':
        cycleAbLoop();
        break;
      case 'c':
      case 'C': {
        const off = el.body.classList.toggle('subtitles-off');
        showOsd(t(off ? 'osd.subHidden' : 'osd.subShown'));
        bridge.send('toggle_subtitles', { visible: !off });
        break;
      }
      case 's':
      case 'S':
        bridge.send('take_screenshot');
        break;
      case 'r':
      case 'R':
        rotateVideo();
        break;
      case '.':
        bridge.send('step_frame', { forward: true });
        showOsd(t('osd.frameFwd'));
        break;
      case ',':
        bridge.send('step_frame', { forward: false });
        showOsd(t('osd.frameBack'));
        break;
      case 'z':
      case 'Z':
        adjustSubDelay(-0.1);
        break;
      case 'x':
      case 'X':
        adjustSubDelay(0.1);
        break;
      case 'PageDown':
        e.preventDefault();
        bridge.send('jump_chapter', { delta: 1 });
        break;
      case 'PageUp':
        e.preventDefault();
        bridge.send('jump_chapter', { delta: -1 });
        break;
      case 'Tab':
        e.preventDefault();
        toggleTelemetry();
        break;
      case 'Escape':
        if (state.popoverOpen) togglePopover(false);
        if (state.playlistOpen) togglePlaylist(false);
        if (state.telemetryOpen) toggleTelemetry(false);
        if (state.themeStudioOpen) toggleThemeStudio(false);
        break;
    }
    if (!skipWake) wakeUi();
  });

  // ------------------------------------------------------------------------
  // Inbound C++ Host Messages (libmpv -> WebView2 UI)
  // ------------------------------------------------------------------------
  bridge.on('media_loaded', (msg) => {
    state.hasMedia = true;
    state.usingLocalVideo = false;
    if (Number.isFinite(msg.duration)) state.duration = msg.duration;
    if (Number.isFinite(msg.currentTime)) state.currentTime = msg.currentTime;
    state.chapters = Array.isArray(msg.chapters) ? msg.chapters : [];
    el.mediaTitle.textContent = msg.title || '';
    el.hdrLabel.textContent = msg.hdrLabel || 'SDR';
    renderChapters();
    syncUi();
    wakeUi();
  });

  bridge.on('playback_state', (msg) => {
    if (typeof msg.playing === 'boolean') state.playing = msg.playing;
    if (!state.scrubbing && Number.isFinite(msg.currentTime)) state.currentTime = msg.currentTime;
    if (Number.isFinite(msg.duration)) state.duration = msg.duration;
    if (Number.isFinite(msg.volume)) state.volume = msg.volume;
    if (typeof msg.muted === 'boolean') state.muted = msg.muted;
    if (Number.isFinite(msg.buffered)) state.buffered = msg.buffered;
    if (Number.isFinite(msg.speed)) {
      const idx = SPEEDS.indexOf(msg.speed);
      if (idx >= 0) state.speedIndex = idx;
    }
    syncUi();
  });

  bridge.on('tracks_updated', (msg) => {
    if (Array.isArray(msg.subtitles)) state.subtitles = msg.subtitles;
    if (Array.isArray(msg.audio)) state.audioTracks = msg.audio;
    if (msg.activeSubId) state.subTrack = msg.activeSubId;
    if (msg.activeAudioId) state.audioTrack = msg.activeAudioId;
    if (state.popoverOpen) renderPopover();
  });

  bridge.on('telemetry_updated', (msg) => {
    if (msg.decoder) el.teleDecoder.textContent = msg.decoder;
    if (msg.stream) el.teleStream.textContent = msg.stream;
    if (msg.colorSpace) el.teleColorSpace.textContent = msg.colorSpace;
    if (msg.toneMap) el.teleToneMap.textContent = msg.toneMap;
    if (msg.audio) el.teleAudio.textContent = msg.audio;
    if (msg.fps !== undefined) state.fps = String(msg.fps);
    if (msg.droppedFrames !== undefined) state.droppedFrames = Number(msg.droppedFrames) || 0;
    el.teleFps.textContent = t('telemetry.fpsValue', {
      fps: state.fps,
      dropped: state.droppedFrames
    });
  });

  bridge.on('playlist_updated', (msg) => {
    if (Array.isArray(msg.items)) state.playlist = msg.items;
    if (Number.isInteger(msg.activeIndex)) state.trackIndex = msg.activeIndex;
    renderPlaylist();
  });

  bridge.on('settings_updated', (msg) => {
    if (typeof msg.rememberPosition === 'boolean') {
      state.rememberPosition = msg.rememberPosition;
      localStorage.setItem('pebble.rememberPos', state.rememberPosition ? '1' : '0');
      syncUi();
      renderPlaylist();
    }
  });

  bridge.on('window_state', (msg) => {
    if (typeof msg.maximized === 'boolean') state.maximized = msg.maximized;
    if (typeof msg.fullscreen === 'boolean') state.fullscreen = msg.fullscreen;
    if (typeof msg.pinned === 'boolean') {
      state.pinned = msg.pinned;
      el.btnPin.classList.toggle('pinned', state.pinned);
    }
    syncUi();
  });

  bridge.on('host_osd', (msg) => {
    if (msg.text) showOsd(msg.text);
  });

  // ------------------------------------------------------------------------
  // Network Mount Hub (WebDAV / AList / SMB / HTTP Index)
  // ------------------------------------------------------------------------
  function formatBytes(bytes) {
    if (!Number.isFinite(bytes) || bytes <= 0) return '0 B';
    const units = ['B', 'KB', 'MB', 'GB', 'TB'];
    const exp = Math.min(units.length - 1, Math.floor(Math.log(bytes) / Math.log(1024)));
    const val = bytes / Math.pow(1024, exp);
    return `${val >= 100 ? val.toFixed(0) : val >= 10 ? val.toFixed(1) : val.toFixed(2)} ${units[exp]}`;
  }

  function nextMountReqId() {
    state.mount.reqSeq += 1;
    return `mreq_${Date.now()}_${state.mount.reqSeq}`;
  }

  function protoBadgeText(proto) {
    if (proto === 'alist') return 'AList';
    if (proto === 'smb') return 'SMB';
    if (proto === 'http') return 'HTTP';
    return 'WebDAV';
  }

  function updateFormProtocolFields(proto) {
    state.mount.formProtocol = proto;
    if (el.mountProtoTabs) {
      el.mountProtoTabs.querySelectorAll('.mount-proto-btn').forEach((btn) => {
        btn.classList.toggle('active', btn.dataset.proto === proto);
      });
    }
    if (el.mfUrlLabel) {
      el.mfUrlLabel.textContent = proto === 'smb' ? t('mount.fieldSmbUrl') : t('mount.fieldUrl');
    }
    if (el.mfUrl) {
      if (proto === 'webdav') el.mfUrl.placeholder = 'https://192.168.1.100:5006/dav';
      else if (proto === 'alist') el.mfUrl.placeholder = 'http://127.0.0.1:5244';
      else if (proto === 'smb') el.mfUrl.placeholder = '\\\\192.168.1.100\\Media';
      else el.mfUrl.placeholder = 'https://files.example.com/movies/';
    }
    if (el.mfTokenField) el.mfTokenField.hidden = proto !== 'alist';
    if (el.mfTlsRow) el.mfTlsRow.hidden = proto === 'smb';
    if (el.mfUaField) el.mfUaField.hidden = proto === 'smb';
  }

  function showMountFormView(profile = null) {
    state.mount.view = 'form';
    state.mount.editingId = profile ? profile.id : '';
    if (el.mountBrowserView) el.mountBrowserView.hidden = true;
    if (el.mountFormView) el.mountFormView.hidden = false;
    if (el.mountFormTitle) {
      el.mountFormTitle.textContent = profile ? t('mount.formEditTitle') : t('mount.formAddTitle');
    }
    const proto = profile ? (profile.protocol || 'webdav') : 'webdav';
    updateFormProtocolFields(proto);
    if (el.mfName) el.mfName.value = profile ? (profile.name || '') : '';
    if (el.mfUrl) el.mfUrl.value = profile ? (profile.url || '') : '';
    if (el.mfBasepath) el.mfBasepath.value = profile ? (profile.basePath || '/') : '/';
    if (el.mfUa) el.mfUa.value = profile ? (profile.userAgent || '') : '';
    if (el.mfUser) el.mfUser.value = profile ? (profile.username || '') : '';
    if (el.mfPass) el.mfPass.value = profile ? (profile.password || '') : '';
    if (el.mfToken) el.mfToken.value = profile ? (profile.token || '') : '';
    if (el.mfIgnoreTls) el.mfIgnoreTls.checked = profile ? Boolean(profile.ignoreTls) : false;
    if (el.mfTestStatus) {
      el.mfTestStatus.hidden = true;
      el.mfTestStatus.className = 'mount-test-status';
      el.mfTestStatus.textContent = '';
    }
    requestAnimationFrame(() => el.mfName?.focus());
    bridge.syncHitRects();
  }

  function showMountBrowserView() {
    state.mount.view = 'browser';
    if (el.mountFormView) el.mountFormView.hidden = true;
    if (el.mountBrowserView) el.mountBrowserView.hidden = false;
    renderMountBrowser();
    bridge.syncHitRects();
  }

  function collectMountFormProfile() {
    return {
      id: state.mount.editingId || '',
      name: (el.mfName?.value || '').trim(),
      protocol: state.mount.formProtocol,
      url: (el.mfUrl?.value || '').trim(),
      basePath: (el.mfBasepath?.value || '/').trim() || '/',
      username: el.mfUser?.value || '',
      password: el.mfPass?.value || '',
      token: el.mfToken?.value || '',
      ignoreTls: Boolean(el.mfIgnoreTls?.checked),
      userAgent: (el.mfUa?.value || '').trim()
    };
  }

  function testMountForm() {
    const profile = collectMountFormProfile();
    if (!profile.url) {
      if (el.mfTestStatus) {
        el.mfTestStatus.textContent = t('mount.urlRequired');
        el.mfTestStatus.className = 'mount-test-status err';
        el.mfTestStatus.hidden = false;
      }
      el.mfUrl?.focus();
      return;
    }
    const reqId = nextMountReqId();
    state.mount.activeTestReqId = reqId;
    if (el.mfTestStatus) {
      el.mfTestStatus.textContent = t('mount.testing');
      el.mfTestStatus.className = 'mount-test-status';
      el.mfTestStatus.hidden = false;
    }
    bridge.send('mount_test', { ...profile, requestId: reqId });
  }

  function saveMountForm() {
    const profile = collectMountFormProfile();
    if (!profile.url) {
      if (el.mfTestStatus) {
        el.mfTestStatus.textContent = t('mount.urlRequired');
        el.mfTestStatus.className = 'mount-test-status err';
        el.mfTestStatus.hidden = false;
      }
      el.mfUrl?.focus();
      return;
    }
    bridge.send('mount_save', profile);
  }

  function renderMountList() {
    if (!el.mountList) return;
    el.mountList.innerHTML = '';
    const mounts = state.mount.mounts || [];
    if (mounts.length === 0) {
      const empty = document.createElement('li');
      empty.className = 'mount-empty-side';
      empty.textContent = t('mount.emptyMounts');
      el.mountList.appendChild(empty);
      return;
    }

    mounts.forEach((m) => {
      const li = document.createElement('li');
      const isSelected = m.id === state.mount.selectedId;
      li.className = `mount-card ${isSelected ? 'active' : ''}`;
      li.innerHTML = `
        <div class="mount-card-top">
          <span class="mount-card-name"></span>
          <span class="mount-proto-badge"></span>
        </div>
        <span class="mount-card-url"></span>
        <div class="mount-card-actions">
          <button type="button" class="mount-mini-link" data-act="edit"></button>
          <button type="button" class="mount-mini-link danger" data-act="del"></button>
        </div>
      `;
      li.querySelector('.mount-card-name').textContent = m.name || m.url;
      li.querySelector('.mount-proto-badge').textContent = protoBadgeText(m.protocol);
      li.querySelector('.mount-card-url').textContent = m.url;
      const editBtn = li.querySelector('[data-act="edit"]');
      const delBtn = li.querySelector('[data-act="del"]');
      editBtn.textContent = t('mount.edit');
      delBtn.textContent = t('mount.delete');

      editBtn.addEventListener('click', (e) => {
        e.stopPropagation();
        showMountFormView(m);
      });
      delBtn.addEventListener('click', (e) => {
        e.stopPropagation();
        bridge.send('mount_delete', { id: m.id });
        if (state.mount.selectedId === m.id) {
          state.mount.selectedId = '';
          state.mount.entries = [];
          state.mount.error = '';
          renderMountBrowser();
        }
      });
      li.addEventListener('click', () => selectMount(m.id));
      el.mountList.appendChild(li);
    });
  }

  function selectMount(mountId, pathOverride = null) {
    state.mount.selectedId = mountId;
    localStorage.setItem('pebble.lastMountId', mountId);
    const targetPath = pathOverride ?? state.mount.lastPaths[mountId] ?? '/';
    showMountBrowserView();
    renderMountList();
    browseMountPath(mountId, targetPath);
  }

  function browseMountPath(mountId, path) {
    if (!mountId) return;
    const normPath = path || '/';
    state.mount.currentPath = normPath;
    state.mount.lastPaths[mountId] = normPath;
    state.mount.loading = true;
    state.mount.error = '';
    state.mount.entries = [];
    state.mount.entryIndex = 0;
    if (el.mountFilterInput) el.mountFilterInput.value = '';
    const reqId = nextMountReqId();
    state.mount.activeReqId = reqId;
    renderMountBrowser();
    bridge.send('mount_browse', { mountId, path: normPath, requestId: reqId });
  }

  function navigateMountUp() {
    if (!state.mount.selectedId) return;
    const cur = state.mount.currentPath || '/';
    if (cur === '/') return;
    const idx = cur.lastIndexOf('/');
    const parent = idx <= 0 ? '/' : cur.slice(0, idx);
    browseMountPath(state.mount.selectedId, parent);
  }

  function getFilteredMountEntries() {
    const entries = state.mount.entries || [];
    const q = (el.mountFilterInput?.value || '').trim().toLowerCase();
    if (!q) return entries;
    return entries.filter((item) => item.name.toLowerCase().includes(q));
  }

  function renderMountBreadcrumbs() {
    if (!el.mountBreadcrumbs) return;
    el.mountBreadcrumbs.innerHTML = '';
    const activeMount = (state.mount.mounts || []).find((m) => m.id === state.mount.selectedId);
    if (!activeMount) return;

    const cur = state.mount.currentPath || '/';
    const parts = cur === '/' ? [] : cur.split('/').filter(Boolean);

    const addCrumb = (label, targetPath, isLast) => {
      const btn = document.createElement('button');
      btn.type = 'button';
      btn.className = `mount-crumb ${isLast ? 'current' : ''}`;
      btn.textContent = label;
      if (!isLast) {
        btn.addEventListener('click', () => browseMountPath(activeMount.id, targetPath));
      }
      el.mountBreadcrumbs.appendChild(btn);
    };

    addCrumb(activeMount.name || '/', '/', parts.length === 0);
    let acc = '';
    parts.forEach((seg, idx) => {
      const sep = document.createElement('span');
      sep.className = 'mount-crumb-sep';
      sep.textContent = '/';
      el.mountBreadcrumbs.appendChild(sep);
      acc += `/${seg}`;
      addCrumb(seg, acc, idx === parts.length - 1);
    });
  }

  function activateMountEntry(entry) {
    if (!entry || !state.mount.selectedId) return;
    if (entry.isDir) {
      browseMountPath(state.mount.selectedId, entry.path);
      return;
    }
    toggleMountModal(false);
    showOsd(t('osd.connecting', { target: trackShortName(entry.name) }));
    bridge.send('mount_play', {
      mountId: state.mount.selectedId,
      path: entry.path,
      queueFolder: state.mount.queueFolder
    });
  }

  function activateMountEntryAt(idx) {
    const list = getFilteredMountEntries();
    if (idx >= 0 && idx < list.length) {
      activateMountEntry(list[idx]);
    }
  }

  function renderMountEntries() {
    if (!el.mountEntryList || !el.mountBrowserState) return;
    const list = getFilteredMountEntries();
    el.mountEntryList.innerHTML = '';

    if (!state.mount.selectedId) {
      el.mountBrowserState.hidden = false;
      el.mountBrowserState.className = 'mount-state-box';
      el.mountBrowserState.textContent = t('mount.selectPrompt');
      return;
    }
    if (state.mount.loading) {
      el.mountBrowserState.hidden = false;
      el.mountBrowserState.className = 'mount-state-box';
      el.mountBrowserState.textContent = t('mount.loading');
      return;
    }
    if (state.mount.error) {
      el.mountBrowserState.hidden = false;
      el.mountBrowserState.className = 'mount-state-box error';
      el.mountBrowserState.innerHTML = '';
      const msgSpan = document.createElement('span');
      msgSpan.textContent = state.mount.error;
      const retryBtn = document.createElement('button');
      retryBtn.type = 'button';
      retryBtn.className = 'mount-chip-btn';
      retryBtn.textContent = t('mount.retry');
      retryBtn.addEventListener('click', () => browseMountPath(state.mount.selectedId, state.mount.currentPath));
      el.mountBrowserState.appendChild(msgSpan);
      el.mountBrowserState.appendChild(retryBtn);
      return;
    }
    if (list.length === 0) {
      el.mountBrowserState.hidden = false;
      el.mountBrowserState.className = 'mount-state-box';
      el.mountBrowserState.textContent = t('mount.emptyDir');
      return;
    }

    el.mountBrowserState.hidden = true;
    state.mount.entryIndex = clamp(state.mount.entryIndex, 0, list.length - 1);

    list.forEach((entry, idx) => {
      const li = document.createElement('li');
      li.className = `mount-entry ${entry.isDir ? 'dir' : 'media'} ${idx === state.mount.entryIndex ? 'active' : ''}`;
      li.title = entry.name;

      const iconSvg = entry.isDir
        ? '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.8" stroke-linecap="round" stroke-linejoin="round"><path d="M3 7a2 2 0 0 1 2-2h4.2l1.8 2H19a2 2 0 0 1 2 2v8a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2V7z"/></svg>'
        : '<svg viewBox="0 0 24 24" fill="currentColor"><path d="M8 5.6c0-.8.9-1.3 1.6-.9l9.7 6.4c.6.4.6 1.4 0 1.8l-9.7 6.4c-.7.4-1.6-.1-1.6-.9V5.6z"/></svg>';

      li.innerHTML = `
        <span class="mount-entry-icon">${iconSvg}</span>
        <span class="mount-entry-name"></span>
        <span class="mount-entry-ext" hidden></span>
        <span class="mount-entry-size"></span>
      `;
      li.querySelector('.mount-entry-name').textContent = entry.name;
      const extEl = li.querySelector('.mount-entry-ext');
      if (!entry.isDir && entry.ext) {
        extEl.textContent = entry.ext;
        extEl.hidden = false;
      }
      li.querySelector('.mount-entry-size').textContent = !entry.isDir && entry.sizeBytes > 0 ? formatBytes(entry.sizeBytes) : '';
      li.addEventListener('click', () => activateMountEntry(entry));
      el.mountEntryList.appendChild(li);
    });
  }

  function renderMountBrowser() {
    if (el.btnMountUp) {
      el.btnMountUp.disabled = !state.mount.selectedId || (state.mount.currentPath || '/') === '/';
    }
    if (el.btnMountRefresh) {
      el.btnMountRefresh.disabled = !state.mount.selectedId || state.mount.loading;
    }
    if (el.btnMountQueueFolder) {
      el.btnMountQueueFolder.classList.toggle('active', state.mount.queueFolder);
    }
    renderMountBreadcrumbs();
    if (el.mountBrowserMeta) {
      if (!state.mount.selectedId || state.mount.loading || state.mount.error) {
        el.mountBrowserMeta.textContent = '';
      } else {
        const dirs = state.mount.entries.filter((e) => e.isDir).length;
        const media = state.mount.entries.length - dirs;
        const parts = [t('mount.dirStats', { dirs, media })];
        if (state.mount.subtitleCount > 0) {
          parts.push(t('mount.subStats', { subs: state.mount.subtitleCount }));
        }
        el.mountBrowserMeta.textContent = parts.join(' · ');
      }
    }
    renderMountEntries();
  }

  function toggleMountModal(force) {
    state.mountModalOpen = force ?? !state.mountModalOpen;
    if (el.mountBackdrop) {
      el.mountBackdrop.classList.toggle('open', state.mountModalOpen);
      el.mountBackdrop.setAttribute('aria-hidden', state.mountModalOpen ? 'false' : 'true');
    }
    if (state.mountModalOpen) {
      if (state.mount.mounts.length === 0) {
        showMountFormView(null);
      } else {
        showMountBrowserView();
        renderMountList();
        const hasSelected = state.mount.mounts.some((m) => m.id === state.mount.selectedId);
        if (!hasSelected) {
          selectMount(state.mount.mounts[0].id);
        } else if (state.mount.entries.length === 0 && !state.mount.loading) {
          browseMountPath(state.mount.selectedId, state.mount.currentPath || '/');
        }
      }
    }
    wakeUi();
    bridge.syncHitRects();
  }

  function submitDirectStreamUrl() {
    if (!el.mountUrlInput) return;
    const raw = el.mountUrlInput.value.trim().replace(/^["']|["']$/g, '');
    if (!raw) return;
    toggleMountModal(false);
    bridge.send('open_url', { url: raw });
    showOsd(t('osd.connecting', { target: trackShortName(raw) }));
  }

  if (el.mountBackdrop) {
    el.mountBackdrop.addEventListener('click', (e) => {
      if (e.target === el.mountBackdrop) toggleMountModal(false);
    });
  }
  if (el.btnMountClose) el.btnMountClose.addEventListener('click', () => toggleMountModal(false));
  if (el.btnMountAdd) el.btnMountAdd.addEventListener('click', () => showMountFormView(null));
  if (el.btnMountUp) el.btnMountUp.addEventListener('click', navigateMountUp);
  if (el.btnMountRefresh) {
    el.btnMountRefresh.addEventListener('click', () => {
      if (state.mount.selectedId) browseMountPath(state.mount.selectedId, state.mount.currentPath);
    });
  }
  if (el.mountFilterInput) {
    el.mountFilterInput.addEventListener('input', () => {
      state.mount.entryIndex = 0;
      renderMountEntries();
    });
  }
  if (el.btnMountQueueFolder) {
    el.btnMountQueueFolder.addEventListener('click', () => {
      state.mount.queueFolder = !state.mount.queueFolder;
      localStorage.setItem('pebble.mountQueueFolder', state.mount.queueFolder ? '1' : '0');
      el.btnMountQueueFolder.classList.toggle('active', state.mount.queueFolder);
    });
  }
  if (el.btnMountUrlGo) el.btnMountUrlGo.addEventListener('click', submitDirectStreamUrl);
  if (el.mountProtoTabs) {
    el.mountProtoTabs.querySelectorAll('.mount-proto-btn').forEach((btn) => {
      btn.addEventListener('click', () => updateFormProtocolFields(btn.dataset.proto || 'webdav'));
    });
  }
  if (el.btnMfTest) el.btnMfTest.addEventListener('click', testMountForm);
  if (el.btnMfCancel) el.btnMfCancel.addEventListener('click', showMountBrowserView);
  if (el.btnMfSave) el.btnMfSave.addEventListener('click', saveMountForm);

  bridge.on('mount_list', (msg) => {
    state.mount.mounts = Array.isArray(msg.mounts) ? msg.mounts : [];
    renderMountList();
  });

  bridge.on('mount_saved', (msg) => {
    if (msg.id) {
      selectMount(msg.id, '/');
    } else {
      showMountBrowserView();
    }
  });

  bridge.on('mount_test_result', (msg) => {
    if (msg.requestId && msg.requestId !== state.mount.activeTestReqId) return;
    if (!el.mfTestStatus) return;
    el.mfTestStatus.hidden = false;
    if (msg.ok) {
      el.mfTestStatus.className = 'mount-test-status ok';
      el.mfTestStatus.textContent = t('mount.testOk', {
        ms: Number(msg.latencyMs) || 0,
        count: Number(msg.entryCount) || 0
      });
    } else {
      el.mfTestStatus.className = 'mount-test-status err';
      el.mfTestStatus.textContent = t('mount.testFail', { err: msg.error || 'Unknown error' });
    }
  });

  bridge.on('mount_browse_result', (msg) => {
    if (msg.requestId && msg.requestId !== state.mount.activeReqId) return;
    state.mount.loading = false;
    state.mount.currentPath = msg.path || '/';
    state.mount.subtitleCount = Number(msg.subtitleCount) || 0;
    if (msg.ok) {
      state.mount.error = '';
      state.mount.entries = Array.isArray(msg.entries) ? msg.entries : [];
    } else {
      state.mount.error = msg.error || 'Failed to list directory';
      state.mount.entries = [];
    }
    renderMountBrowser();
  });

  function stopPlayback() {
    if (!state.hasMedia) return;
    if (state.usingLocalVideo) {
      el.localVideo.pause();
      el.localVideo.removeAttribute('src');
      el.localVideo.load();
      state.usingLocalVideo = false;
      el.body.classList.remove('has-local-video');
    }
    state.hasMedia = false;
    state.playing = false;
    state.currentTime = 0;
    state.duration = 0;
    state.buffered = 0;
    state.chapters = [];
    state.subtitles = [];
    state.audioTracks = [];
    state.abMode = 'none';
    state.abA = null;
    state.abB = null;
    if (el.hdrLabel) el.hdrLabel.textContent = 'SDR';
    renderChapters();
    renderBufferedBar();
    syncUi();
    wakeUi();
    bridge.send('stop_playback');
    bridge.syncHitRects();
    showOsd(t('osd.stopped'));
  }

  bridge.on('drag_state', (msg) => {
    el.dropOverlay.classList.toggle('visible', Boolean(msg.active));
  });

  // ------------------------------------------------------------------------
  // Initialize
  // ------------------------------------------------------------------------
  applyAppearance(false);
  applyLanguage(false);
  renderChapters();
  wakeUi();

  bridge.send('ready', {
    lang: getLang(),
    mode: state.mode,
    accent: state.accent,
    volume: state.volume,
    audioBoost: state.audioBoost
  });
})();
