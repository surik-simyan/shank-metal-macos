#include "guest_mem.h"
#include <sys/mman.h>
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <vector>

extern "C" uint8_t lp32_legacy_reservation[];

namespace shank1 {

namespace {

inline uint8_t* VA2Ptr(uint32_t va) {
    return reinterpret_cast<uint8_t*>(static_cast<uintptr_t>(va));
}

constexpr uint32_t kAllocMagicLive = 0x53484B31u;    // 'SHK1' (pool/free-list eligible)
constexpr uint32_t kAllocMagicFree = 0x53484B46u;    // 'SHKF' (free)
constexpr uint32_t kAllocMagicAligned = 0x53484B41u; // 'SHKA' (align > 16 bump alloc)

struct alignas(16) AllocHeader {
    uint32_t magic;
    uint32_t total_size; // usable payload size in bytes
    uint32_t user_size;
    uint32_t next_free;  // VA of next free block in bin / large list
};
static_assert(sizeof(AllocHeader) == 16, "AllocHeader must be 16 bytes");

constexpr int kNumSmallBins = 26;
constexpr int kNumTlsBins = 18; // bins 0..17 (<= 4096 bytes)
constexpr uint32_t kTlsMaxPerBin = 32;
constexpr uint32_t kBinSizes[kNumSmallBins] = {
    16,    32,    48,    64,    80,    96,    112,   128,
    192,   256,   384,   512,   768,   1024,  1536,  2048,
    3072,  4096,  6144,  8192,  12288, 16384, 24576, 32768,
    49152, 65536
};

int SizeToBin(uint32_t req) {
    for (int i = 0; i < kNumSmallBins; ++i) {
        if (req <= kBinSizes[i]) return i;
    }
    return -1;
}

std::mutex g_heap_mutex;
std::mutex g_bin_mutex[kNumSmallBins];
uint32_t g_bin_heads[kNumSmallBins] = {};
std::mutex g_large_mutex;
uint32_t g_large_free_head = 0;
std::atomic<uint32_t> g_heap_high_water{kGuestHeapStart};
std::atomic<uint32_t> g_alloc_epoch{1};
std::vector<std::pair<uint32_t, uint32_t>> g_free_stacks; // (stack_top, aligned_size)

struct TlsAllocCache {
    uint32_t epoch = 0;
    uint32_t heads[kNumTlsBins] = {};
    uint32_t counts[kNumTlsBins] = {};
};
thread_local TlsAllocCache t_alloc_cache;

inline TlsAllocCache& GetTlsCache() {
    uint32_t ep = g_alloc_epoch.load(std::memory_order_acquire);
    if (t_alloc_cache.epoch != ep) {
        std::memset(t_alloc_cache.heads, 0, sizeof(t_alloc_cache.heads));
        std::memset(t_alloc_cache.counts, 0, sizeof(t_alloc_cache.counts));
        t_alloc_cache.epoch = ep;
    }
    return t_alloc_cache;
}

inline AllocHeader* HeaderFromVA(uint32_t va) {
    return reinterpret_cast<AllocHeader*>(VA2Ptr(va - static_cast<uint32_t>(sizeof(AllocHeader))));
}

} // namespace

GuestMemory& GuestMemory::Instance() {
    static GuestMemory inst;
    return inst;
}

bool GuestMemory::Init() {
    if (initialized_) return true;

    uintptr_t legacy_base = 0;
    __asm__("movabsq $_lp32_legacy_reservation, %0" : "=r"(legacy_base));
    if (legacy_base != kGuestArenaMinVA) {
        std::fprintf(stderr,
                     "[guest_mem] __LEGACY reservation at 0x%llx (expected 0x%08x)\n",
                     static_cast<unsigned long long>(legacy_base), kGuestArenaMinVA);
        return false;
    }

    arena_ = nullptr;
    thunk_page_ = VA2Ptr(kThunkBaseVA);
    ctrl_page_ = VA2Ptr(kGuestCtrlBaseVA);
    std::memset(thunk_page_, 0xCC, kThunkSize);
    std::memset(ctrl_page_, 0xCC, kGuestCtrlSize);

    initialized_ = true;
    data_cursor_ = kGuestDataPoolStart;
    heap_cursor_ = kGuestHeapStart;
    stack_cursor_ = kGuestStackPoolBase;
    std::memset(g_bin_heads, 0, sizeof(g_bin_heads));
    g_large_free_head = 0;
    g_heap_high_water.store(kGuestHeapStart, std::memory_order_release);
    g_alloc_epoch.fetch_add(1, std::memory_order_acq_rel);
    return true;
}

void GuestMemory::Shutdown() {
    std::lock_guard<std::mutex> lock(g_heap_mutex);
    std::memset(g_bin_heads, 0, sizeof(g_bin_heads));
    g_large_free_head = 0;
    g_heap_high_water.store(kGuestHeapStart, std::memory_order_release);
    g_alloc_epoch.fetch_add(1, std::memory_order_acq_rel);
    g_free_stacks.clear();
    initialized_ = false;
    arena_ = nullptr;
    thunk_page_ = nullptr;
    ctrl_page_ = nullptr;
}

bool GuestMemory::IsValidVA(uint32_t va, size_t size) const {
    if (va >= kGuestArenaMinVA && static_cast<uint64_t>(va) + size <= kGuestArenaSize) {
        return true;
    }
    if (va >= kGuestCtrlBaseVA && static_cast<uint64_t>(va) + size <= kGuestCtrlBaseVA + kGuestCtrlSize) {
        return true;
    }
    return false;
}

void* GuestMemory::GuestToHost(uint32_t va) const {
    if (!initialized_) return nullptr;
    if (va >= kGuestArenaMinVA && va < kGuestArenaSize) {
        return VA2Ptr(va);
    }
    if (va >= kGuestCtrlBaseVA && va < kGuestCtrlBaseVA + kGuestCtrlSize) {
        return VA2Ptr(va);
    }
    return nullptr;
}

uint32_t GuestMemory::HostToGuest(const void* ptr) const {
    if (!ptr || !initialized_) return 0;
    auto p = reinterpret_cast<uintptr_t>(ptr);
    if (p >= kGuestArenaMinVA && p < kGuestArenaSize) {
        return static_cast<uint32_t>(p);
    }
    if (p >= kGuestCtrlBaseVA && p < kGuestCtrlBaseVA + kGuestCtrlSize) {
        return static_cast<uint32_t>(p);
    }
    return 0;
}

std::string GuestMemory::ReadCString(uint32_t va, size_t maxLen) const {
    const char* s = static_cast<const char*>(GuestToHost(va));
    if (!s) return {};
    size_t avail = kGuestArenaSize - va;
    if (va >= kGuestCtrlBaseVA) avail = (kGuestCtrlBaseVA + kGuestCtrlSize) - va;
    size_t limit = std::min(maxLen, avail);
    size_t len = 0;
    while (len < limit && s[len] != '\0') {
        ++len;
    }
    return std::string(s, len);
}

uint32_t GuestMemory::AllocData(size_t size, size_t align) {
    std::lock_guard<std::mutex> lock(g_heap_mutex);
    if (align < 1) align = 1;
    uint32_t mask = static_cast<uint32_t>(align - 1);
    uint32_t va = (data_cursor_ + mask) & ~mask;
    uint32_t end = va + static_cast<uint32_t>(std::max<size_t>(size, 1));
    if (end > kGuestDataPoolEnd) {
        std::fprintf(stderr, "[guest_mem] OUT OF DATA POOL (%u)\n", end);
        return 0;
    }
    data_cursor_ = end;
    std::memset(VA2Ptr(va), 0, size);
    return va;
}

uint32_t GuestMemory::AllocString(const char* s) {
    if (!s) return 0;
    size_t len = std::strlen(s) + 1;
    uint32_t va = AllocData(len, 4);
    if (va) {
        std::memcpy(VA2Ptr(va), s, len);
    }
    return va;
}

uint32_t GuestMemory::MallocAligned(uint32_t size, uint32_t align) {
    if (align < 16) align = 16;
    uint32_t req = (std::max<uint32_t>(size, 16u) + 15u) & ~15u;

    if (align == 16) {
        int bin = SizeToBin(req);
        if (bin >= 0) {
            uint32_t bsz = kBinSizes[bin];
            if (bin < kNumTlsBins) {
                TlsAllocCache& tls = GetTlsCache();
                if (tls.heads[bin] != 0) {
                    uint32_t va = tls.heads[bin];
                    AllocHeader* hdr = HeaderFromVA(va);
                    tls.heads[bin] = hdr->next_free;
                    tls.counts[bin]--;
                    hdr->magic = kAllocMagicLive;
                    hdr->user_size = size;
                    hdr->next_free = 0;
                    return va;
                }
            }

            {
                std::lock_guard<std::mutex> lk(g_bin_mutex[bin]);
                if (g_bin_heads[bin] != 0) {
                    uint32_t ret = g_bin_heads[bin];
                    AllocHeader* rhdr = HeaderFromVA(ret);
                    uint32_t cur = rhdr->next_free;
                    rhdr->magic = kAllocMagicLive;
                    rhdr->user_size = size;
                    rhdr->next_free = 0;

                    if (bin < kNumTlsBins) {
                        TlsAllocCache& tls = GetTlsCache();
                        uint32_t batch = 0;
                        while (cur != 0 && batch < 8 && tls.counts[bin] < kTlsMaxPerBin) {
                            AllocHeader* nhdr = HeaderFromVA(cur);
                            uint32_t nxt = nhdr->next_free;
                            nhdr->next_free = tls.heads[bin];
                            tls.heads[bin] = cur;
                            tls.counts[bin]++;
                            cur = nxt;
                            ++batch;
                        }
                    }
                    g_bin_heads[bin] = cur;
                    return ret;
                }
            }

            // Bump allocate 1 block (or an 8-block slab for <= 512B bins) from guest heap
            uint32_t nblocks = (bin <= 11) ? 8u : 1u;
            uint32_t stride = sizeof(AllocHeader) + bsz;
            uint32_t va0 = 0;
            {
                std::lock_guard<std::mutex> lk(g_heap_mutex);
                uint64_t need = static_cast<uint64_t>(stride) * nblocks;
                if (static_cast<uint64_t>(heap_cursor_) + need > kGuestHeapEnd) {
                    nblocks = 1u;
                    need = stride;
                    if (static_cast<uint64_t>(heap_cursor_) + need > kGuestHeapEnd) {
                        std::fprintf(stderr, "[guest_mem] OUT OF HEAP (req=%u)\n", size);
                        return 0;
                    }
                }
                uint32_t base = heap_cursor_;
                heap_cursor_ += static_cast<uint32_t>(need);
                g_heap_high_water.store(heap_cursor_, std::memory_order_release);
                va0 = base + sizeof(AllocHeader);
            }

            AllocHeader* h0 = HeaderFromVA(va0);
            h0->magic = kAllocMagicLive;
            h0->total_size = bsz;
            h0->user_size = size;
            h0->next_free = 0;

            if (nblocks > 1) {
                TlsAllocCache& tls = GetTlsCache();
                for (uint32_t i = 1; i < nblocks; ++i) {
                    uint32_t vai = va0 + i * stride;
                    AllocHeader* hi = HeaderFromVA(vai);
                    hi->magic = kAllocMagicFree;
                    hi->total_size = bsz;
                    hi->user_size = 0;
                    hi->next_free = tls.heads[bin];
                    tls.heads[bin] = vai;
                    tls.counts[bin]++;
                }
            }
            return va0;
        }

        // Large allocation (> 64 KB): check large free list first
        {
            std::lock_guard<std::mutex> lk(g_large_mutex);
            uint32_t prev = 0;
            uint32_t cur = g_large_free_head;
            while (cur != 0) {
                AllocHeader* hdr = HeaderFromVA(cur);
                if (hdr->total_size >= req) {
                    if (prev == 0) g_large_free_head = hdr->next_free;
                    else HeaderFromVA(prev)->next_free = hdr->next_free;
                    hdr->magic = kAllocMagicLive;
                    hdr->user_size = size;
                    hdr->next_free = 0;
                    return cur;
                }
                prev = cur;
                cur = hdr->next_free;
            }
        }

        std::lock_guard<std::mutex> lk(g_heap_mutex);
        uint32_t stride = sizeof(AllocHeader) + req;
        if (static_cast<uint64_t>(heap_cursor_) + stride > kGuestHeapEnd) {
            std::fprintf(stderr, "[guest_mem] OUT OF HEAP (req=%u)\n", size);
            return 0;
        }
        uint32_t va = heap_cursor_ + sizeof(AllocHeader);
        heap_cursor_ += stride;
        g_heap_high_water.store(heap_cursor_, std::memory_order_release);
        AllocHeader* hdr = HeaderFromVA(va);
        hdr->magic = kAllocMagicLive;
        hdr->total_size = req;
        hdr->user_size = size;
        hdr->next_free = 0;
        return va;
    }

    // Over-aligned (> 16B) allocation
    std::lock_guard<std::mutex> lk(g_heap_mutex);
    uint32_t mask = align - 1u;
    uint32_t va = ((heap_cursor_ + sizeof(AllocHeader)) + mask) & ~mask;
    uint64_t end = static_cast<uint64_t>(va) + req;
    if (end > kGuestHeapEnd) {
        std::fprintf(stderr, "[guest_mem] OUT OF HEAP (req=%u align=%u)\n", size, align);
        return 0;
    }
    heap_cursor_ = static_cast<uint32_t>(end);
    g_heap_high_water.store(heap_cursor_, std::memory_order_release);
    AllocHeader* hdr = HeaderFromVA(va);
    hdr->magic = kAllocMagicAligned;
    hdr->total_size = req;
    hdr->user_size = size;
    hdr->next_free = 0;
    return va;
}

uint32_t GuestMemory::Malloc(uint32_t size) {
    return MallocAligned(size, 16);
}

uint32_t GuestMemory::Calloc(uint32_t count, uint32_t size) {
    uint64_t total = static_cast<uint64_t>(count) * size;
    if (total > 0x20000000ULL) return 0;
    uint32_t va = Malloc(static_cast<uint32_t>(total));
    if (va && total > 0) {
        std::memset(VA2Ptr(va), 0, static_cast<size_t>(total));
    }
    return va;
}

uint32_t GuestMemory::Realloc(uint32_t va, uint32_t size) {
    if (va == 0) return Malloc(size);
    if (size == 0) {
        Free(va);
        return 0;
    }

    uint32_t old_user_size = 0;
    uint32_t hw = g_heap_high_water.load(std::memory_order_acquire);
    if (va >= kGuestHeapStart + sizeof(AllocHeader) && va < hw && (va & 15u) == 0) {
        AllocHeader* hdr = HeaderFromVA(va);
        if (hdr->magic == kAllocMagicLive || hdr->magic == kAllocMagicAligned) {
            if (size <= hdr->total_size) {
                hdr->user_size = size;
                return va;
            }
            old_user_size = hdr->user_size;
        } else {
            std::fprintf(stderr, "[guest_mem] realloc of unknown va=0x%08x\n", va);
        }
    } else {
        std::fprintf(stderr, "[guest_mem] realloc of unknown va=0x%08x\n", va);
    }

    uint32_t nva = Malloc(size);
    if (!nva) return 0;
    if (old_user_size > 0) {
        std::memcpy(VA2Ptr(nva), VA2Ptr(va), std::min(old_user_size, size));
    }
    Free(va);
    return nva;
}

void GuestMemory::Free(uint32_t va) {
    if (va < kGuestHeapStart + sizeof(AllocHeader) || (va & 15u) != 0) return;
    if (va >= g_heap_high_water.load(std::memory_order_acquire)) return;

    AllocHeader* hdr = HeaderFromVA(va);
    uint32_t magic = hdr->magic;
    if (magic == kAllocMagicAligned) {
        hdr->magic = 0;
        return;
    }
    if (magic != kAllocMagicLive) {
        return; // Static/untracked or already freed
    }

    hdr->magic = kAllocMagicFree;
    uint32_t total = hdr->total_size;
    int bin = SizeToBin(total);
    if (bin >= 0) {
        if (bin < kNumTlsBins) {
            TlsAllocCache& tls = GetTlsCache();
            if (tls.counts[bin] >= kTlsMaxPerBin) {
                // Spill half of TLS cache (16 blocks) into shared bin in a single lock acquire
                uint32_t spill_head = tls.heads[bin];
                uint32_t spill_tail = spill_head;
                uint32_t cur = spill_head;
                for (uint32_t i = 0; i < 16 && cur != 0; ++i) {
                    spill_tail = cur;
                    cur = HeaderFromVA(cur)->next_free;
                    tls.counts[bin]--;
                }
                tls.heads[bin] = cur;
                if (spill_head != 0) {
                    std::lock_guard<std::mutex> lk(g_bin_mutex[bin]);
                    HeaderFromVA(spill_tail)->next_free = g_bin_heads[bin];
                    g_bin_heads[bin] = spill_head;
                }
            }
            hdr->next_free = tls.heads[bin];
            tls.heads[bin] = va;
            tls.counts[bin]++;
            return;
        }
        std::lock_guard<std::mutex> lk(g_bin_mutex[bin]);
        hdr->next_free = g_bin_heads[bin];
        g_bin_heads[bin] = va;
        return;
    }

    std::lock_guard<std::mutex> lk(g_large_mutex);
    hdr->next_free = g_large_free_head;
    g_large_free_head = va;
}

uint32_t GuestMemory::AllocStack(uint32_t size) {
    std::lock_guard<std::mutex> lock(g_heap_mutex);
    size = (size + 0xFFFu) & ~0xFFFu;
    for (auto it = g_free_stacks.begin(); it != g_free_stacks.end(); ++it) {
        if (it->second >= size) {
            uint32_t top = it->first;
            g_free_stacks.erase(it);
            return top;
        }
    }
    if (stack_cursor_ + size > kGuestMainStackTop - 0x00200000u) {
        std::fprintf(stderr, "[guest_mem] OUT OF STACK POOL\n");
        return 0;
    }
    uint32_t bottom = stack_cursor_;
    stack_cursor_ += size;
    // Return top of allocated stack (aligned down by 16)
    return (bottom + size) & ~15u;
}

void GuestMemory::FreeStack(uint32_t stack_top, uint32_t size) {
    if (!stack_top) return;
    std::lock_guard<std::mutex> lock(g_heap_mutex);
    size = (size + 0xFFFu) & ~0xFFFu;
    g_free_stacks.emplace_back(stack_top, size);
}

} // namespace shank1
