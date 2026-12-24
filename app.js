/* Dia Tune-ups — Local Tweaks Store client (zero dependencies). */
(() => {
  'use strict';

  const REPO_SLUG = 'jinanshm/DiaTune-ups';
  const STORE_BRANCH = 'gh-pages';
  const STATUS_TAGS = ['stable', 'beta', 'experimental', 'deprecated'];
  const ORIGIN_TAGS = ['official', 'community'];
  const FILTER_ORDER = ['all', 'stable', 'experimental', 'beta', 'official', 'community', 'deprecated'];

  // Optional runtime hook so licensed fonts can be previewed without committing font files.
  (function loadOptionalLicensedFonts() {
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
  })();

  const state = {
    catalog: { tweaks: [], latestIssue: 0, abiVersion: 1 },
    tag: 'all',
    query: '',
    sort: 'featured',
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
    if (typeof url !== 'string') return '#';
    if (url.startsWith('https://')) return url;
    if (url.startsWith('assets/') && !url.includes('..')) return url;
    return '#';
  }

  function padIssue(n) {
    return String(n || 0).padStart(3, '0');
  }

  function formatDateShort(iso) {
    if (!iso) return '';
    const d = new Date(`${iso}T12:00:00Z`);
    if (Number.isNaN(d.getTime())) return iso;
    return d.toLocaleDateString('en-US', { month: 'short', day: 'numeric', year: 'numeric', timeZone: 'UTC' }).toUpperCase();
  }

  function buildChips(tags = [], limit = 4) {
    const ordered = [...tags].sort((a, b) => {
      const rank = (t) => (STATUS_TAGS.includes(t) ? 0 : ORIGIN_TAGS.includes(t) ? 1 : 2);
      return rank(a) - rank(b);
    });
    const row = el('div', { className: 'chip-row' });
    ordered.slice(0, limit).forEach((t) => {
      row.appendChild(el('span', { className: `chip chip--${t}`, textContent: t }));
    });
    return row;
  }

  function buildPreviewPlate(tweak, isHero = false) {
    if (tweak.previewImage) {
      const src = safeUrl(tweak.previewImage);
      if (src !== '#') {
        return el('img', { src, alt: `${tweak.name} preview`, loading: isHero ? 'eager' : 'lazy' });
      }
    }

    const palette = tweak.palette || 'paper';
    const plate = el('div', { className: `plate plate--${palette}`, 'aria-hidden': 'true' });

    if (palette === 'winter') {
      const dots = [
        [12, 16, 4], [24, 34, 3], [82, 18, 5], [72, 40, 3], [90, 62, 4],
        [18, 72, 3], [46, 12, 3], [60, 24, 2], [32, 82, 4], [78, 82, 3],
      ];
      dots.forEach(([lx, ly, s]) => {
        plate.appendChild(el('span', {
          className: 'snow-dot',
          style: `left:${lx}%;top:${ly}%;width:${s}px;height:${s}px;`,
        }));
      });
      if (isHero) {
        plate.appendChild(el('div', { className: 'proof-chrome' }, [
          el('span', { textContent: `DIA · ${tweak.id.toUpperCase()}` }),
          el('span', { textContent: `V${tweak.version}` }),
        ]));
      }
      plate.appendChild(el('div', { className: 'mini-window' }, [
        el('div', { className: 'mini-snow-cap' }),
        el('div', { className: 'mini-dots' }, [el('span'), el('span'), el('span')]),
        el('div', { className: 'mini-bar mid' }),
        el('div', { className: 'mini-bar short' }),
        el('div', { className: 'mini-bar accent' }),
      ]));
      return plate;
    }

    if (palette === 'lavender') {
      plate.appendChild(el('div', { className: 'mini-window' }, [
        el('div', { className: 'mini-dots' }, [el('span'), el('span'), el('span')]),
        el('div', { className: 'mini-split' }, [
          el('div', { className: 'mini-sidebar' }, [
            el('div', { className: 'mini-pill' }),
            el('div', { className: 'mini-pill alt' }),
            el('div', { className: 'mini-pill plain' }),
            el('div', { className: 'mini-pill plain' }),
          ]),
          el('div', { className: 'mini-canvas' }, [
            el('div', { className: 'mini-bar mid' }),
            el('div', { className: 'mini-bar short' }),
            el('div', { className: 'mini-bar accent' }),
          ]),
        ]),
      ]));
      return plate;
    }

    plate.appendChild(el('div', { className: 'mini-window' }, [
      el('div', { className: 'mini-dots' }, [el('span'), el('span'), el('span')]),
      el('div', { className: 'mini-bar' }),
      el('div', { className: 'mini-bar mid' }),
      el('div', { className: 'mini-bar short' }),
      el('div', { className: 'mini-bar accent' }),
    ]));
    return plate;
  }

  function renderHeroSpotlight() {
    const mount = document.getElementById('hero-spotlight');
    const featured = state.catalog.tweaks.find((t) => t.featured) || state.catalog.tweaks[0];
    mount.innerHTML = '';
    if (!featured) {
      mount.appendChild(el('div', { className: 'proof-copy' }, [
        el('p', { className: 'meta-label', textContent: 'EMPTY ISSUE' }),
        el('h2', { className: 'proof-title', textContent: 'First local tweak coming soon.' }),
        el('p', { className: 'proof-desc', textContent: 'Open a pull request adding catalog/tweaks/<id>.json to publish the first entry.' }),
      ]));
      return;
    }

    const art = el('div', { className: 'proof-art' }, [buildPreviewPlate(featured, true)]);
    const copy = el('div', { className: 'proof-copy' }, [
      el('div', {}, [
        el('p', { className: 'meta-label', textContent: `FEATURED · NO. ${padIssue(featured.issue)} · V${featured.version}` }),
        el('h2', { className: 'proof-title', textContent: featured.name }),
        buildChips(featured.tags, 3),
        el('p', { className: 'proof-desc', style: 'margin-top:14px;', textContent: featured.tagline }),
      ]),
      el('div', { className: 'proof-footer' }, [
        el('button', {
          type: 'button',
          className: 'btn-action btn-compact',
          textContent: 'Read release note',
          onClick: () => openDetail(featured.id),
        }),
        el('a', {
          className: 'btn-quiet btn-compact',
          href: safeUrl(featured.downloadUrl),
          target: '_blank',
          rel: 'noopener',
          textContent: 'Download',
        }),
      ]),
    ]);
    mount.appendChild(art);
    mount.appendChild(copy);
  }

  function renderFeaturedBand() {
    const band = document.getElementById('featured-band');
    const panel = document.getElementById('featured-panel');
    const heroTweak = state.catalog.tweaks.find((t) => t.featured) || state.catalog.tweaks[0];
    const secondary = state.catalog.tweaks.find((t) => t.id !== (heroTweak && heroTweak.id));
    if (!secondary) {
      band.hidden = true;
      return;
    }
    band.hidden = false;
    panel.innerHTML = '';

    const left = el('div', {}, [
      buildChips(secondary.tags, 3),
      el('h2', { className: 'feature-title', textContent: secondary.name }),
      el('p', { className: 'feature-desc', textContent: secondary.tagline }),
      el('div', { className: 'proof-footer' }, [
        el('button', {
          type: 'button',
          className: 'btn-action btn-compact',
          textContent: 'Inspect tweak',
          onClick: () => openDetail(secondary.id),
        }),
        el('span', {
          className: 'mono-label',
          textContent: `${secondary.format} · ABI V${secondary.abiVersion} · @${secondary.author}`,
        }),
      ]),
    ]);

    const right = el('div', { className: 'feature-art-card' }, [
      el('div', { className: 'card-preview', style: 'margin-top:0;height:220px;' }, [buildPreviewPlate(secondary, false)]),
    ]);

    panel.appendChild(left);
    panel.appendChild(right);
  }

  function renderTagStrip() {
    const strip = document.getElementById('tag-strip');
    strip.innerHTML = '';
    const counts = { all: state.catalog.tweaks.length };
    state.catalog.tweaks.forEach((t) => {
      (t.tags || []).forEach((tag) => {
        counts[tag] = (counts[tag] || 0) + 1;
      });
    });

    const tags = FILTER_ORDER.filter((tag) => tag === 'all' || counts[tag]);
    tags.forEach((tag) => {
      const btn = el('button', {
        type: 'button',
        className: `tag-tab${state.tag === tag ? ' is-active' : ''}`,
        'aria-pressed': state.tag === tag ? 'true' : 'false',
        onClick: () => {
          state.tag = tag;
          renderTagStrip();
          renderGrid();
        },
      }, [
        el('span', { textContent: tag }),
        el('span', { className: 'tag-count', textContent: String(counts[tag] || 0) }),
      ]);
      strip.appendChild(btn);
    });
  }

  function getFilteredTweaks() {
    const q = state.query.trim().toLowerCase();
    const list = state.catalog.tweaks.filter((t) => {
      if (state.tag !== 'all' && !(t.tags || []).includes(state.tag)) return false;
      if (!q) return true;
      const hay = [t.name, t.id, t.tagline, t.description, t.author, ...(t.tags || []), ...(t.patchKeys || [])]
        .join(' ')
        .toLowerCase();
      return hay.includes(q);
    });

    list.sort((a, b) => {
      if (state.sort === 'name') return a.name.localeCompare(b.name);
      if (state.sort === 'issue') return (b.issue || 0) - (a.issue || 0);
      if (state.sort === 'newest') return (b.date || '').localeCompare(a.date || '') || (b.issue || 0) - (a.issue || 0);
      return Number(Boolean(b.featured)) - Number(Boolean(a.featured)) || (b.date || '').localeCompare(a.date || '');
    });
    return list;
  }

  function renderGrid() {
    const grid = document.getElementById('catalog-grid');
    const empty = document.getElementById('empty-state');
    const countEl = document.getElementById('catalog-count');
    const items = getFilteredTweaks();

    grid.innerHTML = '';
    countEl.textContent = `${items.length} ${items.length === 1 ? 'ENTRY' : 'ENTRIES'} · ABI V${state.catalog.abiVersion || 1}`;

    if (items.length === 0) {
      grid.hidden = true;
      empty.hidden = false;
      return;
    }
    grid.hidden = false;
    empty.hidden = true;

    items.forEach((tweak) => {
      const card = el('article', {
        className: 'tweak-card',
        tabindex: '0',
        role: 'button',
        'aria-label': `Open release note for ${tweak.name}`,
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
        el('div', { className: 'card-meta' }, [
          el('span', { textContent: `NO. ${padIssue(tweak.issue)} · ${formatDateShort(tweak.date)}` }),
          el('span', { textContent: `V${tweak.version}` }),
        ]),
        el('h3', { className: 'card-title', textContent: tweak.name }),
        el('p', { className: 'card-tagline', textContent: tweak.tagline }),
        buildChips(tweak.tags, 3),
        el('div', { className: 'card-preview' }, [buildPreviewPlate(tweak, false)]),
        el('div', { className: 'card-footer' }, [
          el('span', { className: 'card-author', textContent: `@${tweak.author} · ${tweak.format}` }),
          el('a', {
            className: 'card-dl',
            href: safeUrl(tweak.downloadUrl),
            target: '_blank',
            rel: 'noopener',
            textContent: 'Download →',
          }),
        ]),
      ]);
      grid.appendChild(card);
    });

    // Editorial placeholder cover keeps the 3-column spread balanced.
    if (state.tag === 'all' && !state.query.trim()) {
      const nextIssue = padIssue((state.catalog.latestIssue || items.length) + 1);
      grid.appendChild(el('button', {
        type: 'button',
        className: 'submit-card',
        onClick: () => openSubmit(),
      }, [
        el('div', {}, [
          el('span', { className: 'meta-label', textContent: `NO. ${nextIssue} · OPEN SLOT` }),
          el('h3', { className: 'submit-card-title', textContent: 'Submit the next local tweak.' }),
          el('p', {
            className: 'submit-card-copy',
            textContent: 'Add a JSON card via pull request. Maintainer entries auto-merge; community entries notify for review.',
          }),
        ]),
        el('span', { className: 'submit-card-cta', textContent: 'Open submission builder →' }),
      ]));
    }
  }

  function openDetail(id) {
    const tweak = state.catalog.tweaks.find((t) => t.id === id);
    if (!tweak) return;

    const modal = document.getElementById('detail-modal');
    const body = document.getElementById('detail-body');
    document.getElementById('detail-issue').textContent =
      `ISSUE NO. ${padIssue(tweak.issue)} · ${formatDateShort(tweak.date)} · V${tweak.version}`;

    const installCmd = tweak.installNote || `diatweaks local add ${tweak.id}`;
    const copyBtn = el('button', {
      type: 'button',
      className: 'btn-quiet btn-compact',
      textContent: 'Copy',
      onClick: () => {
        navigator.clipboard?.writeText(installCmd).then(() => {
          copyBtn.textContent = 'Copied';
          setTimeout(() => { copyBtn.textContent = 'Copy'; }, 1400);
        });
      },
    });

    const specs = el('div', { className: 'detail-specs' }, [
      el('div', {}, [el('span', { className: 'mono-label', textContent: 'Author' }), el('span', { className: 'spec-val', textContent: `@${tweak.author}` })]),
      el('div', {}, [el('span', { className: 'mono-label', textContent: 'Format' }), el('span', { className: 'spec-val', textContent: tweak.format.toUpperCase() })]),
      el('div', {}, [el('span', { className: 'mono-label', textContent: 'ABI' }), el('span', { className: 'spec-val', textContent: `v${tweak.abiVersion}` })]),
      el('div', {}, [el('span', { className: 'mono-label', textContent: 'Version' }), el('span', { className: 'spec-val', textContent: tweak.version })]),
    ]);

    const content = el('div', { className: 'detail-content' }, [
      buildChips(tweak.tags, 6),
      el('h2', { className: 'detail-title', id: 'detail-title', textContent: tweak.name }),
      el('p', { className: 'detail-tagline', textContent: tweak.tagline }),
      el('div', { className: 'detail-preview' }, [buildPreviewPlate(tweak, false)]),
      el('p', { className: 'detail-description', textContent: tweak.description }),
      specs,
      el('p', { className: 'mono-label', style: 'margin:0 0 8px;', textContent: 'Install' }),
      el('div', { className: 'install-box' }, [
        el('code', { textContent: installCmd }),
        copyBtn,
      ]),
    ]);

    if (tweak.requirements) {
      content.appendChild(el('p', {
        className: 'mono-label',
        style: 'margin:0 0 18px;text-transform:none;letter-spacing:0.01em;',
        textContent: `Requirements: ${tweak.requirements}`,
      }));
    }

    if (Array.isArray(tweak.patchKeys) && tweak.patchKeys.length > 0) {
      content.appendChild(el('p', {
        className: 'mono-label',
        style: 'margin:0 0 18px;text-transform:none;letter-spacing:0.01em;',
        textContent: `Patch keys: ${tweak.patchKeys.join(', ')}`,
      }));
    }

    if (Array.isArray(tweak.changelog) && tweak.changelog.length > 0) {
      content.appendChild(el('p', { className: 'mono-label', style: 'margin:0;', textContent: 'Release notes' }));
      const ul = el('ul', { className: 'changelog-list' });
      tweak.changelog.forEach((c) => {
        ul.appendChild(el('li', {}, [
          el('strong', { textContent: `v${c.version} ` }),
          el('span', { className: 'mono-label', textContent: `(${c.date}) — ` }),
          el('span', { textContent: c.notes }),
        ]));
      });
      content.appendChild(ul);
    }

    const actions = el('div', { className: 'detail-actions' }, [
      el('a', {
        className: 'btn-action',
        href: safeUrl(tweak.downloadUrl),
        target: '_blank',
        rel: 'noopener',
        textContent: 'Download tweak',
      }),
    ]);
    if (tweak.sourceUrl) {
      actions.appendChild(el('a', {
        className: 'btn-quiet',
        href: safeUrl(tweak.sourceUrl),
        target: '_blank',
        rel: 'noopener',
        textContent: 'View source',
      }));
    }
    content.appendChild(actions);

    body.innerHTML = '';
    body.appendChild(content);
    modal.hidden = false;
    document.body.style.overflow = 'hidden';
    history.replaceState(null, '', `#tweak/${encodeURIComponent(tweak.id)}`);
    document.getElementById('detail-close').focus();
  }

  function closeModal(modalId, clearHash = false) {
    document.getElementById(modalId).hidden = true;
    document.body.style.overflow = '';
    if (clearHash && location.hash.startsWith('#tweak/')) {
      history.replaceState(null, '', '#catalog');
    }
  }

  function buildSubmissionPayload() {
    const form = document.getElementById('submit-form');
    const fd = new FormData(form);
    const id = String(fd.get('id') || 'my-tweak').trim().toLowerCase();
    const author = String(fd.get('author') || 'your-handle').trim();
    const tags = [...document.querySelectorAll('#submit-tags input:checked')].map((i) => i.value);
    const today = new Date().toISOString().slice(0, 10);

    const payload = {
      id,
      name: String(fd.get('name') || 'My Tweak').trim(),
      tagline: String(fd.get('tagline') || '').trim(),
      description: String(fd.get('description') || '').trim(),
      author,
      authorUrl: `https://github.com/${author}`,
      version: String(fd.get('version') || '1.0.0').trim(),
      date: today,
      abiVersion: 1,
      format: String(fd.get('format') || 'zip'),
      tags: tags.slice(0, 6),
      featured: false,
      downloadUrl: String(fd.get('downloadUrl') || '').trim(),
      sourceUrl: String(fd.get('sourceUrl') || '').trim(),
      previewImage: '',
      palette: String(fd.get('palette') || 'paper'),
      installNote: String(fd.get('installNote') || `diatweaks local add path\\to\\${id}.zip`).trim(),
      requirements: 'Dia on Windows 11 · DiaTweaks ABI v1',
      changelog: [{ version: String(fd.get('version') || '1.0.0').trim(), date: today, notes: 'Initial submission.' }],
    };

    const issues = [];
    if (!/^[a-z0-9][a-z0-9-]{1,48}[a-z0-9]$/.test(payload.id)) issues.push('invalid slug');
    if (payload.tagline.length < 8) issues.push('tagline too short');
    if (payload.description.length < 20) issues.push('description >= 20 chars');
    if (!payload.downloadUrl.startsWith('https://')) issues.push('downloadUrl must be https://');
    if (!payload.tags.some((t) => STATUS_TAGS.includes(t))) issues.push('pick a status tag');

    return { payload, issues };
  }

  function refreshSubmissionPreview() {
    const { payload, issues } = buildSubmissionPayload();
    const json = JSON.stringify(payload, null, 2);
    document.getElementById('generated-path').textContent = `catalog/tweaks/${payload.id || 'my-tweak'}.json`;
    document.getElementById('generated-json').textContent = json;
    const status = document.getElementById('submit-status');
    status.textContent = issues.length ? `CHECK: ${issues[0]}` : 'READY FOR PR';
    status.style.color = issues.length ? '#9c3675' : '#2d6a3e';
    const prLink = document.getElementById('open-pr-link');
    prLink.href = `https://github.com/${REPO_SLUG}/new/${STORE_BRANCH}?filename=${encodeURIComponent(`catalog/tweaks/${payload.id || 'my-tweak'}.json`)}`;
  }

  function openSubmit() {
    refreshSubmissionPreview();
    document.getElementById('submit-modal').hidden = false;
    document.body.style.overflow = 'hidden';
    document.getElementById('submit-close').focus();
  }

  function wireEvents() {
    document.getElementById('search-input').addEventListener('input', (e) => {
      state.query = e.target.value;
      renderGrid();
    });
    document.getElementById('sort-select').addEventListener('change', (e) => {
      state.sort = e.target.value;
      renderGrid();
    });
    document.getElementById('reset-filters').addEventListener('click', () => {
      state.tag = 'all';
      state.query = '';
      document.getElementById('search-input').value = '';
      renderTagStrip();
      renderGrid();
    });

    ['open-submit-top', 'open-submit-hero', 'open-submit-postcard'].forEach((id) => {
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
        renderTagStrip();
        renderGrid();
      });
    });

    document.getElementById('submit-form').addEventListener('input', refreshSubmissionPreview);
    document.getElementById('submit-form').addEventListener('change', refreshSubmissionPreview);

    document.getElementById('copy-json-btn').addEventListener('click', () => {
      const btn = document.getElementById('copy-json-btn');
      const text = document.getElementById('generated-json').textContent;
      navigator.clipboard?.writeText(text).then(() => {
        btn.textContent = 'Copied JSON';
        setTimeout(() => { btn.textContent = 'Copy JSON'; }, 1500);
      });
    });

    document.getElementById('download-json-btn').addEventListener('click', () => {
      const { payload } = buildSubmissionPayload();
      const blob = new Blob([`${JSON.stringify(payload, null, 2)}\n`], { type: 'application/json' });
      const url = URL.createObjectURL(blob);
      const a = document.createElement('a');
      a.href = url;
      a.download = `${payload.id || 'my-tweak'}.json`;
      document.body.appendChild(a);
      a.click();
      a.remove();
      URL.revokeObjectURL(url);
    });
  }

  async function init() {
    document.getElementById('today-label').textContent = new Date()
      .toLocaleDateString('en-US', { month: 'long', day: 'numeric', year: 'numeric' })
      .toUpperCase();

    wireEvents();

    try {
      const resp = await fetch('catalog/index.json', { cache: 'no-store' });
      if (!resp.ok) throw new Error(`HTTP ${resp.status}`);
      state.catalog = await resp.json();
    } catch (err) {
      console.error('Failed to load catalog/index.json:', err);
      state.catalog = { tweaks: [], latestIssue: 0, abiVersion: 1 };
    }

    document.getElementById('issue-label').textContent = `ISSUE NO. ${padIssue(state.catalog.latestIssue || state.catalog.tweaks.length)}`;
    renderHeroSpotlight();
    renderFeaturedBand();
    renderTagStrip();
    renderGrid();

    if (location.hash.startsWith('#tweak/')) {
      const id = decodeURIComponent(location.hash.slice('#tweak/'.length));
      openDetail(id);
    }
  }

  document.addEventListener('DOMContentLoaded', init);
})();
