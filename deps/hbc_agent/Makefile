# libhbcagent.a for WiiStation: the Homebrew Channel's in-app agent (sdk/hbc_agent/hbc_agent.h), from
# hbc-reborn commit 7179140 (HBC 1.16.11, hbc_agent 1.1.6), built against the same libogc as the rest
# of WiiStation (libogc v3 by default since 5.13.0, libogc2 with LIBOGC=2). The files are
# hbc-reborn's, unchanged, in its own layout: sdk/hbc_agent, sdk/hbc_netlog, sdk/wiispk (the
# overlay's Find), channel/channelapp/source (HBC's file, transfer, TCP and discovery code) and
# channel/channelapp/config.h. The agent tells libogc v3 from libogc2 itself (ogc_flavor.h), and its
# crash hook is an assembly entry (ogc_exc.S) as libogc2's exception table needs. With no
# title_id.h, config.h takes HBC's default title ID (OHBC), so WiiStation adds no file of its own.
# This Makefile is WiiStation's: hbc-reborn's sdk/hbc_agent/Makefile writes the library next to its
# sources; this one writes lib/libhbcagent.a, which src/wii/Makefile_Wii_common.mk links.
# To update: copy the same files from a newer hbc-reborn commit (git show <rev>:<path> or git
# archive, not its working tree), add to SRC any new source its sdk/hbc_agent/Makefile names, build.
#
#   scripts/build.sh builds it (top Makefile); by hand, libogc2:
#   make -C deps/hbc_agent LIBOGC=2 DEVKITPRO=/c/devkitPro DEVKITPPC=/c/devkitPro/devkitPPC-r41-2

ifeq ($(strip $(DEVKITPPC)),)
$(error "Set DEVKITPPC in your environment.")
endif

PREFIX = $(DEVKITPPC)/bin/powerpc-eabi-
CC = $(PREFIX)gcc
AR = $(PREFIX)ar

AGENT = sdk/hbc_agent
HBC_SRC = channel/channelapp/source
BUILD = build

# libogc: LIBOGC=3 (exported by scripts/build.sh; the default) builds against devkitPro's libogc v3
# headers (ogc_flavor.h then sets AGENT_TUXEDO). LIBOGC=2 is libogc2.
LIBOGC ?= 3
ifeq ($(LIBOGC),3)
OGC_INC = $(DEVKITPRO)/libogc/include
ifeq ($(wildcard $(OGC_INC)/tuxedo/ppc/exception.h),)
$(error libogc v3 headers not found under $(OGC_INC) (LIBOGC=3))
endif
else
OGC_INC = $(DEVKITPRO)/libogc2/include
endif

CFLAGS = -DGEKKO -mrvl -mcpu=750 -meabi -mhard-float -O2 -Wall \
	-DDEVSTREAM_SLOTS=2 -DDEVSTREAM_WORKER_STACK=16384 \
	-I$(HBC_SRC) -Isdk -I$(AGENT) \
	-I$(OGC_INC) -I$(DEVKITPRO)/portlibs/ppc/include

SRC = $(AGENT)/agent.c $(AGENT)/safety.c $(AGENT)/way_out.c $(AGENT)/sysmenu.c $(AGENT)/alloc_wrap.c $(AGENT)/info.c \
	$(AGENT)/portable.c $(AGENT)/ogc_exc.S $(AGENT)/overlay.c $(AGENT)/ov_ui.c $(AGENT)/ov_draw.c \
	sdk/wiispk/wiispk.c \
	$(HBC_SRC)/devfile.c $(HBC_SRC)/devstream.c $(HBC_SRC)/tcp.c $(HBC_SRC)/discover.c $(HBC_SRC)/zmem.c
OBJ = $(addprefix $(BUILD)/,$(notdir $(patsubst %.S,%.o,$(SRC:.c=.o))))
HDR = sdk/hbc_netlog/hbc_netlog.h $(wildcard $(HBC_SRC)/*.h) $(wildcard $(AGENT)/*.h) \
	sdk/wiispk/wiispk.h channel/channelapp/config.h

lib/libhbcagent.a: $(OBJ) | lib
	rm -f $@
	$(AR) rcs $@ $^

$(BUILD)/%.o: $(AGENT)/%.c $(HDR) | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/%.o: $(AGENT)/%.S $(AGENT)/ogc_flavor.h | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/%.o: sdk/wiispk/%.c $(HDR) | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/%.o: $(HBC_SRC)/%.c $(HDR) | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD) lib:
	mkdir -p $@

clean:
	rm -rf $(BUILD) lib
