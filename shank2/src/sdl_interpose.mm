#include "metal_state.h"

#import <AppKit/AppKit.h>
#import <CoreGraphics/CoreGraphics.h>
#import <QuartzCore/CAMetalLayer.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <stdint.h>
#include <dlfcn.h>
#include <libkern/OSCacheControl.h>
#include <mach/mach.h>
#include <mach/mach_vm.h>
#include <unistd.h>

extern "C" {

typedef struct SDL_Window SDL_Window;
typedef void* SDL_GLContext;
typedef void* SDL_MetalView;

// SDL2 window flags
static constexpr uint32_t kSDL_WINDOW_FULLSCREEN         = 0x00000001u;
static constexpr uint32_t kSDL_WINDOW_OPENGL             = 0x00000002u;
static constexpr uint32_t kSDL_WINDOW_FULLSCREEN_DESKTOP = 0x00001001u;
static constexpr uint32_t kSDL_WINDOW_ALLOW_HIGHDPI      = 0x00002000u;
static constexpr uint32_t kSDL_WINDOW_METAL              = 0x20000000u;

// SDL2 event types
static constexpr uint32_t kSDL_MOUSEMOTION     = 0x400u;
static constexpr uint32_t kSDL_MOUSEBUTTONDOWN = 0x401u;
static constexpr uint32_t kSDL_MOUSEBUTTONUP   = 0x402u;

SDL_Window* SDL_CreateWindow(const char* title, int x, int y, int w, int h, uint32_t flags);
void SDL_SetWindowSize(SDL_Window* window, int w, int h);
void SDL_GetWindowSize(SDL_Window* window, int* w, int* h);
int SDL_SetWindowFullscreen(SDL_Window* window, uint32_t flags);
int SDL_GL_SetAttribute(int attr, int value);
SDL_GLContext SDL_GL_CreateContext(SDL_Window* window);
int SDL_GL_SetSwapInterval(int interval);
void SDL_GL_SwapWindow(SDL_Window* window);
void* SDL_GL_GetProcAddress(const char* proc);
int SDL_PollEvent(void* event);
SDL_MetalView SDL_Metal_CreateView(SDL_Window* window);
void* SDL_Metal_GetLayer(SDL_MetalView view);
void SDL_Metal_GetDrawableSize(SDL_Window* window, int* w, int* h);

static void SyncMetalLayerSize(SDL_Window* win) {
    auto& ctx = shank2_metal::GetMetalContext();
    if (!win || !ctx.metalLayer) return;

    int winW = 0, winH = 0;
    SDL_GetWindowSize(win, &winW, &winH);
    if (winW > 0 && winH > 0) {
        ctx.actualWinW = (uint32_t)winW;
        ctx.actualWinH = (uint32_t)winH;
    }

    int dw = 0, dh = 0;
    SDL_Metal_GetDrawableSize(win, &dw, &dh);

    CGFloat scale = 1.0;
    CGDisplayModeRef dmode = CGDisplayCopyDisplayMode(CGMainDisplayID());
    if (dmode) {
        size_t pw = CGDisplayModeGetPixelWidth(dmode);
        size_t lw = CGDisplayModeGetWidth(dmode);
        if (lw > 0 && pw > lw) {
            scale = (CGFloat)pw / (CGFloat)lw;
        }
        CGDisplayModeRelease(dmode);
    }
    if ([NSThread isMainThread]) {
        NSScreen* scr = [NSScreen mainScreen];
        if (scr && scr.backingScaleFactor > scale) scale = scr.backingScaleFactor;
    }
    if (scale < 1.0) scale = 1.0;

    int targetW = std::max(dw, (int)std::llround((double)winW * scale));
    int targetH = std::max(dh, (int)std::llround((double)winH * scale));
    targetW = std::max(targetW, (int)ctx.gameWinW);
    targetH = std::max(targetH, (int)ctx.gameWinH);

    ctx.metalLayer.contentsScale = scale;
    shank2_metal::ResizeMetalDrawable((uint32_t)targetW, (uint32_t)targetH);

    if (ctx.debugLog) {
        fprintf(stderr, "[Shank2Metal] SyncMetalLayerSize: game=%ux%u win=%dx%d scale=%.1f drawable=%dx%d\n",
                ctx.gameWinW, ctx.gameWinH, winW, winH, scale, targetW, targetH);
    }
}

static uint32_t AdjustWindowFlags(uint32_t flags) {
    uint32_t newFlags = (flags & ~kSDL_WINDOW_OPENGL) | kSDL_WINDOW_METAL | kSDL_WINDOW_ALLOW_HIGHDPI;
    if (newFlags & kSDL_WINDOW_FULLSCREEN) {
        newFlags |= kSDL_WINDOW_FULLSCREEN_DESKTOP;
    }
    return newFlags;
}

static SDL_Window* hook_SDL_CreateWindow(const char* title, int x, int y, int w, int h, uint32_t flags) {
    auto& ctx = shank2_metal::GetMetalContext();
    if (w > 0 && h > 0) {
        ctx.gameWinW = (uint32_t)w;
        ctx.gameWinH = (uint32_t)h;
    }
    uint32_t newFlags = AdjustWindowFlags(flags);
    SDL_Window* win = SDL_CreateWindow(title, x, y, w, h, newFlags);
    if (win) {
        SDL_MetalView view = SDL_Metal_CreateView(win);
        void* rawLayer = SDL_Metal_GetLayer(view);
        CAMetalLayer* layer = (__bridge CAMetalLayer*)rawLayer;
        ctx.sdlMetalView = view;
        shank2_metal::InitMetalContext(win, layer);
        SyncMetalLayerSize(win);
    }
    return win;
}

static void hook_SDL_SetWindowSize(SDL_Window* window, int w, int h) {
    auto& ctx = shank2_metal::GetMetalContext();
    if (w > 0 && h > 0) {
        ctx.gameWinW = (uint32_t)w;
        ctx.gameWinH = (uint32_t)h;
    }
    SDL_SetWindowSize(window, w, h);
    SyncMetalLayerSize(window);
}

static int hook_SDL_SetWindowFullscreen(SDL_Window* window, uint32_t flags) {
    uint32_t newFlags = flags;
    if (newFlags & kSDL_WINDOW_FULLSCREEN) {
        newFlags |= kSDL_WINDOW_FULLSCREEN_DESKTOP;
    }
    int rc = SDL_SetWindowFullscreen(window, newFlags);
    SyncMetalLayerSize(window);
    return rc;
}

static int hook_SDL_PollEvent(void* event) {
    int rc = SDL_PollEvent(event);
    if (rc != 0 && event) {
        auto& ctx = shank2_metal::GetMetalContext();
        if (ctx.actualWinW > 0 && ctx.actualWinH > 0 &&
            (ctx.actualWinW != ctx.gameWinW || ctx.actualWinH != ctx.gameWinH)) {
            uint32_t type = *reinterpret_cast<const uint32_t*>(event);
            if (type == kSDL_MOUSEMOTION || type == kSDL_MOUSEBUTTONDOWN || type == kSDL_MOUSEBUTTONUP) {
                int32_t* xy = reinterpret_cast<int32_t*>(static_cast<uint8_t*>(event) + 20);
                xy[0] = (int32_t)std::llround((double)xy[0] * (double)ctx.gameWinW / (double)ctx.actualWinW);
                xy[1] = (int32_t)std::llround((double)xy[1] * (double)ctx.gameWinH / (double)ctx.actualWinH);
                if (type == kSDL_MOUSEMOTION) {
                    int32_t* rel = reinterpret_cast<int32_t*>(static_cast<uint8_t*>(event) + 28);
                    rel[0] = (int32_t)std::llround((double)rel[0] * (double)ctx.gameWinW / (double)ctx.actualWinW);
                    rel[1] = (int32_t)std::llround((double)rel[1] * (double)ctx.gameWinH / (double)ctx.actualWinH);
                }
            }
        }
    }
    return rc;
}

__attribute__((constructor))
static void PatchShank2ControllerYAxis(void) {
    // Klei's 64-bit macOS SDLController::ProcessInput already uses SDL2 Y polarity
    // (-32768 = UP, +32767 = DOWN) for menu events, but SDLController::GetValue
    // (used for in-game analog aiming/movement) forgot to flip sThumbLY (case 1)
    // and sThumbRY (case 3). Fix those two branch opcodes in memory only.
    void* sym = dlsym(RTLD_MAIN_ONLY,
                      "_ZNK5Input13SDLController8GetValueEPKNS_16ControllerButtonERKNS0_12XINPUT_STATEE");
    if (!sym) return;

    uint8_t* p = static_cast<uint8_t*>(sym);
    static const uint8_t kCase1Load[4] = {0x0f, 0xbf, 0x4a, 0x06}; // movswl 0x6(%rdx), %ecx
    static const uint8_t kCase1Cmp[5]  = {0x83, 0xf8, 0x01, 0x75, 0x34}; // cmpl $1, %eax; jne +0x34
    static const uint8_t kCase3Load[4] = {0x0f, 0xbf, 0x4a, 0x0a}; // movswl 0xa(%rdx), %ecx
    static const uint8_t kCase3Cmp[5]  = {0x83, 0xf8, 0x01, 0x74, 0x07}; // cmpl $1, %eax; je +0x07

    if (std::memcmp(p + 0x67, kCase1Load, 4) != 0 ||
        std::memcmp(p + 0x7a, kCase1Cmp,  5) != 0 ||
        std::memcmp(p + 0x9b, kCase3Load, 4) != 0 ||
        std::memcmp(p + 0xae, kCase3Cmp,  5) != 0) {
        return;
    }

    uintptr_t pageSize = static_cast<uintptr_t>(getpagesize());
    mach_vm_address_t pageStart = reinterpret_cast<uintptr_t>(p + 0x67) & ~(pageSize - 1);
    mach_vm_address_t pageEnd = (reinterpret_cast<uintptr_t>(p + 0xb4) + pageSize - 1) & ~(pageSize - 1);
    mach_vm_size_t patchLen = pageEnd - pageStart;

    kern_return_t kr = mach_vm_protect(mach_task_self(), pageStart, patchLen, FALSE,
                                       VM_PROT_READ | VM_PROT_WRITE | VM_PROT_COPY);
    if (kr != KERN_SUCCESS) {
        fprintf(stderr, "[Shank2Metal] Warning: mach_vm_protect(RW) failed for GetValue patch: %d\n", kr);
        return;
    }

    p[0x7d] = 0x74; // case 1 (sThumbLY): jne +0x34 -> je +0x34 (negate when dir == 1 / UP)
    p[0xb1] = 0x75; // case 3 (sThumbRY): je +0x07  -> jne +0x07 (negate when dir == 1 / UP)

    sys_icache_invalidate(p + 0x67, 0x50);
    kr = mach_vm_protect(mach_task_self(), pageStart, patchLen, FALSE,
                         VM_PROT_READ | VM_PROT_EXECUTE);
    if (kr != KERN_SUCCESS) {
        fprintf(stderr, "[Shank2Metal] Warning: mach_vm_protect(RX) failed for GetValue patch: %d\n", kr);
        return;
    }
    fprintf(stderr, "[Shank2Metal] Patched SDLController::GetValue Y-axis polarity (in-memory)\n");
}

static int hook_SDL_GL_SetAttribute(int attr, int value) {
    (void)attr;
    (void)value;
    return 0;
}

static SDL_GLContext hook_SDL_GL_CreateContext(SDL_Window* window) {
    auto& ctx = shank2_metal::GetMetalContext();
    if (!ctx.device && window) {
        SDL_MetalView view = SDL_Metal_CreateView(window);
        CAMetalLayer* layer = (__bridge CAMetalLayer*)SDL_Metal_GetLayer(view);
        ctx.sdlMetalView = view;
        shank2_metal::InitMetalContext(window, layer);
        SyncMetalLayerSize(window);
    }
    return (SDL_GLContext)0x4D45544CULL; // "METL"
}

static int hook_SDL_GL_SetSwapInterval(int interval) {
    auto& ctx = shank2_metal::GetMetalContext();
    if (ctx.metalLayer) {
        ctx.metalLayer.displaySyncEnabled = (interval != 0);
    }
    return 0;
}

static void hook_SDL_GL_SwapWindow(SDL_Window* window) {
    (void)window;
    shank2_metal::PresentMetalFrame();
}

static void* hook_SDL_GL_GetProcAddress(const char* proc) {
    return shank2_metal::LookupMetalGLProc(proc);
}

#define DYLD_INTERPOSE(_replacement, _replacee) \
    __attribute__((used)) static struct { \
        const void* replacement; \
        const void* replacee; \
    } _interpose_##_replacee __attribute__((section("__DATA,__interpose"))) = { \
        (const void*)(unsigned long)&_replacement, \
        (const void*)(unsigned long)&_replacee \
    };

DYLD_INTERPOSE(hook_SDL_CreateWindow, SDL_CreateWindow)
DYLD_INTERPOSE(hook_SDL_SetWindowSize, SDL_SetWindowSize)
DYLD_INTERPOSE(hook_SDL_SetWindowFullscreen, SDL_SetWindowFullscreen)
DYLD_INTERPOSE(hook_SDL_PollEvent, SDL_PollEvent)
DYLD_INTERPOSE(hook_SDL_GL_SetAttribute, SDL_GL_SetAttribute)
DYLD_INTERPOSE(hook_SDL_GL_CreateContext, SDL_GL_CreateContext)
DYLD_INTERPOSE(hook_SDL_GL_SetSwapInterval, SDL_GL_SetSwapInterval)
DYLD_INTERPOSE(hook_SDL_GL_SwapWindow, SDL_GL_SwapWindow)
DYLD_INTERPOSE(hook_SDL_GL_GetProcAddress, SDL_GL_GetProcAddress)

} // extern "C"
