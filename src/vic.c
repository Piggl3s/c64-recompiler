/* VIC-II (6569, PAL). Works a raster line at a time: at the start of each
   line it decides badlines, sprite DMA and the cycles it takes from the CPU;
   when the line ends it is drawn, with register writes made during the line
   applied at the horizontal position where they happened (raster bars,
   colour splits). */
#include "c64.h"

static const uint32_t palette[16] = {
    0x000000, 0xFFFFFF, 0x68372B, 0x70A4B2, 0x6F3D86, 0x588D43, 0x352879, 0xB8C76F,
    0x6F4F25, 0x433900, 0x9A6759, 0x444444, 0x6C6C6C, 0x9AD284, 0x6C5EB5, 0x959595};

static uint8_t reg[64];          /* live registers */
static uint8_t lreg[64];         /* registers at the start of the line being drawn */
static struct { uint8_t cyc, r, v; } wlog[256];
static int nlog;
static int line;                 /* current raster line */
static int64_t line_start;
static uint16_t raster_cmp;
static uint8_t irq_flags;        /* $D019 low bits */
static int bank;                 /* 0..3, from CIA 2 */
static int den_latched, badline, display_state, vborder;
static unsigned vc, vcbase, rc;
static uint8_t cbuf[40], colbuf[40];
/* sprites */
static int spr_dma[8], spr_mcbase[8], spr_yexp_ff[8];
static uint32_t spr_data[8];     /* the 24 bits shown on the current line */
static uint8_t spr_on_line;      /* sprites displayed on the current line */
static uint8_t coll_ss, coll_sb; /* $D01E / $D01F */
/* cycles taken from the CPU on this line */
static struct { int64_t start; int len; } stall[4];
static int nstall, stall_next;

static inline uint8_t vmem(unsigned a) {
    a &= 0x3FFF;
    if (!(bank & 1) && (a & 0x3000) == 0x1000) return rom_char[a & 0x0FFF];
    return ram[(unsigned)bank * 0x4000 + a];
}
void vic_set_bank(int b) { bank = b & 3; }
int vic_line(void) { return (int)((cyc - frame_start) / CYC_PER_LINE) % LINES; }
int vic_irq(void) { return (irq_flags & reg[0x1A] & 0x0F) != 0; }

void vic_reset(void) {
    memset(reg, 0, sizeof reg); memset(lreg, 0, sizeof lreg);
    nlog = 0; line = 0; raster_cmp = 0; irq_flags = 0; bank = 0;
    den_latched = badline = display_state = 0; vborder = 1;
    vc = vcbase = rc = 0;
    memset(spr_dma, 0, sizeof spr_dma); memset(spr_mcbase, 0, sizeof spr_mcbase);
    coll_ss = coll_sb = 0; nstall = stall_next = 0;
    line_start = cyc;
}

static void raise(uint8_t bit) { irq_flags |= bit; if (reg[0x1A] & bit) ev_cyc = cyc; }

uint8_t vic_read(uint8_t r) {
    switch (r) {
    case 0x11: return (uint8_t)((reg[0x11] & 0x7F) | ((vic_line() & 0x100) >> 1));
    case 0x12: return (uint8_t)vic_line();
    case 0x13: case 0x14: return 0;
    case 0x16: return reg[0x16] | 0xC0;
    case 0x18: return reg[0x18] | 0x01;
    case 0x19: return (uint8_t)(irq_flags | 0x70 | (vic_irq() ? 0x80 : 0));
    case 0x1A: return reg[0x1A] | 0xF0;
    case 0x1E: { uint8_t v = coll_ss; coll_ss = 0; return v; }
    case 0x1F: { uint8_t v = coll_sb; coll_sb = 0; return v; }
    default:
        if (r >= 0x20 && r <= 0x2E) return reg[r] | 0xF0;
        if (r > 0x2E) return 0xFF;
        return reg[r];
    }
}
void vic_write(uint8_t r, uint8_t v) {
    if (r > 0x2E) return;
    int64_t c = cyc - 1 - line_start;                  /* the store's last cycle, within the line */
    if (c < 0) c = 0;
    if (c > 62) c = 62;
    if (nlog < 256) { wlog[nlog].cyc = (uint8_t)c; wlog[nlog].r = r; wlog[nlog].v = v; nlog++; }
    switch (r) {
    case 0x11: case 0x12: {
        reg[r] = v;
        uint16_t old = raster_cmp;
        raster_cmp = (uint16_t)(reg[0x12] | ((reg[0x11] & 0x80) << 1));
        if (raster_cmp != old && raster_cmp == vic_line()) raise(1);
        if (r == 0x11 && line == 0x30 && (v & 0x10)) den_latched = 1;
        return; }
    case 0x19: irq_flags &= (uint8_t)~(v & 0x0F); return;   /* acknowledge */
    case 0x1A: reg[r] = v & 0x0F; if (vic_irq()) ev_cyc = cyc; return;
    case 0x1E: case 0x1F: return;
    default: reg[r] = v;
    }
}

/* ---------------- drawing ---------------- */
static inline unsigned spr_x(int i, const uint8_t *R) {
    return (unsigned)(R[i * 2] | ((R[0x10] >> i) & 1) << 8);
}
/* the sprite pixels for this line: colour index, which sprite, behind-graphics flag */
static int8_t sp_col[512];
static uint8_t sp_mask[512], sp_bg[512];
static void build_sprites(const uint8_t *R) {
    memset(sp_mask, 0, sizeof sp_mask);
    if (!spr_on_line) return;
    for (int i = 7; i >= 0; i--) {
        if (!(spr_on_line & (1 << i))) continue;
        unsigned x0 = spr_x(i, R);
        int xexp = (R[0x1D] >> i) & 1, mc = (R[0x1C] >> i) & 1, behind = (R[0x1B] >> i) & 1;
        uint32_t d = spr_data[i];
        int w = xexp ? 48 : 24;
        for (int px = 0; px < w; px++) {
            int bit = xexp ? px >> 1 : px;
            int col;
            if (mc) {
                int pair = (d >> (22 - (bit & ~1))) & 3;
                if (!pair) continue;
                col = pair == 1 ? R[0x25] : pair == 2 ? R[0x27 + i] : R[0x26];
            } else {
                if (!((d >> (23 - bit)) & 1)) continue;
                col = R[0x27 + i];
            }
            unsigned x = (x0 + (unsigned)px) % 504;    /* sprite X runs 0..503 across the line */
            sp_mask[x] |= (uint8_t)(1 << i);
            sp_col[x] = (int8_t)(col & 15);
            sp_bg[x] = (uint8_t)behind;
        }
    }
}

static void draw_line(int L) {
    int y = L - FIRST_LINE;
    uint8_t R[64];
    memcpy(R, lreg, sizeof R);
    build_sprites(R);
    uint8_t ss = 0, sb = 0;
    int li = 0;
    uint32_t *out = (y >= 0 && y < FB_H) ? fb + y * FB_W : 0;
    int idle = !display_state;
    int last_col = -1, last_li = -1;
    uint8_t data = 0, cv = 0, cc = 0;
    for (int sx = 0; sx < FB_W; sx++) {
        int x = sx - 8;                                 /* VIC x coordinate (-8 .. 375) */
        if (!(sx & 7)) {   /* apply register writes made before this point of the line */
            int c = 13 + sx / 8;
            while (li < nlog && wlog[li].cyc < c) { R[wlog[li].r] = wlog[li].v; li++; }
        }
        int ecm = (R[0x11] >> 6) & 1, bmm = (R[0x11] >> 5) & 1, mcm = (R[0x16] >> 4) & 1;
        int xs = R[0x16] & 7;
        /* graphics */
        int gcol = R[0x21] & 15, fg = 0;
        int gx = x - 24 - xs;
        if (gx >= 0 && gx < 320) {
            int col = gx >> 3, bit = gx & 7;
            if (col != last_col || li != last_li) {   /* fetch once per character column */
                last_col = col; last_li = li;
                cv = idle ? 0 : cbuf[col]; cc = idle ? 0 : colbuf[col];
                if (idle) data = vmem(ecm ? 0x39FF : 0x3FFF);
                else if (bmm) data = vmem((unsigned)((R[0x18] & 0x08) << 10) + ((vc + (unsigned)col) & 0x3FF) * 8 + rc);
                else data = vmem((unsigned)((R[0x18] & 0x0E) << 10) + (unsigned)(ecm ? cv & 0x3F : cv) * 8 + rc);
            }
            if (ecm && (bmm || mcm)) {             /* invalid modes show black */
                int on = mcm && !bmm && (cc & 8) ? ((data >> (6 - (bit & 6))) & 3) >= 2 : (data >> (7 - bit)) & 1;
                gcol = 0; fg = on;
            } else if (!bmm && !mcm) {               /* standard / extended colour text */
                fg = (data >> (7 - bit)) & 1;
                gcol = fg ? (idle ? 0 : cc) : (ecm ? R[0x21 + (cv >> 6)] : R[0x21]);
            } else if (!bmm) {                       /* multicolour text */
                if (cc & 8) {
                    int p = (data >> (6 - (bit & 6))) & 3;
                    fg = p >= 2;
                    gcol = p == 0 ? R[0x21] : p == 1 ? R[0x22] : p == 2 ? R[0x23] : (cc & 7);
                } else {
                    fg = (data >> (7 - bit)) & 1;
                    gcol = fg ? (cc & 7) : R[0x21];
                }
            } else if (!mcm) {                       /* hires bitmap */
                fg = (data >> (7 - bit)) & 1;
                gcol = fg ? cv >> 4 : cv & 15;
            } else {                                 /* multicolour bitmap */
                int p = (data >> (6 - (bit & 6))) & 3;
                fg = p >= 2;
                gcol = p == 0 ? R[0x21] : p == 1 ? cv >> 4 : p == 2 ? (cv & 15) : (idle ? 0 : cc);
            }
            if (idle && !ecm) gcol = fg ? 0 : (bmm ? 0 : R[0x21]);
        }
        /* sprites */
        int pix = gcol & 15;
        unsigned sxw = (unsigned)(x < 0 ? x + 504 : x);
        uint8_t m = sp_mask[sxw];
        if (m) {
            if (m & (m - 1)) ss |= m;
            if (fg) sb |= m;
            if (!(sp_bg[sxw] && fg)) pix = sp_col[sxw];
        }
        /* border */
        int left = (R[0x16] & 8) ? 24 : 31, right = (R[0x16] & 8) ? 344 : 335;
        if (vborder || x < left || x >= right) pix = R[0x20] & 15;
        if (out) out[sx] = palette[pix];
    }
    if (ss) { if (!coll_ss) raise(4); coll_ss |= ss; }
    if (sb) { if (!coll_sb) raise(2); coll_sb |= sb; }
}

/* ---------------- line events ---------------- */
static void add_stall(int from, int to) {
    if (nstall < 4 && to > from) { stall[nstall].start = line_start + from; stall[nstall].len = to - from; nstall++; }
}
int64_t vic_next_event(void) {
    return stall_next < nstall ? stall[stall_next].start : INT64_MAX;
}
void vic_stall_event(void) {
    while (stall_next < nstall && cyc >= stall[stall_next].start) {
        cyc += stall[stall_next].len;                  /* the CPU waited while the VIC used the bus */
        stall_next++;
    }
}

void vic_line_event(void) {
    /* finish the line that just ended */
    if (line >= FIRST_LINE && line < FIRST_LINE + FB_H) draw_line(line);
    /* end-of-line bookkeeping (cycle 58 and later) */
    {   /* cycle 58: VC moved on by 40 if this line fetched graphics */
        unsigned vc_end = display_state ? (vc + 40) & 0x3FF : vc;
        if (rc == 7) { vcbase = vc_end; display_state = badline; }
        if (display_state) rc = (rc + 1) & 7;
    }
    /* sprites: advance the data counters, then check which start on the next line */
    for (int i = 0; i < 8; i++) {
        if (spr_on_line & (1 << i)) {
            if (!((reg[0x17] >> i) & 1) || spr_yexp_ff[i]) spr_mcbase[i] += 3;
            if ((reg[0x17] >> i) & 1) spr_yexp_ff[i] ^= 1;
            if (spr_mcbase[i] >= 63) spr_dma[i] = 0;
        }
        if (!spr_dma[i] && ((reg[0x15] >> i) & 1) && reg[1 + i * 2] == (line & 0xFF)) {
            spr_dma[i] = 1; spr_mcbase[i] = 0; spr_yexp_ff[i] = 0;
        }
    }
    /* vertical border, checked in cycle 63 */
    {
        int top = (reg[0x11] & 8) ? 51 : 55, bottom = (reg[0x11] & 8) ? 251 : 247;
        if (line == bottom) vborder = 1;
        else if (line == top && (reg[0x11] & 0x10)) vborder = 0;
    }

    /* start the next line */
    line_start = next_line_cyc;
    next_line_cyc += CYC_PER_LINE;
    line++;
    if (line >= LINES) {
        line = 0; vcbase = 0; den_latched = 0;
        frame_start = line_start; frame_ready = 1; frame_count++;
        if (frame_count % 5 == 0) { cia_tod_tick(&cia1); cia_tod_tick(&cia2); }
    }
    memcpy(lreg, reg, sizeof lreg);
    nlog = 0;
    {   /* vertical border, checked again when the line's display area starts */
        int top = (reg[0x11] & 8) ? 51 : 55, bottom = (reg[0x11] & 8) ? 251 : 247;
        if (line == bottom) vborder = 1;
        else if (line == top && (reg[0x11] & 0x10)) vborder = 0;
    }
    if (line == 0x30 && (reg[0x11] & 0x10)) den_latched = 1;
    badline = line >= 0x30 && line <= 0xF7 && den_latched && (line & 7) == (reg[0x11] & 7);
    nstall = stall_next = 0;
    vc = vcbase;                                       /* cycle 14: VC = VCBASE on every line */
    if (badline) {
        display_state = 1; rc = 0;
        unsigned vm = (unsigned)(reg[0x18] >> 4) << 10;
        for (int i = 0; i < 40; i++) {
            cbuf[i] = vmem(vm + ((vc + (unsigned)i) & 0x3FF));
            colbuf[i] = color_ram[(vc + (unsigned)i) & 0x3FF] & 15;
        }
    }
    /* sprite data for this line, and the cycles their fetches take */
    spr_on_line = 0;
    unsigned vm = (unsigned)(reg[0x18] >> 4) << 10;
    int lo = -1, hi = -1, lo2 = -1, hi2 = -1;
    for (int i = 0; i < 8; i++) {
        if (!spr_dma[i]) continue;
        spr_on_line |= (uint8_t)(1 << i);
        unsigned p = (unsigned)vmem(vm + 0x3F8 + (unsigned)i) * 64 + (unsigned)spr_mcbase[i];
        spr_data[i] = ((uint32_t)vmem(p) << 16) | ((uint32_t)vmem(p + 1) << 8) | vmem(p + 2);
        if (i >= 3) { int c = 1 + (i - 3) * 2; if (lo < 0) lo = c; hi = c + 2; }
        else { int c = 58 + i * 2; if (lo2 < 0) lo2 = c; hi2 = c + 2; }
    }
    if (lo >= 0) add_stall(lo > 3 ? lo - 3 : 0, hi);
    if (badline) add_stall(13, 55);
    if (lo2 >= 0) add_stall(lo2 - 3, hi2 > 63 ? 63 : hi2);
    /* raster interrupt */
    if (line == raster_cmp) raise(1);
}
