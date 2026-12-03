#ifndef BUILD_CORE_H
#define BUILD_CORE_H
#include "runner.h"
int detect_media(const uint8_t *d, size_t n);
void detect_command(int media, const uint8_t *img, size_t n, char *cmd, size_t cap);
int trace_game(const GameCfg *g, int minutes, int sessions, void (*log)(const char *));
int write_game_data_c(const GameCfg *g, const char *buttons, const char *path);
#endif
