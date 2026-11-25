#pragma once
#include <cstddef>
#include <cstdint>
#include <string>

namespace shank1 {

// Fixed 32-bit guest address map inside the 1 GB host mmap arena
constexpr uint32_t kGuestArenaMinVA    = 0x00001000u;
constexpr size_t   kGuestArenaSize     = 0x40000000u; // 1 GB [0 .. 0x40000000)

constexpr uint32_t kGuestDataPoolStart = 0x02000000u; // Synthetic data globals (16 MB)
constexpr uint32_t kGuestDataPoolEnd   = 0x03000000u;

constexpr uint32_t kGuestHeapStart     = 0x08000000u; // Dynamic heap (704 MB)
constexpr uint32_t kGuestHeapEnd       = 0x34000000u;

constexpr uint32_t kGuestMainStackTop  = 0x3FFF0000u; // Main thread stack grows down from here
constexpr uint32_t kGuestStackPoolBase = 0x34000000u; // Worker thread stacks (~190 MB total)

constexpr uint32_t kThunkBaseVA        = 0x7E000000u; // Thunk trap space (4 bytes per thunk ID)
constexpr uint32_t kThunkSize          = 0x00100000u; // Up to 262,144 thunks

constexpr uint32_t kGuestCtrlBaseVA    = 0x7F000000u; // Halt stub + per-thread TLS scratch
constexpr uint32_t kGuestCtrlSize      = 0x00010000u; // 64 KB
constexpr uint32_t kGuestHaltVA        = 0x7F000000u;

class GuestMemory {
public:
    static GuestMemory& Instance();

    bool Init();
    void Shutdown();
    bool IsInitialized() const { return initialized_; }

    uint8_t* ArenaBase() const { return arena_; }

    bool IsValidVA(uint32_t va, size_t size = 1) const;
    void* GuestToHost(uint32_t va) const;
    uint32_t HostToGuest(const void* ptr) const;

    template <typename T>
    T Read(uint32_t va) const {
        T val{};
        if (const void* p = GuestToHost(va)) {
            if (IsValidVA(va, sizeof(T))) {
                std::memcpy(&val, p, sizeof(T));
            }
        }
        return val;
    }

    template <typename T>
    void Write(uint32_t va, const T& val) {
        if (void* p = GuestToHost(va)) {
            if (IsValidVA(va, sizeof(T))) {
                std::memcpy(p, &val, sizeof(T));
            }
        }
    }

    std::string ReadCString(uint32_t va, size_t maxLen = 1 << 20) const;
    uint32_t AllocData(size_t size, size_t align = 16);
    uint32_t AllocString(const char* s);

    // Guest heap allocator (thread-safe free-list + bump allocator)
    uint32_t Malloc(uint32_t size);
    uint32_t Calloc(uint32_t count, uint32_t size);
    uint32_t Realloc(uint32_t va, uint32_t size);
    void     Free(uint32_t va);
    uint32_t MallocAligned(uint32_t size, uint32_t align);

    // Worker thread stack allocator
    uint32_t AllocStack(uint32_t size = 0x00200000u); // 2 MB default
    void     FreeStack(uint32_t stack_top, uint32_t size = 0x00200000u);

    uint8_t* ThunkPage() const { return thunk_page_; }
    uint8_t* CtrlPage()  const { return ctrl_page_; }

private:
    GuestMemory() = default;
    bool initialized_ = false;
    uint8_t* arena_ = nullptr;
    uint8_t* thunk_page_ = nullptr;
    uint8_t* ctrl_page_ = nullptr;
    uint32_t data_cursor_ = kGuestDataPoolStart;
    uint32_t heap_cursor_ = kGuestHeapStart;
    uint32_t stack_cursor_ = kGuestStackPoolBase;
};

} // namespace shank1
