"""Generates src/roms.c (the free MEGA65 Open ROMs) and src/embedded.c (runtime
sources the builder writes out to compile a game, for Windows and Switch)."""
import os
root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
S = os.path.join(root, 'src')
def carray(name, data):
    out = ['const unsigned char %s[%d] = {' % (name, len(data))]
    for i in range(0, len(data), 32):
        out.append(','.join(str(b) for b in data[i:i + 32]) + ',')
    out.append('};')
    return '\n'.join(out)
roms = [('rom_open_kernal', 'kernal_generic.rom'), ('rom_open_basic', 'basic_generic.rom'), ('rom_open_char', 'chargen_openroms.rom')]
txt = ['/* MEGA65 Open ROMs (KERNAL, BASIC, character set): free replacements for the',
       '   Commodore 64 ROMs. Copyright Paul Gardner-Stephen and Roman Standzikowski,',
       '   LGPL-3.0 or later; see roms/OPEN-ROMS-LICENSE.txt and https://github.com/MEGA65/open-roms */',
       '#include <stdint.h>']
for n, f in roms:
    txt.append(carray(n, open(os.path.join(root, 'roms', f), 'rb').read()).replace('const unsigned char', 'const uint8_t'))
open(os.path.join(S, 'roms.c'), 'w').write('\n'.join(txt) + '\n')

core = ['c64.c', 'c64.h', 'vic.c', 'cia.c', 'sid.c', 'd64.c', 'drive1541.c', 'd6502.h', 'd6502_interp.c', 'm6502_alu.h', 'm6502.h', 'm6502_core.c', 'm6502_interp.c', 'm6502_tables.h',
        'blocks_rt.c', 'blocks_rt.h', 'game_media.c', 'runner.h', 'osd_font.c', 'roms.c', 'padmap.c', 'padmap.h', 'screen.c', 'screen.h']
files = core + ['win_runner.c', 'win_main.c', 'win32api.h', 'minicrt.c']
files += ['inc/' + f for f in sorted(os.listdir(os.path.join(S, 'inc')))]
libs = ['kernel32.lib', 'user32.lib', 'gdi32.lib', 'winmm.lib', 'game.res']
out = ['/* Generated: runtime sources embedded in the builder. */', '#include "embedded.h"']
entries = []
for i, f in enumerate(files + libs):
    p = os.path.join(S, f) if f in files else os.path.join(root, 'lib', f)
    data = open(p, 'rb').read()
    out.append(carray('emb_%d' % i, data).replace('const unsigned char', 'static const unsigned char'))
    entries.append('{"%s", emb_%d, %d}' % (f, i, len(data)))
out.append('const EmbFile embedded_files[] = {' + ',\n'.join(entries) + ',\n{0,0,0}};')

# Switch / desktop SDL2 project: portable sources (into source/) + build files
sw_src = core + ['sdl_main.c', 'sdl_game.h']
sw_entries = []
for j, f in enumerate(sw_src):
    data = open(os.path.join(S, f), 'rb').read()
    out.append(carray('embs_%d' % j, data).replace('const unsigned char', 'static const unsigned char'))
    sw_entries.append('{"source/%s", embs_%d, %d}' % (f, j, len(data)))
for k, (f, dest) in enumerate([('Makefile.switch', 'Makefile'), ('switch_icon.jpg', 'icon.jpg'), ('build_desktop.sh', 'build_desktop.sh')]):
    data = open(os.path.join(root, 'lib', f), 'rb').read()
    out.append(carray('embx_%d' % k, data).replace('const unsigned char', 'static const unsigned char'))
    sw_entries.append('{"%s", embx_%d, %d}' % (dest, k, len(data)))
out.append('const EmbFile switch_files[] = {' + ',\n'.join(sw_entries) + ',\n{0,0,0}};')
open(os.path.join(S, 'embedded.c'), 'w').write('\n'.join(out) + '\n')
print('embedded', len(files) + len(libs), 'files,', len(sw_entries), 'for Switch')
