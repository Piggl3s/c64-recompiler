/* The 6510 CPU: registers, memory access and ALU helpers shared by the
   interpreter (m6502_interp.c) and the recompiled blocks. */
#ifndef M6502_H
#define M6502_H
#include <stdint.h>
#include <string.h>

/* registers */
extern uint8_t rA, rX, rY, rS;
extern uint16_t pc;
/* flags: fN holds a byte whose bit 7 is N; Z is set when fZ == 0 */
extern uint8_t fN, fZ, fV, fC, fI, fD;
extern int64_t cyc, ev_cyc;      /* CPU cycles; machine events are due at ev_cyc */
extern int cpu_jammed;

/* memory: 256-byte pages, NULL = I/O (handled by io_read/io_write) */
extern uint8_t ram[65536];
extern uint8_t *rd_page[256], *wr_page[256];
extern uint32_t pgen[256];       /* bumped on every RAM write; lets recompiled code spot changes */
uint8_t io_read(uint16_t a);
void io_write(uint16_t a, uint8_t v);

static inline uint8_t RD(uint16_t a) {
    uint8_t *p = rd_page[a >> 8];
    return p ? p[a & 0xFF] : io_read(a);
}
#ifdef DBG_LOG
extern unsigned dbg_watch; void dbg_watch_hit(uint16_t a, uint8_t v);
#define WATCH(a, v) do { if ((a) == dbg_watch) dbg_watch_hit((uint16_t)(a), (uint8_t)(v)); } while (0)
#else
#define WATCH(a, v) do {} while (0)
#endif
static inline void WR(uint16_t a, uint8_t v) {
    WATCH(a, v);
    uint8_t *p = wr_page[a >> 8];
    if (p) { p[a & 0xFF] = v; pgen[a >> 8]++; }
    else io_write(a, v);
}
/* zero page: always RAM, except the processor port at $00/$01 (ram[0..1]
   always holds what reading the port returns) */
#define RDZ(a) (ram[(a) & 0xFF])
static inline void WRZ(unsigned a, uint8_t v) {
    a &= 0xFF;
    if (a < 2) io_write((uint16_t)a, v);
    else { ram[a] = v; pgen[0]++; }
}
#define RD16ZP(z) ((uint16_t)(ram[(z) & 0xFF] | (ram[((z) + 1) & 0xFF] << 8)))
#define PUSH(v) do { ram[0x100 | rS] = (uint8_t)(v); rS--; pgen[1]++; } while (0)
#define PULL() (ram[0x100 | (uint8_t)(++rS)])

static inline uint8_t get_p(void) {
    return (uint8_t)((fN & 0x80) | (fV ? 0x40 : 0) | 0x20 | (fD ? 8 : 0) | (fI ? 4 : 0) | (fZ ? 0 : 2) | (fC ? 1 : 0));
}
static inline void set_p(uint8_t p) {
    fN = p & 0x80; fV = (p >> 6) & 1; fD = (p >> 3) & 1; fI = (p >> 2) & 1; fZ = (p & 2) ? 0 : 1; fC = p & 1;
}

static inline void do_adc(uint8_t m) {
    if (!fD) {
        unsigned t = rA + m + fC;
        fV = ((~(rA ^ m) & (rA ^ t)) & 0x80) != 0;
        fC = t > 0xFF;
        rA = (uint8_t)t; fN = fZ = rA;
    } else {   /* NMOS decimal mode: Z from the binary sum, N and V from the half-adjusted one */
        unsigned lo = (rA & 0x0F) + (m & 0x0F) + fC, hi = (rA & 0xF0) + (m & 0xF0);
        fZ = (uint8_t)(rA + m + fC);
        if (lo > 9) lo += 6;
        if (lo > 0x0F) hi += 0x10;
        fN = (uint8_t)hi;
        fV = ((~(rA ^ m) & (rA ^ hi)) & 0x80) != 0;
        if (hi > 0x90) hi += 0x60;
        fC = hi > 0xFF;
        rA = (uint8_t)((hi & 0xF0) | (lo & 0x0F));
    }
}
static inline void do_sbc(uint8_t m) {
    unsigned t = (unsigned)rA - m - (fC ? 0 : 1);
    fV = (((rA ^ m) & (rA ^ t)) & 0x80) != 0;
    if (!fD) {
        fC = t < 0x100;
        rA = (uint8_t)t; fN = fZ = rA;
    } else {   /* NMOS decimal mode: flags from the binary result */
        int al = (rA & 0x0F) - (m & 0x0F) - (fC ? 0 : 1), ah = (rA >> 4) - (m >> 4);
        if (al < 0) { al -= 6; ah--; }
        if (ah < 0) ah -= 6;
        fC = t < 0x100;
        fN = fZ = (uint8_t)t;
        rA = (uint8_t)(((ah << 4) | (al & 0x0F)) & 0xFF);
    }
}
static inline void do_cmp(uint8_t r, uint8_t m) {
    unsigned t = (unsigned)r - m;
    fC = r >= m; fN = fZ = (uint8_t)t;
}
static inline void do_arr(uint8_t m) {
    rA &= m;
    rA = (uint8_t)((rA >> 1) | (fC << 7));
    fN = fZ = rA;
    fC = (rA >> 6) & 1;
    fV = ((rA >> 6) ^ (rA >> 5)) & 1;
}

void cpu_step(void);                     /* one instruction (interpreter) */
void cpu_reset(void);
void cpu_irq(void);                      /* take an IRQ (7 cycles) */
void cpu_nmi(void);
#endif
