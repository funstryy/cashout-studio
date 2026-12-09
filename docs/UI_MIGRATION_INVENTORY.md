# Cashout UI migration inventory (2.1)

The 22 application areas the redesign covers, as they actually stand. "Migrated"
means the surface uses the shared primitives (`DawButton`, `DawDialog`,
`DawField`, `DawSelect`, `DawToggle`, `DawNotice`, `DawPanel`) and passed
`vue-tsc` + Vitest + locale parity + AI isolation at the commit.

| # | Area | Status | Notes |
|---|---|---|---|
| 1 | Main application shell | MIGRATED | window strip, tools rail, revoice dialog, plugin notices (`87a64c8`) |
| 2 | Navigation | MIGRATED | `AppSidebar` (pre-existing design) |
| 3 | Transport | MIGRATED | toggles, history, save, session indicator (`136ea32`, `f4985ff`) |
| 4 | Browser / file browser | MIGRATED | header, breadcrumbs, rows, preview, pick, add folder |
| 5 | Project library | MIGRATED | projects page join controls and rows (`8c44458`, `fd8b2ac`) |
| 6 | Channel Rack | MIGRATED | pattern bank, header and channel rows (`0170313`); step pads are the sequencer cell itself |
| 7 | Piano Roll | MIGRATED | header controls, grid chrome, keyboard column (`074f7ab`) |
| 8 | Playlist | MIGRATED | toolbar, automation lane, clip chrome, track header (`f7ccfd4`, `9451608`) |
| 9 | Automation editor | MIGRATED | `DawButton` controls (`9d8018a`) |
| 10 | Mixer | MIGRATED | rack-panel strip body, inserts, sidechain, segmented meters (`2821043`) |
| 11 | Instruments | MIGRATED | `InstrumentPanel` header, fields and preset row (`ce3f312`) |
| 12 | Effects | PARTIAL (protected) | mixer effect editor migrated; `EffectDesigner.vue` is in the protected-AI manifest and was reverted (`1179bf1`) |
| 13 | Plugin manager | MIGRATED | `772c186` |
| 14 | Plugin windows | NOT MIGRATED | native plugin editors are the plugin's own UI |
| 15 | Audio settings | MIGRATED | `0cb2ffb` |
| 16 | MIDI settings | MIGRATED | `8f504c5` |
| 17 | Project settings | MIGRATED | `ProjectSettingsDialog`: name, tempo, loop region, master volume, timeline zoom, track/schema readout; opened from File ▸ Project settings |
| 18 | Preferences | MIGRATED | `cfcfdc3`, edition line `e9169a9` |
| 19 | Multiplayer presentation | NOT MIGRATED | `CollabPanel.vue` is inside the protected-AI manifest |
| 20 | AI workspace | NOT MIGRATED | AI views are inside the protected-AI manifest |
| 21 | Onboarding | MIGRATED | `df0aff1` |
| 22 | About / Help | MIGRATED | `1a50305` (Help), `63e8ecb` (About) |
| - | Error / recovery states | MIGRATED | `DawNotice`, recovery dialog (`f5fca3c`) |
| - | Export / rendering UI | MIGRATED | export controls (`67da465`) |
| - | Recording panel | MIGRATED | `258b87a` |

## Blocked by design

Areas 19 and 20 are inside `installer/protected_ai_files.sha256`. Editing them
requires the owner's explicit authorization and an update of that manifest;
the AI isolation check must keep passing otherwise.

## Shared components migrated

Beyond the 22 areas, these shared components now use the design system:
`DawButton`, `DawDialog`, `DawField`, `DawSelect`, `DawToggle`, `DawNotice`,
`DawPanel` (the primitives themselves), plus `PageFrame`, `EditableTitle`,
`StatusBadge`, `ProgressBar`, `ChipGroup`, `FilterSortBar`, `TagInput`,
`CollapsibleDetails`, `MenuBar`, `HelpModal`, `PreferencesDialog`,
`MixerModal`, `ChannelStrip`, `LibraryPicker`, `WaveformPlayer`,
`BatchABPlayer` and `ModelOfflineBanner`.

## Not finished

- **Protected AI surfaces** (areas 19, 20 and the protected panels inside 12:
  `EffectDesigner`, `CollabPanel`, `GenerativeFill`, `MasteringPanel`,
  `CoProducerPanel`). Editing them needs the owner's explicit authorization and
  a deliberate manifest update. An attempt to migrate `EffectDesigner` was
  caught by `scripts/check_ai_isolation.py` and reverted in `1179bf1`.
- **Project settings** (area 17): the project name lives in the transport; there
  is no dedicated settings page yet.
- **Domain-specific widgets** intentionally stay local markup because they are
  not generic controls: sequencer step pads, clip fade/trim handles, plugin
  editor windows (the plugin's own UI).

The generic button / select / toggle migration is complete across the
non-protected surfaces. The migrated workspace, channel rack and piano roll
were also run in the live app (Vite + backend, driven in the in-app browser) and
inspected; see the completion ledger's visual-QA section.
