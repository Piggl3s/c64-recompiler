#ifndef RECOMP_H
#define RECOMP_H
void rc_reset(void);
void rc_trace_begin(void);
void rc_trace_end(void);
int rc_block_count(void);
int rc_emit(const char *dir, int per_file);   /* returns number of block files */
extern int rc_ram_blocks, rc_rom_blocks, rc_emitted;
#endif
