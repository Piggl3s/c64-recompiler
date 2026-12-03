/* .d64 disk images and .prg files, served through the KERNAL: when the CPU
   reaches the KERNAL's LOAD routine (found through the vector at $0330 once
   BASIC is ready), the file is copied straight into memory, which is what
   LOAD"NAME",8 does, minus the waiting. Directory listings ("$") work too. */
#include "c64.h"
#include <stdlib.h>
#include <stdio.h>

#define MAX_DISKS 8
static struct { const uint8_t *img; size_t len; int tracks; } disks[MAX_DISKS];
static int ndisks, cur;
uint16_t trap_load_addr, trap_save_addr;
int loads_done, prg_mode;    /* prg_mode: files held in memory (a .prg or a .t64 tape) instead of a disk */
typedef struct { char name[17]; uint16_t load; const uint8_t *data; size_t len; } MemFile;
static MemFile mfiles[64];
static int nmfiles, tape_pos;

/* Files the game saves (SAVE, or OPEN ... ,W on the serial bus) go here, over
   the top of the disk image, which is never changed. A runner can keep them
   in a file next to the game (d64_save_path), so high scores survive. */
#define MAX_SAVED 8
static struct { char name[17]; int used, deleted; size_t len; uint8_t data[65536 + 2]; } saved[MAX_SAVED];
static char save_path[1024];
static void saved_write_file(void);

static void copy_name(char *d, const char *s, size_t cap) { size_t i = 0; for (; i + 1 < cap && s[i]; i++) d[i] = s[i]; d[i] = 0; }
static int spt(int t) { return t <= 17 ? 21 : t <= 24 ? 19 : t <= 30 ? 18 : 17; }
static const uint8_t *sector(int t, int s) {
    if (cur >= ndisks || t < 1 || t > disks[cur].tracks || s < 0 || s >= spt(t)) return 0;
    size_t off = 0;
    for (int i = 1; i < t; i++) off += (size_t)spt(i);
    off = (off + (size_t)s) * 256;
    return off + 256 <= disks[cur].len ? disks[cur].img + off : 0;
}
const uint8_t *d64_sector(int t, int s) { return sector(t, s); }
int d64_tracks(void) { return cur < ndisks ? disks[cur].tracks : 35; }
int d64_add(const uint8_t *img, size_t len) {
    if (ndisks >= MAX_DISKS) return -1;
    int tracks = len >= 196608 ? 40 : 35;
    if (len < 174848) return -1;
    disks[ndisks].img = img; disks[ndisks].len = len; disks[ndisks].tracks = tracks;
    return ndisks++;
}
void d64_eject_all(void) { ndisks = 0; cur = 0; prg_mode = 0; nmfiles = 0; tape_pos = 0; for (int i = 0; i < MAX_SAVED; i++) saved[i].used = 0; }
int d64_count(void) { return ndisks; }
int d64_current(void) { return cur; }
void d64_select(int n) { if (n >= 0 && n < ndisks && n != cur) { cur = n; drive_disk_changed(); } }
void prg_set(const uint8_t *data, size_t len, const char *name) {
    if (len < 2) return;
    MemFile *m = &mfiles[0];
    size_t i = 0;
    for (; name && name[i] && i < 16; i++) m->name[i] = (char)((name[i] >= 'a' && name[i] <= 'z') ? name[i] - 32 : name[i]);
    m->name[i] = 0;
    m->load = (uint16_t)(data[0] | (data[1] << 8)); m->data = data + 2; m->len = len - 2;
    nmfiles = 1; prg_mode = 1; tape_pos = 0;
}
int t64_valid(const uint8_t *d, size_t n) { return n >= 96 && !memcmp(d, "C64", 3) && (!memcmp(d + 3, "S tape", 6) || !memcmp(d + 3, " tape", 5)); }
/* .t64: a tape archive. 64-byte header, then 32-byte entries (type, file
   type, start, end, offset, name). Some converters wrote wrong end addresses,
   so lengths are capped by the next file's offset and the image's size. */
int t64_set(const uint8_t *d, size_t n) {
    if (!t64_valid(d, n)) return 0;
    int maxe = d[34] | (d[35] << 8);
    if (maxe <= 0 || maxe > 64) maxe = (int)((n - 64) / 32) < 64 ? (int)((n - 64) / 32) : 64;
    nmfiles = 0;
    for (int i = 0; i < maxe && 64 + (size_t)(i + 1) * 32 <= n; i++) {
        const uint8_t *e = d + 64 + i * 32;
        if (e[0] != 1) continue;                               /* not a normal tape file */
        uint16_t st = (uint16_t)(e[2] | (e[3] << 8)), en = (uint16_t)(e[4] | (e[5] << 8));
        uint32_t off = (uint32_t)(e[8] | (e[9] << 8) | (e[10] << 16) | ((uint32_t)e[11] << 24));
        if (off >= n) continue;
        size_t len = en > st ? (size_t)(en - st) : n - off;
        size_t room = n - off;
        for (int j = 0; j < maxe && 64 + (size_t)(j + 1) * 32 <= n; j++) {   /* the next file's data starts where this ends */
            const uint8_t *f = d + 64 + j * 32;
            uint32_t o2 = (uint32_t)(f[8] | (f[9] << 8) | (f[10] << 16) | ((uint32_t)f[11] << 24));
            if (f[0] == 1 && o2 > off && o2 - off < room) room = o2 - off;
        }
        if (len > room || en == 0xC3C6) len = room;
        MemFile *m = &mfiles[nmfiles++];
        int k = 16;
        while (k > 0 && (e[16 + k - 1] == ' ' || e[16 + k - 1] == 0xA0 || !e[16 + k - 1])) k--;
        memcpy(m->name, e + 16, (size_t)k); m->name[k] = 0;
        m->load = st; m->data = d + off; m->len = len;
        if (nmfiles >= 64) break;
    }
    /* the archive lists files in tape order by offset */
    for (int a = 1; a < nmfiles; a++)
        for (int b = a; b > 0 && mfiles[b].data < mfiles[b - 1].data; b--) { MemFile t = mfiles[b]; mfiles[b] = mfiles[b - 1]; mfiles[b - 1] = t; }
    prg_mode = nmfiles > 0; tape_pos = 0;
    return nmfiles;
}

/* walk the directory: calls fn for each file; stops when fn returns nonzero */
typedef int (*DirFn)(const uint8_t *entry, void *ctx);
static int dir_walk(DirFn fn, void *ctx) {
    int t = 18, s = 1, guard = 0;
    while (t && guard++ < 40) {
        const uint8_t *b = sector(t, s);
        if (!b) return 0;
        for (int i = 0; i < 8; i++) {
            const uint8_t *e = b + i * 32;
            if ((e[2] & 7) == 0 && !(e[2] & 0x80)) continue;   /* deleted / empty */
            if (fn(e, ctx)) return 1;
        }
        t = b[0]; s = b[1];
    }
    return 0;
}
static void entry_name(const uint8_t *e, char *out) {
    int n = 0;
    for (int i = 0; i < 16 && e[5 + i] != 0xA0; i++) out[n++] = (char)e[5 + i];
    out[n] = 0;
}
/* the 1541's name matching: '*' matches the rest, '?' any one character */
static int name_match(const char *pat, const char *name) {
    for (;; pat++, name++) {
        if (*pat == '*') return 1;
        if (!*pat) return !*name;
        if (!*name) return 0;
        if (*pat != '?' && *pat != *name) return 0;
    }
}
static size_t read_chain(int t, int s, uint8_t *out, size_t cap) {
    size_t n = 0;
    int guard = 0;
    while (t && guard++ < 800) {
        const uint8_t *b = sector(t, s);
        if (!b) break;
        int used = b[0] ? 254 : (b[1] >= 1 ? b[1] - 1 : 0);
        for (int i = 0; i < used && n < cap; i++) out[n++] = b[2 + i];
        t = b[0]; s = b[1];
    }
    return n;
}
struct find_ctx { const char *pat; const uint8_t *found; int any; };
static int find_fn(const uint8_t *e, void *c) {
    struct find_ctx *f = (struct find_ctx *)c;
    if ((e[2] & 7) != 2 && !(f->any && (e[2] & 7))) return 0;   /* program files (or any, for OPEN) */
    char n[17]; entry_name(e, n);
    if (name_match(f->pat, n)) { f->found = e; return 1; }
    return 0;
}
static int mem_load(int i, uint8_t *out, size_t cap, size_t *len) {
    MemFile *m = &mfiles[i];
    if (cap < 2) return 0;
    out[0] = (uint8_t)m->load; out[1] = (uint8_t)(m->load >> 8);
    size_t n = m->len < cap - 2 ? m->len : cap - 2;
    memcpy(out + 2, m->data, n);
    *len = n + 2;
    tape_pos = i + 1;
    return 1;
}
static int has_wild(const char *p) { for (; *p; p++) if (*p == '*' || *p == '?') return 1; return 0; }
static int saved_find(const char *pattern) {
    for (int i = 0; i < MAX_SAVED; i++) if (saved[i].used && name_match(pattern, saved[i].name)) return i;
    return -1;
}
static int saved_load(int i, uint8_t *out, size_t cap, size_t *len) {
    if (saved[i].deleted) return 0;
    size_t n = saved[i].len < cap ? saved[i].len : cap;
    memcpy(out, saved[i].data, n); *len = n;
    return 1;
}
static int file_lookup(const char *pattern, uint8_t *out, size_t cap, size_t *len, int any);
int d64_file(const char *pattern, uint8_t *out, size_t cap, size_t *len) { return file_lookup(pattern, out, cap, len, 0); }
static int disk_lookup(const char *pattern, uint8_t *out, size_t cap, size_t *len, int any) {
    if (prg_mode) {
        if (!nmfiles) return 0;
        if (!*pattern) return mem_load(tape_pos < nmfiles ? tape_pos : 0, out, cap, len);   /* tape: the next file */
        for (int i = 0; i < nmfiles; i++) if (name_match(pattern, mfiles[i].name)) return mem_load(i, out, cap, len);
        return 0;
    }
    struct find_ctx f = {pattern, 0, any};
    if (!dir_walk(find_fn, &f)) return 0;
    *len = read_chain(f.found[3], f.found[4], out, cap);
    return 1;
}
/* an exact name finds a saved copy first (or nothing, if it was scratched);
   a pattern such as "*" means the disk's own files first */
static int file_lookup(const char *pattern, uint8_t *out, size_t cap, size_t *len, int any) {
    int si = saved_find(pattern);
    if (si >= 0 && !has_wild(pattern)) return saved_load(si, out, cap, len);
    if (disk_lookup(pattern, out, cap, len, any)) return 1;
    return si >= 0 ? saved_load(si, out, cap, len) : 0;
}
struct first_ctx { char *name; size_t cap; uint16_t *la; int ok; };
static int first_fn(const uint8_t *e, void *c) {
    struct first_ctx *f = (struct first_ctx *)c;
    if ((e[2] & 7) != 2) return 0;
    char n[17]; entry_name(e, n);
    copy_name(f->name, n, f->cap);
    const uint8_t *b = sector(e[3], e[4]);
    *f->la = b ? (uint16_t)(b[2] | (b[3] << 8)) : 0;
    f->ok = 1;
    return 1;
}
int d64_first_prg(char *name, size_t cap, uint16_t *load_addr) {
    if (prg_mode) {
        if (!nmfiles) return 0;
        copy_name(name, mfiles[0].name, cap);
        *load_addr = mfiles[0].load;
        return 1;
    }
    struct first_ctx f = {name, cap, load_addr, 0};
    dir_walk(first_fn, &f);
    return f.ok;
}
struct list_ctx { char (*lines)[40]; int max, n; };
static int list_fn(const uint8_t *e, void *c) {
    struct list_ctx *l = (struct list_ctx *)c;
    if (l->n >= l->max) return 1;
    static const char *types[] = {"DEL", "SEQ", "PRG", "USR", "REL", "???", "???", "???"};
    char n[17]; entry_name(e, n);
    snprintf(l->lines[l->n++], 40, "%-4u \"%s\" %s", (unsigned)(e[30] | (e[31] << 8)), n, types[e[2] & 7]);
    return 0;
}
int d64_directory(char lines[][40], int max) {
    if (prg_mode) {
        int n = 0;
        for (int i = 0; i < nmfiles && n < max; i++)
            snprintf(lines[n++], 40, "%-4u \"%.16s\" PRG $%04X-$%04X", (unsigned)(((mfiles[i].len + 253) / 254) % 10000u), mfiles[i].name,
                     (unsigned)(mfiles[i].load & 0xFFFF), (unsigned)((mfiles[i].load + mfiles[i].len) & 0xFFFF));
        return n;
    }
    struct list_ctx l = {lines, max, 0};
    dir_walk(list_fn, &l);
    return l.n;
}

/* a BASIC program that lists like LOAD"$",8 does on a real 1541 */
static size_t make_dir_listing(uint8_t *out, size_t cap, uint16_t base) {
    size_t n = 2;
    out[0] = (uint8_t)base; out[1] = (uint8_t)(base >> 8);
    uint16_t addr = base;
    char lines[150][40];
    int cnt = 0;
    char title[40] = "\"DISK\"";
    const uint8_t *bam = sector(18, 0);
    if (bam) {
        int k = 0;
        title[k++] = '"';
        for (int i = 0; i < 16; i++) title[k++] = bam[0x90 + i] == 0xA0 ? ' ' : (char)bam[0x90 + i];
        title[k++] = '"'; title[k++] = ' ';
        title[k++] = (char)bam[0xA2]; title[k++] = (char)bam[0xA3]; title[k] = 0;
    }
    snprintf(lines[cnt++], 40, "0 \x12%s", title);
    cnt += d64_directory(lines + cnt, 140);
    snprintf(lines[cnt++], 40, "%u BLOCKS FREE.", 0u);
    for (int i = 0; i < cnt && n + 40 < cap; i++) {
        unsigned num = (unsigned)atoi(lines[i]);
        const char *text = strchr(lines[i], ' ');
        text = text ? text + 1 : "";
        size_t tl = strlen(text);
        uint16_t next = (uint16_t)(addr + 4 + tl + 1);
        out[n++] = (uint8_t)next; out[n++] = (uint8_t)(next >> 8);
        out[n++] = (uint8_t)num; out[n++] = (uint8_t)(num >> 8);
        memcpy(out + n, text, tl); n += tl;
        out[n++] = 0;
        addr = next;
    }
    out[n++] = 0; out[n++] = 0;
    return n;
}

void traps_arm(void) {
    uint16_t l = (uint16_t)(ram[0x330] | (ram[0x331] << 8)), s = (uint16_t)(ram[0x332] | (ram[0x333] << 8));
    trap_load_addr = l >= 0xA000 ? l : 0;
    trap_save_addr = s >= 0xA000 ? s : 0;
    if (trap_load_addr) trap_page[trap_load_addr >> 8] = 1;
    if (trap_save_addr) trap_page[trap_save_addr >> 8] = 1;
}

static uint8_t file_buf[65536 + 2];
static int iec_trap(void);
static void saved_store(const char *raw, const uint8_t *data, size_t len);
int trap_check(void) {
    /* only while the KERNAL ROM is what the CPU sees there */
    if (rd_page[pc >> 8] != (uint8_t *)rom_kernal + ((pc >> 8) - 0xE0) * 256 || pc < 0xE000) return 0;
    if (pc != trap_load_addr && pc != trap_save_addr) return iec_trap();
    if (drive_always && drive_available()) return 0;                 /* accurate mode: the real drive does it all */
    uint8_t device = ram[0xBA];
    if (device < 8 && !(prg_mode && device == 1)) return 0;   /* tape loads are served from a .t64 or .prg */
    if (pc == trap_save_addr) {   /* kept as a saved file (the disk image itself is not changed) */
        char name[64]; int nl = ram[0xB7], k = 0;
        uint16_t fn = (uint16_t)(ram[0xBB] | (ram[0xBC] << 8));
        for (int i = 0; i < nl && k < 63; i++) name[k++] = (char)RD((uint16_t)(fn + i));
        name[k] = 0;
        uint16_t st = (uint16_t)(ram[0xC1] | (ram[0xC2] << 8)), en = (uint16_t)(ram[0xAE] | (ram[0xAF] << 8));   /* set up by SAVE ($FFD8) */
        static uint8_t buf[65536 + 2];
        size_t n = 2;
        buf[0] = (uint8_t)st; buf[1] = (uint8_t)(st >> 8);
        for (uint16_t a = st; a != en && n < sizeof buf; a++) buf[n++] = RD(a);
        saved_store(name, buf, n);
        fC = 0; rA = 0; ram[0x90] = 0;
        cyc += 2000;
        uint16_t lo = PULL(); pc = (uint16_t)((lo | (PULL() << 8)) + 1);
        return 1;
    }

    if (pc != trap_load_addr || (!ndisks && !prg_mode)) return 0;
    char name[64]; int nl = ram[0xB7];
    uint16_t fn = (uint16_t)(ram[0xBB] | (ram[0xBC] << 8));
    int k = 0;
    for (int i = 0; i < nl && k < 63; i++) name[k++] = (char)RD((uint16_t)(fn + i));
    name[k] = 0;
    char *p = name;
    if (p[0] && p[1] == ':') p += 2; else if (p[0] == ':') p++;   /* drive prefix */
    char *comma = strchr(p, ','); if (comma) *comma = 0;
    if (!*p) p = (char *)(prg_mode && device == 1 ? "" : "*");
    size_t len = 0;
    int ok;
    uint16_t sa_addr = (uint16_t)(rX | (rY << 8));
    if (!strcmp(p, "$") && !prg_mode) { len = make_dir_listing(file_buf, sizeof file_buf, 0x0401); ok = len > 2; }
    else ok = d64_file(p, file_buf, sizeof file_buf, &len);
    if (!ok || len < 2) {
        fC = 1; rA = 4; ram[0x90] = 0x42;                     /* FILE NOT FOUND */
    } else {
        uint16_t addr = ram[0xB9] == 0 ? sa_addr : (uint16_t)(file_buf[0] | (file_buf[1] << 8));
        if (rA == 0)
            for (size_t i = 2; i < len; i++) { WR(addr, file_buf[i]); addr++; }
        else addr = (uint16_t)(addr + len - 2);
        rX = (uint8_t)addr; rY = (uint8_t)(addr >> 8);
        ram[0xAE] = rX; ram[0xAF] = rY;
        ram[0x90] = 0x40;                                     /* end of file */
        fC = 0; rA = 0;
        loads_done++;
    }
    cyc += 2000;                                              /* a moment, not 30 seconds */
    uint16_t lo = PULL(); pc = (uint16_t)((lo | (PULL() << 8)) + 1);
    return 1;
}

/* ---- The serial bus: a virtual 1541 as device 8 ----
   Games that skip LOAD and talk to the drive through the KERNAL's own bus
   routines (LISTEN, SECOND, CIOUT, UNLSN, TALK, TKSA, ACPTR, UNTLK), as
   OPEN/CHKIN/CHRIN do, for high-score tables and the like, are answered here,
   one call at a time. Other devices are "not present". Programs that send
   their own code to the drive (M-W/M-E fast loaders) still need a real 1541. */
uint8_t trap_page[256];
static uint16_t iec_addr[8];
enum { I_LISTEN, I_TALK, I_SECOND, I_TKSA, I_CIOUT, I_UNTLK, I_UNLSN, I_ACPTR };
static const uint16_t iec_vec[8] = {0xFFB1, 0xFFB4, 0xFF93, 0xFF96, 0xFFA8, 0xFFAB, 0xFFAE, 0xFFA5};

#define DATA_SLOTS 4
static uint8_t slot_buf[DATA_SLOTS][65536 + 2];
static int slot_owner[DATA_SLOTS];
static struct { int open, write, slot; size_t len, pos; char name[24]; } chn[16];
static int listener, talker, lch, tch, naming;
static char namebuf[48]; static int namelen;
static char cmdbuf[48]; static int cmdlen;
static char status[48] = "73,CBM DOS V2.6 1541,00,00\r"; static size_t status_pos, status_len = 27;

static void set_status(const char *s) { copy_name(status, s, sizeof status); status_pos = 0; status_len = strlen(status); }
static int drive_present(void) { return ndisks > 0; }

void iec_arm(void) {
    memset(trap_page, 0, sizeof trap_page);
    for (int i = 0; i < 8; i++) {
        const uint8_t *j = rom_kernal + (iec_vec[i] - 0xE000);
        iec_addr[i] = j[0] == 0x4C ? (uint16_t)(j[1] | (j[2] << 8)) : 0;
        if (iec_addr[i] >= 0xE000) trap_page[iec_addr[i] >> 8] = 1; else iec_addr[i] = 0;
    }
    if (trap_load_addr) trap_page[trap_load_addr >> 8] = 1;
    if (trap_save_addr) trap_page[trap_save_addr >> 8] = 1;
    listener = talker = 0; naming = 0; namelen = cmdlen = 0; iec_drive_code = 0;
    for (int i = 0; i < 16; i++) chn[i].open = 0;
    for (int i = 0; i < DATA_SLOTS; i++) slot_owner[i] = -1;
    set_status("73,CBM DOS V2.6 1541,00,00\r");
}

/* "@0:NAME,S,W" -> name, and whether it is opened for writing */
static void parse_name(const char *raw, char *name, size_t cap, int *write) {
    const char *p = raw;
    if (*p == '@') p++;
    const char *colon = strchr(p, ':');
    if (colon && colon - p <= 2) p = colon + 1;
    size_t k = 0;
    while (*p && *p != ',' && *p != '\r' && k + 1 < cap) name[k++] = *p++;
    name[k] = 0;
    *write = 0;
    while (*p == ',') {
        p++;
        if (*p == 'W') *write = 1;
        while (*p && *p != ',') p++;
    }
}
static void saved_store(const char *raw, const uint8_t *data, size_t len) {
    char name[24]; int w;
    parse_name(raw, name, 17, &w);
    if (!name[0]) return;
    int i = -1;
    for (int k = 0; k < MAX_SAVED; k++) if (saved[k].used && !strcmp(saved[k].name, name)) { i = k; break; }
    for (int k = 0; i < 0 && k < MAX_SAVED; k++) if (!saved[k].used) i = k;
    if (i < 0) i = 0;                       /* full: reuse the first */
    copy_name(saved[i].name, name, sizeof saved[i].name);
    if (len > sizeof saved[i].data) len = sizeof saved[i].data;
    memcpy(saved[i].data, data, len); saved[i].len = len;
    saved[i].used = 1; saved[i].deleted = 0;
    saved_write_file();
}
static void scratch(const char *pat) {
    int any = 0;
    uint8_t tmp[4]; size_t l;
    for (int k = 0; k < MAX_SAVED; k++) if (saved[k].used && !saved[k].deleted && name_match(pat, saved[k].name)) { saved[k].deleted = 1; any = 1; }
    if (!has_wild(pat) && disk_lookup(pat, tmp, sizeof tmp, &l, 1) && saved_find(pat) < 0) {
        for (int k = 0; k < MAX_SAVED; k++) if (!saved[k].used) {   /* hide the disk's copy */
            copy_name(saved[k].name, pat, sizeof saved[k].name); saved[k].used = 1; saved[k].deleted = 1; saved[k].len = 0; any = 1; break;
        }
    }
    char m[48]; snprintf(m, sizeof m, "01, FILES SCRATCHED,%02d,00\r", any); set_status(m);
    if (any) saved_write_file();
}
int iec_drive_code;   /* set when a game sends its own code to the drive (M-E/B-E), which needs a real 1541 */
static void dos_command(const char *c, int len) {
#ifdef DBG_IEC
    fprintf(stderr, "DOS command: %c%c%c (%d bytes):", c[0], len > 1 ? c[1] : ' ', len > 2 ? c[2] : ' ', len);
    for (int i = 0; i < len; i++) fprintf(stderr, " %02X", (uint8_t)c[i]);
    fprintf(stderr, "\n");
#endif
    const uint8_t *u = (const uint8_t *)c;
    if (len >= 6 && c[0] == 'M' && c[1] == '-' && c[2] == 'W') {        /* memory write: to the real drive's RAM */
        int n = u[5]; if (n > len - 6) n = len - 6;
        drive_mem_write((uint16_t)(u[3] | (u[4] << 8)), u + 6, n);
        set_status("00, OK,00,00\r"); return;
    }
    if (len >= 5 && c[0] == 'M' && c[1] == '-' && c[2] == 'R') {        /* memory read: answered on the command channel */
        int n = len >= 6 ? u[5] : 1; if (n < 1) n = 1; if (n > (int)sizeof status) n = (int)sizeof status;
        if (!drive_mem_read((uint16_t)(u[3] | (u[4] << 8)), (uint8_t *)status, n)) memset(status, 0, (size_t)n);
        status_pos = 0; status_len = (size_t)n; return;
    }
    int runs_code = len >= 2 && (((c[0] == 'M' || c[0] == 'B') && c[1] == '-' && len >= 3 && c[2] == 'E') ||
                                 (c[0] == 'U' && ((c[1] >= '3' && c[1] <= '8') || (c[1] >= 'C' && c[1] <= 'H'))) || c[0] == '&');
    if (runs_code) {                                                   /* code in the drive: the real 1541 takes over */
        if (drive_take_command(u, len)) { set_status("00, OK,00,00\r"); return; }
        if (!iec_drive_code) iec_drive_code = 1;
    }
    /* commands that load or set up the drive's own memory (fast loaders hide
       code in the BAM, which "I" reads into the drive): the real drive runs them too */
    int drive_state = len >= 1 && (c[0] == 'I' || c[0] == 'V' || (c[0] == 'U' && len >= 2 && (c[1] == '1' || c[1] == '2' || c[1] == 'A' || c[1] == 'B')) ||
                                   (c[0] == 'B' && len >= 3 && c[1] == '-' && (c[2] == 'R' || c[2] == 'W' || c[2] == 'P' || c[2] == 'A' || c[2] == 'F')));
    if (drive_state && drive_available()) drive_run_command(u, len);
    switch (c[0]) {
    case 'S': { const char *colon = strchr(c, ':'); char pat[24]; int w;
                parse_name(colon ? colon + 1 : c + 1, pat, 17, &w); scratch(pat); break; }
    case 'U': if (c[1] == 'J' || c[1] == ':' || c[1] == '9') { set_status("73,CBM DOS V2.6 1541,00,00\r"); break; } /* fall through */
    default: set_status("00, OK,00,00\r"); break;
    }
}
static void ch_close(int n) {
    if (!chn[n].open) return;
    if (chn[n].write && chn[n].slot >= 0) saved_store(chn[n].name, slot_buf[chn[n].slot], chn[n].len);
    if (chn[n].slot >= 0) slot_owner[chn[n].slot] = -1;
    chn[n].open = 0; chn[n].slot = -1;
}
static void ch_open(int n, const char *raw, int rawlen) {
#ifdef DBG_IEC
    fprintf(stderr, "OPEN channel %d: \"%s\"\n", n, raw);
#endif
    if (n == 15) { dos_command(raw, rawlen); return; }
    ch_close(n);
    int slot = -1;
    for (int i = 0; i < DATA_SLOTS; i++) if (slot_owner[i] < 0) { slot = i; break; }
    if (slot < 0) { set_status("70,NO CHANNEL,00,00\r"); return; }
    char name[24]; int write;
    parse_name(raw, name, 17, &write);
    if (n == 1) write = 1;                  /* secondary address 1 is SAVE */
    chn[n].open = 1; chn[n].write = write; chn[n].slot = slot; chn[n].len = chn[n].pos = 0;
    copy_name(chn[n].name, raw, sizeof chn[n].name);
    slot_owner[slot] = n;
    set_status("00, OK,00,00\r");
    if (write) return;
    int ok;
    if (!strcmp(name, "$")) { chn[n].len = make_dir_listing(slot_buf[slot], sizeof slot_buf[slot], 0x0401); ok = 1; }
    else ok = file_lookup(name[0] ? name : "*", slot_buf[slot], sizeof slot_buf[slot], &chn[n].len, 1);
    if (!ok) { chn[n].len = 0; set_status("62, FILE NOT FOUND,00,00\r"); }
}

static void kernal_return(void) {
    fC = 0; fI = 0;                          /* the KERNAL's bus routines end with CLI */
    cyc += 200;
    uint16_t lo = PULL(); pc = (uint16_t)((lo | (PULL() << 8)) + 1);
}
static int iec_trap(void) {
    if (drive_active) return 0;
    int which = -1;
    for (int i = 0; i < 8; i++) if (iec_addr[i] && pc == iec_addr[i]) { which = i; break; }
    if (which < 0) return 0;
    switch (which) {
    case I_LISTEN: case I_TALK: {
        int dev = rA & 0x1F;
        if (which == I_LISTEN) { listener = dev; naming = 0; lch = 0; } else talker = dev;
        if (dev != 8 || !drive_present()) ram[0x90] |= 0x80;   /* device not present */
        break;
    }
    case I_SECOND:
        if (listener == 8 && drive_present()) {
            int c = rA & 0xF0; lch = rA & 0x0F;
            naming = 0;
            if (c == 0xF0) { naming = 1; namelen = 0; }
            else if (c == 0xE0) ch_close(lch);
        }
        break;
    case I_CIOUT:
        if (listener == 8 && drive_present()) {
            if (naming) { if (namelen + 1 < (int)sizeof namebuf) namebuf[namelen++] = (char)rA; }
            else if (lch == 15) { if (cmdlen + 1 < (int)sizeof cmdbuf) cmdbuf[cmdlen++] = (char)rA; }
            else if (chn[lch].open && chn[lch].write && chn[lch].len < sizeof slot_buf[0]) slot_buf[chn[lch].slot][chn[lch].len++] = rA;
        }
        break;
    case I_UNLSN:
        if (listener == 8 && drive_present()) {
            if (naming) { namebuf[namelen] = 0; ch_open(lch, namebuf, namelen); naming = 0; }
            else if (lch == 15 && cmdlen) { cmdbuf[cmdlen] = 0; dos_command(cmdbuf, cmdlen); }
            cmdlen = 0;
        }
        listener = 0;
        break;
    case I_TKSA: tch = rA & 0x0F; break;
    case I_UNTLK: talker = 0; break;
    case I_ACPTR:
        if (talker != 8 || !drive_present()) { ram[0x90] |= 0x02; rA = 0; break; }
        if (tch == 15) {
            rA = (uint8_t)status[status_pos++];
            if (status_pos >= status_len) { ram[0x90] |= 0x40; set_status("00, OK,00,00\r"); }
        } else if (chn[tch].open && !chn[tch].write && chn[tch].pos < chn[tch].len) {
            rA = slot_buf[chn[tch].slot][chn[tch].pos++];
            if (chn[tch].pos >= chn[tch].len) ram[0x90] |= 0x40;   /* last byte: end of file */
        } else { rA = 0x0D; ram[0x90] |= 0x42; }
        break;
    }
    kernal_return();
    return 1;
}

/* <game>.sav: the saved files, so they last from one play to the next */
static const char SAVE_MAGIC[8] = {'C', '6', '4', 'R', 'S', 'A', 'V', '1'};
void d64_save_path(const char *path) {
    copy_name(save_path, path ? path : "", sizeof save_path);
    if (!save_path[0]) return;
    FILE *f = fopen(save_path, "rb");
    if (!f) return;
    char m[8];
    if (fread(m, 1, 8, f) == 8 && !memcmp(m, SAVE_MAGIC, 8)) {
        for (int i = 0; i < MAX_SAVED; i++) {
            uint8_t h[24];
            if (fread(h, 1, 24, f) != 24) break;
            size_t len = (size_t)(h[20] | (h[21] << 8) | (h[22] << 16));
            if (len > sizeof saved[i].data || fread(saved[i].data, 1, len, f) != len) break;
            memcpy(saved[i].name, h, 16); saved[i].name[16] = 0;
            saved[i].deleted = h[16]; saved[i].len = len; saved[i].used = 1;
        }
    }
    fclose(f);
}
static void saved_write_file(void) {
    if (!save_path[0]) return;
    FILE *f = fopen(save_path, "wb");
    if (!f) return;
    fwrite(SAVE_MAGIC, 1, 8, f);
    for (int i = 0; i < MAX_SAVED; i++) {
        if (!saved[i].used) continue;
        uint8_t h[24] = {0};
        memcpy(h, saved[i].name, strlen(saved[i].name));
        h[16] = (uint8_t)saved[i].deleted;
        h[20] = (uint8_t)saved[i].len; h[21] = (uint8_t)(saved[i].len >> 8); h[22] = (uint8_t)(saved[i].len >> 16);
        fwrite(h, 1, 24, f);
        fwrite(saved[i].data, 1, saved[i].len, f);
    }
    fclose(f);
}
