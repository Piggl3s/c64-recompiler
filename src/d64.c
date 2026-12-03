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

static void copy_name(char *d, const char *s, size_t cap) { size_t i = 0; for (; i + 1 < cap && s[i]; i++) d[i] = s[i]; d[i] = 0; }
static int spt(int t) { return t <= 17 ? 21 : t <= 24 ? 19 : t <= 30 ? 18 : 17; }
static const uint8_t *sector(int t, int s) {
    if (cur >= ndisks || t < 1 || t > disks[cur].tracks || s < 0 || s >= spt(t)) return 0;
    size_t off = 0;
    for (int i = 1; i < t; i++) off += (size_t)spt(i);
    off = (off + (size_t)s) * 256;
    return off + 256 <= disks[cur].len ? disks[cur].img + off : 0;
}
int d64_add(const uint8_t *img, size_t len) {
    if (ndisks >= MAX_DISKS) return -1;
    int tracks = len >= 196608 ? 40 : 35;
    if (len < 174848) return -1;
    disks[ndisks].img = img; disks[ndisks].len = len; disks[ndisks].tracks = tracks;
    return ndisks++;
}
void d64_eject_all(void) { ndisks = 0; cur = 0; prg_mode = 0; nmfiles = 0; tape_pos = 0; }
int d64_count(void) { return ndisks; }
int d64_current(void) { return cur; }
void d64_select(int n) { if (n >= 0 && n < ndisks) cur = n; }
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
struct find_ctx { const char *pat; const uint8_t *found; };
static int find_fn(const uint8_t *e, void *c) {
    struct find_ctx *f = (struct find_ctx *)c;
    if ((e[2] & 7) != 2) return 0;                          /* program files */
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
int d64_file(const char *pattern, uint8_t *out, size_t cap, size_t *len) {
    if (prg_mode) {
        if (!nmfiles) return 0;
        if (!*pattern) return mem_load(tape_pos < nmfiles ? tape_pos : 0, out, cap, len);   /* tape: the next file */
        for (int i = 0; i < nmfiles; i++) if (name_match(pattern, mfiles[i].name)) return mem_load(i, out, cap, len);
        return 0;
    }
    struct find_ctx f = {pattern, 0};
    if (!dir_walk(find_fn, &f)) return 0;
    *len = read_chain(f.found[3], f.found[4], out, cap);
    return 1;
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
}

static uint8_t file_buf[65536 + 2];
int trap_check(void) {
    /* only while the KERNAL ROM is what the CPU sees there */
    if (rd_page[pc >> 8] != (uint8_t *)rom_kernal + ((pc >> 8) - 0xE0) * 256 || pc < 0xE000) return 0;
    uint8_t device = ram[0xBA];
    if (device < 8 && !(prg_mode && device == 1)) return 0;   /* tape loads are served from a .t64 or .prg */
    if (pc == trap_save_addr) {   /* pretend it worked; nothing is written back to the disk image */
        fC = 0; rA = 0; ram[0x90] = 0;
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
