CXX := clang++
CC := clang
ARCH := -arch x86_64

CXXFLAGS := $(ARCH) -std=c++17 -O2 -Wall -Wextra -Wno-unused-parameter -fobjc-arc
CFLAGS := $(ARCH) -O2 -Wall -Wextra

FRAMEWORKS := -framework Metal -framework QuartzCore -framework Foundation -framework AppKit -framework CoreGraphics

STEAM_DIR ?= $(HOME)/Library/Application Support/Steam
SHANK2_DIR ?= $(STEAM_DIR)/steamapps/common/Shank 2
STEAM_HELPER_LIB ?= $(STEAM_DIR)/Steam.AppBundle/Steam/Contents/MacOS/Frameworks/Steam Helper.app/Contents/MacOS/libsteam_api.dylib
SHANK2_SDL2_LIB ?= $(SHANK2_DIR)/shank2.app/Contents/MacOS/osx/libSDL2-2.0.0.dylib

BUILD_DIR := build

SRCS := src/glsl_to_msl.mm src/metal_gl.mm src/sdl_interpose.mm
OBJS := $(patsubst src/%.mm,$(BUILD_DIR)/%.o,$(SRCS))

.PHONY: all clean test

all: $(BUILD_DIR)/libsteam_api.dylib $(BUILD_DIR)/libshank2_metal.dylib

$(BUILD_DIR):
	mkdir -p $(BUILD_DIR)

$(BUILD_DIR)/libsteam_api_valve.dylib: | $(BUILD_DIR)
	cp "$(STEAM_HELPER_LIB)" $@
	chmod u+w $@
	install_name_tool -id @loader_path/libsteam_api_valve.dylib $@
	codesign -f -s - $@

$(BUILD_DIR)/libsteam_api.dylib: src/steam_bridge.c $(BUILD_DIR)/libsteam_api_valve.dylib | $(BUILD_DIR)
	$(CC) $(CFLAGS) -dynamiclib -install_name @loader_path/libsteam_api.dylib \
		-Wl,-reexport_library,$(BUILD_DIR)/libsteam_api_valve.dylib \
		-o $@ $<

$(BUILD_DIR)/%.o: src/%.mm src/glsl_to_msl.h src/metal_state.h | $(BUILD_DIR)
	$(CXX) $(CXXFLAGS) -c -o $@ $<

$(BUILD_DIR)/libshank2_metal.dylib: $(OBJS) | $(BUILD_DIR)
	$(CXX) $(CXXFLAGS) -dynamiclib -install_name @rpath/libshank2_metal.dylib \
		"$(SHANK2_SDL2_LIB)" $(FRAMEWORKS) -o $@ $(OBJS)

$(BUILD_DIR)/test_glsl2msl: tests/test_glsl2msl.mm src/glsl_to_msl.mm src/glsl_to_msl.h | $(BUILD_DIR)
	$(CXX) $(CXXFLAGS) $(FRAMEWORKS) -Isrc -o $@ tests/test_glsl2msl.mm src/glsl_to_msl.mm

test: $(BUILD_DIR)/test_glsl2msl
	./$(BUILD_DIR)/test_glsl2msl

clean:
	rm -rf $(BUILD_DIR)
