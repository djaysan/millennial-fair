#!/usr/bin/env bash
# Builds the game for the Nintendo Switch: port/build/switch/millennial-fair.nro. None of the game's data is in it: the first
# launch makes that from the player's ROMs (setup_switch.c).
# Needs Docker and Python 3, and get-sources.sh once: bash port/build-switch.sh ["what is new, in one line"]
# port/build/updates is what the Switch is to find at its update address (update_switch.c): the .nro and latest.txt.
# test-linux.sh builds the same sources for Linux through this script (--inside linux, in its own container).
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
# This game's own; the next port changes these. APP_UPDATES: the address of the updates, without a / at its end
export APP_NAME='Millennial Fair 16-Bit' APP_ID=millennial-fair APP_VERSION=0.7.0
export APP_UPDATES=https://github.com/djaysan/millennial-fair/releases/latest/download
export APP_AUTHOR='djaysan (port), Jeffrey Wilbur (game)' APP_CREDIT='SWITCH PORT BY DJAYSAN · NATIVE VERSION BY JEFFREY WILBUR'
# what an update leaves as it is, for its page (chronotrigger/native/ct/src/system/quick_save.c)
export APP_KEEPS='Your saved games stay as they are. A quick save made in a fight or a scene only opens in the version that made it.'
if [ "${1:-}" != --inside ]; then
  bash "$ROOT/port/build-shaders.sh"
  B="$ROOT/port/build"
  mkdir -p "$B/setup"
  put() { cat > "$1.new"; cmp -s "$1.new" "$1" && rm "$1.new" || mv "$1.new" "$1"; }     # what stays the same is not built again
  printf '#define APP_NAME "%s"\n#define APP_ID "%s"\n#define APP_VERSION "%s"\n#define APP_UPDATES "%s"\n#define APP_KEEPS "%s"\n#define APP_CREDIT "%s"\n' \
    "$APP_NAME" "$APP_ID" "$APP_VERSION" "$APP_UPDATES" "$APP_KEEPS" "$APP_CREDIT" | put "$B/setup/app.h"
  # What the first launch makes the data by. chronotrigger/release/data.sh makes it (on a Mac) from the three ROMs in
  # chronotrigger/references. Without the Nintendo DS version's the game is built without the restored script.
  D="$B/data"
  if [ -f "$ROOT/chronotrigger/references/Chrono Trigger (USA) (En,Fr).nds" ]; then
    sh "$ROOT/chronotrigger/release/data.sh" "$ROOT/chronotrigger" "$D"
    for f in field_side_patches.c restored_recipe.c; do put "$B/setup/$f" < "$D/$f"; done
    { cat "$D/sums.h"; printf '#define GAME_BYTES %d\n#define GAME_RESTORED_BYTES %d\n' \
      "$(($(wc -c < "$D/made/game.dat")))" "$(($(wc -c < "$D/made/game-restored.dat")))"; } | put "$B/setup/sums.h"
  else
    echo "no ROM of the Nintendo DS version in chronotrigger/references: this build has no restored script"
    python3 -B "$ROOT/chronotrigger/native/ct/setup/convert/patches.py" /dev/stdout | put "$B/setup/field_side_patches.c"
    printf '#include "restored.h"\nconst u8 restored_recipe[] = { 0, 0 };\nconst size_t restored_recipe_bytes = 2;\n' | put "$B/setup/restored_recipe.c"
    # what the converter of version 1.4 makes from the two ROMs
    printf '#define GAME_MD5 "5db550c272931bbdef6db6f5bc93262b"\n#define GAME_BYTES 27198736\n#define GAME_RESTORED_MD5 "none"\n#define GAME_RESTORED_BYTES 0\n' | put "$B/setup/sums.h"
  fi
  docker run --rm --memory=6g -v "$ROOT:/w" devkitpro/devkita64:latest bash /w/port/build-switch.sh --inside switch
  U="$B/updates" N="$APP_ID-$APP_VERSION.nro"
  rm -rf "$U" && mkdir -p "$U" && cp "$B/switch/$APP_ID.nro" "$U/$N"
  sum=$(python3 -c 'import hashlib, sys; print(hashlib.sha256(open(sys.argv[1], "rb").read()).hexdigest())' "$U/$N")
  printf '%s\n%s\n%s\n%s\n%s\n' "$APP_VERSION" "$(($(wc -c < "$U/$N")))" "$sum" "$N" "${1:-}" > "$U/latest.txt"
  exit
fi

cd /w
export TARGET=$2 PATH="${DEVKITPRO:-}/devkitA64/bin:${DEVKITPRO:-}/tools/bin:$PATH"
make -s -j6 -f - <<'MK'
OUT := port/build/$(TARGET)
.DEFAULT_GOAL := all
GAME := chronotrigger/native/ct/src
E := nativeshvc/src
game := $(shell find $(GAME) -name '*.c')
engine := $(wildcard $(E)/engine/*.c) $(wildcard $(E)/dsp/*.c) port/rr_gl.c
CFLAGS := -std=gnu11 -O2 -g1 -Wall -fno-common -fno-strict-aliasing -ffp-contract=off -MMD -MP \
  -DSTATE_RUNS_AHEAD=0 -DSTATE_BY_ORDER=0 -I$(GAME) -Inativeshvc/include -I$(E)/engine -I$(E)/host -I$(E)/render -I$(E)/dsp -Iport

# a test has no window, and without one the game keeps to 4:3: test-linux.sh gives it one of RR_SIZE (port/build/window.c)
ifneq ($(TARGET),switch)
engine += port/build/window.c
$(OUT)/$(E)/host/null/host_null.o: CFLAGS += -Dhost_window_sizes=null_window_sizes
endif

ifeq ($(TARGET),switch)
PRE := aarch64-none-elf-
ARCH := -march=armv8-a+crc+crypto -mtune=cortex-a57 -mtp=soft -fPIE
CFLAGS += $(ARCH) -D__SWITCH__ -isystem $(DEVKITPRO)/libnx/include -isystem $(DEVKITPRO)/portlibs/switch/include
# the first launch: the author's converter, whose floating point is to stay as it is written, and the Switch's pages
S := chronotrigger/native/ct/setup
setup := $(wildcard $(S)/convert/*.c) $(addprefix $(S)/,setup.c places.c files.c md5.c) port/build/setup/field_side_patches.c \
  port/build/setup/restored_recipe.c
engine += port/host_switch.c port/setup_switch.c port/update_switch.c port/pages_switch.c $(setup)
$(setup:%.c=$(OUT)/%.o): CFLAGS += -fno-tree-vectorize -fno-tree-slp-vectorize -Wno-format-truncation
$(OUT)/port/pages_switch.o: $(wildcard port/fonts/*.ttf)
$(OUT)/$(S)/files.o: CFLAGS += -Drename=rename_over -Dlstat=stat
$(OUT)/$(GAME)/data/own_files.o: CFLAGS += -DCT_SETUP -Down_files_can_be_added=other_files_can_be_added
CFLAGS += -I$(S) -I$(S)/convert -Iport/build/setup -I$(DEVKITPRO)/portlibs/switch/include/freetype2
LIBS := -specs=$(DEVKITPRO)/libnx/switch.specs $(ARCH) -L$(DEVKITPRO)/portlibs/switch/lib -L$(DEVKITPRO)/libnx/lib \
  -lcurl -lfreetype -lharfbuzz -lfreetype -lbz2 -lpng16 -lz -lEGL -lglapi -ldrm_nouveau -lnx -lstdc++ -lm
all: $(OUT)/$(APP_ID).nro
else ifeq ($(TARGET),reference)
# the engine's own Vulkan renderer, to compare with
engine := $(filter-out port/rr_gl.c,$(engine)) $(E)/render/vulkan/rr_vulkan.c port/build/every.c $(E)/host/null/host_null.c \
  $(E)/host/posix/host_posix.c $(E)/host/posix/net_posix.c
CFLAGS += -D_GNU_SOURCE
LIBS := -lm -lpthread -ldl
all: $(OUT)/ct
$(OUT)/$(E)/render/vulkan/rr_vulkan.o: CFLAGS += -Drr_draw=vulkan_draw -Drr_read=vulkan_read
else
engine += $(E)/host/null/host_null.c $(E)/host/posix/host_posix.c $(E)/host/posix/net_posix.c
CFLAGS += -D_GNU_SOURCE
LIBS := -lEGL -lm -lpthread -ldl
all: $(OUT)/ct
endif

# The game's state lies together by groups (chronotrigger's CMakeLists.txt, src/system/state.h). Its build has Clang put the
# variables there; here each file's sections are renamed when it is compiled. The files of each group are named as there.
NOT_STATE := pause/.*|movie/movie_.*|video/(picture_draw|picture_ground|picture_windows|scenery)|input/touch_(draw|art|signs)|data/.*|sound/sound_state
RUN := input/(controls|touch|touch_asked|typing)|system/(settings|quick_save)|video/view|video/picture_handles|sound/sound_request
SOUND := sound/driver/.*|sound/synth
objects := $(patsubst %.c,$(OUT)/%.o,$(game) $(engine))
$(objects): port/build-switch.sh             # with other options they are other objects

# The movies are drawn larger by the GPU alone (chronotrigger/docs/ct/native/MOVIES.md) and read ahead: rr_gl.c says why
ifneq ($(TARGET),reference)
$(OUT)/$(GAME)/movie/movie_draw.o: CFLAGS += -Dnshvc_cores=movie_cores -Dmovie_smooth=movie_keep -Dmovie_join=movie_kept
$(OUT)/$(GAME)/movie/movie_stream.o: CFLAGS += -Down_file_read=movie_read -Down_file_close=movie_close
endif
# devkitA64's GCC 15 crashes on this file's vectors of less than their own alignment; the net is all that would use it
$(OUT)/$(GAME)/movie/movie_motion.o: CFLAGS += '-Daligned(n)='
$(OUT)/$(GAME)/%.o: $(GAME)/%.c
	@mkdir -p $(@D)
	$(PRE)gcc $(CFLAGS) -c $< -o $@.tmp
	@if echo '$*' | grep -qE '^($(NOT_STATE))$$'; then mv $@.tmp $@; exit; fi; \
	g=ct; if echo '$*' | grep -qE '^($(RUN))$$'; then g=ct_run; elif echo '$*' | grep -qE '^($(SOUND))$$'; then g=ct_snd; fi; \
	$(PRE)objcopy --set-section-flags .bss=alloc,load,data,contents $@.tmp $@.tmp2 && \
	$(PRE)objcopy --rename-section .bss=$${g}_zeros --rename-section .data=$${g}_values \
	  --rename-section .data.rel=$${g}_values --rename-section .data.rel.local=$${g}_values $@.tmp2 $@ && rm $@.tmp $@.tmp2
$(OUT)/%.o: %.c
	@mkdir -p $(@D)
	$(PRE)gcc $(CFLAGS) -c $< -o $@

$(OUT)/ct $(OUT)/$(APP_ID).elf: $(objects)
	$(PRE)gcc $^ $(LIBS) -o $@

$(OUT)/$(APP_ID).nro: $(OUT)/$(APP_ID).elf port/icon.jpg
	rm -rf $(OUT)/romfs && mkdir -p $(OUT)/romfs/shaders
	cp port/gen/shaders/*.glsl $(OUT)/romfs/shaders/
	nacptool --create "$$APP_NAME" "$$APP_AUTHOR" "$$APP_VERSION" $(OUT)/$(APP_ID).nacp
	elf2nro $< $@ --icon=port/icon.jpg --nacp=$(OUT)/$(APP_ID).nacp --romfsdir=$(OUT)/romfs
	@ls -la $@
-include $(objects:.o=.d)
MK
