/* Dia Tune-ups — Tweaks Store client (zero dependencies, repo-only policy). */
(() => {
  'use strict';

  const REPO_SLUG = 'jinanshm/DiaTune-ups';
  const STORE_BRANCH = 'gh-pages';
  const STATUS_FILTERS = ['all', 'stable', 'beta', 'experimental'];
  const VIDEO_EXT_RE = /\.(mp4|webm)$/i;
  const ALLOWED_MEDIA_EXTS = new Set(['png', 'jpg', 'jpeg', 'webp', 'gif', 'mp4', 'webm']);
  const MAX_IMAGE_BYTES = 10 * 1024 * 1024;
  const MAX_VIDEO_BYTES = 25 * 1024 * 1024;

  // Load licensed fonts securely:
  // - Production: injected at deploy time via FONTS_CSS_URL secret (never committed).
  // - Custom override: localStorage.setItem('diatweaks-fonts-css', 'https://...').
  // - Localhost preview only: auto-loads gitignored ./local-fonts/fonts.css if present.
  (function loadLicensedFonts() {
    if (document.getElementById('licensed-fonts-stylesheet')) return;
    const attach = (href) => {
      const link = document.createElement('link');
      link.id = 'licensed-fonts-stylesheet';
      link.rel = 'stylesheet';
      link.href = href;
      document.head.appendChild(link);
    };
    try {
      const custom = localStorage.getItem('diatweaks-fonts-css');
      if (custom && custom.startsWith('https://')) {
        attach(custom);
        return;
      }
    } catch (_) {}
    if (location.hostname === '127.0.0.1' || location.hostname === 'localhost') {
      fetch('local-fonts/fonts.css', { method: 'HEAD' })
        .then((r) => { if (r.ok) attach('local-fonts/fonts.css'); })
        .catch(() => {});
    }
  })();

  const state = {
    tweaks: [],
    view: 'library',
    tag: 'all',
    query: '',
    uploadedFile: null,
    uploadedObjectUrl: '',
  };

  function el(tag, attrs = {}, children = []) {
    const node = document.createElement(tag);
    for (const [k, v] of Object.entries(attrs)) {
      if (v === undefined || v === null || v === false) continue;
      if (k === 'className') node.className = v;
      else if (k === 'textContent') node.textContent = v;
      else if (k.startsWith('on') && typeof v === 'function') node.addEventListener(k.slice(2).toLowerCase(), v);
      else node.setAttribute(k, v === true ? '' : String(v));
    }
    for (const child of Array.isArray(children) ? children : [children]) {
      if (child === null || child === undefined || child === false) continue;
      node.appendChild(typeof child === 'string' ? document.createTextNode(child) : child);
    }
    return node;
  }

  function safeLocalPath(path, prefix) {
    if (typeof path !== 'string' || !path.startsWith(prefix) || path.includes('..') || path.includes('\\')) return '';
    return path;
  }

  function statusWord(tags = []) {
    for (const s of ['stable', 'beta', 'experimental', 'deprecated']) {
      if (tags.includes(s)) return s.charAt(0).toUpperCase() + s.slice(1);
    }
    return 'Community';
  }

  function formatMonth(iso) {
    const d = new Date(`${iso}T12:00:00Z`);
    if (Number.isNaN(d.getTime())) return 'Recent';
    return d.toLocaleDateString('en-US', { month: 'long', year: 'numeric', timeZone: 'UTC' });
  }

  function formatDate(iso) {
    const d = new Date(`${iso}T12:00:00Z`);
    if (Number.isNaN(d.getTime())) return iso || '';
    return d.toLocaleDateString('en-US', { month: 'long', day: 'numeric', year: 'numeric', timeZone: 'UTC' });
  }

  function slugify(text) {
    return String(text || '')
      .toLowerCase()
      .replace(/[^a-z0-9]+/g, '-')
      .replace(/^-+|-+$/g, '')
      .slice(0, 48);
  }

  function folderify(text) {
    return String(text || '')
      .replace(/[^A-Za-z0-9_-]+/g, '')
      .slice(0, 48) || 'MyTweak';
  }

  function buildMedia(tweak, controls = false) {
    const mediaPath = safeLocalPath(tweak.previewMedia || '', 'media/');
    if (mediaPath) {
      if (VIDEO_EXT_RE.test(mediaPath)) {
        return el('video', {
          src: mediaPath,
          muted: true,
          loop: true,
          playsinline: true,
          autoplay: true,
          controls,
          preload: 'metadata',
          'aria-label': `${tweak.name} preview`,
        });
      }
      return el('img', {
        src: mediaPath,
        alt: `${tweak.name} preview`,
        loading: controls ? 'eager' : 'lazy',
      });
    }
    const palette = tweak.palette || 'stone';
    return el('div', { className: `atm-cover atm-cover--${palette}`, 'aria-hidden': 'true' });
  }

  function switchView(view) {
    state.view = view === 'updates' ? 'updates' : 'library';
    document.querySelectorAll('[data-view]').forEach((sec) => {
      sec.hidden = sec.getAttribute('data-view') !== state.view;
    });
    document.querySelectorAll('[data-view-switch]').forEach((btn) => {
      const target = btn.getAttribute('data-view-switch');
      if (btn.classList.contains('nav-link') || btn.classList.contains('switch-btn')) {
        btn.classList.toggle('is-active', target === state.view);
      }
    });
    const anchor = document.getElementById(state.view === 'updates' ? 'updates' : 'browse');
    if (anchor) anchor.scrollIntoView({ behavior: 'smooth', block: 'start' });
  }

  function renderFilters() {
    const strip = document.getElementById('tag-strip');
    strip.innerHTML = '';
    STATUS_FILTERS.forEach((tag) => {
      const label = tag === 'all' ? 'All' : tag.charAt(0).toUpperCase() + tag.slice(1);
      strip.appendChild(el('button', {
        type: 'button',
        className: `filter-pill${state.tag === tag ? ' is-active' : ''}`,
        'aria-pressed': state.tag === tag ? 'true' : 'false',
        textContent: label,
        onClick: () => {
          state.tag = tag;
          renderFilters();
          renderLibrary();
        },
      }));
    });
  }

  function renderLibrary() {
    const grid = document.getElementById('catalog-grid');
    const empty = document.getElementById('empty-state');
    const q = state.query.trim().toLowerCase();

    const items = state.tweaks.filter((t) => {
      if (state.tag !== 'all' && !(t.tags || []).includes(state.tag)) return false;
      if (!q) return true;
      return [t.name, t.headline, t.tagline, t.description, t.author, ...(t.tags || [])]
        .join(' ')
        .toLowerCase()
        .includes(q);
    });

    grid.innerHTML = '';
    if (items.length === 0) {
      grid.hidden = true;
      empty.hidden = false;
      return;
    }
    grid.hidden = false;
    empty.hidden = true;

    items.forEach((tweak) => {
      const pal = tweak.palette || 'stone';
      const card = el('article', {
        className: 'app-card',
        tabindex: '0',
        role: 'button',
        'aria-label': tweak.name,
        onClick: () => openDetail(tweak.id),
        onKeydown: (e) => {
          if (e.key === 'Enter' || e.key === ' ') {
            e.preventDefault();
            openDetail(tweak.id);
          }
        },
      }, [
        el('div', { className: 'card-cover' }, [buildMedia(tweak, false)]),
        el('div', { className: 'card-body' }, [
          el('div', { className: 'card-identity' }, [
            el('span', { className: `tweak-badge tweak-badge--${pal}`, textContent: (tweak.name || 'D').charAt(0) }),
            el('span', { className: 'card-name', textContent: tweak.name }),
          ]),
          el('h3', { className: 'card-headline', textContent: tweak.headline || tweak.name }),
          el('div', { className: 'card-bottom' }, [
            el('span', { textContent: statusWord(tweak.tags) }),
            el('span', { className: 'card-arrow', textContent: '→' }),
          ]),
        ]),
      ]);
      grid.appendChild(card);
    });
  }

  function renderUpdates() {
    const feed = document.getElementById('updates-feed');
    feed.innerHTML = '';

    const entries = [];
    state.tweaks.forEach((t) => {
      const logs = Array.isArray(t.changelog) && t.changelog.length
        ? t.changelog
        : [{ version: t.version, date: t.date, notes: t.tagline }];
      logs.forEach((log) => {
        entries.push({ tweak: t, version: log.version, date: log.date, notes: log.notes });
      });
    });
    entries.sort((a, b) => (b.date || '').localeCompare(a.date || ''));

    const groups = new Map();
    entries.forEach((entry) => {
      const m = formatMonth(entry.date);
      if (!groups.has(m)) groups.set(m, []);
      groups.get(m).push(entry);
    });

    groups.forEach((list, month) => {
      const grid = el('div', { className: 'updates-grid' });
      list.forEach(({ tweak, version, date, notes }) => {
        grid.appendChild(el('article', {
          className: 'update-item',
          onClick: () => openDetail(tweak.id),
        }, [
          el('div', { className: 'update-meta' }, [
            el('span', { textContent: formatDate(date) }),
            el('span', { textContent: '·' }),
            el('span', { textContent: `v${version}` }),
          ]),
          el('h3', { className: 'update-title', textContent: tweak.name }),
          el('p', { className: 'update-notes', textContent: notes }),
          el('p', { className: 'shipped-by' }, [
            'Shipped by ',
            el('span', { textContent: tweak.author }),
          ]),
        ]));
      });
      feed.appendChild(el('div', { className: 'month-group' }, [
        el('h2', { className: 'month-title', textContent: month }),
        grid,
      ]));
    });
  }

  function openDetail(id) {
    const tweak = state.tweaks.find((t) => t.id === id);
    if (!tweak) return;

    const dlHref = safeLocalPath(tweak.downloadUrl, 'downloads/') || '#';
    const srcFolder = safeLocalPath(tweak.sourceFolder, 'tweaks/');
    const repoSourceUrl = srcFolder
      ? `https://github.com/${REPO_SLUG}/tree/${STORE_BRANCH}/${srcFolder}`
      : '';

    document.getElementById('detail-meta').textContent =
      `${statusWord(tweak.tags)} · ${tweak.version} · ${formatDate(tweak.date)}`;

    const installCmd = tweak.installNote || `diatweaks local add path\\to\\${tweak.id}.zip`;
    const copyBtn = el('button', {
      type: 'button',
      className: 'text-btn',
      textContent: 'Copy',
      onClick: () => {
        navigator.clipboard?.writeText(installCmd).then(() => {
          copyBtn.textContent = 'Copied';
          setTimeout(() => { copyBtn.textContent = 'Copy'; }, 1400);
        });
      },
    });

    const actions = el('div', { className: 'detail-actions' }, [
      el('a', { className: 'btn-pill', href: dlHref, download: '', textContent: 'Download' }),
    ]);
    if (repoSourceUrl) {
      actions.appendChild(el('a', {
        className: 'btn-pill-outline',
        href: repoSourceUrl,
        target: '_blank',
        rel: 'noopener',
        textContent: 'View source',
      }));
    }

    const body = document.getElementById('detail-body');
    body.innerHTML = '';
    body.appendChild(el('div', { className: 'detail-content' }, [
      el('div', { className: 'detail-media' }, [buildMedia(tweak, true)]),
      el('p', { className: 'shipped-by', style: 'margin:0 0 6px;' }, [
        'Shipped by ',
        el('span', { textContent: tweak.author }),
      ]),
      el('h2', { className: 'detail-title', id: 'detail-title', textContent: tweak.name }),
      el('p', { className: 'detail-tagline', textContent: tweak.tagline }),
      el('p', { className: 'detail-desc', textContent: tweak.description }),
      actions,
      el('details', { className: 'subtle-details' }, [
        el('summary', { textContent: 'How to install' }),
        el('div', { className: 'install-box' }, [
          el('code', { textContent: installCmd }),
          copyBtn,
        ]),
      ]),
    ]));

    document.getElementById('detail-modal').hidden = false;
    document.body.style.overflow = 'hidden';
    history.replaceState(null, '', `#tweak/${encodeURIComponent(tweak.id)}`);
    document.getElementById('detail-close').focus();
  }

  function closeModal(id, clearHash = false) {
    document.getElementById(id).hidden = true;
    document.body.style.overflow = '';
    if (clearHash && location.hash.startsWith('#tweak/')) {
      history.replaceState(null, '', '#browse');
    }
  }

  function clearUploadedMedia() {
    if (state.uploadedObjectUrl) {
      URL.revokeObjectURL(state.uploadedObjectUrl);
      state.uploadedObjectUrl = '';
    }
    state.uploadedFile = null;
    document.getElementById('media-file-input').value = '';
    document.getElementById('media-preview-stage').innerHTML = '';
    document.getElementById('media-preview-wrap').hidden = true;
    document.getElementById('media-placeholder').hidden = false;
    document.getElementById('download-media-btn').hidden = true;
    document.getElementById('media-error').hidden = true;
    refreshSubmission();
  }

  function handleSelectedMedia(file) {
    const errEl = document.getElementById('media-error');
    errEl.hidden = true;
    if (!file) return;

    const ext = (file.name.split('.').pop() || '').toLowerCase();
    if (!ALLOWED_MEDIA_EXTS.has(ext)) {
      errEl.textContent = 'Choose a PNG, JPG, WebP, GIF, MP4, or WebM file.';
      errEl.hidden = false;
      return;
    }

    const isVideo = ext === 'mp4' || ext === 'webm';
    const maxBytes = isVideo ? MAX_VIDEO_BYTES : MAX_IMAGE_BYTES;
    if (file.size > maxBytes) {
      errEl.textContent = `File is ${(file.size / 1048576).toFixed(1)} MB — max is ${maxBytes / 1048576} MB.`;
      errEl.hidden = false;
      return;
    }

    if (state.uploadedObjectUrl) URL.revokeObjectURL(state.uploadedObjectUrl);
    state.uploadedFile = file;
    state.uploadedObjectUrl = URL.createObjectURL(file);

    const stage = document.getElementById('media-preview-stage');
    stage.innerHTML = '';
    stage.appendChild(
      isVideo
        ? el('video', { src: state.uploadedObjectUrl, controls: true, muted: true, loop: true, playsinline: true })
        : el('img', { src: state.uploadedObjectUrl, alt: 'Preview' })
    );
    document.getElementById('media-file-info').textContent =
      `${file.name} · ${(file.size / 1048576).toFixed(2)} MB`;
    document.getElementById('media-placeholder').hidden = true;
    document.getElementById('media-preview-wrap').hidden = false;
    document.getElementById('download-media-btn').hidden = false;
    refreshSubmission();
  }

  function buildSubmission() {
    const fd = new FormData(document.getElementById('submit-form'));
    const name = String(fd.get('name') || '').trim();
    const id = slugify(name) || 'my-tweak';
    const headline = String(fd.get('headline') || name || 'New tweak').trim();
    const author = String(fd.get('author') || 'yourname').trim();
    const folder = folderify(fd.get('folder') || name);
    const status = String(fd.get('status') || 'experimental');
    const version = String(fd.get('version') || '1.0.0').trim();
    const tagline = String(fd.get('tagline') || '').trim();
    const description = String(fd.get('description') || '').trim();
    const today = new Date().toISOString().slice(0, 10);

    let previewMedia = '';
    let mediaFileName = '';
    if (state.uploadedFile) {
      const ext = (state.uploadedFile.name.split('.').pop() || 'png').toLowerCase();
      mediaFileName = `${id}.${ext}`;
      previewMedia = `media/${mediaFileName}`;
    }

    const payload = {
      id,
      name: name || 'My Tweak',
      headline,
      tagline,
      description,
      author,
      version,
      date: today,
      tags: [status, 'community'],
      featured: false,
      sourceFolder: `tweaks/${folder}`,
      downloadUrl: `downloads/${id}.zip`,
      previewMedia,
      palette: 'stone',
      installNote: `diatweaks local add path\\to\\${id}.zip`,
      changelog: [{ version, date: today, notes: 'Initial release.' }],
    };

    return { payload, mediaFileName, folder };
  }

  function refreshSubmission() {
    const { payload, mediaFileName, folder } = buildSubmission();
    document.getElementById('generated-json').textContent = JSON.stringify(payload, null, 2);

    const list = document.getElementById('pr-checklist');
    list.innerHTML = '';
    list.appendChild(document.createTextNode('Include these in your pull request against '));
    list.appendChild(el('code', { textContent: STORE_BRANCH }));
    list.appendChild(document.createTextNode(': '));
    list.appendChild(el('code', { textContent: `tweaks/${folder}/` }));
    list.appendChild(document.createTextNode(', '));
    list.appendChild(el('code', { textContent: `catalog/tweaks/${payload.id}.json` }));
    if (mediaFileName) {
      list.appendChild(document.createTextNode(', and '));
      list.appendChild(el('code', { textContent: `media/${mediaFileName}` }));
    }
    list.appendChild(document.createTextNode('.'));
  }

  function openSubmit() {
    refreshSubmission();
    document.getElementById('submit-modal').hidden = false;
    document.body.style.overflow = 'hidden';
    document.getElementById('submit-close').focus();
  }

  function wireEvents() {
    document.querySelectorAll('[data-view-switch]').forEach((btn) => {
      btn.addEventListener('click', () => switchView(btn.getAttribute('data-view-switch')));
    });

    document.getElementById('search-input').addEventListener('input', (e) => {
      state.query = e.target.value;
      renderLibrary();
    });
    document.getElementById('reset-filters').addEventListener('click', () => {
      state.tag = 'all';
      state.query = '';
      document.getElementById('search-input').value = '';
      renderFilters();
      renderLibrary();
    });

    ['open-submit-nav', 'open-submit-postcard', 'open-submit-footer'].forEach((id) => {
      document.getElementById(id).addEventListener('click', openSubmit);
    });
    document.getElementById('detail-close').addEventListener('click', () => closeModal('detail-modal', true));
    document.getElementById('submit-close').addEventListener('click', () => closeModal('submit-modal', false));
    document.getElementById('detail-modal').addEventListener('click', (e) => {
      if (e.target.id === 'detail-modal') closeModal('detail-modal', true);
    });
    document.getElementById('submit-modal').addEventListener('click', (e) => {
      if (e.target.id === 'submit-modal') closeModal('submit-modal', false);
    });
    document.addEventListener('keydown', (e) => {
      if (e.key === 'Escape') {
        if (!document.getElementById('detail-modal').hidden) closeModal('detail-modal', true);
        if (!document.getElementById('submit-modal').hidden) closeModal('submit-modal', false);
      }
    });

    const dz = document.getElementById('media-dropzone');
    const fi = document.getElementById('media-file-input');
    dz.addEventListener('click', (e) => {
      if (e.target.closest('#media-remove-btn')) return;
      fi.click();
    });
    dz.addEventListener('keydown', (e) => {
      if (e.key === 'Enter' || e.key === ' ') { e.preventDefault(); fi.click(); }
    });
    fi.addEventListener('change', (e) => handleSelectedMedia(e.target.files?.[0]));
    dz.addEventListener('dragover', (e) => { e.preventDefault(); dz.classList.add('is-dragover'); });
    dz.addEventListener('dragleave', () => dz.classList.remove('is-dragover'));
    dz.addEventListener('drop', (e) => {
      e.preventDefault();
      dz.classList.remove('is-dragover');
      handleSelectedMedia(e.dataTransfer?.files?.[0]);
    });
    document.getElementById('media-remove-btn').addEventListener('click', (e) => {
      e.stopPropagation();
      clearUploadedMedia();
    });

    document.getElementById('submit-form').addEventListener('input', refreshSubmission);
    document.getElementById('submit-form').addEventListener('change', refreshSubmission);

    document.getElementById('download-json-btn').addEventListener('click', () => {
      const { payload } = buildSubmission();
      const blob = new Blob([`${JSON.stringify(payload, null, 2)}\n`], { type: 'application/json' });
      const url = URL.createObjectURL(blob);
      const a = el('a', { href: url, download: `${payload.id}.json` });
      document.body.appendChild(a);
      a.click();
      a.remove();
      URL.revokeObjectURL(url);
    });

    document.getElementById('download-media-btn').addEventListener('click', () => {
      if (!state.uploadedFile || !state.uploadedObjectUrl) return;
      const { mediaFileName } = buildSubmission();
      const a = el('a', { href: state.uploadedObjectUrl, download: mediaFileName || state.uploadedFile.name });
      document.body.appendChild(a);
      a.click();
      a.remove();
    });
  }

  async function init() {
    wireEvents();
    try {
      const resp = await fetch('catalog/index.json', { cache: 'no-store' });
      if (!resp.ok) throw new Error(`HTTP ${resp.status}`);
      const data = await resp.json();
      state.tweaks = Array.isArray(data.tweaks) ? data.tweaks : [];
    } catch (err) {
      console.error('Failed to load catalog:', err);
      state.tweaks = [];
    }
    renderFilters();
    renderLibrary();
    renderUpdates();

    if (location.hash.startsWith('#tweak/')) {
      openDetail(decodeURIComponent(location.hash.slice('#tweak/'.length)));
    }
  }

  document.addEventListener('DOMContentLoaded', init);
})();
