/* Entry point. A game .exe carries its data (disks, ROMs, settings) appended
   at the end; the recompiler tool runs the builder when it has none. */
#include "win32api.h"
#include "c64.h"
#include "runner.h"

void builder_main(void);

void entry(void) {
    static GameCfg g;
    if (payload_read(&g)) runner_main(&g);
#ifndef GAME_ONLY
    builder_main();
#else
    MessageBoxA(0, "This game has no game data attached.", "C64 game", 0x10);
#endif
    ExitProcess(0);
}
