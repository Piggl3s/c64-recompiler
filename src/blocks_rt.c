/* Dispatch to recompiled blocks. A block runs only if the code at pc comes
   from the same place it was compiled from (RAM or a given ROM) and, for RAM,
   holds exactly the same bytes. Otherwise the interpreter runs instead. */
#include "blocks_rt.h"
#include "c64.h"
#include <stdlib.h>
#include <string.h>

typedef struct { const BlockDesc *d; const uint8_t *bytes, *mask; uint32_t g0, g1; int8_t ok; int32_t next; } Ent;
static Ent *ent; static int nent;
static int32_t *head;   /* [3][65536] */
long blk_runs, blk_misses;

int blk_try(void) {
    if (!nent) return 0;
    int src = code_source(pc);
    if (src < 0) return 0;
    int32_t i = head[src * 65536 + pc];
    while (i >= 0) {
        Ent *e = &ent[i];
        if (src != SRC_RAM) { blk_runs++; e->d->fn(e->d->entry); return 1; }
        uint16_t st = e->d->start;
        uint8_t p0 = (uint8_t)(st >> 8), p1 = (uint8_t)((st + e->d->len - 1) >> 8);
        if (e->ok < 0 || pgen[p0] != e->g0 || pgen[p1] != e->g1) {
            int ok = 1;   /* compare the fixed bytes; operands that vary are read at run time */
            for (int k = 0; k < e->d->len && ok; k++) ok = e->mask[k] || ram[(uint16_t)(st + k)] == e->bytes[k];
            e->ok = (int8_t)ok;
            e->g0 = pgen[p0]; e->g1 = pgen[p1];
        }
        if (e->ok) { blk_runs++; e->d->fn(e->d->entry); return 1; }
        i = e->next;
    }
    blk_misses++;
    return 0;
}

void blocks_init(void) {
    nent = 0;
    for (int p = 0; blk_parts[p]; p++) nent += blk_parts[p]->count;
    if (!nent) return;
    ent = (Ent *)calloc((size_t)nent, sizeof *ent);
    head = (int32_t *)malloc(sizeof(int32_t) * 3 * 65536);
    for (int i = 0; i < 3 * 65536; i++) head[i] = -1;
    int k = 0;
    for (int p = 0; blk_parts[p]; p++)
        for (int j = 0; j < blk_parts[p]->count; j++, k++) {
            const BlockDesc *d = &blk_parts[p]->blocks[j];
            ent[k].d = d; ent[k].bytes = blk_parts[p]->bytes + d->bytes; ent[k].mask = blk_parts[p]->masks + d->bytes; ent[k].ok = -1;
            int32_t *h = &head[(d->src % 3) * 65536 + d->addr];
            ent[k].next = *h; *h = k;
        }
}
int blocks_loaded(void) { return nent; }
