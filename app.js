/* Dia Tune-ups — Tweaks Store client (zero dependencies, repo-only policy). */
(() => {
  'use strict';

  const REPO_SLUG = 'jinanshm/DiaTune-ups';
  const STORE_BRANCH = 'gh-pages';
  const STATUS_FILTERS = ['all', 'stable', 'beta', 'experimental'];
  const VIDEO_EXT_RE = /\.(mp4|webm)$/i;
  const ALLOWED_MEDIA_EXTS = new Set(['png', 'jpg', 'jpeg', 'webp', 'gif', 'mp4', 'webm']);
  const ALLOWED_SOURCE_EXTS = new Set(['cpp', 'cc', 'c', 'h', 'hpp', 'def', 'rc', 'md', 'txt', 'json']);
  const MAX_IMAGE_BYTES = 10 * 1024 * 1024;
  const MAX_VIDEO_BYTES = 25 * 1024 * 1024;
  const MAX_SOURCE_BYTES = 2 * 1024 * 1024;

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
    sourceFiles: [],
    folderManuallyEdited: false,
    showValidation: false,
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
      .trim()
      .split(/[^A-Za-z0-9]+/)
      .filter(Boolean)
      .map((part) => part.charAt(0).toUpperCase() + part.slice(1))
      .join('')
      .slice(0, 48);
  }

  // Minimal pure-JS ZIP writer (STORE method + CRC32) for single-click PR bundles.
  const CRC_TABLE = (() => {
    const t = new Uint32Array(256);
    for (let i = 0; i < 256; i++) {
      let c = i;
      for (let k = 0; k < 8; k++) c = (c & 1) ? (0xedb88320 ^ (c >>> 1)) : (c >>> 1);
      t[i] = c >>> 0;
    }
    return t;
  })();

  function crc32(bytes) {
    let c = 0xffffffff;
    for (let i = 0; i < bytes.length; i++) c = CRC_TABLE[(c ^ bytes[i]) & 0xff] ^ (c >>> 8);
    return (c ^ 0xffffffff) >>> 0;
  }

  function buildZipBlob(entries) {
    const enc = new TextEncoder();
    const parts = [];
    const central = [];
    let offset = 0;

    for (const entry of entries) {
      const nameBytes = enc.encode(entry.path);
      const data = entry.bytes;
      const crc = crc32(data);

      const lh = new ArrayBuffer(30);
      const lv = new DataView(lh);
      lv.setUint32(0, 0x04034b50, true);
      lv.setUint16(4, 20, true);
      lv.setUint16(6, 0x0800, true); // UTF-8
      lv.setUint16(8, 0, true);      // STORE
      lv.setUint16(10, 0, true);
      lv.setUint16(12, 0x5c81, true);
      lv.setUint32(14, crc, true);
      lv.setUint32(18, data.length, true);
      lv.setUint32(22, data.length, true);
      lv.setUint16(26, nameBytes.length, true);
      lv.setUint16(28, 0, true);

      parts.push(new Uint8Array(lh), nameBytes, data);

      const ch = new ArrayBuffer(46);
      const cv = new DataView(ch);
      cv.setUint32(0, 0x02014b50, true);
      cv.setUint16(4, 20, true);
      cv.setUint16(6, 20, true);
      cv.setUint16(8, 0x0800, true);
      cv.setUint16(10, 0, true);
      cv.setUint16(12, 0, true);
      cv.setUint16(14, 0x5c81, true);
      cv.setUint32(16, crc, true);
      cv.setUint32(20, data.length, true);
      cv.setUint32(24, data.length, true);
      cv.setUint16(28, nameBytes.length, true);
      cv.setUint16(30, 0, true);
      cv.setUint16(32, 0, true);
      cv.setUint16(34, 0, true);
      cv.setUint16(36, 0, true);
      cv.setUint32(38, 0, true);
      cv.setUint32(42, offset, true);

      central.push(new Uint8Array(ch), nameBytes);
      offset += 30 + nameBytes.length + data.length;
    }

    let cdSize = 0;
    for (const c of central) cdSize += c.length;
    const eocd = new ArrayBuffer(22);
    const ev = new DataView(eocd);
    ev.setUint32(0, 0x06054b50, true);
    ev.setUint16(4, 0, true);
    ev.setUint16(6, 0, true);
    ev.setUint16(8, entries.length, true);
    ev.setUint16(10, entries.length, true);
    ev.setUint32(12, cdSize, true);
    ev.setUint32(16, offset, true);
    ev.setUint16(20, 0, true);

    return new Blob([...parts, ...central, new Uint8Array(eocd)], { type: 'application/zip' });
  }

  function triggerDownload(blob, filename) {
    const url = URL.createObjectURL(blob);
    const a = el('a', { href: url, download: filename });
    document.body.appendChild(a);
    a.click();
    a.remove();
    URL.revokeObjectURL(url);
  }

  function flashButton(btn, label) {
    const orig = btn.dataset.origLabel || btn.textContent;
    btn.dataset.origLabel = orig;
    btn.textContent = label;
    setTimeout(() => { btn.textContent = orig; }, 1600);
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
      if (btn.classList.contains('nav-link')) {
        btn.classList.toggle('is-active', btn.getAttribute('data-view-switch') === state.view);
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
      grid.appendChild(el('article', {
        className: 'app-card',
        tabindex: '0',
        role: 'button',
        'aria-label': tweak.name,
        onClick: () => openDetail(tweak.id),
        onKeydown: (e) => {
          if (e.key === 'Enter' || e.key === ' ') { e.preventDefault(); openDetail(tweak.id); }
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
      ]));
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
      logs.forEach((log) => entries.push({ tweak: t, version: log.version, date: log.date, notes: log.notes }));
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
          el('p', { className: 'shipped-by' }, ['Shipped by ', el('span', { textContent: tweak.author })]),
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
        navigator.clipboard?.writeText(installCmd).then(() => flashButton(copyBtn, 'Copied'));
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
      el('p', { className: 'shipped-by', style: 'margin:0 0 6px;' }, ['Shipped by ', el('span', { textContent: tweak.author })]),
      el('h2', { className: 'detail-title', id: 'detail-title', textContent: tweak.name }),
      el('p', { className: 'detail-tagline', textContent: tweak.tagline }),
      el('p', { className: 'detail-desc', textContent: tweak.description }),
      actions,
      el('details', { className: 'subtle-details' }, [
        el('summary', { textContent: 'How to install' }),
        el('div', { className: 'install-box' }, [el('code', { textContent: installCmd }), copyBtn]),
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
    document.getElementById('media-file-info').textContent = `${file.name} · ${(file.size / 1048576).toFixed(2)} MB`;
    document.getElementById('media-placeholder').hidden = true;
    document.getElementById('media-preview-wrap').hidden = false;
    refreshSubmission();
  }

  function handleSourceFiles(fileList) {
    const errEl = document.getElementById('source-error');
    errEl.hidden = true;
    const rejected = [];
    const added = [];
    for (const file of Array.from(fileList || [])) {
      const ext = (file.name.split('.').pop() || '').toLowerCase();
      if (!ALLOWED_SOURCE_EXTS.has(ext)) {
        rejected.push(file.name);
        continue;
      }
      if (file.size > MAX_SOURCE_BYTES) {
        rejected.push(`${file.name} (too large)`);
        continue;
      }
      added.push(file);
    }
    if (added.length) {
      const byName = new Map(state.sourceFiles.map((f) => [f.name, f]));
      added.forEach((f) => byName.set(f.name, f));
      state.sourceFiles = [...byName.values()];
    }
    if (rejected.length) {
      errEl.textContent = `Skipped unsupported file(s): ${rejected.join(', ')}`;
      errEl.hidden = false;
    }
    renderSourceList();
    refreshSubmission();
  }

  function renderSourceList() {
    const wrap = document.getElementById('source-list-wrap');
    const ph = document.getElementById('source-placeholder');
    const ul = document.getElementById('source-file-list');
    const sum = document.getElementById('source-file-summary');
    ul.innerHTML = '';
    if (state.sourceFiles.length === 0) {
      wrap.hidden = true;
      ph.hidden = false;
      return;
    }
    let total = 0;
    state.sourceFiles.forEach((f) => {
      total += f.size;
      ul.appendChild(el('li', { textContent: f.name }));
    });
    sum.textContent = `${state.sourceFiles.length} file(s) · ${(total / 1024).toFixed(1)} KB`;
    ph.hidden = true;
    wrap.hidden = false;
  }

  function buildSubmission() {
    const form = document.getElementById('submit-form');
    const fd = new FormData(form);
    const name = String(fd.get('name') || '').trim();
    const id = slugify(name);
    const headline = String(fd.get('headline') || '').trim();
    const author = String(fd.get('author') || '').trim();
    const folderRaw = String(fd.get('folder') || '').trim();
    const folder = folderRaw || folderify(name);
    const status = String(fd.get('status') || 'experimental');
    const version = String(fd.get('version') || '').trim();
    const tagline = String(fd.get('tagline') || '').trim();
    const description = String(fd.get('description') || '').trim();
    const today = new Date().toISOString().slice(0, 10);

    const errors = {};
    if (!name || name.length < 2) errors.name = 'Enter a tweak name (2+ characters).';
    else if (!/^[a-z0-9][a-z0-9-]{1,48}[a-z0-9]$/.test(id)) errors.name = 'Use letters or numbers (at least 3 characters).';
    if (headline.length < 4 || headline.length > 48) errors.headline = 'Enter a short headline (4–48 characters).';
    if (!/^[A-Za-z0-9](?:[A-Za-z0-9-]{0,37}[A-Za-z0-9])?$/.test(author)) errors.author = 'Enter a valid GitHub username.';
    if (!/^[A-Za-z0-9_-]+$/.test(folder)) errors.folder = 'Use letters, numbers, dashes, or underscores only.';
    if (!/^[0-9]+\.[0-9]+\.[0-9]+(?:-[A-Za-z0-9.-]+)?$/.test(version)) errors.version = 'Use semantic version like 1.0.0.';
    if (tagline.length < 8) errors.tagline = 'Write a short summary (8+ characters).';
    if (description.length < 20) errors.description = 'Add a brief description (20+ characters).';

    let previewMedia = '';
    let mediaFileName = '';
    if (state.uploadedFile && id) {
      const ext = (state.uploadedFile.name.split('.').pop() || 'png').toLowerCase();
      mediaFileName = `${id}.${ext}`;
      previewMedia = `media/${mediaFileName}`;
    }

    const payload = {
      id: id || 'my-tweak',
      name: name || 'My Tweak',
      headline: headline || 'New tweak',
      tagline,
      description,
      author: author || 'yourname',
      version: version || '1.0.0',
      date: today,
      tags: [status, 'community'],
      featured: false,
      sourceFolder: `tweaks/${folder || 'MyTweak'}`,
      downloadUrl: `downloads/${id || 'my-tweak'}.zip`,
      previewMedia,
      palette: 'stone',
      installNote: `diatweaks local add path\\to\\${id || 'my-tweak'}.zip`,
      changelog: [{ version: version || '1.0.0', date: today, notes: 'Initial release.' }],
    };

    return { payload, mediaFileName, folder: folder || 'MyTweak', errors };
  }

  function buildPrBody(payload, mediaFileName) {
    return [
      `## Tweak Submission: ${payload.name}`,
      '',
      `- **Status:** \`${payload.tags[0]}\``,
      `- **Version:** \`${payload.version}\``,
      `- **Author:** @${payload.author}`,
      `- **Source folder:** \`${payload.sourceFolder}/\``,
      `- **Preview:** ${mediaFileName ? `\`media/${mediaFileName}\`` : '_none_'}`,
      '',
      payload.tagline,
      '',
      payload.description,
    ].join('\n');
  }

  function refreshSubmission() {
    const { payload, mediaFileName, folder, errors } = buildSubmission();
    document.getElementById('generated-json').textContent = JSON.stringify(payload, null, 2);

    const list = document.getElementById('pr-checklist');
    list.innerHTML = '';
    list.appendChild(el('strong', { textContent: 'Files included in your PR bundle:' }));
    const ul = el('ul');
    ul.appendChild(el('li', {}, [el('code', { textContent: `catalog/tweaks/${payload.id}.json` })]));
    if (state.sourceFiles.length > 0) {
      ul.appendChild(el('li', {}, [el('code', { textContent: `tweaks/${folder}/` }), ` (${state.sourceFiles.length} source file(s))`]));
    } else {
      ul.appendChild(el('li', {}, [el('code', { textContent: `tweaks/${folder}/` }), ' — add your source files above (or copy them in before opening the PR)']));
    }
    if (mediaFileName) {
      ul.appendChild(el('li', {}, [el('code', { textContent: `media/${mediaFileName}` })]));
    }
    list.appendChild(ul);

    // Show inline field errors only after user attempts submit/download.
    document.querySelectorAll('[data-err]').forEach((errSpan) => {
      const key = errSpan.getAttribute('data-err');
      const msg = errors[key];
      const field = errSpan.closest('.field');
      if (state.showValidation && msg) {
        errSpan.textContent = msg;
        errSpan.hidden = false;
        field?.classList.add('has-error');
      } else {
        errSpan.hidden = true;
        field?.classList.remove('has-error');
      }
    });

    const globalErr = document.getElementById('submit-global-error');
    const errCount = Object.keys(errors).length;
    if (state.showValidation && errCount > 0) {
      globalErr.textContent = `Please fix ${errCount} highlighted field(s) before downloading.`;
      globalErr.hidden = false;
    } else {
      globalErr.hidden = true;
    }
  }

  function validateOrFocus() {
    state.showValidation = true;
    refreshSubmission();
    const { errors } = buildSubmission();
    const firstKey = Object.keys(errors)[0];
    if (firstKey) {
      const input = document.querySelector(`#submit-form [name="${firstKey}"]`);
      input?.focus();
      input?.scrollIntoView({ behavior: 'smooth', block: 'center' });
      return false;
    }
    return true;
  }

  function openSubmit() {
    state.showValidation = false;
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

    // Source files dropzone
    const sdz = document.getElementById('source-dropzone');
    const sfi = document.getElementById('source-file-input');
    sdz.addEventListener('click', (e) => { if (!e.target.closest('#source-clear-btn')) sfi.click(); });
    sdz.addEventListener('keydown', (e) => { if (e.key === 'Enter' || e.key === ' ') { e.preventDefault(); sfi.click(); } });
    sfi.addEventListener('change', (e) => handleSourceFiles(e.target.files));
    sdz.addEventListener('dragover', (e) => { e.preventDefault(); sdz.classList.add('is-dragover'); });
    sdz.addEventListener('dragleave', () => sdz.classList.remove('is-dragover'));
    sdz.addEventListener('drop', (e) => {
      e.preventDefault();
      sdz.classList.remove('is-dragover');
      handleSourceFiles(e.dataTransfer?.files);
    });
    document.getElementById('source-clear-btn').addEventListener('click', (e) => {
      e.stopPropagation();
      state.sourceFiles = [];
      sfi.value = '';
      document.getElementById('source-error').hidden = true;
      renderSourceList();
      refreshSubmission();
    });

    // Media dropzone
    const mdz = document.getElementById('media-dropzone');
    const mfi = document.getElementById('media-file-input');
    mdz.addEventListener('click', (e) => { if (!e.target.closest('#media-remove-btn')) mfi.click(); });
    mdz.addEventListener('keydown', (e) => { if (e.key === 'Enter' || e.key === ' ') { e.preventDefault(); mfi.click(); } });
    mfi.addEventListener('change', (e) => handleSelectedMedia(e.target.files?.[0]));
    mdz.addEventListener('dragover', (e) => { e.preventDefault(); mdz.classList.add('is-dragover'); });
    mdz.addEventListener('dragleave', () => mdz.classList.remove('is-dragover'));
    mdz.addEventListener('drop', (e) => {
      e.preventDefault();
      mdz.classList.remove('is-dragover');
      handleSelectedMedia(e.dataTransfer?.files?.[0]);
    });
    document.getElementById('media-remove-btn').addEventListener('click', (e) => {
      e.stopPropagation();
      clearUploadedMedia();
    });

    // Auto-fill folder name from tweak name until user edits folder directly.
    const nameInput = document.querySelector('#submit-form input[name="name"]');
    const folderInput = document.querySelector('#submit-form input[name="folder"]');
    folderInput.addEventListener('input', () => { state.folderManuallyEdited = Boolean(folderInput.value.trim()); });
    nameInput.addEventListener('input', () => {
      if (!state.folderManuallyEdited) folderInput.value = folderify(nameInput.value);
    });

    document.getElementById('submit-form').addEventListener('input', refreshSubmission);
    document.getElementById('submit-form').addEventListener('change', refreshSubmission);

    document.getElementById('download-bundle-btn').addEventListener('click', async () => {
      if (!validateOrFocus()) return;
      const btn = document.getElementById('download-bundle-btn');
      const { payload, mediaFileName, folder } = buildSubmission();
      const enc = new TextEncoder();
      const entries = [
        { path: `catalog/tweaks/${payload.id}.json`, bytes: enc.encode(`${JSON.stringify(payload, null, 2)}\n`) },
      ];
      if (state.uploadedFile && mediaFileName) {
        const buf = await state.uploadedFile.arrayBuffer();
        entries.push({ path: `media/${mediaFileName}`, bytes: new Uint8Array(buf) });
      }
      for (const f of state.sourceFiles) {
        const buf = await f.arrayBuffer();
        entries.push({ path: `tweaks/${folder}/${f.name}`, bytes: new Uint8Array(buf) });
      }
      const zip = buildZipBlob(entries);
      triggerDownload(zip, `pr-${payload.id}.zip`);
      flashButton(btn, `Saved pr-${payload.id}.zip`);
    });

    document.getElementById('download-json-btn').addEventListener('click', () => {
      if (!validateOrFocus()) return;
      const btn = document.getElementById('download-json-btn');
      const { payload } = buildSubmission();
      const blob = new Blob([`${JSON.stringify(payload, null, 2)}\n`], { type: 'application/json' });
      triggerDownload(blob, `${payload.id}.json`);
      flashButton(btn, `Saved ${payload.id}.json`);
    });

    document.getElementById('copy-pr-body-btn').addEventListener('click', () => {
      if (!validateOrFocus()) return;
      const btn = document.getElementById('copy-pr-body-btn');
      const { payload, mediaFileName } = buildSubmission();
      navigator.clipboard?.writeText(buildPrBody(payload, mediaFileName)).then(() => {
        flashButton(btn, 'Copied PR text');
      });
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
