# Cone Zone - impulse-response cabinet loader
#
# Built with DPF: one codebase -> LV2 (+ modgui), VST3, CLAP and a JACK
# standalone app. The DSP is the C++ convolution engine in src/.
#
# Targets:
#   make               build all formats into bin/
#   make NOUI=true     DSP only (build hosts without cairo/X11)
#   make FORMATS=vst3  only the listed formats, colon-separated (used by the
#                      CI releases: FORMATS=lv2_sep:vst3:clap / vst3 / au)
#   make install       install the LV2 bundle into $(INSTALL_DIR)
#   make install-all   also VST3 and CLAP into $(VST3_DIR) / $(CLAP_DIR)
#   make test          LV2 C-API test harness (plugin behaviour)
#   make test-engine   standalone engine unit test (no host)
#   make test-ui       drive the real UI under Xvfb (needs xvfb-run, XTest)
#   make test-modgui   check the modgui in headless Chrome (needs PIL)
#   make test-clap     CLAP load/process smoke test
#   make test-all      all of the above
#   make presets       regenerate plugins/ConeZone/Presets.hpp from presets/*.json
#   make brand         regenerate the baked wordmarks (needs fontTools)
#   make screenshot    re-render screenshot.png (README image) from the artwork
#   make modgui        re-render the modgui images from the artwork
#   make site          regenerate the website fragment (site/)
#   make clean

PLUG    := conezone
BUNDLE  := bin/$(PLUG).lv2

PREFIX      ?= /usr
INSTALL_DIR ?= $(PREFIX)/lib/lv2
VST3_DIR    ?= $(PREFIX)/lib/vst3
CLAP_DIR    ?= $(PREFIX)/lib/clap
BIN_DIR     ?= $(PREFIX)/bin

# Formats built into bin/ (passed to the plugin makefile). The default
# builds everything locally; the release workflow overrides it per
# platform with a colon-separated list: FORMATS=lv2_sep:vst3:clap (Linux),
# FORMATS=vst3 (Windows), FORMATS=au (macOS).
TARGETS ?= lv2_sep vst3 clap jack
ifneq ($(FORMATS),)
TARGETS := $(subst :, ,$(FORMATS))
endif
WITH_LV2 := $(if $(filter lv2 lv2_sep,$(TARGETS)),true,false)

TTL_GEN := dpf/utils/lv2_ttl_generator

.PHONY: all plugin ttl presets brand modgui screenshot install install-all \
        test test-engine test-clap test-ui test-modgui test-all \
        site site-check clean distclean features

all: ttl

# queried by the CI action before building
features:
	@echo "features: LV2 (DSP+UI+modgui), VST3, CLAP, JACK standalone"

dpf/Makefile.plugins.mk:
	git submodule update --init --recursive

$(TTL_GEN): dpf/Makefile.plugins.mk
	$(MAKE) -C dpf/utils/lv2-ttl-generator

# DPF compiles its objects into the top-level build/, not the plugin dir, so a
# NOUI build and a UI build share (and poison) the same objects: switching
# variants must clean, or the CLAP/VST3 end up linked DSP-only with no GUI.
NOUI_STAMP := build/.noui
plugin: dpf/Makefile.plugins.mk
ifeq ($(NOUI),true)
	@mkdir -p build && touch $(NOUI_STAMP)
else
	@if [ -f $(NOUI_STAMP) ]; then rm -f $(NOUI_STAMP); rm -rf build/$(PLUG); fi
endif
	$(MAKE) -C plugins/ConeZone NOUI=$(NOUI) TARGETS="$(TARGETS)"

ifeq ($(WITH_LV2),true)
# generate the LV2 TTL (incl. presets.ttl from the plugin programs) and
# add the static modgui
ttl: plugin $(TTL_GEN)
	EXE_WRAPPER="$(EXE_WRAPPER)" dpf/utils/generate-ttl.sh bin
	# DPF prefixes audio port symbols with "lv2_"; restore the short
	# symbols used by the artwork and the pedalboards.
	# -i.bak works with both GNU sed (Linux) and BSD sed (macOS)
	sed -i.bak -e 's/lv2:symbol "lv2_in_l"/lv2:symbol "in_l"/' \
	           -e 's/lv2:symbol "lv2_in_r"/lv2:symbol "in_r"/' \
	           -e 's/lv2:symbol "lv2_out_l"/lv2:symbol "out_l"/' \
	           -e 's/lv2:symbol "lv2_out_r"/lv2:symbol "out_r"/' $(BUNDLE)/$(PLUG)_dsp.ttl
	rm -f $(BUNDLE)/$(PLUG)_dsp.ttl.bak
	rm -rf $(BUNDLE)/modgui
	test -f modgui/modgui.ttl && cp -r modgui $(BUNDLE)/modgui && \
	  mv $(BUNDLE)/modgui/modgui.ttl $(BUNDLE)/modgui.ttl || true
	# the IR slots are atom:Path state, and DPF writes their empty default
	# into every preset; an empty path makes hosts (lilv/jalv/mod-ui) reject
	# the preset, and IR files belong to the host state, not to a preset
	python3 tools/strip_preset_state.py $(BUNDLE)/presets.ttl
else
ttl: plugin
	@echo "TARGETS=$(TARGETS): no LV2 bundle, skipping the TTL/modgui step"
endif

presets:
	python3 tools/gen_presets.py presets/$(PLUG).json plugins/ConeZone/Presets.hpp

brand:
	python3 tools/gen_brand.py --font Anton --text "CONE ZONE" --ns cz_brand --out plugins/ConeZone/BrandPath.hpp
	python3 tools/gen_brand.py --font Bitcount --text dataforte --ns cz_maker --out plugins/ConeZone/MakerPath.hpp

build/render_modgui: tools/render_modgui.cpp plugins/ConeZone/Artwork.hpp
	mkdir -p build
	$(CXX) -O2 -std=c++17 -Wall -o $@ $< $$(pkg-config --cflags --libs cairo)

modgui: build/render_modgui
	build/render_modgui modgui

screenshot: build/render_modgui
	build/render_modgui --preview screenshot.png 1.5

install: ttl
	mkdir -p "$(DESTDIR)$(INSTALL_DIR)"
	rm -rf "$(DESTDIR)$(INSTALL_DIR)/$(PLUG).lv2"
	cp -r $(BUNDLE) "$(DESTDIR)$(INSTALL_DIR)/"

install-all: install
	mkdir -p "$(DESTDIR)$(VST3_DIR)" "$(DESTDIR)$(CLAP_DIR)" "$(DESTDIR)$(BIN_DIR)"
	rm -rf "$(DESTDIR)$(VST3_DIR)/$(PLUG).vst3"
	cp -r bin/$(PLUG).vst3 "$(DESTDIR)$(VST3_DIR)/"
	cp bin/$(PLUG).clap "$(DESTDIR)$(CLAP_DIR)/"
	cp bin/$(PLUG) "$(DESTDIR)$(BIN_DIR)/$(PLUG)"

# standalone engine test: no host, drives src/ConeEngine directly
test-engine:
	mkdir -p build
	$(CXX) -O2 -std=c++11 -Wall -Wextra -Wno-unused-parameter \
	  -o build/engine_test tests/engine_test.cpp src/ConeEngine.cpp
	build/engine_test

# CPU measurement: 60 s of audio through the engine
test-cpu:
	mkdir -p build
	$(CXX) -O2 -std=c++11 -Wall -Wextra -Wno-unused-parameter \
	  -o build/cz_cpu tests/cz_cpu.cpp src/ConeEngine.cpp
	build/cz_cpu

# Raw-LV2 harness. Ports: in_l 0, in_r 1, out_l 2, out_r 3, events in 4,
# events out 5, then the parameters (blend 6 ... bypass 12).
test: ttl
	mkdir -p build
	$(CC) -O2 -o build/cz_test tests/cz_test.c -ldl -lm
	build/cz_test $(CURDIR)/$(BUNDLE)/$(PLUG)_dsp.so

test-clap: ttl
	mkdir -p build
	$(CC) -O2 -std=c11 -Idpf/distrho/src -o build/clap_check tests/clap_check.c -ldl -lm
	build/clap_check bin/$(PLUG).clap net.dataforte.$(PLUG) 6

test-ui: ttl
	mkdir -p build build/ui-shots
	$(CC) -O2 -o build/ui_test tests/ui_test.c -ldl -lm -lX11 -lXtst
	xvfb-run -a -s "-screen 0 1400x1400x24" build/ui_test \
	  $(CURDIR)/$(BUNDLE)/$(PLUG)_ui.so http://dataforte.net/plugins/$(PLUG) \
	  $(CURDIR)/$(BUNDLE)/ 320x560 portmap:lv2_enabled=11 \
	  size:320x560 shot:build/ui-shots/default.png \
	  set:6=10 set:7=0 set:8=10 set:9=10 set:10=0 set:11=0 shot:build/ui-shots/host-values.png \
	  click:56,287.5 expect:6=0 \
	  click:264,287.5 expect:6=10 \
	  drag:45,410,-60 expect:7\>0 \
	  wheel:197.5,410,-5 expect:9\<10 \
	  dclick:197.5,410 expect:9=10 \
	  click:160,507.5 expect:11=1 \
	  resize:640x1120 size:640x1120 shot:build/ui-shots/640x1120.png \
	  click:160,507.5 expect:11=0 \
	  click:88,330 expect:11=0 \
	  state:ir_a=/tmp/conezone-tag-example.wav shot:build/ui-shots/tag-name.png \
	  program:0,2 shot:build/ui-shots/preset.png

test-modgui: build/render_modgui modgui
	build/render_modgui --preview build/modgui-ref.png 1.6 5.0 0.0 10.0 10.0 0.0 0 > /dev/null
	python3 tests/modgui_check.py modgui build build/modgui-ref.png \
	  blend=5.0:0:10 lowcut=0.0:0:10 highcut=10.0:0:10 \
	  mix=10.0:0:10 level=0.0:-24:12 led=on
	python3 tests/modgui_ports_check.py $(BUNDLE)/$(PLUG)_dsp.ttl modgui/icon.html

test-all: test-engine test test-clap test-ui test-modgui test-cpu

clean:
	$(MAKE) -C plugins/ConeZone clean
	rm -rf bin build

distclean: clean
	$(MAKE) -C dpf clean

# --- website fragment -------------------------------------------------------
site: build/render_modgui
	python3 tools/gen_site.py

site-check:
	python3 tools/gen_site.py --check

.PHONY: site site-check
