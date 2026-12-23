# NOTES: Caesar III (Julius) on the Tanmatsu

## The human's answers
- 2026-12-23: started with `/port-game` in `tanmatsu-julius`; no other instruction yet. The opening message
  with the defaults below was sent; no objection so far (not the same as a yes).

- 2026-12-23 00:45: "SD card can go in when home (half an hour or so)": the data goes on with a card
  reader. Staged for it: the scratchpad's `card/caesar3` (521 MB, 589 files; scratchpad, not durable).
- 2026-12-23: the human asked whether the 16-bit change "can be done in a cleaner way": no forks of Julius
  files. All changes are text patches at configure time (`components/julius/patch_engine.py`).

- 2026-12-23, build 1 (debug) played by the human: "Yes, It was perfect . . I played and quit via menu
  instead of power or FnEsc". So seen and played: the game, and Exit from the game's own menu. The human did
  not name: sound, save and load, the pointer on the keys, Fn + Esc, the power button.

- 2026-12-23: "yes plz" to a public repository: https://github.com/annejan/tanmatsu-julius, `main` pushed.
  CI green from 10a683a on (run 51212761812: reuse, build). "also publish to app repo .. I think": the pull
  request to Nicolai-Electronics/app-repository is wanted, after the tag and the CI binary on the badge.

- 2026-12-23, release build of build 1: "load, save, exit . . all of it worked ..  and so did the game".
  The human did not name: sound, the mouse unplug, the pointer on the keys, Fn + Esc.
- 2026-12-23, the CI binary of 0.1.0 on the badge, and the pull request: "yes it's perfect".
  Pull request: https://github.com/Nicolai-Electronics/app-repository/pull/345 (branch add-julius-0.1.0 on
  annejan/app-repository; verify_metadata and license/cla pass).
- 2026-12-23: "merged". Pull request 345 merged at 01:35 UTC (1c38462). The store serves it since the
  Deploy run 51220004509 (about 2 minutes after the merge; 404 before): all 6 files at
  https://apps.tanmatsu.cloud/v1/repository/com.annejan.julius/ checked from the host, julius.bin and
  LICENSE byte for byte the release's. Not tested: the install in the launcher itself.

## Questions for the human (open)
- None.

## For a later release
- Not tested yet: pointer on the keys, videos, a large city, Steam files, install from the launcher's store.
- The dropped-record path of port kit 8a93df8 was not seen on the badge in this app (no other app's record was
  in RTC memory at the 0.1.1 run).

## Other sessions (from the Tanmatsu skills session, 2026-12-23 00:30)
- The badge is shared with tanmatsu-mor (Master of Orion), tanmatsu-homm2 and the PonyCamp demo session.
  `badge_status` then: USB absent, claim free. AppFS was full on 22 December: `appfs_list` before the first
  install, and ask the human before another session's app goes.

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
- Video: 800x480 RGB565, the whole panel. Julius has no check against it; its 640x480 windows sit in the
  middle (dialog offset 80, 0). The canvas persists between frames (windows draw their background only on
  a change), so each frame is copied to one of two `tpk_display` pictures and the pointer drawn on the copy.
- Pixels: `color_t` stays 32-bit (colours carry alpha); stored pixels and the canvas are `pixel_t`, RGB565
  (`port/jl_pixel.h`). No header of Julius changes: `image_data()` becomes `jl_image_data()`, canvas memory
  behind `color_t*` in the headers is `pixel_t`. Main pictures 13.7 MB (read at the buffer's end, converted
  towards its start), enemy 1.15 MB, scratch 1.6 MB, empire map 4 MB only from its first draw until the
  next city loads.
- Smacker: tree nodes 12 bytes from 64 KB blocks, not 324,262 mallocs for the intro.
- Sound: own mixer at 22050 Hz (all 437 WAVs are 8-bit 22050 Hz), doubled to tpk_audio's 44100. Effects
  cached as 8-bit up to 1.5 MB; speech and music streamed from the card by a task (`jl-stream`).
- Tasks: game `jl-game` core 0 priority 5, 128 KB stack in PSRAM; input `jl-input` core 1 priority 6;
  `jl-stream` core 1 priority 4; tpk present 8 and audio 10 on core 1; heartbeat 2.
- Pointer without a mouse: arrows move it, Enter and Backspace are the buttons, Fn + arrows scroll.
- Host test build: `tools/host` (no window, script of frames/clicks/keys, PPM pictures, heap count).
- NVS: never erase (the launcher's WiFi settings live there; tanmatsu-themehospital `main/main.c:186`).
- Volume starts at 80. It was 60 in build 1, and the human put it to 100 in the first seconds (log of 2026-12-23). tpk_audio itself starts at 100.

## Badge protocol
- `badge_claim` with `sd_folders: ["caesar3"]`, `appfs_install`, `badge_release`. Ask before each.

## Builds
| # | Commit | What changed | Result |
|---|---|---|---|
| 0 | (host) | Patches on the PC | Logo, intro videos, main menu, name box, briefing, first city draw right. Heap (64-bit host): 17.2 MB after game_init, 18.5 MB in the first city, +9 MB peak while logo.smk and intro.smk play (nodes are 24 bytes there, 12 on the badge). ASan and UBSan quiet. |
| 1 | e12058d (ELF 0efa5d542) | First badge build: debug 1,426,448 bytes (22 pages), release 1,256,880 (20 pages). With the fixes of a code review before the first boot (no first-boot breaker; 8 fixes) and the script runner (`/caesar3/autorun.txt`). | **Runs on its first boot**, unattended (tools/autorun/first-city.txt, 2026-12-23): game_init 9.5 s, logo, menu, name box, briefing, first city of a new career; 2 minutes in the city at 29.7 to 30.3 frames/s made and shown (run 3.2, draw 18.3, present 11.9 ms a frame); mixing 25 ms a second; PSRAM free 24.7 MB before game_init, 7.9 MB at the menu, 6.5 MB in the city, steady; internal 265 KB free; game stack 116 KB of 128 never used; clean exit to the launcher. A Telink USB mouse was found. Not seen or heard by anyone yet. AppFS: 6 pages left after the install. |
| 1r | e12058d | Release build of build 1 on the badge (20 pages; 8 left). | Played by the human: load, save, exit and the game work. |
| 2 | 37e7b60 | Volume default 80. Debug 1,426,448, release 1,256,880 bytes. | Built, not installed: the badge was held by homm2-fheroes2. |
| 0.1.0 | af9225a, tag v0.1.0 | Release: volume default 80. CI binary julius-tanmatsu.bin 1,256,880 bytes (run 51218257384), on the badge since 02:31 (crc32 0x71732420), started once by this session; the camera showed nothing (not aimed at the badge). | The human: "yes it's perfect". App repository pull request 345 open, checks pass. |
| 3 | 965806c (ELF 4cdeea8bb) | 0.1.1: port kit 8a93df8 (crash records carry the app's identity), release start error names no log. Debug 1,426,944 bytes (22 pages), release 1,257,072 (20 pages). | Debug on the badge, unattended first-city run: game_init 9.6 s, 30.0 frames/s (run 3.2, draw 18.1, present 12.0 ms), PSRAM 6.5 MB free in the city, clean exit. Same as build 1. |
| 0.1.1 | tag v0.1.1 | Release of build 3. CI binary julius-tanmatsu.bin 1,257,072 bytes (run 51291799045), on the badge (crc32 0xd217ee3c). Update pull request: https://github.com/Nicolai-Electronics/app-repository/pull/347 (branch update-julius-0.1.1 on the fork). | Played by the human, 2026-12-23: "perfect sound and visuals extremely playable". |

## Lessons for the skill
- After an app repository merge the store answers 404 for the new slug until the repository's Deploy
  workflow run ends, about 2 minutes: `gh run list -R Nicolai-Electronics/app-repository`, then check.
  Source: runs 51219877209 (Build) and 51220004509 (Deploy), 2026-12-23. Badge: no. Belongs: release.md.
- Run tools/reuse-check.sh after every new file, not only before the release: the first push failed CI on
  one new text file without licence information. Source: run 51211987920. Badge: no. Belongs: release.md.
- A script runner in the debug build with the host test's own words (wait, click, key, mem, quit), on a
  trigger file that is renamed first, made the first boot a measurement with nobody at the badge: 30
  frames/s and 6.5 MB free in the city were known 3 minutes after the install. Source:
  components/julius/port/jl_autorun.c (e12058d). Badge: yes. Belongs: playtest.md, "Unattended runs".
- A headless host build with the port's own patches (system stubs, a script of frames and clicks, PPM
  pictures, a malloc count) took about 15 minutes and proved a pixel-format change on 5 engine files before
  any badge was there. Source: tools/host/host.c, build.sh (417498e). Badge: no. Belongs: diagnostics.md,
  "Test on the host first".
- A Python script with exact-count text patches, run by `execute_process` at configure time, takes
  semicolons, brackets and many-line texts that CMake's `string(REPLACE)` lists cannot. Source:
  components/julius/patch_engine.py, CMakeLists.txt. Badge: no. Belongs: scaffold/patching.md.
- A big static struct with one start value (`} data = {.current_climate = -1};`, 668,700 bytes) is `.data`:
  internal RAM. Patch the start value out and set it in the init function. Source: julius core/image.c:141.
  Badge: no. Belongs: scaffold/toolchain.md, "Engine statics in PSRAM".
- An engine that converts 16-bit files to 32-bit pixels at load can keep them 16-bit behind an unchanged
  32-bit colour type: change the storage type only in the loader and the blitters. Julius: 52 MB to 17 MB.
  Source: port/jl_pixel.h. Badge: no. Belongs: storage-memory.md.
