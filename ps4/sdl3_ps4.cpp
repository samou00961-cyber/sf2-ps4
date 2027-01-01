/*
 * Minimal SDL3 backend for Shadow Fight 2 (sf2recomp) on PlayStation 4 (OrbisOS).
 * Backed by:
 *   - ps4-kit Vulkan WSI (VK_EXT_headless_surface on VideoOut 1920x1080)
 *   - sceUserService + scePad (up to 4 simultaneous DualShock 4 controllers + rumble)
 *   - sceAudioOut (48 kHz stereo S16/F32 audio thread with ring buffer & gain)
 *   - stb_image / stb_image_write (PNG load/save)
 */
#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <map>
#include <mutex>
#include <string>
#include <vector>

#include <fcntl.h>
#include <pthread.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include <orbis/AudioOut.h>
#include <orbis/Pad.h>
#include <orbis/UserService.h>
#include <orbis/libkernel.h>

#include "ps4_vk_wsi.h"

extern "C" uint64_t sf2_boot_flips(void) { return ps4kit::flip_count(); }

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#include "stb_image.h"

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"

/* ------------------------------------------------------------------------- */
/* Error / metadata / hints / timing                                         */
/* ------------------------------------------------------------------------- */

static thread_local char g_err[256] = "";
static std::atomic<uint64_t> g_start_ns{0};

static void set_err(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(g_err, sizeof g_err, fmt, ap);
    va_end(ap);
}

static uint64_t mono_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

extern "C" {

const char *SDL_GetError(void) { return g_err; }
void SDL_free(void *mem) { free(mem); }
bool SDL_SetAppMetadata(const char *, const char *, const char *) { return true; }
bool SDL_SetHint(const char *, const char *) { return true; }

void SDL_LockSpinlock(SDL_SpinLock *lock) {
    while (__atomic_exchange_n(lock, 1, __ATOMIC_ACQUIRE) != 0) {
        __asm__ volatile("pause");
    }
}

void SDL_UnlockSpinlock(SDL_SpinLock *lock) {
    __atomic_store_n(lock, 0, __ATOMIC_RELEASE);
}

int SDL_GetNumLogicalCPUCores(void) { return 6; }

Uint64 SDL_GetTicksNS(void) {
    uint64_t s = g_start_ns.load(std::memory_order_relaxed);
    if (!s) {
        s = mono_ns();
        g_start_ns.store(s, std::memory_order_relaxed);
    }
    return mono_ns() - s;
}

Uint64 SDL_GetTicks(void) { return SDL_GetTicksNS() / 1000000ull; }

void SDL_Delay(Uint32 ms) {
    struct timespec ts = {(time_t)(ms / 1000u), (long)((ms % 1000u) * 1000000ul)};
    nanosleep(&ts, nullptr);
}

void SDL_DelayPrecise(Uint64 ns) {
    uint64_t target = mono_ns() + ns;
    for (;;) {
        uint64_t now = mono_ns();
        if (now >= target) return;
        uint64_t rem = target - now;
        if (rem > 200000ull) {
            struct timespec ts = {(time_t)((rem - 100000ull) / 1000000000ull),
                                  (long)((rem - 100000ull) % 1000000000ull)};
            nanosleep(&ts, nullptr);
        } else {
            sceKernelUsleep(0);
        }
    }
}

} // extern "C"

/* ------------------------------------------------------------------------- */
/* Event queue                                                               */
/* ------------------------------------------------------------------------- */

static std::mutex g_ev_mu;
static std::deque<SDL_Event> g_events;

static void push_event_internal(const SDL_Event &ev) {
    std::lock_guard<std::mutex> lk(g_ev_mu);
    if (g_events.size() < 512) g_events.push_back(ev);
}

/* ------------------------------------------------------------------------- */
/* Window & Vulkan WSI                                                       */
/* ------------------------------------------------------------------------- */

struct SDL_Window {
    int w = (int)ps4kit::kScreenWidth;
    int h = (int)ps4kit::kScreenHeight;
    SDL_WindowFlags flags = SDL_WINDOW_VULKAN | SDL_WINDOW_FULLSCREEN | SDL_WINDOW_INPUT_FOCUS;
};

static SDL_Window *g_window = nullptr;

extern "C" {

SDL_Window *SDL_CreateWindow(const char *, int w, int h, SDL_WindowFlags flags) {
    if (!g_window) {
        g_window = new SDL_Window();
        g_window->w = (int)ps4kit::kScreenWidth;
        g_window->h = (int)ps4kit::kScreenHeight;
        g_window->flags = flags | SDL_WINDOW_INPUT_FOCUS | SDL_WINDOW_FULLSCREEN;
        ps4kit::video_out_open();
    }
    return g_window;
}

SDL_Window *SDL_GetKeyboardFocus(void) { return g_window; }

SDL_Window **SDL_GetWindows(int *count) {
    SDL_Window **arr = (SDL_Window **)malloc(sizeof(SDL_Window *) * 2);
    if (!arr) { if (count) *count = 0; return nullptr; }
    int n = g_window ? 1 : 0;
    if (n) arr[0] = g_window;
    arr[n] = nullptr;
    if (count) *count = n;
    return arr;
}

SDL_WindowFlags SDL_GetWindowFlags(SDL_Window *w) {
    return w ? (w->flags | SDL_WINDOW_INPUT_FOCUS) : 0;
}

bool SDL_GetWindowSize(SDL_Window *win, int *w, int *h) {
    if (w) *w = win ? win->w : (int)ps4kit::kScreenWidth;
    if (h) *h = win ? win->h : (int)ps4kit::kScreenHeight;
    return win != nullptr;
}

bool SDL_GetWindowSizeInPixels(SDL_Window *win, int *w, int *h) {
    return SDL_GetWindowSize(win, w, h);
}

bool SDL_SetWindowSize(SDL_Window *, int, int) { return true; }
bool SDL_SetWindowFullscreen(SDL_Window *, bool) { return true; }
bool SDL_SetWindowIcon(SDL_Window *, SDL_Surface *) { return true; }
bool SDL_SyncWindow(SDL_Window *) { return true; }
bool SDL_DisableScreenSaver(void) { return true; }
bool SDL_StartTextInput(SDL_Window *) { return true; }
bool SDL_StopTextInput(SDL_Window *) { return true; }
char *SDL_GetClipboardText(void) { return strdup(""); }

Uint32 SDL_GetMouseState(float *x, float *y) {
    if (x) *x = 0.0f;
    if (y) *y = 0.0f;
    return 0;
}
bool SDL_ShowCursor(void) { return true; }
bool SDL_HideCursor(void) { return true; }
bool SDL_CursorVisible(void) { return false; }

SDL_Window *SDL_GetWindowFromEvent(const SDL_Event *) { return g_window; }

const char *const *SDL_Vulkan_GetInstanceExtensions(Uint32 *count) {
    static const char *const kExts[] = {
        VK_KHR_SURFACE_EXTENSION_NAME,
        VK_EXT_HEADLESS_SURFACE_EXTENSION_NAME,
    };
    if (count) *count = 2;
    return kExts;
}

bool SDL_Vulkan_CreateSurface(SDL_Window *, VkInstance instance,
                              const VkAllocationCallbacks *allocator,
                              VkSurfaceKHR *surface) {
    if (!surface || !instance) {
        set_err("invalid Vulkan instance or surface pointer");
        return false;
    }
    auto gipa = reinterpret_cast<PFN_vkGetInstanceProcAddr>(ps4kit::vk_get_instance_proc_addr());
    auto fn = reinterpret_cast<PFN_vkCreateHeadlessSurfaceEXT>(
        gipa ? gipa(instance, "vkCreateHeadlessSurfaceEXT") : nullptr);
    if (!fn) {
        set_err("vkCreateHeadlessSurfaceEXT not available from ps4-kit");
        return false;
    }
    VkHeadlessSurfaceCreateInfoEXT ci = {};
    ci.sType = VK_STRUCTURE_TYPE_HEADLESS_SURFACE_CREATE_INFO_EXT;
    VkResult r = fn(instance, &ci, allocator, surface);
    if (r != VK_SUCCESS) {
        set_err("vkCreateHeadlessSurfaceEXT failed: %d", (int)r);
        return false;
    }
    return true;
}

} // extern "C"

/* ------------------------------------------------------------------------- */
/* Multi-DualShock 4 gamepad layer (up to 4 simultaneous local players)      */
/* ------------------------------------------------------------------------- */

struct PadSlot {
    int32_t user_id = ORBIS_USER_SERVICE_USER_ID_INVALID;
    int32_t handle = -1;
    SDL_JoystickID id = 0; // 1..4
    bool connected = false;
    bool open = false;
    bool buttons[SDL_GAMEPAD_BUTTON_COUNT] = {};
    Sint16 axes[SDL_GAMEPAD_AXIS_COUNT] = {};
    uint64_t vibe_end_ns = 0;
    char name[32] = "DualShock 4";
};

struct SDL_Gamepad {
    int slot = -1;
};

static constexpr int kMaxPads = ORBIS_USER_SERVICE_MAX_LOGIN_USERS; // 4
static std::mutex g_pad_mu;
static PadSlot g_pads[kMaxPads];
static bool g_pad_subsys_init = false;
static std::atomic<uint64_t> g_last_pad_scan_ns{0};
static uint64_t g_last_user_scan_ns = 0;
static int32_t g_cached_uids[kMaxPads] = {
    ORBIS_USER_SERVICE_USER_ID_INVALID, ORBIS_USER_SERVICE_USER_ID_INVALID,
    ORBIS_USER_SERVICE_USER_ID_INVALID, ORBIS_USER_SERVICE_USER_ID_INVALID
};

static Sint16 stick_to_s16(uint8_t v) {
    int d = ((int)v - 128) * 257;
    if (d < -32767) d = -32767;
    if (d > 32767) d = 32767;
    if (abs(d) < 1800) d = 0;
    return (Sint16)d;
}

static Sint16 trigger_to_s16(uint8_t v) {
    return (Sint16)((int)v * 32767 / 255);
}

static void init_pad_subsystem_locked(void) {
    if (g_pad_subsys_init) return;
    g_pad_subsys_init = true;
    for (int i = 0; i < kMaxPads; i++) {
        g_pads[i].id = (SDL_JoystickID)(i + 1);
        snprintf(g_pads[i].name, sizeof g_pads[i].name, "DualShock 4 (P%d)", i + 1);
    }
    OrbisUserServiceInitializeParams up = { .priority = ORBIS_KERNEL_PRIO_FIFO_NORMAL };
    sceUserServiceInitialize(&up);
    scePadInit();
}

static void scan_pads_locked(bool emit_events) {
    init_pad_subsystem_locked();
    uint64_t now = mono_ns();
    /* Refresh logged-in user list at most once per second (was 250 Hz syscall storm!) */
    if (!g_last_user_scan_ns || (now - g_last_user_scan_ns) >= 1000000000ull) {
        g_last_user_scan_ns = now;
        OrbisUserServiceLoginUserIdList list;
        memset(&list, 0xFF, sizeof list);
        if (sceUserServiceGetLoginUserIdList(&list) != 0) {
            int32_t init_user = ORBIS_USER_SERVICE_USER_ID_INVALID;
            if (sceUserServiceGetInitialUser(&init_user) == 0 && init_user != ORBIS_USER_SERVICE_USER_ID_INVALID) {
                list.userId[0] = init_user;
            }
        }
        for (int i = 0; i < kMaxPads; i++) g_cached_uids[i] = list.userId[i];
    }

    for (int i = 0; i < kMaxPads; i++) {
        int32_t uid = g_cached_uids[i];
        PadSlot &s = g_pads[i];
        if (uid != ORBIS_USER_SERVICE_USER_ID_INVALID && uid != s.user_id) {
            if (s.handle >= 0) {
                scePadClose(s.handle);
                s.handle = -1;
            }
            s.user_id = uid;
            s.handle = scePadOpen(uid, ORBIS_PAD_PORT_TYPE_STANDARD, 0, nullptr);
        } else if (uid == ORBIS_USER_SERVICE_USER_ID_INVALID && s.handle >= 0) {
            scePadClose(s.handle);
            s.handle = -1;
            s.user_id = ORBIS_USER_SERVICE_USER_ID_INVALID;
        }

        bool now_conn = false;
        OrbisPadData data;
        memset(&data, 0, sizeof data);
        if (s.handle >= 0 && scePadReadState(s.handle, &data) == 0) {
            now_conn = data.connected != 0;
        }

        if (now_conn && !s.connected) {
            s.connected = true;
            fprintf(stderr, "[ps4-pad] DualShock 4 connected: slot=%d uid=0x%x handle=%d\n",
                    i, (unsigned)s.user_id, s.handle);
            if (emit_events) {
                SDL_Event ev = {};
                ev.gdevice.type = SDL_EVENT_GAMEPAD_ADDED;
                ev.gdevice.timestamp = SDL_GetTicksNS();
                ev.gdevice.which = s.id;
                push_event_internal(ev);
            }
        } else if (!now_conn && s.connected) {
            s.connected = false;
            memset(s.buttons, 0, sizeof s.buttons);
            memset(s.axes, 0, sizeof s.axes);
            if (emit_events) {
                SDL_Event ev = {};
                ev.gdevice.type = SDL_EVENT_GAMEPAD_REMOVED;
                ev.gdevice.timestamp = SDL_GetTicksNS();
                ev.gdevice.which = s.id;
                push_event_internal(ev);
            }
        }

        if (!now_conn) continue;

        /* Update rumble expiry */
        if (s.vibe_end_ns && now >= s.vibe_end_ns) {
            OrbisPadVibeParam vp = {0, 0};
            scePadSetVibration(s.handle, &vp);
            s.vibe_end_ns = 0;
        }

        uint32_t b = data.buttons;
        bool nb[SDL_GAMEPAD_BUTTON_COUNT] = {};
        nb[SDL_GAMEPAD_BUTTON_SOUTH]          = (b & ORBIS_PAD_BUTTON_CROSS) != 0;
        nb[SDL_GAMEPAD_BUTTON_EAST]           = (b & ORBIS_PAD_BUTTON_CIRCLE) != 0;
        nb[SDL_GAMEPAD_BUTTON_WEST]           = (b & ORBIS_PAD_BUTTON_SQUARE) != 0;
        nb[SDL_GAMEPAD_BUTTON_NORTH]          = (b & ORBIS_PAD_BUTTON_TRIANGLE) != 0;
        /* Map Touchpad click cleanly to BACK (Switch Minus) only — no duplicate TOUCHPAD event. */
        nb[SDL_GAMEPAD_BUTTON_BACK]           = (b & ORBIS_PAD_BUTTON_TOUCH_PAD) != 0;
        nb[SDL_GAMEPAD_BUTTON_START]          = (b & ORBIS_PAD_BUTTON_OPTIONS) != 0;
        nb[SDL_GAMEPAD_BUTTON_LEFT_STICK]     = (b & ORBIS_PAD_BUTTON_L3) != 0;
        nb[SDL_GAMEPAD_BUTTON_RIGHT_STICK]    = (b & ORBIS_PAD_BUTTON_R3) != 0;
        nb[SDL_GAMEPAD_BUTTON_LEFT_SHOULDER]  = (b & ORBIS_PAD_BUTTON_L1) != 0;
        nb[SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER] = (b & ORBIS_PAD_BUTTON_R1) != 0;
        nb[SDL_GAMEPAD_BUTTON_DPAD_UP]        = (b & ORBIS_PAD_BUTTON_UP) != 0;
        nb[SDL_GAMEPAD_BUTTON_DPAD_DOWN]      = (b & ORBIS_PAD_BUTTON_DOWN) != 0;
        nb[SDL_GAMEPAD_BUTTON_DPAD_LEFT]      = (b & ORBIS_PAD_BUTTON_LEFT) != 0;
        nb[SDL_GAMEPAD_BUTTON_DPAD_RIGHT]     = (b & ORBIS_PAD_BUTTON_RIGHT) != 0;

        for (int k = 0; k < SDL_GAMEPAD_BUTTON_COUNT; k++) {
            if (nb[k] != s.buttons[k]) {
                s.buttons[k] = nb[k];
                if (emit_events) {
                    SDL_Event ev = {};
                    ev.gbutton.type = nb[k] ? SDL_EVENT_GAMEPAD_BUTTON_DOWN : SDL_EVENT_GAMEPAD_BUTTON_UP;
                    ev.gbutton.timestamp = SDL_GetTicksNS();
                    ev.gbutton.which = s.id;
                    ev.gbutton.button = (Uint8)k;
                    ev.gbutton.down = nb[k];
                    push_event_internal(ev);
                }
            }
        }

        Sint16 na[SDL_GAMEPAD_AXIS_COUNT] = {};
        na[SDL_GAMEPAD_AXIS_LEFTX]         = stick_to_s16(data.leftStick.x);
        na[SDL_GAMEPAD_AXIS_LEFTY]         = stick_to_s16(data.leftStick.y);
        na[SDL_GAMEPAD_AXIS_RIGHTX]        = stick_to_s16(data.rightStick.x);
        na[SDL_GAMEPAD_AXIS_RIGHTY]        = stick_to_s16(data.rightStick.y);
        na[SDL_GAMEPAD_AXIS_LEFT_TRIGGER]  = trigger_to_s16(data.analogButtons.l2);
        na[SDL_GAMEPAD_AXIS_RIGHT_TRIGGER] = trigger_to_s16(data.analogButtons.r2);

        for (int a = 0; a < SDL_GAMEPAD_AXIS_COUNT; a++) {
            if (abs((int)na[a] - (int)s.axes[a]) > 256 || (na[a] == 0 && s.axes[a] != 0)) {
                s.axes[a] = na[a];
                if (emit_events) {
                    SDL_Event ev = {};
                    ev.gaxis.type = SDL_EVENT_GAMEPAD_AXIS_MOTION;
                    ev.gaxis.timestamp = SDL_GetTicksNS();
                    ev.gaxis.which = s.id;
                    ev.gaxis.axis = (Uint8)a;
                    ev.gaxis.value = na[a];
                    push_event_internal(ev);
                }
            }
        }
    }
}

extern "C" {

int SDL_AddGamepadMappingsFromFile(const char *) { return 0; }

SDL_JoystickID *SDL_GetGamepads(int *count) {
    std::lock_guard<std::mutex> lk(g_pad_mu);
    scan_pads_locked(false);
    SDL_JoystickID *ids = (SDL_JoystickID *)malloc(sizeof(SDL_JoystickID) * (kMaxPads + 1));
    int n = 0;
    if (ids) {
        for (int i = 0; i < kMaxPads; i++) {
            if (g_pads[i].connected) ids[n++] = g_pads[i].id;
        }
        ids[n] = 0;
    }
    if (count) *count = n;
    return ids;
}

bool SDL_IsGamepad(SDL_JoystickID id) { return id >= 1 && id <= (SDL_JoystickID)kMaxPads; }

SDL_Gamepad *SDL_OpenGamepad(SDL_JoystickID id) {
    if (!SDL_IsGamepad(id)) return nullptr;
    std::lock_guard<std::mutex> lk(g_pad_mu);
    int slot = (int)id - 1;
    g_pads[slot].open = true;
    auto *gp = new SDL_Gamepad{slot};
    return gp;
}

void SDL_CloseGamepad(SDL_Gamepad *gp) {
    if (!gp) return;
    std::lock_guard<std::mutex> lk(g_pad_mu);
    if (gp->slot >= 0 && gp->slot < kMaxPads) g_pads[gp->slot].open = false;
    delete gp;
}

const char *SDL_GetGamepadName(SDL_Gamepad *gp) {
    if (!gp || gp->slot < 0 || gp->slot >= kMaxPads) return "DualShock 4";
    return g_pads[gp->slot].name;
}

SDL_GamepadType SDL_GetGamepadType(SDL_Gamepad *) { return SDL_GAMEPAD_TYPE_PS4; }
SDL_GamepadType SDL_GetGamepadTypeForID(SDL_JoystickID) { return SDL_GAMEPAD_TYPE_PS4; }

SDL_GamepadButtonLabel SDL_GetGamepadButtonLabelForType(SDL_GamepadType, SDL_GamepadButton button) {
    switch (button) {
    case SDL_GAMEPAD_BUTTON_SOUTH: return SDL_GAMEPAD_BUTTON_LABEL_CROSS;
    case SDL_GAMEPAD_BUTTON_EAST:  return SDL_GAMEPAD_BUTTON_LABEL_CIRCLE;
    case SDL_GAMEPAD_BUTTON_WEST:  return SDL_GAMEPAD_BUTTON_LABEL_SQUARE;
    case SDL_GAMEPAD_BUTTON_NORTH: return SDL_GAMEPAD_BUTTON_LABEL_TRIANGLE;
    default: return SDL_GAMEPAD_BUTTON_LABEL_UNKNOWN;
    }
}

bool SDL_GetGamepadButton(SDL_Gamepad *gp, SDL_GamepadButton button) {
    if (!gp || gp->slot < 0 || gp->slot >= kMaxPads) return false;
    if (button < 0 || button >= SDL_GAMEPAD_BUTTON_COUNT) return false;
    std::lock_guard<std::mutex> lk(g_pad_mu);
    return g_pads[gp->slot].buttons[button];
}

Sint16 SDL_GetGamepadAxis(SDL_Gamepad *gp, SDL_GamepadAxis axis) {
    if (!gp || gp->slot < 0 || gp->slot >= kMaxPads) return 0;
    if (axis < 0 || axis >= SDL_GAMEPAD_AXIS_COUNT) return 0;
    std::lock_guard<std::mutex> lk(g_pad_mu);
    return g_pads[gp->slot].axes[axis];
}

bool SDL_RumbleGamepad(SDL_Gamepad *gp, Uint16 low_freq, Uint16 high_freq, Uint32 duration_ms) {
    if (!gp || gp->slot < 0 || gp->slot >= kMaxPads) return false;
    std::lock_guard<std::mutex> lk(g_pad_mu);
    PadSlot &s = g_pads[gp->slot];
    if (s.handle < 0 || !s.connected) return false;
    OrbisPadVibeParam vp = { (uint8_t)(low_freq >> 8), (uint8_t)(high_freq >> 8) };
    scePadSetVibration(s.handle, &vp);
    s.vibe_end_ns = (low_freq || high_freq) ? (mono_ns() + (uint64_t)duration_ms * 1000000ull) : 0;
    return true;
}

bool SDL_PushEvent(SDL_Event *ev) {
    if (!ev) return false;
    push_event_internal(*ev);
    return true;
}

static void poll_pads_throttled(void) {
    uint64_t now = mono_ns();
    uint64_t last = g_last_pad_scan_ns.load(std::memory_order_relaxed);
    if (now - last >= 8000000ull &&
        g_last_pad_scan_ns.compare_exchange_strong(last, now, std::memory_order_relaxed)) { /* 125 Hz */
        std::lock_guard<std::mutex> lk(g_pad_mu);
        scan_pads_locked(true);
    }
}

bool SDL_PollEvent(SDL_Event *ev) {
    poll_pads_throttled();
    std::lock_guard<std::mutex> lk(g_ev_mu);
    if (g_events.empty()) return false;
    if (ev) *ev = g_events.front();
    g_events.pop_front();
    return true;
}

bool SDL_WaitEventTimeout(SDL_Event *ev, Sint32 timeoutMS) {
    uint64_t deadline = mono_ns() + (uint64_t)(timeoutMS > 0 ? timeoutMS : 0) * 1000000ull;
    for (;;) {
        if (SDL_PollEvent(ev)) return true;
        uint64_t now = mono_ns();
        if (timeoutMS <= 0 || now >= deadline) return false;
        uint64_t slice = std::min<uint64_t>(deadline - now, 8000000ull);
        struct timespec ts = {(time_t)(slice / 1000000000ull), (long)(slice % 1000000000ull)};
        nanosleep(&ts, nullptr);
    }
}

} // extern "C"

/* ------------------------------------------------------------------------- */
/* Scancode / Key helpers (no physical keyboard assumed; full tables intact) */
/* ------------------------------------------------------------------------- */

struct KeyName { const char *name; SDL_Scancode sc; };
static const KeyName kKeyNames[] = {
    {"W", SDL_SCANCODE_W}, {"A", SDL_SCANCODE_A}, {"S", SDL_SCANCODE_S}, {"D", SDL_SCANCODE_D},
    {"I", SDL_SCANCODE_I}, {"J", SDL_SCANCODE_J}, {"K", SDL_SCANCODE_K}, {"L", SDL_SCANCODE_L},
    {"Q", SDL_SCANCODE_Q}, {"E", SDL_SCANCODE_E}, {"F", SDL_SCANCODE_F}, {"V", SDL_SCANCODE_V},
    {"1", SDL_SCANCODE_1}, {"3", SDL_SCANCODE_3},
    {"Space", SDL_SCANCODE_SPACE}, {"Return", SDL_SCANCODE_RETURN}, {"Escape", SDL_SCANCODE_ESCAPE},
    {"Tab", SDL_SCANCODE_TAB}, {"Backspace", SDL_SCANCODE_BACKSPACE},
    {"Up", SDL_SCANCODE_UP}, {"Down", SDL_SCANCODE_DOWN},
    {"Left", SDL_SCANCODE_LEFT}, {"Right", SDL_SCANCODE_RIGHT},
    {"PageUp", SDL_SCANCODE_PAGEUP}, {"PageDown", SDL_SCANCODE_PAGEDOWN},
    {"F1", SDL_SCANCODE_F1}, {"F2", SDL_SCANCODE_F2}, {"F9", SDL_SCANCODE_F9}, {"F11", SDL_SCANCODE_F11},
    {"Keypad 0", SDL_SCANCODE_KP_0}, {"Keypad 4", SDL_SCANCODE_KP_4},
    {"Keypad 5", SDL_SCANCODE_KP_5}, {"Keypad 6", SDL_SCANCODE_KP_6},
    {"Keypad 8", SDL_SCANCODE_KP_8}, {"Keypad Enter", SDL_SCANCODE_KP_ENTER},
    {"`", SDL_SCANCODE_GRAVE},
};

extern "C" {

SDL_Scancode SDL_GetScancodeFromName(const char *name) {
    if (!name || !*name) return SDL_SCANCODE_UNKNOWN;
    for (const auto &k : kKeyNames) {
        if (strcasecmp(k.name, name) == 0) return k.sc;
    }
    if (strlen(name) == 1) {
        char c = name[0];
        if (c >= 'a' && c <= 'z') return (SDL_Scancode)(SDL_SCANCODE_A + (c - 'a'));
        if (c >= 'A' && c <= 'Z') return (SDL_Scancode)(SDL_SCANCODE_A + (c - 'A'));
        if (c >= '1' && c <= '9') return (SDL_Scancode)(SDL_SCANCODE_1 + (c - '1'));
        if (c == '0') return SDL_SCANCODE_0;
    }
    return SDL_SCANCODE_UNKNOWN;
}

const char *SDL_GetScancodeName(SDL_Scancode sc) {
    for (const auto &k : kKeyNames) {
        if (k.sc == sc) return k.name;
    }
    return "";
}

SDL_Keycode SDL_GetKeyFromScancode(SDL_Scancode sc, SDL_Keymod, bool) {
    if (sc >= SDL_SCANCODE_A && sc <= SDL_SCANCODE_Z) return (SDL_Keycode)('a' + (sc - SDL_SCANCODE_A));
    if (sc >= SDL_SCANCODE_1 && sc <= SDL_SCANCODE_9) return (SDL_Keycode)('1' + (sc - SDL_SCANCODE_1));
    if (sc == SDL_SCANCODE_0) return '0';
    return (SDL_Keycode)sc;
}

SDL_Scancode SDL_GetScancodeFromKey(SDL_Keycode key, SDL_Keymod *mod) {
    if (mod) *mod = SDL_KMOD_NONE;
    if (key >= 'a' && key <= 'z') return (SDL_Scancode)(SDL_SCANCODE_A + (key - 'a'));
    if (key >= 'A' && key <= 'Z') return (SDL_Scancode)(SDL_SCANCODE_A + (key - 'A'));
    if (key >= '1' && key <= '9') return (SDL_Scancode)(SDL_SCANCODE_1 + (key - '1'));
    if (key == '0') return SDL_SCANCODE_0;
    return SDL_SCANCODE_UNKNOWN;
}

} // extern "C"

/* ------------------------------------------------------------------------- */
/* Surface / PNG via stb_image & stb_image_write                             */
/* ------------------------------------------------------------------------- */

extern "C" {

SDL_Surface *SDL_CreateSurfaceFrom(int width, int height, SDL_PixelFormat format, void *pixels, int pitch) {
    auto *s = new SDL_Surface{};
    s->format = format;
    s->w = width;
    s->h = height;
    s->pitch = pitch;
    s->pixels = pixels;
    s->refcount = 1;
    s->reserved = nullptr; /* not owned */
    return s;
}

SDL_Surface *SDL_LoadPNG(const char *file) {
    if (!file) return nullptr;
    int w = 0, h = 0, comp = 0;
    unsigned char *px = stbi_load(file, &w, &h, &comp, 4);
    if (!px) {
        set_err("stbi_load failed for %s", file);
        return nullptr;
    }
    auto *s = new SDL_Surface{};
    s->format = SDL_PIXELFORMAT_ABGR8888;
    s->w = w;
    s->h = h;
    s->pitch = w * 4;
    s->pixels = px;
    s->refcount = 1;
    s->reserved = px; /* owned */
    return s;
}

bool SDL_SavePNG(SDL_Surface *surface, const char *file) {
    if (!surface || !surface->pixels || !file) return false;
    return stbi_write_png(file, surface->w, surface->h, 4, surface->pixels, surface->pitch) != 0;
}

void SDL_DestroySurface(SDL_Surface *surface) {
    if (!surface) return;
    if (surface->reserved) stbi_image_free(surface->reserved);
    delete surface;
}

} // extern "C"

/* ------------------------------------------------------------------------- */
/* Audio (sceAudioOut 48 kHz stereo S16, lock-free power-of-2 SPSC ring)     */
/* ------------------------------------------------------------------------- */

static constexpr int kAudioRate = 48000;
static constexpr int kAudioGrain = 256;
/* 32768 int16 samples = 16384 stereo frames (~341 ms), power-of-2 for zero-div wrap. */
static constexpr uint32_t kAudioRingCap = 32768u;
static constexpr uint32_t kAudioRingMask = kAudioRingCap - 1u;

struct SDL_AudioStream {
    SDL_AudioSpec src_spec = {SDL_AUDIO_S16, 2, kAudioRate};
    alignas(64) std::atomic<uint32_t> wr{0};
    alignas(64) std::atomic<uint32_t> rd{0};
    alignas(64) int16_t ring[kAudioRingCap];
    std::atomic<float> gain{1.0f};
    std::atomic<bool> paused{true};
    std::atomic<bool> clear_req{false};
    std::atomic<bool> quit{false};
    pthread_t th = {};
    bool th_started = false;
    int32_t port = -1;
};

static inline uint32_t ring_avail(const SDL_AudioStream *st) {
    uint32_t w = st->wr.load(std::memory_order_acquire);
    uint32_t r = st->rd.load(std::memory_order_relaxed);
    return w - r;
}

static inline void ring_push_bulk(SDL_AudioStream *st, const int16_t *src, uint32_t count) {
    uint32_t w = st->wr.load(std::memory_order_relaxed);
    uint32_t r = st->rd.load(std::memory_order_acquire);
    uint32_t free_sp = kAudioRingCap - (w - r);
    if (count > free_sp) count = free_sp & ~1u;
    if (!count) return;
    uint32_t pos = w & kAudioRingMask;
    uint32_t first = std::min<uint32_t>(count, kAudioRingCap - pos);
    memcpy(&st->ring[pos], src, first * sizeof(int16_t));
    if (count > first) {
        memcpy(&st->ring[0], src + first, (count - first) * sizeof(int16_t));
    }
    st->wr.store(w + count, std::memory_order_release);
}

static std::mutex g_audio_port_mu;
static int32_t g_shared_audio_port = -1;

static int32_t ensure_audio_port(void) {
    std::lock_guard<std::mutex> lk(g_audio_port_mu);
    if (g_shared_audio_port >= 0) return g_shared_audio_port;
    sceAudioOutInit();
    int32_t p = sceAudioOutOpen(ORBIS_USER_SERVICE_USER_ID_SYSTEM,
                                ORBIS_AUDIO_OUT_PORT_TYPE_MAIN,
                                0, kAudioGrain, kAudioRate,
                                ORBIS_AUDIO_OUT_PARAM_FORMAT_S16_STEREO);
    if (p >= 0) {
        int32_t vols[8];
        for (int i = 0; i < 8; i++) vols[i] = 32768;
        sceAudioOutSetVolume(p, 0x3, vols);
        g_shared_audio_port = p;
    } else {
        fprintf(stderr, "[sdl3-ps4] sceAudioOutOpen failed: 0x%x\n", p);
    }
    return g_shared_audio_port;
}

static void *audio_worker(void *arg) {
    auto *st = (SDL_AudioStream *)arg;
    scePthreadSetprio(scePthreadSelf(), 350);
    int16_t buf[kAudioGrain * 2];
    while (!st->quit.load(std::memory_order_acquire)) {
        uint32_t want = (uint32_t)(kAudioGrain * 2);
        uint32_t got = 0;
        if (st->clear_req.exchange(false, std::memory_order_acq_rel)) {
            uint32_t w = st->wr.load(std::memory_order_acquire);
            st->rd.store(w, std::memory_order_release);
        }
        if (!st->paused.load(std::memory_order_acquire)) {
            uint32_t r = st->rd.load(std::memory_order_relaxed);
            uint32_t w = st->wr.load(std::memory_order_acquire);
            uint32_t avail = w - r;
            got = std::min<uint32_t>(avail, want) & ~1u;
            if (got) {
                uint32_t pos = r & kAudioRingMask;
                uint32_t first = std::min<uint32_t>(got, kAudioRingCap - pos);
                memcpy(buf, &st->ring[pos], first * sizeof(int16_t));
                if (got > first) {
                    memcpy(buf + first, &st->ring[0], (got - first) * sizeof(int16_t));
                }
                st->rd.store(r + got, std::memory_order_release);

                float g = st->gain.load(std::memory_order_relaxed);
                if (g != 1.0f) {
                    int32_t gq = (int32_t)(g * 32768.0f);
                    for (uint32_t i = 0; i < got; i++) {
                        int32_t v = ((int32_t)buf[i] * gq) >> 15;
                        if (v > 32767) v = 32767;
                        else if (v < -32768) v = -32768;
                        buf[i] = (int16_t)v;
                    }
                }
            }
        }
        if (got < want) {
            memset(buf + got, 0, (want - got) * sizeof(int16_t));
        }
        if (st->port >= 0) {
            sceAudioOutOutput(st->port, buf);
        } else {
            SDL_Delay(5);
        }
    }
    return nullptr;
}

extern "C" {

SDL_AudioStream *SDL_OpenAudioDeviceStream(SDL_AudioDeviceID, const SDL_AudioSpec *spec,
                                           void (*)(void *, SDL_AudioStream *, int, int), void *) {
    auto *st = new SDL_AudioStream();
    if (spec) st->src_spec = *spec;
    st->port = ensure_audio_port();
    if (pthread_create(&st->th, nullptr, audio_worker, st) == 0) {
        st->th_started = true;
    }
    return st;
}

SDL_AudioDeviceID SDL_GetAudioStreamDevice(SDL_AudioStream *st) {
    return st ? 1u : 0u;
}

bool SDL_GetAudioDeviceFormat(SDL_AudioDeviceID, SDL_AudioSpec *spec, int *sample_frames) {
    if (spec) {
        spec->format = SDL_AUDIO_S16;
        spec->channels = 2;
        spec->freq = kAudioRate;
    }
    if (sample_frames) *sample_frames = kAudioGrain;
    return true;
}

bool SDL_SetAudioStreamGain(SDL_AudioStream *st, float gain) {
    if (!st) return false;
    st->gain.store(gain, std::memory_order_relaxed);
    return true;
}

float SDL_GetAudioStreamGain(SDL_AudioStream *st) {
    return st ? st->gain.load(std::memory_order_relaxed) : 1.0f;
}

bool SDL_PutAudioStreamData(SDL_AudioStream *st, const void *buf, int len) {
    if (!st || !buf || len <= 0) return false;

    int ch = st->src_spec.channels > 0 ? st->src_spec.channels : 2;
    int freq = st->src_spec.freq > 0 ? st->src_spec.freq : kAudioRate;

    /* Fast path: 48 kHz stereo S16 (99% of game audio) -> direct bulk memcpy! */
    if (st->src_spec.format != SDL_AUDIO_F32 && ch == 2 && freq == kAudioRate) {
        uint32_t samples = (uint32_t)(len / (int)sizeof(int16_t)) & ~1u;
        ring_push_bulk(st, (const int16_t *)buf, samples);
        return true;
    }

    int16_t tmp[1024];
    uint32_t ntmp = 0;
    auto flush_tmp = [&]() {
        if (ntmp) { ring_push_bulk(st, tmp, ntmp); ntmp = 0; }
    };
    auto emit_pair = [&](int16_t l, int16_t r) {
        tmp[ntmp++] = l;
        tmp[ntmp++] = r;
        if (ntmp >= 1024) flush_tmp();
    };

    if (st->src_spec.format == SDL_AUDIO_F32) {
        const float *f = (const float *)buf;
        int frames = len / (int)(sizeof(float) * ch);
        if (freq == kAudioRate || frames <= 1) {
            for (int i = 0; i < frames; i++) {
                float l = f[i * ch];
                float r = (ch >= 2) ? f[i * ch + 1] : l;
                int16_t sl = (int16_t)std::max(-32768.0f, std::min(32767.0f, l * 32767.0f));
                int16_t sr = (int16_t)std::max(-32768.0f, std::min(32767.0f, r * 32767.0f));
                emit_pair(sl, sr);
            }
        } else {
            int out_frames = (int)((int64_t)frames * kAudioRate / freq);
            float step = (float)freq / (float)kAudioRate;
            for (int o = 0; o < out_frames; o++) {
                float pos = (float)o * step;
                int i0 = (int)pos;
                int i1 = std::min(i0 + 1, frames - 1);
                float t = pos - (float)i0;
                float l = f[i0 * ch] * (1.0f - t) + f[i1 * ch] * t;
                float r = (ch >= 2) ? (f[i0 * ch + 1] * (1.0f - t) + f[i1 * ch + 1] * t) : l;
                emit_pair((int16_t)std::max(-32768.0f, std::min(32767.0f, l * 32767.0f)),
                          (int16_t)std::max(-32768.0f, std::min(32767.0f, r * 32767.0f)));
            }
        }
    } else {
        const int16_t *s = (const int16_t *)buf;
        int frames = len / (int)(sizeof(int16_t) * ch);
        if (freq == kAudioRate || frames <= 1) {
            for (int i = 0; i < frames; i++) {
                int16_t l = s[i * ch];
                int16_t r = (ch >= 2) ? s[i * ch + 1] : l;
                emit_pair(l, r);
            }
        } else {
            int out_frames = (int)((int64_t)frames * kAudioRate / freq);
            float step = (float)freq / (float)kAudioRate;
            for (int o = 0; o < out_frames; o++) {
                float pos = (float)o * step;
                int i0 = (int)pos;
                int i1 = std::min(i0 + 1, frames - 1);
                float t = pos - (float)i0;
                float l = (float)s[i0 * ch] * (1.0f - t) + (float)s[i1 * ch] * t;
                float r = (ch >= 2) ? ((float)s[i0 * ch + 1] * (1.0f - t) + (float)s[i1 * ch + 1] * t) : l;
                emit_pair((int16_t)std::max(-32768.0f, std::min(32767.0f, l)),
                          (int16_t)std::max(-32768.0f, std::min(32767.0f, r)));
            }
        }
    }
    flush_tmp();
    return true;
}

int SDL_GetAudioStreamQueued(SDL_AudioStream *st) {
    if (!st) return 0;
    return (int)(ring_avail(st) * sizeof(int16_t));
}

bool SDL_ClearAudioStream(SDL_AudioStream *st) {
    if (!st) return false;
    st->clear_req.store(true, std::memory_order_release);
    return true;
}

bool SDL_FlushAudioStream(SDL_AudioStream *) { return true; }

bool SDL_PauseAudioStreamDevice(SDL_AudioStream *st) {
    if (!st) return false;
    st->paused.store(true, std::memory_order_release);
    return true;
}

bool SDL_ResumeAudioStreamDevice(SDL_AudioStream *st) {
    if (!st) return false;
    st->paused.store(false, std::memory_order_release);
    return true;
}

void SDL_DestroyAudioStream(SDL_AudioStream *st) {
    if (!st) return;
    st->quit.store(true, std::memory_order_release);
    if (st->th_started) pthread_join(st->th, nullptr);
    delete st;
}

} // extern "C"

/* ------------------------------------------------------------------------- */
/* Init / Properties / Process stub / PathInfo / MessageBox                  */
/* ------------------------------------------------------------------------- */

struct PropBag {
    std::map<std::string, void *> ptrs;
    std::map<std::string, Sint64> nums;
    std::map<std::string, bool> bools;
};
static std::mutex g_prop_mu;
static std::map<SDL_PropertiesID, PropBag> g_props;
static SDL_PropertiesID g_next_prop = 1;

extern "C" {

bool SDL_Init(SDL_InitFlags flags) {
    g_start_ns.store(mono_ns(), std::memory_order_relaxed);
    return SDL_InitSubSystem(flags);
}

bool SDL_InitSubSystem(SDL_InitFlags flags) {
    if (flags & SDL_INIT_GAMEPAD) {
        std::lock_guard<std::mutex> lk(g_pad_mu);
        scan_pads_locked(false);
    }
    if (flags & SDL_INIT_AUDIO) {
        ensure_audio_port();
    }
    return true;
}

void SDL_QuitSubSystem(SDL_InitFlags) {}
void SDL_Quit(void) {}

SDL_PropertiesID SDL_CreateProperties(void) {
    std::lock_guard<std::mutex> lk(g_prop_mu);
    SDL_PropertiesID id = g_next_prop++;
    g_props[id] = PropBag{};
    return id;
}
void SDL_DestroyProperties(SDL_PropertiesID id) {
    std::lock_guard<std::mutex> lk(g_prop_mu);
    g_props.erase(id);
}
bool SDL_SetPointerProperty(SDL_PropertiesID id, const char *n, void *v) {
    if (!n) return false;
    std::lock_guard<std::mutex> lk(g_prop_mu);
    g_props[id].ptrs[n] = v;
    return true;
}
bool SDL_SetNumberProperty(SDL_PropertiesID id, const char *n, Sint64 v) {
    if (!n) return false;
    std::lock_guard<std::mutex> lk(g_prop_mu);
    g_props[id].nums[n] = v;
    return true;
}
bool SDL_SetBooleanProperty(SDL_PropertiesID id, const char *n, bool v) {
    if (!n) return false;
    std::lock_guard<std::mutex> lk(g_prop_mu);
    g_props[id].bools[n] = v;
    return true;
}
void *SDL_GetPointerProperty(SDL_PropertiesID id, const char *n, void *def) {
    if (!n) return def;
    std::lock_guard<std::mutex> lk(g_prop_mu);
    auto it = g_props.find(id);
    if (it == g_props.end()) return def;
    auto jt = it->second.ptrs.find(n);
    return jt == it->second.ptrs.end() ? def : jt->second;
}
Sint64 SDL_GetNumberProperty(SDL_PropertiesID id, const char *n, Sint64 def) {
    if (!n) return def;
    std::lock_guard<std::mutex> lk(g_prop_mu);
    auto it = g_props.find(id);
    if (it == g_props.end()) return def;
    auto jt = it->second.nums.find(n);
    return jt == it->second.nums.end() ? def : jt->second;
}

/* Subprocess spawning does not exist on OrbisOS; movie.c handles NULL cleanly. */
SDL_Process *SDL_CreateProcessWithProperties(SDL_PropertiesID) {
    set_err("subprocesses unavailable on PS4 OrbisOS");
    return nullptr;
}
SDL_PropertiesID SDL_GetProcessProperties(SDL_Process *) { return 0; }
SDL_IOStream *SDL_GetProcessOutput(SDL_Process *) { return nullptr; }
bool SDL_KillProcess(SDL_Process *, bool) { return false; }
bool SDL_WaitProcess(SDL_Process *, bool, int *exitcode) {
    if (exitcode) *exitcode = -1;
    return false;
}
void SDL_DestroyProcess(SDL_Process *) {}
size_t SDL_ReadIO(SDL_IOStream *, void *, size_t) { return 0; }
SDL_IOStatus SDL_GetIOStatus(SDL_IOStream *) { return SDL_IO_STATUS_EOF; }

bool SDL_GetPathInfo(const char *path, SDL_PathInfo *info) {
    if (!path || !info) return false;
    struct stat st;
    if (stat(path, &st) != 0) return false;
    memset(info, 0, sizeof *info);
    if (S_ISREG(st.st_mode)) {
        info->type = SDL_PATHTYPE_FILE;
        /* OpenOrbis struct stat shifts st_size onto st_blocks; query true size via lseek. */
        int fd = open(path, O_RDONLY);
        if (fd >= 0) {
            off_t sz = lseek(fd, 0, SEEK_END);
            close(fd);
            info->size = sz >= 0 ? (Uint64)sz : (Uint64)st.st_size;
        } else {
            info->size = (Uint64)st.st_size;
        }
    }
    else if (S_ISDIR(st.st_mode)) info->type = SDL_PATHTYPE_DIRECTORY;
    else info->type = SDL_PATHTYPE_OTHER;
    if (info->type != SDL_PATHTYPE_FILE) info->size = 0;
    /* FreeBSD 9 kernel struct stat layout (8 bytes earlier than OpenOrbis bits/stat.h):
       st_atim at 0x18, st_mtim at 0x28, st_ctim at 0x38, st_size at 0x48. */
    const unsigned char *raw = reinterpret_cast<const unsigned char *>(&st);
    int64_t atim_sec = 0, mtim_sec = 0, ctim_sec = 0;
    memcpy(&atim_sec, raw + 0x18, sizeof atim_sec);
    memcpy(&mtim_sec, raw + 0x28, sizeof mtim_sec);
    memcpy(&ctim_sec, raw + 0x38, sizeof ctim_sec);
    info->access_time = (Sint64)atim_sec * 1000000000ll;
    info->modify_time = (Sint64)mtim_sec * 1000000000ll;
    info->create_time = (Sint64)ctim_sec * 1000000000ll;
    return true;
}

bool SDL_ShowSimpleMessageBox(Uint32, const char *title, const char *message, SDL_Window *) {
    fprintf(stderr, "[ps4-msg] %s: %s\n", title ? title : "", message ? message : "");
    return true;
}

} // extern "C"
