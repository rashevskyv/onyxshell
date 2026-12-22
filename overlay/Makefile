#---------------------------------------------------------------------------------
# onyxoverlay — центр керування поверх гри: фонова служба (sysmodule), стартує разом із консоллю.
# Ultrahand / Tesla не потрібні й не зачіпаються. Збірка: make -> onyxoverlay.nsp
# (кладеться в sdmc:/atmosphere/contents/420000000000F1A0/exefs.nsp + flags/boot2.flag)
#---------------------------------------------------------------------------------
.SUFFIXES:
ifeq ($(strip $(DEVKITPRO)),)
$(error "Please set DEVKITPRO in your environment. export DEVKITPRO=<path to>/devkitpro")
endif
TOPDIR ?= $(CURDIR)
include $(DEVKITPRO)/libnx/switch_rules

TARGET		:=	onyxoverlay
# Python для допоміжних скриптів збірки: з PATH, а на Windows без нього — звичайне встановлення python.org
FWD_PYTHON ?= $(firstword $(shell command -v python3 python py 2>/dev/null) $(wildcard /c/Users/*/AppData/Local/Programs/Python/Python3*/python.exe))
CONFIG_JSON	:=	onyxoverlay.json
BUILD		:=	build
SOURCES		:=	source
DATA		:=	data
INCLUDES	:=	include
APP_TITLE	:=	onyxshell
APP_AUTHOR	:=	onyxshell
APP_VERSION	:=	1.0.0
NO_ICON		:=	1

ARCH	:=	-march=armv8-a+crc+crypto -mtune=cortex-a57 -mtp=soft -fPIE
CFLAGS	:=	-g -Wall -O2 -ffunction-sections $(ARCH) $(INCLUDE) -D__SWITCH__ -I$(TOPDIR)/../source/nanovg
CXXFLAGS	:= $(CFLAGS) -std=gnu++20 -fno-rtti -fno-exceptions
ASFLAGS	:=	-g $(ARCH)
LDFLAGS	=	-specs=$(DEVKITPRO)/libnx/switch.specs -g $(ARCH) -Wl,-Map,$(notdir $*.map)
LIBS	:=	-lmpg123 -lnx -lm
LIBDIRS	:=	$(PORTLIBS) $(LIBNX)

ifneq ($(BUILD),$(notdir $(CURDIR)))
export OUTPUT	:=	$(CURDIR)/$(TARGET)
export TOPDIR	:=	$(CURDIR)
export VPATH	:=	$(foreach dir,$(SOURCES),$(CURDIR)/$(dir)) $(foreach dir,$(DATA),$(CURDIR)/$(dir))
export DEPSDIR	:=	$(CURDIR)/$(BUILD)
CFILES		:=	$(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.c)))
CPPFILES	:=	$(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.cpp)))
BINFILES	:=	$(foreach dir,$(DATA),$(notdir $(wildcard $(dir)/*.ttf)))
export LD	:=	$(CXX)
export OFILES_BIN	:=	$(addsuffix .o,$(BINFILES))
export OFILES_SRC	:=	$(CPPFILES:.cpp=.o) $(CFILES:.c=.o)
export OFILES	:=	$(OFILES_BIN) $(OFILES_SRC)
export HFILES_BIN	:=	$(addsuffix .h,$(subst .,_,$(BINFILES)))
export INCLUDE	:=	$(foreach dir,$(LIBDIRS),-I$(dir)/include) -I$(CURDIR)/$(BUILD)
export LIBPATHS	:=	$(foreach dir,$(LIBDIRS),-L$(dir)/lib)
export APP_JSON	:=	$(TOPDIR)/$(CONFIG_JSON)
.PHONY: $(BUILD) clean all
all: $(BUILD)
$(BUILD):
	@[ -d $@ ] || mkdir -p $@
	@"$(FWD_PYTHON)" player_svg.py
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
$(OFILES_SRC)	:	$(HFILES_BIN)
%.ttf.o %_ttf.h :	%.ttf
	@echo $(notdir $<)
	@$(bin2o)
-include $(DEPENDS)
endif
