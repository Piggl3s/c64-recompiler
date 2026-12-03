/* Recompiled code blocks: lookup and validation (see blocks_rt.c). */
#ifndef BLOCKS_RT_H
#define BLOCKS_RT_H
#include <stdint.h>
typedef struct {
    uint16_t addr;           /* this entry point */
    uint8_t src, len;        /* source (RAM / BASIC / KERNAL) and the whole block's length */
    uint16_t start;          /* where the block begins: all of it is checked, whatever the entry point,
                                because loops inside the block can jump back before the entry */
    uint32_t bytes;          /* offset of the block's first byte in the part's byte pool */
    int entry;               /* instruction number inside the block function */
    void (*fn)(int);
} BlockDesc;
typedef struct { const BlockDesc *blocks; int count; const uint8_t *bytes, *masks; } BlockPart;   /* masks: 1 = operand byte read at run time */
extern const BlockPart *const blk_parts[];   /* NULL-terminated */
int blk_try(void);           /* run recompiled code at pc if a valid block exists; 1 if it ran */
void blocks_init(void);
int blocks_loaded(void);
extern int use_blocks;
extern long blk_runs, blk_misses;
#endif
