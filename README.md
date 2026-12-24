# Dia Tune-ups — Tweaks Store (`gh-pages`)

This branch hosts the GitHub Pages storefront, local tweak source folders, preview media, and PR review workflows. See [`DESIGN.md`](DESIGN.md) for the current `diabrowser.com` design tokens and editorial guidelines.

## Repository-Only Submission Policy

For security, external download links, external source URLs, and external preview links are **rejected by validation**. Every pull request submitting a tweak to `gh-pages` must include:

- `tweaks/<FolderName>/` — reviewable source code
- `catalog/tweaks/<id>.json` — entry metadata (`downloadUrl` must be `downloads/<id>.zip`, built automatically by CI)
- `media/<id>.(png|jpg|jpeg|webp|gif|mp4|webm)` — optional screenshot or short video preview

## PR Workflow

- **Maintainer PRs (`@jinanshm`)**: validated strictly as data, labeled, squash-merged automatically, and trigger a fresh Pages deploy.
- **External PRs**: never auto-merged; labeled `community-submission` + `needs-review`, assigned to `@jinanshm` for review, and trigger an `@jinanshm` mention + optional `SUBMISSION_WEBHOOK_URL` alert.

## One-time GitHub Setup

1. **Settings → Pages → Source:** choose **GitHub Actions**.
2. **Settings → Actions → General → Workflow permissions:** enable **Read and write permissions**.
3. *(Optional secrets)*: `FONTS_CSS_URL` (private licensed font stylesheet URL), `SUBMISSION_WEBHOOK_URL`, `STORE_BOT_TOKEN`.
