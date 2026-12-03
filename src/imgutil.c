/* Image helpers for custom icons (see imgutil.h). */
#include "imgutil.h"
#include <stdlib.h>
#include <string.h>

void img_free(Img *im) { free(im->px); im->px = 0; im->w = im->h = 0; }

/* ---------------- scaling ---------------- */
/* Downscaling averages every source pixel the destination pixel covers (with
   alpha weighting, so clear areas don't darken edges); enlarging copies the
   nearest pixel, which keeps pixel art sharp. */
int img_scale(const Img *s, int dw, int dh, Img *o) {
    if (!s->px || s->w <= 0 || s->h <= 0 || dw <= 0 || dh <= 0) return 0;
    o->w = dw; o->h = dh;
    o->px = (uint32_t *)malloc((size_t)dw * dh * 4);
    if (!o->px) return 0;
    if (dw >= s->w && dh >= s->h) {
        for (int y = 0; y < dh; y++) {
            int sy = (int)((int64_t)y * s->h / dh);
            for (int x = 0; x < dw; x++) o->px[y * dw + x] = s->px[sy * s->w + (int)((int64_t)x * s->w / dw)];
        }
        return 1;
    }
    /* box filter in fixed point: source coordinates in 1/256ths */
    for (int y = 0; y < dh; y++) {
        int64_t y0 = (int64_t)y * s->h * 256 / dh, y1 = (int64_t)(y + 1) * s->h * 256 / dh;
        for (int x = 0; x < dw; x++) {
            int64_t x0 = (int64_t)x * s->w * 256 / dw, x1 = (int64_t)(x + 1) * s->w * 256 / dw;
            double a = 0, r = 0, g = 0, b = 0, wsum = 0;
            for (int64_t sy = y0 >> 8; sy * 256 < y1 && sy < s->h; sy++) {
                int64_t ty0 = sy * 256 > y0 ? sy * 256 : y0, ty1 = (sy + 1) * 256 < y1 ? (sy + 1) * 256 : y1;
                double wy = (double)(ty1 - ty0);
                if (wy <= 0) continue;
                for (int64_t sx = x0 >> 8; sx * 256 < x1 && sx < s->w; sx++) {
                    int64_t tx0 = sx * 256 > x0 ? sx * 256 : x0, tx1 = (sx + 1) * 256 < x1 ? (sx + 1) * 256 : x1;
                    double wgt = wy * (double)(tx1 - tx0);
                    if (wgt <= 0) continue;
                    uint32_t p = s->px[sy * s->w + sx];
                    double pa = (double)(p >> 24) * wgt;
                    a += pa; r += ((p >> 16) & 255) * pa; g += ((p >> 8) & 255) * pa; b += (p & 255) * pa;
                    wsum += wgt;
                }
            }
            uint32_t v = 0;
            if (wsum > 0 && a > 0) {
                int ia = (int)(a / wsum + 0.5), ir = (int)(r / a + 0.5), ig = (int)(g / a + 0.5), ib = (int)(b / a + 0.5);
                if (ia > 255) ia = 255;
                if (ir > 255) ir = 255;
                if (ig > 255) ig = 255;
                if (ib > 255) ib = 255;
                v = ((uint32_t)ia << 24) | ((uint32_t)ir << 16) | ((uint32_t)ig << 8) | (uint32_t)ib;
            }
            o->px[y * dw + x] = v;
        }
    }
    return 1;
}

int img_square(const Img *s, int size, int mode, Img *o) {
    if (!s->px || s->w <= 0 || s->h <= 0) return 0;
    int64_t sw = s->w, sh = s->h;
    int dw, dh;
    int wide = sw * size >= sh * size && sw >= sh;
    if ((mode == ICON_FIT) == wide) { dw = size; dh = (int)((sh * size + sw / 2) / sw); }
    else { dh = size; dw = (int)((sw * size + sh / 2) / sh); }
    if (dw < 1) dw = 1;
    if (dh < 1) dh = 1;
    /* pixel art: prefer a whole-number enlargement when it is close */
    if (mode == ICON_FIT && s->w <= size && s->h <= size) {
        int k = size / (s->w > s->h ? s->w : s->h);
        if (k >= 1 && (s->w > s->h ? s->w : s->h) * k >= size * 7 / 8) { dw = s->w * k; dh = s->h * k; }
    }
    Img t;
    if (!img_scale(s, dw, dh, &t)) return 0;
    o->w = o->h = size;
    o->px = (uint32_t *)calloc((size_t)size * size, 4);
    if (!o->px) { img_free(&t); return 0; }
    int ox = (size - dw) / 2, oy = (size - dh) / 2;   /* negative = crop (FILL) */
    for (int y = 0; y < size; y++) {
        int sy = y - oy;
        if (sy < 0 || sy >= dh) continue;
        for (int x = 0; x < size; x++) {
            int sx = x - ox;
            if (sx >= 0 && sx < dw) o->px[y * size + x] = t.px[sy * dw + sx];
        }
    }
    img_free(&t);
    return 1;
}

/* ---------------- growable byte buffer ---------------- */
typedef struct { uint8_t *p; size_t n, cap; int bitbuf, bitcnt; } Buf;
static void put(Buf *b, int v) {
    if (b->n == b->cap) { b->cap = b->cap ? b->cap * 2 : 4096; b->p = (uint8_t *)realloc(b->p, b->cap); }
    b->p[b->n++] = (uint8_t)v;
}
static void put16be(Buf *b, int v) { put(b, v >> 8); put(b, v & 255); }
static void put16(Buf *b, int v) { put(b, v & 255); put(b, (v >> 8) & 255); }
static void put32(Buf *b, uint32_t v) { put16(b, (int)(v & 0xFFFF)); put16(b, (int)(v >> 16)); }
static void putn(Buf *b, const void *d, size_t n) { for (size_t i = 0; i < n; i++) put(b, ((const uint8_t *)d)[i]); }

/* ---------------- baseline JPEG encoder ---------------- */
static const uint8_t zz[64] = {0, 1, 8, 16, 9, 2, 3, 10, 17, 24, 32, 25, 18, 11, 4, 5, 12, 19, 26, 33, 40, 48,
                               41, 34, 27, 20, 13, 6, 7, 14, 21, 28, 35, 42, 49, 56, 57, 50, 43, 36, 29, 22,
                               15, 23, 30, 37, 44, 51, 58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63};
static const uint8_t q_lum[64] = {16, 11, 10, 16, 24, 40, 51, 61, 12, 12, 14, 19, 26, 58, 60, 55,
                                  14, 13, 16, 24, 40, 57, 69, 56, 14, 17, 22, 29, 51, 87, 80, 62,
                                  18, 22, 37, 56, 68, 109, 103, 77, 24, 35, 55, 64, 81, 104, 113, 92,
                                  49, 64, 78, 87, 103, 121, 120, 101, 72, 92, 95, 98, 112, 100, 103, 99};
static const uint8_t q_chr[64] = {17, 18, 24, 47, 99, 99, 99, 99, 18, 21, 26, 66, 99, 99, 99, 99,
                                  24, 26, 56, 99, 99, 99, 99, 99, 47, 66, 99, 99, 99, 99, 99, 99,
                                  99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99,
                                  99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99};
static const uint8_t dc_lum_bits[16] = {0, 1, 5, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0};
static const uint8_t dc_chr_bits[16] = {0, 3, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0};
static const uint8_t dc_vals[12] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11};
static const uint8_t ac_lum_bits[16] = {0, 2, 1, 3, 3, 2, 4, 3, 5, 5, 4, 4, 0, 0, 1, 0x7d};
static const uint8_t ac_lum_vals[162] = {
    0x01, 0x02, 0x03, 0x00, 0x04, 0x11, 0x05, 0x12, 0x21, 0x31, 0x41, 0x06, 0x13, 0x51, 0x61, 0x07, 0x22, 0x71, 0x14, 0x32, 0x81,
    0x91, 0xa1, 0x08, 0x23, 0x42, 0xb1, 0xc1, 0x15, 0x52, 0xd1, 0xf0, 0x24, 0x33, 0x62, 0x72, 0x82, 0x09, 0x0a, 0x16, 0x17, 0x18,
    0x19, 0x1a, 0x25, 0x26, 0x27, 0x28, 0x29, 0x2a, 0x34, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3a, 0x43, 0x44, 0x45, 0x46, 0x47, 0x48,
    0x49, 0x4a, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59, 0x5a, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68, 0x69, 0x6a, 0x73, 0x74, 0x75,
    0x76, 0x77, 0x78, 0x79, 0x7a, 0x83, 0x84, 0x85, 0x86, 0x87, 0x88, 0x89, 0x8a, 0x92, 0x93, 0x94, 0x95, 0x96, 0x97, 0x98, 0x99,
    0x9a, 0xa2, 0xa3, 0xa4, 0xa5, 0xa6, 0xa7, 0xa8, 0xa9, 0xaa, 0xb2, 0xb3, 0xb4, 0xb5, 0xb6, 0xb7, 0xb8, 0xb9, 0xba, 0xc2, 0xc3,
    0xc4, 0xc5, 0xc6, 0xc7, 0xc8, 0xc9, 0xca, 0xd2, 0xd3, 0xd4, 0xd5, 0xd6, 0xd7, 0xd8, 0xd9, 0xda, 0xe1, 0xe2, 0xe3, 0xe4, 0xe5,
    0xe6, 0xe7, 0xe8, 0xe9, 0xea, 0xf1, 0xf2, 0xf3, 0xf4, 0xf5, 0xf6, 0xf7, 0xf8, 0xf9, 0xfa};
static const uint8_t ac_chr_bits[16] = {0, 2, 1, 2, 4, 4, 3, 4, 7, 5, 4, 4, 0, 1, 2, 0x77};
static const uint8_t ac_chr_vals[162] = {
    0x00, 0x01, 0x02, 0x03, 0x11, 0x04, 0x05, 0x21, 0x31, 0x06, 0x12, 0x41, 0x51, 0x07, 0x61, 0x71, 0x13, 0x22, 0x32, 0x81, 0x08,
    0x14, 0x42, 0x91, 0xa1, 0xb1, 0xc1, 0x09, 0x23, 0x33, 0x52, 0xf0, 0x15, 0x62, 0x72, 0xd1, 0x0a, 0x16, 0x24, 0x34, 0xe1, 0x25,
    0xf1, 0x17, 0x18, 0x19, 0x1a, 0x26, 0x27, 0x28, 0x29, 0x2a, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3a, 0x43, 0x44, 0x45, 0x46, 0x47,
    0x48, 0x49, 0x4a, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59, 0x5a, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68, 0x69, 0x6a, 0x73, 0x74,
    0x75, 0x76, 0x77, 0x78, 0x79, 0x7a, 0x82, 0x83, 0x84, 0x85, 0x86, 0x87, 0x88, 0x89, 0x8a, 0x92, 0x93, 0x94, 0x95, 0x96, 0x97,
    0x98, 0x99, 0x9a, 0xa2, 0xa3, 0xa4, 0xa5, 0xa6, 0xa7, 0xa8, 0xa9, 0xaa, 0xb2, 0xb3, 0xb4, 0xb5, 0xb6, 0xb7, 0xb8, 0xb9, 0xba,
    0xc2, 0xc3, 0xc4, 0xc5, 0xc6, 0xc7, 0xc8, 0xc9, 0xca, 0xd2, 0xd3, 0xd4, 0xd5, 0xd6, 0xd7, 0xd8, 0xd9, 0xda, 0xe2, 0xe3, 0xe4,
    0xe5, 0xe6, 0xe7, 0xe8, 0xe9, 0xea, 0xf2, 0xf3, 0xf4, 0xf5, 0xf6, 0xf7, 0xf8, 0xf9, 0xfa};

typedef struct { uint16_t code[256]; uint8_t size[256]; } Huff;
static void huff_build(Huff *h, const uint8_t *bits, const uint8_t *vals) {
    int code = 0, k = 0;
    memset(h, 0, sizeof *h);
    for (int len = 1; len <= 16; len++) {
        for (int i = 0; i < bits[len - 1]; i++) { h->code[vals[k]] = (uint16_t)code; h->size[vals[k]] = (uint8_t)len; k++; code++; }
        code <<= 1;
    }
}
static void put_bits(Buf *b, int code, int n) {
    for (int i = n - 1; i >= 0; i--) {
        b->bitbuf = (b->bitbuf << 1) | ((code >> i) & 1);
        if (++b->bitcnt == 8) {
            put(b, b->bitbuf & 255);
            if ((b->bitbuf & 255) == 0xFF) put(b, 0);   /* byte stuffing */
            b->bitbuf = 0; b->bitcnt = 0;
        }
    }
}
static int bit_category(int v) { int a = v < 0 ? -v : v, n = 0; while (a) { n++; a >>= 1; } return n; }
static void put_value(Buf *b, int v, int n) { if (v < 0) v += (1 << n) - 1; put_bits(b, v, n); }

/* cos((2x+1) u pi / 16), from a short series (no maths library here) */
static double cos_(double x) {
    const double PI = 3.14159265358979323846;
    while (x > PI) x -= 2 * PI;
    while (x < -PI) x += 2 * PI;
    double x2 = x * x, term = 1, sum = 1;
    for (int i = 1; i < 14; i++) { term *= -x2 / ((2 * i - 1) * (2 * i)); sum += term; }
    return sum;
}
static double dct_c[8][8];
static void dct_init(void) {
    static int done;
    if (done) return;
    for (int u = 0; u < 8; u++)
        for (int x = 0; x < 8; x++) dct_c[u][x] = cos_((2 * x + 1) * u * 3.14159265358979323846 / 16) * (u ? 0.5 : 0.35355339059327373);
    done = 1;
}
static int round_(double v) { return v >= 0 ? (int)(v + 0.5) : -(int)(-v + 0.5); }
static void encode_block(Buf *b, const double in[64], const uint8_t *q, int *dc_prev, const Huff *dc, const Huff *ac) {
    double tmp[64];
    for (int y = 0; y < 8; y++)
        for (int u = 0; u < 8; u++) { double s = 0; for (int x = 0; x < 8; x++) s += dct_c[u][x] * in[y * 8 + x]; tmp[y * 8 + u] = s; }
    int coef[64];
    for (int v = 0; v < 8; v++)
        for (int u = 0; u < 8; u++) {
            double s = 0;
            for (int y = 0; y < 8; y++) s += dct_c[v][y] * tmp[y * 8 + u];
            coef[v * 8 + u] = round_(s / q[v * 8 + u]);
        }
    int diff = coef[0] - *dc_prev; *dc_prev = coef[0];
    int n = bit_category(diff);
    put_bits(b, dc->code[n], dc->size[n]); put_value(b, diff, n);
    int run = 0;
    for (int k = 1; k < 64; k++) {
        int v = coef[zz[k]];
        if (!v) { run++; continue; }
        while (run > 15) { put_bits(b, ac->code[0xF0], ac->size[0xF0]); run -= 16; }
        n = bit_category(v);
        int sym = (run << 4) | n;
        put_bits(b, ac->code[sym], ac->size[sym]); put_value(b, v, n);
        run = 0;
    }
    if (run) put_bits(b, ac->code[0], ac->size[0]);
}
static void put_dht(Buf *b, int cls_id, const uint8_t *bits, const uint8_t *vals, int nvals) {
    put16be(b, 0xFFC4); put16be(b, 2 + 1 + 16 + nvals); put(b, cls_id);
    putn(b, bits, 16); putn(b, vals, (size_t)nvals);
}
uint8_t *jpeg_encode(const Img *im, int quality, size_t *len) {
    dct_init();
    if (quality < 1) quality = 1;
    if (quality > 100) quality = 100;
    int scale = quality < 50 ? 5000 / quality : 200 - quality * 2;
    uint8_t ql[64], qc[64];
    for (int i = 0; i < 64; i++) {
        int a = (q_lum[i] * scale + 50) / 100, c = (q_chr[i] * scale + 50) / 100;
        ql[i] = (uint8_t)(a < 1 ? 1 : a > 255 ? 255 : a); qc[i] = (uint8_t)(c < 1 ? 1 : c > 255 ? 255 : c);
    }
    Huff hdl, hdc, hal, hac;
    huff_build(&hdl, dc_lum_bits, dc_vals); huff_build(&hdc, dc_chr_bits, dc_vals);
    huff_build(&hal, ac_lum_bits, ac_lum_vals); huff_build(&hac, ac_chr_bits, ac_chr_vals);
    Buf b; memset(&b, 0, sizeof b);
    put16be(&b, 0xFFD8);
    static const uint8_t jfif[] = {0xFF, 0xE0, 0, 16, 'J', 'F', 'I', 'F', 0, 1, 1, 0, 0, 1, 0, 1, 0, 0};
    putn(&b, jfif, sizeof jfif);
    put16be(&b, 0xFFDB); put16be(&b, 2 + 65 * 2);
    put(&b, 0); for (int i = 0; i < 64; i++) put(&b, ql[zz[i]]);
    put(&b, 1); for (int i = 0; i < 64; i++) put(&b, qc[zz[i]]);
    put16be(&b, 0xFFC0); put16be(&b, 17); put(&b, 8); put16be(&b, im->h); put16be(&b, im->w); put(&b, 3);
    put(&b, 1); put(&b, 0x11); put(&b, 0);
    put(&b, 2); put(&b, 0x11); put(&b, 1);
    put(&b, 3); put(&b, 0x11); put(&b, 1);
    put_dht(&b, 0x00, dc_lum_bits, dc_vals, 12); put_dht(&b, 0x10, ac_lum_bits, ac_lum_vals, 162);
    put_dht(&b, 0x01, dc_chr_bits, dc_vals, 12); put_dht(&b, 0x11, ac_chr_bits, ac_chr_vals, 162);
    put16be(&b, 0xFFDA); put16be(&b, 12); put(&b, 3);
    put(&b, 1); put(&b, 0x00); put(&b, 2); put(&b, 0x11); put(&b, 3); put(&b, 0x11);
    put(&b, 0); put(&b, 63); put(&b, 0);
    int dcy = 0, dcb = 0, dcr = 0;
    for (int by = 0; by < im->h; by += 8)
        for (int bx = 0; bx < im->w; bx += 8) {
            double Y[64], Cb[64], Cr[64];
            for (int y = 0; y < 8; y++)
                for (int x = 0; x < 8; x++) {
                    int sx = bx + x < im->w ? bx + x : im->w - 1, sy = by + y < im->h ? by + y : im->h - 1;
                    uint32_t p = im->px[sy * im->w + sx];
                    int a = (int)(p >> 24);   /* clear areas on black */
                    double r = ((p >> 16) & 255) * a / 255.0, g = ((p >> 8) & 255) * a / 255.0, bl = (p & 255) * a / 255.0;
                    Y[y * 8 + x] = 0.299 * r + 0.587 * g + 0.114 * bl - 128;
                    Cb[y * 8 + x] = -0.168736 * r - 0.331264 * g + 0.5 * bl;
                    Cr[y * 8 + x] = 0.5 * r - 0.418688 * g - 0.081312 * bl;
                }
            encode_block(&b, Y, ql, &dcy, &hdl, &hal);
            encode_block(&b, Cb, qc, &dcb, &hdc, &hac);
            encode_block(&b, Cr, qc, &dcr, &hdc, &hac);
        }
    if (b.bitcnt) put_bits(&b, 0x7F, 8 - b.bitcnt);   /* pad with 1 bits */
    put16be(&b, 0xFFD9);
    *len = b.n;
    return b.p;
}

/* ---------------- Windows icons ---------------- */
static const int icon_sizes[4] = {16, 32, 48, 256};
/* one icon image: BITMAPINFOHEADER (height doubled), 32-bit BGRA rows bottom
   up, then an all-zero AND mask (the alpha channel does the transparency) */
static void put_dib(Buf *b, const Img *im) {
    int w = im->w, h = im->h, mask_row = ((w + 31) / 32) * 4;
    put32(b, 40); put32(b, (uint32_t)w); put32(b, (uint32_t)(h * 2)); put16(b, 1); put16(b, 32);
    put32(b, 0); put32(b, (uint32_t)(w * h * 4 + mask_row * h)); put32(b, 0); put32(b, 0); put32(b, 0); put32(b, 0);
    for (int y = h - 1; y >= 0; y--)
        for (int x = 0; x < w; x++) put32(b, im->px[y * w + x]);
    for (int i = 0; i < mask_row * h; i++) put(b, 0);
}
static int make_icons(const Img *sq, Buf dib[4]) {
    for (int i = 0; i < 4; i++) {
        Img t;
        memset(&dib[i], 0, sizeof dib[i]);
        if (icon_sizes[i] == sq->w) { put_dib(&dib[i], sq); continue; }
        if (!img_scale(sq, icon_sizes[i], icon_sizes[i], &t)) return 0;
        put_dib(&dib[i], &t);
        img_free(&t);
    }
    return 1;
}
static void res_header(Buf *b, uint32_t size, int type, int id, int flags) {
    put32(b, size); put32(b, 32);
    put16(b, 0xFFFF); put16(b, type); put16(b, 0xFFFF); put16(b, id);
    put32(b, 0); put16(b, flags); put16(b, 0x0409); put32(b, 0); put32(b, 0);
}
static void pad4(Buf *b) { while (b->n & 3) put(b, 0); }
uint8_t *icon_res_build(const Img *sq, size_t *len) {
    Buf dib[4], b; memset(&b, 0, sizeof b);
    if (!make_icons(sq, dib)) return 0;
    res_header(&b, 0, 0, 0, 0);   /* the empty first entry every .res starts with */
    for (int i = 0; i < 4; i++) { res_header(&b, (uint32_t)dib[i].n, 3 /* RT_ICON */, i + 1, 0x1010); putn(&b, dib[i].p, dib[i].n); pad4(&b); }
    res_header(&b, 6 + 14 * 4, 14 /* RT_GROUP_ICON */, 1, 0x1030);
    put16(&b, 0); put16(&b, 1); put16(&b, 4);
    for (int i = 0; i < 4; i++) {
        int s = icon_sizes[i] >= 256 ? 0 : icon_sizes[i];
        put(&b, s); put(&b, s); put(&b, 0); put(&b, 0); put16(&b, 1); put16(&b, 32); put32(&b, (uint32_t)dib[i].n); put16(&b, i + 1);
    }
    pad4(&b);
    for (int i = 0; i < 4; i++) free(dib[i].p);
    *len = b.n;
    return b.p;
}
uint8_t *icon_ico_build(const Img *sq, size_t *len) {
    Buf dib[4], b; memset(&b, 0, sizeof b);
    if (!make_icons(sq, dib)) return 0;
    put16(&b, 0); put16(&b, 1); put16(&b, 4);
    uint32_t off = 6 + 16 * 4;
    for (int i = 0; i < 4; i++) {
        int s = icon_sizes[i] >= 256 ? 0 : icon_sizes[i];
        put(&b, s); put(&b, s); put(&b, 0); put(&b, 0); put16(&b, 1); put16(&b, 32); put32(&b, (uint32_t)dib[i].n); put32(&b, off);
        off += (uint32_t)dib[i].n;
    }
    for (int i = 0; i < 4; i++) { putn(&b, dib[i].p, dib[i].n); free(dib[i].p); }
    *len = b.n;
    return b.p;
}
