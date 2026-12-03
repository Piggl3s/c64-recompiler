/* SID 6581. Oscillators and envelopes are clocked every CPU cycle (so hard
   sync, ring modulation and the ADSR timing quirks behave like the chip);
   the filter and output run at the audio rate. Combined waveforms are
   approximated by AND-ing the components. */
#include "c64.h"

typedef struct {
    uint32_t acc, lfsr;
    uint16_t freq, pw;
    uint8_t ctrl, ad, sr;
    /* envelope */
    int state;                    /* 0 attack, 1 decay/sustain, 2 release */
    uint16_t rate_counter, rate_period;
    uint8_t exp_counter, exp_period, env, hold_zero;
    uint32_t msb_rising;          /* set when the accumulator's top bit just went 0 -> 1 (for sync) */
} Voice;

static Voice v[3];
static uint8_t sreg[32];
static uint8_t f_lo, f_hi, f_res, f_mode;
static int64_t sid_cyc;           /* SID brought up to here */
static double cyc_per_sample = (double)CPU_HZ / AUDIO_RATE, sample_frac;
static double acc_out[3], acc_n;
static double lp, bp;             /* filter state */
static int16_t outbuf[8192 * 2];
static int nout;
static const uint16_t rate_periods[16] = {9, 32, 63, 95, 149, 220, 267, 313, 392, 977, 1954, 3126, 3907, 11720, 19532, 31251};
static double filt_g[2048];       /* filter coefficient for each cutoff value */

/* ---- small maths without a maths library ---- */
static double sin_(double x) {
    const double PI = 3.14159265358979323846;
    while (x > PI) x -= 2 * PI;
    while (x < -PI) x += 2 * PI;
    double x2 = x * x, t = x, s = x;
    for (int i = 1; i < 12; i++) { t *= -x2 / ((2 * i) * (2 * i + 1)); s += t; }
    return s;
}
static double tan_(double x) { return sin_(x) / sin_(x + 1.57079632679489661923); }

/* 6581 cutoff frequency (Hz) for the 11-bit cutoff value: a curve through
   measured points of a typical chip (the 6581 varies a lot between chips) */
static double cutoff_hz(int fc) {
    static const int pts[][2] = {{0, 220}, {128, 230}, {256, 250}, {384, 300}, {512, 420}, {640, 780}, {768, 1600},
                                 {832, 2300}, {896, 3200}, {960, 4300}, {992, 5000}, {1023, 5800}, {1024, 4600},
                                 {1152, 5300}, {1280, 6400}, {1408, 7300}, {1536, 8000}, {1664, 8700}, {1792, 9500},
                                 {1920, 10500}, {2047, 12000}};
    int n = sizeof pts / sizeof pts[0];
    for (int i = 0; i < n - 1; i++)
        if (fc >= pts[i][0] && fc <= pts[i + 1][0]) {
            if (pts[i + 1][0] == pts[i][0]) return pts[i + 1][1];
            double t = (double)(fc - pts[i][0]) / (pts[i + 1][0] - pts[i][0]);
            return pts[i][1] + t * (pts[i + 1][1] - pts[i][1]);
        }
    return 12000;
}

void sid_reset(void) {
    memset(v, 0, sizeof v); memset(sreg, 0, sizeof sreg);
    for (int i = 0; i < 3; i++) { v[i].lfsr = 0x7FFFF8; v[i].rate_period = rate_periods[0]; v[i].exp_period = 1; v[i].state = 2; v[i].hold_zero = 1; }
    f_lo = f_hi = f_res = f_mode = 0;
    sid_cyc = cyc; sample_frac = 0; acc_out[0] = acc_out[1] = acc_out[2] = acc_n = 0; lp = bp = 0; nout = 0;
    for (int i = 0; i < 2048; i++) {
        double f = cutoff_hz(i);
        if (f > AUDIO_RATE * 0.45) f = AUDIO_RATE * 0.45;
        filt_g[i] = tan_(3.14159265358979323846 * f / AUDIO_RATE);
    }
}

static inline unsigned wave_out(int i) {
    Voice *o = &v[i];
    unsigned w = o->ctrl >> 4, out = 0xFFF;
    if (!w) return 0;
    if (w & 1) {   /* triangle (ring modulation flips it with the previous voice's top bit) */
        uint32_t msb = o->acc & 0x800000;
        if (o->ctrl & 4) msb ^= v[(i + 2) % 3].acc & 0x800000;
        out &= ((msb ? ~o->acc : o->acc) >> 11) & 0xFFF;
    }
    if (w & 2) out &= o->acc >> 12;
    if (w & 4) out &= ((o->ctrl & 8) || (o->acc >> 12) >= o->pw) ? 0xFFF : 0;
    if (w & 8) {
        uint32_t l = o->lfsr;
        unsigned n = ((l >> 20) & 1) << 11 | ((l >> 18) & 1) << 10 | ((l >> 14) & 1) << 9 | ((l >> 11) & 1) << 8 |
                     ((l >> 9) & 1) << 7 | ((l >> 5) & 1) << 6 | ((l >> 2) & 1) << 5 | (l & 1) << 4;
        out &= n;
    }
    return out;
}

static inline void env_clock(Voice *o) {
    if (++o->rate_counter & 0x8000) o->rate_counter = (uint16_t)((o->rate_counter + 1) & 0x7FFF);
    if (o->rate_counter != o->rate_period) return;
    o->rate_counter = 0;
    if (o->state == 0 || ++o->exp_counter == o->exp_period) {
        o->exp_counter = 0;
        if (o->hold_zero) return;
        if (o->state == 0) {
            o->env++;
            if (o->env == 0xFF) { o->state = 1; o->rate_period = rate_periods[o->ad & 0x0F]; }
        } else if (o->state == 1) {
            if (o->env != (o->sr >> 4) * 0x11) o->env--;
        } else o->env--;
        switch (o->env) {
        case 0xFF: o->exp_period = 1; break;
        case 0x5D: o->exp_period = 2; break;
        case 0x36: o->exp_period = 4; break;
        case 0x1A: o->exp_period = 8; break;
        case 0x0E: o->exp_period = 16; break;
        case 0x06: o->exp_period = 30; break;
        case 0x00: o->exp_period = 1; o->hold_zero = 1; break;
        }
    }
}

static void emit_sample(void) {
    double s[3];
    for (int i = 0; i < 3; i++) s[i] = acc_n > 0 ? acc_out[i] / acc_n : 0;
    acc_out[0] = acc_out[1] = acc_out[2] = acc_n = 0;
    double filt_in = 0, direct = 0;
    for (int i = 0; i < 3; i++) {
        if (f_res & (1 << i)) filt_in += s[i];
        else if (!(i == 2 && (f_mode & 0x80))) direct += s[i];   /* voice 3 off */
    }
    /* state-variable filter (topology-preserving form, stable at any cutoff) */
    int fc = (f_lo & 7) | (f_hi << 3);
    double g = filt_g[fc], k = 1.0 / (0.707 + (f_res >> 4) / 15.0 * 1.6);
    double hp = (filt_in - (k + g) * bp - lp) / (1 + g * (k + g));
    double b = g * hp + bp; double l = g * b + lp;
    bp = g * hp + b; lp = g * b + l;
    double fout = 0;
    if (f_mode & 0x10) fout += l;
    if (f_mode & 0x20) fout += b;
    if (f_mode & 0x40) fout += hp;
    /* the 6581's DC offset makes volume-register writes audible (sample playback) */
    double mix = (direct + fout + 0x380 * 255.0 * 0.4) * (f_mode & 0x0F) / 15.0;
    double o = mix / (3.0 * 2048.0 * 255.0) * 32767.0 * 0.85;
    static double dc;            /* remove the steady part again, gently */
    dc += (o - dc) * 0.0005;
    o -= dc;
    if (o > 32767) o = 32767;
    if (o < -32768) o = -32768;
    if (nout < 8192) { outbuf[nout * 2] = outbuf[nout * 2 + 1] = (int16_t)o; nout++; }
}

void sid_clock_to(int64_t now) {
    while (sid_cyc < now) {
        sid_cyc++;
        for (int i = 0; i < 3; i++) {
            Voice *o = &v[i];
            if (o->ctrl & 8) { o->msb_rising = 0; }
            else {
                uint32_t prev = o->acc;
                o->acc = (o->acc + o->freq) & 0xFFFFFF;
                o->msb_rising = !(prev & 0x800000) && (o->acc & 0x800000);
                if (!(prev & 0x080000) && (o->acc & 0x080000)) {   /* noise shift register clock */
                    uint32_t bit = ((o->lfsr >> 22) ^ (o->lfsr >> 17)) & 1;
                    o->lfsr = ((o->lfsr << 1) | bit) & 0x7FFFFF;
                }
            }
            env_clock(o);
        }
        for (int i = 0; i < 3; i++)   /* hard sync from the previous voice */
            if ((v[i].ctrl & 2) && v[(i + 2) % 3].msb_rising) v[i].acc = 0;
        for (int i = 0; i < 3; i++) acc_out[i] += ((double)wave_out(i) - 0x800) * v[i].env;
        acc_n++;
        sample_frac += 1.0;
        if (sample_frac >= cyc_per_sample) { sample_frac -= cyc_per_sample; emit_sample(); }
    }
}

int sid_take_samples(int16_t *out, int max) {
    int n = nout < max ? nout : max;
    memcpy(out, outbuf, (size_t)n * 4);
    nout = 0;
    return n;
}

uint8_t sid_read(uint8_t r) {
    switch (r) {
    case 0x19: case 0x1A: return 0xFF;                      /* paddles: nothing connected */
    case 0x1B: return (uint8_t)(wave_out(2) >> 4);          /* voice 3 oscillator (games use it as a random number) */
    case 0x1C: return v[2].env;
    }
    return 0;
}

void sid_write(uint8_t r, uint8_t val) {
    sreg[r] = val;
    if (r < 21) {
        Voice *o = &v[r / 7];
        switch (r % 7) {
        case 0: o->freq = (uint16_t)((o->freq & 0xFF00) | val); break;
        case 1: o->freq = (uint16_t)((o->freq & 0x00FF) | (val << 8)); break;
        case 2: o->pw = (uint16_t)((o->pw & 0xF00) | val); break;
        case 3: o->pw = (uint16_t)((o->pw & 0x0FF) | ((val & 0x0F) << 8)); break;
        case 4: {
            uint8_t old = o->ctrl;
            o->ctrl = val;
            if (val & 8) { o->acc = 0; o->lfsr = 0x7FFFF8; }
            if ((val & 1) && !(old & 1)) { o->state = 0; o->rate_period = rate_periods[o->ad >> 4]; o->hold_zero = 0; }
            else if (!(val & 1) && (old & 1)) { o->state = 2; o->rate_period = rate_periods[o->sr & 0x0F]; }
            break; }
        case 5: o->ad = val;
            if (o->state == 0) o->rate_period = rate_periods[val >> 4];
            else if (o->state == 1) o->rate_period = rate_periods[val & 0x0F];
            break;
        case 6: o->sr = val;
            if (o->state == 2) o->rate_period = rate_periods[val & 0x0F];
            break;
        }
        return;
    }
    switch (r) {
    case 0x15: f_lo = val; break;
    case 0x16: f_hi = val; break;
    case 0x17: f_res = val; break;
    case 0x18: f_mode = val; break;
    }
}
