/* The 1541's 6502. The interpreter in d6502_interp.c is generated from the
   same description as the C64's; here the register names it uses are mapped
   onto the drive's own state, and memory goes through the drive's map. */
#ifndef D6502_H
#define D6502_H
#include <stdint.h>
#include <string.h>

typedef struct {
    uint8_t a, x, y, s, n, z, v, c, i, d;
    uint16_t pc;
    int64_t cyc, ev;                 /* drive cycles (1 MHz); ev: when to look at interrupts again */
    int jam;
} DriveCpu;
extern DriveCpu dcpu;
extern uint8_t drv_ram[2048];
uint8_t drv_rd(uint16_t a);
void drv_wr(uint16_t a, uint8_t v);
void drv_step(void);
extern const uint8_t drv_op_cycles[256];

#ifndef D6502_NO_MACROS
#define rA dcpu.a
#define rX dcpu.x
#define rY dcpu.y
#define rS dcpu.s
#define fN dcpu.n
#define fZ dcpu.z
#define fV dcpu.v
#define fC dcpu.c
#define fI dcpu.i
#define fD dcpu.d
#define pc dcpu.pc
#define cyc dcpu.cyc
#define ev_cyc dcpu.ev
#define cpu_jammed dcpu.jam
#define RD(a_) drv_rd((uint16_t)(a_))
#define WR(a_, v_) drv_wr((uint16_t)(a_), (uint8_t)(v_))
#define RDZ(a_) (drv_ram[(a_) & 0xFF])
#define WRZ(a_, v_) (drv_ram[(a_) & 0xFF] = (uint8_t)(v_))
#define RD16ZP(z_) ((uint16_t)(drv_ram[(z_) & 0xFF] | (drv_ram[((z_) + 1) & 0xFF] << 8)))
#define PUSH(v_) do { drv_ram[0x100 | rS] = (uint8_t)(v_); rS--; } while (0)
#define PULL() (drv_ram[0x100 | (uint8_t)(++rS)])

#include "m6502_alu.h"
#endif /* D6502_NO_MACROS */
#endif
