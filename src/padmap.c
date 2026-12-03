/* Game controller button mapping (see padmap.h). */
#include "padmap.h"
#include "c64.h"
#include <string.h>

const char *pad_switch_names[PB_COUNT] = {"A", "B", "X", "Y", "L", "R", "ZL", "ZR", "PLUS", "MINUS", "UP", "DOWN", "LEFT", "RIGHT"};
const char *pad_xbox_names[PB_COUNT] = {"A", "B", "X", "Y", "LB", "RB", "LT", "RT", "START", "BACK", "UP", "DOWN", "LEFT", "RIGHT"};

const PadName pad_names[] = {
    {"FIRE", ACT_FIRE, "joystick fire"}, {"FIRE1", ACT_FIRE, "joystick fire"},
    {"JUP", ACT_JUP, "joystick up"}, {"JDOWN", ACT_JDOWN, "joystick down"}, {"JLEFT", ACT_JLEFT, "joystick left"}, {"JRIGHT", ACT_JRIGHT, "joystick right"},
    {"CUP", 7 | KEY_SHIFTED, "cursor up"}, {"CDOWN", 7, "cursor down"}, {"CLEFT", 2 | KEY_SHIFTED, "cursor left"}, {"CRIGHT", 2, "cursor right"},
    {"DISK", ACT_DISK, "next disk (multi-disk games)"}, {"TURBO", ACT_TURBO, "fast forward while held"},
    {"PAUSE", ACT_PAUSE, "pause"}, {"SCREEN", ACT_VIEW, "change screen size"}, {"VIEW", ACT_VIEW, "change screen size"},
    {"PORT", ACT_PORT, "swap joystick port 1/2"}, {"RESTORE", ACT_RESTORE, "RESTORE key"},
    {"NONE", ACT_NONE, "nothing"},
    {"SPACE", 60, "SPACE key"}, {"RETURN", 1, "RETURN key"}, {"ENTER", 1, "RETURN key"},
    {"RUNSTOP", 63, "RUN/STOP key"}, {"STOP", 63, "RUN/STOP key"}, {"RUN", 63, "RUN/STOP key"},
    {"F1", 4, "f1 key"}, {"F3", 5, "f3 key"}, {"F5", 6, "f5 key"}, {"F7", 3, "f7 key"},
    {"F2", 4 | KEY_SHIFTED, "f2 key (SHIFT f1)"}, {"F4", 5 | KEY_SHIFTED, "f4 key (SHIFT f3)"},
    {"F6", 6 | KEY_SHIFTED, "f6 key (SHIFT f5)"}, {"F8", 3 | KEY_SHIFTED, "f8 key (SHIFT f7)"},
    {"DEL", 0, "INST/DEL key"}, {"INST", 0 | KEY_SHIFTED, "INST (SHIFT DEL)"}, {"HOME", 51, "CLR/HOME key"},
    {"CLR", 51 | KEY_SHIFTED, "CLR (SHIFT HOME)"}, {"CTRL", 58, "CTRL key"}, {"CONTROL", 58, "CTRL key"},
    {"CBM", 61, "Commodore (C=) key"}, {"C=", 61, "Commodore (C=) key"}, {"COMMODORE", 61, "Commodore (C=) key"},
    {"SHIFT", 15, "left SHIFT key"}, {"LSHIFT", 15, "left SHIFT key"}, {"RSHIFT", 52, "right SHIFT key"},
    {"+", 40, "+ key"}, {"PLUS", 40, "+ key"}, {"-", 43, "- key"}, {"MINUS", 43, "- key"}, {"DASH", 43, "- key"},
    {".", 44, ". key"}, {"DOT", 44, ". key"}, {":", 45, ": key"}, {"COLON", 45, ": key"}, {"@", 46, "@ key"},
    {"COMMA", 47, ", key"}, {"POUND", 48, "pound key"}, {"*", 49, "* key"}, {"STAR", 49, "* key"},
    {";", 50, "; key"}, {"SEMICOLON", 50, "; key"}, {"=", 53, "= key"}, {"EQUALS", 53, "= key"},
    {"^", 54, "up-arrow key"}, {"UPARROW", 54, "up-arrow key"}, {"/", 55, "/ key"}, {"SLASH", 55, "/ key"},
    {"LEFTARROW", 57, "left-arrow key"}, {"<-", 57, "left-arrow key"},
    {0, 0, 0}};

static int single_key(const char *n) {   /* A-Z and 0-9 */
    if (!n[0] || n[1]) return -2;
    char c = n[0];
    if (c >= 'a' && c <= 'z') c = (char)(c - 32);
    static const unsigned char L[26] = {10, 28, 20, 18, 14, 21, 26, 29, 33, 34, 37, 42, 36, 39, 38, 41, 62, 17, 13, 22, 30, 31, 9, 23, 25, 12};
    static const unsigned char D[10] = {35, 56, 59, 8, 11, 16, 19, 24, 27, 32};
    if (c >= 'A' && c <= 'Z') return L[c - 'A'];
    if (c >= '0' && c <= '9') return D[c - '0'];
    return -2;
}
int pad_key_by_name(const char *n) {
    for (int i = 0; pad_names[i].name; i++) if (!strcmp(n, pad_names[i].name)) return pad_names[i].code;
    int k = single_key(n);
    return k >= 0 ? k : ACT_NONE;
}
int pad_name_known(const char *n) {
    for (int i = 0; pad_names[i].name; i++) if (!strcmp(n, pad_names[i].name)) return 1;
    return single_key(n) >= 0;
}
static int button_index(const char *name) {
    for (int b = 0; b < PB_COUNT; b++)
        if (!strcmp(name, pad_switch_names[b]) || !strcmp(name, pad_xbox_names[b])) return b;
    if (!strcmp(name, "SELECT")) return PB_MINUS;
    return -1;
}
void pad_parse(const char *spec, int map[PB_COUNT], char vals[PB_COUNT][16]) {
    for (int pass = 0; pass < 2; pass++) {
        const char *s = pass == 0 ? PAD_DEFAULT_MAP : spec;
        while (s && *s) {
            while (*s == ' ' || *s == ',') s++;
            if (!*s) break;
            char name[16], val[16]; int i = 0;
            while (*s && *s != '=' && *s != ' ' && *s != ',' && i < 15) { char c = *s++; name[i++] = (char)((c >= 'a' && c <= 'z') ? c - 32 : c); }
            name[i] = 0;
            if (*s != '=') { while (*s && *s != ' ' && *s != ',') s++; continue; }
            s++; i = 0;
            while (*s && *s != ' ' && *s != ',' && i < 15) { char c = *s++; val[i++] = (char)((c >= 'a' && c <= 'z') ? c - 32 : c); }
            val[i] = 0;
            int b = button_index(name);
            if (b < 0) continue;
            if (map) map[b] = pad_key_by_name(val);
            if (vals) strcpy(vals[b], val);
        }
    }
}

/* ---------------- runtime ---------------- */
static int pmap[PB_COUNT];
static unsigned char pdown[PB_COUNT];
static int minus_combo, tap_key = ACT_NONE, tap_timer;

void pad_set_map(const char *spec) { pad_parse(spec, pmap, 0); }
int pad_map_key(int b) { return (b >= 0 && b < PB_COUNT) ? pmap[b] : ACT_NONE; }

static void act(int k, int down) {
    if (k == ACT_NONE) return;
    if (k == ACT_FIRE) { pad_host_joy(4, down); return; }
    if (k >= ACT_JUP && k <= ACT_JRIGHT) { pad_host_joy(k - ACT_JUP, down); return; }
    if (k == ACT_DISK) { if (down) pad_host_disk(); return; }
    if (k == ACT_TURBO) { pad_host_turbo(down); return; }
    if (k == ACT_PAUSE) { if (down) pad_host_pause(); return; }
    if (k == ACT_VIEW) { if (down) pad_host_view(); return; }
    if (k == ACT_RESTORE) { if (down) pad_host_restore(); return; }
    if (k == ACT_PORT) { if (down) pad_host_port(); return; }
    if (k & KEY_SHIFTED) c64_key(15, down);
    c64_key(k & 0xFF, down);
}
void pad_button(int b, int down) {
    if (b < 0 || b >= PB_COUNT || pdown[b] == down) return;
    pdown[b] = (unsigned char)down;
    if (b == PB_MINUS) {
        if (down) { minus_combo = 0; if (pdown[PB_PLUS]) { minus_combo = 1; pad_host_quit(); } return; }
        if (minus_combo) return;
        int k = pmap[PB_MINUS];
        if (k == ACT_NONE || k == ACT_TURBO) return;
        act(k, 1);
        if (k < ACT_FIRE || k == ACT_FIRE || (k >= ACT_JUP && k <= ACT_JRIGHT)) { tap_key = k; tap_timer = 4; }   /* a key: hold it 4 frames */
        return;
    }
    if (pdown[PB_MINUS]) {
        if (down) {
            minus_combo = 1;
            if (b == PB_R || b == PB_L) pad_host_view();
            else if (b == PB_PLUS) pad_host_quit();
        } else act(pmap[b], 0);   /* let go of anything held from before */
        return;
    }
    act(pmap[b], down);
}
void pad_tick(void) {
    if (tap_timer && !--tap_timer) { act(tap_key, 0); tap_key = ACT_NONE; }
}
void pad_release_all(void) {
    for (int b = 0; b < PB_COUNT; b++) if (pdown[b] && b != PB_MINUS) act(pmap[b], 0);
    memset(pdown, 0, sizeof pdown);
    minus_combo = 0;
}
