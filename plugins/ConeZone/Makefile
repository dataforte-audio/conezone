#!/usr/bin/make -f
# DPF build for Cone Zone (driven by the top-level Makefile)

NAME = conezone

# The convolution engine lives in ../../src and is compiled into this
# translation unit (see PluginConeZone.cpp), so the plugin has one source.
FILES_DSP = PluginConeZone.cpp

ifneq ($(NOUI),true)
FILES_UI  = UIConeZone.cpp
UI_TYPE   = cairo
endif

include ../../dpf/Makefile.plugins.mk

BUILD_CXX_FLAGS += -Wno-unused-parameter -Wno-unused-variable
# the IR slots are exported as LV2 lv2:Parameter file parameters; DPF only
# writes mod:fileTypes (which mod-ui reads) when this is defined
BUILD_CXX_FLAGS += -D__MOD_DEVICES__

TARGETS ?= lv2_sep vst3 clap jack

all: $(TARGETS)
