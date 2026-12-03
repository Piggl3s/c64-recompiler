/* Small image helpers for custom game icons: scale a picture to a square,
   write a baseline JPEG (Switch .nro icon, 256x256) and a Windows icon
   resource (.res with 16/32/48/256 px icons). Portable C, no libraries. */
#ifndef IMGUTIL_H
#define IMGUTIL_H
#include <stdint.h>
#include <stddef.h>

typedef struct { int w, h; uint32_t *px; } Img;   /* 0xAARRGGBB, rows top to bottom */

enum { ICON_FIT, ICON_FILL };
/* the picture scaled into a size x size square: FIT keeps all of it (clear
   bars), FILL covers the square (edges cropped). Small pixel art is enlarged
   with sharp pixels. Returns 0 on failure. */
int img_square(const Img *src, int size, int mode, Img *out);
int img_scale(const Img *src, int dw, int dh, Img *out);
void img_free(Img *im);

/* baseline JPEG, transparent areas on black; malloc'd buffer */
uint8_t *jpeg_encode(const Img *im, int quality, size_t *len);
/* Windows .res holding icon group 1 (what the game window and Explorer use) */
uint8_t *icon_res_build(const Img *square256, size_t *len);
/* the same icons as a .ico file (for checking) */
uint8_t *icon_ico_build(const Img *square256, size_t *len);
#endif
