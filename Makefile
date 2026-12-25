# ngPlayer - Makefile
CC      ?= gcc
CFLAGS  ?= -O2
SDL_CFLAGS ?= $(shell sdl2-config --cflags)
SDL_LIBS   ?= $(shell sdl2-config --libs)
CFLAGS  += -w -Isrc -Isrc/core -Ibuild $(SDL_CFLAGS)
LIBS     = $(SDL_LIBS) -lm $(if $(filter Linux,$(shell uname -s)),-lasound) $(if $(filter Darwin,$(shell uname -s)),-framework CoreMIDI -framework CoreFoundation)
CORE     = $(addprefix src/core/,replay.c mod_load.c s3m_load.c stm_load.c ptm_load.c ult_load.c s669_load.c mtm_load.c asylum_load.c amf_load.c dsm_load.c sfx_load.c ahx.c med_load.c psm_load.c far_load.c mdl_load.c xm_load.c dbm_load.c xm_replay.c it_load.c dtm_load.c okt_load.c tp_common.c tp_2x3x.c tp_4x.c tp_5x6x.c aon.c sa.c fc.c bp.c sd1.c sd2.c umx.c gdm_load.c opl_replay.c opl/opl3.c ym7128b/YM7128B_emu.c adgold.c a2m_unpack.c a2m_load.c a2m_replay.c herad.c rad.c lds.c it_replay.c it_unpack.c period.c dmf_load.c dmf_replay.c tfmx_load.c tfmx_replay.c midi.c midi_hw.c ml_load.c ml_tables.c ml_play.c ml_effects.c ml_parteffects.c ml_waveeffects.c ml_replay.c)
SRC      = src/main.c src/gfx_gl.c src/song.c src/net.c $(CORE)
PREFIX  ?= /usr/local

all: build/ngplayer

VERSION ?= $(shell git describe --tags --always --dirty 2>/dev/null || echo dev)

# erzeugt build/version.h aus 'git describe' (nur neu geschrieben, wenn sich der Inhalt aendert)
build/version.h: FORCE
	@mkdir -p build
	@echo '#define NGPLAYER_VERSION "$(VERSION)"' > $@.tmp; if cmp -s $@.tmp $@; then rm -f $@.tmp; else mv $@.tmp $@; fi

FORCE:

build/ngplayer: $(SRC) build/version.h $(wildcard src/*.h src/*.inc src/core/*.h)
	@mkdir -p build
	$(CC) $(CFLAGS) -o $@ $(SRC) $(LIBS)

# Hilfswerkzeug: Modul -> WAV (ohne SDL, fuer Tests)
build/ngrender: tools/render.c $(CORE)
	@mkdir -p build
	$(CC) $(CFLAGS) -o $@ tools/render.c $(filter-out src/core/it_load.c src/core/dtm_load.c src/core/okt_load.c src/core/tp_common.c src/core/tp_2x3x.c src/core/tp_4x.c src/core/tp_5x6x.c src/core/aon.c src/core/sa.c src/core/fc.c src/core/bp.c src/core/sd1.c src/core/sd2.c src/core/umx.c src/core/gdm_load.c src/core/it_replay.c,$(CORE)) $(LIBS)

# Hilfswerkzeug: beliebiges Modul (alle Formate von song.c) -> WAV, fuer den Vergleich mit libopenmpt
build/songrender: tools/songrender.c src/song.c $(CORE)
	@mkdir -p build
	$(CC) $(CFLAGS) -o $@ tools/songrender.c src/song.c $(CORE) -lm $(if $(filter Linux,$(shell uname -s)),-lasound) $(if $(filter Darwin,$(shell uname -s)),-framework CoreMIDI -framework CoreFoundation)

# Windows (cross build with MinGW-w64): build/win/ngplayer.exe + SDL2.dll. SDL2 for MinGW from github.com/libsdl-org/SDL releases
# (SDL2-devel-<v>-mingw.tar.gz), unpacked to build/win-deps. Test: wine build/win/ngplayer.exe
WIN_CC   ?= x86_64-w64-mingw32-gcc
WIN_SDL  ?= $(firstword $(wildcard build/win-deps/SDL2-*/x86_64-w64-mingw32))
windows: build/win/ngplayer.exe
build/win/ngplayer-res.o: packaging/windows/ngplayer.rc packaging/windows/ngplayer.ico packaging/windows/ngplayer.manifest
	@mkdir -p build/win
	x86_64-w64-mingw32-windres -I packaging/windows packaging/windows/ngplayer.rc -O coff -o $@
build/win/ngplayer.exe: $(SRC) src/win.c build/win/ngplayer-res.o build/version.h $(wildcard src/*.h src/*.inc src/core/*.h)
	@test -n "$(WIN_SDL)" || { echo "SDL2 for MinGW missing: unpack SDL2-devel-<v>-mingw.tar.gz to build/win-deps"; exit 1; }
	@mkdir -p build/win
	$(WIN_CC) -O2 -w -Isrc -Isrc/core -Ibuild -I$(WIN_SDL)/include -o $@ $(SRC) src/win.c build/win/ngplayer-res.o -L$(WIN_SDL)/lib -lmingw32 -lSDL2main -lSDL2 -lwininet -lwinmm -lm -mwindows -static-libgcc
	cp $(WIN_SDL)/bin/SDL2.dll build/win/

# Windows ZIP: ngplayer.exe, SDL2.dll, the SoundFont (found next to the program), licences -> dist/ngPlayer-<version>-windows-x64.zip
windows-zip: build/win/ngplayer.exe
	sh tools/fetch-soundfont.sh
	rm -rf build/win/zip && mkdir -p build/win/zip/ngPlayer dist
	cp build/win/ngplayer.exe build/win/SDL2.dll assets/soundfont/GeneralUser-GS.sf2 assets/soundfont/LICENSE-GeneralUser-GS.txt build/win/zip/ngPlayer/
	cp LICENSE build/win/zip/ngPlayer/LICENSE.txt
	@if [ -f build/win/midi2/ngplayer_midi2.dll ]; then cp build/win/midi2/*.dll build/win/midi2/*.pri build/win/midi2/*.txt build/win/zip/ngPlayer/ 2>/dev/null; echo "with ngplayer_midi2.dll and Windows.Devices.Midi2.dll (Windows MIDI Services)"; fi
	cp $(WIN_SDL)/../LICENSE.txt build/win/zip/ngPlayer/LICENSE-SDL2.txt
	cd build/win/zip && rm -f ../../../dist/ngPlayer-$(VERSION)-windows-x64.zip && zip -qr9 ../../../dist/ngPlayer-$(VERSION)-windows-x64.zip ngPlayer

.PHONY: windows windows-zip

install: build/ngplayer
	install -Dm755 build/ngplayer $(DESTDIR)$(PREFIX)/bin/ngplayer
	install -Dm644 packaging/ngplayer.desktop $(DESTDIR)$(PREFIX)/share/applications/ngplayer.desktop
	install -Dm644 packaging/ngplayer-link.desktop $(DESTDIR)$(PREFIX)/share/applications/ngplayer-link.desktop
	install -Dm644 assets/ngplayer.svg $(DESTDIR)$(PREFIX)/share/icons/hicolor/scalable/apps/ngplayer.svg
	install -Dm644 packaging/ngplayer-mime.xml $(DESTDIR)$(PREFIX)/share/mime/packages/ngplayer.xml
	for f in assets/mime/*.svg; do install -Dm644 $$f $(DESTDIR)$(PREFIX)/share/icons/hicolor/scalable/mimetypes/$$(basename $$f); done
	@if [ -f assets/soundfont/GeneralUser-GS.sf2 ]; then \
		install -Dm644 assets/soundfont/GeneralUser-GS.sf2 $(DESTDIR)$(PREFIX)/share/ngplayer/GeneralUser-GS.sf2; \
		install -Dm644 assets/soundfont/LICENSE-GeneralUser-GS.txt $(DESTDIR)$(PREFIX)/share/ngplayer/LICENSE-GeneralUser-GS.txt; \
	else echo "note: no SoundFont in assets/soundfont (make soundfont): MIDI files need one"; fi
	@if [ -z "$(DESTDIR)" ]; then \
		update-mime-database $(PREFIX)/share/mime >/dev/null 2>&1 || true; \
		update-desktop-database $(PREFIX)/share/applications >/dev/null 2>&1 || true; \
		gtk-update-icon-cache -q -t -f $(PREFIX)/share/icons/hicolor >/dev/null 2>&1 || true; \
	fi

clean:
	rm -rf build

# WebAssembly-Build (braucht Emscripten und das Kit-Repo 'ngweb' neben diesem Ordner)
NGWEB ?= ../ngweb
web: build/version.h
	$(MAKE) -f $(NGWEB)/ngweb.mk APPDIR=$(CURDIR) NAME=ngPlayer WEB_NATIVE=ngplayer WEB_COUNT=1 WEB_SOUNDFONT=GeneralUser-GS.sf2 WEB_EXPORTS=_main,_ng_web_add,_ng_web_ma_done,_ng_web_paste,_ng_web_parse_id,_ng_web_size,_ng_web_media HINT="Drop module files here (MOD, S3M, XM, IT, MIDI ... and 28 more formats)" HINTFULL="Drop MOD, S3M, STM, PTM, ULT, 669, MTM, MED, PSM, FAR, MDL, DBM, DSM, AMF, SFX, AHX, XM, IT, DMF, DTM, AMD, MAD, A2M, RAD, LDS, HSQ, SQX, SDB, AGD, HA2, MIDI (MID, KAR, RMI, M32) or TFMX files here (TFMX: mdat.* and smpl.* together)" SRC="$(SRC)"

# the SoundFont for MIDI files (GeneralUser GS, fetched and checked into assets/soundfont/, not kept in git)
soundfont:
	sh tools/fetch-soundfont.sh

# Linux ARM64 build (OpenGL ES 3), cross-compiled in a Docker container: build/arm64/ngplayer
# (e.g. Steam Frame; needs docker and a local Debian based image, default node:22)
ARM64_IMAGE ?= node:22
aarch64:
	docker run --rm -e SRC_LIST="$(SRC)" -e HOST_UID=$$(id -u) -e HOST_GID=$$(id -g) -e VERSION="$(VERSION)" \
		-v $(CURDIR):/src -v $(CURDIR)/tools/build_aarch64.sh:/b.sh:ro $(ARM64_IMAGE) sh /b.sh

# Steam Frame package (VR, no Steam store): the ARM64 binary, the install script that adds it to the Steam library, the start script and the library pictures
# -> dist/ngPlayer-<version>-steam-frame-aarch64.tar.gz (build/arm64/ngplayer comes from "make aarch64")
frame-zip:
	@test -x build/arm64/ngplayer || { echo "run 'make aarch64' first"; exit 1; }
	rm -rf build/frame && mkdir -p build/frame/ngPlayer-frame dist
	cp build/arm64/ngplayer packaging/frame/install-frame.sh packaging/frame/start-vr.sh packaging/frame/cef-call.py packaging/frame/README.txt LICENSE build/frame/ngPlayer-frame/
	cp -r packaging/frame/art build/frame/ngPlayer-frame/
	tar -C build/frame -czf dist/ngPlayer-$(VERSION)-steam-frame-aarch64.tar.gz ngPlayer-frame

.PHONY: all install clean FORCE web soundfont aarch64 frame-zip

build/nettest: tools/nettest.c src/net.c
	@mkdir -p build
	$(CC) $(CFLAGS) -o $@ tools/nettest.c src/net.c
