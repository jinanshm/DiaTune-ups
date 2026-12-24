# Dia Design System (Observed December 2026)

Design tokens, typography, layout patterns, and editorial voice observed directly from the live `diabrowser.com` pages:

- `https://www.diabrowser.com/`
- `https://www.diabrowser.com/apps`
- `https://www.diabrowser.com/release-notes/smarter-splits`
- `https://www.diabrowser.com/changelog`

Use this document as the design reference for Dia Tune-ups web surfaces (especially the `gh-pages` tweaks store). Do not commit commercial font binaries to git; reference the family names below and attach licensed copies privately (e.g., via deploy-time secret stylesheet).

---

## 1. Visual Direction

The current `diabrowser.com` replaces the older cool-gray weekly newspaper layout with a **warm, tactile, quiet editorial product system**:

- **Warm linen-paper canvas** (`#fbfaf6`), never cold `#f7f7f7` gray.
- **Floating frosted capsule navigation** centered at the top (`#dddddd77`, `backdrop-filter: blur(...)`, `9999px` radius) instead of a heavy full-width masthead bar.
- **Painterly atmospheric photography & soft grain** (`feTurbulence` noise overlay) used sparingly in top edge strips, card covers, and feature backdrops.
- **Delicate medium-weight serif display type** (`Exposure VAR` at weight `450–550`, never heavy `700`), paired with clean geometric-humanist sans (`ABC Oracle` at `300–500`) and occasional handwritten signatures (`Ammer Handwriting`).
- **One stark black anchor** for primary pill CTAs (`#000000`, `9999px` radius) and the dark postcard callout.
- **Hairline borders over heavy shadows** (`1px solid rgba(0, 0, 0, 0.08–0.12)`).

---

## 2. Color Tokens (Exact `:root` Values)

| Token | Value | Role |
|---|---|---|
| `--background` | `#fbfaf6` | Primary warm paper page canvas |
| `--surface` | `#ffffff` | Pure white insert frames, modals, release notes |
| `--white` | `#f8f8f8` | Text on black pill buttons and subtle inset panels |
| `--black` | `#000000` | Primary pill CTA fill, dark postcard panel, active segment |
| `--header-background` | `#dddddd77` | Floating translucent pill navigation bar |
| `--primary` | `rgba(0, 0, 0, 0.85)` | Headlines and primary body copy |
| `--secondary` | `rgba(0, 0, 0, 0.60)` | Supporting subtitles and card descriptions |
| `--tertiary` | `rgba(0, 0, 0, 0.45)` | Quiet metadata, dates, inactive nav/filter text |
| `--quaternary` | `rgba(0, 0, 0, 0.20)` | Subtle decorative dividers |
| `--stroke-light` | `rgba(0, 0, 0, 0.06)` | Soft inner card hairlines |
| `--stroke-medium` | `rgba(0, 0, 0, 0.12)` | Card edges, outlined filter pills, arrow circles |
| `--fill-secondary` | `rgba(0, 0, 0, 0.08)` | Gentle hover/button surface |
| `--fill-tertiary` | `rgba(0, 0, 0, 0.04)` | Soft inset chips and empty dropzones |

### Signature Atmospheric Gradients

| Token | Value |
|---|---|
| `--creamsicle-gradient` | `linear-gradient(180deg, #fff1ac 60%, #ff6f3c)` |
| `--grapefruit-gradient` | `linear-gradient(180deg, #ffada0 60%, #96d0ff)` |
| `--cotton-candy-gradient` | `linear-gradient(180deg, #96d0ff 60%, #ffc1fd)` |
| `--sunshine-gradient` | `linear-gradient(180deg, #5092c7 60%, #ffb005)` |
| `--twilight-gradient` | `linear-gradient(180deg, #c679c4 60%, #ffada0)` |
| `--midnight-gradient` | `linear-gradient(180deg, #340b05 60%, #5092c7)` |

Accent primaries (`#fa3d1d`, `#0358f7`, `#fd02f5`, `#ffb005`, `#340b05`) appear only inside artwork, subtle floating emblems, and atmospheric washes—never as loud UI chrome or button fills.

---

## 3. Typography

Loaded font families observed via `document.fonts`:

- **`Exposure VAR`** — Display serif, weights **`450` / `500` / `550`** (tight tracking `-0.04em` to `-0.05em`).
- **`ABC Oracle`** — Primary UI, navigation, buttons, body, and changelog headings, weights **`300` / `350` / `400` / `500` / `700`**.
- **`ABC Oracle Triple`** — Filter pills and compact editorial labels, weight **`400`**.
- **`ABC Favorit Mono`** — Sparse tiny metadata (issue numbers, dates), weight **`400`**.
- **`Ammer Handwriting`** — Warm human sign-offs (`Shipped by …`, `— Jinansh`), weight **`400`**.

| Role | Family | Size | Weight | Line Height | Tracking |
|---|---|---:|---:|---:|---:|
| Store / Apps Hero | `Exposure VAR` | `clamp(44px, 6.2vw, 96px)` | `550` | `1.04` | `-0.04em` |
| Section Display | `Exposure VAR` | `clamp(30px, 3vw, 48px)` | `500–550` | `1.16` | `-0.04em` |
| Card Headline | `Exposure VAR` | `24px` | `550` | `1.17` | `-0.02em` |
| Changelog Month | `ABC Oracle` | `32–54px` | `300` | `1.1` | `-0.04em` |
| UI / Pill Button | `ABC Oracle` | `15–16px` | `500` | `1` | `0em` |
| Body Copy | `ABC Oracle` | `16–18px` | `400` | `1.6` | `-0.015em` |
| Eyebrow / Date | `ABC Favorit Mono` | `11–12px` | `400` | `1.3` | `0.08em` |
| Sign-off | `Ammer Handwriting` | `16–20px` | `400` | `1.2` | `0em` |

**Note:** Avoid `font-weight: 700` on `Exposure VAR`—the elegance of the current Dia site comes specifically from the lighter `450–550` display stroke.

---

## 4. Brand Voice & Copywriting

Titles and sentences are **short, warm, human, and free of implementation jargon**:

- Live examples:
  - *"More than a browser. A better workday."*
  - *"All your apps, working together."*
  - *"Keep your team in sync"*
  - *"Your designs, connected"*
  - *"From meeting to momentum"*
  - *"Cleaner pins, steadier connections"*
  - *"Work your way"* / *"Context comes to you"*
  - *"Shipped by Connor"*
  - *"Ready for a better day?"*

**Store copy rules:**
- Write benefit-led 3–6 word headlines on cards (e.g., *"Snowfall for your new tab"*, *"Calm space for your work"*), paired with the tweak's name above it.
- Never show internal implementation terms (`MSIX`, `ABI v1`, `JSON schema`, `CommandBarCard`, `patchKeys`, raw terminal paths) in primary browsing surfaces.
- Keep technical install commands tucked inside a collapsed *How to install* disclosure in the detail modal.

---

## 5. Layout Architecture for the Tweaks Store

Inspired directly by `/apps` (discovery cards) + `/changelog` (chronological updates) + the tactile dark postcard:

1. **Top atmospheric edge strip** (~84px misty textured wash at the top of the viewport, fading gently into `#fbfaf6` paper).
2. **Floating centered pill navigation** (`position: fixed` or `sticky`, frosted `#dddddd77`, `9999px` radius): black `D` emblem mark + `Library` · `Updates` · `Submit`.
3. **Hero** (`/apps` rhythm): oversized `Exposure VAR` `550` headline (*"All your tweaks, working together."*), calm 2-line `ABC Oracle` subtitle, and one black full-pill CTA (`Browse tweaks`).
4. **Featured / Library Row** (`/apps` card anatomy):
   - Section heading (`Exposure VAR` `32px` `550`) left, circular `←` / `→` subtle buttons + pill status filters (`All`, `Stable`, `Beta`, `Experimental`) right.
   - Cards (`12px` radius, `#fbfaf6` / `#ffffff`, `1px solid rgba(0,0,0,0.08)`):
     - Edge-to-edge **16:10 atmospheric top cover** (real uploaded screenshot/video when present; otherwise a rich textured Dia gradient wash with grain—never flat boxes or cartoon drawings).
     - Compact bottom content: small mark + tweak name, punchy `Exposure VAR` `24px` `550` headline, bottom row with plain status word (`Experimental`, `Beta`, `Stable`) left and thin arrow `→` right.
5. **Updates View** (`/changelog` rhythm, reachable via the floating bottom-center **`Library | Updates`** pill switch):
   - Clean chronological 2-column entry grid grouped by month (`ABC Oracle` light `300`), each signed **`Shipped by <Author>`** in handwritten italic!
6. **Dark Postcard Insert** (`#000000`, `20px` radius):
   - Tactile physical collage on the right: circular SVG postmark, perforated white postage stamp, and slightly rotated pinned paper card (with coral pin dot) previewing the submission note—never code jargon.
   - Plain-English copy emphasizing **repo-only pull requests** (reviewable source + uploaded screenshots/videos, no external download links).
7. **Detail & Submission Modals**:
   - **Detail:** Clean `/release-notes/` style reader with full-width media (image or `<video controls>`), serif title, human summary, `Shipped by` credit, direct `.zip` **Download** pill, `View files` link, and collapsed *How to install*.
   - **Submit:** Drag-and-drop **image/video preview uploader** (`PNG/JPG/WebP/GIF` up to 10 MB, `MP4/WebM` up to 25 MB), plain-English fields, **no external download/source/media URLs allowed**—everything lives safely inside a Pull Request on this repository.

---

## 6. Security Model (Store Submissions)

- **Repository-only sources:** Every tweak's source folder MUST live under `tweaks/<Folder>/` on the `gh-pages` branch so reviewers can inspect every line in the PR diff.
- **No external download links:** `downloadUrl` is strictly `downloads/<id>.zip`, built automatically by CI from `sourceFolder`.
- **No external media links:** `previewMedia` is strictly empty or a relative `media/<id>.(png|jpg|jpeg|webp|gif|mp4|webm)` uploaded in the same PR.
- **Owner PRs (`@jinanshm`)** auto-merge after strict data-only validation; **community PRs** never auto-merge and notify `@jinanshm` for manual review.
