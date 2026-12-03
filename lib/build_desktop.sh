#!/bin/sh
# Desktop (Linux / macOS) build of the same game with SDL2:  sh build_desktop.sh
cd "$(dirname "$0")"
cc -O2 -w -Isource source/*.c $(sdl2-config --cflags --libs) -o game && echo "Built ./game"
