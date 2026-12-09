# GitHub presentation

Goal: the public repository shows Cashout Studio as its own product, with
screenshots captured from the real application.

## Current state

| Asset | State |
|---|---|
| README | Cashout-branded, rewritten in `a028c5c`; updated again for the 2.0.0 import feature |
| Logo | `frontend/public/cashout-studio-logo.svg` (Cashout's own) |
| Existing hero images | `docs/hero.png`, `docs/hero-ru.png` - Cashout's own, but from the earlier design |
| New screenshots | **Not captured** - see below |
| Social preview | Not changed (GitHub-side setting) |
| Release graphics | Not created |
| Issue/PR templates | Cashout's own, unchanged |

## Screenshot plan

Directory: `docs/assets/screenshots/` (created with a README).

To capture, run the app and take consistent 1600x1000 captures on the same
project, theme and zoom:

1. Main workspace
2. Channel Rack (patterns, steps, piano roll open)
3. Piano Roll (scale, chords, velocity lane, ghosts)
4. Playlist / arrangement (clips, fades, colours)
5. Mixer (faders, live inserts)
6. Instruments - *only when a native instrument UI exists*
7. Effects - the live insert editor
8. Plugin management
9. AI workspace
10. Stem separation
11. Multiplayer session
12. Settings

Rules: real application only, no mockups, no LYNX imagery, no personal data,
no debug overlays. A feature without a working interface is simply not
pictured.

## Why they are not done in this session

The session focused on the LYNX source-reuse integration and the DAW data
path. Capturing twelve consistent screenshots requires driving the desktop
app with a demonstration project; doing it from an unreliable environment
would produce exactly the misleading images the guide forbids. The plan above
is ready to execute, and the README keeps the existing Cashout-owned imagery
until real new captures replace it.
