#include "cpu_runtime.h"
#include "guest_mem.h"
#include "macho_loader.h"
#include "metal_state.h"
#include "thunks.h"

#import <AppKit/AppKit.h>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <unistd.h>
#include <vector>

static std::string ResolveShank1GameDir() {
    if (const char* env = std::getenv("SHANK1_GAME_DIR")) {
        if (env[0] != '\0') return std::string(env);
    }
    const char* home = std::getenv("HOME");
    return std::string(home ? home : "") + "/Library/Application Support/Steam/steamapps/common/Shank";
}
static constexpr uint32_t kShankSDLMainVA = 0x0018bb30u;

int main(int argc, char** argv) {
    using namespace shank1;

    @autoreleasepool {
        [NSApplication sharedApplication];
        [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
    }

    std::string game_dir = ResolveShank1GameDir();
    std::string default_exe = game_dir + "/Shank.app/Contents/MacOS/Shank";
    const char* exe_path = (argc > 1 && argv[1][0] != '-') ? argv[1] : default_exe.c_str();
    if (std::getenv("SHANK1_METAL_DEBUG")) {
        shank2_metal::GetMetalContext().debugLog = true;
    }

    auto& cpu = CpuRuntime::Instance();
    if (!cpu.Init()) {
        std::fprintf(stderr, "[main] Failed to initialize CpuRuntime\n");
        return 1;
    }
    if (std::getenv("SHANK1_TRACE_THUNKS")) {
        cpu.SetTraceThunks(true);
    }

    RegisterLibcThunks(cpu);
    RegisterLibStdCxxThunks(cpu);
    RegisterMacOSThunks(cpu);
    RegisterFmodThunks(cpu);
    RegisterSteamThunks(cpu);
    RegisterSdlAndMetalThunks(cpu);

    LoadedMachO img;
    std::string err;
    if (!LoadMachO32(exe_path, [&](const std::string& name) {
            return cpu.ResolveSymbol(name);
        }, img, &err)) {
        std::fprintf(stderr, "[main] LoadMachO32 failed: %s\n", err.c_str());
        return 1;
    }
    if (img.code_end_va > kGuestArenaMinVA) {
        cpu.SetCodeEndVA(img.code_end_va);
    }

    std::fprintf(stderr,
                 "[main] Loaded %s: entry=0x%08x SDL_main=0x%08x mod_inits=%zu imports=%zu extrel=%zu\n",
                 exe_path, img.entry_eip, kShankSDLMainVA,
                 img.mod_init_funcs.size(), img.bound_imports.size(), img.bound_extrelocs);

    if (chdir(game_dir.c_str()) != 0) {
        std::perror("[main] chdir");
    }

    // 1. Run all 427 C++ static constructors (__mod_init_func)
    for (size_t i = 0; i < img.mod_init_funcs.size(); ++i) {
        cpu.CallGuestFunc(img.mod_init_funcs[i]);
    }
    std::fprintf(stderr, "[main] Completed %zu __mod_init_func initializers cleanly!\n",
                 img.mod_init_funcs.size());

    // 2. Marshal argc/argv and launch Shank SDL_main
    auto& gmem = GuestMemory::Instance();
    uint32_t g_argc = 1;
    uint32_t arg0_va = gmem.AllocString(exe_path);
    uint32_t g_argv_va = gmem.AllocData(16, 4);
    gmem.Write<uint32_t>(g_argv_va + 0, arg0_va);
    gmem.Write<uint32_t>(g_argv_va + 4, 0);

    std::fprintf(stderr, "[main] Entering Shank SDL_main(0x%08x)...\n", kShankSDLMainVA);
    uint32_t ret = cpu.CallGuestFunc(kShankSDLMainVA, {g_argc, g_argv_va});
    uint32_t to64 = 0, to32 = 0, failed = 0;
    cpu.GetModeGuardStats(to64, to32, failed);
    std::fprintf(stderr, "[main] SDL_main exited with code %u (LP32 mode_guards: to64=%u to32=%u failed=%u)\n",
                 ret, to64, to32, failed);
    return static_cast<int>(ret);
}
