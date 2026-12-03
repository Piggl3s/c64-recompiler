/* Screen size modes (see screen.h). */
#include "screen.h"
#include "c64.h"
#include <stdio.h>
#include <string.h>

int view_mode;
const char *view_names[VIEW_COUNT] = {"SCREEN: FULL PICTURE", "SCREEN: ZOOM", "SCREEN: STRETCH"};

/* Normal C64 games draw a 320x200 picture in the middle of the monitor; games
   that also draw into the border ("overscan") get a bigger crop. The crop covers
   everything drawn outside the normal area over the last 3 seconds. */
#define STD_X0 32
#define STD_Y0 35
#define STD_X1 352
#define STD_Y1 235
#define CROP_HIST 150
static struct { short x0, y0, x1, y1; } hist[CROP_HIST];
static int hpos, wait_frames = 100;
static ScrRect crop = {STD_X0, STD_Y0, STD_X1 - STD_X0, STD_Y1 - STD_Y0};

void screen_reset(void) {   /* skip 2 s of power-on noise */
    memset(hist, 0, sizeof hist); wait_frames = 100;
    crop.x = STD_X0; crop.y = STD_Y0; crop.w = STD_X1 - STD_X0; crop.h = STD_Y1 - STD_Y0;
}   /* skip 2 s of power-on noise */

static uint32_t border_colour(void) {
    uint32_t c[4] = {fb[0], fb[FB_W - 1], fb[(FB_H - 1) * FB_W], fb[FB_H * FB_W - 1]};
    for (int i = 0; i < 4; i++) {
        int n = 0;
        for (int j = 0; j < 4; j++) n += c[j] == c[i];
        if (n >= 2) return c[i];
    }
    return c[0];
}
static void crop_from_history(void) {
    int x0 = STD_X0, y0 = STD_Y0, x1 = STD_X1, y1 = STD_Y1;
    for (int i = 0; i < CROP_HIST; i++) {
        if (!hist[i].x1) continue;
        if (hist[i].x0 < x0) x0 = hist[i].x0;
        if (hist[i].y0 < y0) y0 = hist[i].y0;
        if (hist[i].x1 > x1) x1 = hist[i].x1;
        if (hist[i].y1 > y1) y1 = hist[i].y1;
    }
    /* whole characters across */
    x0 &= ~7; x1 = (x1 + 7) & ~7;
    if (x1 > FB_W) x1 = FB_W;
    if (y1 > FB_H) y1 = FB_H;
    crop.x = x0; crop.y = y0; crop.w = x1 - x0; crop.h = y1 - y0;
}
void screen_update_crop(void) {
    if (wait_frames) { wait_frames--; return; }
    /* loaders often flash stripes in the border: what's drawn while the drive
       is loading (and a second either side) doesn't count. The stripes start
       just before a fast loader hands its code to the drive, so the last
       second is forgotten when that happens. */
    static int load_hold, was_active;
    if (drive_active && !was_active) {
        for (int i = 1; i <= 60; i++) memset(&hist[(hpos - i + CROP_HIST) % CROP_HIST], 0, sizeof hist[0]);
        crop_from_history();
    }
    was_active = drive_active;
    if (drive_busy()) load_hold = 50;
    if (load_hold) { load_hold--; return; }
    uint32_t bc = border_colour();
    int x0 = STD_X0, y0 = STD_Y0, x1 = STD_X1, y1 = STD_Y1;
    for (int y = 0; y < FB_H; y++) {
        const uint32_t *r = fb + y * FB_W;
        int inside = y >= STD_Y0 && y < STD_Y1;
        for (int x = 0; x < FB_W; x++) {
            if (inside && x == STD_X0) { x = STD_X1 - 1; continue; }
            if (r[x] != bc) {
                if (x < x0) x0 = x;
                if (x >= x1) x1 = x + 1;
                if (y < y0) y0 = y;
                if (y + 1 > y1) y1 = y + 1;
            }
        }
    }
    hist[hpos].x0 = (short)x0; hist[hpos].y0 = (short)y0; hist[hpos].x1 = (short)x1; hist[hpos].y1 = (short)y1;
    hpos = (hpos + 1) % CROP_HIST;
    crop_from_history();
}
ScrRect screen_source(void) {
    ScrRect full = {0, 0, FB_W, FB_H};
    return view_mode == VIEW_FULL ? full : crop;
}
ScrRect screen_dest(int ow, int oh) {
    ScrRect s = screen_source(), d = {0, 0, ow, oh};
    if (view_mode != VIEW_STRETCH) {
        int w = ow, h = ow * s.h / s.w;
        if (h > oh) { h = oh; w = oh * s.w / s.h; }
        d.x = (ow - w) / 2; d.y = (oh - h) / 2; d.w = w; d.h = h;
    }
    return d;
}
void screen_load(const char *path) {
    if (!path || !path[0]) return;
    FILE *f = fopen(path, "rb");
    if (!f) return;
    char b[16] = {0};
    if (fread(b, 1, sizeof b - 1, f) >= 6 && !memcmp(b, "view=", 5) && b[5] >= '0' && b[5] < '0' + VIEW_COUNT) view_mode = b[5] - '0';
    fclose(f);
}
void screen_cycle(const char *path) {
    view_mode = (view_mode + 1) % VIEW_COUNT;
    if (!path || !path[0]) return;
    FILE *f = fopen(path, "wb");
    if (f) { fprintf(f, "view=%d\n", view_mode); fclose(f); }
}
