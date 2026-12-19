# M.U.S.E. (derived from Tierce CF): static mips32r2 binary: make -j4
CROSS  ?= mipsel-linux-gnu-
CC      = $(CROSS)gcc
LVDIR  ?= ../deps/lvgl
LVOUT   = ../deps/build/lv
OUT     = build
TA      = ../third_party/tinyalsa
CFLAGS  = -march=mips32r2 -mhard-float -O2 -ffunction-sections -fdata-sections -std=gnu11 -pthread \
          -DLV_CONF_INCLUDE_SIMPLE -I. -I$(LVDIR) -I$(LVDIR)/src -I$(TA)/include -Wall -Wno-unused-function \
          -Wno-misleading-indentation -Wno-format-truncation -I$(FF)/include -I$(TLS)/include -I$(OUT)
LDFLAGS = -static -pthread -Wl,--gc-sections -s
EXCL    = ./src/drivers ./src/draw/nxp ./src/draw/renesas ./src/draw/sdl ./src/draw/vg_lite ./src/libs/ffmpeg \
          ./src/libs/freetype ./src/libs/rlottie ./src/libs/thorvg ./src/libs/libpng ./src/libs/libjpeg_turbo \
          ./src/libs/gif ./src/libs/lodepng ./src/libs/qrcode ./src/libs/barcode ./src/libs/bmp ./src/libs/tjpgd \
          ./src/libs/fsdrv ./src/libs/lz4 ./src/libs/rle ./src/others ./src/draw/sw/blend/neon \
          ./src/draw/sw/blend/helium ./src/stdlib/micropython ./src/stdlib/rtthread ./src/stdlib/clib
LVSRC  := $(shell cd $(LVDIR) && find ./src -name '*.c' $(foreach e,$(EXCL),-not -path '$(e)/*') | sort)
LVOBJ  := $(addprefix $(LVOUT)/,$(LVSRC:.c=.o))
TASRC   = limits mixer mixer_hw pcm pcm_hw snd_card_plugin
TAOBJ  := $(addprefix $(OUT)/ta/,$(addsuffix .o,$(TASRC)))
FF      = ../deps/ffmpeg
# libraries: ../scripts/get_deps.sh
TLS     = ../deps/mbedtls
CABUNDLE ?= /etc/ssl/certs/ca-certificates.crt
APPOBJ  = $(addprefix $(OUT)/,main.o ui.o theme.o themeuser.o lib.o cover.o audio.o sys.o dsp.o ffdec.o net.o bt.o btbus.o btcaps.o btlow.o btfreq.o hsvol.o btdiag.o jpg.o tjpgd.o fwupd.o web.o stream.o radio.o json.o browse.o netfile.o netcache.o jamendo.o jmdl.o dlna.o dac.o subsonic.o reach.o i18n.o wg.o wgapp.o tagutil.o lyrics.o volscale.o mp3idx.o hang.o pwrlog.o batgauge.o picfit.o pngrow.o)
include wg.mk
.DEFAULT_GOAL := all

all: hibyui

$(LVOUT)/%.o: $(LVDIR)/%.c lv_conf.h
	@mkdir -p $(dir $@)
	@$(CC) $(CFLAGS) -c $< -o $@

$(OUT)/ta/%.o: $(TA)/src/%.c
	@mkdir -p $(dir $@)
	@$(CC) $(CFLAGS) -c $< -o $@

# JPEG files come from the albums: on damaged data the computations may overflow the integer, -fwrapv makes that defined
$(OUT)/jpg.o $(OUT)/tjpgd.o: CFLAGS += -fwrapv

$(OUT)/tjpgd.o: tjpgd/tjpgd.c tjpgd/tjpgd.h tjpgd/tjpgdcnf.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) -c $< -o $@

$(OUT)/ca_der.h: tools/gen_ca.py $(CABUNDLE)
	@mkdir -p $(OUT)
	python3 -I tools/gen_ca.py $(CABUNDLE) $@
$(OUT)/web.o: $(OUT)/ca_der.h

$(OUT)/%.o: %.c app.h ui.h theme.h themes.h themeuser.h lv_conf.h dsp.h ffdec.h net.h bt.h btbus.h btcaps.h btlow.h btfreq.h hsvol.h btdiag.h slpgate.h jpg.h fwupd.h web.h stream.h radio.h json.h browse.h netfile.h netcache.h jamendo.h jmdl.h dlna.h dac.h subsonic.h reach.h i18n.h wgapp.h tagutil.h lyrics.h volscale.h mp3idx.h hang.h pwrlog.h batgauge.h picfit.h pngrow.h ui_saver.inc
	@mkdir -p $(OUT)
	$(CC) $(CFLAGS) -Wextra -Wno-unused-parameter -c $< -o $@

hibyui: $(LVOBJ) $(TAOBJ) $(APPOBJ) $(WGOBJ)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $^ -L$(FF)/lib -lavformat -lavcodec -lswresample -lavutil -L$(TLS)/library -lmbedtls -lmbedx509 -lmbedcrypto -lm
	@ls -l $@

clean:
	rm -rf $(OUT) hibyui

# test bench of the online player, to run on the device
test_netfile: tools/test_netfile.c $(OUT)/netfile.o $(OUT)/netcache.o $(OUT)/ffdec.o $(OUT)/jamendo.o $(OUT)/web.o $(OUT)/json.o $(OUT)/subsonic.o $(OUT)/fwupd.o
	$(CC) $(CFLAGS) $(LDFLAGS) -o $(OUT)/$@ $^ -L$(FF)/lib -lavformat -lavcodec -lswresample -lavutil -L$(TLS)/library -lmbedtls -lmbedx509 -lmbedcrypto -lm

# host tests (without LVGL or FFmpeg): lyrics parser, volume scale, seeking in an MP3, power log, audio engine on a simulated sound card
test-host:
	@mkdir -p $(OUT)/host
	gcc -std=gnu11 -O1 -g -Wall -Wextra -Wno-unused-parameter -fsanitize=address,undefined -I. \
	    tests/test_lyrics.c lyrics.c tagutil.c -o $(OUT)/host/test_lyrics && $(OUT)/host/test_lyrics
	gcc -std=gnu11 -O1 -g -Wall -Wextra -Wno-unused-parameter -fsanitize=address,undefined -I. \
	    tests/test_player.c volscale.c mp3idx.c -lm -o $(OUT)/host/test_player && $(OUT)/host/test_player
	gcc -std=gnu11 -O1 -g -Wall -Wextra -Wno-unused-parameter -fsanitize=address,undefined -I. \
	    tests/test_pwrlog.c pwrlog.c -o $(OUT)/host/test_pwrlog && $(OUT)/host/test_pwrlog
	gcc -std=gnu11 -O1 -g -Wall -Wextra -fsanitize=address,undefined -I. \
	    tests/test_batgauge.c batgauge.c -o $(OUT)/host/test_batgauge && $(OUT)/host/test_batgauge
	gcc -std=gnu11 -O1 -g -Wall -Wextra -pthread -fsanitize=address,undefined -I. \
	    tests/test_btdiag.c btdiag.c -lm -o $(OUT)/host/test_btdiag && $(OUT)/host/test_btdiag
	gcc -std=gnu11 -O1 -g -Wall -Wextra -Wno-unused-parameter -fsanitize=address,undefined -I. \
	    tests/test_btfreq.c btfreq.c -o $(OUT)/host/test_btfreq && $(OUT)/host/test_btfreq
	gcc -std=gnu11 -O1 -g -Wall -Wextra -pthread -fsanitize=address,undefined -I. \
	    tests/test_hsvol.c hsvol.c -o $(OUT)/host/test_hsvol && $(OUT)/host/test_hsvol
	gcc -std=gnu11 -O1 -g -Wall -Wextra -fsanitize=address,undefined -I. \
	    tests/test_picfit.c picfit.c -o $(OUT)/host/test_picfit && $(OUT)/host/test_picfit
	gcc -std=gnu11 -O1 -g -Wall -Wextra -Wno-unused-function -Wno-unused-parameter -fsanitize=address,undefined -I. \
	    tests/test_png.c pngrow.c -lm -o $(OUT)/host/test_png && $(OUT)/host/test_png
	gcc -std=gnu11 -O1 -g -w -pthread -fsanitize=address,undefined -I. -I$(TA)/include -I$(FF)/include \
	    tests/test_seek.c volscale.c -lm -o $(OUT)/host/test_seek && $(OUT)/host/test_seek
	gcc -std=gnu11 -O1 -g -w -pthread -fsanitize=address,undefined -I. -I$(TA)/include -I$(FF)/include \
	    tests/test_btout.c volscale.c -lm -o $(OUT)/host/test_btout && $(OUT)/host/test_btout
	gcc -std=gnu11 -O1 -g -w -pthread -fsanitize=address,undefined -I. -I$(TA)/include -I$(FF)/include \
	    tests/test_out.c volscale.c -lm -o $(OUT)/host/test_out && $(OUT)/host/test_out
	gcc -std=gnu11 -O1 -g -Wall -Wextra -Wno-unused-function -Wno-unused-parameter -fsanitize=address,undefined -I. \
	    tests/test_btsleep.c -o $(OUT)/host/test_btsleep && $(OUT)/host/test_btsleep
	gcc -std=gnu11 -O1 -g -Wall -Wextra -fsanitize=address,undefined -I. \
	    tests/test_usbchg.c -o $(OUT)/host/test_usbchg && $(OUT)/host/test_usbchg

# host tool: list of the lyrics read by the tag readers (see tests/lyrics_dump.c)
lyrics-dump:
	@mkdir -p $(OUT)/host
	gcc -std=gnu11 -O1 -g -Wall -Wextra -Wno-unused-parameter -I. \
	    tests/lyrics_dump.c lyrics.c tagutil.c -o $(OUT)/host/lyrics_dump

# build identifier: git hash ("+": uncommitted changes) and date of the last commit; the file is only rewritten when its content changes
$(OUT)/version.h: FORCE
	@mkdir -p $(OUT)
	@h=$$(git -C .. rev-parse --short HEAD 2>/dev/null || echo inconnu); \
	 git -C .. diff --quiet HEAD -- app 2>/dev/null || h="$$h+"; \
	 d=$$(git -C .. log -1 --format=%cs 2>/dev/null || echo inconnue); \
	 v=$$(printf '#define HIBYUI_BUILD "%s"\n#define HIBYUI_DATE "%s"' "$$h" "$$d"); \
	 [ "$$(cat $@ 2>/dev/null)" = "$$v" ] || printf '%s\n' "$$v" > $@
FORCE:
$(OUT)/main.o: splash.h $(OUT)/version.h
# translations: table generated from i18n/strings.txt (checks that every marked text has its eight languages)
i18n_data.h: i18n/strings.txt tools/gen_i18n.py $(wildcard *.c *.inc) themes.h
	python3 -I tools/gen_i18n.py
$(OUT)/i18n.o: i18n_data.h
$(OUT)/ui.o: icons.h $(wildcard codec_logos.h) ui_jm.inc ui_nw.inc ui_thm.inc ui_src.inc ui_fav.inc $(OUT)/version.h
