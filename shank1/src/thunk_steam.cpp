#include "thunks.h"
#include "cpu_runtime.h"
#include "guest_mem.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dlfcn.h>
#include <mutex>
#include <string>
#include <sys/stat.h>
#include <unordered_map>
#include <vector>

namespace shank1 {

namespace {

std::mutex g_steam_mutex;
void* g_steam_lib = nullptr;

void EnsureSteamLoaded() {
    if (!g_steam_lib) {
        g_steam_lib = dlopen("@executable_path/libsteam_api.dylib", RTLD_NOW | RTLD_GLOBAL);
        if (!g_steam_lib) g_steam_lib = dlopen("build/libsteam_api.dylib", RTLD_NOW | RTLD_GLOBAL);
        if (!g_steam_lib) std::fprintf(stderr, "[steam] dlopen failed: %s\n", dlerror());
    }
}

template <typename Fn>
Fn ResolveSteam(const char* name) {
    EnsureSteamLoaded();
    return g_steam_lib ? reinterpret_cast<Fn>(dlsym(g_steam_lib, name)) : nullptr;
}

// Host CCallbackBase wrapper matching Valve's x86_64 C++ ABI:
//   vptr -> [Run(void*), RunCallResult(void*, bool, uint64_t), GetCallbackSizeBytes()]
//   uint8_t m_nCallbackFlags;
//   int m_iCallback;
class HostSteamCallbackProxy {
public:
    virtual void Run(void* pvParam) {
        FireGuestSlot0(pvParam);
    }
    virtual void Run(void* pvParam, bool bIOFailure, uint64_t hSteamAPICall) {
        (void)bIOFailure;
        (void)hSteamAPICall;
        FireGuestSlot0(pvParam);
    }
    virtual int GetCallbackSizeBytes() {
        uint32_t vptr = GuestMemory::Instance().Read<uint32_t>(guest_cb_va_);
        uint32_t fn2 = GuestMemory::Instance().Read<uint32_t>(vptr + 8u);
        if (!fn2) return callback_size_;
        return static_cast<int>(CpuRuntime::Instance().CallGuestFunc(fn2, {guest_cb_va_}));
    }

    uint8_t  m_nCallbackFlags = 0;
    int32_t  m_iCallback = 0;
    uint32_t guest_cb_va_ = 0;
    int      callback_size_ = 64;

private:
    void FireGuestSlot0(void* pvParam) {
        auto& gmem = GuestMemory::Instance();
        uint32_t vptr = gmem.Read<uint32_t>(guest_cb_va_);
        uint32_t fn0 = gmem.Read<uint32_t>(vptr + 0u);
        if (!fn0) return;
        int sz = GetCallbackSizeBytes();
        if (sz <= 0 || sz > 4096) sz = 256;
        uint32_t param_va = gmem.Malloc(static_cast<uint32_t>(sz));
        if (pvParam) std::memcpy(gmem.GuestToHost(param_va), pvParam, sz);
        else std::memset(gmem.GuestToHost(param_va), 0, sz);
        CpuRuntime::Instance().CallGuestFunc(fn0, {guest_cb_va_, param_va});
        gmem.Free(param_va);
    }
};

std::unordered_map<uint32_t, HostSteamCallbackProxy*> g_cb_proxies;

// Helper to build a 32-bit guest object + 64-slot vtable
uint32_t BuildGuestVtableObject(const char* iface_name,
                                int num_slots,
                                const std::unordered_map<int, ThunkHandler>& handlers) {
    auto& gmem = GuestMemory::Instance();
    auto& rt = CpuRuntime::Instance();
    uint32_t vtable_va = gmem.AllocData(static_cast<size_t>(num_slots) * 4u, 16);
    uint32_t obj_va = gmem.AllocData(16, 16);
    gmem.Write<uint32_t>(obj_va, vtable_va);

    for (int s = 0; s < num_slots; ++s) {
        std::string tname = std::string(iface_name) + "_slot_" + std::to_string(s);
        auto it = handlers.find(s);
        uint32_t thunk_va = 0;
        if (it != handlers.end()) {
            thunk_va = rt.RegisterThunk(tname, it->second);
        } else {
            thunk_va = rt.RegisterThunk(tname, [iface_name, s](ThunkContext& ctx) {
                std::fprintf(stderr, "[steam] Unhandled %s vtable slot %d (off=0x%x) ret=0x%08x\n",
                             iface_name, s, s * 4, ctx.ret_eip);
                ctx.ReturnU32(0);
            });
        }
        gmem.Write<uint32_t>(vtable_va + static_cast<uint32_t>(s) * 4u, thunk_va);
    }
    return obj_va;
}

void* GetRealSteamIface(const char* legacy_name, const char* versioned_prefix = nullptr) {
    using Fn = void*(*)();
    static std::mutex s_iface_mu;
    static std::unordered_map<std::string, Fn> s_cache;
    Fn fn = nullptr;
    {
        std::lock_guard<std::mutex> lk(s_iface_mu);
        auto it = s_cache.find(legacy_name);
        if (it != s_cache.end()) {
            fn = it->second;
        } else {
            fn = ResolveSteam<Fn>(legacy_name);
            std::string resolved_sym = fn ? legacy_name : "";
            if (!fn && versioned_prefix) {
                for (int v = 30; v >= 1; --v) {
                    char sym[96];
                    std::snprintf(sym, sizeof(sym), "SteamAPI_%s_v%03d", versioned_prefix, v);
                    fn = ResolveSteam<Fn>(sym);
                    if (fn) {
                        resolved_sym = sym;
                        break;
                    }
                }
            }
            s_cache[legacy_name] = fn;
            if (fn) {
                std::fprintf(stderr, "[steam] Resolved %s -> %s\n", legacy_name, resolved_sym.c_str());
            } else {
                std::fprintf(stderr, "[steam] WARNING: Failed to resolve %s\n", legacy_name);
            }
        }
    }
    return fn ? fn() : nullptr;
}

std::string LocalSaveDir() {
    const char* home = std::getenv("HOME");
    return std::string(home ? home : "") + "/Library/Application Support/Shank/saves";
}

void EnsureDirRecursive(const std::string& path) {
    std::string cur = path;
    for (size_t i = 1; i < cur.size(); ++i) {
        if (cur[i] == '/') {
            cur[i] = '\0';
            mkdir(cur.c_str(), 0755);
            cur[i] = '/';
        }
    }
    mkdir(cur.c_str(), 0755);
}

std::string ResolveLocalSavePath(const std::string& name) {
    size_t pos = name.find_last_of("/\\");
    std::string base = (pos == std::string::npos) ? name : name.substr(pos + 1);
    if (base.empty() || base == "." || base == "..") base = "default.sav";
    return LocalSaveDir() + "/" + base;
}

} // namespace

void RegisterSteamThunks(CpuRuntime& rt) {
    EnsureSteamLoaded();

    // Flat C SteamAPI lifecycle
    rt.RegisterThunk("_SteamAPI_RestartAppIfNecessary", [](ThunkContext& ctx) {
        using Fn = bool(*)(uint32_t);
        static auto fn = ResolveSteam<Fn>("SteamAPI_RestartAppIfNecessary");
        bool r = fn ? fn(ctx.ArgU32(0)) : false;
        ctx.ReturnU32(r ? 1u : 0u);
    });
    rt.RegisterThunk("_SteamAPI_Init", [](ThunkContext& ctx) {
        using Fn = bool(*)();
        static auto fn = ResolveSteam<Fn>("SteamAPI_Init");
        bool r = fn ? fn() : false;
        std::fprintf(stderr, "[steam] SteamAPI_Init() -> %s\n", r ? "true" : "false");
        ctx.ReturnU32(r ? 1u : 0u);
    });
    rt.RegisterThunk("_SteamAPI_Shutdown", [](ThunkContext&) {
        using Fn = void(*)();
        static auto fn = ResolveSteam<Fn>("SteamAPI_Shutdown");
        if (fn) fn();
    });
    rt.RegisterThunk("_SteamAPI_RunCallbacks", [](ThunkContext&) {
        using Fn = void(*)();
        static auto fn = ResolveSteam<Fn>("SteamAPI_RunCallbacks");
        if (fn) fn();
    });
    rt.RegisterThunk("_SteamAPI_RegisterCallback", [](ThunkContext& ctx) {
        using Fn = void(*)(void*, int);
        static auto fn = ResolveSteam<Fn>("SteamAPI_RegisterCallback");
        uint32_t guest_cb = ctx.ArgU32(0);
        int iCallback = ctx.ArgI32(1);
        std::lock_guard<std::mutex> lk(g_steam_mutex);
        auto*& proxy = g_cb_proxies[guest_cb];
        if (!proxy) {
            proxy = new HostSteamCallbackProxy();
            proxy->guest_cb_va_ = guest_cb;
        }
        if (fn) fn(proxy, iCallback);
    });
    rt.RegisterThunk("_SteamAPI_UnregisterCallback", [](ThunkContext& ctx) {
        using Fn = void(*)(void*);
        static auto fn = ResolveSteam<Fn>("SteamAPI_UnregisterCallback");
        uint32_t guest_cb = ctx.ArgU32(0);
        std::lock_guard<std::mutex> lk(g_steam_mutex);
        auto it = g_cb_proxies.find(guest_cb);
        if (it != g_cb_proxies.end()) {
            if (fn) fn(it->second);
            delete it->second;
            g_cb_proxies.erase(it);
        }
    });

    // Proxied 32-bit Steamworks interface singletons
    static uint32_t g_client_obj = 0;
    static uint32_t g_user_obj = 0;
    static uint32_t g_user_stats_obj = 0;
    static uint32_t g_friends_obj = 0;
    static uint32_t g_remote_storage_obj = 0;
    static uint32_t g_utils_obj = 0;

    rt.RegisterThunk("_SteamClient", [](ThunkContext& ctx) {
        if (!g_client_obj) {
            g_client_obj = BuildGuestVtableObject("ISteamClient", 40, {
                {21, [](ThunkContext& c) { // SetWarningMessageHook
                    using Fn = void(*)(void*, void*);
                    static auto fn = ResolveSteam<Fn>("SteamAPI_ISteamClient_SetWarningMessageHook");
                    void* real = GetRealSteamIface("SteamClient");
                    if (fn && real) fn(real, nullptr);
                    (void)c;
                }},
            });
        }
        ctx.ReturnU32(g_client_obj);
    });

    rt.RegisterThunk("_SteamUtils", [](ThunkContext& ctx) {
        if (!g_utils_obj) {
            g_utils_obj = BuildGuestVtableObject("ISteamUtils", 40, {
                {10, [](ThunkContext& c) { // SetOverlayNotificationPosition
                    using Fn = void(*)(void*, int);
                    static auto fn = ResolveSteam<Fn>("SteamAPI_ISteamUtils_SetOverlayNotificationPosition");
                    void* real = GetRealSteamIface("SteamUtils", "SteamUtils");
                    if (fn && real) fn(real, c.ArgI32(1));
                }},
            });
        }
        ctx.ReturnU32(g_utils_obj);
    });

    rt.RegisterThunk("_SteamUser", [](ThunkContext& ctx) {
        if (!g_user_obj) {
            g_user_obj = BuildGuestVtableObject("ISteamUser", 32, {
                {1, [](ThunkContext& c) { // BLoggedOn
                    using Fn = bool(*)(void*);
                    static auto fn = ResolveSteam<Fn>("SteamAPI_ISteamUser_BLoggedOn");
                    void* real = GetRealSteamIface("SteamUser", "SteamUser");
                    c.ReturnU32((fn && real && fn(real)) ? 1u : 0u);
                }},
                {2, [](ThunkContext& c) { // GetSteamID(CSteamID*) - sret!
                    using Fn = uint64_t(*)(void*);
                    static auto fn = ResolveSteam<Fn>("SteamAPI_ISteamUser_GetSteamID");
                    void* real = GetRealSteamIface("SteamUser", "SteamUser");
                    uint32_t sret_va = c.ArgU32(0);
                    uint64_t sid = (fn && real) ? fn(real) : 0;
                    GuestMemory::Instance().Write<uint64_t>(sret_va, sid);
                    c.ReturnSret(sret_va);
                }},
            });
        }
        ctx.ReturnU32(g_user_obj);
    });

    rt.RegisterThunk("_SteamFriends", [](ThunkContext& ctx) {
        if (!g_friends_obj) {
            g_friends_obj = BuildGuestVtableObject("ISteamFriends", 40, {
                {0, [](ThunkContext& c) { // GetPersonaName
                    using Fn = const char*(*)(void*);
                    static auto fn = ResolveSteam<Fn>("SteamAPI_ISteamFriends_GetPersonaName");
                    void* real = GetRealSteamIface("SteamFriends", "SteamFriends");
                    const char* s = (fn && real) ? fn(real) : "Player";
                    c.ReturnU32(GuestMemory::Instance().AllocString(s ? s : "Player"));
                }},
                {21, [](ThunkContext& c) { // ActivateGameOverlayToWebPage
                    using Fn = void(*)(void*, const char*, int);
                    static auto fn = ResolveSteam<Fn>("SteamAPI_ISteamFriends_ActivateGameOverlayToWebPage");
                    void* real = GetRealSteamIface("SteamFriends", "SteamFriends");
                    if (fn && real) fn(real, c.ArgString(1).c_str(), 0);
                }},
            });
        }
        ctx.ReturnU32(g_friends_obj);
    });

    rt.RegisterThunk("_SteamUserStats", [](ThunkContext& ctx) {
        if (!g_user_stats_obj) {
            g_user_stats_obj = BuildGuestVtableObject("ISteamUserStats", 40, {
                {0, [](ThunkContext& c) { // RequestCurrentStats
                    using Fn = bool(*)(void*);
                    static auto fn = ResolveSteam<Fn>("SteamAPI_ISteamUserStats_RequestCurrentStats");
                    void* real = GetRealSteamIface("SteamUserStats", "SteamUserStats");
                    bool ok = real && (fn ? fn(real) : true);
                    c.ReturnU32(ok ? 1u : 0u);
                }},
                {1, [](ThunkContext& c) { // GetStat(int32*)
                    using Fn = bool(*)(void*, const char*, int32_t*);
                    static auto fn = ResolveSteam<Fn>("SteamAPI_ISteamUserStats_GetStatInt32");
                    void* real = GetRealSteamIface("SteamUserStats", "SteamUserStats");
                    int32_t v = 0;
                    bool ok = fn && real && fn(real, c.ArgString(1).c_str(), &v);
                    if (ok && c.ArgU32(2)) GuestMemory::Instance().Write<int32_t>(c.ArgU32(2), v);
                    c.ReturnU32(ok ? 1u : 0u);
                }},
                {3, [](ThunkContext& c) { // SetStat(int32)
                    using Fn = bool(*)(void*, const char*, int32_t);
                    static auto fn = ResolveSteam<Fn>("SteamAPI_ISteamUserStats_SetStatInt32");
                    void* real = GetRealSteamIface("SteamUserStats", "SteamUserStats");
                    c.ReturnU32((fn && real && fn(real, c.ArgString(1).c_str(), c.ArgI32(2))) ? 1u : 0u);
                }},
                {6, [](ThunkContext& c) { // GetAchievement
                    using Fn = bool(*)(void*, const char*, bool*);
                    static auto fn = ResolveSteam<Fn>("SteamAPI_ISteamUserStats_GetAchievement");
                    void* real = GetRealSteamIface("SteamUserStats", "SteamUserStats");
                    bool achieved = false;
                    bool ok = fn && real && fn(real, c.ArgString(1).c_str(), &achieved);
                    if (ok && c.ArgU32(2)) GuestMemory::Instance().Write<uint8_t>(c.ArgU32(2), achieved ? 1 : 0);
                    c.ReturnU32(ok ? 1u : 0u);
                }},
                {7, [](ThunkContext& c) { // SetAchievement
                    using Fn = bool(*)(void*, const char*);
                    static auto fn = ResolveSteam<Fn>("SteamAPI_ISteamUserStats_SetAchievement");
                    void* real = GetRealSteamIface("SteamUserStats", "SteamUserStats");
                    c.ReturnU32((fn && real && fn(real, c.ArgString(1).c_str())) ? 1u : 0u);
                }},
                {10, [](ThunkContext& c) { // StoreStats
                    using Fn = bool(*)(void*);
                    static auto fn = ResolveSteam<Fn>("SteamAPI_ISteamUserStats_StoreStats");
                    void* real = GetRealSteamIface("SteamUserStats", "SteamUserStats");
                    c.ReturnU32((fn && real && fn(real)) ? 1u : 0u);
                }},
                {19, [](ThunkContext& c) { // ResetAllStats(bool bAchievementsToo)
                    using Fn = bool(*)(void*, bool);
                    static auto fn = ResolveSteam<Fn>("SteamAPI_ISteamUserStats_ResetAllStats");
                    void* real = GetRealSteamIface("SteamUserStats", "SteamUserStats");
                    c.ReturnU32((fn && real && fn(real, (c.ArgU32(1) & 0xFF) != 0)) ? 1u : 0u);
                }},
            });
        }
        ctx.ReturnU32(g_user_stats_obj);
    });

    rt.RegisterThunk("_SteamRemoteStorage", [](ThunkContext& ctx) {
        if (!g_remote_storage_obj) {
            g_remote_storage_obj = BuildGuestVtableObject("ISteamRemoteStorage", 32, {
                {0, [](ThunkContext& c) { // FileWrite(pchFile, pvData, cubData)
                    using Fn = bool(*)(void*, const char*, const void*, int32_t);
                    static auto fn = ResolveSteam<Fn>("SteamAPI_ISteamRemoteStorage_FileWrite");
                    void* real = GetRealSteamIface("SteamRemoteStorage", "SteamRemoteStorage");
                    std::string fname = c.ArgString(1);
                    const void* data = c.ArgHostPtr(2);
                    int32_t sz = c.ArgI32(3);
                    bool ok = false;
                    if (fn && real) {
                        ok = (data && sz >= 0) ? fn(real, fname.c_str(), data, sz) : false;
                    } else if (data && sz >= 0) {
                        EnsureDirRecursive(LocalSaveDir());
                        std::string p = ResolveLocalSavePath(fname);
                        if (FILE* f = std::fopen(p.c_str(), "wb")) {
                            ok = (sz == 0 || std::fwrite(data, 1, static_cast<size_t>(sz), f) == static_cast<size_t>(sz));
                            std::fclose(f);
                        }
                    }
                    if (!ok || std::getenv("SHANK1_METAL_LOG")) {
                        std::fprintf(stderr, "[steam] RemoteStorage::FileWrite('%s', %d) -> %s\n",
                                     fname.c_str(), sz, ok ? "ok" : "FAILED");
                    }
                    c.ReturnU32(ok ? 1u : 0u);
                }},
                {1, [](ThunkContext& c) { // FileRead(pchFile, pvData, cubDataToRead)
                    using Fn = int32_t(*)(void*, const char*, void*, int32_t);
                    static auto fn = ResolveSteam<Fn>("SteamAPI_ISteamRemoteStorage_FileRead");
                    void* real = GetRealSteamIface("SteamRemoteStorage", "SteamRemoteStorage");
                    std::string fname = c.ArgString(1);
                    void* dst = c.ArgHostPtr(2);
                    int32_t max_sz = c.ArgI32(3);
                    int32_t n = 0;
                    if (fn && real) {
                        n = (dst && max_sz > 0) ? fn(real, fname.c_str(), dst, max_sz) : 0;
                    } else if (dst && max_sz > 0) {
                        std::string p = ResolveLocalSavePath(fname);
                        if (FILE* f = std::fopen(p.c_str(), "rb")) {
                            n = static_cast<int32_t>(std::fread(dst, 1, static_cast<size_t>(max_sz), f));
                            std::fclose(f);
                        }
                    }
                    if (std::getenv("SHANK1_METAL_LOG")) {
                        std::fprintf(stderr, "[steam] RemoteStorage::FileRead('%s', max=%d) -> %d\n",
                                     fname.c_str(), max_sz, n);
                    }
                    c.ReturnI32(n);
                }},
                {6, [](ThunkContext& c) { // FileExists(pchFile) at +0x18
                    using Fn = bool(*)(void*, const char*);
                    static auto fn = ResolveSteam<Fn>("SteamAPI_ISteamRemoteStorage_FileExists");
                    void* real = GetRealSteamIface("SteamRemoteStorage", "SteamRemoteStorage");
                    std::string fname = c.ArgString(1);
                    bool ex = false;
                    if (fn && real) {
                        ex = fn(real, fname.c_str());
                    } else {
                        struct stat st{};
                        ex = (stat(ResolveLocalSavePath(fname).c_str(), &st) == 0);
                    }
                    if (std::getenv("SHANK1_METAL_LOG")) {
                        std::fprintf(stderr, "[steam] RemoteStorage::FileExists('%s') -> %d\n",
                                     fname.c_str(), ex ? 1 : 0);
                    }
                    c.ReturnU32(ex ? 1u : 0u);
                }},
                {8, [](ThunkContext& c) { // GetFileSize(pchFile) at +0x20
                    using Fn = int32_t(*)(void*, const char*);
                    static auto fn = ResolveSteam<Fn>("SteamAPI_ISteamRemoteStorage_GetFileSize");
                    void* real = GetRealSteamIface("SteamRemoteStorage", "SteamRemoteStorage");
                    std::string fname = c.ArgString(1);
                    int32_t fsz = 0;
                    if (fn && real) {
                        fsz = fn(real, fname.c_str());
                    } else {
                        struct stat st{};
                        if (stat(ResolveLocalSavePath(fname).c_str(), &st) == 0) {
                            fsz = static_cast<int32_t>(st.st_size);
                        }
                    }
                    c.ReturnI32(fsz);
                }},
            });
        }
        ctx.ReturnU32(g_remote_storage_obj);
    });
}

} // namespace shank1
