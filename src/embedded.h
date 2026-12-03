#ifndef EMBEDDED_H
#define EMBEDDED_H
typedef struct { const char *name; const unsigned char *data; unsigned len; } EmbFile;
extern const EmbFile embedded_files[];
extern const EmbFile switch_files[];   /* devkitPro / SDL2 project */
#endif
