#!/bin/sh
# Builds C64Recompiler.exe (the builder + runner) with clang + lld-link.
set -e
cd "$(dirname "$0")"
rm -f C64Recompiler.exe
python3 gen/gen_6502.py
python3 gen/make_embedded.py
CF="--target=x86_64-pc-windows-msvc -O2 -ffreestanding -nostdlib -nostdinc -Isrc/inc -Isrc -fno-builtin -mno-stack-arg-probe -fno-stack-protector -Wall -Wno-unused-function -Wno-unused-label"
mkdir -p obj
OBJS=""
for f in c64 vic cia sid d64 drive1541 d6502_interp m6502_core m6502_interp m6502_tables blocks_rt blocks_none win_runner win_main minicrt roms game_media osd_font padmap screen imgutil build_core recomp win_builder embedded; do
  clang $CF -c src/$f.c -o obj/$f.obj
  OBJS="$OBJS obj/$f.obj"
done
lld-link /nologo /Brepro /subsystem:windows /entry:entry /nodefaultlib /out:C64Recompiler.exe $OBJS \
  lib/kernel32.lib lib/user32.lib lib/gdi32.lib lib/winmm.lib lib/shell32.lib lib/comdlg32.lib lib/tool.res
ls -la C64Recompiler.exe
