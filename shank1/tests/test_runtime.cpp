#include "cpu_runtime.h"
#include "guest_mem.h"
#include "macho_loader.h"

#include <atomic>
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>

using namespace shank1;

static void test_macho_loading() {
    auto& cpu = CpuRuntime::Instance();
    assert(cpu.Init());

    // Register a few known thunks + data symbols so we observe exact resolution counts
    cpu.RegisterDataSymbol("___CFConstantStringClassReference", 16, 4);
    cpu.RegisterDataSymbol("__ZTVN10__cxxabiv117__class_type_infoE", 64, 4);
    cpu.RegisterDataSymbol("__ZTVN10__cxxabiv120__si_class_type_infoE", 64, 4);
    cpu.RegisterDataSymbol("__ZTVN10__cxxabiv121__vmi_class_type_infoE", 64, 4);
    cpu.RegisterDataSymbol("__ZTISt11logic_error", 16, 4);

    LoadedMachO img;
    std::string err;
    const char* gdir = std::getenv("SHANK1_GAME_DIR");
    const char* home = std::getenv("HOME");
    std::string shank_path_str = ((gdir && gdir[0] != '\0')
        ? std::string(gdir)
        : (std::string(home ? home : "") + "/Library/Application Support/Steam/steamapps/common/Shank")) +
        "/Shank.app/Contents/MacOS/Shank";
    const char* shank_path = shank_path_str.c_str();
    bool ok = LoadMachO32(shank_path, [&](const std::string& name) {
        return cpu.ResolveSymbol(name);
    }, img, &err);
    assert(ok && err.c_str());

    printf("[test_runtime] Loaded Shank: entry=0x%08x mod_inits=%zu nl=%zu la=%zu extrel=%zu unique_imports=%zu defined=%zu\n",
           img.entry_eip, img.mod_init_funcs.size(),
           img.bound_nl_ptrs, img.bound_la_ptrs, img.bound_extrelocs,
           img.bound_imports.size(), img.defined_symbols.size());

    assert(img.entry_eip == 0x000066e0u);
    assert(img.mod_init_funcs.size() == 427);
    assert(img.bound_extrelocs == 13300);
    assert(img.bound_imports.size() == 445);

    // Verify RTTI vtable slot in __DATA at 0x6b2430 retained +8 addend on top of synthetic ZTV VA
    uint32_t expected_ztv = cpu.ResolveSymbol("__ZTVN10__cxxabiv117__class_type_infoE").guest_va;
    uint32_t slot_val = GuestMemory::Instance().Read<uint32_t>(0x6b2430);
    assert(slot_val == expected_ztv + 8);
}

static void test_abi_and_nested_callbacks() {
    auto& gmem = GuestMemory::Instance();
    auto& cpu = CpuRuntime::Instance();

    // Helper thunk `host_invoke(fn_va, x)`: calls guest fn_va(x) from host C++!
    uint32_t th_invoke = cpu.RegisterThunk("_test_invoke", [&](ThunkContext& ctx) {
        uint32_t fn_va = ctx.ArgU32(0);
        uint32_t x = ctx.ArgU32(1);
        uint32_t r = cpu.CallGuestFunc(fn_va, {x});
        ctx.ReturnU32(r + 100);
    });

    // Helper thunk `host_sret(out_ptr, val)`: writes [out_ptr]=val+1, returns sret ptr with ret $4!
    uint32_t th_sret = cpu.RegisterThunk("_test_sret", [&](ThunkContext& ctx) {
        uint32_t sret_va = ctx.ArgU32(0);
        uint32_t val = ctx.ArgU32(1);
        gmem.Write<uint32_t>(sret_va, val + 1);
        ctx.ReturnSret(sret_va);
    });

    // Helper thunk `mul_double(a, b)` returning double in x87 ST(0)
    uint32_t th_mul_double = cpu.RegisterThunk("_test_mul_double", [&](ThunkContext& ctx) {
        double a = ctx.ArgF64(0);
        double b = ctx.ArgF64(2);
        ctx.ReturnF64(a * b);
    });

    // Place executable guest test code in kGuestCtrlBaseVA (R|X) and scratch data at 0x01000800 (R|W)
    uint32_t cb_va = kGuestCtrlBaseVA + 0x0100u;
    uint8_t* p_cb = static_cast<uint8_t*>(gmem.GuestToHost(cb_va));
    uint8_t cb_code[] = {
        0x8B, 0x44, 0x24, 0x04, // mov eax, [esp+4]
        0x6B, 0xC0, 0x03,       // imul eax, eax, 3
        0xC3                    // ret
    };
    std::memcpy(p_cb, cb_code, sizeof(cb_code));

    // Guest outer function at kGuestCtrlBaseVA + 0x0200:
    //   1. Calls host_invoke(cb_va, 7) -> 7*3 + 100 = 121
    //   2. Calls host_sret(&buf, 41) using GCC i386 ABI (sub esp,4 after `ret $4`) -> buf=42, eax=&buf
    //   3. Returns [eax] + 121 -> 163
    uint32_t outer_va = kGuestCtrlBaseVA + 0x0200u;
    uint32_t pc = outer_va;
    auto emit8 = [&](uint8_t v) { gmem.Write<uint8_t>(pc++, v); };
    auto emit32 = [&](uint32_t v) { gmem.Write<uint32_t>(pc, v); pc += 4; };
    auto emit_call = [&](uint32_t target) {
        emit8(0xE8);
        emit32(target - (pc + 4));
    };

    // push ebx; sub esp, 16  (so [esp+0..15] scratch)
    emit8(0x53);
    emit8(0x83); emit8(0xEC); emit8(16);
    // push 7; push cb_va; call th_invoke; add esp, 8; mov ebx, eax
    emit8(0x6A); emit8(7);
    emit8(0x68); emit32(cb_va);
    emit_call(th_invoke);
    emit8(0x83); emit8(0xC4); emit8(8);
    emit8(0x89); emit8(0xC3); // mov ebx, eax

    // push 41; push 0x01000800 (sret out); call th_sret; sub esp, 4 (gcc i386 balance!); add esp, 8
    emit8(0x6A); emit8(41);
    emit8(0x68); emit32(0x01000800u);
    emit_call(th_sret);
    emit8(0x83); emit8(0xEC); emit8(4); // GCC sret rebalance
    emit8(0x83); emit8(0xC4); emit8(8);
    // mov eax, [eax]; add eax, ebx
    emit8(0x8B); emit8(0x00);
    emit8(0x01); emit8(0xD8);
    // add esp, 16; pop ebx; ret
    emit8(0x83); emit8(0xC4); emit8(16);
    emit8(0x5B);
    emit8(0xC3);

    uint32_t res = cpu.CallGuestFunc(outer_va);
    printf("[test_runtime] Nested CallGuestFunc + sret ABI result = %u (expected 163)\n", res);
    assert(res == 163u);

    // Test x87 FPU double return: mul_double(3.5, 2.5) -> fstpl [0x01000808] == 8.75
    uint32_t fp_va = kGuestCtrlBaseVA + 0x0300u;
    pc = fp_va;
    // sub esp, 16
    emit8(0x83); emit8(0xEC); emit8(16);
    // push double 2.5 (0x40040000_00000000) then 3.5 (0x400C0000_00000000)
    emit8(0x68); emit32(0x40040000u);
    emit8(0x68); emit32(0x00000000u);
    emit8(0x68); emit32(0x400C0000u);
    emit8(0x68); emit32(0x00000000u);
    emit_call(th_mul_double);
    emit8(0x83); emit8(0xC4); emit8(16);
    // fstpl [0x01000808] -> DD 1D <addr>
    emit8(0xDD); emit8(0x1D); emit32(0x01000808u);
    emit8(0x83); emit8(0xC4); emit8(16);
    emit8(0x31); emit8(0xC0); // xor eax, eax
    emit8(0xC3);             // ret
    cpu.CallGuestFunc(fp_va);
    double dbl_res = gmem.Read<double>(0x01000808u);
    printf("[test_runtime] x87 mul_double(3.5, 2.5) = %.6f\n", dbl_res);
    assert(dbl_res == 8.75);

    // Test pure-i386 _setjmp / _longjmp
    uint32_t jmp_va = kGuestCtrlBaseVA + 0x0380u;
    pc = jmp_va;
    // push ebx; push esi; mov ebx, 77; push 0x01000810; call setjmp; add esp, 4
    // test eax, eax; jnz jumped; push 42; push 0x01000810; call longjmp
    // jumped: add ebx, eax; mov eax, ebx; pop esi; pop ebx; ret  (77 + 42 == 119)
    emit8(0x53);
    emit8(0x56);
    emit8(0xBB); emit32(77u);
    emit8(0x68); emit32(0x01000810u);
    emit_call(cpu.SetjmpStubVA());
    emit8(0x83); emit8(0xC4); emit8(4);
    emit8(0x85); emit8(0xC0); // test eax, eax
    emit8(0x75); emit8(12);   // jnz +12 (skips push 42 (2) + push imm32 (5) + call rel32 (5) = 12 bytes)
    emit8(0x6A); emit8(42);
    emit8(0x68); emit32(0x01000810u);
    emit_call(cpu.LongjmpStubVA());
    // jumped:
    emit8(0x01); emit8(0xC3); // add ebx, eax
    emit8(0x89); emit8(0xD8); // mov eax, ebx
    emit8(0x5E);              // pop esi
    emit8(0x5B);              // pop ebx
    emit8(0xC3);              // ret
    uint32_t jres = cpu.CallGuestFunc(jmp_va);
    printf("[test_runtime] setjmp/longjmp result = %u (expected 119)\n", jres);
    assert(jres == 119u);

    // Test multi-threaded concurrent LP32 execution & mode-guard counters
    uint32_t th_add1 = cpu.RegisterThunk("_test_add1", [](ThunkContext& ctx) {
        ctx.ReturnU32(ctx.ArgU32(0) + 1u);
    });
    uint32_t mt_va = kGuestCtrlBaseVA + 0x0400u;
    pc = mt_va;
    emit8(0x55);                         // push ebp
    emit8(0x89); emit8(0xE5);            // mov ebp, esp
    emit8(0x83); emit8(0xEC); emit8(8);  // sub esp, 8
    emit8(0x8B); emit8(0x45); emit8(8);  // mov eax, [ebp+8]
    emit8(0x50);                         // push eax
    emit_call(cb_va);                    // call cb_va -> arg * 3
    emit8(0x83); emit8(0xC4); emit8(4);  // add esp, 4
    emit8(0x50);                         // push eax
    emit_call(th_add1);                  // call th_add1 -> arg * 3 + 1
    emit8(0x83); emit8(0xC4); emit8(4);  // add esp, 4
    emit8(0x89); emit8(0xEC);            // mov esp, ebp
    emit8(0x5D);                         // pop ebp
    emit8(0xC3);                         // ret

    constexpr int kThreads = 4;
    constexpr int kIters = 200;
    std::atomic<uint32_t> mt_failures{0};
    std::thread workers[kThreads];
    for (int t = 0; t < kThreads; ++t) {
        workers[t] = std::thread([&, t]() {
            for (int i = 0; i < kIters; ++i) {
                uint32_t val = static_cast<uint32_t>(t * 1000 + i + 1);
                uint32_t got = cpu.CallGuestFunc(mt_va, {val});
                if (got != val * 3u + 1u) {
                    mt_failures.fetch_add(1u, std::memory_order_relaxed);
                }
            }
        });
    }
    for (int t = 0; t < kThreads; ++t) {
        workers[t].join();
    }
    assert(mt_failures.load() == 0u);

    uint32_t to64 = 0, to32 = 0, failed = 0;
    cpu.GetModeGuardStats(to64, to32, failed);
    printf("[test_runtime] Concurrent LP32 (%dx%d calls) ok; mode_guards: to64=%u to32=%u failed=%u\n",
           kThreads, kIters, to64, to32, failed);
    assert(failed == 0u);

    // Also test heap allocator
    uint32_t h1 = gmem.Malloc(1024);
    uint32_t h2 = gmem.Calloc(10, 64);
    assert(h1 >= kGuestHeapStart && h2 > h1);
    uint32_t h1r = gmem.Realloc(h1, 4096);
    assert(h1r >= kGuestHeapStart);
    gmem.Free(h1r);
    gmem.Free(h2);
}

int main() {
    test_macho_loading();
    test_abi_and_nested_callbacks();
    printf("[test_runtime] ALL PASSED\n");
    return 0;
}
