# Cashout UI migration inventory (2.1)

The 22 application areas the redesign covers, as they actually stand. "Migrated"
means the surface uses the shared primitives (`DawButton`, `DawDialog`,
`DawField`, `DawSelect`, `DawToggle`, `DawNotice`, `DawPanel`) and passed
`vue-tsc` + Vitest + locale parity + AI isolation at the commit.

| # | Area | Status | Notes |
|---|---|---|---|
| 1 | Main application shell | PARTIAL | Sidebar and PageFrame migrated; App shell unchanged |
| 2 | Navigation | MIGRATED | `AppSidebar` (pre-existing design) |
| 3 | Transport | MIGRATED | toggles, history, save, session indicator (`136ea32`, `f4985ff`) |
| 4 | Browser / file browser | MIGRATED | header, breadcrumbs, rows, preview, pick, add folder |
| 5 | Project library | MIGRATED | projects page join controls and rows (`8c44458`, `fd8b2ac`) |
| 6 | Channel Rack | PARTIAL | MIDI strip migrated; channel rows still local markup |
| 7 | Piano Roll | PARTIAL | tool cluster and header action keys migrated |
| 8 | Playlist | PARTIAL | toolbar migrated; automation lane migrated; clip chrome local |
| 9 | Automation editor | MIGRATED | `DawButton` controls (`9d8018a`) |
| 10 | Mixer | PARTIAL | strip M/S, insert slots, live inserts, picker migrated |
| 11 | Instruments | PARTIAL | `InstrumentPanel` written; controls partly local |
| 12 | Effects | PARTIAL | effect editor in the mixer migrated; designer local |
| 13 | Plugin manager | MIGRATED | `772c186` |
| 14 | Plugin windows | NOT MIGRATED | native plugin editors are the plugin's own UI |
| 15 | Audio settings | MIGRATED | `0cb2ffb` |
| 16 | MIDI settings | MIGRATED | `8f504c5` |
| 17 | Project settings | PARTIAL | project name is in the transport; no dedicated page |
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

The main shell, the channel rows, the piano roll grid, playlist clip chrome,
most mixer strip details, the effect designer and project settings still carry
local markup. The design system exists and the migration is real, but the
22-area redesign is not complete.
