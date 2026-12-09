# Fallout for Tanmatsu

Fallout (1997) on [Fallout Community Edition](https://github.com/alexbatalov/fallout1-ce),
for the [Tanmatsu](https://tanmatsu.cloud) badge (ESP32-P4).
With music, sound and the films, at 640x480 with black bars at the sides.

Status, played on a Tanmatsu:

- Fallout starts, with music, sound and the intro films (full height).
  A new character is made, and played on the map and in combat.
- High 40s to 59 frames a second in play. The films play at their own
  15 frames a second.
- A USB mouse works.
- Not done yet: Fallout 2 (the same engine binary is made to hold both
  games), the launcher apps, a release in the app repository.
- Not tested yet: long play.

This is a port, not a copy of the game: bring your own game data.

## Game data

This repository and the app do not include game data. The GOG release is
the tested edition. Copy the game folder to `/fallout` on the badge's SD
card: `master.dat`, `critter.dat`, `data/` and `fallout.cfg`. Leave out
`f1_res.ini`: the GOG one asks for 1024x768.

`master.dat` and `critter.dat` are about 500 MB together. Use a card
reader, or the "USB disk drive" app from the app repository: over
badgelink it takes hours.

Saved games and settings go to `/fallout` as well. The saved games have
the PC's format.

## Controls

Fallout is played with the mouse. Without one, the badge keys make a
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
USB mode:

```
cd badgelink/tools
./badgelink.sh appfs upload com.annejan.fallout-ce "Fallout engine" 1 ../../build/tanmatsu/application.bin
./badgelink.sh start com.annejan.fallout-ce
```

The debug build writes `/fallout/log.txt` and keeps a crash report.
NOTES.md has the design, the measurements and every build.

## Licence

See [LICENSE](LICENSE). Fallout CE is under the Sustainable Use License
(non-commercial use, free of charge). The port is MIT. Fallout is a
trademark of Bethesda Softworks, which has nothing to do with this port.
