# make test       the unit tests, at -O0 and -O2
# make test-gcc   the same with g++: strict warnings and sanitizers, which r++ lacks;
#                 also runs the examples and compiles the benchmarks
# make examples   builds and runs the examples, which write PNG files
# make run-bounce shows examples/window/bounce.cpp in a window; so for the others there
# make test-window tests windows on X11 and Wayland, on servers that are not visible
# make test-gpu   compares Vulkan and OpenGL with the CPU, on software drivers and on all
#                 GPUs; also make test-vulkan, make test-opengl
# make test-fonts compares the shapes in fonts with FreeType, how text is laid out with HarfBuzz,
#                 and text that runs both ways with the tests of Unicode; FONTS="folder
#                 file.ttf" picks others
# make test-png   compares how PNG files are read with libpng
# make test-jpeg  the same for JPEG files and libjpeg
# make test-keys  compares every keyboard layout and dead keys with libxkbcommon
# make test-shared   tests windows whose frames stay on the GPU, with the GPUs of this computer
# make test-windows  everything on Windows, with Wine: the tests, windows, Direct3D 12
# make windows    puts the programs into build/for-windows, to try them there
# make shaders    compiles src/gpu/shaders/ again after a change
# make symbols    makes src/window/symbols.h, the names of keys and the dead keys, again
# make characters  the same for src/font/characters.h, the properties of characters
# make bench      the benchmarks, at -O2
#
# ARGS goes to the program: make test ARGS="-v color", make bench ARGS=fill.
# CXX picks another compiler: make bench CXX=g++.
#
# Every .cpp file in src/, tests/ and bench/ is found by itself. Each one in
# examples/ and examples/window/ is a program of its own.

CXX = r++
CXXFLAGS = -Wall -Wextra
ARGS =
STD = -std=c++20 -Isrc
B = build/$(notdir $(CXX))
SAN = -g -O1 -Werror -fsanitize=address,undefined -fno-sanitize-recover

SRC = $(wildcard src/*.cpp src/*/*.cpp)
TESTS = $(wildcard tests/*.cpp)
BENCH = $(wildcard bench/*.cpp)
EXAMPLES = $(wildcard examples/*.cpp)
ARGS_weights = $(GESSO_VARIABLE_FONT)
WINDOWS = $(wildcard examples/window/*.cpp)
PROGRAMS = $(EXAMPLES) $(WINDOWS) tests/window/window.cpp tests/window/method.cpp tests/window/shared.cpp tests/gpu/gpu.cpp
GPU_TESTS = $(foreach api,vulkan opengl direct3d,$(api)-software $(api)-gpu)

all: $(B)-O0/gesso-test $(B)-O2/gesso-test $(B)-O2/gesso-bench $(PROGRAMS:%.cpp=$(B)-O2/%)

test: $(B)-O0/run-test $(B)-O2/run-test

test-gcc: build/sanitize/run-test build/sanitize/gesso-bench $(EXAMPLES:%.cpp=build/sanitize/%.png) \
          $(PROGRAMS:%.cpp=build/sanitize/%)

test-window: $(foreach v,$(B)-O2 build/sanitize,$(v)/window-x11-cpu $(v)/window-wayland-cpu) \
             $(foreach r,vulkan opengl,$(B)-O2/window-x11-$(r) $(B)-O2/window-wayland-$(r)) \
             $(foreach v,$(B)-O2 build/sanitize,$(v)/method $(v)/method-x11)

# Needs real GPUs.
test-shared: $(foreach r,vulkan opengl,$(B)-O2/shared-x11-$(r) $(B)-O2/shared-wayland-$(r))

test-gpu: test-vulkan test-opengl
test-vulkan test-opengl: test-%: $(B)-O2/gpu-%-software $(B)-O2/gpu-%-gpu build/sanitize/gpu-%-software headers-% check-shaders

FONTS = $(GESSO_TEST_FONTS)
test-fonts: test-outlines test-shaping test-bidi test-color test-variable
test-outlines: build/sanitize/compare-fonts
	find -L $(FONTS) -name '*.[to]t[fc]' ! -name '*ColorEmoji*' -print0 | xargs -0 -P 8 -n 1 $<
test-shaping: build/sanitize/compare-shaping
	find -L $(FONTS) $(GESSO_TEST_VARIABLE) $(GESSO_TEST_SCRIPTS) -name '*.[to]t[fc]' -print0 | xargs -0 -P 12 -n 1 $< tests/font/texts.txt $(GESSO_UNIVERSAL)/IndicShapingInvalidCluster.txt
test-bidi: build/sanitize/compare-bidi
	$< $(GESSO_UNICODE)

test-color: build/sanitize/compare-color
	find -L $(GESSO_TEST_COLOR) -name '*.[to]t[fc]' -print0 | xargs -0 -P 8 -n 1 $<

test-variable: build/sanitize/compare-variable
	find -L $(GESSO_TEST_VARIABLE) -name '*.[to]t[fc]' -print0 | xargs -0 -P 8 -n 1 $<

build/sanitize/compare-variable: tests/font/variable.cpp $(SRC:%.cpp=build/sanitize/%.o)
	g++ $(STD) $(CXXFLAGS) $(SAN) $^ $$(pkg-config --cflags --libs harfbuzz) -o $@

build/sanitize/compare-color: tests/font/color.cpp $(SRC:%.cpp=build/sanitize/%.o)
	g++ $(STD) $(CXXFLAGS) $(SAN) $^ $$(pkg-config --cflags --libs harfbuzz-raster harfbuzz) -o $@

build/sanitize/compare-shaping: tests/font/shape.cpp $(SRC:%.cpp=build/sanitize/%.o)
	g++ $(STD) $(CXXFLAGS) $(SAN) $^ $$(pkg-config --cflags --libs harfbuzz) -o $@

build/sanitize/compare-bidi: tests/font/bidi.cpp $(SRC:%.cpp=build/sanitize/%.o)
	g++ $(STD) $(CXXFLAGS) $(SAN) $^ -o $@

build/sanitize/compare-fonts: tests/font/compare.cpp $(SRC:%.cpp=build/sanitize/%.o)
	g++ $(STD) $(CXXFLAGS) $(SAN) $^ $$(pkg-config --cflags --libs freetype2) -o $@

test-png: build/sanitize/compare-png
	find -L $(GESSO_TEST_PNG) -name '*.png' -print0 | sort -z | xargs -0 $<

# Two of these files are of kinds that are rare: 12 bits, and arithmetic coding.
test-jpeg: build/sanitize/compare-jpeg
	find -L $(GESSO_TEST_JPEG) -name '*.jpg' -print0 | sort -z | xargs -0 $<

build/sanitize/compare-jpeg: tests/jpeg/compare.cpp $(SRC:%.cpp=build/sanitize/%.o)
	g++ $(STD) $(CXXFLAGS) $(SAN) $^ $$(pkg-config --cflags --libs libjpeg) -o $@

build/sanitize/compare-png: tests/png/compare.cpp $(SRC:%.cpp=build/sanitize/%.o)
	g++ $(STD) $(CXXFLAGS) $(SAN) $^ $$(pkg-config --cflags --libs libpng) -o $@

# Layouts as de or de:neo, from a list that has two sections of them.
LAYOUTS = awk '/^!/ { s = $$2; next } NF && $$1 != "custom" { sub(":", "", $$2); if (s == "layout") print $$1; if (s == "variant") print $$2 ":" $$1 }'
test-keys: build/compare-keys
	$< compose $(GESSO_KEY_COMPOSE)
	$(LAYOUTS) $(GESSO_KEY_LAYOUTS)/rules/evdev.lst | XKB_CONFIG_ROOT=$(GESSO_KEY_LAYOUTS) xargs -P 8 -n 10 $<

XKBCOMMON = $$(pkg-config --cflags --libs xkbcommon)
build/compare-keys: tests/keys/compare.cpp src/window/keymap.cpp $(wildcard src/window/*.h)
	@mkdir -p $(@D)
	g++ $(STD) $(CXXFLAGS) -O2 -Werror $(filter %.cpp,$^) $(XKBCOMMON) -o $@

symbols:
	@mkdir -p build
	g++ $(STD) $(CXXFLAGS) tests/keys/tables.cpp $(XKBCOMMON) -o build/tables
	build/tables $(GESSO_KEY_SYMBOLS) $(GESSO_KEY_COMPOSE) > build/symbols.h
	cp build/symbols.h src/window/symbols.h

headers-vulkan headers-opengl: headers-%:
	bash tests/gpu/run.sh headers $*

check-shaders:
	bash tests/gpu/run.sh shaders

# Everything that the tests above do, as far as Windows has it.
test-windows: $(foreach v,O0 O2 gcc,build/windows-$(v)/run-test) $(EXAMPLES:%.cpp=same-on-windows/%) \
              $(foreach r,cpu vulkan direct3d,build/windows-O2/window-windows-$(r)) \
              $(foreach t,vulkan-software direct3d-software direct3d-gpu,build/windows-O2/gpu-$(t)) \
              $(PROGRAMS:%.cpp=build/windows-gcc/%.exe) build/windows-gcc/gesso-bench.exe

same-on-windows/%: build/windows-O2/%.png $(B)-O2/%.png
	cmp $^

build/wine/ready:
	bash tests/wine.sh --prepare && touch $@

WINDOWS_PROGRAMS = gesso-test gesso-bench tests/gpu/gpu $(EXAMPLES:%.cpp=%) $(WINDOWS:%.cpp=%)
windows: $(WINDOWS_PROGRAMS:%=build/windows-O2/%.exe)
	@mkdir -p build/for-windows
	cp -f $^ build/for-windows

# With the fonts of the system, as programs have them.
run-%: $(B)-O2/examples/window/%
	env -u GESSO_FONT $< $(ARGS)

examples: $(EXAMPLES:%.cpp=$(B)-O2/%.png)
	@ls $^

bench: $(B)-O2/gesso-bench
	$< $(ARGS)

# The shaders are in the repository in compiled form, so that only those who
# change them need glslang.
SHADERS_TO = src
SPIRV = $(SHADERS_TO)/.shaders
GLSL = src/gpu/shaders
shaders:
	@mkdir -p $(SPIRV) $(SHADERS_TO)/vulkan $(SHADERS_TO)/opengl $(SHADERS_TO)/direct3d
	for s in vert frag; do \
	    glslang -V --target-env vulkan1.3 -g0 --vn scene_$$s -o $(SPIRV)/vulkan.$$s $(GLSL)/scene.$$s && \
	    { echo '#version 330 core'; for f in scene.glsl scene.$$s; do grep -vE '^#(version|extension|include)' $(GLSL)/$$f; done; } > $(SPIRV)/opengl.$$s && \
	    glslang -S $$s $(SPIRV)/opengl.$$s || exit 1; \
	done
	for s in vert frag replacing.frag; do \
	    stage=$${s##*.}; \
	    glslang -V --target-env vulkan1.3 -g0 -DDIRECT3D $$([ $$s = $$stage ] || echo -DREPLACES) -o $(SPIRV)/direct3d.$$s.spv $(GLSL)/scene.$$stage && \
	    spirv-cross $(SPIRV)/direct3d.$$s.spv --hlsl --shader-model 60 --output $(SPIRV)/direct3d.$$s.hlsl && \
	    dxc -nologo -T $$(echo $$stage | sed 's/vert/vs/; s/frag/ps/')_6_0 -Qstrip_debug -Qstrip_reflect -Fo $(SPIRV)/direct3d.$$s $(SPIRV)/direct3d.$$s.hlsl || exit 1; \
	done
	@{ echo '// Made by "make shaders" from src/gpu/shaders/.'; echo '#pragma once'; echo '#include <cstdint>'; \
	   echo; echo 'namespace gesso::vk {'; echo; cat $(SPIRV)/vulkan.vert $(SPIRV)/vulkan.frag | grep -vE '^[[:space:]]*(//|#pragma|$$)' | \
	   sed 's/^const uint32_t/constexpr std::uint32_t/'; echo; echo '} // namespace gesso::vk'; } > $(SHADERS_TO)/vulkan/shaders.h
	@{ echo '// Made by "make shaders" from src/gpu/shaders/.'; echo '#pragma once'; echo; echo 'namespace gesso::gl {'; \
	   for s in vert frag; do echo; printf 'constexpr char scene_%s[] = R"glsl(' $$s; cat $(SPIRV)/opengl.$$s; echo ')glsl";'; done; \
	   echo; echo '} // namespace gesso::gl'; } > $(SHADERS_TO)/opengl/shaders.h
	@{ echo '// Made by "make shaders" from src/gpu/shaders/.'; echo '#pragma once'; echo '#include <cstdint>'; echo; echo 'namespace gesso::d3d {'; \
	   for s in vert frag replacing.frag; do echo; echo "constexpr std::uint32_t scene_$$(echo $$s | tr . _)[] = {"; od -An -v -tx4 -w32 $(SPIRV)/direct3d.$$s | sed 's/ \([0-9a-f]*\)/ 0x\1,/g; s/^/   /'; echo '};'; done; \
	   echo; echo '} // namespace gesso::d3d'; } > $(SHADERS_TO)/direct3d/shaders.h
	@rm -r $(SPIRV)

# $(call variant,DIRECTORY,COMPILER,OPTIONS,LIBRARIES,SUFFIX,RUNNER): how to build and test
# in that directory. Programs get the suffix, and the runner runs them.
define variant
$(1)/run-test: $(1)/gesso-test$(5) $(if $(6),build/wine/ready)
	$(6) $$< $$(ARGS)

$(1)/gesso-test$(5): $(TESTS:%.cpp=$(1)/%.o)
$(1)/gesso-bench$(5): $(BENCH:%.cpp=$(1)/%.o)
$(PROGRAMS:%.cpp=$(1)/%$(5)): %$(5): %.o
$(1)/gesso-test$(5) $(1)/gesso-bench$(5) $(PROGRAMS:%.cpp=$(1)/%$(5)): $(SRC:%.cpp=$(1)/%.o)
	$(2) $(3) $$^ $(4) -o $$@

$(1)/window-%: $(1)/tests/window/window$(5) $(if $(6),build/wine/ready)
	RUNNER='$(6)' bash tests/window/run.sh $$< $$(subst -, ,$$*)

$(1)/method: $(1)/tests/window/window$(5) $(1)/tests/window/method$(5) tests/window/method.sh
	bash tests/window/method.sh $(1)/tests/window/window$(5) $(1)/tests/window/method$(5)
$(1)/method-x11: $(1)/tests/window/window$(5) tests/window/method_x11.sh
	bash tests/window/method_x11.sh $(1)/tests/window/window$(5)

$(1)/shared-%: $(1)/tests/window/shared$(5)
	bash tests/window/shared.sh $$< $$(subst -, ,$$*)

$(GPU_TESTS:%=$(1)/gpu-%): $(1)/gpu-%: $(1)/tests/gpu/gpu$(5) $(if $(6),build/wine/ready)
	RUNNER='$(6)' bash tests/gpu/run.sh $$< $$(subst -, ,$$*)

$(EXAMPLES:%.cpp=$(1)/%.png): %.png: %$(5) $(if $(6),build/wine/ready)
	$(6) $$< $$@ $$(ARGS_$$(notdir $$*))

$(1)/%.o: %.cpp $(1)/compiler
	@mkdir -p $$(@D)
	$(2) $(3) -MMD -MF $$(@:.o=.d) -MT $$@ -c $$< -o $$@

# changes when the compiler or its options do, so that a new r++ rebuilds everything
$(1)/compiler: FORCE
	@mkdir -p $$(@D)
	@new=$$@.$$$$$$$$; { cksum < "$$$$(command -v $(2))" && echo '$(3)'; } > $$$$new; \
	 if cmp -s $$$$new $$@; then rm $$$$new; else mv $$$$new $$@; fi

-include $(patsubst %.cpp,$(1)/%.d,$(SRC) $(TESTS) $(BENCH) $(PROGRAMS))
.PHONY: $(1)/run-test $(GPU_TESTS:%=$(1)/gpu-%)
endef

$(eval $(call variant,$(B)-O0,$(CXX),$(STD) -O0 $(CXXFLAGS)))
$(eval $(call variant,$(B)-O2,$(CXX),$(STD) -O2 $(CXXFLAGS)))
$(eval $(call variant,build/sanitize,g++,$(STD) $(CXXFLAGS) $(SAN)))

$(eval $(call variant,build/windows-O0,$(CXX),--target=x86_64-windows $(STD) -O0 $(CXXFLAGS),-luser32 -lgdi32,.exe,bash tests/wine.sh))
$(eval $(call variant,build/windows-O2,$(CXX),--target=x86_64-windows $(STD) -O2 $(CXXFLAGS),-luser32 -lgdi32,.exe,bash tests/wine.sh))
$(eval $(call variant,build/windows-gcc,x86_64-w64-mingw32-g++,$(STD) -O2 $(CXXFLAGS) -Werror -static,-luser32 -lgdi32,.exe,bash tests/wine.sh))

# a header that is gone is not an error: what included it is compiled again
%.h: ;

clean:
	rm -rf build

FORCE:
# The properties of characters, from the files of the Unicode standard.
characters:
	@mkdir -p build
	g++ $(STD) $(CXXFLAGS) tests/font/characters.cpp -o build/characters
	build/characters $(GESSO_UNICODE) $(GESSO_UNIVERSAL) > build/characters.h
	cp build/characters.h src/font/characters.h

.PHONY: characters test-color test-variable test-outlines test-shaping test-bidi shaders symbols all test test-gcc test-fonts test-png test-jpeg test-keys test-window test-shared test-windows windows test-gpu test-vulkan test-opengl headers-vulkan headers-opengl check-shaders examples bench clean FORCE
