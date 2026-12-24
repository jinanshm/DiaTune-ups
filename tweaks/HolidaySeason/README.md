# Holiday Season (local tweak)

Anthropic-style seasonal snow for Dia's new-tab chat box, ported faithfully
from Anthropic's shipped `meandering_orbit` modules (drift field, piles,
plow, snowball/snowman physics, flake sprites, wind field, palettes).

Build/install:

```powershell
cd C:\Users\Jinansh\DiaTweaks-Windows
.\diatweaks.cmd local add tweaks\HolidaySeason
.\diatweaks.cmd launch
```

Notes / deliberate deviations from the JS original:

- Rendering uses the original's software (2D canvas) path: same generated
  flake sprite sheet and same per-pixel pile shading, composited into a
  click-through layered overlay owned by Dia's main window. WebGL instancing
  is replaced by bilinear sprite stamps (visually equivalent).
- Pointer input is polled (hover plow + button grab/drop) instead of DOM
  events, since Dia's homepage is native WinUI, not a web page.
- Touch input is not supported.
- Ground-layer timing: Anthropic starts the bottom ground drift after 600s
  of page time with a 1080s growth constant. This port pre-warms the elapsed
  clock to 600s so the ground layer begins growing immediately on Dia (whose
  sessions are short-lived), keeping the original 1080s growth curve.
- Tab switching hides the overlay synchronously via a `Visibility` callback
  on Dia's `newTabPage` grid (no lingering frame on website tabs), and the
  snow only anchors to the center new-tab chat box (never the toolbar /
  address bar pill).
- Performance: waitable-sleep animation thread with idle backoff to 100ms,
  per-frame client-rect tracking, smoothed box anchor during resizes,
  debounced drift/pile rebuilds while dragging the window, cached pile/
  ground layers (bilinear blit only on repaint/move), cached combined
  heights, and a handle-cached bounds poll.
