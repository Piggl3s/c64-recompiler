/* C64 Recompiler builder GUI: drop a .d64/.prg, trace it, emit C,
   compile with clang + lld-link, and write a standalone game .exe. */
#include "win32api.h"
#include "c64.h"
#include "recomp.h"
#include "build_core.h"
#include "embedded.h"
#include "imgutil.h"
#include <string.h>
#include <stdlib.h>
#include <stdio.h>

enum { ID_OPEN = 101, ID_BUILD, ID_PLAY, ID_FOLDER, ID_PATH, ID_CMD, ID_TITLE, ID_MINUTES, ID_LOG, ID_STATUS, ID_BUILD_NX, ID_BUTTONS, ID_INFO, ID_TARGET, ID_ICON_PATH, ID_ICON_PICK, ID_ICON_DEFAULT, ID_ICON_MODE, ID_ROMS, ID_ROMS_ORIG, ID_ROMS_OPEN, ID_PORT };
#define WM_LOG (WM_APP + 1)
#define WM_DONE (WM_APP + 2)

static HWND hwnd, h_path, h_cmd, h_title, h_min, h_log, h_build, h_play, h_open, h_folder, h_buttons, h_info, h_pop, h_target, h_btn_label, h_icon_path, h_icon_mode, h_roms, h_port;
#include "padmap.h"
static int target;   /* 0 = Windows .exe, 1 = Switch .nro */
static void icon_clear(void);
static void icon_auto(const char *img, const char *title);
static Img build_icon;   /* copy of the 256x256 icon taken when Build is pressed */
static char btn_text[2][256] = {"A=FIRE B=SPACE X=RETURN Y=F1 LB=F3 RB=F5 LT=Y RT=N START=RUNSTOP BACK=DISK",
                                "A=FIRE B=SPACE X=RETURN Y=F1 L=F3 R=F5 ZL=Y ZR=N PLUS=RUNSTOP MINUS=DISK"};
static char nx_buttons[256];
static DWORD build_switch(int minutes);
static GameCfg cfg;
static char img_path[1024], out_path[1024];
static int busy;

static void ui_log(const char *s) {
    size_t n = strlen(s);
    char *c = (char *)malloc(n + 3);
    memcpy(c, s, n); c[n] = '\r'; c[n + 1] = '\n'; c[n + 2] = 0;
    PostMessageA(hwnd, WM_LOG, 0, (LPARAM)c);
}
static void ui_logf(const char *fmt, const char *a) { char b[1400]; snprintf(b, sizeof b, fmt, a); ui_log(b); }

static int read_file(const char *path, uint8_t **data, size_t *len) {
    HANDLE h = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING, 0, 0);
    if (h == INVALID_HANDLE) return 0;
    DWORD sz = GetFileSize(h, 0), rd;
    uint8_t *b = (uint8_t *)malloc(sz ? sz : 1);
    ReadFile(h, b, sz, &rd, 0);
    CloseHandle(h);
    if (rd != sz) { free(b); return 0; }
    *data = b; *len = sz;
    return 1;
}
static int write_file(const char *path, const void *data, size_t len) {
    HANDLE h = CreateFileA(path, GENERIC_WRITE, 0, 0, CREATE_ALWAYS, 0x80, 0);
    if (h == INVALID_HANDLE) return 0;
    DWORD w; WriteFile(h, data, (DWORD)len, &w, 0);
    CloseHandle(h);
    return w == len;
}
static int append_file(const char *path, const void *data, size_t len) {
    HANDLE h = CreateFileA(path, GENERIC_WRITE, 0, 0, OPEN_EXISTING, 0x80, 0);
    if (h == INVALID_HANDLE) return 0;
    SetFilePointer(h, 0, 0, FILE_END);
    DWORD w; WriteFile(h, data, (DWORD)len, &w, 0);
    CloseHandle(h);
    return w == len;
}
static int exists(const char *p) { return GetFileAttributesA(p) != INVALID_FILE_ATTRIBUTES; }

/* --- multi-disk: find "(Disk 2 of 2)" / "(Side B)" siblings of a file --- */
static int find_siblings(const char *path, char out[][1024], int max) {
    int n = 0;
    const char *p;
    for (p = path; *p; p++) {
        /* "Disk 1 of 2" / "Disc 1 of 2" */
        if ((!strncmp(p, "Disk ", 5) || !strncmp(p, "Disc ", 5) || !strncmp(p, "disk ", 5) || !strncmp(p, "disc ", 5)) &&
            p[5] >= '1' && p[5] <= '9' && !strncmp(p + 6, " of ", 4) && p[10] >= '1' && p[10] <= '9') {
            int total = p[10] - '0';
            for (int k = 1; k <= total && n < max; k++) {
                strcpy(out[n], path); out[n][(p - path) + 5] = (char)('0' + k);
                if (exists(out[n])) n++;
            }
            return n;
        }
        /* "Side A" / "Side 1" */
        if ((!strncmp(p, "Side ", 5) || !strncmp(p, "side ", 5)) && ((p[5] >= 'A' && p[5] <= 'D') || (p[5] >= '1' && p[5] <= '4')) &&
            (p[6] == ')' || p[6] == ']' || p[6] == ' ' || p[6] == '.' || p[6] == 0)) {
            char first = (p[5] >= 'A') ? 'A' : '1';
            for (int k = 0; k < 4 && n < max; k++) {
                strcpy(out[n], path); out[n][(p - path) + 5] = (char)(first + k);
                if (exists(out[n])) n++;
            }
            return n;
        }
    }
    strcpy(out[0], path);
    return 1;
}

static void clean_title(const char *path, char *title, size_t cap) {
    const char *base = strrchr(path, '\\'); base = base ? base + 1 : path;
    size_t k = 0;
    for (const char *c = base; *c && k + 1 < cap; c++) {
        if (*c == '(' || *c == '[') break;       /* TOSEC tags: (1990)(Publisher)(Disk 1 of 2)[cr] */
        title[k++] = (*c == '_') ? ' ' : *c;
    }
    title[k] = 0;
    char *dot = strrchr(title, '.'); if (dot && !strchr(base, '(')) *dot = 0;
    while (k && (title[k - 1] == ' ' || title[k - 1] == '.')) title[--k] = 0;
    if (!title[0]) strcpy(title, "C64 game");
}

/* ---------------- ROMs ---------------- */
/* The free MEGA65 Open ROMs are built in. Original Commodore ROMs (KERNAL,
   BASIC, character set) are used when the user points at them, or found in
   a VICE folder; the choice is remembered in an .ini next to the tool. */
static uint8_t orig_rom[3][8192];
static uint8_t drive_rom[16384];        /* the 1541's DOS, for games with their own fast loaders */
static int have_orig, use_orig, have_drive;
static char drive_path[1400];
static char orig_dir[1024], ini_path[1024];
static int read_exact(const char *path, uint8_t *out, size_t want) {
    uint8_t *d; size_t n;
    if (!read_file(path, &d, &n)) return 0;
    int ok = n == want;
    if (ok) memcpy(out, d, want);
    free(d);
    return ok;
}
/* find one ROM in a folder: known names first, then anything starting with the stem and the right size */
static int find_rom(const char *dir, const char *const *names, const char *stem, size_t size, uint8_t *out) {
    char p[1400];
    for (int i = 0; names[i]; i++) { snprintf(p, sizeof p, "%s\\%s", dir, names[i]); if (read_exact(p, out, size)) return 1; }
    WIN32_FIND_DATAA fd;
    snprintf(p, sizeof p, "%s\\%s*", dir, stem);
    HANDLE h = FindFirstFileA(p, &fd);
    if (h == INVALID_HANDLE) return 0;
    int ok = 0;
    do {
        if (fd.nFileSizeLow == size && !fd.nFileSizeHigh) {
            snprintf(p, sizeof p, "%s\\%s", dir, fd.cFileName);
            if (read_exact(p, out, size)) { ok = 1; break; }
        }
    } while (FindNextFileA(h, &fd));
    FindClose(h);
    return ok;
}
static int load_orig_roms(const char *dir) {
    static const char *const kn[] = {"kernal-901227-03.bin", "kernal.901227-03.bin", "kernal", "kernal.rom", "kernal.bin", 0};
    static const char *const bn[] = {"basic-901226-01.bin", "basic.901226-01.bin", "basic", "basic.rom", "basic.bin", 0};
    static const char *const cn[] = {"chargen-901225-01.bin", "characters.901225-01.bin", "chargen", "chargen.rom", "chargen.bin", "char.rom", 0};
    static uint8_t t[3][8192];
    if (!find_rom(dir, kn, "kernal", 8192, t[0]) || !find_rom(dir, bn, "basic", 8192, t[1]) ||
        (!find_rom(dir, cn, "chargen", 4096, t[2]) && !find_rom(dir, cn, "char", 4096, t[2]))) return 0;
    memcpy(orig_rom, t, sizeof t);
    strcpy(orig_dir, dir);
    have_orig = 1;
    /* the 1541 drive ROM: in the same folder, or VICE's DRIVES folder next to it */
    static const char *const dn[] = {"dos1541-325302-01+901229-05.bin", "dos1541ii-251968-03.bin", "dos1541", "dos1541.bin", "1541.rom", "dos1541.rom", "1541-ii.rom", 0};
    char dd[1100]; strcpy(dd, dir);
    char *sl = strrchr(dd, '\\');
    have_drive = find_rom(dir, dn, "dos1541", 16384, drive_rom);
    if (have_drive) snprintf(drive_path, sizeof drive_path, "%s", dir);
    else if (sl) {
        strcpy(sl + 1, "DRIVES");
        have_drive = find_rom(dd, dn, "dos1541", 16384, drive_rom);
        if (have_drive) snprintf(drive_path, sizeof drive_path, "%s", dd);
    }
    return 1;
}
static void log_drive(void) {
    if (!use_orig) return;
    if (have_drive) ui_logf("Found the 1541 drive ROM in %s: games with their own fast loaders get a real (emulated) 1541.", drive_path);
    else ui_log("No 1541 drive ROM found (VICE keeps it in its DRIVES folder): games with their own fast loaders won't load.");
}
static void show_roms(void) {
    char t[1200];
    if (use_orig) snprintf(t, sizeof t, "Original Commodore ROMs from %s%s", orig_dir, have_drive ? " (+ 1541 drive)" : "");
    else snprintf(t, sizeof t, "Open ROMs (free, built in)%s", have_orig ? "" : " - use originals for best compatibility");
    SetWindowTextA(h_roms, t);
}
static void set_rom_choice(int orig) {
    use_orig = orig && have_orig;
    show_roms();
    WritePrivateProfileStringA("roms", "use_original", use_orig ? "1" : "0", ini_path);
    if (have_orig) WritePrivateProfileStringA("roms", "folder", orig_dir, ini_path);
}
/* look for a VICE install (its C64 folder holds the original ROMs) */
static int find_vice(void) {
    const char *roots[] = {"C:\\", "C:\\Program Files\\", "C:\\Program Files (x86)\\", "D:\\", 0};
    for (int r = 0; roots[r]; r++) {
        char pat[512]; snprintf(pat, sizeof pat, "%s*VICE*", roots[r]);
        WIN32_FIND_DATAA fd;
        HANDLE h = FindFirstFileA(pat, &fd);
        if (h == INVALID_HANDLE) continue;
        do {
            if (!(fd.dwFileAttributes & 0x10)) continue;
            char d[1024]; snprintf(d, sizeof d, "%s%s\\C64", roots[r], fd.cFileName);
            if (load_orig_roms(d)) { FindClose(h); return 1; }
            snprintf(d, sizeof d, "%s%s\\data\\C64", roots[r], fd.cFileName);
            if (load_orig_roms(d)) { FindClose(h); return 1; }
        } while (FindNextFileA(h, &fd));
        FindClose(h);
    }
    return 0;
}
static void roms_startup(void) {
    GetModuleFileNameA(0, ini_path, sizeof ini_path - 8);
    char *dot = strrchr(ini_path, '.'), *sl = strrchr(ini_path, '\\');
    if (dot && (!sl || dot > sl)) *dot = 0;
    strcat(ini_path, ".ini");
    char dir[1024] = "", uo[8] = "";
    GetPrivateProfileStringA("roms", "folder", "", dir, sizeof dir, ini_path);
    GetPrivateProfileStringA("roms", "use_original", "", uo, sizeof uo, ini_path);
    if (dir[0] && load_orig_roms(dir)) {
        use_orig = uo[0] != '0';
        if (use_orig) ui_logf("Using the original C64 ROMs from %s", orig_dir);
    } else if (find_vice()) {
        use_orig = 1;
        ui_logf("Found VICE: using its original C64 ROMs from %s", orig_dir);
        set_rom_choice(1);
    }
    if (!use_orig) ui_log("Using the free Open ROMs. For best compatibility point the tool at original C64 ROMs (Original ROMs... button).");
    log_drive();
    show_roms();
}
static void choose_orig_roms(void) {
    char file[1024] = "";
    OPENFILENAMEA o; memset(&o, 0, sizeof o);
    o.lStructSize = sizeof o; o.hwndOwner = hwnd;
    o.lpstrFilter = "C64 KERNAL ROM (in the folder with BASIC and CHARGEN)\0kernal*;*.bin;*.rom\0All files\0*.*\0";
    o.lpstrTitle = "Pick the C64 KERNAL ROM file (BASIC and CHARGEN must be in the same folder)";
    o.lpstrFile = file; o.nMaxFile = sizeof file; o.Flags = 0x1000 | 0x800;
    if (!GetOpenFileNameA(&o)) return;
    char *sl = strrchr(file, '\\'); if (sl) *sl = 0;
    if (load_orig_roms(file)) { set_rom_choice(1); ui_logf("Using the original C64 ROMs from %s", orig_dir); log_drive(); }
    else ui_logf("Could not find KERNAL (8 KB), BASIC (8 KB) and CHARGEN (4 KB) ROM files in %s", file);
}
static void apply_roms(GameCfg *g) {
    if (use_orig) {
        g->rom[0] = orig_rom[0]; g->rom[1] = orig_rom[1]; g->rom[2] = orig_rom[2];
        g->drive_rom = have_drive ? drive_rom : 0;
        snprintf(g->rom_name, sizeof g->rom_name, "Original Commodore ROMs");
    } else {
        g->rom[0] = (uint8_t *)rom_open_kernal; g->rom[1] = (uint8_t *)rom_open_basic; g->rom[2] = (uint8_t *)rom_open_char;
        g->drive_rom = 0;                   /* no Commodore code in a game built with the Open ROMs */
        snprintf(g->rom_name, sizeof g->rom_name, "Open ROMs");
    }
}

static void load_images(char paths[][1024], int count) {
    static char list[MAX_MEDIA][1024];
    int n = 0;
    if (count == 1) n = find_siblings(paths[0], list, MAX_MEDIA);
    else {
        for (int i = 0; i < count && i < MAX_MEDIA; i++) strcpy(list[n++], paths[i]);
        for (int i = 0; i < n; i++)            /* sort by name: Disk 1 before Disk 2 */
            for (int j = i + 1; j < n; j++)
                if (strcmp(list[j], list[i]) < 0) { char t[1024]; strcpy(t, list[i]); strcpy(list[i], list[j]); strcpy(list[j], t); }
    }
    GameCfg ng; memset(&ng, 0, sizeof ng);
    for (int i = 0; i < n; i++) {
        uint8_t *d; size_t len;
        if (!read_file(list[i], &d, &len)) { ui_logf("Could not read %s", list[i]); return; }
        int m = detect_media(d, len);
        if (m == MEDIA_NONE) { free(d); ui_logf("Not a C64 .d64 disk image, .t64 tape image or .prg program: %s", list[i]); return; }
        if (i && m != ng.media) { free(d); ui_log("All files of one game must be the same kind (all .d64 disks)."); return; }
        ng.media = m; ng.img[i] = d; ng.img_len[i] = len; ng.nimg = i + 1;
    }
    if (!n) return;
    for (int i = 0; i < cfg.nimg; i++) free(cfg.img[i]);
    cfg = ng;
    strcpy(img_path, list[0]);
    char shown_path[1100];
    if (n > 1) snprintf(shown_path, sizeof shown_path, "%s  (+%d more)", list[0], n - 1);
    else strcpy(shown_path, list[0]);
    SetWindowTextA(h_path, shown_path);
    char cmd[256]; detect_command(cfg.media, cfg.img[0], cfg.img_len[0], cmd, sizeof cmd);
    char shown[300]; int k = 0;
    for (const char *c = cmd; *c && k < 290; c++) { if (*c == '\n') { shown[k++] = '\\'; shown[k++] = 'n'; } else shown[k++] = *c; }
    shown[k] = 0;
    SetWindowTextA(h_cmd, shown);
    char title[128]; clean_title(list[0], title, sizeof title);
    SetWindowTextA(h_title, title);
    icon_clear();
    icon_auto(list[0], title);
    ui_log("----");
    for (int i = 0; i < n; i++) {
        char line[1200]; snprintf(line, sizeof line, "%s %d: %s", cfg.media == MEDIA_D64 ? "Disk" : cfg.media == MEDIA_T64 ? "Tape" : "Program", i + 1, list[i]);
        ui_log(line);
        if (cfg.media == MEDIA_D64 || cfg.media == MEDIA_T64) {
            static char names[64][40];
            d64_eject_all();
            if (cfg.media == MEDIA_T64) t64_set(cfg.img[i], cfg.img_len[i]); else d64_add(cfg.img[i], cfg.img_len[i]);
            int c = d64_directory(names, 64);
            d64_eject_all();
            for (int j = 0; j < c && j < 12; j++) { char fl[80]; snprintf(fl, sizeof fl, "    %s", names[j]); ui_log(fl); }
            if (c > 12) ui_log("    ...");
            if (!c) ui_log("    (no files in the directory)");
        }
    }
    if (n > 1) ui_log("Multi-disk game: F6 (or the DISK button) swaps disks when the game asks for the next one.");
    EnableWindow(h_build, 1); EnableWindow(h_play, 1);
}
static void load_image(const char *path) {
    static char one[1][1024];
    strcpy(one[0], path);
    load_images(one, 1);
}

static void gather_cfg(void) {
    char shown[300]; GetWindowTextA(h_cmd, shown, sizeof shown);
    int k = 0;
    for (const char *p = shown; *p && k < 250; p++) {
        if (p[0] == '\\' && p[1] == 'n') { cfg.cmd[k++] = '\n'; p++; }
        else cfg.cmd[k++] = *p;
    }
    cfg.cmd[k] = 0;
    GetWindowTextA(h_title, cfg.title, sizeof cfg.title);
    if (!cfg.title[0]) strcpy(cfg.title, "C64 game");
    GetWindowTextA(h_buttons, cfg.buttons, sizeof cfg.buttons);
    cfg.joyport = SendMessageA(h_port, 0x0147 /* CB_GETCURSEL */, 0, 0) == 1 ? 1 : 2;
    apply_roms(&cfg);
}

static void make_out_path(char *out, const char *ext_tag) {
    strcpy(out, img_path);
    char *sl = strrchr(out, '\\');
    char *name = sl ? sl + 1 : out;
    size_t k = 0;
    for (const char *c = cfg.title; *c && k < 120; c++)
        name[k++] = (strchr("\\/:*?\"<>|", *c)) ? '_' : *c;
    name[k] = 0;
    strcat(out, ext_tag);
}

/* run a process, wait, return exit code; output goes to logpath */
static int run_cmd(char *cmdline, const char *cwd, const char *logpath, HANDLE *proc_out) {
    SECURITY_ATTRIBUTES sa = {sizeof sa, 0, 1};
    HANDLE lf = CreateFileA(logpath, GENERIC_WRITE, FILE_SHARE_READ, &sa, CREATE_ALWAYS, 0x80, 0);
    STARTUPINFOA si; memset(&si, 0, sizeof si);
    si.cb = sizeof si; si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW; si.wShowWindow = 0;
    si.hStdOutput = lf; si.hStdError = lf; si.hStdInput = 0;
    PROCESS_INFORMATION pi;
    BOOL ok = CreateProcessA(0, cmdline, 0, 0, 1, CREATE_NO_WINDOW, 0, cwd, &si, &pi);
    if (lf != INVALID_HANDLE) CloseHandle(lf);
    if (!ok) return -1;
    CloseHandle(pi.hThread);
    if (proc_out) { *proc_out = pi.hProcess; return 0; }
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 1; GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess);
    return (int)code;
}
static void show_log_file(const char *p) {
    uint8_t *d; size_t n;
    if (!read_file(p, &d, &n)) return;
    if (n > 3000) n = 3000;
    char *s = (char *)malloc(n + 1); memcpy(s, d, n); s[n] = 0;
    ui_log(s); free(s); free(d);
}

/* Find clang.exe and lld-link.exe. An official LLVM install is preferred:
   other programs sometimes put a clang on PATH that has no lld-link. */
static int dir_has_llvm(const char *dir, char *clang, char *lld) {
    snprintf(clang, 1024, "%s\\clang.exe", dir);
    snprintf(lld, 1024, "%s\\lld-link.exe", dir);
    return exists(clang) && exists(lld);
}
static int find_llvm(char *clang, char *lld) {
    char env[512], dir[1024];
    const char *vars[] = {"ProgramFiles", "ProgramW6432", "ProgramFiles(x86)", 0};
    for (int i = 0; vars[i]; i++)
        if (GetEnvironmentVariableA(vars[i], env, sizeof env)) {
            snprintf(dir, sizeof dir, "%s\\LLVM\\bin", env);
            if (dir_has_llvm(dir, clang, lld)) return 1;
        }
    const char *fixed[] = {"C:\\Program Files\\LLVM\\bin", "C:\\Program Files (x86)\\LLVM\\bin", 0};
    for (int i = 0; fixed[i]; i++) if (dir_has_llvm(fixed[i], clang, lld)) return 1;
    if (GetEnvironmentVariableA("LOCALAPPDATA", env, sizeof env)) {
        snprintf(dir, sizeof dir, "%s\\Programs\\LLVM\\bin", env);
        if (dir_has_llvm(dir, clang, lld)) return 1;
    }
    /* clang on PATH: its own lld-link, or any lld-link on PATH */
    char *fp, pc[1024], pl[1024];
    int has_c = SearchPathA(0, "clang.exe", 0, 1024, pc, &fp) != 0;
    int has_l = SearchPathA(0, "lld-link.exe", 0, 1024, pl, &fp) != 0;
    if (has_c) {
        strcpy(dir, pc); char *sl = strrchr(dir, '\\'); if (sl) *sl = 0;
        if (dir_has_llvm(dir, clang, lld)) return 1;
        if (has_l) { strcpy(clang, pc); strcpy(lld, pl); return 1; }
    }
    return 0;
}

static int interpreter_exe(const char *out) {
    char self[1024]; GetModuleFileNameA(0, self, sizeof self);
    if (!CopyFileA(self, out, 0)) return 0;
    uint32_t pl; uint8_t *p = payload_build(&cfg, &pl);
    int ok = append_file(out, p, pl);
    free(p);
    return ok;
}

static DWORD build_thread(void *arg) {
    int minutes = (int)(intptr_t)arg & 0xFF;
    if ((int)(intptr_t)arg >> 8) return build_switch(minutes);
    char msg[1600];
    make_out_path(out_path, ".exe");
    char clang[1024], lld[1024];
    int have_clang = find_llvm(clang, lld);
    if (!have_clang) {
        ui_log("LLVM (clang.exe + lld-link.exe) not found. Looked in Program Files\\LLVM\\bin and on PATH.");
        ui_log("Install it with:  winget install LLVM.LLVM   then restart this program.");
        ui_log("Writing an interpreter-only standalone .exe instead...");
        if (build_icon.px) ui_log("(A custom icon needs LLVM, so this .exe keeps the standard icon.)");
        if (interpreter_exe(out_path)) ui_logf("Done: %s (interpreted, not recompiled)", out_path);
        else ui_log("Failed to write the .exe (is it open, or the folder read-only?)");
        PostMessageA(hwnd, WM_DONE, 0, 0);
        return 0;
    }
    ui_logf("Using %s", clang);
    ui_logf("  and %s", lld);
    snprintf(msg, sizeof msg, "Tracing: booting the C64 (%s), loading the game and playing it at random for %d minute(s) x 3 sessions...", cfg.rom_name, minutes);
    ui_log(msg);
    DWORD t0 = GetTickCount();
    int nb = trace_game(&cfg, minutes, 3, ui_log);
    snprintf(msg, sizeof msg, "Trace finished in %u s: %d code blocks (%d game RAM, %d ROM).", (GetTickCount() - t0) / 1000, nb, rc_ram_blocks, rc_rom_blocks);
    ui_log(msg);

    char tmp[1024], dir[1024];
    GetTempPathA(sizeof tmp, tmp);
    snprintf(dir, sizeof dir, "%sc64recomp_%u", tmp, GetTickCount());
    CreateDirectoryA(dir, 0);
    char sub[1100]; snprintf(sub, sizeof sub, "%s\\inc", dir); CreateDirectoryA(sub, 0);
    for (int i = 0; embedded_files[i].name; i++) {
        char p[1200]; snprintf(p, sizeof p, "%s\\%s", dir, embedded_files[i].name);
        for (char *c = p; *c; c++) if (*c == '/') *c = '\\';
        write_file(p, embedded_files[i].data, embedded_files[i].len);
    }
    if (build_icon.px) {
        size_t rl; uint8_t *res = icon_res_build(&build_icon, &rl);
        char rp[1200]; snprintf(rp, sizeof rp, "%s\\game.res", dir);
        if (res && write_file(rp, res, rl)) ui_log("Using your icon (16, 32, 48 and 256 px).");
        free(res);
    }
    int nparts = rc_emit(dir, 1200);
    if (nparts < 0) { ui_log("Could not write the generated C files."); PostMessageA(hwnd, WM_DONE, 0, 0); return 0; }
    snprintf(msg, sizeof msg, "Emitted %d C files: %d blocks after removing duplicates, in %s", nparts + 1, rc_emitted, dir);
    ui_log(msg);

    /* compile everything, a few processes at a time */
    const char *rt[] = {"c64.c", "vic.c", "cia.c", "sid.c", "d64.c", "drive1541.c", "d6502_interp.c", "m6502_core.c", "m6502_interp.c", "blocks_rt.c",
                        "win_runner.c", "win_main.c", "minicrt.c", "roms.c", "game_media.c", "osd_font.c", "padmap.c", "screen.c", "blocks_index.c", 0};
    char *units[512]; int nu = 0;
    for (int i = 0; rt[i]; i++) units[nu++] = (char *)rt[i];
    static char gen_names[400][32];
    for (int i = 0; i < nparts && i < 400; i++) { snprintf(gen_names[i], 32, "blocks_%d.c", i); units[nu++] = gen_names[i]; }
    SYSTEM_INFO si; GetSystemInfo(&si);
    int par = (int)si.dwNumberOfProcessors; if (par < 1) par = 1; if (par > 16) par = 16;
    ui_log("Compiling recompiled code with clang (this can take a minute or two)...");
    t0 = GetTickCount();
    HANDLE procs[16]; int pidx[16]; int running = 0, next = 0, failed = -1;
    while ((next < nu || running) && failed < 0) {
        while (running < par && next < nu) {
            char cl[3000], logp[1200];
            const char *opt = strncmp(units[next], "blocks_", 7) ? "-O2" : "-O1";
            snprintf(cl, sizeof cl, "\"%s\" --target=x86_64-pc-windows-msvc %s -DGAME_ONLY -ffreestanding -nostdlib -nostdinc -Iinc -I. "
                     "-fno-builtin -mno-stack-arg-probe -fno-stack-protector -w -c %s -o %s.obj", clang, opt, units[next], units[next]);
            snprintf(logp, sizeof logp, "%s\\%s.log", dir, units[next]);
            if (run_cmd(cl, dir, logp, &procs[running]) < 0) { failed = next; break; }
            pidx[running] = next; running++; next++;
        }
        if (failed >= 0 || !running) break;
        WaitForSingleObject(procs[0], INFINITE);
        DWORD code = 1; GetExitCodeProcess(procs[0], &code); CloseHandle(procs[0]);
        if (code != 0) failed = pidx[0];
        for (int i = 1; i < running; i++) { procs[i - 1] = procs[i]; pidx[i - 1] = pidx[i]; }
        running--;
    }
    for (int i = 0; i < running; i++) { WaitForSingleObject(procs[i], INFINITE); CloseHandle(procs[i]); }
    if (failed >= 0) {
        ui_logf("Compiling %s failed:", units[failed]);
        char logp[1200]; snprintf(logp, sizeof logp, "%s\\%s.log", dir, units[failed]); show_log_file(logp);
        ui_log("Writing an interpreter-only .exe instead...");
        if (interpreter_exe(out_path)) ui_logf("Done: %s (interpreted)", out_path);
        PostMessageA(hwnd, WM_DONE, 0, 0);
        return 0;
    }
    snprintf(msg, sizeof msg, "Compiled %d files in %u s. Linking...", nu, (GetTickCount() - t0) / 1000);
    ui_log(msg);
    {
        static char cl[60000];
        int o = snprintf(cl, sizeof cl, "\"%s\" /nologo /subsystem:windows /entry:entry /nodefaultlib /out:\"%s\"", lld, out_path);
        for (int i = 0; i < nu && o < (int)sizeof cl - 64; i++) o += snprintf(cl + o, sizeof cl - (size_t)o, " %s.obj", units[i]);
        snprintf(cl + o, sizeof cl - (size_t)o, " kernel32.lib user32.lib gdi32.lib winmm.lib game.res");
        char logp[1200]; snprintf(logp, sizeof logp, "%s\\link.log", dir);
        if (run_cmd(cl, dir, logp, 0) != 0) {
            ui_log("Linking failed:"); show_log_file(logp);
            PostMessageA(hwnd, WM_DONE, 0, 0); return 0;
        }
    }
    uint32_t pl; uint8_t *p = payload_build(&cfg, &pl);
    int ok = append_file(out_path, p, pl);
    free(p);
    if (ok) {
        ui_logf("Done: %s", out_path);
        snprintf(msg, sizeof msg, "  %d recompiled blocks; anything else runs on the built-in interpreter.", rc_emitted);
        ui_log(msg);
    } else ui_log("Could not write the game data into the .exe.");
    PostMessageA(hwnd, WM_DONE, 1, 0);
    return 0;
}

/* ---------------- Nintendo Switch target ---------------- */
static void to_msys_path(const char *win, char *out, size_t cap) {
    /* C:\Users\x y -> /c/Users/x y  (quoted by the caller) */
    size_t k = 0;
    if (win[0] && win[1] == ':') { out[k++] = '/'; out[k++] = (char)(win[0] | 0x20); win += 2; }
    for (; *win && k + 5 < cap; win++) {
        if (*win == '\\') out[k++] = '/';
        else if (*win == '\'') { memcpy(out + k, "'\\''", 4); k += 4; }
        else out[k++] = *win;
    }
    out[k] = 0;
}
static int find_devkitpro(char *root) {
    const char *cands[] = {"C:\\devkitPro", "D:\\devkitPro", 0};
    for (int i = 0; cands[i]; i++) {
        char p[1024]; snprintf(p, sizeof p, "%s\\msys2\\usr\\bin\\bash.exe", cands[i]);
        if (exists(p)) { strcpy(root, cands[i]); return 1; }
    }
    return 0;
}
static DWORD build_switch(int minutes) {
    char msg[1600];
    char title[128]; size_t k = 0;
    for (const char *c = cfg.title; *c && k < 100; c++) title[k++] = strchr("\\/:*?\"<>|'", *c) ? '_' : *c;
    title[k] = 0;
    char base[1024]; strcpy(base, img_path);
    char *sl = strrchr(base, '\\'); if (sl) *sl = 0;
    char proj[1200]; snprintf(proj, sizeof proj, "%s\\%s (Switch)", base, title);
    CreateDirectoryA(proj, 0);
    char src[1300]; snprintf(src, sizeof src, "%s\\source", proj); CreateDirectoryA(src, 0);

    snprintf(msg, sizeof msg, "Tracing: booting the C64 (%s), loading the game and playing it at random for %d minute(s) x 3 sessions...", cfg.rom_name, minutes);
    ui_log(msg);
    DWORD t0 = GetTickCount();
    int nb = trace_game(&cfg, minutes, 3, ui_log);
    snprintf(msg, sizeof msg, "Trace finished in %u s: %d code blocks.", (GetTickCount() - t0) / 1000, nb);
    ui_log(msg);

    for (int i = 0; switch_files[i].name; i++) {
        char p[1500]; snprintf(p, sizeof p, "%s\\%s", proj, switch_files[i].name);
        for (char *c = p; *c; c++) if (*c == '/') *c = '\\';
        if (!strcmp(switch_files[i].name, "Makefile")) {
            /* fill in the title */
            const char *t = (const char *)switch_files[i].data; unsigned n = switch_files[i].len;
            char *o = (char *)malloc(n + 256); unsigned oi = 0;
            for (unsigned j = 0; j < n; j++) {
                if (j + 7 <= n && !memcmp(t + j, "@TITLE@", 7)) { for (const char *c = title; *c; c++) o[oi++] = *c; j += 6; }
                else o[oi++] = t[j];
            }
            write_file(p, o, oi); free(o);
        } else write_file(p, switch_files[i].data, switch_files[i].len);
    }
    if (build_icon.px) {
        size_t jl; uint8_t *jpg = jpeg_encode(&build_icon, 92, &jl);
        char jp[1500]; snprintf(jp, sizeof jp, "%s\\icon.jpg", proj);
        if (jpg && write_file(jp, jpg, jl)) ui_log("Using your icon (256x256 JPEG for the homebrew menu).");
        free(jpg);
    }
    int nparts = rc_emit(src, 1200);
    char gd[1500]; snprintf(gd, sizeof gd, "%s\\game_data.c", src);
    if (nparts < 0 || !write_game_data_c(&cfg, nx_buttons, gd)) { ui_log("Could not write the Switch project files."); PostMessageA(hwnd, WM_DONE, 0, 0); return 0; }
    snprintf(msg, sizeof msg, "Wrote the Switch project (%d recompiled blocks) to:", rc_emitted); ui_log(msg);
    ui_log(proj);

    char dkp[1024];
    if (!find_devkitpro(dkp)) {
        ui_log("devkitPro not found (looked for C:\\devkitPro). Install it with Switch Development ticked, then in");
        ui_log("the devkitPro MSYS2 window run:  pacman -S switch-dev switch-sdl2   and build again.");
        ui_log("(You can also build the project later yourself: open devkitPro MSYS2, cd to the folder, run make.)");
        PostMessageA(hwnd, WM_DONE, 1, 0); return 0;
    }
    char chk[1200];
    snprintf(chk, sizeof chk, "%s\\portlibs\\switch\\lib\\libSDL2.a", dkp);
    if (!exists(chk)) {
        ui_log("devkitPro is installed but SDL2 for Switch is missing. Open devkitPro MSYS2 and run:");
        ui_log("    pacman -S switch-dev switch-sdl2");
        ui_log("then press Build again (with Nintendo Switch selected).");
        PostMessageA(hwnd, WM_DONE, 1, 0); return 0;
    }
    SYSTEM_INFO si; GetSystemInfo(&si);
    int jobs = (int)si.dwNumberOfProcessors; if (jobs < 1) jobs = 1; if (jobs > 16) jobs = 16;
    char mp[1500]; to_msys_path(proj, mp, sizeof mp);
    static char cl[4000];
    snprintf(cl, sizeof cl, "\"%s\\msys2\\usr\\bin\\bash.exe\" -lc \"cd '%s' && make -j%d\"", dkp, mp, jobs);
    char logp[1500]; snprintf(logp, sizeof logp, "%s\\build.log", proj);
    ui_log("Compiling for Switch with devkitPro (this can take a minute or two)...");
    t0 = GetTickCount();
    int rc = run_cmd(cl, proj, logp, 0);
    if (rc != 0) {
        snprintf(msg, sizeof msg, "The Switch build failed (exit code %d). Last part of build.log:", rc); ui_log(msg);
        show_log_file(logp);
        PostMessageA(hwnd, WM_DONE, 1, 0); return 0;
    }
    char nro_src[1500], nro_dst[1500];
    snprintf(nro_src, sizeof nro_src, "%s\\game.nro", proj);
    snprintf(nro_dst, sizeof nro_dst, "%s\\%s.nro", base, title);
    strcpy(out_path, nro_dst);
    if (CopyFileA(nro_src, nro_dst, 0)) {
        snprintf(msg, sizeof msg, "Built in %u s. Done: %s", (GetTickCount() - t0) / 1000, nro_dst); ui_log(msg);
        ui_log("Copy it to /switch/ on the SD card and start it from the homebrew menu. PLUS + MINUS quits.");
    } else ui_log("Built, but could not copy game.nro next to the disk image.");
    PostMessageA(hwnd, WM_DONE, 1, 0);
    return 0;
}

static void play_now(void) {
    char out[1024], tmp[1024];
    GetTempPathA(sizeof tmp, tmp);
    snprintf(out, sizeof out, "%sc64recomp_play_%u.exe", tmp, GetTickCount());
    gather_cfg();
    if (!interpreter_exe(out)) { ui_log("Could not create a test copy."); return; }
    ShellExecuteA(hwnd, "open", out, 0, 0, 1);
    ui_log("Started a test run (interpreted). Check the start command works before building.");
}

/* ---------------- controller help ("?" next to the buttons box) ---------------- */
static void nx_describe(const char *v, char *out, size_t cap) {
    if (!pad_name_known(v)) { snprintf(out, cap, "?? not recognised, does nothing"); return; }
    for (int i = 0; pad_names[i].name; i++) if (!strcmp(v, pad_names[i].name)) { snprintf(out, cap, "%s", pad_names[i].desc); return; }
    snprintf(out, cap, "%s key", v);
}
static char pop_text[4096];
static int pop_lines, pop_cols;
static void build_pop_text(void) {
    char spec[256]; GetWindowTextA(h_buttons, spec, sizeof spec);
    char val[PB_COUNT][16];
    memset(val, 0, sizeof val);
    pad_parse(spec, 0, val);
    const char **bn = target ? pad_switch_names : pad_xbox_names;
    const char *mod = target ? "MINUS" : "BACK", *start = target ? "PLUS" : "START";
    size_t k = 0;
    #define P(...) k += (size_t)snprintf(pop_text + k, sizeof pop_text - k, __VA_ARGS__)
    if (target) P(" Nintendo Switch controls (from the buttons box)\r\n\r\n");
    else P(" Windows .exe: Xbox-style (XInput) controller\r\n\r\n");
    for (int b = 0; b < PB_COUNT; b++) {
        char d[64]; nx_describe(val[b], d, sizeof d);
        char lab[16]; snprintf(lab, sizeof lab, "%s%s", bn[b], b >= PB_UP ? "*" : "");
        P("   %-7s %-10s %s\r\n", lab, val[b], d);
    }
    P("   * the left stick works as the d-pad too\r\n\r\n");
    P(" Always:\r\n");
    char c1[32], c2[32];
    snprintf(c1, sizeof c1, "%s + %s or %s", mod, bn[PB_R], bn[PB_L]);
    snprintf(c2, sizeof c2, "%s + %s", mod, start);
    P("   %-17s screen size: full / zoom / stretch\r\n", c1);
    P("   %-17s quit%s\r\n", c2, target ? " to the homebrew menu" : " the game");
    P("   %s alone does its job when you let go\r\n", mod);
    P("   The joystick (FIRE, the d-pad) is in the port chosen above\r\n");
    if (!target) {
        P("   A second pad drives the other joystick port\r\n\r\n");
        P(" Keyboard: PC keys = C64 keys (Esc = RUN/STOP, Tab = CTRL, Ctrl = C=,\r\n");
        P("   PgUp = RESTORE, F1-F4 = f1/f3/f5/f7), F5 arrows + right Ctrl as joystick,\r\n");
        P("   F10 swap joystick port, F6 next disk, F7 screen size, F8 pause,\r\n");
        P("   F9 (hold) fast, F11 full screen, F12 reset\r\n");
    }
    P("\r\n Names you can use (e.g. A=FIRE X=Q %s=F7):\r\n", bn[PB_R]);
    P("   FIRE JUP JDOWN JLEFT JRIGHT  (joystick)   PORT (swap port 1/2)\r\n");
    P("   SPACE RETURN RUNSTOP F1-F8 CUP CDOWN CLEFT CRIGHT HOME CLR DEL INST\r\n");
    P("   CTRL CBM (C=) SHIFT RSHIFT RESTORE   A-Z  0-9\r\n");
    P("   + - . : @ COMMA POUND * ; = ^ (up arrow) / LEFTARROW\r\n");
    P("   DISK  TURBO  PAUSE  SCREEN  NONE\r\n");
    P("   Buttons:");
    for (int b = 0; b < PB_COUNT; b++) P(" %s", bn[b]);
    #undef P
    pop_lines = 1; pop_cols = 0;
    int c = 0;
    for (const char *t = pop_text; *t; t++) {
        if (*t == '\n') { pop_lines++; c = 0; }
        else if (*t != '\r' && ++c > pop_cols) pop_cols = c;
    }
}
static HFONT pop_font;
static int pop_shown, pop_pinned;
static void show_pop(int show) {
    if (!show) { if (pop_shown) ShowWindow(h_pop, 0); pop_shown = 0; return; }
    build_pop_text();
    if (!pop_font) pop_font = CreateFontA(-15, 0, 0, 0, 400, 0, 0, 0, 0, 0, 0, 0, 49 /* FIXED_PITCH|FF_MODERN */, "Consolas");
    if (!h_pop) {
        h_pop = CreateWindowExA(0x8 | 0x80 | 0x08000000 /* TOPMOST TOOLWINDOW NOACTIVATE */, "STATIC", "",
                                WS_POPUP | WS_BORDER, 0, 0, 10, 10, hwnd, 0, GetModuleHandleA(0), 0);
        SendMessageA(h_pop, WM_SETFONT, (WPARAM)pop_font, 0);
    }
    SetWindowTextA(h_pop, pop_text);
    HDC dc = GetDC(h_pop);
    HGDIOBJ old = SelectObject(dc, pop_font);
    SIZE sz = {8, 16};
    GetTextExtentPoint32A(dc, "MMMMMMMMMM", 10, &sz);
    SelectObject(dc, old);
    ReleaseDC(h_pop, dc);
    int w = (int)(sz.cx * (pop_cols + 2) / 10) + 4, h = (int)sz.cy * (pop_lines + 1) + 4;
    RECT r; GetWindowRect(h_info, &r);
    int x = r.right - w, y = r.bottom + 4;
    int sw = GetSystemMetrics(0), shh = GetSystemMetrics(1);
    if (x < 0) x = 0;
    if (x + w > sw) x = sw - w;
    if (y + h > shh) y = r.top - h - 4;
    if (y < 0) y = 0;
    SetWindowPos(h_pop, 0, x, y, w, h, 0x10 /* NOACTIVATE */ | 0x40 /* SHOWWINDOW */);
    pop_shown = 1;
}
static int cursor_in(HWND w, POINT p) {
    RECT r;
    return w && GetWindowRect(w, &r) && p.x >= r.left && p.x < r.right && p.y >= r.top && p.y < r.bottom;
}
static void pop_poll(void) {
    POINT p; GetCursorPos(&p);
    int over = cursor_in(h_info, p);
    if (over && !pop_shown) show_pop(1);
    else if (pop_shown && !pop_pinned && !over && !cursor_in(h_pop, p)) show_pop(0);
}

/* ---------------- custom icon ---------------- */
/* Pictures are opened with GDI+ (part of Windows: PNG, JPG, BMP, GIF, ICO);
   scaling and writing the icon files is done by imgutil.c. */
static char icon_path[1024];
static Img icon_src, icon_sq;   /* the picture, and it as a 256x256 square */
static int icon_mode = ICON_FIT;
#define PREVIEW_X 680
#define PREVIEW_Y 312
#define PREVIEW_S 64
typedef struct { uint32_t ver; void *cb; BOOL no_thread, no_codecs; } GdipStartupInput;
typedef struct { uint32_t w, h; int32_t stride, format; void *scan0; uintptr_t reserved; } GdipBitmapData;
typedef struct { int32_t x, y, w, h; } GdipRect;
static int load_picture(const char *path, Img *out) {
    static HMODULE gp;
    static int (*Startup)(uintptr_t *, const GdipStartupInput *, void *);
    static int (*FromFile)(const uint16_t *, void **);
    static int (*GetW)(void *, uint32_t *), (*GetH)(void *, uint32_t *);
    static int (*Lock)(void *, const GdipRect *, uint32_t, int32_t, GdipBitmapData *), (*Unlock)(void *, GdipBitmapData *);
    static int (*Dispose)(void *);
    static uintptr_t token;
    if (!gp) {
        gp = LoadLibraryA("gdiplus.dll");
        if (!gp) return 0;
        Startup = (int (*)(uintptr_t *, const GdipStartupInput *, void *))GetProcAddress(gp, "GdiplusStartup");
        FromFile = (int (*)(const uint16_t *, void **))GetProcAddress(gp, "GdipCreateBitmapFromFile");
        GetW = (int (*)(void *, uint32_t *))GetProcAddress(gp, "GdipGetImageWidth");
        GetH = (int (*)(void *, uint32_t *))GetProcAddress(gp, "GdipGetImageHeight");
        Lock = (int (*)(void *, const GdipRect *, uint32_t, int32_t, GdipBitmapData *))GetProcAddress(gp, "GdipBitmapLockBits");
        Unlock = (int (*)(void *, GdipBitmapData *))GetProcAddress(gp, "GdipBitmapUnlockBits");
        Dispose = (int (*)(void *))GetProcAddress(gp, "GdipDisposeImage");
        GdipStartupInput in = {1, 0, 0, 0};
        if (!Startup || !FromFile || !GetW || !GetH || !Lock || !Unlock || !Dispose || Startup(&token, &in, 0) != 0) { gp = 0; return 0; }
    }
    uint16_t wpath[1024];
    if (!MultiByteToWideChar(0 /* CP_ACP */, 0, path, -1, wpath, 1024)) return 0;
    void *bmp = 0;
    if (FromFile(wpath, &bmp) != 0 || !bmp) return 0;
    uint32_t w = 0, h = 0;
    GetW(bmp, &w); GetH(bmp, &h);
    int ok = 0;
    if (w > 0 && h > 0 && w <= 8192 && h <= 8192) {
        GdipRect r = {0, 0, (int32_t)w, (int32_t)h};
        GdipBitmapData bd; memset(&bd, 0, sizeof bd);
        if (Lock(bmp, &r, 1 /* read */, 0x26200A /* 32bpp ARGB */, &bd) == 0) {
            out->w = (int)w; out->h = (int)h;
            out->px = (uint32_t *)malloc((size_t)w * h * 4);
            if (out->px) {
                for (uint32_t y = 0; y < h; y++) memcpy(out->px + y * w, (uint8_t *)bd.scan0 + (intptr_t)y * bd.stride, (size_t)w * 4);
                ok = 1;
            }
            Unlock(bmp, &bd);
        }
    }
    Dispose(bmp);
    return ok;
}
static void icon_refresh(void) {
    img_free(&icon_sq);
    if (icon_src.px) img_square(&icon_src, 256, icon_mode, &icon_sq);
    RECT r = {PREVIEW_X - 2, PREVIEW_Y - 2, PREVIEW_X + PREVIEW_S + 2, PREVIEW_Y + PREVIEW_S + 2};
    InvalidateRect(hwnd, &r, 1);
}
static void icon_clear(void) {
    img_free(&icon_src);
    icon_path[0] = 0;
    SetWindowTextA(h_icon_path, "(default icon)");
    icon_refresh();
}
static int icon_set(const char *path, int quiet) {
    Img im = {0, 0, 0};
    if (!load_picture(path, &im)) { if (!quiet) ui_logf("Could not open %s as a picture (PNG, JPG, BMP, GIF or ICO).", path); return 0; }
    img_free(&icon_src);
    icon_src = im;
    strcpy(icon_path, path);
    char t[1100]; snprintf(t, sizeof t, "%s  (%dx%d)", path, im.w, im.h);
    SetWindowTextA(h_icon_path, t);
    icon_refresh();
    if (!quiet) { char m[1400]; snprintf(m, sizeof m, "Icon: %s (%dx%d). It is made 256x256 for the Switch and 16-256 px for Windows.", path, im.w, im.h); ui_log(m); }
    return 1;
}
static int is_picture_name(const char *p) {
    const char *e = strrchr(p, '.');
    if (!e) return 0;
    char x[8]; int i = 0;
    for (e++; *e && i < 7; e++) x[i++] = (char)((*e >= 'A' && *e <= 'Z') ? *e + 32 : *e);
    x[i] = 0;
    return !strcmp(x, "png") || !strcmp(x, "jpg") || !strcmp(x, "jpeg") || !strcmp(x, "bmp") || !strcmp(x, "gif") || !strcmp(x, "ico");
}
/* a picture next to the game with its name (Terramex.png, or the disk's own
   name) becomes its icon automatically */
static void icon_auto(const char *img, const char *title) {
    char dir[1024]; strcpy(dir, img);
    char *sl = strrchr(dir, '\\'); if (sl) *sl = 0; else strcpy(dir, ".");
    char base[1024]; strcpy(base, img);
    char *bs = strrchr(base, '\\'), *dot = strrchr(base, '.');
    if (dot && (!bs || dot > bs)) *dot = 0;
    static const char *ext[] = {".png", ".jpg", ".jpeg", ".bmp", ".gif", ".ico", 0};
    for (int k = 0; k < 2; k++)
        for (int i = 0; ext[i]; i++) {
            char p[1200];
            if (k == 0) snprintf(p, sizeof p, "%s\\%s%s", dir, title, ext[i]);
            else snprintf(p, sizeof p, "%s%s", base, ext[i]);
            if (exists(p) && icon_set(p, 1)) { ui_logf("Using the picture next to the game as its icon: %s", p); return; }
        }
}
static void icon_paint(HDC dc) {
    /* preview on a light checkerboard, so clear parts show */
    static uint32_t buf[PREVIEW_S * PREVIEW_S];
    Img small = {0, 0, 0};
    if (icon_sq.px) img_scale(&icon_sq, PREVIEW_S, PREVIEW_S, &small);
    for (int y = 0; y < PREVIEW_S; y++)
        for (int x = 0; x < PREVIEW_S; x++) {
            uint32_t bg = ((x / 8 + y / 8) & 1) ? 0xFFFFFF : 0xDDDDDD;
            uint32_t p = small.px ? small.px[y * PREVIEW_S + x] : 0;
            uint32_t a = p >> 24, out = 0;
            for (int sh = 0; sh < 24; sh += 8) {
                uint32_t c = (((p >> sh) & 255) * a + ((bg >> sh) & 255) * (255 - a)) / 255;
                out |= c << sh;
            }
            buf[y * PREVIEW_S + x] = out;
        }
    img_free(&small);
    BITMAPINFO bi; memset(&bi, 0, sizeof bi);
    bi.h.biSize = sizeof(BITMAPINFOHEADER); bi.h.biWidth = PREVIEW_S; bi.h.biHeight = -PREVIEW_S; bi.h.biPlanes = 1; bi.h.biBitCount = 32;
    PatBlt(dc, PREVIEW_X - 1, PREVIEW_Y - 1, PREVIEW_S + 2, PREVIEW_S + 2, 0x42 /* BLACKNESS */);
    StretchDIBits(dc, PREVIEW_X, PREVIEW_Y, PREVIEW_S, PREVIEW_S, 0, 0, PREVIEW_S, PREVIEW_S, buf, &bi, 0, 0x00CC0020);
}

static HWND mk(const char *cls, const char *text, DWORD style, int x, int y, int w, int h, int id) {
    HWND c = CreateWindowExA(cls[0] == 'E' ? 0x200 : 0, cls, text, WS_CHILD | WS_VISIBLE | style, x, y, w, h, hwnd, (HMENU)(intptr_t)id, GetModuleHandleA(0), 0);
    SendMessageA(c, WM_SETFONT, (WPARAM)GetStockObject(17), 1);
    return c;
}

static void open_dialog(void) {
    char file[1024] = "";
    OPENFILENAMEA o; memset(&o, 0, sizeof o);
    o.lStructSize = sizeof o; o.hwndOwner = hwnd;
    o.lpstrFilter = "C64 disks, tapes and programs\0*.d64;*.t64;*.prg\0All files\0*.*\0";
    o.lpstrFile = file; o.nMaxFile = sizeof file; o.Flags = 0x1000 | 0x800;
    if (GetOpenFileNameA(&o)) load_image(file);
}

static LRESULT wndproc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_CLOSE: if (busy) return 0; PostQuitMessage(0); return 0;
    case WM_TIMER: if (w == 7) pop_poll(); return 0;
    case WM_PAINT: { PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps); icon_paint(dc); EndPaint(h, &ps); return 0; }
    case WM_DROPFILES: {
        static char f[MAX_MEDIA][1024];
        UINT cnt = DragQueryFileA((HDROP)w, 0xFFFFFFFFu, 0, 0);
        if (cnt > MAX_MEDIA) cnt = MAX_MEDIA;
        for (UINT i = 0; i < cnt; i++) DragQueryFileA((HDROP)w, i, f[i], 1024);
        DragFinish((HDROP)w);
        if (busy || !cnt) return 0;
        if (cnt == 1 && is_picture_name(f[0])) { icon_set(f[0], 0); return 0; }
        load_images(f, (int)cnt);
        return 0; }
    case WM_LOG: {
        char *s = (char *)l;
        LRESULT n = SendMessageA(h_log, 0x000E /* WM_GETTEXTLENGTH */, 0, 0);
        SendMessageA(h_log, EM_SETSEL, (WPARAM)n, (LPARAM)n);
        SendMessageA(h_log, EM_REPLACESEL, 0, (LPARAM)s);
        free(s); return 0; }
    case WM_DONE:
        busy = 0;
        EnableWindow(h_build, 1); EnableWindow(h_play, 1); EnableWindow(h_open, 1);
        if (w) EnableWindow(h_folder, 1);
        return 0;
    case WM_COMMAND:
        switch (w & 0xFFFF) {
        case ID_OPEN: open_dialog(); break;
        case ID_ICON_PICK: {
            char file[1024] = "";
            OPENFILENAMEA o; memset(&o, 0, sizeof o);
            o.lStructSize = sizeof o; o.hwndOwner = hwnd;
            o.lpstrFilter = "Pictures\0*.png;*.jpg;*.jpeg;*.bmp;*.gif;*.ico\0All files\0*.*\0";
            o.lpstrFile = file; o.nMaxFile = sizeof file; o.Flags = 0x1000 | 0x800;
            if (GetOpenFileNameA(&o)) icon_set(file, 0);
            break; }
        case ID_ICON_DEFAULT: icon_clear(); ui_log("Icon: back to the default."); break;
        case ID_ICON_MODE:
            if (((w >> 16) & 0xFFFF) == 1) {
                int m = (int)SendMessageA(h_icon_mode, 0x0147, 0, 0);
                if (m == ICON_FIT || m == ICON_FILL) { icon_mode = m; icon_refresh(); }
            }
            break;
        case ID_INFO: pop_pinned = !(pop_pinned && pop_shown); show_pop(pop_pinned); break;
        case ID_BUTTONS: if (((w >> 16) & 0xFFFF) == 0x0300 /* EN_CHANGE */ && pop_shown) show_pop(1); break;
        case ID_PLAY: if (cfg.nimg) play_now(); break;
        case ID_ROMS_ORIG: choose_orig_roms(); break;
        case ID_ROMS_OPEN:
            if (use_orig) { set_rom_choice(0); ui_log("Using the free Open ROMs."); }
            else if (have_orig) { set_rom_choice(1); ui_logf("Using the original C64 ROMs from %s", orig_dir); }
            else choose_orig_roms();
            SetWindowTextA(GetDlgItem(hwnd, ID_ROMS_OPEN), use_orig ? "Use Open ROMs" : "Use originals");
            break;
        case ID_FOLDER: {
            char d[1024]; strcpy(d, out_path); char *sl = strrchr(d, '\\'); if (sl) *sl = 0;
            ShellExecuteA(hwnd, "open", d, 0, 0, 1); break; }
        case ID_TARGET:
            if (((w >> 16) & 0xFFFF) == 1 /* CBN_SELCHANGE */) {
                int t = (int)SendMessageA(h_target, 0x0147 /* CB_GETCURSEL */, 0, 0);
                if (t < 0 || t > 1 || t == target) break;
                GetWindowTextA(h_buttons, btn_text[target], sizeof btn_text[target]);
                target = t;
                SetWindowTextA(h_buttons, btn_text[target]);
                SetWindowTextA(h_btn_label, target ? "Switch buttons:" : "Pad buttons:");
                if (pop_shown) show_pop(1);
            }
            break;
        case ID_BUILD: {
            if (!cfg.nimg || busy) break;
            int nx = target == 1;
            GetWindowTextA(h_buttons, nx_buttons, sizeof nx_buttons);
            gather_cfg();
            char mt[16]; GetWindowTextA(h_min, mt, sizeof mt);
            int minutes = atoi(mt); if (minutes < 1) minutes = 1; if (minutes > 30) minutes = 30;
            img_free(&build_icon);
            if (icon_sq.px) {
                build_icon.w = build_icon.h = 256;
                build_icon.px = (uint32_t *)malloc(256 * 256 * 4);
                if (build_icon.px) memcpy(build_icon.px, icon_sq.px, 256 * 256 * 4);
            }
            busy = 1;
            EnableWindow(h_build, 0); EnableWindow(h_play, 0); EnableWindow(h_open, 0);
            ui_log("----");
            CreateThread(0, 8 << 20, build_thread, (void *)(intptr_t)(minutes | (nx << 8)), 0, 0);
            break; }
        }
        return 0;
    }
    return DefWindowProcA(h, m, w, l);
}

void builder_main(void) {
    HINSTANCE inst = GetModuleHandleA(0);
    SetProcessDPIAware();
    WNDCLASSEXA wc; memset(&wc, 0, sizeof wc);
    wc.cbSize = sizeof wc; wc.style = 3; wc.lpfnWndProc = wndproc; wc.hInstance = inst;
    wc.hIcon = LoadIconA(inst, (const char *)1); wc.hCursor = LoadCursorA(0, (const char *)32512);
    wc.hbrBackground = (HBRUSH)(intptr_t)(15 + 1); wc.lpszClassName = "C64RecompBuilder";
    RegisterClassExA(&wc);
    RECT r = {0, 0, 760, 708};
    AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, 0);
    hwnd = CreateWindowExA(0x10 /* WS_EX_ACCEPTFILES */, "C64RecompBuilder", "C64 Recompiler", WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                           CW_USEDEFAULT, CW_USEDEFAULT, r.right - r.left, r.bottom - r.top, 0, 0, inst, 0);
    mk("STATIC", "Drop a C64 game (.d64 disk, .t64 tape or .prg) onto this window, or click Open. For multi-disk games drop disk 1 (or all disks).", 0, 16, 14, 728, 20, 0);
    h_path = mk("EDIT", "", ES_READONLY | ES_AUTOHSCROLL, 16, 40, 610, 24, ID_PATH);
    h_open = mk("BUTTON", "Open...", BS_PUSHBUTTON | WS_TABSTOP, 636, 39, 108, 26, ID_OPEN);
    mk("STATIC", "Title:", 0, 16, 80, 120, 20, 0);
    h_title = mk("EDIT", "", ES_AUTOHSCROLL | WS_TABSTOP, 140, 77, 300, 24, ID_TITLE);
    mk("STATIC", "Start command:", 0, 16, 114, 120, 20, 0);
    h_cmd = mk("EDIT", "", ES_AUTOHSCROLL | WS_TABSTOP, 140, 111, 300, 24, ID_CMD);
    mk("STATIC", "(typed after boot; ~ = wait 1 s, \\n = RETURN)", 0, 450, 114, 300, 20, 0);
    mk("STATIC", "Trace minutes:", 0, 16, 148, 120, 20, 0);
    h_min = mk("EDIT", "3", WS_TABSTOP, 140, 145, 50, 24, ID_MINUTES);
    mk("STATIC", "(per session, 3 sessions of random play to find the code)", 0, 200, 148, 400, 20, 0);
    mk("STATIC", "ROMs:", 0, 16, 182, 120, 20, 0);
    h_roms = mk("EDIT", "", ES_READONLY | ES_AUTOHSCROLL, 140, 179, 400, 24, ID_ROMS);
    mk("BUTTON", "Original ROMs...", BS_PUSHBUTTON | WS_TABSTOP, 546, 178, 110, 26, ID_ROMS_ORIG);
    mk("BUTTON", "Use Open ROMs", BS_PUSHBUTTON | WS_TABSTOP, 660, 178, 84, 26, ID_ROMS_OPEN);
    mk("STATIC", "Joystick port:", 0, 16, 216, 120, 20, 0);
    h_port = mk("COMBOBOX", "", 3 /* CBS_DROPDOWNLIST */ | WS_VSCROLL | WS_TABSTOP, 140, 213, 300, 200, ID_PORT);
    SendMessageA(h_port, 0x0143, 0, (LPARAM)"Port 2 (most games)");
    SendMessageA(h_port, 0x0143, 0, (LPARAM)"Port 1");
    SendMessageA(h_port, 0x014E, 0, 0);
    mk("STATIC", "(F10 swaps ports while playing)", 0, 450, 216, 290, 20, 0);
    mk("STATIC", "Build for:", 0, 16, 250, 120, 20, 0);
    h_target = mk("COMBOBOX", "", 3 /* CBS_DROPDOWNLIST */ | WS_VSCROLL | WS_TABSTOP, 140, 247, 300, 200, ID_TARGET);
    SendMessageA(h_target, 0x0143 /* CB_ADDSTRING */, 0, (LPARAM)"Windows .exe (PC)");
    SendMessageA(h_target, 0x0143, 0, (LPARAM)"Nintendo Switch .nro (homebrew)");
    SendMessageA(h_target, 0x014E /* CB_SETCURSEL */, 0, 0);
    h_btn_label = mk("STATIC", "Pad buttons:", 0, 16, 284, 120, 20, 0);
    h_buttons = mk("EDIT", btn_text[0], ES_AUTOHSCROLL | WS_TABSTOP, 140, 281, 570, 24, ID_BUTTONS);
    h_info = mk("BUTTON", "?", BS_PUSHBUTTON, 716, 281, 28, 24, ID_INFO);
    SetTimer(hwnd, 7, 100, 0);
    mk("STATIC", "Icon:", 0, 16, 318, 120, 20, 0);
    h_icon_path = mk("EDIT", "(default icon)", ES_READONLY | ES_AUTOHSCROLL, 140, 315, 340, 24, ID_ICON_PATH);
    mk("BUTTON", "Choose...", BS_PUSHBUTTON | WS_TABSTOP, 486, 314, 90, 26, ID_ICON_PICK);
    mk("BUTTON", "Default", BS_PUSHBUTTON | WS_TABSTOP, 582, 314, 80, 26, ID_ICON_DEFAULT);
    h_icon_mode = mk("COMBOBOX", "", 3 /* CBS_DROPDOWNLIST */ | WS_VSCROLL | WS_TABSTOP, 140, 347, 340, 200, ID_ICON_MODE);
    SendMessageA(h_icon_mode, 0x0143, 0, (LPARAM)"Fit: whole picture (bars if not square)");
    SendMessageA(h_icon_mode, 0x0143, 0, (LPARAM)"Fill: cover the square (edges cropped)");
    SendMessageA(h_icon_mode, 0x014E, 0, 0);
    mk("STATIC", "PNG/JPG/BMP/GIF, or drop one here", 0, 486, 350, 190, 20, 0);
    h_play = mk("BUTTON", "Test run", BS_PUSHBUTTON | WS_TABSTOP, 16, 388, 150, 32, ID_PLAY);
    h_build = mk("BUTTON", "Build", BS_DEFPUSHBUTTON | WS_TABSTOP, 176, 388, 200, 32, ID_BUILD);
    h_folder = mk("BUTTON", "Open output folder", BS_PUSHBUTTON | WS_TABSTOP, 386, 388, 180, 32, ID_FOLDER);
    h_log = mk("EDIT", "", ES_MULTILINE | ES_AUTOVSCROLL | ES_READONLY | WS_VSCROLL | WS_BORDER, 16, 432, 728, 260, ID_LOG);
    SendMessageA(h_log, 0x00C5 /* EM_SETLIMITTEXT */, 4 << 20, 0);
    EnableWindow(h_build, 0); EnableWindow(h_play, 0); EnableWindow(h_folder, 0);
    DragAcceptFiles(hwnd, 1);
    ShowWindow(hwnd, 1);
    ui_log("C64 Recompiler. Turns Commodore 64 games into standalone Windows programs or Nintendo Switch homebrew.");
    ui_log("MIT licence, (c) 2026 Piggl3s. Includes the MEGA65 Open ROMs (LGPL-3.0); original Commodore ROMs are yours to supply.");
    roms_startup();
    SetWindowTextA(GetDlgItem(hwnd, ID_ROMS_OPEN), use_orig ? "Use Open ROMs" : "Use originals");
    char clang[1024], lld[1024];
    if (find_llvm(clang, lld)) { ui_logf("Found LLVM: %s", clang); ui_logf("       and %s", lld); }
    else ui_log("Note: LLVM (clang + lld-link) not found. Without it, games run on the interpreter instead of being recompiled. Install it with: winget install LLVM.LLVM");
    MSG msg;
    while (GetMessageA(&msg, 0, 0, 0) > 0) { TranslateMessage(&msg); DispatchMessageA(&msg); }
    ExitProcess(0);
}
