# Caesar III for Tanmatsu

[Julius](https://github.com/bvschaik/julius), the open-source
re-implementation of Caesar III (Impressions Games, 1998), on the
[Tanmatsu](https://tanmatsu.cloud) badge (ESP32-P4).

**Status: it plays on the badge** (2026-12-23, debug and release build): a
new career to the first city at 30 frames a second, with a USB mouse;
saving, loading and Exit from the game's menu. This file says "not tested"
where that is so. Not tested yet: the keys in place of a mouse, the videos,
a large city.

Release 0.1.0 is in the Tanmatsu app repository
([pull request 345](https://github.com/Nicolai-Electronics/app-repository/pull/345),
merged 2026-12-23). Release 0.1.1 is offered there:
[pull request 347](https://github.com/Nicolai-Electronics/app-repository/pull/347).

You need your own copy of Caesar III. Neither this repository nor the app
contains game data.

## What you need

- A Tanmatsu with a microSD card.
- Caesar III, installed or extracted. The GOG version (1.0.1.0) is the one
  this port was made with; `innoextract` unpacks its installer on Linux.
  The Steam version has the same files (not tested).
- A USB mouse is the easy way to play. The badge's keys also work (below).

## Game data on the SD card

Copy the game's folder to `/caesar3` on the card, about 520 MB:

- the files next to `c3.exe`: `c3.eng`, `c3_mm.eng`, `c3_model.txt`,
  `c3.emp`, `c32.emp`, `mission1.pak`, every `.sg2`, `.555` and `.map`;
- the folders `wavs`, `smk` and `555`.

The `.exe`, `.dll` and `.pdf` files are not needed. Without `smk` the game
plays without its videos (206 MB less). Saved games, the settings
(`julius.ini`, `c3.inf`) and the log (`julius-log.txt`, debug builds) are
written into the same folder.

Use a card reader. Over the badge's USB link 520 MB takes about two hours.

## Keys

| Key | Does |
|---|---|
| USB mouse | pointer, left and right button, wheel |
| Arrows | move the pointer (faster while held) |
| Enter, Backspace | left and right mouse button; in a text box or the file window: themselves |
| Fn + arrows | scroll the map |
| Fn + Enter, Fn + Backspace | the other of the two: the real key, or in a text box the mouse button |
| Fn + `,` and Fn + `.` | turn the map (Home, End) |
| `[` and `]`, or Fn + `-` and Fn + `=` | game speed |
| P | pause |
| Space | switch the overlay on and off |
| 1 to 0, `-`, `=` | advisors |
| Ctrl + S, Ctrl + O | save, load |
| Esc | back, or the same as a right click |
| Volume keys | speaker volume |
| Fn + Esc, or the power button | back to the launcher; the settings are saved, the city is not |

Save your city from the File menu before you leave.

## What is different from Julius on a PC

- The picture is 800x480, the whole panel. Caesar III's windows are made
  for 640x480 and sit in the middle.
- Pictures are kept as 16-bit pixels, as they are in the game's files.
  Julius keeps them as 32-bit and needs about 52 MB for them; the badge has
  about 28 MB.
- Sound: the game's own 22 kHz files, mixed by the port. No MP3 music (the
  game then plays its WAV music).
- No screenshots, no display options, no map editor (the GOG and Steam
  versions do not have its files).
- Chinese, Japanese and Korean versions are not supported: their fonts need
  more memory than there is.

## Building

ESP-IDF v6.0.2. The path to it goes in a file `.IDF_PATH`, or it is in
`./esp-idf`.

```
git submodule update --init
make build DEVICE=tanmatsu              # debug: log on the SD card
make build DEVICE=tanmatsu RELEASE=1    # release
make badgelink                          # once
make install DEVICE=tanmatsu            # over the launcher's USB mode
```

Never flash a Tanmatsu over a serial port: the app goes on over badgelink.

Julius itself is an unchanged git submodule. `components/julius/patch_engine.py`
writes changed copies of five of its files at configure time (16-bit
pixels, smaller buffers), and stops when upstream changed a line that it
needs. `components/julius/port/` replaces Julius' SDL layer.

### Test build for the PC

```
tools/host/build.sh                     # makes build/host/jl_host
build/host/jl_host <game folder> <output folder> <script>
```

Julius with the same changes, no window and no sound: it runs a script of
frames, clicks and keys, writes pictures of the canvas and prints the
memory in use.

## Licence

The app as a whole is under the GNU Affero General Public License,
version 3, as Julius is. `LICENSE` has the overview, `LICENSES/` the texts.

Caesar III is a trademark of its owners. This project is not affiliated
with or endorsed by them, or by the Julius project.
