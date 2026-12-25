#---------------------------------------------------------------------------------
# Doom 64 for the Nintendo 3DS (port of Doom 64 DS)
# Build:  make        (requires devkitARM, libctru, citro3d, bannertool, makerom)
#         builds doom64.3dsx (Homebrew Launcher) and doom64.cia (HOME Menu)
# note: makerom 0.19.0 drops the minor number (Project_CTR issue #169), 0.18.4 works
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
APP_VERSION     := 1.0.1
APP_DESCRIPTION := Doom 64 3DS v$(APP_VERSION)
APP_AUTHOR      := svkaiser, Computer_Freak_2004, Claude
APP_ICON        := $(TOPDIR)/assets/icon.png

# CIA: banner (256x128 image, short sound) and makerom description
BANNER_IMAGE    := $(TOPDIR)/assets/banner.png
BANNER_AUDIO    := $(TOPDIR)/assets/banner.wav
CIA_RSF         := $(TOPDIR)/assets/doom64.rsf

ARCH    := -march=armv6k -mtune=mpcore -mfloat-abi=hard -mtp=soft

# All warnings are on, with two exceptions:
# - unused parameters: many functions share a fixed signature (e.g. the weapon actions)
# - a case without break that falls through into the next case (used on purpose)
CFLAGS  := -g -Wall -Wextra -Wno-unused-parameter -Wno-implicit-fallthrough -O2 -mword-relocations \
           -ffunction-sections -fcommon -std=gnu11 $(ARCH)

CFLAGS  += $(INCLUDE) -D__3DS__ -DDOOM64_3DS -DPORT_VERSION=\"$(APP_VERSION)\" $(EXTRA_CFLAGS)

# No absolute paths of the build machine in the binary (file names in asserts and debug info)
CFLAGS  += -ffile-prefix-map=$(TOPDIR)=.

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
	@rm -fr $(BUILD) $(TARGET).3dsx $(OUTPUT).smdh $(TARGET).elf $(TARGET).cia $(TARGET).bnr

#---------------------------------------------------------------------------------
else

DEPENDS := $(OFILES:.o=.d)

# title version of the CIA (FBI shows it as major.minor.micro): 1.0 -> major 1, minor 0;
# makerom takes it as one number: major in bits 10-15, minor in bits 4-9, micro in bits 0-3
VERSION_MAJOR := $(word 1,$(subst ., ,$(APP_VERSION)))
VERSION_MINOR := $(word 2,$(subst ., ,$(APP_VERSION)))
# CIA version from APP_VERSION (major.minor.patch): major<<10 | minor<<4 | patch, 1.0.1 = 1025
CIA_VERSION := $(shell v="$(APP_VERSION).0"; IFS=.; set -- $$v; echo $$(( ($$1<<10) | ($$2<<4) | $$3 )))

.PHONY: binaries

binaries: $(OUTPUT).3dsx $(OUTPUT).cia

$(OUTPUT).3dsx : $(OUTPUT).elf $(_3DSXDEPS)

$(OUTPUT).bnr : $(BANNER_IMAGE) $(BANNER_AUDIO)
	@bannertool makebanner -i $(BANNER_IMAGE) -a $(BANNER_AUDIO) -o $@
	@echo built ... $(notdir $@)

# also rebuilt when the Makefile changes (version number)
$(OUTPUT).cia : $(OUTPUT).elf $(OUTPUT).smdh $(OUTPUT).bnr $(CIA_RSF) $(MAKEFILE_LIST)
	@makerom -f cia -o $@ -target t -exefslogo -rsf $(CIA_RSF) -elf $(OUTPUT).elf \
		-icon $(OUTPUT).smdh -banner $(OUTPUT).bnr -ver $(CIA_VERSION)
	@echo built ... $(notdir $@) "(version $(APP_VERSION) = $(CIA_VERSION))"

$(OFILES_SOURCES) : $(HFILES)

$(OUTPUT).elf : $(OFILES)

%.shbin.o %_shbin.h : %.shbin
	@echo $(notdir $<)
	@$(bin2o)

-include $(DEPENDS)

#---------------------------------------------------------------------------------
endif
