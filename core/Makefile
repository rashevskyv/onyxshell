#---------------------------------------------------------------------------------
# onyxcore — сам HOME-процес (на місці qlaunch) разом із меню: меню — потік цього процесу (source/), ядро — core/source.
# Шрифти, значки й шейдери меню — у romfs onyxshell.nro (збирає Makefile у корені).
# atmosphere/contents/0100000000001000/exefs.nsp. Збірка: make -> onyxcore.nsp
#---------------------------------------------------------------------------------
.SUFFIXES:
ifeq ($(strip $(DEVKITPRO)),)
$(error "Please set DEVKITPRO in your environment. export DEVKITPRO=<path to>/devkitpro")
endif
TOPDIR ?= $(CURDIR)
include $(DEVKITPRO)/libnx/switch_rules

TARGET		:=	onyxcore
BUILD		:=	build
SOURCES		:=	source ../source ../source/nanovg ../source/dk ../source/dk/framework
DATA		:=
INCLUDES	:=	include
CONFIG_JSON	:=	onyxcore.json

ARCH	:=	-march=armv8-a+crc+crypto -mtune=cortex-a57 -mtp=soft -fPIE
CFLAGS	:=	-g -Wall -O2 -ffunction-sections $(ARCH) $(INCLUDE) -D__SWITCH__ -I$(PORTLIBS)/include/SDL2 -I$(TOPDIR)/../source -D_GNU_SOURCE=1
ASFLAGS	:=	-g $(ARCH)
LDFLAGS	=	-specs=$(DEVKITPRO)/libnx/switch.specs -g $(ARCH) -Wl,-Map,$(notdir $*.map) -Wl,--gc-sections -Wl,--wrap=appletHolderJoin -Wl,--wrap=appletHolderCheckFinished -Wl,--wrap=appletCreateLibraryApplet -Wl,--wrap=appletHolderClose
# Графіка меню — deko3d (source/gfx.cpp), NanoVG малює через порт у source/dk; SDL2 — лише розпаковка картинок (SDL2_image)
LIBS	:=	-lSDL2_image -lpng16 -ljpeg -lturbojpeg -lwebpdemux -lwebp -lSDL2 -ldeko3d -lminizip -lz -lstdc++ -lnx -lm
CXXFLAGS	:=	$(CFLAGS) -std=gnu++20 -fno-rtti -fno-exceptions
LIBDIRS	:=	$(PORTLIBS) $(LIBNX)

FWD_PYTHON ?= $(firstword $(shell command -v python3 python py 2>/dev/null) $(wildcard /c/Users/*/AppData/Local/Programs/Python/Python3*/python.exe))

ifneq ($(BUILD),$(notdir $(CURDIR)))
export OUTPUT	:=	$(CURDIR)/$(TARGET)
export TOPDIR	:=	$(CURDIR)
export VPATH	:=	$(foreach dir,$(SOURCES),$(CURDIR)/$(dir))
export DEPSDIR	:=	$(CURDIR)/$(BUILD)
CFILES		:=	$(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.c)))
CPPFILES	:=	$(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.cpp)))
SFILES		:=	$(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.s)))
export LD	:=	$(CC)
export OFILES	:=	$(CFILES:.c=.o) $(CPPFILES:.cpp=.o) $(SFILES:.s=.o)
export LD	:=	$(CXX)
export INCLUDE	:=	$(foreach dir,$(LIBDIRS),-I$(dir)/include) -I$(CURDIR)/$(BUILD)
export LIBPATHS	:=	$(foreach dir,$(LIBDIRS),-L$(dir)/lib)
export APP_JSON	:=	$(TOPDIR)/$(CONFIG_JSON)
.PHONY: $(BUILD) clean all
all: $(BUILD)
$(BUILD):
	@[ -d $@ ] || mkdir -p $@
	@"$(FWD_PYTHON)" ../tools/i18n.py
	@$(MAKE) --no-print-directory -C $(BUILD) -f $(CURDIR)/Makefile
clean:
	@rm -fr $(BUILD) $(TARGET).nsp $(TARGET).nso $(TARGET).npdm $(TARGET).elf
else
DEPENDS	:=	$(OFILES:.o=.d)
all	:	$(OUTPUT).nsp
$(OUTPUT).nsp	:	$(OUTPUT).nso $(OUTPUT).npdm
$(OUTPUT).nso	:	$(OUTPUT).elf
$(OUTPUT).elf	:	$(OFILES)
-include $(DEPENDS)
endif
