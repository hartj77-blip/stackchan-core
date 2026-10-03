# The UI themes on the PC: the real skins (components/ui_theme) drawn by the
# real lgfx into a 320x240 sprite, saved as PNG. No board, no flash.
#
#   make -C tools/ui_preview            build ./build/preview
#   make -C tools/ui_preview shots      every theme x screen into OUT (default build/out)
#
# Needs g++ (C++20), gcc and python3 with Pillow (PNG + contact sheets).

CORE  := $(abspath $(dir $(lastword $(MAKEFILE_LIST)))/../..)
HERE  := $(CORE)/tools/ui_preview
B     := $(HERE)/build
OUT   ?= $(B)/out
G     := $(CORE)/components/M5GFX/src
UI    := $(CORE)/components/ui_theme
INC   := -I$(HERE)/shim -I$(HERE) -I$(G) -I$(CORE)/components/avatar_vm/include -I$(UI)/include -I$(UI)/src

LGFX_CPP := $(filter-out %LGFX_Button.cpp,$(wildcard $(G)/lgfx/v1/*.cpp)) $(wildcard $(G)/lgfx/v1/misc/*.cpp) \
            $(G)/lgfx/v1/panel/Panel_Device.cpp $(wildcard $(G)/lgfx/v1/platforms/framebuffer/*.cpp)
LGFX_C   := $(wildcard $(G)/lgfx/v1/lv_font/*.c) $(wildcard $(G)/lgfx/utility/*.c) $(shell find $(G)/lgfx/Fonts -name '*.c')
UI_CPP   := $(wildcard $(UI)/src/*.cpp) $(UI)/art/theme_art.cpp
UI_C     := $(wildcard $(UI)/fonts/*.c)

obj = $(B)/obj/$(subst /,_,$(patsubst $(CORE)/%,%,$(1))).o
LGFX_OBJ := $(foreach f,$(LGFX_CPP) $(LGFX_C),$(call obj,$(f)))
UI_OBJ   := $(foreach f,$(UI_CPP) $(UI_C),$(call obj,$(f)))

CXXFLAGS := -std=c++20 -O1 -w -DLGFX_LINUX_FB $(INC)
CFLAGS   := -O1 -w -DLGFX_LINUX_FB -I$(G)

all: $(B)/preview

define rule
$(call obj,$(1)): $(1) $(wildcard $(UI)/include/ui_theme/*.hpp) $(wildcard $(UI)/src/*.hpp)
	@mkdir -p $(B)/obj
	$(if $(filter %.c,$(1)),gcc $(CFLAGS),g++ $(CXXFLAGS)) -c $(1) -o $$@
endef
$(foreach f,$(LGFX_CPP) $(LGFX_C) $(UI_CPP) $(UI_C),$(eval $(call rule,$(f))))

$(B)/preview: $(HERE)/preview.cpp $(HERE)/host_canvas.hpp $(LGFX_OBJ) $(UI_OBJ)
	g++ $(CXXFLAGS) $(HERE)/preview.cpp $(LGFX_OBJ) $(UI_OBJ) -o $@

shots: $(B)/preview
	@mkdir -p $(OUT)
	cd $(HERE)/assets && $(B)/preview $(OUT)
	python3 $(HERE)/sheets.py $(OUT)

clean:
	rm -rf $(B)

.PHONY: all shots clean
