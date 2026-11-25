#include "macho_loader.h"
#include "guest_mem.h"

#include <mach-o/loader.h>
#include <mach-o/nlist.h>
#include <mach-o/reloc.h>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <vector>

namespace shank1 {

namespace {

struct SectionMeta {
    std::string segname;
    std::string sectname;
    uint32_t addr = 0;
    uint32_t size = 0;
    uint32_t offset = 0;
    uint32_t flags = 0;
    uint32_t reserved1 = 0;
    uint32_t reserved2 = 0;
};

struct i386ThreadState {
    uint32_t eax, ebx, ecx, edx;
    uint32_t edi, esi, ebp, esp;
    uint32_t ss, eflags, eip, cs;
    uint32_t ds, es, fs, gs;
};

} // namespace

bool LoadMachO32(const std::string& path,
                 const ImportResolver& resolver,
                 LoadedMachO& out,
                 std::string* err_out) {
    std::ifstream ifs(path, std::ios::binary | std::ios::ate);
    if (!ifs) {
        if (err_out) *err_out = "Failed to open Mach-O: " + path;
        return false;
    }
    const size_t file_size = static_cast<size_t>(ifs.tellg());
    ifs.seekg(0);
    std::vector<uint8_t> raw(file_size);
    if (!ifs.read(reinterpret_cast<char*>(raw.data()), file_size)) {
        if (err_out) *err_out = "Failed to read Mach-O";
        return false;
    }

    if (file_size < sizeof(mach_header)) {
        if (err_out) *err_out = "Truncated Mach-O header";
        return false;
    }

    const auto* hdr = reinterpret_cast<const mach_header*>(raw.data());
    if (hdr->magic != MH_MAGIC || hdr->cputype != CPU_TYPE_I386) {
        if (err_out) *err_out = "Expected 32-bit i386 Mach-O (MH_MAGIC)";
        return false;
    }

    auto& gmem = GuestMemory::Instance();
    if (!gmem.IsInitialized()) {
        if (err_out) *err_out = "GuestMemory not initialized";
        return false;
    }

    std::vector<SectionMeta> sections;
    symtab_command symtab{};
    dysymtab_command dysymtab{};
    bool has_symtab = false;
    bool has_dysymtab = false;

    size_t cmd_off = sizeof(mach_header);
    for (uint32_t i = 0; i < hdr->ncmds; ++i) {
        if (cmd_off + sizeof(load_command) > file_size) break;
        const auto* lc = reinterpret_cast<const load_command*>(raw.data() + cmd_off);

        if (lc->cmd == LC_SEGMENT) {
            const auto* seg = reinterpret_cast<const segment_command*>(lc);
            std::string segname(seg->segname, strnlen(seg->segname, 16));
            if (seg->vmaddr >= kGuestArenaMinVA &&
                static_cast<uint64_t>(seg->vmaddr) + seg->vmsize < kGuestDataPoolStart) {
                void* seg_ptr = gmem.GuestToHost(seg->vmaddr);
                if (seg->vmsize > 0 && seg_ptr) {
                    std::memset(seg_ptr, 0, seg->vmsize);
                }
                if (seg->filesize > 0 && seg->fileoff + seg->filesize <= file_size && seg_ptr) {
                    std::memcpy(seg_ptr, raw.data() + seg->fileoff, seg->filesize);
                }
                out.image_end = std::max(out.image_end, seg->vmaddr + seg->vmsize);
                if (segname == "__TEXT") {
                    out.code_end_va = (seg->vmaddr + seg->vmsize + 0xFFFu) & ~0xFFFu;
                }
            }

            const auto* sects = reinterpret_cast<const section*>(raw.data() + cmd_off + sizeof(segment_command));
            for (uint32_t s = 0; s < seg->nsects; ++s) {
                SectionMeta sm;
                sm.segname = std::string(sects[s].segname, strnlen(sects[s].segname, 16));
                sm.sectname = std::string(sects[s].sectname, strnlen(sects[s].sectname, 16));
                sm.addr = sects[s].addr;
                sm.size = sects[s].size;
                sm.offset = sects[s].offset;
                sm.flags = sects[s].flags;
                sm.reserved1 = sects[s].reserved1;
                sm.reserved2 = sects[s].reserved2;
                sections.push_back(std::move(sm));
            }
        } else if (lc->cmd == LC_SYMTAB) {
            symtab = *reinterpret_cast<const symtab_command*>(lc);
            has_symtab = true;
        } else if (lc->cmd == LC_DYSYMTAB) {
            dysymtab = *reinterpret_cast<const dysymtab_command*>(lc);
            has_dysymtab = true;
        } else if (lc->cmd == LC_UNIXTHREAD) {
            // load_command (8) + flavor (4) + count (4) + state
            if (lc->cmdsize >= 16 + sizeof(i386ThreadState)) {
                const auto* ts = reinterpret_cast<const i386ThreadState*>(raw.data() + cmd_off + 16);
                out.entry_eip = ts->eip;
            }
        }

        cmd_off += lc->cmdsize;
    }

    if (!has_symtab || !has_dysymtab || out.entry_eip == 0) {
        if (err_out) *err_out = "Missing symtab, dysymtab, or LC_UNIXTHREAD entry";
        return false;
    }

    const auto* nlists = reinterpret_cast<const struct nlist*>(raw.data() + symtab.symoff);
    const char* strtab = reinterpret_cast<const char*>(raw.data() + symtab.stroff);
    const auto* indirect = reinterpret_cast<const uint32_t*>(raw.data() + dysymtab.indirectsymoff);

    auto get_sym_name = [&](uint32_t sym_idx) -> std::string {
        if (sym_idx >= symtab.nsyms) return {};
        uint32_t strx = nlists[sym_idx].n_un.n_strx;
        if (strx >= symtab.strsize) return {};
        return std::string(strtab + strx);
    };

    for (uint32_t i = 0; i < symtab.nsyms; ++i) {
        uint8_t type = nlists[i].n_type & N_TYPE;
        if (type == N_SECT || type == N_ABS) {
            out.defined_symbols[get_sym_name(i)] = nlists[i].n_value;
        }
    }

    auto resolve_import = [&](const std::string& name) -> uint32_t {
        auto it = out.bound_imports.find(name);
        if (it != out.bound_imports.end()) return it->second;
        ImportResolution res = resolver(name);
        out.bound_imports[name] = res.guest_va;
        return res.guest_va;
    };

    // Extract __mod_init_func and bind __nl_symbol_ptr / __la_symbol_ptr
    for (const auto& sm : sections) {
        uint32_t stype = sm.flags & SECTION_TYPE;
        if (stype == S_MOD_INIT_FUNC_POINTERS) {
            uint32_t count = sm.size / 4;
            for (uint32_t i = 0; i < count; ++i) {
                uint32_t fn_va = gmem.Read<uint32_t>(sm.addr + i * 4);
                if (fn_va) out.mod_init_funcs.push_back(fn_va);
            }
        } else if (stype == S_NON_LAZY_SYMBOL_POINTERS || stype == S_LAZY_SYMBOL_POINTERS) {
            uint32_t count = sm.size / 4;
            for (uint32_t i = 0; i < count; ++i) {
                uint32_t ind_idx = sm.reserved1 + i;
                if (ind_idx >= dysymtab.nindirectsyms) break;
                uint32_t sym_idx = indirect[ind_idx];
                if (sym_idx & (INDIRECT_SYMBOL_LOCAL | INDIRECT_SYMBOL_ABS)) {
                    continue;
                }
                if (sym_idx >= symtab.nsyms) continue;
                const auto& nl = nlists[sym_idx];
                uint8_t type = nl.n_type & N_TYPE;
                uint32_t target_va = 0;
                if (type == N_UNDF) {
                    target_va = resolve_import(get_sym_name(sym_idx));
                } else {
                    target_va = nl.n_value;
                }
                if (target_va) {
                    gmem.Write<uint32_t>(sm.addr + i * 4, target_va);
                    if (stype == S_NON_LAZY_SYMBOL_POINTERS) ++out.bound_nl_ptrs;
                    else ++out.bound_la_ptrs;
                }
            }
        }
    }

    // Apply ALL external relocations (both N_UNDF imports and N_SECT coalesced symbols)
    const auto* extrels = reinterpret_cast<const relocation_info*>(raw.data() + dysymtab.extreloff);
    for (uint32_t i = 0; i < dysymtab.nextrel; ++i) {
        const auto& r = extrels[i];
        if (!r.r_extern) continue;
        if (r.r_symbolnum >= symtab.nsyms) continue;
        const auto& nl = nlists[r.r_symbolnum];

        uint32_t va = 0;
        if ((nl.n_type & N_TYPE) == N_UNDF) {
            va = resolve_import(get_sym_name(r.r_symbolnum));
        } else {
            va = nl.n_value;
        }
        uint32_t slot_va = static_cast<uint32_t>(r.r_address);
        if (!gmem.IsValidVA(slot_va, 4)) continue;

        uint32_t cur = gmem.Read<uint32_t>(slot_va);
        if (r.r_pcrel) {
            gmem.Write<uint32_t>(slot_va, va - (slot_va + 4));
        } else {
            gmem.Write<uint32_t>(slot_va, va + cur);
        }
        ++out.bound_extrelocs;
    }

    return true;
}

} // namespace shank1
