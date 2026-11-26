#include "thunks.h"
#include "cpu_runtime.h"
#include "guest_mem.h"
#include "metal_state.h"

#import <Cocoa/Cocoa.h>
#import <Metal/Metal.h>
#import <QuartzCore/CAMetalLayer.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

// Minimal SDL2 C declarations matching libSDL2-2.0.0.dylib ABI
extern "C" {
struct SDL_Window;
using SDL_MetalView = void*;
struct SDL_DisplayMode {
    uint32_t format;
    int w;
    int h;
    int refresh_rate;
    void* driverdata;
};
union SDL_Event {
    uint32_t type;
    uint8_t padding[56];
};
struct SDL_Joystick;
struct SDL_GameController;

int SDL_Init(uint32_t flags);
uint32_t SDL_WasInit(uint32_t flags);
void SDL_Quit(void);
void SDL_QuitSubSystem(uint32_t flags);
const char* SDL_GetError(void);
uint32_t SDL_GetTicks(void);
void SDL_Delay(uint32_t ms);
int SDL_ShowCursor(int toggle);
int SDL_GetCurrentDisplayMode(int displayIndex, SDL_DisplayMode* mode);
SDL_Window* SDL_CreateWindow(const char* title, int x, int y, int w, int h, uint32_t flags);
void SDL_SetWindowTitle(SDL_Window* window, const char* title);
void SDL_GetWindowSize(SDL_Window* window, int* w, int* h);
uint32_t SDL_GetWindowFlags(SDL_Window* window);
SDL_MetalView SDL_Metal_CreateView(SDL_Window* window);
void* SDL_Metal_GetLayer(SDL_MetalView view);
void SDL_Metal_GetDrawableSize(SDL_Window* window, int* w, int* h);
void SDL_PumpEvents(void);
int SDL_PeepEvents(SDL_Event* events, int numevents, int action, uint32_t minType, uint32_t maxType);
int SDL_PollEvent(SDL_Event* event);
int SDL_PushEvent(SDL_Event* event);
uint32_t SDL_GetMouseState(int* x, int* y);
const char* SDL_GetKeyName(int key);
int SDL_NumJoysticks(void);
int SDL_JoystickEventState(int state);
SDL_Joystick* SDL_JoystickOpen(int device_index);
void SDL_JoystickClose(SDL_Joystick* joystick);
const char* SDL_JoystickName(SDL_Joystick* joystick);
const char* SDL_JoystickNameForIndex(int device_index);
int SDL_JoystickNumAxes(SDL_Joystick* joystick);
int SDL_JoystickNumButtons(SDL_Joystick* joystick);
int SDL_JoystickNumHats(SDL_Joystick* joystick);
int SDL_JoystickNumBalls(SDL_Joystick* joystick);
void SDL_JoystickUpdate(void);
int16_t SDL_JoystickGetAxis(SDL_Joystick* joystick, int axis);
uint8_t SDL_JoystickGetButton(SDL_Joystick* joystick, int button);
uint8_t SDL_JoystickGetHat(SDL_Joystick* joystick, int hat);
int SDL_IsGameController(int joystick_index);
SDL_GameController* SDL_GameControllerOpen(int joystick_index);
void SDL_GameControllerClose(SDL_GameController* gamecontroller);
const char* SDL_GameControllerNameForIndex(int joystick_index);
const char* SDL_GameControllerName(SDL_GameController* gamecontroller);
SDL_Joystick* SDL_GameControllerGetJoystick(SDL_GameController* gamecontroller);
int SDL_GameControllerEventState(int state);
void SDL_GameControllerUpdate(void);
int16_t SDL_GameControllerGetAxis(SDL_GameController* gamecontroller, int axis);
uint8_t SDL_GameControllerGetButton(SDL_GameController* gamecontroller, int button);
}

namespace shank1 {

namespace {

constexpr uint32_t kSDL2_WINDOWPOS_CENTERED = 0x2FFF0000u;
constexpr uint32_t kSDL2_WINDOW_FULLSCREEN_DESKTOP = 0x00001001u;
constexpr uint32_t kSDL2_WINDOW_SHOWN = 0x00000004u;
constexpr uint32_t kSDL2_WINDOW_RESIZABLE = 0x00000020u;
constexpr uint32_t kSDL2_WINDOW_ALLOW_HIGHDPI = 0x00002000u;
constexpr uint32_t kSDL2_WINDOW_METAL = 0x20000000u;

constexpr uint32_t kSDL2_QUIT = 0x100;
constexpr uint32_t kSDL2_WINDOWEVENT = 0x200;
constexpr uint8_t kSDL2_WINDOWEVENT_RESIZED = 5;
constexpr uint8_t kSDL2_WINDOWEVENT_SIZE_CHANGED = 6;
constexpr uint32_t kSDL2_KEYDOWN = 0x300;
constexpr uint32_t kSDL2_KEYUP = 0x301;
constexpr uint32_t kSDL2_MOUSEMOTION = 0x400;
constexpr uint32_t kSDL2_MOUSEBUTTONDOWN = 0x401;
constexpr uint32_t kSDL2_MOUSEBUTTONUP = 0x402;
constexpr uint32_t kSDL2_MOUSEWHEEL = 0x403;
constexpr uint32_t kSDL2_JOYAXISMOTION = 0x600;
constexpr uint32_t kSDL2_JOYHATMOTION = 0x602;
constexpr uint32_t kSDL2_JOYBUTTONDOWN = 0x603;
constexpr uint32_t kSDL2_JOYBUTTONUP = 0x604;

SDL_Window* g_sdl_window = nullptr;
SDL_MetalView g_metal_view = nullptr;
bool g_events_pumped_this_frame = false;
uint32_t g_last_pump_ticks = 0;
uint32_t g_guest_pfmt_va = 0;
uint32_t g_guest_vinfo_va = 0;
uint32_t g_guest_surface_va = 0;
uint32_t g_guest_modes_va = 0;
std::string g_window_title = "Shank";
bool g_unicode_enabled = false;

struct GuestJoystickEntry {
    SDL_GameController* gc = nullptr;
    SDL_Joystick* joy = nullptr;
    int device_index = -1;
};
std::mutex g_joy_mutex;
std::unordered_map<uint32_t, GuestJoystickEntry> g_joysticks;
uint32_t g_next_joy_id = 1;

// Mapped GL buffer tracking (bufferId -> persistent guest scratch VA)
struct MappedGuestBuf {
    uint32_t guest_va = 0;
    uint32_t capacity = 0;
    void* host_ptr = nullptr;
    uint32_t length = 0;
    bool mapped = false;
    bool explicit_flush = false;
    bool flushed_any = false;
};
std::unordered_map<uint32_t, MappedGuestBuf> g_mapped_buffers;

uint32_t AcquireMapScratch(MappedGuestBuf& mb, uint32_t needed) {
    auto& gmem = GuestMemory::Instance();
    uint32_t req = std::max<uint32_t>(needed, 16u);
    if (mb.guest_va == 0 || mb.capacity < req) {
        if (mb.guest_va != 0) gmem.Free(mb.guest_va);
        mb.guest_va = gmem.Malloc(req);
        mb.capacity = mb.guest_va ? req : 0;
    }
    return mb.guest_va;
}
std::unordered_map<uint32_t, uint32_t> g_gl_str_cache;
std::unordered_map<std::string, uint32_t> g_gl_proc_cache;

uint32_t GLGetInt(uint32_t pname) {
    using Fn = void(*)(uint32_t, int32_t*);
    static auto fn = reinterpret_cast<Fn>(shank2_metal::LookupMetalGLProc("glGetIntegerv"));
    int32_t v = 0;
    if (fn) fn(pname, &v);
    return static_cast<uint32_t>(v);
}

int32_t MapSDL2KeyToSDL1(int32_t sym) {
    // ASCII printable + tab/return/esc/backspace match directly
    if (sym >= 0 && sym < 128) return sym;
    if (sym == 127) return 127; // SDLK_DELETE
    constexpr int32_t kScMask = (1 << 30);
    if (sym & kScMask) {
        int32_t sc = sym & ~kScMask;
        switch (sc) {
            case 57: return 301; // CAPSLOCK
            case 58: return 282; // F1
            case 59: return 283;
            case 60: return 284;
            case 61: return 285;
            case 62: return 286;
            case 63: return 287;
            case 64: return 288;
            case 65: return 289;
            case 66: return 290;
            case 67: return 291;
            case 68: return 292;
            case 69: return 293; // F12
            case 73: return 277; // INSERT
            case 74: return 278; // HOME
            case 75: return 280; // PAGEUP
            case 77: return 279; // END
            case 78: return 281; // PAGEDOWN
            case 79: return 275; // RIGHT
            case 80: return 276; // LEFT
            case 81: return 274; // DOWN
            case 82: return 273; // UP
            case 224: return 306; // LCTRL
            case 225: return 304; // LSHIFT
            case 226: return 308; // LALT
            case 227: return 310; // LMETA
            case 228: return 305; // RCTRL
            case 229: return 303; // RSHIFT
            case 230: return 307; // RALT
            case 231: return 309; // RMETA
            default: break;
        }
    }
    return 0;
}

uint16_t MapSDL2ModToSDL1(uint16_t mod2) {
    uint16_t m = 0;
    if (mod2 & 0x0001) m |= 0x0001; // LSHIFT
    if (mod2 & 0x0002) m |= 0x0002; // RSHIFT
    if (mod2 & 0x0040) m |= 0x0040; // LCTRL
    if (mod2 & 0x0080) m |= 0x0080; // RCTRL
    if (mod2 & 0x0100) m |= 0x0100; // LALT
    if (mod2 & 0x0200) m |= 0x0200; // RALT
    if (mod2 & 0x0400) m |= 0x0400; // LMETA
    if (mod2 & 0x0800) m |= 0x0800; // RMETA
    return m;
}

void ScaleMouseToGame(int wx, int wy, uint16_t& out_x, uint16_t& out_y) {
    auto& mc = shank2_metal::GetMetalContext();
    int winW = 1, winH = 1;
    if (g_sdl_window) SDL_GetWindowSize(g_sdl_window, &winW, &winH);
    if (winW <= 0) winW = 1;
    if (winH <= 0) winH = 1;
    int gx = static_cast<int>(static_cast<int64_t>(wx) * mc.gameWinW / winW);
    int gy = static_cast<int>(static_cast<int64_t>(wy) * mc.gameWinH / winH);
    out_x = static_cast<uint16_t>(std::clamp(gx, 0, static_cast<int>(mc.gameWinW)));
    out_y = static_cast<uint16_t>(std::clamp(gy, 0, static_cast<int>(mc.gameWinH)));
}

void EnsureVideoStructs() {
    auto& gmem = GuestMemory::Instance();
    if (!g_guest_pfmt_va) {
        g_guest_pfmt_va = gmem.AllocData(40, 8);
        gmem.Write<uint8_t>(g_guest_pfmt_va + 4, 32);
        gmem.Write<uint8_t>(g_guest_pfmt_va + 5, 4);
        gmem.Write<uint8_t>(g_guest_pfmt_va + 10, 0);
        gmem.Write<uint8_t>(g_guest_pfmt_va + 11, 8);
        gmem.Write<uint8_t>(g_guest_pfmt_va + 12, 16);
        gmem.Write<uint8_t>(g_guest_pfmt_va + 13, 24);
        gmem.Write<uint32_t>(g_guest_pfmt_va + 16, 0x000000FFu);
        gmem.Write<uint32_t>(g_guest_pfmt_va + 20, 0x0000FF00u);
        gmem.Write<uint32_t>(g_guest_pfmt_va + 24, 0x00FF0000u);
        gmem.Write<uint32_t>(g_guest_pfmt_va + 28, 0xFF000000u);
        gmem.Write<uint8_t>(g_guest_pfmt_va + 36, 255);
    }
    if (!g_guest_vinfo_va) {
        g_guest_vinfo_va = gmem.AllocData(24, 8);
    }
    if (!g_guest_surface_va) {
        g_guest_surface_va = gmem.AllocData(64, 8);
    }
    if (!g_guest_modes_va) {
        // SDL_Rect** NULL-terminated list
        const struct { uint16_t w, h; } modes[] = {
            {3840, 2160}, {2560, 1440}, {1920, 1080}, {1600, 900}, {1280, 720}, {1024, 768}, {800, 600}
        };
        constexpr int N = sizeof(modes) / sizeof(modes[0]);
        g_guest_modes_va = gmem.AllocData((N + 1) * 4, 8);
        for (int i = 0; i < N; ++i) {
            uint32_t r = gmem.AllocData(8, 4);
            gmem.Write<int16_t>(r + 0, 0);
            gmem.Write<int16_t>(r + 2, 0);
            gmem.Write<uint16_t>(r + 4, modes[i].w);
            gmem.Write<uint16_t>(r + 6, modes[i].h);
            gmem.Write<uint32_t>(g_guest_modes_va + i * 4, r);
        }
        gmem.Write<uint32_t>(g_guest_modes_va + N * 4, 0);
    }
}

bool GetJoystickEntry(uint32_t id, GuestJoystickEntry& out) {
    std::lock_guard<std::mutex> lk(g_joy_mutex);
    auto it = g_joysticks.find(id);
    if (it == g_joysticks.end()) return false;
    out = it->second;
    return true;
}

uint32_t CreateGLThunk(const std::string& name) {
    auto it = g_gl_proc_cache.find(name);
    if (it != g_gl_proc_cache.end()) return it->second;

    void* fn = shank2_metal::LookupMetalGLProc(name.c_str());
    if (!fn) {
        g_gl_proc_cache[name] = 0;
        return 0;
    }

    auto& rt = CpuRuntime::Instance();
    uint32_t va = 0;

    // 0-arg void
    if (name == "glFinish" || name == "glFlush") {
        va = rt.RegisterThunk("gl_" + name, [fn](ThunkContext&) {
            reinterpret_cast<void(*)()>(fn)();
        });
    } else if (name == "glGetError") {
        va = rt.RegisterThunk("gl_" + name, [fn](ThunkContext& ctx) {
            ctx.ReturnU32(reinterpret_cast<uint32_t(*)()>(fn)());
        });
    } else if (name == "glGetString") {
        va = rt.RegisterThunk("gl_" + name, [fn](ThunkContext& ctx) {
            uint32_t key = ctx.ArgU32(0);
            auto sit = g_gl_str_cache.find(key);
            if (sit != g_gl_str_cache.end()) { ctx.ReturnU32(sit->second); return; }
            const char* s = reinterpret_cast<const char*(*)(uint32_t)>(fn)(key);
            uint32_t sva = s ? GuestMemory::Instance().AllocString(s) : 0;
            g_gl_str_cache[key] = sva;
            ctx.ReturnU32(sva);
        });
    }
    // 1-arg void / u32 / f64
    else if (name == "glActiveTexture" || name == "glClientActiveTexture" ||
             name == "glBindProgramARB" || name == "glBlendEquation" ||
             name == "glClear" || name == "glClearStencil" ||
             name == "glCompileShader" || name == "glCompileShaderARB" ||
             name == "glCullFace" || name == "glDeleteObjectARB" ||
             name == "glDeleteProgram" || name == "glDeleteShader" ||
             name == "glDepthFunc" || name == "glDepthMask" ||
             name == "glDisable" || name == "glDisableVertexAttribArray" ||
             name == "glDisableVertexAttribArrayARB" || name == "glDrawBuffer" ||
             name == "glEnable" || name == "glEnableVertexAttribArray" ||
             name == "glEnableVertexAttribArrayARB" || name == "glFrontFace" ||
             name == "glLinkProgram" || name == "glLinkProgramARB" ||
             name == "glStencilMask" || name == "glUseProgram" ||
             name == "glUseProgramObjectARB") {
        va = rt.RegisterThunk("gl_" + name, [fn](ThunkContext& ctx) {
            reinterpret_cast<void(*)(uint32_t)>(fn)(ctx.ArgU32(0));
        });
    } else if (name == "glClearDepth") {
        va = rt.RegisterThunk("gl_" + name, [fn](ThunkContext& ctx) {
            reinterpret_cast<void(*)(double)>(fn)(ctx.ArgF64(0));
        });
    } else if (name == "glDepthRange") {
        va = rt.RegisterThunk("gl_" + name, [fn](ThunkContext& ctx) {
            reinterpret_cast<void(*)(double, double)>(fn)(ctx.ArgF64(0), ctx.ArgF64(2));
        });
    } else if (name == "glCreateProgram" || name == "glCreateProgramObjectARB") {
        va = rt.RegisterThunk("gl_" + name, [fn](ThunkContext& ctx) {
            ctx.ReturnU32(reinterpret_cast<uint32_t(*)()>(fn)());
        });
    } else if (name == "glCreateShader" || name == "glCreateShaderObjectARB" ||
               name == "glCheckFramebufferStatusEXT") {
        va = rt.RegisterThunk("gl_" + name, [fn](ThunkContext& ctx) {
            ctx.ReturnU32(reinterpret_cast<uint32_t(*)(uint32_t)>(fn)(ctx.ArgU32(0)));
        });
    }
    // 2-arg
    else if (name == "glAttachShader" || name == "glAttachObjectARB" ||
             name == "glBindBuffer" || name == "glBindBufferARB" ||
             name == "glBindFramebufferEXT" || name == "glBindRenderbufferEXT" ||
             name == "glBindTexture" || name == "glBlendFunc" ||
             name == "glPixelStorei" || name == "glUniform1i" || name == "glUniform1iARB") {
        va = rt.RegisterThunk("gl_" + name, [fn](ThunkContext& ctx) {
            reinterpret_cast<void(*)(uint32_t, uint32_t)>(fn)(ctx.ArgU32(0), ctx.ArgU32(1));
        });
    } else if (name == "glUniform1f") {
        va = rt.RegisterThunk("gl_" + name, [fn](ThunkContext& ctx) {
            reinterpret_cast<void(*)(int32_t, float)>(fn)(ctx.ArgI32(0), ctx.ArgF32(1));
        });
    } else if (name == "glAlphaFunc") {
        va = rt.RegisterThunk("gl_" + name, [fn](ThunkContext& ctx) {
            reinterpret_cast<void(*)(uint32_t, float)>(fn)(ctx.ArgU32(0), ctx.ArgF32(1));
        });
    } else if (name == "glTexEnvf") {
        va = rt.RegisterThunk("gl_" + name, [fn](ThunkContext& ctx) {
            reinterpret_cast<void(*)(uint32_t, uint32_t, float)>(fn)(ctx.ArgU32(0), ctx.ArgU32(1), ctx.ArgF32(2));
        });
    } else if (name == "glDeleteBuffers" || name == "glDeleteBuffersARB") {
        va = rt.RegisterThunk("gl_" + name, [fn](ThunkContext& ctx) {
            uint32_t n = ctx.ArgU32(0);
            const uint32_t* ids = static_cast<const uint32_t*>(ctx.ArgHostPtr(1));
            if (ids && n > 0) {
                auto& gmem = GuestMemory::Instance();
                for (uint32_t i = 0; i < n; ++i) {
                    auto mit = g_mapped_buffers.find(ids[i]);
                    if (mit != g_mapped_buffers.end()) {
                        if (mit->second.guest_va) gmem.Free(mit->second.guest_va);
                        g_mapped_buffers.erase(mit);
                    }
                }
            }
            reinterpret_cast<void(*)(uint32_t, void*)>(fn)(n, const_cast<uint32_t*>(ids));
        });
    } else if (name == "glGenBuffers" || name == "glGenBuffersARB" ||
               name == "glGenFramebuffersEXT" || name == "glGenRenderbuffersEXT" ||
               name == "glGenTextures" || name == "glDeleteFramebuffersEXT" ||
               name == "glDeleteRenderbuffersEXT" || name == "glDeleteTextures" ||
               name == "glDrawBuffers" || name == "glDrawBuffersARB" ||
               name == "glGetIntegerv" || name == "glMultiTexCoord4fv") {
        va = rt.RegisterThunk("gl_" + name, [fn](ThunkContext& ctx) {
            reinterpret_cast<void(*)(uint32_t, void*)>(fn)(ctx.ArgU32(0), ctx.ArgHostPtr(1));
        });
    } else if (name == "glGetAttribLocation" || name == "glGetAttribLocationARB" ||
               name == "glGetUniformLocation" || name == "glGetUniformLocationARB") {
        va = rt.RegisterThunk("gl_" + name, [fn](ThunkContext& ctx) {
            int32_t r = reinterpret_cast<int32_t(*)(uint32_t, const char*)>(fn)(
                ctx.ArgU32(0), static_cast<const char*>(ctx.ArgHostPtr(1)));
            ctx.ReturnI32(r);
        });
    }
    // 3-arg
    else if (name == "glBindAttribLocation" || name == "glBindAttribLocationARB") {
        va = rt.RegisterThunk("gl_" + name, [fn](ThunkContext& ctx) {
            reinterpret_cast<void(*)(uint32_t, uint32_t, const char*)>(fn)(
                ctx.ArgU32(0), ctx.ArgU32(1), static_cast<const char*>(ctx.ArgHostPtr(2)));
        });
    } else if (name == "glBufferParameteriAPPLE" || name == "glDrawArrays" ||
               name == "glStencilFunc" || name == "glStencilOp" ||
               name == "glTexParameteri") {
        va = rt.RegisterThunk("gl_" + name, [fn](ThunkContext& ctx) {
            reinterpret_cast<void(*)(uint32_t, uint32_t, uint32_t)>(fn)(
                ctx.ArgU32(0), ctx.ArgU32(1), ctx.ArgU32(2));
        });
    } else if (name == "glGetShaderiv" || name == "glGetProgramiv" ||
               name == "glGetProgramivARB" || name == "glGetObjectParameterivARB" ||
               name == "glUniform1fv" || name == "glUniform1iv" || name == "glUniform1ivARB" ||
               name == "glUniform2fv" || name == "glUniform3fv" ||
               name == "glUniform4fv" || name == "glUniform4fvARB" ||
               name == "glUniform4iv" || name == "glUniform4ivARB") {
        va = rt.RegisterThunk("gl_" + name, [fn](ThunkContext& ctx) {
            reinterpret_cast<void(*)(uint32_t, uint32_t, void*)>(fn)(
                ctx.ArgU32(0), ctx.ArgU32(1), ctx.ArgHostPtr(2));
        });
    }
    // 4-arg
    else if (name == "glBlendFuncSeparate" || name == "glColorMask" ||
             name == "glRenderbufferStorageEXT" || name == "glScissor" || name == "glViewport") {
        va = rt.RegisterThunk("gl_" + name, [fn](ThunkContext& ctx) {
            reinterpret_cast<void(*)(uint32_t, uint32_t, uint32_t, uint32_t)>(fn)(
                ctx.ArgU32(0), ctx.ArgU32(1), ctx.ArgU32(2), ctx.ArgU32(3));
        });
    } else if (name == "glVertexAttrib4f") {
        va = rt.RegisterThunk("gl_" + name, [fn](ThunkContext& ctx) {
            reinterpret_cast<void(*)(uint32_t, float, float, float, float)>(fn)(
                ctx.ArgU32(0), ctx.ArgF32(1), ctx.ArgF32(2), ctx.ArgF32(3), ctx.ArgF32(4));
        });
    } else if (name == "glUniform4f") {
        // Not in Shank2Metal kProcTable yet unless present; handle gracefully
        va = rt.RegisterThunk("gl_" + name, [fn](ThunkContext& ctx) {
            reinterpret_cast<void(*)(int32_t, float, float, float, float)>(fn)(
                ctx.ArgI32(0), ctx.ArgF32(1), ctx.ArgF32(2), ctx.ArgF32(3), ctx.ArgF32(4));
        });
    } else if (name == "glClearColor") {
        va = rt.RegisterThunk("gl_" + name, [fn](ThunkContext& ctx) {
            reinterpret_cast<void(*)(float, float, float, float)>(fn)(
                ctx.ArgF32(0), ctx.ArgF32(1), ctx.ArgF32(2), ctx.ArgF32(3));
        });
    } else if (name == "glGetShaderInfoLog" || name == "glGetProgramInfoLog" ||
               name == "glGetInfoLogARB") {
        va = rt.RegisterThunk("gl_" + name, [fn](ThunkContext& ctx) {
            reinterpret_cast<void(*)(uint32_t, int32_t, void*, void*)>(fn)(
                ctx.ArgU32(0), ctx.ArgI32(1), ctx.ArgHostPtr(2), ctx.ArgHostPtr(3));
        });
    } else if (name == "glFramebufferRenderbufferEXT") {
        va = rt.RegisterThunk("gl_" + name, [fn](ThunkContext& ctx) {
            reinterpret_cast<void(*)(uint32_t, uint32_t, uint32_t, uint32_t)>(fn)(
                ctx.ArgU32(0), ctx.ArgU32(1), ctx.ArgU32(2), ctx.ArgU32(3));
        });
    } else if (name == "glFramebufferTexture2DEXT") {
        va = rt.RegisterThunk("gl_" + name, [fn](ThunkContext& ctx) {
            reinterpret_cast<void(*)(uint32_t, uint32_t, uint32_t, uint32_t, int32_t)>(fn)(
                ctx.ArgU32(0), ctx.ArgU32(1), ctx.ArgU32(2), ctx.ArgU32(3), ctx.ArgI32(4));
        });
    }
    // Shaders
    else if (name == "glShaderSource" || name == "glShaderSourceARB") {
        va = rt.RegisterThunk("gl_" + name, [fn](ThunkContext& ctx) {
            auto& gmem = GuestMemory::Instance();
            uint32_t shader = ctx.ArgU32(0);
            int32_t count = ctx.ArgI32(1);
            uint32_t strings_va = ctx.ArgU32(2);
            const int32_t* lengths = static_cast<const int32_t*>(ctx.ArgHostPtr(3));
            std::vector<const char*> ptrs(std::max(0, count));
            for (int32_t i = 0; i < count; ++i) {
                uint32_t p_va = gmem.Read<uint32_t>(strings_va + static_cast<uint32_t>(i) * 4u);
                ptrs[i] = static_cast<const char*>(gmem.GuestToHost(p_va));
            }
            reinterpret_cast<void(*)(uint32_t, int32_t, const char**, const int32_t*)>(fn)(
                shader, count, ptrs.data(), lengths);
        });
    }
    // Buffers & Map/Unmap
    else if (name == "glBufferData" || name == "glBufferDataARB") {
        va = rt.RegisterThunk("gl_" + name, [fn](ThunkContext& ctx) {
            reinterpret_cast<void(*)(uint32_t, ptrdiff_t, const void*, uint32_t)>(fn)(
                ctx.ArgU32(0), static_cast<ptrdiff_t>(ctx.ArgU32(1)), ctx.ArgHostPtr(2), ctx.ArgU32(3));
        });
    } else if (name == "glBufferSubData" || name == "glBufferSubDataARB") {
        va = rt.RegisterThunk("gl_" + name, [fn](ThunkContext& ctx) {
            reinterpret_cast<void(*)(uint32_t, ptrdiff_t, ptrdiff_t, const void*)>(fn)(
                ctx.ArgU32(0), static_cast<ptrdiff_t>(ctx.ArgU32(1)),
                static_cast<ptrdiff_t>(ctx.ArgU32(2)), ctx.ArgHostPtr(3));
        });
    } else if (name == "glMapBuffer" || name == "glMapBufferARB") {
        va = rt.RegisterThunk("gl_" + name, [fn](ThunkContext& ctx) {
            auto& gmem = GuestMemory::Instance();
            uint32_t target = ctx.ArgU32(0);
            uint32_t access = ctx.ArgU32(1);
            uint32_t buf_id = (target == 0x8893) ? GLGetInt(0x8895) : GLGetInt(0x8894);
            void* host_ptr = reinterpret_cast<void*(*)(uint32_t, uint32_t)>(fn)(target, access);
            if (!host_ptr) { ctx.ReturnU32(0); return; }
            uint32_t sz = 0;
            auto& mc = shank2_metal::GetMetalContext();
            auto bit = mc.buffers.find(buf_id);
            if (bit != mc.buffers.end()) sz = static_cast<uint32_t>(bit->second.data.size());
            auto& mb = g_mapped_buffers[buf_id];
            uint32_t gva = AcquireMapScratch(mb, sz);
            if (gva && sz > 0 && access != 0x88B9u /* GL_WRITE_ONLY */) {
                std::memcpy(gmem.GuestToHost(gva), host_ptr, sz);
            }
            mb.host_ptr = host_ptr;
            mb.length = sz;
            mb.mapped = true;
            mb.explicit_flush = false;
            mb.flushed_any = false;
            ctx.ReturnU32(gva);
        });
    } else if (name == "glMapBufferRange") {
        va = rt.RegisterThunk("gl_" + name, [fn](ThunkContext& ctx) {
            auto& gmem = GuestMemory::Instance();
            uint32_t target = ctx.ArgU32(0);
            ptrdiff_t offset = static_cast<ptrdiff_t>(ctx.ArgU32(1));
            ptrdiff_t length = static_cast<ptrdiff_t>(ctx.ArgU32(2));
            uint32_t access = ctx.ArgU32(3);
            uint32_t buf_id = (target == 0x8893) ? GLGetInt(0x8895) : GLGetInt(0x8894);
            void* host_ptr = reinterpret_cast<void*(*)(uint32_t, ptrdiff_t, ptrdiff_t, uint32_t)>(fn)(
                target, offset, length, access);
            if (!host_ptr) { ctx.ReturnU32(0); return; }
            uint32_t sz = static_cast<uint32_t>(length);
            auto& mb = g_mapped_buffers[buf_id];
            uint32_t gva = AcquireMapScratch(mb, sz);
            bool need_readback = ((access & 0x0001u) != 0) && ((access & (0x0004u | 0x0008u)) == 0);
            if (gva && sz > 0 && need_readback) {
                std::memcpy(gmem.GuestToHost(gva), host_ptr, sz);
            }
            mb.host_ptr = host_ptr;
            mb.length = sz;
            mb.mapped = true;
            mb.explicit_flush = (access & 0x0010u) != 0;
            mb.flushed_any = false;
            ctx.ReturnU32(gva);
        });
    } else if (name == "glFlushMappedBufferRange" || name == "glFlushMappedBufferRangeAPPLE") {
        va = rt.RegisterThunk("gl_" + name, [fn](ThunkContext& ctx) {
            auto& gmem = GuestMemory::Instance();
            uint32_t target = ctx.ArgU32(0);
            uint32_t off = ctx.ArgU32(1);
            uint32_t len = ctx.ArgU32(2);
            uint32_t buf_id = (target == 0x8893) ? GLGetInt(0x8895) : GLGetInt(0x8894);
            auto mit = g_mapped_buffers.find(buf_id);
            if (mit != g_mapped_buffers.end() && mit->second.mapped &&
                mit->second.guest_va && mit->second.host_ptr) {
                uint32_t copy_len = std::min(len, mit->second.length - std::min(off, mit->second.length));
                if (copy_len > 0) {
                    std::memcpy(static_cast<uint8_t*>(mit->second.host_ptr) + off,
                                static_cast<uint8_t*>(gmem.GuestToHost(mit->second.guest_va)) + off,
                                copy_len);
                }
                mit->second.flushed_any = true;
            }
            reinterpret_cast<void(*)(uint32_t, ptrdiff_t, ptrdiff_t)>(fn)(
                target, static_cast<ptrdiff_t>(off), static_cast<ptrdiff_t>(len));
        });
    } else if (name == "glUnmapBuffer" || name == "glUnmapBufferARB") {
        va = rt.RegisterThunk("gl_" + name, [fn](ThunkContext& ctx) {
            auto& gmem = GuestMemory::Instance();
            uint32_t target = ctx.ArgU32(0);
            uint32_t buf_id = (target == 0x8893) ? GLGetInt(0x8895) : GLGetInt(0x8894);
            auto mit = g_mapped_buffers.find(buf_id);
            if (mit != g_mapped_buffers.end()) {
                if (mit->second.mapped &&
                    !(mit->second.explicit_flush && mit->second.flushed_any) &&
                    mit->second.guest_va && mit->second.host_ptr && mit->second.length > 0) {
                    std::memcpy(mit->second.host_ptr, gmem.GuestToHost(mit->second.guest_va), mit->second.length);
                }
                mit->second.mapped = false;
                mit->second.host_ptr = nullptr;
                mit->second.length = 0;
            }
            uint8_t r = reinterpret_cast<uint8_t(*)(uint32_t)>(fn)(target);
            ctx.ReturnU32(r);
        });
    }
    // Vertex arrays & Draws (offset if VBO/IBO bound, else GuestToHost!)
    else if (name == "glVertexAttribPointer" || name == "glVertexAttribPointerARB") {
        va = rt.RegisterThunk("gl_" + name, [fn](ThunkContext& ctx) {
            uint32_t raw_ptr = ctx.ArgU32(5);
            const void* ptr = (GLGetInt(0x8894) != 0)
                                  ? reinterpret_cast<const void*>(static_cast<uintptr_t>(raw_ptr))
                                  : (raw_ptr ? GuestMemory::Instance().GuestToHost(raw_ptr) : nullptr);
            reinterpret_cast<void(*)(uint32_t, int32_t, uint32_t, uint8_t, int32_t, const void*)>(fn)(
                ctx.ArgU32(0), ctx.ArgI32(1), ctx.ArgU32(2), static_cast<uint8_t>(ctx.ArgU32(3)),
                ctx.ArgI32(4), ptr);
        });
    } else if (name == "glDrawElements") {
        va = rt.RegisterThunk("gl_" + name, [fn](ThunkContext& ctx) {
            uint32_t raw_idx = ctx.ArgU32(3);
            const void* idx = (GLGetInt(0x8895) != 0)
                                  ? reinterpret_cast<const void*>(static_cast<uintptr_t>(raw_idx))
                                  : (raw_idx ? GuestMemory::Instance().GuestToHost(raw_idx) : nullptr);
            reinterpret_cast<void(*)(uint32_t, int32_t, uint32_t, const void*)>(fn)(
                ctx.ArgU32(0), ctx.ArgI32(1), ctx.ArgU32(2), idx);
        });
    } else if (name == "glDrawRangeElements") {
        va = rt.RegisterThunk("gl_" + name, [fn](ThunkContext& ctx) {
            uint32_t raw_idx = ctx.ArgU32(5);
            const void* idx = (GLGetInt(0x8895) != 0)
                                  ? reinterpret_cast<const void*>(static_cast<uintptr_t>(raw_idx))
                                  : (raw_idx ? GuestMemory::Instance().GuestToHost(raw_idx) : nullptr);
            reinterpret_cast<void(*)(uint32_t, uint32_t, uint32_t, int32_t, uint32_t, const void*)>(fn)(
                ctx.ArgU32(0), ctx.ArgU32(1), ctx.ArgU32(2), ctx.ArgI32(3), ctx.ArgU32(4), idx);
        });
    }
    // Textures & Blit
    else if (name == "glTexImage2D") {
        va = rt.RegisterThunk("gl_" + name, [fn](ThunkContext& ctx) {
            reinterpret_cast<void(*)(uint32_t, int32_t, int32_t, int32_t, int32_t, int32_t, uint32_t, uint32_t, const void*)>(fn)(
                ctx.ArgU32(0), ctx.ArgI32(1), ctx.ArgI32(2), ctx.ArgI32(3), ctx.ArgI32(4),
                ctx.ArgI32(5), ctx.ArgU32(6), ctx.ArgU32(7), ctx.ArgHostPtr(8));
        });
    } else if (name == "glTexSubImage2D") {
        va = rt.RegisterThunk("gl_" + name, [fn](ThunkContext& ctx) {
            reinterpret_cast<void(*)(uint32_t, int32_t, int32_t, int32_t, int32_t, int32_t, uint32_t, uint32_t, const void*)>(fn)(
                ctx.ArgU32(0), ctx.ArgI32(1), ctx.ArgI32(2), ctx.ArgI32(3), ctx.ArgI32(4),
                ctx.ArgI32(5), ctx.ArgU32(6), ctx.ArgU32(7), ctx.ArgHostPtr(8));
        });
    } else if (name == "glCompressedTexImage2D") {
        va = rt.RegisterThunk("gl_" + name, [fn](ThunkContext& ctx) {
            reinterpret_cast<void(*)(uint32_t, int32_t, uint32_t, int32_t, int32_t, int32_t, int32_t, const void*)>(fn)(
                ctx.ArgU32(0), ctx.ArgI32(1), ctx.ArgU32(2), ctx.ArgI32(3), ctx.ArgI32(4),
                ctx.ArgI32(5), ctx.ArgI32(6), ctx.ArgHostPtr(7));
        });
    } else if (name == "glBlitFramebufferEXT") {
        va = rt.RegisterThunk("gl_" + name, [fn](ThunkContext& ctx) {
            reinterpret_cast<void(*)(int32_t, int32_t, int32_t, int32_t, int32_t, int32_t, int32_t, int32_t, uint32_t, uint32_t)>(fn)(
                ctx.ArgI32(0), ctx.ArgI32(1), ctx.ArgI32(2), ctx.ArgI32(3),
                ctx.ArgI32(4), ctx.ArgI32(5), ctx.ArgI32(6), ctx.ArgI32(7),
                ctx.ArgU32(8), ctx.ArgU32(9));
        });
    } else {
        std::fprintf(stderr, "[sdl_metal] WARNING: Missing GL thunk signature for '%s'\n", name.c_str());
        va = 0;
    }

    g_gl_proc_cache[name] = va;
    return va;
}

} // namespace

void RegisterSdlAndMetalThunks(CpuRuntime& rt) {
    EnsureVideoStructs();

    rt.RegisterThunk("_SDL_Init", [](ThunkContext& ctx) {
        uint32_t flags = ctx.ArgU32(0);
        if ((flags & 0x00000200u) != 0) { // SDL_INIT_JOYSTICK
            flags |= 0x00002000u;        // SDL_INIT_GAMECONTROLLER
        }
        ctx.ReturnI32(SDL_Init(flags));
    });
    rt.RegisterThunk("_SDL_WasInit", [](ThunkContext& ctx) {
        ctx.ReturnU32(SDL_WasInit(ctx.ArgU32(0)));
    });
    rt.RegisterThunk("_SDL_Quit", [](ThunkContext&) {
        // Quit audio and video cleanly, skipping SDL_INIT_JOYSTICK / GAMECONTROLLER
        // teardown to avoid a macOS 27 Rosetta 2 SIGILL crash in DARWIN_JoystickQuit ->
        // IOHIDManagerUnscheduleFromRunLoop ("CF objects must have a non-zero isa").
        // The OS reclaims HID handles immediately on process exit.
        SDL_QuitSubSystem(0x00000030u); // SDL_INIT_AUDIO | SDL_INIT_VIDEO
    });
    rt.RegisterThunk("_SDL_GetError", [](ThunkContext& ctx) {
        const char* s = SDL_GetError();
        ctx.ReturnU32(GuestMemory::Instance().AllocString(s ? s : ""));
    });
    rt.RegisterThunk("_SDL_GetTicks", [](ThunkContext& ctx) {
        ctx.ReturnU32(SDL_GetTicks());
    });
    rt.RegisterThunk("_SDL_Delay", [](ThunkContext& ctx) {
        SDL_Delay(ctx.ArgU32(0));
    });
    rt.RegisterThunk("_SDL_ShowCursor", [](ThunkContext& ctx) {
        ctx.ReturnI32(SDL_ShowCursor(ctx.ArgI32(0)));
    });
    rt.RegisterThunk("_SDL_EnableUNICODE", [](ThunkContext& ctx) {
        int prev = g_unicode_enabled ? 1 : 0;
        int mode = ctx.ArgI32(0);
        if (mode >= 0) g_unicode_enabled = (mode != 0);
        ctx.ReturnI32(prev);
    });
    rt.RegisterThunk("_SDL_WM_SetCaption", [](ThunkContext& ctx) {
        std::string title = ctx.ArgString(0);
        if (!title.empty()) g_window_title = title;
        if (g_sdl_window) SDL_SetWindowTitle(g_sdl_window, g_window_title.c_str());
    });
    rt.RegisterThunk("_SDL_GetAppState", [](ThunkContext& ctx) {
        ctx.ReturnU32(0x07u); // APPMOUSEFOCUS | APPINPUTFOCUS | APPACTIVE
    });
    rt.RegisterThunk("_SDL_GetMouseState", [](ThunkContext& ctx) {
        auto& gmem = GuestMemory::Instance();
        int wx = 0, wy = 0;
        uint32_t btn = SDL_GetMouseState(&wx, &wy);
        uint16_t gx = 0, gy = 0;
        ScaleMouseToGame(wx, wy, gx, gy);
        if (uint32_t xva = ctx.ArgU32(0)) gmem.Write<int32_t>(xva, gx);
        if (uint32_t yva = ctx.ArgU32(1)) gmem.Write<int32_t>(yva, gy);
        ctx.ReturnU32(btn);
    });
    rt.RegisterThunk("_SDL_GetKeyName", [](ThunkContext& ctx) {
        const char* s = SDL_GetKeyName(ctx.ArgI32(0));
        ctx.ReturnU32(GuestMemory::Instance().AllocString(s ? s : "unknown"));
    });

    rt.RegisterThunk("_SDL_ListModes", [](ThunkContext& ctx) {
        EnsureVideoStructs();
        ctx.ReturnU32(g_guest_modes_va);
    });
    rt.RegisterThunk("_SDL_GetVideoInfo", [](ThunkContext& ctx) {
        auto& gmem = GuestMemory::Instance();
        EnsureVideoStructs();
        SDL_DisplayMode dm{};
        int cw = 1920, ch = 1080;
        if (SDL_GetCurrentDisplayMode(0, &dm) == 0 && dm.w > 0 && dm.h > 0) {
            cw = dm.w;
            ch = dm.h;
        }
        gmem.Write<uint32_t>(g_guest_vinfo_va + 0, 0x03u); // hw_available | wm_available
        gmem.Write<uint32_t>(g_guest_vinfo_va + 4, 524288u);
        gmem.Write<uint32_t>(g_guest_vinfo_va + 8, g_guest_pfmt_va);
        gmem.Write<int32_t>(g_guest_vinfo_va + 12, cw);
        gmem.Write<int32_t>(g_guest_vinfo_va + 16, ch);
        ctx.ReturnU32(g_guest_vinfo_va);
    });
    rt.RegisterThunk("_SDL_GL_LoadLibrary", [](ThunkContext& ctx) {
        ctx.ReturnI32(0);
    });
    rt.RegisterThunk("_SDL_GL_SetAttribute", [](ThunkContext& ctx) {
        ctx.ReturnI32(0);
    });
    rt.RegisterThunk("_SDL_SetVideoMode", [](ThunkContext& ctx) {
        auto& gmem = GuestMemory::Instance();
        EnsureVideoStructs();
        int reqW = ctx.ArgI32(0);
        int reqH = ctx.ArgI32(1);
        uint32_t sdl1Flags = ctx.ArgU32(3);
        if (reqW <= 0) reqW = 1280;
        if (reqH <= 0) reqH = 720;

        bool fullscreen = (sdl1Flags & 0x80000000u) != 0; // SDL_FULLSCREEN
        if (!g_sdl_window) {
            uint32_t wflags = kSDL2_WINDOW_METAL | kSDL2_WINDOW_ALLOW_HIGHDPI | kSDL2_WINDOW_SHOWN | kSDL2_WINDOW_RESIZABLE;
            if (fullscreen) wflags |= kSDL2_WINDOW_FULLSCREEN_DESKTOP;
            g_sdl_window = SDL_CreateWindow(g_window_title.c_str(),
                                            kSDL2_WINDOWPOS_CENTERED, kSDL2_WINDOWPOS_CENTERED,
                                            reqW, reqH, wflags);
            if (!g_sdl_window) {
                std::fprintf(stderr, "[sdl_metal] SDL_CreateWindow failed: %s\n", SDL_GetError());
                ctx.ReturnU32(0);
                return;
            }
            g_metal_view = SDL_Metal_CreateView(g_sdl_window);
            CAMetalLayer* layer = (__bridge CAMetalLayer*)SDL_Metal_GetLayer(g_metal_view);
            if (layer) {
                layer.contentsScale = [[NSScreen mainScreen] backingScaleFactor];
            }
            shank2_metal::InitMetalContext(g_sdl_window, layer);
        }

        int drawW = reqW, drawH = reqH;
        SDL_Metal_GetDrawableSize(g_sdl_window, &drawW, &drawH);
        auto& mc = shank2_metal::GetMetalContext();
        mc.gameWinW = static_cast<uint32_t>(reqW);
        mc.gameWinH = static_cast<uint32_t>(reqH);
        mc.viewportW = reqW;
        mc.viewportH = reqH;
        mc.scissorW = reqW;
        mc.scissorH = reqH;
        shank2_metal::ResizeMetalDrawable(static_cast<uint32_t>(drawW), static_cast<uint32_t>(drawH));

        std::fprintf(stderr, "[sdl_metal] SetVideoMode(%dx%d, flags=0x%x) -> Metal drawable %dx%d\n",
                     reqW, reqH, sdl1Flags, drawW, drawH);

        gmem.Write<uint32_t>(g_guest_surface_va + 0, 0x40000010u);
        gmem.Write<uint32_t>(g_guest_surface_va + 4, g_guest_pfmt_va);
        gmem.Write<int32_t>(g_guest_surface_va + 8, reqW);
        gmem.Write<int32_t>(g_guest_surface_va + 12, reqH);
        gmem.Write<uint16_t>(g_guest_surface_va + 16, static_cast<uint16_t>(reqW * 4));
        ctx.ReturnU32(g_guest_surface_va);
    });
    rt.RegisterThunk("_SDL_GL_SwapBuffers", [](ThunkContext&) {
        g_events_pumped_this_frame = false;
        @autoreleasepool {
            shank2_metal::PresentMetalFrame();
        }
    });
    rt.RegisterThunk("_SDL_GL_GetProcAddress", [](ThunkContext& ctx) {
        std::string name = ctx.ArgString(0);
        uint32_t p = CreateGLThunk(name);
        ctx.ReturnU32(p);
    });

    // Event polling: SDL2 -> 32-bit SDL 1.2 SDL_Event
    rt.RegisterThunk("_SDL_PollEvent", [](ThunkContext& ctx) {
        auto& gmem = GuestMemory::Instance();
        uint32_t ev_va = ctx.ArgU32(0);
        auto nextEvent = [](SDL_Event& ev) -> bool {
            if (SDL_PeepEvents(&ev, 1, 2 /*SDL_GETEVENT*/, 0, 0xFFFFFFFFu) > 0) return true;
            uint32_t now = SDL_GetTicks();
            if (!g_events_pumped_this_frame || (now - g_last_pump_ticks) >= 4u) {
                @autoreleasepool {
                    SDL_PumpEvents();
                }
                g_events_pumped_this_frame = true;
                g_last_pump_ticks = now;
                return SDL_PeepEvents(&ev, 1, 2 /*SDL_GETEVENT*/, 0, 0xFFFFFFFFu) > 0;
            }
            return false;
        };
        SDL_Event ev2{};
        while (nextEvent(ev2)) {
            if (ev2.type == kSDL2_WINDOWEVENT) {
                uint8_t wev = ev2.padding[12];
                if ((wev == kSDL2_WINDOWEVENT_RESIZED || wev == kSDL2_WINDOWEVENT_SIZE_CHANGED) && g_sdl_window) {
                    int dw = 0, dh = 0;
                    SDL_Metal_GetDrawableSize(g_sdl_window, &dw, &dh);
                    auto& mc = shank2_metal::GetMetalContext();
                    if (dw > 0 && dh > 0 && (static_cast<uint32_t>(dw) != mc.actualWinW || static_cast<uint32_t>(dh) != mc.actualWinH)) {
                        shank2_metal::ResizeMetalDrawable(static_cast<uint32_t>(dw), static_cast<uint32_t>(dh));
                    }
                }
                continue;
            }
            if (!ev_va) { ctx.ReturnI32(1); return; }
            std::memset(gmem.GuestToHost(ev_va), 0, 32);

            if (ev2.type == kSDL2_QUIT) {
                gmem.Write<uint8_t>(ev_va + 0, 12); // SDL_QUIT
                ctx.ReturnI32(1);
                return;
            } else if (ev2.type == kSDL2_KEYDOWN || ev2.type == kSDL2_KEYUP) {
                uint8_t state = (ev2.type == kSDL2_KEYDOWN) ? 1 : 0;
                int32_t sym2 = 0;
                uint16_t mod2 = 0;
                std::memcpy(&sym2, ev2.padding + 20, 4); // SDL_KeyboardEvent.keysym.sym at +20 in SDL2
                std::memcpy(&mod2, ev2.padding + 24, 2); // SDL_KeyboardEvent.keysym.mod at +24 in SDL2
                int32_t sym1 = MapSDL2KeyToSDL1(sym2);
                uint16_t mod1 = MapSDL2ModToSDL1(mod2);
                gmem.Write<uint8_t>(ev_va + 0, state ? 2 : 3); // SDL_KEYDOWN / SDL_KEYUP
                gmem.Write<uint8_t>(ev_va + 2, state);
                gmem.Write<uint8_t>(ev_va + 4, ev2.padding[16]); // scancode
                gmem.Write<int32_t>(ev_va + 8, sym1);
                gmem.Write<uint16_t>(ev_va + 12, mod1);
                if (g_unicode_enabled && sym1 > 0 && sym1 < 128) {
                    gmem.Write<uint16_t>(ev_va + 14, static_cast<uint16_t>(sym1));
                }
                ctx.ReturnI32(1);
                return;
            } else if (ev2.type == kSDL2_MOUSEMOTION) {
                uint32_t state2 = 0;
                int32_t x2 = 0, y2 = 0, xrel2 = 0, yrel2 = 0;
                std::memcpy(&state2, ev2.padding + 16, 4);
                std::memcpy(&x2, ev2.padding + 20, 4);
                std::memcpy(&y2, ev2.padding + 24, 4);
                std::memcpy(&xrel2, ev2.padding + 28, 4);
                std::memcpy(&yrel2, ev2.padding + 32, 4);
                uint16_t gx = 0, gy = 0;
                ScaleMouseToGame(x2, y2, gx, gy);
                gmem.Write<uint8_t>(ev_va + 0, 4); // SDL_MOUSEMOTION
                gmem.Write<uint8_t>(ev_va + 2, static_cast<uint8_t>(state2 & 0xFF));
                gmem.Write<uint16_t>(ev_va + 4, gx);
                gmem.Write<uint16_t>(ev_va + 6, gy);
                gmem.Write<int16_t>(ev_va + 8, static_cast<int16_t>(xrel2));
                gmem.Write<int16_t>(ev_va + 10, static_cast<int16_t>(yrel2));
                ctx.ReturnI32(1);
                return;
            } else if (ev2.type == kSDL2_MOUSEBUTTONDOWN || ev2.type == kSDL2_MOUSEBUTTONUP) {
                uint8_t btn = ev2.padding[16];
                uint8_t state = ev2.padding[17];
                int32_t x2 = 0, y2 = 0;
                std::memcpy(&x2, ev2.padding + 20, 4);
                std::memcpy(&y2, ev2.padding + 24, 4);
                uint16_t gx = 0, gy = 0;
                ScaleMouseToGame(x2, y2, gx, gy);
                gmem.Write<uint8_t>(ev_va + 0, state ? 5 : 6);
                gmem.Write<uint8_t>(ev_va + 2, btn);
                gmem.Write<uint8_t>(ev_va + 3, state);
                gmem.Write<uint16_t>(ev_va + 4, gx);
                gmem.Write<uint16_t>(ev_va + 6, gy);
                ctx.ReturnI32(1);
                return;
            } else if (ev2.type == kSDL2_MOUSEWHEEL) {
                int32_t wy = 0;
                std::memcpy(&wy, ev2.padding + 20, 4);
                if (wy != 0) {
                    int mx = 0, my = 0;
                    SDL_GetMouseState(&mx, &my);
                    uint16_t gx = 0, gy = 0;
                    ScaleMouseToGame(mx, my, gx, gy);
                    gmem.Write<uint8_t>(ev_va + 0, 5); // MOUSEBUTTONDOWN
                    gmem.Write<uint8_t>(ev_va + 2, (wy > 0) ? 4 : 5);
                    gmem.Write<uint8_t>(ev_va + 3, 1);
                    gmem.Write<uint16_t>(ev_va + 4, gx);
                    gmem.Write<uint16_t>(ev_va + 6, gy);
                    ctx.ReturnI32(1);
                    return;
                }
            } else if (ev2.type == kSDL2_JOYAXISMOTION) {
                uint8_t axis = ev2.padding[16];
                int16_t val = 0;
                std::memcpy(&val, ev2.padding + 20, 2);
                gmem.Write<uint8_t>(ev_va + 0, 7);
                gmem.Write<uint8_t>(ev_va + 1, ev2.padding[12]);
                gmem.Write<uint8_t>(ev_va + 2, axis);
                gmem.Write<int16_t>(ev_va + 4, val);
                ctx.ReturnI32(1);
                return;
            } else if (ev2.type == kSDL2_JOYHATMOTION) {
                gmem.Write<uint8_t>(ev_va + 0, 9);
                gmem.Write<uint8_t>(ev_va + 1, ev2.padding[12]);
                gmem.Write<uint8_t>(ev_va + 2, ev2.padding[16]);
                gmem.Write<uint8_t>(ev_va + 3, ev2.padding[17]);
                ctx.ReturnI32(1);
                return;
            } else if (ev2.type == kSDL2_JOYBUTTONDOWN || ev2.type == kSDL2_JOYBUTTONUP) {
                uint8_t state = ev2.padding[17];
                gmem.Write<uint8_t>(ev_va + 0, state ? 10 : 11);
                gmem.Write<uint8_t>(ev_va + 1, ev2.padding[12]);
                gmem.Write<uint8_t>(ev_va + 2, ev2.padding[16]);
                gmem.Write<uint8_t>(ev_va + 3, state);
                ctx.ReturnI32(1);
                return;
            }
        }
        ctx.ReturnI32(0);
    });
    rt.RegisterThunk("_SDL_PushEvent", [](ThunkContext& ctx) {
        ctx.ReturnI32(0);
    });

    // Joystick / GameController (map all SDL2 GameControllers onto Shank 1's native Xbox360 6-axis, 15-button layout)
    rt.RegisterThunk("_SDL_NumJoysticks", [](ThunkContext& ctx) { ctx.ReturnI32(SDL_NumJoysticks()); });
    rt.RegisterThunk("_SDL_JoystickEventState", [](ThunkContext& ctx) {
        int st = ctx.ArgI32(0);
        SDL_GameControllerEventState(st);
        ctx.ReturnI32(SDL_JoystickEventState(st));
    });
    rt.RegisterThunk("_SDL_JoystickUpdate", [](ThunkContext&) { SDL_GameControllerUpdate(); });
    rt.RegisterThunk("_SDL_JoystickOpen", [](ThunkContext& ctx) {
        int idx = ctx.ArgI32(0);
        GuestJoystickEntry entry{};
        entry.device_index = idx;
        if (SDL_IsGameController(idx)) {
            entry.gc = SDL_GameControllerOpen(idx);
            if (entry.gc) {
                entry.joy = SDL_GameControllerGetJoystick(entry.gc);
            }
        }
        if (!entry.gc) {
            entry.joy = SDL_JoystickOpen(idx);
        }
        if (!entry.gc && !entry.joy) {
            ctx.ReturnU32(0);
            return;
        }
        if (entry.gc) {
            const char* name = SDL_GameControllerName(entry.gc);
            std::fprintf(stderr,
                         "[sdl_metal] Opened GameController[%d] '%s' -> virtual Xbox360 (6 axes, 15 buttons)\n",
                         idx, name ? name : "Controller");
        }
        std::lock_guard<std::mutex> lk(g_joy_mutex);
        uint32_t id = g_next_joy_id++;
        g_joysticks[id] = entry;
        ctx.ReturnU32(id);
    });
    rt.RegisterThunk("_SDL_JoystickClose", [](ThunkContext& ctx) {
        uint32_t id = ctx.ArgU32(0);
        GuestJoystickEntry entry{};
        {
            std::lock_guard<std::mutex> lk(g_joy_mutex);
            auto it = g_joysticks.find(id);
            if (it == g_joysticks.end()) return;
            entry = it->second;
            g_joysticks.erase(it);
        }
        if (entry.gc) SDL_GameControllerClose(entry.gc);
        else if (entry.joy) SDL_JoystickClose(entry.joy);
    });
    rt.RegisterThunk("_SDL_JoystickName", [](ThunkContext& ctx) {
        int idx = ctx.ArgI32(0);
        bool is_gc = (idx >= 0 && SDL_IsGameController(idx) != 0);
        const char* s = nullptr;
        if (idx >= 0) {
            s = is_gc ? SDL_GameControllerNameForIndex(idx) : SDL_JoystickNameForIndex(idx);
        }
        if (!s) {
            GuestJoystickEntry entry{};
            if (GetJoystickEntry(static_cast<uint32_t>(idx), entry)) {
                if (entry.gc) {
                    is_gc = true;
                    s = SDL_GameControllerName(entry.gc);
                } else if (entry.joy) {
                    s = SDL_JoystickName(entry.joy);
                }
            }
        }
        if (!s) s = "Controller";
        // Avoid tripping Shank 1's hardcoded raw PS3 controller branch when handled by SDL_GameController.
        if (is_gc && std::strcmp(s, "PLAYSTATION(R)3 Controller") == 0) {
            s = "GameController";
        }
        ctx.ReturnU32(GuestMemory::Instance().AllocString(s));
    });
    rt.RegisterThunk("_SDL_JoystickNumAxes", [](ThunkContext& ctx) {
        GuestJoystickEntry entry{};
        if (!GetJoystickEntry(ctx.ArgU32(0), entry)) { ctx.ReturnI32(0); return; }
        ctx.ReturnI32(entry.gc ? 6 : (entry.joy ? SDL_JoystickNumAxes(entry.joy) : 0));
    });
    rt.RegisterThunk("_SDL_JoystickNumButtons", [](ThunkContext& ctx) {
        GuestJoystickEntry entry{};
        if (!GetJoystickEntry(ctx.ArgU32(0), entry)) { ctx.ReturnI32(0); return; }
        ctx.ReturnI32(entry.gc ? 15 : (entry.joy ? SDL_JoystickNumButtons(entry.joy) : 0));
    });
    rt.RegisterThunk("_SDL_JoystickNumHats", [](ThunkContext& ctx) {
        GuestJoystickEntry entry{};
        if (!GetJoystickEntry(ctx.ArgU32(0), entry)) { ctx.ReturnI32(0); return; }
        ctx.ReturnI32(entry.gc ? 0 : (entry.joy ? SDL_JoystickNumHats(entry.joy) : 0));
    });
    rt.RegisterThunk("_SDL_JoystickNumBalls", [](ThunkContext& ctx) {
        GuestJoystickEntry entry{};
        if (!GetJoystickEntry(ctx.ArgU32(0), entry)) { ctx.ReturnI32(0); return; }
        ctx.ReturnI32(entry.gc ? 0 : (entry.joy ? SDL_JoystickNumBalls(entry.joy) : 0));
    });
    rt.RegisterThunk("_SDL_JoystickGetAxis", [](ThunkContext& ctx) {
        GuestJoystickEntry entry{};
        if (!GetJoystickEntry(ctx.ArgU32(0), entry)) { ctx.ReturnI32(0); return; }
        int axis = ctx.ArgI32(1);
        if (entry.gc) {
            if (axis >= 0 && axis <= 3) {
                ctx.ReturnI32(SDL_GameControllerGetAxis(entry.gc, axis));
            } else if (axis == 4 || axis == 5) {
                int v = SDL_GameControllerGetAxis(entry.gc, axis);
                ctx.ReturnI32(std::clamp(v * 2 - 32768, -32768, 32767));
            } else {
                ctx.ReturnI32(0);
            }
            return;
        }
        ctx.ReturnI32(entry.joy ? SDL_JoystickGetAxis(entry.joy, axis) : 0);
    });
    rt.RegisterThunk("_SDL_JoystickGetButton", [](ThunkContext& ctx) {
        GuestJoystickEntry entry{};
        if (!GetJoystickEntry(ctx.ArgU32(0), entry)) { ctx.ReturnU32(0); return; }
        int btn = ctx.ArgI32(1);
        if (entry.gc) {
            static constexpr int kBtnMap[15] = { 11, 12, 13, 14, 6, 4, 7, 8, 9, 10, 5, 0, 1, 2, 3 };
            ctx.ReturnU32((btn >= 0 && btn < 15) ? SDL_GameControllerGetButton(entry.gc, kBtnMap[btn]) : 0u);
            return;
        }
        ctx.ReturnU32(entry.joy ? SDL_JoystickGetButton(entry.joy, btn) : 0u);
    });
    rt.RegisterThunk("_SDL_JoystickGetHat", [](ThunkContext& ctx) {
        GuestJoystickEntry entry{};
        if (!GetJoystickEntry(ctx.ArgU32(0), entry)) { ctx.ReturnU32(0); return; }
        ctx.ReturnU32(entry.gc ? 0u : (entry.joy ? SDL_JoystickGetHat(entry.joy, ctx.ArgI32(1)) : 0u));
    });
}

} // namespace shank1
