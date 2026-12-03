/* Runs Klaus Dormann's 6502 functional test on the interpreter.
   Usage: cputest 6502_functional_test.bin [success_addr] */
#include "../src/m6502.h"
#include <stdio.h>
#include <stdlib.h>

uint8_t ram[65536];
uint8_t *rd_page[256], *wr_page[256];
uint32_t pgen[256];
uint8_t io_read(uint16_t a) { return ram[a]; }
void io_write(uint16_t a, uint8_t v) { ram[a] = v; }

int main(int argc, char **argv) {
    FILE *f = fopen(argv[1], "rb");
    if (!f) { perror(argv[1]); return 2; }
    fread(ram, 1, 65536, f);
    fclose(f);
    unsigned ok_at = argc > 2 ? (unsigned)strtoul(argv[2], 0, 16) : 0x3469;
    for (int i = 0; i < 256; i++) rd_page[i] = wr_page[i] = ram + i * 256;
    pc = 0x0400;
    uint16_t last = 0xFFFF;
    long n = 0;
    for (;;) {
        cpu_step(); n++;
        if (pc == last) break;   /* the test loops on itself on success or failure */
        last = pc;
    }
    printf("stopped at $%04X after %ld instructions, %lld cycles: %s\n", pc, n, (long long)cyc,
           pc == ok_at ? "ALL TESTS PASSED" : "FAILED");
    return pc != ok_at;
}
