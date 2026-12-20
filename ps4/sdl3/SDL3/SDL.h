#pragma once
/* Minimal SDL3 shim header for Shadow Fight 2 (sf2recomp) on PS4 (OrbisOS). */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef uint8_t  Uint8;
typedef int8_t   Sint8;
typedef uint16_t Uint16;
typedef int16_t  Sint16;
typedef uint32_t Uint32;
typedef int32_t  Sint32;
typedef uint64_t Uint64;
typedef int64_t  Sint64;

typedef uint32_t SDL_InitFlags;
#define SDL_INIT_AUDIO   0x00000010u
#define SDL_INIT_VIDEO   0x00000020u
#define SDL_INIT_JOYSTICK 0x00000200u
#define SDL_INIT_GAMEPAD 0x00002000u

typedef uint64_t SDL_WindowFlags;
#define SDL_WINDOW_FULLSCREEN         0x0000000000000001ull
#define SDL_WINDOW_HIDDEN             0x0000000000000008ull
#define SDL_WINDOW_RESIZABLE          0x0000000000000020ull
#define SDL_WINDOW_INPUT_FOCUS        0x0000000000000200ull
#define SDL_WINDOW_HIGH_PIXEL_DENSITY 0x0000000000002000ull
#define SDL_WINDOW_VULKAN             0x0000000010000000ull

typedef uint32_t SDL_WindowID;
typedef uint32_t SDL_JoystickID;
typedef uint64_t SDL_TouchID;
typedef uint64_t SDL_FingerID;
typedef uint32_t SDL_PropertiesID;
typedef uint32_t SDL_AudioDeviceID;
typedef uint32_t SDL_MouseID;
typedef int      SDL_SpinLock;

typedef struct SDL_Window      SDL_Window;
typedef struct SDL_Gamepad     SDL_Gamepad;
typedef struct SDL_AudioStream SDL_AudioStream;
typedef struct SDL_Process     SDL_Process;
typedef struct SDL_IOStream    SDL_IOStream;

/* ---- Hints ---- */
#define SDL_HINT_ORIENTATIONS                   "SDL_ORIENTATIONS"
#define SDL_HINT_TOUCH_MOUSE_EVENTS             "SDL_TOUCH_MOUSE_EVENTS"
#define SDL_HINT_MOUSE_TOUCH_EVENTS             "SDL_MOUSE_TOUCH_EVENTS"
#define SDL_HINT_ANDROID_TRAP_BACK_BUTTON       "SDL_ANDROID_TRAP_BACK_BUTTON"
#define SDL_HINT_WINDOW_ACTIVATE_WHEN_SHOWN     "SDL_WINDOW_ACTIVATE_WHEN_SHOWN"
#define SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS "SDL_JOYSTICK_ALLOW_BACKGROUND_EVENTS"

/* ---- Core / error / memory ---- */
bool        SDL_Init(SDL_InitFlags flags);
bool        SDL_InitSubSystem(SDL_InitFlags flags);
void        SDL_QuitSubSystem(SDL_InitFlags flags);
void        SDL_Quit(void);
bool        SDL_SetAppMetadata(const char *appname, const char *appversion, const char *appidentifier);
bool        SDL_SetHint(const char *name, const char *value);
const char *SDL_GetError(void);
void        SDL_free(void *mem);
void        SDL_LockSpinlock(SDL_SpinLock *lock);
void        SDL_UnlockSpinlock(SDL_SpinLock *lock);
int         SDL_GetNumLogicalCPUCores(void);

/* ---- Timer ---- */
Uint64 SDL_GetTicks(void);
Uint64 SDL_GetTicksNS(void);
void   SDL_Delay(Uint32 ms);
void   SDL_DelayPrecise(Uint64 ns);

/* ---- Keyboard / Scancodes / Modifiers ---- */
typedef enum SDL_Scancode {
    SDL_SCANCODE_UNKNOWN = 0,
    SDL_SCANCODE_A = 4, SDL_SCANCODE_B = 5, SDL_SCANCODE_C = 6, SDL_SCANCODE_D = 7,
    SDL_SCANCODE_E = 8, SDL_SCANCODE_F = 9, SDL_SCANCODE_G = 10, SDL_SCANCODE_H = 11,
    SDL_SCANCODE_I = 12, SDL_SCANCODE_J = 13, SDL_SCANCODE_K = 14, SDL_SCANCODE_L = 15,
    SDL_SCANCODE_M = 16, SDL_SCANCODE_N = 17, SDL_SCANCODE_O = 18, SDL_SCANCODE_P = 19,
    SDL_SCANCODE_Q = 20, SDL_SCANCODE_R = 21, SDL_SCANCODE_S = 22, SDL_SCANCODE_T = 23,
    SDL_SCANCODE_U = 24, SDL_SCANCODE_V = 25, SDL_SCANCODE_W = 26, SDL_SCANCODE_X = 27,
    SDL_SCANCODE_Y = 28, SDL_SCANCODE_Z = 29,
    SDL_SCANCODE_1 = 30, SDL_SCANCODE_2 = 31, SDL_SCANCODE_3 = 32, SDL_SCANCODE_4 = 33,
    SDL_SCANCODE_5 = 34, SDL_SCANCODE_6 = 35, SDL_SCANCODE_7 = 36, SDL_SCANCODE_8 = 37,
    SDL_SCANCODE_9 = 38, SDL_SCANCODE_0 = 39,
    SDL_SCANCODE_RETURN = 40, SDL_SCANCODE_ESCAPE = 41, SDL_SCANCODE_BACKSPACE = 42,
    SDL_SCANCODE_TAB = 43, SDL_SCANCODE_SPACE = 44, SDL_SCANCODE_GRAVE = 53,
    SDL_SCANCODE_F1 = 58, SDL_SCANCODE_F2 = 59, SDL_SCANCODE_F3 = 60, SDL_SCANCODE_F4 = 61,
    SDL_SCANCODE_F5 = 62, SDL_SCANCODE_F6 = 63, SDL_SCANCODE_F7 = 64, SDL_SCANCODE_F8 = 65,
    SDL_SCANCODE_F9 = 66, SDL_SCANCODE_F10 = 67, SDL_SCANCODE_F11 = 68, SDL_SCANCODE_F12 = 69,
    SDL_SCANCODE_PAGEUP = 75, SDL_SCANCODE_PAGEDOWN = 78,
    SDL_SCANCODE_RIGHT = 79, SDL_SCANCODE_LEFT = 80, SDL_SCANCODE_DOWN = 81, SDL_SCANCODE_UP = 82,
    SDL_SCANCODE_KP_ENTER = 88, SDL_SCANCODE_KP_1 = 89, SDL_SCANCODE_KP_2 = 90, SDL_SCANCODE_KP_3 = 91,
    SDL_SCANCODE_KP_4 = 92, SDL_SCANCODE_KP_5 = 93, SDL_SCANCODE_KP_6 = 94, SDL_SCANCODE_KP_7 = 95,
    SDL_SCANCODE_KP_8 = 96, SDL_SCANCODE_KP_9 = 97, SDL_SCANCODE_KP_0 = 98,
    SDL_SCANCODE_LCTRL = 224, SDL_SCANCODE_LSHIFT = 225, SDL_SCANCODE_LALT = 226, SDL_SCANCODE_LGUI = 227,
    SDL_SCANCODE_RCTRL = 228, SDL_SCANCODE_RSHIFT = 229, SDL_SCANCODE_RALT = 230, SDL_SCANCODE_RGUI = 231,
    SDL_SCANCODE_AC_BACK = 270,
    SDL_SCANCODE_COUNT = 512
} SDL_Scancode;

typedef Uint32 SDL_Keycode;
typedef Uint16 SDL_Keymod;
#define SDL_KMOD_NONE   0x0000u
#define SDL_KMOD_LSHIFT 0x0001u
#define SDL_KMOD_RSHIFT 0x0002u
#define SDL_KMOD_SHIFT  (SDL_KMOD_LSHIFT | SDL_KMOD_RSHIFT)
#define SDL_KMOD_LCTRL  0x0040u
#define SDL_KMOD_RCTRL  0x0080u
#define SDL_KMOD_CTRL   (SDL_KMOD_LCTRL | SDL_KMOD_RCTRL)
#define SDL_KMOD_LGUI   0x0400u
#define SDL_KMOD_RGUI   0x0800u
#define SDL_KMOD_GUI    (SDL_KMOD_LGUI | SDL_KMOD_RGUI)

SDL_Scancode SDL_GetScancodeFromName(const char *name);
const char  *SDL_GetScancodeName(SDL_Scancode scancode);
SDL_Keycode  SDL_GetKeyFromScancode(SDL_Scancode scancode, SDL_Keymod modstate, bool key_event);
SDL_Scancode SDL_GetScancodeFromKey(SDL_Keycode key, SDL_Keymod *modstate);

/* ---- Mouse ---- */
#define SDL_BUTTON_LEFT   1
#define SDL_BUTTON_MIDDLE 2
#define SDL_BUTTON_RIGHT  3
#define SDL_BUTTON_MASK(X) (1u << ((X) - 1))
#define SDL_MOUSEWHEEL_NORMAL  0
#define SDL_MOUSEWHEEL_FLIPPED 1
Uint32 SDL_GetMouseState(float *x, float *y);
bool   SDL_ShowCursor(void);
bool   SDL_HideCursor(void);
bool   SDL_CursorVisible(void);

/* ---- Gamepad ---- */
typedef enum SDL_GamepadButton {
    SDL_GAMEPAD_BUTTON_INVALID = -1,
    SDL_GAMEPAD_BUTTON_SOUTH = 0,
    SDL_GAMEPAD_BUTTON_EAST = 1,
    SDL_GAMEPAD_BUTTON_WEST = 2,
    SDL_GAMEPAD_BUTTON_NORTH = 3,
    SDL_GAMEPAD_BUTTON_BACK = 4,
    SDL_GAMEPAD_BUTTON_GUIDE = 5,
    SDL_GAMEPAD_BUTTON_START = 6,
    SDL_GAMEPAD_BUTTON_LEFT_STICK = 7,
    SDL_GAMEPAD_BUTTON_RIGHT_STICK = 8,
    SDL_GAMEPAD_BUTTON_LEFT_SHOULDER = 9,
    SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER = 10,
    SDL_GAMEPAD_BUTTON_DPAD_UP = 11,
    SDL_GAMEPAD_BUTTON_DPAD_DOWN = 12,
    SDL_GAMEPAD_BUTTON_DPAD_LEFT = 13,
    SDL_GAMEPAD_BUTTON_DPAD_RIGHT = 14,
    SDL_GAMEPAD_BUTTON_MISC1 = 15,
    SDL_GAMEPAD_BUTTON_RIGHT_PADDLE1 = 16,
    SDL_GAMEPAD_BUTTON_LEFT_PADDLE1 = 17,
    SDL_GAMEPAD_BUTTON_RIGHT_PADDLE2 = 18,
    SDL_GAMEPAD_BUTTON_LEFT_PADDLE2 = 19,
    SDL_GAMEPAD_BUTTON_TOUCHPAD = 20,
    SDL_GAMEPAD_BUTTON_COUNT = 26
} SDL_GamepadButton;

typedef enum SDL_GamepadAxis {
    SDL_GAMEPAD_AXIS_INVALID = -1,
    SDL_GAMEPAD_AXIS_LEFTX = 0,
    SDL_GAMEPAD_AXIS_LEFTY = 1,
    SDL_GAMEPAD_AXIS_RIGHTX = 2,
    SDL_GAMEPAD_AXIS_RIGHTY = 3,
    SDL_GAMEPAD_AXIS_LEFT_TRIGGER = 4,
    SDL_GAMEPAD_AXIS_RIGHT_TRIGGER = 5,
    SDL_GAMEPAD_AXIS_COUNT = 6
} SDL_GamepadAxis;

typedef enum SDL_GamepadType {
    SDL_GAMEPAD_TYPE_UNKNOWN = 0,
    SDL_GAMEPAD_TYPE_STANDARD,
    SDL_GAMEPAD_TYPE_XBOX360,
    SDL_GAMEPAD_TYPE_XBOXONE,
    SDL_GAMEPAD_TYPE_PS3,
    SDL_GAMEPAD_TYPE_PS4,
    SDL_GAMEPAD_TYPE_PS5,
    SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO,
    SDL_GAMEPAD_TYPE_COUNT
} SDL_GamepadType;

typedef enum SDL_GamepadButtonLabel {
    SDL_GAMEPAD_BUTTON_LABEL_UNKNOWN = 0,
    SDL_GAMEPAD_BUTTON_LABEL_A,
    SDL_GAMEPAD_BUTTON_LABEL_B,
    SDL_GAMEPAD_BUTTON_LABEL_X,
    SDL_GAMEPAD_BUTTON_LABEL_Y,
    SDL_GAMEPAD_BUTTON_LABEL_CROSS,
    SDL_GAMEPAD_BUTTON_LABEL_CIRCLE,
    SDL_GAMEPAD_BUTTON_LABEL_SQUARE,
    SDL_GAMEPAD_BUTTON_LABEL_TRIANGLE
} SDL_GamepadButtonLabel;

int                    SDL_AddGamepadMappingsFromFile(const char *file);
SDL_JoystickID        *SDL_GetGamepads(int *count);
bool                   SDL_IsGamepad(SDL_JoystickID instance_id);
SDL_Gamepad           *SDL_OpenGamepad(SDL_JoystickID instance_id);
void                   SDL_CloseGamepad(SDL_Gamepad *gamepad);
const char            *SDL_GetGamepadName(SDL_Gamepad *gamepad);
SDL_GamepadType        SDL_GetGamepadType(SDL_Gamepad *gamepad);
SDL_GamepadType        SDL_GetGamepadTypeForID(SDL_JoystickID instance_id);
SDL_GamepadButtonLabel SDL_GetGamepadButtonLabelForType(SDL_GamepadType type, SDL_GamepadButton button);
bool                   SDL_GetGamepadButton(SDL_Gamepad *gamepad, SDL_GamepadButton button);
Sint16                 SDL_GetGamepadAxis(SDL_Gamepad *gamepad, SDL_GamepadAxis axis);
bool                   SDL_RumbleGamepad(SDL_Gamepad *gamepad, Uint16 low_freq, Uint16 high_freq, Uint32 duration_ms);

/* ---- Events ---- */
typedef enum SDL_EventType {
    SDL_EVENT_FIRST = 0,
    SDL_EVENT_QUIT = 0x100,
    SDL_EVENT_WINDOW_SHOWN = 0x202,
    SDL_EVENT_WINDOW_MINIMIZED = 0x208,
    SDL_EVENT_WINDOW_RESIZED = 0x206,
    SDL_EVENT_WINDOW_MOUSE_ENTER = 0x20C,
    SDL_EVENT_WINDOW_MOUSE_LEAVE = 0x20D,
    SDL_EVENT_WINDOW_FOCUS_GAINED = 0x20E,
    SDL_EVENT_WINDOW_FOCUS_LOST = 0x20F,
    SDL_EVENT_KEY_DOWN = 0x300,
    SDL_EVENT_KEY_UP = 0x301,
    SDL_EVENT_TEXT_EDITING = 0x302,
    SDL_EVENT_TEXT_INPUT = 0x303,
    SDL_EVENT_MOUSE_MOTION = 0x400,
    SDL_EVENT_MOUSE_BUTTON_DOWN = 0x401,
    SDL_EVENT_MOUSE_BUTTON_UP = 0x402,
    SDL_EVENT_MOUSE_WHEEL = 0x403,
    SDL_EVENT_JOYSTICK_AXIS_MOTION = 0x600,
    SDL_EVENT_JOYSTICK_BUTTON_DOWN = 0x603,
    SDL_EVENT_JOYSTICK_BUTTON_UP = 0x604,
    SDL_EVENT_JOYSTICK_ADDED = 0x605,
    SDL_EVENT_JOYSTICK_REMOVED = 0x606,
    SDL_EVENT_GAMEPAD_AXIS_MOTION = 0x650,
    SDL_EVENT_GAMEPAD_BUTTON_DOWN = 0x651,
    SDL_EVENT_GAMEPAD_BUTTON_UP = 0x652,
    SDL_EVENT_GAMEPAD_ADDED = 0x653,
    SDL_EVENT_GAMEPAD_REMOVED = 0x654,
    SDL_EVENT_FINGER_DOWN = 0x700,
    SDL_EVENT_FINGER_UP = 0x701,
    SDL_EVENT_FINGER_MOTION = 0x702,
    SDL_EVENT_FINGER_CANCELED = 0x703,
    SDL_EVENT_USER = 0x8000,
    SDL_EVENT_LAST = 0xFFFF
} SDL_EventType;

typedef struct SDL_KeyboardEvent {
    Uint32 type; Uint32 reserved; Uint64 timestamp;
    SDL_WindowID windowID; Uint32 which;
    SDL_Scancode scancode; SDL_Keycode key; SDL_Keymod mod;
    Uint16 raw; bool down; bool repeat;
} SDL_KeyboardEvent;

typedef struct SDL_TextInputEvent {
    Uint32 type; Uint32 reserved; Uint64 timestamp;
    SDL_WindowID windowID; const char *text;
} SDL_TextInputEvent;

typedef struct SDL_MouseMotionEvent {
    Uint32 type; Uint32 reserved; Uint64 timestamp;
    SDL_WindowID windowID; SDL_MouseID which;
    Uint32 state; float x, y, xrel, yrel;
} SDL_MouseMotionEvent;

typedef struct SDL_MouseButtonEvent {
    Uint32 type; Uint32 reserved; Uint64 timestamp;
    SDL_WindowID windowID; SDL_MouseID which;
    Uint8 button; bool down; Uint8 clicks; Uint8 padding;
    float x, y;
} SDL_MouseButtonEvent;

typedef struct SDL_MouseWheelEvent {
    Uint32 type; Uint32 reserved; Uint64 timestamp;
    SDL_WindowID windowID; SDL_MouseID which;
    float x, y; Uint32 direction; float mouse_x, mouse_y;
} SDL_MouseWheelEvent;

typedef struct SDL_GamepadAxisEvent {
    Uint32 type; Uint32 reserved; Uint64 timestamp;
    SDL_JoystickID which; Uint8 axis; Uint8 padding1, padding2, padding3;
    Sint16 value; Uint16 padding4;
} SDL_GamepadAxisEvent;

typedef struct SDL_GamepadButtonEvent {
    Uint32 type; Uint32 reserved; Uint64 timestamp;
    SDL_JoystickID which; Uint8 button; bool down; Uint8 padding1, padding2;
} SDL_GamepadButtonEvent;

typedef struct SDL_GamepadDeviceEvent {
    Uint32 type; Uint32 reserved; Uint64 timestamp;
    SDL_JoystickID which;
} SDL_GamepadDeviceEvent;

typedef struct SDL_TouchFingerEvent {
    Uint32 type; Uint32 reserved; Uint64 timestamp;
    SDL_TouchID touchID; SDL_FingerID fingerID;
    float x, y, dx, dy, pressure; SDL_WindowID windowID;
} SDL_TouchFingerEvent;

typedef struct SDL_WindowEvent {
    Uint32 type; Uint32 reserved; Uint64 timestamp;
    SDL_WindowID windowID; Sint32 data1, data2;
} SDL_WindowEvent;

typedef union SDL_Event {
    Uint32 type;
    SDL_WindowEvent        window;
    SDL_KeyboardEvent      key;
    SDL_TextInputEvent     text;
    SDL_MouseMotionEvent   motion;
    SDL_MouseButtonEvent   button;
    SDL_MouseWheelEvent    wheel;
    SDL_GamepadAxisEvent   gaxis;
    SDL_GamepadButtonEvent gbutton;
    SDL_GamepadDeviceEvent gdevice;
    SDL_GamepadAxisEvent   jaxis;
    SDL_GamepadButtonEvent jbutton;
    SDL_GamepadDeviceEvent jdevice;
    SDL_TouchFingerEvent   tfinger;
    Uint8 padding[128];
} SDL_Event;

bool        SDL_PushEvent(SDL_Event *event);
bool        SDL_PollEvent(SDL_Event *event);
bool        SDL_WaitEventTimeout(SDL_Event *event, Sint32 timeoutMS);
SDL_Window *SDL_GetWindowFromEvent(const SDL_Event *event);

/* ---- Window / Surface ---- */
typedef enum SDL_PixelFormat {
    SDL_PIXELFORMAT_UNKNOWN = 0,
    SDL_PIXELFORMAT_ABGR8888 = 0x16762004u,
    SDL_PIXELFORMAT_RGBA8888 = 0x16462004u
} SDL_PixelFormat;

typedef struct SDL_Surface {
    Uint32 flags;
    SDL_PixelFormat format;
    int w, h, pitch;
    void *pixels;
    int refcount;
    void *reserved;
} SDL_Surface;

SDL_Window    *SDL_CreateWindow(const char *title, int w, int h, SDL_WindowFlags flags);
SDL_Window    *SDL_GetKeyboardFocus(void);
SDL_Window   **SDL_GetWindows(int *count);
SDL_WindowFlags SDL_GetWindowFlags(SDL_Window *window);
bool           SDL_GetWindowSize(SDL_Window *window, int *w, int *h);
bool           SDL_GetWindowSizeInPixels(SDL_Window *window, int *w, int *h);
bool           SDL_SetWindowSize(SDL_Window *window, int w, int h);
bool           SDL_SetWindowFullscreen(SDL_Window *window, bool fullscreen);
bool           SDL_SetWindowIcon(SDL_Window *window, SDL_Surface *icon);
bool           SDL_SyncWindow(SDL_Window *window);
bool           SDL_DisableScreenSaver(void);
bool           SDL_StartTextInput(SDL_Window *window);
bool           SDL_StopTextInput(SDL_Window *window);
char          *SDL_GetClipboardText(void);

SDL_Surface *SDL_CreateSurfaceFrom(int width, int height, SDL_PixelFormat format, void *pixels, int pitch);
SDL_Surface *SDL_LoadPNG(const char *file);
bool         SDL_SavePNG(SDL_Surface *surface, const char *file);
void         SDL_DestroySurface(SDL_Surface *surface);

/* ---- Audio ---- */
typedef enum SDL_AudioFormat {
    SDL_AUDIO_UNKNOWN = 0,
    SDL_AUDIO_S16LE   = 0x8010u,
    SDL_AUDIO_S16     = SDL_AUDIO_S16LE,
    SDL_AUDIO_F32LE   = 0x8120u,
    SDL_AUDIO_F32     = SDL_AUDIO_F32LE
} SDL_AudioFormat;

#define SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK ((SDL_AudioDeviceID)0xFFFFFFFFu)

typedef struct SDL_AudioSpec {
    SDL_AudioFormat format;
    int channels;
    int freq;
} SDL_AudioSpec;

SDL_AudioStream  *SDL_OpenAudioDeviceStream(SDL_AudioDeviceID devid, const SDL_AudioSpec *spec,
                                            void (*callback)(void *, SDL_AudioStream *, int, int), void *userdata);
SDL_AudioDeviceID SDL_GetAudioStreamDevice(SDL_AudioStream *stream);
bool              SDL_GetAudioDeviceFormat(SDL_AudioDeviceID devid, SDL_AudioSpec *spec, int *sample_frames);
bool              SDL_SetAudioStreamGain(SDL_AudioStream *stream, float gain);
float             SDL_GetAudioStreamGain(SDL_AudioStream *stream);
bool              SDL_PutAudioStreamData(SDL_AudioStream *stream, const void *buf, int len);
int               SDL_GetAudioStreamQueued(SDL_AudioStream *stream);
bool              SDL_ClearAudioStream(SDL_AudioStream *stream);
bool              SDL_FlushAudioStream(SDL_AudioStream *stream);
bool              SDL_PauseAudioStreamDevice(SDL_AudioStream *stream);
bool              SDL_ResumeAudioStreamDevice(SDL_AudioStream *stream);
void              SDL_DestroyAudioStream(SDL_AudioStream *stream);

/* ---- Properties / IO / Process (movie.c uses SDL_CreateProcessWithProperties) ---- */
SDL_PropertiesID SDL_CreateProperties(void);
void             SDL_DestroyProperties(SDL_PropertiesID props);
bool             SDL_SetPointerProperty(SDL_PropertiesID props, const char *name, void *value);
bool             SDL_SetNumberProperty(SDL_PropertiesID props, const char *name, Sint64 value);
bool             SDL_SetBooleanProperty(SDL_PropertiesID props, const char *name, bool value);
void            *SDL_GetPointerProperty(SDL_PropertiesID props, const char *name, void *default_value);
Sint64           SDL_GetNumberProperty(SDL_PropertiesID props, const char *name, Sint64 default_value);

#define SDL_PROP_PROCESS_CREATE_ARGS_POINTER        "SDL.process.create.args"
#define SDL_PROP_PROCESS_CREATE_BACKGROUND_BOOLEAN  "SDL.process.create.background"
#define SDL_PROP_PROCESS_CREATE_STDIN_NUMBER        "SDL.process.create.stdin_option"
#define SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER       "SDL.process.create.stdout_option"
#define SDL_PROP_PROCESS_CREATE_STDERR_NUMBER       "SDL.process.create.stderr_option"
#define SDL_PROP_PROCESS_PID_NUMBER                 "SDL.process.pid"
#define SDL_PROP_PROCESS_STDERR_POINTER             "SDL.process.stderr"
#define SDL_PROCESS_STDIO_NULL 0
#define SDL_PROCESS_STDIO_APP  2

typedef enum SDL_IOStatus {
    SDL_IO_STATUS_READY = 0,
    SDL_IO_STATUS_ERROR = 1,
    SDL_IO_STATUS_EOF = 2,
    SDL_IO_STATUS_NOT_READY = 3,
    SDL_IO_STATUS_READONLY = 4,
    SDL_IO_STATUS_WRITEONLY = 5
} SDL_IOStatus;

SDL_Process     *SDL_CreateProcessWithProperties(SDL_PropertiesID props);
SDL_PropertiesID SDL_GetProcessProperties(SDL_Process *process);
SDL_IOStream    *SDL_GetProcessOutput(SDL_Process *process);
bool             SDL_KillProcess(SDL_Process *process, bool force);
bool             SDL_WaitProcess(SDL_Process *process, bool block, int *exitcode);
void             SDL_DestroyProcess(SDL_Process *process);
size_t           SDL_ReadIO(SDL_IOStream *context, void *ptr, size_t size);
SDL_IOStatus     SDL_GetIOStatus(SDL_IOStream *context);

/* ---- Filesystem / PathInfo ---- */
typedef enum SDL_PathType {
    SDL_PATHTYPE_NONE = 0, SDL_PATHTYPE_FILE = 1, SDL_PATHTYPE_DIRECTORY = 2, SDL_PATHTYPE_OTHER = 3
} SDL_PathType;
typedef struct SDL_PathInfo {
    SDL_PathType type; Uint64 size; Sint64 create_time, modify_time, access_time;
} SDL_PathInfo;
bool SDL_GetPathInfo(const char *path, SDL_PathInfo *info);

/* ---- MessageBox ---- */
#define SDL_MESSAGEBOX_ERROR 0x00000010u
bool SDL_ShowSimpleMessageBox(Uint32 flags, const char *title, const char *message, SDL_Window *window);

#ifdef __cplusplus
}
#endif
