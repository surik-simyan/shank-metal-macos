CXX := clang++
CC := clang
OBJCXX := clang++
ARCH_FLAGS := -arch x86_64
STD_FLAGS := -std=c++17 -O2 -Wall -Wextra -Wno-unused-parameter -Wno-deprecated-declarations -Wno-delete-non-abstract-non-virtual-dtor
LP32_LDFLAGS := -Wl,-no_huge,-no_pie,-pagezero_size,0x1000,-segaddr,__TEXT,0x100000000,-segaddr,__LEGACY,0x1000,-segprot,__LEGACY,rwx,rwx

INCLUDES := -Isrc

STEAM_DIR ?= $(HOME)/Library/Application Support/Steam
SHANK1_DIR ?= $(STEAM_DIR)/steamapps/common/Shank
SHANK2_DIR ?= $(STEAM_DIR)/steamapps/common/Shank 2
STEAM_HELPER_LIB ?= $(STEAM_DIR)/Steam.AppBundle/Steam/Contents/MacOS/Frameworks/Steam Helper.app/Contents/MacOS/libsteam_api.dylib
SDL2_DYLIB ?= $(SHANK2_DIR)/shank2.app/Contents/MacOS/osx/libSDL2-2.0.0.dylib

LDFLAGS_BASE := $(ARCH_FLAGS) $(LP32_LDFLAGS) -Wl,-rpath,@executable_path -Lbuild
LIBS_BASE := -lpthread -lm
LIBS_HOST := $(LIBS_BASE) -lfmodex -lfmodevent -lSDL2-2.0.0 -lsteam_api \
	-framework CoreFoundation -framework CoreServices -framework ApplicationServices \
	-framework AppKit -framework Foundation -framework Metal -framework QuartzCore

SRCS_ASM := \
	src/address_space_reserve.S \
	src/mode32_switch.S \
	src/import_gateway.S

SRCS_CORE := \
	src/guest_mem.cpp \
	src/macho_loader.cpp \
	src/cpu_runtime.cpp

SRCS_THUNKS := \
	src/thunk_libc.cpp \
	src/thunk_libstdcxx.cpp \
	src/thunk_macos.cpp \
	src/thunk_fmod.cpp \
	src/thunk_steam.cpp

.PHONY: all clean test_runtime

all: build/libsteam_api.dylib build/libfmodex.dylib build/libfmodevent.dylib build/libSDL2-2.0.0.dylib build/test_runtime build/shank1_metal

build:
	mkdir -p build

build/libsteam_api_valve.dylib: | build
	@test -f "$(STEAM_HELPER_LIB)" || { echo "ERROR: Missing Steam libsteam_api.dylib at $(STEAM_HELPER_LIB)"; exit 1; }
	cp "$(STEAM_HELPER_LIB)" $@
	chmod u+w $@
	install_name_tool -id @loader_path/libsteam_api_valve.dylib $@
	codesign -f -s - $@

build/libsteam_api.dylib: src/steam_bridge.c build/libsteam_api_valve.dylib | build
	$(CC) -arch arm64 -arch x86_64 -O2 -dynamiclib \
		-install_name @loader_path/libsteam_api.dylib \
		-Wl,-reexport_library,build/libsteam_api_valve.dylib \
		src/steam_bridge.c -o $@
	codesign -f -s - $@

build/libfmodex.dylib: | build
	@test -f "$(SHANK1_DIR)/Shank.app/Contents/MacOS/libfmodex.dylib" || { echo "ERROR: Missing Shank 1 libfmodex.dylib under $(SHANK1_DIR)"; exit 1; }
	cp "$(SHANK1_DIR)/Shank.app/Contents/MacOS/libfmodex.dylib" $@
	chmod u+w $@
	install_name_tool -id @loader_path/libfmodex.dylib $@
	codesign -f -s - $@

build/libfmodevent.dylib: build/libfmodex.dylib | build
	@test -f "$(SHANK1_DIR)/Shank.app/Contents/MacOS/libfmodevent.dylib" || { echo "ERROR: Missing Shank 1 libfmodevent.dylib under $(SHANK1_DIR)"; exit 1; }
	cp "$(SHANK1_DIR)/Shank.app/Contents/MacOS/libfmodevent.dylib" $@
	chmod u+w $@
	install_name_tool -id @loader_path/libfmodevent.dylib \
		-change @executable_path/libfmodex.dylib @loader_path/libfmodex.dylib $@
	codesign -f -s - $@

build/libSDL2-2.0.0.dylib: | build
	@test -f "$(SDL2_DYLIB)" || { echo "ERROR: Missing x86_64 libSDL2-2.0.0.dylib. Pass SDL2_DYLIB=/path/to/libSDL2-2.0.0.dylib"; exit 1; }
	cp "$(SDL2_DYLIB)" $@
	chmod u+w $@
	install_name_tool -id @loader_path/libSDL2-2.0.0.dylib $@
	codesign -f -s - $@

build/glsl_to_msl.o: src/glsl_to_msl.mm src/glsl_to_msl.h | build
	$(OBJCXX) $(ARCH_FLAGS) $(STD_FLAGS) -fobjc-arc $(INCLUDES) -c $< -o $@

build/metal_gl.o: src/metal_gl.mm src/metal_state.h src/glsl_to_msl.h | build
	$(OBJCXX) $(ARCH_FLAGS) $(STD_FLAGS) -fobjc-arc $(INCLUDES) -c $< -o $@

build/thunk_sdl_metal.o: src/thunk_sdl_metal.mm src/thunks.h src/metal_state.h src/cpu_runtime.h src/guest_mem.h | build
	$(OBJCXX) $(ARCH_FLAGS) $(STD_FLAGS) -fobjc-arc $(INCLUDES) -c $< -o $@

build/main.o: src/main.mm src/thunks.h src/cpu_runtime.h src/guest_mem.h src/macho_loader.h src/metal_state.h | build
	$(OBJCXX) $(ARCH_FLAGS) $(STD_FLAGS) -fobjc-arc $(INCLUDES) -c $< -o $@

build/shank1_metal: $(SRCS_CORE) $(SRCS_ASM) $(SRCS_THUNKS) build/glsl_to_msl.o build/metal_gl.o build/thunk_sdl_metal.o build/main.o \
		build/libsteam_api.dylib build/libfmodex.dylib build/libfmodevent.dylib build/libSDL2-2.0.0.dylib
	$(CXX) $(ARCH_FLAGS) $(STD_FLAGS) $(INCLUDES) $(SRCS_CORE) $(SRCS_ASM) $(SRCS_THUNKS) \
		build/glsl_to_msl.o build/metal_gl.o build/thunk_sdl_metal.o build/main.o \
		-o $@ $(LDFLAGS_BASE) $(LIBS_HOST)
	codesign -f -s - $@

build/test_runtime: tests/test_runtime.cpp $(SRCS_CORE) $(SRCS_ASM) | build
	$(CXX) $(ARCH_FLAGS) $(STD_FLAGS) $(INCLUDES) tests/test_runtime.cpp $(SRCS_CORE) $(SRCS_ASM) \
		-o $@ $(LDFLAGS_BASE) $(LIBS_BASE)
	codesign -f -s - $@

test_runtime: build/test_runtime
	./build/test_runtime

clean:
	rm -rf build
