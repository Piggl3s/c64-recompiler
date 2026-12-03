/* C64 machine: memory map and banking, I/O dispatch, the frame loop,
   keyboard and typed input. */
#include "c64.h"
#include "blocks_rt.h"

uint8_t ram[65536];
uint8_t *rd_page[256], *wr_page[256];
uint32_t pgen[256];
uint8_t color_ram[1024];
uint32_t fb[FB_W * FB_H];
const uint8_t *rom_kernal, *rom_basic, *rom_char;
uint8_t cpu_port_dir = 0x2F, cpu_port_out = 0x37;
int frame_ready;
unsigned frame_count;
int64_t frame_start, next_line_cyc;
uint8_t joy[2];
static uint8_t keymat[8];        /* per column (PA bit), the rows (PB bits) held down */
static int nmi_line, nmi_prev, restore_pending;

/* ---------------- memory map ---------------- */
static uint8_t port_read_value(void) {
    return (uint8_t)((cpu_port_out & cpu_port_dir) | (~cpu_port_dir & 0x17));
}
void mem_update_map(void) {
    uint8_t p = (uint8_t)((cpu_port_out | ~cpu_port_dir) & 7);
    int loram = p & 1, hiram = (p >> 1) & 1, charen = (p >> 2) & 1;
    static int last = -1;
    for (int i = 0; i < 256; i++) { rd_page[i] = ram + i * 256; wr_page[i] = ram + i * 256; }
    wr_page[0] = 0;                                    /* $00/$01 is the CPU port */
    if (loram && hiram)
        for (int i = 0xA0; i < 0xC0; i++) rd_page[i] = (uint8_t *)rom_basic + (i - 0xA0) * 256;
    if (hiram)
        for (int i = 0xE0; i < 0x100; i++) rd_page[i] = (uint8_t *)rom_kernal + (i - 0xE0) * 256;
    if (hiram || loram) {
        if (charen) for (int i = 0xD0; i < 0xE0; i++) rd_page[i] = wr_page[i] = 0;   /* I/O */
        else for (int i = 0xD0; i < 0xE0; i++) rd_page[i] = (uint8_t *)rom_char + ((i - 0xD0) & 0x0F) * 256;
    }
    ram[0] = cpu_port_dir;
    ram[1] = port_read_value();
    if (p != last) {   /* what the CPU sees at $A000-$FFFF changed: code there must be re-checked */
        for (int i = 0xA0; i < 0x100; i++) pgen[i]++;
        last = p;
    }
}

uint8_t io_read(uint16_t a) {
    if (a < 0x100) return ram[a];
    uint16_t r = a & 0x0FFF;
    if (r < 0x400) return vic_read((uint8_t)(r & 0x3F));
    if (r < 0x800) { sid_clock_to(cyc); return sid_read((uint8_t)(r & 0x1F)); }
    if (r < 0xC00) return (uint8_t)(color_ram[r & 0x3FF] | 0xF0);
    if (r < 0xD00) return cia_read(&cia1, 1, (uint8_t)(r & 0x0F));
    if (r < 0xE00) return cia_read(&cia2, 2, (uint8_t)(r & 0x0F));
    return 0xFF;                                       /* $DE00/$DF00: nothing there */
}
void io_write(uint16_t a, uint8_t v) {
    if (a < 0x100) {
        if (a == 0) cpu_port_dir = v;
        else if (a == 1) cpu_port_out = v;
        else { ram[a] = v; pgen[0]++; return; }
        mem_update_map();
        return;
    }
    uint16_t r = a & 0x0FFF;
    if (r < 0x400) vic_write((uint8_t)(r & 0x3F), v);
    else if (r < 0x800) { sid_clock_to(cyc); sid_write((uint8_t)(r & 0x1F), v); }
    else if (r < 0xC00) color_ram[r & 0x3FF] = v & 0x0F;
    else if (r < 0xD00) cia_write(&cia1, 1, (uint8_t)(r & 0x0F), v);
    else if (r < 0xE00) cia_write(&cia2, 2, (uint8_t)(r & 0x0F), v);
    ev_cyc = cyc;                                      /* an interrupt may have changed */
}

/* ---------------- keyboard ---------------- */
void c64_key(int key, int down) {
    if (key < 0 || key > 63) return;
    if (down) keymat[key >> 3] |= (uint8_t)(1 << (key & 7));
    else keymat[key >> 3] &= (uint8_t)~(1 << (key & 7));
}
void c64_keys_clear(void) { memset(keymat, 0, sizeof keymat); }
void c64_restore(void) { restore_pending = 1; ev_cyc = cyc; }
/* used by the CIA: rows seen on port B for the columns driven low on port A, and the reverse */
uint8_t kbd_rows(uint8_t pa_out) {
    uint8_t rows = 0;
    for (int c = 0; c < 8; c++) if (!(pa_out & (1 << c))) rows |= keymat[c];
    return rows;
}
uint8_t kbd_cols(uint8_t pb_out) {
    uint8_t cols = 0;
    for (int c = 0; c < 8; c++) if (keymat[c] & ~pb_out) cols |= (uint8_t)(1 << c);
    return cols;
}

/* ---------------- typing (into the KERNAL keyboard buffer) ---------------- */
static char type_buf[512];
static int type_pos, type_len, type_wait;
void c64_type(const char *text) {
    size_t n = strlen(text);
    if (n >= sizeof type_buf) n = sizeof type_buf - 1;
    memcpy(type_buf, text, n);
    type_len = (int)n; type_pos = 0; type_wait = 0;
}
int c64_typing(void) { return type_pos < type_len; }
static uint8_t petscii(char c) {
    if (c == '\n') return 13;
    if (c >= 'a' && c <= 'z') return (uint8_t)(c - 32);
    return (uint8_t)c;
}
static void type_frame(void) {
    if (type_pos >= type_len) return;
    if (type_wait) { type_wait--; return; }
    if (ram[0xC6] != 0) return;                        /* wait until the buffer is empty */
    if (!loads_done && !trap_load_addr) traps_arm();   /* BASIC is up: the KERNAL vectors are set */
    int n = 0;
    while (type_pos < type_len && n < 10) {
        char c = type_buf[type_pos];
        if (c == '~') { if (n) break; type_pos++; type_wait = 50; return; }
        ram[0x277 + n++] = petscii(c);
        type_pos++;
        if (c == '\n') break;                          /* one line at a time */
    }
    ram[0xC6] = (uint8_t)n;
}

/* ---------------- scheduling and the frame loop ---------------- */
void sched_update(void) {
    int64_t e = next_line_cyc, t;
    t = vic_next_event(); if (t < e) e = t;
    t = cia_next_event(&cia1); if (t < e) e = t;
    t = cia_next_event(&cia2); if (t < e) e = t;
    ev_cyc = e;
}
static void run_events(void) {
    if (cyc >= next_line_cyc) vic_line_event();
    vic_stall_event();
    cia_update(&cia1, cyc);
    cia_update(&cia2, cyc);
    nmi_line = cia2.irq || restore_pending;
    if (nmi_line && !nmi_prev) { restore_pending = 0; cpu_nmi(); }
    nmi_prev = nmi_line;
    if (!fI && (vic_irq() || cia1.irq)) cpu_irq();
    sched_update();
}

int use_blocks = 1;
void (*trace_hook)(uint16_t pc);   /* set by the recompiler while tracing */
#ifdef DBG_LOG
#include <stdio.h>
FILE *dbg_log;
unsigned dbg_watch = 0x10000;
void dbg_watch_hit(uint16_t a, uint8_t v) { fprintf(stderr, "write %04X=%02X at pc %04X cyc %lld A%02X X%02X Y%02X\n", a, v, pc, (long long)cyc, rA, rX, rY); }
#define LOG() do { if (dbg_log) fprintf(dbg_log, "%04X %lld %02X %02X %02X %02X %02X\n", pc, (long long)cyc, rA, rX, rY, rS, get_p()); } while (0)
#else
#define LOG() do {} while (0)
#endif
int c64_run_frame(int16_t *audio, int max_samples) {
    frame_ready = 0;
    while (!frame_ready) {
        if (cyc >= ev_cyc) { run_events(); continue; }
        if (trap_page[pc >> 8] && trap_check()) continue;
        LOG();
        if (use_blocks && blk_try()) continue;
        if (trace_hook) trace_hook(pc);
        cpu_step();
    }
    type_frame();
    if (drive_active) drive_sync(cyc);
    sid_clock_to(cyc);
    return audio ? sid_take_samples(audio, max_samples) : 0;
}

void c64_reset(void) {
    memset(ram, 0, sizeof ram);
    for (int i = 0; i < 0x10000; i += 128) memset(ram + i + 64, 0xFF, 64);   /* power-on pattern */
    memset(color_ram, 0, sizeof color_ram);
    memset(keymat, 0, sizeof keymat);
    joy[0] = joy[1] = 0;
    cpu_port_dir = 0x2F; cpu_port_out = 0x37;
    mem_update_map();
    for (int i = 0; i < 256; i++) pgen[i]++;
    cia_reset(&cia1); cia_reset(&cia2);
    vic_reset(); sid_reset();
    trap_load_addr = trap_save_addr = 0; loads_done = 0;
    iec_arm();
    drive_reset();
    type_len = type_pos = 0;
    nmi_prev = nmi_line = restore_pending = 0;
    frame_start = cyc; next_line_cyc = cyc;
    cpu_reset();
    sched_update();
}
void c64_init(const uint8_t *kernal, const uint8_t *basic, const uint8_t *chargen) {
    rom_kernal = kernal; rom_basic = basic; rom_char = chargen;
    c64_reset();
}
