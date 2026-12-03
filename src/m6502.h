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

#include "m6502_alu.h"

void cpu_step(void);                     /* one instruction (interpreter) */
void cpu_reset(void);
void cpu_irq(void);                      /* take an IRQ (7 cycles) */
void cpu_nmi(void);
#endif
