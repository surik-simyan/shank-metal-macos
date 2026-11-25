#include "thunks.h"
#include "cpu_runtime.h"
#include "guest_mem.h"

#include <arpa/inet.h>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <locale.h>
#include <mutex>
#include <netinet/in.h>
#include <pthread.h>
#include <pwd.h>
#include <sched.h>
#include <string>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>
#include <unordered_map>
#include <vector>

namespace shank1 {

namespace {

constexpr uint32_t kGuestFileSize = 88; // Darwin i386 sizeof(__sFILE)
uint32_t g_errno_va = 0;
uint32_t g_sF_va = 0;
uint32_t g_stdinp_va = 0;
uint32_t g_stdoutp_va = 0;
uint32_t g_stderrp_va = 0;
uint32_t g_tm_va = 0;
uint32_t g_lconv_va = 0;
uint32_t g_passwd_va = 0;

std::mutex g_io_mutex;
std::unordered_map<uint32_t, FILE*> g_guest_files;
std::unordered_map<uint32_t, DIR*>  g_guest_dirs;
uint32_t g_next_file_handle = 1;
uint32_t g_next_dir_handle = 1;

void SetGuestErrno(int e) {
    if (g_errno_va) {
        GuestMemory::Instance().Write<int32_t>(g_errno_va, e);
    }
}

FILE* ResolveGuestFile(uint32_t va) {
    if (!va) return nullptr;
    if (va == g_sF_va) return stdin;
    if (va == g_sF_va + kGuestFileSize) return stdout;
    if (va == g_sF_va + 2 * kGuestFileSize) return stderr;
    std::lock_guard<std::mutex> lk(g_io_mutex);
    auto it = g_guest_files.find(va);
    return (it != g_guest_files.end()) ? it->second : nullptr;
}

uint32_t RegisterHostFile(FILE* f) {
    if (!f) return 0;
    if (f == stdin) return g_sF_va;
    if (f == stdout) return g_sF_va + kGuestFileSize;
    if (f == stderr) return g_sF_va + 2 * kGuestFileSize;
    uint32_t va = GuestMemory::Instance().AllocData(kGuestFileSize, 8);
    std::lock_guard<std::mutex> lk(g_io_mutex);
    g_guest_files[va] = f;
    ++g_next_file_handle;
    return va;
}

// Darwin i386 32-bit non-INODE64 `struct stat` (96 bytes):
//  0: int32_t  st_dev
//  4: uint32_t st_ino
//  8: uint16_t st_mode
// 10: uint16_t st_nlink
// 12: uint32_t st_uid
// 16: uint32_t st_gid
// 20: int32_t  st_rdev
// 24: int32_t  st_atimespec.tv_sec
// 28: int32_t  st_atimespec.tv_nsec
// 32: int32_t  st_mtimespec.tv_sec
// 36: int32_t  st_mtimespec.tv_nsec
// 40: int32_t  st_ctimespec.tv_sec
// 44: int32_t  st_ctimespec.tv_nsec
// 48: int64_t  st_size
// 56: int64_t  st_blocks
// 64: int32_t  st_blksize
// 68: uint32_t st_flags
// 72: uint32_t st_gen
// 76: int32_t  st_lspare
// 80: int64_t  st_qspare[2]
void WriteDarwin32Stat(uint32_t dst_va, const struct stat& st) {
    auto& gmem = GuestMemory::Instance();
    if (!gmem.IsValidVA(dst_va, 96)) return;
    std::memset(gmem.GuestToHost(dst_va), 0, 96);
    gmem.Write<int32_t>(dst_va + 0, static_cast<int32_t>(st.st_dev));
    gmem.Write<uint32_t>(dst_va + 4, static_cast<uint32_t>(st.st_ino));
    gmem.Write<uint16_t>(dst_va + 8, static_cast<uint16_t>(st.st_mode));
    gmem.Write<uint16_t>(dst_va + 10, static_cast<uint16_t>(st.st_nlink));
    gmem.Write<uint32_t>(dst_va + 12, static_cast<uint32_t>(st.st_uid));
    gmem.Write<uint32_t>(dst_va + 16, static_cast<uint32_t>(st.st_gid));
    gmem.Write<int32_t>(dst_va + 20, static_cast<int32_t>(st.st_rdev));
    gmem.Write<int32_t>(dst_va + 24, static_cast<int32_t>(st.st_atimespec.tv_sec));
    gmem.Write<int32_t>(dst_va + 28, static_cast<int32_t>(st.st_atimespec.tv_nsec));
    gmem.Write<int32_t>(dst_va + 32, static_cast<int32_t>(st.st_mtimespec.tv_sec));
    gmem.Write<int32_t>(dst_va + 36, static_cast<int32_t>(st.st_mtimespec.tv_nsec));
    gmem.Write<int32_t>(dst_va + 40, static_cast<int32_t>(st.st_ctimespec.tv_sec));
    gmem.Write<int32_t>(dst_va + 44, static_cast<int32_t>(st.st_ctimespec.tv_nsec));
    gmem.Write<int64_t>(dst_va + 48, static_cast<int64_t>(st.st_size));
    gmem.Write<int64_t>(dst_va + 56, static_cast<int64_t>(st.st_blocks));
    gmem.Write<int32_t>(dst_va + 64, static_cast<int32_t>(st.st_blksize));
    gmem.Write<uint32_t>(dst_va + 68, static_cast<uint32_t>(st.st_flags));
    gmem.Write<uint32_t>(dst_va + 72, static_cast<uint32_t>(st.st_gen));
}

// Guest 32-bit `struct tm` (44 bytes on Darwin i386: 9 ints + long tm_gmtoff (4) + char* tm_zone (4))
uint32_t WriteGuestTm(const struct tm* t) {
    if (!t) return 0;
    auto& gmem = GuestMemory::Instance();
    gmem.Write<int32_t>(g_tm_va + 0, t->tm_sec);
    gmem.Write<int32_t>(g_tm_va + 4, t->tm_min);
    gmem.Write<int32_t>(g_tm_va + 8, t->tm_hour);
    gmem.Write<int32_t>(g_tm_va + 12, t->tm_mday);
    gmem.Write<int32_t>(g_tm_va + 16, t->tm_mon);
    gmem.Write<int32_t>(g_tm_va + 20, t->tm_year);
    gmem.Write<int32_t>(g_tm_va + 24, t->tm_wday);
    gmem.Write<int32_t>(g_tm_va + 28, t->tm_yday);
    gmem.Write<int32_t>(g_tm_va + 32, t->tm_isdst);
    gmem.Write<int32_t>(g_tm_va + 36, static_cast<int32_t>(t->tm_gmtoff));
    static uint32_t g_tz_va = 0;
    if (!g_tz_va && t->tm_zone) g_tz_va = gmem.AllocString(t->tm_zone);
    gmem.Write<uint32_t>(g_tm_va + 40, g_tz_va);
    return g_tm_va;
}

// Safe i386 va_list printf formatter reading arguments sequentially from guest stack/va_list VA.
std::string FormatGuestPrintf(const char* fmt, uint32_t va_list_va) {
    if (!fmt) return {};
    auto& gmem = GuestMemory::Instance();
    uint32_t arg_ptr = va_list_va;
    auto next_u32 = [&]() -> uint32_t {
        uint32_t v = gmem.Read<uint32_t>(arg_ptr);
        arg_ptr += 4;
        return v;
    };
    auto next_u64 = [&]() -> uint64_t {
        uint32_t lo = next_u32();
        uint32_t hi = next_u32();
        return static_cast<uint64_t>(lo) | (static_cast<uint64_t>(hi) << 32);
    };

    std::string out;
    const char* p = fmt;
    while (*p) {
        if (*p != '%') {
            out.push_back(*p++);
            continue;
        }
        const char* start = p++;
        if (*p == '%') {
            out.push_back('%');
            ++p;
            continue;
        }
        // Flags
        while (*p && std::strchr("-+ #0'", *p)) ++p;
        // Width
        int width = 0;
        bool has_dyn_width = false;
        if (*p == '*') {
            has_dyn_width = true;
            width = static_cast<int32_t>(next_u32());
            ++p;
        } else {
            while (*p >= '0' && *p <= '9') ++p;
        }
        // Precision
        int prec = 0;
        bool has_dyn_prec = false;
        if (*p == '.') {
            ++p;
            if (*p == '*') {
                has_dyn_prec = true;
                prec = static_cast<int32_t>(next_u32());
                ++p;
            } else {
                while (*p >= '0' && *p <= '9') ++p;
            }
        }
        // Length modifiers
        enum { LEN_NONE, LEN_HH, LEN_H, LEN_L, LEN_LL, LEN_Z } len = LEN_NONE;
        if (*p == 'h') {
            ++p;
            if (*p == 'h') { ++p; len = LEN_HH; } else len = LEN_H;
        } else if (*p == 'l') {
            ++p;
            if (*p == 'l') { ++p; len = LEN_LL; } else len = LEN_L;
        } else if (*p == 'z' || *p == 't') {
            ++p; len = LEN_Z;
        } else if (*p == 'q' || *p == 'j') {
            ++p; len = LEN_LL;
        }

        char conv = *p ? *p++ : '\0';
        std::string spec(start, p);
        char buf[4096];
        buf[0] = '\0';

        auto fmt_one = [&](auto val) {
            if (has_dyn_width && has_dyn_prec) {
                std::snprintf(buf, sizeof(buf), spec.c_str(), width, prec, val);
            } else if (has_dyn_width) {
                std::snprintf(buf, sizeof(buf), spec.c_str(), width, val);
            } else if (has_dyn_prec) {
                std::snprintf(buf, sizeof(buf), spec.c_str(), prec, val);
            } else {
                std::snprintf(buf, sizeof(buf), spec.c_str(), val);
            }
        };

        switch (conv) {
            case 'd':
            case 'i': {
                if (len == LEN_LL) {
                    int64_t v = static_cast<int64_t>(next_u64());
                    fmt_one(v);
                } else {
                    int32_t v = static_cast<int32_t>(next_u32());
                    if (len == LEN_L) fmt_one(static_cast<long>(v));
                    else fmt_one(static_cast<int>(v));
                }
                break;
            }
            case 'u':
            case 'x':
            case 'X':
            case 'o': {
                if (len == LEN_LL) {
                    uint64_t v = next_u64();
                    fmt_one(v);
                } else {
                    uint32_t v = next_u32();
                    if (len == LEN_L) fmt_one(static_cast<unsigned long>(v));
                    else fmt_one(static_cast<unsigned int>(v));
                }
                break;
            }
            case 'p': {
                uint32_t v = next_u32();
                fmt_one(reinterpret_cast<void*>(static_cast<uintptr_t>(v)));
                break;
            }
            case 'c': {
                int v = static_cast<int>(next_u32());
                fmt_one(v);
                break;
            }
            case 's': {
                uint32_t s_va = next_u32();
                if (!s_va) {
                    fmt_one("(null)");
                } else {
                    std::string s = gmem.ReadCString(s_va);
                    if (has_dyn_width && has_dyn_prec) std::snprintf(buf, sizeof(buf), spec.c_str(), width, prec, s.c_str());
                    else if (has_dyn_width) std::snprintf(buf, sizeof(buf), spec.c_str(), width, s.c_str());
                    else if (has_dyn_prec) std::snprintf(buf, sizeof(buf), spec.c_str(), prec, s.c_str());
                    else {
                        out.append(s); // Avoid 4096 truncation on plain %s!
                        if (spec != "%s") {
                            std::vector<char> dyn(s.size() + 128);
                            std::snprintf(dyn.data(), dyn.size(), spec.c_str(), s.c_str());
                            out.resize(out.size() - s.size());
                            out.append(dyn.data());
                        }
                        continue;
                    }
                }
                break;
            }
            case 'f':
            case 'F':
            case 'e':
            case 'E':
            case 'g':
            case 'G':
            case 'a':
            case 'A': {
                uint64_t raw = next_u64();
                double d = 0.0;
                std::memcpy(&d, &raw, sizeof(d));
                fmt_one(d);
                break;
            }
            case 'n': {
                uint32_t p_va = next_u32();
                if (p_va) gmem.Write<int32_t>(p_va, static_cast<int32_t>(out.size()));
                break;
            }
            default:
                out.append(spec);
                continue;
        }
        out.append(buf);
    }
    return out;
}

int GuestSscanfImpl(const std::string& input, const char* fmt, uint32_t va_args_va) {
    auto& gmem = GuestMemory::Instance();
    const char* inp = input.c_str();
    const char* f = fmt;
    uint32_t arg_ptr = va_args_va;
    int assigned = 0;

    auto next_ptr = [&]() -> uint32_t {
        uint32_t v = gmem.Read<uint32_t>(arg_ptr);
        arg_ptr += 4;
        return v;
    };

    while (*f) {
        if (std::isspace(static_cast<unsigned char>(*f))) {
            while (std::isspace(static_cast<unsigned char>(*f))) ++f;
            while (std::isspace(static_cast<unsigned char>(*inp))) ++inp;
            continue;
        }
        if (*f != '%') {
            if (*inp != *f) break;
            ++inp;
            ++f;
            continue;
        }
        ++f;
        if (*f == '%') {
            if (*inp != '%') break;
            ++inp;
            ++f;
            continue;
        }
        bool suppress = false;
        if (*f == '*') { suppress = true; ++f; }
        int width = 0;
        while (*f >= '0' && *f <= '9') {
            width = width * 10 + (*f - '0');
            ++f;
        }
        bool is_long = false, is_llong = false, is_short = false;
        if (*f == 'h') { is_short = true; ++f; if (*f == 'h') ++f; }
        else if (*f == 'l') { is_long = true; ++f; if (*f == 'l') { is_llong = true; ++f; } }

        char conv = *f++;
        if (conv != 'c' && conv != '[') {
            while (std::isspace(static_cast<unsigned char>(*inp))) ++inp;
        }
        if (!*inp && conv != 'n') break;

        if (conv == 'n') {
            if (!suppress) {
                uint32_t dst = next_ptr();
                gmem.Write<int32_t>(dst, static_cast<int32_t>(inp - input.c_str()));
            }
            continue;
        }

        if (conv == 'd' || conv == 'i' || conv == 'u' || conv == 'x' || conv == 'X' || conv == 'o') {
            int base = (conv == 'd' || conv == 'u') ? 10 : (conv == 'x' || conv == 'X') ? 16 : (conv == 'o') ? 8 : 0;
            char* endp = nullptr;
            std::string sub;
            const char* parse_src = inp;
            if (width > 0) {
                sub.assign(inp, strnlen(inp, width));
                parse_src = sub.c_str();
            }
            if (conv == 'u' || conv == 'x' || conv == 'X' || conv == 'o') {
                unsigned long long val = std::strtoull(parse_src, &endp, base);
                if (endp == parse_src) break;
                inp += (endp - parse_src);
                if (!suppress) {
                    uint32_t dst = next_ptr();
                    if (is_llong) gmem.Write<uint64_t>(dst, val);
                    else if (is_short) gmem.Write<uint16_t>(dst, static_cast<uint16_t>(val));
                    else gmem.Write<uint32_t>(dst, static_cast<uint32_t>(val));
                    ++assigned;
                }
            } else {
                long long val = std::strtoll(parse_src, &endp, base);
                if (endp == parse_src) break;
                inp += (endp - parse_src);
                if (!suppress) {
                    uint32_t dst = next_ptr();
                    if (is_llong) gmem.Write<int64_t>(dst, val);
                    else if (is_short) gmem.Write<int16_t>(dst, static_cast<int16_t>(val));
                    else gmem.Write<int32_t>(dst, static_cast<int32_t>(val));
                    ++assigned;
                }
            }
        } else if (conv == 'f' || conv == 'g' || conv == 'e' || conv == 'F' || conv == 'G' || conv == 'E') {
            char* endp = nullptr;
            std::string sub;
            const char* parse_src = inp;
            if (width > 0) {
                sub.assign(inp, strnlen(inp, width));
                parse_src = sub.c_str();
            }
            double val = std::strtod(parse_src, &endp);
            if (endp == parse_src) break;
            inp += (endp - parse_src);
            if (!suppress) {
                uint32_t dst = next_ptr();
                if (is_long) gmem.Write<double>(dst, val);
                else gmem.Write<float>(dst, static_cast<float>(val));
                ++assigned;
            }
        } else if (conv == 's') {
            std::string tok;
            int rem = width > 0 ? width : 65536;
            while (*inp && !std::isspace(static_cast<unsigned char>(*inp)) && rem-- > 0) {
                tok.push_back(*inp++);
            }
            if (tok.empty()) break;
            if (!suppress) {
                uint32_t dst = next_ptr();
                if (void* p = gmem.GuestToHost(dst)) {
                    std::memcpy(p, tok.c_str(), tok.size() + 1);
                }
                ++assigned;
            }
        } else if (conv == 'c') {
            int cnt = width > 0 ? width : 1;
            if (!*inp) break;
            if (!suppress) {
                uint32_t dst = next_ptr();
                char* p = static_cast<char*>(gmem.GuestToHost(dst));
                for (int i = 0; i < cnt && *inp; ++i) {
                    if (p) p[i] = *inp;
                    ++inp;
                }
                ++assigned;
            } else {
                for (int i = 0; i < cnt && *inp; ++i) ++inp;
            }
        } else if (conv == '[') {
            bool invert = false;
            if (*f == '^') { invert = true; ++f; }
            std::string chars;
            if (*f == ']') { chars.push_back(*f++); }
            while (*f && *f != ']') chars.push_back(*f++);
            if (*f == ']') ++f;
            std::string tok;
            int rem = width > 0 ? width : 65536;
            while (*inp && rem-- > 0) {
                bool in_set = (chars.find(*inp) != std::string::npos);
                if (in_set == invert) break;
                tok.push_back(*inp++);
            }
            if (tok.empty()) break;
            if (!suppress) {
                uint32_t dst = next_ptr();
                if (void* p = gmem.GuestToHost(dst)) {
                    std::memcpy(p, tok.c_str(), tok.size() + 1);
                }
                ++assigned;
            }
        } else {
            break;
        }
    }
    return assigned;
}

// Guest pthread / mutex / cond / TLS support
struct GuestMutexEntry {
    pthread_mutex_t mtx = PTHREAD_MUTEX_INITIALIZER;
    bool initialized = false;
};
struct GuestCondEntry {
    pthread_cond_t cond = PTHREAD_COND_INITIALIZER;
    bool initialized = false;
};
struct GuestThreadSpawnArg {
    uint32_t start_routine_va;
    uint32_t arg_va;
};

std::mutex g_pthread_map_mutex;
std::unordered_map<uint32_t, GuestMutexEntry*> g_mutexes;
std::unordered_map<uint32_t, GuestCondEntry*> g_conds;
std::unordered_map<uint32_t, pthread_t> g_threads;
std::atomic<uint64_t> g_mutex_epoch{1};
constexpr uint32_t kMaxTlsKeys = 1024;
pthread_key_t g_tls_key_arr[kMaxTlsKeys]{};
std::atomic<bool> g_tls_key_valid[kMaxTlsKeys]{};
uint32_t g_next_thread_id = 0x100;
uint32_t g_next_tls_key = 1;

pthread_mutex_t* GetOrInitMutex(uint32_t guest_va, int kind = PTHREAD_MUTEX_DEFAULT) {
    struct MutexCacheSlot {
        uint32_t va = 0;
        pthread_mutex_t* mtx = nullptr;
    };
    struct ThreadMutexCache {
        uint64_t epoch = 0;
        MutexCacheSlot slots[8]{};
    };
    static thread_local ThreadMutexCache t_cache;

    uint64_t cur_epoch = g_mutex_epoch.load(std::memory_order_acquire);
    if (t_cache.epoch != cur_epoch) {
        for (auto& s : t_cache.slots) { s.va = 0; s.mtx = nullptr; }
        t_cache.epoch = cur_epoch;
    }
    uint32_t idx = (guest_va >> 2) & 7u;
    if (kind == PTHREAD_MUTEX_DEFAULT && t_cache.slots[idx].va == guest_va && t_cache.slots[idx].mtx) {
        return t_cache.slots[idx].mtx;
    }

    pthread_mutex_t* res = nullptr;
    {
        std::lock_guard<std::mutex> lk(g_pthread_map_mutex);
        auto*& entry = g_mutexes[guest_va];
        if (!entry) {
            entry = new GuestMutexEntry();
            // Check static Darwin initializer magic (0x32AAABA7 = PTHREAD_MUTEX_INITIALIZER) or recursive
            pthread_mutexattr_t attr;
            pthread_mutexattr_init(&attr);
            pthread_mutexattr_settype(&attr, kind);
            pthread_mutex_init(&entry->mtx, &attr);
            pthread_mutexattr_destroy(&attr);
            entry->initialized = true;
        }
        res = &entry->mtx;
    }
    t_cache.slots[idx] = {guest_va, res};
    return res;
}

pthread_cond_t* GetOrInitCond(uint32_t guest_va) {
    std::lock_guard<std::mutex> lk(g_pthread_map_mutex);
    auto*& entry = g_conds[guest_va];
    if (!entry) {
        entry = new GuestCondEntry();
        pthread_cond_init(&entry->cond, nullptr);
        entry->initialized = true;
    }
    return &entry->cond;
}

void* GuestThreadTrampoline(void* p) {
    auto* info = static_cast<GuestThreadSpawnArg*>(p);
    uint32_t fn = info->start_routine_va;
    uint32_t arg = info->arg_va;
    delete info;
    uint32_t res = CpuRuntime::Instance().CallGuestFunc(fn, {arg});
    return reinterpret_cast<void*>(static_cast<uintptr_t>(res));
}

void DoStrtod(ThunkContext& ctx) {
    const char* s = static_cast<const char*>(ctx.ArgHostPtr(0));
    uint32_t end_va = ctx.ArgU32(1);
    char* endp = nullptr;
    double d = s ? std::strtod(s, &endp) : 0.0;
    if (end_va && endp && s) {
        GuestMemory::Instance().Write<uint32_t>(end_va, ctx.ArgU32(0) + static_cast<uint32_t>(endp - s));
    }
    ctx.ReturnF64(d);
}

void DoCondTimedWait(ThunkContext& ctx) {
    auto& gmem = GuestMemory::Instance();
    pthread_cond_t* c = GetOrInitCond(ctx.ArgU32(0));
    pthread_mutex_t* m = GetOrInitMutex(ctx.ArgU32(1));
    uint32_t ts_va = ctx.ArgU32(2);
    struct timespec ts{};
    ts.tv_sec = gmem.Read<int32_t>(ts_va + 0);
    ts.tv_nsec = gmem.Read<int32_t>(ts_va + 4);
    ctx.ReturnI32(pthread_cond_timedwait(c, m, &ts));
}

} // namespace

void RegisterLibcThunks(CpuRuntime& rt) {
    auto& gmem = GuestMemory::Instance();

    // Synthetic data globals
    g_errno_va = rt.RegisterDataSymbol("___error_slot", 16, 4);
    g_sF_va = rt.RegisterDataSymbol("___sF", kGuestFileSize * 3, 16);
    g_stdinp_va = rt.RegisterDataSymbol("___stdinp", 4, 4);
    g_stdoutp_va = rt.RegisterDataSymbol("___stdoutp", 4, 4);
    g_stderrp_va = rt.RegisterDataSymbol("___stderrp", 4, 4);
    gmem.Write<uint32_t>(g_stdinp_va, g_sF_va);
    gmem.Write<uint32_t>(g_stdoutp_va, g_sF_va + kGuestFileSize);
    gmem.Write<uint32_t>(g_stderrp_va, g_sF_va + 2 * kGuestFileSize);

    g_tm_va = gmem.AllocData(64, 8);

    // 32-bit Darwin _RuneLocale: __runetype @ 52 (0x34), __maplower @ 0x434, __mapupper @ 0x834
    uint32_t rune_va = rt.RegisterDataSymbol("__DefaultRuneLocale", 4224, 16);
    for (int ch = 0; ch < 256; ++ch) {
        uint32_t mask = 0;
        if (ch < 128) {
            if (std::isalpha(ch)) mask |= 0x00000100u;
            if (std::iscntrl(ch)) mask |= 0x00000200u;
            if (std::isdigit(ch)) mask |= 0x00000400u;
            if (std::isgraph(ch)) mask |= 0x00000800u;
            if (std::islower(ch)) mask |= 0x00001000u;
            if (std::isprint(ch)) mask |= 0x40040000u; // _CTYPE_R | _CTYPE_SW1
            if (std::ispunct(ch)) mask |= 0x00002000u;
            if (std::isspace(ch)) mask |= 0x00004000u;
            if (std::isupper(ch)) mask |= 0x00008000u;
            if (std::isxdigit(ch)) mask |= 0x00010000u;
            if (ch == ' ' || ch == '\t') mask |= 0x00020000u;
        }
        gmem.Write<uint32_t>(rune_va + 52u + static_cast<uint32_t>(ch) * 4u, mask);
        gmem.Write<int32_t>(rune_va + 52u + 1024u + static_cast<uint32_t>(ch) * 4u, ch < 128 ? std::tolower(ch) : ch);
        gmem.Write<int32_t>(rune_va + 52u + 2048u + static_cast<uint32_t>(ch) * 4u, ch < 128 ? std::toupper(ch) : ch);
    }

    uint32_t guard_va = rt.RegisterDataSymbol("___stack_chk_guard", 4, 4);
    gmem.Write<uint32_t>(guard_va, 0xDEADBAADu);

    g_lconv_va = gmem.AllocData(64, 4);
    gmem.Write<uint32_t>(g_lconv_va + 0, gmem.AllocString("."));
    gmem.Write<uint32_t>(g_lconv_va + 4, gmem.AllocString(""));
    g_passwd_va = gmem.AllocData(64, 4);

    // Allocators & memory
    rt.RegisterThunk("_malloc", [](ThunkContext& ctx) {
        ctx.ReturnU32(GuestMemory::Instance().Malloc(ctx.ArgU32(0)));
    });
    rt.RegisterThunk("_calloc", [](ThunkContext& ctx) {
        ctx.ReturnU32(GuestMemory::Instance().Calloc(ctx.ArgU32(0), ctx.ArgU32(1)));
    });
    rt.RegisterThunk("_realloc", [](ThunkContext& ctx) {
        ctx.ReturnU32(GuestMemory::Instance().Realloc(ctx.ArgU32(0), ctx.ArgU32(1)));
    });
    rt.RegisterThunk("_free", [](ThunkContext& ctx) {
        GuestMemory::Instance().Free(ctx.ArgU32(0));
    });
    rt.RegisterThunk("_posix_memalign", [](ThunkContext& ctx) {
        auto& gmem = GuestMemory::Instance();
        uint32_t memptr_va = ctx.ArgU32(0);
        uint32_t align = ctx.ArgU32(1);
        uint32_t size = ctx.ArgU32(2);
        uint32_t p = gmem.MallocAligned(size, align);
        if (!p) { ctx.ReturnI32(ENOMEM); return; }
        gmem.Write<uint32_t>(memptr_va, p);
        ctx.ReturnI32(0);
    });
    rt.RegisterThunk("_NSAllocateMemoryPages", [](ThunkContext& ctx) {
        ctx.ReturnU32(GuestMemory::Instance().MallocAligned(ctx.ArgU32(0), 4096));
    });
    rt.RegisterThunk("_NSDeallocateMemoryPages", [](ThunkContext& ctx) {
        GuestMemory::Instance().Free(ctx.ArgU32(0));
    });

    auto do_memcpy = [](ThunkContext& ctx) {
        uint32_t dst_va = ctx.ArgU32(0);
        void* dst = ctx.ArgHostPtr(0);
        const void* src = ctx.ArgHostPtr(1);
        uint32_t n = ctx.ArgU32(2);
        if (dst && src && n) std::memcpy(dst, src, n);
        ctx.ReturnU32(dst_va);
    };
    rt.RegisterThunk("_memcpy", do_memcpy);
    rt.RegisterThunk("___memcpy_chk", do_memcpy);
    rt.RegisterThunk("_memmove", [](ThunkContext& ctx) {
        uint32_t dst_va = ctx.ArgU32(0);
        void* dst = ctx.ArgHostPtr(0);
        const void* src = ctx.ArgHostPtr(1);
        uint32_t n = ctx.ArgU32(2);
        if (dst && src && n) std::memmove(dst, src, n);
        ctx.ReturnU32(dst_va);
    });
    rt.RegisterThunk("_memset", [](ThunkContext& ctx) {
        uint32_t dst_va = ctx.ArgU32(0);
        void* dst = ctx.ArgHostPtr(0);
        int c = ctx.ArgI32(1);
        uint32_t n = ctx.ArgU32(2);
        if (dst && n) std::memset(dst, c, n);
        ctx.ReturnU32(dst_va);
    });
    rt.RegisterThunk("_memset_pattern16", [](ThunkContext& ctx) {
        uint8_t* dst = static_cast<uint8_t*>(ctx.ArgHostPtr(0));
        const uint8_t* pat = static_cast<const uint8_t*>(ctx.ArgHostPtr(1));
        uint32_t n = ctx.ArgU32(2);
        if (dst && pat) {
            for (uint32_t i = 0; i < n; ++i) dst[i] = pat[i & 15u];
        }
    });
    rt.RegisterThunk("_memcmp", [](ThunkContext& ctx) {
        const void* a = ctx.ArgHostPtr(0);
        const void* b = ctx.ArgHostPtr(1);
        uint32_t n = ctx.ArgU32(2);
        ctx.ReturnI32((a && b && n) ? std::memcmp(a, b, n) : 0);
    });
    rt.RegisterThunk("_memchr", [](ThunkContext& ctx) {
        const void* s = ctx.ArgHostPtr(0);
        int c = ctx.ArgI32(1);
        uint32_t n = ctx.ArgU32(2);
        const void* r = (s && n) ? std::memchr(s, c, n) : nullptr;
        ctx.ReturnU32(r ? GuestMemory::Instance().HostToGuest(r) : 0);
    });

    // String & CType
    rt.RegisterThunk("_strlen", [](ThunkContext& ctx) {
        const char* s = static_cast<const char*>(ctx.ArgHostPtr(0));
        ctx.ReturnU32(s ? static_cast<uint32_t>(std::strlen(s)) : 0);
    });
    rt.RegisterThunk("_strcpy", [](ThunkContext& ctx) {
        uint32_t dst_va = ctx.ArgU32(0);
        char* dst = static_cast<char*>(ctx.ArgHostPtr(0));
        const char* src = static_cast<const char*>(ctx.ArgHostPtr(1));
        if (dst && src) std::strcpy(dst, src);
        ctx.ReturnU32(dst_va);
    });
    auto do_strncpy = [](ThunkContext& ctx) {
        uint32_t dst_va = ctx.ArgU32(0);
        char* dst = static_cast<char*>(ctx.ArgHostPtr(0));
        const char* src = static_cast<const char*>(ctx.ArgHostPtr(1));
        uint32_t n = ctx.ArgU32(2);
        if (dst && src && n) std::strncpy(dst, src, n);
        ctx.ReturnU32(dst_va);
    };
    rt.RegisterThunk("_strncpy", do_strncpy);
    rt.RegisterThunk("___strncpy_chk", do_strncpy);
    auto do_strcat = [](ThunkContext& ctx) {
        uint32_t dst_va = ctx.ArgU32(0);
        char* dst = static_cast<char*>(ctx.ArgHostPtr(0));
        const char* src = static_cast<const char*>(ctx.ArgHostPtr(1));
        if (dst && src) std::strcat(dst, src);
        ctx.ReturnU32(dst_va);
    };
    rt.RegisterThunk("___strcat_chk", do_strcat);
    auto do_strncat = [](ThunkContext& ctx) {
        uint32_t dst_va = ctx.ArgU32(0);
        char* dst = static_cast<char*>(ctx.ArgHostPtr(0));
        const char* src = static_cast<const char*>(ctx.ArgHostPtr(1));
        uint32_t n = ctx.ArgU32(2);
        if (dst && src) std::strncat(dst, src, n);
        ctx.ReturnU32(dst_va);
    };
    rt.RegisterThunk("_strncat", do_strncat);
    rt.RegisterThunk("___strncat_chk", do_strncat);
    rt.RegisterThunk("_strlcpy", [](ThunkContext& ctx) {
        char* dst = static_cast<char*>(ctx.ArgHostPtr(0));
        const char* src = static_cast<const char*>(ctx.ArgHostPtr(1));
        uint32_t n = ctx.ArgU32(2);
        ctx.ReturnU32((dst && src) ? static_cast<uint32_t>(strlcpy(dst, src, n)) : 0);
    });
    rt.RegisterThunk("_strcmp", [](ThunkContext& ctx) {
        const char* a = static_cast<const char*>(ctx.ArgHostPtr(0));
        const char* b = static_cast<const char*>(ctx.ArgHostPtr(1));
        ctx.ReturnI32(std::strcmp(a ? a : "", b ? b : ""));
    });
    rt.RegisterThunk("_strcoll", [](ThunkContext& ctx) {
        const char* a = static_cast<const char*>(ctx.ArgHostPtr(0));
        const char* b = static_cast<const char*>(ctx.ArgHostPtr(1));
        ctx.ReturnI32(std::strcoll(a ? a : "", b ? b : ""));
    });
    rt.RegisterThunk("_strncmp", [](ThunkContext& ctx) {
        const char* a = static_cast<const char*>(ctx.ArgHostPtr(0));
        const char* b = static_cast<const char*>(ctx.ArgHostPtr(1));
        ctx.ReturnI32(std::strncmp(a ? a : "", b ? b : "", ctx.ArgU32(2)));
    });
    rt.RegisterThunk("_strcasecmp", [](ThunkContext& ctx) {
        const char* a = static_cast<const char*>(ctx.ArgHostPtr(0));
        const char* b = static_cast<const char*>(ctx.ArgHostPtr(1));
        ctx.ReturnI32(strcasecmp(a ? a : "", b ? b : ""));
    });
    rt.RegisterThunk("_strncasecmp", [](ThunkContext& ctx) {
        const char* a = static_cast<const char*>(ctx.ArgHostPtr(0));
        const char* b = static_cast<const char*>(ctx.ArgHostPtr(1));
        ctx.ReturnI32(strncasecmp(a ? a : "", b ? b : "", ctx.ArgU32(2)));
    });
    rt.RegisterThunk("_strchr", [](ThunkContext& ctx) {
        const char* s = static_cast<const char*>(ctx.ArgHostPtr(0));
        const char* r = s ? std::strchr(s, ctx.ArgI32(1)) : nullptr;
        ctx.ReturnU32(r ? GuestMemory::Instance().HostToGuest(r) : 0);
    });
    rt.RegisterThunk("_strrchr", [](ThunkContext& ctx) {
        const char* s = static_cast<const char*>(ctx.ArgHostPtr(0));
        const char* r = s ? std::strrchr(s, ctx.ArgI32(1)) : nullptr;
        ctx.ReturnU32(r ? GuestMemory::Instance().HostToGuest(r) : 0);
    });
    rt.RegisterThunk("_strstr", [](ThunkContext& ctx) {
        const char* a = static_cast<const char*>(ctx.ArgHostPtr(0));
        const char* b = static_cast<const char*>(ctx.ArgHostPtr(1));
        const char* r = (a && b) ? std::strstr(a, b) : nullptr;
        ctx.ReturnU32(r ? GuestMemory::Instance().HostToGuest(r) : 0);
    });
    rt.RegisterThunk("_strpbrk", [](ThunkContext& ctx) {
        const char* a = static_cast<const char*>(ctx.ArgHostPtr(0));
        const char* b = static_cast<const char*>(ctx.ArgHostPtr(1));
        const char* r = (a && b) ? std::strpbrk(a, b) : nullptr;
        ctx.ReturnU32(r ? GuestMemory::Instance().HostToGuest(r) : 0);
    });
    rt.RegisterThunk("_strcspn", [](ThunkContext& ctx) {
        const char* a = static_cast<const char*>(ctx.ArgHostPtr(0));
        const char* b = static_cast<const char*>(ctx.ArgHostPtr(1));
        ctx.ReturnU32((a && b) ? static_cast<uint32_t>(std::strcspn(a, b)) : 0);
    });
    rt.RegisterThunk("_strspn", [](ThunkContext& ctx) {
        const char* a = static_cast<const char*>(ctx.ArgHostPtr(0));
        const char* b = static_cast<const char*>(ctx.ArgHostPtr(1));
        ctx.ReturnU32((a && b) ? static_cast<uint32_t>(std::strspn(a, b)) : 0);
    });
    rt.RegisterThunk("_wcslen", [](ThunkContext& ctx) {
        const uint32_t* w = static_cast<const uint32_t*>(ctx.ArgHostPtr(0));
        uint32_t n = 0;
        if (w) while (w[n] != 0) ++n;
        ctx.ReturnU32(n);
    });
    rt.RegisterThunk("_wcsncpy", [](ThunkContext& ctx) {
        uint32_t dst_va = ctx.ArgU32(0);
        uint32_t* dst = static_cast<uint32_t*>(ctx.ArgHostPtr(0));
        const uint32_t* src = static_cast<const uint32_t*>(ctx.ArgHostPtr(1));
        uint32_t n = ctx.ArgU32(2);
        if (dst && src) {
            uint32_t i = 0;
            for (; i < n && src[i]; ++i) dst[i] = src[i];
            for (; i < n; ++i) dst[i] = 0;
        }
        ctx.ReturnU32(dst_va);
    });
    rt.RegisterThunk("___tolower", [](ThunkContext& ctx) { ctx.ReturnI32(std::tolower(ctx.ArgI32(0))); });
    rt.RegisterThunk("___toupper", [](ThunkContext& ctx) { ctx.ReturnI32(std::toupper(ctx.ArgI32(0))); });
    rt.RegisterThunk("___maskrune", [](ThunkContext& ctx) {
        int c = ctx.ArgI32(0);
        uint32_t f = ctx.ArgU32(1);
        uint32_t mask = 0;
        if (c >= 0 && c < 128) {
            if (std::isalpha(c)) mask |= 0x00000100u;
            if (std::iscntrl(c)) mask |= 0x00000200u;
            if (std::isdigit(c)) mask |= 0x00000400u;
            if (std::isgraph(c)) mask |= 0x00000800u;
            if (std::islower(c)) mask |= 0x00001000u;
            if (std::isprint(c)) mask |= 0x00040000u;
            if (std::ispunct(c)) mask |= 0x00002000u;
            if (std::isspace(c)) mask |= 0x00004000u;
            if (std::isupper(c)) mask |= 0x00008000u;
            if (std::isxdigit(c)) mask |= 0x00010000u;
        }
        ctx.ReturnU32(mask & f);
    });
    rt.RegisterThunk("_localeconv", [](ThunkContext& ctx) { ctx.ReturnU32(g_lconv_va); });
    rt.RegisterThunk("_setlocale", [](ThunkContext& ctx) {
        const char* loc = ctx.ArgU32(1) ? static_cast<const char*>(ctx.ArgHostPtr(1)) : nullptr;
        const char* r = std::setlocale(ctx.ArgI32(0), loc);
        ctx.ReturnU32(r ? GuestMemory::Instance().AllocString(r) : 0);
    });
    rt.RegisterThunk("_strerror$UNIX2003", [](ThunkContext& ctx) {
        ctx.ReturnU32(GuestMemory::Instance().AllocString(std::strerror(ctx.ArgI32(0))));
    });

    // Number conversions
    rt.RegisterThunk("_atoi", [](ThunkContext& ctx) {
        const char* s = static_cast<const char*>(ctx.ArgHostPtr(0));
        ctx.ReturnI32(s ? std::atoi(s) : 0);
    });
    rt.RegisterThunk("_atol", [](ThunkContext& ctx) {
        const char* s = static_cast<const char*>(ctx.ArgHostPtr(0));
        ctx.ReturnI32(s ? static_cast<int32_t>(std::atol(s)) : 0);
    });
    rt.RegisterThunk("_atof", [](ThunkContext& ctx) {
        const char* s = static_cast<const char*>(ctx.ArgHostPtr(0));
        ctx.ReturnF64(s ? std::atof(s) : 0.0);
    });
    rt.RegisterThunk("_strtod", DoStrtod);
    rt.RegisterThunk("_strtod$UNIX2003", DoStrtod);
    rt.RegisterThunk("_strtol", [](ThunkContext& ctx) {
        const char* s = static_cast<const char*>(ctx.ArgHostPtr(0));
        uint32_t end_va = ctx.ArgU32(1);
        char* endp = nullptr;
        long v = s ? std::strtol(s, &endp, ctx.ArgI32(2)) : 0;
        if (end_va && endp && s) {
            GuestMemory::Instance().Write<uint32_t>(end_va, ctx.ArgU32(0) + static_cast<uint32_t>(endp - s));
        }
        ctx.ReturnI32(static_cast<int32_t>(v));
    });
    rt.RegisterThunk("_strtoul", [](ThunkContext& ctx) {
        const char* s = static_cast<const char*>(ctx.ArgHostPtr(0));
        uint32_t end_va = ctx.ArgU32(1);
        char* endp = nullptr;
        unsigned long v = s ? std::strtoul(s, &endp, ctx.ArgI32(2)) : 0;
        if (end_va && endp && s) {
            GuestMemory::Instance().Write<uint32_t>(end_va, ctx.ArgU32(0) + static_cast<uint32_t>(endp - s));
        }
        ctx.ReturnU32(static_cast<uint32_t>(v));
    });
    rt.RegisterThunk("_strtoull", [](ThunkContext& ctx) {
        const char* s = static_cast<const char*>(ctx.ArgHostPtr(0));
        uint32_t end_va = ctx.ArgU32(1);
        char* endp = nullptr;
        unsigned long long v = s ? std::strtoull(s, &endp, ctx.ArgI32(2)) : 0;
        if (end_va && endp && s) {
            GuestMemory::Instance().Write<uint32_t>(end_va, ctx.ArgU32(0) + static_cast<uint32_t>(endp - s));
        }
        ctx.ReturnU64(static_cast<uint64_t>(v));
    });

    // libgcc_s 64-bit integer div/mod
    rt.RegisterThunk("___divdi3", [](ThunkContext& ctx) {
        int64_t a = static_cast<int64_t>(ctx.ArgU64(0));
        int64_t b = static_cast<int64_t>(ctx.ArgU64(2));
        ctx.ReturnU64(b ? static_cast<uint64_t>(a / b) : 0);
    });
    rt.RegisterThunk("___moddi3", [](ThunkContext& ctx) {
        int64_t a = static_cast<int64_t>(ctx.ArgU64(0));
        int64_t b = static_cast<int64_t>(ctx.ArgU64(2));
        ctx.ReturnU64(b ? static_cast<uint64_t>(a % b) : 0);
    });
    rt.RegisterThunk("___udivdi3", [](ThunkContext& ctx) {
        uint64_t a = ctx.ArgU64(0);
        uint64_t b = ctx.ArgU64(2);
        ctx.ReturnU64(b ? (a / b) : 0);
    });
    rt.RegisterThunk("___umoddi3", [](ThunkContext& ctx) {
        uint64_t a = ctx.ArgU64(0);
        uint64_t b = ctx.ArgU64(2);
        ctx.ReturnU64(b ? (a % b) : 0);
    });

    // Formatted IO
    rt.RegisterThunk("_printf", [](ThunkContext& ctx) {
        const char* fmt = static_cast<const char*>(ctx.ArgHostPtr(0));
        std::string s = FormatGuestPrintf(fmt, ctx.esp + 8u);
        std::fwrite(s.data(), 1, s.size(), stdout);
        ctx.ReturnI32(static_cast<int32_t>(s.size()));
    });
    rt.RegisterThunk("_fprintf", [](ThunkContext& ctx) {
        FILE* f = ResolveGuestFile(ctx.ArgU32(0));
        const char* fmt = static_cast<const char*>(ctx.ArgHostPtr(1));
        std::string s = FormatGuestPrintf(fmt, ctx.esp + 12u);
        if (f) std::fwrite(s.data(), 1, s.size(), f);
        ctx.ReturnI32(static_cast<int32_t>(s.size()));
    });
    rt.RegisterThunk("_sprintf", [](ThunkContext& ctx) {
        char* dst = static_cast<char*>(ctx.ArgHostPtr(0));
        const char* fmt = static_cast<const char*>(ctx.ArgHostPtr(1));
        std::string s = FormatGuestPrintf(fmt, ctx.esp + 12u);
        if (dst) std::memcpy(dst, s.c_str(), s.size() + 1);
        ctx.ReturnI32(static_cast<int32_t>(s.size()));
    });
    rt.RegisterThunk("___sprintf_chk", [](ThunkContext& ctx) {
        char* dst = static_cast<char*>(ctx.ArgHostPtr(0));
        const char* fmt = static_cast<const char*>(ctx.ArgHostPtr(3));
        std::string s = FormatGuestPrintf(fmt, ctx.esp + 20u);
        if (dst) std::memcpy(dst, s.c_str(), s.size() + 1);
        ctx.ReturnI32(static_cast<int32_t>(s.size()));
    });
    rt.RegisterThunk("_snprintf", [](ThunkContext& ctx) {
        char* dst = static_cast<char*>(ctx.ArgHostPtr(0));
        uint32_t n = ctx.ArgU32(1);
        const char* fmt = static_cast<const char*>(ctx.ArgHostPtr(2));
        std::string s = FormatGuestPrintf(fmt, ctx.esp + 16u);
        if (dst && n > 0) {
            size_t copy_n = std::min<size_t>(s.size(), n - 1);
            std::memcpy(dst, s.data(), copy_n);
            dst[copy_n] = '\0';
        }
        ctx.ReturnI32(static_cast<int32_t>(s.size()));
    });
    rt.RegisterThunk("___snprintf_chk", [](ThunkContext& ctx) {
        char* dst = static_cast<char*>(ctx.ArgHostPtr(0));
        uint32_t n = ctx.ArgU32(1);
        const char* fmt = static_cast<const char*>(ctx.ArgHostPtr(4));
        std::string s = FormatGuestPrintf(fmt, ctx.esp + 24u);
        if (dst && n > 0) {
            size_t copy_n = std::min<size_t>(s.size(), n - 1);
            std::memcpy(dst, s.data(), copy_n);
            dst[copy_n] = '\0';
        }
        ctx.ReturnI32(static_cast<int32_t>(s.size()));
    });
    rt.RegisterThunk("_vsprintf", [](ThunkContext& ctx) {
        char* dst = static_cast<char*>(ctx.ArgHostPtr(0));
        const char* fmt = static_cast<const char*>(ctx.ArgHostPtr(1));
        std::string s = FormatGuestPrintf(fmt, ctx.ArgU32(2));
        if (dst) std::memcpy(dst, s.c_str(), s.size() + 1);
        ctx.ReturnI32(static_cast<int32_t>(s.size()));
    });
    rt.RegisterThunk("_vsnprintf", [](ThunkContext& ctx) {
        char* dst = static_cast<char*>(ctx.ArgHostPtr(0));
        uint32_t n = ctx.ArgU32(1);
        const char* fmt = static_cast<const char*>(ctx.ArgHostPtr(2));
        std::string s = FormatGuestPrintf(fmt, ctx.ArgU32(3));
        if (dst && n > 0) {
            size_t copy_n = std::min<size_t>(s.size(), n - 1);
            std::memcpy(dst, s.data(), copy_n);
            dst[copy_n] = '\0';
        }
        ctx.ReturnI32(static_cast<int32_t>(s.size()));
    });
    rt.RegisterThunk("___vsnprintf_chk", [](ThunkContext& ctx) {
        char* dst = static_cast<char*>(ctx.ArgHostPtr(0));
        uint32_t n = ctx.ArgU32(1);
        const char* fmt = static_cast<const char*>(ctx.ArgHostPtr(4));
        std::string s = FormatGuestPrintf(fmt, ctx.ArgU32(5));
        if (dst && n > 0) {
            size_t copy_n = std::min<size_t>(s.size(), n - 1);
            std::memcpy(dst, s.data(), copy_n);
            dst[copy_n] = '\0';
        }
        ctx.ReturnI32(static_cast<int32_t>(s.size()));
    });
    rt.RegisterThunk("_vswprintf", [](ThunkContext& ctx) {
        // Basic ASCII fallback for vswprintf
        uint32_t* dst = static_cast<uint32_t*>(ctx.ArgHostPtr(0));
        uint32_t n = ctx.ArgU32(1);
        const uint32_t* wfmt = static_cast<const uint32_t*>(ctx.ArgHostPtr(2));
        std::string fmt;
        if (wfmt) {
            for (int i = 0; wfmt[i]; ++i) fmt.push_back(static_cast<char>(wfmt[i] & 0x7F));
        }
        std::string s = FormatGuestPrintf(fmt.c_str(), ctx.ArgU32(3));
        if (dst && n > 0) {
            size_t copy_n = std::min<size_t>(s.size(), n - 1);
            for (size_t i = 0; i < copy_n; ++i) dst[i] = static_cast<uint8_t>(s[i]);
            dst[copy_n] = 0;
        }
        ctx.ReturnI32(static_cast<int32_t>(s.size()));
    });
    rt.RegisterThunk("_sscanf", [](ThunkContext& ctx) {
        std::string src = ctx.ArgString(0);
        const char* fmt = static_cast<const char*>(ctx.ArgHostPtr(1));
        ctx.ReturnI32(GuestSscanfImpl(src, fmt, ctx.esp + 12u));
    });
    rt.RegisterThunk("_fscanf", [](ThunkContext& ctx) {
        FILE* f = ResolveGuestFile(ctx.ArgU32(0));
        const char* fmt = static_cast<const char*>(ctx.ArgHostPtr(1));
        if (!f) { ctx.ReturnI32(-1); return; }
        char line[4096];
        if (!std::fgets(line, sizeof(line), f)) { ctx.ReturnI32(-1); return; }
        ctx.ReturnI32(GuestSscanfImpl(line, fmt, ctx.esp + 12u));
    });

    // Stdio FILE*
    rt.RegisterThunk("_fopen", [](ThunkContext& ctx) {
        std::string path = ctx.ArgString(0);
        std::string mode = ctx.ArgString(1);
        FILE* f = std::fopen(path.c_str(), mode.c_str());
        if (!f) SetGuestErrno(errno);
        ctx.ReturnU32(RegisterHostFile(f));
    });
    rt.RegisterThunk("_fdopen", [](ThunkContext& ctx) {
        FILE* f = fdopen(ctx.ArgI32(0), ctx.ArgString(1).c_str());
        if (!f) SetGuestErrno(errno);
        ctx.ReturnU32(RegisterHostFile(f));
    });
    rt.RegisterThunk("_fclose", [](ThunkContext& ctx) {
        uint32_t f_va = ctx.ArgU32(0);
        FILE* f = ResolveGuestFile(f_va);
        if (!f) { ctx.ReturnI32(-1); return; }
        int r = (f == stdin || f == stdout || f == stderr) ? 0 : std::fclose(f);
        std::lock_guard<std::mutex> lk(g_io_mutex);
        g_guest_files.erase(f_va);
        ctx.ReturnI32(r);
    });
    rt.RegisterThunk("_fread", [](ThunkContext& ctx) {
        void* ptr = ctx.ArgHostPtr(0);
        uint32_t sz = ctx.ArgU32(1);
        uint32_t nm = ctx.ArgU32(2);
        FILE* f = ResolveGuestFile(ctx.ArgU32(3));
        ctx.ReturnU32((ptr && f) ? static_cast<uint32_t>(std::fread(ptr, sz, nm, f)) : 0);
    });
    auto do_fwrite = [](ThunkContext& ctx) {
        const void* ptr = ctx.ArgHostPtr(0);
        uint32_t sz = ctx.ArgU32(1);
        uint32_t nm = ctx.ArgU32(2);
        FILE* f = ResolveGuestFile(ctx.ArgU32(3));
        ctx.ReturnU32((ptr && f) ? static_cast<uint32_t>(std::fwrite(ptr, sz, nm, f)) : 0);
    };
    rt.RegisterThunk("_fwrite", do_fwrite);
    rt.RegisterThunk("_fwrite$UNIX2003", do_fwrite);
    rt.RegisterThunk("_fseek", [](ThunkContext& ctx) {
        FILE* f = ResolveGuestFile(ctx.ArgU32(0));
        int r = f ? std::fseek(f, ctx.ArgI32(1), ctx.ArgI32(2)) : -1;
        if (r != 0) SetGuestErrno(errno);
        ctx.ReturnI32(r);
    });
    rt.RegisterThunk("_ftell", [](ThunkContext& ctx) {
        FILE* f = ResolveGuestFile(ctx.ArgU32(0));
        ctx.ReturnI32(f ? static_cast<int32_t>(std::ftell(f)) : -1);
    });
    rt.RegisterThunk("_fflush", [](ThunkContext& ctx) {
        uint32_t va = ctx.ArgU32(0);
        FILE* f = va ? ResolveGuestFile(va) : nullptr;
        ctx.ReturnI32(std::fflush(f));
    });
    rt.RegisterThunk("_feof", [](ThunkContext& ctx) {
        FILE* f = ResolveGuestFile(ctx.ArgU32(0));
        ctx.ReturnI32(f ? std::feof(f) : 1);
    });
    rt.RegisterThunk("_ferror", [](ThunkContext& ctx) {
        FILE* f = ResolveGuestFile(ctx.ArgU32(0));
        ctx.ReturnI32(f ? std::ferror(f) : 1);
    });
    rt.RegisterThunk("_clearerr", [](ThunkContext& ctx) {
        if (FILE* f = ResolveGuestFile(ctx.ArgU32(0))) std::clearerr(f);
    });
    rt.RegisterThunk("_rewind", [](ThunkContext& ctx) {
        if (FILE* f = ResolveGuestFile(ctx.ArgU32(0))) std::rewind(f);
    });
    rt.RegisterThunk("_fgets", [](ThunkContext& ctx) {
        uint32_t s_va = ctx.ArgU32(0);
        char* s = static_cast<char*>(ctx.ArgHostPtr(0));
        FILE* f = ResolveGuestFile(ctx.ArgU32(2));
        char* r = (s && f) ? std::fgets(s, ctx.ArgI32(1), f) : nullptr;
        ctx.ReturnU32(r ? s_va : 0);
    });
    rt.RegisterThunk("_fputc", [](ThunkContext& ctx) {
        FILE* f = ResolveGuestFile(ctx.ArgU32(1));
        ctx.ReturnI32(f ? std::fputc(ctx.ArgI32(0), f) : -1);
    });
    auto do_fputs = [](ThunkContext& ctx) {
        const char* s = static_cast<const char*>(ctx.ArgHostPtr(0));
        FILE* f = ResolveGuestFile(ctx.ArgU32(1));
        ctx.ReturnI32((s && f) ? std::fputs(s, f) : -1);
    };
    rt.RegisterThunk("_fputs", do_fputs);
    rt.RegisterThunk("_fputs$UNIX2003", do_fputs);
    rt.RegisterThunk("_getc", [](ThunkContext& ctx) {
        FILE* f = ResolveGuestFile(ctx.ArgU32(0));
        ctx.ReturnI32(f ? std::getc(f) : -1);
    });
    rt.RegisterThunk("_ungetc", [](ThunkContext& ctx) {
        FILE* f = ResolveGuestFile(ctx.ArgU32(1));
        ctx.ReturnI32(f ? std::ungetc(ctx.ArgI32(0), f) : -1);
    });

    // POSIX FS & dir
    rt.RegisterThunk("_open$UNIX2003", [](ThunkContext& ctx) {
        int fd = open(ctx.ArgString(0).c_str(), ctx.ArgI32(1), ctx.ArgI32(2));
        if (fd < 0) SetGuestErrno(errno);
        ctx.ReturnI32(fd);
    });
    rt.RegisterThunk("_close$UNIX2003", [](ThunkContext& ctx) {
        int r = close(ctx.ArgI32(0));
        if (r < 0) SetGuestErrno(errno);
        ctx.ReturnI32(r);
    });
    rt.RegisterThunk("_read$UNIX2003", [](ThunkContext& ctx) {
        void* buf = ctx.ArgHostPtr(1);
        ssize_t r = buf ? read(ctx.ArgI32(0), buf, ctx.ArgU32(2)) : -1;
        if (r < 0) SetGuestErrno(errno);
        ctx.ReturnI32(static_cast<int32_t>(r));
    });
    rt.RegisterThunk("_write$UNIX2003", [](ThunkContext& ctx) {
        const void* buf = ctx.ArgHostPtr(1);
        ssize_t r = buf ? write(ctx.ArgI32(0), buf, ctx.ArgU32(2)) : -1;
        if (r < 0) SetGuestErrno(errno);
        ctx.ReturnI32(static_cast<int32_t>(r));
    });
    rt.RegisterThunk("_lseek", [](ThunkContext& ctx) {
        off_t r = lseek(ctx.ArgI32(0), static_cast<off_t>(ctx.ArgU64(1)), ctx.ArgI32(3));
        if (r < 0) SetGuestErrno(errno);
        ctx.ReturnU64(static_cast<uint64_t>(r));
    });
    rt.RegisterThunk("_fsync$UNIX2003", [](ThunkContext& ctx) {
        ctx.ReturnI32(fsync(ctx.ArgI32(0)));
    });
    rt.RegisterThunk("_access", [](ThunkContext& ctx) {
        int r = access(ctx.ArgString(0).c_str(), ctx.ArgI32(1));
        if (r < 0) SetGuestErrno(errno);
        ctx.ReturnI32(r);
    });
    rt.RegisterThunk("_stat", [](ThunkContext& ctx) {
        struct stat st{};
        int r = stat(ctx.ArgString(0).c_str(), &st);
        if (r == 0) WriteDarwin32Stat(ctx.ArgU32(1), st);
        else SetGuestErrno(errno);
        ctx.ReturnI32(r);
    });
    rt.RegisterThunk("_lstat", [](ThunkContext& ctx) {
        struct stat st{};
        int r = lstat(ctx.ArgString(0).c_str(), &st);
        if (r == 0) WriteDarwin32Stat(ctx.ArgU32(1), st);
        else SetGuestErrno(errno);
        ctx.ReturnI32(r);
    });
    rt.RegisterThunk("_fstat", [](ThunkContext& ctx) {
        struct stat st{};
        int r = fstat(ctx.ArgI32(0), &st);
        if (r == 0) WriteDarwin32Stat(ctx.ArgU32(1), st);
        else SetGuestErrno(errno);
        ctx.ReturnI32(r);
    });
    rt.RegisterThunk("_opendir$UNIX2003", [](ThunkContext& ctx) {
        DIR* d = opendir(ctx.ArgString(0).c_str());
        if (!d) { SetGuestErrno(errno); ctx.ReturnU32(0); return; }
        uint32_t h = GuestMemory::Instance().AllocData(280, 8);
        std::lock_guard<std::mutex> lk(g_io_mutex);
        g_guest_dirs[h] = d;
        ++g_next_dir_handle;
        ctx.ReturnU32(h);
    });
    rt.RegisterThunk("_readdir", [](ThunkContext& ctx) {
        auto& gmem = GuestMemory::Instance();
        uint32_t dir_va = ctx.ArgU32(0);
        DIR* d = nullptr;
        {
            std::lock_guard<std::mutex> lk(g_io_mutex);
            auto it = g_guest_dirs.find(dir_va);
            if (it != g_guest_dirs.end()) d = it->second;
        }
        if (!d) { ctx.ReturnU32(0); return; }
        struct dirent* ent = readdir(d);
        if (!ent) { ctx.ReturnU32(0); return; }
        uint32_t ent_va = dir_va + 8; // Scratch dirent right inside dir block (272 bytes)
        gmem.Write<uint32_t>(ent_va + 0, static_cast<uint32_t>(ent->d_ino));
        gmem.Write<uint16_t>(ent_va + 4, 264);
        gmem.Write<uint8_t>(ent_va + 6, ent->d_type);
        size_t nlen = std::min<size_t>(std::strlen(ent->d_name), 255);
        gmem.Write<uint8_t>(ent_va + 7, static_cast<uint8_t>(nlen));
        char* dst = static_cast<char*>(gmem.GuestToHost(ent_va + 8));
        std::memcpy(dst, ent->d_name, nlen);
        dst[nlen] = '\0';
        ctx.ReturnU32(ent_va);
    });
    rt.RegisterThunk("_closedir$UNIX2003", [](ThunkContext& ctx) {
        uint32_t dir_va = ctx.ArgU32(0);
        DIR* d = nullptr;
        {
            std::lock_guard<std::mutex> lk(g_io_mutex);
            auto it = g_guest_dirs.find(dir_va);
            if (it != g_guest_dirs.end()) {
                d = it->second;
                g_guest_dirs.erase(it);
            }
        }
        ctx.ReturnI32(d ? closedir(d) : -1);
    });
    rt.RegisterThunk("_getcwd", [](ThunkContext& ctx) {
        auto& gmem = GuestMemory::Instance();
        uint32_t buf_va = ctx.ArgU32(0);
        uint32_t size = ctx.ArgU32(1);
        char tmp[4096];
        if (!getcwd(tmp, sizeof(tmp))) { SetGuestErrno(errno); ctx.ReturnU32(0); return; }
        if (!buf_va) {
            ctx.ReturnU32(gmem.AllocString(tmp));
        } else {
            char* dst = static_cast<char*>(gmem.GuestToHost(buf_va));
            if (dst && size) strlcpy(dst, tmp, size);
            ctx.ReturnU32(buf_va);
        }
    });
    rt.RegisterThunk("_chdir", [](ThunkContext& ctx) {
        int r = chdir(ctx.ArgString(0).c_str());
        if (r < 0) SetGuestErrno(errno);
        ctx.ReturnI32(r);
    });
    rt.RegisterThunk("_mkdir", [](ThunkContext& ctx) {
        int r = mkdir(ctx.ArgString(0).c_str(), static_cast<mode_t>(ctx.ArgU32(1)));
        if (r < 0) SetGuestErrno(errno);
        ctx.ReturnI32(r);
    });
    rt.RegisterThunk("_remove", [](ThunkContext& ctx) {
        ctx.ReturnI32(std::remove(ctx.ArgString(0).c_str()));
    });
    rt.RegisterThunk("_rename", [](ThunkContext& ctx) {
        ctx.ReturnI32(std::rename(ctx.ArgString(0).c_str(), ctx.ArgString(1).c_str()));
    });
    rt.RegisterThunk("_readlink", [](ThunkContext& ctx) {
        char* buf = static_cast<char*>(ctx.ArgHostPtr(1));
        ssize_t r = buf ? readlink(ctx.ArgString(0).c_str(), buf, ctx.ArgU32(2)) : -1;
        if (r < 0) SetGuestErrno(errno);
        ctx.ReturnI32(static_cast<int32_t>(r));
    });
    rt.RegisterThunk("_realpath$DARWIN_EXTSN", [](ThunkContext& ctx) {
        auto& gmem = GuestMemory::Instance();
        std::string in = ctx.ArgString(0);
        uint32_t dst_va = ctx.ArgU32(1);
        char resolved[PATH_MAX];
        if (!realpath(in.c_str(), resolved)) {
            SetGuestErrno(errno);
            ctx.ReturnU32(0);
            return;
        }
        if (dst_va) {
            if (char* dst = static_cast<char*>(gmem.GuestToHost(dst_va))) {
                strlcpy(dst, resolved, PATH_MAX);
            }
            ctx.ReturnU32(dst_va);
        } else {
            uint32_t p = gmem.Malloc(static_cast<uint32_t>(std::strlen(resolved) + 1));
            if (p) std::strcpy(static_cast<char*>(gmem.GuestToHost(p)), resolved);
            ctx.ReturnU32(p);
        }
    });

    // Time & Process
    rt.RegisterThunk("_gettimeofday", [](ThunkContext& ctx) {
        auto& gmem = GuestMemory::Instance();
        struct timeval tv{};
        struct timezone tz{};
        int r = gettimeofday(&tv, &tz);
        if (uint32_t tv_va = ctx.ArgU32(0)) {
            gmem.Write<int32_t>(tv_va + 0, static_cast<int32_t>(tv.tv_sec));
            gmem.Write<int32_t>(tv_va + 4, static_cast<int32_t>(tv.tv_usec));
        }
        if (uint32_t tz_va = ctx.ArgU32(1)) {
            gmem.Write<int32_t>(tz_va + 0, tz.tz_minuteswest);
            gmem.Write<int32_t>(tz_va + 4, tz.tz_dsttime);
        }
        ctx.ReturnI32(r);
    });
    rt.RegisterThunk("_time", [](ThunkContext& ctx) {
        time_t t = std::time(nullptr);
        if (uint32_t p = ctx.ArgU32(0)) {
            GuestMemory::Instance().Write<int32_t>(p, static_cast<int32_t>(t));
        }
        ctx.ReturnI32(static_cast<int32_t>(t));
    });
    rt.RegisterThunk("_localtime", [](ThunkContext& ctx) {
        time_t t = static_cast<time_t>(GuestMemory::Instance().Read<int32_t>(ctx.ArgU32(0)));
        ctx.ReturnU32(WriteGuestTm(std::localtime(&t)));
    });
    rt.RegisterThunk("_gmtime", [](ThunkContext& ctx) {
        time_t t = static_cast<time_t>(GuestMemory::Instance().Read<int32_t>(ctx.ArgU32(0)));
        ctx.ReturnU32(WriteGuestTm(std::gmtime(&t)));
    });
    rt.RegisterThunk("_mktime$UNIX2003", [](ThunkContext& ctx) {
        auto& gmem = GuestMemory::Instance();
        uint32_t va = ctx.ArgU32(0);
        struct tm t{};
        t.tm_sec = gmem.Read<int32_t>(va + 0);
        t.tm_min = gmem.Read<int32_t>(va + 4);
        t.tm_hour = gmem.Read<int32_t>(va + 8);
        t.tm_mday = gmem.Read<int32_t>(va + 12);
        t.tm_mon = gmem.Read<int32_t>(va + 16);
        t.tm_year = gmem.Read<int32_t>(va + 20);
        t.tm_isdst = gmem.Read<int32_t>(va + 32);
        ctx.ReturnI32(static_cast<int32_t>(std::mktime(&t)));
    });
    rt.RegisterThunk("_difftime", [](ThunkContext& ctx) {
        double d = std::difftime(static_cast<time_t>(ctx.ArgI32(0)), static_cast<time_t>(ctx.ArgI32(1)));
        ctx.ReturnF64(d);
    });
    rt.RegisterThunk("_strftime$UNIX2003", [](ThunkContext& ctx) {
        auto& gmem = GuestMemory::Instance();
        char* s = static_cast<char*>(ctx.ArgHostPtr(0));
        uint32_t maxs = ctx.ArgU32(1);
        std::string fmt = ctx.ArgString(2);
        uint32_t tm_va = ctx.ArgU32(3);
        struct tm t{};
        t.tm_sec = gmem.Read<int32_t>(tm_va + 0);
        t.tm_min = gmem.Read<int32_t>(tm_va + 4);
        t.tm_hour = gmem.Read<int32_t>(tm_va + 8);
        t.tm_mday = gmem.Read<int32_t>(tm_va + 12);
        t.tm_mon = gmem.Read<int32_t>(tm_va + 16);
        t.tm_year = gmem.Read<int32_t>(tm_va + 20);
        t.tm_wday = gmem.Read<int32_t>(tm_va + 24);
        t.tm_yday = gmem.Read<int32_t>(tm_va + 28);
        t.tm_isdst = gmem.Read<int32_t>(tm_va + 32);
        size_t n = (s && maxs) ? std::strftime(s, maxs, fmt.c_str(), &t) : 0;
        ctx.ReturnU32(static_cast<uint32_t>(n));
    });
    rt.RegisterThunk("_clock$UNIX2003", [](ThunkContext& ctx) {
        ctx.ReturnU32(static_cast<uint32_t>(std::clock()));
    });
    rt.RegisterThunk("_sleep", [](ThunkContext& ctx) { ctx.ReturnU32(sleep(ctx.ArgU32(0))); });
    auto do_usleep = [](ThunkContext& ctx) { ctx.ReturnI32(usleep(ctx.ArgU32(0))); };
    rt.RegisterThunk("_usleep", do_usleep);
    rt.RegisterThunk("_usleep$UNIX2003", do_usleep);
    rt.RegisterThunk("_sched_yield", [](ThunkContext& ctx) { ctx.ReturnI32(sched_yield()); });
    rt.RegisterThunk("_rand", [](ThunkContext& ctx) { ctx.ReturnI32(std::rand()); });
    rt.RegisterThunk("_srand", [](ThunkContext& ctx) { std::srand(ctx.ArgU32(0)); });
    rt.RegisterThunk("_random", [](ThunkContext& ctx) { ctx.ReturnI32(static_cast<int32_t>(random())); });
    rt.RegisterThunk("_getenv", [](ThunkContext& ctx) {
        const char* v = std::getenv(ctx.ArgString(0).c_str());
        ctx.ReturnU32(v ? GuestMemory::Instance().AllocString(v) : 0);
    });
    rt.RegisterThunk("_getuid", [](ThunkContext& ctx) { ctx.ReturnU32(getuid()); });
    rt.RegisterThunk("_getpwuid", [](ThunkContext& ctx) {
        auto& gmem = GuestMemory::Instance();
        struct passwd* pw = getpwuid(ctx.ArgU32(0));
        if (!pw) { ctx.ReturnU32(0); return; }
        // Darwin i386 struct passwd: name(0), passwd(4), uid(8), gid(12), change(16), class(20), gecos(24), dir(28), shell(32)
        gmem.Write<uint32_t>(g_passwd_va + 0, gmem.AllocString(pw->pw_name ? pw->pw_name : ""));
        gmem.Write<uint32_t>(g_passwd_va + 8, pw->pw_uid);
        gmem.Write<uint32_t>(g_passwd_va + 12, pw->pw_gid);
        gmem.Write<uint32_t>(g_passwd_va + 28, gmem.AllocString(pw->pw_dir ? pw->pw_dir : "/tmp"));
        gmem.Write<uint32_t>(g_passwd_va + 32, gmem.AllocString(pw->pw_shell ? pw->pw_shell : "/bin/sh"));
        ctx.ReturnU32(g_passwd_va);
    });
    rt.RegisterThunk("_qsort", [](ThunkContext& ctx) {
        auto& gmem = GuestMemory::Instance();
        uint32_t base_va = ctx.ArgU32(0);
        uint32_t nel = ctx.ArgU32(1);
        uint32_t width = ctx.ArgU32(2);
        uint32_t cmp_va = ctx.ArgU32(3);
        if (!base_va || nel <= 1 || !width || !cmp_va) return;
        std::vector<uint32_t> offsets(nel);
        for (uint32_t i = 0; i < nel; ++i) offsets[i] = i;
        uint32_t total_bytes = nel * width;
        uint32_t orig_va = gmem.Malloc(total_bytes);
        if (!orig_va) return;
        uint8_t* base_host = static_cast<uint8_t*>(gmem.GuestToHost(base_va));
        uint8_t* orig_host = static_cast<uint8_t*>(gmem.GuestToHost(orig_va));
        std::memcpy(orig_host, base_host, total_bytes);
        std::sort(offsets.begin(), offsets.end(), [&](uint32_t ia, uint32_t ib) {
            int32_t r = static_cast<int32_t>(CpuRuntime::Instance().CallGuestFunc(
                cmp_va, {orig_va + ia * width, orig_va + ib * width}));
            return r < 0;
        });
        for (uint32_t i = 0; i < nel; ++i) {
            std::memcpy(base_host + i * width, orig_host + offsets[i] * width, width);
        }
        gmem.Free(orig_va);
    });
    rt.RegisterThunk("___error", [](ThunkContext& ctx) { ctx.ReturnU32(g_errno_va); });
    rt.RegisterThunk("___stack_chk_fail", [](ThunkContext& ctx) {
        std::fprintf(stderr, "[libc] ___stack_chk_fail called!\n");
        std::abort();
    });
    rt.RegisterThunk("_abort", [](ThunkContext& ctx) {
        std::fprintf(stderr, "[libc] guest abort() called from 0x%08x\n", ctx.ret_eip);
        CpuRuntime::Instance().DumpRecentThunks();
        std::exit(1);
    });
    rt.RegisterThunk("_exit", [](ThunkContext& ctx) {
        int code = ctx.ArgI32(0);
        std::fprintf(stderr, "[libc] guest exit(%d)\n", code);
        std::exit(code);
    });
    rt.RegisterThunk("_system$UNIX2003", [](ThunkContext& ctx) { ctx.ReturnI32(-1); });

    // Math
    rt.RegisterThunk("_sin",   [](ThunkContext& c) { c.ReturnF64(std::sin(c.ArgF64(0))); });
    rt.RegisterThunk("_sinf",  [](ThunkContext& c) { c.ReturnF32(std::sinf(c.ArgF32(0))); });
    rt.RegisterThunk("_cos",   [](ThunkContext& c) { c.ReturnF64(std::cos(c.ArgF64(0))); });
    rt.RegisterThunk("_cosf",  [](ThunkContext& c) { c.ReturnF32(std::cosf(c.ArgF32(0))); });
    rt.RegisterThunk("_tan",   [](ThunkContext& c) { c.ReturnF64(std::tan(c.ArgF64(0))); });
    rt.RegisterThunk("_tanf",  [](ThunkContext& c) { c.ReturnF32(std::tanf(c.ArgF32(0))); });
    rt.RegisterThunk("_asin",  [](ThunkContext& c) { c.ReturnF64(std::asin(c.ArgF64(0))); });
    rt.RegisterThunk("_asinf", [](ThunkContext& c) { c.ReturnF32(std::asinf(c.ArgF32(0))); });
    rt.RegisterThunk("_acos",  [](ThunkContext& c) { c.ReturnF64(std::acos(c.ArgF64(0))); });
    rt.RegisterThunk("_acosf", [](ThunkContext& c) { c.ReturnF32(std::acosf(c.ArgF32(0))); });
    rt.RegisterThunk("_atan",  [](ThunkContext& c) { c.ReturnF64(std::atan(c.ArgF64(0))); });
    rt.RegisterThunk("_atan2", [](ThunkContext& c) { c.ReturnF64(std::atan2(c.ArgF64(0), c.ArgF64(2))); });
    rt.RegisterThunk("_atan2f",[](ThunkContext& c) { c.ReturnF32(std::atan2f(c.ArgF32(0), c.ArgF32(1))); });
    rt.RegisterThunk("_ceil",  [](ThunkContext& c) { c.ReturnF64(std::ceil(c.ArgF64(0))); });
    rt.RegisterThunk("_ceilf", [](ThunkContext& c) { c.ReturnF32(std::ceilf(c.ArgF32(0))); });
    rt.RegisterThunk("_floor", [](ThunkContext& c) { c.ReturnF64(std::floor(c.ArgF64(0))); });
    rt.RegisterThunk("_floorf",[](ThunkContext& c) { c.ReturnF32(std::floorf(c.ArgF32(0))); });
    rt.RegisterThunk("_rint",  [](ThunkContext& c) { c.ReturnF64(std::rint(c.ArgF64(0))); });
    rt.RegisterThunk("_rintf", [](ThunkContext& c) { c.ReturnF32(std::rintf(c.ArgF32(0))); });
    rt.RegisterThunk("_exp",   [](ThunkContext& c) { c.ReturnF64(std::exp(c.ArgF64(0))); });
    rt.RegisterThunk("_expf",  [](ThunkContext& c) { c.ReturnF32(std::expf(c.ArgF32(0))); });
    rt.RegisterThunk("_log",   [](ThunkContext& c) { c.ReturnF64(std::log(c.ArgF64(0))); });
    rt.RegisterThunk("_logf",  [](ThunkContext& c) { c.ReturnF32(std::logf(c.ArgF32(0))); });
    rt.RegisterThunk("_log10", [](ThunkContext& c) { c.ReturnF64(std::log10(c.ArgF64(0))); });
    rt.RegisterThunk("_pow",   [](ThunkContext& c) { c.ReturnF64(std::pow(c.ArgF64(0), c.ArgF64(2))); });
    rt.RegisterThunk("_fmod",  [](ThunkContext& c) { c.ReturnF64(std::fmod(c.ArgF64(0), c.ArgF64(2))); });
    rt.RegisterThunk("_fmodf", [](ThunkContext& c) { c.ReturnF32(std::fmodf(c.ArgF32(0), c.ArgF32(1))); });
    rt.RegisterThunk("_frexp", [](ThunkContext& c) {
        int exp_v = 0;
        double r = std::frexp(c.ArgF64(0), &exp_v);
        if (uint32_t p = c.ArgU32(2)) GuestMemory::Instance().Write<int32_t>(p, exp_v);
        c.ReturnF64(r);
    });
    rt.RegisterThunk("_ldexp", [](ThunkContext& c) {
        c.ReturnF64(std::ldexp(c.ArgF64(0), c.ArgI32(2)));
    });

    // setjmp / longjmp (pure-i386 stubs in control page)
    rt.RegisterGuestStub("_setjmp", rt.SetjmpStubVA());
    rt.RegisterGuestStub("_longjmp", rt.LongjmpStubVA());
    rt.RegisterGuestStub("__setjmp", rt.SetjmpStubVA());
    rt.RegisterGuestStub("__longjmp", rt.LongjmpStubVA());

    // Pthreads
    rt.RegisterThunk("_pthread_attr_init", [](ThunkContext& ctx) {
        if (void* p = ctx.ArgHostPtr(0)) std::memset(p, 0, 40);
        ctx.ReturnI32(0);
    });
    rt.RegisterThunk("_pthread_attr_destroy", [](ThunkContext& ctx) { ctx.ReturnI32(0); });
    rt.RegisterThunk("_pthread_attr_setdetachstate", [](ThunkContext& ctx) { ctx.ReturnI32(0); });
    rt.RegisterThunk("_pthread_attr_setschedparam", [](ThunkContext& ctx) { ctx.ReturnI32(0); });
    rt.RegisterThunk("_pthread_attr_setstacksize", [](ThunkContext& ctx) { ctx.ReturnI32(0); });

    rt.RegisterThunk("_pthread_mutexattr_init", [](ThunkContext& ctx) {
        if (uint32_t va = ctx.ArgU32(0)) GuestMemory::Instance().Write<int32_t>(va, PTHREAD_MUTEX_NORMAL);
        ctx.ReturnI32(0);
    });
    rt.RegisterThunk("_pthread_mutexattr_destroy$UNIX2003", [](ThunkContext& ctx) { ctx.ReturnI32(0); });
    rt.RegisterThunk("_pthread_mutexattr_settype", [](ThunkContext& ctx) {
        if (uint32_t va = ctx.ArgU32(0)) GuestMemory::Instance().Write<int32_t>(va, ctx.ArgI32(1));
        ctx.ReturnI32(0);
    });
    rt.RegisterThunk("_pthread_mutex_init", [](ThunkContext& ctx) {
        uint32_t m_va = ctx.ArgU32(0);
        uint32_t attr_va = ctx.ArgU32(1);
        int kind = attr_va ? GuestMemory::Instance().Read<int32_t>(attr_va) : PTHREAD_MUTEX_DEFAULT;
        GetOrInitMutex(m_va, kind);
        ctx.ReturnI32(0);
    });
    rt.RegisterThunk("_pthread_mutex_destroy", [](ThunkContext& ctx) {
        uint32_t m_va = ctx.ArgU32(0);
        {
            std::lock_guard<std::mutex> lk(g_pthread_map_mutex);
            auto it = g_mutexes.find(m_va);
            if (it != g_mutexes.end()) {
                pthread_mutex_destroy(&it->second->mtx);
                delete it->second;
                g_mutexes.erase(it);
                g_mutex_epoch.fetch_add(1, std::memory_order_release);
            }
        }
        ctx.ReturnI32(0);
    });
    rt.RegisterThunk("_pthread_mutex_lock", [](ThunkContext& ctx) {
        pthread_mutex_t* m = GetOrInitMutex(ctx.ArgU32(0));
        ctx.ReturnI32(pthread_mutex_lock(m));
    });
    rt.RegisterThunk("_pthread_mutex_trylock", [](ThunkContext& ctx) {
        pthread_mutex_t* m = GetOrInitMutex(ctx.ArgU32(0));
        ctx.ReturnI32(pthread_mutex_trylock(m));
    });
    rt.RegisterThunk("_pthread_mutex_unlock", [](ThunkContext& ctx) {
        pthread_mutex_t* m = GetOrInitMutex(ctx.ArgU32(0));
        ctx.ReturnI32(pthread_mutex_unlock(m));
    });

    auto do_cond_init = [](ThunkContext& ctx) {
        GetOrInitCond(ctx.ArgU32(0));
        ctx.ReturnI32(0);
    };
    rt.RegisterThunk("_pthread_cond_init", do_cond_init);
    rt.RegisterThunk("_pthread_cond_init$UNIX2003", do_cond_init);
    rt.RegisterThunk("_pthread_cond_destroy", [](ThunkContext& ctx) {
        uint32_t c_va = ctx.ArgU32(0);
        std::lock_guard<std::mutex> lk(g_pthread_map_mutex);
        auto it = g_conds.find(c_va);
        if (it != g_conds.end()) {
            pthread_cond_destroy(&it->second->cond);
            delete it->second;
            g_conds.erase(it);
        }
        ctx.ReturnI32(0);
    });
    rt.RegisterThunk("_pthread_cond_signal", [](ThunkContext& ctx) {
        ctx.ReturnI32(pthread_cond_signal(GetOrInitCond(ctx.ArgU32(0))));
    });
    rt.RegisterThunk("_pthread_cond_broadcast", [](ThunkContext& ctx) {
        ctx.ReturnI32(pthread_cond_broadcast(GetOrInitCond(ctx.ArgU32(0))));
    });
    auto do_cond_wait = [](ThunkContext& ctx) {
        pthread_cond_t* c = GetOrInitCond(ctx.ArgU32(0));
        pthread_mutex_t* m = GetOrInitMutex(ctx.ArgU32(1));
        ctx.ReturnI32(pthread_cond_wait(c, m));
    };
    rt.RegisterThunk("_pthread_cond_wait", do_cond_wait);
    rt.RegisterThunk("_pthread_cond_wait$UNIX2003", do_cond_wait);
    rt.RegisterThunk("_pthread_cond_timedwait", DoCondTimedWait);
    rt.RegisterThunk("_pthread_cond_timedwait$UNIX2003", DoCondTimedWait);

    rt.RegisterThunk("_pthread_create", [](ThunkContext& ctx) {
        uint32_t tid_out_va = ctx.ArgU32(0);
        uint32_t start_va = ctx.ArgU32(2);
        uint32_t arg_va = ctx.ArgU32(3);
        auto* spawn = new GuestThreadSpawnArg{start_va, arg_va};
        pthread_t th = nullptr;
        int r = pthread_create(&th, nullptr, GuestThreadTrampoline, spawn);
        if (r != 0) {
            delete spawn;
            ctx.ReturnI32(r);
            return;
        }
        uint32_t handle = 0;
        {
            std::lock_guard<std::mutex> lk(g_pthread_map_mutex);
            handle = g_next_thread_id++;
            g_threads[handle] = th;
        }
        if (tid_out_va) GuestMemory::Instance().Write<uint32_t>(tid_out_va, handle);
        ctx.ReturnI32(0);
    });
    rt.RegisterThunk("_pthread_join$UNIX2003", [](ThunkContext& ctx) {
        uint32_t handle = ctx.ArgU32(0);
        uint32_t retval_va = ctx.ArgU32(1);
        pthread_t th = nullptr;
        {
            std::lock_guard<std::mutex> lk(g_pthread_map_mutex);
            auto it = g_threads.find(handle);
            if (it != g_threads.end()) {
                th = it->second;
                g_threads.erase(it);
            }
        }
        if (!th) { ctx.ReturnI32(EINVAL); return; }
        void* res = nullptr;
        int r = pthread_join(th, &res);
        if (r == 0 && retval_va) {
            GuestMemory::Instance().Write<uint32_t>(retval_va, static_cast<uint32_t>(reinterpret_cast<uintptr_t>(res)));
        }
        ctx.ReturnI32(r);
    });
    rt.RegisterThunk("_pthread_exit", [](ThunkContext& ctx) {
        pthread_exit(reinterpret_cast<void*>(static_cast<uintptr_t>(ctx.ArgU32(0))));
    });
    rt.RegisterThunk("_pthread_self", [](ThunkContext& ctx) {
        uint32_t val = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(pthread_self()));
        ctx.ReturnU32(val ? val : 1u);
    });
    rt.RegisterThunk("_pthread_key_create", [](ThunkContext& ctx) {
        uint32_t key_va = ctx.ArgU32(0);
        pthread_key_t hk = 0;
        int r = pthread_key_create(&hk, nullptr);
        if (r == 0) {
            uint32_t gk = 0;
            {
                std::lock_guard<std::mutex> lk(g_pthread_map_mutex);
                if (g_next_tls_key >= kMaxTlsKeys) {
                    pthread_key_delete(hk);
                    ctx.ReturnI32(EAGAIN);
                    return;
                }
                gk = g_next_tls_key++;
                g_tls_key_arr[gk] = hk;
                g_tls_key_valid[gk].store(true, std::memory_order_release);
            }
            if (key_va) GuestMemory::Instance().Write<uint32_t>(key_va, gk);
        }
        ctx.ReturnI32(r);
    });
    rt.RegisterThunk("_pthread_key_delete", [](ThunkContext& ctx) {
        uint32_t gk = ctx.ArgU32(0);
        pthread_key_t hk = 0;
        bool found = false;
        if (gk < kMaxTlsKeys) {
            std::lock_guard<std::mutex> lk(g_pthread_map_mutex);
            if (g_tls_key_valid[gk].load(std::memory_order_acquire)) {
                hk = g_tls_key_arr[gk];
                g_tls_key_valid[gk].store(false, std::memory_order_release);
                found = true;
            }
        }
        ctx.ReturnI32(found ? pthread_key_delete(hk) : EINVAL);
    });
    rt.RegisterThunk("_pthread_getspecific", [](ThunkContext& ctx) {
        uint32_t gk = ctx.ArgU32(0);
        if (gk >= kMaxTlsKeys || !g_tls_key_valid[gk].load(std::memory_order_acquire)) {
            ctx.ReturnU32(0);
            return;
        }
        ctx.ReturnU32(static_cast<uint32_t>(reinterpret_cast<uintptr_t>(pthread_getspecific(g_tls_key_arr[gk]))));
    });
    rt.RegisterThunk("_pthread_setspecific", [](ThunkContext& ctx) {
        uint32_t gk = ctx.ArgU32(0);
        uint32_t val = ctx.ArgU32(1);
        if (gk >= kMaxTlsKeys || !g_tls_key_valid[gk].load(std::memory_order_acquire)) {
            ctx.ReturnI32(EINVAL);
            return;
        }
        ctx.ReturnI32(pthread_setspecific(g_tls_key_arr[gk], reinterpret_cast<void*>(static_cast<uintptr_t>(val))));
    });

    // Sockets
    rt.RegisterThunk("_socket", [](ThunkContext& ctx) {
        int r = socket(ctx.ArgI32(0), ctx.ArgI32(1), ctx.ArgI32(2));
        if (r < 0) SetGuestErrno(errno);
        ctx.ReturnI32(r);
    });
    rt.RegisterThunk("_bind$UNIX2003", [](ThunkContext& ctx) {
        const struct sockaddr* sa = static_cast<const struct sockaddr*>(ctx.ArgHostPtr(1));
        int r = sa ? bind(ctx.ArgI32(0), sa, static_cast<socklen_t>(ctx.ArgU32(2))) : -1;
        if (r < 0) SetGuestErrno(errno);
        ctx.ReturnI32(r);
    });
    rt.RegisterThunk("_listen$UNIX2003", [](ThunkContext& ctx) {
        int r = listen(ctx.ArgI32(0), ctx.ArgI32(1));
        if (r < 0) SetGuestErrno(errno);
        ctx.ReturnI32(r);
    });
    rt.RegisterThunk("_accept$UNIX2003", [](ThunkContext& ctx) {
        auto& gmem = GuestMemory::Instance();
        struct sockaddr* sa = static_cast<struct sockaddr*>(ctx.ArgHostPtr(1));
        socklen_t len = 0;
        uint32_t len_va = ctx.ArgU32(2);
        if (len_va) len = gmem.Read<uint32_t>(len_va);
        int r = accept(ctx.ArgI32(0), sa, len_va ? &len : nullptr);
        if (r >= 0 && len_va) gmem.Write<uint32_t>(len_va, len);
        else if (r < 0) SetGuestErrno(errno);
        ctx.ReturnI32(r);
    });
    rt.RegisterThunk("_send$UNIX2003", [](ThunkContext& ctx) {
        const void* buf = ctx.ArgHostPtr(1);
        ssize_t r = buf ? send(ctx.ArgI32(0), buf, ctx.ArgU32(2), ctx.ArgI32(3)) : -1;
        if (r < 0) SetGuestErrno(errno);
        ctx.ReturnI32(static_cast<int32_t>(r));
    });
    rt.RegisterThunk("_recv$UNIX2003", [](ThunkContext& ctx) {
        void* buf = ctx.ArgHostPtr(1);
        ssize_t r = buf ? recv(ctx.ArgI32(0), buf, ctx.ArgU32(2), ctx.ArgI32(3)) : -1;
        if (r < 0) SetGuestErrno(errno);
        ctx.ReturnI32(static_cast<int32_t>(r));
    });
    rt.RegisterThunk("_select$UNIX2003", [](ThunkContext& ctx) {
        auto& gmem = GuestMemory::Instance();
        int nfds = ctx.ArgI32(0);
        fd_set* rfds = static_cast<fd_set*>(ctx.ArgHostPtr(1));
        fd_set* wfds = static_cast<fd_set*>(ctx.ArgHostPtr(2));
        fd_set* efds = static_cast<fd_set*>(ctx.ArgHostPtr(3));
        struct timeval tv{};
        struct timeval* ptv = nullptr;
        if (uint32_t tv_va = ctx.ArgU32(4)) {
            tv.tv_sec = gmem.Read<int32_t>(tv_va + 0);
            tv.tv_usec = gmem.Read<int32_t>(tv_va + 4);
            ptv = &tv;
        }
        int r = select(nfds, rfds, wfds, efds, ptv);
        if (r < 0) SetGuestErrno(errno);
        ctx.ReturnI32(r);
    });
}

} // namespace shank1
