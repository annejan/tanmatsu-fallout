# Fallout and Fallout 2 for Tanmatsu

Fallout (1997) and Fallout 2 (1998) on Fallout Community Edition
([fallout1-ce](https://github.com/alexbatalov/fallout1-ce),
[fallout2-ce](https://github.com/alexbatalov/fallout2-ce)), for the
[Tanmatsu](https://tanmatsu.cloud) badge (ESP32-P4). With music, sound and
the films. Fallout plays at 640x480 with black bars at the sides; Fallout 2
uses the whole 800x480 panel.

One engine binary holds both games. The launcher shows two apps, "Fallout"
and "Fallout 2", which start it with their game.

Status, played on a Tanmatsu:

- Fallout: a new character is made, and played on the map and in combat.
  High 40s to 59 frames a second in play.
- Fallout 2: a new character is made and played. About 30 to 39 frames a
  second in play at 800x480.
- The films play at their own 15 frames a second, scaled to the panel's
  height.
- A USB mouse works.
- Not tested yet: long play, saving and loading in Fallout 2.

This is a port, not a copy of the games: bring your own game data.

## Game data

This repository and the apps do not include game data. The GOG releases
are the tested editions. Copy the game folders to the badge's SD card:

- Fallout to `/fallout`: `master.dat`, `critter.dat`, `data/` and
  `fallout.cfg`. Leave out `f1_res.ini`: the GOG one asks for 1024x768.
- Fallout 2 to `/fallout2`: `master.dat`, `critter.dat`, `patch000.dat`,
  `data/` and `fallout2.cfg`. Fallout 2 takes its screen size from
  `/fallout2/tanmatsu_res.ini` (800x480), which it writes on its first
  start; any `f2_res.ini` is not used.

The `.dat` files are about 500 MB for each game. Use a card reader, or the
"USB disk drive" app from the app repository: over badgelink it takes
hours.

Saved games and settings go to the game's folder as well. The saved games
have the PC's format.

## Controls

The games are played with the mouse. Without one, the badge keys make a
pointer.

| Key | Action |
|---|---|
| Arrows | Move the pointer (faster while held) |
| Left space | Left mouse button |
| Right space | Right mouse button (changes the cursor mode) |
| Middle space | Space (ends a turn in combat) |
| Fn + arrows | Arrow keys (scroll the map) |
| Fn + F1 to F6 | F7 to F12 |
| Fn + F | Frame rate on screen |
| Volume keys | Speaker volume |
| Power button | Back to the launcher |

The other keys are the PC keys. A USB mouse in the USB-A port works as on
a PC.

## Build

ESP-IDF v6.0.2 and the submodules:

```
git clone --recursive https://github.com/annejan/tanmatsu-fallout
cd tanmatsu-fallout
make build DEVICE=tanmatsu              # debug build, with a log on the card
make build DEVICE=tanmatsu RELEASE=1    # the release build
```

Install over badgelink (`make badgelink` gets it), with the launcher in
USB mode. This uploads the engine, its metadata and the two launcher apps
(`apps/`):

```
make install DEVICE=tanmatsu
```

The debug build writes `log.txt` in the game's folder and keeps a crash
report. NOTES.md has the design, the measurements and every build.

## Licence

See [LICENSE](LICENSE). Fallout CE and Fallout 2 CE are under the
Sustainable Use License (non-commercial use, free of charge). The port is
MIT. Fallout is a trademark of Bethesda Softworks, which has nothing to do
with this port. The icons are original art (`tools/mkicon.py`).
