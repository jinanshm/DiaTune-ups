# Dia Tune-ups — Tweaks Store (`gh-pages`)

This branch hosts both the GitHub Pages storefront and the local tweak source packages under `tweaks/`.

## Layout

- `index.html`, `styles.css`, `app.js` — storefront website
- `tweaks/` — local tweak source folders (auto-packaged into `downloads/<id>.zip` during build)
- `media/` — uploaded screenshot and video previews (`png`, `jpg`, `webp`, `gif`, `mp4`, `webm`)
- `catalog/tweaks/<id>.json` — one entry per tweak
- `catalog/index.json` — compiled catalog index
- `fonts/README.md` — how to attach licensed font stylesheets securely without committing font files

## Pull Request Workflow

- **Owner PRs (`@jinanshm`)** targeting `gh-pages` are validated, auto-merged, and trigger a Pages rebuild.
- **External PRs** are never auto-merged. They are labeled `community-submission` + `needs-review`, assigned to `@jinanshm` for review, and ping `@jinanshm` (plus optional `SUBMISSION_WEBHOOK_URL`).

## One-time GitHub Settings

1. **Settings → Pages → Source:** choose **GitHub Actions**.
2. **Settings → Actions → General → Workflow permissions:** choose **Read and write permissions**.
3. *(Optional secrets)*: `FONTS_CSS_URL`, `SUBMISSION_WEBHOOK_URL`, `STORE_BOT_TOKEN`.
