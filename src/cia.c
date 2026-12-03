/* CIA 6526 x2. CIA 1: keyboard, joysticks, IRQ. CIA 2: VIC bank, serial
   bus (nothing attached; disks are loaded through the KERNAL), NMI.
   Timers are brought up to date lazily (on access and at scheduled
   underflows) rather than every cycle. */
#ifdef DBG_XFER
#include <stdio.h>
#endif
#include "c64.h"

Cia cia1, cia2;
uint8_t kbd_rows(uint8_t pa_out);
uint8_t kbd_cols(uint8_t pb_out);

void cia_reset(Cia *c) {
    memset(c, 0, sizeof *c);
    c->ta = c->tb = c->ta_latch = c->tb_latch = 0xFFFF;
    c->last = cyc;
    c->tod[3] = 1;   /* 1 AM */
    if (c == &cia2) vic_set_bank(3);   /* port A floats high: bank 0 */
}

static void set_irq(Cia *c) {
    int on = (c->icr_data & c->icr_mask & 0x1F) != 0;
    if (on) c->icr_data |= 0x80;
    c->irq = on;
}

/* run a timer for 'steps' counts; returns how many times it underflowed */
static int64_t count(uint16_t *t, uint16_t latch, uint8_t *cr, int64_t steps) {
    int64_t unders = 0;
    while (steps > 0) {
        if (steps <= *t) { *t = (uint16_t)(*t - steps); break; }
        steps -= (int64_t)*t + 1;
        *t = latch;
        unders++;
        if (*cr & 8) { *cr &= (uint8_t)~1; break; }        /* one-shot: stop */
        if (steps > (int64_t)latch + 1) {                  /* skip whole periods at once */
            int64_t k = steps / ((int64_t)latch + 1);
            unders += k; steps -= k * ((int64_t)latch + 1);
        }
    }
    return unders;
}

void cia_update(Cia *c, int64_t now) {
    int64_t n = now - c->last;
    if (n <= 0) return;
    c->last = now;
    int64_t ua = 0;
    if ((c->cra & 1) && !(c->cra & 0x20)) {
        ua = count(&c->ta, c->ta_latch, &c->cra, n);
        if (ua) c->icr_data |= 1;
    }
    if (c->crb & 1) {
        int mode = (c->crb >> 5) & 3;                       /* 0 = cycles, 2/3 = timer A underflows */
        int64_t steps = mode == 0 ? n : mode >= 2 ? ua : 0;
        if (steps && count(&c->tb, c->tb_latch, &c->crb, steps)) c->icr_data |= 2;
    }
    set_irq(c);
}

int64_t cia_next_event(Cia *c) {
    int64_t e = INT64_MAX;
    if ((c->cra & 1) && !(c->cra & 0x20) && ((c->icr_mask & 1) || ((c->crb & 0x41) == 0x41)))
        e = c->last + c->ta + 1;
    if ((c->crb & 0x61) == 0x01 && (c->icr_mask & 2)) {
        int64_t t = c->last + c->tb + 1;
        if (t < e) e = t;
    }
    return e;
}

static uint8_t bcd_inc(uint8_t v, uint8_t wrap_to, uint8_t limit, int *carry) {
    uint8_t lo = (uint8_t)((v & 0x0F) + 1), hi = (uint8_t)(v >> 4);
    if (lo > 9) { lo = 0; hi++; }
    uint8_t r = (uint8_t)((hi << 4) | lo);
    *carry = 0;
    if (r == limit) { r = wrap_to; *carry = 1; }
    return r;
}
void cia_tod_tick(Cia *c) {
    if (c->tod_stopped) return;
    int carry;
    c->tod[0] = (uint8_t)((c->tod[0] + 1) % 10);
    if (c->tod[0] == 0) {
        c->tod[1] = bcd_inc(c->tod[1], 0, 0x60, &carry);
        if (carry) {
            c->tod[2] = bcd_inc(c->tod[2], 0, 0x60, &carry);
            if (carry) {
                uint8_t pm = c->tod[3] & 0x80, h = c->tod[3] & 0x1F;
                h = bcd_inc(h, 1, 0x13, &carry);
                if (h == 0x12) pm ^= 0x80;
                c->tod[3] = (uint8_t)(h | pm);
            }
        }
    }
    if (!memcmp(c->tod, c->tod_alarm, 4)) { c->icr_data |= 4; set_irq(c); ev_cyc = cyc; }
}

uint8_t cia_read(Cia *c, int which, uint8_t r) {
    cia_update(c, cyc);
    switch (r) {
    case 0: {
        uint8_t v = (uint8_t)(c->pra | ~c->ddra);
        if (which == 1) {
            v &= (uint8_t)~kbd_cols((uint8_t)(c->prb | ~c->ddrb));
            v &= (uint8_t)~(joy[1] & 0x1F);
        } else {
            if (drive_active) { drive_sync_read(cyc); v = (uint8_t)((v & 0x3F) | iec_c64_in());
#ifdef DBG_XFER
                { extern FILE *xfer_log; extern int64_t drive_time_of(int64_t); extern uint16_t pc;
                  if (xfer_log && pc >= 0x05AF && pc <= 0x05C0) fprintf(xfer_log, "R %lld %d%d\n", (long long)drive_time_of(cyc), (v >> 6) & 1, (v >> 7) & 1); }
#endif
            }
            else v = (uint8_t)((v & 0x3F) | 0xC0);         /* serial CLK/DATA in: no device pulling them */
        }
        return v; }
    case 1: {
        uint8_t v = (uint8_t)(c->prb | ~c->ddrb);
        if (which == 1) {
            v &= (uint8_t)~kbd_rows((uint8_t)(c->pra | ~c->ddra));
            v &= (uint8_t)~(joy[0] & 0x1F);
        }
        return v; }
    case 2: return c->ddra;
    case 3: return c->ddrb;
    case 4: return (uint8_t)c->ta;
    case 5: return (uint8_t)(c->ta >> 8);
    case 6: return (uint8_t)c->tb;
    case 7: return (uint8_t)(c->tb >> 8);
    case 8: { uint8_t v = c->tod_latched ? c->tod_latch[0] : c->tod[0]; c->tod_latched = 0; return v; }
    case 9: return c->tod_latched ? c->tod_latch[1] : c->tod[1];
    case 10: return c->tod_latched ? c->tod_latch[2] : c->tod[2];
    case 11: memcpy(c->tod_latch, c->tod, 4); c->tod_latched = 1; return c->tod[3];
    case 12: return c->sdr;
    case 13: { uint8_t v = c->icr_data; c->icr_data = 0; c->irq = 0; return v; }
    case 14: return c->cra & (uint8_t)~0x10;
    case 15: return c->crb & (uint8_t)~0x10;
    }
    return 0xFF;
}

void cia_write(Cia *c, int which, uint8_t r, uint8_t v) {
    cia_update(c, cyc);
    switch (r) {
    case 0: c->pra = v;
            if (which == 2) { vic_set_bank((uint8_t)~(c->pra | ~c->ddra) & 3); if (drive_active) drive_sync(cyc); iec_c64_out((uint8_t)(c->pra | ~c->ddra)); }
            break;
    case 1: c->prb = v; break;
    case 2: c->ddra = v;
            if (which == 2) { vic_set_bank((uint8_t)~(c->pra | ~c->ddra) & 3); if (drive_active) drive_sync(cyc); iec_c64_out((uint8_t)(c->pra | ~c->ddra)); }
            break;
    case 3: c->ddrb = v; break;
    case 4: c->ta_latch = (uint16_t)((c->ta_latch & 0xFF00) | v); break;
    case 5: c->ta_latch = (uint16_t)((c->ta_latch & 0x00FF) | (v << 8));
            if (!(c->cra & 1)) c->ta = c->ta_latch; break;
    case 6: c->tb_latch = (uint16_t)((c->tb_latch & 0xFF00) | v); break;
    case 7: c->tb_latch = (uint16_t)((c->tb_latch & 0x00FF) | (v << 8));
            if (!(c->crb & 1)) c->tb = c->tb_latch; break;
    case 8: case 9: case 10: case 11: {
        int i = r - 8;
        uint8_t m = i == 0 ? 0x0F : i == 3 ? 0x9F : 0x7F;
        if (c->crb & 0x80) c->tod_alarm[i] = v & m;
        else {
            c->tod[i] = v & m;
            if (i == 3) c->tod_stopped = 1;               /* stopped until tenths are written */
            if (i == 0) c->tod_stopped = 0;
        }
        break; }
    case 12: c->sdr = v; c->icr_data |= 8; break;        /* the byte "goes out" at once */
    case 13:
        if (v & 0x80) c->icr_mask |= v & 0x1F;
        else c->icr_mask &= (uint8_t)~(v & 0x1F);
        break;
    case 14: c->cra = v; if (v & 0x10) c->ta = c->ta_latch; break;
    case 15: c->crb = v; if (v & 0x10) c->tb = c->tb_latch; break;
    }
    c->last = cyc;
    set_irq(c);
}
