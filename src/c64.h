/* The Commodore 64 (PAL): memory and banking, VIC-II, two CIAs, SID, and
   disk loading through the KERNAL. */
#ifndef C64_H
#define C64_H
#include <stdint.h>
#include <stddef.h>
#include "m6502.h"

/* PAL timing */
#define CPU_HZ 985248
#define CYC_PER_LINE 63
#define LINES 312
#define CYC_PER_FRAME (CYC_PER_LINE * LINES)
#define AUDIO_RATE 44100

/* picture: 384 x 272 (320 x 200 screen plus border) */
#define FB_W 384
#define FB_H 272
#define FIRST_LINE 16      /* raster line shown at the top of the picture */
extern uint32_t fb[FB_W * FB_H];

/* machine */
void c64_init(const uint8_t *kernal, const uint8_t *basic, const uint8_t *chargen);
void c64_reset(void);
int c64_run_frame(int16_t *audio, int max_samples);   /* one frame; returns stereo sample pairs */
extern int frame_ready;
extern unsigned frame_count;
extern int64_t frame_start;

/* keyboard (C64 matrix: key = column * 8 + row, 0..63) and joysticks */
void c64_key(int key, int down);
void c64_keys_clear(void);
void c64_restore(void);                 /* the RESTORE key (NMI) */
extern uint8_t joy[2];                  /* port 1 / port 2: bits 0-4 = up down left right fire, 1 = pressed */
void c64_type(const char *text);        /* typed into the keyboard buffer; ~ waits 1 s, \n = RETURN */
int c64_typing(void);

/* memory & I/O internals shared by the chips */
extern uint8_t color_ram[1024];
extern const uint8_t *rom_kernal, *rom_basic, *rom_char;
extern uint8_t cpu_port_dir, cpu_port_out;
void mem_update_map(void);
void sched_update(void);                /* recompute ev_cyc */
extern int64_t next_line_cyc;

/* VIC-II */
void vic_reset(void);
uint8_t vic_read(uint8_t r);
void vic_write(uint8_t r, uint8_t v);
void vic_line_event(void);              /* at the start of every raster line */
int64_t vic_next_event(void);
void vic_stall_event(void);
int vic_irq(void);
int vic_line(void);                     /* current raster line */
void vic_set_bank(int bank);            /* from CIA 2 */

/* CIAs */
typedef struct {
    uint8_t pra, prb, ddra, ddrb;
    uint16_t ta, tb, ta_latch, tb_latch;
    uint8_t cra, crb, icr_mask, icr_data, sdr;
    int64_t last;                       /* cycle the timers were last brought up to date */
    uint8_t tod[4], tod_alarm[4], tod_latch[4], tod_latched, tod_stopped, tod_div;
    int irq;
} Cia;
extern Cia cia1, cia2;
void cia_reset(Cia *c);
uint8_t cia_read(Cia *c, int which, uint8_t r);
void cia_write(Cia *c, int which, uint8_t r, uint8_t v);
void cia_update(Cia *c, int64_t now);
int64_t cia_next_event(Cia *c);
void cia_tod_tick(Cia *c);

/* SID */
void sid_reset(void);
uint8_t sid_read(uint8_t r);
void sid_write(uint8_t r, uint8_t v);
void sid_clock_to(int64_t now);
int sid_take_samples(int16_t *out, int max);   /* stereo pairs */

/* disks */
int d64_add(const uint8_t *img, size_t len);   /* returns disk number or -1 */
void d64_eject_all(void);
int d64_count(void);
int d64_current(void);
void d64_select(int n);
int d64_first_prg(char *name, size_t cap, uint16_t *load_addr);
int d64_file(const char *pattern, uint8_t *out, size_t cap, size_t *len);
int d64_directory(char lines[][40], int max);
/* KERNAL load/save traps (set up when BASIC is ready) */
void traps_arm(void);
int trap_check(void);                   /* called when pc hits a trap address */
extern uint16_t trap_load_addr, trap_save_addr;
extern uint8_t trap_page[256];          /* pages that hold a trap address */
void iec_arm(void);                     /* the serial bus routines become a virtual 1541 (device 8) */
extern int iec_drive_code;              /* 1 once a game has sent its own loader to the drive (needs a real 1541) */
void d64_save_path(const char *path);
const uint8_t *d64_sector(int t, int s);   /* the current disk's sectors (NULL if none) */
int d64_tracks(void);
/* the real 1541 (drive1541.c), used once a game runs its own code in the drive */
extern int drive_active;
extern int drive_always;                     /* accurate mode: the real drive from power-on, no shortcuts */
void drive_set_rom(const uint8_t *rom16k);   /* NULL: no drive ROM, so no real drive */
int drive_available(void);
int drive_busy(void);                        /* active with the motor running (a load in progress) */
void drive_reset(void);
void drive_sync(int64_t c64cyc);
void drive_sync_read(int64_t c64cyc);
void drive_disk_changed(void);
int drive_take_command(const uint8_t *cmd, int len);
int drive_run_command(const uint8_t *cmd, int len);
int drive_mem_write(uint16_t a, const uint8_t *d, int n);
int drive_mem_read(uint16_t a, uint8_t *d, int n);
void iec_c64_out(uint8_t pa);                /* CIA2 port A as driven */
uint8_t iec_c64_in(void);                    /* CLK (bit 6) and DATA (bit 7) as the C64 reads them */   /* keep saved files in this file (loaded now, written on each save) */
extern int loads_done;
extern int prg_mode;                    /* a .prg file instead of a disk */
void prg_set(const uint8_t *data, size_t len, const char *name);
int t64_valid(const uint8_t *d, size_t n);
int t64_set(const uint8_t *d, size_t n);   /* returns the number of files */

/* where code at an address comes from: RAM or one of the ROMs (-1: I/O or character ROM) */
enum { SRC_RAM, SRC_BASIC, SRC_KERNAL };
static inline int code_source(uint16_t a) {
    const uint8_t *p = rd_page[a >> 8];
    if (!p) return -1;
    if (p >= ram && p < ram + 65536) return SRC_RAM;
    if (p >= rom_kernal && p < rom_kernal + 8192) return SRC_KERNAL;
    if (p >= rom_basic && p < rom_basic + 8192) return SRC_BASIC;
    return -1;
}
extern void (*trace_hook)(uint16_t pc);
#endif
