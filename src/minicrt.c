/* Minimal C runtime for the freestanding Windows builds. */
#include <stddef.h>
#include <stdarg.h>
#include <stdint.h>
#include "win32api.h"

int _fltused = 1;

void *memcpy(void *d, const void *s, size_t n) { unsigned char *a = d; const unsigned char *b = s; while (n--) *a++ = *b++; return d; }
void *memmove(void *d, const void *s, size_t n) {
    unsigned char *a = d; const unsigned char *b = s;
    if (a < b) while (n--) *a++ = *b++;
    else { a += n; b += n; while (n--) *--a = *--b; }
    return d;
}
void *memset(void *d, int c, size_t n) { unsigned char *a = d; while (n--) *a++ = (unsigned char)c; return d; }
int memcmp(const void *x, const void *y, size_t n) {
    const unsigned char *a = x, *b = y;
    for (; n; n--, a++, b++) if (*a != *b) return *a - *b;
    return 0;
}
size_t strlen(const char *s) { size_t n = 0; while (s[n]) n++; return n; }
char *strcpy(char *d, const char *s) { char *r = d; while ((*d++ = *s++)) {} return r; }
char *strcat(char *d, const char *s) { strcpy(d + strlen(d), s); return d; }
int strcmp(const char *a, const char *b) { while (*a && *a == *b) { a++; b++; } return (unsigned char)*a - (unsigned char)*b; }
int strncmp(const char *a, const char *b, size_t n) {
    for (; n; n--, a++, b++) { if (*a != *b) return (unsigned char)*a - (unsigned char)*b; if (!*a) return 0; }
    return 0;
}
char *strrchr(const char *s, int c) { const char *r = 0; for (; *s; s++) if (*s == (char)c) r = s; return (char *)r; }
char *strchr(const char *s, int c) { for (; *s; s++) if (*s == (char)c) return (char *)s; return c ? 0 : (char *)s; }
int atoi(const char *s) { int v = 0, neg = 0; while (*s == ' ') s++; if (*s == '-') { neg = 1; s++; } while (*s >= '0' && *s <= '9') v = v * 10 + (*s++ - '0'); return neg ? -v : v; }
int abs(int x) { return x < 0 ? -x : x; }
_Noreturn void exit(int code) { ExitProcess((unsigned)code); for (;;) {} }

void *malloc(size_t n) { return HeapAlloc(GetProcessHeap(), 0, n ? n : 1); }
void *calloc(size_t a, size_t b) { return HeapAlloc(GetProcessHeap(), 8 /* HEAP_ZERO_MEMORY */, a * b ? a * b : 1); }
void *realloc(void *p, size_t n) { return p ? HeapReAlloc(GetProcessHeap(), 0, p, n ? n : 1) : malloc(n); }
void free(void *p) { if (p) HeapFree(GetProcessHeap(), 0, p); }

int vsnprintf(char *buf, size_t size, const char *fmt, va_list ap) {
    size_t o = 0;
#define PUT(c) do { if (o + 1 < size) buf[o] = (char)(c); o++; } while (0)
    for (const char *p = fmt; *p; p++) {
        if (*p != '%') { PUT(*p); continue; }
        p++;
        if (*p == '%') { PUT('%'); continue; }
        int width = 0, zero = 0, lng = 0, left = 0;
        if (*p == '-') { left = 1; p++; }
        if (*p == '0') { zero = 1; p++; }
        while (*p >= '0' && *p <= '9') width = width * 10 + (*p++ - '0');
        while (*p == 'l' || *p == 'z') { lng++; p++; }
        if (*p == 's') {
            const char *s = va_arg(ap, const char *); if (!s) s = "(null)";
            int n = (int)strlen(s);
            if (!left) for (int i = n; i < width; i++) PUT(' ');
            while (*s) PUT(*s++);
            if (left) for (int i = n; i < width; i++) PUT(' ');
            continue;
        }
        if (*p == 'c') { PUT((char)va_arg(ap, int)); continue; }
        unsigned long long v; int base = 10, neg = 0;
        if (*p == 'X' || *p == 'x' || *p == 'u') {
            if (*p != 'u') base = 16;
            v = lng ? va_arg(ap, unsigned long long) : va_arg(ap, unsigned);
        } else {
            long long sv = lng ? va_arg(ap, long long) : va_arg(ap, int);
            if (sv < 0) { neg = 1; v = (unsigned long long)-sv; } else v = (unsigned long long)sv;
        }
        char tmp[32]; int n = 0;
        do { int dg = (int)(v % (unsigned)base); tmp[n++] = (char)(dg < 10 ? '0' + dg : (*p == 'x' ? 'a' : 'A') + dg - 10); v /= (unsigned)base; } while (v);
        if (neg) tmp[n++] = '-';
        while (n < width) tmp[n++] = zero ? '0' : ' ';
        while (n) PUT(tmp[--n]);
    }
    if (size) buf[o < size ? o : size - 1] = 0;
    return (int)o;
#undef PUT
}
int snprintf(char *buf, size_t size, const char *fmt, ...) {
    va_list ap; va_start(ap, fmt);
    int r = vsnprintf(buf, size, fmt, ap);
    va_end(ap); return r;
}

/* buffered files: "w" writes (buffered), "r" reads (unbuffered) */
typedef struct MiniFile { HANDLE h; size_t n; int rd; char buf[65536]; } FILE;
FILE *fopen(const char *name, const char *mode) {
    int rd = mode && mode[0] == 'r';
    HANDLE h = rd ? CreateFileA(name, GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING, 0x80, 0)
                  : CreateFileA(name, GENERIC_WRITE, 0, 0, CREATE_ALWAYS, 0x80, 0);
    if (h == INVALID_HANDLE) return 0;
    FILE *f = (FILE *)malloc(sizeof *f);
    f->h = h; f->n = 0; f->rd = rd;
    return f;
}
size_t fread(void *p, size_t sz, size_t cnt, FILE *f) {
    DWORD got = 0;
    if (!f->rd || !sz || !ReadFile(f->h, p, (DWORD)(sz * cnt), &got, 0)) return 0;
    return got / sz;
}
static void flush_(FILE *f) { DWORD w; if (!f->rd && f->n) WriteFile(f->h, f->buf, (DWORD)f->n, &w, 0); f->n = 0; }
size_t fwrite(const void *p, size_t sz, size_t cnt, FILE *f) {
    const char *c = (const char *)p; size_t n = sz * cnt;
    for (size_t i = 0; i < n; i++) { if (f->n == sizeof f->buf) flush_(f); f->buf[f->n++] = c[i]; }
    return cnt;
}
int fputc(int c, FILE *f) { char ch = (char)c; fwrite(&ch, 1, 1, f); return c; }
int fputs(const char *s, FILE *f) { fwrite(s, 1, strlen(s), f); return 0; }
int fprintf(FILE *f, const char *fmt, ...) {
    char tmp[4096];
    va_list ap; va_start(ap, fmt);
    int n = vsnprintf(tmp, sizeof tmp, fmt, ap);
    va_end(ap);
    if (n > (int)sizeof tmp - 1) n = (int)sizeof tmp - 1;
    fwrite(tmp, 1, (size_t)n, f);
    return n;
}
int fclose(FILE *f) { flush_(f); CloseHandle(f->h); free(f); return 0; }

/* heapsort-based qsort (not stable; callers break ties themselves) */
static void swap_(unsigned char *a, unsigned char *b, size_t n) { while (n--) { unsigned char t = *a; *a++ = *b; *b++ = t; } }
static void sift_(unsigned char *base, size_t root, size_t n, size_t sz, int (*cmp)(const void *, const void *)) {
    for (;;) {
        size_t child = root * 2 + 1;
        if (child >= n) return;
        if (child + 1 < n && cmp(base + child * sz, base + (child + 1) * sz) < 0) child++;
        if (cmp(base + root * sz, base + child * sz) >= 0) return;
        swap_(base + root * sz, base + child * sz, sz);
        root = child;
    }
}
void qsort(void *b, size_t n, size_t sz, int (*cmp)(const void *, const void *)) {
    unsigned char *base = (unsigned char *)b;
    if (n < 2) return;
    for (size_t i = n / 2; i-- > 0;) sift_(base, i, n, sz, cmp);
    for (size_t end = n - 1; end > 0; end--) { swap_(base, base + end * sz, sz); sift_(base, 0, end, sz, cmp); }
}
