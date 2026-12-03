#ifndef RUNNER_H
#define RUNNER_H
#include <stdint.h>
#include <stddef.h>
#define PAYLOAD_MAGIC "C64RPAY2"
#define MAX_MEDIA 8
enum { MEDIA_NONE = 0, MEDIA_D64 = 1, MEDIA_PRG = 2, MEDIA_T64 = 3 };
typedef struct {
    int media;
    char title[128];
    char cmd[256];                /* typed after boot; ~ = wait 1 s, \n = RETURN */
    char buttons[256];            /* controller map, e.g. "A=FIRE X=SPACE" (padmap.h) */
    int joyport;                  /* 1 or 2: which C64 joystick port the pad drives */
    char rom_name[64];            /* "Open ROMs" or where the original ROMs came from */
    uint8_t *rom[3];              /* KERNAL 8K, BASIC 8K, character set 4K */
    uint8_t *drive_rom;           /* the 1541's DOS (16K), or NULL: then no real drive for fast loaders */
    int nimg;                     /* disks of the game, in order (or one .prg / .t64) */
    uint8_t *img[MAX_MEDIA];
    size_t img_len[MAX_MEDIA];
} GameCfg;
void game_insert_media(const GameCfg *g);
extern const unsigned char osd_font[256][8];
int payload_read(GameCfg *g);
int payload_parse(const uint8_t *p, uint32_t len, GameCfg *g);
uint8_t *payload_build(const GameCfg *g, uint32_t *out_len);   /* includes trailer */
void runner_main(GameCfg *g);
/* the free MEGA65 Open ROMs, built in */
extern const uint8_t rom_open_kernal[8192], rom_open_basic[8192], rom_open_char[4096];
#endif
