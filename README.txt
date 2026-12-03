C64 RECOMPILER
==============

Turns Commodore 64 games (.d64 disk images, .t64 tape images, .prg
programs) into standalone Windows programs (.exe) or Nintendo Switch
homebrew (.nro). One file per game: no emulator to set up, no installer.
MIT licence, (c) 2026 Piggl3s (see LICENSE). The built-in Open ROMs are
LGPL-3.0 (see NOTICE and roms/OPEN-ROMS-LICENSE.txt).

QUICK START
-----------
1. (Recommended) Install the free LLVM toolchain once, so games can be
   recompiled to native code:
       winget install LLVM.LLVM
   Without it the tool still makes working games, run by the built-in
   interpreter instead.
2. Run C64Recompiler.exe and drop a .d64, .t64 or .prg onto the window.
   Multi-disk games: drop disk 1 (the others are found when they are named
   "... (Disk 1 of 2) ...", "(Side A)" etc.) or drop all the disks.
3. Check the title and the start command, which is filled in from the disk
   (e.g.  ~~LOAD"MONTY ON T.RUN+",8\nRUN\n ). ~ waits a second, \n is RETURN.
4. Pick what to build in "Build for" (Windows .exe or Nintendo Switch .nro),
   the joystick port, the controller buttons (hover over the ? to see them
   all) and an icon if you like, then press Build. The game appears next to
   the disk image.
"Test run" plays the game at once (interpreted) so you can check the start
command and buttons first.

ROMS
----
A C64 needs its KERNAL, BASIC and character ROMs. Two choices:
  Open ROMs      Free replacements written by the MEGA65 project, built in.
                 Many games work, but not all.
  Original ROMs  Commodore's own, for the best compatibility. They are not
                 included (they are still under copyright); the tool finds
                 them in a VICE install (C:\*VICE*\C64), or click
                 "Original ROMs..." and pick the KERNAL file (BASIC and
                 CHARGEN must be in the same folder). The choice is
                 remembered in C64Recompiler.ini. The 1541 drive ROM is
                 picked up from the same folder or VICE's DRIVES folder.
A game is built with the ROMs chosen when you press Build, and carries them
inside it. Games built with original ROMs are for your own use: don't share
them.

HOW IT WORKS
------------
The tool boots a C64, types the start command, and plays the game at random
for a few minutes (3 sessions), recording every piece of 6502 code that runs.
That code is written out as C, compiled with clang, and linked with the C64
hardware emulation (VIC-II graphics, SID sound, CIAs, 6510 CPU) into one
.exe. Before recompiled code runs, its bytes are checked against memory;
operands the game rewrites while it runs (common on the C64) are read from
memory instead of being fixed in the code. Anything the trace never saw runs
on the built-in 6510 interpreter, so nothing is missing.

The disk drive is answered at the KERNAL level, at full speed: LOAD, SAVE,
and files opened with OPEN (high-score tables, saved positions) all work
with no waiting for the 1541. Files a game saves go into <game>.sav next to
the game (the disk image itself is never changed), so high scores are still
there next time.

Many games bring their own fast loader: they send a small program to the
disk drive and run it there. For those the tool has a real 1541 too: the
drive's own 6502 running Commodore's DOS ROM, its two VIA chips, the disk
surface (GCR tracks built from the .d64) and the serial bus wires, in
lockstep with the C64. It takes over the moment a game sends code to the
drive, and the game runs five times faster while the drive's motor is on,
so loading doesn't drag. This needs the 1541 ROM, which the tool finds in
VICE's DRIVES folder (next to its C64 folder), and is used with the original
ROMs only: with the Open ROMs such a game shows "NEEDS A 1541 DRIVE".

CONTROLS (Windows)
------------------
  PC keys            = C64 keys: Esc = RUN/STOP, Tab = CTRL, left Ctrl = C=,
                       Page Up = RESTORE, Home = CLR/HOME, Insert = INST,
                       F1-F4 = f1/f3/f5/f7 (with Shift: f2/f4/f6/f8),
                       arrows = cursor keys, \ = pound, ` = left arrow
  F5                 = toggle "arrows + right Ctrl = joystick"
  F10                = swap joystick port (1 / 2)
  F6                 = next disk (multi-disk games)
  F7                 = screen size: full picture / zoom / stretch
  F8                 = pause          F9 (hold) = fast forward
  F11 / Alt+Enter    = fullscreen     F12 = reset and reload the game

Xbox-style (XInput) controllers: the first pad uses the "Pad buttons" list
set when the game was built (default: A=FIRE B=SPACE X=RETURN Y=F1 LB=F3
RB=F5 LT=Y RT=N START=RUNSTOP BACK=DISK; d-pad and left stick = joystick).
  BACK + RB (or LB)  = screen size     BACK + START = quit the game
  BACK on its own does its job when you let go.
A second pad drives the other joystick port.
Some games use the F keys themselves (Rygar: F1 pauses, F5 turns the sound
off and on). If a pad button does something odd, check what the game does
with that key, and map the button to something else or NONE.
The screen size is remembered in <game>.cfg next to the .exe.

NINTENDO SWITCH (homebrew)
--------------------------
Same as the CPC Recompiler: install devkitPro with Switch Development, then in
its MSYS2 window run  pacman -S switch-dev switch-sdl2 . Choose "Nintendo
Switch .nro" in "Build for" and press Build. Copy <title>.nro to /switch/ on
the SD card. MINUS + R changes the screen size, PLUS + MINUS quits.

BUTTON NAMES
------------
  FIRE JUP JDOWN JLEFT JRIGHT   joystick (in the port chosen)
  PORT                          swap joystick port
  SPACE RETURN RUNSTOP F1-F8 CUP CDOWN CLEFT CRIGHT HOME CLR DEL INST
  CTRL CBM (or C=) SHIFT RSHIFT RESTORE
  A-Z 0-9  + - . : @ COMMA POUND * ; = ^ (up arrow) / LEFTARROW
  DISK TURBO PAUSE SCREEN NONE
Buttons: Xbox A B X Y LB RB LT RT START BACK UP DOWN LEFT RIGHT, or Switch
A B X Y L R ZL ZR PLUS MINUS UP DOWN LEFT RIGHT (either set works).

GAME ICONS
----------
As in the CPC Recompiler: "Choose..." next to Icon (or drop a PNG/JPG/BMP/
GIF/ICO onto the window), pick Fit or Fill; a picture named after the game
next to the disk is used automatically.

LIMITATIONS
-----------
* PAL C64 only.
* .d64 images only: original disks with copy protection (which need .g64
  images) won't load. Anything a fast loader writes to the disk lasts until
  the game is closed.
* .t64 tape images are supported (files load instantly, in order); raw .tap
  tapes and cartridges (.crt) are not supported yet.
* The SID filter follows a typical 6581; individual chips varied a lot.
* Effects that change the VIC-II mid-line are drawn per 8 pixels.
