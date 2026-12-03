/* Windows game runner: shows the C64, plays its sound, maps the PC keyboard
   and XInput gamepads. */
#include "win32api.h"
#include "c64.h"
#include "blocks_rt.h"
#include "runner.h"
#include "padmap.h"
#include "screen.h"
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
static void strncpy_(char *d, const char *s, size_t n) { size_t i = 0; for (; i + 1 < n && s[i]; i++) d[i] = s[i]; d[i] = 0; }

static HWND hwnd;
static int quit_flag, fullscreen, joy_mode, turbo_key, paused;
static RECT saved_rect;
static int64_t qpf, next_tick;
static HWAVEOUT wo;
#define NBUF 8
static WAVEHDR wh[NBUF];
static int16_t wbuf[NBUF][2048 * 2];
static int wcur;
static GameCfg *game;
typedef DWORD (*XInputGetStateFn)(DWORD, XINPUT_STATE *);
static XInputGetStateFn xinput;
static int port;          /* joystick port the pad and the arrow keys drive: 1 or 2 */

/* ---------------- payload ---------------- */
static uint32_t rd32(const uint8_t *p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24); }
int payload_read(GameCfg *g) {
    char path[1024];
    GetModuleFileNameA(0, path, sizeof path);
    HANDLE h = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING, 0, 0);
    if (h == INVALID_HANDLE) return 0;
    DWORD sz = GetFileSize(h, 0), rd;
    if (sz < 16) { CloseHandle(h); return 0; }
    uint8_t tail[12];
    SetFilePointer(h, (LONG)(sz - 12), 0, 0);
    ReadFile(h, tail, 12, &rd, 0);
    if (rd != 12 || memcmp(tail + 4, PAYLOAD_MAGIC, 8)) { CloseHandle(h); return 0; }
    uint32_t plen = rd32(tail);
    if (plen > sz - 12) { CloseHandle(h); return 0; }
    uint8_t *p = (uint8_t *)malloc(plen);
    SetFilePointer(h, (LONG)(sz - 12 - plen), 0, 0);
    ReadFile(h, p, plen, &rd, 0);
    CloseHandle(h);
    if (rd != plen) return 0;
    return payload_parse(p, plen, g);
}
/* ---------------- input ---------------- */
/* PC key -> C64 key (column * 8 + row; KEY_SHIFTED adds SHIFT) */
static int vk_to_c64(WPARAM vk) {
    if (vk >= 'A' && vk <= 'Z') {
        static const uint8_t L[26] = {10, 28, 20, 18, 14, 21, 26, 29, 33, 34, 37, 42, 36, 39, 38, 41, 62, 17, 13, 22, 30, 31, 9, 23, 25, 12};
        return L[vk - 'A'];
    }
    if (vk >= '0' && vk <= '9') { static const uint8_t D[10] = {35, 56, 59, 8, 11, 16, 19, 24, 27, 32}; return D[vk - '0']; }
    if (vk >= 0x60 && vk <= 0x69) { static const uint8_t D[10] = {35, 56, 59, 8, 11, 16, 19, 24, 27, 32}; return D[vk - 0x60]; }
    switch (vk) {
    case 0x70: return 4;                     /* F1 */
    case 0x71: return 5;                     /* F2 -> f3 */
    case 0x72: return 6;                     /* F3 -> f5 */
    case 0x73: return 3;                     /* F4 -> f7 */
    case 0x28: return 7;                     /* cursor down */
    case 0x27: return 2;                     /* cursor right */
    case 0x26: return 7 | KEY_SHIFTED;       /* cursor up */
    case 0x25: return 2 | KEY_SHIFTED;       /* cursor left */
    case 0x0D: return 1;                     /* RETURN */
    case 0x20: return 60;                    /* SPACE */
    case 0x10: case 0xA0: return 15;         /* left SHIFT */
    case 0xA1: return 52;                    /* right SHIFT */
    case 0x09: return 58;                    /* Tab = CTRL */
    case 0x11: case 0xA2: return 61;         /* left Ctrl = Commodore key */
    case 0x1B: return 63;                    /* Esc = RUN/STOP */
    case 0x08: case 0x2E: return 0;          /* Backspace/Delete = DEL */
    case 0x2D: return 0 | KEY_SHIFTED;       /* Insert = INST */
    case 0x24: return 51;                    /* Home = CLR/HOME */
    case 0xBD: case 0x6D: return 43;         /* - */
    case 0xBB: return 53;                    /* = */
    case 0x6B: return 40;                    /* keypad + */
    case 0x6A: return 49;                    /* keypad * */
    case 0x6F: return 55;                    /* keypad / */
    case 0x6E: return 44;                    /* keypad . */
    case 0xDB: return 46;                    /* [ -> @ */
    case 0xDD: return 49;                    /* ] -> * */
    case 0xBA: return 45;                    /* ; -> : */
    case 0xC0: return 50;                    /* ' (UK) -> ; */
    case 0xDE: return 54;                    /* # (UK) -> up arrow */
    case 0xDF: return 57;                    /* ` -> left arrow */
    case 0xBC: return 47;                    /* , */
    case 0xBE: return 44;                    /* . */
    case 0xBF: return 55;                    /* / */
    case 0xDC: case 0xE2: return 48;         /* \ -> pound */
    }
    return -1;
}
static void set_joy(int p, int bit, int down) {
    uint8_t m = (uint8_t)(1 << bit);
    if (down) joy[p - 1] |= m; else joy[p - 1] &= (uint8_t)~m;
}
static void set_key(WPARAM vk, int down) {
    if (joy_mode) {   /* arrows + right Ctrl = joystick */
        int bit = vk == 0x26 ? 0 : vk == 0x28 ? 1 : vk == 0x25 ? 2 : vk == 0x27 ? 3 : vk == 0xA3 ? 4 : -1;
        if (bit >= 0) { set_joy(port, bit, down); return; }
    }
    int k = vk_to_c64(vk);
    if (k < 0) return;
    if (k & KEY_SHIFTED) c64_key(15, down);
    c64_key(k & 0xFF, down);
}
void pad_host_joy(int bit, int down) { set_joy(port, bit, down); }
/* Pad 1 uses the game's button map (padmap.h, Xbox names); pad 2 drives the
   other joystick port (d-pad / stick + any face button = fire). */
static uint16_t pad1_prev; static int pad1_on;
static uint8_t pad2_prev;
static void poll_pad(void) {
    if (!xinput) return;
    for (DWORD i = 0; i < 2; i++) {
        XINPUT_STATE s;
        if (xinput(i, &s) != 0) {
            if (i == 0 && pad1_on) { pad_release_all(); pad1_prev = 0; pad1_on = 0; }
            continue;
        }
        WORD b = s.Gamepad.wButtons;
        int up = (b & 1) || s.Gamepad.sThumbLY > 12000, dn = (b & 2) || s.Gamepad.sThumbLY < -12000;
        int lf = (b & 4) || s.Gamepad.sThumbLX < -12000, rt = (b & 8) || s.Gamepad.sThumbLX > 12000;
        if (i == 0) {
            pad1_on = 1;
            uint16_t now = 0;
            if (b & 0x1000) now |= 1 << PB_A;
            if (b & 0x2000) now |= 1 << PB_B;
            if (b & 0x4000) now |= 1 << PB_X;
            if (b & 0x8000) now |= 1 << PB_Y;
            if (b & 0x0100) now |= 1 << PB_L;
            if (b & 0x0200) now |= 1 << PB_R;
            if (s.Gamepad.bLeftTrigger > 100) now |= 1 << PB_ZL;
            if (s.Gamepad.bRightTrigger > 100) now |= 1 << PB_ZR;
            if (b & 0x0010) now |= 1 << PB_PLUS;
            if (b & 0x0020) now |= 1 << PB_MINUS;
            if (up) now |= 1 << PB_UP;
            if (dn) now |= 1 << PB_DOWN;
            if (lf) now |= 1 << PB_LEFT;
            if (rt) now |= 1 << PB_RIGHT;
            uint16_t ch = now ^ pad1_prev;
            /* MINUS (BACK) first when pressed, last when released, so combos see it */
            if ((ch & (1 << PB_MINUS)) && (now & (1 << PB_MINUS))) pad_button(PB_MINUS, 1);
            for (int k = 0; k < PB_COUNT; k++) if (k != PB_MINUS && (ch & (1 << k))) pad_button(k, (now >> k) & 1);
            if ((ch & (1 << PB_MINUS)) && !(now & (1 << PB_MINUS))) pad_button(PB_MINUS, 0);
            pad1_prev = now;
        } else {
            uint8_t v = (uint8_t)(up | dn << 1 | lf << 2 | rt << 3 | ((b & 0xF000) != 0) << 4);
            int other = 3 - port;
            if (v != pad2_prev) { joy[other - 1] = v; pad2_prev = v; }
        }
    }
}

/* ---------------- window ---------------- */
static void toggle_fullscreen(void) {
    if (!fullscreen) {
        MONITORINFO mi = {sizeof mi, {0}, {0}, 0};
        GetWindowRect(hwnd, &saved_rect);
        GetMonitorInfoA(MonitorFromWindow(hwnd, 2), &mi);
        SetWindowLongPtrA(hwnd, GWL_STYLE, (LONG_PTR)(WS_POPUP | WS_VISIBLE));
        SetWindowPos(hwnd, 0, mi.rcMonitor.left, mi.rcMonitor.top, mi.rcMonitor.right - mi.rcMonitor.left,
                     mi.rcMonitor.bottom - mi.rcMonitor.top, SWP_NOZORDER | SWP_FRAMECHANGED);
    } else {
        SetWindowLongPtrA(hwnd, GWL_STYLE, (LONG_PTR)(WS_OVERLAPPEDWINDOW | WS_VISIBLE));
        SetWindowPos(hwnd, 0, saved_rect.left, saved_rect.top, saved_rect.right - saved_rect.left,
                     saved_rect.bottom - saved_rect.top, SWP_NOZORDER | SWP_FRAMECHANGED);
    }
    fullscreen ^= 1;
}
static void blit(void) {
    RECT rc; GetClientRect(hwnd, &rc);
    int cw = rc.right, ch = rc.bottom;
    if (cw <= 0 || ch <= 0) return;
    ScrRect sr = screen_source(), dr = screen_dest(cw, ch);
    int x = dr.x, y = dr.y, w = dr.w, h = dr.h;
    /* the source rows start at the crop's first line, so the DIB is exactly the crop's height */
    BITMAPINFO bi; memset(&bi, 0, sizeof bi);
    bi.h.biSize = sizeof(BITMAPINFOHEADER); bi.h.biWidth = FB_W; bi.h.biHeight = -sr.h; bi.h.biPlanes = 1; bi.h.biBitCount = 32;
    HDC dc = GetDC(hwnd);
    if (x > 0) { PatBlt(dc, 0, 0, x, ch, 0x42); PatBlt(dc, x + w, 0, cw - x - w, ch, 0x42); }
    if (y > 0) { PatBlt(dc, 0, 0, cw, y, 0x42); PatBlt(dc, 0, y + h, cw, ch - y - h, 0x42); }
    StretchDIBits(dc, x, y, w, h, sr.x, 0, sr.w, sr.h, fb + sr.y * FB_W, &bi, 0, 0x00CC0020);
    ReleaseDC(hwnd, dc);
}
static void update_title(int loading) {
    char t[256];
    char dk[32] = "", jm[48] = "";
    (void)loading;
    if (game->nimg > 1) snprintf(dk, sizeof dk, "  - disk %d/%d (F6)", d64_current() + 1, game->nimg);
    if (joy_mode) snprintf(jm, sizeof jm, "  - arrows: joystick %d (F5, F10)", port);
    snprintf(t, sizeof t, "%s%s%s%s%s", game->title, blocks_loaded() ? "  [recompiled]" : "", dk, jm, paused ? "  - PAUSED (F8)" : "");
    SetWindowTextA(hwnd, t);
}
static void update_title(int loading);
static char osd_text[64]; static int osd_timer;
static void osd(const char *t) { strncpy_(osd_text, t, sizeof osd_text); osd_timer = 120; }
static void draw_osd(void) {
    if (osd_timer <= 0) return;
    osd_timer--;
    ScrRect sr = screen_source();
    int n = (int)strlen(osd_text), x0 = sr.x + 16, y0 = sr.y + 16, sc = 2;
    if (x0 + n * 8 * sc + 8 > FB_W) x0 = FB_W - 8 - n * 8 * sc;
    if (x0 < 8) x0 = 8;
    for (int y = y0 - 8; y < y0 + 8 * sc + 8 && y < FB_H; y++)
        for (int x = x0 - 8; x < x0 + n * 8 * sc + 8 && x < FB_W; x++) fb[y * FB_W + x] = 0x101010;
    for (int i = 0; i < n; i++) {
        const unsigned char *gl = osd_font[(unsigned char)osd_text[i]];
        for (int r = 0; r < 8; r++)
            for (int c = 0; c < 8; c++)
                if (gl[r] & (0x80 >> c))
                    for (int dy = 0; dy < sc; dy++)
                        for (int dx = 0; dx < sc; dx++) fb[(y0 + r * sc + dy) * FB_W + x0 + (i * 8 + c) * sc + dx] = 0xFFFF40;
    }
}
static void swap_media(void) {
    if (game->nimg < 2) { osd("ONLY ONE DISK"); return; }
    d64_select((d64_current() + 1) % d64_count());
    char t[64]; snprintf(t, sizeof t, "DISK %d OF %d INSERTED", d64_current() + 1, d64_count());
    osd(t); update_title(0);
}
static void swap_port(void) {
    joy[0] = joy[1] = 0;
    port = 3 - port;
    char t[40]; snprintf(t, sizeof t, "JOYSTICK IN PORT %d", port);
    osd(t); update_title(0);
}
static char cfg_path[1024], sav_path[1024];
static void cycle_view(void) { screen_cycle(cfg_path); osd(view_names[view_mode]); }
void pad_host_disk(void) { swap_media(); }
void pad_host_view(void) { cycle_view(); }
void pad_host_pause(void) { paused ^= 1; update_title(0); }
void pad_host_quit(void) { quit_flag = 1; }
void pad_host_turbo(int on) { turbo_key = on; }
void pad_host_restore(void) { c64_restore(); }
void pad_host_port(void) { swap_port(); }
static void start_machine(void) {
    c64_init(game->rom[0], game->rom[1], game->rom[2]);
    game_insert_media(game);
    d64_save_path(sav_path);   /* files the game saved last time (high scores) */
    screen_reset();
    joy[0] = joy[1] = 0;
    c64_type(game->cmd);
}

static LRESULT wndproc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_CLOSE: case WM_DESTROY: quit_flag = 1; return 0;
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: blit(); break;
    case WM_KILLFOCUS: c64_keys_clear(); joy[0] = joy[1] = 0; pad_release_all(); pad1_prev = 0; break;
    case WM_SYSKEYDOWN:
        if (w == 0x0D) { toggle_fullscreen(); return 0; }
        if (w == 0x73) { quit_flag = 1; return 0; }
        if (w == 0x79) { swap_port(); return 0; }                         /* F10 joystick port */
        set_key(w, 1); return 0;
    case WM_SYSKEYUP: set_key(w, 0); return 0;
    case WM_KEYDOWN:
        if (l & 0x40000000) { if (w >= 0x74 && w <= 0x7B) return 0; }   /* ignore autorepeat on hotkeys */
        if (w == 0x7A) { toggle_fullscreen(); return 0; }                 /* F11 */
        if (w == 0x74) { joy_mode ^= 1; c64_keys_clear(); joy[0] = joy[1] = 0; update_title(0); return 0; }   /* F5 */
        if (w == 0x21) { c64_restore(); return 0; }                       /* Page Up = RESTORE */
        if (w == 0x77) { paused ^= 1; update_title(0); return 0; }       /* F8 */
        if (w == 0x75) { swap_media(); return 0; }                        /* F6 next disk */
        if (w == 0x76) { cycle_view(); return 0; }                        /* F7 screen size */
        if (w == 0x78) { turbo_key = 1; return 0; }                       /* F9 hold = fast forward */
        if (w == 0x7B) { start_machine(); return 0; }                     /* F12 reset */
        set_key(w, 1); return 0;
    case WM_KEYUP:
        if (w == 0x78) { turbo_key = 0; return 0; }
        set_key(w, 0); return 0;
    }
    return DefWindowProcA(h, m, w, l);
}

static void queue_audio(const int16_t *s, int n) {
    if (!wo || n <= 0) return;
    WAVEHDR *hd = &wh[wcur];
    if ((hd->dwFlags & WHDR_PREPARED) && !(hd->dwFlags & WHDR_DONE)) return;   /* device behind: drop */
    if (n > 2048) n = 2048;
    memcpy(wbuf[wcur], s, (size_t)n * 4);
    hd->lpData = (char *)wbuf[wcur]; hd->dwBufferLength = (DWORD)(n * 4);
    if (!(hd->dwFlags & WHDR_PREPARED)) waveOutPrepareHeader(wo, hd, sizeof(WAVEHDR));
    hd->dwFlags &= ~(DWORD)WHDR_DONE;
    waveOutWrite(wo, hd, sizeof(WAVEHDR));
    wcur = (wcur + 1) % NBUF;
}

void runner_main(GameCfg *g) {
    game = g;
    HINSTANCE inst = GetModuleHandleA(0);
    SetProcessDPIAware();
    timeBeginPeriod(1);
    QueryPerformanceFrequency(&qpf);
    HMODULE xl = LoadLibraryA("xinput1_4.dll");
    if (!xl) xl = LoadLibraryA("xinput9_1_0.dll");
    if (xl) xinput = (XInputGetStateFn)GetProcAddress(xl, "XInputGetState");
    pad_set_map(g->buttons);
    port = g->joyport == 1 ? 1 : 2;
    /* remember the screen size in <game>.cfg next to the .exe */
    GetModuleFileNameA(0, cfg_path, sizeof cfg_path - 8);
    { char *dot = strrchr(cfg_path, '.'), *sl = strrchr(cfg_path, '\\'); if (dot && (!sl || dot > sl)) *dot = 0; strcat(cfg_path, ".cfg"); }
    strcpy(sav_path, cfg_path); strcpy(sav_path + strlen(sav_path) - 4, ".sav");   /* <game>.sav: files the game saves */
    screen_load(cfg_path);
    WNDCLASSEXA wc; memset(&wc, 0, sizeof wc);
    wc.cbSize = sizeof wc; wc.style = 3; wc.lpfnWndProc = wndproc; wc.hInstance = inst;
    wc.hIcon = LoadIconA(inst, (const char *)1); if (!wc.hIcon) wc.hIcon = LoadIconA(0, (const char *)32512);
    wc.hCursor = LoadCursorA(0, (const char *)32512); wc.lpszClassName = "C64RecompGame";
    RegisterClassExA(&wc);
    int sh = GetSystemMetrics(1), wh_ = sh * 3 / 4;
    if (wh_ < 300) wh_ = FB_H;
    RECT r = {0, 0, wh_ * FB_W / FB_H, wh_};
    AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, 0);
    hwnd = CreateWindowExA(0, "C64RecompGame", g->title, WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                           CW_USEDEFAULT, CW_USEDEFAULT, r.right - r.left, r.bottom - r.top, 0, 0, inst, 0);
    ShowWindow(hwnd, 1);
    WAVEFORMATEX wf = {1, 2, AUDIO_RATE, AUDIO_RATE * 4, 4, 16, 0};
    if (waveOutOpen(&wo, 0xFFFFFFFFu, &wf, 0, 0, 0) != 0) wo = 0;
    static int16_t silence[900 * 2];
    for (int i = 0; i < 3; i++) queue_audio(silence, 882);
    blocks_init();
    start_machine();
    update_title(0);
    osd(xinput ? "F7 OR BACK + RB: SCREEN SIZE" : "F7: SCREEN SIZE");
    QueryPerformanceCounter(&next_tick);
    static int16_t au[2048 * 2];
    while (!quit_flag) {
        MSG msg;
        while (PeekMessageA(&msg, 0, 0, 0, PM_REMOVE)) { TranslateMessage(&msg); DispatchMessageA(&msg); }
        if (quit_flag) break;
        poll_pad();
        pad_tick();
        if (!paused) {
            /* disks load at once; typing the start command is sped up, and so are
               a game's own fast loaders (while the 1541's motor runs) */
            int extra = (c64_typing() ? 8 : 0) + (turbo_key ? 6 : 0) + (drive_busy() ? 4 : 0);
            for (int i = 0; i < extra; i++) c64_run_frame(0, 0);
            int n = c64_run_frame(au, 2048);
            if (iec_drive_code == 1) { iec_drive_code = 2; osd("NEEDS A 1541 DRIVE"); osd_timer = 500; }
            if (!extra) queue_audio(au, n);
        }
        if (!paused) screen_update_crop();
        draw_osd();
        blit();
        int64_t now, frame = qpf * CYC_PER_FRAME / CPU_HZ;   /* PAL: 50.12 frames a second */
        QueryPerformanceCounter(&now);
        next_tick += frame;
        if (now - next_tick > frame * 5 || next_tick - now > frame * 5) next_tick = now;
        for (;;) {
            QueryPerformanceCounter(&now);
            int64_t left = next_tick - now;
            if (left <= 0) break;
            int ms = (int)(left * 1000 / qpf);
            Sleep(ms > 1 ? (DWORD)(ms - 1) : 0);
        }
    }
    if (wo) waveOutReset(wo);
    ExitProcess(0);
}
