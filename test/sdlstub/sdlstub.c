/* Fake SDL2: simulated clock, scripted input, audio queue that drains in real
   time, frame dumps. Controlled by environment variables:
   STUB_FRAMES=n   STUB_DUMP=every  STUB_EVENTS="frame:k|b|j:code:down,..."  STUB_OUT=dir */
#include "SDL.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static Uint64 now_us;
static long frames, max_frames = 500, dump_every;
static const char *outdir = "out";
static const void *last_pixels; static int last_pitch;
static double queued; static Uint64 last_drain; static long underruns, queued_total;
static struct { long f; int type; int code; int down; } ev[512]; static int nev, evi;
static SDL_Event pending[64]; static int npend;
struct SDL_Window { int dummy; }; struct SDL_Renderer { int dummy; }; struct SDL_Texture { int dummy; };
static struct SDL_Window w; static struct SDL_Renderer r; static struct SDL_Texture t;
static void drain(void) {
    double d = (double)(now_us - last_drain) * 44100.0 * 4 / 1e6; last_drain = now_us;
    if (queued > 0 && d > queued) underruns++;
    queued -= d; if (queued < 0) queued = 0;
}
int SDL_Init(Uint32 f) {
    (void)f;
    if (getenv("STUB_FRAMES")) max_frames = atol(getenv("STUB_FRAMES"));
    if (getenv("STUB_DUMP")) dump_every = atol(getenv("STUB_DUMP"));
    if (getenv("STUB_OUT")) outdir = getenv("STUB_OUT");
    const char *e = getenv("STUB_EVENTS");
    while (e && *e && nev < 512) {
        char ty; long fr; int code, down, n = 0;
        if (sscanf(e, "%ld:%c:%d:%d%n", &fr, &ty, &code, &down, &n) == 4) {
            ev[nev].f = fr; ev[nev].type = ty; ev[nev].code = code; ev[nev].down = down; nev++;
            e += n; if (*e == ',') e++;
        } else break;
    }
    return 0;
}
void SDL_Quit(void) {
    printf("stub: %ld frames presented in %.2f s simulated (%.2f fps), audio queued %ld bytes (%.2f s), underruns %ld\n",
           frames, now_us / 1e6, frames / (now_us / 1e6), queued_total, queued_total / (44100.0 * 4), underruns);
}
SDL_Window *SDL_CreateWindow(const char *ti, int x, int y, int ww, int h, Uint32 f) { (void)ti; (void)x; (void)y; (void)ww; (void)h; (void)f; return &w; }
int SDL_SetWindowFullscreen(SDL_Window *a, Uint32 b) { (void)a; (void)b; return 0; }
int SDL_SetHint(const char *a, const char *b) { (void)a; (void)b; return 1; }
SDL_Renderer *SDL_CreateRenderer(SDL_Window *a, int b, Uint32 c) { (void)a; (void)b; (void)c; return &r; }
static int tex_w = 768, tex_h = 544;
SDL_Texture *SDL_CreateTexture(SDL_Renderer *a, Uint32 b, int c, int d, int e) { (void)a; (void)b; (void)c; tex_w = d; tex_h = e; return &t; }
int SDL_UpdateTexture(SDL_Texture *a, const SDL_Rect *b, const void *p, int pitch) { (void)a; (void)b; last_pixels = p; last_pitch = pitch; return 0; }
int SDL_GetRendererOutputSize(SDL_Renderer *a, int *ww, int *h) { (void)a; *ww = 1280; *h = 720; return 0; }
int SDL_SetRenderDrawColor(SDL_Renderer *a, Uint8 b, Uint8 c, Uint8 d, Uint8 e) { (void)a; (void)b; (void)c; (void)d; (void)e; return 0; }
int SDL_RenderClear(SDL_Renderer *a) { (void)a; return 0; }
int SDL_RenderCopy(SDL_Renderer *a, SDL_Texture *b, const SDL_Rect *c, const SDL_Rect *d) {
    (void)a; (void)b;
    static SDL_Rect ls, ld; SDL_Rect s0 = {0, 0, tex_w, tex_h}; if (!c) c = &s0;
    if (d && (memcmp(c, &ls, sizeof ls) || memcmp(d, &ld, sizeof ld))) {
        ls = *c; ld = *d;
        printf("stub: frame %ld: source %d,%d %dx%d drawn at %d,%d size %dx%d on 1280x720\n", frames, c->x, c->y, c->w, c->h, d->x, d->y, d->w, d->h);
    }
    return 0;
}
void SDL_RenderPresent(SDL_Renderer *a) {
    (void)a;
    frames++;
    if (dump_every && frames % dump_every == 0 && last_pixels) {
        char nm[512]; snprintf(nm, sizeof nm, "%s/f%06ld.ppm", outdir, frames);
        FILE *f = fopen(nm, "wb"); int W = last_pitch / 4, H = tex_h;
        fprintf(f, "P6 %d %d 255\n", W, H);
        const Uint32 *px = (const Uint32 *)last_pixels;
        for (int i = 0; i < W * H; i++) { fputc(px[i] >> 16, f); fputc((px[i] >> 8) & 255, f); fputc(px[i] & 255, f); }
        fclose(f);
    }
    while (evi < nev && ev[evi].f <= frames) {
        SDL_Event e; memset(&e, 0, sizeof e);
        if (ev[evi].type == 'k') { e.type = ev[evi].down ? SDL_KEYDOWN : SDL_KEYUP; e.key.keysym.scancode = (SDL_Scancode)ev[evi].code; }
        else if (ev[evi].type == 'b') { e.type = ev[evi].down ? SDL_CONTROLLERBUTTONDOWN : SDL_CONTROLLERBUTTONUP; e.cbutton.button = (Uint8)ev[evi].code; }
        else if (ev[evi].type == 'j') { e.type = ev[evi].down ? SDL_JOYBUTTONDOWN : SDL_JOYBUTTONUP; e.jbutton.button = (Uint8)ev[evi].code; }
        else if (ev[evi].type == 'a') { e.type = SDL_CONTROLLERAXISMOTION; e.caxis.axis = (Uint8)ev[evi].code; e.caxis.value = (Sint16)(ev[evi].down * 30000); }
        pending[npend++] = e; evi++;
    }
    if (frames >= max_frames) { SDL_Event e; memset(&e, 0, sizeof e); e.type = SDL_QUIT; pending[npend++] = e; }
}
SDL_AudioDeviceID SDL_OpenAudioDevice(const char *a, int b, const SDL_AudioSpec *want, SDL_AudioSpec *have, int c) { (void)a; (void)b; (void)c; *have = *want; return 1; }
void SDL_PauseAudioDevice(SDL_AudioDeviceID a, int b) { (void)a; (void)b; }
void SDL_CloseAudioDevice(SDL_AudioDeviceID a) { (void)a; }
int SDL_QueueAudio(SDL_AudioDeviceID a, const void *d, Uint32 n) { (void)a; (void)d; drain(); queued += n; queued_total += n; return 0; }
Uint32 SDL_GetQueuedAudioSize(SDL_AudioDeviceID a) { (void)a; drain(); return (Uint32)queued; }
int SDL_PollEvent(SDL_Event *e) { if (!npend) return 0; *e = pending[0]; memmove(pending, pending + 1, sizeof(SDL_Event) * (size_t)--npend); return 1; }
int SDL_NumJoysticks(void) { return 1; }
SDL_Joystick *SDL_JoystickOpen(int i) { (void)i; return (SDL_Joystick *)&w; }
SDL_GameController *SDL_GameControllerOpen(int i) { (void)i; return (SDL_GameController *)&w; }
Uint64 SDL_GetPerformanceCounter(void) { return ++now_us; }
Uint64 SDL_GetPerformanceFrequency(void) { return 1000000; }
void SDL_Delay(Uint32 ms) { now_us += (Uint64)ms * 1000; }
