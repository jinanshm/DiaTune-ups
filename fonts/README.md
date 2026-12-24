# Licensed Web Fonts

No commercial font files are committed to this repository.

`styles.css` references the editorial families from the design spec by name:

- `ABC Oracle Triple`
- `ABC Oracle`
- `Exposure VAR` / `Exposure Variable`
- `ABC Favorit Mono`
- `Quadrant Text Mono`

When you are ready to load your licensed copies securely (for example from a domain-locked private CDN, Cloudflare Worker with `Referer`/Origin check, or authenticated internal stylesheet):

1. Serve a small CSS file containing your `@font-face` declarations with `font-display: swap`.
2. Either point the commented `<link id="licensed-fonts-stylesheet" ...>` in `index.html` to that URL, **or** inject it at deploy time inside `.github/workflows/deploy-pages.yml` from a GitHub Actions secret (`FONTS_CSS_URL`) so the URL itself never has to live in git.
3. Locally, you can also test your stylesheet in the browser console without editing any file:
   ```js
   localStorage.setItem('diatweaks-fonts-css', 'https://your-private-host/fonts.css');
   location.reload();
   ```
   (Only `https://` URLs are accepted by the loader in `app.js`.)
