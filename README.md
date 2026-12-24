# Dia Tune-ups — Local Tweaks Store (`gh-pages`)

Static editorial storefront and PR-driven registry for DiaTweaks Windows local tweaks (`%LOCALAPPDATA%\DiaTweaks\local\`).

## How submissions work

Each tweak is a single JSON file in `catalog/tweaks/<id>.json` matching `catalog/schema.json`. Start from `catalog/examples/tweak.template.json` or use the **Submit a tweak** generator on the site.

- **Owner PRs** (authored by `@jinanshm`) targeting `gh-pages` are validated strictly as JSON data, labeled (`owner-submission`, `auto-merged`, plus tag labels), squash-merged automatically, and trigger a fresh Pages deploy.
- **Community PRs** (authored by anyone else) are **never** auto-merged. They are validated, labeled (`community-submission`, `needs-review`, plus tag labels), assigned to `@jinanshm` for review, and trigger a GitHub `@mention` + review-request notification (plus an optional webhook ping if `SUBMISSION_WEBHOOK_URL` is configured).

## Status & category tags

Every entry must include at least one status tag:

- `stable` · `beta` · `experimental` · `deprecated`

Optional origin/category tags:

- `official` · `community` · `visual` · `productivity` · `sidebar` · `toolbar` · `window` · `developer` · `utility`

## One-time GitHub setup after pushing `gh-pages`

1. **Settings → Pages → Build and deployment → Source:** choose **GitHub Actions**.
2. **Settings → Actions → General → Workflow permissions:** choose **Read and write permissions** and allow Actions to create/approve pull requests if prompted.
3. *(Optional)* Add secret **`SUBMISSION_WEBHOOK_URL`** (Discord/Slack/generic webhook) for instant off-GitHub alerts on external PR submissions.
4. *(Optional)* Add secret **`FONTS_CSS_URL`** (an `https://` URL to your privately hosted licensed `@font-face` stylesheet) so `deploy-pages.yml` injects the licensed fonts at deploy time without committing font binaries to git. See [`fonts/README.md`](fonts/README.md).
5. *(Optional)* Add secret **`STORE_BOT_TOKEN`** (fine-grained PAT with `contents`, `pull_requests`, `issues`, `actions` write) if you want merged commits to trigger native `push` workflows directly. Without it, `tweak-pr-triage.yml` explicitly dispatches `deploy-pages.yml`.

## Local development

```bash
python3 scripts/validate_catalog.py
python3 scripts/build_catalog.py
python3 -m http.server 8080
```
