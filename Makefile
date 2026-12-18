CC ?= gcc
CFLAGS ?= -O2 -Wall -Wextra
VERSION ?= 1.0.0
DIST_NAME := ZeroCut-v$(VERSION)-linux-x86_64
DIST_ARCHIVE := $(DIST_NAME).tar.gz

GTK_MPV_FLAGS := $(shell pkg-config --cflags --libs gtk+-3.0 mpv)
FFMPEG_FLAGS := $(shell pkg-config --cflags --libs libavformat libavcodec libavutil)

# Ищем библиотеки сначала в системе (Ubuntu / Linux Mint), а если не найдены — в локальной lib/ (транзитивно через DT_RPATH)
RPATH_GUI := -Wl,--disable-new-dtags,-rpath,'/usr/lib/x86_64-linux-gnu:/lib/x86_64-linux-gnu:$$ORIGIN/lib'
RPATH_CLI := -Wl,--disable-new-dtags,-rpath,'/usr/lib/x86_64-linux-gnu:/lib/x86_64-linux-gnu:$$ORIGIN/../lib'

GUI_SRCS := src/main.c src/segments.c src/timeline.c src/player.c src/export.c src/resources.c

all: ZeroCut bin/zerocut-cli

src/resources.c: src/zerocut.gresource.xml assets/zerocut.svg
	glib-compile-resources --sourcedir=assets --target=$@ --generate-source $<

ZeroCut: $(GUI_SRCS) src/app.h
	$(CC) $(CFLAGS) $(GUI_SRCS) -o $@ $(GTK_MPV_FLAGS) -lm $(RPATH_GUI)

bin/zerocut-cli: src/zerocut-cli.c
	mkdir -p bin
	$(CC) $(CFLAGS) $< -o $@ $(FFMPEG_FLAGS) -lm $(RPATH_CLI)

test: bin/zerocut-cli tests/test_cli.c
	$(CC) $(CFLAGS) tests/test_cli.c -o tests/test_cli $(FFMPEG_FLAGS) -lm $(RPATH_GUI)
	./tests/test_cli

dist: all
	@test -d lib && test -n "$$(ls -A lib)" || (echo "Ошибка: папка lib/ пуста или не найдена"; exit 1)
	rm -rf $(DIST_NAME) $(DIST_ARCHIVE)
	mkdir -p $(DIST_NAME)/bin $(DIST_NAME)/assets
	cp -a ZeroCut $(DIST_NAME)/
	cp -a bin/zerocut-cli $(DIST_NAME)/bin/
	cp -a lib $(DIST_NAME)/
	cp -a assets/zerocut.svg $(DIST_NAME)/assets/
	cp -a install.sh uninstall.sh $(DIST_NAME)/
	cp -a README.md $(DIST_NAME)/
	tar -czf $(DIST_ARCHIVE) $(DIST_NAME)
	rm -rf $(DIST_NAME)
	@echo "Релизный архив создан: $(DIST_ARCHIVE)"
	@ls -lh $(DIST_ARCHIVE)

clean:
	rm -f ZeroCut bin/zerocut-cli src/resources.c tests/test_cli

.PHONY: all test dist clean
