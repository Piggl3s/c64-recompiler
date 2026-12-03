/* 6510 register storage, reset and interrupts. */
#include "m6502.h"

uint8_t rA, rX, rY, rS = 0xFD;
uint16_t pc;
uint8_t fN, fZ = 1, fV, fC, fI = 1, fD;
int64_t cyc, ev_cyc;
int cpu_jammed;

void cpu_reset(void) {
    rS = 0xFD; fI = 1; fD = 0; cpu_jammed = 0;
    pc = (uint16_t)(RD(0xFFFC) | (RD(0xFFFD) << 8));
    cyc += 7;
}
static void interrupt(uint16_t vec) {
    PUSH(pc >> 8); PUSH(pc & 0xFF); PUSH((get_p() & ~0x10) | 0x20);
    fI = 1;
    pc = (uint16_t)(RD(vec) | (RD((uint16_t)(vec + 1)) << 8));
    cyc += 7;
    cpu_jammed = 0;
}
void cpu_irq(void) { interrupt(0xFFFE); }
void cpu_nmi(void) { interrupt(0xFFFA); }
