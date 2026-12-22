# NOTES: Caesar III (Julius) on the Tanmatsu

## The human's answers
- 2026-12-23: started with `/port-game` in `tanmatsu-julius`; no other instruction yet. The opening message
  with the defaults below was sent; no objection so far (not the same as a yes).

## Questions for the human (open)
- Is the badge free, and which sessions share it? (Before the first install.)
- Can the SD card go in a card reader? The data is 530 MB.

## Decisions
- Engine: bvschaik/julius 9e8d38a (2026-12-21), an unchanged submodule at `components/julius/julius`.
  Not Augustus: it draws through SDL's GPU renderer. Julius draws in software to one canvas and uses SDL
  only in `src/platform/` (16 files): those are left out and written again in `components/julius/port/`.
- Scaffold: tanmatsu-dethrace (e25862f). Kit: annejan/tanmatsu-port-kit 2dd8dd4 (all MIT/BSD).
- Licence: AGPL-3.0 like Julius (its LICENSE.txt; no "or later" statement found), with REUSE.
- Data: GOG installer `~/Downloads/setup_caesartm_3_1.0.1.0_(76354).exe`, extracted with innoextract:
  root files 95 MB, `wavs` 171 MB, `smk` 206 MB, `555` 62 MB. No MP3 music in this copy.
- Data folder on the card: `/sd/caesar3` (the game's files as installed), log in `/sd/caesar3/julius-log.txt`.
- Memory is the hard part: Julius mallocs about 52 MB of 32-bit pixels (`src/core/image.c:28-35`), the badge
  has about 28 MB of PSRAM. Plan: 16-bit pixels.
- Video: 640x480 RGB565, the game's minimum, shown at scale 1 by `tpk_display` (80 px black left and right).
- NVS: never erase (the launcher's WiFi settings live there; tanmatsu-themehospital `main/main.c:186`).
- Volume starts at 60 (tpk_audio starts at 100; a Theme Hospital playtest stopped at once on that).

## Badge protocol
- `badge_claim` with `sd_folders: ["caesar3"]`, `appfs_install`, `badge_release`. Ask before each.

## Builds
| # | Commit | What changed | Result |
|---|---|---|---|

## Lessons for the skill
