#include "thunks.h"
#include "cpu_runtime.h"
#include "guest_mem.h"

#include <CoreFoundation/CoreFoundation.h>
#include <ApplicationServices/ApplicationServices.h>
#include <sys/stat.h>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <unordered_map>

namespace shank1 {

namespace {

std::string GetShankAppPath() {
    if (const char* env = std::getenv("SHANK1_GAME_DIR")) {
        if (env[0] != '\0') return std::string(env) + "/Shank.app";
    }
    const char* home = std::getenv("HOME");
    return std::string(home ? home : "") + "/Library/Application Support/Steam/steamapps/common/Shank/Shank.app";
}

std::mutex g_cf_mutex;
uint32_t g_next_cf_handle = 0x20000001u;
std::unordered_map<uint32_t, CFTypeRef> g_cf_objects;
uint32_t g_cf_main_bundle_va = 0;
uint32_t g_cf_prefs_current_app_va = 0;
uint32_t g_cf_const_str_isa_va = 0;

uint32_t WrapCF(CFTypeRef ref) {
    if (!ref) return 0;
    uint32_t va = GuestMemory::Instance().AllocData(16, 8);
    std::lock_guard<std::mutex> lk(g_cf_mutex);
    g_cf_objects[va] = ref;
    ++g_next_cf_handle;
    return va;
}

CFTypeRef UnwrapCF(uint32_t va) {
    if (!va) return nullptr;
    if (va == g_cf_prefs_current_app_va) return kCFPreferencesCurrentApplication;
    auto& gmem = GuestMemory::Instance();
    // Handle static __CFConstantStringClassReference literals in __DATA,__cfstring:
    // struct __builtin_CFString { uint32 isa; uint32 flags; uint32 data; uint32 length; };
    if (g_cf_const_str_isa_va && gmem.Read<uint32_t>(va) == g_cf_const_str_isa_va) {
        uint32_t flags = gmem.Read<uint32_t>(va + 4);
        uint32_t data_va = gmem.Read<uint32_t>(va + 8);
        std::string s = gmem.ReadCString(data_va);
        (void)flags;
        CFStringRef cf = CFStringCreateWithCString(kCFAllocatorDefault, s.c_str(), kCFStringEncodingUTF8);
        std::lock_guard<std::mutex> lk(g_cf_mutex);
        g_cf_objects[va] = cf;
        return cf;
    }
    std::lock_guard<std::mutex> lk(g_cf_mutex);
    auto it = g_cf_objects.find(va);
    return (it != g_cf_objects.end()) ? it->second : nullptr;
}

// Guest 32-bit FSRef is an opaque 80-byte struct: store path string in first 80 bytes or table!
std::unordered_map<uint32_t, std::string> g_fsref_paths;

std::string ReadFSRefPath(uint32_t ref_va) {
    std::lock_guard<std::mutex> lk(g_cf_mutex);
    auto it = g_fsref_paths.find(ref_va);
    if (it != g_fsref_paths.end()) return it->second;
    return GuestMemory::Instance().ReadCString(ref_va, 80);
}

void WriteFSRefPath(uint32_t ref_va, const std::string& path) {
    std::lock_guard<std::mutex> lk(g_cf_mutex);
    g_fsref_paths[ref_va] = path;
    if (void* p = GuestMemory::Instance().GuestToHost(ref_va)) {
        std::memset(p, 0, 80);
        std::memcpy(p, path.data(), std::min<size_t>(path.size(), 79));
    }
}

} // namespace

void RegisterMacOSThunks(CpuRuntime& rt) {
    rt.RegisterDataSymbol("_kCFAllocatorDefault", 4, 4);
    g_cf_prefs_current_app_va = rt.RegisterDataSymbol("_kCFPreferencesCurrentApplication", 4, 4);
    GuestMemory::Instance().Write<uint32_t>(g_cf_prefs_current_app_va, g_cf_prefs_current_app_va);
    g_cf_const_str_isa_va = rt.RegisterDataSymbol("___CFConstantStringClassReference", 16, 4);
    rt.RegisterDataSymbol("_NSApp", 4, 4);

    // CoreFoundation
    rt.RegisterThunk("_CFBundleGetMainBundle", [](ThunkContext& ctx) {
        if (!g_cf_main_bundle_va) {
            std::string app_path = GetShankAppPath();
            CFURLRef url = CFURLCreateFromFileSystemRepresentation(
                kCFAllocatorDefault,
                reinterpret_cast<const UInt8*>(app_path.c_str()),
                app_path.size(),
                true);
            CFBundleRef b = url ? CFBundleCreate(kCFAllocatorDefault, url) : CFBundleGetMainBundle();
            if (url) CFRelease(url);
            g_cf_main_bundle_va = WrapCF(b);
        }
        ctx.ReturnU32(g_cf_main_bundle_va);
    });
    rt.RegisterThunk("_CFBundleCopyBundleURL", [](ThunkContext& ctx) {
        CFBundleRef b = static_cast<CFBundleRef>(const_cast<void*>(UnwrapCF(ctx.ArgU32(0))));
        if (!b) {
            std::string app_path = GetShankAppPath();
            CFURLRef url = CFURLCreateFromFileSystemRepresentation(
                kCFAllocatorDefault,
                reinterpret_cast<const UInt8*>(app_path.c_str()),
                app_path.size(),
                true);
            ctx.ReturnU32(WrapCF(url));
            return;
        }
        CFURLRef url = CFBundleCopyBundleURL(b);
        ctx.ReturnU32(WrapCF(url));
    });
    rt.RegisterThunk("_CFBundleGetInfoDictionary", [](ThunkContext& ctx) {
        CFBundleRef b = static_cast<CFBundleRef>(const_cast<void*>(UnwrapCF(ctx.ArgU32(0))));
        CFDictionaryRef dict = b ? CFBundleGetInfoDictionary(b) : nullptr;
        ctx.ReturnU32(dict ? WrapCF(CFRetain(dict)) : 0);
    });
    rt.RegisterThunk("_CFURLCreateCopyDeletingLastPathComponent", [](ThunkContext& ctx) {
        CFURLRef url = static_cast<CFURLRef>(UnwrapCF(ctx.ArgU32(1)));
        CFURLRef out = url ? CFURLCreateCopyDeletingLastPathComponent(kCFAllocatorDefault, url) : nullptr;
        ctx.ReturnU32(WrapCF(out));
    });
    rt.RegisterThunk("_CFURLGetFileSystemRepresentation", [](ThunkContext& ctx) {
        CFURLRef url = static_cast<CFURLRef>(UnwrapCF(ctx.ArgU32(0)));
        Boolean resolve = ctx.ArgU32(1) != 0;
        UInt8* buf = static_cast<UInt8*>(ctx.ArgHostPtr(2));
        CFIndex maxLen = static_cast<CFIndex>(ctx.ArgU32(3));
        Boolean ok = (url && buf) ? CFURLGetFileSystemRepresentation(url, resolve, buf, maxLen) : false;
        ctx.ReturnU32(ok ? 1u : 0u);
    });
    rt.RegisterThunk("_CFStringCreateWithCString", [](ThunkContext& ctx) {
        std::string s = ctx.ArgString(1);
        CFStringEncoding enc = static_cast<CFStringEncoding>(ctx.ArgU32(2));
        CFStringRef str = CFStringCreateWithCString(kCFAllocatorDefault, s.c_str(), enc ? enc : kCFStringEncodingUTF8);
        ctx.ReturnU32(WrapCF(str));
    });
    rt.RegisterThunk("_CFStringGetLength", [](ThunkContext& ctx) {
        CFStringRef str = static_cast<CFStringRef>(UnwrapCF(ctx.ArgU32(0)));
        ctx.ReturnI32(str ? static_cast<int32_t>(CFStringGetLength(str)) : 0);
    });
    rt.RegisterThunk("_CFStringGetCString", [](ThunkContext& ctx) {
        CFStringRef str = static_cast<CFStringRef>(UnwrapCF(ctx.ArgU32(0)));
        char* buf = static_cast<char*>(ctx.ArgHostPtr(1));
        CFIndex maxLen = static_cast<CFIndex>(ctx.ArgU32(2));
        CFStringEncoding enc = static_cast<CFStringEncoding>(ctx.ArgU32(3));
        Boolean ok = (str && buf) ? CFStringGetCString(str, buf, maxLen, enc ? enc : kCFStringEncodingUTF8) : false;
        ctx.ReturnU32(ok ? 1u : 0u);
    });
    rt.RegisterThunk("_CFLocaleCreateCanonicalLocaleIdentifierFromString", [](ThunkContext& ctx) {
        CFStringRef str = static_cast<CFStringRef>(UnwrapCF(ctx.ArgU32(1)));
        CFStringRef out = str ? CFLocaleCreateCanonicalLocaleIdentifierFromString(kCFAllocatorDefault, str) : nullptr;
        ctx.ReturnU32(WrapCF(out));
    });
    rt.RegisterThunk("_CFPreferencesCopyAppValue", [](ThunkContext& ctx) {
        CFStringRef key = static_cast<CFStringRef>(UnwrapCF(ctx.ArgU32(0)));
        CFStringRef app = static_cast<CFStringRef>(UnwrapCF(ctx.ArgU32(1)));
        if (!app) app = CFSTR("com.kleientertainment.Shank");
        CFPropertyListRef val = key ? CFPreferencesCopyAppValue(key, app) : nullptr;
        ctx.ReturnU32(WrapCF(val));
    });
    rt.RegisterThunk("_CFArrayGetCount", [](ThunkContext& ctx) {
        CFArrayRef arr = static_cast<CFArrayRef>(UnwrapCF(ctx.ArgU32(0)));
        ctx.ReturnI32(arr ? static_cast<int32_t>(CFArrayGetCount(arr)) : 0);
    });
    rt.RegisterThunk("_CFArrayGetValueAtIndex", [](ThunkContext& ctx) {
        CFArrayRef arr = static_cast<CFArrayRef>(UnwrapCF(ctx.ArgU32(0)));
        CFIndex idx = static_cast<CFIndex>(ctx.ArgI32(1));
        const void* val = (arr && idx >= 0 && idx < CFArrayGetCount(arr))
                              ? CFArrayGetValueAtIndex(arr, idx) : nullptr;
        ctx.ReturnU32(val ? WrapCF(CFRetain(static_cast<CFTypeRef>(val))) : 0);
    });
    rt.RegisterThunk("_CFRelease", [](ThunkContext& ctx) {
        uint32_t va = ctx.ArgU32(0);
        if (!va || va == g_cf_main_bundle_va) return;
        CFTypeRef ref = nullptr;
        {
            std::lock_guard<std::mutex> lk(g_cf_mutex);
            auto it = g_cf_objects.find(va);
            if (it != g_cf_objects.end()) {
                ref = it->second;
                g_cf_objects.erase(it);
            }
        }
        if (ref) CFRelease(ref);
    });

    // CoreServices / Carbon FSRef & Resource / Font stubs (Scaleform system font lookup fallback)
    rt.RegisterThunk("_Gestalt", [](ThunkContext& ctx) {
        uint32_t selector = ctx.ArgU32(0);
        uint32_t resp_va = ctx.ArgU32(1);
        int32_t val = 0;
        if (selector == 'sysv') val = 0x1068; // 10.6.8
        else if (selector == 'sys1') val = 10;
        else if (selector == 'sys2') val = 6;
        else if (selector == 'sys3') val = 8;
        if (resp_va) GuestMemory::Instance().Write<int32_t>(resp_va, val);
        ctx.ReturnI32(0);
    });
    rt.RegisterThunk("_FSPathMakeRef", [](ThunkContext& ctx) {
        std::string path = ctx.ArgString(0);
        uint32_t ref_va = ctx.ArgU32(1);
        uint32_t is_dir_va = ctx.ArgU32(2);
        struct stat st{};
        if (stat(path.c_str(), &st) != 0) {
            ctx.ReturnI32(-43); // fnfErr
            return;
        }
        WriteFSRefPath(ref_va, path);
        if (is_dir_va) GuestMemory::Instance().Write<uint8_t>(is_dir_va, S_ISDIR(st.st_mode) ? 1 : 0);
        ctx.ReturnI32(0);
    });
    rt.RegisterThunk("_FSRefMakePath", [](ThunkContext& ctx) {
        std::string path = ReadFSRefPath(ctx.ArgU32(0));
        char* out = static_cast<char*>(ctx.ArgHostPtr(1));
        uint32_t max_len = ctx.ArgU32(2);
        if (out && max_len > 0) {
            strlcpy(out, path.c_str(), max_len);
        }
        ctx.ReturnI32(path.empty() ? -43 : 0);
    });
    rt.RegisterThunk("_FSCompareFSRefs", [](ThunkContext& ctx) {
        std::string a = ReadFSRefPath(ctx.ArgU32(0));
        std::string b = ReadFSRefPath(ctx.ArgU32(1));
        ctx.ReturnI32(a == b ? 0 : -1317); // errFSRefsDifferentFolder
    });
    rt.RegisterThunk("_FSGetCatalogInfo", [](ThunkContext& ctx) { ctx.ReturnI32(0); });
    rt.RegisterThunk("_FSGetForkCBInfo", [](ThunkContext& ctx) { ctx.ReturnI32(-37); });
    rt.RegisterThunk("_FSOpenResFile", [](ThunkContext& ctx) { ctx.ReturnI32(-1); });
    rt.RegisterThunk("_FSOpenResourceFile", [](ThunkContext& ctx) { ctx.ReturnI32(-43); });
    rt.RegisterThunk("_CloseResFile", [](ThunkContext&) {});
    rt.RegisterThunk("_UseResFile", [](ThunkContext&) {});
    rt.RegisterThunk("_HomeResFile", [](ThunkContext& ctx) { ctx.ReturnI32(-1); });
    rt.RegisterThunk("_ResError", [](ThunkContext& ctx) { ctx.ReturnI32(0); });
    rt.RegisterThunk("_Get1Resource", [](ThunkContext& ctx) { ctx.ReturnU32(0); });
    rt.RegisterThunk("_Get1IndResource", [](ThunkContext& ctx) { ctx.ReturnU32(0); });
    rt.RegisterThunk("_GetResource", [](ThunkContext& ctx) { ctx.ReturnU32(0); });
    rt.RegisterThunk("_GetResInfo", [](ThunkContext&) {});
    rt.RegisterThunk("_GetHandleSize", [](ThunkContext& ctx) { ctx.ReturnI32(0); });
    rt.RegisterThunk("_ReleaseResource", [](ThunkContext&) {});

    rt.RegisterThunk("_ATSFontFindFromName", [](ThunkContext& ctx) { ctx.ReturnU32(0); });
    rt.RegisterThunk("_ATSFontGetFileReference", [](ThunkContext& ctx) { ctx.ReturnI32(-1); });

    // ApplicationServices CPS (no-op since SDL2 handles foreground NSApplication)
    rt.RegisterThunk("_CPSGetCurrentProcess", [](ThunkContext& ctx) { ctx.ReturnI32(0); });
    rt.RegisterThunk("_CPSEnableForegroundOperation", [](ThunkContext& ctx) { ctx.ReturnI32(0); });
    rt.RegisterThunk("_CPSSetFrontProcess", [](ThunkContext& ctx) { ctx.ReturnI32(0); });

    // Minimal ObjC stub (we invoke SDL_main directly so Objective-C NSMenu isn't needed)
    rt.RegisterThunk("_objc_msgSend", [](ThunkContext& ctx) { ctx.ReturnU32(0); });
}

} // namespace shank1
