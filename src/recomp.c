/* 6502 recompiler: discovers code blocks while the game runs (plus static
   flow from what was seen), then writes each block as a C function with an
   entry point at every instruction. Same design as the CPC tool. */
#include "recomp.h"
#include "c64.h"
#include "m6502_tables.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_INS 64

typedef struct { uint16_t addr; uint8_t src, len; uint32_t off, moff; uint64_t hash; } Blk;   /* moff: mask (1 = byte varies at run time) */
static Blk *blk; static int nblk, capblk;
static uint8_t *pool; static size_t npool, cappool;
static int32_t *htab; static size_t hcap;
static uint8_t rom_seen[3][65536];
static uint16_t expect_next; static int have_expect;
int rc_ram_blocks, rc_rom_blocks, rc_emitted;


static uint64_t fnv(const uint8_t *p, int n, uint64_t h) {
    for (int i = 0; i < n; i++) { h ^= p[i]; h *= 1099511628211ull; }
    return h;
}
static int is_trap(uint16_t a) { return (trap_load_addr && a == trap_load_addr) || (trap_save_addr && a == trap_save_addr); }

static int ends_block(int op) {
    int f = m6502_ops[op].flow;
    return f != F_NONE && f != F_BRANCH;
}

/* decode a block from current memory; returns byte length and the places it can go next */
static int scan_block(uint16_t addr, uint8_t *out, int *targets, int *ntg) {
    int src = code_source(addr);
    uint32_t p = addr; int nins = 0, len = 0;
    *ntg = 0;
    if (src < 0 || is_trap(addr)) return 0;
    for (;;) {
        if (p != addr && is_trap((uint16_t)p)) { if (*ntg < 60) targets[(*ntg)++] = (int)p; break; }
        uint8_t op = RD((uint16_t)p);
        int l = m6502_ops[op].len;
        if (p + (uint32_t)l > 0x10000 || code_source((uint16_t)(p + l - 1)) != src || code_source((uint16_t)p) != src) break;
        if (len + l > 250) break;
        for (int i = 0; i < l; i++) out[len + i] = RD((uint16_t)(p + i));
        len += l; nins++;
        uint8_t b1 = l > 1 ? out[len - l + 1] : 0, b2 = l > 2 ? out[len - l + 2] : 0;
        int f = m6502_ops[op].flow;
        uint16_t next = (uint16_t)(p + l);
        if (f == F_BRANCH && *ntg < 59) { targets[(*ntg)++] = (uint16_t)(next + (int8_t)b1); targets[(*ntg)++] = next; }
        if ((f == F_JMP || f == F_JSR) && *ntg < 60) targets[(*ntg)++] = b1 | (b2 << 8);
        if (f == F_JSR && *ntg < 60) targets[(*ntg)++] = next;
        p = next;
        if (ends_block(op) || nins >= MAX_INS || p >= 0x10000) {
            if (!ends_block(op) && p < 0x10000 && *ntg < 60) targets[(*ntg)++] = (int)p;
            break;
        }
    }
    return len;
}

/* blocks are keyed by their instructions (address, source, length, opcodes);
   operand bytes that differ between sightings become run-time reads */
static uint64_t skel_hash(uint16_t addr, int src, const uint8_t *bytes, int len) {
    uint64_t h = fnv((const uint8_t *)&addr, 2, 1469598103934665603ull ^ (uint64_t)src ^ ((uint64_t)len << 40));
    for (int p = 0; p < len; p += m6502_ops[bytes[p]].len) h = fnv(&bytes[p], 1, h);
    return h;
}
static int same_skel(const Blk *b, uint16_t addr, int src, const uint8_t *bytes, int len) {
    if (b->addr != addr || b->src != src || b->len != len) return 0;
    const uint8_t *o = pool + b->off;
    for (int p = 0; p < len; p += m6502_ops[bytes[p]].len) if (o[p] != bytes[p]) return 0;
    return 1;
}
static int add_block(uint16_t addr, int src, const uint8_t *bytes, int len) {
    if (len <= 0) return 0;
    uint64_t h = skel_hash(addr, src, bytes, len);
    if (!hcap || (size_t)nblk * 2 >= hcap) {
        size_t nc = hcap ? hcap * 2 : 1 << 16;
        int32_t *nt = (int32_t *)malloc(nc * sizeof *nt);
        for (size_t i = 0; i < nc; i++) nt[i] = -1;
        for (int i = 0; i < nblk; i++) {
            size_t k = blk[i].hash & (nc - 1);
            while (nt[k] >= 0) k = (k + 1) & (nc - 1);
            nt[k] = i;
        }
        free(htab); htab = nt; hcap = nc;
    }
    size_t k = h & (hcap - 1);
    while (htab[k] >= 0) {
        Blk *b = &blk[htab[k]];
        if (b->hash == h && same_skel(b, addr, src, bytes, len)) {
            /* known instructions: mark operand bytes that changed as varying */
            int changed = 0;
            for (int i = 0; i < len; i++)
                if (!pool[b->moff + i] && pool[b->off + i] != bytes[i]) { pool[b->moff + i] = 1; changed = 1; }
            return changed;
        }
        k = (k + 1) & (hcap - 1);
    }
    if (nblk == capblk) { capblk = capblk ? capblk * 2 : 4096; blk = (Blk *)realloc(blk, (size_t)capblk * sizeof *blk); }
    if (npool + 2 * (size_t)len > cappool) { cappool = cappool ? cappool * 2 : 1 << 20; while (cappool < npool + 2 * (size_t)len) cappool *= 2; pool = (uint8_t *)realloc(pool, cappool); }
    memcpy(pool + npool, bytes, (size_t)len);
    memset(pool + npool + len, 0, (size_t)len);
    blk[nblk].addr = addr; blk[nblk].src = (uint8_t)src; blk[nblk].len = (uint8_t)len;
    blk[nblk].off = (uint32_t)npool; blk[nblk].moff = (uint32_t)(npool + len); blk[nblk].hash = h;
    npool += 2 * (size_t)len;
    htab[k] = nblk++;
    if (src == SRC_RAM) rc_ram_blocks++; else rc_rom_blocks++;
    return 1;
}

static void discover(uint16_t addr) {
    static int work[4096]; int nw = 0;
    int budget = 256;
    work[nw++] = addr;
    while (nw && budget-- > 0) {
        uint16_t a = (uint16_t)work[--nw];
        int src = code_source(a);
        if (src < 0 || (src != SRC_RAM && rom_seen[src][a])) continue;
        uint8_t bytes[256]; int tg[64], ntg;
        int len = scan_block(a, bytes, tg, &ntg);
        if (!len) continue;
        if (src != SRC_RAM) rom_seen[src][a] = 1;
        if (!add_block(a, src, bytes, len)) continue;
        for (int i = 0; i < ntg && nw < 4096; i++) {
            uint16_t t = (uint16_t)tg[i];
            int ts = code_source(t);
            if (ts < 0 || (ts != SRC_RAM && rom_seen[ts][t])) continue;
            work[nw++] = t;
        }
    }
}

static void hook(uint16_t p) {
    if (!have_expect || p != expect_next) discover(p);
    expect_next = (uint16_t)(p + m6502_ops[RD(p)].len);
    have_expect = 1;
}

void rc_reset(void) {
    free(blk); blk = 0; nblk = capblk = 0;
    free(pool); pool = 0; npool = cappool = 0;
    free(htab); htab = 0; hcap = 0;
    memset(rom_seen, 0, sizeof rom_seen);
    rc_ram_blocks = rc_rom_blocks = 0;
}
void rc_trace_begin(void) { trace_hook = hook; have_expect = 0; }
void rc_trace_end(void) { trace_hook = 0; }
int rc_block_count(void) { return nblk; }

/* ---------------- emitter ---------------- */
static void subst(FILE *f, const char *t, uint16_t at, uint8_t b1, uint8_t b2, int d1, int d2) {
    for (const char *p = t; *p; p++) {
        if (*p != '@') { fputc(*p, f); continue; }
        if (!strncmp(p, "@B1", 3)) { if (d1) fprintf(f, "ram[0x%04X]", (uint16_t)(at + 1)); else fprintf(f, "0x%02X", b1); p += 2; }
        else if (!strncmp(p, "@B2", 3)) { if (d2) fprintf(f, "ram[0x%04X]", (uint16_t)(at + 2)); else fprintf(f, "0x%02X", b2); p += 2; }
        else if (!strncmp(p, "@PC", 3)) { fprintf(f, "0x%04X", at); p += 2; }
        else fputc(*p, f);
    }
}
static int ins_index(const Blk *b, uint16_t target) {   /* instruction number at target, or -1 */
    const uint8_t *bytes = pool + b->off;
    int p = b->addr, end = b->addr + b->len, k = 0;
    while (p < end) {
        if (p == target) return k;
        p += m6502_ops[bytes[p - b->addr]].len; k++;
    }
    return -1;
}
static void emit_block(FILE *f, int idx, const Blk *b) {
    const uint8_t *bytes = pool + b->off;
    int ram_blk = b->src == SRC_RAM;
    uint8_t p0 = (uint8_t)(b->addr >> 8), p1 = (uint8_t)((b->addr + b->len - 1) >> 8);
    int nins = 0;
    for (int p = b->addr; p < b->addr + b->len; p += m6502_ops[bytes[p - b->addr]].len) nins++;
    fprintf(f, "static void b%d(int e){", idx);
    if (ram_blk) fprintf(f, " uint32_t g0=pgen[%u],g1=pgen[%u];", p0, p1);
    fprintf(f, " switch(e){");
    for (int i = 0; i < nins; i++) fprintf(f, "case %d:goto L%d;", i, i);
    fprintf(f, "default:return;}\n");
    int p = b->addr, end = b->addr + b->len, k = 0;
    while (p < end) {
        uint8_t op = bytes[p - b->addr];
        const M6502Op *o = &m6502_ops[op];
        uint8_t b1 = o->len > 1 ? bytes[p + 1 - b->addr] : 0, b2 = o->len > 2 ? bytes[p + 2 - b->addr] : 0;
        const uint8_t *mask = pool + b->moff;
        int d1 = o->len > 1 && mask[p + 1 - b->addr], d2 = o->len > 2 && mask[p + 2 - b->addr];
        uint16_t next = (uint16_t)(p + o->len);
        int last = p + o->len >= end;
        fprintf(f, " L%d: /*%04X %s*/ ", k++, p, o->name);
        subst(f, o->tmpl, (uint16_t)p, b1, b2, d1, d2);
        if (o->flow == F_BRANCH || o->flow == F_JMP) {
            uint16_t t = o->flow == F_JMP ? (uint16_t)(b1 | (b2 << 8)) : (uint16_t)(next + (int8_t)b1);
            int ti = (d1 || d2) ? -1 : ins_index(b, t);   /* a target that changes at run time: leave the block */
            if (o->flow == F_BRANCH) fprintf(f, " if(pc!=0x%04X){", next);
            if (ti >= 0) {
                fprintf(f, " if(cyc<ev_cyc");
                if (ram_blk) fprintf(f, "&&pgen[%u]==g0&&pgen[%u]==g1", p0, p1);
                fprintf(f, ") goto L%d;", ti);
            }
            fprintf(f, " return;");
            if (o->flow == F_BRANCH) fprintf(f, "}");
        } else if (o->flow != F_NONE) {
            fprintf(f, " return;");
        }
        if (!last && (o->flow == F_NONE || o->flow == F_BRANCH)) {
            fprintf(f, " if(cyc>=ev_cyc) return;");
            if (ram_blk && o->writes) fprintf(f, " if(pgen[%u]!=g0||pgen[%u]!=g1) return;", p0, p1);
        }
        fputc('\n', f);
        p += o->len;
    }
    if (ram_blk) fprintf(f, " (void)g0;(void)g1;");
    fprintf(f, "}\n");
}

/* Drop blocks that add nothing (every instruction already in a longer kept block). */
static uint64_t *cov; static size_t covcap, covn;
static int cov_has_add(uint64_t key, int add) {
    if (!key) key = 1;
    if (add && (covn + 1) * 2 > covcap) {
        size_t nc = covcap ? covcap * 2 : 1 << 18;
        uint64_t *nt = (uint64_t *)calloc(nc, sizeof *nt);
        for (size_t i = 0; i < covcap; i++) if (cov[i]) {
            size_t k = (size_t)(cov[i] * 0x9E3779B97F4A7C15ull) & (nc - 1);
            while (nt[k]) k = (k + 1) & (nc - 1);
            nt[k] = cov[i];
        }
        free(cov); cov = nt; covcap = nc;
    }
    if (!covcap) return 0;
    size_t k = (size_t)(key * 0x9E3779B97F4A7C15ull) & (covcap - 1);
    while (cov[k]) { if (cov[k] == key) return 1; k = (k + 1) & (covcap - 1); }
    if (add) { cov[k] = key; covn++; }
    return 0;
}
static uint64_t ins_key(const Blk *b, int p, int len) {
    uint8_t t[3];
    for (int i = 0; i < len; i++) t[i] = pool[b->moff + (p - b->addr) + i] ? 0xA5 : pool[b->off + (p - b->addr) + i];
    uint64_t h = fnv(t, len, 1469598103934665603ull);
    return (h & 0xFFFFFFFFFFull) | ((uint64_t)p << 40) | ((uint64_t)b->src << 56);
}
static Blk *sort_base;
static int by_len_desc(const void *x, const void *y) {
    const Blk *a = &sort_base[*(const int *)x], *b = &sort_base[*(const int *)y];
    if (a->len != b->len) return b->len - a->len;
    return *(const int *)x - *(const int *)y;
}
static uint8_t *compute_keep(void) {
    uint8_t *keep = (uint8_t *)calloc((size_t)nblk + 1, 1);
    int *order = (int *)malloc(sizeof(int) * ((size_t)nblk + 1));
    for (int i = 0; i < nblk; i++) order[i] = i;
    sort_base = blk;
    qsort(order, (size_t)nblk, sizeof(int), by_len_desc);
    free(cov); cov = 0; covcap = covn = 0;
    for (int oi = 0; oi < nblk; oi++) {
        const Blk *b = &blk[order[oi]];
        const uint8_t *bytes = pool + b->off;
        int p = b->addr, end = b->addr + b->len, all = 1;
        while (p < end) {
            int l = m6502_ops[bytes[p - b->addr]].len;
            if (!cov_has_add(ins_key(b, p, l), 0)) { all = 0; break; }
            p += l;
        }
        if (all) continue;
        keep[order[oi]] = 1;
        for (p = b->addr; p < end; p += m6502_ops[bytes[p - b->addr]].len)
            cov_has_add(ins_key(b, p, m6502_ops[bytes[p - b->addr]].len), 1);
    }
    free(order); free(cov); cov = 0; covcap = covn = 0;
    return keep;
}

int rc_emit(const char *dir, int per_file) {
    uint8_t *keep = compute_keep();
    int nk = 0;
    for (int i = 0; i < nblk; i++) if (keep[i]) blk[nk++] = blk[i];
    free(keep);
    rc_emitted = nk;
    nblk = nk;
    int nparts = (nblk + per_file - 1) / per_file;
    for (int part = 0; part < nparts; part++) {
        char nm[1024]; snprintf(nm, sizeof nm, "%s/blocks_%d.c", dir, part);
        FILE *f = fopen(nm, "w");
        if (!f) return -1;
        fprintf(f, "/* Recompiled 6502 blocks (generated). */\n#include \"blocks_rt.h\"\n#include \"c64.h\"\n");
        int a = part * per_file, e = a + per_file; if (e > nblk) e = nblk;
        size_t boff = 0;
        for (int i = a; i < e; i++) emit_block(f, i, &blk[i]);
        fprintf(f, "static const uint8_t bytes_[] = {");
        for (int i = a; i < e; i++)
            for (int k = 0; k < blk[i].len; k++) fprintf(f, "%s%u", (i == a && k == 0) ? "" : ",", pool[blk[i].off + k]);
        if (a == e) fprintf(f, "0");
        fprintf(f, "};\nstatic const uint8_t masks_[] = {");
        for (int i = a; i < e; i++)
            for (int k = 0; k < blk[i].len; k++) fprintf(f, "%s%u", (i == a && k == 0) ? "" : ",", pool[blk[i].moff + k]);
        if (a == e) fprintf(f, "0");
        fprintf(f, "};\nstatic const BlockDesc tab_[] = {\n");
        int nent = 0;
        for (int i = a; i < e; i++) {
            const uint8_t *bytes = pool + blk[i].off;
            int p = blk[i].addr, endb = blk[i].addr + blk[i].len, k = 0;
            while (p < endb) {
                fprintf(f, "{0x%04X,%u,%u,0x%04X,%u,%d,b%d},\n", p, blk[i].src, (unsigned)blk[i].len, blk[i].addr, (unsigned)boff, k, i);
                p += m6502_ops[bytes[p - blk[i].addr]].len; k++; nent++;
            }
            boff += blk[i].len;
        }
        fprintf(f, "};\nconst BlockPart blk_part_%d = {tab_, %d, bytes_, masks_};\n", part, nent);
        fclose(f);
    }
    char nm[1024]; snprintf(nm, sizeof nm, "%s/blocks_index.c", dir);
    FILE *f = fopen(nm, "w");
    if (!f) return -1;
    fprintf(f, "#include \"blocks_rt.h\"\n");
    for (int i = 0; i < nparts; i++) fprintf(f, "extern const BlockPart blk_part_%d;\n", i);
    fprintf(f, "const BlockPart *const blk_parts[] = {");
    for (int i = 0; i < nparts; i++) fprintf(f, "&blk_part_%d,", i);
    fprintf(f, "0};\n");
    fclose(f);
    free(htab); htab = 0; hcap = 0;
    return nparts;
}

