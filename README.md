# C64 Recompiler

Turns **Commodore 64** games into standalone programs:

- **Windows**: one `.exe` per game. No emulator to set up, no ROM files to find.
- **Nintendo Switch** (homebrew): one `.nro` per game, built with devkitPro.

Drop a disk (`.d64`), tape (`.t64`) or program (`.prg`) onto the tool and press
**Build**. The tool runs the game, watches which 6510 code it executes, and
translates that code into C, which is then compiled to native code. Anything the
trace didn't see still runs through a built-in 6510 interpreter, so the game is
never missing code.

<p align="center"><img src="docs/builder.png" alt="The C64 Recompiler builder window" width="600"></p>

The sister project for the Amstrad CPC 464 is
[cpc-recompiler](https://github.com/Piggl3s/cpc-recompiler).

## Download

Get `C64Recompiler.exe` from the [Releases](../../releases) page. It is a single
file; nothing to install.

To build recompiled games you also need **LLVM** (clang + lld-link), which is free:

```
winget install LLVM.LLVM
```

Without LLVM the tool still works, but makes interpreter-only `.exe` files
(slower, but they run anywhere).

For Switch builds, install [devkitPro](https://github.com/devkitPro/installer/releases)
with *Switch Development* ticked, then in the devkitPro MSYS2 window run:

```
pacman -S switch-dev switch-sdl2
```

## ROMs

A C64 needs its KERNAL, BASIC and character ROMs. You have two choices:

- **Open ROMs** (built in): free replacements written by the
  [MEGA65 project](https://github.com/MEGA65/open-roms). Many games work with
  them, but not all.
- **Original ROMs** (best compatibility): Commodore's own. They are still under
  copyright, so they are **not included**. The tool finds them in a VICE install
  (`C:\*VICE*\C64`), or you can point it at your own copies with
  **Original ROMs...**. The 1541 drive ROM, needed for games with their own
  fast loaders, is picked up from VICE's `DRIVES` folder.

A game carries the ROMs it was built with. Games built with the original ROMs are
for your own use only: don't share them.

## Using it

1. Run `C64Recompiler.exe` and drop a game onto it (or click **Open...**).
   Multi-disk games: drop all the disks, or just disk 1 if the others sit next
   to it with matching names (`... (Disk 1 of 2) ...`, `(Side A)`).
2. Check the title and the start command. It is filled in from the disk or tape
   directory, e.g. `~~LOAD"*",8,1\nRUN\n` (`~` waits a second, `\n` is RETURN).
3. Pick **Build for** (*Windows .exe* or *Nintendo Switch .nro*), the joystick
   port, the controller buttons (hover the **?** to see them all) and an icon.
4. Press **Build**. The game appears next to the disk/tape image.

**Test run** plays the game straight away in the interpreter, which is handy for
checking the start command and buttons before building.

## Screenshots

Recompiled games running as Windows programs:

| Monty on the Run (title) | Monty on the Run |
|---|---|
| ![Monty on the Run title screen](docs/monty_title.png) | ![Monty on the Run, first room](docs/monty_game.png) |

| Road Warrior (.t64 tape) | Rambo: First Blood Part II |
|---|---|
| ![Road Warrior car selection](docs/roadwarrior.png) | ![Rambo loading picture](docs/rambo.png) |

| RoboCop 2 (own fast loader, real 1541) | RoboCop 3 (own fast loader, real 1541) |
|---|---|
| ![RoboCop 2, level 1](docs/robocop2.png) | ![RoboCop 3, level 1](docs/robocop3.png) |

## Features

- PAL C64: 6510 CPU with exact timings, illegal opcodes and decimal mode
  (passes Klaus Dormann's 6502 functional test)
- VIC-II: bad lines, sprites with collisions, raster interrupts, border
  tricks, mid-line register changes
- SID: cycle-based oscillators and envelopes in the style of reSID, with a
  6581-style filter
- Two CIAs with timers, TOD clock, keyboard and joysticks
- Disks (`.d64`, including multi-disk games with swapping), tapes (`.t64`)
  and programs (`.prg`); files load instantly through the KERNAL
- A virtual disk drive at the KERNAL level: LOAD, SAVE and OPEN/CLOSE files
  all work, and files a game saves (high scores) are kept in `<game>.sav`
- A real 1541 for games with their own fast loaders: the drive's 6502 running
  its DOS ROM, two VIAs, GCR disk tracks and the serial bus, in lockstep with
  the C64, with automatic fast-forward while the drive motor runs
- Screen sizes: full picture, zoom (border cropped) or stretch
- Controllers: Xbox-style pads on Windows, Joy-Cons / Pro Controller on Switch,
  with every button mappable to any C64 key or an action such as *swap joystick
  port*, *RESTORE*, *next disk*, *fast forward* or *screen size*
- Custom icons for both platforms (made the right sizes automatically)

## Controls (defaults)

| Windows keyboard | |
|---|---|
| PC keys | C64 keys (Esc = RUN/STOP, Tab = CTRL, left Ctrl = C=, Page Up = RESTORE) |
| F5 | arrows + Right Ctrl act as joystick |
| F10 | swap joystick port 1 / 2 |
| F6 | next disk |
| F7 | screen size |
| F8 / F9 (hold) | pause / fast forward |
| F11 / Alt+Enter | full screen |
| F12 | reset |

| Pad | Windows (Xbox names) | Switch |
|---|---|---|
| Joystick | d-pad / left stick | d-pad / left stick |
| Fire | A | A |
| SPACE / RETURN | B / X | B / X |
| RUN/STOP | START | PLUS |
| Screen size | BACK + RB | MINUS + R |
| Quit | BACK + START | MINUS + PLUS |
| Next disk | BACK | MINUS |

See [README.txt](README.txt) for the full list of button names.

## How it works

1. **Trace.** The builder boots a C64, types the start command, and plays the
   game at random for a few minutes, recording every piece of 6510 code that
   runs and which memory (RAM, BASIC or KERNAL) it came from.
2. **Recompile.** Each traced block becomes a C function, with an entry point at
   every instruction, interrupt and timing checks, and the exact cycle counts of
   the original. Blocks are matched by their instructions, and operands the game
   rewrites while it runs (very common on the C64) are read from memory instead
   of being fixed in the code.
3. **Guard.** At run time a recompiled block is only used if the bytes in memory
   still match what it was compiled from; anything else falls back to the
   interpreter.
4. **Build.** The C is compiled with clang (Windows) or devkitA64 (Switch) and
   linked with the emulated hardware, the ROMs and the game's disk/tape images.

The recompiled and interpreted runs are checked to stay identical (RAM and
registers compared every 50 frames) across the test games.

## Limitations

- PAL only.
- `.d64` only: copy-protected originals that need `.g64` images won't load.
- Fast loaders need the 1541 ROM (VICE's `DRIVES` folder) and the original ROMs;
  with the Open ROMs such games show *NEEDS A 1541 DRIVE*.
- Raw `.tap` tapes and cartridges (`.crt`) aren't supported yet.

## Building from source

The tool is built on Linux (or WSL) with clang, lld-link and Python 3:

```
sh build_tool.sh
```

This generates the 6510 core and embedded files, then links `C64Recompiler.exe`.
It uses its own small C runtime and Windows headers, so no Windows SDK is needed.

Layout:

| Path | |
|---|---|
| `gen/gen_6502.py` | generates the 6510 interpreter, the 1541's 6502 and per-instruction C templates |
| `src/c64.c`, `vic.c`, `sid.c`, `cia.c` | the C64 hardware |
| `src/d64.c` | disks, tapes, programs, the KERNAL load/save traps and the virtual drive |
| `src/drive1541.c` | the real 1541: VIAs, GCR disk, serial bus (its 6502 is `d6502_interp.c`) |
| `src/recomp.c`, `blocks_rt.c` | the recompiler and the block runtime |
| `src/build_core.c` | tracing and game detection |
| `src/win_builder.c` | the builder window |
| `src/win_runner.c`, `sdl_main.c` | the Windows and SDL (Switch/desktop) game runners |
| `src/padmap.c`, `screen.c`, `imgutil.c` | button mapping, screen modes, icons |
| `roms/` | the MEGA65 Open ROMs (see [NOTICE](NOTICE)) |
| `test/` | headless test tools (`run`, `switchsim`, `cputest`, SDL stub) |

## Licence

The C64 Recompiler source is released under the [MIT licence](LICENSE),
© 2026 Piggl3s.

It includes the MEGA65 Open ROMs, © Paul Gardner-Stephen and Roman Standzikowski,
which are licensed under the **LGPL-3.0** and are **not** covered by the MIT
licence. See [NOTICE](NOTICE).

The original Commodore ROMs are not included. Games are not included either:
only use games you own or that are freely distributable.
