#pragma once
#include "macho_loader.h"
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace shank1 {

struct ThunkContext {
    uint32_t esp = 0;
    uint32_t ret_eip = 0;
    uint64_t ret_val = 0;
    uint8_t  fp_kind = 0; // 0=none, 1=float, 2=double
    float    fp_f = 0.0f;
    double   fp_d = 0.0;
    bool     pop_sret = false;
    bool     custom_flow = false;

    // Stack argument helpers (slot 0 is [esp + 4])
    uint32_t    ArgU32(int slot) const;
    int32_t     ArgI32(int slot) const;
    uint64_t    ArgU64(int slot) const;
    float       ArgF32(int slot) const;
    double      ArgF64(int slot) const;
    uint32_t    ArgGuestPtr(int slot) const { return ArgU32(slot); }
    void*       ArgHostPtr(int slot) const;
    std::string ArgString(int slot) const;

    // Return value helpers (set EAX/EDX/ST(0) and handle return pop)
    void ReturnVoid();
    void ReturnU32(uint32_t v);
    void ReturnI32(int32_t v) { ReturnU32(static_cast<uint32_t>(v)); }
    void ReturnU64(uint64_t v);
    void ReturnF32(float v);
    void ReturnF64(double v);
    void ReturnSret(uint32_t sret_guest_ptr); // GCC 4.2 i386 ABI: EAX=ptr and ret $4
};

using ThunkHandler = std::function<void(ThunkContext&)>;

class CpuRuntime {
public:
    static CpuRuntime& Instance();

    bool Init();
    void Shutdown();

    // Register a named import thunk; returns 16-byte stub VA in [kThunkBaseVA ..)
    uint32_t RegisterThunk(const std::string& name, ThunkHandler fn);
    // Point a named import directly to an existing i386 guest routine
    uint32_t RegisterGuestStub(const std::string& name, uint32_t guest_va);
    // Register or lookup synthetic data global in guest memory
    uint32_t RegisterDataSymbol(const std::string& name, uint32_t size, uint32_t align = 16);

    ImportResolution ResolveSymbol(const std::string& name);

    // Run guest function at guest_va with args on stack; returns EAX
    uint32_t CallGuestFunc(uint32_t guest_va, const std::vector<uint32_t>& args = {});
    uint32_t CallGuestEntry(uint32_t entry_va, uint32_t argc, uint32_t argv_va, uint32_t envp_va, uint32_t apple_va);

    void SetTraceThunks(bool enable) { trace_thunks_ = enable; }
    bool TraceThunks() const { return trace_thunks_; }
    void SetCodeEndVA(uint32_t code_end_va) { code_end_va_ = code_end_va; }

    uint32_t SetjmpStubVA() const { return setjmp_stub_va_; }
    uint32_t LongjmpStubVA() const { return longjmp_stub_va_; }

    void DumpRecentThunks() const;
    void GetModeGuardStats(uint32_t& to64, uint32_t& to32, uint32_t& failed) const;
    uint64_t DispatchImport(uint32_t id, uint32_t guest_esp, uint32_t ret_eip);

private:
    CpuRuntime() = default;

    bool trace_thunks_ = false;
    uint32_t code_end_va_ = 0x006ae000u;
    uint32_t setjmp_stub_va_ = 0;
    uint32_t longjmp_stub_va_ = 0;
};

} // namespace shank1
