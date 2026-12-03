/* Simulates the builder's Switch export: switchsim outdir minutes title buttons romdir|open image... */
#include "../src/build_core.h"
#include "../src/recomp.h"
#include "../src/c64.h"
#include "../src/embedded.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
static void lg(const char *s) { puts(s); }
static uint8_t *load(const char *p, size_t *n) {
    FILE *f = fopen(p, "rb"); if (!f) { perror(p); exit(2); }
    fseek(f, 0, 2); *n = (size_t)ftell(f); fseek(f, 0, 0);
    uint8_t *b = malloc(*n); if (fread(b, 1, *n, f) != *n) exit(3); fclose(f); return b;
}
int main(int c, char **v) {
    const char *proj = v[1]; int minutes = atoi(v[2]);
    static GameCfg g; strcpy(g.title, v[3]); const char *buttons = v[4]; g.joyport = 2;
    size_t n;
    if (!strcmp(v[5], "open")) { g.rom[0] = (uint8_t *)rom_open_kernal; g.rom[1] = (uint8_t *)rom_open_basic; g.rom[2] = (uint8_t *)rom_open_char; }
    else { char p[512]; snprintf(p, sizeof p, "%s/kernal", v[5]); g.rom[0] = load(p, &n); snprintf(p, sizeof p, "%s/basic", v[5]); g.rom[1] = load(p, &n); snprintf(p, sizeof p, "%s/chargen", v[5]); g.rom[2] = load(p, &n);
           snprintf(p, sizeof p, "%s/dos1541", v[5]); FILE *df = fopen(p, "rb"); if (df) { fclose(df); g.drive_rom = load(p, &n); } }
    for (int i = 6; i < c; i++) { g.img[g.nimg] = load(v[i], &g.img_len[g.nimg]); g.media = detect_media(g.img[g.nimg], g.img_len[g.nimg]); g.nimg++; }
    detect_command(g.media, g.img[0], g.img_len[0], g.cmd, sizeof g.cmd);
    printf("command: %s", g.cmd);
    trace_game(&g, minutes, 3, lg);
    char p[1024]; mkdir(proj, 0755); snprintf(p, sizeof p, "%s/source", proj); mkdir(p, 0755);
    for (int i = 0; switch_files[i].name; i++) { snprintf(p, sizeof p, "%s/%s", proj, switch_files[i].name); FILE *o = fopen(p, "wb"); fwrite(switch_files[i].data, 1, switch_files[i].len, o); fclose(o); }
    snprintf(p, sizeof p, "%s/source", proj); int np = rc_emit(p, 1200);
    snprintf(p, sizeof p, "%s/source/game_data.c", proj); write_game_data_c(&g, buttons, p);
    printf("project: %d block files, %d blocks\n", np, rc_emitted);
    return 0;
}
