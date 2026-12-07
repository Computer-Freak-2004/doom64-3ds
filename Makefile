#---------------------------------------------------------------------------------
# Doom 64 for the Nintendo 3DS (port of Doom 64 DS)
# Build:  make        (requires devkitARM, libctru, citro3d)
#---------------------------------------------------------------------------------
.SUFFIXES:

ifeq ($(strip $(DEVKITARM)),)
$(error "Please set DEVKITARM: export DEVKITARM=$${DEVKITPRO}/devkitARM")
endif

TOPDIR ?= $(CURDIR)
include $(DEVKITARM)/3ds_rules

TARGET      := doom64
BUILD       := build
SOURCES     := source
SHADERS     := shaders
INCLUDES    := source
DATA        :=

APP_TITLE       := Doom 64
APP_VERSION     := 0.8
APP_DESCRIPTION := Doom64 3DS v$(APP_VERSION)
APP_AUTHOR      := svkaiser, Computer_Freak_2004, Claude
APP_ICON        := $(DEVKITPRO)/libctru/default_icon.png

ARCH    := -march=armv6k -mtune=mpcore -mfloat-abi=hard -mtp=soft

# The DS code is old (implicit int, K&R leftovers): deliberately -std=gnu11 and
# relax strict errors so that gcc 16 accepts it.
CFLAGS  := -g -Wall -O2 -mword-relocations -ffunction-sections -fcommon \
           -std=gnu11 -Wno-unused-function -Wno-unused-variable \
           -Wno-format -Wno-pointer-sign -Wno-int-conversion \
           -Wno-implicit-int -Wno-implicit-function-declaration \
           -Wno-incompatible-pointer-types -Wno-return-mismatch \
           -Wno-old-style-definition \
           $(ARCH)

CFLAGS  += $(INCLUDE) -D__3DS__ -DDOOM64_3DS -DPORT_VERSION=\"$(APP_VERSION)\" $(EXTRA_CFLAGS)

CXXFLAGS := $(CFLAGS) -fno-rtti -fno-exceptions -std=gnu++17
ASFLAGS  := -g $(ARCH)
LDFLAGS   = -specs=3dsx.specs -g $(ARCH) -Wl,-Map,$(notdir $*.map)

LIBS    := -lcitro3d -lctru -lm
LIBDIRS := $(PORTLIBS) $(CTRULIB)

#---------------------------------------------------------------------------------
ifneq ($(BUILD),$(notdir $(CURDIR)))
#---------------------------------------------------------------------------------

export OUTPUT   := $(CURDIR)/$(TARGET)
export TOPDIR   := $(CURDIR)

export VPATH    := $(foreach dir,$(SOURCES),$(CURDIR)/$(dir)) \
                   $(foreach dir,$(SHADERS),$(CURDIR)/$(dir))

export DEPSDIR  := $(CURDIR)/$(BUILD)

CFILES    := $(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.c)))
SFILES    := $(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.s)))
PICAFILES := $(foreach dir,$(SHADERS),$(notdir $(wildcard $(dir)/*.v.pica)))

export LD := $(CC)

export OFILES_BIN     := $(PICAFILES:.v.pica=.shbin.o)
export OFILES_SOURCES := $(CFILES:.c=.o) $(SFILES:.s=.o)
export OFILES         := $(OFILES_BIN) $(OFILES_SOURCES)
export HFILES         := $(PICAFILES:.v.pica=_shbin.h)

export INCLUDE := $(foreach dir,$(INCLUDES),-I$(CURDIR)/$(dir)) \
                  $(foreach dir,$(LIBDIRS),-I$(dir)/include) \
                  -I$(CURDIR)/$(BUILD)

export LIBPATHS := $(foreach dir,$(LIBDIRS),-L$(dir)/lib)

ifeq ($(strip $(APP_ICON)),)
    export APP_ICON := $(DEVKITPRO)/libctru/default_icon.png
endif

export _3DSXDEPS := $(if $(NO_SMDH),,$(OUTPUT).smdh)

# embed the SMDH (icon, title) in the 3DSX, so the Homebrew Launcher shows it without a separate .smdh file
ifeq ($(strip $(NO_SMDH)),)
    export _3DSXFLAGS += --smdh=$(OUTPUT).smdh
endif

.PHONY: all clean

all: $(BUILD)
	@$(MAKE) --no-print-directory -C $(BUILD) -f $(CURDIR)/Makefile

$(BUILD):
	@mkdir -p $@

clean:
	@echo clean ...
	@rm -fr $(BUILD) $(TARGET).3dsx $(OUTPUT).smdh $(TARGET).elf

#---------------------------------------------------------------------------------
else

DEPENDS := $(OFILES:.o=.d)

$(OUTPUT).3dsx : $(OUTPUT).elf $(_3DSXDEPS)

$(OFILES_SOURCES) : $(HFILES)

$(OUTPUT).elf : $(OFILES)

%.shbin.o %_shbin.h : %.shbin
	@echo $(notdir $<)
	@$(bin2o)

-include $(DEPENDS)

#---------------------------------------------------------------------------------
endif
