/* Screen size modes shared by the runners: the whole monitor picture, zoom
   (border cut off, shape kept) or stretch (border cut off, fill the window). */
#ifndef SCREEN_H
#define SCREEN_H
enum { VIEW_FULL, VIEW_ZOOM, VIEW_STRETCH, VIEW_COUNT };
typedef struct { int x, y, w, h; } ScrRect;
extern int view_mode;
extern const char *view_names[VIEW_COUNT];
void screen_reset(void);                       /* after a machine reset */
void screen_update_crop(void);                 /* once a frame, before the OSD is drawn */
ScrRect screen_source(void);                   /* part of fb to show */
ScrRect screen_dest(int ow, int oh);           /* where to draw it in an ow x oh output */
void screen_load(const char *cfg_path);        /* remember the mode between runs */
void screen_cycle(const char *cfg_path);
#endif
