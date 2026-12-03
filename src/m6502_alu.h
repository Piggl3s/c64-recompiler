/* Flags and arithmetic of the 6502, written in terms of the register names
   (rA, fC, ...). Included by the C64's CPU (m6502.h) and by the 1541's
   (d6502.h), whose register names are macros for the drive's own state. */
#ifndef M6502_ALU_INCLUDED
#define M6502_ALU_INCLUDED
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
#endif
