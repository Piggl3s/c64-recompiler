/* Portable parts of the builder: media detection, start command, tracing,
   and the compiled-in game data for Switch builds. Used by the Windows
   builder and by tests. */
#include "build_core.h"
#include "c64.h"
#include "recomp.h"
#include <string.h>
#include <stdlib.h>
#include <stdio.h>

int detect_media(const uint8_t *d, size_t n) {
    if (t64_valid(d, n)) return MEDIA_T64;
    if (n == 174848 || n == 175531 || n == 196608 || n == 197376) return MEDIA_D64;
    if (n > 2 && n <= 65538) return MEDIA_PRG;
    return MEDIA_NONE;
}

void detect_command(int media, const uint8_t *img, size_t n, char *cmd, size_t cap) {
    if (media == MEDIA_PRG) {
        uint16_t la = n >= 2 ? (uint16_t)(img[0] | (img[1] << 8)) : 0x0801;
        snprintf(cmd, cap, la == 0x0801 ? "~~LOAD\"*\",8\nRUN\n" : "~~LOAD\"*\",8,1\nRUN\n");
        return;
    }
    if (media == MEDIA_T64) {   /* LOAD on its own reads the first file from the "tape" */
        d64_eject_all(); t64_set(img, n);
        char name[20]; uint16_t la = 0x0801;
        d64_first_prg(name, sizeof name, &la);
        d64_eject_all();
        snprintf(cmd, cap, la == 0x0801 ? "~~LOAD\nRUN\n" : "~~LOAD\"\",1,1\nRUN\n");
        return;
    }
    d64_eject_all();
    d64_add(img, n);
    char name[20]; uint16_t la = 0;
    if (!d64_first_prg(name, sizeof name, &la)) { snprintf(cmd, cap, "~~LOAD\"$\",8\nLIST\n"); d64_eject_all(); return; }
    d64_eject_all();
    int plain = 1;   /* only characters that can be typed in */
    for (const char *c = name; *c; c++) if ((unsigned char)*c < 32 || (unsigned char)*c > 95 || *c == '"') plain = 0;
    const char *nm = plain && *name ? name : "*";
    snprintf(cmd, cap, la == 0x0801 ? "~~LOAD\"%s\",8\nRUN\n" : "~~LOAD\"%s\",8,1\nRUN\n", nm);
}

/* --- tracing --- */
static uint32_t rs;
static uint32_t rnd(void) { rs = rs * 1103515245u + 12345u; return rs >> 8; }
/* keys pressed at random while tracing: the ones menus and games usually
   want (SPACE, RETURN, F1/F3/F5/F7, Y, 1-4, cursor keys); joystick moves
   and fire on both ports are separate. No RUN/STOP, N or Q. */
static const int keyset[] = {60, 60, 60, 1, 1, 4, 5, 6, 3, 25, 56, 59, 8, 11, 7, 2, 60, 1};

int trace_game(const GameCfg *g, int minutes, int sessions, void (*log)(const char *)) {
    char msg[256];
    static int16_t au[4096];
    rc_reset();
    rc_trace_begin();
    int drive_code = 0;
    for (int s = 0; s < sessions; s++) {
        c64_init(g->rom[0], g->rom[1], g->rom[2]);
        game_insert_media(g);
        c64_type(g->cmd);
        rs = 0x1234567u + (uint32_t)s * 7919u;
        int held = -1, holdt = 0, jt = 0;
        int quiet = 0, frames = 0, play_frames = minutes * 60 * 50, guard = 0;
        int started = 0, last_swap = 0;
        while (frames < play_frames) {
            if (!started) { if (c64_typing()) quiet = 0; else if (++quiet > 100) started = 1; }
            if (started) {              /* loaded: random play */
                if (--jt <= 0) {        /* a new joystick direction (and maybe fire) every so often */
                    uint32_t r = rnd();
                    uint8_t v = (uint8_t)((r & 0x0F) & ((r & 0x10) ? 0x0F : 0x03)) | (uint8_t)(((r >> 5) % 3 == 0) << 4);
                    joy[1] = v; joy[0] = (s & 1) ? v : 0;
                    jt = 3 + (int)(rnd() % 30);
                }
                if (held >= 0 && --holdt <= 0) { c64_key(held, 0); held = -1; }
                if (held < 0 && rnd() % 40 == 0) {
                    held = keyset[rnd() % (sizeof keyset / sizeof keyset[0])];
                    holdt = 2 + (int)(rnd() % 20);
                    c64_key(held, 1);
                }
                frames++;
                /* multi-disk games: swap disks now and then so their code is found too */
                if (g->nimg > 1 && s > 0 && frames - last_swap > 60 * 50) {
                    last_swap = frames;
                    d64_select((d64_current() + 1) % d64_count());
                }
            }
            c64_run_frame(au, 2000);
            if (++guard > play_frames * 4) break;
        }
        joy[0] = joy[1] = 0;
        c64_keys_clear();
        drive_code |= iec_drive_code;
        snprintf(msg, sizeof msg, "  session %d/%d: played %d s, %d blocks so far (%d RAM, %d ROM)", s + 1, sessions,
                 frames / 50, rc_block_count(), rc_ram_blocks, rc_rom_blocks);
        if (log) log(msg);
    }
    rc_trace_end();
    if (drive_code && log)
        log("  Note: this game sends its own loader program to the disk drive (a fast loader). That needs a real 1541 "
            "drive, which isn't emulated yet, so it will probably stop at a black screen when it tries to load.");
    return rc_block_count();
}

/* --- compiled-in game data for the SDL / Switch build --- */
static void c_bytes(FILE *f, const char *name, const uint8_t *d, size_t n) {
    fprintf(f, "static const unsigned char %s[%u] = {", name, (unsigned)n);
    for (size_t k = 0; k < n; k++) fprintf(f, "%s%u", k ? (k % 40 ? "," : ",\n") : "", d[k]);
    fprintf(f, "};\n");
}
static void c_string(FILE *f, const char *name, const char *s) {
    fprintf(f, "static const char %s[] = \"", name);
    for (const char *c = s ? s : ""; *c; c++) {
        if (*c == '\n') fprintf(f, "\\n");
        else if (*c == '"' || *c == '\\') fprintf(f, "\\%c", *c);
        else if ((unsigned char)*c >= 32) fprintf(f, "%c", *c);
    }
    fprintf(f, "\";\n");
}
int write_game_data_c(const GameCfg *g, const char *buttons, const char *path) {
    FILE *f = fopen(path, "w");
    if (!f) return 0;
    fprintf(f, "/* Game data (generated): %s */\n#include \"sdl_game.h\"\n", g->title);
    for (int i = 0; i < g->nimg; i++) { char n[16]; snprintf(n, sizeof n, "img%d", i); c_bytes(f, n, g->img[i], g->img_len[i]); }
    c_bytes(f, "rom_k", g->rom[0], 8192);
    c_bytes(f, "rom_b", g->rom[1], 8192);
    c_bytes(f, "rom_c", g->rom[2], 4096);
    if (g->drive_rom) c_bytes(f, "rom_d", g->drive_rom, 16384);
    c_string(f, "title_", g->title);
    c_string(f, "cmd_", g->cmd);
    c_string(f, "buttons_", buttons);
    fprintf(f, "const char *game_buttons(void) { return buttons_; }\n");
    fprintf(f, "void game_builtin(GameCfg *g) {\n    int i = 0;\n    g->media = %d;\n    g->joyport = %d;\n", g->media, g->joyport);
    fprintf(f, "    for (i = 0; title_[i] && i < (int)sizeof g->title - 1; i++) g->title[i] = title_[i];\n    g->title[i] = 0;\n");
    fprintf(f, "    for (i = 0; cmd_[i] && i < (int)sizeof g->cmd - 1; i++) g->cmd[i] = cmd_[i];\n    g->cmd[i] = 0;\n");
    fprintf(f, "    g->rom[0] = (uint8_t *)rom_k; g->rom[1] = (uint8_t *)rom_b; g->rom[2] = (uint8_t *)rom_c;\n");
    fprintf(f, g->drive_rom ? "    g->drive_rom = (uint8_t *)rom_d;\n" : "    g->drive_rom = 0;\n");
    fprintf(f, "    g->nimg = %d;\n", g->nimg);
    for (int i = 0; i < g->nimg; i++) fprintf(f, "    g->img[%d] = (uint8_t *)img%d; g->img_len[%d] = sizeof img%d;\n", i, i, i, i);
    fprintf(f, "}\n");
    fclose(f);
    return 1;
}
