/* Minimal fake SDL2 for running the frontend headlessly in tests. Only the
   API the frontend uses, with SDL2's names, types and values. */
#pragma once
#include <stdint.h>
#include <stddef.h>
typedef uint8_t Uint8; typedef uint16_t Uint16; typedef int16_t Sint16; typedef uint32_t Uint32; typedef int32_t Sint32; typedef uint64_t Uint64;
typedef uint32_t SDL_AudioDeviceID; typedef int32_t SDL_JoystickID;
typedef struct SDL_Window SDL_Window; typedef struct SDL_Renderer SDL_Renderer; typedef struct SDL_Texture SDL_Texture;
typedef struct SDL_Joystick SDL_Joystick; typedef struct SDL_GameController SDL_GameController;
typedef struct { int x, y, w, h; } SDL_Rect;
typedef struct { int freq; Uint16 format; Uint8 channels, silence; Uint16 samples, padding; Uint32 size; void *callback, *userdata; } SDL_AudioSpec;
#define SDL_INIT_AUDIO 0x10u
#define SDL_INIT_VIDEO 0x20u
#define SDL_INIT_JOYSTICK 0x200u
#define SDL_INIT_GAMECONTROLLER 0x2000u
#define SDL_WINDOWPOS_CENTERED 0x2FFF0000u
#define SDL_WINDOW_FULLSCREEN 0x1u
#define SDL_WINDOW_RESIZABLE 0x20u
#define SDL_WINDOW_FULLSCREEN_DESKTOP (0x1u | 0x1000u)
#define SDL_RENDERER_ACCELERATED 0x2u
#define SDL_PIXELFORMAT_ARGB8888 0x16362004u
#define SDL_TEXTUREACCESS_STREAMING 1
#define SDL_HINT_RENDER_SCALE_QUALITY "SDL_RENDER_SCALE_QUALITY"
#define AUDIO_S16SYS 0x8010
enum { SDL_QUIT = 0x100, SDL_KEYDOWN = 0x300, SDL_KEYUP, SDL_JOYAXISMOTION = 0x600, SDL_JOYBUTTONDOWN = 0x603, SDL_JOYBUTTONUP,
       SDL_CONTROLLERAXISMOTION = 0x650, SDL_CONTROLLERBUTTONDOWN, SDL_CONTROLLERBUTTONUP, SDL_CONTROLLERDEVICEADDED };
typedef enum {
    SDL_SCANCODE_A = 4, SDL_SCANCODE_Z = 29, SDL_SCANCODE_1 = 30, SDL_SCANCODE_9 = 38, SDL_SCANCODE_0 = 39,
    SDL_SCANCODE_RETURN = 40, SDL_SCANCODE_ESCAPE = 41, SDL_SCANCODE_BACKSPACE = 42, SDL_SCANCODE_TAB = 43, SDL_SCANCODE_SPACE = 44,
    SDL_SCANCODE_MINUS = 45, SDL_SCANCODE_EQUALS = 46, SDL_SCANCODE_LEFTBRACKET = 47, SDL_SCANCODE_RIGHTBRACKET = 48, SDL_SCANCODE_BACKSLASH = 49,
    SDL_SCANCODE_SEMICOLON = 51, SDL_SCANCODE_APOSTROPHE = 52, SDL_SCANCODE_COMMA = 54, SDL_SCANCODE_PERIOD = 55, SDL_SCANCODE_SLASH = 56,
    SDL_SCANCODE_CAPSLOCK = 57, SDL_SCANCODE_F1 = 58, SDL_SCANCODE_F2, SDL_SCANCODE_F3, SDL_SCANCODE_F4, SDL_SCANCODE_F5, SDL_SCANCODE_F6,
    SDL_SCANCODE_F7, SDL_SCANCODE_F8, SDL_SCANCODE_F9, SDL_SCANCODE_F10, SDL_SCANCODE_F11, SDL_SCANCODE_F12,
    SDL_SCANCODE_HOME = 74, SDL_SCANCODE_DELETE = 76, SDL_SCANCODE_RIGHT = 79, SDL_SCANCODE_LEFT = 80, SDL_SCANCODE_DOWN = 81, SDL_SCANCODE_UP = 82,
    SDL_SCANCODE_KP_ENTER = 88, SDL_SCANCODE_NONUSBACKSLASH = 100,
    SDL_SCANCODE_LCTRL = 224, SDL_SCANCODE_LSHIFT = 225, SDL_SCANCODE_LALT = 226, SDL_SCANCODE_RCTRL = 228, SDL_SCANCODE_RSHIFT = 229
} SDL_Scancode;
typedef enum { SDL_CONTROLLER_BUTTON_A, SDL_CONTROLLER_BUTTON_B, SDL_CONTROLLER_BUTTON_X, SDL_CONTROLLER_BUTTON_Y, SDL_CONTROLLER_BUTTON_BACK,
    SDL_CONTROLLER_BUTTON_GUIDE, SDL_CONTROLLER_BUTTON_START, SDL_CONTROLLER_BUTTON_LEFTSTICK, SDL_CONTROLLER_BUTTON_RIGHTSTICK,
    SDL_CONTROLLER_BUTTON_LEFTSHOULDER, SDL_CONTROLLER_BUTTON_RIGHTSHOULDER, SDL_CONTROLLER_BUTTON_DPAD_UP, SDL_CONTROLLER_BUTTON_DPAD_DOWN,
    SDL_CONTROLLER_BUTTON_DPAD_LEFT, SDL_CONTROLLER_BUTTON_DPAD_RIGHT } SDL_GameControllerButton;
typedef enum { SDL_CONTROLLER_AXIS_LEFTX, SDL_CONTROLLER_AXIS_LEFTY, SDL_CONTROLLER_AXIS_RIGHTX, SDL_CONTROLLER_AXIS_RIGHTY,
    SDL_CONTROLLER_AXIS_TRIGGERLEFT, SDL_CONTROLLER_AXIS_TRIGGERRIGHT } SDL_GameControllerAxis;
typedef struct { SDL_Scancode scancode; int sym; Uint16 mod; Uint32 unused; } SDL_Keysym;
typedef struct { Uint32 type, timestamp, windowID; Uint8 state, repeat, padding2, padding3; SDL_Keysym keysym; } SDL_KeyboardEvent;
typedef struct { Uint32 type, timestamp; SDL_JoystickID which; Uint8 button, state, padding1, padding2; } SDL_JoyButtonEvent;
typedef struct { Uint32 type, timestamp; SDL_JoystickID which; Uint8 axis, padding1, padding2, padding3; Sint16 value; Uint16 padding4; } SDL_JoyAxisEvent;
typedef struct { Uint32 type, timestamp; SDL_JoystickID which; Uint8 button, state, padding1, padding2; } SDL_ControllerButtonEvent;
typedef struct { Uint32 type, timestamp; SDL_JoystickID which; Uint8 axis, padding1, padding2, padding3; Sint16 value; Uint16 padding4; } SDL_ControllerAxisEvent;
typedef struct { Uint32 type, timestamp; Sint32 which; } SDL_ControllerDeviceEvent;
typedef union { Uint32 type; SDL_KeyboardEvent key; SDL_JoyButtonEvent jbutton; SDL_JoyAxisEvent jaxis; SDL_ControllerButtonEvent cbutton;
                SDL_ControllerAxisEvent caxis; SDL_ControllerDeviceEvent cdevice; Uint8 padding[56]; } SDL_Event;
int SDL_Init(Uint32); void SDL_Quit(void);
SDL_Window *SDL_CreateWindow(const char *, int, int, int, int, Uint32);
int SDL_SetWindowFullscreen(SDL_Window *, Uint32);
int SDL_SetHint(const char *, const char *);
SDL_Renderer *SDL_CreateRenderer(SDL_Window *, int, Uint32);
SDL_Texture *SDL_CreateTexture(SDL_Renderer *, Uint32, int, int, int);
int SDL_UpdateTexture(SDL_Texture *, const SDL_Rect *, const void *, int);
int SDL_GetRendererOutputSize(SDL_Renderer *, int *, int *);
int SDL_SetRenderDrawColor(SDL_Renderer *, Uint8, Uint8, Uint8, Uint8);
int SDL_RenderClear(SDL_Renderer *); int SDL_RenderCopy(SDL_Renderer *, SDL_Texture *, const SDL_Rect *, const SDL_Rect *);
void SDL_RenderPresent(SDL_Renderer *);
SDL_AudioDeviceID SDL_OpenAudioDevice(const char *, int, const SDL_AudioSpec *, SDL_AudioSpec *, int);
void SDL_PauseAudioDevice(SDL_AudioDeviceID, int); void SDL_CloseAudioDevice(SDL_AudioDeviceID);
int SDL_QueueAudio(SDL_AudioDeviceID, const void *, Uint32); Uint32 SDL_GetQueuedAudioSize(SDL_AudioDeviceID);
int SDL_PollEvent(SDL_Event *);
int SDL_NumJoysticks(void); SDL_Joystick *SDL_JoystickOpen(int); SDL_GameController *SDL_GameControllerOpen(int);
Uint64 SDL_GetPerformanceCounter(void); Uint64 SDL_GetPerformanceFrequency(void); void SDL_Delay(Uint32);
#define SDL_SCANCODE_INSERT 73
#define SDL_SCANCODE_GRAVE 53
#define SDL_SCANCODE_PAGEUP 75
