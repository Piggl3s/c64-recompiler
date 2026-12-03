/* The Commodore 1541 disk drive, emulated in full: its own 6502 running the
   drive's DOS ROM, two 6522 VIAs (one for the serial bus, one for the disk
   mechanism), the spinning disk as GCR-encoded tracks built from the .d64,
   and the serial bus wires shared with the C64.

   The virtual drive in d64.c answers ordinary disk traffic at full speed.
   This one takes over when a game sends its own program to the drive to run
   (M-E, B-E, U3..: fast loaders), since that code needs the real hardware.
   From then on the two machines run in lockstep: the drive is brought up to
   the C64's time whenever the C64 touches the serial port, and at the end of
   every frame. */
#define D6502_NO_MACROS
#include "c64.h"
#include "d6502.h"
#include <stdlib.h>
#include <stdio.h>

DriveCpu dcpu;
uint8_t drv_ram[2048];
static const uint8_t *drv_rom;           /* 16 KB at $C000 */
int drive_active;                        /* the real drive owns the bus */
static int booted;
static int64_t c64_base, drv_base;       /* drive time = drv_base + (c64 time - c64_base) * 1000000 / 985248 */

/* ---------------- 6522 VIA ---------------- */
typedef struct {
    uint8_t orb, ora, ddrb, ddra, acr, pcr, ifr, ier, sr;
    uint16_t t1l, t2l;
    int64_t t1_zero, t2_zero;            /* drive cycle at which the counter reads 0 */
    int t1_armed, t2_armed;
    uint8_t ca1;                         /* CA1 input level */
} Via;
static Via via1, via2;

static uint16_t t1_value(Via *v, int64_t c) {
    if (v->acr & 0x40) {                 /* free-running: N .. 0, FFFF, N .. */
        while (c > v->t1_zero + 1) v->t1_zero += v->t1l + 2;
        return c <= v->t1_zero ? (uint16_t)(v->t1_zero - c) : 0xFFFF;
    }
    return (uint16_t)(v->t1_zero - c);
}
static void via_events(Via *v, int64_t c) {
    if (v->t1_armed && c >= v->t1_zero + 1) {
        v->ifr |= 0x40;
        if (v->acr & 0x40) { while (c >= v->t1_zero + 1) v->t1_zero += v->t1l + 2; }
        else v->t1_armed = 0;
    }
    if (v->t2_armed && c >= v->t2_zero + 1) { v->ifr |= 0x20; v->t2_armed = 0; }
}
static int64_t via_next(Via *v) {
    int64_t e = INT64_MAX;
    if (v->t1_armed && v->t1_zero + 1 < e) e = v->t1_zero + 1;
    if (v->t2_armed && v->t2_zero + 1 < e) e = v->t2_zero + 1;
    return e;
}
static int via_irq(Via *v) { return (v->ifr & v->ier & 0x7F) != 0; }
static void via_reset(Via *v) {
    memset(v, 0, sizeof *v);
    v->t1l = v->t2l = 0xFFFF;
}

/* ---------------- the serial bus ---------------- */
static uint8_t c64_out = 0xFF;          /* CIA2 port A as driven (PRA | ~DDRA): a 1 bit pulls the line low */
static int line_atn, line_clk, line_data;    /* 1 = pulled low */

static void bus_update(void) {
    uint8_t d = (uint8_t)(via1.orb | ~via1.ddrb);   /* the drive's 7406 drivers: a 1 pulls low */
    int atn = (c64_out >> 3) & 1;
    int atna = (d >> 4) & 1;
    line_atn = atn;
    line_clk = ((c64_out >> 4) & 1) | ((d >> 3) & 1);
    line_data = ((c64_out >> 5) & 1) | ((d >> 1) & 1) | (atn ^ atna);   /* the 1541 answers ATN in hardware */
    int ca1 = atn;                                   /* ATN IN, inverted: high while ATN is held */
    if (ca1 != via1.ca1) {
        if (((via1.pcr & 1) && ca1) || (!(via1.pcr & 1) && !ca1)) via1.ifr |= 0x02;
        via1.ca1 = (uint8_t)ca1;
    }
}

/* ---------------- the disk ---------------- */
#define MAX_TRACK 42
static uint8_t gcr_track[MAX_TRACK + 1][7928];
static int gcr_len[MAX_TRACK + 1];       /* 0 = not built yet */
static int half_track = 36;              /* 2 x track number (starts on track 18) */
static int head_pos;                     /* byte under the head */
static int64_t next_byte;
static int sync_now;
static uint8_t data_latch;

static const uint8_t gcr_code[16] = {0x0A, 0x0B, 0x12, 0x13, 0x0E, 0x0F, 0x16, 0x17, 0x09, 0x19, 0x1A, 0x1B, 0x0D, 0x1D, 0x1E, 0x15};
static int gcr_encode(const uint8_t *in, int n, uint8_t *out) {   /* 4 bytes -> 5 */
    int o = 0;
    for (int i = 0; i < n; i += 4) {
        uint64_t bits = 0;
        for (int k = 0; k < 4; k++) bits = (bits << 10) | ((uint64_t)gcr_code[in[i + k] >> 4] << 5) | gcr_code[in[i + k] & 15];
        for (int k = 4; k >= 0; k--) out[o++] = (uint8_t)(bits >> (k * 8));
    }
    return o;
}
static int track_bytes(int t) { return t <= 17 ? 7692 : t <= 24 ? 7142 : t <= 30 ? 6666 : 6250; }
static int track_sectors(int t) { return t <= 17 ? 21 : t <= 24 ? 19 : t <= 30 ? 18 : 17; }

static void build_track(int t) {
    uint8_t *g = gcr_track[t];
    int len = track_bytes(t), n = 0;
    memset(g, 0x55, sizeof gcr_track[t]);
    const uint8_t *bam = d64_sector(18, 0);
    uint8_t id1 = bam ? bam[0xA2] : '0', id2 = bam ? bam[0xA3] : '0';
    int spt = track_sectors(t);
    if (t > d64_tracks()) { memset(g, 0x00, (size_t)len); gcr_len[t] = len; return; }   /* unformatted */
    int per = 5 + 10 + 9 + 5 + 325, gap = (len - spt * per) / spt;
    for (int s = 0; s < spt; s++) {
        uint8_t hdr[8] = {0x08, (uint8_t)(s ^ t ^ id2 ^ id1), (uint8_t)s, (uint8_t)t, id2, id1, 0x0F, 0x0F};
        memset(g + n, 0xFF, 5); n += 5;
        n += gcr_encode(hdr, 8, g + n);
        memset(g + n, 0x55, 9); n += 9;
        memset(g + n, 0xFF, 5); n += 5;
        uint8_t blk[260];
        const uint8_t *sec = d64_sector(t, s);
        blk[0] = 0x07;
        uint8_t ck = 0;
        for (int i = 0; i < 256; i++) { blk[1 + i] = sec ? sec[i] : 0; ck ^= blk[1 + i]; }
        blk[257] = ck; blk[258] = blk[259] = 0;
        n += gcr_encode(blk, 260, g + n);
        memset(g + n, 0x55, (size_t)gap); n += gap;
    }
    gcr_len[t] = len;
}
void drive_disk_changed(void) { for (int t = 0; t <= MAX_TRACK; t++) gcr_len[t] = 0; }

static int motor_on(void) { return ((via2.orb | ~via2.ddrb) >> 2) & 1; }
static int cur_track(void) { int t = half_track / 2; return t < 1 ? 1 : t > MAX_TRACK ? MAX_TRACK : t; }
static void disk_byte(void) {
    int t = cur_track();
    if (!gcr_len[t]) build_track(t);
    int len = gcr_len[t];
    head_pos = (head_pos + 1) % len;
    uint8_t *g = gcr_track[t];
    int writing = (via2.pcr & 0xE0) == 0xC0;           /* CB2 low: write mode */
    if (writing) {
        g[head_pos] = via2.ora;
        sync_now = 0;
    } else {
        uint8_t b = g[head_pos];
        sync_now = b == 0xFF && (g[(head_pos + len - 1) % len] == 0xFF || g[(head_pos + 1) % len] == 0xFF);
        if (sync_now) return;
        data_latch = b;
    }
    via2.ifr |= 0x02;                                  /* byte ready (CA1) */
    if ((via2.pcr & 0x0E) == 0x0E) dcpu.v = 1;          /* ... and SO sets the CPU's overflow flag (BVC loops) */
}
static int byte_cycles(void) { return 32 - 2 * (((via2.orb | ~via2.ddrb) >> 5) & 3); }

static void step_head(uint8_t old, uint8_t nw) {
    (void)old;
    int a = half_track & 3, b = nw & 3;      /* the head sits where its phase is: half track & 3 */
    int ot = cur_track();
    if (b == ((a + 1) & 3)) half_track++;
    else if (b == ((a + 3) & 3)) half_track--;
    if (half_track < 2) half_track = 2;
    if (half_track > MAX_TRACK * 2) half_track = MAX_TRACK * 2;
    int nt = cur_track();
#ifdef DBG_DRIVE
    if (nt != ot || (half_track & 1)) fprintf(stderr, "drive: head to half-track %d (track %d) at drive cyc %lld\n", half_track, nt, (long long)dcpu.cyc);
#endif
    if (nt != ot) head_pos = (int)((int64_t)head_pos * track_bytes(nt) / track_bytes(ot));
}

/* ---------------- memory map ---------------- */
static uint8_t via_read(Via *v, int which, uint8_t r) {
    int64_t c = dcpu.cyc;
    switch (r) {
    case 0: {
        uint8_t in;
        if (which == 1) in = (uint8_t)((line_data ? 0x01 : 0) | (line_clk ? 0x04 : 0) | (line_atn ? 0x80 : 0));   /* device 8: jumpers 0 */
        else in = (uint8_t)(0x10 | (sync_now && motor_on() ? 0 : 0x80));   /* not write protected; SYNC is active low */
        v->ifr &= (uint8_t)~0x18;
        return (uint8_t)((v->orb & v->ddrb) | (in & ~v->ddrb)); }
    case 1: v->ifr &= (uint8_t)~0x03; /* fall through */
    case 15: {
        uint8_t in = which == 2 ? data_latch : 0xFF;
        return (uint8_t)((v->ora & v->ddra) | (in & ~v->ddra)); }
    case 2: return v->ddrb;
    case 3: return v->ddra;
    case 4: v->ifr &= (uint8_t)~0x40; return (uint8_t)t1_value(v, c);
    case 5: return (uint8_t)(t1_value(v, c) >> 8);
    case 6: return (uint8_t)v->t1l;
    case 7: return (uint8_t)(v->t1l >> 8);
    case 8: v->ifr &= (uint8_t)~0x20; return (uint8_t)(v->t2_zero - c);
    case 9: return (uint8_t)((uint16_t)(v->t2_zero - c) >> 8);
    case 10: return v->sr;
    case 11: return v->acr;
    case 12: return v->pcr;
    case 13: return (uint8_t)(v->ifr | (via_irq(v) ? 0x80 : 0));
    case 14: return (uint8_t)(v->ier | 0x80);
    }
    return 0xFF;
}
static void via_write(Via *v, int which, uint8_t r, uint8_t val) {
    int64_t c = dcpu.cyc;
    switch (r) {
    case 0: {
        uint8_t old = (uint8_t)(v->orb | ~v->ddrb);
        v->orb = val; v->ifr &= (uint8_t)~0x18;
        if (which == 2) step_head(old, (uint8_t)(v->orb | ~v->ddrb));
        break; }
    case 1: v->ifr &= (uint8_t)~0x03; /* fall through */
    case 15: v->ora = val; break;
    case 2: {
        uint8_t old = (uint8_t)(v->orb | ~v->ddrb);
        v->ddrb = val;
        if (which == 2) step_head(old, (uint8_t)(v->orb | ~v->ddrb));
        break; }
    case 3: v->ddra = val; break;
    case 4: case 6: v->t1l = (uint16_t)((v->t1l & 0xFF00) | val); break;
    case 5: v->t1l = (uint16_t)((v->t1l & 0x00FF) | (val << 8));
            v->ifr &= (uint8_t)~0x40; v->t1_zero = c + v->t1l + 1; v->t1_armed = 1; break;
    case 7: v->t1l = (uint16_t)((v->t1l & 0x00FF) | (val << 8)); v->ifr &= (uint8_t)~0x40; break;
    case 8: v->t2l = (uint16_t)((v->t2l & 0xFF00) | val); break;
    case 9: v->t2l = (uint16_t)((v->t2l & 0x00FF) | (val << 8));
            v->ifr &= (uint8_t)~0x20; v->t2_zero = c + v->t2l + 1; v->t2_armed = 1; break;
    case 10: v->sr = val; break;
    case 11: v->acr = val; break;
    case 12: v->pcr = val; break;
    case 13: v->ifr &= (uint8_t)~(val & 0x7F); break;
    case 14: if (val & 0x80) v->ier |= (uint8_t)(val & 0x7F); else v->ier &= (uint8_t)~(val & 0x7F); break;
    }
    if (which == 1) bus_update();
#ifdef DBG_XFER
    if (which == 1 && r == 0 && dcpu.pc >= 0x0323 && dcpu.pc <= 0x0333) {
        extern FILE *xfer_log;
        uint8_t d = (uint8_t)(v->orb | ~v->ddrb);
        if (xfer_log) fprintf(xfer_log, "W %lld %d%d\n", (long long)c, !((d >> 3) & 1), !((d >> 1) & 1));
    }
#endif
    if (which == 2 && r == 0 && motor_on() && next_byte < c) next_byte = c + byte_cycles();
    dcpu.ev = c;                                       /* look at interrupts and timers again */
}
uint8_t drv_rd(uint16_t a) {
    if (a < 0x1800) return drv_ram[a & 0x7FF];
    if (a < 0x1C00) return via_read(&via1, 1, (uint8_t)(a & 15));
    if (a < 0x2000) return via_read(&via2, 2, (uint8_t)(a & 15));
    if (a >= 0x8000 && drv_rom) return drv_rom[a & 0x3FFF];
    return (uint8_t)(a >> 8);                          /* nothing there */
}
void drv_wr(uint16_t a, uint8_t v) {
    if (a < 0x1800) drv_ram[a & 0x7FF] = v;
    else if (a < 0x1C00) via_write(&via1, 1, (uint8_t)(a & 15), v);
    else if (a < 0x2000) via_write(&via2, 2, (uint8_t)(a & 15), v);
}

/* ---------------- running ---------------- */
static void drv_interrupt(uint16_t vec) {
    drv_ram[0x100 | dcpu.s--] = (uint8_t)(dcpu.pc >> 8);
    drv_ram[0x100 | dcpu.s--] = (uint8_t)dcpu.pc;
    uint8_t p = (uint8_t)((dcpu.n & 0x80) | (dcpu.v ? 0x40 : 0) | 0x20 | (dcpu.d ? 8 : 0) | (dcpu.i ? 4 : 0) | (dcpu.z ? 0 : 2) | (dcpu.c ? 1 : 0));
    drv_ram[0x100 | dcpu.s--] = p;
    dcpu.i = 1;
    dcpu.pc = (uint16_t)(drv_rd(vec) | (drv_rd((uint16_t)(vec + 1)) << 8));
    dcpu.cyc += 7;
}
static void drive_run_until(int64_t target) {
    while (dcpu.cyc < target) {
        if (dcpu.cyc >= dcpu.ev) {
            int64_t c = dcpu.cyc;
            via_events(&via1, c); via_events(&via2, c);
            if (motor_on()) {
                while (next_byte <= c) { disk_byte(); next_byte += byte_cycles(); }
            } else next_byte = c + byte_cycles();
            if (!dcpu.i && (via_irq(&via1) || via_irq(&via2))) drv_interrupt(0xFFFE);
            int64_t e = via_next(&via1), t = via_next(&via2);
            if (t < e) e = t;
            if (motor_on() && next_byte < e) e = next_byte;
            if ((via_irq(&via1) || via_irq(&via2)) && !dcpu.i) e = dcpu.cyc;
            dcpu.ev = e;
        }
        if (dcpu.jam) { dcpu.cyc = target; break; }
        /* an instruction's bus access happens at its end: one that would end
           after the sync point waits, so the C64 never sees a write early */
        if (dcpu.cyc + drv_op_cycles[drv_rd(dcpu.pc)] > target) break;
        drv_step();
    }
}
static void drive_run_step(void) { drive_run_until(dcpu.cyc + 8); }   /* at least one whole instruction */
#ifdef DBG_XFER
FILE *xfer_log;
int64_t drive_time_of(int64_t c64cyc);
#endif
static int64_t to_drive(int64_t c64cyc) { return drv_base + (c64cyc - c64_base) * 1000000 / 985248; }

/* bring the drive up to a C64 bus access at the end of C64 cycle c64cyc. For
   a read, drive writes that land on that same cycle are too late to be seen;
   for a write, the drive's reads on that cycle still see the old level. */
void drive_sync(int64_t c64cyc) {
    if (!drive_active) return;
    drive_run_until(to_drive(c64cyc));
}
void drive_sync_read(int64_t c64cyc) {
    if (!drive_active) return;
    drive_run_until(to_drive(c64cyc) - 1);
}

/* the C64's side of the bus (CIA2 port A) */
void iec_c64_out(uint8_t pa) {
    c64_out = pa;
    if (drive_active) bus_update();
}
uint8_t iec_c64_in(void) {   /* bits 6 (CLK) and 7 (DATA): 1 = line high */
    if (!drive_active) return (uint8_t)(((c64_out >> 4) & 1 ? 0 : 0x40) | ((c64_out >> 5) & 1 ? 0 : 0x80));
    return (uint8_t)((line_clk ? 0 : 0x40) | (line_data ? 0 : 0x80));
}

void drive_set_rom(const uint8_t *rom) { drv_rom = rom; }
int drive_available(void) { return drv_rom != 0; }
int drive_busy(void) { return drive_active && motor_on(); }

static int ndisk_present(void) { return d64_sector(18, 0) != 0; }
static void inject(const uint8_t *cmd, int len);
static void drive_run_step(void);
static void drive_power_on(void) {
    memset(&dcpu, 0, sizeof dcpu);
    memset(drv_ram, 0, sizeof drv_ram);
    via_reset(&via1); via_reset(&via2);
    half_track = 36; head_pos = 0; sync_now = 0;
    dcpu.s = 0xFF; dcpu.i = 1; dcpu.z = 1;
    dcpu.pc = (uint16_t)(drv_rd(0xFFFC) | (drv_rd(0xFFFD) << 8));
    bus_update();
}
/* power the drive on and let its DOS start up (about 1.5 s of drive time),
   then line its clock up with the C64's */
static int boot(void) {
    if (!drv_rom) return 0;
    if (booted) return 1;
    int was = drive_active;
    drive_active = 1;                    /* the bus wires follow the drive while it starts */
    drive_power_on();
    drive_run_until(2000000);
    booted = 1;
    /* a real drive would have read this disk already (the game's first files
       came from it), so its DOS knows the disk's ID: initialise it now */
    if (ndisk_present()) {
        inject((const uint8_t *)"I", 1);
        int64_t limit = dcpu.cyc + 4000000;
        int started = 0;
        while (dcpu.cyc < limit) {
            drive_run_step();
            if (dcpu.pc == 0xC146) started = 1;
            if (started && dcpu.pc == 0xEBFF) break;
        }
    }
    drive_active = was;
    c64_base = cyc; drv_base = dcpu.cyc;
    return 1;
}
/* everything through the real drive from power-on, no shortcuts (accurate mode) */
int drive_always;
void drive_reset(void) {
    drive_active = 0; booted = 0;
    if (drive_always && drv_rom) {
        c64_out = 0xFF;
        drive_active = 1; drive_power_on();
        c64_base = cyc; drv_base = dcpu.cyc; booted = 1;
        drive_disk_changed();
        return;
    }
    c64_out = 0xFF;
    drive_disk_changed();
}

static void drive_run_step(void);
/* put a command in the DOS's command buffer and start it the way the end of
   ATN service does: from the top of the idle loop ($EBFF) to $EBE7, which
   looks at "a command is waiting" ($0255) and runs it ($C146) */
static void inject(const uint8_t *cmd, int len) {
    int64_t limit = dcpu.cyc + 300000;
    while (dcpu.pc != 0xEBFF && dcpu.cyc < limit) drive_run_step();
    if (len > 41) len = 41;
    memcpy(drv_ram + 0x200, cmd, (size_t)len);
    drv_ram[0x200 + len] = 0x0D;
    drv_ram[0xA3] = (uint8_t)len; drv_ram[0xA4] = 0x02;    /* the command buffer's fill pointer */
    drv_ram[0x84] = 0x6F;                                  /* secondary address: channel 15 */
    drv_ram[0x255] = 1;                                    /* "a command is waiting" */
    dcpu.pc = 0xEBE7;
}
/* a command the virtual drive received that needs the real one */
int drive_take_command(const uint8_t *cmd, int len) {
    if (!boot()) return 0;
    drive_sync(cyc);
    int was = drive_active;
    drive_active = 1;
    inject(cmd, len);
    if (!was) { c64_base = cyc; drv_base = dcpu.cyc; }
    bus_update();
    return 1;
}
/* a command that only changes the drive's own state (I, B-R, U1, ...): the
   drive runs it now, on its own, before the C64 carries on; it goes back to
   following the C64's clock afterwards */
int drive_run_command(const uint8_t *cmd, int len) {
    if (!boot()) return 0;
    if (drive_active) return drive_take_command(cmd, len);
    drive_active = 1;                        /* bus wires follow the drive while it works */
    inject(cmd, len);
    int64_t limit = dcpu.cyc + 4000000;
    int started = 0;
    while (dcpu.cyc < limit) {               /* until the DOS has run it and is back in its main loop */
        drive_run_step();
        if (dcpu.pc == 0xC146) started = 1;
        if (started && dcpu.pc == 0xEBFF) break;
    }
    drive_active = 0;
    c64_base = cyc; drv_base = dcpu.cyc;
    return 1;
}
/* M-W and M-R go straight to the drive's memory */
int drive_mem_write(uint16_t a, const uint8_t *d, int n) {
    if (!boot()) return 0;
    for (int i = 0; i < n; i++) drv_wr((uint16_t)(a + i), d[i]);
    return 1;
}
int drive_mem_read(uint16_t a, uint8_t *d, int n) {
    if (!boot()) return 0;
    for (int i = 0; i < n; i++) d[i] = drv_rd((uint16_t)(a + i));
    return 1;
}

void drive_debug(char *out, int cap) {
    snprintf(out, (size_t)cap, "drive active=%d pc=%04X A=%02X X=%02X Y=%02X S=%02X I=%d V=%d | ATN=%d CLK=%d DATA=%d c64out=%02X v1b=%02X/%02X | motor=%d track=%d.%d sync=%d v2pcr=%02X",
             drive_active, dcpu.pc, dcpu.a, dcpu.x, dcpu.y, dcpu.s, dcpu.i, dcpu.v, line_atn, line_clk, line_data, c64_out,
             via1.orb, via1.ddrb, motor_on(), half_track / 2, (half_track & 1) * 5, sync_now, via2.pcr);
}

#ifdef DBG_XFER
int64_t drive_time_of(int64_t c64cyc) { return to_drive(c64cyc); }
#endif
