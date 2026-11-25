# Shank 1 & Shank 2 — Native Metal Ports for Modern macOS / Apple Silicon

Run **Shank** (originally 32-bit `i386` + OpenGL, dropped in macOS Catalina) and **Shank 2** (64-bit OpenGL) natively on **Metal** under modern macOS / Apple Silicon — **60 FPS**, full sound/music, Steamworks achievements/saves, and plug-and-play Xbox/PlayStation controller support — using your own Steam installation with **zero game files redistributed** and **zero DRM bypasses**.

---

## Quick Start (3 Steps)

### 1. Requirements
- **Apple Silicon Mac** (or Intel Mac) running modern macOS
- **Rosetta 2** (Apple Silicon):
  ```sh
  softwareupdate --install-rosetta --agree-to-license
  ```
- **Xcode Command Line Tools**:
  ```sh
  xcode-select --install
  ```
- Legitimate Steam copies of **Shank** and/or **Shank 2** installed via Steam (Steam client running for Steamworks init & achievements).
  - *Note on Shank 1 SDL2:* If you own both games, `install.sh` automatically borrows `x86_64` `libSDL2-2.0.0.dylib` from Shank 2. If you only own Shank 1, install the official universal macOS `SDL2.framework` from [libsdl.org](https://github.com/libsdl-org/SDL/releases) into `/Library/Frameworks/SDL2.framework` (or pass `SDL2_DYLIB=/path/to/x86_64/libSDL2-2.0.0.dylib`).

### 2. Clone & Install
```sh
git clone https://github.com/surik-simyan/shank-metal-macos.git
cd shank-metal-macos
./install.sh
```
`install.sh` automatically scans Steam's `libraryfolders.vdf`, pulls and relinks only the local FMOD / SDL2 / Steamworks runtime dylibs from your Steam directory into ignored `build/` folders, compiles both Metal layers, and runs runtime/shader unit tests.

Want clickable Finder icons too? Run:
```sh
./install.sh --apps
```
This creates `Shank.app` and `Shank 2.app` locally with the icons from your Steam install.

### 3. Add Steam Launch Options
In Steam, right-click the game → **Properties → General → Launch Options**, and paste the line printed by `./install.sh`:

- **Shank:**
  ```sh
  "/path/to/shank-metal-macos/shank1/run_shank1_metal.sh" # %command%
  ```
- **Shank 2:**
  ```sh
  "/path/to/shank-metal-macos/shank2/run_shank2_metal.sh" # %command%
  ```

Hit **Play** in Steam.

---

## Controller Support
- **Shank 2** uses `SDL_GameController` natively.
- **Shank 1** originally used SDL 1.2 `SDL_Joystick` and only recognized an old TattieBogle Xbox 360 driver (`6 axes, 15 buttons, 0 hats`) and PS3 by exact name.
- `shank1/src/thunk_sdl_metal.mm` bridges SDL 1.2 `SDL_Joystick*` thunks onto SDL2's `SDL_GameController` API, exposing Xbox Series/One, DualSense/DS4, Switch Pro, and generic controllers as Shank 1's native Xbox 360 1:1 layout.

---

## Technical Findings & Architecture (Porting Guide for Other Games)

If you are trying to revive other **32-bit `i386` + OpenGL 2.1** macOS games on Apple Silicon, here is everything that made this work cleanly at full speed:

### 1. Running 32-bit `i386` Guest Code via Rosetta 2 `LP32` Compatibility Mode
QEMU/Unicorn software emulation works for bringup, but bottlenecks heavily on C++/Lua hot loops and GL draw calls. macOS on Apple Silicon still supports real **32-bit x86 compatibility mode segments inside a 64-bit Rosetta 2 `x86_64` host process**:
- **1:1 32-bit address space reservation:** `shank1/src/address_space_reserve.S` + `-segaddr __LEGACY 0x1000 -segprot __LEGACY rwx,rwx` reserves `0x00001000..0x80000000` so guest `uint32_t` pointers map 1:1 with host pointers (`VA2Ptr(va) == (uint8_t*)(uintptr_t)va`) with zero translation overhead.
- **LDT 32-bit code selector + far jumps (`ljmp`):** `CpuRuntime` allocates a 32-bit LDT code descriptor via `i386_set_ldt` and enters/exits guest execution through `shank1/src/mode32_switch.S` (`_run_compat32`) and `shank1/src/import_gateway.S` (`_lp32_import_gateway`), including x87 `ST(0)` float/double return marshaling and GCC `i386` struct-return (`sret` `ret $4`) stack adjustment.
- **Lockless multi-threaded guest execution + Rosetta dual-mode recovery guards:** A single global execution lock caused ~55% main-thread contention against worker/input threads (`_pthread_mutex_firstfit_lock_wait`). Disabling the global lock allows all guest threads (`WorkerThread`, `cInputThreadPC`) to run concurrently at full 60 FPS, backed by self-checking 32/64 dual-mode recovery pads emitted at gateway boundaries (`0x7F00F000` diagnostic counters).
- *Credit:* Inspired by the Rosetta 2 `i386_set_ldt` 32-bit execution technique demonstrated in [`Yash-Singh1/32-bit-ports`](https://github.com/Yash-Singh1/32-bit-ports).

### 2. Custom OpenGL 2.1 → Metal Backend (`glsl_to_msl` + `metal_gl`)
Both Shank 1 and Shank 2 target OpenGL 2.1 / GLSL 1.20 (`ARB_framebuffer_object`, `ARB_vertex_buffer_object`, `EXT_framebuffer_blit`, Scaleform masks/stencils, fullscreen post-process passes):
- **`glsl_to_msl`:** Translates the games' GLSL 1.20 vertex/fragment shaders into Metal Shading Language (`MTLRenderPipelineState`), preserving Scaleform color matrices, texture/sampler slots, and uniform buffers without any `OpenGL.framework` dependency.
- **Encoder state caching & VBO slicing:** Caching viewport, scissor, cull, winding, depth-stencil, PSO, and fragment texture/sampler bindings per `MTLRenderCommandEncoder` plus partial-range dynamic ring-buffer uploads keeps ~200+ draw calls/frame well under 16.6 ms.
- **Depth/stencil attachment masking (`MTL_DEBUG_LAYER=1` clean):** When a guest shader pass leaves `GL_DEPTH_TEST` / `glDepthMask(GL_TRUE)` enabled while drawing to an FBO with no depth attachment, Metal Validation asserts unless depth test/write is masked to `hasDepth`.

### 3. Bridging 32-bit FMOD Ex (`libfmodex` / `libfmodevent`) → `x86_64` + SDL2 Audio
Shank 1 bundles universal (`i386` + `x86_64`) `libfmodex.dylib` and `libfmodevent.dylib`, whose old CoreAudio output unit fails/stalls on modern macOS:
- **`FMOD_OUTPUTTYPE_NOSOUND` + Custom Mix DSP + SDL2 Audio:** `shank1/src/thunk_fmod.cpp` drives the in-process `x86_64` FMOD EventSystem in `NOSOUND` mode via a real-time DSP read callback mixed directly into an `SDL_OpenAudioDevice` 48 kHz float32 stream.
- **32-bit ↔ 64-bit C++ vtable proxies & structs:** `FMOD::EventProject`, `EventGroup`, `EventCategory`, `MusicSystem`, and `MusicPrompt` are exposed to the guest as synthetic 32-bit C++ vtables (`BuildFmodVtable`), including proper 32-bit ↔ 64-bit marshaling for `FMOD_MUSIC_ITERATOR` / `FMOD_MUSIC_ENTITY` cues and parameters.

### 4. Bridging Legacy `libsteam_api.dylib`
Old macOS games shipped an `i386`-only `libsteam_api.dylib` exporting `SteamAPI_Init()`. Steam's current desktop bundle ships a universal `x86_64`/`arm64` `libsteam_api.dylib` that exports `SteamAPI_InitSafe()`. A 5-line C shim (`steam_bridge.c`) re-exporting Valve's library restores live Steam client auth, Cloud saves, and achievements with zero DRM tampering.

---

## Legal
This project contains only clean-room compatibility shims, loaders, and OpenGL-to-Metal translation code. It does not include or modify any copyrighted game assets or binaries. Always purchase and install the games through Steam.
