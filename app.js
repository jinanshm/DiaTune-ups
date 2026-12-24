/* Dia Tune-ups — calm storefront client (no dependencies). */
(() => {
  'use strict';

  const REPO_SLUG = 'jinanshm/DiaTune-ups';
  const STORE_BRANCH = 'gh-pages';
  const STATUS_FILTERS = ['all', 'stable', 'beta', 'experimental'];
  const VIDEO_EXT_RE = /\.(mp4|webm)(\?|#|$)/i;
  const ALLOWED_MEDIA_EXTS = new Set(['png', 'jpg', 'jpeg', 'webp', 'gif', 'mp4', 'webm']);
  const MAX_IMAGE_BYTES = 10 * 1024 * 1024;
  const MAX_VIDEO_BYTES = 25 * 1024 * 1024;

  // Optional private stylesheet hook for licensed fonts (see fonts/README.md).
  try {
    const custom = localStorage.getItem('diatweaks-fonts-css');
    if (custom && custom.startsWith('https://') && !document.getElementById('licensed-fonts-stylesheet')) {
      const link = document.createElement('link');
      link.id = 'licensed-fonts-stylesheet';
      link.rel = 'stylesheet';
      link.href = custom;
      document.head.appendChild(link);
    }
  } catch (_) {}

  const state = {
    tweaks: [],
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

  function safeUrl(url) {
    if (typeof url !== 'string' || !url) return '#';
    if (url.startsWith('https://')) return url;
    if ((url.startsWith('downloads/') || url.startsWith('media/')) && !url.includes('..') && !url.includes('\\')) {
      return url;
    }
    return '#';
  }

  function statusLabel(tags = []) {
    for (const s of ['stable', 'beta', 'experimental', 'deprecated']) {
      if (tags.includes(s)) return s.charAt(0).toUpperCase() + s.slice(1);
    }
    return 'Community';
  }

  function formatDate(iso) {
    if (!iso) return '';
    const d = new Date(`${iso}T12:00:00Z`);
    if (Number.isNaN(d.getTime())) return iso;
    return d.toLocaleDateString('en-US', { month: 'long', day: 'numeric', year: 'numeric', timeZone: 'UTC' });
  }

  function slugify(text) {
    return String(text || '')
      .toLowerCase()
      .replace(/[^a-z0-9]+/g, '-')
      .replace(/^-+|-+$/g, '')
      .slice(0, 48);
  }

  function buildMediaElement(tweak, interactiveVideo = false) {
    const media = tweak.previewMedia || tweak.previewImage || '';
    const src = safeUrl(media);
    if (src !== '#') {
      if (VIDEO_EXT_RE.test(media)) {
        return el('video', {
          src,
          muted: true,
          loop: true,
          playsinline: true,
          autoplay: true,
          controls: interactiveVideo,
          preload: 'metadata',
          'aria-label': `${tweak.name} preview video`,
        });
      }
      return el('img', {
        src,
        alt: `${tweak.name} preview`,
        loading: interactiveVideo ? 'eager' : 'lazy',
      });
    }

    // Calm unmarked wash when no screenshot or video has been uploaded yet.
    const palette = tweak.palette || 'paper';
    const initial = (tweak.name || 'D').trim().charAt(0).toUpperCase();
    return el('div', { className: `cover-wash cover-wash--${palette}`, 'aria-hidden': 'true' }, [
      el('span', { className: 'cover-wash-letter', textContent: initial }),
    ]);
  }

  function renderTabs() {
    const strip = document.getElementById('tag-strip');
    strip.innerHTML = '';
    STATUS_FILTERS.forEach((tag) => {
      const label = tag === 'all' ? 'All' : tag.charAt(0).toUpperCase() + tag.slice(1);
      const btn = el('button', {
        type: 'button',
        className: `tag-tab${state.tag === tag ? ' is-active' : ''}`,
        'aria-pressed': state.tag === tag ? 'true' : 'false',
        textContent: label,
        onClick: () => {
          state.tag = tag;
          renderTabs();
          renderGrid();
        },
      });
      strip.appendChild(btn);
    });
  }

  function filteredTweaks() {
    const q = state.query.trim().toLowerCase();
    return state.tweaks.filter((t) => {
      if (state.tag !== 'all' && !(t.tags || []).includes(state.tag)) return false;
      if (!q) return true;
      return [t.name, t.tagline, t.description, t.author, ...(t.tags || [])]
        .join(' ')
        .toLowerCase()
        .includes(q);
    });
  }

  function renderGrid() {
    const grid = document.getElementById('catalog-grid');
    const empty = document.getElementById('empty-state');
    const items = filteredTweaks();

    grid.innerHTML = '';
    if (items.length === 0) {
      grid.hidden = true;
      empty.hidden = false;
      return;
    }
    grid.hidden = false;
    empty.hidden = true;

    items.forEach((tweak) => {
      const dlHref = safeUrl(tweak.downloadUrl);
      const isLocalZip = dlHref.startsWith('downloads/');
      const card = el('article', {
        className: 'tweak-card',
        tabindex: '0',
        role: 'button',
        'aria-label': tweak.name,
        onClick: (e) => {
          if (e.target.closest('a')) return;
          openDetail(tweak.id);
        },
        onKeydown: (e) => {
          if (e.key === 'Enter' || e.key === ' ') {
            e.preventDefault();
            openDetail(tweak.id);
          }
        },
      }, [
        el('div', { className: 'card-media' }, [buildMediaElement(tweak, false)]),
        el('div', { className: 'card-body' }, [
          el('span', { className: 'card-status', textContent: statusLabel(tweak.tags) }),
          el('h3', { className: 'card-title', textContent: tweak.name }),
          el('p', { className: 'card-tagline', textContent: tweak.tagline }),
          el('div', { className: 'card-footer' }, [
            el('span', { className: 'card-author', textContent: `By ${tweak.author}` }),
            el('a', {
              className: 'card-dl',
              href: dlHref,
              download: isLocalZip ? '' : undefined,
              target: isLocalZip ? undefined : '_blank',
              rel: isLocalZip ? undefined : 'noopener',
              textContent: 'Download',
            }),
          ]),
        ]),
      ]);
      grid.appendChild(card);
    });
  }

  function openDetail(id) {
    const tweak = state.tweaks.find((t) => t.id === id);
    if (!tweak) return;

    const dlHref = safeUrl(tweak.downloadUrl);
    const isLocalZip = dlHref.startsWith('downloads/');
    document.getElementById('detail-meta').textContent =
      `${statusLabel(tweak.tags)} · ${tweak.version} · ${formatDate(tweak.date)}`;

    const installCmd = tweak.installNote || `diatweaks local add ${tweak.id}.zip`;
    const copyBtn = el('button', {
      type: 'button',
      className: 'btn-link',
      textContent: 'Copy',
      onClick: () => {
        navigator.clipboard?.writeText(installCmd).then(() => {
          copyBtn.textContent = 'Copied';
          setTimeout(() => { copyBtn.textContent = 'Copy'; }, 1400);
        });
      },
    });

    const actions = el('div', { className: 'detail-actions' }, [
      el('a', {
        className: 'btn-action',
        href: dlHref,
        download: isLocalZip ? '' : undefined,
        target: isLocalZip ? undefined : '_blank',
        rel: isLocalZip ? undefined : 'noopener',
        textContent: 'Download',
      }),
    ]);
    if (tweak.sourceUrl) {
      actions.appendChild(el('a', {
        className: 'btn-quiet',
        href: safeUrl(tweak.sourceUrl),
        target: '_blank',
        rel: 'noopener',
        textContent: 'View files',
      }));
    }

    const content = el('div', { className: 'detail-content' }, [
      el('div', { className: 'detail-media' }, [buildMediaElement(tweak, true)]),
      el('span', { className: 'card-status', textContent: `By ${tweak.author}` }),
      el('h2', { className: 'detail-title', id: 'detail-title', textContent: tweak.name }),
      el('p', { className: 'detail-tagline', textContent: tweak.tagline }),
      el('p', { className: 'detail-description', textContent: tweak.description }),
      actions,
      el('details', { className: 'subtle-details' }, [
        el('summary', { textContent: 'How to install' }),
        el('div', { className: 'install-box' }, [
          el('code', { textContent: installCmd }),
          copyBtn,
        ]),
      ]),
    ]);

    const body = document.getElementById('detail-body');
    body.innerHTML = '';
    body.appendChild(content);
    document.getElementById('detail-modal').hidden = false;
    document.body.style.overflow = 'hidden';
    history.replaceState(null, '', `#tweak/${encodeURIComponent(tweak.id)}`);
    document.getElementById('detail-close').focus();
  }

  function closeModal(id, clearHash = false) {
    document.getElementById(id).hidden = true;
    document.body.style.overflow = '';
    if (clearHash && location.hash.startsWith('#tweak/')) {
      history.replaceState(null, '', '#tweaks');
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
      errEl.textContent = 'Please choose a PNG, JPG, WebP, GIF, MP4, or WebM file.';
      errEl.hidden = false;
      return;
    }

    const isVideo = ext === 'mp4' || ext === 'webm';
    const maxBytes = isVideo ? MAX_VIDEO_BYTES : MAX_IMAGE_BYTES;
    if (file.size > maxBytes) {
      errEl.textContent = `That file is too large (${(file.size / 1048576).toFixed(1)} MB). Limit is ${maxBytes / 1048576} MB.`;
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
    const author = String(fd.get('author') || 'yourname').trim();
    const status = String(fd.get('status') || 'experimental');
    const version = String(fd.get('version') || '1.0.0').trim();
    const tagline = String(fd.get('tagline') || '').trim();
    const description = String(fd.get('description') || '').trim();
    const downloadUrl = String(fd.get('downloadUrl') || '').trim();
    const sourceUrl = String(fd.get('sourceUrl') || '').trim();
    const previewUrl = String(fd.get('previewUrl') || '').trim();
    const today = new Date().toISOString().slice(0, 10);

    let previewMedia = '';
    let mediaFileName = '';
    if (state.uploadedFile) {
      const ext = (state.uploadedFile.name.split('.').pop() || 'png').toLowerCase();
      mediaFileName = `${id}.${ext}`;
      previewMedia = `media/${mediaFileName}`;
    } else if (previewUrl.startsWith('https://')) {
      previewMedia = previewUrl;
    }

    const payload = {
      id,
      name: name || 'My Tweak',
      tagline,
      description,
      author,
      authorUrl: `https://github.com/${author}`,
      version,
      date: today,
      abiVersion: 1,
      format: 'zip',
      tags: [status, 'community'],
      featured: false,
      downloadUrl,
      ...(sourceUrl ? { sourceUrl } : {}),
      previewMedia,
      palette: 'paper',
      installNote: `diatweaks local add path\\to\\${id}.zip`,
      changelog: [{ version, date: today, notes: 'Initial release.' }],
    };

    return { payload, mediaFileName };
  }

  function refreshSubmission() {
    const { payload, mediaFileName } = buildSubmission();
    document.getElementById('generated-json').textContent = JSON.stringify(payload, null, 2);
    const note = document.getElementById('submit-note');
    note.textContent = mediaFileName
      ? `Save both files, then upload them to GitHub: your entry file (${payload.id}.json) into catalog/tweaks/ and your preview (${mediaFileName}) into media/.`
      : `Save your entry file (${payload.id}.json) and upload it to catalog/tweaks/ on GitHub to open a submission.`;
    document.getElementById('open-pr-link').href =
      `https://github.com/${REPO_SLUG}/upload/${STORE_BRANCH}/catalog/tweaks`;
  }

  function openSubmit() {
    refreshSubmission();
    document.getElementById('submit-modal').hidden = false;
    document.body.style.overflow = 'hidden';
    document.getElementById('submit-close').focus();
  }

  function wireEvents() {
    document.getElementById('search-input').addEventListener('input', (e) => {
      state.query = e.target.value;
      renderGrid();
    });
    document.getElementById('reset-filters').addEventListener('click', () => {
      state.tag = 'all';
      state.query = '';
      document.getElementById('search-input').value = '';
      renderTabs();
      renderGrid();
    });

    ['open-submit-top', 'open-submit-postcard', 'open-submit-footer'].forEach((id) => {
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

    document.querySelectorAll('[data-quick-tag]').forEach((link) => {
      link.addEventListener('click', () => {
        state.tag = link.getAttribute('data-quick-tag') || 'all';
        renderTabs();
        renderGrid();
      });
    });

    const dropzone = document.getElementById('media-dropzone');
    const fileInput = document.getElementById('media-file-input');
    dropzone.addEventListener('click', (e) => {
      if (e.target.closest('#media-remove-btn')) return;
      fileInput.click();
    });
    dropzone.addEventListener('keydown', (e) => {
      if (e.key === 'Enter' || e.key === ' ') {
        e.preventDefault();
        fileInput.click();
      }
    });
    fileInput.addEventListener('change', (e) => handleSelectedMedia(e.target.files?.[0]));
    dropzone.addEventListener('dragover', (e) => {
      e.preventDefault();
      dropzone.classList.add('is-dragover');
    });
    dropzone.addEventListener('dragleave', () => dropzone.classList.remove('is-dragover'));
    dropzone.addEventListener('drop', (e) => {
      e.preventDefault();
      dropzone.classList.remove('is-dragover');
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
    document.getElementById('today-label').textContent = new Date()
      .toLocaleDateString('en-US', { month: 'long', day: 'numeric', year: 'numeric' });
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

    renderTabs();
    renderGrid();

    if (location.hash.startsWith('#tweak/')) {
      openDetail(decodeURIComponent(location.hash.slice('#tweak/'.length)));
    }
  }

  document.addEventListener('DOMContentLoaded', init);
})();
