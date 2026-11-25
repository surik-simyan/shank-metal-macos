#include "thunks.h"
#include "cpu_runtime.h"
#include "guest_mem.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <mutex>
#include <sstream>
#include <string>
#include <unordered_map>

namespace shank1 {

namespace {

// GCC 4.2 32-bit Darwin basic_string<CharT> ABI:
// struct basic_string { CharT* _M_p; }; // points to Rep + 12
// struct _Rep { uint32_t _M_length; uint32_t _M_capacity; int32_t _M_refcount; }; // 12 bytes
constexpr uint32_t kRepHeaderBytes = 12;

uint32_t g_str_empty_rep_va = 0;
uint32_t g_str_empty_data_va = 0;
uint32_t g_wstr_empty_rep_va = 0;
uint32_t g_wstr_empty_data_va = 0;

uint32_t g_cout_va = 0;

uint32_t AllocStringRep(uint32_t cap, uint32_t char_size) {
    auto& gmem = GuestMemory::Instance();
    uint32_t total = kRepHeaderBytes + (cap + 1u) * char_size;
    uint32_t rep_va = gmem.Malloc(total);
    gmem.Write<uint32_t>(rep_va + 0, 0);
    gmem.Write<uint32_t>(rep_va + 4, cap);
    gmem.Write<int32_t>(rep_va + 8, 0);
    std::memset(gmem.GuestToHost(rep_va + kRepHeaderBytes), 0, (cap + 1u) * char_size);
    return rep_va;
}

uint32_t StrRepFromData(uint32_t data_va) {
    return data_va ? (data_va - kRepHeaderBytes) : 0;
}

std::string ReadGuestStdString(uint32_t str_obj_va) {
    auto& gmem = GuestMemory::Instance();
    uint32_t data_va = gmem.Read<uint32_t>(str_obj_va);
    if (!data_va || data_va == g_str_empty_data_va) return {};
    uint32_t rep_va = StrRepFromData(data_va);
    uint32_t len = gmem.Read<uint32_t>(rep_va + 0);
    const char* p = static_cast<const char*>(gmem.GuestToHost(data_va));
    return (p && len) ? std::string(p, len) : std::string();
}

void WriteGuestStdString(uint32_t str_obj_va, const char* s, uint32_t len) {
    auto& gmem = GuestMemory::Instance();
    uint32_t cur_data = gmem.Read<uint32_t>(str_obj_va);
    if (len == 0) {
        if (cur_data && cur_data != g_str_empty_data_va) {
            uint32_t cur_rep = StrRepFromData(cur_data);
            int32_t rc = gmem.Read<int32_t>(cur_rep + 8);
            if (rc <= 0) {
                gmem.Write<uint32_t>(cur_rep + 0, 0);
                gmem.Write<uint8_t>(cur_data, 0);
                return;
            }
        }
        gmem.Write<uint32_t>(str_obj_va, g_str_empty_data_va);
        return;
    }

    // Reuse in-place if unique & sufficient capacity
    if (cur_data && cur_data != g_str_empty_data_va) {
        uint32_t cur_rep = StrRepFromData(cur_data);
        uint32_t cap = gmem.Read<uint32_t>(cur_rep + 4);
        int32_t rc = gmem.Read<int32_t>(cur_rep + 8);
        if (rc <= 0 && cap >= len) {
            void* dst = gmem.GuestToHost(cur_data);
            std::memmove(dst, s, len);
            static_cast<char*>(dst)[len] = '\0';
            gmem.Write<uint32_t>(cur_rep + 0, len);
            gmem.Write<int32_t>(cur_rep + 8, 0);
            return;
        }
        if (rc > 0) {
            gmem.Write<int32_t>(cur_rep + 8, rc - 1);
        } else {
            gmem.Free(cur_rep);
        }
    }

    uint32_t rep_va = AllocStringRep(len, 1);
    uint32_t data_va = rep_va + kRepHeaderBytes;
    void* dst = gmem.GuestToHost(data_va);
    if (s && len) std::memcpy(dst, s, len);
    static_cast<char*>(dst)[len] = '\0';
    gmem.Write<uint32_t>(rep_va + 0, len);
    gmem.Write<uint32_t>(str_obj_va, data_va);
}

std::u32string ReadGuestStdWString(uint32_t wstr_obj_va) {
    auto& gmem = GuestMemory::Instance();
    uint32_t data_va = gmem.Read<uint32_t>(wstr_obj_va);
    if (!data_va || data_va == g_wstr_empty_data_va) return {};
    uint32_t rep_va = StrRepFromData(data_va);
    uint32_t len = gmem.Read<uint32_t>(rep_va + 0);
    const char32_t* p = static_cast<const char32_t*>(gmem.GuestToHost(data_va));
    return (p && len) ? std::u32string(p, len) : std::u32string();
}

void WriteGuestStdWString(uint32_t wstr_obj_va, const char32_t* s, uint32_t len) {
    auto& gmem = GuestMemory::Instance();
    uint32_t cur_data = gmem.Read<uint32_t>(wstr_obj_va);
    if (len == 0) {
        gmem.Write<uint32_t>(wstr_obj_va, g_wstr_empty_data_va);
        return;
    }
    if (cur_data && cur_data != g_wstr_empty_data_va) {
        uint32_t cur_rep = StrRepFromData(cur_data);
        uint32_t cap = gmem.Read<uint32_t>(cur_rep + 4);
        int32_t rc = gmem.Read<int32_t>(cur_rep + 8);
        if (rc <= 0 && cap >= len) {
            void* dst = gmem.GuestToHost(cur_data);
            std::memmove(dst, s, len * 4);
            static_cast<char32_t*>(dst)[len] = 0;
            gmem.Write<uint32_t>(cur_rep + 0, len);
            gmem.Write<int32_t>(cur_rep + 8, 0);
            return;
        }
    }
    uint32_t rep_va = AllocStringRep(len, 4);
    uint32_t data_va = rep_va + kRepHeaderBytes;
    void* dst = gmem.GuestToHost(data_va);
    if (s && len) std::memcpy(dst, s, len * 4);
    static_cast<char32_t*>(dst)[len] = 0;
    gmem.Write<uint32_t>(rep_va + 0, len);
    gmem.Write<uint32_t>(wstr_obj_va, data_va);
}

// Guest ostringstream/ostream tracking
std::mutex g_oss_mutex;
struct GuestOss {
    uint32_t base_va = 0;
    std::string buf;
};
std::unordered_map<uint32_t, GuestOss*> g_oss_by_base;

GuestOss* FindOssNear(uint32_t va) {
    std::lock_guard<std::mutex> lk(g_oss_mutex);
    for (auto& kv : g_oss_by_base) {
        if (va >= kv.first && va < kv.first + 256u) {
            return kv.second;
        }
    }
    return nullptr;
}

// GCC 4.2 std::_Rb_tree_node_base layout (16 bytes on 32-bit):
// +0: int32 _M_color (0 = _S_red, 1 = _S_black)
// +4: node_base* _M_parent
// +8: node_base* _M_left
// +12: node_base* _M_right
enum RbColor : int32_t { RB_RED = 0, RB_BLACK = 1 };

struct RbMem {
    GuestMemory& g;
    int32_t  color(uint32_t n) const { return g.Read<int32_t>(n + 0); }
    void     set_color(uint32_t n, int32_t c) { g.Write<int32_t>(n + 0, c); }
    uint32_t parent(uint32_t n) const { return g.Read<uint32_t>(n + 4); }
    void     set_parent(uint32_t n, uint32_t p) { g.Write<uint32_t>(n + 4, p); }
    uint32_t left(uint32_t n) const { return g.Read<uint32_t>(n + 8); }
    void     set_left(uint32_t n, uint32_t l) { g.Write<uint32_t>(n + 8, l); }
    uint32_t right(uint32_t n) const { return g.Read<uint32_t>(n + 12); }
    void     set_right(uint32_t n, uint32_t r) { g.Write<uint32_t>(n + 12, r); }

    uint32_t minimum(uint32_t x) const {
        while (left(x)) x = left(x);
        return x;
    }
    uint32_t maximum(uint32_t x) const {
        while (right(x)) x = right(x);
        return x;
    }
    uint32_t increment(uint32_t x) const {
        if (right(x)) {
            x = right(x);
            while (left(x)) x = left(x);
        } else {
            uint32_t y = parent(x);
            while (x == right(y)) {
                x = y;
                y = parent(y);
            }
            if (right(x) != y) x = y;
        }
        return x;
    }
    uint32_t decrement(uint32_t x) const {
        if (color(x) == RB_RED && parent(parent(x)) == x) {
            return right(x);
        }
        if (left(x)) {
            uint32_t y = left(x);
            while (right(y)) y = right(y);
            return y;
        }
        uint32_t y = parent(x);
        while (x == left(y)) {
            x = y;
            y = parent(y);
        }
        return y;
    }
    void rotate_left(uint32_t x, uint32_t root_ref_va) {
        uint32_t root = g.Read<uint32_t>(root_ref_va);
        uint32_t y = right(x);
        set_right(x, left(y));
        if (left(y)) set_parent(left(y), x);
        set_parent(y, parent(x));
        if (x == root) g.Write<uint32_t>(root_ref_va, y);
        else if (x == left(parent(x))) set_left(parent(x), y);
        else set_right(parent(x), y);
        set_left(y, x);
        set_parent(x, y);
    }
    void rotate_right(uint32_t x, uint32_t root_ref_va) {
        uint32_t root = g.Read<uint32_t>(root_ref_va);
        uint32_t y = left(x);
        set_left(x, right(y));
        if (right(y)) set_parent(right(y), x);
        set_parent(y, parent(x));
        if (x == root) g.Write<uint32_t>(root_ref_va, y);
        else if (x == right(parent(x))) set_right(parent(x), y);
        else set_left(parent(x), y);
        set_right(y, x);
        set_parent(x, y);
    }
    void insert_and_rebalance(bool insert_left, uint32_t x, uint32_t p, uint32_t header) {
        uint32_t root_ref_va = header + 4; // header._M_parent
        set_parent(x, p);
        set_left(x, 0);
        set_right(x, 0);
        set_color(x, RB_RED);

        if (insert_left) {
            set_left(p, x);
            if (p == header) {
                set_parent(header, x);
                set_right(header, x);
            } else if (p == left(header)) {
                set_left(header, x);
            }
        } else {
            set_right(p, x);
            if (p == right(header)) set_right(header, x);
        }

        while (x != g.Read<uint32_t>(root_ref_va) && color(parent(x)) == RB_RED) {
            uint32_t xp = parent(x);
            uint32_t xpp = parent(xp);
            if (xp == left(xpp)) {
                uint32_t y = right(xpp);
                if (y && color(y) == RB_RED) {
                    set_color(xp, RB_BLACK);
                    set_color(y, RB_BLACK);
                    set_color(xpp, RB_RED);
                    x = xpp;
                } else {
                    if (x == right(xp)) {
                        x = xp;
                        rotate_left(x, root_ref_va);
                        xp = parent(x);
                        xpp = parent(xp);
                    }
                    set_color(xp, RB_BLACK);
                    set_color(xpp, RB_RED);
                    rotate_right(xpp, root_ref_va);
                }
            } else {
                uint32_t y = left(xpp);
                if (y && color(y) == RB_RED) {
                    set_color(xp, RB_BLACK);
                    set_color(y, RB_BLACK);
                    set_color(xpp, RB_RED);
                    x = xpp;
                } else {
                    if (x == left(xp)) {
                        x = xp;
                        rotate_right(x, root_ref_va);
                        xp = parent(x);
                        xpp = parent(xp);
                    }
                    set_color(xp, RB_BLACK);
                    set_color(xpp, RB_RED);
                    rotate_left(xpp, root_ref_va);
                }
            }
        }
        set_color(g.Read<uint32_t>(root_ref_va), RB_BLACK);
    }

    uint32_t rebalance_for_erase(uint32_t z, uint32_t header) {
        uint32_t root_ref_va = header + 4;
        uint32_t leftmost_ref_va = header + 8;
        uint32_t rightmost_ref_va = header + 12;
        uint32_t y = z;
        uint32_t x = 0;
        uint32_t x_parent = 0;

        if (!left(y)) {
            x = right(y);
        } else if (!right(y)) {
            x = left(y);
        } else {
            y = minimum(right(y));
            x = right(y);
        }

        if (y != z) {
            set_parent(left(z), y);
            set_left(y, left(z));
            if (y != right(z)) {
                x_parent = parent(y);
                if (x) set_parent(x, parent(y));
                set_left(parent(y), x);
                set_right(y, right(z));
                set_parent(right(z), y);
            } else {
                x_parent = y;
            }
            if (g.Read<uint32_t>(root_ref_va) == z) g.Write<uint32_t>(root_ref_va, y);
            else if (left(parent(z)) == z) set_left(parent(z), y);
            else set_right(parent(z), y);
            set_parent(y, parent(z));
            int32_t cy = color(y);
            set_color(y, color(z));
            set_color(z, cy);
            y = z;
        } else {
            x_parent = parent(y);
            if (x) set_parent(x, parent(y));
            if (g.Read<uint32_t>(root_ref_va) == z) g.Write<uint32_t>(root_ref_va, x);
            else if (left(parent(z)) == z) set_left(parent(z), x);
            else set_right(parent(z), x);
            if (g.Read<uint32_t>(leftmost_ref_va) == z) {
                g.Write<uint32_t>(leftmost_ref_va, right(z) ? minimum(x) : parent(z));
            }
            if (g.Read<uint32_t>(rightmost_ref_va) == z) {
                g.Write<uint32_t>(rightmost_ref_va, left(z) ? maximum(x) : parent(z));
            }
        }

        if (color(y) != RB_RED) {
            while (x != g.Read<uint32_t>(root_ref_va) && (!x || color(x) == RB_BLACK)) {
                if (x == left(x_parent)) {
                    uint32_t w = right(x_parent);
                    if (color(w) == RB_RED) {
                        set_color(w, RB_BLACK);
                        set_color(x_parent, RB_RED);
                        rotate_left(x_parent, root_ref_va);
                        w = right(x_parent);
                    }
                    if ((!left(w) || color(left(w)) == RB_BLACK) &&
                        (!right(w) || color(right(w)) == RB_BLACK)) {
                        set_color(w, RB_RED);
                        x = x_parent;
                        x_parent = parent(x_parent);
                    } else {
                        if (!right(w) || color(right(w)) == RB_BLACK) {
                            if (left(w)) set_color(left(w), RB_BLACK);
                            set_color(w, RB_RED);
                            rotate_right(w, root_ref_va);
                            w = right(x_parent);
                        }
                        set_color(w, color(x_parent));
                        set_color(x_parent, RB_BLACK);
                        if (right(w)) set_color(right(w), RB_BLACK);
                        rotate_left(x_parent, root_ref_va);
                        break;
                    }
                } else {
                    uint32_t w = left(x_parent);
                    if (color(w) == RB_RED) {
                        set_color(w, RB_BLACK);
                        set_color(x_parent, RB_RED);
                        rotate_right(x_parent, root_ref_va);
                        w = left(x_parent);
                    }
                    if ((!right(w) || color(right(w)) == RB_BLACK) &&
                        (!left(w) || color(left(w)) == RB_BLACK)) {
                        set_color(w, RB_RED);
                        x = x_parent;
                        x_parent = parent(x_parent);
                    } else {
                        if (!left(w) || color(left(w)) == RB_BLACK) {
                            if (right(w)) set_color(right(w), RB_BLACK);
                            set_color(w, RB_RED);
                            rotate_left(w, root_ref_va);
                            w = left(x_parent);
                        }
                        set_color(w, color(x_parent));
                        set_color(x_parent, RB_BLACK);
                        if (left(w)) set_color(left(w), RB_BLACK);
                        rotate_right(x_parent, root_ref_va);
                        break;
                    }
                }
            }
            if (x) set_color(x, RB_BLACK);
        }
        return y;
    }
};

std::mutex g_guard_mutex;

} // namespace

void RegisterLibStdCxxThunks(CpuRuntime& rt) {
    // Synthetic C++ data symbols & RTTI vtables
    g_str_empty_rep_va = rt.RegisterDataSymbol("__ZNSs4_Rep20_S_empty_rep_storageE", 32, 16);
    g_str_empty_data_va = g_str_empty_rep_va + kRepHeaderBytes;
    g_wstr_empty_rep_va = rt.RegisterDataSymbol("__ZNSbIwSt11char_traitsIwESaIwEE4_Rep20_S_empty_rep_storageE", 32, 16);
    g_wstr_empty_data_va = g_wstr_empty_rep_va + kRepHeaderBytes;

    uint32_t str_term_va = rt.RegisterDataSymbol("__ZNSs4_Rep11_S_terminalE", 4, 4);
    GuestMemory::Instance().Write<uint8_t>(str_term_va, 0);
    uint32_t wstr_term_va = rt.RegisterDataSymbol("__ZNSbIwSt11char_traitsIwESaIwEE4_Rep11_S_terminalE", 4, 4);
    GuestMemory::Instance().Write<uint32_t>(wstr_term_va, 0);

    rt.RegisterDataSymbol("__ZSt7nothrow", 8, 4);
    g_cout_va = rt.RegisterDataSymbol("__ZSt4cout", 256, 8);
    rt.RegisterDataSymbol("__ZTVN10__cxxabiv117__class_type_infoE", 64, 4);
    rt.RegisterDataSymbol("__ZTVN10__cxxabiv120__si_class_type_infoE", 64, 4);
    rt.RegisterDataSymbol("__ZTVN10__cxxabiv121__vmi_class_type_infoE", 64, 4);
    rt.RegisterDataSymbol("__ZTISt11logic_error", 16, 4);
    rt.RegisterDataSymbol("__ZTVSt11logic_error", 64, 4);
    rt.RegisterDataSymbol("__ZTVSt15basic_streambufIcSt11char_traitsIcEE", 64, 4);
    rt.RegisterDataSymbol("__ZTVSt15basic_stringbufIcSt11char_traitsIcESaIcEE", 64, 4);
    rt.RegisterDataSymbol("__ZTTSt19basic_ostringstreamIcSt11char_traitsIcESaIcEE", 64, 4);

    // new / delete
    rt.RegisterThunk("__Znwm", [](ThunkContext& ctx) { ctx.ReturnU32(GuestMemory::Instance().Malloc(ctx.ArgU32(0))); });
    rt.RegisterThunk("__Znam", [](ThunkContext& ctx) { ctx.ReturnU32(GuestMemory::Instance().Malloc(ctx.ArgU32(0))); });
    rt.RegisterThunk("__ZdlPv", [](ThunkContext& ctx) { GuestMemory::Instance().Free(ctx.ArgU32(0)); });
    rt.RegisterThunk("__ZdaPv", [](ThunkContext& ctx) { GuestMemory::Instance().Free(ctx.ArgU32(0)); });
    rt.RegisterThunk("__ZdlPvRKSt9nothrow_t", [](ThunkContext& ctx) { GuestMemory::Instance().Free(ctx.ArgU32(0)); });

    // __cxa_* & guards
    rt.RegisterThunk("___cxa_atexit", [](ThunkContext& ctx) {
        // Skip running static destructors at process teardown or accept registration cleanly
        ctx.ReturnI32(0);
    });
    rt.RegisterThunk("___cxa_guard_acquire", [](ThunkContext& ctx) {
        auto& gmem = GuestMemory::Instance();
        std::lock_guard<std::mutex> lk(g_guard_mutex);
        uint32_t guard_va = ctx.ArgU32(0);
        uint8_t done = gmem.Read<uint8_t>(guard_va);
        if (done != 0) {
            ctx.ReturnI32(0);
        } else {
            gmem.Write<uint8_t>(guard_va, 1);
            ctx.ReturnI32(1);
        }
    });
    rt.RegisterThunk("___cxa_guard_release", [](ThunkContext& ctx) {
        std::lock_guard<std::mutex> lk(g_guard_mutex);
        GuestMemory::Instance().Write<uint8_t>(ctx.ArgU32(0), 1);
    });
    rt.RegisterThunk("___cxa_guard_abort", [](ThunkContext& ctx) {
        std::lock_guard<std::mutex> lk(g_guard_mutex);
        GuestMemory::Instance().Write<uint8_t>(ctx.ArgU32(0), 0);
    });
    rt.RegisterThunk("___cxa_pure_virtual", [](ThunkContext& ctx) {
        std::fprintf(stderr, "[libstdc++] pure virtual call from 0x%08x\n", ctx.ret_eip);
        std::abort();
    });
    rt.RegisterThunk("___gxx_personality_v0", [](ThunkContext& ctx) { ctx.ReturnU32(0); });
    rt.RegisterThunk("__Unwind_Resume", [](ThunkContext& ctx) {
        std::fprintf(stderr, "[libstdc++] _Unwind_Resume called!\n");
        std::abort();
    });
    rt.RegisterThunk("___cxa_allocate_exception", [](ThunkContext& ctx) {
        ctx.ReturnU32(GuestMemory::Instance().Calloc(1, ctx.ArgU32(0) + 64u) + 64u);
    });
    rt.RegisterThunk("___cxa_free_exception", [](ThunkContext& ctx) {
        uint32_t p = ctx.ArgU32(0);
        if (p > 64u) GuestMemory::Instance().Free(p - 64u);
    });
    rt.RegisterThunk("___cxa_throw", [](ThunkContext& ctx) {
        std::fprintf(stderr, "[libstdc++] uncaught guest C++ exception thrown at 0x%08x!\n", ctx.ret_eip);
        CpuRuntime::Instance().DumpRecentThunks();
        std::abort();
    });
    rt.RegisterThunk("___cxa_begin_catch", [](ThunkContext& ctx) { ctx.ReturnU32(ctx.ArgU32(0)); });
    rt.RegisterThunk("___cxa_end_catch", [](ThunkContext&) {});
    rt.RegisterThunk("___cxa_rethrow", [](ThunkContext&) { std::abort(); });
    rt.RegisterThunk("___cxa_call_unexpected", [](ThunkContext&) { std::abort(); });
    rt.RegisterThunk("__ZSt9terminatev", [](ThunkContext&) { std::abort(); });
    rt.RegisterThunk("__ZSt17__throw_bad_allocv", [](ThunkContext&) { std::abort(); });
    rt.RegisterThunk("__ZSt20__throw_length_errorPKc", [](ThunkContext& ctx) {
        std::fprintf(stderr, "[libstdc++] length_error: %s\n", ctx.ArgString(0).c_str());
        std::abort();
    });
    rt.RegisterThunk("__ZSt20__throw_out_of_rangePKc", [](ThunkContext& ctx) {
        std::fprintf(stderr, "[libstdc++] out_of_range: %s\n", ctx.ArgString(0).c_str());
        std::abort();
    });
    rt.RegisterThunk("__ZNSt12length_errorC1ERKSs", [](ThunkContext& ctx) {
        auto& gmem = GuestMemory::Instance();
        uint32_t obj = ctx.ArgU32(0);
        gmem.Write<uint32_t>(obj + 4, gmem.Read<uint32_t>(ctx.ArgU32(1)));
    });
    rt.RegisterThunk("__ZNSt11logic_errorD2Ev", [](ThunkContext&) {});
    rt.RegisterThunk("__ZNSt9exceptionD2Ev", [](ThunkContext&) {});
    rt.RegisterThunk("__ZNKSt11logic_error4whatEv", [](ThunkContext& ctx) {
        std::string msg = ReadGuestStdString(ctx.ArgU32(0) + 4u);
        ctx.ReturnU32(GuestMemory::Instance().AllocString(msg.c_str()));
    });

    // Itanium ABI __dynamic_cast(sub, src_type, dst_type, src2dst_offset)
    // Used cleanly inside Shank / Scaleform / Game classes
    rt.RegisterThunk("___dynamic_cast", [](ThunkContext& ctx) {
        auto& gmem = GuestMemory::Instance();
        auto& rt = CpuRuntime::Instance();
        uint32_t sub = ctx.ArgU32(0);
        uint32_t src_ti = ctx.ArgU32(1);
        uint32_t dst_ti = ctx.ArgU32(2);
        if (!sub) { ctx.ReturnU32(0); return; }
        uint32_t vptr = gmem.Read<uint32_t>(sub);
        if (!vptr) { ctx.ReturnU32(0); return; }
        int32_t top_off = gmem.Read<int32_t>(vptr - 8u);
        uint32_t complete_obj = sub + static_cast<uint32_t>(top_off);
        uint32_t comp_vptr = gmem.Read<uint32_t>(complete_obj);
        uint32_t comp_ti = gmem.Read<uint32_t>(comp_vptr - 4u);
        if (comp_ti == dst_ti) {
            ctx.ReturnU32(complete_obj);
            return;
        }
        // Simple BFS across single/multi inheritance type_info graph
        uint32_t ztv_class = rt.ResolveSymbol("__ZTVN10__cxxabiv117__class_type_infoE").guest_va + 8u;
        uint32_t ztv_si    = rt.ResolveSymbol("__ZTVN10__cxxabiv120__si_class_type_infoE").guest_va + 8u;
        uint32_t ztv_vmi   = rt.ResolveSymbol("__ZTVN10__cxxabiv121__vmi_class_type_infoE").guest_va + 8u;
        std::vector<std::pair<uint32_t, int32_t>> stack = {{comp_ti, 0}};
        uint32_t matched_off = 0;
        bool found = false;
        while (!stack.empty()) {
            auto [ti, off] = stack.back();
            stack.pop_back();
            if (ti == dst_ti) {
                matched_off = complete_obj + static_cast<uint32_t>(off);
                found = true;
                break;
            }
            uint32_t ti_vptr = gmem.Read<uint32_t>(ti);
            if (ti_vptr == ztv_si) {
                uint32_t base_ti = gmem.Read<uint32_t>(ti + 8u);
                stack.push_back({base_ti, off});
            } else if (ti_vptr == ztv_vmi) {
                uint32_t nbases = gmem.Read<uint32_t>(ti + 12u);
                for (uint32_t i = 0; i < nbases && i < 16; ++i) {
                    uint32_t base_ti = gmem.Read<uint32_t>(ti + 16u + i * 8u);
                    int32_t base_flags = gmem.Read<int32_t>(ti + 20u + i * 8u);
                    int32_t boff = (base_flags >> 8);
                    if ((base_flags & 1) == 0 && (base_flags & 2) != 0) {
                        stack.push_back({base_ti, off + boff});
                    }
                }
            } else if (ti_vptr == ztv_class) {
                // leaf
            }
        }
        (void)src_ti;
        ctx.ReturnU32(found ? matched_off : 0);
    });

    // std::string (GCC 4.2 COW)
    rt.RegisterThunk("__ZNSs4_Rep9_S_createEmmRKSaIcE", [](ThunkContext& ctx) {
        uint32_t cap = ctx.ArgU32(0);
        uint32_t old_cap = ctx.ArgU32(1);
        if (cap < 2 * old_cap && 2 * old_cap < 4096u) {
            cap = std::max(cap, old_cap * 2u);
        }
        ctx.ReturnU32(AllocStringRep(cap, 1));
    });
    rt.RegisterThunk("__ZNSs4_Rep10_M_destroyERKSaIcE", [](ThunkContext& ctx) {
        uint32_t rep_va = ctx.ArgU32(0);
        if (rep_va && rep_va != g_str_empty_rep_va) {
            GuestMemory::Instance().Free(rep_va);
        }
    });
    rt.RegisterThunk("__ZNSs12_M_leak_hardEv", [](ThunkContext& ctx) {
        auto& gmem = GuestMemory::Instance();
        uint32_t s_va = ctx.ArgU32(0);
        uint32_t data_va = gmem.Read<uint32_t>(s_va);
        if (data_va && data_va != g_str_empty_data_va) {
            uint32_t rep_va = StrRepFromData(data_va);
            int32_t rc = gmem.Read<int32_t>(rep_va + 8);
            if (rc > 0) {
                std::string cur = ReadGuestStdString(s_va);
                gmem.Write<int32_t>(rep_va + 8, rc - 1);
                gmem.Write<uint32_t>(s_va, g_str_empty_data_va);
                WriteGuestStdString(s_va, cur.data(), static_cast<uint32_t>(cur.size()));
                data_va = gmem.Read<uint32_t>(s_va);
                rep_va = StrRepFromData(data_va);
            }
            if (data_va != g_str_empty_data_va) {
                gmem.Write<int32_t>(rep_va + 8, -1);
            }
        }
    });
    rt.RegisterThunk("__ZNSsC1EPKcRKSaIcE", [](ThunkContext& ctx) {
        uint32_t obj = ctx.ArgU32(0);
        std::string s = ctx.ArgString(1);
        GuestMemory::Instance().Write<uint32_t>(obj, g_str_empty_data_va);
        WriteGuestStdString(obj, s.data(), static_cast<uint32_t>(s.size()));
    });
    rt.RegisterThunk("__ZNSsC1EPKcmRKSaIcE", [](ThunkContext& ctx) {
        uint32_t obj = ctx.ArgU32(0);
        const char* p = static_cast<const char*>(ctx.ArgHostPtr(1));
        uint32_t n = ctx.ArgU32(2);
        GuestMemory::Instance().Write<uint32_t>(obj, g_str_empty_data_va);
        WriteGuestStdString(obj, p, n);
    });
    rt.RegisterThunk("__ZNSsC1ERKSs", [](ThunkContext& ctx) {
        auto& gmem = GuestMemory::Instance();
        uint32_t obj = ctx.ArgU32(0);
        uint32_t src_obj = ctx.ArgU32(1);
        uint32_t data_va = gmem.Read<uint32_t>(src_obj);
        if (!data_va || data_va == g_str_empty_data_va) {
            gmem.Write<uint32_t>(obj, g_str_empty_data_va);
            return;
        }
        uint32_t rep_va = StrRepFromData(data_va);
        int32_t rc = gmem.Read<int32_t>(rep_va + 8);
        if (rc >= 0) {
            gmem.Write<int32_t>(rep_va + 8, rc + 1);
            gmem.Write<uint32_t>(obj, data_va);
        } else {
            std::string s = ReadGuestStdString(src_obj);
            gmem.Write<uint32_t>(obj, g_str_empty_data_va);
            WriteGuestStdString(obj, s.data(), static_cast<uint32_t>(s.size()));
        }
    });
    rt.RegisterThunk("__ZNSsC1ERKSsmm", [](ThunkContext& ctx) {
        uint32_t obj = ctx.ArgU32(0);
        std::string src = ReadGuestStdString(ctx.ArgU32(1));
        uint32_t pos = ctx.ArgU32(2);
        uint32_t n = ctx.ArgU32(3);
        GuestMemory::Instance().Write<uint32_t>(obj, g_str_empty_data_va);
        if (pos <= src.size()) {
            std::string sub = src.substr(pos, n);
            WriteGuestStdString(obj, sub.data(), static_cast<uint32_t>(sub.size()));
        }
    });
    rt.RegisterThunk("__ZNSsD1Ev", [](ThunkContext& ctx) {
        auto& gmem = GuestMemory::Instance();
        uint32_t obj = ctx.ArgU32(0);
        uint32_t data_va = gmem.Read<uint32_t>(obj);
        if (data_va && data_va != g_str_empty_data_va) {
            uint32_t rep_va = StrRepFromData(data_va);
            int32_t rc = gmem.Read<int32_t>(rep_va + 8);
            if (rc <= 0) gmem.Free(rep_va);
            else gmem.Write<int32_t>(rep_va + 8, rc - 1);
        }
    });
    rt.RegisterThunk("__ZNSs6assignEPKcm", [](ThunkContext& ctx) {
        uint32_t obj = ctx.ArgU32(0);
        const char* p = static_cast<const char*>(ctx.ArgHostPtr(1));
        uint32_t n = ctx.ArgU32(2);
        WriteGuestStdString(obj, p, n);
        ctx.ReturnU32(obj);
    });
    rt.RegisterThunk("__ZNSs6assignERKSs", [](ThunkContext& ctx) {
        uint32_t obj = ctx.ArgU32(0);
        uint32_t rhs = ctx.ArgU32(1);
        if (obj != rhs) {
            std::string s = ReadGuestStdString(rhs);
            WriteGuestStdString(obj, s.data(), static_cast<uint32_t>(s.size()));
        }
        ctx.ReturnU32(obj);
    });
    rt.RegisterThunk("__ZNSs6appendEPKcm", [](ThunkContext& ctx) {
        uint32_t obj = ctx.ArgU32(0);
        const char* p = static_cast<const char*>(ctx.ArgHostPtr(1));
        uint32_t n = ctx.ArgU32(2);
        std::string s = ReadGuestStdString(obj);
        if (p && n) s.append(p, n);
        WriteGuestStdString(obj, s.data(), static_cast<uint32_t>(s.size()));
        ctx.ReturnU32(obj);
    });
    rt.RegisterThunk("__ZNSs6appendERKSs", [](ThunkContext& ctx) {
        uint32_t obj = ctx.ArgU32(0);
        std::string s = ReadGuestStdString(obj);
        s.append(ReadGuestStdString(ctx.ArgU32(1)));
        WriteGuestStdString(obj, s.data(), static_cast<uint32_t>(s.size()));
        ctx.ReturnU32(obj);
    });
    rt.RegisterThunk("__ZNSs7replaceEmmPKcm", [](ThunkContext& ctx) {
        uint32_t obj = ctx.ArgU32(0);
        std::string s = ReadGuestStdString(obj);
        uint32_t pos = ctx.ArgU32(1), n1 = ctx.ArgU32(2);
        const char* p = static_cast<const char*>(ctx.ArgHostPtr(3));
        uint32_t n2 = ctx.ArgU32(4);
        if (pos <= s.size()) s.replace(pos, n1, p ? p : "", n2);
        WriteGuestStdString(obj, s.data(), static_cast<uint32_t>(s.size()));
        ctx.ReturnU32(obj);
    });
    rt.RegisterThunk("__ZNSs7reserveEm", [](ThunkContext& ctx) {
        auto& gmem = GuestMemory::Instance();
        uint32_t obj = ctx.ArgU32(0);
        uint32_t req = ctx.ArgU32(1);
        std::string s = ReadGuestStdString(obj);
        if (req > s.size()) {
            uint32_t cur_data = gmem.Read<uint32_t>(obj);
            uint32_t cur_cap = (cur_data && cur_data != g_str_empty_data_va)
                                   ? gmem.Read<uint32_t>(StrRepFromData(cur_data) + 4) : 0;
            if (req > cur_cap) {
                uint32_t rep = AllocStringRep(req, 1);
                void* dst = gmem.GuestToHost(rep + kRepHeaderBytes);
                std::memcpy(dst, s.data(), s.size());
                static_cast<char*>(dst)[s.size()] = '\0';
                gmem.Write<uint32_t>(rep + 0, static_cast<uint32_t>(s.size()));
                gmem.Write<uint32_t>(obj, rep + kRepHeaderBytes);
            }
        }
    });
    rt.RegisterThunk("__ZNSs9_M_mutateEmmm", [](ThunkContext& ctx) {
        uint32_t obj = ctx.ArgU32(0);
        uint32_t pos = ctx.ArgU32(1), len1 = ctx.ArgU32(2), len2 = ctx.ArgU32(3);
        std::string s = ReadGuestStdString(obj);
        if (pos <= s.size()) {
            s.replace(pos, len1, std::string(len2, '\0'));
            WriteGuestStdString(obj, s.data(), static_cast<uint32_t>(s.size()));
        }
    });
    rt.RegisterThunk("__ZNKSs4findEcm", [](ThunkContext& ctx) {
        std::string s = ReadGuestStdString(ctx.ArgU32(0));
        size_t pos = s.find(static_cast<char>(ctx.ArgI32(1)), ctx.ArgU32(2));
        ctx.ReturnU32(pos == std::string::npos ? 0xFFFFFFFFu : static_cast<uint32_t>(pos));
    });
    rt.RegisterThunk("__ZNKSs4findEPKcmm", [](ThunkContext& ctx) {
        std::string s = ReadGuestStdString(ctx.ArgU32(0));
        const char* p = static_cast<const char*>(ctx.ArgHostPtr(1));
        size_t pos = s.find(p ? p : "", ctx.ArgU32(2), ctx.ArgU32(3));
        ctx.ReturnU32(pos == std::string::npos ? 0xFFFFFFFFu : static_cast<uint32_t>(pos));
    });
    rt.RegisterThunk("__ZNKSs5rfindEcm", [](ThunkContext& ctx) {
        std::string s = ReadGuestStdString(ctx.ArgU32(0));
        size_t pos = s.rfind(static_cast<char>(ctx.ArgI32(1)), ctx.ArgU32(2));
        ctx.ReturnU32(pos == std::string::npos ? 0xFFFFFFFFu : static_cast<uint32_t>(pos));
    });
    rt.RegisterThunk("__ZNKSs12find_last_ofEPKcmm", [](ThunkContext& ctx) {
        std::string s = ReadGuestStdString(ctx.ArgU32(0));
        const char* p = static_cast<const char*>(ctx.ArgHostPtr(1));
        size_t pos = s.find_last_of(p ? p : "", ctx.ArgU32(2), ctx.ArgU32(3));
        ctx.ReturnU32(pos == std::string::npos ? 0xFFFFFFFFu : static_cast<uint32_t>(pos));
    });
    rt.RegisterThunk("__ZNKSs16find_last_not_ofEPKcmm", [](ThunkContext& ctx) {
        std::string s = ReadGuestStdString(ctx.ArgU32(0));
        const char* p = static_cast<const char*>(ctx.ArgHostPtr(1));
        size_t pos = s.find_last_not_of(p ? p : "", ctx.ArgU32(2), ctx.ArgU32(3));
        ctx.ReturnU32(pos == std::string::npos ? 0xFFFFFFFFu : static_cast<uint32_t>(pos));
    });
    rt.RegisterThunk("__ZNKSs7compareEPKc", [](ThunkContext& ctx) {
        std::string s = ReadGuestStdString(ctx.ArgU32(0));
        ctx.ReturnI32(s.compare(ctx.ArgString(1).c_str()));
    });

    // std::wstring (wchar_t = 32-bit UTF-32 on Darwin i386)
    rt.RegisterThunk("__ZNSbIwSt11char_traitsIwESaIwEE4_Rep10_M_destroyERKS1_", [](ThunkContext& ctx) {
        uint32_t rep_va = ctx.ArgU32(0);
        if (rep_va && rep_va != g_wstr_empty_rep_va) GuestMemory::Instance().Free(rep_va);
    });
    rt.RegisterThunk("__ZNSbIwSt11char_traitsIwESaIwEEC1ERKS2_", [](ThunkContext& ctx) {
        uint32_t obj = ctx.ArgU32(0);
        std::u32string w = ReadGuestStdWString(ctx.ArgU32(1));
        GuestMemory::Instance().Write<uint32_t>(obj, g_wstr_empty_data_va);
        WriteGuestStdWString(obj, w.data(), static_cast<uint32_t>(w.size()));
    });
    rt.RegisterThunk("__ZNSbIwSt11char_traitsIwESaIwEE6assignEPKwm", [](ThunkContext& ctx) {
        uint32_t obj = ctx.ArgU32(0);
        const char32_t* p = static_cast<const char32_t*>(ctx.ArgHostPtr(1));
        WriteGuestStdWString(obj, p, ctx.ArgU32(2));
        ctx.ReturnU32(obj);
    });
    rt.RegisterThunk("__ZNSbIwSt11char_traitsIwESaIwEE6assignERKS2_", [](ThunkContext& ctx) {
        uint32_t obj = ctx.ArgU32(0);
        if (obj != ctx.ArgU32(1)) {
            std::u32string w = ReadGuestStdWString(ctx.ArgU32(1));
            WriteGuestStdWString(obj, w.data(), static_cast<uint32_t>(w.size()));
        }
        ctx.ReturnU32(obj);
    });
    rt.RegisterThunk("__ZNSbIwSt11char_traitsIwESaIwEE7reserveEm", [](ThunkContext&) {});

    // std::_List_node_base (+0 _M_next, +4 _M_prev)
    rt.RegisterThunk("__ZNSt15_List_node_base4hookEPS_", [](ThunkContext& ctx) {
        auto& gmem = GuestMemory::Instance();
        uint32_t self = ctx.ArgU32(0);
        uint32_t pos = ctx.ArgU32(1);
        uint32_t prev = gmem.Read<uint32_t>(pos + 4);
        gmem.Write<uint32_t>(self + 0, pos);
        gmem.Write<uint32_t>(self + 4, prev);
        gmem.Write<uint32_t>(prev + 0, self);
        gmem.Write<uint32_t>(pos + 4, self);
    });
    rt.RegisterThunk("__ZNSt15_List_node_base6unhookEv", [](ThunkContext& ctx) {
        auto& gmem = GuestMemory::Instance();
        uint32_t self = ctx.ArgU32(0);
        uint32_t next = gmem.Read<uint32_t>(self + 0);
        uint32_t prev = gmem.Read<uint32_t>(self + 4);
        gmem.Write<uint32_t>(prev + 0, next);
        gmem.Write<uint32_t>(next + 4, prev);
    });
    rt.RegisterThunk("__ZNSt15_List_node_base8transferEPS_S0_", [](ThunkContext& ctx) {
        auto& gmem = GuestMemory::Instance();
        uint32_t pos = ctx.ArgU32(0);
        uint32_t first = ctx.ArgU32(1);
        uint32_t last = ctx.ArgU32(2);
        if (pos == last) return;
        uint32_t last_prev = gmem.Read<uint32_t>(last + 4);
        uint32_t first_prev = gmem.Read<uint32_t>(first + 4);
        uint32_t pos_prev = gmem.Read<uint32_t>(pos + 4);
        gmem.Write<uint32_t>(last_prev + 0, pos);
        gmem.Write<uint32_t>(first_prev + 0, last);
        gmem.Write<uint32_t>(pos_prev + 0, first);
        uint32_t tmp = gmem.Read<uint32_t>(pos + 4);
        gmem.Write<uint32_t>(pos + 4, gmem.Read<uint32_t>(last + 4));
        gmem.Write<uint32_t>(last + 4, gmem.Read<uint32_t>(first + 4));
        gmem.Write<uint32_t>(first + 4, tmp);
    });

    // std::_Rb_tree helpers (used by all std::map / std::set in Shank)
    rt.RegisterThunk("__ZSt18_Rb_tree_incrementPSt18_Rb_tree_node_base", [](ThunkContext& ctx) {
        ctx.ReturnU32(RbMem{GuestMemory::Instance()}.increment(ctx.ArgU32(0)));
    });
    rt.RegisterThunk("__ZSt18_Rb_tree_incrementPKSt18_Rb_tree_node_base", [](ThunkContext& ctx) {
        ctx.ReturnU32(RbMem{GuestMemory::Instance()}.increment(ctx.ArgU32(0)));
    });
    rt.RegisterThunk("__ZSt18_Rb_tree_decrementPSt18_Rb_tree_node_base", [](ThunkContext& ctx) {
        ctx.ReturnU32(RbMem{GuestMemory::Instance()}.decrement(ctx.ArgU32(0)));
    });
    rt.RegisterThunk("__ZSt18_Rb_tree_decrementPKSt18_Rb_tree_node_base", [](ThunkContext& ctx) {
        ctx.ReturnU32(RbMem{GuestMemory::Instance()}.decrement(ctx.ArgU32(0)));
    });
    rt.RegisterThunk("__ZSt29_Rb_tree_insert_and_rebalancebPSt18_Rb_tree_node_baseS0_RS_", [](ThunkContext& ctx) {
        RbMem{GuestMemory::Instance()}.insert_and_rebalance((ctx.ArgU32(0) & 0xFF) != 0, ctx.ArgU32(1), ctx.ArgU32(2), ctx.ArgU32(3));
    });
    rt.RegisterThunk("__ZSt28_Rb_tree_rebalance_for_erasePSt18_Rb_tree_node_baseRS_", [](ThunkContext& ctx) {
        ctx.ReturnU32(RbMem{GuestMemory::Instance()}.rebalance_for_erase(ctx.ArgU32(0), ctx.ArgU32(1)));
    });

    // iostreams / ostringstream / cout
    rt.RegisterThunk("__ZNSt8ios_base4InitC1Ev", [](ThunkContext&) {});
    rt.RegisterThunk("__ZNSt8ios_base4InitD1Ev", [](ThunkContext&) {});
    rt.RegisterThunk("__ZNSt8ios_baseD2Ev", [](ThunkContext&) {});
    rt.RegisterThunk("__ZNSt6localeD1Ev", [](ThunkContext&) {});
    rt.RegisterThunk("__ZNSi3getEv", [](ThunkContext& ctx) { ctx.ReturnI32(-1); });
    rt.RegisterThunk("__ZNSi4peekEv", [](ThunkContext& ctx) { ctx.ReturnI32(-1); });

    rt.RegisterThunk("__ZNSt19basic_ostringstreamIcSt11char_traitsIcESaIcEEC1ESt13_Ios_Openmode", [](ThunkContext& ctx) {
        uint32_t self = ctx.ArgU32(0);
        std::lock_guard<std::mutex> lk(g_oss_mutex);
        auto*& oss = g_oss_by_base[self];
        if (!oss) oss = new GuestOss{self, {}};
        else oss->buf.clear();
    });
    // stringbuf::str() const -> sret std::string
    rt.RegisterThunk("__ZNKSt15basic_stringbufIcSt11char_traitsIcESaIcEE3strEv", [](ThunkContext& ctx) {
        uint32_t sret_va = ctx.ArgU32(0);
        uint32_t sb_va = ctx.ArgU32(1);
        GuestMemory::Instance().Write<uint32_t>(sret_va, g_str_empty_data_va);
        if (GuestOss* oss = FindOssNear(sb_va)) {
            WriteGuestStdString(sret_va, oss->buf.data(), static_cast<uint32_t>(oss->buf.size()));
        }
        ctx.ReturnSret(sret_va);
    });
    rt.RegisterThunk("__ZNKSt9basic_iosIcSt11char_traitsIcEE5widenEc", [](ThunkContext& ctx) {
        ctx.ReturnI32(ctx.ArgI32(1) & 0xFF);
    });
    rt.RegisterThunk("__ZNSo3putEc", [](ThunkContext& ctx) {
        uint32_t self = ctx.ArgU32(0);
        char ch = static_cast<char>(ctx.ArgI32(1));
        if (self == g_cout_va) std::putchar(ch);
        else if (GuestOss* oss = FindOssNear(self)) oss->buf.push_back(ch);
        ctx.ReturnU32(self);
    });
    rt.RegisterThunk("__ZNSo5flushEv", [](ThunkContext& ctx) {
        uint32_t self = ctx.ArgU32(0);
        if (self == g_cout_va) std::fflush(stdout);
        ctx.ReturnU32(self);
    });
    rt.RegisterThunk("__ZNSo9_M_insertIdEERSoT_", [](ThunkContext& ctx) {
        uint32_t self = ctx.ArgU32(0);
        double d = ctx.ArgF64(1);
        std::ostringstream ss;
        ss << d;
        std::string s = ss.str();
        if (self == g_cout_va) std::fwrite(s.data(), 1, s.size(), stdout);
        else if (GuestOss* oss = FindOssNear(self)) oss->buf.append(s);
        ctx.ReturnU32(self);
    });
    rt.RegisterThunk("__ZNSolsEi", [](ThunkContext& ctx) {
        uint32_t self = ctx.ArgU32(0);
        int32_t v = ctx.ArgI32(1);
        std::string s = std::to_string(v);
        if (self == g_cout_va) std::fwrite(s.data(), 1, s.size(), stdout);
        else if (GuestOss* oss = FindOssNear(self)) oss->buf.append(s);
        ctx.ReturnU32(self);
    });
    rt.RegisterThunk("__ZSt16__ostream_insertIcSt11char_traitsIcEERSt13basic_ostreamIT_T0_ES6_PKS3_i", [](ThunkContext& ctx) {
        uint32_t self = ctx.ArgU32(0);
        const char* p = static_cast<const char*>(ctx.ArgHostPtr(1));
        int32_t n = ctx.ArgI32(2);
        if (p && n > 0) {
            if (self == g_cout_va) std::fwrite(p, 1, n, stdout);
            else if (GuestOss* oss = FindOssNear(self)) oss->buf.append(p, n);
        }
        ctx.ReturnU32(self);
    });
    rt.RegisterThunk("__ZStlsIcSt11char_traitsIcESaIcEERSt13basic_ostreamIT_T0_ES7_RKSbIS4_S5_T1_E", [](ThunkContext& ctx) {
        uint32_t self = ctx.ArgU32(0);
        std::string s = ReadGuestStdString(ctx.ArgU32(1));
        if (self == g_cout_va) std::fwrite(s.data(), 1, s.size(), stdout);
        else if (GuestOss* oss = FindOssNear(self)) oss->buf.append(s);
        ctx.ReturnU32(self);
    });
    rt.RegisterThunk("__ZStlsISt11char_traitsIcEERSt13basic_ostreamIcT_ES5_c", [](ThunkContext& ctx) {
        uint32_t self = ctx.ArgU32(0);
        char ch = static_cast<char>(ctx.ArgI32(1));
        if (self == g_cout_va) std::putchar(ch);
        else if (GuestOss* oss = FindOssNear(self)) oss->buf.push_back(ch);
        ctx.ReturnU32(self);
    });
}

} // namespace shank1
