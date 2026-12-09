# Cashout Studio design system

This documents the system the application actually uses (`frontend/src/style.css`
and the components), and the extensions made for Cashout Studio 2.0.0. The
identity is Cashout's own: no LYNX styling was imported.

## Visual identity

### Colour tokens (`@theme` in `style.css`)

| Token | Value | Use |
|---|---|---|
| `--color-bg` | `#070a0f` | window backdrop |
| `--color-panel` | `#0d131b` | panels |
| `--color-panel-2` | `#131b25` | raised controls |
| `--color-panel-3` | `#1a2430` | pressed / selected |
| `--color-border` | `#1f2b38` | hairlines |
| `--color-border-strong` | `#2b3a4a` | focus / active edges |
| `--color-text` | `#e6edf3` | primary text |
| `--color-text-dim` | `#8296ab` | labels |
| `--color-text-faint` | `#55697d` | tertiary |
| `--color-accent1` | `#24e1c0` | aqua: primary accent, active state |
| `--color-accent2` | `#38bdf8` | sky: data, waveforms, secondary |
| status queued/running/done/failed/cancelled | `#f0b429` `#38bdf8` `#34d399` `#f43f5e` `#64748b` | job and engine state |
| wave low/mid/hot | `#1d7f9c` `#38bdf8` `#24e1c0` | meters and waveforms |

Dark only, by design (`color-scheme: dark`).

### Typography

- Inter, then Segoe UI Variable / system-ui.
- Body 13 px / 1.45 for density; headings tighten tracking by `-0.015em`.
- Tabular numerals for every changing value.
- 9-11 px labels in the rack and mixer, uppercase with wide tracking for
  engraved captions.

### Shape and depth

- 2 px base radius (`--radius`); the Tailwind radius scale is remapped to
  2-4 px. Circles stay circles.
- Surfaces are rack units: vertical face gradient, a 1 px lit top lip, a dark
  bottom shade, almost no rounding.
- `.well` / `.inset` recess displays and meters; `.rack-strip` is the brushed
  caption bar; `.engraved` is cut lettering.
- Glass is used only for things that float (modals, sidebar).

### Motion

- Everything under 250 ms; 1 px key travel on press; `breathe` 2.4 s for
  running engines; `prefers-reduced-motion` collapses all of it.

## DAW components

| Component | Where | Notes |
|---|---|---|
| Transport bar | `TransportBar.vue` | clock, bar:beat:sixteenth, BPM, loop, metronome, record lamps, undo/redo, save state, collab status |
| Window strip | `EditorPage.vue` | F5-F9, lit LED per window, FL-style toggles |
| Track header | `TimelineLane.vue` | one row: colour, name, M/S, level, pan, meter; full strip behind "⋯" |
| Clip | `TimelineClip.vue` | canvas waveform, trim handles, fade handles, gain badge, mute, context menu |
| Mixer strip | `MixerPanel.vue` | vertical fader, pan trim, segmented meter, M/S, insert rack + live inserts |
| Channel rack row | `ChannelRack.vue` | enable, colour, M/S, name, level, pitch, roll, fx, order, clear, delete, step grid |
| Pattern bank | `ChannelRack.vue` | pattern chips with colour, rename, add/duplicate/delete |
| Piano Roll note | `PianoRoll.vue` | channel colour, velocity opacity, mute hatch, selection ring, resize handle |
| Piano Roll grid | `PianoRoll.vue` | black-key shading, scale tint, bar/beat rules, ghost notes, playhead |
| Parameter lane | `PianoRoll.vue` | velocity / pan / fine pitch, switchable |
| Ruler | `EditorPage.vue` | time marks, peer cursors, playhead flag |
| LEDs and meters | throughout | `.led`, `.meter-well`, `.meter-fill` |

## Interaction standards

- Keyboard: FL-compatible tools P/E/C/D/M, Space, R, L, S, Delete, Ctrl+S/Z/Y/B/C/V,
  F5-F9; Piano Roll adds Ctrl+A/C/X/V/B/Q, arrows, Escape, and A-K/Z/X as a piano.
- Selection: click selects, Shift/Ctrl toggles, marquee in the roll's select tool,
  Ctrl+A selects all.
- Resizing: dock edge drag (height remembered), Piano Roll zoom, clip trim and fades.
- Scrolling/zoom: Ctrl+wheel zooms the roll and the playlist.
- Panel visibility: window strip, browser toggle, tools rail toggle, all remembered.
- Undo: one snapshot per gesture - drags commit on pointer-up, not per pixel.

## What 2.0.0 added to the system

- Pattern bank row in the rack (chips, colour, CRUD).
- Step accent opacity and channel enable/colour/order controls.
- Piano Roll tool buttons, chord/scale selectors, MIDI buttons, parameter lanes.
- Live insert editor in the mixer strip.
- Clip fade handles, gain badge and context menu.
- Import card on the projects page.

## Not done

The guide asks for a redesign of all 22 interface areas. This release documents
and extends the existing system; a full redesign of every page (settings,
dialogs, onboarding, plugin manager) remains open and is tracked in
`docs/IMPLEMENTATION_STATUS.md`.
