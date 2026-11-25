#include "thunks.h"
#include "cpu_runtime.h"
#include "guest_mem.h"



#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <dlfcn.h>
#include <mutex>
#include <unordered_map>

// Minimal SDL2 C declarations for bridging FMOD NOSOUND mixer output to CoreAudio
extern "C" {
struct SDL_AudioSpec {
    int freq;
    uint16_t format;
    uint8_t channels;
    uint8_t silence;
    uint16_t samples;
    uint16_t padding;
    uint32_t size;
    void (*callback)(void* userdata, uint8_t* stream, int len);
    void* userdata;
};
int SDL_InitSubSystem(uint32_t flags);
uint32_t SDL_OpenAudioDevice(const char* device, int iscapture,
                             const SDL_AudioSpec* desired, SDL_AudioSpec* obtained,
                             int allowed_changes);
void SDL_PauseAudioDevice(uint32_t dev, int pause_on);
int SDL_QueueAudio(uint32_t dev, const void* data, uint32_t len);
uint32_t SDL_GetQueuedAudioSize(uint32_t dev);
void SDL_ClearQueuedAudio(uint32_t dev);
void SDL_CloseAudioDevice(uint32_t dev);
const char* SDL_GetError(void);
}

namespace shank1 {

namespace {

std::mutex g_fmod_mutex;
void* g_fmodex = nullptr;
void* g_fmodevent = nullptr;

// Bidirectional handle table mapping real x86_64 host FMOD pointers <-> 32-bit guest tokens
std::unordered_map<uint32_t, void*> g_guest_to_host;
std::unordered_map<void*, uint32_t> g_host_to_guest;
uint32_t g_next_fmod_token = 0x12000001u;

uint32_t WrapFmodPtr(void* p) {
    if (!p) return 0;
    std::lock_guard<std::mutex> lk(g_fmod_mutex);
    auto it = g_host_to_guest.find(p);
    if (it != g_host_to_guest.end()) return it->second;
    uint32_t tok = g_next_fmod_token++;
    g_host_to_guest[p] = tok;
    g_guest_to_host[tok] = p;
    return tok;
}

uint32_t WrapFmodVirtualObj(void* p, uint32_t vtable_va) {
    if (!p) return 0;
    {
        std::lock_guard<std::mutex> lk(g_fmod_mutex);
        auto it = g_host_to_guest.find(p);
        if (it != g_host_to_guest.end()) {
            uint32_t existing = it->second;
            if (existing >= kGuestDataPoolStart && existing < kGuestDataPoolEnd) {
                GuestMemory::Instance().Write<uint32_t>(existing, vtable_va);
                return existing;
            }
        }
    }
    uint32_t guest_va = GuestMemory::Instance().AllocData(16, 8);
    GuestMemory::Instance().Write<uint32_t>(guest_va, vtable_va);
    std::lock_guard<std::mutex> lk(g_fmod_mutex);
    g_host_to_guest[p] = guest_va;
    g_guest_to_host[guest_va] = p;
    return guest_va;
}

uint32_t BuildFmodVtable(const char* cls_name, const std::vector<std::pair<const char*, ThunkHandler>>& methods) {
    auto& gmem = GuestMemory::Instance();
    auto& rt = CpuRuntime::Instance();
    uint32_t vt_va = gmem.AllocData(static_cast<uint32_t>(methods.size()) * 4u, 16);
    for (size_t i = 0; i < methods.size(); ++i) {
        std::string tname = std::string(cls_name) + "::" + methods[i].first;
        uint32_t fn_va = rt.RegisterThunk(tname, methods[i].second);
        gmem.Write<uint32_t>(vt_va + static_cast<uint32_t>(i) * 4u, fn_va);
    }
    return vt_va;
}

uint32_t g_vt_EventProject = 0;
uint32_t g_vt_EventGroup = 0;
uint32_t g_vt_EventCategory = 0;
uint32_t g_vt_MusicSystem = 0;
uint32_t g_vt_MusicPrompt = 0;

void* UnwrapFmodPtr(uint32_t tok) {
    if (!tok) return nullptr;
    std::lock_guard<std::mutex> lk(g_fmod_mutex);
    auto it = g_guest_to_host.find(tok);
    return (it != g_guest_to_host.end()) ? it->second : nullptr;
}

void RemoveFmodToken(uint32_t tok) {
    std::lock_guard<std::mutex> lk(g_fmod_mutex);
    auto it = g_guest_to_host.find(tok);
    if (it != g_guest_to_host.end()) {
        g_host_to_guest.erase(it->second);
        g_guest_to_host.erase(it);
    }
}

struct HostMusicEntity {
    const char* name;
    uint32_t    id;
    uint32_t    pad;
};
static_assert(sizeof(HostMusicEntity) == 16, "FMOD_MUSIC_ENTITY must be 16 bytes on x86_64");

struct HostMusicIterator {
    const HostMusicEntity* value;
    const char*            filter;
};

std::unordered_map<const HostMusicEntity*, uint32_t> g_music_entity_to_guest;
std::unordered_map<uint32_t, const HostMusicEntity*> g_guest_to_music_entity;

uint32_t WrapMusicEntity(const HostMusicEntity* ent) {
    if (!ent) return 0;
    std::lock_guard<std::mutex> lk(g_fmod_mutex);
    auto it = g_music_entity_to_guest.find(ent);
    if (it != g_music_entity_to_guest.end()) return it->second;
    auto& gmem = GuestMemory::Instance();
    uint32_t va = gmem.AllocData(8, 4);
    if (!va) return 0;
    uint32_t name_va = gmem.AllocString(ent->name ? ent->name : "");
    gmem.Write<uint32_t>(va + 0, name_va);
    gmem.Write<uint32_t>(va + 4, ent->id);
    g_music_entity_to_guest[ent] = va;
    g_guest_to_music_entity[va] = ent;
    return va;
}

const HostMusicEntity* UnwrapMusicEntity(uint32_t va) {
    if (!va) return nullptr;
    std::lock_guard<std::mutex> lk(g_fmod_mutex);
    auto it = g_guest_to_music_entity.find(va);
    return (it != g_guest_to_music_entity.end()) ? it->second : nullptr;
}

void EnsureFmodLoaded() {
    if (!g_fmodex) {
        g_fmodex = dlopen("@executable_path/libfmodex.dylib", RTLD_NOW | RTLD_GLOBAL);
        if (!g_fmodex) g_fmodex = dlopen("build/libfmodex.dylib", RTLD_NOW | RTLD_GLOBAL);
        if (!g_fmodex) std::fprintf(stderr, "[fmod] Failed to dlopen libfmodex: %s\n", dlerror());
    }
    if (!g_fmodevent) {
        g_fmodevent = dlopen("@executable_path/libfmodevent.dylib", RTLD_NOW | RTLD_GLOBAL);
        if (!g_fmodevent) g_fmodevent = dlopen("build/libfmodevent.dylib", RTLD_NOW | RTLD_GLOBAL);
        if (!g_fmodevent) std::fprintf(stderr, "[fmod] Failed to dlopen libfmodevent: %s\n", dlerror());
    }
}

template <typename Fn>
Fn ResolveFmod(void* lib, const char* name) {
    EnsureFmodLoaded();
    void* p = lib ? dlsym(lib, name) : nullptr;
    if (!p && g_fmodevent) p = dlsym(g_fmodevent, name);
    if (!p && g_fmodex) p = dlsym(g_fmodex, name);
    return reinterpret_cast<Fn>(p);
}

using MusicIterBeginFn = int(*)(void*, HostMusicIterator*, const char*);
using MusicIterNextFn = int(*)(void*, HostMusicIterator*);

int InvokeMusicIterBegin(MusicIterBeginFn fn, void* self, uint32_t it_va, uint32_t filter_va) {
    if (!it_va) return 37; // FMOD_ERR_INVALID_PARAM
    auto& gmem = GuestMemory::Instance();
    gmem.Write<uint32_t>(it_va + 0, 0);
    gmem.Write<uint32_t>(it_va + 4, filter_va);
    if (!fn || !self) return 37;
    const char* filter = filter_va ? static_cast<const char*>(gmem.GuestToHost(filter_va)) : nullptr;
    HostMusicIterator host_it{nullptr, filter};
    int r = fn(self, &host_it, filter);
    if (r == 0) {
        gmem.Write<uint32_t>(it_va + 0, WrapMusicEntity(host_it.value));
    }
    return r;
}

int InvokeMusicIterNext(MusicIterNextFn fn, void* self, uint32_t it_va) {
    if (!it_va) return 37;
    auto& gmem = GuestMemory::Instance();
    uint32_t cur_va = gmem.Read<uint32_t>(it_va + 0);
    uint32_t filter_va = gmem.Read<uint32_t>(it_va + 4);
    const char* filter = filter_va ? static_cast<const char*>(gmem.GuestToHost(filter_va)) : nullptr;
    HostMusicIterator host_it{UnwrapMusicEntity(cur_va), filter};
    if (!fn || !self || !host_it.value) {
        gmem.Write<uint32_t>(it_va + 0, 0);
        return 37;
    }
    int r = fn(self, &host_it);
    gmem.Write<uint32_t>(it_va + 0, (r == 0) ? WrapMusicEntity(host_it.value) : 0u);
    return r;
}

// Guest FMOD file callbacks stored if System::setFileSystem is invoked
struct GuestFmodFileCallbacks {
    uint32_t useropen = 0;
    uint32_t userclose = 0;
    uint32_t userread = 0;
    uint32_t userseek = 0;
    uint32_t userasyncread = 0;
    uint32_t userasynccancel = 0;
} g_file_cbs;

int FmodHostOpen(const char* name, int unicode, unsigned int* filesize, void** handle, void** userdata) {
    if (!g_file_cbs.useropen) return 1;
    auto& gmem = GuestMemory::Instance();
    uint32_t name_va = name ? gmem.Malloc(static_cast<uint32_t>(std::strlen(name) + 1)) : 0;
    if (name_va) std::strcpy(static_cast<char*>(gmem.GuestToHost(name_va)), name);
    uint32_t sz_va = gmem.Malloc(4);
    uint32_t h_va = gmem.Malloc(4);
    uint32_t ud_va = gmem.Malloc(4);
    gmem.Write<uint32_t>(sz_va, 0);
    gmem.Write<uint32_t>(h_va, 0);
    gmem.Write<uint32_t>(ud_va, 0);
    int res = static_cast<int>(CpuRuntime::Instance().CallGuestFunc(
        g_file_cbs.useropen, {name_va, static_cast<uint32_t>(unicode), sz_va, h_va, ud_va}));
    uint32_t fsz = gmem.Read<uint32_t>(sz_va);
    std::fprintf(stderr, "[fmod] FmodHostOpen('%s', unicode=%d) -> %d (size=%u)\n",
                 name ? name : "", unicode, res, fsz);
    if (filesize) *filesize = fsz;
    if (handle) *handle = reinterpret_cast<void*>(static_cast<uintptr_t>(gmem.Read<uint32_t>(h_va)));
    if (userdata) *userdata = reinterpret_cast<void*>(static_cast<uintptr_t>(gmem.Read<uint32_t>(ud_va)));
    if (name_va) gmem.Free(name_va);
    gmem.Free(sz_va);
    gmem.Free(h_va);
    gmem.Free(ud_va);
    return res;
}

int FmodHostClose(void* handle, void* userdata) {
    if (!g_file_cbs.userclose) return 1;
    return static_cast<int>(CpuRuntime::Instance().CallGuestFunc(
        g_file_cbs.userclose,
        {static_cast<uint32_t>(reinterpret_cast<uintptr_t>(handle)),
         static_cast<uint32_t>(reinterpret_cast<uintptr_t>(userdata))}));
}

int FmodHostRead(void* handle, void* buffer, unsigned int sizebytes, unsigned int* bytesread, void* userdata) {
    if (!g_file_cbs.userread) return 1;
    auto& gmem = GuestMemory::Instance();
    uint32_t buf_va = gmem.Malloc(sizebytes);
    uint32_t br_va = gmem.Malloc(4);
    gmem.Write<uint32_t>(br_va, 0);
    int res = static_cast<int>(CpuRuntime::Instance().CallGuestFunc(
        g_file_cbs.userread,
        {static_cast<uint32_t>(reinterpret_cast<uintptr_t>(handle)),
         buf_va, sizebytes, br_va,
         static_cast<uint32_t>(reinterpret_cast<uintptr_t>(userdata))}));
    uint32_t got = gmem.Read<uint32_t>(br_va);
    if (buffer && got > 0) std::memcpy(buffer, gmem.GuestToHost(buf_va), std::min(got, sizebytes));
    if (bytesread) *bytesread = got;
    gmem.Free(buf_va);
    gmem.Free(br_va);
    return res;
}

int FmodHostSeek(void* handle, unsigned int pos, void* userdata) {
    if (!g_file_cbs.userseek) return 1;
    return static_cast<int>(CpuRuntime::Instance().CallGuestFunc(
        g_file_cbs.userseek,
        {static_cast<uint32_t>(reinterpret_cast<uintptr_t>(handle)),
         pos,
         static_cast<uint32_t>(reinterpret_cast<uintptr_t>(userdata))}));
}

// Channel callback bridge
std::mutex g_chan_cb_mutex;
std::unordered_map<void*, uint32_t> g_chan_callbacks;

int FmodHostChannelCallback(void* channel, int type, void* cmd1, void* cmd2) {
    uint32_t guest_cb = 0;
    {
        std::lock_guard<std::mutex> lk(g_chan_cb_mutex);
        auto it = g_chan_callbacks.find(channel);
        if (it != g_chan_callbacks.end()) guest_cb = it->second;
    }
    if (!guest_cb) return 0;
    uint32_t ch_tok = WrapFmodPtr(channel);
    return static_cast<int>(CpuRuntime::Instance().CallGuestFunc(
        guest_cb,
        {ch_tok, static_cast<uint32_t>(type),
         static_cast<uint32_t>(reinterpret_cast<uintptr_t>(cmd1)),
         static_cast<uint32_t>(reinterpret_cast<uintptr_t>(cmd2))}));
}

// 64-bit host FMOD_CREATESOUNDEXINFO (fields with pointers widened for x86_64)
struct HostFmodCreateSoundExInfo {
    int          cbsize;
    unsigned int length;
    unsigned int fileoffset;
    int          numchannels;
    int          defaultfrequency;
    int          format;
    unsigned int decodebuffersize;
    int          initialsubsound;
    int          numsubsounds;
    int*         inclusionlist;
    int          inclusionlistnum;
    void*        pcmreadcallback;
    void*        pcmsetposcallback;
    void*        nonblockcallback;
    const char*  dlsname;
    const char*  encryptionkey;
    int          maxpolyphony;
    void*        userdata;
    int          suggestedsoundtype;
    void*        useropen;
    void*        userclose;
    void*        userread;
    void*        userseek;
    void*        userasyncread;
    void*        userasynccancel;
    int          speakermap;
    void*        initialsoundgroup;
    unsigned int initialseekposition;
    int          initialseekpostype;
    int          ignoresetfilesystem;
    unsigned int audioqueuepolicy;
    unsigned int minmidigranularity;
    int          nonblockthreadid;
    void*        fsbguid;
};
static_assert(sizeof(HostFmodCreateSoundExInfo) == 0xd8, "Expected 216-byte x86_64 FMOD_CREATESOUNDEXINFO");

struct ExInfoGuestCbs {
    uint32_t pcmread = 0;
    uint32_t pcmsetpos = 0;
    uint32_t nonblock = 0;
    uint32_t useropen = 0;
    uint32_t userclose = 0;
    uint32_t userread = 0;
    uint32_t userseek = 0;
};
ExInfoGuestCbs g_ex_cbs;

int FmodExOpen(const char* name, int unicode, unsigned int* filesize, void** handle, void** userdata) {
    if (!g_ex_cbs.useropen) return 1;
    auto& gmem = GuestMemory::Instance();
    uint32_t name_va = name ? gmem.Malloc(static_cast<uint32_t>(std::strlen(name) + 1)) : 0;
    if (name_va) std::strcpy(static_cast<char*>(gmem.GuestToHost(name_va)), name);
    uint32_t sz_va = gmem.Malloc(4);
    uint32_t h_va = gmem.Malloc(4);
    uint32_t ud_va = gmem.Malloc(4);
    gmem.Write<uint32_t>(sz_va, 0);
    gmem.Write<uint32_t>(h_va, 0);
    gmem.Write<uint32_t>(ud_va, userdata ? static_cast<uint32_t>(reinterpret_cast<uintptr_t>(*userdata)) : 0);
    int res = static_cast<int>(CpuRuntime::Instance().CallGuestFunc(
        g_ex_cbs.useropen, {name_va, static_cast<uint32_t>(unicode), sz_va, h_va, ud_va}));
    if (filesize) *filesize = gmem.Read<uint32_t>(sz_va);
    if (handle) *handle = reinterpret_cast<void*>(static_cast<uintptr_t>(gmem.Read<uint32_t>(h_va)));
    if (userdata) *userdata = reinterpret_cast<void*>(static_cast<uintptr_t>(gmem.Read<uint32_t>(ud_va)));
    if (name_va) gmem.Free(name_va);
    gmem.Free(sz_va);
    gmem.Free(h_va);
    gmem.Free(ud_va);
    return res;
}

int FmodExClose(void* handle, void* userdata) {
    if (!g_ex_cbs.userclose) return 1;
    return static_cast<int>(CpuRuntime::Instance().CallGuestFunc(
        g_ex_cbs.userclose,
        {static_cast<uint32_t>(reinterpret_cast<uintptr_t>(handle)),
         static_cast<uint32_t>(reinterpret_cast<uintptr_t>(userdata))}));
}

int FmodExRead(void* handle, void* buffer, unsigned int sizebytes, unsigned int* bytesread, void* userdata) {
    if (!g_ex_cbs.userread) return 1;
    auto& gmem = GuestMemory::Instance();
    uint32_t buf_va = gmem.Malloc(sizebytes);
    uint32_t br_va = gmem.Malloc(4);
    gmem.Write<uint32_t>(br_va, 0);
    int res = static_cast<int>(CpuRuntime::Instance().CallGuestFunc(
        g_ex_cbs.userread,
        {static_cast<uint32_t>(reinterpret_cast<uintptr_t>(handle)),
         buf_va, sizebytes, br_va,
         static_cast<uint32_t>(reinterpret_cast<uintptr_t>(userdata))}));
    uint32_t got = gmem.Read<uint32_t>(br_va);
    if (buffer && got > 0) std::memcpy(buffer, gmem.GuestToHost(buf_va), std::min(got, sizebytes));
    if (bytesread) *bytesread = got;
    gmem.Free(buf_va);
    gmem.Free(br_va);
    return res;
}

int FmodExSeek(void* handle, unsigned int pos, void* userdata) {
    if (!g_ex_cbs.userseek) return 1;
    return static_cast<int>(CpuRuntime::Instance().CallGuestFunc(
        g_ex_cbs.userseek,
        {static_cast<uint32_t>(reinterpret_cast<uintptr_t>(handle)),
         pos,
         static_cast<uint32_t>(reinterpret_cast<uintptr_t>(userdata))}));
}

int FmodExPcmRead(void* sound, void* data, unsigned int datalen) {
    if (!g_ex_cbs.pcmread) return 0;
    auto& gmem = GuestMemory::Instance();
    uint32_t buf_va = gmem.Malloc(datalen);
    uint32_t snd_tok = WrapFmodPtr(sound);
    int res = static_cast<int>(CpuRuntime::Instance().CallGuestFunc(
        g_ex_cbs.pcmread, {snd_tok, buf_va, datalen}));
    if (data && datalen > 0) std::memcpy(data, gmem.GuestToHost(buf_va), datalen);
    gmem.Free(buf_va);
    return res;
}

int FmodExPcmSetPos(void* sound, int subsound, unsigned int position, unsigned int postype) {
    if (!g_ex_cbs.pcmsetpos) return 0;
    uint32_t snd_tok = WrapFmodPtr(sound);
    return static_cast<int>(CpuRuntime::Instance().CallGuestFunc(
        g_ex_cbs.pcmsetpos, {snd_tok, static_cast<uint32_t>(subsound), position, postype}));
}

void DoCreateSound(ThunkContext& ctx, const char* sym) {
    auto& gmem = GuestMemory::Instance();
    using Fn = int(*)(void*, const char*, unsigned int, void*, void**);
    Fn fn = ResolveFmod<Fn>(g_fmodex, sym);
    void* self = UnwrapFmodPtr(ctx.ArgU32(0));
    uint32_t mode = ctx.ArgU32(2);
    const char* name_or_data = static_cast<const char*>(ctx.ArgHostPtr(1));
    uint32_t ex_va = ctx.ArgU32(3);
    HostFmodCreateSoundExInfo hx{};
    void* hx_ptr = nullptr;
    std::string enc_str, dls_str;
    if (ex_va) {
        hx.cbsize = sizeof(HostFmodCreateSoundExInfo);
        hx.length = gmem.Read<uint32_t>(ex_va + 4);
        hx.fileoffset = gmem.Read<uint32_t>(ex_va + 8);
        hx.numchannels = gmem.Read<int32_t>(ex_va + 12);
        hx.defaultfrequency = gmem.Read<int32_t>(ex_va + 16);
        hx.format = gmem.Read<int32_t>(ex_va + 20);
        hx.decodebuffersize = gmem.Read<uint32_t>(ex_va + 24);
        hx.initialsubsound = gmem.Read<int32_t>(ex_va + 28);
        hx.numsubsounds = gmem.Read<int32_t>(ex_va + 32);
        hx.inclusionlist = static_cast<int*>(gmem.GuestToHost(gmem.Read<uint32_t>(ex_va + 36)));
        hx.inclusionlistnum = gmem.Read<int32_t>(ex_va + 40);

        if (uint32_t cb = gmem.Read<uint32_t>(ex_va + 44)) {
            g_ex_cbs.pcmread = cb;
            hx.pcmreadcallback = reinterpret_cast<void*>(FmodExPcmRead);
        }
        if (uint32_t cb = gmem.Read<uint32_t>(ex_va + 48)) {
            g_ex_cbs.pcmsetpos = cb;
            hx.pcmsetposcallback = reinterpret_cast<void*>(FmodExPcmSetPos);
        }
        if (uint32_t dls_va = gmem.Read<uint32_t>(ex_va + 56)) { dls_str = gmem.ReadCString(dls_va); hx.dlsname = dls_str.c_str(); }
        if (uint32_t enc_va = gmem.Read<uint32_t>(ex_va + 60)) { enc_str = gmem.ReadCString(enc_va); hx.encryptionkey = enc_str.c_str(); }
        hx.maxpolyphony = gmem.Read<int32_t>(ex_va + 64);
        hx.userdata = reinterpret_cast<void*>(static_cast<uintptr_t>(gmem.Read<uint32_t>(ex_va + 68)));
        hx.suggestedsoundtype = gmem.Read<int32_t>(ex_va + 72);
        if (uint32_t cb = gmem.Read<uint32_t>(ex_va + 76)) {
            g_ex_cbs.useropen = cb;
            hx.useropen = reinterpret_cast<void*>(FmodExOpen);
        }
        if (uint32_t cb = gmem.Read<uint32_t>(ex_va + 80)) {
            g_ex_cbs.userclose = cb;
            hx.userclose = reinterpret_cast<void*>(FmodExClose);
        }
        if (uint32_t cb = gmem.Read<uint32_t>(ex_va + 84)) {
            g_ex_cbs.userread = cb;
            hx.userread = reinterpret_cast<void*>(FmodExRead);
        }
        if (uint32_t cb = gmem.Read<uint32_t>(ex_va + 88)) {
            g_ex_cbs.userseek = cb;
            hx.userseek = reinterpret_cast<void*>(FmodExSeek);
        }
        hx.speakermap = gmem.Read<int32_t>(ex_va + 100);
        hx.initialseekposition = gmem.Read<uint32_t>(ex_va + 108);
        hx.initialseekpostype = gmem.Read<int32_t>(ex_va + 112);
        hx.ignoresetfilesystem = gmem.Read<int32_t>(ex_va + 116);
        hx_ptr = &hx;
    }
    void* snd = nullptr;
    int r = (fn && self) ? fn(self, name_or_data, mode, hx_ptr, &snd) : 1;
    if (r == 0 && ctx.ArgU32(4)) gmem.Write<uint32_t>(ctx.ArgU32(4), WrapFmodPtr(snd));
    ctx.ReturnI32(r);
}

// ============================================================================
// FMOD NOSOUND -> SDL2 Audio Bridge
// ============================================================================

constexpr uint32_t kSDL_INIT_AUDIO = 0x00000010u;
constexpr uint16_t kAUDIO_F32SYS = 0x8120u;

struct HostFmodDspDescription {
    char name[32];
    unsigned int version;
    int channels;
    void* create;
    void* release;
    void* reset;
    int (*read)(void* dsp_state, float* inbuffer, float* outbuffer,
                unsigned int length, int inchannels, int outchannels);
    void* setposition;
    int numparameters;
    void* paramdesc;
    void* setparameter;
    void* getparameter;
    void* config;
    int configwidth;
    int configheight;
    void* userdata;
};

std::atomic<uint32_t> g_sdl_audio_dev{0};
std::atomic<uint64_t> g_sdl_audio_cbs{0};
std::atomic<bool> g_sdl_audio_logged_pcm{false};
std::atomic<int> g_sdl_audio_sr{48000};
void* g_sdl_audio_dsp = nullptr;

int FmodSdlAudioDspRead(void*, float* inbuf, float* outbuf,
                        unsigned int length, int /*inchannels*/, int outchannels) {
    if (inbuf && outbuf && length > 0 && outchannels > 0) {
        const size_t nfloats = static_cast<size_t>(length) * static_cast<size_t>(outchannels);
        const uint32_t byte_len = static_cast<uint32_t>(nfloats * sizeof(float));
        std::memcpy(outbuf, inbuf, byte_len);

        uint32_t dev = g_sdl_audio_dev.load(std::memory_order_acquire);
        if (dev != 0) {
            int sr = g_sdl_audio_sr.load(std::memory_order_relaxed);
            uint32_t max_queued = static_cast<uint32_t>(sr * outchannels * sizeof(float) / 4);
            if (SDL_GetQueuedAudioSize(dev) > max_queued) {
                SDL_ClearQueuedAudio(dev);
            }
            SDL_QueueAudio(dev, inbuf, byte_len);
            g_sdl_audio_cbs.fetch_add(1, std::memory_order_relaxed);

            if (!g_sdl_audio_logged_pcm.load(std::memory_order_relaxed)) {
                float peak = 0.0f;
                for (size_t i = 0; i < nfloats; i += 8) {
                    float v = std::fabs(inbuf[i]);
                    if (v > peak) peak = v;
                }
                if (peak > 1e-4f && !g_sdl_audio_logged_pcm.exchange(true, std::memory_order_relaxed)) {
                    std::fprintf(stderr, "[fmod] SDL2 audio bridge streaming live PCM (peak=%.4f, len=%u, ch=%d)\n",
                                 peak, length, outchannels);
                }
            }
        }
    }
    return 0;
}

bool StartFmodSdlAudioBridge(void* fmod_sys) {
    using GetSwFmtFn = int(*)(void*, int*, int*, int*, int*, int*, int*);
    using CreateDspFn = int(*)(void*, const HostFmodDspDescription*, void**);
    using AddDspFn = int(*)(void*, void*, void**);
    static auto get_sw_fmt = ResolveFmod<GetSwFmtFn>(g_fmodex, "FMOD_System_GetSoftwareFormat");
    static auto create_dsp = ResolveFmod<CreateDspFn>(g_fmodex, "FMOD_System_CreateDSP");
    static auto add_dsp = ResolveFmod<AddDspFn>(g_fmodex, "FMOD_System_AddDSP");

    if (!fmod_sys || !create_dsp || !add_dsp) return false;

    int sr = 48000, fmt = 0, outch = 0, inmax = 0, res = 0, bits = 0;
    if (get_sw_fmt && get_sw_fmt(fmod_sys, &sr, &fmt, &outch, &inmax, &res, &bits) == 0 && sr > 0) {
        g_sdl_audio_sr.store(sr, std::memory_order_relaxed);
    } else {
        sr = 48000;
        g_sdl_audio_sr.store(48000, std::memory_order_relaxed);
    }

    if (SDL_InitSubSystem(kSDL_INIT_AUDIO) != 0) {
        std::fprintf(stderr, "[fmod] SDL_InitSubSystem(AUDIO) failed: %s\n", SDL_GetError());
        return false;
    }

    SDL_AudioSpec want{};
    want.freq = sr;
    want.format = kAUDIO_F32SYS;
    want.channels = 2;
    want.samples = 1024;
    SDL_AudioSpec have{};
    uint32_t dev = SDL_OpenAudioDevice(nullptr, 0, &want, &have, 0);
    if (dev == 0) {
        std::fprintf(stderr, "[fmod] SDL_OpenAudioDevice failed: %s\n", SDL_GetError());
        return false;
    }

    HostFmodDspDescription desc{};
    std::snprintf(desc.name, sizeof(desc.name), "SDL2AudioBridge");
    desc.version = 0x00010000u;
    desc.channels = 0;
    desc.read = FmodSdlAudioDspRead;

    void* dsp = nullptr;
    void* conn = nullptr;
    int cr = create_dsp(fmod_sys, &desc, &dsp);
    int ar = (cr == 0 && dsp) ? add_dsp(fmod_sys, dsp, &conn) : cr;
    if (cr != 0 || ar != 0 || !dsp) {
        std::fprintf(stderr, "[fmod] Failed to attach SDL2 bridge DSP (create=%d, add=%d)\n", cr, ar);
        SDL_CloseAudioDevice(dev);
        return false;
    }

    g_sdl_audio_dsp = dsp;
    g_sdl_audio_dev.store(dev, std::memory_order_release);
    SDL_PauseAudioDevice(dev, 0);
    std::fprintf(stderr, "[fmod] Bridged FMOD NOSOUND -> SDL2 audio dev=%u (%dHz, 2ch, float32)\n", dev, sr);
    return true;
}

} // namespace

void RegisterFmodThunks(CpuRuntime& rt) {
    EnsureFmodLoaded();

    // Build 32-bit C++ vtable proxies for FMOD Event virtual interfaces (backing onto libfmodevent C API)
    g_vt_MusicPrompt = BuildFmodVtable("FMOD::MusicPrompt", {
        {"Release", [](ThunkContext& c) {
            using Fn = int(*)(void*);
            static auto fn = ResolveFmod<Fn>(g_fmodevent, "FMOD_MusicPrompt_Release");
            void* self = UnwrapFmodPtr(c.ArgU32(0));
            int r = (fn && self) ? fn(self) : 0;
            RemoveFmodToken(c.ArgU32(0));
            c.ReturnI32(r);
        }},
        {"Begin", [](ThunkContext& c) {
            using Fn = int(*)(void*);
            static auto fn = ResolveFmod<Fn>(g_fmodevent, "FMOD_MusicPrompt_Begin");
            void* self = UnwrapFmodPtr(c.ArgU32(0));
            c.ReturnI32((fn && self) ? fn(self) : 1);
        }},
        {"End", [](ThunkContext& c) {
            using Fn = int(*)(void*);
            static auto fn = ResolveFmod<Fn>(g_fmodevent, "FMOD_MusicPrompt_End");
            void* self = UnwrapFmodPtr(c.ArgU32(0));
            c.ReturnI32((fn && self) ? fn(self) : 1);
        }},
        {"IsActive", [](ThunkContext& c) {
            using Fn = int(*)(void*, int*);
            static auto fn = ResolveFmod<Fn>(g_fmodevent, "FMOD_MusicPrompt_IsActive");
            void* self = UnwrapFmodPtr(c.ArgU32(0));
            int act = 0;
            int r = (fn && self) ? fn(self, &act) : 1;
            if (r == 0 && c.ArgU32(1)) GuestMemory::Instance().Write<uint8_t>(c.ArgU32(1), act ? 1 : 0);
            c.ReturnI32(r);
        }},
        {"GetMemoryInfo", [](ThunkContext& c) { c.ReturnI32(0); }},
    });

    g_vt_MusicSystem = BuildFmodVtable("FMOD::MusicSystem", {
        {"Reset", [](ThunkContext& c) {
            using Fn = int(*)(void*);
            static auto fn = ResolveFmod<Fn>(g_fmodevent, "FMOD_MusicSystem_Reset");
            void* self = UnwrapFmodPtr(c.ArgU32(0));
            c.ReturnI32((fn && self) ? fn(self) : 0);
        }},
        {"SetVolume", [](ThunkContext& c) {
            using Fn = int(*)(void*, float);
            static auto fn = ResolveFmod<Fn>(g_fmodevent, "FMOD_MusicSystem_SetVolume");
            void* self = UnwrapFmodPtr(c.ArgU32(0));
            c.ReturnI32((fn && self) ? fn(self, c.ArgF32(1)) : 0);
        }},
        {"GetVolume", [](ThunkContext& c) {
            using Fn = int(*)(void*, float*);
            static auto fn = ResolveFmod<Fn>(g_fmodevent, "FMOD_MusicSystem_GetVolume");
            void* self = UnwrapFmodPtr(c.ArgU32(0));
            c.ReturnI32((fn && self) ? fn(self, static_cast<float*>(c.ArgHostPtr(1))) : 0);
        }},
        {"SetReverbProperties", [](ThunkContext& c) {
            using Fn = int(*)(void*, const void*);
            static auto fn = ResolveFmod<Fn>(g_fmodevent, "FMOD_MusicSystem_SetReverbProperties");
            void* self = UnwrapFmodPtr(c.ArgU32(0));
            c.ReturnI32((fn && self) ? fn(self, c.ArgHostPtr(1)) : 0);
        }},
        {"GetReverbProperties", [](ThunkContext& c) {
            using Fn = int(*)(void*, void*);
            static auto fn = ResolveFmod<Fn>(g_fmodevent, "FMOD_MusicSystem_GetReverbProperties");
            void* self = UnwrapFmodPtr(c.ArgU32(0));
            c.ReturnI32((fn && self) ? fn(self, c.ArgHostPtr(1)) : 0);
        }},
        {"SetPaused", [](ThunkContext& c) {
            using Fn = int(*)(void*, int);
            static auto fn = ResolveFmod<Fn>(g_fmodevent, "FMOD_MusicSystem_SetPaused");
            void* self = UnwrapFmodPtr(c.ArgU32(0));
            c.ReturnI32((fn && self) ? fn(self, (c.ArgU32(1) & 0xFF) != 0) : 0);
        }},
        {"GetPaused", [](ThunkContext& c) {
            using Fn = int(*)(void*, int*);
            static auto fn = ResolveFmod<Fn>(g_fmodevent, "FMOD_MusicSystem_GetPaused");
            void* self = UnwrapFmodPtr(c.ArgU32(0));
            int p = 0;
            int r = (fn && self) ? fn(self, &p) : 0;
            if (r == 0 && c.ArgU32(1)) GuestMemory::Instance().Write<uint8_t>(c.ArgU32(1), p ? 1 : 0);
            c.ReturnI32(r);
        }},
        {"SetMute", [](ThunkContext& c) {
            using Fn = int(*)(void*, int);
            static auto fn = ResolveFmod<Fn>(g_fmodevent, "FMOD_MusicSystem_SetMute");
            void* self = UnwrapFmodPtr(c.ArgU32(0));
            c.ReturnI32((fn && self) ? fn(self, (c.ArgU32(1) & 0xFF) != 0) : 0);
        }},
        {"GetMute", [](ThunkContext& c) {
            using Fn = int(*)(void*, int*);
            static auto fn = ResolveFmod<Fn>(g_fmodevent, "FMOD_MusicSystem_GetMute");
            void* self = UnwrapFmodPtr(c.ArgU32(0));
            int m = 0;
            int r = (fn && self) ? fn(self, &m) : 0;
            if (r == 0 && c.ArgU32(1)) GuestMemory::Instance().Write<uint8_t>(c.ArgU32(1), m ? 1 : 0);
            c.ReturnI32(r);
        }},
        {"GetInfo", [](ThunkContext& c) {
            using Fn = int(*)(void*, void*);
            static auto fn = ResolveFmod<Fn>(g_fmodevent, "FMOD_MusicSystem_GetInfo");
            void* self = UnwrapFmodPtr(c.ArgU32(0));
            uint32_t info_va = c.ArgU32(1);
            if (!fn || !self) {
                if (info_va) GuestMemory::Instance().Write<uint32_t>(info_va, 0);
                c.ReturnI32(0);
                return;
            }
            c.ReturnI32(info_va ? fn(self, c.ArgHostPtr(1)) : 37);
        }},
        {"PromptCue", [](ThunkContext& c) {
            using Fn = int(*)(void*, unsigned int);
            static auto fn = ResolveFmod<Fn>(g_fmodevent, "FMOD_MusicSystem_PromptCue");
            void* self = UnwrapFmodPtr(c.ArgU32(0));
            c.ReturnI32((fn && self) ? fn(self, c.ArgU32(1)) : 1);
        }},
        {"PrepareCue", [](ThunkContext& c) {
            using Fn = int(*)(void*, unsigned int, void**);
            static auto fn = ResolveFmod<Fn>(g_fmodevent, "FMOD_MusicSystem_PrepareCue");
            void* self = UnwrapFmodPtr(c.ArgU32(0));
            void* pr = nullptr;
            int r = (fn && self) ? fn(self, c.ArgU32(1), &pr) : 1;
            if (r == 0 && c.ArgU32(2)) GuestMemory::Instance().Write<uint32_t>(c.ArgU32(2), WrapFmodVirtualObj(pr, g_vt_MusicPrompt));
            c.ReturnI32(r);
        }},
        {"GetParameterValue", [](ThunkContext& c) {
            using Fn = int(*)(void*, unsigned int, float*);
            static auto fn = ResolveFmod<Fn>(g_fmodevent, "FMOD_MusicSystem_GetParameterValue");
            void* self = UnwrapFmodPtr(c.ArgU32(0));
            c.ReturnI32((fn && self) ? fn(self, c.ArgU32(1), static_cast<float*>(c.ArgHostPtr(2))) : 1);
        }},
        {"SetParameterValue", [](ThunkContext& c) {
            using Fn = int(*)(void*, unsigned int, float);
            static auto fn = ResolveFmod<Fn>(g_fmodevent, "FMOD_MusicSystem_SetParameterValue");
            void* self = UnwrapFmodPtr(c.ArgU32(0));
            c.ReturnI32((fn && self) ? fn(self, c.ArgU32(1), c.ArgF32(2)) : 1);
        }},
        {"GetCues", [](ThunkContext& c) {
            static auto fn = ResolveFmod<MusicIterBeginFn>(g_fmodevent, "FMOD_MusicSystem_GetCues");
            c.ReturnI32(InvokeMusicIterBegin(fn, UnwrapFmodPtr(c.ArgU32(0)), c.ArgU32(1), c.ArgU32(2)));
        }},
        {"GetNextCue", [](ThunkContext& c) {
            static auto fn = ResolveFmod<MusicIterNextFn>(g_fmodevent, "FMOD_MusicSystem_GetNextCue");
            c.ReturnI32(InvokeMusicIterNext(fn, UnwrapFmodPtr(c.ArgU32(0)), c.ArgU32(1)));
        }},
        {"GetParameters", [](ThunkContext& c) {
            static auto fn = ResolveFmod<MusicIterBeginFn>(g_fmodevent, "FMOD_MusicSystem_GetParameters");
            c.ReturnI32(InvokeMusicIterBegin(fn, UnwrapFmodPtr(c.ArgU32(0)), c.ArgU32(1), c.ArgU32(2)));
        }},
        {"GetNextParameter", [](ThunkContext& c) {
            static auto fn = ResolveFmod<MusicIterNextFn>(g_fmodevent, "FMOD_MusicSystem_GetNextParameter");
            c.ReturnI32(InvokeMusicIterNext(fn, UnwrapFmodPtr(c.ArgU32(0)), c.ArgU32(1)));
        }},
        {"LoadSoundData", [](ThunkContext& c) {
            using Fn = int(*)(void*, unsigned int, unsigned int);
            static auto fn = ResolveFmod<Fn>(g_fmodevent, "FMOD_MusicSystem_LoadSoundData");
            void* self = UnwrapFmodPtr(c.ArgU32(0));
            int r = (fn && self) ? fn(self, c.ArgU32(1), c.ArgU32(2)) : 0;
            std::fprintf(stderr, "[fmod] MusicSystem::LoadSoundData(%u, %u) -> %d\n", c.ArgU32(1), c.ArgU32(2), r);
            c.ReturnI32(r);
        }},
        {"FreeSoundData", [](ThunkContext& c) {
            using Fn = int(*)(void*, int);
            static auto fn = ResolveFmod<Fn>(g_fmodevent, "FMOD_MusicSystem_FreeSoundData");
            void* self = UnwrapFmodPtr(c.ArgU32(0));
            c.ReturnI32((fn && self) ? fn(self, (c.ArgU32(1) & 0xFF) != 0) : 0);
        }},
        {"SetCallback", [](ThunkContext& c) { c.ReturnI32(0); }},
        {"GetMemoryInfo", [](ThunkContext& c) { c.ReturnI32(0); }},
    });

    g_vt_EventCategory = BuildFmodVtable("FMOD::EventCategory", {
        {"GetInfo", [](ThunkContext& c) {
            using Fn = int(*)(void*, int*, char**);
            static auto fn = ResolveFmod<Fn>(g_fmodevent, "FMOD_EventCategory_GetInfo");
            void* self = UnwrapFmodPtr(c.ArgU32(0));
            char* name = nullptr;
            int r = (fn && self) ? fn(self, static_cast<int*>(c.ArgHostPtr(1)), c.ArgU32(2) ? &name : nullptr) : 1;
            if (r == 0 && c.ArgU32(2)) GuestMemory::Instance().Write<uint32_t>(c.ArgU32(2), GuestMemory::Instance().AllocString(name ? name : ""));
            c.ReturnI32(r);
        }},
        {"GetCategory", [](ThunkContext& c) {
            using Fn = int(*)(void*, const char*, void**);
            static auto fn = ResolveFmod<Fn>(g_fmodevent, "FMOD_EventCategory_GetCategory");
            void* self = UnwrapFmodPtr(c.ArgU32(0));
            void* cat = nullptr;
            int r = (fn && self) ? fn(self, c.ArgString(1).c_str(), &cat) : 1;
            if (r == 0 && c.ArgU32(2)) GuestMemory::Instance().Write<uint32_t>(c.ArgU32(2), WrapFmodVirtualObj(cat, g_vt_EventCategory));
            c.ReturnI32(r);
        }},
        {"GetCategoryByIndex", [](ThunkContext& c) {
            using Fn = int(*)(void*, int, void**);
            static auto fn = ResolveFmod<Fn>(g_fmodevent, "FMOD_EventCategory_GetCategoryByIndex");
            void* self = UnwrapFmodPtr(c.ArgU32(0));
            void* cat = nullptr;
            int r = (fn && self) ? fn(self, c.ArgI32(1), &cat) : 1;
            if (r == 0 && c.ArgU32(2)) GuestMemory::Instance().Write<uint32_t>(c.ArgU32(2), WrapFmodVirtualObj(cat, g_vt_EventCategory));
            c.ReturnI32(r);
        }},
        {"GetNumCategories", [](ThunkContext& c) {
            using Fn = int(*)(void*, int*);
            static auto fn = ResolveFmod<Fn>(g_fmodevent, "FMOD_EventCategory_GetNumCategories");
            void* self = UnwrapFmodPtr(c.ArgU32(0));
            c.ReturnI32((fn && self) ? fn(self, static_cast<int*>(c.ArgHostPtr(1))) : 0);
        }},
        {"GetEventByIndex", [](ThunkContext& c) {
            using Fn = int(*)(void*, int, unsigned int, void**);
            static auto fn = ResolveFmod<Fn>(g_fmodevent, "FMOD_EventCategory_GetEventByIndex");
            void* self = UnwrapFmodPtr(c.ArgU32(0));
            void* ev = nullptr;
            int r = (fn && self) ? fn(self, c.ArgI32(1), c.ArgU32(2), &ev) : 1;
            if (r == 0 && c.ArgU32(3)) GuestMemory::Instance().Write<uint32_t>(c.ArgU32(3), WrapFmodPtr(ev));
            c.ReturnI32(r);
        }},
        {"GetNumEvents", [](ThunkContext& c) {
            using Fn = int(*)(void*, int*);
            static auto fn = ResolveFmod<Fn>(g_fmodevent, "FMOD_EventCategory_GetNumEvents");
            void* self = UnwrapFmodPtr(c.ArgU32(0));
            c.ReturnI32((fn && self) ? fn(self, static_cast<int*>(c.ArgHostPtr(1))) : 0);
        }},
        {"GetParentCategory", [](ThunkContext& c) {
            using Fn = int(*)(void*, void**);
            static auto fn = ResolveFmod<Fn>(g_fmodevent, "FMOD_EventCategory_GetParentCategory");
            void* self = UnwrapFmodPtr(c.ArgU32(0));
            void* cat = nullptr;
            int r = (fn && self) ? fn(self, &cat) : 1;
            if (r == 0 && c.ArgU32(1)) GuestMemory::Instance().Write<uint32_t>(c.ArgU32(1), WrapFmodVirtualObj(cat, g_vt_EventCategory));
            c.ReturnI32(r);
        }},
        {"StopAllEvents", [](ThunkContext& c) {
            using Fn = int(*)(void*);
            static auto fn = ResolveFmod<Fn>(g_fmodevent, "FMOD_EventCategory_StopAllEvents");
            void* self = UnwrapFmodPtr(c.ArgU32(0));
            c.ReturnI32((fn && self) ? fn(self) : 0);
        }},
        {"SetVolume", [](ThunkContext& c) {
            using Fn = int(*)(void*, float);
            static auto fn = ResolveFmod<Fn>(g_fmodevent, "FMOD_EventCategory_SetVolume");
            void* self = UnwrapFmodPtr(c.ArgU32(0));
            c.ReturnI32((fn && self) ? fn(self, c.ArgF32(1)) : 0);
        }},
        {"GetVolume", [](ThunkContext& c) {
            using Fn = int(*)(void*, float*);
            static auto fn = ResolveFmod<Fn>(g_fmodevent, "FMOD_EventCategory_GetVolume");
            void* self = UnwrapFmodPtr(c.ArgU32(0));
            c.ReturnI32((fn && self) ? fn(self, static_cast<float*>(c.ArgHostPtr(1))) : 0);
        }},
        {"SetPitch", [](ThunkContext& c) {
            using Fn = int(*)(void*, float, int);
            static auto fn = ResolveFmod<Fn>(g_fmodevent, "FMOD_EventCategory_SetPitch");
            void* self = UnwrapFmodPtr(c.ArgU32(0));
            c.ReturnI32((fn && self) ? fn(self, c.ArgF32(1), c.ArgI32(2)) : 0);
        }},
        {"GetPitch", [](ThunkContext& c) {
            using Fn = int(*)(void*, float*, int);
            static auto fn = ResolveFmod<Fn>(g_fmodevent, "FMOD_EventCategory_GetPitch");
            void* self = UnwrapFmodPtr(c.ArgU32(0));
            c.ReturnI32((fn && self) ? fn(self, static_cast<float*>(c.ArgHostPtr(1)), c.ArgI32(2)) : 0);
        }},
        {"SetPaused", [](ThunkContext& c) {
            using Fn = int(*)(void*, int);
            static auto fn = ResolveFmod<Fn>(g_fmodevent, "FMOD_EventCategory_SetPaused");
            void* self = UnwrapFmodPtr(c.ArgU32(0));
            c.ReturnI32((fn && self) ? fn(self, (c.ArgU32(1) & 0xFF) != 0) : 0);
        }},
        {"GetPaused", [](ThunkContext& c) {
            using Fn = int(*)(void*, int*);
            static auto fn = ResolveFmod<Fn>(g_fmodevent, "FMOD_EventCategory_GetPaused");
            void* self = UnwrapFmodPtr(c.ArgU32(0));
            int p = 0;
            int r = (fn && self) ? fn(self, &p) : 0;
            if (r == 0 && c.ArgU32(1)) GuestMemory::Instance().Write<uint8_t>(c.ArgU32(1), p ? 1 : 0);
            c.ReturnI32(r);
        }},
        {"SetMute", [](ThunkContext& c) {
            using Fn = int(*)(void*, int);
            static auto fn = ResolveFmod<Fn>(g_fmodevent, "FMOD_EventCategory_SetMute");
            void* self = UnwrapFmodPtr(c.ArgU32(0));
            c.ReturnI32((fn && self) ? fn(self, (c.ArgU32(1) & 0xFF) != 0) : 0);
        }},
        {"GetMute", [](ThunkContext& c) {
            using Fn = int(*)(void*, int*);
            static auto fn = ResolveFmod<Fn>(g_fmodevent, "FMOD_EventCategory_GetMute");
            void* self = UnwrapFmodPtr(c.ArgU32(0));
            int m = 0;
            int r = (fn && self) ? fn(self, &m) : 0;
            if (r == 0 && c.ArgU32(1)) GuestMemory::Instance().Write<uint8_t>(c.ArgU32(1), m ? 1 : 0);
            c.ReturnI32(r);
        }},
        {"GetChannelGroup", [](ThunkContext& c) {
            using Fn = int(*)(void*, void**);
            static auto fn = ResolveFmod<Fn>(g_fmodevent, "FMOD_EventCategory_GetChannelGroup");
            void* self = UnwrapFmodPtr(c.ArgU32(0));
            void* cg = nullptr;
            int r = (fn && self) ? fn(self, &cg) : 1;
            if (r == 0 && c.ArgU32(1)) GuestMemory::Instance().Write<uint32_t>(c.ArgU32(1), WrapFmodPtr(cg));
            c.ReturnI32(r);
        }},
        {"SetUserData", [](ThunkContext& c) { c.ReturnI32(0); }},
        {"GetUserData", [](ThunkContext& c) {
            if (uint32_t out_va = c.ArgU32(1)) GuestMemory::Instance().Write<uint32_t>(out_va, 0);
            c.ReturnI32(0);
        }},
        {"GetMemoryInfo", [](ThunkContext& c) { c.ReturnI32(0); }},
    });

    g_vt_EventGroup = BuildFmodVtable("FMOD::EventGroup", {
        {"GetInfo", [](ThunkContext& c) {
            using Fn = int(*)(void*, int*, char**);
            static auto fn = ResolveFmod<Fn>(g_fmodevent, "FMOD_EventGroup_GetInfo");
            void* self = UnwrapFmodPtr(c.ArgU32(0));
            char* name = nullptr;
            int r = (fn && self) ? fn(self, static_cast<int*>(c.ArgHostPtr(1)), c.ArgU32(2) ? &name : nullptr) : 1;
            if (r == 0 && c.ArgU32(2)) GuestMemory::Instance().Write<uint32_t>(c.ArgU32(2), GuestMemory::Instance().AllocString(name ? name : ""));
            c.ReturnI32(r);
        }},
        {"LoadEventData", [](ThunkContext& c) {
            using Fn = int(*)(void*, int, unsigned int);
            static auto fn = ResolveFmod<Fn>(g_fmodevent, "FMOD_EventGroup_LoadEventData");
            void* self = UnwrapFmodPtr(c.ArgU32(0));
            c.ReturnI32((fn && self) ? fn(self, c.ArgI32(1), c.ArgU32(2)) : 0);
        }},
        {"FreeEventData", [](ThunkContext& c) {
            using Fn = int(*)(void*, void*, int);
            static auto fn = ResolveFmod<Fn>(g_fmodevent, "FMOD_EventGroup_FreeEventData");
            void* self = UnwrapFmodPtr(c.ArgU32(0));
            void* ev = UnwrapFmodPtr(c.ArgU32(1));
            c.ReturnI32((fn && self) ? fn(self, ev, (c.ArgU32(2) & 0xFF) != 0) : 0);
        }},
        {"GetGroup", [](ThunkContext& c) {
            using Fn = int(*)(void*, const char*, int, void**);
            static auto fn = ResolveFmod<Fn>(g_fmodevent, "FMOD_EventGroup_GetGroup");
            void* self = UnwrapFmodPtr(c.ArgU32(0));
            void* grp = nullptr;
            int r = (fn && self) ? fn(self, c.ArgString(1).c_str(), (c.ArgU32(2) & 0xFF) != 0, &grp) : 1;
            if (r == 0 && c.ArgU32(3)) GuestMemory::Instance().Write<uint32_t>(c.ArgU32(3), WrapFmodVirtualObj(grp, g_vt_EventGroup));
            c.ReturnI32(r);
        }},
        {"GetGroupByIndex", [](ThunkContext& c) {
            using Fn = int(*)(void*, int, int, void**);
            static auto fn = ResolveFmod<Fn>(g_fmodevent, "FMOD_EventGroup_GetGroupByIndex");
            void* self = UnwrapFmodPtr(c.ArgU32(0));
            void* grp = nullptr;
            int r = (fn && self) ? fn(self, c.ArgI32(1), (c.ArgU32(2) & 0xFF) != 0, &grp) : 1;
            if (r == 0 && c.ArgU32(3)) GuestMemory::Instance().Write<uint32_t>(c.ArgU32(3), WrapFmodVirtualObj(grp, g_vt_EventGroup));
            c.ReturnI32(r);
        }},
        {"GetParentGroup", [](ThunkContext& c) {
            using Fn = int(*)(void*, void**);
            static auto fn = ResolveFmod<Fn>(g_fmodevent, "FMOD_EventGroup_GetParentGroup");
            void* self = UnwrapFmodPtr(c.ArgU32(0));
            void* grp = nullptr;
            int r = (fn && self) ? fn(self, &grp) : 1;
            if (r == 0 && c.ArgU32(1)) GuestMemory::Instance().Write<uint32_t>(c.ArgU32(1), WrapFmodVirtualObj(grp, g_vt_EventGroup));
            c.ReturnI32(r);
        }},
        {"GetParentProject", [](ThunkContext& c) {
            using Fn = int(*)(void*, void**);
            static auto fn = ResolveFmod<Fn>(g_fmodevent, "FMOD_EventGroup_GetParentProject");
            void* self = UnwrapFmodPtr(c.ArgU32(0));
            void* proj = nullptr;
            int r = (fn && self) ? fn(self, &proj) : 1;
            if (r == 0 && c.ArgU32(1)) GuestMemory::Instance().Write<uint32_t>(c.ArgU32(1), WrapFmodVirtualObj(proj, g_vt_EventProject));
            c.ReturnI32(r);
        }},
        {"GetNumGroups", [](ThunkContext& c) {
            using Fn = int(*)(void*, int*);
            static auto fn = ResolveFmod<Fn>(g_fmodevent, "FMOD_EventGroup_GetNumGroups");
            void* self = UnwrapFmodPtr(c.ArgU32(0));
            c.ReturnI32((fn && self) ? fn(self, static_cast<int*>(c.ArgHostPtr(1))) : 0);
        }},
        {"GetEvent", [](ThunkContext& c) {
            using Fn = int(*)(void*, const char*, unsigned int, void**);
            static auto fn = ResolveFmod<Fn>(g_fmodevent, "FMOD_EventGroup_GetEvent");
            void* self = UnwrapFmodPtr(c.ArgU32(0));
            void* ev = nullptr;
            int r = (fn && self) ? fn(self, c.ArgString(1).c_str(), c.ArgU32(2), &ev) : 1;
            if (r == 0 && c.ArgU32(3)) GuestMemory::Instance().Write<uint32_t>(c.ArgU32(3), WrapFmodPtr(ev));
            c.ReturnI32(r);
        }},
        {"GetEventByIndex", [](ThunkContext& c) {
            using Fn = int(*)(void*, int, unsigned int, void**);
            static auto fn = ResolveFmod<Fn>(g_fmodevent, "FMOD_EventGroup_GetEventByIndex");
            void* self = UnwrapFmodPtr(c.ArgU32(0));
            void* ev = nullptr;
            int r = (fn && self) ? fn(self, c.ArgI32(1), c.ArgU32(2), &ev) : 1;
            if (r == 0 && c.ArgU32(3)) GuestMemory::Instance().Write<uint32_t>(c.ArgU32(3), WrapFmodPtr(ev));
            c.ReturnI32(r);
        }},
        {"GetNumEvents", [](ThunkContext& c) {
            using Fn = int(*)(void*, int*);
            static auto fn = ResolveFmod<Fn>(g_fmodevent, "FMOD_EventGroup_GetNumEvents");
            void* self = UnwrapFmodPtr(c.ArgU32(0));
            c.ReturnI32((fn && self) ? fn(self, static_cast<int*>(c.ArgHostPtr(1))) : 0);
        }},
        {"GetProperty", [](ThunkContext& c) { c.ReturnI32(0); }},
        {"GetPropertyByIndex", [](ThunkContext& c) { c.ReturnI32(0); }},
        {"GetNumProperties", [](ThunkContext& c) {
            using Fn = int(*)(void*, int*);
            static auto fn = ResolveFmod<Fn>(g_fmodevent, "FMOD_EventGroup_GetNumProperties");
            void* self = UnwrapFmodPtr(c.ArgU32(0));
            uint32_t out_va = c.ArgU32(1);
            if (fn && self && out_va) {
                c.ReturnI32(fn(self, static_cast<int*>(c.ArgHostPtr(1))));
                return;
            }
            if (out_va) GuestMemory::Instance().Write<int32_t>(out_va, 0);
            c.ReturnI32(0);
        }},
        {"GetState", [](ThunkContext& c) {
            using Fn = int(*)(void*, unsigned int*);
            static auto fn = ResolveFmod<Fn>(g_fmodevent, "FMOD_EventGroup_GetState");
            void* self = UnwrapFmodPtr(c.ArgU32(0));
            c.ReturnI32((fn && self) ? fn(self, static_cast<unsigned int*>(c.ArgHostPtr(1))) : 0);
        }},
        {"SetUserData", [](ThunkContext& c) { c.ReturnI32(0); }},
        {"GetUserData", [](ThunkContext& c) {
            if (uint32_t out_va = c.ArgU32(1)) GuestMemory::Instance().Write<uint32_t>(out_va, 0);
            c.ReturnI32(0);
        }},
        {"GetMemoryInfo", [](ThunkContext& c) { c.ReturnI32(0); }},
    });

    g_vt_EventProject = BuildFmodVtable("FMOD::EventProject", {
        {"Release", [](ThunkContext& c) {
            using Fn = int(*)(void*);
            static auto fn = ResolveFmod<Fn>(g_fmodevent, "FMOD_EventProject_Release");
            void* self = UnwrapFmodPtr(c.ArgU32(0));
            int r = (fn && self) ? fn(self) : 0;
            RemoveFmodToken(c.ArgU32(0));
            c.ReturnI32(r);
        }},
        {"GetInfo", [](ThunkContext& c) {
            using Fn = int(*)(void*, int*, char**);
            static auto fn = ResolveFmod<Fn>(g_fmodevent, "FMOD_EventProject_GetInfo");
            void* self = UnwrapFmodPtr(c.ArgU32(0));
            char* name = nullptr;
            int r = (fn && self) ? fn(self, static_cast<int*>(c.ArgHostPtr(1)), c.ArgU32(2) ? &name : nullptr) : 1;
            if (r == 0 && c.ArgU32(2)) GuestMemory::Instance().Write<uint32_t>(c.ArgU32(2), GuestMemory::Instance().AllocString(name ? name : ""));
            c.ReturnI32(r);
        }},
        {"GetGroup", [](ThunkContext& c) {
            using Fn = int(*)(void*, const char*, int, void**);
            static auto fn = ResolveFmod<Fn>(g_fmodevent, "FMOD_EventProject_GetGroup");
            void* self = UnwrapFmodPtr(c.ArgU32(0));
            void* grp = nullptr;
            int r = (fn && self) ? fn(self, c.ArgString(1).c_str(), (c.ArgU32(2) & 0xFF) != 0, &grp) : 1;
            if (r == 0 && c.ArgU32(3)) GuestMemory::Instance().Write<uint32_t>(c.ArgU32(3), WrapFmodVirtualObj(grp, g_vt_EventGroup));
            c.ReturnI32(r);
        }},
        {"GetGroupByIndex", [](ThunkContext& c) {
            using Fn = int(*)(void*, int, int, void**);
            static auto fn = ResolveFmod<Fn>(g_fmodevent, "FMOD_EventProject_GetGroupByIndex");
            void* self = UnwrapFmodPtr(c.ArgU32(0));
            void* grp = nullptr;
            int r = (fn && self) ? fn(self, c.ArgI32(1), (c.ArgU32(2) & 0xFF) != 0, &grp) : 1;
            if (r == 0 && c.ArgU32(3)) GuestMemory::Instance().Write<uint32_t>(c.ArgU32(3), WrapFmodVirtualObj(grp, g_vt_EventGroup));
            c.ReturnI32(r);
        }},
        {"GetNumGroups", [](ThunkContext& c) {
            using Fn = int(*)(void*, int*);
            static auto fn = ResolveFmod<Fn>(g_fmodevent, "FMOD_EventProject_GetNumGroups");
            void* self = UnwrapFmodPtr(c.ArgU32(0));
            c.ReturnI32((fn && self) ? fn(self, static_cast<int*>(c.ArgHostPtr(1))) : 0);
        }},
        {"GetEvent", [](ThunkContext& c) {
            using Fn = int(*)(void*, const char*, unsigned int, void**);
            static auto fn = ResolveFmod<Fn>(g_fmodevent, "FMOD_EventProject_GetEvent");
            void* self = UnwrapFmodPtr(c.ArgU32(0));
            void* ev = nullptr;
            int r = (fn && self) ? fn(self, c.ArgString(1).c_str(), c.ArgU32(2), &ev) : 1;
            if (r == 0 && c.ArgU32(3)) GuestMemory::Instance().Write<uint32_t>(c.ArgU32(3), WrapFmodPtr(ev));
            c.ReturnI32(r);
        }},
        {"GetEventByProjectID", [](ThunkContext& c) {
            using Fn = int(*)(void*, unsigned int, unsigned int, void**);
            static auto fn = ResolveFmod<Fn>(g_fmodevent, "FMOD_EventProject_GetEventByProjectID");
            void* self = UnwrapFmodPtr(c.ArgU32(0));
            void* ev = nullptr;
            int r = (fn && self) ? fn(self, c.ArgU32(1), c.ArgU32(2), &ev) : 1;
            if (r == 0 && c.ArgU32(3)) GuestMemory::Instance().Write<uint32_t>(c.ArgU32(3), WrapFmodPtr(ev));
            c.ReturnI32(r);
        }},
        {"GetNumEvents", [](ThunkContext& c) {
            using Fn = int(*)(void*, int*);
            static auto fn = ResolveFmod<Fn>(g_fmodevent, "FMOD_EventProject_GetNumEvents");
            void* self = UnwrapFmodPtr(c.ArgU32(0));
            c.ReturnI32((fn && self) ? fn(self, static_cast<int*>(c.ArgHostPtr(1))) : 0);
        }},
        {"LoadSampleData", [](ThunkContext& c) {
            using Fn = int(*)(void*, int*, int, char**, int, unsigned int);
            static auto fn = ResolveFmod<Fn>(g_fmodevent, "FMOD_EventProject_LoadSampleData");
            void* self = UnwrapFmodPtr(c.ArgU32(0));
            c.ReturnI32((fn && self) ? fn(self, static_cast<int*>(c.ArgHostPtr(1)), c.ArgI32(2), nullptr, c.ArgI32(4), c.ArgU32(5)) : 0);
        }},
        {"StopAllEvents", [](ThunkContext& c) {
            using Fn = int(*)(void*, int);
            static auto fn = ResolveFmod<Fn>(g_fmodevent, "FMOD_EventProject_StopAllEvents");
            void* self = UnwrapFmodPtr(c.ArgU32(0));
            c.ReturnI32((fn && self) ? fn(self, (c.ArgU32(1) & 0xFF) != 0) : 0);
        }},
        {"CancelAllLoads", [](ThunkContext& c) {
            using Fn = int(*)(void*);
            static auto fn = ResolveFmod<Fn>(g_fmodevent, "FMOD_EventProject_CancelAllLoads");
            void* self = UnwrapFmodPtr(c.ArgU32(0));
            c.ReturnI32((fn && self) ? fn(self) : 0);
        }},
        {"SetUserData", [](ThunkContext& c) { c.ReturnI32(0); }},
        {"GetUserData", [](ThunkContext& c) {
            if (uint32_t out_va = c.ArgU32(1)) GuestMemory::Instance().Write<uint32_t>(out_va, 0);
            c.ReturnI32(0);
        }},
        {"GetMemoryInfo", [](ThunkContext& c) { c.ReturnI32(0); }},
    });

    // C API
    rt.RegisterThunk("_FMOD_EventSystem_Create", [](ThunkContext& ctx) {
        using Fn = int(*)(void**);
        static auto fn = ResolveFmod<Fn>(g_fmodevent, "FMOD_EventSystem_Create");
        void* sys = nullptr;
        int r = fn ? fn(&sys) : 1;
        if (r == 0 && ctx.ArgU32(0)) GuestMemory::Instance().Write<uint32_t>(ctx.ArgU32(0), WrapFmodPtr(sys));
        ctx.ReturnI32(r);
    });
    rt.RegisterThunk("_FMOD_Memory_Initialize", [](ThunkContext& ctx) {
        using Fn = int(*)(void*, int, void*, void*, void*, unsigned int);
        static auto fn = ResolveFmod<Fn>(g_fmodex, "FMOD_Memory_Initialize");
        (void)fn;
        // Let host FMOD allocate via system allocator on 64-bit instead of cramped 32-bit pool!
        ctx.ReturnI32(0);
    });

    // FMOD::EventSystem
    rt.RegisterThunk("__ZN4FMOD11EventSystem4initEijPvj", [](ThunkContext& ctx) {
        using Fn = int(*)(void*, int, unsigned int, void*, unsigned int);
        using GetSysFn = int(*)(void*, void**);
        using SetSpkFn = int(*)(void*, int);
        using SetBufFn = int(*)(void*, unsigned int, int);
        using SetOutFn = int(*)(void*, int);
        static auto fn = ResolveFmod<Fn>(g_fmodevent, "_ZN4FMOD11EventSystem4initEijPvj");
        static auto get_sys = ResolveFmod<GetSysFn>(g_fmodevent, "FMOD_EventSystem_GetSystemObject");
        static auto set_spk = ResolveFmod<SetSpkFn>(g_fmodex, "FMOD_System_SetSpeakerMode");
        static auto set_buf = ResolveFmod<SetBufFn>(g_fmodex, "FMOD_System_SetDSPBufferSize");
        static auto set_out = ResolveFmod<SetOutFn>(g_fmodex, "FMOD_System_SetOutput");
        void* self = UnwrapFmodPtr(ctx.ArgU32(0));
        int maxch = ctx.ArgI32(1);
        uint32_t flags = ctx.ArgU32(2);
        uint32_t evflags = ctx.ArgU32(4);
        int r = (fn && self) ? fn(self, maxch, flags, nullptr, evflags) : 1;
        const char* backend = "CoreAudio";
        if (r != 0 && fn && self && get_sys) {
            void* sys = nullptr;
            if (get_sys(self, &sys) == 0 && sys) {
                if (set_spk) set_spk(sys, 2 /* FMOD_SPEAKERMODE_STEREO */);
                if (set_buf) set_buf(sys, 1024, 4);
                r = fn(self, maxch, flags, nullptr, evflags);
                if (r != 0 && set_out) {
                    set_out(sys, 2 /* FMOD_OUTPUTTYPE_NOSOUND */);
                    if (set_spk) set_spk(sys, 2 /* FMOD_SPEAKERMODE_STEREO */);
                    r = fn(self, maxch, flags, nullptr, evflags);
                    if (r == 0) {
                        backend = StartFmodSdlAudioBridge(sys) ? "NOSOUND+SDL2" : "NOSOUND";
                    }
                }
            }
        }
        std::fprintf(stderr, "[fmod] EventSystem::init(maxch=%d, flags=0x%x, out=%s) -> %d\n", maxch, flags, backend, r);
        ctx.ReturnI32(r);
    });
    rt.RegisterThunk("__ZN4FMOD11EventSystem7releaseEv", [](ThunkContext& ctx) {
        using Fn = int(*)(void*);
        static auto fn = ResolveFmod<Fn>(g_fmodevent, "_ZN4FMOD11EventSystem7releaseEv");
        void* self = UnwrapFmodPtr(ctx.ArgU32(0));
        uint32_t dev = g_sdl_audio_dev.exchange(0, std::memory_order_acq_rel);
        int r = (fn && self) ? fn(self) : 0;
        g_sdl_audio_dsp = nullptr;
        if (dev != 0) SDL_CloseAudioDevice(dev);
        RemoveFmodToken(ctx.ArgU32(0));
        ctx.ReturnI32(r);
    });
    rt.RegisterThunk("__ZN4FMOD11EventSystem6updateEv", [](ThunkContext& ctx) {
        using Fn = int(*)(void*);
        static auto fn = ResolveFmod<Fn>(g_fmodevent, "_ZN4FMOD11EventSystem6updateEv");
        void* self = UnwrapFmodPtr(ctx.ArgU32(0));
        ctx.ReturnI32((fn && self) ? fn(self) : 0);
    });
    rt.RegisterThunk("__ZN4FMOD11EventSystem12setMediaPathEPKc", [](ThunkContext& ctx) {
        using Fn = int(*)(void*, const char*);
        static auto fn = ResolveFmod<Fn>(g_fmodevent, "_ZN4FMOD11EventSystem12setMediaPathEPKc");
        void* self = UnwrapFmodPtr(ctx.ArgU32(0));
        std::string path = ctx.ArgString(1);
        int r = (fn && self) ? fn(self, path.c_str()) : 1;
        std::fprintf(stderr, "[fmod] EventSystem::setMediaPath('%s') -> %d\n", path.c_str(), r);
        ctx.ReturnI32(r);
    });
    rt.RegisterThunk("__ZN4FMOD11EventSystem4loadEPKcP19FMOD_EVENT_LOADINFOPPNS_12EventProjectE", [](ThunkContext& ctx) {
        using Fn = int(*)(void*, const char*, void*, void**);
        using SetMediaFn = int(*)(void*, const char*);
        static auto fn = ResolveFmod<Fn>(g_fmodevent, "_ZN4FMOD11EventSystem4loadEPKcP19FMOD_EVENT_LOADINFOPPNS_12EventProjectE");
        static auto set_media = ResolveFmod<SetMediaFn>(g_fmodevent, "_ZN4FMOD11EventSystem12setMediaPathEPKc");
        void* self = UnwrapFmodPtr(ctx.ArgU32(0));
        std::string fev = ctx.ArgString(1);
        void* proj = nullptr;
        int r = (fn && self) ? fn(self, fev.c_str(), nullptr, ctx.ArgU32(3) ? &proj : nullptr) : 1;
        if (r != 0 && fn && self) {
            const char* gdir = std::getenv("SHANK1_GAME_DIR");
            const char* home = std::getenv("HOME");
            std::string base = (gdir && gdir[0] != '\0')
                ? std::string(gdir)
                : (std::string(home ? home : "") +
                   "/Library/Application Support/Steam/steamapps/common/Shank");
            std::string fallback_dir = base + "/Shank.app/data-pc/bootstrap/sound/";
            if (set_media) set_media(self, fallback_dir.c_str());
            r = fn(self, fev.c_str(), nullptr, ctx.ArgU32(3) ? &proj : nullptr);
        }
        if (r == 0 && ctx.ArgU32(3)) {
            GuestMemory::Instance().Write<uint32_t>(ctx.ArgU32(3), WrapFmodVirtualObj(proj, g_vt_EventProject));
        }
        std::fprintf(stderr, "[fmod] EventSystem::load('%s') -> %d (proj=%p)\n", fev.c_str(), r, proj);
        ctx.ReturnI32(r);
    });
    rt.RegisterThunk("__ZN4FMOD11EventSystem8getEventEPKcjPPNS_5EventE", [](ThunkContext& ctx) {
        using Fn = int(*)(void*, const char*, unsigned int, void**);
        static auto fn = ResolveFmod<Fn>(g_fmodevent, "_ZN4FMOD11EventSystem8getEventEPKcjPPNS_5EventE");
        void* self = UnwrapFmodPtr(ctx.ArgU32(0));
        void* ev = nullptr;
        int r = (fn && self) ? fn(self, ctx.ArgString(1).c_str(), ctx.ArgU32(2), &ev) : 1;
        if (r == 0 && ctx.ArgU32(3)) GuestMemory::Instance().Write<uint32_t>(ctx.ArgU32(3), WrapFmodPtr(ev));
        ctx.ReturnI32(r);
    });
    rt.RegisterThunk("__ZN4FMOD11EventSystem11getCategoryEPKcPPNS_13EventCategoryE", [](ThunkContext& ctx) {
        using Fn = int(*)(void*, const char*, void**);
        static auto fn = ResolveFmod<Fn>(g_fmodevent, "_ZN4FMOD11EventSystem11getCategoryEPKcPPNS_13EventCategoryE");
        void* self = UnwrapFmodPtr(ctx.ArgU32(0));
        void* cat = nullptr;
        int r = (fn && self) ? fn(self, ctx.ArgString(1).c_str(), &cat) : 1;
        if (r == 0 && ctx.ArgU32(2)) {
            GuestMemory::Instance().Write<uint32_t>(ctx.ArgU32(2), WrapFmodVirtualObj(cat, g_vt_EventCategory));
        }
        ctx.ReturnI32(r);
    });
    rt.RegisterThunk("__ZN4FMOD11EventSystem14getMusicSystemEPPNS_11MusicSystemE", [](ThunkContext& ctx) {
        using Fn = int(*)(void*, void**);
        static auto fn = ResolveFmod<Fn>(g_fmodevent, "_ZN4FMOD11EventSystem14getMusicSystemEPPNS_11MusicSystemE");
        void* self = UnwrapFmodPtr(ctx.ArgU32(0));
        void* ms = nullptr;
        int r = (fn && self) ? fn(self, &ms) : 1;
        if (r == 0 && ctx.ArgU32(1)) {
            GuestMemory::Instance().Write<uint32_t>(ctx.ArgU32(1), WrapFmodVirtualObj(ms, g_vt_MusicSystem));
        }
        std::fprintf(stderr, "[fmod] EventSystem::getMusicSystem() -> %d (ms=%p)\n", r, ms);
        ctx.ReturnI32(r);
    });
    rt.RegisterThunk("__ZN4FMOD11EventSystem15getSystemObjectEPPNS_6SystemE", [](ThunkContext& ctx) {
        using Fn = int(*)(void*, void**);
        static auto fn = ResolveFmod<Fn>(g_fmodevent, "_ZN4FMOD11EventSystem15getSystemObjectEPPNS_6SystemE");
        void* self = UnwrapFmodPtr(ctx.ArgU32(0));
        void* sys = nullptr;
        int r = (fn && self) ? fn(self, &sys) : 1;
        if (r == 0 && ctx.ArgU32(1)) GuestMemory::Instance().Write<uint32_t>(ctx.ArgU32(1), WrapFmodPtr(sys));
        ctx.ReturnI32(r);
    });
    rt.RegisterThunk("__ZN4FMOD11EventSystem15getReverbPresetEPKcP22FMOD_REVERB_PROPERTIESPi", [](ThunkContext& ctx) {
        using Fn = int(*)(void*, const char*, void*, int*);
        static auto fn = ResolveFmod<Fn>(g_fmodevent, "_ZN4FMOD11EventSystem15getReverbPresetEPKcP22FMOD_REVERB_PROPERTIESPi");
        void* self = UnwrapFmodPtr(ctx.ArgU32(0));
        ctx.ReturnI32((fn && self) ? fn(self, ctx.ArgString(1).c_str(), ctx.ArgHostPtr(2), static_cast<int*>(ctx.ArgHostPtr(3))) : 1);
    });
    rt.RegisterThunk("__ZN4FMOD11EventSystem19setReverbPropertiesEPK22FMOD_REVERB_PROPERTIES", [](ThunkContext& ctx) {
        using Fn = int(*)(void*, const void*);
        static auto fn = ResolveFmod<Fn>(g_fmodevent, "_ZN4FMOD11EventSystem19setReverbPropertiesEPK22FMOD_REVERB_PROPERTIES");
        void* self = UnwrapFmodPtr(ctx.ArgU32(0));
        ctx.ReturnI32((fn && self) ? fn(self, ctx.ArgHostPtr(1)) : 1);
    });

    // FMOD::Event & FMOD::EventParameter
    rt.RegisterThunk("__ZN4FMOD5Event5startEv", [](ThunkContext& ctx) {
        using Fn = int(*)(void*);
        static auto fn = ResolveFmod<Fn>(g_fmodevent, "_ZN4FMOD5Event5startEv");
        void* self = UnwrapFmodPtr(ctx.ArgU32(0));
        ctx.ReturnI32((fn && self) ? fn(self) : 1);
    });
    rt.RegisterThunk("__ZN4FMOD5Event4stopEb", [](ThunkContext& ctx) {
        using Fn = int(*)(void*, bool);
        static auto fn = ResolveFmod<Fn>(g_fmodevent, "_ZN4FMOD5Event4stopEb");
        void* self = UnwrapFmodPtr(ctx.ArgU32(0));
        ctx.ReturnI32((fn && self) ? fn(self, (ctx.ArgU32(1) & 0xFF) != 0) : 0);
    });
    rt.RegisterThunk("__ZN4FMOD5Event7releaseEbb", [](ThunkContext& ctx) {
        using Fn = int(*)(void*, bool, bool);
        static auto fn = ResolveFmod<Fn>(g_fmodevent, "_ZN4FMOD5Event7releaseEbb");
        void* self = UnwrapFmodPtr(ctx.ArgU32(0));
        int r = (fn && self) ? fn(self, (ctx.ArgU32(1) & 0xFF) != 0, (ctx.ArgU32(2) & 0xFF) != 0) : 0;
        RemoveFmodToken(ctx.ArgU32(0));
        ctx.ReturnI32(r);
    });
    rt.RegisterThunk("__ZN4FMOD5Event9setPausedEb", [](ThunkContext& ctx) {
        using Fn = int(*)(void*, bool);
        static auto fn = ResolveFmod<Fn>(g_fmodevent, "_ZN4FMOD5Event9setPausedEb");
        void* self = UnwrapFmodPtr(ctx.ArgU32(0));
        ctx.ReturnI32((fn && self) ? fn(self, (ctx.ArgU32(1) & 0xFF) != 0) : 0);
    });
    rt.RegisterThunk("__ZN4FMOD5Event12getParameterEPKcPPNS_14EventParameterE", [](ThunkContext& ctx) {
        using Fn = int(*)(void*, const char*, void**);
        static auto fn = ResolveFmod<Fn>(g_fmodevent, "_ZN4FMOD5Event12getParameterEPKcPPNS_14EventParameterE");
        void* self = UnwrapFmodPtr(ctx.ArgU32(0));
        void* param = nullptr;
        int r = (fn && self) ? fn(self, ctx.ArgString(1).c_str(), &param) : 1;
        if (r == 0 && ctx.ArgU32(2)) GuestMemory::Instance().Write<uint32_t>(ctx.ArgU32(2), WrapFmodPtr(param));
        ctx.ReturnI32(r);
    });
    rt.RegisterThunk("__ZN4FMOD14EventParameter8setValueEf", [](ThunkContext& ctx) {
        using Fn = int(*)(void*, float);
        static auto fn = ResolveFmod<Fn>(g_fmodevent, "_ZN4FMOD14EventParameter8setValueEf");
        void* self = UnwrapFmodPtr(ctx.ArgU32(0));
        ctx.ReturnI32((fn && self) ? fn(self, ctx.ArgF32(1)) : 0);
    });

    // FMOD::System
    rt.RegisterThunk("__ZN4FMOD6System6updateEv", [](ThunkContext& ctx) {
        using Fn = int(*)(void*);
        static auto fn = ResolveFmod<Fn>(g_fmodex, "_ZN4FMOD6System6updateEv");
        void* self = UnwrapFmodPtr(ctx.ArgU32(0));
        ctx.ReturnI32((fn && self) ? fn(self) : 0);
    });
    rt.RegisterThunk("__ZN4FMOD6System19setStreamBufferSizeEjj", [](ThunkContext& ctx) {
        using Fn = int(*)(void*, unsigned int, unsigned int);
        static auto fn = ResolveFmod<Fn>(g_fmodex, "_ZN4FMOD6System19setStreamBufferSizeEjj");
        void* self = UnwrapFmodPtr(ctx.ArgU32(0));
        ctx.ReturnI32((fn && self) ? fn(self, ctx.ArgU32(1), ctx.ArgU32(2)) : 0);
    });
    rt.RegisterThunk("__ZN4FMOD6System13setFileSystemEPF11FMOD_RESULTPKciPjPPvS6_EPFS1_S5_S5_EPFS1_S5_S5_jS4_S5_EPFS1_S5_jS5_EPFS1_P18FMOD_ASYNCREADINFOS5_ESA_i", [](ThunkContext& ctx) {
        using Fn = int(*)(void*, void*, void*, void*, void*, void*, void*, int);
        static auto fn = ResolveFmod<Fn>(g_fmodex, "_ZN4FMOD6System13setFileSystemEPF11FMOD_RESULTPKciPjPPvS6_EPFS1_S5_S5_EPFS1_S5_S5_jS4_S5_EPFS1_S5_jS5_EPFS1_P18FMOD_ASYNCREADINFOS5_ESA_i");
        void* self = UnwrapFmodPtr(ctx.ArgU32(0));
        g_file_cbs.useropen = ctx.ArgU32(1);
        g_file_cbs.userclose = ctx.ArgU32(2);
        g_file_cbs.userread = ctx.ArgU32(3);
        g_file_cbs.userseek = ctx.ArgU32(4);
        int r = (fn && self) ? fn(
            self,
            g_file_cbs.useropen ? reinterpret_cast<void*>(FmodHostOpen) : nullptr,
            g_file_cbs.userclose ? reinterpret_cast<void*>(FmodHostClose) : nullptr,
            g_file_cbs.userread ? reinterpret_cast<void*>(FmodHostRead) : nullptr,
            g_file_cbs.userseek ? reinterpret_cast<void*>(FmodHostSeek) : nullptr,
            nullptr, nullptr, ctx.ArgI32(7)) : 0;
        std::fprintf(stderr, "[fmod] System::setFileSystem(open=0x%08x, read=0x%08x) -> %d\n",
                     g_file_cbs.useropen, g_file_cbs.userread, r);
        ctx.ReturnI32(r);
    });
    rt.RegisterThunk("__ZN4FMOD6System11createSoundEPKcjP22FMOD_CREATESOUNDEXINFOPPNS_5SoundE", [](ThunkContext& ctx) {
        DoCreateSound(ctx, "_ZN4FMOD6System11createSoundEPKcjP22FMOD_CREATESOUNDEXINFOPPNS_5SoundE");
    });
    rt.RegisterThunk("__ZN4FMOD6System12createStreamEPKcjP22FMOD_CREATESOUNDEXINFOPPNS_5SoundE", [](ThunkContext& ctx) {
        DoCreateSound(ctx, "_ZN4FMOD6System12createStreamEPKcjP22FMOD_CREATESOUNDEXINFOPPNS_5SoundE");
    });
    rt.RegisterThunk("__ZN4FMOD6System9playSoundE17FMOD_CHANNELINDEXPNS_5SoundEbPPNS_7ChannelE", [](ThunkContext& ctx) {
        auto& gmem = GuestMemory::Instance();
        using Fn = int(*)(void*, int, void*, bool, void**);
        static auto fn = ResolveFmod<Fn>(g_fmodex, "_ZN4FMOD6System9playSoundE17FMOD_CHANNELINDEXPNS_5SoundEbPPNS_7ChannelE");
        void* self = UnwrapFmodPtr(ctx.ArgU32(0));
        void* snd = UnwrapFmodPtr(ctx.ArgU32(2));
        void* ch = ctx.ArgU32(4) ? UnwrapFmodPtr(gmem.Read<uint32_t>(ctx.ArgU32(4))) : nullptr;
        int r = (fn && self) ? fn(self, ctx.ArgI32(1), snd, (ctx.ArgU32(3) & 0xFF) != 0, ctx.ArgU32(4) ? &ch : nullptr) : 1;
        if (r == 0 && ctx.ArgU32(4)) gmem.Write<uint32_t>(ctx.ArgU32(4), WrapFmodPtr(ch));
        ctx.ReturnI32(r);
    });
    rt.RegisterThunk("__ZN4FMOD6System11getDSPClockEPjS1_", [](ThunkContext& ctx) {
        using Fn = int(*)(void*, unsigned int*, unsigned int*);
        static auto fn = ResolveFmod<Fn>(g_fmodex, "_ZN4FMOD6System11getDSPClockEPjS1_");
        void* self = UnwrapFmodPtr(ctx.ArgU32(0));
        ctx.ReturnI32((fn && self) ? fn(self, static_cast<unsigned int*>(ctx.ArgHostPtr(1)), static_cast<unsigned int*>(ctx.ArgHostPtr(2))) : 1);
    });
    rt.RegisterThunk("__ZN4FMOD6System17getSoftwareFormatEPiP17FMOD_SOUND_FORMATS1_S1_P18FMOD_DSP_RESAMPLERS1_", [](ThunkContext& ctx) {
        using Fn = int(*)(void*, int*, int*, int*, int*, int*, int*);
        static auto fn = ResolveFmod<Fn>(g_fmodex, "_ZN4FMOD6System17getSoftwareFormatEPiP17FMOD_SOUND_FORMATS1_S1_P18FMOD_DSP_RESAMPLERS1_");
        void* self = UnwrapFmodPtr(ctx.ArgU32(0));
        ctx.ReturnI32((fn && self) ? fn(self,
            static_cast<int*>(ctx.ArgHostPtr(1)), static_cast<int*>(ctx.ArgHostPtr(2)),
            static_cast<int*>(ctx.ArgHostPtr(3)), static_cast<int*>(ctx.ArgHostPtr(4)),
            static_cast<int*>(ctx.ArgHostPtr(5)), static_cast<int*>(ctx.ArgHostPtr(6))) : 1);
    });
    rt.RegisterThunk("__ZN4FMOD6System19getReverbPropertiesEP22FMOD_REVERB_PROPERTIES", [](ThunkContext& ctx) {
        using Fn = int(*)(void*, void*);
        static auto fn = ResolveFmod<Fn>(g_fmodex, "_ZN4FMOD6System19getReverbPropertiesEP22FMOD_REVERB_PROPERTIES");
        void* self = UnwrapFmodPtr(ctx.ArgU32(0));
        ctx.ReturnI32((fn && self) ? fn(self, ctx.ArgHostPtr(1)) : 1);
    });
    rt.RegisterThunk("__ZN4FMOD6System26getReverbAmbientPropertiesEP22FMOD_REVERB_PROPERTIES", [](ThunkContext& ctx) {
        using Fn = int(*)(void*, void*);
        static auto fn = ResolveFmod<Fn>(g_fmodex, "_ZN4FMOD6System26getReverbAmbientPropertiesEP22FMOD_REVERB_PROPERTIES");
        void* self = UnwrapFmodPtr(ctx.ArgU32(0));
        ctx.ReturnI32((fn && self) ? fn(self, ctx.ArgHostPtr(1)) : 1);
    });
    rt.RegisterThunk("__ZN4FMOD6System21getMasterChannelGroupEPPNS_12ChannelGroupE", [](ThunkContext& ctx) {
        using Fn = int(*)(void*, void**);
        static auto fn = ResolveFmod<Fn>(g_fmodex, "_ZN4FMOD6System21getMasterChannelGroupEPPNS_12ChannelGroupE");
        void* self = UnwrapFmodPtr(ctx.ArgU32(0));
        void* cg = nullptr;
        int r = (fn && self) ? fn(self, &cg) : 1;
        if (r == 0 && ctx.ArgU32(1)) GuestMemory::Instance().Write<uint32_t>(ctx.ArgU32(1), WrapFmodPtr(cg));
        ctx.ReturnI32(r);
    });

    // FMOD::ChannelGroup
    rt.RegisterThunk("__ZN4FMOD12ChannelGroup7setMuteEb", [](ThunkContext& ctx) {
        using Fn = int(*)(void*, bool);
        static auto fn = ResolveFmod<Fn>(g_fmodex, "_ZN4FMOD12ChannelGroup7setMuteEb");
        void* self = UnwrapFmodPtr(ctx.ArgU32(0));
        ctx.ReturnI32((fn && self) ? fn(self, (ctx.ArgU32(1) & 0xFF) != 0) : 0);
    });
    rt.RegisterThunk("__ZN4FMOD12ChannelGroup9getVolumeEPf", [](ThunkContext& ctx) {
        using Fn = int(*)(void*, float*);
        static auto fn = ResolveFmod<Fn>(g_fmodex, "_ZN4FMOD12ChannelGroup9getVolumeEPf");
        void* self = UnwrapFmodPtr(ctx.ArgU32(0));
        ctx.ReturnI32((fn && self) ? fn(self, static_cast<float*>(ctx.ArgHostPtr(1))) : 0);
    });
    rt.RegisterThunk("__ZN4FMOD12ChannelGroup9setVolumeEf", [](ThunkContext& ctx) {
        using Fn = int(*)(void*, float);
        static auto fn = ResolveFmod<Fn>(g_fmodex, "_ZN4FMOD12ChannelGroup9setVolumeEf");
        void* self = UnwrapFmodPtr(ctx.ArgU32(0));
        ctx.ReturnI32((fn && self) ? fn(self, ctx.ArgF32(1)) : 0);
    });

    // FMOD::Sound
    rt.RegisterThunk("__ZN4FMOD5Sound7releaseEv", [](ThunkContext& ctx) {
        using Fn = int(*)(void*);
        static auto fn = ResolveFmod<Fn>(g_fmodex, "_ZN4FMOD5Sound7releaseEv");
        void* self = UnwrapFmodPtr(ctx.ArgU32(0));
        int r = (fn && self) ? fn(self) : 0;
        RemoveFmodToken(ctx.ArgU32(0));
        ctx.ReturnI32(r);
    });
    rt.RegisterThunk("__ZN4FMOD5Sound11getDefaultsEPfS1_S1_Pi", [](ThunkContext& ctx) {
        using Fn = int(*)(void*, float*, float*, float*, int*);
        static auto fn = ResolveFmod<Fn>(g_fmodex, "_ZN4FMOD5Sound11getDefaultsEPfS1_S1_Pi");
        void* self = UnwrapFmodPtr(ctx.ArgU32(0));
        ctx.ReturnI32((fn && self) ? fn(self,
            static_cast<float*>(ctx.ArgHostPtr(1)), static_cast<float*>(ctx.ArgHostPtr(2)),
            static_cast<float*>(ctx.ArgHostPtr(3)), static_cast<int*>(ctx.ArgHostPtr(4))) : 1);
    });
    rt.RegisterThunk("__ZN4FMOD5Sound11getUserDataEPPv", [](ThunkContext& ctx) {
        using Fn = int(*)(void*, void**);
        static auto fn = ResolveFmod<Fn>(g_fmodex, "_ZN4FMOD5Sound11getUserDataEPPv");
        void* self = UnwrapFmodPtr(ctx.ArgU32(0));
        void* ud = nullptr;
        int r = (fn && self) ? fn(self, &ud) : 1;
        if (r == 0 && ctx.ArgU32(1)) {
            GuestMemory::Instance().Write<uint32_t>(ctx.ArgU32(1), static_cast<uint32_t>(reinterpret_cast<uintptr_t>(ud)));
        }
        ctx.ReturnI32(r);
    });
    rt.RegisterThunk("__ZN4FMOD5Sound12addSyncPointEjjPKcPP14FMOD_SYNCPOINT", [](ThunkContext& ctx) {
        using Fn = int(*)(void*, unsigned int, unsigned int, const char*, void**);
        static auto fn = ResolveFmod<Fn>(g_fmodex, "_ZN4FMOD5Sound12addSyncPointEjjPKcPP14FMOD_SYNCPOINT");
        void* self = UnwrapFmodPtr(ctx.ArgU32(0));
        void* sp = nullptr;
        int r = (fn && self) ? fn(self, ctx.ArgU32(1), ctx.ArgU32(2), ctx.ArgString(3).c_str(), &sp) : 1;
        if (r == 0 && ctx.ArgU32(4)) GuestMemory::Instance().Write<uint32_t>(ctx.ArgU32(4), WrapFmodPtr(sp));
        ctx.ReturnI32(r);
    });
    rt.RegisterThunk("__ZN4FMOD5Sound12getSyncPointEiPP14FMOD_SYNCPOINT", [](ThunkContext& ctx) {
        using Fn = int(*)(void*, int, void**);
        static auto fn = ResolveFmod<Fn>(g_fmodex, "_ZN4FMOD5Sound12getSyncPointEiPP14FMOD_SYNCPOINT");
        void* self = UnwrapFmodPtr(ctx.ArgU32(0));
        void* sp = nullptr;
        int r = (fn && self) ? fn(self, ctx.ArgI32(1), &sp) : 1;
        if (r == 0 && ctx.ArgU32(2)) GuestMemory::Instance().Write<uint32_t>(ctx.ArgU32(2), WrapFmodPtr(sp));
        ctx.ReturnI32(r);
    });
    rt.RegisterThunk("__ZN4FMOD5Sound15deleteSyncPointEP14FMOD_SYNCPOINT", [](ThunkContext& ctx) {
        using Fn = int(*)(void*, void*);
        static auto fn = ResolveFmod<Fn>(g_fmodex, "_ZN4FMOD5Sound15deleteSyncPointEP14FMOD_SYNCPOINT");
        void* self = UnwrapFmodPtr(ctx.ArgU32(0));
        void* sp = UnwrapFmodPtr(ctx.ArgU32(1));
        int r = (fn && self) ? fn(self, sp) : 0;
        RemoveFmodToken(ctx.ArgU32(1));
        ctx.ReturnI32(r);
    });
    rt.RegisterThunk("__ZN4FMOD5Sound4lockEjjPPvS2_PjS3_", [](ThunkContext& ctx) {
        auto& gmem = GuestMemory::Instance();
        using Fn = int(*)(void*, unsigned int, unsigned int, void**, void**, unsigned int*, unsigned int*);
        static auto fn = ResolveFmod<Fn>(g_fmodex, "_ZN4FMOD5Sound4lockEjjPPvS2_PjS3_");
        void* self = UnwrapFmodPtr(ctx.ArgU32(0));
        void *p1 = nullptr, *p2 = nullptr;
        unsigned int l1 = 0, l2 = 0;
        int r = (fn && self) ? fn(self, ctx.ArgU32(1), ctx.ArgU32(2), &p1, &p2, &l1, &l2) : 1;
        if (r == 0) {
            uint32_t g1 = l1 ? gmem.Malloc(l1) : 0;
            uint32_t g2 = l2 ? gmem.Malloc(l2) : 0;
            if (ctx.ArgU32(3)) gmem.Write<uint32_t>(ctx.ArgU32(3), g1);
            if (ctx.ArgU32(4)) gmem.Write<uint32_t>(ctx.ArgU32(4), g2);
            if (ctx.ArgU32(5)) gmem.Write<uint32_t>(ctx.ArgU32(5), l1);
            if (ctx.ArgU32(6)) gmem.Write<uint32_t>(ctx.ArgU32(6), l2);
        }
        ctx.ReturnI32(r);
    });
    rt.RegisterThunk("__ZN4FMOD5Sound6unlockEPvS1_jj", [](ThunkContext& ctx) {
        auto& gmem = GuestMemory::Instance();
        gmem.Free(ctx.ArgU32(1));
        gmem.Free(ctx.ArgU32(2));
        ctx.ReturnI32(0);
    });
    rt.RegisterThunk("__ZN4FMOD5Sound8readDataEPvjPj", [](ThunkContext& ctx) {
        using Fn = int(*)(void*, void*, unsigned int, unsigned int*);
        static auto fn = ResolveFmod<Fn>(g_fmodex, "_ZN4FMOD5Sound8readDataEPvjPj");
        void* self = UnwrapFmodPtr(ctx.ArgU32(0));
        ctx.ReturnI32((fn && self) ? fn(self, ctx.ArgHostPtr(1), ctx.ArgU32(2), static_cast<unsigned int*>(ctx.ArgHostPtr(3))) : 1);
    });
    rt.RegisterThunk("__ZN4FMOD5Sound8seekDataEj", [](ThunkContext& ctx) {
        using Fn = int(*)(void*, unsigned int);
        static auto fn = ResolveFmod<Fn>(g_fmodex, "_ZN4FMOD5Sound8seekDataEj");
        void* self = UnwrapFmodPtr(ctx.ArgU32(0));
        ctx.ReturnI32((fn && self) ? fn(self, ctx.ArgU32(1)) : 1);
    });
    rt.RegisterThunk("__ZN4FMOD5Sound9getFormatEP15FMOD_SOUND_TYPEP17FMOD_SOUND_FORMATPiS5_", [](ThunkContext& ctx) {
        using Fn = int(*)(void*, int*, int*, int*, int*);
        static auto fn = ResolveFmod<Fn>(g_fmodex, "_ZN4FMOD5Sound9getFormatEP15FMOD_SOUND_TYPEP17FMOD_SOUND_FORMATPiS5_");
        void* self = UnwrapFmodPtr(ctx.ArgU32(0));
        ctx.ReturnI32((fn && self) ? fn(self,
            static_cast<int*>(ctx.ArgHostPtr(1)), static_cast<int*>(ctx.ArgHostPtr(2)),
            static_cast<int*>(ctx.ArgHostPtr(3)), static_cast<int*>(ctx.ArgHostPtr(4))) : 1);
    });
    rt.RegisterThunk("__ZN4FMOD5Sound9getLengthEPjj", [](ThunkContext& ctx) {
        using Fn = int(*)(void*, unsigned int*, unsigned int);
        static auto fn = ResolveFmod<Fn>(g_fmodex, "_ZN4FMOD5Sound9getLengthEPjj");
        void* self = UnwrapFmodPtr(ctx.ArgU32(0));
        ctx.ReturnI32((fn && self) ? fn(self, static_cast<unsigned int*>(ctx.ArgHostPtr(1)), ctx.ArgU32(2)) : 1);
    });

    // FMOD::Channel
    rt.RegisterThunk("__ZN4FMOD7Channel4stopEv", [](ThunkContext& ctx) {
        using Fn = int(*)(void*);
        static auto fn = ResolveFmod<Fn>(g_fmodex, "_ZN4FMOD7Channel4stopEv");
        void* self = UnwrapFmodPtr(ctx.ArgU32(0));
        ctx.ReturnI32((fn && self) ? fn(self) : 0);
    });
    rt.RegisterThunk("__ZN4FMOD7Channel9setPausedEb", [](ThunkContext& ctx) {
        using Fn = int(*)(void*, bool);
        static auto fn = ResolveFmod<Fn>(g_fmodex, "_ZN4FMOD7Channel9setPausedEb");
        void* self = UnwrapFmodPtr(ctx.ArgU32(0));
        ctx.ReturnI32((fn && self) ? fn(self, (ctx.ArgU32(1) & 0xFF) != 0) : 0);
    });
    rt.RegisterThunk("__ZN4FMOD7Channel9getPausedEPb", [](ThunkContext& ctx) {
        using Fn = int(*)(void*, bool*);
        static auto fn = ResolveFmod<Fn>(g_fmodex, "_ZN4FMOD7Channel9getPausedEPb");
        void* self = UnwrapFmodPtr(ctx.ArgU32(0));
        ctx.ReturnI32((fn && self) ? fn(self, static_cast<bool*>(ctx.ArgHostPtr(1))) : 0);
    });
    rt.RegisterThunk("__ZN4FMOD7Channel9isPlayingEPb", [](ThunkContext& ctx) {
        using Fn = int(*)(void*, bool*);
        static auto fn = ResolveFmod<Fn>(g_fmodex, "_ZN4FMOD7Channel9isPlayingEPb");
        void* self = UnwrapFmodPtr(ctx.ArgU32(0));
        ctx.ReturnI32((fn && self) ? fn(self, static_cast<bool*>(ctx.ArgHostPtr(1))) : 0);
    });
    rt.RegisterThunk("__ZN4FMOD7Channel9setVolumeEf", [](ThunkContext& ctx) {
        using Fn = int(*)(void*, float);
        static auto fn = ResolveFmod<Fn>(g_fmodex, "_ZN4FMOD7Channel9setVolumeEf");
        void* self = UnwrapFmodPtr(ctx.ArgU32(0));
        ctx.ReturnI32((fn && self) ? fn(self, ctx.ArgF32(1)) : 0);
    });
    rt.RegisterThunk("__ZN4FMOD7Channel9getVolumeEPf", [](ThunkContext& ctx) {
        using Fn = int(*)(void*, float*);
        static auto fn = ResolveFmod<Fn>(g_fmodex, "_ZN4FMOD7Channel9getVolumeEPf");
        void* self = UnwrapFmodPtr(ctx.ArgU32(0));
        ctx.ReturnI32((fn && self) ? fn(self, static_cast<float*>(ctx.ArgHostPtr(1))) : 0);
    });
    rt.RegisterThunk("__ZN4FMOD7Channel6setPanEf", [](ThunkContext& ctx) {
        using Fn = int(*)(void*, float);
        static auto fn = ResolveFmod<Fn>(g_fmodex, "_ZN4FMOD7Channel6setPanEf");
        void* self = UnwrapFmodPtr(ctx.ArgU32(0));
        ctx.ReturnI32((fn && self) ? fn(self, ctx.ArgF32(1)) : 0);
    });
    rt.RegisterThunk("__ZN4FMOD7Channel6getPanEPf", [](ThunkContext& ctx) {
        using Fn = int(*)(void*, float*);
        static auto fn = ResolveFmod<Fn>(g_fmodex, "_ZN4FMOD7Channel6getPanEPf");
        void* self = UnwrapFmodPtr(ctx.ArgU32(0));
        ctx.ReturnI32((fn && self) ? fn(self, static_cast<float*>(ctx.ArgHostPtr(1))) : 0);
    });
    rt.RegisterThunk("__ZN4FMOD7Channel7setModeEj", [](ThunkContext& ctx) {
        using Fn = int(*)(void*, unsigned int);
        static auto fn = ResolveFmod<Fn>(g_fmodex, "_ZN4FMOD7Channel7setModeEj");
        void* self = UnwrapFmodPtr(ctx.ArgU32(0));
        ctx.ReturnI32((fn && self) ? fn(self, ctx.ArgU32(1)) : 0);
    });
    rt.RegisterThunk("__ZN4FMOD7Channel11setPriorityEi", [](ThunkContext& ctx) {
        using Fn = int(*)(void*, int);
        static auto fn = ResolveFmod<Fn>(g_fmodex, "_ZN4FMOD7Channel11setPriorityEi");
        void* self = UnwrapFmodPtr(ctx.ArgU32(0));
        ctx.ReturnI32((fn && self) ? fn(self, ctx.ArgI32(1)) : 0);
    });
    rt.RegisterThunk("__ZN4FMOD7Channel11setPositionEjj", [](ThunkContext& ctx) {
        using Fn = int(*)(void*, unsigned int, unsigned int);
        static auto fn = ResolveFmod<Fn>(g_fmodex, "_ZN4FMOD7Channel11setPositionEjj");
        void* self = UnwrapFmodPtr(ctx.ArgU32(0));
        ctx.ReturnI32((fn && self) ? fn(self, ctx.ArgU32(1), ctx.ArgU32(2)) : 0);
    });
    rt.RegisterThunk("__ZN4FMOD7Channel11getPositionEPjj", [](ThunkContext& ctx) {
        using Fn = int(*)(void*, unsigned int*, unsigned int);
        static auto fn = ResolveFmod<Fn>(g_fmodex, "_ZN4FMOD7Channel11getPositionEPjj");
        void* self = UnwrapFmodPtr(ctx.ArgU32(0));
        ctx.ReturnI32((fn && self) ? fn(self, static_cast<unsigned int*>(ctx.ArgHostPtr(1)), ctx.ArgU32(2)) : 0);
    });
    rt.RegisterThunk("__ZN4FMOD7Channel8setDelayE14FMOD_DELAYTYPEjj", [](ThunkContext& ctx) {
        using Fn = int(*)(void*, int, unsigned int, unsigned int);
        static auto fn = ResolveFmod<Fn>(g_fmodex, "_ZN4FMOD7Channel8setDelayE14FMOD_DELAYTYPEjj");
        void* self = UnwrapFmodPtr(ctx.ArgU32(0));
        ctx.ReturnI32((fn && self) ? fn(self, ctx.ArgI32(1), ctx.ArgU32(2), ctx.ArgU32(3)) : 0);
    });
    rt.RegisterThunk("__ZN4FMOD7Channel13setLoopPointsEjjjj", [](ThunkContext& ctx) {
        using Fn = int(*)(void*, unsigned int, unsigned int, unsigned int, unsigned int);
        static auto fn = ResolveFmod<Fn>(g_fmodex, "_ZN4FMOD7Channel13setLoopPointsEjjjj");
        void* self = UnwrapFmodPtr(ctx.ArgU32(0));
        ctx.ReturnI32((fn && self) ? fn(self, ctx.ArgU32(1), ctx.ArgU32(2), ctx.ArgU32(3), ctx.ArgU32(4)) : 0);
    });
    rt.RegisterThunk("__ZN4FMOD7Channel15getCurrentSoundEPPNS_5SoundE", [](ThunkContext& ctx) {
        using Fn = int(*)(void*, void**);
        static auto fn = ResolveFmod<Fn>(g_fmodex, "_ZN4FMOD7Channel15getCurrentSoundEPPNS_5SoundE");
        void* self = UnwrapFmodPtr(ctx.ArgU32(0));
        void* snd = nullptr;
        int r = (fn && self) ? fn(self, &snd) : 1;
        if (r == 0 && ctx.ArgU32(1)) GuestMemory::Instance().Write<uint32_t>(ctx.ArgU32(1), WrapFmodPtr(snd));
        ctx.ReturnI32(r);
    });
    rt.RegisterThunk("__ZN4FMOD7Channel11setUserDataEPv", [](ThunkContext& ctx) {
        using Fn = int(*)(void*, void*);
        static auto fn = ResolveFmod<Fn>(g_fmodex, "_ZN4FMOD7Channel11setUserDataEPv");
        void* self = UnwrapFmodPtr(ctx.ArgU32(0));
        ctx.ReturnI32((fn && self) ? fn(self, reinterpret_cast<void*>(static_cast<uintptr_t>(ctx.ArgU32(1)))) : 0);
    });
    rt.RegisterThunk("__ZN4FMOD7Channel11getUserDataEPPv", [](ThunkContext& ctx) {
        using Fn = int(*)(void*, void**);
        static auto fn = ResolveFmod<Fn>(g_fmodex, "_ZN4FMOD7Channel11getUserDataEPPv");
        void* self = UnwrapFmodPtr(ctx.ArgU32(0));
        void* ud = nullptr;
        int r = (fn && self) ? fn(self, &ud) : 1;
        if (r == 0 && ctx.ArgU32(1)) {
            GuestMemory::Instance().Write<uint32_t>(ctx.ArgU32(1), static_cast<uint32_t>(reinterpret_cast<uintptr_t>(ud)));
        }
        ctx.ReturnI32(r);
    });
    rt.RegisterThunk("__ZN4FMOD7Channel11setCallbackEPF11FMOD_RESULTP12FMOD_CHANNEL25FMOD_CHANNEL_CALLBACKTYPEPvS5_E", [](ThunkContext& ctx) {
        using Fn = int(*)(void*, void*);
        static auto fn = ResolveFmod<Fn>(g_fmodex, "_ZN4FMOD7Channel11setCallbackEPF11FMOD_RESULTP12FMOD_CHANNEL25FMOD_CHANNEL_CALLBACKTYPEPvS5_E");
        void* self = UnwrapFmodPtr(ctx.ArgU32(0));
        uint32_t cb_va = ctx.ArgU32(1);
        {
            std::lock_guard<std::mutex> lk(g_chan_cb_mutex);
            if (cb_va) g_chan_callbacks[self] = cb_va;
            else g_chan_callbacks.erase(self);
        }
        ctx.ReturnI32((fn && self) ? fn(self, cb_va ? reinterpret_cast<void*>(FmodHostChannelCallback) : nullptr) : 0);
    });
}

} // namespace shank1
