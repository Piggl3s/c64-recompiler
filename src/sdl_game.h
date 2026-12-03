/* Interface between the SDL frontend and the generated game data. */
#ifndef SDL_GAME_H
#define SDL_GAME_H
#include "runner.h"
void game_builtin(GameCfg *g);        /* fills in the compiled-in disks, ROMs and settings */
const char *game_buttons(void);       /* pad button map, e.g. "A=FIRE B=SPACE" */
void sdl_start_machine(void);
int sdl_frame(void);
void sdl_parse_buttons(const char *spec);
int sdl_button_key(int b);
#endif
