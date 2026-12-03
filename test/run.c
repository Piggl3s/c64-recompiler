/* Headless C64: run.c roms_dir image [-a "typed"] [-f frames] [-p every] [-o dir] [-k frame:key:down] [-j frame:bits] [-w out.wav] */
#include "../src/c64.h"
#include "../src/screen.h"
#include "../src/blocks_rt.h"
#include "../src/recomp.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static uint8_t *load(const char *p, size_t *n) {
    FILE *f = fopen(p, "rb"); if (!f) { perror(p); exit(2); }
    fseek(f, 0, 2); *n = (size_t)ftell(f); fseek(f, 0, 0);
    uint8_t *b = malloc(*n); if (fread(b, 1, *n, f) != *n) exit(3); fclose(f); return b;
}
static void ppm(const char *p) {
    FILE *f = fopen(p, "wb"); fprintf(f, "P6 %d %d 255\n", FB_W, FB_H);
    for (int i = 0; i < FB_W * FB_H; i++) { uint32_t c = fb[i]; fputc(c >> 16, f); fputc((c >> 8) & 255, f); fputc(c & 255, f); }
    fclose(f);
}
int main(int argc, char **argv) {
    const char *rd = argv[1], *img = argv[2], *typed = 0, *outdir = ".", *wav = 0;
    int frames = 300, every = 0;
    int kf[64], kk[64], kd[64], nk = 0, jf[64], jb[64], nj = 0;
    int jport = 1;
    const char *trace_dir = 0; int hash = 0, rc = 0; unsigned seed = 0; int rstart = 0;
    for (int i = 3; i < argc; i++) {
        if (!strcmp(argv[i], "-a")) typed = argv[++i];
        else if (!strcmp(argv[i], "-f")) frames = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-p")) every = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-o")) outdir = argv[++i];
        else if (!strcmp(argv[i], "-w")) wav = argv[++i];
        else if (!strcmp(argv[i], "-k")) { sscanf(argv[++i], "%d:%d:%d", &kf[nk], &kk[nk], &kd[nk]); nk++; }
        else if (!strcmp(argv[i], "-j")) { sscanf(argv[++i], "%d:%d", &jf[nj], &jb[nj]); nj++; }
        else if (!strcmp(argv[i], "-port1")) jport = 0;
        else if (!strcmp(argv[i], "-trace")) trace_dir = argv[++i];
        else if (!strcmp(argv[i], "-hash")) hash = 50;
        else if (!strcmp(argv[i], "-hashn")) hash = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-rc")) rc = 1;
        else if (!strcmp(argv[i], "-r")) sscanf(argv[++i], "%u:%d", &seed, &rstart);
    }
    char p[512]; size_t n;
    snprintf(p, sizeof p, "%s/kernal", rd); uint8_t *k = load(p, &n);
    snprintf(p, sizeof p, "%s/basic", rd); uint8_t *b = load(p, &n);
    snprintf(p, sizeof p, "%s/chargen", rd); uint8_t *c = load(p, &n);
    snprintf(p, sizeof p, "%s/dos1541", rd);
    if (!getenv("NODRIVE")) { FILE *df = fopen(p, "rb"); if (df) { fclose(df); drive_set_rom(load(p, &n)); printf("1541 drive ROM loaded\n"); } }
    if (getenv("REALDRIVE")) drive_always = 1;
    size_t il; uint8_t *im = load(img, &il);
    use_blocks = rc;
    blocks_init();
    printf("blocks loaded: %d\n", blocks_loaded());
    c64_init(k, b, c);
    if (trace_dir) { rc_reset(); rc_trace_begin(); }
    if (t64_valid(im, il)) printf("t64: %d files\n", t64_set(im, il));
    else if (strstr(img, ".prg") || strstr(img, ".PRG")) prg_set(im, il, "GAME"); else d64_add(im, il);
    if (getenv("SAVEFILE")) d64_save_path(getenv("SAVEFILE"));
    if (typed) c64_type(typed);
    FILE *w = wav ? fopen(wav, "wb") : 0;
    if (w) fseek(w, 44, 0);
    long samples = 0;
    static int16_t au[4096 * 2];
    for (int f = 1; f <= frames; f++) {
        for (int i = 0; i < nk; i++) if (kf[i] == f) c64_key(kk[i], kd[i]);
        if (getenv("CROPLOG")) { extern void screen_update_crop(void); extern ScrRect screen_source(void); extern int view_mode;
            view_mode = 1; screen_update_crop(); ScrRect r = screen_source(); static ScrRect last;
            if (r.x != last.x || r.y != last.y || r.w != last.w || r.h != last.h) { printf("crop f%d: %d,%d %dx%d\n", f, r.x, r.y, r.w, r.h); last = r; } }
        if (getenv("DRVDUMPAT") && f == atoi(getenv("DRVDUMPAT"))) { extern uint8_t drv_ram[2048]; FILE *d = fopen(getenv("DRVDUMPOUT"), "wb"); fwrite(drv_ram, 1, 2048, d); fclose(d); }
        if (getenv("DRVDBG") && f % atoi(getenv("DRVDBG")) == 0) { extern void drive_debug(char *, int); char b[300]; drive_debug(b, 300); printf("f%d pc=%04X %s\n", f, pc, b); }
        for (int i = 0; i < nj; i++) if (jf[i] == f) joy[jport] = (uint8_t)jb[i];
        if (seed && f >= rstart && f % 7 == 0) {   /* random play: joystick, sometimes a key */
            seed = seed * 1103515245u + 12345u;
            joy[1] = (uint8_t)((seed >> 16) & 0x1F);
            if (!getenv("NOKEYS") && ((seed >> 24) & 31) == 0) { static int lk = -1; if (lk >= 0) c64_key(lk, 0); lk = (int)((seed >> 8) & 63); c64_key(lk, 1); }
        }
#ifdef DBG_LOG
        { extern unsigned dbg_watch; if (getenv("WATCH")) dbg_watch = (unsigned)strtoul(getenv("WATCH"), 0, 16); }
        { extern FILE *dbg_log; if (f == 1300) dbg_log = fopen(getenv("DBGOUT"), "w"); }
#endif
        int ns = c64_run_frame(au, 4096);
        if (getenv("DUMPAT") && f == atoi(getenv("DUMPAT"))) { FILE *d = fopen(getenv("DUMPOUT"), "wb"); fwrite(ram, 1, 65536, d); fwrite(color_ram, 1, 1024, d); fclose(d); }
        if (hash && f % hash == 0) {
            uint64_t h = 1469598103934665603ull;
            for (int i = 0; i < 65536; i++) { h ^= ram[i]; h *= 1099511628211ull; }
            for (int i = 0; i < 1024; i++) { h ^= color_ram[i]; h *= 1099511628211ull; }
            printf("fr %d cyc %lld pc %04X a %02X x %02X y %02X s %02X hash %016llx\n", f, (long long)cyc, pc, rA, rX, rY, rS, (unsigned long long)h);
        }
        if (w) { fwrite(au, 4, (size_t)ns, w); samples += ns; }
        if (every && f % every == 0) { snprintf(p, sizeof p, "%s/f%05d.ppm", outdir, f); ppm(p); }
    }
    if (w) {
        uint32_t data = (uint32_t)samples * 4; fseek(w, 0, 0);
        fwrite("RIFF", 1, 4, w); uint32_t v = 36 + data; fwrite(&v, 4, 1, w); fwrite("WAVEfmt ", 1, 8, w);
        v = 16; fwrite(&v, 4, 1, w); uint16_t s = 1; fwrite(&s, 2, 1, w); s = 2; fwrite(&s, 2, 1, w);
        v = AUDIO_RATE; fwrite(&v, 4, 1, w); v = AUDIO_RATE * 4; fwrite(&v, 4, 1, w); s = 4; fwrite(&s, 2, 1, w);
        s = 16; fwrite(&s, 2, 1, w); fwrite("data", 1, 4, w); fwrite(&data, 4, 1, w); fclose(w);
    }
    if (trace_dir) {
        rc_trace_end();
        int np = rc_emit(trace_dir, 1500);
        printf("traced: %d blocks (%d RAM, %d ROM), emitted %d in %d files\n", rc_block_count(), rc_ram_blocks, rc_rom_blocks, rc_emitted, np);
    }
    if (rc) printf("block runs %ld, misses %ld\n", blk_runs, blk_misses);
    printf("ran %d frames, %lld cycles, pc=$%04X, loads %d, trap $%04X\n", frames, (long long)cyc, pc, loads_done, trap_load_addr);
    return 0;
}
