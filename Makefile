#---------------------------------------------------------------------------
# Hearthlight: a screen-color app for Nintendo Switch 2 homebrew.
#
# Needs devkitPro's toolchain with libounce (Switch 2):
#   export DEVKITPRO=/opt/devkitpro
#   make            -> Hearthlight.nro
#   make -f Makefile.host test   (on a desktop) runs the app's self-tests
TARGET		:=	Hearthlight
BUILD		:=	build
SOURCES		:=	src/core src/gfx src/ui src/platform
DATA		:=
INCLUDES	:=	src
APP_TITLE	:=	Hearthlight
APP_AUTHOR	:=	appleforever11
APP_VERSION	:=	0.1.0
ICON		:=	assets/icon.jpg

ARCH	:=	$(SWITCH2_CPU) -mtp=soft -fPIE

CFLAGS	:=	-g -Wall -O2 -ffunction-sections $(ARCH) $(INCLUDE) -D__SWITCH__
CXXFLAGS	:=	$(CFLAGS) -fno-exceptions -fno-rtti -std=gnu++20
export LD	:=	$(CXX)
ASFLAGS	:=	-g $(ARCH)
LDFLAGS	=	-specs=$(LIBNX)/switch.specs -g $(ARCH) -Wl,-Map,$(notdir $*.map)

LIBS	:=	-lnx

#---------------------------------------------------------------------------
ifeq ($(strip $(DEVKITPRO)),)
$(error "Please set DEVKITPRO in your environment. export DEVKITPRO=<path to>devkitPro")
endif

TOPDIR ?= $(CURDIR)
include $(DEVKITPRO)/libounce/switch2_rules

#---------------------------------------------------------------------------
ifneq ($(notdir $(BUILD)),$(notdir $(CURDIR)))
export OUTPUT	:=	$(CURDIR)/$(TARGET)
export TOPDIR	:=	$(CURDIR)
export VPATH	:=	$(foreach dir,$(SOURCES),$(CURDIR)/$(dir)) $(foreach dir,$(DATA),$(CURDIR)/$(dir))
export DEPSDIR	:=	$(CURDIR)/$(BUILD)

CFILES		:=	$(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.c)))
CPPFILES	:=	$(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.cpp)))
SFILES		:=	$(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.s)))
BINFILES	:=	$(foreach dir,$(DATA),$(notdir $(wildcard $(dir)/*.*)))

export OFILES_SOURCES := $(CPPFILES:.cpp=.o) $(CFILES:.c=.o) $(SFILES:.s=.o)
export OFILES := $(OFILES_SOURCES)
export HFILES := $(foreach dir,$(DATA),$(notdir $(wildcard $(dir)/*.h)))
export INCLUDE	:= $(foreach dir,$(INCLUDES),-I$(CURDIR)/$(dir)) -I$(LIBNX)/include -I$(CURDIR)/$(BUILD)
export LIBPATHS	:= -L$(LIBNX)/lib

ifneq ($(strip $(ICON)),)
	export APP_ICON := $(TOPDIR)/$(ICON)
endif
ifeq ($(strip $(NO_ICON)),)
	export NROFLAGS += --icon=$(APP_ICON)
endif
ifeq ($(strip $(NO_NACP)),)
	export NROFLAGS += --nacp=$(CURDIR)/$(TARGET).nacp
endif
ifneq ($(APP_TITLE),)
	export NACPFLAGS += --title="$(APP_TITLE)"
endif
ifneq ($(APP_AUTHOR),)
	export NACPFLAGS += --author="$(APP_AUTHOR)"
endif
ifneq ($(APP_VERSION),)
	export NACPFLAGS += --version="$(APP_VERSION)"
endif

.PHONY: $(BUILD) clean all

all: $(BUILD)

$(BUILD):
	@[ -d $@ ] || mkdir -p $@
	@$(MAKE) --no-print-directory -C $(BUILD) -f $(CURDIR)/Makefile

clean:
	@echo clean ...
	@rm -fr $(BUILD) $(TARGET).nro $(TARGET).nacp $(TARGET).elf $(TARGET).lst

else
DEPENDS	:=	$(OFILES:.o=.d)

all	:	$(OUTPUT).nro

$(OUTPUT).nro	:	$(OUTPUT).elf $(OUTPUT).nacp
$(OUTPUT).elf	:	$(OFILES)

-include $(DEPENDS)
endif
#---------------------------------------------------------------------------
