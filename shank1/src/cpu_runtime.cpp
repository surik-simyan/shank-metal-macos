#include "cpu_runtime.h"
#include "guest_mem.h"

#include <architecture/i386/table.h>
#include <i386/user_ldt.h>
#include <pthread.h>
#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <unordered_map>

extern "C" {
uint64_t run_compat32(uint32_t eip, uint32_t esp, uint16_t cs32);
void lp32_import_gateway(void);

uint16_t lp32_cs32 = 0;
uint32_t lp32_landing32 = 0;
}

namespace shank1 {

namespace {

struct ThunkEntry {
    std::string name;
    ThunkHandler fn;
};

constexpr uint32_t kMaxThunks = 8192;
constexpr uint32_t kThunkSlotStride = 16u;

std::mutex g_sym_mutex;
ThunkEntry g_thunks[kMaxThunks]; // 1-based
std::atomic<uint32_t> g_num_thunks{1};
std::unordered_map<std::string, uint32_t> g_thunk_va_by_name;
std::unordered_map<std::string, uint32_t> g_data_va_by_name;

constexpr uint32_t kExitThunkOffset         = 0x0000u;
constexpr uint32_t kExitFarPointerOffset    = 0x0010u;
constexpr uint32_t kGatewayFarPointerOffset = 0x0040u;
constexpr uint32_t kSetjmpStubOffset        = 0x1000u;
constexpr uint32_t kLongjmpStubOffset       = 0x1040u;
constexpr uint32_t kHost64PadsOffset        = 0xD000u;
constexpr uint32_t kReturn64Offset          = kHost64PadsOffset + 0x000u;
constexpr uint32_t kGateway64Offset         = kHost64PadsOffset + 0x040u;
constexpr uint32_t kReturn64AltOffset       = kHost64PadsOffset + 0x080u;
constexpr uint32_t kGateway64AltOffset      = kHost64PadsOffset + 0x0C0u;
constexpr uint32_t kLanding32Offset         = 0xE000u;
constexpr uint32_t kLanding32AltOffset      = 0xE040u;
constexpr uint32_t kModeCountersOffset      = 0xF000u;
constexpr uint32_t kWrongModeTo64Counter    = kGuestCtrlBaseVA + kModeCountersOffset + 0u;
constexpr uint32_t kWrongModeTo32Counter    = kGuestCtrlBaseVA + kModeCountersOffset + 4u;
constexpr uint32_t kModeGuardFailedCounter  = kGuestCtrlBaseVA + kModeCountersOffset + 8u;

struct __attribute__((packed)) FarPtr32 {
    uint32_t offset;
    uint16_t selector;
};

struct TraceEntry {
    uint32_t id = 0;
    uint32_t ret_eip = 0;
};
constexpr uint32_t kRecentTraceSize = 64;

struct ThreadStackState {
    int active_depth = 0;
    uint32_t cur_esp = kGuestMainStackTop;
    uint32_t owned_stack_top = 0;
    TraceEntry recent[kRecentTraceSize]{};
    uint32_t recent_pos = 0;
    ~ThreadStackState() {
        if (owned_stack_top && GuestMemory::Instance().IsInitialized()) {
            GuestMemory::Instance().FreeStack(owned_stack_top);
        }
    }
};

thread_local ThreadStackState t_state;
thread_local bool t_guest_lock_held = false;
thread_local uint8_t t_fp_kind = 0;
thread_local float t_fp_f = 0.0f;
thread_local double t_fp_d = 0.0;
thread_local bool t_pop_sret = false;

pthread_mutex_t g_guest_exec_lock = PTHREAD_MUTEX_INITIALIZER;
bool g_guest_exec_lock_disabled = true;

inline uint8_t* VA2Ptr(uint32_t va) {
    return reinterpret_cast<uint8_t*>(static_cast<uintptr_t>(va));
}

inline void EmitU32(uint8_t* p, uint32_t v) {
    std::memcpy(p, &v, 4);
}

inline void EmitU64(uint8_t* p, uint64_t v) {
    std::memcpy(p, &v, 8);
}

inline uint8_t* EmitBytes(uint8_t* p, const uint8_t* src, size_t n) {
    std::memcpy(p, src, n);
    return p + n;
}

inline void PrepareGuestDataSegments() {
    uint16_t selector = 0;
    __asm__ volatile("movw %%ss, %0; movw %0, %%ds; movw %0, %%es"
                     : "=&r"(selector) :: "memory");
}

uint8_t* EmitRecovery32(uint8_t* dst, uint32_t counter, uint32_t retry, uint16_t cs64) {
    static const uint8_t kLockInc[] = {0xF0, 0xFF, 0x05};
    uint8_t* p = EmitBytes(dst, kLockInc, sizeof(kLockInc));
    EmitU32(p, counter);
    p += 4;
    if (!retry) {
        *p++ = 0xCC;
        return p;
    }
    *p++ = 0xEA;
    EmitU32(p, retry);
    p += 4;
    std::memcpy(p, &cs64, 2);
    return p + 2;
}

void EmitGateway64Pad(uint8_t* dst, uint32_t retry, uint16_t cs64) {
    static const uint8_t kProbe[] = {0x31, 0xC0, 0x40, 0x90, 0x85, 0xC0, 0x75, 0x0C};
    uint8_t* p = EmitBytes(dst, kProbe, sizeof(kProbe));
    p[0] = 0x48;
    p[1] = 0xB8;
    EmitU64(p + 2, reinterpret_cast<uint64_t>(lp32_import_gateway));
    p[10] = 0xFF;
    p[11] = 0xE0;
    p += 12;
    EmitRecovery32(p, retry ? kWrongModeTo64Counter : kModeGuardFailedCounter, retry, cs64);
}

void EmitReturn64Pad(uint8_t* dst, uint32_t retry, uint16_t cs64) {
    static const uint8_t kReturn64[] = {
        0x89, 0xC0,             // movl %eax, %eax
        0x48, 0xC1, 0xE2, 0x20, // shlq $32, %rdx
        0x48, 0x09, 0xD0,       // orq %rdx, %rax
        0x4C, 0x87, 0xF4,       // xchgq %r14, %rsp
        0x48, 0x83, 0xC4, 0x18, // addq $24, %rsp
        0x41, 0x5F,             // popq %r15
        0x41, 0x5E,             // popq %r14
        0x41, 0x5D,             // popq %r13
        0x41, 0x5C,             // popq %r12
        0x5B,                   // popq %rbx
        0x5D,                   // popq %rbp
        0xC3                    // retq
    };
    static const uint8_t kProbe[] = {
        0x31, 0xC9, 0x41, 0xFF, 0xC1, 0x85, 0xC9, 0x75, static_cast<uint8_t>(sizeof(kReturn64))
    };
    uint8_t* p = EmitBytes(dst, kProbe, sizeof(kProbe));
    p = EmitBytes(p, kReturn64, sizeof(kReturn64));
    EmitRecovery32(p, retry ? kWrongModeTo64Counter : kModeGuardFailedCounter, retry, cs64);
}

void EmitLanding32(uint8_t* dst, uint32_t retry) {
    static const uint8_t kProbe[] = {0x31, 0xC9, 0x41, 0xFF, 0xC1, 0x85, 0xC9, 0x74, 0x01, 0xC3};
    uint8_t* p = EmitBytes(dst, kProbe, sizeof(kProbe));
    static const uint8_t kLockIncAbs[] = {0xF0, 0xFF, 0x04, 0x25};
    p = EmitBytes(p, kLockIncAbs, sizeof(kLockIncAbs));
    EmitU32(p, retry ? kWrongModeTo32Counter : kModeGuardFailedCounter);
    p += 4;
    if (!retry) {
        *p = 0xCC;
        return;
    }
    static const uint8_t kStoreR14[] = {0x41, 0xC7, 0x06};
    p = EmitBytes(p, kStoreR14, sizeof(kStoreR14));
    EmitU32(p, retry);
    p += 4;
    static const uint8_t kLjmpR14[] = {0x41, 0xFF, 0x2E};
    EmitBytes(p, kLjmpR14, sizeof(kLjmpR14));
}

bool AllocateCs32() {
    ldt_entry_t entry{};
    entry.code.limit00 = 0xFFFF;
    entry.code.type = DESC_CODE_READ;
    entry.code.dpl = 3;
    entry.code.present = 1;
    entry.code.limit16 = 0x0F;
    entry.code.opsz = DESC_CODE_32B;
    entry.code.granular = DESC_GRAN_PAGE;

    const int index = 32;
    if (i386_set_ldt(index, &entry, 1) < 0) {
        std::perror("[cpu_runtime] i386_set_ldt(cs32)");
        return false;
    }
    lp32_cs32 = static_cast<uint16_t>((index << 3) | 7);
    return true;
}

void BuildTransitionBridge(uint32_t& out_setjmp_va, uint32_t& out_longjmp_va) {
    uint8_t* code = VA2Ptr(kGuestCtrlBaseVA);
    uint16_t cs64 = 0;
    __asm__ volatile("movw %%cs, %0" : "=r"(cs64));

    // Zero counters
    std::memset(code + kModeCountersOffset, 0, 16);

    // Exit thunk: ljmp *(kGuestCtrlBaseVA + kExitFarPointerOffset)
    code[kExitThunkOffset + 0] = 0xFF;
    code[kExitThunkOffset + 1] = 0x2D;
    EmitU32(code + kExitThunkOffset + 2, kGuestCtrlBaseVA + kExitFarPointerOffset);

    FarPtr32 exit_far{kGuestCtrlBaseVA + kReturn64Offset, cs64};
    std::memcpy(code + kExitFarPointerOffset, &exit_far, sizeof(exit_far));

    EmitReturn64Pad(code + kReturn64Offset, kGuestCtrlBaseVA + kReturn64AltOffset, cs64);
    EmitReturn64Pad(code + kReturn64AltOffset, 0, cs64);

    FarPtr32 gateway_far{kGuestCtrlBaseVA + kGateway64Offset, cs64};
    std::memcpy(code + kGatewayFarPointerOffset, &gateway_far, sizeof(gateway_far));

    EmitGateway64Pad(code + kGateway64Offset, kGuestCtrlBaseVA + kGateway64AltOffset, cs64);
    EmitGateway64Pad(code + kGateway64AltOffset, 0, cs64);

    EmitLanding32(code + kLanding32Offset, kGuestCtrlBaseVA + kLanding32AltOffset);
    EmitLanding32(code + kLanding32AltOffset, 0);
    lp32_landing32 = kGuestCtrlBaseVA + kLanding32Offset;

    // Pure-i386 setjmp(env) / longjmp(env, val) stubs
    static const uint8_t kSetjmp32[] = {
        0x8B, 0x44, 0x24, 0x04, // mov 4(%esp), %eax (env)
        0x8B, 0x0C, 0x24,       // mov (%esp), %ecx (ret_eip)
        0x8D, 0x54, 0x24, 0x04, // lea 4(%esp), %edx (caller esp after ret)
        0x89, 0x18,             // mov %ebx, 0(%eax)
        0x89, 0x70, 0x04,       // mov %esi, 4(%eax)
        0x89, 0x78, 0x08,       // mov %edi, 8(%eax)
        0x89, 0x68, 0x0C,       // mov %ebp, 12(%eax)
        0x89, 0x50, 0x10,       // mov %edx, 16(%eax)
        0x89, 0x48, 0x14,       // mov %ecx, 20(%eax)
        0x31, 0xC0,             // xor %eax, %eax
        0xC3                    // ret
    };
    std::memcpy(code + kSetjmpStubOffset, kSetjmp32, sizeof(kSetjmp32));
    out_setjmp_va = kGuestCtrlBaseVA + kSetjmpStubOffset;

    static const uint8_t kLongjmp32[] = {
        0x8B, 0x54, 0x24, 0x04, // mov 4(%esp), %edx (env)
        0x8B, 0x44, 0x24, 0x08, // mov 8(%esp), %eax (val)
        0x85, 0xC0,             // test %eax, %eax
        0x75, 0x01,             // jnz +1
        0x40,                   // inc %eax
        0x8B, 0x1A,             // mov 0(%edx), %ebx
        0x8B, 0x72, 0x04,       // mov 4(%edx), %esi
        0x8B, 0x7A, 0x08,       // mov 8(%edx), %edi
        0x8B, 0x6A, 0x0C,       // mov 12(%edx), %ebp
        0x8B, 0x62, 0x10,       // mov 16(%edx), %esp
        0xFF, 0x62, 0x14        // jmp *20(%edx)
    };
    std::memcpy(code + kLongjmpStubOffset, kLongjmp32, sizeof(kLongjmp32));
    out_longjmp_va = kGuestCtrlBaseVA + kLongjmpStubOffset;
}

} // namespace

extern "C" {

void lp32_guest_execution_enter(void) {
    if (g_guest_exec_lock_disabled || t_guest_lock_held) {
        PrepareGuestDataSegments();
        return;
    }
    pthread_mutex_lock(&g_guest_exec_lock);
    t_guest_lock_held = true;
    PrepareGuestDataSegments();
}

void lp32_guest_execution_leave(void) {
    if (g_guest_exec_lock_disabled || !t_guest_lock_held) return;
    t_guest_lock_held = false;
    pthread_mutex_unlock(&g_guest_exec_lock);
}

uint64_t lp32_dispatch_import(uint32_t id, uint32_t guest_esp, uint32_t ret_eip) {
    return CpuRuntime::Instance().DispatchImport(id, guest_esp, ret_eip);
}

uint32_t* lp32_adjust_sret_stack(uint32_t* stack) {
    if (t_pop_sret) {
        t_pop_sret = false;
        stack[2] = stack[1];
        return stack + 1;
    }
    return stack;
}

void lp32_apply_thread_return_state(void) {
    uint8_t kind = t_fp_kind;
    if (kind) {
        t_fp_kind = 0;
        if (kind == 1) {
            __asm__ volatile("flds %0" : : "m"(t_fp_f));
        } else {
            __asm__ volatile("fldl %0" : : "m"(t_fp_d));
        }
    }
}

} // extern "C"

uint32_t ThunkContext::ArgU32(int slot) const {
    return GuestMemory::Instance().Read<uint32_t>(esp + 4u + static_cast<uint32_t>(slot) * 4u);
}

int32_t ThunkContext::ArgI32(int slot) const {
    return static_cast<int32_t>(ArgU32(slot));
}

uint64_t ThunkContext::ArgU64(int slot) const {
    uint32_t lo = ArgU32(slot);
    uint32_t hi = ArgU32(slot + 1);
    return static_cast<uint64_t>(lo) | (static_cast<uint64_t>(hi) << 32);
}

float ThunkContext::ArgF32(int slot) const {
    uint32_t raw = ArgU32(slot);
    float f = 0.0f;
    std::memcpy(&f, &raw, sizeof(f));
    return f;
}

double ThunkContext::ArgF64(int slot) const {
    uint64_t raw = ArgU64(slot);
    double d = 0.0;
    std::memcpy(&d, &raw, sizeof(d));
    return d;
}

void* ThunkContext::ArgHostPtr(int slot) const {
    uint32_t va = ArgU32(slot);
    return va ? GuestMemory::Instance().GuestToHost(va) : nullptr;
}

std::string ThunkContext::ArgString(int slot) const {
    uint32_t va = ArgU32(slot);
    return va ? GuestMemory::Instance().ReadCString(va) : std::string();
}

void ThunkContext::ReturnVoid() {
    ret_val = 0;
    fp_kind = 0;
    pop_sret = false;
    custom_flow = true;
}

void ThunkContext::ReturnU32(uint32_t v) {
    ret_val = v;
    fp_kind = 0;
    pop_sret = false;
    custom_flow = true;
}

void ThunkContext::ReturnU64(uint64_t v) {
    ret_val = v;
    fp_kind = 0;
    pop_sret = false;
    custom_flow = true;
}

void ThunkContext::ReturnF32(float v) {
    ret_val = 0;
    fp_kind = 1;
    fp_f = v;
    pop_sret = false;
    custom_flow = true;
}

void ThunkContext::ReturnF64(double v) {
    ret_val = 0;
    fp_kind = 2;
    fp_d = v;
    pop_sret = false;
    custom_flow = true;
}

void ThunkContext::ReturnSret(uint32_t sret_guest_ptr) {
    ret_val = sret_guest_ptr;
    fp_kind = 0;
    pop_sret = true;
    custom_flow = true;
}

CpuRuntime& CpuRuntime::Instance() {
    static CpuRuntime inst;
    return inst;
}

bool CpuRuntime::Init() {
    if (!GuestMemory::Instance().Init()) return false;
    if (lp32_cs32 == 0) {
        if (!AllocateCs32()) return false;
    }
    BuildTransitionBridge(setjmp_stub_va_, longjmp_stub_va_);
    g_guest_exec_lock_disabled = (std::getenv("SHANK1_GUEST_LOCK") == nullptr);

    std::lock_guard<std::mutex> lock(g_sym_mutex);
    if (g_thunks[0].name.empty()) {
        g_thunks[0] = ThunkEntry{"<invalid>", {}};
        g_num_thunks.store(1, std::memory_order_release);
    }
    return true;
}

void CpuRuntime::Shutdown() {
    std::lock_guard<std::mutex> lock(g_sym_mutex);
    uint32_t n = g_num_thunks.load(std::memory_order_relaxed);
    for (uint32_t i = 0; i < n && i < kMaxThunks; ++i) {
        g_thunks[i] = ThunkEntry{};
    }
    g_num_thunks.store(1, std::memory_order_release);
    g_thunk_va_by_name.clear();
    g_data_va_by_name.clear();
}

uint32_t CpuRuntime::RegisterThunk(const std::string& name, ThunkHandler fn) {
    std::lock_guard<std::mutex> lock(g_sym_mutex);
    if (g_thunks[0].name.empty()) {
        g_thunks[0] = ThunkEntry{"<invalid>", {}};
    }
    auto it = g_thunk_va_by_name.find(name);
    if (it != g_thunk_va_by_name.end()) {
        uint32_t va = it->second;
        if (va >= kThunkBaseVA && va < kThunkBaseVA + kThunkSize) {
            uint32_t id = (va - kThunkBaseVA) / kThunkSlotStride;
            g_thunks[id].fn = std::move(fn);
        }
        return va;
    }
    uint32_t id = g_num_thunks.load(std::memory_order_relaxed);
    if (id >= kMaxThunks) {
        std::fprintf(stderr, "[cpu_runtime] Out of thunk slots (max=%u) for '%s'\n", kMaxThunks, name.c_str());
        std::abort();
    }
    uint32_t va = kThunkBaseVA + id * kThunkSlotStride;
    g_thunks[id] = ThunkEntry{name, std::move(fn)};
    g_num_thunks.store(id + 1u, std::memory_order_release);
    g_thunk_va_by_name[name] = va;

    // Emit i386 thunk: pushl $id; ljmp *(gateway_far_pointer)
    uint8_t* stub = VA2Ptr(va);
    stub[0] = 0x68;
    EmitU32(stub + 1, id);
    stub[5] = 0xFF;
    stub[6] = 0x2D;
    EmitU32(stub + 7, kGuestCtrlBaseVA + kGatewayFarPointerOffset);
    return va;
}

uint32_t CpuRuntime::RegisterGuestStub(const std::string& name, uint32_t guest_va) {
    std::lock_guard<std::mutex> lock(g_sym_mutex);
    g_thunk_va_by_name[name] = guest_va;
    return guest_va;
}

uint32_t CpuRuntime::RegisterDataSymbol(const std::string& name, uint32_t size, uint32_t align) {
    std::lock_guard<std::mutex> lock(g_sym_mutex);
    auto it = g_data_va_by_name.find(name);
    if (it != g_data_va_by_name.end()) {
        return it->second;
    }
    uint32_t va = GuestMemory::Instance().AllocData(size, align);
    g_data_va_by_name[name] = va;
    return va;
}

ImportResolution CpuRuntime::ResolveSymbol(const std::string& name) {
    {
        std::lock_guard<std::mutex> lock(g_sym_mutex);
        auto dit = g_data_va_by_name.find(name);
        if (dit != g_data_va_by_name.end()) {
            return ImportResolution{false, dit->second};
        }
        auto tit = g_thunk_va_by_name.find(name);
        if (tit != g_thunk_va_by_name.end()) {
            return ImportResolution{true, tit->second};
        }
    }

    static std::mutex s_warn_mu;
    uint32_t va = RegisterThunk(name, [name](ThunkContext& ctx) {
        static std::unordered_map<std::string, int> s_counts;
        bool should_log = false;
        {
            std::lock_guard<std::mutex> lk(s_warn_mu);
            int& c = s_counts[name];
            if (c < 5) {
                ++c;
                should_log = true;
            }
        }
        if (should_log) {
            std::fprintf(stderr, "[UNIMPL THUNK] %s (ret=0x%08x arg0=0x%08x arg1=0x%08x)\n",
                         name.c_str(), ctx.ret_eip, ctx.ArgU32(0), ctx.ArgU32(1));
        }
        ctx.ReturnU32(0);
    });
    return ImportResolution{true, va};
}

void CpuRuntime::DumpRecentThunks() const {
    uint32_t pos = t_state.recent_pos;
    uint32_t count = std::min(pos, kRecentTraceSize);
    uint32_t n_thunks = g_num_thunks.load(std::memory_order_acquire);
    std::fprintf(stderr, "=== Last %u thunks (this thread) ===\n", count);
    for (uint32_t i = 0; i < count; ++i) {
        const auto& e = t_state.recent[(pos - count + i) & (kRecentTraceSize - 1u)];
        const char* nm = (e.id < n_thunks) ? g_thunks[e.id].name.c_str() : "<unknown>";
        std::fprintf(stderr, "  %s <- 0x%08x\n", nm, e.ret_eip);
    }
}

uint64_t CpuRuntime::DispatchImport(uint32_t id, uint32_t guest_esp, uint32_t ret_eip) {
    uint32_t n_thunks = g_num_thunks.load(std::memory_order_acquire);
    if (id == 0 || id >= n_thunks) {
        std::fprintf(stderr, "[cpu_runtime] Invalid thunk ID %u ret=0x%08x\n", id, ret_eip);
        std::abort();
    }
    const ThunkEntry& entry = g_thunks[id];

    uint32_t prev_esp = t_state.cur_esp;
    t_state.cur_esp = guest_esp;
    t_state.recent[t_state.recent_pos++ & (kRecentTraceSize - 1u)] = TraceEntry{id, ret_eip};

    if (trace_thunks_) {
        std::fprintf(stderr, "[thunk] %s(0x%08x, 0x%08x, 0x%08x) ret=0x%08x esp=0x%08x\n",
                     entry.name.c_str(),
                     GuestMemory::Instance().Read<uint32_t>(guest_esp + 4),
                     GuestMemory::Instance().Read<uint32_t>(guest_esp + 8),
                     GuestMemory::Instance().Read<uint32_t>(guest_esp + 12),
                     ret_eip, guest_esp);
    }

    ThunkContext ctx;
    ctx.esp = guest_esp;
    ctx.ret_eip = ret_eip;
    if (entry.fn) {
        entry.fn(ctx);
    }
    if (!ctx.custom_flow) {
        ctx.ReturnVoid();
    }

    t_fp_kind = ctx.fp_kind;
    t_fp_f = ctx.fp_f;
    t_fp_d = ctx.fp_d;
    t_pop_sret = ctx.pop_sret;
    t_state.cur_esp = prev_esp;
    return ctx.ret_val;
}

uint32_t CpuRuntime::CallGuestFunc(uint32_t guest_va, const std::vector<uint32_t>& args) {
    auto& gmem = GuestMemory::Instance();
    if (t_state.active_depth == 0 && !pthread_main_np() && t_state.owned_stack_top == 0) {
        t_state.owned_stack_top = gmem.AllocStack();
        if (!t_state.owned_stack_top) {
            std::fprintf(stderr, "[cpu_runtime] Failed to allocate guest worker stack!\n");
            return 0;
        }
        t_state.cur_esp = t_state.owned_stack_top;
    }

    uint32_t caller_esp = t_state.cur_esp;
    uint32_t arg_words = static_cast<uint32_t>(args.size()) + 2u;
    uint32_t max_sp = caller_esp - 64u - arg_words * 4u;
    uint32_t sp = (max_sp & ~15u) | 8u;
    if (sp > max_sp) sp -= 16u;

    gmem.Write<uint32_t>(sp + 0u, guest_va);
    gmem.Write<uint32_t>(sp + 4u, kGuestHaltVA);
    for (size_t i = 0; i < args.size(); ++i) {
        gmem.Write<uint32_t>(sp + 8u + static_cast<uint32_t>(i) * 4u, args[i]);
    }

    uint8_t saved_fp_kind = t_fp_kind;
    float saved_fp_f = t_fp_f;
    double saved_fp_d = t_fp_d;
    bool saved_pop_sret = t_pop_sret;
    t_fp_kind = 0;
    t_pop_sret = false;

    ++t_state.active_depth;
    t_state.cur_esp = sp;
    lp32_guest_execution_enter();
    uint64_t r = run_compat32(lp32_landing32, sp, lp32_cs32);
    lp32_guest_execution_leave();
    --t_state.active_depth;
    t_state.cur_esp = caller_esp;

    t_fp_kind = saved_fp_kind;
    t_fp_f = saved_fp_f;
    t_fp_d = saved_fp_d;
    t_pop_sret = saved_pop_sret;
    return static_cast<uint32_t>(r & 0xFFFFFFFFu);
}

uint32_t CpuRuntime::CallGuestEntry(uint32_t entry_va, uint32_t argc, uint32_t argv_va,
                                    uint32_t envp_va, uint32_t apple_va) {
    return CallGuestFunc(entry_va, {argc, argv_va, envp_va, apple_va});
}

void CpuRuntime::GetModeGuardStats(uint32_t& to64, uint32_t& to32, uint32_t& failed) const {
    auto& gmem = GuestMemory::Instance();
    to64 = gmem.Read<uint32_t>(kWrongModeTo64Counter);
    to32 = gmem.Read<uint32_t>(kWrongModeTo32Counter);
    failed = gmem.Read<uint32_t>(kModeGuardFailedCounter);
}

} // namespace shank1
