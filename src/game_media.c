/* Game data: inserting a game's disks and the data block appended to each
   game .exe (title, command, buttons, ROMs, disks). Shared by the game runner
   and the builder. */
#include "runner.h"
#include "c64.h"
#include <string.h>
#include <stdlib.h>

void game_insert_media(const GameCfg *g) {
    drive_set_rom(g->drive_rom);
    d64_eject_all();
    if (g->media == MEDIA_PRG && g->nimg) prg_set(g->img[0], g->img_len[0], "GAME");
    else if (g->media == MEDIA_T64 && g->nimg) t64_set(g->img[0], g->img_len[0]);
    else for (int i = 0; i < g->nimg; i++) d64_add(g->img[i], g->img_len[i]);
    d64_select(0);
}

static const uint32_t rom_sizes[3] = {8192, 8192, 4096};
static void w32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }
static uint32_t rd32_(const uint8_t *p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24); }
static void wstr(uint8_t *p, uint32_t *o, const char *s) { uint32_t l = (uint32_t)strlen(s); w32(p + *o, l); *o += 4; memcpy(p + *o, s, l); *o += l; }
static int rstr(const uint8_t *p, uint32_t plen, uint32_t *o, char *out, size_t cap) {
    if (*o + 4 > plen) return 0;
    uint32_t l = rd32_(p + *o); *o += 4;
    if (l >= cap || *o + l > plen) return 0;
    memcpy(out, p + *o, l); out[l] = 0; *o += l;
    return 1;
}
uint8_t *payload_build(const GameCfg *g, uint32_t *out_len) {
    uint32_t n = 64 + (uint32_t)(strlen(g->title) + strlen(g->cmd) + strlen(g->buttons) + strlen(g->rom_name)) + 8192 + 8192 + 4096 + 4 + (g->drive_rom ? 16384 : 0);
    for (int i = 0; i < g->nimg; i++) n += 4 + (uint32_t)g->img_len[i];
    uint8_t *p = (uint8_t *)malloc(n + 12);
    uint32_t o = 0;
    w32(p + o, (uint32_t)g->media); o += 4;
    w32(p + o, (uint32_t)g->joyport); o += 4;
    wstr(p, &o, g->title); wstr(p, &o, g->cmd); wstr(p, &o, g->buttons); wstr(p, &o, g->rom_name);
    for (int i = 0; i < 3; i++) { memcpy(p + o, g->rom[i], rom_sizes[i]); o += rom_sizes[i]; }
    w32(p + o, g->drive_rom ? 16384u : 0u); o += 4;
    if (g->drive_rom) { memcpy(p + o, g->drive_rom, 16384); o += 16384; }
    w32(p + o, (uint32_t)g->nimg); o += 4;
    for (int i = 0; i < g->nimg; i++) {
        w32(p + o, (uint32_t)g->img_len[i]); o += 4;
        memcpy(p + o, g->img[i], g->img_len[i]); o += (uint32_t)g->img_len[i];
    }
    w32(p + o, o); memcpy(p + o + 4, PAYLOAD_MAGIC, 8);
    *out_len = o + 12;
    return p;
}
int payload_parse(const uint8_t *p, uint32_t plen, GameCfg *g) {
    uint32_t o = 0;
    if (plen < 16) return 0;
    g->media = (int)rd32_(p + o); o += 4;
    g->joyport = (int)rd32_(p + o); o += 4;
    if (!rstr(p, plen, &o, g->title, sizeof g->title) || !rstr(p, plen, &o, g->cmd, sizeof g->cmd) ||
        !rstr(p, plen, &o, g->buttons, sizeof g->buttons) || !rstr(p, plen, &o, g->rom_name, sizeof g->rom_name)) return 0;
    for (int i = 0; i < 3; i++) {
        if (o + rom_sizes[i] > plen) return 0;
        g->rom[i] = (uint8_t *)p + o; o += rom_sizes[i];
    }
    if (o + 4 > plen) return 0;
    uint32_t dl = rd32_(p + o); o += 4;
    if (dl != 0 && dl != 16384) return 0;
    if (o + dl > plen) return 0;
    g->drive_rom = dl ? (uint8_t *)p + o : 0; o += dl;
    if (o + 4 > plen) return 0;
    uint32_t n = rd32_(p + o); o += 4;
    if (n < 1 || n > MAX_MEDIA) return 0;
    g->nimg = (int)n;
    for (uint32_t i = 0; i < n; i++) {
        if (o + 4 > plen) return 0;
        uint32_t il = rd32_(p + o); o += 4;
        if (o + il > plen) return 0;
        g->img[i] = (uint8_t *)p + o; g->img_len[i] = il; o += il;
    }
    return 1;
}
