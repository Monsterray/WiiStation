#---------------------------------------------------------------------------------
# The Wii build, shared by Makefile_Wii (debug) and Makefile_Wii_Release. Each of them sets,
# then includes this file:
#   WS_MAKEFILE      its own name (the inner make runs it again in the object folder)
#   WS_TARGET        the DOL's name without the _ogc2 suffix; WS_BUILD_DIR its object folder
#   WS_TYPE_CFLAGS   the build type's defines, at the end of CFLAGS
#   WS_TYPE_LDFLAGS  extra link flags (the debug build's IOS wraps)
#   WS_OPENGX_LIB    opengx_prof (the debug build's probes) or opengx
#   LIGHTREC_LIB     lightrecWithLog or lightrecNoLog
#   WS_TYPE_LIBS     libraries after all the others
#---------------------------------------------------------------------------------
# Clear the implicit built in rules
#---------------------------------------------------------------------------------
.SUFFIXES:
#---------------------------------------------------------------------------------
ifeq ($(strip $(DEVKITPPC)),)
$(error "Please set DEVKITPPC in your environment. export DEVKITPPC=<path to>devkitPPC")
endif

# LIBOGC selects the toolchain pair (scripts/build.sh exports it):
#   3 (default)  libogc v3 + devkitPPC r50 (5.13.0). Its wii_rules (devkitPPC's own) points
#                LIBOGC_INC/LIBOGC_LIB at $(DEVKITPRO)/libogc; the dependency archives come
#                from build_ogc3/deps (see top Makefile).
#   2            libogc2 + devkitPPC r41-2, the prebuilt libraries in deps/. Outputs get an
#                _ogc2 suffix (kept building for one release, then removed).
LIBOGC ?= 3
ifeq ($(LIBOGC),3)
include $(DEVKITPPC)/wii_rules
OGC_SUFFIX		:=
DEPS_FROM_GC	:= ../../build_ogc3/deps
DEPS_FROM_BUILD	:= ../../build_ogc3/deps
BUNDLED_ROOT	:= ../../build_ogc3/deps
EXTRA_INCLUDES	:= ../../deps/ext/include ../../deps/wiidrc/include
EXTRA_LIBPATHS	:= -L../../deps/ext/lib -L../../deps/wiidrc/lib
CSTD		:= -std=gnu17
CXXSTD		:= -std=gnu++17
# devkitPPC r50's bin2o (base_rules) runs bin2s -H, which writes a C header with the sizes as
# static constants and no _size symbol in the object, so en_lang_size, En_dat_size and the
# other sizes never link. This is r41-2's rule, which the code was written against: the
# object gets name, name_end and name_size (bin2s without -H), plus the same header.
define bin2o
	bin2s -a 32 $< | $(AS) -o $(@)
	echo "extern const u8" `(echo $(<F) | sed -e 's/^\([0-9]\)/_\1/' -e 's/[^A-Za-z0-9_]/_/g')`"_end[];" > `(echo $(<F) | tr . _)`.h
	echo "extern const u8" `(echo $(<F) | sed -e 's/^\([0-9]\)/_\1/' -e 's/[^A-Za-z0-9_]/_/g')`"[];" >> `(echo $(<F) | tr . _)`.h
	echo "extern const u32" `(echo $(<F) | sed -e 's/^\([0-9]\)/_\1/' -e 's/[^A-Za-z0-9_]/_/g')`_size";" >> `(echo $(<F) | tr . _)`.h
endef
else
include $(DEVKITPRO)/libogc2/wii_rules
OGC_SUFFIX		:= _ogc2
DEPS_FROM_GC	:= ../../deps
DEPS_FROM_BUILD	:= ../../deps
BUNDLED_ROOT	:= ../../deps
EXTRA_INCLUDES	:=
EXTRA_LIBPATHS	:=
CSTD		:=
CXXSTD		:=
endif

#---------------------------------------------------------------------------------
# GPU Plugin (GX or Soft)
# For example, run "make GPU=GX" for GX
#---------------------------------------------------------------------------------
GPU = Soft

#---------------------------------------------------------------------------------
# TARGET is the name of the output
# BUILD is the directory where object files & intermediate files will be placed
# SOURCES is a list of directories containing source code
# INCLUDES is a list of directories containing extra header files
#---------------------------------------------------------------------------------
TARGET		:=	$(WS_TARGET)$(OGC_SUFFIX)
BUILD		:=	$(WS_BUILD_DIR)$(OGC_SUFFIX)
# Relative to this folder (src/wii); Docs/reference/SOURCE_LAYOUT.md says what lives where. The card's
# lang/ and fonts/ folders (release/sd) are here for the files built into the DOL: every .lang,
# and En.dat only (FONTFILES below).
SOURCES		:=	../../release/sd/wiistation/lang ../../release/sd/wiistation/fonts \
                ./HidController/ . ./gc_input/ ../ui/libgui/ ../ui/menu/ ./fileBrowser/ \
                ../core ../features/achievements ../features/disc ../features/players ../features/cover_art \
                ../features/cheats \
                ../plugins/gpu/gles/ ../plugins/gpu/lib/ ../plugins/gpu/soft/ \
				../ui/i18n ../plugins/dfsound/ ./vm ../core/ppc

# Pinned rcheevos: the runtime for the local engine; the client, its API and the PS1 hash for
# Official mode (achievements_official.c; the HTTPS transport is src/wii/ra_transport.c).
SOURCES += ../../deps/rcheevos/src/runtime ../../deps/rcheevos/src/util
SOURCES += ../../deps/rcheevos/src/client ../../deps/rcheevos/src/api ../../deps/rcheevos/src/hash
# hbc-reborn's Mii SDK (public domain; mii 2.1.0, drawing 2.6.0, hbc-reborn 7179140): the Miis as players (src/features/players/players.c)
SOURCES += ../../deps/mii

DATA		:=	data

INCLUDES	:=	$(DEPS_FROM_GC)/libsmb2/include $(EXTRA_INCLUDES)   # libsmb2: its headers include <smb2/...>
INCLUDES += ../../deps/rcheevos/include

#---------------------------------------------------------------------------------
# options for code generation
#---------------------------------------------------------------------------------

# Default build is fully quiet (-w). Pass WARN=1 (e.g. `make WARN=1` or
# `scripts/build.sh debug-warn` or `release-warn`) to build with -Wall -Wextra instead, e.g.
# when auditing the codebase for real bugs rather than legacy-C style noise
# (unused parameters in plugin callbacks, sign-compare, etc. dominate the
# output at that level -- see git history for the pass that got the count
# down from over 5000 to under 1000 on this target).
ifeq ($(WARN),1)
CWARNFLAGS := -Wall -Wextra
else
CWARNFLAGS := -w
endif

CFLAGS	= -flto -Ofast $(CWARNFLAGS) -Wno-stringop-truncation -Wno-strict-aliasing -Wno-misleading-indentation -fno-builtin-gettext -fpermissive $(MACHDEP) $(INCLUDE) $(CSTD) -DUSE_LIBCHDR -D__GAMECUBE__ -DWII -DHW_RVL -D__ppc__ -D__BIG_ENDIAN__ -D__powerpc__ -DCPU_IS_BIG_ENDIAN=1 -DWORDS_BIGENDIAN=1 -DPACKAGE_VERSION=\"1.3.2\" -DHAVE_LROUND \
		  -D__GX__ \
		  -D_GNU_SOURCE $(WS_TYPE_CFLAGS)

# -Wno-register is C++-only (register was removed in C++17; plain C still
# allows it) -- GCC's driver warns and ignores it if passed for a .c file,
# so it's appended here rather than baked into the shared CFLAGS above.
CXXFLAGS	=	$(CFLAGS) $(CXXSTD) -Wno-register

# -Wa,-I: the .incbin paths of the menu's pictures are relative to src/ui (WS_SRC, set below)
ASFLAGS = -DHW_RVL -Wa,-I$(WS_SRC)/ui

# libwupc hooks the Wiimote pairing call: wiiuse_register in libogc2, wiiuse_accept in v3
ifeq ($(LIBOGC),3)
WRAP_WIIUSE := wiiuse_accept
else
WRAP_WIIUSE := wiiuse_register
endif
# v3 only: VIDEO_GetRetraceCount is built on these two wraps (ogc_compat.c).
ifeq ($(LIBOGC),3)
WRAP_VIDEO := ,-wrap,VIDEO_Init,-wrap,VIDEO_SetPostRetraceCallback
else
WRAP_VIDEO :=
endif
# v3 only: WPAD_ControlLed needs the wiimote_t of a channel, which wpad_leds.c records from
# wiiuse_set_leds calls (libwiiuse keeps its table static). wpad_queue.c puts all six command
# queues in MEM2: libogc 3.1's 64 KiB kernel heap has room for three (Wii Remote 4, Balance
# Board: issue #40). Twin of hbc-reborn's channel/channelapp/source/wpadqueue.c.
ifeq ($(LIBOGC),3)
WRAP_WPAD := ,-wrap,wiiuse_set_leds,-wrap,wiiuse_init_cmd_queue
else
WRAP_WPAD :=
endif
LDFLAGS	=	-g $(MACHDEP) -Wl,-Map,$(notdir $@).map,-wrap,$(WRAP_WIIUSE),-wrap,c_default_exceptionhandler$(WRAP_VIDEO)$(WRAP_WPAD) \
		$(WS_TYPE_LDFLAGS)

#---------------------------------------------------------------------------------
# any extra libraries we wish to link with the project
#---------------------------------------------------------------------------------
# v3: -l$(WS_OPENGX_LIB) goes ahead of -lSDL. gpuPlugin.o's ogx_initialize would otherwise be satisfied by
# SDL_ogc_video.o's weak stub, pulling that member in and clashing with ours on vmode/xfb.
# Official mode's HTTPS stack (Mbed TLS + curl, scripts/build-ra-https.sh): linked when it is in
# build_ogc3/deps/ra_https, and src/wii/ra_transport.c is built with RA_HTTPS; without it the
# transport fails every request and the game runs on. Exported: the inner make runs elsewhere.
ifeq ($(LIBOGC),3)
RA_HTTPS_DIR ?= $(CURDIR)/../../build_ogc3/deps/ra_https
export RA_HTTPS_DIR
endif
ifdef WS_REQUIRE_RA_HTTPS
ifeq ($(wildcard $(RA_HTTPS_DIR)/lib/libcurl.a),)
ifndef ALLOW_STUB_TRANSPORT
$(error $(RA_HTTPS_DIR) is missing: a release without the HTTPS stack cannot log in to Official mode. Run scripts/build-ra-https.sh first (see SETUP.md), or pass ALLOW_STUB_TRANSPORT=1)
endif
endif
endif
ifneq ($(wildcard $(RA_HTTPS_DIR)/lib/libcurl.a),)
RA_HTTPS_LIBS := -lcurl -lwssocpoll -lmbedtls -lmbedx509 -lmbedcrypto
RA_HTTPS_PATH := -L$(RA_HTTPS_DIR)/lib
RA_HTTPS_FLAGS := -DRA_HTTPS -I$(RA_HTTPS_DIR)/include
endif
LIBS	:=	$(if $(filter 3,$(LIBOGC)),-l$(WS_OPENGX_LIB)) -lhbcagent $(RA_HTTPS_LIBS) -lsmb2 -ldi -lm -laesnd -lSDL -lfat -ldb -lwiiuse -lwupc -lwiidrc -lbte -logc -lpng16 -lz -lwiikeyboard -l$(LIGHTREC_LIB) -llightning -llzma -lzstd -lzlibstatic -lchdr -l$(WS_OPENGX_LIB) $(WS_TYPE_LIBS)

#---------------------------------------------------------------------------------
# list of directories containing libraries, this must be the top level containing
# include and lib
#---------------------------------------------------------------------------------
ifeq ($(LIBOGC),3)
LIBDIRS	:= $(PORTLIBS)
else
# libogc2: portlibs/ppc only. portlibs/wii holds libogc v3 builds (wii-sdl, wii-opengx) that
# must never reach this link: -lSDL would find v3's SDL before libogc2's.
LIBDIRS	:= $(PORTLIBS_PATH)/ppc
endif

#---------------------------------------------------------------------------------
# no real need to edit anything past this point unless you need to add additional
# rules for different file extensions
#---------------------------------------------------------------------------------
ifneq ($(BUILD),$(notdir $(CURDIR)))
#---------------------------------------------------------------------------------

# The objects (WS_BUILD/BUILD) and the DOL go to build/ at the top of the repository, which
# scripts/ws_paths.sh and ws_paths.py name for the scripts. Absolute and exported: the inner make
# runs in the object folder.
export WS_SRC	:=	$(abspath $(CURDIR)/..)
export WS_BUILD	:=	$(abspath $(CURDIR)/../../build)
export OUTPUT	:=	$(WS_BUILD)/$(TARGET)

export VPATH	:=	$(foreach dir,$(SOURCES),$(CURDIR)/$(dir)) \
					$(foreach dir,$(DATA),$(CURDIR)/$(dir))

export DEPSDIR	:=	$(WS_BUILD)/$(BUILD)

#---------------------------------------------------------------------------------
# automatically build a list of object files for our project
#---------------------------------------------------------------------------------
LANGFILES	:=	$(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.lang)))
FONTFILES	:=	En.dat   # the built-in menu font; the other fonts beside it are card files
CFILES		:=	$(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.c)))
ifneq ($(LIBOGC),3)
CFILES		:=	$(filter-out ogc_compat.c wpad_leds.c wpad_queue.c,$(CFILES))   # the libogc v3 shims: v3 only
endif
CPPFILES	:=	$(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.cpp)))
sFILES		:=	$(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.s)))
ifeq ($(LIBOGC),3)
sFILES	:=	$(filter-out dsihandler.s hprof_entry.s,$(sFILES))   # libogc v3: vm.c hooks DSI through PPCExcptCurPanicFn
endif
SFILES		:=	$(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.S)))
BINFILES	:=	$(foreach dir,$(DATA),$(notdir $(wildcard $(dir)/*.*)))

#---------------------------------------------------------------------------------
# use CXX for linking C++ projects, CC for standard C
#---------------------------------------------------------------------------------
ifeq ($(strip $(CPPFILES)),)
	export LD	:=	$(CC)
else
	export LD	:=	$(CXX)
endif

export OFILES	:=	$(addsuffix .o,$(BINFILES)) \
                    $(FONTFILES:.dat=.dat.o) \
                    $(LANGFILES:.lang=.lang.o) \
					$(CPPFILES:.cpp=.o) $(CFILES:.c=.o) \
					$(sFILES:.s=.o) $(SFILES:.S=.o) \
					$(if $(filter 3,$(LIBOGC)),wiisd_fix.o)

#---------------------------------------------------------------------------------
# build a list of include paths
#---------------------------------------------------------------------------------
export INCLUDE	:=	$(foreach dir,$(INCLUDES),-I$(CURDIR)/$(dir)) \
					$(foreach dir,$(LIBDIRS),-I$(dir)/include) \
					-I$(WS_BUILD)/$(BUILD) \
					-I$(LIBOGC_INC)

#---------------------------------------------------------------------------------
# build a list of library paths
#---------------------------------------------------------------------------------
# v3: our OpenGX (build_ogc3/deps/opengx) goes first. -lopengx resolves to the first
# libopengx.a on the path, and portlibs/wii's stock one has none of the glXxx/ogx_* extensions
# gc_gl.c defines, so the link left them undefined. libogc2 has no such archive on its path.
export LIBPATHS	:=	$(RA_HTTPS_PATH) $(if $(filter 3,$(LIBOGC)),-L$(DEPS_FROM_BUILD)/opengx/lib) \
					$(foreach dir,$(LIBDIRS),-L$(dir)/lib) \
					-L$(LIBOGC_LIB) \
					-L$(DEVKITPRO)/libogc/lib/wii, -L$(DEVKITPRO)/libfat/libogc/lib/wii \
					-L$(DEPS_FROM_BUILD)/lightrec/lib \
					-L$(DEPS_FROM_BUILD)/lightning/lib \
					-L$(DEPS_FROM_BUILD)/libchdr/deps/zstd-1.5.6/bin/lib \
					-L$(DEPS_FROM_BUILD)/libchdr/deps/lzma-19.00/lib \
					-L$(DEPS_FROM_BUILD)/libchdr/deps/zlib-1.3.1/bin/lib \
					-L$(DEPS_FROM_BUILD)/libchdr/lib \
					-L$(DEPS_FROM_BUILD)/hbc_agent/lib \
					-L$(DEPS_FROM_BUILD)/libsmb2/lib/wii \
					-L$(DEPS_FROM_BUILD)/opengx/lib $(EXTRA_LIBPATHS)

.PHONY: $(BUILD) clean

#---------------------------------------------------------------------------------
$(BUILD):
	@[ -d $(WS_BUILD)/$@ ] || mkdir -p $(WS_BUILD)/$@
	@$(MAKE) --no-print-directory -C $(WS_BUILD)/$(BUILD) -f $(CURDIR)/$(WS_MAKEFILE) -j4
	@echo creating ... $(notdir $(OUTPUT)).dol
	@$(DEVKITPRO)/tools/bin/elf2dol $(OUTPUT).elf $(OUTPUT).dol

#---------------------------------------------------------------------------------
clean:
	@echo clean ...
	@rm -fr $(WS_BUILD)/$(BUILD) $(OUTPUT).elf $(OUTPUT).dol

#---------------------------------------------------------------------------------
else

# rcheevos supports floating-point operands: preserve NaN/Inf semantics even
# though the emulator uses -Ofast. Keep LTO from inheriting the core's fast-math.
$(filter rc_%.o md5.o achievements.o,$(OFILES)): CFLAGS += -fno-fast-math -fno-lto
# rc_client with the PS1 disc hash only (no cartridge ROMs, zips or encrypted images)
ra_transport.o: CFLAGS += $(RA_HTTPS_FLAGS)
# rcheevos' allocations go to MEM2 (src/features/achievements/ws_rc_mem.c): MEM1 is the emulator's
$(filter rc_%.o aes.o,$(OFILES)): CFLAGS += -Dmalloc=ws_rc_malloc -Dcalloc=ws_rc_calloc -Drealloc=ws_rc_realloc -Dfree=ws_rc_free -Dstrdup=ws_rc_strdup
# The files that define -Wl,--wrap functions (__wrap_IOS_*, __wrap_wiiuse_set_leds and
# _init_cmd_queue, the VIDEO and exception wraps) are kept out of LTO: GCC's LTO and --wrap do not
# mix reliably. With them in, a few KB of unrelated code (5.17.0's clock learning) made the bench
# Wii's first SD ioctl never return at start-up, every time; Dolphin never showed it (2026-10-24,
# Docs/plans/PARKED_BUGS.md).
$(filter hb_probe.o ogc_compat.o wpad_leds.o wpad_queue.o ws_crash.o,$(OFILES)): CFLAGS += -fno-lto
$(filter rc_%.o aes.o achievements_official.o ra_transport.o,$(OFILES)): CFLAGS += -DRC_CLIENT_SUPPORTS_HASH -DRC_HASH_NO_ROM -DRC_HASH_NO_ZIP -DRC_HASH_NO_ENCRYPTED

DEPENDS	:=	$(OFILES:.o=.d)

#---------------------------------------------------------------------------------
# main targets
#---------------------------------------------------------------------------------
# the bundled libraries: a rebuilt one relinks the DOL (it did not: a libsmb2 fix was
# built and never linked in)
BUNDLED_LIBS := $(wildcard $(CURDIR)/$(BUNDLED_ROOT)/libsmb2/lib/wii/libsmb2.a $(CURDIR)/$(BUNDLED_ROOT)/hbc_agent/lib/libhbcagent.a)
$(OUTPUT).elf: $(OFILES) $(BUNDLED_LIBS)

# make compares times, not flags: an object built before the HTTPS stack existed stayed the stub
# (2026-11-20, roundA-C had no transport). The flags go in a stamp that is rewritten only when
# they change, and the object depends on it.
ra_https.flags: FORCE
	@echo '$(RA_HTTPS_FLAGS)' | cmp -s - $@ || echo '$(RA_HTTPS_FLAGS)' > $@
ra_transport.o: ra_https.flags
FORCE:

# the compiler's .d files do not name what .incbin pulls in: a changed picture or font was not linked (issue #33)
resources.o MenuResources.o: $(wildcard $(WS_SRC)/ui/libgui/resources/*)

# libogc's wiisd.o keeps its 64-byte SWITCHFUNC buffer (__sd0_functions) only 32-aligned. In a link
# where it lands across a 4 KB boundary (0x...fe0), the SD card's first data command is never
# answered and start-up hangs at "settings (SD/USB mount)" -- on the real Wii only, and only for
# that layout (release/6.0.0 eb43585a, 2026-11-10; the 5.17.0 hang of 2026-10-24 is likely the
# same). A copy of the object with the buffer 64-aligned goes ahead of libogc.a (after the .elf rule: the first rule here is the default goal), which then
# never supplies its own wiisd.o. libogc v3 only (libogc2 has its own, never reported).
wiisd_fix.o: $(DEVKITPRO)/libogc/lib/wii/libogc.a
	@echo wiisd_fix.o
	@$(AR) x $< wiisd.o && mv wiisd.o $@
	@$(OBJCOPY) --set-section-alignment .bss.__sd0_functions=64 $@

#---------------------------------------------------------------------------------
# This rule links in binary data with the .jpg extension
#---------------------------------------------------------------------------------
%.jpg.o	:	%.jpg
	@echo $(notdir $<)
	$(bin2o)

%.lang.o : %.lang
	@echo $(notdir $<)
	$(bin2o)

%.dat.o : %.dat
	@echo $(notdir $<)
	$(bin2o)

dsihandler.o:		./vm/dsihandler.s
		$(CC) -x assembler-with-cpp $(CFLAGS) -D_LANGUAGE_ASSEMBLY -c -o $@ $<

hprof_entry.o:		hprof_entry.s
		$(CC) -x assembler-with-cpp $(CFLAGS) -D_LANGUAGE_ASSEMBLY -c -o $@ $<

-include $(DEPENDS)

#---------------------------------------------------------------------------------
endif
#---------------------------------------------------------------------------------
