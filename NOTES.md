# Fallout 1 and 2 for Tanmatsu: working notes

## The human's answers (2026-12-09)

- Port Fallout 1 and 2 next. Fallout Tactics: asked about; see below.
- Game data: GOG installers setup_fallout_2.1.0.18.exe and
  setup_fallout2_2.1.0.17.exe, extracted with innoextract to a folder
  outside the repository (fallout-data/fo1/app, fo2/app: MASTER.DAT 324 MB,
  CRITTER.DAT 150 MB and DATA for Fallout 1; master.dat 318 MB,
  critter.dat 160 MB, patch000.dat, data and sound for Fallout 2).
- Target: Tanmatsu only (no Konsool).
- Licence: the engines are under the Sustainable Use License, like
  DevilutionX.

## Decisions (human said yes, 2026-12-09)

- One repository, tanmatsu-fallout: fallout1-ce and fallout2-ce as
  unchanged pinned submodules. The human's idea (2026-12-09): share the
  code between the two games and use the launcher's scripting. So one
  engine app in AppFS (both engines and the port layer in one binary) and
  two "type": "script" entries, Fallout and Fallout 2, with that engine as
  "interpreter" and a small file as "executable". The launcher starts the
  engine with the file's path as the boot argument
  (appfsBootselGet(); tanmatsu skill conventions.md "Apps that run a
  file"); the file says which game, and the game's data folder. Only one
  binary takes AppFS room.
- Both engines in one binary: nearly all code is in namespace fallout;
  each engine is compiled with -Dfallout=fo1 or -Dfallout=fo2, and
  main=fallout1_main / fallout2_main. Outside the namespace: adecode (C,
  fo1 only), fpattern (same in both, linked once), fo2's delay.cc and
  sfall_kb_helpers.cc. If the binary is over 3200K: engines as plugin
  overlays on the card, as tanmatsu-scummvm does.
- Order: Fallout 1 first, at 640x480; Fallout 2 after, and it may try
  800x480 through its resolution setting.
- Port layer: a new SDL2 shim for the 61 SDL2 functions the engines call
  (nm of the native builds: sdl-all.txt in scout/), on the Diablo port's
  display path (display.c, PPA L8 conversion, panel_refresh.c flip), audio
  (audio_out.c), SD log, crash log and badge_hid. Files from the author's
  GPL ports are relicensed to MIT by the author, as in the Diablo port.
- Present: the engines draw into an 8-bit surface, blit it to an RGB888
  "texture surface", then SDL_UpdateTexture / SDL_RenderCopy /
  SDL_RenderPresent (plib/gnw/svga.cc). The shim makes the blit to the
  texture surface remember the 8-bit surface; SDL_RenderPresent converts
  it with the PPA through the palette and flips.
- Input: Fallout is played with the mouse. A USB mouse works as on a PC;
  without one, the badge keys move a pointer (as in tanmatsu-redalert).
- Fallout video blocks: the human saw blocks in the intro film during the
  PC measurement (native build). Look at it later.

## Scouting

- alexbatalov/fallout1-ce 0609bcf (2025-01-15), 127,766 lines of C++;
  alexbatalov/fallout2-ce e97087b (2025-02-16), 146,545 lines. Both SDL2
  (about 235 SDL names), software rendering, 640x480 8-bit. No updates in
  2026.
- Fallout Tactics: rerunreactor/fallout-tactics-ce (C++17, SDL2, started
  2026-10-27) plays the first mission, but has no character creation,
  barter, movies and more; 800x600 16-bit, and the original wanted 64 MB.
  Not now.
- Native builds (x86-64, RelWithDebInfo). fallout2-ce needs
  -DFALLOUT_VENDORED=OFF: its vendored SDL2 no longer builds with current
  CMake and PipeWire.
  - fallout1-ce: text 1,076,003, data 243,424, bss 1,766,024 bytes.
  - fallout2-ce: text 1,282,699, data 87,344, bss 2,067,808 bytes.
- Native runs under Xvfb with the GOG data, at the main menu (/proc smaps):
  - Fallout 1: [heap] 16.7 MB, anonymous 13.2 MB, peak RSS 92 MB, of
    which 58 MB are shared libraries.
  - Fallout 2: [heap] 18.4 MB, anonymous 13.0-15.0 MB, peak RSS 95 MB.
  - These include the desktop's GL and X allocations. The game's own art
    cache is set by art_cache_size=8 (MB) in fallout.cfg / fallout2.cfg.
  - Scripting the keys (Esc, N, T) with xdotool did not visibly reach a
    map: memory did not change. Screenshots of Xvfb were blank. In-game
    memory is still to be measured; SDL_VIDEODRIVER=dummy makes the game
    exit at start.
- Estimate for the badge: code 1.0-1.3 MB (app about 1.6-1.8 MB, under
  3200K), static RAM about 2 MB, heap roughly 15-20 MB of the 28 MB PSRAM.

## Lessons for the skill

- On the SD card, opening a big file is slow: with CONFIG_FATFS_USE_FASTSEEK,
  FatFS maps all clusters of the file at every fopen() (68 ms for a 300 MB
  master.dat, up to 1.3 s while other reads wait). Games that reopen an
  archive for every file they read from it (Fallout's dfile, others alike)
  lose most of their time there. Wrap fclose() and keep a few read handles
  of the archive; give one back (fseek to 0, clearerr) at the next fopen of
  the same path for reading. Close the idle ones at any write, delete or
  rename. Measure first: time fopen/open/stat/access and log the slow ones.
- A check for a file that is not there costs about 10 ms on FatFS (it reads
  the whole folder). Answer "not there" from a folder list read once, if a
  game probes many names (Fallout 2: patch000.dat to patch999.dat, 10 s).
- Do not take a C++ std::mutex (or make anything lazily) in a libc wrapper
  that can run before the game starts: build 21 went back to the launcher
  at once, with no log. Create the lock when the game starts, and pass every
  earlier call straight through.
  Source: a2c5c46. Badge: yes (builds 21-23). Belongs: storage-memory.md.
- ESP-IDF has no working folder: getcwd() and chdir() fail. Fallout 2 CE
  (xfile.cc xbaseOpen) adds its data folder to the search list only if
  chdir() into it works, so data/ was never searched or written, and saves
  failed ("Error saving game": SAVE.DAT went to a SAVEGAME folder in the top
  folder that is not there). Wrap both: getcwd() gives the game folder,
  chdir() succeeds for a folder and changes nothing. Look for chdir/getcwd
  in any engine. Source: e631e61. Badge: yes (build 27, saves work).
  Belongs: other-ports.md / storage-memory.md.
- Once data/ is searched, the engine looks there first for every file it
  then reads from master.dat: 1462 misses at 10 ms each in 3 minutes of
  play (the playtester felt loading slow). One folder list is not enough:
  keep a name list per folder under the game folder (hashes of lower-case
  names, sorted, in PSRAM, 24 folders) and answer misses for fopen/open
  (read), stat and access from it; clear all at any write. Source: f02202f.
  Badge: yes (file time 92 s in 3 min, now 10 s in 2 min). Belongs:
  storage-memory.md.
- bsp_storage_mount() mounts the SD card with max_files 10. Kept handles
  (archives, logs) use them up and a save's fopen("wb") fails with EMFILE.
  Mount with bsp_storage_mount_advanced(type, mount, 20, false) and, on
  EMFILE, close idle kept handles and retry. Source: e631e61 (main/main.c).
  Badge: suspected, not proven (the save failure had another cause).
  Belongs: storage-memory.md.
- Code copied from a sibling port keeps its release macro: crashlog.c/.h
  tested DVX_RELEASE (Diablo) while Fallout defines FO_RELEASE, so the
  release build kept the crash record and the 30 s stall detector. After
  copying, grep for the other port's macro prefixes; check the release ELF
  with nm for symbols that should be gone. Found by the ScummVM session.
  Source: 706470d. Badge: no (never triggered). Belongs: other-ports.md.
- The app repository validator allows no commas in "description" (pattern
  ^[A-Za-z0-9_\\- .!@#$%^&*()\\/\\\\]+$). Run .validator/validate.js before
  the pull request. Source: 1cc2116. Badge: no. Belongs: releasing.md.
- Script apps (type script, interpreter = the engine slug) get a boot
  argument under /int/apps/<slug>/<file>, and /int is not mounted in the
  engine: stat() fails. Pick the game from the file name. Source:
  fo_tanmatsu_select() in components/fallout_port/port/fo_tanmatsu.cpp
  (f35e000). Badge: yes. Belongs: releasing.md / other-ports.md.
- Never call heap_caps_get_largest_free_block() (or heap_caps_get_info,
  heap_caps_print_heap_info, heap_caps_check_integrity) periodically. It walks
  every block under the heap spinlock with interrupts off. With an engine
  that makes many small allocations (Fallout) that took 15-27 ms; a malloc()
  on the other core then spun with interrupts off too. On P4 chips below
  revision 3 the DPI driver restarts the panel DMA from an interrupt for
  every refresh, so the panel showed its fallback colour: light-blue
  full-screen blinks (Renze: "what the MIPI hardware sends when it cannot
  read RAM in time"). The bridge underrun bit never set. Found with
  CONFIG_ESP_INT_WDT_TIMEOUT_MS=20 (ticks are 10 ms): the panic MEPC was in
  spinlock_acquire under multi_heap_malloc_impl. Before that: a 1 kHz
  gptimer per core showed the interrupts were off, not the DMA slow.


- fallout1-ce's film decoder (movie_lib.cc, getOffset() returning uint8_t)
  shows blocky films on every platform at 0609bcf; upstream PR #195 (int
  return) fixes it. Apply it as a configure-time patched copy. Source:
  components/fallout1/CMakeLists.txt. Badge: not yet (PC: yes, the human
  watched). Belongs: other-ports.md / symptoms.md.
- On a Wayland desktop SDL2 opens its window on the real screen even with
  DISPLAY pointing at Xvfb: set SDL_VIDEODRIVER=x11 to keep it in Xvfb
  (and to get screenshots). xwd is not installed on openSUSE by default;
  `import -window root` works. Source: this session. Badge: no. Belongs:
  diagnostics.md.

- Fallout 1 CE and Fallout 2 CE fit the badge on paper: about 1.1-1.3 MB
  of x86-64 code, 2 MB of .bss, and about 30 MB of heap and anonymous
  memory at the menu on a desktop (with the GL stack). Source: this file.
  Badge: no. Belongs: choosing.md.
- To measure a game's own memory under Xvfb, SDL's OpenGL renderer makes
  `import -window root` screenshots black, and the desktop GL stack adds
  to [heap] and anonymous memory; SDL_VIDEODRIVER=dummy is not always
  accepted by the game. Source: this file. Badge: no. Belongs:
  choosing.md ("Build natively first").

## Builds

| Build | What changed |
|---|---|
| 1 | Fallout 1 in the shared engine binary: SDL2 shim (61 functions), PPA L8 present on SDL_RenderPresent, refresh-signal flip, scancode input with a key-driven pointer, SDL2 audio device and AudioStream, file wrappers to /sd/fallout. 1,575,632 bytes. WALKMASK_MASK_DATA (199,500 bytes, read-only, not const) placed in flash by a linker fragment: internal RAM 287 KB free. Review fixes: SDL_PIXELFORMAT_RGB888 is 24 bits in 4 bytes, so the 8-to-RGB blit was refused and nothing was ever shown (sizes now from the format); clicks latched until the game reads the buttons; SDL timer callbacks on a task of their own (priority 4, core 1, 8 KB) instead of the esp_timer task; 64-bit interpolation in the audio fill. Data copied to /sd/fallout and /sd/fallout2 through the card reader, verified. Played (2026-12-09): menus work, killed a rat; 45-59 fps in play at 640x480 (conversion 5.6-6 ms, 6-10 ms waiting for the panel), films at their own 15 fps. Films blocky and smaller than the panel; short light-blue full-screen flashes while loading; no crash, both runs ended with exit(0). |
| 2 | Films: upstream's getOffset() returns uint8_t, so negative motion offsets wrap (blocky films, upstream issues #194/#136/#241, open PRs #188/#195): a configure-time patched copy of movie_lib.cc with #195's int return. The same change in a native PC build: the human watched the intro, no blocks. Not yet on the badge. |

Card layout: /sd/fallout gets master.dat, critter.dat, data/ and fallout.cfg
from the GOG install. Not f1_res.ini: GOG's says 1024x768, more than the
panel; without it the game runs at 640x480.
| 3 | Debug logging for the light-blue blinks: frames all one colour (nine-pixel grid) and skipped presents. Build 2 played: films clean, but light-blue blinks remain sometimes while loading. |
| 4 | Films shown alone, scaled by the PPA to the largest size that fits the panel (a blit from another 8-bit surface into the game screen is a film frame: int/movie.cc:317). Build 3 log: no light-blue frame from the game (one near-black uniform frame in a fade), no skipped presents. |
| 5 | No present when nothing was drawn and the palette is unchanged (the game presents in every loop): less PPA and PSRAM traffic. Cause of the light-blue blinks found in ESP-IDF: esp_lcd_panel_dpi.c:123-127, a DSI bridge underrun ("can't fetch data from external memory fast enough"), logged on the P4 console only. To be confirmed with p4console.py while playing. |

Build 5 played (2026-12-09): films full screen and smooth (Fallout's films are 432x320, shown 1.5x as 648x480). Light-blue blinks remain: while loading, when starting a new game, once or twice in play. A 5-minute P4 console capture (p4console.py, 441 lines) during those blinks has no "underrun" line, so the bridge-underrun theory is not confirmed. Asked the human: do the side bars turn blue too, and did Diablo ever blink.
| 6 | Presents capped at about 35 a second (PRESENT_MIN_US 28 ms), as a test for the light-blue blinks. The human: the blinks cover the whole panel, black side bars included, so they are panel-level (DSI bridge underrun, esp_lcd_panel_dpi.c:123-127: "the LCD display may already becomes blue"); never seen in Diablo (30-40 fps there, Fallout presents up to 59). |

The light-blue blinks, confirmed by Renze (badge.team), via the human: "Dat is wat de mipi hardware in de P4 stuurt als ie niet op tijd uit ram kan lezen" (what the P4's MIPI hardware sends when it cannot read from RAM in time). So a DSI bridge underrun: PSRAM bandwidth. Capping presents at 35/s (build 6) did not help, so the extra load is elsewhere (loading, new game, map changes: card I/O and the engine). | 7 | Frame cap removed again (the mouse felt jittery). A task on core 1 polls MIPI_DSI_BRIDGE.int_raw.underrun_int_raw every tick, counts, clears and logs each underrun with its time. |
| 7b | Also: DW-GDMA (the panel's DMA) read priority 15 on the AXI interconnect (axi_icm_ll_set_dw_gdma_qos_arbiter_prio, both master ports; every master is 0 after reset). |
| 8 | Build 7 log: 0 underruns counted although the human saw blinks (the driver's interrupt clears the bit first). Now the driver's underrun interrupt is off and the poller owns the bit; every game write to the card (fopen for writing, open, unlink, remove, rename, mkdir) is logged with its time. |
| 9 | Build 8 log: 0 underruns with the driver's interrupt off, and only 5 card writes (AUTOMAP.DB, fallout.cfg): not a bridge underrun in the usual sense, not card writes. New suspect: below rev 3 the panel DMA is restarted by an interrupt each refresh; a late interrupt leaves the bridge empty. Each refresh is now timed in the interrupt; every 2 s the log has the count, the longest gap and the number over 25 ms. |
| 10 | Build 9 log: panel refresh every 16.7 ms, but late refreshes of 25-40 ms at the menu, around a new game and in play: the restart interrupt (below rev 3 the DPI DMA is restarted from an interrupt each refresh) held off 10-23 ms. ESP-IDF's esp_cache_msync writes back in a critical section with interrupts off (esp_mm Kconfig help). Now CONFIG_ESP_MM_CACHE_MSYNC_C2M_CHUNKED_OPS=y, 32 KB chunks. |
| 11 | Build 10 log: chunked writeback changed nothing (14 of 60 two-second windows with a late refresh, 25-35 ms, from the menu onwards). The human asked why Red Alert and Diablo never blink: Diablo has the same display.c, panel_refresh.c and sdkconfig. Now every esp_cache_msync is timed per core (longest, count over 5 ms), and the core of the refresh interrupt is logged. |
| 12 | Build 11 log: esp_cache_msync is not it (longest 2.9 ms, none over 5 ms). Late refreshes at the menu and at game start only, as the human saw; the refresh interrupt runs on core 0 with the game. Now bsp_device_initialize() runs in a task on core 1, so the panel interrupt is allocated on core 1. |
| 13 | Build 12 (panel interrupt on core 1): the human saw blinks every few seconds; 56 of 59 windows had a late refresh, from about 9 s (the menu) on. stdout.txt empty; SD driver critical sections short; DSI ISR cache-safe. Now a 1 kHz gptimer interrupt on each core: late with the refresh means interrupts off, on time means slow DMA (bandwidth). |
| 14 | Build 13 log: the probe timers are late too (15-27 ms), so interrupts are off: on both cores at once until about 21 s, then on core 1 only, about once per 2 s. Now CONFIG_ESP_INT_WDT_TIMEOUT_MS=20 (debug, revert): a block of about 15 ms or more panics, and the crash log keeps MEPC and RA. ELF kept as scratchpad fo14.elf. |
| 14 result | Crashed as meant: "Interrupt wdt timeout on CPU0" in fo-game, MEPC in spinlock_acquire (xPortEnterCriticalTimeout) under multi_heap_malloc_impl, from fo1::my_malloc in assoc_load. The game spun on the heap lock with interrupts off. The holder: heartbeat_task (debug build only) called heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) every 2 s, which walks every heap block under the lock; Fallout has many small blocks, so 15-27 ms. Diablo has the same heartbeat but few, large blocks. |
| 15 | Heartbeat logs free sizes only. All experiments reverted: panel_refresh.c back to Diablo's copy (no AXI priority, no underrun poller, no probes, no msync wrap), BSP init on core 0 again, no chunked msync, interrupt watchdog 300 ms, no card-write log. |
| 15 result | The human: "No blinks and smooth gaming". Light-blue blinks fixed. |
| 16 | Fallout 2: components/fallout2 (fallout2-ce e97087b, -Dfallout=fo2 -Dmain=fallout2_main, zlib 1.3.1 submodule with the gz* files). Only SDL_LogMessageV was missing from the shim. Debug binary 2.6 MB; internal RAM 197 KB free (FO2 adds 71 KB .data). Fallout 2 reads tanmatsu_res.ini (written once, 800x480) in place of f2_res.ini. Launcher apps com.annejan.fallout and com.annejan.fallout2 (apps/, type script, interpreter com.annejan.fallout-ce, game files fallout.game and fallout2.game); original icons by tools/mkicon.py; make install-apps. |
| 17 | Build 16: all three icons started Fallout 1. The launcher passes /int/apps/<slug>/<file>.game; the engine does not mount /int, so stat() failed and it fell back to the first game on the card. Now the file name decides when the file cannot be read, and the boot argument is logged. |
| 18 | Build 17: Fallout 2 runs (the human: full width, in game quite playable, films smooth but not full screen, new game a bit slow). Films: Direct mode, 640x480 at (80,0): already full height. Startup: 25 s before the first picture: gameDbInit() looks for patch000.dat..patch999.dat with compat_access(), and compat_resolve_path() reads the whole folder for each (about 20 ms). Now compat_resolve_path() does nothing in both engines (patched copies; FatFS ignores case). Internal RAM fell to 21 KB free: CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL 512 -> 128, as Shadow Warrior. |
| 19 | Build 18: the human: faster, plays faster; intro films have bars on top and bottom (the film is smaller than 640x480). Fallout 2 draws films straight into the screen (_scr_blit, direct mode), so the Fallout 1 film detection (a blit from a surface of its own) never fired. A patched copy of movie.cc calls sdl2_video_film_rect(dst_x, dst_y, dst_width, dst_height) with each frame; the display then shows only that part, scaled to the panel height. (CMake splits patch texts at semicolons: the call is joined with a comma, the declaration comes with -include sdl2_tanmatsu.h.) |
| 19 result | The human: "Videos looks perfect (tiny black bars above and below)". The intro is 640x320, shown at 800x400. Startup now 15 s to the first picture (was 28 s); internal RAM still dips to about 21 KB free. |
| 20 | Measuring: file calls of 5 ms or more, and internal allocations (CONFIG_HEAP_USE_HOOKS, debug, revert). Result: access() of a name that is not there takes about 10 ms itself (FatFS reads the folder), so patch000..999.dat still cost 10 s. Internal RAM: about 9000 game blocks of up to 128 bytes, steady at about 21 KB free over 5 minutes (no leak); larger internal blocks are task stacks (caps 0x804). |
| 21 | access() and stat() answer "not there" for names in the game's top folder from a list read once (cleared by any write, delete, rename or mkdir). |
| 21-22 | Build 21 (folder list behind a std::mutex, also cleared by main.c's mkdir and log rotation before the game started): both games went back to the launcher at once, no log, no crash record. Build 22 (cache off): Fallout 1 fine. |
| 23 | The folder list starts with the game (fo_tanmatsu_start), behind a FreeRTOS recursive mutex; before that every call goes to the card. Logs the number of names when it reads the folder. |
| 23 | Result: starts as before, the patch*.dat checks are gone (1 of 1000 left), but the time goes to opening master.dat: 68 ms at every open (FatFS fast seek maps all clusters), up to 1.3 s; 4663 opens took 264 s in 5 minutes of play. |
| 24 | fclose() keeps up to 4 read handles of .dat archives; the next fopen("rb") of the same archive gets one back at offset 0. Any write, delete or rename closes the idle ones. |
| 24 | Result: "a million times better". Fallout 2 first picture at 7 s (was 15 s); file calls 6.6 s in 80 s of play (was 264 s in 5 minutes); 34-38 fps; Fallout 1 fine. |
| 25 | Release build. Fallout 2 save: "Unable to save game"; stdout: "Unable to open ARTEMPLE.SAV to write!". Probably out of files: the BSP mounts the card with 10, and build 24 keeps up to 4 archive handles. |
| 26 | Card mounted with 20 open files; an fopen that fails with EMFILE closes the idle archive handles and tries again. Debug: failed fopen logged with errno. |
| 26 | Result: same error. The log: SAVE.DAT "wb" goes to /sd/fallout2/SAVEGAME/SLOT01/ (ENOENT), while the slot folder was made in data/SAVEGAME. xbaseOpen() adds the data folder only if getcwd() and chdir() work; ESP-IDF has neither, so data/ was never searched or written. Older than build 24. |
| 27 | getcwd() gives the game folder, chdir() succeeds for a folder and changes nothing (wrapped). |
| 27 | Result: saving and loading work, also from the main menu. |
| 27 | Playtester: loading felt a bit slower. Log: with data/ now searched first, 1462 lookups of files that are not there (10 ms each); file calls 92 s in 3 minutes. |
| 28 | Folder lists (hashes of the lower-case names, in PSRAM, up to 24 folders) for every folder under the game folder replace the top-folder list: fopen/open for reading, stat and access answer "not there" from them. |
| 28 | Result: all worked (save, map change, load, Fallout 1). Fallout 2 file calls 10 s in 2 minutes of play (was 92 s in 3 minutes). |
| 0.1.1 | crashlog.c/.h tested DVX_RELEASE (from the Diablo port), so the release build kept the crash record and the 30 s stall detector. They now test FO_RELEASE. Found by the ScummVM session. |
