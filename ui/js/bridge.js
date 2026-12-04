/* ==========================================================================
   Pebble Media Player — Bidirectional WebView2 Host Bridge & Hit-Test Sync
   ========================================================================== */

(() => {
  'use strict';

  const isWebViewHost = Boolean(window.chrome && window.chrome.webview);
  const listeners = new Map();
  let lastPointerInteractive = null;
  let lastRectsSignature = '';
  let rectRafId = null;

  function send(type, payload = {}) {
    if (!isWebViewHost) return;
    window.chrome.webview.postMessage({ type, ...payload });
  }

  function on(type, handler) {
    if (!listeners.has(type)) {
      listeners.set(type, new Set());
    }
    listeners.get(type).add(handler);
    return () => listeners.get(type)?.delete(handler);
  }

  function dispatch(msg) {
    if (!msg || typeof msg !== 'object') return;
    const handlers = listeners.get(msg.type);
    if (!handlers) return;
    for (const fn of handlers) {
      fn(msg);
    }
  }

  function collectInteractiveRects() {
    const dpr = window.devicePixelRatio || 1;
    const rects = [];
    const nodes = document.querySelectorAll('.interactive');

    for (const node of nodes) {
      const style = window.getComputedStyle(node);
      if (style.display === 'none' || style.visibility === 'hidden' || style.pointerEvents === 'none') {
        continue;
      }
      if (parseFloat(style.opacity) <= 0.02) continue;

      const r = node.getBoundingClientRect();
      if (r.width <= 1 || r.height <= 1) continue;

      rects.push({
        x: Math.round(r.left * dpr),
        y: Math.round(r.top * dpr),
        w: Math.round(r.width * dpr),
        h: Math.round(r.height * dpr)
      });
    }
    return rects;
  }

  function syncHitRects() {
    if (!isWebViewHost) return;
    if (rectRafId !== null) return;
    rectRafId = requestAnimationFrame(() => {
      rectRafId = null;
      const rects = collectInteractiveRects();
      const sig = JSON.stringify(rects);
      if (sig !== lastRectsSignature) {
        lastRectsSignature = sig;
        send('hit_rects', { rects, dpr: window.devicePixelRatio || 1 });
      }
    });
  }

  function reportPointerHit(target) {
    if (!isWebViewHost) return;
    const interactive = Boolean(target && target instanceof Element && target.closest('.interactive'));
    if (interactive !== lastPointerInteractive) {
      lastPointerInteractive = interactive;
      send('hit_test', { interactive });
    }
  }

  if (isWebViewHost) {
    window.chrome.webview.addEventListener('message', (event) => {
      const data = typeof event.data === 'string' ? JSON.parse(event.data) : event.data;
      dispatch(data);
    });

    window.addEventListener('pointermove', (e) => reportPointerHit(e.target), { passive: true });
    window.addEventListener('pointerover', (e) => reportPointerHit(e.target), { passive: true });
    window.addEventListener('pointerdown', (e) => reportPointerHit(e.target), { passive: true });
    window.addEventListener('resize', syncHitRects);
    window.addEventListener('transitionend', syncHitRects);
  }

  window.PebbleHost = { dispatch };
  window.PebbleBridge = {
    isWebViewHost,
    send,
    on,
    dispatch,
    syncHitRects
  };
})();
