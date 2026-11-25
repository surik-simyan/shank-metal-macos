#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

namespace shank1 {

struct ImportResolution {
    bool     is_function = true;
    uint32_t guest_va    = 0; // Thunk VA (0x7E000000+id*4) or guest data VA
};

// Callback invoked by MachOLoader for each N_UNDF symbol imported by Shank.
using ImportResolver = std::function<ImportResolution(const std::string& name)>;

struct LoadedMachO {
    uint32_t entry_eip = 0;
    uint32_t image_base = 0x00001000u;
    uint32_t code_end_va = 0;
    uint32_t image_end  = 0;
    std::vector<uint32_t> mod_init_funcs;
    std::unordered_map<std::string, uint32_t> defined_symbols;
    std::unordered_map<std::string, uint32_t> bound_imports;
    size_t bound_nl_ptrs = 0;
    size_t bound_la_ptrs = 0;
    size_t bound_extrelocs = 0;
};

bool LoadMachO32(const std::string& path,
                 const ImportResolver& resolver,
                 LoadedMachO& out,
                 std::string* err_out = nullptr);

} // namespace shank1
